import std;
import star.byte_array;
import star.casting;
import star.celestial_coordinate;
import star.container_entity;
import star.context_net_state;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.format;
import star.game_types;
import star.host_address;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.json;
import star.json_rpc;
import star.list;
import star.logging;
import star.map;
import star.net_compatibility;
import star.net_element_basic_fields;
import star.net_element_system;
import star.net_packets;
import star.player_types;
import star.root;
import star.rpc_promise;
import star.server_client_context;
import star.set;
import star.string;
import star.system_world;
import star.thread;
import star.universe_settings;
import star.uuid;
import star.warping;
import star.world_server;
import star.world_server_thread;
import star.world_storage;

namespace Star {

bool can_batch_main_world_updates(ConnectionId clientId,
                                  std::span<std::shared_ptr<Packet> const> packets) {
    // Bound the entire envelope well below a single transport frame. Charge
    // worst-case VLQs rather than serializing every child twice.
    if (packets.size() < 3 || packets.size() > 256)
        return false;
    std::size_t remaining = 64 * 1024 - sizeof(ClientSubWorldId) - sizeof(std::uint32_t);
    auto charge = [&](std::size_t bytes) {
        if (bytes > remaining)
            return false;
        remaining -= bytes;
        return true;
    };
    for (auto const& packet : packets) {
        // Child type, fixed fields and up to three ten-byte VLQs.
        if (!charge(32) || packet->compression_mode() != PacketCompressionMode::Automatic)
            return false;
        if (is<StepUpdatePacket>(packet))
            continue;
        if (auto state = as_ref<WorldClientStateUpdatePacket>(*packet)) {
            if (!charge(state->get().worldClientStateDelta.size()))
                return false;
        } else if (auto update = as_ref<EntityUpdateSetPacket>(*packet)) {
            if (update->get().forConnection != clientId)
                return false;
            for (auto const& [id, delta] : update->get().deltas)
                if (connection_for_entity(id) != clientId || !charge(20) || !charge(delta.size()))
                    return false;
        } else if (auto create = as_ref<EntityCreatePacket>(*packet)) {
            if (connection_for_entity(create->get().entityId) != clientId ||
                !charge(create->get().storeData.size()) ||
                !charge(create->get().firstNetState.size()))
                return false;
        } else if (auto destroy = as_ref<EntityDestroyPacket>(*packet)) {
            if (connection_for_entity(destroy->get().entityId) != clientId ||
                !charge(destroy->get().finalNetState.size()))
                return false;
        } else {
            // Never bypass universe dispatch or admit a nested envelope.
            return false;
        }
    }
    return true;
}

ServerClientContext::ServerClientContext(ConstructionToken, Root& root, ConnectionId clientId,
                                         std::optional<HostAddress> remoteAddress,
                                         NetCompatibilityRules netRules, Uuid playerUuid,
                                         String playerName, String shipSpecies, bool canBecomeAdmin,
                                         WorldChunks initialShipChunks, StringSet validShipSpecies,
                                         String account)
    : root_(root),
      clientId_(clientId),
      remoteAddress_(std::move(remoteAddress)),
      netRules_(netRules),
      playerUuid_(std::move(playerUuid)),
      playerName_(std::move(playerName)),
      account_(std::move(account)),
      shipSpecies_(std::move(shipSpecies)),
      validShipSpecies_(std::move(validShipSpecies)),
      canBecomeAdmin_(canBecomeAdmin),
      shipChunks_(std::move(initialShipChunks)),
      rpc_(root.logger()) {}

std::expected<std::shared_ptr<ServerClientContext>, StarException>
ServerClientContext::create(Root& root, ConnectionId clientId,
                            std::optional<HostAddress> remoteAddress,
                            NetCompatibilityRules netRules, Uuid playerUuid, String playerName,
                            String shipSpecies, bool canBecomeAdmin, WorldChunks initialShipChunks,
                            StringSet validShipSpecies, String account) {
    auto context =
        std::make_shared<ServerClientContext>(ConstructionToken{}, root, clientId,
                                              std::move(remoteAddress), netRules,
                                              std::move(playerUuid), std::move(playerName),
                                              std::move(shipSpecies), canBecomeAdmin,
                                              std::move(initialShipChunks),
                                              std::move(validShipSpecies), std::move(account));
    if (auto initialized = context->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return context;
}

std::expected<void, StarException> ServerClientContext::initialize_() {
    if (auto upgradeHandler =
            rpc_.register_handler("ship.applyShipUpgrades",
                                  [&self = *this](
                                      Json const& args) -> std::expected<Json, StarException> {
                                      std::lock_guard lock(self.mutex_);
                                      std::expected<bool, StarException> applied;
                                      self.netState_.shipUpgrades.update(
                                          [&](ShipUpgrades& upgrades) {
                                              applied = upgrades.apply(args);
                                              return applied && *applied;
                                          });
                                      if (!applied)
                                          return std::unexpected(std::move(applied.error()));
                                      return Json(true);
                                  });
        !upgradeHandler)
        return upgradeHandler;

    if (auto speciesHandler =
            rpc_.register_handler("ship.setShipSpecies",
                                  [&self = *this](
                                      Json const& species) -> std::expected<Json, StarException> {
                                      auto newSpecies = species.as<String>();
                                      if (!newSpecies)
                                          return std::unexpected(std::move(newSpecies.error()));
                                      if (!self.validShipSpecies_.contains(*newSpecies)) {
                                          if (auto logged =
                                                  self.root_.logger()
                                                      .warn("ServerClientContext: <User: {}> tried "
                                                            "to set "
                                                            "unknown ship species '{}'",
                                                            self.playerName_, *newSpecies);
                                              !logged)
                                              return std::unexpected(std::move(logged.error()));
                                          return Json(false);
                                      }
                                      self.set_ship_species(std::move(*newSpecies));
                                      return Json(true);
                                  });
        !speciesHandler)
        return speciesHandler;

    if (auto containerHandler =
            rpc_.register_handler("world.containerPutItems",
                                  [&self = *this](
                                      Json const& args) -> std::expected<Json, StarException> {
                                      auto itemsJson = args.get("items");
                                      if (!itemsJson)
                                          return itemsJson;
                                      auto items = itemsJson->array_ptr();
                                      if (!items)
                                          return std::unexpected(std::move(items.error()));
                                      List<ItemDescriptor> overflow;
                                      overflow.reserve((*items)->size());
                                      for (auto const& item : **items) {
                                          auto descriptor = ItemDescriptor::create(item);
                                          if (!descriptor)
                                              return std::unexpected(std::move(descriptor.error()));
                                          overflow.push_back(std::move(*descriptor));
                                      }
                                      if (auto world = self.player_world()) {
                                          if (auto executed = world->execute_action(
                                                  [&](WorldServerThread&, WorldServer& server)
                                                      -> std::expected<void, StarException> {
                                                      // The world lock serializes membership changes. An action that waited
                                                      // through a warp/disconnect must not operate on the previous world.
                                                      if (self.player_world() != world ||
                                                          !server.has_client(self.client_id()))
                                                          return {};
                                                      auto entityId =
                                                          args.get<std::int64_t>("entityId");
                                                      if (!entityId)
                                                          return std::unexpected(
                                                              std::move(entityId.error()));
                                                      if (auto container = as<ContainerEntity>(
                                                              server.entity(*entityId))) {
                                                          auto itemDatabase =
                                                              server.root()
                                                                  .content()
                                                                  .get<ItemDatabase>();
                                                          if (!itemDatabase)
                                                              return std::unexpected(
                                                                  std::move(itemDatabase.error()));
                                                          auto remaining = overflow.begin();
                                                          for (auto& descriptor : overflow) {
                                                              auto item =
                                                                  (*itemDatabase)
                                                                      ->item(std::move(descriptor));
                                                              if (!item)
                                                                  return std::unexpected(
                                                                      std::move(item.error()));
                                                              auto added = container->add_items(
                                                                  std::move(*item));
                                                              if (!added)
                                                                  return std::unexpected(
                                                                      std::move(added.error()));
                                                              auto result = added->result();
                                                              if (!result)
                                                                  return std::unexpected(
                                                                      std::move(result.error()));
                                                              if (*result && **result)
                                                                  *remaining++ =
                                                                      (**result)->descriptor();
                                                          }
                                                          overflow.erase(remaining, overflow.end());
                                                      }
                                                      return {};
                                                  });
                                              !executed)
                                              return std::unexpected(std::move(executed.error()));
                                      }
                                      return Json(overflow.transformed(
                                          std::mem_fn(&ItemDescriptor::to_json)));
                                  });
        !containerHandler)
        return containerHandler;

    if (auto flagHandler =
            rpc_.register_handler("universe.setFlag",
                                  [&self = *this](
                                      Json const& args) -> std::expected<Json, StarException> {
                                      auto flagName = args.as<String>();
                                      if (!flagName)
                                          return std::unexpected(std::move(flagName.error()));
                                      if (auto world = self.player_world()) {
                                          if (auto executed = world->execute_action(
                                                  [&](WorldServerThread&, WorldServer& server)
                                                      -> std::expected<void, StarException> {
                                                      if (self.player_world() != world ||
                                                          !server.has_client(self.client_id()))
                                                          return {};
                                                      return server.universe_settings()->set_flag(
                                                          *flagName);
                                                  });
                                              !executed)
                                              return std::unexpected(std::move(executed.error()));
                                      }
                                      return Json();
                                  });
        !flagHandler)
        return flagHandler;

    return netState_.initialize();
}

ConnectionId ServerClientContext::client_id() const {
    return clientId_;
}

std::optional<HostAddress> const& ServerClientContext::remote_address() const {
    return remoteAddress_;
}

Uuid const& ServerClientContext::player_uuid() const {
    return playerUuid_;
}

String const& ServerClientContext::player_name() const {
    return playerName_;
}

String const& ServerClientContext::account() const {
    return account_;
}

String ServerClientContext::ship_species() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return shipSpecies_;
}

bool ServerClientContext::can_become_admin() const {
    return canBecomeAdmin_;
}

NetCompatibilityRules ServerClientContext::net_rules() const {
    return netRules_;
}

String ServerClientContext::descriptive_name() const {
    auto hostName = remoteAddress_ ? Star::to_string(*remoteAddress_) : "local";
    return Star::format("'{}' <{}> ({})", playerName_, clientId_, hostName);
}

std::expected<void, StarException>
ServerClientContext::register_rpc_handlers(JsonRpcHandlers const& handlers) {
    std::lock_guard lock(rpcMutex_);
    return rpc_.register_handlers(handlers);
}

CelestialCoordinate ServerClientContext::ship_coordinate() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return netState_.shipCoordinate.get();
}

