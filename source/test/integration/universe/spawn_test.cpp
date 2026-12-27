import star.json;
import star.string;
import star.ordered_map;
import star.vector;
import star.game_types;
import star.entity_rendering_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.drawable;
import star.damage;
import star.damage_manager;
import star.world_template;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.algorithm;
import star.file;
import star.light_source;
import star.listener;
import std;
import star.format;

import star.celestial_coordinate;
import star.warping;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;
import star.lua;
import star.lua_root;

import star.test_client_world;
import star.test_universe;
import star.universe_client;
import star.universe_server;
import star.client_context;
import star.world_server;
import star.world_generation;
import star.player;
import star.player_log;
import star.player_inventory;
import star.inventory_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.inspectable_entity;
import star.entity;
import star.entity_map;
import star.entity_registry;
import star.entity_rendering;
import star.mobile_entity;
import star.motion_storage;
import star.movement_controller;
import star.simulation_batches;
import star.simulation_boundary;
import star.tile_entity;
import star.rect;
import star.net_compatibility;
import star.net_packets;
import star.casting;
import star.world_client;
import star.simulation_graph;
import star.plant;
import star.plant_drop;
import star.image;
import star.buffer;
import star.world;
import star.byte_array;
import star.world_render_data;
import star.world_geometry;
import star.cellular_lighting;
import star.collision_block;
import star.liquid_types;
import star.material_database;
import star.material_types;
import star.math_common;
import star.tile_modification;
import star.world_tiles;
#include "gtest/gtest.h"

import star.celestial_database;
import star.game_test;

namespace Star {
struct WorldClientTestAccess {
    using Presentation = WorldClient::WorldPresentation;

    static PredictedTile::Time age_foreground(WorldClient& world, Vec2I position,
                                              std::chrono::milliseconds age) {
        auto& paint =
            world.predictedTiles_.find_ref(position).value().get().foregroundPaint.value();
        auto const now = paint.time;
        paint.time -= age;
        return now;
    }

    static void expire_at(WorldClient& world, PredictedTile::Time now,
                          std::chrono::milliseconds latency) {
        auto const previous = std::exchange(world.replication_.latency, latency);
        world.expire_predictions_(now);
        world.replication_.latency = previous;
    }
};
}  // namespace Star

using namespace Star;

[[nodiscard]] std::expected<TestUniverse::ReadyWorld, StarException>
validate_world(Root& root, TestUniverse& testUniverse, std::int64_t timeoutMilliseconds = 60000) {
    auto ready = testUniverse.wait_for_world_ready(timeoutMilliseconds);
    if (!ready)
        return std::unexpected(std::move(ready.error()));

    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    for (auto const& drawable : ready->drawables) {
        if (drawable.is_image()) {
            auto image = (*assets)->image(drawable.image_part().image);
            if (!image)
                return std::unexpected(std::move(image.error()));
        }
    }
    ::testing::Test::RecordProperty("firstServerStep", std::to_string(ready->firstServerStep));
    ::testing::Test::RecordProperty("readyServerStep", std::to_string(ready->readyServerStep));
    ::testing::Test::RecordProperty("observedScriptedNpcs",
                                    std::to_string(ready->observedScriptedNpcs));
    ::testing::Test::RecordProperty("observedCoordinators",
                                    std::to_string(ready->observedCoordinators));
    return ready;
}

const GameTestRegistration
    RANDOM_CELESTIAL_WORLD("SpawnTest", "RandomCelestialWorld", [](GameTest& fixture) {
        auto celestialDatabase = CelestialMasterDatabase::create(fixture.root());
        ASSERT_TRUE(celestialDatabase);
        auto celestialWorld =
            (*celestialDatabase)
                ->find_random_world(10, 50,
                                    [&](CelestialCoordinate const& coord)
                                        -> std::expected<bool, StarException> {
                                        auto parameters = (*celestialDatabase)->parameters(coord);
                                        if (!parameters)
                                            return std::unexpected(std::move(parameters.error()));
                                        return (*parameters)->is_visitable();
                                    });
        ASSERT_TRUE(celestialWorld);
        ASSERT_TRUE(*celestialWorld);

        auto testUniverse = TestUniverse::create(fixture.root(), Vec2U(100, 100));
        ASSERT_TRUE(testUniverse);
        WorldId worldId = CelestialWorldId(**celestialWorld);
        ASSERT_TRUE((*testUniverse)->warp_player(worldId));
        EXPECT_EQ((*testUniverse)->current_player_world(), worldId);
        auto ready = validate_world(fixture.root(), **testUniverse);
        ASSERT_TRUE(ready) << ready.error().what();
        EXPECT_GT(ready->readyServerStep, ready->firstServerStep);
        EXPECT_FALSE(ready->drawables.empty());
        ASSERT_TRUE((*testUniverse)->close());
    });

const GameTestRegistration CELESTIAL_COORDINATOR_MIGRATION(
    "SpawnTest", "CelestialCoordinatorLua55Migration", [](GameTest& fixture) {
        // This exact world exposed vanilla npccombat.lua's reassigned loop control.
        auto worldId = parse_world_id("CelestialWorld:399373772:-84992261:-27065884:9");
        ASSERT_TRUE(worldId) << worldId.error().what();
        auto testUniverse = TestUniverse::create(fixture.root(), Vec2U(100, 100));
        ASSERT_TRUE(testUniverse);
        ASSERT_TRUE((*testUniverse)->warp_player(*worldId));
        EXPECT_EQ((*testUniverse)->current_player_world(), *worldId);
        // A ready camera no longer implies that distant village sectors
        // have spawned. Exercise an actual scripted resident at the landing site.
        auto connection = (*testUniverse)->client()->client_context()->connection_id();
        auto populated = (*testUniverse)->server()->execute_for_client(
            connection, [](WorldServer& world, std::shared_ptr<Player> player) {
                DungeonGeneratorWorld dungeon(world, false,
                                              DungeonGeneratorWorld::Actors::OnActivation);
                return dungeon.spawn_npc(player->position(), JsonObject{{"kind", "npc"},
                                                                        {"species", "human"},
                                                                        {"typeName", "villager"},
                                                                        {"seed", 1923}});
            });
        ASSERT_TRUE(populated) << populated.error().what();
        ASSERT_TRUE(*populated);
        auto ready = validate_world(fixture.root(), **testUniverse);
        ASSERT_TRUE(ready) << ready.error().what();
        EXPECT_GT(ready->readyServerStep, ready->firstServerStep);
        EXPECT_GT(ready->observedScriptedNpcs, 0u);
        EXPECT_FALSE(ready->drawables.empty());
        ASSERT_TRUE((*testUniverse)->close());

        // Compile that same asset explicitly even if NPC scheduling changes.
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context("/stagehands/coordinator/npccombat.lua");
        ASSERT_TRUE(context) << context.error().what();
    });

const GameTestRegistration
    RANDOM_INSTANCE_WORLD("SpawnTest", "RandomInstanceWorld", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/instance_worlds.config");
        ASSERT_TRUE(config);
        auto worlds = config->as<JsonObject>();
        ASSERT_TRUE(worlds);
        StringList instanceWorlds = worlds->keys();
        ASSERT_GT(instanceWorlds.size(), 0u);
        auto selectedWorld = root.random().sample_ref(instanceWorlds);
        ASSERT_TRUE(selectedWorld);
        WorldId instanceWorld = InstanceWorldId(selectedWorld->get());

        auto testUniverse = TestUniverse::create(root, Vec2U(100, 100));
        ASSERT_TRUE(testUniverse);
        ASSERT_TRUE((*testUniverse)->warp_player(instanceWorld));
        EXPECT_EQ((*testUniverse)->current_player_world(), instanceWorld);
        // A bounded failure must leave the same real universe usable for a retry.
        auto timedOut = validate_world(root, **testUniverse, 0);
        ASSERT_FALSE(timedOut);
        EXPECT_TRUE(timedOut.error().is<TestUniverseTimeoutException>());
        EXPECT_EQ((*testUniverse)->current_player_world(), instanceWorld);
        auto ready = validate_world(root, **testUniverse);
        ASSERT_TRUE(ready) << ready.error().what();
        EXPECT_GT(ready->readyServerStep, ready->firstServerStep);
        EXPECT_FALSE(ready->drawables.empty());
        ASSERT_TRUE((*testUniverse)->close());
        auto closed = (*testUniverse)->wait_for_world_ready();
        ASSERT_FALSE(closed);
        EXPECT_TRUE(closed.error().is<TestUniverseException>());
        ASSERT_TRUE((*testUniverse)->close());
    });

