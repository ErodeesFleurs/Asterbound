#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.casting;
import star.entity_map;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.list;
import star.logging;
import star.lua;
import star.material_types;
import star.net_packets;
import star.object;
import star.object_database;
import star.rect;
import star.root;
import star.string;
import star.vector;
import star.warping;
import star.wire_processor;
import star.wiring;
import star.world;
import star.world_generation;
import star.world_server;
import star.world_storage;
import star.world_services;
import star.world_tiles;

using namespace Star;

namespace {

std::expected<String, StarException>
wired_object_name(ObjectDatabase const& database, WorldServer const& world, Vec2I const& position) {
    // Use a real installed object with both node directions, without replacing its
    // scripts, node configuration, or entity implementation with a test double.
    for (auto const& name : database.all_objects()) {
        auto config = database.get_config(name);
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto inputs = (*config)->config.get<JsonArray>("inputNodes", {});
        if (!inputs)
            return std::unexpected(std::move(inputs.error()));
        if (inputs->empty())
            continue;
        auto outputs = (*config)->config.get<JsonArray>("outputNodes", {});
        if (!outputs)
            return std::unexpected(std::move(outputs.error()));
        if (outputs->empty())
            continue;
        auto placeable = database.can_place_object(world, position, name);
        if (!placeable)
            return std::unexpected(std::move(placeable.error()));
        if (*placeable)
            return name;
    }
    return std::unexpected(StarException(
        "Real assets contain no placeable object with both input and output wire nodes"));
}

void expect_connection(Object const& object, WireDirection direction,
                       WireConnection const& connection, bool present) {
    auto connections = object.connections_for_node({direction, 0});
    ASSERT_TRUE(connections) << connections.error().what();
    EXPECT_EQ(std::ranges::find(*connections, connection) != connections->end(), present);
}

std::expected<void, StarException> prepare_background(WorldServer& world, RectI const& region) {
    if (auto generated = world.generate_region(region); !generated)
        return generated;
    world.set_tile_protection_enabled(false);
    // Let ordinary placement and Object::init find real attachment surfaces.
    for (int y = region.y_min(); y < region.y_max(); ++y) {
        for (int x = region.x_min(); x < region.x_max(); ++x) {
            auto tile = world.modify_server_tile({x, y}, true);
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            if (!*tile)
                return std::unexpected(StarException("Missing wire fixture tile"));
            (*tile)->get().background = STRUCTURE_MATERIAL_ID;
        }
    }
    return {};
}

std::expected<void, StarException> connect(Object& source, Object& target) {
    if (auto output =
            source.add_node_connection({WireDirection::Output, 0}, {target.tile_position(), 0});
        !output)
        return output;
    return target.add_node_connection({WireDirection::Input, 0}, {source.tile_position(), 0});
}

void exercise_network(GameTest& fixture, bool cycle) {
    auto storage = File::ephemeral_file(fixture.root().random());
    ASSERT_TRUE(storage) << storage.error().what();
    auto created = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
    ASSERT_TRUE(created) << created.error().what();
    auto world = *created;
    auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
    world->set_spawning_enabled(false);
    ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::High));
    auto background = prepare_background(*world, RectI::with_size(Vec2I(992, 992), Vec2I(128, 64)));
    ASSERT_TRUE(background) << background.error().what();
    auto database = fixture.root().content().get<ObjectDatabase>();
    ASSERT_TRUE(database) << database.error().what();
    auto name = wired_object_name(**database, *world, Vec2I(1000, 1024));
    ASSERT_TRUE(name) << name.error().what();
    SCOPED_TRACE(name->utf8());
    std::array<std::shared_ptr<Object>, 3> objects;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        auto object =
            (*database)->create_for_placement(*world, *name, Vec2I(1000 + 40 * i, 1024),
                                              Direction::Left, JsonObject{{"unbreakable", true}});
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_NE(*object, nullptr);
        objects[i] = *object;
        ASSERT_GT(objects[i]->node_count(WireDirection::Input), 0u);
        ASSERT_GT(objects[i]->node_count(WireDirection::Output), 0u);
        ASSERT_TRUE(world->add_entity(objects[i]));
    }
    ASSERT_TRUE(connect(*objects[0], *objects[1]));
    ASSERT_TRUE(connect(*objects[1], *objects[2]));
    if (cycle)
        ASSERT_TRUE(connect(*objects[2], *objects[0]));

    // Distinct missing endpoints exercise both recursive direction loops. Their
    // removal is observable proof that update reached loadNetwork, not merely
    // Object::evaluate or an isolated recursive-lambda/helper probe.
    WireConnection missingInput{Vec2I(1100, 1024), 0};
    WireConnection missingOutput{Vec2I(1104, 1024), 0};
    ASSERT_TRUE(objects[1]->add_node_connection({WireDirection::Input, 0}, missingInput));
    ASSERT_TRUE(objects[2]->add_node_connection({WireDirection::Output, 0}, missingOutput));
    expect_connection(*objects[1], WireDirection::Input, missingInput, true);
    expect_connection(*objects[2], WireDirection::Output, missingOutput, true);

    bool removed = false;
    for (unsigned step = 0; step < 128; ++step) {
        auto updated = world->update(0.0f);
        ASSERT_TRUE(updated) << updated.error().what();
        auto inputs = objects[1]->connections_for_node({WireDirection::Input, 0});
        ASSERT_TRUE(inputs) << inputs.error().what();
        auto outputs = objects[2]->connections_for_node({WireDirection::Output, 0});
        ASSERT_TRUE(outputs) << outputs.error().what();
        removed = std::ranges::find(*inputs, missingInput) == inputs->end() &&
                  std::ranges::find(*outputs, missingOutput) == outputs->end();
        if (removed)
            break;
    }
    ASSERT_TRUE(removed);
    for (auto const& object : objects)
        EXPECT_EQ(world->entity(object->entity_id()).get(), object.get());
    expect_connection(*objects[0], WireDirection::Output, {objects[1]->tile_position(), 0}, true);
    expect_connection(*objects[1], WireDirection::Input, {objects[0]->tile_position(), 0}, true);
    expect_connection(*objects[1], WireDirection::Output, {objects[2]->tile_position(), 0}, true);
    expect_connection(*objects[2], WireDirection::Input, {objects[1]->tile_position(), 0}, true);
    if (cycle) {
        expect_connection(*objects[2], WireDirection::Output, {objects[0]->tile_position(), 0},
                          true);
        expect_connection(*objects[0], WireDirection::Input, {objects[2]->tile_position(), 0},
                          true);
    }
}

