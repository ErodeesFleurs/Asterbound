import std;
import star.performance;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.compression;
import star.data_stream;
import star.data_stream_devices;
import star.format;
import star.io_device;
import star.list;
import star.logging;
import star.map;
import star.net_compatibility;
import star.net_packet_socket;
import star.net_packets;
import star.output_proxy;
import star.p2p_networking_service;
import star.socket;
import star.tcp;
import star.vlq;
import star.zstd_compression;

namespace Star {

PreparedPacketBatch::Transfer::~Transfer() {
    if (budget) {
        std::lock_guard lock(budget->mutex);
        --budget->active;
        budget->bytes -= charge;
    }
}

bool PreparedPacketBatch::consume_sent() {
    if (!transfer) {
        reservedBytes = 0;
        worldStartBytes = 0;
        return true;
    }
    auto index = transfer->next++;
    auto& group = groups[index];
    auto bytes = reservation(group, transfer->headerCapacity);
    reservedBytes -= bytes;
    if (index >= transfer->first && index < transfer->end)
        worldStartBytes -= bytes;
    group.payload = ByteArray{};
    return transfer->next == groups.size();
}

std::size_t PreparedPacketBatch::reservation(Group const& group, std::size_t headerCapacity) const {
    auto size = group.bytes().size();
    auto bytes = headerCapacity + size;
    if (streamCompression || group.compressionMode != PacketCompressionMode::Disabled)
        bytes += size / 64 + 256;
    return bytes;
}

namespace {
constexpr std::size_t PACKET_SIZE_LIMIT = 64 * 1024 * 1024;
// TCP starts with a type byte and signed VLQ length; P2P has a type and bool byte.
constexpr std::size_t TCP_HEADER_CAPACITY = 1 + MAX_VLQ_BYTES;
constexpr std::size_t P2P_HEADER_SIZE = 2;
constexpr std::size_t INPUT_BUFFER_LIMIT = PACKET_SIZE_LIMIT + TCP_HEADER_CAPACITY;

using PacketList = List<std::shared_ptr<Packet>>;

enum class PacketGrouping { Single, Type, TypeAndCompression };

std::expected<PreparedPacketBatch::Group, StarException>
encode_packet_group(PacketList::const_iterator& next, PacketList::const_iterator end,
                    PacketGrouping grouping, NetCompatibilityRules rules) {
    PreparedPacketBatch::Group group;
    group.type = (*next)->type();
    group.compressionMode = grouping == PacketGrouping::TypeAndCompression
                                ? (*next)->compression_mode()
                                : PacketCompressionMode::Disabled;
    auto joins = [&](auto it) {
        return grouping != PacketGrouping::Single && it != end && (*it)->type() == group.type &&
               (grouping != PacketGrouping::TypeAndCompression ||
                (*it)->compression_mode() == group.compressionMode);
    };

    // A singleton can keep the exact world-produced block through admission.
    // Adjacent updates still form one legacy payload; write() appends their
    // frozen images in order without iterating any of the delta maps again.
    if (group.type == PacketType::EntityUpdateSet) {
        auto update = as_ref<EntityUpdateSetPacket>(**next);
        if (update && update->get().wire_snapshot() && !joins(std::next(next))) {
            group.payload = update->get().wire_snapshot();
            ++next;
            return group;
        }
    }

    DataStreamBuffer payload;
    payload.set_stream_compatibility_version(rules);
    do {
        auto written = (*next++)->write(payload);
        if (!written)
            return std::unexpected(std::move(written.error()));
    } while (joins(next));

    if constexpr (DEBUG_ENABLED) {
        // Only legacy batching depends on each group containing data for its packet count.
        if (grouping == PacketGrouping::TypeAndCompression && payload.empty())
            return std::unexpected(StarPacketException("Packet contains no serialized data"));
    }
    group.payload = payload.take_data();
    return group;
}

struct WirePayload {
    std::span<char const> bytes;
    bool compressed;
};

std::expected<WirePayload, StarException>
select_wire_payload(std::span<char const> payload, PacketCompressionMode mode, ByteArray& scratch) {
    bool required = mode == PacketCompressionMode::Enabled;
    if (required || (mode == PacketCompressionMode::Automatic && payload.size() > 64)) {
        auto compressed = compress(payload, scratch);
        if (!compressed)
            return std::unexpected(std::move(compressed.error()));
        if (!scratch.empty() && (required || scratch.size() < payload.size()))
            return WirePayload{scratch.span(), true};
    }
    return WirePayload{payload, false};
}

std::expected<PreparedPacketBatch, StarException>
prepare_packet_batch(PacketList packets, PacketGrouping grouping, bool streaming,
                     NetCompatibilityRules rules, std::size_t headerCapacity, bool fragments) {
    PreparedPacketBatch batch;
    batch.streamCompression = streaming;
    if (grouping == PacketGrouping::Single)
        batch.groups.reserve(packets.size());
    auto next = packets.cbegin();
    auto end = packets.cend();
    while (next != end) {
        if ((*next)->type() == PacketType::WorldStart) {
            auto start = as_ref<WorldStartPacket>(**next);
            if (!start)
                return std::unexpected(StarPacketException("Invalid WorldStart packet"));
            auto frames = start->get().entry_frames(rules, fragments,
                                                    PreparedPacketBatch::WORLD_CHUNK_BYTES,
                                                    PreparedPacketBatch::WORLD_TRANSFER_LIMIT,
                                                    PACKET_SIZE_LIMIT);
            if (!frames)
                return std::unexpected(
                    PreparedPacketBatch::EntryError::format("WorldStart: {}", frames.error().what()));
            auto first = batch.groups.size();
            bool divided = frames->size() > 1;
            bool large = divided || frames->front().size() > PreparedPacketBatch::WORLD_CHUNK_BYTES;
            if (large) {
                if (batch.transfer)
                    return std::unexpected(
                        PreparedPacketBatch::EntryError("Multiple large WorldStart packets in one batch"));
                batch.transfer = std::make_shared<PreparedPacketBatch::Transfer>(
                    first, first + frames->size(), headerCapacity);
            }
            auto mode = streaming ? PacketCompressionMode::Disabled : (*next)->compression_mode();
            auto before = batch.reservedBytes;
            for (auto& frame : *frames) {
                auto type = divided && fragments ? PreparedPacketBatch::WORLD_FRAGMENT
                            : batch.groups.size() == first ? PacketType::WorldStart
                                                          : PacketType::UpdateWorldProperties;
                auto& group = batch.groups.emplace_back(type, mode, std::move(frame));
                batch.reservedBytes += batch.reservation(group, headerCapacity);
            }
            if (large || !batch.worldStartBytes)
                batch.worldStartBytes = batch.reservedBytes - before;
            ++next;
            continue;
        }
        auto group = encode_packet_group(next, end, grouping, rules);
        if (!group)
            return std::unexpected(std::move(group.error()));
        batch.reservedBytes += batch.reservation(*group, headerCapacity);
        batch.groups.push_back(std::move(*group));
    }
    return batch;
}
}  // namespace

PacketStatCollector::PacketStatCollector() : PacketStatCollector(1.0f) {}

PacketStatCollector::PacketStatCollector(float calculationWindow)
    : calculationWindow_(calculationWindow),
      stats_(),
      totalBytes_(0),
      lastMixTime_() {}

void PacketStatCollector::mix(std::size_t size) {
    calculate_();
    totalBytes_ += size;
}

void PacketStatCollector::mix(PacketType type, std::size_t size, bool addToTotal) {
    calculate_();
    unmixed_[type] += size;
    if (addToTotal)
        totalBytes_ += size;
}

void PacketStatCollector::mix(HashMap<PacketType, std::size_t> const& sizes, bool addToTotal) {
    calculate_();
    for (auto const& p : sizes) {
        if (addToTotal)
            totalBytes_ += p.second;
        unmixed_[p.first] += p.second;
    }
}

PacketStats PacketStatCollector::stats() const {
    const_cast<PacketStatCollector&>(*this).calculate_();
    return stats_;
}

void PacketStatCollector::calculate_() {
    auto currentTime = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    std::chrono::duration<float> elapsedTime((currentTime - lastMixTime_).count() / 1000.0f);
    if (elapsedTime >= calculationWindow_) {
        lastMixTime_ = currentTime;
        stats_.worstPacketSize = 0;

        for (auto& pair : unmixed_) {
            if (pair.second > stats_.worstPacketSize) {
                stats_.worstPacketType = pair.first;
                stats_.worstPacketSize = pair.second;
            }
        }
        stats_.bytesPerSecond = std::round(static_cast<float>(totalBytes_) / elapsedTime.count());
        totalBytes_ = 0;
        unmixed_.clear();
    }
}

std::optional<PacketStats> PacketSocket::incoming_stats() const {
    return {};
}
bool PacketSocket::supports_prepared_send() const noexcept {
    return false;
}
std::expected<PreparedPacketBatch, StarException> PacketSocket::prepare_packets(PacketList) {
    return std::unexpected(StarException("PacketSocket does not support prepared sends"));
}
std::expected<void, StarException> PacketSocket::send_prepared(PreparedPacketBatch const&, bool) {
    return std::unexpected(StarException("PacketSocket does not support prepared sends"));
}

std::optional<PacketStats> PacketSocket::outgoing_stats() const {
    return {};
}
void PacketSocket::set_net_rules(NetCompatibilityRules netRules) {
    netRules_ = netRules;
}
NetCompatibilityRules PacketSocket::net_rules() const {
    return netRules_;
}

void CompressedPacketSocket::set_compression_stream_enabled(bool enabled) {
    useCompressionStream_ = enabled;
}
bool CompressedPacketSocket::compression_stream_enabled() const {
    return useCompressionStream_;
}

std::expected<void, StarException> CompressedPacketSocket::initialize_compression() {
    auto compression = CompressionStream::create();
    if (!compression)
        return std::unexpected(std::move(compression.error()));
    auto decompression = DecompressionStream::create();
    if (!decompression)
        return std::unexpected(std::move(decompression.error()));
    compressionStream.emplace(std::move(*compression));
    decompressionStream.emplace(std::move(*decompression));
    return {};
}

std::pair<std::unique_ptr<LocalPacketSocket>, std::unique_ptr<LocalPacketSocket>>
LocalPacketSocket::open_pair() {
    auto lhsIncomingPipe = std::make_shared<Pipe>();
    auto rhsIncomingPipe = std::make_shared<Pipe>();

    std::weak_ptr<Pipe> lhsOutgoingPipe(rhsIncomingPipe);
    std::weak_ptr<Pipe> rhsOutgoingPipe(lhsIncomingPipe);
    return {std::make_unique<LocalPacketSocket>(ConstructionKey{}, std::move(lhsIncomingPipe),
                                                std::move(lhsOutgoingPipe)),
            std::make_unique<LocalPacketSocket>(ConstructionKey{}, std::move(rhsIncomingPipe),
                                                std::move(rhsOutgoingPipe))};
}

LocalPacketSocket::~LocalPacketSocket() {
    close();
}

bool LocalPacketSocket::is_open() const {
    auto incomingPipe = std::atomic_load(&incomingPipe_);
    if (!incomingPipe)
        return false;
    std::lock_guard locker(incomingPipe->mutex);
    return incomingPipe->open && incomingPipe->peerOpen;
}

void LocalPacketSocket::close() {
    if (auto incomingPipe = std::atomic_exchange(&incomingPipe_, std::shared_ptr<Pipe>())) {
        {
            std::lock_guard locker(incomingPipe->mutex);
            incomingPipe->open = false;
        }
        incomingPipe->ready.notify_all();
        if (auto outgoingPipe = outgoingPipe_.lock()) {
            {
                std::lock_guard locker(outgoingPipe->mutex);
                outgoingPipe->peerOpen = false;
            }
            outgoingPipe->ready.notify_all();
        }
    }
}

std::expected<void, StarException>
LocalPacketSocket::send_packets(List<std::shared_ptr<Packet>> packets) {
    if (packets.empty() || !is_open())
        return {};

    if (auto outgoingPipe = outgoingPipe_.lock()) {
        std::lock_guard locker(outgoingPipe->mutex);
        if (!outgoingPipe->open)
            return {};

        if constexpr (DEBUG_ENABLED) {
            // Check serialization without replacing the original packets. The round
            // trip is not bijective: ProtocolResponsePacket::read keys off the
            // compression mode, and using its round-trip result breaks the handshake.
            DataStreamBuffer buffer;
            buffer.set_stream_compatibility_version(net_rules());
            for (auto const& inPacket : packets) {
                buffer.clear();
                auto written = inPacket->write(buffer);
                if (!written)
                    return std::unexpected(std::move(written.error()));
                auto created = create_packet(inPacket->type());
                if (!created)
                    return std::unexpected(std::move(created.error()));
                auto& outPacket = **created;
                outPacket.set_compression_mode(inPacket->compression_mode());
                auto rewind = buffer.seek(0);
                if (!rewind)
                    return std::unexpected(std::move(rewind.error()));
                // This read is observational; a non-bijective read is not a rejection.
                (void)outPacket.read(buffer);
            }
        }

        if (outgoingPipe->queue.empty())
            outgoingPipe->queue = std::move(packets);
        else
            outgoingPipe->queue.append_range(std::move(packets));
        outgoingPipe->ready.notify_all();
    }
    return {};
}

std::expected<List<std::shared_ptr<Packet>>, StarException> LocalPacketSocket::receive_packets() {
    // One snapshot: the mutex and the queue must belong to the same pipe, and the
    // pipe can be closed by another thread between two loads.
    auto incomingPipe = std::atomic_load(&incomingPipe_);
    if (!incomingPipe)
        return List<std::shared_ptr<Packet>>{};

    std::lock_guard locker(incomingPipe->mutex);
    return std::exchange(incomingPipe->queue, {});
}

bool LocalPacketSocket::sent_packets_pending() const {
    return false;
}

std::expected<bool, StarException> LocalPacketSocket::write_data() {
    return false;
}

std::expected<bool, StarException> LocalPacketSocket::read_data() {
    return false;
}

std::expected<void, StarException>
LocalPacketSocket::wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) {
    if (writable)
        return {};
    auto incomingPipe = std::atomic_load(&incomingPipe_);
    if (!incomingPipe)
        return {};
    std::unique_lock locker(incomingPipe->mutex);
    incomingPipe->ready.wait_until(locker, deadline, [&] {
        return !incomingPipe->queue.empty() || !incomingPipe->open || !incomingPipe->peerOpen;
    });
    return {};
}

