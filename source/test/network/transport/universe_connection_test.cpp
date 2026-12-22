#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

import std;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.compression;
import star.data_stream;
import star.data_stream_devices;
import star.engine_kernel;
import star.execution;
import star.format;
import star.game_test;
import star.game_types;
import star.host_address;
import star.io_device;
import star.list;
import star.logging;
import star.net_compatibility;
import star.net_packet_socket;
import star.net_packets;
import star.p2p_networking_service;
import star.root;
import star.socket;
import star.string;
import star.tcp;
import star.test_transport;
import star.thread;
import star.unique_function;
import star.universe_connection;
import star.version;
import star.worker_pool;
import star.zstd_compression;

#include "gtest/gtest.h"

#ifdef STAR_TEST_WRAP_PTHREAD_CREATE
#include <pthread.h>
#include <errno.h>
#include <unistd.h>

namespace {
thread_local int gThreadStartsBeforeFailure = -1;
thread_local std::optional<std::reference_wrapper<std::atomic<unsigned>>> gCompletedInjectedThreads;

struct InjectedThreadStart {
    void* (*function)(void*);
    void* argument;
    std::reference_wrapper<std::atomic<unsigned>> completed;
};
}  // namespace

extern "C" int __real_pthread_create(pthread_t*, pthread_attr_t const*, void* (*)(void*), void*);

extern "C" int __wrap_pthread_create(pthread_t* thread, pthread_attr_t const* attributes,
                                     void* (*function)(void*), void* argument) {
    if (gThreadStartsBeforeFailure < 0)
        return __real_pthread_create(thread, attributes, function, argument);
    if (gThreadStartsBeforeFailure-- == 0) {
        gThreadStartsBeforeFailure = -1;
        return EAGAIN;
    }
    auto start = std::unique_ptr<InjectedThreadStart>(
        new (std::nothrow) InjectedThreadStart{function, argument, *gCompletedInjectedThreads});
    if (!start) {
        gThreadStartsBeforeFailure = -1;
        return EAGAIN;
    }
    auto run = [](void* argument) -> void* {
        std::unique_ptr<InjectedThreadStart> start(static_cast<InjectedThreadStart*>(argument));
        auto result = start->function(start->argument);
        ++start->completed.get();
        return result;
    };
    int result = __real_pthread_create(thread, attributes, run, start.get());
    if (result == 0)
        start.release();
    return result;
}
#endif

using namespace Star;

unsigned const PACKET_COUNT = 20;
std::uint16_t const SERVER_PORT = 55555;

unsigned const NUM_LOCAL_A_SYNC_CONNECTIONS = 5;
unsigned const NUM_REMOTE_A_SYNC_CONNECTIONS = 5;
unsigned const A_SYNC_SLEEP_MILLIS = 5;

unsigned const NUM_LOCAL_SYNC_CONNECTIONS = 5;
unsigned const NUM_REMOTE_SYNC_CONNECTIONS = 5;
unsigned const SYNC_WAIT_MILLIS = 10000;

class ASyncClientThread : public Thread {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<ASyncClientThread>, StarException>
    create(UniverseConnection conn) {
        auto client = std::unique_ptr<ASyncClientThread>(new ASyncClientThread(std::move(conn)));
        auto started = client->start();
        if (!started)
            return std::unexpected(std::move(started.error()));
        return client;
    }

    ~ASyncClientThread() override {
        auto joined = join();
        EXPECT_TRUE(joined);
    }

    [[nodiscard]] std::expected<void, StarException> run() override {
        auto result = run_connection_();
        if (!result)
            ADD_FAILURE() << result.error().what();
        return result;
    }
private:
    [[nodiscard]] std::expected<void, StarException> run_connection_() {
        unsigned read = 0;
        unsigned written = 0;
        while (read < PACKET_COUNT || written < PACKET_COUNT) {
            auto received = connection_.receive();
            if (!received)
                return std::unexpected(std::move(received.error()));
            if (read < PACKET_COUNT) {
                auto packet = connection_.pull_single();
                if (!packet)
                    return std::unexpected(std::move(packet.error()));
                if (*packet) {
                    auto request = convert<ProtocolRequestPacket>(*packet);
                    if (!request)
                        return std::unexpected(std::move(request.error()));
                    EXPECT_EQ((*request)->requestProtocolVersion, read);
                    ++read;
                }
            }
            if (written < PACKET_COUNT) {
                auto pushed = connection_.push({std::make_shared<ProtocolRequestPacket>(written)});
                if (!pushed)
                    return std::unexpected(std::move(pushed.error()));
                ++written;
            }
            auto sent = connection_.send();
            if (!sent)
                return std::unexpected(std::move(sent.error()));
            std::this_thread::sleep_for(std::chrono::milliseconds(A_SYNC_SLEEP_MILLIS));
            if (!connection_.is_open())
                break;
        }
        EXPECT_EQ(PACKET_COUNT, read);
        EXPECT_EQ(PACKET_COUNT, written);
        connection_.close();
        auto packets = connection_.pull();
        if (!packets)
            return std::unexpected(std::move(packets.error()));
        EXPECT_TRUE(packets->empty());
        return {};
    }
private:
    ASyncClientThread(UniverseConnection conn)
        : Thread("UniverseConnectionTestClientThread"),
          connection_(std::move(conn)) {}

    UniverseConnection connection_;
};

class SyncClientThread : public Thread {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<SyncClientThread>, StarException>
    create(UniverseConnection conn) {
        auto client = std::unique_ptr<SyncClientThread>(new SyncClientThread(std::move(conn)));
        auto started = client->start();
        if (!started)
            return std::unexpected(std::move(started.error()));
        return client;
    }

    ~SyncClientThread() override {
        auto joined = join();
        EXPECT_TRUE(joined);
    }

    [[nodiscard]] std::expected<void, StarException> run() override {
        auto result = run_connection_();
        if (!result)
            ADD_FAILURE() << result.error().what();
        return result;
    }
private:
    [[nodiscard]] std::expected<void, StarException> run_connection_() {
        for (unsigned i = 0; i < PACKET_COUNT; ++i) {
            auto pushed = connection_.push_single(std::make_shared<ProtocolRequestPacket>(i));
            if (!pushed)
                return std::unexpected(std::move(pushed.error()));
            auto sent = connection_.send_all(SYNC_WAIT_MILLIS);
            if (!sent)
                return std::unexpected(std::move(sent.error()));
            EXPECT_TRUE(*sent);
            auto received = connection_.receive_any(SYNC_WAIT_MILLIS);
            if (!received)
                return std::unexpected(std::move(received.error()));
            EXPECT_TRUE(*received);
            auto packet = connection_.pull_single();
            if (!packet)
                return std::unexpected(std::move(packet.error()));
            auto request = convert<ProtocolRequestPacket>(*packet);
            if (!request)
                return std::unexpected(std::move(request.error()));
            EXPECT_EQ((*request)->requestProtocolVersion, i);
            if (!connection_.is_open())
                break;
        }
        connection_.close();
        auto packets = connection_.pull();
        if (!packets)
            return std::unexpected(std::move(packets.error()));
        EXPECT_TRUE(packets->empty());
        return {};
    }
private:
    SyncClientThread(UniverseConnection conn)
        : Thread("UniverseConnectionTestClientThread"),
          connection_(std::move(conn)) {}

