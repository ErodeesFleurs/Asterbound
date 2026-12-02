import std;
import star.algorithm;
import star.biome;
import star.collision_block;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.list;
import star.material_database;
import star.material_types;
import star.ordered_map;
import star.rect;
import star.root;
import star.string;
import star.vector;
import star.dungeon_generator;
import star.dungeon_tmx_part;
import star.micro_dungeon;
import star.poly;
import star.tileset_database;
import star.vehicle;
import star.world;
import star.world_generation;
import star.world_layout;
import star.world_server;
import star.world_template;
import star.world_tiles;

#include "gtest/gtest.h"

namespace {
using namespace Star;
using namespace Star::dungeon;

TEST(DungeonTmxLayerTest, ChecksFiniteLayerBoundsAndExactPayloadLength) {
    auto layer = [](std::int64_t w, std::int64_t h, std::int64_t x, std::int64_t y, Json data) {
        return TmxTileLayer::create(JsonObject{{"name", "front"},
                                               {"width", w},
                                               {"height", h},
                                               {"x", x},
                                               {"y", y},
                                               {"data", std::move(data)}});
    };
    constexpr auto last = std::numeric_limits<int>::max();
    EXPECT_TRUE(layer(1, 1, last, last, JsonArray{0}));
    EXPECT_FALSE(layer(2, 1, last, 0, JsonArray{0, 0}));
    EXPECT_FALSE(layer(1, 2, 0, last, JsonArray{0, 0}));
    EXPECT_FALSE(layer(1, 1, 0, static_cast<std::int64_t>(last) + 1, JsonArray{0}));
    EXPECT_FALSE(layer(-1, 1, 0, 0, JsonArray{}));
    EXPECT_FALSE(layer(0, 3, 0, 0, JsonArray{}));
    EXPECT_FALSE(layer(65536, 65536, 0, 0, JsonArray{}));
    EXPECT_FALSE(layer(1, 1, 0, 0, JsonArray{0, 0}));
    EXPECT_FALSE(layer(1, 1, 0, 0, JsonArray{std::int64_t{1} << 32}));
    for (String const& data :
         {String("AAAA"), String("AQAA4CE="), String("AQAA4CEh"), String("AQAA4CEhIQ==")})
        EXPECT_FALSE(TmxTileLayer::create(JsonObject{{"name", "front"},
                                                     {"width", 1},
                                                     {"height", 1},
                                                     {"compression", ""},
                                                     {"data", data}}));
}

std::expected<std::unique_ptr<Root>, StarException>
tmx_test_root(GameTest const& fixture, String const& directory,
              std::initializer_list<std::pair<String, String>> files) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto created = File::create_directory(overlay); !created)
        return std::unexpected(std::move(created.error()));
    if (auto written = File::write_file(String("[]"), File::relative_to(overlay, "preload.config"));
        !written)
        return std::unexpected(std::move(written.error()));
    for (auto const& [name, contents] : files) {
        if (auto written = File::write_file(contents, File::relative_to(overlay, name)); !written)
            return std::unexpected(std::move(written.error()));
    }
    auto settings = fixture.rootSettings();
    settings.assetDirectories.clear();
    settings.assetSources = {overlay};
    settings.includeUGC = false;
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile.reset();
    settings.logDirectory.reset();
    settings.logFile.reset();
    return Root::create(std::move(settings));
}

const GameTestRegistration tmx_reader(
    "DungeonTmxTest", "OrderedObjectCoordinatesCodecsAndMultiMapStop", [](GameTest& fixture) {
        auto dir = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(dir);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*dir)); });
        auto root = tmx_test_root(
            fixture, *dir,
            {
                {"tileset.json", R"({"tilecount":1,"tileproperties":{"0":{"connector":"layer"}}})"},
                {"first.json",
                 R"({"width":9,"height":12,"tilewidth":8,"tileheight":8,"tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
    {"type":"tilelayer","name":"front","x":2,"y":1,"width":1,"height":1,"data":[3758096385]},
    {"type":"tilelayer","name":"front","x":2,"y":1,"width":1,"height":1,"compression":"","data":"AQAA4A=="},
    {"type":"tilelayer","name":"front","x":2,"y":1,"width":1,"height":1,"compression":"gzip","data":"H4sIAAAAAAAC/2NkYHgAAAFa8jkEAAAA"},
    {"type":"tilelayer","name":"front","x":2,"y":1,"width":1,"height":1,"compression":"zlib","data":"eJxjZGB4AAAA6ADi"},
    {"type":"tilelayer","name":"front","x":2,"y":1,"width":1,"height":1,"compression":"zstd","data":"KLUv/SQEIQAAAQAA4Hp2i2s="},
    {"type":"objectgroup","name":"objects","objects":[
      {"id":1,"x":16,"y":16,"gid":1},
      {"id":2,"x":8,"y":8,"width":16,"height":24,"properties":{"stagehand":"test","connector":"odd"}},
      {"id":3,"x":8,"y":16,"width":16,"height":16,"properties":{"stagehand":"test","connector":"even"}},
      {"id":4,"x":16,"y":8,"width":16,"height":16,"properties":{"imagePositionX":"8","connector":"rect"}},
      {"id":5,"x":16,"y":8,"polyline":[{"x":0,"y":0},{"x":8,"y":0},{"x":0,"y":0}],"properties":{"connector":"wire"}}
    ]}]})"},
                {"second.json",
                 R"({"width":7,"height":14,"tilewidth":8,"tileheight":8,"tilesets":[],"layers":[
    {"type":"tilelayer","name":"front","x":2,"y":3,"width":3,"height":1,"data":[9,9,9]}]})"},
            });
        ASSERT_TRUE(root) << root.error().what();
        TmxPartReader reader(**root);
        auto loaded = reader.read_asset("/first.json");
        ASSERT_TRUE(loaded) << loaded.error().what();
        fixture.check(reader.size() == Vec2U(9, 12),
                      "report the first map's size before loading another");
        using Event = std::pair<Vec2I, String>;
        std::vector<Event> events;
        auto collect = [&](Vec2I pos, Tile const& tile) {
            events.emplace_back(pos, tile.connector.value().value);
            return false;
        };
        auto traversal = reader.for_each_tile(collect);
        ASSERT_TRUE(traversal) << traversal.error().what();
        std::vector<Event>
            full(6,
                 Event{Vec2I(2, 10), "layer"});  // Five layers and the bottom-anchored tile object.
        full.insert(full.end(), {{{2, 9}, "odd"},
                                 {{2, 9}, "even"},
                                 {{1, 10}, "rect"},
                                 {{1, 9}, "rect"},
                                 {{2, 10}, "rect"},
                                 {{2, 9}, "rect"},
                                 {{2, 10}, "wire"},
                                 {{3, 10}, "wire"},
                                 {{2, 10}, "wire"}});
        ASSERT_EQ(events, full);
        for (int y = -1; y <= 12; ++y) {
            for (int x = -1; x <= 9; ++x) {
                Vec2I pos(x, y);
                events.clear();
                ASSERT_TRUE(reader.for_each_tile_at(pos, collect));
                std::vector<Event> filtered;
                std::ranges::copy_if(full, std::back_inserter(filtered),
                                     [&](Event const& event) { return event.first == pos; });
                EXPECT_EQ(events, filtered);
            }
        }
        ASSERT_TRUE(reader.read_asset("/second.json"));
        fixture.check(reader.size() == Vec2U(7, 14),
                      "report the last loaded map's width and height");
        unsigned calls = 0;
        auto stop = [&](Vec2I, Tile const&) {
            ++calls;
            return true;
        };
        EXPECT_TRUE(reader.for_each_tile(stop));
        EXPECT_EQ(calls, 1u);
        EXPECT_TRUE(reader.for_each_tile_at(Vec2I(2, 10), stop));
        EXPECT_EQ(calls, 2u);
        EXPECT_FALSE(reader.for_each_tile(collect));
        EXPECT_FALSE(reader.for_each_tile_at(Vec2I(2, 10), collect));
        EXPECT_FALSE(reader.for_each_tile_at(Vec2I(4, 10), stop));  // First map misses altogether.
        EXPECT_EQ(calls, 2u);
    });

