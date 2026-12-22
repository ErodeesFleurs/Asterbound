import star.json;
import star.json_codec;
import star.id_map;
import star.string;
import star.game_types;
import star.io_device;
import std;
import star.set;
import star.ordered_map;
import star.casting;
import star.list;
import star.random;
import star.hash;
import star.map;
import star.ref_ptr;
import star.logging;
import star.lua_root;
import star.world_geometry;
import star.entity;
import star.entity_map;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.world_parameters;
import star.world_tiles;
import star.item_descriptor;
import star.tile_entity;
import star.world_storage;
import star.world_services;
import star.world_simulation;
import star.world_generation;
import star.world_scripts;
import star.tile_modification;
import star.world;
import star.cellular_liquid;
import star.lua_components;
import star.world_server;
import star.world_template;
import star.root;
import star.game_test;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.falling_blocks_agent;
import star.material_types;
import star.material_database;
import star.liquids_database;
import star.item;
import star.item_drop;
import star.rect;
import star.object;
import star.object_database;
import star.format;
import star.game_timers;

#include "gtest/gtest.h"

import star.test_world_server;

using namespace Star;

const GameTestRegistration WORLD_CONTENT_TICK(
    "WorldSnapshot", "ReloadInsideTimerPreservesTickAndQueuedWater", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto materials = fixture.root().content().get<MaterialDatabase>().value();
        auto liquids = fixture.root().content().get<LiquidsDatabase>().value();
        auto dirt = materials->material_id("dirt").value();
        auto stone = materials->material_id("cobblestone").value();
        auto water = liquids->liquid_id("water").value();
        auto dirtPatch =
            overlay + materials->material_asset(dirt).value().value().get().path + ".patch";
        auto waterPatch = overlay + liquids->liquid_settings(water).value().get().path + ".patch";
        auto drainPatch = File::relative_to(overlay, "liquids.config.patch");
        ASSERT_TRUE(File::create_directories(File::dir_name(dirtPatch)));
        ASSERT_TRUE(File::create_directories(File::dir_name(waterPatch)));
        ASSERT_TRUE(File::write_file(String(R"([{"op":"add","path":"/tickDelta","value":0}])"),
                                     waterPatch));
        ASSERT_TRUE(
            File::write_file(String(R"([{"op":"add","path":"/backgroundDrain","value":0.125}])"),
                             drainPatch));
        ASSERT_TRUE(File::write_file(String(R"([
          {"op":"add","path":"/falling","value":false},
          {"op":"add","path":"/cascading","value":false},
          {"op":"add","path":"/blocksLiquidFlow","value":true}
        ])"),
                                     dirtPatch));

        auto owned = plant_test_root(fixture, *directory, overlay);
        ASSERT_TRUE(owned) << owned.error().what();
        auto& root = **owned;
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        world.set_spawning_enabled(false);
        JsonObject timing{{"liquidUpdate", JsonArray{1, 0}},
                          {"liquidEngineBackgroundProcessingLimit", 256}};
        for (std::string_view name :
             {"wiringUpdate", "blockDamageUpdate", "fallingBlocksUpdate", "worldStorageTick",
              "worldStorageGenerate", "environmentUpdate"})
            timing[name] = JsonArray{64, 0};
        WorldServerTestAccess::set_configuration(world, JsonObject{{"high", std::move(timing)}});
        ASSERT_TRUE(world.set_fidelity(WorldServerFidelity::High));
        ASSERT_TRUE(world.generate_region(RectI(1016, 1016, 1032, 1032)));
        auto blocks = FallingBlocksWorld::create(world).value();
        auto fluid = LiquidWorld::create(world).value();
        Vec2I const probe(1024, 1024), source(1027, 1024), target(1027, 1023);
        auto& tile = world.modify_server_tile(probe).value().value().get();
        tile.foreground = dirt;
        tile.background = EMPTY_MATERIAL_ID;
        world.modify_server_tile(probe - Vec2I(0, 1)).value().value().get().background = stone;
        for (auto position : {source, target}) {
            auto& cell = world.modify_server_tile(position).value().value().get();
            cell.foreground = EMPTY_MATERIAL_ID;
            cell.background = stone;
        }
        ASSERT_TRUE(world.set_liquid(source, water, 1.0f, 1.0f));
        ASSERT_TRUE(world.activate_liquid_location(source));
        ASSERT_TRUE(world.update(0.025f));  // Activate water, but do not advance its disabled flow.
        auto original = root.content().capture();
        auto checkOld = [&] {
            EXPECT_EQ(root.assets_generation(), original.publication());
            EXPECT_EQ(blocks->source_behavior(probe), FallingBehavior::Stationary);
            EXPECT_TRUE(
                std::holds_alternative<CellularLiquidCollisionCell>(fluid->cell(probe).value()));
            EXPECT_EQ(fluid->drain_level(probe), 0.125f);
        };
        checkOld();

        ASSERT_TRUE(File::write_file(String(R"([{"op":"add","path":"/tickDelta","value":1}])"),
                                     waterPatch));
        ASSERT_TRUE(
            File::write_file(String(R"([{"op":"add","path":"/backgroundDrain","value":0.875}])"),
                             drainPatch));
        ASSERT_TRUE(File::write_file(String(R"([
          {"op":"add","path":"/falling","value":true},
          {"op":"add","path":"/cascading","value":false},
          {"op":"add","path":"/blocksLiquidFlow","value":false}
        ])"),
                                     dirtPatch));
        world.timer(0, [&](World&) -> std::expected<void, StarException> {
            if (auto committed = root.hot_reload(); !committed)
                return committed;
            checkOld();
            return {};
        });
        auto changed = world.update(0.025f);
        ASSERT_TRUE(changed) << changed.error().what();
        EXPECT_NE(root.assets_generation(), original.publication());
        EXPECT_EQ(world.liquid_level(source).liquid, water);
        EXPECT_EQ(world.liquid_level(target).liquid, EMPTY_LIQUID_ID);

        // No second activation: the new rules must process the existing queue.
        ASSERT_TRUE(world.update(0.025f));
        EXPECT_EQ(world.liquid_level(target).liquid, water);
        EXPECT_EQ(blocks->source_behavior(probe), FallingBehavior::Falling);
        EXPECT_TRUE(
            std::holds_alternative<CellularLiquidFlowCell<LiquidId>>(fluid->cell(probe).value()));
        EXPECT_EQ(fluid->drain_level(probe), 0.875f);
        {
            auto binding = original.bind();
            checkOld();
        }
        EXPECT_EQ(blocks->source_behavior(probe), FallingBehavior::Falling);
        EXPECT_EQ(fluid->drain_level(probe), 0.875f);
    });

