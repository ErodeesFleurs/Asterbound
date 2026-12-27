import std;
import star.algorithm;
import star.biome;
import star.collision_block;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.liquid_types;
import star.list;
import star.map;
import star.material_database;
import star.material_types;
import star.ordered_map;
import star.random;
import star.rect;
import star.root;
import star.string;
import star.vector;
import star.dungeon_generator;
import star.dungeon_placement;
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
    auto settings = private_root_settings(fixture.root_settings(), directory);
    settings.assetDirectories.clear();
    settings.assetSources = {overlay};
    settings.mixRandomEntropy = false;
    return Root::create(std::move(settings));
}

const GameTestRegistration TMX_READER(
    "DungeonTmxTest", "OrderedObjectCoordinatesCodecsAndMultiMapStop", [](GameTest& fixture) {
        TestDirectory dir(fixture.root().random());
        ASSERT_TRUE(dir);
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

const GameTestRegistration SPARSE_TMX_GIDS(
    "DungeonTmxTest", "SparseGidsRespectLayerFallbackOverlapAndBounds", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

        constexpr auto MAX_RAW_GID = std::numeric_limits<std::uint32_t>::max();
        constexpr auto MAX_GID = MAX_RAW_GID & ~static_cast<std::uint32_t>(TileFlip::AllBits);
        auto tileset = [](String const& source, std::int64_t firstGid) {
            return JsonObject{{"source", source}, {"firstgid", firstGid}};
        };
        JsonArray const data{1, 2, 3, 4, std::int64_t{MAX_GID} - 1, std::int64_t{MAX_RAW_GID}};
        auto map =
            TmxMap::create(**root, JsonObject{
                                       {"width", 3},
                                       {"height", 2},
                                       {"tilewidth", 8},
                                       {"tileheight", 8},
                                       {"tilesets", JsonArray{tileset("/base.json", 1),
                                                              tileset("/overlap.json", 2),
                                                              tileset("/last.json", MAX_GID)}},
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
        auto zeroFront = tilesets.get_tile(0, TileLayer::Foreground);
        auto zeroBack = tilesets.get_tile(0, TileLayer::Background);
        fixture.check(zeroFront && zeroFront->get().brushes.empty() && zeroBack &&
                          zeroBack->get().properties.get<bool>("clear") == true,
                      "an unassigned zero GID has the same layer-specific fallbacks");
        fixture.check(!tilesets.get_tile(MAX_GID + 1, TileLayer::Foreground),
                      "an out-of-range GID is not a hole");

        auto zeroTileset = TmxTilesets::create(**root, JsonArray{tileset("/last.json", 0)});
        if (!fixture.check(zeroTileset.has_value(), "allow zero as an explicit firstgid"))
            return;
        auto assignedZero = zeroTileset->get_tile(0, TileLayer::Foreground);
        fixture.check(assignedZero && assignedZero->get().connector &&
                          assignedZero->get().connector->value == "max",
                      "an explicitly assigned zero GID keeps its tile");
        auto pastEnd = zeroTileset->get_tile(1, TileLayer::Background);
        fixture
            .check(!pastEnd,
                   "a GID immediately above the last range is rejected, even below the mask limit");
        fixture.check(!TmxTilesets::create(**root, JsonArray{tileset("/base.json", MAX_GID)}),
                      "reject a legal firstgid whose range endpoint overflows the GID domain");
        fixture.check(!TmxTilesets::create(**root, JsonArray{tileset("/last.json",
                                                                     std::int64_t{MAX_GID} + 1)}),
                      "reject a firstgid that occupies a flip bit");
        fixture.check(!TmxObject::create(**root, {},
                                         JsonObject{{"id", 1},
                                                    {"x", 0},
                                                    {"y", 0},
                                                    {"gid", std::int64_t{MAX_RAW_GID} + 2}},
                                         tilesets),
                      "reject a raw object GID above uint32 rather than narrowing it to the valid "
                      "GID 1");
    });

const GameTestRegistration TMX_GID_WIDTHS(
    "DungeonTmxTest", "WideLayerGidsKeepPrefixesAndDeferMissingTilesUntilVisited",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = tmx_test_root(
            fixture, *directory,
            {{"low.json",
              R"({"tilecount":2,"tileproperties":{"0":{"connector":"a"},"1":{"connector":"b"}}})"},
             {"high.json",
              R"({"tilecount":2,"tileproperties":{"0":{"connector":"c"},"1":{"connector":"d"}}})"}});
        ASSERT_TRUE(root) << root.error().what();
        auto definition = Json::parse_json(R"({
          "width":5,"height":1,"tilewidth":8,"tileheight":8,
          "tilesets":[{"source":"/low.json","firstgid":255},{"source":"/high.json","firstgid":65535}],
          "layers":[
            {"type":"tilelayer","name":"front","x":-3,"width":3,"height":1,"data":[255,3758096640,65535]},
            {"type":"tilelayer","name":"front","x":-3,"y":-2,"width":5,"height":1,
             "data":[255,256,65535,3758161920,65537]}
          ]
        })");
        ASSERT_TRUE(definition) << definition.error().what();
        auto map = TmxMap::create(**root, *definition);
        ASSERT_TRUE(map) << map.error().what();

        using Event = std::pair<Vec2I, String>;
        std::vector<Event> events;
        auto collect = [&](Vec2I pos, Tile const& tile) {
            events.emplace_back(pos, tile.connector ? tile.connector->value : String{});
            return false;
        };
        std::vector<Event> const prefix{{{-3, 0}, "a"}, {{-2, 0}, "b"}, {{-1, 0}, "c"},
                                        {{-3, 2}, "a"}, {{-2, 2}, "b"}, {{-1, 2}, "c"},
                                        {{0, 2}, "d"}};
        auto stop = map->for_each_tile([&](Vec2I pos, Tile const& tile) {
            collect(pos, tile);
            return pos == Vec2I(0, 2);
        });
        ASSERT_EQ(stop, true);
        EXPECT_EQ(events, prefix);
        events.clear();
        EXPECT_FALSE(map->for_each_tile(collect));
        EXPECT_EQ(events, prefix);
        events.clear();
        for (auto const& event : prefix)
            ASSERT_EQ(map->for_each_tile_at(event.first, collect), false);
        EXPECT_FALSE(map->for_each_tile_at({1, 2}, collect));
        EXPECT_EQ(events, prefix);
        auto const& layer = map->tile_layers().back();
        auto direct = layer.get_tile(map->tilesets(), {0, -2});
        ASSERT_TRUE(direct && direct->get().connector);
        EXPECT_EQ(direct->get().connector->value, String("d"));
        EXPECT_FALSE(layer.get_tile(map->tilesets(), {1, -2}));
    });

const GameTestRegistration SHARED_TMX_LAYOUTS(
    "DungeonTmxTest", "ConcurrentLayoutsRespectSourceOrderOffsetsAndMapLifetime",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = tmx_test_root(
            fixture, *directory,
            {{"a.json", R"({"tilecount":1,"tileproperties":{"0":{"connector":"a"}}})"},
             {"b.json", R"({"tilecount":1,"tileproperties":{"0":{"connector":"b"}}})"}});
        ASSERT_TRUE(root) << root.error().what();
        auto cache = std::make_shared<TmxTilesets::Cache>();
        auto load = [&](int gid, int x, bool reverse) {
            JsonArray sources{
                JsonObject{{"source", reverse ? "/b.json" : "/a.json"}, {"firstgid", gid}},
                JsonObject{{"source", reverse ? "/a.json" : "/b.json"}, {"firstgid", gid}}};
            Json layer = JsonObject{{"type", "tilelayer"}, {"name", "front"}, {"x", x},
                                    {"width", 1}, {"height", 1}, {"data", JsonArray{gid}}};
            return TmxMap::create(**root,
                                  JsonObject{{"width", 2}, {"height", 1}, {"tilewidth", 8},
                                             {"tileheight", 8}, {"tilesets", std::move(sources)},
                                             {"layers", JsonArray{std::move(layer)}}},
                                  cache);
        };
        auto reversed = load(1, 0, true);
        ASSERT_TRUE(reversed) << reversed.error().what();
        std::barrier start(2);
        auto parallel = [&](int x) {
            start.arrive_and_wait();
            return load(1, x, false);
        };
        auto other = std::async(std::launch::async, parallel, 1);
        auto left = parallel(0);
        auto right = other.get();
        ASSERT_TRUE(left) << left.error().what();
        ASSERT_TRUE(right) << right.error().what();
        EXPECT_EQ(std::addressof(left->tilesets()), std::addressof(right->tilesets()));

        auto matches = [](TmxMap const& map, int x, String const& connector) {
            return map.for_each_tile([&](Vec2I pos, Tile const& tile) {
                return pos == Vec2I(x, 0) && tile.connector && tile.connector->value == connector;
            }) == true;
        };
        // Churn the same tilesets through different offsets while holding the old maps.
        for (int gid = 2; gid <= 100; ++gid) {
            auto shifted = load(gid, 0, false);
            ASSERT_TRUE(shifted) << shifted.error().what();
            ASSERT_TRUE(matches(*shifted, 0, "b"));
        }
        cache.reset();
        EXPECT_TRUE(matches(*left, 0, "b"));
        EXPECT_TRUE(matches(*right, 1, "b"));
        EXPECT_TRUE(matches(*reversed, 0, "a"));
    });

