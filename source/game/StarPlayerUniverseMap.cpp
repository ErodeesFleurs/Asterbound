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
        auto world_text = json.get(0).and_then(&Json::string_ptr);
        if (!world_text)
            return std::unexpected(std::move(world_text.error()));
        auto world = parseWorldId(**world_text);
        if (!world)
            return std::unexpected(std::move(world.error()));
        auto spawn_json = json.get(1);
        if (!spawn_json)
            return std::unexpected(std::move(spawn_json.error()));
        auto spawn = spawn_target_from_json(*spawn_json);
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
    auto target_json = json.get("target");
    if (!target_json)
        return std::unexpected(std::move(target_json.error()));
    auto target = bookmark_target_from_json<T>(*target_json);
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto target_name = json.get_string("targetName");
    if (!target_name)
        return std::unexpected(std::move(target_name.error()));
    auto bookmark_name = json.get_string("bookmarkName");
    if (!bookmark_name)
        return std::unexpected(std::move(bookmark_name.error()));
    auto icon = json.get_string("icon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    return Bookmark{std::move(*target), std::move(*target_name), std::move(*bookmark_name),
                    std::move(*icon)};
}

template <universe_bookmark_target T>
std::expected<Json, StarException> Bookmark<T>::to_json() const {
    auto stored_target = bookmark_target_to_json(target);
    if (!stored_target)
        return std::unexpected(std::move(stored_target.error()));
    return JsonObject{{"target", std::move(*stored_target)},
                      {"targetName", target_name},
                      {"bookmarkName", bookmark_name},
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
        result.m_universe_maps.set(std::move(*uuid), std::move(*map));
    }
    return result;
}

std::expected<Json, StarException> PlayerUniverseMap::to_json() const {
    JsonObject json;
    for (auto const& [uuid, universe] : m_universe_maps) {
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
    if (!m_server_uuid)
        return result;
    auto map = universe_map();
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
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().systems[system.location()].bookmarks.add(std::move(bookmark));
}

std::expected<bool, StarException>
PlayerUniverseMap::remove_orbit_bookmark(CelestialCoordinate const& system,
                                         OrbitBookmark const& bookmark) {
    if (system.is_null())
        return std::unexpected(StarException("Cannot remove orbit bookmark from null system"));
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto entry = map->get().systems.find_ref(system.location()))
        return entry->get().bookmarks.remove(bookmark);
    return false;
}

std::expected<List<TeleportBookmark>, StarException> PlayerUniverseMap::teleport_bookmarks() const {
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().teleport_bookmarks.values();
}

std::expected<List<Json>, StarException> PlayerUniverseMap::teleport_bookmarks_json() const {
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return bookmark_array(map->get().teleport_bookmarks);
}

std::expected<bool, StarException>
PlayerUniverseMap::has_teleport_bookmark(TeleportBookmark const& bookmark) const {
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().teleport_bookmarks.contains(bookmark);
}

std::expected<bool, StarException>
PlayerUniverseMap::add_teleport_bookmark(TeleportBookmark bookmark) {
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().teleport_bookmarks.add(std::move(bookmark));
}

std::expected<bool, StarException>
PlayerUniverseMap::remove_teleport_bookmark(TeleportBookmark const& bookmark) {
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    return map->get().teleport_bookmarks.remove(bookmark);
}

std::expected<void, StarException>
PlayerUniverseMap::invalidate_warp_action(WarpAction const& warp_action) {
    if (std::holds_alternative<WarpToWorld>(warp_action)) {
        auto const& warp = std::get<WarpToWorld>(warp_action);
        auto removed = remove_teleport_bookmark({{warp.world, warp.target}, {}, {}, {}});
        if (!removed)
            return std::unexpected(std::move(removed.error()));
    }
    return {};
}

std::expected<bool, StarException>
PlayerUniverseMap::has_world_bookmark(CelestialCoordinate const& world) const {
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto system = map->get().systems.find_ref(world.location()))
        return system->get().bookmarks.contains(OrbitBookmark{world, {}, {}, {}});
    return false;
}

std::expected<List<Json>, StarException>
PlayerUniverseMap::system_bookmarks_json(CelestialCoordinate const& system) const {
    auto map = universe_map();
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
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto system = map->get().systems.find_ref(coordinate.location())) {
        if (coordinate.is_system())
            return true;
        auto planet = coordinate.planet();
        if (!planet)
            return std::unexpected(std::move(planet.error()));
        return system->get().mapped_planets.contains(*planet);
    }
    return false;
}

std::expected<Json, StarException>
PlayerUniverseMap::mapped_objects_json(CelestialCoordinate const& system) const {
    auto map = universe_map();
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
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    auto& system = map->get().systems[coordinate.location()];
    if (!coordinate.is_system()) {
        auto planet = coordinate.planet();
        if (!planet)
            return std::unexpected(std::move(planet.error()));
        system.mapped_planets.add(std::move(*planet));
    }
    return {};
}

std::expected<void, StarException>
PlayerUniverseMap::add_mapped_object(CelestialCoordinate const& system, Uuid const& uuid,
                                     String const& type_name,
                                     std::optional<CelestialOrbit> const& orbit,
                                     std::shared_ptr<JsonObject const> const& parameters) {
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    auto& objects = map->get().systems[system.location()].mapped_objects;
    auto [entry, inserted] = objects.try_emplace(uuid, type_name, orbit, parameters);
    if (!inserted) {
        auto& object = entry->second;
        if (object.type_name != type_name)
            object.type_name = type_name;
        if (object.orbit != orbit)
            object.orbit = orbit;
        if (object.parameters != parameters)
            object.parameters = parameters;
    }
    return {};
}

