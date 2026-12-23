import star.json;
import star.json_codec;
import star.json_extra;
import star.ordered_map;
import star.lru_cache;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.game_types;
import star.material_types;
import star.vector;
import star.poly;
import star.id_map;
import star.set;
import star.casting;
import star.interpolation;
import star.bi_map;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.string;
import star.optional;
import star.format;
import star.math_common;
import star.logging;
import star.image;

import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_damage;
import star.inspectable_entity;
import star.plant;
import star.celestial_types;
import star.sky_parameters;
import star.world_template;
import star.plant_database;
import star.biome_placement;
import star.spawn_type_database;
import star.biome;
import star.asset_source;
import star.assets;

import star.configuration;
import star.root;
import star.liquid_types;
import star.dungeon_generator;

import star.terrain_database;
import star.biome_database;
import star.celestial_database;
import star.ambient;

import star.static_random;
import star.algorithm;
namespace Star {

std::expected<std::shared_ptr<WorldTemplate>, StarException>
WorldTemplate::create(Root& root, Vec2U const& size) {
    auto result = std::shared_ptr<WorldTemplate>(new WorldTemplate(root));
    auto initialized = result->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    result->geometry_ = size;
    return result;
}

std::expected<std::shared_ptr<WorldTemplate>, StarException>
WorldTemplate::create(Root& root, CelestialCoordinate const& celestialCoordinate,
                      std::shared_ptr<CelestialDatabase> const& celestialDatabase) {
    auto result = std::shared_ptr<WorldTemplate>(new WorldTemplate(root));
    auto initialized = result->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto parameters = celestialDatabase->parameters(celestialCoordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (!*parameters)
        return std::unexpected(
            StarException("Celestial parameters for constructing WorldTemplate not found!"));
    result->celestialParameters_ = std::move(*parameters);
    result->worldParameters_ = result->celestialParameters_->visitable_parameters();
    if (!result->worldParameters_)
        return std::unexpected(
            StarException("Cannot create WorldTemplate from non-visitable world"));
    auto sky = SkyParameters::create(root, celestialCoordinate, celestialDatabase);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    result->skyParameters_ = std::move(*sky);
    result->seed_ = result->celestialParameters_->seed();
    auto generated = result->finish_generation_();
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    return result;
}

std::expected<std::shared_ptr<WorldTemplate>, StarException>
WorldTemplate::create(Root& root,
                      std::shared_ptr<VisitableWorldParameters const> const& worldParameters,
                      SkyParameters const& skyParameters, std::uint64_t seed) {
    auto result = std::shared_ptr<WorldTemplate>(new WorldTemplate(root));
    auto initialized = result->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    if (!worldParameters)
        return std::unexpected(
            StarException("Cannot create WorldTemplate from non-visitable world"));
    result->worldParameters_ = worldParameters;
    result->skyParameters_ = skyParameters;
    result->seed_ = seed;
    auto generated = result->finish_generation_();
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    return result;
}

std::expected<void, StarException> WorldTemplate::finish_generation_() {
    geometry_ = WorldGeometry(worldParameters_->worldSize);

    auto setLayout = [this](std::expected<WorldLayout, StarException>&& layout)
        -> std::expected<void, StarException> {
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        layout_ = std::make_shared<WorldLayout>(std::move(*layout));
        return {};
    };
    auto const& parameters = *worldParameters_;
    auto& root = get_root_();
    std::expected<void, StarException> built;
    if (auto terrestrial = as_ref<TerrestrialWorldParameters>(parameters)) {
        built = setLayout(WorldLayout::build_terrestrial_layout(root, terrestrial->get(), seed_));
    } else if (auto asteroids = as_ref<AsteroidsWorldParameters>(parameters)) {
        built = setLayout(WorldLayout::build_asteroids_layout(root, asteroids->get(), seed_));
    } else if (auto floatingDungeon = as_ref<FloatingDungeonWorldParameters>(parameters)) {
        built = setLayout(
            WorldLayout::build_floating_dungeon_layout(root, floatingDungeon->get(), seed_));
    }
    if (!built)
        return std::unexpected(std::move(built.error()));

    auto name = determine_world_name_();
    if (!name)
        return std::unexpected(std::move(name.error()));
    return set_world_parameters(std::move(worldParameters_));
}

std::expected<std::shared_ptr<WorldTemplate>, StarException>
WorldTemplate::create(Root& root, Json const& store) {
    auto result = std::shared_ptr<WorldTemplate>(new WorldTemplate(root));
    auto initialized = result->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto celestial = store.get("celestialParameters", {});
    if (!celestial)
        return std::unexpected(std::move(celestial.error()));
    if (!celestial->is_null()) {
        auto parameters = CelestialParameters::create(*celestial);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        result->celestialParameters_ = std::move(*parameters);
    }
    auto parametersJson = store.get("worldParameters", {});
    if (!parametersJson)
        return std::unexpected(std::move(parametersJson.error()));
    auto parameters = disk_load_visitable_world_parameters(*parametersJson);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    result->worldParameters_ = std::move(*parameters);
    auto skyJson = store.get("skyParameters");
    if (!skyJson)
        return std::unexpected(std::move(skyJson.error()));
    auto sky = SkyParameters::create(*skyJson);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    result->skyParameters_ = std::move(*sky);
    auto seed = store.get<std::uint64_t>("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    result->seed_ = *seed;
    auto size = store.get<Vec2U>("size");
    if (!size)
        return std::unexpected(std::move(size.error()));
    result->geometry_ = WorldGeometry(*size);
    auto regionData = store.opt("regionData");
    if (!regionData)
        return std::unexpected(std::move(regionData.error()));
    if (*regionData) {
        auto layout = WorldLayout::create(root, **regionData);
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        result->layout_ = std::move(*layout);
    }
    auto customRegions = store.get<JsonArray>("customTerrainRegions", JsonArray());
    if (!customRegions)
        return std::unexpected(std::move(customRegions.error()));
    for (auto const& config : *customRegions) {
        auto region = config.get<PolyF>("region");
        if (!region)
            return std::unexpected(std::move(region.error()));
        auto solid = config.get<bool>("solid");
        if (!solid)
            return std::unexpected(std::move(solid.error()));
        result->append_custom_terrain_region_(std::move(*region), *solid);
    }
    auto name = result->determine_world_name_();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto weather = result->set_world_parameters(std::move(result->worldParameters_));
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    return result;
}

std::expected<Json, StarException> WorldTemplate::store() const {
    Json celestial;
    if (celestialParameters_) {
        auto stored = celestialParameters_->disk_store();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        celestial = std::move(*stored);
    }
    auto parameters = disk_store_visitable_world_parameters(worldParameters_);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto sky = skyParameters_.to_json();
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    Json regionData;
    if (layout_) {
        auto stored = layout_->to_json();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        regionData = std::move(*stored);
    }
    return JsonObject{{"celestialParameters", std::move(celestial)},
                      {"worldParameters", std::move(*parameters)},
                      {"skyParameters", std::move(*sky)},
                      {"seed", seed_},
                      {"size", json_from_vec2u(geometry_.size())},
                      {"regionData", std::move(regionData)},
                      {"customTerrainRegions",
                       transform<JsonArray>(customTerrainRegions_,
                                            [](CustomTerrainRegion const& region) {
                                                return JsonObject{{"region",
                                                                   json_from_polyf(region.region)},
                                                                  {"solid", region.solid}};
                                            })}};
}

std::optional<CelestialParameters> const& WorldTemplate::celestial_parameters() const {
    return celestialParameters_;
}

std::shared_ptr<VisitableWorldParameters const> WorldTemplate::world_parameters() const {
    return worldParameters_;
}

SkyParameters const& WorldTemplate::sky_parameters() const& {
    return skyParameters_;
}

std::shared_ptr<WorldLayout> WorldTemplate::world_layout() const {
    return layout_;
}

void WorldTemplate::commit_world_parameters_(WorldParametersUpdate&& update) {
    worldParameters_ = std::move(update.parameters);
    ambientOverride_ = std::move(update.ambientOverride);
    musicOverride_ = std::move(update.musicOverride);
    weatherDomains_ = std::move(update.weatherDomains);
    weatherLayers_ = std::move(update.weatherLayers);
}

std::expected<void, StarException>
WorldTemplate::set_world_parameters(std::shared_ptr<VisitableWorldParameters const> parameters) {
    auto prepared = prepare_world_parameters_(std::move(parameters));
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    commit_world_parameters_(std::move(*prepared));
    return {};
}

void WorldTemplate::set_world_layout(std::shared_ptr<WorldLayout> newLayout) {
    layout_ = std::exchange(newLayout, {});
    clear_block_cache_();
}

std::uint64_t WorldTemplate::world_seed() const {
    return seed_;
}

String WorldTemplate::world_name() const {
    return worldName_;
}

Vec2U WorldTemplate::size() const {
    return geometry_.size();
}

float WorldTemplate::surface_level() const {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_))
        return terrestrialParameters->surfaceLayer.layerBaseHeight;
    return geometry_.size()[1] / 2.0f;
}

float WorldTemplate::underground_level() const {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_))
        return terrestrialParameters->surfaceLayer.layerMinHeight;
    else if (auto floatingDungeonParameters = as<FloatingDungeonWorldParameters>(worldParameters_))
        return floatingDungeonParameters->dungeonUndergroundLevel;
    return 0.0f;
}

