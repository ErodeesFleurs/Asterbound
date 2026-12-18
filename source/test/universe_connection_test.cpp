#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#endif
#include "gtest/gtest-spi.h"

import star.encode;
import star.xx_hash;
import star.algorithm;
import star.json;
import star.io_device;
import star.string;
import star.thread;
import star.logging;
import std;
import star.unique_function;
import star.id_map;
import star.data_stream;
import star.list;
import star.map;
import star.bi_map;
import star.game_types;
import star.format;
import star.version;
import star.vector;
import star.ordered_map;
import star.color;
import star.random;
import star.weighted_pool;
import star.image_processing;
import star.hash;
import star.string_view;
import star.unicode;
import star.directives;
import star.asset_path;
import star.casting;
import star.strong_typedef;
import star.set;
import star.worker_pool;
import star.execution;
import star.simulation_batches;
import star.engine_kernel;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.rpc_promise;
import star.byte_array;

import star.zstd_compression;
import star.net_compatibility;
import star.compression;

import star.host_address;
import star.socket;
import star.tcp;
import star.net_impl;

import star.p2p_networking_service;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.item_descriptor;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.warping;
import star.world_geometry;
import star.wiring;
import star.quest_descriptor;
import star.player_log;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.net_packet_socket;
import star.universe_connection;
import star.game_test;
import star.test_universe;
import star.configuration;
import star.root;
import star.file;
import star.server_rcon;
import star.universe_server;
import star.universe_client;
import star.client_context;
import star.player;
import star.player_factory;
import star.world_server;
import star.world_client;
import star.world_client_state;
import star.status_controller;
import star.lua;
import star.lua_components;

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

TEST(GameTypesTest, EntityConnectionBoundaries) {
    struct Range {
        ConnectionId connection;
        EntityId first;
        EntityId last;
    };
    constexpr Range RANGES[] = {
        {0, 1, std::numeric_limits<EntityId>::max()},
        {1, -65536, -1},
        {2, -131072, -65537},
        {16383, -1073676288, -1073610753},
        {16384, -1073741824, -1073676289},
        {32766, -2147352576, -2147287041},
    };
    for (auto [connection, first, last] : RANGES) {
        SCOPED_TRACE(connection);
        auto space = connection_entity_space(connection);
        ASSERT_TRUE(space) << space.error().what();
        EXPECT_EQ(space->first, first);
        EXPECT_EQ(space->second, last);
        for (auto id : {first, last}) {
            EXPECT_EQ(connection_for_entity(id), connection);
            EXPECT_EQ(entity_id_in_space(id, connection), true);
        }
        EXPECT_EQ(entity_id_in_space(first - 1, connection), false);
        if (last < std::numeric_limits<EntityId>::max())
            EXPECT_EQ(entity_id_in_space(last + 1, connection), false);
    }
    for (auto id : {NULL_ENTITY_ID, EntityId{-2147352577}, std::numeric_limits<EntityId>::min()}) {
        EXPECT_FALSE(connection_for_entity(id));
        EXPECT_EQ(entity_id_in_space(id, MIN_CLIENT_CONNECTION_ID), false);
        EXPECT_EQ(entity_id_in_space(id, MAX_CLIENT_SUB_WORLD_CONNECTION_ID), false);
    }
    for (auto invalid : {ConnectionId{32767}, std::numeric_limits<ConnectionId>::max()}) {
        EXPECT_FALSE(connection_entity_space(invalid).has_value());
        EXPECT_FALSE(entity_id_in_space(-1, invalid).has_value());
    }
}

static_assert(main_to_sub_world_connection_id(MIN_CLIENT_CONNECTION_ID) == 16384);
static_assert(main_to_sub_world_connection_id(MAX_CLIENT_CONNECTION_ID) == 32766);
static_assert(sub_world_to_main_connection_id(MIN_CLIENT_SUB_WORLD_CONNECTION_ID) == 1);
static_assert(sub_world_to_main_connection_id(MAX_CLIENT_SUB_WORLD_CONNECTION_ID) == 16383);

TEST(HandshakeDigestTest, Utf8CredentialsAndBinarySalt) {
    auto digest = HandshakeResponsePacket::password_digest("páss", "用户", hex_decode("00ff"));
    EXPECT_EQ(digest,
              hex_decode("90b7b1151a80bd041027d8838ae3c9f5dc07549c44684afc75b86ffbbbabf199"));
}

TEST(StepUpdateWire, LegacyQuantizesSecondsToUnsignedSixtieths) {
    struct Fixture {
        double seconds;
        std::uint64_t steps;
        std::string_view hex;
    };
    constexpr Fixture FIXTURES[]{
        {-0.0, 0, "00"},      {0x1.fffffffffffffp-4, 7, "07"},  // Just below 7.5 steps.
        {0.375, 23, "17"},                                      // 22.5 rounds up, not to even.
        {2.125, 128, "8100"}, {0x1.1111111111110p58, 0xfffffffffffff000ULL, "81ffffffffffffffe000"},
    };
    StepUpdatePacket target(-1.0);
    for (auto const& fixture : FIXTURES) {
        SCOPED_TRACE(fixture.hex);
        auto bytes = hex_decode(fixture.hex);
        DataStreamBuffer encoded;
        encoded.set_stream_compatibility_version(LEGACY_VERSION);
        ASSERT_TRUE(StepUpdatePacket(fixture.seconds).write(encoded));
        EXPECT_EQ(encoded.data(), bytes);
        DataStreamReader input(bytes.span());
        input.set_stream_compatibility_version(LEGACY_VERSION);
        ASSERT_TRUE(target.read(input));
        EXPECT_EQ(target.remoteTime, static_cast<double>(fixture.steps) / 60.0);
        EXPECT_EQ(input.remaining(), 0u);
    }

    // The largest received VLQ is valid even though binary64 cannot represent
    // all its ticks: decoding is not subject to the outgoing range check.
    auto maximum = hex_decode("81ffffffffffffffff7f");
    DataStreamReader input(maximum.span());
    input.set_stream_compatibility_version(LEGACY_VERSION);
    ASSERT_TRUE(target.read(input));
    EXPECT_EQ(target.remoteTime, 0x1p64 / 60.0);
}

TEST(StepUpdateWire, ModernPreservesFiniteBinary64Bits) {
    for (auto bits :
         {0ULL, 0x8000000000000000ULL, 1ULL, 0xbff123456789abcdULL, 0x7fefffffffffffffULL}) {
        SCOPED_TRACE(bits);
        DataStreamBuffer bytes;
        ASSERT_TRUE(bytes.write(static_cast<std::uint64_t>(bits)));
        for (auto version : {VersionNumber{1}, OPEN_PROTOCOL_VERSION}) {
            DataStreamReader input(bytes.span());
            input.set_stream_compatibility_version(version);
            StepUpdatePacket target;
            ASSERT_TRUE(target.read(input));
            EXPECT_EQ(std::bit_cast<std::uint64_t>(target.remoteTime), bits);
            EXPECT_EQ(input.remaining(), 0u);
            DataStreamBuffer encoded;
            encoded.set_stream_compatibility_version(version);
            ASSERT_TRUE(target.write(encoded));
            EXPECT_EQ(encoded.data(), bytes.data());
        }
    }
}

TEST(StepUpdateWire, RejectsInvalidValuesBeforeWritingOrReplacingTime) {
    StepUpdatePacket target(13.25);
    for (auto bits : {0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000001ULL}) {
        SCOPED_TRACE(bits);
        DataStreamBuffer bytes;
        ASSERT_TRUE(bytes.write(static_cast<std::uint64_t>(bits)));
        DataStreamReader input(bytes.span());
        EXPECT_FALSE(target.read(input));
        EXPECT_EQ(target.remoteTime, 13.25);

        // Materialize nonfinite binary64 inputs even with Release FP flags.
        volatile std::uint64_t runtimeBits = bits;
        StepUpdatePacket packet(std::bit_cast<double>(static_cast<std::uint64_t>(runtimeBits)));
        for (auto version : {LEGACY_VERSION, OPEN_PROTOCOL_VERSION}) {
            DataStreamBuffer output;
            output.set_stream_compatibility_version(version);
            EXPECT_FALSE(packet.write(output));
            EXPECT_TRUE(output.empty());
        }
    }
    for (double seconds :
         {-0.001, 0x1.1111111111111p58, 0x1p64, std::numeric_limits<double>::max()}) {
        SCOPED_TRACE(seconds);
        DataStreamBuffer output;
        output.set_stream_compatibility_version(LEGACY_VERSION);
        EXPECT_FALSE(StepUpdatePacket(seconds).write(output));
        EXPECT_TRUE(output.empty());
    }
}

TEST(StepUpdateWire, TruncatedPayloadsPreservePreviousTime) {
    StepUpdatePacket target(13.25);
    for (auto version : {LEGACY_VERSION, OPEN_PROTOCOL_VERSION}) {
        auto bytes =
            hex_decode(version == LEGACY_VERSION ? "81ffffffffffffffe000" : "bff123456789abcd");
        for (std::size_t n = 0; n < bytes.size(); ++n) {
            SCOPED_TRACE(n);
            DataStreamReader input(bytes.span().first(n));
            input.set_stream_compatibility_version(version);
            EXPECT_FALSE(target.read(input));
            EXPECT_EQ(target.remoteTime, 13.25);
        }
    }
}

namespace Star {
// Only this real-socket fixture changes native buffer sizes; production sockets
// retain their normal settings and expose no test/failure control API.
struct SocketTestAccess {
    static HostAddressWithPort rcon_address(ServerRconThread& server) {
        return server.rconServer_->listenSocket_.local_address();
    }
    static std::size_t rcon_clients(ServerRconThread& server) {
        std::lock_guard lock(server.clientsMutex_);
        return server.clients_.size();
    }
    [[nodiscard]] static std::expected<void, StarException> set_buffer_size(Socket& socket,
                                                                            int option, int bytes) {
        std::shared_lock locker(socket.mutex);
        return socket.impl->set_option(SOL_SOCKET, option, bytes);
    }
    static void expect_timeout(Socket const& socket, unsigned milliseconds) {
        std::shared_lock lock(socket.mutex);
        for (int name : {SO_RCVTIMEO, SO_SNDTIMEO}) {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
            DWORD value{};
            int size = sizeof(value);
            ASSERT_EQ(::getsockopt(socket.impl->socketDesc, SOL_SOCKET, name,
                                   reinterpret_cast<char*>(&value), &size),
                      0);
            EXPECT_EQ(value, milliseconds);
#else
            timeval value{};
            socklen_t size = sizeof(value);
            ASSERT_EQ(::getsockopt(socket.impl->socketDesc, SOL_SOCKET, name, &value, &size), 0);
            auto actual =
                std::chrono::seconds(value.tv_sec) + std::chrono::microseconds(value.tv_usec);
            auto requested = std::chrono::milliseconds(milliseconds);
            // Some kernels round nonzero timeouts up to the next clock tick.
            EXPECT_GE(actual.count(),
                      std::chrono::duration_cast<std::chrono::microseconds>(requested).count());
            EXPECT_LT((actual - requested).count(), 100000);
            if (milliseconds == 0)
                EXPECT_EQ(actual.count(), 0);
#endif
        }
    }
    static bool operation_holds_lock(Socket& socket) {
        std::unique_lock locker(socket.mutex, std::try_to_lock);
        return !locker.owns_lock();
    }
    static std::span<char const> pending_plain(TcpPacketSocket const& socket) {
        return socket.outputBuffer_.span();
    }
    static std::span<char const> pending_compressed(TcpPacketSocket const& socket) {
        return socket.compressedOutputBuffer_.span();
    }
    static void hold_outgoing_stats_window(TcpPacketSocket& socket) {
        socket.outgoingStats_.calculationWindow_ = std::chrono::duration<float>::max();
    }
    static std::size_t outgoing_window_total(TcpPacketSocket const& socket) {
        return socket.outgoingStats_.totalBytes_;
    }
    static PacketStats finish_outgoing_stats_window(TcpPacketSocket& socket) {
        socket.outgoingStats_.calculationWindow_ = {};
        return socket.outgoingStats_.stats();
    }
    // Force a successful, bounded first send and let the peer reset the real
    // connection before the second send in this same drain.
    static auto write_across_reset(TcpPacketSocket& socket) {
        bool prefixSent = false;
        return socket.write_data_(
            [&](TcpSocket& native,
                std::span<char const> bytes) -> std::expected<std::size_t, StarException> {
                if (!prefixSent) {
                    auto sent = native.send(bytes.first(1));
                    prefixSent = sent && *sent != 0;
                    return sent;
                }
                auto ready = native.wait_for_data(false, std::chrono::steady_clock::now() +
                                                             std::chrono::seconds(2));
                if (!ready)
                    return std::unexpected(std::move(ready.error()));
                return native.send(bytes);
            });
    }
    [[nodiscard]] static std::expected<void, StarException> reset_peer(Socket& peer) {
        std::unique_lock lock(peer.mutex);
        linger reset{1, 0};
        auto option = peer.impl->set_option(SOL_SOCKET, SO_LINGER, reset);
        if (!option)
            return option;
        peer.do_close();  // A graceful shutdown here could send a FIN instead.
        return {};
    }
};
}  // namespace Star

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

[[nodiscard]] std::expected<std::pair<std::unique_ptr<TcpSocket>, std::unique_ptr<TcpSocket>>,
                            StarException>
connection_test_tcp_pair(Logger& logger) {
    auto listener = TcpSocket::listen(logger, {HostAddress::localhost(), 0});
    if (!listener)
        return std::unexpected(std::move(listener.error()));
    auto nonblocking = (*listener)->set_non_blocking(true);
    if (!nonblocking)
        return std::unexpected(std::move(nonblocking.error()));
    auto client = TcpSocket::connect_to((*listener)->local_address());
    if (!client)
        return std::unexpected(std::move(client.error()));
    auto ready = (*listener)->wait_for_data(false, std::chrono::steady_clock::now() +
                                                       std::chrono::seconds(2));
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    auto server = (*listener)->accept(logger);
    if (!server)
        return std::unexpected(std::move(server.error()));
    if (!*server)
        return std::unexpected(StarException("Loopback connection was not accepted"));
    return std::pair{std::move(*client), std::move(*server)};
}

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

// Independent wire oracle: length excludes itself, integers are little-endian,
// and even a zero-length response carries both trailing nulls.
std::string rcon_packet(std::uint32_t id, std::uint32_t type, std::string_view text = {}) {
    std::string packet;
    packet.reserve(text.size() + 14);
    for (auto value : {static_cast<std::uint32_t>(text.size() + 10), id, type})
        for (unsigned shift : {0u, 8u, 16u, 24u})
            packet.push_back(static_cast<char>(value >> shift));
    packet.append(text);
    packet.append(2, '\0');
    return packet;
}

testing::AssertionResult write_rcon_bytes(TcpSocket& socket, std::string_view bytes) {
    while (!bytes.empty()) {
        auto sent = socket.send(bytes);
        if (!sent)
            return testing::AssertionFailure() << sent.error().what();
        if (!*sent)
            return testing::AssertionFailure() << "No progress writing RCON fixture request";
        bytes.remove_prefix(*sent);
    }
    return testing::AssertionSuccess();
}

testing::AssertionResult read_rcon_bytes(TcpSocket& socket, std::string_view expected) {
    std::array<char, 4096> buffer;
    while (!expected.empty()) {
        auto received =
            socket.receive(std::span(buffer).first(std::min(buffer.size(), expected.size())));
        if (!received)
            return testing::AssertionFailure() << received.error().what();
        if (!*received)
            return testing::AssertionFailure()
                   << "Missing " << expected.size() << " RCON wire bytes";
        if (!expected.starts_with(std::string_view(std::span(buffer).first(*received))))
            return testing::AssertionFailure()
                   << "Unexpected RCON wire data (" << expected.size() << " bytes remaining)";
        expected.remove_prefix(*received);
    }
    return testing::AssertionSuccess();
}

