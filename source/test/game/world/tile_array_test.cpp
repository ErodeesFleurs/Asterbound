import star.rect;
import star.list;
import star.map;
import star.multi_array;
import star.set;
import star.vector;
import star.falling_blocks_agent;
import star.material_types;
import star.random;
import star.thread;
import star.worker_pool;
import star.execution;
import star.engine_kernel;
import star.simulation_batches;

import std;
import star.format;
import star.sector_array_2d;
import star.tile_sector_array;
import star.assets;
import star.data_stream;
import star.data_stream_devices;
import star.json;
import star.string;
import star.tile_damage;
import star.collision_block;
import star.collision_generator;
import star.poly;
import star.world_geometry;
import star.world_impl;
import star.world_tiles;

#include "gtest/gtest.h"

import star.array;
import star.algorithm;
import star.file;
import star.liquids_database;
import star.net_packets;
import star.tile_modification;
import star.universe_client;
import star.warping;
import star.world;
import star.world_client;
import star.world_server;
import star.game_test;
import star.root;
import star.game_types;
import star.image_metadata_database;
import star.material_database;
import star.material_render_profile;
import star.tile_drawer;
import star.world_render_data;
using namespace Star;

namespace {

const GameTestRegistration TILE_PREFLIGHT_ORDER(
    "TileModificationPreflight", "SingletonAndBatchPreserveSupportOrderingAndProtection",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto server = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto generated = (*server)->generate_region({8, 0, 32, 22});
        ASSERT_TRUE(generated) << generated.error().what();

        Vec2I const deferredA(12, 12), deferredB(16, 16);
        Vec2I const definiteA(20, 0), definiteB(24, 0), protectedPosition(28, 0);
        DungeonId const protectedDungeon = 42;
        (*server)->set_tile_protection_enabled(true);
        ASSERT_TRUE((*server)->set_dungeon_id(RectI::with_size(protectedPosition, {1, 1}),
                                              protectedDungeon));
        ASSERT_TRUE((*server)->set_tile_protection(protectedDungeon, true));
        ASSERT_TRUE((*server)->is_tile_protected(protectedPosition));

        World const& world = **server;
        TileModification const material = PlaceMaterial{.layer = TileLayer::Foreground,
                                                        .material = *dirt,
                                                        .materialHueShift = {}};
        for (auto const& [position, expected] :
             std::array{std::pair{deferredA, false}, std::pair{deferredB, false},
                        std::pair{definiteA, true}, std::pair{definiteB, true},
                        std::pair{protectedPosition, false}}) {
            SCOPED_TRACE(testing::PrintToString(position));
            EXPECT_EQ(world.can_modify_tile(position, material, true), expected);
            auto single = world.valid_tile_modifications({{position, material}}, true);
            ASSERT_TRUE(single) << single.error().what();
            EXPECT_EQ(single->size(), expected ? 1u : 0u);
        }

        auto deferredOnly =
            world.valid_tile_modifications({{deferredB, material}, {deferredA, material}}, true);
        ASSERT_TRUE(deferredOnly) << deferredOnly.error().what();
        EXPECT_TRUE(deferredOnly->empty());

        MaterialId const unknownMaterial = FIRST_META_MATERIAL_ID - 1;
        ASSERT_FALSE((*materials)->is_valid_material_id(unknownMaterial));
        TileModification const invalid = PlaceMaterial{.layer = TileLayer::Background,
                                                       .material = unknownMaterial,
                                                       .materialHueShift = {}};
        EXPECT_EQ(world.can_modify_tile(protectedPosition, invalid, true), false);
        EXPECT_FALSE(world.can_modify_tile(definiteA, invalid, true).has_value());

        auto valid = world.valid_tile_modifications({{deferredB, material},
                                                     {definiteB, material},
                                                     {protectedPosition, invalid},
                                                     {deferredA, material},
                                                     {definiteA, material},
                                                     {definiteB, std::monostate{}}},
                                                    true);
        ASSERT_TRUE(valid) << valid.error().what();
        ASSERT_EQ(valid->size(), 4u);
        EXPECT_EQ((*valid)[0].first, definiteB);
        EXPECT_EQ((*valid)[1].first, definiteA);
        EXPECT_EQ((*valid)[2].first, deferredB);
        EXPECT_EQ((*valid)[3].first, deferredA);
        auto invalidBatch =
            world.valid_tile_modifications({{definiteB, material}, {definiteA, invalid}}, true);
        EXPECT_FALSE(invalidBatch.has_value());
    });

const GameTestRegistration TILE_PREFLIGHT_PREDICTED_SUPPORT(
    "TileModificationPreflight", "ClientKeepsCenterSupportAcrossPredictedNeighborReads",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        auto liquids = root.content().get<LiquidsDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        ASSERT_TRUE(liquids) << liquids.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto water = (*liquids)->liquid_id("water");
        ASSERT_TRUE(dirt) << dirt.error().what();
        ASSERT_TRUE(water) << water.error().what();

        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto universe =
            UniverseClient::create(root, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto server = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto closeServer = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID, **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto closeClient = make_scope_exit([&] { EXPECT_TRUE((*client)->close()); });

        TileModification const foreground = PlaceMaterial{.layer = TileLayer::Foreground,
                                                          .material = *dirt,
                                                          .materialHueShift = {}};
        TileModification const background = PlaceMaterial{.layer = TileLayer::Background,
                                                          .material = *dirt,
                                                          .materialHueShift = {}};
        TileModification const liquid = PlaceLiquid{.liquid = *water, .liquidLevel = 0.5f};
        Vec2I const supported(10, 10), unsupported(15, 10), lastNeighbor(1, 1);
        EXPECT_EQ((*client)->can_modify_tile(supported, foreground, true), false);

        auto accepted = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                              SpawnTargetPosition(Vec2F(31, 42)), true);
        ASSERT_TRUE(accepted) << accepted.error().what();
        ASSERT_TRUE(*accepted);
        auto start = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(start) << start.error().what();
        auto started = (*client)->handle_incoming_packets(*start);
        ASSERT_TRUE(started) << started.error().what();
        auto acknowledged = (*server)->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                               (*client)->get_outgoing_packets());
        ASSERT_TRUE(acknowledged) << acknowledged.error().what();
        ASSERT_TRUE((*client)->in_world());

        auto tiles = std::make_shared<TileArrayUpdatePacket>();
        tiles->min = {8, 8};
        auto sized = tiles->array.set_size({10, 5});
        ASSERT_TRUE(sized) << sized.error().what();
        NetTile empty;
        empty.foreground = empty.background = EMPTY_MATERIAL_ID;
        empty.collision = CollisionKind::None;
        tiles->array.fill(empty);
        tiles->array(2, 1).background = *dirt;  // Support the prediction at the first center.
        tiles->array(9, 3).background = *dirt;  // Support the last neighbor of the second center.
        auto loaded = (*client)->handle_incoming_packets({tiles});
        ASSERT_TRUE(loaded) << loaded.error().what();

        auto pending =
            (*client)->apply_tile_modifications({{supported, background},
                                                 {supported + lastNeighbor, liquid},
                                                 {unsupported, liquid},
                                                 {unsupported + lastNeighbor, background}},
                                                true);
        ASSERT_TRUE(pending) << pending.error().what();
        ASSERT_TRUE(pending->empty());

        // Both center reads borrow the client's prediction scratch tile. The last
        // neighbor overwrites that scratch with precisely the opposite support state.
        World const& world = **client;
        EXPECT_EQ(world.can_modify_tile(supported, foreground, true), true);
        EXPECT_EQ(world.can_modify_tile(unsupported, foreground, true), false);
        auto valid =
            world.valid_tile_modifications({{unsupported, foreground}, {supported, foreground}},
                                           true);
        ASSERT_TRUE(valid) << valid.error().what();
        ASSERT_EQ(valid->size(), 2u);
        EXPECT_EQ((*valid)[0].first, supported);
        EXPECT_EQ((*valid)[1].first, unsupported);
    });

const GameTestRegistration MONITORED_TILE_RETENTION(
    "WorldClientTest", "MonitoringRetainsWrappedTilesAndEvictsDistantSectors",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt);
        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto universe =
            UniverseClient::create(root, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto server = WorldServer::create(root, {1024, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto closeServer = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID, **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto closeClient = make_scope_exit([&] { EXPECT_TRUE((*client)->close()); });
        auto joined = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                            SpawnTargetPosition(Vec2F(4, 60)), true);
        ASSERT_TRUE(joined && *joined);
        auto start = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(start);
        ASSERT_TRUE((*client)->handle_incoming_packets(*start));

        Vec2I const left(1023, 60), right(0, 60), distant(512, 60);
        auto const missing = (*client)->material(distant, TileLayer::Background);
        ASSERT_NE(missing, *dirt);
        NetTile marker;
        marker.background = *dirt;
        for (auto pos : {left, right, distant}) {
            auto packet = std::make_shared<TileArrayUpdatePacket>();
            packet->min = pos;
            ASSERT_TRUE(packet->array.set_size({1, 1}, marker));
            ASSERT_TRUE((*client)->handle_incoming_packets({packet}));
        }
        ASSERT_EQ((*client)->material(distant, TileLayer::Background), *dirt);

        (*client)->set_client_window({-4, 56, 4, 64});
        for (int tick = 0; tick != 2; ++tick) {
            auto updated = (*client)->update(1.0f / 60.0f);
            ASSERT_TRUE(updated) << updated.error().what();
            EXPECT_EQ((*client)->material(left, TileLayer::Background), *dirt);
            EXPECT_EQ((*client)->material(right, TileLayer::Background), *dirt);
            EXPECT_EQ((*client)->material(distant, TileLayer::Background), missing);
        }
        (*client)->set_client_window({508, 56, 516, 64});
        ASSERT_TRUE((*client)->update(1.0f / 60.0f));
        EXPECT_EQ((*client)->material(left, TileLayer::Background), missing);
        EXPECT_EQ((*client)->material(right, TileLayer::Background), missing);
    });

const GameTestRegistration TILE_MATCH_RULES(
    "TileDrawerTest", "RuleJoinsPreserveFailuresAndLayerSemantics", [](GameTest& fixture) {
        auto materials = fixture.root().content().get<MaterialDatabase>();
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        if (!fixture.check(bool(materials),
                           materials ? "load material catalog" : materials.error().what()) ||
            !fixture.check(bool(metadata),
                           metadata ? "load image metadata" : metadata.error().what()))
            return;
        auto dirt = (*materials)->material_id("dirt");
        auto grass = (*materials)->mod_id("grass");
        if (!fixture.check(bool(dirt), dirt ? "resolve dirt" : dirt.error().what()) ||
            !fixture.check(bool(grass), grass ? "resolve grass" : grass.error().what()))
            return;

        WorldRenderData renderData;
        renderData.geometry = WorldGeometry(Vec2U{8, 8});
        renderData.tileMinPosition = {6, 3};
        auto sized = renderData.tiles.set_size({4, 1});
        if (!fixture.check(bool(sized), sized ? "allocate match tiles" : sized.error().what()))
            return;
        renderData.tiles.fill(TileDrawer::DEFAULT_RENDER_TILE);
        auto& base = renderData.tiles(1, 0);
        base.foreground = base.background = *dirt;
        base.foregroundMod = *grass;
        base.foregroundHueShift = 11;
        base.foregroundModHueShift = 37;
        renderData.tiles(0, 0) = base;
        renderData.tiles(0, 0).foregroundMod = NO_MOD_ID;
        renderData.tiles(2, 0) = base;  // world X = 0, one step across the seam
        renderData.tiles(2, 0).foregroundHueShift = 12;
        renderData.tiles(2, 0).foregroundModHueShift = 38;
        renderData.tiles(3, 0) = base;
        renderData.tiles(3, 0).foreground = EMPTY_MATERIAL_ID;

        auto spec = Json::parse_json(R"json({
    "representativePiece": "",
    "pieces": {},
    "rules": {
      "connects": { "entries": [{"type":"Connects"}] },
      "disconnected": { "entries": [{"type":"Connects", "inverse":true}] },
      "shadows": { "entries": [{"type":"Shadows"}, {"type":"Shadows"}] },
      "self": { "entries": [{"type":"EqualsSelf"}] },
      "selfHue": { "entries": [{"type":"EqualsSelf", "matchHue":true}] },
      "missing": { "entries": [
        {"type":"PropertyEquals", "propertyName":"asterboundRuntimeMatchMissing", "propertyValue":null}
      ] },
      "anySuccessBeforeError": { "join":"Any", "entries": [
        {"type":"Connects"},
        {"type":"PropertyEquals", "propertyName":"asterboundRuntimeMatchMissing", "propertyValue":null}
      ] },
      "allFailureBeforeError": { "join":"All", "entries": [
        {"type":"Connects", "inverse":true},
        {"type":"PropertyEquals", "propertyName":"asterboundRuntimeMatchMissing", "propertyValue":null}
      ] },
      "emptyAll": {},
      "emptyAny": { "join":"Any" }
    }
  })json");
        if (!fixture.check(bool(spec), spec ? "read matching profile spec" : spec.error().what()))
            return;
        auto idRule = [](std::uint16_t id) -> Json {
            return JsonObject{{"entries", JsonArray{JsonObject{{"type", "EqualsId"}, {"id", id}}}}};
        };
        spec = spec->set_path("rules.dirtId", idRule(*dirt));
        if (!fixture.check(bool(spec), spec ? "configure material ID rule" : spec.error().what()))
            return;
        spec = spec->set_path("rules.grassId", idRule(*grass));
        if (!fixture.check(bool(spec), spec ? "configure mod ID rule" : spec.error().what()))
            return;
        auto point = [](String name, int x = 1) -> Json {
            return JsonArray{JsonArray{x, 0}, std::move(name)};
        };
        auto all = [&](String name, int x = 1) -> JsonObject {
            return {{"matchAllPoints", JsonArray{point(std::move(name), x)}}};
        };
        using enum TileLayer;
        struct RuleCase {
            std::string_view description;
            JsonObject match;
            std::optional<bool>
                expected;  // Absent means strict material property lookup must fail.
            TileLayer layer = Foreground;
            bool isMod = false;
        };
        RuleCase const cases[] = {
            {"mod connects to supporting material without a mod", all("connects", -1), true,
             Foreground, true},
            {"mod does not connect to an empty supporting tile with a mod", all("connects", 2),
             false, Foreground, true},
            {"inversion applies to the result of Connects", all("disconnected", 2), true},
            {"foreground material does not shadow itself", all("shadows"), false},
            {"foreground material shadows background", all("shadows"), true, Background},
            {"background without a foreground profile is not shadowed", all("shadows", 2), false,
             Background},
            {"a material matches itself across the seam without a hue constraint", all("self"),
             true},
            {"a material does not match its different hue across the seam", all("selfHue"), false},
            {"a material with the same hue matches itself", all("selfHue", -1), true},
            {"a mod with a different hue matches itself without a hue constraint", all("self"),
             true, Foreground, true},
            {"a mod does not match its different hue with a hue constraint", all("selfHue"), false,
             Foreground, true},
            {"a mod with the same hue matches itself", all("selfHue", 0), true, Foreground, true},
            {"a material matches the configured material ID", all("dirtId"), true},
            {"a different material fails the configured material ID rule", all("dirtId", 2), false},
            {"a mod matches the configured mod ID", all("grassId", 2), true, Foreground, true},
            {"an absent mod fails the configured mod ID rule", all("grassId", -1), false,
             Foreground, true},
            {"absent property on a real material is an error", all("missing"), std::nullopt},
            {"absent property on a real mod defaults to null", all("missing"), true, Foreground,
             true},
            {"missing mod profile does not match null", all("missing", -1), false, Foreground,
             true},
            {"missing material profile does not match null", all("missing", 2), false},
            {"Any rules still evaluate later fallible entries", all("anySuccessBeforeError"),
             std::nullopt},
            {"All rules skip later entries after failure", all("allFailureBeforeError"), false},
            {"Any points still evaluate later fallible points",
             {{"matchAnyPoints", JsonArray{point("connects"), point("missing")}}},
             std::nullopt},
            {"All points skip later points after failure",
             {{"matchAllPoints", JsonArray{point("disconnected"), point("missing")}}},
             false},
            {"empty point sets match even in Any", {{"matchAnyPoints", JsonArray{}}}, true},
            {"empty All rules match", all("emptyAll"), true},
            {"empty Any rules do not match", all("emptyAny"), false},
        };
        for (auto const& test : cases) {
            auto configured =
                spec->set("matches", JsonArray{JsonArray{"main", JsonArray{test.match}}});
            if (!fixture.check(bool(configured), configured ? "configure matching profile"
                                                            : configured.error().what()))
                return;
            auto profile = parse_material_render_profile(**metadata, *configured);
            if (!fixture.check(bool(profile),
                               profile ? "parse matching profile" : profile.error().what()))
                return;
            TileDrawer::MaterialPieceResultList pieces;
            auto result =
                TileDrawer::determine_matching_pieces(pieces, {}, **materials, *profile, renderData,
                                                      {7, 3}, test.layer, test.isMod);
            if (test.expected)
                fixture.check(result == *test.expected && pieces.empty(),
                              result ? test.description : result.error().what());
            else
                fixture.check(!result && result.error().is<JsonException>() &&
                                  result.error().what().contains("asterboundRuntimeMatchMissing") &&
                                  pieces.empty(),
                              test.description);
        }
    });

