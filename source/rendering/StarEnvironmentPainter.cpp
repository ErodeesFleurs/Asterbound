import std;
import star.json;
import star.format;
import star.json_extra;
import star.id_map;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.vector;
import star.bi_map;
import star.image;
import star.poly;
import star.game_types;
import star.string;
import star.asset_path;
import star.random;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.listener;
import star.perlin;
import star.random_point;
import star.lexical_cast;
import star.time;
import star.logging;
import star.math_common;
import star.set;
import star.worker_pool;

import star.sector_array_2d;

import star.tile_damage;
import star.plant_database;
import star.parallax;
import star.collision_block;
import star.liquid_types;
import star.tile_sector_array;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.drawable;
import star.entity_rendering_types;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.animation;
import star.particle;
import star.weather_types;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.ref_ptr;
import star.renderer;
import star.asset_texture_group;
import star.environment_painter;
import star.root;

import star.world_camera;

import star.static_random;
import star.matrix3;
namespace Star {

float const EnvironmentPainter::SUNRISE_TIME = 0.072f;
float const EnvironmentPainter::SUNSET_TIME = 0.42f;
float const EnvironmentPainter::SUN_FADE_RATE = 0.07f;
float const EnvironmentPainter::MAX_FADE = 0.3f;
float const EnvironmentPainter::RAY_PERLIN_FREQUENCY =
    0.005f;  // Arbitrary, part of using the Perlin as a PRNG
float const EnvironmentPainter::RAY_PERLIN_AMPLITUDE = 2;
int const EnvironmentPainter::RAY_COUNT = 60;
float const EnvironmentPainter::RAY_MIN_WIDTH = 0.8f;          // % of its sector
float const EnvironmentPainter::RAY_WIDTH_VARIANCE = 5.0265f;  // % of its sector
float const EnvironmentPainter::RAY_ANGLE_VARIANCE = 6.2832f;  // Radians
float const EnvironmentPainter::SUN_RADIUS = 50;
float const EnvironmentPainter::RAY_COLOR_DEPENDENCE_LEVEL = 3.0f;
float const EnvironmentPainter::RAY_COLOR_DEPENDENCE_SCALE = 0.00625f;
float const EnvironmentPainter::RAY_UNSCALED_ALPHA_VARIANCE = 2.0943f;
float const EnvironmentPainter::RAY_MIN_UNSCALED_ALPHA = 1;
Vec3B const EnvironmentPainter::RAY_COLOR = Vec3B(255, 255, 200);

EnvironmentPainter::EnvironmentPainter(ConstructionKey, Root& root,
                                       std::shared_ptr<Renderer> renderer, PerlinF&& rayPerlin)
    : root_(root),
      renderer_(std::move(renderer)),
      timer_(0),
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
    // Allows the rays to change alpha with time.
    timer_ += dt;
    timer_ = std::fmod(timer_, std::numbers::pi * 100000.0);
}

std::expected<std::int64_t, StarException> EnvironmentPainter::begin_frame() {
    auto timeout = textureGroup_->texture_timeout();
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));

    // These passes can draw retained handles without another texture lookup.
    if (textureGroup_->cleanup(*timeout)) {
        starField_.reset();
        debrisCache_.reset();
    }
    return *timeout;
}