const GameTestRegistration
    RCON_LISTENER("Rcon", "ValidatesTimeoutAndReapsIdleConnections", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = fixture.root_settings();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto config = (*root)->configuration();
        ASSERT_TRUE(config) << config.error().what();
        ASSERT_TRUE((*config)->set("rconServerPassword", "loopback"));
        auto universe = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(universe) << universe.error().what();

        auto listen = [&] {
            return ServerRconThread::create(**universe, {HostAddress::localhost(), 0});
        };
        constexpr std::int64_t MAX_TIMEOUT = std::numeric_limits<unsigned>::max();
        for (auto const& invalid :
             {Json(-1), Json(MAX_TIMEOUT + 1), Json(-0.5), Json(0.5), Json("invalid")}) {
            ASSERT_TRUE((*config)->set("rconServerTimeout", invalid));
            auto rejected = listen();
            ASSERT_FALSE(rejected);
            EXPECT_TRUE(std::string_view(rejected.error().what()).contains("rconServerTimeout"));
        }
        ASSERT_TRUE((*config)->set("rconServerTimeout", MAX_TIMEOUT));
        ASSERT_TRUE(listen());

        // A finite timeout must reach the worker in milliseconds, not seconds.
        ASSERT_TRUE((*config)->set("rconServerTimeout", 150));
        auto expiring = listen();
        ASSERT_TRUE(expiring) << expiring.error().what();
        ASSERT_TRUE((*config)->set("rconServerTimeout", 0));
        ASSERT_TRUE((*expiring)->start());
        auto idle = TcpSocket::connect_to(SocketTestAccess::rcon_address(**expiring));
        ASSERT_TRUE(idle) << idle.error().what();
        ASSERT_TRUE((*idle)->set_timeout(3000));
        std::array<char, 1> byte;
        ASSERT_EQ((*idle)->receive(byte), 0u);
        ASSERT_FALSE((*idle)->is_active());
        ASSERT_TRUE((*expiring)->stop());
        ASSERT_TRUE((*expiring)->join());

        auto server = listen();
        ASSERT_TRUE(server) << server.error().what();
        ASSERT_TRUE((*server)->start());
        auto address = SocketTestAccess::rcon_address(**server);
        auto authenticate = [](TcpSocket& peer) {
            ASSERT_TRUE(peer.set_timeout(3000));
            ASSERT_TRUE(write_rcon_bytes(peer, rcon_packet(9, 3, "loopback")));
            ASSERT_TRUE(read_rcon_bytes(peer, rcon_packet(9, 0) + rcon_packet(9, 2)));
        };
        auto first = TcpSocket::connect_to(address);
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_NO_FATAL_FAILURE(authenticate(**first));
        auto replacement = TcpSocket::connect_to(address);
        ASSERT_TRUE(replacement) << replacement.error().what();
        ASSERT_NO_FATAL_FAILURE(authenticate(**replacement));
        ASSERT_EQ((*first)->receive(byte), 0u);
        ASSERT_FALSE((*first)->is_active());
        ASSERT_EQ(SocketTestAccess::rcon_clients(**server), 1u);

        // No subsequent accept or stop may be needed to retire this worker.
        (*replacement)->close();
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (SocketTestAccess::rcon_clients(**server) &&
               std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ASSERT_EQ(SocketTestAccess::rcon_clients(**server), 0u);

        auto last = TcpSocket::connect_to(address);
        ASSERT_TRUE(last) << last.error().what();
        ASSERT_NO_FATAL_FAILURE(authenticate(**last));
        ASSERT_TRUE((*server)->stop());
        ASSERT_TRUE((*server)->join());
        EXPECT_EQ(SocketTestAccess::rcon_clients(**server), 0u);
        EXPECT_EQ((*last)->receive(byte), 0u);
        EXPECT_FALSE((*last)->is_active());
    });

const GameTestRegistration RCON_DELAYED_COMMAND(
    "Rcon", "IdleAndFragmentedRequestsDrainDelayedReplies", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"replace","path":"/commandProcessorScripts","value":["/rcon_command.lua"]},
    {"op":"add","path":"/scriptContexts/rconReply","value":["/rcon_reply.lua"]}
  ])"),
                                     File::relative_to(overlay, "universe_server.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(
    function command(name, connection, args)
      if name == "rconinvalid" then
        return string.rep("x", tonumber(args[1])) .. string.char(255)
      end
      local promise = universe.sendOwnUniverseMessage(args[1])
      root.setConfiguration("rconDispatched", root.getConfiguration("rconDispatched") + 1)
      return promise
    end
  )"),
                                     File::relative_to(overlay, "rcon_command.lua")));
        ASSERT_TRUE(File::write_file(String(R"(
    function init()
      message.setHandler("rconBulk", function() return string.rep("界", 4096 * 64) .. "!" end)
      message.setHandler("rconEmpty", function() return "" end)
    end
  )"),
                                     File::relative_to(overlay, "rcon_reply.lua")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto config = (*root)->configuration();
        ASSERT_TRUE(config) << config.error().what();
        ASSERT_TRUE((*config)->set("rconServerPassword", "loopback"));
        ASSERT_TRUE((*config)->set("rconDispatched", 0));
        auto universe = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(universe) << universe.error().what();

        struct Session {
            std::unique_ptr<TcpSocket> peer;
            std::unique_ptr<ServerRconClient> worker;
        };
        std::array<Session, 3> sessions;
        constexpr std::array<std::string_view, 3> REQUESTS{"rconlate rconBulk",
                                                           "rconlate rconEmpty",
                                                           "rconlate rconMissing"};
        auto nextRequest = rcon_packet(0x87654321, 2, "echo 尾部");
        // One client stays silent; two leave the next length/body incomplete.
        constexpr std::array<std::size_t, 3> FRAGMENTS{0, 2, 14};
        for (unsigned i = 0; i < sessions.size(); ++i) {
            auto pair = connection_test_tcp_pair((*root)->logger());
            ASSERT_TRUE(pair) << pair.error().what();
            auto& [peer, accepted] = *pair;
            ASSERT_TRUE(peer->set_timeout(5000));
            ASSERT_TRUE(SocketTestAccess::set_buffer_size(*accepted, SO_SNDBUF, 4096));
            auto worker = ServerRconClient::create(**universe, std::move(accepted),
                                                   std::chrono::milliseconds::zero());
            ASSERT_TRUE(worker) << worker.error().what();
            ASSERT_TRUE((*worker)->start());
            ASSERT_TRUE(write_rcon_bytes(*peer, rcon_packet(8, 3, "incorrect")));
            ASSERT_TRUE(read_rcon_bytes(*peer, rcon_packet(0xffffffff, 2)));
            ASSERT_TRUE(write_rcon_bytes(*peer, rcon_packet(9, 3, "loopback")));
            ASSERT_TRUE(read_rcon_bytes(*peer, rcon_packet(9, 0) + rcon_packet(9, 2)));
            ASSERT_TRUE(write_rcon_bytes(*peer, rcon_packet(0xfedcba00 + i, 2, REQUESTS[i]) +
                                                    nextRequest.substr(0, FRAGMENTS[i])));
            sessions[i] = {std::move(peer), std::move(*worker)};
        }
        // All three Lua commands have queued real promises; only the universe thread
        // can resolve them. No peer writes again until after its reply is verified.
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while ((*config)->get("rconDispatched") != Json(3) &&
               std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ASSERT_EQ((*config)->get("rconDispatched"), Json(3));
        ASSERT_TRUE((*universe)->start());
        ASSERT_TRUE(read_rcon_bytes(*sessions[1].peer, rcon_packet(0xfedcba01, 0)));
        ASSERT_TRUE(
            read_rcon_bytes(*sessions[2].peer, rcon_packet(0xfedcba02, 0,
                                                           "RCON: Command promise failed: Message "
                                                           "not handled by universe")));
        std::string chunk;
        chunk.reserve(4096 * 3);
        for (unsigned i = 0; i < 4096; ++i)
            chunk += "界";
        auto bulkPacket = rcon_packet(0xfedcba00, 0, chunk);
        for (unsigned i = 0; i < 64; ++i)
            ASSERT_TRUE(read_rcon_bytes(*sessions[0].peer, bulkPacket)) << "chunk " << i;
        ASSERT_TRUE(read_rcon_bytes(*sessions[0].peer, rcon_packet(0xfedcba00, 0, "!")));
        for (unsigned i : {1u, 2u}) {
            ASSERT_TRUE(write_rcon_bytes(*sessions[i].peer,
                                         std::string_view(nextRequest).substr(FRAGMENTS[i])));
            ASSERT_TRUE(read_rcon_bytes(*sessions[i].peer, rcon_packet(0x87654321, 0, "尾部")));
        }
        // The first 4096 points have mixed widths; an exact multiple must not
        // leave an extra empty packet before the next reply.
        std::string mixed;
        mixed.reserve(1024 * 10);
        for (unsigned i = 0; i < 1024; ++i)
            mixed += "aé界𐐷";
        std::string tail(4096, 'x');
        auto& wire = *sessions[1].peer;
        ASSERT_TRUE(
            write_rcon_bytes(wire, rcon_packet(41, 2, "echo " + mixed + tail) + nextRequest));
        ASSERT_TRUE(read_rcon_bytes(wire, rcon_packet(41, 0, mixed)));
        ASSERT_TRUE(read_rcon_bytes(wire, rcon_packet(41, 0, tail)));
        ASSERT_TRUE(read_rcon_bytes(wire, rcon_packet(0x87654321, 0, "尾部")));

        // Timeout zero must still wake promptly on explicit stop, even mid-prefix.
        ASSERT_TRUE(
            write_rcon_bytes(*sessions[0].peer, std::string_view(nextRequest).substr(0, 1)));
        auto beforeStop = std::chrono::steady_clock::now();
        for (auto& session : sessions) {
            session.worker->stop();
            ASSERT_TRUE(session.worker->join());
        }
        EXPECT_LT(std::chrono::steady_clock::now() - beforeStop, std::chrono::seconds(2));

        // Neither a short invalid reply nor a malformed suffix after a full
        // chunk may put any response bytes on the wire.
        for (auto invalid : {"rconinvalid 1", "rconinvalid 4096"}) {
            auto sockets = connection_test_tcp_pair((*root)->logger());
            ASSERT_TRUE(sockets) << sockets.error().what();
            auto& [peer, accepted] = *sockets;
            ASSERT_TRUE(peer->set_timeout(3000));
            auto worker = ServerRconClient::create(**universe, std::move(accepted),
                                                   std::chrono::milliseconds::zero());
            ASSERT_TRUE(worker) << worker.error().what();
            ASSERT_TRUE((*worker)->start());
            ASSERT_TRUE(write_rcon_bytes(*peer, rcon_packet(9, 3, "loopback") +
                                                    rcon_packet(42, 2, invalid)));
            ASSERT_TRUE(read_rcon_bytes(*peer, rcon_packet(9, 0) + rcon_packet(9, 2)));
            std::array<char, 1> unexpected;
            ASSERT_EQ(peer->receive(unexpected), 0u);
            ASSERT_FALSE(peer->is_active());
            ASSERT_TRUE((*worker)->join());
        }

        auto pair = connection_test_tcp_pair((*root)->logger());
        ASSERT_TRUE(pair) << pair.error().what();
        ASSERT_TRUE(pair->first->set_timeout(3000));
        auto expiring = ServerRconClient::create(**universe, std::move(pair->second),
                                                 std::chrono::milliseconds(150));
        ASSERT_TRUE(expiring) << expiring.error().what();
        ASSERT_TRUE(write_rcon_bytes(*pair->first, std::string_view(nextRequest).substr(0, 2)));
        ASSERT_TRUE((*expiring)->start());
        std::array<char, 1> byte;
        EXPECT_EQ(pair->first->receive(byte), 0u);
        EXPECT_FALSE(pair->first->is_active());  // EOF, not just the peer's own read timeout.
        ASSERT_TRUE((*expiring)->join());
        ASSERT_TRUE((*universe)->stop());
    });

const GameTestRegistration
    NATIVE_SOCKET_TIMEOUTS("UniverseConnections", "NativeSocketTimeouts", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto& socket = *pair->first;
        SocketTestAccess::expect_timeout(socket, 60000);
        for (unsigned milliseconds : {999u, 1000u, 1250u, 0u}) {
            ASSERT_TRUE(socket.set_timeout(milliseconds));
            SocketTestAccess::expect_timeout(socket, milliseconds);
        }
    });

[[nodiscard]] std::expected<ByteArray, StarException> connection_test_frame(VersionNumber version) {
    ProtocolRequestPacket packet(version);
    DataStreamBuffer payload;
    auto packetWritten = packet.write(payload);
    if (!packetWritten)
        return std::unexpected(std::move(packetWritten.error()));
    DataStreamBuffer frame;
    auto typeWritten = frame.write(PacketType::ProtocolRequest);
    if (!typeWritten)
        return std::unexpected(std::move(typeWritten.error()));
    auto sizeWritten = frame.write_vlq_i(payload.size());
    if (!sizeWritten)
        return std::unexpected(std::move(sizeWritten.error()));
    auto dataWritten = frame.write_data(payload.span());
    if (!dataWritten)
        return std::unexpected(std::move(dataWritten.error()));
    return frame.take_data();
}

[[nodiscard]] std::expected<VersionNumber, StarException>
connection_test_version(UniverseConnection& connection) {
    auto packet = connection.pull_single();
    if (!packet)
        return std::unexpected(std::move(packet.error()));
    if (!*packet)
        return std::unexpected(StarException("Expected a queued protocol request packet"));
    auto request = convert<ProtocolRequestPacket>(*packet);
    if (!request)
        return std::unexpected(std::move(request.error()));
    return (*request)->requestProtocolVersion;
}

// std::async cannot report native thread-start failures without throwing.
// Keep the future's timed readiness assertions, but start and join through the
// production expected-valued thread API.
template <typename T>
class ConnectionTestAsync {
public:
    template <typename Function>
    [[nodiscard]] static std::expected<std::unique_ptr<ConnectionTestAsync>, StarException>
    create(Function function) {
        auto task = std::unique_ptr<ConnectionTestAsync>(new ConnectionTestAsync);
        auto thread = ThreadFunction<void>::create(
            [&task = *task,
             function = std::move(function)]() mutable -> std::expected<void, StarException> {
                task.promise_.set_value(function());
                return {};
            },
            "UniverseConnectionTestAsync");
        if (!thread)
            return std::unexpected(std::move(thread.error()));
        task->thread_.emplace(std::move(*thread));
        return task;
    }

    ~ConnectionTestAsync() {
        if (thread_) {
            auto finished = thread_->finish();
            EXPECT_TRUE(finished);
        }
    }

    template <typename Rep, typename Period>
    std::future_status wait_for(std::chrono::duration<Rep, Period> const& duration) {
        return future_.wait_for(duration);
    }

    [[nodiscard]] std::expected<T, StarException> get() {
        return future_.get();
    }
private:
    ConnectionTestAsync() : future_(promise_.get_future()) {}

    std::promise<std::expected<T, StarException>> promise_;
    std::future<std::expected<T, StarException>> future_;
    std::optional<ThreadFunction<void>> thread_;
};

std::expected<void, StarException>
wait_for_wire_progress(TcpSocket const& incoming, TcpPacketSocket& outgoing, std::size_t remaining,
                       std::chrono::steady_clock::time_point deadline) {
    // After write_data(), both tails contain wire bytes. Read any missing bytes that
    // have already left the sender; otherwise wait for room to send them.
    auto unsent = SocketTestAccess::pending_compressed(outgoing).size() +
                  SocketTestAccess::pending_plain(outgoing).size();
    if (unsent < remaining)
        return incoming.wait_for_data(false, deadline);
    return outgoing.wait_for_data(true, deadline);
}

const GameTestRegistration
    HANDSHAKE_VERSION_RANGE("UniverseConnections", "HandshakeVersionRange", [](GameTest&) {
        EXPECT_EQ(read_open_protocol_version(JsonObject{}, 1), 1u);
        EXPECT_EQ(read_open_protocol_version(JsonObject{{"openProtocolVersion", Json()}},
                                             LEGACY_VERSION),
                  LEGACY_VERSION);
        auto readVersion = [](Json version) {
            return read_open_protocol_version(JsonObject{{"openProtocolVersion",
                                                          std::move(version)}},
                                              1);
        };
        constexpr auto MAX_VERSION = std::numeric_limits<VersionNumber>::max();
        EXPECT_EQ(readVersion(0), LEGACY_VERSION);
        EXPECT_EQ(readVersion(MAX_VERSION), MAX_VERSION);
        for (auto invalid : {std::int64_t(MAX_VERSION) + 1, std::int64_t(-1)}) {
            auto version = readVersion(invalid);
            ASSERT_FALSE(version);
            EXPECT_TRUE(version.error().is<UniverseConnectionException>());
        }
        auto malformed = readVersion("18");
        ASSERT_FALSE(malformed);
        EXPECT_TRUE(malformed.error().is<JsonException>());
    });

