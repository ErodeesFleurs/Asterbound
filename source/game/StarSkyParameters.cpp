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

SkyParameters::SkyParameters() : seed(), sky_coloring(make_right(Color::palette_black)), settings(JsonObject()) {}

std::expected<SkyParameters, StarException> SkyParameters::create(Root& root, CelestialCoordinate const& coordinate, std::shared_ptr<CelestialDatabase> const& celestial_database) {
  SkyParameters sky;
  if (!coordinate || coordinate.is_system())
    return sky;
  auto parameters = celestial_database->parameters(coordinate);
  if (!parameters) return std::unexpected(std::move(parameters.error()));
  auto const& params = *parameters;
  if (!params) return sky;
  auto system = coordinate.system();
  if (!system) return std::unexpected(std::move(system.error()));
  auto system_parameters = celestial_database->parameters(*system);
  if (!system_parameters) return std::unexpected(std::move(system_parameters.error()));
  auto const& system_params = *system_parameters;
  sky.seed = static_random_u64(params->seed(), "SkySeed");
  auto self_coordinate = params->coordinate();
  if (self_coordinate.is_satellite_body()) {
    auto parent = self_coordinate.parent();
    if (!parent) return std::unexpected(std::move(parent.error()));
    auto planet_result = celestial_database->parameters(*parent);
    if (!planet_result) return std::unexpected(std::move(planet_result.error()));
    if (auto const& planet = *planet_result) {
      Vec2F pos;
      pos[0] = static_random_float(params->seed(), planet->seed(), "x");
      pos[1] = static_random_float(params->seed(), planet->seed(), "y");
      auto layers = CelestialGraphics::draw_world(root, *planet, {});
      if (!layers) return std::unexpected(std::move(layers.error()));
      sky.nearby_planet = {{std::move(*layers), pos}};
    }
  }
  auto planet_coordinate = self_coordinate.planet();
  if (!planet_coordinate) return std::unexpected(std::move(planet_coordinate.error()));
  auto children = celestial_database->children(*planet_coordinate);
  if (!children) return std::unexpected(std::move(children.error()));
  for (auto const& satellite_coordinate : *children) {
    if (satellite_coordinate != self_coordinate) {
      auto satellite_result = celestial_database->parameters(satellite_coordinate);
      if (!satellite_result) return std::unexpected(std::move(satellite_result.error()));
      if (auto const& satellite = *satellite_result) {
        Vec2F pos;
        pos[0] = static_random_float(params->seed(), satellite->seed(), "x");
        pos[1] = static_random_float(params->seed(), satellite->seed(), "y");
        auto parent = satellite_coordinate.parent();
        if (!parent) return std::unexpected(std::move(parent.error()));
        auto parent_parameters = celestial_database->parameters(*parent);
        if (!parent_parameters) return std::unexpected(std::move(parent_parameters.error()));
        auto layers = CelestialGraphics::draw_world(root, *satellite, *parent_parameters);
        if (!layers) return std::unexpected(std::move(layers.error()));
        sky.nearby_moons.push_back({std::move(*layers), pos});
      }
    }
  }
  auto horizon = CelestialGraphics::world_horizon_images(root, *params);
  if (!horizon) return std::unexpected(std::move(horizon.error()));
  sky.horizon_images = std::move(*horizon);
  sky.read_visitable_parameters(params->visitable_parameters());
  if (!system_params)
    return std::unexpected(SkyException("Missing celestial system parameters"));
  auto type = system_params->get_parameter("typeName");
  if (!type) return std::unexpected(std::move(type.error()));
  auto sun_type = type->to_string();
  if (!sun_type) return std::unexpected(std::move(sun_type.error()));
  sky.sun_type = std::move(*sun_type);
  return sky;
}

SkyParameters::SkyParameters(SkyParameters const& old_sky_parameters, std::shared_ptr<VisitableWorldParameters const> new_visitable_parameters) : SkyParameters(old_sky_parameters) {
  read_visitable_parameters(std::move(new_visitable_parameters));
}

