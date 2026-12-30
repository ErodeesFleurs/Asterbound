module;
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#endif
#include "gtest/gtest.h"

import std;
import star.byte_array;
import star.casting;
import star.format;
import star.host_address;
import star.list;
import star.logging;
import star.net_compatibility;
import star.net_impl;
import star.net_packet_socket;
import star.net_packets;
import star.server_rcon;
import star.socket;
import star.string;
import star.tcp;
import star.thread;
import star.universe_connection;
import star.version;
import star.zstd_compression;

namespace Star {
// Only this real-socket fixture changes native buffer sizes; production sockets
// retain their normal settings and expose no test/failure control API.
struct SocketTestAccess {
    static HostAddressWithPort listen_address(TcpServer const& server) {
        return server.listenSocket_.local_address();
    }
    static HostAddressWithPort rcon_address(ServerRconThread& server) {
        return listen_address(*server.rconServer_);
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
    static auto direct_transfer(CompressedPacketSocket& socket) {
        return socket.directQueue_.front().transfer;
    }
    static void append_input(TcpPacketSocket& socket, std::span<char const> wire) {
        socket.inputBuffer_.append(wire);
    }
    static void compress_input(TcpPacketSocket& socket) {
        auto stream = CompressionStream::create();
        ASSERT_TRUE(stream);
        auto compressed = stream->compress(socket.inputBuffer_.span());
        ASSERT_TRUE(compressed);
        socket.compressedInput_ = std::move(*compressed);
        socket.inputBuffer_.reset();
        socket.set_compression_stream_enabled(true);
    }
    static std::size_t pending_input(TcpPacketSocket const& socket) {
        return socket.inputBuffer_.size();
    }
    static void age_world_start(CompressedPacketSocket& socket,
                                std::chrono::steady_clock::duration elapsed) {
        ASSERT_TRUE(socket.incomingWorld_);
        socket.incomingWorld_->deadline -= elapsed;
    }
    static std::optional<std::chrono::steady_clock::time_point>
    world_start_deadline(CompressedPacketSocket const& socket) {
        if (!socket.incomingWorld_)
            return {};
        return socket.incomingWorld_->deadline;
    }
    static std::span<char const> pending_plain(TcpPacketSocket const& socket) {
        return socket.outputBuffer_.span();
    }
    static std::span<char const> pending_compressed(TcpPacketSocket const& socket) {
        return socket.compressedOutputBuffer_.span();
    }
    static PacketStats finish_stats_window(PacketStatCollector& collector) {
        collector.calculationWindow_ = {};
        return collector.stats();
    }
    static void hold_outgoing_stats_window(TcpPacketSocket& socket) {
        socket.outgoingStats_.calculationWindow_ = std::chrono::duration<float>::max();
    }
    static std::size_t outgoing_window_total(TcpPacketSocket const& socket) {
        return socket.outgoingStats_.totalBytes_;
    }
    static PacketStats finish_outgoing_stats_window(TcpPacketSocket& socket) {
        return finish_stats_window(socket.outgoingStats_);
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

export module star.test_transport;

export namespace Star {
using ::Star::SocketTestAccess;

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

}  // namespace Star
