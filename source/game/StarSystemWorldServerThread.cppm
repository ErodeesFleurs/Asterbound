module;
import star.format;
import std;
import star.string;
import star.map;
import star.set;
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
import star.net_compatibility;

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

struct Packet;
class ContentSnapshot;

class SystemWorldServerThread : public Thread {
public:
    class ClientRegistration {
    public:
        bool operator==(ClientRegistration const&) const = default;
    private:
        friend class SystemWorldServerThread;
        explicit ClientRegistration(std::uint64_t generation) : generation_(generation) {}

        std::uint64_t generation_;
    };

    SystemWorldServerThread(Vec3I const& location, std::shared_ptr<SystemWorldServer> systemWorld,
                            String storageFile);
    ~SystemWorldServerThread() override;

    Vec3I location() const;

    List<ConnectionId> clients() const;
    bool no_clients() const;
    [[nodiscard]] std::expected<void, StarException> add_client(ConnectionId clientId,
                                                                Uuid const& uuid, float shipSpeed,
                                                                SystemLocation const& location);
    [[nodiscard]] std::expected<void, StarException> remove_client(ConnectionId clientId);

    // Configure before starting the worker.
    void set_pause(std::shared_ptr<const std::atomic<bool>> pause);
    [[nodiscard]] std::expected<bool, StarException> start();
    [[nodiscard]] std::expected<void, StarException> close();
    bool has_pending_final_store() const;

    [[nodiscard]] std::expected<void, StarException> update();

    void set_client_destination(ConnectionId clientId, SystemLocation const& location);
    std::optional<ClientRegistration> client_registration(ConnectionId clientId) const;
    bool set_client_ship_speed(ConnectionId clientId, ClientRegistration registration, float speed);

    [[nodiscard]] std::expected<SystemLocation, StarException>
    client_ship_location(ConnectionId clientId);
    std::optional<std::pair<WarpAction, WarpMode>> client_warp_action(ConnectionId clientId);
    [[nodiscard]] std::expected<SkyParameters, StarException>
    client_sky_parameters(ConnectionId clientId);

    List<InstanceWorldId> active_instance_worlds() const;

    // Configure before starting the worker; called after update with the queue unlocked.
    void set_update_action(
        std::function<std::expected<void, StarException>(SystemWorldServerThread&)> updateAction);
    void push_incoming_packet(ConnectionId clientId, std::shared_ptr<Packet> packet);
    List<std::shared_ptr<Packet>> pull_outgoing_packets(ConnectionId clientId);
private:
    using Thread::join;
    [[nodiscard]] std::expected<void, StarException> run() override;
    [[nodiscard]] std::expected<void, StarException> run_();
    [[nodiscard]] std::expected<bool, StarException> update_(bool readStorageTrigger);
    [[nodiscard]] std::expected<void, StarException> store_(ContentSnapshot const& content);

    struct ClientOutbox {
        List<std::shared_ptr<Packet>> packets;
        std::optional<ClientRegistration> registration;
    };

    enum class RunState { Unstarted, Started, Closing, Closed };

    Vec3I systemLocation_;
    std::shared_ptr<SystemWorldServer> systemWorld_;

    std::mutex lifecycleMutex_;
    std::stop_source stopSource_{std::nostopstate};
    std::atomic<RunState> runState_{RunState::Unstarted};
    // Written by the worker, then owned by close() after native join.
    std::optional<StarException> workerError_;
    String storageFile_;

    std::shared_ptr<const std::atomic<bool>> pause_;
    std::function<std::expected<void, StarException>(SystemWorldServerThread&)> updateAction_;

    ReadersWriterMutex mutex_;
    mutable ReadersWriterMutex queueMutex_;

    HashSet<ConnectionId> clients_;
    HashMap<ConnectionId, SystemLocation> clientShipDestinations_;
    HashMap<ConnectionId, std::pair<SystemLocation, SkyParameters>> clientShipLocations_;
    HashMap<ConnectionId, std::pair<WarpAction, WarpMode>> clientWarpActions_;
    List<std::pair<ConnectionId, float>> clientShipSpeeds_;
    List<InstanceWorldId> activeInstanceWorlds_;
    Map<ConnectionId, ClientOutbox> clientOutboxes_;
    List<std::pair<ConnectionId, std::shared_ptr<Packet>>> incomingPacketQueue_;
};

}  // namespace Star

export module star.system_world_server_thread;

export namespace Star {
using ::Star::SystemWorldServerThread;
}  // namespace Star
