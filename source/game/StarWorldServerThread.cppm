module;
import std;
import star.string;
import star.list;
import star.set;
import star.json;
import star.format;

import star.game_types;
import star.byte_array;
import star.map;
import star.net_compatibility;
import star.strong_typedef;
import star.data_stream;
import star.uuid;
import star.vector;
import star.celestial_coordinate;
import star.warping;
import star.thread;
import star.rpc_promise;
import star.owner_scheduler;
import star.simulation_boundary;
import star.simulation_runtime;
import star.world_actor;
import star.world_server;

namespace Star {

struct Packet;
using WorldChunks = HashMap<ByteArray, std::optional<ByteArray>>;

// Runs a WorldServer in a separate thread. World failures are logged at the
// original recovery boundaries and are also returned to synchronous callers.
class WorldServerThread : public Thread {
public:
    using WorldServerAction =
        std::function<std::expected<void, StarException>(WorldServerThread&, WorldServer&)>;

    [[nodiscard]]
    static std::expected<std::shared_ptr<WorldServerThread>, StarException>
    create(std::shared_ptr<WorldServer> server, WorldId worldId);
    ~WorldServerThread() override;

    WorldId world_id() const;
    // Only available for a live tick loop; a restart issues a fresh handle.
    std::optional<OwnerScheduler> simulation_scheduler() const;

    [[nodiscard]]
    std::expected<void, StarException> start();
    // Signals the WorldServerThread to stop and then joins it.
    [[nodiscard]]
    std::expected<void, StarException> stop();
    // Final teardown after client migration and chunk export have completed.
    // Unlike stop(), this removes clients, closes storage and prevents restart.
    [[nodiscard]]
    std::expected<void, StarException> close();
    void set_pause(std::shared_ptr<const std::atomic<bool>> pause);

    // A world failure has been logged and stopped the server thread.
    bool server_error_occurred();
    // Registration survives a packet failure until the final batch is drained.
    struct Roster {
        List<ConnectionId> registered;
        List<ConnectionId> detached;
        Map<ConnectionId, ClientSubWorldId> subWorlds;
    };
    struct Snapshot {
        WorldSnapshot world{};
        std::shared_ptr<Roster const> roster;
        bool shouldExpire = true;
        std::uint64_t publication = 0;
    };
    [[nodiscard]] Snapshot snapshot() const;

    [[nodiscard]]
    std::expected<std::optional<WorldServer::SpawnRegion>, StarException>
    prepare_spawn(SpawnTarget const& spawnTarget, WorldServer::SpawnMode mode);

    [[nodiscard]]
    std::expected<bool, StarException>
    add_client(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal,
               bool isAdmin = false, NetCompatibilityRules netRules = {},
               ClientSubWorldId subWorldId = MAIN_CLIENT_WORLD_ID);
    // Drain once, preserving the accepted prefix and WorldStop on peer rejection.
    // Cleanup or world failures remain fatal; queued output can still be pulled.
    [[nodiscard]]
    std::expected<List<std::shared_ptr<Packet>>, StarException>
    remove_client(ConnectionId clientId);

    bool has_client(ConnectionId clientId) const;

    void push_incoming_packet(ConnectionId clientId, std::shared_ptr<Packet> packet);
    void push_incoming_packets(ConnectionId clientId, List<std::shared_ptr<Packet>> packets);
    List<std::shared_ptr<Packet>> pull_outgoing_packets(ConnectionId clientId);

    [[nodiscard]]
    std::expected<std::optional<Vec2F>, StarException>
    player_revive_position(ConnectionId clientId) const;

    // Worlds use this to notify the universe server that their celestial type should change
    [[nodiscard]]
    std::expected<std::optional<std::pair<String, String>>, StarException> pull_new_planet_type();

    // Executes an action under the world lock; returns its failure to the caller.
    [[nodiscard]]
    std::expected<void, StarException> execute_action(WorldServerAction action);

    // If a callback is set here, then this is called after every world update,
    // also in a thread safe context.
    void set_update_action(WorldServerAction updateAction);

    // Takes ownership of the batch. If not accepting messages, fails its promises here.
    [[nodiscard]]
    std::expected<void, StarException> pass_messages(List<WorldRequest<WorldServer>> messages);

    [[nodiscard]]
    std::expected<void, StarException> unload_all(bool force = false);

    // Syncs all active sectors to disk and reads the full content of the world
    // into memory, useful for the ship.
    [[nodiscard]]
    std::expected<WorldChunks, StarException> read_chunks();
protected:
    [[nodiscard]]
    std::expected<void, StarException> run() override;
private:
    WorldServerThread(std::shared_ptr<WorldServer> server, WorldId worldId, String worldName);
    [[nodiscard]]
    std::expected<void, StarException> record_error_(StarException const& error) const;
    [[nodiscard]]
    std::expected<void, StarException> run_loop_();
    [[nodiscard]]
    std::expected<void, StarException> update_(WorldServerFidelity fidelity);
    [[nodiscard]]
    std::expected<void, StarException> sync_();

    void publish_(WorldServer const& world, bool registrationChanged,
                  std::optional<bool> tickExpiry);

    mutable std::mutex snapshotMutex_;
    Snapshot published_;
    bool hasLiveClients_ = false;
    std::uint64_t membershipRevision_ = 0;
    HashSet<ConnectionId> clients_;
    // A failed removal may be retried, but its incoming packets must not run again.
    HashSet<ConnectionId> removingClients_;

    WorldActor<WorldServer> actor_;
    WorldId worldId_;
    String worldName_;
    WorldServerAction updateAction_;

    // Only move packet batches under this lock; never run world callbacks here.
    std::mutex queueMutex_;
    Map<ConnectionId, List<std::shared_ptr<Packet>>> incomingPacketQueue_;
    Map<ConnectionId, List<std::shared_ptr<Packet>>> outgoingPacketQueue_;

    mutable std::atomic<bool> errorOccurred_;
};

}  // namespace Star

export module star.world_server_thread;

export namespace Star {
using ::Star::WorldChunks;
using ::Star::WorldServerThread;
}  // namespace Star
