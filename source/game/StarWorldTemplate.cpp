import star.json;
import star.json_codec;
import star.json_extra;
import star.json_schema;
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
import star.generation_profile;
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
    if (auto initialized = result->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    result->geometry_ = size;
    return result;
}

std::expected<std::shared_ptr<WorldTemplate>, StarException>
WorldTemplate::create(Root& root, CelestialCoordinate const& celestialCoordinate,
                      std::shared_ptr<CelestialDatabase> const& celestialDatabase) {
    auto result = std::shared_ptr<WorldTemplate>(new WorldTemplate(root));
    if (auto initialized = result->initialize_(); !initialized)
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
    if (auto generated = result->finish_generation_(); !generated)
        return std::unexpected(std::move(generated.error()));
    return result;
}

std::expected<std::shared_ptr<WorldTemplate>, StarException>
WorldTemplate::create(Root& root,
                      std::shared_ptr<VisitableWorldParameters const> const& worldParameters,
                      SkyParameters const& skyParameters, std::uint64_t seed) {
    auto result = std::shared_ptr<WorldTemplate>(new WorldTemplate(root));
    if (auto initialized = result->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (!worldParameters)
        return std::unexpected(
            StarException("Cannot create WorldTemplate from non-visitable world"));
    result->worldParameters_ = worldParameters;
    result->skyParameters_ = skyParameters;
    result->seed_ = seed;
    if (auto generated = result->finish_generation_(); !generated)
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

    if (auto name = determine_world_name_(); !name)
        return name;
    return set_world_parameters(std::move(worldParameters_));
}

namespace {
template <typename Region>
constexpr auto CUSTOM_TERRAIN_SCHEMA = json_schema(
    json_fields::required("region", &Region::region),
    json_fields::required("solid", &Region::solid));
}  // namespace

std::expected<std::shared_ptr<WorldTemplate>, StarException>
WorldTemplate::create_from_config(Root& root, Json const& worldConfig,
                                  std::optional<InstanceConfig> instance) {
    auto hasSeed = worldConfig.contains("seed");
    if (!hasSeed)
        return std::unexpected(std::move(hasSeed.error()));
    std::uint64_t seed;
    if (*hasSeed) {
        auto configured = worldConfig.get<std::uint64_t>("seed");
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        seed = *configured;
    } else {
        seed = root.random().next_u64();
    }

    auto type = worldConfig.get<String>("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    std::expected<std::shared_ptr<VisitableWorldParameters>, StarException> parameters;
    if (auto terrestrial = type->equals_ignore_case("Terrestrial"); !terrestrial) {
        return std::unexpected(std::move(terrestrial.error()));
    } else if (*terrestrial) {
        auto planetType = worldConfig.get<String>("planetType");
        if (!planetType)
            return std::unexpected(std::move(planetType.error()));
        auto planetSize = worldConfig.get<String>("planetSize");
        if (!planetSize)
            return std::unexpected(std::move(planetSize.error()));
        parameters = generate_terrestrial_world_parameters(root, *planetType, *planetSize, seed);
    } else if (auto asteroids = type->equals_ignore_case("Asteroids"); !asteroids) {
        return std::unexpected(std::move(asteroids.error()));
    } else if (*asteroids) {
        parameters = generate_asteroids_world_parameters(root, seed);
    } else if (auto floating = type->equals_ignore_case("FloatingDungeon"); !floating) {
        return std::unexpected(std::move(floating.error()));
    } else if (*floating) {
        auto dungeon = worldConfig.get<String>("dungeonWorld");
        if (!dungeon)
            return std::unexpected(std::move(dungeon.error()));
        parameters = generate_floating_dungeon_world_parameters(root, *dungeon);
    } else {
        if (instance)
            return std::unexpected(instance->unknownType(*type));
        return std::unexpected(StarException::format("Unknown world type: '{}'\n", *type));
    }
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));

    auto& world = **parameters;
    if (instance) {
        if (instance->level)
            world.threatLevel = *instance->level;
        // An explicit null beamUpRule is invalid in an instance, absent in Lua.
        using namespace json_fields;
        static constexpr auto RULES =
            json_read_schema(read_if_present("beamUpRule", &VisitableWorldParameters::beamUpRule,
                                             enum_codec<BEAM_UP_RULE_NAMES>().decode),
                             read_defaulted("disableDeathDrops",
                                            &VisitableWorldParameters::disableDeathDrops, false));
        if (auto read = RULES.read_into(worldConfig, world); !read)
            return std::unexpected(std::move(read.error()));
    } else {
        auto level = worldConfig.opt<float>("level");
        if (!level)
            return std::unexpected(std::move(level.error()));
        if (*level)
            world.threatLevel = **level;
        auto beamUpRule = worldConfig.opt<String>("beamUpRule");
        if (!beamUpRule)
            return std::unexpected(std::move(beamUpRule.error()));
        if (*beamUpRule) {
            auto rule = enum_value<BEAM_UP_RULE_NAMES>(**beamUpRule);
            if (!rule)
                return std::unexpected(std::move(rule.error()));
            world.beamUpRule = *rule;
        }
        auto disableDeathDrops = worldConfig.get<bool>("disableDeathDrops", false);
        if (!disableDeathDrops)
            return std::unexpected(std::move(disableDeathDrops.error()));
        world.disableDeathDrops = *disableDeathDrops;
    }
    auto skyConfig = worldConfig.get("skyParameters", Json());
    if (!skyConfig)
        return std::unexpected(std::move(skyConfig.error()));
    auto sky = SkyParameters::create(*skyConfig);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    return create(root, *parameters, *sky, seed);
}