const GameTestRegistration WIRE_CHAIN("WireProcessor",
                                      "RealWorldChainRetainsLinksAndPrunesMissingEndpoints",
                                      [](GameTest& fixture) { exercise_network(fixture, false); });

const GameTestRegistration WIRE_CYCLE("WireProcessor",
                                      "RealWorldCycleTerminatesAndPrunesMissingEndpoints",
                                      [](GameTest& fixture) { exercise_network(fixture, true); });

const GameTestRegistration WIRE_EDIT_ENTRY_POINTS(
    "WireProcessor", "PacketAndNativeEditsKeepOrderedNotificationsAndReciprocalLinks",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        world.set_spawning_enabled(false);
        Vec2I const outputPosition{1000, 1024}, inputPosition{1040, 1024};
        auto background = prepare_background(world, RectI(992, 992, 1120, 1056));
        ASSERT_TRUE(background) << background.error().what();
        auto database = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto name = wired_object_name(**database, world, outputPosition);
        ASSERT_TRUE(name) << name.error().what();
        SCOPED_TRACE(name->utf8());

        String const traceScript = R"(
            function onNodeConnectionChange()
                local trace = world.getProperty("wireEditTrace", "")
                local input = object.isInputNodeConnected(0) and "i" or "-"
                local output = object.isOutputNodeConnected(0) and "o" or "-"
                world.setProperty("wireEditTrace", trace .. entity.id() .. input .. output .. ";")
            end
        )";
        for (auto const& position : {outputPosition, inputPosition}) {
            auto object = (*database)->create_for_placement(world, *name, position, Direction::Left,
                                                            JsonObject{{"unbreakable", true},
                                                                       {"scripts", JsonArray{}}});
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE(*object);
            ASSERT_TRUE(world.add_entity(*object));

            // A restored object already has an orientation. Fresh placement on the same
            // tile would fail the occupancy check in Object::init and have no tile spaces.
            auto stored = (*object)->disk_store();
            ASSERT_TRUE(stored) << stored.error().what();
            auto overlapping = (*database)->disk_load_object(*stored);
            ASSERT_TRUE(overlapping) << overlapping.error().what();
            ASSERT_TRUE(*overlapping);
            ASSERT_TRUE(world.add_entity(*overlapping));
            for (auto endpoint : {std::ref(**object), std::ref(**overlapping)}) {
                auto script = endpoint.get().eval_script(traceScript);
                ASSERT_TRUE(script) << script.error().what();
            }
        }
        auto outputs = world.at_tile<Object>(outputPosition);
        auto inputs = world.at_tile<Object>(inputPosition);
        ASSERT_TRUE(outputs) << outputs.error().what();
        ASSERT_TRUE(inputs) << inputs.error().what();
        ASSERT_EQ(outputs->size(), 2u);
        ASSERT_EQ(inputs->size(), 2u);

        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        auto joined = world.add_client(CLIENT, SpawnTargetPosition(Vec2F(outputPosition)), true);
        ASSERT_TRUE(joined) << joined.error().what();
        ASSERT_TRUE(*joined);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT,
                                          {std::make_shared<WorldStartAcknowledgePacket>()}));

        std::string connectedTrace;
        for (auto const& input : *inputs) {
            for (auto const& output : *outputs) {
                connectedTrace +=
                    Star::format("{}i-;{}-o;", input->entity_id(), output->entity_id());
            }
        }
        WireConnection const output{outputPosition, 0}, input{inputPosition, 0};
        auto checkLinks = [&](bool connected) {
            for (auto const direction : {WireDirection::Input, WireDirection::Output}) {
                auto const receiving = direction == WireDirection::Input;
                auto const& endpoints = receiving ? *inputs : *outputs;
                auto const& peer = receiving ? output : input;
                List<WireConnection> const expected =
                    connected ? List<WireConnection>{peer} : List<WireConnection>{};
                for (auto const& endpoint : endpoints) {
                    auto links = endpoint->connections_for_node({direction, 0});
                    ASSERT_TRUE(links) << links.error().what();
                    EXPECT_EQ(*links, expected);
                }
            }
        };
        auto packet = std::make_shared<ConnectWirePacket>(output, input);
        for (bool viaPacket : {true, false}) {
            SCOPED_TRACE(viaPacket ? "packet" : "native");
            for (bool duplicate : {false, true}) {
                SCOPED_TRACE(duplicate ? "duplicate" : "first connection");
                ASSERT_TRUE(world.set_property("wireEditTrace", ""));
                auto connected = viaPacket ? world.handle_incoming_packets(CLIENT, {packet})
                                           : world.wire(outputPosition, 0, inputPosition, 0);
                ASSERT_TRUE(connected) << connected.error().what();
                EXPECT_EQ(world.get_property("wireEditTrace"), Json(connectedTrace));
                ASSERT_NO_FATAL_FAILURE(checkLinks(true));
            }

            // Clear from one direction each time: each anchor has one stored edge but each
            // removal still visits every overlapping peer, even after it has lost the edge.
            auto const& endpoints = viaPacket ? *inputs : *outputs;
            auto const& peers = viaPacket ? *outputs : *inputs;
            auto const& position = viaPacket ? inputPosition : outputPosition;
            auto const direction = viaPacket ? WireDirection::Input : WireDirection::Output;
            std::string disconnectedTrace;
            for (auto const& endpoint : endpoints) {
                disconnectedTrace += Star::format("{}--;", endpoint->entity_id());
                for (auto const& peer : peers)
                    disconnectedTrace += Star::format("{}--;", peer->entity_id());
            }
            ASSERT_TRUE(world.set_property("wireEditTrace", ""));
            ASSERT_TRUE(
                world.handle_incoming_packets(CLIENT,
                                              {std::make_shared<
                                                  DisconnectAllWiresPacket>(position,
                                                                            WireNode{direction,
                                                                                     0})}));
            EXPECT_EQ(world.get_property("wireEditTrace"), Json(disconnectedTrace));
            ASSERT_NO_FATAL_FAILURE(checkLinks(false));
        }
    });

