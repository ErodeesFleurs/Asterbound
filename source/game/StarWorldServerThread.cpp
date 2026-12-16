import std;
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
import star.player;
import star.root;
import star.rpc_promise;
import star.set;
import star.simulation_runtime;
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
      worldServer_(std::move(server)),
      worldId_(std::move(worldId)),
      worldName_(std::move(worldName)),
      errorOccurred_(false),
      shouldExpire_(true) {
    worldServer_->set_world_id(worldName_);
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
    auto logged = worldServer_->services().logger.error_exception("WorldServerThread error",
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
    std::unique_lock locker(runtime_.control(), std::defer_lock);
    lock_with_diagnostics(locker);
    if (messageState_ == MessageState::Closed)
        return std::unexpected(StarException("Cannot start a closed world server"));
    if (!is_joined())
        return {};
    errorOccurred_ = false;
    auto started = runtime_.launch(*this, worldServer_->services().content);
    if (!started)
        return std::unexpected(std::move(started.error()));
    if (*started)
        messageState_ = MessageState::Accepting;
    return {};
}

std::expected<void, StarException> WorldServerThread::stop() {
    runtime_.request_stop(std::unique_lock(runtime_.control()));
    auto joined = Thread::join();
    if (!joined)
        return std::unexpected(std::move(joined.error()));
    return {};
}

std::expected<void, StarException> WorldServerThread::close() {
    auto drained = drain_messages_(MessageState::Closed);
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

    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto binding = worldServer_->services().content.pin();
    for (auto clientId : worldServer_->client_ids()) {
        auto removed = remove_client(clientId);
        if (!removed && !error)
            error = std::move(removed.error());
    }
    auto closed = worldServer_->close();
    if (!closed) {
        auto logged = record_error_(closed.error());
        if (!error)
            error = logged ? std::move(closed.error()) : std::move(logged.error());
        else if (!logged)
            *error = error->with_related(logged.error(), "World close logging also failed");
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void WorldServerThread::set_pause(std::shared_ptr<const std::atomic<bool>> pause) {
    runtime_.set_pause(std::move(pause));
}

bool WorldServerThread::server_error_occurred() {
    return errorOccurred_;
}

bool WorldServerThread::should_expire() {
    return shouldExpire_;
}

std::expected<bool, StarException>
WorldServerThread::spawn_target_valid(SpawnTarget const& spawnTarget) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto valid = worldServer_->spawn_target_valid(spawnTarget);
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
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto added =
        worldServer_->add_client(clientId, spawnTarget, isLocal, isAdmin, netRules, subWorldId);
    if (!added) {
        auto logged = record_error_(added.error());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return std::unexpected(std::move(added.error()));
    }
    if (*added)
        clients_.add(clientId);
    return *added;
}

namespace {

using PacketBatch = List<std::shared_ptr<Packet>>;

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
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto binding = worldServer_->services().content.pin();
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    auto incomingPackets = take_packet_batch(incomingPacketQueue_, clientId);
    std::optional<StarException> error;
    auto hasClient = worldServer_->has_client(clientId);
    if (hasClient) {
        clients_.add(clientId);
        if (removingClients_.add(clientId) && !incomingPackets.empty()) {
            auto handled = worldServer_->handle_incoming_packets(clientId, incomingPackets);
            if (!handled) {
                auto logged = record_error_(handled.error());
                error = logged ? std::move(handled.error()) : std::move(logged.error());
            }
            // Packet handlers can reenter the world and change client membership.
            hasClient = worldServer_->has_client(clientId);
        }
    }
    auto outgoingPackets = take_packet_batch(outgoingPacketQueue_, clientId);
    if (hasClient) {
        auto removed = worldServer_->remove_client(clientId);
        if (!removed) {
            auto logged = record_error_(removed.error());
            if (!error)
                error = logged ? std::move(removed.error()) : std::move(logged.error());
            else if (!logged)
                *error =
                    error->with_related(logged.error(), "World client removal logging also failed");
            hasClient = worldServer_->has_client(clientId);
        } else {
            append_packet_batch(outgoingPackets, std::move(*removed));
            hasClient = false;
        }
    }
    if (!hasClient) {
        clients_.remove(clientId);
        removingClients_.remove(clientId);
    }
    incomingPacketQueue_.remove(clientId);
    if (error) {
        outgoingPacketQueue_[clientId] = std::move(outgoingPackets);
        return std::unexpected(std::move(*error));
    }
    outgoingPacketQueue_.remove(clientId);
    return outgoingPackets;
}

List<ConnectionId> WorldServerThread::clients() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return clients_.values();
}

bool WorldServerThread::has_client(ConnectionId clientId) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return clients_.contains(clientId);
}

