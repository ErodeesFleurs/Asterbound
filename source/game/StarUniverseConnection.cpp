import star.json;
import star.xx_hash;
import star.io_device;
import star.string;
import star.thread;
import std;
import star.performance;
import star.id_map;
import star.data_stream;
import star.list;
import star.bi_map;
import star.game_types;
import star.version;
import star.ordered_map;
import star.color;
import star.random;
import star.weighted_pool;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.casting;
import star.strong_typedef;
import star.set;
import star.worker_pool;
import star.execution;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.rpc_promise;
import star.byte_array;

using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;
import star.format;
import star.logging;
import star.output_proxy;

import star.lua_root;
import star.host_address;
import star.socket;
import star.tcp;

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
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.net_packet_socket;
import star.universe_connection;

import star.algorithm;
namespace Star {

static constexpr auto PACKET_SOCKET_POLL_INTERVAL = std::chrono::milliseconds(1);
static constexpr std::size_t INLINE_BATCH_BYTES = 1024;

std::expected<VersionNumber, StarException> read_open_protocol_version(Json const& info,
                                                                       VersionNumber fallback) {
    auto version = info.get<std::uint64_t>("openProtocolVersion", fallback);
    if (!version)
        return std::unexpected(std::move(version.error()));
    if (!std::in_range<VersionNumber>(*version))
        return std::unexpected(
            UniverseConnectionException::format("openProtocolVersion {} is out of range",
                                                *version));
    return static_cast<VersionNumber>(*version);
}

UniverseConnection::UniverseConnection(std::unique_ptr<PacketSocket> packetSocket)
    : packetSocket_(std::move(packetSocket)) {}

UniverseConnection::UniverseConnection(UniverseConnection&& rhs) {
    operator=(std::move(rhs));
}

UniverseConnection::~UniverseConnection() {
    if (packetSocket_)
        packetSocket_->close();
}

UniverseConnection& UniverseConnection::operator=(UniverseConnection&& rhs) {
    std::lock_guard locker(mutex_);
    sendQueue_ = std::exchange(rhs.sendQueue_, {});
    preparedSendQueue_ = std::move(rhs.preparedSendQueue_);
    rhs.preparedSendQueue_.clear();
    receiveQueue_ = std::exchange(rhs.receiveQueue_, {});
    packetSocket_ = std::exchange(rhs.packetSocket_, {});
    return *this;
}

bool UniverseConnection::is_open() const {
    std::lock_guard locker(mutex_);
    return packetSocket_ && packetSocket_->is_open();
}

void UniverseConnection::close() {
    std::lock_guard locker(mutex_);
    if (packetSocket_)
        packetSocket_->close();
}

namespace {

using PacketBatch = List<std::shared_ptr<Packet>>;

// A cancellable wait must observe stop even when the peer never writes.
// Keep the native readiness wait for ordinary handshakes and never close the
// socket just to interrupt one operation.
auto wait_deadline(std::chrono::steady_clock::time_point deadline, std::stop_token const& stop) {
    if (!stop.stop_possible())
        return deadline;
    return std::min(deadline, std::chrono::steady_clock::now() + PACKET_SOCKET_POLL_INTERVAL);
}

void append_packet_batch(PacketBatch& queue, PacketBatch&& batch) {
    if (queue.empty())
        queue = std::move(batch);
    else
        queue.append_range(std::move(batch));
}

PacketBatch take_received_packets(Deque<std::shared_ptr<Packet>>& backlog, PacketBatch fresh = {}) {
    if (backlog.empty())
        return fresh;
    PacketBatch packets;
    packets.reserve(backlog.size() + fresh.size());
    packets.append_range(std::move(backlog));
    backlog.clear();
    packets.append_range(std::move(fresh));
    return packets;
}

// Local sockets can deliver complete packets even when read_data reports no wire I/O.
std::expected<bool, StarException> read_into_queue(PacketSocket& socket,
                                                   Deque<std::shared_ptr<Packet>>& queue) {
    auto received = socket.read_data();
    if (!received)
        return std::unexpected(std::move(received.error()));
    auto packets = socket.receive_packets();
    if (!packets)
        return std::unexpected(std::move(packets.error()));
    queue.append_range(std::move(*packets));
    return *received;
}

}  // namespace

std::expected<void, StarException> UniverseConnection::push(List<std::shared_ptr<Packet>> packets) {
    std::lock_guard locker(mutex_);
    append_packet_batch(sendQueue_, std::move(packets));
    return {};
}

std::expected<void, StarException> UniverseConnection::push_single(std::shared_ptr<Packet> packet) {
    std::lock_guard locker(mutex_);
    sendQueue_.push_back(std::move(packet));
    return {};
}

std::expected<List<std::shared_ptr<Packet>>, StarException> UniverseConnection::pull() {
    std::lock_guard locker(mutex_);
    return take_received_packets(receiveQueue_);
}

std::expected<std::shared_ptr<Packet>, StarException> UniverseConnection::pull_single() {
    std::lock_guard locker(mutex_);
    if (receiveQueue_.empty())
        return std::shared_ptr<Packet>{};
    return receiveQueue_.take_front();
}

std::expected<void, StarException> UniverseConnection::flush_prepared_(PacketSocket& socket,
                                                                       std::stop_token stop) {
    while (!preparedSendQueue_.empty() && !stop.stop_requested()) {
        auto& batch = preparedSendQueue_.front();
        if (batch.transfer) {
            if (std::chrono::steady_clock::now() >= batch.transfer->deadline) {
                socket.close();
                return std::unexpected(UniverseConnectionException("Packet transfer timed out"));
            }
            if (socket.sent_packets_pending())
                break;
        }
        auto complete = batch.send_next(socket);
        if (!complete)
            return std::unexpected(std::move(complete.error()));
        if (*complete)
            preparedSendQueue_.pop_front();
    }
    return {};
}

std::expected<bool, StarException> UniverseConnection::send() {
    std::lock_guard locker(mutex_);
    if (!packetSocket_)
        return std::unexpected(UniverseConnectionException("Cannot send on an empty connection"));
    auto prepared = flush_prepared_(*packetSocket_, {});
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    if (preparedSendQueue_.empty()) {
        auto queued = packetSocket_->send_packets(std::exchange(sendQueue_, {}));
        if (!queued)
            return std::unexpected(std::move(queued.error()));
    }
    return write_pending_();
}

std::expected<bool, StarException> UniverseConnection::write_pending_() {
    auto written = packetSocket_->write_data();
    if (written && *written && !preparedSendQueue_.empty()) {
        if (auto const& transfer = preparedSendQueue_.front().transfer)
            transfer->progress();
    }
    return written;
}

std::expected<bool, StarException> UniverseConnection::send_all(unsigned timeout,
                                                                std::stop_token stop) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
    std::unique_lock locker(mutex_);
    if (!packetSocket_)
        return std::unexpected(UniverseConnectionException("Cannot send on an empty connection"));
    while (true) {
        auto prepared = flush_prepared_(*packetSocket_, stop);
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        if (stop.stop_requested())
            return false;
        if (preparedSendQueue_.empty() && !sendQueue_.empty()) {
            auto queued = packetSocket_->send_packets(std::exchange(sendQueue_, {}));
            if (!queued)
                return std::unexpected(std::move(queued.error()));
        }
        auto written = write_pending_();
        if (!written)
            return std::unexpected(std::move(written.error()));
        if (!packetSocket_->sent_packets_pending() && preparedSendQueue_.empty())
            return true;
        if (std::chrono::steady_clock::now() >= deadline || !packetSocket_->is_open())
            return false;
        if (!packetSocket_->sent_packets_pending())
            continue;

        auto& socket = *packetSocket_;
        locker.unlock();
        auto waited = socket.wait_for_data(true, wait_deadline(deadline, stop));
        locker.lock();
        if (!waited)
            return std::unexpected(std::move(waited.error()));
        if (stop.stop_requested())
            return false;
    }
}

