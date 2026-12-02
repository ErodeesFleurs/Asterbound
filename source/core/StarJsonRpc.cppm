module;
import std;
import star.string;
import star.list;
import star.map;
import star.format;
import star.json;
import star.byte_array;
import star.rpc_promise;
import star.logging;

namespace Star {

struct JsonRpcExceptionTag {
    static constexpr std::string_view name() {
        return "JsonRpcException";
    }
};
using JsonRpcException = StarError<JsonRpcExceptionTag, StarException>;

using JsonRpcRemoteFunction = std::function<std::expected<Json, StarException>(Json const&)>;

using JsonRpcHandlers = StringMap<JsonRpcRemoteFunction>;

// Simple interface to just the method invocation part of JsonRpc.
class JsonRpcInterface {
public:
    virtual ~JsonRpcInterface();
    [[nodiscard]] virtual std::expected<RpcPromise<Json>, StarException>
    invoke_remote(String const& handler, Json arguments) = 0;
};

// Simple class to handle remote methods based on Json types.  Does not
// handle any of the network details, simply turns rpc calls into ByteArray
// messages to be sent and received.
class JsonRpc : public JsonRpcInterface {
public:
    explicit JsonRpc(Logger& logger);

    [[nodiscard]] std::expected<void, StarException> register_handler(String const& handler,
                                                                      JsonRpcRemoteFunction func);
    [[nodiscard]] std::expected<void, StarException>
    register_handlers(JsonRpcHandlers const& handlers);

    [[nodiscard]] std::expected<void, StarException> remove_handler(String const& handler);
    void clear_handlers();

    [[nodiscard]] std::expected<RpcPromise<Json>, StarException>
    invoke_remote(String const& handler, Json arguments) override;

    bool has_pending() const;
    [[nodiscard]] std::expected<ByteArray, StarException> send();
    [[nodiscard]] std::expected<void, StarException> receive(std::span<char const> bytes);
private:
    struct RegisteredHandler {
        explicit RegisteredHandler(JsonRpcRemoteFunction&& function)
            : target(std::make_shared<JsonRpcRemoteFunction const>(std::move(function))) {}
        // Endpoint copies own independent closures; a dispatch only pins its target.
        RegisteredHandler(RegisteredHandler const& other)
            : target(std::make_shared<JsonRpcRemoteFunction const>(*other.target)) {}
        RegisteredHandler(RegisteredHandler&&) = default;
        std::shared_ptr<JsonRpcRemoteFunction const> target;
    };

    Logger& m_logger;
    StableStringMap<RegisteredHandler> m_handlers;
    Map<std::uint64_t, RpcPromiseKeeper<Json>> m_pending_response;
    List<Json> m_pending;
    std::uint64_t m_request_id = 0;
};

}  // namespace Star

export module star.json_rpc;

export namespace Star {
using ::Star::JsonRpcInterface;
using ::Star::JsonRpc;
using ::Star::JsonRpcExceptionTag;
using ::Star::JsonRpcException;
using ::Star::JsonRpcRemoteFunction;
using ::Star::JsonRpcHandlers;
}  // namespace Star