const GameTestRegistration TMX_PROPERTY_PRECEDENCE(
    "DungeonTmxTest", "InheritMixedPropertyFormsAndPreserveWideWireId", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        auto checkStagehand = [&](TmxObject const& object, String const& connector,
                                  Json const& area, std::string_view message) {
            auto const& tile = object.tile();
            fixture.check(object.kind() == ObjectKind::Stagehand && tile.connector &&
                              tile.connector->value == connector &&
                              tile.properties.get<Json>("broadcastArea") == area &&
                              !tile.brushes.empty(),
                          message);
        };
        checkStagehand(objects[0], "object", JsonArray{1, 2, 3, 4},
                       "the last duplicate object property wins over tile, group, and computed "
                       "properties");
        checkStagehand(objects[1], "tile", JsonArray{2, 3, 4, 5},
                       "tile properties win over group and computed properties");
        checkStagehand(objects[2], "group", JsonArray{3, 4, 5, 6},
                       "group properties win over computed properties");
        auto const& objectWire = objects[3].tile().properties;
        auto const& groupWire = objects[4].tile().properties;
        fixture.check(objectWire.get<String>("wire") == String("object-wire") &&
                          objectWire.get<bool>("local") == false,
                      "an object's wire and inherited local flag take priority over polyline "
                      "defaults");
        fixture.check(groupWire.get<String>("wire") == String("group-wire") &&
                          groupWire.get<bool>("local") == false,
                      "the array-form group overrides both computed wire properties");
        auto const& wideWire = groups[1].objects()[0].tile();
        fixture.check(wideWire.connector && wideWire.connector->value == "wire" &&
                          wideWire.properties.get<String>("wire") ==
                              String("_polylineWire4294967297") &&
                          wideWire.properties.get<bool>("local") == false &&
                          wideWire.brushes.size() == 1,
                      "inherit dictionary group properties and preserve the complete wire ID "
                      "without overriding the array-form local flag");
    });

const GameTestRegistration TILESET_PROPERTY_DEFAULTS(
    "DungeonTmxTest", "NullEntryInheritsDefaultsButAnUnassignedIdStaysEmpty",
    [](GameTest& fixture) {
        auto create = [&](Json entry) {
            return tiled::Tileset::create(fixture.root(),
                                          JsonObject{{"tilecount", 2},
                                                     {"properties", JsonObject{}},
                                                     {"tileproperties",
                                                      JsonObject{{"0", std::move(entry)}}}});
        };
        auto set = create(Json{});
        ASSERT_TRUE(set) << set.error().what();
        auto const& back = (*set)->tiles(TileLayer::Background);
        auto const& front = (*set)->tiles(TileLayer::Foreground);
        ASSERT_TRUE(back[0] && front[0]);
        EXPECT_EQ(back[0]->properties.get<bool>("clear"), true);
        auto clear = front[0]->properties.opt<bool>("clear");
        ASSERT_TRUE(clear) << clear.error().what();
        EXPECT_FALSE(*clear);
        EXPECT_EQ(back[0]->brushes.size(), 1u);
        EXPECT_TRUE(front[0]->brushes.empty());
        EXPECT_FALSE(front[1] || back[1]);

        auto explicitClear = create(JsonObject{{"layer", "back"}, {"clear", Json{}}});
        ASSERT_TRUE(explicitClear) << explicitClear.error().what();
        auto const& overridden = (*explicitClear)->tiles(TileLayer::Foreground)[0];
        ASSERT_TRUE(overridden);
        EXPECT_EQ(overridden->properties.get<String>("layer"), String("back"));
        EXPECT_TRUE(overridden->brushes.empty());
        EXPECT_FALSE(create(JsonObject{{"object", "example"}, {"tilesetDirection", Json{}}}));
        EXPECT_FALSE(create(JsonObject{{"object", "example"}, {"parameters", Json{}}}));
        // Encoded parameters use document parsing (an object or array, not a scalar).
        auto scalar = create(JsonObject{{"object", "example"}, {"parameters", "null"}});
        ASSERT_FALSE(scalar);
        EXPECT_TRUE(scalar.error().is<JsonParsingException>());
        EXPECT_TRUE(create(JsonObject{{"object", "example"}, {"parameters", "{}"}}));
    });