    UniverseConnection connection_;
};

const GameTestRegistration
    UNIVERSE_CONNECTIONS_ALL("UniverseConnections", "All", [](GameTest& fixture) {
        auto& logger = fixture.root().logger();
        auto server =
            UniverseConnectionServer::create(logger,
                                             [](UniverseConnectionServer& server,
                                                ConnectionId clientId,
                                                List<std::shared_ptr<::Star::Packet>> packets)
                                                 -> std::expected<void, StarException> {
                                                 return server.send_packets(clientId,
                                                                            std::move(packets));
                                             });
        ASSERT_TRUE(server) << server.error().what();

        ConnectionId clientId = SERVER_CONNECTION_ID;
        auto tcpServer =
            TcpServer::create(logger, HostAddressWithPort(HostAddress::localhost(), SERVER_PORT));
        ASSERT_TRUE(tcpServer) << tcpServer.error().what();
        auto acceptCallback =
            (*tcpServer)
                ->set_accept_callback([&logger, &server,
                                       &clientId](std::unique_ptr<::Star::TcpSocket> socket)
                                          -> std::expected<void, StarException> {
                    auto packetSocket = TcpPacketSocket::open(logger, std::move(socket));
                    if (!packetSocket)
                        return std::unexpected(std::move(packetSocket.error()));
                    return (*server)->add_connection(++clientId,
                                                     UniverseConnection(std::move(*packetSocket)));
                });
        ASSERT_TRUE(acceptCallback) << acceptCallback.error().what();

        List<std::unique_ptr<ASyncClientThread>> localASyncClients;
        for (unsigned i = 0; i < NUM_LOCAL_A_SYNC_CONNECTIONS; ++i) {
            auto pair = LocalPacketSocket::open_pair();
            ASSERT_TRUE(
                (*server)->add_connection(++clientId, UniverseConnection(std::move(pair.first))));
            auto client = ASyncClientThread::create(UniverseConnection(std::move(pair.second)));
            ASSERT_TRUE(client) << client.error().what();
            localASyncClients.push_back(std::move(*client));
        }

        List<std::unique_ptr<SyncClientThread>> localSyncClients;
        for (unsigned i = 0; i < NUM_LOCAL_SYNC_CONNECTIONS; ++i) {
            auto pair = LocalPacketSocket::open_pair();
            ASSERT_TRUE(
                (*server)->add_connection(++clientId, UniverseConnection(std::move(pair.first))));
            auto client = SyncClientThread::create(UniverseConnection(std::move(pair.second)));
            ASSERT_TRUE(client) << client.error().what();
            localSyncClients.push_back(std::move(*client));
        }

        List<std::unique_ptr<ASyncClientThread>> remoteASyncClients;
        for (unsigned i = 0; i < NUM_REMOTE_A_SYNC_CONNECTIONS; ++i) {
            auto socket = TcpSocket::connect_to({HostAddress::localhost(), SERVER_PORT});
            ASSERT_TRUE(socket) << socket.error().what();
            auto packetSocket = TcpPacketSocket::open(logger, std::move(*socket));
            ASSERT_TRUE(packetSocket) << packetSocket.error().what();
            auto client = ASyncClientThread::create(UniverseConnection(std::move(*packetSocket)));
            ASSERT_TRUE(client) << client.error().what();
            remoteASyncClients.push_back(std::move(*client));
        }

        List<std::unique_ptr<SyncClientThread>> remoteSyncClients;
        for (unsigned i = 0; i < NUM_REMOTE_SYNC_CONNECTIONS; ++i) {
            auto socket = TcpSocket::connect_to({HostAddress::localhost(), SERVER_PORT});
            ASSERT_TRUE(socket) << socket.error().what();
            auto packetSocket = TcpPacketSocket::open(logger, std::move(*socket));
            ASSERT_TRUE(packetSocket) << packetSocket.error().what();
            auto client = SyncClientThread::create(UniverseConnection(std::move(*packetSocket)));
            ASSERT_TRUE(client) << client.error().what();
            remoteSyncClients.push_back(std::move(*client));
        }

        for (auto& c : localASyncClients)
            EXPECT_TRUE(c->join());

        for (auto& c : remoteASyncClients)
            EXPECT_TRUE(c->join());

        for (auto& c : localSyncClients)
            EXPECT_TRUE(c->join());

        for (auto& c : remoteSyncClients)
            EXPECT_TRUE(c->join());

        EXPECT_TRUE((*tcpServer)->stop());
        (*server)->remove_all_connections();
    });