std::expected<void, StarException>
PlayerUniverseMap::remove_mapped_object(CelestialCoordinate const& system, Uuid const& uuid) {
    auto map = universe_map();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto entry = map->get().systems.find_ref(system.location()))
        entry->get().mapped_objects.remove(uuid);
    return {};
}

void PlayerUniverseMap::set_server_uuid(std::optional<Uuid> server_uuid) {
    m_server_uuid = std::move(server_uuid);
    if (m_server_uuid)
        m_universe_maps.try_emplace(*m_server_uuid);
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
        map.mapped_planets.add(std::move(*coordinate));
    }
    auto objects = json.get("mappedObjects").and_then(&Json::object_ptr);
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    for (auto const& [key, value] : **objects) {
        auto type_name = value.get_string("typeName");
        if (!type_name)
            return std::unexpected(std::move(type_name.error()));
        auto orbit_json = value.get("orbit");
        if (!orbit_json)
            return std::unexpected(std::move(orbit_json.error()));
        auto orbit = json_to_optional<CelestialOrbit>(*orbit_json, CelestialOrbit::fromJson);
        if (!orbit)
            return std::unexpected(std::move(orbit.error()));
        std::shared_ptr<JsonObject const> parameters;
        auto parameter_json = value.find("parameters");
        if (!parameter_json)
            return std::unexpected(std::move(parameter_json.error()));
        if (*parameter_json && !(*parameter_json)->get().is_null()) {
            auto shared = (*parameter_json)->get().object_ptr();
            if (!shared)
                return std::unexpected(std::move(shared.error()));
            parameters = std::move(*shared);
        }
        auto uuid = Uuid::from_hex(key.utf8());
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        map.mapped_objects.set(std::move(*uuid),
                               MappedObject{std::move(*type_name), std::move(*orbit),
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
    static Json const empty_parameters = JsonObject{};
    for (auto const& [uuid, object] : mapped_objects) {
        Json orbit = object.orbit ? object.orbit->toJson() : Json();
        objects.set(uuid.hex(),
                    JsonObject{{"typeName", object.type_name},
                               {"orbit", std::move(orbit)},
                               {"parameters",
                                object.parameters ? Json(*object.parameters) : empty_parameters}});
    }
    return objects;
}

std::expected<Json, StarException> PlayerUniverseMap::SystemMap::to_json() const {
    JsonArray planets;
    planets.reserve(mapped_planets.size());
    for (auto const& planet : mapped_planets)
        planets.push_back(planet.to_json());
    auto objects = mapped_objects_json();
    auto stored_bookmarks = bookmark_array(bookmarks);
    if (!stored_bookmarks)
        return std::unexpected(std::move(stored_bookmarks.error()));
    return JsonObject{{"mappedPlanets", std::move(planets)},
                      {"mappedObjects", std::move(objects)},
                      {"bookmarks", std::move(*stored_bookmarks)}};
}

std::expected<PlayerUniverseMap::UniverseMap, StarException>
PlayerUniverseMap::UniverseMap::from_json(Json const& json) {
    UniverseMap map;
    auto systems = json.get("systems").and_then(&Json::array_ptr);
    if (!systems)
        return std::unexpected(std::move(systems.error()));
    for (auto const& value : **systems) {
        auto location_json = value.get(0);
        if (!location_json)
            return std::unexpected(std::move(location_json.error()));
        auto location = json_to_vec3i(*location_json);
        if (!location)
            return std::unexpected(std::move(location.error()));
        auto system_json = value.get(1);
        if (!system_json)
            return std::unexpected(std::move(system_json.error()));
        auto system = SystemMap::from_json(*system_json);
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
        map.teleport_bookmarks.add(std::move(*bookmark));
    }
    return map;
}

std::expected<Json, StarException> PlayerUniverseMap::UniverseMap::to_json() const {
    JsonArray stored_systems;
    stored_systems.reserve(systems.size());
    for (auto const& [location, value] : systems) {
        auto system = value.to_json();
        if (!system)
            return std::unexpected(std::move(system.error()));
        stored_systems.push_back(JsonArray{json_from_vec3i(location), std::move(*system)});
    }
    auto bookmarks = bookmark_array(teleport_bookmarks);
    if (!bookmarks)
        return std::unexpected(std::move(bookmarks.error()));
    return JsonObject{{"systems", std::move(stored_systems)},
                      {"teleportBookmarks", std::move(*bookmarks)}};
}

std::expected<std::reference_wrapper<PlayerUniverseMap::UniverseMap const>, StarException>
PlayerUniverseMap::universe_map() const {
    if (!m_server_uuid)
        return std::unexpected(StarException("Cannot get universe map of null server uuid"));
    return m_universe_maps.get(*m_server_uuid);
}

std::expected<std::reference_wrapper<PlayerUniverseMap::UniverseMap>, StarException>
PlayerUniverseMap::universe_map() {
    if (!m_server_uuid)
        return std::unexpected(StarException("Cannot get universe map of null server uuid"));
    return m_universe_maps.get(*m_server_uuid);
}

}  // namespace Star