std::expected<SkyParameters, StarException> SkyParameters::create(Json const& config) {
  SkyParameters sky;
  if (config.is_null()) return sky;
  auto seed = config.get_uint("seed");
  if (!seed) return std::unexpected(std::move(seed.error()));
  sky.seed = *seed;
  auto day_length = config.opt_float("dayLength");
  if (!day_length) return std::unexpected(std::move(day_length.error()));
  sky.day_length = *day_length;
  auto extract_layer_data = [](Json const& v, std::uint64_t self_seed) -> std::expected<std::pair<List<std::pair<String, float>>, Vec2F>, StarException> {
    Vec2F pos;
    auto position = v.opt("pos");
    if (!position) return std::unexpected(std::move(position.error()));
    if (*position) {
      auto parsed = json_to_vec2f(**position);
      if (!parsed) return std::unexpected(std::move(parsed.error()));
      pos = *parsed;
    } else {
      auto seed = v.opt_uint("seed");
      if (!seed) return std::unexpected(std::move(seed.error()));
      if (*seed) {
        pos[0] = static_random_float(self_seed, **seed, "x");
        pos[1] = static_random_float(self_seed, **seed, "y");
      }
    }
    auto layers_json = v.get_array("layers");
    if (!layers_json) return std::unexpected(std::move(layers_json.error()));
    List<std::pair<String, float>> layers;
    layers.reserve(layers_json->size());
    for (auto const& layer : *layers_json) {
      auto image = layer.get_string("image");
      if (!image) return std::unexpected(std::move(image.error()));
      auto scale = layer.get_float("scale");
      if (!scale) return std::unexpected(std::move(scale.error()));
      layers.push_back({std::move(*image), *scale});
    }
    return std::pair{std::move(layers), pos};
  };
  auto planet = config.opt("planet");
  if (!planet) return std::unexpected(std::move(planet.error()));
  if (*planet && **planet) {
    auto layers = extract_layer_data(**planet, sky.seed);
    if (!layers) return std::unexpected(std::move(layers.error()));
    sky.nearby_planet = std::move(*layers);
  }
  auto satellites = config.opt_array("satellites");
  if (!satellites) return std::unexpected(std::move(satellites.error()));
  if (*satellites) {
    sky.nearby_moons.reserve((**satellites).size());
    for (auto const& satellite : **satellites) {
      auto layers = extract_layer_data(satellite, sky.seed);
      if (!layers) return std::unexpected(std::move(layers.error()));
      sky.nearby_moons.push_back(std::move(*layers));
    }
  }
  auto horizons = config.opt_array("horizonImages");
  if (!horizons) return std::unexpected(std::move(horizons.error()));
  if (*horizons) {
    sky.horizon_images.reserve((**horizons).size());
    for (auto const& horizon : **horizons) {
      auto left = horizon.get_string("left");
      if (!left) return std::unexpected(std::move(left.error()));
      auto right = horizon.get_string("right");
      if (!right) return std::unexpected(std::move(right.error()));
      sky.horizon_images.push_back({std::move(*left), std::move(*right)});
    }
  }
  auto clouds = config.get_bool("horizonClouds", true);
  if (!clouds) return std::unexpected(std::move(clouds.error()));
  sky.horizon_clouds = *clouds;
  auto type_name = config.get_string("skyType", "barren");
  if (!type_name) return std::unexpected(std::move(type_name.error()));
  if (!sky_type_names) return std::unexpected(sky_type_names.error());
  auto type = sky_type_names->get_left(*type_name);
  if (!type) return std::unexpected(std::move(type.error()));
  sky.sky_type = type->get();
  auto colors = config.opt("skyColoring");
  if (!colors) return std::unexpected(std::move(colors.error()));
  if (*colors) {
    auto coloring = SkyColoring::create(**colors);
    if (!coloring) return std::unexpected(std::move(coloring.error()));
    sky.sky_coloring.set_left(std::move(*coloring));
  } else {
    auto light = config.opt("ambientLightLevel");
    if (!light) return std::unexpected(std::move(light.error()));
    if (*light) {
      auto color = json_to_color(**light);
      if (!color) return std::unexpected(std::move(color.error()));
      sky.sky_coloring.set_right(*color);
    }
  }
  auto space = config.opt_float("spaceLevel");
  if (!space) return std::unexpected(std::move(space.error()));
  sky.space_level = *space;
  auto surface = config.opt_float("surfaceLevel");
  if (!surface) return std::unexpected(std::move(surface.error()));
  sky.surface_level = *surface;
  auto sun = config.get_string("sunType", "");
  if (!sun) return std::unexpected(std::move(sun.error()));
  sky.sun_type = std::move(*sun);
  auto settings = config.get("settings", JsonObject());
  if (!settings) return std::unexpected(std::move(settings.error()));
  sky.settings = std::move(*settings);
  return sky;
}

