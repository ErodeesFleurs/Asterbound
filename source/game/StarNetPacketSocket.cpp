import std;
import star.performance;
import star.thread;
import star.string;
import star.json;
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

std::expected<bool, StarException> PreparedPacketBatch::send_next(PacketSocket& socket) {
    bool entry = transfer && transfer->next == transfer->first;
    if (entry && groups[transfer->first].bytes().empty()) {
        auto frame = transfer->produce();
        if (!frame)
            return std::unexpected(std::move(frame.error()));
        groups[transfer->first].payload = std::move(frame->first);
        if (frame->second)
            transfer->produce = {};
    }
    if (auto sent = socket.send_prepared(*this, true); !sent)
        return std::unexpected(std::move(sent.error()));
    if (!transfer) {
        reservedBytes = 0;
        transferBytes = 0;
        return true;
    }

    auto& group = groups[transfer->next];
    if (entry) {
        // A legacy frame can contain several creates. Only one has credit,
        // but committing the frame retires the whole group's reservation.
        bool create = group.type == PacketType::EntityCreate ||
                      group.type == PacketType::ClientSubWorldPackets;
        auto retired = create ? reservation(group) : transferBytes;
        group.payload = ByteArray{};
        if (transfer->produce) {
            if (group.type == PacketType::WorldStart)
                group.type = PacketType::UpdateWorldProperties;
            return false;
        }
        reservedBytes -= retired;
        transferBytes = 0;
    } else {
        reservedBytes -= reservation(group);
        group.payload = ByteArray{};
    }
    return ++transfer->next == groups.size();
}

std::size_t PreparedPacketBatch::reservation(Group const& group, std::size_t minimum) const {
    auto size = std::max(group.bytes().size(), minimum);
    auto bytes = headerCapacity + size;
    if (streamCompression || group.compressionMode != PacketCompressionMode::Disabled)
        bytes += size / 64 + 256;
    return bytes;
}

namespace {
constexpr auto PACKET_SIZE_LIMIT = PreparedPacketBatch::PACKET_SIZE_LIMIT;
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
        if (auto written = (*next++)->write(payload); !written)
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

// Keep the common single-type batch (including each world transfer frame)
// inline. Publish once, only after the whole send has succeeded.
class BatchSizes {
    PacketType first_;
    std::size_t bytes_ = 0;
    std::optional<HashMap<PacketType, std::size_t>> mixed_;

    static PacketType stat_type_(PacketType type) {
        return type == PreparedPacketBatch::WORLD_FRAGMENT ? PacketType::WorldStart : type;
    }
public:
    explicit BatchSizes(PacketType first) : first_(stat_type_(first)) {}

    void add(PacketType type, std::size_t bytes) {
        type = stat_type_(type);
        if (!mixed_) {
            if (type == first_) {
                bytes_ += bytes;
                return;
            }
            mixed_.emplace()[first_] = bytes_;
        }
        (*mixed_)[type] += bytes;
    }

    void publish(PacketStatCollector& stats, bool addToTotal) const {
        if (mixed_)
            stats.mix(*mixed_, addToTotal);
        else
            stats.mix(first_, bytes_, addToTotal);
    }
};

struct WirePayload {
    std::span<char const> bytes;
    bool compressed;
};

std::expected<WirePayload, StarException>
select_wire_payload(std::span<char const> payload, PacketCompressionMode mode, ByteArray& scratch) {
    bool required = mode == PacketCompressionMode::Enabled;
    if (required || (mode == PacketCompressionMode::Automatic && payload.size() > 64)) {
        if (auto compressed = compress(payload, scratch); !compressed)
            return std::unexpected(std::move(compressed.error()));
        if (!scratch.empty() && (required || scratch.size() < payload.size()))
            return WirePayload{scratch.span(), true};
    }
    return WirePayload{payload, false};
}

// Suspend the normal, versioned writer at a full frame. A single slot
// rendezvous lets even a single write of a huge string span many turns.
// The writer never touches the socket, world or connection locks.
class WorldWriter {
    using Batch = PreparedPacketBatch;
    using Frame = Batch::Transfer::Frame;
    static constexpr auto HEADER = Batch::WORLD_HEADER_BYTES;
    static constexpr auto SIZE = HEADER + Batch::WORLD_CHUNK_BYTES;

    std::binary_semaphore request_{0};
    std::binary_semaphore ready_{0};
    bool stopped_ = false;
    std::expected<Frame, StarException> result_;
    // Destroy first: joins before either semaphore or the result goes away.
    ThreadFunction<void> worker_;

