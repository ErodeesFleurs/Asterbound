import std;
import star.performance;
import star.algorithm;
import star.bi_map;
import star.byte_array;
import star.casting;
import star.format;
import star.hash;
import star.json;
import star.json_codec;
import star.json_extra;
import star.list;
import star.logging;
import star.map;
import star.net_compatibility;
import star.ordered_map;
import star.random;
import star.rect;
import star.rpc_promise;
import star.set;
import star.string;
import star.uuid;
import star.vector;

import star.collision_block;
import star.damage;
import star.damage_types;
import star.configuration;
import star.content_runtime;
import star.damage_manager;
import star.entity;
import star.entity_factory;
import star.entity_map;
import star.entity_message_promise_queue;
import star.game_timers;
import star.game_types;
import star.humanoid;
import star.interpolation_tracker;
import star.liquid_types;
import star.lua_components;
import star.lua;
import star.multi_array;
import star.net_packets;
import star.net_packet_socket;
import star.replica_isolation;
import star.player;
import star.root;
import star.simulation_batches;
import star.simulation_graph;
import star.sky;
import star.tile_damage;
import star.tile_sector_array;
import star.universe_connection;
import star.weather;
import star.world;
import star.world_client_state;
import star.world_scripts;
import star.world_services;
import star.world_server;
import star.world_simulation;
import star.world_storage;
import star.world_structure;
import star.world_template;
import star.world_tiles;

