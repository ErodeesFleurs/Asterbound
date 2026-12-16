module;
import star.format;
import std;
import star.map;
import star.json;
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
import star.strong_typedef;

import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.uuid;
import star.warping;
import star.sky_parameters;
import star.system_world;

namespace Star {

class Root;
class ContentSnapshot;

struct Packet;

class SystemWorldServer : public SystemWorld {
public:
    // create new system world server
    [[nodiscard]] static std::expected<std::shared_ptr<SystemWorldServer>, StarException>
    create(Root& root, Vec3I location, std::shared_ptr<Clock const> universeClock,
           std::shared_ptr<CelestialDatabase> celestialDatabase);
    // load system world server from storage
    [[nodiscard]] static std::expected<std::shared_ptr<SystemWorldServer>, StarException>
    create(Root& root, Json const& diskStore, std::shared_ptr<Clock const> universeClock,
           std::shared_ptr<CelestialDatabase> celestialDatabase);

    [[nodiscard]] std::expected<void, StarException>
    set_client_destination(ConnectionId const& clientId, SystemLocation const& destination);

    // null while flying, system coordinate when in space or at a system object
    // planet coordinates while orbiting a planet
    std::shared_ptr<SystemClientShip> client_ship(ConnectionId clientId) const;
    [[nodiscard]] std::expected<SystemLocation, StarException>
    client_ship_location(ConnectionId clientId) const;
    [[nodiscard]] std::expected<std::optional<std::pair<WarpAction, WarpMode>>, StarException>
    client_warp_action(ConnectionId clientId) const;
    [[nodiscard]] std::expected<SkyParameters, StarException>
    client_sky_parameters(ConnectionId clientId) const;

    List<ConnectionId> clients() const;
    [[nodiscard]] std::expected<void, StarException> add_client_ship(ConnectionId clientId,
                                                                     Uuid const& uuid,
                                                                     float shipSpeed,
                                                                     SystemLocation location);
    [[nodiscard]] std::expected<void, StarException> remove_client_ship(ConnectionId clientId);
    bool has_ship_at_location(SystemLocation const& location) const;
    [[nodiscard]] std::expected<List<CelestialCoordinate>, StarException> available_planets() const;

    // removeObject queues up object for destruction, any ships at the location
    // are moved away
    [[nodiscard]] std::expected<void, StarException> remove_object(Uuid objectUuid);
    [[nodiscard]] std::expected<bool, StarException>
    add_object(std::shared_ptr<SystemObject> object, bool doRangeCheck = false);

    [[nodiscard]] std::expected<void, StarException> update(float dt);

    List<std::shared_ptr<SystemObject>> objects() const override;
    List<Uuid> object_keys() const override;
    std::shared_ptr<SystemObject> get_object(Uuid const& uuid) const override;

    [[nodiscard]] std::expected<void, StarException>
    handle_incoming_packet(ConnectionId clientId, std::shared_ptr<Packet> packet);
    List<std::shared_ptr<Packet>> pull_outgoing_packets(ConnectionId clientId);

    bool triggered_storage();
    [[nodiscard]] std::expected<Json, StarException> disk_store();
private:
    SystemWorldServer(Root& root, std::shared_ptr<Clock const> universeClock,
                      std::shared_ptr<CelestialDatabase> celestialDatabase);
    struct ClientNetVersions {
        HashMap<Uuid, std::uint64_t> ships;
        HashMap<Uuid, std::uint64_t> objects;
    };
    struct AsteroidMatch {
        CelestialCoordinate coordinate;
        CelestialParameters parameters;
        unsigned worldWidth;
    };

    [[nodiscard]] std::expected<void, StarException> queue_update_packets_();

    // random position for new ships entering the system
    [[nodiscard]] std::expected<void, StarException>
    place_initial_objects_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> spawn_objects_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<Vec2F, StarException>
    random_object_spawn_position_(RandomSource& rand) const;

    [[nodiscard]] std::expected<std::optional<AsteroidMatch>, StarException>
    match_asteroid_(Vec2F const& position) const;
    [[nodiscard]] std::expected<SkyParameters, StarException>
    location_sky_parameters_(SystemLocation const& location) const;

    // setting this to true asynchronously triggers storage from the server thread
    bool triggerStorage_{false};

    double lastSpawn_;
    double objectSpawnTime_;

    // objects to be destroyed as soon as there are no ships at the location
    List<Uuid> objectDestroyQueue_;
    // ships to be destroyed after update packets have been queued
    List<Uuid> shipDestroyQueue_;

    HashMap<ConnectionId, ClientNetVersions> clientNetVersions_;
    HashMap<ConnectionId, Uuid> clientShips_;
    HashMap<Uuid, std::shared_ptr<SystemObject>> objects_;
    HashMap<Uuid, std::shared_ptr<SystemClientShip>> ships_;

    HashMap<ConnectionId, List<std::shared_ptr<Packet>>> outgoingPackets_;
};

}  // namespace Star

export module star.system_world_server;

export namespace Star {
using ::Star::SystemWorldServer;
using ::Star::Packet;
}  // namespace Star
