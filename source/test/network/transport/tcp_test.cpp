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
import star.execution;
import star.format;
import star.game_types;
import star.io_device;
import star.json;
import star.list;
import star.logging;
import star.map;
import star.net_compatibility;
import star.net_packet_socket;
import star.net_packets;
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

constexpr std::size_t WORLD_CHUNK = PreparedPacketBatch::WORLD_CHUNK_BYTES;

// Independent of the sender: exercise the actual transport parser, including
// signed frame lengths, without relying on the sender to emit invalid frames.
void append_world_fragment(TcpPacketSocket& socket, std::uint64_t offset, std::uint8_t final,
                           std::span<char const> bytes, bool compressed = false) {
    DataStreamBuffer payload;
    ASSERT_TRUE(payload.write(offset));
    ASSERT_TRUE(payload.write(final));
    ASSERT_TRUE(payload.write_data(bytes));
    ByteArray encoded;
    if (compressed) {
        ASSERT_TRUE(compress(payload.span(), encoded));
    } else {
        encoded = payload.take_data();
    }
    DataStreamBuffer frame;
    ASSERT_TRUE(frame.write(std::uint8_t{254}));
    auto size = static_cast<std::int64_t>(encoded.size());
    ASSERT_TRUE(frame.write_vlq_i(compressed ? -size : size));
    ASSERT_TRUE(frame.write_data(encoded.span()));
    SocketTestAccess::append_input(socket, frame.span());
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

}  // namespace

TEST(UniverseConnections, NativeSocketTimeouts) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto& socket = *pair->first;
    SocketTestAccess::expect_timeout(socket, 60000);
    for (unsigned milliseconds : {999u, 1000u, 1250u, 0u}) {
        ASSERT_TRUE(socket.set_timeout(milliseconds));
        SocketTestAccess::expect_timeout(socket, milliseconds);
    }
}

TEST(UniverseConnections, LogMapBroadcastRetainsWireAndLocalPacket) {
    Logger logger;
    LogMap logMap;
    logMap.set_value("z", "last");
    logMap.set_value("a", "first");
    auto batch = std::make_shared<LogMapUpdate>(logMap.drain());
    auto local = LocalPacketSocket::open_pair();
    ASSERT_TRUE(local.first->send_packets({batch}));
    logMap.set_value("z", "next batch");

    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto tcp = TcpPacketSocket::open(logger, std::move(pair->first));
    ASSERT_TRUE(tcp) << tcp.error().what();
    UniverseConnection sender(std::move(*tcp));
    auto peer = TcpPacketSocket::open(logger, std::move(pair->second));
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
}

TEST(UniverseConnections, EntitySnapshotSharesWireAcrossBatchesAndPreservesOrder) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto transport = TcpPacketSocket::open(logger, std::move(pair->first));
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
}

TEST(UniverseConnections, PacketStatsPreserveSingleByteAboveFloatPrecision) {
    PacketStatCollector collector(std::numeric_limits<float>::max());
    constexpr auto PAYLOAD = 1uz << 24;
    collector.mix(PacketType::ProtocolRequest, PAYLOAD);
    collector.mix(PacketType::ProtocolRequest, 1);
    auto stats = SocketTestAccess::finish_stats_window(collector);
    EXPECT_EQ(stats.worstPacketSize, PAYLOAD + 1);
}

