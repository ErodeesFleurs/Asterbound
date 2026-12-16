module;
import std;
import star.string;
import star.format;
import star.json;
import star.byte_array;
import star.io_device;
import star.asset_source;
import star.image;

namespace Star {
class Assets;
class DirectoryAssetSource;
}  // namespace Star

export module star.memory_asset_source;

export namespace Star {

class MemoryAssetSource : public AssetSource {
public:
    MemoryAssetSource(String const& name, JsonObject metadata = JsonObject());

    String name() const;
    JsonObject const& metadata() const& override;
    JsonObject const& metadata() const&& = delete;
    StringList asset_paths() const override;
    std::size_t size() const override;
    [[nodiscard]] std::expected<StreamOffset, StarException> file_size(String const& path) override;

    // Each reader pins the entry as opened, independently of later edits or source destruction.
    [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException>
    open(String const& path) override;

    bool empty() const;
    bool contains(String const& path) const override;
    bool erase(String const& path);
    void set(String const& path, ByteArray data);
    void set(String const& path, Image const& image);
    void set(String const& path, Image&& image);
    [[nodiscard]] std::expected<ByteArray, StarException> read(String const& path) override;
    [[nodiscard]] std::expected<std::shared_ptr<Image const>, StarException>
    image(String const& path) override;
private:
    friend class Assets;
    friend class DirectoryAssetSource;
    Snapshot snapshot_() const& override {
        return std::cref(files_);
    }
    [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException>
    open_named_(String const& path, String const& name);
    void set_(String const& path, std::shared_ptr<Image const> image) {
        files_[path] = std::move(image);
    }
    [[nodiscard]] std::expected<void, StarException>
    visit_paths_(PathVisitor const& visit) const override;

    struct FileView {
        FileEntry const& owner;
        std::span<std::byte const> bytes;
    };
    [[nodiscard]] std::expected<std::reference_wrapper<FileEntry const>, StarException>
    find_entry_(String const& path) const;
    [[nodiscard]] std::expected<FileView, StarException> checked_view_(String const& path) const;

    String name_;
    JsonObject metadata_;
    Entries files_;
};

}  // namespace Star

namespace Star {

MemoryAssetSource::MemoryAssetSource(String const& name, JsonObject metadata)
    : name_(name),
      metadata_(std::move(metadata)) {}

String MemoryAssetSource::name() const {
    return name_;
}

JsonObject const& MemoryAssetSource::metadata() const& {
    return metadata_;
}

StringList MemoryAssetSource::asset_paths() const {
    return files_.keys();
}

std::size_t MemoryAssetSource::size() const {
    return files_.size();
}

std::expected<void, StarException> MemoryAssetSource::visit_paths_(PathVisitor const& visit) const {
    for (auto const& path : files_.key_view()) {
        if (auto result = visit(path); !result)
            return result;
    }
    return {};
}

auto MemoryAssetSource::find_entry_(String const& path) const
    -> std::expected<std::reference_wrapper<FileEntry const>, StarException> {
    if (auto entry = files_.find_ref(path))
        return *entry;
    return std::unexpected(
        AssetSourceException::format("Requested file '{}' does not exist in memory", path));
}

auto MemoryAssetSource::checked_view_(String const& path) const
    -> std::expected<FileView, StarException> {
    auto entry = find_entry_(path);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto const& owner = entry->get();
    auto bytes =
        std::holds_alternative<std::shared_ptr<AssetBlob const>>(owner)
            ? std::as_bytes(std::get<std::shared_ptr<AssetBlob const>>(owner)->bytes.span())
            : std::as_bytes(std::get<std::shared_ptr<Image const>>(owner)->span());
    if (!std::in_range<StreamOffset>(bytes.size()))
        return std::unexpected(
            AssetSourceException::format("Requested file '{}' is too large to open", path));
    return FileView{owner, bytes};
}

std::expected<StreamOffset, StarException> MemoryAssetSource::file_size(String const& path) {
    auto view = checked_view_(path);
    if (!view)
        return std::unexpected(std::move(view.error()));
    return static_cast<StreamOffset>(view->bytes.size());
}

std::expected<std::unique_ptr<IODevice>, StarException>
MemoryAssetSource::open(String const& path) {
    return open_named_(path, path);
}

std::expected<std::unique_ptr<IODevice>, StarException>
MemoryAssetSource::open_named_(String const& path, String const& name) {
    using asset_source_detail::SliceReader;
    class AssetReader final : public SliceReader {
    public:
        AssetReader(FileView view, String const& name)
            : SliceReader(static_cast<StreamOffset>(view.bytes.size())),
              owner_(view.owner),
              bytes_(view.bytes),
              name_(name) {}

        [[nodiscard]] std::expected<std::size_t, StarException>
        read(std::span<char> data) override {
            auto count = copy_at_(position(), data);
            advance(count);
            return count;
        }

        [[nodiscard]] std::expected<std::size_t, StarException>
        read_absolute(StreamOffset readPosition, std::span<char> data) override {
            if (readPosition < 0 || std::cmp_greater(readPosition, bytes_.size()))
                return std::unexpected(IOException("Asset seek position is out of range"));
            return copy_at_(readPosition, data);
        }

        [[nodiscard]] std::expected<String, StarException> device_name() const override {
            return name_;
        }
        [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException> clone() override {
            return std::make_unique<AssetReader>(*this);
        }
    private:
        std::size_t copy_at_(StreamOffset readPosition, std::span<char> data) const {
            auto part = bytes_.subspan(static_cast<std::size_t>(readPosition));
            auto count = std::min(data.size(), part.size());
            if (count) {
                std::ranges::copy(part.first(count), std::as_writable_bytes(data).begin());
            }
            return count;
        }

        FileEntry owner_;
        std::span<std::byte const> bytes_;
        String name_;
    };

    auto view = checked_view_(path);
    if (!view)
        return std::unexpected(std::move(view.error()));
    return std::make_unique<AssetReader>(*view, name);
}

bool MemoryAssetSource::empty() const {
    return files_.empty();
}

bool MemoryAssetSource::contains(String const& path) const {
    return files_.contains(path);
}

bool MemoryAssetSource::erase(String const& path) {
    return files_.erase(path) != 0;
}

void MemoryAssetSource::set(String const& path, ByteArray data) {
    auto hash = ContentHash::of(data.span());
    files_[path] = std::make_shared<AssetBlob const>(std::move(data), hash);
}

void MemoryAssetSource::set(String const& path, Image const& image) {
    files_[path] = std::make_shared<Image const>(image);
}

void MemoryAssetSource::set(String const& path, Image&& image) {
    files_[path] = std::make_shared<Image const>(std::move(image));
}

std::expected<ByteArray, StarException> MemoryAssetSource::read(String const& path) {
    auto view = checked_view_(path);
    if (!view)
        return std::unexpected(std::move(view.error()));
    ByteArray bytes;
    bytes.resize(view->bytes.size());
    if (!bytes.empty())
        std::ranges::copy(view->bytes, std::as_writable_bytes(bytes.span()).begin());
    return bytes;
}

std::expected<std::shared_ptr<Image const>, StarException>
MemoryAssetSource::image(String const& path) {
    auto entry = find_entry_(path);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    if (std::holds_alternative<std::shared_ptr<Image const>>(entry->get()))
        return std::get<std::shared_ptr<Image const>>(entry->get());
    return std::shared_ptr<Image const>{};
}

}  // namespace Star
