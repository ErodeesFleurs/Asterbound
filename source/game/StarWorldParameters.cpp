import star.json;
import star.json_extra;
import star.vector;
import star.math_common;
import star.poly;
import star.rect;
import star.line;
import star.game_types;
import star.liquid_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.data_stream_extra;
import star.data_stream_devices;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.string;
import star.format;

import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.asset_source;
import star.assets;

import star.configuration;
import star.root;

import star.liquids_database;
import star.biome_database;

import star.byte_array;
import star.static_random;
namespace Star {

extern std::expected<EnumMap<WorldParametersType>, StarException> const
    WORLD_PARAMETERS_TYPE_NAMES = EnumMap<WorldParametersType>::create(
        {{WorldParametersType::TerrestrialWorldParameters, "TerrestrialWorldParameters"},
         {WorldParametersType::AsteroidsWorldParameters, "AsteroidsWorldParameters"},
         {WorldParametersType::FloatingDungeonWorldParameters, "FloatingDungeonWorldParameters"}});

extern std::expected<EnumMap<BeamUpRule>, StarException> const BEAM_UP_RULE_NAMES =
    EnumMap<BeamUpRule>::create({{BeamUpRule::Nowhere, "Nowhere"},
                                 {BeamUpRule::Surface, "Surface"},
                                 {BeamUpRule::Anywhere, "Anywhere"},
                                 {BeamUpRule::AnywhereWithWarning, "AnywhereWithWarning"}});

static auto const WORLD_EDGE_FORCE_REGION_TYPE_NAMES = EnumMap<WorldEdgeForceRegionType>::create(
    {{WorldEdgeForceRegionType::None, "None"},
     {WorldEdgeForceRegionType::Top, "Top"},
     {WorldEdgeForceRegionType::Bottom, "Bottom"},
     {WorldEdgeForceRegionType::TopAndBottom, "TopAndBottom"}});

namespace {

std::expected<LiquidId, StarException> read_liquid_id(Json const& config, String const& key) {
    auto value = config.get_uint(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!std::in_range<LiquidId>(*value))
        return std::unexpected(JsonException::format("{} is out of range for a liquid ID", key));
    return static_cast<LiquidId>(*value);
}

template <typename Value, typename Converter>
std::expected<List<Value>, StarException> read_required_list(Json const& config, String const& key,
                                                             Converter const& convert) {
    auto value = config.find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value)
        return std::unexpected(JsonException::format("No such key in Json::get(\"{}\")", key));
    return json_to_list<Value>((*value)->get(), convert);
}

}  // namespace

std::expected<void, StarException>
VisitableWorldParameters::append_edge_force_regions(List<PhysicsForceRegion>& regions,
                                                    Json const& config, Vec2F const& size,
                                                    PhysicsCategoryFilter filter) const {
    if (worldEdgeForceRegions == WorldEdgeForceRegionType::None)
        return {};
    auto height = config.get_float("worldEdgeForceRegionHeight");
    if (!height)
        return std::unexpected(std::move(height.error()));
    auto force = config.get_float("worldEdgeForceRegionForce");
    if (!force)
        return std::unexpected(std::move(force.error()));
    auto velocity = config.get_float("worldEdgeForceRegionVelocity");
    if (!velocity)
        return std::unexpected(std::move(velocity.error()));

    auto append = [&](float low, float high, float start, float end,
                      PhysicsCategoryFilter categories) {
        regions.emplace_back(GradientForceRegion{PolyF(RectF(0, low, size[0], high)),
                                                 Line2F({0, start}, {0, end}), *velocity, *force,
                                                 std::move(categories)});
    };
    bool const top = worldEdgeForceRegions == WorldEdgeForceRegionType::Top;
    bool const bottom = worldEdgeForceRegions == WorldEdgeForceRegionType::Bottom;
    bool const both = worldEdgeForceRegions == WorldEdgeForceRegionType::TopAndBottom;
    if (top || both)
        append(size[1] - *height, size[1], size[1], size[1] - *height,
               both ? filter : std::move(filter));
    if (bottom || both)
        append(0, *height, 0, *height, std::move(filter));
    return {};
}

std::expected<void, StarException> VisitableWorldParameters::load(Json const& store) {
    auto typeNameValue1 = store.get_string("typeName", "");
    if (!typeNameValue1)
        return std::unexpected(std::move(typeNameValue1.error()));
    typeName = std::move(*typeNameValue1);
    auto threatLevelValue1 = store.get_float("threatLevel");
    if (!threatLevelValue1)
        return std::unexpected(std::move(threatLevelValue1.error()));
    threatLevel = std::move(*threatLevelValue1);
    auto worldSizeValue1 = store.get("worldSize");
    if (!worldSizeValue1)
        return std::unexpected(std::move(worldSizeValue1.error()));
    auto worldSizeValue2 = json_to_vec2u((*worldSizeValue1));
    if (!worldSizeValue2)
        return std::unexpected(std::move(worldSizeValue2.error()));
    worldSize = std::move(*worldSizeValue2);
    auto gravityValue1 = store.get_float("gravity", 1.0f);
    if (!gravityValue1)
        return std::unexpected(std::move(gravityValue1.error()));
    gravity = std::move(*gravityValue1);
    auto airlessValue1 = store.get_bool("airless", false);
    if (!airlessValue1)
        return std::unexpected(std::move(airlessValue1.error()));
    airless = std::move(*airlessValue1);
    auto weatherPoolValue1 = store.get_array("weatherPool", JsonArray());
    if (!weatherPoolValue1)
        return std::unexpected(std::move(weatherPoolValue1.error()));
    auto weatherPoolValue2 = json_to_weighted_pool<String>((*weatherPoolValue1));
    if (!weatherPoolValue2)
        return std::unexpected(std::move(weatherPoolValue2.error()));
    weatherPool = std::move(*weatherPoolValue2);
    auto environmentStatusEffectsJson = store.opt("environmentStatusEffects");
    if (!environmentStatusEffectsJson)
        return std::unexpected(std::move(environmentStatusEffectsJson.error()));
    if (*environmentStatusEffectsJson) {
        auto parsed = json_to_string_list(**environmentStatusEffectsJson);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        environmentStatusEffects = std::move(*parsed);
    } else {
        environmentStatusEffects = StringList{};
    }
    auto overrideTechJson = store.opt("overrideTech");
    if (!overrideTechJson)
        return std::unexpected(std::move(overrideTechJson.error()));
    if (*overrideTechJson) {
        auto parsed = json_to_string_list(**overrideTechJson);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        overrideTech = std::move(*parsed);
    } else {
        overrideTech = std::nullopt;
    }
    auto globalDirectivesJson = store.opt("globalDirectives");
    if (!globalDirectivesJson)
        return std::unexpected(std::move(globalDirectivesJson.error()));
    if (*globalDirectivesJson) {
        auto parsed = json_to_directives_list(**globalDirectivesJson);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        globalDirectives = std::move(*parsed);
    } else {
        globalDirectives = std::nullopt;
    }
    auto beamUpRuleValue1 = store.get_string("beamUpRule", "Surface");
    if (!beamUpRuleValue1)
        return std::unexpected(std::move(beamUpRuleValue1.error()));
    if (!BEAM_UP_RULE_NAMES)
        return std::unexpected(BEAM_UP_RULE_NAMES.error());
    auto beamUpRuleValue2 = BEAM_UP_RULE_NAMES->get_left((*beamUpRuleValue1));
    if (!beamUpRuleValue2)
        return std::unexpected(std::move(beamUpRuleValue2.error()));
    beamUpRule = beamUpRuleValue2->get();
    auto disableDeathDropsValue1 = store.get_bool("disableDeathDrops", false);
    if (!disableDeathDropsValue1)
        return std::unexpected(std::move(disableDeathDropsValue1.error()));
    disableDeathDrops = std::move(*disableDeathDropsValue1);
    auto terraformedValue1 = store.get_bool("terraformed", false);
    if (!terraformedValue1)
        return std::unexpected(std::move(terraformedValue1.error()));
    terraformed = std::move(*terraformedValue1);
    auto edgeName = store.get_string("worldEdgeForceRegions", "None");
    if (!edgeName)
        return std::unexpected(std::move(edgeName.error()));
    if (!WORLD_EDGE_FORCE_REGION_TYPE_NAMES)
        return std::unexpected(WORLD_EDGE_FORCE_REGION_TYPE_NAMES.error());
    auto edgeType = WORLD_EDGE_FORCE_REGION_TYPE_NAMES->get_left(*edgeName);
    if (!edgeType)
        return std::unexpected(std::move(edgeType.error()));
    worldEdgeForceRegions = edgeType->get();
    return {};
}