const GameTestRegistration TILE_MATCH_ORDER(
    "TileDrawerTest", "EmitsParentBeforeChildrenAndHaltsTheCorrectSiblingList",
    [](GameTest& fixture) {
        auto materials = fixture.root().content().get<MaterialDatabase>();
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        if (!fixture.check(bool(materials),
                           materials ? "load material catalog" : materials.error().what()) ||
            !fixture.check(bool(metadata),
                           metadata ? "load image metadata" : metadata.error().what()))
            return;
        auto spec = Json::parse_json(R"json({
    "representativePiece":"sample", "texture":"/tiles/blockdamage.png",
    "pieces":{"sample":{"textureSize":[1,1], "texturePosition":[0,0]}},
    "rules":{},
    "matches":[
      ["children",[
        {"requiredLayer":"foreground", "pieces":[["sample",[2,0]]], "occlude":false,
          "subMatches":[{"pieces":[["sample",[3,0]]]}]}
      ]],
      ["main",[
        {"requiredLayer":"background", "pieces":[["sample",[-1,0]]], "occlude":true},
        {"pieces":[["sample",[1,0]]], "occlude":true, "subMatches":"children", "haltOnSubMatch":true},
        {"pieces":[["sample",[4,0]]], "occlude":false, "haltOnMatch":true,
          "subMatches":[{"pieces":[["sample",[5,0]]], "occlude":true}]},
        {"pieces":[["sample",[6,0]]], "occlude":false}
      ]]
    ]
  })json");
        if (!fixture.check(bool(spec), spec ? "read ordered matching spec" : spec.error().what()))
            return;
        auto profile = parse_material_render_profile(**metadata, *spec);
        if (!fixture.check(bool(profile),
                           profile ? "parse ordered matching profile" : profile.error().what()))
            return;

        WorldRenderData renderData;
        renderData.geometry = WorldGeometry(Vec2U{8, 8});
        auto positionsEqual = [](TileDrawer::MaterialPieceResultList const& pieces,
                                 std::initializer_list<Vec2F> expected) {
            return std::ranges::equal(pieces, expected, {},
                                      [](TileDrawer::MaterialPieceResultList::value_type const&
                                             placement) { return placement.second; });
        };
        for (auto layer : {TileLayer::Foreground, TileLayer::Background}) {
            TileDrawer::MaterialPieceResultList pieces;
            bool occlude = false;
            auto result =
                TileDrawer::determine_matching_pieces(pieces, std::ref(occlude), **materials,
                                                      *profile, renderData, {0, 0}, layer, false);
            if (!fixture.check(result == true,
                               result ? "match ordered profile" : result.error().what()))
                continue;
            if (layer == TileLayer::Foreground) {
                fixture.check(positionsEqual(pieces, {{1, 0}, {2, 0}, {3, 0}}) && !occlude,
                              "emit children after parent, apply child occlusion and halt on a "
                              "successful submatch");
            } else {
                fixture.check(positionsEqual(pieces, {{-1, 0}, {1, 0}, {4, 0}, {5, 0}}) && occlude,
                              "ignore mismatched layers, continue after a failed submatch, and "
                              "enter children before the parent halt");
            }
        }
    });

const GameTestRegistration TILE_DAMAGE_UNION(
    "TileDamageTest", "WeightedUnionDistinguishesMissingAndZero", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto left =
            TileDamageParameters::create(**assets, JsonObject{{"totalHealth", 4},
                                                              {"damageRecovery", 1},
                                                              {"harvestLevel", 6},
                                                              {"maximumEffectTime", 1},
                                                              {"damageFactors",
                                                               JsonObject{{"blockish", 2},
                                                                          {"explosive", 1.5},
                                                                          {"beamish", 3},
                                                                          {"protected", 0}}}});
        auto right =
            TileDamageParameters::create(**assets,
                                         JsonObject{{"totalHealth", 12},
                                                    {"damageRecovery", 2},
                                                    {"harvestLevel", 3},
                                                    {"maximumEffectTime", 2},
                                                    {"damageFactors", JsonObject{{"blockish", 6},
                                                                                 {"fire", 3},
                                                                                 {"beamish", 0}}}});
        ASSERT_TRUE(left);
        ASSERT_TRUE(right);
        Json const expected = JsonObject{{"totalHealth", 16},
                                         {"damageRecovery", 3},
                                         {"requiredHarvestLevel", 6},
                                         {"maximumEffectTime", 2},
                                         {"damageFactors", JsonObject{{"blockish", 4},
                                                                      {"explosive", 1.5},
                                                                      {"beamish", 0},
                                                                      {"protected", 0},
                                                                      {"fire", 3}}}};
        for (bool reverse : {false, true}) {
            auto merged = reverse ? right->sum(*left) : left->sum(*right);
            ASSERT_TRUE(merged);
            auto json = merged->to_json();
            ASSERT_TRUE(json);
            EXPECT_EQ(*json, expected);
            EXPECT_FLOAT_EQ(merged->damage_fraction({TileDamageType::Blockish, 1}), .25f);
            EXPECT_FLOAT_EQ(merged->damage_fraction({TileDamageType::Plantish, 10}), 0);
        }
    });

const GameTestRegistration
    TILE_DAMAGE_HEALTH("TileDamageTest", "ZeroHealthAndExplicitImmunity", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        Json config = JsonObject{{"damageRecovery", 1},
                                 {"damageFactors",
                                  JsonObject{{"fire", 2}, {"blockish", 0}, {"protected", 2}}}};
        auto zero = TileDamageParameters::create(**assets, config, 0);
        ASSERT_TRUE(zero);
        TileDamageStatus tile;
        auto entity = EntityTileDamageStatus::create();
        ASSERT_TRUE(entity);
        (*entity)->reset();
        for (TileDamage damage : {TileDamage{TileDamageType::Blockish, 10},
                                  {TileDamageType::Fire, 0},
                                  {TileDamageType::Plantish, 10}}) {
            tile.damage(*zero, {}, damage);
            (*entity)->damage(*zero, damage);
            EXPECT_EQ(tile.damage_percentage(), 0);
            EXPECT_EQ((*entity)->damage_percentage(), 0);
        }
        TileDamage hit(TileDamageType::Protected, 1);
        tile.damage(*zero, {}, hit);
        (*entity)->damage(*zero, hit);
        EXPECT_EQ(tile.damage_percentage(), 1);
        EXPECT_EQ((*entity)->damage_percentage(), 1);
        tile.recover(*zero, 0);
        (*entity)->recover(*zero, 0);
        EXPECT_EQ(tile.damage_percentage(), 1);
        EXPECT_EQ((*entity)->damage_percentage(), 1);
        tile.recover(*zero, 1);
        (*entity)->recover(*zero, 1);
        EXPECT_TRUE(tile.healthy());
        EXPECT_TRUE((*entity)->healthy());
        auto combined = zero->sum(*zero);
        ASSERT_TRUE(combined);
        hit.type = TileDamageType::Fire;
        tile.damage(*combined, {}, hit);
        (*entity)->damage(*combined, hit);
        EXPECT_TRUE(tile.dead());
        EXPECT_TRUE((*entity)->dead());

        auto positive =
            TileDamageParameters::create(**assets,
                                         JsonObject{{"damageRecovery", 0},
                                                    {"totalHealth", 4},
                                                    {"damageFactors",
                                                     JsonObject{{"fire", 4}, {"blockish", 4}}}});
        ASSERT_TRUE(positive);
        for (bool reverse : {false, true}) {
            auto mixed = reverse ? zero->sum(*positive) : positive->sum(*zero);
            ASSERT_TRUE(mixed);
            EXPECT_EQ(mixed->damage_fraction(hit), 1);
            EXPECT_EQ(mixed->damage_fraction({TileDamageType::Blockish, 1}), 0);
        }
        EXPECT_FALSE(TileDamageParameters::create(**assets, config, -1));
        auto maximum =
            TileDamageParameters::create(**assets, config, std::numeric_limits<float>::max());
        ASSERT_TRUE(maximum);
        EXPECT_FALSE(maximum->sum(*maximum));
    });

const GameTestRegistration TILE_DAMAGE_FORMATS(
    "TileDamageTest", "HarvestConfigPersistedJsonAndLegacyWire", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        Json config = JsonObject{{"damageRecovery", 1},
                                 {"totalHealth", 4},
                                 {"damageFactors", JsonObject{{"fire", 2}}},
                                 {"harvestLevel", 7},
                                 {"requiredHarvestLevel", 3}};
        auto fromConfig = TileDamageParameters::create(**assets, config);
        ASSERT_TRUE(fromConfig);
        EXPECT_EQ(fromConfig->required_harvest_level(), 7u);
        auto persisted = fromConfig->to_json();
        ASSERT_TRUE(persisted);
        EXPECT_EQ(*persisted, (JsonObject{{"damageRecovery", 1},
                                          {"totalHealth", 4},
                                          {"damageFactors", JsonObject{{"fire", 2}}},
                                          {"requiredHarvestLevel", 7},
                                          {"maximumEffectTime", 1.5}}));
        auto restored = TileDamageParameters::create(**assets, *persisted);
        ASSERT_TRUE(restored);
        EXPECT_EQ(restored->required_harvest_level(), 7u);
        auto overridden = TileDamageParameters::create(**assets, *persisted, {}, 0u);
        ASSERT_TRUE(overridden);
        EXPECT_EQ(overridden->required_harvest_level(), 0u);

        // Map count, enum byte, factor, recovery, unsigned harvest level, effect time, total health.
        constexpr std::array<char, 22> BYTES{1, 5, 0x40, 0,      0, 0, 0x3f, '\x80', 0, 0, 0, 0,
                                             0, 7, 0x3f, '\xc0', 0, 0, 0x40, '\x80', 0, 0};
        DataStreamBuffer encoded;
        ASSERT_TRUE(encoded.write(*restored));
        EXPECT_TRUE(std::ranges::equal(encoded.span(), BYTES));
        DataStreamExternalBuffer stream(BYTES);
        TileDamageParameters decoded;
        ASSERT_TRUE(stream.read(decoded));
        EXPECT_EQ(stream.remaining(), 0u);
        auto decodedJson = decoded.to_json();
        ASSERT_TRUE(decodedJson);
        EXPECT_EQ(*decodedJson, *persisted);
    });

