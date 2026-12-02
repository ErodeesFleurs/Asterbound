#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.entity;
import star.file;
import star.game_test;
import star.game_types;
import star.interaction_types;
import star.interactive_entity;
import star.json;
import star.lua;
import star.monster;
import star.monster_database;
import star.npc;
import star.npc_database;
import star.object;
import star.object_database;
import star.root;
import star.scripted_entity;
import star.string;
import star.list;
import star.vector;
import star.vehicle;
import star.vehicle_database;
import star.world_server;

using namespace Star;

namespace {

void expect_action(InteractiveEntity& entity, InteractRequest const& request,
                   InteractActionType type, Json data = {}) {
    auto action = entity.interact(request);
    ASSERT_TRUE(action) << action.error().what();
    EXPECT_EQ(action->type, type);
    EXPECT_EQ(action->data, data);
    if (type != InteractActionType::None)
        EXPECT_EQ(action->entityId, request.targetId);
}

void expect_actor_script(InteractiveEntity& entity, ScriptedEntity& script, EntityId id) {
    InteractRequest request{37, {13, 19}, id, {0, 0}};
    expect_action(entity, request, InteractActionType::None);
    ASSERT_TRUE(script.eval_script("function interact() return nil end"));
    expect_action(entity, request, InteractActionType::None);
    ASSERT_TRUE(script.eval_script(
        "function interact(r) return {'Message', {r.sourceId, r.sourcePosition}} end"));
    expect_action(entity, request, InteractActionType::Message, JsonArray{37, JsonArray{13, 19}});
}

const GameTestRegistration
    entity_scripts("InteractionEntities", "ObjectNpcAndMonsterFallbacks", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, {128, 128}, *file);
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });

        auto objects = root.object_database();
        ASSERT_TRUE(objects);
        auto object = (*objects)->create_object("stoneteleporter",
                                                JsonObject{{"scripts", JsonArray{}},
                                                           {"interactAction", "ShowPopup"},
                                                           {"interactData", "configured"}});
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position({126, 53}));
        ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
        auto release_object = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
        InteractRequest request{37, {1, 57}, 1, {0, 0}};
        expect_action(**object, request, InteractActionType::ShowPopup, "configured");
        ASSERT_TRUE((*object)->eval_script("function onInteraction() return nil end"));
        expect_action(**object, request, InteractActionType::None);
        ASSERT_TRUE((*object)->eval_script(
            "function onInteraction(r) return {'Message', {r.sourceId, r.source}} end"));
        expect_action(**object, request, InteractActionType::Message,
                      JsonArray{37, JsonArray{3, 4}});

        auto npcs = root.npc_database();
        ASSERT_TRUE(npcs);
        auto villager = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(villager) << villager.error().what();
        villager->scripts.clear();
        auto npc = (*npcs)->create_npc(std::move(*villager));
        ASSERT_TRUE(npc) << npc.error().what();
        ASSERT_TRUE((*npc)->init(**world, 2, EntityMode::Master));
        auto release_npc = make_scope_exit([&] { EXPECT_TRUE((*npc)->uninit()); });
        expect_actor_script(**npc, **npc, 2);

        auto monsters = root.monster_database();
        ASSERT_TRUE(monsters);
        auto poptop =
            (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(poptop) << poptop.error().what();
        auto monster = (*monsters)->create_monster(std::move(*poptop), 1);
        ASSERT_TRUE(monster) << monster.error().what();
        ASSERT_TRUE((*monster)->init(**world, 3, EntityMode::Master));
        auto release_monster = make_scope_exit([&] { EXPECT_TRUE((*monster)->uninit()); });
        expect_actor_script(**monster, **monster, 3);
    });

