import std;
import star.celestial_coordinate;
import star.format;
import star.json;
import star.json_schema;
import star.json_extra;
import star.list;
import star.map;
import star.set;
import star.string;
import star.system_world;
import star.uuid;
import star.vector;
import star.warping;
import star.player_universe_map;

namespace Star {

namespace {

std::expected<Json, StarException> bookmark_target_to_json(OrbitTarget const& target) {
    if (std::holds_alternative<Uuid>(target))
        return Json(std::get<Uuid>(target).hex());
    return std::get<CelestialCoordinate>(target).to_json();
}

std::expected<Json, StarException> bookmark_target_to_json(TeleportTarget const& target) {
    auto world = print_world_id(target.first);
    if (!world)
        return std::unexpected(std::move(world.error()));
    return JsonArray{std::move(*world), spawn_target_to_json(target.second)};
}

template <universe_bookmark_target T>
std::expected<T, StarException> bookmark_target_from_json(Json const& json) {
    if constexpr (std::same_as<T, OrbitTarget>) {
        if (json.type() == Json::Type::String) {
            auto text = json.string_ptr();
            if (!text)
                return std::unexpected(std::move(text.error()));
            auto uuid = Uuid::from_hex((*text)->utf8());
            if (!uuid)
                return std::unexpected(std::move(uuid.error()));
            return OrbitTarget(*uuid);
        }
        auto coordinate = CelestialCoordinate::create(json);
        if (!coordinate)
            return std::unexpected(std::move(coordinate.error()));
        return OrbitTarget(*coordinate);
    } else {
        auto worldText = json.get(0).and_then(&Json::string_ptr);
        if (!worldText)
            return std::unexpected(std::move(worldText.error()));
        auto world = parse_world_id(**worldText);
        if (!world)
            return std::unexpected(std::move(world.error()));
        auto spawnJson = json.get(1);
        if (!spawnJson)
            return std::unexpected(std::move(spawnJson.error()));
        auto spawn = spawn_target_from_json(*spawnJson);
        if (!spawn)
            return std::unexpected(std::move(spawn.error()));
        return TeleportTarget(std::move(*world), std::move(*spawn));
    }
}

template <universe_bookmark_target T>
constexpr auto BOOKMARK_SCHEMA =
    json_schema(json_fields::required("target", &Bookmark<T>::target,
                                      json_fields::converted(bookmark_target_from_json<T>,
                                                             [](T const& target) {
                                                                 return bookmark_target_to_json(
                                                                     target);
                                                             })),
                json_fields::required("targetName", &Bookmark<T>::targetName),
                json_fields::required("bookmarkName", &Bookmark<T>::bookmarkName),
                json_fields::required("icon", &Bookmark<T>::icon));

template <universe_bookmark_target T>
std::expected<JsonArray, StarException> bookmark_array(Set<Bookmark<T>> const& bookmarks) {
    JsonArray result;
    result.reserve(bookmarks.size());
    for (auto const& bookmark : bookmarks) {
        auto stored = bookmark.to_json();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        result.push_back(std::move(*stored));
    }
    return result;
}

template <universe_bookmark_target T>
constexpr auto BOOKMARK_SET = json_fields::converted(
    [](Json const& value) { return json_to_set<Set<Bookmark<T>>>(value, Bookmark<T>::from_json); },
    bookmark_array<T>);

template <typename Object>
constexpr auto MAPPED_OBJECT_SCHEMA =
    json_schema(json_fields::required("typeName", &Object::typeName),
                json_fields::required("orbit", &Object::orbit,
                                      json_fields::converted(
                                          [](Json const& value) {
                                              return json_to_optional<
                                                  CelestialOrbit>(value, CelestialOrbit::from_json);
                                          },
                                          [](std::optional<CelestialOrbit> const& orbit) {
                                              return orbit ? orbit->to_json() : Json();
                                          })),
                json_fields::defaulted("parameters", &Object::parameters, nullptr,
                                       json_fields::converted(&Json::object_ptr,
                                                              [](std::shared_ptr<
                                                                  JsonObject const> const&
                                                                     parameters) {
                                                                  static Json const empty =
                                                                      JsonObject{};
                                                                  return parameters
                                                                             ? Json(*parameters)
                                                                             : empty;
                                                              })));

template <typename Object>
Json encode_objects(HashMap<Uuid, Object> const& objects) {
    JsonObject result;
    result.reserve(objects.size());
    for (auto const& [uuid, object] : objects)
        result.set(uuid.hex(), MAPPED_OBJECT_SCHEMA<Object>.encode_infallible(object));
    return result;
}

}  // namespace

template <universe_bookmark_target T>
std::expected<Bookmark<T>, StarException> Bookmark<T>::from_json(Json const& json) {
    Bookmark result;
    if (auto parsed = BOOKMARK_SCHEMA<T>.read_into(json, result); !parsed)
        return std::unexpected(std::move(parsed.error()));
    return result;
}

template <universe_bookmark_target T>
std::expected<Json, StarException> Bookmark<T>::to_json() const {
    return BOOKMARK_SCHEMA<T>.encode(*this);
}

template struct Bookmark<OrbitTarget>;
template struct Bookmark<TeleportTarget>;

std::expected<PlayerUniverseMap, StarException> PlayerUniverseMap::create(Json const& json) {
    PlayerUniverseMap result;
    if (json.is_null())
        return result;
    auto maps = json.object_ptr();
    if (!maps)
        return std::unexpected(std::move(maps.error()));
    for (auto const& [key, value] : **maps) {
        auto uuid = Uuid::from_hex(key.utf8());
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        auto map = UniverseMap::from_json(value);
        if (!map)
            return std::unexpected(std::move(map.error()));
        result.universeMaps_.set(*uuid, std::move(*map));
    }
    return result;
}

std::expected<Json, StarException> PlayerUniverseMap::to_json() const {
    JsonObject json;
    for (auto const& [uuid, universe] : universeMaps_) {
        auto map = universe.to_json();
        if (!map)
            return map;
        json.set(uuid.hex(), std::move(*map));
    }
    return json;
}

std::expected<List<std::pair<Vec3I, Json>>, StarException>
PlayerUniverseMap::orbit_bookmarks_json() const {
    List<std::pair<Vec3I, Json>> result;
    if (!serverUuid_)
        return result;
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    auto const& systems = map->get().systems;
    std::size_t count = 0;
    for (auto const& entry : systems)
        count += entry.second.bookmarks.size();
    result.reserve(count);
    for (auto const& [location, system] : systems) {
        for (auto const& bookmark : system.bookmarks) {
            auto json = bookmark.to_json();
            if (!json)
                return std::unexpected(std::move(json.error()));
            result.emplace_back(location, std::move(*json));
        }
    }
    return result;
}

std::expected<bool, StarException>
PlayerUniverseMap::add_orbit_bookmark(CelestialCoordinate const& system, OrbitBookmark bookmark) {
    if (system.is_null())
        return std::unexpected(StarException("Cannot add orbit bookmark to null system"));
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().systems[system.location()].bookmarks.add(std::move(bookmark));
}

std::expected<bool, StarException>
PlayerUniverseMap::remove_orbit_bookmark(CelestialCoordinate const& system,
                                         OrbitBookmark const& bookmark) {
    if (system.is_null())
        return std::unexpected(StarException("Cannot remove orbit bookmark from null system"));
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto entry = map->get().systems.find_ref(system.location()))
        return entry->get().bookmarks.remove(bookmark);
    return false;
}

