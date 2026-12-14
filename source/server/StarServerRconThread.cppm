module;

import std;
import star.data_stream_devices;
import star.format;
import star.host_address;
import star.game_types;
import star.message_types;
import star.map;
import star.rpc_promise;
import star.string;
import star.tcp;
import star.thread;
import star.universe_server;

namespace Star {
struct SocketTestAccess;
}

export module star.server_rcon;

export namespace Star {

class ServerRconClient : public Thread {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    ServerRconClient(ConstructionKey, UniverseServer& universe, std::unique_ptr<TcpSocket> socket,
                     String password, std::chrono::milliseconds timeout);
    [[nodiscard]] static std::expected<std::unique_ptr<ServerRconClient>, StarException>
    create(UniverseServer& universe, std::unique_ptr<TcpSocket> socket,
           std::chrono::milliseconds timeout);
    ~ServerRconClient() override;

    [[nodiscard]] std::expected<void, StarException> start();
    void stop();
protected:
    [[nodiscard]] std::expected<void, StarException> run() override;
private:
    static constexpr std::uint32_t SERVERDATA_AUTH = 3;
    static constexpr std::uint32_t SERVERDATA_EXEC_COMMAND = 2;
    static constexpr std::uint32_t SERVERDATA_RESPONSE_VALUE = 0;
    static constexpr std::uint32_t SERVERDATA_AUTH_RESPONSE = 2;
    static constexpr std::uint32_t SERVERDATA_AUTH_FAILURE = 0xffffffff;
    static constexpr std::size_t MAX_PACKET_SIZE = 4096;
    // Requests are small (a command line); anything larger is refused instead of
    // being allocated, since the length is client supplied.
    static constexpr std::size_t MAX_RECEIVE_PACKET_SIZE = MAX_PACKET_SIZE * 4;
    struct NoMoreRequestsTag {
        static constexpr std::string_view name() {
            return "NoMoreRequests";
        }
    };
    using NoMoreRequests = StarError<NoMoreRequestsTag, StarException>;
    struct OversizedPacketTag {
        static constexpr std::string_view name() {
            return "OversizedPacket";
        }
    };
    using OversizedPacket = StarError<OversizedPacketTag, StarException>;

    std::chrono::steady_clock::time_point
    io_deadline_(std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::expected<void, StarException> receive_(std::size_t size);
    [[nodiscard]] std::expected<void, StarException>
    send_(std::uint32_t requestId, std::uint32_t cmd, std::string_view str = {});
    [[nodiscard]] std::expected<void, StarException> send_auth_failure_();
    [[nodiscard]] std::expected<void, StarException> send_command_response_(std::uint32_t requestId,
                                                                            String const& response);
    [[nodiscard]] std::expected<void, StarException> process_request_();
    [[nodiscard]] std::expected<void, StarException> flush_replies_();
    [[nodiscard]] std::expected<ServerCommandResult, StarException>
    handle_command_(String commandLine);

    std::reference_wrapper<UniverseServer> universe_;
    std::unique_ptr<TcpSocket> socket_;
    DataStreamBuffer request_;
    DataStreamBuffer response_;
    std::chrono::milliseconds timeout_;
    std::stop_source stopSource_{std::nostopstate};
    bool authed_;
    String rconPassword_;

    HashMap<std::uint32_t, RpcPromise<String>> commandPromises_;
};

class ServerRconThread : public Thread {
    friend struct SocketTestAccess;

    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    [[nodiscard]] static std::expected<std::unique_ptr<ServerRconThread>, StarException>
    create(UniverseServer& universe, HostAddressWithPort const& address);
    ServerRconThread(ConstructionKey, UniverseServer& universe, std::unique_ptr<TcpServer> server,
                     std::chrono::milliseconds timeout);
    ~ServerRconThread() override;

    [[nodiscard]] std::expected<void, StarException> start();
    [[nodiscard]] std::expected<void, StarException> stop();
protected:
    [[nodiscard]] std::expected<void, StarException> run() override;
private:
    void reap_clients_();

    std::reference_wrapper<UniverseServer> universe_;
    std::unique_ptr<TcpServer> rconServer_;
    std::chrono::milliseconds timeout_;
    std::stop_source stopSource_{std::nostopstate};
    std::mutex clientsMutex_;
    HashMap<HostAddress, std::unique_ptr<ServerRconClient>> clients_;
};

}  // namespace Star