TEST(UniverseConnections, TcpFailedBatchPreservesQueueAndStreamGrouping) {
    Logger logger;
    for (bool streaming : {false, true}) {
        SCOPED_TRACE(streaming ? "TCP streaming" : "TCP legacy");
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair) << pair.error().what();
        auto transport = TcpPacketSocket::open(logger, std::move(pair->first));
        ASSERT_TRUE(transport) << transport.error().what();
        auto& socket = **transport;
        socket.set_net_rules(LEGACY_VERSION);
        socket.set_compression_stream_enabled(streaming);
        SocketTestAccess::hold_outgoing_stats_window(socket);

        ASSERT_FALSE(socket.send_packets({std::make_shared<ProtocolRequestPacket>(99),
                                          std::make_shared<StepUpdatePacket>(-1.0)}));
        EXPECT_FALSE(socket.sent_packets_pending());
        EXPECT_EQ(SocketTestAccess::outgoing_window_total(socket), 0u);
        ASSERT_TRUE(socket.send_packets({std::make_shared<ProtocolRequestPacket>(70)}));
        auto first = connection_test_frame(70);
        ASSERT_TRUE(first) << first.error().what();
        EXPECT_TRUE(std::ranges::equal(SocketTestAccess::pending_plain(socket), first->span()));

        ASSERT_FALSE(socket.send_packets({std::make_shared<ProtocolRequestPacket>(99),
                                          std::make_shared<StepUpdatePacket>(-1.0)}));
        EXPECT_TRUE(std::ranges::equal(SocketTestAccess::pending_plain(socket), first->span()));
        ASSERT_TRUE(socket.send_packets({std::make_shared<ProtocolRequestPacket>(71),
                                         std::make_shared<ProtocolRequestPacket>(72)}));

        DataStreamBuffer expected(std::move(*first));
        ASSERT_TRUE(expected.seek(expected.size()));
        ASSERT_TRUE(expected.write(PacketType::ProtocolRequest));
        ASSERT_TRUE(
            expected.write_vlq_i(streaming ? sizeof(VersionNumber) : 2 * sizeof(VersionNumber)));
        ASSERT_TRUE(expected.write(VersionNumber{71}));
        if (streaming) {
            ASSERT_TRUE(expected.write(PacketType::ProtocolRequest));
            ASSERT_TRUE(expected.write_vlq_i(sizeof(VersionNumber)));
        }
        ASSERT_TRUE(expected.write(VersionNumber{72}));
        EXPECT_TRUE(std::ranges::equal(SocketTestAccess::pending_plain(socket), expected.span()));
        EXPECT_EQ(SocketTestAccess::outgoing_window_total(socket),
                  streaming ? 0 : 3 * sizeof(VersionNumber));
        auto stats = SocketTestAccess::finish_outgoing_stats_window(socket);
        EXPECT_EQ(stats.worstPacketSize, 3 * sizeof(VersionNumber));
        EXPECT_EQ(stats.worstPacketType, PacketType::ProtocolRequest);
    }
}

TEST(UniverseConnections, TcpPartialDrainPreservesWireAndAppendOrder) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [outgoing, incoming] = std::move(*pair);
    ASSERT_TRUE(incoming->set_non_blocking(true));
    auto transport = TcpPacketSocket::open(logger, std::move(outgoing));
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
}

TEST(UniverseConnections, TcpCompressedTailPrecedesNewPlainFrames) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [outgoing, incoming] = std::move(*pair);
    ASSERT_TRUE(incoming->set_non_blocking(true));
    auto transport = TcpPacketSocket::open(logger, std::move(outgoing));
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
}

TEST(UniverseConnections, TcpEnablingCompressionUsesOnlyUnsentPlainTail) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [outgoing, incoming] = std::move(*pair);
    ASSERT_TRUE(incoming->set_non_blocking(true));
    auto transport = TcpPacketSocket::open(logger, std::move(outgoing));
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
}