const GameTestRegistration LOCAL_LEGACY_HANDSHAKE(
    "UniverseConnections", "LocalForcedLegacyHandshake", [](GameTest& fixture) {
        auto legacy = TestUniverse::create(fixture.root(), Vec2U(100, 100), true);
        ASSERT_TRUE(legacy) << legacy.error().what();
        auto context = (*legacy)->client()->client_context();
        fixture.check(context &&
                          !context->net_compatibility_rules().supports_sub_world_retirement() &&
                          !context->net_compatibility_rules().supports_status_effect_names() &&
                          !(*legacy)
                               ->world_client()
                               ->client_state()
                               .net_compatibility_rules()
                               .supports_status_effect_names(),
                      "force-legacy never enables negotiated Open protocol capabilities");
        ASSERT_TRUE((*legacy)->close());

        auto config = fixture.root().configuration();
        ASSERT_TRUE(config);
        auto settings = (*config)->get("connectionSettings");
        ASSERT_TRUE(settings);
        auto strict = settings->set("requireLatestVersion", true);
        ASSERT_TRUE(strict);
        ASSERT_TRUE((*config)->set("connectionSettings", *strict));
        auto restore =
            make_scope_exit([&] { EXPECT_TRUE((*config)->set("connectionSettings", *settings)); });
        testing::TestPartResultArray errors;
        auto rejected = [&] {
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                        &errors);
            return TestUniverse::create(fixture.root(), Vec2U(100, 100), true);
        }();
        ASSERT_EQ(errors.size(), 1);
        auto const& logged = errors.GetTestPartResult(0);
        EXPECT_EQ(logged.type(), testing::TestPartResult::kNonFatalFailure);
        EXPECT_TRUE(std::string_view(logged.message())
                        .contains("UniverseClient: Join failed: OpenStarbound protocol"));
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(std::string_view(rejected.error().what()).contains("or later is required"));
        auto current = TestUniverse::create(fixture.root(), Vec2U(100, 100));
        ASSERT_TRUE(current) << current.error().what();
        ASSERT_TRUE((*current)->close());
    });

const GameTestRegistration LOCAL_STATUS_EFFECT_NAMES_HANDSHAKE(
    "UniverseConnections", "LocalStatusEffectNamesHandshake", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), Vec2U(100, 100));
        if (!fixture.check(bool(universe),
                           universe ? "open the local universe" : universe.error().what()))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*universe)->close()), "close the negotiated connection"); });
        auto& client = *(*universe)->client();
        auto context = client.client_context();
        if (!fixture.check(context &&
                               context->net_compatibility_rules().supports_status_effect_names() &&
                               (*universe)
                                   ->world_client()
                                   ->client_state()
                                   .net_compatibility_rules()
                                   .supports_status_effect_names(),
                           "the negotiated capability reaches both the client context and its "
                           "primary world"))
            return;

        auto headless = WorldClient::create(fixture.root(), MIN_CLIENT_SUB_WORLD_ID, client);
        if (!fixture.check(bool(headless), "create a headless world for the same connection"))
            return;
        fixture.check((*headless)->client_state().net_compatibility_rules() ==
                          context->net_compatibility_rules(),
                      "headless world inherits the same negotiated rules");
        if (!fixture.check(bool((*headless)->close()), "close the unused headless world"))
            return;

        auto player = client.main_player();
        auto uuid = player->uuid();
        if (!fixture.check(uuid && (*universe)->warp_player(ClientShipWorldId(*uuid)),
                           "enter the local player's ship"))
            return;
        String const effect = "ghostlyglow";
        if (!fixture.check(player->status_controller().add_ephemeral_effect({effect, 60.0f}) &&
                               player->status_controller().unique_status_effect_active(effect),
                           "apply a native effect to the outbound player entity"))
            return;
        bool serverHasName = false;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!serverHasName && std::chrono::steady_clock::now() < deadline) {
            if (!fixture.check(bool((*universe)->update()), "publish the owned entity update"))
                return;
            auto checked =
                (*universe)
                    ->server()
                    ->execute_for_client(context->connection_id(),
                                         [&](WorldServer&, std::shared_ptr<Player> replica)
                                             -> std::expected<void, StarException> {
                                             serverHasName =
                                                 replica->status_controller()
                                                     .unique_status_effect_active(effect);
                                             return {};
                                         });
            if (!fixture.check(bool(checked),
                               "inspect the server-owned player replica under the world lock"))
                return;
        }
        fixture.check(serverHasName,
                      "the server negotiated and decoded the same named player status effect");
    });

const GameTestRegistration PACKET_NAMES_PRESERVE_WIRE_AND_LUA_SPELLING(
    "UniverseConnections", "PacketNamesPreserveWireAndLuaSpelling", [](GameTest& fixture) {
        for (unsigned wire = 0; wire <= std::to_underlying(PacketType::UniverseMessageResponse);
             ++wire) {
            auto type = static_cast<PacketType>(wire);
            auto name = packet_type_name(type);
            if (!fixture.check(bool(name), name ? "look up wire packet name" : name.error().what()))
                return;
            fixture.check(packet_type_from_name(*name) == type, *name);
            auto decoded = create_packet(type);
            if (!fixture.check(bool(decoded), decoded ? *name : decoded.error().what()))
                return;
            fixture.check((*decoded)->type() == type, *name);
        }

        // The public spelling is intentionally not the C++ enumerator name.
        auto alias = packet_type_from_name("eNTiTyUPdAtE");
        if (!fixture.check(bool(alias), alias ? "resolve EntityUpdate" : alias.error().what()))
            return;
        fixture.check(std::to_underlying(*alias) == 51u, "EntityUpdate remains wire ID 51");
        auto packet = create_packet(*alias);
        if (!fixture.check(bool(packet), packet ? "construct EntityUpdate" : packet.error().what()))
            return;
        fixture.check(is<EntityUpdateSetPacket>(*packet), "query reaches the concrete packet type");
        fixture.check(is<PacketBase<PacketType::EntityUpdateSet>>(*packet),
                      "query reaches its wire-typed base");
        fixture.check(is<Packet>(*packet), "query reaches the Packet root");
        fixture.check(!is<PacketBase<PacketType::EntityCreate>>(*packet),
                      "query rejects another packet's wire-typed base");
        fixture.check((*packet)->dynamic_type_name().ends_with("EntityUpdateSetPacket"),
                      "report the concrete type name");
        auto name = packet_type_name((*packet)->type());
        if (!fixture.check(bool(name), name ? "look up EntityUpdate name" : name.error().what()))
            return;
        fixture.check(Star::format("on{}Packet", *name) == "onEntityUpdatePacket",
                      "preserve the Lua event name");

        for (std::string_view miss : {"EntityUpdateSet", "日本語"}) {
            auto result = packet_type_from_name(miss);
            fixture.check(!result && result.error().is<MapException>() &&
                              std::string_view(result.error().what()).contains(miss),
                          miss);
        }
        auto invalid = packet_type_from_name(std::string_view("Ping\xff", 5));
        fixture.check(!invalid && invalid.error().is<UnicodeException>(),
                      "reject malformed UTF-8 names");
        RandomService random(473);
        RandomService reference(473);
        for (unsigned wire : {std::to_underlying(PacketType::UniverseMessageResponse) + 1u, 255u}) {
            auto type = static_cast<PacketType>(wire);
            auto unnamed = packet_type_name(type);
            fixture.check(!unnamed && unnamed.error().is<MapException>(),
                          "invalid wire ID has no name");
            auto decoded = create_packet(type);
            fixture.check(!decoded && decoded.error().is<StarPacketException>(),
                          "invalid wire ID cannot be decoded");
            auto outgoing = create_packet(random, type, std::nullopt);
            fixture.check(!outgoing && outgoing.error().is<StarPacketException>(),
                          "invalid wire ID cannot be sent");
        }
        fixture.check(random.next_u64() == reference.next_u64(),
                      "invalid wire IDs consume no random draws");
    });

const GameTestRegistration PACKET_FACTORY_OUTGOING_IDENTITY(
    "UniverseConnections", "PacketFactoryPreservesOutgoingIdentityDraws", [](GameTest& fixture) {
        RandomService random(241);
        RandomService reference(241);
        auto checkIdentity = [&]<std::derived_from<Packet> T>(std::invocable<T const&> auto
                                                                  identity,
                                                              std::optional<Json> const& args =
                                                                  std::nullopt) {
            auto staged = create_packet(T::PACKET_TYPE);
            if (!fixture.check(bool(staged),
                               staged ? "stage packet for decoding" : staged.error().what()))
                return;
            auto stagedPacket = as<T>(*staged);
            if (!fixture.check(bool(stagedPacket), "staging constructs the requested packet type"))
                return;
            fixture.check(std::invoke(identity, std::as_const(*stagedPacket)) == Uuid::nil(),
                          "wire staging leaves identity unset");

            auto outgoing = create_packet(random, T::PACKET_TYPE, args);
            if (!fixture.check(bool(outgoing),
                               outgoing ? "construct outgoing packet" : outgoing.error().what()))
                return;
            auto outgoingPacket = as<T>(*outgoing);
            if (!fixture.check(bool(outgoingPacket),
                               "outgoing factory constructs the requested packet type"))
                return;
            fixture.check(std::invoke(identity, std::as_const(*outgoingPacket)) == Uuid(reference),
                          "outgoing factory generates the next identity from the supplied stream");
        };

        checkIdentity.operator()<ConnectSuccessPacket>(&ConnectSuccessPacket::serverUuid);
        checkIdentity.operator()<ClientConnectPacket>(&ClientConnectPacket::playerUuid);
        checkIdentity.operator()<EntityInteractPacket>(&EntityInteractPacket::requestId);
        checkIdentity.operator()<EntityInteractResultPacket>(
            &EntityInteractResultPacket::requestId);
        checkIdentity.operator()<EntityMessagePacket>(&EntityMessagePacket::uuid);
        checkIdentity.operator()<EntityMessageResponsePacket>(&EntityMessageResponsePacket::uuid);
        checkIdentity.operator()<SystemWorldStartPacket>(
            [](SystemWorldStartPacket const& packet) -> Uuid const& {
                return packet.clientShip.first;
            });
        checkIdentity.operator()<SystemObjectDestroyPacket>(&SystemObjectDestroyPacket::objectUuid);
        checkIdentity.operator()<SystemShipDestroyPacket>(&SystemShipDestroyPacket::shipUuid);
        checkIdentity.operator()<SystemObjectSpawnPacket>(&SystemObjectSpawnPacket::uuid);
        checkIdentity.operator()<UniverseMessage>(&UniverseMessage::uuid);
        checkIdentity.operator()<UniverseMessageResponse>(&UniverseMessageResponse::uuid, Json{});

        auto noIdentity = create_packet(random, PacketType::Ping, std::nullopt);
        fixture.check(bool(noIdentity), "construct outgoing Ping");
        fixture.check(random.next_u64() == reference.next_u64(), "Ping consumes no random draws");

        auto explicitUuid = Uuid::nil();
        auto parsed = create_packet(random, PacketType::EntityMessage,
                                    JsonObject{{"entityId", 42},
                                               {"message", "example"},
                                               {"args", JsonArray{}},
                                               {"uuid", explicitUuid.hex()},
                                               {"fromConnection", 0}});
        if (!fixture.check(bool(parsed),
                           parsed ? "construct EntityMessage from JSON" : parsed.error().what()))
            return;
        auto message = as<EntityMessagePacket>(*parsed);
        fixture.check(message && message->uuid == explicitUuid,
                      "explicit JSON identity replaces the generated identity");
        static_cast<void>(Uuid(reference));
        fixture.check(random.next_u64() == reference.next_u64(),
                      "explicit identity still consumes the historical draw");

        auto invalidJson = create_packet(random, PacketType::EntityMessage, JsonObject{});
        fixture.check(!invalidJson && invalidJson.error().is<JsonException>(),
                      "invalid JSON is rejected");
        static_cast<void>(Uuid(reference));
        fixture.check(random.next_u64() == reference.next_u64(),
                      "invalid JSON still consumes the historical draw");
    });

const GameTestRegistration SUBWORLD_PACKET_REPLACEMENT(
    "UniverseConnections", "SubworldPacketReadReplacesOnlyCompleteGroup", [](GameTest& fixture) {
        ClientSubWorldPackets target(7, {std::make_shared<StepUpdatePacket>(3.0)});
        ClientSubWorldPackets replacement(11, {std::make_shared<StepUpdatePacket>(0.249)});
        DataStreamBuffer wire;
        wire.set_stream_compatibility_version(LEGACY_VERSION);
        if (!fixture.check(bool(replacement.write(wire)), "encode legacy subworld group"))
            return;
        if (!fixture.check(wire.size() == 8 && wire.span().back() == 15,
                           "write one legacy 15-step child"))
            return;
        DataStreamReader first(wire.span());
        first.set_stream_compatibility_version(LEGACY_VERSION);
        if (!fixture.check(bool(target.read(first)) && target.subWorldId == 11 &&
                               target.packets.size() == 1,
                           "replace old group and identity"))
            return;
        auto step = as<StepUpdatePacket>(target.packets.front());
        if (!fixture.check(step && step->remoteTime == 0.25,
                           "children inherit legacy time encoding"))
            return;

        ClientSubWorldPackets incomplete(17, {std::make_shared<StepUpdatePacket>(1.0),
                                              std::make_shared<StepUpdatePacket>(2.0)});
        DataStreamBuffer next;
        if (!fixture.check(bool(incomplete.write(next)), "encode two children"))
            return;
        DataStreamReader truncated(next.span().first(next.size() - 1));
        if (!fixture.check(!target.read(truncated), "reject truncated final child"))
            return;
        if (!fixture.check(target.subWorldId == 11 && target.packets.size() == 1 &&
                               target.packets.front() == step,
                           "failed group preserves previously published child and identity"))
            return;

        DataStreamBuffer empty;
        if (!fixture.check(bool(ClientSubWorldPackets(23, {}).write(empty)), "encode empty group"))
            return;
        DataStreamReader last(empty.span());
        fixture.check(bool(target.read(last)) && target.subWorldId == 23 && target.packets.empty(),
                      "empty group clears the previous generation");
    });

struct SubworldTransmission {
    ClientSubWorldId id;
    bool detach;
    List<String> lookups;

    bool operator==(SubworldTransmission const&) const = default;
};

// Observe the client end of a real server connection. Snapshot the data before
// forwarding: the server takes ownership of each group's child packets.
class SubworldPacketObserver final : public PacketSocket {
public:
    SubworldPacketObserver(std::unique_ptr<LocalPacketSocket> socket,
                           List<SubworldTransmission>& transmissions)
        : socket_(std::move(socket)),
          transmissions_(transmissions) {}

    bool is_open() const override {
        return socket_->is_open();
    }
    void close() override {
        socket_->close();
    }
    std::expected<void, StarException>
    send_packets(List<std::shared_ptr<Packet>> packets) override {
        List<SubworldTransmission> sent;
        for (auto const& packet : packets) {
            if (auto group = as_ref<ClientSubWorldPackets>(*packet)) {
                auto& transmission =
                    sent.emplace_back(group->get().subWorldId, false, List<String>{});
                for (auto const& child : group->get().packets)
                    if (auto lookup = as_ref<FindUniqueEntityPacket>(*child))
                        transmission.lookups.push_back(lookup->get().uniqueEntityId);
            } else if (auto request = as_ref<ClientSubWorldRequest>(*packet);
                       request && std::holds_alternative<std::monostate>(request->get().worldId)) {
                sent.emplace_back(request->get().subWorldId, true, List<String>{});
            }
        }
        if (auto forwarded = socket_->send_packets(std::move(packets)); !forwarded)
            return std::unexpected(std::move(forwarded.error()));
        transmissions_.append_range(std::move(sent));
        return {};
    }
    std::expected<List<std::shared_ptr<Packet>>, StarException> receive_packets() override {
        return socket_->receive_packets();
    }
    bool sent_packets_pending() const override {
        return socket_->sent_packets_pending();
    }
    std::expected<bool, StarException> write_data() override {
        return socket_->write_data();
    }
    std::expected<bool, StarException> read_data() override {
        return socket_->read_data();
    }
    std::expected<void, StarException>
    wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) override {
        return socket_->wait_for_data(writable, deadline);
    }
    void set_net_rules(NetCompatibilityRules rules) override {
        socket_->set_net_rules(rules);
    }
    NetCompatibilityRules net_rules() const override {
        return socket_->net_rules();
    }
private:
    std::unique_ptr<LocalPacketSocket> socket_;
    List<SubworldTransmission>& transmissions_;
};

