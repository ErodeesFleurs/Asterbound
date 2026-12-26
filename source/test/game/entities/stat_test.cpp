import std;
import star.json;
import star.list;
import star.string;
import star.strong_typedef;
import star.status_types;
import star.status_controller;
import star.stat_collection;
import star.projectile;
import star.projectile_database;
import star.game_test;
import star.game_types;
import star.format;
import star.root;
import star.player;
import star.player_factory;
import star.lua;
import star.lua_converters;
import star.lua_game_converters;
import star.status_controller_lua_bindings;
import star.algorithm;
import star.file;
import star.npc;
import star.npc_database;
import star.vector;
import star.world_server;
import star.actor_entity;
import star.actor_movement_controller;
import star.entity;
import star.entity_map;
import star.entity_registry;

#include "gtest/gtest.h"

using namespace Star;

const GameTestRegistration ACTOR_REGISTRATION(
    "ActorRegistration", "ReplacementAtSameIdGetsItsOwnLiveController", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto database = root.content().get<NpcDatabase>();
        ASSERT_TRUE(database);
        auto const& map = WorldReplayAccess::entities(**world);
        auto const& registry = map.registry();
        using Activity = ActorEntity::Activity;
        EntityHandle old{};
        for (int seed : {1234, 5678}) {
            auto variant =
                (*database)->generate_npc_variant("human", "villager", 1.f, seed, JsonObject{});
            ASSERT_TRUE(variant);
            auto npc = (*database)->create_npc(std::move(*variant));
            ASSERT_TRUE(npc);
            (*npc)->set_position({100, 100});
            ASSERT_TRUE((*world)->add_entity(*npc, 101));
            auto handle = map.handle(101);
            EXPECT_FALSE(registry.get<Activity>(old));
            auto binding = registry.get<Activity>(handle);
            ASSERT_TRUE(binding);
            auto& owner = binding->get().owner.get();
            auto& controller = binding->get().movement.get();
            auto const& commands = controller.motion_intent().current;
            controller.control_jump(true);
            controller.control_jump(false);
            controller.control_down();
            EXPECT_TRUE(commands.jump && commands.forceJump && commands.down);
            controller.clear_controls();
            EXPECT_FALSE(commands.jump || commands.forceJump || commands.down);
            EXPECT_EQ(std::addressof(owner), npc->get());
            auto& resources = binding->get().status.resources();
            auto hp = (*npc)->health();
            ASSERT_GT(hp, 0.f);
            ASSERT_TRUE(resources.set_resource("health", hp * 0.5f));
            EXPECT_EQ(owner.status_controller().resource("health"), hp * 0.5f);
            auto snapshot = owner.status_controller().disk_store();
            ASSERT_TRUE(snapshot);
            ASSERT_TRUE(owner.status_controller().set_resource("health", 0.f));
            EXPECT_EQ(resources.actor_resource(StatCollection::ActorResource::Health), 0.f);
            EXPECT_EQ((*npc)->health(), 0.f);
            ASSERT_TRUE(owner.status_controller().disk_load(*snapshot));
            EXPECT_EQ(resources.actor_resource(StatCollection::ActorResource::Health), hp * 0.5f);
            ASSERT_TRUE((*world)->remove_entity(101, false));
            EXPECT_FALSE(registry.get<Activity>(handle));
            old = handle;
        }
    });

const GameTestRegistration
    ACTOR_DECISIONS("ActorRegistration",
                    "WorldReplaysIntentBetweenDecisionsAndClearsItOnReplacement",
                    [](GameTest& fixture) {
                        auto& root = fixture.root();
                        auto file = File::ephemeral_file(root.random());
                        ASSERT_TRUE(file);
                        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*file));
                        ASSERT_TRUE(world);
                        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
                        auto database = root.content().get<NpcDatabase>();
                        ASSERT_TRUE(database);
                        for (bool replacement : {false, true}) {
                            auto variant = (*database)->generate_npc_variant("human", "villager", 1,
                                                                             1234, JsonObject{});
                            ASSERT_TRUE(variant);
                            variant->scripts.clear();
                            variant->initialScriptDelta = 1;
                            auto npc = (*database)->create_npc(std::move(*variant));
                            ASSERT_TRUE(npc);
                            (*npc)->set_position({1024, 1024});
                            ASSERT_TRUE((*world)->add_entity(*npc, 101));
                            auto& movement = (*npc)->movement_controller();
                            ActorMovementParameters parameters;
                            parameters.frictionEnabled = false;
                            parameters.gravityEnabled = false;
                            parameters.collisionEnabled = false;
                            ASSERT_TRUE(movement.update_base_parameters(parameters));
                            if (!replacement) {
                                ASSERT_TRUE((*npc)->eval_script(R"(
                    script.setUpdateDelta(2)
                    script.setUpdatePhase(0)
                    local first = true
                    function update(dt)
                      if first then mcontroller.controlAcceleration({8, 0}) end
                      first = false
                    end
                )"));
                            }
                            for (float speed : {1.f, 2.f, 2.f}) {
                                auto result = (*world)->update(0.125f);
                                ASSERT_TRUE(result) << result.error().what();
                                EXPECT_FLOAT_EQ(movement.x_velocity(), replacement ? 0.f : speed);
                            }
                            ASSERT_TRUE((*world)->remove_entity(101, false));
                        }
                    });