std::expected<bool, StarException> UniverseConnection::receive() {
    std::lock_guard locker(mutex_);
    if (!packetSocket_)
        return std::unexpected(
            UniverseConnectionException("Cannot receive on an empty connection"));
    return read_into_queue(*packetSocket_, receiveQueue_);
}

std::expected<bool, StarException> UniverseConnection::receive_any(unsigned timeout,
                                                                   std::stop_token stop) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
    std::unique_lock locker(mutex_);
    if (!packetSocket_)
        return std::unexpected(
            UniverseConnectionException("Cannot receive on an empty connection"));
    if (!receiveQueue_.empty())
        return true;
    while (true) {
        if (stop.stop_requested())
            return false;
        auto received = read_into_queue(*packetSocket_, receiveQueue_);
        if (!received)
            return std::unexpected(std::move(received.error()));
        if (!receiveQueue_.empty())
            return true;
        if (std::chrono::steady_clock::now() >= deadline || !packetSocket_->is_open())
            return false;
        // Another complete fragment may still be buffered in the codec.
        if (*received)
            continue;

        auto& socket = *packetSocket_;
        locker.unlock();
        auto waited = socket.wait_for_data(false, wait_deadline(deadline, stop));
        locker.lock();
        if (!waited)
            return std::unexpected(std::move(waited.error()));
    }
}

std::expected<std::reference_wrapper<PacketSocket>, StarException>
UniverseConnection::packet_socket() {
    if (!packetSocket_)
        return std::unexpected(UniverseConnectionException("Connection has no packet socket"));
    return std::ref(*packetSocket_);
}

