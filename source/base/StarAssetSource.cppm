module;
import std;
import star.byte_array;

import star.string;
import star.format;
import star.json;
import star.io_device;
import star.file;
import star.sha256;

namespace Star {

struct AssetSourceExceptionTag {
    static constexpr std::string_view name() {
        return "AssetSourceException";
    }
};
using AssetSourceException = StarError<AssetSourceExceptionTag, StarException>;

class Image;
class Assets;

// Physical watch keys use native path interpretation, not virtual path rules.
// Do not resolve symlinks: an event may describe a name that no longer exists.
[[nodiscard]] inline std::expected<String, StarException> absolute_asset_path(String const& path) {
    auto native = File::filesystem_path(path);
    if (!native)
        return std::unexpected(std::move(native.error()));
    std::error_code error;
    auto absolute = std::filesystem::absolute(*native, error);
    if (error)
        return std::unexpected(
            IOException::format("Cannot resolve asset path '{}': {}", path, error.message()));
    absolute = absolute.lexically_normal();
    auto text = absolute.generic_u8string();
    if (text.size() > 1 && text.back() == u8'/' && absolute.has_relative_path())
        text.pop_back();
    return String(std::string(text.begin(), text.end()));
}

struct ContentHash {
    std::array<char, 32> bytes{};

    static ContentHash of(std::span<char const> data) {
        ContentHash result;
        sha256(data, result.bytes);
        return result;
    }
    bool operator==(ContentHash const&) const = default;
};

struct AssetBlob {
    ByteArray const bytes;
    ContentHash const hash;
};

struct AssetIndexStats {
    // Physical loose payloads only, excluding metadata and packed index I/O.
    std::uint64_t filesRead = 0;
    std::uint64_t bytesRead = 0;
    std::uint64_t reusedBlobs = 0;
    std::uint64_t reusedBytes = 0;
    std::uint64_t scannedDirectories = 0;
    std::uint64_t restoredIndexes = 0;
    std::uint64_t reusedProviders = 0;
    std::uint64_t rawBytes = 0;
};

namespace asset_source_detail {

// Shared by a lineage, including concurrent discovery candidates. Only live
// snapshots/readers pin payloads: the index has no extra raw cache to budget.
class BlobStore {
public:
    std::shared_ptr<AssetBlob const> intern(ByteArray bytes) {
        auto hash = ContentHash::of(bytes.span());
        std::size_t key;
        std::memcpy(&key, hash.bytes.data(), sizeof(key));
        std::lock_guard lock(mutex_);
        auto [first, last] = blobs_.equal_range(key);
        for (auto it = first; it != last; ++it) {
            if (auto existing = it->second.lock();
                existing && existing->hash == hash && existing->bytes == bytes)
                return existing;
        }
        auto blob = std::make_shared<AssetBlob const>(std::move(bytes), hash);
        blobs_.emplace(key, blob);
        return blob;
    }

    void collect() {
        std::lock_guard lock(mutex_);
        std::erase_if(blobs_, [](auto const& entry) { return entry.second.expired(); });
    }
private:
    std::mutex mutex_;
    std::unordered_multimap<std::size_t, std::weak_ptr<AssetBlob const>> blobs_;
};

// Shared device operations for a bounded slice; the backend owns its bytes.
class SliceReader : public IODevice {
public:
    [[nodiscard]] std::expected<std::size_t, StarException> write(std::span<char const>) final {
        return std::unexpected(IOException("Assets IODevices are read-only"));
    }
    [[nodiscard]] std::expected<StreamOffset, StarException> size() final {
        return size_;
    }
    [[nodiscard]] std::expected<StreamOffset, StarException> pos() final {
        return position_;
    }
    [[nodiscard]] std::expected<bool, StarException> at_end() final {
        return position_ == size_;
    }
    [[nodiscard]] std::expected<void, StarException> seek(StreamOffset offset, IOSeek mode) final {
        if (mode == IOSeek::Absolute) {
            if (offset < 0 || offset > size_)
                return std::unexpected(IOException("Asset seek position is out of range"));
            position_ = offset;
        } else if (mode == IOSeek::Relative) {
            position_ += std::clamp(offset, -position_, size_ - position_);
        } else {
            // End offsets count backwards from size.
            position_ = size_ - std::clamp<StreamOffset>(offset, 0, size_);
        }
        return {};
    }
protected:
    explicit SliceReader(StreamOffset size) : IODevice(IOMode::Read), size_(size) {}
    SliceReader(SliceReader const& source, IOMode mode)
        : IODevice(mode),
          size_(source.size_),
          position_(source.position_) {}