const GameTestRegistration sparse_tmx_gids(
    "DungeonTmxTest", "SparseGidsRespectLayerFallbackOverlapAndBounds", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(directory.has_value(), "create temporary TMX tileset directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(File::remove_all(*directory).has_value(),
                          "remove temporary TMX tileset directory");
        });
        auto root = tmx_test_root(
            fixture, *directory,
            {
                {"base.json",
                 R"({"tilecount":4,"tileproperties":{"0":{"connector":"base"},"1":{"connector":"replaced"},"2":{"connector":"erased"}}})"},
                {"overlap.json", R"({"tilecount":2,"tileproperties":{"0":{"connector":"later"}}})"},
                {"last.json", R"({"tilecount":1,"tileproperties":{"0":{"connector":"max"}}})"},
            });
        if (!fixture.check(root.has_value(),
                           root ? "load TMX tileset overlay" : root.error().what()))
            return;

        constexpr auto max_raw_gid = std::numeric_limits<std::uint32_t>::max();
        constexpr auto max_gid = max_raw_gid & ~static_cast<std::uint32_t>(TileFlip::AllBits);
        auto tileset = [](String const& source, std::int64_t first_gid) {
            return JsonObject{{"source", source}, {"firstgid", first_gid}};
        };
        JsonArray const data{1, 2, 3, 4, std::int64_t{max_gid} - 1, std::int64_t{max_raw_gid}};
        auto map =
            TmxMap::create(**root, JsonObject{
                                       {"width", 3},
                                       {"height", 2},
                                       {"tilewidth", 8},
                                       {"tileheight", 8},
                                       {"tilesets", JsonArray{tileset("/base.json", 1),
                                                              tileset("/overlap.json", 2),
                                                              tileset("/last.json", max_gid)}},
                                       {"layers",
                                        JsonArray{
                                            JsonObject{{"type", "tilelayer"},
                                                       {"name", "front"},
                                                       {"width", 3},
                                                       {"height", 2},
                                                       {"data", data}},
                                            JsonObject{{"type", "tilelayer"},
                                                       {"name", "back"},
                                                       {"width", 3},
                                                       {"height", 2},
                                                       {"data", data}},
                                        }},
                                   });
        if (!fixture.check(map.has_value(), map ? "create sparse TMX map" : map.error().what()))
            return;

        using Event = std::tuple<Vec2I, String, std::size_t>;
        std::vector<Event> seen;
        auto collect = [&](Vec2I pos, Tile const& tile) {
            seen.emplace_back(pos, tile.connector ? tile.connector->value : String{},
                              tile.brushes.size());
            return false;
        };
        auto visited = map->for_each_tile(collect);
        fixture.check(visited == false, "visit both tile layers without stopping");
        std::vector<Event> const expected{
            {{0, 1}, "base", 0}, {{1, 1}, "later", 0}, {{2, 1}, "", 0},     {{0, 0}, "", 0},
            {{1, 0}, "", 0},     {{2, 0}, "max", 0},   {{0, 1}, "base", 1}, {{1, 1}, "later", 1},
            {{2, 1}, "", 1},     {{0, 0}, "", 1},      {{1, 0}, "", 1},     {{2, 0}, "max", 1},
        };
        fixture.check(seen == expected, "preserve row order, mask flip bits, and let later defined "
                                        "and empty slots override earlier tiles");
        seen.clear();
        visited = map->for_each_tile_at({1, 0}, collect);
        fixture.check(visited == false &&
                          seen == std::vector<Event>{{{1, 0}, "", 0}, {{1, 0}, "", 1}},
                      "point lookup treats a sparse gap as foreground null and background clear");

        auto const& tilesets = map->tilesets();
        auto zero_front = tilesets.get_tile(0, TileLayer::Foreground);
        auto zero_back = tilesets.get_tile(0, TileLayer::Background);
        fixture.check(zero_front && zero_front->get().brushes.empty() && zero_back &&
                          zero_back->get().properties.get<bool>("clear") == true,
                      "an unassigned zero GID has the same layer-specific fallbacks");
        fixture.check(!tilesets.get_tile(max_gid + 1, TileLayer::Foreground),
                      "an out-of-range GID is not a hole");

        auto zero_tileset = TmxTilesets::create(**root, JsonArray{tileset("/last.json", 0)});
        if (!fixture.check(zero_tileset.has_value(), "allow zero as an explicit firstgid"))
            return;
        auto assigned_zero = zero_tileset->get_tile(0, TileLayer::Foreground);
        fixture.check(assigned_zero && assigned_zero->get().connector &&
                          assigned_zero->get().connector->value == "max",
                      "an explicitly assigned zero GID keeps its tile");
        auto past_end = zero_tileset->get_tile(1, TileLayer::Background);
        fixture
            .check(!past_end,
                   "a GID immediately above the last range is rejected, even below the mask limit");
        fixture.check(!TmxTilesets::create(**root, JsonArray{tileset("/base.json", max_gid)}),
                      "reject a legal firstgid whose range endpoint overflows the GID domain");
        fixture.check(!TmxTilesets::create(**root, JsonArray{tileset("/last.json",
                                                                     std::int64_t{max_gid} + 1)}),
                      "reject a firstgid that occupies a flip bit");
        fixture.check(!TmxObject::create(**root, {},
                                         JsonObject{{"id", 1},
                                                    {"x", 0},
                                                    {"y", 0},
                                                    {"gid", std::int64_t{max_raw_gid} + 2}},
                                         tilesets),
                      "reject a raw object GID above uint32 rather than narrowing it to the valid "
                      "GID 1");
    });