std::expected<std::shared_ptr<WorldTemplate>, StarException>
WorldTemplate::create(Root& root, Json const& store) {
    auto result = std::shared_ptr<WorldTemplate>(new WorldTemplate(root));
    if (auto initialized = result->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    // A legacy planet keeps its original surface even in unexplored sectors.
    auto version = store.get("terrainSamplingVersion", Json(0));
    if (!version)
        return std::unexpected(std::move(version.error()));
    if (!version->is_type(Json::Type::Int) || (*version != 0 && *version != 1 && *version != 2))
        return std::unexpected(StarException("Unknown terrain sampling version"));
    result->terrainSamplingVersion_ = *version == 2 ? 2 : *version == 1 ? 1 : 0;
    using namespace json_fields;
    constexpr auto FIELDS =
        json_read_schema(read_optional("celestialParameters", &WorldTemplate::celestialParameters_,
                                       [](Json const& value) {
                                           return CelestialParameters::create(value);
                                       }),
                         read_defaulted("worldParameters", &WorldTemplate::worldParameters_, {},
                                        disk_load_visitable_world_parameters),
                         read_required("skyParameters", &WorldTemplate::skyParameters_,
                                       [](Json const& value) {
                                           return SkyParameters::create(value);
                                       }),
                         read_required("seed", &WorldTemplate::seed_),
                         read_required("size", &WorldTemplate::geometry_, json_decode<Vec2U>),
                         read_defaulted("regionData", &WorldTemplate::layout_, {},
                                        [](Json const& value, Root& context) {
                                            return WorldLayout::create(context, value);
                                        }));
    if (auto read = FIELDS.read_into(store, *result, root); !read)
        return std::unexpected(std::move(read.error()));

    auto customRegions = store.get<JsonArray>("customTerrainRegions", JsonArray());
    if (!customRegions)
        return std::unexpected(std::move(customRegions.error()));
    for (auto const& config : *customRegions) {
        CustomTerrainRegion region;
        if (auto read = CUSTOM_TERRAIN_SCHEMA<CustomTerrainRegion>.read_into(config, region); !read)
            return std::unexpected(std::move(read.error()));
        result->append_custom_terrain_region_(std::move(region.region), region.solid);
    }
    if (auto name = result->determine_world_name_(); !name)
        return std::unexpected(std::move(name.error()));
    if (auto weather = result->set_world_parameters(std::move(result->worldParameters_)); !weather)
        return std::unexpected(std::move(weather.error()));
    return result;
}

std::expected<Json, StarException> WorldTemplate::store() const {
    Json celestial;
    if (celestialParameters_) {
        auto stored = celestialParameters_->disk_store();
        if (!stored)
            return stored;
        celestial = std::move(*stored);
    }
    auto parameters = disk_store_visitable_world_parameters(worldParameters_);
    if (!parameters)
        return parameters;
    auto sky = skyParameters_.to_json();
    if (!sky)
        return sky;
    Json regionData;
    if (layout_) {
        auto stored = layout_->to_json();
        if (!stored)
            return stored;
        regionData = std::move(*stored);
    }
    return JsonObject{{"celestialParameters", std::move(celestial)},
                      {"terrainSamplingVersion", terrainSamplingVersion_},
                      {"worldParameters", std::move(*parameters)},
                      {"skyParameters", std::move(*sky)},
                      {"seed", seed_},
                      {"size", json_from_vec2u(geometry_.size())},
                      {"regionData", std::move(regionData)},
                      {"customTerrainRegions",
                       transform<JsonArray>(customTerrainRegions_,
                                            [](CustomTerrainRegion const& region) {
                                                return CUSTOM_TERRAIN_SCHEMA<CustomTerrainRegion>
                                                    .encode_infallible(region);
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

std::shared_ptr<WorldLayout const> WorldTemplate::world_layout() const {
    return layout_;
}

std::shared_ptr<WorldTemplate const> WorldTemplate::generation_snapshot() const {
    return std::make_shared<WorldTemplate const>(GenerationSnapshotKey{}, *this);
}

// Deliberately bypass initialize_(): its asset reads and seed draw belong to
// world creation. Keep the decoded settings, including any deferred errors.
WorldTemplate::WorldTemplate(GenerationSnapshotKey, WorldTemplate const& source)
    : root_(source.root_),
      templateConfig_(source.templateConfig_),
      terrainSamplingVersion_(source.terrainSamplingVersion_),
      customTerrainBlendSize_(source.customTerrainBlendSize_),
      customTerrainBlendWeight_(source.customTerrainBlendWeight_),
      biomeTransitionThreshold_(source.biomeTransitionThreshold_),
      surfaceCaveAttenuationDist_(source.surfaceCaveAttenuationDist_),
      surfaceCaveAttenuationFactor_(source.surfaceCaveAttenuationFactor_),
      worldParameters_(source.worldParameters_),
      seed_(source.seed_),
      geometry_(source.geometry_),
      // Own the topology; share immutable regions, biomes and synchronized selectors.
      layout_(source.layout_ ? std::make_shared<WorldLayout>(*source.layout_) : nullptr),
      customTerrainRegions_(source.customTerrainRegions_),
      pageWidth_(source.pageWidth_),
      pageHeight_(source.pageHeight_),
      blockRevision_(source.blockRevision_) {
    // Cover the lookahead and its surface probes without a second world-sized cache.
    blockPages_.set_capacity(std::min<std::size_t>(32, source.blockPages_.capacity()));
}

void WorldTemplate::commit_world_parameters_(WorldParametersUpdate&& update) {
    worldParameters_ = std::move(update.parameters);
    ambientOverride_ = std::move(update.ambientOverride);
    musicOverride_ = std::move(update.musicOverride);
    weatherDomains_ = std::move(update.weatherDomains);
    weatherLayers_ = std::move(update.weatherLayers);
    // Parameter-dependent generation hints expire, but block density is unchanged.
    ++blockRevision_;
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
    // A retained mutable alias must not bypass revision tracking or edit a snapshot.
    layout_ = newLayout.use_count() > 1 ? std::make_shared<WorldLayout>(*newLayout)
                                        : std::move(newLayout);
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
        return static_cast<float>(terrestrialParameters->surfaceLayer.layerBaseHeight);
    return static_cast<float>(geometry_.size()[1]) / 2.0f;
}

float WorldTemplate::underground_level() const {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_))
        return static_cast<float>(terrestrialParameters->surfaceLayer.layerMinHeight);
    else if (auto floatingDungeonParameters = as<FloatingDungeonWorldParameters>(worldParameters_))
        return static_cast<float>(floatingDungeonParameters->dungeonUndergroundLevel);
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
    if (!std::in_range<int>(*radius) || !std::in_range<int>(*height))
        return std::unexpected(StarException("Player start clearance outside tile range"));
    BlockSampler samples(*this);
    for (std::int64_t i = 0; i < *tries; ++i) {
        auto searchRegion = this->get_root_().random().sample_ref(playerStartSearchRegions);
        if (!searchRegion)
            return std::unexpected(std::move(searchRegion.error()));
        auto randomX = this->get_root_().random().uniform_int(searchRegion->get().x_min(),
                                                              searchRegion->get().x_max());
        if (!randomX)
            return std::unexpected(std::move(randomX.error()));
        // uniform_int is bounded by the signed tile endpoints of the search rectangle.
        int x = static_cast<int>(*randomX);
        for (int y = searchRegion->get().y_max(); y > searchRegion->get().y_min();) {
            --y;
            auto block = samples.read_(x, y);
            if (!block)
                return std::unexpected(std::move(block.error()));
            if (!block->terrain)
                continue;
            auto above = samples.read_(x, y + 1);
            if (!above)
                return std::unexpected(std::move(above.error()));
            if (!above->terrain) {
                auto left = x - *radius, right = x + *radius, top = y + *height;
                if (!std::in_range<int>(left) || !std::in_range<int>(right) ||
                    !std::in_range<int>(top))
                    return std::unexpected(StarException("Player start bounds outside tile range"));
                auto outside = is_outside(RectI(static_cast<int>(left), y + 1,
                                                static_cast<int>(right), static_cast<int>(top)));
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
    clear_block_cache_(std::span(customTerrainRegions_).last(1));
}

void WorldTemplate::add_custom_space_region(PolyF poly) {
    append_custom_terrain_region_(std::move(poly), false);
    clear_block_cache_(std::span(customTerrainRegions_).last(1));
}

void WorldTemplate::append_custom_terrain_region_(PolyF&& poly, bool solid) {
    // Prepare the same wrapped tests for live marks and restored foundations.
    auto center = poly.center();
    auto bounds = geometry_.split_rect(poly.bounding_box().padded(customTerrainBlendSize_));
    customTerrainRegions_.push_back({.region = std::move(poly),
                                     .center = center,
                                     .paddedBounds = std::move(bounds),
                                     .solid = solid});
}

void WorldTemplate::clear_custom_terrains() {
    clear_block_cache_(customTerrainRegions_);
    customTerrainRegions_.clear();
}

namespace {

std::expected<void, StarException> pad_biome_preview(List<RectI>& regions, float const& blendSize) {
    auto padding = std::ceil(blendSize);
    constexpr float LIMIT = -static_cast<float>(std::numeric_limits<int>::min());
    if (!is_finite(padding) || padding < -LIMIT || padding >= LIMIT)
        return std::unexpected(StarException("Biome blend padding outside tile range"));
    auto offset = static_cast<std::int64_t>(padding);
    for (auto& rect : regions) {
        if (!std::in_range<int>(rect.x_min() - offset) ||
            !std::in_range<int>(rect.y_min() - offset) ||
            !std::in_range<int>(rect.x_max() + offset) ||
            !std::in_range<int>(rect.y_max() + offset))
            return std::unexpected(StarException("Biome preview bounds outside tile range"));
        rect = rect.padded(static_cast<int>(offset));
    }
    return {};
}

}  // namespace

std::expected<List<RectI>, StarException>
WorldTemplate::preview_add_biome_region(Vec2I const& position, int width) {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(worldParameters_)) {
        if (!layout_)
            return std::unexpected(StarException("Cannot add a biome region without a layout"));
        auto regionRects = layout_->preview_add_biome_region(position, width);
        if (!regionRects)
            return regionRects;
        if (auto padded = pad_biome_preview(*regionRects, terrestrialParameters->blendSize);
            !padded)
            return std::unexpected(std::move(padded.error()));
        return std::move(*regionRects);
    }
    if (auto logged =
            this->get_root_().logger().error("Cannot add biome region to non-terrestrial world!");
        !logged)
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
            return regionRects;
        if (auto padded = pad_biome_preview(*regionRects, terrestrialParameters->blendSize);
            !padded)
            return std::unexpected(std::move(padded.error()));
        return std::move(*regionRects);
    }
    if (auto logged = this->get_root_().logger().error(
            "Cannot expand biome region on non-terrestrial world!");
        !logged)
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
        if (auto added = layout_->add_biome_region(*terrestrialParameters, seed_, position,
                                                   biomeName, subBlockSelector, width);
            !added)
            return added;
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
        if (auto expanded = layout_->expand_biome_region(position, newWidth); !expanded)
            return expanded;
        clear_block_cache_();
        return {};
    }
    return this->get_root_().logger().error("Cannot expand biome region on non-terrestrial world!");
}

std::expected<void, StarException>
WorldTemplate::set_layer_environment_biome(Vec2I const& position) {
    if (!layout_)
        return std::unexpected(StarException("Cannot set an environment biome without a layout"));
    if (auto changed = layout_->set_layer_environment_biome(position); !changed)
        return changed;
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
                if (!geometry.width())
                    return std::unexpected(
                        StarException("Cannot place dungeons in a zero-width world"));
                auto dungeonSpacing =
                    static_cast<std::uint32_t>(geometry.width() / layer.dungeons.size());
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
            if (auto added = addLayerDungeons(terrestrialParameters->spaceLayer); !added)
                return std::unexpected(std::move(added.error()));
        }
        {
            if (auto added = addLayerDungeons(terrestrialParameters->atmosphereLayer); !added)
                return std::unexpected(std::move(added.error()));
        }
        {
            if (auto added = addLayerDungeons(terrestrialParameters->surfaceLayer); !added)
                return std::unexpected(std::move(added.error()));
        }
        {
            if (auto added = addLayerDungeons(terrestrialParameters->subsurfaceLayer); !added)
                return std::unexpected(std::move(added.error()));
        }
        for (auto const& ul : terrestrialParameters->undergroundLayers) {
            if (auto added = addLayerDungeons(ul); !added)
                return std::unexpected(std::move(added.error()));
        }
        {
            if (auto added = addLayerDungeons(terrestrialParameters->coreLayer); !added)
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
    using Window = std::optional<std::reference_wrapper<WorldLayout::SamplingWindow>>;

    static WorldLayout::RegionWeightings weights_(WorldLayout const& layout, Vec2I pos,
                                                  Window window) {
        return window ? window->get().get_weighting(layout, pos[0], pos[1])
                      : layout.get_weighting(pos[0], pos[1]);
    }
public:
    BlockWeightingSamples(WorldLayout const& layout, Vec2I flatPos, Vec2I blockPos,
                          Vec2I blendedPos, int blendNoiseOffset, Window window)
        : block_(blendedPos == flatPos ? Flat : Blended),
          transition_(blockPos == flatPos      ? Flat
                      : blockPos == blendedPos ? block_
                                               : Displaced),
          samples_{weights_(layout, flatPos, window),
                   block_ == Blended ? weights_(layout, blendedPos, window)
                                     : WorldLayout::RegionWeightings{},
                   transition_ == Displaced ? weights_(layout, blockPos, window)
                                            : WorldLayout::RegionWeightings{}},
          blockPos(blockPos),
          blendNoiseOffset(blendNoiseOffset) {}

    // Blend noise uses the original coordinate type; cached queries supply unsigned tiles.
    template <typename Coordinate>
    [[nodiscard]] static std::expected<BlockWeightingSamples, StarException>
    sample(WorldLayout const& layout, Coordinate x, Coordinate y, Vec2U const& worldSize,
           Window window = {}) {
        int blendNoiseOffset = 0;
        if (auto const& blendNoise = layout.blend_noise()) {
            auto noise = blendNoise->get(x, y);
            if (!noise)
                return std::unexpected(std::move(noise.error()));
            constexpr float LIMIT = -static_cast<float>(std::numeric_limits<int>::min());
            if (!is_finite(*noise) || *noise < -LIMIT || *noise >= LIMIT)
                return std::unexpected(StarException("Blend noise offset outside tile range"));
            blendNoiseOffset = static_cast<int>(*noise);
        }

        Vec2I flatPos(x, y);
        auto blockPos = flatPos;
        auto blendedPos = flatPos;
        if (auto const& blockNoise = layout.block_noise()) {
            auto position = window ? window->get().apply(*blockNoise, flatPos, worldSize)
                                   : blockNoise->apply(flatPos, worldSize);
            if (!position)
                return std::unexpected(std::move(position.error()));
            blockPos = *position;
            auto blendedX = static_cast<std::int64_t>(blockPos[0]) + blendNoiseOffset;
            if (!std::in_range<int>(blendedX))
                return std::unexpected(StarException("Blended block outside tile range"));
            blendedPos = Vec2I(static_cast<int>(blendedX), blockPos[1]);
        }

        return std::expected<BlockWeightingSamples, StarException>(std::in_place, layout, flatPos,
                                                                   blockPos, blendedPos,
                                                                   blendNoiseOffset, window);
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
        auto x = static_cast<std::int64_t>(weighting.xValue) - samples.blendNoiseOffset;
        if (!std::in_range<int>(x))
            return std::unexpected(StarException("Sub-block sample outside tile range"));
        auto selected = first_positive_selector(layout, indexes, biome.subBlocks.size(),
                                                static_cast<int>(x), samples.blockPos[1]);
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
        if (auto selected = select_block_materials(blockInfo, *layout_, *blockBiome,
                                                   primaryBlockWeighting, *samples);
            !selected)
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
    BlockSampler samples(*this);
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        for (int y = region.y_min(); y < region.y_max(); ++y) {
            auto block = samples.block_info(x, y);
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

std::expected<WorldTemplate::BiomeItemSites, StarException>
WorldTemplate::biome_item_sites_at(Vec2I position) const {
    return BlockSampler(*this).biome_item_sites_at(position);
}

std::expected<WorldTemplate::BiomeItemSites, StarException>
WorldTemplate::BlockSampler::biome_item_sites_at(Vec2I position) {
    return biome_item_sites_at(position, 0, {});
}

std::expected<WorldTemplate::BiomeItemSites, StarException>
WorldTemplate::BlockSampler::biome_item_sites_at(Vec2I position, int bottom,
                                                 std::span<BlockInfo const> column) {
    BiomeItemSites sites;
    int y = position[1];
    auto const& world = reader_.world;
    if (!world.layout_ || y <= 0 || y >= static_cast<int>(world.geometry_.height()) - 1)
        return sites;
    auto sample = [&](int row) -> std::expected<BlockInfo, StarException> {
        auto index = static_cast<unsigned>(row) - static_cast<unsigned>(bottom);
        if (index < column.size())
            return column[index];
        return read_(world.geometry_.xwrap(position[0]), row);
    };
    auto block = sample(y);
    if (!block)
        return std::unexpected(std::move(block.error()));
    if (block->biomeTransition)
        return sites;

    if (block->oceanLiquid != EMPTY_LIQUID_ID && y == block->oceanLiquidLevel)
        sites.ocean = block->blockBiomeIndex;
    if (block->terrain && !block->foregroundCave)
        return sites;

    if (block->terrain) {
        if (!block->backgroundCave)
            sites.caveBackground = block->blockBiomeIndex;
        auto above = sample(y + 1);
        if (!above)
            return std::unexpected(std::move(above.error()));
        if (!above->biomeTransition && above->terrain && !above->foregroundCave)
            sites.caveCeiling = above->blockBiomeIndex;
    }
    auto below = sample(y - 1);
    if (!below)
        return std::unexpected(std::move(below.error()));
    if (!below->biomeTransition && below->terrain && !below->foregroundCave) {
        if (block->terrain)
            sites.caveFloor = below->blockBiomeIndex;
        else
            sites.surface = below->blockBiomeIndex;
    }
    return sites;
}

template <typename Item>
std::expected<void, StarException>
WorldTemplate::append_items_(Vec2I position, BiomeItemSites const& sites, List<Item>& output,
                             std::size_t queueOrder,
                             std::span<BiomeItemDistribution const> queued) const {
    constexpr bool MICRO = std::same_as<Item, MicroDungeonItem>;
    auto sample = [&](BiomeIndex index, BiomePlacementArea area,
                      BiomePlacementMode mode) -> std::expected<void, StarException> {
        auto distributions = queued;
        if (!queueOrder) {
            if (index == NULL_BIOME_INDEX)
                return {};
            auto biome = layout_->get_biome(index);
            if (!biome)
                return std::unexpected(std::move(biome.error()));
            auto const& placeables = area == BiomePlacementArea::Surface
                                         ? biome->get()->surfacePlaceables
                                         : biome->get()->undergroundPlaceables;
            distributions = placeables.itemDistributions;
        }

        for (auto const& distribution : distributions) {
            if (distribution.mode() != mode)
                continue;
            if (MICRO ? !distribution.can_place_micro_dungeon()
                      : !distribution.can_place_decoration())
                continue;
            auto item = distribution.item_at(position[0], position[1]);
            if (!item)
                return std::unexpected(std::move(item.error()));
            if (!*item)
                continue;
            auto const& value = (**item).get();
            if constexpr (MICRO) {
                if (auto names = std::get_if<MicroDungeonNames>(&value))
                    output.emplace_back(position, distribution.priority(), names->names,
                                        queueOrder);
            } else if (!std::holds_alternative<MicroDungeonNames>(value)) {
                output.emplace_back(value, position, distribution.priority());
            }
        }
        return {};
    };

    // Match the old bucket append order, not the old sampling order.
    using enum BiomePlacementArea;
    using enum BiomePlacementMode;
    if (sites.surface)
        if (auto result = sample(*sites.surface, Surface, Floor); !result)
            return result;
    if (sites.caveFloor)
        if (auto result = sample(*sites.caveFloor, Underground, Floor); !result)
            return result;
    if (sites.caveCeiling)
        if (auto result = sample(*sites.caveCeiling, Underground, Ceiling); !result)
            return result;
    if (sites.caveBackground)
        if (auto result = sample(*sites.caveBackground, Underground, Background); !result)
            return result;
    if (sites.ocean)
        return sample(*sites.ocean, Surface, Ocean);
    return {};
}

std::expected<void, StarException>
WorldTemplate::append_decorations(Vec2I position, BiomeItemSites const& sites,
                                  List<BiomeItemPlacement>& output) const {
    position[0] = geometry_.xwrap(position[0]);
    return append_items_(position, sites, output, 0, {});
}

std::expected<void, StarException>
WorldTemplate::append_micro_dungeons(Vec2I position, BiomeItemSites const& sites,
                                     List<MicroDungeonItem>& output, std::size_t queueOrder,
                                     std::span<BiomeItemDistribution const> queued) const {
    if (!queueOrder)
        position[0] = geometry_.xwrap(position[0]);
    return append_items_(position, sites, output, queueOrder, queued);
}

std::expected<List<BiomeItemPlacement>, StarException>
WorldTemplate::surface_decorations(Vec2I position) const {
    // Explicit dungeon brushes request a surface even when the unmodified
    // template would not have one at the painted tile.
    List<BiomeItemPlacement> items;
    if (!layout_ || position[1] <= 0 || position[1] >= static_cast<int>(geometry_.height()) - 1)
        return items;
    auto index = block_biome_index(position[0], position[1] - 1);
    if (!index)
        return std::unexpected(std::move(index.error()));
    BiomeItemSites sites;
    sites.surface = *index;
    if (auto result = append_decorations(position, sites, items); !result)
        return std::unexpected(std::move(result.error()));
    return items;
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
    // Keep complete pages within the configured tile budget, even for a
    // one-tile cache. Narrow pages first to preserve vertical locality.
    static_assert(std::has_single_bit(WORLD_SECTOR_SIZE));
    auto capacity = static_cast<std::size_t>(std::max<std::int64_t>(1, *cacheSize));
    while (std::size_t{pageWidth_} * pageHeight_ > capacity) {
        if (pageWidth_ > 1)
            pageWidth_ /= 2;
        else
            pageHeight_ /= 2;
    }
    blockPages_.set_capacity(capacity / (std::size_t{pageWidth_} * pageHeight_));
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
    if (customTerrainRegions_.empty())
        return std::pair(0.0f, 0.0f);

    Vec2F const point(static_cast<float>(x), static_cast<float>(y));
    auto wrapped = geometry_.xwrap(point);
    float minimumDistance = std::numeric_limits<float>::max();
    float finalSolidWeight = 0.0f;
    float totalWeight = 0.0f;

    for (auto const& region : customTerrainRegions_) {
        if (!region.paddedBounds)
            return std::unexpected(region.paddedBounds.error());
        if (std::ranges::none_of(*region.paddedBounds,
                                 [&](RectF const& bounds) { return bounds.contains(wrapped); }))
            continue;

        float distance = region.region.distance(geometry_.nearest_to(region.center, point));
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

void WorldTemplate::clear_block_cache_(std::span<CustomTerrainRegion const> changed) {
    generation::DetailScope profile(generation::Detail::CacheClear);
    std::lock_guard lock(blockMutex_);
    ++blockRevision_;
    if (changed.empty()) {
        blockPages_.clear();
        return;
    }

    // Marks change only the sampled tile, not its neighbors. Writers run between
    // sampling passes; the new revision also retires pins to already evicted pages.
    blockPages_.erase_if([&](Vec2U const& origin, auto const& cells) {
        // Page keys use unsigned arithmetic even for samples below the world.
        auto sample = [](unsigned coordinate) {
            return static_cast<float>(static_cast<int>(coordinate));
        };
        RectF page(sample(origin[0]), sample(origin[1]), sample(origin[0] + pageWidth_ - 1),
                   sample(origin[1] + pageHeight_ - 1));
        // The last integer columns can round to the floating-point wrap boundary.
        if (geometry_.width() && page.x_max() >= static_cast<float>(geometry_.width()))
            page.set_x_min(0);
        for (auto const& region : changed) {
            if (!region.paddedBounds)
                return true;
            for (auto const& bounds : *region.paddedBounds) {
                if (!bounds.intersects(page))
                    continue;
                if (bounds.contains(page))
                    return true;

                // Clip in sample coordinates, including signed rows below zero.
                auto bottom = 0u, top = pageHeight_;
                while (bottom < top && sample(origin[1] + bottom) < bounds.y_min())
                    ++bottom;
                while (top > bottom && sample(origin[1] + top - 1) > bounds.y_max())
                    --top;
                for (unsigned dx = 0; dx < pageWidth_; ++dx) {
                    auto x = geometry_.xwrap(sample(origin[0] + dx));
                    if (x < bounds.x_min() || x > bounds.x_max())
                        continue;
                    for (auto dy = bottom; dy < top; ++dy)
                        cells[dx * pageHeight_ + dy].state.store(BlockCell::Empty,
                                                                 std::memory_order_relaxed);
                }
            }
        }
        return false;
    });
}

void WorldTemplate::enable_sampling_profile() {
    samplingStats_.emplace();
}

WorldTemplate::SamplingStats WorldTemplate::take_sampling_stats() {
    auto stats = std::exchange(*samplingStats_, {});
    auto const bytes = sizeof(BlockCell) * pageWidth_ * pageHeight_;
    stats.residentBytes = blockPages_.size() * bytes;
    stats.capacityBytes = blockPages_.capacity() * bytes;
    return stats;
}

WorldTemplate::BlockReader::BlockReader(WorldTemplate const& world) : world(world) {
    if (world.samplingStats_)
        stats.emplace();
}

WorldTemplate::BlockReader::~BlockReader() {
    if (!stats)
        return;
    std::lock_guard lock(world.profileMutex_);
    auto& total = *world.samplingStats_;
    total.requests += stats->requests;
    total.hits += stats->hits;
    total.lookups += stats->lookups;
    total.allocations += stats->allocations;
    total.contended += stats->contended;
    total.wait += stats->wait;
    total.weighting += stats->weighting;
    total.terrain += stats->terrain;
    total.caves += stats->caves;
    total.materials += stats->materials;
    total.weightingCalls += stats->weightingCalls;
    total.weightingHits += stats->weightingHits;
    total.verticalHits += stats->verticalHits;
    total.horizontalHits += stats->horizontalHits;
    total.density8 += stats->density8;
    total.density4 += stats->density4;
    total.density2 += stats->density2;
    total.density1 += stats->density1;
    total.densityNodes += stats->densityNodes;
    total.airTiles += stats->airTiles;
    total.rockTiles += stats->rockTiles;
    total.densityRechecks += stats->densityRechecks;
    total.cave.merge(stats->cave);
}

std::expected<WorldTemplate::BlockBatch, StarException>
WorldTemplate::block_batch(Vec2I position) const {
    BlockBatch batch(*this);
    if (layout_) {
        if (auto pinned =
                BlockReader(*this).pin_page(geometry_.xwrap(position[0]), position[1], batch.pin_);
            !pinned)
            return std::unexpected(std::move(pinned.error()));
    }
    return batch;
}

bool WorldTemplate::BlockBatch::likely_warm() const {
    if (!pin_.cells || revision_ != world_.blockRevision_ ||
        world_.pageWidth_ != WORLD_SECTOR_SIZE || world_.pageHeight_ != WORLD_SECTOR_SIZE)
        return false;
    // Probe separate columns without taking the LRU lock or touching block data.
    constexpr auto SIDE = static_cast<std::ptrdiff_t>(WORLD_SECTOR_SIZE);
    for (std::ptrdiff_t i = 0; i < SIDE; i += SIDE / 4) {
        auto const& cell = pin_.cells[i * SIDE + i];
        if (cell.state.load(std::memory_order_relaxed) != BlockCell::Ready)
            return false;
    }
    return true;
}

WorldTemplate::BlockSampler::BlockSampler(BlockBatch const& batch) : BlockSampler(batch.world_) {
    if (batch.pin_.cells && batch.revision_ == revision_)
        pins_[(batch.pin_.origin[1] / WORLD_SECTOR_SIZE) % pins_.size()] = batch.pin_;
}

WorldTemplate::BlockSampler::BlockSampler(WorldTemplate const& world)
    : reader_(world),
      revision_(world.blockRevision_) {}

WorldTemplate::BlockSampler::~BlockSampler() {
    reset_window_();
}

void WorldTemplate::BlockSampler::reset_window_() {
    if (reader_.stats && scratch_) {
        auto const& window = scratch_->window;
        reader_.stats->weightingCalls += window.weightingCalls;
        reader_.stats->weightingHits += window.weightingHits;
        reader_.stats->verticalHits += window.verticalHits;
        reader_.stats->horizontalHits += window.horizontalHits;
    }
    scratch_.reset();
}

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::BlockSampler::block_info(int x, int y) {
    return read_(reader_.world.geometry_.xwrap(x), y);
}

std::size_t WorldTemplate::BlockSampler::ready_column(int x, int bottom,
                                                       std::span<BlockInfo> blocks) {
    auto const& world = reader_.world;
    if (revision_ != world.blockRevision_)
        return 0;
    auto const y = static_cast<std::uint32_t>(bottom);
    auto const& pin = pins_[(y / WORLD_SECTOR_SIZE) % pins_.size()];
    if (!pin.cells)
        return 0;
    auto dx = world.geometry_.xwrap(x) - pin.origin[0];
    auto dy = y - pin.origin[1];
    if (dx >= world.pageWidth_ || dy >= world.pageHeight_)
        return 0;
    auto count = std::min<std::size_t>(blocks.size(), world.pageHeight_ - dy);
    auto offset = dx * world.pageHeight_ + dy;
    std::size_t ready = 0;
    for (; ready < count; ++ready) {
        // count is clipped to the remaining cells in this page column.
        auto const& cell = pin.cells[static_cast<std::ptrdiff_t>(offset + ready)];
        if (cell.state.load(std::memory_order_acquire) != BlockCell::Ready)
            break;
        blocks[ready] = cell.block;
    }
    if (reader_.stats) {
        reader_.stats->requests += ready;
        reader_.stats->hits += ready;
    }
    return ready;
}

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::BlockSampler::read_(std::uint32_t x, std::uint32_t y) {
    if (revision_ != reader_.world.blockRevision_) {
        pins_ = {};
        reset_window_();
        revision_ = reader_.world.blockRevision_;
    }
    return reader_.read(x, y, pins_[(y / WORLD_SECTOR_SIZE) % pins_.size()], std::ref(*this));
}

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::get_block_info_(std::uint32_t x, std::uint32_t y) const {
    PagePin pin;
    return BlockReader(*this).read(x, y, pin, {});
}

std::expected<void, StarException>
WorldTemplate::BlockReader::pin_page(std::uint32_t x, std::uint32_t y, PagePin& pin) {
    Vec2U origin{x & ~(world.pageWidth_ - 1), y & ~(world.pageHeight_ - 1)};
    std::unique_lock lock(world.blockMutex_, std::defer_lock);
    if (stats) {
        ++stats->lookups;
        if (!lock.try_lock()) {
            ++stats->contended;
            auto start = generation::Clock::now();
            lock.lock();
            stats->wait += generation::Clock::now() - start;
        }
    } else {
        lock.lock();
    }
    auto page = world.blockPages_.get(origin, [&](auto const&) {
        if (stats)
            ++stats->allocations;
        return std::make_shared_for_overwrite<BlockCell[]>(std::size_t{world.pageWidth_} *
                                                           world.pageHeight_);
    });
    if (!page)
        return std::unexpected(std::move(page.error()));
    pin = {origin, page->get()};
    return {};
}

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::BlockReader::read(std::uint32_t x, std::uint32_t y, PagePin& pin,
                                 std::optional<std::reference_wrapper<BlockSampler>> batch) {
    if (!world.layout_)
        return BlockInfo{};
    if (stats)
        ++stats->requests;
    // Unsigned subtraction also rejects coordinates below the page origin.
    if (!pin.cells || x - pin.origin[0] >= world.pageWidth_ ||
        y - pin.origin[1] >= world.pageHeight_) {
        if (auto pinned = pin_page(x, y, pin); !pinned)
            return std::unexpected(std::move(pinned.error()));
    }

    auto& cell = pin.cells[(x - pin.origin[0]) * world.pageHeight_ + (y - pin.origin[1])];
    if (cell.state.load(std::memory_order_acquire) == BlockCell::Ready) {
        if (stats)
            ++stats->hits;
        return cell.block;
    }

    std::optional<std::reference_wrapper<SamplingScratch>> scratch;
    if (batch) {
        auto& local = batch->get().scratch_;
        if (!local)
            local.emplace();
        scratch = std::ref(*local);
    }
    auto computed = world.sample_block_info_(*world.layout_, x, y, scratch, stats);
    if (!computed)
        return computed;

    // Publish once. Racing readers can return their own identical result;
    // neither a failed sample nor an in-progress write is ever consumed.
    auto empty = BlockCell::Empty;
    if (cell.state.compare_exchange_strong(empty, BlockCell::Publishing,
                                           std::memory_order_relaxed)) {
        cell.block = *computed;
        cell.state.store(BlockCell::Ready, std::memory_order_release);
    }
    return computed;
}

void WorldTemplate::DensityPatch::reset(TerrainSelectorIndex selector, int x, int y) {
    index = selector;
    left = x;
    bottom = y;
    ready = split = 0;
    leaves.fill(0);
}

std::optional<float> WorldTemplate::DensityPatch::sample(TerrainSelector const& field, int x, int y,
                                                         float attenuation, bool single,
                                                         std::span<DensityCorner> corners,
                                                         std::optional<SamplingStats>& stats) {
    auto const dx = x - left, dy = y - bottom;
    auto const tile = dx * 8 + dy;
    auto node = [&](int u, int v) -> bool {
        auto const slot = (u / 2) * 5 + v / 2;
        auto const bit = 1u << slot;
        if (ready & bit)
            return true;
        auto compute = [&] {
            // A speculative corner may be outside the requested region. On
            // failure let the original selector decide at the actual coordinate.
            auto density = field.continuous(static_cast<float>(std::int64_t{left} + u),
                                            static_cast<float>(std::int64_t{bottom} + v));
            if (!density || !is_finite(*density))
                return false;
            nodes[slot] = *density;
            if (stats)
                ++stats->densityNodes;
            return true;
        };
        if (!corners.empty() && (u | v) % 8 == 0) {
            int col = left / 8 + u / 8, row = bottom / 8 + v / 8;
            auto key = unsigned(col) * 11u + unsigned(row) + index * 7u;
            auto& vertex = corners[key % corners.size()];
            if (vertex.index == index && vertex.x == col && vertex.y == row) {
                nodes[slot] = vertex.value;
            } else {
                if (!compute())
                    return false;
                vertex = {index, col, row, nodes[slot]};
            }
        } else if (!compute()) {
            return false;
        }
        ready |= bit;
        return true;
    };
    auto at = [&](int u, int v) { return nodes[(u / 2) * 5 + v / 2]; };

    // A signed stride marks whole air/rock runs outside the attenuation band.
    // Other leaves store just their stride. 1 is exact, 0 is unvisited.
    constexpr int UNIFORM = 16;
    if (!leaves[tile]) {
        for (int step = 8; step >= 2; step /= 2) {
            int u = dx & -step, v = dy & -step;
            // One bit for the root and one for each 4x4 quadrant.
            auto branch = step == 8 ? 1u : 2u << (u / 2 + v / 4);
            if (step != 2 && (split & branch))
                continue;
            if (!node(u, v) || !node(u + step, v) || !node(u, v + step) ||
                !node(u + step, v + step))
                return {};
            float a = at(u, v), b = at(u + step, v);
            float c = at(u, v + step), d = at(u + step, v + step);
            float low = std::min({a, b, c, d}), high = std::max({a, b, c, d});
            // Compare the center to the bilinear prediction. A bend, a
            // steep gradient or a possible zero crossing needs finer nodes.
            float guard = (high - low) * 0.25f;
            if (step > 2) {
                if (!node(u + step / 2, v + step / 2))
                    return {};
                auto center = at(u + step / 2, v + step / 2);
                auto error = std::abs(center - (a + b + c + d) * 0.25f);
                guard = std::max(guard, error * 2);
                auto spacing = static_cast<float>(step);
                if ((low <= guard && high >= -guard) || error > spacing * 0.25f ||
                    high - low > spacing * 4) {
                    split |= branch;
                    continue;
                }
            }
            int stride = low <= guard && high >= -guard ? 1 : step;
            if (stride != 1) {
                if (high < -2)
                    stride = -(UNIFORM + step);
                else if (low > attenuation + 2)
                    stride = UNIFORM + step;
            }
            // Classify the entire square at once, not just the current tile.
            for (int i = u; i < u + step; ++i)
                std::fill_n(leaves.begin() + std::ptrdiff_t{i} * 8 + v, step,
                            static_cast<std::int8_t>(stride));
            break;
        }
    }
    int stride = leaves[tile];
    int step = std::abs(stride) % UNIFORM;
    if (step == 1)
        return {};
    if (stats) {
        if (step == 8)
            ++stats->density8;
        else if (step == 4)
            ++stats->density4;
        else
            ++stats->density2;
    }
    int u = dx & -step, v = dy & -step;
    float a = at(u, v);
    // Outside a blend, only the sign and cave attenuation band are observable.
    // Do not interpolate a material, cave mask, or even a density unnecessarily.
    if (single && std::abs(stride) >= UNIFORM) {
        if (stats)
            ++(stride < 0 ? stats->airTiles : stats->rockTiles);
        return a;
    }
    float b = at(u + step, v), c = at(u, v + step), d = at(u + step, v + step);
    auto spacing = static_cast<float>(step);
    float fx = static_cast<float>(dx - u) / spacing, fy = static_cast<float>(dy - v) / spacing;
    return lerp(fy, lerp(fx, a, b), lerp(fx, c, d));
}

std::expected<WorldTemplate::BlockInfo, StarException>
WorldTemplate::sample_block_info_(WorldLayout const& layout, std::uint32_t x, std::uint32_t y,
                                  std::optional<std::reference_wrapper<SamplingScratch>> scratch,
                                  std::optional<SamplingStats>& stats) const {
    using Clock = generation::Clock;
    auto start = stats ? Clock::now() : Clock::time_point{};
    auto lap = [&](Clock::duration& elapsed) {
        auto now = Clock::now();
        elapsed += now - start;
        start = now;
    };
    BlockInfo blockInfo;
    std::optional<std::reference_wrapper<WorldLayout::SamplingWindow>> window;
    if (scratch)
        window = std::ref(scratch->get().window);
    auto samples = BlockWeightingSamples::sample(layout, x, y, geometry_.size(), window);
    if (stats)
        lap(stats->weighting);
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

    // Keep unsigned coordinates for blend noise above and signed tiles for selectors.
    int const tileX = static_cast<int>(x), tileY = static_cast<int>(y);
    auto customWeighting = custom_terrain_weighting_(tileX, tileY);
    if (!customWeighting)
        return std::unexpected(std::move(customWeighting.error()));
    // Dungeon polygons and their blend skirts always use the exact terrain.
    bool const adaptive = terrainSamplingVersion_ && customWeighting->second == 0;
    bool const single = flatWeighting.size() == 1 && primaryFlatWeighting.weight == 1.0f;
    float const attenuation = std::max(0.0f, surfaceCaveAttenuationDist_.value_or(0.0f));
    bool interpolated = false;
    bool hasCaves = false;
    auto evaluate = [&](bool sparse) -> std::expected<float, StarException> {
        float sum = 0;
        std::size_t column = 0;
        for (auto const& weighting : flatWeighting) {
            auto const& region = weighting.region.get();
            hasCaves |= region.foregroundCaveSelectorIndex != NULL_TERRAIN_SELECTOR_INDEX ||
                        region.backgroundCaveSelectorIndex != NULL_TERRAIN_SELECTOR_INDEX;
            auto index = region.terrainSelectorIndex;
            if (index == NULL_TERRAIN_SELECTOR_INDEX)
                continue;
            auto selected = layout.get_terrain_selector(index);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            auto const& selector = *selected->get();
            int const sx = weighting.xValue, sy = tileY;
            TerrainSelector::Column local;
            auto& values = [&]() -> TerrainSelector::Column& {
                if (!scratch)
                    return local;
                auto& cached = scratch->get().columns[column++];
                if (cached.index != index || cached.x != sx)
                    cached = {.index = index, .x = sx, .values = {}};
                return cached.values;
            }();
            using Density = TerrainSelector::Density;
            if (sparse &&
                (selector.density == Density::Smooth || selector.density == Density::Warped)) {
                TerrainSelector::DensityPoint point{std::cref(selector), sx, sy};
                if (selector.density == Density::Warped) {
                    auto mapped = selector.density_point(sx, sy, values);
                    if (!mapped)
                        return std::unexpected(std::move(mapped.error()));
                    point = *mapped;
                }
                // Floor in unwrapped selector coordinates, including negative
                // seam images. A region's index identifies the same inner field.
                int left = point.x & -8, bottom = point.y & -8;
                DensityPatch probe;
                auto& patch = [&]() -> DensityPatch& {
                    if (!scratch)
                        return probe;
                    auto& slots = scratch->get().density;
                    auto key = (unsigned(left) >> 3) * 11u + (unsigned(bottom) >> 3) + index * 7u;
                    return slots[key % slots.size()];
                }();
                if (patch.index != index || patch.left != left || patch.bottom != bottom)
                    patch.reset(index, left, bottom);
                std::span<DensityCorner> corners;
                if (scratch)
                    corners = scratch->get().corners;
                auto density = patch.sample(point.field.get(), point.x, point.y, attenuation,
                                            single, corners, stats);
                if (density) {
                    interpolated = true;
                    sum += *density * weighting.weight;
                    continue;
                }
                if (stats)
                    ++stats->density1;
                // Reuse the exact high-frequency outer displacement at a cut.
                auto value = point.field.get().get(point.x, point.y);
                if (!value)
                    return value;
                sum += *value * weighting.weight;
                continue;
            }
            auto value = selector.get_in_column(sx, sy, values);
            if (!value)
                return value;
            sum += *value * weighting.weight;
        }
        return sum;
    };
    auto density = evaluate(adaptive);
    if (!density)
        return std::unexpected(std::move(density.error()));
    // Opposite-signed regions may cancel after interpolation. Keep the real
    // contour and the entire surface cave attenuation band at tile resolution.
    if (interpolated && *density >= -2 && *density <= (hasCaves ? attenuation : 0) + 2) {
        if (stats)
            ++stats->densityRechecks;
        density = evaluate(false);
        if (!density)
            return std::unexpected(std::move(density.error()));
    }
    terrainSelect = *density;
    // An exaggerated S curve hides artifacts when blending irregular terrain into flat space.
    terrainSelect = quintic2(customWeighting->second, terrainSelect, customWeighting->first);
    if (stats)
        lap(stats->terrain);

    if (terrainSelect > 0.0f) {
        blockInfo.terrain = true;
        if (hasCaves) {
            std::optional<TerrainSelector::CaveContext> local;
            auto& cave = scratch ? scratch->get().cave : local.emplace();
            cave.batch = scratch.has_value();
            if (cave.batch)
                cave.begin_column(x);
            if (stats)
                cave.stats = stats->cave;
            // Blending and attenuation consume the magnitude, not just the sign.
            cave.signOnly = terrainSamplingVersion_ >= 2 && single && adaptive &&
                            terrainSelect >= attenuation;
            for (auto const& weighting : flatWeighting) {
                auto const& region = weighting.region.get();
                auto sample = [&](TerrainSelectorIndex index) -> std::expected<float, StarException> {
                    auto selector = layout.get_terrain_selector(index);
                    if (!selector)
                        return std::unexpected(std::move(selector.error()));
                    return selector->get()->get_cave(weighting.xValue, tileY, cave);
                };
                auto fg = region.foregroundCaveSelectorIndex;
                auto bg = region.backgroundCaveSelectorIndex;
                if (fg != NULL_TERRAIN_SELECTOR_INDEX) {
                    if (stats)
                        ++stats->cave.foreground;
                    auto value = sample(fg);
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    foregroundCaveSelect += *value * weighting.weight;
                    // Equal names need not be equal fields: ordinary generated
                    // layers have independent seeds. Only reuse the same index.
                    if (fg == bg) {
                        if (stats) {
                            ++stats->cave.background;
                            ++stats->cave.shared;
                        }
                        backgroundCaveSelect += *value * weighting.weight;
                        continue;
                    }
                }
                if (bg != NULL_TERRAIN_SELECTOR_INDEX) {
                    if (stats)
                        ++stats->cave.background;
                    auto value = sample(bg);
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    backgroundCaveSelect += *value * weighting.weight;
                }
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
    if (stats)
        lap(stats->caves);

    auto const& regionLiquids = primaryFlatWeighting.region.get().regionLiquids;
    blockInfo.caveLiquid = regionLiquids.caveLiquid;
    blockInfo.caveLiquidSeedDensity = regionLiquids.caveLiquidSeedDensity;
    blockInfo.oceanLiquid = regionLiquids.oceanLiquid;
    blockInfo.oceanLiquidLevel = regionLiquids.oceanLiquidLevel;
    blockInfo.encloseLiquids = regionLiquids.encloseLiquids;
    blockInfo.fillMicrodungeons = regionLiquids.fillMicrodungeons;

    if (!blockInfo.terrain && blockInfo.encloseLiquids && tileY < blockInfo.oceanLiquidLevel) {
        blockInfo.terrain = true;
        blockInfo.foregroundCave = true;
    }

    if (blockInfo.terrain && blockInfo.blockBiomeIndex != NULL_BIOME_INDEX) {
        auto biomeResult = layout.get_biome(blockInfo.blockBiomeIndex);
        if (!biomeResult)
            return std::unexpected(std::move(biomeResult.error()));
        if (auto const& blockBiome = biomeResult->get()) {
            if (auto selected = select_block_materials(blockInfo, layout, *blockBiome,
                                                       primaryBlockWeighting, *samples);
                !selected)
                return std::unexpected(std::move(selected.error()));
            if (!blockInfo.foregroundCave) {
                if (auto ore =
                        select_block_ore(blockInfo.foregroundMod, layout, *blockBiome,
                                         blockRegion.foregroundOreSelectorIndexes, tileX, tileY);
                    !ore)
                    return std::unexpected(std::move(ore.error()));
            }
            if (!blockInfo.backgroundCave) {
                if (auto ore =
                        select_block_ore(blockInfo.backgroundMod, layout, *blockBiome,
                                         blockRegion.backgroundOreSelectorIndexes, tileX, tileY);
                    !ore)
                    return std::unexpected(std::move(ore.error()));
            }
        }
    }
    if (stats)
        lap(stats->materials);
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
