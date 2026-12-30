import std;
import star.format;
import star.map;
import star.json;
import star.json_schema;
import star.json_extra;
import star.ordered_map;
import star.vector;
import star.celestial_coordinate;
import star.game_types;
import star.color;
import star.bi_map;
import star.sky_types;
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
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.data_stream_extra;

import star.byte_array;
namespace Star {

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, CelestialPlanet& planet) {
    CelestialPlanet decoded;
    auto bytes = ds.read<ByteArray>();
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    auto parameters = CelestialParameters::create(std::move(*bytes));
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    decoded.planetParameters = std::move(*parameters);
    if (auto satellites =
            ds.read_map_container(decoded.satelliteParameters,
                                  [](DataStream& stream, int& orbit,
                                     CelestialParameters& parameters)
                                      -> std::expected<void, StarException> {
                                      if (auto readOrbit = stream.read(orbit); !readOrbit)
                                          return readOrbit;
                                      auto bytes = stream.read<ByteArray>();
                                      if (!bytes)
                                          return std::unexpected(std::move(bytes.error()));
                                      auto decoded = CelestialParameters::create(std::move(*bytes));
                                      if (!decoded)
                                          return std::unexpected(std::move(decoded.error()));
                                      parameters = std::move(*decoded);
                                      return {};
                                  });
        !satellites)
        return std::unexpected(std::move(satellites.error()));
    planet = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, CelestialPlanet const& planet) {
    auto bytes = planet.planetParameters.net_store();
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    auto parameters = ds.write(*bytes);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (auto satellites =
            ds.write_map_container(planet.satelliteParameters,
                                   [](DataStream& stream, int orbit,
                                      CelestialParameters const& parameters)
                                       -> std::expected<void, StarException> {
                                       if (auto writtenOrbit = stream.write(orbit); !writtenOrbit)
                                           return writtenOrbit;
                                       auto bytes = parameters.net_store();
                                       if (!bytes)
                                           return std::unexpected(std::move(bytes.error()));
                                       return stream.write(*bytes);
                                   });
        !satellites)
        return std::unexpected(std::move(satellites.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, CelestialSystemObjects& systemObjects) {
    CelestialSystemObjects decoded;
    if (auto fields = ds >> decoded.systemLocation >> decoded.planets; !fields)
        return fields;
    systemObjects = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, CelestialSystemObjects const& systemObjects) {
    return ds << systemObjects.systemLocation << systemObjects.planets;
}

CelestialChunk::CelestialChunk() = default;

namespace {
using Planets = HashMap<int, CelestialPlanet>;

template <typename Key, typename Value, typename Decode>
std::expected<HashMap<Key, Value>, StarException> read_entries(Json const& input, Decode decode) {
    auto entries = input.array_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    HashMap<Key, Value> result;
    for (auto const& entry : entries->get()) {
        auto key = entry.get(0).and_then([](Json const& value) {
            if constexpr (std::same_as<Key, int>)
                return celestial_integer<>(value);
            else
                return celestial_integer_vector<3>(value);
        });
        if (!key)
            return std::unexpected(std::move(key.error()));
        auto value = entry.get(1).and_then(decode);
        if (!value)
            return std::unexpected(std::move(value.error()));
        // Orbital slots must be unique; repeated system locations replace earlier entries.
        if constexpr (std::same_as<Key, int>) {
            if (auto added = result.add(*key, std::move(*value)); !added)
                return std::unexpected(std::move(added.error()));
        } else {
            result[*key] = std::move(*value);
        }
    }
    return result;
}

template <typename Key, typename Value, typename Encode>
std::expected<Json, StarException> write_entries(HashMap<Key, Value> const& entries, Encode encode) {
    JsonArray result;
    result.reserve(entries.size());
    for (auto const& [key, value] : entries) {
        auto stored = std::invoke(encode, value);
        if (!stored)
            return stored;
        if constexpr (std::same_as<Key, int>)
            result.push_back(JsonArray{key, std::move(*stored)});
        else
            result.push_back(JsonArray{json_from_vec3i(key), std::move(*stored)});
    }
    return result;
}

std::expected<CelestialParameters, StarException> read_parameters(Json const& value) {
    return CelestialParameters::create(value);
}

std::expected<CelestialPlanet, StarException> read_planet(Json const& value) {
    constexpr auto SCHEMA =
        json_read_schema(json_fields::read_required("parameters",
                                                    &CelestialPlanet::planetParameters,
                                                    read_parameters),
                         json_fields::read_required("satellites",
                                                    &CelestialPlanet::satelliteParameters,
                                                    [](Json const& input) {
                                                        return read_entries<
                                                            int,
                                                            CelestialParameters>(input,
                                                                                 read_parameters);
                                                    }));
    CelestialPlanet result;
    if (auto read = SCHEMA.read_into(value, result); !read)
        return std::unexpected(std::move(read.error()));
    return result;
}

std::expected<Json, StarException> write_planet(CelestialPlanet const& planet) {
    auto satellites = write_entries(planet.satelliteParameters, &CelestialParameters::disk_store);
    if (!satellites)
        return satellites;
    auto parameters = planet.planetParameters.disk_store();
    if (!parameters)
        return parameters;
    return JsonObject{{"parameters", std::move(*parameters)}, {"satellites", std::move(*satellites)}};
}

auto read_constellations(Json const& value) {
    return json_to_list<CelestialConstellation>(value, [](Json const& entries) {
        using Line = std::pair<Vec2I, Vec2I>;
        return json_to_list<Line>(entries, [](Json const& line) -> std::expected<Line, StarException> {
            auto start = line.get(0).and_then(celestial_integer_vector<2>);
            if (!start)
                return std::unexpected(std::move(start.error()));
            auto end = line.get(1).and_then(celestial_integer_vector<2>);
            if (!end)
                return std::unexpected(std::move(end.error()));
            return Line{*start, *end};
        });
    });
}

Json write_constellations(List<CelestialConstellation> const& constellations) {
    JsonArray result;
    result.reserve(constellations.size());
    for (auto const& constellation : constellations) {
        JsonArray lines;
        lines.reserve(constellation.size());
        for (auto const& pair : constellation)
            lines.push_back(JsonArray{json_from_vec2i(pair.first), json_from_vec2i(pair.second)});
        result.push_back(std::move(lines));
    }
    return result;
}

constexpr auto CHUNK_SCHEMA = json_schema(
    json_fields::required("chunkIndex", &CelestialChunk::chunkIndex,
                          json_fields::converted(celestial_integer_vector<2>, json_from_vec2i)),
    json_fields::required("constellations", &CelestialChunk::constellations,
                          json_fields::converted(read_constellations, write_constellations)),
    json_fields::required("systemParameters", &CelestialChunk::systemParameters,
                          json_fields::converted(
                              [](Json const& input) {
                                  return read_entries<Vec3I, CelestialParameters>(input, read_parameters);
                              },
                              [](auto const& entries) {
                                  return write_entries(entries, &CelestialParameters::disk_store);
                              })),
    json_fields::required("systemObjects", &CelestialChunk::systemObjects,
                          json_fields::converted(
                              [](Json const& input) {
                                  return read_entries<Vec3I, Planets>(input, [](Json const& planets) {
                                      return read_entries<int, CelestialPlanet>(planets, read_planet);
                                  });
                              },
                              [](auto const& entries) {
                                  return write_entries(entries, [](Planets const& planets) {
                                      return write_entries(planets, write_planet);
                                  });
                              })));
}  // namespace

std::expected<CelestialChunk, StarException> CelestialChunk::create(Json const& store) {
    CelestialChunk chunk;
    chunk.persistent = true;
    if (auto read = CHUNK_SCHEMA.read_into(store, chunk); !read)
        return std::unexpected(std::move(read.error()));
    return chunk;
}

std::expected<Json, StarException> CelestialChunk::to_json() const {
    return CHUNK_SCHEMA.encode(*this);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            CelestialChunk& chunk) {
    CelestialChunk decoded;
    decoded.persistent = chunk.persistent;
    if (auto prefix = ds >> decoded.chunkIndex >> decoded.constellations; !prefix)
        return prefix;
    if (auto systems =
            ds.read_map_container(decoded.systemParameters,
                                  [](DataStream& stream, Vec3I& location,
                                     CelestialParameters& parameters)
                                      -> std::expected<void, StarException> {
                                      if (auto readLocation = stream.read(location); !readLocation)
                                          return readLocation;
                                      auto bytes = stream.read<ByteArray>();
                                      if (!bytes)
                                          return std::unexpected(std::move(bytes.error()));
                                      auto decoded = CelestialParameters::create(std::move(*bytes));
                                      if (!decoded)
                                          return std::unexpected(std::move(decoded.error()));
                                      parameters = std::move(*decoded);
                                      return {};
                                  });
        !systems)
        return std::unexpected(std::move(systems.error()));
    if (auto objects = ds.read(decoded.systemObjects); !objects)
        return std::unexpected(std::move(objects.error()));
    chunk = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, CelestialChunk const& chunk) {
    if (auto prefix = ds << chunk.chunkIndex << chunk.constellations; !prefix)
        return prefix;
    if (auto systems =
            ds.write_map_container(chunk.systemParameters,
                                   [](DataStream& stream, Vec3I const& location,
                                      CelestialParameters const& parameters)
                                       -> std::expected<void, StarException> {
                                       if (auto writtenLocation = stream.write(location);
                                           !writtenLocation)
                                           return writtenLocation;
                                       auto bytes = parameters.net_store();
                                       if (!bytes)
                                           return std::unexpected(std::move(bytes.error()));
                                       return stream.write(*bytes);
                                   });
        !systems)
        return std::unexpected(std::move(systems.error()));
    return ds << chunk.systemObjects;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, CelestialBaseInformation& celestialInformation) {
    CelestialBaseInformation decoded{};
    if (auto fields = ds >> decoded.planetOrbitalLevels >> decoded.satelliteOrbitalLevels >>
                      decoded.chunkSize >> decoded.xyCoordRange >> decoded.zCoordRange;
        !fields)
        return fields;
    celestialInformation.planetOrbitalLevels = decoded.planetOrbitalLevels;
    celestialInformation.satelliteOrbitalLevels = decoded.satelliteOrbitalLevels;
    celestialInformation.chunkSize = decoded.chunkSize;
    celestialInformation.xyCoordRange = decoded.xyCoordRange;
    celestialInformation.zCoordRange = decoded.zCoordRange;
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, CelestialBaseInformation const& celestialInformation) {
    return ds << celestialInformation.planetOrbitalLevels
              << celestialInformation.satelliteOrbitalLevels << celestialInformation.chunkSize
              << celestialInformation.xyCoordRange << celestialInformation.zCoordRange;
}

}  // namespace Star
