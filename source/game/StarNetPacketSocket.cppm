module;

import star.format;
import star.list;
import star.io_device;
import star.string;
import star.host_address;
import star.thread;
import star.socket;
import star.tcp;
import std;
import star.type_identity;

import star.p2p_networking_service;
import star.byte_array;
import star.map;

import star.zstd_compression;
import star.net_compatibility;

namespace Star {

class Logger;
struct Packet;
enum class PacketType : std::uint8_t;
enum class PacketCompressionMode : std::uint8_t;

struct PacketStats {
    float bytesPerSecond;
    PacketType worstPacketType;
    std::size_t worstPacketSize;
};

// Collects PacketStats over a given window of time.
class PacketStatCollector {
public:
    PacketStatCollector();
    PacketStatCollector(float calculationWindow);

    void mix(std::size_t size);
    void mix(PacketType type, std::size_t size, bool addToTotal = true);
    void mix(HashMap<PacketType, std::size_t> const& sizes, bool addToTotal = true);

    // Should always return packet statistics for the most recent completed
    // window of time
    PacketStats stats() const;
private:
    friend struct SocketTestAccess;
    void calculate_();

    std::chrono::duration<float> calculationWindow_;
    PacketStats stats_;
    Map<PacketType, float> unmixed_;
    std::size_t totalBytes_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> lastMixTime_;
};

class PacketSocket;

// Ordinary groups reserve all queued bytes. One bounded transfer can carry
// a world entry window or an indivisible oversized entity creation.
struct PreparedPacketBatch {
    static constexpr std::size_t PACKET_SIZE_LIMIT = 64u << 20;
    // Leave room for the type, two lengths, entity ID and subworld framing.
    static constexpr bool fits_entity_create(std::size_t store, std::size_t state) {
        constexpr auto payload = PACKET_SIZE_LIMIT - 64;
        return store <= payload && state <= payload - store;
    }
    static constexpr std::size_t WORLD_CHUNK_BYTES = 512u << 10;
    static constexpr std::size_t WORLD_HEADER_BYTES = sizeof(std::uint64_t) + 1;
    static constexpr auto WORLD_TRANSFER_TIMEOUT = std::chrono::seconds(120);
    // Private transport envelope, not a game packet or an Open protocol ID.
    static constexpr PacketType WORLD_FRAGMENT = static_cast<PacketType>(254);
    struct EntryErrorTag {
        static constexpr std::string_view name() {
            return "WorldEntryException";
        }
    };
    using EntryError = StarError<EntryErrorTag, StarException>;
    struct Group {
        PacketType type{};
        PacketCompressionMode compressionMode{};
        using Snapshot = std::shared_ptr<ByteArray const>;
        std::variant<ByteArray, Snapshot> payload;

        std::span<char const> bytes() const& noexcept {
            if (std::holds_alternative<ByteArray>(payload))
                return std::get<ByteArray>(payload).span();
            return std::get<Snapshot>(payload)->span();
        }
    };
    // Transfers need a cursor. The sealed snapshot stays in
    // one FIFO position; each worker turn frames at most one group from it.
    struct Transfer {
        struct Budget {
            std::mutex mutex;
            std::size_t active = 0;
            std::size_t bytes = 0;
        };
        explicit Transfer(std::size_t first) : first(first) {}
        Transfer(Transfer const&) = delete;
        Transfer& operator=(Transfer const&) = delete;
        ~Transfer();

        std::size_t first;
        std::size_t next = 0;
        using Frame = std::pair<ByteArray, bool>; // payload and final flag
        std::function<std::expected<Frame, StarException>()> produce;
        std::chrono::milliseconds timeout = WORLD_TRANSFER_TIMEOUT;
        void progress() {
            deadline = std::chrono::steady_clock::now() + timeout;
        }
        std::shared_ptr<Budget> budget;
        std::size_t charge = 0;
        std::chrono::steady_clock::time_point deadline =
            std::chrono::steady_clock::now() + WORLD_TRANSFER_TIMEOUT;
    };
    std::shared_ptr<Transfer> transfer;
    List<Group> groups;
    bool streamCompression = false;
    std::size_t headerCapacity = 0;
    std::size_t reservedBytes = 0;
    // Included in reservedBytes. Never exempt adjacent packets.
    std::size_t transferBytes = 0;
    std::size_t largestCreateBytes = 0;
    std::size_t largestCreateGroup = 0;

