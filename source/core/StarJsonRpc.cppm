module;
import std;
import star.string;
import star.map;
import star.format;
import star.json;
import star.byte_array;
import star.rpc_promise;
import star.task;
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
    // Cold: starting owns the arguments and queues the request. A wire failure is
    // a JsonRpcException; cancellation and endpoint retirement are TaskStopped.
    [[nodiscard]] virtual Task<Json> invoke_remote_task(String handler, Json arguments,
                                                        std::stop_token stop) = 0;
    // The eager promise interface historically maps a wire failure to JSON null.
    [[nodiscard]] virtual std::expected<RpcPromise<Json>, StarException>
    invoke_remote(String const& handler, Json arguments) = 0;
};

// Simple class to handle remote methods based on Json types.  Does not
// handle any of the network details, simply turns rpc calls into ByteArray
// messages to be sent and received.
class JsonRpc : public JsonRpcInterface {
public:
    explicit JsonRpc(Logger& logger);
    // A copy has its own handlers and staged replies, never another endpoint's requests.
    JsonRpc(JsonRpc const& other);
    JsonRpc(JsonRpc&&) = default;
    ~JsonRpc() override;

    [[nodiscard]] std::expected<void, StarException> register_handler(String const& handler,
                                                                      JsonRpcRemoteFunction func);
    [[nodiscard]] std::expected<void, StarException>
    register_handlers(JsonRpcHandlers const& handlers);

    [[nodiscard]] std::expected<void, StarException> remove_handler(String const& handler);
    void clear_handlers();

    [[nodiscard]] Task<Json> invoke_remote_task(String handler, Json arguments,
                                                std::stop_token stop) override;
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

    struct Transport;
    std::shared_ptr<Transport> transport_;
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
