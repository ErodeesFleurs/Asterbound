module;
import star.type_identity;
import star.xx_hash;
import star.json;
import star.id_map;
import star.format;
import star.string;
import star.lock_file;
import star.thread;
import star.game_types;
import star.message_types;
import star.vector;
import star.either;
import star.data_stream;
import star.rpc_promise;
import star.io_device;
import star.byte_array;
import star.data_stream_devices;

import std;
using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;
import star.set;
import star.btree;
import star.ordered_map;
import star.lru_cache;
import star.btree_database;
import star.casting;
import star.ordered_set;
import star.list;
import star.bi_map;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.worker_pool;
import star.execution;
import star.task;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.image;
import star.map;

import star.universe;
import star.celestial_coordinate;
import star.host_address;
import star.uuid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.tile_modification;
import star.world;
import star.celestial_types;
import star.chat_types;
import star.chat_processor;
import star.warping;
import star.wiring;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.cellular_light_array;
import star.cellular_lighting;
import star.cellular_liquid;
import star.world_structure;
import star.lua_components;
import star.drawable;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_client_state;
import star.interpolation_tracker;
import star.spawn_type_database;
import star.spawner;
import star.world_server;
import star.world_actor;
import star.world_server_thread;
import star.world_template;
import star.system_world_server;
import star.system_world_server_thread;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.net_packet_socket;
import star.universe_connection;
import star.universe_settings;

namespace Star {

class Clock;
class File;
class Player;
class CommandProcessor;
class TeamManager;
class WorldTemplate;
class CelestialMasterDatabase;
class WorldServer;
class UniverseSettings;
class ServerClientContext;
class Root;
class ContentSnapshot;

struct UniverseServerExceptionTag {
    static constexpr std::string_view name() {
        return "UniverseServerException";
    }
};
using UniverseServerException = StarError<UniverseServerExceptionTag, StarException>;

// Manages all running worlds, listens for new client connections and marshalls
// between all the different worlds and all the different client connections
// and routes packets between them.
class UniverseServer : public Universe, public Thread {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<UniverseServer, Universe, Thread>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<UniverseServer>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<UniverseServer>, StarException>
    create(Root& root, String const& storageDir, bool isLocal = false);
    UniverseServer(ConstructionKey, Root& root, String const& storageDir, bool isLocal,
                   LockFile&& directoryLock);
    // Retries incomplete cleanup, but still reports the first lifecycle error and related errors.
    [[nodiscard]] std::expected<void, StarException> close();
    ~UniverseServer() override;

    Root& root() const;

    // If enabled, will listen on the configured server port for incoming
    // connections.
    void set_listening_tcp(bool listenTcp);

    // Connects an arbitrary UniverseConnection to this server
    [[nodiscard]] std::expected<void, StarException>
    add_client(UniverseConnection remoteConnection);
    // Constructs an in-process connection to a UniverseServer for a
    // UniverseClient, and returns the other side of the connection.
    [[nodiscard]] std::expected<UniverseConnection, StarException> add_local_client();

    // Signals the UniverseServer to stop and then joins the thread.
    [[nodiscard]] std::expected<void, StarException> stop();

    [[nodiscard]] std::expected<void, StarException> set_pause(bool pause);
    [[nodiscard]] std::expected<void, StarException> set_timescale(float timescale);
    void set_tick_rate(float tickRate);

    [[nodiscard]] std::expected<List<WorldId>, StarException> active_worlds() const;
    bool is_world_active(WorldId const& worldId) const;

    List<ConnectionId> client_ids() const;
    [[nodiscard]] std::expected<ChatProcessor::PlayerList, StarException>
    query_players(std::size_t limit) const;
    std::size_t number_of_clients() const;
    std::uint32_t max_clients() const;
    bool is_connected_client(ConnectionId clientId) const;

    [[nodiscard]] std::expected<String, StarException>
    client_descriptor(ConnectionId clientId) const;
    [[nodiscard]] std::expected<unsigned, StarException>
    client_connection_version(ConnectionId clientId) const;

