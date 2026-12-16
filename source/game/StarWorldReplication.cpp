import std;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.format;
import star.hash;
import star.json;
import star.json_extra;
import star.list;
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
import star.interpolation_tracker;
import star.liquid_types;
import star.lua_components;
import star.lua;
import star.multi_array;
import star.net_packets;
import star.root;
import star.sky;
import star.tile_damage;
import star.tile_sector_array;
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

std::expected<void, StarException> WorldServer::WorldReplication::ClientInfo::update_interest(
    ByteArray const& delta, EntityMap const& entities, ServerTileSectorArray const& tiles) {
    if (auto read = clientState->read_delta(delta); !read)
        return read;
    auto oldSectors = std::exchange(activeSectors, {});
    for (auto const& region : clientState->monitoring_regions(entities)) {
        if (auto added = tiles.append_valid_sectors(region, activeSectors); !added)
            return added;
    }
    pendingSectors.insert_range(activeSectors.difference(oldSectors));
    return {};
}

std::expected<bool, StarException>
WorldServer::WorldReplication::admit(WorldServer& world, ConnectionId clientId,
                                     Vec2F const& playerStart, bool isLocal, bool isAdmin,
                                     NetCompatibilityRules netRules, ClientSubWorldId subWorldId) {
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
    clientInfo->clientState->set_net_compatibility_rules(netRules);

    auto result51 = world.worldState_.worldTemplate->weather_layer_at(Vec2I::floor(playerStart));
    if (!result51)
        return std::unexpected(std::move(result51.error()));
    if (auto layer = std::move(*result51))
        clientInfo->weatherDomain = layer->get().domain;

    auto worldStartPacket = std::make_shared<WorldStartPacket>();
    auto result52 = world.worldState_.worldTemplate->store();
    if (!result52)
        return std::unexpected(std::move(result52.error()));
    auto& templateData = worldStartPacket->templateData = std::move(*result52);
    // this makes it possible to use custom InstanceWorlds without clients having the mod that adds their dungeon:
    auto result53 = templateData.opt_query_string("worldParameters.primaryDungeon");
    if (!result53)
        return std::unexpected(std::move(result53.error()));
    bool condition57 = static_cast<bool>(std::move(*result53));
    if (condition57) {
        auto result54 = world.root().configuration();
        if (!result54)
            return std::unexpected(std::move(result54.error()));
        auto result55 = std::move(*result54)->get_path("compatibility.customDungeonWorld");
        if (!result55)
            return std::unexpected(std::move(result55.error()));
        auto result56 = std::move(*result55).opt_bool();
        if (!result56)
            return std::unexpected(std::move(result56.error()));
        condition57 = static_cast<bool>(std::move(*result56).value_or(false));
    }
    if (condition57) {
        auto result58 =
            worldStartPacket->templateData.set_path("worldParameters.primaryDungeon", "testarena");
        if (!result58)
            return std::unexpected(std::move(result58.error()));
        worldStartPacket->templateData = std::move(*result58);
    }

    auto result59 = world.worldState_.sky->write_update(0, netRules);
    if (!result59)
        return std::unexpected(std::move(result59.error()));
    std::tie(worldStartPacket->skyData, clientInfo->skyNetVersion) = std::move(*result59);
    auto result60 = world.weather_for_domain_(clientInfo->weatherDomain)->write_update(0, netRules);
    if (!result60)
        return std::unexpected(std::move(result60.error()));
    std::tie(worldStartPacket->weatherData, clientInfo->weatherNetVersion) = std::move(*result60);
    worldStartPacket->playerStart = playerStart;
    worldStartPacket->playerRespawn = world.metadata_.playerStart;
    worldStartPacket->respawnInWorld = world.metadata_.respawnInWorld;
    worldStartPacket->worldProperties = world.metadata_.worldProperties;
    worldStartPacket->dungeonIdGravity = world.metadata_.dungeonIdGravity;
    worldStartPacket->dungeonIdBreathable = world.metadata_.dungeonIdBreathable;
    worldStartPacket->protectedDungeonIds = world.metadata_.protectedDungeonIds;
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
    info.detached = true;
    clients.remove(clientId);
    ++membershipRevision;
    promises.discard_if([clientId](auto const& key) { return key.first == clientId; });

    packets.push_back(std::make_shared<WorldStopPacket>("Removed"));
    return wrap_packets(subWorldId, std::move(packets));
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::WorldReplication::take_packets(ConnectionId clientId) {
    auto found = clients.get(clientId);
    if (!found)
        return std::unexpected(std::move(found.error()));
    auto& client = *found->get();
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

std::expected<void, StarException> WorldServer::WorldReplication::drain_replies() {
    return promises.drain(
        [this](std::pair<ConnectionId, Uuid> const& key, std::expected<Json, String> reply) {
            // Disconnect invalidates registrations before the id can be reused.
            if (auto client = clients.find(key.first); client != clients.end())
                client->second->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::move(reply), key.second));
        });
}