std::optional<PacketStats> UniverseConnection::incoming_stats() const {
    std::lock_guard locker(mutex_);
    return packetSocket_->incoming_stats();
}

std::optional<PacketStats> UniverseConnection::outgoing_stats() const {
    std::lock_guard locker(mutex_);
    return packetSocket_->outgoing_stats();
}

UniverseConnectionServer::UniverseConnectionServer(Logger& logger,
                                                   PacketReceiveCallback packetReceiver,
                                                   std::size_t numWorkerThreads, SendLimits limits,
                                                   std::optional<WorkerScheduler> encodeScheduler)
    : logger_(logger),
      packetReceiver_(std::move(packetReceiver)),
      sendLimits_(limits),
      shards_(numWorkerThreads
                  ? numWorkerThreads
                  : std::max<std::size_t>(2, std::thread::hardware_concurrency() / 4)) {
    if (encodeScheduler)
        encodeScope_.emplace(*encodeScheduler);
}

std::expected<std::shared_ptr<UniverseConnectionServer>, StarException>
UniverseConnectionServer::create(Logger& logger, PacketReceiveCallback packetReceiver,
                                 std::size_t numWorkerThreads, SendLimits limits,
                                 std::optional<WorkerScheduler> encodeScheduler) {
    if (!packetReceiver)
        return std::unexpected(
            UniverseConnectionException("Universe connection server requires a packet receiver"));
    if (!limits.writeBudgetBytes || !limits.highWatermarkBytes ||
        limits.lowWatermarkBytes > limits.highWatermarkBytes ||
        limits.highWatermarkBytes > limits.hardLimitBytes)
        return std::unexpected(UniverseConnectionException::
                                   format("Invalid send limits: low {} high {} hard {} budget {}",
                                          limits.lowWatermarkBytes, limits.highWatermarkBytes,
                                          limits.hardLimitBytes, limits.writeBudgetBytes));
    auto server = std::shared_ptr<UniverseConnectionServer>(
        new UniverseConnectionServer(logger, std::move(packetReceiver), numWorkerThreads, limits,
                                     std::move(encodeScheduler)));
    auto initialized = server->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return server;
}

std::expected<void, StarException> UniverseConnectionServer::initialize_() {
    auto logged = logger_.info("UniverseConnectionServer: Starting {} network worker threads",
                               shards_.size());
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    processingThreads_.reserve(shards_.size());
    stopSource_ = std::stop_source{};
    auto stopToken = stopSource_.get_token();
    for (std::size_t i = 0; i < shards_.size(); ++i) {
        auto thread =
            Thread::invoke(Star::format("UniverseConnectionServer::worker_{}", i),
                           [&server = *this, i, stopToken]() -> std::expected<void, StarException> {
                               auto processed = server.process_connections_(i, stopToken);
                               if (!processed) {
                                   std::unique_lock connectionsLocker(server.connectionsMutex_,
                                                                      std::defer_lock);
                                   lock_with_diagnostics(connectionsLocker);
                                   for (auto&& p : server.shards_[i].members) {
                                       std::lock_guard connectionLocker(p.second->mutex);
                                       if (p.second->packetSocket)
                                           p.second->packetSocket->close();
                                   }
                               }
                               return processed;
                           });
        if (!thread) {
            auto failure = std::move(thread.error());
            if (auto closed = close(); !closed)
                failure = failure.with_related(closed.error(),
                                               "Connection worker startup rollback failure");
            return std::unexpected(std::move(failure));
        }
        processingThreads_.push_back(std::move(*thread));
    }
    return {};
}

