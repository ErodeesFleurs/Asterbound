import star.json;
import star.json_extra;
import star.game_types;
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
import star.static_random;
import star.data_stream_devices;
import star.data_stream_extra;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.string;
import star.format;

import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.animation;
import star.particle;
import star.weather_types;

import star.byte_array;
namespace Star {

CelestialParameters::CelestialParameters() : seed_(0) {}

std::expected<CelestialParameters, StarException>
CelestialParameters::create(Root& root, CelestialCoordinate coordinate, std::uint64_t seed,
                            String name, Json parameters) {
    CelestialParameters result;
    result.coordinate_ = std::move(coordinate);
    result.seed_ = seed;
    result.name_ = std::move(name);
    result.parameters_ = std::move(parameters);
    auto typeJson = result.get_parameter("worldType");
    if (!typeJson)
        return std::unexpected(std::move(typeJson.error()));
    auto worldType = typeJson->opt<String>();
    if (!worldType)
        return std::unexpected(std::move(worldType.error()));
    if (*worldType) {
        auto terrestrial = (**worldType).equals_ignore_case("Terrestrial");
        if (!terrestrial)
            return std::unexpected(std::move(terrestrial.error()));
        auto asteroids = *terrestrial ? std::expected<bool, StarException>(false)
                                      : (**worldType).equals_ignore_case("Asteroids");
        if (!asteroids)
            return std::unexpected(std::move(asteroids.error()));
        auto dungeon = (*terrestrial || *asteroids)
                           ? std::expected<bool, StarException>(false)
                           : (**worldType).equals_ignore_case("FloatingDungeon");
        if (!dungeon)
            return std::unexpected(std::move(dungeon.error()));
        if (*terrestrial) {
            auto sizeJson = result.get_parameter("worldSize");
            if (!sizeJson)
                return std::unexpected(std::move(sizeJson.error()));
            auto worldSize = sizeJson->as<String>();
            if (!worldSize)
                return std::unexpected(std::move(worldSize.error()));
            auto selected = result.randomize_parameter_list("terrestrialType");
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            auto type = selected->as<String>();
            if (!type)
                return std::unexpected(std::move(type.error()));
            auto visitable = generate_terrestrial_world_parameters(root, *type, *worldSize, seed);
            if (!visitable)
                return std::unexpected(std::move(visitable.error()));
            result.visitableParameters_ = std::move(*visitable);
        } else if (*asteroids) {
            auto visitable = generate_asteroids_world_parameters(root, seed);
            if (!visitable)
                return std::unexpected(std::move(visitable.error()));
            result.visitableParameters_ = std::move(*visitable);
        } else if (*dungeon) {
            auto dungeonJson = result.get_parameter("dungeonWorld");
            if (!dungeonJson)
                return std::unexpected(std::move(dungeonJson.error()));
            auto dungeonName = dungeonJson->as<String>();
            if (!dungeonName)
                return std::unexpected(std::move(dungeonName.error()));
            auto visitable = generate_floating_dungeon_world_parameters(root, *dungeonName);
            if (!visitable)
                return std::unexpected(std::move(visitable.error()));
            result.visitableParameters_ = std::move(*visitable);
        }
    }
    return result;
}

std::expected<CelestialParameters, StarException> CelestialParameters::create(ByteArray netStore) {
    CelestialParameters result;
    DataStreamBuffer ds(std::move(netStore));
    auto fields = ds >> result.coordinate_ >> result.seed_ >> result.name_ >> result.parameters_;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    auto bytes = ds.read<ByteArray>();
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    auto visitable = net_load_visitable_world_parameters(bytes->span());
    if (!visitable)
        return std::unexpected(std::move(visitable.error()));
    result.visitableParameters_ = std::move(*visitable);
    return result;
}

std::expected<CelestialParameters, StarException> CelestialParameters::create(Json const& variant) {
    CelestialParameters result;
    auto coordinateJson = variant.get("coordinate");
    if (!coordinateJson)
        return std::unexpected(std::move(coordinateJson.error()));
    auto coordinate = CelestialCoordinate::create(*coordinateJson);
    if (!coordinate)
        return std::unexpected(std::move(coordinate.error()));
    auto seed = variant.get<std::uint64_t>("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    auto name = variant.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto parameters = variant.get("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto visitableJson = variant.get("visitableParameters");
    if (!visitableJson)
        return std::unexpected(std::move(visitableJson.error()));
    auto visitable = disk_load_visitable_world_parameters(*visitableJson);
    if (!visitable)
        return std::unexpected(std::move(visitable.error()));
    result.coordinate_ = std::move(*coordinate);
    result.seed_ = *seed;
    result.name_ = std::move(*name);
    result.parameters_ = std::move(*parameters);
    result.visitableParameters_ = std::move(*visitable);
    return result;
}

std::expected<Json, StarException> CelestialParameters::disk_store() const {
    auto visitable = disk_store_visitable_world_parameters(visitableParameters_);
    if (!visitable)
        return std::unexpected(std::move(visitable.error()));
    return JsonObject{{"coordinate", coordinate_.to_json()},
                      {"seed", seed_},
                      {"name", name_},
                      {"parameters", parameters_},
                      {"visitableParameters", std::move(*visitable)}};
}

std::expected<ByteArray, StarException> CelestialParameters::net_store() const {
    DataStreamBuffer ds;
    auto fields = ds << coordinate_ << seed_ << name_ << parameters_;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    auto visitable = net_store_visitable_world_parameters(visitableParameters_);
    if (!visitable)
        return std::unexpected(std::move(visitable.error()));
    auto written = ds.write(*visitable);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return ds.take_data();
}

CelestialCoordinate CelestialParameters::coordinate() const {
    return coordinate_;
}

String CelestialParameters::name() const {
    return name_;
}

std::uint64_t CelestialParameters::seed() const {
    return seed_;
}

Json CelestialParameters::parameters() const {
    return parameters_;
}

std::expected<Json, StarException> CelestialParameters::get_parameter(String const& name,
                                                                      Json def) const {
    return parameters_.get(name, std::move(def));
}

std::expected<Json, StarException>
CelestialParameters::randomize_parameter_list(String const& name, std::int32_t mix) const {
    auto parameter = parameters_.find(name);
    if (!parameter)
        return std::unexpected(std::move(parameter.error()));
    if (!*parameter || (*parameter)->get().is_null())
        return Json();
    auto array = (*parameter)->get().array_ptr();
    if (!array)
        return std::unexpected(std::move(array.error()));
    auto selected = static_random_from(**array, mix, seed_, name);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    return selected->get();
}

std::expected<Json, StarException>
CelestialParameters::randomize_parameter_range(String const& name, std::int32_t mix) const {
    auto parameter = parameters_.find(name);
    if (!parameter)
        return std::unexpected(std::move(parameter.error()));
    if (!*parameter || (*parameter)->get().is_null())
        return Json();
    auto list = (*parameter)->get().array_ptr();
    if (!list)
        return std::unexpected(std::move(list.error()));
    return randomize_parameter_range(**list, mix, name.utf8());
}

std::expected<Json, StarException>
CelestialParameters::randomize_parameter_range(JsonArray const& range, std::int32_t mix,
                                               std::string_view name) const {
    if (range.size() != 2)
        return std::unexpected(CelestialException(
            Star::format("Expected two endpoints for celestial parameter range '{}'", name)));
    if (range[0].type() == Json::Type::Int) {
        auto min = range[0].as<std::int64_t>();
        if (!min)
            return std::unexpected(std::move(min.error()));
        auto max = range[1].as<std::int64_t>();
        if (!max)
            return std::unexpected(std::move(max.error()));
        // A fractional upper endpoint may truncate up to the integer minimum.
        if (*max < *min || (*max == *min && range[1].is_type(Json::Type::Float) &&
                            *range[1].as<double>() < static_cast<double>(*min)))
            return std::unexpected(
                CelestialException(Star::format("Reversed celestial parameter range '{}'", name)));
        // Keep the historical modulo mapping, including negative minima. Unsigned
        // width wraps to zero only for the complete int64 domain (no reduction).
        auto low = static_cast<std::uint64_t>(*min);
        auto width = static_cast<std::uint64_t>(*max) - low + 1;
        auto draw = static_random_u64(mix, seed_, name);
        return Json(std::bit_cast<std::int64_t>(low + (width ? draw % width : draw)));
    } else {
        auto min = range[0].as<double>();
        if (!min)
            return std::unexpected(std::move(min.error()));
        auto max = range[1].as<double>();
        if (!max)
            return std::unexpected(std::move(max.error()));
        // Near int64 limits, even an integer upper bound below the minimum can
        // round to the very same double. Compare the integral values in that tie.
        if (*min == *max && range[1].is_type(Json::Type::Int) &&
            (*min >= 0x1p63 || static_cast<std::int64_t>(*min) > *range[1].as<std::int64_t>()))
            return std::unexpected(
                CelestialException(Star::format("Reversed celestial parameter range '{}'", name)));
        auto draw = static_random_double_range(*min, *max, mix, seed_, name);
        if (!draw)
            return std::unexpected(std::move(draw.error()));
        return Json(*draw);
    }
}

bool CelestialParameters::is_visitable() const {
    return static_cast<bool>(visitableParameters_);
}

std::shared_ptr<VisitableWorldParameters const> CelestialParameters::visitable_parameters() const {
    return visitableParameters_;
}

void CelestialParameters::set_visitable_parameters(
    std::shared_ptr<VisitableWorldParameters> const& newVisitableParameters) {
    visitableParameters_ = newVisitableParameters;
}

}  // namespace Star