const GameTestRegistration TMX_STAGEHAND_CENTERS(
    "DungeonTmxTest", "StagehandCentersUseExactSignedRounding", [](GameTest& fixture) {
        constexpr int LOW = std::numeric_limits<int>::min();
        constexpr int HIGH = std::numeric_limits<int>::max();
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
                                                                stagehand(2, HIGH - 3, HIGH - 4),
                                                                stagehand(3, LOW, LOW + 31)}}}}},
                           });
        if (!fixture.check(map.has_value(),
                           map ? "build map with signed Stagehand bounds" : map.error().what()))
            return;
        std::vector<Vec2I> const expected{{-2, 15}, {HIGH - 2, 14 - HIGH}, {LOW + 2, HIGH - 20}};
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
        Json const negativeArea = JsonArray{-2, -2, 1, 1};
        Json const positiveArea = JsonArray{-1, -1, 2, 2};
        fixture.check(objects[0].tile().properties.get<Json>("broadcastArea") == negativeArea &&
                          objects[1].tile().properties.get<Json>("broadcastArea") == positiveArea &&
                          objects[2].tile().properties.get<Json>("broadcastArea") == negativeArea,
                      "compute broadcast bounds relative to the exact truncated midpoint on both "
                      "axes");
    });

const GameTestRegistration BRUSH_BOUNDARIES(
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

const GameTestRegistration SURFACE_LAYERS(
    "DungeonTmxTest", "PaintAndResolveSurfaceLayersWithoutChangingOverrides",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto sand = (*materials)->material_id("sand");
        auto grass = (*materials)->mod_id("grass");
        ASSERT_TRUE(dirt && sand && grass);
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ASSERT_TRUE((*world)->generate_region(RectI::with_size({120, 12}, {10, 6})));

        DungeonGeneratorWorld facade(**world, false);
        DungeonGeneratorWriter writer(root, facade, {}, {});
        constexpr std::array PLACEHOLDERS{BIOME_MATERIAL_ID,  BIOME1_MATERIAL_ID,
                                          BIOME2_MATERIAL_ID, BIOME3_MATERIAL_ID,
                                          BIOME4_MATERIAL_ID, BIOME5_MATERIAL_ID};
        for (int variant = 0; variant < static_cast<int>(PLACEHOLDERS.size()); ++variant) {
            auto front =
                variant == 0
                    ? Brush::parse(root, JsonArray{"surface"})
                    : Brush::parse(root, JsonArray{"surface", JsonObject{{"variant", variant}}});
            ASSERT_TRUE(front) << front.error().what();
            JsonObject backProperties{{"clear", "false"}, {"surface", format("{}", 5 - variant)}};
            if (variant % 2 == 0)
                backProperties["mod"] = "grass";
            auto back =
                tiled::Tile::create(root, tiled::Properties(backProperties), TileLayer::Background);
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
        Vec2I tintedPos(122, 15);
        ASSERT_TRUE((*tinted)->place(tintedPos, Phase::WallPhase, writer));
        ASSERT_TRUE(writer.flush());

        Biome withSubBlocks;
        withSubBlocks.mainBlock = *dirt;
        withSubBlocks.materialHueShift = 191;
        withSubBlocks.subBlocks = {EMPTY_MATERIAL_ID, *sand};
        auto withSubBlocksJson = withSubBlocks.to_json();
        ASSERT_TRUE(withSubBlocksJson) << withSubBlocksJson.error().what();
        withSubBlocks.subBlocks.clear();
        auto withoutSubBlocksJson = withSubBlocks.to_json();
        ASSERT_TRUE(withoutSubBlocksJson) << withoutSubBlocksJson.error().what();
        auto layout =
            WorldLayout::create(root, JsonObject{{"worldSize", JsonArray{128, 128}},
                                                 {"biomes", JsonArray{*withSubBlocksJson,
                                                                      *withoutSubBlocksJson}},
                                                 {"terrainSelectors", JsonArray{}},
                                                 {"layers", JsonArray{}},
                                                 {"regionBlending", 0},
                                                 {"playerStartSearchRegions", JsonArray{}}});
        ASSERT_TRUE(layout) << layout.error().what();
        (*world)->world_template()->set_world_layout(*layout);
        auto clearLayout =
            make_scope_exit([&] { (*world)->world_template()->set_world_layout({}); });
        WorldGenerator generator(**world);
        MaterialId missing = 1;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        if (!fixture.check(is_real_material(missing), "find an unregistered real material"))
            return;
        ServerTile retryTile;
        retryTile.blockBiomeIndex = 1;
        retryTile.foreground = missing;
        retryTile.background = BIOME_MATERIAL_ID;
        retryTile.backgroundHueShift = 37;
        if (!fixture.check(!generator.replace_biome_blocks(retryTile) &&
                               retryTile.background == BIOME_MATERIAL_ID &&
                               retryTile.backgroundHueShift == 37,
                           "a collision lookup error must not partially resolve the background"))
            return;
        retryTile.foreground = *dirt;
        if (!fixture.check(generator.replace_biome_blocks(retryTile) &&
                               retryTile.background == *dirt && retryTile.backgroundHueShift == 191,
                           "retry resolves the original placeholder and hue"))
            return;

        auto tintedTile = (*world)->get_server_tile(tintedPos);
        ASSERT_TRUE(tintedTile) << tintedTile.error().what();
        EXPECT_EQ(tintedTile->get().foreground, *dirt);
        EXPECT_EQ(tintedTile->get().foregroundHueShift, 225);
        EXPECT_EQ(tintedTile->get().foregroundColorVariant, 7);
        EXPECT_EQ(tintedTile->get().foregroundMod, *grass);
        EXPECT_EQ(tintedTile->get().foregroundModHueShift, 63);

        std::array<MaterialId, 6> expected{*dirt, EMPTY_MATERIAL_ID, *sand, EMPTY_MATERIAL_ID,
                                           *sand, EMPTY_MATERIAL_ID};
        for (std::size_t index = 0; index < PLACEHOLDERS.size(); ++index) {
            SCOPED_TRACE(index);
            auto painted = (*world)->get_server_tile(Vec2I(122 + static_cast<int>(index), 14));
            ASSERT_TRUE(painted) << painted.error().what();
            auto original = painted->get();
            auto reverse = PLACEHOLDERS.size() - 1 - index;
            auto const backgroundMod = index % 2 == 0 ? *grass : BIOME_MOD_ID;
            EXPECT_EQ(original.foreground, PLACEHOLDERS[index]);
            EXPECT_EQ(original.background, PLACEHOLDERS[reverse]);
            EXPECT_EQ(original.foregroundHueShift, 0);
            EXPECT_EQ(original.backgroundHueShift, 0);
            EXPECT_EQ(original.foregroundMod, BIOME_MOD_ID);
            EXPECT_EQ(original.backgroundMod, backgroundMod);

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
            EXPECT_EQ(tile.backgroundMod, backgroundMod);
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

const GameTestRegistration STABLE_BRUSH_ORDER(
    "DungeonTmxTest", "StableBrushesKeepLayerOrderAndFailureBoundary", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root =
            tmx_test_root(fixture, *directory,
                          {
                              {"implicit.json", R"({"tilecount":1,"tileproperties":{"0":{
                    "npc":"human","monster":"poptop","seed":"stable",
                    "worldGenMustContainAir":"","worldGenMustContainSolid":"",
                    "connectDirection":"ignored-without-connector"
                }}})"},
                              {"explicit.json", R"({"tilecount":1,"tileproperties":{"0":{
                    "layer":"front","npc":"human","monster":"poptop","seed":"stable",
                    "worldGenMustContainAir":"","worldGenMustContainSolid":""
                }}})"},
                              {"invalid-surface.json", R"({"tilecount":1,"tileproperties":{"0":{
                    "npc":"human","monster":"poptop","seed":"stable",
                    "surface":"bad-variant","liquid":false
                }}})"},
                              {"invalid-npc.json", R"({"tilecount":1,"tileproperties":{"0":{
                    "npc":"human","monster":"poptop","seed":"stable","typeName":null,
                    "surface":"bad-variant"
                }}})"},
                              {"invalid-layer.json", R"({"tilecount":1,"tileproperties":{"0":{
                    "layer":null,"npc":"human","monster":"poptop","seed":"stable"
                }}})"},
                          });
        ASSERT_TRUE(root) << root.error().what();
        // Asset discovery is outside the checked construction RNG boundary.
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto load = [&](String const& source) {
            return TmxTilesets::create(**root,
                                       JsonArray{JsonObject{{"source", source}, {"firstgid", 1}}});
        };
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(fixture.root(), Vec2U{128, 128}, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });

        class SpawnTracingWorld final : public DungeonGeneratorWorld {
        public:
            explicit SpawnTracingWorld(WorldServer& world) : DungeonGeneratorWorld(world, false) {}

            std::expected<void, StarException> spawn_npc(Vec2F const& position,
                                                         Json const& definition) override {
                spawns.emplace(position.x(), definition);
                return {};
            }

            std::expected<bool, StarException> check_open(Vec2I const&, TileLayer layer) override {
                ruleChecks.emplace_back(false, layer);
                return true;
            }

            std::expected<bool, StarException> check_solid(Vec2I const&, TileLayer layer) override {
                ruleChecks.emplace_back(true, layer);
                return true;
            }

            std::map<float, Json> spawns;
            std::vector<std::pair<bool, TileLayer>> ruleChecks;
        };

        constexpr std::uint64_t SEED = 541;
        auto& random = (*root)->random();
        for (bool explicitLayer : {false, true}) {
            SCOPED_TRACE(explicitLayer);
            random.seed(SEED);
            RandomSource expected(SEED);
            auto tiles = load(explicitLayer ? "/explicit.json" : "/implicit.json");
            ASSERT_TRUE(tiles) << tiles.error().what();
            std::array const seeds{expected.next_u64(), expected.next_u64(), expected.next_u64(),
                                   expected.next_u64()};
            EXPECT_EQ(random.next_u64(), expected.next_u64());

            SpawnTracingWorld facade(**world);
            DungeonGeneratorWriter writer(**root, facade, {}, {});
            Vec2I position{1, 16};
            for (auto layer : {TileLayer::Background, TileLayer::Foreground}) {
                auto tile = tiles->get_tile(1, layer);
                ASSERT_TRUE(tile) << tile.error().what();
                auto const effective = explicitLayer ? TileLayer::Foreground : layer;
                bool const back = effective == TileLayer::Background;
                EXPECT_EQ(tile->get().properties.get<String>("layer"),
                          back ? String("back") : String("front"));
                auto clear = tile->get().properties.opt<bool>("clear");
                ASSERT_TRUE(clear) << clear.error().what();
                EXPECT_EQ(*clear, back ? std::optional{true} : std::optional<bool>{});
                EXPECT_EQ(tile->get().brushes.size(), back ? 3u : 2u);
                ASSERT_EQ(tile->get().rules.size(), 2u);
                for (auto const& rule : tile->get().rules) {
                    auto requirement = rule->placement_requirement();
                    ASSERT_TRUE(requirement);
                    EXPECT_EQ(requirement->matches(position, writer), true);
                }
                ASSERT_EQ(facade.ruleChecks.size(), 2u);
                EXPECT_EQ(facade.ruleChecks[0], std::pair(false, effective));
                EXPECT_EQ(facade.ruleChecks[1], std::pair(true, effective));
                facade.ruleChecks.clear();

                // One position per brush: the writer keeps only the last spawn at a position.
                for (auto const& brush : tile->get().brushes) {
                    ASSERT_TRUE(brush->paint(position, Phase::NpcPhase, writer));
                    ++position[0];
                }
                expected.uniform_uint(0);  // Paint samples the NPC's single species.
            }
            ASSERT_TRUE(writer.flush());
            ASSERT_EQ(facade.spawns.size(), seeds.size());
            std::size_t index = 0;
            for (auto const& entry : facade.spawns) {
                auto const& spawn = entry.second;
                bool const npc = index % 2 == 0;
                EXPECT_EQ(spawn.get<String>("kind"), npc ? String("npc") : String("monster"));
                EXPECT_EQ(npc ? spawn.get<String>("species") : spawn.get<String>("typeName"),
                          npc ? String("human") : String("poptop"));
                EXPECT_EQ(spawn.get("seed"), Json(seeds[index++]));
            }
            EXPECT_EQ(random.next_u64(), expected.next_u64());
        }

        auto checkFailure = [&](String const& path, std::string_view message, int draws) {
            SCOPED_TRACE(path.utf8());
            random.seed(SEED);
            RandomSource expected(SEED);
            for (int draw = 0; draw < draws; ++draw)
                expected.next_u64();
            auto failed = load(path);
            ASSERT_FALSE(failed);
            auto const error = std::string_view(failed.error().what());
            EXPECT_TRUE(error.contains(path.utf8())) << error;
            EXPECT_TRUE(error.contains(message)) << error;
            EXPECT_EQ(random.next_u64(), expected.next_u64());
        };
        // The first tile's two stable draws are committed before surface validation fails.
        // Neither the later liquid getter nor construction of the foreground tile runs.
        checkFailure("/invalid-surface.json", "Reading Tiled property 'surface'", 2);
        checkFailure("/invalid-npc.json", "to string", 0);
        checkFailure("/invalid-layer.json", "to string", 0);
    });