class SubworldUpdateFailureSink final : public LogSink {
public:
    SubworldUpdateFailureSink() {
        set_level(LogLevel::Info);
    }
    std::expected<void, StarException> log(std::string_view message, LogLevel level) override {
        if (level == LogLevel::Info && message == "subworld fixture update") {
            ++failures;
            return std::unexpected(StarException("Subworld fixture log sink failure"));
        }
        if (level == LogLevel::Error && message.starts_with("WorldClientThread error:"))
            ++reports;
        return {};
    }

    std::atomic<unsigned> failures{};
    std::atomic<unsigned> reports{};
};

const GameTestRegistration SUBWORLD_RETIREMENT(
    "UniverseConnections", "SubworldRetirementFencesMailboxAndIdReuse", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"add","path":"/universeScriptContexts","value":{"subWorldFence":["/subworld_universe.lua"]}},
    {"op":"add","path":"/subWorldScriptContexts","value":{"subWorldFence":["/subworld_mailbox.lua"]}}
  ])"),
                                     File::relative_to(overlay, "client.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(
    function init()
      message.setHandler("subworldDeferredReply", subWorldFence.deferReply)
      message.setHandler("subworldMainSessionEcho", function(_, _, payload)
        return payload
      end)
    end
    function onClientSubWorldRejectPacket()
      subWorldFence.interceptRejection()
    end
    function subWorldRejected(id)
      subWorldFence.recordRejection(id)
    end
    function uninit()
      subWorldFence.testShutdownAdmission()
    end
  )"),
                                     File::relative_to(overlay, "subworld_universe.lua")));
        ASSERT_TRUE(File::write_file(String(R"(
    local steps = 0
    function init()
      script.setUpdateDelta(1)
      message.setHandler("subworldSteps", function()
        return steps
      end)
      local generation = root.getConfiguration("subWorldTestGeneration") + 1
      root.setConfiguration("subWorldTestGeneration", generation)
      message.setHandler("subworldObserve", function(_, _, tag)
        return {generation, tag}
      end)
      message.setHandler("subworldDeferred", function()
        local pending = universe.sendOwnUniverseMessage("subworldDeferredReply")
        root.setConfiguration("subWorldTestDeferredDispatched", true)
        return pending
      end)
      message.setHandler("subworldQueueLookup", function(_, _, uniqueId)
        world.findUniqueEntity(uniqueId)
        return true
      end)
      message.setHandler("subworldNaturalRetire", function()
        world.findUniqueEntity("subworldFenceFirst")
        world.findUniqueEntity("subworldFenceLast")
        world.unload()
        return true
      end)
    end
    function update()
      steps = steps + 1
      if root.getConfiguration("subWorldTestFault") then
        sb.logInfo("subworld fixture update")
      end
    end
  )"),
                                     File::relative_to(overlay, "subworld_mailbox.lua")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto config = (*root)->configuration();
        ASSERT_TRUE(config);
        ASSERT_TRUE((*config)->set("disallowClientSubWorlds", true));
        ASSERT_TRUE((*config)->set("subWorldTestGeneration", 0));
        ASSERT_TRUE((*config)->set("subWorldTestDeferredDispatched", false));
        ASSERT_TRUE((*config)->set("subWorldTestFault", false));

        bool cancelAtRejection = true;
        bool staleRejectionSeen = false;
        bool rejectedDuringShutdown = false;
        WorldId ship;
        List<ClientSubWorldId> reportedRejections;
        auto deferredReply = RpcPromise<Json>::make_pair();
        List<SubworldTransmission> transmissions;
        auto universe = TestUniverse::create(**root, Vec2U(100, 100));
        ASSERT_TRUE(universe) << universe.error().what();
        auto& client = *(*universe)->client();
        auto& server = *(*universe)->server();
        auto waitUntil = [&](auto&& condition, bool updateClient = true) {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!condition()) {
                if (std::chrono::steady_clock::now() >= deadline)
                    return false;
                if (updateClient) {
                    auto updated = (*universe)->update();
                    if (!updated) {
                        ADD_FAILURE() << updated.error().what();
                        return false;
                    }
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
            return true;
        };

        // Reconnect the fixture's real client through the observing socket;
        // the server side remains an ordinary unmodified local connection.
        auto player = client.main_player();
        ASSERT_TRUE(client.disconnect());
        ASSERT_TRUE(waitUntil([&] { return server.number_of_clients() == 0; }, false));
        // The observed session needs a live main world, not a freshly generated intro mission.
        player->log().set_intro_complete(true);
        ASSERT_TRUE(client.set_main_player(std::move(player)));
        auto pair = LocalPacketSocket::open_pair();
        ASSERT_TRUE(server.add_client(UniverseConnection(std::move(pair.first))));
        auto connected =
            client.connect(UniverseConnection(
                               std::make_unique<SubworldPacketObserver>(std::move(pair.second),
                                                                        transmissions)),
                           true, "", "", false);
        ASSERT_TRUE(connected) << connected.error().what();
        ASSERT_FALSE(*connected) << (*connected)->utf8();
        ASSERT_TRUE(
            client.client_context()->net_compatibility_rules().supports_sub_world_retirement());
        auto uuid = client.main_player()->uuid();
        ASSERT_TRUE(uuid);
        ship = ClientShipWorldId(*uuid);
        auto id = client.create_sub_world();
        ASSERT_TRUE(id) << id.error().what();
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("interceptRejection",
                                                [&]() -> std::expected<void, StarException> {
                                                    if (!std::exchange(cancelAtRejection, false))
                                                        return {};
                                                    staleRejectionSeen = true;
                                                    return client.destroy_sub_world_on_world(ship);
                                                }));
        ASSERT_TRUE(callbacks.register_callback("recordRejection", [&](ClientSubWorldId rejected) {
            reportedRejections.push_back(rejected);
        }));
        ASSERT_TRUE(callbacks.register_callback("deferReply", [&] { return deferredReply.first; }));
        ASSERT_TRUE(
            callbacks
                .register_callback("testShutdownAdmission",
                                   [&]() -> std::expected<void, StarException> {
                                       auto message =
                                           client
                                               .send_sub_world_on_world_message(ship,
                                                                                "subworldObserve");
                                       if (!message)
                                           return std::unexpected(std::move(message.error()));
                                       auto failed = message->failed();
                                       if (!failed)
                                           return std::unexpected(std::move(failed.error()));
                                       rejectedDuringShutdown =
                                           *failed && !client.create_sub_world() &&
                                           !client.sub_world_exists_on_world(ship);
                                       return {};
                                   }));
        ASSERT_TRUE(client.set_lua_callbacks("subWorldFence", callbacks));
        ASSERT_TRUE(client.start_lua_scripts());
        auto script = client.script_context("subWorldFence");
        ASSERT_TRUE(script && script->context()) << "load the isolated universe script";
        auto hook = script->context()->get<LuaFunction>("onClientSubWorldRejectPacket");
        ASSERT_TRUE(hook) << hook.error().what();

        ASSERT_TRUE(waitUntil([&] {
            return client.is_connected() && client.world_client()->in_world();
        })) << "connected="
            << client.is_connected()
            << ", disconnect reason=" << client.disconnect_reason().value_or("<none>").utf8();
        std::weak_ptr<WorldClient> const mainWorld = client.world_client();
        auto const connectionId = client.client_context()->connection_id();
        auto isFinished = [](RpcPromise<Json> const& promise) {
            auto status = promise.finished();
            EXPECT_TRUE(status);
            return status && *status;
        };
        auto awaitDeferredDispatch = [&] {
            return waitUntil(
                [&] { return (*config)->get("subWorldTestDeferredDispatched") == Json(true); });
        };
        auto const detached = List<SubworldTransmission>{{*id, true, {}}};

        ASSERT_TRUE(client.set_sub_world_world(*id, ship));
        auto old = client.send_sub_world_on_world_message(ship, "subworldObserve", {"discard"});
        ASSERT_TRUE(old);
        EXPECT_FALSE(isFinished(*old));
        EXPECT_TRUE(client.sub_world_exists_on_world(ship));
        // The real server rejected the request. The Lua packet interceptor
        // retires it before native dispatch of that same ID-only rejection.
        ASSERT_TRUE(waitUntil([&] { return staleRejectionSeen || isFinished(*old); }))
            << "the server never rejected the disallowed subworld";
        ASSERT_TRUE(staleRejectionSeen) << "the packet interceptor did not retire the assignment";
        EXPECT_EQ(old->status(), RpcPromiseStatus::Failed);
        EXPECT_FALSE(client.sub_world_exists_on_world(ship));
        EXPECT_TRUE(reportedRejections.empty());
        EXPECT_FALSE(client.set_sub_world_world(*id, ship))
            << "the old rejection cannot release a slot awaiting the detach acknowledgment";

        ASSERT_TRUE(waitUntil([&] { return bool(client.set_sub_world_world(*id, ship)); }));
        auto denied = client.send_sub_world_on_world_message(ship, "subworldObserve", {"denied"});
        ASSERT_TRUE(denied);
        ASSERT_TRUE(waitUntil([&] { return !reportedRejections.empty(); }));
        EXPECT_EQ(reportedRejections, (List<ClientSubWorldId>{*id}));
        EXPECT_EQ(denied->status(), RpcPromiseStatus::Failed);
        EXPECT_FALSE(client.sub_world_exists_on_world(ship));

        ASSERT_TRUE((*config)->set("disallowClientSubWorlds", false));
        ASSERT_TRUE(client.set_sub_world_world(*id, ship));
        auto first = client.send_sub_world_on_world_message(ship, "subworldObserve", {"first"});
        ASSERT_TRUE(first);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*first); }));
        EXPECT_EQ(first->result(), Json(JsonArray{1, "first"}));

        auto readWorkerSteps = [&]() -> std::expected<std::uint64_t, StarException> {
            auto sample = client.send_sub_world_on_world_message(ship, "subworldSteps");
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (!waitUntil([&] { return isFinished(*sample); }, false))
                return std::unexpected(
                    StarException("Subworld did not answer a step-count request"));
            auto result = sample->result();
            if (!result)
                return std::unexpected(std::move(result.error()));
            if (!*result)
                return std::unexpected(StarException("Subworld step-count request had no reply"));
            return (**result).to_uint();
        };
        // This local server and client share a Root. Change its live scale
        // without pumping the owner; the worker must still answer at scale zero.
        ASSERT_TRUE(server.set_timescale(0.0f));
        ASSERT_TRUE(readWorkerSteps());  // Allow a step already in progress.
        auto pausedSteps = readWorkerSteps();
        ASSERT_TRUE(pausedSteps) << pausedSteps.error().what();
        auto stillPaused = readWorkerSteps();
        ASSERT_TRUE(stillPaused) << stillPaused.error().what();
        EXPECT_EQ(*stillPaused, *pausedSteps);
        ASSERT_TRUE(server.set_timescale(1.0f));
        ASSERT_TRUE(readWorkerSteps());  // Allow the last zero-scale step.
        auto resumedSteps = readWorkerSteps();
        ASSERT_TRUE(resumedSteps) << resumedSteps.error().what();
        EXPECT_GT(*resumedSteps, *stillPaused);

        auto deferred = client.send_sub_world_on_world_message(ship, "subworldDeferred");
        ASSERT_TRUE(deferred);
        ASSERT_TRUE(awaitDeferredDispatch())
            << "the ready worker never dispatched the deferred message";
        EXPECT_FALSE(isFinished(*deferred));
        transmissions.clear();
        auto discard = client.send_sub_world_on_world_message(ship, "subworldQueueLookup",
                                                              {"subworldFenceDiscard"});
        ASSERT_TRUE(discard);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*discard); }, false));
        ASSERT_EQ(discard->result(), Json(true));
        // The next mailbox dispatch runs after the previous tick has published
        // its lookup. Leave it unread by the owner, then explicitly stop.
        auto afterDiscard =
            client.send_sub_world_on_world_message(ship, "subworldObserve", {"after discard"});
        ASSERT_TRUE(afterDiscard);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*afterDiscard); }, false));
        ASSERT_EQ(afterDiscard->result(), Json(JsonArray{1, "after discard"}));
        ASSERT_TRUE(client.destroy_sub_world_on_world(ship));
        EXPECT_EQ(deferred->status(), RpcPromiseStatus::Cancelled);
        EXPECT_FALSE(client.sub_world_exists_on_world(ship));
        EXPECT_FALSE(client.set_sub_world_world(*id, ship));

        ASSERT_TRUE(waitUntil([&] { return bool(client.set_sub_world_world(*id, ship)); }));
        EXPECT_EQ(transmissions, detached) << "explicit stop must not forward the old world batch";
        auto second = client.send_sub_world_on_world_message(ship, "subworldObserve", {"second"});
        ASSERT_TRUE(second);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*second); }));
        EXPECT_EQ(second->result(), Json(JsonArray{2, "second"}));

        ASSERT_TRUE((*config)->set("subWorldTestDeferredDispatched", false));
        auto naturalPending = client.send_sub_world_on_world_message(ship, "subworldDeferred");
        ASSERT_TRUE(naturalPending);
        ASSERT_TRUE(awaitDeferredDispatch());
        EXPECT_FALSE(isFinished(*naturalPending));
        transmissions.clear();
        auto natural = client.send_sub_world_on_world_message(ship, "subworldNaturalRetire");
        ASSERT_TRUE(natural);
        // Do not advance the owner. Cancellation of an already-dispatched
        // deferred reply witnesses worker exit after the final batch was published.
        ASSERT_TRUE(waitUntil([&] { return isFinished(*naturalPending); }, false));
        ASSERT_EQ(naturalPending->status(), RpcPromiseStatus::Cancelled);
        ASSERT_EQ(natural->result(), Json(true));
        ASSERT_TRUE(client.sub_world_exists_on_world(ship));
        ASSERT_TRUE(transmissions.empty());
        ASSERT_TRUE(waitUntil([&] { return !client.sub_world_exists_on_world(ship); }));
        EXPECT_FALSE(client.set_sub_world_world(*id, ship)) << "detach needs the server's fence";
        ASSERT_TRUE(waitUntil([&] { return bool(client.set_sub_world_world(*id, ship)); }));
        ASSERT_FALSE(transmissions.empty());
        EXPECT_EQ(transmissions.back(), detached.front());
        List<SubworldTransmission> naturalTail;
        for (auto const& transmission : transmissions)
            if (transmission.detach || !transmission.lookups.empty())
                naturalTail.push_back(transmission);
        EXPECT_EQ(naturalTail,
                  (List<SubworldTransmission>{{*id,
                                               false,
                                               {"subworldFenceFirst", "subworldFenceLast"}},
                                              {*id, true, {}}}));

        ASSERT_TRUE((*config)->set("subWorldTestDeferredDispatched", false));
        auto faultPending = client.send_sub_world_on_world_message(ship, "subworldDeferred");
        ASSERT_TRUE(faultPending);
        ASSERT_TRUE(awaitDeferredDispatch());
        EXPECT_FALSE(isFinished(*faultPending));
        auto failureSink = std::make_shared<SubworldUpdateFailureSink>();
        (*root)->logger().add_sink(failureSink);
        auto removeSink = make_scope_exit([&] { (*root)->logger().remove_sink(failureSink); });
        // Park the owner so this marked group cannot already be in the connection.
        auto faultLookup = client.send_sub_world_on_world_message(ship, "subworldQueueLookup",
                                                                  {"subworldFenceFault"});
        ASSERT_TRUE(faultLookup);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*faultLookup); }, false));
        ASSERT_EQ(faultLookup->result(), Json(true));
        auto afterLookup =
            client.send_sub_world_on_world_message(ship, "subworldObserve", {"queued"});
        ASSERT_TRUE(afterLookup);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*afterLookup); }, false));
        ASSERT_EQ(afterLookup->result(), Json(JsonArray{3, "queued"}));
        ASSERT_TRUE((*config)->set("subWorldTestFault", true));
        ASSERT_TRUE(waitUntil([&] { return isFinished(*faultPending); }, false));
        ASSERT_EQ(faultPending->status(), RpcPromiseStatus::Cancelled);
        ASSERT_EQ(failureSink->failures.load(), 1u);
        ASSERT_TRUE((*config)->set("subWorldTestFault", false));
        transmissions.clear();
        ASSERT_TRUE(waitUntil([&] { return !client.sub_world_exists_on_world(ship); }));
        EXPECT_FALSE(client.set_sub_world_world(*id, ship));

        auto echo = server.send_universe_message(connectionId, "subworldMainSessionEcho",
                                                 {"main session survived"});
        ASSERT_TRUE(echo);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*echo); }));
        EXPECT_EQ(echo->result(), Json("main session survived"));
        ASSERT_TRUE(client.is_connected());
        EXPECT_EQ(client.client_context()->connection_id(), connectionId);
        ASSERT_EQ(client.world_client(), mainWorld.lock());
        EXPECT_TRUE(client.world_client()->in_world());

        ASSERT_TRUE(waitUntil([&] { return bool(client.set_sub_world_world(*id, ship)); }));
        ASSERT_FALSE(transmissions.empty());
        EXPECT_EQ(transmissions.back(), detached.front());
        EXPECT_EQ(std::ranges::count(transmissions, true, &SubworldTransmission::detach), 1);
        for (auto const& transmission : transmissions)
            EXPECT_FALSE(transmission.lookups.contains("subworldFenceFault"))
                << "the faulted worker must discard groups not yet handed to the connection";
        EXPECT_EQ(failureSink->reports.load(), 1u);
        auto afterFault =
            client.send_sub_world_on_world_message(ship, "subworldObserve", {"after fault"});
        ASSERT_TRUE(afterFault);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*afterFault); }));
        EXPECT_EQ(afterFault->result(), Json(JsonArray{4, "after fault"}));
        ASSERT_TRUE(client.destroy_sub_world_on_world(ship));
        auto replacement = client.get_sub_world_on_world(ship);
        ASSERT_TRUE(replacement);
        EXPECT_NE(*replacement, *id);
        auto disconnected =
            client.send_sub_world_on_world_message(ship, "subworldObserve", {"disconnect"});
        ASSERT_TRUE(disconnected);
        ASSERT_TRUE((*universe)->close());
        EXPECT_EQ(disconnected->status(), RpcPromiseStatus::Failed);
        EXPECT_TRUE(rejectedDuringShutdown);
    });

