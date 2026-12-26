module;
import std;
import star.format;
import star.ordered_map;
import star.image;
import star.ref_ptr;
import star.renderer;
import star.resource_budget;
import star.asset_path;
import star.assets;

namespace Star {
class Root;
class ContentRuntime;

// Creates a renderer texture group for textures loaded directly from Assets.
class AssetTextureGroup {
public:
    // Root outlives this group; texture loads resolve its current Assets after reload.
    AssetTextureGroup(Root& root, std::shared_ptr<TextureGroup> textureGroup);

    // Load the given texture into the texture group if it is not loaded, and
    // return the texture pointer.
    [[nodiscard]] std::expected<TexturePtr, StarException> load_texture(AssetPath const& imagePath);

    // If the texture is loaded and ready, returns the texture pointer, otherwise
    // queues the texture using Assets::try_image and returns nullptr.
    [[nodiscard]] std::expected<TexturePtr, StarException> try_texture(AssetPath const& imagePath);

    // Invalidate before drawing. Cleanup still reports the reload to dependent caches.
    bool refresh();
    // Identifies the current image contents across reloads and renderer replacements.
    [[nodiscard]] std::uint64_t revision();
    [[nodiscard]] std::expected<std::int64_t, StarException> texture_timeout();

    // Drop expired paths and then least-recently-used paths to meet the shared
    // cache budget. Asset aliases are charged until the last path expires.
    // Returns true when a reload invalidated the group's texture entries.
    bool cleanup(std::int64_t textureTimeout);
private:
    using TextureTime =
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>;
    struct ImageEntry {
        TexturePtr texture;
        std::uint64_t bytes;
        std::size_t paths = 0;
    };
    // Node references survive rehash. The last path removes its image node.
    using ImageMap = std::unordered_map<std::shared_ptr<Image const>, ImageEntry>;
    struct TextureEntry {
        std::reference_wrapper<ImageMap::value_type> image;
        TextureTime lastUsed;
        // A valid locator can share the fallback's pixels without sharing its failure.
        Assets::MediaTrace trace;
    };

    [[nodiscard]] std::expected<TexturePtr, StarException> load_texture_(AssetPath const& imagePath,
                                                                         bool tryTexture);

    ContentRuntime& content_;
    ResourceBudget const& budget_;
    std::shared_ptr<TextureGroup> textureGroup_;
    TextureCacheUsage usage_;
    ImageMap images_;
    OrderedHashMap<AssetPath, TextureEntry> textureMap_;
    std::weak_ptr<Assets const> traceOwner_;
    std::uint64_t publication_;
    std::uint64_t revision_;
    std::optional<std::int64_t> textureTimeout_;
    bool reloadPending_ = false;
};

}  // namespace Star

export module star.asset_texture_group;

export namespace Star {
using ::Star::AssetTextureGroup;
}