std::expected<List<TeleportBookmark>, StarException> PlayerUniverseMap::teleport_bookmarks() const {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().teleportBookmarks.values();
}

std::expected<List<Json>, StarException> PlayerUniverseMap::teleport_bookmarks_json() const {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return bookmark_array(map->get().teleportBookmarks);
}

std::expected<bool, StarException>
PlayerUniverseMap::has_teleport_bookmark(TeleportBookmark const& bookmark) const {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().teleportBookmarks.contains(bookmark);
}

std::expected<bool, StarException>
PlayerUniverseMap::add_teleport_bookmark(TeleportBookmark bookmark) {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().teleportBookmarks.add(std::move(bookmark));
}

std::expected<bool, StarException>
PlayerUniverseMap::remove_teleport_bookmark(TeleportBookmark const& bookmark) {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().teleportBookmarks.remove(bookmark);
}

std::expected<void, StarException>
PlayerUniverseMap::invalidate_warp_action(WarpAction const& warpAction) {
    if (std::holds_alternative<WarpToWorld>(warpAction)) {
        auto const& warp = std::get<WarpToWorld>(warpAction);
        if (auto removed = remove_teleport_bookmark({{warp.world, warp.target}, {}, {}, {}});
            !removed)
            return std::unexpected(std::move(removed.error()));
    }
    return {};
}