    std::expected<void, StarException> encode_(Packet const& packet, NetCompatibilityRules rules) {
        std::uint64_t offset = 0;
        ByteArray frame;
        auto begin = [&] {
            frame.reserve(SIZE);
            frame.resize(HEADER);
            auto network = offset;
            if constexpr (std::endian::native == std::endian::little)
                network = std::byteswap(network);
            std::memcpy(frame.span().data(), &network, sizeof(network));
            frame[HEADER - 1] = 0;
        };
        begin();
        DataStreamFunctions stream({},
                                   [&](std::span<char const> bytes)
                                       -> std::expected<std::size_t, StarException> {
                                       auto size = bytes.size();
                                       while (!bytes.empty()) {
                                           // Wait for the following byte so an exact multiple ends
                                           // with a full final frame, not an empty terminator.
                                           if (frame.size() == SIZE) {
                                               result_ = Frame{std::move(frame), false};
                                               ready_.release();
                                               request_.acquire();
                                               if (stopped_)
                                                   return std::unexpected(StarPacketException(
                                                       "World entry cancelled"));
                                               offset += Batch::WORLD_CHUNK_BYTES;
                                               begin();
                                           }
                                           auto n = std::min(bytes.size(), SIZE - frame.size());
                                           frame.append(bytes.first(n));
                                           bytes = bytes.subspan(n);
                                       }
                                       return size;
                                   });
        stream.set_stream_compatibility_version(rules);
        auto written = packet.write(stream);
        if (!written) {
            if (stopped_)
                return {};
            result_ = std::unexpected(std::move(written.error()));
        } else {
            frame[HEADER - 1] = 1;
            result_ = Frame{std::move(frame), true};
        }
        ready_.release();
        return {};
    }
public:
    ~WorldWriter() {
        stopped_ = true;
        request_.release();
    }

