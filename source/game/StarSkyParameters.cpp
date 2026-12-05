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
      skyColoring(make_right(Color::PALETTE_BLACK)),
      settings(JsonObject()) {}

std::expected<SkyParameters, StarException>
SkyParameters::create(Root& root, CelestialCoordinate const& coordinate,
                      std::shared_ptr<CelestialDatabase> const& celestialDatabase) {
    if (!coordinate || coordinate.is_system())
        return SkyParameters();
    auto parameters = celestialDatabase->parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (!*parameters)
        return SkyParameters();
    return create(root, coordinate, *celestialDatabase, **parameters);
}

std::expected<SkyParameters, StarException>
SkyParameters::create(Root& root, CelestialCoordinate const& coordinate,
                      CelestialDatabase& celestialDatabase, CelestialParameters const& body) {
    auto system = coordinate.system();
    if (!system)
        return std::unexpected(std::move(system.error()));
    auto systemParameters = celestialDatabase.parameters(*system);
    if (!systemParameters)
        return std::unexpected(std::move(systemParameters.error()));

    SkyParameters sky;
    sky.seed = static_random_u64(body.seed(), "SkySeed");
    auto selfCoordinate = body.coordinate();
    auto planetCoordinate = selfCoordinate.planet();
    if (!planetCoordinate)
        return std::unexpected(std::move(planetCoordinate.error()));

    std::optional<CelestialParameters> parentSnapshot;
    std::optional<std::reference_wrapper<CelestialParameters const>> moonShadow;
    if (selfCoordinate.is_satellite_body()) {
        auto parent = celestialDatabase.parameters(*planetCoordinate);
        if (!parent)
            return std::unexpected(std::move(parent.error()));
        parentSnapshot = std::move(*parent);
        if (parentSnapshot) {
            Vec2F position{static_random_float(body.seed(), parentSnapshot->seed(), "x"),
                           static_random_float(body.seed(), parentSnapshot->seed(), "y")};
            auto layers = CelestialGraphics::draw_world(root, *parentSnapshot, std::nullopt);
            if (!layers)
                return std::unexpected(std::move(layers.error()));
            sky.nearbyPlanet = SkyBody{std::move(*layers), position};
            moonShadow = std::cref(*parentSnapshot);
        }
    } else {
        moonShadow = std::cref(body);
    }

    auto children = celestialDatabase.children(*planetCoordinate);
    if (!children)
        return std::unexpected(std::move(children.error()));
    if (!children->empty())
        sky.nearbyMoons.reserve(children->size() -
                                static_cast<std::size_t>(selfCoordinate.is_satellite_body()));
    for (auto const& satelliteCoordinate : *children) {
        if (satelliteCoordinate == selfCoordinate)
            continue;
        auto satellite = celestialDatabase.parameters(satelliteCoordinate);
        if (!satellite)
            return std::unexpected(std::move(satellite.error()));
        if (!*satellite)
            continue;
        Vec2F position{static_random_float(body.seed(), (**satellite).seed(), "x"),
                       static_random_float(body.seed(), (**satellite).seed(), "y")};
        auto layers = CelestialGraphics::draw_world(root, **satellite, moonShadow);
        if (!layers)
            return std::unexpected(std::move(layers.error()));
        sky.nearbyMoons.push_back({std::move(*layers), position});
    }

    auto horizon = CelestialGraphics::world_horizon_images(root, body);
    if (!horizon)
        return std::unexpected(std::move(horizon.error()));
    sky.horizonImages = std::move(*horizon);
    sky.read_visitable_parameters(body.visitable_parameters());
    if (!*systemParameters)
        return std::unexpected(SkyException("Missing celestial system parameters"));
    auto type = (**systemParameters).get_parameter("typeName");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto sunType = type->to_string();
    if (!sunType)
        return std::unexpected(std::move(sunType.error()));
    sky.sunType = std::move(*sunType);
    return sky;
}

