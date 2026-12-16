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
import star.content_runtime;

import star.versioning_database;
import star.tick_rate_monitor;

import star.algorithm;
namespace Star {

namespace {

// A callback on this worker cannot wait on the owner that may be joining it.
constinit thread_local std::optional<std::reference_wrapper<SystemWorldServerThread const>>
    gSystemWorldWorker;
std::atomic<std::uint64_t> gClientRegistrationGeneration{0};

bool is_system_world_worker(SystemWorldServerThread const& thread) noexcept {
    return gSystemWorldWorker &&
           std::addressof(gSystemWorldWorker->get()) == std::addressof(thread);
}

}  // namespace

SystemWorldServerThread::SystemWorldServerThread(Vec3I const& location,
                                                 std::shared_ptr<SystemWorldServer> systemWorld,
                                                 String storageFile)
    : Thread(Star::format("SystemWorldServer: {}", location)),
      systemLocation_(location),
      systemWorld_(std::move(systemWorld)),
      storageFile_(std::move(storageFile)) {}

SystemWorldServerThread::~SystemWorldServerThread() {
    if (has_pending_final_store()) {
        if (auto closed = close(); !closed)
            EmergencyLog::error("System world thread cleanup failed: {}",
                                Star::output_exception(closed.error(), true));
    }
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

List<ConnectionId> SystemWorldServerThread::clients() const {
    std::shared_lock locker(queueMutex_);
    return clients_.values();
}

bool SystemWorldServerThread::no_clients() const {
    std::shared_lock locker(queueMutex_);
    return clients_.empty();
}

std::expected<void, StarException>
SystemWorldServerThread::add_client(ConnectionId clientId, Uuid const& uuid, float shipSpeed,
                                    SystemLocation const& location) {
    std::unique_lock locker(mutex_);
    auto binding = systemWorld_->root().content().pin();
    auto const state = runState_.load();
    if (state == RunState::Closing || state == RunState::Closed ||
        (state == RunState::Started && !is_running()))
        return std::unexpected(StarException("Cannot add a client to an inactive system world"));
    std::unique_lock queueLock(queueMutex_);
    if (clients_.contains(clientId))
        return std::unexpected(
            StarException::format("Client {} already registered in system world", clientId));

    auto rollback = [&](StarException error) -> std::expected<void, StarException> {
        if (auto removed = systemWorld_->remove_client_ship(clientId); !removed)
            return std::unexpected(
                error.with_related(removed.error(), "System ship registration rollback failed"));
        return std::unexpected(std::move(error));
    };
    auto added = systemWorld_->add_client_ship(clientId, uuid, shipSpeed, location);
    if (!added) {
        if (systemWorld_->client_ship(clientId))
            return rollback(std::move(added.error()));
        return std::unexpected(std::move(added.error()));
    }
    auto shipLocation = systemWorld_->client_ship_location(clientId);
    if (!shipLocation)
        return rollback(std::move(shipLocation.error()));
    auto sky = systemWorld_->client_sky_parameters(clientId);
    if (!sky)
        return rollback(std::move(sky.error()));
    auto warp = systemWorld_->client_warp_action(clientId);
    if (!warp)
        return rollback(std::move(warp.error()));
    clients_.add(clientId);
    clientShipLocations_.set(clientId, {std::move(*shipLocation), std::move(*sky)});
    if (*warp)
        clientWarpActions_.set(clientId, std::move(**warp));
    auto& outbox = clientOutboxes_.set(clientId, {});
    outbox.registration =
        ClientRegistration(gClientRegistrationGeneration.fetch_add(1, std::memory_order_relaxed));
    return {};
}

std::expected<void, StarException> SystemWorldServerThread::remove_client(ConnectionId clientId) {
    std::unique_lock locker(mutex_);
    auto removed = systemWorld_->remove_client_ship(clientId);
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    std::unique_lock queueLock(queueMutex_);
    clients_.remove(clientId);
    clientShipDestinations_.remove(clientId);
    clientShipLocations_.remove(clientId);
    clientWarpActions_.remove(clientId);
    clientShipSpeeds_.filter([clientId](auto const& speed) { return speed.first != clientId; });
    clientOutboxes_.remove(clientId);
    return {};
}

void SystemWorldServerThread::set_pause(std::shared_ptr<const std::atomic<bool>> pause) {
    std::unique_lock locker(mutex_);
    pause_ = std::move(pause);
}

std::expected<bool, StarException> SystemWorldServerThread::start() {
    if (is_system_world_worker(*this))
        return false;
    std::lock_guard locker(lifecycleMutex_);
    if (has_pending_final_store() || !is_joined())
        return false;
    stopSource_ = std::stop_source();
    auto started = Thread::start();
    if (started && *started)
        runState_.store(RunState::Started);
    return started;
}

std::expected<void, StarException> SystemWorldServerThread::run() {
    gSystemWorldWorker = std::cref(*this);
    auto result = run_();
    if (!result)
        workerError_ = result.error();
    return result;
}

std::expected<void, StarException> SystemWorldServerThread::run_() {
    using StorageClock = std::chrono::steady_clock;
    constexpr auto STORAGE_INTERVAL = std::chrono::seconds{300};
    StorageClock::time_point storageDeadline;
    bool firstUpdate = true;
    auto& logMap = systemWorld_->root().log_map();
    auto const rateKey = Star::format("system_{}_update_rate", systemLocation_);
    auto stopToken = stopSource_.get_token();
    TickRateApproacher tickApproacher(1.0 / SYSTEM_WORLD_TIME_STEP, 0.5);
    while (!stopToken.stop_requested()) {
        logMap.set_value(rateKey, Star::format("{:4.2f}Hz", tickApproacher.rate()));
        {
            auto binding = systemWorld_->root().content().pin();
            auto updated = update_(true);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            auto const now = StorageClock::now();
            if (firstUpdate || *updated || now >= storageDeadline) {
                firstUpdate = false;
                storageDeadline = now + STORAGE_INTERVAL;
                auto stored = store_(binding.snapshot());
                if (!stored)
                    return std::unexpected(std::move(stored.error()));
            }
        }
        auto sampledRate = tickApproacher.tick();
        double spareTime = tickApproacher.spare_time(sampledRate);
        if (spareTime > 0)
            sleep_precise(static_cast<std::uint64_t>(std::floor(spareTime * 1000)));
    }
    return {};
}

std::expected<void, StarException> SystemWorldServerThread::close() {
    if (is_system_world_worker(*this))
        return std::unexpected(StarException("Cannot close the current system world thread"));
    std::lock_guard locker(lifecycleMutex_);
    if (!has_pending_final_store())
        return {};

    runState_.store(RunState::Closing);

    stopSource_.request_stop();
    auto joined = Thread::join();
    if (!joined)
        return std::unexpected(std::move(joined.error()));

    auto binding = systemWorld_->root().content().pin();
    auto stored = store_(binding.snapshot());
    if (!stored) {
        if (workerError_)
            return std::unexpected(
                workerError_->with_related(stored.error(), "Final system world storage failed"));
        return std::unexpected(std::move(stored.error()));
    }

    runState_.store(RunState::Closed);
    if (auto error = std::exchange(workerError_, {}))
        return std::unexpected(std::move(*error));
    return {};
}

bool SystemWorldServerThread::has_pending_final_store() const {
    auto const state = runState_.load();
    return state == RunState::Started || state == RunState::Closing;
}

std::expected<void, StarException> SystemWorldServerThread::update() {
    auto binding = systemWorld_->root().content().pin();
    return update_(false).transform([](bool) {});
}

std::expected<bool, StarException> SystemWorldServerThread::update_(bool readStorageTrigger) {
    // The update callback can read queues while the world lock is held.
    std::unique_lock locker(mutex_);
    std::unique_lock queueLock(queueMutex_);
    for (auto const& packet : std::exchange(incomingPacketQueue_, {})) {
        auto handled = systemWorld_->handle_incoming_packet(packet.first, packet.second);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
    }
    for (auto const& [clientId, speed] : clientShipSpeeds_) {
        if (auto ship = systemWorld_->client_ship(clientId))
            ship->set_speed(speed);
    }
    clientShipSpeeds_.clear();
    if (!pause_ || !*pause_) {
        auto updated = systemWorld_->update(SYSTEM_WORLD_TIME_STEP *
                                            systemWorld_->root().timing().time_scale());
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    bool const storageTriggered = readStorageTrigger && systemWorld_->triggered_storage();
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
        if (auto packets = systemWorld_->pull_outgoing_packets(clientId); !packets.empty()) {
            auto& queued = clientOutboxes_.find(clientId)->second.packets;
            if (queued.empty())
                queued = std::move(packets);
            else
                queued.append_range(std::move(packets));
        }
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
    if (updateAction_) {
        if (auto updated = updateAction_(*this); !updated)
            return std::unexpected(std::move(updated.error()));
    }
    return storageTriggered;
}

void SystemWorldServerThread::set_client_destination(ConnectionId clientId,
                                                     SystemLocation const& destination) {
    std::unique_lock locker(queueMutex_);
    clientShipDestinations_.set(clientId, destination);
}

std::optional<SystemWorldServerThread::ClientRegistration>
SystemWorldServerThread::client_registration(ConnectionId clientId) const {
    std::shared_lock locker(queueMutex_);
    if (auto outbox = clientOutboxes_.find_ref(clientId))
        return outbox->get().registration;
    return {};
}

bool SystemWorldServerThread::set_client_ship_speed(ConnectionId clientId,
                                                    ClientRegistration registration, float speed) {
    std::unique_lock locker(queueMutex_);
    auto outbox = clientOutboxes_.find_ref(clientId);
    if (!outbox || outbox->get().registration != registration)
        return false;
    clientShipSpeeds_.emplace_back(clientId, speed);
    return true;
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
    std::unique_lock locker(mutex_);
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
    if (auto outbox = clientOutboxes_.find_ref(clientId))
        return std::exchange(outbox->get().packets, {});
    return {};
}

std::expected<void, StarException> SystemWorldServerThread::store_(ContentSnapshot const& content) {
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
    auto versioning = content.get<VersioningDatabase>();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    auto versioned = (*versioning)->make_current_versioned_json("System", *data);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return VersionedJson::write_file(*versioned, storageFile_);
}

}  // namespace Star
