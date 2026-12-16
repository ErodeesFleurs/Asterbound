module;
import std;
import star.format;
import star.json;
import star.byte_array;
import star.ordered_map;
import star.file;
import star.io_device;
import star.asset_source;
import star.string;
import star.directory_asset_source;
import star.data_stream_devices;
import star.data_stream_extra;

export module star.packed_asset_source;

export namespace Star {
class PackedAssetSource final : public AssetSource {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit PackedAssetSource(ConstructionKey, std::shared_ptr<File> file)
        : packedFile_(std::move(file)) {}
    using BuildProgressCallback =
        std::function<std::expected<void, StarException>(std::size_t, std::size_t, String const&,
                                                         String const&)>;

    // Capture each input's extent when opened. Progress is reported after its
    // complete payload has been copied and the input closed, before the next input.
    // Pre-replacement errors preserve the destination. A directory-sync error
    // on Unix is reported after the completed replacement is already visible.
    [[nodiscard]] static std::expected<void, StarException>
    build(DirectoryAssetSource const& directorySource, String const& target,
          StringList const& extensionSorting = {}, BuildProgressCallback const& progress = {});
    [[nodiscard]] static std::expected<std::shared_ptr<PackedAssetSource>, StarException>
    create(String const& filename, bool freeze = false,
           std::shared_ptr<PackedAssetSource> const& previous = {});
    [[nodiscard]] std::expected<void, StarException> validate_snapshot() const;