std::expected<void, StarException> EnvironmentPainter::render_stars(float pixelRatio,
                                                                    Vec2F const& screenSize,
                                                                    SkyRenderData const& sky) {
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
    std::size_t frameCount = sky.definition->starFrames;
    if (!stars.texturesReady) {
        bool ready = true;
        std::size_t index = 0;
        for (auto const& type : sky.star_types()) {
            for (std::size_t frame = 0; frame < frameCount; ++frame, ++index) {
                auto& slot = stars.textures[index];
                if (!slot) {
                    auto texture = textureGroup_->load_texture(type + ":" + Star::to_string(frame));
                    if (!texture)
                        return std::unexpected(std::move(texture.error()));
                    slot = std::move(*texture);
                    ready &= bool(slot);
                }
            }
        }
        stars.texturesReady = ready;
    }

    Vec4B color(255, 255, 255, 255 * nightAlpha);
    Vec2F viewSize = screenSize / pixelRatio;
    Vec2F viewCenter = viewSize / 2;
    Vec2F viewMin = sky.starOffset - viewCenter;
    PolyF field = PolyF(RectF::with_size(viewMin, viewSize).padded(stars.screenBuffer));
    field.rotate(-sky.starRotation, sky.starOffset);

    Mat3F transform = Mat3F::identity();
    transform.translate(-viewMin);
    transform.rotate(sky.starRotation, viewCenter);

    auto points =
        stars.generator
            .generate(field, [&](RandomSource& rand) -> std::expected<StarPoint, StarException> {
                std::size_t row = rand.next_u32() % stars.typeCount * frameCount;
                auto frame = rand.next_u32() % frameCount;
                auto twinkle = rand.uniform_float(stars.twinkleMin, stars.twinkleMax);
                if (!twinkle)
                    return std::unexpected(std::move(twinkle.error()));
                return StarPoint(row, frame + *twinkle);
            });
    if (!points)
        return std::unexpected(std::move(points.error()));

    RectF viewRect = RectF::with_size(Vec2F(), viewSize).padded(stars.screenBuffer);
    auto& primitives = renderer_->immediate_primitives();
    constexpr double FRAME_LIMIT = double(std::numeric_limits<std::size_t>::max() / 2 + 1) * 2;
    for (auto const& [point, star] : *points) {
        Vec2F screenPos = transform.transform_point(point);
        if (!viewRect.contains(screenPos))
            continue;
        double phase = sky.epochTime + star.second;
        std::size_t frame;
        if (phase > -1.0 && phase < FRAME_LIMIT) {
            // Keep legacy truncation followed by integer modulo in its defined domain.
            frame = static_cast<std::size_t>(phase) % frameCount;
        } else {
            // Reduce before narrowing when absolute time is outside that domain.
            double wrapped = std::fmod(std::trunc(phase), double(frameCount));
            auto magnitude = static_cast<std::size_t>(std::abs(wrapped));
            frame = wrapped < 0 && magnitude != 0 ? frameCount - magnitude : magnitude;
        }
        if (auto const& texture = stars.textures[star.first + frame])
            primitives.emplace_back(std::in_place_type_t<RenderQuad>(), texture,
                                    screenPos * pixelRatio - Vec2F(texture->size()) / 2, 1.0, color,
                                    0.0f);
    }
    return renderer_->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_debris_fields(float pixelRatio, Vec2F const& screenSize,
                                         SkyRenderData const& sky) {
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
    Vec2D viewMin = Vec2D(sky.starOffset - viewCenter);
    Mat3F rotation = Mat3F::rotation(sky.starRotation, viewCenter);
    for (auto& field : cache.fields) {
        if (!field.screenBuffer) {
            if (auto loaded = load_debris_textures_(field); !loaded)
                return std::unexpected(std::move(loaded.error()));
            if (!field.screenBuffer)
                continue;
        }
        Vec2D positionOffset = viewMin + field.offsetVelocity * sky.epochTime;
        PolyD area =
            PolyD(RectD::with_size(positionOffset, Vec2D(viewSize)).padded(*field.screenBuffer));
        auto points =
            field.generator
                .generate(area,
                          [&](RandomSource& rand) -> std::expected<DebrisPoint, StarException> {
                              if (field.options.empty())
                                  return std::unexpected(
                                      SkyException("Cannot sample an empty debris image list"));
                              // Match sample_ref's inclusive index draw before drawing angular velocity.
                              auto index = static_cast<std::size_t>(
                                  rand.uniform_uint(field.options.size() - 1));
                              auto angularVelocity =
                                  rand.uniform_float(field.angularRange[0], field.angularRange[1]);
                              if (!angularVelocity)
                                  return std::unexpected(std::move(angularVelocity.error()));
                              return DebrisPoint(index, *angularVelocity);
                          });
        if (!points)
            return std::unexpected(std::move(points.error()));
        for (auto const& [point, debris] : *points) {
            Vec2F position = rotation.transform_point(Vec2F(point - positionOffset));
            double phase = constants::DEGREES_TO_RADIANS * debris.second * sky.epochTime;
            if (!is_finite(phase))
                return std::unexpected(SkyException("Debris rotation overflow"));
            float angle = std::fmod(phase, std::numbers::pi * 2) + sky.starRotation;
            draw_orbiter_quad_(field.options[debris.first].texture, position * pixelRatio, 1.0f,
                               pixelRatio, angle, 1.0f);
        }
    }
    return renderer_->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_back_orbiters(float pixelRatio, Vec2F const& screenSize,
                                         SkyRenderData const& sky) {
    auto orbiters = sky.back_orbiters(screenSize / pixelRatio);
    if (!orbiters)
        return std::unexpected(std::move(orbiters.error()));
    for (auto const& orbiter : *orbiters) {
        if (auto result = draw_orbiter_(pixelRatio, screenSize, sky, orbiter); !result)
            return std::unexpected(std::move(result.error()));
    }
    return renderer_->flush();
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
    auto drawHorizonHalf = [&](TexturePtr texture, bool leftHalf) {
        Vec2F textureSize(texture->size());
        Vec2F layerPosition = center;
        if (leftHalf)
            layerPosition[0] -= textureSize[0] * planetPixelRatio;
        auto rect = RectF::with_size(layerPosition, textureSize * planetPixelRatio);
        PolyF image = PolyF(rect);
        image.rotate(planetHorizon.rotation, center);

        primitives.emplace_back(std::in_place_type_t<RenderQuad>(), std::move(texture), image[0],
                                Vec2F(0, 0), image[1], Vec2F(textureSize[0], 0), image[2],
                                Vec2F(textureSize[0], textureSize[1]), image[3],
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
    auto orbiters = sky.front_orbiters(screenSize / pixelRatio);
    if (!orbiters)
        return std::unexpected(std::move(orbiters.error()));
    for (auto const& orbiter : *orbiters) {
        if (auto result = draw_orbiter_(pixelRatio, screenSize, sky, orbiter); !result)
            return std::unexpected(std::move(result.error()));
    }
    return renderer_->flush();
}

std::expected<void, StarException> EnvironmentPainter::render_sky(Vec2F const& screenSize,
                                                                  SkyRenderData const& sky) {
    auto& primitives = renderer_->immediate_primitives();
    primitives.emplace_back(std::in_place_type_t<RenderQuad>(), TexturePtr(),
                            RenderVertex{Vec2F(0, 0), Vec2F(), sky.bottomRectColor.to_rgba(), 0.0f},
                            RenderVertex{Vec2F(screenSize[0], 0), Vec2F(),
                                         sky.bottomRectColor.to_rgba(), 0.0f},
                            RenderVertex{screenSize, Vec2F(), sky.topRectColor.to_rgba(), 0.0f},
                            RenderVertex{Vec2F(0, screenSize[1]), Vec2F(),
                                         sky.topRectColor.to_rgba(), 0.0f});

    // Flash overlay for Interstellar travel
    Vec4B flashColor = sky.flashColor.to_rgba();
    primitives.emplace_back(std::in_place_type_t<RenderQuad>(), RectF(Vec2F(), screenSize),
                            flashColor, 0.0f);

    return renderer_->flush();
}

// TODO: Fix this to work with decimal zoom levels. Currently, the clouds shake rapidly when interpolating between zoom levels.
std::expected<void, StarException>
EnvironmentPainter::render_parallax_layers(Vec2F worldPosition, WorldCamera const& camera,
                                           std::span<ParallaxLayerSample const> layers,
                                           SkyRenderData const& sky) {
    auto& primitives = renderer_->immediate_primitives();
    auto pixelRatio = camera.pixel_ratio();
    auto screenSize = camera.screen_size();
    SmallList<TexturePtr, 4> textures;
    auto firstRejectedRow = [](std::int64_t begin, std::int64_t end,
                               std::predicate<std::int64_t> auto before) {
        while (begin < end) {
            auto middle = std::midpoint(begin, end);
            if (before(middle))
                begin = middle + 1;
            else
                end = middle;
        }
        return begin;
    };

    for (auto const& sample : layers) {
        if (sample.alpha == 0 || !is_finite(sample.alpha))
            continue;
        auto const& layer = sample.layer.get();

        auto firstTexture = layer.textures.first();
        if (!firstTexture)
            return std::unexpected(std::move(firstTexture.error()));
        AssetPath firstPath = firstTexture->get();
        firstPath.directives += layer.directives;
        bool animated = layer.frameNumber > 1;
        if (animated)
            firstPath.subPath.emplace("0");
        // Frame zero determines tiling geometry regardless of the displayed frame.
        auto sizingTexture = textureGroup_->load_texture(firstPath);
        if (!sizingTexture)
            return std::unexpected(std::move(sizingTexture.error()));
        Vec2F textureSize((*sizingTexture)->size());
        Vec2F tileSize = textureSize * pixelRatio;

        Vec2F pixelOffset = sample.parallaxOffset * pixelRatio;
        for (auto axis : {0u, 1u}) {
            if (sample.speed[axis] != 0) {
                double drift =
                    std::fmod(double(sample.speed[axis]) * (sky.epochTime / double(sky.dayLength)),
                              double(textureSize[axis]));
                pixelOffset[axis] =
                    std::fmod(pixelOffset[axis] + drift * pixelRatio, tileSize[axis]);
            }
        }

        // Parallax space is a grid in which each cell is one image.
        Vec2F cameraCenter = worldPosition - Vec2F(0.0f, layer.verticalOrigin);
        cameraCenter = Vec2F((((cameraCenter[0] / tileSize[0]) * TILE_PIXELS) * pixelRatio) /
                                 layer.parallaxValue[0],
                             (((cameraCenter[1] / tileSize[1]) * TILE_PIXELS) * pixelRatio) /
                                 layer.parallaxValue[1]);
        float screenWidth = screenSize[0] / tileSize[0];
        float screenHeight = screenSize[1] / tileSize[1];
        float screenLeft = cameraCenter[0] - screenWidth / 2.0;
        float screenBottom = cameraCenter[1] - screenHeight / 2.0;
        Vec2F screenOffset = pixelOffset.piecewise_divide(tileSize);

        float left = std::floor(screenLeft + screenOffset[0]);
        float bottom = std::floor(screenBottom + screenOffset[1]);
        float right = std::ceil(screenLeft + screenWidth + screenOffset[0]);
        float top = std::ceil(screenBottom + screenHeight + screenOffset[1]);
        auto validTileIndex = [](float index) {
            return double(index) >= std::numeric_limits<std::int32_t>::min() &&
                   double(index) <= std::numeric_limits<std::int32_t>::max();
        };
        auto finiteBounds = classify_finite(left, bottom, right, top);
        if (!std::ranges::all_of(finiteBounds, std::identity{}) || !validTileIndex(left) ||
            !validTileIndex(bottom) || !validTileIndex(right) || !validTileIndex(top))
            continue;

        // Keep the original screen-relative anchor while narrowing the submitted
        // range. Widen before subtracting indices or advancing past an endpoint.
        auto screenX = static_cast<std::int64_t>(left);
        auto screenY = static_cast<std::int64_t>(bottom);
        auto minX = screenX;
        auto minY = screenY;
        auto maxX = static_cast<std::int64_t>(right);
        auto maxY = static_cast<std::int64_t>(top);
        if (!layer.repeat[0]) {
            minX = std::max(minX, std::int64_t{0});
            maxX = std::min(maxX, std::int64_t{0});
        }
        if (!layer.repeat[1]) {
            minY = std::max(minY, std::int64_t{0});
            maxY = std::min(maxY, std::int64_t{0});
        }
        float tileLimitTop = top;
        if (layer.tileLimitTop)
            tileLimitTop = (sample.parallaxOffset[1] - *layer.tileLimitTop) / textureSize[1];
        float tileLimitBottom = bottom;
        if (layer.tileLimitBottom)
            tileLimitBottom = (sample.parallaxOffset[1] - *layer.tileLimitBottom) / textureSize[1];

        auto finiteLimits = classify_finite(tileLimitTop, tileLimitBottom);
        if (!finiteLimits[0] || !finiteLimits[1] || minX > maxX || minY > maxY)
            continue;
        // Keep the legacy float comparisons, including at large indices where
        // consecutive integers round to the same float.
        if (float(minY + 1) < tileLimitBottom)
            minY = firstRejectedRow(minY, maxY + 1,
                                    [&](std::int64_t y) { return float(y + 1) < tileLimitBottom; });
        if (float(maxY) > tileLimitTop)
            maxY = firstRejectedRow(minY, maxY + 1,
                                    [&](std::int64_t y) { return float(y) <= tileLimitTop; }) -
                   1;
        if (minY > maxY)
            continue;

        auto frame = animated ? layer.animation_frame(sky.epochTime) : 0u;
        String frameName;
        if (animated)
            frameName = Star::to_string(frame);
        textures.clear();
        for (auto source = layer.textures.begin(); source != layer.textures.end(); ++source) {
            bool first = source == layer.textures.begin();
            if (first && !frame) {
                textures.emplace_back(std::move(*sizingTexture));
                continue;
            }
            AssetPath path = first ? std::move(firstPath) : AssetPath(*source);
            if (!first)
                path.directives += layer.directives;
            if (animated)
                path.subPath.emplace(frameName);
            auto texture = textureGroup_->try_texture(path);
            if (!texture)
                return std::unexpected(std::move(texture.error()));
            // Do not pin a missing texture: the next presentation retries it.
            if (*texture)
                textures.emplace_back(std::move(*texture));
        }
        if (textures.empty())
            continue;

        auto alpha =
            static_cast<std::uint8_t>(std::floor(255 * std::clamp(sample.alpha, 0.0f, 1.0f)));
        Vec4B color(layer.unlit || layer.lightMapped ? Vec3B(255, 255, 255)
                                                     : sky.environmentLight.to_rgb(),
                    alpha);
        float lightMultiplier = !layer.unlit && layer.lightMapped ? 1.0f : 0.0f;
        // Keep the shipped floating-point grouping at seams: X adds the grid
        // displacement before scaling; Y offsets the pixel-space row origin.
        float gridLeft = float(screenX) - screenLeft;
        float pixelBottom = (float(screenY) - screenBottom) * tileSize[1] - pixelOffset[1];

        // Submission order matters for translucent textures: row, column, then
        // source texture. Vertical geometry and UVs do not vary within a row.
        for (auto y = minY; y <= maxY; ++y) {
            float rowOrigin = pixelBottom;
            RectF subImage = RectF::with_size(Vec2F(), textureSize);
            if (tileLimitTop != top && float(y + 1) > tileLimitTop)
                subImage.set_y_min(textureSize[1] * (1.0f - fractional_part(tileLimitTop)));
            if (tileLimitBottom != bottom && float(y) < tileLimitBottom)
                rowOrigin += fractional_part(tileLimitBottom) * tileSize[1];
            float rowBottom = rowOrigin + (y - screenY) * tileSize[1];
            auto drawSize = subImage.size() * pixelRatio;

            for (auto x = minX; x <= maxX; ++x) {
                float tileLeft = (gridLeft + (x - screenX)) * tileSize[0] - pixelOffset[0];
                auto drawRect = RectF::with_size(Vec2F(tileLeft, rowBottom), drawSize);
                RenderVertex bottomLeft{drawRect.min(), subImage.min(), color, lightMultiplier};
                RenderVertex bottomRight{{drawRect.x_max(), drawRect.y_min()},
                                         {subImage.x_max(), subImage.y_min()},
                                         color,
                                         lightMultiplier};
                RenderVertex topRight{drawRect.max(), subImage.max(), color, lightMultiplier};
                RenderVertex topLeft{{drawRect.x_min(), drawRect.y_max()},
                                     {subImage.x_min(), subImage.y_max()},
                                     color,
                                     lightMultiplier};
                for (auto const& texture : textures)
                    primitives.emplace_back(std::in_place_type_t<RenderQuad>(), texture, bottomLeft,
                                            bottomRight, topRight, topLeft);
            }
        }
    }

    return renderer_->flush();
}

std::expected<void, StarException> EnvironmentPainter::draw_rays_(float pixelRatio,
                                                                  SkyRenderData const& sky,
                                                                  Vec2F start, float length,
                                                                  double time, float alpha) {
    // All magic constants are either 2PI or arbitrary to allow the Perlin to act
    // as a PRNG.
    float sectorWidth = 2 * std::numbers::pi / RAY_COUNT;  // Radians
    Vec3B color = sky.topRectColor.to_rgb();
    std::optional<RayStyle> style;

    for (int i = 0; i < RAY_COUNT; i++) {
        auto widthNoise = rayPerlin_.get(i * 25);
        if (!widthNoise)
            return std::unexpected(std::move(widthNoise.error()));
        auto angleNoise = rayPerlin_.get(i * 314);
        if (!angleNoise)
            return std::unexpected(std::move(angleNoise.error()));
        if (!style) {
            // Prepare once, after the first bounds/noise checks to retain error order.
            float currentTime = sky.timeOfDay / sky.dayLength;
            float timeSinceSunEvent =
                std::min(std::abs(currentTime - SUNRISE_TIME), std::abs(currentTime - SUNSET_TIME));
            float percentFaded =
                MAX_FADE *
                (1.0f - std::min(1.0f, std::pow(timeSinceSunEvent / SUN_FADE_RATE, 2.0f)));
            color = (Vec3B)((Vec3F)color * (1 - percentFaded) +
                            (Vec3F)sky.mainSkyColor.to_rgb() * percentFaded);
            float intensity = std::pow((color[0] + color[1]) * RAY_COLOR_DEPENDENCE_SCALE,
                                       RAY_COLOR_DEPENDENCE_LEVEL);
            auto const& definition = *sky.definition;
            auto dynamicImage = definition.settings.query_bool("sun.dynamicImage.enabled", false);
            if (!dynamicImage)
                return std::unexpected(std::move(dynamicImage.error()));
            auto rayColorJson =
                definition.settings.query("sun.rayColor",
                                          JsonArray{RAY_COLOR[0], RAY_COLOR[1], RAY_COLOR[2]});
            if (!rayColorJson)
                return std::unexpected(std::move(rayColorJson.error()));
            if (*dynamicImage && !definition.parameters.sunType.empty()) {
                auto dynamicColor = definition.settings.query("sun.dynamicImage.rayColors." +
                                                                  definition.parameters.sunType,
                                                              *rayColorJson);
                if (!dynamicColor)
                    return std::unexpected(std::move(dynamicColor.error()));
                rayColorJson = std::move(dynamicColor);
            }
            auto rayColorResult = json_to_vec3b(*rayColorJson);
            if (!rayColorResult)
                return std::unexpected(std::move(rayColorResult.error()));
            auto scale = definition.settings.query_float("sun.scale", 1.0f);
            if (!scale)
                return std::unexpected(std::move(scale.error()));
            style.emplace(RayStyle{*rayColorResult, intensity, *scale});
        }
        auto result =
            draw_ray_(pixelRatio, start,
                      sectorWidth * (std::abs(*widthNoise) * RAY_WIDTH_VARIANCE + RAY_MIN_WIDTH),
                      length, i * sectorWidth + *angleNoise * RAY_ANGLE_VARIANCE, time, *style,
                      alpha);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return renderer_->flush();
}

std::expected<void, StarException>
EnvironmentPainter::draw_ray_(float pixelRatio, Vec2F start, float width, float length, float angle,
                              double time, RayStyle const& style, float alpha) {
    auto firstNoise = rayPerlin_.get(angle * 896 + time * 30);
    if (!firstNoise)
        return std::unexpected(std::move(firstNoise.error()));
    auto secondNoise = rayPerlin_.get(angle * 626 + time * 30);
    if (!secondNoise)
        return std::unexpected(std::move(secondNoise.error()));
    renderer_->immediate_primitives()
        .emplace_back(std::in_place_type_t<RenderQuad>(), TexturePtr(),
                      RenderVertex{start + Vec2F(std::cos(angle + width), std::sin(angle + width)) *
                                               length,
                                   {},
                                   Vec4B(style.color, 0),
                                   0.0f},
                      RenderVertex{start + Vec2F(std::cos(angle + width), std::sin(angle + width)) *
                                               SUN_RADIUS * style.sunScale * pixelRatio,
                                   {},
                                   Vec4B(style.color, (int)(RAY_MIN_UNSCALED_ALPHA +
                                                            std::abs(*firstNoise *
                                                                     RAY_UNSCALED_ALPHA_VARIANCE)) *
                                                          style.intensity * alpha),
                                   0.0f},
                      RenderVertex{start + Vec2F(std::cos(angle), std::sin(angle)) * SUN_RADIUS *
                                               style.sunScale * pixelRatio,
                                   {},
                                   Vec4B(style.color, (int)(RAY_MIN_UNSCALED_ALPHA +
                                                            std::abs(*secondNoise *
                                                                     RAY_UNSCALED_ALPHA_VARIANCE)) *
                                                          style.intensity * alpha),
                                   0.0f},
                      RenderVertex{start + Vec2F(std::cos(angle), std::sin(angle)) * length,
                                   {},
                                   Vec4B(style.color, 0),
                                   0.0f});
    return {};
}

std::expected<void, StarException> EnvironmentPainter::draw_orbiter_(float pixelRatio,
                                                                     Vec2F const& screenSize,
                                                                     SkyRenderData const& sky,
                                                                     SkyOrbiter const& orbiter) {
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
        if (auto result = draw_rays_(pixelRatio, sky, position,
                                     std::max(screenSize[0], screenSize[1]), timer_, sky.skyAlpha);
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
    Mat3F renderMatrix = Mat3F::rotation(angle, position);
    RectF renderRect = RectF::with_center(position, texSize * scale * pixelRatio);
    Vec4B renderColor = Vec4B(255, 255, 255, 255 * alpha);

    renderer_->immediate_primitives()
        .emplace_back(std::in_place_type_t<RenderQuad>(), std::move(texture),
                      renderMatrix.transform_point(renderRect.min()), Vec2F(0, 0),
                      renderMatrix.transform_point(Vec2F{renderRect.x_max(), renderRect.y_min()}),
                      Vec2F(texSize[0], 0), renderMatrix.transform_point(renderRect.max()),
                      Vec2F(texSize[0], texSize[1]),
                      renderMatrix.transform_point(Vec2F{renderRect.x_min(), renderRect.y_max()}),
                      Vec2F(0, texSize[1]), renderColor, 0.0f);
}

std::expected<void, StarException>
EnvironmentPainter::prepare_star_field_(SkyRenderData const& sky) {
    auto const& definition = *sky.definition;
    std::size_t typeCount = sky.star_types().size();
    if (!typeCount)
        return {};
    auto const& settings = definition.settings;
    List<TexturePtr> textures;
    if (typeCount > textures.max_size() / definition.starFrames)
        return std::unexpected(SkyException("Star texture count exceeds the addressable range"));

    auto cellSize = settings.query_int("stars.cellSize");
    if (!cellSize)
        return std::unexpected(std::move(cellSize.error()));
    auto countJson = settings.query("stars.cellCount");
    if (!countJson)
        return std::unexpected(std::move(countJson.error()));
    auto count = json_to_vec2i(*countJson);
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto screenBuffer = settings.query_float("stars.screenBuffer");
    if (!screenBuffer)
        return std::unexpected(std::move(screenBuffer.error()));
    auto twinkleMin = settings.query_int("stars.twinkleMin");
    if (!twinkleMin)
        return std::unexpected(std::move(twinkleMin.error()));
    auto twinkleMax = settings.query_int("stars.twinkleMax");
    if (!twinkleMax)
        return std::unexpected(std::move(twinkleMax.error()));
    textures.resize(typeCount * definition.starFrames);
    starField_.emplace(StarField{sky.definition,
                                 sky.type == SkyType::Warp,
                                 typeCount,
                                 *screenBuffer,
                                 float(*twinkleMin),
                                 float(*twinkleMax),
                                 {root_.presentation_random(), definition.parameters.seed,
                                  float(*cellSize), *count},
                                 std::move(textures)});
    return {};
}

std::expected<void, StarException>
EnvironmentPainter::prepare_debris_cache_(SkyRenderData const& sky) {
    auto const& settings = sky.definition->settings;
    auto fieldConfigs = settings.query_array("spaceDebrisFields");
    if (!fieldConfigs)
        return std::unexpected(std::move(fieldConfigs.error()));
    std::optional<SkyTypeMask> allowedTypes;
    if (!fieldConfigs->empty()) {
        auto names = settings.opt_array("debrisSkyTypes");
        if (!names)
            return std::unexpected(std::move(names.error()));
        if (*names) {
            if (!SKY_TYPE_NAMES)
                return std::unexpected(SKY_TYPE_NAMES.error());
            allowedTypes.emplace();
            for (auto const& entry : **names) {
                auto name = entry.to_string();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                // Unlike the enum map's name lookup, this list historically used exact matches.
                for (auto const& [type, canonicalName] : *SKY_TYPE_NAMES) {
                    if (*name == canonicalName) {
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
        auto cellSize = config.get_int("cellSize");
        if (!cellSize)
            return std::unexpected(std::move(cellSize.error()));
        auto countJson = config.get("cellCountRange");
        if (!countJson)
            return std::unexpected(std::move(countJson.error()));
        auto count = json_to_vec2i(*countJson);
        if (!count)
            return std::unexpected(std::move(count.error()));
        auto velocityJson = config.query("velocityRange");
        if (!velocityJson)
            return std::unexpected(std::move(velocityJson.error()));
        auto velocityRange = json_to_vec2f(*velocityJson);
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
        auto angularRange = json_to_vec2f(*angularJson);
        if (!angularRange)
            return std::unexpected(std::move(angularRange.error()));
        auto images = config.query_array("list");
        if (!images)
            return std::unexpected(std::move(images.error()));
        List<DebrisOption> options;
        options.reserve(images->size());
        for (auto const& image : *images) {
            auto path = image.to_string();
            if (!path)
                return std::unexpected(std::move(path.error()));
            options.emplace_back(DebrisOption{AssetPath(*path), {}});
        }
        auto fieldSeed = static_random_u64(seed, i, "DebrisFieldSeed");
        fields.emplace_back(
            DebrisField{{root_.presentation_random(), fieldSeed, float(*cellSize), *count},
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
    Vec2U biggest;
    bool ready = true;
    for (auto& option : field.options) {
        if (!option.texture) {
            auto texture = textureGroup_->load_texture(option.path);
            if (!texture)
                return std::unexpected(std::move(texture.error()));
            option.texture = std::move(*texture);
        }
        if (option.texture)
            biggest = biggest.piecewise_max(option.texture->size());
        else
            ready = false;
    }
    if (ready)
        field.screenBuffer = std::ceil(float(biggest.max()) * float(std::numbers::sqrt2));
    return {};
}

}  // namespace Star
