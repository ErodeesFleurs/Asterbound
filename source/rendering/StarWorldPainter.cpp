import std;
import star.image_metadata_database;
import star.algorithm;
import star.format;
import star.json;
import star.json_codec;
import star.json_extra;
import star.id_map;
import star.game_types;
import star.interpolation;
import star.image;
import star.list;
import star.map;
import star.math_common;
import star.vector;
import star.matrix3;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.random;
import star.casting;
import star.strong_typedef;
import star.ordered_map;
import star.lru_cache;
import star.time;
import star.ttl_cache;
import star.content_runtime;
import star.bi_map;
import star.poly;
import star.font;
import star.string;
import star.text;
import star.color;
import star.asset_path;
import star.set;

import star.io_device;
import star.ref_ptr;
import star.logging;

import star.world_geometry;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.entity_rendering_types;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.plant_database;
import star.parallax;
import star.particle;
import star.weather_types;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.material_render_profile;
import star.renderer;
import star.render_graph;
import star.tile_drawer;
import star.tile_painter;
import star.asset_texture_group;
import star.environment_painter;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable_painter;
import star.world_camera;
import star.world_painter;
import star.drawable;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.animation;

namespace Star {

namespace {
// Compile only topology. No camera, texture, material or frame reference may
// escape into these immutable schedules. A cached input is not a new write.
enum class WorldPass { Mask, Bounce, Shadow, Layers, Reflection, Scene, Liquid, Composite };

struct WorldSchedule {
    std::array<WorldPass, 4> steps{};
    unsigned count = 0;

    static std::expected<WorldSchedule, std::string>
    compile(RenderGraph& graph, std::array<RenderGraph::Pass, 4> const& passes,
            std::array<WorldPass, 4> const& operations) {
        auto plan = graph.compile();
        if (!plan)
            return std::unexpected(std::move(plan.error()));
        WorldSchedule result;
        for (auto pass : plan->order()) {
            auto slot = std::ranges::find(passes, pass) - passes.begin();
            result.steps[result.count++] = operations[slot];
        }
        return result;
    }

    auto order() const {
        return std::span(steps).first(count);
    }
};

auto const& surface_schedule(bool mask, bool bounce, bool shadow) {
    static auto const schedules = [] {
        std::array<std::expected<WorldSchedule, std::string>, 8> variants;
        for (unsigned flags = 0; flags < variants.size(); ++flags) {
            RenderGraph graph;
            auto geometry = graph.resource("Frame geometry", true);
            auto lights = graph.resource("Frame lighting", true);
            auto sprites = graph.resource("Sprite mask");
            auto indirect = graph.resource("Bounce patches");
            auto visibility = graph.resource("Terrain visibility");
            auto color = graph.resource("World color");
            auto m = graph.pass("Sprite casters");
            auto b = graph.pass("Terrain bounce");
            auto s = graph.pass("Terrain shadow");
            auto w = graph.pass("Ordered world layers");
            graph.read(m, geometry);
            graph.write(m, sprites);
            graph.read(b, geometry);
            graph.read(b, lights);
            graph.write(b, indirect);
            graph.read(s, geometry);
            graph.read(s, lights);
            if (flags & 1) {
                graph.read(s, sprites);
                graph.read(w, sprites);
            }
            graph.write(s, visibility);
            graph.read(w, geometry);
            graph.read(w, lights);
            if (flags & 2)
                graph.read(w, indirect);
            if (flags & 4)
                graph.read(w, visibility);
            graph.write(w, color);
            graph.output(color);
            variants[flags] = WorldSchedule::compile(graph, {m, b, s, w},
                                                     {WorldPass::Mask, WorldPass::Bounce,
                                                      WorldPass::Shadow, WorldPass::Layers});
        }
        return variants;
    }();
    return schedules[unsigned(mask) | (unsigned(bounce) << 1) | (unsigned(shadow) << 2)];
}

auto const& water_schedule(bool reflection) {
    static auto const schedules = [] {
        std::array<std::expected<WorldSchedule, std::string>, 2> variants;
        for (unsigned reflect = 0; reflect < variants.size(); ++reflect) {
            RenderGraph graph;
            auto background = graph.resource("Pre-liquid world", true);
            auto reflected = graph.resource("Reflected foreground");
            auto scene = graph.resource("Refraction source");
            auto liquid = graph.resource("Liquid coverage");
            auto color = graph.resource("Composited water");
            auto r = graph.pass("World reflection");
            auto c = graph.pass("Scene capture");
            auto l = graph.pass("Liquid tiles");
            auto w = graph.pass("Water composite");
            graph.read(r, background);
            graph.write(r, reflected);
            graph.read(c, background);
            graph.write(c, scene);
            // Drawing liquid modifies the world target. Both captures must
            // observe the original before any transparent liquid is submitted.
            graph.read(l, background);
            graph.after(l, c);
            if (reflect) {
                graph.after(l, r);
                graph.read(w, reflected);
            }
            graph.write(l, liquid);
            graph.read(w, scene);
            graph.read(w, liquid);
            graph.write(w, color);
            graph.output(color);
            variants[reflect] = WorldSchedule::compile(graph, {r, c, l, w},
                                                       {WorldPass::Reflection, WorldPass::Scene,
                                                        WorldPass::Liquid, WorldPass::Composite});
        }
        return variants;
    }();
    return schedules[reflection];
}
}  // namespace

WorldPainter::WorldPainter(ConstructionKey, Root& root) : root_(root) {
    clientCamera_.set_screen_size({800, 600});
    clientCamera_.set_center_world_position(Vec2F());
}

std::expected<std::shared_ptr<WorldPainter>, StarException> WorldPainter::create(Root& root) {
    auto painter = std::make_shared<WorldPainter>(ConstructionKey{}, root);
    auto initialized = painter->refresh_resources_(root.content().capture());
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return painter;
}

std::expected<void, StarException>
WorldPainter::refresh_resources_(ContentSnapshot const& content) {
    auto const generation = content.publication();
    if (assets_ && assetsGeneration_ == generation)
        return {};

    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (auto initialized = initialize_(**assets); !initialized)
        return initialized;

    imageMetadata_.reset();
    invalidate_lighting_texture();
    assets_ = std::move(*assets);
    assetsGeneration_ = generation;
    return {};
}

std::expected<void, StarException> WorldPainter::initialize_(Assets const& assets) {
    auto highlightConfig = assets.json("/highlights.config");
    if (!highlightConfig)
        return std::unexpected(std::move(highlightConfig.error()));
    auto directives = highlightConfig->get("highlightDirectives");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    auto entries = directives->iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    decltype(highlightDirectives_) highlights;
    for (auto const& p : *entries) {
        auto type = enum_value<ENTITY_HIGHLIGHT_EFFECT_TYPE_NAMES>(p.first);
        if (!type)
            return std::unexpected(std::move(type.error()));
        auto underlay = p.second.get<String>("underlay", "");
        if (!underlay)
            return std::unexpected(std::move(underlay.error()));
        auto overlay = p.second.get<String>("overlay", "");
        if (!overlay)
            return std::unexpected(std::move(overlay.error()));
        highlights.set(*type, {Directives(std::move(*underlay)), Directives(std::move(*overlay))});
    }
    auto loadVector = [&assets](String const& path) -> std::expected<Vec2F, StarException> {
        auto json = assets.json(path);
        if (!json)
            return std::unexpected(std::move(json.error()));
        return json->as<Vec2F>();
    };
    auto offset = loadVector("/rendering.config:entityBarOffset");
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    auto spacing = loadVector("/rendering.config:entityBarSpacing");
    if (!spacing)
        return std::unexpected(std::move(spacing.error()));
    auto size = loadVector("/rendering.config:entityBarSize");
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto iconOffset = loadVector("/rendering.config:entityBarIconOffset");
    if (!iconOffset)
        return std::unexpected(std::move(iconOffset.error()));
    auto preloadJson = assets.json("/rendering.config:preloadTextureChance");
    if (!preloadJson)
        return std::unexpected(std::move(preloadJson.error()));
    auto preload = preloadJson->as<float>();
    if (!preload)
        return std::unexpected(std::move(preload.error()));

    highlightConfig_ = std::move(*highlightConfig);
    highlightDirectives_ = std::move(highlights);
    entityBarOffset_ = *offset;
    entityBarSpacing_ = *spacing;
    entityBarSize_ = *size;
    entityBarIconOffset_ = *iconOffset;
    preloadTextureChance_ = *preload;
    // These values are validated only when their render pass is reached.
    maxHighlightLevel_.reset();
    particleSettings_.reset();
    lightMapMultiplier_.reset();
    return {};
}

std::expected<void, StarException> WorldPainter::render_init(std::shared_ptr<Renderer> renderer) {
    auto binding = root_.content().pin();
    if (auto result = refresh_resources_(binding.snapshot()); !result)
        return result;
    auto textureGroup = renderer->create_texture_group(TextureGroupSize::Large);
    if (!textureGroup)
        return std::unexpected(std::move(textureGroup.error()));
    auto textPainter = TextPainter::create(root_, renderer, *textureGroup);
    if (!textPainter)
        return std::unexpected(std::move(textPainter.error()));
    auto tilePainter = TilePainter::create(root_, renderer);
    if (!tilePainter)
        return std::unexpected(std::move(tilePainter.error()));
    auto environmentPainter = EnvironmentPainter::create(root_, renderer);
    if (!environmentPainter)
        return std::unexpected(std::move(environmentPainter.error()));
    auto drawablePainter =
        std::make_shared<DrawablePainter>(renderer,
                                          std::make_shared<AssetTextureGroup>(root_,
                                                                              std::move(
                                                                                  *textureGroup)));
    renderer_ = std::move(renderer);
    textPainter_ = std::move(*textPainter);
    tilePainter_ = std::move(*tilePainter);
    drawablePainter_ = std::move(drawablePainter);
    environmentPainter_ = std::move(*environmentPainter);
    invalidate_lighting_texture();
    return {};
}

void WorldPainter::release_render_resources() {
    entityDrawableLayers_ = {};
    particleLayers_ = {};
    emberPoses_ = decltype(emberPoses_){};
    terrainCache_ = {};
    invalidate_lighting_texture();
    tilePainter_.reset();
    environmentPainter_.reset();
    drawablePainter_.reset();
    textPainter_.reset();
    renderer_.reset();
    imageMetadata_.reset();
    assets_.reset();
}

void WorldPainter::set_camera_position(WorldGeometry const& geometry, Vec2F const& position) {
    clientCamera_.set_world_geometry(geometry);
    clientCamera_.set_center_world_position(position);
}

WorldCamera& WorldPainter::camera() {
    return clientCamera_;
}

std::optional<std::reference_wrapper<TileDrawer>> WorldPainter::tile_drawer() const {
    if (tilePainter_)
        return std::ref(static_cast<TileDrawer&>(*tilePainter_));
    return std::nullopt;
}

void WorldPainter::update(float dt) {
    environmentPainter_->update(dt);
}

struct WorldPainter::LightingPass {
    struct Sunlight {
        Vec2F direction;
        float daylight;
    };
    struct Environment {
        Sunlight sun;
        Sunlight shadow;
        float time;
    };