    [[nodiscard]] std::expected<String, StarException> client_nick(ConnectionId clientId) const;
    [[nodiscard]] std::expected<std::pair<String, Uuid>, StarException>
    client_identity(ConnectionId clientId) const;
    std::optional<ConnectionId> find_nick(String const& nick) const;

    [[nodiscard]] std::expected<String, StarException> client_account(ConnectionId clientId) const;

    std::optional<Uuid> uuid_for_client(ConnectionId clientId) const;
    std::optional<ConnectionId> client_for_uuid(Uuid const& uuid) const;

    [[nodiscard]] std::expected<void, StarException> admin_broadcast(String const& text);
    [[nodiscard]] std::expected<void, StarException> admin_whisper(ConnectionId clientId,
                                                                   String const& text);
    [[nodiscard]] std::expected<ServerCommandResult, StarException>
    admin_command(String const& command, String const& arguments);

    [[nodiscard]] std::expected<bool, StarException> is_admin(ConnectionId clientId) const;
    [[nodiscard]] std::expected<bool, StarException> can_become_admin(ConnectionId clientId) const;
    [[nodiscard]] std::expected<void, StarException> set_admin(ConnectionId clientId, bool admin);

    [[nodiscard]] std::expected<bool, StarException> server_debug(ConnectionId clientId) const;
    [[nodiscard]] std::expected<void, StarException> set_server_debug(ConnectionId clientId,
                                                                      bool serverDebug);

    [[nodiscard]] std::expected<bool, StarException> is_local(ConnectionId clientId) const;

    [[nodiscard]] std::expected<bool, StarException> is_pvp(ConnectionId clientId) const;
    [[nodiscard]] std::expected<void, StarException> set_pvp(ConnectionId clientId, bool pvp);

    [[nodiscard]] std::expected<RpcPromise<Json>, StarException>
    send_world_message(WorldId const& worldId, String const& message, JsonArray const& args = {});

    [[nodiscard]] std::expected<void, StarException>
    client_warp_player(ConnectionId clientId, WarpAction action, bool deploy = false);
    [[nodiscard]] std::expected<void, StarException> client_fly_ship(ConnectionId clientId,
                                                                     Vec3I const& system,
                                                                     SystemLocation const& location,
                                                                     Json const& settings = {});
    [[nodiscard]] std::expected<WorldId, StarException> client_world(ConnectionId clientId) const;
    [[nodiscard]] std::expected<CelestialCoordinate, StarException>
    client_ship_coordinate(ConnectionId clientId) const;

    std::shared_ptr<Clock> universe_clock() const;
    std::shared_ptr<UniverseSettings> universe_settings() const;

    std::shared_ptr<CelestialDatabase> celestial_database() override;

    // If the client exists and is in a valid connection state, executes the
    // given function on the client world and player object in a thread safe way.
    // Returns true if function was called, false if client was not found or in
    // an invalid connection state.
    [[nodiscard]] std::expected<bool, StarException> execute_for_client(
        ConnectionId clientId,
        std::function<std::expected<void, StarException>(WorldServer&, std::shared_ptr<Player>)>
            action);
    [[nodiscard]] std::expected<void, StarException> disconnect_client(ConnectionId clientId,
                                                                       String const& reason);
    [[nodiscard]] std::expected<void, StarException> ban_user(ConnectionId clientId,
                                                              String const& reason,
                                                              std::pair<bool, bool> banType,
                                                              std::optional<int> timeout);
    [[nodiscard]] std::expected<bool, StarException> unban_ip(String const& addressString);
    [[nodiscard]] std::expected<bool, StarException> unban_uuid(String const& uuidString);

    [[nodiscard]] std::expected<bool, StarException>
    update_planet_type(CelestialCoordinate const& coordinate, String const& newType,
                       String const& weatherBiome);

    [[nodiscard]] std::expected<bool, StarException>
    set_weather(CelestialCoordinate const& coordinate, String const& weatherName,
                bool force = false);