    JsonObject const& metadata() const& override {
        return metadata_;
    }
    JsonObject const& metadata() const&& = delete;
    std::size_t size() const override {
        return index_.size();
    }
    StringList asset_paths() const override {
        return index_.keys();
    }
    bool contains(String const& path) const override;
    [[nodiscard]] std::expected<StreamOffset, StarException> file_size(String const& path) override;
    [[nodiscard]] std::vector<std::expected<StreamOffset, StarException>>
    file_sizes(std::span<std::reference_wrapper<String const> const> paths) override;
    [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException>
    open(String const& path) override;
    [[nodiscard]] std::expected<ByteArray, StarException> read(String const& path) override;
private:
    Snapshot snapshot_() const& override {
        return revision_ ? Snapshot(std::cref(*revision_)) : Snapshot{};
    }
    struct AssetExtent {
        StreamOffset offset;
        StreamOffset size;
    };
    using BackingSize = std::expected<StreamOffset, StarException>;
    [[nodiscard]] static BackingSize checked_size_(File& file,
                                                   std::optional<File::Revision> const& revision);
    [[nodiscard]] std::expected<AssetExtent, StarException>
    checked_extent_(String const& path, std::optional<BackingSize>& cached) const;
    [[nodiscard]] std::expected<AssetExtent, StarException>
    checked_extent_(String const& path) const {
        std::optional<BackingSize> size;
        return checked_extent_(path, size);
    }
    [[nodiscard]] std::expected<void, StarException>
    visit_paths_(PathVisitor const& visit) const override;

    std::shared_ptr<File> packedFile_;
    std::optional<File::Revision> revision_;
    JsonObject metadata_;
    OrderedHashMap<String, std::pair<std::uint64_t, std::uint64_t>> index_;
};
}  // namespace Star

namespace Star {
namespace {
constexpr std::string_view PACKED_MAGIC = "SBAsset6";
constexpr std::string_view INDEX_MAGIC = "INDEX";
constexpr std::uint64_t PAYLOAD_START = PACKED_MAGIC.size() + sizeof(std::uint64_t);

std::expected<void, StarException>
write_packed_assets(IODevice& stage, DirectoryAssetSource const& source,
                    StringList const& extensionSorting,
                    PackedAssetSource::BuildProgressCallback const& progress) {
    DataStreamIODevice stream(stage);
    if (auto result = stream.write_data(std::span(PACKED_MAGIC)); !result)
        return result;
    if (auto result = stream.write(std::uint64_t{}); !result)
        return result;

    auto paths = source.path_view();
    std::vector<std::size_t> orderedPaths;
    {
        std::map<std::string, std::size_t, std::less<>> extensionOrder;
        for (auto const& extension : extensionSorting) {
            auto folded = extension.to_lower();
            if (!folded)
                return std::unexpected(std::move(folded.error()));
            extensionOrder.try_emplace(std::move(*folded).utf8(), extensionOrder.size());
        }

        struct SortKey {
            std::size_t order;
            String foldedPath;
        };
        std::vector<SortKey> keys;
        keys.reserve(paths.size());
        orderedPaths.reserve(paths.size());
        for (auto const& path : paths) {
            auto folded = path.to_lower();
            if (!folded)
                return std::unexpected(std::move(folded.error()));
            std::string_view text = folded->utf8();
            auto dot = text.rfind('.');
            auto extension = dot == text.npos ? std::string_view{} : text.substr(dot + 1);
            auto found = extensionOrder.find(extension);
            orderedPaths.push_back(keys.size());
            keys.push_back({found == extensionOrder.end() ? extensionOrder.size() : found->second,
                            std::move(*folded)});
        }
        // Keep the legacy sort's equivalent keys: a new tie-breaker can change the pack bytes.
        std::sort(orderedPaths.begin(), orderedPaths.end(), [&](std::size_t a, std::size_t b) {
            return std::tie(keys[a].order, keys[a].foldedPath) <
                   std::tie(keys[b].order, keys[b].foldedPath);
        });
    }

    // Keep the original map type and insertion order for byte-compatible index encoding.
    StringMap<std::pair<std::uint64_t, std::uint64_t>> index;
    std::uint64_t offset = PAYLOAD_START;
    std::array<char, 64 * 1024> buffer;
    for (std::size_t i = 0; i < orderedPaths.size(); ++i) {
        auto const& assetPath = paths[orderedPaths[i]];
        auto filename = source.to_filesystem(assetPath);
        if (!filename)
            return std::unexpected(std::move(filename.error()));
        File input(std::move(*filename));
        if (auto result = input.open(IOMode::Read); !result)
            return result;
        auto length = input.size();
        if (!length)
            return std::unexpected(std::move(length.error()));
        if (*length < 0 ||
            static_cast<std::uint64_t>(*length) > std::numeric_limits<StreamOffset>::max() - offset)
            return std::unexpected(
                AssetSourceException::
                    format("Packed asset '{}' exceeds the representable file extent", assetPath));
        for (auto remaining = *length; remaining > 0;) {
            auto chunk = std::span(buffer).first(
                static_cast<std::size_t>(std::min<StreamOffset>(remaining, buffer.size())));
            if (auto result = input.read_full(chunk); !result)
                return result;
            if (auto result = stream.write_data(chunk); !result)
                return result;
            remaining -= static_cast<StreamOffset>(chunk.size());
        }
        if (auto result = input.close(); !result)
            return result;
        if (progress) {
            if (auto result = progress(i, orderedPaths.size(), input.file_name(), assetPath);
                !result)
                return result;
        }
        auto size = static_cast<std::uint64_t>(*length);
        auto added = index.add(assetPath, {offset, size});
        if (!added)
            return std::unexpected(std::move(added.error()));
        offset += size;
    }
    if (auto result = stream.write_data(std::span(INDEX_MAGIC)); !result)
        return result;
    if (auto result = stream.write(source.metadata()); !result)
        return result;
    if (auto result = stream.write(index); !result)
        return result;
    if (auto result = stage.seek(PACKED_MAGIC.size()); !result)
        return result;
    return stream.write(offset);
}
}  // namespace

std::expected<void, StarException>
PackedAssetSource::build(DirectoryAssetSource const& directorySource, String const& target,
                         StringList const& extensionSorting,
                         BuildProgressCallback const& progress) {
    auto produce = [&](IODevice& stage) {
        return write_packed_assets(stage, directorySource, extensionSorting, progress);
    };
    return File::write_file_with_rename(target, std::cref(produce));
}

std::expected<std::shared_ptr<PackedAssetSource>, StarException>
PackedAssetSource::create(String const& filename, bool freeze,
                          std::shared_ptr<PackedAssetSource> const& previous) {
    auto file = std::make_shared<File>(filename);
    if (auto opened = file->open(IOMode::Read); !opened)
        return std::unexpected(std::move(opened.error()));
    std::optional<File::Revision> revision;
    if (freeze) {
        auto identity = file->revision();
        if (!identity)
            return std::unexpected(std::move(identity.error()));
        // Even when there was no event, the old handle may now refer to a
        // replaced file. Only the newly opened pathname can approve reuse.
        if (previous && previous->revision_ == *identity)
            return previous;
        revision = *identity;
    }
    auto source = std::make_shared<PackedAssetSource>(ConstructionKey{}, std::move(file));
    source->revision_ = revision;
    DataStreamIODevice stream(*source->packedFile_);
    std::array<char, PACKED_MAGIC.size()> magic;
    if (auto result = stream.read_data(magic); !result)
        return std::unexpected(std::move(result.error()));
    if (!std::ranges::equal(magic, PACKED_MAGIC))
        return std::unexpected(AssetSourceException("Packed assets file format unrecognized!"));
    auto indexStart = stream.read<std::uint64_t>();
    if (!indexStart)
        return std::unexpected(std::move(indexStart.error()));
    auto fileSize = source->packedFile_->size();
    if (!fileSize)
        return std::unexpected(std::move(fileSize.error()));
    if (*fileSize < static_cast<StreamOffset>(PAYLOAD_START + INDEX_MAGIC.size()) ||
        *indexStart < PAYLOAD_START ||
        *indexStart > static_cast<std::uint64_t>(*fileSize) - INDEX_MAGIC.size())
        return std::unexpected(AssetSourceException("Packed assets index pointer is out of range"));
    if (auto result = source->packedFile_->seek(static_cast<StreamOffset>(*indexStart)); !result)
        return std::unexpected(std::move(result.error()));
    // Decode the index in bounded chunks; bytes after the encoded map are not
    // part of it. Never allocate based on the remaining length of the pack.
    class IndexStream final : public DataStreamIODevice {
    public:
        explicit IndexStream(File& file) : DataStreamIODevice(file), file_(file) {}

        std::expected<bool, StarException> at_end() override {
            if (!pending_.empty())
                return false;
            return file_.at_end();
        }
        std::expected<void, StarException> read_data(std::span<char> out) override {
            while (!out.empty()) {
                if (pending_.empty()) {
                    if (out.size() >= buffer_.size())
                        return file_.read_full(out);
                    auto count = file_.read(buffer_);
                    if (!count)
                        return std::unexpected(std::move(count.error()));
                    if (!*count)
                        return std::unexpected(
                            EofException("Failed to read full buffer in read_full, eof reached."));
                    pending_ = std::span(buffer_).first(*count);
                }
                auto n = std::min(out.size(), pending_.size());
                std::ranges::copy(pending_.first(n), out.begin());
                pending_ = pending_.subspan(n);
                out = out.subspan(n);
            }
            return {};
        }
    private:
        File& file_;
        std::array<char, 8192> buffer_;
        std::span<char const> pending_;
    } indexStream(*source->packedFile_);
    std::array<char, INDEX_MAGIC.size()> header;
    if (auto result = indexStream.read_data(header); !result)
        return std::unexpected(std::move(result.error()));
    if (!std::ranges::equal(header, INDEX_MAGIC))
        return std::unexpected(AssetSourceException("No index header found!"));
    auto metadata = indexStream.read(source->metadata_);
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto index = indexStream.read(source->index_);
    if (!index)
        return std::unexpected(std::move(index.error()));
    if (auto valid = source->validate_snapshot(); !valid)
        return std::unexpected(std::move(valid.error()));
    return source;
}

// Follow the open handle across replacement. Never use a new pathname's
// metadata to approve bytes from a different file, including in reader clones.
PackedAssetSource::BackingSize
PackedAssetSource::checked_size_(File& file, std::optional<File::Revision> const& revision) {
    if (!revision)
        return file.size();
    auto current = file.revision();
    if (!current)
        return std::unexpected(std::move(current.error()));
    if (*current != *revision)
        return std::unexpected(
            AssetSourceException::
                format("Packed asset source '{}' changed in place during this generation",
                       file.file_name()));
    return current->size;
}

std::expected<void, StarException> PackedAssetSource::validate_snapshot() const {
    if (revision_) {
        if (auto size = checked_size_(*packedFile_, revision_); !size)
            return std::unexpected(std::move(size.error()));
    }
    return {};
}

std::expected<void, StarException> PackedAssetSource::visit_paths_(PathVisitor const& visit) const {
    for (auto const& entry : index_)
        if (auto result = visit(entry.first); !result)
            return result;
    return {};
}

bool PackedAssetSource::contains(String const& path) const {
    return index_.contains(path);
}

std::expected<PackedAssetSource::AssetExtent, StarException>
PackedAssetSource::checked_extent_(String const& path, std::optional<BackingSize>& cached) const {
    auto entry = index_.find_ref(path);
    if (!entry)
        return std::unexpected(
            AssetSourceException::
                format("Requested file '{}' does not exist in the packed assets file", path));
    if (!cached)
        cached.emplace(checked_size_(*packedFile_, revision_));
    auto const& backingSize = *cached;
    if (!backingSize)
        return std::unexpected(backingSize.error());
    auto [offset, size] = entry->get();
    if (*backingSize < 0 || offset > static_cast<std::uint64_t>(*backingSize) ||
        size > static_cast<std::uint64_t>(*backingSize) - offset)
        return std::unexpected(
            AssetSourceException::
                format("Requested file '{}' has an out of range size in the packed assets file",
                       path));
    return AssetExtent{static_cast<StreamOffset>(offset), static_cast<StreamOffset>(size)};
}

std::expected<StreamOffset, StarException> PackedAssetSource::file_size(String const& path) {
    return checked_extent_(path).transform([](AssetExtent extent) { return extent.size; });
}

std::vector<std::expected<StreamOffset, StarException>>
PackedAssetSource::file_sizes(std::span<std::reference_wrapper<String const> const> paths) {
    std::vector<std::expected<StreamOffset, StarException>> sizes;
    sizes.reserve(paths.size());
    std::optional<BackingSize> extent;
    for (auto path : paths)
        sizes.push_back(checked_extent_(path.get(), extent).transform([](AssetExtent asset) {
            return asset.size;
        }));
    return sizes;
}

std::expected<std::unique_ptr<IODevice>, StarException>
PackedAssetSource::open(String const& path) {
    using asset_source_detail::SliceReader;
    class AssetReader final : public SliceReader {
    public:
        AssetReader(PackedAssetSource const& source, String const& path, AssetExtent extent)
            : SliceReader(extent.size),
              file_(source.packedFile_),
              revision_(source.revision_),
              path_(path),
              offset_(extent.offset) {}

        // Packed clones start in read mode even if the original reader was closed.
        AssetReader(AssetReader const& source)
            : SliceReader(source, IOMode::Read),
              file_(source.file_),
              revision_(source.revision_),
              path_(source.path_),
              offset_(source.offset_) {}

        [[nodiscard]] std::expected<std::size_t, StarException>
        read(std::span<char> data) override {
            auto result = read_absolute(position(), data);
            if (result)
                advance(*result);
            return result;
        }
        [[nodiscard]] std::expected<std::size_t, StarException>
        read_absolute(StreamOffset pos, std::span<char> data) override {
            if (pos < 0 || pos > extent())
                return std::unexpected(IOException("Asset seek position is out of range"));
            auto count = std::min<std::uint64_t>(data.size(), extent() - pos);
            if (revision_) {
                if (auto valid = checked_size_(*file_, revision_); !valid)
                    return std::unexpected(std::move(valid.error()));
            }
            auto result = file_->read_full_absolute(offset_ + pos, data.first(count));
            if (!result) {
                if (revision_)
                    std::ranges::fill(data.first(count), char{});
                return std::unexpected(std::move(result.error()));
            }
            if (revision_) {
                if (auto valid = checked_size_(*file_, revision_); !valid) {
                    std::ranges::fill(data.first(count), char{});
                    return std::unexpected(std::move(valid.error()));
                }
            }
            return count;
        }
        [[nodiscard]] std::expected<String, StarException> device_name() const override {
            auto name = file_->device_name();
            if (!name)
                return std::unexpected(std::move(name.error()));
            return Star::format("{}:{}", *name, path_);
        }
        [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException> clone() override {
            return std::make_unique<AssetReader>(*this);
        }
    private:
        std::shared_ptr<File> file_;
        std::optional<File::Revision> revision_;
        String path_;
        StreamOffset offset_;
    };
    auto extent = checked_extent_(path);
    if (!extent)
        return std::unexpected(std::move(extent.error()));
    return std::make_unique<AssetReader>(*this, path, *extent);
}

std::expected<ByteArray, StarException> PackedAssetSource::read(String const& path) {
    auto extent = checked_extent_(path);
    if (!extent)
        return std::unexpected(std::move(extent.error()));
    if (static_cast<std::uint64_t>(extent->size) > ByteArray::max_size())
        return std::unexpected(
            AssetSourceException::format("Requested file '{}' is too large to read", path));
    auto data =
        packedFile_->read_bytes_absolute(extent->offset, static_cast<std::size_t>(extent->size));
    if (auto valid = validate_snapshot(); !valid)
        return std::unexpected(std::move(valid.error()));
    return data;
}
}  // namespace Star