std::expected<Json, StarException> VisitableWorldParameters::store() const {
    auto weather = json_from_weighted_pool<String>(weatherPool);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    if (!BEAM_UP_RULE_NAMES)
        return std::unexpected(BEAM_UP_RULE_NAMES.error());
    auto beam = BEAM_UP_RULE_NAMES->get_right(beamUpRule);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    if (!WORLD_EDGE_FORCE_REGION_TYPE_NAMES)
        return std::unexpected(WORLD_EDGE_FORCE_REGION_TYPE_NAMES.error());
    auto edge = WORLD_EDGE_FORCE_REGION_TYPE_NAMES->get_right(worldEdgeForceRegions);
    if (!edge)
        return std::unexpected(std::move(edge.error()));
    return JsonObject{{"typeName", typeName},
                      {"threatLevel", threatLevel},
                      {"worldSize", json_from_vec2u(worldSize)},
                      {"gravity", gravity},
                      {"airless", airless},
                      {"weatherPool", std::move(*weather)},
                      {"environmentStatusEffects", json_from_string_list(environmentStatusEffects)},
                      {"overrideTech",
                       json_from_optional(overrideTech.transform(&json_from_string_list))},
                      {"globalDirectives",
                       json_from_optional(globalDirectives.transform(&json_from_directives_list))},
                      {"beamUpRule", beam->get()},
                      {"disableDeathDrops", disableDeathDrops},
                      {"terraformed", terraformed},
                      {"worldEdgeForceRegions", edge->get()}};
}

std::expected<void, StarException> VisitableWorldParameters::read(DataStream& ds) {
    auto prefix = ds >> typeName >> threatLevel >> worldSize >> gravity >> airless;
    if (!prefix)
        return std::unexpected(std::move(prefix.error()));

    auto items = ds.read<WeatherPool::container_type>();
    if (!items)
        return std::unexpected(std::move(items.error()));
    auto pool = WeatherPool::from_range(std::move(*items));
    if (!pool)
        return std::unexpected(std::move(pool.error()));
    weatherPool = std::move(*pool);

    BeamUpRule beamRule;
    auto effects = ds >> environmentStatusEffects >> overrideTech >> globalDirectives >> beamRule;
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    if (beamRule > BeamUpRule::AnywhereWithWarning)
        return std::unexpected(DataStreamException("Invalid beamUpRule in world parameters"));
    beamUpRule = beamRule;

    WorldEdgeForceRegionType edgeType;
    auto flags = ds >> disableDeathDrops >> terraformed >> edgeType;
    if (!flags)
        return std::unexpected(std::move(flags.error()));
    if (edgeType > WorldEdgeForceRegionType::TopAndBottom)
        return std::unexpected(
            DataStreamException("Invalid worldEdgeForceRegions in world parameters"));
    worldEdgeForceRegions = edgeType;
    return {};
}

std::expected<void, StarException> VisitableWorldParameters::write(DataStream& ds) const {
    auto prefix = ds << typeName << threatLevel << worldSize << gravity << airless;
    if (!prefix)
        return std::unexpected(std::move(prefix.error()));
    auto pool = ds.write_container<WeatherPool::container_type>(weatherPool.items());
    if (!pool)
        return std::unexpected(std::move(pool.error()));
    return (ds << environmentStatusEffects << overrideTech << globalDirectives << beamUpRule
               << disableDeathDrops << terraformed << worldEdgeForceRegions)
        .transform([](auto) {});
}

