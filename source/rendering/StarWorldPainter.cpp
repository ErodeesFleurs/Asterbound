import std;
import star.image_metadata_database;
import star.algorithm;
import star.format;
import star.json;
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

WorldPainter::WorldPainter(ConstructionKey, Root& root) : root_(root) {
    camera_.set_screen_size({800, 600});
    camera_.set_center_world_position(Vec2F());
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
        auto underlay = p.second.get_string("underlay", "");
        if (!underlay)
            return std::unexpected(std::move(underlay.error()));
        auto overlay = p.second.get_string("overlay", "");
        if (!overlay)
            return std::unexpected(std::move(overlay.error()));
        highlights.set(*type, {Directives(std::move(*underlay)), Directives(std::move(*overlay))});
    }
    auto loadVector = [&assets](String const& path) -> std::expected<Vec2F, StarException> {
        auto json = assets.json(path);
        if (!json)
            return std::unexpected(std::move(json.error()));
        return json_to_vec2f(*json);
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
    auto preload = preloadJson->to_float();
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

void WorldPainter::set_camera_position(WorldGeometry const& geometry, Vec2F const& position) {
    camera_.set_world_geometry(geometry);
    camera_.set_center_world_position(position);
}

WorldCamera& WorldPainter::camera() {
    return camera_;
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
    TilePainter::LightmapUploads& uploads;
    LightTextureState& state;
    Vec2F offset;
    bool active;
    bool enabled;
    bool previewsChanged;
    bool upload;
};

std::expected<void, StarException>
WorldPainter::render(WorldRenderData const& renderData,
                     std::function<std::expected<bool, StarException>()> lightWaiter) {
    auto binding = root_.content().pin();
    camera_.set_screen_size(renderer_->screen_size());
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
    if (auto result = update_surface_settings_(); !result)
        return result;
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
    bool const shadowSource = !cullPasses || renderData.skyRenderData.dayLevel > 0.0f ||
                              (lightingEnabled && renderData.surfaceLightEmitterCount != 0);
    shadowReady_ = terrainReceives && terrainShadows_ && waterShadowStrength_ > 0.0f &&
                   (renderData.skyRenderData.dayLevel > 0.0f || renderData.surfaceLightEmitterCount);
    bounceReady_ = terrainReceives && terrainBounce_ && renderData.surfaceLightEmitterCount != 0;
    if (shadowReady_ || (surfaceWater && waterShadowStrength_ > 0.0f && shadowSource)) {
        auto captured = render_surface_sprite_mask_(renderData.entityDrawables);
        if (!captured)
            return std::unexpected(std::move(captured.error()));
        spriteMask = *captured;
        if (spriteMask) {
            if (auto result = select_effect_("world"); !result)
                return result;
        }
    }
    // Each effect owns its binding. Plan all active uploads against the same publication,
    // but only commit a binding's revision after its own texture upload succeeds.
    auto prepared = tilePainter_->prepare_lighting(renderData, lightingEnabled);
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    auto& uploads = *prepared;
    Vec2F lightOffset{};
    if (lightingEnabled) {
        // Wrap the published window as a unit, not its left edge. The asynchronous
        // lightmap can still be centered on the other side of the camera seam.
        auto const halfSize = Vec2F(renderData.lightMap.size()) * 0.5f;
        auto const center = camera_.world_to_screen(Vec2F(renderData.lightMinPosition) + halfSize);
        lightOffset = center - halfSize * worldScale_;
    }
    auto plan = [&](LightTextureState& state, bool active) {
        bool const enabled = active && lightingEnabled;
        bool const previewsChanged =
            enabled && !std::ranges::equal(state.previews, renderData.lightPreviews);
        bool const upload =
            enabled && (state.revision != renderData.lightMapRevision ||
                        state.liquidRevision != uploads.liquidRevision || previewsChanged);
        uploads.count += upload;
        return LightingPass{uploads, state, lightOffset, active, enabled, previewsChanged, upload};
    };
    auto const world = plan(worldLight_, true);
    auto const reflection = plan(reflectionLight_, reflectWater);
    auto const water = plan(waterLight_, surfaceWater);
    auto const shadow = plan(shadowLight_, shadowReady_);
    if (bounceReady_) {
        if (auto result = select_effect_("terrainBounce"); !result)
            return result;
        if (auto result = tilePainter_->bind_terrain_pass(true); !result)
            return result;
        // Only draw the active patches of the fixed four-emitter atlas.
        auto height = 56.0f * static_cast<float>(renderData.surfaceLightEmitterCount);
        renderer_->render(render_flat_rect(RectF(0, 0, 56, height), Vec4B::filled(255)));
    }
    if (shadowReady_) {
        if (auto result = select_effect_("terrainShadow"); !result)
            return result;
        if (auto result = setup_lighting_(shadow); !result)
            return result;
        if (auto result = setup_receiver_visibility_(shadow, spriteMask); !result)
            return result;
        if (auto result = tilePainter_->bind_terrain_pass(false); !result)
            return result;
        if (auto result = set_parameter_("surfaceScreenSize", Vec2F(camera_.screen_size()),
                                         shadowLight_.screenSize);
            !result)
            return result;
        auto const size = camera_.screen_size();
        renderer_->render(render_flat_rect(RectF(0, 0, std::max(1u, size.x() / 2),
                                                   std::max(1u, size.y() / 2)),
                                           Vec4B::filled(255)));
    }
    if (bounceReady_ || shadowReady_)
        if (auto result = select_effect_("world"); !result)
            return result;
    if (auto result = setup_world_surface_(world, spriteMask); !result)
        return result;
    if (shadowReady_) {
        if (auto result = tilePainter_->bind_submerged_receiver_maps(); !result)
            return result;
    }

    return render_layers_(renderData, reflection, water, spriteMask, surfaceWater);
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
        auto asInt = [](Json const& value) { return value.to_int(); };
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
    ParticleDrawState const particleDraw{viewport_.padded(particleSettings_->padding), pixelRatio,
                                         particleSettings_->fontSize * pixelRatio};

    if (auto r = render_particles_(renderData.particles, Particle::Layer::Back, particleDraw); !r)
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
    if (auto r = render_particles_(renderData.particles, Particle::Layer::Middle, particleDraw); !r)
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
    if (auto r = render_particles_(renderData.particles, Particle::Layer::Front, particleDraw); !r)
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
    worldLight_ = {};
    reflectionLight_ = {};
    waterLight_ = {};
    shadowLight_ = {};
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
    if (!pass.enabled) {
        if (!state.neutralBound) {
            static Image const neutral =
                Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);
            if (auto result = renderer_->set_effect_texture("lightMap", neutral); !result)
                return result;
            state.neutralBound = true;
            state.revision.reset();
        }
        return set_parameter_("lightMapMultiplier", 1.0f, state.multiplier);
    }

    auto const& renderData = pass.uploads.renderData;
    if (pass.upload) {
        if (auto result = tilePainter_->upload_lighting(pass.uploads); !result)
            return result;
        state.revision = renderData.lightMapRevision;
        state.liquidRevision = pass.uploads.liquidRevision;
        if (pass.previewsChanged)
            state.previews = renderData.lightPreviews;
        state.neutralBound = false;
    }
    if (!lightMapMultiplier_) {
        auto multiplier =
            assets_->json("/rendering.config:lightMapMultiplier").and_then([](Json const& value) {
                return value.to_float();
            });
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

std::expected<void, StarException> WorldPainter::update_surface_settings_() {
    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto snapshot = (*configuration)->snapshot();
    if (surfaceConfigRevision_ == snapshot.revision)
        return {};
    auto const& settings = snapshot.value;
    auto enhanced = settings.get_bool("enhancedLighting", false);
    if (!enhanced)
        return std::unexpected(std::move(enhanced.error()));
    auto water = settings.get_bool("waterEffects", false);
    if (!water)
        return std::unexpected(std::move(water.error()));
    auto strength = [&](String const& key, double fallback,
                        double maximum) -> std::expected<float, StarException> {
        auto value = settings.get_double(key, fallback);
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
    auto direction =
        settings.get("waterShadowDirection", JsonArray{-0.6, 0.8}).and_then(json_to_vec2f);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    if (!is_finite(direction->x()) || !is_finite(direction->y()) ||
        std::max(std::abs(direction->x()), std::abs(direction->y())) < 0.0001f ||
        std::max(std::abs(direction->x()), std::abs(direction->y())) > 1.0f)
        return std::unexpected(RendererException(
            "waterShadowDirection must be a nonzero finite vector with components in [-1,1]"));
    auto terrainShadows = settings.get_bool("terrainShadows", true);
    if (!terrainShadows)
        return std::unexpected(std::move(terrainShadows.error()));
    auto terrainBounce = settings.get_bool("terrainBounce", true);
    if (!terrainBounce)
        return std::unexpected(std::move(terrainBounce.error()));
    auto materialReflection = settings.get_bool("materialReflection", true);
    if (!materialReflection)
        return std::unexpected(std::move(materialReflection.error()));
    terrainShadows_ = *terrainShadows;
    terrainBounce_ = *terrainBounce;
    materialReflection_ = *materialReflection;
    enhancedLighting_ = *enhanced && (terrainShadows_ || terrainBounce_ || materialReflection_);
    waterEffects_ = *water;
    waterReflectionStrength_ = *reflection;
    waterRefractionStrength_ = *refraction;
    waterShadowStrength_ = *shadow;
    waterSpecularStrength_ = *specular;
    waterShadowDirection_ = *direction;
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
        if (auto result = set_parameter_("materialReflectionEnabled", materialReflection_,
                                         pass.state.materialReflection);
            !result)
            return result;
        if (auto result = tilePainter_->bind_material_maps(); !result)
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
    if (auto result = set_parameter_("spriteOcclusionEnabled", spriteMask, state.spriteOcclusion);
        !result)
        return result;
    auto const daylight = std::clamp(pass.uploads.renderData.skyRenderData.dayLevel, 0.0f, 1.0f);
    if (auto result = set_parameter_("waterDaylight", daylight, state.daylight); !result)
        return result;
    if (auto result =
            set_parameter_("waterShadowStrength", waterShadowStrength_, state.shadowStrength);
        !result)
        return result;
    return set_parameter_("waterShadowDirection", waterShadowDirection_, state.shadowDirection);
}

std::expected<bool, StarException>
WorldPainter::render_surface_sprite_mask_(List<EntityDrawables> const& entities) {
    bool selected = false;
    for (auto const& entity : entities) {
        if (!entity.castsWaterSpriteShadow)
            continue;
        for (auto const& [layer, drawables] : entity.layers) {
            if (layer >= RENDER_LAYER_OVERLAY)
                break;
            for (auto const& drawable : drawables) {
                if (!drawable.is_image() || drawable.color.alpha_f() == 0.0f)
                    continue;
                auto const position = camera_.world_to_screen(drawable.position);
                auto bounds = projected_bounds_(drawable, position);
                if (!bounds)
                    return std::unexpected(std::move(bounds.error()));
                if (!viewport_.intersects(*bounds, false))
                    continue;
                if (!selected) {
                    if (auto result = select_effect_("waterSpriteMask"); !result)
                        return std::unexpected(std::move(result.error()));
                    selected = true;
                }
                if (auto result =
                        drawablePainter_->draw_drawable_projected(drawable, position, worldScale_,
                                                                  camera_.pixel_ratio());
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    return selected;
}

std::expected<void, StarException>
WorldPainter::render_liquid_surface_(LightingPass const& reflection, LightingPass const& water,
                                     Mat3F const& transformation, bool spriteMask) {
    auto const& renderData = water.uploads.renderData;

    // Capture only world layers. The reflection also sees foreground terrain,
    // but those tiles are still drawn over the final water in their original order.
    if (reflection.active) {
        if (auto result = select_effect_("waterReflectionCopy"); !result)
            return result;
        if (auto result = select_effect_("worldReflection"); !result)
            return result;
        if (auto result = setup_world_surface_(reflection, spriteMask); !result)
            return result;
        if (auto result = tilePainter_->render_foreground(transformation); !result)
            return result;
    }
    if (auto result = select_effect_("waterSceneCopy"); !result)
        return result;
    if (auto result = select_effect_("world"); !result)
        return result;
    if (auto result = tilePainter_->render_liquid(transformation); !result)
        return result;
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
    // Integer harmonics in the water shader share this period. Sky presentation
    // time freezes with pause and does not advance simulation during rendering.
    auto const time = static_cast<float>(std::fmod(renderData.skyRenderData.epochTime, 64.0));
    if (auto result = set_parameter_("waterTime", time, waterParameters_.time); !result)
        return result;
    if (auto result = set_parameter_("waterReflectionStrength", waterReflectionStrength_,
                                     waterParameters_.reflectionStrength);
        !result)
        return result;
    if (auto result = set_parameter_("waterRefractionStrength", waterRefractionStrength_,
                                     waterParameters_.refractionStrength);
        !result)
        return result;
    if (auto result = set_parameter_("waterSpecularStrength", waterSpecularStrength_,
                                     waterParameters_.specularStrength);
        !result)
        return result;
    renderer_->render(render_flat_rect(viewport_, Vec4B::filled(255)));
    if (auto result = renderer_->flush(); !result)
        return result;
    return select_effect_("world");
}

std::expected<void, StarException>
WorldPainter::render_particles_(std::span<ParticleSample const> particles, Particle::Layer layer,
                                 ParticleDrawState const& state) {
    unsigned textSize = 0;
    Vec4B textColor;
    // Scan in submission order without moving samples or rebuilding a per-layer index.
    for (ParticleSample const& particle : particles) {
        if (layer != particle.layer)
            continue;

        Vec2F position = camera_.world_to_screen(particle.position);
        if (particle.type == Particle::Type::Ember) {
            auto radius = Vec2F::filled(std::abs(particle.size) * state.pixelRatio * 0.5f);
            RectF bounds(position - radius, position + radius);
            if (viewport_.intersects(bounds, false))
                renderer_->immediate_primitives().emplace_back(std::in_place_type<RenderQuad>,
                                                               bounds, particle.color.to_rgba(),
                                                               particle.fullbright ? 0.0f : 1.0f);
        } else if (particle.type == Particle::Type::Streak) {
            // Project only the head: wrapping the tail independently can reverse a streak.
            auto direction = particle.velocity.normalized();
            auto side = direction.rot90() * state.pixelRatio * particle.size * 0.5f;
            auto tail = position - direction * (particle.length * state.pixelRatio);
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
            if (animated && !particle.animation)
                continue;
            // Image dimensions require asset access. Grow the configured margin for magnification
            // and the full reach of a rotated animation offset before requesting any metadata.
            if (!state.renderWindow.contains(position)) {
                float scale = std::abs(particle.size);
                float padding = viewport_.x_min() - state.renderWindow.x_min();
                float reach = padding * std::max(1.0f, scale * state.pixelRatio);
                if (animated)
                    reach += particle.animation->offset_radius() * scale * worldScale_;
                if (!viewport_.padded(reach).contains(position))
                    continue;
            }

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
            auto size = std::round(state.textPixelSize * particle.size);
            if (size <= 0 || particle.string.empty())
                continue;
            size = std::min(128.0f, size);
            if (!state.renderWindow.contains(position) &&
                !viewport_.padded(size * particle.string.utf8().size()).contains(position))
                continue;
            auto fontSize = static_cast<unsigned>(size);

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
        auto level = highlightConfig_.get_float("maxHighlightLevel", 1.0);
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
            if (auto result = draw_drawable_(d); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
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
    // Only occasionally pay for preloading a potentially long, off-screen asset path.
    if (drawable.is_image() && preloadRandom_.uniform_float() < preloadTextureChance_) {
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
