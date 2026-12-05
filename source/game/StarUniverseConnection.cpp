import star.json;
import star.xx_hash;
import star.io_device;
import star.string;
import star.thread;
import std;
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

std::expected<VersionNumber, StarException> read_open_protocol_version(Json const& info,
                                                                       VersionNumber fallback) {
    auto version = info.get_uint("openProtocolVersion", fallback);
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

std::expected<bool, StarException> UniverseConnection::send() {
    std::lock_guard locker(mutex_);
    if (!packetSocket_)
        return std::unexpected(UniverseConnectionException("Cannot send on an empty connection"));
    auto queued = packetSocket_->send_packets(std::exchange(sendQueue_, {}));
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    return packetSocket_->write_data();
}

std::expected<bool, StarException> UniverseConnection::send_all(unsigned timeout) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
    std::unique_lock locker(mutex_);
    if (!packetSocket_)
        return std::unexpected(UniverseConnectionException("Cannot send on an empty connection"));
    auto queued = packetSocket_->send_packets(std::exchange(sendQueue_, {}));
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    while (true) {
        auto written = packetSocket_->write_data();
        if (!written)
            return std::unexpected(std::move(written.error()));
        if (!packetSocket_->sent_packets_pending())
            return true;
        if (std::chrono::steady_clock::now() >= deadline || !packetSocket_->is_open())
            return false;

        auto& socket = *packetSocket_;
        locker.unlock();
        auto waited = socket.wait_for_data(true, deadline);
        locker.lock();
        if (!waited)
            return std::unexpected(std::move(waited.error()));
    }
}

std::expected<bool, StarException> UniverseConnection::receive() {
    std::lock_guard locker(mutex_);
    if (!packetSocket_)
        return std::unexpected(
            UniverseConnectionException("Cannot receive on an empty connection"));
    return read_into_queue(*packetSocket_, receiveQueue_);
}

std::expected<bool, StarException> UniverseConnection::receive_any(unsigned timeout) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
    std::unique_lock locker(mutex_);
    if (!packetSocket_)
        return std::unexpected(
            UniverseConnectionException("Cannot receive on an empty connection"));
    if (!receiveQueue_.empty())
        return true;
    while (true) {
        auto received = read_into_queue(*packetSocket_, receiveQueue_);
        if (!received)
            return std::unexpected(std::move(received.error()));
        if (!receiveQueue_.empty())
            return true;
        if (std::chrono::steady_clock::now() >= deadline || !packetSocket_->is_open())
            return false;

        auto& socket = *packetSocket_;
        locker.unlock();
        auto waited = socket.wait_for_data(false, deadline);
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
                                                   std::size_t numWorkerThreads)
    : logger_(logger),
      packetReceiver_(std::move(packetReceiver)),
      shards_(numWorkerThreads ? numWorkerThreads
                               : std::max<std::size_t>(2, std::thread::hardware_concurrency() / 4)) {}