SkyParameters::SkyParameters(SkyParameters const& oldSkyParameters,
                             std::shared_ptr<VisitableWorldParameters const> newVisitableParameters)
    : SkyParameters(oldSkyParameters) {
    read_visitable_parameters(std::move(newVisitableParameters));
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

std::expected<SkyBody, StarException> read_sky_body(Json const& config, std::uint64_t skySeed) {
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
            position[0] = static_random_float(skySeed, **seed, "x");
            position[1] = static_random_float(skySeed, **seed, "y");
        }
    }

    auto layersConfig = config.get("layers");
    if (!layersConfig)
        return std::unexpected(std::move(layersConfig.error()));
    auto layersJson = layersConfig->array_ptr();
    if (!layersJson)
        return std::unexpected(std::move(layersJson.error()));
    List<std::pair<String, float>> layers;
    layers.reserve((*layersJson)->size());
    for (auto const& layer : **layersJson) {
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
    auto dayLength = config.opt_float("dayLength");
    if (!dayLength)
        return std::unexpected(std::move(dayLength.error()));
    sky.dayLength = *dayLength;
    auto planet = config.find("planet");
    if (!planet)
        return std::unexpected(std::move(planet.error()));
    if (*planet && !(*planet)->get().is_null()) {
        auto body = read_sky_body((*planet)->get(), sky.seed);
        if (!body)
            return std::unexpected(std::move(body.error()));
        sky.nearbyPlanet = std::move(*body);
    }
    auto satellites = optional_json_array(config, "satellites");
    if (!satellites)
        return std::unexpected(std::move(satellites.error()));
    if (*satellites) {
        sky.nearbyMoons.reserve((*satellites)->size());
        for (auto const& satellite : **satellites) {
            auto body = read_sky_body(satellite, sky.seed);
            if (!body)
                return std::unexpected(std::move(body.error()));
            sky.nearbyMoons.push_back(std::move(*body));
        }
    }
    auto horizons = optional_json_array(config, "horizonImages");
    if (!horizons)
        return std::unexpected(std::move(horizons.error()));
    if (*horizons) {
        sky.horizonImages.reserve((*horizons)->size());
        for (auto const& horizon : **horizons) {
            auto left = horizon.get_string("left");
            if (!left)
                return std::unexpected(std::move(left.error()));
            auto right = horizon.get_string("right");
            if (!right)
                return std::unexpected(std::move(right.error()));
            sky.horizonImages.push_back({std::move(*left), std::move(*right)});
        }
    }
    auto clouds = config.get_bool("horizonClouds", true);
    if (!clouds)
        return std::unexpected(std::move(clouds.error()));
    sky.horizonClouds = *clouds;
    auto typeName = config.get_string("skyType", "barren");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    if (!SKY_TYPE_NAMES)
        return std::unexpected(SKY_TYPE_NAMES.error());
    auto type = SKY_TYPE_NAMES->get_left(*typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    sky.skyType = type->get();
    auto colors = config.opt("skyColoring");
    if (!colors)
        return std::unexpected(std::move(colors.error()));
    if (*colors) {
        auto coloring = SkyColoring::create(**colors);
        if (!coloring)
            return std::unexpected(std::move(coloring.error()));
        sky.skyColoring.set_left(std::move(*coloring));
    } else {
        auto light = config.opt("ambientLightLevel");
        if (!light)
            return std::unexpected(std::move(light.error()));
        if (*light) {
            auto color = json_to_color(**light);
            if (!color)
                return std::unexpected(std::move(color.error()));
            sky.skyColoring.set_right(*color);
        }
    }
    auto space = config.opt_float("spaceLevel");
    if (!space)
        return std::unexpected(std::move(space.error()));
    sky.spaceLevel = *space;
    auto surface = config.opt_float("surfaceLevel");
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    sky.surfaceLevel = *surface;
    auto sun = config.get_string("sunType", "");
    if (!sun)
        return std::unexpected(std::move(sun.error()));
    sky.sunType = std::move(*sun);
    auto settings = config.get("settings", JsonObject());
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    sky.settings = std::move(*settings);
    return sky;
}

std::expected<Json, StarException> SkyParameters::to_json() const {
    if (!SKY_TYPE_NAMES)
        return std::unexpected(SKY_TYPE_NAMES.error());
    auto typeName = SKY_TYPE_NAMES->get_right(skyType);
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto bodyJson = [](SkyBody const& body) -> Json {
        JsonArray layers;
        layers.reserve(body.layers.size());
        for (auto const& [image, scale] : body.layers)
            layers.push_back(JsonObject{{"image", image}, {"scale", scale}});
        return JsonObject{{"layers", std::move(layers)}, {"pos", json_from_vec2f(body.position)}};
    };
    Json planet;
    if (nearbyPlanet)
        planet = bodyJson(*nearbyPlanet);
    JsonArray satellites;
    satellites.reserve(nearbyMoons.size());
    for (auto const& moon : nearbyMoons)
        satellites.push_back(bodyJson(moon));
    JsonArray horizons;
    horizons.reserve(horizonImages.size());
    for (auto const& horizon : horizonImages)
        horizons.push_back(JsonObject{{"left", horizon.first}, {"right", horizon.second}});
    Json coloring;
    Json light;
    if (auto value = skyColoring.maybe_left_ref())
        coloring = value->get().to_json();
    else
        light = json_from_color(skyColoring.right_ref());
    return JsonObject{{"seed", seed},
                      {"dayLength", json_from_optional<float>(dayLength)},
                      {"planet", std::move(planet)},
                      {"satellites", std::move(satellites)},
                      {"horizonImages", std::move(horizons)},
                      {"horizonClouds", horizonClouds},
                      {"skyType", typeName->get()},
                      {"skyColoring", std::move(coloring)},
                      {"ambientLightLevel", std::move(light)},
                      {"spaceLevel", json_from_optional<float>(spaceLevel)},
                      {"surfaceLevel", json_from_optional<float>(surfaceLevel)},
                      {"sunType", sunType},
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
    auto fields = ds >> value.seed >> value.dayLength >> value.nearbyPlanet >> value.nearbyMoons >>
                  value.horizonImages >> value.horizonClouds >> value.skyType >>
                  value.skyColoring >> value.spaceLevel >> value.surfaceLevel >> value.sunType;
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
    auto fields = ds << seed << dayLength << nearbyPlanet << nearbyMoons << horizonImages
                     << horizonClouds << skyType << skyColoring << spaceLevel << surfaceLevel
                     << sunType;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    if (ds.stream_compatibility_version() >= 3) {
        auto settingsResult = ds << settings;
        if (!settingsResult)
            return std::unexpected(std::move(settingsResult.error()));
    }
    return {};
}

void SkyParameters::read_visitable_parameters(
    std::shared_ptr<VisitableWorldParameters const> visitableParameters) {
    if (auto terrestrialParameters = as<TerrestrialWorldParameters>(visitableParameters)) {
        dayLength = terrestrialParameters->dayLength;
        horizonClouds = !terrestrialParameters->airless;
        skyType = horizonClouds ? SkyType::Atmospheric : SkyType::Atmosphereless;
        skyColoring.set_left(terrestrialParameters->skyColoring);
        spaceLevel = terrestrialParameters->spaceLayer.layerMinHeight;
        surfaceLevel = terrestrialParameters->atmosphereLayer.layerMinHeight;
    } else {
        dayLength.reset();
        spaceLevel.reset();
        surfaceLevel.reset();
        skyType = SkyType::Barren;
        horizonClouds = false;

        if (auto asteroidsParameters = as<AsteroidsWorldParameters>(visitableParameters)) {
            skyColoring.set_right(asteroidsParameters->ambientLightLevel);
        } else if (auto floatingDungeonParameters =
                       as<FloatingDungeonWorldParameters>(visitableParameters)) {
            skyColoring.set_right(floatingDungeonParameters->ambientLightLevel);
        } else {
            skyColoring.set_right(Color::PALETTE_BLACK);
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
