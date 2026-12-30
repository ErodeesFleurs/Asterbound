import star.json;
import star.json_schema;
import star.json_codec;
import star.vector;
import star.json_extra;
import star.random;
import star.weighted_pool;
import star.color;
import star.bi_map;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.data_stream_extra;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.string;

import star.animation;
import star.particle;
import star.asset_source;
import star.assets;
import star.configuration;
import star.root;
import star.weather_types;

import star.biome_database;

namespace Star {
namespace {

using namespace json_fields;

// The caller owns config throughout the traversal. Only these two typed array fields
// treat an explicit null like a missing field.
std::expected<std::span<Json const>, StarException> spawn_entries(Json const& config,
                                                                  String const& key) {
    auto entry = config.find(key);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    if (!*entry || (*entry)->get().is_null())
        return {};
    auto array = (*entry)->get().array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    return std::span<Json const>(array->get());
}

std::expected<List<WeatherType::ParticleConfig>, StarException>
read_particles(Root& root, Json const& config, String const& path) {
    auto entries = spawn_entries(config, "particles");
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    using Entry = WeatherType::ParticleConfig;
    struct Context {
        Root& root;
        String const& path;
    } context{root, path};
    constexpr auto SPEC =
        json_read_schema(read_required("particle", &Entry::particle,
                                       [](Json const& value, Context& ctx) {
                                           return Particle::create(ctx.root, value, ctx.path);
                                       }),
                         read_required("density", &Entry::density),
                         read_defaulted("autoRotate", &Entry::autoRotate, false));
    List<Entry> result;
    result.reserve(entries->size());
    for (auto const& entry : *entries) {
        if (auto fields = SPEC.read_into(entry, result.emplace_back(), context); !fields)
            return std::unexpected(std::move(fields.error()));
    }
    return result;
}

std::expected<List<WeatherType::ProjectileConfig>, StarException>
read_projectiles(Json const& config) {
    auto entries = spawn_entries(config, "projectiles");
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    using Entry = WeatherType::ProjectileConfig;
    constexpr auto NARROW = [](Json const& value) {
        return value.as<std::int64_t>().transform([](auto n) { return static_cast<int>(n); });
    };
    constexpr auto SPEC =
        json_read_schema(read_required("projectile", &Entry::projectile),
                         read_default_if_missing("parameters", &Entry::parameters,
                                                 [](Entry const&) { return Json(JsonObject{}); }),
                         read_required("velocity", &Entry::velocity),
                         read_required("ratePerX", &Entry::ratePerX),
                         read_required("spawnAboveRegion", &Entry::spawnAboveRegion, NARROW),
                         read_required("spawnHorizontalPad", &Entry::spawnHorizontalPad, NARROW),
                         read_defaulted("windAffectAmount", &Entry::windAffectAmount, 0.0f));
    List<Entry> result;
    result.reserve(entries->size());
    for (auto const& entry : *entries) {
        if (auto fields = SPEC.read_into(entry, result.emplace_back()); !fields)
            return std::unexpected(std::move(fields.error()));
    }
    return result;
}

}  // namespace

WeatherType::WeatherType() {
    maximumWind = 0;
}

std::expected<WeatherType, StarException> WeatherType::create(Root& root, Json config,
                                                              String path) {
    WeatherType result;
    if (config.is_type(Json::Type::String)) {
        auto reference = config.as<String>();
        if (!reference)
            return std::unexpected(std::move(reference.error()));
        path = std::move(*reference);
        auto assets = root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto loaded = (*assets)->json(path);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        config = std::move(*loaded);
    }
    auto name = config.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result.name = std::move(*name);
    auto particles = read_particles(root, config, path);
    if (!particles)
        return std::unexpected(std::move(particles.error()));
    result.particles = std::move(*particles);
    auto projectiles = read_projectiles(config);
    if (!projectiles)
        return std::unexpected(std::move(projectiles.error()));
    result.projectiles = std::move(*projectiles);
    constexpr auto SPEC =
        json_read_schema(read_defaulted("maximumWind", &WeatherType::maximumWind, 0.0f),
                         read_required("duration", &WeatherType::duration),
                         read_default_if_missing("weatherNoises", &WeatherType::weatherNoises, {}),
                         read_default_if_missing("statusEffects", &WeatherType::statusEffects, {}),
                         read_optional("parallax", &WeatherType::parallax));
    if (auto fields = SPEC.read_into(config, result); !fields)
        return std::unexpected(std::move(fields.error()));
    if (result.parallax && result.parallax->empty())
        result.parallax.reset();
    if (result.parallax) {
        auto absolute = result.parallax->starts_with("/");
        if (!absolute)
            return std::unexpected(std::move(absolute.error()));
        if (!*absolute)
            result.parallax = "/parallax/weather/" + *result.parallax + ".parallax";
    }
    return result;
}

std::expected<Json, StarException> WeatherType::to_json() const {
    JsonArray particleConfigs;
    particleConfigs.reserve(particles.size());
    for (auto const& pc : particles) {
        auto particle = pc.particle.to_json();
        if (!particle)
            return particle;
        particleConfigs.push_back(JsonObject{{"particle", std::move(*particle)},
                                             {"density", pc.density},
                                             {"autoRotate", pc.autoRotate}});
    }
    JsonArray projectileConfigs;
    projectileConfigs.reserve(projectiles.size());
    for (auto const& pc : projectiles)
        projectileConfigs.push_back(JsonObject{{"projectile", pc.projectile},
                                               {"parameters", pc.parameters},
                                               {"velocity", json_from_vec2f(pc.velocity)},
                                               {"ratePerX", pc.ratePerX},
                                               {"spawnAboveRegion", pc.spawnAboveRegion},
                                               {"spawnHorizontalPad", pc.spawnHorizontalPad},
                                               {"windAffectAmount", pc.windAffectAmount}});
    return JsonObject{{"name", name},
                      {"particles", std::move(particleConfigs)},
                      {"projectiles", std::move(projectileConfigs)},
                      {"maximumWind", maximumWind},
                      {"duration", json_from_vec2f(duration)},
                      {"weatherNoises", json_from_string_list(weatherNoises)},
                      {"statusEffects", json_from_string_list(statusEffects)},
                      {"parallax", parallax ? Json(*parallax) : Json()}};
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, WeatherType& weatherType) {
    WeatherType decoded;
    if (auto name = ds.read(decoded.name); !name)
        return std::unexpected(std::move(name.error()));
    if (auto particles =
            ds.read_container(decoded.particles,
                              [](DataStream& input, WeatherType::ParticleConfig& pc) {
                                  return (input >> pc.particle >> pc.density >> pc.autoRotate)
                                      .transform([](auto) {});
                              });
        !particles)
        return std::unexpected(std::move(particles.error()));
    if (auto projectiles =
            ds.read_container(decoded.projectiles,
                              [](DataStream& input, WeatherType::ProjectileConfig& pc) {
                                  return (input >> pc.projectile >> pc.parameters >> pc.velocity >>
                                          pc.ratePerX >> pc.spawnAboveRegion >>
                                          pc.spawnHorizontalPad >> pc.windAffectAmount)
                                      .transform([](auto) {});
                              });
        !projectiles)
        return std::unexpected(std::move(projectiles.error()));
    if (auto result = ds >> decoded.maximumWind >> decoded.duration >> decoded.weatherNoises >>
                      decoded.statusEffects;
        !result)
        return result;
    // Legacy records carry no parallax; keep the destination's local asset selection.
    decoded.parallax = std::move(weatherType.parallax);
    weatherType = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, WeatherType const& weatherType) {
    if (auto name = ds.write(weatherType.name); !name)
        return std::unexpected(std::move(name.error()));
    if (auto particles =
            ds.write_container(weatherType.particles,
                               [](DataStream& output, WeatherType::ParticleConfig const& pc) {
                                   return (output << pc.particle << pc.density << pc.autoRotate)
                                       .transform([](auto) {});
                               });
        !particles)
        return std::unexpected(std::move(particles.error()));
    if (auto projectiles =
            ds.write_container(weatherType.projectiles,
                               [](DataStream& output, WeatherType::ProjectileConfig const& pc) {
                                   return (output << pc.projectile << pc.parameters << pc.velocity
                                                  << pc.ratePerX << pc.spawnAboveRegion
                                                  << pc.spawnHorizontalPad << pc.windAffectAmount)
                                       .transform([](auto) {});
                               });
        !projectiles)
        return std::unexpected(std::move(projectiles.error()));
    return ds << weatherType.maximumWind << weatherType.duration << weatherType.weatherNoises
              << weatherType.statusEffects;
}

}  // namespace Star