std::expected<bool, StarException>
PlayerUniverseMap::has_world_bookmark(CelestialCoordinate const& world) const {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto system = map->get().systems.find_ref(world.location()))
        return system->get().bookmarks.contains(OrbitBookmark{world, {}, {}, {}});
    return false;
}

std::expected<List<Json>, StarException>
PlayerUniverseMap::system_bookmarks_json(CelestialCoordinate const& system) const {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto entry = map->get().systems.find_ref(system.location()))
        return bookmark_array(entry->get().bookmarks);
    return List<Json>();
}

std::expected<bool, StarException>
PlayerUniverseMap::is_mapped(CelestialCoordinate const& coordinate) const {
    if (coordinate.is_null())
        return false;
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto system = map->get().systems.find_ref(coordinate.location())) {
        if (coordinate.is_system())
            return true;
        auto planet = coordinate.planet();
        if (!planet)
            return std::unexpected(std::move(planet.error()));
        return system->get().mappedPlanets.contains(*planet);
    }
    return false;
}

std::expected<Json, StarException>
PlayerUniverseMap::mapped_objects_json(CelestialCoordinate const& system) const {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto entry = map->get().systems.find_ref(system.location()))
        return entry->get().mapped_objects_json();
    return JsonObject();
}

std::expected<void, StarException>
PlayerUniverseMap::add_mapped_coordinate(CelestialCoordinate const& coordinate) {
    if (coordinate.is_null())
        return {};
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    auto& system = map->get().systems[coordinate.location()];
    if (!coordinate.is_system()) {
        auto planet = coordinate.planet();
        if (!planet)
            return std::unexpected(std::move(planet.error()));
        system.mappedPlanets.add(*planet);
    }
    return {};
}

std::expected<void, StarException>
PlayerUniverseMap::add_mapped_object(CelestialCoordinate const& system, Uuid const& uuid,
                                     String const& typeName,
                                     std::optional<CelestialOrbit> const& orbit,
                                     std::shared_ptr<JsonObject const> const& parameters) {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    auto& objects = map->get().systems[system.location()].mappedObjects;
    auto [entry, inserted] = objects.try_emplace(uuid, typeName, orbit, parameters);
    if (!inserted) {
        auto& object = entry->second;
        if (object.typeName != typeName)
            object.typeName = typeName;
        if (object.orbit != orbit)
            object.orbit = orbit;
        if (object.parameters != parameters)
            object.parameters = parameters;
    }
    return {};
}

std::expected<void, StarException>
PlayerUniverseMap::remove_mapped_object(CelestialCoordinate const& system, Uuid const& uuid) {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto entry = map->get().systems.find_ref(system.location()))
        entry->get().mappedObjects.remove(uuid);
    return {};
}

void PlayerUniverseMap::set_server_uuid(std::optional<Uuid> serverUuid) {
    serverUuid_ = serverUuid;
    if (serverUuid_)
        universeMaps_.try_emplace(*serverUuid_);
}

