#include <stddef.h>
import std;
import star.algorithm;
import star.json;
import star.json_codec;
import star.json_extra;
import star.json_schema;
import star.xx_hash;
import star.id_map;
import star.list;
import star.map;
import star.bi_map;
import star.data_stream;
import star.casting;
import star.strong_typedef;
import star.lexical_cast;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.image;
import star.game_types;
import star.material_types;
import star.math_common;
import star.vector;
import star.format;
import star.color;
import star.string;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.weighted_pool;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.content_runtime;
import star.perlin;

import star.tile_sector_array;
import star.asset_source;
import star.asset_graph;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_block;
import star.item_descriptor;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.renderer;
import star.resource_budget;
import star.tile_painter;
import star.liquid_types;
import star.tile_damage;
import star.collision_generator;
import star.world_tiles;
import star.drawable;
import star.entity_rendering_types;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.plant_database;
import star.parallax;
import star.animation;
import star.particle;
import star.weather_types;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.material_render_profile;

import star.liquids_database;
import star.material_database;
import star.world_camera;

import star.tile_drawer;

import star.simulation_batches;
import star.static_random;
import star.matrix3;
namespace Star {

static_assert(std::is_standard_layout_v<RenderTile> &&
              std::has_unique_object_representations_v<RenderTile>);
static_assert(offsetof(RenderTile, liquidLevel) ==
              offsetof(RenderTile, liquidId) + sizeof(RenderTile::liquidId));

namespace {

// One extra level below the chunk, then each tile's ID, level and empty-below flag.
constexpr std::size_t LIQUID_BYTES = sizeof(RenderTile::liquidId) + sizeof(RenderTile::liquidLevel);
constexpr std::size_t LIQUID_COLUMN_BYTES =
    sizeof(RenderTile::liquidLevel) + TilePainter::RENDER_CHUNK_SIZE * (LIQUID_BYTES + 1);

// Image float pixels are tightly packed; memcpy avoids reinterpreting byte
// storage as float while staying allocation-free.
void write_float_pixel(Image& image, Vec2I const& texel, std::array<float, 4> const& values) {
    auto index = std::size_t(texel.y()) * image.width() + std::size_t(texel.x());
    constexpr auto BYTES = 4 * sizeof(float);
    std::memcpy(image.span().subspan(index * BYTES, BYTES).data(), values.data(), BYTES);
}

void write_float_channel(Image& image, std::size_t texelIndex, std::size_t channel, float value) {
    std::memcpy(image.span().data() + (texelIndex * 4 + channel) * sizeof(float), &value,
                sizeof(float));
}

RectF liquid_bounds(Vec2I const& position, float level, bool droplet) {
    if (droplet)
        return RectF::with_size(Vec2F(position), Vec2F::filled(1.0f)).expanded(level);
    return RectF::with_size(Vec2F(position), Vec2F(1.0f, level));
}

}  // namespace

RenderTileReference snapshot_tile(WorldRenderData const& renderData, Vec2I const& position) {
    auto const& tiles = renderData.tiles;
    if (tiles.empty())
        return std::nullopt;
    // Predictions and tool previews update only the first stored period.
    auto x = std::int64_t{position.x()} - renderData.tileMinPosition.x();
    auto const period = renderData.geometry.width();
    if (period && (x < 0 || x >= period))
        x = renderData.geometry.pdiff(position.x(), renderData.tileMinPosition.x());
    auto const y = std::int64_t{position[1]} - renderData.tileMinPosition[1];
    if (x < 0 || y < 0 || !std::cmp_less(x, tiles.extent(0)) || !std::cmp_less(y, tiles.extent(1)))
        return std::nullopt;
    return std::cref(tiles(Vec2S(static_cast<std::size_t>(x), static_cast<std::size_t>(y))));
}

TilePainter::TilePainter(ConstructionKey, Root& root, std::shared_ptr<Renderer> renderer)
    : TileDrawer(root),
      renderer_(std::move(renderer)),
      textureUsage_(root.resource_ledger(), TextureCacheUsage::Kind::Texture),
      textureCache_(root.presentation_random()),
      terrainChunkCache_(root.presentation_random()),
      liquidChunkCache_(root.presentation_random()) {
    emptyMaterialMap_.reset(Vec2U(1, 1), PixelFormat::RGBA_F);
    emptyResponseMap_.reset(Vec2U(1, 1), PixelFormat::RGBA_F);
    emptyLiquidMap_.reset(Vec2U(1, 1), PixelFormat::RGBA_F);
    emptyOpticsMap_.reset(Vec2U(1, 1), PixelFormat::RGBA_F);
    emptyOcclusionMap_.reset(Vec2U(1, 1), PixelFormat::RGBA_F);
    write_float_pixel(emptyMaterialMap_, {}, {0.0f, 0.0f, 0.0f, -1.0f});
    write_float_pixel(emptyLiquidMap_, {}, {0.0f, -1.0f, 0.0f, 8.0f});
}

std::expected<std::shared_ptr<TilePainter>, StarException>
TilePainter::create(Root& root, std::shared_ptr<Renderer> renderer) {
    auto painter = std::make_shared<TilePainter>(ConstructionKey{}, root, std::move(renderer));
    if (auto ready = painter->refresh_unprepared_(); !ready)
        return std::unexpected(std::move(ready.error()));
    auto textureGroup = painter->renderer_->create_texture_group(TextureGroupSize::Large);
    if (!textureGroup)
        return std::unexpected(std::move(textureGroup.error()));
    painter->textureGroup_ = std::move(*textureGroup);
    return painter;
}

std::expected<TilePainter::Resources, StarException>
TilePainter::load_resources_(ContentSnapshot const& content) {
    auto snapshot = content.snapshot<MaterialDatabase, LiquidsDatabase>();
    if (!snapshot)
        return std::unexpected(std::move(snapshot.error()));
    auto const& assets = snapshot->assets();
    auto layers = layer_settings(assets);
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    auto chunkTimeout = assets.json_as<std::int64_t>("/rendering.config:chunkCacheTimeout");
    if (!chunkTimeout)
        return std::unexpected(std::move(chunkTimeout.error()));
    auto textureTimeout = assets.json_as<std::int64_t>("/rendering.config:textureTimeout");
    if (!textureTimeout)
        return std::unexpected(std::move(textureTimeout.error()));

    Resources result{snapshot->generation().publication,
                     snapshot->graph().owner(),
                     snapshot->get<MaterialDatabase>().owner(),
                     *layers,
                     std::chrono::milliseconds(*chunkTimeout),
                     std::chrono::milliseconds(*textureTimeout),
                     {}};
    auto const& liquids = snapshot->get<LiquidsDatabase>().get();
    for (auto const& liquid : liquids.all_liquid_settings()) {
        auto texturePath = liquid.config.get<String>("texture");
        if (!texturePath)
            return std::unexpected(std::move(texturePath.error()));
        auto image = assets.image(*texturePath);
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto texture = renderer_->create_texture(**image, TextureAddressing::Wrap);
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        auto color = liquid.config.get<Color>("color");
        if (!color)
            return std::unexpected(std::move(color.error()));
        auto bottomLight = liquid.config.get<Color>("bottomLightMix");
        if (!bottomLight)
            return std::unexpected(std::move(bottomLight.error()));
        // Still validate the legacy field, even though UVs are world-anchored.
        auto movement = liquid.config.get<float>("textureMovementFactor");
        if (!movement)
            return std::unexpected(std::move(movement.error()));
        auto surfaceOptics = parse_surface_liquid_optics(liquid.config);
        if (!surfaceOptics)
            return std::unexpected(std::move(surfaceOptics.error()));
        if (auto stored =
                result.liquids.set(liquid.id, LiquidInfo{std::move(*texture), color->to_rgba(),
                                                         bottomLight->to_rgb_f(), *surfaceOptics});
            !stored)
            return std::unexpected(std::move(stored.error()));
    }
    return result;
}

void TilePainter::reset_caches_() {
    // The window belongs to this publication. On a speculative reload only
    // the prepared draw pins survive, in case setup has to roll back.
    visible_.range.reset();
    if (!framePrepared_)
        discard_visible_chunks_();
    auto configure = [&](auto& cache) {
        cache.clear();
        cache.set_time_to_live(resources_.chunkTimeout);
        cache.set_time_smear(resources_.chunkTimeout / 4);
    };
    configure(terrainChunkCache_);
    configure(liquidChunkCache_);
    textureCache_.clear();
    textureUsage_.publish();
    textureCache_.set_time_to_live(resources_.textureTimeout);
}

void TilePainter::invalidate_maps_() {
    surfaceMaterialsValid_ = false;
    shadowTerrainDirty_ = true;
    hasSurfaceWater_ = false;
    hasSurfaceReflection_ = false;
    surfaceEmitterCount_ = 0;
    // Identical tile IDs and levels can now mean a different bottomLightMix.
    lightTints_.clear();
    ++lightTintRevision_;
}

std::expected<void, StarException> TilePainter::refresh_unprepared_() {
    if (framePrepared_)
        return {};
    auto binding = root_.content().pin();
    auto const& content = binding.snapshot();
    if (resources_.assets && resources_.publication == content.publication())
        return {};
    auto loaded = load_resources_(content);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    resources_ = std::move(*loaded);
    reset_caches_();
    invalidate_maps_();
    return {};
}

float surface_liquid_draw_level(float liquidLevel, Vec2F const& drawLevels) {
    return std::clamp((liquidLevel - drawLevels[0]) / (drawLevels[1] - drawLevels[0]), 0.0f, 1.0f);
}

SurfaceLiquidGeometry surface_liquid_geometry(RenderTile const& tile, RenderTile const& bottom,
                                              Vec2I const& position, Vec2F const& drawLevels) {
    SurfaceLiquidGeometry geometry;
    geometry.drawLevel = surface_liquid_draw_level(byte_to_float(tile.liquidLevel), drawLevels);
    if (geometry.drawLevel <= 0.0f)
        return geometry;
    float const bottomLevel =
        surface_liquid_draw_level(byte_to_float(bottom.liquidLevel), drawLevels);
    // A full tile is geometrically identical either way, so keep the explicit
    // shape channel at 0 and reserve the centered-square mode for partial
    // free surfaces (droplets); water reflection can then treat it distinctly.
    geometry.bottomExpanded =
        geometry.drawLevel < 1.0f && bottom.foreground == EMPTY_MATERIAL_ID && bottomLevel < 1.0f;
    geometry.rect = liquid_bounds(position, geometry.drawLevel, geometry.bottomExpanded);
    return geometry;
}

std::expected<std::optional<SurfaceLiquidOptics>, StarException>
parse_surface_liquid_optics(Json const& config) {
    auto node = config.find("opticalProperties");
    if (!node)
        return std::unexpected(std::move(node.error()));
    if (!*node || (*node)->get().is_null())
        return std::optional<SurfaceLiquidOptics>{};

    auto const& spec = (*node)->get();
    using namespace json_fields;
    constexpr auto ABSORPTION = [](Json const& value) -> std::expected<Vec3F, StarException> {
        auto rgb = value.as<Vec3F>();
        if (!rgb)
            return rgb;
        if (!is_finite(rgb->x()) || !is_finite(rgb->y()) || !is_finite(rgb->z()) ||
            rgb->x() < 0.0f || rgb->y() < 0.0f || rgb->z() < 0.0f)
            return std::unexpected(StarException(
                "Liquid opticalProperties absorption must be finite and non-negative"));
        return rgb;
    };
    constexpr auto UNIT = [](std::string_view name) {
        return [name](Json const& input) -> std::expected<float, StarException> {
            auto value = input.as<double>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            if (!(*value >= 0.0 && *value <= 1.0))
                return std::unexpected(StarException(
                    Star::format("Liquid opticalProperties {} must be finite and in [0, 1]",
                                 name)));
            return static_cast<float>(*value);
        };
    };
    constexpr auto REFRACTION = [](Json const& input) -> std::expected<float, StarException> {
        auto value = input.as<double>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!(*value >= 0.0 && *value <= std::numeric_limits<float>::max()))
            return std::unexpected(StarException(
                "Liquid opticalProperties refractionStrength must be finite and non-negative"));
        return static_cast<float>(*value);
    };
    constexpr auto FIELDS =
        json_read_schema(read_default_if_missing("absorption", &SurfaceLiquidOptics::absorption, {},
                                                 ABSORPTION),
                         read_defaulted("reflectivity", &SurfaceLiquidOptics::reflectivity, 0.5f,
                                        UNIT("reflectivity")),
                         read_defaulted("refractionStrength",
                                        &SurfaceLiquidOptics::refractionStrength, 0.0f, REFRACTION),
                         read_defaulted("roughness", &SurfaceLiquidOptics::roughness, 0.5f,
                                        UNIT("roughness")));
    SurfaceLiquidOptics optics;
    if (auto read = FIELDS.read_into(spec, optics); !read)
        return std::unexpected(std::move(read.error()));
    return std::optional<SurfaceLiquidOptics>{optics};
}