const GameTestRegistration CLIENT_PAINT_PREDICTION(
    "WorldClientTileEdits", "PaintReconcilesHueAndVariantAcrossRepliesAndExpiry",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        std::optional<MaterialId> colorable;
        for (auto const& name : (*materials)->material_names()) {
            auto id = (*materials)->material_id(name).value();
            if ((*materials)->is_multi_color(id).value() &&
                (*materials)->can_place_in_layer(id, TileLayer::Foreground).value() &&
                (*materials)->falling_behavior(id).value() == FallingBehavior::Stationary) {
                colorable = id;
                break;
            }
        }
        ASSERT_TRUE(colorable);
        ASSERT_EQ((*materials)->is_multi_color(STRUCTURE_MATERIAL_ID), false);

        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();

        Vec2I const mixed{10, 11}, placed{11, 11}, replaced{12, 11}, expired{13, 11};
        auto const wrap = Vec2I(static_cast<int>(world->geometry().width()), 0);
        NetTile tinted;
        tinted.foreground = tinted.background = *colorable;
        tinted.foregroundHueShift = 13;
        tinted.foregroundColorVariant = 1;
        tinted.backgroundHueShift = 27;
        tinted.backgroundColorVariant = 2;
        tinted.dungeonId = NO_DUNGEON_ID;
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        patch->min = {8, 8};
        ASSERT_TRUE(patch->array.set_size({8, 7}, tinted));
        auto tile = [&](Vec2I position) -> NetTile& {
            auto local = position - patch->min;
            return patch->array(local[0], local[1]);
        };
        tile(mixed).background = STRUCTURE_MATERIAL_ID;
        tile(placed).foreground = tile(replaced).foreground = EMPTY_MATERIAL_ID;
        ASSERT_TRUE(world->handle_incoming_packets({patch}));
        world->set_client_window(RectI::with_size(patch->min, {8, 7}));
        world->set_full_bright(true);
        WorldRenderData frame;

        struct Appearance {
            MaterialId material;
            MaterialHue hue;
            MaterialColorVariant color;
            bool operator==(Appearance const&) const = default;
        };
        auto verify = [&](Vec2I position, Appearance foreground, Appearance background,
                          std::source_location at = std::source_location::current()) {
            SCOPED_TRACE(at.line());
            auto rendered = world->render(frame, 0, std::nullopt, PresentationContext());
            ASSERT_TRUE(rendered) << rendered.error().what();
            auto local = position - frame.tileMinPosition;
            ASSERT_GE(local[0], 0);
            ASSERT_GE(local[1], 0);
            ASSERT_LT(static_cast<std::size_t>(local[0]), frame.tiles.extent(0));
            ASSERT_LT(static_cast<std::size_t>(local[1]), frame.tiles.extent(1));
            auto const& renderedTile = frame.tiles(local[0], local[1]);
            EXPECT_EQ((Appearance{renderedTile.foreground, renderedTile.foregroundHueShift,
                                  renderedTile.foregroundColorVariant}),
                      foreground);
            EXPECT_EQ((Appearance{renderedTile.background, renderedTile.backgroundHueShift,
                                  renderedTile.backgroundColorVariant}),
                      background);
        };
        auto apply = [&](TileModificationList edits,
                         std::source_location at = std::source_location::current()) {
            SCOPED_TRACE(at.line());
            auto failures = world->apply_tile_modifications(edits, true);
            ASSERT_TRUE(failures) << failures.error().what();
            ASSERT_TRUE(failures->empty());
        };
        auto update = [&](Vec2I position, NetTile const& authoritative) {
            auto delta = std::make_shared<TileUpdatePacket>();
            delta->position = position;
            delta->tile = authoritative;
            return world->handle_incoming_packets({delta});
        };
        auto reject = [&](Vec2I position, TileModification const& edit) {
            return world->handle_incoming_packets({std::make_shared<TileModificationFailurePacket>(
                TileModificationList{{position + wrap, edit}})});
        };

        PlaceMaterialColor const foregroundZero{.layer = TileLayer::Foreground, .color = 0};
        PlaceMaterialColor const foregroundOne{.layer = TileLayer::Foreground, .color = 1};
        PlaceMaterialColor const backgroundOne{.layer = TileLayer::Background, .color = 1};
        auto const originalBack = Appearance{*colorable, 27, 2};
        auto const paintedFront = Appearance{*colorable, 0, 0};
        auto const paintedSingle = Appearance{STRUCTURE_MATERIAL_ID, 0, 2};
        apply({{mixed + wrap, foregroundZero}, {mixed, backgroundOne}});
        verify(mixed, paintedFront, paintedSingle);
        EXPECT_EQ(world->color_variant(mixed, TileLayer::Foreground), 1);
        EXPECT_EQ(world->material_hue_shift(mixed, TileLayer::Foreground), 13);
        EXPECT_EQ(world->color_variant(mixed, TileLayer::Background), 2);
        EXPECT_EQ(world->material_hue_shift(mixed, TileLayer::Background), 27);
        EXPECT_EQ(world->can_modify_tile(mixed, foregroundZero, true), false);
        EXPECT_EQ(world->can_modify_tile(mixed, backgroundOne, true), false);

        // The first snapshot agrees with only half of the foreground paint.
        auto serverMixed = tile(mixed);
        serverMixed.foregroundHueShift = 0;
        ASSERT_TRUE(update(mixed + wrap, serverMixed));
        verify(mixed, paintedFront, paintedSingle);
        EXPECT_EQ(world->color_variant(mixed, TileLayer::Foreground), 1);
        serverMixed.foregroundColorVariant = 0;
        auto confirmation = std::make_shared<TileArrayUpdatePacket>();
        confirmation->min = mixed;
        ASSERT_TRUE(confirmation->array.set_size({1, 1}, serverMixed));
        ASSERT_TRUE(world->handle_incoming_packets({confirmation}));
        verify(mixed, paintedFront, paintedSingle);
        EXPECT_EQ(world->color_variant(mixed, TileLayer::Foreground), 0);

        // A rejection restores only its own layer. A newer authoritative tint
        // must show through on a layer whose prediction was already confirmed.
        serverMixed.foregroundHueShift = 17;
        serverMixed.foregroundColorVariant = 2;
        ASSERT_TRUE(update(mixed, serverMixed));
        verify(mixed, {*colorable, 17, 2}, paintedSingle);
        ASSERT_TRUE(reject(mixed, backgroundOne));
        verify(mixed, {*colorable, 17, 2}, {STRUCTURE_MATERIAL_ID, 27, 2});
        apply({{mixed, backgroundOne}});
        verify(mixed, {*colorable, 17, 2}, paintedSingle);
        serverMixed.backgroundHueShift = 0;
        ASSERT_TRUE(update(mixed, serverMixed));
        verify(mixed, {*colorable, 17, 2}, paintedSingle);
        serverMixed.backgroundHueShift = 31;
        ASSERT_TRUE(update(mixed, serverMixed));
        verify(mixed, {*colorable, 17, 2}, {STRUCTURE_MATERIAL_ID, 31, 2});

        PlaceMaterial const placement{.layer = TileLayer::Foreground,
                                      .material = *colorable,
                                      .materialHueShift = 42};
        // Paint on a pending place sees the new material, not the authoritative
        // empty tile. Refusing that paint reveals the predicted placement tint.
        apply({{placed, placement}, {placed, foregroundOne}});
        verify(placed, {*colorable, 0, 1}, originalBack);
        auto stalePlacement = tile(placed);
        stalePlacement.foregroundHueShift = 42;
        ASSERT_TRUE(update(placed, stalePlacement));
        ASSERT_TRUE(update(placed, tile(placed)));
        verify(placed, {*colorable, 0, 1}, originalBack);
        ASSERT_TRUE(reject(placed, foregroundOne));
        verify(placed, {*colorable, 42, 0}, originalBack);
        apply({{placed, foregroundOne}});
        auto placedAndPainted = tinted;
        placedAndPainted.foregroundHueShift = 0;
        ASSERT_TRUE(update(placed, placedAndPainted));
        verify(placed, {*colorable, 0, 1}, originalBack);
        ASSERT_TRUE(update(placed, tinted));
        verify(placed, {*colorable, 13, 1}, originalBack);

        // Conversely, an older hue-only paint may not clear the tint or color
        // of a different material placed later on the same layer.
        apply({{replaced, foregroundZero}, {replaced, placement}});
        verify(replaced, {*colorable, 42, 0}, originalBack);
        ASSERT_TRUE(reject(replaced, placement));
        verify(replaced, {EMPTY_MATERIAL_ID, 0, 1}, originalBack);
        ASSERT_TRUE(reject(replaced, foregroundZero));
        verify(replaced, {EMPTY_MATERIAL_ID, 13, 1}, originalBack);

        apply({{expired, foregroundZero}});
        verify(expired, paintedFront, originalBack);
        apply({{expired, backgroundOne}});
        using namespace std::chrono_literals;
        // 1500 ms latency plus the grace period exceeds the two-second cap.
        auto const now = WorldClientTestAccess::age_foreground(*world, expired, 1999ms);
        WorldClientTestAccess::expire_at(*world, now, 1500ms);
        verify(expired, paintedFront, {*colorable, 0, 1});
        WorldClientTestAccess::expire_at(*world, now + 1ms, 1500ms);
        verify(expired, {*colorable, 13, 1}, {*colorable, 0, 1});
        ASSERT_TRUE(reject(expired, foregroundZero));
        WorldClientTestAccess::expire_at(*world, now + 2ms, 1500ms);
        verify(expired, {*colorable, 13, 1}, {*colorable, 0, 1});

        // A late rejection releases the edit slot. Confirming the other layer
        // must not disturb the replacement paint before the real update expires it.
        apply({{expired, foregroundZero}});
        auto confirmed = tinted;
        confirmed.backgroundHueShift = 0;
        confirmed.backgroundColorVariant = 1;
        ASSERT_TRUE(update(expired, confirmed));
        ASSERT_TRUE(update(expired, tinted));
        verify(expired, paintedFront, originalBack);
        WorldClientTestAccess::age_foreground(*world, expired, 2001ms);
        auto updated = world->update(1.0f / 60.0f);
        ASSERT_TRUE(updated) << updated.error().what();
        verify(expired, {*colorable, 13, 1}, originalBack);
        ASSERT_TRUE(reject(expired, foregroundZero));
        verify(expired, {*colorable, 13, 1}, originalBack);
    });

