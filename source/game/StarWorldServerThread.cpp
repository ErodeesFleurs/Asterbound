#include <stdio.h>

import star.json;
import star.xx_hash;
import star.id_map;
import star.list;
import star.bi_map;
import star.casting;
import star.image;
import star.color;
import star.vector;
import star.game_types;
import star.math_common;
import star.time;
import star.format;
import star.string;
import star.data_stream;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.random;
import star.weighted_pool;
import star.strong_typedef;
import star.set;
import star.worker_pool;
import star.owner_scheduler;

import std;
import star.sector_array_2d;
import star.ordered_map;
import star.net_compatibility;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.map;
import star.rpc_promise;
import star.a_star;
import star.lua;
import star.periodic_function;
import star.audio;
import star.io_device;
import star.ref_ptr;
import star.listener;
import star.logging;
import star.output_proxy;

import star.lua_root;
import star.tile_sector_array;
import star.collision_block;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.liquid_types;
import star.tile_damage;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.warping;
import star.wiring;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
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
import star.world_server_thread;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.humanoid;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.lounging_entities;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.npc_database;
import star.effect_emitter;
import star.npc;
import star.asset_source;
import star.assets;

import star.configuration;
import star.root;
import star.content_runtime;
import star.inventory_types;
import star.ai_types;
import star.entity_rendering;
import star.radio_message_database;
import star.player;

import star.tick_rate_monitor;

import star.algorithm;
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
      stopSource_(std::nostopstate),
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
    auto logged = worldServer_->root().logger().error_exception("WorldServerThread error",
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
    std::unique_lock locker(messageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (messageState_ == MessageState::Closed)
        return std::unexpected(StarException("Cannot start a closed world server"));
    if (!is_joined())
        return {};
    stopSource_ = std::stop_source();
    errorOccurred_ = false;
    startupContent_ = worldServer_->root().content().capture();
    auto started = Thread::start();
    if (!started) {
        startupContent_.reset();
        return std::unexpected(std::move(started.error()));
    }
    if (*started)
        messageState_ = MessageState::Accepting;
    return {};
}

std::expected<void, StarException> WorldServerThread::stop() {
    std::unique_lock lock(messageMutex_);
    bool const requested = stopSource_.request_stop();
    lock.unlock();
    if (requested)
        stopWake_.notify_one();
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
    auto binding = worldServer_->root().content().pin();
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
    pause_ = std::move(pause);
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
    auto binding = worldServer_->root().content().pin();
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
    auto binding = worldServer_->root().content().pin();
    return action(*this, *worldServer_);
}

void WorldServerThread::set_update_action(WorldServerAction updateAction) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    updateAction_ = std::move(updateAction);
}

std::expected<void, StarException> WorldServerThread::pass_messages(List<Message> messages) {
    {
        std::unique_lock locker(messageMutex_, std::defer_lock);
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
        std::unique_lock locker(messageMutex_, std::defer_lock);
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
    std::lock_guard lock(messageMutex_);
    return simulation_;
}

std::expected<void, StarException> WorldServerThread::run() {
    auto result = run_loop_(stopSource_.get_token());
    {
        std::lock_guard lock(messageMutex_);
        simulation_.reset();
    }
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

std::expected<void, StarException> WorldServerThread::run_loop_(std::stop_token stopToken) {
    auto& root = worldServer_->root();
    auto startup = [&]() -> std::expected<std::pair<Json, Json>, StarException> {
        // Inherit the loader's generation only for initialization. Each
        // simulation tick below acquires its own lease, including after restart.
        auto content = std::exchange(startupContent_, {});
        auto binding = content->bind();
        auto assets = content->get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/universe_server.config");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto configuration = root.configuration();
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
    double initialStep = root.timing().server_time_step();
    if (!valid_tick_interval(initialStep) || !valid_tick_interval(*updateMeasureWindow))
        return std::unexpected(StarException("Invalid tick interval or measurement window"));
    TickRateApproacher tickApproacher(1.0 / initialStep, *updateMeasureWindow);
    double fidelityScore = 0.0;
    WorldServerFidelity automaticFidelity = WorldServerFidelity::Medium;
    auto& logMap = root.log_map();
    auto const fidelityKey = Star::format("server_{}_fidelity", worldName_);
    auto const rateKey = Star::format("server_{}_update", worldName_);
    auto fidelity = lockedFidelity.value_or(automaticFidelity);
    auto fidelityName = WORLD_SERVER_FIDELITY_NAMES->get_right(fidelity);
    if (!fidelityName)
        return std::unexpected(std::move(fidelityName.error()));
    OwnerQueue simulation(OwnerDomain::Simulation);
    {
        std::lock_guard lock(messageMutex_);
        simulation_ = simulation.scheduler();
    }
    while (!stopToken.stop_requested() && !errorOccurred_) {
        double spareTime;
        {
            auto binding = root.content().pin();
            // Pump one batch outside world and message locks at the tick boundary.
            if (auto drained = simulation.drain(); !drained)
                return drained;
            if (!lockedFidelity && fidelity != automaticFidelity) {
                fidelity = automaticFidelity;
                fidelityName = WORLD_SERVER_FIDELITY_NAMES->get_right(fidelity);
                if (!fidelityName)
                    return std::unexpected(std::move(fidelityName.error()));
            }
            logMap.set_value(fidelityKey, fidelityName->get());
            logMap.set_value(rateKey, Star::format("{:4.2f}Hz", tickApproacher.rate()));
            auto updated = update_(fidelity);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            double currentStep = root.timing().server_time_step();
            if (!valid_tick_interval(currentStep))
                return std::unexpected(
                    StarException("Invalid tick interval or measurement window"));
            tickApproacher.set_target_rate(1.0 / currentStep);
            tickApproacher.tick();
            if (storageTimer.time_up()) {
                auto synced = sync_();
                if (!synced)
                    return std::unexpected(std::move(synced.error()));
                storageTimer.restart(storageInterval);
            }
            spareTime = tickApproacher.spare_time();
        }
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
        auto const spareMs = std::floor(spareTime * 1000);
        if (spareMs >= 1) {
            using Clock = std::chrono::steady_clock;
            auto const now = Clock::now();
            auto const horizon = std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::time_point::max() - now);
            auto const deadline =
                spareMs >= static_cast<double>(horizon.count())
                    ? Clock::time_point::max()
                    : now + std::chrono::milliseconds(static_cast<std::int64_t>(spareMs));
            std::unique_lock lock(messageMutex_);
            if (stopWake_.wait_until(lock, deadline, [&] { return stopToken.stop_requested(); }))
                break;
        }
    }
    return {};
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
            auto logged = worldServer_->root()
                              .logger()
                              .error_exception(Star::format("WorldServerThread error handling "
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

    auto const& timing = worldServer_->root().timing();
    float dt = timing.server_time_step() * timing.time_scale();
    if (auto set = worldServer_->set_fidelity(fidelity); !set)
        return std::unexpected(std::move(set.error()));
    if (dt > 0.0f && (!pause_ || *pause_ == false)) {
        auto updated = worldServer_->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    List<Message> messages;
    {
        std::unique_lock messageLocker(messageMutex_, std::defer_lock);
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
        worldServer_->root().logger().debug("WorldServer: periodic sync to disk of world {}",
                                            worldName_);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return worldServer_->sync();
}

}  // namespace Star
