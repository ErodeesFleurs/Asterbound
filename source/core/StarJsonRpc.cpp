import std;
import star.string;
import star.list;
import star.format;
import star.output_proxy;
import star.json;
import star.byte_array;
import star.rpc_promise;
import star.json_rpc;
import star.data_stream_devices;
import star.logging;

namespace Star {

JsonRpcInterface::~JsonRpcInterface() = default;

JsonRpc::JsonRpc(Logger& logger) : logger_(logger) {}

std::expected<void, StarException> JsonRpc::register_handler(String const& handler,
                                                             JsonRpcRemoteFunction func) {
    if (!func)
        return std::unexpected(JsonRpcException::format("Empty handler '{}'", handler));
    if (!handlers_.try_emplace(handler, std::move(func)).second)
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
    if (!handlers_.remove(handler))
        return std::unexpected(
            JsonRpcException::format("No such handler by the name '{}'", handler));
    return {};
}

void JsonRpc::clear_handlers() {
    handlers_.clear();
}

std::expected<RpcPromise<Json>, StarException> JsonRpc::invoke_remote(String const& handler,
                                                                      Json arguments) {
    auto id = requestId_;
    auto pair = RpcPromise<Json>::make_pair();
    auto added = pendingResponse_.add(id, std::move(pair.second));
    if (!added)
        return std::unexpected(std::move(added.error()));
    ++requestId_;
    JsonObject envelope;
    // Match the legacy initializer list's reservation and insertion order on the wire.
    envelope.reserve(4);
    envelope.emplace("command", "request");
    envelope.emplace("id", id);
    envelope.emplace("handler", handler);
    envelope.emplace("arguments", std::move(arguments));
    pending_.emplace_back(std::move(envelope));
    return std::move(pair.first);
}

bool JsonRpc::has_pending() const {
    return !pending_.empty();
}

std::expected<ByteArray, StarException> JsonRpc::send() {
    if (pending_.empty())
        return ByteArray{};
    DataStreamBuffer buffer;
    if (auto status = buffer.write_container(pending_); !status)
        return std::unexpected(std::move(status.error()));
    pending_.clear();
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

    // These synchronous borrows stay inside this private, immutable batch.
    for (auto const& request : inbound) {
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
                auto handler = handlers_.find(name->get());
                if (handler == handlers_.end())
                    return std::unexpected(
                        JsonRpcException::format("Unknown handler '{}'", name->get()));
                auto arguments = json_detail::require_field(request, "arguments");
                if (!arguments)
                    return std::unexpected(std::move(arguments.error()));
                auto active = handler->second.target;
                return (*active)(arguments->get());
            };
            auto result = invoke();
            if (!result) {
                auto logged =
                    logger_.error("Error while handling variant rpc request handler call. {}",
                                  Star::output_exception(ExceptionDiagnostic(result.error()),
                                                         false));
                JsonObject envelope;
                envelope.reserve(2);
                envelope.emplace("command", "fail");
                envelope.emplace("id", id->get());
                pending_.emplace_back(std::move(envelope));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
            } else {
                JsonObject envelope;
                envelope.reserve(3);
                envelope.emplace("command", "response");
                envelope.emplace("id", id->get());
                envelope.emplace("result", std::move(*result));
                pending_.emplace_back(std::move(envelope));
            }
        } else if (commandName == "response" || commandName == "fail") {
            auto complete = [&]() -> std::expected<void, StarException> {
                auto id = request.get_uint("id");
                if (!id)
                    return std::unexpected(std::move(id.error()));
                // The promise retains an owning value after this batch is discarded.
                auto result = commandName == "fail"
                                  ? std::expected<Json, StarException>(std::in_place)
                                  : request.get("result");
                if (!result)
                    return std::unexpected(std::move(result.error()));
                auto keeper = pendingResponse_.extract_value(*id);
                if (!keeper)
                    return std::unexpected(std::move(keeper.error()));
                return keeper->fulfill(std::move(*result));
            };
            if (auto status = complete(); !status) {
                if (auto logged =
                        logger_.error("Error while handling variant rpc response handler call. {}",
                                      Star::output_exception(ExceptionDiagnostic(status.error()),
                                                             true));
                    !logged)
                    return std::unexpected(std::move(logged.error()));
            }
        }
    }
    return {};
}

}  // namespace Star