    StreamOffset position() const noexcept {
        return position_;
    }
    StreamOffset extent() const noexcept {
        return size_;
    }
    // Advance only after successfully reading within the slice.
    void advance(std::size_t consumed) noexcept {
        position_ += static_cast<StreamOffset>(consumed);
    }
private:
    StreamOffset size_;
    StreamOffset position_ = 0;
};

}  // namespace asset_source_detail

template <typename Visitor>
concept asset_path_visitor = requires(Visitor& visit, String const& path) {
    { std::invoke(visit, path) } -> std::same_as<std::expected<void, StarException>>;
};

// An asset source could be a directory on a filesystem, where assets are
// pulled directly from files, or a single pak-like file containing all assets,
// where assets are pulled from the correct region of the pak-like file.
class AssetSource {
public:
    virtual ~AssetSource() = default;

    // Synchronous invocation; borrowed paths cannot be retained past the call.
    using PathVisitor = std::function<std::expected<void, StarException>(String const&)>;

    // An asset source can have arbitrary metadata attached.
    virtual JsonObject const& metadata() const& = 0;
    JsonObject const& metadata() const&& = delete;

    // The snapshot survives source mutation; the visitor must not mutate the source.
    virtual StringList asset_paths() const = 0;
    virtual std::size_t size() const = 0;
    template <asset_path_visitor Visitor>
    [[nodiscard]] std::expected<void, StarException> for_each_path(Visitor&& visit) const {
        if constexpr (std::same_as<std::remove_cvref_t<Visitor>, PathVisitor> ||
                      std::is_pointer_v<std::remove_reference_t<Visitor>>)
            if (!visit)
                return std::unexpected(AssetSourceException("Empty asset path visitor"));
        return visit_paths_(std::ref(visit));
    }

    // Optional provider capabilities. A null image falls back to stream decoding.
    [[nodiscard]] virtual std::expected<std::shared_ptr<Image const>, StarException>
    image(String const&) {
        return std::shared_ptr<Image const>{};
    }
    // Only confirmed vanished loose files may be ignored by the patch loader.
    virtual std::optional<String> missing_file_path(String const&) const {
        return {};
    }
protected:
    // Borrowed for comparisons between completed generations only. Live
    // filesystem providers have no snapshot; large archives use a handle stamp.
    using FileEntry = std::variant<std::shared_ptr<AssetBlob const>, std::shared_ptr<Image const>>;
    using Entries = StringMap<FileEntry>;
    using Snapshot = std::variant<std::monostate, std::reference_wrapper<Entries const>,
                                  std::reference_wrapper<File::Revision const>>;
private:
    friend struct AssetChanges;
    friend class Assets;
    virtual Snapshot snapshot_() const& {
        return {};
    }
public:
    // Borrow frozen bytes without opening a stream. Live files, packed entries
    // and generated images use the provider's ordinary read path instead.
    [[nodiscard]] std::shared_ptr<AssetBlob const> blob(String const& path) const {
        auto snapshot = snapshot_();
        if (auto files = std::get_if<std::reference_wrapper<Entries const>>(&snapshot)) {
            if (auto entry = files->get().find_ref(path)) {
                if (auto bytes = std::get_if<std::shared_ptr<AssetBlob const>>(&entry->get()))
                    return *bytes;
            }
        }
        return {};
    }

    // Exact, case-sensitive membership in this source's enumerated asset index.
    // Does not probe the filesystem or copy the asset path collection.
    virtual bool contains(String const& path) const = 0;

    // Fresh checked length without constructing a payload reader.
    [[nodiscard]] virtual std::expected<StreamOffset, StarException>
    file_size(String const& path) = 0;

    // Results correspond exactly to input order, including duplicates and errors.
    // The default checks each entry freshly via file_size. Packed sources capture
    // one checked backing extent for this call, not immutable file contents; no
    // snapshot or result is cached across calls. Empty input performs no I/O.
    [[nodiscard]] virtual std::vector<std::expected<StreamOffset, StarException>>
    file_sizes(std::span<std::reference_wrapper<String const> const> paths) {
        std::vector<std::expected<StreamOffset, StarException>> sizes;
        sizes.reserve(paths.size());
        for (auto path : paths)
            sizes.push_back(file_size(path.get()));
        return sizes;
    }

    // Each open returns an independent, exclusively owned read cursor.
    [[nodiscard]] virtual std::expected<std::unique_ptr<IODevice>, StarException>
    open(String const& path) = 0;

    // Read the entirety of the given path into a buffer.
    [[nodiscard]] virtual std::expected<ByteArray, StarException> read(String const& path) = 0;
private:
    virtual std::expected<void, StarException> visit_paths_(PathVisitor const& visit) const = 0;
};

}  // namespace Star

export module star.asset_source;

export namespace Star {
using ::Star::AssetSourceExceptionTag;
using ::Star::AssetSourceException;
using ::Star::AssetSource;
using ::Star::absolute_asset_path;
using ::Star::ContentHash;
using ::Star::AssetBlob;
using ::Star::AssetIndexStats;
using ::Star::asset_path_visitor;
}  // namespace Star

export namespace Star::asset_source_detail {
using ::Star::asset_source_detail::SliceReader;
using ::Star::asset_source_detail::BlobStore;
}  // namespace Star::asset_source_detail
