import std;
import star.string;
import star.list;
import star.map;
import star.format;
import star.output_proxy;
import star.json;
import star.byte_array;
import star.rpc_promise;
import star.task;
import star.unique_function;
import star.json_rpc;
import star.data_stream_devices;
import star.logging;

namespace Star {

JsonRpcInterface::~JsonRpcInterface() = default;

struct JsonRpc::Transport {
    struct Cancel {
        std::weak_ptr<Transport> endpoint;
        std::uint64_t id;

        void operator()() const noexcept {
            if (auto active = endpoint.lock())
                (void)active->complete(id, std::unexpected(TaskStopped{}));
        }
    };

    struct Response {
        explicit Response(TaskReceiver<Json> receiver) : receiver(std::move(receiver)) {}
        TaskReceiver<Json> receiver;
        std::optional<std::stop_callback<Cancel>> stop;
        std::optional<std::stop_callback<Cancel>> inherited;
    };

    explicit Transport(Logger& logger) : logger(logger) {}
    Transport(Transport const& other) : logger(other.logger), handlers(other.handlers) {
        std::lock_guard lock(other.mutex);
        nextId = other.nextId.load(std::memory_order_relaxed);
        for (auto const& message : other.pending) {
            if (!is_request(message))
                pending.push_back(message);
        }
    }

    // Only envelopes generated here enter the outbound queue. Opposite directions
    // may have the same ID, so cancellation must never remove a staged reply.
    static bool is_request(Json const& message) {
        return json_detail::string_field(message, "command")->get() == "request";
    }

    std::expected<void, StarException> complete(std::uint64_t id, TaskResult<Json> result) {
        std::unique_lock lock(mutex);
        auto response = responses.try_extract_value(id);
        if (!response) {
            // A sent request can still receive a reply after local cancellation.
            if (id < nextId.load(std::memory_order_relaxed))
                return {};
            return std::unexpected(JsonRpcException::format("Unknown RPC response id {}", id));
        }
        if (!result && std::holds_alternative<TaskStopped>(result.error())) {
            auto unsent = std::ranges::find_if(pending, [id](Json const& message) {
                return is_request(message) && message.get<std::uint64_t>("id") == id;
            });
            if (unsent != pending.end())
                pending.erase(unsent);
        }
        // Extraction selects the sole winner. Neither a receiver nor stop_callback
        // destruction (which may wait for another thread) runs under the queue lock.
        lock.unlock();
        return (*response)->receiver(std::move(result));
    }

    void close() {
        decltype(responses) abandoned;
        {
            std::lock_guard lock(mutex);
            closed = true;
            responses.swap(abandoned);
            pending.clear();
        }
        for (auto&& [id, response] : abandoned)
            (void)response->receiver(std::unexpected(TaskStopped{}));
    }