std::expected<std::shared_ptr<TerrestrialWorldParameters>, StarException>
TerrestrialWorldParameters::create(Json const& store) {
    auto result = std::make_shared<TerrestrialWorldParameters>();
    auto base = result->load(store);
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto loadTerrestrialRegion =
        [](Json const& config) -> std::expected<TerrestrialRegion, StarException> {
        TerrestrialRegion region;
        auto biomeValue1 = config.get_string("biome");
        if (!biomeValue1)
            return std::unexpected(std::move(biomeValue1.error()));
        region.biome = std::move(*biomeValue1);
        auto blockSelectorValue1 = config.get_string("blockSelector");
        if (!blockSelectorValue1)
            return std::unexpected(std::move(blockSelectorValue1.error()));
        region.blockSelector = std::move(*blockSelectorValue1);
        auto fgCaveSelectorValue1 = config.get_string("fgCaveSelector");
        if (!fgCaveSelectorValue1)
            return std::unexpected(std::move(fgCaveSelectorValue1.error()));
        region.fgCaveSelector = std::move(*fgCaveSelectorValue1);
        auto bgCaveSelectorValue1 = config.get_string("bgCaveSelector");
        if (!bgCaveSelectorValue1)
            return std::unexpected(std::move(bgCaveSelectorValue1.error()));
        region.bgCaveSelector = std::move(*bgCaveSelectorValue1);
        auto fgOreSelectorValue1 = config.get_string("fgOreSelector");
        if (!fgOreSelectorValue1)
            return std::unexpected(std::move(fgOreSelectorValue1.error()));
        region.fgOreSelector = std::move(*fgOreSelectorValue1);
        auto bgOreSelectorValue1 = config.get_string("bgOreSelector");
        if (!bgOreSelectorValue1)
            return std::unexpected(std::move(bgOreSelectorValue1.error()));
        region.bgOreSelector = std::move(*bgOreSelectorValue1);
        auto subBlockSelectorValue1 = config.get_string("subBlockSelector");
        if (!subBlockSelectorValue1)
            return std::unexpected(std::move(subBlockSelectorValue1.error()));
        region.subBlockSelector = std::move(*subBlockSelectorValue1);
        auto caveLiquidValue1 = read_liquid_id(config, "caveLiquid");
        if (!caveLiquidValue1)
            return std::unexpected(std::move(caveLiquidValue1.error()));
        region.caveLiquid = *caveLiquidValue1;
        auto caveLiquidSeedDensityValue1 = config.get_float("caveLiquidSeedDensity");
        if (!caveLiquidSeedDensityValue1)
            return std::unexpected(std::move(caveLiquidSeedDensityValue1.error()));
        region.caveLiquidSeedDensity = std::move(*caveLiquidSeedDensityValue1);
        auto oceanLiquidValue1 = read_liquid_id(config, "oceanLiquid");
        if (!oceanLiquidValue1)
            return std::unexpected(std::move(oceanLiquidValue1.error()));
        region.oceanLiquid = *oceanLiquidValue1;
        auto oceanLiquidLevelValue1 = config.get_int("oceanLiquidLevel");
        if (!oceanLiquidLevelValue1)
            return std::unexpected(std::move(oceanLiquidLevelValue1.error()));
        region.oceanLiquidLevel = static_cast<int>((*oceanLiquidLevelValue1));
        auto encloseLiquidsValue1 = config.get_bool("encloseLiquids");
        if (!encloseLiquidsValue1)
            return std::unexpected(std::move(encloseLiquidsValue1.error()));
        region.encloseLiquids = std::move(*encloseLiquidsValue1);
        auto fillMicrodungeonsValue1 = config.get_bool("fillMicrodungeons");
        if (!fillMicrodungeonsValue1)
            return std::unexpected(std::move(fillMicrodungeonsValue1.error()));
        region.fillMicrodungeons = std::move(*fillMicrodungeonsValue1);
        return region;
    };

    auto loadTerrestrialLayer =
        [loadTerrestrialRegion](
            Json const& config) -> std::expected<TerrestrialLayer, StarException> {
        TerrestrialLayer layer;
        auto layerMinHeightValue1 = config.get_int("layerMinHeight");
        if (!layerMinHeightValue1)
            return std::unexpected(std::move(layerMinHeightValue1.error()));
        layer.layerMinHeight = static_cast<int>((*layerMinHeightValue1));
        auto layerBaseHeightValue1 = config.get_int("layerBaseHeight");
        if (!layerBaseHeightValue1)
            return std::unexpected(std::move(layerBaseHeightValue1.error()));
        layer.layerBaseHeight = static_cast<int>((*layerBaseHeightValue1));
        auto dungeonsValue1 = config.get("dungeons");
        if (!dungeonsValue1)
            return std::unexpected(std::move(dungeonsValue1.error()));
        auto dungeonsValue2 = json_to_string_list((*dungeonsValue1));
        if (!dungeonsValue2)
            return std::unexpected(std::move(dungeonsValue2.error()));
        layer.dungeons = std::move(*dungeonsValue2);
        auto dungeonXVarianceValue1 = config.get_int("dungeonXVariance");
        if (!dungeonXVarianceValue1)
            return std::unexpected(std::move(dungeonXVarianceValue1.error()));
        layer.dungeonXVariance = static_cast<int>((*dungeonXVarianceValue1));
        auto primaryRegionValue1 = config.get("primaryRegion");
        if (!primaryRegionValue1)
            return std::unexpected(std::move(primaryRegionValue1.error()));
        auto primaryRegionValue2 = loadTerrestrialRegion((*primaryRegionValue1));
        if (!primaryRegionValue2)
            return std::unexpected(std::move(primaryRegionValue2.error()));
        layer.primaryRegion = std::move(*primaryRegionValue2);
        auto primarySubRegionValue1 = config.get("primarySubRegion");
        if (!primarySubRegionValue1)
            return std::unexpected(std::move(primarySubRegionValue1.error()));
        auto primarySubRegionValue2 = loadTerrestrialRegion((*primarySubRegionValue1));
        if (!primarySubRegionValue2)
            return std::unexpected(std::move(primarySubRegionValue2.error()));
        layer.primarySubRegion = std::move(*primarySubRegionValue2);
        auto secondaryRegions = read_required_list<TerrestrialRegion>(config, "secondaryRegions",
                                                                      loadTerrestrialRegion);
        if (!secondaryRegions)
            return std::unexpected(std::move(secondaryRegions.error()));
        layer.secondaryRegions = std::move(*secondaryRegions);
        auto secondarySubRegions =
            read_required_list<TerrestrialRegion>(config, "secondarySubRegions",
                                                  loadTerrestrialRegion);
        if (!secondarySubRegions)
            return std::unexpected(std::move(secondarySubRegions.error()));
        layer.secondarySubRegions = std::move(*secondarySubRegions);
        auto secondaryRegionSizeRangeValue1 = config.get("secondaryRegionSizeRange");
        if (!secondaryRegionSizeRangeValue1)
            return std::unexpected(std::move(secondaryRegionSizeRangeValue1.error()));
        auto secondaryRegionSizeRangeValue2 = json_to_vec2f((*secondaryRegionSizeRangeValue1));
        if (!secondaryRegionSizeRangeValue2)
            return std::unexpected(std::move(secondaryRegionSizeRangeValue2.error()));
        layer.secondaryRegionSizeRange = std::move(*secondaryRegionSizeRangeValue2);
        auto subRegionSizeRangeValue1 = config.get("subRegionSizeRange");
        if (!subRegionSizeRangeValue1)
            return std::unexpected(std::move(subRegionSizeRangeValue1.error()));
        auto subRegionSizeRangeValue2 = json_to_vec2f((*subRegionSizeRangeValue1));
        if (!subRegionSizeRangeValue2)
            return std::unexpected(std::move(subRegionSizeRangeValue2.error()));
        layer.subRegionSizeRange = std::move(*subRegionSizeRangeValue2);
        auto paired = layer.validate_secondary_regions();
        if (!paired)
            return std::unexpected(std::move(paired.error()));
        return layer;
    };

    auto primaryBiomeValue1 = store.get_string("primaryBiome");
    if (!primaryBiomeValue1)
        return std::unexpected(std::move(primaryBiomeValue1.error()));
    result->primaryBiome = std::move(*primaryBiomeValue1);
    auto primarySurfaceLiquidValue1 = read_liquid_id(store, "surfaceLiquid");
    if (!primarySurfaceLiquidValue1)
        return std::unexpected(std::move(primarySurfaceLiquidValue1.error()));
    result->primarySurfaceLiquid = *primarySurfaceLiquidValue1;
    auto sizeNameValue1 = store.get_string("sizeName");
    if (!sizeNameValue1)
        return std::unexpected(std::move(sizeNameValue1.error()));
    result->sizeName = std::move(*sizeNameValue1);
    auto hueShiftValue1 = store.get_float("hueShift");
    if (!hueShiftValue1)
        return std::unexpected(std::move(hueShiftValue1.error()));
    result->hueShift = std::move(*hueShiftValue1);
    auto skyColoringValue1 = store.get("skyColoring");
    if (!skyColoringValue1)
        return std::unexpected(std::move(skyColoringValue1.error()));
    auto skyColoringValue2 = SkyColoring::create((*skyColoringValue1));
    if (!skyColoringValue2)
        return std::unexpected(std::move(skyColoringValue2.error()));
    result->skyColoring = std::move(*skyColoringValue2);
    auto dayLengthValue1 = store.get_float("dayLength");
    if (!dayLengthValue1)
        return std::unexpected(std::move(dayLengthValue1.error()));
    result->dayLength = std::move(*dayLengthValue1);
    auto blockNoiseConfigValue1 = store.get("blockNoise");
    if (!blockNoiseConfigValue1)
        return std::unexpected(std::move(blockNoiseConfigValue1.error()));
    result->blockNoiseConfig = std::move(*blockNoiseConfigValue1);
    auto blendNoiseConfigValue1 = store.get("blendNoise");
    if (!blendNoiseConfigValue1)
        return std::unexpected(std::move(blendNoiseConfigValue1.error()));
    result->blendNoiseConfig = std::move(*blendNoiseConfigValue1);
    auto blendSizeValue1 = store.get_float("blendSize");
    if (!blendSizeValue1)
        return std::unexpected(std::move(blendSizeValue1.error()));
    result->blendSize = std::move(*blendSizeValue1);
    auto spaceLayerValue1 = store.get("spaceLayer");
    if (!spaceLayerValue1)
        return std::unexpected(std::move(spaceLayerValue1.error()));
    auto spaceLayerValue2 = loadTerrestrialLayer((*spaceLayerValue1));
    if (!spaceLayerValue2)
        return std::unexpected(std::move(spaceLayerValue2.error()));
    result->spaceLayer = std::move(*spaceLayerValue2);
    auto atmosphereLayerValue1 = store.get("atmosphereLayer");
    if (!atmosphereLayerValue1)
        return std::unexpected(std::move(atmosphereLayerValue1.error()));
    auto atmosphereLayerValue2 = loadTerrestrialLayer((*atmosphereLayerValue1));
    if (!atmosphereLayerValue2)
        return std::unexpected(std::move(atmosphereLayerValue2.error()));
    result->atmosphereLayer = std::move(*atmosphereLayerValue2);
    auto surfaceLayerValue1 = store.get("surfaceLayer");
    if (!surfaceLayerValue1)
        return std::unexpected(std::move(surfaceLayerValue1.error()));
    auto surfaceLayerValue2 = loadTerrestrialLayer((*surfaceLayerValue1));
    if (!surfaceLayerValue2)
        return std::unexpected(std::move(surfaceLayerValue2.error()));
    result->surfaceLayer = std::move(*surfaceLayerValue2);
    auto subsurfaceLayerValue1 = store.get("subsurfaceLayer");
    if (!subsurfaceLayerValue1)
        return std::unexpected(std::move(subsurfaceLayerValue1.error()));
    auto subsurfaceLayerValue2 = loadTerrestrialLayer((*subsurfaceLayerValue1));
    if (!subsurfaceLayerValue2)
        return std::unexpected(std::move(subsurfaceLayerValue2.error()));
    result->subsurfaceLayer = std::move(*subsurfaceLayerValue2);
    auto layers =
        read_required_list<TerrestrialLayer>(store, "undergroundLayers", loadTerrestrialLayer);
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    result->undergroundLayers = std::move(*layers);
    auto coreLayerValue1 = store.get("coreLayer");
    if (!coreLayerValue1)
        return std::unexpected(std::move(coreLayerValue1.error()));
    auto coreLayerValue2 = loadTerrestrialLayer((*coreLayerValue1));
    if (!coreLayerValue2)
        return std::unexpected(std::move(coreLayerValue2.error()));
    result->coreLayer = std::move(*coreLayerValue2);
    return result;
}

WorldParametersType TerrestrialWorldParameters::type() const {
    return WorldParametersType::TerrestrialWorldParameters;
}

std::expected<Json, StarException> TerrestrialWorldParameters::store() const {
    auto storeTerrestrialRegion = [](TerrestrialRegion const& region) -> Json {
        return JsonObject{{"biome", region.biome},
                          {"blockSelector", region.blockSelector},
                          {"fgCaveSelector", region.fgCaveSelector},
                          {"bgCaveSelector", region.bgCaveSelector},
                          {"fgOreSelector", region.fgOreSelector},
                          {"bgOreSelector", region.bgOreSelector},
                          {"subBlockSelector", region.subBlockSelector},
                          {"caveLiquid", region.caveLiquid},
                          {"caveLiquidSeedDensity", region.caveLiquidSeedDensity},
                          {"oceanLiquid", region.oceanLiquid},
                          {"oceanLiquidLevel", region.oceanLiquidLevel},
                          {"encloseLiquids", region.encloseLiquids},
                          {"fillMicrodungeons", region.fillMicrodungeons}};
    };
    auto storeTerrestrialLayer = [storeTerrestrialRegion](TerrestrialLayer const& layer) -> Json {
        return JsonObject{{"layerMinHeight", layer.layerMinHeight},
                          {"layerBaseHeight", layer.layerBaseHeight},
                          {"dungeons", json_from_string_list(layer.dungeons)},
                          {"dungeonXVariance", layer.dungeonXVariance},
                          {"primaryRegion", storeTerrestrialRegion(layer.primaryRegion)},
                          {"primarySubRegion", storeTerrestrialRegion(layer.primarySubRegion)},
                          {"secondaryRegions",
                           layer.secondaryRegions.transformed(storeTerrestrialRegion)},
                          {"secondarySubRegions",
                           layer.secondarySubRegions.transformed(storeTerrestrialRegion)},
                          {"secondaryRegionSizeRange",
                           json_from_vec2f(layer.secondaryRegionSizeRange)},
                          {"subRegionSizeRange", json_from_vec2f(layer.subRegionSizeRange)}};
    };

    auto base = VisitableWorldParameters::store();
    if (!base)
        return std::unexpected(std::move(base.error()));
    return base->set_all(
        JsonObject{{"primaryBiome", primaryBiome},
                   {"sizeName", sizeName},
                   {"hueShift", hueShift},
                   {"surfaceLiquid", primarySurfaceLiquid},
                   {"skyColoring", skyColoring.to_json()},
                   {"dayLength", dayLength},
                   {"blockNoise", blockNoiseConfig},
                   {"blendNoise", blendNoiseConfig},
                   {"blendSize", blendSize},
                   {"spaceLayer", storeTerrestrialLayer(spaceLayer)},
                   {"atmosphereLayer", storeTerrestrialLayer(atmosphereLayer)},
                   {"surfaceLayer", storeTerrestrialLayer(surfaceLayer)},
                   {"subsurfaceLayer", storeTerrestrialLayer(subsurfaceLayer)},
                   {"undergroundLayers", undergroundLayers.transformed(storeTerrestrialLayer)},
                   {"coreLayer", storeTerrestrialLayer(coreLayer)}});
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, TerrestrialWorldParameters::TerrestrialRegion& region) {
    return ds >> region.biome >> region.blockSelector >> region.fgCaveSelector >>
           region.bgCaveSelector >> region.fgOreSelector >> region.bgOreSelector >>
           region.subBlockSelector >> region.caveLiquid >> region.caveLiquidSeedDensity >>
           region.oceanLiquid >> region.oceanLiquidLevel >> region.encloseLiquids >>
           region.fillMicrodungeons;
}

