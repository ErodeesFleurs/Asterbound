import std;
import star.json;
import star.json_codec;
import star.format;
import star.json_extra;
import star.color;
import star.list;
import star.rect;
import star.directives;
import star.vector;
import star.poly;
import star.game_types;
import star.string;
import star.asset_path;
import star.random;
import star.perlin;
import star.random_point;
import star.lexical_cast;
import star.math_common;
import star.parallax;
import star.sky_types;
import star.sky_parameters;
import star.sky_render_data;
import star.world_render_data;
import star.ref_ptr;
import star.renderer;
import star.asset_texture_group;
import star.environment_painter;
import star.root;
import star.content_runtime;

import star.world_camera;

import star.static_random;
import star.matrix3;
namespace Star {

EnvironmentPainter::EnvironmentPainter(ConstructionKey, Root& root,
                                       std::shared_ptr<Renderer> renderer, PerlinF&& rayPerlin)
    : content_(root.content()),
      random_(root.presentation_random()),
      renderer_(std::move(renderer)),
      rayPerlin_(std::move(rayPerlin)) {}

std::expected<std::shared_ptr<EnvironmentPainter>, StarException>
EnvironmentPainter::create(Root& root, std::shared_ptr<Renderer> renderer) {
    auto textureGroup = renderer->create_texture_group(TextureGroupSize::Large);
    if (!textureGroup)
        return std::unexpected(std::move(textureGroup.error()));
    auto rayPerlin =
        PerlinF::create(PerlinType::Perlin, 1, RAY_PERLIN_FREQUENCY, RAY_PERLIN_AMPLITUDE, 0, 2, 2,
                        root.presentation_random().next_u64());
    if (!rayPerlin)
        return std::unexpected(std::move(rayPerlin.error()));
    auto painter = std::make_shared<EnvironmentPainter>(ConstructionKey{}, root,
                                                        std::move(renderer), std::move(*rayPerlin));
    painter->textureGroup_ = std::make_shared<AssetTextureGroup>(root, std::move(*textureGroup));
    return painter;
}

void EnvironmentPainter::update(float dt) {
    // Retain an unwrapped interval so a rollover never sweeps backwards.
    previousTimer_ = std::fmod(timer_, RAY_TIMER_PERIOD);
    timer_ = previousTimer_ + dt;
}

std::expected<std::int64_t, StarException> EnvironmentPainter::begin_frame() {
    auto binding = content_.pin();
    auto timeout = textureGroup_->texture_timeout();
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    textureGroup_->cleanup(*timeout);
    return *timeout;
}

void EnvironmentPainter::refresh_fields_() {
    // Either pass can draw retained handles without looking up a texture. A
    // standalone pass may run after begin_frame's publication has retired.
    auto const revision = textureGroup_->revision();
    if (revision != fieldRevision_) {
        starField_.reset();
        debrisCache_.reset();
        fieldRevision_ = revision;
    }
}

std::expected<void, StarException>
EnvironmentPainter::render_environment(Vec2F screenSize, float fieldRatio, float orbiterRatio,
                                       SkyRenderData const& sky, BackOrbiters order) {
    auto binding = content_.pin();
    if (auto result = render_stars(fieldRatio, screenSize, sky); !result)
        return result;
    if (auto result = render_debris_fields(fieldRatio, screenSize, sky); !result)
        return result;
    if (order == BackOrbiters::BehindHorizon) {
        if (auto result = render_back_orbiters(orbiterRatio, screenSize, sky); !result)
            return result;
    }
    if (auto result = render_planet_horizon(orbiterRatio, screenSize, sky); !result)
        return result;
    if (auto result = render_sky(screenSize, sky); !result)
        return result;
    // Both orbiter passes flush even when empty; no extra caller flush is needed.
    if (auto result = render_front_orbiters(orbiterRatio, screenSize, sky); !result)
        return result;
    if (order == BackOrbiters::InFrontOfSky)
        return render_back_orbiters(orbiterRatio, screenSize, sky);
    return {};
}

namespace {
template <typename T>
void prepare_field_area(Polygon<T>& area, Rect<T> const& bounds, Vector<T, 2> const& center,
                        float rotation) {
    // Reuse the four vertices while mapping the padded viewport back to the random grid.
    area.vertices().assign({bounds.min(),
                            {bounds.x_max(), bounds.y_min()},
                            bounds.max(),
                            {bounds.x_min(), bounds.y_max()}});
    if (rotation != 0)
        area.rotate(-rotation, center);
}
}  // namespace

std::expected<void, StarException> EnvironmentPainter::render_stars(float pixelRatio,
                                                                    Vec2F const& screenSize,
                                                                    SkyRenderData const& sky) {
    auto binding = content_.pin();
    refresh_fields_();
    bool hyper = sky.type == SkyType::Warp;
    if (starField_ && (starField_->definition != sky.definition || starField_->hyper != hyper))
        starField_.reset();

    float nightAlpha = 1.0f - std::min(sky.dayLevel, sky.skyAlpha);
    if (nightAlpha <= 0.0f || !sky.definition || !sky.definition->settings ||
        !sky.definition->starFrames)
        return {};
    if (!is_finite(sky.epochTime))
        return std::unexpected(SkyException("Star epoch must be finite"));

    if (!starField_) {
        if (auto prepared = prepare_star_field_(sky); !prepared)
            return std::unexpected(std::move(prepared.error()));
        if (!starField_)
            return {};
    }
    auto& stars = *starField_;
    auto const frameCount = stars.frameCount;
    if (frameCount > 1 && stars.animationRate > 1 &&
        !is_finite(sky.epochTime * stars.animationRate))
        return std::unexpected(SkyException("Star animation phase overflow"));
    if (!stars.texturesReady) {
        bool ready = true;
        std::size_t index = 0;
        for (auto const& type : sky.star_types()) {
            for (std::size_t frame = 0; frame < frameCount; ++frame, ++index) {
                auto& slot = stars.textures[index];
                if (!slot.texture) {
                    auto texture = textureGroup_->load_texture(type + ":" + Star::to_string(frame));
                    if (!texture)
                        return std::unexpected(std::move(texture.error()));
                    slot.texture = std::move(*texture);
                    if (slot.texture) {
                        slot.size = Vec2F(slot.texture->size());
                        stars.maxHalfSize = stars.maxHalfSize.piecewise_max(slot.size * 0.5f);
                    } else
                        ready = false;
                }
            }
        }
        stars.texturesReady = ready;
    }

    Vec4B color(255, 255, 255, 255 * nightAlpha);
    Vec2F viewSize = screenSize / pixelRatio;
    Vec2F viewCenter = viewSize / 2;
    Vec2F viewMin = sky.starOffset - viewCenter;
    prepare_field_area(stars.area, RectF::with_size(viewMin, viewSize).padded(stars.screenBuffer),
                       sky.starOffset, sky.starRotation);

    Mat3F transform = Mat3F::identity();
    transform.translate(-viewMin);
    transform.rotate(sky.starRotation, viewCenter);

    auto generated =
        stars.generator
            .generate_into(stars.points, stars.area,
                           [&](RandomSource& rand) -> std::expected<StarPoint, StarException> {
                               std::size_t row = rand.next_u32() % stars.typeCount * frameCount;
                               // Even a static atlas consumes both draws to preserve subsequent positions.
                               auto frame = rand.next_u32() % frameCount;
                               auto twinkle =
                                   rand.uniform_float(stars.twinkleMin, stars.twinkleMax);
                               if (!twinkle)
                                   return std::unexpected(std::move(twinkle.error()));
                               return StarPoint(row, frame + *twinkle);
                           });
    if (!generated)
        return std::unexpected(std::move(generated.error()));

    RectF viewRect = RectF::with_size(Vec2F(), viewSize).padded(stars.screenBuffer);
    // Generation stays deterministic. Skip twinkle sampling entirely outside
    // the largest loaded frame, then clip the actual frame before submission.
    auto const visibleCenters = RectF::with_size({}, screenSize).padded(stars.maxHalfSize);
    auto& primitives = renderer_->immediate_primitives();
    auto frameIndex = [&](float offset) -> std::size_t {
        if (frameCount == 1)
            return 0;
        constexpr double FRAME_LIMIT = double(std::numeric_limits<std::size_t>::max() / 2 + 1) * 2;
        double phase = (sky.epochTime + offset) * stars.animationRate;
        // Keep legacy truncation followed by integer modulo in its defined domain.
        if (phase > -1.0 && phase < FRAME_LIMIT)
            return static_cast<std::size_t>(phase) % frameCount;
        // Reduce before narrowing when absolute time is outside that domain.
        double wrapped = std::fmod(std::trunc(phase), double(frameCount));
        auto magnitude = static_cast<std::size_t>(std::abs(wrapped));
        return wrapped < 0 && magnitude != 0 ? frameCount - magnitude : magnitude;
    };
    for (auto const& [point, star] : stars.points) {
        Vec2F screenPos = transform.transform_point(point);
        if (!viewRect.contains(screenPos))
            continue;
        auto const center = screenPos * pixelRatio;
        if (!visibleCenters.contains(center))
            continue;
        auto const& [texture, size] = stars.textures[star.first + frameIndex(star.second)];
        if (!texture)
            continue;
        Vec2F low = center - size / 2;
        Vec2F high = low + size;
        if (high.x() <= 0 || high.y() <= 0 || low.x() >= screenSize.x() ||
            low.y() >= screenSize.y())
            continue;
        primitives.emplace_back(std::in_place_type_t<RenderQuad>(), texture, low, Vec2F(),
                                Vec2F(high[0], low[1]), Vec2F(size[0], 0), high, size,
                                Vec2F(low[0], high[1]), Vec2F(0, size[1]), color, 0.0f);
    }
    return renderer_->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_debris_fields(float pixelRatio, Vec2F const& screenSize,
                                         SkyRenderData const& sky) {
    auto binding = content_.pin();
    refresh_fields_();
    // Debris is independent of the star pass, which may skip setup at full daylight.
    if (debrisCache_ && debrisCache_->definition != sky.definition)
        debrisCache_.reset();
    if (!sky.definition || !sky.definition->settings)
        return {};
    if (!debrisCache_) {
        if (auto prepared = prepare_debris_cache_(sky); !prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    auto& cache = *debrisCache_;
    if (cache.allowedTypes && !cache.allowedTypes->test(std::to_underlying(sky.type)))
        return {};
    if (!cache.unparsedFields.empty()) {
        if (auto prepared = prepare_debris_fields_(cache); !prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    if (cache.fields.empty())
        return {};
    if (!is_finite(sky.epochTime))
        return std::unexpected(SkyException("Debris epoch must be finite"));

    Vec2F viewSize = screenSize / pixelRatio;
    Vec2F viewCenter = viewSize / 2;
    Vec2D viewMin = Vec2D(sky.starOffset) - Vec2D(viewCenter);
    RectF viewRect(Vec2F(), viewSize);
    Mat3F rotation = Mat3F::rotation(sky.starRotation, viewCenter);
    for (auto& field : cache.fields) {
        if (!field.screenBuffer) {
            if (auto loaded = load_debris_textures_(field); !loaded)
                return std::unexpected(std::move(loaded.error()));
            if (!field.screenBuffer)
                continue;
        }
        Vec2D positionOffset = viewMin + field.offsetVelocity * sky.epochTime;
        // Rotate in view space first, then add the moving field's double-precision origin.
        prepare_field_area(cache.area, RectD(viewRect).padded(*field.screenBuffer),
                           Vec2D(viewCenter), sky.starRotation);
        cache.area.translate(positionOffset);
        auto generated =
            field.generator.generate_into(cache.points, cache.area,
                                          [&](RandomSource& rand)
                                              -> std::expected<DebrisPoint, StarException> {
                                              if (field.options.empty())
                                                  return std::unexpected(SkyException(
                                                      "Cannot sample an empty debris image list"));
                                              // Match sample_ref's inclusive index draw before drawing angular velocity.
                                              auto index = static_cast<std::size_t>(
                                                  rand.uniform_uint(field.options.size() - 1));
                                              auto angularVelocity =
                                                  rand.uniform_float(field.angularRange[0],
                                                                     field.angularRange[1]);
                                              if (!angularVelocity)
                                                  return std::unexpected(
                                                      std::move(angularVelocity.error()));
                                              return DebrisPoint(index, *angularVelocity);
                                          });
        if (!generated)
            return std::unexpected(std::move(generated.error()));
        for (auto const& [point, debris] : cache.points) {
            // The generator returns complete cells. Even culled points must validate their phase.
            double phase = constants::DEGREES_TO_RADIANS * debris.second * sky.epochTime;
            if (!is_finite(phase))
                return std::unexpected(SkyException("Debris rotation overflow"));
            auto const& option = field.options[debris.first];
            Vec2F position = rotation.transform_point(Vec2F(point - positionOffset));
            if (!viewRect.padded(option.radius).contains(position))
                continue;
            float angle = std::fmod(phase, std::numbers::pi * 2) + sky.starRotation;
            draw_orbiter_quad_(option.texture, position * pixelRatio, 1.0f, pixelRatio, angle,
                               1.0f);
        }
    }
    return renderer_->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_back_orbiters(float pixelRatio, Vec2F const& screenSize,
                                         SkyRenderData const& sky) {
    return draw_orbiters_(pixelRatio, screenSize, sky, SkyRenderData::OrbiterLayer::Back);
}

std::expected<void, StarException>
EnvironmentPainter::render_planet_horizon(float pixelRatio, Vec2F const& screenSize,
                                          SkyRenderData const& sky) {
    auto horizon = sky.world_horizon(screenSize / pixelRatio);
    if (!horizon)
        return std::unexpected(std::move(horizon.error()));
    auto const& planetHorizon = *horizon;
    if (planetHorizon.empty())
        return {};

    // Queue both halves of every layer before deciding whether the whole horizon is ready.
    auto binding = content_.pin();
    auto layers = planetHorizon.layers();
    SmallList<std::pair<TexturePtr, TexturePtr>, 4> textures;
    textures.reserve(layers.size());
    for (auto const& layer : layers) {
        auto left = textureGroup_->try_texture(layer.first);
        if (!left)
            return std::unexpected(std::move(left.error()));
        auto right = textureGroup_->try_texture(layer.second);
        if (!right)
            return std::unexpected(std::move(right.error()));
        if (*left && *right)
            textures.emplace_back(std::move(*left), std::move(*right));
    }

    if (textures.size() != layers.size())
        return {};

    float planetPixelRatio = pixelRatio * planetHorizon.scale;
    Vec2F center = planetHorizon.center * pixelRatio;

    auto& primitives = renderer_->immediate_primitives();
    float const cosine = std::cos(planetHorizon.rotation);
    float const sine = std::sin(planetHorizon.rotation);
    auto rotate = [&](Vec2F point) {
        auto const delta = point - center;
        return Vec2F(delta[0] * cosine - delta[1] * sine, delta[0] * sine + delta[1] * cosine) +
               center;
    };
    auto drawHorizonHalf = [&](TexturePtr texture, bool leftHalf) {
        Vec2F textureSize(texture->size());
        Vec2F layerPosition = center;
        if (leftHalf)
            layerPosition[0] -= textureSize[0] * planetPixelRatio;
        auto rect = RectF::with_size(layerPosition, textureSize * planetPixelRatio);
        auto const& low = rect.min();
        auto const& high = rect.max();
        primitives.emplace_back(std::in_place_type_t<RenderQuad>(), std::move(texture), rotate(low),
                                Vec2F(), rotate({high[0], low[1]}), Vec2F(textureSize[0], 0),
                                rotate(high), textureSize, rotate({low[0], high[1]}),
                                Vec2F(0, textureSize[1]), Vec4B::filled(255), 0.0f);
    };

    for (auto& [left, right] : textures) {
        drawHorizonHalf(std::move(left), true);
        drawHorizonHalf(std::move(right), false);
    }

    return renderer_->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_front_orbiters(float pixelRatio, Vec2F const& screenSize,
                                          SkyRenderData const& sky) {
    return draw_orbiters_(pixelRatio, screenSize, sky, SkyRenderData::OrbiterLayer::Front);
}

std::expected<void, StarException> EnvironmentPainter::render_sky(Vec2F const& screenSize,
                                                                  SkyRenderData const& sky) {
    auto& primitives = renderer_->immediate_primitives();
    auto const bottom = sky.bottomRectColor.to_rgba();
    auto const top = sky.topRectColor.to_rgba();
    primitives.emplace_back(std::in_place_type_t<RenderQuad>(), TexturePtr(),
                            RenderVertex{Vec2F(), Vec2F(), bottom, 0.0f},
                            RenderVertex{Vec2F(screenSize[0], 0), Vec2F(), bottom, 0.0f},
                            RenderVertex{screenSize, Vec2F(), top, 0.0f},
                            RenderVertex{Vec2F(0, screenSize[1]), Vec2F(), top, 0.0f});

    auto const flash = sky.flashColor.to_rgba();
    if (flash[3] != 0)
        primitives.emplace_back(std::in_place_type_t<RenderQuad>(), RectF(Vec2F(), screenSize),
                                flash, 0.0f);

    return renderer_->flush();
}

AssetPath const& EnvironmentPainter::ParallaxPaths::sizing_path(ParallaxLayer const& layer) {
    // Samples borrow their layers. Compare owned values, not addresses that may be
    // reused when the sorted set of biome and weather layers changes.
    bool animated = layer.frameNumber > 1;
    if (animated != frameZero.has_value() || directives != layer.directives ||
        !std::ranges::equal(sources, layer.textures, {}, &Source::name)) {
        directives = layer.directives;
        sources.clear();
        sources.reserve(layer.textures.size());
        for (auto const& name : layer.textures) {
            auto& source = sources.emplace_back(name, AssetPath(name));
            source.path.directives += directives;
            if (animated)
                source.path.subPath.emplace("0");
        }
        frame = 0;
        if (animated)
            frameZero.emplace(sources.front().path);
        else
            frameZero.reset();
    }
    return frameZero ? *frameZero : sources.front().path;
}

void EnvironmentPainter::ParallaxPaths::select_frame(unsigned nextFrame) {
    if (frame == nextFrame)
        return;
    frame = nextFrame;
    auto name = Star::to_string(frame);
    for (auto& source : sources)
        source.path.subPath.emplace(name);
}

namespace {

struct ParallaxAxis {
    std::int64_t first;
    std::int64_t last;
    double origin;
    double stride;

    float edge(std::int64_t index, double fraction = 0) const {
        return static_cast<float>(origin + (double(index - first) + fraction) * stride);
    }
};

struct ParallaxGrid {
    ParallaxAxis columns;
    ParallaxAxis rows;
    double bottomCrop = 0;
    double topCrop = 0;
};

std::optional<ParallaxGrid> parallax_grid(Vec2F worldPosition, WorldCamera const& camera,
                                          ParallaxLayerSample const& sample,
                                          SkyRenderData const& sky, Vec2F textureSize) {
    auto const& layer = sample.layer.get();
    auto screenSize = camera.screen_size();
    ParallaxGrid grid;
    for (auto axis : {0u, 1u}) {
        double extent = textureSize[axis];
        double offset = sample.parallaxOffset[axis];
        if (sample.speed[axis] != 0) {
            double drift = std::fmod(sample.speed[axis] * (sky.epochTime / sky.dayLength), extent);
            offset = std::fmod(offset + drift, extent);
        }

        // The image grid does not depend on zoom. Scale only the displacement
        // from the camera, retaining its sub-tile phase even far from the origin.
        double position = double(worldPosition[axis]) - (axis == 1 ? layer.verticalOrigin : 0.0f);
        double center = (position * TILE_PIXELS / layer.parallaxValue[axis] + offset) / extent;
        double stride = extent * camera.pixel_ratio();
        double midpoint = screenSize[axis] * 0.5;
        double radius = midpoint / stride;
        double first = std::floor(center - radius);
        double last = std::ceil(center + radius);
        auto finite = classify_finite(first, last);
        if (!finite[0] || !finite[1] || first > last ||
            first < std::numeric_limits<std::int32_t>::min() ||
            last > std::numeric_limits<std::int32_t>::max())
            return {};
        if (!layer.repeat[axis]) {
            if (first > 0 || last < 0)
                return {};
            first = last = 0;
        }
        auto& range = axis == 0 ? grid.columns : grid.rows;
        range = {static_cast<std::int64_t>(first), static_cast<std::int64_t>(last),
                 midpoint + (first - center) * stride, stride};
    }

    auto& rows = grid.rows;
    auto firstRejectedRow = [&](std::predicate<std::int64_t> auto before) {
        auto begin = rows.first;
        auto end = rows.last + 1;
        while (begin < end) {
            auto middle = std::midpoint(begin, end);
            if (before(middle))
                begin = middle + 1;
            else
                end = middle;
        }
        return begin;
    };

    // Keep the legacy float comparisons. An exact bottom limit includes the
    // whole preceding row; only a fractional limit carves pixels out of it.
    if (layer.tileLimitBottom) {
        float limit = (sample.parallaxOffset[1] - *layer.tileLimitBottom) / textureSize[1];
        if (!is_finite(limit))
            return {};
        if (float(rows.first + 1) < limit) {
            auto first = firstRejectedRow([&](std::int64_t y) { return float(y + 1) < limit; });
            rows.origin += (first - rows.first) * rows.stride;
            rows.first = first;
        }
        if (float(rows.first) < limit)
            grid.bottomCrop = fractional_part(limit);
    }
    if (layer.tileLimitTop) {
        float limit = (sample.parallaxOffset[1] - *layer.tileLimitTop) / textureSize[1];
        if (!is_finite(limit))
            return {};
        if (float(rows.last) > limit)
            rows.last = firstRejectedRow([&](std::int64_t y) { return float(y) <= limit; }) - 1;
        if (float(rows.last + 1) > limit)
            grid.topCrop = 1.0 - fractional_part(limit);
    }
    if (rows.first > rows.last)
        return {};
    return grid;
}

void draw_parallax_grid(List<RenderPrimitive>& primitives, ParallaxGrid const& grid,
                        SmallList<TexturePtr, 4> const& textures, Vec2F textureSize,
                        ParallaxLayerSample const& sample, SkyRenderData const& sky) {
    auto const& layer = sample.layer.get();
    auto alpha = static_cast<std::uint8_t>(std::floor(255 * std::clamp(sample.alpha, 0.0f, 1.0f)));
    Vec4B color(layer.unlit || layer.lightMapped ? Vec3B(255, 255, 255)
                                                 : sky.environmentLight.to_rgb(),
                alpha);
    float lightMultiplier = !layer.unlit && layer.lightMapped ? 1.0f : 0.0f;

    // Share each projected edge with its neighbor. Clipping removes the
    // opposite end of the V interval, keeping the remaining texels unscaled.
    auto const& [columns, rows, bottomCrop, topCrop] = grid;
    float bottom = rows.edge(rows.first, bottomCrop);
    float left = columns.edge(columns.first);
    for (auto y = rows.first; y <= rows.last; ++y) {
        double crop = y == rows.last ? topCrop : 0;
        float top = rows.edge(y + 1, -crop);
        if (top <= bottom) {
            bottom = top;
            continue;
        }
        float vMin = static_cast<float>(textureSize[1] * crop);
        float vMax = static_cast<float>(textureSize[1] * (y == rows.first ? 1 - bottomCrop : 1));
        float xMin = left;
        for (auto x = columns.first; x <= columns.last; ++x) {
            float xMax = columns.edge(x + 1);
            RenderVertex bottomLeft{{xMin, bottom}, {0, vMin}, color, lightMultiplier};
            RenderVertex bottomRight{{xMax, bottom},
                                     {textureSize[0], vMin},
                                     color,
                                     lightMultiplier};
            RenderVertex topRight{{xMax, top}, {textureSize[0], vMax}, color, lightMultiplier};
            RenderVertex topLeft{{xMin, top}, {0, vMax}, color, lightMultiplier};
            // Translucent layers must stay in row, column, then source order.
            for (auto const& texture : textures)
                primitives.emplace_back(std::in_place_type_t<RenderQuad>(), texture, bottomLeft,
                                        bottomRight, topRight, topLeft);
            xMin = xMax;
        }
        bottom = top;
    }
}

}  // namespace

std::expected<void, StarException>
EnvironmentPainter::render_parallax_layers(Vec2F worldPosition, WorldCamera const& camera,
                                           std::span<ParallaxLayerSample const> layers,
                                           SkyRenderData const& sky) {
    auto& primitives = renderer_->immediate_primitives();
    auto binding = content_.pin();
    SmallList<TexturePtr, 4> textures;
    parallaxPaths_.resize(layers.size());
    for (std::size_t i = 0; i < layers.size(); ++i) {
        auto const& sample = layers[i];
        if (sample.alpha == 0 || !is_finite(sample.alpha))
            continue;
        auto const& layer = sample.layer.get();
        if (auto first = layer.textures.first(); !first)
            return std::unexpected(std::move(first.error()));

        // Cache only paths. Frame zero still sizes every presentation, including
        // the first one after a reload, and pending textures are retried below.
        auto& paths = parallaxPaths_[i];
        auto sizingTexture = textureGroup_->load_texture(paths.sizing_path(layer));
        if (!sizingTexture)
            return std::unexpected(std::move(sizingTexture.error()));
        Vec2F textureSize((*sizingTexture)->size());
        auto grid = parallax_grid(worldPosition, camera, sample, sky, textureSize);
        if (!grid)
            continue;

        if (paths.frameZero)
            paths.select_frame(layer.animation_frame(sky.epochTime));
        textures.clear();
        std::size_t start = 0;
        if (!paths.frame) {
            textures.emplace_back(std::move(*sizingTexture));
            start = 1;
        }
        for (auto j = start; j < paths.sources.size(); ++j) {
            auto texture = textureGroup_->try_texture(paths.sources[j].path);
            if (!texture)
                return std::unexpected(std::move(texture.error()));
            if (*texture)
                textures.emplace_back(std::move(*texture));
        }
        if (!textures.empty())
            draw_parallax_grid(primitives, *grid, textures, textureSize, sample, sky);
    }

    return renderer_->flush();
}

std::expected<void, StarException> EnvironmentPainter::append_ray_() {
    constexpr float SECTOR_WIDTH = 2 * std::numbers::pi / RAY_COUNT;
    auto i = rays_.size();
    auto widthNoise = rayPerlin_.get(i * 25);
    if (!widthNoise)
        return std::unexpected(std::move(widthNoise.error()));
    auto angleNoise = rayPerlin_.get(i * 314);
    if (!angleNoise)
        return std::unexpected(std::move(angleNoise.error()));

    float width = SECTOR_WIDTH * (std::abs(*widthNoise) * RAY_WIDTH_VARIANCE + RAY_MIN_WIDTH);
    float angle = i * SECTOR_WIDTH + *angleNoise * RAY_ANGLE_VARIANCE;
    // Keep the original float products before adding the double-precision timer.
    rays_.emplace_back(Vec2F::with_angle(angle + width), Vec2F::with_angle(angle), angle * 896,
                       angle * 626);
    return {};
}

std::expected<void, StarException>
EnvironmentPainter::prepare_ray_style_(SkyRenderData const& sky) {
    auto const& definition = *sky.definition;
    auto dynamicImage = definition.settings.query<bool>("sun.dynamicImage.enabled", false);
    if (!dynamicImage)
        return std::unexpected(std::move(dynamicImage.error()));
    auto rayColorJson =
        definition.settings.query("sun.rayColor",
                                  JsonArray{RAY_COLOR[0], RAY_COLOR[1], RAY_COLOR[2]});
    if (!rayColorJson)
        return std::unexpected(std::move(rayColorJson.error()));
    if (*dynamicImage && !definition.parameters.sunType.empty()) {
        auto dynamicColor =
            definition.settings.query("sun.dynamicImage.rayColors." + definition.parameters.sunType,
                                      *rayColorJson);
        if (!dynamicColor)
            return std::unexpected(std::move(dynamicColor.error()));
        rayColorJson = std::move(dynamicColor);
    }
    auto color = rayColorJson->as<Vec3B>();
    if (!color)
        return std::unexpected(std::move(color.error()));
    auto scale = definition.settings.query<float>("sun.scale", 1.0f);
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    rayStyle_.emplace(sky.definition, *color, *scale);
    return {};
}

std::expected<void, StarException> EnvironmentPainter::draw_rays_(float pixelRatio,
                                                                  SkyRenderData const& sky,
                                                                  Vec2F start, float length,
                                                                  double time, float alpha) {
    // Grow the painter's fixed pattern in draw order: the first noise checks precede
    // style validation, and each animated sample precedes the next ray's preparation.
    if (rays_.empty()) {
        if (auto result = append_ray_(); !result)
            return result;
    }

    float currentTime = sky.timeOfDay / sky.dayLength;
    float timeSinceSunEvent =
        std::min(std::abs(currentTime - SUNRISE_TIME), std::abs(currentTime - SUNSET_TIME));
    float percentFaded =
        MAX_FADE * (1.0f - std::min(1.0f, std::pow(timeSinceSunEvent / SUN_FADE_RATE, 2.0f)));
    auto color = Vec3B(Vec3F(sky.topRectColor.to_rgb()) * (1 - percentFaded) +
                       Vec3F(sky.mainSkyColor.to_rgb()) * percentFaded);
    float intensity =
        std::pow((color[0] + color[1]) * RAY_COLOR_DEPENDENCE_SCALE, RAY_COLOR_DEPENDENCE_LEVEL);

    if (!rayStyle_ || rayStyle_->definition != sky.definition) {
        if (auto result = prepare_ray_style_(sky); !result)
            return result;
    }
    auto const& style = *rayStyle_;
    auto innerColor = [&](float noise) {
        auto unscaled = static_cast<int>(RAY_MIN_UNSCALED_ALPHA +
                                         std::abs(noise * RAY_UNSCALED_ALPHA_VARIANCE));
        return Vec4B(style.color, unscaled * intensity * alpha);
    };
    Vec4B outerColor(style.color, 0);
    double phase = time * 30;
    auto& primitives = renderer_->immediate_primitives();
    for (std::size_t i = 0; i < RAY_COUNT; ++i) {
        if (i == rays_.size()) [[unlikely]] {
            if (auto result = append_ray_(); !result)
                return result;
        }
        auto const& ray = rays_[i];
        auto firstNoise = rayPerlin_.get(ray.firstPhase + phase);
        if (!firstNoise)
            return std::unexpected(std::move(firstNoise.error()));
        auto secondNoise = rayPerlin_.get(ray.secondPhase + phase);
        if (!secondNoise)
            return std::unexpected(std::move(secondNoise.error()));

        primitives
            .emplace_back(std::in_place_type_t<RenderQuad>(), TexturePtr(),
                          RenderVertex{start + ray.firstDirection * length, {}, outerColor, 0.0f},
                          RenderVertex{start + ray.firstDirection * SUN_RADIUS * style.sunScale *
                                                   pixelRatio,
                                       {},
                                       innerColor(*firstNoise),
                                       0.0f},
                          RenderVertex{start + ray.secondDirection * SUN_RADIUS * style.sunScale *
                                                   pixelRatio,
                                       {},
                                       innerColor(*secondNoise),
                                       0.0f},
                          RenderVertex{start + ray.secondDirection * length, {}, outerColor, 0.0f});
    }
    return renderer_->flush();
}

std::expected<void, StarException>
EnvironmentPainter::draw_orbiters_(float pixelRatio, Vec2F const& screenSize,
                                   SkyRenderData const& sky, SkyRenderData::OrbiterLayer layer) {
    auto binding = content_.pin();
    auto result = sky.visit_orbiters(layer, screenSize / pixelRatio, [&](auto const& orbiter) {
        return draw_orbiter_(pixelRatio, screenSize, sky, orbiter);
    });
    if (!result)
        return result;
    return renderer_->flush();
}

std::expected<void, StarException>
EnvironmentPainter::draw_orbiter_(float pixelRatio, Vec2F const& screenSize,
                                  SkyRenderData const& sky,
                                  SkyRenderData::OrbiterView const& orbiter) {
    float alpha = 1.0f;
    Vec2F position;

    // The way Starbound positions these is weird.
    // It's a random point on a 400 by 400 area from the bottom left of the screen.
    // That origin point is then multiplied by the zoom level.
    // This does not intuitively scale with higher-resolution monitors, so lets fix that.
    if (orbiter.type == SkyOrbiterType::Moon) {
        const Vec2F correctionOrigin = {320, 180};
        // correctionOrigin is 1920x1080 / default zoom level / 2, the most likely dev setup at the time.
        Vec2F offset = orbiter.position - correctionOrigin;
        position = (screenSize / 2) + offset * pixelRatio;
    } else
        position = orbiter.position * pixelRatio;

    if (orbiter.type == SkyOrbiterType::Sun) {
        alpha = sky.dayLevel;
        double const time = std::lerp(previousTimer_, timer_, double(sky.presentationAlpha));
        if (auto result =
                draw_rays_(pixelRatio, sky, position, std::max(screenSize[0], screenSize[1]),
                           std::fmod(time, RAY_TIMER_PERIOD), sky.skyAlpha);
            !result)
            return std::unexpected(std::move(result.error()));
    }

    auto loadedTexture = textureGroup_->load_texture(orbiter.image);
    if (!loadedTexture)
        return std::unexpected(std::move(loadedTexture.error()));
    if (*loadedTexture)
        draw_orbiter_quad_(std::move(*loadedTexture), position, orbiter.scale, pixelRatio,
                           orbiter.angle, alpha);
    return {};
}

void EnvironmentPainter::draw_orbiter_quad_(TexturePtr texture, Vec2F position, float scale,
                                            float pixelRatio, float angle, float alpha) {
    Vec2F texSize = Vec2F(texture->size());
    RectF renderRect = RectF::with_center(position, texSize * scale * pixelRatio);
    Vec4B renderColor = Vec4B(255, 255, 255, 255 * alpha);
    auto a = renderRect.min();
    Vec2F b{renderRect.x_max(), renderRect.y_min()};
    auto c = renderRect.max();
    Vec2F d{renderRect.x_min(), renderRect.y_max()};
    if (angle != 0) {
        auto const rotation = Mat3F::rotation(angle, position);
        a = rotation.transform_point(a);
        b = rotation.transform_point(b);
        c = rotation.transform_point(c);
        d = rotation.transform_point(d);
    }
    renderer_->immediate_primitives().emplace_back(std::in_place_type_t<RenderQuad>(),
                                                   std::move(texture), a, Vec2F(0, 0), b,
                                                   Vec2F(texSize[0], 0), c, texSize, d,
                                                   Vec2F(0, texSize[1]), renderColor, 0.0f);
}

std::expected<void, StarException>
EnvironmentPainter::prepare_star_field_(SkyRenderData const& sky) {
    auto const& definition = *sky.definition;
    std::size_t typeCount = sky.star_types().size();
    if (!typeCount)
        return {};
    auto const& settings = definition.settings;
    auto rate = settings.query<double>("stars.animationRate", 1.0);
    if (!rate)
        return std::unexpected(std::move(rate.error()));
    if (!is_finite(*rate) || std::abs(*rate) > std::numeric_limits<float>::max())
        return std::unexpected(SkyException("stars.animationRate must be a finite float"));
    // A stopped atlas uses only frame zero, including the per-star random offset.
    auto frameCount = *rate > 0 ? definition.starFrames : std::size_t{1};
    List<StarTexture> textures;
    if (typeCount > textures.max_size() / frameCount)
        return std::unexpected(SkyException("Star texture count exceeds the addressable range"));

    auto cellSize = settings.query<std::int64_t>("stars.cellSize");
    if (!cellSize)
        return std::unexpected(std::move(cellSize.error()));
    auto countJson = settings.query("stars.cellCount");
    if (!countJson)
        return std::unexpected(std::move(countJson.error()));
    auto count = countJson->as<Vec2I>();
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto screenBuffer = settings.query<float>("stars.screenBuffer");
    if (!screenBuffer)
        return std::unexpected(std::move(screenBuffer.error()));
    auto twinkleMin = settings.query<std::int64_t>("stars.twinkleMin");
    if (!twinkleMin)
        return std::unexpected(std::move(twinkleMin.error()));
    auto twinkleMax = settings.query<std::int64_t>("stars.twinkleMax");
    if (!twinkleMax)
        return std::unexpected(std::move(twinkleMax.error()));
    textures.resize(typeCount * frameCount);
    starField_.emplace(StarField{sky.definition,
                                 sky.type == SkyType::Warp,
                                 typeCount,
                                 frameCount,
                                 *rate,
                                 *screenBuffer,
                                 float(*twinkleMin),
                                 float(*twinkleMax),
                                 {random_, definition.parameters.seed, float(*cellSize), *count},
                                 std::move(textures)});
    return {};
}

std::expected<void, StarException>
EnvironmentPainter::prepare_debris_cache_(SkyRenderData const& sky) {
    auto const& settings = sky.definition->settings;
    auto fieldConfigs = settings.query<JsonArray>("spaceDebrisFields");
    if (!fieldConfigs)
        return std::unexpected(std::move(fieldConfigs.error()));
    std::optional<SkyTypeMask> allowedTypes;
    if (!fieldConfigs->empty()) {
        auto names = settings.opt<JsonArray>("debrisSkyTypes");
        if (!names)
            return std::unexpected(std::move(names.error()));
        if (*names) {
            allowedTypes.emplace();
            for (auto const& entry : **names) {
                auto name = entry.as<String>();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                // Unlike the enum map's name lookup, this list historically used exact matches.
                for (auto const& [type, canonicalName] : SKY_TYPE_NAMES) {
                    if (name->utf8() == canonicalName) {
                        allowedTypes->set(std::to_underlying(type));
                        break;
                    }
                }
            }
        }
    }
    debrisCache_.emplace(
        DebrisCache{sky.definition, std::move(allowedTypes), std::move(*fieldConfigs), {}});
    return {};
}

std::expected<void, StarException> EnvironmentPainter::prepare_debris_fields_(DebrisCache& cache) {
    auto seed = cache.definition->parameters.seed;
    List<DebrisField> fields;
    fields.reserve(cache.unparsedFields.size());
    for (std::size_t i = 0; i < cache.unparsedFields.size(); ++i) {
        auto const& config = cache.unparsedFields[i];
        auto cellSize = config.get<std::int64_t>("cellSize");
        if (!cellSize)
            return std::unexpected(std::move(cellSize.error()));
        auto countJson = config.get("cellCountRange");
        if (!countJson)
            return std::unexpected(std::move(countJson.error()));
        auto count = countJson->as<Vec2I>();
        if (!count)
            return std::unexpected(std::move(count.error()));
        auto velocityJson = config.query("velocityRange");
        if (!velocityJson)
            return std::unexpected(std::move(velocityJson.error()));
        auto velocityRange = velocityJson->as<Vec2F>();
        if (!velocityRange)
            return std::unexpected(std::move(velocityRange.error()));
        auto velocityX = static_random_float_range((*velocityRange)[0], (*velocityRange)[1], seed,
                                                   i, "DebrisFieldXVel");
        if (!velocityX)
            return std::unexpected(std::move(velocityX.error()));
        auto velocityY = static_random_float_range((*velocityRange)[0], (*velocityRange)[1], seed,
                                                   i, "DebrisFieldYVel");
        if (!velocityY)
            return std::unexpected(std::move(velocityY.error()));
        auto angularJson = config.query("angularVelocityRange");
        if (!angularJson)
            return std::unexpected(std::move(angularJson.error()));
        auto angularRange = angularJson->as<Vec2F>();
        if (!angularRange)
            return std::unexpected(std::move(angularRange.error()));
        auto images = config.query<JsonArray>("list");
        if (!images)
            return std::unexpected(std::move(images.error()));
        List<DebrisOption> options;
        options.reserve(images->size());
        for (auto const& image : *images) {
            auto path = image.as<String>();
            if (!path)
                return std::unexpected(std::move(path.error()));
            options.emplace_back(DebrisOption{AssetPath(*path), {}});
        }
        auto fieldSeed = static_random_u64(seed, i, "DebrisFieldSeed");
        fields.emplace_back(DebrisField{{random_, fieldSeed, float(*cellSize), *count},
                                        Vec2D(-*velocityX, -*velocityY),
                                        *angularRange,
                                        std::move(options),
                                        std::nullopt});
    }
    cache.fields = std::move(fields);
    cache.unparsedFields = JsonArray{};
    return {};
}

std::expected<void, StarException> EnvironmentPainter::load_debris_textures_(DebrisField& field) {
    unsigned biggest = 0;
    bool ready = true;
    for (auto& option : field.options) {
        if (!option.texture) {
            auto texture = textureGroup_->load_texture(option.path);
            if (!texture)
                return std::unexpected(std::move(texture.error()));
            option.texture = std::move(*texture);
        }
        if (option.texture) {
            auto size = option.texture->size();
            biggest = std::max(biggest, size.max());
            option.radius = std::ceil(std::hypot(float(size[0]), float(size[1])) * 0.5f);
        } else {
            ready = false;
        }
    }
    if (ready)
        field.screenBuffer = std::ceil(float(biggest) * float(std::numbers::sqrt2));
    return {};
}

}  // namespace Star