    // Handler registration and dispatch stay on the owner's thread. Task starts,
    // stop callbacks and outbound transport all arbitrate under the same mutex.
    Logger& logger;
    StableStringMap<RegisteredHandler> handlers;
    mutable std::mutex mutex;
    std::atomic<bool> closed = false;
    std::atomic<std::uint64_t> nextId = 0;
    HashMap<std::uint64_t, std::unique_ptr<Response>> responses;
    List<Json> pending;
};

JsonRpc::JsonRpc(Logger& logger) : transport_(std::make_shared<Transport>(logger)) {}

JsonRpc::JsonRpc(JsonRpc const& other)
    : transport_(std::make_shared<Transport>(*other.transport_)) {}

JsonRpc::~JsonRpc() {
    if (transport_)
        transport_->close();
}

std::expected<void, StarException> JsonRpc::register_handler(String const& handler,
                                                             JsonRpcRemoteFunction func) {
    if (!func)
        return std::unexpected(JsonRpcException::format("Empty handler '{}'", handler));
    if (!transport_->handlers.try_emplace(handler, std::move(func)).second)
        return std::unexpected(
            JsonRpcException::format("Handler by that name already exists '{}'", handler));
    return {};
}

std::expected<void, StarException> JsonRpc::register_handlers(JsonRpcHandlers const& handlers) {
    for (auto const& pair : handlers) {
        if (auto status = register_handler(pair.first, pair.second); !status)
            return std::unexpected(std::move(status.error()));
    }
    return {};
}

std::expected<void, StarException> JsonRpc::remove_handler(String const& handler) {
    if (!transport_->handlers.remove(handler))
        return std::unexpected(
            JsonRpcException::format("No such handler by the name '{}'", handler));
    return {};
}

void JsonRpc::clear_handlers() {
    transport_->handlers.clear();
}

Task<Json> JsonRpc::invoke_remote_task(String handler, Json arguments, std::stop_token stop) {
    return Task<Json>::defer(
        [endpoint = std::weak_ptr(transport_), handler = std::move(handler),
         arguments = std::move(arguments),
         stop = std::move(stop)](TaskReceiver<Json> receiver, std::stop_token inherited) mutable {
            auto active = endpoint.lock();
            if (!active || stop.stop_requested()) {
                (void)receiver(std::unexpected(TaskStopped{}));
                return;
            }

            auto id = active->nextId.fetch_add(1, std::memory_order_relaxed);
            auto response = std::make_unique<Transport::Response>(std::move(receiver));
            // Registration can call Cancel inline. Recheck the token under the
            // publication lock in case the callback ran before insertion.
            if (stop.stop_possible())
                response->stop.emplace(stop, Transport::Cancel{endpoint, id});
            if (inherited.stop_possible() && inherited != stop)
                response->inherited.emplace(inherited, Transport::Cancel{std::move(endpoint), id});

            JsonObject envelope;
            // Keep the legacy reservation and insertion order on the wire.
            envelope.reserve(4);
            envelope.emplace("command", "request");
            envelope.emplace("id", id);
            envelope.emplace("handler", std::move(handler));
            envelope.emplace("arguments", std::move(arguments));

            std::unique_lock lock(active->mutex);
            if (active->closed || stop.stop_requested() || inherited.stop_requested()) {
                lock.unlock();
                (void)response->receiver(std::unexpected(TaskStopped{}));
                return;
            }
            if (!active->responses.try_emplace(id, std::move(response)).second) {
                lock.unlock();
                (void)response->receiver(std::unexpected(MapException("Duplicate RPC request id")));
                return;
            }
            active->pending.emplace_back(std::move(envelope));
        });
}

std::expected<RpcPromise<Json>, StarException> JsonRpc::invoke_remote(String const& handler,
                                                                      Json arguments) {
    auto [promise, keeper] = RpcPromise<Json>::make_pair();
    invoke_remote_task(handler, std::move(arguments), {})
        .start([keeper = std::move(keeper)](TaskResult<Json> result) mutable {
            auto publish = [](auto status) {
                if (!status)
                    EmergencyLog::error("Error settling RPC promise: {}",
                                        Star::output_exception(ExceptionDiagnostic(status.error()),
                                                               false));
            };
            if (result)
                publish(keeper.fulfill(std::move(*result)));
            else if (std::holds_alternative<TaskStopped>(result.error()))
                publish(keeper.cancel("RPC endpoint closed"));
            else if (auto const& error = std::get<StarException>(result.error());
                     error.is<JsonRpcException>())
                publish(keeper.fulfill(Json{}));
            else
                publish(keeper.fail(String(error.what())));
        });
    return promise;
}

bool JsonRpc::has_pending() const {
    std::lock_guard lock(transport_->mutex);
    return !transport_->pending.empty();
}

std::expected<ByteArray, StarException> JsonRpc::send() {
    std::lock_guard lock(transport_->mutex);
    if (transport_->pending.empty())
        return ByteArray{};
    DataStreamBuffer buffer;
    if (auto status = buffer.write_container(transport_->pending); !status)
        return std::unexpected(std::move(status.error()));
    transport_->pending.clear();
    return buffer.take_data();
}

std::expected<void, StarException> JsonRpc::receive(std::span<char const> bytes) {
    if (bytes.empty())
        return {};
    DataStreamReader buffer(bytes);
    List<Json> inbound;
    if (auto status = buffer.read_container(inbound); !status)
        return std::unexpected(std::move(status.error()));
    auto end = buffer.at_end();
    if (!end)
        return std::unexpected(std::move(end.error()));
    if (!*end)
        return std::unexpected(JsonRpcException("Trailing bytes in RPC message batch"));

    // A receiver can reenter dispatch or even retire this endpoint. Keep only
    // the transport pinned and never dispatch the rest of a retired batch.
    auto active = transport_;
    for (auto const& request : inbound) {
        if (active->closed)
            break;
        auto command = json_detail::string_field(request, "command");
        if (!command)
            return std::unexpected(std::move(command.error()));
        auto const& commandName = command->get();
        if (commandName == "request") {
            // A request needs an ID even when its handler fails, so validate that
            // envelope before entering the existing per-handler recovery boundary.
            auto id = json_detail::require_field(request, "id");
            if (!id)
                return std::unexpected(std::move(id.error()));
            auto invoke = [&]() -> std::expected<Json, StarException> {
                auto name = json_detail::string_field(request, "handler");
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto handler = active->handlers.find(name->get());
                if (handler == active->handlers.end())
                    return std::unexpected(
                        JsonRpcException::format("Unknown handler '{}'", name->get()));
                auto arguments = json_detail::require_field(request, "arguments");
                if (!arguments)
                    return std::unexpected(std::move(arguments.error()));
                auto target = handler->second.target;
                return (*target)(arguments->get());
            };
            auto result = invoke();
            if (active->closed) {
                if (!result && result.error().has_related_error())
                    return std::unexpected(std::move(result.error()));
                break;
            }
            if (!result) {
                auto logged =
                    active->logger
                        .error("Error while handling variant rpc request handler call. {}",
                               Star::output_exception(ExceptionDiagnostic(result.error()), false));
                JsonObject envelope;
                envelope.reserve(2);
                envelope.emplace("command", "fail");
                envelope.emplace("id", id->get());
                {
                    std::lock_guard lock(active->mutex);
                    if (!active->closed)
                        active->pending.emplace_back(std::move(envelope));
                }
                // The correlated failure settles the caller, but cannot absorb
                // a second failure in cleanup or diagnostics.
                if (!logged)
                    return std::unexpected(std::move(logged.error()).with_related(
                        result.error(), "Rejected RPC request"));
                if (result.error().has_related_error())
                    return std::unexpected(std::move(result.error()));
            } else {
                JsonObject envelope;
                envelope.reserve(3);
                envelope.emplace("command", "response");
                envelope.emplace("id", id->get());
                envelope.emplace("result", std::move(*result));
                std::lock_guard lock(active->mutex);
                active->pending.emplace_back(std::move(envelope));
            }
        } else if (commandName == "response" || commandName == "fail") {
            auto complete = [&]() -> std::expected<void, StarException> {
                auto id = request.get<std::uint64_t>("id");
                if (!id)
                    return std::unexpected(std::move(id.error()));
                if (commandName == "fail")
                    return active->complete(*id, std::unexpected(
                                                     JsonRpcException("Remote RPC handler failed",
                                                                      false)));
                // Validate before extraction: a malformed reply must leave the
                // request available for a later valid response.
                auto result = request.get("result");
                if (!result)
                    return std::unexpected(std::move(result.error()));
                return active->complete(*id, std::move(*result));
            };
            if (auto status = complete(); !status) {
                if (auto logged =
                        active->logger
                            .error("Error while handling variant rpc response handler call. {}",
                                   Star::output_exception(ExceptionDiagnostic(status.error()),
                                                          true));
                    !logged)
                    return std::unexpected(std::move(logged.error()).with_related(
                        status.error(), "Rejected RPC reply"));
                if (status.error().has_related_error())
                    return std::unexpected(std::move(status.error()));
            }
        }
    }
    return {};
}

}  // namespace Star
