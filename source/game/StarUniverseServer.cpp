import star.json;
import star.json_codec;
import star.xx_hash;
import star.json_extra;
import star.ordered_map;
import star.either;
import star.vector;
import star.game_types;
import star.message_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.small_vector;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.time;
import star.directives;
import star.asset_path;
import star.id_map;
import star.string;
import star.lock_file;
import star.rpc_promise;
import star.byte_array;
import star.data_stream_devices;

import std;
import star.optional;
using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;
import star.set;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.casting;
import star.ordered_set;
import star.perlin;
import star.strong_typedef;
import star.worker_pool;
import star.execution;
import star.task;
import star.engine_kernel;

import star.sector_array_2d;
import star.image;
import star.map;
import star.ref_ptr;
import star.encode;
import star.bytes;
import star.format;
import star.text_formatter;
import star.output_proxy;
import star.version;
import star.file;
import star.logging;
import star.listener;
import star.io_device;

import star.universe_server;
import star.fault_isolation;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.universe;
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
import star.world_storage;
import star.tile_modification;
import star.world_actor;
import star.world;
import star.chat_types;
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
import star.world_server_thread;
import star.world_template;
import star.system_world_server;
import star.system_world_server_thread;
import star.p2p_networking_service;
import star.net_packet_socket;
import star.universe_connection;
import star.universe_settings;
import star.asset_source;
import star.assets;
import star.chat_processor;
import star.lua_root;
import star.configuration;
import star.root;
import star.content_runtime;
import star.host_address;
import star.socket;
import star.tcp;

import star.ai_database;
import star.versioning_database;
import star.universe_server_lua_bindings;
import star.celestial_lua_bindings;
import star.secure_random;
import star.biome_database;
import star.celestial_database;

import star.server_client_context;
import star.team_manager;

import star.sky;

import star.command_processor;

import star.algorithm;
namespace Star {

namespace {
constexpr char UNIVERSE_LOCK_FILENAME[] = "universe.lock";

enum class ClientWorldSample { Live, BeforeStop, AfterStop };

bool unavailable_for_warp(WorldServerThread& world) {
    return !world.is_running() || world.server_error_occurred();
}

// The worker logs and retires a failed destination. Only a withdrawn admission
// can be treated as a rejected warp; check both rosters in the same actor turn.
std::expected<bool, StarException> admit_warp_client(WorldServerThread& destination,
                                                     ServerClientContext& client,
                                                     SpawnTarget const& target) {
    bool admitted = false;
    auto result = destination.execute_action(
        [&](WorldServerThread& thread, WorldServer& world) -> std::expected<void, StarException> {
            if (unavailable_for_warp(thread))
                return {};
            auto id = client.client_id();
            auto added = thread.add_client(id, target, !client.remote_address(),
                                           client.can_become_admin(), client.net_rules());
            if (!added) {
                if (!recoverable_content_error(added.error()) || thread.has_client(id) ||
                    world.has_client(id))
                    return std::unexpected(std::move(added.error()));
                return {};
            }
            admitted = *added;
            return {};
        });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return admitted;
}

std::expected<std::optional<WorldChunks>, StarException>
snapshot_client_world(WorldServerThread& world, ClientWorldSample phase) {
    std::optional<WorldChunks> snapshot;
    auto sampled = world.execute_action(
        [&snapshot, phase](WorldServerThread& thread,
                           WorldServer& server) -> std::expected<void, StarException> {
            // Never replace the last good chunks with a failed world's state.
            // A failed export marks the worker too; retirement must not retry it.
            if (thread.server_error_occurred() ||
                (phase != ClientWorldSample::AfterStop && thread.is_joined()))
                return {};
            // Stopping the worker does not detach guests. Their pending packets
            // still need the live world until remove_client sends WorldStop.
            if (phase != ClientWorldSample::Live && !server.has_clients()) {
                if (auto unloaded = thread.unload_all(true); !unloaded)
                    return std::unexpected(std::move(unloaded.error()));
            }
            auto chunks = thread.read_chunks();
            if (!chunks)
                return std::unexpected(std::move(chunks.error()));
            snapshot.emplace(std::move(*chunks));
            return {};
        });
    if (!sampled)
        return std::unexpected(std::move(sampled.error()));
    return snapshot;
}
}  // namespace

UniverseServer::UniverseServer(ConstructionKey, Root& root, String const& storageDir, bool isLocal,
                               LockFile&& directoryLock)
    : Thread("UniverseServer"),
      root_(root),
      isLocal_(isLocal),
      storageDirectory_(storageDir),
      storageDirectoryLock_(std::move(directoryLock)),
      workerPool_("UniverseServerWorkerPool"),
      storageTriggerDeadline_(),
      clearBrokenWorldsDeadline_(),
      lastClockUpdateSent_(),
      tcpState_(TcpState::No),
      maxPlayers_(0),
      secureWarps_(true) {}

std::expected<std::shared_ptr<UniverseServer>, StarException>
UniverseServer::create(Root& root, String const& storageDir, bool isLocal) {
    if (auto result = File::create_directories(storageDir); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = root.logger().info("UniverseServer: Acquiring universe lock file"); !result)
        return std::unexpected(std::move(result.error()));
    auto acquired = LockFile::try_acquire(File::relative_to(storageDir, UNIVERSE_LOCK_FILENAME));
    if (!acquired)
        return std::unexpected(std::move(acquired.error()));
    if (!*acquired)
        return std::unexpected(
            UniverseServerException("Could not acquire lock for the universe directory"));
    auto server = std::make_shared<UniverseServer>(ConstructionKey{}, root, storageDir, isLocal,
                                                   std::move(**acquired));
    if (auto result = server->initialize_(); !result)
        return std::unexpected(std::move(result.error()));
    server->initialized_ = true;
    return server;
}

std::expected<void, StarException> UniverseServer::initialize_() {
    auto binding = root_.content().pin();
    auto assetsResult = binding.snapshot().get<Assets>();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    auto configurationResult = root_.configuration();
    if (!configurationResult)
        return std::unexpected(std::move(configurationResult.error()));
    auto configuration = std::move(*configurationResult);
    auto digestConfig = configuration->get("serverOverrideAssetsDigest");
    if (!digestConfig)
        return std::unexpected(std::move(digestConfig.error()));
    auto digestOverride = digestConfig->opt<String>();
    if (!digestOverride)
        return std::unexpected(std::move(digestOverride.error()));
    if (*digestOverride) {
        assetsDigestOverride_ = hex_decode((**digestOverride).utf8());
        if (auto result = root_.logger().info("UniverseServer: Overriding assets digest as '{}'",
                                              **digestOverride);
            !result)
            return std::unexpected(std::move(result.error()));
    }
    auto clear = configuration->get("clearUniverseFiles").and_then(&Json::as<bool>);
    if (!clear)
        return std::unexpected(std::move(clear.error()));
    if (*clear) {
        if (auto result = root_.logger().info("UniverseServer: Clearing all universe files");
            !result)
            return std::unexpected(std::move(result.error()));
        auto files = File::directory_entries(storageDirectory_);
        if (!files)
            return std::unexpected(std::move(files.error()));
        for (auto const& file : *files) {
            if (!file.second && file.first != UNIVERSE_LOCK_FILENAME) {
                if (auto result = File::remove(File::relative_to(storageDirectory_, file.first));
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    auto celestial = CelestialMasterDatabase::create(root_, File::relative_to(storageDirectory_,
                                                                              "universe.chunks"));
    if (!celestial)
        return std::unexpected(std::move(celestial.error()));
    celestialDatabase_ = std::move(*celestial);
    if (auto result = root_.logger().info("UniverseServer: Loading settings"); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = load_settings_(binding.snapshot()); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = load_temp_world_index_(binding.snapshot()); !result)
        return std::unexpected(std::move(result.error()));
    auto players = configuration->get("maxPlayers").and_then(&Json::as<std::uint64_t>);
    if (!players)
        return std::unexpected(std::move(players.error()));
    maxPlayers_ = *players;
    auto universeConfig = assets->json("/universe_server.config");
    if (!universeConfig)
        return std::unexpected(std::move(universeConfig.error()));
    auto speciesShips = universeConfig->get<JsonObject>("speciesShips");
    if (!speciesShips)
        return std::unexpected(std::move(speciesShips.error()));
    for (auto const& pair : *speciesShips) {
        auto ships = json_decode<StringList>(pair.second);
        if (!ships)
            return std::unexpected(std::move(ships.error()));
        speciesShips_[pair.first] = std::move(*ships);
    }
    auto teamManager = TeamManager::create(root_);
    if (!teamManager)
        return std::unexpected(std::move(teamManager.error()));
    teamManager_ = std::move(*teamManager);
    auto workerThreads = universeConfig->get<std::uint64_t>("workerPoolThreads");
    if (!workerThreads)
        return std::unexpected(std::move(workerThreads.error()));
    if (auto result = workerPool_.start(*workerThreads); !result)
        return std::unexpected(std::move(result.error()));
    auto scheduler = WorkerScheduler::from(workerPool_);
    if (!scheduler)
        return std::unexpected(std::move(scheduler.error()));
    worldLoads_.emplace(*scheduler, stopSource_.get_token());
    auto networkThreads = universeConfig->opt<std::uint64_t>("networkWorkerThreads");
    if (!networkThreads)
        return std::unexpected(std::move(networkThreads.error()));
    auto networkScheduler = root_.kernel().execution().scheduler(ExecutionDomain::Cpu);
    if (!networkScheduler)
        return std::unexpected(std::move(networkScheduler.error()));
    auto connections = UniverseConnectionServer::create(
        root_.logger(),
        [this](UniverseConnectionServer& connectionServer, ConnectionId clientId,
               List<std::shared_ptr<Packet>> packets) {
            return packets_received_(connectionServer, clientId, std::move(packets));
        },
        networkThreads->value_or(0), UniverseConnectionServer::SendLimits{}, *networkScheduler);
    if (!connections)
        return std::unexpected(std::move(connections.error()));
    connectionServer_ = std::move(*connections);
    pause_ = std::make_shared<std::atomic<bool>>(false);
    auto secureConfig = configuration->get_path("security.secureWarps");
    if (!secureConfig)
        return std::unexpected(std::move(secureConfig.error()));
    auto secureWarps = secureConfig->opt<bool>();
    if (!secureWarps)
        return std::unexpected(std::move(secureWarps.error()));
    secureWarps_ = secureWarps->value_or(true);

    // Both Lua init callbacks can start custom worlds immediately. Publish
    // their execution scope, settings, clock and pause state before either runs.
    if (auto result = start_lua_scripts_(binding.snapshot()); !result)
        return std::unexpected(std::move(result.error()));
    auto commands = CommandProcessor::create(root_, *this);
    if (!commands)
        return std::unexpected(std::move(commands.error()));
    commandProcessor_ = std::move(*commands);
    chatProcessor_.set_command_handler([processor = commandProcessor_](ConnectionId clientId,
                                                                       String const& command,
                                                                       String const& arguments) {
        return processor->user_command(clientId, command, arguments);
    });
    return {};
}

Root& UniverseServer::root() const {
    return root_;
}

UniverseServer::~UniverseServer() {
    if (auto result = close(); !result && (!is_joined() || !closed_))
        EmergencyLog::error("UniverseServer: final shutdown failed: {}",
                            Star::output_exception(ExceptionDiagnostic(result.error()), true));
    if (!shutdown_threads_joined_())
        Star::fatal_error("Cannot destroy UniverseServer with unjoined borrowed-state threads",
                          false);
}

std::expected<void, StarException> UniverseServer::close() {
    if (workerPool_.is_worker_thread())
        return std::unexpected(
            UniverseServerException("Cannot close the universe from its worker"));
    stopSource_.request_stop();
    auto joined = join();
    // A native join failure can leave shutdown running on the worker.
    if (!joined && !is_joined())
        return std::unexpected(std::move(joined.error()));
    if (!joined)
        record_lifecycle_error_(std::move(joined.error()));
    if (!closed_) {
        if (auto stopped = shutdown_(); !stopped)
            record_lifecycle_error_(std::move(stopped.error()));
    }
    if (lifecycleError_)
        return std::unexpected(*lifecycleError_);
    return {};
}

void UniverseServer::record_lifecycle_error_(StarException error) {
    if (lifecycleError_) {
        *lifecycleError_ =
            std::move(*lifecycleError_).with_related(error, "Additional universe shutdown failure");
    } else {
        lifecycleError_ = std::move(error);
    }
}

void UniverseServer::set_listening_tcp(bool listenTcp) {
    if (!listenTcp || tcpState_ != TcpState::Fuck)
        tcpState_ = listenTcp ? TcpState::Yes : TcpState::No;
}

std::expected<void, StarException> UniverseServer::add_client(UniverseConnection remoteConnection) {
    std::unique_lock acceptThreadsLocker(connectionAcceptThreadsMutex_, std::defer_lock);
    lock_with_diagnostics(acceptThreadsLocker);
    if (stopSource_.stop_requested())
        return std::unexpected(
            UniverseServerException("Cannot accept a connection while the universe is stopping"));
    auto thread =
        Thread::invoke("UniverseServer::acceptConnection",
                       [&universe = *this, content = root_.content().capture(),
                        conn = std::move(remoteConnection)]() mutable {
                           return universe.accept_connection_(content, std::move(conn), {});
                       });
    if (!thread)
        return std::unexpected(std::move(thread.error()));
    connectionAcceptThreads_.push_back(std::move(*thread));
    return {};
}

std::expected<UniverseConnection, StarException> UniverseServer::add_local_client() {
    auto pair = LocalPacketSocket::open_pair();
    if (auto result = add_client(UniverseConnection(std::move(pair.first))); !result)
        return std::unexpected(std::move(result.error()));
    return UniverseConnection(std::move(pair.second));
}

std::expected<void, StarException> UniverseServer::stop() {
    if (workerPool_.is_worker_thread())
        return std::unexpected(UniverseServerException("Cannot stop the universe from its worker"));
    stopSource_.request_stop();
    auto joined = join();
    if (!joined)
        return std::unexpected(std::move(joined.error()));
    return {};
}

std::expected<void, StarException> UniverseServer::set_pause(bool pause) {
    std::shared_lock clientsLocker(clientsLock_);
    // Pausing is disabled for multiplayer
    if (clients_.size() > 1)
        pause = false;

    if (pause == *pause_)
        return {};

    *pause_ = pause;

    if (pause)
        universeClock_->stop();
    else
        universeClock_->start();

    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    for (auto const& worldId : worlds_.keys()) {
        auto world = get_world_(worldId);
        if (!world)
            return std::unexpected(std::move(world.error()));
        if (*world) {
            locker.unlock();
            auto result = (*world)->execute_action(
                [&pause](WorldServerThread&,
                         WorldServer& world) -> std::expected<void, StarException> {
                    world.set_pause(pause);
                    return {};
                });
            lock_with_diagnostics(locker);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    locker.unlock();

    for (auto& p : clients_) {
        if (auto result =
                connectionServer_
                    ->send_packets(p.first,
                                   {std::make_shared<PausePacket>(*pause_,
                                                                  root_.timing().time_scale())});
            !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException> UniverseServer::set_timescale(float timescale) {
    std::shared_lock clientsLocker(clientsLock_);
    root_.timing().set_time_scale(timescale);
    for (auto& p : clients_) {
        if (auto result =
                connectionServer_
                    ->send_packets(p.first,
                                   {std::make_shared<PausePacket>(*pause_,
                                                                  root_.timing().time_scale())});
            !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

void UniverseServer::set_tick_rate(float tickRate) {
    root_.timing().set_server_time_step(1.0f / tickRate);
}

std::expected<List<WorldId>, StarException> UniverseServer::active_worlds() const {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    return worlds_.keys();
}

bool UniverseServer::is_world_active(WorldId const& worldId) const {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    return worlds_.contains(worldId);
}

List<ConnectionId> UniverseServer::client_ids() const {
    std::shared_lock clientsLocker(clientsLock_);
    return clients_.keys();
}

std::expected<ChatProcessor::PlayerList, StarException>
UniverseServer::query_players(std::size_t limit) const {
    // Chat commands can re-enter the universe. Snapshot solely under the chat
    // lock, where a reused ID cannot pair an old timestamp with a new nickname.
    return chatProcessor_.query_players(limit);
}

std::size_t UniverseServer::number_of_clients() const {
    std::shared_lock clientsLocker(clientsLock_);
    return clients_.size();
}

std::uint32_t UniverseServer::max_clients() const {
    return maxPlayers_;
}

bool UniverseServer::is_connected_client(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    return clients_.contains(clientId);
}

std::expected<String, StarException>
UniverseServer::client_descriptor(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->descriptive_name();
    else
        return "disconnected_client";
}

std::expected<unsigned, StarException>
UniverseServer::client_connection_version(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->net_rules().version();
    else
        return 0;
}

std::expected<String, StarException> UniverseServer::client_nick(ConnectionId clientId) const {
    return chatProcessor_.connection_nick(clientId);
}

std::optional<ConnectionId> UniverseServer::find_nick(String const& nick) const {
    return chatProcessor_.find_nick(nick);
}

std::expected<String, StarException> UniverseServer::client_account(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId)) {
        if (!clientContext->account().empty())
            return clientContext->account();
    }
    return "<anonymous>";
}

std::optional<Uuid> UniverseServer::uuid_for_client(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->player_uuid();
    return {};
}

std::optional<ConnectionId> UniverseServer::client_for_uuid(Uuid const& uuid) const {
    std::shared_lock clientsLocker(clientsLock_);
    return get_client_for_uuid_(uuid);
}

std::expected<void, StarException> UniverseServer::admin_broadcast(String const& text) {
    return chatProcessor_.admin_broadcast(text);
}

std::expected<void, StarException> UniverseServer::admin_whisper(ConnectionId clientId,
                                                                 String const& text) {
    return chatProcessor_.admin_whisper(clientId, text);
}

std::expected<ServerCommandResult, StarException>
UniverseServer::admin_command(String const& command, String const& arguments) {
    auto binding = root_.content().pin();
    return commandProcessor_->admin_command(command, arguments);
}

std::expected<bool, StarException> UniverseServer::is_admin(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->is_admin();
    return false;
}

std::expected<bool, StarException> UniverseServer::can_become_admin(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->can_become_admin();
    return false;
}

std::expected<void, StarException> UniverseServer::set_admin(ConnectionId clientId, bool admin) {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        clientContext->set_admin(admin);
    return {};
}

std::expected<bool, StarException> UniverseServer::server_debug(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->server_debug();
    return false;
}

std::expected<void, StarException> UniverseServer::set_server_debug(ConnectionId clientId,
                                                                    bool serverDebug) {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        clientContext->set_server_debug(serverDebug);
    return {};
}

std::expected<bool, StarException> UniverseServer::is_local(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return !clientContext->remote_address();
    return false;
}

std::expected<bool, StarException> UniverseServer::is_pvp(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->team().type == TeamType::PVP;
    return false;
}

std::expected<void, StarException> UniverseServer::set_pvp(ConnectionId clientId, bool pvp) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId)) {
        if (pvp) {
            TeamNumber pvpTeam = teamManager_->get_pvp_team(clientContext->player_uuid());
            if (pvpTeam == 0)
                pvpTeam = solo_pvp_team(clientId);
            clientContext->set_team(EntityDamageTeam(TeamType::PVP, pvpTeam));
        } else
            clientContext->set_team(EntityDamageTeam(TeamType::Friendly));
    }
    return {};
}

std::expected<RpcPromise<Json>, StarException>
UniverseServer::send_world_message(WorldId const& worldId, String const& message,
                                   JsonArray const& args) {
    auto pair = RpcPromise<Json>::make_pair();
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    pendingWorldMessages_[worldId].push_back({message, args, pair.second});
    return pair.first;
}

std::expected<void, StarException>
UniverseServer::client_warp_player(ConnectionId clientId, WarpAction action, bool deploy) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    // A late packet from the old world must not cancel a mandatory evacuation.
    auto& pending = pendingPlayerWarps_[clientId];
    if (pending.attempt == WarpAttempt::Requested)
        pending = {std::move(action), deploy};
    return {};
}

std::expected<void, StarException> UniverseServer::client_fly_ship(ConnectionId clientId,
                                                                   Vec3I const& system,
                                                                   SystemLocation const& location,
                                                                   Json const& settings) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);

    if (pendingFlights_.contains(clientId) || queuedFlights_.contains(clientId))
        return {};

    auto context = clients_.get(clientId);
    if (!context)
        return std::unexpected(std::move(context.error()));
    auto clientContext = context->get();
    if (!clientContext)
        return {};

    if (system == Vec3I()) {
        pendingFlights_.set(clientId, std::make_tuple(Vec3I(), SystemLocation(),
                                                      settings));  // find starter world
        return {};
    }

    auto clientSystem = clientContext->system_world();
    bool sameSystem = clientSystem && clientSystem->location() == system;
    bool sameLocation = false;
    if (clientSystem) {
        auto shipLocation = clientSystem->client_ship_location(clientId);
        if (!shipLocation)
            return std::unexpected(std::move(shipLocation.error()));
        sameLocation = *shipLocation == location;
    }
    if (pendingArrivals_.contains(clientId) && sameSystem &&
        !std::holds_alternative<std::monostate>(location) && !sameLocation) {
        // for continuing flight within a system, set the new destination immediately
        clientSystem->set_client_destination(clientId, location);
        return {};
    }

    // don't switch systems while already flying
    if (!pendingArrivals_.contains(clientId) || sameSystem)
        pendingFlights_.set(clientId, std::make_tuple(system, location, settings));
    return {};
}

std::expected<WorldId, StarException> UniverseServer::client_world(ConnectionId clientId) const {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->player_world_id();
    return WorldId();
}

std::expected<CelestialCoordinate, StarException>
UniverseServer::client_ship_coordinate(ConnectionId clientId) const {
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId))
        return clientContext->ship_coordinate();
    return CelestialCoordinate();
}

std::shared_ptr<Clock> UniverseServer::universe_clock() const {
    return universeClock_;
}

std::shared_ptr<UniverseSettings> UniverseServer::universe_settings() const {
    return universeSettings_;
}

std::shared_ptr<CelestialDatabase> UniverseServer::celestial_database() {
    return celestialDatabase_;
}

std::expected<bool, StarException> UniverseServer::execute_for_client(
    ConnectionId clientId,
    std::function<std::expected<void, StarException>(WorldServer&, std::shared_ptr<Player>)>
        action) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    bool success = false;
    if (auto clientContext = clients_.value(clientId)) {
        if (auto currentWorld = clientContext->player_world()) {
            locker.unlock();
            auto result = currentWorld->execute_action(
                [clientId, action, &success,
                 &locker](WorldServerThread&,
                          WorldServer& worldServer) -> std::expected<void, StarException> {
                    lock_with_diagnostics(locker);
                    if (auto player = worldServer.client_player(clientId)) {
                        if (auto applied = action(worldServer, player); !applied)
                            return std::unexpected(std::move(applied.error()));
                        success = true;
                    }
                    return {};
                });
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return success;
}

std::expected<void, StarException> UniverseServer::disconnect_client(ConnectionId clientId,
                                                                     String const& reason) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto result = pendingDisconnections_.add(clientId, reason); !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> UniverseServer::ban_user(ConnectionId clientId,
                                                            String const& reason,
                                                            std::pair<bool, bool> banType,
                                                            std::optional<int> timeout) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);

    auto banned = timeout ? do_temp_ban_(clientId, reason, banType, *timeout)
                          : do_perm_ban_(clientId, reason, banType);
    if (!banned)
        return std::unexpected(std::move(banned.error()));
    if (auto result = pendingDisconnections_.add(clientId, reason); !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<bool, StarException> UniverseServer::unban_uuid(String const& uuidString) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto config = root_.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto json = (*config)->get("bannedUuids");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto entries = json->as<JsonArray>();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    bool found = false;
    for (auto it = entries->begin(); it != entries->end();) {
        auto uuid = it->get<String>("uuid");
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        if (*uuid == uuidString) {
            found = true;
            it = entries->erase(it);
        } else {
            ++it;
        }
    }
    if (auto stored = (*config)->set("bannedUuids", *entries); !stored)
        return std::unexpected(std::move(stored.error()));
    tempBans_.filter([&](TimeoutBan const& ban) {
        if (ban.uuid && ban.uuid->hex() == uuidString) {
            found = true;
            return false;
        }
        return true;
    });
    return found;
}

std::expected<bool, StarException> UniverseServer::unban_ip(String const& addressString) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto address = HostAddress::lookup(addressString);
    if (!address)
        return false;
    String clean = Star::to_string(*address);
    auto config = root_.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto json = (*config)->get("bannedIPs");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto entries = json->as<JsonArray>();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    bool found = false;
    for (auto it = entries->begin(); it != entries->end();) {
        auto ip = it->get<String>("ip");
        if (!ip)
            return std::unexpected(std::move(ip.error()));
        if (*ip == clean) {
            found = true;
            it = entries->erase(it);
        } else {
            ++it;
        }
    }
    if (auto stored = (*config)->set("bannedIPs", *entries); !stored)
        return std::unexpected(std::move(stored.error()));
    tempBans_.filter([&](TimeoutBan const& ban) {
        if (ban.ip && *ban.ip == *address) {
            found = true;
            return false;
        }
        return true;
    });
    return found;
}

std::expected<bool, StarException>
UniverseServer::update_planet_type(CelestialCoordinate const& coordinate, String const& newType,
                                   String const& weatherBiome) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (coordinate.is_null())
        return false;
    auto binding = root_.content().pin();
    auto valid = celestialDatabase_->coordinate_valid(coordinate);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    if (!*valid)
        return false;
    auto parameters = celestialDatabase_->parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (!*parameters)
        return false;
    auto terrestrial = as<TerrestrialWorldParameters>((*parameters)->visitable_parameters());
    if (!terrestrial)
        return false;
    auto replacement = std::make_shared<TerrestrialWorldParameters>(*terrestrial);
    replacement->typeName = newType;
    auto database = binding.snapshot().get<BiomeDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto weather =
        (*database)->biome_weathers(weatherBiome, (*parameters)->seed(), terrestrial->threatLevel);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    replacement->weatherPool = std::move(*weather);
    replacement->terraformed = true;
    (*parameters)->set_visitable_parameters(replacement);
    if (auto updated = celestialDatabase_->update_parameters(coordinate, **parameters); !updated)
        return std::unexpected(std::move(updated.error()));
    std::shared_lock clientsLocker(clientsLock_);
    for (auto clientId : clients_ | std::views::keys) {
        if (auto sent =
                connectionServer_->send_packets(clientId, {std::make_shared<PlanetTypeUpdatePacket>(
                                                              coordinate)});
            !sent)
            return std::unexpected(std::move(sent.error()));
    }
    return true;
}

std::expected<bool, StarException>
UniverseServer::set_weather(CelestialCoordinate const& coordinate, String const& weatherName,
                            bool force) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (coordinate.is_null())
        return false;
    auto valid = celestialDatabase_->coordinate_valid(coordinate);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    if (!*valid)
        return false;
    auto world = create_world_(CelestialWorldId(coordinate));
    if (!world)
        return std::unexpected(std::move(world.error()));
    if (!*world)
        return false;
    locker.unlock();
    if (auto set = (*world)->execute_action([&](WorldServerThread&, WorldServer& server) {
            return server.set_weather(weatherName, force);
        });
        !set)
        return std::unexpected(std::move(set.error()));
    return true;
}

std::expected<StringList, StarException>
UniverseServer::weather_list(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    StringList names;
    if (coordinate.is_null())
        return names;
    auto valid = celestialDatabase_->coordinate_valid(coordinate);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    if (!*valid)
        return names;
    auto world = create_world_(CelestialWorldId(coordinate));
    if (!world)
        return std::unexpected(std::move(world.error()));
    if (!*world)
        return names;
    locker.unlock();
    auto action = (*world)->execute_action(
        [&](WorldServerThread&, WorldServer& server) -> std::expected<void, StarException> {
            auto result = server.weather_list();
            if (!result)
                return std::unexpected(std::move(result.error()));
            names = std::move(*result);
            return {};
        });
    if (!action)
        return std::unexpected(std::move(action.error()));
    return names;
}

std::expected<bool, StarException> UniverseServer::send_packet(ConnectionId clientId,
                                                               std::shared_ptr<Packet> packet) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    if (!clients_.contains(clientId))
        return false;
    clientsLocker.unlock();
    if (auto sent = connectionServer_->send_packets(clientId, {std::move(packet)}); !sent)
        return std::unexpected(std::move(sent.error()));
    return true;
}

