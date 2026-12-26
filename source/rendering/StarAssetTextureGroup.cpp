import std;
import star.format;
import star.json;
import star.string;
import star.asset_path;
import star.content_runtime;
import star.ordered_map;
import star.resource_budget;
import star.ref_ptr;
import star.image;
import star.renderer;
import star.asset_texture_group;
import star.assets;
import star.root;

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
    : content_(root.content()),
      budget_(root.resource_budget()),
      textureGroup_(std::move(textureGroup)),
      usage_(root.resource_ledger(), TextureCacheUsage::Kind::Texture),
      publication_(content_.publication()),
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
    auto const publication = content_.publication();
    if (publication_ == publication)
        return false;
    publication_ = publication;
    textureMap_.clear();
    traceOwner_.reset();
    images_.clear();
    usage_.clear();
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
    auto binding = content_.pin();
    refresh();
    if (!textureTimeout_) {
        auto assets = binding.snapshot().get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/rendering.config:textureTimeout");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto timeout = config->as<std::int64_t>();
        if (!timeout)
            return std::unexpected(std::move(timeout.error()));
        textureTimeout_ = *timeout;
    }
    return *textureTimeout_;
}

bool AssetTextureGroup::cleanup(std::int64_t textureTimeout) {
    refresh();
    auto reloaded = std::exchange(reloadPending_, false);
    auto allowance = usage_.allowance(budget_);
    auto now = texture_time();
    auto timeout = std::chrono::milliseconds(textureTimeout);
    while (!textureMap_.empty()) {
        auto path = textureMap_.begin();
        // A reload notification must not age out the new publication's fresh entries.
        if (budget_.textureBytes && usage_.bytes() <= allowance &&
            (reloaded || now - path->second.lastUsed < timeout))
            break;
        auto& image = path->second.image.get();
        textureMap_.erase(path);
        if (!--image.second.paths) {
            usage_.evict(image.second.bytes);
            images_.erase(image.first);
        }
    }
    usage_.publish();
    return reloaded;
}

std::expected<TexturePtr, StarException>
AssetTextureGroup::load_texture_(AssetPath const& imagePath, bool tryTexture) {
    refresh();
    if (auto cached = textureMap_.find(imagePath); cached != textureMap_.end()) {
        usage_.hit();
        cached->second.lastUsed = texture_time();
        textureMap_.move_to_back(cached);
        auto texture = cached->second.image.get().second.texture;
        if (cached->second.trace) {
            // A log sink can evict the path and its image during delivery.
            auto trace = cached->second.trace;
            if (auto assets = traceOwner_.lock()) {
                auto reported = assets->report_media_request(trace, imagePath);
                if (!reported)
                    return std::unexpected(std::move(reported.error()));
            }
        }
        return texture;
    }

    // Hits need only the publication check. A miss may have crossed a
    // publication boundary since that check; load and insert under one pin.
    auto binding = content_.pin();
    refresh();
    auto assetsResult = binding.snapshot().get<Assets>();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto const& assets = *assetsResult;
    Assets::MediaTrace trace;
    auto imageResult = assets->image_for_cache(imagePath, tryTexture, trace);
    if (!imageResult)
        return std::unexpected(std::move(imageResult.error()));
    auto image = std::move(*imageResult);
    if (!image)
        return TexturePtr{};
    if (trace) {
        refresh();
        traceOwner_ = assets;
    }

    // Frame aliases share the same Image. Retain it until the last path expires.
    auto entry = images_.find(image);
    if (entry == images_.end()) {
        usage_.miss();
        auto created = textureGroup_->create_immutable(image);
        if (!created)
            return std::unexpected(std::move(created.error()));
        auto bytes = texture_payload_bytes(*image);
        entry = images_.emplace(std::move(image), ImageEntry{std::move(*created), bytes}).first;
        usage_.retain(bytes);
    } else {
        usage_.hit();
    }
    auto [path, inserted] =
        textureMap_.insert(imagePath, {std::ref(*entry), texture_time(), std::move(trace)});
    // Reporting a fallback on a miss can itself populate this path.
    if (inserted)
        ++entry->second.paths;
    return path->second.image.get().second.texture;
}

}  // namespace Star
