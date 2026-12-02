module;
import std;
import star.string;
import star.format;
import star.json;
import star.byte_array;
import star.io_device;
import star.asset_source;
import star.image;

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
    [[nodiscard]] std::expected<std::shared_ptr<IODevice>, StarException>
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
    [[nodiscard]] std::expected<void, StarException>
    visit_paths_(PathVisitor const& visit) const override;

    using FileEntry = std::variant<std::shared_ptr<ByteArray const>, std::shared_ptr<Image const>>;
    struct FileView {
        FileEntry const& owner;
        std::span<std::byte const> bytes;
    };
    [[nodiscard]] std::expected<std::reference_wrapper<FileEntry const>, StarException>
    find_entry_(String const& path) const;
    [[nodiscard]] std::expected<FileView, StarException> checked_view_(String const& path) const;

    String name_;
    JsonObject metadata_;
    StringMap<FileEntry> files_;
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
    auto bytes = std::holds_alternative<std::shared_ptr<ByteArray const>>(owner)
                     ? std::as_bytes(std::get<std::shared_ptr<ByteArray const>>(owner)->span())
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

std::expected<std::shared_ptr<IODevice>, StarException>
MemoryAssetSource::open(String const& path) {
    class AssetReader final : public IODevice {
    public:
        AssetReader(FileView view, String const& name)
            : IODevice(IOMode::Read),
              owner_(view.owner),
              bytes_(view.bytes),
              cursor_(static_cast<StreamOffset>(bytes_.size())),
              name_(name) {}

        [[nodiscard]] std::expected<std::size_t, StarException>
        read(std::span<char> data) override {
            auto count = cursor_.available(data.size());
            if (count) {
                auto part = bytes_.subspan(static_cast<std::size_t>(cursor_.pos()), count);
                std::ranges::copy(part, std::as_writable_bytes(data).begin());
                cursor_.advance(count);
            }
            return count;
        }

        [[nodiscard]] std::expected<std::size_t, StarException>
        write(std::span<char const>) override {
            return std::unexpected(IOException("Assets IODevices are read-only"));
        }

        [[nodiscard]] std::expected<StreamOffset, StarException> size() override {
            return cursor_.size();
        }
        [[nodiscard]] std::expected<StreamOffset, StarException> pos() override {
            return cursor_.pos();
        }
        [[nodiscard]] std::expected<String, StarException> device_name() const override {
            return name_;
        }
        [[nodiscard]] std::expected<bool, StarException> at_end() override {
            return cursor_.at_end();
        }
        [[nodiscard]] std::expected<void, StarException> seek(StreamOffset offset,
                                                              IOSeek mode) override {
            return cursor_.seek(offset, mode);
        }

        [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException> clone() override {
            return std::make_unique<AssetReader>(*this);
        }
    private:
        FileEntry owner_;
        std::span<std::byte const> bytes_;
        BoundedReadCursor cursor_;
        String name_;
    };

    auto view = checked_view_(path);
    if (!view)
        return std::unexpected(std::move(view.error()));
    return std::make_shared<AssetReader>(*view, path);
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
    files_[path] = std::make_shared<ByteArray const>(std::move(data));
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