const GameTestRegistration LOG_MAP_BROADCAST(
    "UniverseConnections", "LogMapBroadcastRetainsWireAndLocalPacket", [](GameTest& fixture) {
        LogMap logMap;
        logMap.set_value("z", "last");
        logMap.set_value("a", "first");
        auto batch = std::make_shared<LogMapUpdate>(logMap.drain());
        auto local = LocalPacketSocket::open_pair();
        ASSERT_TRUE(local.first->send_packets({batch}));
        logMap.set_value("z", "next batch");

        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto tcp = TcpPacketSocket::open(fixture.root().logger(), std::move(pair->first));
        ASSERT_TRUE(tcp) << tcp.error().what();
        UniverseConnection sender(std::move(*tcp));
        auto peer = TcpPacketSocket::open(fixture.root().logger(), std::move(pair->second));
        ASSERT_TRUE(peer) << peer.error().what();
        UniverseConnection receiver(std::move(*peer));
        ASSERT_TRUE(sender.push_single(batch));
        ASSERT_EQ(sender.send_all(2000), true);
        ASSERT_EQ(receiver.receive_any(2000), true);
        auto received = receiver.pull_single();
        ASSERT_TRUE(received);
        auto decoded = as<LogMapUpdate>(*received);
        ASSERT_TRUE(decoded);
        EXPECT_EQ(decoded->map, batch->map);
        auto forwarded = local.second->receive_packets();
        ASSERT_TRUE(forwarded);
        ASSERT_EQ(forwarded->size(), 1u);
        EXPECT_EQ(forwarded->front(), batch);
        EXPECT_EQ(batch->compression_mode(), PacketCompressionMode::Automatic);
        EXPECT_EQ(logMap.get_value("z"), "next batch");

        DataStreamBuffer wire;
        ASSERT_TRUE(batch->write(wire));
        DataStreamBuffer expected;
        ASSERT_TRUE(expected.write_vlq_u(2));
        for (auto const& field : std::array<String, 4>{"a", "first", "z", "last"})
            ASSERT_TRUE(expected.write(field));
        EXPECT_EQ(wire.data(), expected.data());
    });

const GameTestRegistration
    UNIVERSE_CONNECTIONS_WORLD_UPDATE_PACKETS_TRANSFER_RVALUES_AND_COPY_LVALUES(
        "UniverseConnections", "WorldUpdatePacketsTransferRvaluesAndCopyLvalues", [](GameTest&) {
            ByteArray parameters(4096, 'p');
            auto parametersAllocation = parameters.span().data();
            WorldParametersUpdatePacket movedParameters(std::move(parameters));
            EXPECT_EQ(movedParameters.parametersData.span().data(), parametersAllocation);
            EXPECT_TRUE(parameters.empty());
            WorldParametersUpdatePacket copiedParameters(movedParameters.parametersData);
            EXPECT_NE(copiedParameters.parametersData.span().data(), parametersAllocation);
            EXPECT_EQ(copiedParameters.parametersData, movedParameters.parametersData);

            ByteArray delta(4096, 'd');
            auto deltaAllocation = delta.span().data();
            WorldClientStateUpdatePacket movedDelta(std::move(delta));
            EXPECT_EQ(movedDelta.worldClientStateDelta.span().data(), deltaAllocation);
            EXPECT_TRUE(delta.empty());
            WorldClientStateUpdatePacket copiedDelta(movedDelta.worldClientStateDelta);
            EXPECT_NE(copiedDelta.worldClientStateDelta.span().data(), deltaAllocation);
            EXPECT_EQ(copiedDelta.worldClientStateDelta, movedDelta.worldClientStateDelta);
        });

const GameTestRegistration ENTITY_UPDATE_SNAPSHOT(
    "UniverseConnections", "EntitySnapshotSharesWireAcrossBatchesAndPreservesOrder",
    [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto transport = TcpPacketSocket::open(fixture.root().logger(), std::move(pair->first));
        ASSERT_TRUE(transport) << transport.error().what();
        auto& socket = **transport;
        ExecutionRuntime runtime("entity snapshot", 2);
        SimulationBatches batches(runtime);

        auto updates = std::make_shared<EntityUpdateSetPacket>(MIN_CLIENT_SUB_WORLD_CONNECTION_ID);
        updates->set_compression_mode(PacketCompressionMode::Disabled);
        for (EntityId id = -2050; id <= 2050; ++id)
            updates->deltas[id] = ByteArray((id + 2050) % 131, static_cast<char>(id));
        updates->deltas[std::numeric_limits<EntityId>::min()] = ByteArray(16384, 'a');
        updates->deltas[std::numeric_limits<EntityId>::max()] = ByteArray();
        DataStreamBuffer expected;
        expected.set_stream_compatibility_version(LEGACY_VERSION);
        ASSERT_TRUE(updates->write(expected));
        updates->prepare_snapshot(batches);

        socket.set_net_rules(LEGACY_VERSION);
        auto legacy = socket.prepare_packets({updates});
        ASSERT_TRUE(legacy);
        ASSERT_EQ(legacy->groups.size(), 1u);
        auto bytes = legacy->groups.front().bytes();
        ASSERT_TRUE(std::ranges::equal(bytes, expected.span()));

        socket.set_net_rules(OPEN_PROTOCOL_VERSION);
        socket.set_compression_stream_enabled(true);
        auto streamed = socket.prepare_packets({updates, updates});
        ASSERT_TRUE(streamed);
        ASSERT_EQ(streamed->groups.size(), 2u);
        for (auto const& group : streamed->groups) {
            EXPECT_EQ(group.bytes().data(), bytes.data());
            EXPECT_TRUE(std::ranges::equal(group.bytes(), expected.span()));
        }

        auto heartbeat = std::make_shared<EntityUpdateSetPacket>(SERVER_CONNECTION_ID);
        heartbeat->set_compression_mode(PacketCompressionMode::Disabled);
        heartbeat->prepare_snapshot(batches);
        socket.set_compression_stream_enabled(false);
        auto joined = socket.prepare_packets({updates, heartbeat, updates});
        ASSERT_TRUE(joined);
        ASSERT_EQ(joined->groups.size(), 1u);
        DataStreamReader reader(joined->groups.front().bytes());
        EntityUpdateSetPacket decoded;
        for (auto const& source : {updates, heartbeat, updates}) {
            ASSERT_TRUE(decoded.read(reader));
            EXPECT_EQ(decoded.forConnection, source->forConnection);
            EXPECT_EQ(decoded.deltas, source->deltas);
        }
        EXPECT_EQ(reader.remaining(), 0u);

        // No lane may be published when the runtime retires. The new batch
        // must use this edit, but already accepted batches retain the old one.
        ASSERT_TRUE(runtime.finish());
        updates->deltas[7] = ByteArray(128, 'z');
        updates->prepare_snapshot(batches);
        auto fresh = socket.prepare_packets({updates});
        ASSERT_TRUE(fresh);
        ASSERT_EQ(fresh->groups.size(), 1u);
        reader.reset(fresh->groups.front().bytes());
        ASSERT_TRUE(decoded.read(reader));
        EXPECT_EQ(decoded.deltas, updates->deltas);
        EXPECT_EQ(reader.remaining(), 0u);
        updates.reset();

        ASSERT_TRUE(socket.send_prepared(*legacy));
        DataStreamReader wire(SocketTestAccess::pending_plain(socket));
        ASSERT_EQ(wire.read<PacketType>(), PacketType::EntityUpdateSet);
        ASSERT_EQ(wire.read_vlq_i(), static_cast<std::int64_t>(expected.size()));
        ASSERT_EQ(wire.remaining(), expected.size());
        EXPECT_TRUE(std::ranges::equal(wire.span().last(expected.size()), expected.span()));
    });

const GameTestRegistration TCP_BATCH_PUBLICATION(
    "UniverseConnections", "TcpFailedBatchPreservesQueueAndStreamGrouping", [](GameTest& fixture) {
        for (bool streaming : {false, true}) {
            std::string_view mode = streaming ? "TCP streaming" : "TCP legacy";
            auto pair = connection_test_tcp_pair(fixture.root().logger());
            if (!fixture.check(bool(pair), pair ? mode : pair.error().what()))
                return;
            auto transport = TcpPacketSocket::open(fixture.root().logger(), std::move(pair->first));
            if (!fixture.check(bool(transport), transport ? mode : transport.error().what()))
                return;
            auto& socket = **transport;
            socket.set_net_rules(LEGACY_VERSION);
            socket.set_compression_stream_enabled(streaming);
            SocketTestAccess::hold_outgoing_stats_window(socket);

            if (!fixture.check(!socket.send_packets({std::make_shared<ProtocolRequestPacket>(99),
                                                     std::make_shared<StepUpdatePacket>(-1.0)}),
                               Star::format("{} rejects the first failing batch", mode)))
                return;
            fixture.check(!socket.sent_packets_pending(),
                          Star::format("{} does not publish the failing batch", mode));
            fixture.check(SocketTestAccess::outgoing_window_total(socket) == 0u,
                          Star::format("{} does not account for the failing batch", mode));
            if (!fixture.check(bool(socket.send_packets(
                                   {std::make_shared<ProtocolRequestPacket>(70)})),
                               Star::format("{} queues the first valid frame", mode)))
                return;
            auto first = connection_test_frame(70);
            if (!fixture.check(bool(first), first ? mode : first.error().what()))
                return;
            fixture.check(std::ranges::equal(SocketTestAccess::pending_plain(socket),
                                             first->span()),
                          Star::format("{} queues the expected first frame", mode));

            if (!fixture.check(!socket.send_packets({std::make_shared<ProtocolRequestPacket>(99),
                                                     std::make_shared<StepUpdatePacket>(-1.0)}),
                               Star::format("{} rejects a failing append", mode)))
                return;
            fixture.check(std::ranges::equal(SocketTestAccess::pending_plain(socket),
                                             first->span()),
                          Star::format("{} preserves existing output after a failing append",
                                       mode));
            if (!fixture.check(bool(socket.send_packets(
                                   {std::make_shared<ProtocolRequestPacket>(71),
                                    std::make_shared<ProtocolRequestPacket>(72)})),
                               Star::format("{} appends the next valid batch", mode)))
                return;

            DataStreamBuffer expected(std::move(*first));
            if (!fixture.check(expected.seek(expected.size()) &&
                                   expected.write(PacketType::ProtocolRequest) &&
                                   expected.write_vlq_i(streaming ? sizeof(VersionNumber)
                                                                  : 2 * sizeof(VersionNumber)) &&
                                   expected.write(VersionNumber{71}),
                               Star::format("{} encodes the expected valid append", mode)))
                return;
            if (streaming) {
                if (!fixture.check(expected.write(PacketType::ProtocolRequest) &&
                                       expected.write_vlq_i(sizeof(VersionNumber)),
                                   "TCP streaming encodes a separate header for the second packet"))
                    return;
            }
            if (!fixture.check(bool(expected.write(VersionNumber{72})),
                               Star::format("{} encodes the expected final packet", mode)))
                return;
            fixture.check(std::ranges::equal(SocketTestAccess::pending_plain(socket),
                                             expected.span()),
                          Star::format("{} queues the expected frames in order", mode));
            fixture
                .check(SocketTestAccess::outgoing_window_total(socket) ==
                           (streaming ? 0 : 3 * sizeof(VersionNumber)),
                       Star::
                           format("{} counts only committed payload bytes before the native write",
                                  mode));
            auto stats = SocketTestAccess::finish_outgoing_stats_window(socket);
            fixture
                .check(stats.worstPacketSize == 3 * sizeof(VersionNumber) &&
                           stats.worstPacketType == PacketType::ProtocolRequest,
                       Star::format("{} includes only committed packets in the outgoing statistics",
                                    mode));
        }
    });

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

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_PARTIAL_DRAIN_PRESERVES_WIRE_AND_APPEND_ORDER(
    "UniverseConnections", "TcpPartialDrainPreservesWireAndAppendOrder", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [outgoing, incoming] = std::move(*pair);
        ASSERT_TRUE(incoming->set_non_blocking(true));
        auto transport = TcpPacketSocket::open(fixture.root().logger(), std::move(outgoing));
        ASSERT_TRUE(transport) << transport.error().what();
        auto parameters = std::make_shared<WorldParametersUpdatePacket>(ByteArray(8192, 'p'));
        parameters->set_compression_mode(PacketCompressionMode::Disabled);
        DataStreamBuffer payload;
        ASSERT_TRUE(parameters->write(payload));
        DataStreamBuffer expected;
        ASSERT_TRUE(expected.write(parameters->type()));
        ASSERT_TRUE(expected.write_vlq_i(payload.size()));
        ASSERT_TRUE(expected.write_data(payload.span()));
        ASSERT_TRUE((*transport)->send_packets({parameters}));
        ASSERT_EQ((*transport)->write_data_bounded(0), false);
        EXPECT_EQ((*transport)->pending_send_bytes(), expected.size());
        ASSERT_EQ((*transport)->write_data_bounded(128), true);
        ASSERT_TRUE((*transport)->sent_packets_pending());
        auto pending = SocketTestAccess::pending_plain(**transport);
        ASSERT_LT(pending.size(), expected.size());
        EXPECT_LE(expected.size() - pending.size(), 128u);
        ASSERT_FALSE(pending.empty());
        EXPECT_TRUE(std::ranges::equal(pending, expected.span().last(pending.size())));

        auto delta = std::make_shared<WorldClientStateUpdatePacket>(ByteArray(4096, 'd'));
        delta->set_compression_mode(PacketCompressionMode::Disabled);
        DataStreamBuffer deltaPayload;
        ASSERT_TRUE(delta->write(deltaPayload));
        ASSERT_TRUE(expected.write(delta->type()));
        ASSERT_TRUE(expected.write_vlq_i(deltaPayload.size()));
        ASSERT_TRUE(expected.write_data(deltaPayload.span()));
        ASSERT_TRUE((*transport)->send_packets({delta}));

        ByteArray wire;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (wire.size() < expected.size() &&
               (deadline - std::chrono::steady_clock::now()).count() > 0) {
            std::array<char, 65536> buffer;
            auto received = incoming->receive(buffer);
            ASSERT_TRUE(received) << received.error().what();
            wire.append(std::span<char const>(buffer).first(*received));
            auto written = (*transport)->write_data();
            ASSERT_TRUE(written) << written.error().what();
            if (*received == 0 && !*written)
                ASSERT_TRUE(wait_for_wire_progress(*incoming, **transport,
                                                   expected.size() - wire.size(), deadline));
        }
        ASSERT_EQ(wire, expected.data())
            << "received=" << wire.size() << " expected=" << expected.size();
        EXPECT_FALSE((*transport)->sent_packets_pending());
        // Decode the actual captured wire, including both differently typed frames.
        DataStreamExternalBuffer frames(wire.span());
        for (auto const& packet : List<std::shared_ptr<Packet>>{parameters, delta}) {
            ASSERT_EQ(frames.read<PacketType>(), packet->type());
            auto length = frames.read_vlq_i();
            ASSERT_TRUE(length) << length.error().what();
            auto position = frames.pos();
            ASSERT_TRUE(position) << position.error().what();
            ASSERT_GE(*length, 0);
            DataStreamExternalBuffer body(frames.span().subspan(*position, *length));
            auto decoded = create_packet(packet->type());
            ASSERT_TRUE(decoded) << decoded.error().what();
            ASSERT_TRUE((*decoded)->read(body));
            ASSERT_EQ(body.at_end(), true);
            DataStreamBuffer roundTrip;
            ASSERT_TRUE((*decoded)->write(roundTrip));
            DataStreamBuffer original;
            ASSERT_TRUE(packet->write(original));
            EXPECT_EQ(roundTrip.data(), original.data());
            ASSERT_TRUE(frames.seek(*length, IOSeek::Relative));
        }
        EXPECT_EQ(frames.at_end(), true);
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_COMPRESSED_TAIL_PRECEDES_NEW_PLAIN_FRAMES(
    "UniverseConnections", "TcpCompressedTailPrecedesNewPlainFrames", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [outgoing, incoming] = std::move(*pair);
        ASSERT_TRUE(incoming->set_non_blocking(true));
        auto transport = TcpPacketSocket::open(fixture.root().logger(), std::move(outgoing));
        ASSERT_TRUE(transport) << transport.error().what();
        (*transport)->set_compression_stream_enabled(true);
        ByteArray bytes(8192, 0);
        std::uint32_t state = 0x12345678;
        for (auto& byte : bytes) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            byte = static_cast<char>(state);
        }
        auto parameters = std::make_shared<WorldParametersUpdatePacket>(std::move(bytes));
        ASSERT_TRUE((*transport)->send_packets({parameters}));
        ByteArray original(SocketTestAccess::pending_plain(**transport));
        auto compressor = CompressionStream::create();
        ASSERT_TRUE(compressor) << compressor.error().what();
        auto encoded = compressor->compress(original);
        ASSERT_TRUE(encoded) << encoded.error().what();
        ByteArray expected = std::move(*encoded);
        auto compressedSize = expected.size();
        ASSERT_EQ((*transport)->write_data_bounded(128), true);
        ASSERT_TRUE((*transport)->sent_packets_pending());
        ASSERT_FALSE(SocketTestAccess::pending_compressed(**transport).empty());
        EXPECT_LE(compressedSize - SocketTestAccess::pending_compressed(**transport).size(), 128u);
        EXPECT_TRUE(SocketTestAccess::pending_plain(**transport).empty());

        (*transport)->set_compression_stream_enabled(false);
        auto plain = connection_test_frame(73);
        ASSERT_TRUE(plain) << plain.error().what();
        expected.append(*plain);
        auto request = std::make_shared<ProtocolRequestPacket>(73);
        request->set_compression_mode(PacketCompressionMode::Disabled);
        ASSERT_TRUE((*transport)->send_packets({request}));
        EXPECT_TRUE((*transport)->sent_packets_pending());
        ByteArray wire;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (wire.size() < expected.size() &&
               (deadline - std::chrono::steady_clock::now()).count() > 0) {
            std::array<char, 65536> buffer;
            auto received = incoming->receive(buffer);
            ASSERT_TRUE(received) << received.error().what();
            wire.append(std::span<char const>(buffer).first(*received));
            auto written = (*transport)->write_data();
            ASSERT_TRUE(written) << written.error().what();
            if (*received == 0 && !*written)
                ASSERT_TRUE(wait_for_wire_progress(*incoming, **transport,
                                                   expected.size() - wire.size(), deadline));
        }
        ASSERT_EQ(wire, expected) << "received=" << wire.size() << " expected=" << expected.size();
        EXPECT_FALSE((*transport)->sent_packets_pending());
        auto decompressor = DecompressionStream::create();
        ASSERT_TRUE(decompressor) << decompressor.error().what();
        auto decoded = decompressor->decompress(wire.span().first(compressedSize));
        ASSERT_TRUE(decoded) << decoded.error().what();
        EXPECT_EQ(*decoded, original);
        EXPECT_TRUE(std::ranges::equal(wire.span().subspan(compressedSize), plain->span()));
    });