    [[nodiscard]] std::size_t reservation(Group const& group, std::size_t minimum = 0) const;
    [[nodiscard]] std::span<Group const> active_groups() const& {
        if (transfer)
            return std::span(groups).subspan(transfer->next, 1);
        return std::span(groups);
    }

    // True when the final group has been committed.
    [[nodiscard]] std::expected<bool, StarException> send_next(PacketSocket& socket);

    bool empty() const noexcept {
        return groups.empty();
    }
};

// Interface for bidirectional communication using NetPackets, based around a
// simple non-blocking polling interface.  Communication is assumed to be done
// via write_data() and read_data(), and any delay in calling write_data or
// read_data may translate directly into increased latency.
class PacketSocket {
public:
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<PacketSocket>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<PacketSocket>();
    }

    virtual ~PacketSocket() = default;

    virtual bool is_open() const = 0;
    virtual void close() = 0;

    // Takes all packets from the given list and queues them for sending.
    [[nodiscard]] virtual std::expected<void, StarException>
    send_packets(List<std::shared_ptr<Packet>> packets) = 0;
    // Optional split path for asynchronous connection senders. Sockets that
    // return true serialize payloads before acceptance and complete framing and
    // compression in send_prepared on their worker thread. Other sockets keep
    // the synchronous send_packets path.
    virtual bool supports_prepared_send() const noexcept;
    [[nodiscard]] virtual std::expected<PreparedPacketBatch, StarException>
    prepare_packets(List<std::shared_ptr<Packet>> packets);
    // encodeStreamNow compresses a pending plain tail through the stateful
    // stream codec immediately instead of leaving it for the I/O poller.
    [[nodiscard]] virtual std::expected<void, StarException>
    send_prepared(PreparedPacketBatch const& batch, bool encodeStreamNow = false);

    // Approximate wire bytes buffered inside the socket and not yet written.
    virtual std::size_t pending_send_bytes() const {
        return 0;
    }
    // Receives any packets from the incoming queue, if available
    [[nodiscard]] virtual std::expected<List<std::shared_ptr<Packet>>, StarException>
    receive_packets() = 0;

    // Returns true if any sent packets on the queue are still not completely
    // written.
    virtual bool sent_packets_pending() const = 0;

    // Write all data possible without blocking, returns true if any data was
    // actually written.
    [[nodiscard]] virtual std::expected<bool, StarException> write_data() = 0;
    // An occupied shard gives each remote peer one byte budget per turn.
    // A datagram may exceed a nonzero budget only to send the first message.
    [[nodiscard]] virtual std::expected<bool, StarException>
    write_data_bounded(std::size_t byteBudget) {
        if (!byteBudget)
            return false;
        return write_data();
    }
    // Read all data available without blocking, returns true if any data was
    // actually received.
    [[nodiscard]] virtual std::expected<bool, StarException> read_data() = 0;

    // Called after a nonblocking I/O attempt found no complete packet / pending
    // output. May return spuriously; callers retry I/O before checking the deadline.
    // Safe concurrently with close(), and never holds the caller's connection lock.
    [[nodiscard]] virtual std::expected<void, StarException>
    wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) = 0;

    // Should return incoming / outgoing packet stats, if they are tracked.
    // Default implementations return nothing.
    virtual std::optional<PacketStats> incoming_stats() const;
    virtual std::optional<PacketStats> outgoing_stats() const;

    virtual void set_net_rules(NetCompatibilityRules netRules);
    virtual NetCompatibilityRules net_rules() const;