    WorldRenderData const& renderData;
    LightTextureState& state;
    Environment const& environment;
    Vec2F offset;
    bool active;
    bool enabled;
    bool tintChanged;
    bool upload;
};

// Bin changed receivers in the actual shadow target. Disjoint beams must not
// invalidate the static buildings between them. A row mask also makes overlapping
// lights cheap to union and ensures no target pixel is shaded twice.
struct WorldPainter::TerrainDamage {
    static constexpr unsigned BINS = 32;
    std::array<std::uint32_t, BINS> rows{};
    unsigned bounceMask = 0;
    Vec2U target;
    Vec2U step;
    Vec2F binSize;
    struct Projection {
        RectF area;
        float span = 0;
    };
    std::array<Projection, 4> projections;
    std::size_t projectionCount = 0;
    Vec2F sunOffset{};
    float sunSpan = 0;

    TerrainDamage(Vec2U screen, unsigned divisor)
        : target(std::max(1u, screen.x() / divisor), std::max(1u, screen.y() / divisor)),
          step((target + Vec2U::filled(BINS - 1)) / BINS),
          binSize(Vec2F(step).piecewise_multiply(Vec2F(screen)).piecewise_divide(Vec2F(target))) {}

    bool has_shadow() const {
        return std::ranges::any_of(rows, [](auto row) { return row != 0; });
    }

    static unsigned bin(float pixel, float size) {
        return static_cast<unsigned>(std::clamp(pixel / size, 0.0f, float(BINS)));
    }

    void mark(unsigned y, float left, float right) {
        unsigned const first = bin(left, binSize.x());
        unsigned const end = std::min(BINS, bin(right, binSize.x()) + 1);
        if (first < end && right >= 0.0f)
            rows[y] |= (~0u << first) & (~0u >> (BINS - end));
    }

    void add(RectF const& rect) {
        if (rect.is_empty())
            return;
        auto const area = rect.padded(2.0f);
        for (unsigned y = bin(area.min().y(), binSize.y());
             y < BINS && y * binSize.y() <= area.max().y(); ++y)
            mark(y, area.min().x(), area.max().x());
    }

    template <typename Visit>
    void light_rows(Vec2F source, float range, Visit visit) {
        for (unsigned y = bin(source.y() - range, binSize.y()); y < BINS; ++y) {
            float const bottom = y * binSize.y();
            if (bottom > source.y() + range)
                break;
            float const top = bottom + binSize.y();
            float const dy = std::max({bottom - source.y(), source.y() - top, 0.0f});
            float const dx = std::sqrt(std::max(0.0f, range * range - dy * dy));
            visit(y, bottom, top, source.x() - dx, source.x() + dx);
        }
    }

    void add_light(RectF const& area) {
        if (area.min().x() == std::numeric_limits<float>::lowest()) {
            add(area);
            return;
        }
        light_rows(area.center(), area.size().x() * 0.5f + 2,
                   [&](unsigned y, float, float, float left, float right) {
                       mark(y, left, right);
                   });
    }

    void project(RectF const& blocker, RectF const& area, float span) {
        // Multiple wrapped images may cast in opposite directions.
        if (area.min().x() == std::numeric_limits<float>::lowest()) {
            add(area);
            return;
        }
        auto const source = area.center();
        float const range = area.size().x() * 0.5f + 2;
        // A ray connects receiver R to an endpoint E in the light's penumbra.
        // If it crosses B, R = B + k(B - E), k >= 0. Intersect those possible
        // projections with each row before taking X bounds, not one large box.
        auto const box = blocker.padded(2.0f);
        auto const lo = box.min() - source - Vec2F::filled(span);
        auto const hi = box.max() - source + Vec2F::filled(span);
        // The endpoint is at most span from the source S. By the reverse
        // triangle inequality |R-S| >= d + k*(d-span), where d is the
        // distance to the closest point of the box, not its nearest axis.
        auto const distance = (source - box.nearest_coord_to(source)).magnitude();
        if (distance > range)
            return;
        if (distance <= span) {
            add_light(area);
            return;
        }
        float const limit = (range - distance) / (distance - span);
        light_rows(source, range,
                   [&](unsigned y, float bottom, float top, float left, float right) {
                       float first = 0.0f, last = limit;
                       // box.min.y + k*lo.y <= top; box.max.y + k*hi.y >= bottom.
                       if (lo.y() > 0)
                           last = std::min(last, (top - box.min().y()) / lo.y());
                       else if (lo.y() < 0)
                           first = std::max(first, (top - box.min().y()) / lo.y());
                       else if (box.min().y() > top)
                           return;
                       if (hi.y() < 0)
                           last = std::min(last, (bottom - box.max().y()) / hi.y());
                       else if (hi.y() > 0)
                           first = std::max(first, (bottom - box.max().y()) / hi.y());
                       else if (box.max().y() < bottom)
                           return;
                       if (last < first)
                           return;
                       left = std::max(left, box.min().x() + lo.x() * (lo.x() < 0 ? last : first));
                       right =
                           std::min(right, box.max().x() + hi.x() * (hi.x() > 0 ? last : first));
                       if (left <= right)
                           mark(y, left, right);
                   });
    }

    // Union projections in the receiver mask, not before projection. Two
    // actors on opposite sides of a lamp need not dirty the entire light.
    void add_blocker(RectF const& bounds) {
        if (sunSpan > 0)
            add(bounds.combined(bounds.translated(sunOffset)).padded(sunSpan));
        for (auto const& [area, span] : std::span(projections).first(projectionCount))
            if (area.padded(span + 2).intersects(bounds))
                project(bounds, area, span);
    }

    void expose(Vec2F shift, RectF const& viewport) {
        for (unsigned axis = 0; axis < 2; ++axis) {
            if (shift[axis] == 0)
                continue;
            auto strip = viewport;
            if (shift[axis] > 0)
                strip.max()[axis] = viewport.min()[axis] + shift[axis];
            else
                strip.min()[axis] = viewport.max()[axis] + shift[axis];
            add(strip);
        }
    }