class ObservedWireGenerator : public WorldGenerator {
public:
    using WorldGenerator::WorldGenerator;

    std::expected<void, StarException>
    sector_load_level_changed(WorldStorage& storage, Sector const& sector,
                              SectorLoadLevel loadLevel) override {
        auto changed = WorldGenerator::sector_load_level_changed(storage, sector, loadLevel);
        if (changed && loadLevel == SectorLoadLevel::Loaded)
            loadedSectors.push_back(sector);
        return changed;
    }

    std::vector<Sector> loadedSectors;
};

struct PagedWireWorld {
    WorldServer& world;
    WorldStorage& storage;
    ObservedWireGenerator& generator;
    ObjectDatabase const& database;
    String const& objectName;

    WorldStorage::Sector sector_at(Vec2I position) const {
        return storage.sector_for_position(position).value();
    }

    std::expected<std::shared_ptr<Object>, StarException> add(Vec2I position,
                                                              String id = {}) const {
        auto sector = sector_at(position);
        if (storage.sector_load_level(sector) != SectorLoadLevel::Loaded) {
            if (auto loaded = storage.load_sector(sector); !loaded)
                return std::unexpected(std::move(loaded.error()));
        }
        auto object = database.create_for_placement(world, objectName, position, Direction::Left,
                                                    JsonObject{{"unbreakable", true},
                                                               {"keepAlive", false},
                                                               {"scripts", JsonArray{}}});
        if (!object)
            return std::unexpected(std::move(object.error()));
        if (!*object)
            return std::unexpected(StarException("Cannot place wire fixture object"));
        if (!id.empty())
            (*object)->set_unique_id(std::move(id));
        auto entityId = storage.entity_map()->reserve_entity_id();
        if (!entityId)
            return std::unexpected(std::move(entityId.error()));
        if (auto initialized = generator.init_entity(storage, *entityId, *object); !initialized)
            return std::unexpected(std::move(initialized.error()));
        if (auto added = storage.entity_map()->add_entity(*object); !added)
            return std::unexpected(std::move(added.error()));
        return object;
    }

