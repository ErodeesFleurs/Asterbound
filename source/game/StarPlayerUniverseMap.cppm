module;
import std;
import star.celestial_coordinate;
import star.format;
import star.json;
import star.list;
import star.map;
import star.set;
import star.string;
import star.system_world;
import star.uuid;
import star.vector;
import star.warping;

namespace Star {

using OrbitTarget = std::variant<CelestialCoordinate, Uuid>;
using TeleportTarget = std::pair<WorldId, SpawnTarget>;

template <typename T>
concept universe_bookmark_target = std::same_as<T, OrbitTarget> || std::same_as<T, TeleportTarget>;

// Bookmark identity and ordering deliberately ignore presentation metadata.
template <universe_bookmark_target T>
struct Bookmark {
    T target;
    String targetName;
    String bookmarkName;
    String icon;

    [[nodiscard]] static std::expected<Bookmark, StarException> from_json(Json const& json);
    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    bool operator==(Bookmark const& rhs) const {
        return target == rhs.target;
    }
    bool operator<(Bookmark const& rhs) const {
        return target < rhs.target;
    }
};

using OrbitBookmark = Bookmark<OrbitTarget>;
using TeleportBookmark = Bookmark<TeleportTarget>;

class PlayerUniverseMap {
public:
    // Decodes every saved universe before publishing the reconstructed map.
    [[nodiscard]] static std::expected<PlayerUniverseMap, StarException> create(Json const& json);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    // Include the system location separately: not every orbit target encodes it.
    [[nodiscard]] std::expected<List<std::pair<Vec3I, Json>>, StarException>
    orbit_bookmarks_json() const;
    [[nodiscard]] std::expected<List<Json>, StarException>
    system_bookmarks_json(CelestialCoordinate const& system) const;
    [[nodiscard]] std::expected<bool, StarException>
    has_world_bookmark(CelestialCoordinate const& world) const;
    [[nodiscard]] std::expected<bool, StarException>
    add_orbit_bookmark(CelestialCoordinate const& system, OrbitBookmark bookmark);
    [[nodiscard]] std::expected<bool, StarException>
    remove_orbit_bookmark(CelestialCoordinate const& system, OrbitBookmark const& bookmark);

    [[nodiscard]] std::expected<List<TeleportBookmark>, StarException> teleport_bookmarks() const;
    [[nodiscard]] std::expected<List<Json>, StarException> teleport_bookmarks_json() const;
    [[nodiscard]] std::expected<bool, StarException>
    has_teleport_bookmark(TeleportBookmark const& bookmark) const;
    [[nodiscard]] std::expected<bool, StarException>
    add_teleport_bookmark(TeleportBookmark bookmark);
    [[nodiscard]] std::expected<bool, StarException>
    remove_teleport_bookmark(TeleportBookmark const& bookmark);
    [[nodiscard]] std::expected<void, StarException>
    invalidate_warp_action(WarpAction const& warpAction);

    [[nodiscard]] std::expected<bool, StarException>
    is_mapped(CelestialCoordinate const& coordinate) const;
    [[nodiscard]] std::expected<Json, StarException>
    mapped_objects_json(CelestialCoordinate const& system) const;
    [[nodiscard]] std::expected<void, StarException>
    add_mapped_coordinate(CelestialCoordinate const& coordinate);
    // Parameter snapshots are immutable; a null snapshot means an empty object.
    [[nodiscard]] std::expected<void, StarException>
    add_mapped_object(CelestialCoordinate const& system, Uuid const& uuid, String const& typeName,
                      std::optional<CelestialOrbit> const& orbit = {},
                      std::shared_ptr<JsonObject const> const& parameters = {});
    [[nodiscard]] std::expected<void, StarException>
    remove_mapped_object(CelestialCoordinate const& system, Uuid const& uuid);

    // The predicate is synchronous and must not modify the map.
    template <typename Predicate>
    requires std::predicate<Predicate const&, Uuid const&>
    [[nodiscard]] std::expected<void, StarException>
    filter_mapped_objects(CelestialCoordinate const& system, Predicate const& allowed);

    void set_server_uuid(std::optional<Uuid> serverUuid);
private:
    struct MappedObject {
        String typeName;
        std::optional<CelestialOrbit> orbit;
        std::shared_ptr<JsonObject const> parameters;
    };

    struct SystemMap {
        Set<CelestialCoordinate> mappedPlanets;
        HashMap<Uuid, MappedObject> mappedObjects;
        Set<OrbitBookmark> bookmarks;

        static constexpr auto disk_schema();
        [[nodiscard]] static std::expected<SystemMap, StarException> from_json(Json const& json);
        [[nodiscard]] std::expected<Json, StarException> to_json() const;
        Json mapped_objects_json() const;
    };

    struct UniverseMap {
        HashMap<Vec3I, SystemMap> systems;
        Set<TeleportBookmark> teleportBookmarks;

        static constexpr auto disk_schema();
        [[nodiscard]] static std::expected<UniverseMap, StarException> from_json(Json const& json);
        [[nodiscard]] std::expected<Json, StarException> to_json() const;
    };

    [[nodiscard]] std::expected<std::reference_wrapper<UniverseMap const>, StarException>
    universe_map_() const;
    [[nodiscard]] std::expected<std::reference_wrapper<UniverseMap>, StarException> universe_map_();

    std::optional<Uuid> serverUuid_;
    HashMap<Uuid, UniverseMap> universeMaps_;
};

template <typename Predicate>
requires std::predicate<Predicate const&, Uuid const&>
std::expected<void, StarException>
PlayerUniverseMap::filter_mapped_objects(CelestialCoordinate const& system,
                                         Predicate const& allowed) {
    auto map = universe_map_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (auto entry = map->get().systems.find_ref(system.location())) {
        auto& objects = entry->get().mappedObjects;
        for (auto object = objects.begin(); object != objects.end();) {
            if (std::invoke(allowed, object->first))
                ++object;
            else
                object = objects.erase(object);
        }
    }
    return {};
}

}  // namespace Star

export module star.player_universe_map;

export namespace Star {
using ::Star::Bookmark;
using ::Star::OrbitTarget;
using ::Star::TeleportTarget;
using ::Star::OrbitBookmark;
using ::Star::TeleportBookmark;
using ::Star::universe_bookmark_target;
using ::Star::PlayerUniverseMap;
}  // namespace Star