    void draw(Renderer& renderer, Vec2U scroll) const {
        // Each logical rectangle crosses at most one physical seam per axis.
        // Split it there instead of copying the entire retained target on pan.
        auto emit = [&](Vec2U lo, Vec2U hi) {
            auto start = lo + scroll;
            for (unsigned axis = 0; axis < 2; ++axis)
                if (start[axis] >= target[axis])
                    start[axis] -= target[axis];
            auto const stop = start + (hi - lo);
            for (unsigned y = start.y(); y < stop.y();) {
                auto const bottom = y == target.y() ? 0u : y;
                auto const height = std::min(target.y() - bottom, stop.y() - y);
                for (unsigned x = start.x(); x < stop.x();) {
                    auto const left = x == target.x() ? 0u : x;
                    auto const width = std::min(target.x() - left, stop.x() - x);
                    renderer.render(
                        render_flat_rect(RectF(left, bottom, left + width, bottom + height),
                                         Vec4B::filled(255)));
                    x += width;
                }
                y += height;
            }
        };
        for (unsigned y = 0; y < BINS && y * step.y() < target.y();) {
            unsigned end = y + 1;
            while (end < BINS && rows[end] == rows[y])
                ++end;
            auto mask = rows[y];
            while (mask) {
                unsigned const x = std::countr_zero(mask);
                unsigned const next = x + std::countr_one(mask >> x);
                if (x * step.x() >= target.x())
                    break;
                emit({x * step.x(), y * step.y()},
                     {std::min(next * step.x(), target.x()), std::min(end * step.y(), target.y())});
                mask = next == BINS ? 0 : mask & (~0u << next);
            }
            y = end;
        }
    }
};

std::expected<void, StarException> WorldPainter::render(WorldFrames::Frame const& frame,
                                                        ConfigurationSnapshot const& settings) {
    camera_.restore_render_transform(frame.view.camera);
    return render_(frame.data(), settings, {});
}

std::expected<void, StarException>
WorldPainter::render(WorldRenderData const& renderData,
                     std::function<std::expected<bool, StarException>()> lightWaiter) {
    clientCamera_.set_screen_size(renderer_->screen_size());
    camera_.restore_render_transform(clientCamera_.render_transform());
    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    return render_(renderData, (*configuration)->snapshot(), lightWaiter);
}

std::expected<void, StarException>
WorldPainter::render_(WorldRenderData const& renderData, ConfigurationSnapshot const& settings,
                      std::function<std::expected<bool, StarException>()> const& lightWaiter) {
    auto binding = root_.content().pin();
    viewport_ = RectF::with_size({}, Vec2F(camera_.screen_size()));
    worldScale_ = camera_.pixel_ratio() * TILE_PIXELS;
    if (auto result = refresh_resources_(binding.snapshot()); !result)
        return result;
    if (!imageMetadata_) {
        auto imageMetadata = binding.snapshot().get<ImageMetadataDatabase>();
        if (!imageMetadata)
            return std::unexpected(std::move(imageMetadata.error()));
        imageMetadata_ = std::move(*imageMetadata);
    }
    if (auto result = tilePainter_->setup(camera_, renderData); !result)
        return std::unexpected(std::move(result.error()));

    auto releaseTiles = make_scope_exit([&] { tilePainter_->cleanup(); });

    // Stars, Debris Fields, Sky, and Orbiters
    auto textureTimeout = environmentPainter_->begin_frame();
    if (!textureTimeout)
        return std::unexpected(std::move(textureTimeout.error()));

    auto cleanup = make_scope_exit([&] {
        textPainter_->cleanup(*textureTimeout);
        drawablePainter_->cleanup(*textureTimeout);
    });

    // Use a fixed pixel ratio for certain things.
    float pixelRatioBasis = camera_.screen_size()[1] / 1080.0f;
    float starAndDebrisRatio = lerp(0.0625f, pixelRatioBasis * 2.0f, camera_.pixel_ratio());
    float orbiterAndPlanetRatio = lerp(0.125f, pixelRatioBasis * 3.0f, camera_.pixel_ratio());

    using BackOrbiters = EnvironmentPainter::BackOrbiters;
    auto const order = renderData.skyRenderData.type == SkyType::Atmosphereless
                           ? BackOrbiters::InFrontOfSky
                           : BackOrbiters::BehindHorizon;
    if (auto result =
            environmentPainter_->render_environment(Vec2F(camera_.screen_size()),
                                                    starAndDebrisRatio, orbiterAndPlanetRatio,
                                                    renderData.skyRenderData, order);
        !result)
        return std::unexpected(std::move(result.error()));

    if (lightWaiter) {
        auto waited = lightWaiter();
        if (!waited)
            return std::unexpected(std::move(waited.error()));
    }
    // Replacing a shader resets its uniforms even when the asset generation is unchanged.
    if (surfaceEffectRevision_ != renderer_->surface_effect_revision()) {
        invalidate_lighting_texture();
        surfaceEffectRevision_ = renderer_->surface_effect_revision();
    }
    if (auto result = update_surface_settings_(settings); !result)
        return result;
    // All retained inputs below are updated in place. A failed frame must never
    // leave the next frame comparing them against an older framebuffer.
    auto& cache = terrainCache_;
    bool const hadShadows = std::exchange(cache.shadows, false);
    bool const hadBounce = std::exchange(cache.bounce, false);
    if (auto result = tilePainter_->prepare_surface_maps(camera_, renderData, enhancedLighting_,
                                                         waterEffects_);
        !result)
        return result;
    // Daylight can shadow fullbright water; local sources need a published lightmap.
    bool spriteMask = false;
    bool const lightingEnabled =
        !renderData.isFullbright && renderData.lightMapRevision.has_value();
    bool const terrainReceives = enhancedLighting_ && lightingEnabled && !renderData.tiles.empty();
    bool const surfaceWater = waterEffects_ && tilePainter_->has_surface_water();
    bool const cullPasses = renderer_->can_cull_surface_passes(surfaceWater);
    bool const reflectWater =
        surfaceWater && (!cullPasses || (waterReflectionStrength_ > 0.0f &&
                                         tilePainter_->has_surface_reflection()));
    // Match SkyRenderData::visit_orbiters: from screen center toward the sun,
    // with +Y up. Airless worlds still have a sun even when skyAlpha is zero.
    auto const& sky = renderData.skyRenderData;
    bool const tracking =
        sunFollowsSky_ && (sky.type == SkyType::Atmospheric || sky.type == SkyType::Atmosphereless);
    LightingPass::Sunlight const sun{tracking ? Vec2F::with_angle(sky.orbitAngle)
                                              : waterShadowDirection_,
                                     std::clamp(sky.dayLevel, 0.0f, 1.0f)};
    // The water harmonics and world-anchored post effects share presentation
    // time, which freezes while paused and does not advance the simulation.
    LightingPass::Environment environment{sun, sun,
                                          static_cast<float>(std::fmod(sky.epochTime, 64.0))};
    bool const shadowSource = !cullPasses || sun.daylight > 0.0f ||
                              (lightingEnabled && renderData.surfaceLightEmitterCount != 0);
    shadowReady_ = terrainReceives && terrainShadows_ && waterShadowStrength_ > 0.0f &&
                   (sun.daylight > 0.0f || renderData.surfaceLightEmitterCount);
    bounceReady_ = terrainReceives && terrainBounce_ && renderData.surfaceLightEmitterCount != 0;
    bool const cacheShadows =
        shadowReady_ && cullPasses && renderer_->can_cache_terrain_pass(false);
    bool const cacheBounce = bounceReady_ && cullPasses && renderer_->can_cache_terrain_pass(true);
    if (cacheShadows) {
        // Quantize only the retained target. Use the same sample for damage
        // and drawing so a partial update cannot mix two different ray fans.
        // At four tiles of reach, half a step moves the tip < 1/128 tile.
        constexpr float ANGLE_STEP = 2 * std::numbers::pi_v<float> / 2048;
        auto& shadow = environment.shadow;
        shadow.daylight = std::round(sun.daylight * 255.0f) / 255.0f;
        if (tracking)
            shadow.direction =
                shadow.daylight > 0.0f
                    ? Vec2F::with_angle(std::round(sky.orbitAngle / ANGLE_STEP) * ANGLE_STEP)
                    : waterShadowDirection_;
    }
    // With unified terrain receivers, water reads visibility from the shadow
    // target. Only its daylight specular term still traces independent rays.
    bool const waterMask =
        surfaceWater && waterShadowStrength_ > 0.0f && shadowSource &&
        (!cacheShadows || (waterSpecularStrength_ > 0.0f && sun.daylight > 0.0f));
    auto const size = camera_.screen_size();
    auto const screenMin = camera_.world_screen_rect().min();
    auto const width = renderData.geometry.width();
    auto const epoch = assets_->reload_epoch();
    auto releaseShapes = make_scope_exit([&] { entityShapes_.fill(std::nullopt); });
    // Receiver patches are tile-relative. A sub-tile pan leaves their inputs
    // intact, even if the shadow target cannot represent the translation.
    bool const sameRegion = (hadShadows || hadBounce) && cache.size == size &&
                            cache.scale == worldScale_ && cache.worldWidth == width &&
                            cache.assetEpoch == epoch &&
                            Vec2I::floor(cache.screenMin) == Vec2I::floor(screenMin);
    bool reuseShadows = cacheShadows && hadShadows && sameRegion && cache.divisor == shadowDivisor_;
    cache.shift = {};
    if (reuseShadows && cache.screenMin != screenMin) {
        Vec2F const shift = (cache.screenMin - screenMin) * worldScale_;
        for (unsigned axis = 0; axis < 2; ++axis) {
            if (shift[axis] == 0)
                continue;
            // Odd target extents and fractional steps change the sampling
            // lattice. Never interpolate the history or accumulate drift.
            float const delta = shift[axis] / shadowDivisor_;
            if (size[axis] % shadowDivisor_ || std::abs(shift[axis]) >= size[axis] ||
                delta != std::round(delta)) {
                reuseShadows = false;
                break;
            }
            int const extent = static_cast<int>(size[axis] / shadowDivisor_);
            cache.scroll[axis] =
                (static_cast<int>(cache.scroll[axis]) - static_cast<int>(delta) + extent) % extent;
        }
        if (reuseShadows)
            cache.shift = shift;
    }
    if (!reuseShadows)
        cache.scroll = {};
    // Publish the pixels once, before any consumer. Each pass still owns its uniforms.
    auto& light = lightPublication_;
    bool tintChanged = false, upload = false;
    Vec2F lightOffset{};
    if (lightingEnabled) {
        auto revision = tilePainter_->prepare_lighting(renderData);
        if (!revision)
            return std::unexpected(std::move(revision.error()));
        bool previewsChanged = !std::ranges::equal(light.previews, renderData.lightPreviews);
        tintChanged = light.liquidRevision != *revision || previewsChanged;
        upload = light.revision != renderData.lightMapRevision || tintChanged;
        if (upload) {
            if (auto result = tilePainter_->upload_lighting(renderData); !result)
                return result;
            light.revision = renderData.lightMapRevision;
            light.liquidRevision = *revision;
            if (previewsChanged)
                light.previews = renderData.lightPreviews;
            light.neutralBound = false;
        }
        // Wrap the published window as a unit, not its left edge. The asynchronous
        // lightmap can still be centered on the other side of the camera seam.
        auto const halfSize = Vec2F(renderData.lightMap.size()) * 0.5f;
        auto const center = camera_.world_to_screen(Vec2F(renderData.lightMinPosition) + halfSize);
        lightOffset = center - halfSize * worldScale_;
    } else if (!light.neutralBound) {
        static Image const neutral = Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);
        if (auto result = renderer_->set_shared_texture("lightMap", neutral); !result)
            return result;
        light.neutralBound = true;
        light.revision.reset();
    }
    auto plan = [&](LightTextureState& state, bool active) {
        return LightingPass{renderData,  state,  environment,
                            lightOffset, active, active && lightingEnabled,
                            tintChanged, upload};
    };
    auto const world = plan(worldLight_, true);
    auto const reflection = plan(reflectionLight_, reflectWater);
    auto const water = plan(waterLight_, surfaceWater);
    auto dirty = terrain_damage_(world, reuseShadows, cacheBounce && hadBounce && sameRegion);
    if (shadowReady_ || waterMask) {
        bool const localOnly = cacheShadows && sun.daylight <= 0.0f;
        if (auto result = update_casters_(renderData, dirty, localOnly); !result)
            return result;
    } else {
        cache.casters.clear();
        cache.casterBounds.clear();
    }
    bool const drawShadow = dirty.has_shadow();
    auto const shadow = plan(shadowLight_, drawShadow);
    // The sprite target clears each frame. Rebuild it only for consumers
    // tracing new rays (water also uses it for specular highlights).
    spriteMask = (drawShadow || waterMask) && !cache.casters.empty();
    auto const& schedule = surface_schedule(spriteMask, dirty.bounceMask != 0, drawShadow);
    if (!schedule)
        return std::unexpected(RendererException::format("World graph: {}", schedule.error()));
    for (auto pass : schedule->order()) {
        if (pass == WorldPass::Mask) {
            if (auto result = render_surface_sprite_mask_(); !result)
                return result;
        } else if (pass == WorldPass::Bounce) {
            if (auto result = select_effect_("terrainBounce"); !result)
                return result;
            if (auto result = tilePainter_->bind_terrain_pass(true); !result)
                return result;
            if (auto result = renderer_->render_terrain_bounce(dirty.bounceMask); !result)
                return result;
        } else if (pass == WorldPass::Shadow) {
            if (auto result = select_effect_("terrainShadow"); !result)
                return result;
            if (auto result = setup_lighting_(shadow); !result)
                return result;
            if (auto result = setup_receiver_visibility_(shadow, spriteMask); !result)
                return result;
            auto const bounds = cacheShadows ? std::span<RectF const>(cache.casterBounds)
                                             : std::span<RectF const>{};
            if (auto result = tilePainter_->bind_terrain_pass(false, bounds); !result)
                return result;
            if (auto result = set_parameter_("surfaceScreenSize", Vec2F(camera_.screen_size()),
                                             shadowLight_.screenSize);
                !result)
                return result;
            dirty.draw(*renderer_, cache.scroll);
        } else {
            if (spriteMask || dirty.bounceMask || drawShadow)
                if (auto result = select_effect_("world"); !result)
                    return result;
            if (auto result = setup_world_surface_(world, spriteMask); !result)
                return result;

            // These inputs belong to the primary world, not worldReflection.
            // Publish even with native surface lighting off or an unchanged sky.
            Vec4F const postSun(sun.direction.x(), sun.direction.y(), sun.daylight, sky.skyAlpha);
            if (auto result = renderer_->set_effect_parameter("postSun", postSun); !result)
                return result;
            auto const skyColor = (sky.topRectColor.to_linear().to_rgb_f() +
                                   sky.bottomRectColor.to_linear().to_rgb_f()) *
                                  0.5f;
            if (auto result = renderer_->set_effect_parameter("postSky", Vec4F(skyColor, 1.0f));
                !result)
                return result;
            Vec4F const postView(screenMin.x(), screenMin.y(), worldScale_, environment.time);
            if (auto result = renderer_->set_effect_parameter("postView", postView); !result)
                return result;

            if (shadowReady_) {
                if (auto result = tilePainter_->bind_submerged_receiver_maps(); !result)
                    return result;
            }

            if (auto result =
                    render_layers_(renderData, reflection, water, spriteMask, surfaceWater);
                !result)
                return result;
        }
    }
    if (cacheShadows || cacheBounce) {
        cache.screenMin = screenMin;
        cache.size = size;
        cache.scale = worldScale_;
        cache.worldWidth = width;
        cache.assetEpoch = epoch;
        cache.divisor = shadowDivisor_;
        cache.shadows = cacheShadows;
        cache.bounce = cacheBounce;
    }
    return {};
}

