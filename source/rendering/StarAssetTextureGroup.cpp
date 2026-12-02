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
    : m_root(root),
      m_textureGroup(std::move(textureGroup)) {
    m_reload_tracker = std::make_shared<TrackerListener>();
    m_reload_subscription = m_root.subscribe_reload(m_reload_tracker);
}

std::expected<TexturePtr, StarException>
AssetTextureGroup::loadTexture(AssetPath const& imagePath) {
    return loadTexture(imagePath, false);
}

std::expected<TexturePtr, StarException> AssetTextureGroup::tryTexture(AssetPath const& imagePath) {
    return loadTexture(imagePath, true);
}

bool AssetTextureGroup::textureLoaded(AssetPath const& imagePath) const {
    return m_textureMap.contains(imagePath);
}

bool AssetTextureGroup::cleanup(std::int64_t textureTimeout) {
    if (m_reload_tracker->consume()) {
        m_textureMap.clear();
        m_textureDeduplicationMap.clear();
        return true;
    } else {
        auto time = std::chrono::time_point_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() + std::chrono::microseconds(500));
        auto timeout = std::chrono::milliseconds(textureTimeout);
        auto interval =
            std::clamp(timeout / 10, std::chrono::milliseconds(0), std::chrono::milliseconds(1000));
        if (time - m_lastCleanup < interval)
            return false;
        m_lastCleanup = time;

        List<std::reference_wrapper<Texture const>> liveTextures;
        filter(m_textureMap, [&](auto const& pair) {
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

        Star::erase_if(m_textureDeduplicationMap, [&](auto const& p) {
            return !std::binary_search(liveTextures.begin(), liveTextures.end(),
                                       std::cref(*p.second), textureLess);
        });
    }
    return false;
}

std::expected<TexturePtr, StarException> AssetTextureGroup::loadTexture(AssetPath const& imagePath,
                                                                        bool tryTexture) {
    if (auto p = m_textureMap.find_ref(imagePath)) {
        p->get().second = std::chrono::time_point_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() + std::chrono::microseconds(500));
        return p->get().first;
    }

    auto assetsResult = m_root.assets();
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
    if (auto existingTexture = m_textureDeduplicationMap.value(image)) {
        auto inserted =
            m_textureMap.add(imagePath, {existingTexture,
                                         std::chrono::time_point_cast<std::chrono::milliseconds>(
                                             std::chrono::steady_clock::now() +
                                             std::chrono::microseconds(500))});
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        return existingTexture;
    } else {
        auto texture = m_textureGroup->create(*image);
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        auto inserted =
            m_textureMap.add(imagePath,
                             {*texture, std::chrono::time_point_cast<std::chrono::milliseconds>(
                                            std::chrono::steady_clock::now() +
                                            std::chrono::microseconds(500))});
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        auto deduplicated = m_textureDeduplicationMap.add(image, *texture);
        if (!deduplicated)
            return std::unexpected(std::move(deduplicated.error()));
        return std::move(*texture);
    }
}

}  // namespace Star