    std::expected<Frame, StarException> pull(std::shared_ptr<Packet const> const& packet,
                                             NetCompatibilityRules rules) {
        if (!worker_) {
            auto started = Thread::invoke("WorldStart writer", [this, packet, rules] {
                return encode_(*packet, rules);
            });
            if (!started)
                return std::unexpected(std::move(started.error()));
            worker_ = std::move(*started);
        } else {
            request_.release();
        }
        ready_.acquire();
        return std::move(result_);
    }
};

// Ordinary worlds keep the normal packet type without starting a worker.
// Stop the probe on the first crossing, including a very large single write.
std::expected<ByteArray, StarException> small_world(Packet const& packet,
                                                    NetCompatibilityRules rules) {
    ByteArray data;
    bool large = false;
    DataStreamFunctions
        stream({}, [&](std::span<char const> bytes) -> std::expected<std::size_t, StarException> {
            if (bytes.size() > PreparedPacketBatch::WORLD_CHUNK_BYTES - data.size()) {
                large = true;
                return std::unexpected(StarPacketException("World entry needs streaming"));
            }
            data.append(bytes);
            return bytes.size();
        });
    stream.set_stream_compatibility_version(rules);
    auto written = packet.write(stream);
    if (large)
        return ByteArray{};
    if (!written)
        return std::unexpected(std::move(written.error()));
    return data;
}

std::expected<PreparedPacketBatch, StarException>
prepare_packet_batch(PacketList packets, PacketGrouping grouping, bool streaming,
                     NetCompatibilityRules rules, std::size_t headerCapacity, bool fragments) {
    PreparedPacketBatch batch;
    batch.streamCompression = streaming;
    batch.headerCapacity = headerCapacity;
    if (grouping == PacketGrouping::Single)
        batch.groups.reserve(packets.size());
    auto next = packets.cbegin();
    auto end = packets.cend();
    while (next != end) {
        if ((*next)->type() == PacketType::WorldStart) {
            auto start = as_ref<WorldStartPacket>(**next);
            if (!start)
                return std::unexpected(StarPacketException("Invalid WorldStart packet"));
            using Batch = PreparedPacketBatch;
            auto mode = streaming ? PacketCompressionMode::Disabled : (*next)->compression_mode();
            auto index = batch.groups.size();
            auto& group = batch.groups.emplace_back(PacketType::WorldStart, mode, ByteArray{});
            std::size_t window = 0;
            if (fragments) {
                auto small = small_world(**next, rules);
                if (!small)
                    return std::unexpected(std::move(small.error()));
                group.payload = std::move(*small);
                if (group.bytes().empty()) {
                    if (batch.transfer)
                        return std::unexpected(Batch::EntryError("Overlapping world entries"));
                    group.type = Batch::WORLD_FRAGMENT;
                    window = Batch::WORLD_CHUNK_BYTES + Batch::WORLD_HEADER_BYTES;
                    // External aliases may edit or reuse the packet after
                    // admission. Json roots are immutable and shared.
                    std::shared_ptr<Packet const> frozen;
                    if (next->use_count() == 1)
                        frozen = *next;
                    else
                        frozen = std::make_shared<WorldStartPacket>(start->get());
                    batch.transfer = std::make_shared<Batch::Transfer>(index);
                    batch.transfer->produce = [packet = std::move(frozen), rules,
                                               writer = std::make_shared<WorldWriter>()] {
                        return writer->pull(packet, rules);
                    };
                }
            } else {
                auto plan =
                    start->get().legacy_entry(rules, Batch::WORLD_CHUNK_BYTES, PACKET_SIZE_LIMIT);
                if (!plan)
                    return std::unexpected(
                        Batch::EntryError::format("WorldStart: {}", plan.error().what()));
                group.payload = std::move(plan->first);
                if (plan->next || group.bytes().size() > Batch::WORLD_CHUNK_BYTES) {
                    if (batch.transfer)
                        return std::unexpected(Batch::EntryError("Overlapping world entries"));
                    window = plan->largestUpdate;
                    batch.transfer = std::make_shared<Batch::Transfer>(index);
                    batch.transfer->produce = std::move(plan->next);
                }
            }
            // Incompressible data must never expand beyond the frame cap.
            if (group.compressionMode == PacketCompressionMode::Enabled)
                group.compressionMode = PacketCompressionMode::Automatic;
            auto bytes = batch.reservation(group, window);
            batch.reservedBytes += bytes;
            if (!batch.transferBytes || (batch.transfer && batch.transfer->first == index))
                batch.transferBytes = bytes;
            ++next;
            continue;
        }
        auto first = next;
        auto group = encode_packet_group(next, end, grouping, rules);
        if (!group)
            return std::unexpected(std::move(group.error()));
        auto bytes = batch.reservation(*group, 0);
        if (group->type == PacketType::EntityCreate ||
            group->type == PacketType::ClientSubWorldPackets) {
            if (group->bytes().size() > PACKET_SIZE_LIMIT)
                return std::unexpected(
                    PreparedPacketBatch::EntryError::
                        format("Entity or subworld frame exceeds {} bytes", PACKET_SIZE_LIMIT));
            if (group->compressionMode == PacketCompressionMode::Enabled)
                group->compressionMode = PacketCompressionMode::Automatic;
            // A run of small creates must not qualify as one large entity.
            // For nested/batched creates leave all framing and siblings charged.
            auto credit = std::size_t{};
            if (group->type == PacketType::EntityCreate && std::next(first) == next) {
                credit = bytes;
            } else {
                auto consider = [&](Packet const& packet) {
                    if (auto create = as_ref<EntityCreatePacket>(packet)) {
                        auto size =
                            create->get().storeData.size() + create->get().firstNetState.size();
                        credit = std::max(credit, size);
                    }
                };
                for (; first != next; ++first) {
                    if (auto sub = as_ref<ClientSubWorldPackets>(**first)) {
                        for (auto const& child : sub->get().packets)
                            consider(*child);
                    } else {
                        consider(**first);
                    }
                }
                if (streaming || group->compressionMode != PacketCompressionMode::Disabled)
                    credit += credit / 64;
            }
            if (credit > batch.largestCreateBytes) {
                batch.largestCreateBytes = credit;
                batch.largestCreateGroup = batch.groups.size();
            }
        }
        batch.reservedBytes += bytes;
        batch.groups.push_back(std::move(*group));
    }
    return batch;
}
}  // namespace

