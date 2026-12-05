import std;
import star.celestial_coordinate;
import star.format;
import star.json;
import star.json_extra;
import star.list;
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
            return OrbitTarget(std::move(*uuid));
        }
        auto coordinate = CelestialCoordinate::create(json);
        if (!coordinate)
            return std::unexpected(std::move(coordinate.error()));
        return OrbitTarget(std::move(*coordinate));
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

}  // namespace

template <universe_bookmark_target T>
std::expected<Bookmark<T>, StarException> Bookmark<T>::from_json(Json const& json) {
    auto targetJson = json.get("target");
    if (!targetJson)
        return std::unexpected(std::move(targetJson.error()));
    auto target = bookmark_target_from_json<T>(*targetJson);
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto targetName = json.get_string("targetName");
    if (!targetName)
        return std::unexpected(std::move(targetName.error()));
    auto bookmarkName = json.get_string("bookmarkName");
    if (!bookmarkName)
        return std::unexpected(std::move(bookmarkName.error()));
    auto icon = json.get_string("icon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    return Bookmark{std::move(*target), std::move(*targetName), std::move(*bookmarkName),
                    std::move(*icon)};
}

template <universe_bookmark_target T>
std::expected<Json, StarException> Bookmark<T>::to_json() const {
    auto storedTarget = bookmark_target_to_json(target);
    if (!storedTarget)
        return std::unexpected(std::move(storedTarget.error()));
    return JsonObject{{"target", std::move(*storedTarget)},
                      {"targetName", targetName},
                      {"bookmarkName", bookmarkName},
                      {"icon", icon}};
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
        result.universeMaps_.set(std::move(*uuid), std::move(*map));
    }
    return result;
}

std::expected<Json, StarException> PlayerUniverseMap::to_json() const {
    JsonObject json;
    for (auto const& [uuid, universe] : universeMaps_) {
        auto map = universe.to_json();
        if (!map)
            return std::unexpected(std::move(map.error()));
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
        auto removed = remove_teleport_bookmark({{warp.world, warp.target}, {}, {}, {}});
        if (!removed)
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
        system.mappedPlanets.add(std::move(*planet));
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
    serverUuid_ = std::move(serverUuid);
    if (serverUuid_)
        universeMaps_.try_emplace(*serverUuid_);
}

std::expected<PlayerUniverseMap::SystemMap, StarException>
PlayerUniverseMap::SystemMap::from_json(Json const& json) {
    SystemMap map;
    auto planets = json.get("mappedPlanets").and_then(&Json::array_ptr);
    if (!planets)
        return std::unexpected(std::move(planets.error()));
    for (auto const& value : **planets) {
        auto coordinate = CelestialCoordinate::create(value);
        if (!coordinate)
            return std::unexpected(std::move(coordinate.error()));
        map.mappedPlanets.add(std::move(*coordinate));
    }
    auto objects = json.get("mappedObjects").and_then(&Json::object_ptr);
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    for (auto const& [key, value] : **objects) {
        auto typeName = value.get_string("typeName");
        if (!typeName)
            return std::unexpected(std::move(typeName.error()));
        auto orbitJson = value.get("orbit");
        if (!orbitJson)
            return std::unexpected(std::move(orbitJson.error()));
        auto orbit = json_to_optional<CelestialOrbit>(*orbitJson, CelestialOrbit::from_json);
        if (!orbit)
            return std::unexpected(std::move(orbit.error()));
        std::shared_ptr<JsonObject const> parameters;
        auto parameterJson = value.find("parameters");
        if (!parameterJson)
            return std::unexpected(std::move(parameterJson.error()));
        if (*parameterJson && !(*parameterJson)->get().is_null()) {
            auto shared = (*parameterJson)->get().object_ptr();
            if (!shared)
                return std::unexpected(std::move(shared.error()));
            parameters = std::move(*shared);
        }
        auto uuid = Uuid::from_hex(key.utf8());
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        map.mappedObjects.set(std::move(*uuid),
                              MappedObject{std::move(*typeName), std::move(*orbit),
                                           std::move(parameters)});
    }
    auto bookmarks = json.get("bookmarks").and_then(&Json::array_ptr);
    if (!bookmarks)
        return std::unexpected(std::move(bookmarks.error()));
    for (auto const& value : **bookmarks) {
        auto bookmark = OrbitBookmark::from_json(value);
        if (!bookmark)
            return std::unexpected(std::move(bookmark.error()));
        map.bookmarks.add(std::move(*bookmark));
    }
    return map;
}

Json PlayerUniverseMap::SystemMap::mapped_objects_json() const {
    JsonObject objects;
    static Json const emptyParameters = JsonObject{};
    for (auto const& [uuid, object] : mappedObjects) {
        Json orbit = object.orbit ? object.orbit->to_json() : Json();
        objects.set(uuid.hex(),
                    JsonObject{{"typeName", object.typeName},
                               {"orbit", std::move(orbit)},
                               {"parameters",
                                object.parameters ? Json(*object.parameters) : emptyParameters}});
    }
    return objects;
}

std::expected<Json, StarException> PlayerUniverseMap::SystemMap::to_json() const {
    JsonArray planets;
    planets.reserve(mappedPlanets.size());
    for (auto const& planet : mappedPlanets)
        planets.push_back(planet.to_json());
    auto objects = mapped_objects_json();
    auto storedBookmarks = bookmark_array(bookmarks);
    if (!storedBookmarks)
        return std::unexpected(std::move(storedBookmarks.error()));
    return JsonObject{{"mappedPlanets", std::move(planets)},
                      {"mappedObjects", std::move(objects)},
                      {"bookmarks", std::move(*storedBookmarks)}};
}

std::expected<PlayerUniverseMap::UniverseMap, StarException>
PlayerUniverseMap::UniverseMap::from_json(Json const& json) {
    UniverseMap map;
    auto systems = json.get("systems").and_then(&Json::array_ptr);
    if (!systems)
        return std::unexpected(std::move(systems.error()));
    for (auto const& value : **systems) {
        auto locationJson = value.get(0);
        if (!locationJson)
            return std::unexpected(std::move(locationJson.error()));
        auto location = json_to_vec3i(*locationJson);
        if (!location)
            return std::unexpected(std::move(location.error()));
        auto systemJson = value.get(1);
        if (!systemJson)
            return std::unexpected(std::move(systemJson.error()));
        auto system = SystemMap::from_json(*systemJson);
        if (!system)
            return std::unexpected(std::move(system.error()));
        map.systems.set(*location, std::move(*system));
    }
    auto bookmarks = json.get("teleportBookmarks").and_then(&Json::array_ptr);
    if (!bookmarks)
        return std::unexpected(std::move(bookmarks.error()));
    for (auto const& value : **bookmarks) {
        auto bookmark = TeleportBookmark::from_json(value);
        if (!bookmark)
            return std::unexpected(std::move(bookmark.error()));
        map.teleportBookmarks.add(std::move(*bookmark));
    }
    return map;
}

std::expected<Json, StarException> PlayerUniverseMap::UniverseMap::to_json() const {
    JsonArray storedSystems;
    storedSystems.reserve(systems.size());
    for (auto const& [location, value] : systems) {
        auto system = value.to_json();
        if (!system)
            return std::unexpected(std::move(system.error()));
        storedSystems.push_back(JsonArray{json_from_vec3i(location), std::move(*system)});
    }
    auto bookmarks = bookmark_array(teleportBookmarks);
    if (!bookmarks)
        return std::unexpected(std::move(bookmarks.error()));
    return JsonObject{{"systems", std::move(storedSystems)},
                      {"teleportBookmarks", std::move(*bookmarks)}};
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