std::expected<std::uint64_t, StarException>
TilePainter::prepare_lighting(WorldRenderData const& renderData) {
    if (auto ready = refresh_unprepared_(); !ready)
        return std::unexpected(std::move(ready.error()));

    // Collect the exact, ordered tint edits in the same traversal used for composition.
    // A retained publication may outlive the tile snapshot, including predicted liquids.
    auto const origin = renderData.lightMinPosition;
    auto const size = renderData.lightMap.size();
    auto const range = RectI::with_size(origin, Vec2I(size));
    std::size_t count = 0;
    bool changed = false;
    auto collect = [&](Vec2I pos, RenderTile const& tile) -> std::expected<void, StarException> {
        float const level = liquid_draw_level_(byte_to_float(tile.liquidLevel));
        if (level == 0.0f)
            return {};
        auto const index = pos - origin;
        LightTint const tint{(std::size_t(index.y()) * size.x() + index.x()) * 3, level,
                             tile.liquidId};
        if (count == lightTints_.size()) {
            lightTints_.push_back(tint);
            changed = true;
        } else if (lightTints_[count] != tint) {
            lightTints_[count] = tint;
            changed = true;
        }
        ++count;
        return {};
    };
    if (auto result = for_each_render_tile(renderData, range, collect); !result)
        return std::unexpected(std::move(result.error()));
    if (changed || count != lightTints_.size()) {
        lightTints_.resize(count);
        ++lightTintRevision_;
    }
    return lightTintRevision_;
}

std::expected<void, StarException> TilePainter::upload_lighting(WorldRenderData const& renderData) {
    bool copied = false;
    auto const& origin = renderData.lightMinPosition;
    auto const size = renderData.lightMap.size();
    auto pixels = renderData.lightMap.span();
    auto edit = [&](std::size_t channel, Vec3F const& original, Vec3F const& value) {
        if (value == original)
            return;
        if (!copied) {
            // A reader may retain the base throughout the upload, even for one effect.
            composedLight_ = renderData.lightMap;
            pixels = composedLight_.span();
            copied = true;
        }
        std::ranges::copy(value, composedLight_.span().subspan(channel, 3).begin());
    };
    auto channelAt = [&](Vec2I const& index) {
        return (std::size_t(index.y()) * size.x() + index.x()) * 3;
    };
    auto colorAt = [&](std::size_t channel) {
        return Vec3F(pixels[channel], pixels[channel + 1], pixels[channel + 2]);
    };
    for (auto const& preview : renderData.lightPreviews) {
        if (!preview.color)
            continue;
        Vec2I index(renderData.geometry.pdiff(preview.position.x(), origin.x()),
                    preview.position.y() - origin.y());
        if (index.x() >= 0 && index.x() < static_cast<int>(size.x()) && index.y() >= 0 &&
            index.y() < static_cast<int>(size.y())) {
            auto channel = channelAt(index);
            edit(channel, colorAt(channel), Color::rgb_bytes_to_float(*preview.color));
        }
    }

    // Resolve each contiguous run once, without sorting edits or retaining
    // catalog references across reloads. Levels still vary within a run.
    auto tint = lightTints_.cbegin();
    auto const end = lightTints_.cend();
    while (tint != end) {
        auto const id = tint->id;
        auto liquid = resources_.liquids.at(id);
        if (!liquid)
            return std::unexpected(std::move(liquid.error()));
        auto const& mix = liquid->get().bottomLightMix;
        do {
            auto value = colorAt(tint->channel);
            float darkness = (1.f - value.sum() / 3.0f) * tint->level;
            edit(tint->channel, value,
                 value.piecewise_multiply(Vec3F::filled(1.f - darkness) + mix * darkness));
            ++tint;
        } while (tint != end && tint->id == id);
    }
    ImageView const image = copied ? composedLight_ : renderData.lightMap;
    return renderer_->set_shared_texture("lightMap", image);
}

