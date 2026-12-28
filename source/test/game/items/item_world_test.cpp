import star.json;
import star.set;
import star.string;
import star.color;
import star.list;
import star.hash;
import star.string_view;
import star.thread;
import star.asset_path;
import star.strong_typedef;
import star.bi_map;
import star.ordered_map;
import star.ref_ptr;
import star.logging;
import std;
import star.drawable;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.test_universe;
import star.content_runtime;

#include "gtest/gtest.h"

import star.item_database;
import star.item_bag;
import star.player_inventory;
import star.inventory_types;
import star.net_compatibility;
import star.map;
import star.byte_array;
import star.format;
import star.game_test;
import star.algorithm;
import star.file;
import star.random;
import star.player_log;
import star.collection_database;
import star.entity;
import star.player;
import star.player_blueprints;
import star.player_codexes;
import star.player_factory;
import star.object_database;
import star.damage;
import star.damage_types;
import star.light_source;
import star.client_context;
import star.casting;
import star.codex_item;
import star.blueprint_item;
import star.fireable_item;
import star.fireable_item_lua_bindings;
import star.game_types;
import star.uuid;
import star.vector;
import star.rect;
import star.world_server;
import star.world;
import star.liquid_types;
import star.lua;
import star.lua_root;
import star.net_packets;
import star.player_lua_bindings;
import star.warping;
import star.world_client_state;
import star.world_tiles;
import star.collision_block;
import star.object;
import star.object_item;
import star.test_player_world;
import star.thrown_item;
import star.material_database;
import star.material_types;
import star.tile_entity;
import star.rpc_promise;
import star.player_universe_map;
import star.system_world;
import star.test_item;

using namespace Star;
using namespace Star::item_test;

const GameTestRegistration UNIVERSE_MAP_LUA_BINDINGS(
    "PlayerUniverseMapTest", "LuaBindingsPreserveShapeOrderAndTargetIdentity",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto factory = root.content().get<PlayerFactory>();
        if (!fixture.check(bool(factory), "load player factory"))
            return;
        auto player = (*factory)->create();
        if (!fixture.check(bool(player), "create player"))
            return;
        auto lua = LuaRoot::create(root);
        if (!fixture.check(bool(lua), "create Lua root"))
            return;
        auto context = (*lua)->create_context(StringList{});
        if (!fixture.check(bool(context), "create Lua context"))
            return;
        auto callbacks = lua_bindings::make_player_callbacks(root, **player);
        if (!fixture.check(bool(callbacks), "create production player callbacks"))
            return;
        if (!fixture.check(bool(context->set_callbacks("player", *callbacks)),
                           "register player callbacks"))
            return;

        auto disconnected = context->eval<bool>(R"(
    local ok, error = pcall(player.teleportBookmarks)
    return #player.orbitBookmarks() == 0 and not ok
        and string.find(error, "Cannot get universe map of null server uuid", 1, true) ~= nil
  )");
        fixture.check(disconnected == true, disconnected ? "preserve disconnected read behavior"
                                                         : disconnected.error().what());

        auto map = (*player)->universe_map();
        map->set_server_uuid(Uuid::nil());
        Json const location = JsonArray{17, -33, 29};
        Json const system = JsonObject{{"location", location}};
        Json const planet = JsonObject{{"location", location}, {"planet", 1}, {"satellite", 0}};
        Json const sibling = JsonObject{{"location", location}, {"planet", 2}, {"satellite", 0}};
        String const objectHex = "00112233445566778899aabbccddeeff";
        auto bookmark = [](Json target, String name) -> Json {
            return JsonObject{{"target", std::move(target)},
                              {"targetName", "Destination"},
                              {"bookmarkName", std::move(name)},
                              {"icon", "default"}};
        };
        Json const worldBookmark = bookmark(planet, "Shared name");
        Json const objectBookmark = bookmark(objectHex, "Shared name");
        Json const renamedWorld = bookmark(planet, "Different name");
        if (!fixture.check(context->invoke_path<bool>("player.addOrbitBookmark", system,
                                                      objectBookmark) == true &&
                               context->invoke_path<bool>("player.addOrbitBookmark", system,
                                                          worldBookmark) == true,
                           "add both target variants even when their names match"))
            return;
        fixture.check(context->invoke_path<bool>("player.addOrbitBookmark", system, renamedWorld) ==
                          false,
                      "a different name does not create another entry for the same orbit target");
        fixture.check(context->invoke_path<bool>("player.worldHasOrbitBookmark", planet) == true &&
                          context->invoke_path<bool>("player.worldHasOrbitBookmark", sibling) ==
                              false,
                      "world bookmark membership is exact");
        auto systemBookmarks = context->invoke_path<Json>("player.systemBookmarks", system);
        fixture.check(systemBookmarks == Json(JsonArray{worldBookmark, objectBookmark}),
                      systemBookmarks ? "system bookmarks preserve canonical JSON and target order"
                                      : systemBookmarks.error().what());
        auto orbitBookmarks = context->invoke_path<Json>("player.orbitBookmarks");
        fixture.check(orbitBookmarks == Json(JsonArray{JsonArray{location, worldBookmark},
                                                       JsonArray{location, objectBookmark}}),
                      orbitBookmarks
                          ? "global orbit bookmarks preserve the [location, bookmark] pairs"
                          : orbitBookmarks.error().what());
        fixture.check(context->invoke_path<bool>("player.removeOrbitBookmark", system,
                                                 renamedWorld) == true &&
                          context->invoke_path<bool>("player.worldHasOrbitBookmark", planet) ==
                              false,
                      "orbit removal uses target identity rather than the supplied name");

        Json const firstTarget = JsonArray{"InstanceWorld:bookmarktest:-:-", "first"};
        Json const lastTarget = JsonArray{"InstanceWorld:bookmarktest:-:-", "last"};
        Json const first = bookmark(firstTarget, "Shared name");
        Json const last = bookmark(lastTarget, "Shared name");
        Json const renamedFirst = bookmark(firstTarget, "Different name");
        if (!fixture.check(context->invoke_path<bool>("player.addTeleportBookmark", last) == true &&
                               context->invoke_path<bool>("player.addTeleportBookmark", first) ==
                                   true,
                           "add teleport bookmarks with distinct targets in the same world"))
            return;
        fixture.check(context->invoke_path<bool>("player.addTeleportBookmark", renamedFirst) ==
                          false,
                      "a different name does not overwrite a teleport bookmark");
        auto teleportBookmarks = context->invoke_path<Json>("player.teleportBookmarks");
        fixture.check(teleportBookmarks == Json(JsonArray{first, last}),
                      teleportBookmarks
                          ? "teleport bookmarks preserve canonical JSON and target order"
                          : teleportBookmarks.error().what());
        fixture.check(context->invoke_path<bool>("player.removeTeleportBookmark", renamedFirst) ==
                              true &&
                          context->invoke_path<Json>("player.teleportBookmarks") ==
                              Json(JsonArray{last}),
                      "teleport removal leaves the other target in the same world untouched");

        auto coordinate = CelestialCoordinate::create(planet);
        auto uuid = Uuid::from_hex(objectHex.utf8());
        String const stationaryHex = "00112233445566778899aabbccddeeee";
        auto stationaryUuid = Uuid::from_hex(stationaryHex.utf8());
        if (!fixture.check(coordinate && uuid && stationaryUuid,
                           "decode mapped-object fixture keys"))
            return;
        if (!fixture.check(map->add_mapped_coordinate(*coordinate) &&
                               map->add_mapped_object(*coordinate, *uuid, "station",
                                                      CelestialOrbit{*coordinate,
                                                                     -1,
                                                                     1.25,
                                                                     {2.5f, 3.5f}},
                                                      std::make_shared<JsonObject const>(
                                                          JsonObject{{"icon", "custom"}})) &&
                               map->add_mapped_object(*coordinate, *stationaryUuid, "gate"),
                           "record a planet and two mapped objects"))
            return;
        fixture.check(context->invoke_path<bool>("player.isMapped", planet) == true &&
                          context->invoke_path<bool>("player.isMapped", sibling) == false,
                      "Lua exposes the mapped planet without marking its sibling");
        auto objects = context->invoke_path<Json>("player.mappedObjects", system);
        Json const expectedObjects =
            JsonObject{{objectHex,
                        JsonObject{{"typeName", "station"},
                                   {"orbit", JsonObject{{"target", planet},
                                                        {"direction", -1},
                                                        {"enterTime", 1.25},
                                                        {"enterPosition", JsonArray{2.5, 3.5}}}},
                                   {"parameters", JsonObject{{"icon", "custom"}}}}},
                       {stationaryHex, JsonObject{{"typeName", "gate"},
                                                  {"orbit", Json{}},
                                                  {"parameters", JsonObject{}}}}};
        fixture.check(objects == expectedObjects, objects ? "mapped objects preserve UUID keys and "
                                                            "the legacy orbit and parameter fields"
                                                          : objects.error().what());
    });

