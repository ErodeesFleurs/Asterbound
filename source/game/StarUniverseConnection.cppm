module;
import star.json;
import star.xx_hash;
import star.io_device;
import star.string;
import star.thread;
import std;
import star.id_map;
import star.data_stream;
import star.list;
import star.bi_map;
import star.game_types;
import star.map;
import star.format;
import star.version;
import star.ordered_map;
import star.color;
import star.random;
import star.weighted_pool;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.casting;
import star.strong_typedef;
import star.set;
import star.worker_pool;
import star.execution;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.rpc_promise;
import star.byte_array;

using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;

namespace Star {
struct Packet;
}

import star.net_packet_socket;

namespace Star {

class Logger;

class UniverseConnectionServer;

struct UniverseConnectionExceptionTag {
    static constexpr std::string_view name() {
        return "UniverseConnectionException";
    }
};
using UniverseConnectionException = StarError<UniverseConnectionExceptionTag, StarException>;

[[nodiscard]] std::expected<VersionNumber, StarException>
read_open_protocol_version(Json const& info, VersionNumber fallback);

// Symmetric NetPacket based connection between the UniverseServer and the
// UniverseClient.
class UniverseConnection {
public:
    explicit UniverseConnection(std::unique_ptr<PacketSocket> packetSocket);
    UniverseConnection(UniverseConnection&& rhs);
    ~UniverseConnection();

    UniverseConnection& operator=(UniverseConnection&& rhs);

    bool is_open() const;
    void close();

    // Push packets onto the send queue.
    [[nodiscard]] std::expected<void, StarException> push(List<std::shared_ptr<Packet>> packets);
    [[nodiscard]] std::expected<void, StarException> push_single(std::shared_ptr<Packet> packet);

    // Pull packets from the receive queue.
    [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException> pull();
    [[nodiscard]] std::expected<std::shared_ptr<Packet>, StarException> pull_single();

    // Send all data that we can without blocking, returns true if any data was
    // sent.
    [[nodiscard]] std::expected<bool, StarException> send();

    // Timeout or cancellation returns false and leaves the unsent tail in order.
    [[nodiscard]] std::expected<bool, StarException> send_all(unsigned timeout,
                                                              std::stop_token stop = {});

    // Receive all the data that we can without blocking, returns true if any
    // data was received.
    [[nodiscard]] std::expected<bool, StarException> receive();

    // Block, trying to read at least one packet into the receive queue before
    // the timeout.  Returns true once any packets are on the receive queue,
    // false on timeout or cancellation. Cancellation does not close the socket.
    [[nodiscard]] std::expected<bool, StarException> receive_any(unsigned timeout,
                                                                 std::stop_token stop = {});

    // Returns a reference to the packet socket.
    [[nodiscard]] std::expected<std::reference_wrapper<PacketSocket>, StarException>
    packet_socket();

    // Packet stats for the most recent one second window of activity incoming
    // and outgoing.  Will only return valid stats if the underlying PacketSocket
    // implements stat collection.
    std::optional<PacketStats> incoming_stats() const;
    std::optional<PacketStats> outgoing_stats() const;
private:
    friend class UniverseConnectionServer;

    UniverseConnection() = default;
    [[nodiscard]] std::expected<bool, StarException> write_pending_();
    [[nodiscard]] std::expected<void, StarException> flush_prepared_(PacketSocket& socket,
                                                                     std::stop_token stop = {});

    mutable std::mutex mutex_;
    std::unique_ptr<PacketSocket> packetSocket_;
    List<std::shared_ptr<Packet>> sendQueue_;
    Deque<PreparedPacketBatch> preparedSendQueue_;
    Deque<std::shared_ptr<Packet>> receiveQueue_;
};

// Manage a set of UniverseConnections cheaply and in an asynchronous way.
// Uses multiple background threads to handle remote sending and receiving.
class UniverseConnectionServer {
public:
    // The packet receive callback is called asynchronously on every packet group
    // received.  It may recursively call connection-management methods without
    // deadlocking, but not the owner-side close().  The receive callback will not
    // be called for any client until the previous callback for that client is
    // complete.
    using PacketReceiveCallback =
        std::function<std::expected<void, StarException>(UniverseConnectionServer&, ConnectionId,
                                                         List<std::shared_ptr<Packet>>)>;

    // High and low watermarks bound the socket's unsent wire tail feeding from
    // prepared batches. The hard limit bounds ordinary backlog independently
    // of a single world initialization or large entity transfer per connection.
    struct SendLimits {
        constexpr SendLimits()
            : lowWatermarkBytes(1u << 20),
              highWatermarkBytes(4u << 20),
              hardLimitBytes(16u << 20),
              writeBudgetBytes(256u << 10) {}
        std::size_t lowWatermarkBytes;
        std::size_t highWatermarkBytes;
        std::size_t hardLimitBytes;
        // Per remote connection per shard pass. A first indivisible P2P
        // datagram can exceed this quantum; TCP retains the unsent suffix.
        std::size_t writeBudgetBytes;
        // Shared by both kinds of transfer, including their unsent wire tails.
        std::size_t maxWorldTransfers = 8;
        std::size_t maxWorldTransferBytes = 512u << 20;
        std::chrono::milliseconds worldTransferTimeout = PreparedPacketBatch::WORLD_TRANSFER_TIMEOUT;
    };