[[nodiscard]] static std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, TerrestrialWorldParameters::TerrestrialLayer& layer) {
    return (ds >> layer.layerMinHeight >> layer.layerBaseHeight >> layer.dungeons >>
            layer.dungeonXVariance >> layer.primaryRegion >> layer.primarySubRegion >>
            layer.secondaryRegions >> layer.secondarySubRegions >> layer.secondaryRegionSizeRange >>
            layer.subRegionSizeRange)
        .and_then([&layer](auto stream) {
            return layer.validate_secondary_regions().transform([stream] { return stream; });
        });
}

std::expected<void, StarException> TerrestrialWorldParameters::read(DataStream& ds) {
    auto base = VisitableWorldParameters::read(ds);
    if (!base)
        return base;
    return (ds >> primaryBiome >> primarySurfaceLiquid >> sizeName >> hueShift >> skyColoring >>
            dayLength >> blendSize >> blockNoiseConfig >> blendNoiseConfig >> spaceLayer >>
            atmosphereLayer >> surfaceLayer >> subsurfaceLayer >> undergroundLayers >> coreLayer)
        .transform([](auto) {});
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, TerrestrialWorldParameters::TerrestrialRegion const& region) {
    return ds << region.biome << region.blockSelector << region.fgCaveSelector
              << region.bgCaveSelector << region.fgOreSelector << region.bgOreSelector
              << region.subBlockSelector << region.caveLiquid << region.caveLiquidSeedDensity
              << region.oceanLiquid << region.oceanLiquidLevel << region.encloseLiquids
              << region.fillMicrodungeons;
}

[[nodiscard]] static std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, TerrestrialWorldParameters::TerrestrialLayer const& layer) {
    return ds << layer.layerMinHeight << layer.layerBaseHeight << layer.dungeons
              << layer.dungeonXVariance << layer.primaryRegion << layer.primarySubRegion
              << layer.secondaryRegions << layer.secondarySubRegions
              << layer.secondaryRegionSizeRange << layer.subRegionSizeRange;
}

std::expected<void, StarException> TerrestrialWorldParameters::write(DataStream& ds) const {
    auto base = VisitableWorldParameters::write(ds);
    if (!base)
        return base;
    return (ds << primaryBiome << primarySurfaceLiquid << sizeName << hueShift << skyColoring
               << dayLength << blendSize << blockNoiseConfig << blendNoiseConfig << spaceLayer
               << atmosphereLayer << surfaceLayer << subsurfaceLayer << undergroundLayers
               << coreLayer)
        .transform([](auto) {});
}

AsteroidsWorldParameters::AsteroidsWorldParameters() {
    airless = true;
}

std::expected<std::shared_ptr<AsteroidsWorldParameters>, StarException>
AsteroidsWorldParameters::create(Json const& store) {
    auto result = std::make_shared<AsteroidsWorldParameters>();
    auto base = result->load(store);
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto asteroidTopLevelValue1 = store.get_int("asteroidTopLevel");
    if (!asteroidTopLevelValue1)
        return std::unexpected(std::move(asteroidTopLevelValue1.error()));
    result->asteroidTopLevel = static_cast<int>((*asteroidTopLevelValue1));
    auto asteroidBottomLevelValue1 = store.get_int("asteroidBottomLevel");
    if (!asteroidBottomLevelValue1)
        return std::unexpected(std::move(asteroidBottomLevelValue1.error()));
    result->asteroidBottomLevel = static_cast<int>((*asteroidBottomLevelValue1));
    auto blendSizeValue1 = store.get_float("blendSize");
    if (!blendSizeValue1)
        return std::unexpected(std::move(blendSizeValue1.error()));
    result->blendSize = (*blendSizeValue1);
    auto asteroidBiomeValue1 = store.get_string("asteroidBiome");
    if (!asteroidBiomeValue1)
        return std::unexpected(std::move(asteroidBiomeValue1.error()));
    result->asteroidBiome = (*asteroidBiomeValue1);
    auto ambientLightLevelValue1 = store.get("ambientLightLevel");
    if (!ambientLightLevelValue1)
        return std::unexpected(std::move(ambientLightLevelValue1.error()));
    auto ambientLightLevelValue2 = json_to_color((*ambientLightLevelValue1));
    if (!ambientLightLevelValue2)
        return std::unexpected(std::move(ambientLightLevelValue2.error()));
    result->ambientLightLevel = (*ambientLightLevelValue2);
    return result;
}

WorldParametersType AsteroidsWorldParameters::type() const {
    return WorldParametersType::AsteroidsWorldParameters;
}

std::expected<Json, StarException> AsteroidsWorldParameters::store() const {
    auto base = VisitableWorldParameters::store();
    if (!base)
        return std::unexpected(std::move(base.error()));
    return base->set_all(JsonObject{{"asteroidTopLevel", asteroidTopLevel},
                                    {"asteroidBottomLevel", asteroidBottomLevel},
                                    {"blendSize", blendSize},
                                    {"asteroidBiome", asteroidBiome},
                                    {"ambientLightLevel", json_from_color(ambientLightLevel)}});
}

std::expected<void, StarException> AsteroidsWorldParameters::read(DataStream& ds) {
    auto base = VisitableWorldParameters::read(ds);
    if (!base)
        return base;
    return (ds >> asteroidTopLevel >> asteroidBottomLevel >> blendSize >> asteroidBiome >>
            ambientLightLevel)
        .transform([](auto) {});
}

std::expected<void, StarException> AsteroidsWorldParameters::write(DataStream& ds) const {
    auto base = VisitableWorldParameters::write(ds);
    if (!base)
        return base;
    return (ds << asteroidTopLevel << asteroidBottomLevel << blendSize << asteroidBiome
               << ambientLightLevel)
        .transform([](auto) {});
}

std::expected<std::shared_ptr<FloatingDungeonWorldParameters>, StarException>
FloatingDungeonWorldParameters::create(Json const& store) {
    auto result = std::make_shared<FloatingDungeonWorldParameters>();
    auto base = result->load(store);
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto dungeonBaseHeightValue1 = store.get_int("dungeonBaseHeight");
    if (!dungeonBaseHeightValue1)
        return std::unexpected(std::move(dungeonBaseHeightValue1.error()));
    result->dungeonBaseHeight = static_cast<int>((*dungeonBaseHeightValue1));
    auto dungeonSurfaceHeightValue1 = store.get_int("dungeonSurfaceHeight");
    if (!dungeonSurfaceHeightValue1)
        return std::unexpected(std::move(dungeonSurfaceHeightValue1.error()));
    result->dungeonSurfaceHeight = static_cast<int>((*dungeonSurfaceHeightValue1));
    auto dungeonUndergroundLevelValue1 = store.get_int("dungeonUndergroundLevel");
    if (!dungeonUndergroundLevelValue1)
        return std::unexpected(std::move(dungeonUndergroundLevelValue1.error()));
    result->dungeonUndergroundLevel = static_cast<int>((*dungeonUndergroundLevelValue1));
    auto primaryDungeonValue1 = store.get_string("primaryDungeon");
    if (!primaryDungeonValue1)
        return std::unexpected(std::move(primaryDungeonValue1.error()));
    result->primaryDungeon = (*primaryDungeonValue1);
    auto biomeValue1 = store.opt_string("biome");
    if (!biomeValue1)
        return std::unexpected(std::move(biomeValue1.error()));
    result->biome = (*biomeValue1);
    auto ambientLightLevelValue1 = store.get("ambientLightLevel");
    if (!ambientLightLevelValue1)
        return std::unexpected(std::move(ambientLightLevelValue1.error()));
    auto ambientLightLevelValue2 = json_to_color((*ambientLightLevelValue1));
    if (!ambientLightLevelValue2)
        return std::unexpected(std::move(ambientLightLevelValue2.error()));
    result->ambientLightLevel = (*ambientLightLevelValue2);
    auto dayMusic = store.opt_string("dayMusicTrack");
    if (!dayMusic)
        return std::unexpected(std::move(dayMusic.error()));
    result->dayMusicTrack = std::move(*dayMusic);
    auto nightMusic = store.opt_string("nightMusicTrack");
    if (!nightMusic)
        return std::unexpected(std::move(nightMusic.error()));
    result->nightMusicTrack = std::move(*nightMusic);
    auto dayAmbient = store.opt_string("dayAmbientNoises");
    if (!dayAmbient)
        return std::unexpected(std::move(dayAmbient.error()));
    result->dayAmbientNoises = std::move(*dayAmbient);
    auto nightAmbient = store.opt_string("nightAmbientNoises");
    if (!nightAmbient)
        return std::unexpected(std::move(nightAmbient.error()));
    result->nightAmbientNoises = std::move(*nightAmbient);
    return result;
}

