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
import star.content_runtime;
import star.inventory_types;
import star.ai_types;
import star.radio_message_database;
import star.player;

import star.tick_rate_monitor;

import star.algorithm;
import star.message_types;
namespace Star {

std::expected<std::shared_ptr<WorldClientThread>, StarException>
WorldClientThread::create(Root& root, ClientSubWorldId subWorldId, UniverseClient& universe,
                          std::shared_ptr<std::atomic<bool> const> pause) {
    auto world = WorldClient::create(root, subWorldId, universe);
    if (!world)
        return std::unexpected(std::move(world.error()));
    return std::shared_ptr<WorldClientThread>(
        new WorldClientThread(subWorldId, std::move(*world), std::move(pause)));
}

WorldClientThread::WorldClientThread(ClientSubWorldId subWorldId,
                                     std::shared_ptr<WorldClient> worldClient,
                                     std::shared_ptr<std::atomic<bool> const> pause)
    : Thread(Star::format("WorldClientThread: {}", subWorldId)),
      worldClient_(std::move(worldClient)),
      subWorldId_(subWorldId),
      pause_(std::move(pause)) {}

WorldClientThread::~WorldClientThread() {
    if (auto closed = close(); !closed)
        EmergencyLog::error("Error closing client world thread during destruction: {}",
                            closed.error().what());
    if (!is_joined())
        Star::fatal_error("Cannot destroy WorldClientThread while its native thread still borrows "
                          "world state",
                          false);
}

std::expected<void, StarException> WorldClientThread::start() {
    std::lock_guard lock(messageMutex_);
    if (stopSource_.stop_requested())
        return std::unexpected(StarException("Cannot restart a retired client world"));
    if (!is_joined())
        return {};
    startupContent_ = worldClient_->root().content().capture();
    if (auto started = Thread::start(); !started) {
        startupContent_.reset();
        return std::unexpected(std::move(started.error()));
    }
    return {};
}

void WorldClientThread::request_stop() {
    std::unique_lock locker(messageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (stopSource_.request_stop()) {
        locker.unlock();
        stopWake_.notify_one();
    }
}

std::expected<void, StarException> WorldClientThread::close() {
    if (closed_)
        return {};
    request_stop();
    auto joined = Thread::join();
    auto drained = clear_messages_();
    if (!joined) {
        if (!drained)
            return std::unexpected(
                joined.error().with_related(drained.error(), "Client world message drain failed"));
        return std::unexpected(std::move(joined.error()));
    }
    auto closed = worldClient_->close();
    closed_ = bool(closed);
    if (!drained)
        closed = std::unexpected(
            closed ? std::move(drained.error())
                   : drained.error().with_related(closed.error(), "Client world shutdown failed"));
    if (auto error = std::exchange(workerError_, {})) {
        if (!closed)
            return std::unexpected(error->with_related(closed.error(), "Subworld cleanup failed"));
        // The worker failed, but its world was safely retired. Keep the main session alive.
        auto logged = worldClient_->root().logger().error_exception("WorldClientThread error",
                                                                    ExceptionDiagnostic(*error));
        if (!logged)
            EmergencyLog::error("{}", error->with_related(logged.error(), "Subworld logging failed")
                                          .what());
    }
    return closed;
}

void WorldClientThread::push_incoming_packets(std::span<std::shared_ptr<Packet> const> packets) {
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    incomingPacketQueue_.append_range(packets);
}

WorldClientThread::Output WorldClientThread::pull_output() {
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    return {std::exchange(output_.packets, {}), output_.finished};
}

std::expected<void, StarException> WorldClientThread::pass_message(Message&& message) {
    std::unique_lock locker(messageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (stopSource_.stop_requested()) {
        locker.unlock();
        return message.promise.fail("Subworld retired");
    }
    messages_.push_back(std::move(message));
    return {};
}

std::expected<void, StarException> WorldClientThread::clear_messages_() {
    List<Message> messages;
    {
        std::unique_lock locker(messageMutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        messages = std::exchange(messages_, {});
    }
    std::optional<StarException> error;
    for (auto& message : messages) {
        auto failed = message.promise.fail("Subworld retired");
        if (!failed && !error)
            error = std::move(failed.error());
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> WorldClientThread::run() {
    auto result = run_loop_(stopSource_.get_token());
    // Commit the terminal output before cancellation becomes visible to callers.
    // Completed ticks survive natural retirement. On failure, retract only groups
    // still owned by this worker; a batch already handed to the connection is final.
    {
        List<std::shared_ptr<Packet>> discarded;
        std::lock_guard lock(queueMutex_);
        if (!result)
            discarded = std::move(output_.packets);
        output_.finished = true;
    }
    request_stop();
    auto drained = clear_messages_();
    if (!drained)
        result = std::unexpected(
            result ? std::move(drained.error())
                   : result.error().with_related(drained.error(), "Subworld message drain failed"));
    if (!result)
        workerError_ = result.error().with_context(Star::format("Client subworld {}", subWorldId_));
    return {};
}

std::expected<void, StarException> WorldClientThread::run_loop_(std::stop_token stopToken) {
    auto& root = worldClient_->root();
    // The first batch contains WorldStart. Use the admitting tick's content
    // for setup and that batch, then release it before waiting for another tick.
    auto startup = std::exchange(startupContent_, {});
    auto measureConfig = startup->get<Assets>().and_then([](auto const& assets) {
        return assets->json("/client.config:subWorldUpdateMeasureWindow");
    });
    if (!measureConfig)
        return std::unexpected(std::move(measureConfig.error()));
    auto updateMeasureWindow = measureConfig->to_double();
    if (!updateMeasureWindow)
        return std::unexpected(std::move(updateMeasureWindow.error()));

    auto timing = root.timing().client_snapshot();
    if (!valid_tick_interval(timing.timeStep) || !valid_tick_interval(*updateMeasureWindow))
        return std::unexpected(StarException("Invalid tick interval or measurement window"));
    TickRateApproacher tickApproacher(1.0 / timing.timeStep, *updateMeasureWindow);
    auto const rateKey = Star::format("client_{}_update", subWorldId_);
    while (!stopToken.stop_requested()) {
        root.log_map().set_value(rateKey, Star::format("{:4.2f}Hz", tickApproacher.rate()));
        auto retiring = [&] {
            auto binding = startup ? startup->bind() : root.content().pin();
            return update_(timing.scaled_time_step(), stopToken);
        }();
        startup.reset();
        if (!retiring)
            return std::unexpected(std::move(retiring.error()));
        if (*retiring)
            break;
        auto const spareMs = std::floor(tickApproacher.spare_time(tickApproacher.tick()) * 1000);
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
        timing = root.timing().client_snapshot();
        if (!valid_tick_interval(timing.timeStep))
            return std::unexpected(StarException("Invalid tick interval or measurement window"));
        tickApproacher.set_target_rate(1.0 / timing.timeStep);
    }
    return {};
}

std::expected<bool, StarException> WorldClientThread::update_(float dt,
                                                              std::stop_token const& stopToken) {
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    auto incomingPackets = std::exchange(incomingPacketQueue_, {});
    queueLocker.unlock();
    if (!incomingPackets.empty()) {
        if (auto handled = worldClient_->handle_incoming_packets(incomingPackets); !handled)
            return std::unexpected(handled.error().with_context("Handling subworld packets"));
    }
    if (stopToken.stop_requested())
        return true;
    if (dt > 0.0f && (!pause_ || !pause_->load())) {
        auto updated = worldClient_->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    if (worldClient_->in_world()) {
        List<Message> messages;
        {
            std::unique_lock messageLocker(messageMutex_, std::defer_lock);
            lock_with_diagnostics(messageLocker);
            messages = std::exchange(messages_, {});
        }
        auto settled =
            settle_world_message_batch(messages,
                                       [&](String const& message,
                                           JsonArray const& args) -> MessageResponseResult {
                                           if (stopToken.stop_requested())
                                               return std::nullopt;
                                           auto result =
                                               worldClient_->receive_message(SERVER_CONNECTION_ID,
                                                                             message, args);
                                           if (result && *result &&
                                               std::holds_alternative<RpcPromise<Json>>(**result)) {
                                               auto scoped =
                                                   std::get<RpcPromise<Json>>(**result)
                                                       .with_cancellation(stopToken,
                                                                          "Subworld retired");
                                               if (!scoped)
                                                   return std::unexpected(
                                                       std::move(scoped.error()));
                                               **result = std::move(*scoped);
                                           }
                                           return result;
                                       });
        if (!settled)
            return std::unexpected(std::move(settled.error()));
    }

    auto outgoingPackets = worldClient_->get_outgoing_packets();
    if (!outgoingPackets.empty()) {
        auto group =
            std::make_shared<ClientSubWorldPackets>(subWorldId_, std::move(outgoingPackets));
        lock_with_diagnostics(queueLocker);
        output_.packets.push_back(std::move(group));
    }
    return worldClient_->pull_requested_destroy() || worldClient_->should_expire();
}

}  // namespace Star