bool WorldServerThread::no_clients() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return clients_.empty();
}

ClientSubWorldId WorldServerThread::client_sub_world(ConnectionId clientId) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return worldServer_->client_sub_world(clientId);
}

List<ConnectionId> WorldServerThread::errored_clients() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    List<ConnectionId> missing;
    for (auto id : clients_) {
        if (!worldServer_->has_client(id))
            missing.push_back(id);
    }
    return missing;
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
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto player = worldServer_->client_player(clientId)) {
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
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return worldServer_->pull_new_planet_type();
}

std::expected<void, StarException> WorldServerThread::execute_action(WorldServerAction action) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!action)
        return std::unexpected(StarException("Cannot execute an empty server world action"));
    auto binding = worldServer_->services().content.pin();
    return action(*this, *worldServer_);
}

void WorldServerThread::set_update_action(WorldServerAction updateAction) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    updateAction_ = std::move(updateAction);
}

std::expected<void, StarException> WorldServerThread::pass_messages(List<Message> messages) {
    {
        std::unique_lock locker(runtime_.control(), std::defer_lock);
        lock_with_diagnostics(locker);
        if (messageState_ == MessageState::Accepting) {
            if (messages_.empty())
                messages_ = std::move(messages);
            else
                messages_.append_range(std::move(messages));
            return {};
        }
    }
    return fail_messages_(messages);
}

std::expected<void, StarException> WorldServerThread::unload_all(bool force) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto unloaded = worldServer_->unload_all(force);
    if (!unloaded) {
        auto logged = record_error_(unloaded.error());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return unloaded;
}