namespace {
// Json equality allows 1 == 1.0. A property cache must preserve the actual
// Lua number types, including in nested objects, and the sign of zero.
bool same_property(Json const& a, Json const& b) {
    if (a.type() != b.type())
        return false;
    switch (a.type()) {
        case Json::Type::Float:
            return std::bit_cast<std::uint64_t>(*a.as<double>()) ==
                   std::bit_cast<std::uint64_t>(*b.as<double>());
        case Json::Type::Array:
            {
                auto const& left = a.array_ref()->get();
                auto const& right = b.array_ref()->get();
                return std::addressof(left) == std::addressof(right) ||
                       std::ranges::equal(left, right, same_property);
            }
        case Json::Type::Object:
            {
                auto const& left = a.object_ref()->get();
                auto const& right = b.object_ref()->get();
                if (std::addressof(left) == std::addressof(right))
                    return true;
                if (left.size() != right.size())
                    return false;
                for (auto const& [key, value] : left) {
                    auto found = right.find(key);
                    if (found == right.end() || !same_property(value, found->second))
                        return false;
                }
                return true;
            }
        case Json::Type::String:
            {
                auto const& left = a.string_ref()->get();
                auto const& right = b.string_ref()->get();
                return std::addressof(left) == std::addressof(right) || left == right;
            }
        default:
            return a == b;
    }
}
}  // namespace

// Reliable FIFO transports make the preceding entry snapshot a shared
// baseline. Live property updates do not mutate either endpoint's copy.
struct CompressedPacketSocket::PropertyHistory {
    struct Entry {
        String world;
        Json properties;
        std::int64_t generation = 0;
    };
    std::array<Entry, 3> entries;
    std::int64_t serial = 0;

    auto lookup(String const& world) {
        return std::ranges::find(entries, world, &Entry::world);
    }

    void remember(String world, Json properties) {
        auto found = lookup(world);
        if (found == entries.end())
            found = std::prev(entries.end());
        std::move_backward(entries.begin(), found, std::next(found));
        entries.front() = {std::move(world), std::move(properties), ++serial};
    }

    Json encode(String const& world, Json const& properties) {
        auto found = lookup(world);
        Json changes = properties;
        JsonArray removed;
        std::int64_t base = 0;
        if (found != entries.end()) {
            base = found->generation;
            auto const& before = found->properties.object_ref()->get();
            auto const& after = properties.object_ref()->get();
            JsonObject updated;
            if (std::addressof(before) != std::addressof(after)) {
                for (auto const& [key, value] : after) {
                    auto old = before.find(key);
                    if (old == before.end() || !same_property(old->second, value))
                        updated.try_emplace(key, value);
                }
                for (auto const& [key, value] : before)
                    if (!after.contains(key))
                        removed.emplace_back(key);
            }
            changes = std::move(updated);
        }
        remember(world, properties);
        return JsonArray{world, base, std::move(changes), Json(std::move(removed))};
    }

    std::expected<void, StarException> decode(Json& properties) {
        auto const& fields = properties.array_ref()->get();
        if (fields.size() != 4 || !fields[0].is_type(Json::Type::String) ||
            !fields[1].is_type(Json::Type::Int) || !fields[2].is_type(Json::Type::Object) ||
            !fields[3].is_type(Json::Type::Array))
            return std::unexpected(IOException("Malformed world property delta"));
        auto const& world = fields[0].string_ref()->get();
        auto base = *fields[1].as<std::int64_t>();
        auto const& removed = fields[3].array_ref()->get();
        auto found = lookup(world);
        if (world.empty() || (base && (found == entries.end() || found->generation != base)) ||
            (!base && !removed.empty()))
            return std::unexpected(IOException("Invalid world property baseline"));
        Json restored = fields[2];
        if (base) {
            auto const& changes = fields[2].object_ref()->get();
            restored = found->properties;
            if (!changes.empty() || !removed.empty()) {
                auto merged = restored.as<JsonObject>();
                if (!merged)
                    return std::unexpected(std::move(merged.error()));
                for (auto const& item : removed) {
                    auto key = item.string_ref();
                    if (!key || changes.contains(key->get()) || !merged->contains(key->get()))
                        return std::unexpected(IOException("Invalid world property removal"));
                    merged->erase(key->get());
                }
                for (auto const& [key, value] : changes)
                    (*merged)[key] = value;
                restored = std::move(*merged);
            }
        }
        remember(world, restored);
        properties = std::move(restored);
        return {};
    }
};

void CompressedPacketSocket::enable_property_deltas() {
    propertyHistory_ = std::make_shared<PropertyHistory>();
}