std::expected<void, StarException>
TilePainter::prepare_surface_maps(WorldCamera const& camera, WorldRenderData const& renderData,
                                  bool materials, bool water) {
    surfaceMaterialsValid_ = false;
    hasMaterialOptics_ = false;
    hasSurfaceWater_ = false;
    hasSurfaceReflection_ = false;
    surfaceEmitterCount_ = 0;
    changedTerrain_ = RectI::null();

    if (renderData.tiles.empty())
        return {};
    if (!materials && !water)
        return {};
    if (auto ready = refresh_unprepared_(); !ready)
        return ready;
    float const scale = std::max(TILE_PIXELS * camera.pixel_ratio(), 1e-6f);
    Vec2F const screenSize(camera.screen_size());
    // Water shadows and shore sampling reach outside the viewport, so retain a
    // chunk-sized border rather than a single tile.
    Vec2I const border = Vec2I::filled(static_cast<int>(BORDER_TILE_SIZE));
    Vec2I const origin = Vec2I::floor(camera.world_screen_rect().min()) - border;
    Vec2I extent = Vec2I::ceil(screenSize / scale) + border * 2 + Vec2I::filled(2);
    extent = Vec2I(std::max(extent[0], 1), std::max(extent[1], 1));

    surfaceRegionOrigin_ = origin;
    // A padded window is continuous, not the nearest image of an entity.
    surfaceMapOffset_ = (Vec2F(origin) - camera.world_screen_rect().min()) * scale;
    surfaceMapScale_ = Vec2F::filled(scale);
    surfaceWorldWidth_ = static_cast<float>(renderData.geometry.width());
    // Test coverage in continuous map coordinates. Only the decision to draw
    // is clipped; shore, shadow and column sampling still use the entire halo.
    RectF const visible =
        water && renderer_->can_cull_surface_passes(true)
            ? RectF(-surfaceMapOffset_ / scale, (screenSize - surfaceMapOffset_) / scale)
            : RectF::with_size({}, Vec2F(extent));
    auto covered = sample_surface_tiles_(renderData, origin, extent, visible, materials, water);
    if (!covered)
        return std::unexpected(std::move(covered.error()));
    surfaceMaterialsValid_ = materials;
    hasSurfaceWater_ = *covered;
    if (hasSurfaceWater_)
        prepare_water_maps_(renderData, origin, extent, visible);
    if ((materials || hasSurfaceWater_) && !renderData.isFullbright &&
        renderData.surfaceLightEmitterCount != 0) {
        constexpr unsigned TEXELS_PER_EMITTER = 3;
        auto const& emitters = renderData.surfaceLightEmitters;
        if (surfaceEmitters_.empty())
            surfaceEmitters_.reset({TEXELS_PER_EMITTER, static_cast<unsigned>(emitters.size())},
                                   PixelFormat::RGBA_F);
        surfaceEmitterCount_ = renderData.surfaceLightEmitterCount;
        auto const regionOrigin = Vec2F(origin);
        auto bytes = surfaceEmitters_.span();
        for (std::size_t i = 0; i < surfaceEmitterCount_; ++i) {
            auto const& light = emitters[i];
            auto const center = renderData.geometry.diff(light.position, regionOrigin);
            std::array<float, TEXELS_PER_EMITTER * 4uz> const row{center.x(),
                                                                  center.y(),
                                                                  light.range,
                                                                  light.radius,
                                                                  light.color[0],
                                                                  light.color[1],
                                                                  light.color[2],
                                                                  light.pointBeam,
                                                                  light.beamDirection.x(),
                                                                  light.beamDirection.y(),
                                                                  light.beamAmbience,
                                                                  0.0f};
            std::memcpy(bytes.subspan(i * sizeof(row), sizeof(row)).data(), row.data(),
                        sizeof(row));
        }
    }
    return {};
}

RectF TilePainter::water_bounds_(Vec2I const& texel, std::size_t width) const {
    auto const index = std::size_t(texel.y()) * width + std::size_t(texel.x());
    auto const level = waterSamples_[index].drawLevel;
    // The bottom halo row never reaches the viewport.
    bool const droplet =
        level < 1.0f && index >= width && waterSamples_[index - width].allowsDropletAbove;
    return liquid_bounds(texel, level, droplet);
}

std::expected<bool, StarException>
TilePainter::sample_surface_tiles_(WorldRenderData const& renderData, Vec2I const& origin,
                                   Vec2I const& size, RectF const& visible, bool materials,
                                   bool water) {
    auto const& materialDatabase = *resources_.materials;

    auto const width = static_cast<std::size_t>(size[0]);
    auto const height = static_cast<std::size_t>(size[1]);
    if (materials) {
        Vec2U const extent(size);
        shadowTerrainDirty_ |= extent != materialForeground_.size();
        materialBackground_.reset(extent, PixelFormat::RGBA_F);
        materialForeground_.reset(extent, PixelFormat::RGBA_F);
        materialResponse_.reset(extent, PixelFormat::RGBA_F);
    }
    if (water)
        waterSamples_.resize(width * height);

    constexpr std::uint8_t MAX_SHORE_DISTANCE = 8;
    bool covered = false;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            Vec2I const texel(static_cast<int>(x), static_cast<int>(y));
            auto tileRef = snapshot_tile(renderData, origin + texel);
            bool solid = true;
            if (tileRef) {
                auto kind = materialDatabase.material_collision_kind(tileRef->get().foreground);
                if (!kind)
                    return std::unexpected(std::move(kind.error()));
                solid = BLOCK_COLLISION_SET.contains(*kind);
            }
            if (water) {
                auto& sample = waterSamples_[y * width + x];
                if (tileRef) {
                    auto const& tile = tileRef->get();
                    float const level =
                        surface_liquid_draw_level(byte_to_float(tile.liquidLevel),
                                                  resources_.layers.liquidDrawLevels);
                    auto const id = level > 0.0f ? tile.liquidId : EMPTY_LIQUID_ID;
                    bool const opted = id != EMPTY_LIQUID_ID && id < resources_.liquids.size() &&
                                       resources_.liquids[id].surfaceOptics.has_value();
                    sample = {level, id, solid ? std::uint8_t{0} : MAX_SHORE_DISTANCE,
                              tile.foreground == EMPTY_MATERIAL_ID && level < 1.0f, opted};
                    if (!covered && opted)
                        covered = visible.intersects(water_bounds_(texel, width), false);
                } else {
                    // Unknown coverage is a shore source and cannot support a droplet.
                    sample = {};
                }
            }
            if (!materials)
                continue;

            std::array<float, 4> background{0.0f, 0.0f, 0.0f, -1.0f};
            // Foreground alpha additionally encodes bounce geometry: -3 unknown,
            // -2 solid without optics, -1 open without optics, [0,1] open with
            // optics, and [2,3] solid with optics. Unknown is never traversable.
            std::array<float, 4> foreground{0.0f, 0.0f, 0.0f, -3.0f};
            std::array<float, 4> response{};
            if (tileRef) {
                auto const& tile = tileRef->get();
                foreground[3] = solid ? -2.0f : -1.0f;
                if (auto profile = materialDatabase.material_render_profile(tile.background)) {
                    if (auto const& optics = profile->get().opticalProperties) {
                        hasMaterialOptics_ = true;
                        background = {optics->absorption[0], optics->absorption[1],
                                      optics->absorption[2], optics->specularity};
                        response[0] = optics->reflectivity;
                        response[2] = optics->chromaticTransmission ? 1.0f : 0.0f;
                    }
                }
                if (auto profile = materialDatabase.material_render_profile(tile.foreground)) {
                    if (auto const& optics = profile->get().opticalProperties) {
                        hasMaterialOptics_ = true;
                        foreground = {optics->absorption[0], optics->absorption[1],
                                      optics->absorption[2],
                                      optics->specularity + (solid ? 2.0f : 0.0f)};
                        response[1] = optics->reflectivity;
                        response[3] = optics->chromaticTransmission ? 1.0f : 0.0f;
                    }
                }
            }
            // Compare the old packed map before overwriting it. The shadow and bounce
            // passes read only foreground RGBA and the foreground reflectivity.
            auto const index = (y * width + x) * 4 * sizeof(float);
            if (std::memcmp(materialForeground_.span().data() + index, foreground.data(),
                            4 * sizeof(float)) ||
                std::memcmp(materialResponse_.span().data() + index + sizeof(float), &response[1],
                            sizeof(float))) {
                changedTerrain_.combine(texel);
                shadowTerrainDirty_ = true;
            }
            write_float_pixel(materialBackground_, texel, background);
            write_float_pixel(materialForeground_, texel, foreground);
            write_float_pixel(materialResponse_, texel, response);
        }
    }
    return covered;
}