    std::shared_ptr<Object> live(String const& id) const {
        return as<Object>(storage.entity_map()->unique_entity(id));
    }
};

template <typename Callback>
void with_paged_wires(GameTest& fixture, RectI region, Vec2I placementProbe, Callback callback) {
    auto& root = fixture.root();
    auto worldFile = File::ephemeral_file(root.random());
    ASSERT_TRUE(worldFile) << worldFile.error().what();
    Vec2U const size{2048, 2048};
    auto world = WorldServer::create(root, size, std::move(*worldFile));
    ASSERT_TRUE(world) << world.error().what();
    auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
    (*world)->set_spawning_enabled(false);
    auto background = prepare_background(**world, region);
    ASSERT_TRUE(background) << background.error().what();
    auto database = root.content().get<ObjectDatabase>();
    ASSERT_TRUE(database) << database.error().what();
    auto name = wired_object_name(**database, **world, placementProbe);
    ASSERT_TRUE(name) << name.error().what();
    SCOPED_TRACE(name->utf8());

    // Use native WorldStorage (including its real entity serializer and pager)
    // with the native generator against the prepared world for object/Lua init.
    auto storageFile = File::ephemeral_file(root.random());
    ASSERT_TRUE(storageFile) << storageFile.error().what();
    auto generator = std::make_shared<ObservedWireGenerator>(**world);
    auto storage =
        WorldStorage::create((*world)->services(), size, std::move(*storageFile), generator);
    ASSERT_TRUE(storage) << storage.error().what();
    auto closeStorage = make_scope_exit([&] { EXPECT_TRUE((*storage)->close()); });
    PagedWireWorld paged{**world, **storage, *generator, **database, *name};
    WireProcessor processor;
    callback(paged, processor);
}