class TracingDungeonWorld final : public DungeonGeneratorWorld {
public:
    explicit TracingDungeonWorld(WorldServer& world) : DungeonGeneratorWorld(world, false) {}

    std::expected<DungeonId, StarException> get_dungeon_id_at(Vec2I const& position) override {
        probes.push_back(position);
        if (auto callback = std::exchange(onProbe, {}))
            callback();
        if (position == failingProbe)
            return std::unexpected(StarException("Microdungeon tile probe failed"));
        return DungeonGeneratorWorld::get_dungeon_id_at(position);
    }

    std::expected<void, StarException> mark_region(RectI const& region) override {
        markedRegions.push_back(region);
        return DungeonGeneratorWorld::mark_region(region);
    }

    std::expected<void, StarException> mark_space(PolyF const& region) override {
        spaceBounds.push_back(region.bounding_box());
        return DungeonGeneratorWorld::mark_space(region);
    }

    std::expected<void, StarException> connect_wire_group(List<Vec2I> const& positions) override {
        wireGroups.push_back(positions);
        return DungeonGeneratorWorld::connect_wire_group(positions);
    }

    std::vector<Vec2I> probes;
    List<RectI> markedRegions;
    List<RectF> spaceBounds;
    List<List<Vec2I>> wireGroups;
    std::function<void()> onProbe;
    std::optional<Vec2I> failingProbe;
};