TEST(TileDamageWire, LegacyFactorBytesKeepUnknownKeysAndFirstDuplicate) {
    // The old ordered map accepted all uint8 keys, not only the seven named types.
    auto wire = [](std::span<std::uint8_t const> keys, bool duplicate) {
        DataStreamBuffer buffer;
        EXPECT_TRUE(buffer.write_vlq_u(keys.size() + duplicate));
        for (auto key : keys) {
            EXPECT_TRUE(buffer.write(key));
            EXPECT_TRUE(buffer.write(float(key)));
        }
        if (duplicate) {
            EXPECT_TRUE(buffer.write(std::uint8_t{245}));
            EXPECT_TRUE(buffer.write(0.0f));
        }
        EXPECT_TRUE(buffer.write(1.0f));
        EXPECT_TRUE(buffer.write(3u));
        EXPECT_TRUE(buffer.write(2.0f));
        EXPECT_TRUE(buffer.write(5.0f));
        return buffer;
    };
    constexpr std::array<std::uint8_t, 8> UNORDERED{245, 6, 4, 0, 3, 5, 1, 2};
    constexpr std::array<std::uint8_t, 8> ORDERED{0, 1, 2, 3, 4, 5, 6, 245};
    auto input = wire(UNORDERED, true);
    DataStreamExternalBuffer reader(input.span());
    TileDamageParameters parameters;
    ASSERT_TRUE(reader.read(parameters));
    EXPECT_EQ(reader.remaining(), 0u);
    EXPECT_EQ(parameters.damage_fraction({static_cast<TileDamageType>(245), 1}), 49.0f);
    EXPECT_FALSE(parameters.to_json());  // No name for the unknown type.
    DataStreamBuffer output;
    ASSERT_TRUE(output.write(parameters));
    auto expected = wire(ORDERED, false);
    EXPECT_TRUE(std::ranges::equal(output.span(), expected.span()));
}

TEST(TileDrawerTraversal, ClipsRowsAndVisitsRepeatedWrappedColumnsInWorldOrder) {
    WorldRenderData renderData;
    renderData.geometry = WorldGeometry(8, 16);
    renderData.tileMinPosition = {6, 10};
    ASSERT_TRUE(renderData.tiles.set_size({3, 2}, TileDrawer::DEFAULT_RENDER_TILE));
    for (unsigned x = 0; x < 3; ++x)
        for (unsigned y = 0; y < 2; ++y)
            renderData.tiles(x, y).foreground = static_cast<MaterialId>(1 + 2 * x + y);

    List<std::pair<Vec2I, MaterialId>> samples;
    auto result = TileDrawer::for_each_render_tile(renderData, RectI{{-4, 8}, {10, 14}},
                                                   [&](Vec2I pos, RenderTile const& tile)
                                                       -> std::expected<void, StarException> {
                                                       samples.emplace_back(pos, tile.foreground);
                                                       return {};
                                                   });
    ASSERT_TRUE(result);
    List<std::pair<Vec2I, MaterialId>> const expected{{{-2, 10}, 1}, {{-2, 11}, 2}, {{-1, 10}, 3},
                                                      {{-1, 11}, 4}, {{0, 10}, 5},  {{0, 11}, 6},
                                                      {{6, 10}, 1},  {{6, 11}, 2},  {{7, 10}, 3},
                                                      {{7, 11}, 4},  {{8, 10}, 5},  {{8, 11}, 6}};
    EXPECT_EQ(samples, expected);
}

TEST(TileDrawerTraversal, ClipsEuclideanIntegerExtremesAndStopsOnCallbackError) {
    constexpr int LOW = std::numeric_limits<int>::min();
    constexpr int HIGH = std::numeric_limits<int>::max();
    WorldRenderData renderData;
    renderData.tileMinPosition = {HIGH - 1, HIGH - 2};
    ASSERT_TRUE(renderData.tiles.set_size({1, 2}, TileDrawer::DEFAULT_RENDER_TILE));

    List<Vec2I> positions;
    auto result = TileDrawer::for_each_render_tile(renderData, RectI{{LOW, LOW}, {HIGH, HIGH}},
                                                   [&](Vec2I pos, RenderTile const&)
                                                       -> std::expected<void, StarException> {
                                                       positions.push_back(pos);
                                                       return std::unexpected(
                                                           StarException("tile traversal stopped"));
                                                   });
    ASSERT_FALSE(result);
    EXPECT_EQ(positions, (List<Vec2I>{{HIGH - 1, HIGH - 2}}));
}

TEST(TileAreaBrush, SortsAcrossTheSigned32BitDistanceBoundary) {
    List<Vec2I> const expected{{46340, 0}, {46340, 1}, {46341, 0}, {46341, 1}};
    EXPECT_EQ(tile_area_brush(2.0f, {46341.0f, 1.0f}, true), expected);
}

TEST(TileAreaBrush, SortsIntegerExtremesAndBreaksDistanceTiesLexicographically) {
    constexpr int LOW = std::numeric_limits<int>::min();
    constexpr int HIGH = std::numeric_limits<int>::max();
    List<Vec2I> const low{{LOW + 1, LOW + 1}, {LOW, LOW + 1}, {LOW + 1, LOW}, {LOW, LOW}};
    List<Vec2I> const high{{HIGH - 1, HIGH - 1}, {HIGH - 1, HIGH}, {HIGH, HIGH - 1}, {HIGH, HIGH}};
    List<Vec2I> brush;
    fill_square_tile_area_brush(brush, 2.0f, {LOW, LOW});
    EXPECT_EQ(brush, low);
    fill_square_tile_area_brush(brush, 2.0f, {HIGH - 1, HIGH - 1});
    EXPECT_EQ(brush, high);
}

TEST(TileAreaBrush, PreservesFractionalCircleMaskAtNegativeCoordinates) {
    List<Vec2I> const expected{{0, 0},  {-1, 0}, {0, 1},  {-1, 1},
                               {-2, 0}, {-2, 1}, {-1, 2}, {-2, 2}};
    EXPECT_EQ(tile_area_brush(1.75f, {-0.25f, 1.0f}, false), expected);
}

TEST(CollisionGenerator, RejectsUnrepresentableHaloBeforeReadingAnyTile) {
    constexpr int LOW = std::numeric_limits<int>::min();
    constexpr int HIGH = std::numeric_limits<int>::max();
    CollisionGenerator generator;
    unsigned reads = 0;
    generator.init([&](int, int) {
        ++reads;
        return CollisionKind::None;
    });

    for (auto const& region :
         {RectI({LOW + 1, 0}, {LOW + 2, 1}), RectI({0, HIGH - 2}, {1, HIGH - 1}),
          RectI({LOW + 2, 0}, {0, 1}), RectI({0, -2}, {1, HIGH - 2})})
        EXPECT_FALSE(generator.get_blocks(region));
    EXPECT_EQ(reads, 0u);

    auto blocks = generator.get_blocks(RectI({LOW + 2, HIGH - 3}, {LOW + 3, HIGH - 2}));
    ASSERT_TRUE(blocks);
    EXPECT_TRUE(blocks->empty());
    EXPECT_EQ(reads, 25u);
}

TEST(CollisionGenerator, AllPlatformNeighborhoodsPreserveDirectedSegmentsAndCapacity) {
    // Legacy directed segment sequences. Bits name the eight neighbors in
    // row-major order from bottom left, skipping the platform at the center.
    // x = rising then falling, R/F = slope followed by its upward extension.
    static constexpr std::string_view SEQUENCES = "-r--ff------ffff-r-r-r-r--------"
                                                  "ffffffff----ffff-r-r-r-r--------"
                                                  "-r--ff------ff---r---r----------"
                                                  "-f--FF------ff---r---r----------"
                                                  "rrrrrrrr----ffff-r-r-r-r--------"
                                                  "-r-rfxfx----ffff-r-r-r-r--------"
                                                  "-R--rR------ff---r---r----------"
                                                  "-R--Fx-x----ff---r---r----------";
    static_assert(SEQUENCES.size() == 256);
    static_assert(CollisionGenerator::MAXIMUM_COLLISIONS_PER_SPACE == 3);
    // The negative x also checks that segment origins are not normalized.
    Vec2I const space(-7, 11);
    unsigned mask = 0;
    CollisionGenerator generator;
    generator.init([&](int x, int y) {
        int dx = x - space[0], dy = y - space[1];
        if (dx < -1 || dx > 1 || dy < -1 || dy > 1)
            return CollisionKind::None;
        int index = (dy + 1) * 3 + dx + 1;
        if (index == 4)
            return CollisionKind::Platform;
        return mask & (1u << (index < 4 ? index : index - 1)) ? CollisionKind::Platform
                                                              : CollisionKind::Block;
    });
    std::size_t largest = 0;
    for (; mask < SEQUENCES.size(); ++mask) {
        SCOPED_TRACE(mask);
        auto blocks = generator.get_blocks(RectI::with_size(space, {1, 1}));
        ASSERT_TRUE(blocks);
        largest = std::max(largest, blocks->size());
        ASSERT_LE(blocks->size(), CollisionGenerator::MAXIMUM_COLLISIONS_PER_SPACE);
        // A non-platform at the upper-left, upper-right or lower-right marching
        // corner contributes exactly one solid polygon, before any segments.
        constexpr unsigned SURROUNDING_CORNERS = (1u << 6) | (1u << 7) | (1u << 4);
        bool hasSolid = (mask & SURROUNDING_CORNERS) != SURROUNDING_CORNERS;
        char sequence = SEQUENCES[mask];
        bool hasSecond = sequence == 'x' || sequence == 'R' || sequence == 'F';
        ASSERT_EQ(blocks->size(), std::size_t(hasSolid + 1 + hasSecond));
        if (hasSolid)
            EXPECT_EQ((*blocks)[0].kind, CollisionKind::Block);
        for (auto const& block : *blocks) {
            EXPECT_EQ(block.space, space);
            EXPECT_EQ(block.polyBounds, block.poly.bounding_box());
        }
        auto checkSegment = [&](std::size_t index, Vec2F start, Vec2F end) {
            auto const& block = (*blocks)[index];
            EXPECT_EQ(block.kind, CollisionKind::Platform);
            ASSERT_EQ(block.poly.sides(), 2u);
            EXPECT_EQ(block.poly.vertices()[0], Vec2F(space) + start);
            EXPECT_EQ(block.poly.vertices()[1], Vec2F(space) + end);
        };
        if (sequence == '-')
            checkSegment(hasSolid, {0, 1}, {1, 1});
        else if (sequence == 'f' || sequence == 'F')
            checkSegment(hasSolid, {1, 0}, {0, 1});
        else
            checkSegment(hasSolid, {0, 0}, {1, 1});
        if (sequence == 'x')
            checkSegment(hasSolid + 1, {1, 0}, {0, 1});
        else if (sequence == 'R')
            checkSegment(hasSolid + 1, {1, 1}, {2, 2});
        else if (sequence == 'F')
            checkSegment(hasSolid + 1, {0, 1}, {-1, 2});
    }
    EXPECT_EQ(largest, CollisionGenerator::MAXIMUM_COLLISIONS_PER_SPACE);
}

TEST(CollisionGenerator, MarchingMasksAndSpecialCornersPreserveOrderedShapes) {
    // Each digit is a half-tile vertex, clockwise from the bottom-left
    // corner; 8 is the center. A space separates the two hollow-corner parts.
    static constexpr std::array<std::string_view, 20> SEQUENCES =
        {"",      "123",  "345",  "1245",   "756",       "123567",   "7346",
         "12467", "017",  "0237", "013457", "02457",     "0156",     "02356",
         "01346", "0246", "5678", "0187",   "0238 0856", "0186 6834"};
    static constexpr std::array<unsigned, 4> SPECIAL_MASKS = {4, 8, 13, 14};
    std::array<Vec2I, 4> const corners = {Vec2I(0, 1), Vec2I(1, 1), Vec2I(1, 0), Vec2I(0, 0)};
    std::array<CollisionKind, 4> const kinds = {CollisionKind::Slippery, CollisionKind::Dynamic,
                                                CollisionKind::Block, CollisionKind::Dynamic};
    std::array<Vec2F, 9> const offsets = {Vec2F(.5f, .5f),  Vec2F(.5f, 1),     Vec2F(.5f, 1.5f),
                                          Vec2F(1, 1.5f),   Vec2F(1.5f, 1.5f), Vec2F(1.5f, 1),
                                          Vec2F(1.5f, .5f), Vec2F(1, .5f),     Vec2F(1, 1)};
    Vec2I const space(5, -7);
    for (unsigned shape = 0; shape < SEQUENCES.size(); ++shape) {
        SCOPED_TRACE(shape);
        unsigned mask = shape < 16 ? shape : SPECIAL_MASKS[shape - 16];
        CollisionKind expectedKind = CollisionKind::None;
        for (unsigned i = 0; i < corners.size(); ++i)
            if (mask & (1u << i))
                expectedKind = std::max(expectedKind, kinds[i]);
        CollisionGenerator generator;
        generator.init([&](int x, int y) {
            auto delta = Vec2I(x, y) - space;
            for (unsigned i = 0; i < corners.size(); ++i)
                if (delta == corners[i])
                    return (mask & (1u << i)) ? kinds[i] : CollisionKind::None;
            if ((shape == 16 && delta == Vec2I(2, 0)) || (shape == 17 && delta == Vec2I(-1, 0)) ||
                (shape == 18 && (delta == Vec2I(0, 2) || delta == Vec2I(2, 0))) ||
                (shape == 19 && (delta == Vec2I(1, 2) || delta == Vec2I(-1, 0))))
                return CollisionKind::Block;
            return CollisionKind::None;
        });
        auto blocks = generator.get_blocks(RectI::with_size(space, {1, 1}));
        ASSERT_TRUE(blocks);
        ASSERT_EQ(blocks->size(), shape == 0 ? 0u : shape >= 18 ? 2u : 1u);
        auto sequence = SEQUENCES[shape];
        for (auto const& block : *blocks) {
            EXPECT_EQ(block.space, space);
            EXPECT_EQ(block.kind, expectedKind);
            EXPECT_EQ(block.polyBounds, block.poly.bounding_box());
            auto end = sequence.find(' ');
            auto vertices = sequence.substr(0, end);
            ASSERT_EQ(block.poly.sides(), vertices.size());
            for (std::size_t i = 0; i < vertices.size(); ++i)
                EXPECT_EQ(block.poly.vertices()[i], Vec2F(space) + offsets[vertices[i] - '0']);
            sequence.remove_prefix(vertices.size() + (end != sequence.npos));
        }
        EXPECT_TRUE(sequence.empty());
    }
}

CollisionKind deterministic_collision_kind(int x, int y) {
    std::uint32_t hash = static_cast<std::uint32_t>(x) * 0x9e3779b1u +
                         static_cast<std::uint32_t>(y) * 0x85ebca6bu + 0x27d4eb2fu;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;
    auto const roll = hash % 16;
    if (roll < 7)
        return CollisionKind::None;
    if (roll < 10)
        return CollisionKind::Platform;
    if (roll < 13)
        return CollisionKind::Dynamic;
    if (roll < 14)
        return CollisionKind::Slippery;
    return CollisionKind::Block;
}