const GameTestRegistration THROW_TRANSACTION(
    "ItemTest", "ThrownItemChargesOnlyCommittedProjectiles", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(
            write_test_assets(overlay,
                              {{"player.config.patch",
                                R"([{"op":"replace","path":"/genericScriptContexts",
                "value":{"throwProbe":"/throw-owner.lua"}}])"},
                               {"throw-owner.lua", R"(
                function init()
                  message.setHandler("throwProbe", function(_, _, action)
                    local held = player.swapSlotItem()
                    root.setConfiguration("throwReserved", held and held.count or 0)
                    if action == "consume" then
                      player.consumeItem({name="throwprobe", count=1})
                    elseif action == "replace" then
                      player.setSwapSlotItem({name="dirtmaterial", count=2})
                    end
                    return true
                  end)
                end
            )"},
                               {"throw-init.lua", R"(
                function init()
                  world.sendEntityMessage(projectile.sourceEntity(), "throwProbe",
                                          config.getParameter("probeAction"))
                end
            )"},
                               {"throw-item.lua", R"(
                function attemptedFire()
                  root.setConfiguration("throwAttempted", 1)
                end
                function fireTriggered()
                  root.setConfiguration("throwTriggered", item.count())
                  if config.getParameter("failCallback") then error("post-commit") end
                end
            )"},
                               {"probe.thrownitem", R"({"itemName":"throwprobe","rarity":"common",
                "image":"/assetmissing.png","projectileType":"grenade"})"}}));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration);
        PlayerWorldContext context;
        auto initialized = context.init(**root, Vec2F(1024.5f, 1024.5f));
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto& world = *context.world;
        auto& player = *context.player;
        auto inventory = player.inventory();
        ASSERT_TRUE(world.generate_region(RectI(1008, 1008, 1040, 1040)));
        player.aim({1028, 1026});

        enum class Result { Spawned, Cancelled, Rejected, Insufficient, Blocked };
        using enum Result;
        auto readCount = [&](String const& key) {
            return (*configuration)->get(key).and_then(&Json::as<int>);
        };
        auto attempt = [&](int stock, int cost, int remaining, Result result,
                           JsonObject projectile = {}, bool release = false,
                           String type = "grenade", bool failCallback = false) {
            SCOPED_TRACE(
                Star::format("stock={} cost={} type={} release={}", stock, cost, type, release));
            ASSERT_TRUE((*configuration)->set("throwTriggered", -1));
            ASSERT_TRUE((*configuration)->set("throwReserved", -1));
            JsonObject config{{"itemName", "throwprobe"},
                              {"rarity", "common"},
                              {"image", "/assetmissing.png"},
                              {"scripts", JsonArray{"/throw-item.lua"}},
                              {"fireOnRelease", release},
                              {"ammoUsage", cost},
                              {"projectileType", type},
                              {"failCallback", failCallback}};
            // Plain throws must work without a projectileConfig field.
            if (!projectile.empty())
                config["projectileConfig"] = std::move(projectile);
            auto item = ThrownItem::create(**root, std::move(config), "/");
            ASSERT_TRUE(item) << item.error().what();
            ASSERT_EQ((*item)->set_count(stock), 0u);
            ASSERT_TRUE(inventory->set_swap_slot_item(*item));
            ASSERT_TRUE((*item)->init(player, ToolHand::Primary));
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE((*item)->uninit()); });
            auto before = world.entity_ids();
            ASSERT_TRUE((*item)->fire(FireMode::Primary, false, true));
            auto fired = (*item)->update(1.f / 60, FireMode::Primary, false, {});
            if (release) {
                ASSERT_TRUE(fired) << fired.error().what();
                EXPECT_EQ((*item)->count(), stock);
                fired = (*item)->end_fire(FireMode::Primary, false);
            }
            EXPECT_EQ(bool(fired), result != Rejected) << (fired ? "" : fired.error().what());
            if (result == Cancelled) {
                EXPECT_TRUE((*item)->ready());
                EXPECT_FALSE((*item)->firing());
                EXPECT_FALSE((*item)->in_use());
                EXPECT_FALSE((*item)->cooling_down());
                ASSERT_TRUE((*configuration)->set("throwAttempted", 0));
                ASSERT_TRUE((*item)->fire(FireMode::Primary, false, false));
                ASSERT_TRUE((*item)->update(1.f / 60, FireMode::Primary, false, {}));
                ASSERT_TRUE((*item)->end_fire(FireMode::Primary, false));
                EXPECT_EQ(readCount("throwAttempted"), 0);
                ASSERT_TRUE((*item)->fire(FireMode::Primary, false, true));
                EXPECT_EQ(readCount("throwAttempted"), 1);
                ASSERT_TRUE((*item)->update(1.f / 60, FireMode::Primary, false, {}));
                ASSERT_TRUE((*item)->end_fire(FireMode::Primary, false));
            }
            EXPECT_EQ((*item)->count(), remaining);
            EXPECT_EQ(readCount("throwTriggered"),
                      result == Spawned || result == Insufficient ? remaining : -1);
            if (result == Spawned)
                EXPECT_EQ(world.entity_ids().size(), before.size() + 1);
            else
                EXPECT_TRUE(std::ranges::is_permutation(world.entity_ids(), before));
        };

        attempt(10, 1, 10, Cancelled, {}, false, "missing-throw-projectile");
        attempt(1, 1, 1, Cancelled, {{"referenceVelocity", "invalid"}}, true);
        attempt(2, 3, 2, Insufficient, {}, false, "missing-throw-projectile");
        attempt(10, 0, 10, Spawned);
        attempt(10, 3, 7, Spawned, {}, true);
        attempt(1, 1, 0, Spawned, {}, false, "grenade", true);
        auto tile = world.modify_server_tile({1024, 1024});
        ASSERT_TRUE(tile && *tile);
        auto collision = (**tile).get().get_collision();
        (**tile).get().update_collision(CollisionKind::Block);
        attempt(10, 1, 10, Blocked);
        (**tile).get().update_collision(collision);

        // Reject after init, not during construction: the first grenade owns this ID.
        attempt(10, 1, 9, Spawned, {{"uniqueId", "throw-id"}});
        attempt(10, 3, 10, Rejected, {{"uniqueId", "throw-id"}});
        auto duplicate = [](String action) {
            return JsonObject{{"uniqueId", "throw-id"},
                              {"scripts", JsonArray{"/throw-init.lua"}},
                              {"probeAction", action}};
        };
        attempt(5, 3, 4, Rejected, duplicate("consume"));
        EXPECT_EQ(readCount("throwReserved"), 2);
        attempt(1, 1, 0, Rejected, duplicate("replace"));
        EXPECT_EQ(readCount("throwReserved"), 0);
        auto replacement = inventory->swap_slot_item();
        ASSERT_TRUE(replacement);
        EXPECT_EQ(replacement->name(), "dirtmaterial");
        EXPECT_EQ(replacement->count(), 2u);
        auto descriptor = ItemDescriptor::create("throwprobe", 1);
        ASSERT_TRUE(descriptor);
        EXPECT_EQ(inventory->has_count_of_item(*descriptor), 1u);
    });