namespace {

template <typename Predicate>
bool wait_for_test_condition(Predicate&& predicate, std::chrono::milliseconds timeout) {
    auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        if (predicate())
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return predicate();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

namespace {

struct PacketDatagramWire {
    List<ByteArray> messages;
    std::size_t nextReceive = 0;
    std::size_t sendLimit = 1;
};

class DatagramLoopback final : public P2PSocket {
public:
    explicit DatagramLoopback(PacketDatagramWire& wire) : wire_(wire) {}

    bool is_open() override {
        return true;
    }

    std::expected<bool, StarException> send_message(ByteArray const& message) override {
        if (wire_.messages.size() == wire_.sendLimit)
            return false;
        wire_.messages.push_back(message);
        return true;
    }

    std::expected<std::optional<ByteArray>, StarException> receive_message() override {
        if (wire_.nextReceive == wire_.messages.size())
            return std::nullopt;
        return std::optional<ByteArray>(wire_.messages[wire_.nextReceive++]);
    }
private:
    PacketDatagramWire& wire_;
};

}  // namespace

const GameTestRegistration P2P_BATCH_PUBLICATION(
    "UniverseConnections", "P2PBatchWireModesOrderAndFailureRollback", [](GameTest& fixture) {
        for (bool streaming : {false, true}) {
            std::string_view mode = streaming ? "P2P streaming" : "P2P legacy";
            PacketDatagramWire wire;
            auto transport = P2PPacketSocket::open(fixture.root().logger(),
                                                   std::make_unique<DatagramLoopback>(wire));
            if (!fixture.check(bool(transport), transport ? mode : transport.error().what()))
                return;
            auto& socket = **transport;
            socket.set_compression_stream_enabled(streaming);
            socket.set_net_rules(LEGACY_VERSION);

            auto first = std::make_shared<ProtocolRequestPacket>(70);
            auto plain = std::make_shared<ProtocolRequestPacket>(71);
            plain->set_compression_mode(PacketCompressionMode::Disabled);
            auto forcedOne = std::make_shared<ProtocolRequestPacket>(72);
            auto forcedTwo = std::make_shared<ProtocolRequestPacket>(73);
            forcedOne->set_compression_mode(PacketCompressionMode::Enabled);
            forcedTwo->set_compression_mode(PacketCompressionMode::Enabled);
            auto small = std::make_shared<WorldClientStateUpdatePacket>(ByteArray(63, 'a'));
            auto separatorOne = std::make_shared<ProtocolRequestPacket>(74);
            auto large = std::make_shared<WorldClientStateUpdatePacket>(ByteArray(64, 'a'));
            auto separatorTwo = std::make_shared<ProtocolRequestPacket>(75);
            ByteArray noiseBytes(64, 0);
            std::uint32_t randomBits = 0x12345678;
            for (auto& byte : noiseBytes) {
                randomBits ^= randomBits << 13;
                randomBits ^= randomBits >> 17;
                randomBits ^= randomBits << 5;
                byte = static_cast<char>(randomBits);
            }
            auto noise = std::make_shared<WorldClientStateUpdatePacket>(std::move(noiseBytes));

            // A failing second group must neither publish its valid prefix nor advance
            // the streaming encoder past bytes the receiver will never see.
            if (!fixture.check(bool(socket.send_packets({first})),
                               Star::format("{} queues the first datagram", mode)))
                return;
            if (!fixture.check(!socket.send_packets({std::make_shared<ProtocolRequestPacket>(99),
                                                     std::make_shared<StepUpdatePacket>(-1.0)}),
                               Star::format("{} rejects the failing second batch", mode)))
                return;
            List<std::shared_ptr<Packet>> batch{plain,        forcedOne, forcedTwo,    small,
                                                separatorOne, large,     separatorTwo, noise};
            if (!fixture.check(bool(socket.send_packets(batch)),
                               Star::format("{} appends the next valid batch", mode)))
                return;

            if (!fixture.check(socket.write_data() == true && wire.messages.size() == 1u,
                               Star::format("{} sends one datagram before backpressure", mode)))
                return;
            fixture.check(socket.sent_packets_pending() && socket.write_data() == false,
                          Star::format("{} retains unsent datagrams while blocked", mode));
            wire.sendLimit = std::numeric_limits<std::size_t>::max();
            if (!fixture.check(socket.write_data() == true && !socket.sent_packets_pending(),
                               Star::format("{} drains the pending datagrams in full", mode)))
                return;

            List<ByteArray> expectedFrames;
            auto appendExpectedFrame = [&](List<std::shared_ptr<Packet>> packets,
                                           bool compressed = false) -> bool {
                DataStreamBuffer payload;
                payload.set_stream_compatibility_version(LEGACY_VERSION);
                for (auto const& packet : packets)
                    if (!fixture.check(bool(packet->write(payload)), "encode expected P2P payload"))
                        return false;
                DataStreamBuffer frame;
                if (!fixture.check(frame.write(packets.front()->type()) && frame.write(compressed),
                                   "encode expected P2P datagram header"))
                    return false;
                if (compressed) {
                    auto encoded = compress(payload.span());
                    if (!fixture.check(bool(encoded), encoded ? "compress expected P2P payload"
                                                              : encoded.error().what()))
                        return false;
                    if (!fixture.check(bool(frame.write_data(encoded->span())),
                                       "append expected compressed P2P payload"))
                        return false;
                } else {
                    if (!fixture.check(bool(frame.write_data(payload.span())),
                                       "append expected plain P2P payload"))
                        return false;
                }
                expectedFrames.push_back(frame.take_data());
                return true;
            };
            if (!appendExpectedFrame({first}))
                return;
            if (streaming) {
                if (!appendExpectedFrame({plain, forcedOne, forcedTwo}))
                    return;
            } else {
                if (!appendExpectedFrame({plain}) ||
                    !appendExpectedFrame({forcedOne, forcedTwo}, true))
                    return;
            }
            // The small group is exactly 64 serialized bytes; compressing the noisy
            // group above that threshold would make it larger.
            if (!appendExpectedFrame({small}) || !appendExpectedFrame({separatorOne}) ||
                !appendExpectedFrame({large}, !streaming) || !appendExpectedFrame({separatorTwo}) ||
                !appendExpectedFrame({noise}))
                return;
            if (!fixture.check(wire.messages.size() == expectedFrames.size(),
                               Star::format("{} preserves datagram boundaries", mode)))
                return;
            if (streaming) {
                auto decoder = DecompressionStream::create();
                if (!fixture.check(bool(decoder), decoder ? mode : decoder.error().what()))
                    return;
                for (std::size_t i = 0; i < wire.messages.size(); ++i) {
                    auto frame = decoder->decompress(wire.messages[i].span());
                    if (!fixture.check(bool(frame), frame ? mode : frame.error().what()))
                        return;
                    fixture.check(*frame == expectedFrames[i],
                                  Star::format("{} wire datagram {}", mode, i));
                }
            } else {
                fixture.check(wire.messages == expectedFrames,
                              "P2P legacy matches the expected wire datagrams");
            }

            if (!fixture.check(socket.read_data() == true,
                               Star::format("{} receives the queued datagrams", mode)))
                return;
            auto packets = socket.receive_packets();
            if (!fixture.check(bool(packets), packets ? mode : packets.error().what()))
                return;
            List<std::shared_ptr<Packet>> original{first};
            original.append_range(std::move(batch));
            if (!fixture.check(packets->size() == original.size(),
                               Star::format("{} decodes every committed packet", mode)))
                return;
            DataStreamBuffer written;
            DataStreamBuffer received;
            written.set_stream_compatibility_version(LEGACY_VERSION);
            received.set_stream_compatibility_version(LEGACY_VERSION);
            for (std::size_t i = 0; i < original.size(); ++i) {
                fixture.check((*packets)[i]->type() == original[i]->type(),
                              Star::format("{} packet {} type", mode, i));
                if (!fixture.check(original[i]->write(written) && (*packets)[i]->write(received),
                                   Star::format("{} serializes packet {} for comparison", mode, i)))
                    return;
                fixture.check(received.data() == written.data(),
                              Star::format("{} packet {} payload", mode, i));
                written.clear();
                received.clear();
            }
        }
    });

}  // namespace

const GameTestRegistration SHARD_SEND_BUDGET_ISOLATES_STALLED_DATAGRAMS(
    "UniverseConnections", "ShardSendBudgetIsolatesStalledDatagrams", [](GameTest& fixture) {
        PacketDatagramWire stalled;
        stalled.sendLimit = 0;
        PacketDatagramWire healthy;
        healthy.sendLimit = 3;
        List<List<std::shared_ptr<Packet>>> deliveries;
        std::atomic<std::size_t> delivered = 0;
        UniverseConnectionServer::SendLimits limits;
        limits.writeBudgetBytes = 1;  // One complete oversize datagram, never a partial frame.
        limits.highWatermarkBytes = 1;
        limits.lowWatermarkBytes = 0;
        limits.hardLimitBytes = 1024;
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [&](UniverseConnectionServer&, ConnectionId id,
                List<std::shared_ptr<Packet>> packets) -> std::expected<void, StarException> {
                if (id != 2)
                    return std::unexpected(StarException("Stalled datagram was sent"));
                deliveries.push_back(std::move(packets));
                delivered += deliveries.back().size();
                return {};
            },
            1, limits);
        ASSERT_TRUE(server) << server.error().what();
        auto slow = P2PPacketSocket::open(fixture.root().logger(),
                                          std::make_unique<DatagramLoopback>(stalled));
        ASSERT_TRUE(slow) << slow.error().what();
        ASSERT_TRUE((*server)->add_connection(1, UniverseConnection(std::move(*slow))));
        ASSERT_TRUE((*server)->enqueue_packet(1, std::make_shared<ProtocolRequestPacket>(81)));
        ASSERT_TRUE(wait_for_test_condition(
            [&] {
                auto status = (*server)->connection_status(1);
                return status && status->open && status->sendPaused;
            },
            std::chrono::seconds(2)));
        ASSERT_TRUE((*server)->enqueue_packet(1, std::make_shared<ProtocolRequestPacket>(82)));

        // An already framed tail cannot bypass admission by arriving via
        // handoff instead of enqueue_packet. The rejected ID remains usable.
        auto oversized = P2PPacketSocket::open(fixture.root().logger(),
                                               std::make_unique<DatagramLoopback>(healthy));
        ASSERT_TRUE(oversized) << oversized.error().what();
        auto large = std::make_shared<WorldParametersUpdatePacket>(ByteArray(2048, 'p'));
        large->set_compression_mode(PacketCompressionMode::Disabled);
        ASSERT_TRUE((*oversized)->send_packets({large}));
        EXPECT_FALSE((*server)->add_connection(2, UniverseConnection(std::move(*oversized))));
        EXPECT_FALSE((*server)->has_connection(2));

        auto fast = P2PPacketSocket::open(fixture.root().logger(),
                                          std::make_unique<DatagramLoopback>(healthy));
        ASSERT_TRUE(fast) << fast.error().what();
        // Pre-frame three independent messages, so one unrestricted poll
        // would deliver all three in the same receive callback.
        for (VersionNumber version : {91u, 92u, 93u})
            ASSERT_TRUE((*fast)->send_packets({std::make_shared<ProtocolRequestPacket>(version)}));
        ASSERT_EQ((*fast)->write_data_bounded(0), false);
        ASSERT_TRUE((*server)->add_connection(2, UniverseConnection(std::move(*fast))));
        ASSERT_TRUE(
            wait_for_test_condition([&] { return delivered == 3; }, std::chrono::seconds(2)));
        auto returned = (*server)->remove_connection(1);
        ASSERT_TRUE(returned) << returned.error().what();
        ASSERT_TRUE((*server)->close());
        ASSERT_EQ(deliveries.size(), 3u);
        for (std::size_t i = 0; i < deliveries.size(); ++i) {
            ASSERT_EQ(deliveries[i].size(), 1u);
            auto packet = as<ProtocolRequestPacket>(deliveries[i].front());
            ASSERT_TRUE(packet);
            EXPECT_EQ(packet->requestProtocolVersion, 91u + i);
        }

        // Both the buffered wire tail and the paused, unframed batch
        // transfer to the caller in their original order.
        EXPECT_TRUE(stalled.messages.empty());
        stalled.sendLimit = 2;
        ASSERT_EQ(returned->send_all(0), true);
        ASSERT_EQ(returned->receive_any(0), true);
        EXPECT_EQ(connection_test_version(*returned), 81u);
        EXPECT_EQ(connection_test_version(*returned), 82u);
        EXPECT_EQ(returned->receive_any(0), false);
    });