void expect_same_collision_blocks(List<CollisionBlock> const& actual,
                                  List<CollisionBlock> const& expected) {
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        SCOPED_TRACE(i);
        EXPECT_EQ(actual[i].kind, expected[i].kind);
        EXPECT_EQ(actual[i].space, expected[i].space);
        EXPECT_EQ(actual[i].polyBounds, expected[i].polyBounds);
        EXPECT_EQ(actual[i].poly, expected[i].poly);
    }
}

void expect_same_collision_blocks_by_space(List<CollisionBlock> const& observed,
                                           List<CollisionBlock> const& expected) {
    Map<Vec2I, List<CollisionBlock>> observedBySpace;
    for (auto const& block : observed)
        observedBySpace[block.space].push_back(block);
    Map<Vec2I, List<CollisionBlock>> expectedBySpace;
    for (auto const& block : expected)
        expectedBySpace[block.space].push_back(block);
    EXPECT_EQ(observedBySpace.size(), expectedBySpace.size());
    for (auto const& [space, blocks] : expectedBySpace) {
        SCOPED_TRACE(space[0]);
        SCOPED_TRACE(space[1]);
        auto const found = observedBySpace.find(space);
        ASSERT_NE(found, observedBySpace.end());
        expect_same_collision_blocks(found->second, blocks);
    }
}

TEST(CollisionGenerator, ParallelOutputMatchesSerialAndGathersOnlyOnOwner) {
    auto const owner = std::this_thread::get_id();
    ExecutionRuntime runtime("collision parity", 4);
    SimulationBatches batches(runtime);

    auto makeAccessor = [&](std::atomic<std::size_t>& ownerReads,
                            std::atomic<std::size_t>& offOwnerReads) {
        return [&, owner](int x, int y) -> std::expected<CollisionKind, StarException> {
            if (std::this_thread::get_id() == owner)
                ++ownerReads;
            else
                ++offOwnerReads;
            return deterministic_collision_kind(x, y);
        };
    };
    std::atomic<std::size_t> serialOwnerReads{0};
    std::atomic<std::size_t> serialOffOwnerReads{0};
    std::atomic<std::size_t> parallelOwnerReads{0};
    std::atomic<std::size_t> parallelOffOwnerReads{0};
    CollisionGenerator serial;
    serial.init(makeAccessor(serialOwnerReads, serialOffOwnerReads));
    CollisionGenerator parallel;
    parallel.init(makeAccessor(parallelOwnerReads, parallelOffOwnerReads), batches);

    std::array<RectI, 4> const regions = {
        RectI::with_size({-7, 11}, {32, 32}),
        RectI::with_size({0, 0}, {64, 32}),
        RectI::with_size({-1, -1}, {3, 3}),
        RectI::with_size({5, -3}, {33, 17}),
    };
    for (std::size_t index = 0; index < regions.size(); ++index) {
        SCOPED_TRACE(index);
        auto const& region = regions[index];
        auto const reads = static_cast<std::size_t>(region.width() + 4) *
                           static_cast<std::size_t>(region.height() + 4);
        serialOwnerReads = 0;
        serialOffOwnerReads = 0;
        parallelOwnerReads = 0;
        parallelOffOwnerReads = 0;

        auto serialBlocks = serial.get_blocks(region);
        ASSERT_TRUE(serialBlocks) << serialBlocks.error().what();
        EXPECT_EQ(serialOwnerReads.load(), reads);
        EXPECT_EQ(serialOffOwnerReads.load(), 0u);

        auto parallelBlocks = parallel.get_blocks(region);
        ASSERT_TRUE(parallelBlocks) << parallelBlocks.error().what();
        EXPECT_EQ(parallelOwnerReads.load(), reads);
        EXPECT_EQ(parallelOffOwnerReads.load(), 0u);
        expect_same_collision_blocks(*parallelBlocks, *serialBlocks);

        auto repeated = parallel.get_blocks(region);
        ASSERT_TRUE(repeated) << repeated.error().what();
        expect_same_collision_blocks(*repeated, *serialBlocks);
        EXPECT_EQ(parallelOffOwnerReads.load(), 0u);
    }
    ASSERT_TRUE(runtime.finish());
}

using VisitGrid = SectorArray2D<int, 2>;

template <typename Grid, typename Function>
concept visits_columns = requires(Grid& grid, Function&& function) {
    grid.eval_columns(0, 0, 1, 1, std::forward<Function>(function));
};

using WriteColumn =
    decltype([](std::size_t, std::size_t, std::optional<std::span<int>>,
                std::size_t) -> std::expected<bool, StarException> { return true; });
static_assert(visits_columns<VisitGrid, WriteColumn> &&
              !visits_columns<VisitGrid const, WriteColumn>);
static_assert(!visits_columns<VisitGrid, decltype([](auto...) { return true; })>);

struct ReadColumns {
    ReadColumns() = default;
    ReadColumns(ReadColumns const&) = delete;
    std::vector<std::array<int, 3>> visits;

    std::expected<bool, StarException> operator()(std::size_t x, std::size_t y,
                                                  std::optional<std::span<int const>> column,
                                                  std::size_t count) & {
        visits.push_back({int(x), int(y), column ? int(count) : -int(count)});
        if (column) {
            EXPECT_EQ(column->size(), count);
            for (std::size_t i = 0; i < column->size(); ++i)
                EXPECT_EQ((*column)[i], int(x * 10 + y + i));
        }
        return true;
    }
};

static_assert(world_impl::collision_tile_source<ClientTileSectorArray>);
static_assert(world_impl::collision_tile_source<ServerTileSectorArray>);
static_assert(!world_impl::collision_tile_source<TileSectorArray<int, 2>>);

const GameTestRegistration
    WRAPPED_LINE_COLLISIONS("TileSectorArrayTest", "WrappedLineCollisions", [](GameTest&) {
        WorldGeometry geometry(16, 16);
        ClientTileSectorArray tiles(geometry.size());
        tiles.load_default_sector({0, 0});
        CollisionSet const solids{CollisionKind::Block};
        for (Vec2I position : {Vec2I(0, 4), Vec2I(1, 4), Vec2I(6, 6), Vec2I(5, 6), Vec2I(4, 6),
                               Vec2I(3, 6), Vec2I(5, 7)}) {
            auto tile = tiles.modify_tile(position);
            ASSERT_TRUE(tile);
            tile->get().collision = CollisionKind::Block;
        }

        // Tile lookup wraps at the seam; the returned grid coordinates stay in traversal space.
        Vec2F begin(14.5f, 4.5f), end(2.5f, 4.5f);
        auto hits =
            world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 8, true);
        ASSERT_TRUE(hits);
        EXPECT_EQ(*hits, (List<Vec2I>{{16, 4}, {17, 4}}));
        auto forward = world_impl::line_tile_collision_point(geometry, tiles, begin, end, solids);
        ASSERT_TRUE(forward && *forward);
        EXPECT_EQ((*forward)->second, Vec2I(1, 0));
        EXPECT_FLOAT_EQ((*forward)->first[0], 16.0f - 0.0001f);
        EXPECT_FLOAT_EQ((*forward)->first[1], 4.5f);
        auto reverse = world_impl::line_tile_collision_point(geometry, tiles, end, begin, solids);
        ASSERT_TRUE(reverse && *reverse);
        EXPECT_EQ((*reverse)->second, Vec2I(-1, 0));
        EXPECT_FLOAT_EQ((*reverse)->first[0], 2.0f + 0.0001f);
        EXPECT_FLOAT_EQ((*reverse)->first[1], 4.5f);

        // Only the floored endpoint collides, even though the segment approaches its corner from above.
        EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, {4.5f, 7.5f}, {5, 7}, solids),
                  true);
        EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, {4.5f, 7.5f}, {4.75f, 7.25f},
                                                  solids),
                  false);

        // Travelling left from x=6 only touches tile 6 at the starting boundary.
        // Filtering before limiting would incorrectly admit tile 3 as a replacement.
        begin = {6, 6.5f};
        end = {2.5f, 6.5f};
        auto candidates =
            world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 3, true);
        ASSERT_TRUE(candidates);
        EXPECT_EQ(*candidates, (List<Vec2I>{{6, 6}, {5, 6}, {4, 6}}));
        auto retained =
            world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 3, false);
        ASSERT_TRUE(retained);
        EXPECT_EQ(*retained, (List<Vec2I>{{5, 6}, {4, 6}}));
        auto glancingOnly =
            world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 1, false);
        ASSERT_TRUE(glancingOnly);
        EXPECT_TRUE(glancingOnly->empty());
        auto noCandidates =
            world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 0, false);
        ASSERT_TRUE(noCandidates);
        EXPECT_TRUE(noCandidates->empty());
    });

const GameTestRegistration
    NEAR_CORNER_LINE_COLLISIONS("TileSectorArrayTest", "NearCornerLineCollisions", [](GameTest&) {
        WorldGeometry geometry(16, 16);
        ClientTile air;
        air.collision = CollisionKind::None;
        ClientTileSectorArray tiles(geometry.size(), air);
        tiles.load_default_sector({0, 0});
        CollisionSet const solids{CollisionKind::Block};
        for (Vec2I position : {Vec2I(1, 0), Vec2I(14, 0)}) {
            auto tile = tiles.modify_tile(position);
            ASSERT_TRUE(tile);
            tile->get().collision = CollisionKind::Block;
        }

        // The exact diagonal misses both blocks. Shifting the start along X
        // visits the side cell first, even when float endpoint arithmetic
        // rounds away that shift. The leftward ray wraps the tile lookup.
        for (float direction : {1.0f, -1.0f}) {
            Vec2F const end(2 * direction, 2);
            EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, {0, 0}, end, solids), false);
            EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, {0x1p-60f * direction, 0},
                                                      end, solids),
                      true);
        }
    });

const GameTestRegistration
    INSPECTION_SIGHT_TILE_READS("InspectionSight", "StopsAtFirstNonTargetTile", [](GameTest&) {
        struct CountedTiles {
            ClientTileSectorArray const& source;
            mutable std::size_t reads = 0;

            ClientTile const& tile(Vec2I const& position) const {
                ++reads;
                return source.tile(position);
            }
        };

        WorldGeometry const geometry(128, 16);
        auto compare = [&](std::string_view name, int from, int to,
                           std::initializer_list<int> collidingXs, Set<Vec2I> const& targetSpaces,
                           bool blocked, std::size_t listReads, std::size_t earlyReads) {
            SCOPED_TRACE(name);
            ClientTile empty;
            empty.collision = CollisionKind::None;
            ClientTileSectorArray source(geometry.size(), empty);
            for (auto x : collidingXs) {
                Vec2I const position(x, 4);
                auto sector = source.sector_for(position);
                if (!source.is_sector_loaded(sector))
                    source.load_default_sector(sector);
                auto tile = source.modify_tile(position);
                ASSERT_TRUE(tile);
                tile->get().collision = CollisionKind::Block;
            }
            CountedTiles tiles{source};
            Vec2I const position(to, 4);
            auto begin = center_of_tile(Vec2I(from, 4));
            auto end = center_of_tile(position);
            auto collisions =
                world_impl::colliding_tiles_along_line(geometry, tiles, begin, end,
                                                       DEFAULT_COLLISION_SET,
                                                       std::numeric_limits<std::size_t>::max(),
                                                       true);
            ASSERT_TRUE(collisions) << collisions.error().what();
            auto legacyBlocked = std::ranges::any_of(*collisions, [&](Vec2I const& collision) {
                return collision != position && !targetSpaces.contains(collision);
            });
            EXPECT_EQ(legacyBlocked, blocked);
            EXPECT_EQ(tiles.reads, listReads);

            tiles.reads = 0;
            auto hit =
                world_impl::line_tile_collision_excluding(geometry, tiles, begin, end, position,
                                                          targetSpaces, DEFAULT_COLLISION_SET);
            EXPECT_EQ(hit, blocked);
            EXPECT_EQ(tiles.reads, earlyReads);
        };

        compare("near wall", 4, 44, {6, 40}, {}, true, 41, 3);
        compare("far wall", 4, 44, {40}, {}, true, 41, 37);
        compare("wall past target spaces", 4, 44, {6, 7, 9, 44}, {{6, 4}, {7, 4}}, true, 41, 6);
        compare("own spaces and endpoint only", 4, 44, {6, 7, 44}, {{6, 4}, {7, 4}}, false, 41, 41);
        compare("coincident endpoint", 4, 4, {4}, {}, false, 1, 1);
        // Lookup wraps, but the identity of an excluded cell is its traversal coordinate.
        compare("seam with canonical exclusion", 126, 5, {0, 2}, {{0, 4}}, true, 8, 3);
        compare("seam with unwrapped exclusion", 126, 5, {0, 2}, {{128, 4}}, true, 8, 5);
        compare("seam with unwrapped endpoint", 126, 133, {0, 5}, {{128, 4}}, false, 8, 8);
    });

const GameTestRegistration INSPECTION_SIGHT_CLIENT_STATE(
    "InspectionSight", "ClientSkipsTraversalUntilWorldStart", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto universe =
            UniverseClient::create(root, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID, **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto closeClient = make_scope_exit([&] { EXPECT_TRUE((*client)->close()); });

        Vec2F const begin(4.5f, 4.5f);
        Vec2F const invalidEnd(4.5f, 2147483648.0f);
        EXPECT_EQ((*client)->line_tile_collision_excluding(begin, invalidEnd, {4, 4}, {}), false);

        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto server = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto closeServer = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto accepted = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                              SpawnTargetPosition(Vec2F(31, 42)), true);
        ASSERT_TRUE(accepted && *accepted);
        auto removeClient = make_scope_exit(
            [&] { EXPECT_TRUE((*server)->remove_client(MIN_CLIENT_CONNECTION_ID)); });
        auto packets = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(packets) << packets.error().what();
        ASSERT_TRUE((*client)->handle_incoming_packets(*packets));

        auto legacy = (*client)->colliding_tiles_along_line(begin, invalidEnd);
        auto sight = (*client)->line_tile_collision_excluding(begin, invalidEnd, {4, 4}, {});
        ASSERT_FALSE(legacy);
        ASSERT_FALSE(sight);
        EXPECT_TRUE(sight.error().is<OutOfRangeException>());
        EXPECT_EQ(sight.error().what(), legacy.error().what());
    });

