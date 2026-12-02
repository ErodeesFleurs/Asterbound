import star.json;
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
    result->geometry_ = WorldGeometry(result->worldParameters_->worldSize);
    if (auto parameters = as<TerrestrialWorldParameters>(result->worldParameters_)) {
        auto layout = WorldLayout::build_terrestrial_layout(root, *parameters, result->seed_);
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        result->layout_ = std::make_shared<WorldLayout>(std::move(*layout));
    } else if (auto parameters = as<AsteroidsWorldParameters>(result->worldParameters_)) {
        auto layout = WorldLayout::build_asteroids_layout(root, *parameters, result->seed_);
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        result->layout_ = std::make_shared<WorldLayout>(std::move(*layout));
    } else if (auto parameters = as<FloatingDungeonWorldParameters>(result->worldParameters_)) {
        auto layout = WorldLayout::build_floating_dungeon_layout(root, *parameters, result->seed_);
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        result->layout_ = std::make_shared<WorldLayout>(std::move(*layout));
    }
    auto name = result->determine_world_name_();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto weather = result->set_world_parameters(std::move(result->worldParameters_));
    if (!weather)
        return std::unexpected(std::move(weather.error()));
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
    result->geometry_ = WorldGeometry(worldParameters->worldSize);
    if (auto parameters = as<TerrestrialWorldParameters>(worldParameters)) {
        auto layout = WorldLayout::build_terrestrial_layout(root, *parameters, seed);
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        result->layout_ = std::make_shared<WorldLayout>(std::move(*layout));
    } else if (auto parameters = as<AsteroidsWorldParameters>(worldParameters)) {
        auto layout = WorldLayout::build_asteroids_layout(root, *parameters, seed);
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        result->layout_ = std::make_shared<WorldLayout>(std::move(*layout));
    } else if (auto parameters = as<FloatingDungeonWorldParameters>(worldParameters)) {
        auto layout = WorldLayout::build_floating_dungeon_layout(root, *parameters, seed);
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        result->layout_ = std::make_shared<WorldLayout>(std::move(*layout));
    }
    auto name = result->determine_world_name_();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto weather = result->set_world_parameters(std::move(result->worldParameters_));
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    return result;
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
    auto seed = store.get_uint("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    result->seed_ = *seed;
    auto sizeJson = store.get("size");
    if (!sizeJson)
        return std::unexpected(std::move(sizeJson.error()));
    auto size = json_to_vec2u(*sizeJson);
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
    auto customRegions = store.get_array("customTerrainRegions", JsonArray());
    if (!customRegions)
        return std::unexpected(std::move(customRegions.error()));
    for (auto const& config : *customRegions) {
        auto regionJson = config.get("region");
        if (!regionJson)
            return std::unexpected(std::move(regionJson.error()));
        auto region = json_to_polyf(*regionJson);
        if (!region)
            return std::unexpected(std::move(region.error()));
        auto solid = config.get_bool("solid");
        if (!solid)
            return std::unexpected(std::move(solid.error()));
        auto bounds = region->bounding_box();
        result->customTerrainRegions_.push_back(
            {.region = std::move(*region), .regionBounds = bounds, .solid = *solid});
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
    blockCache_.clear();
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
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_)) {
        auto posLayerAndCell = layout_->find_layer_and_cell(position[0], position[1]);
        auto surfaceLayerAndCell =
            layout_->find_layer_and_cell(position[0],
                                         terrestrialParameters->surfaceLayer.layerBaseHeight);
        return posLayerAndCell.first == surfaceLayerAndCell.first;
    }
    return false;
}

std::expected<std::optional<Vec2I>, StarException>
WorldTemplate::find_sensible_player_start() const {
    if (!layout_)
        return {};
    auto playerStartSearchRegions = layout_->player_start_search_regions();
    if (playerStartSearchRegions.empty())
        return {};
    auto tries = templateConfig_.get_int("playerStartSearchTries");
    if (!tries)
        return std::unexpected(std::move(tries.error()));
    auto radius = templateConfig_.get_int("playerStartFreeBlocksRadius");
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    auto height = templateConfig_.get_int("playerStartFreeBlocksHeight");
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
    auto bounds = poly.bounding_box();
    customTerrainRegions_.push_back(
        {.region = std::move(poly), .regionBounds = bounds, .solid = true});
    blockCache_.clear();
}