const GameTestRegistration
    UNIVERSE_CONNECTIONS_TCP_ENABLING_COMPRESSION_USES_ONLY_UNSENT_PLAIN_TAIL(
        "UniverseConnections", "TcpEnablingCompressionUsesOnlyUnsentPlainTail",
        [](GameTest& fixture) {
            auto pair = connection_test_tcp_pair(fixture.root().logger());
            ASSERT_TRUE(pair) << pair.error().what();
            auto [outgoing, incoming] = std::move(*pair);
            ASSERT_TRUE(incoming->set_non_blocking(true));
            auto transport = TcpPacketSocket::open(fixture.root().logger(), std::move(outgoing));
            ASSERT_TRUE(transport) << transport.error().what();
            auto parameters = std::make_shared<WorldParametersUpdatePacket>(ByteArray(8192, 'p'));
            parameters->set_compression_mode(PacketCompressionMode::Disabled);
            ASSERT_TRUE((*transport)->send_packets({parameters}));
            ByteArray original(SocketTestAccess::pending_plain(**transport));
            ASSERT_EQ((*transport)->write_data_bounded(128), true);
            auto pending = SocketTestAccess::pending_plain(**transport);
            ASSERT_FALSE(pending.empty());
            ASSERT_LT(pending.size(), original.size());
            auto consumed = original.size() - pending.size();
            ByteArray expected(original.span().first(consumed));

            (*transport)->set_compression_stream_enabled(true);
            ASSERT_TRUE((*transport)->send_packets({std::make_shared<ProtocolRequestPacket>(74)}));
            ByteArray compressionInput(SocketTestAccess::pending_plain(**transport));
            auto compressor = CompressionStream::create();
            ASSERT_TRUE(compressor) << compressor.error().what();
            auto encoded = compressor->compress(compressionInput);
            ASSERT_TRUE(encoded) << encoded.error().what();
            expected.append(*encoded);
            ByteArray wire;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (wire.size() < expected.size() &&
                   (deadline - std::chrono::steady_clock::now()).count() > 0) {
                std::array<char, 65536> buffer;
                auto received = incoming->receive(buffer);
                ASSERT_TRUE(received) << received.error().what();
                wire.append(std::span<char const>(buffer).first(*received));
                auto written = (*transport)->write_data();
                ASSERT_TRUE(written) << written.error().what();
                if (*received == 0 && !*written)
                    ASSERT_TRUE(wait_for_wire_progress(*incoming, **transport,
                                                       expected.size() - wire.size(), deadline));
            }
            ASSERT_EQ(wire, expected);
            EXPECT_FALSE((*transport)->sent_packets_pending());
            auto decompressor = DecompressionStream::create();
            ASSERT_TRUE(decompressor) << decompressor.error().what();
            auto decoded = decompressor->decompress(wire.span().subspan(consumed));
            ASSERT_TRUE(decoded) << decoded.error().what();
            EXPECT_EQ(*decoded, compressionInput);
        });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_DRAIN_COMMITS_PREFIX_BEFORE_NATIVE_RESET(
    "UniverseConnections", "TcpDrainCommitsPrefixBeforeNativeReset", [](GameTest& fixture) {
        for (bool compressed : {false, true}) {
            SCOPED_TRACE(compressed);
            auto pair = connection_test_tcp_pair(fixture.root().logger());
            ASSERT_TRUE(pair) << pair.error().what();
            auto [outgoing, incoming] = std::move(*pair);
            ASSERT_TRUE(incoming->set_timeout(2000));
            auto transport = TcpPacketSocket::open(fixture.root().logger(), std::move(outgoing));
            ASSERT_TRUE(transport) << transport.error().what();
            (*transport)->set_compression_stream_enabled(compressed);
            ByteArray bytes(8192, 0);
            std::uint32_t state = 0x12345678;
            for (auto& byte : bytes) {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                byte = static_cast<char>(state);
            }
            auto packet = std::make_shared<WorldParametersUpdatePacket>(std::move(bytes));
            packet->set_compression_mode(PacketCompressionMode::Disabled);
            ASSERT_TRUE((*transport)->send_packets({packet}));
            ByteArray expected(SocketTestAccess::pending_plain(**transport));
            if (compressed) {
                auto compressor = CompressionStream::create();
                ASSERT_TRUE(compressor) << compressor.error().what();
                auto encoded = compressor->compress(expected);
                ASSERT_TRUE(encoded) << encoded.error().what();
                expected = std::move(*encoded);
            }
            auto drain = ConnectionTestAsync<bool>::create(
                [&] { return SocketTestAccess::write_across_reset(**transport); });
            ASSERT_TRUE(drain) << drain.error().what();
            auto cleanup = make_scope_exit([&] {
                incoming->close();
                (*transport)->close();
            });
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            ASSERT_TRUE(incoming->wait_for_data(false, deadline));
            std::array<char, 1> prefix;
            ASSERT_EQ(incoming->receive(prefix), 1u);
            EXPECT_EQ(prefix[0], expected[0]);
            ASSERT_TRUE(SocketTestAccess::reset_peer(*incoming));
            EXPECT_EQ((*drain)->wait_for(std::chrono::milliseconds(500)),
                      std::future_status::ready);
            auto written = (*drain)->get();
            ASSERT_TRUE(written) << written.error().what();
            EXPECT_TRUE(*written);
            EXPECT_FALSE((*transport)->is_open());
            auto pending = compressed ? SocketTestAccess::pending_compressed(**transport)
                                      : SocketTestAccess::pending_plain(**transport);
            ASSERT_FALSE(pending.empty());
            ASSERT_EQ(pending.size(), expected.size() - 1);
            EXPECT_TRUE(std::ranges::equal(pending, expected.span().last(pending.size())));
            EXPECT_TRUE((*transport)->sent_packets_pending());
        }
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_COMPRESSED_BATCH_BACKPRESSURE(
    "UniverseConnections", "TcpCompressedBatchLargerThanOnePacketBudget", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto sender = TcpPacketSocket::open(fixture.root().logger(), std::move(pair->first));
        auto receiver = TcpPacketSocket::open(fixture.root().logger(), std::move(pair->second));
        ASSERT_TRUE(sender);
        ASSERT_TRUE(receiver);
        (*sender)->set_compression_stream_enabled(true);
        (*receiver)->set_compression_stream_enabled(true);
        constexpr std::size_t PAYLOAD_SIZE = 34 * 1024 * 1024;
        ASSERT_TRUE((*sender)->send_packets(
            {std::make_shared<WorldParametersUpdatePacket>(ByteArray(PAYLOAD_SIZE, 'a')),
             std::make_shared<WorldParametersUpdatePacket>(ByteArray(PAYLOAD_SIZE, 'b'))}));
        std::size_t receivedCount = 0;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (receivedCount != 2 && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*sender)->write_data());
            auto read = (*receiver)->read_data();
            ASSERT_TRUE(read) << read.error().what();
            auto packets = (*receiver)->receive_packets();
            ASSERT_TRUE(packets) << packets.error().what();
            for (auto const& packet : *packets) {
                auto parameters = convert<WorldParametersUpdatePacket>(packet);
                ASSERT_TRUE(parameters);
                ASSERT_LT(receivedCount, 2u);
                ASSERT_EQ((*parameters)->parametersData.size(), PAYLOAD_SIZE);
                auto expectedByte = receivedCount ? 'b' : 'a';
                EXPECT_TRUE(std::ranges::all_of((*parameters)->parametersData,
                                                [=](char byte) { return byte == expectedByte; }));
                ++receivedCount;
            }
            if (!*read && receivedCount != 2)
                ASSERT_TRUE((*receiver)->wait_for_data(false, deadline));
        }
        EXPECT_EQ(receivedCount, 2u);
        EXPECT_TRUE((*receiver)->is_open());
    });

}  // namespace

const GameTestRegistration
    UNIVERSE_CONNECTIONS_LOCAL_ZERO_DEADLINE_AND_QUEUED_PACKET_AFTER_PEER_CLOSE(
        "UniverseConnections", "LocalZeroDeadlineAndQueuedPacketAfterPeerClose", [](GameTest&) {
            auto pair = LocalPacketSocket::open_pair();
            UniverseConnection sender(std::move(pair.first));
            UniverseConnection receiver(std::move(pair.second));
            EXPECT_EQ(receiver.receive_any(0), false);
            ASSERT_TRUE(sender.push_single(std::make_shared<ProtocolRequestPacket>(41)));
            EXPECT_EQ(sender.send_all(0), true);
            sender.close();
            EXPECT_FALSE(receiver.is_open());
            ASSERT_EQ(receiver.receive_any(0), true);
            EXPECT_EQ(connection_test_version(receiver), 41u);
            EXPECT_EQ(receiver.receive_any(0), false);
        });