const GameTestRegistration tmx_property_precedence(
    "DungeonTmxTest", "InheritMixedPropertyFormsAndPreserveWideWireId", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(directory.has_value(), "create temporary TMX property directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(File::remove_all(*directory).has_value(),
                          "remove temporary TMX property directory");
        });
        auto root = tmx_test_root(
            fixture, *directory,
            {
                {"defaults.json",
                 R"({"tilecount":1,"tileproperties":{"0":{"connector":"tile","broadcastArea":"[2,3,4,5]"}}})"},
            });
        if (!fixture.check(root.has_value(),
                           root ? "load TMX property overlay" : root.error().what()))
            return;
        auto definition = Json::parse_json(R"({
    "width":8,"height":8,"tilewidth":8,"tileheight":8,"tilesets":[{"source":"/defaults.json","firstgid":1}],
    "layers":[
      {"type":"objectgroup","name":"array","properties":[
        {"name":"connector","value":"group"},{"name":"broadcastArea","value":"[3,4,5,6]"},
        {"name":"wire","value":"group-wire"},{"name":"local","value":"false"}
      ],"objects":[
        {"id":1,"x":0,"y":0,"width":16,"height":16,"gid":1,"properties":[
          {"name":"stagehand","value":"test"},{"name":"connector","value":"earlier"},
          {"name":"connector","value":"object"},{"name":"broadcastArea","value":"[1,2,3,4]"}
        ]},
        {"id":2,"x":16,"y":0,"width":16,"height":16,"gid":1,"properties":{"stagehand":"test"}},
        {"id":3,"x":32,"y":0,"width":16,"height":16,"properties":{"stagehand":"test"}},
        {"id":4,"x":0,"y":16,"polyline":[{"x":0,"y":0},{"x":8,"y":0}],"properties":{"wire":"object-wire"}},
        {"id":5,"x":0,"y":24,"polyline":[{"x":0,"y":0},{"x":8,"y":0}]}
      ]},
      {"type":"objectgroup","name":"dictionary","properties":{"connector":"wire"},"objects":[
        {"id":4294967297,"x":0,"y":32,"polyline":[{"x":0,"y":0},{"x":8,"y":0}],"properties":[{"name":"local","value":"false"}]}
      ]}
    ]
  })");
        if (!fixture.check(definition.has_value(), "parse mixed-form object properties"))
            return;
        auto map = TmxMap::create(**root, *definition);
        if (!fixture.check(map.has_value(),
                           map ? "build map with mixed object properties" : map.error().what()))
            return;
        auto const& groups = map->object_groups();
        if (!fixture.check(groups.size() == 2 && groups[0].objects().size() == 5 &&
                               groups[1].objects().size() == 1,
                           "read each object once in its original group"))
            return;
        auto const& objects = groups[0].objects();
        auto check_stagehand = [&](TmxObject const& object, String const& connector,
                                   Json const& area, std::string_view message) {
            auto const& tile = object.tile();
            fixture.check(object.kind() == ObjectKind::Stagehand && tile.connector &&
                              tile.connector->value == connector &&
                              tile.properties.get<Json>("broadcastArea") == area &&
                              !tile.brushes.empty(),
                          message);
        };
        check_stagehand(objects[0], "object", JsonArray{1, 2, 3, 4},
                        "the last duplicate object property wins over tile, group, and computed "
                        "properties");
        check_stagehand(objects[1], "tile", JsonArray{2, 3, 4, 5},
                        "tile properties win over group and computed properties");
        check_stagehand(objects[2], "group", JsonArray{3, 4, 5, 6},
                        "group properties win over computed properties");
        auto const& object_wire = objects[3].tile().properties;
        auto const& group_wire = objects[4].tile().properties;
        fixture.check(object_wire.get<String>("wire") == String("object-wire") &&
                          object_wire.get<bool>("local") == false,
                      "an object's wire and inherited local flag take priority over polyline "
                      "defaults");
        fixture.check(group_wire.get<String>("wire") == String("group-wire") &&
                          group_wire.get<bool>("local") == false,
                      "the array-form group overrides both computed wire properties");
        auto const& wide_wire = groups[1].objects()[0].tile();
        fixture.check(wide_wire.connector && wide_wire.connector->value == "wire" &&
                          wide_wire.properties.get<String>("wire") ==
                              String("_polylineWire4294967297") &&
                          wide_wire.properties.get<bool>("local") == false &&
                          wide_wire.brushes.size() == 1,
                      "inherit dictionary group properties and preserve the complete wire ID "
                      "without overriding the array-form local flag");
    });

