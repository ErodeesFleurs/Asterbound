import star.format;
import std;
import star.string;
import star.json;
import star.json_extra;
import star.ordered_map;
import star.either;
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
import star.sky_parameters;
import star.celestial_graphics;
import star.casting;
import star.data_stream_extra;

import star.celestial_database;
import star.root;

import star.static_random;
namespace Star {

SkyParameters::SkyParameters()
    : seed(),
      sky_coloring(make_right(Color::PALETTE_BLACK)),
      settings(JsonObject()) {}

std::expected<SkyParameters, StarException>
SkyParameters::create(Root& root, CelestialCoordinate const& coordinate,
                      std::shared_ptr<CelestialDatabase> const& celestial_database) {
    if (!coordinate || coordinate.is_system())
        return SkyParameters();
    auto parameters = celestial_database->parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (!*parameters)
        return SkyParameters();
    return create(root, coordinate, *celestial_database, **parameters);
}

std::expected<SkyParameters, StarException>
SkyParameters::create(Root& root, CelestialCoordinate const& coordinate,
                      CelestialDatabase& celestial_database, CelestialParameters const& body) {
    auto system = coordinate.system();
    if (!system)
        return std::unexpected(std::move(system.error()));
    auto system_parameters = celestial_database.parameters(*system);
    if (!system_parameters)
        return std::unexpected(std::move(system_parameters.error()));

    SkyParameters sky;
    sky.seed = static_random_u64(body.seed(), "SkySeed");
    auto self_coordinate = body.coordinate();
    auto planet_coordinate = self_coordinate.planet();
    if (!planet_coordinate)
        return std::unexpected(std::move(planet_coordinate.error()));

    std::optional<CelestialParameters> parent_snapshot;
    std::optional<std::reference_wrapper<CelestialParameters const>> moon_shadow;
    if (self_coordinate.is_satellite_body()) {
        auto parent = celestial_database.parameters(*planet_coordinate);
        if (!parent)
            return std::unexpected(std::move(parent.error()));
        parent_snapshot = std::move(*parent);
        if (parent_snapshot) {
            Vec2F position{static_random_float(body.seed(), parent_snapshot->seed(), "x"),
                           static_random_float(body.seed(), parent_snapshot->seed(), "y")};
            auto layers = CelestialGraphics::draw_world(root, *parent_snapshot, std::nullopt);
            if (!layers)
                return std::unexpected(std::move(layers.error()));
            sky.nearby_planet = SkyBody{std::move(*layers), position};
            moon_shadow = std::cref(*parent_snapshot);
        }
    } else {
        moon_shadow = std::cref(body);
    }

    auto children = celestial_database.children(*planet_coordinate);
    if (!children)
        return std::unexpected(std::move(children.error()));
    if (!children->empty())
        sky.nearby_moons.reserve(children->size() -
                                 static_cast<std::size_t>(self_coordinate.is_satellite_body()));
    for (auto const& satellite_coordinate : *children) {
        if (satellite_coordinate == self_coordinate)
            continue;
        auto satellite = celestial_database.parameters(satellite_coordinate);
        if (!satellite)
            return std::unexpected(std::move(satellite.error()));
        if (!*satellite)
            continue;
        Vec2F position{static_random_float(body.seed(), (**satellite).seed(), "x"),
                       static_random_float(body.seed(), (**satellite).seed(), "y")};
        auto layers = CelestialGraphics::draw_world(root, **satellite, moon_shadow);
        if (!layers)
            return std::unexpected(std::move(layers.error()));
        sky.nearby_moons.push_back({std::move(*layers), position});
    }

    auto horizon = CelestialGraphics::world_horizon_images(root, body);
    if (!horizon)
        return std::unexpected(std::move(horizon.error()));
    sky.horizon_images = std::move(*horizon);
    sky.read_visitable_parameters(body.visitable_parameters());
    if (!*system_parameters)
        return std::unexpected(SkyException("Missing celestial system parameters"));
    auto type = (**system_parameters).get_parameter("typeName");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto sun_type = type->to_string();
    if (!sun_type)
        return std::unexpected(std::move(sun_type.error()));
    sky.sun_type = std::move(*sun_type);
    return sky;
}

SkyParameters::SkyParameters(
    SkyParameters const& old_sky_parameters,
    std::shared_ptr<VisitableWorldParameters const> new_visitable_parameters)
    : SkyParameters(old_sky_parameters) {
    read_visitable_parameters(std::move(new_visitable_parameters));
}

namespace {

std::expected<std::shared_ptr<JsonArray const>, StarException>
optional_json_array(Json const& config, String const& key) {
    auto field = config.find(key);
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (*field)->get().is_null())
        return {};
    return (*field)->get().array_ptr();
}

std::expected<SkyBody, StarException> read_sky_body(Json const& config, std::uint64_t sky_seed) {
    Vec2F position;
    auto pos = config.find("pos");
    if (!pos)
        return std::unexpected(std::move(pos.error()));
    if (*pos && !(*pos)->get().is_null()) {
        auto parsed = json_to_vec2f((*pos)->get());
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        position = *parsed;
    } else {
        auto seed = config.opt_uint("seed");
        if (!seed)
            return std::unexpected(std::move(seed.error()));
        if (*seed) {
            position[0] = static_random_float(sky_seed, **seed, "x");
            position[1] = static_random_float(sky_seed, **seed, "y");
        }
    }

    auto layers_config = config.get("layers");
    if (!layers_config)
        return std::unexpected(std::move(layers_config.error()));
    auto layers_json = layers_config->array_ptr();
    if (!layers_json)
        return std::unexpected(std::move(layers_json.error()));
    List<std::pair<String, float>> layers;
    layers.reserve((*layers_json)->size());
    for (auto const& layer : **layers_json) {
        auto image = layer.get_string("image");
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto scale = layer.get_float("scale");
        if (!scale)
            return std::unexpected(std::move(scale.error()));
        layers.push_back({std::move(*image), *scale});
    }
    return SkyBody{std::move(layers), position};
}

}  // namespace