const GameTestRegistration
    SECTOR_TRAVERSAL("TileSectorArrayTest", "SectorTraversal", [](GameTest&) {
        VisitGrid grid(2, 2);
        grid.load_sector({0, 0}, std::make_unique<VisitGrid::Array>());
        grid.load_sector({1, 1}, std::make_unique<VisitGrid::Array>());
        std::vector<int> visited;
        auto filled = grid.eval(
            0, 1, 4, 3,
            [&](std::size_t x, std::size_t y, auto element) {
                int value = int(x * 10 + y);
                if (element)
                    element->get() = value;
                visited.push_back(element ? value : -value);
                return std::expected<bool, StarException>(true);
            },
            true);
        ASSERT_EQ(filled, true);
        EXPECT_EQ(visited, (std::vector<int>{1, 11, -2, -3, -12, -13, -21, -31, 22, 23, 32, 33}));

        auto const& reader = grid;
        ReadColumns columns;
        ASSERT_EQ(reader.eval_columns(1, 1, 3, 3, std::move(columns), true), true);
        EXPECT_EQ(columns.visits, (std::vector<std::array<int, 3>>{{1, 1, 1},
                                                                   {1, 2, -2},
                                                                   {2, 1, -1},
                                                                   {3, 1, -1},
                                                                   {2, 2, 2},
                                                                   {3, 2, 2}}));
        columns.visits.clear();
        constexpr auto LIMIT = std::numeric_limits<std::size_t>::max();
        EXPECT_EQ(reader.eval_columns(LIMIT, LIMIT, LIMIT, 0, columns, true), true);
        EXPECT_FALSE(reader.eval_columns(0, 1, 4, LIMIT, columns, true));
        EXPECT_TRUE(columns.visits.empty());

        ASSERT_EQ(grid.eval_columns(0, 1, 4, 3,
                                    [](std::size_t, std::size_t, auto column, std::size_t) {
                                        for (auto& value : *column)
                                            ++value;
                                        return std::expected<bool, StarException>(true);
                                    }),
                  true);

        visited.clear();
        auto stopped =
            reader.eval(0, 1, 4, 3,
                        [&](std::size_t, std::size_t,
                            std::optional<std::reference_wrapper<int const>> element)
                            -> std::expected<bool, StarException> {
                            if (!element)
                                return std::unexpected(StarException("Unexpected unloaded cell"));
                            visited.push_back(element->get());
                            return element->get() != 24;
                        });
        EXPECT_EQ(stopped, false);
        EXPECT_EQ(visited, (std::vector<int>{2, 12, 23, 24}));
    });

const GameTestRegistration
    SECTOR_PARALLEL_DRAIN("TileSectorArrayTest", "SectorParallelDrain", [](GameTest&) {
        VisitGrid const grid(4, 1);
        WorkerPool workers("sector-drain");
        ASSERT_TRUE(workers.start(2));
        ASSERT_EQ(grid.eval_columns_parallel(
                      workers, 0, 0, 1, 1,
                      [&](std::size_t, std::size_t, std::optional<std::span<int const>>,
                          std::size_t) -> std::expected<bool, StarException> {
                          return workers.is_worker_thread();
                      },
                      true),
                  true);

        auto nested =
            workers.add_producer<unsigned>([&]() -> std::expected<unsigned, StarException> {
                unsigned calls = 0;
                auto result = grid.eval_columns_parallel(
                    workers, 0, 0, 8, 1,
                    [&](std::size_t, std::size_t, std::optional<std::span<int const>>,
                        std::size_t) -> std::expected<bool, StarException> {
                        ++calls;
                        return false;
                    },
                    true);
                if (!result)
                    return std::unexpected(std::move(result.error()));
                return *result ? 0 : calls;
            });
        auto serialStop = nested.get();
        ASSERT_TRUE(serialStop);
        EXPECT_EQ(serialStop->get(), 1u);

        std::array<unsigned, 4> visits{};
        auto stopped = grid.eval_columns_parallel(
            workers, 0, 0, 8, 1,
            [&](std::size_t x, std::size_t, std::optional<std::span<int const>>,
                std::size_t) -> std::expected<bool, StarException> {
                ++visits[x / 2];
                return x != 0;
            },
            true);
        EXPECT_EQ(stopped, false);
        EXPECT_EQ(visits, (std::array<unsigned, 4>{1, 2, 2, 2}));

        // Two workers: strip 1 waits while strip 2 fails and strip 3 enters. The
        // earlier submitted error must win, and the final borrowed strip must drain.
        std::binary_semaphore lastEntered(0);
        std::latch releaseFirst(1);
        std::latch releaseLast(1);
        StarException firstError("first submitted error");
        auto run = std::async(std::launch::async, [&] {
            return grid.eval_columns_parallel(
                workers, 0, 0, 8, 1,
                [&](std::size_t x, std::size_t, std::optional<std::span<int const>>,
                    std::size_t) -> std::expected<bool, StarException> {
                    if (x == 0)
                        return false;
                    if (x == 2) {
                        releaseFirst.wait();
                        return std::unexpected(firstError);
                    }
                    if (x == 4)
                        return std::unexpected(StarException("later submitted error"));
                    if (x == 6) {
                        lastEntered.release();
                        releaseLast.wait();
                    }
                    return true;
                },
                true);
        });
        bool entered = lastEntered.try_acquire_for(std::chrono::seconds(5));
        EXPECT_TRUE(entered);
        releaseFirst.count_down();
        if (entered) {
            // The other worker can only process this sentinel after strip 1 exits.
            auto sentinel =
                workers.add_work([]() -> std::expected<void, StarException> { return {}; });
            EXPECT_EQ(sentinel.wait(5000), true);
            EXPECT_EQ(run.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
        }
        releaseLast.count_down();
        auto failed = run.get();
        ASSERT_TRUE(workers.finish());
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().what(), firstError.what());
    });

}  // namespace

const GameTestRegistration
    TILE_SECTOR_ARRAY_ALL("TileSectorArrayTest", "All", [](GameTest& fixture) {
        typedef TileSectorArray<int, 32> TileArray;
        TileArray tileSectorArray({100, 100}, -1);

        EXPECT_TRUE(tileSectorArray.sector_valid(TileArray::Sector(1, 1)));
        EXPECT_TRUE(tileSectorArray.sector_valid(TileArray::Sector(3, 3)));
        EXPECT_FALSE(tileSectorArray.sector_valid(TileArray::Sector(4, 4)));

        auto validSectors = tileSectorArray.valid_sectors_for(RectI(0, -32, 64, 32));
        ASSERT_TRUE(validSectors);
        EXPECT_EQ(*validSectors, List<TileArray::Sector>({{0, 0}, {1, 0}}));

        EXPECT_TRUE(TileArray::Sector(0, 0) == tileSectorArray.sector_for({0, 0}));
        EXPECT_TRUE(TileArray::Sector(3, 1) == tileSectorArray.sector_for({-1, 33}));
        EXPECT_TRUE(-1 == tileSectorArray.tile({-1, -1}));
        EXPECT_FALSE(tileSectorArray.modify_tile({-1, -1}));
        EXPECT_TRUE(RectI(32, 32, 64, 64) == tileSectorArray.sector_region({1, 1}));
        EXPECT_TRUE(TileArray::Sector(0, 3) == tileSectorArray.adjacent_sector({3, 3}, {1, 0}));
        EXPECT_EQ(tileSectorArray.adjacent_sector({0, 3}, {-1, 0}), TileArray::Sector(3, 3));
        EXPECT_EQ(tileSectorArray.adjacent_sector({0, 1}, {-5, 1}), TileArray::Sector(3, 2));
        EXPECT_FALSE(
            tileSectorArray.sector_valid(tileSectorArray.adjacent_sector({0, 0}, {0, -1})));
        EXPECT_FALSE(tileSectorArray.sector_valid(tileSectorArray.adjacent_sector({3, 3}, {0, 1})));
        EXPECT_FALSE(tileSectorArray.copy_sector({4, 0}));
        EXPECT_FALSE(std::as_const(tileSectorArray).sector_array({4, 0}));

        // These two disjoint tile windows both include sector 0. A list
        // preserves split order while a membership query counts that ID once.
        RectI const wrapped(6, 0, 105, 1);
        auto wrappedIds = tileSectorArray.valid_sectors_for(wrapped);
        ASSERT_TRUE(wrappedIds);
        EXPECT_EQ(*wrappedIds, List<TileArray::Sector>({{0, 0}, {1, 0}, {2, 0}, {3, 0}, {0, 0}}));
        Set<TileArray::Sector> monitored{{2, 1}};
        ASSERT_TRUE(tileSectorArray.append_valid_sectors(wrapped, monitored));
        EXPECT_EQ(monitored, Set<TileArray::Sector>({{2, 1}, {0, 0}, {1, 0}, {2, 0}, {3, 0}}));

        tileSectorArray.load_sector({0, 0}, std::make_unique<TileArray::Array>(1));
        tileSectorArray.load_sector({1, 0}, std::make_unique<TileArray::Array>(1));
        tileSectorArray.load_sector({2, 0}, std::make_unique<TileArray::Array>(1));
        tileSectorArray.load_sector({3, 0}, std::make_unique<TileArray::Array>(1));
        tileSectorArray.load_sector({0, 1}, std::make_unique<TileArray::Array>(2));
        tileSectorArray.load_sector({1, 1}, std::make_unique<TileArray::Array>(2));
        tileSectorArray.load_sector({2, 1}, std::make_unique<TileArray::Array>(2));
        tileSectorArray.load_sector({3, 1}, std::make_unique<TileArray::Array>(2));

        Set<Vec2I> found;
        ASSERT_TRUE(tileSectorArray.tile_each(RectI(-2, 0, 3, 1),
                                              [&found](Vec2I const& pos, int tile)
                                                  -> std::expected<void, StarException> {
                                                  found.add(pos);
                                                  EXPECT_TRUE(pos[0] >= -2 && pos[0] < 3);
                                                  EXPECT_TRUE(pos[1] == 0);
                                                  EXPECT_EQ(1, tile);
                                                  return {};
                                              }));
        EXPECT_TRUE(found.contains(Vec2I(0, 0)));
        EXPECT_TRUE(found.contains(Vec2I(-1, 0)));
        EXPECT_TRUE(found.contains(Vec2I(-2, 0)));
        EXPECT_TRUE(found.contains(Vec2I(1, 0)));

        ASSERT_TRUE(tileSectorArray.tile_each(RectI(-10, 0, -1, 1),
                                              [](Vec2I const& pos,
                                                 int tile) -> std::expected<void, StarException> {
                                                  EXPECT_TRUE(pos[0] >= -10 && pos[0] < -1);
                                                  EXPECT_EQ(1, tile);
                                                  return {};
                                              }));

        ASSERT_TRUE(tileSectorArray.tile_each(RectI(-10, -1, -1, 0),
                                              [](Vec2I const& pos,
                                                 int tile) -> std::expected<void, StarException> {
                                                  EXPECT_TRUE(pos[0] >= -10 && pos[0] < -1);
                                                  EXPECT_TRUE(pos[1] == -1);
                                                  EXPECT_EQ(-1, tile);
                                                  return {};
                                              }));

        found.clear();
        ASSERT_TRUE(tileSectorArray.tile_each(RectI(110, 101, 120, 102),
                                              [&found](Vec2I const& pos, int tile)
                                                  -> std::expected<void, StarException> {
                                                  found.add(pos);
                                                  EXPECT_TRUE(pos[0] >= 110 && pos[0] < 120);
                                                  EXPECT_TRUE(pos[1] == 101);
                                                  EXPECT_EQ(-1, tile);
                                                  return {};
                                              }));
        EXPECT_TRUE(found.contains(Vec2I(110, 101)));
        EXPECT_TRUE(found.contains(Vec2I(119, 101)));

        auto workers = fixture.root().kernel().execution().workers();
        ASSERT_TRUE(workers);
        auto res1 =
            tileSectorArray.tile_each_result(workers->get(), RectI(110, 110, 120, 120),
                                             [](Vec2I const& pos,
                                                int tile) -> std::expected<int, StarException> {
                                                 return (pos[0] >= 110 && pos[0] < 120 &&
                                                         pos[1] >= 110 && pos[1] < 120 &&
                                                         tile == -1)
                                                            ? 1
                                                            : 0;
                                             });
        ASSERT_TRUE(res1);
        MultiArray<int, 2> res1comp({10, 10}, 1);

        EXPECT_TRUE(res1->extents() == res1comp.extents());
        res1->for_each([](Array2S const&, int elem) { EXPECT_TRUE(elem == 1); });

        auto res2 =
            tileSectorArray.tile_each_result(workers->get(), RectI(32, 32, 64, 64),
                                             [](Vec2I const& pos,
                                                int tile) -> std::expected<int, StarException> {
                                                 return (pos[0] >= 32 && pos[0] < 64 &&
                                                         pos[1] >= 32 && pos[1] < 64 && tile == 2)
                                                            ? 1
                                                            : 0;
                                             });
        ASSERT_TRUE(res2);
        MultiArray<int, 2> res2comp({32, 32}, 1);

        EXPECT_TRUE(res2->extents() == res2comp.extents());
        res2->for_each([](Array2S const&, int elem) { EXPECT_TRUE(elem == 1); });

        auto res3 =
            tileSectorArray.tile_each_result(workers->get(), RectI(-10, -10, 1, 1),
                                             [](Vec2I const& pos,
                                                int tile) -> std::expected<int, StarException> {
                                                 if (pos[1] < 0)
                                                     return tile == -1;
                                                 else
                                                     return tile == 1;
                                             });
        ASSERT_TRUE(res3);
        MultiArray<int, 2> res3comp({11, 11}, 1);

        EXPECT_TRUE(res3->extents() == res3comp.extents());
        res3->for_each([](Array2S const&, int elem) { EXPECT_TRUE(elem == 1); });
    });