const GameTestRegistration tmx_stagehand_centers(
    "DungeonTmxTest", "StagehandCentersUseExactSignedRounding", [](GameTest& fixture) {
        constexpr int low = std::numeric_limits<int>::min();
        constexpr int high = std::numeric_limits<int>::max();
        auto stagehand = [](int id, int x, int y) {
            return JsonObject{{"id", id},
                              {"x", std::int64_t{x} * 8},
                              {"y", std::int64_t{y} * 8},
                              {"width", 24},
                              {"height", 24},
                              {"properties", JsonObject{{"stagehand", "test"}}}};
        };
        auto map =
            TmxMap::create(fixture.root(),
                           JsonObject{
                               {"width", 12},
                               {"height", 12},
                               {"tilewidth", 8},
                               {"tileheight", 8},
                               {"tilesets", JsonArray{}},
                               {"layers",
                                JsonArray{JsonObject{{"type", "objectgroup"},
                                                     {"name", "stagehands"},
                                                     {"objects",
                                                      JsonArray{stagehand(1, -4, -5),
                                                                stagehand(2, high - 3, high - 4),
                                                                stagehand(3, low, low + 31)}}}}},
                           });
        if (!fixture.check(map.has_value(),
                           map ? "build map with signed Stagehand bounds" : map.error().what()))
            return;
        std::vector<Vec2I> const expected{{-2, 15}, {high - 2, 14 - high}, {low + 2, high - 20}};
        std::vector<Vec2I> positions;
        auto collect = [&](Vec2I pos, Tile const&) {
            positions.push_back(pos);
            return false;
        };
        auto visited = map->for_each_tile(collect);
        fixture.check(visited == false && positions == expected,
                      "truncate the signed X midpoint and ceil the Y midpoint before flipping Y");
        for (Vec2I pos : expected) {
            positions.clear();
            visited = map->for_each_tile_at(pos, collect);
            fixture.check(visited == false && positions == std::vector<Vec2I>{pos},
                          "exact point lookup finds the same Stagehand anchor");
        }
        auto const& groups = map->object_groups();
        if (!fixture.check(groups.size() == 1 && groups[0].objects().size() == 3,
                           "retain all signed Stagehand rectangles"))
            return;
        auto const& objects = groups[0].objects();
        Json const negative_area = JsonArray{-2, -2, 1, 1};
        Json const positive_area = JsonArray{-1, -1, 2, 2};
        fixture.check(objects[0].tile().properties.get<Json>("broadcastArea") == negative_area &&
                          objects[1].tile().properties.get<Json>("broadcastArea") ==
                              positive_area &&
                          objects[2].tile().properties.get<Json>("broadcastArea") == negative_area,
                      "compute broadcast bounds relative to the exact truncated midpoint on both "
                      "axes");
    });

const GameTestRegistration brush_boundaries(
    "DungeonTmxTest", "RejectInvalidBrushMaterialFieldsBeforePainting", [](GameTest& fixture) {
        auto& root = fixture.root();
        for (auto const& kind : std::array<String, 2>{"surface", "surfacebackground"}) {
            EXPECT_TRUE(Brush::parse(root, JsonArray{kind}));
            for (int variant = 0; variant <= 5; ++variant)
                EXPECT_TRUE(Brush::parse(root, JsonArray{kind, JsonObject{{"variant", variant}}}));
            for (auto variant : std::array<Json, 5>{-1, 6, 5.5, -0.5, std::int64_t{1} << 32})
                EXPECT_FALSE(Brush::parse(root, JsonArray{kind, JsonObject{{"variant", variant}}}));
        }
        for (auto layer : {TileLayer::Foreground, TileLayer::Background}) {
            auto tiled = [&](Json properties) {
                return tiled::Tile::create(root, tiled::Properties(properties), layer);
            };
            for (auto const& value : std::array<String, 7>{"", "0", "1", "2", "3", "4", "5"})
                EXPECT_TRUE(tiled(JsonObject{{"surface", value}}));
            for (auto const& value :
                 std::array<String, 5>{"-1", "6", "5.5", "4294967296", "9223372036854775808"})
                EXPECT_FALSE(tiled(JsonObject{{"surface", value}}));
            for (auto const& kind : std::array<String, 3>{"material", "front", "back"}) {
                EXPECT_TRUE(tiled(JsonObject{{kind, "dirt"},
                                             {"hueshift", "-45"},
                                             {"modhueshift", "720"},
                                             {"colorVariant", "255"}}));
                for (auto const& value : std::array<String, 4>{"-1", "256", "9223372036854775808",
                                                               "18446744073709551616"})
                    EXPECT_FALSE(tiled(JsonObject{{kind, "dirt"}, {"colorVariant", value}}));
                EXPECT_FALSE(tiled(JsonObject{{kind, "dirt"}, {"hueshift", "inf"}}));
                EXPECT_FALSE(tiled(JsonObject{{kind, "dirt"}, {"modhueshift", "nan"}}));
            }
        }
    });