WorldParametersType FloatingDungeonWorldParameters::type() const {
    return WorldParametersType::FloatingDungeonWorldParameters;
}

std::expected<Json, StarException> FloatingDungeonWorldParameters::store() const {
    auto base = VisitableWorldParameters::store();
    if (!base)
        return std::unexpected(std::move(base.error()));
    return base->set_all(
        JsonObject{{"dungeonBaseHeight", dungeonBaseHeight},
                   {"dungeonSurfaceHeight", dungeonSurfaceHeight},
                   {"dungeonUndergroundLevel", dungeonUndergroundLevel},
                   {"primaryDungeon", primaryDungeon},
                   {"biome", json_from_optional(biome)},
                   {"ambientLightLevel", json_from_color(ambientLightLevel)},
                   {"dayMusicTrack", json_from_optional(dayMusicTrack)},
                   {"nightMusicTrack", json_from_optional(nightMusicTrack)},
                   {"dayAmbientNoises", json_from_optional(dayAmbientNoises)},
                   {"nightAmbientNoises", json_from_optional(nightAmbientNoises)}});
}

std::expected<void, StarException> FloatingDungeonWorldParameters::read(DataStream& ds) {
    auto base = VisitableWorldParameters::read(ds);
    if (!base)
        return base;
    return (ds >> dungeonBaseHeight >> dungeonSurfaceHeight >> dungeonUndergroundLevel >>
            primaryDungeon >> biome >> ambientLightLevel >> dayMusicTrack >> nightMusicTrack >>
            dayAmbientNoises >> nightAmbientNoises)
        .transform([](auto) {});
}

std::expected<void, StarException> FloatingDungeonWorldParameters::write(DataStream& ds) const {
    auto base = VisitableWorldParameters::write(ds);
    if (!base)
        return base;
    return (ds << dungeonBaseHeight << dungeonSurfaceHeight << dungeonUndergroundLevel
               << primaryDungeon << biome << ambientLightLevel << dayMusicTrack << nightMusicTrack
               << dayAmbientNoises << nightAmbientNoises)
        .transform([](auto) {});
}

std::expected<Json, StarException> disk_store_visitable_world_parameters(
    std::shared_ptr<VisitableWorldParameters const> const& parameters) {
    if (!parameters)
        return {};

    auto stored = parameters->store();
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    if (!WORLD_PARAMETERS_TYPE_NAMES)
        return std::unexpected(WORLD_PARAMETERS_TYPE_NAMES.error());
    auto type = WORLD_PARAMETERS_TYPE_NAMES->get_right(parameters->type());
    if (!type)
        return std::unexpected(std::move(type.error()));
    return stored->set_all({{"type", type->get()}});
}

std::expected<std::shared_ptr<VisitableWorldParameters>, StarException>
disk_load_visitable_world_parameters(Json const& store) {
    if (store.is_null())
        return {};

    auto typeName = store.get_string("type");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    if (!WORLD_PARAMETERS_TYPE_NAMES)
        return std::unexpected(WORLD_PARAMETERS_TYPE_NAMES.error());
    auto parsedType = WORLD_PARAMETERS_TYPE_NAMES->get_left(*typeName);
    if (!parsedType)
        return std::unexpected(std::move(parsedType.error()));
    auto type = parsedType->get();
    if (type == WorldParametersType::TerrestrialWorldParameters)
        return TerrestrialWorldParameters::create(store).transform(
            [](auto parameters) -> std::shared_ptr<VisitableWorldParameters> {
                return parameters;
            });
    else if (type == WorldParametersType::AsteroidsWorldParameters)
        return AsteroidsWorldParameters::create(store).transform(
            [](auto parameters) -> std::shared_ptr<VisitableWorldParameters> {
                return parameters;
            });
    else if (type == WorldParametersType::FloatingDungeonWorldParameters)
        return FloatingDungeonWorldParameters::create(store).transform(
            [](auto parameters) -> std::shared_ptr<VisitableWorldParameters> {
                return parameters;
            });
    return std::unexpected(StarException("No such WorldParametersType"));
}

std::expected<ByteArray, StarException> net_store_visitable_world_parameters(
    std::shared_ptr<VisitableWorldParameters const> const& parameters) {
    if (!parameters)
        return {};

    DataStreamBuffer ds;
    auto type = ds.write(parameters->type());
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto written = parameters->write(ds);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return ds.take_data();
}

std::expected<std::shared_ptr<VisitableWorldParameters>, StarException>
net_load_visitable_world_parameters(std::span<char const> data) {
    if (data.empty())
        return {};

    DataStreamReader ds(data);
    auto parsedType = ds.read<WorldParametersType>();
    if (!parsedType)
        return std::unexpected(std::move(parsedType.error()));
    auto type = *parsedType;

    std::shared_ptr<VisitableWorldParameters> parameters;
    if (type == WorldParametersType::TerrestrialWorldParameters)
        parameters = std::make_shared<TerrestrialWorldParameters>();
    else if (type == WorldParametersType::AsteroidsWorldParameters)
        parameters = std::make_shared<AsteroidsWorldParameters>();
    else if (type == WorldParametersType::FloatingDungeonWorldParameters)
        parameters = std::make_shared<FloatingDungeonWorldParameters>();
    else
        return std::unexpected(StarException("No such WorldParametersType"));

    auto read = parameters->read(ds);
    if (!read)
        return std::unexpected(std::move(read.error()));

    return parameters;
}

namespace {

using TerrestrialLayer = TerrestrialWorldParameters::TerrestrialLayer;
using TerrestrialRegion = TerrestrialWorldParameters::TerrestrialRegion;

auto generation_array(Json const& config, String const& key) {
    return json_detail::require_field(config, key).and_then([](auto value) {
        return value.get().array_ref();
    });
}

auto generation_vec2f(Json const& config, String const& key) {
    return json_detail::require_field(config, key).and_then([](auto value) {
        return json_to_vec2f(value.get());
    });
}

std::expected<float, StarException> sample_threat(Vec2F range, std::uint64_t seed) {
    float const width = range[1] - range[0];
    auto const finite = classify_finite(range[0], range[1], width);
    if (!finite[0] || !finite[1])
        return std::unexpected(JsonException("threatRange endpoints must be finite"));
    auto const unit = static_random_double(seed, "ThreatLevel");
    // Preserve the float width and the 64-bit draw except when that width overflows.
    return static_cast<float>(unit * (finite[2] ? double(width) : double(range[1]) - range[0]) +
                              range[0]);
}

std::expected<StringList, StarException> read_generation_effects(Json const& config) {
    auto effects = config.find("environmentStatusEffects");
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    if (!*effects || (*effects)->get().is_null())
        return StringList{};
    return json_to_string_list((*effects)->get());
}

std::expected<void, StarException> read_generation_overrides(Json const& config,
                                                             VisitableWorldParameters& parameters) {
    auto tech = config.opt("overrideTech");
    if (!tech)
        return std::unexpected(std::move(tech.error()));
    if (*tech) {
        auto value = json_to_string_list(**tech);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters.overrideTech = std::move(*value);
    }
    auto directives = config.opt("globalDirectives");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    if (*directives) {
        auto value = json_to_directives_list(**directives);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters.globalDirectives = std::move(*value);
    }
    return {};
}

std::expected<void, StarException> read_generation_rules(Json const& config,
                                                         VisitableWorldParameters& parameters,
                                                         String const& defaultEdgeRegion) {
    auto beamName = config.get_string("beamUpRule", "Surface");
    if (!beamName)
        return std::unexpected(std::move(beamName.error()));
    if (!BEAM_UP_RULE_NAMES)
        return std::unexpected(BEAM_UP_RULE_NAMES.error());
    auto beam = BEAM_UP_RULE_NAMES->get_left(*beamName);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    parameters.beamUpRule = beam->get();
    auto deathDrops = config.get_bool("disableDeathDrops", false);
    if (!deathDrops)
        return std::unexpected(std::move(deathDrops.error()));
    parameters.disableDeathDrops = *deathDrops;
    auto edgeName = config.get_string("worldEdgeForceRegions", defaultEdgeRegion);
    if (!edgeName)
        return std::unexpected(std::move(edgeName.error()));
    if (!WORLD_EDGE_FORCE_REGION_TYPE_NAMES)
        return std::unexpected(WORLD_EDGE_FORCE_REGION_TYPE_NAMES.error());
    auto edge = WORLD_EDGE_FORCE_REGION_TYPE_NAMES->get_left(*edgeName);
    if (!edge)
        return std::unexpected(std::move(edge.error()));
    parameters.worldEdgeForceRegions = edge->get();
    return {};
}

std::expected<int, StarException> generation_height(Json const& config, String const& key) {
    auto value = config.get_float(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    double const height = *value;
    if (!is_finite(*value) || height < std::numeric_limits<int>::min() ||
        height > std::numeric_limits<int>::max())
        return std::unexpected(JsonException::format("{} is outside the layer height range", key));
    return static_cast<int>(*value);
}

std::expected<int, StarException> generation_int(std::expected<std::int64_t, StarException> value,
                                                 std::string_view key) {
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!std::in_range<int>(*value))
        return std::unexpected(JsonException::format("{} is outside the integer range", key));
    return static_cast<int>(*value);
}

template <std::integral Count>
std::expected<std::array<Count, 2>, StarException> generation_count_range(Json const& encoded,
                                                                          std::string_view key) {
    auto array = encoded.array_ref();
    if (!array || array->get().size() != 2)
        return std::unexpected(JsonException::format("{} must be an array of two counts", key));
    std::array<Count, 2> result;
    for (std::size_t i = 0; i < result.size(); ++i) {
        auto endpoint = array->get()[i].to_double();
        if (!endpoint)
            return std::unexpected(std::move(endpoint.error()));
        if (!is_finite(*endpoint) || *endpoint < 0 || *endpoint > std::numeric_limits<Count>::max())
            return std::unexpected(
                JsonException::format("{} endpoint is outside the count range", key));
        result[i] = static_cast<Count>(*endpoint);
    }
    return result;
}

template <typename... Seeds>
std::expected<String, StarException> select_region_name(JsonArray const& candidates,
                                                        Seeds const&... seeds) {
    return static_random_from(candidates, seeds...).and_then([](auto candidate) {
        return candidate.get().to_string();
    });
}

std::expected<String, StarException> select_region_biome(Json const& config, float threatLevel,
                                                         std::uint64_t seed,
                                                         std::string_view layerNameSeed) {
    auto bins = json_detail::require_field(config, "biome");
    if (!bins)
        return std::unexpected(std::move(bins.error()));
    auto bin = binned_choice_from_json(bins->get(), threatLevel);
    if (!bin)
        return std::unexpected(std::move(bin.error()));
    auto choices = bin->array_ref();
    if (!choices)
        return std::unexpected(std::move(choices.error()));
    auto const& candidates = choices->get();
    // Unlike selectors, a biome bin validates every candidate before drawing.
    for (auto const& candidate : candidates)
        if (auto name = candidate.string_ref(); !name)
            return std::unexpected(std::move(name.error()));
    if (candidates.empty())
        return String{};
    return select_region_name(candidates, seed, layerNameSeed);
}

template <typename... Seeds>
std::expected<std::optional<std::reference_wrapper<String const>>, StarException>
select_region_liquid(Json const& config, String const& key, Seeds const&... seeds) {
    auto encoded = config.find(key);
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    if (!*encoded || (*encoded)->get().is_null())
        return std::nullopt;
    auto choices = (*encoded)->get().array_ref();
    if (!choices)
        return std::unexpected(std::move(choices.error()));
    if (choices->get().empty())
        return std::nullopt;
    auto choice = static_random_from(choices->get(), seeds...);
    if (!choice)
        return std::unexpected(std::move(choice.error()));
    if (choice->get().is_null())
        return std::nullopt;
    return choice->get().string_ref().transform([](auto name) { return std::optional{name}; });
}

struct TerrestrialRegionGenerator {
    Json const& defaults;
    Json const& types;
    LiquidsDatabase const& liquids;
    float threatLevel;
    std::uint64_t seed;