const GameTestRegistration WRITER_RESET(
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

        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        if (!checked(root, "load root with writer test vehicle"))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!checked(storage, "create temporary writer world storage"))
            return;
        auto world = WorldServer::create(**root, Vec2U{128, 128}, std::move(*storage));
        if (!checked(world, "create writer test world"))
            return;
        auto closeWorld =
            make_scope_exit([&] { checked((*world)->close(), "close writer test world"); });
        if (!checked((*world)->generate_region(RectI({12, 16}, {24, 32})),
                     "generate writer test tiles"))
            return;

        TracingDungeonWorld facade(**world);
        DungeonGeneratorWriter writer(**root, facade, {}, {});
        Vec2I const implicitPosition{16, 22}, explicitPosition{17, 22}, nextPosition{18, 22};
        Vec2F const vehiclePosition{16.5f, 25.25f};
        constexpr DungeonId IMPLICIT_ID = 41, EXPLICIT_ID = 42, BASELINE_ID = 43;
        Json const payload = JsonArray{19, JsonObject{{"nested", true}}};
        writer.set_mark_dungeon_id(IMPLICIT_ID);
        writer.mark_position(implicitPosition);
        writer.set_dungeon_id(explicitPosition, EXPLICIT_ID);
        // These optional brushes must not abort the flush before the vehicle,
        // wire groups and dungeon marks are committed.
        writer.place_object(implicitPosition, "missing-dungeon-writer-object",
                            Star::Direction::Left, JsonObject{});
        writer.place_vehicle(Vec2F(implicitPosition), "missing-dungeon-writer-vehicle",
                             JsonObject{});
        writer.spawn_stagehand(Vec2F(implicitPosition),
                               JsonObject{{"type", "missing-dungeon-stagehand"}});
        writer.place_vehicle(vehiclePosition, "dungeon-writer-probe",
                             JsonObject{{"writerProbe", payload}});
        writer.request_wire(implicitPosition, "shared", true);
        writer.request_wire(implicitPosition, "global", false);
        writer.finish_part();
        writer.request_wire(explicitPosition, "shared", true);
        writer.request_wire(explicitPosition, "global", false);
        writer.finish_part();
        auto firstFlush = writer.flush();
        if (!checked(firstFlush, "flush first writer build"))
            return;
        fixture.check(facade.get_dungeon_id_at(implicitPosition) == IMPLICIT_ID &&
                          facade.get_dungeon_id_at(explicitPosition) == EXPLICIT_ID,
                      "write both implicit and explicit dungeon marks");
        fixture.check(facade.wireGroups == List<List<Vec2I>>{{implicitPosition, explicitPosition},
                                                             {implicitPosition},
                                                             {explicitPosition}},
                      "keep global wire order and preserve the two part-local groups separately");
        RectF const vehicleArea({12.0f, 16.0f}, {24.0f, 32.0f});
        auto vehicles = (*world)->query<Vehicle>(vehicleArea);
        if (!checked(vehicles, "query first-build writer vehicles") ||
            !fixture.check(vehicles->size() == 1, "place exactly one vehicle"))
            return;
        auto const& vehicle = (*vehicles)[0];
        fixture.check(vehicle->position() == vehiclePosition &&
                          vehicle->dynamic_config().get("writerProbe") == payload,
                      "place the vehicle with its original position and nested payload");

        writer.reset();
        for (auto position : {implicitPosition, explicitPosition, nextPosition})
            if (!checked(facade.set_dungeon_id_at(position, BASELINE_ID),
                         "set post-flush world dungeon mark"))
                return;
        writer.mark_position(nextPosition);
        writer.finish_part();
        auto nextFlush = writer.flush();
        if (!checked(nextFlush, "flush reused writer"))
            return;
        fixture.check(*nextFlush == List<RectI>{RectI(nextPosition, nextPosition)},
                      "return only the bounds of the reused writer's build");
        for (auto position : {implicitPosition, explicitPosition, nextPosition})
            fixture.check(facade.get_dungeon_id_at(position) == BASELINE_ID,
                          "do not replay dungeon marks or retain implicit marking on reuse");
        auto nextVehicles = (*world)->query<Vehicle>(vehicleArea);
        fixture.check(nextVehicles && nextVehicles->size() == 1 && (*nextVehicles)[0] == vehicle,
                      "do not replay the vehicle on reuse");
        fixture.check(facade.wireGroups.size() == 3, "do not replay wire groups on reuse");

        writer.reset();
        auto materials = (*root)->content().get<MaterialDatabase>();
        if (!checked(materials, "load materials for writer failure"))
            return;
        auto dirt = (*materials)->material_id("dirt");
        if (!checked(dirt, "get dirt material"))
            return;
        if (!checked(facade.set_foreground_material(nextPosition, EMPTY_MATERIAL_ID, 0, 0),
                     "clear the test tile before staging"))
            return;
        writer.set_foreground_material(nextPosition, *dirt, 0, 0);
        writer.set_dungeon_id(nextPosition, EXPLICIT_ID);
        writer.place_vehicle(vehiclePosition, "missing-dungeon-writer-vehicle",
                             JsonObject{{"uniqueId", "mission-shuttle"}});
        writer.finish_part();
        auto failed = writer.flush();
        fixture.check(!failed && std::string_view(failed.error().what())
                                     .contains("missing-dungeon-writer-vehicle"),
                      "report a missing vehicle with an explicit identity");
        writer.reset();
        auto written = (*world)->get_server_tile(nextPosition);
        fixture.check(written && written->get().foreground == *dirt &&
                          written->get().dungeonId == BASELINE_ID,
                      "retain the foreground applied before the failed vehicle, but not the mark "
                      "that would have followed it");
        auto emptyFlush = writer.flush();
        fixture.check(emptyFlush && emptyFlush->empty(),
                      "discard the failed build's remaining staging");
    });