void set_output(Object& object, bool level) {
    auto script = object.eval_script(level ? String("object.setOutputNodeLevel(0, true)")
                                           : String("object.setOutputNodeLevel(0, false)"));
    ASSERT_TRUE(script) << script.error().what();
    auto output = object.node_state({WireDirection::Output, 0});
    ASSERT_TRUE(output) << output.error().what();
    EXPECT_EQ(*output, level);
}

void expect_input(Object const& object, bool level) {
    auto input = object.node_state({WireDirection::Input, 0});
    ASSERT_TRUE(input) << input.error().what();
    EXPECT_EQ(*input, level);
}

const GameTestRegistration WIRE_RETRY(
    "WireProcessor", "FailedCollectionDoesNotReuseOutputSnapshot", [](GameTest& fixture) {
        Vec2I const sourcePosition{1008, 1008}, targetPosition{1048, 1008};
        with_paged_wires(fixture, RectI(992, 992, 1064, 1024), sourcePosition,
                         [&](PagedWireWorld& paged, WireProcessor& processor) {
                             auto source = paged.add(sourcePosition);
                             ASSERT_TRUE(source) << source.error().what();
                             auto overlapping = paged.add(sourcePosition);
                             ASSERT_TRUE(overlapping) << overlapping.error().what();
                             auto target = paged.add(targetPosition);
                             ASSERT_TRUE(target) << target.error().what();
                             ASSERT_TRUE(connect(**source, **target));
                             WireConnection const invalid{sourcePosition,
                                                          (*source)->node_count(
                                                              WireDirection::Output)};
                             ASSERT_TRUE((*target)->add_node_connection({WireDirection::Input, 0},
                                                                        invalid));
                             // Both possible winners for the shared position start high.
                             // An out-of-range output index reads low without pruning the wire.
                             ASSERT_NO_FATAL_FAILURE(set_output(**source, true));
                             ASSERT_NO_FATAL_FAILURE(set_output(**overlapping, true));
                             class DuplicateTileFailure final : public LogSink {
                             public:
                                 std::expected<void, StarException> log(std::string_view msg,
                                                                        LogLevel level) override {
                                     if (level == LogLevel::Debug &&
                                         msg.starts_with(
                                             "Multiple wire entities share tile position:"))
                                         return std::unexpected(
                                             StarException("duplicate diagnostic unavailable"));
                                     return {};
                                 }
                             };
                             {
                                 auto sink = std::make_shared<DuplicateTileFailure>();
                                 sink->set_level(LogLevel::Debug);
                                 auto& logger = fixture.root().logger();
                                 logger.add_sink(sink);
                                 auto detach = make_scope_exit([&] { logger.remove_sink(sink); });
                                 std::expected<void, StarException> failed;
                                 EXPECT_NONFATAL_FAILURE(failed = processor.process(paged.storage),
                                                         "for_all_entities callback");
                                 ASSERT_FALSE(failed);
                                 EXPECT_TRUE(std::string_view(failed.error().what())
                                                 .contains("duplicate diagnostic unavailable"));
                             }
                             expect_input(**target, false);
                             ASSERT_NO_FATAL_FAILURE(set_output(**overlapping, false));
                             ASSERT_NO_FATAL_FAILURE(set_output(**source, false));
                             auto retried = processor.process(paged.storage);
                             ASSERT_TRUE(retried) << retried.error().what();
                             expect_input(**target, false);
                             expect_connection(**target, WireDirection::Input, invalid, true);

                             ASSERT_NO_FATAL_FAILURE(set_output(**source, true));
                             ASSERT_NO_FATAL_FAILURE(set_output(**overlapping, true));
                             auto next = processor.process(paged.storage);
                             ASSERT_TRUE(next) << next.error().what();
                             expect_input(**target, true);
                         });
    });

