import star.xx_hash;
import star.json;
import star.id_map;
import star.game_types;
import star.image;
import star.list;
import star.bi_map;
import star.math_common;
import star.format;
import star.color;
import star.string;
import star.data_stream;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.output_proxy;
import star.random;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.audio;
import star.map;
import star.set;
import star.rpc_promise;
import star.ordered_map;
import star.net_compatibility;
import std;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.a_star;
import star.lua;
import star.periodic_function;
import star.io_device;
import star.ref_ptr;
import star.listener;
import star.logging;

import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.item_descriptor;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.warping;
import star.world_geometry;
import star.wiring;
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
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.drawable;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.chat_action;
import star.mixer;
import star.entity_rendering;
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.world_client;
import star.world_client_thread;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.actor_movement_controller;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.scripted_entity;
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
import star.inventory_types;
import star.ai_types;
import star.radio_message_database;
import star.player;

import star.tick_rate_monitor;

import star.algorithm;
namespace Star {

std::expected<std::shared_ptr<WorldClientThread>, StarException>
WorldClientThread::create(Root& root, ClientSubWorldId subWorldId, UniverseClient& universe) {
    auto world = WorldClient::create(root, subWorldId, universe);
    if (!world)
        return std::unexpected(std::move(world.error()));
    return std::shared_ptr<WorldClientThread>(new WorldClientThread(subWorldId, std::move(*world)));
}

WorldClientThread::WorldClientThread(ClientSubWorldId subWorldId,
                                     std::shared_ptr<WorldClient> worldClient)
    : Thread(Star::format("WorldClientThread: {}", subWorldId)),
      worldClient_(std::move(worldClient)),
      subWorldId_(subWorldId),
      stopSource_(std::nostopstate),
      errorOccurred_(false),
      shouldExpire_(false) {}

WorldClientThread::~WorldClientThread() {
    if (auto stopped = stop(); !stopped)
        EmergencyLog::error("Error stopping client world thread during destruction: {}",
                            stopped.error().what());
    if (!is_joined())
        Star::fatal_error("Cannot destroy WorldClientThread while its native thread still borrows "
                          "world state",
                          false);
    if (auto closed = worldClient_->close(); !closed)
        EmergencyLog::error("Error closing client world during destruction: {}",
                            closed.error().what());
}

ClientSubWorldId WorldClientThread::sub_world_id() const {
    return subWorldId_;
}

std::expected<void, StarException> WorldClientThread::start() {
    if (!is_joined())
        return {};
    stopSource_ = std::stop_source();
    errorOccurred_ = false;
    auto started = Thread::start();
    if (!started)
        return std::unexpected(std::move(started.error()));
    return {};
}

std::expected<void, StarException> WorldClientThread::stop() {
    stopSource_.request_stop();
    auto joined = Thread::join();
    auto cleared = clear_messages();
    if (!joined) {
        if (!cleared)
            return std::unexpected(
                joined.error().with_related(cleared.error(),
                                            "Client world message drain also failed"));
        return std::unexpected(std::move(joined.error()));
    }
    if (!cleared)
        return std::unexpected(std::move(cleared.error()));
    return {};
}

void WorldClientThread::set_pause(std::shared_ptr<const std::atomic<bool>> pause) {
    pause_ = std::move(pause);
}

bool WorldClientThread::error_occurred() {
    return errorOccurred_;
}

bool WorldClientThread::should_expire() {
    return shouldExpire_;
}

void WorldClientThread::push_incoming_packets(List<std::shared_ptr<Packet>> packets) {
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    incomingPacketQueue_.append_range(std::move(packets));
}

List<std::shared_ptr<Packet>> WorldClientThread::pull_outgoing_packets() {
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    return std::exchange(outgoingPacketQueue_, {});
}

std::expected<void, StarException> WorldClientThread::execute_action(WorldClientAction action) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!action)
        return std::unexpected(StarException("Cannot execute an empty client world action"));
    return action(*this, *worldClient_);
}

void WorldClientThread::set_update_action(WorldClientAction updateAction) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    updateAction_ = std::move(updateAction);
}