    [[nodiscard]] std::expected<StringList, StarException>
    weather_list(CelestialCoordinate const& coordinate);

    [[nodiscard]] std::expected<void, StarException>
    create_custom_world(CustomWorldId const& customWorld,
                        std::shared_ptr<WorldTemplate> worldTemplate);

    [[nodiscard]] std::expected<bool, StarException> send_packet(ConnectionId clientId,
                                                                 std::shared_ptr<Packet> packet);

    [[nodiscard]] std::expected<void, StarException>
    pass_message(Universe::Message&& message) override;

    [[nodiscard]] std::expected<RpcPromise<Json>, StarException>
    send_universe_message(ConnectionId const& connectionId, String const& message,
                          JsonArray const& args = {}) override;

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool const& local,
                                                        JsonArray const& args) override;
protected:
    [[nodiscard]] std::expected<void, StarException> run() override;
private:
    friend struct UniverseServerPersistenceTestAccess;
    friend struct UniverseServerWarpTestAccess;
    friend struct UniverseServerTempWorldTestAccess;

    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<void, StarException> run_loop_(std::stop_token stopToken);
    [[nodiscard]] std::expected<void, StarException> shutdown_();
    void record_lifecycle_error_(StarException error);
    // After start, only the worker accesses these until native join completes.
    std::optional<StarException> lifecycleError_;
    bool closed_ = false;
    bool initialized_ = false;
    bool shutdown_threads_joined_() const;

    struct TimeoutBan {
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> banExpiry;
        String reason;
        std::optional<HostAddress> ip;
        std::optional<Uuid> uuid;
    };

    struct WorldServerPromise {
        using Load = Task<std::shared_ptr<WorldServerThread>>;
        using Worker = TaskFuture<std::shared_ptr<WorldServerThread>>;
        using Snapshot = std::shared_ptr<WorldChunks const>;
        using Producer = std::function<Load(Snapshot)>;
        struct WaitingForChunks {
            RpcPromise<Snapshot> response;
            Producer producer;
        };

        std::variant<Worker, WaitingForChunks> currentPromise;
        WorldServerPromise(Producer producer, RpcPromise<Snapshot> response);
        WorldServerPromise(Load load);

        bool done() const;
        [[nodiscard]] std::expected<bool, StarException> poll();
        [[nodiscard]] std::expected<std::shared_ptr<WorldServerThread>, StarException> get() const;
    };

    enum class TcpState : std::uint8_t { No, Yes, Fuck };

    [[nodiscard]] std::expected<void, StarException> process_universe_flags_();
    [[nodiscard]] std::expected<void, StarException> send_pending_chat_();
    [[nodiscard]] std::expected<void, StarException> update_teams_();
    [[nodiscard]] std::expected<void, StarException> update_ships_();
    [[nodiscard]] std::expected<void, StarException>
    send_clock_updates_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException>
    send_client_context_update_(ServerClientContext& client);
    [[nodiscard]] std::expected<void, StarException> send_client_context_updates_();
    [[nodiscard]] std::expected<void, StarException> kick_errored_players_();
    [[nodiscard]] std::expected<void, StarException> reap_connections_();
    [[nodiscard]] std::expected<void, StarException> process_planet_type_changes_();
    [[nodiscard]] std::expected<void, StarException> warp_players_();
    [[nodiscard]] std::expected<void, StarException> fly_ships_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> arrive_ships_();
    [[nodiscard]] std::expected<void, StarException> respond_to_celestial_requests_();
    [[nodiscard]] std::expected<void, StarException> process_chat_();
    [[nodiscard]] std::expected<void, StarException>
    clear_broken_worlds_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> handle_world_messages_();
    [[nodiscard]] std::expected<void, StarException> handle_universe_messages_();
    [[nodiscard]] std::expected<void, StarException> shutdown_inactive_worlds_();
    [[nodiscard]] std::expected<bool, StarException>
    has_pending_arrival_(WorldServerThread const& world) const;
    [[nodiscard]] std::expected<void, StarException>
    stop_inactive_world_(WorldId const& worldId, WorldServerThread& world, bool disconnected,
                         bool errored, std::unique_lock<std::recursive_mutex>& locker,
                         std::shared_lock<ReadersWriterMutex>& clientsLocker);
    [[nodiscard]] std::expected<void, StarException>
    remove_stopped_sub_world_(WorldServerThread& world, ConnectionId clientId,
                              ClientSubWorldId swid);
    [[nodiscard]] std::expected<void, StarException>
    evacuate_stopped_world_(WorldId const& worldId, std::shared_ptr<WorldServerThread> const& world,
                            WorldServerThread::Roster const& roster);
    [[nodiscard]] std::expected<void, StarException>
    store_stopped_world_(WorldId const& worldId, WorldServerThread& world,
                         std::unique_lock<std::recursive_mutex>& locker,
                         std::shared_lock<ReadersWriterMutex>& clientsLocker);
    [[nodiscard]] std::expected<void, StarException>
    close_retiring_worlds_(std::unique_lock<std::recursive_mutex>& locker);
    [[nodiscard]] std::expected<void, StarException> close_idle_systems_();
    // The main lock must be held to fence world registration during expiry.
    [[nodiscard]] std::expected<void, StarException> expire_temp_worlds_();
    [[nodiscard]] std::expected<void, StarException> do_triggered_storage_();
    [[nodiscard]] std::expected<void, StarException>
    sync_connected_client_storage_(std::shared_ptr<ServerClientContext> const& client);