const GameTestRegistration PREPARED_SEND_REJECTED_SCHEDULER(
    "UniverseConnections", "StoppedEncoderPreservesAcceptedBatches", [](GameTest& fixture) {
        ExecutionRuntime runtime("Retiring packet scheduler", 1);
        auto scheduler = runtime.scheduler();
        ASSERT_TRUE(scheduler) << scheduler.error().what();
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [](UniverseConnectionServer&, ConnectionId,
               List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> { return {}; },
            1, {}, *scheduler);
        ASSERT_TRUE(server) << server.error().what();
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto sender = TcpPacketSocket::open(fixture.root().logger(), std::move(pair->first));
        auto receiver = TcpPacketSocket::open(fixture.root().logger(), std::move(pair->second));
        ASSERT_TRUE(sender && receiver);
        ASSERT_TRUE((*server)->add_connection(1, UniverseConnection(std::move(*sender))));
        UniverseConnection client(std::move(*receiver));
        // Admission on a retired execution runtime completes inline with
        // Stopped. The head must not be lost or endlessly resubmitted.
        ASSERT_TRUE(runtime.finish());
        auto payload = ByteArray(4096, 'r');
        ASSERT_TRUE(
            (*server)->enqueue_packet(1, std::make_shared<WorldParametersUpdatePacket>(payload)));
        ASSERT_TRUE((*server)->enqueue_packet(1, std::make_shared<ProtocolRequestPacket>(97)));
        ASSERT_EQ(client.receive_any(2000), true);
        auto packet = client.pull_single();
        ASSERT_TRUE(packet);
        auto update = as<WorldParametersUpdatePacket>(*packet);
        ASSERT_TRUE(update);
        EXPECT_EQ(update->parametersData, payload);
        ASSERT_EQ(client.receive_any(2000), true);
        EXPECT_EQ(connection_test_version(client), 97u);
        ASSERT_TRUE((*server)->close());
    });