void WorldClientThread::pass_message(Message&& message) {
    std::unique_lock locker(messageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    messages_.push_back(std::move(message));
}

std::expected<void, StarException> WorldClientThread::clear_messages() {
    List<Message> messages;
    {
        std::unique_lock locker(messageMutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        messages = std::move(messages_);
    }
    std::optional<StarException> error;
    for (auto& message : messages) {
        auto failed = message.promise.fail("Messages discarded");
        if (!failed && !error)
            error = std::move(failed.error());
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> WorldClientThread::run() {
    auto result = run_loop_(stopSource_.get_token());
    if (!result) {
        auto logged =
            worldClient_->root().logger().error_exception("WorldClientThread error",
                                                          ExceptionDiagnostic(result.error()));
        if (!logged)
            result = std::unexpected(
                result.error().with_related(logged.error(), "World error logging also failed"));
        errorOccurred_ = true;
    }
    auto cleared = clear_messages();
    if (!cleared) {
        auto logged =
            worldClient_->root().logger().error_exception("WorldClientThread message drain failed",
                                                          ExceptionDiagnostic(cleared.error()));
        if (!logged)
            cleared = std::unexpected(
                cleared.error().with_related(logged.error(),
                                             "World message drain logging also failed"));
        errorOccurred_ = true;
        if (result)
            return std::unexpected(std::move(cleared.error()));
    }
    return result;
}

std::expected<void, StarException> WorldClientThread::run_loop_(std::stop_token stopToken) {
    auto& root = worldClient_->root();
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto measureConfig = (*assets)->json("/client.config:subWorldUpdateMeasureWindow");
    if (!measureConfig)
        return std::unexpected(std::move(measureConfig.error()));
    auto updateMeasureWindow = measureConfig->to_double();
    if (!updateMeasureWindow)
        return std::unexpected(std::move(updateMeasureWindow.error()));

    double initialStep = root.timing().timeStep;
    if (!valid_tick_interval(initialStep) || !valid_tick_interval(*updateMeasureWindow))
        return std::unexpected(StarException("Invalid tick interval or measurement window"));
    TickRateApproacher tickApproacher(1.0 / initialStep, *updateMeasureWindow);
    while (!stopToken.stop_requested() && !errorOccurred_) {
        root.log_map().set(Star::format("client_{}_update", subWorldId_),
                           Star::format("{:4.2f}Hz", tickApproacher.rate()));
        auto updated = update_();
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        double currentStep = root.timing().timeStep;
        if (!valid_tick_interval(currentStep))
            return std::unexpected(StarException("Invalid tick interval or measurement window"));
        tickApproacher.set_target_rate(1.0 / currentStep);
        auto sampledRate = tickApproacher.tick();
        std::int64_t spareMilliseconds = std::floor(tickApproacher.spare_time(sampledRate) * 1000);
        if (spareMilliseconds > 0)
            Thread::sleep_precise(spareMilliseconds);
    }
    return {};
}

std::expected<void, StarException> WorldClientThread::update_() {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    auto incomingPackets = std::exchange(incomingPacketQueue_, {});
    queueLocker.unlock();
    auto incoming = worldClient_->handle_incoming_packets(std::move(incomingPackets));
    if (!incoming) {
        auto logged = worldClient_->root()
                          .logger()
                          .error_exception("WorldClientThread error handling incoming packets",
                                           ExceptionDiagnostic(incoming.error()));
        lock_with_diagnostics(queueLocker);
        outgoingPacketQueue_.push_back(
            std::make_shared<ClientSubWorldRequest>(subWorldId_, WorldId()));
        queueLocker.unlock();
        errorOccurred_ = true;
        if (!logged)
            return std::unexpected(
                incoming.error().with_related(logged.error(),
                                              "World packet error logging also failed"));
    }

    float dt = worldClient_->root().timing().timeStep * worldClient_->root().timing().timeScale;
    if (dt > 0.0f && (!pause_ || *pause_ == false)) {
        auto updated = worldClient_->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    if (worldClient_->in_world()) {
        List<Message> messages;
        {
            std::unique_lock messageLocker(messageMutex_, std::defer_lock);
            lock_with_diagnostics(messageLocker);
            messages = std::move(messages_);
        }
        auto settled =
            settle_world_message_batch(messages, [&](String const& message, JsonArray const& args) {
                return worldClient_->receive_message(SERVER_CONNECTION_ID, message, args);
            });
        if (!settled)
            return std::unexpected(std::move(settled.error()));
    }

    auto outgoingPackets = worldClient_->get_outgoing_packets();
    auto shouldDestroy = worldClient_->pull_requested_destroy();
    lock_with_diagnostics(queueLocker);
    outgoingPacketQueue_.push_back(
        std::make_shared<ClientSubWorldPackets>(subWorldId_, std::move(outgoingPackets)));
    if (shouldDestroy) {
        auto logged = worldClient_->root().logger().info("WorldClientThread requesting destroy");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        outgoingPacketQueue_.push_back(
            std::make_shared<ClientSubWorldRequest>(subWorldId_, WorldId()));
    }
    queueLocker.unlock();

    shouldExpire_ = worldClient_->should_expire();
    if (updateAction_)
        return updateAction_(*this, *worldClient_);
    return {};
}

}  // namespace Star