const GameTestRegistration surface_layers(
    "DungeonTmxTest", "PaintAndResolveSurfaceLayersWithoutChangingOverrides",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.material_database();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto sand = (*materials)->material_id("sand");
        auto grass = (*materials)->mod_id("grass");
        ASSERT_TRUE(dirt && sand && grass);
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(128, 128), *storage);
        ASSERT_TRUE(world) << world.error().what();
        auto close_world = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ASSERT_TRUE((*world)->generate_region(RectI::with_size({120, 12}, {10, 6})));

        DungeonGeneratorWorld facade(**world, false);
        DungeonGeneratorWriter writer(root, facade, {}, {});
        constexpr std::array placeholders{BIOME_MATERIAL_ID,  BIOME1_MATERIAL_ID,
                                          BIOME2_MATERIAL_ID, BIOME3_MATERIAL_ID,
                                          BIOME4_MATERIAL_ID, BIOME5_MATERIAL_ID};
        for (int variant = 0; variant < static_cast<int>(placeholders.size()); ++variant) {
            auto front =
                variant == 0
                    ? Brush::parse(root, JsonArray{"surface"})
                    : Brush::parse(root, JsonArray{"surface", JsonObject{{"variant", variant}}});
            ASSERT_TRUE(front) << front.error().what();
            JsonObject back_properties{{"clear", "false"}, {"surface", format("{}", 5 - variant)}};
            if (variant % 2 == 0)
                back_properties["mod"] = "grass";
            auto back = tiled::Tile::create(root, tiled::Properties(back_properties),
                                            TileLayer::Background);
            ASSERT_TRUE(back) << back.error().what();
            Vec2I pos(variant - 6, 14);  // Flush through the world seam.
            ASSERT_TRUE((*front)->paint(pos, Phase::WallPhase, writer));
            ASSERT_TRUE((*front)->paint(pos, Phase::ModsPhase, writer));
            ASSERT_TRUE((*back)->place(pos, Phase::WallPhase, writer));
            ASSERT_TRUE((*back)->place(pos, Phase::ModsPhase, writer));
        }

        auto tinted = tiled::Tile::create(root,
                                          tiled::Properties(JsonObject{{"front", "dirt"},
                                                                       {"hueshift", "-45"},
                                                                       {"mod", "grass"},
                                                                       {"modhueshift", "90"},
                                                                       {"colorVariant", "7"}}),
                                          TileLayer::Foreground);
        ASSERT_TRUE(tinted) << tinted.error().what();
        Vec2I tinted_pos(122, 15);
        ASSERT_TRUE((*tinted)->place(tinted_pos, Phase::WallPhase, writer));
        ASSERT_TRUE(writer.flush());

        Biome with_sub_blocks;
        with_sub_blocks.mainBlock = *dirt;
        with_sub_blocks.materialHueShift = 191;
        with_sub_blocks.subBlocks = {EMPTY_MATERIAL_ID, *sand};
        auto with_sub_blocks_json = with_sub_blocks.to_json();
        ASSERT_TRUE(with_sub_blocks_json) << with_sub_blocks_json.error().what();
        with_sub_blocks.subBlocks.clear();
        auto without_sub_blocks_json = with_sub_blocks.to_json();
        ASSERT_TRUE(without_sub_blocks_json) << without_sub_blocks_json.error().what();
        auto layout =
            WorldLayout::create(root, JsonObject{{"worldSize", JsonArray{128, 128}},
                                                 {"biomes", JsonArray{*with_sub_blocks_json,
                                                                      *without_sub_blocks_json}},
                                                 {"terrainSelectors", JsonArray{}},
                                                 {"layers", JsonArray{}},
                                                 {"regionBlending", 0},
                                                 {"playerStartSearchRegions", JsonArray{}}});
        ASSERT_TRUE(layout) << layout.error().what();
        (*world)->world_template()->set_world_layout(*layout);
        auto clear_layout =
            make_scope_exit([&] { (*world)->world_template()->set_world_layout({}); });
        WorldGenerator generator(**world);
        MaterialId missing = 1;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        if (!fixture.check(is_real_material(missing), "find an unregistered real material"))
            return;
        ServerTile retry_tile;
        retry_tile.blockBiomeIndex = 1;
        retry_tile.foreground = missing;
        retry_tile.background = BIOME_MATERIAL_ID;
        retry_tile.backgroundHueShift = 37;
        if (!fixture.check(!generator.replace_biome_blocks(retry_tile) &&
                               retry_tile.background == BIOME_MATERIAL_ID &&
                               retry_tile.backgroundHueShift == 37,
                           "a collision lookup error must not partially resolve the background"))
            return;
        retry_tile.foreground = *dirt;
        if (!fixture.check(generator.replace_biome_blocks(retry_tile) &&
                               retry_tile.background == *dirt &&
                               retry_tile.backgroundHueShift == 191,
                           "retry resolves the original placeholder and hue"))
            return;

        auto tinted_tile = (*world)->get_server_tile(tinted_pos);
        ASSERT_TRUE(tinted_tile) << tinted_tile.error().what();
        EXPECT_EQ(tinted_tile->get().foreground, *dirt);
        EXPECT_EQ(tinted_tile->get().foregroundHueShift, 225);
        EXPECT_EQ(tinted_tile->get().foregroundColorVariant, 7);
        EXPECT_EQ(tinted_tile->get().foregroundMod, *grass);
        EXPECT_EQ(tinted_tile->get().foregroundModHueShift, 63);

        std::array<MaterialId, 6> expected{*dirt, EMPTY_MATERIAL_ID, *sand, EMPTY_MATERIAL_ID,
                                           *sand, EMPTY_MATERIAL_ID};
        for (std::size_t index = 0; index < placeholders.size(); ++index) {
            SCOPED_TRACE(index);
            auto painted = (*world)->get_server_tile(Vec2I(122 + static_cast<int>(index), 14));
            ASSERT_TRUE(painted) << painted.error().what();
            auto original = painted->get();
            auto reverse = placeholders.size() - 1 - index;
            auto const background_mod = index % 2 == 0 ? *grass : BIOME_MOD_ID;
            EXPECT_EQ(original.foreground, placeholders[index]);
            EXPECT_EQ(original.background, placeholders[reverse]);
            EXPECT_EQ(original.foregroundHueShift, 0);
            EXPECT_EQ(original.backgroundHueShift, 0);
            EXPECT_EQ(original.foregroundMod, BIOME_MOD_ID);
            EXPECT_EQ(original.backgroundMod, background_mod);

            original.foregroundHueShift = 12;
            original.backgroundHueShift = 24;
            original.foregroundModHueShift = 31;
            original.backgroundModHueShift = 42;
            auto tile = original;
            tile.blockBiomeIndex = 1;
            ASSERT_TRUE(generator.replace_biome_blocks(tile));
            EXPECT_EQ(tile.foreground, expected[index]);
            EXPECT_EQ(tile.background, expected[reverse]);
            EXPECT_EQ(tile.foregroundHueShift, index == 0 ? 191 : 0);
            EXPECT_EQ(tile.backgroundHueShift, reverse == 0 ? 191 : 0);
            EXPECT_EQ(tile.foregroundMod, BIOME_MOD_ID);
            EXPECT_EQ(tile.backgroundMod, background_mod);
            EXPECT_EQ(tile.foregroundModHueShift, 31);
            EXPECT_EQ(tile.backgroundModHueShift, 42);
            EXPECT_EQ(tile.collision, expected[index] == EMPTY_MATERIAL_ID ? CollisionKind::None
                                                                           : CollisionKind::Block);

            tile = original;
            tile.blockBiomeIndex = 2;
            tile.update_collision(CollisionKind::Platform);
            ASSERT_TRUE(generator.replace_biome_blocks(tile));
            EXPECT_EQ(tile.foreground, *dirt);
            EXPECT_EQ(tile.background, *dirt);
            EXPECT_EQ(tile.foregroundHueShift, 191);
            EXPECT_EQ(tile.backgroundHueShift, 191);
            EXPECT_EQ(tile.collision, CollisionKind::Platform);

            tile = original;
            tile.blockBiomeIndex = NULL_BIOME_INDEX;
            ASSERT_TRUE(generator.replace_biome_blocks(tile));
            EXPECT_EQ(tile.foreground, EMPTY_MATERIAL_ID);
            EXPECT_EQ(tile.background, EMPTY_MATERIAL_ID);
            EXPECT_EQ(tile.foregroundHueShift, 0);
            EXPECT_EQ(tile.backgroundHueShift, 0);
            EXPECT_EQ(tile.foregroundMod, NO_MOD_ID);
            EXPECT_EQ(tile.foregroundModHueShift, 0);
            EXPECT_EQ(tile.backgroundMod, index % 2 == 0 ? *grass : NO_MOD_ID);
            EXPECT_EQ(tile.backgroundModHueShift, index % 2 == 0 ? 42 : 0);
            EXPECT_EQ(tile.collision, CollisionKind::None);
        }
    });