TEST(UniverseConnections, TcpDrainCommitsPrefixBeforeNativeReset) {
    Logger logger;
    for (bool compressed : {false, true}) {
        SCOPED_TRACE(compressed);
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair) << pair.error().what();
        auto [outgoing, incoming] = std::move(*pair);
        ASSERT_TRUE(incoming->set_timeout(2000));
        auto transport = TcpPacketSocket::open(logger, std::move(outgoing));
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
        EXPECT_EQ((*drain)->wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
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
}

TEST(UniverseConnections, TcpWorldFragmentsRejectInvalidSequences) {
    Logger logger;
    auto reject = [&](std::string_view reason, auto inject, bool negotiated = true) {
        SCOPED_TRACE(reason);
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair) << pair.error().what();
        auto endpoint = TcpPacketSocket::open(logger, std::move(pair->second));
        ASSERT_TRUE(endpoint) << endpoint.error().what();
        auto& receiver = **endpoint;
        if (negotiated)
            receiver.enable_world_start_receive();
        inject(receiver);
        auto packets = receiver.receive_packets();
        ASSERT_TRUE(packets) << packets.error().what();
        EXPECT_TRUE(packets->empty());
        EXPECT_FALSE(receiver.is_open());
    };
    // Keep a valid, incomplete skyData field live while testing sequencing.
    DataStreamBuffer prefix;
    ASSERT_TRUE(prefix.write(Json()));
    ASSERT_TRUE(prefix.write_vlq_u(3 * WORLD_CHUNK));
    auto bytes = prefix.take_data();
    bytes.resize(WORLD_CHUNK + 1, 'a');
    auto chunk = bytes.span().first(WORLD_CHUNK);
    auto begin = [&](TcpPacketSocket& receiver) {
        append_world_fragment(receiver, 0, 0, chunk);
    };
    reject("no offer", begin, false);
    reject("send-only endpoint", [&](TcpPacketSocket& receiver) {
        receiver.enable_world_start_send();
        begin(receiver);
    }, false);
    reject("truncated header", [](TcpPacketSocket& receiver) {
        std::array<char, 4> wire{static_cast<char>(254), 4, 0, 1};
        SocketTestAccess::append_input(receiver, wire);
    });
    reject("final first fragment", [&](TcpPacketSocket& receiver) {
        WorldStartPacket start;
        start.respawnInWorld = true;
        DataStreamBuffer payload;
        payload.set_stream_compatibility_version(receiver.net_rules());
        ASSERT_TRUE(start.write(payload));
        append_world_fragment(receiver, 0, 1, payload.span());
    });
    reject("empty final fragment", [&](TcpPacketSocket& receiver) {
        begin(receiver);
        append_world_fragment(receiver, WORLD_CHUNK, 1, {});
    });
    reject("short non-final fragment", [&](TcpPacketSocket& receiver) {
        append_world_fragment(receiver, 0, 0, chunk.first(WORLD_CHUNK - 1));
    });
    for (bool compressed : {false, true}) {
        reject(compressed ? "inflated length" : "frame length", [&](TcpPacketSocket& receiver) {
            append_world_fragment(receiver, 0, 0, bytes.span(), compressed);
        });
    }
    reject("missing initial fragment", [&](TcpPacketSocket& receiver) {
        append_world_fragment(receiver, WORLD_CHUNK, 0, chunk);
    });
    reject("duplicate fragment", [&](TcpPacketSocket& receiver) {
        begin(receiver);
        begin(receiver);
    });
    reject("gap", [&](TcpPacketSocket& receiver) {
        begin(receiver);
        append_world_fragment(receiver, WORLD_CHUNK + 1, 0, chunk);
    });
    reject("offset high bits", [&](TcpPacketSocket& receiver) {
        begin(receiver);
        append_world_fragment(receiver, (std::uint64_t{1} << 32) + WORLD_CHUNK, 0, chunk);
    });
    reject("invalid final flag", [&](TcpPacketSocket& receiver) {
        WorldStartPacket start;
        start.respawnInWorld = true;
        start.skyData = ByteArray(WORLD_CHUNK, 's');
        DataStreamBuffer payload;
        payload.set_stream_compatibility_version(receiver.net_rules());
        ASSERT_TRUE(start.write(payload));
        append_world_fragment(receiver, 0, 0, payload.span().first(WORLD_CHUNK));
        append_world_fragment(receiver, WORLD_CHUNK, 2, payload.span().subspan(WORLD_CHUNK));
    });
    reject("excessive JSON nesting", [&](TcpPacketSocket& receiver) {
        DataStreamBuffer nested;
        for (unsigned i = 0; i < 1024; ++i) {
            ASSERT_TRUE(nested.write(std::uint8_t{6}));  // Array
            ASSERT_TRUE(nested.write_vlq_u(1));
        }
        ASSERT_TRUE(nested.write_data(chunk.first(WORLD_CHUNK - nested.size())));
        append_world_fragment(receiver, 0, 0, nested.span());
    });
    reject("interleaved packet", [&](TcpPacketSocket& receiver) {
        begin(receiver);
        auto frame = connection_test_frame(71);
        ASSERT_TRUE(frame);
        SocketTestAccess::append_input(receiver, frame->span());
    });
}

TEST(UniverseConnections, TcpWorldFragmentsGrowOnlyFromReceivedBytes) {
    Logger logger;
    for (bool string : {false, true}) {
        SCOPED_TRACE(string ? "template string" : "sky blob");
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair);
        auto endpoint = TcpPacketSocket::open(logger, std::move(pair->second));
        ASSERT_TRUE(endpoint);
        auto& receiver = **endpoint;
        receiver.enable_world_start_receive();

        DataStreamBuffer prefix;
        ASSERT_TRUE(prefix.write<std::uint8_t>(string ? 5 : 1));  // String or null template.
        ASSERT_TRUE(prefix.write_vlq_u(std::uint64_t{1} << 40));
        auto first = prefix.take_data();
        first.resize(WORLD_CHUNK, 'a');
        append_world_fragment(receiver, 0, 0, first.span());
        auto partial = receiver.receive_packets();
        ASSERT_TRUE(partial && partial->empty());
        ASSERT_TRUE(receiver.is_open());

        append_world_fragment(receiver, WORLD_CHUNK, 1, first.span().first(1));
        auto truncated = receiver.receive_packets();
        ASSERT_TRUE(truncated && truncated->empty());
        EXPECT_FALSE(receiver.is_open());
    }
}