const GameTestRegistration CLIENT_LIQUID_PREDICTION(
    "SpawnTest", "LiquidCollectionPredictsAbsoluteRemainders", [](GameTest& fixture) {
        auto checkResult = [&](auto const& result, std::string_view action,
                               std::source_location at = std::source_location::current()) {
            return fixture.check(bool(result), result ? action : result.error().what(), at);
        };
        auto directory = File::temporary_directory(fixture.root().random());
        if (!checkResult(directory, "create liquid prediction fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            checkResult(File::remove_all(*directory), "remove liquid prediction fixture directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        auto items = File::relative_to(overlay, "items");
        if (!checkResult(File::create_directories(items), "create item patch directory"))
            return;
        if (!checkResult(File::write_file(String(R"([
    {"op":"replace","path":"/liquidItems/bucketSize","value":1}
  ])"),
                                          File::relative_to(items,
                                                            "defaultParameters.config.patch")),
                         "write one-unit bucket patch"))
            return;
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        if (!checkResult(root, "create private liquid prediction root"))
            return;
        TestClientWorld scene(**root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();

        // Inject authoritative levels into loaded, unprotected air. Do not tick
        // the server: every acknowledgement below is applied explicitly.
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        NetTile air;
        air.foreground = EMPTY_MATERIAL_ID;
        air.background = EMPTY_MATERIAL_ID;
        air.collision = CollisionKind::None;
        air.dungeonId = NO_DUNGEON_ID;
        patch->min = {8, 8};
        if (!checkResult(patch->array.set_size({7, 7}, air), "allocate authoritative tile patch"))
            return;
        constexpr LiquidId WATER = 1;
        Vec2I const first(10, 11), second(11, 11), tail(12, 11), repeated(11, 12),
            placement(12, 12);
        std::array const positions{first, second, tail, repeated, placement};
        std::array<std::uint8_t, positions.size()> const levels{96, 192, 64, 160, 128};
        for (std::size_t i = 0; i < positions.size(); ++i) {
            auto local = positions[i] - patch->min;
            patch->array(local[0], local[1]).liquid = {WATER, levels[i]};
        }
        if (!checkResult(world->handle_incoming_packets({patch}),
                         "seed authoritative liquid levels"))
            return;
        auto const wrap = Vec2I(static_cast<int>(world->geometry().width()), 0);
        world->set_client_window(RectI::with_size(patch->min, {7, 7}));
        world->set_full_bright(true);
        WorldRenderData frame;
        auto renderFrame = [&](std::source_location at = std::source_location::current()) {
            return checkResult(world->render(frame, 0, std::nullopt, PresentationContext()),
                               "render liquid predictions", at);
        };
        auto expectLiquid = [&](Vec2I pos, LiquidId id, std::uint8_t level,
                                std::source_location at = std::source_location::current()) {
            auto local = pos - frame.tileMinPosition;
            if (!fixture.check(local[0] >= 0 && local[1] >= 0 &&
                                   static_cast<std::size_t>(local[0]) < frame.tiles.extent(0) &&
                                   static_cast<std::size_t>(local[1]) < frame.tiles.extent(1),
                               "tile is present in the rendered frame", at))
                return;
            auto const& tile = frame.tiles(local[0], local[1]);
            fixture.check(tile.liquidId == id && tile.liquidLevel == level,
                          Star::format("tile {},{}: expected liquid {} at level {}, saw liquid {} "
                                       "at level {}",
                                       pos[0], pos[1], id, level, tile.liquidId, tile.liquidLevel),
                          at);
        };

        if (!checkResult(world->collect_liquid({first + wrap, tail}, WATER),
                         "predict partial bucket") ||
            !renderFrame())
            return;
        expectLiquid(first, WATER, levels[0]);
        expectLiquid(tail, WATER, levels[2]);

        // The first two visits count separately, then the wrapped spelling sees
        // the completed drain. A stale first tile would fill another bucket.
        if (!checkResult(world->collect_liquid({first, first, second, first + wrap, tail}, WATER),
                         "predict bucket with a wrapped duplicate") ||
            !checkResult(world->collect_liquid({repeated, repeated + wrap}, WATER),
                         "predict bucket filled by revisiting its sole tile"))
            return;
        float const secondRemainder =
            byte_to_float(levels[1]) - (1.0f - byte_to_float(levels[0]) - byte_to_float(levels[0]));
        if (!renderFrame())
            return;
        expectLiquid(first, EMPTY_LIQUID_ID, 0);
        expectLiquid(second, WATER, float_to_byte(secondRemainder));
        expectLiquid(tail, WATER, levels[2]);
        expectLiquid(repeated, EMPTY_LIQUID_ID, 0);
        fixture.check(world->liquid_level(first).level == byte_to_float(levels[0]),
                      "direct liquid query ignores predicted drain");
        fixture.check(world->liquid_level(second).level == byte_to_float(levels[1]),
                      "direct liquid query ignores predicted remainder");

        constexpr float ADDED = 0.25f;
        TileModificationList const placements{{second, PlaceLiquid{WATER, ADDED}},
                                              {placement, PlaceLiquid{WATER, ADDED}}};
        auto failed = world->apply_tile_modifications(placements, true);
        if (!checkResult(failed, "predict placements") ||
            !fixture.check(failed->empty(), "both placements were accepted for prediction") ||
            !renderFrame())
            return;
        expectLiquid(second, WATER, float_to_byte(secondRemainder + ADDED));
        expectLiquid(placement, WATER, float_to_byte(byte_to_float(levels[4]) + ADDED));

        // A placement rejection must not discard the earlier collection.
        auto rejected = std::make_shared<TileModificationFailurePacket>(
            TileModificationList{{second + wrap, PlaceLiquid{WATER, ADDED}}});
        if (!checkResult(world->handle_incoming_packets({rejected}),
                         "apply wrapped placement rejection") ||
            !renderFrame())
            return;
        expectLiquid(second, WATER, float_to_byte(secondRemainder));
        auto retried = world->apply_tile_modifications({{second, PlaceLiquid{WATER, ADDED}}}, true);
        if (!checkResult(retried, "retry placement") ||
            !fixture.check(retried->empty(), "retried placement was accepted for prediction"))
            return;

        // A new collection must use the predicted remainder plus the placement,
        // not the authoritative second tile or a delta applied to it twice.
        if (!checkResult(world->collect_liquid({second + wrap, tail}, WATER),
                         "collect from the predicted liquid level"))
            return;
        float const tailRemainder = byte_to_float(levels[2]) - (1.0f - (secondRemainder + ADDED));
        if (!renderFrame())
            return;
        expectLiquid(second, EMPTY_LIQUID_ID, 0);
        expectLiquid(tail, WATER, float_to_byte(tailRemainder));

        auto liquidAck =
            std::make_shared<TileLiquidUpdatePacket>(second + wrap, LiquidNetUpdate{WATER, 77});
        auto fullAck = std::make_shared<TileUpdatePacket>();
        fullAck->position = placement;
        fullAck->tile = air;
        fullAck->tile.liquid = {WATER, 99};
        if (!checkResult(world->handle_incoming_packets({liquidAck, fullAck}),
                         "apply authoritative liquid and full-tile updates") ||
            !renderFrame())
            return;
        expectLiquid(second, WATER, 77);
        expectLiquid(placement, WATER, 99);

        // Reuse a dirty snapshot through a pan, an equal-count reshape and growth.
        // Each view includes the authoritative marker; the tall views also include
        // rows outside the world. A freshly collected frame is the reference.
        static_assert(std::has_unique_object_representations_v<RenderTile>);
        for (auto const& view :
             {RectI::with_size({9, 9}, {7, 7}), RectI::with_size({12, -8}, {1, 49}),
              RectI::with_size({9, -8}, {7, 49})}) {
            for (std::size_t x = 0; x < frame.tiles.extent(0); ++x)
                for (std::size_t y = 0; y < frame.tiles.extent(1); ++y) {
                    frame.tiles(x, y).foregroundHueShift = 255;
                    frame.tiles(x, y).liquidLevel = 255;
                }
            world->set_client_window(view);
            WorldRenderData fresh;
            if (!renderFrame() ||
                !checkResult(world->render(fresh, 0, std::nullopt, PresentationContext()),
                             "collect reference viewport"))
                return;
            expectLiquid(placement, WATER, 99);
            ASSERT_EQ(frame.tiles.extents(), fresh.tiles.extents());
            ASSERT_EQ(frame.tiles.extent(0), static_cast<std::size_t>(view.width()));
            ASSERT_EQ(frame.tiles.extent(1), static_cast<std::size_t>(view.height()));
            for (std::size_t x = 0; x < frame.tiles.extent(0); ++x)
                for (std::size_t y = 0; y < frame.tiles.extent(1); ++y)
                    ASSERT_EQ(std::memcmp(&frame.tiles(x, y), &fresh.tiles(x, y),
                                          sizeof(RenderTile)),
                              0)
                        << "different render tile at " << x << ',' << y;
        }
    });

namespace {

class PresentationLifecycleEntity : public Entity {
public:
    explicit PresentationLifecycleEntity(Root& root) : Entity(root) {}
    EntityType entity_type() const override {
        return EntityType::Stagehand;
    }
    Vec2F position() const override {
        return currentPosition;
    }
    std::expected<void, StarException> render_light_sources(RenderCallback& renderer) override {
        ++lightCollections;
        if (light)
            return renderer.add_light_source(*light);
        return {};
    }
    static constexpr EntityRenderLayer FIXTURE_LAYER = RENDER_LAYER_EFFECT + 101;
    std::expected<void, StarException> render(RenderCallback& renderer) override {
        if (image)
            return renderer.add_drawable(*image, FIXTURE_LAYER);
        return {};
    }
    RectF meta_bound_box() const override {
        return RectF::with_size({}, {1, 1});
    }
    ClientEntityMode client_entity_mode() const override {
        return ClientEntityMode::ClientMasterAllowed;
    }
    std::expected<void, StarException> init(World& world, EntityId id, EntityMode) override {
        // Insert as a local slave so this behavioral fixture is not serialized to
        // the real server. Promotion below tests the client-master death path.
        return Entity::init(world, id, EntityMode::Slave);
    }
    std::expected<void, StarException> promote(World& world) {
        auto id = entity_id();
        auto cleared = Entity::uninit();
        if (!cleared)
            return std::unexpected(std::move(cleared.error()));
        return Entity::init(world, id, EntityMode::Master);
    }
    std::expected<bool, StarException> should_destroy() const override {
        return dying;
    }
    std::expected<void, StarException> collect_render_events(RenderCallback& renderer) override {
        ++collections;
        if (nextPosition)
            currentPosition = *std::exchange(nextPosition, std::nullopt);
        if (failCollection)
            return std::unexpected(StarException("Deliberate presentation lifecycle test failure"));
        if (nextParticle) {
            auto emitted = renderer.add_particle(std::move(*nextParticle));
            nextParticle.reset();
            return emitted;
        }
        return {};
    }
    std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>>) override {
        ++destructions;
        return {};
    }
    std::expected<void, StarException> uninit() override {
        ++uninitializations;
        return Entity::uninit();
    }
    Vec2F currentPosition{1024, 1024};
    std::optional<Vec2F> nextPosition;
    std::optional<Drawable> image;
    std::optional<LightSource> light;
    unsigned lightCollections = 0;
    bool dying = false;
    bool failCollection = false;
    std::optional<Particle> nextParticle;
    unsigned collections = 0;
    unsigned destructions = 0;
    unsigned uninitializations = 0;
};

class BatchPresentationEntity : public PresentationLifecycleEntity {
public:
    using PresentationLifecycleEntity::PresentationLifecycleEntity;
    static constexpr EntityRenderLayer BATCH_LAYER = FIXTURE_LAYER + 1;
    static constexpr EntityRenderLayer EMPTY_LAYER = FIXTURE_LAYER + 2;

    std::expected<void, StarException> render(RenderCallback& renderer) override {
        // Folding the two translations together or reversing them changes the
        // displayed positions once the large local offset cancels.
        constexpr float LOCAL_ORIGIN = 33554432.0f;
        Drawable single, first, second, last;
        single.position = {10, 1};
        first.position = {LOCAL_ORIGIN, 2};
        second.position = {LOCAL_ORIGIN + 4, 3};
        last.position = {3, 5};
        if (auto submitted = renderer.add_drawables({}, EMPTY_LAYER); !submitted)
            return submitted;
        if (auto submitted = renderer.add_drawable(std::move(single), BATCH_LAYER); !submitted)
            return submitted;
        if (auto submitted =
                renderer.add_drawables({first, second}, BATCH_LAYER, {-LOCAL_ORIGIN, 4});
            !submitted)
            return submitted;
        return renderer.add_drawables({last}, BATCH_LAYER);
    }
};

}  // namespace

const GameTestRegistration PRESENTATION_FAILURES(
    "WorldClientTest", "FailedPresentationDiscardsPartialSpritesAndLights",
    [](GameTest& fixture) {
        struct Probe final : PresentationLifecycleEntity {
            using PresentationLifecycleEntity::PresentationLifecycleEntity;
            bool broken = false;
            bool fatal = false;
            unsigned draws = 0;

            std::expected<void, StarException> render(RenderCallback& renderer) override {
                ++draws;
                Drawable marker;
                marker.position = position();
                if (auto added = renderer.add_drawable(std::move(marker), FIXTURE_LAYER); !added)
                    return added;
                if (fatal)
                    return std::unexpected(StarException("unclassified display failure"));
                if (broken)
                    return std::unexpected(AssetException("broken sprite"));
                return {};
            }

            std::expected<void, StarException>
            render_light_sources(RenderCallback& renderer) override {
                if (auto added = PresentationLifecycleEntity::render_light_sources(renderer); !added)
                    return added;
                if (broken) {
                    renderer.track_light_pose(lightCollections);
                    return std::unexpected(AssetException("broken light"));
                }
                return {};
            }
        };

        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = Root::create(private_root_settings(fixture.root_settings(), *directory));
        ASSERT_TRUE(root);
        TestClientWorld scene(**root);
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        world.set_full_bright(false);
        world.set_async_lighting(false);
        world.set_client_window(RectI(60, 60, 68, 68));
        auto config = (*root)->configuration();
        ASSERT_TRUE(config);
        ASSERT_TRUE((*config)->set("waterEffects", true));

        auto good = std::make_shared<Probe>(**root);
        auto bad = std::make_shared<Probe>(**root);
        good->currentPosition = {62, 64};
        bad->currentPosition = {65, 64};
        good->light = LightSource{.position = good->position(),
                                  .color = {1, 0.25f, 0.5f},
                                  .type = LightType::Point};
        bad->light = LightSource{.position = bad->position(),
                                 .color = {0.25f, 0.5f, 1},
                                 .type = LightType::Point};
        bad->broken = true;
        ASSERT_TRUE(world.add_entity(good, 301));
        ASSERT_TRUE(world.add_entity(bad, 302));
        ASSERT_TRUE(world.update(1.f / 60));

        WorldRenderData frame;
        for (unsigned turn = 0; turn != 6; ++turn) {
            if (turn == 1)
                ASSERT_TRUE(bad->promote(world));
            auto rendered = world.render(frame, 0, std::nullopt, PresentationContext());
            ASSERT_TRUE(rendered) << rendered.error().what();
            List<Vec2F> positions;
            unsigned placeholders = 0;
            for (auto const& entity : frame.entityDrawables)
                for (auto const& [layer, values] : entity.layers)
                    for (auto const& drawable : values) {
                        if (layer == Probe::FIXTURE_LAYER)
                            positions.push_back(drawable.position);
                        if (layer == RENDER_LAYER_MIDDLE_PARTICLE && drawable.is_image() &&
                            drawable.fullbright && drawable.position == bad->position())
                            ++placeholders;
                    }
            EXPECT_EQ(positions, (List<Vec2F>{good->position()}));
            EXPECT_EQ(placeholders, 1u);
            auto lights = std::span(frame.surfaceLightEmitters).first(frame.surfaceLightEmitterCount);
            EXPECT_NE(std::ranges::find(lights, good->light->color, &SurfaceLightEmitter::color),
                      lights.end());
            EXPECT_EQ(std::ranges::find(lights, bad->light->color, &SurfaceLightEmitter::color),
                      lights.end());
        }

        // The replica and master have distinct diagnostics. Both visual passes
        // stop after three master failures, without dropping the marker or peer.
        EXPECT_EQ(good->draws, 6u);
        EXPECT_EQ(good->lightCollections, 6u);
        EXPECT_EQ(bad->draws, 4u);
        EXPECT_EQ(bad->lightCollections, 4u);
        (*root)->logger().reset_exception_repeats();
        bad->broken = false;
        bad->fatal = true;
        EXPECT_FALSE(world.render(frame, 0, std::nullopt, PresentationContext()));
        bad->fatal = false;
        ASSERT_TRUE(world.render(frame, 0, std::nullopt, PresentationContext()));
        auto lights = std::span(frame.surfaceLightEmitters).first(frame.surfaceLightEmitterCount);
        EXPECT_NE(std::ranges::find(lights, bad->light->color, &SurfaceLightEmitter::color),
                  lights.end());
    });

const GameTestRegistration DIRECTIVE_FAULTS(
    "WorldClientTest", "DirectiveCooldownKeepsMarkerUntilWorldDirectiveChanges",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetsSettings.missingImage = {};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root);
        TestClientWorld scene(**root);
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        world.set_full_bright(true);
        world.set_async_lighting(false);
        world.set_client_window(RectI(60, 60, 68, 68));
        auto parameters = std::make_shared<FloatingDungeonWorldParameters>();
        parameters->worldSize = world.current_template()->size();
        parameters->beamUpRule = BeamUpRule::Anywhere;
        auto install = [&](Directives directive) {
            parameters->globalDirectives = List<Directives>{std::move(directive)};
            auto encoded = net_store_visitable_world_parameters(parameters);
            ASSERT_TRUE(encoded);
            ASSERT_TRUE(world.handle_incoming_packets(
                {std::make_shared<WorldParametersUpdatePacket>(std::move(*encoded))}));
        };
        install(Directives("?flipx"));
        auto probe = std::make_shared<PresentationLifecycleEntity>(**root);
        probe->currentPosition = {66, 64};
        auto metadata = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata);
        auto image = Drawable::make_image(**metadata, "/rendering/sprites/error.png", 1.f, false,
                                          probe->position());
        ASSERT_TRUE(image);
        probe->image = *image;
        probe->image->image_part().image = AssetPath("/missing-directive-probe.png");
        ASSERT_TRUE(world.add_entity(probe, 304));

        WorldRenderData frame;
        for (unsigned turn = 0; turn != 5; ++turn) {
            if (turn == 3)
                probe->image = *image;
            if (turn == 4)
                install(Directives("?flipy"));
            auto rendered = world.render(frame, 0, std::nullopt, PresentationContext());
            ASSERT_TRUE(rendered) << rendered.error().what();
            unsigned found = 0;
            for (auto const& entity : frame.entityDrawables)
                for (auto const& [layer, values] : entity.layers)
                    for (auto const& drawable : values)
                        if (drawable.position == probe->position() && drawable.is_image()) {
                            ++found;
                            EXPECT_EQ(drawable.fullbright, turn < 4);
                            EXPECT_EQ(layer, turn < 4 ? RENDER_LAYER_MIDDLE_PARTICLE
                                                     : PresentationLifecycleEntity::FIXTURE_LAYER);
                            EXPECT_EQ(drawable.image_part().image.directives.to_string(),
                                      turn < 4 ? String() : String("?flipy"));
                        }
            EXPECT_EQ(found, 1u);
        }
    });