    enum class ClientStoragePhase { Active, Disconnecting };
    // Requires the clients lock.
    bool client_storage_current_(std::shared_ptr<ServerClientContext> const& client,
                                 ClientStoragePhase phase) const;
    [[nodiscard]] std::expected<void, StarException>
    refresh_client_world_chunks_(std::shared_ptr<ServerClientContext> const& client,
                                 ClientStoragePhase phase);
    [[nodiscard]] std::expected<void, StarException>
    save_client_context_(ContentSnapshot const& content,
                         std::shared_ptr<ServerClientContext> const& client,
                         ClientStoragePhase phase);

    struct StorageSnapshot {
        VersionedJson data;
        String path;
        [[nodiscard]] std::expected<void, StarException> write() const {
            return VersionedJson::write_file(data, path);
        }
    };
    [[nodiscard]] std::expected<void, StarException> flush_periodic_storage_();
    [[nodiscard]] std::expected<StorageSnapshot, StarException>
    settings_snapshot_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<StorageSnapshot, StarException>
    temp_world_index_snapshot_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> load_settings_(ContentSnapshot const& content);

    [[nodiscard]] std::expected<void, StarException>
    start_lua_scripts_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> update_lua_();
    [[nodiscard]] std::expected<void, StarException> stop_lua_();

    // Either returns the default configured starter world, or a new randomized
    // starter world, or if a randomized world is not yet available, starts a job
    // to find a randomized starter world and returns nothing until it is ready.
    [[nodiscard]] std::expected<std::optional<CelestialCoordinate>, StarException>
    next_starter_world_();

    [[nodiscard]] std::expected<void, StarException>
    load_temp_world_index_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> save_temp_world_index_();
    String temp_world_file_(InstanceWorldId const& worldId) const;

    [[nodiscard]] std::expected<std::optional<String>, StarException>
    is_banned_user_(std::optional<HostAddress> hostAddress, Uuid playerUuid) const;
    void do_temp_ban_(ConnectionId clientId, String const& reason, std::pair<bool, bool> banType,
                      int timeout);
    [[nodiscard]] std::expected<void, StarException>
    do_perm_ban_(ConnectionId clientId, String const& reason, std::pair<bool, bool> banType);
    [[nodiscard]] std::expected<void, StarException> remove_timed_ban_();

    [[nodiscard]] std::expected<void, StarException>
    add_celestial_requests_(ContentSnapshot const& content, ConnectionId clientId,
                            List<CelestialRequest> requests);