const GameTestRegistration CANCELLED_CONNECTION_WAITS_PRESERVE_ORDER(
    "UniverseConnections", "CancelledWaitsLeaveConnectionAndQueuedPacketsUsable", [](GameTest&) {
        auto pair = LocalPacketSocket::open_pair();
        UniverseConnection sender(std::move(pair.first));
        UniverseConnection receiver(std::move(pair.second));
        std::stop_source cancel;
        std::promise<void> starting;
        auto started = starting.get_future();
        auto waiting = ConnectionTestAsync<bool>::create([&] {
            starting.set_value();
            return receiver.receive_any(5000, cancel.get_token());
        });
        ASSERT_TRUE(waiting) << waiting.error().what();
        started.wait();
        cancel.request_stop();
        ASSERT_EQ((*waiting)->wait_for(std::chrono::seconds(1)), std::future_status::ready);
        EXPECT_EQ((*waiting)->get(), false);

        ASSERT_TRUE(sender.push_single(std::make_shared<ProtocolRequestPacket>(42)));
        EXPECT_EQ(sender.send_all(5000, cancel.get_token()), false);
        EXPECT_EQ(receiver.receive_any(0), false);
        ASSERT_TRUE(sender.push_single(std::make_shared<ProtocolRequestPacket>(43)));
        ASSERT_EQ(sender.send_all(0), true);
        ASSERT_EQ(receiver.receive_any(0), true);
        EXPECT_EQ(connection_test_version(receiver), 42u);
        EXPECT_EQ(connection_test_version(receiver), 43u);
        EXPECT_EQ(receiver.receive_any(0), false);
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_LOCAL_DELIVERY_AND_PEER_CLOSE_WAKE_READINESS(
    "UniverseConnections", "LocalDeliveryAndPeerCloseWakeReadiness", [](GameTest&) {
        auto pair = LocalPacketSocket::open_pair();
        UniverseConnection sender(std::move(pair.first));
        UniverseConnection receiver(std::move(pair.second));
        std::promise<void> starting;
        auto started = starting.get_future();
        auto receiveTask = ConnectionTestAsync<bool>::create([&] {
            starting.set_value();
            return receiver.receive_any(2000);
        });
        ASSERT_TRUE(receiveTask) << receiveTask.error().what();
        auto& received = **receiveTask;
        started.wait();
        ASSERT_TRUE(sender.push_single(std::make_shared<ProtocolRequestPacket>(42)));
        EXPECT_EQ(sender.send_all(0), true);
        EXPECT_EQ(received.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
        EXPECT_EQ(received.get(), true);
        auto packet = receiver.pull_single();
        ASSERT_TRUE(packet) << packet.error().what();
        ASSERT_TRUE(*packet);

        auto closeTask =
            ConnectionTestAsync<bool>::create([&] { return receiver.receive_any(2000); });
        ASSERT_TRUE(closeTask) << closeTask.error().what();
        auto& closed = **closeTask;
        sender.close();
        EXPECT_EQ(closed.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
        EXPECT_EQ(closed.get(), false);
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_LOCAL_CLOSE_DOES_NOT_WAIT_FOR_RECEIVE_DEADLINE(
    "UniverseConnections", "LocalCloseDoesNotWaitForReceiveDeadline", [](GameTest&) {
        auto pair = LocalPacketSocket::open_pair();
        UniverseConnection receiver(std::move(pair.first));
        std::promise<void> starting;
        auto started = starting.get_future();
        auto receiveTask = ConnectionTestAsync<bool>::create([&] {
            starting.set_value();
            return receiver.receive_any(2000);
        });
        ASSERT_TRUE(receiveTask) << receiveTask.error().what();
        auto& received = **receiveTask;
        started.wait();
        EXPECT_EQ(received.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
        auto before = std::chrono::steady_clock::now();
        receiver.close();
        EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::milliseconds(500));
        EXPECT_EQ(received.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
        EXPECT_EQ(received.get(), false);
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_PARTIAL_HEADER_BODY_AND_ZERO_DEADLINE(
    "UniverseConnections", "TcpPartialHeaderBodyAndZeroDeadline", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [sender, socket] = std::move(*pair);
        auto packetSocket = TcpPacketSocket::open(fixture.root().logger(), std::move(socket));
        ASSERT_TRUE(packetSocket) << packetSocket.error().what();
        auto& transport = **packetSocket;
        UniverseConnection receiver(std::move(*packetSocket));
        auto frameResult = connection_test_frame(43);
        ASSERT_TRUE(frameResult) << frameResult.error().what();
        auto& frame = *frameResult;
        ASSERT_GT(frame.size(), 2u);
        ASSERT_EQ(sender->send(std::span<char const>(frame).first(1)), 1u);
        ASSERT_TRUE(transport.wait_for_data(false, std::chrono::steady_clock::now() +
                                                       std::chrono::seconds(2)));
        EXPECT_EQ(receiver.receive_any(0), false);
        ASSERT_EQ(sender->send(std::span<char const>(frame).subspan(1, frame.size() - 2)),
                  frame.size() - 2);
        ASSERT_TRUE(transport.wait_for_data(false, std::chrono::steady_clock::now() +
                                                       std::chrono::seconds(2)));
        EXPECT_EQ(receiver.receive_any(0), false);
        ASSERT_EQ(sender->send(std::span<char const>(frame).last(1)), 1u);
        ASSERT_TRUE(transport.wait_for_data(false, std::chrono::steady_clock::now() +
                                                       std::chrono::seconds(2)));
        ASSERT_EQ(receiver.receive_any(0), true);
        EXPECT_EQ(connection_test_version(receiver), 43u);
        EXPECT_EQ(receiver.receive_any(0), false);
    });

const GameTestRegistration
    UNIVERSE_CONNECTIONS_TCP_COMPLETE_PACKET_BEFORE_EOF_AND_TRUNCATED_PACKET_AT_EOF(
        "UniverseConnections", "TcpCompletePacketBeforeEofAndTruncatedPacketAtEof",
        [](GameTest& fixture) {
            {
                auto pair = connection_test_tcp_pair(fixture.root().logger());
                ASSERT_TRUE(pair) << pair.error().what();
                auto [sender, socket] = std::move(*pair);
                auto packetSocket =
                    TcpPacketSocket::open(fixture.root().logger(), std::move(socket));
                ASSERT_TRUE(packetSocket) << packetSocket.error().what();
                UniverseConnection receiver(std::move(*packetSocket));
                auto frameResult = connection_test_frame(44);
                ASSERT_TRUE(frameResult) << frameResult.error().what();
                auto& frame = *frameResult;
                ASSERT_EQ(sender->send(frame), frame.size());
                sender->close();
                ASSERT_EQ(receiver.receive_any(1000), true);
                EXPECT_EQ(connection_test_version(receiver), 44u);
                EXPECT_EQ(receiver.receive_any(1000), false);
                EXPECT_FALSE(receiver.is_open());
            }
            {
                auto pair = connection_test_tcp_pair(fixture.root().logger());
                ASSERT_TRUE(pair) << pair.error().what();
                auto [sender, socket] = std::move(*pair);
                auto packetSocket =
                    TcpPacketSocket::open(fixture.root().logger(), std::move(socket));
                ASSERT_TRUE(packetSocket) << packetSocket.error().what();
                UniverseConnection receiver(std::move(*packetSocket));
                auto frameResult = connection_test_frame(45);
                ASSERT_TRUE(frameResult) << frameResult.error().what();
                auto& frame = *frameResult;
                ASSERT_EQ(sender->send(std::span<char const>(frame).first(frame.size() - 1)),
                          frame.size() - 1);
                sender->close();
                EXPECT_EQ(receiver.receive_any(1000), false);
                EXPECT_FALSE(receiver.is_open());
                auto packet = receiver.pull_single();
                ASSERT_TRUE(packet) << packet.error().what();
                EXPECT_FALSE(*packet);
            }
        });

const GameTestRegistration
    UNIVERSE_CONNECTIONS_TCP_CLOSE_WAKES_NATIVE_READINESS_WITHOUT_HOLDING_CONNECTION_LOCK(
        "UniverseConnections", "TcpCloseWakesNativeReadinessWithoutHoldingConnectionLock",
        [](GameTest& fixture) {
            auto pair = connection_test_tcp_pair(fixture.root().logger());
            ASSERT_TRUE(pair) << pair.error().what();
            auto [sender, socket] = std::move(*pair);
            auto packetSocket = TcpPacketSocket::open(fixture.root().logger(), std::move(socket));
            ASSERT_TRUE(packetSocket) << packetSocket.error().what();
            UniverseConnection receiver(std::move(*packetSocket));
            std::promise<void> starting;
            auto started = starting.get_future();
            auto receiveTask = ConnectionTestAsync<bool>::create([&] {
                starting.set_value();
                return receiver.receive_any(2000);
            });
            ASSERT_TRUE(receiveTask) << receiveTask.error().what();
            auto& received = **receiveTask;
            started.wait();
            EXPECT_EQ(received.wait_for(std::chrono::milliseconds(20)),
                      std::future_status::timeout);
            auto before = std::chrono::steady_clock::now();
            receiver.close();
            EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::milliseconds(500));
            EXPECT_EQ(received.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
            EXPECT_EQ(received.get(), false);
        });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_CLOSE_INTERRUPTS_BLOCKING_RECEIVE(
    "UniverseConnections", "TcpCloseInterruptsBlockingReceive", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [sender, socket] = std::move(*pair);
        ASSERT_TRUE(socket->set_non_blocking(false));
        ASSERT_TRUE(socket->set_timeout(5000));
        std::array<char, 1> buffer{};
        auto receiveTask =
            ConnectionTestAsync<std::size_t>::create([&] { return socket->receive(buffer); });
        ASSERT_TRUE(receiveTask) << receiveTask.error().what();
        // Peer shutdown is only a failure-cleanup escape hatch, never the wake being
        // measured. Keep it before the asynchronous receiver's joining destructor.
        auto cleanup = make_scope_exit([&] {
            sender->close();
            socket->close();
        });
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        bool receiving = false;
        while ((deadline - std::chrono::steady_clock::now()).count() > 0) {
            if (SocketTestAccess::operation_holds_lock(*socket)) {
                receiving = true;
                break;
            }
            std::this_thread::yield();
        }
        EXPECT_TRUE(receiving);
        if (!receiving)
            return;
        auto closeTask =
            ConnectionTestAsync<void>::create([&]() -> std::expected<void, StarException> {
                socket->close();
                return {};
            });
        ASSERT_TRUE(closeTask) << closeTask.error().what();
        EXPECT_EQ((*closeTask)->wait_for(std::chrono::milliseconds(500)),
                  std::future_status::ready);
        sender->close();
        EXPECT_TRUE((*closeTask)->get());
        auto received = (*receiveTask)->get();
        if (received)
            EXPECT_EQ(*received, 0u);
        else
            EXPECT_TRUE(received.error().is<SocketClosedException>()) << received.error().what();
        EXPECT_FALSE(socket->is_open());
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_BUFFERED_PACKET_SURVIVES_LOCAL_CLOSE(
    "UniverseConnections", "TcpBufferedPacketSurvivesLocalClose", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [sender, socket] = std::move(*pair);
        auto packetSocket = TcpPacketSocket::open(fixture.root().logger(), std::move(socket));
        ASSERT_TRUE(packetSocket) << packetSocket.error().what();
        auto frame = connection_test_frame(49);
        ASSERT_TRUE(frame) << frame.error().what();
        ASSERT_EQ(sender->send(*frame), frame->size());
        ASSERT_TRUE(
            (*packetSocket)
                ->wait_for_data(false, std::chrono::steady_clock::now() + std::chrono::seconds(2)));
        ASSERT_EQ((*packetSocket)->read_data(), true);

        UniverseConnection receiver(std::move(*packetSocket));
        receiver.close();
        EXPECT_FALSE(receiver.is_open());
        ASSERT_EQ(receiver.receive_any(0), true);
        EXPECT_EQ(connection_test_version(receiver), 49u);
        EXPECT_EQ(receiver.receive_any(0), false);
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_SHUTDOWN_WAKES_EVERY_NATIVE_READINESS_WAITER(
    "UniverseConnections", "TcpShutdownWakesEveryNativeReadinessWaiter", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [sender, socket] = std::move(*pair);
        auto wait = [&] {
            return socket->wait_for_data(false, std::chrono::steady_clock::now() +
                                                    std::chrono::seconds(2));
        };
        auto firstTask = ConnectionTestAsync<void>::create(wait);
        ASSERT_TRUE(firstTask) << firstTask.error().what();
        auto& first = **firstTask;
        auto secondTask = ConnectionTestAsync<void>::create(wait);
        ASSERT_TRUE(secondTask) << secondTask.error().what();
        auto& second = **secondTask;
        EXPECT_EQ(first.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
        EXPECT_EQ(second.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
        auto before = std::chrono::steady_clock::now();
        socket->shutdown();
        EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::milliseconds(500));
        EXPECT_EQ(first.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
        EXPECT_EQ(second.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
        EXPECT_TRUE(first.get());
        EXPECT_TRUE(second.get());
        before = std::chrono::steady_clock::now();
        EXPECT_TRUE(socket->wait_for_data(false, before + std::chrono::seconds(2)));
        EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::milliseconds(500));
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_PEER_CLOSE_WAKES_RECEIVE_DEADLINE(
    "UniverseConnections", "TcpPeerCloseWakesReceiveDeadline", [](GameTest& fixture) {
        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [sender, socket] = std::move(*pair);
        auto packetSocket = TcpPacketSocket::open(fixture.root().logger(), std::move(socket));
        ASSERT_TRUE(packetSocket) << packetSocket.error().what();
        UniverseConnection receiver(std::move(*packetSocket));
        auto receiveTask =
            ConnectionTestAsync<bool>::create([&] { return receiver.receive_any(2000); });
        ASSERT_TRUE(receiveTask) << receiveTask.error().what();
        auto& received = **receiveTask;
        EXPECT_EQ(received.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
        sender->close();
        EXPECT_EQ(received.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
        EXPECT_EQ(received.get(), false);
        EXPECT_FALSE(receiver.is_open());
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_LOCAL_AND_TCP_READINESS_RESPECT_FINITE_DEADLINE(
    "UniverseConnections", "LocalAndTcpReadinessRespectFiniteDeadline", [](GameTest& fixture) {
        {
            auto pair = LocalPacketSocket::open_pair();
            UniverseConnection receiver(std::move(pair.first));
            auto before = std::chrono::steady_clock::now();
            EXPECT_EQ(receiver.receive_any(25), false);
            auto elapsed = std::chrono::steady_clock::now() - before;
            EXPECT_GE(elapsed, std::chrono::milliseconds(20));
            EXPECT_LT(elapsed, std::chrono::milliseconds(500));
        }
        {
            auto pair = connection_test_tcp_pair(fixture.root().logger());
            ASSERT_TRUE(pair) << pair.error().what();
            auto [sender, socket] = std::move(*pair);
            auto packetSocket = TcpPacketSocket::open(fixture.root().logger(), std::move(socket));
            ASSERT_TRUE(packetSocket) << packetSocket.error().what();
            UniverseConnection receiver(std::move(*packetSocket));
            auto before = std::chrono::steady_clock::now();
            EXPECT_EQ(receiver.receive_any(25), false);
            auto elapsed = std::chrono::steady_clock::now() - before;
            EXPECT_GE(elapsed, std::chrono::milliseconds(20));
            EXPECT_LT(elapsed, std::chrono::milliseconds(500));
        }
    });

const GameTestRegistration
    UNIVERSE_CONNECTIONS_TCP_COMPRESSED_BACKPRESSURE_RETAINS_AND_DRAINS_PENDING_TAIL(
        "UniverseConnections", "TcpCompressedBackpressureRetainsAndDrainsPendingTail",
        [](GameTest& fixture) {
            auto pair = connection_test_tcp_pair(fixture.root().logger());
            ASSERT_TRUE(pair) << pair.error().what();
            auto [outgoing, incoming] = std::move(*pair);
            ASSERT_TRUE(SocketTestAccess::set_buffer_size(*outgoing, SO_SNDBUF, 16384));
            ASSERT_TRUE(SocketTestAccess::set_buffer_size(*incoming, SO_RCVBUF, 65536));
            auto sendSocket = TcpPacketSocket::open(fixture.root().logger(), std::move(outgoing));
            ASSERT_TRUE(sendSocket) << sendSocket.error().what();
            auto& sendTransport = **sendSocket;
            (*sendSocket)->set_compression_stream_enabled(true);
            auto receiveSocket =
                TcpPacketSocket::open(fixture.root().logger(), std::move(incoming));
            ASSERT_TRUE(receiveSocket) << receiveSocket.error().what();
            (*receiveSocket)->set_compression_stream_enabled(true);
            UniverseConnection sender(std::move(*sendSocket));
            UniverseConnection receiver(std::move(*receiveSocket));
            auto nextPayload = [](std::uint32_t& state) {
                ByteArray payload(256 << 10, 0);
                for (auto& byte : payload) {
                    state ^= state << 13;
                    state ^= state >> 17;
                    state ^= state << 5;
                    byte = static_cast<char>(state);
                }
                return payload;
            };
            std::uint32_t sendState = 0x12345678;
            std::size_t packetCount = 0;
            bool backpressured = false;
            // Stop on observed native backpressure, not an assumed OS buffer capacity.
            // The cap is a runaway-fixture guard; buffers above are local to this pair.
            while (!backpressured && packetCount < 512) {
                ASSERT_TRUE(sender.push_single(
                    std::make_shared<ClientContextUpdatePacket>(nextPayload(sendState))));
                ++packetCount;
                auto sent = sender.send_all(0);
                ASSERT_TRUE(sent) << sent.error().what();
                backpressured = !*sent;
            }
            ASSERT_TRUE(backpressured)
                << "Native socket never reported backpressure after " << packetCount << " packets";
            ASSERT_TRUE(sendTransport.sent_packets_pending());
            // Already-compressed bytes retain their wire encoding even if no new stream
            // compression is requested. Disabling the mode must not hide that tail.
            sendTransport.set_compression_stream_enabled(false);
            EXPECT_TRUE(sendTransport.sent_packets_pending());
            auto receiveTask =
                ConnectionTestAsync<bool>::create([&]() -> std::expected<bool, StarException> {
                    std::uint32_t receiveState = 0x12345678;
                    for (std::size_t i = 0; i < packetCount; ++i) {
                        auto ready = receiver.receive_any(5000);
                        if (!ready)
                            return std::unexpected(std::move(ready.error()));
                        if (!*ready)
                            return false;
                        auto incoming = receiver.pull_single();
                        if (!incoming)
                            return std::unexpected(std::move(incoming.error()));
                        auto packet = convert<ClientContextUpdatePacket>(*incoming);
                        if (!packet)
                            return std::unexpected(std::move(packet.error()));
                        if ((*packet)->updateData != nextPayload(receiveState))
                            return false;
                    }
                    return true;
                });
            ASSERT_TRUE(receiveTask) << receiveTask.error().what();
            auto& received = **receiveTask;
            EXPECT_EQ(sender.send_all(5000), true);
            EXPECT_EQ(received.get(), true);
            EXPECT_FALSE(sendTransport.sent_packets_pending());
        });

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
        ASSERT_TRUE(wait_for_test_condition([&] { return delivered == 3; },
                                            std::chrono::seconds(2)));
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
            [](UniverseConnectionServer&, ConnectionId, List<std::shared_ptr<Packet>>)
                -> std::expected<void, StarException> { return {}; },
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
        ASSERT_TRUE((*server)->enqueue_packet(
            1, std::make_shared<WorldParametersUpdatePacket>(payload)));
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
            [](UniverseConnectionServer&, ConnectionId, List<std::shared_ptr<Packet>>)
                -> std::expected<void, StarException> { return {}; },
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
        ASSERT_TRUE(
            (*server)->add_connection(1, UniverseConnection(std::move(*serverTransport))));
        UniverseConnection client(std::move(*clientTransport));
        List<ByteArray> payloads{ByteArray(2048, 'a'), ByteArray(3072, 'b'),
                                 ByteArray(4096, 'c')};
        for (auto const& payload : payloads) {
            ASSERT_TRUE((*server)->send_packets(
                1, {std::make_shared<ClientContextUpdatePacket>(payload)}));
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
            [](UniverseConnectionServer&, ConnectionId, List<std::shared_ptr<Packet>>)
                -> std::expected<void, StarException> { return {}; },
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
        ASSERT_TRUE(
            (*server)->add_connection(1, UniverseConnection(std::move(*serverTransport))));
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
        ASSERT_TRUE(resumed) << "received=" << received.size()
                             << " sent=" << sentPayloads.size();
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
        ASSERT_TRUE((*server)->add_connection(
            2, UniverseConnection(std::move(*hardServerTransport))));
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
            [&](UniverseConnectionServer&, ConnectionId, List<std::shared_ptr<Packet>>)
                -> std::expected<void, StarException> {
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
            ASSERT_TRUE((*server)->send_packets(
                1, {std::make_shared<ProtocolRequestPacket>(version)}));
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

template <typename ResponsePacket>
void message_response_wire_compatibility() {
    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);

    ResponsePacket defaultPacket;
    ASSERT_FALSE(defaultPacket.response.has_value());
    EXPECT_TRUE(defaultPacket.response.error().empty());
    DataStreamBuffer defaultWire;
    ASSERT_TRUE(defaultPacket.write(defaultWire));
    DataStreamBuffer expectedDefault;
    ASSERT_TRUE(expectedDefault.write<std::uint8_t>(1));
    ASSERT_TRUE(expectedDefault.write(String{}));
    ASSERT_TRUE(expectedDefault.write(defaultPacket.uuid));
    EXPECT_EQ(defaultWire.data(), expectedDefault.data());

    std::array<std::expected<Json, String>, 4> responses{std::unexpected(String{}),
                                                         std::unexpected(String("message failed")),
                                                         Json(),
                                                         Json(JsonObject{{"answer", 42},
                                                                         {"message", "received"}})};
    for (auto const& response : responses) {
        ResponsePacket packet(response, *uuid);
        DataStreamBuffer wire;
        ASSERT_TRUE(packet.write(wire));

        // These are the pre-migration domain bytes, not a generic expected codec.
        DataStreamBuffer legacyWire;
        ASSERT_TRUE(legacyWire.write<std::uint8_t>(response.has_value() ? 2 : 1));
        if (response.has_value())
            ASSERT_TRUE(legacyWire.write(*response));
        else
            ASSERT_TRUE(legacyWire.write(response.error()));
        ASSERT_TRUE(legacyWire.write(*uuid));
        EXPECT_EQ(wire.data(), legacyWire.data());

        ResponsePacket decoded;
        ASSERT_TRUE(wire.seek(0));
        ASSERT_TRUE(decoded.read(wire));
        EXPECT_EQ(decoded.response, response);
        EXPECT_EQ(decoded.uuid, *uuid);
        auto atEnd = wire.at_end();
        ASSERT_TRUE(atEnd);
        EXPECT_TRUE(*atEnd);
    }
}

template <typename ResponsePacket>
void message_response_unknown_tags() {
    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);
    std::array<std::expected<Json, String>, 3> previousResponses{std::unexpected(String{}),
                                                                 std::unexpected(
                                                                     String("previous error")),
                                                                 Json("previous success")};
    for (std::uint8_t tag : {0, 3, 255}) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write(tag));
        ASSERT_TRUE(wire.write(*uuid));
        for (auto const& previous : previousResponses) {
            ResponsePacket decoded(previous, Uuid::nil());
            ASSERT_TRUE(wire.seek(0));
            ASSERT_TRUE(decoded.read(wire));
            EXPECT_EQ(decoded.response, previous);
            EXPECT_EQ(decoded.uuid, *uuid);
            auto atEnd = wire.at_end();
            ASSERT_TRUE(atEnd);
            EXPECT_TRUE(*atEnd);

            for (std::size_t length = 0; length < wire.size(); ++length) {
                SCOPED_TRACE(length);
                DataStreamExternalBuffer truncated(wire.span().first(length));
                ResponsePacket failed(previous, Uuid::nil());
                EXPECT_FALSE(failed.read(truncated));
                EXPECT_EQ(failed.response, previous);
                EXPECT_EQ(failed.uuid, Uuid::nil());
            }
        }
    }
}

template <typename ResponsePacket>
void message_response_decode_failures() {
    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);
    std::array<std::expected<Json, String>, 2> responses{std::unexpected(String("new error")),
                                                         Json(JsonObject{
                                                             {"new", JsonArray{1, 2, 3}}})};
    std::array<std::expected<Json, String>, 3> previousResponses{std::unexpected(String{}),
                                                                 std::unexpected(
                                                                     String("previous error")),
                                                                 Json("previous success")};
    for (auto const& response : responses) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write<std::uint8_t>(response.has_value() ? 2 : 1));
        if (response.has_value())
            ASSERT_TRUE(wire.write(*response));
        else
            ASSERT_TRUE(wire.write(response.error()));
        auto payloadEnd = wire.size();
        ASSERT_TRUE(wire.write(*uuid));

        for (auto const& previous : previousResponses) {
            for (std::size_t length = 0; length < wire.size(); ++length) {
                SCOPED_TRACE(length);
                DataStreamExternalBuffer truncated(wire.span().first(length));
                ResponsePacket decoded(previous, Uuid::nil());
                EXPECT_FALSE(decoded.read(truncated));
                // Payload failure leaves the response intact; a complete payload is
                // committed even when the following UUID fails to decode.
                EXPECT_EQ(decoded.response, length < payloadEnd ? previous : response);
                EXPECT_EQ(decoded.uuid, Uuid::nil());
            }
        }
    }
}

}  // namespace

const GameTestRegistration ENTITY_MESSAGE_RESPONSE_WIRE_COMPATIBILITY(
    "MessageResponsePackets", "EntityWireCompatibility",
    [](GameTest&) { message_response_wire_compatibility<EntityMessageResponsePacket>(); });

const GameTestRegistration UNIVERSE_MESSAGE_RESPONSE_WIRE_COMPATIBILITY(
    "MessageResponsePackets", "UniverseWireCompatibility",
    [](GameTest&) { message_response_wire_compatibility<UniverseMessageResponse>(); });

const GameTestRegistration ENTITY_MESSAGE_RESPONSE_UNKNOWN_TAGS(
    "MessageResponsePackets", "EntityUnknownTags",
    [](GameTest&) { message_response_unknown_tags<EntityMessageResponsePacket>(); });

const GameTestRegistration UNIVERSE_MESSAGE_RESPONSE_UNKNOWN_TAGS(
    "MessageResponsePackets", "UniverseUnknownTags",
    [](GameTest&) { message_response_unknown_tags<UniverseMessageResponse>(); });

const GameTestRegistration ENTITY_MESSAGE_RESPONSE_DECODE_FAILURES(
    "MessageResponsePackets", "EntityDecodeFailures",
    [](GameTest&) { message_response_decode_failures<EntityMessageResponsePacket>(); });

const GameTestRegistration UNIVERSE_MESSAGE_RESPONSE_DECODE_FAILURES(
    "MessageResponsePackets", "UniverseDecodeFailures",
    [](GameTest&) { message_response_decode_failures<UniverseMessageResponse>(); });

namespace {

template <typename T>
bool check_route_result(std::expected<T, StarException> const& result,
                        std::source_location at = std::source_location::current()) {
    return GameTest::check(bool(result), result ? "" : result.error().what(), at);
}

std::expected<EntityId, StarException> add_route_replica(Root& root, WorldServer& world,
                                                         ConnectionId owner) {
    auto factory = root.content().get<PlayerFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto player = (*factory)->create();
    if (!player)
        return std::unexpected(std::move(player.error()));
    if (auto ready = (*player)->finalize_creation(); !ready)
        return std::unexpected(std::move(ready.error()));

    NetCompatibilityRules rules;
    auto store = (*player)->net_store(rules);
    if (!store)
        return std::unexpected(std::move(store.error()));
    auto state = (*player)->write_net_state(0, rules);
    if (!state)
        return std::unexpected(std::move(state.error()));
    auto space = connection_entity_space(owner);
    if (!space)
        return std::unexpected(std::move(space.error()));
    auto entity = space->first;
    auto accepted =
        world.handle_incoming_packets(owner,
                                      {std::make_shared<EntityCreatePacket>(EntityType::Player,
                                                                            std::move(*store),
                                                                            std::move(state->first),
                                                                            entity)});
    if (!accepted)
        return std::unexpected(std::move(accepted.error()));
    if (auto replica = world.entity(entity); !replica || !replica->is_slave())
        return std::unexpected(
            StarException("EntityCreate did not publish the reply owner's replica"));
    return entity;
}

template <typename PacketType>
std::shared_ptr<PacketType>
drain_route_packet(WorldServer& world, ConnectionId client, bool expected = true,
                   std::source_location at = std::source_location::current()) {
    auto outgoing = world.get_outgoing_packets(client);
    if (!check_route_result(outgoing, at))
        return {};
    std::shared_ptr<PacketType> found;
    for (auto const& packet : *outgoing) {
        if (auto candidate = as<PacketType>(packet)) {
            GameTest::check(!found, "The client queued more than one packet of the tested type",
                            at);
            found = std::move(candidate);
        }
    }
    GameTest::check(bool(found) == expected,
                    expected ? "Missing entity route packet" : "Unexpected entity route packet",
                    at);
    return found;
}

const GameTestRegistration ENTITY_REPLY_ROUTES(
    "EntityReplyRoutes", "OwnerValidationUuidIsolationAndDisconnect", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        if (!check_route_result(storage))
            return;
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        if (!check_route_result(created))
            return;
        auto& world = **created;
        auto close = make_scope_exit([&] { check_route_result(world.close()); });

        constexpr ConnectionId REQUESTER = MIN_CLIENT_CONNECTION_ID;
        constexpr ConnectionId SECOND_REQUESTER = REQUESTER + 1;
        constexpr ConnectionId RESPONDER = REQUESTER + 2;
        auto attach = [&](ConnectionId client) {
            auto added = world.add_client(client, SpawnTargetPosition(1024, 1024), true);
            return check_route_result(added) &&
                   fixture.check(*added, "Client should join the test world") &&
                   check_route_result(
                       world.handle_incoming_packets(client, {std::make_shared<
                                                                 WorldStartAcknowledgePacket>()}));
        };
        if (!attach(REQUESTER) || !attach(SECOND_REQUESTER) || !attach(RESPONDER))
            return;
        auto target = add_route_replica(root, world, RESPONDER);
        auto otherTarget = add_route_replica(root, world, SECOND_REQUESTER);
        if (!check_route_result(target) || !check_route_result(otherTarget))
            return;

        auto request = [&](ConnectionId client, EntityId entity, Uuid uuid) {
            return check_route_result(
                world.handle_incoming_packets(client,
                                              {std::make_shared<
                                                  EntityMessagePacket>(entity,
                                                                       "entityReplyLifecycle",
                                                                       JsonArray{}, uuid)}));
        };
        auto respond = [&](ConnectionId client, Uuid uuid, Json result) {
            return check_route_result(
                world.handle_incoming_packets(client,
                                              {std::make_shared<
                                                  EntityMessageResponsePacket>(std::move(result),
                                                                               uuid)}));
        };
        auto expectResponse = [&](ConnectionId client, Uuid uuid,
                                  std::expected<Json, String> const& result,
                                  std::source_location at = std::source_location::current()) {
            if (auto reply =
                    drain_route_packet<EntityMessageResponsePacket>(world, client, true, at)) {
                fixture.check(reply->uuid == uuid,
                              "Response should use the original requester's UUID", at);
                fixture.check(reply->response == result, "Unexpected entity response outcome", at);
            }
        };

        // The requester UUID is local to each client, even when both ask the same owner.
        auto sharedUuid = Uuid::nil();
        if (!request(REQUESTER, *target, sharedUuid))
            return;
        auto firstRoute = drain_route_packet<EntityMessagePacket>(world, RESPONDER);
        if (!request(SECOND_REQUESTER, *target, sharedUuid))
            return;
        auto secondRoute = drain_route_packet<EntityMessagePacket>(world, RESPONDER);
        if (!firstRoute || !secondRoute ||
            !fixture.check(firstRoute->uuid != secondRoute->uuid,
                           "Concurrent forwards must have distinct route UUIDs"))
            return;
        fixture.check(firstRoute->fromConnection == REQUESTER &&
                          secondRoute->fromConnection == SECOND_REQUESTER,
                      "Forwarding must preserve each requester's connection");

        // Exercise the transport's native ownership check without relying on wire timing.
        if (!respond(SECOND_REQUESTER, firstRoute->uuid, Json("wrong owner")))
            return;
        drain_route_packet<EntityMessageResponsePacket>(world, REQUESTER, false);
        if (!respond(RESPONDER, secondRoute->uuid, Json("second response")) ||
            !respond(RESPONDER, firstRoute->uuid, Json()))
            return;
        expectResponse(SECOND_REQUESTER, sharedUuid, Json("second response"));
        expectResponse(REQUESTER, sharedUuid, Json());

        // This client is the owner of one outstanding request and the requester of another.
        auto survivingUuid = Uuid(root.random());
        if (!request(REQUESTER, *target, sharedUuid) ||
            !request(RESPONDER, *otherTarget, sharedUuid))
            return;
        auto abandonedRoute = drain_route_packet<EntityMessagePacket>(world, SECOND_REQUESTER);
        if (!request(REQUESTER, *otherTarget, survivingUuid))
            return;
        auto survivingRoute = drain_route_packet<EntityMessagePacket>(world, SECOND_REQUESTER);
        auto serverCall = world.send_entity_message(*target, "entityReplyLifecycle", JsonArray{});
        if (!abandonedRoute || !survivingRoute || !check_route_result(serverCall) ||
            !fixture.check(serverCall->finished() == false,
                           "Server call should wait for the owning client"))
            return;

        if (!check_route_result(world.remove_client(RESPONDER)))
            return;
        expectResponse(REQUESTER, sharedUuid, std::unexpected(String("Client disconnected")));
        auto serverError = serverCall->error();
        if (check_route_result(serverError))
            fixture.check(*serverError == String("Client disconnected"),
                          "Server call should fail when its owner leaves");

        // Reusing a connection ID must not resurrect a departed requester's route.
        if (!attach(RESPONDER) ||
            !respond(SECOND_REQUESTER, abandonedRoute->uuid, Json("departed")) ||
            !respond(SECOND_REQUESTER, survivingRoute->uuid, Json("still connected")))
            return;
        drain_route_packet<EntityMessageResponsePacket>(world, RESPONDER, false);
        expectResponse(REQUESTER, survivingUuid, Json("still connected"));
    });

const GameTestRegistration UNIVERSE_CONNECTIONS_TCP_PEER_RESET_ISOLATES_CLIENT(
    "UniverseConnections", "TcpPeerResetDisconnectsOnlyAffectedClientAndKeepsWorkersHealthy",
    [](GameTest& fixture) {
        auto scheduler = fixture.root().kernel().execution().scheduler(ExecutionDomain::Cpu);
        ASSERT_TRUE(scheduler) << scheduler.error().what();
        auto server = UniverseConnectionServer::create(
            fixture.root().logger(),
            [](UniverseConnectionServer&, ConnectionId, List<std::shared_ptr<Packet>>)
                -> std::expected<void, StarException> { return {}; },
            1, UniverseConnectionServer::SendLimits{}, *scheduler);
        ASSERT_TRUE(server) << server.error().what();

        auto pair = connection_test_tcp_pair(fixture.root().logger());
        ASSERT_TRUE(pair) << pair.error().what();
        auto [clientSocket, serverSocket] = std::move(*pair);
        auto transport =
            TcpPacketSocket::open(fixture.root().logger(), std::move(serverSocket));
        ASSERT_TRUE(transport) << transport.error().what();
        ASSERT_TRUE((*server)->add_connection(1, UniverseConnection(std::move(*transport))));
        auto large = std::make_shared<WorldParametersUpdatePacket>(ByteArray(64 * 1024, 'r'));
        large->set_compression_mode(PacketCompressionMode::Disabled);
        ASSERT_TRUE((*server)->send_packets(1, {large}));
        ASSERT_TRUE(SocketTestAccess::reset_peer(*clientSocket));
        // Wake the shard so the reset is detected by the worker even if the first
        // queued write had already completed before the peer closed.
        ASSERT_TRUE(
            (*server)->send_packets(1, {std::make_shared<ProtocolRequestPacket>(71)}));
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
        ASSERT_TRUE((*server)->add_connection(
            2, UniverseConnection(std::move(*healthyServerTransport))));
        UniverseConnection healthyClient(std::move(*healthyClientTransport));
        ASSERT_TRUE(
            (*server)->send_packets(2, {std::make_shared<ProtocolRequestPacket>(77)}));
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