std::expected<void, StarException> WorldPainter::flush_pending_() {
    if (renderer_->immediate_primitives().empty())
        return {};
    return renderer_->flush();
}

std::expected<void, StarException>
WorldPainter::render_layers_(WorldRenderData const& renderData, LightingPass const& reflection,
                             LightingPass const& water, bool spriteMask, bool surfaceWater) {
    // Parallax layers

    auto cameraCenter = camera_.center_world_position();
    auto parallaxDelta = camera_.world_geometry().diff(cameraCenter, previousCameraCenter_);
    if (parallaxDelta.magnitude() > 10)
        parallaxWorldPosition_ = cameraCenter;
    else
        parallaxWorldPosition_ += parallaxDelta;
    previousCameraCenter_ = cameraCenter;
    parallaxWorldPosition_[1] = cameraCenter[1];

    if (auto layers = renderData.parallaxLayers.samples(); !layers.empty()) {
        if (auto result =
                environmentPainter_->render_parallax_layers(parallaxWorldPosition_, camera_, layers,
                                                            renderData.skyRenderData);
            !result)
            return std::unexpected(std::move(result.error()));
    }

    // Main world layers

    // Route references, not moved drawable lists. Display data remains reusable
    // for another presentation of the same logical tick.
    route_entity_drawables(entityDrawableLayers_, renderData.entityDrawables);

    auto nextLayer = entityDrawableLayers_.begin();
    auto renderEntitiesUntil =
        [this,
         &nextLayer](std::optional<EntityRenderLayer> until) -> std::expected<void, StarException> {
        while (nextLayer != entityDrawableLayers_.end() && (!until || nextLayer->first < *until)) {
            for (auto const& group : nextLayer->second) {
                if (auto result = draw_entity_layer_(group.drawables.get(), group.highlightEffect);
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
            ++nextLayer;
        }

        return flush_pending_();
    };

    if (auto r = renderEntitiesUntil(RENDER_LAYER_BACKGROUND_OVERLAY); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = draw_drawable_set_(renderData.backgroundOverlays); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_BACKGROUND_TILE); !r)
        return std::unexpected(std::move(r.error()));
    auto const tileTransformation = TilePainter::tile_transformation(camera_);
    if (auto r = tilePainter_->render_background(tileTransformation); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_PLATFORM); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = tilePainter_->render_midground(tileTransformation); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_BACK_PARTICLE); !r)
        return std::unexpected(std::move(r.error()));

    if (!particleSettings_) {
        auto asInt = [](Json const& value) { return value.as<std::int64_t>(); };
        auto fontSize = assets_->json("/rendering.config:textParticleFontSize").and_then(asInt);
        if (!fontSize)
            return std::unexpected(std::move(fontSize.error()));
        auto padding =
            assets_->json("/rendering.config:particleRenderWindowPadding").and_then(asInt);
        if (!padding)
            return std::unexpected(std::move(padding.error()));
        particleSettings_.emplace(static_cast<int>(*fontSize), static_cast<float>(*padding));
    }
    auto const pixelRatio = camera_.pixel_ratio();
    auto const renderWindow = viewport_.padded(particleSettings_->padding);
    auto const textPixelSize = particleSettings_->fontSize * pixelRatio;
    auto const worldCenter = camera_.center_world_position();
    auto const screenCenter = viewport_.center();
    // Keep only frame-local indices, in submission order. Resolve assets at the original
    // draw point so a later layer cannot report an error ahead of an earlier one.
    for (auto& layer : particleLayers_)
        layer.clear();
    for (std::size_t i = 0; i < renderData.particles.size(); ++i) {
        auto const& particle = renderData.particles[i];
        auto const layerIndex = static_cast<std::size_t>(particle.layer);
        if (layerIndex >= particleLayers_.size())
            continue;
        if (particle.type == Particle::Type::Ember) {
            auto relative =
                renderData.geometry.nearest_to(worldCenter, particle.position) - worldCenter;
            // Match both ember projection paths before packing the compute input.
            auto position = relative * worldScale_ + screenCenter;
            auto radius = Vec2F::filled(std::abs(particle.size) * pixelRatio * 0.5f);
            if (viewport_.intersects(RectF(position - radius, position + radius), false))
                particleLayers_[layerIndex].push_back({i, relative, 0});
            continue;
        }
        auto const position = camera_.world_to_screen(particle.position);
        unsigned fontSize = 0;
        if (particle.type == Particle::Type::Text) {
            auto size = std::round(textPixelSize * particle.size);
            if (size <= 0 || particle.string.empty())
                continue;
            size = std::min(128.0f, size);
            if (!renderWindow.contains(position) &&
                !viewport_.padded(size * particle.string.utf8().size()).contains(position))
                continue;
            fontSize = static_cast<unsigned>(size);
        } else if (particle.type == Particle::Type::Textured ||
                   particle.type == Particle::Type::Animated) {
            bool const animated = particle.type == Particle::Type::Animated;
            if (animated && !particle.animation)
                continue;
            // Image dimensions require asset access. Grow the configured margin for magnification
            // and the full reach of a rotated animation offset before requesting any metadata.
            if (!renderWindow.contains(position)) {
                float scale = std::abs(particle.size);
                float reach = particleSettings_->padding * std::max(1.0f, scale * pixelRatio);
                if (animated)
                    reach += particle.animation->offset_radius() * scale * worldScale_;
                if (!viewport_.padded(reach).contains(position))
                    continue;
            }
        } else if (particle.type == Particle::Type::Streak) {
            // Broad phase only. Include the whole tail even if the head is across the seam;
            // the draw pass tests the actual quad, including exact edge contact.
            if (!viewport_.contains(position)) {
                float reach = std::abs(particle.size) * pixelRatio;
                reach += 2.0f * std::abs(particle.length) * pixelRatio;
                if (!viewport_.padded(reach).contains(position))
                    continue;
            }
        } else {
            continue;
        }
        particleLayers_[layerIndex].push_back({i, position, fontSize});
    }

    if (auto r = render_particles_(renderData.particles, Particle::Layer::Back); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_LIQUID); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = surfaceWater
                     ? render_liquid_surface_(reflection, water, tileTransformation, spriteMask)
                     : tilePainter_->render_liquid(tileTransformation);
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_MIDDLE_PARTICLE); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = render_particles_(renderData.particles, Particle::Layer::Middle); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_FOREGROUND_TILE); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = tilePainter_->render_foreground(tileTransformation); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_FOREGROUND_OVERLAY); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = draw_drawable_set_(renderData.foregroundOverlays); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_FRONT_PARTICLE); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = render_particles_(renderData.particles, Particle::Layer::Front); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_OVERLAY); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = render_bars_(renderData.overheadBars); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil({}); !r)
        return std::unexpected(std::move(r.error()));

    auto dimLevel = std::round(renderData.dimLevel * 255);
    if (dimLevel != 0)
        renderer_->render(render_flat_rect(viewport_, Vec4B(renderData.dimColor, dimLevel), 0.0f));

    return {};
}