std::expected<WorldChunks, StarException> WorldServerThread::read_chunks() {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto chunks = worldServer_->read_chunks();
    if (!chunks) {
        auto logged = record_error_(chunks.error());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return chunks;
}

std::expected<void, StarException> WorldServerThread::drain_messages_(MessageState state) {
    List<Message> messages;
    {
        std::unique_lock locker(runtime_.control(), std::defer_lock);
        lock_with_diagnostics(locker);
        if (messageState_ != MessageState::Closed)
            messageState_ = state;
        messages = std::exchange(messages_, {});
    }
    return fail_messages_(messages);
}

std::expected<void, StarException> WorldServerThread::fail_messages_(List<Message>& messages) {
    std::optional<StarException> error;
    for (auto& message : messages) {
        auto failed = message.promise.fail("World server stopped");
        if (!failed && !error)
            error = std::move(failed.error());
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::optional<OwnerScheduler> WorldServerThread::simulation_scheduler() const {
    return runtime_.scheduler();
}

std::expected<void, StarException> WorldServerThread::run() {
    auto result = run_loop_();
    if (auto drained = drain_messages_(MessageState::Stopped); !drained) {
        if (result)
            result = std::move(drained);
        else
            result = std::unexpected(
                std::move(result.error())
                    .with_related(drained.error(), "World message drain also failed"));
    }
    if (!result) {
        if (auto logged = record_error_(result.error()); !logged)
            return std::unexpected(std::move(logged.error()));
    }
    return result;
}

std::expected<void, StarException> WorldServerThread::run_loop_() {
    auto const& services = worldServer_->services();
    auto startup = [&]() -> std::expected<std::pair<Json, Json>, StarException> {
        // Inherit the loader's generation only for initialization. Each
        // simulation tick below acquires its own lease, including after restart.
        auto content = runtime_.take_startup();
        auto binding = content->bind();
        auto assets = content->get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/universe_server.config");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto configuration = worldServer_->root().configuration();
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
    auto updateMeasureWindow = config.get_double("updateMeasureWindow");
    if (!updateMeasureWindow)
        return std::unexpected(std::move(updateMeasureWindow.error()));
    auto fidelityDecrementScore = config.get_double("fidelityDecrementScore");
    if (!fidelityDecrementScore)
        return std::unexpected(std::move(fidelityDecrementScore.error()));
    auto fidelityIncrementScore = config.get_double("fidelityIncrementScore");
    if (!fidelityIncrementScore)
        return std::unexpected(std::move(fidelityIncrementScore.error()));
    auto serverFidelityMode = fidelityConfig.to_string();
    if (!serverFidelityMode)
        return std::unexpected(std::move(serverFidelityMode.error()));
    auto automatic = serverFidelityMode->equals_ignore_case("automatic");
    if (!automatic)
        return std::unexpected(std::move(automatic.error()));
    if (!WORLD_SERVER_FIDELITY_NAMES)
        return std::unexpected(WORLD_SERVER_FIDELITY_NAMES.error());
    std::optional<WorldServerFidelity> lockedFidelity;
    if (!*automatic) {
        auto fidelity = WORLD_SERVER_FIDELITY_NAMES->get_left(*serverFidelityMode);
        if (!fidelity)
            return std::unexpected(std::move(fidelity.error()));
        lockedFidelity = fidelity->get();
    }
    auto storageIntervalConfig = config.get_double("worldStorageInterval");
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
    auto fidelityName = WORLD_SERVER_FIDELITY_NAMES->get_right(fidelity);
    if (!fidelityName)
        return std::unexpected(std::move(fidelityName.error()));

    auto update = [&]() -> std::expected<void, StarException> {
        if (!lockedFidelity && fidelity != automaticFidelity) {
            fidelity = automaticFidelity;
            fidelityName = WORLD_SERVER_FIDELITY_NAMES->get_right(fidelity);
            if (!fidelityName)
                return std::unexpected(std::move(fidelityName.error()));
        }
        services.logMap.set_value(fidelityKey, fidelityName->get());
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
    return runtime_.run_server(services, *rate, errorOccurred_, update, sync, adjustFidelity);
}

std::expected<void, StarException> WorldServerThread::update_(WorldServerFidelity fidelity) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto unerroredClientIds = worldServer_->client_ids();
    auto kept = unerroredClientIds.begin();
    for (auto current = unerroredClientIds.begin(); current != unerroredClientIds.end();
         ++current) {
        auto clientId = *current;
        // Take each batch just before handling it: earlier handlers can overlap
        // arrivals for clients that this tick has not reached yet.
        std::unique_lock queueLocker(queueMutex_, std::defer_lock);
        lock_with_diagnostics(queueLocker);
        auto incomingPackets = take_packet_batch(incomingPacketQueue_, clientId);
        queueLocker.unlock();
        auto handled = worldServer_->handle_incoming_packets(clientId, incomingPackets);
        if (!handled) {
            auto logged =
                worldServer_->services()
                    .logger.error_exception(Star::format("WorldServerThread error handling "
                                                         "incoming packets for client {}",
                                                         clientId),
                                            ExceptionDiagnostic(handled.error()));
            auto removed = worldServer_->remove_client(clientId);
            if (!removed)
                return std::unexpected(std::move(removed.error()));
            std::unique_lock outgoingLocker(queueMutex_, std::defer_lock);
            lock_with_diagnostics(outgoingLocker);
            append_packet_batch(outgoingPacketQueue_[clientId], std::move(*removed));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        if (kept != current)
            *kept = clientId;
        ++kept;
    }
    unerroredClientIds.erase(kept, unerroredClientIds.end());

    auto const& timing = worldServer_->services().timing;
    float dt = timing.server_time_step() * timing.time_scale();
    if (auto set = worldServer_->set_fidelity(fidelity); !set)
        return std::unexpected(std::move(set.error()));
    if (runtime_.should_advance(dt)) {
        auto updated = worldServer_->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    List<Message> messages;
    {
        std::unique_lock messageLocker(runtime_.control(), std::defer_lock);
        lock_with_diagnostics(messageLocker);
        messages = std::move(messages_);
    }
    auto settled =
        settle_world_message_batch(messages, [&](String const& message, JsonArray const& args) {
            return worldServer_->receive_message(SERVER_CONNECTION_ID, message, args);
        });
    if (!settled)
        return std::unexpected(std::move(settled.error()));
    for (auto clientId : unerroredClientIds) {
        auto outgoingPackets = worldServer_->get_outgoing_packets(clientId);
        if (!outgoingPackets)
            return std::unexpected(std::move(outgoingPackets.error()));
        if (outgoingPackets->empty())
            continue;
        std::unique_lock queueLocker(queueMutex_, std::defer_lock);
        lock_with_diagnostics(queueLocker);
        append_packet_batch(outgoingPacketQueue_[clientId], std::move(*outgoingPackets));
    }
    shouldExpire_ = worldServer_->should_expire();
    if (updateAction_)
        return updateAction_(*this, *worldServer_);
    return {};
}

std::expected<void, StarException> WorldServerThread::sync_() {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto logged =
        worldServer_->services().logger.debug("WorldServer: periodic sync to disk of world {}",
                                              worldName_);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return worldServer_->sync();
}

}  // namespace Star