TEST(UniverseConnections, TcpWorldFragmentsPublishOnlyOneExactWorld) {
    Logger logger;
    WorldStartPacket start;
    start.respawnInWorld = true;
    start.skyData = ByteArray(WORLD_CHUNK, 's');
    start.permissions = {false, true, false};
    DataStreamBuffer payload;
    payload.set_stream_compatibility_version(OPEN_PROTOCOL_VERSION);
    ASSERT_TRUE(start.write(payload));
    auto size = payload.size();
    ASSERT_TRUE(payload.write(std::uint8_t{0}));
    for (int adjustment : {-1, 0, 1}) {
        SCOPED_TRACE(adjustment);
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair) << pair.error().what();
        auto endpoint = TcpPacketSocket::open(logger, std::move(pair->second));
        ASSERT_TRUE(endpoint) << endpoint.error().what();
        auto& receiver = **endpoint;
        receiver.set_net_rules(OPEN_PROTOCOL_VERSION);
        receiver.enable_world_start_receive();
        auto bytes = payload.span().first(static_cast<std::int64_t>(size) + adjustment);
        append_world_fragment(receiver, 0, 0, bytes.first(WORLD_CHUNK), true);
        auto partial = receiver.receive_packets();
        ASSERT_TRUE(partial && partial->empty());
        ASSERT_TRUE(receiver.is_open());

        append_world_fragment(receiver, WORLD_CHUNK, 1, bytes.subspan(WORLD_CHUNK));
        if (!adjustment) {
            // A second transfer and ordinary traffic can follow immediately.
            append_world_fragment(receiver, 0, 0, bytes.first(WORLD_CHUNK));
            append_world_fragment(receiver, WORLD_CHUNK, 1, bytes.subspan(WORLD_CHUNK));
            auto marker = connection_test_frame(77);
            ASSERT_TRUE(marker);
            SocketTestAccess::append_input(receiver, marker->span());
        }
        auto packets = receiver.receive_packets();
        ASSERT_TRUE(packets) << packets.error().what();
        if (adjustment) {
            EXPECT_TRUE(packets->empty());
            EXPECT_FALSE(receiver.is_open());
            continue;
        }
        ASSERT_TRUE(receiver.is_open());
        ASSERT_EQ(packets->size(), 3u);
        for (auto const& packet : *packets | std::views::take(2)) {
            auto world = as<WorldStartPacket>(packet);
            ASSERT_TRUE(world);
            EXPECT_EQ(world->skyData, start.skyData);
            EXPECT_FALSE(world->permissions.build);
        }
        auto marker = as<ProtocolRequestPacket>(packets->back());
        ASSERT_TRUE(marker);
        EXPECT_EQ(marker->requestProtocolVersion, 77u);
    }
}