std::expected<PreparedPacketBatch, StarException>
CompressedPacketSocket::prepare_ordered(PacketList packets) {
    if (!propertyHistory_)
        return prepare_packets(std::move(packets));
    std::optional<PropertyHistory> staged;
    for (auto& packet : packets) {
        if (packet->type() != PacketType::WorldStart)
            continue;
        auto start = as_ref<WorldStartPacket>(*packet);
        if (!start || start->get().propertyWorld.empty() ||
            !start->get().worldProperties.is_type(Json::Type::Object))
            continue;
        if (!staged)
            staged.emplace(*propertyHistory_);
        auto encoded = staged->encode(start->get().propertyWorld, start->get().worldProperties);
        if (packet.use_count() == 1) {
            start->get().worldProperties = std::move(encoded);
        } else {
            auto copy = std::make_shared<WorldStartPacket>(start->get());
            copy->worldProperties = std::move(encoded);
            packet = std::move(copy);
        }
    }
    auto batch = prepare_packets(std::move(packets));
    // A failed serialization publishes nothing. Any subsequent admission
    // failure closes the connection, retiring both histories.
    if (batch && staged)
        *propertyHistory_ = std::move(*staged);
    return batch;
}

std::expected<void, StarException> CompressedPacketSocket::restore_properties(Packet& packet) {
    if (propertyHistory_ && worldStartReceive_ && packet.type() == PacketType::WorldStart) {
        auto& properties = as_ref<WorldStartPacket>(packet)->get().worldProperties;
        if (properties.is_type(Json::Type::Array))
            return propertyHistory_->decode(properties);
    }
    return {};
}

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
    std::chrono::duration<float> elapsedTime = currentTime - lastMixTime_;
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
                if (auto written = inPacket->write(buffer); !written)
                    return written;
                auto created = create_packet(inPacket->type());
                if (!created)
                    return std::unexpected(std::move(created.error()));
                auto& outPacket = **created;
                outPacket.set_compression_mode(inPacket->compression_mode());
                if (auto rewind = buffer.seek(0); !rewind)
                    return rewind;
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

std::expected<void, StarException> CompressedPacketSocket::queue_direct(PreparedPacketBatch batch) {
    if (!batch.transfer && directQueue.empty())
        return send_prepared(batch, false);
    if (batch.transfer && !directQueue.empty())
        return std::unexpected(PreparedPacketBatch::EntryError("Overlapping world entries"));
    directQueue.push_back(std::move(batch));
    return pump_direct();
}

std::expected<void, StarException> CompressedPacketSocket::pump_direct() {
    if (directQueue.empty())
        return {};
    auto& batch = directQueue.front();
    if (batch.transfer && std::chrono::steady_clock::now() >= batch.transfer->deadline) {
        directQueue.clear();
        close();
        return std::unexpected(IOException("WorldStart transfer timed out"));
    }
    if (pending_send_bytes())
        return {};
    auto done = batch.send_next(*this);
    if (!done) {
        directQueue.clear();
        close();
        return std::unexpected(std::move(done.error()));
    }
    if (*done)
        directQueue.pop_front();
    return {};
}

void CompressedPacketSocket::note_direct_write() {
    if (!directQueue.empty() && directQueue.front().transfer)
        directQueue.front().transfer->progress();
}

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
    auto groups = batch.active_groups();
    BatchSizes sizes(groups.front().type);
    for (auto const& group : groups) {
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
        sizes.add(group.type, payload->bytes.size());
    }
    if (encodeStreamNow) {
        if (auto prepared = prepare_write_(); !prepared)
            return prepared;
    }
    sizes.publish(outgoingStats_, !streaming);
    rollback.release();
    return {};
}

std::size_t TcpPacketSocket::pending_send_bytes() const {
    return outputBuffer_.span().size() + compressedOutputBuffer_.span().size();
}

