module;
import std;
import star.format;
import star.string;
import star.host_address;
import star.thread;

namespace Star {

class Logger;

// Returned when a socket is closed or shutdown; other failures use NetworkException.
struct SocketClosedExceptionTag {
    static constexpr std::string_view name() {
        return "SocketClosedException";
    }
};
using SocketClosedException = StarError<SocketClosedExceptionTag, NetworkException>;

class Socket;
struct SocketImpl;

enum class SocketMode { Closed, Shutdown, Bound, Connected };

struct SocketPollRequest {
    std::reference_wrapper<Socket> socket;
    bool readable{};
    bool writable{};
};

struct SocketPollEvent {
    bool readable{};
    bool writable{};
    bool exception{};
};

class Socket {
public:
    // Borrow distinct sockets for this call. Events correspond to input positions,
    // including empty events for unready sockets. An empty query or timeout returns
    // nullopt. Closed sockets report an exception without waiting; hangup shuts
    // down the socket.
    [[nodiscard]] static std::expected<std::optional<std::vector<SocketPollEvent>>, StarException>
    poll(std::span<SocketPollRequest const> requests, unsigned timeout);

    // Wait for native read/write readiness or shutdown until a steady deadline.
    // Retains the native handle without holding mutex, so close can shut down and wake it.
    [[nodiscard]] std::expected<void, StarException>
    wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) const;

    ~Socket();

    [[nodiscard]] std::expected<void, StarException> bind(Logger& logger,
                                                          HostAddressWithPort const& address);
    [[nodiscard]] std::expected<void, StarException> listen(int backlog);

    // Sockets default to blocking mode
    [[nodiscard]] std::expected<void, StarException> set_non_blocking(bool nonBlocking);
    // Native send/receive timeout in milliseconds. Zero disables the timeout;
    // sockets default to 60 seconds.
    [[nodiscard]] std::expected<void, StarException> set_timeout(unsigned millis);

    NetworkMode network_mode() const;
    SocketMode socket_mode() const;

    // Is the socket_mode either Bound or Connected?
    bool is_active() const;

    // Is the socket_mode not closed?
    bool is_open() const;

    // Shuts down the underlying socket only.
    void shutdown();

    // Interrupts blocking I/O before waiting to close the underlying socket.
    void close();
protected:
    friend struct SocketTestAccess;

    enum class SocketType { Tcp, Udp };

    explicit Socket(NetworkMode networkMode);
    [[nodiscard]] std::expected<void, StarException> initialize(SocketType type);
    [[nodiscard]] std::expected<void, StarException> configure();
    Socket(NetworkMode networkMode, std::shared_ptr<SocketImpl> impl, SocketMode socketMode);

    [[nodiscard]] std::expected<void, StarException> check_open(std::string_view methodName) const;
    void do_shutdown();
    void do_close();

    mutable ReadersWriterMutex mutex;
    NetworkMode networkMode;
    std::shared_ptr<SocketImpl> impl;
    std::atomic<SocketMode> socketMode;
    HostAddressWithPort localAddress;
private:
    std::uint64_t const pollOrder_;
};

}  // namespace Star

export module star.socket;

export namespace Star {
using ::Star::SocketClosedExceptionTag;
using ::Star::SocketClosedException;
using ::Star::SocketMode;
using ::Star::SocketPollRequest;
using ::Star::SocketPollEvent;
using ::Star::SocketImpl;
using ::Star::Socket;
}  // namespace Star