TEST(UniverseConnections, TcpWorldFragmentsSplitVlqAndPropertyWithProgress) {
    Logger logger;
    WorldStartPacket start;
    start.respawnInWorld = true;
    // The first byte of the second string length is the last byte of frame one.
    start.templateData =
        JsonArray{String(std::string(WORLD_CHUNK - 8, 'p')), String(std::string(128, 'b'))};
    start.worldProperties = JsonObject{{"map", String(std::string(2 * WORLD_CHUNK + 17, 'm'))}};
    start.skyData = ByteArray(WORLD_CHUNK, 's');
    DataStreamBuffer payload;
    payload.set_stream_compatibility_version(OPEN_PROTOCOL_VERSION);
    ASSERT_TRUE(start.write(payload));
    // Keep the same VLQ width for skyData while making the final frame full.
    start.skyData.resize(5 * WORLD_CHUNK - payload.size());
    payload.clear();
    ASSERT_TRUE(start.write(payload));
    ASSERT_EQ(payload.size(), 4 * WORLD_CHUNK);
    for (bool final : {false, true}) {
        SCOPED_TRACE(final);
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair);
        auto endpoint = TcpPacketSocket::open(logger, std::move(pair->second));
        ASSERT_TRUE(endpoint);
        auto& receiver = **endpoint;
        receiver.set_net_rules(OPEN_PROTOCOL_VERSION);
        receiver.enable_world_start_receive();
        for (std::size_t offset = 0; offset < payload.size(); offset += WORLD_CHUNK) {
            auto last = offset + WORLD_CHUNK == payload.size();
            auto stale = SocketTestAccess::world_start_deadline(receiver);
            append_world_fragment(receiver, offset, last && final,
                                  payload.span().subspan(offset, WORLD_CHUNK));
            auto packets = receiver.receive_packets();
            ASSERT_TRUE(packets);
            auto deadline = SocketTestAccess::world_start_deadline(receiver);
            if (!last) {
                ASSERT_TRUE(receiver.is_open());
                ASSERT_TRUE(packets->empty());
                ASSERT_TRUE(deadline);
                if (stale)
                    EXPECT_GT(*deadline, *stale);
                SocketTestAccess::age_world_start(receiver,
                                                  PreparedPacketBatch::WORLD_TRANSFER_TIMEOUT / 2);
                auto aged = SocketTestAccess::world_start_deadline(receiver);
                auto idle = receiver.receive_packets();
                ASSERT_TRUE(idle && idle->empty());
                EXPECT_EQ(SocketTestAccess::world_start_deadline(receiver), aged);
            } else if (final) {
                ASSERT_FALSE(deadline);
                ASSERT_EQ(packets->size(), 1u);
                auto world = as<WorldStartPacket>(packets->front());
                ASSERT_TRUE(world);
                EXPECT_EQ(world->templateData, start.templateData);
                EXPECT_EQ(world->skyData, start.skyData);
                EXPECT_EQ(world->worldProperties, start.worldProperties);
            } else {
                EXPECT_TRUE(packets->empty());
                EXPECT_FALSE(receiver.is_open());
            }
        }
    }
}

TEST(UniverseConnections, TcpCompressedWorldBoundsReadAheadAfterOrdinaryFrames) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair);
    auto endpoint = TcpPacketSocket::open(logger, std::move(pair->second));
    ASSERT_TRUE(endpoint);
    auto& receiver = **endpoint;
    receiver.set_net_rules(OPEN_PROTOCOL_VERSION);
    receiver.enable_world_start_receive();

    WorldParametersUpdatePacket ordinary(ByteArray(WORLD_CHUNK + 1024, 'x'));
    DataStreamBuffer prefix;
    ASSERT_TRUE(ordinary.write(prefix));
    DataStreamBuffer frame;
    ASSERT_TRUE(frame.write(ordinary.type()));
    ASSERT_TRUE(frame.write_vlq_i(prefix.size()));
    ASSERT_TRUE(frame.write_data(prefix.span()));
    SocketTestAccess::append_input(receiver, frame.span());
    auto marker = connection_test_frame(88);
    ASSERT_TRUE(marker);
    SocketTestAccess::append_input(receiver, marker->span());
    WorldStartPacket start;
    start.respawnInWorld = true;
    start.skyData = ByteArray(3 * WORLD_CHUNK, 's');
    DataStreamBuffer payload;
    payload.set_stream_compatibility_version(OPEN_PROTOCOL_VERSION);
    ASSERT_TRUE(start.write(payload));
    for (std::size_t offset = 0; offset < payload.size(); offset += WORLD_CHUNK) {
        auto n = std::min(WORLD_CHUNK, payload.size() - offset);
        append_world_fragment(receiver, offset, offset + n == payload.size(),
                              payload.span().subspan(offset, n));
    }
    SocketTestAccess::compress_input(receiver);
    ASSERT_EQ(receiver.read_data(), true);
    EXPECT_EQ(SocketTestAccess::pending_input(receiver), frame.size());
    auto first = receiver.receive_packets();
    ASSERT_TRUE(first && first->size() == 1);
    EXPECT_EQ(first->front()->type(), ordinary.type());
    List<std::shared_ptr<Packet>> received;
    for (unsigned turn = 0; turn < 5 && received.size() < 2; ++turn) {
        ASSERT_EQ(receiver.read_data(), true);
        EXPECT_LE(SocketTestAccess::pending_input(receiver), WORLD_CHUNK + 20);
        auto packets = receiver.receive_packets();
        ASSERT_TRUE(packets);
        received.append_range(std::move(*packets));
    }
    ASSERT_EQ(received.size(), 2u);
    EXPECT_EQ(received.front()->type(), PacketType::ProtocolRequest);
    auto world = as<WorldStartPacket>(received.back());
    ASSERT_TRUE(world);
    EXPECT_EQ(world->skyData, start.skyData);
}

