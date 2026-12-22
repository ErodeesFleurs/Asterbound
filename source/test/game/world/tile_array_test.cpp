import star.rect;
import star.list;
import star.map;
import star.multi_array;
import star.set;
import star.vector;
import star.material_types;
import star.random;
import star.thread;
import star.worker_pool;
import star.execution;
import star.engine_kernel;

import std;
import star.format;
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
import star.test_collision_blocks;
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

        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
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
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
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

const GameTestRegistration INSPECTION_SIGHT_CLIENT_STATE(
    "InspectionSight", "ClientSkipsTraversalUntilWorldStart", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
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

        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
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

}  // namespace