std::expected<void, StarException> UniverseServer::run() {
    if (auto result = run_loop_(stopSource_.get_token()); !result)
        record_lifecycle_error_(std::move(result.error()));
    if (auto stopped = shutdown_(); !stopped)
        record_lifecycle_error_(std::move(stopped.error()));
    if (lifecycleError_)
        return std::unexpected(*lifecycleError_);
    return {};
}

std::expected<void, StarException> UniverseServer::run_loop_(std::stop_token stopToken) {
    if (auto result = root_.logger().info("UniverseServer: Starting UniverseServer with UUID: {}",
                                          universeSettings_->uuid().hex());
        !result)
        return std::unexpected(std::move(result.error()));
    auto intervalJson = root_.assets().and_then([](auto const& assets) {
        return assets->json("/universe_server.config:mainWakeupInterval");
    });
    if (!intervalJson)
        return std::unexpected(std::move(intervalJson.error()));
    auto interval = intervalJson->as<std::int64_t>();
    if (!interval)
        return std::unexpected(std::move(interval.error()));

    while (!stopToken.stop_requested()) {
        if (tcpState_ == TcpState::Yes && !tcpServer_) {
            auto setup = [&]() -> std::expected<void, StarException> {
                auto binding = root_.content().pin();
                auto configuration = root_.configuration();
                if (!configuration)
                    return std::unexpected(std::move(configuration.error()));
                auto bindJson = (*configuration)->get("gameServerBind");
                if (!bindJson)
                    return std::unexpected(std::move(bindJson.error()));
                auto bind = bindJson->as<String>();
                if (!bind)
                    return std::unexpected(std::move(bind.error()));
                auto portJson = (*configuration)->get("gameServerPort");
                if (!portJson)
                    return std::unexpected(std::move(portJson.error()));
                auto port = portJson->as<std::uint64_t>();
                if (!port)
                    return std::unexpected(std::move(port.error()));
                if (!std::in_range<std::uint16_t>(*port))
                    return std::unexpected(
                        NetworkException("gameServerPort must be a port between 0 and 65535"));
                auto address =
                    HostAddressWithPort::lookup(*bind, static_cast<std::uint16_t>(*port));
                if (!address)
                    return std::unexpected(std::move(address.error()));
                auto assets = binding.snapshot().get<Assets>();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto pendingJson = (*assets)->json("/universe_server.config:maxPendingConnections");
                if (!pendingJson)
                    return std::unexpected(std::move(pendingJson.error()));
                auto pending = pendingJson->as<std::uint64_t>();
                if (!pending)
                    return std::unexpected(std::move(pending.error()));
                if (auto result =
                        root_.logger()
                            .info("UniverseServer: listening for incoming TCP connections on {}",
                                  *address);
                    !result)
                    return std::unexpected(std::move(result.error()));
                auto server = TcpServer::create(root_.logger(), *address);
                if (!server)
                    return std::unexpected(std::move(server.error()));
                tcpServer_ = std::move(*server);
                return tcpServer_->set_accept_callback(
                    [&universe = *this, maxPendingConnections = *pending, stopToken](
                        std::unique_ptr<TcpSocket> socket) -> std::expected<void, StarException> {
                        std::unique_lock acceptThreadsLocker(universe.connectionAcceptThreadsMutex_,
                                                             std::defer_lock);
                        lock_with_diagnostics(acceptThreadsLocker);
                        if (stopToken.stop_requested())
                            return {};
                        auto remote = socket->remote_address();
                        if (universe.connectionAcceptThreads_.size() >= maxPendingConnections)
                            return universe.root_.logger()
                                .warn("UniverseServer: maximum pending connections, dropping "
                                      "connection from: {}",
                                      remote.address());
                        if (auto result =
                                universe.root_.logger()
                                    .info("UniverseServer: Connection received from: {}", remote);
                            !result)
                            return std::unexpected(std::move(result.error()));
                        auto thread =
                            Thread::invoke("UniverseServer::acceptConnection",
                                           [&universe, address = remote.address(),
                                            content = universe.root_.content().capture(),
                                            socket = std::move(socket)]() mutable
                                               -> std::expected<void, StarException> {
                                               auto packetSocket =
                                                   TcpPacketSocket::open(universe.root_.logger(),
                                                                         std::move(socket));
                                               if (!packetSocket)
                                                   return std::unexpected(
                                                       std::move(packetSocket.error()));
                                               return universe
                                                   .accept_connection_(content,
                                                                       UniverseConnection(std::move(
                                                                           *packetSocket)),
                                                                       address);
                                           });
                        if (!thread)
                            return std::unexpected(std::move(thread.error()));
                        universe.connectionAcceptThreads_.push_back(std::move(*thread));
                        return {};
                    });
            }();
            if (!setup) {
                tcpState_ = TcpState::Fuck;
                if (tcpServer_) {
                    if (auto stopped = tcpServer_->stop(); !stopped) {
                        if (!tcpServer_->is_closed())
                            return std::unexpected(
                                setup.error().with_related(stopped.error(),
                                                           "TCP setup rollback failed"));
                        setup = std::unexpected(
                            setup.error().with_related(stopped.error(),
                                                       "TCP setup rollback failed"));
                    }
                    tcpServer_.reset();
                }
                if (auto logged =
                        root_.logger().error_exception("UniverseServer: Error setting up TCP, "
                                                       "cannot accept connections",
                                                       ExceptionDiagnostic(setup.error()));
                    !logged)
                    return std::unexpected(std::move(logged.error()));
            }
        } else if (tcpState_ == TcpState::No && tcpServer_) {
            if (auto logged = root_.logger().info(
                    "UniverseServer: Not listening for incoming TCP connections");
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (auto stopped = tcpServer_->stop(); !stopped) {
                if (!tcpServer_->is_closed())
                    return std::unexpected(std::move(stopped.error()));
                if (auto logged =
                        root_.logger().error_exception("UniverseServer: Error stopping TCP server",
                                                       ExceptionDiagnostic(stopped.error()));
                    !logged)
                    return std::unexpected(std::move(logged.error()));
            }
            tcpServer_.reset();
        }

        root_.log_map().set("universe_time", universeClock_->time());
        auto update = [&]() -> std::expected<void, StarException> {
            auto binding = root_.content().pin();
            if (auto result = update_lua_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = process_universe_flags_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = remove_timed_ban_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = send_pending_chat_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = update_teams_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = update_ships_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = send_clock_updates_(binding.snapshot()); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = kick_errored_players_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = reap_connections_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = process_planet_type_changes_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = warp_players_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = fly_ships_(binding.snapshot()); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = arrive_ships_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = process_chat_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = send_client_context_updates_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = respond_to_celestial_requests_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = clear_broken_worlds_(binding.snapshot()); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = handle_world_messages_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = handle_universe_messages_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = shutdown_inactive_worlds_(); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = do_triggered_storage_(); !result)
                return std::unexpected(std::move(result.error()));
            return {};
        }();
        if (!update) {
            if (auto logged = root_.logger().error_exception("UniverseServer: exception caught",
                                                             ExceptionDiagnostic(update.error()));
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<unsigned>(*interval)));
    }
    return {};
}

bool UniverseServer::shutdown_threads_joined_() const {
    if (!is_joined() || workerPool_.worker_count() != 0 ||
        (storageWrites_ && storageWrites_->stats().pending) ||
        (tcpServer_ && !tcpServer_->is_closed()) ||
        (connectionServer_ && !connectionServer_->is_closed()))
        return false;
    for (auto const& thread : connectionAcceptThreads_) {
        if (!thread.is_finished())
            return false;
    }
    for (auto const& world : worlds_) {
        if (!world.second)
            continue;
        if (std::holds_alternative<WorldServerPromise::Worker>(world.second->currentPromise)) {
            auto const& promise =
                std::get<WorldServerPromise::Worker>(world.second->currentPromise);
            if (!promise.done())
                return false;
            auto server = promise.get();
            if (!server)
                EmergencyLog::error("UniverseServer: completed world producer failed: {}",
                                    server.error().what());
            else if (server->get() && !server->get()->is_joined())
                return false;
        }
    }
    for (auto const& world : retiringWorlds_) {
        if (!world->is_joined())
            return false;
    }
    for (auto const& system : systemWorlds_) {
        if (!system.second->is_joined())
            return false;
    }
    return true;
}

std::expected<void, StarException> UniverseServer::shutdown_() {
    auto binding = root_.content().pin();
    stopSource_.request_stop();
    std::optional<StarException> error;
    auto record = [&](auto&& result) {
        if (!result) {
            if (error)
                *error =
                    error->with_related(result.error(), "Additional universe shutdown failure");
            else
                error = std::move(result.error());
        }
    };
    auto rejectMessages = [&]() {
        std::unique_lock messageLocker(messageLock_, std::defer_lock);
        lock_with_diagnostics(messageLocker);
        auto messages = std::exchange(universeMessages_, {});
        auto responses = std::exchange(universeMessageResponses_, {});
        auto promises = std::exchange(universeMessagePromises_, {});
        messageLocker.unlock();
        auto rejectRemote = [&](ConnectionId clientId, Uuid const& uuid) {
            if (connectionServer_ && connectionServer_->has_connection(clientId))
                record(connectionServer_
                           ->send_packets(clientId,
                                          {std::make_shared<
                                              UniverseMessageResponse>(std::unexpected(String(
                                                                           "ServerShutdown")),
                                                                       uuid)}));
        };
        for (auto& message : messages) {
            if (std::holds_alternative<RpcPromiseKeeper<Json>>(message.keeper))
                record(std::get<RpcPromiseKeeper<Json>>(message.keeper).fail("ServerShutdown"));
            else {
                auto const& remote = std::get<std::pair<Uuid, ConnectionId>>(message.keeper);
                rejectRemote(remote.second, remote.first);
            }
        }
        for (auto&& response : responses) {
            if (std::holds_alternative<RpcPromiseKeeper<Json>>(response.second.second))
                record(std::get<RpcPromiseKeeper<Json>>(response.second.second)
                           .fail("ServerShutdown"));
            else if (std::holds_alternative<ConnectionId>(response.second.second))
                rejectRemote(std::get<ConnectionId>(response.second.second), response.first);
        }
        for (auto const& promise : promises)
            rejectRemote(promise.second.first, promise.first);
    };
    if (initialized_)
        record(root_.logger().info("UniverseServer: Stopping UniverseServer"));
    record(workerPool_.stop());
    bool producersJoined = workerPool_.worker_count() == 0;
    // Scope failures include loads already retired by polling and previously
    // reported writes. Each future, not the aggregate, owns its diagnostic.
    if (producersJoined && worldLoads_)
        (void)worldLoads_->join();
    if (storageWrites_) {
        auto joined = storageWrites_->join();
        if (!joined && storageWrites_->stats().pending) {
            record(joined);
            return std::unexpected(std::move(*error));
        }
        record(flush_periodic_storage_());
    }
    bool tcpJoined = true;
    if (tcpServer_) {
        record(root_.logger().info("UniverseServer: Stopping TCP Server"));
        record(tcpServer_->stop());
        tcpJoined = tcpServer_->is_closed();
        if (tcpJoined)
            tcpServer_.reset();
    }
    bool acceptsJoined = true;
    {
        std::unique_lock acceptThreadsLocker(connectionAcceptThreadsMutex_, std::defer_lock);
        lock_with_diagnostics(acceptThreadsLocker);
        for (auto& thread : connectionAcceptThreads_) {
            record(thread.finish());
            acceptsJoined &= thread.is_finished();
        }
        if (acceptsJoined)
            connectionAcceptThreads_.clear();
    }
    bool connectionsJoined = true;
    if (connectionServer_) {
        if (producersJoined && tcpJoined && acceptsJoined) {
            rejectMessages();
            for (auto clientId : client_ids())
                record(do_disconnection_(clientId, "ServerShutdown"));
        }
        record(connectionServer_->close());
        connectionsJoined = connectionServer_->is_closed();
    }
    if (connectionsJoined)
        rejectMessages();
    if (!producersJoined || !tcpJoined || !acceptsJoined || !connectionsJoined) {
        if (!error)
            error = UniverseServerException(
                "Universe shutdown still owns unjoined connection or producer threads");
        return std::unexpected(std::move(*error));
    }
    if (initialized_) {
        record(settings_snapshot_(binding.snapshot()).and_then(&StorageSnapshot::write));
        record(save_temp_world_index_());
    }
    bool worldsJoined = true;
    for (auto& world : worlds_) {
        if (!world.second || !world.second->done())
            continue;
        auto server = world.second->get();
        if (!server) {
            record(server);
        } else if (*server) {
            record((*server)->close());
            worldsJoined &= (*server)->is_joined();
        }
    }
    for (auto const& world : retiringWorlds_) {
        record(world->close());
        worldsJoined &= world->is_joined();
    }
    for (auto const& system : systemWorlds_) {
        record(system.second->close());
        worldsJoined &= system.second->is_joined();
    }
    if (!worldsJoined) {
        if (!error)
            error = UniverseServerException("Universe shutdown still owns unjoined world threads");
        return std::unexpected(std::move(*error));
    }
    commandProcessor_.reset();
    chatProcessor_.clear_command_handler();
    record(stop_lua_());
    {
        std::unique_lock locker(mainLock_, std::defer_lock);
        lock_with_diagnostics(locker);
        auto messages = std::exchange(pendingWorldMessages_, {});
        locker.unlock();
        for (auto& worldMessages : messages) {
            for (auto& message : worldMessages.second)
                record(message.promise.cancel("ServerShutdown"));
        }
    }
    if (celestialDatabase_)
        record(celestialDatabase_->close());
    if (error)
        return std::unexpected(std::move(*error));
    initialized_ = false;
    closed_ = true;
    return {};
}

UniverseServer::WorldServerPromise::WorldServerPromise(Producer producer,
                                                       RpcPromise<Snapshot> response)
    : currentPromise(WaitingForChunks{std::move(response), std::move(producer)}) {}

UniverseServer::WorldServerPromise::WorldServerPromise(Load load)
    : currentPromise(std::in_place_type<Worker>, std::move(load)) {}

bool UniverseServer::WorldServerPromise::done() const {
    // Shutdown only needs to retrieve finished native workers, not RPC replies
    // that were never dispatched to the worker pool.
    return std::holds_alternative<Worker>(currentPromise) &&
           std::get<Worker>(currentPromise).done();
}

std::expected<bool, StarException> UniverseServer::WorldServerPromise::poll() {
    if (std::holds_alternative<Worker>(currentPromise))
        return std::get<Worker>(currentPromise).poll();
    auto& waiting = std::get<WaitingForChunks>(currentPromise);
    auto result = waiting.response.poll_result();
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!*result)
        return false;
    auto& reply = **result;
    if (!reply)
        return std::unexpected(UniverseServerException(
            Star::format("UniverseServer: World server promise failed! {}", reply.error())));
    currentPromise.emplace<Worker>(waiting.producer(std::move(*reply)));
    return false;
}

std::expected<std::shared_ptr<WorldServerThread>, StarException>
UniverseServer::WorldServerPromise::get() const {
    if (std::holds_alternative<Worker>(currentPromise)) {
        auto result = std::get<Worker>(currentPromise).get();
        if (!result)
            return std::unexpected(std::move(result.error()));
        return result->get();
    }
    return nullptr;
}

std::expected<void, StarException> UniverseServer::process_universe_flags_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    auto& actions = pendingFlagActions_;
    if (auto incoming = universeSettings_->pull_pending_flag_actions(); !incoming.empty()) {
        if (actions.empty())
            actions = std::move(incoming);
        else
            actions.append_range(std::move(incoming));
    }

    // Keep admission separate from delivery. A failed lookup leaves that action
    // and all unexamined actions ahead of any arrivals on the next pass.
    auto const recheckCount = admittedFlagActions_;
    for (auto i = recheckCount; i < actions.size(); ++i) {
        auto active = instance_world_stored_or_active_(InstanceWorldId(actions[i].targetInstance));
        if (!active) {
            actions.erase_at(admittedFlagActions_, i);
            return std::unexpected(std::move(active.error()));
        }
        if (*active) {
            if (i != admittedFlagActions_)
                actions[admittedFlagActions_] = std::move(actions[i]);
            ++admittedFlagActions_;
        }
    }
    actions.erase_at(admittedFlagActions_, actions.size());

    std::size_t kept = 0;
    std::size_t next = 0;
    auto retireCompleted = make_scope_exit([&] {
        actions.erase_at(kept, next);
        admittedFlagActions_ = actions.size();
    });
    for (; next < actions.size(); ++next) {
        auto& action = actions[next];
        WorldId const id(std::in_place_type<InstanceWorldId>, action.targetInstance);
        if (next < recheckCount) {
            auto active = instance_world_stored_or_active_(std::get<InstanceWorldId>(id));
            if (!active)
                return std::unexpected(std::move(active.error()));
            if (!*active)
                continue;
        }

        auto created = trigger_world_creation_(id);
        if (!created)
            return std::unexpected(std::move(created.error()));
        if (!*created || !**created) {
            if (kept != next)
                actions[kept] = std::move(action);
            ++kept;
            continue;
        }

        locker.unlock();
        auto placed = (**created)->execute_action(
            [&](WorldServerThread&, WorldServer& world) -> std::expected<void, StarException> {
                auto result = world.place_dungeon(action.dungeonId, action.targetPosition, 0);
                if (!result)
                    return std::unexpected(std::move(result.error()));
                return {};
            });
        lock_with_diagnostics(locker);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
    }
    return {};
}

std::expected<void, StarException> UniverseServer::send_pending_chat_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    for (auto const& client : clients_) {
        if (disconnectingClients_.contains(client.first))
            continue;
        auto messages = chatProcessor_.pull_pending_messages(client.first);
        if (!messages)
            return std::unexpected(std::move(messages.error()));
        if (!messages->empty()) {
            List<std::shared_ptr<Packet>> packets;
            packets.reserve(messages->size());
            for (auto& message : *messages)
                packets.push_back(std::make_shared<ChatReceivePacket>(std::move(message)));
            if (auto sent = connectionServer_->send_packets(client.first, std::move(packets));
                !sent)
                return std::unexpected(std::move(sent.error()));
        }
    }
    return {};
}

std::expected<void, StarException> UniverseServer::update_teams_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);

    StringMap<List<Uuid>> connectedPlayers;
    auto const memberships = teamManager_->get_team_memberships();
    for (auto const& [id, client] : clients_) {
        if (disconnectingClients_.contains(id))
            continue;
        auto const& playerUuid = client->player_uuid();
        connectedPlayers[client->player_name()].push_back(playerUuid);

        auto const membership = memberships.find(playerUuid);
        bool const hasMembership = membership != memberships.end();
        auto const currentTeam = client->team();
        EntityDamageTeam nextTeam{TeamType::Friendly};
        if (currentTeam.type == TeamType::PVP) {
            auto number = hasMembership ? membership->second.pvpTeamNumber
                                        : solo_pvp_team(client->client_id());
            nextTeam = EntityDamageTeam(TeamType::PVP, number);
        }
        if (nextTeam != currentTeam)
            client->set_team(nextTeam);

        TextBuffer worldName;
        if (auto written = Star::write_text(worldName, client->player_world_id()); !written)
            return std::unexpected(std::move(written.error()));
        std::array<char, 2 * UUID_SIZE> partyName;
        std::optional<std::string_view> partyChannel;
        if (hasMembership) {
            auto length = hex_encode(membership->second.teamUuid.span(), partyName);
            partyChannel.emplace(partyName.data(), length);
        }
        chatProcessor_.reconcile_channels(id, worldName.view(), partyChannel);
    }

    teamManager_->set_connected_players(std::move(connectedPlayers));
    return {};
}

std::expected<void, StarException> UniverseServer::update_ships_() {
    struct ShipWork {
        std::shared_ptr<ServerClientContext> client;
        std::shared_ptr<WorldServerThread> ship;
        std::shared_ptr<SystemWorldServerThread> system;
        std::optional<SystemWorldServerThread::ClientRegistration> registration;
    };
    struct ShipStructureUpdate {
        ShipUpgrades upgrades;
        WorldChunks chunks;
    };
    SmallVector<ShipWork, 8> clients;
    {
        std::unique_lock locker(mainLock_, std::defer_lock);
        lock_with_diagnostics(locker);
        std::shared_lock clientsLock(clientsLock_);
        clients.reserve(clients_.size());
        for (auto const& [id, client] : clients_) {
            if (disconnectingClients_.contains(id))
                continue;
            auto ship = get_world_(ClientShipWorldId(client->player_uuid()));
            if (!ship)
                return std::unexpected(std::move(ship.error()));
            auto system = client->system_world();
            // Capture the registration before releasing the locks for ship-world work.
            // The same system and connection ID can have a different ship by then.
            auto registration = system ? system->client_registration(id) : std::nullopt;
            clients.emplace_back(client, std::move(*ship), std::move(system), registration);
        }
    }
    for (auto const& [client, ship, system, registration] : clients) {
        auto clientId = client->client_id();
        if (ship) {
            auto seed = client->ship_upgrade_seed();
            auto species = client->ship_species();
            std::optional<ShipStructureUpdate> structureUpdate;
            auto action = ship->execute_action([&](WorldServerThread&, WorldServer& world)
                                                   -> std::expected<void, StarException> {
                auto speciesJson = world.get_property("ship.species");
                if (!speciesJson)
                    return std::unexpected(std::move(speciesJson.error()));
                if (speciesJson->is_type(Json::Type::String)) {
                    auto parsed = speciesJson->as<String>();
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    species = std::move(*parsed);
                } else {
                    if (auto set = world.set_property("ship.species", species); !set)
                        return std::unexpected(std::move(set.error()));
                }
                if (!speciesShips_.contains(species))
                    return root_.logger().warn("UniverseServer: Client {} has unknown ship "
                                               "species '{}', skipping ship update",
                                               clientId, species);
                auto definitions = speciesShips_.get(species);
                if (!definitions)
                    return std::unexpected(std::move(definitions.error()));
                auto const& ships = definitions->get();
                auto level = world.get_property("ship.level");
                if (!level)
                    return std::unexpected(std::move(level.error()));
                unsigned newLevel =
                    ships.empty() ? 0u : std::min<unsigned>(ships.size() - 1, seed.shipLevel);
                if (level->is_type(Json::Type::Int)) {
                    auto oldLevel = level->as<std::uint64_t>();
                    if (!oldLevel)
                        return std::unexpected(std::move(oldLevel.error()));
                    if (*oldLevel < newLevel) {
                        auto upgrades = seed;
                        for (unsigned i = *oldLevel + 1; i <= newLevel; ++i) {
                            auto structure = WorldStructure::create(root_, ships[i]);
                            if (!structure)
                                return std::unexpected(std::move(structure.error()));
                            if (auto set = world.set_central_structure(std::move(*structure)); !set)
                                return std::unexpected(std::move(set.error()));
                            auto config = world.central_structure().config_value("shipUpgrades");
                            if (!config)
                                return std::unexpected(std::move(config.error()));
                            if (auto applied = upgrades.apply(*config); !applied)
                                return std::unexpected(std::move(applied.error()));
                        }
                        auto chunks = world.read_chunks();
                        if (!chunks)
                            return std::unexpected(std::move(chunks.error()));
                        structureUpdate.emplace(std::move(upgrades), std::move(*chunks));
                    }
                }
                auto const& upgrades = structureUpdate ? structureUpdate->upgrades : seed;
                if (auto set = world.set_property("ship.level", upgrades.shipLevel); !set)
                    return std::unexpected(std::move(set.error()));
                if (auto set = world.set_property("ship.maxFuel", upgrades.maxFuel); !set)
                    return std::unexpected(std::move(set.error()));
                if (auto set = world.set_property("ship.crewSize", upgrades.crewSize); !set)
                    return std::unexpected(std::move(set.error()));
                if (auto set = world.set_property("ship.fuelEfficiency", upgrades.fuelEfficiency);
                    !set)
                    return std::unexpected(std::move(set.error()));
                return {};
            });
            if (!action)
                return std::unexpected(std::move(action.error()));
            client->set_ship_species(std::move(species));
            if (structureUpdate) {
                client->commit_ship_structure_upgrades(seed, structureUpdate->upgrades);
                client->update_ship_chunks(std::move(structureUpdate->chunks));
            }
        }
        if (registration)
            static_cast<void>(
                system->set_client_ship_speed(clientId, *registration, client->ship_speed()));
    }
    return {};
}

std::expected<void, StarException>
UniverseServer::send_clock_updates_(ContentSnapshot const& content) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json("/universe_server.config:clockUpdatePacketInterval");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto interval = json->as<std::int64_t>();
    if (!interval)
        return std::unexpected(std::move(interval.error()));
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (now > lastClockUpdateSent_ + std::chrono::milliseconds(*interval)) {
        auto packet = std::make_shared<UniverseTimeUpdatePacket>(universeClock_->time());
        for (auto clientId : clients_ | std::views::keys) {
            if (disconnectingClients_.contains(clientId))
                continue;
            if (auto sent = connectionServer_->send_packets(clientId, {packet}); !sent)
                return std::unexpected(std::move(sent.error()));
        }
        lastClockUpdateSent_ = now;
    }
    return {};
}

std::expected<void, StarException>
UniverseServer::send_client_context_update_(ServerClientContext& client) {
    return client.send_update([&](std::shared_ptr<ClientContextUpdatePacket> const& packet) {
        return connectionServer_->enqueue_packet(client.client_id(), packet);
    });
}

std::expected<void, StarException> UniverseServer::send_client_context_updates_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLock(clientsLock_);

    auto& logMap = root_.log_map();
    std::shared_ptr<LogMapUpdate> debugUpdate;
    // A failed context write or debug send must leave the batch available for retry.
    auto restore = make_scope_exit([&] {
        if (!isLocal_ && debugUpdate)
            logMap.restore_missing(debugUpdate->map);
    });
    bool debugDelivered = false;
    for (auto const& [id, client] : clients_) {
        if (disconnectingClients_.contains(id))
            continue;
        bool connectionClosed = false;
        if (client->server_debug() && client->net_rules().version() >= 17) {
            // The send paths serialize const packets or forward them to the local reader.
            if (!debugUpdate) {
                debugUpdate = std::make_shared<LogMapUpdate>();
                debugUpdate->map = isLocal_ ? logMap.snapshot() : logMap.drain();
            }
            if (auto sent = connectionServer_->enqueue_packet(id, debugUpdate); sent) {
                debugDelivered = true;
            } else {
                auto status = connectionServer_->connection_status(id);
                if (status && status->open)
                    return std::unexpected(std::move(sent.error()));
                connectionClosed = true;
            }
        }
        if (!connectionClosed) {
            if (auto sent = send_client_context_update_(*client); !sent) {
                auto status = connectionServer_->connection_status(id);
                if (status && status->open)
                    return sent;
            }
        }
    }
    if (isLocal_ || !debugUpdate || debugDelivered)
        restore.release();
    if (!isLocal_ && !debugUpdate)
        logMap.clear();
    return {};
}

namespace {
ConnectionId world_transport(ConnectionId clientId) {
    return clientId >= MIN_CLIENT_SUB_WORLD_CONNECTION_ID
               ? sub_world_to_main_connection_id(clientId)
               : clientId;
}
}  // namespace

std::expected<void, StarException> UniverseServer::kick_errored_players_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    for (auto const& worldId : worlds_.keys()) {
        auto world = get_world_(worldId);
        if (!world)
            return std::unexpected(std::move(world.error()));
        if (*world) {
            auto view = (*world)->snapshot();
            for (auto clientId : view.roster->detached)
                pendingDisconnections_.try_emplace(world_transport(clientId),
                                                   "Incoming client packet has caused exception");
        }
    }
    return {};
}

