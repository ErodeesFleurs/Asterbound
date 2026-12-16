import std;
import star.format;
import star.json;
import star.string;
import star.asset_path;
import star.content_runtime;
import star.map;
import star.list;
import star.hash;
import star.ref_ptr;
import star.image;
import star.renderer;
import star.asset_texture_group;
import star.assets;
import star.root;
import star.algorithm;

namespace Star {
namespace {
std::uint64_t next_texture_revision() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

auto texture_time() {
    return std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
}
}  // namespace

AssetTextureGroup::AssetTextureGroup(Root& root, std::shared_ptr<TextureGroup> textureGroup)
    : root_(root),
      textureGroup_(std::move(textureGroup)),
      publication_(root_.assets_generation()),
      revision_(next_texture_revision()) {}

std::expected<TexturePtr, StarException>
AssetTextureGroup::load_texture(AssetPath const& imagePath) {
    return load_texture_(imagePath, false);
}

std::expected<TexturePtr, StarException>
AssetTextureGroup::try_texture(AssetPath const& imagePath) {
    return load_texture_(imagePath, true);
}

bool AssetTextureGroup::refresh() {
    // A notification alone cannot identify which generation this frame is using.
    auto const publication = root_.assets_generation();
    if (publication_ == publication)
        return false;
    publication_ = publication;
    textureMap_.clear();
    textureDeduplicationMap_.clear();
    textureTimeout_.reset();
    revision_ = next_texture_revision();
    reloadPending_ = true;
    return true;
}

std::uint64_t AssetTextureGroup::revision() {
    refresh();
    return revision_;
}

std::expected<std::int64_t, StarException> AssetTextureGroup::texture_timeout() {
    auto binding = root_.content().pin();
    refresh();
    if (!textureTimeout_) {
        auto assets = root_.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/rendering.config:textureTimeout");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto timeout = config->to_int();
        if (!timeout)
            return std::unexpected(std::move(timeout.error()));
        textureTimeout_ = *timeout;
    }
    return *textureTimeout_;
}

bool AssetTextureGroup::cleanup(std::int64_t textureTimeout) {
    refresh();
    if (std::exchange(reloadPending_, false))
        return true;

    using namespace std::chrono;
    auto now = texture_time();
    auto timeout = milliseconds(textureTimeout);
    auto interval = std::clamp(timeout / 10, milliseconds(0), milliseconds(1000));
    if (now - lastCleanup_ < interval)
        return false;
    lastCleanup_ = now;

    auto previousSize = textureMap_.size();
    Star::erase_if(textureMap_,
                   [&](auto const& entry) { return now - entry.second.lastUsed >= timeout; });
    if (textureMap_.size() == previousSize)
        return false;
    if (textureMap_.empty()) {
        textureDeduplicationMap_.clear();
        return false;
    }

    // Only surviving paths count, not references held by submitted draws.
    List<std::reference_wrapper<Texture const>> liveTextures;
    liveTextures.reserve(textureMap_.size());
    for (auto const& [path, entry] : textureMap_)
        liveTextures.push_back(std::cref(*entry.texture));
    auto textureLess = [](auto const& lhs, auto const& rhs) {
        return std::less<Texture const*>{}(std::addressof(lhs.get()), std::addressof(rhs.get()));
    };
    std::sort(liveTextures.begin(), liveTextures.end(), textureLess);
    Star::erase_if(textureDeduplicationMap_, [&](auto const& entry) {
        return !std::binary_search(liveTextures.begin(), liveTextures.end(),
                                   std::cref(*entry.second), textureLess);
    });
    return false;
}

std::expected<TexturePtr, StarException>
AssetTextureGroup::load_texture_(AssetPath const& imagePath, bool tryTexture) {
    auto binding = root_.content().pin();
    refresh();
    if (auto cached = textureMap_.find_ref(imagePath)) {
        auto& entry = cached->get();
        entry.lastUsed = texture_time();
        return entry.texture;
    }

    auto assetsResult = root_.assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto const& assets = *assetsResult;
    auto imageResult = tryTexture ? assets->try_image(imagePath) : assets->image(imagePath);
    if (!imageResult)
        return std::unexpected(std::move(imageResult.error()));
    auto image = std::move(*imageResult);
    if (!image)
        return TexturePtr{};

    // Frame aliases share the same Image. Retain it until the last path expires.
    auto texture = textureDeduplicationMap_.value(image);
    bool createTexture = !texture;
    if (createTexture) {
        auto created = textureGroup_->create(*image);
        if (!created)
            return std::unexpected(std::move(created.error()));
        texture = std::move(*created);
    }
    auto inserted = textureMap_.add(imagePath, {texture, texture_time()});
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    if (createTexture) {
        auto added = textureDeduplicationMap_.add(std::move(image), texture);
        if (!added) {
            textureMap_.remove(imagePath);
            return std::unexpected(std::move(added.error()));
        }
    }
    return texture;
}

}  // namespace Star