std::expected<void, StarException>
UniverseConnectionServer::process_connections_(std::size_t i, std::stop_token stopToken) {
    auto& shard = shards_[i];
    List<std::pair<ConnectionId, std::shared_ptr<Connection>>> connections;
    bool dataTransmitted = false;
    while (!stopToken.stop_requested()) {
        std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
        lock_with_diagnostics(connectionsLocker);
        if (shard.members.empty()) {
            connections.clear();
            shard.ready.wait(connectionsLocker,
                             [&] { return stopToken.stop_requested() || !shard.members.empty(); });
        } else if (!dataTransmitted) {
            // Remote ingress has no registry notification; only occupied shards poll.
            shard.ready.wait_for(connectionsLocker, PACKET_SOCKET_POLL_INTERVAL, [&] {
                return stopToken.stop_requested() || shard.membersChanged || shard.workPending;
            });
        }
        if (stopToken.stop_requested())
            break;
        if (std::exchange(shard.membersChanged, false))
            connections = shard.members.pairs();
        shard.workPending = false;
        connectionsLocker.unlock();
        dataTransmitted = false;
        for (auto& p : connections) {
            if (stopToken.stop_requested())
                break;
            std::unique_lock connectionLocker(p.second->mutex, std::try_to_lock);
            if (!connectionLocker.owns_lock())
                continue;
            auto& connection = *p.second;
            if (connection.retirement.stop_requested() || !connection.packetSocket ||
                !connection.packetSocket->is_open())
                continue;
            bool scheduleCompression = false;
            auto transmit = [&]() -> std::expected<PacketBatch, StarException> {
                if (connection.sendError) {
                    auto error = std::move(*connection.sendError);
                    connection.sendError.reset();
                    return std::unexpected(std::move(error));
                }
                if (connection.transfer &&
                    std::chrono::steady_clock::now() >= connection.transfer->deadline)
                    return std::unexpected(
                        UniverseConnectionException("Packet transfer timed out"));
                auto& socket = *connection.packetSocket;
                bool prepared = socket.supports_prepared_send();
                if (prepared) {
                    // A busy sibling can keep this shard running continuously.
                    // Don't probe an unwritable peer on every sibling's turn.
                    if (socket.sent_packets_pending() &&
                        (connection.retryWriteAt == std::chrono::steady_clock::time_point{} ||
                         std::chrono::steady_clock::now() >= connection.retryWriteAt)) {
                        auto before = connection.wireTransfer ? socket.pending_send_bytes() : 0;
                        auto written = socket.write_data_bounded(sendLimits_.writeBudgetBytes);
                        if (!written)
                            return std::unexpected(std::move(written.error()));
                        if (*written && connection.transfer) {
                            connection.transfer->progress();
                            connection.lastActivityTime =
                                std::chrono::time_point_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now());
                        }
                        if (connection.wireTransfer) {
                            auto drained = before - socket.pending_send_bytes();
                            connection.wireTransfer -= std::min(connection.wireTransfer, drained);
                            if (!connection.wireTransfer && !connection.preparedTransfer)
                                connection.transfer.reset();
                        }
                        dataTransmitted |= *written;
                        connection.retryWriteAt = *written ? std::chrono::steady_clock::time_point{}
                                                           : std::chrono::steady_clock::now() +
                                                                 PACKET_SOCKET_POLL_INTERVAL;
                    }
                    auto pending = socket.pending_send_bytes();
                    if (connection.pausedForWatermark) {
                        if (pending <= sendLimits_.lowWatermarkBytes)
                            connection.pausedForWatermark = false;
                    } else if (pending >= sendLimits_.highWatermarkBytes) {
                        connection.pausedForWatermark = true;
                    }
                } else {
                    auto queued = socket.send_packets(std::exchange(connection.sendQueue, {}));
                    if (!queued)
                        return std::unexpected(std::move(queued.error()));
                    auto written = socket.write_data();
                    if (!written)
                        return std::unexpected(std::move(written.error()));
                    dataTransmitted |= *written;
                }
                auto read = socket.read_data();
                if (!read)
                    return std::unexpected(std::move(read.error()));
                dataTransmitted |= *read;
                auto packets = socket.receive_packets();
                if (!packets)
                    return std::unexpected(std::move(packets.error()));
                if (!packets->empty()) {
                    connection.lastActivityTime =
                        std::chrono::time_point_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() + std::chrono::microseconds(500));
                    connection.receiveQueue.append_range(std::move(*packets));
                }
                if (prepared && !connection.pausedForWatermark &&
                    connection.encoder != Connection::Encoder::Scheduled &&
                    !connection.preparedQueue.empty() && socket.is_open() &&
                    (!connection.preparedQueue.front().transfer || !socket.sent_packets_pending())) {
                    // Small control packets need not wait for another peer's
                    // compression job. Only the queue head may ever commit.
                    if (encodeScope_ && connection.encoder == Connection::Encoder::Ready &&
                        connection.preparedQueue.front().reservedBytes > INLINE_BATCH_BYTES) {
                        connection.encoder = Connection::Encoder::Scheduled;
                        scheduleCompression = true;
                    } else {
                        if (auto sent = commit_head_(connection); !sent)
                            return std::unexpected(std::move(sent.error()));
                        // Give every other connection its turn before the next write.
                        dataTransmitted = true;
                    }
                }
                return take_received_packets(connection.receiveQueue);
            };
            auto transmitted = transmit();
            if (!transmitted) {
                connection.packetSocket->close();
                if (connection.transfer) {
                    connection.preparedQueue.clear();
                    connection.preparedBytes = 0;
                    connection.preparedTransfer = 0;
                    connection.transfer.reset();
                }
                connectionLocker.unlock();
                auto logged =
                    logger_.error_exception(Star::format("Network error, disconnecting client '{}'",
                                                         p.first),
                                            ExceptionDiagnostic(transmitted.error()));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                continue;
            }
            connectionLocker.unlock();
            if (scheduleCompression)
                schedule_compression_(i, p.second);
            if (!transmitted->empty()) {
                auto received = packetReceiver_(*this, p.first, std::move(*transmitted));
                if (!received) {
                    connectionLocker.lock();
                    if (connection.packetSocket)
                        connection.packetSocket->close();
                    connectionLocker.unlock();
                    auto logged =
                        logger_.error_exception(Star::format("Error handling incoming server "
                                                             "packets, disconnecting client '{}'",
                                                             p.first),
                                                ExceptionDiagnostic(received.error()));
                    if (!logged)
                        return std::unexpected(std::move(logged.error()));
                }
            }
        }
    }
    return {};
}

