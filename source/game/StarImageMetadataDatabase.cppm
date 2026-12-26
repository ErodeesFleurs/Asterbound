module;
import std;
import star.asset_path;
import star.asset_dependencies;
import star.assets;
import star.format;
import star.image;
import star.list;
import star.rect;
import star.ttl_cache;
import star.vector;
namespace Star {
class ContentRuntime;
class RandomService;

// Entries expire during cleanup or on an asset revision change; callers receive owning values.
class ImageMetadataDatabase {
public:
    ImageMetadataDatabase(ContentRuntime& content, RandomService& random);
    [[nodiscard]] std::expected<Vec2U, StarException> image_size(AssetPath const& path) const;
    [[nodiscard]] std::expected<List<Vec2I>, StarException>
    image_spaces(AssetPath const& path, Vec2F position, float fillLimit, bool flip) const;
    [[nodiscard]] std::expected<RectU, StarException> non_empty_region(AssetPath const& path) const;
    void cleanup() const;
private:
    static std::optional<AssetPath> filter_processing_(AssetPath const& path);
    using ImageLayout = std::pair<Vec2U, PixelFormat>;
    [[nodiscard]] std::expected<ImageLayout, StarException>
    cached_image_layout_(AssetPath const& path, Assets::MediaTrace& trace) const;
    [[nodiscard]] std::expected<ImageLayout, StarException>
    calculate_image_size_(Assets const& assets, AssetPath const& path,
                          Assets::MediaTrace& trace) const;

    struct Revision {
        std::uint64_t generation;
        std::uint64_t epoch;
        bool operator==(Revision const&) const = default;
    };
    [[nodiscard]] Revision revision_(Assets const& assets) const;
    [[nodiscard]] std::expected<std::shared_ptr<Assets const>, StarException>
    cache_assets_(std::unique_lock<std::mutex>& lock) const;

    template <typename T>
    struct Cached {
        using Value = T;
        T value;
        AssetReadScope::Snapshot dependencies;
        Assets::MediaTrace trace;
        T read(Assets::MediaTrace& requestTrace) const {
            AssetReadScope::replay(dependencies);
            requestTrace = trace;
            return value;
        }
    };

    template <typename Cache, typename Scan>
    [[nodiscard]] std::expected<typename Cache::mapped_type::Value, StarException>
    cached_geometry_(Cache& cache, typename Cache::key_type const& key, Scan scan) const;

    using SpacesEntry = std::tuple<AssetPath, Vec2F, float, bool>;

    ContentRuntime& content_;
    mutable std::mutex mutex_;
    mutable std::weak_ptr<Assets const> assets_;
    mutable Revision cachedRevision_{};
    mutable HashTtlCache<AssetPath, Cached<ImageLayout>> sizeCache_;
    mutable HashTtlCache<SpacesEntry, Cached<List<Vec2I>>> spacesCache_;
    mutable HashTtlCache<AssetPath, Cached<RectU>> regionCache_;
};

}  // namespace Star

export module star.image_metadata_database;

export namespace Star {
using ::Star::ImageMetadataDatabase;
}