    [[nodiscard]] std::expected<void, StarException> world_updated_(WorldServerThread& worldServer);
    [[nodiscard]] std::expected<void, StarException>
    system_world_updated_(SystemWorldServerThread& systemWorldServer);
    [[nodiscard]] std::expected<void, StarException>
    packets_received_(UniverseConnectionServer& connectionServer, ConnectionId clientId,
                      List<std::shared_ptr<Packet>> packets);

    [[nodiscard]] std::expected<void, StarException>
    accept_connection_(ContentSnapshot const& content, UniverseConnection connection,
                       std::optional<HostAddress> remoteAddress);

    // Main lock and clients read lock must be held when calling
    [[nodiscard]] std::expected<WarpToWorld, StarException>
    resolve_warp_action_(WarpAction warpAction, ConnectionId clientId, bool deploy) const;
    [[nodiscard]] std::expected<bool, StarException>
    can_warp_to_ship_(ConnectionId clientId, Uuid const& targetShipUuid) const;

    [[nodiscard]] std::expected<void, StarException>
    do_disconnection_(ConnectionId clientId, String const& reason,
                      std::shared_ptr<ServerClientContext> const& expectedClient = {});

    // Clients read lock must be held when calling
    std::optional<ConnectionId> get_client_for_uuid_(Uuid const& uuid) const;

    // Get the world only if it is already loaded, Main lock must be held when
    // calling.
    [[nodiscard]] std::expected<std::shared_ptr<WorldServerThread>, StarException>
    get_world_(WorldId const& worldId, bool includeDisconnected = false);

    // If the world is not created, block and load it, otherwise just return the
    // loaded world.  Main lock and Clients read lock must be held when calling.
    [[nodiscard]] std::expected<std::shared_ptr<WorldServerThread>, StarException>
    create_world_(WorldId const& worldId);

    // Trigger off-thread world creation, returns a value when the creation is
    // finished, either successfully or with an error.  Main lock and Clients
    // read lock must be held when calling.
    [[nodiscard]] std::expected<std::optional<std::shared_ptr<WorldServerThread>>, StarException>
    trigger_world_creation_(WorldId const& worldId);

    [[nodiscard]] std::expected<void, StarException>
    retire_failed_world_creation_(WorldId const& worldId,
                                  std::optional<WorldServerPromise>& promise,
                                  StarException const& error);

    // Main lock and clients read lock must be held when calling world promise
    // generators
    [[nodiscard]] std::expected<std::optional<WorldServerPromise>, StarException>
    make_world_promise_(WorldId const& worldId);
    [[nodiscard]] std::expected<std::optional<WorldServerPromise>, StarException>
    ship_world_promise_(ClientShipWorldId const& uuid);
    [[nodiscard]] std::expected<std::optional<WorldServerPromise>, StarException>
    celestial_world_promise_(CelestialWorldId const& coordinate);
    [[nodiscard]] std::expected<std::optional<WorldServerPromise>, StarException>
    instance_world_promise_(InstanceWorldId const& instanceWorld);
    [[nodiscard]] std::expected<std::optional<WorldServerPromise>, StarException>
    custom_world_promise_(CustomWorldId const& customWorld,
                          std::optional<std::shared_ptr<WorldTemplate>> worldTemplate = {});
    [[nodiscard]] std::expected<std::optional<WorldServerPromise>, StarException>
    client_custom_world_promise_(ClientCustomWorldId const& id,
                                 std::optional<std::shared_ptr<WorldTemplate>> worldTemplate = {});

    [[nodiscard]] std::expected<std::shared_ptr<WorldServerThread>, StarException>
    start_world_thread_(std::shared_ptr<WorldServerThread> thread, WorldId const& worldId);

    [[nodiscard]] std::expected<void, StarException> notify_world_created_(WorldId const& worldId);

    // If the system world is not created, initialize it, otherwise return the
    // already initialized one
    [[nodiscard]] std::expected<std::shared_ptr<SystemWorldServerThread>, StarException>
    create_system_world_(Vec3I const& location);