std::expected<void, StarException> UniverseConnectionServer::commit_head_(Connection& connection) {
    auto& batch = connection.preparedQueue.front();
    auto& socket = *connection.packetSocket;
    auto before = batch.transferBytes ? socket.pending_send_bytes() : 0;
    auto reserved = batch.reservedBytes;
    auto credit = batch.transferBytes;
    auto streaming = batch.transfer && batch.transfer->next == batch.transfer->first;
    auto complete = batch.send_next(socket);
    if (!complete)
        return std::unexpected(std::move(complete.error()));
    reserved -= batch.reservedBytes;
    credit -= batch.transferBytes;
    connection.preparedBytes -= reserved;
    if (credit || streaming) {
        // The entry window stays reserved until the final frame. Wire
        // credit also applies to intermediate frames while they drain.
        auto ordinary = before + (reserved - credit);
        auto pending = socket.pending_send_bytes();
        connection.wireTransfer += pending > ordinary ? pending - ordinary : 0;
        connection.preparedTransfer -= credit;
        if (!connection.wireTransfer && !connection.preparedTransfer)
            connection.transfer.reset();
    }
    if (*complete)
        connection.preparedQueue.pop_front();
    return {};
}

void UniverseConnectionServer::schedule_compression_(
    std::size_t shard, std::shared_ptr<Connection> const& connection) {
    // The server scope joins through completion. A registration can retire
    // independently: queued work neither owns its socket nor waits for a new
    // occupant of the same ID. A running commit and handoff share the mutex.
    std::weak_ptr<Connection> weak = connection;
    auto retired = connection->retirement.get_token();
    (void)encodeScope_->submit(
        [weak, retired](std::stop_token stop) -> ExecutionResult {
            auto conn = weak.lock();
            if (!conn || retired.stop_requested())
                return ExecutionStatus::Stopped;
            std::lock_guard lock(conn->mutex);
            if (stop.stop_requested() || retired.stop_requested() || !conn->packetSocket->is_open())
                return ExecutionStatus::Stopped;
            if (auto sent = commit_head_(*conn); !sent)
                conn->sendError = std::move(sent.error());
            return ExecutionStatus::Succeeded;
        },
        [this, weak, shard](ExecutionTrace const&, ExecutionResult const& result) {
            auto conn = weak.lock();
            if (!conn || conn->retirement.stop_requested() || stopSource_.stop_requested())
                return;
            {
                std::lock_guard lock(conn->mutex);
                // A stopped scheduler can reject inline. Re-submitting the
                // untouched head forever would pin this shard and lose progress.
                conn->encoder = result == ExecutionStatus::Stopped ? Connection::Encoder::Inline
                                                                   : Connection::Encoder::Ready;
            }
            notify_shard_(shard);
        });
}

UniverseConnectionServer::~UniverseConnectionServer() {
    auto closed = close();
    if (!closed)
        EmergencyLog::error("UniverseConnectionServer worker cleanup failed: {}",
                            Star::output_exception(closed.error(), true));
    if (!is_closed()) {
        EmergencyLog::error(
            "UniverseConnectionServer retains unjoined native workers during owner destruction");
        Star::
            fatal_error("Cannot destroy a universe connection server with unjoined native workers",
                        false);
    }
}

std::expected<void, StarException> UniverseConnectionServer::close() {
    if (closed_)
        return {};
    {
        std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
        lock_with_diagnostics(connectionsLocker);
        stopSource_.request_stop();
        if (encodeScope_)
            encodeScope_->request_stop();
    }
    for (auto& shard : shards_)
        shard.ready.notify_one();
    std::optional<StarException> failure;
    bool joined = true;
    for (auto& thread : processingThreads_) {
        auto finished = thread.finish();
        if (!finished) {
            if (failure)
                failure = failure->with_related(finished.error(),
                                                "Additional connection worker shutdown failure");
            else
                failure = std::move(finished.error());
        }
        joined = thread.is_finished() && joined;
    }
    bool encodeJoined = true;
    if (encodeScope_) {
        auto drained = encodeScope_->join();
        if (!drained) {
            if (failure)
                failure = failure->with_related(drained.error(),
                                                "Additional encode worker shutdown failure");
            else
                failure = std::move(drained.error());
            encodeJoined = false;
        } else {
            encodeScope_.reset();
        }
    }
    if (!joined || !encodeJoined) {
        if (failure)
            return std::unexpected(std::move(*failure));
        return std::unexpected(
            UniverseConnectionException("Connection worker remained active after drain"));
    }
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    for (auto& shard : shards_) {
        for (auto&& entry : shard.members) {
            std::lock_guard connectionLocker(entry.second->mutex);
            if (entry.second->packetSocket)
                entry.second->packetSocket->close();
        }
        shard.members.clear();
    }
    closed_ = true;
    if (failure)
        return std::unexpected(std::move(*failure));
    return {};
}