constexpr auto PlayerUniverseMap::SystemMap::disk_schema() {
    using Objects = decltype(mappedObjects);
    constexpr auto DECODE_OBJECTS = [](Json const& json) -> std::expected<Objects, StarException> {
        auto entries = json.object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        Objects result;
        for (auto const& [key, value] : entries->get()) {
            MappedObject object;
            if (auto read = MAPPED_OBJECT_SCHEMA<MappedObject>.read_into(value, object); !read)
                return std::unexpected(std::move(read.error()));
            auto uuid = Uuid::from_hex(key.utf8());
            if (!uuid)
                return std::unexpected(std::move(uuid.error()));
            result.set(*uuid, std::move(object));
        }
        return result;
    };
    constexpr auto PLANETS = json_fields::converted(
        [](Json const& value) {
            return json_to_set<Set<CelestialCoordinate>>(value, CelestialCoordinate::create);
        },
        [](Set<CelestialCoordinate> const& values) {
            return json_from_set(values, &CelestialCoordinate::to_json);
        });
    return json_schema(json_fields::required("mappedPlanets", &SystemMap::mappedPlanets, PLANETS),
                       json_fields::required("mappedObjects", &SystemMap::mappedObjects,
                                             json_fields::converted(DECODE_OBJECTS,
                                                                    encode_objects<MappedObject>)),
                       json_fields::required("bookmarks", &SystemMap::bookmarks,
                                             BOOKMARK_SET<OrbitTarget>));
}

std::expected<PlayerUniverseMap::SystemMap, StarException>
PlayerUniverseMap::SystemMap::from_json(Json const& json) {
    SystemMap map;
    if (auto read = disk_schema().read_into(json, map); !read)
        return std::unexpected(std::move(read.error()));
    return map;
}

Json PlayerUniverseMap::SystemMap::mapped_objects_json() const {
    return encode_objects(mappedObjects);
}

std::expected<Json, StarException> PlayerUniverseMap::SystemMap::to_json() const {
    return disk_schema().encode(*this);
}

constexpr auto PlayerUniverseMap::UniverseMap::disk_schema() {
    using Systems = decltype(systems);
    constexpr auto DECODE = [](Json const& json) -> std::expected<Systems, StarException> {
        auto entries = json.array_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        Systems result;
        for (auto const& value : entries->get()) {
            auto location = value.get(0).and_then(&Json::as<Vec3I>);
            if (!location)
                return std::unexpected(std::move(location.error()));
            auto system = value.get(1).and_then(SystemMap::from_json);
            if (!system)
                return std::unexpected(std::move(system.error()));
            result.set(*location, std::move(*system));
        }
        return result;
    };
    constexpr auto ENCODE = [](Systems const& values) -> std::expected<Json, StarException> {
        JsonArray result;
        result.reserve(values.size());
        for (auto const& [location, value] : values) {
            auto system = value.to_json();
            if (!system)
                return system;
            result.push_back(JsonArray{json_from_vec3i(location), std::move(*system)});
        }
        return result;
    };
    return json_schema(json_fields::required("systems", &UniverseMap::systems,
                                             json_fields::converted(DECODE, ENCODE)),
                       json_fields::required("teleportBookmarks", &UniverseMap::teleportBookmarks,
                                             BOOKMARK_SET<TeleportTarget>));
}

std::expected<PlayerUniverseMap::UniverseMap, StarException>
PlayerUniverseMap::UniverseMap::from_json(Json const& json) {
    UniverseMap map;
    if (auto read = disk_schema().read_into(json, map); !read)
        return std::unexpected(std::move(read.error()));
    return map;
}

std::expected<Json, StarException> PlayerUniverseMap::UniverseMap::to_json() const {
    return disk_schema().encode(*this);
}

std::expected<std::reference_wrapper<PlayerUniverseMap::UniverseMap const>, StarException>
PlayerUniverseMap::universe_map_() const {
    if (!serverUuid_)
        return std::unexpected(StarException("Cannot get universe map of null server uuid"));
    return universeMaps_.get(*serverUuid_);
}

std::expected<std::reference_wrapper<PlayerUniverseMap::UniverseMap>, StarException>
PlayerUniverseMap::universe_map_() {
    if (!serverUuid_)
        return std::unexpected(StarException("Cannot get universe map of null server uuid"));
    return universeMaps_.get(*serverUuid_);
}

}  // namespace Star