std::expected<void, StarException> WorldServer::WorldReplication::retire_entity(Entity& entity,
                                                                                bool andDie) {
    for (auto const& pair : clients) {
        auto& clientInfo = pair.second;
        if (auto version =
                clientInfo->clientSlavesNetVersion.try_extract_value(entity.entity_id())) {
            auto netRules = clientInfo->clientState->net_compatibility_rules();
            auto result442 = entity.write_net_state(*version, netRules);
            if (!result442)
                return std::unexpected(std::move(result442.error()));
            ByteArray finalDelta = std::move(*result442).first;
            clientInfo->outgoingPackets.push_back(
                std::make_shared<EntityDestroyPacket>(entity.entity_id(), std::move(finalDelta),
                                                      andDie));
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

    for (auto const& remoteDamageNotification : damage.pull_remote_damage_notifications()) {
        for (auto const& pair : clients) {
            if (pair.second->needs_damage_notification(remoteDamageNotification))
                pair.second->outgoingPackets.push_back(
                    std::make_shared<DamageNotificationPacket>(remoteDamageNotification));
        }
    }
    return {};
}

void WorldServer::WorldReplication::queue_tile(ServerTileSectorArray const& tiles,
                                               Vec2I const& pos) {
    if (clients.empty())
        return;
    auto const sector = tiles.sector_for(pos);
    for (auto const& [_, client] : clients) {
        if (client->activeSectors.contains(sector))
            client->pendingTileUpdates.add(pos);
    }
}

void WorldServer::WorldReplication::queue_tile_damage(ServerTileSectorArray const& tiles,
                                                      Vec2I const& pos, TileLayer layer) {
    if (clients.empty())
        return;
    auto const sector = tiles.sector_for(pos);
    for (auto const& [_, client] : clients) {
        if (client->activeSectors.contains(sector))
            client->pendingTileDamageUpdates.add({pos, layer});
    }
}

void WorldServer::WorldReplication::queue_liquid(ServerTileSectorArray const& tiles,
                                                 Vec2I const& pos) {
    if (clients.empty())
        return;
    auto const sector = tiles.sector_for(pos);
    for (auto const& [_, client] : clients) {
        if (client->activeSectors.contains(sector))
            client->pendingLiquidUpdates.add(pos);
    }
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
                auto configured = world.serverConfig_.get("playerActiveRegionPad");
                if (!configured)
                    return std::unexpected(std::move(configured.error()));
                auto pad = json_to_vec2i(*configured);
                if (!pad)
                    return std::unexpected(std::move(pad.error()));
                activeRegionPad = *pad;
            }
            if (auto active = world.signal_region(region.padded(*activeRegionPad)); !active)
                return std::unexpected(std::move(active.error()));
        }
        // Dungeon activation can synchronously load tiles; ordinary activation
        // only queues future generation and refreshes sector TTLs.
        if (world.generatingDungeon_)
            batch.sectors.clear();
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
    auto result394 = clients.get(clientId);
    if (!result394)
        return std::unexpected(std::move(result394.error()));
    auto const& clientInfo = result394->get();
    clientInfo->outgoingPackets.push_back(
        std::make_shared<StepUpdatePacket>(world.worldState_.elapsed()));

    std::optional<String> weatherDomain;
    auto clientWindow = clientInfo->clientState->window();
    if (clientWindow.is_empty()) {
        weatherDomain = clientInfo->weatherDomain;
    } else {
        auto result395 = world.worldState_.worldTemplate->weather_layer_at(
            Vec2I::floor(clientInfo->clientState->window_center()));
        if (!result395)
            return std::unexpected(std::move(result395.error()));
        if (auto layer = std::move(*result395)) {
            weatherDomain = layer->get().domain;
        }
    }
    bool weatherDomainChanged = weatherDomain != clientInfo->weatherDomain;
    if (weatherDomainChanged) {
        clientInfo->weatherDomain = weatherDomain;
        clientInfo->weatherNetVersion = 0;
    }

    auto result397 = world.should_run_this_step_(UpdateTiming::Environment);
    if (!result397)
        return std::unexpected(std::move(result397.error()));
    if (std::move(*result397) || weatherDomainChanged) {
        ByteArray skyDelta;
        auto result398 =
            world.worldState_.sky->write_update(clientInfo->skyNetVersion,
                                                clientInfo->clientState->net_compatibility_rules());
        if (!result398)
            return std::unexpected(std::move(result398.error()));
        std::tie(skyDelta, clientInfo->skyNetVersion) = std::move(*result398);

        ByteArray weatherDelta;
        auto result399 = world.weather_for_domain_(clientInfo->weatherDomain)
                             ->write_update(clientInfo->weatherNetVersion,
                                            clientInfo->clientState->net_compatibility_rules());
        if (!result399)
            return std::unexpected(std::move(result399.error()));
        std::tie(weatherDelta, clientInfo->weatherNetVersion) = std::move(*result399);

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
                    return std::unexpected(std::move(resized.error()));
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
                    return std::unexpected(std::move(resized.error()));
            }
            snapshot = batch.sectors.insert(sector, std::move(tileArrayUpdate)).first;
        }

        client.outgoingPackets.push_back(snapshot->second);
        client.pendingSectors.remove(sector);
    }

    for (auto pos : client.pendingTileUpdates) {
        auto tileUpdate = std::make_shared<TileUpdatePacket>();
        tileUpdate->position = pos;
        write_net_tile(tiles.tile(pos), tileUpdate->tile);

        client.outgoingPackets.push_back(tileUpdate);
    }
    client.pendingTileUpdates.clear();

    for (auto const& [pos, layer] : client.pendingTileDamageUpdates) {
        auto const& tile = tiles.tile(pos);
        auto const& damage =
            layer == TileLayer::Foreground ? tile.foregroundDamage : tile.backgroundDamage;
        client.outgoingPackets.push_back(
            std::make_shared<TileDamageUpdatePacket>(pos, layer, damage));
    }
    client.pendingTileDamageUpdates.clear();

    for (auto pos : client.pendingLiquidUpdates) {
        auto const& tile = tiles.tile(pos);
        client.outgoingPackets.push_back(
            std::make_shared<TileLiquidUpdatePacket>(pos, tile.liquid.net_update()));
    }
    client.pendingLiquidUpdates.clear();

    return {};
}

