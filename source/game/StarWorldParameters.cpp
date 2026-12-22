import star.json;
import star.json_extra;
import star.json_fields;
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

inline constexpr auto WORLD_EDGE_FORCE_REGION_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<WorldEdgeForceRegionType, std::string_view>>({
        {WorldEdgeForceRegionType::None, "None"},
        {WorldEdgeForceRegionType::Top, "Top"},
        {WorldEdgeForceRegionType::Bottom, "Bottom"},
        {WorldEdgeForceRegionType::TopAndBottom, "TopAndBottom"},
    }));

namespace {

template <auto const& names>
auto read_world_enum(Json const& value) {
    return value.string_ref().and_then([](auto text) { return enum_value<names>(text.get()); });
}

auto required_liquid_id(std::string_view key, LiquidId& target) {
    return json_fields::
        required(String(key), target,
                 [key](Json const& encoded) -> std::expected<LiquidId, StarException> {
                     auto value = encoded.as<std::uint64_t>();
                     if (!value)
                         return std::unexpected(std::move(value.error()));
                     if (!std::in_range<LiquidId>(*value))
                         return std::unexpected(
                             JsonException::format("{} is out of range for a liquid ID", key));
                     return static_cast<LiquidId>(*value);
                 });
}

}  // namespace

std::expected<void, StarException>
VisitableWorldParameters::append_edge_force_regions(List<PhysicsForceRegion>& regions,
                                                    Json const& config, Vec2F const& size,
                                                    PhysicsCategoryFilter filter) const {
    if (worldEdgeForceRegions == WorldEdgeForceRegionType::None)
        return {};
    using namespace json_fields;
    float height, force, velocity;
    auto fields = read_fields(config, required("worldEdgeForceRegionHeight", height),
                              required("worldEdgeForceRegionForce", force),
                              required("worldEdgeForceRegionVelocity", velocity));
    if (!fields)
        return fields;

    auto append = [&](float low, float high, float start, float end,
                      PhysicsCategoryFilter categories) {
        regions.emplace_back(GradientForceRegion{PolyF(RectF(0, low, size[0], high)),
                                                 Line2F({0, start}, {0, end}), velocity, force,
                                                 std::move(categories)});
    };
    bool const top = worldEdgeForceRegions == WorldEdgeForceRegionType::Top;
    bool const bottom = worldEdgeForceRegions == WorldEdgeForceRegionType::Bottom;
    bool const both = worldEdgeForceRegions == WorldEdgeForceRegionType::TopAndBottom;
    if (top || both)
        append(size[1] - height, size[1], size[1], size[1] - height,
               both ? filter : std::move(filter));
    if (bottom || both)
        append(0, height, 0, height, std::move(filter));
    return {};
}

std::expected<void, StarException> VisitableWorldParameters::load(Json const& store) {
    using namespace json_fields;
    return read_fields(store, defaulted("typeName", typeName, ""),
                       required("threatLevel", threatLevel), required("worldSize", worldSize),
                       defaulted("gravity", gravity, 1.0f), defaulted("airless", airless, false),
                       defaulted("weatherPool", weatherPool, {}),
                       defaulted("environmentStatusEffects", environmentStatusEffects, {}),
                       optional("overrideTech", overrideTech),
                       optional("globalDirectives", globalDirectives),
                       defaulted("beamUpRule", beamUpRule, BeamUpRule::Surface,
                                 read_world_enum<BEAM_UP_RULE_NAMES>),
                       defaulted("disableDeathDrops", disableDeathDrops, false),
                       defaulted("terraformed", terraformed, false),
                       defaulted("worldEdgeForceRegions", worldEdgeForceRegions,
                                 WorldEdgeForceRegionType::None,
                                 read_world_enum<WORLD_EDGE_FORCE_REGION_TYPE_NAMES>));
}