    [[nodiscard]] static std::expected<std::shared_ptr<UniverseConnectionServer>, StarException>
    create(Logger& logger, PacketReceiveCallback packetReceiver, std::size_t numWorkerThreads = 0,
           SendLimits limits = {}, std::optional<WorkerScheduler> encodeScheduler = {});
    ~UniverseConnectionServer();

    // Serialized owner-side drain; never call while holding locks needed by the
    // packet callback.  A worker diagnostic can accompany a completed drain.
    // Borrowed callback state must remain alive until isClosed() is true.
    [[nodiscard]] std::expected<void, StarException> close();
    bool is_closed() const;

    bool has_connection(ConnectionId clientId) const;
    List<ConnectionId> all_connections() const;
    struct ConnectionStatus {
        bool open;
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
            lastActivityTime;
        std::size_t pendingSendBytes;
        bool sendPaused;
    };

    // A missing entry has no status; a registered, closed socket still has activity history.
    [[nodiscard]] std::optional<ConnectionStatus> connection_status(ConnectionId clientId) const;

    [[nodiscard]] std::expected<void, StarException> add_connection(ConnectionId clientId,
                                                                    UniverseConnection connection);
    [[nodiscard]] std::expected<UniverseConnection, StarException>
    remove_connection(ConnectionId clientId);
    List<UniverseConnection> remove_all_connections();

    [[nodiscard]] std::expected<void, StarException>
    send_packets(ConnectionId clientId, List<std::shared_ptr<Packet>> packets);
    // Success transfers the packet to this live connection's ordered local
    // queue. Socket transmission is asynchronous and cannot undo acceptance.
    [[nodiscard]] std::expected<void, StarException> enqueue_packet(ConnectionId clientId,
                                                                    std::shared_ptr<Packet> packet);
private:
    UniverseConnectionServer(Logger& logger, PacketReceiveCallback packetReceiver,
                             std::size_t numWorkerThreads, SendLimits limits,
                             std::optional<WorkerScheduler> encodeScheduler);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<void, StarException>
    process_connections_(std::size_t shard, std::stop_token stopToken);
    void notify_shard_(std::size_t shard);
    struct Connection {
        std::mutex mutex;
        std::unique_ptr<PacketSocket> packetSocket;
        List<std::shared_ptr<Packet>> sendQueue;
        Deque<std::shared_ptr<Packet>> receiveQueue;
        Deque<PreparedPacketBatch> preparedQueue;
        std::size_t preparedBytes = 0;
        std::size_t preparedTransfer = 0;
        std::size_t wireTransfer = 0;
        std::shared_ptr<PreparedPacketBatch::Transfer> transfer;
        [[nodiscard]] std::string_view reserve(PreparedPacketBatch& batch, std::size_t pending,
                                               UniverseConnectionServer const& server);
        // Retire this registration, not the numeric ID or transferred socket.
        std::stop_source retirement;
        enum class Encoder { Ready, Scheduled, Inline };
        Encoder encoder = Encoder::Ready;
        std::chrono::steady_clock::time_point retryWriteAt{};
        bool sendOverflowed = false;
        bool pausedForWatermark = false;
        std::optional<StarException> sendError;
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
            lastActivityTime;
    };
    void schedule_compression_(std::size_t shard, std::shared_ptr<Connection> const& connection);
    [[nodiscard]] static std::expected<void, StarException> commit_head_(Connection& connection);
    [[nodiscard]] std::expected<void, StarException>
    submit_packets_(ConnectionId clientId, Connection& connection,
                    List<std::shared_ptr<Packet>> packets, bool transmitNow, bool requireOpen);

    struct Shard {
        HashMap<ConnectionId, std::shared_ptr<Connection>> members;
        std::condition_variable ready;
        bool membersChanged = false;
        bool workPending = false;

        // Both predicates are published under connectionsMutex_.
        void membership_changed() {
            membersChanged = true;
            ready.notify_one();
        }
        void request_poll() {
            workPending = true;
            ready.notify_one();
        }
    };

    // The logger outlives this server and its joined processing threads.
    Logger& logger_;

    PacketReceiveCallback const packetReceiver_;
    SendLimits const sendLimits_;
    std::shared_ptr<PreparedPacketBatch::Transfer::Budget> const transferBudget_ =
        std::make_shared<PreparedPacketBatch::Transfer::Budget>();
    std::optional<ExecutionScope> encodeScope_;

    mutable std::mutex connectionsMutex_;
    std::vector<Shard> shards_;  // Fixed at construction; one waiter per shard.

    std::stop_source stopSource_{std::nostopstate};
    std::atomic<bool> closed_{false};
    List<ThreadFunction<void>> processingThreads_;
};

}  // namespace Star

export module star.universe_connection;

export namespace Star {
using ::Star::UniverseConnectionExceptionTag;
using ::Star::UniverseConnectionException;
using ::Star::read_open_protocol_version;
using ::Star::UniverseConnection;
using ::Star::UniverseConnectionServer;
}  // namespace Star