    std::expected<Json, StarException> config(String const& name) const {
        return json_detail::require_field(types, name).transform([&](auto entry) {
            return json_merge(defaults, entry.get());
        });
    }

    std::expected<TerrestrialRegion, StarException>
    read_region(Json const& config, std::string_view layerNameSeed, int baseHeight) const {
        TerrestrialRegion region;
        auto biome = select_region_biome(config, threatLevel, seed, layerNameSeed);
        if (!biome)
            return std::unexpected(std::move(biome.error()));
        region.biome = std::move(*biome);

        static const std::pair<String, String TerrestrialRegion::*> selectors[]{
            {"blockSelector", &TerrestrialRegion::blockSelector},
            {"fgCaveSelector", &TerrestrialRegion::fgCaveSelector},
            {"bgCaveSelector", &TerrestrialRegion::bgCaveSelector},
            {"fgOreSelector", &TerrestrialRegion::fgOreSelector},
            {"bgOreSelector", &TerrestrialRegion::bgOreSelector},
            {"subBlockSelector", &TerrestrialRegion::subBlockSelector},
        };
        for (auto const& [key, field] : selectors) {
            auto choices = generation_array(config, key);
            if (!choices)
                return std::unexpected(std::move(choices.error()));
            // The label is literal text in the seed, not a String hash.
            auto name = select_region_name(choices->get(), seed, std::string_view(key.utf8()),
                                           layerNameSeed);
            if (!name)
                return std::unexpected(std::move(name.error()));
            region.*field = std::move(*name);
        }

        auto caveLiquid = select_region_liquid(config, "caveLiquid", seed, "caveLiquid");
        if (!caveLiquid)
            return std::unexpected(std::move(caveLiquid.error()));
        if (*caveLiquid) {
            auto range = generation_vec2f(config, "caveLiquidSeedDensityRange");
            if (!range)
                return std::unexpected(std::move(range.error()));
            auto id = liquids.liquid_id((*caveLiquid)->get());
            if (!id)
                return std::unexpected(std::move(id.error()));
            region.caveLiquid = *id;
            auto density = static_random_float_range((*range)[0], (*range)[1], seed,
                                                     "caveLiquidSeedDensity", layerNameSeed);
            if (!density)
                return std::unexpected(std::move(density.error()));
            region.caveLiquidSeedDensity = *density;
        }
        auto oceanLiquid =
            select_region_liquid(config, "oceanLiquid", seed, "oceanLiquid", layerNameSeed);
        if (!oceanLiquid)
            return std::unexpected(std::move(oceanLiquid.error()));
        if (*oceanLiquid) {
            auto id = liquids.liquid_id((*oceanLiquid)->get());
            if (!id)
                return std::unexpected(std::move(id.error()));
            region.oceanLiquid = *id;
            auto offset = config.get_int("oceanLevelOffset", 0);
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            if (*offset < std::int64_t(std::numeric_limits<int>::min()) - baseHeight ||
                *offset > std::int64_t(std::numeric_limits<int>::max()) - baseHeight)
                return std::unexpected(
                    JsonException("oceanLevelOffset is outside the ocean height range"));
            region.oceanLiquidLevel = static_cast<int>(*offset + baseHeight);
        }
        auto enclose = config.get_bool("encloseLiquids", false);
        if (!enclose)
            return std::unexpected(std::move(enclose.error()));
        region.encloseLiquids = *enclose;
        auto fill = config.get_bool("fillMicrodungeons", false);
        if (!fill)
            return std::unexpected(std::move(fill.error()));
        region.fillMicrodungeons = *fill;
        return region;
    }