bool WorldTemplate::in_surface_layer(Vec2I const& position) const {
    auto terrestrial = as<TerrestrialWorldParameters>(worldParameters_);
    if (!terrestrial || !layout_)
        return false;
    auto layer = layout_->find_layer(position[1]);
    return layer && layer == layout_->find_layer(terrestrial->surfaceLayer.layerBaseHeight);
}

std::expected<std::optional<Vec2I>, StarException>
WorldTemplate::find_sensible_player_start() const {
    if (!layout_)
        return {};
    auto const& playerStartSearchRegions = layout_->player_start_search_regions();
    if (playerStartSearchRegions.empty())
        return {};
    auto tries = templateConfig_.get<std::int64_t>("playerStartSearchTries");
    if (!tries)
        return std::unexpected(std::move(tries.error()));
    auto radius = templateConfig_.get<std::int64_t>("playerStartFreeBlocksRadius");
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    auto height = templateConfig_.get<std::int64_t>("playerStartFreeBlocksHeight");
    if (!height)
        return std::unexpected(std::move(height.error()));
    for (int i = 0; i < *tries; ++i) {
        auto searchRegion = this->get_root_().random().sample_ref(playerStartSearchRegions);
        if (!searchRegion)
            return std::unexpected(std::move(searchRegion.error()));
        auto randomX = this->get_root_().random().uniform_int(searchRegion->get().x_min(),
                                                              searchRegion->get().x_max());
        if (!randomX)
            return std::unexpected(std::move(randomX.error()));
        int x = *randomX;
        for (int y = searchRegion->get().y_max() - 1; y >= searchRegion->get().y_min(); --y) {
            auto block = get_block_info_(x, y);
            if (!block)
                return std::unexpected(std::move(block.error()));
            if (!block->terrain)
                continue;
            auto above = get_block_info_(x, y + 1);
            if (!above)
                return std::unexpected(std::move(above.error()));
            if (!above->terrain) {
                auto outside = is_outside(RectI(x - *radius, y + 1, x + *radius, y + *height));
                if (!outside)
                    return std::unexpected(std::move(outside.error()));
                if (*outside)
                    return Vec2I(x, y + 1);
            }
        }
    }
    return {};
}

void WorldTemplate::add_custom_terrain_region(PolyF poly) {
    append_custom_terrain_region_(std::move(poly), true);
    clear_block_cache_();
}

void WorldTemplate::add_custom_space_region(PolyF poly) {
    append_custom_terrain_region_(std::move(poly), false);
    clear_block_cache_();
}

void WorldTemplate::append_custom_terrain_region_(PolyF&& poly, bool solid) {
    auto paddedBounds = poly.bounding_box().padded(customTerrainBlendSize_);
    customTerrainRegions_.push_back(
        {.region = std::move(poly), .paddedBounds = paddedBounds, .solid = solid});
}

void WorldTemplate::clear_custom_terrains() {
    customTerrainRegions_.clear();
    clear_block_cache_();
}

std::expected<List<RectI>, StarException>
WorldTemplate::preview_add_biome_region(Vec2I const& position, int width) {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_)) {
        if (!layout_)
            return std::unexpected(StarException("Cannot add a biome region without a layout"));
        auto regionRects = layout_->preview_add_biome_region(position, width);
        if (!regionRects)
            return std::unexpected(std::move(regionRects.error()));
        regionRects->transform([terrestrialParameters](RectI const& rect) {
            return rect.padded(std::ceil(terrestrialParameters->blendSize));
        });
        return std::move(*regionRects);
    }
    auto logged =
        this->get_root_().logger().error("Cannot add biome region to non-terrestrial world!");
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return List<RectI>();
}