const GameTestRegistration
    FIREABLE_ITEM_LUA("ItemTest", "LuaFireModeDefaultsAndCooldownGate", [](GameTest&) {
        FireableItem item;
        item.set_cooldown_time(2);
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto script = (*engine)->create_context();
        auto callbacks = lua_bindings::make_fireable_item_callbacks(item);
        ASSERT_TRUE(script && callbacks && script->set_callbacks("fireableItem", *callbacks));
        auto result = script->eval<void>(R"LUA(
            local item = fireableItem
            assert(item.fireMode() == "None" and not pcall(item.ownerEnergy))
            assert(item.fire() == nil and item.fireMode() == "Primary")
            assert(not item.ready() and not pcall(item.fire, "secondary"))
            item.fire("Alt")
            assert(item.fireMode() == "Primary")
            item.endCooldown()
            assert(item.ready() and not item.coolingDown())
            item.fire("aLt")
            assert(item.fireMode() == "Alt")
            item.setCooldown(3)
            assert(item.coolingDown() and item.windingUp() and item.cooldownTime() == 2)
            item.triggerCooldown()
            assert(not item.windingUp() and not item.ready())
            item.setCooldown(0)
            assert(item.ready() and not item.coolingDown())
        )LUA");
        ASSERT_TRUE(result) << result.error().what();
    });