const GameTestRegistration INSPECTION_FAULTS(
    "WorldClientTest", "ScannerAndArmorReplacementReopenOnlyFailingInspection",
    [](GameTest& fixture) {
        struct Target final : InspectableEntity {
            explicit Target(Root& root) : Entity(root) {}
            std::expected<void, StarException> init(World& world, EntityId id, EntityMode) override {
                return Entity::init(world, id, EntityMode::Slave);
            }
            EntityType entity_type() const override {
                return EntityType::Stagehand;
            }
            ClientEntityMode client_entity_mode() const override {
                return ClientEntityMode::ClientMasterAllowed;
            }
            Vec2F position() const override {
                return {65, 64};
            }
            RectF meta_bound_box() const override {
                return RectF::with_size({}, {1, 1});
            }
            mutable unsigned inspections = 0;
            unsigned draws = 0;
            bool broken = true;
            std::expected<std::optional<String>, StarException> inspection_log_name() const override {
                ++inspections;
                if (broken)
                    return std::unexpected(AssetException("bad inspection data"));
                return {};
            }
            std::expected<void, StarException> render(RenderCallback& renderer) override {
                ++draws;
                Drawable image;
                image.position = position();
                return renderer.add_drawable(std::move(image),
                                             PresentationLifecycleEntity::FIXTURE_LAYER);
            }
        };

        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = Root::create(private_root_settings(fixture.root_settings(), *directory));
        ASSERT_TRUE(root);
        TestClientWorld scene(**root);
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        world.set_full_bright(true);
        world.set_async_lighting(false);
        world.set_client_window(RectI(60, 60, 68, 68));
        auto target = std::make_shared<Target>(**root);
        ASSERT_TRUE(world.add_entity(target, 303));
        auto& player = scene.player();
        auto inventory = player.inventory();
        auto items = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(items);
        auto scan = ItemDescriptor::create("scanmode", 1, JsonObject{});
        auto head = ItemDescriptor::create("apextier1head", 1, JsonObject{});
        ASSERT_TRUE(scan && head);
        ASSERT_TRUE(inventory->select_action_bar_location(EssentialItem::InspectionTool));
        WorldRenderData frame;
        auto draw = [&] { return world.render(frame, 0, std::nullopt, PresentationContext()); };
        for (unsigned round = 0; round != 3; ++round) {
            if (round < 2) {
                auto tool = (*items)->item(*scan);
                ASSERT_TRUE(tool && *tool);
                inventory->set_essential_item(EssentialItem::InspectionTool, std::move(*tool));
            }
            if (round != 1) {
                auto armor = (*items)->item(*head);
                ASSERT_TRUE(armor && *armor);
                ASSERT_EQ(inventory->set_item(EquipmentSlot::HeadCosmetic, *armor), true);
            }
            for (unsigned i = 0; i != 5; ++i) {
                ASSERT_TRUE(player.refresh_equipment());
                ASSERT_TRUE(player.inspecting());
                ASSERT_TRUE(draw());
                EXPECT_EQ(target->inspections, round * 3 + std::min(i + 1, 3u));
                EXPECT_EQ(target->draws, round * 5 + i + 1);
            }
        }
        // Numeric IDs are reusable. A new registration must not inherit the cooldown.
        ASSERT_TRUE(world.remove_entity(303, false));
        auto replacement = std::make_shared<Target>(**root);
        replacement->broken = false;
        ASSERT_TRUE(world.add_entity(replacement, 303));
        ASSERT_TRUE(draw());
        EXPECT_EQ(replacement->inspections, 1u);
    });