void TilePainter::prepare_water_maps_(WorldRenderData const& renderData, Vec2I const& origin,
                                      Vec2I const& size, RectF const& visible) {
    Vec2U const extent(size);
    liquidMap_.reset(extent, PixelFormat::RGBA_F);
    liquidOptics_.reset(extent, PixelFormat::RGBA_F);
    occlusionMap_.reset(extent, PixelFormat::RGBA_F);

    auto const width = static_cast<std::size_t>(size[0]);
    auto const height = static_cast<std::size_t>(size[1]);
    auto lookup = [&](Vec2I const& position) { return snapshot_tile(renderData, position); };

    // Solid and unknown cells are sources, not barriers. Two raster sweeps give
    // the exact bounded four-neighbour distance, including on non-liquid texels.
    auto relax = [](std::uint8_t& distance, std::uint8_t neighbour) {
        if (neighbour < distance)
            distance = static_cast<std::uint8_t>(neighbour + 1);
    };
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            auto const index = y * width + x;
            auto& sample = waterSamples_[index];
            auto& distance = sample.shoreDistance;
            if (x != 0)
                relax(distance, waterSamples_[index - 1].shoreDistance);
            if (y != 0)
                relax(distance, waterSamples_[index - width].shoreDistance);

            Vec2I const texel(static_cast<int>(x), static_cast<int>(y));
            std::array<float, 4> liquid{0.0f, -1.0f, static_cast<float>(sample.liquidId),
                                        static_cast<float>(distance)};
            std::array<float, 4> optics{};
            std::array<float, 4> occlusion{distance == 0 ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
            if (sample.opted) {
                auto const& lobe = *resources_.liquids[sample.liquidId].surfaceOptics;
                liquid[0] = sample.drawLevel;
                optics = {lobe.absorption[0], lobe.absorption[1], lobe.absorption[2],
                          lobe.reflectivity};
                occlusion[1] = lobe.refractionStrength;
                occlusion[2] = lobe.roughness;
            }
            // Only partial tiles use the legacy centered-square shape. The
            // bottom row can still have a neighbour outside the map in the snapshot.
            if (sample.drawLevel > 0.0f && sample.drawLevel < 1.0f) {
                if (y != 0) {
                    occlusion[3] = waterSamples_[index - width].allowsDropletAbove ? 1.0f : 0.0f;
                } else if (auto bottom = lookup(origin + texel - Vec2I(0, 1))) {
                    auto const& tile = bottom->get();
                    if (tile.foreground == EMPTY_MATERIAL_ID &&
                        surface_liquid_draw_level(byte_to_float(tile.liquidLevel),
                                                  resources_.layers.liquidDrawLevels) < 1.0f)
                        occlusion[3] = 1.0f;
                }
            }
            write_float_pixel(liquidMap_, texel, liquid);
            write_float_pixel(liquidOptics_, texel, optics);
            write_float_pixel(occlusionMap_, texel, occlusion);
        }
    }

    bool covered = false;
    for (std::size_t y = height; y-- > 0;) {
        for (std::size_t x = width; x-- > 0;) {
            auto const index = y * width + x;
            auto& sample = waterSamples_[index];
            auto& distance = sample.shoreDistance;
            auto const previous = distance;
            if (x + 1 < width)
                relax(distance, waterSamples_[index + 1].shoreDistance);
            if (y + 1 < height)
                relax(distance, waterSamples_[index + width].shoreDistance);
            if (distance != previous)
                write_float_channel(liquidMap_, index, 3, static_cast<float>(distance));

            // A run already reached from its open top needs no further lookup.
            // A partial lower tile leaves an air gap, even for the same liquid.
            if (!sample.opted || sample.reach == WaterReach::Open)
                continue;
            if (distance == 0 || (sample.drawLevel == 1.0f && y + 1 < height &&
                                  waterSamples_[index + width].liquidId == sample.liquidId)) {
                covered = true;
                continue;
            }
            Vec2I const top = origin + Vec2I(static_cast<int>(x), static_cast<int>(y));
            auto surface =
                surface_liquid_column_surface(top, sample.liquidId,
                                              resources_.layers.liquidDrawLevels, lookup);
            // A partial film (e.g. rain on tar) has an exposed surface of its
            // own. Carry its mirror down the pool only across a wet contact.
            // Full layers, suspended droplets and solid caps stay separate.
            float film = 0.0f;
            float const levelY = surface.wetTop - static_cast<float>(origin.y());
            if (surface.exposure != SurfaceLiquidExposure::Open) {
                auto const* above = y + 1 < height ? &waterSamples_[index + width] : nullptr;
                if (!above || above->reach != WaterReach::Open || above->drawLevel == 1.0f) {
                    // The snapshot can extend farther up than the effect map.
                    sample.levelY = levelY;
                    covered = true;
                    continue;
                }
                // A droplet separated by air leaves the original mirror intact.
                if (sample.drawLevel == 1.0f)
                    film = above->drawLevel;
            }
            float const surfaceY = levelY + film;
            bool reflective =
                !hasSurfaceReflection_ && surfaceY > visible.y_min() &&
                surfaceY < visible.y_max() &&
                resources_.liquids[sample.liquidId].surfaceOptics->reflectivity > 0.0f;
            for (auto member = index;; member -= width) {
                waterSamples_[member].reach = WaterReach::Open;
                waterSamples_[member].levelY = levelY;
                write_float_channel(liquidMap_, member, 1, surfaceY);
                // Full rectangles never use the positive droplet flag. Negative
                // alpha separates the film thickness from the pool's absorption.
                if (film > 0.0f)
                    write_float_channel(occlusionMap_, member, 3, -film);
                if (reflective) {
                    Vec2I const texel(static_cast<int>(x), static_cast<int>(member / width));
                    auto const bounds = water_bounds_(texel, width);
                    if (visible.intersects(bounds, false) &&
                        2.0f * surfaceY - bounds.y_max() < visible.y_max()) {
                        hasSurfaceReflection_ = true;
                        reflective = false;
                    }
                }
                if (member < width)
                    break;
                auto const& below = waterSamples_[member - width];
                if (below.liquidId != sample.liquidId || below.drawLevel < 1.0f ||
                    below.shoreDistance == 0)
                    break;
            }
        }
    }
    if (covered)
        fill_covered_water_(width);
}

void TilePainter::fill_covered_water_(std::size_t width) {
    // G >= 0 is an actual reflecting surface. G = -1 - height carries
    // absorption only; -1 remains the empty texel. Heights are map-relative.
    auto& cells = waterSamples_;
    auto& queue = waterFrontier_;
    queue.clear();
    auto isolated = [&](std::size_t i) {
        auto const& cell = cells[i];
        return cell.shoreDistance == 0 ||
               (cell.drawLevel < 1.0f && i >= width && cells[i - width].allowsDropletAbove);
    };
    auto neighbors = [&](std::size_t i, auto visit) {
        if (isolated(i))
            return;
        auto connect = [&](std::size_t j) {
            if (cells[j].liquidId == cells[i].liquidId && !isolated(j))
                visit(j);
        };
        auto x = i % width;
        if (x != 0)
            connect(i - 1);
        if (x + 1 < width)
            connect(i + 1);
        if (i >= width && cells[i - width].drawLevel == 1.0f)
            connect(i - width);
        if (i + width < cells.size() && cells[i].drawLevel == 1.0f)
            connect(i + width);
    };
    auto enqueue = [&](std::size_t i) {
        cells[i].reach = WaterReach::Covered;
        queue.push_back(i);
    };
    // Seed only the covered fringe, not the entire ocean. Expanding all
    // fronts together selects the nearest reachable open column in tile steps.
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (!cells[i].opted || cells[i].reach != WaterReach::Pending)
            continue;
        neighbors(i, [&](std::size_t j) {
            if (cells[j].reach == WaterReach::Open && cells[i].reach == WaterReach::Pending) {
                cells[i].levelY = cells[j].levelY;
                enqueue(i);
            }
        });
    }
    auto expand = [&](bool fromOpen) {
        float top = 0.0f;
        for (std::size_t head = 0; head < queue.size(); ++head) {
            auto i = queue[head];
            auto const& cell = cells[i];
            if (fromOpen)
                write_float_channel(liquidMap_, i, 1, -1.0f - cell.levelY);
            else {
                auto const row = i / width;
                top = std::max({top, cell.levelY, static_cast<float>(row) + cell.drawLevel});
            }
            neighbors(i, [&](std::size_t j) {
                if (cells[j].reach == WaterReach::Pending) {
                    if (fromOpen)
                        cells[j].levelY = cell.levelY;
                    enqueue(j);
                }
            });
        }
        return top;
    };
    expand(true);

    // A wholly enclosed or snapshot-clipped pool has no reflection source.
    // Use its highest observed wet point, not the distance to the nearest wall.
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (!cells[i].opted || cells[i].reach != WaterReach::Pending)
            continue;
        queue.clear();
        enqueue(i);
        float const top = expand(false);
        for (auto j : queue)
            write_float_channel(liquidMap_, j, 1, -1.0f - top);
    }
}

std::expected<void, StarException> TilePainter::bind_material_maps(bool opticalMaps) {
    if (opticalMaps) {
        auto const& background = surfaceMaterialsValid_ ? materialBackground_ : emptyMaterialMap_;
        auto const& response = surfaceMaterialsValid_ ? materialResponse_ : emptyResponseMap_;
        if (auto bound = renderer_->set_effect_texture("materialBackground", background); !bound)
            return bound;
        if (auto bound = renderer_->set_effect_texture("materialResponse", response); !bound)
            return bound;
    }
    // Foreground also encodes occupancy for indirect light and shadow edges.
    auto const& foreground = surfaceMaterialsValid_ ? materialForeground_ : emptyMaterialMap_;
    if (auto bound = renderer_->set_effect_texture("materialForeground", foreground); !bound)
        return bound;
    return bind_surface_geometry_();
}

std::expected<void, StarException> TilePainter::bind_water_maps() {
    Image const& liquid = hasSurfaceWater_ ? liquidMap_ : emptyLiquidMap_;
    Image const& optics = hasSurfaceWater_ ? liquidOptics_ : emptyOpticsMap_;
    Image const& occlusion = hasSurfaceWater_ ? occlusionMap_ : emptyOcclusionMap_;

    if (auto bound = renderer_->set_effect_texture("liquidMap", liquid); !bound)
        return bound;
    if (auto bound = renderer_->set_effect_texture("liquidOptics", optics); !bound)
        return bound;
    if (auto bound = renderer_->set_effect_texture("occlusionMap", occlusion); !bound)
        return bound;
    return bind_surface_geometry_();
}

std::expected<void, StarException> TilePainter::bind_surface_geometry_() {
    if (auto set = renderer_->set_effect_parameter("surfaceMapOrigin", Vec2F(surfaceRegionOrigin_));
        !set)
        return set;
    if (auto set = renderer_->set_effect_parameter("surfaceMapOffset", surfaceMapOffset_); !set)
        return set;
    if (auto set = renderer_->set_effect_parameter("surfaceMapScale", surfaceMapScale_); !set)
        return set;
    return renderer_->set_effect_parameter("surfaceWorldWidth", surfaceWorldWidth_);
}

std::expected<void, StarException> TilePainter::bind_submerged_receiver_maps() {
    if (auto set = renderer_->set_effect_parameter("surfaceWaterEnabled", hasSurfaceWater_); !set)
        return set;
    if (!hasSurfaceWater_)
        return {};
    if (auto bound = renderer_->set_effect_texture("liquidMap", liquidMap_); !bound)
        return bound;
    return renderer_->set_effect_texture("occlusionMap", occlusionMap_);
}