const GameTestRegistration OBJECT_PLACEMENT_TRANSACTION(
    "ItemTest", "ObjectPlacementCommitsOnceOrRestoresStackAndTiles", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        ASSERT_TRUE(
            File::write_file(String(R"({
    "objectName":"placementtransactionprobe",
    "hasObjectItem":false,
    "orientations":[{
      "image":"/assetmissing.png",
      "spaces":[[0,0]],
      "materialSpaces":[[[0,0],"dirt"]]
    }]
  })"),
                             File::relative_to(overlay, "placementtransactionprobe.object")));
        ASSERT_TRUE(File::write_file(String(R"(
    function attemptedFire()
      root.setConfiguration("placementAttempts", root.getConfiguration("placementAttempts") + 1)
    end
    function fireTriggered()
      root.setConfiguration("placementTriggers", root.getConfiguration("placementTriggers") + 1)
    end
  )"),
                                     File::relative_to(overlay, "placementtransactionprobe.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(**root, {2048, 2048}, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        (*world)->set_tile_protection_enabled(false);
        ASSERT_TRUE((*world)->generate_region(RectI(1008, 1008, 1040, 1040)));

        auto player = create_test_player(**root);
        ASSERT_TRUE(player) << player.error().what();
        auto uuid = (*player)->uuid();
        ASSERT_TRUE(uuid);
        auto context =
            ClientContext::create((*root)->logger(), Uuid((*root)->random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        (*player)->set_client_context(*context);
        Entity& owner = **player;
        ASSERT_TRUE(owner.init(**world, 100, EntityMode::Master));
        auto uninitOwner = make_scope_exit([&] { EXPECT_TRUE(owner.uninit()); });
        ASSERT_TRUE((*player)->move_to(Vec2F(1024, 1024)));

        auto materials = (*root)->content().get<MaterialDatabase>();
        auto objects = (*root)->content().get<ObjectDatabase>();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(materials && objects && configuration);
        ASSERT_TRUE((*configuration)->set("placementAttempts", 0));
        ASSERT_TRUE((*configuration)->set("placementTriggers", 0));
        auto fireCount = [&](String const& key) {
            return (*configuration)->get(key).and_then(&Json::as<std::int64_t>);
        };
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt);
        ASSERT_EQ((*materials)->is_soil(*dirt), true);
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));

        Vec2I const target(1025, 1024), upper(1025, 1025), neighborPos(1026, 1024),
            support(1026, 1023);
        auto targetTile = (*world)->modify_server_tile(target);
        auto upperTile = (*world)->modify_server_tile(upper);
        auto supportTile = (*world)->modify_server_tile(support);
        ASSERT_TRUE(targetTile && *targetTile && upperTile && *upperTile && supportTile &&
                    *supportTile);
        auto& targetBefore = (**targetTile).get();
        auto& upperBefore = (**upperTile).get();
        auto& supportBefore = (**supportTile).get();
        Vec2I const previousRoot = target + Vec2I(-1, 0);
        targetBefore.foreground = *dirt;
        targetBefore.rootSource = previousRoot;
        targetBefore.update_object_collision(CollisionKind::None);
        targetBefore.update_collision(CollisionKind::None);
        upperBefore.foreground = EMPTY_MATERIAL_ID;
        upperBefore.rootSource.reset();
        upperBefore.update_object_collision(CollisionKind::None);
        upperBefore.update_collision(CollisionKind::None);
        supportBefore.foreground = *dirt;

        String const objectName = "placementtransactionprobe";
        auto neighbor =
            (*objects)->create_for_placement(**world, objectName, neighborPos, Direction::Right,
                                             JsonObject{
                                                 {"customOrientations",
                                                  JsonArray{
                                                      JsonObject{{"spaces",
                                                                  JsonArray{JsonArray{0, 0}}},
                                                                 {"materialSpaces", Json()},
                                                                 {"anchors", JsonArray{"bottom"}},
                                                                 {"requireSoilAnchors", true}}}}});
        ASSERT_TRUE(neighbor && *neighbor);
        ASSERT_TRUE((*world)->add_entity(*neighbor));
        auto const initialIds = (*world)->entity_ids();
        // The candidate has no anchors. This unknown material only fails when
        // addEntity checks the neighbor, after indexing the candidate and its tiles.
        supportBefore.foreground = missing;
        auto restoreSupport = make_scope_exit([&] { supportBefore.foreground = *dirt; });

        auto item =
            ObjectItem::create(**root,
                               JsonObject{{"itemName", objectName},
                                          {"objectName", objectName},
                                          {"rarity", "common"},
                                          {"scripts", JsonArray{"/placementtransactionprobe.lua"}}},
                               "/",
                               JsonObject{{"uniqueId", "placement-commit-id"},
                                          {"customOrientations",
                                           JsonArray{
                                               JsonObject{{"spaces", JsonArray{JsonArray{0, 0},
                                                                               JsonArray{0, 1}}},
                                                          {"materialSpaces",
                                                           JsonArray{JsonArray{JsonArray{0, 0},
                                                                               "dirt"},
                                                                     JsonArray{JsonArray{0, 1},
                                                                               "dirt"}}}}}}});
        ASSERT_TRUE(item) << item.error().what();
        ASSERT_EQ((*item)->set_count(2), 0u);
        ASSERT_TRUE((*item)->init(**player, ToolHand::Primary));
        auto uninitItem = make_scope_exit([&] { EXPECT_TRUE((*item)->uninit()); });
        (*player)->aim(Vec2F(target) + Vec2F(0.5f, 0.5f));
        // Only the item's custom orientation includes the upper tile.
        upperBefore.update_collision(CollisionKind::Block);
        ASSERT_EQ((*item)->can_place(false), false);
        upperBefore.update_collision(CollisionKind::None);
        ASSERT_EQ((*item)->can_place(false), true);
        ASSERT_EQ((*item)->place_in_world(FireMode::Primary, false), false);
        ASSERT_TRUE((*item)->fire(FireMode::Primary, false, true));
        ASSERT_TRUE((*item)->FireableItem::update(1.0f / 60.0f, FireMode::Primary, false, {}));
        EXPECT_TRUE(std::ranges::is_permutation((*world)->entity_ids(), initialIds));
        EXPECT_EQ(targetBefore.foreground, *dirt);
        EXPECT_EQ(targetBefore.rootSource, previousRoot);
        EXPECT_EQ(targetBefore.get_collision(), CollisionKind::None);
        EXPECT_EQ(upperBefore.foreground, EMPTY_MATERIAL_ID);
        EXPECT_FALSE(upperBefore.rootSource);
        EXPECT_EQ(upperBefore.get_collision(), CollisionKind::None);
        EXPECT_EQ((*item)->count(), 2u);
        EXPECT_TRUE((*item)->ready());
        EXPECT_EQ(fireCount("placementAttempts"), 0);
        EXPECT_EQ(fireCount("placementTriggers"), 0);

        supportBefore.foreground = *dirt;
        ASSERT_TRUE((*item)->fire(FireMode::Primary, false, true));
        ASSERT_TRUE((*item)->fire(FireMode::Primary, false, true));
        EXPECT_EQ((*item)->count(), 1u);
        EXPECT_FALSE((*item)->ready());
        EXPECT_EQ(fireCount("placementAttempts"), 1);
        ASSERT_TRUE((*item)->FireableItem::update(1.0f / 60.0f, FireMode::Primary, false, {}));
        EXPECT_EQ(fireCount("placementTriggers"), 1);
        ASSERT_EQ((*world)->entity_ids().size(), initialIds.size() + 1);
        auto placed = (*world)->find_entity_at_tile(target,
                                                    [](std::shared_ptr<TileEntity> const&)
                                                        -> std::expected<bool, StarException> {
                                                        return true;
                                                    });
        ASSERT_TRUE(placed && *placed);
        EXPECT_EQ((*placed)->unique_id(), String("placement-commit-id"));
        EXPECT_EQ(targetBefore.rootSource, target);
        EXPECT_EQ(targetBefore.get_collision(), CollisionKind::Block);
        EXPECT_EQ(upperBefore.foreground, *dirt);
        EXPECT_EQ(upperBefore.rootSource, target);
    });