std::expected<Json, StarException> VisitableWorldParameters::store() const {
    auto weather = json_from_weighted_pool<String>(weatherPool);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    auto beam = enum_name<BEAM_UP_RULE_NAMES>(beamUpRule);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    auto edge = enum_name<WORLD_EDGE_FORCE_REGION_TYPE_NAMES>(worldEdgeForceRegions);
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
                      {"beamUpRule", *beam},
                      {"disableDeathDrops", disableDeathDrops},
                      {"terraformed", terraformed},
                      {"worldEdgeForceRegions", *edge}};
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
    using namespace json_fields;
    auto loadRegion = [](Json const& config) -> std::expected<TerrestrialRegion, StarException> {
        TerrestrialRegion region;
        auto fields = read_fields(config, required("biome", region.biome),
                                  required("blockSelector", region.blockSelector),
                                  required("fgCaveSelector", region.fgCaveSelector),
                                  required("bgCaveSelector", region.bgCaveSelector),
                                  required("fgOreSelector", region.fgOreSelector),
                                  required("bgOreSelector", region.bgOreSelector),
                                  required("subBlockSelector", region.subBlockSelector),
                                  required_liquid_id("caveLiquid", region.caveLiquid),
                                  required("caveLiquidSeedDensity", region.caveLiquidSeedDensity),
                                  required_liquid_id("oceanLiquid", region.oceanLiquid),
                                  required("oceanLiquidLevel", region.oceanLiquidLevel),
                                  required("encloseLiquids", region.encloseLiquids),
                                  required("fillMicrodungeons", region.fillMicrodungeons));
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        return region;
    };
    auto loadRegions = [&](Json const& entries) {
        return json_to_list<TerrestrialRegion>(entries, loadRegion);
    };
    auto loadLayer = [&](Json const& config) -> std::expected<TerrestrialLayer, StarException> {
        TerrestrialLayer layer;
        auto fields =
            read_fields(config, required("layerMinHeight", layer.layerMinHeight),
                        required("layerBaseHeight", layer.layerBaseHeight),
                        required("dungeons", layer.dungeons),
                        required("dungeonXVariance", layer.dungeonXVariance),
                        required("primaryRegion", layer.primaryRegion, loadRegion),
                        required("primarySubRegion", layer.primarySubRegion, loadRegion),
                        required("secondaryRegions", layer.secondaryRegions, loadRegions),
                        required("secondarySubRegions", layer.secondarySubRegions, loadRegions),
                        required("secondaryRegionSizeRange", layer.secondaryRegionSizeRange),
                        required("subRegionSizeRange", layer.subRegionSizeRange));
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        auto paired = layer.validate_secondary_regions();
        if (!paired)
            return std::unexpected(std::move(paired.error()));
        return layer;
    };

    auto fields =
        read_fields(store, required("primaryBiome", result->primaryBiome),
                    required_liquid_id("surfaceLiquid", result->primarySurfaceLiquid),
                    required("sizeName", result->sizeName), required("hueShift", result->hueShift),
                    required("skyColoring", result->skyColoring, SkyColoring::create),
                    required("dayLength", result->dayLength),
                    required("blockNoise", result->blockNoiseConfig),
                    required("blendNoise", result->blendNoiseConfig),
                    required("blendSize", result->blendSize),
                    required("spaceLayer", result->spaceLayer, loadLayer),
                    required("atmosphereLayer", result->atmosphereLayer, loadLayer),
                    required("surfaceLayer", result->surfaceLayer, loadLayer),
                    required("subsurfaceLayer", result->subsurfaceLayer, loadLayer),
                    required("undergroundLayers", result->undergroundLayers,
                             [&](Json const& entries) {
                                 return json_to_list<TerrestrialLayer>(entries, loadLayer);
                             }),
                    required("coreLayer", result->coreLayer, loadLayer));
    if (!fields)
        return std::unexpected(std::move(fields.error()));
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
    using namespace json_fields;
    auto fields = read_fields(store, required("asteroidTopLevel", result->asteroidTopLevel),
                              required("asteroidBottomLevel", result->asteroidBottomLevel),
                              required("blendSize", result->blendSize),
                              required("asteroidBiome", result->asteroidBiome),
                              required("ambientLightLevel", result->ambientLightLevel));
    if (!fields)
        return std::unexpected(std::move(fields.error()));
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
    using namespace json_fields;
    auto fields = read_fields(store, required("dungeonBaseHeight", result->dungeonBaseHeight),
                              required("dungeonSurfaceHeight", result->dungeonSurfaceHeight),
                              required("dungeonUndergroundLevel", result->dungeonUndergroundLevel),
                              required("primaryDungeon", result->primaryDungeon),
                              optional("biome", result->biome),
                              required("ambientLightLevel", result->ambientLightLevel),
                              optional("dayMusicTrack", result->dayMusicTrack),
                              optional("nightMusicTrack", result->nightMusicTrack),
                              optional("dayAmbientNoises", result->dayAmbientNoises),
                              optional("nightAmbientNoises", result->nightAmbientNoises));
    if (!fields)
        return std::unexpected(std::move(fields.error()));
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
    auto type = enum_name<WORLD_PARAMETERS_TYPE_NAMES>(parameters->type());
    if (!type)
        return std::unexpected(std::move(type.error()));
    return stored->set_all({{"type", *type}});
}