void ServerClientContext::set_ship_coordinate(CelestialCoordinate coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    netState_.shipCoordinate.set(coordinate);
}

SystemLocation ServerClientContext::ship_location() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return shipSystemLocation_;
}

void ServerClientContext::set_ship_location(SystemLocation location) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    shipSystemLocation_ = std::move(location);
}

std::optional<std::pair<WarpAction, WarpMode>> ServerClientContext::orbit_warp_action() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return netState_.orbitWarpAction.get();
}

void ServerClientContext::set_orbit_warp_action(
    std::optional<std::pair<WarpAction, WarpMode>> warpAction) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (netState_.orbitWarpAction.get() != warpAction)
        netState_.orbitWarpAction.push(std::move(warpAction));
}

bool ServerClientContext::is_admin() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return netState_.isAdmin.get();
}

void ServerClientContext::set_admin(bool admin) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    netState_.isAdmin.set(admin);
}

bool ServerClientContext::server_debug() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return serverDebug_;
}

void ServerClientContext::set_server_debug(bool serverDebug) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    serverDebug_ = serverDebug;
}

EntityDamageTeam ServerClientContext::team() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return netState_.team.get();
}

void ServerClientContext::set_team(EntityDamageTeam team) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    netState_.team.set(team);
}

ShipUpgrades ServerClientContext::ship_upgrade_seed() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto const& current = netState_.shipUpgrades.get();
    ShipUpgrades seed;
    seed.shipLevel = current.shipLevel;
    seed.maxFuel = current.maxFuel;
    seed.crewSize = current.crewSize;
    seed.fuelEfficiency = current.fuelEfficiency;
    seed.shipSpeed = current.shipSpeed;
    return seed;
}