const GameTestRegistration LIQUID_COLLECTION_OVERFLOW(
    "ItemTest", "LiquidCollectionPreflightsOverflowWithoutUpdatingTiles", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directories(File::relative_to(overlay, "items"))),
                           "create liquid fixture assets"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"({
    "liquidId":247, "name":"asterbound-collect-overflow", "tickDelta":1, "color":[1,2,3,255],
    "itemDrop":{"name":"perfectlygenericitem","count":-1,"parameters":{"fromFixture":true}}
  })"),
                                                 File::relative_to(overlay,
                                                                   "collect-overflow.liquid"))),
                           "write liquid with full-width payout"))
            return;
        if (!fixture
                 .check(bool(File::write_file(String(R"([
    {"op":"replace","path":"/liquidItems/bucketSize","value":1}
  ])"),
                                              File::relative_to(overlay,
                                                                "items/"
                                                                "defaultParameters.config.patch"))),
                        "use a precise one-unit bucket"))
            return;
        // Advance the real packet loop without incidental cellular simulation.
        if (!fixture.check(bool(File::write_file(String(R"([
    {"op":"replace","path":"/fidelitySettings/medium/liquidUpdate","value":[1000000,1]}
  ])"),
                                                 File::relative_to(overlay,
                                                                   "worldserver.config.patch"))),
                           "isolate collection from the liquid tick"))
            return;

        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        if (!fixture.check(bool(root), root ? "create private liquid root" : root.error().what()))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!fixture.check(bool(storage), "create ephemeral world storage"))
            return;
        constexpr Vec2U WORLD_SIZE(2048, 2048);
        auto created = WorldServer::create(**root, WORLD_SIZE, std::move(*storage));
        if (!fixture.check(bool(created), created ? "create world" : created.error().what()))
            return;
        auto world = *created;
        auto close =
            make_scope_exit([&] { fixture.check(bool(world->close()), "close ephemeral world"); });
        world->set_spawning_enabled(false);
        world->set_tile_protection_enabled(false);
        if (!fixture.check(bool(world->generate_region(RectI(1008, 1008, 1040, 1040))),
                           "load test region"))
            return;

        constexpr LiquidId LIQUID_ID = 247;
        std::array const positions{Vec2I(1024, 1024), Vec2I(1025, 1024), Vec2I(1026, 1024),
                                   Vec2I(1027, 1024)};
        std::array const levels{0.375f, 0.75f, 0.75f, 0.25f};
        for (std::size_t i = 0; i < levels.size(); ++i)
            if (!fixture.check(bool(world->set_liquid(positions[i], LIQUID_ID, levels[i], 0.875f)),
                               "seed liquid and pressure"))
                return;

        constexpr auto CLIENT_ID = MIN_CLIENT_CONNECTION_ID;
        NetCompatibilityRules const rules(OPEN_PROTOCOL_VERSION);
        auto state = WorldClientState::create(**root);
        if (!fixture.check(bool(state), "create fixture client state"))
            return;
        (*state)->set_net_compatibility_rules(rules);
        (*state)->set_window(RectI(1008, 1008, 1040, 1040));
        auto delta = (*state)->write_delta();
        if (!fixture.check(bool(delta), "create client visibility delta"))
            return;
        auto added = world->add_client(CLIENT_ID, SpawnTargetPosition(Vec2F(1024, 1024)), true,
                                       false, rules);
        if (!fixture.check(added && *added, "attach fixture client"))
            return;
        if (!fixture.check(bool(world->handle_incoming_packets(CLIENT_ID,
                                                               {std::make_shared<
                                                                    WorldStartAcknowledgePacket>(),
                                                                std::make_shared<
                                                                    WorldClientStateUpdatePacket>(
                                                                    *delta)})),
                           "acknowledge world and monitor the test region"))
            return;
        if (!fixture.check(bool(world->update(1.0f / 60.0f)), "publish initial world snapshot") ||
            !fixture.check(bool(world->get_outgoing_packets(CLIENT_ID)), "flush initial packets"))
            return;

        auto overflow =
            world->handle_incoming_packets(CLIENT_ID,
                                           {std::make_shared<
                                               CollectLiquidPacket>(List<Vec2I>(positions.begin(),
                                                                                positions.end()),
                                                                    LIQUID_ID)});
        if (!fixture.check(!overflow && overflow.error().is<WorldServerException>(),
                           "two accumulated buckets overflow the payout"))
            return;
        for (std::size_t i = 0; i < levels.size(); ++i) {
            auto tile = world->get_server_tile(positions[i]);
            fixture.check(tile && tile->get().liquid.liquid == LIQUID_ID &&
                              tile->get().liquid.level == levels[i] &&
                              tile->get().liquid.pressure == 0.875f,
                          "overflow leaves each tile and its pressure untouched");
        }
        if (!fixture.check(bool(world->update(1.0f / 60.0f)), "flush possible collection updates"))
            return;
        auto packets = world->get_outgoing_packets(CLIENT_ID);
        if (!fixture.check(bool(packets), "read outgoing packets after rejected collection"))
            return;
        fixture.check(std::ranges::none_of(*packets,
                                           [](std::shared_ptr<Packet> const& packet) {
                                               return as<TileLiquidUpdatePacket>(packet) ||
                                                      as<GiveItemPacket>(packet);
                                           }),
                      "overflow emits neither a liquid update nor a payout");

        auto const wrappedFirst = positions[0] + Vec2I(static_cast<int>(WORLD_SIZE[0]), 0);
        // Count the repeated pending tile, then observe it empty through a wrapped
        // spelling. Treating that spelling as a fresh tile would add a second bucket.
        auto collected = world->collect_liquid({positions[0], positions[0], positions[1],
                                                wrappedFirst, positions[3]},
                                               LIQUID_ID);
        if (!fixture.check(collected &&
                               collected->count() == std::numeric_limits<std::uint64_t>::max() &&
                               collected->name() == "perfectlygenericitem" &&
                               collected->parameters() == JsonObject{{"fromFixture", true}},
                           "one bucket with a wrapped duplicate pays the full descriptor"))
            return;
        fixture.check(world->liquid_level(positions[0]).liquid == EMPTY_LIQUID_ID &&
                          world->liquid_level(positions[1]).level == 0.5f &&
                          world->liquid_level(positions[3]).level == 0.25f,
                      "pending drains and remainder follow the supplied input order");
        if (!fixture.check(bool(world->update(1.0f / 60.0f)), "flush successful liquid updates"))
            return;
        packets = world->get_outgoing_packets(CLIENT_ID);
        fixture.check(packets &&
                          std::ranges::any_of(*packets,
                                              [&](std::shared_ptr<Packet> const& packet) {
                                                  auto update = as<TileLiquidUpdatePacket>(packet);
                                                  return update && update->position == positions[0];
                                              }),
                      "successful collection announces the drained tile to the same client");
    });