const GameTestRegistration vehicle_seats(
    "InteractionEntities", "VehicleEnabledSeatsAndAnchorOrder", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, {128, 128}, *file);
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto config = Json::parse(R"({
    "name":"interaction-seat-test", "script":"/scripts/util.lua", "boundBox":[-1,-1,1,1],
    "slaveControlTimeout":1, "slaveControlHeartbeat":1, "movementSettings":{},
    "animation":{"animatedParts":{"stateTypes":{},"parts":{"body":{"properties":{"left":[-1,0],"right":[1,0]}}}}}
  })");
        ASSERT_TRUE(config);
        auto seat = [](String anchor, bool enabled) -> Json {
            return JsonObject{{"part", "body"},
                              {"partAnchor", std::move(anchor)},
                              {"enabled", enabled}};
        };
        InteractRequest request{37, {12, 31}, 1, {20, 20}};
        auto exercise = [&](JsonObject seats, InteractActionType type, Json data) {
            auto vehicle = Vehicle::create(root, *config, "/",
                                           JsonObject{{"loungePositions", std::move(seats)}});
            ASSERT_TRUE(vehicle) << vehicle.error().what();
            (*vehicle)->set_position({20, 20});
            ASSERT_TRUE((*vehicle)->init(**world, 1, EntityMode::Master));
            auto release = make_scope_exit([&] { EXPECT_TRUE((*vehicle)->uninit()); });
            expect_action(**vehicle, request, type, data);
            ASSERT_TRUE((*vehicle)->eval_script("function onInteraction() return nil end"));
            expect_action(**vehicle, request, type, data);
            ASSERT_TRUE(
                (*vehicle)->eval_script("function onInteraction(r) return {'Message', "
                                        "{r.sourceId,r.sourcePosition,r.interactPosition}} end"));
            expect_action(**vehicle, request, InteractActionType::Message,
                          JsonArray{37, JsonArray{12, 31}, JsonArray{20, 20}});
        };
        exercise({}, InteractActionType::None, {});
        exercise({{"a", seat("missing", false)}}, InteractActionType::None, {});
        exercise({{"a", seat("missing", false)}, {"b", seat("missing", false)}},
                 InteractActionType::None, {});
        exercise({{"a", seat("missing", false)}, {"b", seat("missing", true)}},
                 InteractActionType::SitDown, 1);
        exercise({{"a", seat("left", true)}, {"b", seat("right", true)}},
                 InteractActionType::SitDown, 0);
        request.interactPosition = {21, 20};
        auto contested = Vehicle::create(root, *config, "/",
                                         JsonObject{{"loungePositions",
                                                     JsonObject{{"a", seat("left", true)},
                                                                {"b", seat("right", true)},
                                                                {"c", seat("right", true)}}}});
        ASSERT_TRUE(contested) << contested.error().what();
        (*contested)->set_position({20, 20});
        ASSERT_TRUE((*contested)->init(**world, 1, EntityMode::Master));
        auto release = make_scope_exit([&] { EXPECT_TRUE((*contested)->uninit()); });
        expect_action(**contested, request, InteractActionType::SitDown, 1);

        auto broken =
            Vehicle::create(root, *config, "/",
                            JsonObject{{"loungePositions",
                                        JsonObject{{"a", seat("missing-winner", true)},
                                                   {"b", seat("missing-candidate", true)}}}});
        ASSERT_TRUE(broken) << broken.error().what();
        request.targetId = 2;
        ASSERT_TRUE((*broken)->init(**world, 2, EntityMode::Master));
        auto release_broken = make_scope_exit([&] { EXPECT_TRUE((*broken)->uninit()); });
        auto error = (*broken)->interact(request);
        ASSERT_FALSE(error);
        EXPECT_NE(std::string_view(error.error().what()).find("missing-candidate"),
                  std::string_view::npos);
        ASSERT_TRUE((*broken)->eval_script("function onInteraction() return 'ShowPopup' end"));
        expect_action(**broken, request, InteractActionType::ShowPopup);
    });