const GameTestRegistration STATUS_AREA_SOURCES(
    "StatusControllerTest", "AreaSamplingWakesOnBirthAndClearsOnRemovalOrImmunity",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(
            write_test_assets(overlay,
                              {{"_metadata", R"({"name":"status_area_sources"})"},
                               {"aura.projectile", R"({
                "projectileName":"statusAreaProbe","image":"unused.png",
                "statusEffectArea":[[-3,-3],[3,-3],[3,3],[-3,3]],
                "persistentStatusEffects":[{"stat":"areaPower","amount":7}]
            })"},
                               {"inert.projectile",
                                R"({"projectileName":"noAuraProbe","image":"unused.png"})"}}));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto file = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*file));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto npcs = (*root)->content().get<NpcDatabase>();
        auto shots = (*root)->content().get<ProjectileDatabase>();
        ASSERT_TRUE(npcs && shots);
        auto variant = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(variant);
        variant->scripts.clear();
        auto npc = (*npcs)->create_npc(std::move(*variant));
        ASSERT_TRUE(npc);
        Vec2F center(1024, 1024);
        (*npc)->set_position(center);
        ASSERT_TRUE((*world)->add_entity(*npc, 71));
        auto sampled =
            StatusController::create(**root, JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                        {"appliesEnvironmentStatusEffects", false},
                                                        {"appliesWeatherStatusEffects", false},
                                                        {"environmentStatusEffectUpdateTimer", 0}});
        ASSERT_TRUE(sampled);
        auto& status = **sampled;
        ASSERT_TRUE(status.init(**npc, (*npc)->movement_controller()));
        auto stop = make_scope_exit([&] { EXPECT_TRUE(status.uninit()); });
        auto sample = [&](float expected) {
            auto result = status.tick_master(0.f);
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(status.stat("areaPower"), expected);
        };
        auto spawn = [&](String const& name, EntityId id) {
            auto shot = (*shots)->create_projectile(name);
            ASSERT_TRUE(shot) << shot.error().what();
            (*shot)->set_initial_position(center);
            ASSERT_TRUE((*world)->add_entity(*shot, id));
        };
        spawn("noAuraProbe", 72);
        sample(0);
        spawn("statusAreaProbe", 73);
        sample(7);
        ASSERT_TRUE(
            status.add_persistent_effect("ward",
                                         StatModifier{StatValueModifier{"statusImmunity", 1}}));
        sample(0);
        ASSERT_TRUE(status.clear_persistent_effects("ward"));
        sample(7);
        ASSERT_TRUE((*world)->remove_entity(73, false));
        sample(0);
        spawn("statusAreaProbe", 73);
        sample(7);
    });

const GameTestRegistration ZERO_MAXIMUM_PLAYER_AND_LUA(
    "StatPlayerTest", "ZeroMaximumIsNumericThroughPlayerAndLua", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto& status = (*player)->status_controller();
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto context = (*engine)->create_context();
        auto callbacks = lua_bindings::make_status_controller_callbacks(status);
        ASSERT_TRUE(context && callbacks);
        ASSERT_TRUE(context->set_callbacks("status", *callbacks));

        auto zero = StatModifier{StatEffectiveMultiplier{"maxHealth", 0.0f}};
        ASSERT_TRUE(status.add_persistent_effect("zeroHealthCapTest", zero));
        EXPECT_EQ((*player)->health_percentage(), 0.0f);
        EXPECT_EQ(context->eval<bool>("status.resourceMax('health') == 0 and "
                                      "status.resourcePercentage('health') == 0"),
                  true);
        ASSERT_TRUE(status.clear_persistent_effects("zeroHealthCapTest"));
        ASSERT_TRUE(status.set_resource_percentage("health", 0.5f));
        EXPECT_EQ((*player)->health_percentage(), 0.5f);
        EXPECT_EQ(context->eval<bool>("status.resourcePercentage('health') == 0.5"), true);
    });