std::expected<List<RectI>, StarException>
WorldTemplate::preview_expand_biome_region(Vec2I const& position, int newWidth) {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_)) {
        if (!layout_)
            return std::unexpected(StarException("Cannot expand a biome region without a layout"));
        auto regionRects = layout_->preview_expand_biome_region(position, newWidth);
        if (!regionRects)
            return std::unexpected(std::move(regionRects.error()));
        regionRects->transform([terrestrialParameters](RectI const& rect) {
            return rect.padded(std::ceil(terrestrialParameters->blendSize));
        });
        return std::move(*regionRects);
    }
    auto logged =
        this->get_root_().logger().error("Cannot expand biome region on non-terrestrial world!");
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return List<RectI>();
}

std::expected<void, StarException> WorldTemplate::add_biome_region(Vec2I const& position,
                                                                   String const& biomeName,
                                                                   String const& subBlockSelector,
                                                                   int width) {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_)) {
        if (!layout_)
            return std::unexpected(StarException("Cannot add a biome region without a layout"));
        auto added = layout_->add_biome_region(*terrestrialParameters, seed_, position, biomeName,
                                               subBlockSelector, width);
        if (!added)
            return std::unexpected(std::move(added.error()));
        clear_block_cache_();
        return {};
    }
    return this->get_root_().logger().error("Cannot add biome region to non-terrestrial world!");
}

std::expected<void, StarException> WorldTemplate::expand_biome_region(Vec2I const& position,
                                                                      int newWidth) {
    if (as<TerrestrialWorldParameters>(worldParameters_)) {
        if (!layout_)
            return std::unexpected(StarException("Cannot expand a biome region without a layout"));
        auto expanded = layout_->expand_biome_region(position, newWidth);
        if (!expanded)
            return std::unexpected(std::move(expanded.error()));
        clear_block_cache_();
        return {};
    }
    return this->get_root_().logger().error("Cannot expand biome region on non-terrestrial world!");
}

std::expected<void, StarException>
WorldTemplate::set_layer_environment_biome(Vec2I const& position) {
    if (!layout_)
        return std::unexpected(StarException("Cannot set an environment biome without a layout"));
    auto changed = layout_->set_layer_environment_biome(position);
    if (!changed)
        return std::unexpected(std::move(changed.error()));
    clear_block_cache_();
    return {};
}

