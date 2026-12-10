import std;
import star.format;
import star.xx_hash;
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
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.ordered_map;
import star.lru_cache;
import star.time;
import star.ttl_cache;
import star.listener;
import star.bi_map;
import star.perlin;
import star.poly;
import star.random_point;
import star.font;
import star.string;
import star.text;
import star.color;
import star.asset_path;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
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

WorldPainter::WorldPainter(Root& root) : root_(root) {}

std::expected<std::shared_ptr<WorldPainter>, StarException> WorldPainter::create(Root& root) {
    auto painter = std::shared_ptr<WorldPainter>(new WorldPainter(root));
    auto initialized = painter->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return painter;
}

std::expected<void, StarException> WorldPainter::initialize_() {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    assets_ = *assets;
    camera_.set_screen_size({800, 600});
    camera_.set_center_world_position(Vec2F());

    auto highlightConfig = assets_->json("/highlights.config");
    if (!highlightConfig)
        return std::unexpected(std::move(highlightConfig.error()));
    highlightConfig_ = std::move(*highlightConfig);
    auto directives = highlightConfig_.get("highlightDirectives");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    auto entries = directives->iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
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
        highlightDirectives_.set(*type, {Directives(*underlay), Directives(*overlay)});
    }
    auto loadVector = [this](String const& path) -> std::expected<Vec2F, StarException> {
        auto json = assets_->json(path);
        if (!json)
            return std::unexpected(std::move(json.error()));
        return json_to_vec2f(*json);
    };
    auto offset = loadVector("/rendering.config:entityBarOffset");
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    entityBarOffset_ = *offset;
    auto spacing = loadVector("/rendering.config:entityBarSpacing");
    if (!spacing)
        return std::unexpected(std::move(spacing.error()));
    entityBarSpacing_ = *spacing;
    auto size = loadVector("/rendering.config:entityBarSize");
    if (!size)
        return std::unexpected(std::move(size.error()));
    entityBarSize_ = *size;
    auto iconOffset = loadVector("/rendering.config:entityBarIconOffset");
    if (!iconOffset)
        return std::unexpected(std::move(iconOffset.error()));
    entityBarIconOffset_ = *iconOffset;
    auto preloadJson = assets_->json("/rendering.config:preloadTextureChance");
    if (!preloadJson)
        return std::unexpected(std::move(preloadJson.error()));
    auto preload = preloadJson->to_float();
    if (!preload)
        return std::unexpected(std::move(preload.error()));
    preloadTextureChance_ = *preload;
    return {};
}

std::expected<void, StarException> WorldPainter::render_init(std::shared_ptr<Renderer> renderer) {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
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
                                                                              *textureGroup));
    assets_ = std::move(*assets);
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