std::expected<std::shared_ptr<UniverseConnectionServer>, StarException>
UniverseConnectionServer::create(Logger& logger, PacketReceiveCallback packetReceiver,
                                 std::size_t numWorkerThreads) {
    if (!packetReceiver)
        return std::unexpected(
            UniverseConnectionException("Universe connection server requires a packet receiver"));
    auto server = std::shared_ptr<UniverseConnectionServer>(
        new UniverseConnectionServer(logger, std::move(packetReceiver), numWorkerThreads));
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
            shard.ready.wait(connectionsLocker, [&] {
                return stopToken.stop_requested() || !shard.members.empty();
            });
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
            std::unique_lock connectionLocker(p.second->mutex);
            if (!p.second->packetSocket || !p.second->packetSocket->is_open())
                continue;
            auto transmit = [&]() -> std::expected<PacketBatch, StarException> {
                auto queued =
                    p.second->packetSocket->send_packets(std::exchange(p.second->sendQueue, {}));
                if (!queued)
                    return std::unexpected(std::move(queued.error()));
                auto written = p.second->packetSocket->write_data();
                if (!written)
                    return std::unexpected(std::move(written.error()));
                dataTransmitted |= *written;
                auto read = p.second->packetSocket->read_data();
                if (!read)
                    return std::unexpected(std::move(read.error()));
                dataTransmitted |= *read;
                auto packets = p.second->packetSocket->receive_packets();
                if (!packets)
                    return std::unexpected(std::move(packets.error()));
                if (!packets->empty()) {
                    p.second->lastActivityTime =
                        std::chrono::time_point_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() + std::chrono::microseconds(500));
                }
                return take_received_packets(p.second->receiveQueue, std::move(*packets));
            };
            auto transmitted = transmit();
            if (!transmitted) {
                p.second->packetSocket->close();
                connectionLocker.unlock();
                auto logged =
                    logger_.error_exception(Star::format("Error receiving incoming server "
                                                         "packets, disconnecting client '{}'",
                                                         p.first),
                                            ExceptionDiagnostic(transmitted.error()));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                continue;
            }
            if (!transmitted->empty()) {
                connectionLocker.unlock();
                auto received = packetReceiver_(*this, p.first, std::move(*transmitted));
                if (!received) {
                    connectionLocker.lock();
                    if (p.second->packetSocket)
                        p.second->packetSocket->close();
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
    if (!joined) {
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
        std::lock_guard connectionLocker(conn->mutex);
        connectionsLocker.unlock();
        return ConnectionStatus{conn->packetSocket && conn->packetSocket->is_open(),
                                conn->lastActivityTime};
    }
    return std::nullopt;
}

std::expected<void, StarException> UniverseConnectionServer::add_connection(ConnectionId clientId,
                                                                            UniverseConnection uc) {
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    if (stopSource_.stop_requested())
        return std::unexpected(
            UniverseConnectionException("Cannot add a connection after network shutdown begins"));
    auto& shard = shards_[clientId % shards_.size()];
    if (shard.members.contains(clientId))
        return std::unexpected(
            UniverseConnectionException::
                format("Client '{}' already exists in UniverseConnectionServer::addConnection",
                       clientId));

    auto connection = std::make_shared<Connection>();
    connection->packetSocket = std::move(uc.packetSocket_);
    connection->sendQueue = std::move(uc.sendQueue_);
    connection->receiveQueue = std::move(uc.receiveQueue_);
    connection->lastActivityTime = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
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
    std::lock_guard connectionLocker(conn->mutex);
    connectionsLocker.unlock();

    UniverseConnection uc;
    uc.packetSocket_ = std::exchange(conn->packetSocket, {});
    uc.sendQueue_ = std::move(conn->sendQueue);
    uc.receiveQueue_ = std::move(conn->receiveQueue);
    return uc;
}

List<UniverseConnection> UniverseConnectionServer::remove_all_connections() {
    List<UniverseConnection> removedConnections;
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    for (auto& shard : shards_) {
        if (shard.members.empty())
            continue;
        for (auto&& p : shard.members) {
            std::lock_guard connectionLocker(p.second->mutex);
            UniverseConnection uc;
            uc.packetSocket_ = std::exchange(p.second->packetSocket, {});
            uc.sendQueue_ = std::move(p.second->sendQueue);
            uc.receiveQueue_ = std::move(p.second->receiveQueue);
            removedConnections.push_back(std::move(uc));
        }
        shard.members.clear();
        shard.membership_changed();
    }
    return removedConnections;
}

std::expected<void, StarException>
UniverseConnectionServer::enqueue_packet(ConnectionId clientId, std::shared_ptr<Packet> packet) {
    if (!packet)
        return std::unexpected(UniverseConnectionException("Cannot enqueue a null packet"));
    std::unique_lock connectionsLock(connectionsMutex_);
    if (stopSource_.stop_requested())
        return std::unexpected(
            UniverseConnectionException("Cannot enqueue a packet after network shutdown begins"));
    auto& shard = shards_[clientId % shards_.size()];
    auto connection = shard.members.value(clientId);
    if (!connection)
        return std::unexpected(
            UniverseConnectionException::
                format("No such client '{}' in UniverseConnectionServer::enqueue_packet",
                       clientId));
    std::lock_guard lock(connection->mutex);
    shard.request_poll();
    connectionsLock.unlock();
    if (!connection->packetSocket || !connection->packetSocket->is_open())
        return std::unexpected(
            UniverseConnectionException::
                format("Cannot enqueue a packet for closed client '{}'", clientId));
    connection->sendQueue.push_back(std::move(packet));
    return {};
}

std::expected<void, StarException>
UniverseConnectionServer::send_packets(ConnectionId clientId,
                                       List<std::shared_ptr<Packet>> packets) {
    std::unique_lock connectionsLocker(connectionsMutex_, std::defer_lock);
    lock_with_diagnostics(connectionsLocker);
    auto& shard = shards_[clientId % shards_.size()];
    if (auto conn = shard.members.value(clientId)) {
        std::lock_guard connectionLocker(conn->mutex);
        shard.request_poll();
        connectionsLocker.unlock();
        append_packet_batch(conn->sendQueue, std::move(packets));

        if (conn->packetSocket && conn->packetSocket->is_open()) {
            auto queued = conn->packetSocket->send_packets(std::exchange(conn->sendQueue, {}));
            if (!queued)
                return std::unexpected(std::move(queued.error()));
            auto written = conn->packetSocket->write_data();
            if (!written)
                return std::unexpected(std::move(written.error()));
        }
        return {};
    } else {
        return std::unexpected(
            UniverseConnectionException::
                format("No such client '{}' in UniverseConnectionServer::sendPackets", clientId));
    }
}

}  // namespace Star
