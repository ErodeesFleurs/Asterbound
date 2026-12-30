import star.json;
import star.json_schema;
import star.json_extra;
import star.map;
import star.data_stream_extra;
import star.interpolation;
import star.ordered_map;
import star.vector;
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
import star.casting;
import star.strong_typedef;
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
import star.celestial_types;
import star.uuid;
import star.warping;
import star.sky_parameters;
import star.system_world;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.system_world_server;
import star.name_generator;

import star.celestial_database;

import star.data_stream_devices;

import star.net_compatibility;
import star.byte_array;
import star.static_random;
import star.math_common;
namespace Star {

namespace {
constexpr auto ORBIT_SCHEMA =
    json_schema(json_fields::required("target", &CelestialOrbit::target,
                                      json_fields::converted(CelestialCoordinate::create,
                                                             &CelestialCoordinate::to_json)),
                json_fields::required("direction", &CelestialOrbit::direction,
                                      json_fields::converted(
                                          [](Json const& value) {
                                              return value.as<std::int64_t>().transform(
                                                  [](auto direction) {
                                                      return static_cast<int>(direction);
                                                  });
                                          },
                                          [](int direction) { return Json(direction); })),
                json_fields::required("enterTime", &CelestialOrbit::enterTime),
                json_fields::required("enterPosition", &CelestialOrbit::enterPosition,
                                      json_fields::converted(&Json::as<Vec2F>, json_from_vec2f)));
}  // namespace

std::expected<CelestialOrbit, StarException> CelestialOrbit::from_json(Json const& json) {
    CelestialOrbit result;
    if (auto read = ORBIT_SCHEMA.read_into(json, result); !read)
        return std::unexpected(std::move(read.error()));
    return result;
}

Json CelestialOrbit::to_json() const {
    return ORBIT_SCHEMA.encode_infallible(*this);
}

std::expected<void, StarException> CelestialOrbit::write(DataStream& ds) const {
    if (auto written = ds.write(target); !written)
        return written;
    if (auto written = ds.write(direction); !written)
        return written;
    if (auto written = ds.write(enterTime); !written)
        return written;
    return ds.write(enterPosition);
}

std::expected<void, StarException> CelestialOrbit::read(DataStream& ds) {
    if (auto read = ds.read(target); !read)
        return read;
    if (auto read = ds.read(direction); !read)
        return read;
    if (auto read = ds.read(enterTime); !read)
        return read;
    return ds.read(enterPosition);
}

bool CelestialOrbit::operator==(CelestialOrbit const& rhs) const {
    return target == rhs.target && direction == rhs.direction && enterTime == rhs.enterTime &&
           enterPosition == rhs.enterPosition;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            CelestialOrbit& orbit) {
    if (auto result = orbit.read(ds); !result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, CelestialOrbit const& orbit) {
    if (auto result = orbit.write(ds); !result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<SystemLocation, StarException> json_to_system_location(Json const& json) {
    auto array = json.opt<JsonArray>();
    if (!array)
        return std::unexpected(std::move(array.error()));
    if (!*array)
        return SystemLocation{};
    Json location(**array);
    auto first = location.get(0);
    if (!first)
        return std::unexpected(std::move(first.error()));
    if (first->type() == Json::Type::String) {
        auto type = first->as<String>();
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (*type == "coordinate" || *type == "orbit" || *type == "object") {
            auto value = location.get(1);
            if (!value)
                return std::unexpected(std::move(value.error()));
            if (*type == "coordinate") {
                auto coordinate = CelestialCoordinate::create(*value);
                if (!coordinate)
                    return std::unexpected(std::move(coordinate.error()));
                return SystemLocation(*coordinate);
            } else if (*type == "orbit") {
                auto orbit = CelestialOrbit::from_json(*value);
                if (!orbit)
                    return std::unexpected(std::move(orbit.error()));
                return SystemLocation(*orbit);
            }
            auto uuidString = value->as<String>();
            if (!uuidString)
                return std::unexpected(std::move(uuidString.error()));
            auto uuid = Uuid::from_hex((*uuidString).utf8());
            if (!uuid)
                return std::unexpected(std::move(uuid.error()));
            return SystemLocation(*uuid);
        }
    } else {
        auto position = location.opt<Vec2F>();
        if (!position)
            return std::unexpected(std::move(position.error()));
        if (*position)
            return SystemLocation(**position);
    }
    return SystemLocation{};
}

Json json_from_system_location(SystemLocation const& location) {
    if (std::holds_alternative<CelestialCoordinate>(location))
        return JsonArray{"coordinate", std::get<CelestialCoordinate>(location).to_json()};
    else if (std::holds_alternative<CelestialOrbit>(location))
        return JsonArray{"orbit", std::get<CelestialOrbit>(location).to_json()};
    else if (std::holds_alternative<Uuid>(location))
        return JsonArray{"object", std::get<Uuid>(location).hex()};
    else if (std::holds_alternative<Vec2F>(location))
        return json_from_vec2f(std::get<Vec2F>(location));
    else
        return {};
}

std::expected<SystemWorldConfig, StarException> SystemWorldConfig::from_json(Json const& json) {
    using C = SystemWorldConfig;
    using json_fields::read_required;
    constexpr auto SIZES =
        [](Json const& value) -> std::expected<Map<unsigned, float>, StarException> {
        auto entries = value.array_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        Map<unsigned, float> result;
        for (auto const& entry : entries->get()) {
            auto width = entry.get<std::uint64_t>(0);
            if (!width)
                return std::unexpected(std::move(width.error()));
            auto radius = entry.get<float>(1);
            if (!radius)
                return std::unexpected(std::move(radius.error()));
            result.set(static_cast<unsigned>(*width), *radius);
        }
        return result;
    };
    constexpr auto SCHEMA =
        json_read_schema(read_required("starGravitationalConstant", &C::starGravitationalConstant),
                         read_required("planetGravitationalConstant",
                                       &C::planetGravitationalConstant),
                         read_required("planetSizes", &C::planetSizes, SIZES),
                         read_required("emptyOrbitSize", &C::emptyOrbitSize),
                         read_required("unvisitablePlanetSize", &C::unvisitablePlanetSize),
                         read_required("floatingDungeonWorldSizes", &C::floatingDungeonWorldSizes),
                         read_required("starSize", &C::starSize),
                         read_required("planetaryOrbitPadding", &C::planetaryOrbitPadding),
                         read_required("satelliteOrbitPadding", &C::satelliteOrbitPadding),
                         read_required("arrivalRange", &C::arrivalRange),
                         read_required("objectSpawnPadding", &C::objectSpawnPadding),
                         read_required("clientObjectSpawnPadding", &C::clientObjectSpawnPadding),
                         read_required("objectSpawnInterval", &C::objectSpawnInterval),
                         read_required("objectSpawnCycle", &C::objectSpawnCycle),
                         read_required("minObjectOrbitTime", &C::minObjectOrbitTime),
                         read_required("asteroidBeamDistance", &C::asteroidBeamDistance),
                         read_required("emptySkyParameters", &C::emptySkyParameters,
                                       [](Json const& value) {
                                           return SkyParameters::create(value);
                                       }));
    SystemWorldConfig config;
    if (auto read = SCHEMA.read_into(json, config); !read)
        return std::unexpected(std::move(read.error()));
    return config;
}

SystemWorld::SystemWorld(Root& root, std::shared_ptr<Clock const> universeClock,
                         std::shared_ptr<CelestialDatabase> celestialDatabase)
    : root_(root),
      celestialDatabase(std::move(celestialDatabase)),
      universeClock_(std::move(universeClock)) {}

std::expected<void, StarException> SystemWorld::initialize() {
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto configJson = (*assets)->json("/systemworld.config");
    if (!configJson)
        return std::unexpected(std::move(configJson.error()));
    auto config = SystemWorldConfig::from_json(*configJson);
    if (!config)
        return std::unexpected(std::move(config.error()));
    config_ = std::move(*config);
    return {};
}

SystemWorldConfig const& SystemWorld::system_config() const {
    return config_;
}

double SystemWorld::time() const {
    return universeClock_->time();
}

Vec3I SystemWorld::location() const {
    return systemLocation;
}

std::expected<List<CelestialCoordinate>, StarException> SystemWorld::planets() const {
    return celestialDatabase->children(CelestialCoordinate(systemLocation));
}

std::expected<std::uint64_t, StarException>
SystemWorld::coordinate_seed(CelestialCoordinate const& coordinate, String const& seedMix) const {
    int satellite = 0;
    int planet = 0;
    if (coordinate.is_satellite_body()) {
        auto satelliteOrbit = coordinate.orbit_number();
        if (!satelliteOrbit)
            return std::unexpected(std::move(satelliteOrbit.error()));
        satellite = *satelliteOrbit;
        auto parent = coordinate.parent();
        if (!parent)
            return std::unexpected(std::move(parent.error()));
        auto parentOrbit = parent->orbit_number();
        if (!parentOrbit)
            return std::unexpected(std::move(parentOrbit.error()));
        planet = *parentOrbit;
    } else if (coordinate.is_planetary_body()) {
        auto orbit = coordinate.orbit_number();
        if (!orbit)
            return std::unexpected(std::move(orbit.error()));
        // Preserve the original planetary seed's boolean orbit component.
        planet = bool(*orbit);
    }
    return static_random_u64(coordinate.location()[0], coordinate.location()[1],
                             coordinate.location()[2], planet, satellite, seedMix);
}

std::expected<float, StarException>
SystemWorld::planet_orbit_distance(CelestialCoordinate const& coordinate) const {
    auto seed = coordinate_seed(coordinate, "PlanetOrbitDistance");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    RandomSource random(*seed);
    if (coordinate.is_system() || coordinate.is_null())
        return 0;
    auto parent = coordinate.parent();
    if (!parent)
        return std::unexpected(std::move(parent.error()));
    auto parentSize = planet_size(*parent);
    if (!parentSize)
        return parentSize;
    float distance = *parentSize / 2.0;
    auto orbit = coordinate.orbit_number();
    if (!orbit)
        return std::unexpected(std::move(orbit.error()));
    for (int i = 0; i < *orbit; ++i) {
        if (i > 0 && i < *orbit) {
            auto child = parent->child(i);
            if (!child)
                return std::unexpected(std::move(child.error()));
            auto size = cluster_size(*child);
            if (!size)
                return size;
            distance += *size;
        }
        if (coordinate.is_planetary_body()) {
            auto padding = random.uniform_float(config_.planetaryOrbitPadding[0],
                                                config_.planetaryOrbitPadding[1]);
            if (!padding)
                return padding;
            distance += *padding;
        } else if (coordinate.is_satellite_body()) {
            auto padding = random.uniform_float(config_.satelliteOrbitPadding[0],
                                                config_.satelliteOrbitPadding[1]);
            if (!padding)
                return padding;
            distance += *padding;
        }
    }
    auto size = cluster_size(coordinate);
    if (!size)
        return size;
    return distance + *size / 2.0;
}

float SystemWorld::orbit_interval(float distance, bool isMoon) const {
    float gravityConstant =
        isMoon ? config_.planetGravitationalConstant : config_.starGravitationalConstant;
    float speed = std::sqrt(gravityConstant / distance);
    double const interval = (distance * 2 * std::numbers::pi) / speed;
    if (!is_finite(interval) || interval <= 0 || interval > std::numeric_limits<float>::max())
        return 0.0f;
    return static_cast<float>(interval);
}

std::expected<Vec2F, StarException> SystemWorld::orbit_position(CelestialOrbit const& orbit) const {
    Vec2F targetPosition(0, 0);
    if (orbit.target.is_planetary_body() || orbit.target.is_satellite_body()) {
        auto position = planet_position(orbit.target);
        if (!position)
            return position;
        targetPosition = *position;
    }
    float distance = orbit.enterPosition.magnitude();
    float interval = orbit_interval(distance, false);
    double const elapsed = time() - orbit.enterTime;
    if (interval <= 0 || !is_finite(elapsed))
        return std::unexpected(StarException("Invalid orbit interval or elapsed time"));
    float const timeOffset = static_cast<float>(std::fmod(elapsed, interval) / interval);
    float const angle = static_cast<float>((orbit.enterPosition * -1).angle() +
                                           static_cast<float>(orbit.direction) * timeOffset *
                                               (std::numbers::pi * 2));
    return targetPosition + Vec2F::with_angle(angle, distance);
}

std::expected<float, StarException>
SystemWorld::cluster_size(CelestialCoordinate const& coordinate) const {
    if (coordinate.is_planetary_body()) {
        auto parent = coordinate.parent();
        if (!parent)
            return std::unexpected(std::move(parent.error()));
        auto orbits = celestialDatabase->child_orbits(*parent);
        if (!orbits)
            return std::unexpected(std::move(orbits.error()));
        auto orbit = coordinate.orbit_number();
        if (!orbit)
            return std::unexpected(std::move(orbit.error()));
        if (orbits->contains(*orbit)) {
            auto childOrbits = celestialDatabase->child_orbits(coordinate);
            if (!childOrbits)
                return std::unexpected(std::move(childOrbits.error()));
            auto outerOrbit = std::ranges::max_element(*childOrbits);
            if (outerOrbit != childOrbits->end()) {
                auto outer = coordinate.child(*outerOrbit);
                if (!outer)
                    return std::unexpected(std::move(outer.error()));
                auto distance = planet_orbit_distance(*outer);
                if (!distance)
                    return distance;
                auto size = planet_size(*outer);
                if (!size)
                    return size;
                return *distance * 2 + *size;
            }
        }
    }
    return planet_size(coordinate);
}

std::expected<float, StarException>
SystemWorld::planet_size(CelestialCoordinate const& coordinate) const {
    if (coordinate.is_null())
        return 0;
    if (coordinate.is_system())
        return config_.starSize;
    auto parent = coordinate.parent();
    if (!parent)
        return std::unexpected(std::move(parent.error()));
    auto orbits = celestialDatabase->child_orbits(*parent);
    if (!orbits)
        return std::unexpected(std::move(orbits.error()));
    auto orbit = coordinate.orbit_number();
    if (!orbit)
        return std::unexpected(std::move(orbit.error()));
    if (!orbits->contains(*orbit))
        return config_.emptyOrbitSize;
    auto parameters = celestialDatabase->parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (*parameters) {
        if (auto visitable = (**parameters).visitable_parameters()) {
            if (is<FloatingDungeonWorldParameters>(visitable))
                if (auto size = config_.floatingDungeonWorldSizes.maybe(visitable->typeName))
                    return *size;
            float size = 0;
            for (auto const& entry : config_.planetSizes) {
                if (visitable->worldSize[0] < entry.first)
                    break;
                size = entry.second;
            }
            return size;
        }
    }
    return config_.unvisitablePlanetSize;
}

std::expected<Vec2F, StarException>
SystemWorld::planet_position(CelestialCoordinate const& coordinate) const {
    if (coordinate.is_null() || coordinate.is_system())
        return Vec2F(0, 0);
    auto seed = coordinate_seed(coordinate, "PlanetSystemPosition");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    RandomSource random(*seed);
    auto parent = coordinate.parent();
    if (!parent)
        return std::unexpected(std::move(parent.error()));
    auto parentPosition = planet_position(*parent);
    if (!parentPosition)
        return parentPosition;
    auto distance = planet_orbit_distance(coordinate);
    if (!distance)
        return std::unexpected(std::move(distance.error()));
    float interval = orbit_interval(*distance, coordinate.is_satellite_body());
    double start = random.uniform_float();
    double const epoch = universeClock_->time();
    if (interval <= 0 || !is_finite(epoch))
        return std::unexpected(StarException("Invalid planet orbit interval or epoch"));
    double offset = std::fmod(epoch, interval) / interval;
    int direction = random.uniform_float() > 0.5 ? 1 : -1;
    float angle = static_cast<float>((start + direction * offset) * (std::numbers::pi * 2));
    return *parentPosition + Vec2F(std::cos(angle), std::sin(angle)) * *distance;
}

std::expected<SystemObjectConfig, StarException>
SystemWorld::system_object_config(String const& name, Uuid const&) const {
    auto config = system_object_type_config(root(), name);
    if (!config)
        return std::unexpected(std::move(config.error()));
    struct Ranges {
        Vec2F orbit;
        Vec2F lifetime;
    } ranges;
    using C = SystemObjectConfig;
    using json_fields::read_required;
    constexpr auto RANGE_SCHEMA = json_read_schema(read_required("orbitRange", &Ranges::orbit),
                                                   read_required("lifeTime", &Ranges::lifetime));
    if (auto read = RANGE_SCHEMA.read_into(*config, ranges); !read)
        return std::unexpected(std::move(read.error()));
    SystemObjectConfig object;
    object.name = name;
    constexpr auto MOTION =
        json_read_schema(read_required("moving", &C::moving), read_required("speed", &C::speed));
    if (auto read = MOTION.read_into(*config, object); !read)
        return std::unexpected(std::move(read.error()));
    auto orbitDistance = root().random().uniform_float(ranges.orbit[0], ranges.orbit[1]);
    if (!orbitDistance)
        return std::unexpected(std::move(orbitDistance.error()));
    object.orbitDistance = *orbitDistance;
    auto lifeTime = root().random().uniform_float(ranges.lifetime[0], ranges.lifetime[1]);
    if (!lifeTime)
        return std::unexpected(std::move(lifeTime.error()));
    object.lifeTime = *lifeTime;
    constexpr auto DETAILS =
        json_read_schema(json_fields::read_defaulted("permanent", &C::permanent, false),
                         read_required("warpAction", &C::warpAction,
                                       [](Json const& value) {
                                           return value.string_ref().and_then([](auto text) {
                                               return parse_warp_action(text.get());
                                           });
                                       }),
                         json_fields::read_optional("threatLevel", &C::threatLevel),
                         read_required("skyParameters", &C::skyParameters,
                                       [](Json const& value) {
                                           return SkyParameters::create(value);
                                       }),
                         read_required("parameters", &C::parameters),
                         json_fields::read_if_present("generatedParameters",
                                                      &C::generatedParameters));
    if (auto read = DETAILS.read_into(*config, object); !read)
        return std::unexpected(std::move(read.error()));
    return object;
}

std::expected<Json, StarException> SystemWorld::system_object_type_config(Root& root,
                                                                          String const& name) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return (*assets)->json(Star::format("/system_objects.config:{}", name));
}

std::expected<std::optional<Vec2F>, StarException>
SystemWorld::system_location_position(SystemLocation const& location) const {
    if (std::holds_alternative<CelestialCoordinate>(location)) {
        auto position = planet_position(std::get<CelestialCoordinate>(location));
        if (!position)
            return std::unexpected(std::move(position.error()));
        return std::optional<Vec2F>(*position);
    } else if (std::holds_alternative<CelestialOrbit>(location)) {
        auto position = orbit_position(std::get<CelestialOrbit>(location));
        if (!position)
            return std::unexpected(std::move(position.error()));
        return std::optional<Vec2F>(*position);
    } else if (std::holds_alternative<Uuid>(location)) {
        if (auto object = get_object(std::get<Uuid>(location)))
            return std::optional<Vec2F>(object->position());
    } else if (std::holds_alternative<Vec2F>(location)) {
        return std::optional<Vec2F>(std::get<Vec2F>(location));
    }
    return std::optional<Vec2F>{};
}

Vec2F SystemWorld::random_arrival_position() const {
    RandomSource rand(this->root().random().next_u64());
    float range = config_.arrivalRange[0] +
                  (rand.uniform_float() * (config_.arrivalRange[1] - config_.arrivalRange[0]));
    float angle = rand.uniform_float() * std::numbers::pi * 2;
    return Vec2F::with_angle(angle, range);
}

std::expected<std::optional<WarpAction>, StarException>
SystemWorld::object_warp_action(Uuid const& uuid) const {
    auto object = get_object(uuid);
    if (!object)
        return std::optional<WarpAction>{};
    WarpAction warpAction = object->warp_action();
    if (std::holds_alternative<WarpToWorld>(warpAction)) {
        auto& warpToWorld = std::get<WarpToWorld>(warpAction);
        if (std::holds_alternative<InstanceWorldId>(warpToWorld.world)) {
            auto& instanceWorldId = std::get<InstanceWorldId>(warpToWorld.world);
            instanceWorldId.uuid = object->uuid();
            auto parameters = celestialDatabase->parameters(CelestialCoordinate(systemLocation));
            if (!parameters)
                return std::unexpected(std::move(parameters.error()));
            if (!*parameters)
                return std::optional<WarpAction>{};
            auto threatData = (**parameters).get_parameter("spaceThreatLevel");
            if (!threatData)
                return std::unexpected(std::move(threatData.error()));
            auto threat = threatData->opt<float>();
            if (!threat)
                return std::unexpected(std::move(threat.error()));
            auto objectThreat = object->threat_level();
            instanceWorldId.level = objectThreat ? objectThreat : *threat;
        }
    }
    return std::optional<WarpAction>(std::move(warpAction));
}

SystemObject::SystemObject(ConstructionKey, Root& root, SystemObjectConfig&& config,
                           Uuid const& uuid, Vec2F const& position, double spawnTime,
                           JsonObject&& parameters)
    : root_(root),
      config_(std::move(config)),
      uuid_(uuid),
      spawnTime_(spawnTime),
      parameters_(std::move(parameters)) {
    set_position_(position);
}

std::expected<std::shared_ptr<SystemObject>, StarException>
SystemObject::create(Root& root, SystemObjectConfig config, Uuid uuid, Vec2F const& position,
                     JsonObject parameters) {
    auto object = std::make_shared<SystemObject>(ConstructionKey{}, root, std::move(config), uuid,
                                                 position, 0.0, std::move(parameters));
    if (auto initialized = object->init_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return object;
}

std::expected<std::shared_ptr<SystemObject>, StarException>
SystemObject::create(Root& root, SystemObjectConfig config, Uuid uuid, Vec2F const& position,
                     double spawnTime, JsonObject parameters) {
    auto object = std::make_shared<SystemObject>(ConstructionKey{}, root, std::move(config), uuid,
                                                 position, spawnTime, std::move(parameters));
    for (auto const& entry : object->config_.generatedParameters) {
        if (!object->parameters_.contains(entry.first)) {
            auto generator = root.content().get<PatternedNameGenerator>();
            if (!generator)
                return std::unexpected(std::move(generator.error()));
            auto name = (*generator)->generate_name(entry.second);
            if (!name)
                return std::unexpected(std::move(name.error()));
            object->parameters_[entry.first] = std::move(*name);
        }
    }
    if (auto initialized = object->init_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return object;
}

std::expected<std::shared_ptr<SystemObject>, StarException>
SystemObject::create(Root& root, SystemWorld& system, Json const& diskStore) {
    // Preserve the old disk-load constructor's random identity draw order.
    auto object = std::make_shared<SystemObject>(ConstructionKey{}, root, SystemObjectConfig{},
                                                 Uuid(root.random()), Vec2F{}, 0.0, JsonObject{});
    struct Identity {
        Uuid uuid = Uuid::nil();
        String name;
    } identity;
    constexpr auto HEADER =
        json_read_schema(json_fields::read_required("uuid", &Identity::uuid,
                                                    [](Json const& value) {
                                                        return value.string_ref().and_then(
                                                            [](auto text) {
                                                                return Uuid::from_hex(
                                                                    text.get().utf8());
                                                            });
                                                    }),
                         json_fields::read_required("name", &Identity::name));
    if (auto read = HEADER.read_into(diskStore, identity); !read)
        return std::unexpected(std::move(read.error()));
    object->uuid_ = identity.uuid;
    auto config = system.system_object_config(identity.name, object->uuid_);
    if (!config)
        return std::unexpected(std::move(config.error()));
    object->config_ = std::move(*config);

    struct State {
        JsonObject parameters;
        std::optional<CelestialOrbit> orbit;
        double spawnTime;
        Vec2F position;
    } state;
    constexpr auto BODY =
        json_read_schema(json_fields::read_defaulted("parameters", &State::parameters),
                         json_fields::read_required("orbit", &State::orbit,
                                                    [](Json const& value) {
                                                        return json_to_optional<
                                                            CelestialOrbit>(value, CelestialOrbit::
                                                                                       from_json);
                                                    }),
                         json_fields::read_required("spawnTime", &State::spawnTime),
                         json_fields::read_required("position", &State::position));
    if (auto read = BODY.read_into(diskStore, state); !read)
        return std::unexpected(std::move(read.error()));
    object->parameters_ = std::move(state.parameters);
    object->orbit_.set(state.orbit);
    object->spawnTime_ = state.spawnTime;
    object->set_position_(state.position);
    if (auto initialized = object->init_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return object;
}

std::expected<void, StarException> SystemObject::init_() {
    shouldDestroy_ = false;
    xPosition_.set_interpolator(lerp<float, float>);
    yPosition_.set_interpolator(lerp<float, float>);
    return netGroup_.add_net_elements({xPosition_, yPosition_, orbit_});
}

Uuid SystemObject::uuid() const {
    return uuid_;
}

String SystemObject::name() const {
    return config_.name;
}

bool SystemObject::permanent() const {
    return config_.permanent;
}

Vec2F SystemObject::position() const {
    return Vec2F(xPosition_.get(), yPosition_.get());
}

WarpAction SystemObject::warp_action() const {
    return config_.warpAction;
}

std::optional<float> SystemObject::threat_level() const {
    return config_.threatLevel;
}

SkyParameters SystemObject::sky_parameters() const {
    return config_.skyParameters;
}

std::expected<JsonObject, StarException> SystemObject::parameters() const {
    if (mappedParameters_)
        return *mappedParameters_;
    return json_merge_object(config_.parameters, parameters_);
}

std::expected<std::reference_wrapper<std::shared_ptr<JsonObject const> const>, StarException>
SystemObject::mapped_parameters_() {
    if (!mappedParameters_) {
        // Spawn overrides and generated parameters are finalized before publication;
        // the immutable merged value can outlive this object in the player's map.
        auto merged = json_merge(config_.parameters, parameters_).object_ptr();
        if (!merged)
            return std::unexpected(std::move(merged.error()));
        mappedParameters_ = std::move(*merged);
    }
    return std::cref(mappedParameters_);
}

bool SystemObject::should_destroy() const {
    return shouldDestroy_;
}

void SystemObject::enter_orbit(CelestialCoordinate const& target, Vec2F const& targetPosition,
                               double time) {
    int direction = this->get_root_().random().uniform_float() > 0.5 ? 1 : -1;  // random direction
    orbit_.set(CelestialOrbit{target, direction, time, targetPosition - position()});
    approach_.reset();
}

std::optional<CelestialCoordinate> SystemObject::orbit_target() const {
    if (orbit_.get())
        return orbit_.get()->target;
    else
        return {};
}

std::optional<CelestialOrbit> SystemObject::orbit() const {
    return orbit_.get();
}

std::expected<void, StarException> SystemObject::client_update(float dt) {
    return netGroup_.tick_net_interpolation(dt);
}

std::expected<void, StarException> SystemObject::server_update(SystemWorldServer& system,
                                                               float dt) {
    if (!config_.permanent && system.time() > spawnTime_ + config_.lifeTime)
        shouldDestroy_ = true;
    if (orbit_.get()) {
        auto position = system.orbit_position(*orbit_.get());
        if (!position)
            return std::unexpected(std::move(position.error()));
        set_position_(*position);
    } else if (config_.permanent || !config_.moving) {
        enter_orbit(CelestialCoordinate(system.location()), {0.0, 0.0}, system.time());
    } else if (approach_ && !approach_->is_null()) {
        if (system.has_ship_at_location(uuid_))
            return {};
        if (approach_->is_planetary_body()) {
            auto approach = system.planet_position(*approach_);
            if (!approach)
                return std::unexpected(std::move(approach.error()));
            auto toApproach = *approach - position();
            set_position_(position() + toApproach.normalized() * config_.speed * dt);
            auto size = system.planet_size(*approach_);
            if (!size)
                return std::unexpected(std::move(size.error()));
            if ((*approach - position()).magnitude() < *size + config_.orbitDistance)
                enter_orbit(*approach_, *approach, system.time());
        } else {
            enter_orbit(*approach_, {0.0, 0.0}, system.time());
        }
    } else {
        auto available = system.available_planets();
        if (!available)
            return std::unexpected(std::move(available.error()));
        if (!available->empty()) {
            auto selected = get_root_().random().sample_ref(*available);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            approach_ = selected->get();
        }
    }
    return {};
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
SystemObject::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> SystemObject::read_net_state(ByteArray const& data,
                                                                float interpolationTime,
                                                                NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<ByteArray, StarException> SystemObject::net_store() const {
    DataStreamBuffer ds;
    if (auto written = ds.write(uuid_); !written)
        return std::unexpected(std::move(written.error()));

    if (auto written = ds.write(config_.name); !written)
        return std::unexpected(std::move(written.error()));

    if (auto written = ds.write(position()); !written)
        return std::unexpected(std::move(written.error()));

    if (auto written = ds.write(parameters_); !written)
        return std::unexpected(std::move(written.error()));

    return ds.take_data();
}

std::expected<Json, StarException> SystemObject::disk_store() const {
    auto orbit = json_from_optional<CelestialOrbit>(orbit_.get(), [](CelestialOrbit const& o) {
        return o.to_json();
    });
    if (!orbit)
        return orbit;
    return JsonObject{{"uuid", uuid_.hex()},
                      {"name", config_.name},
                      {"orbit", std::move(*orbit)},
                      {"spawnTime", spawnTime_},
                      {"position", json_from_vec2f(position())},
                      {"parameters", parameters_}};
}

void SystemObject::set_position_(Vec2F const& position) {
    xPosition_.set(position[0]);
    yPosition_.set(position[1]);
}

SystemClientShip::SystemClientShip(ConstructionKey, Uuid const& uuid)
    : uuid_(uuid),
      departTimer_(0),
      speed_(0) {}

std::expected<std::shared_ptr<SystemClientShip>, StarException>
SystemClientShip::create(SystemWorld& system, Uuid uuid, float speed,
                         SystemLocation const& location) {
    auto ship = std::make_shared<SystemClientShip>(ConstructionKey{}, uuid);
    if (auto initialized = ship->initialize_(system, speed, location); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return ship;
}

std::expected<std::shared_ptr<SystemClientShip>, StarException>
SystemClientShip::create(SystemWorld& system, Uuid uuid, SystemLocation const& location) {
    return create(system, uuid, 0.0f, location);
}

std::expected<void, StarException> SystemClientShip::initialize_(SystemWorld& system, float speed,
                                                                 SystemLocation const& location) {
    systemLocation_.set(location);
    auto position = system.system_location_position(location);
    if (!position)
        return std::unexpected(std::move(position.error()));
    set_position_(position->value_or(Vec2F{}));
    auto assets = system.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    constexpr auto SHIP =
        json_read_schema(json_fields::read_required("orbitDistance",
                                                    &ClientShipConfig::orbitDistance),
                         json_fields::read_required("departTime", &ClientShipConfig::departTime),
                         json_fields::read_required("spaceDepartTime",
                                                    &ClientShipConfig::spaceDepartTime));
    if (auto read =
            (*assets)->read_json("/systemworld.config:clientShip",
                                 [&](Json const& input) { return SHIP.read_into(input, config_); });
        !read)
        return read;
    speed_ = speed;
    // Do not interpolate locations: stale identities can refer to removed objects.
    if (auto locationAdded = netGroup_.add_net_element(systemLocation_, false); !locationAdded)
        return locationAdded;
    if (auto added = netGroup_.add_net_elements({destination_, xPosition_, yPosition_}); !added)
        return added;
    if (auto enabled = netGroup_.enable_net_interpolation(); !enabled)
        return enabled;
    xPosition_.set_interpolator(lerp<float, float>);
    yPosition_.set_interpolator(lerp<float, float>);
    return {};
}

Uuid SystemClientShip::uuid() const {
    return uuid_;
}

Vec2F SystemClientShip::position() const {
    return {xPosition_.get(), yPosition_.get()};
}

SystemLocation SystemClientShip::system_location() const {
    return systemLocation_.get();
}

SystemLocation SystemClientShip::destination() const {
    return destination_.get();
}

void SystemClientShip::set_destination(SystemLocation const& destination) {
    auto location = systemLocation_.get();
    if (std::holds_alternative<CelestialCoordinate>(location) ||
        std::holds_alternative<Uuid>(location))
        departTimer_ = config_.departTime;
    else if (std::holds_alternative<std::monostate>(destination_.get()))
        departTimer_ = config_.spaceDepartTime;
    destination_.set(destination);
    systemLocation_.set({});
}

void SystemClientShip::set_speed(float speed) {
    speed_ = speed;
}

bool SystemClientShip::flying() const {
    return std::holds_alternative<std::monostate>(systemLocation_.get());
}

std::expected<void, StarException> SystemClientShip::client_update(float dt) {
    return netGroup_.tick_net_interpolation(dt);
}

std::expected<void, StarException> SystemClientShip::server_update(SystemWorld& system, float dt) {
    auto nearPlanetOrbit =
        [this, &system](
            CelestialCoordinate const& planet) -> std::expected<CelestialOrbit, StarException> {
        auto position = system.planet_position(planet);
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto size = system.planet_size(planet);
        if (!size)
            return std::unexpected(std::move(size.error()));
        Vec2F toShip = *position - this->position();
        return CelestialOrbit{planet, 1, system.time(),
                              Vec2F::with_angle(toShip.angle(),
                                                *size / 2.0 + config_.orbitDistance)};
    };
    if (std::holds_alternative<CelestialCoordinate>(systemLocation_.get())) {
        auto const& coordinate = std::get<CelestialCoordinate>(systemLocation_.get());
        if (!orbit_ || orbit_->target != coordinate) {
            auto orbit = nearPlanetOrbit(coordinate);
            if (!orbit)
                return std::unexpected(std::move(orbit.error()));
            orbit_ = *orbit;
        }
    } else if (std::holds_alternative<std::monostate>(systemLocation_.get())) {
        departTimer_ = std::max(0.0f, departTimer_ - dt);
        if (departTimer_ > 0.0f)
            return {};
        if (std::holds_alternative<CelestialCoordinate>(destination_.get())) {
            auto const& coordinate = std::get<CelestialCoordinate>(destination_.get());
            if (!orbit_ || orbit_->target != coordinate) {
                auto orbit = nearPlanetOrbit(coordinate);
                if (!orbit)
                    return std::unexpected(std::move(orbit.error()));
                orbit_ = *orbit;
            }
        } else {
            orbit_.reset();
        }
        Vec2F pos = position();
        Vec2F destination;
        if (orbit_) {
            orbit_->enterTime = system.time();
            auto position = system.orbit_position(*orbit_);
            if (!position)
                return std::unexpected(std::move(position.error()));
            destination = *position;
        } else {
            auto position = system.system_location_position(destination_.get());
            if (!position)
                return std::unexpected(std::move(position.error()));
            destination = position->value_or(pos);
        }
        auto toTarget = destination - pos;
        pos += toTarget.normalized() * (speed_ * dt);
        if (destination == pos || (destination - pos).normalized() * toTarget.normalized() < 0) {
            systemLocation_.set(destination_.get());
            destination_.set({});
        } else {
            set_position_(pos);
            return {};
        }
    }
    auto position =
        system.system_location_position(orbit_ ? SystemLocation(*orbit_) : systemLocation_.get());
    if (!position)
        return std::unexpected(std::move(position.error()));
    if (!*position)
        return std::unexpected(StarException("System client ship location has no position"));
    set_position_(**position);
    return {};
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
SystemClientShip::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> SystemClientShip::read_net_state(ByteArray const& data,
                                                                    float interpolationTime,
                                                                    NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<ByteArray, StarException> SystemClientShip::net_store() const {
    DataStreamBuffer ds;
    if (auto written = ds.write(uuid_); !written)
        return std::unexpected(std::move(written.error()));

    if (auto written = ds.write(systemLocation_.get()); !written)
        return std::unexpected(std::move(written.error()));

    return ds.take_data();
}

void SystemClientShip::set_position_(Vec2F const& position) {
    xPosition_.set(position[0]);
    yPosition_.set(position[1]);
}

}  // namespace Star