std::expected<std::shared_ptr<VisitableWorldParameters>, StarException>
disk_load_visitable_world_parameters(Json const& store) {
    if (store.is_null())
        return {};

    auto typeName = store.get<String>("type");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto parsedType = enum_value<WORLD_PARAMETERS_TYPE_NAMES>(*typeName);
    if (!parsedType)
        return std::unexpected(std::move(parsedType.error()));
    auto type = *parsedType;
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
        return json_decode<Vec2F>(value.get());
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
    return json_decode<StringList>((*effects)->get());
}

std::expected<void, StarException> read_generation_overrides(Json const& config,
                                                             VisitableWorldParameters& parameters) {
    auto tech = config.opt("overrideTech");
    if (!tech)
        return std::unexpected(std::move(tech.error()));
    if (*tech) {
        auto value = json_decode<StringList>(**tech);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters.overrideTech = std::move(*value);
    }
    auto directives = config.opt("globalDirectives");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    if (*directives) {
        auto value = json_decode<List<Directives>>(**directives);
        if (!value)
            return std::unexpected(std::move(value.error()));
        parameters.globalDirectives = std::move(*value);
    }
    return {};
}

std::expected<void, StarException> read_generation_rules(Json const& config,
                                                         VisitableWorldParameters& parameters,
                                                         String const& defaultEdgeRegion) {
    auto beamName = config.get<String>("beamUpRule", "Surface");
    if (!beamName)
        return std::unexpected(std::move(beamName.error()));
    auto beam = enum_value<BEAM_UP_RULE_NAMES>(*beamName);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    parameters.beamUpRule = *beam;
    auto deathDrops = config.get<bool>("disableDeathDrops", false);
    if (!deathDrops)
        return std::unexpected(std::move(deathDrops.error()));
    parameters.disableDeathDrops = *deathDrops;
    auto edgeName = config.get<String>("worldEdgeForceRegions", defaultEdgeRegion);
    if (!edgeName)
        return std::unexpected(std::move(edgeName.error()));
    auto edge = enum_value<WORLD_EDGE_FORCE_REGION_TYPE_NAMES>(*edgeName);
    if (!edge)
        return std::unexpected(std::move(edge.error()));
    parameters.worldEdgeForceRegions = *edge;
    return {};
}