const GameTestRegistration FALLING_BLOCK_WORLD_EDGES(
    "FallingBlocksWorld", "UnloadedSectorEdgesAndWrappedMoves", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto facade = FallingBlocksWorld::create(world);
        ASSERT_TRUE(facade) << facade.error().what();
        auto& blocks = **facade;
        Vec2I sourcePos(0, 1024), targetPos(-1, 1023);
        auto cell = [](Vec2I const& pos) { return RectI::with_size(pos, {1, 1}); };
        // The player's initial generation radius can include this seam. Start
        // with an empty activation queue and explicitly unload the startup sectors.
        ASSERT_TRUE(WorldServerTestAccess::generate_queued_sectors(world));
        ASSERT_TRUE(WorldServerTestAccess::unload_sectors(world));
        // No synchronous generation: the unloaded source is stationary, yet both
        // it and the distinct sector below it must become active on queue drain.
        ASSERT_EQ(world.region_active(cell(sourcePos)), false);
        ASSERT_EQ(world.region_active(cell({0, 1023})), false);
        ASSERT_EQ(blocks.source_behavior(sourcePos), FallingBehavior::Stationary);
        ASSERT_TRUE(WorldServerTestAccess::generate_queued_sectors(world));
        EXPECT_EQ(world.region_active(cell(sourcePos)), true);
        EXPECT_EQ(world.region_active(cell({0, 1023})), true);

        ASSERT_TRUE(world.generate_region(cell(targetPos)));
        auto sourceTile = world.modify_server_tile(sourcePos);
        auto targetTile = world.modify_server_tile({2047, 1023});
        ASSERT_TRUE(sourceTile && *sourceTile && targetTile && *targetTile);
        auto& source = (*sourceTile)->get();
        auto& target = (*targetTile)->get();
        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto sand = (*materials)->material_id("sand");
        ASSERT_TRUE(sand);
        source.foreground = *sand;
        source.foregroundHueShift = 29;
        source.foregroundColorVariant = 3;
        source.update_collision(CollisionKind::Block);
        target.foreground = EMPTY_MATERIAL_ID;
        target.update_collision(CollisionKind::None);
        source.rootSource = sourcePos;
        EXPECT_EQ(blocks.source_behavior(sourcePos), FallingBehavior::Stationary);
        source.rootSource.reset();
        EXPECT_EQ(blocks.source_behavior(sourcePos), FallingBehavior::Cascading);
        target.rootSource = sourcePos;
        EXPECT_EQ(blocks.target_open(targetPos), false);
        target.rootSource.reset();
        EXPECT_EQ(blocks.target_open(targetPos), true);
        EXPECT_EQ(blocks.target_open({std::numeric_limits<int>::max(), 1023}), true);
        EXPECT_EQ(blocks.target_open({0, std::numeric_limits<int>::max()}), false);

        // An unavailable endpoint must not change the other end. A failed
        // collision lookup must not install the source material or its appearance.
        auto unavailable = blocks.move_block(sourcePos, {0, -1});
        ASSERT_TRUE(unavailable);
        EXPECT_EQ(*unavailable, BlockMoveResult::Unchanged);
        EXPECT_EQ(source.foreground, *sand);
        MaterialId missing = 0;
        while (missing < FIRST_META_MATERIAL_ID && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_LT(missing, FIRST_META_MATERIAL_ID);
        source.foreground = missing;
        target.foregroundHueShift = 18;
        target.foregroundColorVariant = 1;
        auto failed = blocks.move_block(sourcePos, targetPos);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().result, BlockMoveResult::Unchanged);
        EXPECT_EQ(source.foreground, missing);
        EXPECT_EQ(target.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(target.foregroundHueShift, 18);
        EXPECT_EQ(target.foregroundColorVariant, 1);
        EXPECT_EQ(target.get_collision(), CollisionKind::None);

        source.foreground = *sand;
        auto moved = blocks.move_block(sourcePos, targetPos);
        ASSERT_TRUE(moved) << moved.error().cause.what();
        EXPECT_EQ(*moved, BlockMoveResult::Changed);
        EXPECT_EQ(source.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(source.get_collision(), CollisionKind::None);
        EXPECT_EQ(target.foreground, *sand);
        EXPECT_EQ(target.foregroundHueShift, 29);
        EXPECT_EQ(target.foregroundColorVariant, 3);
        EXPECT_EQ(target.get_collision(), CollisionKind::Block);
        EXPECT_EQ(blocks.target_open(targetPos), false);
    });

const GameTestRegistration FALLING_BLOCK_PROTECTION(
    "FallingBlocksWorld", "ProtectedModOnlyAndMaterialDrops", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto facade = FallingBlocksWorld::create(world);
        ASSERT_TRUE(facade);
        auto& blocks = **facade;
        Vec2I sourcePos(1024, 1025), targetPos(1024, 1024);
        ASSERT_TRUE(world.generate_region(RectI::with_size(targetPos, {1, 2})));
        auto sourceTile = world.modify_server_tile(sourcePos);
        auto targetTile = world.modify_server_tile(targetPos);
        ASSERT_TRUE(sourceTile && *sourceTile && targetTile && *targetTile);
        auto& source = (*sourceTile)->get();
        auto& target = (*targetTile)->get();
        target.dungeonId = 17;
        target.foreground = EMPTY_MATERIAL_ID;
        world.set_tile_protection_enabled(true);
        ASSERT_TRUE(world.set_tile_protection(17, true));
        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto sand = (*materials)->material_id("sand");
        auto grass = (*materials)->mod_id("grass");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(sand && grass && copper);
        auto drops = [&]() {
            std::multiset<String> names;
            for (auto id : world.entity_ids()) {
                if (auto drop = as<ItemDrop>(world.entity(id)))
                    names.insert(drop->item()->name());
            }
            return names;
        };
        auto initial = drops();
        source.foreground = *sand;
        source.update_collision(CollisionKind::Block);
        source.foregroundMod = *grass;
        auto stripped = blocks.move_block(sourcePos, targetPos);
        ASSERT_TRUE(stripped) << stripped.error().cause.what();
        EXPECT_EQ(*stripped, BlockMoveResult::Changed);
        EXPECT_EQ(source.foreground, *sand);
        EXPECT_EQ(source.foregroundMod, NO_MOD_ID);
        EXPECT_EQ(source.get_collision(), CollisionKind::Block);
        EXPECT_EQ(target.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(drops(), initial);

        // A co-breaking mod and its material emit two distinct item entities.
        source.foregroundMod = *copper;
        auto broken = blocks.move_block(sourcePos, targetPos);
        ASSERT_TRUE(broken) << broken.error().cause.what();
        EXPECT_EQ(*broken, BlockMoveResult::Changed);
        EXPECT_EQ(source.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(source.foregroundMod, NO_MOD_ID);
        EXPECT_EQ(source.get_collision(), CollisionKind::None);
        EXPECT_EQ(target.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(target.dungeonId, 17);
        initial.insert("sand");
        initial.insert("copperore");
        EXPECT_EQ(drops(), initial);
        auto again = blocks.move_block(sourcePos, targetPos);
        ASSERT_TRUE(again);
        EXPECT_EQ(*again, BlockMoveResult::Unchanged);
        EXPECT_EQ(drops(), initial);

        // A chair occupies empty foreground spaces, independently of rooted
        // material. Probe one of its actual footprint cells, not its bounding box.
        Vec2I chairPos(1032, 1024);
        ASSERT_TRUE(world.generate_region(RectI::with_size(chairPos - Vec2I(3, 1), {7, 6})));
        for (int x = -3; x <= 3; ++x) {
            auto floor = world.modify_server_tile(chairPos + Vec2I(x, -1));
            ASSERT_TRUE(floor && *floor);
            (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*floor)->get().update_collision(CollisionKind::Block);
        }
        auto objects = fixture.root().content().get<ObjectDatabase>();
        ASSERT_TRUE(objects);
        auto chair =
            (*objects)->create_for_placement(world, "woodenchair", chairPos, Direction::Left);
        ASSERT_TRUE(chair && *chair);
        ASSERT_TRUE(world.add_entity(*chair));
        auto spaces = (*chair)->spaces();
        ASSERT_FALSE(spaces.empty());
        auto occupiedPos = chairPos + spaces.front();
        auto occupied = world.get_server_tile(occupiedPos);
        ASSERT_TRUE(occupied);
        ASSERT_EQ(occupied->get().foreground, EMPTY_MATERIAL_ID);
        ASSERT_FALSE(occupied->get().rootSource);
        EXPECT_EQ(blocks.target_open(occupiedPos), false);
        EXPECT_EQ(blocks.source_behavior(occupiedPos), FallingBehavior::Stationary);
    });

const GameTestRegistration FALLING_BLOCK_PARTIAL_DROP(
    "FallingBlocksWorld", "RetryAfterSecondProtectedDropFails", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto items = File::relative_to(overlay, "items/generic/crafting");
        ASSERT_TRUE(File::create_directories(items));
        // Only copper fails during ItemDrop::init. The first (sand) entity has
        // already been published when the second addEntity reports the error.
        ASSERT_TRUE(
            File::
                write_file(String(
                               R"([{"op":"add","path":"/itemDrop","value":{"scripts":[false]}}])"),
                           File::relative_to(items, "copperore.item.patch")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto facade = FallingBlocksWorld::create(world);
        ASSERT_TRUE(facade);
        auto agent = FallingBlocksAgent::create(*facade, 471, 1);
        ASSERT_TRUE(agent);
        Vec2I sourcePos(1024, 1025), targetPos(1024, 1024);
        ASSERT_TRUE(world.generate_region(RectI::with_size(targetPos, {1, 2})));
        auto sourceTile = world.modify_server_tile(sourcePos);
        auto targetTile = world.modify_server_tile(targetPos);
        ASSERT_TRUE(sourceTile && *sourceTile && targetTile && *targetTile);
        auto& source = (*sourceTile)->get();
        auto& target = (*targetTile)->get();
        target.dungeonId = 17;
        target.foreground = EMPTY_MATERIAL_ID;
        world.set_tile_protection_enabled(true);
        ASSERT_TRUE(world.set_tile_protection(17, true));
        auto materials = (*root)->content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto sand = (*materials)->material_id("sand");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(sand && copper);
        source.foreground = *sand;
        source.foregroundMod = *copper;
        source.update_collision(CollisionKind::Block);
        auto initial = world.entity_ids().size();
        (*agent)->visit_location(sourcePos);
        auto failed = (*agent)->update();
        ASSERT_FALSE(failed);
        EXPECT_EQ(source.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(source.foregroundMod, NO_MOD_ID);
        EXPECT_EQ(target.foreground, EMPTY_MATERIAL_ID);
        ASSERT_EQ(world.entity_ids().size(), initial + 1);
        unsigned sandDrops = 0;
        for (auto id : world.entity_ids()) {
            if (auto drop = as<ItemDrop>(world.entity(id)); drop && drop->item()->name() == "sand")
                ++sandDrops;
        }
        EXPECT_EQ(sandDrops, 1u);
        ASSERT_TRUE((*agent)->update());
        ASSERT_TRUE((*agent)->update());
        EXPECT_EQ(world.entity_ids().size(), initial + 1);
    });