const GameTestRegistration COLLECTION_RESOLUTION(
    "CollectionTest", "UnlockRetryLazySourceAndBuilderDirectory", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(File::relative_to(overlay, "probes")));
        auto put = [&](String const& name, String const& contents) {
            return File::write_file(contents, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(put("probes/entries.collection",
                        R"({"name":"probeitems","type":"item","title":"Items","collectables":{
    "tool":{"item":"collectabletesttool"},"blank":{"item":"collectabletesttool","icon":""},"layers":{"item":"collectabletestlayers"},"broken":{"item":123}}})"));
        auto baseAssets = fixture.root().assets();
        ASSERT_TRUE(baseAssets);
        auto png = (*baseAssets)->bytes("/assetmissing.png");
        ASSERT_TRUE(png);
        ASSERT_TRUE(File::write_file(**png, File::relative_to(overlay, "probes/picture.png")));
        ASSERT_TRUE(put(
            "probes/layers.item",
            R"({"itemName":"collectabletestlayers","shortdescription":"Layers","rarity":"Common","inventoryIcon":[]})"));
        ASSERT_TRUE(put("probes/a.collection",
                        R"({"name":"duplicateprobe","title":"A","collectables":{"a":{}}})"));
        ASSERT_TRUE(put("probes/b.collection",
                        R"({"name":"duplicateprobe","title":"B","collectables":{"b":{}}})"));
        ASSERT_TRUE(put(
            "probes/tool.item",
            R"({"itemName":"collectabletesttool","shortdescription":"Tool","rarity":"Common","inventoryIcon":"picture.png","builder":"/probes/build.lua"})"));
        ASSERT_TRUE(put("probes/build.lua", R"(function build(d,c,p)
    root.setConfiguration("collectableFixtureCalls", (root.getConfiguration("collectableFixtureCalls") or 0) + 1)
    return c,p end)"));
        ASSERT_TRUE(put("player.config.patch",
                        R"([{"op":"replace","path":"/collectableUnlock","value":false}])"));
        auto created = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(created);
        auto& root = **created;
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        auto db = root.content().get<CollectionDatabase>();
        ASSERT_TRUE(db);
        auto config = root.configuration();
        ASSERT_TRUE(config);
        ASSERT_TRUE((*config)->set("collectableFixtureCalls", 0));
        auto tool = (*db)->collectable("probeitems", "tool");
        ASSERT_TRUE(tool) << tool.error().what();
        EXPECT_EQ(tool->icon, String("/probes/picture.png"));
        EXPECT_EQ((*config)->get("collectableFixtureCalls"), Json(1));
        auto blank = (*db)->collectable("probeitems", "blank");
        ASSERT_TRUE(blank);
        EXPECT_TRUE(blank->icon.empty());
        auto layers = (*db)->collectable("probeitems", "layers");
        ASSERT_TRUE(layers) << layers.error().what();
        EXPECT_TRUE(layers->icon.empty());
        auto duplicateGroup = (*db)->collection("duplicateprobe");
        ASSERT_TRUE(duplicateGroup);
        auto surviving = (*db)->collectables("duplicateprobe");
        ASSERT_TRUE(surviving);
        ASSERT_EQ(surviving->size(), 1u);
        EXPECT_EQ((*surviving)[0].name, duplicateGroup->title == "A" ? String("a") : String("b"));
        ASSERT_TRUE((*db)->contains("probeitems", "broken"));
        for (unsigned i = 0; i != 2; ++i) {
            auto bad = (*db)->collectable("probeitems", "broken");
            ASSERT_FALSE(bad);
            EXPECT_NE(std::string_view(bad.error().what()).find("/probes/entries.collection"),
                      std::string_view::npos);
        }
        (*player)->pull_queued_messages();
        EXPECT_FALSE((*player)->add_collectable("probeitems", "missing"));
        EXPECT_FALSE((*player)->add_collectable("probeitems", "tool"));
        EXPECT_FALSE((*player)->log().has_collectable("probeitems", "tool"));
        EXPECT_TRUE((*player)->pull_queued_messages().empty());
        ASSERT_TRUE(put(
            "player.config.patch",
            R"([{"op":"replace","path":"/collectableUnlock","value":"<collectable> in <collection>"}])"));
        ASSERT_TRUE(root.hot_reload());
        auto added = (*player)->add_collectable("probeitems", "tool");
        ASSERT_TRUE(added) << added.error().what();
        EXPECT_TRUE(*added);
        auto duplicate = (*player)->add_collectable("probeitems", "tool");
        ASSERT_TRUE(duplicate);
        EXPECT_FALSE(*duplicate);
        EXPECT_EQ((*player)->pull_queued_messages(), List<String>({"Tool in Items"}));
    });

const GameTestRegistration CODEX_ITEM_MESSAGES(
    "ItemTest", "CodexItemPreservesLearningStateOnHintFailure", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"({
      "id":"codexhintfixture","title":"Codex hint fixture","icon":"/assetmissing.png","contentPages":[]
    })"),
                                     File::relative_to(overlay, "hint.codex")));
        auto patchPath = File::relative_to(overlay, "codex.config.patch");
        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/messages/learned","value":false},
      {"op":"replace","path":"/messages/alreadyKnown","value":false}
    ])"),
                                     patchPath));
        auto createdRoot =
            create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(createdRoot);
        auto& root = **createdRoot;
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto createdPlayer = (*factory)->create();
        ASSERT_TRUE(createdPlayer);
        auto& player = **createdPlayer;
        ASSERT_TRUE(player.finalize_creation());
        auto uuid = player.uuid();
        ASSERT_TRUE(uuid);
        auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        player.set_client_context(*context);
        Entity& entity = player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
        auto uninitPlayer = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto item = inventory_test_item(**database, "codexhintfixture-codex");
        ASSERT_TRUE(item && *item);
        auto book = as_ref<CodexItem>(**item);
        ASSERT_TRUE(book);
        ASSERT_TRUE(book->get().init(player, ToolHand::Primary));
        auto uninitItem = make_scope_exit([&] { EXPECT_TRUE(book->get().uninit()); });
        auto books = player.codexes();
        String const id = "codexhintfixture";
        ASSERT_FALSE(books->contains(id));
        player.pull_queued_messages();
        auto initial = books->revision();
        EXPECT_FALSE(book->get().fire_triggered());
        EXPECT_FALSE(books->contains(id));
        EXPECT_EQ(books->revision(), initial);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        auto assets = root.assets();
        ASSERT_TRUE(assets);
        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/messages/learned","value":"Learned fixture"},
      {"op":"replace","path":"/messages/alreadyKnown","value":false}
    ])"),
                                     patchPath));
        ASSERT_TRUE(root.hot_reload());
        ASSERT_TRUE(book->get().fire_triggered());
        EXPECT_TRUE(books->contains(id));
        EXPECT_FALSE(books->is_read(id));
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Learned fixture"}));
        ASSERT_TRUE(books->set_read(id, true));
        auto readRevision = books->revision();
        EXPECT_FALSE(book->get().fire_triggered());
        EXPECT_TRUE(books->is_read(id));
        EXPECT_EQ(books->revision(), readRevision);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/messages/learned","value":"Learned fixture"},
      {"op":"replace","path":"/messages/alreadyKnown","value":"Known fixture"}
    ])"),
                                     patchPath));
        ASSERT_TRUE(root.hot_reload());
        ASSERT_TRUE(book->get().fire_triggered());
        EXPECT_FALSE(books->is_read(id));
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Known fixture"}));
        auto missingItem =
            inventory_test_item(**database, "codexhintfixture-codex", 1,
                                JsonObject{{"codexId", "missing-codex-hint-fixture"}});
        ASSERT_TRUE(missingItem && *missingItem);
        auto missing = as_ref<CodexItem>(**missingItem);
        ASSERT_TRUE(missing);
        ASSERT_TRUE(missing->get().init(player, ToolHand::Alt));
        auto uninitMissing = make_scope_exit([&] { EXPECT_TRUE(missing->get().uninit()); });
        auto beforeMissing = books->revision();
        ASSERT_TRUE(missing->get().fire_triggered());
        EXPECT_FALSE(books->contains("missing-codex-hint-fixture"));
        EXPECT_EQ(books->revision(), beforeMissing);
        EXPECT_TRUE(player.pull_queued_messages().empty());
    });

