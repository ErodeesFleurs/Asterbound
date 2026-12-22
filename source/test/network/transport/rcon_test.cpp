#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

import std;
import star.algorithm;
import star.configuration;
import star.file;
import star.format;
import star.game_test;
import star.host_address;
import star.io_device;
import star.json;
import star.list;
import star.logging;
import star.random;
import star.root;
import star.server_rcon;
import star.socket;
import star.string;
import star.tcp;
import star.test_transport;
import star.thread;
import star.universe_server;

#include "gtest/gtest.h"

using namespace Star;

namespace {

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

}  // namespace