namespace {

template <typename Grid>
concept can_copy_sector = requires(Grid const& grid) { grid.copy_sector({0, 0}); };

template <typename Grid>
concept can_borrow_sector = requires(Grid&& grid) { std::forward<Grid>(grid).sector({0, 0}); };

template <typename Grid>
concept can_borrow_cell = requires(Grid&& grid) { std::forward<Grid>(grid).get(0, 0); };

template <typename Block>
concept can_index_sector = requires(Block&& block) { std::forward<Block>(block)(0, 0); };

struct AssignOnlyTile {
    int value = 0;
    AssignOnlyTile() = default;
    AssignOnlyTile(AssignOnlyTile const&) = delete;
    AssignOnlyTile& operator=(AssignOnlyTile const&) = default;
};

struct CopyOnlyTile {
    int value = 0;
    CopyOnlyTile() = default;
    CopyOnlyTile(CopyOnlyTile const&) = default;
    CopyOnlyTile& operator=(CopyOnlyTile const&) = delete;
};

using IntGrid = SectorArray2D<int, 2>;
using MoveGrid = SectorArray2D<std::unique_ptr<int>, 2>;
using AssignGrid = SectorArray2D<AssignOnlyTile, 2>;
using CopyGrid = SectorArray2D<CopyOnlyTile, 2>;

static_assert(valid_sector_size<1> && !valid_sector_size<0> &&
              !valid_sector_size<std::numeric_limits<std::size_t>::max()>);
static_assert(can_copy_sector<IntGrid> && can_copy_sector<CopyGrid> && !can_copy_sector<MoveGrid> &&
              !can_copy_sector<AssignGrid>);
static_assert(std::constructible_from<AssignGrid::Array, AssignOnlyTile const&> &&
              !std::constructible_from<CopyGrid::Array, CopyOnlyTile const&>);
static_assert(can_borrow_sector<IntGrid&> && can_borrow_sector<IntGrid const&> &&
              !can_borrow_sector<IntGrid> && !can_borrow_sector<IntGrid const>);
static_assert(can_borrow_cell<IntGrid&> && can_borrow_cell<IntGrid const&> &&
              !can_borrow_cell<IntGrid> && !can_borrow_cell<IntGrid const>);
static_assert(can_index_sector<IntGrid::Array&> && can_index_sector<IntGrid::Array const&> &&
              !can_index_sector<IntGrid::Array> && !can_index_sector<IntGrid::Array const>);
static_assert(std::same_as<decltype(std::declval<IntGrid const&>().sector({})),
                           std::optional<std::reference_wrapper<IntGrid::Array const>>>);
static_assert(std::same_as<decltype(std::declval<IntGrid const&>().get(0, 0)),
                           std::optional<std::reference_wrapper<int const>>>);

const GameTestRegistration SECTOR_RANGES("TileSectorArrayTest", "SectorRanges", [](GameTest&) {
    IntGrid grid(3, 2);
    EXPECT_EQ(grid.width(), 6u);
    EXPECT_EQ(grid.height(), 4u);
    auto clippedEdges = grid.sector_range(1, 1, 5, 2);
    ASSERT_TRUE(clippedEdges);
    EXPECT_EQ(clippedEdges->min, Vec2S(0, 0));
    EXPECT_EQ(clippedEdges->max, Vec2S(3, 2));
    auto exact = grid.sector_range(2, 0, 2, 2);
    ASSERT_TRUE(exact);
    EXPECT_EQ(exact->min, Vec2S(1, 0));
    EXPECT_EQ(exact->max, Vec2S(2, 1));

    constexpr auto LIMIT = std::numeric_limits<std::size_t>::max();
    for (auto empty : {grid.sector_range(1, 1, 0, 2), grid.sector_range(1, 1, 3, 0),
                       grid.sector_range(LIMIT, LIMIT, LIMIT, 0)}) {
        ASSERT_TRUE(empty);
        EXPECT_EQ(empty->min, empty->max);
    }
    for (auto invalid :
         {grid.sector_range(5, 3, 2, 1), grid.sector_range(0, 4, 1, 1),
          grid.sector_range(1, 1, LIMIT, 1), grid.sector_range(LIMIT, LIMIT, 2, 2)}) {
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<OutOfRangeException>());
    }
});

const GameTestRegistration
    SECTOR_OWNERSHIP("TileSectorArrayTest", "SectorOwnership", [](GameTest&) {
        IntGrid grid(3, 2);
        auto block = std::make_unique<IntGrid::Array>();
        EXPECT_EQ(block->elements, (std::array<int, 4>{}));
        (*block)(1, 0) = 7;
        EXPECT_EQ(block->elements, (std::array<int, 4>{0, 0, 7, 0}));
        grid.load_sector({1, 0}, std::move(block));
        auto copy = std::as_const(grid).copy_sector({1, 0});
        ASSERT_TRUE(copy);
        auto cell = grid.get(3, 0);
        ASSERT_TRUE(cell);
        cell->get() = 9;
        EXPECT_EQ((*copy)(1, 0), 7);
        EXPECT_FALSE(grid.get(6, 0));
        EXPECT_FALSE(grid.sector({3, 0}));
        EXPECT_FALSE(grid.is_sector_loaded({3, 0}));
        EXPECT_FALSE(grid.copy_sector({0, 0}));

        grid.load_sector({1, 0}, std::make_unique<IntGrid::Array>(13));
        EXPECT_EQ(grid.loaded_sector_count(), 1u);
        ASSERT_TRUE(grid.get(3, 0));
        EXPECT_EQ(grid.get(3, 0)->get(), 13);
        grid.load_sector({0, 1}, std::make_unique<IntGrid::Array>(21));
        auto snapshot = grid.loaded_sectors();
        ASSERT_EQ(snapshot.size(), 2u);
        EXPECT_EQ(std::ranges::count(snapshot, Vec2S(1, 0)), 1);
        EXPECT_EQ(std::ranges::count(snapshot, Vec2S(0, 1)), 1);
        for (auto const& id : snapshot) {
            ASSERT_TRUE(grid.is_sector_loaded(id));
            auto taken = grid.take_sector(id);
            ASSERT_TRUE(taken);
            EXPECT_EQ((*taken)(0, 0), id[0] ? 13 : 21);
            EXPECT_FALSE(grid.is_sector_loaded(id));
            EXPECT_FALSE(grid.take_sector(id));
        }
        EXPECT_EQ(grid.loaded_sector_count(), 0u);
        grid.load_sector({0, 0}, std::move(copy));
        grid.load_sector({0, 0}, {});
        EXPECT_FALSE(grid.is_sector_loaded({0, 0}));
        EXPECT_TRUE(grid.loaded_sectors().empty());
        grid.load_sector({0, 0}, std::make_unique<IntGrid::Array>());
        grid.discard_sector({0, 0});
        EXPECT_TRUE(grid.loaded_sectors().empty());
        grid.load_sector({1, 1}, std::make_unique<IntGrid::Array>());
        grid.init(2, 2);
        EXPECT_FALSE(grid.is_sector_loaded({1, 1}));
        EXPECT_TRUE(grid.loaded_sectors().empty());
    });

TEST(SectorArrayPages, PartialPagesSurviveMovesAndLastSectorRemoval) {
    IntGrid grid(19, 17);
    Vec2S const edge{18, 16}, sibling{17, 16}, far{18, 0};
    grid.load_sector(edge, std::make_unique<IntGrid::Array>(11));
    grid.load_sector(edge, std::make_unique<IntGrid::Array>(13));
    grid.load_sector(sibling, std::make_unique<IntGrid::Array>(17));
    grid.load_sector(far, std::make_unique<IntGrid::Array>(7));
    auto borrow = grid.get(37, 33);
    ASSERT_TRUE(borrow);
    IntGrid moved(std::move(grid));
    EXPECT_FALSE(grid.sector_valid(edge));
    IntGrid destination(1, 1);
    destination.load_sector({0, 0}, std::make_unique<IntGrid::Array>(23));
    destination = std::move(moved);
    EXPECT_EQ(moved.loaded_sector_count(), 0u);
    EXPECT_FALSE(moved.get(37, 33));
    EXPECT_EQ(destination.loaded_sector_count(), 3u);
    EXPECT_FALSE(destination.is_sector_loaded({0, 0}));
    EXPECT_FALSE(destination.sector_valid({19, 16}));
    EXPECT_FALSE(destination.sector_valid({18, 17}));
    destination.discard_sector(sibling);
    auto first = destination.take_sector(far);
    ASSERT_TRUE(first);
    EXPECT_EQ((*first)(0, 0), 7);
    borrow->get() = 29;
    auto last = destination.take_sector(edge);
    ASSERT_TRUE(last);
    EXPECT_EQ((*last)(1, 1), 29);
    EXPECT_TRUE(destination.loaded_sectors().empty());
    destination.load_sector(sibling, std::move(last));
    EXPECT_FALSE(destination.sector(edge));
    auto restored = destination.get(35, 33);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored->get(), 29);
}

TEST(SectorArrayPages, VisitsClippedColumnsAcrossAbsentPages) {
    IntGrid grid(19, 17);
    grid.load_sector({18, 0}, std::make_unique<IntGrid::Array>(7));
    grid.load_sector({18, 16}, std::make_unique<IntGrid::Array>(13));
    using Sample = std::array<int, 3>;  // Starting row, clipped length, value (0 if absent).
    std::vector<Sample> visits;
    auto visit = [&](std::size_t x, std::size_t y, std::optional<std::span<int const>> column,
                     std::size_t count) -> std::expected<bool, StarException> {
        EXPECT_EQ(x, 37u);
        if (column)
            EXPECT_EQ(column->size(), count);
        visits.push_back({int(y), int(count), column ? column->front() : 0});
        return true;
    };
    auto const& reader = grid;
    ASSERT_EQ(reader.eval_columns(37, 1, 1, 32, visit), true);
    EXPECT_EQ(visits, (std::vector<Sample>{{1, 1, 7}, {32, 1, 13}}));
    visits.clear();
    ASSERT_EQ(reader.eval_columns(37, 1, 1, 32, visit, true), true);
    std::vector<Sample> expected{{1, 1, 7}};
    for (int y = 2; y < 32; y += 2)
        expected.push_back({y, 2, 0});
    expected.push_back({32, 1, 13});
    EXPECT_EQ(visits, expected);
}

const GameTestRegistration
    SECTOR_ELEMENT_CONTRACTS("TileSectorArrayTest", "SectorElementContracts", [](GameTest&) {
        AssignOnlyTile fill;
        fill.value = 17;
        AssignGrid::Array filled(fill);
        for (auto const& tile : filled.elements)
            EXPECT_EQ(tile.value, 17);

        CopyGrid copyGrid(1, 1);
        auto copyable = std::make_unique<CopyGrid::Array>();
        (*copyable)(1, 1).value = 31;
        copyGrid.load_sector({0, 0}, std::move(copyable));
        auto copy = std::as_const(copyGrid).copy_sector({0, 0});
        ASSERT_TRUE(copy);
        EXPECT_EQ((*copy)(1, 1).value, 31);

        MoveGrid moveGrid(1, 1);
        auto movable = std::make_unique<MoveGrid::Array>();
        (*movable)(1, 0) = std::make_unique<int>(47);
        moveGrid.load_sector({0, 0}, std::move(movable));
        auto taken = moveGrid.take_sector({0, 0});
        ASSERT_TRUE(taken);
        ASSERT_TRUE((*taken)(1, 0));
        EXPECT_EQ(*(*taken)(1, 0), 47);
    });

}  // namespace