    [[nodiscard]] std::expected<bool, StarException>
    instance_world_stored_or_active_(InstanceWorldId const& worldId) const;

    // Signal that a world either failed to load, or died due to an exception,
    // kicks clients if that world is a ship world.  Main lock and clients read
    // lock must be held when calling.
    void world_died_with_error_(WorldId const& world);

    // Get SkyParameters if the coordinate is a valid world, and empty
    // SkyParameters otherwise.
    [[nodiscard]] std::expected<SkyParameters, StarException>
    celestial_sky_parameters_(CelestialCoordinate const& coordinate) const;

    Root& root_;

    mutable std::recursive_mutex mainLock_;

    bool isLocal_;

    String storageDirectory_;
    // Outlives all storage users, including during partial initialization.
    LockFile storageDirectoryLock_;
    std::optional<ByteArray> assetsDigestOverride_;
    StringMap<StringList> speciesShips_;
    std::shared_ptr<CelestialMasterDatabase> celestialDatabase_;
    std::shared_ptr<Clock> universeClock_;
    std::shared_ptr<UniverseSettings> universeSettings_;
    // Workers can update the index while the caller waits for them under mainLock_.
    // The index and its lock outlive the workers.
    mutable std::mutex tempWorldIndexMutex_;
    Map<InstanceWorldId, std::pair<std::int64_t, std::int64_t>> tempWorldIndex_;
    WorkerPool workerPool_;
    // World construction and starter searches retire before server teardown.
    std::optional<ExecutionScope> worldLoads_;
    // Only the universe loop (or shutdown after native join) owns this batch.
    std::optional<ExecutionScope> storageWrites_;
    std::optional<TaskFuture<void>> pendingStorage_;

    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        storageTriggerDeadline_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        clearBrokenWorldsDeadline_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        lastClockUpdateSent_;
    // Acceptance can start before the native universe thread; shutdown is terminal.
    std::stop_source stopSource_;
    std::atomic<TcpState> tcpState_;

    mutable ReadersWriterMutex clientsLock_;
    unsigned maxPlayers_;
    IdMap<ConnectionId, std::shared_ptr<ServerClientContext>> clients_ =
        decltype(clients_)::with_range<MIN_CLIENT_CONNECTION_ID, MAX_CLIENT_CONNECTION_ID>();
    // Retain context/save/removal ownership after a disconnect error without
    // re-running disconnect scripts or treating it as an active service client.
    Set<ConnectionId> disconnectingClients_;
    // Only one teardown attempt may release the main lock on a session's behalf.
    Set<ConnectionId> disconnectionAttempts_;

    std::shared_ptr<std::atomic<bool>> pause_;
    bool secureWarps_;
    Map<WorldId, std::optional<WorldServerPromise>> worlds_;
    // Old session entries await native-world cleanup, not same-UUID routing.
    Set<WorldId> disconnectedClientWorlds_;
    // Stopped instances awaiting the existing warp/disconnect paths to deliver
    // their clients' final packets.  They must not block same-ID recreation.
    List<std::shared_ptr<WorldServerThread>> retiringWorlds_;
    Map<Vec3I, std::shared_ptr<SystemWorldServerThread>> systemWorlds_;
    std::shared_ptr<UniverseConnectionServer> connectionServer_;
    std::unique_ptr<TcpServer> tcpServer_;

    std::recursive_mutex connectionAcceptThreadsMutex_;
    List<ThreadFunction<void>> connectionAcceptThreads_;
    LinkedList<std::pair<UniverseConnection, std::chrono::time_point<std::chrono::steady_clock,
                                                                     std::chrono::milliseconds>>>
        deadConnections_;

    ChatProcessor chatProcessor_;
    std::shared_ptr<CommandProcessor> commandProcessor_;
    std::shared_ptr<TeamManager> teamManager_;

