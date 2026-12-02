#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.list;
import star.material_types;
import star.object;
import star.object_database;
import star.rect;
import star.root;
import star.string;
import star.vector;
import star.wiring;
import star.world_server;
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
        auto inputs = (*config)->config.get_array("inputNodes", {});
        if (!inputs)
            return std::unexpected(std::move(inputs.error()));
        if (inputs->empty())
            continue;
        auto outputs = (*config)->config.get_array("outputNodes", {});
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

void exercise_network(GameTest& fixture, bool cycle) {
    auto storage = File::ephemeral_file(fixture.root().random());
    ASSERT_TRUE(storage) << storage.error().what();
    auto created = WorldServer::create(fixture.root(), Vec2U(2048, 2048), *storage);
    ASSERT_TRUE(created) << created.error().what();
    auto world = *created;
    auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
    world->set_spawning_enabled(false);
    ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::High));
    ASSERT_TRUE(world->generate_region(RectI::with_size(Vec2I(992, 992), Vec2I(128, 64))));
    world->set_tile_protection_enabled(false);
    // A real background wall supplies attachment surfaces for the installed
    // wiring object. Both factory validation and Object::init choose orientation.
    for (int y = 992; y < 1056; ++y) {
        for (int x = 992; x < 1120; ++x) {
            auto tile = world->modify_server_tile(Vec2I(x, y), true);
            ASSERT_TRUE(tile) << tile.error().what();
            ASSERT_TRUE(*tile);
            (*tile)->get().background = STRUCTURE_MATERIAL_ID;
        }
    }
    auto database = fixture.root().object_database();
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
    auto connect = [&](std::size_t from, std::size_t to) -> std::expected<void, StarException> {
        auto output = objects[from]->add_node_connection({WireDirection::Output, 0},
                                                         {objects[to]->tile_position(), 0});
        if (!output)
            return std::unexpected(std::move(output.error()));
        return objects[to]->add_node_connection({WireDirection::Input, 0},
                                                {objects[from]->tile_position(), 0});
    };
    ASSERT_TRUE(connect(0, 1));
    ASSERT_TRUE(connect(1, 2));
    if (cycle)
        ASSERT_TRUE(connect(2, 0));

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

}  // namespace