TEST(UniverseConnections, TcpWorldFragmentTimeoutOnIdlePoll) {
    Logger logger;
    for (bool headerOnly : {false, true}) {
        SCOPED_TRACE(headerOnly);
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair) << pair.error().what();
        auto endpoint = TcpPacketSocket::open(logger, std::move(pair->second));
        ASSERT_TRUE(endpoint) << endpoint.error().what();
        auto& receiver = **endpoint;
        receiver.enable_world_start_receive();
        if (headerOnly) {
            std::array<char, 1> type{static_cast<char>(254)};
            SocketTestAccess::append_input(receiver, type);
        } else {
            DataStreamBuffer prefix;
            ASSERT_TRUE(prefix.write(Json()));
            ASSERT_TRUE(prefix.write_vlq_u(2 * WORLD_CHUNK));
            auto chunk = prefix.take_data();
            chunk.resize(WORLD_CHUNK, 'a');
            append_world_fragment(receiver, 0, 0, chunk.span());
        }
        auto packets = receiver.receive_packets();
        ASSERT_TRUE(packets && packets->empty());
        ASSERT_TRUE(receiver.is_open());
        SocketTestAccess::age_world_start(receiver, PreparedPacketBatch::WORLD_TRANSFER_TIMEOUT);
        if (!headerOnly)
            EXPECT_EQ(receiver.read_data(), false);
        auto idle = receiver.receive_packets();
        ASSERT_TRUE(idle && idle->empty());
        EXPECT_FALSE(receiver.is_open());
    }
}

TEST(UniverseConnections, TcpCompressedBatchLargerThanOnePacketBudget) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto sender = TcpPacketSocket::open(logger, std::move(pair->first));
    auto receiver = TcpPacketSocket::open(logger, std::move(pair->second));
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
}

TEST(UniverseConnections, LocalZeroDeadlineAndQueuedPacketAfterPeerClose) {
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
}

TEST(UniverseConnections, CancelledWaitsLeaveConnectionAndQueuedPacketsUsable) {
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
}

TEST(UniverseConnections, LocalDeliveryAndPeerCloseWakeReadiness) {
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

    auto closeTask = ConnectionTestAsync<bool>::create([&] { return receiver.receive_any(2000); });
    ASSERT_TRUE(closeTask) << closeTask.error().what();
    auto& closed = **closeTask;
    sender.close();
    EXPECT_EQ(closed.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
    EXPECT_EQ(closed.get(), false);
}

TEST(UniverseConnections, LocalCloseDoesNotWaitForReceiveDeadline) {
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
}

TEST(UniverseConnections, TcpPartialHeaderBodyAndZeroDeadline) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [sender, socket] = std::move(*pair);
    auto packetSocket = TcpPacketSocket::open(logger, std::move(socket));
    ASSERT_TRUE(packetSocket) << packetSocket.error().what();
    auto& transport = **packetSocket;
    UniverseConnection receiver(std::move(*packetSocket));
    auto frameResult = connection_test_frame(43);
    ASSERT_TRUE(frameResult) << frameResult.error().what();
    auto& frame = *frameResult;
    ASSERT_GT(frame.size(), 2u);
    ASSERT_EQ(sender->send(std::span<char const>(frame).first(1)), 1u);
    ASSERT_TRUE(
        transport.wait_for_data(false, std::chrono::steady_clock::now() + std::chrono::seconds(2)));
    EXPECT_EQ(receiver.receive_any(0), false);
    ASSERT_EQ(sender->send(std::span<char const>(frame).subspan(1, frame.size() - 2)),
              frame.size() - 2);
    ASSERT_TRUE(
        transport.wait_for_data(false, std::chrono::steady_clock::now() + std::chrono::seconds(2)));
    EXPECT_EQ(receiver.receive_any(0), false);
    ASSERT_EQ(sender->send(std::span<char const>(frame).last(1)), 1u);
    ASSERT_TRUE(
        transport.wait_for_data(false, std::chrono::steady_clock::now() + std::chrono::seconds(2)));
    ASSERT_EQ(receiver.receive_any(0), true);
    EXPECT_EQ(connection_test_version(receiver), 43u);
    EXPECT_EQ(receiver.receive_any(0), false);
}