const GameTestRegistration WRITER_BATCHES(
    "DungeonWriterTest", "BatchedLayersKeepWrappedOrderLiquidSourcesAndCollisionHalos",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto grass = (*materials)->mod_id("grass");
        ASSERT_TRUE(dirt && grass);
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U{128, 128}, std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        RectI region({-4, 24}, {12, 40});
        ASSERT_TRUE((*world)->generate_region(region));

        Vec2I const upper{-1, 35}, lower{127, 29}, source{7, 32}, blocked{8, 32};
        for (bool batch : {false, true}) {
            SCOPED_TRACE(batch);
            DungeonGeneratorWorld facade(**world, false);
            if (batch)
                facade.enable_tile_batches();
            DungeonGeneratorWriter writer(root, facade, {}, {});
            for (auto pos : {upper, lower, source, blocked}) {
                auto cell = (*world)->modify_server_tile(pos);
                ASSERT_TRUE(cell && *cell);
                auto& tile = (*cell)->get();
                tile.foreground = pos == blocked ? *dirt : EMPTY_MATERIAL_ID;
                tile.background = EMPTY_MATERIAL_ID;
                tile.foregroundMod = tile.backgroundMod = NO_MOD_ID;
                tile.foregroundModHueShift = tile.backgroundModHueShift = 0;
                tile.dungeonId = NO_DUNGEON_ID;
                tile.update_collision(pos == blocked ? CollisionKind::Block : CollisionKind::None);
                tile.liquid = pos == source ? LiquidStore::endless(1, 2.0f)
                                            : LiquidStore::filled(1, 0.75f);
            }
            ASSERT_TRUE((*world)->collision_blocks_satisfy(
                region, [](CollisionBlock const&) -> std::expected<bool, StarException> {
                    return false;
                }));

            // Two x images of the same column restart at a lower row. Both
            // runs must invalidate the neighboring sector on the far side.
            writer.set_foreground_material(upper, *dirt, 7, 1);
            writer.set_foreground_material(lower, *dirt, 8, 2);
            writer.set_foreground_material({127, 35}, *dirt, 9, 3);
            writer.set_background_material(upper, *dirt, 10, 4);
            writer.set_foreground_mod(upper, *grass, 31);
            writer.set_background_mod(upper, *grass, 42);
            writer.set_dungeon_id(upper, 51);
            writer.set_dungeon_id({127, 35}, 52);
            writer.set_background_material(source, *dirt, 1, 0);
            writer.set_background_material(blocked, *dirt, 2, 0);
            writer.set_background_mod(source, *grass, 43);
            writer.set_dungeon_id(source, 53);
            ASSERT_TRUE(writer.flush());

            auto painted = (*world)->get_server_tile(upper);
            ASSERT_TRUE(painted);
            auto const& tile = painted->get();
            EXPECT_EQ(tile.foreground, *dirt);
            EXPECT_EQ(tile.foregroundHueShift, 9);
            EXPECT_EQ(tile.foregroundColorVariant, 3);
            EXPECT_EQ(tile.background, *dirt);
            EXPECT_EQ(tile.backgroundHueShift, 10);
            EXPECT_EQ(tile.backgroundColorVariant, 4);
            EXPECT_EQ(tile.foregroundMod, *grass);
            EXPECT_EQ(tile.foregroundModHueShift, 31);
            EXPECT_EQ(tile.backgroundMod, *grass);
            EXPECT_EQ(tile.backgroundModHueShift, 42);
            EXPECT_EQ(tile.dungeonId, 52);
            EXPECT_EQ(tile.liquid.liquid, EMPTY_LIQUID_ID);
            EXPECT_EQ(tile.get_collision(), CollisionKind::Block);
            for (int y : {29, 35}) {
                auto neighbor = (*world)->get_server_tile({0, y});
                ASSERT_TRUE(neighbor);
                EXPECT_TRUE(neighbor->get().collisionCacheDirty);
            }
            auto spring = (*world)->get_server_tile(source);
            auto solid = (*world)->get_server_tile(blocked);
            ASSERT_TRUE(spring && solid);
            EXPECT_TRUE(spring->get().liquid.source);
            EXPECT_EQ(spring->get().liquid.pressure, 2.0f);
            EXPECT_EQ(spring->get().backgroundModHueShift, 43);
            EXPECT_EQ(spring->get().dungeonId, 53);
            EXPECT_EQ(solid->get().liquid.level, 0.75f);
            if (batch)
                EXPECT_FALSE(spring->get().collisionCacheDirty);
        }
    });

const GameTestRegistration WRITER_BATCH_PREFIX(
    "DungeonWriterTest", "FailedBatchPublishesEarlierCollisionButNotModsOrMarks",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto grass = (*materials)->mod_id("grass");
        ASSERT_TRUE(dirt && grass);
        MaterialId missing = 1;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U{128, 128}, std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        RectI region({28, 28}, {36, 36});
        ASSERT_TRUE((*world)->generate_region(region));
        Vec2I const first{31, 31}, bad{32, 32}, later{33, 33};
        for (auto pos : {first, bad, later}) {
            auto cell = (*world)->modify_server_tile(pos);
            ASSERT_TRUE(cell && *cell);
            auto& tile = (*cell)->get();
            tile.foreground = EMPTY_MATERIAL_ID;
            tile.update_collision(CollisionKind::None);
            tile.dungeonId = 12;
        }
        ASSERT_TRUE((*world)->collision_blocks_satisfy(
            region, [](CollisionBlock const&) -> std::expected<bool, StarException> {
                return false;
            }));
        DungeonGeneratorWorld facade(**world, false);
        facade.enable_tile_batches();
        DungeonGeneratorWriter writer(root, facade, {}, {});
        writer.set_foreground_material(first, *dirt, 1, 0);
        writer.set_foreground_material(bad, missing, 2, 0);
        writer.set_foreground_material(later, *dirt, 3, 0);
        writer.set_background_material(later, *dirt, 4, 0);
        writer.set_foreground_mod(first, *grass, 5);
        writer.set_dungeon_id(first, 13);
        ASSERT_FALSE(writer.flush());
        auto applied = (*world)->get_server_tile(first);
        auto failed = (*world)->get_server_tile(bad);
        auto pending = (*world)->get_server_tile(later);
        auto neighbor = (*world)->get_server_tile({32, 31});
        ASSERT_TRUE(applied && failed && pending && neighbor);
        EXPECT_EQ(applied->get().get_collision(), CollisionKind::Block);
        EXPECT_TRUE(neighbor->get().collisionCacheDirty);
        EXPECT_EQ(applied->get().foregroundMod, NO_MOD_ID);
        EXPECT_EQ(applied->get().dungeonId, 12);
        EXPECT_EQ(failed->get().foreground, missing);
        EXPECT_EQ(failed->get().get_collision(), CollisionKind::None);
        EXPECT_EQ(pending->get().foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(pending->get().background, *dirt);
    });