const GameTestRegistration PREPARED_TCP_STREAM_COMPRESSION_PRESERVES_ORDER(
    "UniverseConnections", "PreparedTcpStreamCompressionPreservesOrder", [](GameTest& fixture) {
        auto scheduler = fixture.root().kernel().execution().scheduler(ExecutionDomain::Cpu);
        ASSERT_TRUE(scheduler) << scheduler.error().what();
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [](UniverseConnectionServer&, ConnectionId,
               List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> { return {}; },
            1, UniverseConnectionServer::SendLimits{}, *scheduler);
        ASSERT_TRUE(server) << server.error().what();
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [clientSocket, serverSocket] = std::move(*pair);
        auto serverTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(serverSocket));
        ASSERT_TRUE(serverTransport) << serverTransport.error().what();
        auto clientTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(clientSocket));
        ASSERT_TRUE(clientTransport) << clientTransport.error().what();
        (*serverTransport)->set_compression_stream_enabled(true);
        (*clientTransport)->set_compression_stream_enabled(true);
        ASSERT_TRUE((*server)->add_connection(1, UniverseConnection(std::move(*serverTransport))));
        UniverseConnection client(std::move(*clientTransport));
        List<ByteArray> payloads{ByteArray(2048, 'a'), ByteArray(3072, 'b'), ByteArray(4096, 'c')};
        for (auto const& payload : payloads) {
            ASSERT_TRUE(
                (*server)->send_packets(1, {std::make_shared<ClientContextUpdatePacket>(payload)}));
        }
        for (auto const& payload : payloads) {
            ASSERT_EQ(client.receive_any(2000), true);
            auto packet = client.pull_single();
            ASSERT_TRUE(packet);
            auto update = convert<ClientContextUpdatePacket>(*packet);
            ASSERT_TRUE(update);
            EXPECT_EQ((*update)->updateData, payload);
        }
        EXPECT_TRUE(wait_for_test_condition(
            [&] {
                auto status = (*server)->connection_status(1);
                return status && status->open && status->pendingSendBytes == 0;
            },
            std::chrono::milliseconds(2000)));
        ASSERT_TRUE((*server)->close());
    });

const GameTestRegistration PREPARED_SEND_WATERMARKS_AND_HARD_LIMIT(
    "UniverseConnections", "PreparedSendWatermarksAndHardLimit", [](GameTest& fixture) {
        auto scheduler = fixture.root().kernel().execution().scheduler(ExecutionDomain::Cpu);
        ASSERT_TRUE(scheduler) << scheduler.error().what();
        UniverseConnectionServer::SendLimits limits;
        limits.lowWatermarkBytes = 4 * 1024;
        limits.highWatermarkBytes = 20 * 1024;
        limits.hardLimitBytes = 128 * 1024;
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [](UniverseConnectionServer&, ConnectionId,
               List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> { return {}; },
            1, limits, *scheduler);
        ASSERT_TRUE(server) << server.error().what();
        auto makePacket = [](std::size_t size, char fill) {
            auto packet = std::make_shared<WorldParametersUpdatePacket>(ByteArray(size, fill));
            packet->set_compression_mode(PacketCompressionMode::Disabled);
            return packet;
        };
        constexpr std::size_t CHUNK = 32 * 1024;
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [clientSocket, serverSocket] = std::move(*pair);
        ASSERT_TRUE(SocketTestAccess::set_buffer_size(*serverSocket, SO_SNDBUF, 4096));
        ASSERT_TRUE(SocketTestAccess::set_buffer_size(*clientSocket, SO_RCVBUF, 4096));
        auto serverTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(serverSocket));
        ASSERT_TRUE(serverTransport) << serverTransport.error().what();
        auto clientTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(clientSocket));
        ASSERT_TRUE(clientTransport) << clientTransport.error().what();
        ASSERT_TRUE((*server)->add_connection(1, UniverseConnection(std::move(*serverTransport))));
        UniverseConnection client(std::move(*clientTransport));

        List<ByteArray> sentPayloads;
        bool paused = false;
        for (unsigned i = 0; i < 6 && !paused; ++i) {
            auto sent = (*server)->send_packets(1, {makePacket(CHUNK, 'a' + i)});
            ASSERT_TRUE(sent) << sent.error().what();
            sentPayloads.push_back(ByteArray(CHUNK, 'a' + i));
            paused = wait_for_test_condition(
                [&] {
                    auto status = (*server)->connection_status(1);
                    return status && status->sendPaused;
                },
                std::chrono::milliseconds(200));
        }
        ASSERT_TRUE(paused) << "accepted=" << sentPayloads.size();

        List<ByteArray> received;
        bool resumed = false;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            auto ready = client.receive_any(20);
            ASSERT_TRUE(ready) << ready.error().what();
            if (*ready) {
                auto packets = client.pull();
                ASSERT_TRUE(packets) << packets.error().what();
                for (auto const& packet : *packets) {
                    auto update = convert<WorldParametersUpdatePacket>(packet);
                    ASSERT_TRUE(update);
                    received.push_back((*update)->parametersData);
                }
            }
            auto status = (*server)->connection_status(1);
            if (status && !status->sendPaused && status->pendingSendBytes == 0 &&
                received.size() == sentPayloads.size()) {
                resumed = true;
                break;
            }
        }
        ASSERT_TRUE(resumed) << "received=" << received.size() << " sent=" << sentPayloads.size();
        ASSERT_EQ(received.size(), sentPayloads.size());
        for (std::size_t i = 0; i < sentPayloads.size(); ++i)
            EXPECT_EQ(received[i], sentPayloads[i]);
        ASSERT_TRUE((*server)->send_packets(1, {makePacket(1024, 'z')}));
        ASSERT_EQ(client.receive_any(2000), true);
        auto last = client.pull_single();
        ASSERT_TRUE(last);
        auto lastUpdate = convert<WorldParametersUpdatePacket>(*last);
        ASSERT_TRUE(lastUpdate);
        EXPECT_EQ((*lastUpdate)->parametersData, ByteArray(1024, 'z'));

        auto hardPair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(hardPair) << hardPair.error().what();
        auto [hardClientSocket, hardServerSocket] = std::move(*hardPair);
        ASSERT_TRUE(SocketTestAccess::set_buffer_size(*hardServerSocket, SO_SNDBUF, 4096));
        ASSERT_TRUE(SocketTestAccess::set_buffer_size(*hardClientSocket, SO_RCVBUF, 4096));
        auto hardServerTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(hardServerSocket));
        ASSERT_TRUE(hardServerTransport) << hardServerTransport.error().what();
        ASSERT_TRUE(
            (*server)->add_connection(2, UniverseConnection(std::move(*hardServerTransport))));
        bool overflowed = false;
        std::size_t acceptedHard = 0;
        for (unsigned i = 0; i < 16; ++i) {
            auto sent = (*server)->enqueue_packet(2, makePacket(CHUNK, '0' + i));
            if (!sent) {
                EXPECT_TRUE(sent.error().is<UniverseConnectionException>());
                EXPECT_NE(std::string_view(sent.error().what()).find("hard limit"),
                          std::string_view::npos);
                overflowed = true;
                break;
            }
            ++acceptedHard;
        }
        ASSERT_TRUE(overflowed);
        EXPECT_GE(acceptedHard, 1u);
        auto hardStatus = (*server)->connection_status(2);
        ASSERT_TRUE(hardStatus);
        EXPECT_FALSE(hardStatus->open);
        EXPECT_GT(hardStatus->pendingSendBytes, 0u);
        auto retry = (*server)->enqueue_packet(2, makePacket(16, 'x'));
        EXPECT_FALSE(retry);
        if (!retry)
            EXPECT_NE(std::string_view(retry.error().what()).find("hard limit"),
                      std::string_view::npos);
        // Fire-and-forget send_packets isolates the already closing client.
        EXPECT_TRUE((*server)->send_packets(2, {makePacket(16, 'y')}));
        ASSERT_TRUE((*server)->send_packets(1, {makePacket(128, 'q')}));
        ASSERT_EQ(client.receive_any(2000), true);
        auto healthy = client.pull_single();
        ASSERT_TRUE(healthy);
        auto delivered = as<WorldParametersUpdatePacket>(*healthy);
        ASSERT_TRUE(delivered);
        EXPECT_EQ(delivered->parametersData, ByteArray(128, 'q'));
        auto removed = (*server)->remove_connection(2);
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_FALSE(removed->is_open());
        ASSERT_TRUE((*server)->close());
    });