std::expected<void, StarException>
WorldPainter::render(WorldRenderData& renderData,
                     std::function<std::expected<bool, StarException>()> lightWaiter) {
    camera_.set_screen_size(renderer_->screen_size());
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    assets_ = *assets;
    auto imageMetadata = root_.image_metadata_database();
    if (!imageMetadata)
        return std::unexpected(std::move(imageMetadata.error()));
    imageMetadata_ = *imageMetadata;
    if (auto result = tilePainter_->setup(camera_, renderData); !result)
        return std::unexpected(std::move(result.error()));

    // Stars, Debris Fields, Sky, and Orbiters

    // Use a fixed pixel ratio for certain things.
    float pixelRatioBasis = camera_.screen_size()[1] / 1080.0f;
    float starAndDebrisRatio = lerp(0.0625f, pixelRatioBasis * 2.0f, camera_.pixel_ratio());
    float orbiterAndPlanetRatio = lerp(0.125f, pixelRatioBasis * 3.0f, camera_.pixel_ratio());

    if (auto result =
            environmentPainter_->render_stars(starAndDebrisRatio, Vec2F(camera_.screen_size()),
                                              renderData.skyRenderData);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = environmentPainter_->render_debris_fields(starAndDebrisRatio,
                                                                Vec2F(camera_.screen_size()),
                                                                renderData.skyRenderData);
        !result)
        return std::unexpected(std::move(result.error()));
    if (renderData.skyRenderData.type != SkyType::Atmosphereless) {
        if (auto result = environmentPainter_->render_back_orbiters(orbiterAndPlanetRatio,
                                                                    Vec2F(camera_.screen_size()),
                                                                    renderData.skyRenderData);
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = environmentPainter_->render_planet_horizon(orbiterAndPlanetRatio,
                                                                 Vec2F(camera_.screen_size()),
                                                                 renderData.skyRenderData);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            environmentPainter_->render_sky(Vec2F(camera_.screen_size()), renderData.skyRenderData);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = environmentPainter_->render_front_orbiters(orbiterAndPlanetRatio,
                                                                 Vec2F(camera_.screen_size()),
                                                                 renderData.skyRenderData);
        !result)
        return std::unexpected(std::move(result.error()));
    if (renderData.skyRenderData.type == SkyType::Atmosphereless) {
        if (auto result = environmentPainter_->render_back_orbiters(orbiterAndPlanetRatio,
                                                                    Vec2F(camera_.screen_size()),
                                                                    renderData.skyRenderData);
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = renderer_->flush(); !result)
        return std::unexpected(std::move(result.error()));

    if (lightWaiter) {
        auto waited = lightWaiter();
        if (!waited)
            return std::unexpected(std::move(waited.error()));
    }
    if (auto result = update_surface_settings_(); !result)
        return result;
    if (auto result = tilePainter_->prepare_surface_maps(camera_, renderData, enhancedLighting_,
                                                         waterEffects_);
        !result)
        return result;
    // Capture once before either receiver draws, even on a completely dry map.
    bool spriteMask = false;
    bool const terrainReceives =
        enhancedLighting_ && !renderData.isFullbright && renderData.lightMapRevision.has_value();
    if (waterShadowStrength_ > 0.0f && (terrainReceives || tilePainter_->has_surface_water())) {
        auto captured = render_surface_sprite_mask_(renderData.entityDrawables);
        if (!captured)
            return std::unexpected(std::move(captured.error()));
        spriteMask = *captured;
        if (spriteMask) {
            if (auto result = select_effect_("world"); !result)
                return result;
        }
    }
    if (auto result = setup_world_surface_(renderData, worldLight_, spriteMask); !result)
        return result;
    if (terrainReceives && waterShadowStrength_ > 0.0f) {
        if (auto result = tilePainter_->bind_submerged_receiver_maps(); !result)
            return result;
    }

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

        return renderer_->flush();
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

    auto fontSizeJson = assets_->json("/rendering.config:textParticleFontSize");
    if (!fontSizeJson)
        return std::unexpected(std::move(fontSizeJson.error()));
    auto fontSize = fontSizeJson->to_int();
    if (!fontSize)
        return std::unexpected(std::move(fontSize.error()));
    auto paddingJson = assets_->json("/rendering.config:particleRenderWindowPadding");
    if (!paddingJson)
        return std::unexpected(std::move(paddingJson.error()));
    auto padding = paddingJson->to_int();
    if (!padding)
        return std::unexpected(std::move(padding.error()));
    auto viewport = RectF::with_size({}, Vec2F(camera_.screen_size()));
    auto pixelRatio = camera_.pixel_ratio();
    ParticleDrawState const particleDraw{viewport, viewport.padded(*padding), pixelRatio,
                                         static_cast<int>(*fontSize) * pixelRatio};

    if (auto r = render_particles_(renderData.particles, Particle::Layer::Back, particleDraw); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderEntitiesUntil(RENDER_LAYER_LIQUID); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = render_liquid_surface_(renderData, tileTransformation, spriteMask); !r)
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
        renderer_->render(render_flat_rect(RectF::with_size({}, Vec2F(camera_.screen_size())),
                                           Vec4B(renderData.dimColor, dimLevel), 0.0f));

    auto timeoutJson = assets_->json("/rendering.config:textureTimeout");
    if (!timeoutJson)
        return std::unexpected(std::move(timeoutJson.error()));
    auto timeout = timeoutJson->to_int();
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    std::int64_t textureTimeout = *timeout;
    textPainter_->cleanup(textureTimeout);
    drawablePainter_->cleanup(textureTimeout);
    environmentPainter_->cleanup(textureTimeout);
    tilePainter_->cleanup();
    return {};
}

void WorldPainter::invalidate_lighting_texture() {
    worldLight_ = {};
    reflectionLight_ = {};
    waterLight_ = {};
    surfaceConfigRevision_.reset();
}

std::expected<void, StarException> WorldPainter::setup_lighting_(WorldRenderData& renderData,
                                                                 LightTextureState& state) {
    bool const enabled = !renderData.isFullbright && renderData.lightMapRevision.has_value();
    if (auto result = renderer_->set_effect_parameter("lightMapEnabled", enabled); !result)
        return result;
    if (!enabled) {
        if (!state.neutralBound) {
            static Image const neutral =
                Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);
            if (auto result = renderer_->set_effect_texture("lightMap", neutral); !result)
                return result;
            state.neutralBound = true;
            state.revision.reset();
        }
        return renderer_->set_effect_parameter("lightMapMultiplier", 1.0f);
    }

    bool const previewsChanged = !std::ranges::equal(state.previews, renderData.lightPreviews);
    if (state.revision != renderData.lightMapRevision || previewsChanged) {
        if (auto result = tilePainter_->upload_lighting(renderData); !result)
            return result;
        state.revision = renderData.lightMapRevision;
        if (previewsChanged)
            state.previews = renderData.lightPreviews;
        state.neutralBound = false;
    }
    auto multiplierJson = assets_->json("/rendering.config:lightMapMultiplier");
    if (!multiplierJson)
        return std::unexpected(std::move(multiplierJson.error()));
    auto multiplier = multiplierJson->to_float();
    if (!multiplier)
        return std::unexpected(std::move(multiplier.error()));
    if (auto result = renderer_->set_effect_parameter("lightMapMultiplier", *multiplier); !result)
        return result;
    if (auto result =
            renderer_->set_effect_parameter("lightMapScale",
                                            Vec2F::filled(TILE_PIXELS * camera_.pixel_ratio()));
        !result)
        return result;
    return renderer_->set_effect_parameter("lightMapOffset", camera_.world_to_screen(Vec2F(
                                                                 renderData.lightMinPosition)));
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
    enhancedLighting_ = *enhanced;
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

std::expected<void, StarException> WorldPainter::setup_world_surface_(WorldRenderData& renderData,
                                                                      LightTextureState& light,
                                                                      bool spriteMask) {
    if (auto result = setup_lighting_(renderData, light); !result)
        return result;
    if (auto result = renderer_->set_effect_parameter("enhancedLightingEnabled", enhancedLighting_);
        !result)
        return result;
    if (enhancedLighting_) {
        if (auto result = tilePainter_->bind_material_maps(); !result)
            return result;
        if (auto result = tilePainter_->bind_surface_lights(); !result)
            return result;
        if (auto result = setup_receiver_visibility_(renderData, spriteMask); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException>
WorldPainter::setup_receiver_visibility_(WorldRenderData const& renderData, bool spriteMask) {
    if (auto result = renderer_->set_effect_parameter("spriteOcclusionEnabled", spriteMask);
        !result)
        return result;
    if (auto result = renderer_->set_effect_parameter("waterDaylight",
                                                      std::clamp(renderData.skyRenderData.dayLevel,
                                                                 0.0f, 1.0f));
        !result)
        return result;
    if (auto result = renderer_->set_effect_parameter("waterShadowStrength", waterShadowStrength_);
        !result)
        return result;
    return renderer_->set_effect_parameter("waterShadowDirection", waterShadowDirection_);
}

std::expected<bool, StarException>
WorldPainter::render_surface_sprite_mask_(List<EntityDrawables> const& entities) {
    bool selected = false;
    auto const viewport = RectF::with_size({}, Vec2F(camera_.screen_size()));
    auto const pixelRatio = camera_.pixel_ratio();
    for (auto const& entity : entities) {
        if (!entity.castsWaterSpriteShadow)
            continue;
        for (auto const& [layer, drawables] : entity.layers) {
            if (layer >= RENDER_LAYER_OVERLAY)
                break;
            for (auto const& drawable : drawables) {
                if (!drawable.is_image() || drawable.color.alpha_f() == 0.0f)
                    continue;
                if (!selected) {
                    if (auto result = select_effect_("waterSpriteMask"); !result)
                        return std::unexpected(std::move(result.error()));
                    selected = true;
                }
                if (auto result =
                        draw_projected_drawable_(drawable,
                                                 camera_.world_to_screen(drawable.position),
                                                 pixelRatio, viewport, false);
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    return selected;
}

std::expected<void, StarException>
WorldPainter::render_liquid_surface_(WorldRenderData& renderData, Mat3F const& transformation,
                                    bool spriteMask) {
    if (!waterEffects_ || !tilePainter_->has_surface_water())
        return tilePainter_->render_liquid(transformation);

    // Capture only world layers. The reflection also sees foreground terrain,
    // but those tiles are still drawn over the final water in their original order.
    if (auto result = select_effect_("waterReflectionCopy"); !result)
        return result;
    if (auto result = select_effect_("worldReflection"); !result)
        return result;
    if (auto result = setup_world_surface_(renderData, reflectionLight_, spriteMask); !result)
        return result;
    if (auto result = tilePainter_->render_foreground(transformation); !result)
        return result;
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
    if (auto result = setup_receiver_visibility_(renderData, spriteMask); !result)
        return result;
    if (auto result = renderer_->set_effect_parameter(
            "terrainReceiversEnabled",
            enhancedLighting_ && !renderData.isFullbright && renderData.lightMapRevision.has_value());
        !result)
        return result;
    if (auto result = tilePainter_->bind_water_maps(); !result)
        return result;
    if (auto result = setup_lighting_(renderData, waterLight_); !result)
        return result;
    if (auto result = tilePainter_->bind_surface_lights(); !result)
        return result;
    // Integer harmonics in the water shader share this period. Sky presentation
    // time freezes with pause and does not advance simulation during rendering.
    if (auto result =
            renderer_->set_effect_parameter("waterTime",
                                            static_cast<float>(
                                                std::fmod(renderData.skyRenderData.epochTime,
                                                          64.0)));
        !result)
        return result;
    if (auto result =
            renderer_->set_effect_parameter("waterReflectionStrength", waterReflectionStrength_);
        !result)
        return result;
    if (auto result =
            renderer_->set_effect_parameter("waterRefractionStrength", waterRefractionStrength_);
        !result)
        return result;
    if (auto result =
            renderer_->set_effect_parameter("waterSpecularStrength", waterSpecularStrength_);
        !result)
        return result;
    renderer_->render(render_flat_rect(RectF::with_size({}, Vec2F(renderer_->screen_size())),
                                       Vec4B::filled(255)));
    if (auto result = renderer_->flush(); !result)
        return result;
    return select_effect_("world");
}

std::expected<void, StarException> WorldPainter::render_particles_(List<Particle> const& particles,
                                                                   Particle::Layer layer,
                                                                   ParticleDrawState const& state) {
    // Scan in submission order without moving samples or rebuilding a per-layer index.
    for (Particle const& particle : particles) {
        if (layer != particle.layer)
            continue;

        Vec2F position = camera_.world_to_screen(particle.position);

        if (!state.renderWindow.contains(position))
            continue;

        if (particle.type == Particle::Type::Ember) {
            Vec2F size = Vec2F::filled(particle.size * state.pixelRatio);
            renderer_->immediate_primitives().emplace_back(std::in_place_type_t<RenderQuad>(),
                                                           RectF(position - size / 2,
                                                                 position + size / 2),
                                                           particle.color.to_rgba(),
                                                           particle.fullbright ? 0.0f : 1.0f);

        } else if (particle.type == Particle::Type::Streak) {
            // Draw a rotated quad streaking in the direction the particle is coming from.
            // Sadly this looks awful.
            Vec2F dir = particle.velocity.normalized();
            Vec2F sideHalf = dir.rot90() * state.pixelRatio * particle.size / 2;
            float length = particle.length * state.pixelRatio;
            Vec4B color = particle.color.to_rgba();
            float lightMapMultiplier = particle.fullbright ? 0.0f : 1.0f;
            renderer_->immediate_primitives().emplace_back(std::in_place_type_t<RenderQuad>(),
                                                           position - sideHalf, position + sideHalf,
                                                           position - dir * length + sideHalf,
                                                           position - dir * length - sideHalf,
                                                           color, lightMapMultiplier);

        } else if (particle.type == Particle::Type::Textured ||
                   particle.type == Particle::Type::Animated) {
            auto drawableResult = particle.type == Particle::Type::Textured
                                      ? Drawable::make_image(*imageMetadata_, particle.image,
                                                             1.0f / TILE_PIXELS, true, Vec2F(0, 0))
                                      : particle.animation->drawable(1.0f / TILE_PIXELS);
            if (!drawableResult)
                return std::unexpected(std::move(drawableResult.error()));
            Drawable drawable = std::move(*drawableResult);

            if (particle.flip && particle.flippable)
                drawable.scale(Vec2F(-1, 1));
            if (drawable.is_image() && particle.type != Particle::Type::Animated) {
                if (auto result =
                        drawable.image_part().add_directives_group(*imageMetadata_,
                                                                   particle.directives, true);
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
            drawable.fullbright = particle.fullbright;
            drawable.color = particle.color;
            drawable.rotate(particle.rotation);
            drawable.scale(particle.size);
            drawable.translate(particle.position);
            // Animated drawables can carry an offset, which may select another
            // wrapped image of the world even if the particle itself is visible.
            Vec2F drawablePosition = drawable.position == particle.position
                                         ? position
                                         : camera_.world_to_screen(drawable.position);
            if (auto result = draw_projected_drawable_(drawable, drawablePosition, state.pixelRatio,
                                                       state.viewport);
                !result)
                return std::unexpected(std::move(result.error()));

        } else if (particle.type == Particle::Type::Text) {
            int size = std::min(128.0f, std::round(state.textPixelSize * particle.size));
            if (size > 0) {
                textPainter_->set_font_size(size);
                textPainter_->set_font_color(particle.color.to_rgba());
                if (auto result = textPainter_->set_processing_directives(""); !result)
                    return std::unexpected(std::move(result.error()));
                if (auto result = textPainter_->set_font(""); !result)
                    return std::unexpected(std::move(result.error()));
                if (auto result = textPainter_->render_text(particle.string,
                                                            {position, HorizontalAnchor::HMidAnchor,
                                                             VerticalAnchor::VMidAnchor});
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }

    return renderer_->flush();
}

std::expected<void, StarException> WorldPainter::render_bars_(std::span<OverheadBar const> bars) {
    if (bars.empty())
        return {};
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
            auto fullBar = RectF({}, {entityBarSize_.x() * bar.percentage, entityBarSize_.y()});
            auto emptyBar = RectF({entityBarSize_.x() * bar.percentage, 0.0f}, entityBarSize_);
            auto fullColor = bar.color;
            auto emptyColor = Color::PALETTE_BLACK;

            if (auto result =
                    draw_drawable_(Drawable::make_poly(PolyF(emptyBar), emptyColor, position));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result =
                    draw_drawable_(Drawable::make_poly(PolyF(fullBar), fullColor, position));
                !result)
                return std::unexpected(std::move(result.error()));
        }
    }

    return renderer_->flush();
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
    if (auto directives = highlightDirectives_.find_ref(highlightEffect.type);
        directives && highlightEffect.level > 0) {
        auto const& underlayDirectives = directives->get().first;
        auto const& overlayDirectives = directives->get().second;
        auto drawHighlight =
            [&](Drawable const& drawable,
                Directives const& highlightDirectives) -> std::expected<void, StarException> {
            auto highlightDrawable = Drawable(drawable);
            highlightDrawable.fullbright = true;
            highlightDrawable.spriteEmission = Drawable::SpriteEmission::IgnoreFullbright;
            highlightDrawable.color =
                Color::rgba_f(1, 1, 1, highlightEffect.level * drawable.color.alpha_f());
            if (auto result =
                    highlightDrawable.image_part().add_directives(*imageMetadata_,
                                                                  highlightDirectives, true);
                !result)
                return std::unexpected(std::move(result.error()));
            return draw_drawable_(highlightDrawable);
        };

        // first pass, draw underlay
        if (!underlayDirectives.empty()) {
            for (auto const& d : drawables) {
                if (d.is_image()) {
                    if (auto result = drawHighlight(d, underlayDirectives); !result)
                        return std::unexpected(std::move(result.error()));
                }
            }
        }

        // second pass, draw main drawables and overlays
        for (auto const& d : drawables) {
            if (auto result = draw_drawable_(d); !result)
                return std::unexpected(std::move(result.error()));
            if (!overlayDirectives.empty() && d.is_image()) {
                if (auto result = drawHighlight(d, overlayDirectives); !result)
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
    return draw_projected_drawable_(drawable, camera_.world_to_screen(drawable.position),
                                    camera_.pixel_ratio(),
                                    RectF::with_size({}, Vec2F(camera_.screen_size())));
}

std::expected<void, StarException>
WorldPainter::draw_projected_drawable_(Drawable const& drawable, Vec2F position, float pixelRatio,
                                       RectF const& viewport, bool preloadOffscreen) {
    float scale = pixelRatio * TILE_PIXELS;
    if (drawable.is_line()) {
        drawablePainter_->draw_projected_line(drawable.line_part(), drawable.color,
                                              drawable.fullbright, position, scale, pixelRatio,
                                              std::cref(viewport));
        return {};
    }

    auto bounds = drawable.bound_box(*imageMetadata_, false);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    RectF screenBounds((bounds->min() - drawable.position) * scale + position,
                       (bounds->max() - drawable.position) * scale + position);
    if (viewport.intersects(screenBounds))
        return drawablePainter_->draw_drawable_projected(drawable, position, scale, pixelRatio);
    // Only occasionally pay for preloading a potentially long, off-screen asset path.
    if (preloadOffscreen && drawable.is_image() &&
        preloadRandom_.uniform_float() < preloadTextureChance_) {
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
    return renderer_->flush();
}

}  // namespace Star
