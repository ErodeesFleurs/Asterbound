#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.collision_block;
import star.entity;
import star.damage_types;
import star.entity_factory;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.interaction_types;
import star.interactive_entity;
import star.json;
import star.lounging_entities;
import star.lua;
import star.lua_components;
import star.monster;
import star.monster_database;
import star.net_compatibility;
import star.npc;
import star.npc_database;
import star.object;
import star.object_database;
import star.player;
import star.projectile;
import star.projectile_database;
import star.rect;
import star.root;
import star.scripted_entity;
import star.stagehand;
import star.string;
import star.test_player_world;
import star.list;
import star.vector;
import star.vehicle;
import star.vehicle_database;
import star.world_server;
import star.world_tiles;

using namespace Star;

namespace {

std::expected<std::unique_ptr<Root>, StarException>
make_entity_asset_root(GameTest& fixture, String const& directory,
                       std::initializer_list<std::pair<String, String>> files) {
    auto overlay = File::relative_to(directory, "assets");
    for (auto const& [name, contents] : files) {
        auto path = File::relative_to(overlay, name);
        if (auto created = File::create_directories(File::dir_name(path)); !created)
            return std::unexpected(std::move(created.error()));
        if (auto written = File::write_file(contents, path); !written)
            return std::unexpected(std::move(written.error()));
    }
    return create_private_overlay_root(fixture.root_settings(), directory, overlay);
}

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
    ENTITY_SCRIPTS("InteractionEntities", "ObjectNpcAndMonsterFallbacks", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, {128, 128}, std::move(*file));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });

        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects);
        auto object = (*objects)->create_object("stoneteleporter",
                                                JsonObject{{"scripts", JsonArray{}},
                                                           {"interactAction", "ShowPopup"},
                                                           {"interactData", "configured"}});
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position({126, 53}));
        ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
        auto releaseObject = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
        ASSERT_TRUE((*object)->eval_script(R"LUA(
          object.setConfigParameter("ageItemsEvery", 0)
          object.setConfigParameter("sample", {values = {false, 2}})
          object.setConfigParameter("sample.values", "not a path")
        )LUA"));
        EXPECT_EQ((*object)->config_value("ageItemsEvery", 10), Json(0));
        EXPECT_EQ((*object)->config_value("sample.values[0]", true), Json(false));
        EXPECT_EQ((*object)->config_value("sample"),
                  Json(JsonObject{{"values", JsonArray{false, 2}}}));
        ASSERT_TRUE((*object)->eval_script("object.setConfigParameter('ageItemsEvery', nil)"));
        EXPECT_EQ((*object)->config_value("ageItemsEvery", 17), Json(17));
        // A second insert must report the live binding, not the requested new ID.
        auto rejected = (*world)->add_entity(*object, 99);
        ASSERT_FALSE(rejected);
        auto const objectOrigin = rejected.error().diagnostic_summary()->entity;
        ASSERT_TRUE(objectOrigin);
        EXPECT_EQ(objectOrigin->stage, "create");
        EXPECT_EQ(objectOrigin->id, 1);
        EXPECT_EQ(objectOrigin->type, "object");
        EXPECT_EQ(objectOrigin->name, "stoneteleporter");
        EXPECT_TRUE(objectOrigin->configPath.ends_with(".object"));
        EXPECT_FALSE(objectOrigin->configProvider.empty());
        EXPECT_TRUE(
            std::ranges::contains(objectOrigin->fields,
                                  std::pair<std::string, std::string>{"Tile", "(126, 53)"}));
        InteractRequest request{37, {1, 57}, 1, {0, 0}};
        expect_action(**object, request, InteractActionType::ShowPopup, "configured");
        ASSERT_TRUE((*object)->eval_script("function onInteraction() return nil end"));
        expect_action(**object, request, InteractActionType::None);
        ASSERT_TRUE((*object)->eval_script(
            "function onInteraction(r) return {'Message', {r.sourceId, r.source}} end"));
        expect_action(**object, request, InteractActionType::Message,
                      JsonArray{37, JsonArray{3, 4}});

        auto npcs = root.content().get<NpcDatabase>();
        ASSERT_TRUE(npcs);
        auto villager = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(villager) << villager.error().what();
        villager->scripts.clear();
        auto npc = (*npcs)->create_npc(std::move(*villager));
        ASSERT_TRUE(npc) << npc.error().what();
        ASSERT_TRUE((*npc)->init(**world, 2, EntityMode::Master));
        auto releaseNpc = make_scope_exit([&] { EXPECT_TRUE((*npc)->uninit()); });
        rejected = (*world)->add_entity(*npc, 99);
        ASSERT_FALSE(rejected);
        auto const npcOrigin = rejected.error().diagnostic_summary()->entity;
        ASSERT_TRUE(npcOrigin);
        EXPECT_EQ(npcOrigin->stage, "create");
        EXPECT_EQ(npcOrigin->id, 2);
        EXPECT_EQ(npcOrigin->type, "npc");
        expect_actor_script(**npc, **npc, 2);
        EXPECT_EQ(npcOrigin->name, "villager");
        EXPECT_EQ(npcOrigin->species, "human");
        EXPECT_TRUE(npcOrigin->configPath.ends_with(".npctype"));
        EXPECT_FALSE(npcOrigin->configProvider.empty());

        auto monsters = root.content().get<MonsterDatabase>();
        ASSERT_TRUE(monsters);
        auto poptop =
            (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(poptop) << poptop.error().what();
        auto monster = (*monsters)->create_monster(std::move(*poptop), 1);
        ASSERT_TRUE(monster) << monster.error().what();
        ASSERT_TRUE((*monster)->init(**world, 3, EntityMode::Master));
        auto releaseMonster = make_scope_exit([&] { EXPECT_TRUE((*monster)->uninit()); });
        rejected = (*world)->add_entity(*monster, 99);
        ASSERT_FALSE(rejected);
        auto const monsterOrigin = rejected.error().diagnostic_summary()->entity;
        ASSERT_TRUE(monsterOrigin);
        EXPECT_EQ(monsterOrigin->stage, "create");
        EXPECT_EQ(monsterOrigin->id, 3);
        EXPECT_EQ(monsterOrigin->type, "monster");
        EXPECT_FALSE((*world)->entity(99));
        expect_actor_script(**monster, **monster, 3);
        EXPECT_EQ(monsterOrigin->name, "poptop");
        EXPECT_TRUE(monsterOrigin->configPath.ends_with(".monstertype"));
        EXPECT_FALSE(monsterOrigin->configProvider.empty());
    });

