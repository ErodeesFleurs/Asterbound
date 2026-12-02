import star.xx_hash;
import star.json;
import star.vector;
import star.game_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.small_vector;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.id_map;
import star.math_common;
import star.string;
import star.format;
import star.ordered_map;
import star.casting;
import star.net_compatibility;
import std;
import star.optional;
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
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.output_proxy;
import star.listener;

import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.uuid;
import star.warping;
import star.sky_parameters;
import star.system_world;
import star.system_world_server;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.item_descriptor;
import star.celestial_types;
import star.chat_types;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.world_geometry;
import star.wiring;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.world_storage;
import star.player_types;
import star.damage_manager;
import star.net_packets;
import star.system_world_server_thread;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

import star.versioning_database;
import star.tick_rate_monitor;

import star.algorithm;
namespace Star {

SystemWorldServerThread::SystemWorldServerThread(Vec3I const& location,
                                                 std::shared_ptr<SystemWorldServer> systemWorld,
                                                 String storageFile)
    : Thread(Star::format("SystemWorldServer: {}", location)),
      systemLocation_(location),
      systemWorld_(std::move(systemWorld)),
      storageFile_(std::move(storageFile)) {}

SystemWorldServerThread::~SystemWorldServerThread() {
    stopSource_.request_stop();
    auto joined = join();
    if (!joined)
        EmergencyLog::error("System world thread cleanup failed: {}",
                            Star::output_exception(joined.error(), true));
    if (!is_joined()) {
        EmergencyLog::error("System world thread {} remains unjoined during owner destruction",
                            name());
        Star::fatal_error("Cannot destroy a system world thread with an unjoined native worker",
                          false);
    }
}

Vec3I SystemWorldServerThread::location() const {
    return systemLocation_;
}

List<ConnectionId> SystemWorldServerThread::clients() {
    return clients_.values();
}

std::expected<void, StarException>
SystemWorldServerThread::add_client(ConnectionId clientId, Uuid const& uuid, float shipSpeed,
                                    SystemLocation const& location) {
    std::unique_lock locker(mutex_);
    std::unique_lock queueLock(queueMutex_);
    clients_.add(clientId);
    outgoingPacketQueue_.set(clientId, {});
    auto added = systemWorld_->add_client_ship(clientId, uuid, shipSpeed, location);
    if (!added)
        return std::unexpected(std::move(added.error()));
    auto shipLocation = systemWorld_->client_ship_location(clientId);
    if (!shipLocation)
        return std::unexpected(std::move(shipLocation.error()));
    auto sky = systemWorld_->client_sky_parameters(clientId);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    clientShipLocations_.set(clientId, {std::move(*shipLocation), std::move(*sky)});
    auto warp = systemWorld_->client_warp_action(clientId);
    if (!warp)
        return std::unexpected(std::move(warp.error()));
    if (*warp)
        clientWarpActions_.set(clientId, std::move(**warp));
    return {};
}

std::expected<void, StarException> SystemWorldServerThread::remove_client(ConnectionId clientId) {
    std::unique_lock locker(mutex_);
    auto removed = systemWorld_->remove_client_ship(clientId);
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    clients_.remove(clientId);
    std::unique_lock queueLock(queueMutex_);
    clientShipDestinations_.remove(clientId);
    clientShipLocations_.remove(clientId);
    clientWarpActions_.remove(clientId);
    outgoingPacketQueue_.remove(clientId);
    return {};
}

void SystemWorldServerThread::set_pause(std::shared_ptr<const std::atomic<bool>> pause) {
    pause_ = std::move(pause);
}

std::expected<bool, StarException> SystemWorldServerThread::start() {
    if (!is_joined())
        return false;
    stopSource_ = std::stop_source();
    return Thread::start();
}

std::expected<void, StarException> SystemWorldServerThread::run() {
    auto stopToken = stopSource_.get_token();
    TickRateApproacher tickApproacher(1.0 / SYSTEM_WORLD_TIME_STEP, 0.5);
    while (!stopToken.stop_requested()) {
        systemWorld_->root().log_map().set(Star::format("system_{}_update_rate", systemLocation_),
                                           Star::format("{:4.2f}Hz", tickApproacher.rate()));
        auto updated = update();
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        periodicStorage_ -= 1.0 / tickApproacher.rate();
        if (triggerStorage_ || periodicStorage_ <= 0.0) {
            triggerStorage_ = false;
            periodicStorage_ = 300.0;
            auto stored = store();
            if (!stored)
                return std::unexpected(std::move(stored.error()));
        }
        auto sampledRate = tickApproacher.tick();
        double spareTime = tickApproacher.spare_time(sampledRate);
        if (spareTime > 0)
            sleep_precise(static_cast<std::uint64_t>(std::floor(spareTime * 1000)));
    }
    return store();
}

void SystemWorldServerThread::stop() {
    stopSource_.request_stop();
}

std::expected<void, StarException> SystemWorldServerThread::update() {
    // The update callback can read queues while the world lock is held.
    std::unique_lock locker(mutex_);
    std::unique_lock queueLock(queueMutex_);
    for (auto const& packet : std::exchange(incomingPacketQueue_, {})) {
        auto handled = systemWorld_->handle_incoming_packet(packet.first, packet.second);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
    }
    for (auto const& entry : std::exchange(clientShipActions_, {})) {
        auto ship = systemWorld_->client_ship(entry.first);
        auto acted = entry.second(optional_ref(ship));
        if (!acted)
            return std::unexpected(std::move(acted.error()));
    }
    if (!pause_ || !*pause_) {
        auto updated =
            systemWorld_->update(SYSTEM_WORLD_TIME_STEP * systemWorld_->root().timing().timeScale);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    triggerStorage_ = systemWorld_->triggered_storage();
    for (auto const& destination : std::exchange(clientShipDestinations_, {})) {
        auto set = systemWorld_->set_client_destination(destination.first, destination.second);
        if (!set)
            return std::unexpected(std::move(set.error()));
    }
    using ClientWarp = std::pair<WarpAction, WarpMode>;
    SmallVector<std::pair<ConnectionId, std::optional<ClientWarp>>, 2> warps;
    warps.reserve(clients_.size());
    List<InstanceWorldId> activeWorlds;
    for (auto clientId : clients_) {
        auto warp = systemWorld_->client_warp_action(clientId);
        if (!warp)
            return std::unexpected(std::move(warp.error()));
        if (*warp && std::holds_alternative<WarpToWorld>((**warp).first)) {
            auto const& world = std::get<WarpToWorld>((**warp).first).world;
            if (std::holds_alternative<InstanceWorldId>(world))
                activeWorlds.push_back(std::get<InstanceWorldId>(world));
        }
        warps.emplace_back(clientId, std::move(*warp));
    }
    // Publish the complete active list before sky resolution, which can fail and be retried.
    activeInstanceWorlds_ = std::move(activeWorlds);
    for (auto& [clientId, warp] : warps) {
        outgoingPacketQueue_[clientId].append_range(systemWorld_->pull_outgoing_packets(clientId));
        auto location = systemWorld_->client_ship_location(clientId);
        if (!location)
            return std::unexpected(std::move(location.error()));
        auto& stored = clientShipLocations_[clientId];
        if (stored.first != *location) {
            auto sky = systemWorld_->client_sky_parameters(clientId);
            if (!sky)
                return std::unexpected(std::move(sky.error()));
            stored = {std::move(*location), std::move(*sky)};
        }
        if (warp)
            clientWarpActions_.set(clientId, std::move(*warp));
        else
            clientWarpActions_.remove(clientId);
    }
    queueLock.unlock();
    if (updateAction_)
        return updateAction_(*this);
    return {};
}

void SystemWorldServerThread::set_client_destination(ConnectionId clientId,
                                                     SystemLocation const& destination) {
    std::unique_lock locker(queueMutex_);
    clientShipDestinations_.set(clientId, destination);
}

std::expected<void, StarException>
SystemWorldServerThread::execute_client_ship_action(ConnectionId clientId,
                                                    ClientShipAction action) {
    if (!action)
        return std::unexpected(StarException("System client ship action cannot be empty"));
    std::unique_lock locker(queueMutex_);
    clientShipActions_.push_back({clientId, std::move(action)});
    return {};
}

std::expected<SystemLocation, StarException>
SystemWorldServerThread::client_ship_location(ConnectionId clientId) {
    std::shared_lock locker(queueMutex_);
    if (clientShipDestinations_.contains(clientId))
        return SystemLocation{};
    auto location = clientShipLocations_.get(clientId);
    if (!location)
        return std::unexpected(std::move(location.error()));
    return location->get().first;
}

std::optional<std::pair<WarpAction, WarpMode>>
SystemWorldServerThread::client_warp_action(ConnectionId clientId) {
    std::shared_lock locker(queueMutex_);
    if (clientShipDestinations_.contains(clientId))
        return {};
    return clientWarpActions_.maybe(clientId);
}

std::expected<SkyParameters, StarException>
SystemWorldServerThread::client_sky_parameters(ConnectionId clientId) {
    std::shared_lock locker(queueMutex_);
    auto location = clientShipLocations_.get(clientId);
    if (!location)
        return std::unexpected(std::move(location.error()));
    return location->get().second;
}

List<InstanceWorldId> SystemWorldServerThread::active_instance_worlds() const {
    std::shared_lock lock{queueMutex_};
    return activeInstanceWorlds_;
}

void SystemWorldServerThread::set_update_action(
    std::function<std::expected<void, StarException>(SystemWorldServerThread&)> updateAction) {
    updateAction_ = std::move(updateAction);
}

void SystemWorldServerThread::push_incoming_packet(ConnectionId clientId,
                                                   std::shared_ptr<Packet> packet) {
    std::unique_lock locker(queueMutex_);
    incomingPacketQueue_.push_back({std::move(clientId), std::move(packet)});
}

List<std::shared_ptr<Packet>>
SystemWorldServerThread::pull_outgoing_packets(ConnectionId clientId) {
    std::unique_lock locker(queueMutex_);
    return std::exchange(outgoingPacketQueue_[clientId], {});
}

std::expected<void, StarException> SystemWorldServerThread::store() {
    std::shared_lock locker(mutex_);
    auto data = systemWorld_->disk_store();
    if (!data)
        return std::unexpected(std::move(data.error()));
    locker.unlock();
    auto logged =
        systemWorld_->root().logger().debug("Trigger disk storage for system world {}:{}:{}",
                                            systemLocation_.x(), systemLocation_.y(),
                                            systemLocation_.z());
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    auto versioning = systemWorld_->root().versioning_database();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    auto versioned = (*versioning)->make_current_versioned_json("System", *data);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return VersionedJson::write_file(*versioned, storageFile_);
}

}  // namespace Star