std::expected<Json, StarException> SkyParameters::to_json() const {
  if (!sky_type_names) return std::unexpected(sky_type_names.error());
  auto type_name = sky_type_names->get_right(sky_type);
  if (!type_name) return std::unexpected(std::move(type_name.error()));
  auto layer_json = [](std::pair<List<std::pair<String, float>>, Vec2F> const& planet) -> Json {
    JsonArray layers;
    layers.reserve(planet.first.size());
    for (auto const& layer : planet.first)
      layers.push_back(JsonObject{{"image", layer.first}, {"scale", layer.second}});
    return JsonObject{{"layers", std::move(layers)}, {"pos", json_from_vec2f(planet.second)}};
  };
  Json planet;
  if (nearby_planet) planet = layer_json(*nearby_planet);
  JsonArray satellites;
  satellites.reserve(nearby_moons.size());
  for (auto const& moon : nearby_moons)
    satellites.push_back(layer_json(moon));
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
  return JsonObject{
      {"seed", seed}, {"dayLength", json_from_optional<float>(day_length)},
      {"planet", std::move(planet)}, {"satellites", std::move(satellites)},
      {"horizonImages", std::move(horizons)}, {"horizonClouds", horizon_clouds},
      {"skyType", type_name->get()}, {"skyColoring", std::move(coloring)},
      {"ambientLightLevel", std::move(light)}, {"spaceLevel", json_from_optional<float>(space_level)},
      {"surfaceLevel", json_from_optional<float>(surface_level)}, {"sunType", sun_type}, {"settings", settings}};
}

std::expected<void, StarException> SkyParameters::read(DataStream& ds) {
  SkyParameters value;
  auto fields = ds >> value.seed >> value.day_length >> value.nearby_planet >> value.nearby_moons
      >> value.horizon_images >> value.horizon_clouds >> value.sky_type >> value.sky_coloring
      >> value.space_level >> value.surface_level >> value.sun_type;
  if (!fields) return std::unexpected(std::move(fields.error()));
  if (ds.stream_compatibility_version() >= 3) {
    auto settings = ds >> value.settings;
    if (!settings) return std::unexpected(std::move(settings.error()));
  }
  *this = std::move(value);
  return {};
}

std::expected<void, StarException> SkyParameters::write(DataStream& ds) const {
  auto fields = ds << seed << day_length << nearby_planet << nearby_moons << horizon_images << horizon_clouds
      << sky_type << sky_coloring << space_level << surface_level << sun_type;
  if (!fields) return std::unexpected(std::move(fields.error()));
  if (ds.stream_compatibility_version() >= 3) {
    auto settings_result = ds << settings;
    if (!settings_result) return std::unexpected(std::move(settings_result.error()));
  }
  return {};
}

void SkyParameters::read_visitable_parameters(std::shared_ptr<VisitableWorldParameters const> visitable_parameters) {
  if (auto terrestrial_parameters = as<TerrestrialWorldParameters>(visitable_parameters)) {
    day_length = terrestrial_parameters->dayLength;
    if (terrestrial_parameters->airless) {
      sky_type = SkyType::Atmosphereless;
      horizon_clouds = false;
    } else {
      sky_type = SkyType::Atmospheric;
      horizon_clouds = true;
    }
    sky_coloring.set_left(terrestrial_parameters->skyColoring);
    space_level = terrestrial_parameters->spaceLayer.layerMinHeight;
    surface_level = terrestrial_parameters->atmosphereLayer.layerMinHeight;
  } else {
    sky_type = SkyType::Barren;
    horizon_clouds = false;

    if (auto asteroids_parameters = as<AsteroidsWorldParameters>(visitable_parameters)) {
      sky_coloring.set_right(asteroids_parameters->ambientLightLevel);
    } else if (auto floating_dungeon_parameters = as<FloatingDungeonWorldParameters>(visitable_parameters)) {
      sky_coloring.set_right(floating_dungeon_parameters->ambientLightLevel);
    } else {
      sky_coloring.set_right(Color::palette_black);
    }
  }
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds, SkyParameters& sky) {
  auto result = sky.read(ds);
  if (!result) return std::unexpected(std::move(result.error()));
  return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& ds, SkyParameters const& sky) {
  auto result = sky.write(ds);
  if (!result) return std::unexpected(std::move(result.error()));
  return std::ref(ds);
}

}