    std::expected<std::pair<TerrestrialRegion, TerrestrialRegion>, StarException>
    read_region_pair(String const& regionName, String const& layerName,
                     std::string_view layerNameSeed, int baseHeight) const {
        auto parentConfig = config(regionName);
        if (!parentConfig)
            return std::unexpected(std::move(parentConfig.error()));
        auto parent = read_region(*parentConfig, layerNameSeed, baseHeight);
        if (!parent)
            return std::unexpected(std::move(parent.error()));
        auto children = generation_array(*parentConfig, "subRegion");
        if (!children)
            return std::unexpected(std::move(children.error()));
        if (children->get().empty())
            return std::pair{*parent, std::move(*parent)};

        // Subregion draws intentionally hash the full String, unlike selector seeds.
        auto name = select_region_name(children->get(), seed, layerName, regionName);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto childConfig = config(*name);
        if (!childConfig)
            return std::unexpected(std::move(childConfig.error()));
        auto child = read_region(*childConfig, layerNameSeed, baseHeight);
        if (!child)
            return std::unexpected(std::move(child.error()));
        return std::pair{std::move(*parent), std::move(*child)};
    }
};

std::expected<TerrestrialLayer, StarException>
generate_layer(Json const& config, String const& layerName,
               TerrestrialRegionGenerator const& regions) {
    TerrestrialLayer layer;
    auto minHeight = generation_height(config, "layerLevel");
    if (!minHeight)
        return std::unexpected(std::move(minHeight.error()));
    layer.layerMinHeight = *minHeight;
    auto baseHeight = generation_height(config, "baseHeight");
    if (!baseHeight)
        return std::unexpected(std::move(baseHeight.error()));
    layer.layerBaseHeight = *baseHeight;

    // Match the historical C-text prefix for primary and individual region draws.
    auto layerNameSeed = std::string_view(layerName.utf8());
    layerNameSeed = layerNameSeed.substr(0, layerNameSeed.find('\0'));
    auto primaryChoices = generation_array(config, "primaryRegion");
    if (!primaryChoices)
        return std::unexpected(std::move(primaryChoices.error()));
    auto primaryName = select_region_name(primaryChoices->get(), regions.seed, layerNameSeed,
                                          "PrimaryRegionSelection");
    if (!primaryName)
        return std::unexpected(std::move(primaryName.error()));
    auto primary = regions.read_region_pair(*primaryName, layerName, layerNameSeed, *baseHeight);
    if (!primary)
        return std::unexpected(std::move(primary.error()));
    layer.primaryRegion = std::move(primary->first);
    layer.primarySubRegion = std::move(primary->second);

    auto secondaryRange =
        json_detail::require_field(config, "secondaryRegionCount").and_then([](auto value) {
            return generation_count_range<std::int32_t>(value.get(), "secondaryRegionCount");
        });
    if (!secondaryRange)
        return std::unexpected(std::move(secondaryRange.error()));
    auto count = static_random_i32_range((*secondaryRange)[0], (*secondaryRange)[1], regions.seed,
                                         layerName, "SecondaryRegionCount");
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto secondaryChoices = generation_array(config, "secondaryRegions");
    if (!secondaryChoices)
        return std::unexpected(std::move(secondaryChoices.error()));
    auto const& candidates = secondaryChoices->get();
    if (!candidates.empty() && candidates.size() - 1 > std::numeric_limits<int>::max())
        return std::unexpected(StarException("Static shuffle index exceeds int range"));
    if (*count != 0 && !candidates.empty()) {
        auto shuffled = candidates;
        auto shuffle =
            static_random_shuffle(shuffled, regions.seed, layerName, "SecondaryRegionShuffle");
        if (!shuffle)
            return std::unexpected(std::move(shuffle.error()));
        auto const selected = std::min(std::size_t(*count), shuffled.size());
        layer.secondaryRegions.reserve(selected);
        layer.secondarySubRegions.reserve(selected);
        for (std::size_t i = 0; i < selected; ++i) {
            auto name = shuffled[i].string_ref();
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto pair =
                regions.read_region_pair(name->get(), layerName, layerNameSeed, *baseHeight);
            if (!pair)
                return std::unexpected(std::move(pair.error()));
            layer.secondaryRegions.push_back(std::move(pair->first));
            layer.secondarySubRegions.push_back(std::move(pair->second));
        }
    }

    auto secondarySize = generation_vec2f(config, "secondaryRegionSize");
    if (!secondarySize)
        return std::unexpected(std::move(secondarySize.error()));
    layer.secondaryRegionSizeRange = *secondarySize;
    auto subSize = generation_vec2f(config, "subRegionSize");
    if (!subSize)
        return std::unexpected(std::move(subSize.error()));
    layer.subRegionSizeRange = *subSize;
    auto dungeons = json_detail::require_field(config, "dungeons").and_then([](auto value) {
        return json_to_weighted_pool<String>(value.get());
    });
    if (!dungeons)
        return std::unexpected(std::move(dungeons.error()));
    std::array<std::uint32_t, 2> dungeonRange{};
    auto encodedRange = config.find("dungeonCountRange");
    if (!encodedRange)
        return std::unexpected(std::move(encodedRange.error()));
    if (*encodedRange && !(*encodedRange)->get().is_null()) {
        auto range =
            generation_count_range<std::uint32_t>((*encodedRange)->get(), "dungeonCountRange");
        if (!range)
            return std::unexpected(std::move(range.error()));
        dungeonRange = *range;
    }
    auto dungeonCount = static_random_u32_range(dungeonRange[0], dungeonRange[1], regions.seed,
                                                layerName, "DungeonCount");
    if (!dungeonCount)
        return std::unexpected(std::move(dungeonCount.error()));
    layer.dungeons =
        dungeons->select_unique(*dungeonCount,
                                static_random_hash64(regions.seed, layerName, "DungeonChoice"));
    auto variance = generation_int(config.get_int("dungeonXVariance", 0), "dungeonXVariance");
    if (!variance)
        return std::unexpected(std::move(variance.error()));
    layer.dungeonXVariance = *variance;
    return layer;
}

}  // namespace

std::expected<std::shared_ptr<TerrestrialWorldParameters>, StarException>
generate_terrestrial_world_parameters(Root& root, String const& typeName, String const& sizeName,
                                      std::uint64_t seed) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto liquids = root.content().get<LiquidsDatabase>();
    if (!liquids)
        return std::unexpected(std::move(liquids.error()));
    auto biomes = root.content().get<BiomeDatabase>();
    if (!biomes)
        return std::unexpected(std::move(biomes.error()));
    auto terrestrial = (*assets)->json("/terrestrial_worlds.config");
    if (!terrestrial)
        return std::unexpected(std::move(terrestrial.error()));
    auto regionDefaults = json_detail::require_field(*terrestrial, "regionDefaults");
    if (!regionDefaults)
        return std::unexpected(std::move(regionDefaults.error()));
    auto regionTypes = json_detail::require_field(*terrestrial, "regionTypes");
    if (!regionTypes)
        return std::unexpected(std::move(regionTypes.error()));
    auto planetDefaults = json_detail::require_field(*terrestrial, "planetDefaults");
    if (!planetDefaults)
        return std::unexpected(std::move(planetDefaults.error()));
    auto sizeConfig =
        json_detail::require_field(*terrestrial, "planetSizes").and_then([&](auto sizes) {
            return json_detail::require_field(sizes.get(), sizeName);
        });
    if (!sizeConfig)
        return std::unexpected(std::move(sizeConfig.error()));
    auto typeConfig =
        json_detail::require_field(*terrestrial, "planetTypes").and_then([&](auto types) {
            return json_detail::require_field(types.get(), typeName);
        });
    if (!typeConfig)
        return std::unexpected(std::move(typeConfig.error()));
    auto config = json_merge(planetDefaults->get(), sizeConfig->get(), typeConfig->get());
    auto gravity = generation_vec2f(config, "gravityRange");
    if (!gravity)
        return std::unexpected(std::move(gravity.error()));
    auto dayLength = generation_vec2f(config, "dayLengthRange");
    if (!dayLength)
        return std::unexpected(std::move(dayLength.error()));
    auto threat = config.query("threatRange").and_then(json_to_vec2f).and_then([&](Vec2F range) {
        return sample_threat(range, seed);
    });
    if (!threat)
        return std::unexpected(std::move(threat.error()));
    TerrestrialRegionGenerator const regions{regionDefaults->get(), regionTypes->get(), **liquids,
                                             *threat, seed};
    auto layers = json_detail::require_field(config, "layers");
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    auto readLayer =
        [&](String const& name) -> std::expected<std::optional<TerrestrialLayer>, StarException> {
        auto entry = layers->get().find(name);
        if (!entry)
            return std::unexpected(std::move(entry.error()));
        if (!*entry)
            return std::nullopt;
        auto defaults = json_detail::require_field(config, "layerDefaults");
        if (!defaults)
            return std::unexpected(std::move(defaults.error()));
        auto layerConfig = json_merge(defaults->get(), (*entry)->get());
        if (!layerConfig)
            return std::nullopt;
        auto enabled = layerConfig.get_bool("enabled");
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        if (!*enabled)
            return std::nullopt;
        return generate_layer(layerConfig, name, regions).transform([](TerrestrialLayer&& layer) {
            return std::optional{std::move(layer)};
        });
    };
    auto readRequiredLayer =
        [&](String const& name) -> std::expected<TerrestrialLayer, StarException> {
        auto layer = readLayer(name);
        if (!layer)
            return std::unexpected(std::move(layer.error()));
        if (!*layer)
            return std::unexpected(
                StarException::format("Required terrestrial layer {} is missing or disabled",
                                      name));
        return std::move(**layer);
    };

    auto surface = readRequiredLayer("surface");
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    auto parameters = std::make_shared<TerrestrialWorldParameters>();
    parameters->threatLevel = *threat;
    parameters->typeName = typeName;
    auto size = json_detail::require_field(config, "size").and_then([](auto value) {
        return json_to_vec2u(value.get());
    });
    if (!size)
        return std::unexpected(std::move(size.error()));
    parameters->worldSize = *size;
    auto gravityValue =
        static_random_float_range((*gravity)[0], (*gravity)[1], seed, "WorldGravity");
    if (!gravityValue)
        return std::unexpected(std::move(gravityValue.error()));
    parameters->gravity = *gravityValue;
    auto const& primaryBiome = surface->primaryRegion.biome;
    auto airless = (*biomes)->biome_is_airless(primaryBiome);
    if (!airless)
        return std::unexpected(std::move(airless.error()));
    parameters->airless = *airless;
    auto statusEffects = (*biomes)->biome_status_effects(primaryBiome);
    if (!statusEffects)
        return std::unexpected(std::move(statusEffects.error()));
    parameters->environmentStatusEffects = std::move(*statusEffects);
    if (auto overrides = read_generation_overrides(config, *parameters); !overrides)
        return std::unexpected(std::move(overrides.error()));
    if (auto rules = read_generation_rules(config, *parameters, "Top"); !rules)
        return std::unexpected(std::move(rules.error()));
    auto weather = (*biomes)->biome_weathers(primaryBiome, seed, *threat);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    parameters->weatherPool = std::move(*weather);
    parameters->primaryBiome = primaryBiome;
    parameters->sizeName = sizeName;
    auto hueShift =
        (*biomes)->biome_hue_shift(primaryBiome, static_random_u64(seed, "SurfaceBiomeSeed"));
    if (!hueShift)
        return std::unexpected(std::move(hueShift.error()));
    parameters->hueShift = *hueShift;
    parameters->primarySurfaceLiquid = surface->primaryRegion.oceanLiquid != EMPTY_LIQUID_ID
                                           ? surface->primaryRegion.oceanLiquid
                                           : surface->primaryRegion.caveLiquid;
    auto sky = (*biomes)->biome_sky_coloring(primaryBiome, seed);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    parameters->skyColoring = std::move(*sky);
    auto dayLengthValue =
        static_random_float_range((*dayLength)[0], (*dayLength)[1], seed, "DayLength");
    if (!dayLengthValue)
        return std::unexpected(std::move(dayLengthValue.error()));
    parameters->dayLength = *dayLengthValue;
    auto blockNoise = config.get("blockNoise");
    if (!blockNoise)
        return std::unexpected(std::move(blockNoise.error()));
    parameters->blockNoiseConfig = std::move(*blockNoise);
    auto blendNoise = config.get("blendNoise");
    if (!blendNoise)
        return std::unexpected(std::move(blendNoise.error()));
    parameters->blendNoiseConfig = std::move(*blendNoise);
    auto blendSize = config.get_float("blendSize");
    if (!blendSize)
        return std::unexpected(std::move(blendSize.error()));
    parameters->blendSize = *blendSize;

    for (auto const& [name, field] : {
             std::pair{std::string_view("space"), &TerrestrialWorldParameters::spaceLayer},
             std::pair{std::string_view("atmosphere"),
                       &TerrestrialWorldParameters::atmosphereLayer},
             std::pair{std::string_view("subsurface"),
                       &TerrestrialWorldParameters::subsurfaceLayer},
         }) {
        auto layer = readRequiredLayer(name);
        if (!layer)
            return std::unexpected(std::move(layer.error()));
        (*parameters).*field = std::move(*layer);
    }
    parameters->surfaceLayer = std::move(*surface);
    for (;;) {
        auto underground =
            readLayer(Star::format("underground{}", parameters->undergroundLayers.size() + 1));
        if (!underground)
            return std::unexpected(std::move(underground.error()));
        if (!*underground)
            break;
        parameters->undergroundLayers.push_back(std::move(**underground));
    }
    auto core = readRequiredLayer("core");
    if (!core)
        return std::unexpected(std::move(core.error()));
    parameters->coreLayer = std::move(*core);
    return parameters;
}