float ServerClientContext::ship_speed() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return netState_.shipUpgrades.get().shipSpeed;
}

void ServerClientContext::set_ship_upgrades(ShipUpgrades upgrades) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (netState_.shipUpgrades.get() != upgrades)
        netState_.shipUpgrades.push(std::move(upgrades));
}

void ServerClientContext::commit_ship_structure_upgrades(ShipUpgrades const& seed,
                                                         ShipUpgrades const& staged) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    netState_.shipUpgrades.update([&](ShipUpgrades& current) {
        auto shipLevel = std::max(current.shipLevel, staged.shipLevel);
        auto crewSize = std::max(current.crewSize, staged.crewSize);
        // A world action runs without the context lock. The more recent writer
        // wins for replacement fields; grow-only fields can safely be merged.
        auto sameFloat = [](float left, float right) {
            return std::bit_cast<std::uint32_t>(left) == std::bit_cast<std::uint32_t>(right);
        };
        auto maxFuel = current.maxFuel == seed.maxFuel ? staged.maxFuel : current.maxFuel;
        auto fuelEfficiency = sameFloat(current.fuelEfficiency, seed.fuelEfficiency)
                                  ? staged.fuelEfficiency
                                  : current.fuelEfficiency;
        auto shipSpeed =
            sameFloat(current.shipSpeed, seed.shipSpeed) ? staged.shipSpeed : current.shipSpeed;
        auto capabilityCount = current.capabilities.size();
        for (auto const& capability : staged.capabilities)
            current.capabilities.add(capability);
        bool changed = current.shipLevel != shipLevel || current.crewSize != crewSize ||
                       current.maxFuel != maxFuel ||
                       !sameFloat(current.fuelEfficiency, fuelEfficiency) ||
                       !sameFloat(current.shipSpeed, shipSpeed) ||
                       current.capabilities.size() != capabilityCount;
        current.shipLevel = shipLevel;
        current.crewSize = crewSize;
        current.maxFuel = maxFuel;
        current.fuelEfficiency = fuelEfficiency;
        current.shipSpeed = shipSpeed;
        return changed;
    });
}