const GameTestRegistration entity_disk_repair(
    "InteractionEntities", "DiskRepairRestoresMonsterNpcAndVehicleState", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto write_asset = [&](String const& name, String const& contents) {
            return File::write_file(contents, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(write_asset("_metadata", R"({
    "name":"entity_disk_repair_fixture",
    "errorHandlers":{
      "monster":["/entity-disk-repair.lua"],
      "npc":["/entity-disk-repair.lua"],
      "vehicle":["/entity-disk-repair.lua"]
    }
  })"));
        ASSERT_TRUE(write_asset("entity-disk-repair.lua", R"(
    function error(store, message)
      assert(message:find("scriptStorage", 1, true), message)
      local state = store.state or store
      state.scriptStorage = {repairMarker = "restored"}
      return store
    end
  )"));
        ASSERT_TRUE(write_asset("entity-disk-repair.vehicle", R"({
    "name":"entity-disk-repair-vehicle", "script":"/scripts/util.lua", "boundBox":[-1,-1,1,1],
    "slaveControlTimeout":1, "slaveControlHeartbeat":1, "movementSettings":{},
    "animation":{"animatedParts":{"stateTypes":{},"parts":{}}}
  })"));
        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();

        auto remove_script_storage = [](Json const& state) { return state.erase("scriptStorage"); };
        auto script_storage = [](Json const& state) { return state.get("scriptStorage"); };
        Json restored_storage = JsonObject{{"repairMarker", "restored"}};

        auto monsters = (*root)->monster_database();
        ASSERT_TRUE(monsters) << monsters.error().what();
        auto poptop =
            (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(poptop) << poptop.error().what();
        auto monster = (*monsters)->create_monster(std::move(*poptop), 1);
        ASSERT_TRUE(monster) << monster.error().what();
        Vec2F monster_position(17.5f, 27.25f);
        (*monster)->set_position(monster_position);
        auto monster_store = (*monster)->disk_store().and_then(remove_script_storage);
        ASSERT_TRUE(monster_store) << monster_store.error().what();
        auto restored_monster = (*monsters)->disk_load_monster(*monster_store);
        ASSERT_TRUE(restored_monster) << restored_monster.error().what();
        EXPECT_EQ((*restored_monster)->type_name(), String("poptop"));
        EXPECT_EQ((*restored_monster)->position(), monster_position);
        EXPECT_EQ((*restored_monster)->disk_store().and_then(script_storage), restored_storage);

        auto npcs = (*root)->npc_database();
        ASSERT_TRUE(npcs) << npcs.error().what();
        auto villager = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(villager) << villager.error().what();
        auto npc = (*npcs)->create_npc(std::move(*villager));
        ASSERT_TRUE(npc) << npc.error().what();
        Vec2F npc_position(37.5f, 47.25f);
        (*npc)->set_position(npc_position);
        auto npc_store = (*npc)->disk_store().and_then(remove_script_storage);
        ASSERT_TRUE(npc_store) << npc_store.error().what();
        auto restored_npc = (*npcs)->disk_load_npc(*npc_store);
        ASSERT_TRUE(restored_npc) << restored_npc.error().what();
        EXPECT_EQ((*restored_npc)->npc_type(), String("villager"));
        EXPECT_EQ((*restored_npc)->position(), npc_position);
        EXPECT_EQ((*restored_npc)->disk_store().and_then(script_storage), restored_storage);

        auto vehicles = (*root)->vehicle_database();
        ASSERT_TRUE(vehicles) << vehicles.error().what();
        auto vehicle = (*vehicles)->create("entity-disk-repair-vehicle", JsonObject{});
        ASSERT_TRUE(vehicle) << vehicle.error().what();
        Vec2F vehicle_position(57.5f, 67.25f);
        (*vehicle)->set_position(vehicle_position);
        auto vehicle_store = (*vehicles)->disk_store(**vehicle);
        ASSERT_TRUE(vehicle_store) << vehicle_store.error().what();
        auto broken_state = vehicle_store->get("state").and_then(remove_script_storage);
        ASSERT_TRUE(broken_state) << broken_state.error().what();
        auto broken_vehicle = vehicle_store->set("state", std::move(*broken_state));
        ASSERT_TRUE(broken_vehicle) << broken_vehicle.error().what();
        auto restored_vehicle = (*vehicles)->disk_load(*broken_vehicle);
        ASSERT_TRUE(restored_vehicle) << restored_vehicle.error().what();
        EXPECT_EQ((*restored_vehicle)->name(), String("entity-disk-repair-vehicle"));
        EXPECT_EQ((*restored_vehicle)->position(), vehicle_position);
        EXPECT_EQ((*restored_vehicle)->disk_store().and_then(script_storage), restored_storage);
    });

}  // namespace