std::expected<void, StarException> UniverseServer::reap_connections_() {
    auto start = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto binding = root_.content().pin();
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json("/universe_server.config:connectionTimeout");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto timeout = json->as<std::int64_t>();
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    {
        std::unique_lock acceptThreadsLocker(connectionAcceptThreadsMutex_, std::defer_lock);
        lock_with_diagnostics(acceptThreadsLocker);
        for (auto it = connectionAcceptThreads_.begin(); it != connectionAcceptThreads_.end();) {
            if (!it->is_running()) {
                if (auto finished = it->finish(); !finished) {
                    if (auto logged =
                            root_.logger().error_exception("UniverseServer: Exception caught "
                                                           "accepting new connection",
                                                           ExceptionDiagnostic(finished.error()));
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                }
            }
            if (it->is_finished())
                it = connectionAcceptThreads_.erase(it);
            else
                ++it;
        }
    }
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    struct PendingDisconnection {
        std::shared_ptr<ServerClientContext> client;
        String reason;
    };
    List<PendingDisconnection> pending;
    if (!pendingDisconnections_.empty()) {
        std::shared_lock clientsLocker(clientsLock_);
        pending.reserve(pendingDisconnections_.size());
        for (auto&& [id, reason] : pendingDisconnections_) {
            if (auto client = clients_.value(id))
                pending.emplace_back(std::move(client), std::move(reason));
        }
        pendingDisconnections_.clear();
    }
    locker.unlock();
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        auto const& [client, reason] = *it;
        if (auto disconnected = do_disconnection_(client->client_id(), reason, client);
            !disconnected) {
            // The attempted session owns its own retry. Restore the untouched
            // suffix without replacing work queued while the locks were released.
            lock_with_diagnostics(locker);
            std::shared_lock clientsLocker(clientsLock_);
            for (++it; it != pending.end(); ++it) {
                auto id = it->client->client_id();
                if (auto current = clients_.find_ref(id); current && current->get() == it->client)
                    pendingDisconnections_.try_emplace(id, std::move(it->reason));
            }
            return std::unexpected(std::move(disconnected.error()));
        }
    }
    std::shared_lock clientsLocker(clientsLock_);
    for (auto clientId : clients_.keys()) {
        auto client = clients_.value(clientId);
        if (!client)  // Another disconnect can complete while the clients lock is released below.
            continue;
        auto status = connectionServer_->connection_status(clientId);
        String reason;
        if (!status || !status->open) {
            if (auto logged = root_.logger().info("UniverseServer: Client {} connection lost",
                                                  client->descriptive_name());
                !logged)
                return std::unexpected(std::move(logged.error()));
            reason = "Disconnected due to connection lost";
        } else if (client->remote_address()) {
            if (start - status->lastActivityTime > std::chrono::milliseconds(*timeout)) {
                if (auto logged =
                        root_.logger().info("UniverseServer: Kicking client {} due to inactivity",
                                            client->descriptive_name());
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                reason = "Disconnected due to inactivity";
            }
        }
        if (!reason.empty()) {
            clientsLocker.unlock();
            auto disconnected = do_disconnection_(clientId, reason, client);
            clientsLocker.lock();
            if (!disconnected)
                return std::unexpected(std::move(disconnected.error()));
        }
    }
    clientsLocker.unlock();
    lock_with_diagnostics(locker);
    auto previous = deadConnections_.size();
    std::optional<StarException> error;
    deadConnections_.filter([&](auto& connection) {
        if (error)
            return true;
        auto sent = connection.first.send();
        if (!sent) {
            error = std::move(sent.error());
            return true;
        }
        if (*sent)
            connection.second = start;
        return connection.first.is_open() &&
               start - connection.second < std::chrono::milliseconds(*timeout);
    });
    if (error)
        return std::unexpected(std::move(*error));
    if (previous > deadConnections_.size())
        return root_.logger().info("UniverseServer: Reaped {} dead connections", previous);
    return {};
}

std::expected<void, StarException> UniverseServer::process_planet_type_changes_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    for (auto const& worldId : worlds_.keys()) {
        if (std::holds_alternative<CelestialWorldId>(worldId)) {
            auto world = get_world_(worldId);
            if (!world)
                return std::unexpected(std::move(world.error()));
            if (*world) {
                locker.unlock();
                auto type = (*world)->pull_new_planet_type();
                lock_with_diagnostics(locker);
                if (!type)
                    return std::unexpected(std::move(type.error()));
                if (*type) {
                    if (auto updated = update_planet_type(std::get<CelestialWorldId>(worldId),
                                                          (*type)->first, (*type)->second);
                        !updated)
                        return std::unexpected(std::move(updated.error()));
                }
            }
        }
    }
    return {};
}

std::expected<void, StarException> UniverseServer::warp_players_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);

    for (auto const& clientId : pendingPlayerWarps_.keys()) {
        auto warpEntry = pendingPlayerWarps_.get(clientId);
        if (!warpEntry)
            return std::unexpected(std::move(warpEntry.error()));
        auto [warpAction, deploy, attempt] = warpEntry->get();

        auto clientContext = clients_.value(clientId);
        if (!clientContext) {
            pendingPlayerWarps_.remove(clientId);
            continue;
        }

        if (pendingDisconnections_.contains(clientId) || disconnectingClients_.contains(clientId)) {
            pendingPlayerWarps_.remove(clientId);
            continue;
        }
        if (std::holds_alternative<WarpToPlayer>(warpAction)) {
            auto const& toPlayerUuid = std::get<WarpToPlayer>(warpAction);
            bool authorized = clientContext->is_admin() || !secureWarps_;
            if (!authorized) {
                auto requesterTeam = teamManager_->get_team(clientContext->player_uuid());
                auto targetTeam = teamManager_->get_team(toPlayerUuid);
                if (requesterTeam && targetTeam && *requesterTeam == *targetTeam)
                    authorized = true;
            }
            if (!authorized) {
                if (auto logged = root_.logger().warn("UniverseServer: Denied WarpToPlayer from "
                                                      "client {} ({}) to UUID {}",
                                                      clientId, clientContext->descriptive_name(),
                                                      toPlayerUuid.hex());
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto sent =
                        connectionServer_
                            ->send_packets(clientId,
                                           {std::make_shared<PlayerWarpResultPacket>(false,
                                                                                     warpAction,
                                                                                     true)});
                    !sent)
                    return std::unexpected(std::move(sent.error()));
                pendingPlayerWarps_.remove(clientId);
                continue;
            }
        }

        auto resolved = resolve_warp_action_(warpAction, clientId, deploy);
        if (!resolved)
            return std::unexpected(std::move(resolved.error()));
        auto warpToWorld = std::move(*resolved);
        // Called under the main lock. A rejected warp leaves an attached player
        // in place. Once detached, try the saved return position, then the default
        // spawn on their own ship, never queueing the same attempt indefinitely.
        auto failWarp = [&](bool invalid) -> std::expected<void, StarException> {
            if (auto sent =
                    connectionServer_
                        ->send_packets(clientId,
                                       {std::make_shared<PlayerWarpResultPacket>(false, warpAction,
                                                                                 invalid)});
                !sent)
                return std::unexpected(std::move(sent.error()));
            auto source = clientContext->player_world();
            if (!source || unavailable_for_warp(*source)) {
                if (!source && attempt == WarpAttempt::Requested) {
                    if (auto back = clientContext->player_return_warp();
                        back && back != warpToWorld) {
                        pendingPlayerWarps_[clientId] = {std::move(back), false,
                                                         WarpAttempt::Return};
                        return {};
                    }
                }
                if (attempt != WarpAttempt::OwnShip &&
                    warpToWorld != WarpToWorld(ClientShipWorldId(clientContext->player_uuid()))) {
                    pendingPlayerWarps_[clientId] = {WarpAlias::OwnShip, false,
                                                     WarpAttempt::OwnShip};
                    return {};
                }
                // No authoritative world can host this session. Don't leave a
                // connected player with neither a world nor a pending warp.
                pendingDisconnections_.try_emplace(clientId, "Unable to return player to a world");
            }
            pendingPlayerWarps_.remove(clientId);
            return {};
        };
        auto created = trigger_world_creation_(warpToWorld.world);
        if (!created)
            return std::unexpected(std::move(created.error()));
        if (*created) {
            auto warpName = Star::print_warp_action(warpToWorld);
            if (!warpName)
                return std::unexpected(std::move(warpName.error()));
            if (auto logged = root_.logger().info("UniverseServer: Warping player {} to {}",
                                                  clientId, *warpName);
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (auto toWorld = **created; toWorld && !unavailable_for_warp(*toWorld)) {
                locker.unlock();
                auto valid = toWorld->spawn_target_valid(warpToWorld.target);
                if (!valid && !recoverable_content_error(valid.error()))
                    return std::unexpected(std::move(valid.error()));
                if (!valid || unavailable_for_warp(*toWorld)) {
                    lock_with_diagnostics(locker);
                    if (auto failed = failWarp(false); !failed)
                        return std::unexpected(std::move(failed.error()));
                    continue;
                }
                if (*valid) {
                    if (auto currentWorld = clientContext->player_world()) {
                        if (!unavailable_for_warp(*currentWorld)) {
                            auto revive = currentWorld->player_revive_position(clientId);
                            if (!revive)
                                return std::unexpected(std::move(revive.error()));
                            if (*revive)
                                clientContext->set_player_return_warp(
                                    WarpToWorld{currentWorld->world_id(),
                                                SpawnTargetPosition(**revive)});
                        }
                        auto packets = currentWorld->remove_client(clientId);
                        if (!packets) {
                            auto finalPackets = currentWorld->pull_outgoing_packets(clientId);
                            if (!finalPackets.empty()) {
                                if (auto sent =
                                        connectionServer_->send_packets(clientId,
                                                                        std::move(finalPackets));
                                    !sent)
                                    return std::unexpected(
                                        packets.error()
                                            .with_related(sent.error(),
                                                          "Sending final world packets failed"));
                            }
                            if (!currentWorld->has_client(clientId))
                                clientContext->clear_player_world();
                            return std::unexpected(std::move(packets.error()));
                        }
                        clientContext->clear_player_world();
                        if (auto sent =
                                connectionServer_->send_packets(clientId, std::move(*packets));
                            !sent)
                            return std::unexpected(std::move(sent.error()));
                        auto name = Star::print_world_id(currentWorld->world_id());
                        if (!name)
                            return std::unexpected(std::move(name.error()));
                        chatProcessor_.leave_channel(clientId, *name);
                    }
                    clientContext->set_orbit_warp_action({});

                    // having stale world ids in the client context is bad,
                    // make sure it's at least null until the next client context update
                    if (auto sent = send_client_context_update_(*clientContext); !sent) {
                        auto status = connectionServer_->connection_status(clientId);
                        if (status && status->open)
                            return std::unexpected(std::move(sent.error()));
                        lock_with_diagnostics(locker);
                        pendingPlayerWarps_.remove(clientId);
                        continue;
                    }

                    // Checking the spawn target validity then adding the client is not
                    // perfect, it can still become invalid in between, if we fail at
                    // adding the client we need to warp them back.
                    auto clientAdded =
                        admit_warp_client(*toWorld, *clientContext, warpToWorld.target);

                    lock_with_diagnostics(locker);
                    if (!clientAdded)
                        return std::unexpected(std::move(clientAdded.error()));
                    if (*clientAdded) {
                        clientContext->set_player_world(toWorld);
                        auto name = Star::print_world_id(warpToWorld.world);
                        if (!name)
                            return std::unexpected(std::move(name.error()));
                        chatProcessor_.join_channel(clientId, *name);

                        if (std::holds_alternative<ClientShipWorldId>(warpToWorld.world)) {
                            if (auto clientId = get_client_for_uuid_(
                                    std::get<ClientShipWorldId>(warpToWorld.world))) {
                                auto owner = clients_.get(*clientId);
                                if (!owner)
                                    return std::unexpected(std::move(owner.error()));
                                if (auto systemWorld = owner->get()->system_world())
                                    clientContext->set_orbit_warp_action(
                                        systemWorld->client_warp_action(*clientId));
                            }
                        }
                    } else {
                        if (auto failed = failWarp(false); !failed)
                            return std::unexpected(std::move(failed.error()));
                        continue;
                    }
                    if (auto sent =
                            connectionServer_
                                ->send_packets(clientId,
                                               {std::make_shared<PlayerWarpResultPacket>(true,
                                                                                         warpAction,
                                                                                         false)});
                        !sent)
                        return std::unexpected(std::move(sent.error()));
                    pendingPlayerWarps_.remove(clientId);
                } else {
                    if (auto logged =
                            root_.logger().info("UniverseServer: Warping player {} failed, "
                                                "invalid spawn target '{}'",
                                                clientId,
                                                Star::print_spawn_target(warpToWorld.target));
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    lock_with_diagnostics(locker);
                    if (auto failed = failWarp(true); !failed)
                        return std::unexpected(std::move(failed.error()));
                }
            } else {
                auto name = Star::print_world_id(warpToWorld.world);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                if (auto logged = root_.logger().info("UniverseServer: Warping player {} failed, "
                                                      "invalid world '{}' or world failed to load",
                                                      clientId, *name);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto failed = failWarp(false); !failed)
                    return std::unexpected(std::move(failed.error()));
            }
        }
    }

    auto relockAfterWorld = [&] {
        // Do not contend for the main lock while pinning the client registry:
        // a disconnect can already hold mainLock_ and await its exclusive lock.
        clientsLocker.unlock();
        lock_with_diagnostics(locker);
        clientsLocker.lock();
    };
    auto changes = std::exchange(subWorldChanges_, {});
    for (auto&& [clientId, change] : changes) {
        for (auto&& [id, world] : change.requests) {
            auto const& client = change.client;
            if (clients_.value(clientId) != client || disconnectingClients_.contains(clientId))
                break;
            if (auto pending = pendingSubWorlds_.find_ref(clientId))
                pending->get().remove(id);

            // A canceled pending add and a detached active world both reach
            // this fence. remove_client shares the world worker lock with its
            // outbound publisher; no old producer can send after it returns.
            auto detached = [&]() -> std::expected<void, StarException> {
                List<std::shared_ptr<Packet>> finalPackets;
                if (auto currentWorld = client->sub_world(id)) {
                    locker.unlock();
                    auto removed =
                        currentWorld->remove_client(main_to_sub_world_connection_id(clientId));
                    if (removed) {
                        client->clear_sub_world(id);
                        finalPackets = std::move(*removed);
                    }
                    relockAfterWorld();
                    if (!removed)
                        return std::unexpected(std::move(removed.error()));
                    if (clients_.value(clientId) != client ||
                        disconnectingClients_.contains(clientId))
                        return {};
                }
                if (!world)
                    finalPackets.push_back(std::make_shared<ClientSubWorldReject>(id));
                else if (std::holds_alternative<std::monostate>(*world) &&
                         client->net_rules().supports_sub_world_retirement())
                    finalPackets.push_back(
                        std::make_shared<
                            ClientSubWorldPackets>(id, List<std::shared_ptr<Packet>>{
                                                           std::make_shared<WorldStopPacket>(
                                                               String(SUB_WORLD_RETIREMENT_ACK))}));
                if (finalPackets.empty())
                    return {};
                return connectionServer_->send_packets(clientId, std::move(finalPackets));
            }();
            if (!detached) {
                if (clients_.value(clientId) == client && !disconnectingClients_.contains(clientId))
                    pendingDisconnections_[clientId] = "Client subworld detach failed";
                if (auto logged =
                        root_.logger()
                            .error_exception("UniverseServer: Client subworld detach failed",
                                             ExceptionDiagnostic(detached.error()));
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                break;
            }
            if (world && !std::holds_alternative<std::monostate>(*world) &&
                clients_.value(clientId) == client && !disconnectingClients_.contains(clientId))
                pendingSubWorlds_[clientId][id] = std::move(*world);
        }
    }

    for (auto clientId : pendingSubWorlds_.keys()) {
        auto client = clients_.value(clientId);
        if (!client || disconnectingClients_.contains(clientId)) {
            pendingSubWorlds_.remove(clientId);
            continue;
        }
        for (auto id : pendingSubWorlds_[clientId].keys()) {
            if (clients_.value(clientId) != client || disconnectingClients_.contains(clientId))
                break;
            auto& pending = pendingSubWorlds_[clientId];
            auto world = pending.get(id);
            if (!world)
                return std::unexpected(std::move(world.error()));
            auto created = trigger_world_creation_(world->get());
            if (!created)
                return std::unexpected(std::move(created.error()));
            if (!*created)
                continue;
            auto name = Star::print_world_id(world->get());
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (auto logged =
                    root_.logger().info("UniverseServer: Sending player {} subworld {} to {}",
                                        clientId, id, *name);
                !logged)
                return std::unexpected(std::move(logged.error()));

            if (auto toWorld = **created) {
                locker.unlock();
                auto added =
                    toWorld->add_client(main_to_sub_world_connection_id(clientId), SpawnTarget(),
                                        !client->remote_address(), client->can_become_admin(),
                                        client->net_rules(), id);
                if (added && *added)
                    client->set_sub_world(id, toWorld);
                relockAfterWorld();
                if (!added)
                    return std::unexpected(std::move(added.error()));
                if (clients_.value(clientId) != client || disconnectingClients_.contains(clientId))
                    break;
                if (*added) {
                    pendingSubWorlds_[clientId].remove(id);
                    continue;
                }
            }
            if (auto logged = root_.logger().info("UniverseServer: Player {} subworld {} failed "
                                                  "to enter world '{}'",
                                                  clientId, id, *name);
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (auto sent =
                    connectionServer_->send_packets(clientId,
                                                    {std::make_shared<ClientSubWorldReject>(id)});
                !sent)
                return std::unexpected(std::move(sent.error()));
            pendingSubWorlds_[clientId].remove(id);
        }
        if (auto pending = pendingSubWorlds_.find_ref(clientId); pending && pending->get().empty())
            pendingSubWorlds_.remove(clientId);
    }
    return {};
}

std::expected<void, StarException> UniverseServer::fly_ships_(ContentSnapshot const& content) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);

    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto waitJson = (*assets)->json("/universe_server.config:queuedFlightWaitTime");
    if (!waitJson)
        return std::unexpected(std::move(waitJson.error()));
    auto wait = waitJson->as<double>();
    if (!wait)
        return std::unexpected(std::move(wait.error()));
    double queuedFlightWaitTime = *wait;
    for (auto clientId : queuedFlights_.keys()) {
        if (!pendingFlights_.contains(clientId) && !pendingArrivals_.contains(clientId)) {
            auto flightEntry = queuedFlights_.get(clientId);
            if (!flightEntry)
                return std::unexpected(std::move(flightEntry.error()));
            auto& flight = flightEntry->get();
            if (!flight.second.has_value())
                flight.second = universeClock_->time() + queuedFlightWaitTime;
            else if (universeClock_->time() > *flight.second)
                pendingFlights_.set(clientId, flight.first);

            if (pendingFlights_.contains(clientId))
                queuedFlights_.remove(clientId);
        }
    }

    for (auto it = pendingFlights_.begin(); it != pendingFlights_.end();) {
        auto process = [&]() -> std::expected<bool, StarException> {
            auto const& p = *it;
            ConnectionId clientId = p.first;
            Vec3I system = std::get<0>(p.second);
            SystemLocation location = std::get<1>(p.second);
            Json settings = std::get<2>(p.second);

            auto clientContext = clients_.value(clientId);
            if (!clientContext)
                return true;

            auto clientSystem = clientContext->system_world();
            if (!clientSystem)
                system = Vec3I();

            if (system != Vec3I() && clientContext->ship_coordinate().location() == system &&
                clientContext->ship_location() == location)
                return true;

            // if the ship is flying to another system do nothing
            // if the ship is flying within the target system, just update the ship destination
            if (pendingArrivals_.contains(clientId)) {
                return true;
            }

            auto maybeClientShip =
                trigger_world_creation_(ClientShipWorldId(clientContext->player_uuid()));
            if (!maybeClientShip)
                return std::unexpected(std::move(maybeClientShip.error()));
            if (!*maybeClientShip)
                return false;  // ship is not loaded yet
            auto clientShip = **maybeClientShip;
            if (!clientShip)
                return true;  // ship is broken

            CelestialCoordinate destination = std::holds_alternative<CelestialCoordinate>(location)
                                                  ? std::get<CelestialCoordinate>(location)
                                                  : CelestialCoordinate(system);
            bool interstellar =
                clientSystem ? clientContext->ship_coordinate().location() != system : true;
            if (!interstellar) {
                // don't fly to null locations in the same system
                if (std::holds_alternative<std::monostate>(location))
                    return true;

                clientSystem->set_client_destination(clientId, location);
            } else if (system != Vec3I()) {
                // changing systems
                if (auto removed = clientSystem->remove_client(clientId); !removed)
                    return std::unexpected(std::move(removed.error()));
                clientContext->clear_system_world();

                if (!std::holds_alternative<std::monostate>(location))
                    queuedFlights_.set(clientId, {std::make_tuple(system, location, settings), {}});

                destination = CelestialCoordinate(system);
            }

            auto logged =
                destination.is_null()
                    ? root_.logger().info("Flying ship for player {} to new starter world",
                                          clientId)
                    : root_.logger().info("Flying ship for player {} to {}", clientId, destination);
            if (!logged)
                return std::unexpected(std::move(logged.error()));

            bool startInWarp = system == Vec3I();
            locker.unlock();
            auto action =
                clientShip->execute_action([&](WorldServerThread&, WorldServer& worldServer) {
                    return worldServer.start_flying_sky(interstellar, startInWarp, settings);
                });
            auto ship = clientShip->snapshot();
            lock_with_diagnostics(locker);
            if (!action)
                return std::unexpected(std::move(action.error()));

            clientContext->set_ship_coordinate(CelestialCoordinate(system));
            clientContext->set_orbit_warp_action({});
            for (auto clientId : ship.roster->registered) {
                if (auto clientContext = clients_.value(clientId))
                    clientContext->set_orbit_warp_action({});
            }

            pendingArrivals_.set(clientId, destination);

            return true;
        }();
        if (!process)
            return std::unexpected(std::move(process.error()));
        if (*process)
            it = pendingFlights_.erase(it);
        else
            ++it;
    }
    return {};
}

std::expected<void, StarException> UniverseServer::arrive_ships_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);

    for (auto it = pendingArrivals_.begin(); it != pendingArrivals_.end();) {
        auto process = [&]() -> std::expected<bool, StarException> {
            auto&& p = *it;
            auto& clientId = p.first;
            auto& coordinate = p.second;

            if (!coordinate) {
                auto starter = next_starter_world_();
                if (!starter)
                    return std::unexpected(std::move(starter.error()));
                coordinate = starter->value_or(CelestialCoordinate{});
            }

            if (!coordinate)
                return false;

            auto clientContext = clients_.value(clientId);
            if (!clientContext)
                return true;

            auto clientSystem = clientContext->system_world();
            if (!clientSystem) {
                auto created = create_system_world_(coordinate.location());
                if (!created)
                    return std::unexpected(std::move(created.error()));
                clientSystem = std::move(*created);
                auto added =
                    clientSystem->add_client(clientId, clientContext->player_uuid(),
                                             clientContext->ship_speed(),
                                             coordinate.is_system() ? SystemLocation{}
                                                                    : SystemLocation{coordinate});
                if (!added)
                    return std::unexpected(std::move(added.error()));

                clientContext->set_system_world(clientSystem);
            }

            auto location = clientSystem->client_ship_location(clientId);
            if (!location)
                return std::unexpected(std::move(location.error()));
            if (std::holds_alternative<std::monostate>(*location))
                return false;
            if (!coordinate.is_system()) {
                auto created = trigger_world_creation_(CelestialWorldId(coordinate));
                if (!created)
                    return std::unexpected(std::move(created.error()));
                if (!*created)
                    return false;
            }
            if (auto logged =
                    root_.logger().info("UniverseServer: Arriving ship for player {} at {}",
                                        clientId, coordinate);
                !logged)
                return std::unexpected(std::move(logged.error()));

            // world is loaded, ship has arrived
            clientContext->set_ship_coordinate(coordinate);
            clientContext->set_ship_location(*location);
            auto clientShip = create_world_(ClientShipWorldId(clientContext->player_uuid()));
            if (!clientShip)
                return std::unexpected(std::move(clientShip.error()));
            if (*clientShip) {
                auto skyParameters = clientSystem->client_sky_parameters(clientId);
                if (!skyParameters)
                    return std::unexpected(std::move(skyParameters.error()));
                locker.unlock();
                auto action =
                    (*clientShip)
                        ->execute_action([&](WorldServerThread&, WorldServer& worldServer) {
                            return worldServer.stop_flying_sky_at(*skyParameters);
                        });
                auto ship = (*clientShip)->snapshot();
                lock_with_diagnostics(locker);
                if (!action)
                    return std::unexpected(std::move(action.error()));

                for (auto shipClientId : ship.roster->registered) {
                    if (auto clientContext = clients_.value(shipClientId))
                        clientContext->set_orbit_warp_action(
                            clientSystem->client_warp_action(clientId));
                }
            }
            return true;
        }();
        if (!process)
            return std::unexpected(std::move(process.error()));
        if (*process)
            it = pendingArrivals_.erase(it);
        else
            ++it;
    }
    return {};
}

std::expected<void, StarException> UniverseServer::respond_to_celestial_requests_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    for (auto&& entry : pendingCelestialRequests_) {
        List<CelestialResponse> responses;
        auto& requests = entry.second;
        auto keep = requests.begin();
        for (auto it = requests.begin(); it != requests.end(); ++it) {
            if (!it->done()) {
                if (keep != it)
                    *keep = std::move(*it);
                ++keep;
                continue;
            }
            auto response = it->get();
            if (!response) {
                if (auto logged =
                        root_.logger()
                            .warn_exception(Star::format("UniverseServer: Dropping celestial "
                                                         "request for client {}",
                                                         entry.first),
                                            ExceptionDiagnostic(response.error()));
                    !logged) {
                    // Commit the consumed prefix, leaving unexamined promises for the next tick.
                    requests.erase(keep, std::next(it));
                    return std::unexpected(std::move(logged.error()));
                }
                continue;
            }
            // The queue holds the only consumer handle; move the response before erasing it.
            if (responses.empty())
                responses.reserve(static_cast<std::size_t>(requests.end() - it));
            responses.push_back(std::move(response->get()));
        }
        requests.erase(keep, requests.end());
        if (!responses.empty() && clients_.contains(entry.first)) {
            if (auto sent =
                    connectionServer_->send_packets(entry.first,
                                                    {std::make_shared<CelestialResponsePacket>(
                                                        std::move(responses))});
                !sent)
                return std::unexpected(std::move(sent.error()));
        }
    }
    Star::erase_if(pendingCelestialRequests_,
                   [](auto const& entry) { return entry.second.empty(); });
    return {};
}

namespace {

// Validate the entire edit before publishing any field to the next script.
std::expected<bool, StarException> apply_chat_edit(Json const& edit, String& message,
                                                   ChatSendMode& mode, JsonObject& data) {
    auto discard = edit.get<bool>("discard", false);
    if (!discard || *discard)
        return discard;
    auto replacement = edit.opt<String>("message");
    if (!replacement)
        return std::unexpected(std::move(replacement.error()));
    if (*replacement) {
        if (auto valid = (*replacement)->size(); !valid)
            return std::unexpected(std::move(valid.error()));
    }
    auto channel = edit.opt<String>("sendMode");
    if (!channel)
        return std::unexpected(std::move(channel.error()));
    auto nextMode = mode;
    if (*channel) {
        auto parsed = enum_value<CHAT_SEND_MODE_NAMES>(**channel);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        nextMode = *parsed;
    }
    auto metadata = edit.opt<JsonObject>("data");
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    if (*replacement)
        message = std::move(**replacement);
    mode = nextMode;
    if (*metadata)
        data = std::move(**metadata);
    return false;
}

}  // namespace

