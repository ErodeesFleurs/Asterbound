module;
import std;
import star.format;
import star.byte_array;

import star.json;
import star.io_device;
import star.asset_source;
import star.memory_asset_source;
import star.string;

namespace Star {

class Logger;
class Assets;

class DirectoryAssetSource : public AssetSource {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    DirectoryAssetSource(ConstructionKey, String baseDirectory);
    DirectoryAssetSource(DirectoryAssetSource const&) = delete;
    DirectoryAssetSource& operator=(DirectoryAssetSource const&) = delete;

    // Ignore matching files, not directories. Patterns are reached in declaration order.
    [[nodiscard]] static std::expected<std::shared_ptr<DirectoryAssetSource>, StarException>
    create(Logger& logger, String baseDirectory, StringList const& ignorePatterns = {});

    JsonObject const& metadata() const& override;
    JsonObject const& metadata() const&& = delete;
    std::size_t size() const override;
    StringList asset_paths() const override;
    // The scanned path index stays fixed throughout this source's lifetime.
    std::span<String const> path_view() const&;
    std::span<String const> path_view() const&& = delete;
    bool contains(String const& path) const override;
    [[nodiscard]] std::expected<StreamOffset, StarException> file_size(String const& path) override;
    std::optional<String> missing_file_path(String const& path) const override;

    [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException>
    open(String const& path) override;
    [[nodiscard]] std::expected<ByteArray, StarException> read(String const& path) override;

    // Converts an asset path to the path on the filesystem
    [[nodiscard]] std::expected<String, StarException> to_filesystem(String const& path) const;

    // Update metadata file or add a new one.
    [[nodiscard]] std::expected<void, StarException> set_metadata(JsonObject metadata);
private:
    friend class Assets;
    Snapshot snapshot_() const& override {
        return frozen_ ? frozen_->snapshot_() : Snapshot{};
    }
    [[nodiscard]] std::expected<void, StarException> freeze_(asset_source_detail::BlobStore& store,
                                                             AssetIndexStats& stats);
    [[nodiscard]] std::expected<std::shared_ptr<AssetBlob const>, StarException>
    capture_(String const& path, asset_source_detail::BlobStore& store,
             AssetIndexStats& stats) const;
    [[nodiscard]] static std::expected<std::shared_ptr<DirectoryAssetSource>, StarException>
    refresh_(std::shared_ptr<DirectoryAssetSource> const& previous, StringList const& changes,
             StringList const& ignorePatterns, asset_source_detail::BlobStore& store,
             AssetIndexStats& stats);
    bool same_snapshot_(DirectoryAssetSource const& other) const;
    [[nodiscard]] std::expected<ByteArray, StarException> read_disk_(String const& path) const;
    [[nodiscard]] static std::expected<std::shared_ptr<DirectoryAssetSource>, StarException>
    scan_source_(Logger& logger, String baseDirectory,
                 std::optional<std::reference_wrapper<StringList const>> ignorePatterns,
                 bool watchable = false);
    [[nodiscard]] std::expected<void, StarException>
    finish_paths_(StringList const& ignorePatterns, String const& cache, AssetIndexStats& stats);
    [[nodiscard]] std::expected<void, StarException>
    visit_paths_(PathVisitor const& visit) const override;
    [[nodiscard]] std::expected<void, StarException>
    scan_(Logger& logger, std::optional<std::reference_wrapper<StringList const>> ignorePatterns);

    String baseDirectory_;
    String watchRoot_;
    std::uint64_t scannedDirectories_ = 0;
    ContentHash metadataHash_;
    bool usesDotMetadata_ = false;
    JsonObject metadata_;
    StringList assetPaths_;
    std::optional<MemoryAssetSource> frozen_;
};

}  // namespace Star

export module star.directory_asset_source;

export namespace Star {
using ::Star::DirectoryAssetSource;
}