void WorldPainter::invalidate_lighting_texture() {
    lightPublication_ = {};
    worldLight_ = {};
    reflectionLight_ = {};
    waterLight_ = {};
    shadowLight_ = {};
    terrainCache_.shadows = false;
    terrainCache_.bounce = false;
    waterParameters_ = {};
    surfaceConfigRevision_.reset();
}

template <typename T>
std::expected<void, StarException>
WorldPainter::set_parameter_(std::string_view name, T const& value, std::optional<T>& previous) {
    // Avoid recording unchanged commands on the threaded renderer. Each effect
    // keeps its own values across switches; only commit successful setters.
    if (previous == value)
        return {};
    if (auto result = renderer_->set_effect_parameter(String(name), value); !result)
        return result;
    previous = value;
    return {};
}

std::expected<void, StarException> WorldPainter::setup_lighting_(LightingPass const& pass) {
    auto& state = pass.state;
    if (auto result = set_parameter_("lightMapEnabled", pass.enabled, state.lightEnabled); !result)
        return result;
    if (!pass.enabled)
        return set_parameter_("lightMapMultiplier", 1.0f, state.multiplier);
    if (!lightMapMultiplier_) {
        auto multiplier =
            assets_->json("/rendering.config:lightMapMultiplier").and_then(&Json::as<float>);
        if (!multiplier)
            return std::unexpected(std::move(multiplier.error()));
        lightMapMultiplier_ = *multiplier;
    }
    if (auto result = set_parameter_("lightMapMultiplier", *lightMapMultiplier_, state.multiplier);
        !result)
        return result;
    if (auto result = set_parameter_("lightMapScale", Vec2F::filled(worldScale_), state.scale);
        !result)
        return result;
    return set_parameter_("lightMapOffset", pass.offset, state.offset);
}

std::expected<void, StarException>
WorldPainter::update_surface_settings_(ConfigurationSnapshot const& snapshot) {
    if (surfaceConfigRevision_ == snapshot.revision)
        return {};
    auto const& settings = snapshot.value;
    auto enhanced = settings.get<bool>("enhancedLighting", false);
    if (!enhanced)
        return std::unexpected(std::move(enhanced.error()));
    auto water = settings.get<bool>("waterEffects", false);
    if (!water)
        return std::unexpected(std::move(water.error()));
    auto strength = [&](String const& key, double fallback,
                        double maximum) -> std::expected<float, StarException> {
        auto value = settings.get<double>(key, fallback);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!is_finite(*value) || *value < 0 || *value > maximum)
            return std::unexpected(
                RendererException::format("{} must be finite and between 0 and {}", key, maximum));
        return static_cast<float>(*value);
    };
    auto reflection = strength("waterReflectionStrength", 1, 1);
    if (!reflection)
        return std::unexpected(std::move(reflection.error()));
    auto refraction = strength("waterRefractionStrength", 1, 2);
    if (!refraction)
        return std::unexpected(std::move(refraction.error()));
    auto shadow = strength("waterShadowStrength", 0.45, 1);
    if (!shadow)
        return std::unexpected(std::move(shadow.error()));
    auto specular = strength("waterSpecularStrength", 0.6, 1);
    if (!specular)
        return std::unexpected(std::move(specular.error()));
    auto followsSky = settings.get<bool>("sunFollowsSky", true);
    if (!followsSky)
        return std::unexpected(std::move(followsSky.error()));
    auto direction =
        settings.get("waterShadowDirection", JsonArray{-0.6, 0.8}).and_then(json_decode<Vec2F>);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    if (!is_finite(direction->x()) || !is_finite(direction->y()) ||
        std::max(std::abs(direction->x()), std::abs(direction->y())) < 0.0001f ||
        std::max(std::abs(direction->x()), std::abs(direction->y())) > 1.0f)
        return std::unexpected(RendererException(
            "waterShadowDirection must be a nonzero finite vector with components in [-1,1]"));
    auto terrainShadows = settings.get<bool>("terrainShadows", true);
    if (!terrainShadows)
        return std::unexpected(std::move(terrainShadows.error()));
    auto terrainBounce = settings.get<bool>("terrainBounce", true);
    if (!terrainBounce)
        return std::unexpected(std::move(terrainBounce.error()));
    auto materialReflection = settings.get<bool>("materialReflection", true);
    if (!materialReflection)
        return std::unexpected(std::move(materialReflection.error()));
    auto quality = settings.get<std::int64_t>("terrainShadowQuality", 1);
    if (!quality)
        return std::unexpected(std::move(quality.error()));
    shadowDivisor_ = 4u >> std::clamp<std::int64_t>(*quality, 0, 2);
    terrainShadows_ = *terrainShadows;
    terrainBounce_ = *terrainBounce;
    materialReflection_ = *materialReflection;
    enhancedLighting_ = *enhanced && (terrainShadows_ || terrainBounce_ || materialReflection_);
    waterEffects_ = *water;
    waterReflectionStrength_ = *reflection;
    waterRefractionStrength_ = *refraction;
    waterShadowStrength_ = *shadow;
    waterSpecularStrength_ = *specular;
    sunFollowsSky_ = *followsSky;
    waterShadowDirection_ = direction->normalized();
    surfaceConfigRevision_ = snapshot.revision;
    return {};
}