const GameTestRegistration WIRE_COLD(
    "WireProcessor", "ColdSectorDiscoversIndependentNetworkAndSamplesEndpointTtls",
    [](GameTest& fixture) {
        Vec2I const aPosition{1008, 1008}, bPosition{1064, 1008}, cPosition{1080, 1008},
            dPosition{1144, 1008}, missingPosition{1208, 1008};
        with_paged_wires(fixture, RectI(992, 992, 1160, 1024), aPosition,
                         [&](PagedWireWorld& paged, WireProcessor& processor) {
                             auto a = paged.add(aPosition, "wire-a");
                             ASSERT_TRUE(a) << a.error().what();
                             auto b = paged.add(bPosition, "wire-b");
                             ASSERT_TRUE(b) << b.error().what();
                             auto c = paged.add(cPosition, "wire-c");
                             ASSERT_TRUE(c) << c.error().what();
                             auto d = paged.add(dPosition, "wire-d");
                             ASSERT_TRUE(d) << d.error().what();
                             ASSERT_TRUE(connect(**a, **b));
                             ASSERT_TRUE(connect(**b, **b));
                             ASSERT_TRUE(connect(**c, **d));
                             ASSERT_NO_FATAL_FAILURE(set_output(**c, true));

                             auto const aSector = paged.sector_at(aPosition),
                                        bcSector = paged.sector_at(bPosition),
                                        dSector = paged.sector_at(dPosition);
                             ASSERT_EQ(bcSector, paged.sector_at(cPosition));
                             ASSERT_TRUE(paged.storage.unload_all(true));
                             ASSERT_TRUE(paged.storage.load_sector(aSector));
                             ASSERT_EQ(paged.storage.entity_map()->size(), 1u);
                             ASSERT_NE(paged.storage.sector_load_level(bcSector),
                                       SectorLoadLevel::Loaded);
                             ASSERT_NE(paged.storage.sector_load_level(dSector),
                                       SectorLoadLevel::Loaded);
                             ASSERT_TRUE(paged.storage.set_sector_time_to_live(aSector, 0.0f));
                             paged.generator.loadedSectors.clear();

                             auto processed = processor.process(paged.storage);
                             ASSERT_TRUE(processed) << processed.error().what();
                             EXPECT_EQ(paged.generator.loadedSectors,
                                       (std::vector{bcSector, dSector}));
                             auto liveA = paged.live("wire-a");
                             auto liveB = paged.live("wire-b");
                             auto liveC = paged.live("wire-c");
                             auto liveD = paged.live("wire-d");
                             ASSERT_TRUE(liveA && liveB && liveC && liveD);
                             EXPECT_NE(liveB, *b);
                             EXPECT_NE(liveD, *d);
                             expect_connection(*liveB, WireDirection::Input, {bPosition, 0}, true);
                             expect_connection(*liveC, WireDirection::Output, {dPosition, 0}, true);
                             expect_input(*liveD, true);

                             // The first B visit pages it in but does not sample its randomized
                             // TTL. The B self-edge revisits it, and the later C-D component
                             // inherits that positive TTL without sampling the cold D on entry.
                             auto ttl = paged.storage.sector_time_to_live(aSector);
                             ASSERT_TRUE(ttl);
                             EXPECT_GT(*ttl, 0.0f);
                             EXPECT_EQ(paged.storage.sector_time_to_live(bcSector), ttl);
                             EXPECT_EQ(paged.storage.sector_time_to_live(dSector), ttl);

                             // An already-loaded, empty endpoint contributes TTL before its
                             // dangling edge is removed. Other working sectors start lower.
                             auto const missingSector = paged.sector_at(missingPosition);
                             ASSERT_TRUE(paged.storage.load_sector(missingSector));
                             for (auto sector : {aSector, bcSector, dSector})
                                 ASSERT_TRUE(paged.storage.set_sector_time_to_live(sector, 1.0f));
                             ASSERT_TRUE(
                                 paged.storage.set_sector_time_to_live(missingSector, 90.0f));
                             WireConnection const missing{missingPosition, 0};
                             ASSERT_TRUE(
                                 liveA->add_node_connection({WireDirection::Input, 0}, missing));
                             auto pruned = processor.process(paged.storage);
                             ASSERT_TRUE(pruned) << pruned.error().what();
                             expect_connection(*liveA, WireDirection::Input, missing, false);
                             EXPECT_EQ(paged.storage.sector_time_to_live(aSector), 90.0f);
                             EXPECT_EQ(paged.storage.sector_time_to_live(bcSector), 90.0f);
                             EXPECT_EQ(paged.storage.sector_time_to_live(missingSector), 90.0f);
                         });
    });