std::expected<std::unique_ptr<TcpPacketSocket>, StarException>
TcpPacketSocket::open(Logger& logger, std::unique_ptr<TcpSocket> socket) {
    if (auto noDelay = socket->set_no_delay(true); !noDelay)
        return std::unexpected(std::move(noDelay.error()));
    if (auto nonBlocking = socket->set_non_blocking(true); !nonBlocking)
        return std::unexpected(std::move(nonBlocking.error()));
    auto result = std::make_unique<TcpPacketSocket>(ConstructionKey{}, logger, std::move(socket));
    if (auto initialized = result->initialize_compression(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return result;
}

bool TcpPacketSocket::is_open() const {
    return socket_->is_active();
}

void TcpPacketSocket::close() {
    incomingWorld.reset();
    socket_->close();
}

std::expected<void, StarException> TcpPacketSocket::send_packets(PacketList packets) {
    if (packets.empty())
        return {};
    auto batch = prepare_packets(std::move(packets));
    if (!batch)
        return std::unexpected(std::move(batch.error()));
    return queue_direct(std::move(*batch));
}

CompressedPacketSocket::IncomingWorld::~IncomingWorld() {
    // Between frames the decoder is suspended in read_ with no live input.
    // A timeout, protocol error or disconnect supplies EOF before joining it.
    if (reader_ && decoded_ && !final_) {
        final_ = true;
        ready_.release();
    }
}

std::size_t CompressedPacketSocket::IncomingWorld::read_(std::span<char> output) {
    auto size = output.size();
    while (!output.empty()) {
        if (input_.empty()) {
            if (final_)
                break;
            consumed_.release();
            ready_.acquire();
            continue;
        }
        auto count = std::min(input_.size(), output.size());
        std::memcpy(output.data(), input_.data(), count);
        input_ = input_.subspan(count);
        output = output.subspan(count);
    }
    return size - output.size();
}

std::expected<void, StarException>
CompressedPacketSocket::IncomingWorld::consume(std::span<char const> chunk, bool last,
                                               NetCompatibilityRules rules) {
    // Keep the ordinary packet decoder's continuation on its own stack. The
    // transport lends one span until the next read blocks or the decoder exits.
    input_ = chunk;
    final_ = last;
    if (!reader_) {
        auto started =
            Thread::invoke("WorldStart reader",
                           [this, rules]() -> std::expected<void, StarException> {
                               DataStreamFunctions
                                   stream([this](std::span<char> data) { return read_(data); }, {});
                               stream.set_stream_compatibility_version(rules);
                               auto world = std::make_shared<WorldStartPacket>();
                               world->set_compression_mode(PacketCompressionMode::Disabled);
                               decoded_ = world->read(stream);
                               if (decoded_) {
                                   if (!final_ || !input_.empty())
                                       decoded_ = std::unexpected(
                                           IOException("Trailing data in WorldStart transfer"));
                                   else
                                       packet = std::move(world);
                               }
                               consumed_.release();
                               return {};
                           });
        if (!started)
            return std::unexpected(std::move(started.error()));
        reader_ = std::move(*started);
    } else {
        ready_.release();
    }
    consumed_.acquire();
    input_ = {};
    if (!decoded_)
        return std::unexpected(
            IOException::format("Invalid WorldStart transfer: {}", decoded_.error().what()));
    return {};
}

std::expected<void, StarException> CompressedPacketSocket::check_world_frame(PacketType type) {
    if (type != PreparedPacketBatch::WORLD_FRAGMENT)
        return std::unexpected(IOException("Interrupted WorldStart transfer"));
    if (!worldStartReceive_)
        return std::unexpected(IOException("Unnegotiated WorldStart fragment"));
    // Time even a stalled first header. Repeated polls of the same bytes
    // cannot renew the deadline.
    if (!incomingWorld)
        incomingWorld = std::make_unique<IncomingWorld>();
    return {};
}

std::expected<void, StarException>
CompressedPacketSocket::receive_world_fragment(std::span<char const> payload, PacketList& packets) {
    if (world_start_expired())
        return std::unexpected(IOException("WorldStart transfer timed out"));
    if (payload.size() <= WORLD_FRAGMENT_HEADER)
        return std::unexpected(IOException("Truncated WorldStart fragment"));
    DataStreamReader header(payload.first(WORLD_FRAGMENT_HEADER));
    auto offset = header.read<std::uint64_t>();
    auto final = header.read<std::uint8_t>();
    auto& transfer = *incomingWorld;
    auto chunk = payload.subspan(WORLD_FRAGMENT_HEADER);
    if (!offset || *offset != transfer.offset ||
        chunk.size() > std::numeric_limits<std::uint64_t>::max() - transfer.offset)
        return std::unexpected(IOException("Invalid WorldStart fragment offset"));
    if (!final || *final > 1 || (*final && !*offset))
        return std::unexpected(IOException("Invalid WorldStart fragment final flag"));
    if (chunk.size() > PreparedPacketBatch::WORLD_CHUNK_BYTES ||
        (!*final && chunk.size() != PreparedPacketBatch::WORLD_CHUNK_BYTES))
        return std::unexpected(IOException("Invalid WorldStart fragment length"));

    if (auto consumed = transfer.consume(chunk, *final != 0, net_rules()); !consumed)
        return consumed;
    if (*final) {
        if (auto restored = restore_properties(*transfer.packet); !restored)
            return restored;
        packets.push_back(std::move(transfer.packet));
        incomingWorld.reset();
    } else {
        transfer.offset += chunk.size();
        transfer.deadline =
            std::chrono::steady_clock::now() + PreparedPacketBatch::WORLD_TRANSFER_TIMEOUT;
    }
    return {};
}

namespace {
// Avoid negating INT64_MIN while rejecting oversized frames normally.
constexpr std::uint64_t tcp_payload_size(std::int64_t length) noexcept {
    return length < 0 ? static_cast<std::uint64_t>(-(length + 1)) + 1
                      : static_cast<std::uint64_t>(length);
}
}  // namespace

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
            if (fragment || incomingWorld) {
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
            auto packetSize = tcp_payload_size(*length);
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
                if (auto decoded = decompress(packetStream.span(), codecScratch,
                                              fragment ? WORLD_FRAGMENT_LIMIT : PACKET_SIZE_LIMIT);
                    !decoded)
                    return decoded;
                packetStream.reset(codecScratch.span());
            }
            if (auto advanced = ds.seek(packetSize, IOSeek::Relative); !advanced)
                return advanced;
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
                if (auto read = packet->read(packetStream); !read)
                    return read;
                if (auto restored = restore_properties(*packet); !restored)
                    return restored;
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
    if (!parsed || (incomingWorld && !is_open()))
        incomingWorld.reset();
    if (!parsed) {
        if (!parsed.error().is<IOException>())
            return std::unexpected(std::move(parsed.error()));
        inputBuffer_.clear();
        socket_->shutdown();
        if (auto logged =
                logger_.warn_exception("I/O error in TcpPacketSocket::receive_packets, closing",
                                       ExceptionDiagnostic(parsed.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
    }
    return packets;
}

bool TcpPacketSocket::sent_packets_pending() const {
    return pending_send_bytes() != 0 || !directQueue.empty();
}

std::expected<bool, StarException> TcpPacketSocket::write_data() {
    return write_data_bounded(std::numeric_limits<std::size_t>::max());
}

std::expected<bool, StarException> TcpPacketSocket::write_data_bounded(std::size_t byteBudget) {
    if (byteBudget && !directQueue.empty()) {
        if (auto pumped = pump_direct(); !pumped)
            return std::unexpected(std::move(pumped.error()));
    }
    auto written = write_data_([](TcpSocket& socket,
                                  std::span<char const> bytes) { return socket.send(bytes); },
                               byteBudget);
    if (written && *written)
        note_direct_write();
    return written;
}

std::expected<void, StarException> TcpPacketSocket::prepare_write_() {
    auto plain = outputBuffer_.span();
    if (compression_stream_enabled() && !plain.empty()) {
        if (auto compressed = compressionStream->compress(plain, compressedOutputBuffer_.bytes);
            !compressed)
            return compressed;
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
            if (auto logged = logger_.debug("TcpPacketSocket socket closed: {}",
                                            Star::output_exception(written.error(), false));
                !logged)
                return std::unexpected(std::move(logged.error()));
        } else if (written.error().is<IOException>()) {
            socket_->shutdown();
            if (auto logged = logger_.warn_exception("I/O error in TcpPacketSocket::write_data",
                                                     ExceptionDiagnostic(written.error()));
                !logged)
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
            incomingWorld.reset();
            inputBuffer_.clear();
            return std::unexpected(IOException("WorldStart transfer timed out"));
        }
        std::array<char, 1024> readBuffer;
        // Bound read-ahead even when a short ordinary packet precedes a long
        // stream of fragments in the same Zstd block. Only an incomplete
        // ordinary first frame can require a larger buffer.
        auto limit = WORLD_FRAGMENT_LIMIT + TCP_HEADER_CAPACITY;
        for (;;) {
            auto committed = inputBuffer_.size();
            if (committed >= limit) {
                if (limit == INPUT_BUFFER_LIMIT || incomingWorld ||
                    static_cast<PacketType>(inputBuffer_[0]) == PreparedPacketBatch::WORLD_FRAGMENT)
                    break;
                if (!world_start_receive_enabled()) {
                    limit = INPUT_BUFFER_LIMIT;
                    continue;
                }
                std::int64_t length;
                auto count = read_vlq_i(length, inputBuffer_.span().subspan(1));
                if (count > MAX_VLQ_BYTES || tcp_payload_size(length) > PACKET_SIZE_LIMIT)
                    break;
                limit = 1 + count + tcp_payload_size(length);
                if (committed >= limit)
                    break;
            }
            if (decompressionPending_ || !compressedInput_.empty()) {
                auto chunkSize = std::min(std::size_t(32768), limit - committed);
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
                std::span(readBuffer).first(std::min(readBuffer.size(), limit - committed)));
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
            if (auto logged = logger_.debug("TcpPacketSocket socket closed: {}",
                                            Star::output_exception(received.error(), false));
                !logged)
                return std::unexpected(std::move(logged.error()));
        } else if (received.error().is<IOException>()) {
            socket_->shutdown();
            if (auto logged = logger_.warn_exception("I/O error in TcpPacketSocket::read_data",
                                                     ExceptionDiagnostic(received.error()));
                !logged)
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
    if (auto initialized = result->initialize_compression(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return result;
}

bool P2PPacketSocket::is_open() const {
    return socket_ && socket_->is_open();
}

void P2PPacketSocket::close() {
    incomingWorld.reset();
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
    auto groups = batch.active_groups();
    BatchSizes sizes(groups.front().type);
    for (auto const& group : groups) {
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
        sizes.add(group.type, payload->bytes.size());
    }
    if (streaming) {
        for (auto& message : outputMessages_ | std::views::drop(first)) {
            codecScratch.clear();
            if (auto compressed = compressionStream->compress(message.span(), codecScratch);
                !compressed)
                return compressed;
            outputMessageBytes_ -= message.size();
            std::swap(message, codecScratch);
            outputMessageBytes_ += message.size();
        }
    }
    sizes.publish(outgoingStats_, !streaming);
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
    return queue_direct(std::move(*batch));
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
            if (fragment || incomingWorld) {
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
                if (auto decoded = decompress(packetBytes, codecScratch, limit); !decoded)
                    return decoded;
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
                if (auto read = packet->read(packetStream); !read)
                    return read;
                if (auto restored = restore_properties(*packet); !restored)
                    return restored;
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
    if (!parsed || (incomingWorld && !is_open()))
        incomingWorld.reset();
    if (!parsed) {
        if (!parsed.error().is<IOException>())
            return std::unexpected(std::move(parsed.error()));
        inputMessages_.clear();
        socket_.reset();
        if (auto logged =
                logger_.warn_exception("I/O error in P2PPacketSocket::receive_packets, closing",
                                       ExceptionDiagnostic(parsed.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
    }
    return packets;
}

bool P2PPacketSocket::sent_packets_pending() const {
    return !outputMessages_.empty() || !directQueue.empty();
}

std::expected<bool, StarException> P2PPacketSocket::write_data() {
    return write_data_bounded(std::numeric_limits<std::size_t>::max());
}

std::expected<bool, StarException> P2PPacketSocket::write_data_bounded(std::size_t byteBudget) {
    if (byteBudget && !directQueue.empty()) {
        if (auto pumped = pump_direct(); !pumped)
            return std::unexpected(std::move(pumped.error()));
    }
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
            if (auto logged =
                    logger_.warn_exception("Exception in P2PPacketSocket::write_data, closing",
                                           ExceptionDiagnostic(sent.error()));
                !logged)
                return std::unexpected(std::move(logged.error()));
            break;
        }
        if (!*sent)
            break;
        outgoingStats_.mix(size);
        outputMessageBytes_ -= size;
        byteBudget -= std::min(size, byteBudget);
        if (auto removed = outputMessages_.pop_front_checked(); !removed)
            return std::unexpected(std::move(removed.error()));
        workDone = true;
    }
    if (workDone)
        note_direct_write();
    return workDone;
}

std::expected<bool, StarException> P2PPacketSocket::read_data() {
    bool workDone = false;
    auto receive = [&]() -> std::expected<void, StarException> {
        if (world_start_expired()) {
            incomingWorld.reset();
            inputMessages_.clear();
            return std::unexpected(IOException("WorldStart transfer timed out"));
        }
        while (socket_) {
            // Validate each fragment before draining more datagrams. Do not
            // build a second, unbounded queue of decompressed transfer bytes.
            if (!inputMessages_.empty()) {
                auto const& frame = inputMessages_.back();
                bool fragment = !frame.empty() && static_cast<PacketType>(frame[0]) ==
                                                      PreparedPacketBatch::WORLD_FRAGMENT;
                if (incomingWorld || fragment)
                    break;
            }
            auto message = socket_->receive_message();
            if (!message)
                return std::unexpected(std::move(message.error()));
            if (!*message)
                break;
            incomingStats_.mix((**message).size());
            if (compression_stream_enabled()) {
                auto limit = incomingWorld ? WORLD_FRAGMENT_LIMIT : PACKET_SIZE_LIMIT;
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
        if (auto logged = logger_.warn_exception("Exception in P2PPacketSocket::read_data, closing",
                                                 ExceptionDiagnostic(received.error()));
            !logged)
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
