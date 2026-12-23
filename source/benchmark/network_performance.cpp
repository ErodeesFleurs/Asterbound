#include <benchmark/benchmark.h>

import std;
import star.performance_benchmarks;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.casting;
import star.cellular_liquid;
import star.data_stream;
import star.data_stream_devices;
import star.entity;
import star.entity_factory;
import star.entity_map;
import star.movement_controller;
import star.file;
import star.format;
import star.game_types;
import star.host_address;
import star.json;
import star.list;
import star.liquid_types;
import star.liquids_database;
import star.map;
import star.ordered_set;
import star.set;
import star.net_compatibility;
import star.net_packets;
import star.net_packet_socket;
import star.projectile;
import star.projectile_database;
import star.rect;
import star.root;
import star.tcp;
import star.universe_connection;
import star.vector;
import star.warping;
import star.world_client_state;
import star.tile_sector_array;
import star.world_generation;
import star.world_server;
import star.world_simulation;
import star.world_template;
import star.world_tiles;

namespace Star {

struct WorldServerTestAccess {
    using Replication = WorldServer::WorldReplication;
    static EntityMap& entities(WorldServer& world) {
        return *world.worldState_.entities;
    }

    static std::expected<void, StarException>
    seed_snapshot_liquid_engine(Root& root, WorldServer& world, std::uint64_t seed) {
        // A newly created blank world has generated sectors but has never run
        // simulation. Check both scheduled liquid work and the actual tile data:
        // active_cells() alone does not include pending generation-region visits.
        if (!world.liquidEngine_ || world.current_step() != 0 ||
            world.liquidEngine_->active_cells() != 0)
            return std::unexpected(
                StarException("Snapshot liquid seed requires a world without active simulation"));
        auto sectors = world.worldState_.tiles->loaded_sectors();
        for (auto const& sector : sectors) {
            auto region = world.worldState_.tiles->sector_region(sector);
            for (int x = region.x_min(); x < region.x_max(); ++x) {
                for (int y = region.y_min(); y < region.y_max(); ++y) {
                    auto const& liquid = world.worldState_.tiles->tile(Vec2I(x, y)).liquid;
                    if (liquid.liquid != EMPTY_LIQUID_ID || liquid.level != 0.0f || liquid.source)
                        return std::unexpected(
                            StarException("Snapshot liquid seed would discard generated liquid"));
                }
            }
        }
        auto database = root.content().get<LiquidsDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto liquidWorld = LiquidWorld::create(world);
        if (!liquidWorld)
            return std::unexpected(std::move(liquidWorld.error()));
        auto engine =
            std::make_shared<LiquidCellEngine<LiquidId>>(seed,
                                                         (*database)->liquid_engine_parameters(),
                                                         std::move(*liquidWorld));
        for (auto const& settings : (*database)->all_liquid_settings())
            engine->set_liquid_tick_delta(settings.id, settings.tickDelta);
        // World generation schedules visits even for empty sectors. Replay those
        // visits so replacing the empty engine does not remove the queued scan.
        for (auto const& sector : sectors)
            engine->visit_region(world.worldState_.tiles->sector_region(sector));
        world.liquidEngine_ = std::move(engine);
        return {};
    }
};

namespace {

constexpr unsigned NETWORK_TICKS = 8;
constexpr unsigned NETWORK_ENTITIES = 64;
constexpr float NETWORK_DT = 1.0f / 60.0f;

enum class SnapshotScenario : unsigned { Mixed, Concentrated, Dispersed, FastMoving };

char const* snapshot_scenario_label(SnapshotScenario scenario) {
    switch (scenario) {
        case SnapshotScenario::Mixed:
            return "64 production grenades; 4 presence regions/client; alternating "
                   "overlapping/distant windows; mixed "
                   "legacy/current; High; 60Hz; 8 ticks; TCP consumers untimed";
        case SnapshotScenario::Concentrated:
            return "64 production grenades; 4 presence regions/client; all clients share one "
                   "identical alternating near/far window; mixed legacy/current; High; 60Hz; 8 "
                   "ticks; TCP consumers untimed";
        case SnapshotScenario::Dispersed:
            return "64 production grenades; 4-8 dispersed sites with per-site entity clusters and "
                   "4 "
                   "presence entities/client; per-site alternating near/far windows; mixed "
                   "legacy/current; High; 60Hz; 8 ticks; TCP consumers untimed";
        case SnapshotScenario::FastMoving:
            return "64 production grenades at 600 tiles/s; clients sweep 192 tiles/tick across 4 "
                   "windows; "
                   "4 presence regions/client; mixed legacy/current; High; 60Hz; 8 ticks; TCP "
                   "consumers untimed";
    }
    return "";
}

unsigned snapshot_site_count(unsigned clientCount) {
    return std::min(clientCount, 8u);
}

Vec2I dispersed_site_center(unsigned site) {
    return Vec2I(224 + static_cast<int>(site % 4) * 512, 512 + static_cast<int>(site / 4) * 1024);
}

Vec2F dispersed_entity_position(Vec2I center, unsigned local, unsigned siteEntities) {
    if (local < 4) {
        int dx = static_cast<int>(local % 2) * 12 - 6;
        int dy = static_cast<int>(local / 2) * 12 - 6;
        return Vec2F(static_cast<float>(center.x() + dx), static_cast<float>(center.y() + dy));
    }
    unsigned const k = local - 4;
    int dx = 0;
    int dy = 0;
    if (siteEntities <= 8) {
        dx = k % 2 == 0 ? -52 : 52;
        dy = k / 2 == 0 ? -36 : 36;
    } else if (k < 8) {
        int col = static_cast<int>(k % 4);
        dx = col == 0 ? -52 : col == 1 ? -17 : col == 2 ? 17 : 52;
        dy = k < 4 ? -36 : 36;
    } else {
        unsigned side = (k - 8) % 2;
        unsigned row = ((k - 8) / 2) % 2;
        dx = side == 0 ? -52 : 52;
        dy = row == 0 ? -12 : 12;
    }
    return Vec2F(static_cast<float>(center.x() + dx), static_cast<float>(center.y() + dy));
}

struct SnapshotClient {
    ConnectionId id;
    NetCompatibilityRules rules;
    std::shared_ptr<WorldClientState> state;
    std::unique_ptr<UniverseConnection> sender;
    std::unique_ptr<UniverseConnection> receiver;
    std::unordered_map<EntityId, std::shared_ptr<Entity>> entities;
    unsigned index = 0;
    unsigned site = 0;
};

struct SnapshotFixture {
    std::shared_ptr<WorldServer> world;
    std::vector<SnapshotClient> clients;
    std::vector<EntityId> presence;
    std::uint64_t packets = 0;
    std::uint64_t payloadBytes = 0;
    std::uint64_t creates = 0;
    std::uint64_t destroys = 0;
    std::uint64_t deltas = 0;
    std::uint64_t sectors = 0;
    std::uint64_t liquids = 0;
    std::uint64_t stepPackets = 0;
    std::uint64_t entityUpdatePackets = 0;
    std::uint64_t tileUpdatePackets = 0;
    std::uint64_t otherPackets = 0;
    // Retain source identities through the last consumer of each tick so
    // allocator address reuse cannot be mistaken for packet sharing.
    std::unordered_set<std::shared_ptr<Packet>> sourcePackets;
    std::uint64_t wireEncodeCalls = 0;
    std::uint64_t wireEncodedBytes = 0;
    std::uint64_t clientStateEncodes = 0;
    std::uint64_t clientStateBytes = 0;
    std::uint64_t sourceWireDigest = 14695981039346656037ull;
};

std::expected<std::pair<std::unique_ptr<UniverseConnection>, std::unique_ptr<UniverseConnection>>,
              StarException>
open_snapshot_transport(Root& root, NetCompatibilityRules rules) {
    auto listener = TcpSocket::listen(root.logger(), {HostAddress::localhost(), 0});
    if (!listener)
        return std::unexpected(std::move(listener.error()));
    auto nonblocking = (*listener)->set_non_blocking(true);
    if (!nonblocking)
        return std::unexpected(std::move(nonblocking.error()));
    auto outgoing = TcpSocket::connect_to((*listener)->local_address());
    if (!outgoing)
        return std::unexpected(std::move(outgoing.error()));
    auto ready = (*listener)->wait_for_data(false, std::chrono::steady_clock::now() +
                                                       std::chrono::seconds(2));
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    auto incoming = (*listener)->accept(root.logger());
    if (!incoming)
        return std::unexpected(std::move(incoming.error()));
    if (!*incoming)
        return std::unexpected(
            StarException("Snapshot benchmark loopback connection was not accepted"));
    auto sender = TcpPacketSocket::open(root.logger(), std::move(*outgoing));
    if (!sender)
        return std::unexpected(std::move(sender.error()));
    auto receiver = TcpPacketSocket::open(root.logger(), std::move(*incoming));
    if (!receiver)
        return std::unexpected(std::move(receiver.error()));
    (*sender)->set_net_rules(rules);
    (*receiver)->set_net_rules(rules);
    return std::pair{std::make_unique<UniverseConnection>(std::move(*sender)),
                     std::make_unique<UniverseConnection>(std::move(*receiver))};
}

std::expected<ByteArray, StarException> snapshot_packet_bytes(Packet const& packet,
                                                              NetCompatibilityRules rules) {
    DataStreamBuffer buffer;
    buffer.set_stream_compatibility_version(rules);
    auto written = packet.write(buffer);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return buffer.take_data();
}

bool snapshot_fields_equal(std::shared_ptr<Packet> const& before,
                           std::shared_ptr<Packet> const& after, bool sameBytes) {
    // JSON objects and unordered maps are decoded into new containers. Their
    // traversal order is not a wire round-trip invariant; compare every field.
    if (auto expected = as<WorldStartPacket>(before)) {
        auto actual = as<WorldStartPacket>(after);
        return actual &&
               std::tie(expected->templateData, expected->skyData, expected->weatherData,
                        expected->playerStart, expected->playerRespawn, expected->respawnInWorld,
                        expected->worldProperties, expected->dungeonIdGravity,
                        expected->dungeonIdBreathable, expected->protectedDungeonIds,
                        expected->clientId, expected->localInterpolationMode) ==
                   std::tie(actual->templateData, actual->skyData, actual->weatherData,
                            actual->playerStart, actual->playerRespawn, actual->respawnInWorld,
                            actual->worldProperties, actual->dungeonIdGravity,
                            actual->dungeonIdBreathable, actual->protectedDungeonIds,
                            actual->clientId, actual->localInterpolationMode);
    }
    if (auto expected = as<WorldLayoutUpdatePacket>(before)) {
        auto actual = as<WorldLayoutUpdatePacket>(after);
        return actual && expected->layoutData == actual->layoutData;
    }
    if (auto expected = as<CentralStructureUpdatePacket>(before)) {
        auto actual = as<CentralStructureUpdatePacket>(after);
        return actual && expected->structureData == actual->structureData;
    }
    if (auto expected = as<EntityUpdateSetPacket>(before)) {
        auto actual = as<EntityUpdateSetPacket>(after);
        return actual && expected->forConnection == actual->forConnection &&
               expected->deltas == actual->deltas;
    }
    return sameBytes;
}

void digest_snapshot_source(SnapshotFixture& fixture, SnapshotClient const& client,
                            Packet const& packet, ByteArray const& payload) {
    auto feedInteger = [&](std::uint64_t value) {
        for (unsigned shift = 0; shift < 64; shift += 8)
            fixture.sourceWireDigest =
                (fixture.sourceWireDigest ^ ((value >> shift) & 0xff)) * 1099511628211ull;
    };
    feedInteger(client.id);
    feedInteger(client.rules.version());
    feedInteger(static_cast<unsigned>(packet.type()));
    feedInteger(payload.size());
    for (auto byte : payload)
        fixture.sourceWireDigest =
            (fixture.sourceWireDigest ^ static_cast<unsigned char>(byte)) * 1099511628211ull;
}

// The real TCP codec and UniverseConnection queue are consumers of every world
// packet. Entity creation/deltas additionally run the same factory/state readers
// used by WorldClient, without constructing a fake UniverseClient or renderer.
std::expected<void, StarException> consume_snapshot(Root& root, SnapshotFixture& fixture,
                                                    SnapshotClient& client) {
    auto outgoing = fixture.world->get_outgoing_packets(client.id);
    if (!outgoing)
        return std::unexpected(std::move(outgoing.error()));
    if (outgoing->empty())
        return std::unexpected(StarException("World update produced no snapshot packets"));
    auto queued = client.sender->push(*outgoing);
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    List<std::shared_ptr<Packet>> delivered;
    auto start = std::chrono::steady_clock::now();
    while (delivered.size() < outgoing->size()) {
        auto sent = client.sender->send();
        if (!sent)
            return std::unexpected(std::move(sent.error()));
        auto received = client.receiver->receive();
        if (!received)
            return std::unexpected(std::move(received.error()));
        auto packets = client.receiver->pull();
        if (!packets)
            return std::unexpected(std::move(packets.error()));
        delivered.append_range(std::move(*packets));
        if ((std::chrono::steady_clock::now() - start).count() >
            std::chrono::steady_clock::duration(std::chrono::seconds(2)).count())
            return std::unexpected(StarException("Snapshot benchmark TCP delivery timed out"));
    }
    if (delivered.size() != outgoing->size())
        return std::unexpected(StarException("Snapshot transport changed packet count"));
    auto factory = root.content().get<EntityFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    bool updateSetSeen = false;
    for (std::size_t index = 0; index < delivered.size(); ++index) {
        auto const& packet = delivered[index];
        if (packet->type() != (*outgoing)[index]->type())
            return std::unexpected(StarException("Snapshot transport changed packet ordering"));
        auto before = snapshot_packet_bytes(*(*outgoing)[index], client.rules);
        if (!before)
            return std::unexpected(std::move(before.error()));
        // These are the actual source and delivered serializations performed to
        // verify byte equality and feed the wire digest.
        ++fixture.wireEncodeCalls;
        fixture.wireEncodedBytes += before->size();
        auto after = snapshot_packet_bytes(*packet, client.rules);
        if (!after)
            return std::unexpected(std::move(after.error()));
        ++fixture.wireEncodeCalls;
        fixture.wireEncodedBytes += after->size();
        if (!snapshot_fields_equal((*outgoing)[index], packet, *before == *after))
            return std::unexpected(
                StarException::format("Snapshot TCP payload changed: type={} rules={} index={}",
                                      static_cast<unsigned>(packet->type()), client.rules.version(),
                                      index));
        digest_snapshot_source(fixture, client, *(*outgoing)[index], *before);
        ++fixture.packets;
        fixture.sourcePackets.insert((*outgoing)[index]);
        fixture.payloadBytes += before->size();
        if (auto create = as<EntityCreatePacket>(packet)) {
            if (updateSetSeen || client.entities.contains(create->entityId))
                return std::unexpected(StarException(
                    "Entity creation did not precede update sets or duplicated a visible entity"));
            auto entity =
                (*factory)->net_load_entity(create->entityType, create->storeData, client.rules);
            if (!entity)
                return std::unexpected(std::move(entity.error()));
            auto read = (*entity)->read_net_state(create->firstNetState, 0.0f, client.rules);
            if (!read)
                return std::unexpected(std::move(read.error()));
            client.entities.emplace(create->entityId, std::move(*entity));
            ++fixture.creates;
        } else if (auto update = as<EntityUpdateSetPacket>(packet)) {
            updateSetSeen = true;
            ++fixture.entityUpdatePackets;
            for (auto const& [id, delta] : update->deltas) {
                auto entity = client.entities.find(id);
                if (entity == client.entities.end())
                    return std::unexpected(StarException("Entity delta arrived before creation"));
                auto read = entity->second->read_net_state(delta, 0.0f, client.rules);
                if (!read)
                    return std::unexpected(std::move(read.error()));
                ++fixture.deltas;
            }
        } else if (auto destroy = as<EntityDestroyPacket>(packet)) {
            if (client.entities.erase(destroy->entityId) != 1)
                return std::unexpected(
                    StarException("Entity destroy arrived for an unknown entity"));
            ++fixture.destroys;
        } else if (packet->type() == PacketType::TileArrayUpdate) {
            ++fixture.sectors;
        } else if (packet->type() == PacketType::TileLiquidUpdate) {
            ++fixture.liquids;
        } else if (packet->type() == PacketType::TileUpdate) {
            ++fixture.tileUpdatePackets;
        } else if (packet->type() == PacketType::StepUpdate) {
            ++fixture.stepPackets;
        } else {
            ++fixture.otherPackets;
        }
    }
    return {};
}

std::expected<void, StarException> move_snapshot_window(SnapshotFixture& fixture,
                                                        SnapshotClient& client,
                                                        SnapshotScenario scenario, unsigned phase) {
    RectI window;
    switch (scenario) {
        case SnapshotScenario::Mixed:
            {
                // Original baseline: four heavily overlapping groups alternating between
                // overlapping and distant windows.
                int offset = phase % 2 ? 512 : 0;
                window = RectI::with_size(Vec2I(960 + offset + int(client.id % 4) * 8, 960),
                                          Vec2I(128, 96));
                break;
            }
        case SnapshotScenario::Concentrated:
            {
                // Every client shares the same window, so all share sector/entity work on
                // each tick while still alternating near/far visibility.
                int offset = phase % 2 ? 512 : 0;
                window = RectI::with_size(Vec2I(960 + offset, 960), Vec2I(128, 96));
                break;
            }
        case SnapshotScenario::Dispersed:
            {
                Vec2I center = dispersed_site_center(client.site);
                int offset = phase % 2 ? 160 : 0;
                window = RectI::with_size(Vec2I(center.x() + offset - 64, center.y() - 48),
                                          Vec2I(128, 96));
                break;
            }
        case SnapshotScenario::FastMoving:
            {
                unsigned pathPhase = (phase + client.index % 4) % 4;
                window = RectI::with_size(Vec2I(960 + static_cast<int>(pathPhase) * 192, 960),
                                          Vec2I(128, 96));
                break;
            }
    }
    client.state->set_window(window);
    auto delta = client.state->write_delta();
    if (!delta)
        return std::unexpected(std::move(delta.error()));
    ++fixture.clientStateEncodes;
    fixture.clientStateBytes += delta->size();
    return fixture.world->handle_incoming_packets(client.id,
                                                  {std::make_shared<WorldClientStateUpdatePacket>(
                                                      std::move(*delta))});
}

std::expected<void, StarException> apply_snapshot_liquids(WorldServer& world,
                                                          SnapshotScenario scenario,
                                                          unsigned clientCount, unsigned tick) {
    auto set = [&](Vec2I position) -> std::expected<void, StarException> {
        return world.set_liquid(position, LiquidId(1), 0.5f, 0.5f);
    };
    switch (scenario) {
        case SnapshotScenario::Mixed:
            return set(Vec2I(1024 + static_cast<int>(tick), 1024));
        case SnapshotScenario::Concentrated:
            {
                auto localNear = set(Vec2I(1024 + static_cast<int>(tick), 1024));
                if (!localNear)
                    return localNear;
                return set(Vec2I(1536 + static_cast<int>(tick), 1000));
            }
        case SnapshotScenario::Dispersed:
            {
                unsigned sites = snapshot_site_count(clientCount);
                for (unsigned site = 0; site < sites; ++site) {
                    Vec2I center = dispersed_site_center(site);
                    auto localNear =
                        set(Vec2I(center.x() - 20 + static_cast<int>(tick), center.y()));
                    if (!localNear)
                        return localNear;
                    auto localFar =
                        set(Vec2I(center.x() + 140 + static_cast<int>(tick), center.y()));
                    if (!localFar)
                        return localFar;
                }
                return {};
            }
        case SnapshotScenario::FastMoving:
            for (unsigned phase = 0; phase < 4; ++phase) {
                auto liquid =
                    set(Vec2I(960 + static_cast<int>(phase) * 192 + 48 + static_cast<int>(tick),
                              960 + 48));
                if (!liquid)
                    return liquid;
            }
            return {};
    }
    return {};
}

std::expected<SnapshotFixture, StarException>
prepare_snapshot_fixture(Root& root, unsigned clientCount, SnapshotScenario scenario) {
    SnapshotFixture fixture;
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    auto worldTemplate = WorldTemplate::create(root, Vec2U(2048, 2048));
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    auto storedTemplate = (*worldTemplate)->store();
    if (!storedTemplate)
        return std::unexpected(std::move(storedTemplate.error()));
    auto seededTemplate = storedTemplate->set("seed", Json(std::uint64_t(0x4e4554534e415000)));
    if (!seededTemplate)
        return std::unexpected(std::move(seededTemplate.error()));
    auto deterministicTemplate = WorldTemplate::create(root, *seededTemplate);
    if (!deterministicTemplate)
        return std::unexpected(std::move(deterministicTemplate.error()));
    auto world = WorldServer::create(root, *deterministicTemplate, std::move(*storage));
    if (!world)
        return std::unexpected(std::move(world.error()));
    fixture.world = std::move(*world);
    auto cleanup = make_scope_exit([&] {
        if (fixture.world)
            (void)fixture.world->close();
    });
    auto seededLiquid = WorldServerTestAccess::seed_snapshot_liquid_engine(root, *fixture.world,
                                                                           0x4e45544c49515549ull);
    if (!seededLiquid)
        return std::unexpected(std::move(seededLiquid.error()));
    fixture.world->set_spawning_enabled(false);
    fixture.world->set_tile_protection_enabled(false);
    auto fidelity = fixture.world->set_fidelity(WorldServerFidelity::High);
    if (!fidelity)
        return std::unexpected(std::move(fidelity.error()));
    unsigned const siteCount =
        scenario == SnapshotScenario::Dispersed ? snapshot_site_count(clientCount) : 0;
    if (scenario == SnapshotScenario::Dispersed) {
        for (unsigned site = 0; site < siteCount; ++site) {
            Vec2I center = dispersed_site_center(site);
            auto generated = fixture.world->generate_region(
                RectI(center.x() - 96, center.y() - 80, center.x() + 256, center.y() + 80));
            if (!generated)
                return std::unexpected(std::move(generated.error()));
        }
    } else {
        RectI region = scenario == SnapshotScenario::FastMoving ? RectI(896, 896, 1728, 1152)
                                                                : RectI(896, 896, 1664, 1152);
        auto generated = fixture.world->generate_region(region);
        if (!generated)
            return std::unexpected(std::move(generated.error()));
    }
    auto database = root.content().get<ProjectileDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto config = Json::parse(R"({
    "timeToLive":3600,"power":0,"onlyHitTerrain":true,
    "scripts":[],"periodicActions":[],"actionOnCollide":[],
    "actionOnReap":[],"actionOnHit":[],"actionOnTimeout":[],
    "movementSettings":{"collisionEnabled":false,"gravityEnabled":false,"frictionEnabled":false}
  })");
    if (!config)
        return std::unexpected(std::move(config.error()));
    unsigned const entitiesPerSite = siteCount ? NETWORK_ENTITIES / siteCount : NETWORK_ENTITIES;
    std::vector<std::vector<EntityId>> sitePresence(siteCount);
    for (unsigned i = 0; i < NETWORK_ENTITIES; ++i) {
        auto projectile = (*database)->create_projectile("grenade", *config);
        if (!projectile)
            return std::unexpected(std::move(projectile.error()));
        Vec2F position;
        Vec2F velocity(1, 0);
        if (scenario == SnapshotScenario::Dispersed) {
            unsigned site = i % siteCount;
            position = dispersed_entity_position(dispersed_site_center(site), i / siteCount,
                                                 entitiesPerSite);
        } else {
            position = Vec2F(964 + int(i % 16) * 10, 972 + int(i / 16) * 16);
            if (scenario == SnapshotScenario::FastMoving)
                velocity = Vec2F(600, 0);
        }
        (*projectile)->set_initial_position(position);
        (*projectile)->set_initial_velocity(velocity);
        (*projectile)->set_source_entity(NULL_ENTITY_ID, false);
        auto added = fixture.world->add_entity(*projectile);
        if (!added)
            return std::unexpected(std::move(added.error()));
        if (scenario == SnapshotScenario::Dispersed) {
            unsigned site = i % siteCount;
            if (sitePresence[site].size() < 4)
                sitePresence[site].push_back((*projectile)->entity_id());
        } else if (i < 4) {
            fixture.presence.push_back((*projectile)->entity_id());
        }
    }
    fixture.clients.reserve(clientCount);
    for (unsigned i = 0; i < clientCount; ++i) {
        ConnectionId id = MIN_CLIENT_CONNECTION_ID + i;
        NetCompatibilityRules rules(i % 2 ? LEGACY_VERSION : OPEN_PROTOCOL_VERSION);
        auto added = fixture.world->add_client(id, SpawnTargetPosition(Vec2F(1024, 1024)), false,
                                               false, rules);
        if (!added)
            return std::unexpected(std::move(added.error()));
        if (!*added)
            return std::unexpected(StarException("Snapshot benchmark client was not added"));
        auto state = WorldClientState::create(root);
        if (!state)
            return std::unexpected(std::move(state.error()));
        (*state)->set_net_compatibility_rules(rules);
        unsigned site = 0;
        if (scenario == SnapshotScenario::Dispersed) {
            site = i % siteCount;
            (*state)->set_player(NULL_ENTITY_ID);
            (*state)->set_client_presence_entities(List<EntityId>::from(sitePresence[site]));
        } else {
            (*state)->set_player(fixture.presence[0]);
            (*state)->set_client_presence_entities(List<EntityId>::from(fixture.presence));
        }
        auto transport = open_snapshot_transport(root, rules);
        if (!transport)
            return std::unexpected(std::move(transport.error()));
        fixture.clients.push_back({id,
                                   rules,
                                   std::move(*state),
                                   std::move(transport->first),
                                   std::move(transport->second),
                                   {},
                                   i,
                                   site});
        auto acknowledged =
            fixture.world
                ->handle_incoming_packets(id, {std::make_shared<WorldStartAcknowledgePacket>()});
        if (!acknowledged)
            return std::unexpected(std::move(acknowledged.error()));
        auto moved = move_snapshot_window(fixture, fixture.clients.back(), scenario, 0);
        if (!moved)
            return std::unexpected(std::move(moved.error()));
    }
    auto updated = fixture.world->update(NETWORK_DT);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    for (auto& client : fixture.clients) {
        auto consumed = consume_snapshot(root, fixture, client);
        if (!consumed)
            return std::unexpected(std::move(consumed.error()));
    }
    // Explicitly transfer the live world's checked-close responsibility.
    auto result = std::move(fixture);
    fixture.world.reset();
    return result;
}

void snapshot_visibility(benchmark::State& state, PerformanceBenchmarkSession& session,
                         bool retain) {
    using Replication = WorldServerTestAccess::Replication;
    auto prepared = prepare_snapshot_fixture(session.root, 1, SnapshotScenario::Concentrated);
    if (!prepared)
        return session.fail(state, prepared.error());
    auto& world = *prepared->world;
    auto close = make_scope_exit([&] {
        if (auto closed = world.close(); !closed)
            session.fail(state, closed.error());
    });
    auto& entities = WorldServerTestAccess::entities(world);
    auto mover = as<Projectile>(world.entity(prepared->presence.front()));
    if (!mover)
        return session.fail(state, "Missing visibility probe");
    struct Observer {
        List<RectI> regions;
        std::shared_ptr<Replication::Visibility const> last;
    };
    std::array<Observer, 8> observers;
    for (int i = 0; auto& observer : observers) {
        observer.regions = {{940 + i, 940, 1070 + i, 1040}, {1010, 950, 1150, 1030}};
        ++i;
    }
    // Recompute the same membership from scratch or retain the previous
    // subscriptions. Time index publication too, not transport or scripts.
    bool odd = false;
    std::int64_t visible = 0, reused = 0;
    for (auto _ : state) {
        odd = !odd;
        bool inside = state.range(0) && odd;
        mover->movement_controller().set_position({inside ? 960.f : odd ? 1450.f : 1452.f, 972});
        if (auto updated = entities.update_by_type({}); !updated)
            return session.fail(state, updated.error());
        Replication::Batch batch;
        for (auto& observer : observers) {
            auto view = batch.visible_entities(entities, observer.regions, observer.last);
            if (!view)
                return session.fail(state, view.error());
            auto const& selected = view->get();
            if (selected.live.size() != NETWORK_ENTITIES - 1 + inside ||
                std::ranges::count(selected.live, mover) != int(inside))
                return session.fail(state, "Incorrect movement across overlapping windows");
            visible += selected.live.size();
            reused += selected.visibility == observer.last;
            if (retain)
                observer.last = selected.visibility;
        }
    }
    state.counters["visible"] = double(visible) / state.iterations();
    state.counters["reused"] = double(reused) / state.iterations();
}

void snapshot_many_clients(benchmark::State& state, PerformanceBenchmarkSession& session,
                           SnapshotScenario scenario) {
    auto clientCount = static_cast<unsigned>(state.range(0));
    std::uint64_t packets = 0, payloadBytes = 0, creates = 0, destroys = 0, deltas = 0, sectors = 0,
                  liquids = 0;
    std::uint64_t stepPackets = 0, entityUpdatePackets = 0, tileUpdatePackets = 0, otherPackets = 0;
    std::uint64_t wireEncodeCalls = 0, wireEncodedBytes = 0;
    std::uint64_t clientStateEncodes = 0, clientStateBytes = 0;
    std::uint64_t updateNs = 0, consumeNs = 0;
    std::uint64_t uniquePackets = 0;
    std::optional<std::uint64_t> previousWireDigest;
    std::uint64_t wireDigestChanges = 0;
    state.SetLabel(snapshot_scenario_label(scenario));
    for (auto _ : state) {
        (void)_;
        state.PauseTiming();
        auto prepared = prepare_snapshot_fixture(session.root, clientCount, scenario);
        if (!prepared) {
            session.fail(state, prepared.error());
            break;
        }
        auto& fixture = *prepared;
        auto close = make_scope_exit([&] {
            auto closed = fixture.world->close();
            if (!closed)
                session.fail(state, closed.error());
        });
        bool success = true;
        // Initial world/sector/create delivery is setup. Each measured tick has
        // identical work inputs after reconstructing the complete fixture.
        fixture.packets = fixture.payloadBytes = fixture.creates = fixture.destroys =
            fixture.deltas = fixture.sectors = fixture.liquids = fixture.stepPackets =
                fixture.entityUpdatePackets = fixture.tileUpdatePackets = fixture.otherPackets =
                    fixture.wireEncodeCalls = fixture.wireEncodedBytes =
                        fixture.clientStateEncodes = fixture.clientStateBytes = 0;
        fixture.sourceWireDigest = 14695981039346656037ull;
        fixture.sourcePackets.clear();
        for (unsigned tick = 0; tick < NETWORK_TICKS; ++tick) {
            for (auto& client : fixture.clients) {
                auto moved = move_snapshot_window(fixture, client, scenario, tick);
                if (!moved) {
                    session.fail(state, moved.error());
                    success = false;
                    break;
                }
            }
            if (!success)
                break;
            auto liquid = apply_snapshot_liquids(*fixture.world, scenario, clientCount, tick);
            if (!liquid) {
                session.fail(state, liquid.error());
                success = false;
                break;
            }
            state.ResumeTiming();
            auto updateStart = std::chrono::steady_clock::now();
            auto updated = fixture.world->update(NETWORK_DT);
            benchmark::ClobberMemory();
            auto updateEnd = std::chrono::steady_clock::now();
            state.PauseTiming();
            updateNs += static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(updateEnd - updateStart)
                    .count());
            if (!updated) {
                session.fail(state, updated.error());
                success = false;
                break;
            }
            auto consumeStart = std::chrono::steady_clock::now();
            for (auto& client : fixture.clients) {
                auto consumed = consume_snapshot(session.root, fixture, client);
                if (!consumed) {
                    session.fail(state, consumed.error());
                    success = false;
                    break;
                }
            }
            auto consumeEnd = std::chrono::steady_clock::now();
            uniquePackets += fixture.sourcePackets.size();
            fixture.sourcePackets.clear();
            consumeNs += static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(consumeEnd - consumeStart)
                    .count());
            if (!success)
                break;
        }
        if (success && (!fixture.creates || !fixture.destroys || !fixture.deltas ||
                        !fixture.sectors || !fixture.liquids)) {
            session.fail(state,
                         "Snapshot fixture omitted visibility, delta, sector, or liquid work");
            success = false;
        }
        if (success && fixture.clientStateEncodes !=
                           std::uint64_t(NETWORK_TICKS) * std::uint64_t(clientCount)) {
            session.fail(state, "Snapshot benchmark did not encode every client state update");
            success = false;
        }
        if (success && fixture.wireEncodeCalls != fixture.packets * 2) {
            session.fail(state, "Snapshot benchmark wire encode count disagrees with packet count");
            success = false;
        }
        if (success &&
            (fixture.wireEncodedBytes < fixture.payloadBytes || fixture.clientStateBytes == 0)) {
            session.fail(state,
                         "Snapshot benchmark metrics omitted wire or client-state payload bytes");
            success = false;
        }
        packets += fixture.packets;
        payloadBytes += fixture.payloadBytes;
        creates += fixture.creates;
        destroys += fixture.destroys;
        deltas += fixture.deltas;
        sectors += fixture.sectors;
        liquids += fixture.liquids;
        stepPackets += fixture.stepPackets;
        entityUpdatePackets += fixture.entityUpdatePackets;
        tileUpdatePackets += fixture.tileUpdatePackets;
        otherPackets += fixture.otherPackets;
        wireEncodeCalls += fixture.wireEncodeCalls;
        wireEncodedBytes += fixture.wireEncodedBytes;
        clientStateEncodes += fixture.clientStateEncodes;
        clientStateBytes += fixture.clientStateBytes;
        if (previousWireDigest && *previousWireDigest != fixture.sourceWireDigest)
            ++wireDigestChanges;
        previousWireDigest = fixture.sourceWireDigest;
        auto closed = fixture.world->close();
        close.release();
        if (!closed) {
            session.fail(state, closed.error());
            success = false;
        }
        fixture.clients.clear();
        fixture.world.reset();
        state.ResumeTiming();
        if (!success)
            break;
    }
    state.SetItemsProcessed(state.iterations() * NETWORK_TICKS * clientCount);
    state.counters["packets"] =
        benchmark::Counter(double(packets), benchmark::Counter::kAvgIterations);
    state.counters["payload_bytes"] =
        benchmark::Counter(double(payloadBytes), benchmark::Counter::kAvgIterations);
    state.counters["packets_per_client_tick"] =
        benchmark::Counter(double(packets) / (double(clientCount) * NETWORK_TICKS),
                           benchmark::Counter::kAvgIterations);
    state.counters["payload_bytes_per_tick"] =
        benchmark::Counter(double(payloadBytes) / NETWORK_TICKS,
                           benchmark::Counter::kAvgIterations);
    state.counters["payload_bytes_per_client_tick"] =
        benchmark::Counter(double(payloadBytes) / (double(clientCount) * NETWORK_TICKS),
                           benchmark::Counter::kAvgIterations);
    if (packets != 0)
        state.counters["bytes_per_packet"] = double(payloadBytes) / double(packets);
    state.counters["entity_creates"] =
        benchmark::Counter(double(creates), benchmark::Counter::kAvgIterations);
    state.counters["entity_destroys"] =
        benchmark::Counter(double(destroys), benchmark::Counter::kAvgIterations);
    state.counters["entity_deltas"] =
        benchmark::Counter(double(deltas), benchmark::Counter::kAvgIterations);
    state.counters["sector_packets"] =
        benchmark::Counter(double(sectors), benchmark::Counter::kAvgIterations);
    state.counters["liquid_packets"] =
        benchmark::Counter(double(liquids), benchmark::Counter::kAvgIterations);
    state.counters["step_packets"] =
        benchmark::Counter(double(stepPackets), benchmark::Counter::kAvgIterations);
    state.counters["entity_update_set_packets"] =
        benchmark::Counter(double(entityUpdatePackets), benchmark::Counter::kAvgIterations);
    state.counters["tile_update_packets"] =
        benchmark::Counter(double(tileUpdatePackets), benchmark::Counter::kAvgIterations);
    state.counters["other_packets"] =
        benchmark::Counter(double(otherPackets), benchmark::Counter::kAvgIterations);
    state.counters["unique_source_packets"] =
        benchmark::Counter(double(uniquePackets), benchmark::Counter::kAvgIterations);
    state.counters["verification_encode_calls"] =
        benchmark::Counter(double(wireEncodeCalls), benchmark::Counter::kAvgIterations);
    state.counters["verification_encoded_bytes"] =
        benchmark::Counter(double(wireEncodedBytes), benchmark::Counter::kAvgIterations);
    state.counters["client_state_encodes"] =
        benchmark::Counter(double(clientStateEncodes), benchmark::Counter::kAvgIterations);
    state.counters["client_state_bytes"] =
        benchmark::Counter(double(clientStateBytes), benchmark::Counter::kAvgIterations);
    state.counters["update_ns_per_tick"] =
        benchmark::Counter(double(updateNs) / NETWORK_TICKS, benchmark::Counter::kAvgIterations);
    state.counters["consume_ns_per_tick"] =
        benchmark::Counter(double(consumeNs) / NETWORK_TICKS, benchmark::Counter::kAvgIterations);
    state.counters["observed_tick_ns"] =
        benchmark::Counter(double(updateNs + consumeNs) / NETWORK_TICKS,
                           benchmark::Counter::kAvgIterations);
    if (previousWireDigest) {
        // Split into exactly representable JSON numbers; no canonicalization of
        // source packet bytes or entity/create ordering is performed.
        state.counters["source_wire_last_hi"] = double(*previousWireDigest >> 32);
        state.counters["source_wire_last_lo"] = double(*previousWireDigest & 0xffffffffull);
        state.counters["source_wire_changes"] = double(wireDigestChanges);
    }
}

}  // namespace