std::expected<List<WorldTemplate::Dungeon>, StarException> WorldTemplate::dungeons() const {
    List<Dungeon> dungeonList;

    if (auto floatingDungeonParameters = as<FloatingDungeonWorldParameters>(worldParameters_)) {
        dungeonList.push_back({.dungeon = floatingDungeonParameters->primaryDungeon,
                               .baseHeight = floatingDungeonParameters->dungeonBaseHeight,
                               .baseX = 0,
                               .xVariance = 0,
                               .force = true,
                               .blendWithTerrain = false});
    } else if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_)) {
        auto addLayerDungeons = [&geometry = geometry_, seed = seed_, &dungeonList](
                                    TerrestrialWorldParameters::TerrestrialLayer const& layer)
            -> std::expected<void, StarException> {
            if (layer.dungeons.size() > 0) {
                int dungeonSpacing = std::floor(geometry.width() / layer.dungeons.size());
                auto offset =
                    static_random_u32_range(0, geometry.width(), seed, layer.layerBaseHeight);
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                std::uint32_t dungeonOffset = *offset;
                for (auto const& dungeon : layer.dungeons) {
                    dungeonList.push_back({.dungeon = dungeon,
                                           .baseHeight = layer.layerBaseHeight,
                                           .baseX = static_cast<int>(dungeonOffset),
                                           .xVariance = layer.dungeonXVariance,
                                           .force = false,
                                           .blendWithTerrain = true});
                    dungeonOffset = (dungeonOffset + dungeonSpacing) % geometry.width();
                }
            }
            return {};
        };

        {
            auto added = addLayerDungeons(terrestrialParameters->spaceLayer);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        {
            auto added = addLayerDungeons(terrestrialParameters->atmosphereLayer);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        {
            auto added = addLayerDungeons(terrestrialParameters->surfaceLayer);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        {
            auto added = addLayerDungeons(terrestrialParameters->subsurfaceLayer);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        for (auto const& ul : terrestrialParameters->undergroundLayers) {
            auto added = addLayerDungeons(ul);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        {
            auto added = addLayerDungeons(terrestrialParameters->coreLayer);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }

    return dungeonList;
}

std::expected<WorldTemplate::BlockInfo, StarException> WorldTemplate::block_info(int x,
                                                                                 int y) const {
    return get_block_info_(geometry_.xwrap(x), y);
}

namespace {

class BlockWeightingSamples {
    enum Sample { Flat, Blended, Displaced };

    Sample block_;
    Sample transition_;
    std::array<WorldLayout::RegionWeightings, 3> samples_;
public:
    BlockWeightingSamples(WorldLayout const& layout, Vec2I flatPos, Vec2I blockPos,
                          Vec2I blendedPos, int blendNoiseOffset)
        : block_(blendedPos == flatPos ? Flat : Blended),
          transition_(blockPos == flatPos      ? Flat
                      : blockPos == blendedPos ? block_
                                               : Displaced),
          samples_{layout.get_weighting(flatPos[0], flatPos[1]),
                   block_ == Blended ? layout.get_weighting(blendedPos[0], blendedPos[1])
                                     : WorldLayout::RegionWeightings{},
                   transition_ == Displaced ? layout.get_weighting(blockPos[0], blockPos[1])
                                            : WorldLayout::RegionWeightings{}},
          blockPos(blockPos),
          blendNoiseOffset(blendNoiseOffset) {}

    // Blend noise uses the original coordinate type; cached queries supply unsigned tiles.
    template <typename Coordinate>
    [[nodiscard]] static std::expected<BlockWeightingSamples, StarException>
    sample(WorldLayout const& layout, Coordinate x, Coordinate y, Vec2U const& worldSize) {
        int blendNoiseOffset = 0;
        if (auto const& blendNoise = layout.blend_noise()) {
            auto noise = blendNoise->get(x, y);
            if (!noise)
                return std::unexpected(std::move(noise.error()));
            blendNoiseOffset = static_cast<int>(*noise);
        }

        Vec2I flatPos(x, y);
        auto blockPos = flatPos;
        auto blendedPos = flatPos;
        if (auto const& blockNoise = layout.block_noise()) {
            auto position = blockNoise->apply(flatPos, worldSize);
            if (!position)
                return std::unexpected(std::move(position.error()));
            blockPos = *position;
            blendedPos = Vec2I(blockPos[0] + blendNoiseOffset, blockPos[1]);
        }

        return std::expected<BlockWeightingSamples, StarException>(std::in_place, layout, flatPos,
                                                                   blockPos, blendedPos,
                                                                   blendNoiseOffset);
    }

    WorldLayout::RegionWeightings const& flat() const {
        return samples_[Flat];
    }
    WorldLayout::RegionWeightings const& block() const {
        return samples_[block_];
    }
    WorldLayout::RegionWeightings const& transition() const {
        return samples_[transition_];
    }

    Vec2I blockPos;
    int blendNoiseOffset;
};

std::expected<float, StarException>
sample_terrain_selector(WorldLayout const& layout, TerrainSelectorIndex index, int x, int y) {
    auto selector = layout.get_terrain_selector(index);
    if (!selector)
        return std::unexpected(std::move(selector.error()));
    return selector->get()->get(x, y);
}

std::expected<std::optional<std::size_t>, StarException>
first_positive_selector(WorldLayout const& layout, List<TerrainSelectorIndex> const& indexes,
                        std::size_t candidateCount, int x, int y) {
    // Match biome entries in order. A missing index matters only if we reach its entry.
    for (std::size_t i = 0; i < candidateCount; ++i) {
        auto index = indexes.at(i);
        if (!index)
            return std::unexpected(std::move(index.error()));
        auto value = sample_terrain_selector(layout, index->get(), x, y);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (*value > 0.0f)
            return i;
    }
    return std::nullopt;
}

std::expected<void, StarException>
select_block_materials(WorldTemplate::BlockInfo& info, WorldLayout const& layout,
                       Biome const& biome, WorldLayout::RegionWeighting const& weighting,
                       BlockWeightingSamples const& samples) {
    auto material = biome.mainBlock;
    auto const& indexes = weighting.region.get().subBlockSelectorIndexes;
    if (!indexes.empty() && !biome.subBlocks.empty()) {
        auto selected = first_positive_selector(layout, indexes, biome.subBlocks.size(),
                                                weighting.xValue - samples.blendNoiseOffset,
                                                samples.blockPos[1]);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        if (*selected)
            material = biome.subBlocks[**selected];
    }

    if (!info.foregroundCave) {
        info.foreground = material;
        info.background = material;
    } else if (!info.backgroundCave) {
        info.background = material;
    }
    return {};
}

std::expected<void, StarException> select_block_ore(ModId& mod, WorldLayout const& layout,
                                                    Biome const& biome,
                                                    List<TerrainSelectorIndex> const& indexes,
                                                    int x, int y) {
    if (indexes.empty())
        return {};
    auto selected = first_positive_selector(layout, indexes, biome.ores.size(), x, y);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    if (*selected)
        mod = biome.ores[**selected].first;
    return {};
}

}  // namespace

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::block_biome_info(int x, int y) const {
    BlockInfo blockInfo;
    if (!layout_)
        return blockInfo;
    auto samples = BlockWeightingSamples::sample(*layout_, x, y, geometry_.size());
    if (!samples)
        return std::unexpected(std::move(samples.error()));
    if (samples->flat().empty() || samples->block().empty())
        return blockInfo;
    auto const& primaryFlatWeighting = samples->flat()[0];
    auto const& primaryBlockWeighting = samples->block()[0];
    blockInfo.blockBiomeIndex = primaryBlockWeighting.region.get().blockBiomeIndex;
    blockInfo.environmentBiomeIndex = primaryFlatWeighting.region.get().environmentBiomeIndex;
    auto transition = samples->transition().first();
    if (!transition)
        return std::unexpected(std::move(transition.error()));
    if (!biomeTransitionThreshold_)
        return std::unexpected(biomeTransitionThreshold_.error());
    blockInfo.biomeTransition = transition->get().weight < *biomeTransitionThreshold_;
    auto biomeResult = biome(blockInfo.blockBiomeIndex);
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    if (auto const& blockBiome = *biomeResult) {
        auto selected = select_block_materials(blockInfo, *layout_, *blockBiome,
                                               primaryBlockWeighting, *samples);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
    }
    return blockInfo;
}

std::expected<bool, StarException> WorldTemplate::is_outside(int x, int y) const {
    auto block = get_block_info_(geometry_.xwrap(x), y);
    if (!block)
        return std::unexpected(std::move(block.error()));
    return !block->terrain;
}

std::expected<bool, StarException> WorldTemplate::is_outside(RectI const& region) const {
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        for (int y = region.y_min(); y < region.y_max(); ++y) {
            auto block = get_block_info_(geometry_.xwrap(x), y);
            if (!block)
                return std::unexpected(std::move(block.error()));
            if (block->terrain)
                return false;
        }
    }
    return true;
}

std::expected<BiomeIndex, StarException> WorldTemplate::block_biome_index(int x, int y) const {
    auto block = get_block_info_(geometry_.xwrap(x), y);
    if (!block)
        return std::unexpected(std::move(block.error()));
    return block->blockBiomeIndex;
}

std::expected<BiomeIndex, StarException> WorldTemplate::environment_biome_index(int x,
                                                                                int y) const {
    auto block = get_block_info_(geometry_.xwrap(x), y);
    if (!block)
        return std::unexpected(std::move(block.error()));
    return block->environmentBiomeIndex;
}

std::expected<std::shared_ptr<Biome const>, StarException>
WorldTemplate::biome(BiomeIndex biomeIndex) const {
    if (!layout_ || biomeIndex == NULL_BIOME_INDEX)
        return {};
    auto biome = layout_->get_biome(biomeIndex);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    return biome->get();
}

std::expected<std::shared_ptr<Biome const>, StarException> WorldTemplate::block_biome(int x,
                                                                                      int y) const {
    auto index = block_biome_index(geometry_.xwrap(x), y);
    if (!index)
        return std::unexpected(std::move(index.error()));
    return biome(*index);
}

std::expected<std::shared_ptr<Biome const>, StarException>
WorldTemplate::environment_biome(int x, int y) const {
    auto index = environment_biome_index(geometry_.xwrap(x), y);
    if (!index)
        return std::unexpected(std::move(index.error()));
    return biome(*index);
}

std::expected<MaterialHue, StarException>
WorldTemplate::biome_material_hue_shift(BiomeIndex biomeIndex, MaterialId material) const {
    auto result = biome(biomeIndex);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return *result ? (*result)->hue_for_material(material) : MaterialHue{};
}

std::expected<MaterialHue, StarException> WorldTemplate::biome_mod_hue_shift(BiomeIndex biomeIndex,
                                                                             ModId mod) const {
    auto result = biome(biomeIndex);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return *result ? (*result)->hue_for_mod(mod) : MaterialHue{};
}

WeatherPool WorldTemplate::weathers() const {
    if (worldParameters_)
        return worldParameters_->weatherPool;
    return {};
}

List<WorldTemplate::WeatherDomain> const& WorldTemplate::weather_domains() const {
    return weatherDomains_;
}

std::expected<std::optional<std::reference_wrapper<WorldTemplate::WeatherDomain const>>,
              StarException>
WorldTemplate::weather_domain(String const& name) const {
    for (auto const& domain : weatherDomains_) {
        if (domain.name == name)
            return std::cref(domain);
    }
    return std::nullopt;
}

std::expected<std::optional<std::reference_wrapper<WorldTemplate::WeatherLayer const>>,
              StarException>
WorldTemplate::weather_layer_at(Vec2I const& position) const {
    for (auto const& layer : weatherLayers_) {
        if (position[1] >= layer.minHeight && position[1] < layer.maxHeight)
            return std::cref(layer);
    }
    return std::nullopt;
}

std::expected<std::shared_ptr<AmbientNoisesDescription const>, StarException>
WorldTemplate::ambient_noises(int x, int y) const {
    if (ambientOverride_)
        return ambientOverride_;
    auto biome = environment_biome(x, y);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    if (*biome)
        return (*biome)->ambientNoises;
    return {};
}

std::expected<std::shared_ptr<AmbientNoisesDescription const>, StarException>
WorldTemplate::music_track(int x, int y) const {
    if (musicOverride_)
        return musicOverride_;
    auto biome = environment_biome(x, y);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    if (*biome)
        return (*biome)->musicTrack;
    return {};
}

StringList WorldTemplate::environment_status_effects(int, int) const {
    if (worldParameters_)
        return worldParameters_->environmentStatusEffects;
    return {};
}

bool WorldTemplate::breathable(int, int) const {
    if (worldParameters_)
        return !worldParameters_->airless;
    return true;
}

template <typename Sink>
std::expected<void, StarException>
WorldTemplate::sample_biome_items_(int x, int y, List<BiomeItemDistribution> const& distributions,
                                   BiomePlacementArea area, std::optional<BiomePlacementMode> mode,
                                   Sink&& sink)
requires biome_item_sink<Sink, BiomeItemSite&, Vec2I, float, BiomeItem const&>
{
    auto siteForMode = [&](BiomePlacementMode placementMode) -> std::optional<BiomeItemSite> {
        if (area == BiomePlacementArea::Surface) {
            if (placementMode == BiomePlacementMode::Floor)
                return BiomeItemSite::Surface;
            if (placementMode == BiomePlacementMode::Ocean)
                return BiomeItemSite::Ocean;
        } else if (area == BiomePlacementArea::Underground) {
            if (placementMode == BiomePlacementMode::Floor)
                return BiomeItemSite::CaveFloor;
            if (placementMode == BiomePlacementMode::Ceiling)
                return BiomeItemSite::CaveCeiling;
            if (placementMode == BiomePlacementMode::Background)
                return BiomeItemSite::CaveBackground;
        }
        return std::nullopt;
    };

    for (auto const& distribution : distributions) {
        auto placementMode = distribution.mode();
        if (mode && placementMode != *mode)
            continue;
        auto site = siteForMode(placementMode);
        if (!site)
            continue;
        auto item = distribution.item_at(x, y);
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (*item)
            sink(*site, Vec2I(x, y), distribution.priority(), (**item).get());
    }
    return {};
}

std::expected<void, StarException> WorldTemplate::add_potential_biome_items(
    int x, int y, PotentialBiomeItems& items, List<BiomeItemDistribution> const& distributions,
    BiomePlacementArea area, std::optional<BiomePlacementMode> mode) const {
    return sample_biome_items_(x, y, distributions, area, mode,
                               [&](BiomeItemSite site, Vec2I const& position, float priority,
                                   BiomeItem const& item) {
                                   items.bucket(site).emplace_back(item, position, priority);
                               });
}

std::expected<void, StarException>
WorldTemplate::sample_micro_dungeon_items_(int x, int y, PotentialMicroDungeonItems& items,
                                           List<BiomeItemDistribution> const& distributions,
                                           BiomePlacementArea area,
                                           std::optional<BiomePlacementMode> mode) {
    return sample_biome_items_(x, y, distributions, area, mode,
                               [&](BiomeItemSite site, Vec2I const& position, float priority,
                                   BiomeItem const& item) {
                                   std::shared_ptr<StringSet const> dungeonNames;
                                   if (std::holds_alternative<MicroDungeonNames>(item))
                                       dungeonNames = std::get<MicroDungeonNames>(item).names;
                                   items.bucket(site).emplace_back(position, priority,
                                                                   std::move(dungeonNames));
                               });
}

std::expected<void, StarException> WorldTemplate::add_potential_micro_dungeon_items(
    int x, int y, PotentialMicroDungeonItems& items,
    List<BiomeItemDistribution> const& distributions) const {
    auto surface =
        sample_micro_dungeon_items_(x, y, items, distributions, BiomePlacementArea::Surface, {});
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    return sample_micro_dungeon_items_(x, y, items, distributions, BiomePlacementArea::Underground,
                                       {});
}

template <natural_biome_distribution_visitor Visitor>
std::expected<void, StarException>
WorldTemplate::visit_natural_biome_distributions_(int x, int y, Visitor&& visitor) const {
    if (!layout_ || y <= 0 || y >= static_cast<int>(geometry_.height()) - 1)
        return {};
    x = geometry_.xwrap(x);

    auto blockBiome = [this, x](int sampleY)
        -> std::expected<std::optional<std::reference_wrapper<Biome const>>, StarException> {
        auto index = block_biome_index(x, sampleY);
        if (!index)
            return std::unexpected(std::move(index.error()));
        if (*index == NULL_BIOME_INDEX)
            return std::nullopt;
        auto biome = layout_->get_biome(*index);
        if (!biome)
            return std::unexpected(std::move(biome.error()));
        return std::cref(*biome->get());
    };

    auto lowerBlockBiome = blockBiome(y - 1);
    if (!lowerBlockBiome)
        return std::unexpected(std::move(lowerBlockBiome.error()));
    auto upperBlockBiome = blockBiome(y + 1);
    if (!upperBlockBiome)
        return std::unexpected(std::move(upperBlockBiome.error()));
    auto thisBlockBiome = blockBiome(y);
    if (!thisBlockBiome)
        return std::unexpected(std::move(thisBlockBiome.error()));

    auto visit = [&](std::optional<std::reference_wrapper<Biome const>> const& biome,
                     BiomePlacementArea area,
                     BiomePlacementMode mode) -> std::expected<void, StarException> {
        if (!biome)
            return {};
        auto const& placeables = area == BiomePlacementArea::Surface
                                     ? biome->get().surfacePlaceables
                                     : biome->get().undergroundPlaceables;
        return visitor(x, y, placeables.itemDistributions, area, mode);
    };

    // Sampling order is distinct from the order in which valid buckets are appended.
    auto sampled = visit(*lowerBlockBiome, BiomePlacementArea::Surface, BiomePlacementMode::Floor);
    if (!sampled)
        return std::unexpected(std::move(sampled.error()));
    sampled = visit(*thisBlockBiome, BiomePlacementArea::Surface, BiomePlacementMode::Ocean);
    if (!sampled)
        return std::unexpected(std::move(sampled.error()));
    sampled = visit(*lowerBlockBiome, BiomePlacementArea::Underground, BiomePlacementMode::Floor);
    if (!sampled)
        return std::unexpected(std::move(sampled.error()));
    sampled = visit(*upperBlockBiome, BiomePlacementArea::Underground, BiomePlacementMode::Ceiling);
    if (!sampled)
        return std::unexpected(std::move(sampled.error()));
    return visit(*thisBlockBiome, BiomePlacementArea::Underground, BiomePlacementMode::Background);
}

std::expected<void, StarException>
WorldTemplate::potential_biome_items_at(int x, int y, PotentialBiomeItems& items) const {
    return visit_natural_biome_distributions_(x, y,
                                              [&](int sampleX, int sampleY,
                                                  List<BiomeItemDistribution> const& distributions,
                                                  BiomePlacementArea area,
                                                  BiomePlacementMode mode) {
                                                  return add_potential_biome_items(sampleX, sampleY,
                                                                                   items,
                                                                                   distributions,
                                                                                   area, mode);
                                              });
}

std::expected<void, StarException>
WorldTemplate::potential_micro_dungeon_items_at(int x, int y,
                                                PotentialMicroDungeonItems& items) const {
    return visit_natural_biome_distributions_(x, y,
                                              [&](int sampleX, int sampleY,
                                                  List<BiomeItemDistribution> const& distributions,
                                                  BiomePlacementArea area,
                                                  BiomePlacementMode mode) {
                                                  return sample_micro_dungeon_items_(sampleX,
                                                                                     sampleY, items,
                                                                                     distributions,
                                                                                     area, mode);
                                              });
}

std::expected<WorldTemplate::BiomeItemValidity, StarException>
WorldTemplate::biome_item_validity_at(int x, int y) const {
    if (y <= 0 || y >= static_cast<int>(geometry_.height()) - 1)
        return BiomeItemValidity{};

    x = geometry_.xwrap(x);

    auto block = get_block_info_(x, y);
    if (!block)
        return std::unexpected(std::move(block.error()));

    if (block->biomeTransition)
        return BiomeItemValidity{};

    auto blockAbove = get_block_info_(x, y + 1);
    if (!blockAbove)
        return std::unexpected(std::move(blockAbove.error()));
    auto blockBelow = get_block_info_(x, y - 1);
    if (!blockBelow)
        return std::unexpected(std::move(blockBelow.error()));

    return BiomeItemValidity{!blockBelow->biomeTransition && blockBelow->terrain &&
                                 !block->terrain && !blockBelow->foregroundCave,
                             !blockBelow->biomeTransition && blockBelow->terrain &&
                                 block->terrain && !blockBelow->foregroundCave &&
                                 block->foregroundCave,
                             !blockAbove->biomeTransition && blockAbove->terrain &&
                                 block->terrain && !blockAbove->foregroundCave &&
                                 block->foregroundCave,
                             block->terrain && block->foregroundCave && !block->backgroundCave,
                             block->oceanLiquid != EMPTY_LIQUID_ID && y == block->oceanLiquidLevel};
}

std::expected<float, StarException> WorldTemplate::gravity() const {
    if (worldParameters_)
        return worldParameters_->gravity;
    return templateConfig_.get<float>("defaultGravity");
}

float WorldTemplate::threat_level() const {
    if (worldParameters_)
        return worldParameters_->threatLevel;
    return 0.0f;
}

std::uint64_t WorldTemplate::seed_for(int x, int y) const {
    return static_random_u64(seed_, geometry_.xwrap(x), y, "Block");
}

WorldTemplate::WorldTemplate(Root& root) : root_(root) {}

std::expected<void, StarException> WorldTemplate::initialize_() {
    auto assets = this->get_root_().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/world_template.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    templateConfig_ = std::move(*config);
    auto size = templateConfig_.get<float>("customTerrainBlendSize");
    if (!size)
        return std::unexpected(std::move(size.error()));
    customTerrainBlendSize_ = *size;
    auto weight = templateConfig_.get<float>("customTerrainBlendWeight");
    if (!weight)
        return std::unexpected(std::move(weight.error()));
    customTerrainBlendWeight_ = *weight;
    auto cacheSize = templateConfig_.get<std::int64_t>("blockCacheSize");
    if (!cacheSize)
        return std::unexpected(std::move(cacheSize.error()));
    // Preserve the total entry budget, including the LRU's minimum of one.
    auto capacity = std::max<std::size_t>(1, *cacheSize);
    auto stripes = capacity >= blockCaches_.size() ? blockCaches_.size() : std::size_t{1};
    blockCacheMask_ = stripes - 1;
    for (std::size_t i = 0; i < stripes; ++i)
        blockCaches_[i].samples.set_capacity(capacity / stripes + (i < capacity % stripes));
    biomeTransitionThreshold_ = templateConfig_.get<float>("biomeTransitionThreshold", 0);
    surfaceCaveAttenuationDist_ = templateConfig_.get<float>("surfaceCaveAttenuationDist", 0);
    surfaceCaveAttenuationFactor_ = templateConfig_.get<float>("surfaceCaveAttenuationFactor", 1);
    geometry_ = Vec2U(2048, 2048);
    seed_ = this->get_root_().random().next_u64();
    return {};
}

std::expected<void, StarException> WorldTemplate::determine_world_name_() {
    if (celestialParameters_) {
        worldName_ = celestialParameters_->name();
    } else if (auto parameters = as<FloatingDungeonWorldParameters>(worldParameters_)) {
        auto definitions = this->get_root_().content().get<DungeonDefinitions>();
        if (!definitions)
            return std::unexpected(std::move(definitions.error()));
        auto dungeon = (*definitions)->get(parameters->primaryDungeon);
        if (!dungeon)
            return std::unexpected(std::move(dungeon.error()));
        worldName_ = (*dungeon)->display_name();
    } else {
        worldName_ = "";
    }
    return {};
}

std::expected<WorldTemplate::WorldParametersUpdate, StarException>
WorldTemplate::prepare_world_parameters_(
    std::shared_ptr<VisitableWorldParameters const> parameters) const {
    WorldParametersUpdate update;
    update.parameters = std::move(parameters);
    if (!update.parameters)
        return update;

    if (auto terrestrialParameters = as_ref<TerrestrialWorldParameters>(*update.parameters)) {
        auto const& terrestrial = terrestrialParameters->get();
        struct LayerDefinition {
            String name;
            std::reference_wrapper<TerrestrialWorldParameters::TerrestrialLayer const> layer;
            bool inheritsSurface;
        };

        List<LayerDefinition> definitions;
        definitions.reserve(5 + terrestrial.undergroundLayers.size());
        definitions.push_back(
            {.name = "core", .layer = std::cref(terrestrial.coreLayer), .inheritsSurface = false});
        for (std::size_t i = terrestrial.undergroundLayers.size(); i != 0; --i)
            definitions.push_back({.name = Star::format("underground{}", i),
                                   .layer = std::cref(terrestrial.undergroundLayers[i - 1]),
                                   .inheritsSurface = false});
        definitions.push_back({.name = "subsurface",
                               .layer = std::cref(terrestrial.subsurfaceLayer),
                               .inheritsSurface = true});
        definitions.push_back({.name = "surface",
                               .layer = std::cref(terrestrial.surfaceLayer),
                               .inheritsSurface = false});
        definitions.push_back({.name = "atmosphere",
                               .layer = std::cref(terrestrial.atmosphereLayer),
                               .inheritsSurface = true});
        definitions.push_back({.name = "space",
                               .layer = std::cref(terrestrial.spaceLayer),
                               .inheritsSurface = false});

        update.weatherDomains.push_back(
            {.name = "surface",
             .pool = terrestrial.weatherPool,
             .effectsMinHeight = terrestrial.surfaceLayer.layerMinHeight});
        update.weatherLayers.reserve(definitions.size());

        auto biomeDatabase = get_root_().content().get<BiomeDatabase>();
        if (!biomeDatabase)
            return std::unexpected(std::move(biomeDatabase.error()));
        for (std::size_t i = 0; i < definitions.size(); ++i) {
            auto& definition = definitions[i];
            auto const& layer = definition.layer.get();
            int minHeight = layer.layerMinHeight;
            int maxHeight = i + 1 < definitions.size()
                                ? definitions[i + 1].layer.get().layerMinHeight
                                : static_cast<int>(geometry_.height());

            std::optional<String> domain;
            if (definition.name == "surface") {
                domain = String("surface");
            } else {
                auto hasWeather = (*biomeDatabase)->biome_has_weather(layer.primaryRegion.biome);
                if (!hasWeather)
                    return std::unexpected(std::move(hasWeather.error()));
                if (*hasWeather) {
                    domain = definition.name;
                    auto pool = (*biomeDatabase)
                                    ->biome_weathers(layer.primaryRegion.biome, seed_,
                                                     terrestrial.threatLevel);
                    if (!pool)
                        return std::unexpected(std::move(pool.error()));
                    update.weatherDomains.push_back({.name = definition.name,
                                                     .pool = std::move(*pool),
                                                     .effectsMinHeight = minHeight});
                } else if (definition.inheritsSurface) {
                    domain = String("surface");
                    auto& effectsMinHeight = update.weatherDomains.front().effectsMinHeight;
                    effectsMinHeight = std::min(effectsMinHeight, minHeight);
                }
            }

            update.weatherLayers.push_back({.name = std::move(definition.name),
                                            .domain = std::move(domain),
                                            .minHeight = minHeight,
                                            .maxHeight = maxHeight});
        }
    } else {
        int effectsMinHeight = 0;
        if (auto floatingParameters = as_ref<FloatingDungeonWorldParameters>(*update.parameters)) {
            auto const& floating = floatingParameters->get();
            auto makeOverride = [](std::optional<String> const& day,
                                   std::optional<String> const& night)
                -> std::shared_ptr<AmbientNoisesDescription const> {
                if (!day && !night)
                    return {};
                auto description = std::make_shared<AmbientNoisesDescription>();
                if (day)
                    description->daySounds.tracks.push_back(*day);
                if (night)
                    description->nightSounds.tracks.push_back(*night);
                return description;
            };
            update.ambientOverride =
                makeOverride(floating.dayAmbientNoises, floating.nightAmbientNoises);
            update.musicOverride = makeOverride(floating.dayMusicTrack, floating.nightMusicTrack);
            effectsMinHeight =
                static_cast<int>(static_cast<float>(floating.dungeonUndergroundLevel));
        }
        update.weatherDomains.push_back({.name = "surface",
                                         .pool = update.parameters->weatherPool,
                                         .effectsMinHeight = effectsMinHeight});
        update.weatherLayers.push_back({.name = "surface",
                                        .domain = String("surface"),
                                        .minHeight = 0,
                                        .maxHeight = static_cast<int>(geometry_.height())});
    }
    return update;
}

std::expected<std::pair<float, float>, StarException>
WorldTemplate::custom_terrain_weighting_(int x, int y) const {
    float minimumDistance = std::numeric_limits<float>::max();
    float finalSolidWeight = 0.0f;
    float totalWeight = 0.0f;

    for (auto const& region : customTerrainRegions_) {
        auto contains = geometry_.rect_contains(region.paddedBounds, Vec2F(x, y));
        if (!contains)
            return std::unexpected(std::move(contains.error()));
        if (!*contains)
            continue;

        float distance = geometry_.poly_distance(region.region, Vec2F(x, y));
        if (distance >= customTerrainBlendSize_)
            continue;

        float weight = 1.0f - distance / customTerrainBlendSize_;
        totalWeight += weight;
        if (!region.solid)
            weight *= -1.0f;

        finalSolidWeight += weight;
        minimumDistance = std::min(minimumDistance, distance);
    }

    if (minimumDistance > customTerrainBlendSize_)
        return std::pair(0.0f, 0.0f);

    finalSolidWeight /= totalWeight;

    return std::pair(finalSolidWeight * customTerrainBlendWeight_,
                     1.0f - minimumDistance / customTerrainBlendSize_);
}

void WorldTemplate::clear_block_cache_() {
    for (auto& cache : blockCaches_) {
        std::lock_guard lock(cache.mutex);
        cache.samples.clear();
    }
}

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::get_block_info_(std::uint32_t x, std::uint32_t y) const {
    auto layout = layout_;
    if (!layout)
        return BlockInfo{};

    // A full generation partition walks four adjacent columns. Neighbour
    // probes in the same column stay local without serializing all readers.
    auto& cache = blockCaches_[((x >> 2) ^ (y >> 5)) & blockCacheMask_];
    auto key = Vector<std::uint32_t, 2>(x, y);
    {
        std::lock_guard lock(cache.mutex);
        if (auto cached = cache.samples.find_ref(key))
            return cached->get();
    }

    auto computed = sample_block_info_(*layout, x, y);
    if (!computed)
        return std::unexpected(std::move(computed.error()));
    {
        // Values are pure for an immutable template; publish this sample after
        // releasing compute so parallel readers do not hold the cache lock.
        std::lock_guard lock(cache.mutex);
        (void)cache.samples.get(key, [&computed](auto const&) { return *computed; });
    }
    return computed;
}

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::sample_block_info_(WorldLayout const& layout, std::uint32_t x,
                                  std::uint32_t y) const {
    BlockInfo blockInfo;
    auto samples = BlockWeightingSamples::sample(layout, x, y, geometry_.size());
    if (!samples)
        return std::unexpected(std::move(samples.error()));
    auto const& flatWeighting = samples->flat();
    auto const& blockWeighting = samples->block();
    if (flatWeighting.empty() || blockWeighting.empty())
        return blockInfo;

    auto const& primaryFlatWeighting = flatWeighting[0];
    auto const& primaryBlockWeighting = blockWeighting[0];
    auto const& blockRegion = primaryBlockWeighting.region.get();
    blockInfo.blockBiomeIndex = blockRegion.blockBiomeIndex;
    blockInfo.environmentBiomeIndex = primaryFlatWeighting.region.get().environmentBiomeIndex;

    auto transition = samples->transition().first();
    if (!transition)
        return std::unexpected(std::move(transition.error()));
    if (!biomeTransitionThreshold_)
        return std::unexpected(biomeTransitionThreshold_.error());
    blockInfo.biomeTransition = transition->get().weight < *biomeTransitionThreshold_;

    float terrainSelect = 0.0f;
    float foregroundCaveSelect = 0.0f;
    float backgroundCaveSelect = 0.0f;

    // Terrain uses the flat weighting and blends the weighted selectors.
    for (auto const& weighting : flatWeighting) {
        auto index = weighting.region.get().terrainSelectorIndex;
        if (index != NULL_TERRAIN_SELECTOR_INDEX) {
            auto value = sample_terrain_selector(layout, index, weighting.xValue, y);
            if (!value)
                return std::unexpected(std::move(value.error()));
            float select = *value * weighting.weight;
            terrainSelect += select;
        }
    }

    // An exaggerated S curve hides artifacts when blending irregular terrain into flat space.
    auto customWeighting = custom_terrain_weighting_(x, y);
    if (!customWeighting)
        return std::unexpected(std::move(customWeighting.error()));
    terrainSelect = quintic2(customWeighting->second, terrainSelect, customWeighting->first);

    if (terrainSelect > 0.0f) {
        blockInfo.terrain = true;
        for (auto const& weighting : flatWeighting) {
            auto const& region = weighting.region.get();
            if (region.foregroundCaveSelectorIndex != NULL_TERRAIN_SELECTOR_INDEX) {
                auto value = sample_terrain_selector(layout, region.foregroundCaveSelectorIndex,
                                                     weighting.xValue, y);
                if (!value)
                    return std::unexpected(std::move(value.error()));
                foregroundCaveSelect += *value * weighting.weight;
            }
            if (region.backgroundCaveSelectorIndex != NULL_TERRAIN_SELECTOR_INDEX) {
                auto value = sample_terrain_selector(layout, region.backgroundCaveSelectorIndex,
                                                     weighting.xValue, y);
                if (!value)
                    return std::unexpected(std::move(value.error()));
                backgroundCaveSelect += *value * weighting.weight;
            }
        }

        if (!surfaceCaveAttenuationDist_)
            return std::unexpected(surfaceCaveAttenuationDist_.error());
        if (terrainSelect < *surfaceCaveAttenuationDist_) {
            if (!surfaceCaveAttenuationFactor_)
                return std::unexpected(surfaceCaveAttenuationFactor_.error());
            foregroundCaveSelect -=
                (*surfaceCaveAttenuationDist_ - terrainSelect) * *surfaceCaveAttenuationFactor_;
            backgroundCaveSelect -=
                (*surfaceCaveAttenuationDist_ - terrainSelect) * *surfaceCaveAttenuationFactor_;
        }
    }

    blockInfo.foregroundCave = foregroundCaveSelect > 0.0f;
    blockInfo.backgroundCave = backgroundCaveSelect > 0.0f;

    auto const& regionLiquids = primaryFlatWeighting.region.get().regionLiquids;
    blockInfo.caveLiquid = regionLiquids.caveLiquid;
    blockInfo.caveLiquidSeedDensity = regionLiquids.caveLiquidSeedDensity;
    blockInfo.oceanLiquid = regionLiquids.oceanLiquid;
    blockInfo.oceanLiquidLevel = regionLiquids.oceanLiquidLevel;
    blockInfo.encloseLiquids = regionLiquids.encloseLiquids;
    blockInfo.fillMicrodungeons = regionLiquids.fillMicrodungeons;

    if (!blockInfo.terrain && blockInfo.encloseLiquids &&
        static_cast<int>(y) < blockInfo.oceanLiquidLevel) {
        blockInfo.terrain = true;
        blockInfo.foregroundCave = true;
    }

    if (blockInfo.terrain) {
        auto biomeResult = biome(blockInfo.blockBiomeIndex);
        if (!biomeResult)
            return std::unexpected(std::move(biomeResult.error()));
        if (auto const& blockBiome = *biomeResult) {
            auto selected = select_block_materials(blockInfo, layout, *blockBiome,
                                                   primaryBlockWeighting, *samples);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            if (!blockInfo.foregroundCave) {
                auto ore = select_block_ore(blockInfo.foregroundMod, layout, *blockBiome,
                                            blockRegion.foregroundOreSelectorIndexes, x, y);
                if (!ore)
                    return std::unexpected(std::move(ore.error()));
            }
            if (!blockInfo.backgroundCave) {
                auto ore = select_block_ore(blockInfo.backgroundMod, layout, *blockBiome,
                                            blockRegion.backgroundOreSelectorIndexes, x, y);
                if (!ore)
                    return std::unexpected(std::move(ore.error()));
            }
        }
    }
    return blockInfo;
}

Json WorldTemplate::BlockInfo::to_json() const {
    return JsonObject({{"blockBiomeIndex", blockBiomeIndex},
                       {"environmentBiomeIndex", environmentBiomeIndex},
                       {"biomeTransition", biomeTransition},
                       {"terrain", terrain},
                       {"foregroundCave", foregroundCave},
                       {"backgroundCave", backgroundCave},
                       {"foreground", foreground},
                       {"foregroundMod", foregroundMod},
                       {"background", background},
                       {"backgroundMod", backgroundMod},
                       {"caveLiquid", caveLiquid},
                       {"caveLiquidSeedDensity", caveLiquidSeedDensity},
                       {"oceanLiquid", oceanLiquid},
                       {"oceanLiquidLevel", oceanLiquidLevel},
                       {"encloseLiquids", encloseLiquids},
                       {"fillMicrodungeons", fillMicrodungeons}});
}

}  // namespace Star