const GameTestRegistration NEGATIVE_MAXIMUM_PLAYER_AND_LUA(
    "StatPlayerTest", "NegativeEffectiveMaximumIsZeroThroughPlayerAndLua", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        if (!fixture.check(bool(factory), factory ? "load player factory" : factory.error().what()))
            return;
        auto player = (*factory)->create();
        if (!fixture.check(bool(player), player ? "create player" : player.error().what()))
            return;
        auto& status = (*player)->status_controller();
        auto engine = LuaEngine::create();
        if (!fixture.check(bool(engine), "create Lua engine"))
            return;
        auto context = (*engine)->create_context();
        auto callbacks = lua_bindings::make_status_controller_callbacks(status);
        if (!fixture.check(context && callbacks && context->set_callbacks("status", *callbacks),
                           "bind real player status callbacks"))
            return;
        if (!fixture.check(bool(status.set_resource_percentage("health", 0.25f)),
                           "seed a partially full health resource"))
            return;
        auto negative = StatModifier{StatEffectiveMultiplier{"maxHealth", -1.0f}};
        if (!fixture.check(bool(status.add_persistent_effect("negativeHealthCapTest", negative)),
                           "apply a negative maxHealth multiplier"))
            return;

        fixture.check((*player)->max_health() == 0.0f && (*player)->health_percentage() == 0.0f,
                      "Player reports a present zero maximum and percentage");
        fixture.check(context->eval<bool>(R"(
    status.stat('maxHealth') < 0 and status.resourceMax('health') == 0
      and status.resource('health') == 0 and status.resourcePercentage('health') == 0
  )") == true,
                      "Lua sees the negative stat but numeric zero resource bounds and percentage");

        if (!fixture.check(bool(status.clear_persistent_effects("negativeHealthCapTest")),
                           "remove the negative health cap modifier"))
            return;
        auto restoredMaximum = (*player)->max_health();
        fixture.check(restoredMaximum && *restoredMaximum > 0.0f &&
                          (*player)->health_percentage() == 0.0f,
                      "the positive cap returns without restoring the old balance");
        fixture.check(context->eval<bool>(R"(
    status.setResourcePercentage('health', 0.5)
    return status.resourcePercentage('health') == 0.5
  )") == true && (*player)->health_percentage() == 0.5f,
                      "a Lua percentage write fills the player resource normally after recovery");
    });