std::expected<void, StarException>
register_network_performance_benchmarks(PerformanceBenchmarkSession& session) {
    auto registerScenario = [sessionPtr = &session](char const* name, SnapshotScenario scenario) {
        benchmark::RegisterBenchmark(name,
                                     [sessionPtr, scenario](benchmark::State& state) {
                                         snapshot_many_clients(state, *sessionPtr, scenario);
                                     })
            ->Arg(4)
            ->Arg(16)
            ->Arg(64)
            ->Unit(benchmark::kMillisecond);
    };
    for (bool retain : {false, true})
        benchmark::RegisterBenchmark(retain ? "Network/Visibility/Regional"
                                            : "Network/Visibility/Fresh",
                                     [&session, retain](benchmark::State& state) {
                                         snapshot_visibility(state, session, retain);
                                     })
            ->Arg(0)
            ->Arg(1)
            ->Iterations(128);
    registerScenario("Network/SnapshotManyClients", SnapshotScenario::Mixed);
    registerScenario("Network/SnapshotManyClients/Concentrated", SnapshotScenario::Concentrated);
    registerScenario("Network/SnapshotManyClients/Dispersed", SnapshotScenario::Dispersed);
    registerScenario("Network/SnapshotManyClients/FastMoving", SnapshotScenario::FastMoving);
    return {};
}

}  // namespace Star
