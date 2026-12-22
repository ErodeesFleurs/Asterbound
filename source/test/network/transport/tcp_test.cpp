#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

import std;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.data_stream;
import star.data_stream_devices;
import star.execution;
import star.format;
import star.game_test;
import star.game_types;
import star.io_device;
import star.list;
import star.logging;
import star.map;
import star.net_compatibility;
import star.net_packet_socket;
import star.net_packets;
import star.root;
import star.simulation_batches;
import star.socket;
import star.string;
import star.tcp;
import star.test_transport;
import star.thread;
import star.universe_connection;
import star.version;
import star.zstd_compression;

#include "gtest/gtest.h"

using namespace Star;

namespace {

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