namespace Star {
namespace {

// One player can have two routes into the same world. Their admissions
// remain distinct, but permission changes apply to both while connected.
ConnectionId paired_connection(ConnectionId id) {
    if (id >= MIN_CLIENT_CONNECTION_ID && id <= MAX_CLIENT_CONNECTION_ID)
        return main_to_sub_world_connection_id(id);
    if (id >= MIN_CLIENT_SUB_WORLD_CONNECTION_ID && id <= MAX_CLIENT_SUB_WORLD_CONNECTION_ID)
        return sub_world_to_main_connection_id(id);
    return SERVER_CONNECTION_ID;
}

// Old peers have no world-wide permission bit. Cover common terrain and
// reserved IDs without sending all 65536 IDs; enforcement stays server-side.
constexpr auto LEGACY_PROTECTION = [] {
    std::array<DungeonId, 10 + NO_DUNGEON_ID - FIRST_META_DUNGEON_ID + 1> ids{};
    for (std::size_t i = 0; i < ids.size(); ++i)
        ids[i] = i < 10 ? i : FIRST_META_DUNGEON_ID + i - 10;
    return ids;
}();

void write_net_tile(ServerTile const& tile, NetTile& netTile) {
    netTile.foreground = tile.foreground;
    netTile.foregroundHueShift = tile.foregroundHueShift;
    netTile.foregroundColorVariant = tile.foregroundColorVariant;
    netTile.foregroundMod = tile.foregroundMod;
    netTile.foregroundModHueShift = tile.foregroundModHueShift;
    netTile.background = tile.background;
    netTile.backgroundHueShift = tile.backgroundHueShift;
    netTile.backgroundColorVariant = tile.backgroundColorVariant;
    netTile.backgroundMod = tile.backgroundMod;
    netTile.backgroundModHueShift = tile.backgroundModHueShift;
    netTile.liquid = tile.liquid.net_update();
    netTile.collision = tile.get_collision();
    netTile.blockBiomeIndex = tile.blockBiomeIndex;
    netTile.environmentBiomeIndex = tile.environmentBiomeIndex;
    netTile.dungeonId = tile.dungeonId;
}

void warn_large_create(Entity const& entity, EntityCreatePacket const& packet, ConnectionId owner,
                       ConnectionId recipient) {
    auto type = PerfectEnumMap<ENTITY_TYPE_NAMES>::find_name(packet.entityType).value_or("unknown");
    std::string_view name = entity.trace_name();
    if (auto player = as_ref<Player>(entity))
        name = player->get().identity().name.utf8();
    auto label = ExceptionSummary::prefix(name, 128);
    auto pos = entity.position();
    (void)entity.root().logger().warn("WorldServer: oversized EntityCreate for client {}: type={} "
                                      "id={} owner={} name={:?}{} "
                                      "position=({}, {}) storeData={} bytes firstNetState={} bytes",
                                      recipient, type, packet.entityId, owner, label,
                                      label.size() < name.size() ? "..." : "", pos[0], pos[1],
                                      packet.storeData.size(), packet.firstNetState.size());
}

List<std::shared_ptr<Packet>> wrap_packets(ClientSubWorldId id,
                                           List<std::shared_ptr<Packet>> packets) {
    if (id == MAIN_CLIENT_WORLD_ID)
        return packets;
    return {std::make_shared<ClientSubWorldPackets>(id, std::move(packets))};
}

}  // namespace

WorldServer::WorldReplication::ClientInfo::ClientInfo(ConnectionId clientId,
                                                      InterpolationTracker const& tracker)
    : clientId(clientId),
      origin(OperationOrigin::client(clientId)),
      subWorldId(MAIN_CLIENT_WORLD_ID),
      skyNetVersion(0),
      weatherNetVersion(0),
      pendingForward(false),
      started(false),
      local(false),
      admin(false),
      interpolationTracker(tracker) {}

std::expected<std::shared_ptr<WorldServer::WorldReplication::ClientInfo>, StarException>
WorldServer::WorldReplication::ClientInfo::create(Root& root, ConnectionId clientId,
                                                  InterpolationTracker const& tracker) {
    auto state = WorldClientState::create(root);
    if (!state)
        return std::unexpected(std::move(state.error()));
    auto info = std::make_shared<ClientInfo>(clientId, tracker);
    info->clientState = std::move(*state);
    return info;
}

bool WorldServer::WorldReplication::ClientInfo::masks_protection(DungeonId dungeonId) const {
    return !admin && !permissions.build &&
           !clientState->net_compatibility_rules().supports_world_permissions() &&
           std::ranges::contains(LEGACY_PROTECTION, dungeonId);
}

void WorldServer::WorldReplication::ClientInfo::start_permissions(WorldStartPacket& packet) const {
    if (clientState->net_compatibility_rules().supports_world_permissions())
        packet.permissions = admin ? WorldPermissions{} : permissions;
    else if (!admin && !permissions.build)
        for (auto id : LEGACY_PROTECTION)
            packet.protectedDungeonIds.add(id);
}

void WorldServer::WorldReplication::ClientInfo::set_permission(
    WorldPermissionType permission, bool granted, StableHashSet<DungeonId> const& protectedIds) {
    bool changed = false;
    switch (permission) {
        case WorldPermissionType::Build:
            changed = std::exchange(permissions.build, granted) != granted;
            break;
        case WorldPermissionType::Containers:
            changed = std::exchange(permissions.containers, granted) != granted;
            break;
        case WorldPermissionType::Interact:
            changed = std::exchange(permissions.interact, granted) != granted;
            break;
    }
    if (!changed || admin)
        return;
    // addClient runs after publication but before the first drain. Coalesce
    // changes in the unobserved start packet, never mutate a sent packet.
    // Only fold into an untouched startup pair. If the hook has already
    // queued e.g. tile protection changes, preserve their order instead.
    if (outgoingPackets.size() == 2) {
        if (auto start = as<WorldStartPacket>(outgoingPackets.front())) {
            if (!clientState->net_compatibility_rules().supports_world_permissions())
                start->protectedDungeonIds = protectedIds;
            start_permissions(*start);
            return;
        }
    }
    if (clientState->net_compatibility_rules().supports_world_permissions()) {
        outgoingPackets.push_back(std::make_shared<WorldPermissionsUpdate>(permission, granted));
    } else if (permission == WorldPermissionType::Build) {
        for (auto id : LEGACY_PROTECTION)
            if (!protectedIds.contains(id))
                outgoingPackets.push_back(
                    std::make_shared<UpdateTileProtectionPacket>(id, !granted));
    }
}

bool WorldServer::connection_has_permission(ConnectionId clientId,
                                            WorldPermissionType permission) const {
    if (clientId == SERVER_CONNECTION_ID)
        return true;
    auto client = replication_.clients.find(clientId);
    if (client == replication_.clients.end())
        client = replication_.clients.find(paired_connection(clientId));
    return client != replication_.clients.end() && client->second->allows(permission);
}

void WorldServer::set_connection_has_permission(ConnectionId clientId,
                                                WorldPermissionType permission, bool granted) {
    if (clientId == SERVER_CONNECTION_ID || operation_origin().connection() != SERVER_CONNECTION_ID)
        return;
    for (auto id : {clientId, paired_connection(clientId)}) {
        if (auto client = replication_.clients.find(id); client != replication_.clients.end())
            client->second->set_permission(permission, granted, metadata_.protectedDungeonIds);
    }
}

std::optional<std::reference_wrapper<WorldServer::WorldReplication::ClientInfo const>>
WorldServer::origin_client_(OperationOrigin const& origin) const {
    // Unlike explicit connection queries, a retired route must never fall
    // back to a paired route or a new admission with the same numeric ID.
    auto client = replication_.clients.find(origin.connection());
    if (client == replication_.clients.end() || !origin.same_session(client->second->origin))
        return {};
    return std::cref(*client->second);
}

bool WorldServer::has_world_permission(WorldPermissionType permission) const {
    auto origin = operation_origin();
    if (origin.connection() == SERVER_CONNECTION_ID)
        return true;
    auto client = origin_client_(origin);
    return client && client->get().allows(permission);
}

bool WorldServer::can_interact_with(Entity const& target) const {
    auto sender = operation_origin();
    if (sender.connection() == SERVER_CONNECTION_ID)
        return true;
    auto client = origin_client_(sender);
    if (!client)
        return false;
    if (client->get().allows(WorldPermissionType::Interact))
        return true;
    auto owner = origin_client_(target.operation_origin());
    return owner && !owner->get().allows(WorldPermissionType::Interact);
}

bool WorldServer::WorldReplication::ClientInfo::needs_damage_notification(
    RemoteDamageNotification const& rdn) const {
    if (clientId == connection_for_entity(rdn.sourceEntityId) ||
        clientId == connection_for_entity(rdn.damageNotification.targetEntityId))
        return true;

    if (clientSlavesNetVersion.contains(rdn.damageNotification.targetEntityId))
        return true;

    if (clientState->window().contains(Vec2I::floor(rdn.damageNotification.position)))
        return true;

    return false;
}

void WorldServer::WorldReplication::unsubscribe_(ConnectionId client, Sector sector) {
    auto it = subscriptions.find(sector);
    if (it == subscriptions.end())
        return;
    it->second.observers.remove(client);
    if (it->second.observers.empty())
        subscriptions.erase(it);
    else
        it->second.open.reset();
}

std::expected<void, StarException> WorldServer::WorldReplication::update_interest(
    ClientInfo& client, ByteArray const& delta, EntityMap const& entities,
    ServerTileSectorArray const& tiles, PacketFailure& failure) {
    if (auto read = client.clientState->read_delta(delta); !read) {
        failure = PacketFailure::Peer;
        return read;
    }
    HashSet<Sector> next;
    for (auto const& region : client.clientState->monitoring_regions(entities)) {
        if (auto added = tiles.append_valid_sectors(region, next); !added)
            return added;
    }
    for (auto sector : client.activeSectors)
        if (!next.contains(sector))
            unsubscribe_(client.clientId, sector);
    for (auto sector : next) {
        if (client.activeSectors.contains(sector))
            continue;
        auto& subscription = subscriptions[sector];
        subscription.open.reset();
        subscription.observers.add(client.clientId);
        client.pendingSectors.add(sector);
    }
    client.activeSectors = std::move(next);
    return {};
}

std::expected<bool, StarException> WorldServer::WorldReplication::admit(
    WorldServer& world, ConnectionId clientId, Vec2F const& playerStart, bool isLocal, bool isAdmin,
    NetCompatibilityRules netRules, ClientSubWorldId subWorldId, WorldPermissions permissions) {
    auto settings = world.serverConfig_.query(isLocal ? String("interpolationSettings.local")
                                                      : String("interpolationSettings.normal"));
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto tracker = InterpolationTracker::create(world.root(), *settings);
    if (!tracker)
        return std::unexpected(std::move(tracker.error()));
    tracker->update(world.worldState_.elapsed());

    auto info = ClientInfo::create(world.root(), clientId, *tracker);
    if (!info)
        return std::unexpected(std::move(info.error()));
    auto const& clientInfo = *info;
    clientInfo->subWorldId = subWorldId;
    clientInfo->local = isLocal;
    clientInfo->admin = isAdmin;
    auto paired = clients.find(paired_connection(clientId));
    clientInfo->permissions = paired == clients.end() ? permissions : paired->second->permissions;
    clientInfo->clientState->set_net_compatibility_rules(netRules);

    auto weatherLayer =
        world.worldState_.worldTemplate->weather_layer_at(Vec2I::floor(playerStart));
    if (!weatherLayer)
        return std::unexpected(std::move(weatherLayer.error()));
    if (auto layer = *weatherLayer)
        clientInfo->weatherDomain = layer->get().domain;

    auto worldStartPacket = std::make_shared<WorldStartPacket>();
    auto templateDataResult = world.worldState_.worldTemplate->store();
    if (!templateDataResult)
        return std::unexpected(std::move(templateDataResult.error()));
    auto& templateData = worldStartPacket->templateData = std::move(*templateDataResult);
    // this makes it possible to use custom InstanceWorlds without clients having the mod that adds their dungeon:
    auto primaryDungeon = templateData.opt_query<String>("worldParameters.primaryDungeon");
    if (!primaryDungeon)
        return std::unexpected(std::move(primaryDungeon.error()));
    bool maskDungeon = static_cast<bool>(std::move(*primaryDungeon));
    if (maskDungeon) {
        auto configuration = world.root().configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        auto compatibilitySetting = (*configuration)->get_path("compatibility.customDungeonWorld");
        if (!compatibilitySetting)
            return std::unexpected(std::move(compatibilitySetting.error()));
        auto compatibilityEnabled = std::move(*compatibilitySetting).opt<bool>();
        if (!compatibilityEnabled)
            return std::unexpected(std::move(compatibilityEnabled.error()));
        maskDungeon = static_cast<bool>(std::move(*compatibilityEnabled).value_or(false));
    }
    if (maskDungeon) {
        auto updatedTemplate =
            worldStartPacket->templateData.set_path("worldParameters.primaryDungeon", "testarena");
        if (!updatedTemplate)
            return std::unexpected(std::move(updatedTemplate.error()));
        worldStartPacket->templateData = std::move(*updatedTemplate);
    }

    auto skyDelta = world.worldState_.sky->write_update(0, netRules);
    if (!skyDelta)
        return std::unexpected(std::move(skyDelta.error()));
    std::tie(worldStartPacket->skyData, clientInfo->skyNetVersion) = std::move(*skyDelta);
    auto weatherDelta =
        world.weather_for_domain_(clientInfo->weatherDomain)->write_update(0, netRules);
    if (!weatherDelta)
        return std::unexpected(std::move(weatherDelta.error()));
    std::tie(worldStartPacket->weatherData, clientInfo->weatherNetVersion) =
        std::move(*weatherDelta);
    worldStartPacket->playerStart = playerStart;
    worldStartPacket->playerRespawn = world.metadata_.playerStart;
    worldStartPacket->respawnInWorld = world.metadata_.respawnInWorld;
    worldStartPacket->worldProperties = world.metadata_.worldProperties;
    worldStartPacket->propertyWorld = world.world_id();
    worldStartPacket->dungeonIdGravity = world.metadata_.dungeonIdGravity;
    worldStartPacket->dungeonIdBreathable = world.metadata_.dungeonIdBreathable;
    worldStartPacket->protectedDungeonIds = world.metadata_.protectedDungeonIds;
    clientInfo->start_permissions(*worldStartPacket);
    worldStartPacket->clientId = clientId;
    worldStartPacket->localInterpolationMode = isLocal;

    auto structureData = world.metadata_.centralStructure.store();
    if (!structureData)
        return std::unexpected(std::move(structureData.error()));
    clientInfo->outgoingPackets.reserve(2);
    clientInfo->outgoingPackets.push_back(std::move(worldStartPacket));
    clientInfo->outgoingPackets.push_back(
        std::make_shared<CentralStructureUpdatePacket>(std::move(*structureData)));

    // addClient observes the fully initialized client and its startup packet queue.
    // Keep ownership across callbacks so a replacement can never share this identity.
    if (auto published = clients.add(clientId, clientInfo); !published)
        return std::unexpected(std::move(published.error()));
    ++membershipRevision;

    for (auto const& [name, script] : world.scripts_.contexts) {
        auto invoked = recover_lua_script_error(script->invoke("addClient", clientId, isLocal));
        if (!invoked) {
            // Withdraw only this admission. A compensating Lua hook cannot undo
            // side effects and could act on a replacement that the script installed.
            auto current = clients.find(clientId);
            if (current != clients.end() && current->second == clientInfo) {
                for (auto sector : clientInfo->activeSectors)
                    unsubscribe_(clientId, sector);
                clientInfo->detached = true;
                clients.erase(current);
                ++membershipRevision;
            }
            return std::unexpected(std::move(invoked.error()));
        }
    }

    return true;
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::WorldReplication::disconnect(ConnectionId clientId, ClientInfo& info) {
    for (auto route = replies.begin(); route != replies.end();) {
        auto const& reply = route->second;
        if (reply.expectedSender != clientId) {
            if (std::holds_alternative<ClientEntityReply>(reply.destination) &&
                std::get<ClientEntityReply>(reply.destination).requester == clientId)
                route = replies.erase(route);
            else
                ++route;
            continue;
        }

        auto destination = std::move(route->second.destination);
        route = replies.erase(route);
        if (std::holds_alternative<ClientEntityReply>(destination)) {
            auto const& target = std::get<ClientEntityReply>(destination);
            if (auto requester = clients.value(target.requester))
                requester->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(String(
                                                                      "Client disconnected")),
                                                                  target.requestUuid));
        } else if (auto failed =
                       std::get<RpcPromiseKeeper<Json>>(destination).fail("Client disconnected");
                   !failed) {
            return std::unexpected(std::move(failed.error()));
        }
    }

