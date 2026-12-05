module;
import std;
import star.format;
import star.json;

import star.string;
import star.map;
import star.bi_map;
import star.thread;
import star.listener;
import star.image;
import star.ref_ptr;
import star.renderer;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;

namespace Star {
class Root;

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

    // Has the texture been loaded?
    bool texture_loaded(AssetPath const& imagePath) const;

    // Frees textures unused for textureTimeout milliseconds (configuration units).
    // Full scans are spaced by one tenth of that timeout, capped at one second.
    // Root reloads clear the group immediately, regardless of that interval.
    // Returns true when a reload invalidated the group's texture entries.
    bool cleanup(std::int64_t textureTimeout);
private:
    // Returns the texture parameters.  If tryTexture is true, then returns none
    // if the texture is not loaded, and queues it, otherwise loads texture
    // immediately
    [[nodiscard]] std::expected<TexturePtr, StarException> load_texture_(AssetPath const& imagePath,
                                                                         bool tryTexture);

    Root& root_;
    std::shared_ptr<TextureGroup> textureGroup_;
    HashMap<AssetPath, std::pair<TexturePtr, std::chrono::time_point<std::chrono::steady_clock,
                                                                     std::chrono::milliseconds>>>
        textureMap_;
    HashMap<std::shared_ptr<Image const>, TexturePtr> textureDeduplicationMap_;
    std::shared_ptr<TrackerListener> reloadTracker_;
    ListenerSubscription reloadSubscription_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> lastCleanup_{};
};

}  // namespace Star

export module star.asset_texture_group;

export namespace Star {
using ::Star::AssetTextureGroup;
}
