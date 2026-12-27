import std;
import star.algorithm;
import star.simulation_boundary;
import star.assets;
import star.bi_map;
import star.byte_array;
import star.celestial_coordinate;
import star.configuration;
import star.content_runtime;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.logging;
import star.map;
import star.message_types;
import star.net_compatibility;
import star.net_packets;
import star.owner_scheduler;
import star.performance;
import star.player;
import star.root;
import star.rpc_promise;
import star.set;
import star.simulation_runtime;
import star.simulation_graph;
import star.world_actor;
import star.string;
import star.thread;
import star.tick_rate_monitor;
import star.time;
import star.uuid;
import star.vector;
import star.warping;
import star.world;
import star.world_server;
import star.world_server_thread;
import star.world_services;

namespace Star {

std::expected<std::shared_ptr<WorldServerThread>, StarException>
WorldServerThread::create(std::shared_ptr<WorldServer> server, WorldId worldId) {
    if (!server)
        return std::unexpected(StarException("Cannot create a world thread without a server"));
    auto worldName = Star::print_world_id(worldId);
    if (!worldName)
        return std::unexpected(std::move(worldName.error()));
    return std::shared_ptr<WorldServerThread>(
        new WorldServerThread(std::move(server), std::move(worldId), std::move(*worldName)));
}

WorldServerThread::WorldServerThread(std::shared_ptr<WorldServer> server, WorldId worldId,
                                     String worldName)
    : Thread("WorldServerThread: " + worldName),
      actor_(std::move(server)),
      worldId_(std::move(worldId)),
      worldName_(std::move(worldName)),
      errorOccurred_(false) {
    auto turn = actor_.enter();
    turn.world().set_world_id(worldName_);
    published_.world = turn.world().snapshot();
    publish_(turn.world(), true, {});
}

WorldServerThread::~WorldServerThread() {
    if (auto closed = close(); !closed)
        EmergencyLog::error("Error stopping world thread during destruction: {}",
                            closed.error().what());
    if (!is_joined())
        Star::fatal_error("Cannot destroy WorldServerThread while its native thread still borrows "
                          "world state",
                          false);
}

std::expected<void, StarException>
WorldServerThread::record_error_(StarException const& error) const {
    errorOccurred_ = true;
    performance::Span diagnostic(performance::Metric::WorldDiagnostic);
    auto logged = actor_.services().logger.error_exception("WorldServerThread error",
                                                           ExceptionDiagnostic(error));
    if (!logged)
        return std::unexpected(
            error.with_related(logged.error(), "World error logging also failed"));
    return {};
}

WorldId WorldServerThread::world_id() const {
    return worldId_;
}

std::expected<void, StarException> WorldServerThread::start() {
    // Publish acceptance with launch, before the worker can extract or seal the queue.
    std::unique_lock locker(actor_.runtime().control(), std::defer_lock);
    lock_with_diagnostics(locker);
    if (is_joined())
        errorOccurred_ = false;
    return actor_.start(*this);
}

std::expected<void, StarException> WorldServerThread::stop() {
    actor_.runtime().request_stop(std::unique_lock(actor_.runtime().control()));
    auto joined = Thread::join();
    if (!joined)
        return std::unexpected(std::move(joined.error()));
    return {};
}

std::expected<void, StarException> WorldServerThread::close() {
    auto drained = actor_.retire(true);
    auto stopped = stop();
    bool const joined = is_joined();
    std::optional<StarException> error;
    if (!stopped)
        error = std::move(stopped.error());
    else if (!joined)
        error = StarException("WorldServerThread native thread remains unjoined after stop");
    if (!drained) {
        if (error)
            *error =
                std::move(*error).with_related(drained.error(), "World message drain also failed");
        else
            error = std::move(drained.error());
    }
    if (!joined)
        return std::unexpected(std::move(*error));

    auto turn = actor_.enter();
    auto binding = actor_.services().content.pin();
    for (auto clientId : turn.world().client_ids()) {
        auto removed = remove_client(clientId);
        if (!removed) {
            if (error)
                *error = error->with_related(removed.error(), "World client removal also failed");
            else
                error = std::move(removed.error());
        }
    }
    auto closed = turn.world().close();
    if (!closed) {
        auto logged = record_error_(closed.error());
        auto failure = logged ? std::move(closed.error()) : std::move(logged.error());
        if (error)
            *error = error->with_related(failure, "World close also failed");
        else
            error = std::move(failure);
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void WorldServerThread::set_pause(std::shared_ptr<const std::atomic<bool>> pause) {
    auto turn = actor_.enter();
    actor_.runtime().set_pause(std::move(pause));
}

bool WorldServerThread::server_error_occurred() {
    return errorOccurred_;
}

WorldServerThread::Snapshot WorldServerThread::snapshot() const {
    std::lock_guard lock(snapshotMutex_);
    return published_;
}

void WorldServerThread::publish_(WorldServer const& world, bool registrationChanged,
                                 std::optional<bool> tickExpiry) {
    std::shared_ptr<Roster> roster;
    if (registrationChanged || membershipRevision_ != world.membership_revision()) {
        roster = std::make_shared<Roster>();
        roster->registered = clients_.values();
        for (auto id : roster->registered) {
            bool const attached = world.has_client(id);
            if (!attached)
                roster->detached.push_back(id);
            // Detachment removes the replication row, not the route awaiting its final drain.
            if (id >= MIN_CLIENT_SUB_WORLD_CONNECTION_ID)
                roster->subWorlds[id] = attached ? world.client_sub_world(id)
                                                 : published_.roster->subWorlds.value(id);
        }
        membershipRevision_ = world.membership_revision();
    }
    if (!roster && !tickExpiry)
        return;

    // Registration may outlive a failed client or omit an attached subworld.
    bool live = roster && world.has_clients();
    // A failed turn can commit a disconnect, but never advances the published clock.
    auto state = tickExpiry ? world.snapshot() : WorldSnapshot{};
    std::shared_ptr<Roster const> retired;
    {
        std::lock_guard lock(snapshotMutex_);
        if (roster) {
            hasLiveClients_ = live;
            retired = std::exchange(published_.roster, std::move(roster));
        }
        if (tickExpiry) {
            published_.world = state;
            published_.shouldExpire = *tickExpiry;
        }
        ++published_.publication;
    }
}

std::expected<bool, StarException>
WorldServerThread::spawn_target_valid(SpawnTarget const& spawnTarget) {
    auto turn = actor_.enter();
    auto valid = turn.world().spawn_target_valid(spawnTarget);
    if (!valid) {
        auto logged = record_error_(valid.error());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return valid;
}

std::expected<bool, StarException> WorldServerThread::add_client(ConnectionId clientId,
                                                                 SpawnTarget const& spawnTarget,
                                                                 bool isLocal, bool isAdmin,
                                                                 NetCompatibilityRules netRules,
                                                                 ClientSubWorldId subWorldId) {
    auto turn = actor_.enter();
    auto added =
        turn.world().add_client(clientId, spawnTarget, isLocal, isAdmin, netRules, subWorldId);
    if (!added) {
        publish_(turn.world(), false, {});
        auto logged = record_error_(added.error());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return std::unexpected(std::move(added.error()));
    }
    bool const changed = *added && clients_.add(clientId);
    publish_(turn.world(), changed, {});
    if (changed)
        actor_.runtime().signal_activity();
    return *added;
}

namespace {

using PacketBatch = List<std::shared_ptr<Packet>>;

enum class PacketOutcome { Accepted, Disconnect };

std::expected<PacketOutcome, StarException>
handle_client_packets(WorldServer& world, Logger& logger, ConnectionId clientId,
                      PacketBatch const& packets, bool departing) {
    if (packets.empty())
        return PacketOutcome::Accepted;
    using Failure = WorldServer::PacketFailure;
    auto failure = Failure::Unknown;
    auto handled = world.handle_incoming_packets(clientId, packets, failure);
    if (handled)
        return PacketOutcome::Accepted;

    // Preserve the existing live-session boundary for unclassified requests.
    // A final drain may discard only a failure attributed to that peer.
    auto& error = handled.error();
    if (failure == Failure::World || (departing && failure != Failure::Peer) ||
        error.has_related_error())
        return std::unexpected(std::move(error));
    auto operation = Star::format("WorldServerThread error handling incoming packets for client {}",
                                  clientId);
    auto level = failure == Failure::Peer ? LogLevel::Warn : LogLevel::Error;
    auto logged = logger.log_exception(level, operation, ExceptionDiagnostic(error));
    if (!logged)
        return std::unexpected(error.with_related(logged.error(), "Packet error logging failed"));
    return PacketOutcome::Disconnect;
}

PacketBatch take_packet_batch(Map<ConnectionId, PacketBatch>& queues, ConnectionId clientId) {
    if (auto queued = queues.find_ref(clientId))
        return std::exchange(queued->get(), {});
    return {};
}

void append_packet_batch(PacketBatch& queue, PacketBatch&& batch) {
    if (queue.empty())
        queue = std::move(batch);
    else
        queue.append_range(std::move(batch));
}

}  // namespace

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServerThread::remove_client(ConnectionId clientId) {
    auto turn = actor_.enter();
    auto binding = actor_.services().content.pin();
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    auto incomingPackets = take_packet_batch(incomingPacketQueue_, clientId);
    // The actor turn fences the publisher. Network workers must still be able to
    // post other clients' packets while a final handler or removal hook runs.
    queueLocker.unlock();
    std::optional<StarException> error;
    bool registered = clients_.contains(clientId);
    auto hasClient = turn.world().has_client(clientId);
    if (hasClient) {
        clients_.add(clientId);
        if (removingClients_.add(clientId) && !incomingPackets.empty()) {
            auto handled = handle_client_packets(turn.world(), actor_.services().logger, clientId,
                                                 incomingPackets, true);
            if (!handled)
                error = std::move(handled.error());
            // Packet handlers can reenter the world and change client membership.
            hasClient = turn.world().has_client(clientId);
        }
    }
    PacketBatch finalPackets;
    if (hasClient) {
        auto removed = turn.world().remove_client(clientId);
        if (!removed) {
            if (error)
                *error = error->with_related(removed.error(), "World client removal also failed");
            else
                error = std::move(removed.error());
            hasClient = turn.world().has_client(clientId);
        } else {
            finalPackets = std::move(*removed);
            hasClient = false;
        }
    }
    if (!hasClient) {
        clients_.remove(clientId);
        removingClients_.remove(clientId);
    }
    publish_(turn.world(), registered != clients_.contains(clientId), {});
    lock_with_diagnostics(queueLocker);
    incomingPacketQueue_.remove(clientId);
    if (error) {
        if (!finalPackets.empty())
            append_packet_batch(outgoingPacketQueue_[clientId], std::move(finalPackets));
        queueLocker.unlock();
        auto logged = record_error_(*error);
        return std::unexpected(logged ? std::move(*error) : std::move(logged.error()));
    }
    auto outgoingPackets = take_packet_batch(outgoingPacketQueue_, clientId);
    outgoingPacketQueue_.remove(clientId);
    queueLocker.unlock();
    append_packet_batch(outgoingPackets, std::move(finalPackets));
    return outgoingPackets;
}

bool WorldServerThread::has_client(ConnectionId clientId) const {
    auto turn = actor_.enter();
    return clients_.contains(clientId);
}

void WorldServerThread::push_incoming_packet(ConnectionId clientId,
                                             std::shared_ptr<Packet> packet) {
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    incomingPacketQueue_[clientId].push_back(std::move(packet));
}

void WorldServerThread::push_incoming_packets(ConnectionId clientId,
                                              List<std::shared_ptr<Packet>> packets) {
    if (packets.empty())
        return;
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    append_packet_batch(incomingPacketQueue_[clientId], std::move(packets));
}

List<std::shared_ptr<Packet>> WorldServerThread::pull_outgoing_packets(ConnectionId clientId) {
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    return take_packet_batch(outgoingPacketQueue_, clientId);
}

std::expected<std::optional<Vec2F>, StarException>
WorldServerThread::player_revive_position(ConnectionId clientId) const {
    auto turn = actor_.enter();
    if (auto player = turn.world().client_player(clientId)) {
        auto feetOffset = player->feet_offset();
        if (!feetOffset) {
            auto logged = record_error_(feetOffset.error());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return std::unexpected(std::move(feetOffset.error()));
        }
        return std::optional<Vec2F>(player->position() + *feetOffset);
    }
    return std::optional<Vec2F>{};
}

std::expected<std::optional<std::pair<String, String>>, StarException>
WorldServerThread::pull_new_planet_type() {
    auto turn = actor_.enter();
    return turn.world().pull_new_planet_type();
}

std::expected<void, StarException> WorldServerThread::execute_action(WorldServerAction action) {
    auto turn = actor_.enter();
    if (!action)
        return std::unexpected(StarException("Cannot execute an empty server world action"));
    auto binding = actor_.services().content.pin();
    auto result = action(*this, turn.world());
    publish_(turn.world(), false, {});
    return result;
}

void WorldServerThread::set_update_action(WorldServerAction updateAction) {
    auto turn = actor_.enter();
    updateAction_ = std::move(updateAction);
}

std::expected<void, StarException>
WorldServerThread::pass_messages(List<WorldRequest<WorldServer>> messages) {
    auto posted = actor_.post(std::move(messages));
    if (posted)
        actor_.runtime().signal_activity();
    return posted;
}

std::expected<void, StarException> WorldServerThread::unload_all(bool force) {
    auto turn = actor_.enter();
    auto unloaded = turn.world().unload_all(force);
    if (!unloaded) {
        auto logged = record_error_(unloaded.error());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return unloaded;
}

std::expected<WorldChunks, StarException> WorldServerThread::read_chunks() {
    auto turn = actor_.enter();
    auto chunks = turn.world().read_chunks();
    if (!chunks) {
        auto logged = record_error_(chunks.error());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return chunks;
}

std::optional<OwnerScheduler> WorldServerThread::simulation_scheduler() const {
    return actor_.runtime().scheduler();
}

std::expected<void, StarException> WorldServerThread::run() {
    auto result = run_loop_();
    {
        performance::Span drain(performance::Metric::WorldDrain);
        if (auto drained = actor_.retire(false); !drained) {
            if (result)
                result = std::move(drained);
            else
                result = std::unexpected(
                    std::move(result.error())
                        .with_related(drained.error(), "World message drain also failed"));
        }
    }
    if (!result) {
        if (auto logged = record_error_(result.error()); !logged)
            return std::unexpected(std::move(logged.error()));
    }
    return result;
}

std::expected<void, StarException> WorldServerThread::run_loop_() {
    auto const& services = actor_.services();
    auto startup = [&]() -> std::expected<std::pair<Json, Json>, StarException> {
        // Inherit the loader's generation only for initialization. Each
        // simulation tick below acquires its own lease, including after restart.
        auto content = actor_.runtime().take_startup();
        auto binding = content->bind();
        auto assets = content->get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/universe_server.config");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto turn = actor_.enter();
        auto configuration = turn.world().root().configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        auto fidelity = (*configuration)->get("serverFidelity");
        if (!fidelity)
            return std::unexpected(std::move(fidelity.error()));
        return std::pair(std::move(*config), std::move(*fidelity));
    }();
    if (!startup)
        return std::unexpected(std::move(startup.error()));
    auto const& [config, fidelityConfig] = *startup;
    auto updateMeasureWindow = config.get<double>("updateMeasureWindow");
    if (!updateMeasureWindow)
        return std::unexpected(std::move(updateMeasureWindow.error()));
    auto fidelityDecrementScore = config.get<double>("fidelityDecrementScore");
    if (!fidelityDecrementScore)
        return std::unexpected(std::move(fidelityDecrementScore.error()));
    auto fidelityIncrementScore = config.get<double>("fidelityIncrementScore");
    if (!fidelityIncrementScore)
        return std::unexpected(std::move(fidelityIncrementScore.error()));
    auto serverFidelityMode = fidelityConfig.as<String>();
    if (!serverFidelityMode)
        return std::unexpected(std::move(serverFidelityMode.error()));
    auto automatic = serverFidelityMode->equals_ignore_case("automatic");
    if (!automatic)
        return std::unexpected(std::move(automatic.error()));
    std::optional<WorldServerFidelity> lockedFidelity;
    if (!*automatic) {
        auto fidelity = enum_value<WORLD_SERVER_FIDELITY_NAMES>(*serverFidelityMode);
        if (!fidelity)
            return std::unexpected(std::move(fidelity.error()));
        lockedFidelity = *fidelity;
    }
    auto storageIntervalConfig = config.get<double>("worldStorageInterval");
    if (!storageIntervalConfig)
        return std::unexpected(std::move(storageIntervalConfig.error()));
    double storageInterval = *storageIntervalConfig / 1000.0;
    Timer storageTimer = Timer::with_time(storageInterval);
    auto rate = SimulationRuntime::pacing(services.timing.server_time_step(), *updateMeasureWindow);
    if (!rate)
        return std::unexpected(std::move(rate.error()));
    double fidelityScore = 0.0;
    WorldServerFidelity automaticFidelity = WorldServerFidelity::Medium;
    auto const fidelityKey = Star::format("server_{}_fidelity", worldName_);
    auto const rateKey = Star::format("server_{}_update", worldName_);
    auto fidelity = lockedFidelity.value_or(automaticFidelity);
    auto fidelityName = enum_name<WORLD_SERVER_FIDELITY_NAMES>(fidelity);
    if (!fidelityName)
        return std::unexpected(std::move(fidelityName.error()));

    auto update = [&]() -> std::expected<void, StarException> {
        if (!lockedFidelity && fidelity != automaticFidelity) {
            fidelity = automaticFidelity;
            fidelityName = enum_name<WORLD_SERVER_FIDELITY_NAMES>(fidelity);
            if (!fidelityName)
                return std::unexpected(std::move(fidelityName.error()));
        }
        services.logMap.set_value(fidelityKey, *fidelityName);
        services.logMap.set_value(rateKey, Star::format("{:4.2f}Hz", rate->rate()));
        return update_(fidelity);
    };
    auto sync = [&]() -> std::expected<void, StarException> {
        if (storageTimer.time_up()) {
            if (auto synced = sync_(); !synced)
                return synced;
            storageTimer.restart(storageInterval);
        }
        return {};
    };
    auto adjustFidelity = [&](double spareTime) {
        fidelityScore += spareTime;
        if (fidelityScore <= *fidelityDecrementScore) {
            if (automaticFidelity > WorldServerFidelity::Minimum)
                automaticFidelity =
                    static_cast<WorldServerFidelity>(static_cast<int>(automaticFidelity) - 1);
            fidelityScore = 0.0;
        }
        if (fidelityScore >= *fidelityIncrementScore) {
            if (automaticFidelity < WorldServerFidelity::High)
                automaticFidelity =
                    static_cast<WorldServerFidelity>(static_cast<int>(automaticFidelity) + 1);
            fidelityScore = 0.0;
        }
    };
    auto activity = [&] {
        std::lock_guard lock(snapshotMutex_);
        return std::pair{hasLiveClients_, published_.shouldExpire};
    };
    return actor_.runtime().run_server(services, *rate, errorOccurred_, update, sync,
                                       adjustFidelity, activity);
}

std::expected<void, StarException> WorldServerThread::update_(WorldServerFidelity fidelity) {
    auto turn = actor_.enter();
    // A packet failure can detach a session even when the tick itself fails.
    auto reconcile = make_scope_exit([&] { publish_(turn.world(), false, {}); });
    auto const revision = turn.world().membership_revision();
    auto const clientIds = turn.world().client_ids();
    auto stillAttached = [&](ConnectionId id) {
        return revision == turn.world().membership_revision() || turn.world().has_client(id);
    };
    for (auto clientId : clientIds) {
        if (!stillAttached(clientId))
            continue;
        // Take each batch just before handling it: earlier handlers can overlap
        // arrivals for clients that this tick has not reached yet.
        std::unique_lock queueLocker(queueMutex_, std::defer_lock);
        lock_with_diagnostics(queueLocker);
        auto incomingPackets = take_packet_batch(incomingPacketQueue_, clientId);
        queueLocker.unlock();
        auto handled = handle_client_packets(turn.world(), actor_.services().logger, clientId,
                                             incomingPackets, false);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
        if (*handled == PacketOutcome::Disconnect && stillAttached(clientId)) {
            // Don't run any later input on a retry if a removal hook fails.
            removingClients_.add(clientId);
            auto removed = turn.world().remove_client(clientId);
            if (!removed)
                return std::unexpected(std::move(removed.error()));
            removingClients_.remove(clientId);
            lock_with_diagnostics(queueLocker);
            incomingPacketQueue_.remove(clientId);
            append_packet_batch(outgoingPacketQueue_[clientId], std::move(*removed));
        }
    }

    auto const& timing = actor_.services().timing;
    auto tick = SimulationClock::server(timing);
    if (auto set = turn.world().set_fidelity(fidelity); !set)
        return std::unexpected(std::move(set.error()));
    if (actor_.runtime().should_advance(tick)) {
        auto updated = turn.world().update(tick.delta);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    auto settled = turn.dispatch([&](String const& message, JsonArray const& args) {
        return turn.world().receive_message(SERVER_CONNECTION_ID, message, args);
    });
    if (!settled)
        return std::unexpected(std::move(settled.error()));
    for (auto clientId : clientIds) {
        if (!stillAttached(clientId))
            continue;
        auto outgoingPackets = turn.world().get_outgoing_packets(clientId);
        if (!outgoingPackets)
            return std::unexpected(std::move(outgoingPackets.error()));
        if (outgoingPackets->empty())
            continue;
        std::unique_lock queueLocker(queueMutex_, std::defer_lock);
        lock_with_diagnostics(queueLocker);
        append_packet_batch(outgoingPacketQueue_[clientId], std::move(*outgoingPackets));
    }
    publish_(turn.world(), false, turn.world().should_expire());
    if (updateAction_)
        return updateAction_(*this, turn.world());
    return {};
}

std::expected<void, StarException> WorldServerThread::sync_() {
    auto turn = actor_.enter();
    auto logged = actor_.services().logger.debug("WorldServer: periodic sync to disk of world {}",
                                                 worldName_);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return turn.world().request_save();
}

}  // namespace Star