class TracingDungeonWorld final : public DungeonGeneratorWorld {
public:
    explicit TracingDungeonWorld(WorldServer& world) : DungeonGeneratorWorld(world, false) {}

    std::expected<DungeonId, StarException> get_dungeon_id_at(Vec2I const& position) override {
        probes.push_back(position);
        if (auto callback = std::exchange(on_probe, {}))
            callback();
        if (position == failing_probe)
            return std::unexpected(StarException("Microdungeon tile probe failed"));
        return DungeonGeneratorWorld::get_dungeon_id_at(position);
    }

    std::expected<void, StarException> mark_region(RectI const& region) override {
        marked_regions.push_back(region);
        return DungeonGeneratorWorld::mark_region(region);
    }

    std::expected<void, StarException> mark_space(PolyF const& region) override {
        space_bounds.push_back(region.bounding_box());
        return DungeonGeneratorWorld::mark_space(region);
    }

    std::expected<void, StarException> connect_wire_group(List<Vec2I> const& positions) override {
        wire_groups.push_back(positions);
        return DungeonGeneratorWorld::connect_wire_group(positions);
    }

    std::vector<Vec2I> probes;
    List<RectI> marked_regions;
    List<RectF> space_bounds;
    List<List<Vec2I>> wire_groups;
    std::function<void()> on_probe;
    std::optional<Vec2I> failing_probe;
};