void ServerClientContext::set_ship_species(String species) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    shipSpecies_ = std::move(species);
}

WorldChunks ServerClientContext::ship_chunks() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return shipChunks_;
}

void ServerClientContext::update_ship_chunks(WorldChunks newShipChunks) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    WorldStorage::accumulate_world_chunks_update(shipChunksUpdate_, shipChunks_, newShipChunks);
    shipChunks_ = std::move(newShipChunks);
}

std::expected<void, StarException> ServerClientContext::read_update(ByteArray const& data) {
    // Handlers run synchronously; never take the context data lock into one.
    std::lock_guard lock(rpcMutex_);
    return rpc_.receive(data.span());
}

std::expected<void, StarException> ServerClientContext::stage_update_() {
    // A sender can hold the universe lock. A running handler can be waiting
    // for a world that needs that lock: leave its replies for the next send.
    if (pendingRpc_.empty()) {
        std::unique_lock rpcLock(rpcMutex_, std::try_to_lock);
        if (rpcLock && rpc_.has_pending()) {
            auto replies = rpc_.send();
            if (!replies)
                return std::unexpected(std::move(replies.error()));
            pendingRpc_ = std::move(*replies);
        }
    }

    std::lock_guard lock(mutex_);
    auto net = netState_.group.write_net_state(netVersion_, netRules_);
    if (!net)
        return std::unexpected(std::move(net.error()));
    if (pendingRpc_.empty() && shipChunksUpdate_.empty() && customChunksUpdate_.empty() &&
        net->first.empty())
        return {};

    DataStreamBuffer frame;
    if (auto written = frame.write(pendingRpc_); !written)
        return written;
    // Only one length-prefixed chunk payload needs scratch space, even when
    // several large worlds change together. Keep all source maps until commit.
    DataStreamBuffer scratch;
    auto writeChunks = [&](WorldChunks const& chunks) -> std::expected<void, StarException> {
        scratch.clear();
        if (!chunks.empty()) {
            if (auto written = scratch.write(chunks); !written)
                return written;
        }
        return frame.write(scratch.data());
    };
    if (auto written = writeChunks(shipChunksUpdate_); !written)
        return written;
    if (netRules_.version() >= 15) {
        if (auto written = frame.write_vlq_u(customChunksUpdate_.size()); !written)
            return std::unexpected(std::move(written.error()));
        for (auto const& [name, chunks] : customChunksUpdate_) {
            if (auto written = frame.write(name); !written)
                return written;
            if (auto written = writeChunks(chunks); !written)
                return written;
        }
    }
    if (auto written = frame.write(net->first); !written)
        return written;

    // Publish the complete packet before consuming its sources. Updates made
    // after this point accumulate independently, including during a retry.
    stagedUpdate_ = std::make_shared<ClientContextUpdatePacket>(frame.take_data());
    pendingRpc_.clear();
    shipChunksUpdate_.clear();
    customChunksUpdate_.clear();
    netVersion_ = net->second;
    return {};
}