const GameTestRegistration PREPARED_SEND_REMOVAL_DRAINS_IN_ORDER(
    "UniverseConnections", "PreparedSendRemovalDrainsInOrder", [](GameTest& fixture) {
        ExecutionRuntime runtime("Queued connection encoder", 1);
        auto scheduler = runtime.scheduler();
        ASSERT_TRUE(scheduler) << scheduler.error().what();
        ExecutionScope blocker(*scheduler);
        std::promise<void> release;
        auto gate = release.get_future().share();
        ASSERT_NE(blocker.submit([gate](std::stop_token) -> ExecutionResult {
            gate.wait_for(std::chrono::seconds(5));
            return ExecutionStatus::Succeeded;
        }),
                  0u);
        std::promise<void> visited;
        auto firstPoll = visited.get_future();
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [&](UniverseConnectionServer&, ConnectionId,
                List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> {
                visited.set_value();
                return {};
            },
            1, UniverseConnectionServer::SendLimits{}, *scheduler);
        auto resume = make_scope_exit([&] { release.set_value(); });
        ASSERT_TRUE(server) << server.error().what();
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [clientSocket, serverSocket] = std::move(*pair);
        auto serverTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(serverSocket));
        ASSERT_TRUE(serverTransport) << serverTransport.error().what();
        auto clientTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(clientSocket));
        ASSERT_TRUE(clientTransport) << clientTransport.error().what();
        UniverseConnection pending(std::move(*serverTransport));
        UniverseConnection client(std::move(*clientTransport));
        // A pre-read handshake provides a barrier after the first scheduling
        // turn. Its outbound batch cannot start until the CPU lane is released.
        ASSERT_TRUE(client.push_single(std::make_shared<ProtocolRequestPacket>(10)));
        ASSERT_EQ(client.send_all(2000), true);
        ASSERT_EQ(pending.receive_any(2000), true);
        ByteArray prefix(4096, 'p');
        ASSERT_TRUE(pending.push_single(std::make_shared<WorldParametersUpdatePacket>(prefix)));
        ASSERT_TRUE(pending.push_single(std::make_shared<ProtocolRequestPacket>(1)));
        ASSERT_TRUE((*server)->add_connection(1, std::move(pending)));
        ASSERT_EQ(firstPoll.wait_for(std::chrono::seconds(2)), std::future_status::ready);
        for (VersionNumber version = 2; version <= 8; ++version) {
            ASSERT_TRUE(
                (*server)->send_packets(1, {std::make_shared<ProtocolRequestPacket>(version)}));
        }
        auto removed = (*server)->remove_connection(1);
        ASSERT_TRUE(removed) << removed.error().what();
        auto sent = removed->send_all(5000);
        ASSERT_TRUE(sent) << sent.error().what();
        EXPECT_TRUE(*sent);
        ASSERT_EQ(client.receive_any(2000), true);
        auto first = client.pull_single();
        ASSERT_TRUE(first);
        auto update = as<WorldParametersUpdatePacket>(*first);
        ASSERT_TRUE(update);
        EXPECT_EQ(update->parametersData, prefix);
        for (VersionNumber version = 1; version <= 8; ++version) {
            ASSERT_EQ(client.receive_any(2000), true);
            auto packet = client.pull_single();
            ASSERT_TRUE(packet);
            auto request = convert<ProtocolRequestPacket>(*packet);
            ASSERT_TRUE(request);
            EXPECT_EQ((*request)->requestProtocolVersion, version);
        }

        // Reuse the same socket and ID while the retired task is still
        // queued. Its cancellation must not suppress the new control packet.
        ASSERT_TRUE((*server)->add_connection(1, std::move(*removed)));
        ASSERT_TRUE((*server)->enqueue_packet(1, std::make_shared<ProtocolRequestPacket>(9)));
        ASSERT_EQ(client.receive_any(1000), true);
        EXPECT_EQ(connection_test_version(client), 9u);
        release.set_value();
        resume.release();
        ASSERT_TRUE(blocker.join());
        ASSERT_TRUE((*server)->close());
        EXPECT_EQ(client.receive_any(0), false);
    });

const GameTestRegistration CONNECTION_STATUS_TRACKS_ACTIVITY_AND_LIFETIME(
    "UniverseConnections", "ConnectionStatusTracksActivityAndLifetime", [](GameTest& fixture) {
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [](UniverseConnectionServer& server, ConnectionId id,
               List<std::shared_ptr<Packet>> packets) {
                return server.send_packets(id, std::move(packets));
            },
            1);
        ASSERT_TRUE(server) << server.error().what();
        ConnectionId const id = 1;
        EXPECT_FALSE((*server)->connection_status(id));

        auto pair = LocalPacketSocket::open_pair();
        ASSERT_TRUE((*server)->add_connection(id, UniverseConnection(std::move(pair.first))));
        UniverseConnection client(std::move(pair.second));
        auto initial = (*server)->connection_status(id);
        ASSERT_TRUE(initial);
        EXPECT_TRUE(initial->open);

        // Cross a millisecond boundary before testing that receipt advances activity.
        std::this_thread::sleep_until(initial->lastActivityTime + std::chrono::milliseconds(1));
        ASSERT_TRUE(client.push_single(std::make_shared<ProtocolRequestPacket>(19)));
        ASSERT_EQ(client.send_all(0), true);
        ASSERT_EQ(client.receive_any(1000), true);
        EXPECT_EQ(connection_test_version(client), 19u);
        auto active = (*server)->connection_status(id);
        ASSERT_TRUE(active);
        EXPECT_TRUE(active->open);
        EXPECT_GT(active->lastActivityTime, initial->lastActivityTime);

        client.close();
        auto closed = (*server)->connection_status(id);
        ASSERT_TRUE(closed);
        EXPECT_FALSE(closed->open);
        EXPECT_EQ(closed->lastActivityTime, active->lastActivityTime);
        ASSERT_TRUE((*server)->remove_connection(id));
        EXPECT_FALSE((*server)->connection_status(id));
    });