private:
    NetCompatibilityRules netRules_;
};

class CompressedPacketSocket : public PacketSocket {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<CompressedPacketSocket, PacketSocket>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<CompressedPacketSocket>();
    }

    ~CompressedPacketSocket() override = default;

    virtual void set_compression_stream_enabled(bool enabled);
    virtual bool compression_stream_enabled() const;

    // Directional transport negotiation, independent of the packet layout.
    static constexpr char WORLD_START_FRAGMENTS_CAPABILITY[] = "asterboundWorldStartFragmentsV2";
    static constexpr char WORLD_PROPERTY_DELTA_CAPABILITY[] = "asterboundWorldPropertyDeltaV1";
    void enable_property_deltas();
    // Only the server's ordered queue may advance a baseline at admission.
    [[nodiscard]] std::expected<PreparedPacketBatch, StarException>
    prepare_ordered(List<std::shared_ptr<Packet>> packets);
    void enable_world_start_send() noexcept {
        worldStartSend_ = true;
    }
    void enable_world_start_receive() noexcept {
        worldStartReceive_ = true;
    }
    bool world_start_send_enabled() const noexcept {
        return worldStartSend_;
    }
private:
    friend struct SocketTestAccess;

    bool useCompressionStream_ = false;
    bool worldStartSend_ = false;
    bool worldStartReceive_ = false;
    struct PropertyHistory;
    std::shared_ptr<PropertyHistory> propertyHistory_;
    struct IncomingWorld {
        ~IncomingWorld();
        [[nodiscard]] std::expected<void, StarException>
        consume(std::span<char const> chunk, bool last, NetCompatibilityRules rules);

        std::chrono::steady_clock::time_point deadline =
            std::chrono::steady_clock::now() + PreparedPacketBatch::WORLD_TRANSFER_TIMEOUT;
        std::uint64_t offset = 0;
        std::shared_ptr<Packet> packet;
    private:
        [[nodiscard]] std::expected<std::size_t, StarException> read_(std::span<char> output);

        std::span<char const> input_;
        bool final_ = false;
        std::binary_semaphore ready_{0};
        std::binary_semaphore consumed_{0};
        std::expected<void, StarException> decoded_;
        // Joins before destruction of the state borrowed by the reader.
        ThreadFunction<void> reader_;
    };
protected:
    static constexpr std::size_t WORLD_FRAGMENT_HEADER = PreparedPacketBatch::WORLD_HEADER_BYTES;
    static constexpr std::size_t WORLD_FRAGMENT_LIMIT =
        WORLD_FRAGMENT_HEADER + PreparedPacketBatch::WORLD_CHUNK_BYTES;
    std::unique_ptr<IncomingWorld> incomingWorld_;

    bool world_start_receive_enabled() const noexcept {
        return worldStartReceive_;
    }

    bool world_start_expired() const {
        return incomingWorld_ && std::chrono::steady_clock::now() >= incomingWorld_->deadline;
    }
    [[nodiscard]] std::expected<void, StarException> restore_properties(Packet& packet);
    [[nodiscard]] std::expected<void, StarException> check_world_frame(PacketType type);
    [[nodiscard]] std::expected<void, StarException>
    receive_world_fragment(std::span<char const> payload, List<std::shared_ptr<Packet>>& packets);

    // Direct users (without UniverseConnectionServer) also advance a large
    // entry only as write_data drains its predecessor.
    Deque<PreparedPacketBatch> directQueue_;
    [[nodiscard]] std::expected<void, StarException> queue_direct_(PreparedPacketBatch batch);
    [[nodiscard]] std::expected<void, StarException> pump_direct_();
    void note_direct_write_();
    [[nodiscard]] std::expected<void, StarException> initialize_compression();
    std::optional<CompressionStream> compressionStream;
    std::optional<DecompressionStream> decompressionStream;

    ByteArray codecScratch;
};