const GameTestRegistration WIRE_DEEP(
    "WireProcessor", "DeepColdChainLoadsEdgesInDepthFirstNodeOrder", [](GameTest& fixture) {
        Vec2I const rootPosition{1008, 1008};
        with_paged_wires(fixture, RectI(992, 992, 1280, 1136), rootPosition,
                         [&](PagedWireWorld& paged, WireProcessor& processor) {
                             auto first = paged.add(rootPosition, "wire-head");
                             ASSERT_TRUE(first) << first.error().what();
                             auto last = *first;
                             constexpr int DEPTH = 128;
                             for (int i = 0; i < DEPTH; ++i) {
                                 Vec2I position{1040 + 16 * (i % 8), 1008 + 8 * (i / 8)};
                                 auto next =
                                     paged.add(position,
                                               i == DEPTH - 1 ? String("wire-tail") : String());
                                 ASSERT_TRUE(next) << next.error().what();
                                 ASSERT_TRUE(connect(*last, **next));
                                 last = std::move(*next);
                             }
                             WireConnection const missingInput{{1384, 1008}, 0},
                                 firstOutput{{1512, 1008}, 0}, secondOutput{{1448, 1008}, 0},
                                 rootOutput{{1576, 1008}, 0};
                             ASSERT_TRUE(last->add_node_connection({WireDirection::Input, 0},
                                                                   missingInput));
                             ASSERT_TRUE(last->add_node_connection({WireDirection::Output, 0},
                                                                   firstOutput));
                             ASSERT_TRUE(last->add_node_connection({WireDirection::Output, 0},
                                                                   secondOutput));
                             ASSERT_TRUE((*first)->add_node_connection({WireDirection::Output, 0},
                                                                       rootOutput));

                             ASSERT_TRUE(paged.storage.unload_all(true));
                             ASSERT_TRUE(paged.storage.load_sector(paged.sector_at(rootPosition)));
                             ASSERT_EQ(paged.storage.entity_map()->size(), 1u);
                             paged.generator.loadedSectors.clear();
                             auto processed = processor.process(paged.storage);
                             ASSERT_TRUE(processed) << processed.error().what();
                             ASSERT_EQ(paged.storage.entity_map()->size(), DEPTH + 1u);

                             // Real sector-load callbacks distinguish input before output,
                             // connection insertion order, and returning to a parent's next edge.
                             std::array const expected{paged.sector_at(missingInput.entityLocation),
                                                       paged.sector_at(firstOutput.entityLocation),
                                                       paged.sector_at(secondOutput.entityLocation),
                                                       paged.sector_at(rootOutput.entityLocation)};
                             auto const loaded = std::span(paged.generator.loadedSectors);
                             ASSERT_GE(loaded.size(), expected.size());
                             EXPECT_TRUE(
                                 std::ranges::equal(loaded.last(expected.size()), expected));
                             auto liveHead = paged.live("wire-head");
                             auto liveTail = paged.live("wire-tail");
                             ASSERT_TRUE(liveHead && liveTail);
                             expect_connection(*liveHead, WireDirection::Output, rootOutput, false);
                             expect_connection(*liveTail, WireDirection::Input, missingInput,
                                               false);
                             expect_connection(*liveTail, WireDirection::Output, firstOutput,
                                               false);
                             expect_connection(*liveTail, WireDirection::Output, secondOutput,
                                               false);
                         });
    });

}  // namespace