LocalPacketSocket::LocalPacketSocket(ConstructionKey, std::shared_ptr<Pipe> incomingPipe,
                                     std::weak_ptr<Pipe> outgoingPipe)
    : incomingPipe_(std::move(incomingPipe)),
      outgoingPipe_(std::move(outgoingPipe)) {}

bool TcpPacketSocket::supports_prepared_send() const noexcept {
    return true;
}

std::expected<PreparedPacketBatch, StarException>
TcpPacketSocket::prepare_packets(PacketList packets) {
    performance::Span span(performance::Metric::Encode);
    bool streaming = compression_stream_enabled();
    auto grouping = streaming ? PacketGrouping::Single : PacketGrouping::TypeAndCompression;
    return prepare_packet_batch(std::move(packets), grouping, streaming, net_rules(),
                                TCP_HEADER_CAPACITY, world_start_send_enabled());
}

std::expected<void, StarException> TcpPacketSocket::send_prepared(PreparedPacketBatch const& batch,
                                                                  bool encodeStreamNow) {
    performance::Span span(performance::Metric::Compress);
    if (batch.groups.empty())
        return {};
    auto& plain = outputBuffer_.bytes;
    auto firstPlain = plain.size();
    auto firstCompressed = compressedOutputBuffer_.bytes.size();
    auto rollback = make_scope_exit([&] {
        plain.resize(firstPlain);
        compressedOutputBuffer_.bytes.resize(firstCompressed);
    });
    bool streaming = batch.streamCompression;
    HashMap<PacketType, std::size_t> sizes;
    for (auto const& group : batch.active_groups()) {
        auto payload = select_wire_payload(group.bytes(), group.compressionMode, codecScratch);
        if (!payload)
            return std::unexpected(std::move(payload.error()));

        std::array<char, TCP_HEADER_CAPACITY> header;
        header.front() = static_cast<char>(std::to_underlying(group.type));
        auto size = static_cast<std::int64_t>(payload->bytes.size());
        auto headerSize =
            1 + write_vlq_i(payload->compressed ? -size : size, std::span(header).subspan<1>());
        plain.reserve(plain.size() + headerSize + payload->bytes.size());
        plain.append(std::span(header).first(headerSize));
        plain.append(payload->bytes);
        auto type = group.type == PreparedPacketBatch::WORLD_FRAGMENT ? PacketType::WorldStart
                                                                      : group.type;
        sizes[type] += payload->bytes.size();
    }
    if (encodeStreamNow) {
        if (auto prepared = prepare_write_(); !prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    outgoingStats_.mix(sizes, !streaming);
    rollback.release();
    return {};
}

std::size_t TcpPacketSocket::pending_send_bytes() const {
    return outputBuffer_.span().size() + compressedOutputBuffer_.span().size();
}

std::expected<std::unique_ptr<TcpPacketSocket>, StarException>
TcpPacketSocket::open(Logger& logger, std::unique_ptr<TcpSocket> socket) {
    auto noDelay = socket->set_no_delay(true);
    if (!noDelay)
        return std::unexpected(std::move(noDelay.error()));
    auto nonBlocking = socket->set_non_blocking(true);
    if (!nonBlocking)
        return std::unexpected(std::move(nonBlocking.error()));
    auto result = std::make_unique<TcpPacketSocket>(ConstructionKey{}, logger, std::move(socket));
    auto initialized = result->initialize_compression();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return result;
}

bool TcpPacketSocket::is_open() const {
    return socket_->is_active();
}

void TcpPacketSocket::close() {
    socket_->close();
}

std::expected<void, StarException> TcpPacketSocket::send_packets(PacketList packets) {
    if (packets.empty())
        return {};
    auto batch = prepare_packets(std::move(packets));
    if (!batch)
        return std::unexpected(std::move(batch.error()));
    return send_prepared(*batch, false);
}

std::expected<void, StarException> CompressedPacketSocket::check_world_frame(PacketType type) {
    if (type != PreparedPacketBatch::WORLD_FRAGMENT)
        return std::unexpected(IOException("Interrupted WorldStart transfer"));
    if (!worldStartReceive_)
        return std::unexpected(IOException("Unnegotiated WorldStart fragment"));
    // Even a stalled first frame is timed, starting with the type byte. Later
    // fragments cannot extend the deadline.
    if (!incomingWorld_)
        incomingWorld_.emplace();
    return {};
}

std::expected<void, StarException>
CompressedPacketSocket::receive_world_fragment(std::span<char const> payload, PacketList& packets) {
    if (world_start_expired())
        return std::unexpected(IOException("WorldStart transfer timed out"));
    if (payload.size() <= WORLD_FRAGMENT_HEADER)
        return std::unexpected(IOException("Truncated WorldStart fragment"));
    DataStreamReader header(payload.first(WORLD_FRAGMENT_HEADER));
    auto total = header.read<std::uint32_t>();
    auto offset = header.read<std::uint32_t>();
    auto& transfer = *incomingWorld_;
    if (!total || !offset || *total <= PreparedPacketBatch::WORLD_CHUNK_BYTES ||
        *total > PreparedPacketBatch::WORLD_TRANSFER_LIMIT ||
        (transfer.total && transfer.total != *total) || *offset != transfer.bytes.size() ||
        *offset >= *total)
        return std::unexpected(IOException("Invalid WorldStart fragment total or offset"));
    auto chunk = payload.subspan(WORLD_FRAGMENT_HEADER);
    if (chunk.size() != std::min(PreparedPacketBatch::WORLD_CHUNK_BYTES,
                                 std::size_t(*total - *offset)))
        return std::unexpected(IOException("Invalid WorldStart fragment length"));

    // Grow only with validated bytes, never from the peer's advertised total.
    transfer.total = *total;
    transfer.bytes.append(chunk);
    if (transfer.bytes.size() != *total)
        return {};

    DataStreamReader stream(transfer.bytes.span());
    stream.set_stream_compatibility_version(net_rules());
    auto world = std::make_shared<WorldStartPacket>();
    world->set_compression_mode(PacketCompressionMode::Disabled);
    if (auto read = world->read(stream); !read)
        return std::unexpected(IOException::format("Invalid WorldStart transfer: {}",
                                                  read.error().what()));
    auto ended = stream.at_end();
    if (!ended || !*ended)
        return std::unexpected(IOException("Trailing data in WorldStart transfer"));
    incomingWorld_.reset();
    packets.push_back(std::move(world));
    return {};
}

std::expected<List<std::shared_ptr<Packet>>, StarException> TcpPacketSocket::receive_packets() {
    constexpr std::size_t PACKET_BATCH_LIMIT = 131072;
    List<std::shared_ptr<Packet>> packets;
    auto parse = [&]() -> std::expected<void, StarException> {
        if (world_start_expired())
            return std::unexpected(IOException("WorldStart transfer timed out"));
        DataStreamReader ds{std::span<char const>(inputBuffer_)};
        std::size_t trimPosition = 0;
        while (true) {
            auto atEnd = ds.at_end();
            if (!atEnd)
                return std::unexpected(std::move(atEnd.error()));
            if (*atEnd)
                break;
            auto type = ds.read<PacketType>();
            if (!type) {
                if (type.error().is<EofException>())
                    break;  // Keep the incomplete header for the next network read.
                return std::unexpected(std::move(type.error()));
            }
            bool fragment = *type == PreparedPacketBatch::WORLD_FRAGMENT;
            if (fragment || incomingWorld_) {
                if (auto checked = check_world_frame(*type); !checked)
                    return checked;
            }
            auto length = ds.read_vlq_i();
            if (!length) {
                if (length.error().is<EofException>())
                    break;
                return std::unexpected(std::move(length.error()));
            }
            bool packetCompressed = *length < 0;
            // Avoid negating INT64_MIN while rejecting oversized frames normally.
            std::uint64_t packetSize = packetCompressed
                                           ? static_cast<std::uint64_t>(-(*length + 1)) + 1
                                           : static_cast<std::uint64_t>(*length);
            if (fragment && packetSize > WORLD_FRAGMENT_LIMIT)
                return std::unexpected(IOException("WorldStart fragment exceeds size limit"));
            if (packetSize > PACKET_SIZE_LIMIT) {
                auto name = packet_type_name(*type);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                return std::unexpected(
                    IOException::format("{} bytes large {} exceeds max size!", packetSize, *name));
            }
            auto remaining = ds.remaining();
            if (!remaining)
                return std::unexpected(std::move(remaining.error()));
            if (packetSize > *remaining)
                break;
            incomingStats_.mix(fragment ? PacketType::WorldStart : *type, packetSize,
                               !compression_stream_enabled());
            auto position = ds.pos();
            if (!position)
                return std::unexpected(std::move(position.error()));
            DataStreamReader packetStream(ds.span().subspan(*position, packetSize));
            packetStream.set_stream_compatibility_version(net_rules());
            if (packetCompressed) {
                auto decoded = decompress(packetStream.span(), codecScratch,
                                          fragment ? WORLD_FRAGMENT_LIMIT : PACKET_SIZE_LIMIT);
                if (!decoded)
                    return std::unexpected(std::move(decoded.error()));
                packetStream.reset(codecScratch.span());
            }
            auto advanced = ds.seek(packetSize, IOSeek::Relative);
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
            position = ds.pos();
            if (!position)
                return std::unexpected(std::move(position.error()));
            trimPosition = *position;
            if (fragment) {
                if (auto received = receive_world_fragment(packetStream.span(), packets); !received)
                    return received;
                continue;
            }
            std::size_t count = 0;
            do {
                if (++count > PACKET_BATCH_LIMIT) {
                    auto name = packet_type_name(*type);
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    return std::unexpected(
                        IOException::format("Packet batch limit {} reached while reading {}s!",
                                            PACKET_BATCH_LIMIT, *name));
                }
                auto created = create_packet(*type);
                if (!created)
                    return std::unexpected(std::move(created.error()));
                auto packet = std::move(*created);
                packet->set_compression_mode(packetCompressed ? PacketCompressionMode::Enabled
                                                              : PacketCompressionMode::Disabled);
                auto read = packet->read(packetStream);
                if (!read)
                    return std::unexpected(std::move(read.error()));
                packets.push_back(std::move(packet));
                auto ended = packetStream.at_end();
                if (!ended)
                    return std::unexpected(std::move(ended.error()));
                if (*ended)
                    break;
            } while (true);
        }
        if (trimPosition)
            inputBuffer_.remove_prefix(trimPosition);
        return {};
    };
    auto parsed = parse();
    if (!parsed || (incomingWorld_ && !is_open()))
        incomingWorld_.reset();
    if (!parsed) {
        if (!parsed.error().is<IOException>())
            return std::unexpected(std::move(parsed.error()));
        inputBuffer_.clear();
        socket_->shutdown();
        auto logged =
            logger_.warn_exception("I/O error in TcpPacketSocket::receive_packets, closing",
                                   ExceptionDiagnostic(parsed.error()));
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return packets;
}

bool TcpPacketSocket::sent_packets_pending() const {
    return pending_send_bytes() != 0;
}

std::expected<bool, StarException> TcpPacketSocket::write_data() {
    return write_data_bounded(std::numeric_limits<std::size_t>::max());
}

std::expected<bool, StarException> TcpPacketSocket::write_data_bounded(std::size_t byteBudget) {
    return write_data_([](TcpSocket& socket,
                          std::span<char const> bytes) { return socket.send(bytes); },
                       byteBudget);
}

std::expected<void, StarException> TcpPacketSocket::prepare_write_() {
    auto plain = outputBuffer_.span();
    if (compression_stream_enabled() && !plain.empty()) {
        auto compressed = compressionStream->compress(plain, compressedOutputBuffer_.bytes);
        if (!compressed)
            return std::unexpected(std::move(compressed.error()));
        outputBuffer_.consume(plain.size());
    }
    return {};
}

std::expected<bool, StarException>
TcpPacketSocket::finish_write_(std::size_t compressedConsumed, std::size_t plainConsumed,
                               std::expected<void, StarException> written) {
    // Commit successful sends even when a later send stops or fails.
    if (compressedConsumed)
        compressedOutputBuffer_.consume(compressedConsumed);
    if (plainConsumed)
        outputBuffer_.consume(plainConsumed);
    if (!written) {
        if (written.error().is<SocketClosedException>()) {
            auto logged = logger_.debug("TcpPacketSocket socket closed: {}",
                                        Star::output_exception(written.error(), false));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        } else if (written.error().is<IOException>()) {
            socket_->shutdown();
            auto logged = logger_.warn_exception("I/O error in TcpPacketSocket::write_data",
                                                 ExceptionDiagnostic(written.error()));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        } else {
            return std::unexpected(std::move(written.error()));
        }
    }
    return compressedConsumed != 0 || plainConsumed != 0;
}

std::expected<bool, StarException> TcpPacketSocket::read_data() {
    // Drain codec-owned output and saved compressed input even after peer EOF.
    // A local close is terminal for reads, not for already buffered packets.
    if (!socket_->is_open())
        return false;
    bool dataReceived = false;
    auto read = [&]() -> std::expected<void, StarException> {
        if (world_start_expired()) {
            incomingWorld_.reset();
            inputBuffer_.clear();
            return std::unexpected(IOException("WorldStart transfer timed out"));
        }
        std::array<char, 1024> readBuffer;
        for (;;) {
            if (inputBuffer_.size() == INPUT_BUFFER_LIMIT)
                break;  // receive_packets() must drain complete frames before more input.
            if (decompressionPending_ || !compressedInput_.empty()) {
                auto committed = inputBuffer_.size();
                auto chunkSize = std::min(std::size_t(32768), INPUT_BUFFER_LIMIT - committed);
                inputBuffer_.reserve(committed + chunkSize);
                auto decoded =
                    decompressionStream->decompress(compressedInput_.span(),
                                                    inputBuffer_.spare_capacity().first(chunkSize));
                if (!decoded)
                    return std::unexpected(std::move(decoded.error()));
                inputBuffer_.resize(committed + decoded->produced);
                compressedInput_.remove_prefix(decoded->consumed);
                decompressionPending_ = decoded->produced == chunkSize;
                dataReceived |= decoded->produced != 0;
                if (!decoded->consumed && !decoded->produced && !compressedInput_.empty())
                    return std::unexpected(
                        IOException("ZSTD network decompression made no progress"));
                continue;
            }
            auto amount = socket_->receive(
                std::span(readBuffer)
                    .first(std::min(readBuffer.size(), INPUT_BUFFER_LIMIT - inputBuffer_.size())));
            if (!amount)
                return std::unexpected(std::move(amount.error()));
            if (!*amount)
                break;
            dataReceived = true;
            if (compression_stream_enabled()) {
                incomingStats_.mix(*amount);
                compressedInput_.append(std::span<char const>(readBuffer).first(*amount));
            } else {
                inputBuffer_.append(std::span<char const>(readBuffer).first(*amount));
            }
        }
        return {};
    };
    auto received = read();
    if (!received) {
        if (received.error().is<SocketClosedException>()) {
            auto logged = logger_.debug("TcpPacketSocket socket closed: {}",
                                        Star::output_exception(received.error(), false));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        } else if (received.error().is<IOException>()) {
            socket_->shutdown();
            auto logged = logger_.warn_exception("I/O error in TcpPacketSocket::read_data",
                                                 ExceptionDiagnostic(received.error()));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        } else {
            return std::unexpected(std::move(received.error()));
        }
    }
    return dataReceived;
}

std::expected<void, StarException>
TcpPacketSocket::wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) {
    return socket_->wait_for_data(writable, deadline);
}

std::optional<PacketStats> TcpPacketSocket::incoming_stats() const {
    return incomingStats_.stats();
}

std::optional<PacketStats> TcpPacketSocket::outgoing_stats() const {
    return outgoingStats_.stats();
}

TcpPacketSocket::TcpPacketSocket(ConstructionKey, Logger& logger, std::unique_ptr<TcpSocket> socket)
    : logger_(logger),
      socket_(std::move(socket)) {}

std::expected<std::unique_ptr<P2PPacketSocket>, StarException>
P2PPacketSocket::open(Logger& logger, std::unique_ptr<P2PSocket> socket) {
    auto result = std::make_unique<P2PPacketSocket>(ConstructionKey{}, logger, std::move(socket));
    auto initialized = result->initialize_compression();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return result;
}

bool P2PPacketSocket::is_open() const {
    return socket_ && socket_->is_open();
}

void P2PPacketSocket::close() {
    {
        std::lock_guard locker(waitMutex_);
        closed_ = true;
    }
    waitCondition_.notify_all();
    socket_.reset();
}

bool P2PPacketSocket::supports_prepared_send() const noexcept {
    return true;
}

std::expected<PreparedPacketBatch, StarException>
P2PPacketSocket::prepare_packets(PacketList packets) {
    performance::Span span(performance::Metric::Encode);
    bool streaming = compression_stream_enabled();
    auto grouping = streaming ? PacketGrouping::Type : PacketGrouping::TypeAndCompression;
    return prepare_packet_batch(std::move(packets), grouping, streaming, net_rules(),
                                P2P_HEADER_SIZE, world_start_send_enabled());
}

std::expected<void, StarException> P2PPacketSocket::send_prepared(PreparedPacketBatch const& batch,
                                                                  bool) {
    performance::Span span(performance::Metric::Compress);
    if (batch.groups.empty())
        return {};
    auto first = outputMessages_.size();
    auto firstBytes = outputMessageBytes_;
    auto rollback = make_scope_exit([&] {
        outputMessages_.resize(first);
        outputMessageBytes_ = firstBytes;
    });
    bool streaming = batch.streamCompression;
    HashMap<PacketType, std::size_t> sizes;
    for (auto const& group : batch.active_groups()) {
        auto payload = select_wire_payload(group.bytes(), group.compressionMode, codecScratch);
        if (!payload)
            return std::unexpected(std::move(payload.error()));

        std::array<char, P2P_HEADER_SIZE> header{static_cast<char>(std::to_underlying(group.type)),
                                                 static_cast<char>(payload->compressed)};
        auto& message = outputMessages_.emplace_back();
        message.reserve(header.size() + payload->bytes.size());
        message.append(header);
        message.append(payload->bytes);
        outputMessageBytes_ += message.size();
        auto type = group.type == PreparedPacketBatch::WORLD_FRAGMENT ? PacketType::WorldStart
                                                                      : group.type;
        sizes[type] += payload->bytes.size();
    }
    if (streaming) {
        for (auto& message : outputMessages_ | std::views::drop(first)) {
            codecScratch.clear();
            auto compressed = compressionStream->compress(message.span(), codecScratch);
            if (!compressed)
                return std::unexpected(std::move(compressed.error()));
            outputMessageBytes_ -= message.size();
            std::swap(message, codecScratch);
            outputMessageBytes_ += message.size();
        }
    }
    outgoingStats_.mix(sizes, !streaming);
    rollback.release();
    return {};
}

std::size_t P2PPacketSocket::pending_send_bytes() const {
    return outputMessageBytes_;
}

std::expected<void, StarException> P2PPacketSocket::send_packets(PacketList packets) {
    if (packets.empty())
        return {};
    auto batch = prepare_packets(std::move(packets));
    if (!batch)
        return std::unexpected(std::move(batch.error()));
    return send_prepared(*batch, false);
}

std::expected<List<std::shared_ptr<Packet>>, StarException> P2PPacketSocket::receive_packets() {
    List<std::shared_ptr<Packet>> packets;
    auto parse = [&]() -> std::expected<void, StarException> {
        if (world_start_expired())
            return std::unexpected(IOException("WorldStart transfer timed out"));
        for (auto& inputMessage : std::exchange(inputMessages_, {})) {
            DataStreamBuffer ds(std::move(inputMessage));
            auto type = ds.read<PacketType>();
            if (!type)
                return std::unexpected(std::move(type.error()));
            bool fragment = *type == PreparedPacketBatch::WORLD_FRAGMENT;
            if (fragment || incomingWorld_) {
                if (auto checked = check_world_frame(*type); !checked)
                    return checked;
            }
            auto compressed = ds.read<std::uint8_t>();
            if (!compressed)
                return std::unexpected(std::move(compressed.error()));
            if (fragment && *compressed > 1)
                return std::unexpected(IOException("Invalid WorldStart fragment compression flag"));
            auto position = ds.pos();
            if (!position)
                return std::unexpected(std::move(position.error()));
            std::size_t packetSize = ds.size() - *position;
            auto limit = fragment ? WORLD_FRAGMENT_LIMIT : PACKET_SIZE_LIMIT;
            if (packetSize > limit)
                return std::unexpected(IOException("P2P packet exceeds size limit"));
            auto packetBytes = ds.span().subspan(*position);
            if (*compressed) {
                auto decoded = decompress(packetBytes, codecScratch, limit);
                if (!decoded)
                    return std::unexpected(std::move(decoded.error()));
                packetBytes = codecScratch.span();
            }
            incomingStats_.mix(fragment ? PacketType::WorldStart : *type, packetSize,
                               !compression_stream_enabled());
            if (fragment) {
                if (auto received = receive_world_fragment(packetBytes, packets); !received)
                    return received;
                continue;
            }
            DataStreamReader packetStream{packetBytes};
            packetStream.set_stream_compatibility_version(net_rules());
            do {
                auto created = create_packet(*type);
                if (!created)
                    return std::unexpected(std::move(created.error()));
                auto packet = std::move(*created);
                packet->set_compression_mode(*compressed ? PacketCompressionMode::Enabled
                                                         : PacketCompressionMode::Disabled);
                auto read = packet->read(packetStream);
                if (!read)
                    return std::unexpected(std::move(read.error()));
                packets.push_back(std::move(packet));
                auto ended = packetStream.at_end();
                if (!ended)
                    return std::unexpected(std::move(ended.error()));
                if (*ended)
                    break;
            } while (true);
        }
        return {};
    };
    auto parsed = parse();
    if (!parsed || (incomingWorld_ && !is_open()))
        incomingWorld_.reset();
    if (!parsed) {
        if (!parsed.error().is<IOException>())
            return std::unexpected(std::move(parsed.error()));
        inputMessages_.clear();
        socket_.reset();
        auto logged =
            logger_.warn_exception("I/O error in P2PPacketSocket::receive_packets, closing",
                                   ExceptionDiagnostic(parsed.error()));
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return packets;
}

bool P2PPacketSocket::sent_packets_pending() const {
    return !outputMessages_.empty();
}

std::expected<bool, StarException> P2PPacketSocket::write_data() {
    return write_data_bounded(std::numeric_limits<std::size_t>::max());
}

std::expected<bool, StarException> P2PPacketSocket::write_data_bounded(std::size_t byteBudget) {
    bool workDone = false;
    while (byteBudget && socket_ && !outputMessages_.empty()) {
        auto front = outputMessages_.first();
        if (!front)
            return std::unexpected(std::move(front.error()));
        auto size = front->get().size();
        if (workDone && size > byteBudget)
            break;
        auto sent = socket_->send_message(front->get());
        if (!sent) {
            socket_.reset();
            auto logged =
                logger_.warn_exception("Exception in P2PPacketSocket::write_data, closing",
                                       ExceptionDiagnostic(sent.error()));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            break;
        }
        if (!*sent)
            break;
        outgoingStats_.mix(size);
        outputMessageBytes_ -= size;
        byteBudget -= std::min(size, byteBudget);
        auto removed = outputMessages_.pop_front_checked();
        if (!removed)
            return std::unexpected(std::move(removed.error()));
        workDone = true;
    }
    return workDone;
}

std::expected<bool, StarException> P2PPacketSocket::read_data() {
    bool workDone = false;
    auto receive = [&]() -> std::expected<void, StarException> {
        if (world_start_expired()) {
            incomingWorld_.reset();
            inputMessages_.clear();
            return std::unexpected(IOException("WorldStart transfer timed out"));
        }
        while (socket_) {
            // Validate each fragment before draining more datagrams. Do not
            // build a second, unbounded queue of decompressed transfer bytes.
            if (!inputMessages_.empty()) {
                auto const& frame = inputMessages_.back();
                bool fragment = !frame.empty() &&
                                static_cast<PacketType>(frame[0]) == PreparedPacketBatch::WORLD_FRAGMENT;
                if (incomingWorld_ || fragment)
                    break;
            }
            auto message = socket_->receive_message();
            if (!message)
                return std::unexpected(std::move(message.error()));
            if (!*message)
                break;
            incomingStats_.mix((**message).size());
            if (compression_stream_enabled()) {
                auto limit = incomingWorld_ ? WORLD_FRAGMENT_LIMIT : PACKET_SIZE_LIMIT;
                auto decompressed =
                    decompressionStream->decompress(**message, limit + P2P_HEADER_SIZE);
                if (!decompressed)
                    return std::unexpected(std::move(decompressed.error()));
                inputMessages_.push_back(std::move(*decompressed));
            } else {
                inputMessages_.push_back(std::move(**message));
            }
            workDone = true;
        }
        return {};
    };
    auto received = receive();
    if (!received) {
        socket_.reset();
        auto logged = logger_.warn_exception("Exception in P2PPacketSocket::read_data, closing",
                                             ExceptionDiagnostic(received.error()));
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return workDone;
}

std::expected<void, StarException>
P2PPacketSocket::wait_for_data(bool, std::chrono::steady_clock::time_point deadline) {
    // Steam/Discord expose no socket readiness event here. Retry their actual
    // sendMessage/receiveMessage operations at most 1 ms later, interruptible by
    // local close; this is a bounded polling fallback, not a network notification.
    std::unique_lock locker(waitMutex_);
    waitCondition_.wait_until(locker,
                              std::min(deadline, std::chrono::steady_clock::now() +
                                                     std::chrono::milliseconds(1)),
                              [&] { return closed_; });
    return {};
}

std::optional<PacketStats> P2PPacketSocket::incoming_stats() const {
    return incomingStats_.stats();
}

std::optional<PacketStats> P2PPacketSocket::outgoing_stats() const {
    return outgoingStats_.stats();
}

P2PPacketSocket::P2PPacketSocket(ConstructionKey, Logger& logger, std::unique_ptr<P2PSocket> socket)
    : logger_(logger),
      socket_(std::move(socket)) {}

}  // namespace Star