const GameTestRegistration writer_reset(
    "DungeonWriterTest", "ResetClearsStagingWithoutReplayingOrRollingBackWorldChanges",
    [](GameTest& fixture) {
        auto checked = []<typename Value>(std::expected<Value, StarException> const& result,
                                          std::string_view action,
                                          std::source_location location =
                                              std::source_location::current()) {
            return GameTest::check(result.has_value(), result ? action : result.error().what(),
                                   location);
        };
        auto directory = File::temporary_directory(fixture.root().random());
        if (!checked(directory, "create writer test directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove writer test directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!checked(File::create_directory(overlay), "create writer asset overlay"))
            return;
        if (!checked(File::write_file(String(R"({
        "name":"dungeon-writer-probe", "script":"/scripts/util.lua", "boundBox":[-1,-1,1,1],
        "slaveControlTimeout":1, "slaveControlHeartbeat":1, "movementSettings":{},
        "animation":{"animatedParts":{"stateTypes":{},"parts":{}}}
      })"),
                                      File::relative_to(overlay, "dungeon-writer-probe.vehicle")),
                     "write writer test vehicle"))
            return;

        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile.reset();
        settings.logDirectory.reset();
        settings.logFile.reset();
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!checked(root, "load root with writer test vehicle"))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!checked(storage, "create temporary writer world storage"))
            return;
        auto world = WorldServer::create(**root, Vec2U{128, 128}, *storage);
        if (!checked(world, "create writer test world"))
            return;
        auto close_world =
            make_scope_exit([&] { checked((*world)->close(), "close writer test world"); });
        if (!checked((*world)->generate_region(RectI({12, 16}, {24, 32})),
                     "generate writer test tiles"))
            return;

        TracingDungeonWorld facade(**world);
        DungeonGeneratorWriter writer(**root, facade, {}, {});
        Vec2I const implicit_position{16, 22}, explicit_position{17, 22}, next_position{18, 22};
        Vec2F const vehicle_position{16.5f, 25.25f};
        constexpr DungeonId implicit_id = 41, explicit_id = 42, baseline_id = 43;
        Json const payload = JsonArray{19, JsonObject{{"nested", true}}};
        writer.set_mark_dungeon_id(implicit_id);
        writer.mark_position(implicit_position);
        writer.set_dungeon_id(explicit_position, explicit_id);
        writer.place_vehicle(vehicle_position, "dungeon-writer-probe",
                             JsonObject{{"writerProbe", payload}});
        writer.request_wire(implicit_position, "shared", true);
        writer.request_wire(implicit_position, "global", false);
        writer.finish_part();
        writer.request_wire(explicit_position, "shared", true);
        writer.request_wire(explicit_position, "global", false);
        writer.finish_part();
        auto first_flush = writer.flush();
        if (!checked(first_flush, "flush first writer build"))
            return;
        fixture.check(facade.get_dungeon_id_at(implicit_position) == implicit_id &&
                          facade.get_dungeon_id_at(explicit_position) == explicit_id,
                      "write both implicit and explicit dungeon marks");
        fixture.check(facade.wire_groups ==
                          List<List<Vec2I>>{{implicit_position, explicit_position},
                                            {implicit_position},
                                            {explicit_position}},
                      "keep global wire order and preserve the two part-local groups separately");
        RectF const vehicle_area({12.0f, 16.0f}, {24.0f, 32.0f});
        auto vehicles = (*world)->query<Vehicle>(vehicle_area);
        if (!checked(vehicles, "query first-build writer vehicles") ||
            !fixture.check(vehicles->size() == 1, "place exactly one vehicle"))
            return;
        auto const& vehicle = (*vehicles)[0];
        fixture.check(vehicle->position() == vehicle_position &&
                          vehicle->dynamic_config().get("writerProbe") == payload,
                      "place the vehicle with its original position and nested payload");

        writer.reset();
        for (auto position : {implicit_position, explicit_position, next_position})
            if (!checked(facade.set_dungeon_id_at(position, baseline_id),
                         "set post-flush world dungeon mark"))
                return;
        writer.mark_position(next_position);
        writer.finish_part();
        auto next_flush = writer.flush();
        if (!checked(next_flush, "flush reused writer"))
            return;
        fixture.check(*next_flush == List<RectI>{RectI(next_position, next_position)},
                      "return only the bounds of the reused writer's build");
        for (auto position : {implicit_position, explicit_position, next_position})
            fixture.check(facade.get_dungeon_id_at(position) == baseline_id,
                          "do not replay dungeon marks or retain implicit marking on reuse");
        auto next_vehicles = (*world)->query<Vehicle>(vehicle_area);
        fixture.check(next_vehicles && next_vehicles->size() == 1 && (*next_vehicles)[0] == vehicle,
                      "do not replay the vehicle on reuse");
        fixture.check(facade.wire_groups.size() == 3, "do not replay wire groups on reuse");

        writer.reset();
        auto materials = (*root)->material_database();
        if (!checked(materials, "load materials for writer failure"))
            return;
        auto dirt = (*materials)->material_id("dirt");
        if (!checked(dirt, "get dirt material"))
            return;
        if (!checked(facade.set_foreground_material(next_position, EMPTY_MATERIAL_ID, 0, 0),
                     "clear the test tile before staging"))
            return;
        writer.set_foreground_material(next_position, *dirt, 0, 0);
        writer.set_dungeon_id(next_position, explicit_id);
        writer.place_vehicle(vehicle_position, "missing-dungeon-writer-vehicle", JsonObject{});
        writer.finish_part();
        auto failed = writer.flush();
        fixture.check(!failed && std::string_view(failed.error().what())
                                     .contains("missing-dungeon-writer-vehicle"),
                      "report the real vehicle placement failure");
        writer.reset();
        auto written = (*world)->get_server_tile(next_position);
        fixture.check(written && written->get().foreground == *dirt &&
                          written->get().dungeonId == baseline_id,
                      "retain the foreground applied before the failed vehicle, but not the mark "
                      "that would have followed it");
        auto empty_flush = writer.flush();
        fixture.check(empty_flush && empty_flush->empty(),
                      "discard the failed build's remaining staging");
    });

const GameTestRegistration writer_edges(
    "DungeonWriterTest", "BiomeNeighborsAndSurfaceExtensionHandleCoordinateLimits",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(storage.has_value(), "create writer edge world storage"))
            return;
        auto world = WorldServer::create(root, Vec2U{128, 128}, *storage);
        if (!fixture.check(world.has_value(), "create writer edge world"))
            return;
        auto close_world = make_scope_exit(
            [&] { fixture.check((*world)->close().has_value(), "close writer edge world"); });
        TracingDungeonWorld facade(**world);
        constexpr int low = std::numeric_limits<int>::min();
        constexpr int high = std::numeric_limits<int>::max();

        DungeonGeneratorWriter writer(root, facade, {}, {});
        DungeonGeneratorWriter const& view = writer;
        Vec2I const top{3, high}, bottom{3, low};
        fixture.check(!view.needs_foreground_biome_mod(top) &&
                          !view.needs_background_biome_mod(top),
                      "untouched cells request no biome mods");
        for (auto position : {top, bottom}) {
            writer.set_foreground_material(position, BIOME_MATERIAL_ID, 0, 0);
            writer.set_background_material(position, BIOME_MATERIAL_ID, 0, 0);
        }
        fixture.check(view.needs_foreground_biome_mod(top) && view.needs_background_biome_mod(top),
                      "the top coordinate has no upper neighbor, even if the bottom coordinate is "
                      "occupied");
        Vec2I const above_bottom{3, low + 1};
        writer.set_foreground_material(above_bottom, BIOME_MATERIAL_ID, 0, 0);
        fixture.check(!view.needs_foreground_biome_mod(bottom) &&
                          !view.needs_background_biome_mod(bottom),
                      "foreground above a low coordinate blocks both surface mods");
        writer.set_foreground_material(above_bottom, EMPTY_MATERIAL_ID, 0, 0);
        writer.set_background_material(above_bottom, BIOME_MATERIAL_ID, 0, 0);
        fixture.check(view.needs_foreground_biome_mod(bottom) &&
                          !view.needs_background_biome_mod(bottom),
                      "background alone blocks only the background surface mod");
        writer.set_background_material(above_bottom, EMPTY_MATERIAL_ID, 0, 0);
        fixture.check(view.needs_foreground_biome_mod(bottom) &&
                          view.needs_background_biome_mod(bottom),
                      "explicitly empty layers leave both surfaces exposed");

        for (auto [part_top, extension] : {std::pair{20, high}, std::pair{-20, low}}) {
            DungeonGeneratorWriter terrain_writer(root, facade, -30, extension);
            int part_bottom = part_top - 4;
            terrain_writer.mark_position(Vec2I{12, part_bottom});
            terrain_writer.mark_position(Vec2I{17, part_top});
            terrain_writer.finish_part();
            facade.space_bounds.clear();
            auto flushed = terrain_writer.flush();
            if (!fixture.check(flushed && facade.space_bounds.size() == 1,
                               "flush one space polygon for the part above its surface"))
                return;
            float extended = static_cast<float>(std::int64_t{part_top} + extension);
            float base = static_cast<float>(part_bottom);
            fixture.check(facade.space_bounds[0] == RectF({12.0f, std::min(base, extended)},
                                                          {17.0f, std::max(base, extended)}),
                          "the space polygon uses the widened surface extension without wrapping");
        }
    });