    auto packets = std::move(info.outgoingPackets);
    auto subWorldId = info.subWorldId;
    for (auto sector : info.activeSectors)
        unsubscribe_(clientId, sector);
    info.detached = true;
    clients.remove(clientId);
    ++membershipRevision;
    promises.discard_if([clientId](auto const& key) { return key.first == clientId; });

    packets.push_back(std::make_shared<WorldStopPacket>("Removed"));
    return wrap_packets(subWorldId, std::move(packets));
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::WorldReplication::take_packets(WorldServer& world, ConnectionId clientId) {
    auto found = clients.get(clientId);
    if (!found)
        return std::unexpected(std::move(found.error()));
    auto& client = *found->get();
    // Finish the entity traversal before detaching. Preserve the ordered
    // reply prefix and WorldStop just as for an inbound packet failure.
    if (client.invalidPlayer)
        return world.remove_client(clientId);
    client.queuedDeltaBytes = 0;
    return wrap_packets(client.subWorldId, std::move(client.outgoingPackets));
}

Uuid WorldServer::WorldReplication::register_reply(RandomService& random,
                                                   PendingEntityReply reply) {
    while (true) {
        Uuid uuid(random);
        if (replies.try_emplace(uuid, std::move(reply)).second)
            return uuid;
    }
}

std::expected<void, StarException> WorldServer::WorldReplication::drain_replies(Logger& logger) {
    return promises.drain(logger, [this](std::pair<ConnectionId, Uuid> const& key,
                                         std::expected<Json, String> reply) {
        // Disconnect invalidates registrations before the id can be reused.
        if (auto client = clients.find(key.first); client != clients.end())
            client->second->outgoingPackets.push_back(
                std::make_shared<EntityMessageResponsePacket>(std::move(reply), key.second));
    });
}

void WorldServer::WorldReplication::ClientInfo::forget_replica(EntityId id) {
    if (clientSlavesNetVersion.remove(id))
        outgoingPackets.push_back(std::make_shared<EntityDestroyPacket>(id, ByteArray{}, false));
}

bool WorldServer::WorldReplication::ClientInfo::admit_delta(std::size_t bytes) {
    if (local || !bytes)
        return true;
    // Only full creates can use the large transfer slot. Leave the other
    // half of the ordinary queue for creates, tile changes and messages.
    constexpr auto LIMIT = UniverseConnectionServer::SendLimits{}.hardLimitBytes / 2;
    constexpr std::size_t OVERHEAD = 32;
    auto available = LIMIT - queuedDeltaBytes;
    if (available < OVERHEAD || bytes > available - OVERHEAD)
        return false;
    queuedDeltaBytes += bytes + OVERHEAD;
    return true;
}

std::expected<void, StarException> WorldServer::WorldReplication::retire_entity(Entity& entity,
                                                                                bool andDie) {
    // Final deltas obey the same protocol and baseline partition as live
    // updates. Nothing survives this retirement, even on a failed write.
    HashMap<std::pair<NetCompatibilityRules, std::uint64_t>, std::shared_ptr<EntityDestroyPacket>>
        finals;
    auto id = entity.entity_id();
    for (auto const& [connection, client] : clients) {
        client->oversizedRetries.remove(id);
        auto version = client->clientSlavesNetVersion.find_ref(id);
        if (!version)
            continue;
        auto rules =
            client->clientState->net_compatibility_rules().with_sub_world_retirement(false);
        auto key = std::pair{rules, version->get()};
        std::shared_ptr<EntityDestroyPacket> packet;
        if (auto cached = finals.find(key); cached != finals.end()) {
            packet = cached->second;
        } else {
            auto final = entity.write_net_state(key.second, rules);
            if (!final) {
                if (!entity.is_slave() || !recoverable_replica_error(final.error()))
                    return std::unexpected(std::move(final.error()));
                if (auto logged =
                        entity.root()
                            .logger()
                            .warn_exception("WorldServer: discarding invalid final replica state",
                                            with_entity_context(std::move(final.error()), entity,
                                                                "finalNetState"));
                    !logged)
                    return logged;
                packet = std::make_shared<EntityDestroyPacket>(id, ByteArray{}, false);
            } else {
                packet = std::make_shared<EntityDestroyPacket>(id, std::move(final->first), andDie);
            }
            if (clients.size() > 1)
                finals.insert(key, packet);
        }
        if (client->admit_delta(packet->finalNetState.size())) {
            client->outgoingPackets.push_back(std::move(packet));
            client->clientSlavesNetVersion.remove(id);
        } else {
            client->forget_replica(id);
        }
    }

    return {};
}

std::expected<void, StarException>
WorldServer::WorldReplication::queue_damage(DamageManager& damage) {
    for (auto& remoteHitRequest : damage.pull_remote_hit_requests()) {
        auto owner = remoteHitRequest.destination_connection();
        if (!owner)
            return std::unexpected(WorldServerException("Hit request has no owning connection"));
        auto destination = clients.get(*owner);
        if (!destination)
            return std::unexpected(std::move(destination.error()));
        destination->get()->outgoingPackets.push_back(
            std::make_shared<HitRequestPacket>(std::move(remoteHitRequest)));
    }

    for (auto& remoteDamageRequest : damage.pull_remote_damage_requests()) {
        auto owner = remoteDamageRequest.destination_connection();
        if (!owner)
            return std::unexpected(WorldServerException("Damage request has no owning connection"));
        auto destination = clients.get(*owner);
        if (!destination)
            return std::unexpected(std::move(destination.error()));
        destination->get()->outgoingPackets.push_back(
            std::make_shared<DamageRequestPacket>(std::move(remoteDamageRequest)));
    }

    for (auto& notification : damage.pull_remote_damage_notifications()) {
        // Each connection owns its packet. Defer one destination so the last
        // recipient can take the original payload after all visibility checks.
        std::optional<std::reference_wrapper<ClientInfo>> last;
        for (auto const& pair : clients) {
            if (!pair.second->needs_damage_notification(notification))
                continue;
            if (last)
                last->get().outgoingPackets.push_back(
                    std::make_shared<DamageNotificationPacket>(notification));
            last = std::ref(*pair.second);
        }
        if (last)
            last->get().outgoingPackets.push_back(
                std::make_shared<DamageNotificationPacket>(std::move(notification)));
    }
    return {};
}

std::optional<std::reference_wrapper<WorldServer::WorldReplication::Changes>>
WorldServer::WorldReplication::changes_(Sector sector) {
    auto it = subscriptions.find(sector);
    if (it == subscriptions.end())
        return {};
    auto& subscription = it->second;
    // Fan out once on the first edit. A change in membership or the first
    // reader closes this epoch; lagging readers retain their own reference.
    auto open = subscription.open.lock();
    if (!open || open->sealed) {
        open = std::make_shared<Changes>();
        subscription.open = open;
        for (auto id : subscription.observers)
            clients.get(id).value().get()->pendingChanges.push_back(open);
    }
    return std::ref(*open);
}

void WorldServer::WorldReplication::queue_tile(ServerTileSectorArray const& tiles,
                                               Vec2I const& pos) {
    if (!subscriptions.empty())
        if (auto changes = changes_(tiles.sector_for(pos)))
            changes->get().tiles.add(pos);
}

void WorldServer::WorldReplication::queue_tile_damage(ServerTileSectorArray const& tiles,
                                                      Vec2I const& pos, TileLayer layer) {
    if (!subscriptions.empty())
        if (auto changes = changes_(tiles.sector_for(pos)))
            changes->get().damage.add({pos, layer});
}

void WorldServer::WorldReplication::queue_liquid(ServerTileSectorArray const& tiles,
                                                 Vec2I const& pos) {
    if (!subscriptions.empty())
        if (auto changes = changes_(tiles.sector_for(pos)))
            changes->get().liquids.add(pos);
}

std::expected<void, StarException>
WorldServer::WorldReplication::flush(WorldServer& world, ContentSnapshot const& content, float dt) {
    bool const sendRemoteUpdates = entityUpdateTimer.wrap_tick(dt);
    std::optional<Vec2I> activeRegionPad;
    Batch batch;
    for (auto const& [id, client] : clients) {
        // Evaluate visibility after generation and removal, not in the pre-weather pass.
        auto regions = client->clientState->monitoring_regions(*world.worldState_.entities);
        for (auto const& region : regions) {
            if (!activeRegionPad) {
                auto pad = world.serverConfig_.get<Vec2I>("playerActiveRegionPad");
                if (!pad)
                    return std::unexpected(std::move(pad.error()));
                activeRegionPad = *pad;
            }
            if (auto active = world.persistence_.signal_region(region.padded(*activeRegionPad),
                                                               world.generatingDungeon_,
                                                               WorldStorage::Interest::Monitored);
                !active)
                return std::unexpected(std::move(active.error()));
        }
        // Dungeon activation can synchronously load tiles; ordinary activation
        // only queues future generation and refreshes sector TTLs.
        if (world.generatingDungeon_)
            batch = Batch{};
        if (auto queued = queue_update(world, content, id, sendRemoteUpdates, regions, batch);
            !queued)
            return queued;
    }

    // Each observer sees all pending senders. Only consume after the complete pass.
    for (auto& [id, client] : clients)
        client->pendingForward = false;
    return {};
}

std::expected<void, StarException>
WorldServer::WorldReplication::queue_update(WorldServer& world, ContentSnapshot const& content,
                                            ConnectionId clientId, bool sendRemoteUpdates,
                                            List<RectI> const& monitoringRegions, Batch& batch) {
    auto clientEntry = clients.get(clientId);
    if (!clientEntry)
        return std::unexpected(std::move(clientEntry.error()));
    auto const& clientInfo = clientEntry->get();
    if (!batch.step) {
        batch.batches = world.motionBatches_;
        batch.step = std::make_shared<StepUpdatePacket>(world.worldState_.elapsed());
        for (auto const& [id, sender] : clients)
            if (sender->pendingForward)
                batch.forwarding.push_back(id);
    }
    clientInfo->outgoingPackets.push_back(batch.step);

    std::optional<String> weatherDomain;
    auto clientWindow = clientInfo->clientState->window();
    if (clientWindow.is_empty()) {
        weatherDomain = clientInfo->weatherDomain;
    } else {
        auto weatherLayer = world.worldState_.worldTemplate->weather_layer_at(
            Vec2I::floor(clientInfo->clientState->window_center()));
        if (!weatherLayer)
            return std::unexpected(std::move(weatherLayer.error()));
        if (auto layer = *weatherLayer) {
            weatherDomain = layer->get().domain;
        }
    }
    bool weatherDomainChanged = weatherDomain != clientInfo->weatherDomain;
    if (weatherDomainChanged) {
        clientInfo->weatherDomain = weatherDomain;
        clientInfo->weatherNetVersion = 0;
    }

    auto runEnvironment = world.should_run_this_step_(UpdateTiming::Environment);
    if (!runEnvironment)
        return std::unexpected(std::move(runEnvironment.error()));
    if (*runEnvironment || weatherDomainChanged) {
        ByteArray skyDelta;
        auto skyDeltaResult =
            world.worldState_.sky->write_update(clientInfo->skyNetVersion,
                                                clientInfo->clientState->net_compatibility_rules());
        if (!skyDeltaResult)
            return std::unexpected(std::move(skyDeltaResult.error()));
        std::tie(skyDelta, clientInfo->skyNetVersion) = std::move(*skyDeltaResult);

        ByteArray weatherDelta;
        auto weatherDeltaResult =
            world.weather_for_domain_(clientInfo->weatherDomain)
                ->write_update(clientInfo->weatherNetVersion,
                               clientInfo->clientState->net_compatibility_rules());
        if (!weatherDeltaResult)
            return std::unexpected(std::move(weatherDeltaResult.error()));
        std::tie(weatherDelta, clientInfo->weatherNetVersion) = std::move(*weatherDeltaResult);

        if (!skyDelta.empty() || !weatherDelta.empty())
            clientInfo->outgoingPackets.push_back(
                std::make_shared<EnvironmentUpdatePacket>(std::move(skyDelta),
                                                          std::move(weatherDelta)));
    }

    if (auto queued =
            queue_tiles_(*clientInfo, *world.persistence_.storage, *world.worldState_.tiles, batch);
        !queued)
        return queued;
    return queue_entities_(*clientInfo, content, *world.worldState_.entities, sendRemoteUpdates,
                           monitoringRegions, batch);
}

std::expected<void, StarException>
WorldServer::WorldReplication::queue_tiles_(ClientInfo& client, WorldStorage const& storage,
                                            ServerTileSectorArray const& tiles, Batch& batch) {
    for (auto sector : client.pendingSectors.values()) {
        if (!storage.sector_active(sector))
            continue;

        auto snapshot = batch.sectors.find(sector);
        if (snapshot == batch.sectors.end()) {
            auto tileArrayUpdate = std::make_shared<TileArrayUpdatePacket>();
            auto const region = tiles.sector_region(sector);
            tileArrayUpdate->min = region.min();
            Vec2S const shape(region.size());
            if (auto block = tiles.sector_array(sector)) {
                if (auto resized = tileArrayUpdate->array.set_size(shape); !resized)
                    return resized;
                auto const& source = block->get();
                for (std::size_t x = 0; x < shape[0]; ++x) {
                    for (std::size_t y = 0; y < shape[1]; ++y)
                        write_net_tile(source(x, y), tileArrayUpdate->array(x, y));
                }
            } else {
                // The coordinate reader supplies the world's default for a missing block.
                NetTile defaultTile;
                write_net_tile(tiles.tile(region.min()), defaultTile);
                if (auto resized = tileArrayUpdate->array.set_size(shape, defaultTile); !resized)
                    return resized;
            }
            snapshot = batch.sectors.insert(sector, std::move(tileArrayUpdate)).first;
        }

        client.outgoingPackets.push_back(snapshot->second);
        client.pendingSectors.remove(sector);
    }

    // Read live values only once per batch, never retain a packet across
    // ticks. An observer can span multiple subscription epochs for one tile.
    auto publish = [&](Batch::Delta& delta, auto make) {
        if (!delta.packet)
            delta.packet = make();
        if (delta.lastObserver != client.clientId) {
            client.outgoingPackets.push_back(delta.packet);
            delta.lastObserver = client.clientId;
        }
    };
    for (auto const& changes : client.pendingChanges) {
        changes->sealed = true;
        for (auto pos : changes->tiles)
            publish(batch.tiles[pos], [&] {
                auto packet = std::make_shared<TileUpdatePacket>();
                packet->position = pos;
                write_net_tile(tiles.tile(pos), packet->tile);
                return packet;
            });
    }
    for (auto const& changes : client.pendingChanges) {
        for (auto const& key : changes->damage)
            publish(batch.damage[key], [&] {
                auto const& [pos, layer] = key;
                auto const& tile = tiles.tile(pos);
                auto const& damage =
                    layer == TileLayer::Foreground ? tile.foregroundDamage : tile.backgroundDamage;
                return std::make_shared<TileDamageUpdatePacket>(pos, layer, damage);
            });
    }
    for (auto const& changes : client.pendingChanges)
        for (auto pos : changes->liquids)
            publish(batch.liquids[pos], [&] {
                return std::make_shared<TileLiquidUpdatePacket>(pos, tiles.tile(pos)
                                                                         .liquid.net_update());
            });
    client.pendingChanges.clear();

    return {};
}

auto WorldServer::WorldReplication::Batch::visible_entities(
    EntityMap& entities, List<RectI> const& regions,
    std::shared_ptr<Visibility const> const& previous, std::optional<DepartureQuery> departures)
    -> std::expected<std::reference_wrapper<Candidates const>, StarException> {
    // Window order determines hash insertion order, hence create order and
    // the prefix admitted under a remote observer's byte budget.
    SmallList<WindowKey, 2> key;
    key.reserve(regions.size());
    for (auto const& region : regions)
        key.emplace_back(region.min(), region.max());
    auto& view = views[key];
    auto serial = entities.spatial_revision();
    auto changed = [&](Visibility const& current) {
        return departures && !departures->versions.empty() &&
               (!previous || current.handles() != previous->handles());
    };
    auto collectDepartures = [&](Visibility const& current) {
        // Keep the old set's reservation, insertion and erasure order without
        // copying the version map's keys into a temporary list.
        auto& [versions, ids] = *departures;
        ids.reserve(versions.size());
        for (auto id : versions.key_view())
            ids.add(id);
        for (auto handle : current.handles())
            ids.remove(handle.id);
    };
    if (view.visibility && view.checked == serial) {
        // Live owners are shared for this step, but admission is per observer.
        if (view.visibility != previous && changed(*view.visibility))
            collectDepartures(*view.visibility);
        return std::cref(view);
    }

    // Reuse individual camera, player and presence queries even if another
    // window moved. Only a changed ordered set needs another union.
    Visibility next;
    next.windows.reserve(regions.size());
    bool same = previous && previous->windows.size() == regions.size();
    for (std::size_t i = 0; i < regions.size(); ++i) {
        auto const& region = regions[i];
        auto revision = entities.region_revision(RectF(region));
        if (!revision)
            return std::unexpected(std::move(revision.error()));
        auto& window = windows[key[i]];
        if (!window || window->revision != *revision) {
            if (previous && i < previous->windows.size() &&
                previous->windows[i]->region == region &&
                previous->windows[i]->revision == *revision) {
                window = previous->windows[i];
            } else {
                HashSet<std::shared_ptr<Entity>> candidates;
                if (auto collected =
                        entities.for_each_entity(RectF(region),
                                                 [&](auto const& entity)
                                                     -> std::expected<void, StarException> {
                                                     candidates.add(entity);
                                                     return {};
                                                 });
                    !collected)
                    return std::unexpected(std::move(collected.error()));
                auto snapshot = std::make_shared<Window>();
                snapshot->region = region;
                snapshot->revision = *revision;
                snapshot->handles.reserve(candidates.size());
                for (auto const& entity : candidates)
                    snapshot->handles.push_back(entities.handle(entity->entity_id()));
                window = std::move(snapshot);
            }
        }
        same = same && window == previous->windows[i];
        next.windows.emplace_back(window);
    }

    // An invalidated union needs the original pointer-hash traversal, including
    // overlap removal. Finish it on the owner before either reader starts.
    bool const merge = !same && regions.size() > 1;
    HashSet<std::shared_ptr<Entity>> combined;
    if (merge) {
        for (auto const& window : next.windows)
            for (auto handle : window->handles)
                combined.add(entities.resolve(handle));
        next.merged.reserve(combined.size());
        for (auto const& entity : combined)
            next.merged.push_back(entities.handle(entity->entity_id()));
    }

    auto const& current = same ? *previous : next;
    auto const& handles = current.handles();
    auto live = std::move(view.live);
    live.clear();
    live.reserve(handles.size());
    auto resolve = [&] {
        if (merge) {
            for (auto const& entity : std::as_const(combined))
                live.push_back(entity);
        } else {
            for (auto handle : handles)
                live.push_back(std::as_const(entities).resolve(handle));
        }
    };
    bool const diff = !same && changed(current);
    constexpr std::size_t MIN_WAVE = 1024;
    if (diff && handles.size() >= MIN_WAVE && departures->versions.size() >= MIN_WAVE) {
        // Both jobs borrow frozen entries. No registry changes, entity calls,
        // packet assembly or cursor writes until the world owner rejoins.
        enum class Job { Departures, Resolve, Count };
        using R = TickResource;
        static constexpr SystemGraph<Job> GRAPH{{Job::Departures, 0, RESOURCES<R::Entries>,
                                                 RESOURCES<R::Departures>, SystemThread::Worker},
                                                {Job::Resolve, 0,
                                                 RESOURCES<R::Entries, R::Entities>,
                                                 RESOURCES<R::Visibility>, SystemThread::Worker}};
        if (auto prepared = GRAPH.run(batches,
                                      [&](Job job) -> std::expected<void, StarException> {
                                          if (job == Job::Departures)
                                              collectDepartures(current);
                                          else
                                              resolve();
                                          return {};
                                      });
            !prepared)
            return std::unexpected(std::move(prepared.error()));
    } else {
        resolve();
        if (diff)
            collectDepartures(current);
    }
    view.live = std::move(live);
    if (same)
        view.visibility = previous;
    else
        view.visibility = std::make_shared<Visibility>(std::move(next));
    view.checked = serial;
    return std::cref(view);
}

std::expected<void, StarException>
WorldServer::WorldReplication::queue_entities_(ClientInfo& client, ContentSnapshot const& content,
                                               EntityMap& entities, bool sendRemoteUpdates,
                                               List<RectI> const& monitoringRegions, Batch& batch) {
    HashSet<EntityId> departed;
    auto selected =
        batch.visible_entities(entities, monitoringRegions, client.visibility,
                               Batch::DepartureQuery{client.clientSlavesNetVersion, departed});
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto const& current = selected->get().visibility;
    auto const& monitoredEntities = selected->get().live;
    // Subscription membership does not imply a successful create, or that
    // the entity's network fields are unchanged. Always run the cursor pass.
    for (auto id : departed)
        client.forget_replica(id);
    client.visibility = current;

    // Retirement is negotiated at the universe layer; it does not change entity bytes.
    auto netRules = client.clientState->net_compatibility_rules().with_sub_world_retirement(false);
    auto& protocol = batch.protocols[netRules];
    bool const sharing = clients.size() > 1;

    struct Pending {
        Batch::OwnerUpdates& shared;
        std::shared_ptr<EntityUpdateSetPacket> packet;
        List<Batch::Cursor> cursors;
        std::size_t matched = 0;
        bool diverged = false;

        explicit Pending(Batch::OwnerUpdates& owner) : shared(owner) {}

        EntityUpdateSetPacket& assembling(ConnectionId owner) {
            if (!packet)
                packet = std::make_shared<EntityUpdateSetPacket>(owner);
            return *packet;
        }

        // Only a divergent observer needs the group index. Empty writes
        // advanced its cursor but contribute no bytes to either key.
        void diverge() {
            auto prefix = [&](std::size_t count) {
                List<Batch::Cursor> key;
                for (std::size_t i = 0; i < count; ++i) {
                    auto const& row = shared.advances[i];
                    if (row.bytes)
                        key.emplace_back(row.id, row.from);
                }
                return key;
            };
            if (shared.groups.empty())
                shared.groups.insert(prefix(shared.advances.size()), shared.first);
            cursors = prefix(matched);
            diverged = true;
        }

        bool replay(ClientInfo& client, EntityId id, std::uint64_t& version) {
            if (!shared.first || diverged)
                return false;
            if (matched < shared.advances.size()) {
                auto const& row = shared.advances[matched];
                if (row.id == id && row.from == version && client.admit_delta(row.bytes)) {
                    ++matched;
                    version = row.to;
                    return true;
                }
            }
            diverge();
            return false;
        }
    };

    // Keep the original map insertion/iteration order for multiple senders.
    // Populate the flat owner table before borrowing any of its entries.
    bool const sendServer = sendRemoteUpdates || client.local;
    Pending server(protocol.server);
    HashMap<ConnectionId, Pending> updates;
    if (!batch.forwarding.empty()) {
        if (protocol.forwarded.empty())
            for (auto id : batch.forwarding)
                protocol.forwarded[id];
        if (sendServer)
            updates.try_emplace(SERVER_CONNECTION_ID, protocol.server);
        for (auto id : batch.forwarding)
            if (id != client.clientId)
                updates.try_emplace(id, protocol.forwarded[id]);
    }
    auto recipient = [&](ConnectionId owner) -> std::optional<std::reference_wrapper<Pending>> {
        if (batch.forwarding.empty()) {
            if (sendServer && owner == SERVER_CONNECTION_ID)
                return std::ref(server);
            return {};
        }
        return updates.find_ref(owner);
    };
    // Admit only a bounded prefix of new replicas per remote tick. Deferred
    // entities have no baseline; the next live view retries their full state.
    constexpr std::size_t CREATE_BUDGET = 4u << 20;
    std::size_t createBytes = 0;
    auto& cache = protocol.states;
    auto reject = [&](Entity const& entity, StarException error,
                      std::string_view stage) -> std::expected<void, StarException> {
        auto diagnostic = with_entity_context(std::move(error), entity, stage);
        if (!entity.is_slave() || !recoverable_replica_error(diagnostic))
            return std::unexpected(std::move(diagnostic));
        client.forget_replica(entity.entity_id());
        return entity.root()
            .logger()
            .warn_exception(Star::format("WorldServer: skipping replica {} for client {}",
                                         entity.entity_id(), client.clientId),
                            diagnostic);
    };
    for (auto const& monitoredEntity : monitoredEntities) {
        if (performance::ENABLED)
            ++performance::gEntityWork.candidates;
        EntityId entityId = monitoredEntity->entity_id();
        auto owner = connection_for_entity(entityId);
        if (owner && *owner != client.clientId) {
            if (auto version = client.clientSlavesNetVersion.find_ref(entityId)) {
                if (auto pending = recipient(*owner)) {
                    auto& update = pending->get();
                    if (update.replay(client, entityId, version->get()))
                        continue;
                    auto pair = std::make_pair(entityId, version->get());
                    auto i = sharing ? cache.find(pair) : cache.end();
                    if (i == cache.end()) {
                        auto written = monitoredEntity->write_net_state(pair.second, netRules);
                        if (!written) {
                            if (auto skipped = reject(*monitoredEntity, std::move(written.error()),
                                                      "writeNetState");
                                !skipped)
                                return skipped;
                            continue;
                        }
                        if (!sharing) {
                            if (!client.admit_delta(written->first.size())) {
                                client.forget_replica(entityId);
                                continue;
                            }
                            if (!written->first.empty())
                                update.assembling(*owner).deltas[entityId] =
                                    std::move(written->first);
                            version->get() = written->second;
                            continue;
                        }
                        i = cache.insert(pair, std::move(*written)).first;
                    }
                    auto const& [bytes, next] = i->second;
                    if (!client.admit_delta(bytes.size())) {
                        // Never advance an unsent baseline. A later visibility
                        // pass publishes a complete create, not another delta.
                        client.forget_replica(entityId);
                        continue;
                    }
                    if (!update.shared.first) {
                        auto& advances = update.shared.advances;
                        if (advances.empty() && *owner == SERVER_CONNECTION_ID)
                            advances.reserve(client.clientSlavesNetVersion.size());
                        advances.push_back({entityId, bytes.size(), pair.second, next});
                        if (!bytes.empty())
                            update.assembling(*owner).deltas[entityId] = bytes;
                    } else if (!bytes.empty()) {
                        update.cursors.push_back(pair);
                    }
                    version->get() = next;
                }
            } else if ((client.local || createBytes < CREATE_BUDGET) &&
                       !monitoredEntity->master_only()) {
                if (!client.oversizedRetries.empty()) {
                    auto retry = client.oversizedRetries.find(entityId);
                    if (retry != client.oversizedRetries.end()) {
                        if (std::chrono::steady_clock::now() < retry->second)
                            continue;
                        client.oversizedRetries.erase(retry);
                    }
                }
                if (!batch.entityFactory) {
                    auto loaded = content.get<EntityFactory>();
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    batch.entityFactory = std::move(*loaded);
                }

                auto& creates = protocol.creates;
                auto created = creates.find(entityId);
                if (created == creates.end()) {
                    // A failed store must neither publish a partial create nor
                    // advance the observer's version. Preserve full-write order.
                    auto initial = monitoredEntity->write_net_state(0, netRules);
                    if (!initial) {
                        if (auto skipped = reject(*monitoredEntity, std::move(initial.error()),
                                                  "firstNetState");
                            !skipped)
                            return skipped;
                        continue;
                    }
                    auto store = batch.entityFactory->net_store_entity(monitoredEntity, netRules);
                    if (!store) {
                        if (auto skipped =
                                reject(*monitoredEntity, std::move(store.error()), "netStore");
                            !skipped)
                            return skipped;
                        continue;
                    }
                    auto packet =
                        std::make_shared<EntityCreatePacket>(monitoredEntity->entity_type(),
                                                             std::move(*store),
                                                             std::move(initial->first), entityId);
                    created =
                        creates.insert(entityId, std::make_pair(std::move(packet), initial->second))
                            .first;
                }
                auto const& packet = created->second.first;
                if (!client.local &&
                    !PreparedPacketBatch::fits_entity_create(packet->storeData.size(),
                                                             packet->firstNetState.size())) {
                    client.oversizedRetries[entityId] =
                        std::chrono::steady_clock::now() + std::chrono::seconds(5);
                    if (auto logged =
                            monitoredEntity->root()
                                .logger()
                                .warn("WorldServer: skipping oversized EntityCreate {} from owner "
                                      "{} for "
                                      "client {}: store {} bytes, state {} bytes",
                                      entityId, *owner, client.clientId, packet->storeData.size(),
                                      packet->firstNetState.size());
                        !logged)
                        return logged;
                    continue;
                }
                // Include both length prefixes, type, ID and framing allowance.
                auto payloadBytes = packet->storeData.size() + packet->firstNetState.size();
                auto bytes = payloadBytes + 64;
                if (!client.local && createBytes && bytes > CREATE_BUDGET - createBytes) {
                    createBytes = CREATE_BUDGET;
                    continue;
                }
                createBytes += bytes;
                auto registered =
                    client.clientSlavesNetVersion.add(entityId, created->second.second);
                if (!registered)
                    return std::unexpected(with_entity_context(std::move(registered.error()),
                                                               *monitoredEntity, "register"));
                client.outgoingPackets.push_back(packet);
                // Report only admitted remote creates, never budget retries or later deltas.
                constexpr auto DEFAULT_LIMIT =
                    UniverseConnectionServer::SendLimits{}.hardLimitBytes;
                if (!client.local && payloadBytes > DEFAULT_LIMIT)
                    warn_large_create(*monitoredEntity, *packet, *owner, client.clientId);
            }
        }
    }

    auto publish = [&](ConnectionId owner, Pending& update) {
        auto& shared = update.shared;
        if (!shared.first) {
            auto& packet = update.assembling(owner);
            if (!client.local)
                packet.prepare_snapshot(batch.batches);
            if (sharing)
                shared.first = update.packet;
            client.outgoingPackets.push_back(std::move(update.packet));
            return;
        }
        if (!update.diverged) {
            if (update.matched == shared.advances.size()) {
                client.outgoingPackets.push_back(shared.first);
                return;
            }
            // A shorter sequence must not receive the first observer's suffix.
            update.diverge();
        }
        // Equal owner, protocol and ordered nonempty baselines imply identical
        // bytes. Never share mutable packet assembly with another observer.
        auto& groups = shared.groups;
        auto& cursors = update.cursors;
        auto group = groups.find(cursors);
        if (group == groups.end()) {
            auto packet = std::make_shared<EntityUpdateSetPacket>(owner);
            for (auto const& cursor : cursors)
                packet->deltas[cursor.first] = cache.find(cursor)->second.first;
            if (!client.local)
                packet->prepare_snapshot(batch.batches);
            group = groups.insert(std::move(cursors), std::move(packet)).first;
        }
        client.outgoingPackets.push_back(group->second);
    };
    // An empty set is a heartbeat, not a missing update.
    if (batch.forwarding.empty()) {
        if (sendServer)
            publish(SERVER_CONNECTION_ID, server);
    } else {
        for (auto&& [owner, update] : updates)
            publish(owner, update);
    }
    return {};
}

}  // namespace Star