const GameTestRegistration SERVER_RECEIVE_BACKLOG(
    "UniverseConnections", "RegistrationDeliversUnreadHandshakeBeforeFreshBatch",
    [](GameTest& fixture) {
        auto handshake = std::make_shared<ProtocolRequestPacket>(1);
        List<std::shared_ptr<Packet>> expected{std::make_shared<ProtocolRequestPacket>(2),
                                               std::make_shared<ProtocolRequestPacket>(3),
                                               std::make_shared<ProtocolRequestPacket>(4)};
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [&](UniverseConnectionServer& transport, ConnectionId id,
                List<std::shared_ptr<Packet>> packets) -> std::expected<void, StarException> {
                EXPECT_EQ(packets, expected);
                return transport.send_packets(id, std::move(packets));
            },
            1);
        ASSERT_TRUE(server) << server.error().what();
        auto pair = LocalPacketSocket::open_pair();
        UniverseConnection client(std::move(pair.first)), pending(std::move(pair.second));
        ASSERT_TRUE(client.push({handshake, expected[0]}));
        ASSERT_EQ(client.send_all(0), true);
        ASSERT_EQ(pending.receive(), false);  // A local delivery performs no wire read.
        auto first = pending.pull_single();
        ASSERT_TRUE(first);
        ASSERT_EQ(*first, handshake);

        for (auto i : {1, 2}) {
            ASSERT_TRUE(client.push_single(expected[i]));
            ASSERT_EQ(client.send_all(0), true);
        }
        ASSERT_TRUE((*server)->add_connection(1, std::move(pending)));
        ASSERT_EQ(client.receive_any(2000), true);
        auto echoed = client.pull();
        ASSERT_TRUE(echoed);
        EXPECT_EQ(*echoed, expected);
        ASSERT_TRUE((*server)->close());
    });

const GameTestRegistration
    UNIVERSE_CONNECTIONS_SHARD_CALLBACKS_REENTER_AND_REMOVAL_RETURNS_UNPROCESSED_QUEUES(
        "UniverseConnections", "ShardCallbacksReenterAndRemovalReturnsUnprocessedQueues",
        [](GameTest& fixture) {
            std::promise<void> entered;
            auto callbackEntered = entered.get_future();
            std::promise<void> release;
            auto callbackRelease = release.get_future().share();
            std::atomic<unsigned> calls = 0;
            std::atomic<unsigned> active = 0;
            auto server = UniverseConnectionServer::create(
                fixture.root().logger(),
                [&](UniverseConnectionServer& server, ConnectionId id,
                    List<std::shared_ptr<Packet>> packets) -> std::expected<void, StarException> {
                    if (id == 2) {
                        EXPECT_EQ(active.fetch_add(1), 0u);
                        auto leave = make_scope_exit([&]() { --active; });
                        if (calls++ == 0) {
                            EXPECT_TRUE(server.has_connection(id));
                            auto connection = server.remove_connection(id);
                            if (!connection)
                                return std::unexpected(std::move(connection.error()));
                            auto added = server.add_connection(id, std::move(*connection));
                            if (!added)
                                return std::unexpected(std::move(added.error()));
                            entered.set_value();
                            callbackRelease.wait_for(std::chrono::seconds(2));
                        }
                        return server.send_packets(id, std::move(packets));
                    }
                    return server.send_packets(id, std::move(packets));
                },
                2);
            ASSERT_TRUE(server) << server.error().what();
            auto gatePair = LocalPacketSocket::open_pair();
            ASSERT_TRUE(
                (*server)->add_connection(2, UniverseConnection(std::move(gatePair.first))));
            UniverseConnection gateClient(std::move(gatePair.second));
            ASSERT_TRUE(gateClient.push_single(std::make_shared<ProtocolRequestPacket>(1)));
            ASSERT_EQ(gateClient.send_all(0), true);
            ASSERT_EQ(callbackEntered.wait_for(std::chrono::seconds(1)), std::future_status::ready);

            // Same shard: the worker is inside the callback, so neither queue can have
            // been processed before removal. The returned connection owns both queues.
            auto queuedPair = LocalPacketSocket::open_pair();
            UniverseConnection queued(std::move(queuedPair.first));
            UniverseConnection queuedClient(std::move(queuedPair.second));
            ASSERT_TRUE(queued.push_single(std::make_shared<ProtocolRequestPacket>(46)));
            ASSERT_TRUE(queuedClient.push_single(std::make_shared<ProtocolRequestPacket>(47)));
            ASSERT_EQ(queuedClient.send_all(0), true);
            ASSERT_EQ(queued.receive_any(0), true);
            ASSERT_TRUE((*server)->add_connection(4, std::move(queued)));
            ASSERT_TRUE((*server)->enqueue_packet(4, std::make_shared<ProtocolRequestPacket>(49)));
            auto returned = (*server)->remove_connection(4);
            ASSERT_TRUE(returned) << returned.error().what();
            ASSERT_EQ(returned->receive_any(0), true);
            EXPECT_EQ(connection_test_version(*returned), 47u);
            ASSERT_EQ(returned->send_all(0), true);
            ASSERT_EQ(queuedClient.receive_any(0), true);
            EXPECT_EQ(connection_test_version(queuedClient), 46u);
            EXPECT_EQ(connection_test_version(queuedClient), 49u);
            EXPECT_FALSE((*server)->enqueue_packet(4, std::make_shared<ProtocolRequestPacket>(50)));

            // Another shard continues while the first shard is in its reentrant callback.
            auto otherPair = LocalPacketSocket::open_pair();
            ASSERT_TRUE(
                (*server)->add_connection(3, UniverseConnection(std::move(otherPair.first))));
            UniverseConnection otherClient(std::move(otherPair.second));
            ASSERT_TRUE(otherClient.push_single(std::make_shared<ProtocolRequestPacket>(48)));
            ASSERT_EQ(otherClient.send_all(0), true);
            ASSERT_EQ(otherClient.receive_any(1000), true);
            EXPECT_EQ(connection_test_version(otherClient), 48u);
            ASSERT_TRUE(gateClient.push_single(std::make_shared<ProtocolRequestPacket>(2)));
            ASSERT_EQ(gateClient.send_all(0), true);
            EXPECT_EQ(gateClient.receive_any(0), false);
            release.set_value();
            for (VersionNumber version : {1u, 2u}) {
                ASSERT_EQ(gateClient.receive_any(1000), true);
                EXPECT_EQ(connection_test_version(gateClient), version);
            }
        });