const GameTestRegistration micro_dungeon_anchor(
    "DungeonTmxTest", "MicroDungeonAnchorShiftOrderForceAndReentry", [](GameTest& fixture) {
        auto checked = [&](auto const& result, std::string_view action) {
            return fixture.check(bool(result), result ? action : result.error().what());
        };
        auto directory = File::temporary_directory(fixture.root().random());
        if (!checked(directory, "create microdungeon test directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove microdungeon test directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!checked(File::create_directory(overlay), "create microdungeon asset overlay"))
            return;
        auto put = [&](String const& name, String const& text) {
            return checked(File::write_file(text, File::relative_to(overlay, name)), name.utf8());
        };
        String const name = "micro_anchor_probe";
        if (!put("micro_anchor_probe.dungeon", R"({
      "metadata":{"name":"micro_anchor_probe","species":"human","anchor":["anchor"]},
      "parts":[{"name":"anchor","rules":[],"def":["tmx","micro_anchor_probe.json"]}]
    })") ||
            !put("micro_anchor_probe_tiles.json",
                 R"({"tilecount":1,"tileproperties":{"0":{"front":"dirt"}}})") ||
            !put("micro_anchor_probe.json", R"({
      "width":2,"height":2,"tilewidth":8,"tileheight":8,"tilesets":[{"source":"/micro_anchor_probe_tiles.json","firstgid":1}],
      "layers":[{"type":"tilelayer","name":"front","x":1,"y":1,"width":1,"height":1,"data":[1]}]
    })"))
            return;

        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile.reset();
        settings.logDirectory.reset();
        settings.logFile.reset();
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!checked(root, "load root with microdungeon fixture"))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!checked(storage, "create temporary world storage"))
            return;
        auto world = WorldServer::create(**root, Vec2U{128, 128}, *storage);
        if (!checked(world, "create empty test world"))
            return;
        auto close_world =
            make_scope_exit([&] { checked((*world)->close(), "close microdungeon test world"); });
        if (!checked((*world)->generate_region(RectI::with_size({126, 16}, {6, 12})),
                     "generate tiles across the seam"))
            return;

        MicroDungeonFactory factory(**root);
        TracingDungeonWorld facade(**world);
        Vec2I const position{0, 22};
        // The painted tile is at local (1,0), the anchor point is (1,2).
        RectI const bounds({-1, 17}, {0, 24});
        auto generate = [&](RectI const& area, bool force = false) {
            return factory.generate(area, name, position, 43, 0.0f, facade, force);
        };

        facade.failing_probe = Vec2I{0, 20};
        auto failed = generate(bounds);
        fixture.check(!failed && std::string_view(failed.error().what()).contains(name.utf8()),
                      "probe failure retains dungeon name");
        fixture.check(facade.probes == std::vector<Vec2I>{{0, 20}} && facade.marked_regions.empty(),
                      "probe error stops before drawing or trying another shift");
        facade.failing_probe.reset();
        facade.probes.clear();

        constexpr DungeonId occupied_id = 41;
        for (int y = 18; y <= 23; ++y)
            if (!checked(facade.set_dungeon_id_at({0, y}, occupied_id), "mark occupied trial tile"))
                return;
        bool reentered = false;
        facade.on_probe = [&] {
            auto nested = generate(bounds, true);
            fixture.check(!nested &&
                              std::string_view(nested.error().what()).contains("Not reentrant."),
                          "reject a nested force attempt on the same factory");
            reentered = true;
        };
        auto shifted = generate(bounds);
        if (!checked(shifted, "place the shifted microdungeon") ||
            !fixture.check(shifted->has_value(), "find a free trial"))
            return;
        fixture.check(reentered, "exercise factory reentry during the facade probe");
        fixture.check(facade.probes == std::vector<Vec2I>{{0, 20},
                                                          {0, 21},
                                                          {0, 22},
                                                          {0, 23},
                                                          {0, 19},
                                                          {0, 18},
                                                          {0, 17},
                                                          {0, 17}},
                      "visit 0,+1,+2,+3,-1,-2,-3; only the winning shift reaches tile rules");
        auto check_placement = [&](DungeonBuildResult const& result, Vec2I tile_position) {
            fixture.check(result.modifiedTiles.size() == 1 &&
                              result.modifiedTiles.contains(tile_position),
                          "return the one painted tile");
            fixture.check(result.bounds == List<RectI>{RectI(tile_position, tile_position)} &&
                              facade.marked_regions == result.bounds,
                          "flush the exact region once before returning it");
            auto tile = (*world)->get_server_tile(tile_position);
            if (checked(tile, "read painted server tile"))
                fixture.check(tile->get().dungeonId == BIOME_MICRO_DUNGEON_ID,
                              "write the biome dungeon ID");
        };
        check_placement(**shifted, {0, 17});

        facade.marked_regions.clear();
        facade.probes.clear();
        RectI const unrelated_bounds({4, 4}, {4, 4});
        auto skipped = generate(unrelated_bounds);
        fixture.check(skipped && !*skipped && facade.probes.empty() &&
                          facade.marked_regions.empty(),
                      "reject out-of-bounds trials without querying the world");
        auto forced = generate(unrelated_bounds, true);
        if (!checked(forced, "force microdungeon placement") ||
            !fixture.check(forced->has_value(), "force placement ignores bounds and occupation"))
            return;
        fixture.check(facade.probes.empty(), "force does not query any candidate or tile rule");
        check_placement(**forced, {0, 20});

        facade.marked_regions.clear();
        auto overflow = factory.generate(RectI::inf(), name, {std::numeric_limits<int>::max(), 22},
                                         43, 0.0f, facade, true);
        fixture.check(!overflow && facade.probes.empty() && facade.marked_regions.empty(),
                      "reject an unrepresentable exclusive part bound before writing");
    });
}  // namespace