const GameTestRegistration BLUEPRINT_LEARNING(
    "ItemTest", "BlueprintLearningConstructsOnlyWhenNeededAndPreservesFailureState",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        auto patchPath = File::relative_to(overlay, "player.config.patch");
        String const validMessages = R"([
      {"op":"replace","path":"/blueprintUnlock","value":"Learned: <ItemName>"},
      {"op":"replace","path":"/blueprintAlreadyKnown","value":"Known: <ItemName>"}
    ])";
        ASSERT_TRUE(File::write_file(validMessages, patchPath));
        ASSERT_TRUE(File::write_file(String(R"({
      "itemName":"blueprintlearningfixture","rarity":"common","maxStack":2
    })"),
                                     File::relative_to(overlay, "learning.blueprint")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto factory = (*root)->content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;
        ASSERT_TRUE(player.finalize_creation());
        auto uuid = player.uuid();
        ASSERT_TRUE(uuid);
        auto context =
            ClientContext::create((*root)->logger(), Uuid((*root)->random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        player.set_client_context(*context);
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Entity& entity = player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
        auto uninitPlayer = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        auto blueprints = player.blueprints();
        EXPECT_TRUE(player.pull_queued_messages().empty());
        auto descriptor =
            ItemDescriptor::create("perfectlygenericitem", 1,
                                   JsonObject{{"shortdescription", "Blueprint Fixture"},
                                              {"blueprintFixture", true}});
        ASSERT_TRUE(descriptor);
        ASSERT_FALSE(player.blueprint_known(*descriptor));
        auto learned = player.add_blueprint(*descriptor);
        ASSERT_TRUE(learned) << learned.error().what();
        EXPECT_TRUE(*learned);
        EXPECT_TRUE(player.blueprint_known(*descriptor));
        EXPECT_TRUE(blueprints->is_new(*descriptor));
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Learned: Blueprint Fixture"}));

        blueprints->mark_as_read(*descriptor);
        auto knownState = blueprints->to_json();
        auto repeated = player.add_blueprint(*descriptor);
        ASSERT_TRUE(repeated) << repeated.error().what();
        EXPECT_FALSE(*repeated);
        EXPECT_TRUE(player.pull_queued_messages().empty());
        EXPECT_EQ(blueprints->to_json(), knownState);
        auto shown = player.add_blueprint(*descriptor, true);
        ASSERT_TRUE(shown) << shown.error().what();
        EXPECT_FALSE(*shown);
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Known: Blueprint Fixture"}));
        EXPECT_EQ(blueprints->to_json(), knownState);

        // A registered item with invalid instance parameters cannot be constructed,
        // including its perfectlygenericitem fallback. Failed new unlocks must not
        // publish either known or unread blueprint state.
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        ASSERT_TRUE((*database)->has_item("perfectlygenericitem"));
        auto broken = ItemDescriptor::create("perfectlygenericitem", 1,
                                             JsonObject{{"maxStack", "not an integer"},
                                                        {"blueprintFixture", "broken"}});
        ASSERT_TRUE(broken);
        for (bool showFailure : {false, true}) {
            auto before = blueprints->to_json();
            ASSERT_FALSE(player.blueprint_known(*broken));
            auto failed = player.add_blueprint(*broken, showFailure);
            ASSERT_FALSE(failed);
            EXPECT_EQ(blueprints->to_json(), before);
            EXPECT_TRUE(player.pull_queued_messages().empty());
        }

        // A stored blueprint may outlive its item's ability to instantiate. The
        // intentional behavior change is that silently relearning it now succeeds
        // with false rather than surfacing an irrelevant item-factory error.
        blueprints->add(*broken);
        blueprints->mark_as_read(*broken);
        auto brokenKnownState = blueprints->to_json();
        auto silentBroken = player.add_blueprint(*broken);
        ASSERT_TRUE(silentBroken) << silentBroken.error().what();
        EXPECT_FALSE(*silentBroken);
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_TRUE(player.pull_queued_messages().empty());
        auto shownBroken = player.add_blueprint(*broken, true);
        EXPECT_FALSE(shownBroken);
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        // Invalid notification values are real asset errors, not a counter around
        // json(). The silent known path must not read either notification resource.
        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/blueprintUnlock","value":false},
      {"op":"replace","path":"/blueprintAlreadyKnown","value":false}
    ])"),
                                     patchPath));
        ASSERT_TRUE((*root)->hot_reload());
        auto silent = player.add_blueprint(*descriptor);
        ASSERT_TRUE(silent) << silent.error().what();
        EXPECT_FALSE(*silent);
        EXPECT_TRUE(player.pull_queued_messages().empty());
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_FALSE(player.add_blueprint(*descriptor, true));
        EXPECT_TRUE(player.pull_queued_messages().empty());
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        auto nullBlueprint = player.add_blueprint(ItemDescriptor(), true);
        ASSERT_TRUE(nullBlueprint);
        EXPECT_FALSE(*nullBlueprint);
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        // A working item reaches notification formatting; only a successful
        // unlock may consume a blueprint from the real stack.
        auto retryDescriptor =
            ItemDescriptor::create("perfectlygenericitem", 1,
                                   JsonObject{{"shortdescription", "Retry Fixture"},
                                              {"blueprintFixture", "retry"}});
        ASSERT_TRUE(retryDescriptor);
        auto recipeItem = (*database)->item(*retryDescriptor);
        ASSERT_TRUE(recipeItem && *recipeItem);
        EXPECT_EQ((*recipeItem)->friendly_name(), "Retry Fixture");
        auto blueprintItem =
            inventory_test_item(**database, "blueprintlearningfixture", 2,
                                JsonObject{{"recipe", retryDescriptor->to_json()}});
        ASSERT_TRUE(blueprintItem && *blueprintItem);
        auto blueprint = as_ref<BlueprintItem>(**blueprintItem);
        ASSERT_TRUE(blueprint);
        auto& stack = blueprint->get();
        ASSERT_TRUE(stack.init(player, ToolHand::Primary));
        auto uninitItem = make_scope_exit([&] { EXPECT_TRUE(stack.uninit()); });
        ASSERT_EQ(stack.count(), 2u);
        ASSERT_FALSE(player.blueprint_known(*retryDescriptor));
        ASSERT_FALSE(blueprints->is_new(*retryDescriptor));
        auto failedFire = stack.fire_triggered();
        ASSERT_FALSE(failedFire);
        EXPECT_TRUE(failedFire.error().is<JsonException>());
        EXPECT_EQ(stack.count(), 2u);
        EXPECT_FALSE(player.blueprint_known(*retryDescriptor));
        EXPECT_FALSE(blueprints->is_new(*retryDescriptor));
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        ASSERT_TRUE(File::write_file(validMessages, patchPath));
        ASSERT_TRUE((*root)->hot_reload());
        auto retried = stack.fire_triggered();
        ASSERT_TRUE(retried) << retried.error().what();
        EXPECT_EQ(stack.count(), 1u);
        EXPECT_TRUE(player.blueprint_known(*retryDescriptor));
        EXPECT_TRUE(blueprints->is_new(*retryDescriptor));
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Learned: Retry Fixture"}));

        auto retriedState = blueprints->to_json();
        auto duplicateFire = stack.fire_triggered();
        ASSERT_TRUE(duplicateFire) << duplicateFire.error().what();
        EXPECT_EQ(stack.count(), 1u);
        EXPECT_EQ(blueprints->to_json(), retriedState);
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Known: Retry Fixture"}));
    });