const GameTestRegistration PRESENTATION_HISTORY(
    "WorldClientTest", "StationaryTileClosesMotionAndKeepsIndependentDisplayChannels",
    [](GameTest& fixture) {
        struct Tile final : TileEntity {
            Tile(Root& root, Vec2I origin, List<EntityId>& draws)
                : Entity(root),
                  origin(origin),
                  draws(draws) {
                track_footprint();
            }
            EntityType entity_type() const override {
                return EntityType::Object;
            }
            TickActivity tick_activity() const noexcept override {
                return {.damage = false, .hitTarget = false, .lights = false};
            }
            ClientEntityMode client_entity_mode() const override {
                return ClientEntityMode::ClientMasterAllowed;
            }
            std::expected<void, StarException> init(World& world, EntityId id,
                                                    EntityMode) override {
                return Entity::init(world, id, EntityMode::Slave);
            }
            Vec2I tile_position() const override {
                return origin;
            }
            std::expected<void, StarException> set_tile_position(Vec2I const& next) override {
                origin = next;
                footprint_changed();
                return {};
            }
            RectF meta_bound_box() const override {
                return {0, 0, 1, 1};
            }
            std::expected<bool, StarException> check_broken() override {
                return false;
            }
            std::expected<void, StarException> collect_render_events(RenderCallback&) override {
                ++collections;
                if (shift)
                    return set_tile_position(origin + Vec2I(std::exchange(shift, 0), 0));
                return {};
            }
            std::expected<void, StarException> render_light_sources(RenderCallback&) override {
                return std::unexpected(StarException("tile opted out of lighting"));
            }
            std::expected<void, StarException> render(RenderCallback& sink) override {
                draws.push_back(entity_id());
                Drawable marker;
                marker.position = position();
                return sink.add_drawable(std::move(marker),
                                         PresentationLifecycleEntity::FIXTURE_LAYER);
            }
            Vec2I origin;
            List<EntityId>& draws;
            int shift = 0;
            unsigned collections = 0;
        };
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = Root::create(private_root_settings(fixture.root_settings(), *directory));
        ASSERT_TRUE(root);
        List<EntityId> draws;
        TestClientWorld scene(**root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto& world = *scene.world();
        world.set_full_bright(false);
        world.set_async_lighting(false);
        world.set_client_window(RectI(60, 60, 68, 68));
        auto width = int(world.geometry().width());
        auto first = std::make_shared<Tile>(**root, Vec2I(width - 1, 12), draws);
        auto second = std::make_shared<Tile>(**root, Vec2I(3, 12), draws);
        ASSERT_TRUE(world.add_entity(first, 302));
        ASSERT_TRUE(world.add_entity(second, 301));
        auto id = first->entity_id();
        ASSERT_GT(id, second->entity_id());
        constexpr float DT = 1.f / 60;
        ASSERT_TRUE(world.update(DT));
        first->shift = 2 - width;
        ASSERT_TRUE(world.update(DT));
        WorldRenderData display;
        for (auto alpha : {0.25f, 1.f, 0.f, 0.5f}) {
            draws.clear();
            auto rendered = world.render(display, 0, std::nullopt, PresentationContext(alpha));
            ASSERT_TRUE(rendered) << rendered.error().what();
            EXPECT_EQ(draws, (List<EntityId>{second->entity_id(), id}));
            List<Vec2F> positions;
            for (auto const& item : display.entityDrawables)
                for (auto const& [layer, values] : item.layers)
                    if (layer == PresentationLifecycleEntity::FIXTURE_LAYER)
                        for (auto const& d : values)
                            positions.push_back(d.position);
            EXPECT_EQ(positions, (List<Vec2F>{{3, 12}, {2 * alpha - 1, 12}}));
        }
        EXPECT_EQ(first->collections, 2u);
        ASSERT_TRUE(world.update(DT));
        auto idle = world.sample_entity(*first, PresentationContext(0.25f));
        EXPECT_EQ(idle.offset, Vec2F());
        EXPECT_FLOAT_EQ(idle.context.interpolation(), 0.25f);
        // A correction between ticks is relative to the last completed pose.
        ASSERT_TRUE(first->set_tile_position({5, 12}));
        EXPECT_EQ(world.sample_entity(*first, PresentationContext(0.5f)).offset, Vec2F(-4, 0));
        ASSERT_TRUE(world.update(DT));
        EXPECT_EQ(world.sample_entity(*first, PresentationContext(0.5f)).offset, Vec2F(-2, 0));
        ASSERT_TRUE(first->set_tile_position({15, 12}));
        ASSERT_TRUE(world.update(DT));
        EXPECT_FLOAT_EQ(world.sample_entity(*first, PresentationContext(0.5f))
                            .context.interpolation(),
                        1);
        ASSERT_TRUE(world.remove_entity(id, false));
        auto replacement = std::make_shared<Tile>(**root, Vec2I(4, 12), draws);
        ASSERT_TRUE(world.add_entity(replacement, id));
        EXPECT_FLOAT_EQ(world.sample_entity(*replacement, PresentationContext(0.5f))
                            .context.interpolation(),
                        1);
        draws.clear();
        ASSERT_TRUE(world.render(display, 0, std::nullopt, PresentationContext(0.5f)));
        EXPECT_EQ(draws, (List<EntityId>{second->entity_id(), id}));
        EXPECT_EQ(replacement->collections, 0u);
    });

const GameTestRegistration DENSE_PRESENTATION_HISTORY(
    "WorldClientTest", "DenseDisplayJoinsSpeedsWithWrappedCorrectionsAndNewRegistrations",
    [](GameTest& fixture) {
        struct Mobile final : MobileEntity {
            Mobile(Root& root, std::shared_ptr<MovementController> body)
                : Entity(root),
                  body(std::move(body)) {}
            EntityType entity_type() const override {
                return EntityType::Stagehand;
            }
            MovementController& movement_controller() override {
                return *body;
            }
            Vec2F position() const override {
                // This pose is independent of the physical controller, like a seat.
                EXPECT_EQ(std::this_thread::get_id(), owner);
                return pose;
            }
            RectF meta_bound_box() const override {
                return {0, 0, 1, 1};
            }
            std::shared_ptr<MovementController> body;
            std::thread::id owner = std::this_thread::get_id();
            Vec2F pose{127, 20};
        };

        auto& root = fixture.root();
        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto geometry = scene.world()->geometry();
        WorldClientTestAccess::Presentation display(root);
        ASSERT_TRUE(
            display.configure_timers(JsonObject{{"worldDimTime", 1}, {"parallaxFadeTime", 1}}));
        // Two full velocity partitions and a partial activity word.
        constexpr EntityId COUNT = 8195;
        constexpr float DT = 0.125f;
        EntityMap map({128, 128}, 1, COUNT);
        auto& registry = map.registry();
        auto const& motion = registry.motion();
        std::vector<std::shared_ptr<Mobile>> actors;
        actors.reserve(COUNT);
        auto cleanup = make_scope_exit([&] {
            for (auto const& actor : actors) {
                map.remove_entity(actor->entity_id());
                EXPECT_TRUE(actor->uninit());
            }
        });
        auto prototype = MovementController::create(root);
        ASSERT_TRUE(prototype);
        auto parameters = std::make_shared<MovementParameters const>((*prototype)->parameters());
        auto make = [&](EntityId id) -> std::expected<std::shared_ptr<Mobile>, StarException> {
            auto body = MovementController::from_template(root, parameters);
            if (!body)
                return std::unexpected(std::move(body.error()));
            auto actor = std::make_shared<Mobile>(root, std::move(*body));
            if (auto init = actor->init(*scene.world(), id, EntityMode::Slave); !init)
                return std::unexpected(std::move(init.error()));
            if (auto added = map.add_entity(actor); !added)
                return std::unexpected(std::move(added.error()));
            return actor;
        };
        for (EntityId id = 1; id <= COUNT; ++id) {
            auto actor = make(id);
            ASSERT_TRUE(actor) << actor.error().what();
            actors.push_back(std::move(*actor));
        }

        auto sample = [&](Mobile const& actor) {
            return display.visible_sample(geometry, registry, map.handle(actor.entity_id()), actor,
                                          PresentationContext(0.5f));
        };
        ASSERT_TRUE(display.begin_update(map, DT));
        ASSERT_TRUE(display.finish_update(map, geometry, DT, root.simulation_batches()));
        ASSERT_TRUE(display.begin_update(map, DT));
        for (auto const& actor : actors) {
            actor->pose = {1, 20};
            actor->body->set_velocity(actor->entity_id() % 2 ? Vec2F(12, 16) : Vec2F(1, 0));
        }
        actors[0]->pose = actors[1]->pose = {9, 20};  // wrapped distance 10
        actors[2]->reset_presentation();
        auto old = map.handle(actors[63]->entity_id());
        ASSERT_EQ(map.remove_entity(old), actors[63]);
        ASSERT_TRUE(actors[63]->uninit());
        auto replacement = make(old.id);
        ASSERT_TRUE(replacement);
        actors[63] = *replacement;
        (*replacement)->body->set_velocity({12, 16});
        auto fresh = map.handle(old.id);
        ASSERT_NE(fresh, old);
        ASSERT_TRUE(display.finish_update(map, geometry, DT, root.simulation_batches()));
        for (auto const& actor : actors) {
            auto id = actor->entity_id();
            auto shown = sample(*actor);
            ASSERT_TRUE(shown);
            bool snap = id == 2 || id == 3 || id == old.id;
            EXPECT_EQ(shown->context.interpolation(), snap ? 1.f : 0.5f) << id;
            EXPECT_EQ(shown->offset, Vec2F(snap ? 0.f : id == 1 ? -5.f : -1.f, 0)) << id;
        }
        auto row = motion.index(fresh);
        ASSERT_TRUE(row);
        EXPECT_TRUE(motion.revisions()[*row].changed(MotionChange::Velocity));
        auto version = motion.revisions()[*row].version;
        ASSERT_TRUE(display.begin_update(map, DT));
        (*replacement)->pose = {9, 20};
        ASSERT_TRUE(display.finish_update(map, geometry, DT, root.simulation_batches()));
        EXPECT_EQ(motion.revisions()[*row].version, version);
        EXPECT_FALSE(motion.revisions()[*row].changed(MotionChange::Velocity));
        auto born = sample(**replacement);
        auto stopped = sample(*actors[0]);
        ASSERT_TRUE(born && stopped);
        EXPECT_EQ(born->offset, Vec2F(-5, 0));
        EXPECT_EQ(stopped->offset, Vec2F());
    });

const GameTestRegistration CLIENT_ENTITY_FAILURES(
    "EntityDiagnostic", "ClientLogsContentFailuresButPropagatesInfrastructureErrors",
    [](GameTest& fixture) {
        struct Failure final : PresentationLifecycleEntity {
            using PresentationLifecycleEntity::PresentationLifecycleEntity;
            unsigned updates = 0;
            unsigned draws = 0;
            bool fatal = false;
            std::expected<void, StarException> update(float, std::uint64_t) override {
                ++updates;
                return std::unexpected(EntityException("replica update failed", false));
            }
            std::expected<void, StarException> render(RenderCallback&) override {
                ++draws;
                if (fatal)
                    return std::unexpected(EntityException("display invariant failed", false));
                return std::unexpected(AssetException("sprite failed"));
            }
        };
        struct Capture final : LogSink {
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message.contains("replica update failed") || message.contains("sprite failed"))
                    reports.emplace_back(message);
                return {};
            }
            std::vector<std::string> reports;
        };
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = Root::create(private_root_settings(fixture.root_settings(), *directory));
        ASSERT_TRUE(root) << root.error().what();
        TestClientWorld scene(**root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();
        world->set_full_bright(true);
        world->set_async_lighting(false);
        auto sink = std::make_shared<Capture>();
        sink->set_level(LogLevel::Error);
        (*root)->logger().add_sink(sink);
        auto entity = std::make_shared<Failure>(**root);
        entity->currentPosition = Vec2F(world->client_window().center());
        ASSERT_TRUE(world->add_entity(entity));
        auto id = entity->entity_id();
        ASSERT_TRUE(world->update(1.0f / 60));
        WorldRenderData display;
        auto draw = [&] { return world->render(display, 0, std::nullopt, PresentationContext()); };
        ASSERT_TRUE(draw());
        ASSERT_EQ(sink->reports.size(), 2u);
        auto label = std::format("stagehand #{} (Slave)", id);
        EXPECT_TRUE(sink->reports[0].contains(label));
        EXPECT_TRUE(sink->reports[0].contains("Stage: update"));
        EXPECT_TRUE(sink->reports[1].contains(label));
        EXPECT_TRUE(sink->reports[1].contains("Stage: render"));
        bool fallback = false;
        for (auto const& entry : display.entityDrawables)
            for (auto const& layer : entry.layers)
                for (auto const& drawable : layer.second)
                    fallback |= drawable.is_image() && drawable.image_part().image.basePath ==
                                                           "/rendering/sprites/error.png";
        EXPECT_TRUE(fallback);
        auto initialCollections = entity->collections;
        for (unsigned repeat = 0; repeat != 4; ++repeat) {
            ASSERT_TRUE(world->update(1.0f / 60));
            ASSERT_TRUE(draw());
        }
        EXPECT_EQ(entity->updates, 5u);
        EXPECT_EQ(entity->collections, initialCollections + 4);
        EXPECT_EQ(entity->draws, 3u);
        ASSERT_EQ(sink->reports.size(), 3u);
        EXPECT_TRUE(sink->reports.back().contains("Stage: render"));
        auto faults = (*root)->logger().recent_faults();
        for (auto const& [stage, attempts, trips] :
             {std::tuple{"update", 5u, 0u}, std::tuple{"render", 3u, 1u}}) {
            auto found = std::ranges::find_if(faults, [&](auto const& fault) {
                auto const& detail = fault.summary->entity;
                return detail && detail->id == id && detail->stage == stage;
            });
            ASSERT_NE(found, faults.end());
            EXPECT_EQ(found->count, attempts);
            EXPECT_EQ(found->trips, trips);
        }
        (*root)->logger().reset_exception_repeats();
        entity->fatal = true;
        auto replica = draw();
        ASSERT_FALSE(replica);
        EXPECT_TRUE(replica.error().is<EntityException>());
        ASSERT_TRUE(entity->promote(*world));
        auto failed = draw();
        ASSERT_FALSE(failed);
        auto const& detail = failed.error().diagnostic_summary()->entity;
        ASSERT_TRUE(detail);
        EXPECT_EQ(detail->stage, "render");
        EXPECT_EQ(detail->id, id);
        EXPECT_EQ(detail->mode, "Master");
        EXPECT_EQ(sink->reports.size(), 3u);
        auto update = world->update(1.0f / 60);
        ASSERT_FALSE(update);
        EXPECT_TRUE(update.error().is<EntityException>());
        ASSERT_TRUE(world->remove_entity(id, false));
    });