#ifdef STAR_TEST_WRAP_PTHREAD_CREATE
const GameTestRegistration POOL_START_ROLLBACK(
    "WorkerPoolNativeDeathTest", "PartialStartupJoinsAndCanRestart", [](GameTest&) {
        auto oldStyle = GTEST_FLAG_GET(death_test_style);
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        EXPECT_EXIT(([] {
                        alarm(8);
                        WorkerPool pool("partial startup");
                        std::atomic<unsigned> completed = 0;
                        gCompletedInjectedThreads = std::ref(completed);
                        gThreadStartsBeforeFailure = 2;
                        auto started = pool.start(4);
                        gCompletedInjectedThreads.reset();
                        gThreadStartsBeforeFailure = -1;
                        if (started || completed.load() != 2 || pool.worker_count() != 0)
                            std::_Exit(1);
                        auto rejected = pool.add_work(
                            []() -> std::expected<void, StarException> { return {}; });
                        if (rejected.finish() || !pool.start(1))
                            std::_Exit(2);
                        auto fresh = pool.add_producer<int>(
                            []() -> std::expected<int, StarException> { return 17; });
                        auto value = fresh.get();
                        if (!value || value->get() != 17 || !pool.finish())
                            std::_Exit(3);
                        std::_Exit(0);
                    }()),
                    testing::ExitedWithCode(0), "");
        GTEST_FLAG_SET(death_test_style, std::move(oldStyle));
    });

const GameTestRegistration
    UNIVERSE_CONNECTIONS_STARTUP_FAILURE_JOINS_EVERY_PREVIOUSLY_STARTED_WORKER(
        "UniverseConnectionsDeathTest", "StartupFailureJoinsEveryPreviouslyStartedWorker",
        [](GameTest& fixture) {
            auto& logger = fixture.root().logger();
            auto oldStyle = GTEST_FLAG_GET(death_test_style);
            GTEST_FLAG_SET(death_test_style, "threadsafe");
            EXPECT_EXIT(([&logger] {
                            // A regression must fail this subprocess, not hang the whole asset suite.
                            alarm(5);
                            for (int failAfter : {0, 1, 3}) {
                                std::atomic<unsigned> completed = 0;
                                gCompletedInjectedThreads = std::ref(completed);
                                gThreadStartsBeforeFailure = failAfter;
                                auto server = UniverseConnectionServer::create(
                                    logger,
                                    [](auto&, auto, auto) -> std::expected<void, StarException> {
                                        return {};
                                    },
                                    4);
                                gThreadStartsBeforeFailure = -1;
                                gCompletedInjectedThreads.reset();
                                if (server || completed.load() != static_cast<unsigned>(failAfter))
                                    std::_Exit(1);
                            }
                            // Injection resets on failure; a subsequent ordinary startup still works.
                            {
                                auto server = UniverseConnectionServer::create(
                                    logger,
                                    [](auto&, auto, auto) -> std::expected<void, StarException> {
                                        return {};
                                    },
                                    2);
                                if (!server)
                                    std::_Exit(1);
                            }
                            std::_Exit(0);
                        }()),
                        testing::ExitedWithCode(0), "");
            GTEST_FLAG_SET(death_test_style, std::move(oldStyle));
        });
#endif

namespace {

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_PEER_RESET_ISOLATES_CLIENT(
    "UniverseConnections", "TcpPeerResetDisconnectsOnlyAffectedClientAndKeepsWorkersHealthy",
    [](GameTest& fixture) {
        auto scheduler = fixture.root().kernel().execution().scheduler(ExecutionDomain::Cpu);
        ASSERT_TRUE(scheduler) << scheduler.error().what();
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [](UniverseConnectionServer&, ConnectionId,
               List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> { return {}; },
            1, UniverseConnectionServer::SendLimits{}, *scheduler);
        ASSERT_TRUE(server) << server.error().what();

        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [clientSocket, serverSocket] = std::move(*pair);
        auto transport = TcpPacketSocket::open(fixture.root().logger(), std::move(serverSocket));
        ASSERT_TRUE(transport) << transport.error().what();
        ASSERT_TRUE((*server)->add_connection(1, UniverseConnection(std::move(*transport))));
        auto large = std::make_shared<WorldParametersUpdatePacket>(ByteArray(64 * 1024, 'r'));
        large->set_compression_mode(PacketCompressionMode::Disabled);
        ASSERT_TRUE((*server)->send_packets(1, {large}));
        ASSERT_TRUE(SocketTestAccess::reset_peer(*clientSocket));
        // Wake the shard so the reset is detected by the worker even if the first
        // queued write had already completed before the peer closed.
        ASSERT_TRUE((*server)->send_packets(1, {std::make_shared<ProtocolRequestPacket>(71)}));
        ASSERT_TRUE(wait_for_test_condition(
            [&] {
                auto status = (*server)->connection_status(1);
                return status && !status->open;
            },
            std::chrono::milliseconds(2000)));
        auto removed = (*server)->remove_connection(1);
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_FALSE(removed->is_open());
        EXPECT_FALSE((*server)->has_connection(1));

        auto healthyPair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(healthyPair) << healthyPair.error().what();
        auto [healthyClientSocket, healthyServerSocket] = std::move(*healthyPair);
        auto healthyServerTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(healthyServerSocket));
        ASSERT_TRUE(healthyServerTransport) << healthyServerTransport.error().what();
        auto healthyClientTransport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(healthyClientSocket));
        ASSERT_TRUE(healthyClientTransport) << healthyClientTransport.error().what();
        ASSERT_TRUE(
            (*server)->add_connection(2, UniverseConnection(std::move(*healthyServerTransport))));
        UniverseConnection healthyClient(std::move(*healthyClientTransport));
        ASSERT_TRUE((*server)->send_packets(2, {std::make_shared<ProtocolRequestPacket>(77)}));
        ASSERT_EQ(healthyClient.receive_any(2000), true);
        auto packet = healthyClient.pull_single();
        ASSERT_TRUE(packet) << packet.error().what();
        ASSERT_TRUE(*packet);
        auto request = convert<ProtocolRequestPacket>(*packet);
        ASSERT_TRUE(request);
        EXPECT_EQ((*request)->requestProtocolVersion, 77u);
        ASSERT_TRUE((*server)->close());
    });

}  // namespace