std::expected<int, StarException> generation_height(Json const& config, String const& key) {
    auto value = config.get<float>(key);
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
        auto endpoint = array->get()[i].as<double>();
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
        return candidate.get().template as<String>();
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
            auto offset = config.get<std::int64_t>("oceanLevelOffset", 0);
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            if (*offset < std::int64_t(std::numeric_limits<int>::min()) - baseHeight ||
                *offset > std::int64_t(std::numeric_limits<int>::max()) - baseHeight)
                return std::unexpected(
                    JsonException("oceanLevelOffset is outside the ocean height range"));
            region.oceanLiquidLevel = static_cast<int>(*offset + baseHeight);
        }
        auto enclose = config.get<bool>("encloseLiquids", false);
        if (!enclose)
            return std::unexpected(std::move(enclose.error()));
        region.encloseLiquids = *enclose;
        auto fill = config.get<bool>("fillMicrodungeons", false);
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
        return json_decode<WeightedPool<String>>(value.get());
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
    auto variance =
        generation_int(config.get<std::int64_t>("dungeonXVariance", 0), "dungeonXVariance");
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
    auto threat = config.query<Vec2F>("threatRange").and_then([&](Vec2F range) {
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
        auto enabled = layerConfig.get<bool>("enabled");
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
        return json_decode<Vec2U>(value.get());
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
    auto blendSize = config.get<float>("blendSize");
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
    auto biome = config->get<String>("biome");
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
        return json_decode<Vec2U>(value.get());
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
    auto top = generation_int(config->get<std::int64_t>("asteroidsTop"), "asteroidsTop");
    if (!top)
        return std::unexpected(std::move(top.error()));
    parameters->asteroidTopLevel = *top;
    auto bottom = generation_int(config->get<std::int64_t>("asteroidsBottom"), "asteroidsBottom");
    if (!bottom)
        return std::unexpected(std::move(bottom.error()));
    parameters->asteroidBottomLevel = *bottom;
    auto blendSize = config->get<float>("blendSize");
    if (!blendSize)
        return std::unexpected(std::move(blendSize.error()));
    parameters->blendSize = *blendSize;
    parameters->asteroidBiome = std::move(*biome);
    auto ambient =
        json_detail::require_field(*config, "ambientLightLevel").and_then([](auto value) {
            return json_decode<Color>(value.get());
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
    auto threat = config->get<float>("threatLevel", 0);
    if (!threat)
        return std::unexpected(std::move(threat.error()));
    parameters->threatLevel = *threat;
    parameters->typeName = dungeonWorldName;
    auto size = json_detail::require_field(*config, "worldSize").and_then([](auto value) {
        return json_decode<Vec2U>(value.get());
    });
    if (!size)
        return std::unexpected(std::move(size.error()));
    parameters->worldSize = *size;
    auto gravity = config->get<float>("gravity");
    if (!gravity)
        return std::unexpected(std::move(gravity.error()));
    parameters->gravity = *gravity;
    auto airless = config->get<bool>("airless", false);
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
        auto pool = json_decode<WeightedPool<String>>((*weather)->get());
        if (!pool)
            return std::unexpected(std::move(pool.error()));
        parameters->weatherPool = std::move(*pool);
    }
    if (auto rules = read_generation_rules(*config, *parameters, "Top"); !rules)
        return std::unexpected(std::move(rules.error()));

    auto height =
        generation_int(config->get<std::int64_t>("dungeonBaseHeight"), "dungeonBaseHeight");
    if (!height)
        return std::unexpected(std::move(height.error()));
    parameters->dungeonBaseHeight = *height;
    auto surface = generation_int(config->get<std::int64_t>("dungeonSurfaceHeight", *height),
                                  "dungeonSurfaceHeight");
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    parameters->dungeonSurfaceHeight = *surface;
    auto underground = generation_int(config->get<std::int64_t>("dungeonUndergroundLevel", 0),
                                      "dungeonUndergroundLevel");
    if (!underground)
        return std::unexpected(std::move(underground.error()));
    parameters->dungeonUndergroundLevel = *underground;
    auto dungeon = config->get<String>("primaryDungeon");
    if (!dungeon)
        return std::unexpected(std::move(dungeon.error()));
    parameters->primaryDungeon = std::move(*dungeon);
    auto biome = config->opt<String>("biome");
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    parameters->biome = std::move(*biome);
    auto ambient =
        json_detail::require_field(*config, "ambientLightLevel").and_then([](auto value) {
            return json_decode<Color>(value.get());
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
            auto track = (*shared)->get().opt<String>();
            if (!track)
                return std::unexpected(std::move(track.error()));
            day = *track;
            night = std::move(*track);
        } else {
            auto dayTrack = config->opt<String>(dayKey);
            if (!dayTrack)
                return std::unexpected(std::move(dayTrack.error()));
            day = std::move(*dayTrack);
            auto nightTrack = config->opt<String>(nightKey);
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