const GameTestRegistration STATUS_DISK_PREDECODE(
    "StatusControllerTest", "MalformedLateDiskFieldsLeaveControllerAndLuaUnchanged",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(
                File::create_directory(overlay) &&
                    File::write_file(
                        String(
                            R"({"name":"status-disk-script","defaultDuration":5,"scripts":["status-disk.lua"]})"),
                        File::relative_to(overlay, "status-disk-script.statuseffect")) &&
                    File::write_file(String(R"({"name":"status-disk-passive"})"),
                                     File::relative_to(overlay,
                                                       "status-disk-passive.statuseffect")) &&
                    File::write_file(String(R"LUA(
    local visits = 0
    function init()
      if status.statusProperty("marker") == "loaded" then
        status.setStatusProperty("appliedInOrder", status.stat("diskPower") == 8
          and status.resource("amount") == 4 and status.resourceLocked("amount"))
      end
      message.setHandler("statusDiskVisit", function()
        visits = visits + 1
        return visits
      end)
    end
    function onExpire()
      status.setStatusProperty("expired", true)
    end
    function uninit()
      status.setStatusProperty("uninitialized", true)
    end
  )LUA"),
                                     File::relative_to(overlay, "status-disk.lua")),
                "write real passive and scripted status effects"))
            return;

        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                "status-disk.config");
        if (!fixture.check(bool(root), root ? "create the isolated Root" : root.error().what()))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!fixture.check(bool(storage), "open temporary world backing"))
            return;
        auto world = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        if (!fixture.check(bool(world),
                           world ? "create a world for the Lua effect" : world.error().what()))
            return;
        auto close =
            make_scope_exit([&] { fixture.check(bool((*world)->close()), "close the world"); });
        auto npcs = (*root)->content().get<NpcDatabase>();
        if (!fixture.check(bool(npcs), npcs ? "load the NPC database" : npcs.error().what()))
            return;
        auto variant = (*npcs)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject{});
        if (!fixture.check(bool(variant),
                           variant ? "generate an NPC host" : variant.error().what()))
            return;
        auto npc = (*npcs)->create_npc(std::move(*variant));
        if (!fixture.check(bool(npc), npc ? "create an NPC host" : npc.error().what()))
            return;
        (*npc)->set_position(Vec2F(100, 100));
        if (!fixture.check(bool((*world)->add_entity(*npc)),
                           "initialize the master NPC in the world"))
            return;

        auto config = Json::parse(R"({
    "minimumLiquidStatusEffectPercentage":1,
    "appliesEnvironmentStatusEffects":false,"appliesWeatherStatusEffects":false,
    "stats":{"diskPower":{}},
    "resources":{"amount":{"initialValue":4},"untouched":{"initialValue":2}}
  })");
        auto created = config.and_then(
            [&](Json const& value) { return StatusController::create(**root, value); });
        if (!fixture.check(bool(created),
                           created ? "create the status controller" : created.error().what()))
            return;
        auto& status = **created;
        auto stop = make_scope_exit(
            [&] { fixture.check(bool(status.uninit()), "uninitialize the status controller"); });
        if (!fixture.check(status.init(**npc, (*npc)->movement_controller()) &&
                               status.add_persistent_effect("oldEquipment",
                                                            StatModifier{
                                                                StatValueModifier{"diskPower",
                                                                                  2}}) &&
                               status.add_ephemeral_effect({"status-disk-script", 9}) &&
                               status.set_resource_locked("amount", true),
                           "seed persistent effects, Lua state, resources and locks"))
            return;
        status.set_status_property("marker", "old");
        auto visitIs = [&](int expected) {
            auto reply = status.receive_message("statusDiskVisit", true);
            return reply && *reply && std::holds_alternative<Json>(**reply) &&
                   std::get<Json>(**reply) == Json(expected);
        };
        auto before = status.disk_store();
        if (!fixture.check(before && visitIs(1),
                           "capture live controller state and prime the Lua closure"))
            return;

        auto valid = Json::parse(R"({
    "statusProperties":{"marker":"loaded"},
    "persistentEffectCategories":{"newEquipment":["status-disk-passive",{"stat":"diskPower","amount":8}]},
    "ephemeralEffects":["status-disk-script"],
    "resourceValues":{"amount":14,"removed":{"ignored":true}},
    "resourcesLocked":{"amount":false,"removed":[42]}
  })");
        if (!fixture.check(bool(valid), "parse the replacement save"))
            return;
        auto badAmount = valid->set("resourceValues", JsonObject{{"amount", JsonArray{}}});
        auto badLock = valid->set("resourcesLocked", JsonObject{{"amount", JsonObject{}}});
        if (!fixture.check(badAmount && badLock,
                           "prepare separate malformed value and lock fixtures"))
            return;
        fixture.check(!status.disk_load(*badAmount) && status.disk_store() == *before && visitIs(2),
                      "a late malformed resource leaves the disk snapshot and original Lua closure "
                      "untouched");
        fixture.check(!status.disk_load(*badLock) && status.disk_store() == *before && visitIs(3),
                      "a late malformed lock does not apply valid earlier values or expire and "
                      "recreate the effect");

        auto loaded = status.disk_load(*valid);
        if (!fixture.check(bool(loaded),
                           loaded ? "apply the next valid save" : loaded.error().what()))
            return;
        auto after = status.disk_store();
        fixture.check(after && after->query("statusProperties.marker") == Json("loaded") &&
                          after->query("statusProperties.appliedInOrder") == Json(true) &&
                          after->query("persistentEffectCategories", Json()) ==
                              Json(JsonObject{
                                  {"newEquipment",
                                   JsonArray{JsonObject{{"stat", "diskPower"}, {"amount", 8}},
                                             "status-disk-passive"}}}) &&
                          after->query("ephemeralEffects[0].duration") == Json(5) && visitIs(1),
                      "valid load replaces properties and effects, preserving application order, "
                      "save order and default duration");
        fixture.check(status.resource("amount") == 14.0f &&
                          status.resource_locked("amount") == false &&
                          status.resource("untouched") == 2.0f,
                      "known values and locks apply while invalid removed resources are ignored "
                      "and omitted ones stay unchanged");
    });