namespace {

// Every index is an actual int&, but all indices refer to the same cell.
struct AliasingTileTarget {
    std::size_t height = 0;
    int value = 0;
    std::expected<void, StarException> set_size(Vec2S const& shape) {
        height = shape[1];
        value = 0;
        return {};
    }
    std::size_t extent(std::size_t) const {
        return height;
    }
    int& operator[](std::size_t) {
        return value;
    }
    int& operator()(std::size_t, std::size_t) {
        return value;
    }
};

const GameTestRegistration
    TILE_OUTPUT_STORAGE("TileSectorArrayTest", "ProxyAndAliasedOutput", [](GameTest& fixture) {
        auto pool = fixture.root().kernel().execution().workers();
        ASSERT_TRUE(pool);
        auto& workers = pool->get();
        TileSectorArray<int, 2> tiles({5, 3}, -1);
        tiles.load_sector({0, 0}, std::make_unique<TileSectorArray<int, 2>::Array>(17));
        auto caller = std::this_thread::get_id();

        // More than two wraps, with both unbacked rows and unloaded sectors.
        RectI region(-7, -1, 8, 4);
        auto bits = tiles.tile_each_result(workers, region,
                                           [&](Vec2I const& pos,
                                               int tile) -> std::expected<bool, StarException> {
                                               if (std::this_thread::get_id() != caller)
                                                   return std::unexpected(StarException(
                                                       "packed output visited off caller thread"));
                                               if (tile != tiles.tile(pos))
                                                   return std::unexpected(StarException(
                                                       "unexpected wrapped source tile"));
                                               return (pos[0] + pos[1]) % 2 == 0;
                                           });
        ASSERT_TRUE(bits);
        EXPECT_EQ(bits->extents(), (Array2S{15, 5}));
        for (int x = region.x_min(); x < region.x_max(); ++x) {
            for (int y = region.y_min(); y < region.y_max(); ++y)
                EXPECT_EQ(static_cast<bool>((*bits)(x - region.x_min(), y - region.y_min())),
                          (x + y) % 2 == 0);
        }

        AliasingTileTarget target;
        auto written = tiles.tile_each_to(workers, target, region,
                                          [&](int& output, Vec2I const&,
                                              int) -> std::expected<void, StarException> {
                                              if (std::this_thread::get_id() != caller)
                                                  return std::unexpected(StarException(
                                                      "aliased output visited off caller thread"));
                                              ++output;
                                              return {};
                                          });
        ASSERT_TRUE(written);
        EXPECT_EQ(target.value, 75);

        // Interiors use one const copy per split, whereas default rows advance the
        // original callback, even if the in-world source is also the default tile.
        struct SequenceWriter {
            std::vector<int>& calls;
            mutable int next = 0;
            std::expected<void, StarException> operator()(int&, Vec2I const&, int) const {
                calls.push_back(++next);
                return {};
            }
        };
        std::vector<int> calls;
        SequenceWriter sequence{calls};
        ASSERT_TRUE(tiles.tile_each_to(workers, target, RectI(4, -1, 6, 1), sequence));
        EXPECT_EQ(calls, (std::vector<int>{1, 1, 2, 2}));
        EXPECT_EQ(sequence.next, 2);

        auto const& readOnly = tiles;
        std::vector<Vec2I> columns;
        auto scanned = readOnly.tile_each_columns(RectI(-1, -1, 2, 3),
                                                  [&](Vec2I const& pos, std::span<int const> column)
                                                      -> std::expected<void, StarException> {
                                                      EXPECT_EQ(column.size(), 2u);
                                                      EXPECT_EQ(column.front(), 17);
                                                      columns.push_back(pos);
                                                      return {};
                                                  });
        ASSERT_TRUE(scanned);
        EXPECT_EQ(columns, (std::vector<Vec2I>{{0, 0}, {1, 0}}));
    });

const GameTestRegistration TILE_GEOMETRY_EXTREMES(
    "TileSectorArrayTest", "EmptyWorldAndExtremeWrap", [](GameTest& fixture) {
        auto pool = fixture.root().kernel().execution().workers();
        ASSERT_TRUE(pool);
        TileSectorArray<int, 2> empty({0, 4}, -7);
        EXPECT_FALSE(empty.tile_loaded({1, 1}));
        EXPECT_FALSE(empty.modify_tile({1, 1}));
        EXPECT_EQ(empty.tile({1, 1}), -7);
        auto sectors = empty.valid_sectors_for(RectI(-2, -2, 2, 2));
        ASSERT_TRUE(sectors);
        EXPECT_TRUE(sectors->empty());
        std::size_t reads = 0;
        auto visited =
            empty.tile_each(RectI(-2, -2, 2, 2),
                            [&](Vec2I const&, int tile) -> std::expected<void, StarException> {
                                EXPECT_EQ(tile, -7);
                                ++reads;
                                return {};
                            });
        ASSERT_TRUE(visited);
        EXPECT_EQ(reads, 16u);
        auto defaults = empty.tile_each_result(pool->get(), RectI(2, -1, 4, 2),
                                               [](Vec2I const& pos,
                                                  int tile) -> std::expected<int, StarException> {
                                                   return tile + pos[0] * 10 + pos[1];
                                               });
        ASSERT_TRUE(defaults);
        for (int x = 0; x < 2; ++x) {
            for (int y = 0; y < 3; ++y)
                EXPECT_EQ((*defaults)(x, y), -7 + (x + 2) * 10 + y - 1);
        }

        TileSectorArray<int, 2> tiles({5, 2}, -1);
        tiles.load_sector({1, 0}, std::make_unique<TileSectorArray<int, 2>::Array>(9));
        int low = std::numeric_limits<int>::min(), high = std::numeric_limits<int>::max();
        for (int x : {low, high - 3}) {
            auto values = tiles.tile_each_result(pool->get(), RectI(x, 0, x + 3, 1),
                                                 [](Vec2I const&,
                                                    int tile) -> std::expected<int, StarException> {
                                                     return tile;
                                                 });
            ASSERT_TRUE(values);
            for (int i = 0; i < 3; ++i) {
                int canonicalX = ((x + i) % 5 + 5) % 5;
                EXPECT_EQ((*values)(i, 0), canonicalX == 2 || canonicalX == 3 ? 9 : -1);
            }
        }
        auto noRows = tiles.valid_sectors_for(RectI(low, 3, high, 4));
        ASSERT_TRUE(noRows);
        EXPECT_TRUE(noRows->empty());
        EXPECT_FALSE(
            tiles.tile_satisfies({high, 0}, 1,
                                 [](Vec2I const&, int) -> std::expected<bool, StarException> {
                                     return false;
                                 }));
    });

const GameTestRegistration
    WRAPPED_CACHE_REBUILD("TileSectorArrayTest", "WrappedCollisionCacheRebuild", [](GameTest&) {
        TileSectorArray<ServerTile, 4> tiles({12, 4});
        tiles.load_default_sector({0, 0});
        tiles.load_default_sector({2, 0});
        ASSERT_TRUE(tiles.tile_eval({0, 0, 12, 4},
                                    [](Vec2I const&,
                                       ServerTile& tile) -> std::expected<void, StarException> {
                                        tile.update_collision(CollisionKind::Platform);
                                        return {};
                                    }));
        bool fail = false;
        int samples = 0;
        CollisionGenerator generator;
        generator.init([&](int x, int y) -> std::expected<CollisionKind, StarException> {
            ++samples;
            if (fail)
                return std::unexpected(StarException("collision sample failed"));
            return tiles.tile({x, y}).get_collision();
        });

        auto expectBlock = [&](CollisionBlock const& block, int x) {
            EXPECT_EQ(block.kind, CollisionKind::Platform);
            EXPECT_EQ(block.space, Vec2I(x, 1));
            ASSERT_EQ(block.poly.sides(), 2u);
            EXPECT_EQ(block.poly.vertices()[0], Vec2F(x, 2));
            EXPECT_EQ(block.poly.vertices()[1], Vec2F(x + 1, 2));
            EXPECT_EQ(block.polyBounds, block.poly.bounding_box());
        };
        auto expectFlat = [&](int x) {
            auto const& cache = tiles.tile({x, 1}).collisionCache;
            ASSERT_EQ(cache.size(), 1u);
            expectBlock(cache.front(), x);
        };
        ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, {-1, 1, 1, 2}, generator));
        expectFlat(-1);
        expectFlat(0);

        world_impl::invalidate_collision_cache(tiles, {-1, 1, 1, 2});
        fail = true;
        EXPECT_FALSE(world_impl::refresh_collision_cache(tiles, {-1, 1, 1, 2}, generator));
        EXPECT_TRUE(tiles.tile({-1, 1}).collisionCacheDirty);
        expectFlat(-1);  // Failure cannot publish empty or partially generated geometry.
        fail = false;
        RectI const multiWrap(-20, 1, 28, 2);
        ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, multiWrap, generator));
        for (int x : {0, 1, 2, 3, 8, 9, 10, 11})
            expectFlat(x);

        samples = 0;
        ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, multiWrap, generator));
        EXPECT_EQ(samples, 0);
        for (int start : {-1, 11}) {
            int x = start;
            auto scanned = world_impl::collision_blocks_satisfy(
                tiles, {start, 1, start + 2, 2}, generator,
                [](Vec2I const&, ServerTile const& tile) { return tile.get_collision(); },
                [&](CollisionBlock const& block) -> std::expected<bool, StarException> {
                    expectBlock(block, x++);
                    return false;
                });
            ASSERT_TRUE(scanned);
            EXPECT_EQ(x, start + 2);
        }
        EXPECT_EQ(samples, 0);
        tiles.modify_tile({0, 1})->get().collisionCacheDirty = true;
        tiles.modify_tile({11, 1})->get().collisionCacheDirty = true;
        ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, multiWrap, generator));
        EXPECT_EQ(samples, 2 * 5 * 5);  // Two one-tile rebuilds with their full halos.

        int visits = 0;
        auto any = world_impl::collision_blocks_satisfy(
            tiles, {4, 1, 8, 2}, generator,
            [](Vec2I const&, ServerTile const& tile) { return tile.get_collision(); },
            [&](CollisionBlock const& block) -> std::expected<bool, StarException> {
                ++visits;
                EXPECT_EQ(block.kind, CollisionKind::Null);
                EXPECT_EQ(block.space, Vec2I(4, 1));
                return true;
            });
        ASSERT_TRUE(any);
        EXPECT_TRUE(*any);
        EXPECT_EQ(visits, 1);

        tiles.unload_sector({0, 0});
        world_impl::invalidate_collision_cache(tiles, tiles.sector_region({0, 0}));
        EXPECT_TRUE(tiles.tile({11, 1}).collisionCacheDirty);
        EXPECT_TRUE(tiles.tile({10, 1}).collisionCacheDirty);
        EXPECT_FALSE(tiles.tile({9, 1}).collisionCacheDirty);

        world_impl::invalidate_collision_cache(tiles, {std::numeric_limits<int>::min(),
                                                       std::numeric_limits<int>::min(),
                                                       std::numeric_limits<int>::max(),
                                                       std::numeric_limits<int>::max()});
        EXPECT_TRUE(tiles.tile({9, 1}).collisionCacheDirty);
    });

const GameTestRegistration SPARSE_CACHE_REBUILD(
    "TileSectorArrayTest", "SparseCollisionEditsRetryWithoutSamplingCleanGaps", [](GameTest&) {
        TileSectorArray<ServerTile, 32> tiles({32, 32});
        tiles.load_default_sector({0, 0});
        RectI const region(0, 0, 32, 32);
        ASSERT_TRUE(tiles.tile_eval(region,
                                    [](Vec2I const& pos,
                                       ServerTile& tile) -> std::expected<void, StarException> {
                                        tile.update_collision(
                                            deterministic_collision_kind(pos[0], pos[1]));
                                        return {};
                                    }));
        auto kind = [&](int x, int y) { return tiles.tile({x, y}).get_collision(); };
        CollisionGenerator generator;
        generator.init(kind);
        ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, region, generator));
        for (Vec2I pos : {Vec2I(4, 4), Vec2I(4, 26), Vec2I(26, 4)}) {
            auto& tile = tiles.modify_tile(pos)->get();
            tile.update_collision(tile.get_collision() == CollisionKind::Block
                                      ? CollisionKind::None
                                      : CollisionKind::Block);
            world_impl::invalidate_collision_cache(tiles, RectI::with_size(pos, {1, 1}));
        }
        auto expected = generator.get_blocks(region);
        ASSERT_TRUE(expected);
        bool fail = true;
        generator.init([&](int x, int y) -> std::expected<CollisionKind, StarException> {
            if (x == 16 || y == 16)
                return std::unexpected(StarException("Unrelated terrain was sampled"));
            if (fail && x == 4 && y == 26)
                return std::unexpected(StarException("Interrupted terrain read"));
            return kind(x, y);
        });
        EXPECT_FALSE(world_impl::refresh_collision_cache(tiles, region, generator));
        EXPECT_TRUE(tiles.tile({4, 26}).collisionCacheDirty);
        fail = false;
        List<CollisionBlock> observed;
        auto scanned = world_impl::collision_blocks_satisfy(
            tiles, region, generator,
            [](Vec2I const&, ServerTile const& tile) { return tile.get_collision(); },
            [&](CollisionBlock const& block) -> std::expected<bool, StarException> {
                observed.push_back(block);
                return false;
            });
        ASSERT_TRUE(scanned) << scanned.error().what();
        expect_same_collision_blocks_by_space(observed, *expected);
    });

// Use real fixed-capacity storage with a smaller limit to force publication
// failure. Production tiles can hold every legal single-coordinate result.
struct SingleBlockTile : ServerTile {
    StaticList<CollisionBlock, 1> collisionCache;
};

const GameTestRegistration CACHE_REFILL_RETRY(
    "TileSectorArrayTest", "CollisionRefillFailureRetriesWholeWindow", [](GameTest&) {
        TileSectorArray<SingleBlockTile, 4> tiles({4, 4});
        tiles.load_default_sector({0, 0});
        CollisionGenerator generator;
        generator.init([&](int x, int y) -> std::expected<CollisionKind, StarException> {
            return tiles.tile({x, y}).get_collision();
        });
        tiles.modify_tile({1, 1})->get().update_collision(CollisionKind::Platform);
        RectI const row(0, 1, 3, 2);
        ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, row, generator));
        ASSERT_FALSE(tiles.tile({1, 1}).collisionCacheDirty);
        for (Vec2I pos : {Vec2I(0, 0), Vec2I(0, 2), Vec2I(2, 0), Vec2I(2, 2)})
            tiles.modify_tile(pos)->get().update_collision(CollisionKind::Platform);
        tiles.modify_tile({0, 1})->get().collisionCacheDirty = true;
        tiles.modify_tile({2, 1})->get().collisionCacheDirty = true;
        ASSERT_FALSE(world_impl::refresh_collision_cache(tiles, row, generator));
        for (int x = 0; x < 3; ++x)
            EXPECT_TRUE(tiles.tile({x, 1}).collisionCacheDirty);
        tiles.modify_tile({0, 2})->get().update_collision(CollisionKind::None);
        ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, row, generator));
        for (int x = 0; x < 3; ++x)
            EXPECT_FALSE(tiles.tile({x, 1}).collisionCacheDirty);
        ASSERT_EQ(tiles.tile({1, 1}).collisionCache.size(), 1u);
        EXPECT_EQ(tiles.tile({1, 1}).collisionCache.front().poly.vertices()[0], Vec2F(1, 1));
    });

const GameTestRegistration
    EFFECTIVE_TILE_COLLISION("TileSectorArrayTest", "ObjectCollisionInvalidation", [](GameTest&) {
        ServerTile tile;
        ASSERT_TRUE(tile.update_collision(CollisionKind::Block));
        tile.collisionCacheDirty = false;
        EXPECT_FALSE(tile.update_object_collision(CollisionKind::Platform));
        EXPECT_FALSE(tile.collisionCacheDirty);
        EXPECT_TRUE(tile.update_collision(CollisionKind::None));
        EXPECT_EQ(tile.get_collision(), CollisionKind::Platform);
        EXPECT_TRUE(tile.collisionCacheDirty);
        ASSERT_TRUE(tile.update_object_collision(CollisionKind::Dynamic));
        tile.collisionCacheDirty = false;
        EXPECT_FALSE(tile.update_collision(CollisionKind::Block));
        EXPECT_FALSE(tile.collisionCacheDirty);
        EXPECT_TRUE(tile.update_object_collision(CollisionKind::None));
        EXPECT_EQ(tile.get_collision(), CollisionKind::Block);
    });