void ServerClientContext::set_system_world(
    std::shared_ptr<SystemWorldServerThread> systemWorldThread) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    // The previous thread may join a worker during destruction. Keep it in
    // the argument until the context lock has been released.
    systemWorldThread_.swap(systemWorldThread);
}

std::shared_ptr<SystemWorldServerThread> ServerClientContext::system_world() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return systemWorldThread_;
}

void ServerClientContext::clear_system_world() {
    set_system_world({});
}

void ServerClientContext::set_player_world(std::shared_ptr<WorldServerThread> worldThread) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (worldThread_ == worldThread)
        return;

    worldThread_.swap(worldThread);
    auto id = worldThread_ ? worldThread_->world_id() : WorldId{};
    if (netState_.playerWorldId.get() != id)
        netState_.playerWorldId.push(std::move(id));
}

std::shared_ptr<WorldServerThread> ServerClientContext::player_world() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return worldThread_;
}

WorldId ServerClientContext::player_world_id() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return netState_.playerWorldId.get();
}

void ServerClientContext::clear_player_world() {
    set_player_world({});
}

void ServerClientContext::set_sub_world(ClientSubWorldId subWorldId,
                                        std::shared_ptr<WorldServerThread> worldThread) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (worldThread) {
        subWorldThreads_[subWorldId].swap(worldThread);
    } else if (auto it = subWorldThreads_.find(subWorldId); it != subWorldThreads_.end()) {
        it->second.swap(worldThread);
        subWorldThreads_.erase(it);
    }
}

std::shared_ptr<WorldServerThread>
ServerClientContext::sub_world(ClientSubWorldId subWorldId) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return subWorldThreads_.value(subWorldId);
}

bool ServerClientContext::has_sub_world(ClientSubWorldId subWorldId) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return subWorldThreads_.contains(subWorldId);
}

void ServerClientContext::clear_sub_world(ClientSubWorldId subWorldId) {
    set_sub_world(subWorldId, {});
}

List<ClientSubWorldId> ServerClientContext::sub_worlds() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return subWorldThreads_.keys();
}

WarpToWorld ServerClientContext::player_return_warp() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return returnWarp_;
}

void ServerClientContext::set_player_return_warp(WarpToWorld warp) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    returnWarp_ = std::move(warp);
}

WarpToWorld ServerClientContext::player_revive_warp() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return reviveWarp_;
}

void ServerClientContext::set_player_revive_warp(WarpToWorld warp) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    reviveWarp_ = std::move(warp);
}

std::expected<ServerClientContext::CustomWorldSource, StarException>
ServerClientContext::custom_world_requested(String const& name) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (worldRequestsRetired_)
        return std::unexpected(StarException("Client disconnected"));
    if (auto world = customWorlds_.find_ref(name))
        return world->get().chunks;
    if (worldRequests_.contains(name))
        return std::unexpected(map_diagnostic_error("Entry with key '{}' already present.",
                                                    "Client custom world request already pending",
                                                    name));
    auto [promise, keeper] = RpcPromise<WorldChunksSnapshot>::make_pair();
    auto id = ++nextWorldRequestId_;
    worldRequests_.try_emplace(name, PendingWorldRequest{id, std::move(keeper)});
    return CustomWorldRequest{id, std::move(promise)};
}