const GameTestRegistration MASTER_REPLICATION(
    "WorldClientTest", "DeferredPlayerBirthResendAndReplicaChurn", [](GameTest& fixture) {
        TestClientWorld scene(fixture.root());
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        auto id = scene.player().entity_id();
        constexpr float DT = 1.0f / 60;
        auto replica = std::make_shared<PresentationLifecycleEntity>(fixture.root());
        ASSERT_TRUE(world.add_entity(replica));
        ASSERT_TRUE(replica->is_slave());
        auto replicaId = replica->entity_id();
        ASSERT_TRUE(world.update(DT));
        unsigned births = 0, updates = 0;
        auto drain = [&] {
            for (auto const& packet : world.get_outgoing_packets()) {
                if (auto create = as<EntityCreatePacket>(packet)) {
                    EXPECT_EQ(create->entityId, id);
                    ++births;
                }
                if (auto delta = as<EntityUpdateSetPacket>(packet)) {
                    EXPECT_FALSE(delta->deltas.contains(replicaId));
                    ++updates;
                }
            }
        };
        drain();
        EXPECT_EQ(births, 1u);
        ASSERT_TRUE(world.resend_entity(id));
        auto packets = world.get_outgoing_packets();
        ASSERT_EQ(packets.size(), 2u);
        auto destroy = as<EntityDestroyPacket>(packets[0]);
        auto create = as<EntityCreatePacket>(packets[1]);
        ASSERT_TRUE(destroy && create);
        EXPECT_EQ(destroy->entityId, id);
        EXPECT_FALSE(destroy->death);
        EXPECT_EQ(create->entityId, id);
        ASSERT_TRUE(world.remove_entity(replicaId, false));
        ASSERT_TRUE(world.add_entity(replica, replicaId));
        for (unsigned i = 0; i < 12; ++i) {
            ASSERT_TRUE(world.update(DT));
            drain();
        }
        EXPECT_EQ(births, 1u);
        EXPECT_GT(updates, 0u);
    });