std::expected<SkyParameters, StarException> SkyParameters::create(Json const& config) {
    SkyParameters sky;
    if (config.is_null())
        return sky;
    auto seed = config.get_uint("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    sky.seed = *seed;
    auto day_length = config.opt_float("dayLength");
    if (!day_length)
        return std::unexpected(std::move(day_length.error()));
    sky.day_length = *day_length;
    auto planet = config.find("planet");
    if (!planet)
        return std::unexpected(std::move(planet.error()));
    if (*planet && !(*planet)->get().is_null()) {
        auto body = read_sky_body((*planet)->get(), sky.seed);
        if (!body)
            return std::unexpected(std::move(body.error()));
        sky.nearby_planet = std::move(*body);
    }
    auto satellites = optional_json_array(config, "satellites");
    if (!satellites)
        return std::unexpected(std::move(satellites.error()));
    if (*satellites) {
        sky.nearby_moons.reserve((*satellites)->size());
        for (auto const& satellite : **satellites) {
            auto body = read_sky_body(satellite, sky.seed);
            if (!body)
                return std::unexpected(std::move(body.error()));
            sky.nearby_moons.push_back(std::move(*body));
        }
    }
    auto horizons = optional_json_array(config, "horizonImages");
    if (!horizons)
        return std::unexpected(std::move(horizons.error()));
    if (*horizons) {
        sky.horizon_images.reserve((*horizons)->size());
        for (auto const& horizon : **horizons) {
            auto left = horizon.get_string("left");
            if (!left)
                return std::unexpected(std::move(left.error()));
            auto right = horizon.get_string("right");
            if (!right)
                return std::unexpected(std::move(right.error()));
            sky.horizon_images.push_back({std::move(*left), std::move(*right)});
        }
    }
    auto clouds = config.get_bool("horizonClouds", true);
    if (!clouds)
        return std::unexpected(std::move(clouds.error()));
    sky.horizon_clouds = *clouds;
    auto type_name = config.get_string("skyType", "barren");
    if (!type_name)
        return std::unexpected(std::move(type_name.error()));
    if (!sky_type_names)
        return std::unexpected(sky_type_names.error());
    auto type = sky_type_names->get_left(*type_name);
    if (!type)
        return std::unexpected(std::move(type.error()));
    sky.sky_type = type->get();
    auto colors = config.opt("skyColoring");
    if (!colors)
        return std::unexpected(std::move(colors.error()));
    if (*colors) {
        auto coloring = SkyColoring::create(**colors);
        if (!coloring)
            return std::unexpected(std::move(coloring.error()));
        sky.sky_coloring.set_left(std::move(*coloring));
    } else {
        auto light = config.opt("ambientLightLevel");
        if (!light)
            return std::unexpected(std::move(light.error()));
        if (*light) {
            auto color = json_to_color(**light);
            if (!color)
                return std::unexpected(std::move(color.error()));
            sky.sky_coloring.set_right(*color);
        }
    }
    auto space = config.opt_float("spaceLevel");
    if (!space)
        return std::unexpected(std::move(space.error()));
    sky.space_level = *space;
    auto surface = config.opt_float("surfaceLevel");
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    sky.surface_level = *surface;
    auto sun = config.get_string("sunType", "");
    if (!sun)
        return std::unexpected(std::move(sun.error()));
    sky.sun_type = std::move(*sun);
    auto settings = config.get("settings", JsonObject());
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    sky.settings = std::move(*settings);
    return sky;
}

std::expected<Json, StarException> SkyParameters::to_json() const {
    if (!sky_type_names)
        return std::unexpected(sky_type_names.error());
    auto type_name = sky_type_names->get_right(sky_type);
    if (!type_name)
        return std::unexpected(std::move(type_name.error()));
    auto body_json = [](SkyBody const& body) -> Json {
        JsonArray layers;
        layers.reserve(body.layers.size());
        for (auto const& [image, scale] : body.layers)
            layers.push_back(JsonObject{{"image", image}, {"scale", scale}});
        return JsonObject{{"layers", std::move(layers)}, {"pos", json_from_vec2f(body.position)}};
    };
    Json planet;
    if (nearby_planet)
        planet = body_json(*nearby_planet);
    JsonArray satellites;
    satellites.reserve(nearby_moons.size());
    for (auto const& moon : nearby_moons)
        satellites.push_back(body_json(moon));
    JsonArray horizons;
    horizons.reserve(horizon_images.size());
    for (auto const& horizon : horizon_images)
        horizons.push_back(JsonObject{{"left", horizon.first}, {"right", horizon.second}});
    Json coloring;
    Json light;
    if (auto value = sky_coloring.maybe_left_ref())
        coloring = value->get().to_json();
    else
        light = json_from_color(sky_coloring.right_ref());
    return JsonObject{{"seed", seed},
                      {"dayLength", json_from_optional<float>(day_length)},
                      {"planet", std::move(planet)},
                      {"satellites", std::move(satellites)},
                      {"horizonImages", std::move(horizons)},
                      {"horizonClouds", horizon_clouds},
                      {"skyType", type_name->get()},
                      {"skyColoring", std::move(coloring)},
                      {"ambientLightLevel", std::move(light)},
                      {"spaceLevel", json_from_optional<float>(space_level)},
                      {"surfaceLevel", json_from_optional<float>(surface_level)},
                      {"sunType", sun_type},
                      {"settings", settings}};
}

// Retain the former pair's layout: layers first, then position.
std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            SkyBody& body) {
    return ds >> body.layers >> body.position;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& ds,
                                                                            SkyBody const& body) {
    return ds << body.layers << body.position;
}

