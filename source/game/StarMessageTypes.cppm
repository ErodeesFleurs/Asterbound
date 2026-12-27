module;
import std;
import star.format;
import star.json;
import star.logging;
import star.rpc_promise;
import star.string;

namespace Star {
using ServerCommandResult = std::variant<String, RpcPromise<String>>;
using ChainableJsonMessageResponse = std::variant<Json, RpcPromise<Json>>;
using MessageResponseResult =
    std::expected<std::optional<ChainableJsonMessageResponse>, StarException>;

// Only promise-returning APIs need to box an immediate value. Packet replies
// can consume the same JSON directly without allocating promise state.
[[nodiscard]] inline std::expected<RpcPromise<Json>, StarException>
to_message_promise(MessageResponseResult response, std::string_view unhandledReason) {
    if (!response)
        return std::unexpected(std::move(response.error()));
    if (!*response)
        return RpcPromise<Json>::make_failed(String(unhandledReason));
    auto& value = **response;
    if (std::holds_alternative<Json>(value))
        return RpcPromise<Json>::make_fulfilled(std::get<Json>(std::move(value)));
    return std::get<RpcPromise<Json>>(std::move(value));
}

// Only a decoded entity request (or its deferred result) owns this failure.
// Never use this boundary for packet decoding, world lookup or keeper settlement.
inline constexpr char ENTITY_MESSAGE_FAILURE[] = "Entity message handling failed";

[[nodiscard]] inline std::expected<void, StarException>
recover_entity_message_error(Logger& logger, StarException error) {
    if (error.has_related_error() ||
        !(error.is<JsonException>() || error.is<JsonParsingException>() ||
          error.is<OutOfRangeException>()))
        return std::unexpected(std::move(error));
    if (auto logged = logger.warn_exception(ENTITY_MESSAGE_FAILURE, error); !logged)
        return std::unexpected(logged.error().with_related(error, ENTITY_MESSAGE_FAILURE));
    return {};
}

[[nodiscard]] inline std::expected<RpcPromise<Json>, StarException>
to_entity_message_promise(Logger& logger, MessageResponseResult response) {
    if (response)
        return to_message_promise(std::move(response), "Message not handled by entity");
    if (auto recovered = recover_entity_message_error(logger, std::move(response.error()));
        !recovered)
        return std::unexpected(std::move(recovered.error()));
    return RpcPromise<Json>::make_failed(String(ENTITY_MESSAGE_FAILURE));
}

// Preserve the first dispatch error separately from errors settling the keeper.
[[nodiscard]] inline std::expected<void, StarException>
settle_message_response(RpcPromiseKeeper<Json>& keeper, MessageResponseResult response,
                        std::string_view unhandledReason, std::optional<StarException>& error) {
    if (!response) {
        auto settled = keeper.fail(Star::print_exception(response.error(), false));
        if (!error)
            error = std::move(response.error());
        return settled;
    }
    if (!*response)
        return keeper.fail(String(unhandledReason));
    if (auto promise = std::get_if<RpcPromise<Json>>(&**response))
        return keeper.chain(std::move(*promise));
    return keeper.fulfill(std::get<Json>(std::move(**response)));
}
}  // namespace Star

export module star.message_types;

export namespace Star {
using ::Star::ServerCommandResult;
using ::Star::ChainableJsonMessageResponse;
using ::Star::MessageResponseResult;
using ::Star::to_message_promise;
using ::Star::ENTITY_MESSAGE_FAILURE;
using ::Star::recover_entity_message_error;
using ::Star::to_entity_message_promise;
using ::Star::settle_message_response;
}  // namespace Star