std::expected<void, StarException> WorldPainter::select_effect_(String const& name) {
    auto selected = renderer_->switch_effect_config(name);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    if (!*selected)
        return std::unexpected(
            RendererException::format("Missing surface rendering effect '{}'", name));
    return {};
}

std::expected<void, StarException> WorldPainter::setup_world_surface_(LightingPass const& pass,
                                                                      bool spriteMask) {
    if (auto result = setup_lighting_(pass); !result)
        return result;
    if (auto result = set_parameter_("enhancedLightingEnabled", enhancedLighting_,
                                     pass.state.enhancedLighting);
        !result)
        return result;
    if (enhancedLighting_) {
        if (auto result =
                set_parameter_("terrainShadowEnabled", shadowReady_, pass.state.terrainShadows);
            !result)
            return result;
        if (auto result =
                set_parameter_("terrainBounceEnabled", bounceReady_, pass.state.terrainBounce);
            !result)
            return result;
        bool const custom = !renderer_->can_cull_surface_passes(&pass.state == &reflectionLight_);
        bool const optics = materialReflection_ && (custom || tilePainter_->has_material_optics());
        if (auto result =
                set_parameter_("materialReflectionEnabled", optics, pass.state.materialReflection);
            !result)
            return result;
        if (auto result = tilePainter_->bind_material_maps(custom || optics); !result)
            return result;
        if (auto result = tilePainter_->bind_surface_lights(); !result)
            return result;
        return setup_receiver_visibility_(pass, spriteMask);
    }
    return {};
}

std::expected<void, StarException>
WorldPainter::setup_receiver_visibility_(LightingPass const& pass, bool spriteMask) {
    auto& state = pass.state;
    if (auto result =
            set_parameter_("shadowScroll", Vec2F(terrainCache_.scroll), state.shadowScroll);
        !result)
        return result;
    if (auto result = set_parameter_("spriteOcclusionEnabled", spriteMask, state.spriteOcclusion);
        !result)
        return result;
    auto const& sun = &state == &shadowLight_ ? pass.environment.shadow : pass.environment.sun;
    if (auto result = set_parameter_("waterDaylight", sun.daylight, state.daylight); !result)
        return result;
    if (auto result =
            set_parameter_("waterShadowStrength", waterShadowStrength_, state.shadowStrength);
        !result)
        return result;
    return set_parameter_("waterShadowDirection", sun.direction, state.shadowDirection);
}

RectF WorldPainter::light_changes_(LightingPass const& world, bool reuse) {
    auto& cache = terrainCache_;
    auto const& frame = world.renderData;
    auto const size = frame.lightMap.size();
    if (!shadowReady_ || !frame.surfaceLightEmitterCount) {
        cache.lightSize = {};
        return RectF::null();
    }
    auto pixels = frame.lightMap.span();
    if (!reuse || cache.lightSize != size) {
        cache.lightPixels.assign(pixels.begin(), pixels.end());
        cache.lightSize = size;
        return viewport_;
    }
    bool const remapped = !world.state.offset ||
                          world.offset != *world.state.offset + cache.shift || world.tintChanged;
    if (!world.upload)
        return remapped ? viewport_ : RectF::null();

    // A new async publication need not have changed any lighting. Compare
    // only on publication, retaining the shadow cache's own previous pixels.
    RectI changed = RectI::null();
    for (std::size_t i = 0; i < pixels.size(); i += 3) {
        auto old = cache.lightPixels.data() + i;
        if (std::memcmp(old, pixels.data() + i, 3 * sizeof(float)) == 0)
            continue;
        std::memcpy(old, pixels.data() + i, 3 * sizeof(float));
        auto index = i / 3;
        changed.combine(Vec2I(index % size.x(), index / size.x()));
    }
    if (remapped)
        return viewport_;
    if (changed.is_null())
        return RectF::null();

    // Linear sampling extends half a texel past the cell. Clamped edge
    // texels can also contribute outside the published window.
    RectF area(world.offset + (Vec2F(changed.min()) - Vec2F::filled(0.5f)) * worldScale_,
               world.offset + (Vec2F(changed.max()) + Vec2F::filled(1.5f)) * worldScale_);
    for (unsigned axis = 0; axis < 2; ++axis) {
        if (changed.min()[axis] == 0)
            area.min()[axis] = viewport_.min()[axis];
        if (unsigned(changed.max()[axis] + 1) == size[axis])
            area.max()[axis] = viewport_.max()[axis];
    }
    return area;
}

WorldPainter::TerrainDamage WorldPainter::terrain_damage_(LightingPass const& world,
                                                          bool reuseShadows, bool reuseBounce) {
    auto& cache = terrainCache_;
    auto const& frame = world.renderData;
    TerrainDamage damage(camera_.screen_size(), shadowDivisor_);
    if (!shadowReady_ && !bounceReady_)
        return damage;
    auto const terrain = tilePainter_->terrain_changes();
    auto const lightChanges = light_changes_(world, reuseShadows);
    auto const& sun = world.environment.shadow;
    bool const full = !reuseShadows || shadowLight_.daylight != sun.daylight ||
                      shadowLight_.shadowStrength != waterShadowStrength_ ||
                      shadowLight_.shadowDirection != sun.direction;
    if (shadowReady_ && full)
        damage.add(viewport_);
    else if (shadowReady_)
        damage.expose(cache.shift, viewport_);

    if (shadowReady_ && !full && sun.daylight > 0) {
        damage.sunOffset = -sun.direction * (4.0f * worldScale_);
        damage.sunSpan = 1.4f * worldScale_;
    }

    auto footprint = [&](SurfaceLightEmitter const& light, float radius) {
        auto center = camera_.world_to_screen(light.position);
        auto area = RectF::with_center(center, Vec2F::filled(2 * radius * worldScale_));
        // In a narrow world more than one copy can illuminate the view.
        // Include the padded terrain snapshot when testing bounce dependencies.
        if (frame.geometry.width() * worldScale_ <=
            viewport_.size().x() +
                (2 * radius + 2 * TilePainter::BORDER_TILE_SIZE + 4) * worldScale_) {
            area.min()[0] = std::numeric_limits<float>::lowest();
            area.max()[0] = std::numeric_limits<float>::max();
        }
        return area;
    };
    auto sameLight = [](SurfaceLightEmitter const& a, SurfaceLightEmitter const& b) {
        return a.position == b.position && a.color == b.color && a.range == b.range &&
               a.radius == b.radius && a.beamDirection == b.beamDirection &&
               a.pointBeam == b.pointBeam && a.beamAmbience == b.beamAmbience;
    };

    auto count = frame.surfaceLightEmitterCount;
    for (std::size_t i = 0; i < std::max(count, cache.lightCount); ++i) {
        auto& previous = cache.lights[i];
        auto const& light = frame.surfaceLightEmitters[i];
        bool const moved = i >= count || i >= cache.lightCount || !sameLight(previous, light);
        if (shadowReady_ && !full && moved && i < cache.lightCount)
            damage.add_light(footprint(previous, previous.range));
        if (i >= count)
            continue;
        if (bounceReady_ && (!reuseBounce || moved ||
                             (!terrain.is_null() && footprint(light, 17).intersects(terrain))))
            damage.bounceMask |= 1u << i;
        if (shadowReady_ && !full) {
            auto const area = footprint(light, light.range);
            if (moved) {
                damage.add_light(area);
            } else {
                damage.add(lightChanges.limited(area));
                float const span = std::min(2.0f, light.radius) * worldScale_ + 1;
                damage.projections[damage.projectionCount++] = {area, span};
            }
        }
        previous = light;
    }
    cache.lightCount = count;
    if (!terrain.is_null())
        damage.add_blocker(terrain);
    return damage;
}