// PacketSocket for local communication.
class LocalPacketSocket : public PacketSocket {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    struct Pipe;
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LocalPacketSocket, PacketSocket>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<LocalPacketSocket>();
    }

    static std::pair<std::unique_ptr<LocalPacketSocket>, std::unique_ptr<LocalPacketSocket>>
    open_pair();
    LocalPacketSocket(ConstructionKey, std::shared_ptr<Pipe> incomingPipe,
                      std::weak_ptr<Pipe> outgoingPipe);
    ~LocalPacketSocket() override;

    bool is_open() const override;
    void close() override;

    [[nodiscard]] std::expected<void, StarException>
    send_packets(List<std::shared_ptr<Packet>> packets) override;
    [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
    receive_packets() override;

    bool sent_packets_pending() const override;

    // write / read for local sockets is actually a no-op, send_packets places
    // packets directly in the incoming queue of the paired local socket.
    [[nodiscard]] std::expected<bool, StarException> write_data() override;
    [[nodiscard]] std::expected<bool, StarException> read_data() override;
    [[nodiscard]] std::expected<void, StarException>
    wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) override;
private:
    struct Pipe {
        std::mutex mutex;
        std::condition_variable ready;
        List<std::shared_ptr<Packet>> queue;
        bool open = true;
        bool peerOpen = true;
    };

    std::shared_ptr<Pipe> incomingPipe_;
    std::weak_ptr<Pipe> outgoingPipe_;
};

// Wraps a TCP socket into a PacketSocket.
class TcpPacketSocket : public CompressedPacketSocket {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TcpPacketSocket, CompressedPacketSocket>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<TcpPacketSocket>();
    }

    [[nodiscard]] static std::expected<std::unique_ptr<TcpPacketSocket>, StarException>
    open(Logger& logger, std::unique_ptr<TcpSocket> socket);
    TcpPacketSocket(ConstructionKey, Logger& logger, std::unique_ptr<TcpSocket> socket);

    bool is_open() const override;
    void close() override;

    [[nodiscard]] std::expected<void, StarException>
    send_packets(List<std::shared_ptr<Packet>> packets) override;
    bool supports_prepared_send() const noexcept override;
    [[nodiscard]] std::expected<PreparedPacketBatch, StarException>
    prepare_packets(List<std::shared_ptr<Packet>> packets) override;
    [[nodiscard]] std::expected<void, StarException>
    send_prepared(PreparedPacketBatch const& batch, bool encodeStreamNow = false) override;
    std::size_t pending_send_bytes() const override;
    [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
    receive_packets() override;

    bool sent_packets_pending() const override;

    [[nodiscard]] std::expected<bool, StarException> write_data() override;
    [[nodiscard]] std::expected<bool, StarException>
    write_data_bounded(std::size_t byteBudget) override;
    [[nodiscard]] std::expected<bool, StarException> read_data() override;
    [[nodiscard]] std::expected<void, StarException>
    wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) override;

    std::optional<PacketStats> incoming_stats() const override;
    std::optional<PacketStats> outgoing_stats() const override;