const GameTestRegistration WORLD_ACTION_LIFETIMES(
    "WorldClientTest", "TimersFollowWorldAndReplicaLifetimes", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseClient::create(root, {}, {}, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto client = WorldClient::create(root, MIN_CLIENT_SUB_WORLD_ID, **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto& world = **client;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto worldTemplate = WorldTemplate::create(root, Vec2U{32, 32});
        ASSERT_TRUE(worldTemplate);
        auto data = (*worldTemplate)->store();
        ASSERT_TRUE(data);
        auto start = std::make_shared<WorldStartPacket>();
        start->clientId = MIN_CLIENT_CONNECTION_ID;
        start->localInterpolationMode = false;
        start->respawnInWorld = false;
        start->templateData = std::move(*data);
        ASSERT_TRUE(world.handle_incoming_packets({start}));

        constexpr float DT = 1.0f / 60.0f;
        auto original = std::make_shared<PresentationLifecycleEntity>(root);
        ASSERT_TRUE(world.add_entity(original));
        auto id = original->entity_id();
        ASSERT_TRUE(world.handle_incoming_packets(
            {std::make_shared<EntityDestroyPacket>(id, ByteArray{}, true)}));
        ASSERT_EQ(world.entity(id), original) << "The death must actually be deferred";
        ASSERT_TRUE(world.remove_entity(id, false));
        // Even the same object may be registered again. The delayed death
        // belongs to the old registration, not to the object or numeric ID.
        auto replacement = original;
        ASSERT_TRUE(world.add_entity(replacement, id));
        ASSERT_EQ(replacement->entity_id(), id);
        for (unsigned tick = 0; tick != 60; ++tick) {
            auto updated = world.update(DT);
            ASSERT_TRUE(updated) << updated.error().what();
        }
        EXPECT_EQ(world.entity(id), replacement);
        EXPECT_EQ(replacement->destructions, 0u);
        EXPECT_FLOAT_EQ(world.sample_entity(*replacement, PresentationContext(0.25f))
                            .context.interpolation(),
                        1.0f);

        unsigned retiredActions = 0, newActions = 0;
        auto retired = [&](World&) -> std::expected<void, StarException> {
            ++retiredActions;
            return {};
        };
        world.timer(0, [&](World&) -> std::expected<void, StarException> {
            if (auto restarted = world.handle_incoming_packets({start}); !restarted)
                return restarted;
            world.timer(0, [&](World&) -> std::expected<void, StarException> {
                ++newActions;
                return {};
            });
            return {};
        });
        world.timer(0, retired);
        world.timer(2 * DT, retired);
        ASSERT_TRUE(world.update(DT));
        EXPECT_EQ(newActions, 0u);
        EXPECT_TRUE(world.last_tick().interrupted);
        EXPECT_EQ(world.last_tick().executed, SimulationGraph::bit(TickPhase::Timers));
        EXPECT_EQ(world.current_step(), 0u);
        ASSERT_TRUE(world.update(DT));
        EXPECT_EQ(world.current_step(), 1u);
        EXPECT_EQ(newActions, 1u);
        EXPECT_EQ(retiredActions, 0u);
    });

const GameTestRegistration PRESENTATION_REMOVAL_LIFECYCLE(
    "SpawnTest", "PresentationRemovalCollectsOnceAndIsolatesSlaveFailures", [](GameTest& fixture) {
        // Failure isolation is the subject here; use a private Root rather than
        // the shared fixture's sink that fails on every expected Error record.
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = fixture.root_settings();
        // Sampled text has no image processing payload; exercise the hit path
        // with a real textured damage particle rather than an animated stock hit.
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        ASSERT_TRUE(
            File::write_file(String(R"({
      "kind":"presentation-directive-test",
      "effects":{"organic":{"hit":{"particles":[[{
        "type":"textured","image":"/rendering/sprites/error.png","timeToLive":2,
        "collidesForeground":false,"collidesLiquid":false
      }]]}}}
    })"),
                             File::relative_to(overlay, "presentation-directive-test.damage")));
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto createdRoot = Root::create(std::move(settings));
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto universe = TestUniverse::create(root, Vec2U(100, 100));
        ASSERT_TRUE(universe) << universe.error().what();
        // This fixture travels straight to the outpost; the unclothed test player
        // never enters the tutorial where the starter clothes would be assigned.
        (*universe)->client()->main_player()->log().set_intro_complete(true);
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto ready = (*universe)->wait_for_world_ready();
        ASSERT_TRUE(ready) << ready.error().what();
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);
        constexpr float DT = 1.0f / 60.0f;

        auto dying = std::make_shared<PresentationLifecycleEntity>(root);
        ASSERT_TRUE(world->add_entity(dying));
        ASSERT_TRUE(dying->in_world());
        ASSERT_TRUE(dying->promote(*world));
        auto dyingId = dying->entity_id();
        dying->dying = true;
        ASSERT_TRUE(world->update(DT));
        EXPECT_EQ(dying->collections, 1u);
        EXPECT_EQ(dying->destructions, 1u);
        EXPECT_EQ(dying->uninitializations, 1u);
        EXPECT_FALSE(world->entity(dyingId));
        // Exercise the indexed queue with simultaneous deaths and one survivor.
        std::array<std::shared_ptr<PresentationLifecycleEntity>, 17> batch;
        for (auto& entity : batch) {
            entity = std::make_shared<PresentationLifecycleEntity>(root);
            ASSERT_TRUE(world->add_entity(entity));
            if (entity != batch.back()) {
                ASSERT_TRUE(entity->promote(*world));
                entity->dying = true;
            }
        }
        ASSERT_TRUE(world->update(DT));
        for (auto& entity : batch) {
            EXPECT_EQ(entity->collections, 1u);
            EXPECT_EQ(entity->destructions, entity == batch.back() ? 0u : 1u);
            EXPECT_EQ(entity->uninitializations, entity == batch.back() ? 0u : 1u);
        }
        ASSERT_TRUE(world->remove_entity(batch.back()->entity_id(), false));
        auto emitter = std::make_shared<BatchPresentationEntity>(root);
        emitter->currentPosition[0] = static_cast<float>(world->geometry().width()) - 1;
        ASSERT_TRUE(world->add_entity(emitter));
        Particle newborn;
        newborn.type = Particle::Type::Text;
        newborn.size = newborn.baseSize = 1;
        newborn.string = "presentation-birth-fixture";
        newborn.position = Vec2F(world->client_window().center());
        newborn.velocity = newborn.finalVelocity = {60, 0};
        newborn.approach = {};
        newborn.ignoreWind = true;
        newborn.collidesForeground = false;
        newborn.collidesLiquid = false;
        newborn.timeToLive = 2.0f;
        emitter->nextParticle = newborn;
        ASSERT_TRUE(world->update(DT));
        WorldRenderData display;
        auto findNewborn = [&]() -> std::optional<std::reference_wrapper<ParticleSample const>> {
            for (auto const& particle : display.particles)
                if (particle.string == newborn.string)
                    return std::cref(particle);
            return {};
        };
        world->set_async_lighting(false);
        world->set_full_bright(true);
        for (float alpha : {0.0f, 0.5f, 1.0f, 0.25f}) {
            ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext(alpha)));
            auto sampled = findNewborn();
            ASSERT_TRUE(sampled);
            EXPECT_EQ(sampled->get().position, newborn.position);
            EXPECT_FLOAT_EQ(sampled->get().timeToLive, 2.0f);
        }
        EXPECT_EQ(emitter->lightCollections, 0u);
        emitter->nextPosition = Vec2F{1, emitter->currentPosition[1]};
        ASSERT_TRUE(world->update(DT));
        auto sample = world->sample_entity(*emitter, PresentationContext(0.25f));
        EXPECT_FLOAT_EQ(sample.context.interpolation(), 0.25f);
        EXPECT_FLOAT_EQ(sample.offset[0], -1.5f);
        EXPECT_FLOAT_EQ(sample.offset[1], 0.0f);

        ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext(0.25f)));
        List<Vec2F> submittedPositions;
        for (auto const& entity : display.entityDrawables) {
            for (auto const& [layer, drawables] : entity.layers) {
                EXPECT_NE(layer, BatchPresentationEntity::EMPTY_LAYER);
                if (layer == BatchPresentationEntity::BATCH_LAYER)
                    for (auto const& drawable : drawables)
                        submittedPositions.push_back(drawable.position);
            }
        }
        EXPECT_EQ(submittedPositions, (List<Vec2F>{{8.5f, 1}, {-1.5f, 6}, {2.5f, 7}, {1.5f, 5}}));
        world->set_full_bright(false);

        // Sample a real callback light at the same fractional presentation as
        // the sprite. Its canonical center is across the wrap from the view.
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE((*configuration)->set("waterEffects", true));
        auto const window = world->client_window();
        int const y = window.center().y();
        float const width = static_cast<float>(world->geometry().width());
        world->set_client_window(RectI::with_size({0, y - 2}, {4, 4}));
        emitter->light = LightSource{.position = {width + 0.25f, y + 0.5f},
                                     .color = {4.0f, 0.25f, 0.5f},
                                     .type = LightType::Point,
                                     .pointBeam = 0.7f,
                                     .beamAngle = std::numbers::pi_v<float> / 2.0f,
                                     .beamAmbience = 0.2f};
        ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext(0.25f)));
        auto lights =
            std::span(display.surfaceLightEmitters).first(display.surfaceLightEmitterCount);
        auto sampledLight =
            std::ranges::find(lights, emitter->light->color, &SurfaceLightEmitter::color);
        ASSERT_NE(sampledLight, lights.end());
        EXPECT_FLOAT_EQ(sampledLight->position.x(), width - 1.25f);
        EXPECT_FLOAT_EQ(sampledLight->position.y(), y + 0.5f);
        EXPECT_GT(sampledLight->range, sampledLight->radius);
        EXPECT_LE(sampledLight->range, 12.0f);
        EXPECT_NEAR(sampledLight->beamDirection.x(), 0.0f, 1e-6f);
        EXPECT_FLOAT_EQ(sampledLight->beamDirection.y(), 1.0f);
        EXPECT_FLOAT_EQ(sampledLight->pointBeam, emitter->light->pointBeam);
        EXPECT_FLOAT_EQ(sampledLight->beamAmbience, emitter->light->beamAmbience);
        world->set_full_bright(true);
        ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext(0.25f)));
        EXPECT_EQ(display.surfaceLightEmitterCount, 0u);
        world->set_full_bright(false);
        world->set_client_window(window);
        emitter->light.reset();
        ASSERT_TRUE((*configuration)->set("waterEffects", false));

        PresentationLifecycleEntity replacement(root);
        ASSERT_TRUE(replacement.init(*world, emitter->entity_id(), EntityMode::Slave));
        auto replaced = world->sample_entity(replacement, PresentationContext(0.25f));
        EXPECT_EQ(replaced.offset, Vec2F());
        EXPECT_FLOAT_EQ(replaced.context.interpolation(), 1.0f);
        ASSERT_TRUE(replacement.uninit());
        emitter->reset_presentation();
        auto reset = world->sample_entity(*emitter, PresentationContext(0.25f));
        EXPECT_EQ(reset.offset, Vec2F());
        EXPECT_FLOAT_EQ(reset.context.interpolation(), 1.0f);
        ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext()));
        EXPECT_EQ(emitter->lightCollections, 2u);
        auto advanced = findNewborn();
        ASSERT_TRUE(advanced);
        auto travel = world->geometry().diff(advanced->get().position, newborn.position);
        EXPECT_NEAR(travel[0], 1.0f, 1e-4f);
        EXPECT_NEAR(travel[1], 0.0f, 1e-4f);
        EXPECT_NEAR(advanced->get().timeToLive, 2.0f - DT, 1e-6f);

        // Pick a dark cell in the real Outpost, not a fixed pixel whose ambient
        // color could mask the two sources after an asset change.
        auto published = world->wait_for_lighting(std::ref(display));
        ASSERT_TRUE(published && *published);
        auto lightAt = [&](Vec2I cell) {
            auto index = cell - display.lightMinPosition;
            return display.lightMap.get(index[0], index[1]);
        };
        auto interior = world->client_window().padded(-4);
        std::optional<Vec2I> probeCell;
        Vec3F baseline = Vec3F::filled(1.0f);
        for (int x = interior.x_min(); x < interior.x_max(); ++x) {
            for (int y = interior.y_min(); y < interior.y_max(); ++y) {
                auto light = lightAt({x, y});
                ASSERT_TRUE(light) << light.error().what();
                if (light->max() < baseline.max()) {
                    probeCell = Vec2I(x, y);
                    baseline = *light;
                }
            }
        }
        ASSERT_TRUE(probeCell);
        auto lightPosition = center_of_tile(*probeCell);
        Particle flash = newborn;
        flash.string = "particle-light-fixture";
        flash.position = lightPosition;
        flash.light = Color::rgb(255, 0, 0);
        flash.fade = 2.0f / DT;
        emitter->light = LightSource{.position = lightPosition, .color = Vec3F(0, 0, 1)};
        emitter->nextParticle = flash;
        ASSERT_TRUE(world->update(DT));  // Birth is collected after the tick.
        ASSERT_TRUE(world->update(DT));  // Move and fade the logical particle to clear.

        std::array<Vec3F, 2> colors;
        for (unsigned endpoint = 0; endpoint != colors.size(); ++endpoint) {
            ASSERT_TRUE(world->render(display, 0, std::nullopt,
                                      PresentationContext(static_cast<float>(endpoint))));
            auto particle = std::ranges::find(display.particles, flash.string, &Particle::string);
            ASSERT_NE(particle, display.particles.end());
            auto sampledPosition = lightPosition + Vec2F(static_cast<float>(endpoint), 0);
            EXPECT_EQ(particle->position, sampledPosition);
            EXPECT_EQ(particle->light, endpoint == 0 ? flash.light : Color::PALETTE_CLEAR);
            auto available = world->wait_for_lighting(std::ref(display));
            ASSERT_TRUE(available && *available);
            auto light = lightAt(*probeCell);
            ASSERT_TRUE(light) << light.error().what();
            colors[endpoint] = *light;
        }
        EXPECT_GT(colors[0][0], colors[1][0]);  // Only the sampled red spread light faded.
        EXPECT_GT(colors[1][2], baseline[2]);   // The co-located blue entity light survived.
        EXPECT_FLOAT_EQ(colors[0][2], colors[1][2]);

        ASSERT_TRUE(world->remove_entity(emitter->entity_id(), false));

        auto parametersData =
            net_store_visitable_world_parameters(world->current_template()->world_parameters());
        ASSERT_TRUE(parametersData);
        auto parameters = net_load_visitable_world_parameters(parametersData->span());
        ASSERT_TRUE(parameters && *parameters);
        auto installed = world->current_template()->world_parameters();
        ASSERT_GT(parametersData->size(), 1u);
        parametersData->remove_suffix(1);
        EXPECT_FALSE(world->handle_incoming_packets(
            {std::make_shared<WorldParametersUpdatePacket>(std::move(*parametersData))}));
        EXPECT_EQ(world->current_template()->world_parameters(), installed);
        auto savedRule = (*parameters)->beamUpRule;
        (*parameters)->beamUpRule = static_cast<BeamUpRule>(0xff);
        auto unknownRule = net_store_visitable_world_parameters(*parameters);
        ASSERT_TRUE(unknownRule);
        EXPECT_FALSE(world->handle_incoming_packets(
            {std::make_shared<WorldParametersUpdatePacket>(std::move(*unknownRule))}));
        EXPECT_EQ(world->current_template()->world_parameters(), installed);
        (*parameters)->beamUpRule = savedRule;
        auto metadata = root.content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata);
        auto image = Drawable::make_image(**metadata, "/rendering/sprites/error.png", 1.0f, false,
                                          newborn.position);
        ASSERT_TRUE(image);
        List<Directives> choices{Directives("?flipx"), Directives("?flipy"),
                                 Directives("?hueshift=27")};
        for (unsigned mode = 0; mode != 3; ++mode) {
            auto& options = (*parameters)->globalDirectives;
            options.reset();
            if (mode == 1)
                options.emplace();
            if (mode == 2)
                options = choices;
            auto encoded = net_store_visitable_world_parameters(*parameters);
            ASSERT_TRUE(encoded);
            ASSERT_TRUE(world->handle_incoming_packets(
                {std::make_shared<WorldParametersUpdatePacket>(std::move(*encoded))}));
            auto probe = std::make_shared<PresentationLifecycleEntity>(root);
            probe->image = *image;
            ASSERT_TRUE(world->add_entity(probe));
            auto expectedDirective = [&](EntityId id) {
                return mode == 2 ? choices[static_cast<unsigned>(id) % choices.size()].string()
                                 : String();
            };
            auto expected = expectedDirective(probe->entity_id());
            AssetPath tickMarker(std::string_view{
                Star::format("/rendering/sprites/error.png?hueshift={}", 10 + mode)});
            AssetPath removalMarker(std::string_view{
                Star::format("/rendering/sprites/error.png?hueshift={}", 20 + mode)});
            probe->nextParticle = newborn;
            probe->nextParticle->type = Particle::Type::Textured;
            probe->nextParticle->image = tickMarker;
            auto damage = std::make_shared<DamageNotificationPacket>();
            auto& hit = damage->remoteDamageNotification.damageNotification;
            hit.targetEntityId = -19;
            hit.position = newborn.position + Vec2F{static_cast<float>(mode) * 4, 0};
            hit.damageSourceKind = "presentation-directive-test";
            hit.targetMaterialKind = "organic";
            ASSERT_TRUE(world->handle_incoming_packets({damage}));
            ASSERT_TRUE(world->update(DT));
            ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext()));
            bool sawImage = false;
            for (auto const& entity : display.entityDrawables) {
                for (auto const& [layer, drawables] : entity.layers) {
                    if (layer != probe->FIXTURE_LAYER || drawables.empty())
                        continue;
                    ASSERT_EQ(drawables.size(), 1u);
                    EXPECT_EQ(drawables.front().image_part().image.directives.to_string(),
                              expected);
                    sawImage = true;
                }
            }
            EXPECT_TRUE(sawImage);
            probe->nextParticle = newborn;
            probe->nextParticle->type = Particle::Type::Textured;
            probe->nextParticle->image = removalMarker;
            ASSERT_TRUE(world->remove_entity(probe->entity_id(), true));
            ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext()));
            bool sawTick = false, sawRemoval = false, sawHit = false;
            for (auto const& particle : display.particles) {
                if (particle.type != Particle::Type::Textured)
                    continue;
                if (particle.image == tickMarker || particle.image == removalMarker) {
                    EXPECT_EQ(particle.directives.to_string(), expected);
                    sawTick |= particle.image == tickMarker;
                    sawRemoval |= particle.image == removalMarker;
                } else if (particle.image.basePath == "/rendering/sprites/error.png" &&
                           particle.image.directives.empty() &&
                           world->geometry().diff(particle.position, hit.position).magnitude() <
                               0.5f) {
                    EXPECT_EQ(particle.directives.to_string(),
                              expectedDirective(hit.targetEntityId));
                    sawHit = true;
                }
            }
            EXPECT_TRUE(sawTick);
            EXPECT_TRUE(sawRemoval);
            EXPECT_TRUE(sawHit);
        }

        // Exercise the real incoming death-packet path, including its optional
        // interpolation timer. Every intervening live tick and the final removal
        // may collect once, never both regular and teardown passes in one tick.
        for (bool failCollection : {false, true}) {
            auto slave = std::make_shared<PresentationLifecycleEntity>(root);
            slave->failCollection = failCollection;
            ASSERT_TRUE(world->add_entity(slave));
            ASSERT_TRUE(slave->in_world());
            auto id = slave->entity_id();
            auto packet = std::make_shared<EntityDestroyPacket>(id, ByteArray{}, true);
            ASSERT_TRUE(world->handle_incoming_packets({packet}));
            EXPECT_LE(slave->collections, 1u);
            for (unsigned tick = 0; tick != 120 && world->entity(id); ++tick) {
                auto before = slave->collections;
                ASSERT_TRUE(world->update(DT));
                EXPECT_LE(slave->collections - before, 1u);
            }
            EXPECT_FALSE(world->entity(id));
            EXPECT_FALSE(slave->in_world());
            EXPECT_EQ(slave->destructions, 1u);
            EXPECT_EQ(slave->uninitializations, 1u);
            EXPECT_GT(slave->collections, 0u);
        }

        auto master = std::make_shared<PresentationLifecycleEntity>(root);
        master->failCollection = true;
        ASSERT_TRUE(world->add_entity(master));
        ASSERT_TRUE(master->promote(*world));
        auto masterId = master->entity_id();
        auto failed = world->remove_entity(masterId, true);
        ASSERT_FALSE(failed);
        ASSERT_TRUE(failed.error().diagnostic_summary()->entity);
        EXPECT_EQ(failed.error().diagnostic_summary()->entity->id, masterId);
        EXPECT_EQ(failed.error().diagnostic_summary()->entity->stage, "collectRenderEvents");
        EXPECT_TRUE(world->entity(masterId));
        EXPECT_EQ(master->destructions, 0u);
        EXPECT_EQ(master->uninitializations, 0u);
        ASSERT_TRUE(world->remove_entity(masterId, false));
        ASSERT_TRUE((*universe)->close());
    });

