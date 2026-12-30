import std;
import star.format;
import star.json;
import star.json_schema;
import star.string;
import star.list;
import star.map;
import star.image;
import star.bi_map;
import star.ref_ptr;
import star.renderer;
import star.resource_budget;
import star.math_common;

import star.vector;
import star.rect;
namespace Star {

bool Renderer::shared_texture_scriptable(String const& name) const {
    if (!textureRegistry)
        return false;
    auto it = textureRegistry->scriptable.find(name);
    return it != textureRegistry->scriptable.end() && it->second;
}

std::expected<void, StarException> Renderer::set_shared_texture(String const& name,
                                                                ImageView const& image) {
    if (!textureRegistry || !textureRegistry->scriptable.contains(name))
        return std::unexpected(RendererException::format("Unknown shared texture '{}'", name));
    auto limit = textureRegistry->dimensionLimit;
    auto bytes = Image::size_bytes(image.size, image.format);
    if (image.empty() || image.size.x() > limit || image.size.y() > limit || !bytes ||
        image.data.size() != *bytes)
        return std::unexpected(
            RendererException::format("Invalid shared texture '{}' image", name));
    return publish_texture(name, image);
}

TextureCacheUsage::TextureCacheUsage(std::shared_ptr<ResourceLedger> ledger, Kind kind)
    : ledger_(std::move(ledger)),
      kind_(kind) {}

TextureCacheUsage::~TextureCacheUsage() {
    clear();
}

ResourceUsage TextureCacheUsage::charge_(std::uint64_t bytes) const {
    return kind_ == Kind::Glyph ? ResourceUsage{.glyphBytes = bytes}
                                : ResourceUsage{.textureBytes = bytes};
}

std::uint64_t TextureCacheUsage::allowance(ResourceBudget const& budget) const {
    auto limit = kind_ == Kind::Glyph ? budget.glyphBytes : budget.textureBytes;
    if (!limit)
        return 0;
    auto total = ledger_->usage();
    auto others = (kind_ == Kind::Glyph ? total.glyphBytes : total.textureBytes) - published_;
    return limit > others ? limit - others : 0;
}

void TextureCacheUsage::retain(std::uint64_t bytes) {
    bytes_ += bytes;
    published_ += bytes;
    if (bytes)
        ledger_->add(charge_(bytes));
}

void TextureCacheUsage::evict(std::uint64_t bytes) {
    bytes_ -= bytes;
    ++events_.evictions;
}

void TextureCacheUsage::publish() {
    if (published_ != bytes_) {
        ledger_->remove(charge_(published_ - bytes_));
        published_ = bytes_;
    }
    if (events_.hits || events_.misses || events_.evictions)
        ledger_->add(std::exchange(events_, {}));
}

void TextureCacheUsage::clear() {
    bytes_ = 0;
    publish();
}

std::uint64_t texture_payload_bytes(Image const& image) noexcept {
    auto format = image.pixel_format();
    auto stride = format == PixelFormat::RGB_F || format == PixelFormat::RGBA_F ? 16u : 4u;
    return std::uint64_t(image.size()[0]) * image.size()[1] * stride;
}

std::uint64_t legacy_shader_source_fingerprint(std::string_view source) noexcept {
    std::uint64_t fingerprint = 14695981039346656037ull;
    for (std::size_t i = 0; i < source.size(); ++i) {
        auto byte = static_cast<unsigned char>(source[i]);
        if (byte == '\r' && i + 1 < source.size() && source[i + 1] == '\n')
            continue;
        fingerprint ^= byte;
        fingerprint *= 1099511628211ull;
    }
    return fingerprint;
}

namespace {
template <std::floating_point T>
std::expected<void, StarException> validate_output_levels(T exposure, T paperWhite, T peak) {
    if (!is_finite(exposure) || exposure < -10 || exposure > 10)
        return std::unexpected(
            RendererException("renderExposure must be finite and between -10 and 10 EV"));
    if (!is_finite(paperWhite) || paperWhite < 80 || paperWhite > 500)
        return std::unexpected(
            RendererException("hdrPaperWhite must be finite and between 80 and 500 nits"));
    if (!is_finite(peak) || peak < paperWhite || peak > 10000)
        return std::unexpected(RendererException(
            "hdrPeakLuminance must be finite, at least hdrPaperWhite and at most 10000 nits"));
    return {};
}
}  // namespace

std::expected<void, StarException>
validate_render_output_settings(RenderOutputSettings const& settings) {
    switch (settings.mode) {
        case RenderOutputMode::Legacy:
        case RenderOutputMode::Sdr:
        case RenderOutputMode::Hdr10:
            return validate_output_levels(settings.exposure, settings.paperWhiteNits,
                                          settings.peakNits);
    }
    return std::unexpected(RendererException("renderOutput must be legacy, sdr or hdr10"));
}

std::expected<RenderOutputSettings, StarException>
render_output_settings_from_json(Json const& config) {
    auto name = config.get<String>("renderOutput");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto mode = enum_value<RENDER_OUTPUT_MODE_NAMES>(*name);
    if (!mode)
        return std::unexpected(RendererException("renderOutput must be legacy, sdr or hdr10"));
    struct Levels {
        double exposure, paperWhite, peak;
    } levels;
    constexpr auto LEVELS =
        json_read_schema(json_fields::read_required("renderExposure", &Levels::exposure),
                         json_fields::read_required("hdrPaperWhite", &Levels::paperWhite),
                         json_fields::read_required("hdrPeakLuminance", &Levels::peak));
    if (auto result = LEVELS.read_into(config, levels); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = validate_output_levels(levels.exposure, levels.paperWhite, levels.peak);
        !result)
        return std::unexpected(std::move(result.error()));
    return RenderOutputSettings{*mode, static_cast<float>(levels.exposure),
                                static_cast<float>(levels.paperWhite),
                                static_cast<float>(levels.peak)};
}

std::expected<double, StarException> validated_render_fps_limit(Json const& value) {
    auto rate = value.as<double>();
    if (!rate)
        return rate;
    // Exact signed zero is unlimited. Positive values must survive the
    // controller's double-to-float-to-double path, including denormal flushing.
    // Materialize the integer representation so Clang cannot fold the zero
    // test into a floating comparison that treats subnormals as zero under DAZ.
    auto const volatile rateBits = std::bit_cast<std::uint64_t>(*rate);
    auto const bits = rateBits;
    constexpr auto MAX_RATE =
        std::bit_cast<std::uint64_t>(static_cast<double>(std::numeric_limits<float>::max()));
    if ((bits << 1) == 0)
        return *rate;
    if (bits <= MAX_RATE) {
        constexpr auto MIN_NORMAL_RATE =
            std::bit_cast<std::uint64_t>(static_cast<double>(std::numeric_limits<float>::min()));
        if (bits >= MIN_NORMAL_RATE)
            return *rate;
        // Materialize the float; otherwise the compiler can replace the
        // round trip with a double comparison that ignores denormal flushing.
        float const volatile controllerRate = static_cast<float>(*rate);
        if (static_cast<double>(controllerRate) > 0.0)
            return *rate;
    }
    return std::unexpected(RendererException(
        "renderFpsLimit must be zero (unlimited) or a finite positive rate that remains "
        "positive after conversion to float"));
}

std::expected<List<std::string_view>, StarException>
RenderPreferences::observe(Json const& config) {
    auto snapshot = config.object_ref();
    if (!snapshot)
        return std::unexpected(std::move(snapshot.error()));
    List<std::string_view> rejected;
    auto const& currentObject = snapshot->get();
    if (std::addressof(currentObject) == observed_.get())
        return rejected;

    auto changed = [&](std::string_view key) {
        if (!observed_)
            return true;
        auto current = currentObject.find(key);
        auto old = observed_->find(key);
        if (current == currentObject.end() || old == observed_->end())
            return (current == currentObject.end()) != (old == observed_->end());
        auto const& value = current->second;
        if (value.type() != old->second.type())
            return true;
        // No preference accepts containers. Do not traverse malformed JSON trees
        // (or re-diagnose one) because an unrelated config key changed.
        if (value.is_type(Json::Type::Array) || value.is_type(Json::Type::Object))
            return false;
        if (value.is_type(Json::Type::Float))
            return std::bit_cast<std::uint64_t>(*value.as<double>()) !=
                   std::bit_cast<std::uint64_t>(*old->second.as<double>());
        return value != old->second;
    };
    auto accept = [&](std::string_view key, auto parsed, auto& destination) {
        if (parsed)
            destination = *parsed;
        else
            rejected.push_back(key);
    };
    if (changed("renderOutput") || changed("renderExposure") || changed("hdrPaperWhite") ||
        changed("hdrPeakLuminance")) {
        auto requested = render_output_settings_from_json(config);
        if (requested)
            outputNotice.clear();
        accept("renderOutput/renderExposure/hdrPaperWhite/hdrPeakLuminance", std::move(requested),
               output);
    }
    if (changed("renderFpsLimit"))
        accept("renderFpsLimit", config.get("renderFpsLimit").and_then(validated_render_fps_limit),
               fpsLimit);
    if (changed("vsync"))
        accept("vsync", config.get<bool>("vsync"), vsync);
    if (changed("hdr"))
        accept("hdr", config.get<bool>("hdr", true), hdr);
    auto boolean = [&](std::string_view key, bool fallback, bool& destination) {
        if (changed(key))
            accept(key, config.get<bool>(key, fallback), destination);
    };
    boolean("worldInterpolation", true, worldInterpolation);
    boolean("antiAliasing", false, antiAliasing);
    boolean("limitTextureAtlasSize", false, limitTextureAtlasSize);
    boolean("useMultiTexturing", true, useMultiTexturing);
    boolean("hardwareCursor", true, hardwareCursor);
    auto scale = [&](std::string_view key, double fallback, double minimum, double maximum,
                     float& destination, bool autoScale = false) {
        if (!changed(key))
            return;
        auto value = config.get<double>(key, fallback);
        if (value && is_finite(*value) &&
            ((autoScale && *value == 0) || (*value >= minimum && *value <= maximum)))
            destination = static_cast<float>(*value);
        else
            rejected.push_back(key);
    };
    scale("interfaceScale", 0, 0.25, 64, interfaceScale, true);
    scale("zoomLevel", 3, 0.25, 1000000, zoomLevel);
    scale("cameraSpeedFactor", 1, 0.01, 30, cameraSpeedFactor);
    observed_ = *config.object_ptr();
    return rejected;
}

std::expected<void, StarException>
RenderPreferences::apply_output(Renderer& renderer, RenderOutputSettings const& requested) {
    if (appliedOutput_ != requested) {
        if (auto result = renderer.set_output_settings(requested); !result) {
            if (result.error().is<OutputPreferenceRejected>()) {
                output = appliedOutput_.value_or(RenderOutputSettings{});
                appliedOutput_ = output;
                outputNotice = String(result.error().what());
            }
            return std::unexpected(std::move(result.error()));
        }
        appliedOutput_ = requested;
        outputNotice.clear();
    }
    if (&output != &requested)
        output = requested;
    return {};
}

std::expected<void, StarException> RenderPreferences::apply_frame_settings(Renderer& renderer) {
    // Leave Begin queued until the first real dependency, rather than waiting
    // for a GPU slot before the client can prepare the scene.
    std::pair requested{antiAliasing ? 4u : 0u, hdr};
    if (appliedFrameSettings_ == requested)
        return {};
    // Sampling can succeed before HDR fails. Neither pair is then authoritative.
    appliedFrameSettings_.reset();
    if (auto result = renderer.set_frame_settings(requested.first, requested.second); !result)
        return result;
    appliedFrameSettings_ = requested;
    return {};
}

RenderQuad::RenderQuad(Vec2F posA, Vec2F posB, Vec2F posC, Vec2F posD, Vec4B color, float param1)
    : texture() {
    a = {posA, {0, 0}, color, param1};
    b = {posB, {0, 0}, color, param1};
    c = {posC, {0, 0}, color, param1};
    d = {posD, {0, 0}, color, param1};
}

RenderQuad::RenderQuad(TexturePtr tex, Vec2F minPosition, float textureScale, Vec4B color,
                       float param1)
    : texture(std::move(tex)) {
    Vec2F size(texture->size());
    set_textured_rectangle_(minPosition, minPosition + size * textureScale, size, color, param1);
}

RenderQuad::RenderQuad(TexturePtr tex, RectF const& screenCoords, Vec4B color, float param1)
    : texture(std::move(tex)) {
    Vec2F size(texture->size());
    set_textured_rectangle_(screenCoords.min(), screenCoords.max(), size, color, param1);
}

RenderQuad::RenderQuad(TexturePtr tex, Vec2F posA, Vec2F uvA, Vec2F posB, Vec2F uvB, Vec2F posC,
                       Vec2F uvC, Vec2F posD, Vec2F uvD, Vec4B color, float param1)
    : texture(std::move(tex)),
      a{posA, uvA, color, param1},
      b{posB, uvB, color, param1},
      c{posC, uvC, color, param1},
      d{posD, uvD, color, param1} {}

RenderQuad::RenderQuad(TexturePtr tex, RenderVertex vA, RenderVertex vB, RenderVertex vC,
                       RenderVertex vD)
    : texture(std::move(tex)),
      a(vA),
      b(vB),
      c(vC),
      d(vD) {}

RenderQuad::RenderQuad(RectF const& rect, Vec4B color, float param1)
    : a{rect.min(), {}, color, param1},
      b{{rect.x_max(), rect.y_min()}, {}, color, param1},
      c{rect.max(), {}, color, param1},
      d{{rect.x_min(), rect.y_max()}, {}, color, param1} {}

void RenderQuad::set_textured_rectangle_(Vec2F screenA, Vec2F screenC, Vec2F textureSize,
                                         Vec4B color, float param1) {
    a = {screenA, {}, color, param1};
    b = {{screenC.x(), screenA.y()}, {textureSize.x(), 0}, color, param1};
    c = {screenC, textureSize, color, param1};
    d = {{screenA.x(), screenC.y()}, {0, textureSize.y()}, color, param1};
}

RenderTriangle::RenderTriangle(Vec2F posA, Vec2F posB, Vec2F posC, Vec4B color, float param1)
    : texture() {
    a = {posA, {0, 0}, color, param1};
    b = {posB, {0, 0}, color, param1};
    c = {posC, {0, 0}, color, param1};
}

std::expected<void, StarException> Renderer::render_embers(std::span<EmberPose const> poses,
                                                           Vec2F center, float scale,
                                                           float pixelRatio) {
    auto viewport = RectF::with_size({}, center * 2);
    for (auto const& pose : poses) {
        auto position = pose.offset * scale + center;
        auto radius = Vec2F::filled(std::abs(pose.size) * pixelRatio * 0.5f);
        RectF bounds(position - radius, position + radius);
        if (viewport.intersects(bounds, false))
            immediate_primitives().emplace_back(std::in_place_type<RenderQuad>, bounds, pose.color,
                                                float(pose.lit));
    }
    return {};
}

std::expected<void, StarException> Renderer::render_terrain_bounce(unsigned dirtyMask) {
    constexpr float PATCH = 96;
    for (unsigned i = 0; i < 4; ++i)
        if (dirtyMask & (1u << i)) {
            auto y = PATCH * static_cast<float>(i);
            render(render_flat_rect(RectF(0, y, PATCH, y + PATCH), Vec4B::filled(255)));
        }
    return {};
}

RenderQuad render_flat_rect(RectF const& rect, Vec4B color, float param1) {
    return RenderQuad(rect, color, param1);
}

}  // namespace Star