RectF TilePainter::terrain_changes() const {
    if (changedTerrain_.is_null())
        return RectF::null();
    auto pixel = [&](Vec2I tile) {
        return surfaceMapOffset_ + Vec2F(tile).piecewise_multiply(surfaceMapScale_);
    };
    return {pixel(changedTerrain_.min()), pixel(changedTerrain_.max() + Vec2I::filled(1))};
}

void TilePainter::update_shadow_grid_(std::span<RectF const> casterBounds) {
    auto const size = materialForeground_.size();
    auto const stride = std::size_t(size.x()) * 4;
    // The red plane belongs to the building snapshot. Do not decode the
    // floating-point material map again just because a sprite or lamp moved.
    if (shadowTerrainDirty_) {
        shadowGrid_.reset(size, PixelFormat::RGBA32);
        auto pixels = shadowGrid_.span();
        auto material = materialForeground_.span();
        // A terrain change rebuilds both prefix bytes below. Emit whole
        // independent RGBA lanes here instead of two strided byte stores.
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            float code;
            std::memcpy(&code, material.data() + (i + 3) * sizeof(float), sizeof(float));
            std::array<std::uint8_t, 4> cell{};
            cell[0] = code < -1.0f || code >= 2.0f ? 255 : 0;
            std::memcpy(pixels.data() + i, cell.data(), cell.size());
        }
        shadowCasterCells_.clear();
    }
    auto pixels = shadowGrid_.span();
    auto const extent = RectF::with_size({}, Vec2F(size));
    auto toCell = [&](Vec2F pixel) {
        return (pixel - surfaceMapOffset_).piecewise_divide(surfaceMapScale_);
    };
    std::size_t firstRow = shadowTerrainDirty_ ? 0 : size.y();
    shadowTerrainDirty_ = false;

    // Compare the actual tile footprints, not sprite positions. Animation
    // inside a footprint still repaints the full-resolution alpha mask.
    std::size_t count = 0;
    auto mark = [&](RectI const& cells, std::uint8_t value) {
        for (int y = cells.min().y(); y < cells.max().y(); ++y)
            for (int x = cells.min().x(); x < cells.max().x(); ++x)
                pixels[y * stride + std::size_t(x) * 4 + 1] = value;
    };
    for (auto const& bounds : casterBounds) {
        auto const area = bounds.padded(1.0f);
        auto const clipped = RectF(toCell(area.min()), toCell(area.max())).limited(extent);
        if (clipped.is_empty())
            continue;
        auto const cells = RectI::integral(clipped);
        if (count == shadowCasterCells_.size()) {
            shadowCasterCells_.push_back(cells);
            firstRow = std::min(firstRow, std::size_t(cells.min().y()));
        } else if (auto& old = shadowCasterCells_[count]; old != cells) {
            mark(old, 0);
            firstRow = std::min(firstRow, std::size_t(std::min(old.min().y(), cells.min().y())));
            old = cells;
        }
        ++count;
    }
    for (auto const& removed : std::span(shadowCasterCells_).subspan(count)) {
        mark(removed, 0);
        firstRow = std::min(firstRow, std::size_t(removed.min().y()));
    }
    shadowCasterCells_.resize(count);
    if (firstRow == size.y())
        return;
    // Restore overlaps after clearing all old footprints, including stationary
    // casters that shared a tile with a departing one.
    for (auto const& cells : shadowCasterCells_)
        mark(cells, 255);

    // B/A are inclusive occupancy prefixes. Rows above the earliest change
    // are still valid, including the seed row for this scan.
    for (auto row = firstRow * stride; row < pixels.size(); row += stride) {
        unsigned occupied = 0;
        for (auto i = row; i < row + stride; i += 4) {
            occupied += pixels[i] != 0 || pixels[i + 1] != 0;
            auto sum = occupied;
            if (row)
                sum += pixels[i - stride + 2] + (pixels[i - stride + 3] << 8);
            pixels[i + 2] = static_cast<std::uint8_t>(sum);
            pixels[i + 3] = static_cast<std::uint8_t>(sum >> 8);
        }
    }
}

std::expected<void, StarException>
TilePainter::bind_terrain_pass(bool bounce, std::span<RectF const> casterBounds) {
    bool const grid = !casterBounds.empty();
    if (grid)
        update_shadow_grid_(casterBounds);
    if (!bounce) {
        if (auto result = renderer_->set_effect_parameter("shadowGridEnabled", grid); !result)
            return result;
    }
    if (auto result = renderer_->set_effect_texture("materialForeground",
                                                    grid ? shadowGrid_ : materialForeground_);
        !result)
        return result;
    if (bounce) {
        if (auto result = renderer_->set_effect_texture("materialResponse", materialResponse_);
            !result)
            return result;
    } else {
        if (auto result = renderer_->set_effect_parameter("surfaceMapOffset", surfaceMapOffset_);
            !result)
            return result;
        if (auto result = renderer_->set_effect_parameter("surfaceMapScale", surfaceMapScale_);
            !result)
            return result;
    }
    if (auto result = renderer_->set_effect_parameter("surfaceWorldWidth", surfaceWorldWidth_);
        !result)
        return result;
    return bind_surface_lights();
}

std::expected<void, StarException> TilePainter::bind_surface_lights() {
    if (auto set = renderer_->set_effect_parameter("waterEmitterCount",
                                                   static_cast<int>(surfaceEmitterCount_));
        !set)
        return set;
    if (surfaceEmitterCount_ != 0)
        return renderer_->set_effect_texture("waterEmitters", surfaceEmitters_);
    return {};
}

bool TilePainter::has_surface_water() const {
    return hasSurfaceWater_;
}

std::expected<void, StarException> TilePainter::setup(WorldCamera const& camera,
                                                      WorldRenderData const& renderData) {
    auto binding = root_.content().pin();
    auto const& content = binding.snapshot();
    if (resources_.publication == content.publication())
        return setup_chunks_(camera, renderData);

    // Chunk hashes cover tile bytes, not their generation's profiles or textures.
    // Keep the old providers as well as the pending buffers until setup succeeds.
    auto next = load_resources_(content);
    if (!next)
        return std::unexpected(std::move(next.error()));
    std::swap(resources_, *next);
    reset_caches_();
    if (auto staged = setup_chunks_(camera, renderData); !staged) {
        resources_ = std::move(*next);
        reset_caches_();
        return staged;
    }
    invalidate_maps_();
    return {};
}

namespace {

// Called only for chunk ranges already validated by chunk_hashes_. Store the
// union of their halos once. Missing tiles use a constant default, so matching
// the coordinates of present runs also matches all clipped edges. As in the
// point sampler, only the first stored period contains predictions/previews.
template <typename Visit>
bool visit_visible_columns(RectI const& chunks, WorldRenderData const& data, Visit&& visit) {
    constexpr int SIZE = TilePainter::RENDER_CHUNK_SIZE;
    constexpr int HALO = MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE;
    auto const first = chunks.min() * SIZE - Vec2I::filled(HALO);
    auto const end = chunks.max() * SIZE + Vec2I::filled(HALO);
    auto const& tiles = data.tiles;
    auto const minY = data.tileMinPosition.y();
    auto const y = std::max(first.y(), minY);
    auto const offset = std::int64_t{y} - minY;
    if (y >= end.y() || !std::cmp_less(offset, tiles.extent(1)))
        return true;
    auto const height = std::min(static_cast<std::size_t>(std::int64_t{end.y()} - y),
                                 tiles.extent(1) - static_cast<std::size_t>(offset));
    auto const period = data.geometry.width();
    auto column = std::int64_t{data.geometry.pdiff(first.x(), data.tileMinPosition.x())};
    auto const storage = tiles.elements();
    for (int x = first.x(); x < end.x(); ++x) {
        if (period && std::int64_t{x} - first.x() >= period)
            break;
        if (column >= 0 && std::cmp_less(column, tiles.extent(0))) {
            auto const start = static_cast<std::size_t>(column) * tiles.extent(1) +
                               static_cast<std::size_t>(offset);
            if (!visit(Vec2I{x, y}, storage.subspan(start, height)))
                return false;
        }
        ++column;
        if (period && column == period)
            column = 0;
    }
    return true;
}

}  // namespace

bool TilePainter::VisibleChunks::matches(RectI const& chunks, WorldRenderData const& data) const {
    if (!range || *range != chunks || worldWidth != data.geometry.width())
        return false;
    std::size_t index = 0;
    std::size_t offset = 0;
    auto compare = [&](Vec2I position, std::span<RenderTile const> column) {
        if (index == columns.size() || columns[index++] != std::pair{position, column.size()})
            return false;
        auto const same =
            std::memcmp(tiles.data() + offset, column.data(), column.size_bytes()) == 0;
        offset += column.size();
        return same;
    };
    return visit_visible_columns(chunks, data, compare) && index == columns.size();
}

