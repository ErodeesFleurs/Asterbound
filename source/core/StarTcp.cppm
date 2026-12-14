module;
import std;
import star.format;
import star.io_device;
import star.string;
import star.host_address;
import star.thread;
import star.socket;

namespace Star {

class Logger;

class TcpSocket : public Socket {
    friend class TcpServer;

    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    TcpSocket(ConstructionKey, NetworkMode networkMode);
    TcpSocket(ConstructionKey, NetworkMode networkMode, std::shared_ptr<SocketImpl> impl);

    [[nodiscard]] static std::expected<std::unique_ptr<TcpSocket>, StarException>
    connect_to(HostAddressWithPort const& address);
    [[nodiscard]] static std::expected<std::unique_ptr<TcpSocket>, StarException>
    listen(Logger& logger, HostAddressWithPort const& address);

    [[nodiscard]] std::expected<std::unique_ptr<TcpSocket>, StarException> accept(Logger& logger);

    // Must be called after connect.  Sets TCP_NODELAY option.
    [[nodiscard]] std::expected<void, StarException> set_no_delay(bool noDelay);

    [[nodiscard]] std::expected<std::size_t, StarException> receive(std::span<char> data);
    [[nodiscard]] std::expected<std::size_t, StarException> send(std::span<char const> data);

    HostAddressWithPort local_address() const;
    HostAddressWithPort remote_address() const;
private:
    [[nodiscard]] std::expected<void, StarException>
    initialize_listener_(Logger& logger, HostAddressWithPort const& address);
    [[nodiscard]] std::expected<void, StarException> connect_(HostAddressWithPort const& address);

    HostAddressWithPort remoteAddress_;
};

// Simple class to listen for and open TcpSocket instances.
class TcpServer {
    friend struct SocketTestAccess;

    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    using AcceptCallback =
        std::function<std::expected<void, StarException>(std::unique_ptr<TcpSocket> socket)>;

    TcpServer(ConstructionKey, Logger& logger, NetworkMode networkMode);
    [[nodiscard]] static std::expected<std::unique_ptr<TcpServer>, StarException>
    create(Logger& logger, HostAddressWithPort const& address);
    [[nodiscard]] static std::expected<std::unique_ptr<TcpServer>, StarException>
    create(Logger& logger, std::uint16_t port);
    ~TcpServer();

    [[nodiscard]] std::expected<void, StarException> stop();
    bool is_listening() const;

    // True only after the listener is closed and the callback thread is joined.
    // A failed stop() may still satisfy this when it reports a callback error.
    bool is_closed() const;

    // Blocks until a connection or timeout; a closed listener yields a null socket.
    [[nodiscard]] std::expected<std::unique_ptr<TcpSocket>, StarException> accept(unsigned timeout);

    // Callback failures are logged and close the listener.
    [[nodiscard]] std::expected<void, StarException> set_accept_callback(AcceptCallback callback,
                                                                         unsigned timeout = 20);
private:
    Logger& logger_;
    mutable std::mutex mutex_;
    TcpSocket listenSocket_;

    AcceptCallback callback_;
    ThreadFunction<void> callbackThread_;
};

}  // namespace Star

export module star.tcp;

export namespace Star {
using ::Star::TcpSocket;
using ::Star::TcpServer;
}  // namespace Star