std::expected<void, StarException> SkyParameters::read(DataStream& ds) {
    SkyParameters value;
    auto fields = ds >> value.seed >> value.day_length >> value.nearby_planet >>
                  value.nearby_moons >> value.horizon_images >> value.horizon_clouds >>
                  value.sky_type >> value.sky_coloring >> value.space_level >>
                  value.surface_level >> value.sun_type;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    if (ds.stream_compatibility_version() >= 3) {
        auto settings = ds >> value.settings;
        if (!settings)
            return std::unexpected(std::move(settings.error()));
    }
    *this = std::move(value);
    return {};
}

std::expected<void, StarException> SkyParameters::write(DataStream& ds) const {
    auto fields = ds << seed << day_length << nearby_planet << nearby_moons << horizon_images
                     << horizon_clouds << sky_type << sky_coloring << space_level << surface_level
                     << sun_type;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    if (ds.stream_compatibility_version() >= 3) {
        auto settings_result = ds << settings;
        if (!settings_result)
            return std::unexpected(std::move(settings_result.error()));
    }
    return {};
}

void SkyParameters::read_visitable_parameters(
    std::shared_ptr<VisitableWorldParameters const> visitable_parameters) {
    if (auto terrestrial_parameters = as<TerrestrialWorldParameters>(visitable_parameters)) {
        day_length = terrestrial_parameters->dayLength;
        horizon_clouds = !terrestrial_parameters->airless;
        sky_type = horizon_clouds ? SkyType::Atmospheric : SkyType::Atmosphereless;
        sky_coloring.set_left(terrestrial_parameters->skyColoring);
        space_level = terrestrial_parameters->spaceLayer.layerMinHeight;
        surface_level = terrestrial_parameters->atmosphereLayer.layerMinHeight;
    } else {
        day_length.reset();
        space_level.reset();
        surface_level.reset();
        sky_type = SkyType::Barren;
        horizon_clouds = false;

        if (auto asteroids_parameters = as<AsteroidsWorldParameters>(visitable_parameters)) {
            sky_coloring.set_right(asteroids_parameters->ambientLightLevel);
        } else if (auto floating_dungeon_parameters =
                       as<FloatingDungeonWorldParameters>(visitable_parameters)) {
            sky_coloring.set_right(floating_dungeon_parameters->ambient_light_level);
        } else {
            sky_coloring.set_right(Color::PALETTE_BLACK);
        }
    }
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            SkyParameters& sky) {
    auto result = sky.read(ds);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyParameters const& sky) {
    auto result = sky.write(ds);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

}  // namespace Star