std::expected<void, StarException> ServerClientContext::fail_world_request(String const& name,
                                                                           std::uint64_t requestId,
                                                                           String reason) {
    RpcPromiseKeeper<WorldChunksSnapshot> keeper;
    {
        std::unique_lock locker(mutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        auto request = worldRequests_.find(name);
        if (request == worldRequests_.end() || request->second.id != requestId)
            return {};
        keeper = std::move(request->second.keeper);
        worldRequests_.erase(request);
    }
    return keeper.fail(std::move(reason));
}

std::expected<void, StarException> ServerClientContext::custom_world_received(String name,
                                                                              WorldChunks chunks) {
    WorldChunksSnapshot snapshot;
    std::optional<PendingWorldRequest> request;
    bool duplicate = false;
    {
        std::unique_lock locker(mutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        if (worldRequestsRetired_)
            return {};
        auto world = customWorlds_.find(name);
        duplicate = world != customWorlds_.end();
        if (!duplicate)
            world = customWorlds_
                        .try_emplace(std::move(name),
                                     CustomWorld{
                                         std::make_shared<WorldChunks const>(std::move(chunks))})
                        .first;
        request = worldRequests_.try_extract_value(world->first);
        if (request && !duplicate)
            snapshot = world->second.chunks;
    }
    // Only the owner of the extracted keeper can settle it. If an update
    // already populated the cache, reject the duplicate without replacing it.
    if (duplicate) {
        auto error = map_diagnostic_error("Entry with key '{}' already present.",
                                          "Client custom world response already cached", name);
        if (request) {
            auto failed = request->keeper.fail(String(std::string_view(error.what())));
            if (!failed)
                return std::unexpected(
                    error.with_related(failed.error(), "Settling duplicate world response failed"));
        }
        return std::unexpected(std::move(error));
    }
    if (request)
        return request->keeper.fulfill(std::move(snapshot));
    return {};
}

std::expected<void, StarException> ServerClientContext::fail_world_requests() {
    StringMap<PendingWorldRequest> requests;
    {
        std::unique_lock locker(mutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        worldRequestsRetired_ = true;
        requests.swap(worldRequests_);
    }
    std::optional<StarException> firstError;
    for (auto&& [name, request] : requests) {
        auto failed = request.keeper.fail("Client disconnected");
        if (!failed && !firstError)
            firstError = std::move(failed.error());
    }
    if (firstError)
        return std::unexpected(std::move(*firstError));
    return {};
}

ServerClientContext::WorldChunksSnapshot
ServerClientContext::custom_world_chunks(String const& name) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto world = customWorlds_.find_ref(name))
        return world->get().chunks;
    return {};
}

void ServerClientContext::accumulate_custom_world_update_(String const& name,
                                                          WorldChunks const& previous,
                                                          WorldChunks const& current) {
    if (netRules_.version() < 15)
        return;
    if (auto pending = customChunksUpdate_.find_ref(name)) {
        WorldStorage::accumulate_world_chunks_update(pending->get(), previous, current);
    } else {
        auto delta = WorldStorage::get_world_chunks_update(previous, current);
        if (!delta.empty())
            customChunksUpdate_.try_emplace(name, std::move(delta));
    }
}

void ServerClientContext::publish_custom_world_chunks_(String name, WorldChunksSnapshot& snapshot,
                                                       std::optional<bool> active,
                                                       WorldChunksSnapshot const& source) {
    static WorldChunks const emptyChunks{};
    auto position = customWorlds_.find(name);
    if (position == customWorlds_.end()) {
        accumulate_custom_world_update_(name, source ? *source : emptyChunks, *snapshot);
        customWorlds_.try_emplace(std::move(name),
                                  CustomWorld{std::move(snapshot), active.value_or(false)});
    } else {
        auto& world = position->second;
        accumulate_custom_world_update_(name, *world.chunks, *snapshot);
        world.chunks.swap(snapshot);
        if (active)
            world.active = *active;
    }
}

void ServerClientContext::update_custom_world_chunks(String name, WorldChunks newWorldChunks,
                                                     std::optional<bool> active) {
    auto snapshot = std::make_shared<WorldChunks const>(std::move(newWorldChunks));
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    publish_custom_world_chunks_(std::move(name), snapshot, active, {});
}

std::expected<void, StarException>
ServerClientContext::activate_custom_world(String name, WorldChunks newWorldChunks,
                                           WorldChunksSnapshot const& source) {
    auto snapshot = std::make_shared<WorldChunks const>(std::move(newWorldChunks));
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (worldRequestsRetired_)
        return std::unexpected(StarException("Client disconnected"));
    // Cleanup may have removed the inactive cache while the producer was starting.
    // The original snapshot still supplies the baseline, including removed keys.
    publish_custom_world_chunks_(std::move(name), snapshot, true, source);
    return {};
}

void ServerClientContext::set_custom_world_active(String const& name, bool active) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto world = customWorlds_.find_ref(name))
        world->get().active = active;
}

