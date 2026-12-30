import std;
import star.algorithm;
import star.casting;
import star.format;
import star.game_types;
import star.host_address;
import star.list;
import star.logging;
import star.net_packet_socket;
import star.net_packets;
import star.socket;
import star.string;
import star.tcp;
import star.test_transport;
import star.thread;
import star.universe_connection;
import star.version;

#include "gtest/gtest.h"

using namespace Star;

unsigned const PACKET_COUNT = 20;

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

TEST(UniverseConnections, TcpAcceptCallbackCanReplaceItself) {
    Logger logger;
    std::promise<bool> replaced;
    std::promise<void> accepted;
    auto server = TcpServer::create(logger, {HostAddress::localhost(), 0});
    ASSERT_TRUE(server) << server.error().what();
    auto address = SocketTestAccess::listen_address(**server);
    auto owner = std::make_shared<int>(0);
    std::weak_ptr<int> lifetime = owner;
    auto installed = (*server)->set_accept_callback(
        [&server, &replaced, &accepted, lifetime, owner = std::move(owner)](std::unique_ptr<TcpSocket>)
            -> std::expected<void, StarException> {
            auto& result = replaced;
            auto token = lifetime;
            auto next = (*server)->set_accept_callback(
                [&accepted](std::unique_ptr<TcpSocket>) -> std::expected<void, StarException> {
                    accepted.set_value();
                    return {};
                });
            result.set_value(next && !token.expired());
            return next;
        });
    ASSERT_TRUE(installed) << installed.error().what();
    auto first = TcpSocket::connect_to(address);
    ASSERT_TRUE(first) << first.error().what();
    auto result = replaced.get_future();
    ASSERT_EQ(result.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    ASSERT_TRUE(result.get());
    auto second = TcpSocket::connect_to(address);
    ASSERT_TRUE(second) << second.error().what();
    ASSERT_EQ(accepted.get_future().wait_for(std::chrono::seconds(5)), std::future_status::ready);
    EXPECT_TRUE(lifetime.expired());
}

TEST(UniverseConnections, All) {
    Logger logger;
    auto server =
        UniverseConnectionServer::create(logger,
                                         [](UniverseConnectionServer& server, ConnectionId clientId,
                                            List<std::shared_ptr<::Star::Packet>> packets)
                                             -> std::expected<void, StarException> {
                                             return server.send_packets(clientId,
                                                                        std::move(packets));
                                         });
    ASSERT_TRUE(server) << server.error().what();

    ConnectionId clientId = SERVER_CONNECTION_ID;
    auto tcpServer = TcpServer::create(logger, {HostAddress::localhost(), 0});
    ASSERT_TRUE(tcpServer) << tcpServer.error().what();
    auto const address = SocketTestAccess::listen_address(**tcpServer);
    ASSERT_NE(address.port(), 0);
    auto acceptCallback =
        (*tcpServer)
            ->set_accept_callback(
                [&logger, &server, &clientId](std::unique_ptr<::Star::TcpSocket> socket)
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
        auto socket = TcpSocket::connect_to(address);
        ASSERT_TRUE(socket) << socket.error().what();
        auto packetSocket = TcpPacketSocket::open(logger, std::move(*socket));
        ASSERT_TRUE(packetSocket) << packetSocket.error().what();
        auto client = ASyncClientThread::create(UniverseConnection(std::move(*packetSocket)));
        ASSERT_TRUE(client) << client.error().what();
        remoteASyncClients.push_back(std::move(*client));
    }

    List<std::unique_ptr<SyncClientThread>> remoteSyncClients;
    for (unsigned i = 0; i < NUM_REMOTE_SYNC_CONNECTIONS; ++i) {
        auto socket = TcpSocket::connect_to(address);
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
}