void TilePainter::VisibleChunks::capture(RectI const& chunks, WorldRenderData const& data) {
    range = chunks;
    worldWidth = data.geometry.width();
    columns.clear();
    tiles.clear();
    auto const width = std::min(data.tiles.extent(0),
                                static_cast<std::size_t>(chunks.width()) * RENDER_CHUNK_SIZE +
                                    2uz * MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE);
    auto const maxColumns = worldWidth ? std::min<std::size_t>(width, worldWidth) : width;
    columns.reserve(maxColumns);
    visit_visible_columns(chunks, data, [&](Vec2I position, std::span<RenderTile const> column) {
        if (columns.empty())
            tiles.reserve(maxColumns * column.size());
        columns.emplace_back(position, column.size());
        tiles.insert(tiles.end(), column.begin(), column.end());
        return true;
    });
}

std::expected<void, StarException> TilePainter::setup_chunks_(WorldCamera const& camera,
                                                              WorldRenderData const& renderData) {
    // Include pieces such as grass that extend a tile beyond a chunk boundary.
    auto const chunkRange =
        RectI::integral(RectF(camera.world_tile_rect().padded(1)).scaled(1.0f / RENDER_CHUNK_SIZE));

    auto const now = std::chrono::steady_clock::now();
    auto const refreshInterval = resources_.chunkTimeout / 2;
    auto const age =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - visible_.refreshedAt);
    bool const unchanged = visible_.matches(chunkRange, renderData);
    if (unchanged && age < refreshInterval) {
        framePrepared_ = true;
        return {};
    }

    // Stage after the last successful window. Submissions borrow buffers
    // inside the chunks, not the list elements that may move.
    auto const previous = pendingTerrainChunks_.size();
    auto const previousOffset = std::ssize(pendingTerrainChunks_);
    auto const count = static_cast<std::size_t>(chunkRange.volume());
    auto const capacity = previous + count;
    pendingTerrainChunks_.reserve(capacity);
    pendingLiquidChunks_.reserve(capacity);
    auto clearTextures = make_scope_exit([&] { setupTextures_.clear(); });
    auto rollback = make_scope_exit([&] {
        pendingTerrainChunks_.resize(previous);
        pendingLiquidChunks_.resize(previous);
    });
    // Only hash the immutable tile snapshot on helpers. Cache accesses and
    // translucent submissions retain their original x-major order on the owner.
    constexpr std::size_t HASH_GRAIN = 16;
    auto const batches = root_.simulation_batches();
    bool const parallel = batches.parallel(count, HASH_GRAIN);
    if (parallel) {
        preparedHashes_.resize(count);
        auto const height = static_cast<std::size_t>(chunkRange.height());
        auto compute = [&renderData, hashes = std::span(preparedHashes_), height,
                        first =
                            chunkRange.min()](std::size_t begin, std::size_t end,
                                              std::size_t) -> std::expected<void, StarException> {
            for (auto i = begin; i < end; ++i) {
                auto index =
                    first + Vec2I(static_cast<int>(i / height), static_cast<int>(i % height));
                auto result = chunk_hashes_(renderData, index);
                if (!result)
                    return std::unexpected(std::move(result.error()));
                hashes[i] = *result;
            }
            return {};
        };
        if (auto done = batches.run(count, HASH_GRAIN, compute); !done)
            return done;
    }
    std::size_t cursor = 0;
    for (int x = chunkRange.x_min(); x < chunkRange.x_max(); ++x) {
        for (int y = chunkRange.y_min(); y < chunkRange.y_max(); ++y) {
            Vec2I const index{x, y};
            auto hashes = parallel
                              ? std::expected<ChunkHashes, StarException>(preparedHashes_[cursor++])
                              : chunk_hashes_(renderData, index);
            if (!hashes)
                return std::unexpected(std::move(hashes.error()));
            auto terrain = get_terrain_chunk_(renderData, index, hashes->first);
            if (!terrain)
                return std::unexpected(std::move(terrain.error()));
            auto liquid = get_liquid_chunk_(renderData, index, hashes->second);
            if (!liquid)
                return std::unexpected(std::move(liquid.error()));
            pendingTerrainChunks_.push_back(std::move(*terrain));
            pendingLiquidChunks_.push_back(std::move(*liquid));
        }
    }
    rollback.release();
    auto changed = [&](auto const& chunks) {
        return previous != count || !std::equal(chunks.begin(), chunks.begin() + previousOffset,
                                                chunks.begin() + previousOffset);
    };
    // In particular, changing liquid levels need not invalidate terrain order.
    if (changed(pendingTerrainChunks_)) {
        for (auto& order : terrainOrders_)
            order.clear();
    }
    if (changed(pendingLiquidChunks_)) {
        liquidOrder_.clear();
        for (std::size_t i = previous; i < capacity; ++i)
            for (auto const& [id, buffer] : *pendingLiquidChunks_[i])
                liquidOrder_.push_back(std::cref(buffer));
    }
    if (previous) {
        pendingTerrainChunks_.erase(pendingTerrainChunks_.begin(),
                                    pendingTerrainChunks_.begin() + previousOffset);
        pendingLiquidChunks_.erase(pendingLiquidChunks_.begin(),
                                   pendingLiquidChunks_.begin() + previousOffset);
    }

    // Periodically take the normal TTL-refreshing path even in a static
    // scene. Expiration and budget eviction during cleanup still win.
    visible_.refreshedAt = now;
    if (!unchanged && refreshInterval.count() > 0)
        visible_.capture(chunkRange, renderData);
    framePrepared_ = true;
    return {};
}

void TilePainter::discard_visible_chunks_() {
    visible_.range.reset();
    for (auto& order : terrainOrders_)
        order.clear();
    liquidOrder_.clear();
    pendingTerrainChunks_.clear();
    pendingLiquidChunks_.clear();
}

Mat3F TilePainter::tile_transformation(WorldCamera const& camera) {
    auto const screenMin = camera.world_screen_rect().min();
    auto const tileMin = screenMin.floor();
    float const scale = TILE_PIXELS * camera.pixel_ratio();
    // Translate to the tile origin, scale, then apply the sub-tile screen offset.
    auto const offset = (tileMin - screenMin) * scale;
    auto const translation = -tileMin * scale + offset;
    return Mat3F(scale, 0, translation.x(), 0, scale, translation.y(), 0, 0, 1);
}

std::expected<void, StarException> TilePainter::render_background(Mat3F const& transformation) {
    return render_terrain_layer_(transformation, TerrainLayer::Background);
}

std::expected<void, StarException> TilePainter::render_midground(Mat3F const& transformation) {
    return render_terrain_layer_(transformation, TerrainLayer::Midground);
}

std::expected<void, StarException> TilePainter::render_liquid(Mat3F const& transformation) {
    if (auto layer = renderer_->set_effect_parameter("materialLayer", 0); !layer)
        return layer;
    if (framePrepared_) {
        for (auto const& buffer : liquidOrder_)
            if (auto rendered = renderer_->render_buffer(buffer.get(), transformation); !rendered)
                return rendered;
    }

    return renderer_->flush();
}

std::expected<void, StarException> TilePainter::render_foreground(Mat3F const& transformation) {
    return render_terrain_layer_(transformation, TerrainLayer::Foreground);
}

void TilePainter::cleanup() {
    framePrepared_ = false;
    auto const terrainCount = terrainChunkCache_.size();
    auto const liquidCount = liquidChunkCache_.size();

    auto allowance = textureUsage_.allowance(root_.resource_budget());
    if (textureUsage_.bytes() > allowance) {
        // Expire material uploads oldest first. Cached geometry has separate
        // pins to these same textures; submitted frames retain their own pins.
        textureCache_.erase_if(
            [&](auto const&, auto const&) { return textureUsage_.bytes() > allowance; });
        terrainChunkCache_.clear();
    }
    textureCache_.cleanup();
    textureUsage_.publish();
    terrainChunkCache_.cleanup();
    liquidChunkCache_.cleanup();
    // The TTL stores are the only long-lived owners. Conservatively drop
    // all borrowed orders and pins on any eviction, including budget trim.
    if (!visible_.range || terrainCount != terrainChunkCache_.size() ||
        liquidCount != liquidChunkCache_.size())
        discard_visible_chunks_();
}

std::size_t TilePainter::TextureKeyHash::operator()(TextureKey const& key) const {
    if (std::holds_alternative<MaterialPieceTextureKey>(key))
        return hash_of(static_cast<std::uint8_t>(key.index()),
                       std::get<MaterialPieceTextureKey>(key));
    else
        return hash_of(static_cast<std::uint8_t>(key.index()), std::get<AssetTextureKey>(key));
}