std::expected<void, StarException>
WorldServer::WorldReplication::queue_entities_(ClientInfo& client, ContentSnapshot const& content,
                                               EntityMap& entities, bool sendRemoteUpdates,
                                               List<RectI> const& monitoringRegions, Batch& batch) {
    HashSet<std::shared_ptr<Entity>> monitoredEntities;
    for (auto const& monitoredRegion : monitoringRegions) {
        auto collected = entities.for_each_entity(RectF(monitoredRegion),
                                                  [&](std::shared_ptr<Entity> const& entity)
                                                      -> std::expected<void, StarException> {
                                                      monitoredEntities.add(entity);
                                                      return {};
                                                  });
        if (!collected)
            return std::unexpected(std::move(collected.error()));
    }

    auto outOfMonitoredRegionsEntities =
        HashSet<EntityId>::from(client.clientSlavesNetVersion.keys());
    for (auto const& monitoredEntity : monitoredEntities)
        outOfMonitoredRegionsEntities.remove(monitoredEntity->entity_id());
    for (auto entityId : outOfMonitoredRegionsEntities) {
        client.outgoingPackets.push_back(
            std::make_shared<EntityDestroyPacket>(entityId, ByteArray(), false));
        client.clientSlavesNetVersion.remove(entityId);
    }

    HashMap<ConnectionId, std::shared_ptr<EntityUpdateSetPacket>> updateSetPackets;
    if (sendRemoteUpdates || client.local) {
        auto result405 =
            updateSetPackets.add(SERVER_CONNECTION_ID,
                                 std::make_shared<EntityUpdateSetPacket>(SERVER_CONNECTION_ID));
        if (!result405)
            return std::unexpected(std::move(result405.error()));
    }
    for (auto const& p : clients) {
        if (p.first != client.clientId && p.second->pendingForward) {
            auto result406 =
                updateSetPackets.add(p.first, std::make_shared<EntityUpdateSetPacket>(p.first));
            if (!result406)
                return std::unexpected(std::move(result406.error()));
        }
    }

    // Retirement is negotiated at the universe layer; it does not change entity bytes.
    auto netRules = client.clientState->net_compatibility_rules().with_sub_world_retirement(false);
    for (auto const& monitoredEntity : monitoredEntities) {
        EntityId entityId = monitoredEntity->entity_id();
        auto owner = connection_for_entity(entityId);
        if (owner && *owner != client.clientId) {
            if (auto version = client.clientSlavesNetVersion.find_ref(entityId)) {
                if (auto updateSetPacket = updateSetPackets.value(*owner)) {
                    auto pair = std::make_pair(entityId, version->get());
                    auto& cache = batch.netStates[netRules];
                    auto i = cache.find(pair);
                    if (i == cache.end()) {
                        auto result407 = monitoredEntity->write_net_state(version->get(), netRules);
                        if (!result407)
                            return std::unexpected(std::move(result407.error()));
                        i = cache.insert(pair, std::move(*result407)).first;
                    }
                    const auto& netState = i->second;
                    if (!netState.first.empty())
                        updateSetPacket->deltas[entityId] = netState.first;
                    version->get() = netState.second;
                }
            } else if (!monitoredEntity->master_only()) {
                if (!batch.entityFactory) {
                    auto loaded = content.get<EntityFactory>();
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    batch.entityFactory = std::move(*loaded);
                }

                // Keep the historical full-state write before the create-store write.
                // Neither may mark the entity known until its create packet is ready.
                auto firstState = monitoredEntity->write_net_state(0, netRules);
                if (!firstState)
                    return std::unexpected(std::move(firstState.error()));
                auto store = batch.entityFactory->net_store_entity(monitoredEntity, netRules);
                if (!store)
                    return std::unexpected(std::move(store.error()));
                auto create =
                    std::make_shared<EntityCreatePacket>(monitoredEntity->entity_type(),
                                                         std::move(*store),
                                                         std::move(firstState->first), entityId);
                auto registered = client.clientSlavesNetVersion.add(entityId, firstState->second);
                if (!registered)
                    return std::unexpected(std::move(registered.error()));
                auto rollback =
                    make_scope_exit([&] { client.clientSlavesNetVersion.remove(entityId); });
                client.outgoingPackets.push_back(std::move(create));
                rollback.release();
            }
        }
    }

    for (auto&& p : updateSetPackets)
        client.outgoingPackets.push_back(std::move(p.second));
    return {};
}

}  // namespace Star