bool UniverseConnectionServer::is_closed() const {
    return closed_;
}

void UniverseConnectionServer::notify_shard_(std::size_t shard) {
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    shards_[shard].request_poll();
}

std::string_view UniverseConnectionServer::Connection::reserve(
    PreparedPacketBatch& batch, std::size_t pending, UniverseConnectionServer const& server) {
    auto const& limits = server.sendLimits_;
    auto hardLimit = limits.hardLimitBytes;
    if (preparedTransfer || wireTransfer) {
        if (batch.transfer)
            return "overlapping packet transfers";
        batch.transferBytes = 0;
    } else if (!batch.transfer && batch.largestCreateBytes > hardLimit) {
        // A create cannot be split on legacy peers. Keep the existing frame
        // and share the bounded transfer slot, not the ordinary send budget.
        batch.transfer = std::make_shared<PreparedPacketBatch::Transfer>(batch.largestCreateGroup);
        batch.transferBytes = batch.largestCreateBytes;
    }
    auto wire = pending - wireTransfer;
    auto queued = preparedBytes - preparedTransfer;
    if (wire > hardLimit || queued > hardLimit - wire ||
        batch.reservedBytes - batch.transferBytes > hardLimit - wire - queued)
        return "exceeded send byte hard limit";
    if (auto& entry = batch.transfer) {
        auto const& budget = server.transferBudget_;
        if (entry->budget && entry->budget != budget)
            return "cannot migrate an active transfer across servers";
        if (!entry->budget) {
            std::lock_guard lock(budget->mutex);
            if (budget->active >= limits.maxWorldTransfers)
                return "exceeded concurrent packet transfer limit";
            if (batch.transferBytes > limits.maxWorldTransferBytes - budget->bytes)
                return "exceeded aggregate packet transfer byte limit";
            entry->budget = budget;
            entry->charge = batch.transferBytes;
            ++budget->active;
            budget->bytes += entry->charge;
            entry->timeout = limits.worldTransferTimeout;
            entry->progress();
        }
        if (batch.transferBytes)
            transfer = entry;
    }
    preparedBytes += batch.reservedBytes;
    preparedTransfer += batch.transferBytes;
    return {};
}

std::expected<void, StarException>
UniverseConnectionServer::submit_packets_(ConnectionId clientId, Connection& connection,
                                          List<std::shared_ptr<Packet>> packets, bool transmitNow,
                                          bool requireOpen) {
    if (connection.sendOverflowed) {
        if (!requireOpen)
            return {};
        return std::unexpected(UniverseConnectionException::
                                   format("Client '{}' already exceeded send byte hard limit {}",
                                          clientId, sendLimits_.hardLimitBytes));
    }
    auto& socket = connection.packetSocket;
    if (!socket || !socket->is_open()) {
        if (requireOpen)
            return std::unexpected(
                UniverseConnectionException::
                    format("Cannot enqueue a packet for closed client '{}'", clientId));
        append_packet_batch(connection.sendQueue, std::move(packets));
        return {};
    }
    if (!socket->supports_prepared_send()) {
        append_packet_batch(connection.sendQueue, std::move(packets));
        if (!transmitNow)
            return {};
        auto queued = socket->send_packets(std::exchange(connection.sendQueue, {}));
        if (!queued)
            return std::unexpected(std::move(queued.error()));
        auto written = socket->write_data();
        if (!written)
            return std::unexpected(std::move(written.error()));
        return {};
    }
    if (packets.empty())
        return {};
    auto transport = as_ref<CompressedPacketSocket>(*socket);
    auto batch = transport && transport->get().world_start_send_enabled()
                     ? transport->get().prepare_ordered(std::move(packets))
                     : socket->prepare_packets(std::move(packets));
    if (!batch) {
        if (!batch.error().is<PreparedPacketBatch::EntryError>())
            return std::unexpected(std::move(batch.error()));
        connection.sendOverflowed = true;
        socket->close();
        if (requireOpen)
            return std::unexpected(std::move(batch.error()));
        return logger_.warn("UniverseConnectionServer: closing client '{}': {}", clientId,
                            batch.error().what());
    }
    auto socketPending = socket->pending_send_bytes();
    if (auto reason = connection.reserve(*batch, socketPending, *this); !reason.empty()) {
        connection.sendOverflowed = true;
        socket->close();
        auto largest = std::ranges::max_element(batch->groups, {}, [](auto const& group) {
            return group.bytes().size();
        });
        auto type = largest->type == PreparedPacketBatch::WORLD_FRAGMENT ? PacketType::WorldStart
                                                                        : largest->type;
        auto message = Star::format(
            "Client '{}' {} (hard limit {}, pending {} + batch {}, transfer allowance {}, "
            "largest {}: {} bytes)",
            clientId, reason, sendLimits_.hardLimitBytes, socketPending + connection.preparedBytes,
            batch->reservedBytes, connection.preparedTransfer + connection.wireTransfer +
                                      batch->transferBytes,
            packet_type_name(type).value_or("unknown"), largest->bytes().size());
        if (!requireOpen)
            return logger_.warn("UniverseConnectionServer: {}", message);
        return std::unexpected(UniverseConnectionException(std::move(message)));
    }
    performance::counter(performance::Metric::PendingBytes,
                         connection.preparedBytes + socketPending, clientId);
    connection.preparedQueue.push_back(std::move(*batch));
    return {};
}