std::expected<std::shared_ptr<AsteroidsWorldParameters>, StarException>
generate_asteroids_world_parameters(Root& root, std::uint64_t seed) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/asteroids_worlds.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto biome = config->get_string("biome");
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    auto gravity = generation_vec2f(*config, "gravityRange");
    if (!gravity)
        return std::unexpected(std::move(gravity.error()));
    auto threat = generation_vec2f(*config, "threatRange").and_then([&](Vec2F range) {
        return sample_threat(range, seed);
    });
    if (!threat)
        return std::unexpected(std::move(threat.error()));

    auto parameters = std::make_shared<AsteroidsWorldParameters>();
    parameters->threatLevel = *threat;
    parameters->typeName = "asteroids";
    auto worldSize = json_detail::require_field(*config, "worldSize").and_then([](auto value) {
        return json_to_vec2u(value.get());
    });
    if (!worldSize)
        return std::unexpected(std::move(worldSize.error()));
    parameters->worldSize = *worldSize;
    auto gravityValue =
        static_random_float_range((*gravity)[0], (*gravity)[1], seed, "WorldGravity");
    if (!gravityValue)
        return std::unexpected(std::move(gravityValue.error()));
    parameters->gravity = *gravityValue;
    auto effects = read_generation_effects(*config);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    parameters->environmentStatusEffects = std::move(*effects);
    if (auto overrides = read_generation_overrides(*config, *parameters); !overrides)
        return std::unexpected(std::move(overrides.error()));
    if (auto rules = read_generation_rules(*config, *parameters, "TopAndBottom"); !rules)
        return std::unexpected(std::move(rules.error()));
    auto top = generation_int(config->get_int("asteroidsTop"), "asteroidsTop");
    if (!top)
        return std::unexpected(std::move(top.error()));
    parameters->asteroidTopLevel = *top;
    auto bottom = generation_int(config->get_int("asteroidsBottom"), "asteroidsBottom");
    if (!bottom)
        return std::unexpected(std::move(bottom.error()));
    parameters->asteroidBottomLevel = *bottom;
    auto blendSize = config->get_float("blendSize");
    if (!blendSize)
        return std::unexpected(std::move(blendSize.error()));
    parameters->blendSize = *blendSize;
    parameters->asteroidBiome = std::move(*biome);
    auto ambient =
        json_detail::require_field(*config, "ambientLightLevel").and_then([](auto value) {
            return json_to_color(value.get());
        });
    if (!ambient)
        return std::unexpected(std::move(ambient.error()));
    parameters->ambientLightLevel = *ambient;
    return parameters;
}

std::expected<std::shared_ptr<FloatingDungeonWorldParameters>, StarException>
generate_floating_dungeon_world_parameters(Root& root, String const& dungeonWorldName) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/dungeon_worlds.config:" + dungeonWorldName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto parameters = std::make_shared<FloatingDungeonWorldParameters>();
    auto threat = config->get_float("threatLevel", 0);
    if (!threat)
        return std::unexpected(std::move(threat.error()));
    parameters->threatLevel = *threat;
    parameters->typeName = dungeonWorldName;
    auto size = json_detail::require_field(*config, "worldSize").and_then([](auto value) {
        return json_to_vec2u(value.get());
    });
    if (!size)
        return std::unexpected(std::move(size.error()));
    parameters->worldSize = *size;
    auto gravity = config->get_float("gravity");
    if (!gravity)
        return std::unexpected(std::move(gravity.error()));
    parameters->gravity = *gravity;
    auto airless = config->get_bool("airless", false);
    if (!airless)
        return std::unexpected(std::move(airless.error()));
    parameters->airless = *airless;
    auto effects = read_generation_effects(*config);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    parameters->environmentStatusEffects = std::move(*effects);
    if (auto overrides = read_generation_overrides(*config, *parameters); !overrides)
        return std::unexpected(std::move(overrides.error()));
    auto weather = config->find("weatherPool");
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    if (*weather && !(*weather)->get().is_null()) {
        auto pool = json_to_weighted_pool<String>((*weather)->get());
        if (!pool)
            return std::unexpected(std::move(pool.error()));
        parameters->weatherPool = std::move(*pool);
    }
    if (auto rules = read_generation_rules(*config, *parameters, "Top"); !rules)
        return std::unexpected(std::move(rules.error()));

    auto height = generation_int(config->get_int("dungeonBaseHeight"), "dungeonBaseHeight");
    if (!height)
        return std::unexpected(std::move(height.error()));
    parameters->dungeonBaseHeight = *height;
    auto surface =
        generation_int(config->get_int("dungeonSurfaceHeight", *height), "dungeonSurfaceHeight");
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    parameters->dungeonSurfaceHeight = *surface;
    auto underground =
        generation_int(config->get_int("dungeonUndergroundLevel", 0), "dungeonUndergroundLevel");
    if (!underground)
        return std::unexpected(std::move(underground.error()));
    parameters->dungeonUndergroundLevel = *underground;
    auto dungeon = config->get_string("primaryDungeon");
    if (!dungeon)
        return std::unexpected(std::move(dungeon.error()));
    parameters->primaryDungeon = std::move(*dungeon);
    auto biome = config->opt_string("biome");
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    parameters->biome = std::move(*biome);
    auto ambient =
        json_detail::require_field(*config, "ambientLightLevel").and_then([](auto value) {
            return json_to_color(value.get());
        });
    if (!ambient)
        return std::unexpected(std::move(ambient.error()));
    parameters->ambientLightLevel = *ambient;

    auto readTracks = [&](String const& sharedKey, String const& dayKey, String const& nightKey,
                          std::optional<String>& day,
                          std::optional<String>& night) -> std::expected<void, StarException> {
        auto shared = config->find(sharedKey);
        if (!shared)
            return std::unexpected(std::move(shared.error()));
        if (*shared) {
            // A present null shared track suppresses both split tracks.
            auto track = (*shared)->get().opt_string();
            if (!track)
                return std::unexpected(std::move(track.error()));
            day = *track;
            night = std::move(*track);
        } else {
            auto dayTrack = config->opt_string(dayKey);
            if (!dayTrack)
                return std::unexpected(std::move(dayTrack.error()));
            day = std::move(*dayTrack);
            auto nightTrack = config->opt_string(nightKey);
            if (!nightTrack)
                return std::unexpected(std::move(nightTrack.error()));
            night = std::move(*nightTrack);
        }
        return {};
    };
    auto music = readTracks("musicTrack", "dayMusicTrack", "nightMusicTrack",
                            parameters->dayMusicTrack, parameters->nightMusicTrack);
    if (!music)
        return std::unexpected(std::move(music.error()));
    auto noises = readTracks("ambientNoises", "dayAmbientNoises", "nightAmbientNoises",
                             parameters->dayAmbientNoises, parameters->nightAmbientNoises);
    if (!noises)
        return std::unexpected(std::move(noises.error()));
    return parameters;
}

}  // namespace Star
