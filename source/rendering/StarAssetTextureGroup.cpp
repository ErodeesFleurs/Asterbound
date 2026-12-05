import std;
import star.format;
import star.json;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.string;
import star.bi_map;
import star.listener;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;

import star.image;
import star.renderer;
import star.asset_texture_group;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

import star.image_metadata_database;

import star.algorithm;
namespace Star {

AssetTextureGroup::AssetTextureGroup(Root& root, std::shared_ptr<TextureGroup> textureGroup)
    : root_(root),
      textureGroup_(std::move(textureGroup)) {
    reloadTracker_ = std::make_shared<TrackerListener>();
    reloadSubscription_ = root_.subscribe_reload(reloadTracker_);
}

std::expected<TexturePtr, StarException>
AssetTextureGroup::load_texture(AssetPath const& imagePath) {
    return load_texture_(imagePath, false);
}

std::expected<TexturePtr, StarException>
AssetTextureGroup::try_texture(AssetPath const& imagePath) {
    return load_texture_(imagePath, true);
}

bool AssetTextureGroup::texture_loaded(AssetPath const& imagePath) const {
    return textureMap_.contains(imagePath);
}

bool AssetTextureGroup::cleanup(std::int64_t textureTimeout) {
    if (reloadTracker_->consume()) {
        textureMap_.clear();
        textureDeduplicationMap_.clear();
        return true;
    } else {
        auto time = std::chrono::time_point_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() + std::chrono::microseconds(500));
        auto timeout = std::chrono::milliseconds(textureTimeout);
        auto interval =
            std::clamp(timeout / 10, std::chrono::milliseconds(0), std::chrono::milliseconds(1000));
        if (time - lastCleanup_ < interval)
            return false;
        lastCleanup_ = time;

        List<std::reference_wrapper<Texture const>> liveTextures;
        filter(textureMap_, [&](auto const& pair) {
            if (time - pair.second.second < timeout) {
                liveTextures.push_back(std::cref(*pair.second.first));
                return true;
            }
            return false;
        });

        auto textureLess = [](auto const& lhs, auto const& rhs) {
            return std::less<Texture const*>{}(std::addressof(lhs.get()),
                                               std::addressof(rhs.get()));
        };
        std::sort(liveTextures.begin(), liveTextures.end(), textureLess);

        Star::erase_if(textureDeduplicationMap_, [&](auto const& p) {
            return !std::binary_search(liveTextures.begin(), liveTextures.end(),
                                       std::cref(*p.second), textureLess);
        });
    }
    return false;
}

std::expected<TexturePtr, StarException>
AssetTextureGroup::load_texture_(AssetPath const& imagePath, bool tryTexture) {
    if (auto p = textureMap_.find_ref(imagePath)) {
        p->get().second = std::chrono::time_point_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() + std::chrono::microseconds(500));
        return p->get().first;
    }

    auto assetsResult = root_.assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = *assetsResult;
    auto imageResult = tryTexture ? assets->try_image(imagePath) : assets->image(imagePath);
    if (!imageResult)
        return std::unexpected(std::move(imageResult.error()));
    auto image = std::move(*imageResult);
    if (!image)
        return TexturePtr{};

    // Assets will return the same image ptr if two different asset paths point
    // to the same underlying cached image.  We should not make duplicate entries
    // in the texture group for these, so we keep track of the image pointers
    // returned to deduplicate them.
    if (auto existingTexture = textureDeduplicationMap_.value(image)) {
        auto inserted =
            textureMap_.add(imagePath, {existingTexture,
                                        std::chrono::time_point_cast<std::chrono::milliseconds>(
                                            std::chrono::steady_clock::now() +
                                            std::chrono::microseconds(500))});
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        return existingTexture;
    } else {
        auto texture = textureGroup_->create(*image);
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        auto inserted =
            textureMap_.add(imagePath,
                            {*texture, std::chrono::time_point_cast<std::chrono::milliseconds>(
                                           std::chrono::steady_clock::now() +
                                           std::chrono::microseconds(500))});
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        auto deduplicated = textureDeduplicationMap_.add(image, *texture);
        if (!deduplicated)
            return std::unexpected(std::move(deduplicated.error()));
        return std::move(*texture);
    }
}

}  // namespace Star