std::expected<bool, StarException> UniverseServer::filter_chat_(ConnectionId clientId,
                                                                PendingChat& chat) {
    auto text = ChatProcessor::chat_text(chat.message.utf8());
    if (!text)
        return false;  // Commands, including private /w, never enter the hook chain.

    auto generation = std::pair{root_.content().publication(), luaRoot_->generation()};
    if (chatHookGeneration_ != generation) {
        chatHooks_.clear();
        for (auto const& entry : scriptContexts_) {
            auto present = recover_lua_script_error(entry.second->has_method("chatMessage"));
            if (!present)
                return std::unexpected(std::move(present.error()));
            if (*present)
                chatHooks_.push_back({entry.first.utf8(), *entry.second});
        }
        std::ranges::sort(chatHooks_, {}, &ChatHook::name);
        chatHookGeneration_ = generation;
    }
    if (chatHooks_.empty())
        return false;

    if (text->size() != chat.message.utf8().size())
        chat.message = String(*text);
    // Binary peers can send an unknown mode byte. Match the router's local fallback.
    if (chat.sendMode != ChatSendMode::Broadcast && chat.sendMode != ChatSendMode::Party)
        chat.sendMode = ChatSendMode::Local;
    for (auto const& [name, script] : chatHooks_) {
        auto mode = enum_name<CHAT_SEND_MODE_NAMES>(chat.sendMode);
        if (!mode)
            return std::unexpected(std::move(mode.error()));
        auto result = recover_lua_script_error(script.get().invoke<Json>("chatMessage", clientId,
                                                                         chat.message,
                                                                         String(*mode), chat.data));
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (!*result || (**result).is_null())
            continue;
        auto discard = apply_chat_edit(**result, chat.message, chat.sendMode, chat.data);
        if (!discard) {
            if (auto logged = root_.logger().warn("UniverseServer: Ignoring invalid chatMessage "
                                                  "result from '{}': {}",
                                                  name, discard.error().what());
                !logged)
                return std::unexpected(std::move(logged.error()));
        } else if (*discard)
            return true;
    }
    // The router parses leading slashes. Hook output is always literal chat.
    if (chat.message.utf8().starts_with('/'))
        chat.message.prepend("/");
    return false;
}

std::expected<void, StarException> UniverseServer::process_chat_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto batch = std::exchange(pendingChat_, {});
    locker.unlock();

    for (auto&& [clientId, pending] : batch) {
        // Fence session retirement, not the client registry: Lua and commands
        // may query clients, route messages or queue more universe work.
        std::lock_guard scripts(scriptLock_);
        std::shared_lock clientsLocker(clientsLock_);
        auto client = clients_.value(clientId);
        if (!client || disconnectingClients_.contains(clientId))
            continue;
        clientsLocker.unlock();
        for (auto& chat : pending) {
            if (chat.origin.lock() != client)
                continue;
            if (client->remote_address()) {
                if (auto logged =
                        root_.logger().info("Chat: <{}> {}", client->player_name(), chat.message);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
            }
            if (!scriptContexts_.empty()) {
                auto discard = filter_chat_(clientId, chat);
                if (!discard)
                    return std::unexpected(std::move(discard.error()));
                if (*discard)
                    continue;
            }
            auto sent = [&]() -> std::expected<void, StarException> {
                if (chat.sendMode == ChatSendMode::Broadcast)
                    return chatProcessor_.broadcast(clientId, chat.message, std::move(chat.data));
                if (chat.sendMode == ChatSendMode::Party) {
                    if (auto team = teamManager_->get_team(client->player_uuid()))
                        return chatProcessor_.message(clientId, MessageContext::Party, team->hex(),
                                                      chat.message, std::move(chat.data));
                }
                auto world = Star::print_world_id(client->player_world_id());
                if (!world)
                    return std::unexpected(std::move(world.error()));
                return chatProcessor_.message(clientId, MessageContext::Local, *world, chat.message,
                                              std::move(chat.data));
            }();
            if (!sent)
                return std::unexpected(std::move(sent.error()));
        }
    }
    return chatProcessor_.update_promises();
}

std::expected<void, StarException>
UniverseServer::clear_broken_worlds_(ContentSnapshot const& content) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() +
                                                                std::chrono::microseconds(500)) >=
        clearBrokenWorldsDeadline_) {
        for (auto it = worlds_.begin(); it != worlds_.end();) {
            if (!it->second) {
                auto name = Star::print_world_id(it->first);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                if (auto logged =
                        root_.logger().info("UniverseServer: Clearing broken world {}", *name);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                disconnectedClientWorlds_.remove(it->first);
                it = worlds_.erase(it);
            } else {
                ++it;
            }
        }
        auto assets = content.get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = (*assets)->json("/universe_server.config:clearBrokenWorldsInterval");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto interval = json->as<std::int64_t>();
        if (!interval)
            return std::unexpected(std::move(interval.error()));
        clearBrokenWorldsDeadline_ =
            std::chrono::time_point_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() + std::chrono::microseconds(500)) +
            std::chrono::milliseconds(*interval);
    }
    return {};
}

std::expected<void, StarException> UniverseServer::handle_world_messages_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);
    for (auto it = pendingWorldMessages_.begin(); it != pendingWorldMessages_.end();) {
        auto created = trigger_world_creation_(it->first);
        if (!created)
            return std::unexpected(std::move(created.error()));
        if (!*created) {
            ++it;
            continue;
        }
        auto const& world = **created;
        std::expected<void, StarException> settled;
        if (world) {
            // Leave messages waiting for a world that has not started. Once handed off,
            // the worker owns the batch even if its inbox closes before submission.
            if (!world->is_running()) {
                ++it;
                continue;
            }
            settled = world->pass_messages(std::move(it->second));
        } else {
            for (auto& message : it->second) {
                if (auto failed = message.promise.fail("Error creating world"); !failed && settled)
                    settled = std::unexpected(std::move(failed.error()));
            }
        }
        it = pendingWorldMessages_.erase(it);
        if (!settled)
            return std::unexpected(std::move(settled.error()));
    }
    return {};
}