TEST(UniverseConnections, TcpCompletePacketBeforeEofAndTruncatedPacketAtEof) {
    Logger logger;
    {
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair) << pair.error().what();
        auto [sender, socket] = std::move(*pair);
        auto packetSocket = TcpPacketSocket::open(logger, std::move(socket));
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
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair) << pair.error().what();
        auto [sender, socket] = std::move(*pair);
        auto packetSocket = TcpPacketSocket::open(logger, std::move(socket));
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
}

TEST(UniverseConnections, TcpCloseWakesNativeReadinessWithoutHoldingConnectionLock) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [sender, socket] = std::move(*pair);
    auto packetSocket = TcpPacketSocket::open(logger, std::move(socket));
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
    EXPECT_EQ(received.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
    auto before = std::chrono::steady_clock::now();
    receiver.close();
    EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::milliseconds(500));
    EXPECT_EQ(received.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
    EXPECT_EQ(received.get(), false);
}

TEST(UniverseConnections, TcpCloseInterruptsBlockingReceive) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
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
    auto closeTask = ConnectionTestAsync<void>::create([&]() -> std::expected<void, StarException> {
        socket->close();
        return {};
    });
    ASSERT_TRUE(closeTask) << closeTask.error().what();
    EXPECT_EQ((*closeTask)->wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
    sender->close();
    EXPECT_TRUE((*closeTask)->get());
    auto received = (*receiveTask)->get();
    if (received)
        EXPECT_EQ(*received, 0u);
    else
        EXPECT_TRUE(received.error().is<SocketClosedException>()) << received.error().what();
    EXPECT_FALSE(socket->is_open());
}

TEST(UniverseConnections, TcpBufferedPacketSurvivesLocalClose) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [sender, socket] = std::move(*pair);
    auto packetSocket = TcpPacketSocket::open(logger, std::move(socket));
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
}

TEST(UniverseConnections, TcpShutdownWakesEveryNativeReadinessWaiter) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [sender, socket] = std::move(*pair);
    auto wait = [&] {
        return socket->wait_for_data(false,
                                     std::chrono::steady_clock::now() + std::chrono::seconds(2));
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
}

TEST(UniverseConnections, TcpPeerCloseWakesReceiveDeadline) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [sender, socket] = std::move(*pair);
    auto packetSocket = TcpPacketSocket::open(logger, std::move(socket));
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
}

TEST(UniverseConnections, LocalAndTcpReadinessRespectFiniteDeadline) {
    Logger logger;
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
        auto pair = connection_test_tcp_pair(logger);
        ASSERT_TRUE(pair) << pair.error().what();
        auto [sender, socket] = std::move(*pair);
        auto packetSocket = TcpPacketSocket::open(logger, std::move(socket));
        ASSERT_TRUE(packetSocket) << packetSocket.error().what();
        UniverseConnection receiver(std::move(*packetSocket));
        auto before = std::chrono::steady_clock::now();
        EXPECT_EQ(receiver.receive_any(25), false);
        auto elapsed = std::chrono::steady_clock::now() - before;
        EXPECT_GE(elapsed, std::chrono::milliseconds(20));
        EXPECT_LT(elapsed, std::chrono::milliseconds(500));
    }
}

TEST(UniverseConnections, TcpCompressedBackpressureRetainsAndDrainsPendingTail) {
    Logger logger;
    auto pair = connection_test_tcp_pair(logger);
    ASSERT_TRUE(pair) << pair.error().what();
    auto [outgoing, incoming] = std::move(*pair);
    ASSERT_TRUE(SocketTestAccess::set_buffer_size(*outgoing, SO_SNDBUF, 16384));
    ASSERT_TRUE(SocketTestAccess::set_buffer_size(*incoming, SO_RCVBUF, 65536));
    auto sendSocket = TcpPacketSocket::open(logger, std::move(outgoing));
    ASSERT_TRUE(sendSocket) << sendSocket.error().what();
    auto& sendTransport = **sendSocket;
    (*sendSocket)->set_compression_stream_enabled(true);
    auto receiveSocket = TcpPacketSocket::open(logger, std::move(incoming));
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
    ASSERT_TRUE(backpressured) << "Native socket never reported backpressure after " << packetCount
                               << " packets";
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
}