const GameTestRegistration WRITER_EDGES(
    "DungeonWriterTest", "BiomeNeighborsAndSurfaceExtensionHandleCoordinateLimits",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(storage.has_value(), "create writer edge world storage"))
            return;
        auto world = WorldServer::create(root, Vec2U{128, 128}, std::move(*storage));
        if (!fixture.check(world.has_value(), "create writer edge world"))
            return;
        auto closeWorld = make_scope_exit(
            [&] { fixture.check((*world)->close().has_value(), "close writer edge world"); });
        TracingDungeonWorld facade(**world);
        constexpr int LOW = std::numeric_limits<int>::min();
        constexpr int HIGH = std::numeric_limits<int>::max();

        DungeonGeneratorWriter writer(root, facade, {}, {});
        DungeonGeneratorWriter const& view = writer;
        Vec2I const top{3, HIGH}, bottom{3, LOW};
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
        Vec2I const aboveBottom{3, LOW + 1};
        writer.set_foreground_material(aboveBottom, BIOME_MATERIAL_ID, 0, 0);
        fixture.check(!view.needs_foreground_biome_mod(bottom) &&
                          !view.needs_background_biome_mod(bottom),
                      "foreground above a low coordinate blocks both surface mods");
        writer.set_foreground_material(aboveBottom, EMPTY_MATERIAL_ID, 0, 0);
        writer.set_background_material(aboveBottom, BIOME_MATERIAL_ID, 0, 0);
        fixture.check(view.needs_foreground_biome_mod(bottom) &&
                          !view.needs_background_biome_mod(bottom),
                      "background alone blocks only the background surface mod");
        writer.set_background_material(aboveBottom, EMPTY_MATERIAL_ID, 0, 0);
        fixture.check(view.needs_foreground_biome_mod(bottom) &&
                          view.needs_background_biome_mod(bottom),
                      "explicitly empty layers leave both surfaces exposed");

        for (auto [partTop, extension] : {std::pair{20, HIGH}, std::pair{-20, LOW}}) {
            DungeonGeneratorWriter terrainWriter(root, facade, -30, extension);
            int partBottom = partTop - 4;
            terrainWriter.mark_position(Vec2I{12, partBottom});
            terrainWriter.mark_position(Vec2I{17, partTop});
            terrainWriter.finish_part();
            facade.spaceBounds.clear();
            auto flushed = terrainWriter.flush();
            if (!fixture.check(flushed && facade.spaceBounds.size() == 1,
                               "flush one space polygon for the part above its surface"))
                return;
            float extended = static_cast<float>(std::int64_t{partTop} + extension);
            float base = static_cast<float>(partBottom);
            fixture.check(facade.spaceBounds[0] == RectF({12.0f, std::min(base, extended)},
                                                         {17.0f, std::max(base, extended)}),
                          "the space polygon uses the widened surface extension without wrapping");
        }
    });

const GameTestRegistration MICRO_DUNGEON_MASK(
    "DungeonTmxTest", "ShiftBandsMatchOrderedChecksAcrossSectorAndWorldSeams",
    [](GameTest& fixture) {
        TestDirectory dir(fixture.root().random());
        ASSERT_TRUE(dir);
        auto root =
            tmx_test_root(fixture, *dir,
                          {{"band.dungeon", R"({
                "metadata":{"name":"band","species":"human","anchor":["shore"]},
                "parts":[{"name":"shore","rules":[],"def":["tmx","shore.json"]},
                         {"name":"land","rules":[],"def":["tmx","land.json"]},
                         {"name":"wall","rules":[],"def":["tmx","wall.json"]},
                         {"name":"always","rules":[],"overrideAllowAlways":true,
                          "def":["tmx","land.json"]}]
            })"},
                           {"tiles.json", R"({"tilecount":7,"tileproperties":{
                "0":{"worldGenMustContainLiquid":"true"},
                "1":{"worldGenMustNotContainLiquid":"true"},
                "2":{"worldGenMustContainSolid":"true","dungeonid":"11"},
                "3":{"layer":"back","worldGenMustContainAir":"true"},
                "4":{"worldGenMustContainAir":"true","dungeonid":"12","allowOverdrawing":"true"},
                "5":{"layer":"back","worldGenMustContainSolid":"true"},
                "6":{"worldGenMustContainAir":"true"}
            }})"},
                           {"shore.json", R"({"width":2,"height":2,"tilewidth":8,"tileheight":8,
                "tilesets":[{"source":"/tiles.json","firstgid":1}],
                "layers":[{"type":"tilelayer","name":"front","width":1,
                           "height":2,"data":[2,1]},
                          {"type":"tilelayer","name":"front","x":1,"y":1,
                           "width":1,"height":1,"data":[7]}]})"},
                           {"wall.json", R"({"width":3,"height":1,"tilewidth":8,"tileheight":8,
                "tilesets":[{"source":"/tiles.json","firstgid":1}],
                "layers":[{"type":"tilelayer","name":"front","width":3,
                           "height":1,"data":[3,6,5]}]})"},
                           {"land.json", R"({"width":3,"height":1,"tilewidth":8,"tileheight":8,
                "tilesets":[{"source":"/tiles.json","firstgid":1}],
                "layers":[{"type":"tilelayer","name":"front","width":3,
                           "height":1,"data":[3,4,5]}]})"}});
        ASSERT_TRUE(root);
        auto generator = DungeonGenerator::create(**root, "band", 1, 0, {});
        ASSERT_TRUE(generator) << generator.error().what();
        auto loaded = generator->definition();
        ASSERT_TRUE(loaded) << loaded.error().what();
        auto const& parts = loaded->get().parts();
        auto shore = parts.get("shore"), land = parts.get("land"), wall = parts.get("wall"),
             always = parts.get("always");
        ASSERT_TRUE(shore && land && wall && always);
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U{128, 128}, std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ASSERT_TRUE((*world)->generate_region(RectI::with_size({126, 27}, {6, 12})));
        WorldRegion region;
        region.regionLiquids.oceanLiquid = 1;
        region.regionLiquids.oceanLiquidLevel = 32;
        auto layout =
            WorldLayout::create(fixture.root(),
                                JsonObject{{"worldSize", JsonArray{128, 128}},
                                           {"biomes", JsonArray{}},
                                           {"terrainSelectors", JsonArray{}},
                                           {"layers",
                                            JsonArray{JsonObject{{"yStart", 0},
                                                                 {"boundaries", JsonArray{}},
                                                                 {"cells",
                                                                  JsonArray{region.to_json()}}}}},
                                           {"regionBlending", 1},
                                           {"playerStartSearchRegions", JsonArray{}}});
        ASSERT_TRUE(layout);
        (*world)->world_template()->set_world_layout(*layout);
        Vec2I first{-1, 28};
        for (int lane = 0; lane < 7; ++lane) {
            for (int x = -1; x <= 1; ++x) {
                auto tile = (*world)->modify_server_tile({x, 28 + lane});
                ASSERT_TRUE(tile && *tile);
                auto& cell = (*tile)->get();
                cell.foreground = ((x == -1 && lane != 0) || (x == 1 && lane == 5))
                                      ? STRUCTURE_MATERIAL_ID
                                      : EMPTY_MATERIAL_ID;
                cell.background = x == 0 && lane == 2 ? STRUCTURE_MATERIAL_ID : EMPTY_MATERIAL_ID;
                cell.dungeonId = x == -1 && lane == 4 ? 42 : NO_DUNGEON_ID;
            }
        }
        DungeonGeneratorWorld live(**world, false);
        DungeonGeneratorWriter writer(fixture.root(), live, {}, {});
        auto siteMask = [&](Part const& part, Vec2I origin) {
            DungeonPlacementMap sites(**world);
            std::uint32_t lanes = 127;
            for (auto const& check : part.site_checks()) {
                auto rows = sites.rows(origin + check.offset, lanes);
                lanes &= ~rows.dungeon;
                using enum Part::SiteCheck::Kind;
                switch (check.kind) {
                    case Clear: break;
                    case FrontAir: lanes &= ~rows.foreground; break;
                    case FrontSolid: lanes &= rows.foreground; break;
                    case BackAir: lanes &= ~rows.background; break;
                    case BackSolid: lanes &= rows.background; break;
                }
            }
            return lanes;
        };
        DungeonPlacementMap map(**world);
        for (auto const& part : {shore->get(), land->get(), wall->get()}) {
            auto origin = part == shore->get() ? Vec2I{0, 28} : first;
            std::uint32_t valid = 0;
            for (int lane = 0; lane < 7; ++lane) {
                auto allowed = part->can_place(origin + Vec2I{0, lane}, writer);
                ASSERT_TRUE(allowed);
                if (*allowed)
                    valid |= 1u << lane;
            }
            EXPECT_EQ(valid, part == shore->get() ? 0b0001000u
                                                  : part == land->get() ? 0b1001010u : 0b0000100u);
            // The tiny dry parts fit the entire plan. Shore's late air rule would
            // reject lane 5, but the earlier liquid query may fail on that lane.
            EXPECT_EQ(siteMask(*part, origin), part == shore->get() ? 127u : valid);
            for (unsigned mask = 0; mask < 128; ++mask)
                EXPECT_EQ(part->filter_shifts(origin, mask, map), valid & mask);
        }
        EXPECT_EQ(always->get()->filter_shifts(first, 127, map), 0b1101111u);
        // Overflow in a later event must be resolved by scalar short-circuiting.
        Vec2I const edge{std::numeric_limits<int>::max(), 28};
        EXPECT_EQ(land->get()->filter_shifts(edge, 127, map), 127u);

        // Overrides skip both layers' terrain rules, not collisions at the
        // overdrawable right-hand write across the seam or the ordinary left one.
        ASSERT_TRUE(live.set_dungeon_id_at({1, 31}, 42));
        EXPECT_EQ(siteMask(*always->get(), first), 0b1100111u);
    });