std::expected<std::pair<TilePainter::ChunkHash, TilePainter::ChunkHash>, StarException>
TilePainter::chunk_hashes_(WorldRenderData const& renderData, Vec2I chunkIndex) {
    constexpr int CHUNK_SIZE = RENDER_CHUNK_SIZE;
    constexpr int HALO = MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE;
    constexpr int MIN_CHUNK = (std::numeric_limits<int>::min() + HALO) / CHUNK_SIZE;
    constexpr int MAX_CHUNK = (std::numeric_limits<int>::max() - HALO - CHUNK_SIZE) / CHUNK_SIZE;
    if (chunkIndex.x() < MIN_CHUNK || chunkIndex.x() > MAX_CHUNK || chunkIndex.y() < MIN_CHUNK ||
        chunkIndex.y() > MAX_CHUNK)
        return std::unexpected(StarException("Tile painter chunk halo exceeds coordinate range"));

    constexpr std::size_t TERRAIN_BYTES = offsetof(RenderTile, liquidId);
    constexpr int WIDTH = CHUNK_SIZE + 2 * HALO;
    // Every byte is overwritten by writeColumn, including the clipped halo.
    std::array<char, std::size_t(WIDTH) * WIDTH * TERRAIN_BYTES> terrain;
    std::array<char, CHUNK_SIZE * LIQUID_COLUMN_BYTES> liquidBytes;
    auto terrainBuffer = std::span<char>(terrain);
    auto liquidBuffer = std::span<char>(liquidBytes);
    static_assert(HALO >= 1);
    auto const origin = chunkIndex * CHUNK_SIZE - Vec2I::filled(HALO);
    auto writeColumn = [&](int x, auto const& tileAt) {
        auto writeTerrain = [&](int y) -> RenderTile const& {
            auto const& tile = tileAt(y);
            std::memcpy(terrainBuffer.data() + (x * WIDTH + y) * TERRAIN_BYTES, &tile,
                        TERRAIN_BYTES);
            return tile;
        };
        if (x < HALO || x >= HALO + CHUNK_SIZE) {
            for (int y = 0; y < WIDTH; ++y)
                writeTerrain(y);
            return;
        }

        // Sample each tile once. Only the row below contributes an extra liquid level;
        // the top row's foreground cannot affect a liquid in this chunk.
        for (int y = 0; y < HALO - 1; ++y)
            writeTerrain(y);
        auto liquid = liquidBuffer.subspan((x - HALO) * LIQUID_COLUMN_BYTES, LIQUID_COLUMN_BYTES);
        auto const& bottom = writeTerrain(HALO - 1);
        liquid[0] = static_cast<char>(bottom.liquidLevel);
        bool emptyBelow = bottom.foreground == EMPTY_MATERIAL_ID;
        for (int y = 0; y < CHUNK_SIZE; ++y) {
            auto const& tile = writeTerrain(HALO + y);
            auto const slot = 1 + y * (LIQUID_BYTES + 1);
            std::memcpy(liquid.data() + slot, &tile.liquidId, LIQUID_BYTES);
            liquid[slot + LIQUID_BYTES] = emptyBelow;
            emptyBelow = tile.foreground == EMPTY_MATERIAL_ID;
        }
        for (int y = HALO + CHUNK_SIZE; y < WIDTH; ++y)
            writeTerrain(y);
    };

    auto const& tiles = renderData.tiles;
    auto const period = renderData.geometry.width();
    auto const x0 =
        std::int64_t{renderData.geometry.pdiff(origin.x(), renderData.tileMinPosition.x())};
    auto const y0 = std::int64_t{origin.y()} - renderData.tileMinPosition.y();
    // Full columns need neither clipping nor wrapping. Keep the fixed-size inner
    // loop visible to the compiler; this is also the all-cache-hit frame path.
    if (x0 >= 0 && y0 >= 0 && std::cmp_less_equal(x0 + WIDTH, tiles.extent(0)) &&
        std::cmp_less_equal(y0 + WIDTH, tiles.extent(1)) && (!period || x0 + WIDTH <= period)) {
        auto storage = tiles.elements();
        for (int x = 0; x < WIDTH; ++x) {
            auto column = storage.subspan(static_cast<std::size_t>(x0 + x) * tiles.extent(1) +
                                              static_cast<std::size_t>(y0),
                                          WIDTH);
            writeColumn(x, [&](int y) -> RenderTile const& { return column[y]; });
        }
    } else {
        // A slot always describes the same world coordinate, even across a seam
        // or where the snapshot has no tile. Use the renderer's point sampler.
        for (int x = 0; x < WIDTH; ++x)
            writeColumn(x, [&](int y) -> RenderTile const& {
                return get_render_tile_(renderData, origin + Vec2I{x, y});
            });
    }
    return std::pair{xx_hash3(terrainBuffer), xx_hash3(liquidBuffer)};
}

std::expected<void, StarException> TilePainter::render_terrain_layer_(Mat3F const& transformation,
                                                                      TerrainLayer terrainLayer) {
    // Midground shares foreground tile optics but uses a separate shader flag.
    bool const midground = terrainLayer == TerrainLayer::Midground;
    int const layer = terrainLayer == TerrainLayer::Background ? 1 : 2;
    auto result = renderer_->set_effect_parameter("materialLayer", layer);
    if (!result)
        return result;
    if (midground)
        result = renderer_->set_effect_parameter("materialMidground", true);
    if (result)
        result = render_terrain_chunks_(transformation, terrainLayer);

    // Attempt both resets even after a failure, preserving the first error.
    if (midground) {
        auto reset = renderer_->set_effect_parameter("materialMidground", false);
        if (result && !reset)
            result = std::move(reset);
    }
    auto reset = renderer_->set_effect_parameter("materialLayer", 0);
    if (!result)
        return result;
    return reset;
}

std::expected<void, StarException> TilePainter::render_terrain_chunks_(Mat3F const& transformation,
                                                                       TerrainLayer terrainLayer) {
    if (!framePrepared_)
        return renderer_->flush();
    auto& order = terrainOrders_[static_cast<std::size_t>(terrainLayer)];
    if (!order.ready) {
        for (std::size_t i = 0; i < pendingTerrainChunks_.size(); ++i) {
            auto const& layer = (*pendingTerrainChunks_[i])[static_cast<std::size_t>(terrainLayer)];
            for (auto const& [z, buffer] : layer)
                order.entries.push_back({z, i, std::cref(buffer)});
        }
        std::ranges::sort(order.entries, [](auto const& a, auto const& b) {
            return std::tie(a.z, a.chunkOrder) < std::tie(b.z, b.chunkOrder);
        });
        order.ready = true;
    }
    for (auto const& entry : order.entries) {
        if (auto rendered = renderer_->render_buffer(entry.buffer.get(), transformation); !rendered)
            return rendered;
    }
    return renderer_->flush();
}

namespace {

RectI chunk_tile_range(Vec2I chunkIndex) {
    constexpr int SIZE = TilePainter::RENDER_CHUNK_SIZE;
    return RectI::with_size(chunkIndex * SIZE, Vec2I::filled(SIZE));
}

void append_tile_quad(List<RenderPrimitive>& quads, TexturePtr const& texture, RectF const& world,
                      RectF const& uv, Vec4B const& color) {
    quads.emplace_back(std::in_place_type<RenderQuad>, texture, world.min(), uv.min(),
                       Vec2F(world.x_max(), world.y_min()), Vec2F(uv.x_max(), uv.y_min()),
                       world.max(), uv.max(), Vec2F(world.x_min(), world.y_max()),
                       Vec2F(uv.x_min(), uv.y_max()), color, 1.0f);
}

std::expected<std::shared_ptr<RenderBuffer>, StarException>
make_tile_buffer(Renderer& renderer, List<RenderPrimitive>& quads) {
    auto buffer = renderer.create_render_buffer();
    if (!buffer)
        return buffer;
    if (auto populated = (*buffer)->set(quads); !populated)
        return std::unexpected(std::move(populated.error()));
    return buffer;
}

}  // namespace

std::expected<std::shared_ptr<TilePainter::TerrainChunk const>, StarException>
TilePainter::get_terrain_chunk_(WorldRenderData const& renderData, Vec2I chunkIndex,
                                ChunkHash hash) {
    // Material and mod variants use wrapped X, independently of the tile hash.
    TerrainChunkKey const chunkKey{chunkIndex, hash, renderData.geometry.width()};
    auto cached = terrainChunkCache_.get(chunkKey, [&](auto const&) {
        return build_terrain_chunk_(renderData, chunkIndex);
    });
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    return cached->get();
}

std::expected<std::shared_ptr<TilePainter::LiquidChunk const>, StarException>
TilePainter::get_liquid_chunk_(WorldRenderData const& renderData, Vec2I chunkIndex,
                               ChunkHash hash) {
    auto cached = liquidChunkCache_.get(std::pair{chunkIndex, hash}, [&](auto const&) {
        return build_liquid_chunk_(renderData, chunkIndex);
    });
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    return cached->get();
}

std::expected<std::shared_ptr<TilePainter::TerrainChunk const>, StarException>
TilePainter::build_terrain_chunk_(WorldRenderData const& renderData, Vec2I chunkIndex) {
    TerrainBuild build{renderData, *resources_.assets, *resources_.materials};
    auto const range = chunk_tile_range(chunkIndex);
    for (int x = range.x_min(); x < range.x_max(); ++x) {
        int const wrappedX = renderData.geometry.xwrap(x);
        for (int y = range.y_min(); y < range.y_max(); ++y) {
            Vec2I const pos{x, y};
            auto const& tile = get_render_tile_(renderData, pos);
            auto front =
                produce_terrain_primitives_(build, TileLayer::Foreground, tile, pos, wrappedX);
            if (!front)
                return std::unexpected(std::move(front.error()));
            if (*front)
                continue;
            if (auto background =
                    produce_terrain_primitives_(build, TileLayer::Background, tile, pos, wrappedX);
                !background)
                return std::unexpected(std::move(background.error()));
        }
    }

    auto chunk = std::make_shared<TerrainChunk>();
    for (std::size_t i = 0; i < build.layers.size(); ++i) {
        auto& buffers = (*chunk)[i];
        buffers.reserve(build.layers[i].size());
        for (auto&& [zLevel, quads] : build.layers[i]) {
            auto buffer = make_tile_buffer(*renderer_, quads);
            if (!buffer)
                return std::unexpected(std::move(buffer.error()));
            buffers.emplace_back(zLevel, std::move(*buffer));
        }
    }
    return chunk;
}