const GameTestRegistration REPLICA_RETIREMENT_FAILURE(
    "WorldClientTest", "ReplicaCleanupFailureIsNotARejectedFrame", [](GameTest& fixture) {
        struct FailingReplica final : PresentationLifecycleEntity {
            using PresentationLifecycleEntity::PresentationLifecycleEntity;
            std::expected<void, StarException>
            read_net_state(ByteArray const&, float, NetCompatibilityRules) override {
                return std::unexpected(JsonException("malformed replica field"));
            }
            std::expected<void, StarException> uninit() override {
                if (auto cleared = PresentationLifecycleEntity::uninit(); !cleared)
                    return cleared;
                return std::unexpected(JsonException("failed replica cleanup"));
            }
        };
        TestClientWorld scene(fixture.root());
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        auto replica = std::make_shared<FailingReplica>(fixture.root());
        ASSERT_TRUE(world.add_entity(replica));
        auto const id = replica->entity_id();
        auto failed = world.handle_incoming_packets(
            {std::make_shared<EntityDestroyPacket>(id, ByteArray{}, true)});
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().has_related_error());
        EXPECT_TRUE(std::string_view(failed.error().what()).contains("failed replica cleanup"));
        EXPECT_FALSE(world.entity(id));
        EXPECT_FALSE(replica->in_world());
        EXPECT_EQ(replica->uninitializations, 1u);
        EXPECT_EQ(replica->destructions, 0u);
    });

const GameTestRegistration DETACHED_PLANT_IMPACT(
    "PlantDrop", "FinalSparseImpactContinuesAfterDeathPacketWithoutLateReplay",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        constexpr unsigned WIDTH_IN_TILES = 8;
        Image sparse(WIDTH_IN_TILES * TILE_PIXELS, TILE_PIXELS, PixelFormat::RGBA32);
        for (unsigned y = 0; y < TILE_PIXELS; ++y)
            for (unsigned x = 0; x < WIDTH_IN_TILES * TILE_PIXELS; ++x)
                ASSERT_TRUE(sparse.set(x, y, Vec4B(255, 255, 255, x < TILE_PIXELS ? 255 : 0)));
        Buffer png;
        ASSERT_TRUE(sparse.write_png(fixture.root().logger(), png));
        constexpr auto IMAGE_PATH = "/plant-retired-sparse.png";
        ASSERT_TRUE(File::write_file(png.take_data(),
                                     File::relative_to(overlay, "plant-retired-sparse.png")));

        auto settings = private_root_settings(fixture.root_settings(), *directory, overlay);
        settings.mixRandomEntropy = false;
        auto createdRoot = Root::create(std::move(settings));
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        Root& root = **createdRoot;
        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();
        world->set_async_lighting(false);
        world->set_full_bright(true);
        constexpr float DT = 1.0f / 60;
        constexpr EntityId LIVE_ID = 16319;
        constexpr EntityId LATE_ID = 16320;
        constexpr EntityId BROKEN_ID = 16321;
        Vec2F origin(world->client_window().center());

        Plant::PlantPiece piece;
        piece.image = String(std::string_view(IMAGE_PATH));
        piece.kind = Plant::Stem;
        piece.spaces.add({0, 0});
        piece.structuralSegment = true;
        String marker = "plant-detached-impact-test";
        Json particle = JsonObject{{"type", "text"},
                                   {"text", marker},
                                   {"timeToLive", 10},
                                   {"ignoreWind", true},
                                   {"collidesForeground", false},
                                   {"collidesLiquid", false}};
        Json stem = JsonObject{
            {"particles", JsonObject{{"hitGround", JsonObject{{"options", JsonArray{particle}},
                                                              {"density", 2}}}}}};
        auto source = PlantDrop::create(root, {piece}, origin, {}, "retired tree", true, stem, {},
                                        {}, false, 0);
        ASSERT_TRUE(source);
        ASSERT_TRUE((*source)->init(*world, LIVE_ID, EntityMode::Master));
        auto store = (*source)->net_store();
        auto baseline = (*source)->write_net_state();
        ASSERT_TRUE(store && baseline);
        ASSERT_TRUE(world->handle_incoming_packets(
            {std::make_shared<EntityCreatePacket>(EntityType::PlantDrop, *store, baseline->first,
                                                  BROKEN_ID),
             std::make_shared<EntityCreatePacket>(EntityType::PlantDrop, std::move(*store),
                                                  std::move(baseline->first), LIVE_ID)}));
        auto live = world->entity(LIVE_ID);
        auto broken = world->entity(BROKEN_ID);
        ASSERT_TRUE(live && broken);
        for (unsigned tick = 0; tick < 30; ++tick)
            ASSERT_TRUE(world->update(DT));

        ASSERT_TRUE((*source)->update(5001, 1));
        auto final = (*source)->write_net_state(baseline->second);
        auto lateStore = (*source)->net_store();
        auto lateState = (*source)->snapshot_net_state();
        ASSERT_TRUE(final && lateStore && lateState);
        ASSERT_TRUE((*source)->uninit());

        // A bad final frame must not emit a death effect or prevent the next
        // replica's sparse impact from being delivered exactly once.
        struct Capture final : LogSink {
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message.contains("Stage: finalNetState"))
                    report = message;
                return {};
            }
            std::string report;
        };
        auto sink = std::make_shared<Capture>();
        sink->set_level(LogLevel::Warn);
        root.logger().add_sink(sink);
        ASSERT_GT(lateState->first.size(), 1u);
        root.random().seed(0x51a7710);
        ASSERT_TRUE(world->handle_incoming_packets(
            {std::make_shared<EntityDestroyPacket>(BROKEN_ID,
                                                   ByteArray(lateState->first.span().first(1)),
                                                   true),
             std::make_shared<EntityDestroyPacket>(LIVE_ID, std::move(final->first), true)}));
        EXPECT_FALSE(world->entity(BROKEN_ID));
        EXPECT_FALSE(broken->in_world());
        EXPECT_TRUE(sink->report.contains(std::format("plantDrop #{} (Slave)", BROKEN_ID)));
        EXPECT_TRUE(sink->report.contains("Position:"));
        EXPECT_TRUE(sink->report.contains(IMAGE_PATH));
        EXPECT_TRUE(sink->report.contains("Image provider:"));
        for (unsigned tick = 0; tick < 120 && world->entity(LIVE_ID); ++tick)
            ASSERT_TRUE(world->update(DT));
        ASSERT_FALSE(world->entity(LIVE_ID));
        ASSERT_FALSE(live->in_world());

        WorldRenderData display;
        auto particleCount = [&] {
            return std::ranges::count(display.particles, marker, &Particle::string);
        };
        ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext()));
        EXPECT_LT(particleCount(), 4);
        for (unsigned tick = 0; tick < 120 && particleCount() < 4; ++tick) {
            ASSERT_TRUE(world->update(DT));
            ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext()));
        }
        ASSERT_EQ(particleCount(), 4);

        ASSERT_TRUE(world->handle_incoming_packets(
            {std::make_shared<EntityCreatePacket>(EntityType::PlantDrop, std::move(*lateStore),
                                                  std::move(lateState->first), LATE_ID)}));
        ASSERT_TRUE(world->entity(LATE_ID));
        for (unsigned tick = 0; tick < 30; ++tick)
            ASSERT_TRUE(world->update(DT));
        ASSERT_TRUE(world->handle_incoming_packets(
            {std::make_shared<EntityDestroyPacket>(LATE_ID, ByteArray{}, true)}));
        for (unsigned tick = 0; tick < 120; ++tick)
            ASSERT_TRUE(world->update(DT));
        ASSERT_FALSE(world->entity(LATE_ID));
        ASSERT_TRUE(world->render(display, 0, std::nullopt, PresentationContext()));
        EXPECT_EQ(particleCount(), 4);
    });