const GameTestRegistration PARALLEL_WORLD_COLLISIONS(
    "TileSectorArrayTest", "ParallelCollisionMatchesSerialWorldPaths", [](GameTest& fixture) {
        auto& root = fixture.root();
        RectI const patternRegion(62, 30, 98, 66);
        RectI const queryRegion(64, 32, 96, 64);
        CollisionGenerator reference;
        reference.init([](int x, int y) -> std::expected<CollisionKind, StarException> {
            return deterministic_collision_kind(x, y);
        });
        auto expected = reference.get_blocks(queryRegion);
        ASSERT_TRUE(expected) << expected.error().what();
        ASSERT_FALSE(expected->empty());
        bool sawPlatform = false;
        bool sawSolid = false;
        for (auto const& block : *expected) {
            sawPlatform |= block.kind == CollisionKind::Platform;
            sawSolid |= block.kind >= CollisionKind::Dynamic;
        }
        EXPECT_TRUE(sawPlatform);
        EXPECT_TRUE(sawSolid);

        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto server = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto closeServer = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto generated = (*server)->generate_region(patternRegion);
        ASSERT_TRUE(generated) << generated.error().what();
        for (int x = patternRegion.x_min(); x < patternRegion.x_max(); ++x) {
            for (int y = patternRegion.y_min(); y < patternRegion.y_max(); ++y) {
                auto tile = (*server)->modify_server_tile({x, y}, false);
                ASSERT_TRUE(tile) << tile.error().what();
                ASSERT_TRUE(*tile);
                (*tile)->get().update_collision(deterministic_collision_kind(x, y));
            }
        }
        List<CollisionBlock> serverObserved;
        auto serverBlocks =
            (*server)->collision_blocks_satisfy(queryRegion,
                                                [&](CollisionBlock const& block)
                                                    -> std::expected<bool, StarException> {
                                                    serverObserved.push_back(block);
                                                    return false;
                                                });
        ASSERT_TRUE(serverBlocks) << serverBlocks.error().what();
        EXPECT_FALSE(*serverBlocks);
        expect_same_collision_blocks_by_space(serverObserved, *expected);

        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto universe =
            UniverseClient::create(root, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID, **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto closeClient = make_scope_exit([&] { EXPECT_TRUE((*client)->close()); });
        auto accepted = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                              SpawnTargetPosition(Vec2F(31, 42)), true);
        ASSERT_TRUE(accepted) << accepted.error().what();
        ASSERT_TRUE(*accepted);
        auto start = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(start) << start.error().what();
        auto started = (*client)->handle_incoming_packets(*start);
        ASSERT_TRUE(started) << started.error().what();
        auto acknowledged = (*server)->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                               (*client)->get_outgoing_packets());
        ASSERT_TRUE(acknowledged) << acknowledged.error().what();
        ASSERT_TRUE((*client)->in_world());

        auto packet = std::make_shared<TileArrayUpdatePacket>();
        packet->min = {patternRegion.x_min(), patternRegion.y_min()};
        NetTile empty;
        empty.foreground = empty.background = EMPTY_MATERIAL_ID;
        auto sized = packet->array.set_size({std::size_t(patternRegion.width()),
                                             std::size_t(patternRegion.height())},
                                            empty);
        ASSERT_TRUE(sized) << sized.error().what();
        for (int x = patternRegion.x_min(); x < patternRegion.x_max(); ++x) {
            for (int y = patternRegion.y_min(); y < patternRegion.y_max(); ++y) {
                packet->array(x - patternRegion.x_min(), y - patternRegion.y_min()).collision =
                    deterministic_collision_kind(x, y);
            }
        }
        auto loaded = (*client)->handle_incoming_packets({packet});
        ASSERT_TRUE(loaded) << loaded.error().what();

        List<CollisionBlock> clientObserved;
        auto clientBlocks =
            (*client)->collision_blocks_satisfy(queryRegion,
                                                [&](CollisionBlock const& block)
                                                    -> std::expected<bool, StarException> {
                                                    clientObserved.push_back(block);
                                                    return false;
                                                });
        ASSERT_TRUE(clientBlocks) << clientBlocks.error().what();
        EXPECT_FALSE(*clientBlocks);
        expect_same_collision_blocks_by_space(clientObserved, *expected);
    });

using FallingMove = std::pair<Vec2I, Vec2I>;

struct FallingGrid : FallingBlocksFacade {
    enum class Fault { None, Source, Target, BeforeMove, AfterMove, Unwritable };
    Fault fault = Fault::None;
    Vec2I faultPos{};
    std::map<Vec2I, FallingBehavior> tiles;
    std::vector<Vec2I> sources;
    std::vector<Vec2I> targets;
    std::vector<FallingMove> moves;

    bool take_fault(Fault kind, Vec2I const& pos) {
        if (kind != fault || pos != faultPos)
            return false;
        fault = Fault::None;
        return true;
    }

    std::expected<FallingBehavior, StarException> source_behavior(Vec2I const& pos) override {
        if (take_fault(Fault::Source, pos))
            return std::unexpected(StarException("source"));
        sources.push_back(pos);
        auto tile = tiles.find(pos);
        return tile == tiles.end() ? FallingBehavior::Stationary : tile->second;
    }

    std::expected<bool, StarException> target_open(Vec2I const& pos) override {
        if (take_fault(Fault::Target, pos))
            return std::unexpected(StarException("target"));
        targets.push_back(pos);
        return !tiles.contains(pos);
    }

    std::expected<BlockMoveResult, BlockMoveError> move_block(Vec2I const& from,
                                                              Vec2I const& to) override {
        if (take_fault(Fault::Unwritable, from))
            return BlockMoveResult::Unchanged;
        if (take_fault(Fault::BeforeMove, from))
            return std::unexpected(BlockMoveError{StarException("move")});
        if (!tiles.contains(from) || tiles.contains(to))
            return std::unexpected(BlockMoveError{StarException("invalid move")});
        moves.emplace_back(from, to);
        auto tile = tiles.extract(from);
        tile.key() = to;
        tiles.insert(std::move(tile));
        if (take_fault(Fault::AfterMove, from))
            return std::unexpected(BlockMoveError{StarException("drop"), BlockMoveResult::Changed});
        return BlockMoveResult::Changed;
    }
};

const GameTestRegistration
    FALLING_LIMITS("FallingBlocksTest", "ProbabilityAndClippedNeighborhoods", [](GameTest&) {
        auto grid = std::make_shared<FallingGrid>();
        for (double p : {-0.01, 1.000000001, std::numeric_limits<double>::infinity(),
                         std::numeric_limits<double>::quiet_NaN()})
            EXPECT_FALSE(FallingBlocksAgent::create(grid, 1, p));
        auto agent = FallingBlocksAgent::create(grid, 1, 1);
        ASSERT_TRUE(agent);
        constexpr int LO = std::numeric_limits<int>::min();
        constexpr int HI = std::numeric_limits<int>::max();
        (*agent)->visit_location({LO, LO});
        (*agent)->visit_location({HI, HI});
        grid->tiles[{LO, LO}] = FallingBehavior::Cascading;
        grid->tiles[{HI, HI}] = FallingBehavior::Cascading;
        grid->tiles[{HI, HI - 1}] = FallingBehavior::Stationary;
        ASSERT_TRUE((*agent)->update());
        EXPECT_EQ((std::set<Vec2I>(grid->sources.begin(), grid->sources.end())),
                  (std::set<Vec2I>{{LO, LO},
                                   {LO, LO + 1},
                                   {LO + 1, LO},
                                   {LO + 1, LO + 1},
                                   {HI - 1, HI},
                                   {HI, HI}}));
        EXPECT_EQ(grid->targets, (std::vector<Vec2I>{{HI, HI - 1}, {HI - 1, HI - 1}}));
        EXPECT_EQ(grid->moves, (std::vector<FallingMove>{{{HI, HI}, {HI - 1, HI - 1}}}));
    });

const GameTestRegistration FALLING_QUIET("FallingBlocksTest",
                                         "StationaryAndUnwritableDoNotPropagate", [](GameTest&) {
                                             auto grid = std::make_shared<FallingGrid>();
                                             auto agent = FallingBlocksAgent::create(grid, 23, 1);
                                             ASSERT_TRUE(agent);
                                             (*agent)->visit_region(RectI(0, 0, 30, 30));
                                             (*agent)->visit_location({3, 4});
                                             grid->tiles[{3, 4}] = FallingBehavior::Falling;
                                             grid->fault = FallingGrid::Fault::Unwritable;
                                             grid->faultPos = {3, 4};
                                             ASSERT_TRUE((*agent)->update());
                                             EXPECT_EQ(grid->sources.size(), 32u * 31u);
                                             EXPECT_EQ(grid->targets, (std::vector<Vec2I>{{3, 3}}));
                                             EXPECT_TRUE(grid->moves.empty());
                                             grid->sources.clear();
                                             ASSERT_TRUE((*agent)->update());
                                             EXPECT_TRUE(grid->sources.empty());
                                         });

const GameTestRegistration
    FALLING_COLUMN("FallingBlocksTest", "ImmediateColumnVersusNextTick", [](GameTest&) {
        for (double probability : {0., 1.}) {
            auto grid = std::make_shared<FallingGrid>();
            auto agent = FallingBlocksAgent::create(grid, 91, probability);
            ASSERT_TRUE(agent);
            grid->tiles[{0, 0}] = FallingBehavior::Stationary;
            for (int y = 2; y <= 5; ++y)
                grid->tiles[{0, y}] = FallingBehavior::Falling;
            (*agent)->visit_region(RectI(1, 2, 1, 2));
            ASSERT_TRUE((*agent)->update());
            std::vector<FallingMove> expected;
            for (int y = 2; y <= (probability == 1 ? 5 : 2); ++y)
                expected.emplace_back(Vec2I{0, y}, Vec2I{0, y - 1});
            EXPECT_EQ(grid->moves, expected);
            ASSERT_TRUE((*agent)->update());
            if (probability == 0)
                expected.emplace_back(Vec2I{0, 3}, Vec2I{0, 2});
            EXPECT_EQ(grid->moves, expected);
        }
    });

const GameTestRegistration
    FALLING_CONTENTION("FallingBlocksTest", "SeededSlopeContention", [](GameTest&) {
        // The first pair shares exactly one destination. Later independent two-sided
        // slopes expose the subsequent direction draws, including the draw after a
        // successful move at probability zero, but none after an unwritable move.
        for (unsigned seed : {3u, 19u, 73u}) {
            auto grid = std::make_shared<FallingGrid>();
            auto agent = FallingBlocksAgent::create(grid, seed, 0);
            ASSERT_TRUE(agent);
            HashSet<Vec2I> candidates;
            for (int x = 0; x <= 64; ++x)
                candidates.add({x, 2});
            (*agent)->visit_region(RectI(1, 2, 64, 2));
            grid->tiles[{-1, 1}] = FallingBehavior::Stationary;
            grid->tiles[{3, 1}] = FallingBehavior::Stationary;
            for (int x = 0; x <= 64; x += x < 2 ? 2 : 4) {
                grid->tiles[{x, 2}] = FallingBehavior::Cascading;
                grid->tiles[{x, 1}] = FallingBehavior::Stationary;
            }
            grid->fault = FallingGrid::Fault::Unwritable;
            grid->faultPos = {10, 2};
            RandomSource random(seed);
            auto ordered = candidates.values();
            random.shuffle(ordered);
            ordered.sort([](Vec2I const& a, Vec2I const& b) { return a[1] < b[1]; });
            bool contested = false;
            std::vector<FallingMove> expected;
            for (auto const& from : ordered) {
                if (!grid->tiles.contains(from))
                    continue;
                Vec2I to{1, 1};
                if (from[0] <= 2) {
                    if (std::exchange(contested, true))
                        continue;
                } else {
                    to[0] = from[0] + (random.next_bool() ? -1 : 1);
                }
                if (from == grid->faultPos)
                    continue;
                expected.emplace_back(from, to);
                random.uniform_float();
            }
            ASSERT_TRUE((*agent)->update());
            EXPECT_TRUE(std::ranges::equal(grid->sources, ordered));
            EXPECT_EQ(grid->moves, expected);
        }
    });

const GameTestRegistration
    FALLING_RESUME("FallingBlocksTest", "ResumeTailNextWaveAndDeferredWork", [](GameTest&) {
        using Fault = FallingGrid::Fault;
        auto setup = [] {
            auto grid = std::make_shared<FallingGrid>();
            grid->tiles[{0, 2}] = FallingBehavior::Falling;
            grid->tiles[{0, 3}] = FallingBehavior::Falling;
            grid->tiles[{4, 4}] = FallingBehavior::Cascading;
            grid->tiles[{4, 3}] = FallingBehavior::Stationary;
            grid->tiles[{8, 5}] = FallingBehavior::Cascading;
            grid->tiles[{8, 4}] = FallingBehavior::Stationary;
            return grid;
        };
        auto prime = [](FallingBlocksAgent& agent) {
            agent.visit_region(RectI(1, 2, 1, 2));
            agent.visit_region(RectI(5, 4, 5, 4));
            agent.visit_region(RectI(9, 5, 9, 5));
        };
        for (auto fault : {Fault::Source, Fault::Target, Fault::BeforeMove, Fault::AfterMove}) {
            auto reference = setup();
            auto grid = setup();
            auto uninterrupted = FallingBlocksAgent::create(reference, 41, 1);
            auto agent = FallingBlocksAgent::create(grid, 41, 1);
            ASSERT_TRUE(uninterrupted && agent);
            prime(**uninterrupted);
            prime(**agent);
            grid->fault = fault;
            grid->faultPos = fault == Fault::Target ? Vec2I{5, 3} : Vec2I{4, 4};
            ASSERT_TRUE((*uninterrupted)->update());
            ASSERT_FALSE((*agent)->update());
            // New external edits during the interruption belong to the next tick.
            (*agent)->visit_location({50, 50});
            ASSERT_TRUE((*agent)->update());
            EXPECT_EQ(grid->moves, reference->moves);
            EXPECT_EQ(grid->tiles, reference->tiles);
            if (fault == Fault::AfterMove)
                EXPECT_EQ(std::ranges::count(grid->sources, Vec2I{4, 4}), 1);
            EXPECT_EQ(std::ranges::count(grid->sources, Vec2I{0, 2}), 1);
            EXPECT_EQ(std::ranges::count(grid->sources, Vec2I{50, 50}), 0);
            // The ordinary source/target neighborhoods and external edit survived.
            grid->sources.clear();
            ASSERT_TRUE((*agent)->update());
            EXPECT_EQ(std::ranges::count(grid->sources, Vec2I{50, 50}), 1);
            EXPECT_GE(std::ranges::count(grid->sources, Vec2I{0, 1}), 1);
        }
    });

}  // namespace