private:
    friend struct SocketTestAccess;

    [[nodiscard]] std::expected<void, StarException> prepare_write_();
    [[nodiscard]] std::expected<bool, StarException>
    finish_write_(std::size_t compressedConsumed, std::size_t plainConsumed,
                  std::expected<void, StarException> written);

    // A send consumes its returned prefix; zero means no more room this turn.
    [[nodiscard]] std::expected<bool, StarException>
    write_data_(auto&& send, std::size_t byteBudget = std::numeric_limits<std::size_t>::max()) {
        if (!byteBudget || !is_open())
            return false;
        auto drain = [&](std::span<char const> buffer, std::size_t& consumed,
                         bool compressed) -> std::expected<void, StarException> {
            while (byteBudget && consumed < buffer.size()) {
                auto length = std::min(byteBudget, buffer.size() - consumed);
                auto written = send(*socket_, buffer.subspan(consumed, length));
                if (!written)
                    return std::unexpected(std::move(written.error()));
                if (*written == 0)
                    break;
                consumed += *written;
                byteBudget -= *written;
                if (compressed)
                    outgoingStats_.mix(*written);
            }
            return {};
        };
        std::size_t compressedConsumed = 0;
        std::size_t plainConsumed = 0;
        auto written = prepare_write_();
        if (written)
            written = drain(compressedOutputBuffer_.span(), compressedConsumed, true);
        // Even after a mode change, no plain byte may overtake the compressed tail.
        if (written && compressedConsumed == compressedOutputBuffer_.span().size())
            written = drain(outputBuffer_.span(), plainConsumed, false);
        return finish_write_(compressedConsumed, plainConsumed, std::move(written));
    }

    Logger& logger_;
    std::unique_ptr<TcpSocket> socket_;

    PacketStatCollector incomingStats_;
    PacketStatCollector outgoingStats_;
    // Repeated budgeted sends must not move the entire unsent tail every turn.
    struct OutputBuffer {
        ByteArray bytes;
        std::size_t head = 0;

        std::span<char const> span() const {
            return bytes.span().subspan(head);
        }
        void consume(std::size_t count) {
            head += count;
            if (head >= bytes.size() - head) {
                bytes.remove_prefix(head);
                head = 0;
            }
        }
    };
    OutputBuffer outputBuffer_;
    ByteArray inputBuffer_;
    OutputBuffer compressedOutputBuffer_;
    ByteArray compressedInput_;
    bool decompressionPending_ = false;
};

// Wraps a P2PSocket into a PacketSocket
class P2PPacketSocket : public CompressedPacketSocket {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<P2PPacketSocket, CompressedPacketSocket>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<P2PPacketSocket>();
    }

    [[nodiscard]] static std::expected<std::unique_ptr<P2PPacketSocket>, StarException>
    open(Logger& logger, std::unique_ptr<P2PSocket> socket);
    P2PPacketSocket(ConstructionKey, Logger& logger, std::unique_ptr<P2PSocket> socket);

    bool is_open() const override;
    void close() override;

    [[nodiscard]] std::expected<void, StarException>
    send_packets(List<std::shared_ptr<Packet>> packets) override;
    bool supports_prepared_send() const noexcept override;
    [[nodiscard]] std::expected<PreparedPacketBatch, StarException>
    prepare_packets(List<std::shared_ptr<Packet>> packets) override;
    [[nodiscard]] std::expected<void, StarException>
    send_prepared(PreparedPacketBatch const& batch, bool encodeStreamNow = false) override;
    std::size_t pending_send_bytes() const override;
    [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
    receive_packets() override;

    bool sent_packets_pending() const override;

    [[nodiscard]] std::expected<bool, StarException> write_data() override;
    [[nodiscard]] std::expected<bool, StarException>
    write_data_bounded(std::size_t byteBudget) override;
    [[nodiscard]] std::expected<bool, StarException> read_data() override;
    [[nodiscard]] std::expected<void, StarException>
    wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) override;

    std::optional<PacketStats> incoming_stats() const override;
    std::optional<PacketStats> outgoing_stats() const override;
private:
    Logger& logger_;
    std::unique_ptr<P2PSocket> socket_;
    std::mutex waitMutex_;
    std::condition_variable waitCondition_;
    bool closed_ = false;

    PacketStatCollector incomingStats_;
    PacketStatCollector outgoingStats_;
    Deque<ByteArray> outputMessages_;
    Deque<ByteArray> inputMessages_;
    std::size_t outputMessageBytes_ = 0;
};

}  // namespace Star

export module star.net_packet_socket;

export namespace Star {
using ::Star::PreparedPacketBatch;
using ::Star::PacketStats;
using ::Star::PacketStatCollector;
using ::Star::CompressedPacketSocket;
using ::Star::PacketSocket;
using ::Star::LocalPacketSocket;
using ::Star::TcpPacketSocket;
using ::Star::P2PPacketSocket;
}  // namespace Star