    enum class WarpAttempt { Requested, Return, OwnShip };
    struct WarpPreparation {
        std::weak_ptr<WorldServerThread> destination;
        std::chrono::steady_clock::time_point deadline;
        // Space drops choose a random clear position. Poll and admit exactly
        // that position, never a second roll or a different world's choice.
        std::optional<float> spaceX;
        Vec2F spaceStart;
    };
    struct PendingPlayerWarp {
        WarpAction action;
        bool deploy;
        WarpAttempt attempt = WarpAttempt::Requested;
        std::optional<WarpPreparation> preparation{};
    };
    HashMap<ConnectionId, PendingPlayerWarp> pendingPlayerWarps_;
    struct ClientSubWorldChange {
        std::shared_ptr<ServerClientContext> client;
        HashMap<ClientSubWorldId, std::optional<WorldId>> requests;
    };
    // Network threads only stage changes. The universe thread owns detach,
    // pending creation, and the retirement acknowledgment.
    HashMap<ConnectionId, ClientSubWorldChange> subWorldChanges_;
    HashMap<ConnectionId, HashMap<ClientSubWorldId, WorldId>> pendingSubWorlds_;
    HashMap<ConnectionId, std::pair<std::tuple<Vec3I, SystemLocation, Json>, std::optional<double>>>
        queuedFlights_;
    HashMap<ConnectionId, std::tuple<Vec3I, SystemLocation, Json>> pendingFlights_;
    HashMap<ConnectionId, CelestialCoordinate> pendingArrivals_;
    HashMap<ConnectionId, String> pendingDisconnections_;
    HashMap<ConnectionId, List<WorkerPoolPromise<CelestialResponse>>> pendingCelestialRequests_;
    // Admitted actions form a prefix; never discard an unexamined suffix on lookup failure.
    List<PlaceDungeonFlagAction> pendingFlagActions_;
    std::size_t admittedFlagActions_ = 0;
    struct PendingChat {
        std::weak_ptr<ServerClientContext> origin;
        String message;
        ChatSendMode sendMode;
        JsonObject data;
    };
    [[nodiscard]] std::expected<bool, StarException> filter_chat_(ConnectionId clientId,
                                                                  PendingChat& chat);
    HashMap<ConnectionId, List<PendingChat>> pendingChat_;
    std::optional<TaskFuture<CelestialCoordinate>> nextRandomizedStarterWorld_;
    Map<WorldId, List<WorldRequest<WorldServer>>> pendingWorldMessages_;

    List<TimeoutBan> tempBans_;

    std::shared_ptr<LuaRoot> luaRoot_;

    // Connection workers and the universe loop share one Lua engine. Acquire
    // before mainLock_ / clientsLock_, never while waiting on either registry.
    std::recursive_mutex scriptLock_;
    using ScriptComponent = LuaMessageScript;
    StringMap<std::shared_ptr<UniverseServer::ScriptComponent>> scriptContexts_;
    // Borrow entries only after registration is complete. Reload can add/remove hooks.
    struct ChatHook {
        std::string_view name;
        std::reference_wrapper<ScriptComponent> script;
    };
    List<ChatHook> chatHooks_;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> chatHookGeneration_;

    mutable std::recursive_mutex messageLock_;
    List<Universe::Message> universeMessages_;

    HashMap<Uuid, std::pair<ConnectionId,
                            std::variant<std::monostate, ConnectionId, RpcPromiseKeeper<Json>>>>
        universeMessageResponses_;
    HashMap<Uuid, std::pair<ConnectionId, RpcPromise<Json>>> universeMessagePromises_;
};

}  // namespace Star

export module star.universe_server;

export namespace Star {
using ::Star::Clock;
using ::Star::File;
using ::Star::Player;
using ::Star::ChatProcessor;
using ::Star::CommandProcessor;
using ::Star::TeamManager;
using ::Star::UniverseServer;
using ::Star::WorldTemplate;
using ::Star::CelestialMasterDatabase;
using ::Star::WorldServer;
using ::Star::UniverseSettings;
using ::Star::ServerClientContext;
using ::Star::UniverseServerExceptionTag;
using ::Star::UniverseServerException;
}  // namespace Star