void WorldTemplate::add_custom_space_region(PolyF poly) {
    auto bounds = poly.bounding_box();
    customTerrainRegions_.push_back(
        {.region = std::move(poly), .regionBounds = bounds, .solid = false});
    blockCache_.clear();
}

void WorldTemplate::clear_custom_terrains() {
    customTerrainRegions_.clear();
    blockCache_.clear();
}

std::expected<List<RectI>, StarException>
WorldTemplate::preview_add_biome_region(Vec2I const& position, int width) {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_)) {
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
        auto added = layout_->add_biome_region(*terrestrialParameters, seed_, position, biomeName,
                                               subBlockSelector, width);
        if (!added)
            return std::unexpected(std::move(added.error()));
        blockCache_.clear();
        return {};
    }
    return this->get_root_().logger().error("Cannot add biome region to non-terrestrial world!");
}

std::expected<void, StarException> WorldTemplate::expand_biome_region(Vec2I const& position,
                                                                      int newWidth) {
    if (as<TerrestrialWorldParameters>(worldParameters_)) {
        auto expanded = layout_->expand_biome_region(position, newWidth);
        if (!expanded)
            return std::unexpected(std::move(expanded.error()));
        blockCache_.clear();
        return {};
    }
    return this->get_root_().logger().error("Cannot expand biome region on non-terrestrial world!");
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

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::block_biome_info(int x, int y) const {
    BlockInfo blockInfo;
    if (!layout_)
        return blockInfo;
    auto flatWeighting = layout_->get_weighting(x, y);
    if (!flatWeighting)
        return std::unexpected(std::move(flatWeighting.error()));
    int blendNoiseOffset = 0;
    if (auto const& blendNoise = layout_->blend_noise()) {
        auto noise = blendNoise->get(x, y);
        if (!noise)
            return std::unexpected(std::move(noise.error()));
        blendNoiseOffset = static_cast<int>(*noise);
    }
    Vec2I blockPos;
    List<WorldLayout::RegionWeighting> blockWeighting;
    List<WorldLayout::RegionWeighting> transitionWeighting;
    if (auto const& blockNoise = layout_->block_noise()) {
        auto position = blockNoise->apply(Vec2I(x, y), geometry_.size());
        if (!position)
            return std::unexpected(std::move(position.error()));
        blockPos = *position;
        auto weighting = layout_->get_weighting(blockPos[0] + blendNoiseOffset, blockPos[1]);
        if (!weighting)
            return std::unexpected(std::move(weighting.error()));
        blockWeighting = std::move(*weighting);
        weighting = layout_->get_weighting(blockPos[0], blockPos[1]);
        if (!weighting)
            return std::unexpected(std::move(weighting.error()));
        transitionWeighting = std::move(*weighting);
    } else {
        blockPos = Vec2I(x, y);
        blockWeighting = *flatWeighting;
        transitionWeighting = *flatWeighting;
    }
    if (flatWeighting->empty() || blockWeighting.empty())
        return blockInfo;
    auto const& primaryFlatWeighting = (*flatWeighting)[0];
    auto const& primaryBlockWeighting = blockWeighting[0];
    blockInfo.blockBiomeIndex = primaryBlockWeighting.region.get().blockBiomeIndex;
    blockInfo.environmentBiomeIndex = primaryFlatWeighting.region.get().environmentBiomeIndex;
    auto transition = transitionWeighting.first();
    if (!transition)
        return std::unexpected(std::move(transition.error()));
    auto threshold = templateConfig_.get_float("biomeTransitionThreshold", 0);
    if (!threshold)
        return std::unexpected(std::move(threshold.error()));
    blockInfo.biomeTransition = transition->get().weight < *threshold;
    auto biomeResult = biome(blockInfo.blockBiomeIndex);
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    if (auto const& blockBiome = *biomeResult) {
        if (!blockInfo.foregroundCave) {
            blockInfo.foreground = blockBiome->mainBlock;
            blockInfo.background = blockInfo.foreground;
        } else if (!blockInfo.backgroundCave) {
            blockInfo.background = blockBiome->mainBlock;
        }
        if (!primaryBlockWeighting.region.get().subBlockSelectorIndexes.empty()) {
            for (std::size_t i = 0; i < blockBiome->subBlocks.size(); ++i) {
                auto index = primaryBlockWeighting.region.get().subBlockSelectorIndexes.at(i);
                if (!index)
                    return std::unexpected(std::move(index.error()));
                auto selector = layout_->get_terrain_selector(index->get());
                if (!selector)
                    return std::unexpected(std::move(selector.error()));
                auto value = selector->get()->get(primaryBlockWeighting.xValue - blendNoiseOffset,
                                                  blockPos[1]);
                if (!value)
                    return std::unexpected(std::move(value.error()));
                if (*value > 0.0f) {
                    if (!blockInfo.foregroundCave) {
                        blockInfo.foreground = blockBiome->subBlocks[i];
                        blockInfo.background = blockInfo.foreground;
                    } else if (!blockInfo.backgroundCave) {
                        blockInfo.background = blockBiome->subBlocks[i];
                    }
                    break;
                }
            }
        }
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
    if (auto const& biome = *result) {
        if (mod == biome->surfacePlaceables.grassMod ||
            mod == biome->surfacePlaceables.ceilingGrassMod ||
            mod == biome->undergroundPlaceables.grassMod ||
            mod == biome->undergroundPlaceables.ceilingGrassMod)
            return biome->materialHueShift;
    }
    return MaterialHue();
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

std::expected<WorldTemplate::PotentialBiomeItems, StarException>
WorldTemplate::potential_biome_items_at(int x, int y) const {
    PotentialBiomeItems potentialBiomeItems;
    auto sampled =
        visit_natural_biome_distributions_(x, y,
                                           [&](int sampleX, int sampleY,
                                               List<BiomeItemDistribution> const& distributions,
                                               BiomePlacementArea area, BiomePlacementMode mode) {
                                               return add_potential_biome_items(sampleX, sampleY,
                                                                                potentialBiomeItems,
                                                                                distributions, area,
                                                                                mode);
                                           });
    if (!sampled)
        return std::unexpected(std::move(sampled.error()));

    return potentialBiomeItems;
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

std::expected<List<BiomeItemPlacement>, StarException>
WorldTemplate::valid_biome_items(int x, int y, PotentialBiomeItems potentialBiomeItems) const {
    auto validity = biome_item_validity_at(x, y);
    if (!validity)
        return std::unexpected(std::move(validity.error()));
    List<BiomeItemPlacement> biomeItems;
    potentialBiomeItems.append_valid(*validity, [&](BiomeItemPlacement&& item) {
        biomeItems.push_back(std::move(item));
    });

    return biomeItems;
}

std::expected<float, StarException> WorldTemplate::gravity() const {
    if (worldParameters_)
        return worldParameters_->gravity;
    return templateConfig_.get_float("defaultGravity");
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
    auto size = templateConfig_.get_float("customTerrainBlendSize");
    if (!size)
        return std::unexpected(std::move(size.error()));
    customTerrainBlendSize_ = *size;
    auto weight = templateConfig_.get_float("customTerrainBlendWeight");
    if (!weight)
        return std::unexpected(std::move(weight.error()));
    customTerrainBlendWeight_ = *weight;
    auto cacheSize = templateConfig_.get_int("blockCacheSize");
    if (!cacheSize)
        return std::unexpected(std::move(cacheSize.error()));
    blockCache_.set_capacity(*cacheSize);
    geometry_ = Vec2U(2048, 2048);
    seed_ = this->get_root_().random().next_u64();
    return {};
}

std::expected<void, StarException> WorldTemplate::determine_world_name_() {
    if (celestialParameters_) {
        worldName_ = celestialParameters_->name();
    } else if (auto parameters = as<FloatingDungeonWorldParameters>(worldParameters_)) {
        auto definitions = this->get_root_().dungeon_definitions();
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

        auto biomeDatabase = get_root_().biome_database();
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
        auto contains = geometry_.rect_contains(region.regionBounds.padded(customTerrainBlendSize_),
                                                Vec2F(x, y));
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

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::get_block_info_(std::uint32_t x, std::uint32_t y) const {
    auto cached =
        blockCache_
            .get(Vector<std::uint32_t, 2>(x, y),
                 [&worldTemplate = *this, x,
                  y](Vector<std::uint32_t, 2>) -> std::expected<BlockInfo, StarException> {
                     BlockInfo blockInfo;

                     if (!worldTemplate.layout_)
                         return blockInfo;

                     // The environment biome is calculated with weighting based on the flat coordinates.
                     auto flatWeightingResult = worldTemplate.layout_->get_weighting(x, y);
                     if (!flatWeightingResult)
                         return std::unexpected(std::move(flatWeightingResult.error()));
                     auto const& flatWeighting = *flatWeightingResult;

                     // The block biome is calculated optionally with higher frequency noise
                     // added to prevent straight lines appearing on the boundaries of
                     // regions.

                     int blendNoiseOffset = 0;
                     if (auto const& blendNoise = worldTemplate.layout_->blend_noise()) {
                         auto noise = blendNoise->get(x, y);
                         if (!noise)
                             return std::unexpected(std::move(noise.error()));
                         blendNoiseOffset = static_cast<int>(*noise);
                     }

                     Vec2I blockPos;
                     List<WorldLayout::RegionWeighting> blockWeighting;
                     List<WorldLayout::RegionWeighting> transitionWeighting;
                     if (auto const& blockNoise = worldTemplate.layout_->block_noise()) {
                         auto position =
                             blockNoise->apply(Vec2I(x, y), worldTemplate.geometry_.size());
                         if (!position)
                             return std::unexpected(std::move(position.error()));
                         blockPos = *position;
                         auto blockWeightingResult =
                             worldTemplate.layout_->get_weighting(blockPos[0] + blendNoiseOffset,
                                                                  blockPos[1]);
                         if (!blockWeightingResult)
                             return std::unexpected(std::move(blockWeightingResult.error()));
                         blockWeighting = std::move(*blockWeightingResult);
                         auto transitionWeightingResult =
                             worldTemplate.layout_->get_weighting(blockPos[0], blockPos[1]);
                         if (!transitionWeightingResult)
                             return std::unexpected(std::move(transitionWeightingResult.error()));
                         transitionWeighting = std::move(*transitionWeightingResult);
                     } else {
                         blockPos = Vec2I(x, y);
                         blockWeighting = flatWeighting;
                         transitionWeighting = flatWeighting;
                     }

                     if (flatWeighting.empty() || blockWeighting.empty())
                         return blockInfo;

                     auto const& primaryFlatWeighting = flatWeighting[0];
                     auto const& primaryBlockWeighting = blockWeighting[0];

                     blockInfo.blockBiomeIndex = primaryBlockWeighting.region.get().blockBiomeIndex;
                     blockInfo.environmentBiomeIndex =
                         primaryFlatWeighting.region.get().environmentBiomeIndex;

                     auto transition = transitionWeighting.first();
                     if (!transition)
                         return std::unexpected(std::move(transition.error()));
                     auto threshold =
                         worldTemplate.templateConfig_.get_float("biomeTransitionThreshold", 0);
                     if (!threshold)
                         return std::unexpected(std::move(threshold.error()));
                     blockInfo.biomeTransition = transition->get().weight < *threshold;

                     float terrainSelect = 0.0f;
                     float foregroundCaveSelect = 0.0f;
                     float backgroundCaveSelect = 0.0f;

                     // Terrain weighting uses the flat weighting, and weights each selector
                     // to blend among them.
                     for (auto const& weighting : flatWeighting) {
                         if (weighting.region.get().terrainSelectorIndex !=
                             NULL_TERRAIN_SELECTOR_INDEX) {
                             auto terrainSelectorResult =
                                 worldTemplate.layout_->get_terrain_selector(
                                     weighting.region.get().terrainSelectorIndex);
                             if (!terrainSelectorResult)
                                 return std::unexpected(std::move(terrainSelectorResult.error()));
                             auto const& terrainSelector = terrainSelectorResult->get();
                             auto terrainSelectorValue = terrainSelector->get(weighting.xValue, y);
                             if (!terrainSelectorValue)
                                 return std::unexpected(std::move(terrainSelectorValue.error()));
                             float select = *terrainSelectorValue * weighting.weight;
                             terrainSelect += select;
                         }
                     }

                     // This is a bit of a cheat. Since customTerrainWeighting is always flat,
                     // there are some odd effects that come from linearly interpolating from
                     // the generally non-flat terrain sources to flat regions of space.  By
                     // using an interpolator that has an exaggerated S curve between the
                     // points, this hides some of these effects.
                     auto ctweighting = worldTemplate.custom_terrain_weighting_(x, y);
                     if (!ctweighting)
                         return std::unexpected(std::move(ctweighting.error()));
                     terrainSelect =
                         quintic2(ctweighting->second, terrainSelect, ctweighting->first);

                     if (terrainSelect > 0.0f) {
                         blockInfo.terrain = true;

                         for (auto const& weighting : flatWeighting) {
                             if (weighting.region.get().foregroundCaveSelectorIndex !=
                                 NULL_TERRAIN_SELECTOR_INDEX) {
                                 auto foregroundCaveSelectorResult =
                                     worldTemplate.layout_->get_terrain_selector(
                                         weighting.region.get().foregroundCaveSelectorIndex);
                                 if (!foregroundCaveSelectorResult)
                                     return std::unexpected(
                                         std::move(foregroundCaveSelectorResult.error()));
                                 auto const& foregroundCaveSelector =
                                     foregroundCaveSelectorResult->get();
                                 auto foregroundCaveSelectorValue =
                                     foregroundCaveSelector->get(weighting.xValue, y);
                                 if (!foregroundCaveSelectorValue)
                                     return std::unexpected(
                                         std::move(foregroundCaveSelectorValue.error()));
                                 foregroundCaveSelect +=
                                     *foregroundCaveSelectorValue * weighting.weight;
                             }

                             if (weighting.region.get().backgroundCaveSelectorIndex !=
                                 NULL_TERRAIN_SELECTOR_INDEX) {
                                 auto backgroundCaveSelectorResult =
                                     worldTemplate.layout_->get_terrain_selector(
                                         weighting.region.get().backgroundCaveSelectorIndex);
                                 if (!backgroundCaveSelectorResult)
                                     return std::unexpected(
                                         std::move(backgroundCaveSelectorResult.error()));
                                 auto const& backgroundCaveSelector =
                                     backgroundCaveSelectorResult->get();
                                 auto backgroundCaveSelectorValue =
                                     backgroundCaveSelector->get(weighting.xValue, y);
                                 if (!backgroundCaveSelectorValue)
                                     return std::unexpected(
                                         std::move(backgroundCaveSelectorValue.error()));
                                 backgroundCaveSelect +=
                                     *backgroundCaveSelectorValue * weighting.weight;
                             }
                         }

                         auto surfaceCaveAttenuationDistResult =
                             worldTemplate.templateConfig_.get_float("surfaceCaveAttenuationDist",
                                                                     0);
                         if (!surfaceCaveAttenuationDistResult)
                             return std::unexpected(
                                 std::move(surfaceCaveAttenuationDistResult.error()));
                         auto surfaceCaveAttenuationDist = *surfaceCaveAttenuationDistResult;
                         if (terrainSelect < surfaceCaveAttenuationDist) {
                             auto surfaceCaveAttenuationFactorResult =
                                 worldTemplate.templateConfig_
                                     .get_float("surfaceCaveAttenuationFactor", 1);
                             if (!surfaceCaveAttenuationFactorResult)
                                 return std::unexpected(
                                     std::move(surfaceCaveAttenuationFactorResult.error()));
                             auto surfaceCaveAttenuationFactor =
                                 *surfaceCaveAttenuationFactorResult;
                             foregroundCaveSelect -= (surfaceCaveAttenuationDist - terrainSelect) *
                                                     surfaceCaveAttenuationFactor;
                             backgroundCaveSelect -= (surfaceCaveAttenuationDist - terrainSelect) *
                                                     surfaceCaveAttenuationFactor;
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
                         auto biomeResult = worldTemplate.biome(blockInfo.blockBiomeIndex);
                         if (!biomeResult)
                             return std::unexpected(std::move(biomeResult.error()));
                         if (auto const& blockBiome = *biomeResult) {
                             if (!blockInfo.foregroundCave) {
                                 blockInfo.foreground = blockBiome->mainBlock;
                                 blockInfo.background = blockInfo.foreground;
                             } else if (!blockInfo.backgroundCave) {
                                 blockInfo.background = blockBiome->mainBlock;
                             }

                             // subBlock, foregroundOre, and backgroundOre selectors can be empty
                             // if they are not enabled, otherwise they will always have the
                             // correct count

                             if (!primaryBlockWeighting.region.get()
                                      .subBlockSelectorIndexes.empty()) {
                                 for (std::size_t i = 0; i < blockBiome->subBlocks.size(); ++i) {
                                     auto index = primaryBlockWeighting.region.get()
                                                      .subBlockSelectorIndexes.at(i);
                                     if (!index)
                                         return std::unexpected(std::move(index.error()));
                                     auto selectorResult =
                                         worldTemplate.layout_->get_terrain_selector(index->get());
                                     if (!selectorResult)
                                         return std::unexpected(std::move(selectorResult.error()));
                                     auto const& selector = selectorResult->get();
                                     auto select = selector->get(primaryBlockWeighting.xValue -
                                                                     blendNoiseOffset,
                                                                 blockPos[1]);
                                     if (!select)
                                         return std::unexpected(std::move(select.error()));
                                     if (*select > 0.0f) {
                                         if (!blockInfo.foregroundCave) {
                                             blockInfo.foreground = blockBiome->subBlocks[i];
                                             blockInfo.background = blockInfo.foreground;
                                         } else if (!blockInfo.backgroundCave) {
                                             blockInfo.background = blockBiome->subBlocks[i];
                                         }

                                         break;
                                     }
                                 }
                             }

                             if (!blockInfo.foregroundCave &&
                                 !primaryBlockWeighting.region.get()
                                      .foregroundOreSelectorIndexes.empty()) {
                                 for (std::size_t i = 0; i < blockBiome->ores.size(); ++i) {
                                     auto index = primaryBlockWeighting.region.get()
                                                      .foregroundOreSelectorIndexes.at(i);
                                     if (!index)
                                         return std::unexpected(std::move(index.error()));
                                     auto selectorResult =
                                         worldTemplate.layout_->get_terrain_selector(index->get());
                                     if (!selectorResult)
                                         return std::unexpected(std::move(selectorResult.error()));
                                     auto const& selector = selectorResult->get();
                                     auto select = selector->get(x, y);
                                     if (!select)
                                         return std::unexpected(std::move(select.error()));
                                     if (*select > 0.0f) {
                                         blockInfo.foregroundMod = blockBiome->ores[i].first;
                                         break;
                                     }
                                 }
                             }

                             if (!blockInfo.backgroundCave &&
                                 !primaryBlockWeighting.region.get()
                                      .backgroundOreSelectorIndexes.empty()) {
                                 for (std::size_t i = 0; i < blockBiome->ores.size(); ++i) {
                                     auto index = primaryBlockWeighting.region.get()
                                                      .backgroundOreSelectorIndexes.at(i);
                                     if (!index)
                                         return std::unexpected(std::move(index.error()));
                                     auto selectorResult =
                                         worldTemplate.layout_->get_terrain_selector(index->get());
                                     if (!selectorResult)
                                         return std::unexpected(std::move(selectorResult.error()));
                                     auto const& selector = selectorResult->get();
                                     auto select = selector->get(x, y);
                                     if (!select)
                                         return std::unexpected(std::move(select.error()));
                                     if (*select > 0.0f) {
                                         blockInfo.backgroundMod = blockBiome->ores[i].first;
                                         break;
                                     }
                                 }
                             }
                         }
                     }

                     return blockInfo;
                 });
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    return cached->get();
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
