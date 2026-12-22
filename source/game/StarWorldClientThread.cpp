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
import star.simulation_graph;
import star.world_actor;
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
      actor_(std::move(worldClient), std::move(pause)),
      subWorldId_(subWorldId) {}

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
    return actor_.start(*this);
}

void WorldClientThread::request_stop() {
    actor_.runtime().request_stop(std::unique_lock(actor_.runtime().control()));
}

std::expected<void, StarException> WorldClientThread::close() {
    if (closed_)
        return {};
    request_stop();
    auto joined = Thread::join();
    auto drained = actor_.retire(true);
    if (!joined) {
        if (!drained)
            return std::unexpected(
                joined.error().with_related(drained.error(), "Client world message drain failed"));
        return std::unexpected(std::move(joined.error()));
    }
    auto turn = actor_.enter();
    auto closed = turn.world().close();
    closed_ = bool(closed);
    if (!drained)
        closed = std::unexpected(
            closed ? std::move(drained.error())
                   : drained.error().with_related(closed.error(), "Client world shutdown failed"));
    if (auto error = std::exchange(workerError_, {})) {
        if (!closed)
            return std::unexpected(error->with_related(closed.error(), "Subworld cleanup failed"));
        // The worker failed, but its world was safely retired. Keep the main session alive.
        auto logged = actor_.services().logger.error_exception("WorldClientThread error",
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

std::expected<void, StarException>
WorldClientThread::pass_message(WorldRequest<WorldClient>&& message) {
    return actor_.post(std::move(message));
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
    auto drained = actor_.retire(true);
    if (!drained)
        result = std::unexpected(
            result ? std::move(drained.error())
                   : result.error().with_related(drained.error(), "Subworld message drain failed"));
    if (!result)
        workerError_ = result.error().with_context(Star::format("Client subworld {}", subWorldId_));
    return {};
}

std::expected<void, StarException> WorldClientThread::run_loop_() {
    auto startup = actor_.runtime().take_startup();
    auto measureConfig = startup->get<Assets>().and_then([](auto const& assets) {
        return assets->json("/client.config:subWorldUpdateMeasureWindow");
    });
    if (!measureConfig)
        return std::unexpected(std::move(measureConfig.error()));
    auto updateMeasureWindow = measureConfig->as<double>();
    if (!updateMeasureWindow)
        return std::unexpected(std::move(updateMeasureWindow.error()));

    return actor_.runtime().run_client(actor_.services(), subWorldId_, std::move(startup),
                                       *updateMeasureWindow,
                                       [&](SimulationClock tick, std::stop_token const& stop) {
                                           return update_(tick, stop);
                                       });
}

std::expected<bool, StarException> WorldClientThread::update_(SimulationClock tick,
                                                              std::stop_token const& stopToken) {
    std::unique_lock queueLocker(queueMutex_, std::defer_lock);
    lock_with_diagnostics(queueLocker);
    auto incomingPackets = std::exchange(incomingPacketQueue_, {});
    queueLocker.unlock();
    auto turn = actor_.enter();
    if (!incomingPackets.empty()) {
        if (auto handled = turn.world().handle_incoming_packets(incomingPackets); !handled)
            return std::unexpected(handled.error().with_context("Handling subworld packets"));
    }
    if (stopToken.stop_requested())
        return true;
    if (actor_.runtime().should_advance(tick)) {
        auto updated = turn.world().update(tick.delta);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    if (turn.world().in_world()) {
        auto settled = turn.dispatch(
            [&](String const& message, JsonArray const& args) -> MessageResponseResult {
                if (stopToken.stop_requested())
                    return std::nullopt;
                auto result = turn.world().receive_message(SERVER_CONNECTION_ID, message, args);
                if (result && *result && std::holds_alternative<RpcPromise<Json>>(**result)) {
                    auto scoped =
                        std::get<RpcPromise<Json>>(**result).with_cancellation(stopToken,
                                                                               "Subworld retired");
                    if (!scoped)
                        return std::unexpected(std::move(scoped.error()));
                    **result = std::move(*scoped);
                }
                return result;
            });
        if (!settled)
            return std::unexpected(std::move(settled.error()));
    }

    auto outgoingPackets = turn.world().get_outgoing_packets();
    if (!outgoingPackets.empty()) {
        auto group =
            std::make_shared<ClientSubWorldPackets>(subWorldId_, std::move(outgoingPackets));
        lock_with_diagnostics(queueLocker);
        output_.packets.push_back(std::move(group));
    }
    return turn.world().pull_requested_destroy() || turn.world().should_expire();
}

}  // namespace Star