const GameTestRegistration MICRO_DUNGEON_ANCHOR(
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

        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        if (!checked(root, "load root with microdungeon fixture"))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!checked(storage, "create temporary world storage"))
            return;
        auto world = WorldServer::create(**root, Vec2U{128, 128}, std::move(*storage));
        if (!checked(world, "create empty test world"))
            return;
        auto closeWorld =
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

        facade.failingProbe = Vec2I{0, 20};
        auto failed = generate(bounds);
        fixture.check(!failed && std::string_view(failed.error().what()).contains(name.utf8()),
                      "probe failure retains dungeon name");
        fixture.check(facade.probes == std::vector<Vec2I>{{0, 20}} && facade.markedRegions.empty(),
                      "probe error stops before drawing or trying another shift");
        facade.failingProbe.reset();
        facade.probes.clear();

        constexpr DungeonId OCCUPIED_ID = 41;
        for (int y = 18; y <= 23; ++y)
            if (!checked(facade.set_dungeon_id_at({0, y}, OCCUPIED_ID), "mark occupied trial tile"))
                return;
        bool reentered = false;
        facade.onProbe = [&] {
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
        auto checkPlacement = [&](DungeonBuildResult const& result, Vec2I tilePosition) {
            fixture.check(result.modifiedTiles.size() == 1 &&
                              result.modifiedTiles.contains(tilePosition),
                          "return the one painted tile");
            fixture.check(result.bounds == List<RectI>{RectI(tilePosition, tilePosition)} &&
                              facade.markedRegions == result.bounds,
                          "flush the exact region once before returning it");
            auto tile = (*world)->get_server_tile(tilePosition);
            if (checked(tile, "read painted server tile"))
                fixture.check(tile->get().dungeonId == BIOME_MICRO_DUNGEON_ID,
                              "write the biome dungeon ID");
        };
        checkPlacement(**shifted, {0, 17});

        facade.markedRegions.clear();
        facade.probes.clear();
        RectI const unrelatedBounds({4, 4}, {4, 4});
        auto skipped = generate(unrelatedBounds);
        fixture.check(skipped && !*skipped && facade.probes.empty() && facade.markedRegions.empty(),
                      "reject out-of-bounds trials without querying the world");
        auto forced = generate(unrelatedBounds, true);
        if (!checked(forced, "force microdungeon placement") ||
            !fixture.check(forced->has_value(), "force placement ignores bounds and occupation"))
            return;
        fixture.check(facade.probes.empty(), "force does not query any candidate or tile rule");
        checkPlacement(**forced, {0, 20});

        DungeonGeneratorWorld live(**world, false);
        auto search = [&] { return factory.generate(bounds, name, position, 43, 0.0f, **world); };
        auto full = search();
        ASSERT_TRUE(full && !*full);
        ASSERT_TRUE(live.set_dungeon_id_at({128, 21}, NO_DUNGEON_ID));
        auto reopened = search();
        ASSERT_TRUE(reopened && *reopened);
        EXPECT_TRUE((**reopened).modifiedTiles.contains({0, 21}));
        auto filled = search();
        EXPECT_TRUE(filled && !*filled);

        auto prepared = factory.generate(
            {{-1, 20}, {1, 22}}, name, position, 43, 0.0f, **world,
            [&](RectI const& area) -> std::expected<bool, StarException> {
                // Only one event in the nominal 2x2 map. The bitmap must see
                // newly prepared terrain, not the old occupied tile.
                if (area != RectI({0, 20}, {1, 21}))
                    return false;
                if (auto reset = live.set_dungeon_id_at({128, 20}, NO_DUNGEON_ID); !reset)
                    return std::unexpected(std::move(reset.error()));
                return true;
            });
        ASSERT_TRUE(prepared && *prepared);
        EXPECT_TRUE((**prepared).modifiedTiles.contains({0, 20}));
        EXPECT_EQ(live.get_dungeon_id_at({128, 20}), BIOME_MICRO_DUNGEON_ID);

        bool probed = false;
        auto unsafe = factory.generate(RectI::inf(), name, {std::numeric_limits<int>::max(), 22},
                                       43, 0.0f, **world, [&](RectI const&) {
                                           probed = true;
                                           return true;
                                       });
        EXPECT_TRUE(unsafe && !*unsafe && !probed);

        facade.markedRegions.clear();
        auto overflow = factory.generate(RectI::inf(), name, {std::numeric_limits<int>::max(), 22},
                                         43, 0.0f, facade, true);
        fixture.check(!overflow && facade.probes.empty() && facade.markedRegions.empty(),
                      "reject an unrepresentable exclusive part bound before writing");
    });
}  // namespace