List<String> ServerClientContext::custom_worlds() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return customWorlds_.keys();
}

std::expected<void, StarException> ServerClientContext::clean_inactive_custom_worlds() {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    for (auto it = customWorlds_.begin(); it != customWorlds_.end();) {
        if (it->second.active || customChunksUpdate_.contains(it->first)) {
            ++it;
            continue;
        }
        if (auto logged = root_.logger().info("Removing inactive custom world '{}' for client '{}'",
                                              it->first, playerUuid_.hex());
            !logged)
            return logged;
        it = customWorlds_.erase(it);
    }
    return {};
}

std::expected<void, StarException> ServerClientContext::load_server_data(Json const& store) {
    auto coordinateData = store.get("shipCoordinate");
    if (!coordinateData)
        return std::unexpected(std::move(coordinateData.error()));
    auto coordinate = CelestialCoordinate::create(*coordinateData);
    if (!coordinate)
        return std::unexpected(std::move(coordinate.error()));
    auto locationData = store.get("systemLocation");
    if (!locationData)
        return std::unexpected(std::move(locationData.error()));
    auto location = json_to_system_location(*locationData);
    if (!location)
        return std::unexpected(std::move(location.error()));
    auto admin = store.get<bool>("isAdmin");
    if (!admin)
        return std::unexpected(std::move(admin.error()));
    auto teamData = store.get("team");
    if (!teamData)
        return std::unexpected(std::move(teamData.error()));
    auto team = EntityDamageTeam::create(*teamData);
    if (!team)
        return std::unexpected(std::move(team.error()));
    auto reviveData = store.get("reviveWarp");
    if (!reviveData)
        return std::unexpected(std::move(reviveData.error()));
    auto revive = WarpToWorld::create(*reviveData);
    if (!revive)
        return std::unexpected(std::move(revive.error()));
    auto returnData = store.get("returnWarp");
    if (!returnData)
        return std::unexpected(std::move(returnData.error()));
    auto returnWarp = WarpToWorld::create(*returnData);
    if (!returnWarp)
        return std::unexpected(std::move(returnWarp.error()));

    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    netState_.shipCoordinate.set(*coordinate);
    shipSystemLocation_ = std::move(*location);
    netState_.isAdmin.set(*admin);
    netState_.team.set(*team);
    reviveWarp_ = std::move(*revive);
    returnWarp_ = std::move(*returnWarp);
    return {};
}

std::expected<Json, StarException> ServerClientContext::store_server_data() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto location = json_from_system_location(shipSystemLocation_);
    auto teamData = netState_.team.get().to_json();
    if (!teamData)
        return teamData;
    auto revive = reviveWarp_.to_json();
    if (!revive)
        return revive;
    auto returnWarp = returnWarp_.to_json();
    if (!returnWarp)
        return returnWarp;
    return JsonObject{{"shipCoordinate", netState_.shipCoordinate.get().to_json()},
                      {"systemLocation", std::move(location)},
                      {"isAdmin", netState_.isAdmin.get()},
                      {"team", std::move(*teamData)},
                      {"reviveWarp", std::move(*revive)},
                      {"returnWarp", std::move(*returnWarp)}};
}

std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
ServerClientContext::creation_time() const {
    return creationTime_;
}

}  // namespace Star