bool UniverseConnectionServer::has_connection(ConnectionId clientId) const {
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    return shards_[clientId % shards_.size()].members.contains(clientId);
}

List<ConnectionId> UniverseConnectionServer::all_connections() const {
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    List<ConnectionId> connections;
    for (auto const& shard : shards_)
        for (auto const& entry : shard.members)
            connections.push_back(entry.first);
    return connections;
}

std::optional<UniverseConnectionServer::ConnectionStatus>
UniverseConnectionServer::connection_status(ConnectionId clientId) const {
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    if (auto conn = shards_[clientId % shards_.size()].members.value(clientId)) {
        // Never block unrelated lookups or worker notifications on this socket.
        connectionsLocker.unlock();
        std::lock_guard connectionLocker(conn->mutex);
        if (conn->retirement.stop_requested())
            return std::nullopt;
        auto socketPending =
            conn->packetSocket ? conn->packetSocket->pending_send_bytes() : std::size_t{};
        return ConnectionStatus{conn->packetSocket && conn->packetSocket->is_open(),
                                conn->lastActivityTime, conn->preparedBytes + socketPending,
                                conn->pausedForWatermark};
    }
    return std::nullopt;
}

std::expected<void, StarException> UniverseConnectionServer::add_connection(ConnectionId clientId,
                                                                            UniverseConnection uc) {
    auto& shard = shards_[clientId % shards_.size()];
    auto checkAdmission = [&]() -> std::expected<void, StarException> {
        if (stopSource_.stop_requested())
            return std::unexpected(UniverseConnectionException(
                "Cannot add a connection after network shutdown begins"));
        if (shard.members.contains(clientId))
            return std::unexpected(
                UniverseConnectionException::
                    format("Client '{}' already exists in UniverseConnectionServer::addConnection",
                           clientId));
        return {};
    };
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    if (auto allowed = checkAdmission(); !allowed)
        return allowed;
    connectionsLocker.unlock();

    // Never serialize a handshake backlog under the registry lock. An
    // already buffered tail may come from a server with a larger hard limit.
    auto connection = std::make_shared<Connection>();
    auto pending = uc.packetSocket_ ? uc.packetSocket_->pending_send_bytes() : std::size_t{};
    if (pending > sendLimits_.hardLimitBytes)
        return std::unexpected(UniverseConnectionException::format(
            "Client '{}' exceeded send byte hard limit {} at registration (pending {})", clientId,
            sendLimits_.hardLimitBytes, pending));
    for (auto& batch : uc.preparedSendQueue_) {
        if (auto reason = connection->reserve(batch, pending, *this); !reason.empty())
            return std::unexpected(UniverseConnectionException::format(
                "Client '{}' {} at registration (pending {} + batch {})", clientId, reason,
                pending + connection->preparedBytes, batch.reservedBytes));
    }
    connection->packetSocket = std::move(uc.packetSocket_);
    connection->preparedQueue = std::move(uc.preparedSendQueue_);
    // Packets queued before handoff follow any already prepared batches,
    // but must precede the first send through the server.
    if (!uc.sendQueue_.empty()) {
        if (auto queued =
                submit_packets_(clientId, *connection, std::move(uc.sendQueue_), false, true);
            !queued)
            return queued;
    }
    connection->receiveQueue = std::move(uc.receiveQueue_);
    connection->lastActivityTime = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    lock_with_diagnostics(connectionsLocker);
    if (auto allowed = checkAdmission(); !allowed)
        return allowed;
    auto added = shard.members.add(clientId, std::move(connection));
    if (!added)
        return std::unexpected(std::move(added.error()));
    shard.membership_changed();
    return {};
}