const GameTestRegistration OBJECT_CONFIG_DOMAINS(
    "ItemTest", "ObjectConfigPreservesDamageLightingPresenceAndErrorOrder", [](GameTest& fixture) {
        auto originalDatabase = fixture.root().content().get<ObjectDatabase>();
        ASSERT_TRUE(originalDatabase);
        auto original = (*originalDatabase)->get_config("perfectlygenericitem");
        ASSERT_TRUE(original) << original.error().what();
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        auto relativeDirectory = AssetPath::directory((*original)->path).substr(1);
        ASSERT_TRUE(relativeDirectory);
        auto objectDirectory = File::relative_to(overlay, *relativeDirectory);
        ASSERT_TRUE(File::create_directories(objectDirectory));
        Json base = (*original)->config;
        for (std::string_view key :
             {"damageTeam", "lightColor", "lightColors", "lightType", "pointLight", "pointBeam",
              "beamAmbience", "flickerPeriod", "flickerMinIntensity", "flickerMaxIntensity",
              "flickerPeriodVariance", "flickerIntensityVariance"}) {
            auto erased = base.erase(key);
            ASSERT_TRUE(erased);
            base = std::move(*erased);
        }
        struct Case {
            std::string_view name;
            JsonObject fields;
            std::string_view firstError;
            std::string_view laterError;
        };
        Case const cases[]{
            {"domainmissing", {}, "", ""},
            {"domaindefaults",
             {{"damageTeam", JsonObject{}},
              {"lightType", Json()},
              {"pointLight", true},
              {"flickerMinIntensity", "ignored without flickerPeriod"}},
             "",
             ""},
            // Avoid the asset patch's non-point normalization while testing explicit type precedence.
            {"domainlighting",
             {{"damageTeam", JsonObject{{"type", "environment"}, {"team", 17}}},
              {"lightColor", JsonArray{10, 20, 30}},
              {"lightColors", false},
              {"lightType", "Spread"},
              {"pointLight", true},
              {"pointBeam", 0.75},
              {"beamAmbience", 0.25},
              {"flickerPeriod", 2.0},
              {"flickerMinIntensity", 0.3},
              {"flickerMaxIntensity", 0.9},
              {"flickerPeriodVariance", 0.1},
              {"flickerIntensityVariance", 0.2}},
             "",
             ""},
            {"domaincolors",
             {{"lightColors", JsonObject{{"warm", JsonArray{40, 50, 60}}}}},
             "",
             ""},
            {"domainteamfirst",
             {{"damageTeam", JsonObject{{"type", "unknown-team-marker"}, {"team", false}}},
              {"lightType", "later-light-marker"}},
             "unknown-team-marker",
             "later-light-marker"},
            {"domainlightfirst",
             {{"lightType", "unknown-light-marker"}, {"pointLight", false}, {"pointBeam", false}},
             "unknown-light-marker",
             ""},
            {"domainbeamfirst",
             {{"pointBeam", false}, {"beamAmbience", "later numeric failure"}},
             "bool",
             "string"},
            {"domainflickerfirst",
             {{"flickerPeriod", false}, {"flickerMinIntensity", "later numeric failure"}},
             "bool",
             "string"},
            {"domainnullteam", {{"damageTeam", Json()}}, "null", ""},
            {"domainnullcolor",
             {{"lightColor", Json()}, {"lightColors", JsonObject{{"warm", JsonArray{1, 2, 3}}}}},
             "null",
             ""}};
        for (auto const& test : cases) {
            auto config = base.set_all(test.fields).and_then([&](Json const& value) {
                return value.set("objectName", test.name);
            });
            ASSERT_TRUE(config);
            auto contents = config->repr();
            ASSERT_TRUE(contents);
            ASSERT_TRUE(
                File::write_file(*contents, File::relative_to(objectDirectory,
                                                              String(test.name) + ".object")));
        }
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        for (auto const& test : cases) {
            SCOPED_TRACE(test.name);
            auto config = (*database)->get_config(test.name);
            if (!test.firstError.empty()) {
                ASSERT_FALSE(config);
                EXPECT_TRUE(config.error().is<ObjectException>());
                EXPECT_TRUE(std::string_view(config.error().what()).contains(test.firstError));
                if (!test.laterError.empty())
                    EXPECT_FALSE(std::string_view(config.error().what()).contains(test.laterError));
                continue;
            }
            ASSERT_TRUE(config) << config.error().what();
            EXPECT_EQ((*config)->name, test.name);
            EXPECT_EQ((*config)->race, (*original)->race);
            EXPECT_EQ((*config)->category, (*original)->category);
            EXPECT_EQ((*config)->orientations.size(), (*original)->orientations.size());
            EXPECT_EQ((*config)->rooting, (*original)->rooting);
            EXPECT_EQ((*config)->biomePlaced, (*original)->biomePlaced);
            if (test.name == "domaindefaults") {
                EXPECT_EQ((*config)->damageTeam.type, TeamType::Environment);
                EXPECT_EQ((*config)->damageTeam.team, 0u);
                EXPECT_EQ((*config)->lightType, LightType::Point);
                EXPECT_FALSE((*config)->lightFlickering);
            } else if (test.name == "domainlighting") {
                EXPECT_EQ((*config)->damageTeam.type, TeamType::Environment);
                EXPECT_EQ((*config)->damageTeam.team, 17u);
                ASSERT_EQ((*config)->lightColors.size(), 1u);
                auto color = (*config)->lightColors.maybe("default");
                ASSERT_TRUE(color);
                EXPECT_EQ(*color, Color::rgb(10, 20, 30));
                EXPECT_EQ((*config)->lightType, LightType::Spread);
                EXPECT_FLOAT_EQ((*config)->pointBeam, 0.75f);
                EXPECT_FLOAT_EQ((*config)->beamAmbience, 0.25f);
                EXPECT_TRUE((*config)->lightFlickering);
            } else if (test.name == "domaincolors") {
                ASSERT_EQ((*config)->lightColors.size(), 1u);
                auto color = (*config)->lightColors.maybe("warm");
                ASSERT_TRUE(color);
                EXPECT_EQ(*color, Color::rgb(40, 50, 60));
            } else {
                EXPECT_TRUE((*config)->lightColors.empty());
                EXPECT_EQ((*config)->lightType, LightType::Spread);
                EXPECT_FLOAT_EQ((*config)->pointBeam, 0.0f);
                EXPECT_FLOAT_EQ((*config)->beamAmbience, 0.0f);
                EXPECT_FALSE((*config)->lightFlickering);
            }
        }
    });