std::expected<std::shared_ptr<TilePainter::LiquidChunk const>, StarException>
TilePainter::build_liquid_chunk_(WorldRenderData const& renderData, Vec2I chunkIndex) {
    // A single liquid needs no temporary hash table. On the first mixed tile,
    // insert both IDs in encounter order to retain the table's submission order.
    List<RenderPrimitive> single;
    LiquidId singleId{};
    HashMap<LiquidId, List<RenderPrimitive>> primitives;
    auto batch = [&](LiquidId id) -> List<RenderPrimitive>& {
        if (primitives.empty()) {
            if (single.empty())
                singleId = id;
            if (id == singleId)
                return single;
            primitives[singleId] = std::move(single);
        }
        return primitives[id];
    };
    auto const range = chunk_tile_range(chunkIndex);
    for (int x = range.x_min(); x < range.x_max(); ++x) {
        auto bottom = std::cref(get_render_tile_(renderData, {x, range.y_min() - 1}));
        for (int y = range.y_min(); y < range.y_max(); ++y) {
            Vec2I const pos{x, y};
            auto const& tile = get_render_tile_(renderData, pos);
            auto const geometry = surface_liquid_geometry(tile, bottom.get(), pos,
                                                          resources_.layers.liquidDrawLevels);
            bottom = std::cref(tile);
            if (geometry.drawLevel <= 0.0f)
                continue;
            auto liquid = resources_.liquids.at(tile.liquidId);
            if (!liquid)
                return std::unexpected(std::move(liquid.error()));
            append_tile_quad(batch(tile.liquidId), liquid->get().texture, geometry.rect,
                             geometry.rect.scaled(TILE_PIXELS), liquid->get().color);
        }
    }

    auto chunk = std::make_shared<LiquidChunk>();
    auto submit = [&](LiquidId id,
                      List<RenderPrimitive>& quads) -> std::expected<void, StarException> {
        auto buffer = make_tile_buffer(*renderer_, quads);
        if (!buffer)
            return std::unexpected(std::move(buffer.error()));
        chunk->set(id, std::move(*buffer));
        return {};
    };
    if (primitives.empty() && !single.empty()) {
        if (auto result = submit(singleId, single); !result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto&& [id, quads] : primitives) {
        if (auto result = submit(id, quads); !result)
            return std::unexpected(std::move(result.error()));
    }
    return chunk;
}

std::expected<std::shared_ptr<TilePainter::TileTexture>, StarException>
TilePainter::setup_texture_(std::shared_ptr<Image const> const& image) {
    auto cached = setupTextures_.find(image);
    if (cached != setupTextures_.end()) {
        textureUsage_.hit();
        return cached->second;
    }
    textureUsage_.miss();
    auto texture = textureGroup_->create_immutable(image);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    auto entry = std::make_shared<TileTexture>(textureUsage_, std::move(*texture),
                                               texture_payload_bytes(*image));
    setupTextures_.insert(image, entry);
    return entry;
}

std::expected<bool, StarException>
TilePainter::produce_terrain_primitives_(TerrainBuild& build, TileLayer tileLayer,
                                         RenderTile const& tile, Vec2I const& pos, int wrappedX) {
    auto const& materialDatabase = build.materialDatabase;
    bool isBackground = tileLayer == TileLayer::Background;
    auto material = isBackground ? tile.background : tile.foreground;
    auto collisionKind = materialDatabase.material_collision_kind(material);
    if (!collisionKind)
        return std::unexpected(std::move(collisionKind.error()));
    bool isBlock = BLOCK_COLLISION_SET.contains(*collisionKind);
    auto terrainLayer = isBackground
                            ? TerrainLayer::Background
                            : (isBlock ? TerrainLayer::Foreground : TerrainLayer::Midground);
    auto& primitives = build.layers[static_cast<std::size_t>(terrainLayer)];

    auto materialHue = isBackground ? tile.backgroundHueShift : tile.foregroundHueShift;
    auto colorVariant = isBackground ? tile.backgroundColorVariant : tile.foregroundColorVariant;
    auto mod = isBackground ? tile.backgroundMod : tile.foregroundMod;
    auto modHue = isBackground ? tile.backgroundModHueShift : tile.foregroundModHueShift;
    auto damageLevel =
        byte_to_float(isBackground ? tile.backgroundDamageLevel : tile.foregroundDamageLevel);
    auto damageType = isBackground ? tile.backgroundDamageType : tile.foregroundDamageType;
    auto const& color = isBackground ? resources_.layers.background : resources_.layers.foreground;
    bool occlude = false;

    auto drawProfile = [&](MaterialRenderProfile const& profile, MaterialId id, MaterialHue hue,
                           std::uint32_t variance,
                           bool isMod) -> std::expected<void, StarException> {
        auto& pieces = build.pieces;
        pieces.clear();
        if (auto matching = match_tile_pieces_(pieces, std::ref(occlude), materialDatabase, profile,
                                               build.renderData, tile, pos, tileLayer, isMod);
            !matching)
            return std::unexpected(std::move(matching.error()));
        if (pieces.empty())
            return {};

        auto selectedColor = profile.world_color_variant(colorVariant);
        // Wrapping an 8-bit color index cannot produce a larger slot.
        auto directiveSlot =
            static_cast<MaterialColorVariant>(profile.color_directive_slot(selectedColor));
        std::optional<std::reference_wrapper<List<RenderPrimitive>>> quads;
        for (auto const& [pieceRef, offset] : pieces) {
            auto const& piece = pieceRef.get();
            auto cached =
                textureCache_
                    .get(MaterialPieceTextureKey(piece.pieceId, id, hue, directiveSlot, isMod),
                         [&](auto const&)
                             -> std::expected<std::shared_ptr<TileTexture>, StarException> {
                             AssetPath path = hue == 0
                                                  ? piece.texture
                                                  : Star::format("{}?hueshift={}", piece.texture,
                                                                 material_hue_to_degrees(hue));
                             if (!profile.colorDirectives.empty())
                                 path.directives += profile.colorDirectives[directiveSlot];
                             auto image = build.assets.image(path);
                             if (!image)
                                 return std::unexpected(std::move(image.error()));
                             return setup_texture_(*image);
                         });
            if (!cached)
                return std::unexpected(std::move(cached.error()));
            // The texture lookup can still fail when a piece has no world rectangle.
            auto rectangle = piece.world_rectangle(variance, selectedColor);
            if (!rectangle)
                continue;
            auto const& textureCoords = rectangle->get();
            auto worldCoords = RectF::with_size(offset / TILE_PIXELS + Vec2F(pos),
                                                textureCoords.size() / TILE_PIXELS);
            if (!quads) {
                auto zLevel = isMod ? mod_z_level_(profile.zLevel, id, hue, selectedColor)
                                    : material_z_level_(profile.zLevel, id, hue, selectedColor);
                quads = std::ref(primitives[zLevel]);
            }
            append_tile_quad(quads->get(), cached->get()->texture, worldCoords, textureCoords,
                             color);
        }
        return {};
    };

    auto materialProfile = materialDatabase.material_render_profile(material);
    if (materialProfile) {
        auto const& profile = materialProfile->get();
        occlude = profile.occludesBehind;
        auto variance = static_random_u32(wrappedX, pos[1], static_cast<int>(terrainLayer), "main");
        if (auto drawn = drawProfile(profile, material, materialHue, variance, false); !drawn)
            return std::unexpected(std::move(drawn.error()));
    }

    if (auto modProfile = materialDatabase.mod_render_profile(mod)) {
        auto variance = static_random_u32(wrappedX, pos[1], static_cast<int>(terrainLayer), "mod");
        if (auto drawn = drawProfile(modProfile->get(), mod, modHue, variance, true); !drawn)
            return std::unexpected(std::move(drawn.error()));
    }

    if (materialProfile && damageLevel > 0 && isBlock) {
        auto crackingImage = materialProfile->get().damage_image(damageLevel, damageType);
        if (!crackingImage)
            return std::unexpected(std::move(crackingImage.error()));

        auto cached =
            textureCache_.get(AssetTextureKey(crackingImage->get().first),
                              [&](auto const&)
                                  -> std::expected<std::shared_ptr<TileTexture>, StarException> {
                                  auto image = build.assets.image(crackingImage->get().first);
                                  if (!image)
                                      return std::unexpected(std::move(image.error()));
                                  return setup_texture_(*image);
                              });
        if (!cached)
            return std::unexpected(std::move(cached.error()));
        auto const& texture = cached->get()->texture;
        RectF textureCoords = RectF::with_size(Vec2F(), Vec2F(texture->size()));
        RectF worldCoords = RectF::with_size(crackingImage->get().second / TILE_PIXELS + Vec2F(pos),
                                             textureCoords.size() / TILE_PIXELS);

        append_tile_quad(primitives[damage_z_level_()], texture, worldCoords, textureCoords, color);
    }

    return occlude;
}

float TilePainter::liquid_draw_level_(float liquidLevel) const {
    return surface_liquid_draw_level(liquidLevel, resources_.layers.liquidDrawLevels);
}

}  // namespace Star
