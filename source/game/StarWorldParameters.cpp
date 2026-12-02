import star.json;
import star.json_extra;
import star.vector;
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
    {

        auto result = ds >> typeName;

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> threatLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> worldSize;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> gravity;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> airless;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    auto items = ds.read<WeatherPool::container_type>();
    if (!items)
        return std::unexpected(std::move(items.error()));
    auto pool = WeatherPool::from_range(std::move(*items));
    if (!pool)
        return std::unexpected(std::move(pool.error()));
    weatherPool = std::move(*pool);
    {
        auto result = ds >> environmentStatusEffects;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> overrideTech;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> globalDirectives;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> beamUpRule;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> disableDeathDrops;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> terraformed;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> worldEdgeForceRegions;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException> VisitableWorldParameters::write(DataStream& ds) const {
    {

        auto result = ds << typeName;

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << threatLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << worldSize;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << gravity;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << airless;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds.write_container<WeatherPool::container_type>(weatherPool.items());
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << environmentStatusEffects;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << overrideTech;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << globalDirectives;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << beamUpRule;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << disableDeathDrops;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << terraformed;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << worldEdgeForceRegions;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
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
        auto caveLiquidValue1 = config.get_uint("caveLiquid");
        if (!caveLiquidValue1)
            return std::unexpected(std::move(caveLiquidValue1.error()));
        region.caveLiquid = static_cast<LiquidId>((*caveLiquidValue1));
        auto caveLiquidSeedDensityValue1 = config.get_float("caveLiquidSeedDensity");
        if (!caveLiquidSeedDensityValue1)
            return std::unexpected(std::move(caveLiquidSeedDensityValue1.error()));
        region.caveLiquidSeedDensity = std::move(*caveLiquidSeedDensityValue1);
        auto oceanLiquidValue1 = config.get_uint("oceanLiquid");
        if (!oceanLiquidValue1)
            return std::unexpected(std::move(oceanLiquidValue1.error()));
        region.oceanLiquid = static_cast<LiquidId>((*oceanLiquidValue1));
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
        auto secondaryRegions = config.get_array("secondaryRegions");
        if (!secondaryRegions)
            return std::unexpected(std::move(secondaryRegions.error()));
        for (auto const& entry : *secondaryRegions) {
            auto region = loadTerrestrialRegion(entry);
            if (!region)
                return std::unexpected(std::move(region.error()));
            layer.secondaryRegions.push_back(std::move(*region));
        }
        auto secondarySubRegions = config.get_array("secondarySubRegions");
        if (!secondarySubRegions)
            return std::unexpected(std::move(secondarySubRegions.error()));
        for (auto const& entry : *secondarySubRegions) {
            auto region = loadTerrestrialRegion(entry);
            if (!region)
                return std::unexpected(std::move(region.error()));
            layer.secondarySubRegions.push_back(std::move(*region));
        }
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
        return layer;
    };

    auto primaryBiomeValue1 = store.get_string("primaryBiome");
    if (!primaryBiomeValue1)
        return std::unexpected(std::move(primaryBiomeValue1.error()));
    result->primaryBiome = std::move(*primaryBiomeValue1);
    auto primarySurfaceLiquidValue1 = store.get_uint("surfaceLiquid");
    if (!primarySurfaceLiquidValue1)
        return std::unexpected(std::move(primarySurfaceLiquidValue1.error()));
    result->primarySurfaceLiquid = std::move(*primarySurfaceLiquidValue1);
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
    auto layers = store.get_array("undergroundLayers");
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    for (auto const& entry : *layers) {
        auto layer = loadTerrestrialLayer(entry);
        if (!layer)
            return std::unexpected(std::move(layer.error()));
        result->undergroundLayers.push_back(std::move(*layer));
    }
    auto coreLayerValue1 = store.get("coreLayer");
    if (!coreLayerValue1)
        return std::unexpected(std::move(coreLayerValue1.error()));
    auto coreLayerValue2 = loadTerrestrialLayer((*coreLayerValue1));
    if (!coreLayerValue2)
        return std::unexpected(std::move(coreLayerValue2.error()));
    result->coreLayer = std::move(*coreLayerValue2);
    return result;
}

TerrestrialWorldParameters& TerrestrialWorldParameters::operator=(
    TerrestrialWorldParameters const& terrestrialWorldParameters) {
    this->primaryBiome = terrestrialWorldParameters.primaryBiome;
    this->primarySurfaceLiquid = terrestrialWorldParameters.primarySurfaceLiquid;
    this->sizeName = terrestrialWorldParameters.sizeName;
    this->hueShift = terrestrialWorldParameters.hueShift;

    this->skyColoring = terrestrialWorldParameters.skyColoring;
    this->dayLength = terrestrialWorldParameters.dayLength;

    this->blockNoiseConfig = terrestrialWorldParameters.blockNoiseConfig;
    this->blendNoiseConfig = terrestrialWorldParameters.blendNoiseConfig;
    this->blendSize = terrestrialWorldParameters.blendSize;

    this->spaceLayer = terrestrialWorldParameters.spaceLayer;
    this->atmosphereLayer = terrestrialWorldParameters.atmosphereLayer;
    this->surfaceLayer = terrestrialWorldParameters.surfaceLayer;
    this->subsurfaceLayer = terrestrialWorldParameters.subsurfaceLayer;
    this->undergroundLayers = terrestrialWorldParameters.undergroundLayers;
    this->coreLayer = terrestrialWorldParameters.coreLayer;
    return *this;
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
    {

        auto result = ds >> region.biome;

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.blockSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.fgCaveSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.bgCaveSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.fgOreSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.bgOreSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.subBlockSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.caveLiquid;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.caveLiquidSeedDensity;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.oceanLiquid;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.oceanLiquidLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.encloseLiquids;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> region.fillMicrodungeons;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return std::ref(ds);
}

std::expected<void, StarException> TerrestrialWorldParameters::read(DataStream& ds) {
    auto readTerrestrialLayer = [](DataStream& ds,
                                   TerrestrialLayer& layer) -> std::expected<void, StarException> {
        {
            auto result = ds >> layer.layerMinHeight;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.layerBaseHeight;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.dungeons;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.dungeonXVariance;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.primaryRegion;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.primarySubRegion;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.secondaryRegions;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.secondarySubRegions;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.secondaryRegionSizeRange;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds >> layer.subRegionSizeRange;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        return {};
    };

    {

        auto result = VisitableWorldParameters::read(ds);

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> primaryBiome;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> primarySurfaceLiquid;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> sizeName;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> hueShift;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> skyColoring;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> dayLength;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> blendSize;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> blockNoiseConfig;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> blendNoiseConfig;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = readTerrestrialLayer(ds, spaceLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = readTerrestrialLayer(ds, atmosphereLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = readTerrestrialLayer(ds, surfaceLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = readTerrestrialLayer(ds, subsurfaceLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds.read_container(undergroundLayers, readTerrestrialLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = readTerrestrialLayer(ds, coreLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, TerrestrialWorldParameters::TerrestrialRegion const& region) {
    {

        auto result = ds << region.biome;

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.blockSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.fgCaveSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.bgCaveSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.fgOreSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.bgOreSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.subBlockSelector;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.caveLiquid;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.caveLiquidSeedDensity;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.oceanLiquid;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.oceanLiquidLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.encloseLiquids;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << region.fillMicrodungeons;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return std::ref(ds);
}

std::expected<void, StarException> TerrestrialWorldParameters::write(DataStream& ds) const {
    auto writeTerrestrialLayer =
        [](DataStream& ds, TerrestrialLayer const& layer) -> std::expected<void, StarException> {
        {
            auto result = ds << layer.layerMinHeight;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.layerBaseHeight;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.dungeons;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.dungeonXVariance;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.primaryRegion;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.primarySubRegion;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.secondaryRegions;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.secondarySubRegions;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.secondaryRegionSizeRange;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = ds << layer.subRegionSizeRange;
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        return {};
    };

    {

        auto result = VisitableWorldParameters::write(ds);

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << primaryBiome;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << primarySurfaceLiquid;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << sizeName;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << hueShift;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << skyColoring;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << dayLength;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << blendSize;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << blockNoiseConfig;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << blendNoiseConfig;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = writeTerrestrialLayer(ds, spaceLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = writeTerrestrialLayer(ds, atmosphereLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = writeTerrestrialLayer(ds, surfaceLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = writeTerrestrialLayer(ds, subsurfaceLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds.write_container(undergroundLayers, writeTerrestrialLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = writeTerrestrialLayer(ds, coreLayer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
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
    {

        auto result = VisitableWorldParameters::read(ds);

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> asteroidTopLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> asteroidBottomLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> blendSize;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> asteroidBiome;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> ambientLightLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException> AsteroidsWorldParameters::write(DataStream& ds) const {
    {

        auto result = VisitableWorldParameters::write(ds);

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << asteroidTopLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << asteroidBottomLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << blendSize;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << asteroidBiome;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << ambientLightLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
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
    {

        auto result = VisitableWorldParameters::read(ds);

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> dungeonBaseHeight;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> dungeonSurfaceHeight;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> dungeonUndergroundLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> primaryDungeon;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> biome;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> ambientLightLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> dayMusicTrack;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> nightMusicTrack;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> dayAmbientNoises;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds >> nightAmbientNoises;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException> FloatingDungeonWorldParameters::write(DataStream& ds) const {
    {

        auto result = VisitableWorldParameters::write(ds);

        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << dungeonBaseHeight;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << dungeonSurfaceHeight;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << dungeonUndergroundLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << primaryDungeon;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << biome;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << ambientLightLevel;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << dayMusicTrack;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << nightMusicTrack;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << dayAmbientNoises;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    {
        auto result = ds << nightAmbientNoises;
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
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
net_load_visitable_world_parameters(ByteArray data) {
    if (data.empty())
        return {};

    DataStreamBuffer ds(std::move(data));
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

std::expected<std::shared_ptr<TerrestrialWorldParameters>, StarException>
generate_terrestrial_world_parameters(Root& root, String const& typeName, String const& sizeName,
                                      std::uint64_t seed) {
    auto autoassetsResult1 = root.assets();
    if (!autoassetsResult1)
        return std::unexpected(std::move(autoassetsResult1.error()));
    auto assets = std::move((*autoassetsResult1));
    auto liquidsDatabase = root.liquids_database();
    if (!liquidsDatabase)
        return std::unexpected(std::move(liquidsDatabase.error()));
    auto biomeDatabaseResult = root.biome_database();
    if (!biomeDatabaseResult)
        return std::unexpected(std::move(biomeDatabaseResult.error()));
    auto biomeDatabase = std::move((*biomeDatabaseResult));
    auto autoterrestrialConfigResult1 = assets->json("/terrestrial_worlds.config");
    if (!autoterrestrialConfigResult1)
        return std::unexpected(std::move(autoterrestrialConfigResult1.error()));
    auto terrestrialConfig = std::move((*autoterrestrialConfigResult1));
    auto autoregionDefaultsResult1 = terrestrialConfig.get("regionDefaults");
    if (!autoregionDefaultsResult1)
        return std::unexpected(std::move(autoregionDefaultsResult1.error()));
    auto regionDefaults = std::move((*autoregionDefaultsResult1));
    auto autoregionTypesResult1 = terrestrialConfig.get("regionTypes");
    if (!autoregionTypesResult1)
        return std::unexpected(std::move(autoregionTypesResult1.error()));
    auto regionTypes = std::move((*autoregionTypesResult1));
    auto autobaseConfigResult1 = terrestrialConfig.get("planetDefaults");
    if (!autobaseConfigResult1)
        return std::unexpected(std::move(autobaseConfigResult1.error()));
    auto baseConfig = std::move((*autobaseConfigResult1));
    auto autosizeConfigResult1 = terrestrialConfig.get("planetSizes");
    if (!autosizeConfigResult1)
        return std::unexpected(std::move(autosizeConfigResult1.error()));
    auto autosizeConfigResult2 = (*autosizeConfigResult1).get(sizeName);
    if (!autosizeConfigResult2)
        return std::unexpected(std::move(autosizeConfigResult2.error()));
    auto sizeConfig = std::move((*autosizeConfigResult2));
    auto autotypeConfigResult1 = terrestrialConfig.get("planetTypes");
    if (!autotypeConfigResult1)
        return std::unexpected(std::move(autotypeConfigResult1.error()));
    auto autotypeConfigResult2 = (*autotypeConfigResult1).get(typeName);
    if (!autotypeConfigResult2)
        return std::unexpected(std::move(autotypeConfigResult2.error()));
    auto typeConfig = std::move((*autotypeConfigResult2));
    auto config = json_merge(baseConfig, sizeConfig, typeConfig);
    auto autogravityRangeResult1 = config.get("gravityRange");
    if (!autogravityRangeResult1)
        return std::unexpected(std::move(autogravityRangeResult1.error()));
    auto autogravityRangeResult2 = json_to_vec2f((*autogravityRangeResult1));
    if (!autogravityRangeResult2)
        return std::unexpected(std::move(autogravityRangeResult2.error()));
    auto gravityRange = std::move((*autogravityRangeResult2));
    auto autodayLengthRangeResult1 = config.get("dayLengthRange");
    if (!autodayLengthRangeResult1)
        return std::unexpected(std::move(autodayLengthRangeResult1.error()));
    auto autodayLengthRangeResult2 = json_to_vec2f((*autodayLengthRangeResult1));
    if (!autodayLengthRangeResult2)
        return std::unexpected(std::move(autodayLengthRangeResult2.error()));
    auto dayLengthRange = std::move((*autodayLengthRangeResult2));
    auto autothreatLevelRangeResult1 = config.query("threatRange");
    if (!autothreatLevelRangeResult1)
        return std::unexpected(std::move(autothreatLevelRangeResult1.error()));
    auto autothreatLevelRangeResult2 = json_to_vec2f((*autothreatLevelRangeResult1));
    if (!autothreatLevelRangeResult2)
        return std::unexpected(std::move(autothreatLevelRangeResult2.error()));
    auto threatLevelRange = std::move((*autothreatLevelRangeResult2));
    auto threatLevel = std::move(static_cast<float>(
        static_random_double(seed, "ThreatLevel") * (threatLevelRange[1] - threatLevelRange[0]) +
        threatLevelRange[0]));
    auto surfaceBiomeSeed = std::move(static_random_u64(seed, "SurfaceBiomeSeed"));

    auto readRegion = [&liquids = **liquidsDatabase, threatLevel,
                       seed](Json const& regionConfig, String const& layerName, int layerBaseHeight)
        -> std::expected<TerrestrialWorldParameters::TerrestrialRegion, StarException> {
        auto layerNameSeed = std::string_view(layerName.utf8());
        // These seeds historically hashed C text, stopping at the first NUL byte.
        layerNameSeed = layerNameSeed.substr(0, layerNameSeed.find('\0'));
        TerrestrialWorldParameters::TerrestrialRegion region;
        auto autobiomeChoicesResult1 = regionConfig.get("biome");
        if (!autobiomeChoicesResult1)
            return std::unexpected(std::move(autobiomeChoicesResult1.error()));
        auto autobiomeChoicesResult2 =
            binned_choice_from_json((*autobiomeChoicesResult1), threatLevel);
        if (!autobiomeChoicesResult2)
            return std::unexpected(std::move(autobiomeChoicesResult2.error()));
        auto autobiomeChoicesResult3 = json_to_string_list((*autobiomeChoicesResult2));
        if (!autobiomeChoicesResult3)
            return std::unexpected(std::move(autobiomeChoicesResult3.error()));
        auto biomeChoices = std::move((*autobiomeChoicesResult3));
        auto selectedBiome = static_random_value_from(biomeChoices, seed, layerNameSeed);
        if (!selectedBiome)
            return std::unexpected(std::move(selectedBiome.error()));
        region.biome = std::move(*selectedBiome);
        auto blockSelectorChoices = regionConfig.get_array("blockSelector");
        if (!blockSelectorChoices)
            return std::unexpected(std::move(blockSelectorChoices.error()));
        auto blockSelectorChoice =
            static_random_from((*blockSelectorChoices), seed, "blockSelector", layerNameSeed);
        if (!blockSelectorChoice)
            return std::unexpected(std::move(blockSelectorChoice.error()));
        auto blockSelectorName = blockSelectorChoice->get().to_string();
        if (!blockSelectorName)
            return std::unexpected(std::move(blockSelectorName.error()));
        region.blockSelector = std::move((*blockSelectorName));
        auto foregroundCaveSelectorChoices = regionConfig.get_array("fgCaveSelector");
        if (!foregroundCaveSelectorChoices)
            return std::unexpected(std::move(foregroundCaveSelectorChoices.error()));
        auto foregroundCaveSelectorChoice =
            static_random_from((*foregroundCaveSelectorChoices), seed, "fgCaveSelector",
                               layerNameSeed);
        if (!foregroundCaveSelectorChoice)
            return std::unexpected(std::move(foregroundCaveSelectorChoice.error()));
        auto foregroundCaveSelectorName = foregroundCaveSelectorChoice->get().to_string();
        if (!foregroundCaveSelectorName)
            return std::unexpected(std::move(foregroundCaveSelectorName.error()));
        region.fgCaveSelector = std::move((*foregroundCaveSelectorName));
        auto backgroundCaveSelectorChoices = regionConfig.get_array("bgCaveSelector");
        if (!backgroundCaveSelectorChoices)
            return std::unexpected(std::move(backgroundCaveSelectorChoices.error()));
        auto backgroundCaveSelectorChoice =
            static_random_from((*backgroundCaveSelectorChoices), seed, "bgCaveSelector",
                               layerNameSeed);
        if (!backgroundCaveSelectorChoice)
            return std::unexpected(std::move(backgroundCaveSelectorChoice.error()));
        auto backgroundCaveSelectorName = backgroundCaveSelectorChoice->get().to_string();
        if (!backgroundCaveSelectorName)
            return std::unexpected(std::move(backgroundCaveSelectorName.error()));
        region.bgCaveSelector = std::move((*backgroundCaveSelectorName));
        auto foregroundOreSelectorChoices = regionConfig.get_array("fgOreSelector");
        if (!foregroundOreSelectorChoices)
            return std::unexpected(std::move(foregroundOreSelectorChoices.error()));
        auto foregroundOreSelectorChoice = static_random_from((*foregroundOreSelectorChoices), seed,
                                                              "fgOreSelector", layerNameSeed);
        if (!foregroundOreSelectorChoice)
            return std::unexpected(std::move(foregroundOreSelectorChoice.error()));
        auto foregroundOreSelectorName = foregroundOreSelectorChoice->get().to_string();
        if (!foregroundOreSelectorName)
            return std::unexpected(std::move(foregroundOreSelectorName.error()));
        region.fgOreSelector = std::move((*foregroundOreSelectorName));
        auto backgroundOreSelectorChoices = regionConfig.get_array("bgOreSelector");
        if (!backgroundOreSelectorChoices)
            return std::unexpected(std::move(backgroundOreSelectorChoices.error()));
        auto backgroundOreSelectorChoice = static_random_from((*backgroundOreSelectorChoices), seed,
                                                              "bgOreSelector", layerNameSeed);
        if (!backgroundOreSelectorChoice)
            return std::unexpected(std::move(backgroundOreSelectorChoice.error()));
        auto backgroundOreSelectorName = backgroundOreSelectorChoice->get().to_string();
        if (!backgroundOreSelectorName)
            return std::unexpected(std::move(backgroundOreSelectorName.error()));
        region.bgOreSelector = std::move((*backgroundOreSelectorName));
        auto subBlockSelectorChoices = regionConfig.get_array("subBlockSelector");
        if (!subBlockSelectorChoices)
            return std::unexpected(std::move(subBlockSelectorChoices.error()));
        auto subBlockSelectorChoice =
            static_random_from((*subBlockSelectorChoices), seed, "subBlockSelector", layerNameSeed);
        if (!subBlockSelectorChoice)
            return std::unexpected(std::move(subBlockSelectorChoice.error()));
        auto subBlockSelectorName = subBlockSelectorChoice->get().to_string();
        if (!subBlockSelectorName)
            return std::unexpected(std::move(subBlockSelectorName.error()));
        region.subBlockSelector = std::move((*subBlockSelectorName));
        auto caveLiquidChoices = regionConfig.get_array("caveLiquid", {});
        if (!caveLiquidChoices)
            return std::unexpected(std::move(caveLiquidChoices.error()));
        auto selectedCaveLiquid =
            static_random_value_from((*caveLiquidChoices), seed, "caveLiquid");
        if (!selectedCaveLiquid)
            return std::unexpected(std::move(selectedCaveLiquid.error()));
        auto caveLiquidName = selectedCaveLiquid->opt_string();
        if (!caveLiquidName)
            return std::unexpected(std::move(caveLiquidName.error()));
        if (*caveLiquidName) {
            auto autocaveLiquidSeedDensityRangeResult1 =
                regionConfig.get("caveLiquidSeedDensityRange");
            if (!autocaveLiquidSeedDensityRangeResult1)
                return std::unexpected(std::move(autocaveLiquidSeedDensityRangeResult1.error()));
            auto autocaveLiquidSeedDensityRangeResult2 =
                json_to_vec2f((*autocaveLiquidSeedDensityRangeResult1));
            if (!autocaveLiquidSeedDensityRangeResult2)
                return std::unexpected(std::move(autocaveLiquidSeedDensityRangeResult2.error()));
            auto caveLiquidSeedDensityRange = std::move((*autocaveLiquidSeedDensityRangeResult2));
            auto caveLiquidId = liquids.liquid_id(**caveLiquidName);
            if (!caveLiquidId)
                return std::unexpected(std::move(caveLiquidId.error()));
            region.caveLiquid = *caveLiquidId;
            auto caveLiquidDensity =
                static_random_float_range(caveLiquidSeedDensityRange[0],
                                          caveLiquidSeedDensityRange[1], seed,
                                          "caveLiquidSeedDensity", layerNameSeed);
            if (!caveLiquidDensity)
                return std::unexpected(std::move(caveLiquidDensity.error()));
            region.caveLiquidSeedDensity = *caveLiquidDensity;
        } else {
            region.caveLiquid = EMPTY_LIQUID_ID;
            region.caveLiquidSeedDensity = 0.0f;
        }
        auto oceanLiquidChoices = regionConfig.get_array("oceanLiquid", {});
        if (!oceanLiquidChoices)
            return std::unexpected(std::move(oceanLiquidChoices.error()));
        auto selectedOceanLiquid =
            static_random_value_from((*oceanLiquidChoices), seed, "oceanLiquid", layerNameSeed);
        if (!selectedOceanLiquid)
            return std::unexpected(std::move(selectedOceanLiquid.error()));
        auto oceanLiquidName = selectedOceanLiquid->opt_string();
        if (!oceanLiquidName)
            return std::unexpected(std::move(oceanLiquidName.error()));
        if (*oceanLiquidName) {
            auto oceanLiquidId = liquids.liquid_id(**oceanLiquidName);
            if (!oceanLiquidId)
                return std::unexpected(std::move(oceanLiquidId.error()));
            region.oceanLiquid = *oceanLiquidId;
            auto regionoceanLiquidLevelResult1 = regionConfig.get_int("oceanLevelOffset", 0);
            if (!regionoceanLiquidLevelResult1)
                return std::unexpected(std::move(regionoceanLiquidLevelResult1.error()));
            region.oceanLiquidLevel =
                std::move(static_cast<int>((*regionoceanLiquidLevelResult1) + layerBaseHeight));
        } else {
            region.oceanLiquid = EMPTY_LIQUID_ID;
            region.oceanLiquidLevel = 0;
        }
        auto regionencloseLiquidsResult1 = regionConfig.get_bool("encloseLiquids", false);
        if (!regionencloseLiquidsResult1)
            return std::unexpected(std::move(regionencloseLiquidsResult1.error()));
        region.encloseLiquids = std::move((*regionencloseLiquidsResult1));
        auto regionfillMicrodungeonsResult1 = regionConfig.get_bool("fillMicrodungeons", false);
        if (!regionfillMicrodungeonsResult1)
            return std::unexpected(std::move(regionfillMicrodungeonsResult1.error()));
        region.fillMicrodungeons = std::move((*regionfillMicrodungeonsResult1));
        return region;
    };

    auto readLayer = [readRegion, regionDefaults, regionTypes, seed,
                      config](String const& layerName)
        -> std::expected<std::optional<TerrestrialWorldParameters::TerrestrialLayer>,
                         StarException> {
        auto autocontainsLayerResult1 = config.get("layers");
        if (!autocontainsLayerResult1)
            return std::unexpected(std::move(autocontainsLayerResult1.error()));
        auto autocontainsLayerResult2 = (*autocontainsLayerResult1).contains(layerName);
        if (!autocontainsLayerResult2)
            return std::unexpected(std::move(autocontainsLayerResult2.error()));
        auto containsLayer = std::move((*autocontainsLayerResult2));
        if (!containsLayer)
            return {};
        auto autolayerConfigResult1 = config.get("layerDefaults");
        if (!autolayerConfigResult1)
            return std::unexpected(std::move(autolayerConfigResult1.error()));
        auto autolayerConfigResult2 = config.get("layers");
        if (!autolayerConfigResult2)
            return std::unexpected(std::move(autolayerConfigResult2.error()));
        auto autolayerConfigResult3 = (*autolayerConfigResult2).get(layerName);
        if (!autolayerConfigResult3)
            return std::unexpected(std::move(autolayerConfigResult3.error()));
        auto layerConfig = json_merge((*autolayerConfigResult1), (*autolayerConfigResult3));
        if (!layerConfig)
            return {};
        auto autoenabledResult1 = layerConfig.get_bool("enabled");
        if (!autoenabledResult1)
            return std::unexpected(std::move(autoenabledResult1.error()));
        auto enabled = std::move((*autoenabledResult1));
        if (!enabled)
            return {};
        TerrestrialWorldParameters::TerrestrialLayer layer;
        auto layerlayerMinHeightResult1 = layerConfig.get_float("layerLevel");
        if (!layerlayerMinHeightResult1)
            return std::unexpected(std::move(layerlayerMinHeightResult1.error()));
        layer.layerMinHeight = std::move(static_cast<int>((*layerlayerMinHeightResult1)));
        auto layerlayerBaseHeightResult1 = layerConfig.get_float("baseHeight");
        if (!layerlayerBaseHeightResult1)
            return std::unexpected(std::move(layerlayerBaseHeightResult1.error()));
        layer.layerBaseHeight = std::move(static_cast<int>((*layerlayerBaseHeightResult1)));
        auto autoprimaryRegionListResult1 = layerConfig.get_array("primaryRegion");
        if (!autoprimaryRegionListResult1)
            return std::unexpected(std::move(autoprimaryRegionListResult1.error()));
        auto primaryRegionList = std::move((*autoprimaryRegionListResult1));
        auto layerNameSeed = std::string_view(layerName.utf8());
        // Match the historical C-text prefix without changing full-String seeds below.
        layerNameSeed = layerNameSeed.substr(0, layerNameSeed.find('\0'));
        auto primaryRegionName =
            static_random_from(primaryRegionList, seed, layerNameSeed, "PrimaryRegionSelection");
        if (!primaryRegionName)
            return std::unexpected(std::move(primaryRegionName.error()));
        auto primaryRegionConfigurationName = primaryRegionName->get().to_string();
        if (!primaryRegionConfigurationName)
            return std::unexpected(std::move(primaryRegionConfigurationName.error()));
        auto primaryRegionConfigName = std::move((*primaryRegionConfigurationName));
        auto primaryRegionConfigEntry = regionTypes.get(primaryRegionConfigName);
        if (!primaryRegionConfigEntry)
            return std::unexpected(std::move(primaryRegionConfigEntry.error()));
        Json primaryRegionConfig = json_merge(regionDefaults, (*primaryRegionConfigEntry));
        auto layerprimaryRegionResult1 =
            readRegion(primaryRegionConfig, layerName, layer.layerBaseHeight);
        if (!layerprimaryRegionResult1)
            return std::unexpected(std::move(layerprimaryRegionResult1.error()));
        layer.primaryRegion = std::move((*layerprimaryRegionResult1));
        {
            auto autosubRegionListResult1 = primaryRegionConfig.get_array("subRegion");
            if (!autosubRegionListResult1)
                return std::unexpected(std::move(autosubRegionListResult1.error()));
            auto subRegionList = std::move((*autosubRegionListResult1));
            Json subRegionConfig;
            if (!subRegionList.empty()) {
                auto subregionChoice =
                    static_random_from(subRegionList, seed, layerName, primaryRegionConfigName);
                if (!subregionChoice)
                    return std::unexpected(std::move(subregionChoice.error()));
                auto subregionName = subregionChoice->get().to_string();
                if (!subregionName)
                    return std::unexpected(std::move(subregionName.error()));
                String subRegionName = std::move((*subregionName));
                auto subRegionConfigResult1 = regionTypes.get(subRegionName);
                if (!subRegionConfigResult1)
                    return std::unexpected(std::move(subRegionConfigResult1.error()));
                subRegionConfig = json_merge(regionDefaults, (*subRegionConfigResult1));
            } else {
                subRegionConfig = primaryRegionConfig;
            }
            auto layerprimarySubRegionResult1 =
                readRegion(subRegionConfig, layerName, layer.layerBaseHeight);
            if (!layerprimarySubRegionResult1)
                return std::unexpected(std::move(layerprimarySubRegionResult1.error()));
            layer.primarySubRegion = std::move((*layerprimarySubRegionResult1));
        }
        auto encodedSecondaryCountRange = layerConfig.get("secondaryRegionCount");
        if (!encodedSecondaryCountRange)
            return std::unexpected(std::move(encodedSecondaryCountRange.error()));
        auto decodedSecondaryCountRange = json_to_vec2u((*encodedSecondaryCountRange));
        if (!decodedSecondaryCountRange)
            return std::unexpected(std::move(decodedSecondaryCountRange.error()));
        Vec2U secondaryRegionCountRange = std::move((*decodedSecondaryCountRange));
        auto sampledSecondaryCount =
            static_random_i32_range(static_cast<int>(secondaryRegionCountRange[0]),
                                    static_cast<int>(secondaryRegionCountRange[1]), seed, layerName,
                                    "SecondaryRegionCount");
        if (!sampledSecondaryCount)
            return std::unexpected(std::move(sampledSecondaryCount.error()));
        int secondaryRegionCount = *sampledSecondaryCount;
        auto autosecondaryRegionListResult1 = layerConfig.get_array("secondaryRegions");
        if (!autosecondaryRegionListResult1)
            return std::unexpected(std::move(autosecondaryRegionListResult1.error()));
        auto secondaryRegionList = std::move((*autosecondaryRegionListResult1));
        if (!secondaryRegionList.empty()) {
            auto shuffled = static_random_shuffle(secondaryRegionList, seed, layerName,
                                                  "SecondaryRegionShuffle");
            if (!shuffled)
                return std::unexpected(std::move(shuffled.error()));
            for (auto const& regionName : secondaryRegionList) {
                if (secondaryRegionCount <= 0)
                    break;
                auto secondaryRegionName = regionName.to_string();
                if (!secondaryRegionName)
                    return std::unexpected(std::move(secondaryRegionName.error()));
                auto secondaryRegionConfigEntry = regionTypes.get((*secondaryRegionName));
                if (!secondaryRegionConfigEntry)
                    return std::unexpected(std::move(secondaryRegionConfigEntry.error()));
                Json secondaryRegionConfig =
                    json_merge(regionDefaults, (*secondaryRegionConfigEntry));
                auto autoregionResult1 =
                    readRegion(secondaryRegionConfig, layerName, layer.layerBaseHeight);
                if (!autoregionResult1)
                    return std::unexpected(std::move(autoregionResult1.error()));
                auto region = std::move((*autoregionResult1));
                layer.secondaryRegions.push_back(std::move(region));
                auto autosubRegionListResult1 = secondaryRegionConfig.get_array("subRegion");
                if (!autosubRegionListResult1)
                    return std::unexpected(std::move(autosubRegionListResult1.error()));
                auto subRegionList = std::move((*autosubRegionListResult1));
                Json subRegionConfig;
                if (!subRegionList.empty()) {
                    auto subregionChoice = regionName.to_string();
                    if (!subregionChoice)
                        return std::unexpected(std::move(subregionChoice.error()));
                    auto subregionName =
                        static_random_from(subRegionList, seed, layerName, (*subregionChoice));
                    if (!subregionName)
                        return std::unexpected(std::move(subregionName.error()));
                    auto selectedSubregionName = subregionName->get().to_string();
                    if (!selectedSubregionName)
                        return std::unexpected(std::move(selectedSubregionName.error()));
                    String subRegionName = std::move((*selectedSubregionName));
                    auto subRegionConfigResult1 = regionTypes.get(subRegionName);
                    if (!subRegionConfigResult1)
                        return std::unexpected(std::move(subRegionConfigResult1.error()));
                    subRegionConfig = json_merge(regionDefaults, (*subRegionConfigResult1));
                } else {
                    subRegionConfig = secondaryRegionConfig;
                }
                auto autosubRegionResult1 =
                    readRegion(subRegionConfig, layerName, layer.layerBaseHeight);
                if (!autosubRegionResult1)
                    return std::unexpected(std::move(autosubRegionResult1.error()));
                auto subRegion = std::move((*autosubRegionResult1));
                layer.secondarySubRegions.push_back(std::move(subRegion));
                --secondaryRegionCount;
            }
        }
        auto layersecondaryRegionSizeRangeResult1 = layerConfig.get("secondaryRegionSize");
        if (!layersecondaryRegionSizeRangeResult1)
            return std::unexpected(std::move(layersecondaryRegionSizeRangeResult1.error()));
        auto layersecondaryRegionSizeRangeResult2 =
            json_to_vec2f((*layersecondaryRegionSizeRangeResult1));
        if (!layersecondaryRegionSizeRangeResult2)
            return std::unexpected(std::move(layersecondaryRegionSizeRangeResult2.error()));
        layer.secondaryRegionSizeRange = std::move((*layersecondaryRegionSizeRangeResult2));
        auto layersubRegionSizeRangeResult1 = layerConfig.get("subRegionSize");
        if (!layersubRegionSizeRangeResult1)
            return std::unexpected(std::move(layersubRegionSizeRangeResult1.error()));
        auto layersubRegionSizeRangeResult2 = json_to_vec2f((*layersubRegionSizeRangeResult1));
        if (!layersubRegionSizeRangeResult2)
            return std::unexpected(std::move(layersubRegionSizeRangeResult2.error()));
        layer.subRegionSizeRange = std::move((*layersubRegionSizeRangeResult2));
        auto dungeonPoolJson = layerConfig.get("dungeons");
        if (!dungeonPoolJson)
            return std::unexpected(std::move(dungeonPoolJson.error()));
        auto dungeonPoolResult = json_to_weighted_pool<String>((*dungeonPoolJson));
        if (!dungeonPoolResult)
            return std::unexpected(std::move(dungeonPoolResult.error()));
        WeightedPool<String> dungeonPool = std::move((*dungeonPoolResult));
        Vec2U dungeonCountRange{};
        auto rangeJson = layerConfig.opt("dungeonCountRange");
        if (!rangeJson)
            return std::unexpected(std::move(rangeJson.error()));
        if (*rangeJson) {
            auto decodedDungeonCountRange = json_to_vec2u(**rangeJson);
            if (!decodedDungeonCountRange)
                return std::unexpected(std::move(decodedDungeonCountRange.error()));
            dungeonCountRange = std::move((*decodedDungeonCountRange));
        }
        auto dungeonCount = static_random_u32_range(dungeonCountRange[0], dungeonCountRange[1],
                                                    seed, layerName, "DungeonCount");
        if (!dungeonCount)
            return std::unexpected(std::move(dungeonCount.error()));
        unsigned selectedDungeonCount = *dungeonCount;
        layer.dungeons.append_range(
            dungeonPool.select_unique(selectedDungeonCount,
                                      static_random_hash64(seed, layerName, "DungeonChoice")));
        auto dungeonXVarianceResult = layerConfig.get_int("dungeonXVariance", 0);
        if (!dungeonXVarianceResult)
            return std::unexpected(std::move(dungeonXVarianceResult.error()));
        layer.dungeonXVariance = std::move(static_cast<int>((*dungeonXVarianceResult)));
        return layer;
    };

    auto autosurfaceLayerOptionalResult1 = readLayer("surface");
    if (!autosurfaceLayerOptionalResult1)
        return std::unexpected(std::move(autosurfaceLayerOptionalResult1.error()));
    auto surfaceLayerOptional = std::move((*autosurfaceLayerOptionalResult1));
    if (!surfaceLayerOptional)
        return std::unexpected(
            StarException("Required terrestrial layer surface is missing or disabled"));
    auto surfaceLayer = std::move(*surfaceLayerOptional);
    String primaryBiome = surfaceLayer.primaryRegion.biome;
    auto parameters = std::make_shared<TerrestrialWorldParameters>();
    parameters->threatLevel = std::move(threatLevel);
    parameters->typeName = std::move(typeName);
    auto parametersworldSizeResult1 = config.get("size");
    if (!parametersworldSizeResult1)
        return std::unexpected(std::move(parametersworldSizeResult1.error()));
    auto parametersworldSizeResult2 = json_to_vec2u((*parametersworldSizeResult1));
    if (!parametersworldSizeResult2)
        return std::unexpected(std::move(parametersworldSizeResult2.error()));
    parameters->worldSize = std::move((*parametersworldSizeResult2));
    auto gravityValue =
        static_random_float_range(gravityRange[0], gravityRange[1], seed, "WorldGravity");
    if (!gravityValue)
        return std::unexpected(std::move(gravityValue.error()));
    parameters->gravity = *gravityValue;
    auto parametersairlessResult1 = biomeDatabase->biome_is_airless(primaryBiome);
    if (!parametersairlessResult1)
        return std::unexpected(std::move(parametersairlessResult1.error()));
    parameters->airless = std::move((*parametersairlessResult1));
    auto parametersenvironmentStatusEffectsResult1 =
        biomeDatabase->biome_status_effects(primaryBiome);
    if (!parametersenvironmentStatusEffectsResult1)
        return std::unexpected(std::move(parametersenvironmentStatusEffectsResult1.error()));
    parameters->environmentStatusEffects = std::move((*parametersenvironmentStatusEffectsResult1));
    auto parametersoverrideTechJson = config.opt("overrideTech");
    if (!parametersoverrideTechJson)
        return std::unexpected(std::move(parametersoverrideTechJson.error()));
    if (*parametersoverrideTechJson) {
        auto value = json_to_string_list(**parametersoverrideTechJson);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters->overrideTech = std::move(*value);
    }
    auto parametersglobalDirectivesJson = config.opt("globalDirectives");
    if (!parametersglobalDirectivesJson)
        return std::unexpected(std::move(parametersglobalDirectivesJson.error()));
    if (*parametersglobalDirectivesJson) {
        auto value = json_to_directives_list(**parametersglobalDirectivesJson);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters->globalDirectives = std::move(*value);
    }
    auto beamRuleName = config.get_string("beamUpRule", "Surface");
    if (!beamRuleName)
        return std::unexpected(std::move(beamRuleName.error()));
    if (!BEAM_UP_RULE_NAMES)
        return std::unexpected(BEAM_UP_RULE_NAMES.error());
    auto beamRule = BEAM_UP_RULE_NAMES->get_left((*beamRuleName));
    if (!beamRule)
        return std::unexpected(std::move(beamRule.error()));
    parameters->beamUpRule = beamRule->get();
    auto parametersdisableDeathDropsResult1 = config.get_bool("disableDeathDrops", false);
    if (!parametersdisableDeathDropsResult1)
        return std::unexpected(std::move(parametersdisableDeathDropsResult1.error()));
    parameters->disableDeathDrops = std::move((*parametersdisableDeathDropsResult1));
    auto edgeRegionName = config.get_string("worldEdgeForceRegions", "Top");
    if (!edgeRegionName)
        return std::unexpected(std::move(edgeRegionName.error()));
    if (!WORLD_EDGE_FORCE_REGION_TYPE_NAMES)
        return std::unexpected(WORLD_EDGE_FORCE_REGION_TYPE_NAMES.error());
    auto edgeRegion = WORLD_EDGE_FORCE_REGION_TYPE_NAMES->get_left(*edgeRegionName);
    if (!edgeRegion)
        return std::unexpected(std::move(edgeRegion.error()));
    parameters->worldEdgeForceRegions = edgeRegion->get();
    auto parametersweatherPoolResult1 =
        biomeDatabase->biome_weathers(primaryBiome, seed, threatLevel);
    if (!parametersweatherPoolResult1)
        return std::unexpected(std::move(parametersweatherPoolResult1.error()));
    parameters->weatherPool = std::move((*parametersweatherPoolResult1));
    parameters->primaryBiome = std::move(primaryBiome);
    parameters->sizeName = std::move(sizeName);
    auto parametershueShiftResult1 =
        biomeDatabase->biome_hue_shift(parameters->primaryBiome, surfaceBiomeSeed);
    if (!parametershueShiftResult1)
        return std::unexpected(std::move(parametershueShiftResult1.error()));
    parameters->hueShift = std::move((*parametershueShiftResult1));
    parameters->primarySurfaceLiquid =
        std::move(surfaceLayer.primaryRegion.oceanLiquid != EMPTY_LIQUID_ID
                      ? surfaceLayer.primaryRegion.oceanLiquid
                      : surfaceLayer.primaryRegion.caveLiquid);
    auto parametersskyColoringResult1 =
        biomeDatabase->biome_sky_coloring(parameters->primaryBiome, seed);
    if (!parametersskyColoringResult1)
        return std::unexpected(std::move(parametersskyColoringResult1.error()));
    parameters->skyColoring = std::move((*parametersskyColoringResult1));
    auto dayLengthValue =
        static_random_float_range(dayLengthRange[0], dayLengthRange[1], seed, "DayLength");
    if (!dayLengthValue)
        return std::unexpected(std::move(dayLengthValue.error()));
    parameters->dayLength = *dayLengthValue;
    auto parametersblockNoiseConfigResult1 = config.get("blockNoise");
    if (!parametersblockNoiseConfigResult1)
        return std::unexpected(std::move(parametersblockNoiseConfigResult1.error()));
    parameters->blockNoiseConfig = std::move((*parametersblockNoiseConfigResult1));
    auto parametersblendNoiseConfigResult1 = config.get("blendNoise");
    if (!parametersblendNoiseConfigResult1)
        return std::unexpected(std::move(parametersblendNoiseConfigResult1.error()));
    parameters->blendNoiseConfig = std::move((*parametersblendNoiseConfigResult1));
    auto parametersblendSizeResult1 = config.get_float("blendSize");
    if (!parametersblendSizeResult1)
        return std::unexpected(std::move(parametersblendSizeResult1.error()));
    parameters->blendSize = std::move((*parametersblendSizeResult1));
    auto autospaceLayerOptionalResult1 = readLayer("space");
    if (!autospaceLayerOptionalResult1)
        return std::unexpected(std::move(autospaceLayerOptionalResult1.error()));
    auto spaceLayerOptional = std::move((*autospaceLayerOptionalResult1));
    if (!spaceLayerOptional)
        return std::unexpected(
            StarException("Required terrestrial layer space is missing or disabled"));
    parameters->spaceLayer = std::move(*spaceLayerOptional);
    auto autoatmosphereLayerOptionalResult1 = readLayer("atmosphere");
    if (!autoatmosphereLayerOptionalResult1)
        return std::unexpected(std::move(autoatmosphereLayerOptionalResult1.error()));
    auto atmosphereLayerOptional = std::move((*autoatmosphereLayerOptionalResult1));
    if (!atmosphereLayerOptional)
        return std::unexpected(
            StarException("Required terrestrial layer atmosphere is missing or disabled"));
    parameters->atmosphereLayer = std::move(*atmosphereLayerOptional);
    parameters->surfaceLayer = std::move(surfaceLayer);
    auto autosubsurfaceLayerOptionalResult1 = readLayer("subsurface");
    if (!autosubsurfaceLayerOptionalResult1)
        return std::unexpected(std::move(autosubsurfaceLayerOptionalResult1.error()));
    auto subsurfaceLayerOptional = std::move((*autosubsurfaceLayerOptionalResult1));
    if (!subsurfaceLayerOptional)
        return std::unexpected(
            StarException("Required terrestrial layer subsurface is missing or disabled"));
    parameters->subsurfaceLayer = std::move(*subsurfaceLayerOptional);
    for (;;) {
        auto underground =
            readLayer(Star::format("underground{}", parameters->undergroundLayers.size() + 1));
        if (!underground)
            return std::unexpected(std::move(underground.error()));
        if (!*underground)
            break;
        parameters->undergroundLayers.push_back(std::move(**underground));
    }
    auto autocoreLayerOptionalResult1 = readLayer("core");
    if (!autocoreLayerOptionalResult1)
        return std::unexpected(std::move(autocoreLayerOptionalResult1.error()));
    auto coreLayerOptional = std::move((*autocoreLayerOptionalResult1));
    if (!coreLayerOptional)
        return std::unexpected(
            StarException("Required terrestrial layer core is missing or disabled"));
    parameters->coreLayer = std::move(*coreLayerOptional);
    return parameters;
}

std::expected<std::shared_ptr<AsteroidsWorldParameters>, StarException>
generate_asteroids_world_parameters(Root& root, std::uint64_t seed) {

    auto autoassetsResult1 = root.assets();
    if (!autoassetsResult1)
        return std::unexpected(std::move(autoassetsResult1.error()));
    auto assets = std::move((*autoassetsResult1));

    auto parameters = std::make_shared<AsteroidsWorldParameters>();

    auto autoasteroidsConfigResult1 = assets->json("/asteroids_worlds.config");
    if (!autoasteroidsConfigResult1)
        return std::unexpected(std::move(autoasteroidsConfigResult1.error()));
    auto asteroidsConfig = std::move((*autoasteroidsConfigResult1));
    auto configuredBiome = asteroidsConfig.get_string("biome");
    if (!configuredBiome)
        return std::unexpected(std::move(configuredBiome.error()));
    String biome = std::move((*configuredBiome));
    auto autogravityRangeResult1 = asteroidsConfig.get("gravityRange");
    if (!autogravityRangeResult1)
        return std::unexpected(std::move(autogravityRangeResult1.error()));
    auto autogravityRangeResult2 = json_to_vec2f((*autogravityRangeResult1));
    if (!autogravityRangeResult2)
        return std::unexpected(std::move(autogravityRangeResult2.error()));
    auto gravityRange = std::move((*autogravityRangeResult2));

    auto autothreatLevelRangeResult1 = asteroidsConfig.get("threatRange");
    if (!autothreatLevelRangeResult1)
        return std::unexpected(std::move(autothreatLevelRangeResult1.error()));
    auto autothreatLevelRangeResult2 = json_to_vec2f((*autothreatLevelRangeResult1));
    if (!autothreatLevelRangeResult2)
        return std::unexpected(std::move(autothreatLevelRangeResult2.error()));
    auto threatLevelRange = std::move((*autothreatLevelRangeResult2));
    parameters->threatLevel = std::move(static_cast<float>(
        static_random_double(seed, "ThreatLevel") * (threatLevelRange[1] - threatLevelRange[0]) +
        threatLevelRange[0]));
    parameters->typeName = std::move("asteroids");
    auto parametersworldSizeResult1 = asteroidsConfig.get("worldSize");
    if (!parametersworldSizeResult1)
        return std::unexpected(std::move(parametersworldSizeResult1.error()));
    auto parametersworldSizeResult2 = json_to_vec2u((*parametersworldSizeResult1));
    if (!parametersworldSizeResult2)
        return std::unexpected(std::move(parametersworldSizeResult2.error()));
    parameters->worldSize = std::move((*parametersworldSizeResult2));
    auto gravityValue =
        static_random_float_range(gravityRange[0], gravityRange[1], seed, "WorldGravity");
    if (!gravityValue)
        return std::unexpected(std::move(gravityValue.error()));
    parameters->gravity = *gravityValue;
    auto parametersenvironmentStatusEffectsResult1 =
        asteroidsConfig.get_array("environmentStatusEffects", JsonArray());
    if (!parametersenvironmentStatusEffectsResult1)
        return std::unexpected(std::move(parametersenvironmentStatusEffectsResult1.error()));
    auto parametersenvironmentStatusEffectsResult2 =
        json_to_string_list((*parametersenvironmentStatusEffectsResult1));
    if (!parametersenvironmentStatusEffectsResult2)
        return std::unexpected(std::move(parametersenvironmentStatusEffectsResult2.error()));
    parameters->environmentStatusEffects = std::move((*parametersenvironmentStatusEffectsResult2));
    auto parametersoverrideTechJson = asteroidsConfig.opt("overrideTech");
    if (!parametersoverrideTechJson)
        return std::unexpected(std::move(parametersoverrideTechJson.error()));
    if (*parametersoverrideTechJson) {
        auto value = json_to_string_list(**parametersoverrideTechJson);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters->overrideTech = std::move(*value);
    }
    auto parametersglobalDirectivesJson = asteroidsConfig.opt("globalDirectives");
    if (!parametersglobalDirectivesJson)
        return std::unexpected(std::move(parametersglobalDirectivesJson.error()));
    if (*parametersglobalDirectivesJson) {
        auto value = json_to_directives_list(**parametersglobalDirectivesJson);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters->globalDirectives = std::move(*value);
    }
    auto beamRuleName = asteroidsConfig.get_string("beamUpRule", "Surface");
    if (!beamRuleName)
        return std::unexpected(std::move(beamRuleName.error()));
    if (!BEAM_UP_RULE_NAMES)
        return std::unexpected(BEAM_UP_RULE_NAMES.error());
    auto beamRule = BEAM_UP_RULE_NAMES->get_left((*beamRuleName));
    if (!beamRule)
        return std::unexpected(std::move(beamRule.error()));
    parameters->beamUpRule = beamRule->get();
    auto parametersdisableDeathDropsResult1 = asteroidsConfig.get_bool("disableDeathDrops", false);
    if (!parametersdisableDeathDropsResult1)
        return std::unexpected(std::move(parametersdisableDeathDropsResult1.error()));
    parameters->disableDeathDrops = std::move((*parametersdisableDeathDropsResult1));
    auto edgeRegionName = asteroidsConfig.get_string("worldEdgeForceRegions", "TopAndBottom");
    if (!edgeRegionName)
        return std::unexpected(std::move(edgeRegionName.error()));
    if (!WORLD_EDGE_FORCE_REGION_TYPE_NAMES)
        return std::unexpected(WORLD_EDGE_FORCE_REGION_TYPE_NAMES.error());
    auto edgeRegion = WORLD_EDGE_FORCE_REGION_TYPE_NAMES->get_left(*edgeRegionName);
    if (!edgeRegion)
        return std::unexpected(std::move(edgeRegion.error()));
    parameters->worldEdgeForceRegions = edgeRegion->get();

    auto parametersasteroidTopLevelResult1 = asteroidsConfig.get_int("asteroidsTop");
    if (!parametersasteroidTopLevelResult1)
        return std::unexpected(std::move(parametersasteroidTopLevelResult1.error()));
    parameters->asteroidTopLevel =
        std::move(static_cast<int>((*parametersasteroidTopLevelResult1)));
    auto parametersasteroidBottomLevelResult1 = asteroidsConfig.get_int("asteroidsBottom");
    if (!parametersasteroidBottomLevelResult1)
        return std::unexpected(std::move(parametersasteroidBottomLevelResult1.error()));
    parameters->asteroidBottomLevel =
        std::move(static_cast<int>((*parametersasteroidBottomLevelResult1)));
    auto parametersblendSizeResult1 = asteroidsConfig.get_float("blendSize");
    if (!parametersblendSizeResult1)
        return std::unexpected(std::move(parametersblendSizeResult1.error()));
    parameters->blendSize = std::move((*parametersblendSizeResult1));
    parameters->asteroidBiome = std::move(biome);
    auto parametersambientLightLevelResult1 = asteroidsConfig.get("ambientLightLevel");
    if (!parametersambientLightLevelResult1)
        return std::unexpected(std::move(parametersambientLightLevelResult1.error()));
    auto parametersambientLightLevelResult2 = json_to_color((*parametersambientLightLevelResult1));
    if (!parametersambientLightLevelResult2)
        return std::unexpected(std::move(parametersambientLightLevelResult2.error()));
    parameters->ambientLightLevel = std::move((*parametersambientLightLevelResult2));

    return parameters;
}

std::expected<std::shared_ptr<FloatingDungeonWorldParameters>, StarException>
generate_floating_dungeon_world_parameters(Root& root, String const& dungeonWorldName) {

    auto assetsResult = root.assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move((*assetsResult));

    auto worldConfigResult = assets->json("/dungeon_worlds.config:" + dungeonWorldName);
    if (!worldConfigResult)
        return std::unexpected(std::move(worldConfigResult.error()));
    auto worldConfig = std::move((*worldConfigResult));

    auto parameters = std::make_shared<FloatingDungeonWorldParameters>();

    auto threatLevelResult = worldConfig.get_float("threatLevel", 0);
    if (!threatLevelResult)
        return std::unexpected(std::move(threatLevelResult.error()));
    parameters->threatLevel = std::move((*threatLevelResult));
    parameters->typeName = std::move(dungeonWorldName);
    auto worldSizeJson = worldConfig.get("worldSize");
    if (!worldSizeJson)
        return std::unexpected(std::move(worldSizeJson.error()));
    auto worldSizeResult = json_to_vec2u((*worldSizeJson));
    if (!worldSizeResult)
        return std::unexpected(std::move(worldSizeResult.error()));
    parameters->worldSize = std::move((*worldSizeResult));
    auto gravityResult = worldConfig.get_float("gravity");
    if (!gravityResult)
        return std::unexpected(std::move(gravityResult.error()));
    parameters->gravity = std::move(*gravityResult);
    auto airlessResult = worldConfig.get_bool("airless", false);
    if (!airlessResult)
        return std::unexpected(std::move(airlessResult.error()));
    parameters->airless = std::move((*airlessResult));
    auto environmentStatusEffectsJson =
        worldConfig.get_array("environmentStatusEffects", JsonArray());
    if (!environmentStatusEffectsJson)
        return std::unexpected(std::move(environmentStatusEffectsJson.error()));
    auto environmentStatusEffectsResult = json_to_string_list((*environmentStatusEffectsJson));
    if (!environmentStatusEffectsResult)
        return std::unexpected(std::move(environmentStatusEffectsResult.error()));
    parameters->environmentStatusEffects = std::move((*environmentStatusEffectsResult));
    auto overrideTechJson = worldConfig.opt("overrideTech");
    if (!overrideTechJson)
        return std::unexpected(std::move(overrideTechJson.error()));
    if (*overrideTechJson) {
        auto value = json_to_string_list(**overrideTechJson);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters->overrideTech = std::move(*value);
    }
    auto globalDirectivesJson = worldConfig.opt("globalDirectives");
    if (!globalDirectivesJson)
        return std::unexpected(std::move(globalDirectivesJson.error()));
    if (*globalDirectivesJson) {
        auto value = json_to_directives_list(**globalDirectivesJson);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters->globalDirectives = std::move(*value);
    }
    auto weatherPoolConfig = worldConfig.opt_array("weatherPool");
    if (!weatherPoolConfig)
        return std::unexpected(std::move(weatherPoolConfig.error()));
    if (*weatherPoolConfig) {
        auto weatherPoolResult = json_to_weighted_pool<String>(**weatherPoolConfig);
        if (!weatherPoolResult)
            return std::unexpected(std::move(weatherPoolResult.error()));
        parameters->weatherPool = std::move((*weatherPoolResult));
    }
    auto beamRuleName = worldConfig.get_string("beamUpRule", "Surface");
    if (!beamRuleName)
        return std::unexpected(std::move(beamRuleName.error()));
    if (!BEAM_UP_RULE_NAMES)
        return std::unexpected(BEAM_UP_RULE_NAMES.error());
    auto beamRule = BEAM_UP_RULE_NAMES->get_left((*beamRuleName));
    if (!beamRule)
        return std::unexpected(std::move(beamRule.error()));
    parameters->beamUpRule = beamRule->get();
    auto disableDeathDropsResult = worldConfig.get_bool("disableDeathDrops", false);
    if (!disableDeathDropsResult)
        return std::unexpected(std::move(disableDeathDropsResult.error()));
    parameters->disableDeathDrops = std::move((*disableDeathDropsResult));
    auto edgeRegionName = worldConfig.get_string("worldEdgeForceRegions", "Top");
    if (!edgeRegionName)
        return std::unexpected(std::move(edgeRegionName.error()));
    if (!WORLD_EDGE_FORCE_REGION_TYPE_NAMES)
        return std::unexpected(WORLD_EDGE_FORCE_REGION_TYPE_NAMES.error());
    auto edgeRegion = WORLD_EDGE_FORCE_REGION_TYPE_NAMES->get_left(*edgeRegionName);
    if (!edgeRegion)
        return std::unexpected(std::move(edgeRegion.error()));
    parameters->worldEdgeForceRegions = edgeRegion->get();

    auto dungeonBaseHeightResult = worldConfig.get_int("dungeonBaseHeight");
    if (!dungeonBaseHeightResult)
        return std::unexpected(std::move(dungeonBaseHeightResult.error()));
    parameters->dungeonBaseHeight = std::move(static_cast<int>((*dungeonBaseHeightResult)));
    auto dungeonSurfaceHeightResult =
        worldConfig.get_int("dungeonSurfaceHeight", parameters->dungeonBaseHeight);
    if (!dungeonSurfaceHeightResult)
        return std::unexpected(std::move(dungeonSurfaceHeightResult.error()));
    parameters->dungeonSurfaceHeight = std::move(static_cast<int>((*dungeonSurfaceHeightResult)));
    auto dungeonUndergroundLevelResult = worldConfig.get_int("dungeonUndergroundLevel", 0);
    if (!dungeonUndergroundLevelResult)
        return std::unexpected(std::move(dungeonUndergroundLevelResult.error()));
    parameters->dungeonUndergroundLevel =
        std::move(static_cast<int>((*dungeonUndergroundLevelResult)));
    auto primaryDungeonResult = worldConfig.get_string("primaryDungeon");
    if (!primaryDungeonResult)
        return std::unexpected(std::move(primaryDungeonResult.error()));
    parameters->primaryDungeon = std::move((*primaryDungeonResult));
    auto biomeResult = worldConfig.opt_string("biome");
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    parameters->biome = std::move((*biomeResult));
    auto ambientLightLevelJson = worldConfig.get("ambientLightLevel");
    if (!ambientLightLevelJson)
        return std::unexpected(std::move(ambientLightLevelJson.error()));
    auto ambientLightLevelResult = json_to_color((*ambientLightLevelJson));
    if (!ambientLightLevelResult)
        return std::unexpected(std::move(ambientLightLevelResult.error()));
    parameters->ambientLightLevel = std::move((*ambientLightLevelResult));
    auto readTracks =
        [&config =
             worldConfig](String const& allKey, String const& dayKey, String const& nightKey,
                          std::optional<String>& day,
                          std::optional<String>& night) -> std::expected<void, StarException> {
        auto hasShared = config.contains(allKey);
        if (!hasShared)
            return std::unexpected(std::move(hasShared.error()));
        if (*hasShared) {
            auto shared = config.opt_string(allKey);
            if (!shared)
                return std::unexpected(std::move(shared.error()));
            day = *shared;
            night = std::move(*shared);
        } else {
            auto dayTrack = config.opt_string(dayKey);
            if (!dayTrack)
                return std::unexpected(std::move(dayTrack.error()));
            day = std::move(*dayTrack);
            auto nightTrack = config.opt_string(nightKey);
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
    auto ambient = readTracks("ambientNoises", "dayAmbientNoises", "nightAmbientNoises",
                              parameters->dayAmbientNoises, parameters->nightAmbientNoises);
    if (!ambient)
        return std::unexpected(std::move(ambient.error()));

    return parameters;
}

}  // namespace Star