std::expected<UniverseConnection, StarException>
UniverseConnectionServer::remove_connection(ConnectionId clientId) {
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    auto& shard = shards_[clientId % shards_.size()];
    if (!shard.members.contains(clientId))
        return std::unexpected(
            UniverseConnectionException::
                format("Client '{}' does not exist in UniverseConnectionServer::removeConnection",
                       clientId));

    auto taken = shard.members.extract_value(clientId);
    if (!taken)
        return std::unexpected(std::move(taken.error()));
    shard.membership_changed();
    auto conn = std::move(*taken);
    conn->retirement.request_stop();
    connectionsLocker.unlock();
    std::unique_lock connectionLocker(conn->mutex);

    UniverseConnection uc;
    uc.packetSocket_ = std::exchange(conn->packetSocket, {});
    uc.sendQueue_ = std::move(conn->sendQueue);
    uc.preparedSendQueue_ = std::move(conn->preparedQueue);
    conn->transfer.reset();
    uc.receiveQueue_ = std::move(conn->receiveQueue);
    return uc;
}

List<UniverseConnection> UniverseConnectionServer::remove_all_connections() {
    List<std::shared_ptr<Connection>> removed;
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    for (auto& shard : shards_) {
        if (shard.members.empty())
            continue;
        for (auto&& p : shard.members) {
            p.second->retirement.request_stop();
            removed.push_back(p.second);
        }
        shard.members.clear();
        shard.membership_changed();
    }
    connectionsLocker.unlock();
    List<UniverseConnection> removedConnections;
    removedConnections.reserve(removed.size());
    for (auto const& connection : removed) {
        std::unique_lock connectionLocker(connection->mutex);
        UniverseConnection uc;
        uc.packetSocket_ = std::exchange(connection->packetSocket, {});
        uc.sendQueue_ = std::move(connection->sendQueue);
        uc.preparedSendQueue_ = std::move(connection->preparedQueue);
        connection->transfer.reset();
        uc.receiveQueue_ = std::move(connection->receiveQueue);
        removedConnections.push_back(std::move(uc));
    }
    return removedConnections;
}

std::expected<void, StarException>
UniverseConnectionServer::enqueue_packet(ConnectionId clientId, std::shared_ptr<Packet> packet) {
    if (!packet)
        return std::unexpected(UniverseConnectionException("Cannot enqueue a null packet"));
    std::shared_ptr<Connection> connection;
    {
        std::unique_lock connectionsLock(connectionsMutex_, std::defer_lock);
        lock_with_diagnostics(connectionsLock);
        if (stopSource_.stop_requested())
            return std::unexpected(UniverseConnectionException(
                "Cannot enqueue a packet after network shutdown begins"));
        auto& shard = shards_[clientId % shards_.size()];
        connection = shard.members.value(clientId);
        if (!connection)
            return std::unexpected(
                UniverseConnectionException::
                    format("No such client '{}' in UniverseConnectionServer::enqueue_packet",
                           clientId));
    }
    {
        std::lock_guard lock(connection->mutex);
        if (connection->retirement.stop_requested())
            return std::unexpected(
                UniverseConnectionException::
                    format("No such client '{}' in UniverseConnectionServer::enqueue_packet",
                           clientId));
        List<std::shared_ptr<Packet>> packets;
        packets.push_back(std::move(packet));
        auto submitted = submit_packets_(clientId, *connection, std::move(packets), false, true);
        if (!submitted)
            return std::unexpected(std::move(submitted.error()));
    }
    notify_shard_(clientId % shards_.size());
    return {};
}

std::expected<void, StarException>
UniverseConnectionServer::send_packets(ConnectionId clientId,
                                       List<std::shared_ptr<Packet>> packets) {
    std::shared_ptr<Connection> connection;
    {
        std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
        lock_with_diagnostics(connectionsLocker);
        auto& shard = shards_[clientId % shards_.size()];
        connection = shard.members.value(clientId);
        if (!connection)
            return std::unexpected(
                UniverseConnectionException::
                    format("No such client '{}' in UniverseConnectionServer::sendPackets",
                           clientId));
    }
    {
        std::lock_guard connectionLocker(connection->mutex);
        if (connection->retirement.stop_requested())
            return std::unexpected(
                UniverseConnectionException::
                    format("No such client '{}' in UniverseConnectionServer::sendPackets",
                           clientId));
        auto submitted = submit_packets_(clientId, *connection, std::move(packets), true, false);
        if (!submitted)
            return std::unexpected(std::move(submitted.error()));
    }
    notify_shard_(clientId % shards_.size());
    return {};
}

}  // namespace Star