std::expected<void, StarException>
WorldPainter::update_casters_(WorldRenderData const& frame, TerrainDamage& damage, bool localOnly) {
    // Local rays stay within the union of the receiver discs and light
    // penumbrae. Allow mask rasterization and nearest-sampling slack. A
    // wrapped source can have multiple visible copies; keep all X in that case.
    std::array<RectF, 4> regions;
    std::size_t regionCount = 0;
    if (localOnly) {
        for (auto const& light :
             std::span(frame.surfaceLightEmitters).first(frame.surfaceLightEmitterCount)) {
            float const radius = (light.range + std::min(2.0f, light.radius)) * worldScale_ + 2;
            auto area = RectF::with_center(camera_.world_to_screen(light.position),
                                           Vec2F::filled(2 * radius));
            if (frame.geometry.width() * worldScale_ <= viewport_.width() + 2 * radius) {
                area.min()[0] = viewport_.x_min();
                area.max()[0] = viewport_.x_max();
            }
            if (area.intersects(viewport_))
                regions[regionCount++] = area;
        }
    }
    auto& previous = terrainCache_.casters;
    auto& previousBounds = terrainCache_.casterBounds;
    auto const shift = terrainCache_.shift;
    std::size_t count = 0;
    for (auto const& entity : frame.entityDrawables) {
        if (!entity.castsWaterSpriteShadow)
            continue;
        for (auto const& [layer, drawables] : entity.layers) {
            if (layer >= RENDER_LAYER_OVERLAY)
                break;
            for (auto const& drawable : drawables) {
                if (!drawable.is_image() || drawable.color.alpha_f() == 0.0f)
                    continue;
                auto const position = camera_.world_to_screen(drawable.position);
                auto bounds = entity_bounds_(drawable, position);
                if (!bounds)
                    return std::unexpected(std::move(bounds.error()));
                if (!viewport_.intersects(*bounds, false))
                    continue;
                if (localOnly && std::ranges::none_of(std::span(regions).first(regionCount),
                                                      [&](auto const& area) {
                                                          return area.intersects(*bounds);
                                                      }))
                    continue;
                if (count == previous.size()) {
                    previous.push_back({drawable, position});
                    previousBounds.push_back(*bounds);
                    damage.add_blocker(*bounds);
                } else {
                    auto& old = previous[count];
                    // Include both ends of a move. Frame/directive changes can
                    // change coverage without moving the bounding box at all.
                    auto& oldBounds = previousBounds[count];
                    // Clipping is part of the mask: exposing more of an actor
                    // can change shadows well inside the retained overlap.
                    auto const prior = oldBounds.limited(viewport_).translated(shift);
                    if (old.position + shift != position || prior != bounds->limited(viewport_) ||
                        old.drawable != drawable) {
                        damage.add_blocker(prior);
                        if (prior != *bounds)
                            damage.add_blocker(*bounds);
                        old.drawable = drawable;
                    }
                    oldBounds = *bounds;
                    old.position = position;
                }
                ++count;
            }
        }
    }
    for (auto const& removed : std::span(previousBounds).subspan(count))
        damage.add_blocker(removed.translated(shift));
    previous.resize(count);
    previousBounds.resize(count);
    return {};
}

std::expected<void, StarException> WorldPainter::render_surface_sprite_mask_() {
    if (auto result = select_effect_("waterSpriteMask"); !result)
        return result;
    for (auto const& caster : terrainCache_.casters)
        if (auto result =
                drawablePainter_->draw_drawable_projected(caster.drawable, caster.position,
                                                          worldScale_, camera_.pixel_ratio());
            !result)
            return result;
    return {};
}

std::expected<void, StarException>
WorldPainter::render_liquid_surface_(LightingPass const& reflection, LightingPass const& water,
                                     Mat3F const& transformation, bool spriteMask) {
    // Capture only world layers. The reflection also sees foreground terrain,
    // but those tiles are still drawn over the final water in their original order.
    auto const& schedule = water_schedule(reflection.active);
    if (!schedule)
        return std::unexpected(RendererException::format("Water graph: {}", schedule.error()));
    for (auto pass : schedule->order()) {
        if (pass == WorldPass::Reflection) {
            if (auto result = select_effect_("waterReflectionCopy"); !result)
                return result;
            if (auto result = select_effect_("worldReflection"); !result)
                return result;
            if (auto result = setup_world_surface_(reflection, spriteMask); !result)
                return result;
            if (auto result = tilePainter_->render_foreground(transformation); !result)
                return result;
        } else if (pass == WorldPass::Scene) {
            if (auto result = select_effect_("waterSceneCopy"); !result)
                return result;
        } else if (pass == WorldPass::Liquid) {
            if (auto result = select_effect_("world"); !result)
                return result;
            if (auto result = tilePainter_->render_liquid(transformation); !result)
                return result;
        } else {
            if (auto result = select_effect_("waterSurfaceCopy"); !result)
                return result;
            if (auto result = select_effect_("water"); !result)
                return result;
            if (auto result = setup_receiver_visibility_(water, spriteMask); !result)
                return result;
            if (auto result = set_parameter_("terrainReceiversEnabled", shadowReady_,
                                             waterParameters_.terrainReceiversEnabled);
                !result)
                return result;
            if (auto result = tilePainter_->bind_water_maps(); !result)
                return result;
            if (auto result = setup_lighting_(water); !result)
                return result;
            if (auto result = tilePainter_->bind_surface_lights(); !result)
                return result;
            if (auto result =
                    set_parameter_("waterTime", water.environment.time, waterParameters_.time);
                !result)
                return result;
            if (auto result = set_parameter_("waterReflectionStrength", waterReflectionStrength_,
                                             waterParameters_.reflectionStrength);
                !result)
                return result;
            if (auto result = set_parameter_("waterRefractionStrength", waterRefractionStrength_,
                                             waterParameters_.refractionStrength);
                !result)
                return result;
            if (auto result =
                    set_parameter_("waterSpecularStrength",
                                   waterSpecularStrength_ * water.environment.sun.daylight,
                                   waterParameters_.specularStrength);
                !result)
                return result;
            renderer_->render(render_flat_rect(viewport_, Vec4B::filled(255)));
            if (auto result = renderer_->flush(); !result)
                return result;
        }
    }
    return select_effect_("world");
}