const GameTestRegistration
    MONSTER_SELECTOR("InteractionEntities", "MonsterSelectorKeepsLiveInputsAndYieldingOverrides",
                     [](GameTest& fixture) {
                         auto& root = fixture.root();
                         auto storage = File::ephemeral_file(root.random());
                         ASSERT_TRUE(storage);
                         auto server = WorldServer::create(root, {128, 128}, std::move(*storage));
                         ASSERT_TRUE(server) << server.error().what();
                         auto& world = **server;
                         auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
                         ASSERT_TRUE(world.generate_region({0, 60, 128, 68}));
                         auto monsters = root.content().get<MonsterDatabase>();
                         ASSERT_TRUE(monsters);
                         auto variant = (*monsters)->monster_variant("poptop", 1234, JsonObject{});
                         ASSERT_TRUE(variant);
                         auto monster = (*monsters)->create_monster(std::move(*variant), 1);
                         ASSERT_TRUE(monster);
                         (*monster)->set_position({2, 64});
                         ASSERT_TRUE(world.add_entity(*monster, 71));
                         auto checked = (*monster)->eval_script(R"LUA(
            require "/scripts/actions/math.lua"
            local function make()
              return behavior.behavior({name="probe", root={
                type="composite", name="sequence", children={
                  {type="action", name="greaterThan", parameters={
                    first={key="probe"}, second={value=3}}},
                  {type="action", name="onGround"}
                }
              }}, {}, _ENV, self.board)
            end
            local state = make()
            self.board:setNumber("probe", 4)
            assert(state:run(1) == mcontroller.onGround())
            self.board:setNumber("probe", 3)
            assert(state:run(1) == false)
            -- A suspended override owns this invocation even if the live
            -- dependency and the input change before the next tree tick.
            local original = mcontroller.onGround
            mcontroller.onGround = function()
              return coroutine.yield() == 2
            end
            self.board:setNumber("probe", 4)
            assert(state:run(1) == nil)
            mcontroller.onGround = original
            self.board:setNumber("probe", 2)
            assert(state:run(2) == true and state:run(3) == false)
            self.board:setNumber("probe", setmetatable({}, {__lt=function()
              assert(coroutine.yield() == 5)
              return false
            end}))
            assert(state:run(4) == nil and state:run(5) == false)
            self.board:setNumber("probe", 4)
            local expected = not original()
            onGround = function() return expected end
            assert(make():run(1) == expected and state:run(1) == original())

            assert(contains({1, "71", 71, 71}, 71) == 3)
            assert(contains({{id=71}}, {id=71}) == 1)
            local originalCompare = compare
            local ids = setmetatable({1}, {__index=function(_, i)
              assert(i == 2)
              compare = function(a, b)
                assert(a == 71 and b == 72)
                return coroutine.yield("comparison")
              end
              return 72
            end})
            local scan = coroutine.create(function() return contains(ids, 71) end)
            local ok, stage = coroutine.resume(scan)
            assert(ok and stage == "comparison")
            local resumed, index = coroutine.resume(scan, true)
            compare = originalCompare
            return resumed and index == 2
        )LUA");
                         ASSERT_TRUE(checked) << checked.error().what();
                         ASSERT_TRUE(*checked);
                         EXPECT_EQ(**checked, LuaValue(true));
                     });