std::expected<void, StarException> UniverseServer::handle_universe_messages_() {
    for (auto const& uuid : universeMessagePromises_.keys()) {
        auto& entry = universeMessagePromises_[uuid];
        {
            std::shared_lock clientsLocker(clientsLock_);
            if (!clients_.value(entry.first)) {
                universeMessagePromises_.remove(uuid);
                continue;
            }
        }
        auto finished = entry.second.finished();
        if (!finished)
            return std::unexpected(std::move(finished.error()));
        if (!*finished)
            continue;
        auto result = entry.second.result();
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result) {
            if (auto sent =
                    connectionServer_
                        ->send_packets(entry.first,
                                       {std::make_shared<UniverseMessageResponse>(**result, uuid)});
                !sent)
                return std::unexpected(std::move(sent.error()));
        } else {
            auto error = entry.second.error();
            if (!error)
                return std::unexpected(std::move(error.error()));
            if (auto sent =
                    connectionServer_
                        ->send_packets(entry.first,
                                       {std::make_shared<UniverseMessageResponse>(std::unexpected(
                                                                                      **error),
                                                                                  uuid)});
                !sent)
                return std::unexpected(std::move(sent.error()));
        }
        universeMessagePromises_.remove(uuid);
    }
    std::unique_lock locker(messageLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto messages = std::exchange(universeMessages_, {});
    locker.unlock();
    std::optional<StarException> error;
    for (auto& message : messages) {
        auto processed = [&]() -> std::expected<void, StarException> {
            bool remote = std::holds_alternative<std::pair<Uuid, ConnectionId>>(message.keeper);
            auto response = receive_message(message.message, !remote, message.args);
            if (remote) {
                auto [uuid, clientId] = std::get<std::pair<Uuid, ConnectionId>>(message.keeper);
                if (!response)
                    return connectionServer_
                        ->send_packets(clientId,
                                       {std::make_shared<
                                           UniverseMessageResponse>(std::unexpected(
                                                                        String(std::string_view(
                                                                            response.error()
                                                                                .what()))),
                                                                    uuid)});
                if (!*response)
                    return connectionServer_
                        ->send_packets(clientId,
                                       {std::make_shared<
                                           UniverseMessageResponse>(std::unexpected(String(
                                                                        "Message not handled "
                                                                        "by universe")),
                                                                    uuid)});
                if (std::holds_alternative<RpcPromise<Json>>(**response)) {
                    universeMessagePromises_[uuid] = {clientId, std::get<RpcPromise<Json>>(
                                                                    std::move(**response))};
                    return {};
                }
                return connectionServer_
                    ->send_packets(clientId,
                                   {std::make_shared<UniverseMessageResponse>(std::get<Json>(
                                                                                  std::move(
                                                                                      **response)),
                                                                              uuid)});
            }
            auto& keeper = std::get<RpcPromiseKeeper<Json>>(message.keeper);
            if (!response)
                return keeper.fail(String(std::string_view(response.error().what())));
            if (!*response)
                return keeper.fail("Message not handled by universe");
            if (std::holds_alternative<RpcPromise<Json>>(**response))
                return keeper.chain(std::get<RpcPromise<Json>>(std::move(**response)));
            return keeper.fulfill(std::get<Json>(std::move(**response)));
        }();
        if (!processed) {
            if (error)
                *error =
                    error->with_related(processed.error(), "Additional universe message failure");
            else
                error = std::move(processed.error());
        }
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> UniverseServer::shutdown_inactive_worlds_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);

    // Shutdown idle and errored worlds.
    for (auto const& worldId : worlds_.keys()) {
        auto loaded = get_world_(worldId, true);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        bool disconnected = disconnectedClientWorlds_.contains(worldId);
        if (auto world = *loaded) {
            clientsLocker.unlock();
            locker.unlock();
            bool errored = !disconnected && world->server_error_occurred();
            if (disconnected) {
                if (auto stopped = world->stop();
                    !stopped && (!world->is_joined() || stopped.error().has_related_error()))
                    return std::unexpected(std::move(stopped.error()));
            } else if (errored) {
                auto stopped = world->stop();
                if (!stopped && (!world->is_joined() || stopped.error().has_related_error()))
                    return std::unexpected(std::move(stopped.error()));
                auto name = Star::print_world_id(worldId);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                if (auto logged =
                        root_.logger().error("UniverseServer: World {} has stopped due to an error",
                                             *name);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (!stopped) {
                    if (auto logged =
                            root_.logger().error_exception("UniverseServer: World shutdown error",
                                                           ExceptionDiagnostic(stopped.error()));
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                }
            } else if (auto view = world->snapshot();
                       view.roster->registered.empty() && view.shouldExpire) {
                lock_with_diagnostics(locker);
                clientsLocker.lock();
                bool anyPendingWarps = false;
                for (auto const& p : pendingPlayerWarps_) {
                    auto warp = resolve_warp_action_(p.second.action, p.first, p.second.deploy);
                    if (!warp)
                        return std::unexpected(std::move(warp.error()));
                    if (warp->world == world->world_id()) {
                        anyPendingWarps = true;
                        break;
                    }
                }
                if (!anyPendingWarps) {
                    for (auto const& p : pendingSubWorlds_) {
                        for (auto const& ps : p.second) {
                            if (ps.second == world->world_id()) {
                                // not really a warp, but close enough.
                                anyPendingWarps = true;
                                break;
                            }
                        }
                        if (anyPendingWarps) {
                            break;
                        }
                    }
                }

                clientsLocker.unlock();
                locker.unlock();
                if (!anyPendingWarps) {
                    auto name = Star::print_world_id(worldId);
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    if (auto logged =
                            root_.logger().info("UniverseServer: Stopping idle world {}", *name);
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    if (auto stopped = world->stop(); !stopped)
                        return std::unexpected(std::move(stopped.error()));
                }
            }
            lock_with_diagnostics(locker);
            clientsLocker.lock();
            if (errored) {
                if (auto died = world_died_with_error_(worldId); !died)
                    return std::unexpected(std::move(died.error()));
            }
            if (world->is_joined()) {
                auto view = world->snapshot();
                auto const& kickClients = view.roster->registered;
                if (!kickClients.empty()) {
                    auto name = Star::print_world_id(worldId);
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    if (auto logged = root_.logger().info("UniverseServer: World {} shutdown, "
                                                          "kicking/removing {} players/subworlds",
                                                          *name, kickClients.size());
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    for (auto clientId : kickClients) {
                        if (clientId >= MIN_CLIENT_SUB_WORLD_CONNECTION_ID) {
                            // subworlds are immediately removed
                            auto swid = view.roster->subWorlds.value(clientId);
                            auto cid = sub_world_to_main_connection_id(clientId);
                            auto packets = world->remove_client(clientId);
                            if (!packets) {
                                auto finalPackets = world->pull_outgoing_packets(clientId);
                                if (!finalPackets.empty()) {
                                    if (auto sent =
                                            connectionServer_->send_packets(cid, std::move(
                                                                                     finalPackets));
                                        !sent)
                                        return std::unexpected(
                                            packets.error().with_related(sent.error(),
                                                                         "Sending final subworld "
                                                                         "packets failed"));
                                }
                                if (!world->has_client(clientId)) {
                                    auto client = clients_.get(cid);
                                    if (!client)
                                        return std::unexpected(
                                            packets.error().with_related(client.error(),
                                                                         "Finding departing "
                                                                         "subworld client failed"));
                                    client->get()->clear_sub_world(swid);
                                }
                                return std::unexpected(std::move(packets.error()));
                            }
                            if (auto sent =
                                    connectionServer_->send_packets(cid, std::move(*packets));
                                !sent)
                                return std::unexpected(std::move(sent.error()));
                            auto client = clients_.get(cid);
                            if (!client)
                                return std::unexpected(std::move(client.error()));
                            client->get()->clear_sub_world(swid);
                        } else {
                            auto client = clients_.value(clientId);
                            if (!client || client->player_world() != world)
                                return std::unexpected(UniverseServerException(
                                    "Stopped world has a mismatched player registration"));
                            // Keep the worker attached until its final packets are delivered,
                            // but never save it as a return point or fall back to it.
                            auto home = WarpToWorld(ClientShipWorldId(client->player_uuid()));
                            client->set_player_revive_warp(home);
                            if (client->player_return_warp().world == worldId)
                                client->set_player_return_warp({});
                            if (!pendingDisconnections_.contains(clientId))
                                pendingPlayerWarps_[clientId] = {WarpAlias::OwnShip, false,
                                                                 WarpAttempt::OwnShip};
                        }
                    }
                }

                if (!disconnectedClientWorlds_.contains(worldId)) {
                    std::optional<Uuid> owner;
                    if (std::holds_alternative<ClientShipWorldId>(worldId))
                        owner = std::get<ClientShipWorldId>(worldId);
                    else if (std::holds_alternative<ClientCustomWorldId>(worldId))
                        owner = std::get<ClientCustomWorldId>(worldId).uuid;
                    if (auto ownerId = owner ? get_client_for_uuid_(*owner) : std::nullopt) {
                        auto client = clients_.value(*ownerId);
                        clientsLocker.unlock();
                        locker.unlock();
                        auto snapshot = snapshot_client_world(*world, ClientWorldSample::AfterStop);
                        lock_with_diagnostics(locker);
                        clientsLocker.lock();
                        if (!disconnectedClientWorlds_.contains(worldId) &&
                            clients_.value(*ownerId) == client) {
                            if (!snapshot)
                                return std::unexpected(std::move(snapshot.error()));
                            if (*snapshot) {
                                if (std::holds_alternative<ClientCustomWorldId>(worldId))
                                    client
                                        ->update_custom_world_chunks(std::get<ClientCustomWorldId>(
                                                                         worldId)
                                                                         .name,
                                                                     std::move(**snapshot), false);
                                else
                                    client->update_ship_chunks(std::move(**snapshot));
                            }
                        }
                    }
                }
                retiringWorlds_.push_back(std::move(world));

                worlds_.remove(worldId);
                disconnectedClientWorlds_.remove(worldId);
                if (std::holds_alternative<InstanceWorldId>(worldId)) {
                    std::lock_guard indexLock(tempWorldIndexMutex_);
                    auto entry = tempWorldIndex_.find(std::get<InstanceWorldId>(worldId));
                    if (entry != tempWorldIndex_.end())
                        entry->second.first = universeClock_->milliseconds();
                }
            }
        } else if (disconnected && !worlds_.value(worldId)) {
            worlds_.remove(worldId);
            disconnectedClientWorlds_.remove(worldId);
        }
    }
    clientsLocker.unlock();

    // A queued warp is not a completed departure: warpPlayers() must first
    // remove the client and send its GiveItem/WorldStop (and other final) packets.
    // Keep only ownership here, not routing by ID, so an errored ship can be
    // recreated while clients still reference its stopped predecessor.
    for (std::size_t i = 0; i < retiringWorlds_.size();) {
        auto world = retiringWorlds_[i];
        if (world->snapshot().roster->registered.empty()) {
            locker.unlock();
            auto closed = world->close();
            lock_with_diagnostics(locker);
            if (!closed)
                return std::unexpected(std::move(closed.error()));
            retiringWorlds_.erase_at(i);
        } else {
            ++i;
        }
    }

    if (auto expired = expire_temp_worlds_(); !expired)
        return std::unexpected(std::move(expired.error()));
    for (auto it = systemWorlds_.begin(); it != systemWorlds_.end();) {
        if (!it->second->no_clients()) {
            ++it;
            continue;
        }
        auto closed = it->second->close();
        if (closed || (it->second->is_joined() && !it->second->has_pending_final_store()))
            it = systemWorlds_.erase(it);
        if (!closed)
            return std::unexpected(std::move(closed.error()));
    }
    return {};
}

std::expected<void, StarException> UniverseServer::expire_temp_worlds_() {
    std::optional<Set<InstanceWorldId>> dockWorlds;
    std::unique_lock indexLock(tempWorldIndexMutex_);
    for (auto it = tempWorldIndex_.begin(); it != tempWorldIndex_.end();) {
        auto const& [id, expiry] = *it;
        if (universeClock_->milliseconds() <= expiry.first + expiry.second ||
            worlds_.contains(WorldId(id))) {
            ++it;
            continue;
        }

        // The main lock prevents a producer from being registered for this candidate.
        // Workers may insert other IDs without invalidating the ordered map iterator.
        if (!dockWorlds) {
            dockWorlds.emplace();
            for (auto const& system : systemWorlds_ | std::views::values) {
                indexLock.unlock();
                auto activeWorlds = system->active_instance_worlds();
                indexLock.lock();
                for (auto& active : activeWorlds) {
                    if (tempWorldIndex_.contains(active))
                        dockWorlds->add(std::move(active));
                }
            }
        }
        if (dockWorlds->contains(id)) {
            ++it;
            continue;
        }

        indexLock.unlock();
        auto name = Star::print_world_id(id);
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (auto logged = root_.logger().info("UniverseServer: Expiring temporary world {}", *name);
            !logged)
            return std::unexpected(std::move(logged.error()));
        auto path = temp_world_file_(id);
        auto exists = File::is_regular_file(path);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (*exists) {
            if (auto removed = File::remove(path); !removed)
                return std::unexpected(std::move(removed.error()));
        }
        indexLock.lock();
        it = tempWorldIndex_.erase(it);
    }
    return {};
}

std::expected<void, StarException> UniverseServer::flush_periodic_storage_() {
    if (!pendingStorage_)
        return {};
    auto saved = pendingStorage_->get();
    pendingStorage_.reset();
    return saved;
}

std::expected<void, StarException> UniverseServer::do_triggered_storage_() {
    // Never queue a second writer. If a deadline passes during a slow write,
    // the first tick after completion captures the latest state.
    if (pendingStorage_) {
        if (!pendingStorage_->done())
            return {};
        if (auto saved = flush_periodic_storage_(); !saved) {
            storageTriggerDeadline_ = {};
            return saved;
        }
    }
    List<std::shared_ptr<ServerClientContext>> clients;
    {
        std::unique_lock mainLock(mainLock_, std::defer_lock);
        lock_with_diagnostics(mainLock);
        if (std::chrono::time_point_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() + std::chrono::microseconds(500)) <
            storageTriggerDeadline_)
            return {};
        std::shared_lock clientsLock(clientsLock_);
        clients.reserve(clients_.size());
        for (auto const& [id, client] : clients_) {
            if (!disconnectingClients_.contains(id))
                clients.push_back(client);
        }
    }
    if (auto logged = root_.logger().debug("UniverseServer: periodic sync to disk"); !logged)
        return std::unexpected(std::move(logged.error()));
    if (!storageWrites_) {
        auto scheduler = root_.kernel().execution().scheduler(ExecutionDomain::Io);
        if (!scheduler)
            return std::unexpected(std::move(scheduler.error()));
        storageWrites_.emplace(*scheduler);
    }
    // Finish versioning on the simulation thread. The writer owns only
    // serialized data and paths, never a generation lease or a live world.
    auto binding = root_.content().pin();
    auto settings = settings_snapshot_(binding.snapshot());
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto index = temp_world_index_snapshot_(binding.snapshot());
    if (!index)
        return std::unexpected(std::move(index.error()));
    pendingStorage_.emplace(
        schedule<void>(*storageWrites_, [settings = std::move(*settings),
                                         index = std::move(*index)](std::stop_token) {
            if (auto saved = settings.write(); !saved)
                return saved;
            return index.write();
        }));
    for (auto const& client : clients) {
        if (auto saved = sync_connected_client_storage_(client); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json("/universe_server.config:universeStorageInterval");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto interval = json->as<std::int64_t>();
    if (!interval)
        return std::unexpected(std::move(interval.error()));
    {
        std::unique_lock mainLock(mainLock_, std::defer_lock);
        lock_with_diagnostics(mainLock);
        storageTriggerDeadline_ =
            std::chrono::time_point_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() + std::chrono::microseconds(500)) +
            std::chrono::milliseconds(*interval);
    }
    return celestialDatabase_->cleanup_and_commit();
}

std::expected<void, StarException>
UniverseServer::sync_connected_client_storage_(std::shared_ptr<ServerClientContext> const& client) {
    auto binding = root_.content().pin();
    if (auto refreshed = refresh_client_world_chunks_(client, ClientStoragePhase::Active);
        !refreshed)
        return std::unexpected(std::move(refreshed.error()));
    return save_client_context_(binding.snapshot(), client, ClientStoragePhase::Active);
}

bool UniverseServer::client_storage_current_(std::shared_ptr<ServerClientContext> const& client,
                                             ClientStoragePhase phase) const {
    auto id = client->client_id();
    auto current = clients_.find_ref(id);
    return current && current->get() == client &&
           disconnectingClients_.contains(id) == (phase == ClientStoragePhase::Disconnecting);
}

std::expected<void, StarException>
UniverseServer::refresh_client_world_chunks_(std::shared_ptr<ServerClientContext> const& client,
                                             ClientStoragePhase phase) {
    bool retiring = phase == ClientStoragePhase::Disconnecting;
    std::optional<StarException> error;
    auto record = [&](StarException failure) {
        if (error)
            *error = error->with_related(failure, "Additional client world snapshot failure");
        else
            error = std::move(failure);
    };
    List<std::pair<WorldId, std::shared_ptr<WorldServerThread>>> worlds;
    {
        std::unique_lock mainLock(mainLock_, std::defer_lock);
        lock_with_diagnostics(mainLock);
        std::shared_lock clientsLock(clientsLock_);
        if (!client_storage_current_(client, phase))
            return {};
        auto collect = [&](WorldId id) {
            auto world = get_world_(id);
            if (!world)
                record(std::move(world.error()));
            else if (*world)
                worlds.emplace_back(std::move(id), std::move(*world));
        };
        collect(ClientShipWorldId(client->player_uuid()));
        if (!error || retiring) {
            for (auto const& name : client->custom_worlds()) {
                collect(ClientCustomWorldId(client->player_uuid(), name));
                if (error && !retiring)
                    break;
            }
        }
    }
    if (error && !retiring)
        return std::unexpected(std::move(*error));

    for (auto const& [id, world] : worlds) {
        auto snapshot = snapshot_client_world(*world, retiring ? ClientWorldSample::BeforeStop
                                                               : ClientWorldSample::Live);

        std::unique_lock mainLock(mainLock_, std::defer_lock);
        lock_with_diagnostics(mainLock);
        std::shared_lock clientsLock(clientsLock_);
        if (!client_storage_current_(client, phase))
            return {};
        auto currentWorld = get_world_(id);
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        if (*currentWorld != world || (!retiring && world->is_joined()))
            continue;
        if (!snapshot) {
            if (!retiring)
                return std::unexpected(std::move(snapshot.error()));
            record(std::move(snapshot.error()));
            continue;
        }
        if (!*snapshot)
            continue;
        if (std::holds_alternative<ClientCustomWorldId>(id)) {
            auto const& name = std::get<ClientCustomWorldId>(id).name;
            if (retiring)
                client->update_custom_world_chunks(name, std::move(**snapshot), false);
            else
                client->update_custom_world_chunks(name, std::move(**snapshot));
        } else {
            client->update_ship_chunks(std::move(**snapshot));
        }
        // Do not irreversibly stop a world whose final snapshot failed. Its
        // connection remains pending and can retry gathering the world delta.
        if (retiring) {
            clientsLock.unlock();
            mainLock.unlock();
            if (auto stopped = world->stop(); !stopped)
                record(std::move(stopped.error()));
        }
    }

    if (error)
        return std::unexpected(std::move(*error));
    if (!retiring) {
        std::shared_lock clientsLock(clientsLock_);
        if (client_storage_current_(client, phase))
            return client->clean_inactive_custom_worlds();
    }
    return {};
}

std::expected<void, StarException>
UniverseServer::save_client_context_(ContentSnapshot const& content,
                                     std::shared_ptr<ServerClientContext> const& client,
                                     ClientStoragePhase phase) {
    // Never wait on this serializer with either registry lock held. Retirement
    // keeps its registry entry until this write succeeds; a same-UUID login
    // cannot load the file or register before the final write.
    std::lock_guard diskLock(client->storageMutex_);
    {
        std::shared_lock clientsLock(clientsLock_);
        if (!client_storage_current_(client, phase))
            return {};
    }
    auto database = content.get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto store = client->store_server_data();
    if (!store)
        return std::unexpected(std::move(store.error()));
    auto versioned = (*database)->make_current_versioned_json("ClientContext", *store);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return VersionedJson::write_file(*versioned,
                                     File::relative_to(storageDirectory_,
                                                       Star::format("{}.clientcontext",
                                                                    client->player_uuid().hex())));
}

std::expected<UniverseServer::StorageSnapshot, StarException>
UniverseServer::settings_snapshot_(ContentSnapshot const& content) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto database = content.get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto settings = universeSettings_->to_json().set("time", universeClock_->time());
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    locker.unlock();
    auto versioned = (*database)->make_current_versioned_json("UniverseSettings", *settings);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return StorageSnapshot{std::move(*versioned),
                           File::relative_to(storageDirectory_, "universe.dat")};
}

std::expected<void, StarException> UniverseServer::load_settings_(ContentSnapshot const& content) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto database = content.get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto file = File::relative_to(storageDirectory_, "universe.dat");
    auto exists = File::is_regular_file(file);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    struct SavedState {
        UniverseSettings::Stored settings;
        double time;
    };
    std::optional<SavedState> restored;
    if (*exists) {
        auto loaded = [&]() -> std::expected<SavedState, StarException> {
            auto versioned = VersionedJson::read_file(file);
            if (!versioned)
                return std::unexpected(std::move(versioned.error()));
            auto json = (*database)->load_versioned_json(*versioned, "UniverseSettings");
            if (!json)
                return std::unexpected(std::move(json.error()));
            auto settings = UniverseSettings::decode(*json);
            if (!settings)
                return std::unexpected(std::move(settings.error()));
            auto time = json->get<double>("time");
            if (!time)
                return std::unexpected(std::move(time.error()));
            return SavedState{std::move(*settings), *time};
        }();
        if (loaded) {
            restored.emplace(std::move(*loaded));
        } else {
            if (auto logged =
                    root_.logger().error_exception("UniverseServer: Could not load universe "
                                                   "settings file, loading defaults",
                                                   ExceptionDiagnostic(loaded.error()));
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (auto renamed = File::rename(file, Star::format("{}.{}.fail", file,
                                                               time::milliseconds_since_epoch()));
                !renamed)
                return std::unexpected(std::move(renamed.error()));
        }
    }

    // A broken action catalog is an asset error, not a reason to quarantine a saved universe.
    auto settings = restored ? UniverseSettings::create(root_, std::move(restored->settings))
                             : UniverseSettings::create(root_);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto clock = std::make_shared<Clock>(false);
    if (restored)
        clock->set_time(restored->time);
    clock->start();
    universeSettings_ = std::move(*settings);
    universeClock_ = std::move(clock);
    return {};
}

std::expected<std::optional<CelestialCoordinate>, StarException>
UniverseServer::next_starter_world_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto binding = root_.content().pin();
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto defaultJson = (*assets)->json("/universe_server.config:defaultWorldCoordinate");
    if (!defaultJson)
        return std::unexpected(std::move(defaultJson.error()));
    auto defaultCoordinate = defaultJson->as<String>();
    if (!defaultCoordinate)
        return std::unexpected(std::move(defaultCoordinate.error()));
    if (!defaultCoordinate->empty()) {
        auto coordinate = CelestialCoordinate::create(*defaultCoordinate);
        if (!coordinate)
            return std::unexpected(std::move(coordinate.error()));
        return std::optional<CelestialCoordinate>(std::move(*coordinate));
    }
    if (nextRandomizedStarterWorld_ && nextRandomizedStarterWorld_->done()) {
        auto completed = std::exchange(nextRandomizedStarterWorld_, {});
        return completed->get().transform(
            [](auto coordinate) { return std::optional<CelestialCoordinate>(coordinate.get()); });
    }
    if (!nextRandomizedStarterWorld_) {
        nextRandomizedStarterWorld_.emplace(schedule<CelestialCoordinate>(
            *worldLoads_,
            [&root = root_, assets = std::move(*assets), content = binding.snapshot(),
             database =
                 celestialDatabase_](std::stop_token stop) -> TaskResult<CelestialCoordinate> {
                auto workerBinding = content.bind();
                if (auto logged = root.logger().info("Searching for new randomized starter world");
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                auto filterWorld =
                    [database](CelestialCoordinate const& coordinate,
                               Json const& filter) -> std::expected<bool, StarException> {
                    auto parameters = database->parameters(coordinate);
                    if (!parameters)
                        return std::unexpected(std::move(parameters.error()));
                    if (!*parameters)
                        return false;
                    auto visitable = (*parameters)->visitable_parameters();
                    if (!visitable)
                        return false;
                    auto biome = filter.opt<String>("terrestrialBiome");
                    if (!biome)
                        return std::unexpected(std::move(biome.error()));
                    if (*biome) {
                        auto terrestrial = as<TerrestrialWorldParameters>(visitable);
                        if (!terrestrial || **biome != terrestrial->primaryBiome)
                            return false;
                    }
                    auto size = filter.opt<String>("terrestrialSize");
                    if (!size)
                        return std::unexpected(std::move(size.error()));
                    if (*size) {
                        auto terrestrial = as<TerrestrialWorldParameters>(visitable);
                        if (!terrestrial || **size != terrestrial->sizeName)
                            return false;
                    }
                    auto dungeon = filter.opt<String>("floatingDungeon");
                    if (!dungeon)
                        return std::unexpected(std::move(dungeon.error()));
                    if (*dungeon) {
                        auto floating = as<FloatingDungeonWorldParameters>(visitable);
                        if (!floating || **dungeon != floating->primaryDungeon)
                            return false;
                    }
                    return true;
                };
                auto config = assets->json("/universe_server.config:findStarterWorldParameters");
                if (!config)
                    return std::unexpected(std::move(config.error()));
                auto tries = config->get<std::uint64_t>("tries");
                if (!tries)
                    return std::unexpected(std::move(tries.error()));
                auto range = config->get<std::uint64_t>("range");
                if (!range)
                    return std::unexpected(std::move(range.error()));
                auto random =
                    database
                        ->find_random_world(*tries, *range,
                                            [&](CelestialCoordinate const& coordinate)
                                                -> std::expected<bool, StarException> {
                                                // End the search on this candidate; the caller
                                                // discards it when reporting cancellation.
                                                if (stop.stop_requested())
                                                    return true;
                                                auto starter = config->get("starterWorld");
                                                if (!starter)
                                                    return std::unexpected(
                                                        std::move(starter.error()));
                                                auto matches = filterWorld(coordinate, *starter);
                                                if (!matches)
                                                    return std::unexpected(
                                                        std::move(matches.error()));
                                                if (!*matches)
                                                    return false;
                                                auto system = coordinate.system();
                                                if (!system)
                                                    return std::unexpected(
                                                        std::move(system.error()));
                                                auto planets = database->children(*system);
                                                if (!planets)
                                                    return std::unexpected(
                                                        std::move(planets.error()));
                                                List<CelestialCoordinate> children;
                                                for (auto const& planet : *planets) {
                                                    children.push_back(planet);
                                                    auto satellites = database->children(planet);
                                                    if (!satellites)
                                                        return std::unexpected(
                                                            std::move(satellites.error()));
                                                    children.append_range(*satellites);
                                                }
                                                auto required =
                                                    config->get<JsonArray>("requiredSystemWorlds",
                                                                           {});
                                                if (!required)
                                                    return std::unexpected(
                                                        std::move(required.error()));
                                                for (auto const& filter : *required) {
                                                    bool found = false;
                                                    for (auto const& world : children) {
                                                        auto match = filterWorld(world, filter);
                                                        if (!match)
                                                            return std::unexpected(
                                                                std::move(match.error()));
                                                        if (*match) {
                                                            found = true;
                                                            break;
                                                        }
                                                    }
                                                    if (!found)
                                                        return false;
                                                }
                                                return true;
                                            });
                if (!random)
                    return std::unexpected(std::move(random.error()));
                if (stop.stop_requested())
                    return std::unexpected(TaskStopped{});
                auto logged =
                    *random
                        ? root.logger().info("UniverseServer: Found randomized starter world at {}",
                                             **random)
                        : root.logger().error(
                              "UniverseServer: Could not find randomized starter world!");
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                return random->value_or(CelestialCoordinate{});
            }));
    }
    return std::nullopt;
}

std::expected<void, StarException>
UniverseServer::load_temp_world_index_(ContentSnapshot const& content) {
    // Initialization loads the index before starting the worker pool.
    auto database = content.get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto storageFile = File::relative_to(storageDirectory_, "tempworlds.index");
    auto exists = File::is_regular_file(storageFile);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (*exists) {
        auto loaded = [&]() -> std::expected<void, StarException> {
            tempWorldIndex_.clear();
            auto versioned = VersionedJson::read_file(storageFile);
            if (!versioned)
                return std::unexpected(std::move(versioned.error()));
            auto settings = (*database)->load_versioned_json(*versioned, "TempWorldIndex");
            if (!settings)
                return std::unexpected(std::move(settings.error()));
            auto entries = settings->as<JsonObject>();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                auto world = parse_world_id(entry.first);
                if (!world)
                    return std::unexpected(std::move(world.error()));
                if (!std::holds_alternative<InstanceWorldId>(*world))
                    return std::unexpected(UniverseServerException(
                        "Temporary world index contains a non-instance world"));
                auto first = entry.second.get(0);
                if (!first)
                    return std::unexpected(std::move(first.error()));
                auto second = entry.second.get(1);
                if (!second)
                    return std::unexpected(std::move(second.error()));
                auto timestamp = first->as<std::uint64_t>();
                if (!timestamp)
                    return std::unexpected(std::move(timestamp.error()));
                auto lifetime = second->as<std::uint64_t>();
                if (!lifetime)
                    return std::unexpected(std::move(lifetime.error()));
                tempWorldIndex_.insert(std::get<InstanceWorldId>(*world), {*timestamp, *lifetime});
            }
            return {};
        }();
        if (!loaded) {
            if (auto logged =
                    root_.logger()
                        .error_exception("UniverseServer: Could not load temp world index file",
                                         ExceptionDiagnostic(loaded.error()));
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (auto renamed =
                    File::rename(storageFile, Star::format("{}.{}.fail", storageFile,
                                                           time::milliseconds_since_epoch()));
                !renamed)
                return std::unexpected(std::move(renamed.error()));
        }
    }

    List<String> indexed;
    indexed.reserve(tempWorldIndex_.size());
    for (auto const& entry : tempWorldIndex_)
        indexed.push_back(temp_world_file_(entry.first));
    auto files = File::directory_entries(storageDirectory_);
    if (!files)
        return std::unexpected(std::move(files.error()));
    for (auto const& file : *files) {
        if (file.second)
            continue;
        auto temporary = file.first.ends_with(".tempworld");
        if (!temporary)
            return std::unexpected(std::move(temporary.error()));
        if (*temporary) {
            String path = File::relative_to(storageDirectory_, file.first);
            if (!indexed.contains(path)) {
                if (auto logged =
                        root_.logger().info("UniverseServer: Removing unindexed temporary world {}",
                                            file.first);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto removed = File::remove(path); !removed)
                    return std::unexpected(std::move(removed.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> UniverseServer::save_temp_world_index_() {
    auto binding = root_.content().pin();
    return temp_world_index_snapshot_(binding.snapshot()).and_then(&StorageSnapshot::write);
}

std::expected<UniverseServer::StorageSnapshot, StarException>
UniverseServer::temp_world_index_snapshot_(ContentSnapshot const& content) {
    JsonObject index;
    {
        std::lock_guard indexLock(tempWorldIndexMutex_);
        for (auto const& [id, expiration] : tempWorldIndex_) {
            auto name = Star::print_world_id(id);
            if (!name)
                return std::unexpected(std::move(name.error()));
            index.set(*name, JsonArray{expiration.first, expiration.second});
        }
    }
    auto database = content.get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto versioned = (*database)->make_current_versioned_json("TempWorldIndex", std::move(index));
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return StorageSnapshot{std::move(*versioned),
                           File::relative_to(storageDirectory_, "tempworlds.index")};
}

String UniverseServer::temp_world_file_(InstanceWorldId const& worldId) const {
    String identifier = worldId.instance;
    if (worldId.uuid)
        identifier = Star::format("{}-{}", identifier, worldId.uuid->hex());
    if (worldId.level)
        identifier = Star::format("{}-{}", identifier, worldId.level.value_or(0.0f));
    return File::relative_to(storageDirectory_, Star::format("{}.tempworld", identifier));
}

std::expected<std::optional<String>, StarException>
UniverseServer::is_banned_user_(std::optional<HostAddress> hostAddress, Uuid playerUuid) const {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto config = root_.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (hostAddress) {
        for (auto const& ban : tempBans_) {
            if (ban.ip && *ban.ip == *hostAddress)
                return std::optional<String>(ban.reason);
        }
        auto json = (*config)->get("bannedIPs");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto bans = json->as<JsonArray>();
        if (!bans)
            return std::unexpected(std::move(bans.error()));
        for (auto const& ban : *bans) {
            auto text = ban.get<String>("ip");
            if (!text)
                return std::unexpected(std::move(text.error()));
            auto address = HostAddress::lookup(*text);
            if (!address)
                return std::unexpected(std::move(address.error()));
            if (*address == *hostAddress) {
                auto reason = ban.get<String>("reason");
                if (!reason)
                    return std::unexpected(std::move(reason.error()));
                return std::optional<String>(std::move(*reason));
            }
        }
    }
    for (auto const& ban : tempBans_) {
        if (ban.uuid && *ban.uuid == playerUuid)
            return std::optional<String>(ban.reason);
    }
    auto json = (*config)->get("bannedUuids");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto bans = json->as<JsonArray>();
    if (!bans)
        return std::unexpected(std::move(bans.error()));
    for (auto const& ban : *bans) {
        auto text = ban.get<String>("uuid");
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto uuid = Uuid::from_hex((*text).utf8());
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        if (*uuid == playerUuid) {
            auto reason = ban.get<String>("reason");
            if (!reason)
                return std::unexpected(std::move(reason.error()));
            return std::optional<String>(std::move(*reason));
        }
    }
    return std::nullopt;
}

std::expected<void, StarException> UniverseServer::do_temp_ban_(ConnectionId clientId,
                                                                String const& reason,
                                                                std::pair<bool, bool> banType,
                                                                int timeout) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);

    if (auto clientContext = clients_.value(clientId)) {
        if (!clientContext->remote_address())
            return {};

        auto banExpiry = std::chrono::time_point_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() + std::chrono::microseconds(500)) +
                         std::chrono::milliseconds(timeout * 1000);
        std::optional<HostAddress> ip;
        if (banType.first)
            ip = clientContext->remote_address();

        std::optional<Uuid> uuid;

        if (banType.second)
            uuid = clientContext->player_uuid();

        tempBans_.push_back({banExpiry, reason, ip, uuid});
    }
    return {};
}

std::expected<void, StarException> UniverseServer::do_perm_ban_(ConnectionId clientId,
                                                                String const& reason,
                                                                std::pair<bool, bool> banType) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::shared_lock clientsLocker(clientsLock_);

    if (auto clientContext = clients_.value(clientId)) {
        if (!clientContext->remote_address())
            return {};

        auto config = root_.configuration();
        if (!config)
            return std::unexpected(std::move(config.error()));
        if (banType.first) {
            auto json = (*config)->get("bannedIPs");
            if (!json)
                return std::unexpected(std::move(json.error()));
            auto bannedIPs = json->as<JsonArray>();
            if (!bannedIPs)
                return std::unexpected(std::move(bannedIPs.error()));
            bannedIPs->push_back(JsonObject{
                {"ip", Star::to_string(*clientContext->remote_address())},
                {"reason", reason},
            });

            if (auto stored = (*config)->set("bannedIPs", *bannedIPs); !stored)
                return std::unexpected(std::move(stored.error()));
        }

        if (banType.second) {
            auto json = (*config)->get("bannedUuids");
            if (!json)
                return std::unexpected(std::move(json.error()));
            auto bannedUuids = json->as<JsonArray>();
            if (!bannedUuids)
                return std::unexpected(std::move(bannedUuids.error()));
            bannedUuids->push_back(JsonObject{
                {"uuid", clientContext->player_uuid().hex()},
                {"reason", reason},
            });

            if (auto stored = (*config)->set("bannedUuids", *bannedUuids); !stored)
                return std::unexpected(std::move(stored.error()));
        }
    }
    return {};
}

std::expected<void, StarException> UniverseServer::remove_timed_ban_() {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto currentTime = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    tempBans_.filter([currentTime](TimeoutBan const& b) { return b.banExpiry > currentTime; });
    return {};
}

std::expected<void, StarException>
UniverseServer::add_celestial_requests_(ContentSnapshot const& content, ConnectionId clientId,
                                        List<CelestialRequest> requests) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    for (auto& request : requests) {
        pendingCelestialRequests_[clientId].push_back(workerPool_.add_producer<CelestialResponse>(
            [database = celestialDatabase_, content, request = std::move(request)]() {
                auto binding = content.bind();
                auto response = database->respond_to_request(request);
                if (!response)
                    response.error() =
                        std::move(response.error())
                            .with_context(
                                request.is_left()
                                    ? Star::format("Loading celestial chunk {}", request.left_ref())
                                    : Star::format("Loading celestial system {}",
                                                   request.right_ref()));
                return response;
            }));
    }
    return {};
}

std::expected<void, StarException> UniverseServer::world_updated_(WorldServerThread& server) {
    auto view = server.snapshot();
    for (auto clientId : view.roster->registered) {
        auto packets = server.pull_outgoing_packets(clientId);
        if (packets.empty())
            continue;
        auto target = world_transport(clientId);
        if (auto sent = connectionServer_->send_packets(target, std::move(packets)); !sent) {
            // Reaping owns a retired transport. Never hide a serialization or logging failure.
            if (sent.error().is<UniverseConnectionException>() &&
                !sent.error().has_related_error() && !connectionServer_->has_connection(target))
                continue;
            return std::unexpected(std::move(sent.error()));
        }
    }
    return {};
}

std::expected<void, StarException>
UniverseServer::system_world_updated_(SystemWorldServerThread& systemWorldServer) {
    for (auto clientId : systemWorldServer.clients()) {
        auto packets = systemWorldServer.pull_outgoing_packets(clientId);
        if (auto sent = connectionServer_->send_packets(clientId, std::move(packets)); !sent)
            return std::unexpected(std::move(sent.error()));
    }
    return {};
}

std::expected<void, StarException>
UniverseServer::packets_received_(UniverseConnectionServer&, ConnectionId clientId,
                                  List<std::shared_ptr<Packet>> packets) {
    auto binding = root_.content().pin();
    std::shared_lock clientsLocker(clientsLock_);
    if (auto clientContext = clients_.value(clientId);
        clientContext && !disconnectingClients_.contains(clientId)) {
        clientsLocker.unlock();

        for (auto& packet : packets) {
            if (auto warpAction = as<PlayerWarpPacket>(packet)) {
                auto const& action = warpAction->action;
                bool blocked = secureWarps_;

                if (std::holds_alternative<WarpAlias>(action) ||
                    std::holds_alternative<WarpToPlayer>(action)) {
                    blocked = false;
                } else if (std::holds_alternative<WarpToWorld>(action)) {
                    auto const& warpToWorld = std::get<WarpToWorld>(action);
                    if (std::holds_alternative<std::monostate>(warpToWorld.world) ||
                        std::holds_alternative<ClientShipWorldId>(warpToWorld.world) ||
                        std::holds_alternative<CelestialWorldId>(warpToWorld.world) ||
                        std::holds_alternative<InstanceWorldId>(warpToWorld.world) ||
                        std::holds_alternative<CustomWorldId>(warpToWorld.world) ||
                        std::holds_alternative<ClientCustomWorldId>(warpToWorld.world)) {
                        blocked = false;
                    }
                }

                if (blocked) {
                    if (auto logged =
                            root_.logger()
                                .warn("UniverseServer: Blocked invalid warp action from client {}",
                                      clientId);
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    if (auto sent =
                            connectionServer_
                                ->send_packets(clientId,
                                               {std::make_shared<PlayerWarpResultPacket>(false,
                                                                                         action,
                                                                                         true)});
                        !sent)
                        return std::unexpected(std::move(sent.error()));
                    continue;
                }

                if (auto warped =
                        client_warp_player(clientId, warpAction->action, warpAction->deploy);
                    !warped)
                    return std::unexpected(std::move(warped.error()));

            } else if (auto flyShip = as<FlyShipPacket>(packet)) {
                if (auto flown = client_fly_ship(clientId, flyShip->system, flyShip->location,
                                                 flyShip->settings);
                    !flown)
                    return std::unexpected(std::move(flown.error()));

            } else if (auto chatSend = as<ChatSendPacket>(packet)) {
                std::unique_lock locker(mainLock_, std::defer_lock);
                lock_with_diagnostics(locker);
                pendingChat_[clientId].emplace_back(clientContext, std::move(chatSend->text),
                                                    chatSend->sendMode, std::move(chatSend->data));

            } else if (auto clientContextUpdatePacket = as<ClientContextUpdatePacket>(packet)) {
                if (auto updated =
                        clientContext->read_update(clientContextUpdatePacket->updateData);
                    !updated)
                    return std::unexpected(std::move(updated.error()));

            } else if (auto clientDisconnectPacket = as<ClientDisconnectRequestPacket>(packet)) {
                if (auto disconnected = disconnect_client(clientId, String()); !disconnected)
                    return std::unexpected(std::move(disconnected.error()));

            } else if (auto celestialRequest = as<CelestialRequestPacket>(packet)) {
                if (auto added = add_celestial_requests_(binding.snapshot(), clientId,
                                                         std::move(celestialRequest->requests));
                    !added)
                    return std::unexpected(std::move(added.error()));

            } else if (auto entityMessage = as<EntityMessagePacket>(packet)) {
                entityMessage->fromConnection = clientId;

                if (secureWarps_ && entityMessage->message == "warp") {
                    bool blocked = false;

                    if (entityMessage->args.empty() ||
                        !entityMessage->args[0].can_convert(Json::Type::String)) {
                        if (auto logged =
                                root_.logger().warn("UniverseServer: Blocked warp entity message "
                                                    "with invalid args from client {}",
                                                    clientId);
                            !logged)
                            return std::unexpected(std::move(logged.error()));
                        blocked = true;
                    } else {
                        auto parsed = [&]() -> std::expected<WarpAction, StarException> {
                            auto text = entityMessage->args[0].as<String>();
                            if (!text)
                                return std::unexpected(std::move(text.error()));
                            return parse_warp_action(*text);
                        }();
                        if (!parsed) {
                            if (auto logged =
                                    root_.logger()
                                        .warn("UniverseServer: Blocked warp entity message with "
                                              "unparseable warp action from client {}",
                                              clientId);
                                !logged)
                                return std::unexpected(std::move(logged.error()));
                            blocked = true;
                        }
                    }

                    if (!blocked) {
                        if (std::holds_alternative<EntityId>(entityMessage->entityId)) {
                            auto targetOwner =
                                connection_for_entity(std::get<EntityId>(entityMessage->entityId));
                            if (!targetOwner) {
                                blocked = true;
                            } else if (*targetOwner != clientId) {
                                clientsLocker.lock();
                                bool isAdmin = clientContext->is_admin();
                                clientsLocker.unlock();
                                if (!isAdmin) {
                                    if (auto logged =
                                            root_.logger()
                                                .warn("UniverseServer: Blocked warp entity message "
                                                      "from non-admin client {} targeting entity "
                                                      "owned by connection {}",
                                                      clientId, *targetOwner);
                                        !logged)
                                        return std::unexpected(std::move(logged.error()));
                                    blocked = true;
                                }
                            }
                        }
                    }

                    if (blocked) {
                        if (auto sent =
                                connectionServer_
                                    ->send_packets(clientId,
                                                   {std::make_shared<
                                                       EntityMessageResponsePacket>(std::unexpected(
                                                                                        String(
                                                                                            "Warp "
                                                                                            "entity"
                                                                                            " "
                                                                                            "messag"
                                                                                            "e"
                                                                                            " block"
                                                                                            "e"
                                                                                            "d by "
                                                                                            "serve"
                                                                                            "r")),
                                                                                    entityMessage
                                                                                        ->uuid)});
                            !sent)
                            return std::unexpected(std::move(sent.error()));
                        continue;
                    }
                }

                if (auto currentWorld = clientContext->player_world())
                    currentWorld->push_incoming_packet(clientId, std::move(packet));

            } else if (auto response = as<ClientCustomWorldResponse>(packet)) {
                if (auto received =
                        clientContext->custom_world_received(std::move(response->name),
                                                             std::move(response->chunks));
                    !received)
                    return std::unexpected(std::move(received.error()));
            } else if (auto create = as<ClientCustomWorldCreate>(packet)) {
                std::unique_lock locker(mainLock_, std::defer_lock);
                lock_with_diagnostics(locker);
                clientsLocker.lock();

                auto worldId = ClientCustomWorldId(clientContext->player_uuid(), create->name);
                if (clients_.value(clientId) == clientContext &&
                    !disconnectingClients_.contains(clientId) && !worlds_.contains(worldId)) {
                    auto worldTemplate = WorldTemplate::create(root_, create->templateData);
                    if (!worldTemplate)
                        return std::unexpected(std::move(worldTemplate.error()));
                    auto promise = client_custom_world_promise_(worldId, std::move(*worldTemplate));
                    if (!promise)
                        return std::unexpected(std::move(promise.error()));
                    if (*promise) {
                        if (auto added = worlds_.add(worldId, std::move(*promise)); !added)
                            return std::unexpected(std::move(added.error()));
                    }
                }

                clientsLocker.unlock();
                locker.unlock();
            } else if (auto cwtRequest = as<ClientSubWorldRequest>(packet)) {
                if (clientContext->net_rules().version() < 16 ||
                    cwtRequest->subWorldId == MAIN_CLIENT_WORLD_ID)
                    continue;
                std::optional<WorldId> requested = cwtRequest->worldId;
                if (!std::holds_alternative<std::monostate>(cwtRequest->worldId)) {
                    auto configuration = root_.configuration();
                    if (!configuration)
                        return std::unexpected(std::move(configuration.error()));
                    auto option = [&](String const& name,
                                      bool fallback) -> std::expected<bool, StarException> {
                        auto json = (*configuration)->get(name);
                        if (!json)
                            return std::unexpected(std::move(json.error()));
                        auto value = json->opt<bool>();
                        if (!value)
                            return std::unexpected(std::move(value.error()));
                        return value->value_or(fallback);
                    };
                    bool ownWorld = false;
                    if (std::holds_alternative<ClientShipWorldId>(cwtRequest->worldId)) {
                        ownWorld = std::get<ClientShipWorldId>(cwtRequest->worldId) ==
                                   clientContext->player_uuid();
                    } else if (std::holds_alternative<ClientCustomWorldId>(cwtRequest->worldId)) {
                        ownWorld = std::get<ClientCustomWorldId>(cwtRequest->worldId).uuid ==
                                   clientContext->player_uuid();
                    }
                    auto disallow = option("disallowClientSubWorlds", false);
                    if (!disallow)
                        return std::unexpected(std::move(disallow.error()));
                    bool allowed = ownWorld;
                    if (!*disallow && !allowed) {
                        auto all = option("allowClientSubWorldsAllWorlds", true);
                        if (!all)
                            return std::unexpected(std::move(all.error()));
                        allowed = *all || clientContext->is_admin();
                        if (!allowed && cwtRequest->worldId == clientContext->player_world_id()) {
                            auto current = option("allowClientSubWorldsCurrentWorld", true);
                            if (!current)
                                return std::unexpected(std::move(current.error()));
                            allowed = *current;
                        }
                    }
                    if (*disallow || !allowed) {
                        auto name = Star::print_world_id(cwtRequest->worldId);
                        if (!name)
                            return std::unexpected(std::move(name.error()));
                        if (auto logged =
                                root_.logger().info("UniverseServer: Rejecting client {} subworld "
                                                    "{} request for world {}",
                                                    clientId, cwtRequest->subWorldId, *name);
                            !logged)
                            return std::unexpected(std::move(logged.error()));
                        requested.reset();
                    }
                }
                std::unique_lock locker(mainLock_, std::defer_lock);
                lock_with_diagnostics(locker);
                clientsLocker.lock();
                if (clients_.value(clientId) == clientContext &&
                    !disconnectingClients_.contains(clientId)) {
                    auto& change = subWorldChanges_[clientId];
                    change.client = clientContext;
                    change.requests[cwtRequest->subWorldId] = std::move(requested);
                }
                clientsLocker.unlock();
                locker.unlock();
            } else if (auto cwtPackets = as<ClientSubWorldPackets>(packet)) {
                if (cwtPackets->subWorldId == MAIN_CLIENT_WORLD_ID) {
                    if (!clientContext->mainWorldBatch_)
                        continue;
                    if (!can_batch_main_world_updates(clientId, cwtPackets->packets))
                        return std::unexpected(
                            UniverseConnectionException("Invalid main world update batch"));
                    if (auto currentWorld = clientContext->player_world())
                        currentWorld->push_incoming_packets(clientId,
                                                            std::move(cwtPackets->packets));
                } else if (auto currentWorld = clientContext->sub_world(cwtPackets->subWorldId))
                    currentWorld->push_incoming_packets(main_to_sub_world_connection_id(clientId),
                                                        std::move(cwtPackets->packets));
            } else if (auto universeMessage = as<UniverseMessage>(packet)) {
                if (universeMessage->connection == SERVER_CONNECTION_ID) {
                    if (auto passed =
                            pass_message({universeMessage->message, universeMessage->args,
                                          std::make_pair(universeMessage->uuid, clientId)});
                        !passed)
                        return std::unexpected(std::move(passed.error()));
                } else {
                    clientsLocker.lock();
                    if (auto client = clients_.value(universeMessage->connection);
                        client && !disconnectingClients_.contains(universeMessage->connection)) {
                        clientsLocker.unlock();
                        if (client->net_rules().version() < 18) {
                            if (auto sent =
                                    connectionServer_
                                        ->send_packets(clientId,
                                                       {std::make_shared<
                                                           UniverseMessageResponse>(std::unexpected(
                                                                                        String(
                                                                                            "Client"
                                                                                            " "
                                                                                            "is "
                                                                                            "not "
                                                                                            "new "
                                                                                            "enoug"
                                                                                            "h")),
                                                                                    universeMessage
                                                                                        ->uuid)});
                                !sent)
                                return std::unexpected(std::move(sent.error()));
                        } else {
                            std::unique_lock messageLocker(messageLock_, std::defer_lock);
                            lock_with_diagnostics(messageLocker);
                            universeMessageResponses_[universeMessage->uuid] =
                                {universeMessage->connection, clientId};
                            messageLocker.unlock();
                            universeMessage->fromConnection = clientId;
                            if (auto sent =
                                    connectionServer_->send_packets(universeMessage->connection,
                                                                    {std::move(universeMessage)});
                                !sent)
                                return std::unexpected(std::move(sent.error()));
                        }
                    } else {
                        clientsLocker.unlock();
                        if (auto sent =
                                connectionServer_
                                    ->send_packets(clientId,
                                                   {std::make_shared<
                                                       UniverseMessageResponse>(std::unexpected(
                                                                                    String(
                                                                                        "Client "
                                                                                        "does not "
                                                                                        "exist")),
                                                                                universeMessage
                                                                                    ->uuid)});
                            !sent)
                            return std::unexpected(std::move(sent.error()));
                    }
                }
            } else if (auto universeMessageResponse = as<UniverseMessageResponse>(packet)) {
                std::unique_lock messageLocker(messageLock_, std::defer_lock);
                lock_with_diagnostics(messageLocker);
                if (!universeMessageResponses_.contains(universeMessageResponse->uuid)) {
                    if (auto logged =
                            root_.logger().warn("UniverseServer: UniverseMessageResponse received "
                                                "for unknown context [{}]!",
                                                universeMessageResponse->uuid.hex());
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                } else {
                    auto entry =
                        universeMessageResponses_.extract_value(universeMessageResponse->uuid);
                    if (!entry)
                        return std::unexpected(std::move(entry.error()));
                    auto response = std::move(entry->second);
                    messageLocker.unlock();
                    if (std::holds_alternative<ConnectionId>(response)) {
                        clientsLocker.lock();
                        if (auto client = clients_.value(std::get<ConnectionId>(response))) {
                            if (auto sent =
                                    connectionServer_
                                        ->send_packets(std::get<ConnectionId>(response),
                                                       {std::move(universeMessageResponse)});
                                !sent)
                                return std::unexpected(std::move(sent.error()));
                        }
                        clientsLocker.unlock();
                    } else {
                        auto settled = universeMessageResponse->response.has_value()
                                           ? std::get<RpcPromiseKeeper<Json>>(response).fulfill(
                                                 *universeMessageResponse->response)
                                           : std::get<RpcPromiseKeeper<Json>>(response).fail(
                                                 universeMessageResponse->response.error());
                        if (!settled)
                            return std::unexpected(std::move(settled.error()));
                    }
                }
            } else if (is<SystemObjectSpawnPacket>(packet)) {
                if (auto currentSystem = clientContext->system_world())
                    currentSystem->push_incoming_packet(clientId, std::move(packet));
            } else {
                if (auto currentWorld = clientContext->player_world())
                    currentWorld->push_incoming_packet(clientId, std::move(packet));
            }
        }
    }
    return {};
}

std::expected<void, StarException>
UniverseServer::accept_connection_(ContentSnapshot const& content, UniverseConnection connection,
                                   std::optional<HostAddress> remoteAddress) {
    auto binding = content.bind();
    std::optional<ConnectionId> registered;
    auto accepted = [&]() -> std::expected<void, StarException> {
        auto assetsResult = content.get<Assets>();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = *assetsResult;
        auto configurationResult = root_.configuration();
        if (!configurationResult)
            return std::unexpected(std::move(configurationResult.error()));
        auto configuration = *configurationResult;
        auto databaseResult = content.get<VersioningDatabase>();
        if (!databaseResult)
            return std::unexpected(std::move(databaseResult.error()));
        auto database = *databaseResult;
        auto waitJson = assets->json("/universe_server.config:clientWaitLimit");
        if (!waitJson)
            return std::unexpected(std::move(waitJson.error()));
        auto wait = waitJson->as<std::int64_t>();
        if (!wait)
            return std::unexpected(std::move(wait.error()));
        int clientWaitLimit = *wait;
        auto serverMismatchJson =
            assets->json("/universe_server.config:serverAssetsMismatchMessage");
        if (!serverMismatchJson)
            return std::unexpected(std::move(serverMismatchJson.error()));
        auto serverMismatch = serverMismatchJson->as<String>();
        if (!serverMismatch)
            return std::unexpected(std::move(serverMismatch.error()));
        auto clientMismatchJson =
            assets->json("/universe_server.config:clientAssetsMismatchMessage");
        if (!clientMismatchJson)
            return std::unexpected(std::move(clientMismatchJson.error()));
        auto clientMismatch = clientMismatchJson->as<String>();
        if (!clientMismatch)
            return std::unexpected(std::move(clientMismatch.error()));
        auto settings = configuration->get("connectionSettings");
        if (!settings)
            return std::unexpected(std::move(settings.error()));
        std::unique_lock mainLocker(mainLock_, std::defer_lock);
        if (auto received = connection.receive_any(clientWaitLimit); !received)
            return std::unexpected(std::move(received.error()));
        auto packet = connection.pull_single();
        if (!packet)
            return std::unexpected(std::move(packet.error()));
        auto request = as<ProtocolRequestPacket>(*packet);
        if (!request)
            return root_.logger().warn(
                "UniverseServer: client connection aborted, expected ProtocolRequestPacket");
        bool legacyClient = request->compression_mode() != PacketCompressionMode::Enabled;
        auto socket = connection.packet_socket();
        if (!socket)
            return std::unexpected(std::move(socket.error()));
        if (legacyClient)
            socket->get().set_net_rules(LEGACY_VERSION);
        auto response = std::make_shared<ProtocolResponsePacket>();
        response->set_compression_mode(PacketCompressionMode::Enabled);
        if (request->requestProtocolVersion != STAR_PROTOCOL_VERSION) {
            if (auto logged =
                    root_.logger().warn("UniverseServer: client connection aborted, unsupported "
                                        "protocol version {}, supported version {}",
                                        request->requestProtocolVersion, STAR_PROTOCOL_VERSION);
                !logged)
                return std::unexpected(std::move(logged.error()));
            response->allowed = false;
            if (auto pushed = connection.push_single(response); !pushed)
                return std::unexpected(std::move(pushed.error()));
            if (auto sent = connection.send_all(clientWaitLimit); !sent)
                return std::unexpected(std::move(sent.error()));
            lock_with_diagnostics(mainLocker);
            deadConnections_.push_back(
                {std::move(connection),
                 std::chrono::time_point_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() + std::chrono::microseconds(500))});
            return {};
        }
        auto transport = as_ref<CompressedPacketSocket>(socket->get());
        bool compressionStream = false;
        bool offerMainWorldBatch = false;
        response->allowed = true;
        if (!legacyClient) {
            auto name = settings->get<String>("compression", "None");
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto modeResult = maybe_enum_value<NET_COMPRESSION_MODE_NAMES>(*name);
            if (!modeResult)
                return std::unexpected(std::move(modeResult.error()));
            auto mode = modeResult->value_or(NetCompressionMode::None);
            compressionStream = mode == NetCompressionMode::Zstd;
            auto modeName = enum_name<NET_COMPRESSION_MODE_NAMES>(mode);
            if (!modeName)
                return std::unexpected(std::move(modeName.error()));
            offerMainWorldBatch = as_ref<LocalPacketSocket>(socket->get()) ||
                                  (compressionStream && as_ref<TcpPacketSocket>(socket->get()));
            JsonObject info{{"compression", *modeName},
                            {"openProtocolVersion", OPEN_PROTOCOL_VERSION},
                            {STATUS_EFFECT_NAMES_CAPABILITY, true},
                            {SUB_WORLD_RETIREMENT_CAPABILITY, true}};
            if (offerMainWorldBatch)
                info.try_emplace(MAIN_WORLD_BATCH_CAPABILITY, true);
            if (transport) {
                info.try_emplace(CompressedPacketSocket::WORLD_START_FRAGMENTS_CAPABILITY, true);
                info.try_emplace(CompressedPacketSocket::WORLD_PROPERTY_DELTA_CAPABILITY, true);
            }
            response->info = std::move(info);
        }
        if (auto pushed = connection.push_single(response); !pushed)
            return std::unexpected(std::move(pushed.error()));
        if (auto sent = connection.send_all(clientWaitLimit); !sent)
            return std::unexpected(std::move(sent.error()));
        if (transport)
            transport->get().set_compression_stream_enabled(compressionStream);
        String remote = remoteAddress ? Star::to_string(*remoteAddress) : "local";
        if (auto logged =
                root_.logger().info("UniverseServer: Awaiting connection info from {} ({} client)",
                                    remote, legacyClient ? "vanilla" : "custom");
            !logged)
            return std::unexpected(std::move(logged.error()));
        if (auto received = connection.receive_any(clientWaitLimit); !received)
            return std::unexpected(std::move(received.error()));
        auto connectPacket = connection.pull_single();
        if (!connectPacket)
            return std::unexpected(std::move(connectPacket.error()));
        auto connect = as<ClientConnectPacket>(*connectPacket);
        if (!connect) {
            if (auto logged = root_.logger().warn("UniverseServer: client connection aborted");
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (auto pushed = connection.push_single(
                    std::make_shared<ConnectFailurePacket>("connect timeout"));
                !pushed)
                return std::unexpected(std::move(pushed.error()));
            lock_with_diagnostics(mainLocker);
            deadConnections_.push_back(
                {std::move(connection),
                 std::chrono::time_point_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() + std::chrono::microseconds(500))});
            return {};
        }
        bool administrator = false;
        String accountString =
            !connect->account.empty() ? Star::format("'{}'", connect->account) : "<anonymous>";
        auto fail = [&](String message) -> std::expected<void, StarException> {
            if (auto logged =
                    root_.logger().warn("UniverseServer: Login attempt failed with account '{}' "
                                        "as player '{}' from address {}, error: {}",
                                        accountString, connect->playerName, remote, message);
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (auto pushed = connection.push_single(
                    std::make_shared<ConnectFailurePacket>(std::move(message)));
                !pushed)
                return std::unexpected(std::move(pushed.error()));
            lock_with_diagnostics(mainLocker);
            deadConnections_.push_back(
                {std::move(connection),
                 std::chrono::time_point_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() + std::chrono::microseconds(500))});
            return {};
        };
        auto latest = settings->get<bool>("requireLatestVersion", false);
        if (!latest)
            return std::unexpected(std::move(latest.error()));
        VersionNumber peerVersion = legacyClient ? LEGACY_VERSION : 1;
        if (!legacyClient && (*latest || connect->info)) {
            auto version = read_open_protocol_version(connect->info, *latest ? LEGACY_VERSION : 1);
            if (!version)
                return std::unexpected(std::move(version.error()));
            peerVersion = NetCompatibilityRules::select_version(*version);
            auto legacy = connect->info.get<bool>("legacy", false);
            if (!legacy)
                return std::unexpected(std::move(legacy.error()));
            if (*legacy)
                peerVersion = LEGACY_VERSION;
        }
        if (*latest && peerVersion < OPEN_PROTOCOL_VERSION)
            return fail(Star::format("OpenStarbound protocol {} or later is required.\nAsterbound "
                                     "v{}, Source ID: {}...",
                                     OPEN_PROTOCOL_VERSION, PRODUCT_VERSION,
                                     SOURCE_IDENTIFIER.substr(0, 8)));
        if (!speciesShips_.contains(connect->shipSpecies))
            return fail("Unknown ship species");
        if (!remoteAddress) {
            administrator = true;
            if (auto logged = root_.logger().info("UniverseServer: Logged in player '{}' locally",
                                                  connect->playerName);
                !logged)
                return std::unexpected(std::move(logged.error()));
        } else {
            if (assetsDigestOverride_ ? connect->assetsDigest != *assetsDigestOverride_
                                      : connect->assetsDigest != assets->digest()) {
                auto mismatch = configuration->get("allowAssetsMismatch").and_then(&Json::as<bool>);
                if (!mismatch)
                    return std::unexpected(std::move(mismatch.error()));
                if (!*mismatch)
                    return fail(*serverMismatch);
                if (!connect->allowAssetsMismatch)
                    return fail(*clientMismatch);
            }
            if (!connect->account.empty()) {
                auto lengthJson = assets->json("/universe_server.config:passwordSaltLength");
                if (!lengthJson)
                    return std::unexpected(std::move(lengthJson.error()));
                auto length = lengthJson->as<std::uint64_t>();
                if (!length)
                    return std::unexpected(std::move(length.error()));
                auto salt = secure_random_bytes(*length);
                if (!salt)
                    return std::unexpected(std::move(salt.error()));
                if (auto logged =
                        root_.logger().info("UniverseServer: Sending Handshake Challenge");
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto pushed =
                        connection.push_single(std::make_shared<HandshakeChallengePacket>(*salt));
                    !pushed)
                    return std::unexpected(std::move(pushed.error()));
                if (auto sent = connection.send_all(clientWaitLimit); !sent)
                    return std::unexpected(std::move(sent.error()));
                if (auto received = connection.receive_any(clientWaitLimit); !received)
                    return std::unexpected(std::move(received.error()));
                auto handshakePacket = connection.pull_single();
                if (!handshakePacket)
                    return std::unexpected(std::move(handshakePacket.error()));
                auto handshake = as<HandshakeResponsePacket>(*handshakePacket);
                if (!handshake)
                    return fail("Expected HandshakeResponsePacket.");
                auto users = configuration->get("serverUsers");
                if (!users)
                    return std::unexpected(std::move(users.error()));
                auto account = users->get(connect->account, {});
                if (!account)
                    return std::unexpected(std::move(account.error()));
                bool success = false;
                if (*account) {
                    auto admin = account->get<bool>("admin", false);
                    if (!admin)
                        return std::unexpected(std::move(admin.error()));
                    administrator = *admin;
                    auto password = account->get<String>("password");
                    if (!password)
                        return std::unexpected(std::move(password.error()));
                    success =
                        HandshakeResponsePacket::password_digest(*password, connect->account,
                                                                 *salt) == handshake->passHash;
                }
                if (!success)
                    return fail(Star::format("No such account '{}' or incorrect password",
                                             connect->account));
            } else {
                auto anonymous =
                    configuration->get("allowAnonymousConnections").and_then(&Json::as<bool>);
                if (!anonymous)
                    return std::unexpected(std::move(anonymous.error()));
                if (!*anonymous)
                    return fail("Anonymous connections disallowed");
                auto admin =
                    configuration->get("anonymousConnectionsAreAdmin").and_then(&Json::as<bool>);
                if (!admin)
                    return std::unexpected(std::move(admin.error()));
                administrator = *admin;
            }
            auto banned = is_banned_user_(remoteAddress, connect->playerUuid);
            if (!banned)
                return std::unexpected(std::move(banned.error()));
            if (*banned)
                return fail("You are banned: " + **banned);
        }
        String connectionLog =
            Star::format("UniverseServer: Logged in account '{}' as player '{}' from address {}",
                         accountString, connect->playerName, remote);
        if (connect->info) {
            auto brand = connect->info.get("brand", "custom");
            if (!brand)
                return std::unexpected(std::move(brand.error()));
            if (*brand) {
                auto text = brand->as<String>();
                if (!text)
                    return std::unexpected(std::move(text.error()));
                connectionLog += Star::format(" ({} client)", *text);
            }
        }
        NetCompatibilityRules rules(peerVersion, administrator);
        connectionLog += Star::format(" (Open protocol {})", rules.version());
        bool mainWorldBatch = false;
        if (!legacyClient && !rules.is_legacy() && connect->info) {
            auto capability = connect->info.get<bool>(STATUS_EFFECT_NAMES_CAPABILITY, false);
            if (!capability)
                return std::unexpected(std::move(capability.error()));
            rules = rules.with_status_effect_names(*capability);
            auto retirement = connect->info.get<bool>(SUB_WORLD_RETIREMENT_CAPABILITY, false);
            if (!retirement)
                return std::unexpected(std::move(retirement.error()));
            rules = rules.with_sub_world_retirement(*retirement);
            if (offerMainWorldBatch && peerVersion >= 16) {
                auto echo = connect->info.get<bool>(MAIN_WORLD_BATCH_CAPABILITY, false);
                if (!echo)
                    return std::unexpected(std::move(echo.error()));
                mainWorldBatch = *echo;
            }
            if (transport) {
                auto echo = connect->info.get<bool>(
                    CompressedPacketSocket::WORLD_START_FRAGMENTS_CAPABILITY, false);
                if (!echo)
                    return std::unexpected(std::move(echo.error()));
                if (*echo) {
                    transport->get().enable_world_start_send();
                    auto delta = connect->info.get<bool>(
                        CompressedPacketSocket::WORLD_PROPERTY_DELTA_CAPABILITY, false);
                    if (!delta)
                        return std::unexpected(std::move(delta.error()));
                    if (*delta)
                        transport->get().enable_property_deltas();
                }
            }
        }
        socket->get().set_net_rules(rules);
        if (auto logged = root_.logger().log(LogLevel::Info, connectionLog.utf8()); !logged)
            return std::unexpected(std::move(logged.error()));
        std::unique_lock clientsLocker(clientsLock_);
        if (auto clash = get_client_for_uuid_(connect->playerUuid)) {
            auto previous = clients_.value(*clash);
            clientsLocker.unlock();
            if (!administrator)
                return fail("Duplicate player UUID");
            auto disconnected =
                do_disconnection_(*clash,
                                  "Duplicate UUID joined and is Administrator so has priority.",
                                  previous);
            if (!disconnected)
                return std::unexpected(std::move(disconnected.error()));
            clientsLocker.lock();
            if (get_client_for_uuid_(connect->playerUuid)) {
                clientsLocker.unlock();
                return fail("Duplicate player UUID");
            }
        }
        if (clients_.size() + 1 > maxPlayers_ && !administrator) {
            clientsLocker.unlock();
            return fail("Max player connections");
        }
        auto nextId = clients_.next_id();
        if (!nextId)
            return std::unexpected(std::move(nextId.error()));
        auto clientId = *nextId;
        StringSet species;
        for (auto const& entry : speciesShips_)
            species.add(entry.first);
        auto created =
            ServerClientContext::create(root_, clientId, remoteAddress, rules, connect->playerUuid,
                                        connect->playerName, connect->shipSpecies, administrator,
                                        std::move(connect->shipChunks), std::move(species),
                                        connect->account);
        if (!created)
            return std::unexpected(std::move(created.error()));
        auto client = std::move(*created);
        client->mainWorldBatch_ = mainWorldBatch;
        if (auto handlers = client->register_rpc_handlers(
                teamManager_->authenticated_rpc_handlers(client->player_uuid()));
            !handlers)
            return std::unexpected(std::move(handlers.error()));
        auto path = File::relative_to(storageDirectory_,
                                      Star::format("{}.clientcontext", connect->playerUuid.hex()));
        auto exists = File::is_regular_file(path);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (*exists) {
            auto loaded = [&]() -> std::expected<void, StarException> {
                auto versioned = VersionedJson::read_file(path);
                if (!versioned)
                    return std::unexpected(std::move(versioned.error()));
                auto store = database->load_versioned_json(*versioned, "ClientContext");
                if (!store)
                    return std::unexpected(std::move(store.error()));
                return client->load_server_data(*store);
            }();
            if (!loaded) {
                if (auto logged =
                        root_.logger()
                            .error_exception(Star::format("UniverseServer: Could not load client "
                                                          "context file for <User: {}>, ignoring",
                                                          connect->playerName),
                                             ExceptionDiagnostic(loaded.error()));
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto renamed =
                        File::rename(path, Star::format("{}.{}.fail", path,
                                                        time::milliseconds_since_epoch()));
                    !renamed)
                    return std::unexpected(std::move(renamed.error()));
            }
        }
        if (!administrator)
            client->set_admin(false);
        client->set_ship_upgrades(std::move(connect->shipUpgrades));
        if (auto added = connectionServer_->add_connection(clientId, std::move(connection)); !added)
            return std::unexpected(std::move(added.error()));
        registered = clientId;
        if (auto sent =
                connectionServer_
                    ->send_packets(clientId,
                                   {std::make_shared<
                                        ConnectSuccessPacket>(clientId, universeSettings_->uuid(),
                                                              celestialDatabase_
                                                                  ->base_information()),
                                    std::make_shared<UniverseTimeUpdatePacket>(
                                        universeClock_->time()),
                                    std::make_shared<PausePacket>(*pause_,
                                                                  root_.timing().time_scale())});
            !sent)
            return std::unexpected(std::move(sent.error()));
        if (auto added = clients_.try_emplace(clientId, client); !added)
            return std::unexpected(std::move(added.error()));
        if (auto joined = chatProcessor_.connect_client(clientId, connect->playerName,
                                                        client->creation_time());
            !joined)
            return std::unexpected(std::move(joined.error()));
        clientsLocker.unlock();
        lock_with_diagnostics(mainLocker);
        {
            std::shared_lock clientsReadGuard(clientsLock_);
            if (clients_.value(clientId) != client || disconnectingClients_.contains(clientId))
                return {};
            client->set_team(EntityDamageTeam(TeamType::Friendly));
        }
        auto location = client->ship_coordinate().location();
        if (location != Vec3I()) {
            auto placed = [&]() -> std::expected<void, StarException> {
                auto system = create_system_world_(location);
                if (!system)
                    return std::unexpected(std::move(system.error()));
                if (auto added =
                        (*system)->add_client(clientId, client->player_uuid(), client->ship_speed(),
                                              client->ship_location());
                    !added)
                    return std::unexpected(std::move(added.error()));
                auto chunkIndex = celestialDatabase_->chunk_index_for(location.vec2());
                if (auto requested =
                        add_celestial_requests_(content, clientId,
                                                {make_left(chunkIndex), make_right(location)});
                    !requested) {
                    auto removed = (*system)->remove_client(clientId);
                    if (!removed)
                        return std::unexpected(
                            requested.error().with_related(removed.error(),
                                                           "Removing failed system client failed"));
                    return std::unexpected(std::move(requested.error()));
                }
                client->set_system_world(*system);
                return {};
            }();
            if (!placed) {
                if (auto logged =
                        root_.logger().error_exception(Star::format("Failed to place client ship "
                                                                    "at {}, resetting coordinate",
                                                                    client->ship_coordinate()),
                                                       ExceptionDiagnostic(placed.error()));
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                client->set_ship_coordinate({});
            }
        }
        mainLocker.unlock();
        auto intro = assets->json("/universe_server.config:introInstance");
        if (!intro)
            return std::unexpected(std::move(intro.error()));
        auto fallback = intro->get<String>("default", "");
        if (!fallback)
            return std::unexpected(std::move(fallback.error()));
        auto speciesIntro = intro->get<String>(connect->shipSpecies, *fallback);
        if (!speciesIntro)
            return std::unexpected(std::move(speciesIntro.error()));
        if (!speciesIntro->empty() && !connect->introComplete) {
            if (auto logged =
                    root_.logger().info("UniverseServer: Spawning player in intro instance {}",
                                        *speciesIntro);
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (auto warped = client_warp_player(clientId,
                                                 WarpToWorld{InstanceWorldId(*speciesIntro,
                                                                             client->player_uuid()),
                                                             {}},
                                                 false);
                !warped)
                return std::unexpected(std::move(warped.error()));
        } else if (auto revive = client->player_revive_warp()) {
            bool useRevive = true;
            if (std::holds_alternative<InstanceWorldId>(revive.world)) {
                auto instances = assets->json("/instance_worlds.config");
                if (!instances)
                    return std::unexpected(std::move(instances.error()));
                auto config = instances->opt(std::get<InstanceWorldId>(revive.world).instance);
                if (!config)
                    return std::unexpected(std::move(config.error()));
                if (!*config)
                    useRevive = false;
                else {
                    auto persistent = (*config)->get<bool>("persistent", false);
                    if (!persistent)
                        return std::unexpected(std::move(persistent.error()));
                    useRevive = *persistent;
                }
            }
            if ((std::holds_alternative<ClientShipWorldId>(revive.world) &&
                 std::get<ClientShipWorldId>(revive.world) != connect->playerUuid) ||
                std::holds_alternative<ClientCustomWorldId>(revive.world))
                useRevive = false;
            if (useRevive) {
                auto name = Star::print_world_id(revive.world);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                if (auto logged =
                        root_.logger().info("UniverseServer: Reviving player at {}", *name);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto warped = client_warp_player(clientId, revive, false); !warped)
                    return std::unexpected(std::move(warped.error()));
            } else {
                if (auto logged = root_.logger().info("UniverseServer: Player revive position is "
                                                      "expired, spawning back at own ship");
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto warped = client_warp_player(clientId, WarpAlias::OwnShip, false); !warped)
                    return std::unexpected(std::move(warped.error()));
            }
        } else {
            auto config = assets->json("/universe_server.config");
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto defaultWarp = config->opt<String>("defaultReviveWarp");
            if (!defaultWarp)
                return std::unexpected(std::move(defaultWarp.error()));
            if (*defaultWarp) {
                if (auto logged =
                        root_.logger().info("UniverseServer: Spawning player at default warp");
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                auto warp = parse_warp_action(**defaultWarp);
                if (!warp)
                    return std::unexpected(std::move(warp.error()));
                if (auto warped = client_warp_player(clientId, *warp, false); !warped)
                    return std::unexpected(std::move(warped.error()));
            } else {
                if (auto logged = root_.logger().info("UniverseServer: Spawning player at ship");
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto warped = client_warp_player(clientId, WarpAlias::OwnShip, false); !warped)
                    return std::unexpected(std::move(warped.error()));
            }
        }
        if (auto flown = client_fly_ship(clientId, client->ship_coordinate().location(),
                                         client->ship_location(), {});
            !flown)
            return std::unexpected(std::move(flown.error()));
        if (auto logged = root_.logger().info("UniverseServer: Client {} connected",
                                              client->descriptive_name());
            !logged)
            return std::unexpected(std::move(logged.error()));
        std::shared_lock clientsReadGuard(clientsLock_);
        auto players = static_cast<std::uint16_t>(clients_.size());
        auto clients = clients_.keys();
        clientsReadGuard.unlock();
        for (auto id : clients) {
            if (auto sent = connectionServer_
                                ->send_packets(id, {std::make_shared<
                                                       ServerInfoPacket>(players,
                                                                         static_cast<std::uint16_t>(
                                                                             maxPlayers_))});
                !sent)
                return std::unexpected(std::move(sent.error()));
        }
        std::lock_guard scripts(scriptLock_);
        {
            std::shared_lock guard(clientsLock_);
            if (clients_.value(clientId) != client || disconnectingClients_.contains(clientId))
                return {};
        }
        for (auto&& script : scriptContexts_) {
            if (auto invoked =
                    recover_lua_script_error(script.second->invoke("acceptConnection", clientId));
                !invoked)
                return std::unexpected(std::move(invoked.error()));
        }
        return {};
    }();
    if (!accepted && registered) {
        if (is_connected_client(*registered)) {
            if (auto disconnected =
                    do_disconnection_(*registered, "Connection initialization failed");
                !disconnected)
                return std::unexpected(
                    accepted.error().with_related(disconnected.error(),
                                                  "Connection initialization rollback failed"));
        } else {
            auto removed = connectionServer_->remove_connection(*registered);
            if (!removed)
                return std::unexpected(
                    accepted.error().with_related(removed.error(),
                                                  "Removing failed connection failed"));
            std::unique_lock locker(mainLock_, std::defer_lock);
            lock_with_diagnostics(locker);
            deadConnections_.push_back(
                {std::move(*removed),
                 std::chrono::time_point_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() + std::chrono::microseconds(500))});
        }
    }
    return accepted;
}

std::expected<WarpToWorld, StarException>
UniverseServer::resolve_warp_action_(WarpAction warpAction, ConnectionId clientId,
                                     bool deploy) const {
    auto clientContext = clients_.value(clientId);
    if (!clientContext)
        return {};

    WorldId toWorldId;
    SpawnTarget spawnTarget;

    if (std::holds_alternative<WarpToWorld>(warpAction)) {
        auto const& toWorld = std::get<WarpToWorld>(warpAction);
        if (std::holds_alternative<std::monostate>(toWorld.world))
            toWorldId = clientContext->player_world_id();
        else
            toWorldId = toWorld.world;
        spawnTarget = toWorld.target;
    } else if (std::holds_alternative<WarpToPlayer>(warpAction)) {
        if (auto toClientId = get_client_for_uuid_(std::get<WarpToPlayer>(warpAction))) {
            auto target = clients_.get(*toClientId);
            if (!target)
                return std::unexpected(std::move(target.error()));
            if (auto toClientWorld = target->get()->player_world()) {
                auto position = toClientWorld->player_revive_position(*toClientId);
                if (!position)
                    return std::unexpected(std::move(position.error()));
                if (auto toClientPosition = *position) {
                    toWorldId = toClientWorld->world_id();
                    if (deploy)
                        spawnTarget.emplace<0>();
                    else
                        spawnTarget = SpawnTargetPosition(*toClientPosition);
                }
            }
        }
    } else if (std::holds_alternative<WarpAlias>(warpAction)) {
        auto shortcut = std::get<WarpAlias>(warpAction);
        if (shortcut == WarpAlias::Return) {
            if (auto returnWarp = clientContext->player_return_warp()) {
                toWorldId = returnWarp.world;
                spawnTarget = returnWarp.target;
            }
        } else if (shortcut == WarpAlias::OrbitedWorld) {
            if (auto warpAction = clientContext->orbit_warp_action()) {
                if (std::holds_alternative<WarpToWorld>(warpAction->first)) {
                    auto const& warpToWorld = std::get<WarpToWorld>(warpAction->first);
                    toWorldId = warpToWorld.world;
                    spawnTarget = warpToWorld.target;
                }
            }
        } else if (shortcut == WarpAlias::OwnShip) {
            toWorldId = ClientShipWorldId(clientContext->player_uuid());
        }
    }

    if (std::holds_alternative<ClientShipWorldId>(toWorldId)) {
        if (secureWarps_) {
            auto allowed = can_warp_to_ship_(clientId, std::get<ClientShipWorldId>(toWorldId));
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            if (!*allowed)
                return WarpToWorld{};
        }
    }

    return WarpToWorld(toWorldId, spawnTarget);
}

std::expected<bool, StarException>
UniverseServer::can_warp_to_ship_(ConnectionId clientId, Uuid const& targetShipUuid) const {
    auto clientContext = clients_.value(clientId);
    if (!clientContext)
        return false;

    Uuid callerUuid = clientContext->player_uuid();

    if (targetShipUuid == callerUuid || clientContext->is_admin())
        return true;

    auto callerTeam = teamManager_->get_team(callerUuid);
    if (!callerTeam)
        return false;

    if (auto ownerTeam = teamManager_->get_team(targetShipUuid)) {
        if (*ownerTeam == *callerTeam)
            return true;
    }

    for (auto const& otherClient : clients_) {
        if (otherClient.first == clientId)
            continue;
        auto otherTeam = teamManager_->get_team(otherClient.second->player_uuid());
        if (!otherTeam || *otherTeam != *callerTeam)
            continue;
        WorldId otherWorldId = otherClient.second->player_world_id();
        if (std::holds_alternative<ClientShipWorldId>(otherWorldId)) {
            if (std::get<ClientShipWorldId>(otherWorldId) == targetShipUuid)
                return true;
        }
    }

    if (auto logged = root_.logger().warn("UniverseServer: Rejected ship warp from {} to ship {} "
                                          "- not in team and no teammate present",
                                          callerUuid.hex(), targetShipUuid.hex());
        !logged)
        return std::unexpected(std::move(logged.error()));
    return false;
}

std::expected<void, StarException>
UniverseServer::do_disconnection_(ConnectionId clientId, String const& reason,
                                  std::shared_ptr<ServerClientContext> const& expectedClient) {
    std::unique_lock scripts(scriptLock_);
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::unique_lock clientsLocker(clientsLock_);
    auto client = clients_.value(clientId);
    if (!client || (expectedClient && client != expectedClient) ||
        !disconnectionAttempts_.add(clientId))
        return {};
    auto binding = root_.content().pin();
    auto finishAttempt = make_scope_exit([&] {
        if (!locker.owns_lock())
            lock_with_diagnostics(locker);
        disconnectionAttempts_.remove(clientId);
    });
    std::optional<StarException> error;
    auto record = [&](auto&& result) {
        if (result)
            return true;
        if (error)
            *error = error->with_related(result.error(), "Additional client disconnection failure");
        else
            error = std::move(result.error());
        return false;
    };
    bool const first = disconnectingClients_.add(clientId);
    clientsLocker.unlock();
    if (first) {
        pendingPlayerWarps_.remove(clientId);
        subWorldChanges_.remove(clientId);
        pendingSubWorlds_.remove(clientId);
        locker.unlock();
        for (auto&& script : scriptContexts_)
            record(recover_lua_script_error(script.second->invoke("doDisconnection", clientId)));
        lock_with_diagnostics(locker);
        teamManager_->player_disconnected(client->player_uuid());
    }
    scripts.unlock();
    {
        std::unique_lock messageLocker(messageLock_, std::defer_lock);
        lock_with_diagnostics(messageLocker);
        for (auto it = universeMessageResponses_.begin(); it != universeMessageResponses_.end();) {
            auto origin = std::holds_alternative<ConnectionId>(it->second.second)
                              ? std::optional{std::get<ConnectionId>(it->second.second)}
                              : std::nullopt;
            if (it->second.first != clientId) {
                if (origin && *origin == clientId)
                    it = universeMessageResponses_.erase(it);
                else
                    ++it;
                continue;
            }
            if (std::holds_alternative<RpcPromiseKeeper<Json>>(it->second.second))
                record(std::get<RpcPromiseKeeper<Json>>(it->second.second)
                           .fail("Client disconnected"));
            else if (origin && connectionServer_->has_connection(*origin))
                record(connectionServer_
                           ->send_packets(*origin,
                                          {std::make_shared<
                                              UniverseMessageResponse>(std::unexpected(String(
                                                                           "Client disconnected")),
                                                                       it->first)}));
            it = universeMessageResponses_.erase(it);
        }
    }
    bool departed = true;
    auto revive = client->player_revive_warp();
    if (!revive)
        revive = WarpToWorld(ClientShipWorldId(client->player_uuid()));
    if (auto world = client->player_world()) {
        locker.unlock();
        if (unavailable_for_warp(*world)) {
            revive = WarpToWorld(ClientShipWorldId(client->player_uuid()));
        } else {
            auto position = world->player_revive_position(clientId);
            if (record(position) && *position)
                revive = WarpToWorld(world->world_id(), SpawnTargetPosition(**position));
        }
        auto packets = world->remove_client(clientId);
        if (record(packets)) {
            if (connectionServer_->has_connection(clientId))
                record(connectionServer_->send_packets(clientId, std::move(*packets)));
            client->clear_player_world();
        } else {
            departed = false;
            auto finalPackets = world->pull_outgoing_packets(clientId);
            if (!finalPackets.empty() && connectionServer_->has_connection(clientId))
                record(connectionServer_->send_packets(clientId, std::move(finalPackets)));
        }
        auto name = Star::print_world_id(world->world_id());
        if (record(name))
            chatProcessor_.leave_channel(clientId, *name);
        lock_with_diagnostics(locker);
    }
    for (auto const& subWorld : client->sub_worlds()) {
        auto world = client->sub_world(subWorld);
        if (!world)
            continue;
        locker.unlock();
        auto packets = world->remove_client(main_to_sub_world_connection_id(clientId));
        bool removed = record(packets);
        if (removed && connectionServer_->has_connection(clientId))
            record(connectionServer_->send_packets(clientId, std::move(*packets)));
        if (!removed) {
            auto finalPackets =
                world->pull_outgoing_packets(main_to_sub_world_connection_id(clientId));
            if (!finalPackets.empty() && connectionServer_->has_connection(clientId))
                record(connectionServer_->send_packets(clientId, std::move(finalPackets)));
        }
        lock_with_diagnostics(locker);
        if (removed)
            client->clear_sub_world(subWorld);
        else
            departed = false;
    }
    client->set_player_revive_warp(revive);
    if (auto system = client->system_world()) {
        if (record(system->remove_client(clientId)))
            client->clear_system_world();
        else
            departed = false;
    }
    record(client->fail_world_requests());
    if (chatProcessor_.has_client(clientId))
        record(chatProcessor_.disconnect_client(clientId));
    auto status = connectionServer_->connection_status(clientId);
    if (status && status->open) {
        locker.unlock();
        if (!record(refresh_client_world_chunks_(client, ClientStoragePhase::Disconnecting)))
            departed = false;
        lock_with_diagnostics(locker);
        if (auto contextUpdate = send_client_context_update_(*client); !contextUpdate) {
            auto currentStatus = connectionServer_->connection_status(clientId);
            if (currentStatus && currentStatus->open) {
                if (!record(std::move(contextUpdate)))
                    departed = false;
            }
        }
        // World final packets and context always precede the disconnect packet.
        if (departed)
            record(
                connectionServer_->send_packets(clientId, {std::make_shared<ServerDisconnectPacket>(
                                                              reason)}));
    }
    locker.unlock();
    bool persisted =
        record(save_client_context_(binding.snapshot(), client, ClientStoragePhase::Disconnecting));
    lock_with_diagnostics(locker);
    clientsLocker.lock();
    if (persisted && departed) {
        // Keep stopped or in-flight worlds for final guest packets and cleanup,
        // but prevent the next session from inheriting those registry entries.
        for (auto const& id : worlds_ | std::views::keys) {
            if ((std::holds_alternative<ClientShipWorldId>(id) &&
                 std::get<ClientShipWorldId>(id) == client->player_uuid()) ||
                (std::holds_alternative<ClientCustomWorldId>(id) &&
                 std::get<ClientCustomWorldId>(id).uuid == client->player_uuid()))
                disconnectedClientWorlds_.add(id);
        }
        clients_.remove(clientId);
        disconnectingClients_.remove(clientId);
        pendingDisconnections_.remove(clientId);
    } else {
        pendingDisconnections_.try_emplace(clientId, reason);
    }
    if (status && departed) {
        auto removed = connectionServer_->remove_connection(clientId);
        if (record(removed))
            deadConnections_.push_back(
                {std::move(*removed),
                 std::chrono::time_point_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() + std::chrono::microseconds(500))});
    }
    if (persisted && departed)
        record(root_.logger().info("UniverseServer: Client {} disconnected for reason: {}",
                                   client->descriptive_name(), reason));
    auto players = static_cast<std::uint16_t>(clients_.size());
    for (auto id : clients_ | std::views::keys) {
        if (connectionServer_->has_connection(id))
            record(
                connectionServer_
                    ->send_packets(id,
                                   {std::make_shared<ServerInfoPacket>(players,
                                                                       static_cast<std::uint16_t>(
                                                                           maxPlayers_))}));
    }
    clientsLocker.unlock();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::optional<ConnectionId> UniverseServer::get_client_for_uuid_(Uuid const& uuid) const {
    for (auto const& p : clients_) {
        if (p.second->player_uuid() == uuid)
            return p.second->client_id();
    }

    return {};
}

std::expected<std::shared_ptr<WorldServerThread>, StarException>
UniverseServer::get_world_(WorldId const& worldId, bool includeDisconnected) {
    if (!includeDisconnected && disconnectedClientWorlds_.contains(worldId))
        return nullptr;
    auto position = worlds_.find(worldId);
    if (position == worlds_.end() || !position->second)
        return nullptr;
    auto& promise = position->second;
    auto result = [&]() -> std::expected<std::shared_ptr<WorldServerThread>, StarException> {
        auto ready = promise->poll();
        if (!ready)
            return std::unexpected(std::move(ready.error()));
        if (!*ready)
            return nullptr;
        return promise->get();
    }();
    if (result)
        return result;
    if (auto retired = retire_failed_world_creation_(worldId, promise, result.error()); !retired)
        return std::unexpected(std::move(retired.error()));
    return nullptr;
}

std::expected<std::shared_ptr<WorldServerThread>, StarException>
UniverseServer::create_world_(WorldId const& worldId) {
    if (disconnectedClientWorlds_.contains(worldId))
        return nullptr;
    if (!worlds_.contains(worldId)) {
        auto promise = make_world_promise_(worldId);
        if (!promise)
            return std::unexpected(std::move(promise.error()));
        if (!*promise)
            return nullptr;
        if (auto added = worlds_.add(worldId, std::move(*promise)); !added)
            return std::unexpected(std::move(added.error()));
    }
    auto entry = worlds_.get(worldId);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto& promise = entry->get();
    if (!promise)
        return nullptr;
    if (workerPool_.is_worker_thread() &&
        std::holds_alternative<WorldServerPromise::Worker>(promise->currentPromise) &&
        !promise->done())
        return std::unexpected(
            UniverseServerException("Cannot wait for another world load from a universe worker"));
    auto result = promise->get();
    if (result)
        return result;
    if (auto retired = retire_failed_world_creation_(worldId, promise, result.error()); !retired)
        return std::unexpected(std::move(retired.error()));
    return nullptr;
}

std::expected<std::optional<std::shared_ptr<WorldServerThread>>, StarException>
UniverseServer::trigger_world_creation_(WorldId const& worldId) {
    if (disconnectedClientWorlds_.contains(worldId))
        return std::nullopt;
    if (!worlds_.contains(worldId)) {
        auto promise = make_world_promise_(worldId);
        if (!promise)
            return std::unexpected(std::move(promise.error()));
        if (!*promise)
            return std::optional<std::shared_ptr<WorldServerThread>>(nullptr);
        if (auto added = worlds_.add(worldId, std::move(*promise)); !added)
            return std::unexpected(std::move(added.error()));
        return std::nullopt;
    }
    auto entry = worlds_.get(worldId);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto& promise = entry->get();
    if (!promise)
        return std::optional<std::shared_ptr<WorldServerThread>>(nullptr);
    auto result =
        [&]() -> std::expected<std::optional<std::shared_ptr<WorldServerThread>>, StarException> {
        auto ready = promise->poll();
        if (!ready)
            return std::unexpected(std::move(ready.error()));
        if (!*ready)
            return std::nullopt;
        auto world = promise->get();
        if (!world)
            return std::unexpected(std::move(world.error()));
        return std::optional<std::shared_ptr<WorldServerThread>>(std::move(*world));
    }();
    if (result)
        return result;
    if (auto retired = retire_failed_world_creation_(worldId, promise, result.error()); !retired)
        return std::unexpected(std::move(retired.error()));
    return std::optional<std::shared_ptr<WorldServerThread>>(nullptr);
}

std::expected<void, StarException>
UniverseServer::retire_failed_world_creation_(WorldId const& worldId,
                                              std::optional<WorldServerPromise>& promise,
                                              StarException const& error) {
    promise.reset();
    if (error.has_related_error())
        return std::unexpected(error);
    if (auto logged = root_.logger().error_exception("UniverseServer: error during world create",
                                                     ExceptionDiagnostic(error));
        !logged)
        return std::unexpected(
            logged.error().with_related(error, "Original world creation failure"));
    if (auto died = world_died_with_error_(worldId); !died)
        return std::unexpected(died.error().with_related(error, "Original world creation failure"));
    return {};
}

std::expected<std::optional<UniverseServer::WorldServerPromise>, StarException>
UniverseServer::make_world_promise_(WorldId const& worldId) {
    if (std::holds_alternative<CelestialWorldId>(worldId))
        return celestial_world_promise_(std::get<CelestialWorldId>(worldId));
    else if (std::holds_alternative<ClientShipWorldId>(worldId))
        return ship_world_promise_(std::get<ClientShipWorldId>(worldId));
    else if (std::holds_alternative<InstanceWorldId>(worldId))
        return instance_world_promise_(std::get<InstanceWorldId>(worldId));
    else if (std::holds_alternative<CustomWorldId>(worldId))
        return custom_world_promise_(std::get<CustomWorldId>(worldId));
    else if (std::holds_alternative<ClientCustomWorldId>(worldId))
        return client_custom_world_promise_(std::get<ClientCustomWorldId>(worldId));
    else
        return {};
}

std::expected<std::optional<UniverseServer::WorldServerPromise>, StarException>
UniverseServer::ship_world_promise_(ClientShipWorldId const& id) {
    auto clientId = client_for_uuid(id);
    if (!clientId)
        return std::nullopt;
    auto context = clients_.get(*clientId);
    if (!context)
        return std::unexpected(std::move(context.error()));
    auto client = context->get();
    return WorldServerPromise(
        schedule<std::shared_ptr<
            WorldServerThread>>(*worldLoads_,
                                [&universe = *this, &mRoot = root_,
                                 &mUniverseSettings = universeSettings_, &mPause = pause_, id,
                                 client = std::move(client),
                                 content = root_.content().capture()](std::stop_token)
                                    -> std::expected<std::shared_ptr<WorldServerThread>,
                                                     StarException> {
                                    auto binding = content.bind();
                                    std::shared_ptr<WorldServer> ship;
                                    auto chunks = client->ship_chunks();
                                    if (!chunks.empty()) {
                                        auto loaded =
                                            [&]() -> std::expected<std::shared_ptr<WorldServer>,
                                                                   StarException> {
                                            if (auto logged =
                                                    mRoot.logger().info("UniverseServer: Loading "
                                                                        "client ship world {}",
                                                                        id);
                                                !logged)
                                                return std::unexpected(std::move(logged.error()));
                                            return WorldServer::create(mRoot, chunks,
                                                                       std::cref(
                                                                           *mUniverseSettings));
                                        }();
                                        // A replacement ship would overwrite the owner's last
                                        // saved chunks on the very next context update.
                                        if (!loaded)
                                            return std::unexpected(loaded.error().with_context(
                                                Star::format("Could not load client ship {}", id)));
                                        ship = std::move(*loaded);
                                    }
                                    if (!ship) {
                                        if (auto logged =
                                                mRoot.logger().info("UniverseServer: Creating new "
                                                                    "client ship world {}",
                                                                    id);
                                            !logged)
                                            return std::unexpected(std::move(logged.error()));
                                        auto species = client->ship_species();
                                        auto definitions =
                                            std::as_const(universe.speciesShips_).get(species);
                                        if (!definitions)
                                            return std::unexpected(UniverseServerException(
                                                Star::format("UniverseServer: cannot create ship "
                                                             "world {} for unknown ship "
                                                             "species '{}'",
                                                             id, species)));
                                        auto first = definitions->get().first();
                                        if (!first)
                                            return std::unexpected(std::move(first.error()));
                                        auto structure =
                                            WorldStructure::create(mRoot, first->get());
                                        if (!structure)
                                            return std::unexpected(std::move(structure.error()));
                                        Vec2U size(2048, 2048);
                                        auto configuredSize = structure->config_value("worldSize");
                                        if (!configuredSize)
                                            return std::unexpected(
                                                std::move(configuredSize.error()));
                                        if (*configuredSize) {
                                            auto parsed = configuredSize->as<Vec2U>();
                                            if (!parsed)
                                                return std::unexpected(std::move(parsed.error()));
                                            size = *parsed;
                                        }
                                        auto storage = File::ephemeral_file(mRoot.random());
                                        if (!storage)
                                            return std::unexpected(std::move(storage.error()));
                                        auto created =
                                            WorldServer::create(mRoot, size, std::move(*storage),
                                                                std::cref(*mUniverseSettings));
                                        if (!created)
                                            return std::unexpected(std::move(created.error()));
                                        ship = std::move(*created);
                                        auto central =
                                            ship->set_central_structure(std::move(*structure));
                                        if (!central)
                                            return std::unexpected(std::move(central.error()));
                                        auto seed = client->ship_upgrade_seed();
                                        auto upgrades = seed;
                                        auto assets = content.get<Assets>();
                                        if (!assets)
                                            return std::unexpected(std::move(assets.error()));
                                        auto base = (*assets)->json("/ships/shipupgrades.config");
                                        if (!base)
                                            return std::unexpected(std::move(base.error()));
                                        if (auto applied = upgrades.apply(*base); !applied)
                                            return std::unexpected(std::move(applied.error()));
                                        auto configured =
                                            ship->central_structure().config_value("shipUpgrades");
                                        if (!configured)
                                            return std::unexpected(std::move(configured.error()));
                                        if (auto applied = upgrades.apply(*configured); !applied)
                                            return std::unexpected(std::move(applied.error()));
                                        client->commit_ship_structure_upgrades(seed, upgrades);
                                        ship->set_spawning_enabled(false);
                                        if (auto set =
                                                ship->set_property("invinciblePlayers", true);
                                            !set)
                                            return std::unexpected(std::move(set.error()));
                                        if (auto set = ship->set_property("ship.level", 0); !set)
                                            return std::unexpected(std::move(set.error()));
                                        if (auto set = ship->set_property("ship.species", species);
                                            !set)
                                            return std::unexpected(std::move(set.error()));
                                        if (auto set = ship->set_property("ship.fuel", 0); !set)
                                            return std::unexpected(std::move(set.error()));
                                        if (auto set = ship->set_property("ship.maxFuel",
                                                                          upgrades.maxFuel);
                                            !set)
                                            return std::unexpected(std::move(set.error()));
                                        if (auto set = ship->set_property("ship.crewSize",
                                                                          upgrades.crewSize);
                                            !set)
                                            return std::unexpected(std::move(set.error()));
                                        if (auto set = ship->set_property("ship.fuelEfficiency",
                                                                          upgrades.fuelEfficiency);
                                            !set)
                                            return std::unexpected(std::move(set.error()));
                                        if (auto set = ship->set_property("ship.epoch",
                                                                          time::time_since_epoch());
                                            !set)
                                            return std::unexpected(std::move(set.error()));
                                    }
                                    auto clock = std::make_shared<Clock>();
                                    auto epoch = ship->get_property("ship.epoch");
                                    if (!epoch)
                                        return std::unexpected(std::move(epoch.error()));
                                    if (!epoch->can_convert(Json::Type::Float)) {
                                        if (auto set = ship->set_property("ship.epoch",
                                                                          time::time_since_epoch());
                                            !set)
                                            return std::unexpected(std::move(set.error()));
                                    } else {
                                        auto time = epoch->as<double>();
                                        if (!time)
                                            return std::unexpected(std::move(time.error()));
                                        clock->set_time(time::time_since_epoch() - *time);
                                    }
                                    ship->set_universe_settings(mUniverseSettings);
                                    ship->set_reference_clock(clock);
                                    clock->start();
                                    auto system = client->system_world();
                                    auto sky =
                                        system ? system->client_sky_parameters(client->client_id())
                                               : universe.celestial_sky_parameters_(
                                                     client->ship_coordinate());
                                    if (!sky)
                                        return std::unexpected(std::move(sky.error()));
                                    if (auto set = ship->set_orbital_sky(*sky); !set)
                                        return std::unexpected(std::move(set.error()));
                                    if (auto lua = ship->init_lua(universe); !lua)
                                        return std::unexpected(std::move(lua.error()));
                                    auto thread =
                                        WorldServerThread::create(ship, ClientShipWorldId(id));
                                    if (!thread)
                                        return std::unexpected(std::move(thread.error()));
                                    (*thread)->set_pause(mPause);
                                    auto initial = (*thread)->read_chunks();
                                    if (!initial)
                                        return std::unexpected(std::move(initial.error()));
                                    client->update_ship_chunks(std::move(*initial));
                                    return universe.start_world_thread_(std::move(*thread), id);
                                }));
}

std::expected<std::optional<UniverseServer::WorldServerPromise>, StarException>
UniverseServer::celestial_world_promise_(CelestialWorldId const& id) {
    if (!id)
        return std::nullopt;
    return WorldServerPromise(schedule<std::shared_ptr<WorldServerThread>>(
        *worldLoads_,
        [&universe = *this, &mRoot = root_, &mUniverseSettings = universeSettings_,
         &mPause = pause_, id, directory = storageDirectory_, database = celestialDatabase_,
         clock = universeClock_, content = root_.content().capture()](
            std::stop_token) -> std::expected<std::shared_ptr<WorldServerThread>, StarException> {
            auto binding = content.bind();
            std::shared_ptr<WorldServer> world;
            auto path = File::relative_to(directory, Star::format("{}.world", id.filename()));
            auto exists = File::is_regular_file(path);
            if (!exists)
                return std::unexpected(std::move(exists.error()));
            if (*exists) {
                auto loaded = [&]() -> std::expected<std::shared_ptr<WorldServer>, StarException> {
                    if (auto logged =
                            mRoot.logger().info("UniverseServer: Loading celestial world {}", id);
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    auto file = File::open(path, IOMode::ReadWrite);
                    if (!file)
                        return std::unexpected(std::move(file.error()));
                    return WorldServer::create(mRoot, std::move(*file),
                                               std::cref(*mUniverseSettings));
                }();
                if (loaded)
                    world = std::move(*loaded);
                else {
                    if (auto logged =
                            mRoot.logger()
                                .error_exception(Star::format("UniverseServer: Could not load "
                                                              "celestial world {}, removing",
                                                              id),
                                                 ExceptionDiagnostic(loaded.error()));
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    if (auto renamed =
                            File::rename(path, Star::format("{}.{}.fail", path,
                                                            time::milliseconds_since_epoch()));
                        !renamed)
                        return std::unexpected(std::move(renamed.error()));
                }
            }
            if (!world) {
                if (auto logged =
                        mRoot.logger().info("UniverseServer: Creating celestial world {}", id);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                auto worldTemplate = WorldTemplate::create(mRoot, id, database);
                if (!worldTemplate)
                    return std::unexpected(std::move(worldTemplate.error()));
                auto file = File::open(path, IOMode::ReadWrite | IOMode::Truncate);
                if (!file)
                    return std::unexpected(std::move(file.error()));
                auto created = WorldServer::create(mRoot, *worldTemplate, std::move(*file),
                                                   std::cref(*mUniverseSettings));
                if (!created)
                    return std::unexpected(std::move(created.error()));
                world = std::move(*created);
                if (auto persistent = database->mark_persistent(id); !persistent)
                    return std::unexpected(std::move(persistent.error()));
            }
            world->set_universe_settings(mUniverseSettings);
            world->set_reference_clock(clock);
            if (auto lua = world->init_lua(universe); !lua)
                return std::unexpected(std::move(lua.error()));
            auto thread = WorldServerThread::create(world, id);
            if (!thread)
                return std::unexpected(std::move(thread.error()));
            (*thread)->set_pause(mPause);
            return universe.start_world_thread_(std::move(*thread), id);
        }));
}

std::expected<std::optional<UniverseServer::WorldServerPromise>, StarException>
UniverseServer::instance_world_promise_(InstanceWorldId const& id) {
    auto load =
        [&universe = *this, &mRoot = root_, &mUniverseSettings = universeSettings_,
         &mPause = pause_, id, directory = storageDirectory_, clock = universeClock_,
         content = root_.content().capture()](
            std::stop_token) -> std::expected<std::shared_ptr<WorldServerThread>, StarException> {
        auto binding = content.bind();
        auto assets = content.get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto instances = (*assets)->json("/instance_worlds.config");
        if (!instances)
            return std::unexpected(std::move(instances.error()));
        auto config = instances->get(id.instance);
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto hasSeed = config->contains("seed");
        if (!hasSeed)
            return std::unexpected(std::move(hasSeed.error()));
        std::uint64_t seed;
        if (*hasSeed) {
            auto configuredSeed = config->get<std::uint64_t>("seed");
            if (!configuredSeed)
                return std::unexpected(std::move(configuredSeed.error()));
            seed = *configuredSeed;
        } else {
            seed = mRoot.random().next_u64();
        }
        auto type = config->get<String>("type");
        if (!type)
            return std::unexpected(std::move(type.error()));
        std::shared_ptr<VisitableWorldParameters> parameters;
        auto terrestrial = type->equals_ignore_case("Terrestrial");
        if (!terrestrial)
            return std::unexpected(std::move(terrestrial.error()));
        if (*terrestrial) {
            auto planetType = config->get<String>("planetType");
            if (!planetType)
                return std::unexpected(std::move(planetType.error()));
            auto size = config->get<String>("planetSize");
            if (!size)
                return std::unexpected(std::move(size.error()));
            auto generated = generate_terrestrial_world_parameters(mRoot, *planetType, *size, seed);
            if (!generated)
                return std::unexpected(std::move(generated.error()));
            parameters = std::move(*generated);
        } else {
            auto asteroids = type->equals_ignore_case("Asteroids");
            if (!asteroids)
                return std::unexpected(std::move(asteroids.error()));
            if (*asteroids) {
                auto generated = generate_asteroids_world_parameters(mRoot, seed);
                if (!generated)
                    return std::unexpected(std::move(generated.error()));
                parameters = std::move(*generated);
            } else {
                auto floating = type->equals_ignore_case("FloatingDungeon");
                if (!floating)
                    return std::unexpected(std::move(floating.error()));
                if (!*floating)
                    return std::unexpected(
                        UniverseServerException(Star::format("Unknown world type: '{}'\n", *type)));
                auto dungeon = config->get<String>("dungeonWorld");
                if (!dungeon)
                    return std::unexpected(std::move(dungeon.error()));
                auto generated = generate_floating_dungeon_world_parameters(mRoot, *dungeon);
                if (!generated)
                    return std::unexpected(std::move(generated.error()));
                parameters = std::move(*generated);
            }
        }
        if (id.level)
            parameters->threatLevel = *id.level;
        auto hasBeam = config->contains("beamUpRule");
        if (!hasBeam)
            return std::unexpected(std::move(hasBeam.error()));
        if (*hasBeam) {
            auto beam = config->get<String>("beamUpRule");
            if (!beam)
                return std::unexpected(std::move(beam.error()));
            auto rule = enum_value<BEAM_UP_RULE_NAMES>(*beam);
            if (!rule)
                return std::unexpected(std::move(rule.error()));
            parameters->beamUpRule = *rule;
        }
        auto deathDrops = config->get<bool>("disableDeathDrops", false);
        if (!deathDrops)
            return std::unexpected(std::move(deathDrops.error()));
        parameters->disableDeathDrops = *deathDrops;
        auto skyJson = config->get("skyParameters", Json());
        if (!skyJson)
            return std::unexpected(std::move(skyJson.error()));
        auto sky = SkyParameters::create(*skyJson);
        if (!sky)
            return std::unexpected(std::move(sky.error()));
        auto worldTemplate = WorldTemplate::create(mRoot, parameters, *sky, seed);
        if (!worldTemplate)
            return std::unexpected(std::move(worldTemplate.error()));
        auto properties = config->get<JsonObject>("worldProperties", {});
        if (!properties)
            return std::unexpected(std::move(properties.error()));
        auto spawning = config->get<bool>("spawningEnabled", true);
        if (!spawning)
            return std::unexpected(std::move(spawning.error()));
        auto persistent = config->get<bool>("persistent", false);
        if (!persistent)
            return std::unexpected(std::move(persistent.error()));
        auto useClock = config->get<bool>("useUniverseClock", false);
        if (!useClock)
            return std::unexpected(std::move(useClock.error()));

        std::shared_ptr<WorldServer> world;
        bool existed = false;
        if (*persistent) {
            String identifier = id.instance;
            if (id.uuid)
                identifier = Star::format("{}-{}", identifier, id.uuid->hex());
            if (id.level)
                identifier = Star::format("{}-{}", identifier, *id.level);
            auto path = File::relative_to(directory, Star::format("unique-{}.world", identifier));
            auto exists = File::is_regular_file(path);
            if (!exists)
                return std::unexpected(std::move(exists.error()));
            if (*exists) {
                auto loaded = [&]() -> std::expected<std::shared_ptr<WorldServer>, StarException> {
                    if (auto logged =
                            mRoot.logger()
                                .info("UniverseServer: Loading persistent unique instance world {}",
                                      id.instance);
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    auto file = File::open(path, IOMode::ReadWrite);
                    if (!file)
                        return std::unexpected(std::move(file.error()));
                    return WorldServer::create(mRoot, std::move(*file),
                                               std::cref(*mUniverseSettings));
                }();
                if (loaded) {
                    world = std::move(*loaded);
                    existed = true;
                } else {
                    if (auto logged =
                            mRoot.logger()
                                .error_exception(Star::format("UniverseServer: Could not load "
                                                              "persistent unique instance world "
                                                              "{}, removing",
                                                              id.instance),
                                                 ExceptionDiagnostic(loaded.error()));
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    if (auto renamed =
                            File::rename(path, Star::format("{}.{}.fail", path,
                                                            time::milliseconds_since_epoch()));
                        !renamed)
                        return std::unexpected(std::move(renamed.error()));
                }
            }
            if (!world) {
                if (auto logged =
                        mRoot.logger()
                            .info("UniverseServer: Creating persistent unique instance world {}",
                                  id.instance);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                auto file = File::open(path, IOMode::ReadWrite | IOMode::Truncate);
                if (!file)
                    return std::unexpected(std::move(file.error()));
                auto created = WorldServer::create(mRoot, *worldTemplate, std::move(*file),
                                                   std::cref(*mUniverseSettings));
                if (!created)
                    return std::unexpected(std::move(created.error()));
                world = std::move(*created);
            }
        } else {
            auto path = universe.temp_world_file_(id);
            auto expiry = config->opt<std::int64_t>("tempWorldDeleteTime");
            if (!expiry)
                return std::unexpected(std::move(expiry.error()));
            std::uint64_t deleteTime = expiry->value_or(0);
            auto exists = File::is_regular_file(path);
            if (!exists)
                return std::unexpected(std::move(exists.error()));
            auto worldName = Star::print_world_id(id);
            if (!worldName)
                return std::unexpected(std::move(worldName.error()));
            if (*exists) {
                bool indexed;
                {
                    std::lock_guard indexLock(universe.tempWorldIndexMutex_);
                    indexed = universe.tempWorldIndex_.contains(id);
                }
                if (indexed) {
                    auto file = File::open(path, IOMode::ReadWrite);
                    if (!file)
                        return std::unexpected(std::move(file.error()));
                    auto size = (*file)->size();
                    if (!size)
                        return std::unexpected(std::move(size.error()));
                    if (*size > 0) {
                        if (auto logged = mRoot.logger().info("UniverseServer: Loading temporary "
                                                              "instance world {} from storage",
                                                              *worldName);
                            !logged)
                            return std::unexpected(std::move(logged.error()));
                        auto loaded = WorldServer::create(mRoot, std::move(*file),
                                                          std::cref(*mUniverseSettings));
                        if (loaded) {
                            world = std::move(*loaded);
                            existed = true;
                        } else if (auto logged =
                                       mRoot.logger()
                                           .error_exception(Star::
                                                                format("UniverseServer: Could not "
                                                                       "load temporary instance "
                                                                       "world '{}', re-creating",
                                                                       *worldName),
                                                            ExceptionDiagnostic(loaded.error()));
                                   !logged) {
                            return std::unexpected(std::move(logged.error()));
                        }
                    }
                } else if (auto removed = File::remove(path); !removed) {
                    return std::unexpected(std::move(removed.error()));
                }
            }
            if (!world) {
                if (auto logged = mRoot.logger().info("UniverseServer: Creating temporary "
                                                      "instance world '{}' with expiry time {}",
                                                      *worldName, deleteTime);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                auto file = File::open(path, IOMode::ReadWrite);
                if (!file)
                    return std::unexpected(std::move(file.error()));
                auto created = WorldServer::create(mRoot, *worldTemplate, std::move(*file),
                                                   std::cref(*mUniverseSettings));
                if (!created)
                    return std::unexpected(std::move(created.error()));
                world = std::move(*created);
                std::lock_guard indexLock(universe.tempWorldIndexMutex_);
                universe.tempWorldIndex_.set(id, {clock->milliseconds(), deleteTime});
            }
        }
        world->set_universe_settings(mUniverseSettings);
        for (auto const& property : *properties) {
            if (auto set = world->set_property(property.first, property.second); !set)
                return std::unexpected(std::move(set.error()));
        }
        if (auto set = world->set_property("ephemeral", !*persistent); !set)
            return std::unexpected(std::move(set.error()));
        world->set_spawning_enabled(*spawning);
        if (*useClock)
            world->set_reference_clock(clock);
        if (!existed) {
            for (auto const& action :
                 mUniverseSettings->current_flag_actions_for_instance_world(id.instance)) {
                if (auto placed = world->place_dungeon(action.dungeonId, action.targetPosition, 0);
                    !placed)
                    return std::unexpected(std::move(placed.error()));
            }
        }
        if (auto lua = world->init_lua(universe); !lua)
            return std::unexpected(std::move(lua.error()));
        auto thread = WorldServerThread::create(world, id);
        if (!thread)
            return std::unexpected(std::move(thread.error()));
        (*thread)->set_pause(mPause);
        return universe.start_world_thread_(std::move(*thread), id);
    };
    return WorldServerPromise(
        schedule<std::shared_ptr<WorldServerThread>>(*worldLoads_, std::move(load)));
}

std::expected<std::optional<UniverseServer::WorldServerPromise>, StarException>
UniverseServer::custom_world_promise_(CustomWorldId const& id,
                                      std::optional<std::shared_ptr<WorldTemplate>> worldTemplate) {
    return WorldServerPromise(
        schedule<std::shared_ptr<
            WorldServerThread>>(*worldLoads_,
                                [&universe = *this, &mRoot = root_,
                                 &mUniverseSettings = universeSettings_, &mPause = pause_, id,
                                 worldTemplate = std::move(worldTemplate),
                                 directory = storageDirectory_, clock = universeClock_,
                                 content = root_.content().capture()](std::stop_token)
                                    -> std::expected<std::shared_ptr<WorldServerThread>,
                                                     StarException> {
                                    auto binding = content.bind();
                                    auto forward = id.contains("../");
                                    if (!forward)
                                        return std::unexpected(std::move(forward.error()));
                                    bool upward = *forward;
                                    if (!upward) {
                                        auto backward = id.contains("..\\");
                                        if (!backward)
                                            return std::unexpected(std::move(backward.error()));
                                        upward = *backward;
                                    }
                                    if (upward)
                                        return std::unexpected(UniverseServerException(
                                            Star::format("UniverseServer: Custom world '{}' "
                                                         "contains upwards paths!\n",
                                                         id)));
                                    auto path =
                                        File::relative_to(directory,
                                                          Star::format("custom_{}.world", id));
                                    auto exists = File::is_regular_file(path);
                                    if (!exists)
                                        return std::unexpected(std::move(exists.error()));
                                    std::shared_ptr<WorldServer> world;
                                    if (*exists) {
                                        if (auto logged =
                                                mRoot.logger().info("UniverseServer: Loading "
                                                                    "custom world '{}'",
                                                                    id);
                                            !logged)
                                            return std::unexpected(std::move(logged.error()));
                                        auto file = File::open(path, IOMode::ReadWrite);
                                        if (!file)
                                            return std::unexpected(std::move(file.error()));
                                        auto loaded =
                                            WorldServer::create(mRoot, std::move(*file),
                                                                std::cref(*mUniverseSettings));
                                        if (!loaded)
                                            return std::unexpected(std::move(loaded.error()));
                                        world = std::move(*loaded);
                                    } else if (worldTemplate) {
                                        if (auto logged =
                                                mRoot.logger().info("UniverseServer: Creating "
                                                                    "custom world '{}'",
                                                                    id);
                                            !logged)
                                            return std::unexpected(std::move(logged.error()));
                                        auto file =
                                            File::open(path, IOMode::ReadWrite | IOMode::Truncate);
                                        if (!file)
                                            return std::unexpected(std::move(file.error()));
                                        auto created =
                                            WorldServer::create(mRoot, *worldTemplate,
                                                                std::move(*file),
                                                                std::cref(*mUniverseSettings));
                                        if (!created)
                                            return std::unexpected(std::move(created.error()));
                                        world = std::move(*created);
                                    } else {
                                        return std::unexpected(UniverseServerException(
                                            Star::format("UniverseServer: Custom world '{}' does "
                                                         "not exist!\n",
                                                         id)));
                                    }
                                    world->set_universe_settings(mUniverseSettings);
                                    world->set_reference_clock(clock);
                                    if (auto lua = world->init_lua(universe); !lua)
                                        return std::unexpected(std::move(lua.error()));
                                    auto thread = WorldServerThread::create(world, id);
                                    if (!thread)
                                        return std::unexpected(std::move(thread.error()));
                                    (*thread)->set_pause(mPause);
                                    return universe.start_world_thread_(std::move(*thread), id);
                                }));
}

std::expected<std::optional<UniverseServer::WorldServerPromise>, StarException>
UniverseServer::client_custom_world_promise_(
    ClientCustomWorldId const& id, std::optional<std::shared_ptr<WorldTemplate>> worldTemplate) {
    auto binding = root_.content().pin();
    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto disallowJson = (*configuration)->get("disallowClientCustomWorlds");
    if (!disallowJson)
        return std::unexpected(std::move(disallowJson.error()));
    auto disallow = disallowJson->opt<bool>();
    if (!disallow)
        return std::unexpected(std::move(disallow.error()));
    if (disallow->value_or(false))
        return std::nullopt;
    auto clientId = get_client_for_uuid_(id.uuid);
    if (!clientId || disconnectingClients_.contains(*clientId))
        return std::nullopt;
    auto client = clients_.value(*clientId);
    if (client->net_rules().version() < 15) {
        if (auto logged = root_.logger().warn(
                "UniverseServer: Attempting to request custom world from old client!");
            !logged)
            return std::unexpected(std::move(logged.error()));
        return std::nullopt;
    }
    auto producer = [&universe = *this, id = id, worldTemplate = std::move(worldTemplate),
                     content = binding.snapshot(),
                     client](WorldServerPromise::Snapshot snapshot) mutable {
        return schedule<std::shared_ptr<
            WorldServerThread>>(*universe.worldLoads_,
                                [&universe, &root = universe.root_,
                                 &settings = universe.universeSettings_, &pause = universe.pause_,
                                 id = std::move(id), worldTemplate = std::move(worldTemplate),
                                 client = std::move(client), content = std::move(content),
                                 snapshot = std::move(snapshot)](std::stop_token)
                                    -> std::expected<std::shared_ptr<WorldServerThread>,
                                                     StarException> {
                                    auto binding = content.bind();
                                    std::shared_ptr<WorldServer> world;
                                    if (!snapshot->empty()) {
                                        if (auto logged =
                                                root.logger().info("UniverseServer: Loading client "
                                                                   "custom world '{}' for '{}'",
                                                                   id.name, id.uuid.hex());
                                            !logged)
                                            return std::unexpected(std::move(logged.error()));
                                        auto loaded = WorldServer::create(root, *snapshot,
                                                                          std::cref(*settings));
                                        if (!loaded)
                                            return std::unexpected(std::move(loaded.error()));
                                        world = std::move(*loaded);
                                    } else if (worldTemplate) {
                                        if (auto logged =
                                                root.logger()
                                                    .info("UniverseServer: Creating client custom "
                                                          "world '{}' for '{}'",
                                                          id.name, id.uuid.hex());
                                            !logged)
                                            return std::unexpected(std::move(logged.error()));
                                        auto file = File::ephemeral_file(root.random());
                                        if (!file)
                                            return std::unexpected(std::move(file.error()));
                                        auto created = WorldServer::create(root, *worldTemplate,
                                                                           std::move(*file),
                                                                           std::cref(*settings));
                                        if (!created)
                                            return std::unexpected(std::move(created.error()));
                                        world = std::move(*created);
                                    } else {
                                        return std::unexpected(UniverseServerException(
                                            Star::format("UniverseServer: Client custom world "
                                                         "'{}' for '{}' does not exist!\n",
                                                         id.name, id.uuid.hex())));
                                    }
                                    auto clock = std::make_shared<Clock>();
                                    auto epoch = world->get_property("customWorld.epoch");
                                    if (!epoch)
                                        return std::unexpected(std::move(epoch.error()));
                                    if (!epoch->can_convert(Json::Type::Float)) {
                                        if (auto set =
                                                world->set_property("customWorld.epoch",
                                                                    time::time_since_epoch());
                                            !set)
                                            return std::unexpected(std::move(set.error()));
                                    } else {
                                        auto time = epoch->as<double>();
                                        if (!time)
                                            return std::unexpected(std::move(time.error()));
                                        clock->set_time(time::time_since_epoch() - *time);
                                    }
                                    world->set_universe_settings(settings);
                                    world->set_reference_clock(clock);
                                    clock->start();
                                    if (auto lua = world->init_lua(universe); !lua)
                                        return std::unexpected(std::move(lua.error()));
                                    auto thread = WorldServerThread::create(world, id);
                                    if (!thread)
                                        return std::unexpected(std::move(thread.error()));
                                    (*thread)->set_pause(pause);
                                    auto initial = (*thread)->read_chunks();
                                    if (!initial)
                                        return std::unexpected(std::move(initial.error()));
                                    auto started =
                                        universe.start_world_thread_(std::move(*thread), id);
                                    if (!started)
                                        return std::unexpected(std::move(started.error()));
                                    if (auto activated =
                                            client->activate_custom_world(id.name,
                                                                          std::move(*initial),
                                                                          snapshot);
                                        !activated)
                                        return std::unexpected(std::move(activated.error()));
                                    return started;
                                });
    };
    auto source = client->custom_world_requested(id.name);
    if (!source)
        return std::unexpected(std::move(source.error()));
    if (std::holds_alternative<WorldServerPromise::Snapshot>(*source))
        return WorldServerPromise(
            producer(std::get<WorldServerPromise::Snapshot>(std::move(*source))));

    auto request = std::get<ServerClientContext::CustomWorldRequest>(std::move(*source));
    auto queued = [&]() -> std::expected<void, StarException> {
        if (auto logged =
                root_.logger().info("UniverseServer: Requesting client custom world '{}' for '{}'",
                                    id.name, id.uuid.hex());
            !logged)
            return std::unexpected(std::move(logged.error()));
        return connectionServer_->enqueue_packet(*clientId,
                                                 std::make_shared<ClientCustomWorldRequest>(
                                                     id.name));
    }();
    if (!queued) {
        auto failed = client->fail_world_request(id.name, request.id,
                                                 String(std::string_view(queued.error().what())));
        if (!failed)
            return std::unexpected(
                queued.error().with_related(failed.error(),
                                            "Settling failed world request failed"));
        return std::unexpected(std::move(queued.error()));
    }
    return WorldServerPromise(std::move(producer), std::move(request.promise));
}

std::expected<std::shared_ptr<WorldServerThread>, StarException>
UniverseServer::start_world_thread_(std::shared_ptr<WorldServerThread> thread,
                                    WorldId const& worldId) {
    if (auto started = thread->start(); !started)
        return std::unexpected(std::move(started.error()));
    thread->set_update_action([&universe = *this](WorldServerThread& thread, WorldServer&) {
        return universe.world_updated_(thread);
    });
    if (auto notified = notify_world_created_(worldId); !notified)
        return std::unexpected(std::move(notified.error()));
    return thread;
}

std::expected<void, StarException> UniverseServer::notify_world_created_(WorldId const& worldId) {
    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    std::shared_lock clientsLocker(clientsLock_);
    auto allJson = (*configuration)->get("notifyClientsOnWorldCreate");
    if (!allJson)
        return std::unexpected(std::move(allJson.error()));
    auto all = allJson->opt<bool>();
    if (!all)
        return std::unexpected(std::move(all.error()));
    bool notifyAll = all->value_or(false);
    bool notifyAdmins = false;
    if (!notifyAll) {
        auto adminsJson = (*configuration)->get("notifyAdminsOnWorldCreate");
        if (!adminsJson)
            return std::unexpected(std::move(adminsJson.error()));
        auto admins = adminsJson->opt<bool>();
        if (!admins)
            return std::unexpected(std::move(admins.error()));
        notifyAdmins = admins->value_or(false);
    }
    for (auto const& entry : clients_) {
        if (disconnectingClients_.contains(entry.first))
            continue;
        auto const& client = entry.second;
        if (client->net_rules().version() < 16)
            continue;
        bool own = false;
        if (std::holds_alternative<ClientShipWorldId>(worldId))
            own = std::get<ClientShipWorldId>(worldId) == client->player_uuid();
        else if (std::holds_alternative<ClientCustomWorldId>(worldId))
            own = std::get<ClientCustomWorldId>(worldId).uuid == client->player_uuid();
        if (notifyAll || (notifyAdmins && client->is_admin()) || own) {
            if (auto sent =
                    connectionServer_->send_packets(entry.first,
                                                    {std::make_shared<NotifyWorldLoad>(worldId)});
                !sent)
                return std::unexpected(std::move(sent.error()));
        }
    }
    return {};
}

std::expected<void, StarException>
UniverseServer::create_custom_world(CustomWorldId const& customWorld,
                                    std::shared_ptr<WorldTemplate> worldTemplate) {
    std::unique_lock locker(mainLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!worlds_.contains(customWorld)) {
        auto promise = custom_world_promise_(customWorld, std::move(worldTemplate));
        if (!promise)
            return std::unexpected(std::move(promise.error()));
        if (*promise) {
            if (auto added = worlds_.add(customWorld, std::move(*promise)); !added)
                return std::unexpected(std::move(added.error()));
        }
    }
    return {};
}

std::expected<std::shared_ptr<SystemWorldServerThread>, StarException>
UniverseServer::create_system_world_(Vec3I const& location) {
    auto binding = root_.content().pin();
    if (!systemWorlds_.contains(location)) {
        std::shared_ptr<SystemWorldServer> world;
        auto path =
            File::relative_to(storageDirectory_, Star::format("{}_{}_{}.system", location[0],
                                                              location[1], location[2]));
        auto exists = File::is_regular_file(path);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (*exists) {
            if (auto logged =
                    root_.logger().info("UniverseServer: Loading system world {} from disk storage",
                                        location);
                !logged)
                return std::unexpected(std::move(logged.error()));
            auto loaded =
                [&]() -> std::expected<std::shared_ptr<SystemWorldServer>, StarException> {
                auto database = binding.snapshot().get<VersioningDatabase>();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto versioned = VersionedJson::read_file(path);
                if (!versioned)
                    return std::unexpected(std::move(versioned.error()));
                auto store = (*database)->load_versioned_json(*versioned, "System");
                if (!store)
                    return std::unexpected(std::move(store.error()));
                return SystemWorldServer::create(root_, *store, universeClock_, celestialDatabase_);
            }();
            if (loaded)
                world = std::move(*loaded);
            else {
                if (auto logged =
                        root_.logger()
                            .error_exception(Star::format("UniverseServer: Failed to load system "
                                                          "{} from disk storage, re-creating",
                                                          location),
                                             ExceptionDiagnostic(loaded.error()));
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto renamed =
                        File::rename(path, Star::format("{}.{}.fail", path,
                                                        time::milliseconds_since_epoch()));
                    !renamed)
                    return std::unexpected(std::move(renamed.error()));
            }
        }
        if (!world) {
            if (auto logged =
                    root_.logger().info("UniverseServer: Creating new system world at location {}",
                                        location);
                !logged)
                return std::unexpected(std::move(logged.error()));
            auto created =
                SystemWorldServer::create(root_, location, universeClock_, celestialDatabase_);
            if (!created)
                return std::unexpected(std::move(created.error()));
            world = std::move(*created);
            if (auto persistent =
                    celestialDatabase_->mark_persistent(CelestialCoordinate(location));
                !persistent)
                return std::unexpected(std::move(persistent.error()));
        }
        auto thread = std::make_shared<SystemWorldServerThread>(location, world, path);
        thread->set_pause(pause_);
        thread->set_update_action([&universe = *this](SystemWorldServerThread& thread) {
            return universe.system_world_updated_(thread);
        });
        if (auto started = thread->start(); !started)
            return std::unexpected(std::move(started.error()));
        systemWorlds_.set(location, std::move(thread));
    }
    auto world = systemWorlds_.get(location);
    if (!world)
        return std::unexpected(std::move(world.error()));
    return world->get();
}

std::expected<bool, StarException>
UniverseServer::instance_world_stored_or_active_(InstanceWorldId const& worldId) const {
    auto world = worlds_.find(worldId);
    if (world != worlds_.end() && world->second)
        return true;
    {
        std::lock_guard indexLock(tempWorldIndexMutex_);
        if (tempWorldIndex_.contains(worldId))
            return true;
    }
    return File::is_regular_file(
        File::relative_to(storageDirectory_, Star::format("unique-{}.world", worldId.instance)));
}

std::expected<void, StarException> UniverseServer::world_died_with_error_(WorldId world) {
    if (disconnectedClientWorlds_.contains(world))
        return {};
    if (std::holds_alternative<ClientShipWorldId>(world)) {
        if (auto clientId = get_client_for_uuid_(std::get<ClientShipWorldId>(world))) {
            pendingDisconnections_.try_emplace(*clientId, "Client ship world has errored");
        }
    }
    return {};
}

std::expected<SkyParameters, StarException>
UniverseServer::celestial_sky_parameters_(CelestialCoordinate const& coordinate) const {
    auto valid = celestialDatabase_->coordinate_valid(coordinate);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    if (*valid)
        return SkyParameters::create(root_, coordinate, celestialDatabase_);
    return SkyParameters();
}

std::expected<void, StarException>
UniverseServer::start_lua_scripts_(ContentSnapshot const& content) {
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/universe_server.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto root = LuaRoot::create(root_);
    if (!root)
        return std::unexpected(std::move(root.error()));
    luaRoot_ = std::move(*root);
    auto pause = config->get<float>("luaGcPause");
    if (!pause)
        return std::unexpected(std::move(pause.error()));
    auto multiplier = config->get<float>("luaGcStepMultiplier");
    if (!multiplier)
        return std::unexpected(std::move(multiplier.error()));
    luaRoot_->tune_auto_garbage_collection(*pause, *multiplier);
    auto contexts = config->get<JsonObject>("scriptContexts");
    if (!contexts)
        return std::unexpected(std::move(contexts.error()));
    for (auto const& context : *contexts) {
        auto script = std::make_shared<ScriptComponent>(root_);
        if (auto set = script->set_lua_root(luaRoot_); !set)
            return std::unexpected(std::move(set.error()));
        auto universe = lua_bindings::make_universe_server_callbacks(root_, *this);
        if (!universe)
            return std::unexpected(std::move(universe.error()));
        auto celestial = lua_bindings::make_celestial_callbacks(root_, *this);
        if (!celestial)
            return std::unexpected(std::move(celestial.error()));
        if (auto added = script->add_callbacks("universe", *universe); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = script->add_callbacks("celestial", *celestial); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = script->add_thread_callbacks("universe", *universe); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = script->add_thread_callbacks("celestial", *celestial); !added)
            return std::unexpected(std::move(added.error()));
        auto scripts = json_decode<StringList>(context.second);
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        if (auto set = script->set_scripts(std::move(*scripts)); !set)
            return std::unexpected(std::move(set.error()));
        scriptContexts_.set(context.first, script);
        if (auto initialized = recover_lua_script_error(script->init()); !initialized)
            return std::unexpected(std::move(initialized.error()));
    }
    return {};
}

std::expected<void, StarException> UniverseServer::update_lua_() {
    if (scriptContexts_.empty())
        return {};
    std::lock_guard scripts(scriptLock_);
    for (auto&& context : scriptContexts_) {
        if (auto updated = recover_lua_script_error(context.second->update()); !updated)
            return std::unexpected(std::move(updated.error()));
    }
    return {};
}

std::expected<void, StarException> UniverseServer::stop_lua_() {
    std::lock_guard scripts(scriptLock_);
    chatHooks_.clear();
    chatHookGeneration_.reset();
    std::optional<StarException> error;
    for (auto&& context : scriptContexts_) {
        if (auto stopped = recover_lua_script_error(context.second->uninit()); !stopped) {
            if (error)
                *error = error->with_related(stopped.error(),
                                             "Additional universe Lua shutdown failure");
            else
                error = std::move(stopped.error());
        }
    }
    scriptContexts_.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> UniverseServer::pass_message(Universe::Message&& message) {
    std::unique_lock locker(messageLock_, std::defer_lock);
    lock_with_diagnostics(locker);
    universeMessages_.push_back(std::move(message));
    return {};
}

std::expected<RpcPromise<Json>, StarException>
UniverseServer::send_universe_message(ConnectionId const& connectionId, String const& message,
                                      JsonArray const& args) {
    if (connectionId == SERVER_CONNECTION_ID) {
        auto pair = RpcPromise<Json>::make_pair();
        if (auto passed = pass_message({message, args, pair.second}); !passed)
            return std::unexpected(std::move(passed.error()));
        return pair.first;
    } else {
        std::shared_lock clientsLocker(clientsLock_);
        if (auto client = clients_.value(connectionId);
            client && !disconnectingClients_.contains(connectionId)) {
            clientsLocker.unlock();
            if (client->net_rules().version() < 18) {
                return RpcPromise<Json>::make_failed("Client is not new enough");
            }
            auto pair = RpcPromise<Json>::make_pair();
            Uuid uuid(root_.random());
            std::unique_lock messageLocker(messageLock_, std::defer_lock);
            lock_with_diagnostics(messageLocker);
            universeMessageResponses_[uuid] = {connectionId, pair.second};
            messageLocker.unlock();
            if (auto sent =
                    connectionServer_->send_packets(connectionId,
                                                    {std::make_shared<UniverseMessage>(connectionId,
                                                                                       message,
                                                                                       args,
                                                                                       uuid)});
                !sent) {
                universeMessageResponses_.remove(uuid);
                return std::unexpected(std::move(sent.error()));
            }
            return pair.first;
        }
        return RpcPromise<Json>::make_failed("Client does not exist");
    }
}

MessageResponseResult UniverseServer::receive_message(String const& message, bool const& local,
                                                      JsonArray const& args) {
    auto binding = root_.content().pin();
    std::lock_guard scripts(scriptLock_);
    for (auto&& context : scriptContexts_) {
        auto response =
            recover_lua_script_error(context.second->handle_message(message, local, args));
        if (!response || *response)
            return response;
    }
    return std::nullopt;
}
}  // namespace Star
