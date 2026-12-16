import std;
import star.assets;
import star.content_runtime;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.logging;
import star.message_types;
import star.net_packets;
import star.root;
import star.rpc_promise;
import star.simulation_runtime;
import star.string;
import star.thread;
import star.world;
import star.world_client;
import star.world_client_thread;
import star.world_services;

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
      runtime_(std::move(pause)) {}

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
    std::lock_guard lock(runtime_.control());
    if (runtime_.stop_requested())
        return std::unexpected(StarException("Cannot restart a retired client world"));
    if (!is_joined())
        return {};
    auto started = runtime_.launch(*this, worldClient_->services().content);
    if (!started)
        return std::unexpected(std::move(started.error()));
    return {};
}

void WorldClientThread::request_stop() {
    std::unique_lock locker(runtime_.control(), std::defer_lock);
    lock_with_diagnostics(locker);
    runtime_.request_stop(std::move(locker));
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
        auto logged = worldClient_->services().logger.error_exception("WorldClientThread error",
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
    std::unique_lock locker(runtime_.control(), std::defer_lock);
    lock_with_diagnostics(locker);
    if (runtime_.stop_requested()) {
        locker.unlock();
        return message.promise.fail("Subworld retired");
    }
    messages_.push_back(std::move(message));
    return {};
}

std::expected<void, StarException> WorldClientThread::clear_messages_() {
    List<Message> messages;
    {
        std::unique_lock locker(runtime_.control(), std::defer_lock);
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
    auto result = run_loop_();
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

std::expected<void, StarException> WorldClientThread::run_loop_() {
    auto startup = runtime_.take_startup();
    auto measureConfig = startup->get<Assets>().and_then([](auto const& assets) {
        return assets->json("/client.config:subWorldUpdateMeasureWindow");
    });
    if (!measureConfig)
        return std::unexpected(std::move(measureConfig.error()));
    auto updateMeasureWindow = measureConfig->to_double();
    if (!updateMeasureWindow)
        return std::unexpected(std::move(updateMeasureWindow.error()));

    return runtime_.run_client(worldClient_->services(), subWorldId_, std::move(startup),
                               *updateMeasureWindow, [&](float dt, std::stop_token const& stop) {
                                   return update_(dt, stop);
                               });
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
    if (runtime_.should_advance(dt)) {
        auto updated = worldClient_->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    if (worldClient_->in_world()) {
        List<Message> messages;
        {
            std::unique_lock messageLocker(runtime_.control(), std::defer_lock);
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