const GameTestRegistration GUARD_PERCEPTION(
    "InteractionEntities", "GuardTracksLiveSightAndBroadcastsAcrossSeam", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto server = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto& world = **server;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region({0, 60, 128, 68}));
        auto npcs = root.content().get<NpcDatabase>();
        auto monsters = root.content().get<MonsterDatabase>();
        ASSERT_TRUE(npcs && monsters);
        auto guard = (*npcs)->generate_npc_variant("human", "guard", 1, 1234, JsonObject{});
        ASSERT_TRUE(guard);
        auto npc = (*npcs)->create_npc(std::move(*guard));
        ASSERT_TRUE(npc);
        (*npc)->set_position({2, 64});
        ASSERT_TRUE(world.add_entity(*npc, 72));
        auto addTarget = [&](float x) {
            auto variant =
                (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
            ASSERT_TRUE(variant);
            auto target = (*monsters)->create_monster(std::move(*variant), 1);
            ASSERT_TRUE(target);
            (*target)->set_position({x, 64});
            ASSERT_TRUE(world.add_entity(*target, 71));
            ASSERT_TRUE((*target)->eval_script(
                "monster.setDamageTeam({type='enemy',team=4}); monster.setAggressive(true)"));
        };
        addTarget(126);
        auto check = [](ScriptedEntity& actor, String const& code) {
            auto result = actor.eval_script(code);
            ASSERT_TRUE(result) << result.error().what();
            ASSERT_TRUE(*result);
            EXPECT_EQ(**result, LuaValue(true));
        };
        check(**npc, R"LUA(
            require "/scripts/actions/npc.lua"
            require "/scripts/actions/notification.lua"
            assert(entity.targetSight(71, 4) == true and entity.entityInSight(71))
            assert(entity.targetSight(71, 4 - 1e-8) == nil)
            -- Admit the target by notification only, then observe the guard's
            -- own attack broadcast without advancing the simulation.
            self.board:setNumber("queryCooldown-test", world.time())
            self.notifications = {{sourceId=72, type="attack", targetId=71}}
            self.tracker = coroutine.create(friendlyTargeting)
            local ok, status, result = coroutine.resume(self.tracker,
              {trackingRange=4, queryRange=4, broadcastInterval=1, losTime=2},
              self.board, "test", 0.1)
            assert(ok, status)
            assert(status == nil and result.target == 71)
            assert(#self.notifications == 2 and self.notifications[2].targetId == 71)
            local count = world.entityQueryCount
            world.entityQueryCount = function() error("not the original query counter") end
            assert(broadcastNotification({type="signal", position=entity.position(),
              range=4, entityTypes={"npc"}, target=71}))
            world.entityQueryCount = count
            assert(#self.notifications == 3 and self.notifications[3].type == "signal")
            local notify = world.notifyEntities
            world.notifyEntities = function() error("not the original broadcaster") end
            assert(broadcastNotification({type="another", position=entity.position(),
              range=4, entityTypes={"npc"}, target=71}))
            world.notifyEntities = notify
            assert(#self.notifications == 4 and self.notifications[4].type == "another")

            -- The source predicate can suspend and change the team getter.
            -- Do not reuse the pre-yield faction for the notification target.
            local isNpc, team, entityType = world.isNpc, entity.damageTeam, world.entityType
            world.isNpc = function(id, faction)
              assert(id == 72 and faction == team().team)
              return coroutine.yield("source")
            end
            self.notifications = {{sourceId=72, type="attack", targetId=71}}
            local other = coroutine.create(friendlyTargeting)
            local started, stage = coroutine.resume(other,
              {trackingRange=4, queryRange=4, broadcastInterval=1, losTime=2},
              self.board, "test", 0.1)
            assert(started and stage == "source")
            world.isNpc = isNpc
            local observed = false
            entity.damageTeam = function()
              observed = true
              entity.damageTeam = team
              world.entityType = entityType
              return {type="pvp"}
            end
            world.entityType = function() error("used stale faction") end
            local resumed, status, result = coroutine.resume(other, true)
            assert(resumed and observed and status == nil and result.target == 71)
            self.notifications = {}
            return true
        )LUA");

        auto barrier = world.modify_server_tile({0, 64});
        ASSERT_TRUE(barrier && *barrier);
        (*barrier)->get().collision = CollisionKind::Block;
        check(**npc, R"LUA(
            assert(entity.targetSight(71, 4) == false and not entity.entityInSight(71))
            assert(entity.targetSight(71, 3) == nil)
            -- A resumed action must use a replacement, including its yield.
            local sight = entity.entityInSight
            entity.entityInSight = function(id) return coroutine.yield(id) end
            local ok, id = coroutine.resume(self.tracker, 0.1)
            assert(ok and id == 71)
            local resumed, status, result = coroutine.resume(self.tracker, true)
            entity.entityInSight = sight
            assert(resumed and status == nil and result.target == 71)
            return true
        )LUA");
        (*barrier)->get().collision = CollisionKind::None;

        // A ranged member needs a new position. The ring scan has duplicate
        // points on both sides; an overridden comparator must still run live.
        for (int x = 0; x < 128; ++x) {
            auto floor = world.modify_server_tile({x, 62});
            ASSERT_TRUE(floor && *floor);
            (*floor)->get().collision = CollisionKind::Block;
        }
        JsonObject ranges{{"minRange", 5}, {"maxRange", 7}, {"forceMoveRange", 8}};
        auto coordinator = Stagehand::create(
            root, JsonObject{{"type", "coordinator"},
                             {"scripts", JsonArray{"/stagehands/coordinator.lua", "/scripts/behavior.lua"}},
                             {"position", JsonArray{126, 64}},
                             {"goal", 71},
                             {"minMembers", 1},
                             {"maxMembers", 1},
                             {"npcCombat", JsonObject{{"rangedWeaponRanges", JsonObject{{"default", ranges}}},
                                                      {"meleeWeaponRanges", JsonObject{{"default", ranges}}}}}});
        ASSERT_TRUE(coordinator);
        ASSERT_TRUE(world.add_entity(*coordinator, 73));
        check(**coordinator, R"LUA(
            assert(onRequestJoin(72))
            assert(onRequestTask(72, {taskId="ranged", minMembers=1, maxMembers=1}))
            self.npcBounds = {-0.5,-1,0.5,1}
            self.npcPoly = world.callScriptedEntity(72, "mcontroller.collisionPoly")
            local action = {func="npcCombat", script="/stagehands/coordinator/npccombat.lua"}
            assert(runFunction(action))
            local p = onGetResource(72, "movePosition")
            assert(world.magnitude(p, world.entityPosition(72)) == 1)
            local positions = {{2,64}, {2,65}, {126.25,64}, {2,64}}
            local goal = {126,64}
            local sample = world.supportedTilePositions
            local mask = sample(self.npcBounds, positions, goal, 0.1)
            assert(#mask == 4 and mask[1] and not mask[2] and mask[3] and mask[4])
            assert(#sample(self.npcBounds, {}, goal) == 0)
            assert(not pcall(sample, self.npcBounds, {positions[1], false}, goal))
            local large = {}
            for i = 1, 4096 do large[i] = positions[2] end
            assert(#sample(self.npcBounds, large, goal) == 4096)
            large[4097] = positions[1]
            assert(not pcall(sample, self.npcBounds, large, goal))
            -- Compare duplicate and fractional ring points against the live
            -- scalar helper. A replacement must disable batching on this call.
            local points = attackPositionsInRange(7.25, 4.25, goal)
            world.supportedTilePositions = function() error("unexpected batch") end
            local scalar = attackPositionsInRange(7.25, 4.25, goal)
            world.supportedTilePositions = sample
            assert(#points == #scalar and #points >= 4)
            for i, point in ipairs(points) do
              assert(point[1] == scalar[i][1] and point[2] == scalar[i][2])
            end
            self.memberResources[72]:set("movePosition", nil)
            local magnitude = world.magnitude
            world.magnitude = function(a,b)
              local distance = magnitude(a,b)
              return b[1] == 2 and -distance or distance
            end
            assert(runFunction(action))
            p = onGetResource(72, "movePosition")
            assert(magnitude(p, world.entityPosition(72)) == 11)
            world.magnitude = magnitude
            assert(onRequestTask(72, {taskId="melee", minMembers=1, maxMembers=1}))
            setMeleeAttackerPositions()
            p = onGetResource(72, "meleePosition")
            assert(magnitude(p, goal) == 5 and magnitude(p, world.entityPosition(72)) == 1)
            world.magnitude = function(a,b)
              local distance = magnitude(a,b)
              return a[1] == 2 and -distance or distance
            end
            setMeleeAttackerPositions()
            p = onGetResource(72, "meleePosition")
            return magnitude(p, goal) == 5 and magnitude(p, world.entityPosition(72)) == 9
        )LUA");
        ASSERT_TRUE(world.remove_entity(73, false));
        ASSERT_TRUE(world.remove_entity(71, false));
        check(**npc, "return entity.targetSight(71, 4) == nil and not entity.entityInSight(71)");
        addTarget(10);
        check(**npc, "return entity.targetSight(71, 4) == nil and entity.targetSight(71, 8)");
        ASSERT_TRUE(world.remove_entity(71, false));
        ASSERT_TRUE(world.remove_entity(72, false));
    });

const GameTestRegistration COORDINATOR_RECT_OVERRIDE(
    "InteractionEntities", "CoordinatorRespectsCustomFootprintProvider", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = make_entity_asset_root(fixture, *directory,
                                           {{"scripts/rect.lua", R"LUA(
            rect = {}
            function rect.translate(bounds, point)
              self.samples = self.samples + 1
              return {0, 0, 0, 0}
            end
        )LUA"}});
        ASSERT_TRUE(root) << root.error().what();
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage);
        auto server = WorldServer::create(**root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto coordinator = Stagehand::create(
            **root, JsonObject{{"type", "coordinator"},
                               {"scripts", JsonArray{"/stagehands/coordinator.lua", "/scripts/behavior.lua"}},
                               {"position", JsonArray{64, 64}},
                               {"minMembers", 1},
                               {"maxMembers", 1}});
        ASSERT_TRUE(coordinator);
        ASSERT_TRUE((*server)->add_entity(*coordinator, 73));
        auto result = (*coordinator)->eval_script(R"LUA(
            require "/stagehands/coordinator/npccombat.lua"
            self.npcBounds, self.samples = {-0.5, -1, 0.5, 1}, 0
            local points = attackPositionsInRange(2, 2, {64, 64})
            return #points == 0 and self.samples == 12
        )LUA");
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_TRUE(*result);
        EXPECT_EQ(**result, LuaValue(true));
        ASSERT_TRUE((*server)->remove_entity(73, false));
    });

const GameTestRegistration ACTOR_PERCEPTION(
    "InteractionEntities", "ActorPerceptionKeepsLiveFactionsAndWrappedMembership",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(File::create_directory(File::relative_to(*directory, "assets")));
        auto root = headless_player_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        PlayerWorldContext setup;
        auto started = setup.init(**root, Vec2F(3, 1024));
        ASSERT_TRUE(started) << started.error().what();
        auto& world = *setup.world;
        auto monsters = (*root)->content().get<MonsterDatabase>();
        auto npcs = (*root)->content().get<NpcDatabase>();
        auto shots = (*root)->content().get<ProjectileDatabase>();
        ASSERT_TRUE(monsters && npcs && shots);
        auto variant =
            (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(variant);
        auto monster = (*monsters)->create_monster(std::move(*variant), 1);
        ASSERT_TRUE(monster);
        (*monster)->set_position({2047, 1024});
        ASSERT_TRUE(world.add_entity(*monster, 71));
        auto villager = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(villager);
        villager->scripts.clear();
        auto npc = (*npcs)->create_npc(std::move(*villager));
        ASSERT_TRUE(npc);
        (*npc)->set_position({2, 1024});
        ASSERT_TRUE(world.add_entity(*npc, 72));
        // Warm the same wrapped window, then change eligibility without moving
        // either registration or advancing the world.
        auto expectTarget = [&](EntityId expected) {
            auto target = world.get_interactive_in_range({0, 1024}, {0, 1024}, 5);
            ASSERT_TRUE(target) << target.error().what();
            EXPECT_EQ(*target ? (*target)->entity_id() : NULL_ENTITY_ID, expected);
        };
        ASSERT_TRUE((*npc)->eval_script("npc.setInteractive(false)"));
        ASSERT_TRUE((*monster)->eval_script("monster.setInteractive(false)"));
        expectTarget(NULL_ENTITY_ID);
        ASSERT_TRUE((*npc)->eval_script("npc.setInteractive(true)"));
        expectTarget(72);
        ASSERT_TRUE((*npc)->eval_script("npc.setInteractive(false)"));
        ASSERT_TRUE((*monster)->eval_script("monster.setInteractive(true)"));
        expectTarget(71);
        ASSERT_TRUE((*monster)->eval_script("monster.setInteractive(false)"));
        expectTarget(NULL_ENTITY_ID);
        auto shot = (*shots)->create_projectile("grenade", JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(shot);
        (*shot)->set_initial_position({1, 1024});
        ASSERT_TRUE(world.add_entity(*shot, 73));
        ASSERT_TRUE((*monster)->eval_script(R"(
            monster.setDamageTeam({type='enemy',team=4})
            monster.setAggressive(true)
            function choose()
              monster.setDamageTeam({type='enemy',team=5})
              return world.entityCanDamage(71,72)
            end
        )"));
        ASSERT_TRUE((*npc)->eval_script(R"(
            npc.setDamageTeam({type='enemy',team=4})
            npc.setAggressive(false)
        )"));
        LuaStoredEntityScript caller(**root);
        auto stop = make_scope_exit([&] { EXPECT_TRUE(caller.uninit()); });
        ASSERT_TRUE(caller.init(world));
        auto checked = caller.eval<bool>(R"(
            local origin = {0, 1024}
            local opts = {includedTypes={'creature'}, boundMode='Position', order='nearest'}
            local actors = world.entityQuery(origin, 5, opts)
            assert(#actors == 3 and actors[1] == 71 and actors[2] == 72)
            local player = actors[3]
            local filtered = world.entityQuery(origin, 2, {
              includedTypes={'creature'}, boundMode='Position', order='nearest'})
            assert(#filtered == 2 and filtered[1] == 71 and filtered[2] == 72)
            local shuffled = world.entityQuery(origin, 2, {
              includedTypes={'creature'}, boundMode='Position', order='random'})
            table.sort(shuffled)
            assert(#shuffled == 2 and shuffled[1] == 71 and shuffled[2] == 72)
            assert(world.playerQuery(origin, 5)[1] == player)
            assert(world.npcQuery(origin, 5)[1] == 72)
            assert(world.monsterQuery(origin, 5)[1] == 71)
            assert(#world.entities({includedTypes={'creature'}}) == 3)
            local box = world.entityQuery({-5,1019}, {5,1029},
              {includedTypes={'creature'},boundMode='MetaBoundBox',order='random'})
            table.sort(box)
            local expectedBox = {71,72,player}
            table.sort(expectedBox)
            assert(table.concat(box, ',') == table.concat(expectedBox, ','))
            assert(#world.entityQuery(origin, 5, {includedTypes={'mobile'}}) == 4)
            local all = world.entityLineQuery(origin, {4,1024}, {boundMode='MetaBoundBox'})
            local actorsOnLine = world.entityLineQuery(origin, {4,1024},
              {includedTypes={'creature'}, boundMode='MetaBoundBox'})
            local expected = {}
            for _, id in ipairs(all) do
              if id ~= 73 then expected[#expected+1] = id end
            end
            assert(#expected == #all - 1 and #expected >= 2)
            assert(table.concat(actorsOnLine, ',') == table.concat(expected, ','))
            assert(#world.npcQuery(origin, 5, {includedTypes={'monster'}}) == 0)
            local subset = {includedTypes={'npc','monster'}, withoutEntityId=71}
            local nearby = world.entityQuery(origin, 5, subset)
            assert(#nearby == 1 and nearby[1] == 72)
            local players = world.entities({includedTypes={'player','npc'}, withoutEntityId=72})
            assert(#players == 1 and players[1] == player)
            assert(#world.entityQuery(origin, 5, {includedTypes={}}) == 0)
            assert(#world.monsterQuery(origin, 5, {withoutEntityId=71}) == 0)
            assert(#world.entityQuery(origin, 5, opts) == 3)
            assert(world.entityAggressive(71) and not world.entityAggressive(72))
            assert(not world.entityCanDamage(71,72) and world.entityCanDamage(71,player))
            assert(not world.entityCanDamage(71,71) and not world.entityCanDamage(99999,99999))
            local chosen = world.entityQuery(origin, 5, {includedTypes={'monster'},callScript='choose'})
            assert(#chosen == 1 and chosen[1] == 71 and world.entityDamageTeam(71).team == 5)
            assert(world.entityCanDamage(71,72))
            opts.withoutEntityId = player
            local next = world.entityQuery({2047,1024}, 3, opts)
            return #next == 2 and next[1] == 71 and next[2] == 72
        )");
        ASSERT_TRUE(checked) << checked.error().what();
        ASSERT_TRUE(checked->value_or(false));

        // The Lua predicate uses the faction matrix even for the same ID.
        // Team-zero PvP can target itself by that matrix, unlike physical hits.
        ASSERT_TRUE((*monster)->eval_script("monster.setDamageTeam({type='pvp',team=0})"));
        auto pvp = caller.eval<bool>("return world.entityCanDamage(71,71)");
        ASSERT_TRUE(pvp) << pvp.error().what();
        EXPECT_TRUE(pvp->value_or(false));
        ASSERT_TRUE((*monster)->eval_script("monster.setDamageTeam({type='pvp',team=1})"));
        auto allied = caller.eval<bool>("return world.entityCanDamage(71,71)");
        ASSERT_TRUE(allied) << allied.error().what();
        EXPECT_FALSE(allied->value_or(true));

        // Remove a future candidate, then recycle its ID for a different kind.
        // A nested walk sees the replacement; the original walk must not.
        auto const bounds = RectF(-5, 1019, 5, 1029);
        List<EntityId> order;
        ASSERT_TRUE(
            world.for_each_actor(bounds,
                                 [&](auto const& owner) -> std::expected<void, StarException> {
                                     order.push_back(owner->entity_id());
                                     return {};
                                 }));
        ASSERT_EQ(order.size(), 3u);
        auto replace = order.back() == setup.player->entity_id() ? order[1] : order.back();
        auto replacement =
            (*shots)->create_projectile("grenade", JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(replacement);
        (*replacement)->set_initial_position({1, 1024});
        List<EntityId> seen, nested;
        auto visited =
            world.for_each_actor(bounds,
                                 [&](auto const& owner) -> std::expected<void, StarException> {
                                     seen.push_back(owner->entity_id());
                                     if (seen.size() != 1)
                                         return {};
                                     if (auto removed = world.remove_entity(replace, false);
                                         !removed)
                                         return std::unexpected(std::move(removed.error()));
                                     if (auto added = world.add_entity(*replacement, replace);
                                         !added)
                                         return std::unexpected(std::move(added.error()));
                                     return world
                                         .for_each_actor(bounds,
                                                         [&](auto const& other)
                                                             -> std::expected<void, StarException> {
                                                             nested.push_back(other->entity_id());
                                                             return {};
                                                         });
                                 });
        ASSERT_TRUE(visited) << visited.error().what();
        ASSERT_EQ(world.entity(replace), *replacement);
        order.erase(std::ranges::find(order, replace));
        EXPECT_EQ(seen, order);
        EXPECT_EQ(nested, order);
        auto remaining = caller.eval<bool>(R"(
            local actors = world.entities({includedTypes={'creature'}})
            return #actors == 2 and not world.entityCanDamage(71,99999)
        )");
        ASSERT_TRUE(remaining) << remaining.error().what();
        EXPECT_TRUE(remaining->value_or(false));

        // Cross the two-partition threshold with rejected corners interleaved
        // among targets. Distinct distances give an unambiguous expected order.
        auto wave =
            (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(wave);
        for (int i = 0; i < 128; ++i) {
            auto target = (*monsters)->create_monster(*wave, 1);
            ASSERT_TRUE(target);
            (*target)->set_position(i % 2 ? Vec2F(120, 1044) : Vec2F(100 + i / 8.f, 1024));
            ASSERT_TRUE(world.add_entity(*target, 1000 + i));
        }
        auto ordered = caller.eval<bool>(R"(
            local ids = world.monsterQuery({100,1024}, 21, {boundMode='Position', order='nearest'})
            assert(#ids == 64)
            for i,id in ipairs(ids) do assert(id == 1000 + 2*(i-1)) end
            -- Keep only one key after removing earlier candidates. A single
            -- accepted key still indexes its original, non-compacted row.
            local opts = {boundMode='Position', order='nearest'}
            local lone = world.monsterQuery({115.75,1024}, 0.125, opts)
            assert(#lone == 1 and lone[1] == 1126)
            assert(#world.monsterQuery({115.875,1024}, 0.0625, opts) == 0)
            -- A reused options table may still contain center/radius. A box
            -- takes precedence for both membership and nearest distance.
            local box = world.monsterQuery({100,1023}, {101,1025}, opts)
            assert(#box == 5 and box[1] == 1004)
            local unsorted = world.monsterQuery({100,1024}, 21, {boundMode='Position'})
            table.sort(unsorted)
            assert(table.concat(unsorted, ',') == table.concat(ids, ','))
            return true
        )");
        ASSERT_TRUE(ordered) << ordered.error().what();
        EXPECT_TRUE(ordered->value_or(false));
    });

const GameTestRegistration VEHICLE_SEATS(
    "InteractionEntities", "VehicleEnabledSeatsAndAnchorOrder", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, {128, 128}, std::move(*file));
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
        auto releaseBroken = make_scope_exit([&] { EXPECT_TRUE((*broken)->uninit()); });
        auto error = (*broken)->interact(request);
        ASSERT_FALSE(error);
        EXPECT_NE(std::string_view(error.error().what()).find("missing-candidate"),
                  std::string_view::npos);
        ASSERT_TRUE((*broken)->eval_script("function onInteraction() return 'ShowPopup' end"));
        expect_action(**broken, request, InteractActionType::ShowPopup);
    });

const GameTestRegistration VEHICLE_CONTROL(
    "InteractionEntities", "VehicleControlSnapshotsAreAtomicAndPerSender", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, {128, 128}, std::move(*file));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto config = Json::parse(R"({
    "name":"vehicle-control-test", "script":"/scripts/util.lua", "boundBox":[-1,-1,1,1],
    "slaveControlHeartbeat":1, "movementSettings":{},
    "animation":{"animatedParts":{"stateTypes":{},"parts":{"body":{"properties":{"seat":[0,0]}}}}},
    "loungePositions":{"a":{"part":"body","partAnchor":"seat"},
                       "b":{"part":"body","partAnchor":"seat"}}
  })");
        ASSERT_TRUE(config) << config.error().what();
        float timeStep = root.timing().time_step();
        auto vehicle = Vehicle::create(root, *config, "/",
                                       JsonObject{{"slaveControlTimeout", 2.5f * timeStep}});
        ASSERT_TRUE(vehicle) << vehicle.error().what();
        (*vehicle)->set_position({20, 20});
        ASSERT_TRUE((*vehicle)->init(**world, 1, EntityMode::Master));
        auto release = make_scope_exit([&] { EXPECT_TRUE((*vehicle)->uninit()); });

        constexpr ConnectionId FIRST = 17;
        constexpr ConnectionId SECOND = 31;
        auto expectLua = [&](String const& code, bool expected) {
            auto value = (*vehicle)->eval_script(code);
            ASSERT_TRUE(value) << value.error().what();
            ASSERT_TRUE(*value);
            EXPECT_EQ(**value, LuaValue(expected)) << code.utf8();
        };

        // No query or control_on has created either key before the first heartbeat.
        ASSERT_TRUE((*vehicle)->receive_message(FIRST, "CoNtRoL_AlL",
                                                {0, JsonArray{"jUmP", "Walk", "Walk"}}));
        expectLua("return vehicle.controlHeld('a', 'Jump') and vehicle.shiftingHeld('a')", true);
        ASSERT_TRUE((*vehicle)->receive_message(SECOND, "control_on", {0, "Jump"}));
        ASSERT_TRUE((*vehicle)->receive_message(FIRST, "control_all", {1, JsonArray{"Jump"}}));
        ASSERT_TRUE((*vehicle)->lounge_control(0, LoungeControl::Up));
        ASSERT_TRUE((*vehicle)->receive_message(FIRST, "control_all", {0, JsonArray{"Right"}}));
        expectLua("return vehicle.controlHeld('a', 'Right') and vehicle.controlHeld('a', 'Jump') "
                  "and vehicle.controlHeld('a', 'Up') and not vehicle.shiftingHeld('a')",
                  true);
        ASSERT_TRUE((*vehicle)->receive_message(FIRST, "control_all", {0, JsonArray{}}));
        expectLua("return not vehicle.controlHeld('a', 'Right') "
                  "and vehicle.controlHeld('a', 'Jump') and vehicle.controlHeld('b', 'Jump') "
                  "and vehicle.controlHeld('a', 'Up')",
                  true);
        ASSERT_TRUE((*vehicle)->receive_message(SECOND, "control_off", {0, "Jump"}));
        ASSERT_TRUE((*vehicle)->receive_message(SECOND, "control_off", {0, "AltFire"}));
        expectLua("return vehicle.controlHeld('a', 'Jump') or vehicle.controlHeld('a', 'AltFire')",
                  false);

        ASSERT_TRUE(
            (*vehicle)->eval_script("message.setHandler('WireProbe', function(name, isLocal, arg) "
                                    "return {name, isLocal, arg} end)"));
        auto custom = (*vehicle)->receive_message(SERVER_CONNECTION_ID, "WireProbe", {42});
        ASSERT_TRUE(custom) << custom.error().what();
        ASSERT_TRUE(*custom && std::holds_alternative<Json>(**custom));
        EXPECT_EQ(std::get<Json>(**custom), Json(JsonArray{"WireProbe", true, 42}));

        // Two ticks leave half a tick on each sender's lease.
        ASSERT_TRUE((*vehicle)->receive_message(FIRST, "control_on", {0, "Right"}));
        ASSERT_TRUE((*vehicle)->receive_message(SECOND, "control_on", {0, "Down"}));
        ASSERT_TRUE((*vehicle)->update(timeStep, 0));
        ASSERT_TRUE((*vehicle)->update(timeStep, 1));
        expectLua("return vehicle.controlHeld('a', 'Up')", false);
        auto invalid = (*vehicle)->dispatch_message(FIRST, "control_all",
                                                    {0, JsonArray{"Left", "NotAControl"}});
        ASSERT_FALSE(invalid);
        auto const& origin = invalid.error().diagnostic_summary()->entity;
        ASSERT_TRUE(origin);
        EXPECT_EQ(origin->type, "vehicle");
        EXPECT_EQ(origin->name, "vehicle-control-test");
        EXPECT_EQ(origin->stage, "receiveMessage");
        EXPECT_EQ(origin->id, 1);
        EXPECT_EQ(origin->mode, "Master");
        EXPECT_FALSE(
            (*vehicle)->receive_message(FIRST, "control_all",
                                        {0, JsonArray{"Left", Json(std::string("Jump\xff"))}}));
        EXPECT_FALSE((*vehicle)->receive_message(FIRST, String(std::string("control_all_\xff")),
                                                 {0, JsonArray{"Left"}}));

        expectLua("return vehicle.controlHeld('a', 'Right') "
                  "and not vehicle.controlHeld('a', 'Left')",
                  true);
        ASSERT_TRUE((*vehicle)->receive_message(SECOND, "AiM", {0, 12, 34}));
        EXPECT_FALSE((*vehicle)->receive_message(FIRST, "aim", {0, 99, "invalid"}));
        expectLua("local aim = vehicle.aimPosition('a'); return aim[1] == 12 and aim[2] == 34",
                  true);
        // The rejected packets did not extend FIRST's lease. SECOND's valid aim did.
        ASSERT_TRUE((*vehicle)->update(timeStep, 2));
        expectLua("return not vehicle.controlHeld('a', 'Right') "
                  "and not vehicle.controlHeld('b', 'Jump') and vehicle.controlHeld('a', 'Down')",
                  true);
        ASSERT_TRUE((*vehicle)->dispatch_message(FIRST, "control_all", {0, JsonArray{"Left"}}));
        expectLua("return vehicle.controlHeld('a', 'Left') "
                  "and not vehicle.controlHeld('a', 'Right')",
                  true);
    });

const GameTestRegistration ENTITY_DISK_REPAIR(
    "InteractionEntities", "DiskRepairRestoresMonsterNpcAndVehicleState", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = make_entity_asset_root(fixture, *directory,
                                           {
                                               {"_metadata", R"({
    "name":"entity_disk_repair_fixture",
    "errorHandlers":{
      "monster":["/entity-disk-repair.lua"],
      "npc":["/entity-disk-repair.lua"],
      "vehicle":["/entity-disk-repair.lua"]
    }
  })"},
                                               {"entity-disk-repair.lua", R"(
    function error(store, message)
      assert(message:find("scriptStorage", 1, true), message)
      local state = store.state or store
      state.scriptStorage = {repairMarker = "restored"}
      return store
    end
  )"},
                                               {"entity-disk-repair.vehicle", R"({
    "name":"entity-disk-repair-vehicle", "script":"/scripts/util.lua", "boundBox":[-1,-1,1,1],
    "slaveControlTimeout":1, "slaveControlHeartbeat":1, "movementSettings":{},
    "animation":{"animatedParts":{"stateTypes":{},"parts":{}}}
  })"},
                                           });
        ASSERT_TRUE(root) << root.error().what();

        auto removeScriptStorage = [](Json const& state) { return state.erase("scriptStorage"); };
        auto scriptStorage = [](Json const& state) { return state.get("scriptStorage"); };
        Json restoredStorage = JsonObject{{"repairMarker", "restored"}};

        auto monsters = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(monsters) << monsters.error().what();
        auto poptop =
            (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(poptop) << poptop.error().what();
        auto monster = (*monsters)->create_monster(std::move(*poptop), 1);
        ASSERT_TRUE(monster) << monster.error().what();
        Vec2F monsterPosition(17.5f, 27.25f);
        (*monster)->set_position(monsterPosition);
        auto monsterStore = (*monster)->disk_store().and_then(removeScriptStorage);
        ASSERT_TRUE(monsterStore) << monsterStore.error().what();
        auto restoredMonster = (*monsters)->disk_load_monster(*monsterStore);
        ASSERT_TRUE(restoredMonster) << restoredMonster.error().what();
        EXPECT_EQ((*restoredMonster)->type_name(), String("poptop"));
        EXPECT_EQ((*restoredMonster)->position(), monsterPosition);
        EXPECT_EQ((*restoredMonster)->disk_store().and_then(scriptStorage), restoredStorage);

        auto npcs = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(npcs) << npcs.error().what();
        auto villager = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(villager) << villager.error().what();
        auto npc = (*npcs)->create_npc(std::move(*villager));
        ASSERT_TRUE(npc) << npc.error().what();
        Vec2F npcPosition(37.5f, 47.25f);
        (*npc)->set_position(npcPosition);
        auto npcStore = (*npc)->disk_store().and_then(removeScriptStorage);
        ASSERT_TRUE(npcStore) << npcStore.error().what();
        auto restoredNpc = (*npcs)->disk_load_npc(*npcStore);
        ASSERT_TRUE(restoredNpc) << restoredNpc.error().what();
        EXPECT_EQ((*restoredNpc)->npc_type(), String("villager"));
        EXPECT_EQ((*restoredNpc)->position(), npcPosition);
        EXPECT_EQ((*restoredNpc)->disk_store().and_then(scriptStorage), restoredStorage);

        auto vehicles = (*root)->content().get<VehicleDatabase>();
        ASSERT_TRUE(vehicles) << vehicles.error().what();
        auto vehicle = (*vehicles)->create("entity-disk-repair-vehicle", JsonObject{});
        ASSERT_TRUE(vehicle) << vehicle.error().what();
        Vec2F vehiclePosition(57.5f, 67.25f);
        (*vehicle)->set_position(vehiclePosition);
        auto vehicleStore = (*vehicles)->disk_store(**vehicle);
        ASSERT_TRUE(vehicleStore) << vehicleStore.error().what();
        auto brokenState = vehicleStore->get("state").and_then(removeScriptStorage);
        ASSERT_TRUE(brokenState) << brokenState.error().what();
        auto brokenVehicle = vehicleStore->set("state", std::move(*brokenState));
        ASSERT_TRUE(brokenVehicle) << brokenVehicle.error().what();
        auto restoredVehicle = (*vehicles)->disk_load(*brokenVehicle);
        ASSERT_TRUE(restoredVehicle) << restoredVehicle.error().what();
        EXPECT_EQ((*restoredVehicle)->name(), String("entity-disk-repair-vehicle"));
        EXPECT_EQ((*restoredVehicle)->position(), vehiclePosition);
        EXPECT_EQ((*restoredVehicle)->disk_store().and_then(scriptStorage), restoredStorage);
    });

const GameTestRegistration VEHICLE_DUPLICATE(
    "InteractionEntities", "VehicleCatalogDuplicateReportsSecondScannedAsset",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root =
            make_entity_asset_root(fixture, *directory,
                                   {
                                       {"_metadata", R"({"name":"vehicle_duplicate_fixture"})"},
                                       {"vehicle-duplicate-probe/a.vehicle",
                                        R"({"name":"vehicle-duplicate-probe"})"},
                                       {"vehicle-duplicate-probe/b.vehicle",
                                        R"({"name":"vehicle-duplicate-probe"})"},
                                   });
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto files = (*assets)->scan_extension("vehicle");
        ASSERT_TRUE(files) << files.error().what();
        // The extension index, not filename order, determines which declaration is rejected.
        auto duplicates = files->get() | std::views::filter([](auto const& file) {
                              return file.string() == "/vehicle-duplicate-probe/a.vehicle" ||
                                     file.string() == "/vehicle-duplicate-probe/b.vehicle";
                          });
        auto first = duplicates.begin();
        ASSERT_TRUE(first != duplicates.end());
        auto second = std::next(first);
        ASSERT_TRUE(second != duplicates.end());

        auto catalog = (*root)->content().get<VehicleDatabase>();
        ASSERT_FALSE(catalog);
        auto const& diagnostic = *catalog.error().diagnostic_summary();
        EXPECT_EQ(diagnostic.asset, second->string().utf8()) << catalog.error().what();
        EXPECT_TRUE(diagnostic.reason.contains("'vehicle-duplicate-probe'"))
            << catalog.error().what();
        EXPECT_TRUE(diagnostic.assetProvider.contains("vehicle_duplicate_fixture"))
            << catalog.error().what();
    });

const GameTestRegistration VEHICLE_RELATIVE_ASSETS(
    "InteractionEntities", "VehicleCatalogResolvesRelativeScriptAndAnimation",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root =
            make_entity_asset_root(fixture, *directory,
                                   {
                                       {"vehicle-relative-probe/catalog/drive.vehicle", R"({
    "name":"vehicle-relative-probe", "script":"scripts/drive.lua", "boundBox":[-1,-1,1,1],
    "slaveControlTimeout":1, "slaveControlHeartbeat":1, "movementSettings":{},
    "animation":"anim/drive.animation"
  })"},
                                       {"vehicle-relative-probe/catalog/scripts/drive.lua", R"(
    function onInteraction()
      local mount = animator.partPoint("body", "mount")
      return {"Message", {"relative-script", mount[1], mount[2]}}
    end
  )"},
                                       {"vehicle-relative-probe/catalog/anim/drive.animation", R"({
    "animatedParts":{"stateTypes":{},"parts":{"body":{"properties":{"mount":[3,-2]}}}}
  })"},
                                   });
        ASSERT_TRUE(root) << root.error().what();
        auto vehicles = (*root)->content().get<VehicleDatabase>();
        ASSERT_TRUE(vehicles) << vehicles.error().what();
        auto vehicle = (*vehicles)->create("vehicle-relative-probe");
        ASSERT_TRUE(vehicle) << vehicle.error().what();
        auto file = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(file) << file.error().what();
        auto world = WorldServer::create(**root, {128, 128}, std::move(*file));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ASSERT_TRUE((*vehicle)->init(**world, 1, EntityMode::Master));
        auto release = make_scope_exit([&] { EXPECT_TRUE((*vehicle)->uninit()); });
        expect_action(**vehicle, {37, {13, 19}, 1, {0, 0}}, InteractActionType::Message,
                      JsonArray{"relative-script", 3, -2});
    });

const GameTestRegistration VEHICLE_TYPE_REPAIR(
    "InteractionEntities", "VehicleDiskRepairSwitchesTypeAfterPartialLoad", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = make_entity_asset_root(fixture, *directory,
                                           {
                                               {"_metadata", R"({
    "name":"vehicle_type_repair_fixture",
    "errorHandlers":{"vehicle":["/vehicle-type-repair.lua"]}
  })"},
                                               {"vehicle-type-repair.lua", R"(
    function error(store, message)
      assert(message:find("scriptStorage", 1, true), message)
      assert(store.name == "vehicle-before-repair" and store.dynamicConfig.name == "old-shadow")
      store.name = "vehicle-after-repair"
      store.dynamicConfig = {name = "new-shadow", interactive = true}
      store.state.movement.position = {11.5, 22.25}
      store.state.persistent = false
      store.state.scriptStorage = {repairMarker = "switched"}
      return store
    end
  )"},
                                               {"vehicle-before-repair.vehicle", R"({
    "name":"vehicle-before-repair", "script":"/scripts/util.lua", "boundBox":[-1,-1,1,1],
    "slaveControlTimeout":1, "slaveControlHeartbeat":1, "movementSettings":{},
    "persistent":true, "interactive":false,
    "animation":{"animatedParts":{"stateTypes":{},"parts":{}}}
  })"},
                                               {"vehicle-after-repair.vehicle", R"({
    "name":"vehicle-after-repair", "script":"/scripts/util.lua", "boundBox":[-2,-3,4,5],
    "slaveControlTimeout":1, "slaveControlHeartbeat":1, "movementSettings":{},
    "interactive":false, "animation":{"animatedParts":{"stateTypes":{},"parts":{}}}
  })"},
                                           });
        ASSERT_TRUE(root) << root.error().what();
        auto vehicles = (*root)->content().get<VehicleDatabase>();
        ASSERT_TRUE(vehicles) << vehicles.error().what();
        auto source =
            (*vehicles)->create("vehicle-before-repair", JsonObject{{"name", "old-shadow"}});
        ASSERT_TRUE(source) << source.error().what();
        (*source)->set_position({57.5f, 67.25f});
        auto original = (*vehicles)->disk_store(**source);
        ASSERT_TRUE(original) << original.error().what();
        // The load applies movement, damage team and persistence before reading scriptStorage.
        auto state = original->get("state").and_then(
            [](Json const& value) { return value.erase("scriptStorage"); });
        ASSERT_TRUE(state) << state.error().what();
        auto broken = original->set("state", std::move(*state));
        ASSERT_TRUE(broken) << broken.error().what();

        auto repaired = (*vehicles)->disk_load(*broken);
        ASSERT_TRUE(repaired) << repaired.error().what();
        String const repairedType("vehicle-after-repair");
        Json const repairedConfig = JsonObject{{"name", "new-shadow"}, {"interactive", true}};
        auto expectReplacement = [&](Vehicle const& vehicle) {
            EXPECT_EQ(vehicle.name(), repairedType);
            EXPECT_EQ(vehicle.meta_bound_box(), RectF(Vec2F(-2, -3), Vec2F(4, 5)));
            EXPECT_EQ(vehicle.dynamic_config(), repairedConfig);
            EXPECT_TRUE(vehicle.is_interactive());
        };
        expectReplacement(**repaired);
        EXPECT_EQ((*repaired)->position(), Vec2F(11.5f, 22.25f));
        EXPECT_FALSE((*repaired)->persistent());
        auto stored = (*vehicles)->disk_store(**repaired);
        ASSERT_TRUE(stored) << stored.error().what();
        EXPECT_EQ(stored->get<String>("name"), repairedType);
        EXPECT_EQ(stored->get("dynamicConfig"), repairedConfig);
        auto storedState = stored->get("state");
        ASSERT_TRUE(storedState) << storedState.error().what();
        EXPECT_EQ(storedState->get("scriptStorage"),
                  Json(JsonObject{{"repairMarker", "switched"}}));
        auto diskReload = (*vehicles)->disk_load(*stored);
        ASSERT_TRUE(diskReload) << diskReload.error().what();
        expectReplacement(**diskReload);
        EXPECT_EQ((*vehicles)->disk_store(**diskReload), *stored);

        auto factory = (*root)->content().get<EntityFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        NetCompatibilityRules rules;
        auto network = (*factory)->net_store_entity(*repaired, rules);
        ASSERT_TRUE(network) << network.error().what();
        auto netReload = (*vehicles)->net_load(*network, rules);
        ASSERT_TRUE(netReload) << netReload.error().what();
        expectReplacement(**netReload);
    });

}  // namespace