std::expected<void, StarException>
WorldPainter::render_particles_(std::span<ParticleSample const> particles, Particle::Layer layer) {
    unsigned textSize = 0;
    Vec4B textColor;
    auto const pixelRatio = camera_.pixel_ratio();
    auto items = std::span(particleLayers_[static_cast<std::size_t>(layer)]);
    while (!items.empty()) {
        auto const& [index, projected, fontSize] = items.front();
        items = items.subspan(1);
        auto const& particle = particles[index];
        Vec2F position = projected;
        if (particle.type == Particle::Type::Ember) {
            emberPoses_.clear();
            auto append = [&](ParticleSample const& p, Vec2F offset) {
                emberPoses_.push_back({offset, p.size, p.color.to_rgba(), p.fullbright ? 0u : 1u});
            };
            append(particle, position);
            while (!items.empty() && particles[items.front().index].type == Particle::Type::Ember) {
                append(particles[items.front().index], items.front().position);
                items = items.subspan(1);
            }
            if (auto result = renderer_->render_embers(emberPoses_, viewport_.center(), worldScale_,
                                                       pixelRatio);
                !result)
                return result;
        } else if (particle.type == Particle::Type::Streak) {
            // Project only the head: wrapping the tail independently can reverse a streak.
            auto direction = particle.velocity.normalized();
            auto side = direction.rot90() * pixelRatio * particle.size * 0.5f;
            auto tail = position - direction * (particle.length * pixelRatio);
            auto a = position - side;
            auto b = position + side;
            auto c = tail + side;
            auto d = tail - side;
            if (viewport_.intersects(RectF::bound_box_of(a, b, c, d), false))
                renderer_->immediate_primitives().emplace_back(std::in_place_type<RenderQuad>, a, b,
                                                               c, d, particle.color.to_rgba(),
                                                               particle.fullbright ? 0.0f : 1.0f);
        } else if (particle.type == Particle::Type::Textured ||
                   particle.type == Particle::Type::Animated) {
            bool const animated = particle.type == Particle::Type::Animated;
            // Animated particles resolve a new frame path, not particle.image.
            AssetRenderScope rendering(particle.image.render);
            ImageScriptScope script(particle.image.script);
            auto drawable =
                animated ? particle.animation->drawable(1.0f / TILE_PIXELS)
                         : Drawable::make_animation_image(*imageMetadata_, particle.image,
                                                          1.0f / TILE_PIXELS, true, {},
                                                          particle.directives, particle.color);
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            if (animated) {
                if (!drawable->is_image())
                    continue;
                drawable->color = particle.color;
            }
            drawable->fullbright = particle.fullbright;
            bool const flip = particle.flip && particle.flippable;
            if (particle.rotation != 0) {
                if (flip)
                    drawable->scale(Vec2F(-1, 1));
                drawable->rotate(particle.rotation);
                if (particle.size != 1)
                    drawable->scale(particle.size);
            } else if (flip || particle.size != 1) {
                drawable->scale(Vec2F(flip ? -particle.size : particle.size, particle.size));
            }
            if (drawable->position != Vec2F())
                position = camera_.world_to_screen(particle.position + drawable->position);
            if (auto result = draw_projected_drawable_(*drawable, position); !result)
                return result;
        } else if (particle.type == Particle::Type::Text) {
            // This painter is private to particles; render_text restores inline styles.
            auto color = particle.color.to_rgba();
            if (textSize == 0 || textColor != color) {
                textPainter_->set_font_color(color);
                textColor = color;
            }
            if (textSize != fontSize) {
                textPainter_->set_font_size(fontSize);
                textSize = fontSize;
            }
            if (auto result = textPainter_->render_text(particle.string,
                                                        {position, HorizontalAnchor::HMidAnchor,
                                                         VerticalAnchor::VMidAnchor});
                !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return flush_pending_();
}

std::expected<void, StarException> WorldPainter::render_bars_(std::span<OverheadBar const> bars) {
    if (bars.empty())
        return {};
    auto drawSegment = [this](Vec2F low, Vec2F high, Color const& color) {
        // Preserve the rectangle polygon's winding even for an out-of-range percentage.
        if (!viewport_.intersects(RectF(low.piecewise_min(high), low.piecewise_max(high))))
            return;
        renderer_->immediate_primitives().emplace_back(std::in_place_type<RenderQuad>, low,
                                                       Vec2F(high.x(), low.y()), high,
                                                       Vec2F(low.x(), high.y()), color.to_rgba(),
                                                       0.0f);
    };
    auto const barSize = entityBarSize_ * worldScale_;
    auto offset = entityBarOffset_;
    for (auto const& bar : bars) {
        auto position = bar.entityPosition + offset;
        offset += entityBarSpacing_;
        if (bar.icon) {
            auto iconDrawPosition = position - (entityBarSize_ / 2).round() + entityBarIconOffset_;
            auto drawable = Drawable::make_image(*imageMetadata_, *bar.icon, 1.0f / TILE_PIXELS,
                                                 true, iconDrawPosition);
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            if (auto result = draw_drawable_(*drawable); !result)
                return std::unexpected(std::move(result.error()));
        }

        if (!bar.detailOnly) {
            auto low = camera_.world_to_screen(position);
            auto high = low + barSize;
            float split = low.x() + entityBarSize_.x() * bar.percentage * worldScale_;
            drawSegment({split, low.y()}, high, Color::PALETTE_BLACK);
            drawSegment(low, {split, high.y()}, bar.color);
        }
    }

    return flush_pending_();
}

std::expected<void, StarException>
WorldPainter::draw_entity_layer_(List<Drawable> const& drawables,
                                 EntityHighlightEffect highlightEffect) {
    if (!maxHighlightLevel_) {
        auto level = highlightConfig_.get<float>("maxHighlightLevel", 1.0);
        if (!level)
            return std::unexpected(std::move(level.error()));
        maxHighlightLevel_ = *level;
    }
    highlightEffect.level *= *maxHighlightLevel_;
    auto directives = highlightEffect.level > 0
                          ? highlightDirectives_.find_ref(highlightEffect.type)
                          : std::nullopt;
    if (directives) {
        auto const& underlayDirectives = directives->get().first;
        auto const& overlayDirectives = directives->get().second;
        auto drawHighlight =
            [&](Drawable const& drawable, Vec2F position,
                Directives const& highlightDirectives) -> std::expected<void, StarException> {
            auto highlighted = drawable.with_directives(*imageMetadata_, highlightDirectives);
            if (!highlighted)
                return std::unexpected(std::move(highlighted.error()));
            highlighted->fullbright = true;
            highlighted->spriteEmission = Drawable::SpriteEmission::IgnoreFullbright;
            highlighted->color =
                Color::rgba_f(1, 1, 1, highlightEffect.level * drawable.color.alpha_f());
            return draw_projected_drawable_(*highlighted, position);
        };

        // first pass, draw underlay
        if (!underlayDirectives.empty()) {
            for (auto const& d : drawables) {
                if (d.is_image()) {
                    if (auto result = drawHighlight(d, camera_.world_to_screen(d.position),
                                                    underlayDirectives);
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
            }
        }

        // Directives may change bounds but preserve the world anchor.
        for (auto const& d : drawables) {
            auto position = camera_.world_to_screen(d.position);
            if (auto result = draw_projected_drawable_(d, position); !result)
                return std::unexpected(std::move(result.error()));
            if (!overlayDirectives.empty() && d.is_image()) {
                if (auto result = drawHighlight(d, position, overlayDirectives); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    } else {
        for (auto const& d : drawables) {
            auto const position = camera_.world_to_screen(d.position);
            if (!d.is_image()) {
                if (auto result = draw_projected_drawable_(d, position); !result)
                    return result;
                continue;
            }
            // Filter ordinary sprites before texture lookup. Highlights above
            // must test their own expanded bounds, not the base sprite's.
            auto bounds = entity_bounds_(d, position);
            if (!bounds)
                return std::unexpected(std::move(bounds.error()));
            if (!viewport_.intersects(*bounds)) {
                if (auto result = preload_(d); !result)
                    return result;
                continue;
            }
            if (auto result = drawablePainter_->draw_drawable_projected(d, position, worldScale_,
                                                                        camera_.pixel_ratio());
                !result)
                return result;
        }
    }
    return {};
}

std::expected<RectF, StarException> WorldPainter::entity_bounds_(Drawable const& drawable,
                                                                 Vec2F position) {
    auto const& part = drawable.image_part();
    auto& slot = entityShapes_[hash_of(part.image) % entityShapes_.size()];
    // Different poses of the same sprite share dimensions, not projected bounds.
    Vec2F size;
    if (slot && slot->part.get().image == part.image) {
        if (slot->part.get().transformation == part.transformation)
            return slot->offsets.translated(position);
        size = slot->size;
    } else {
        auto dimensions = imageMetadata_->image_size(part.image);
        if (!dimensions)
            return std::unexpected(std::move(dimensions.error()));
        size = Vec2F(*dimensions);
    }
    auto local = part.transformed_bounds(RectF({}, size));
    slot.emplace(std::cref(part), size,
                 RectF(local.min() * worldScale_, local.max() * worldScale_));
    return slot->offsets.translated(position);
}

std::expected<void, StarException> WorldPainter::draw_drawable_(Drawable const& drawable) {
    return draw_projected_drawable_(drawable, camera_.world_to_screen(drawable.position));
}

std::expected<RectF, StarException> WorldPainter::projected_bounds_(Drawable const& drawable,
                                                                    Vec2F position) const {
    // Adding a large world anchor and subtracting it again can erase a visible edge.
    auto bounds = drawable.local_bound_box(*imageMetadata_, false);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    return RectF(bounds->min() * worldScale_ + position, bounds->max() * worldScale_ + position);
}

std::expected<void, StarException> WorldPainter::draw_projected_drawable_(Drawable const& drawable,
                                                                          Vec2F position) {
    if (drawable.is_line()) {
        drawablePainter_->draw_projected_line(drawable.line_part(), drawable.color,
                                              drawable.fullbright, position, worldScale_,
                                              camera_.pixel_ratio(), std::cref(viewport_));
        return {};
    }

    auto bounds = projected_bounds_(drawable, position);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    if (viewport_.intersects(*bounds))
        return drawablePainter_->draw_drawable_projected(drawable, position, worldScale_,
                                                         camera_.pixel_ratio());
    return drawable.is_image() ? preload_(drawable) : std::expected<void, StarException>{};
}

std::expected<void, StarException> WorldPainter::preload_(Drawable const& drawable) {
    if (preloadTextureChance_ > 0 && preloadRandom_.uniform_float() < preloadTextureChance_) {
        auto image = assets_->try_image(drawable.image_part().image);
        if (!image)
            return std::unexpected(std::move(image.error()));
    }
    return {};
}

std::expected<void, StarException>
WorldPainter::draw_drawable_set_(List<Drawable> const& drawables) {
    for (Drawable const& drawable : drawables) {
        if (auto result = draw_drawable_(drawable); !result)
            return std::unexpected(std::move(result.error()));
    }
    return flush_pending_();
}

}  // namespace Star
