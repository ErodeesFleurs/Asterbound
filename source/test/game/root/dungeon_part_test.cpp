import std;
import star.json;
import star.ordered_map;
import star.list;
import star.image_processing;
import star.image;
import star.hash;
import star.format;
import star.assets;
import star.root_base;
import star.root;
import star.content_runtime;
import star.algorithm;
import star.file;
import star.game_test;
import star.random;
import star.static_random;
import star.string;
import star.game_types;
import star.map;
import star.material_types;
import star.rect;
import star.tile_modification;
import star.vector;
import star.dungeon_generator;
import star.micro_dungeon;
import star.dungeon_image_part;
import star.tileset_database;
import star.liquid_types;
import star.set;
import star.world_geometry;
import star.item_descriptor;
import star.poly;
import star.buffer;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

struct DungeonPartCapture final : DungeonGeneratorWorldFacade {
    std::expected<void, StarException> mark_region(RectI const&) override {
        return {};
    }
    std::expected<void, StarException> mark_terrain(PolyF const&) override {
        return {};
    }
    std::expected<void, StarException> mark_space(PolyF const&) override {
        return {};
    }
    std::expected<void, StarException> set_foreground_material(Vec2I const& pos,
                                                               MaterialId material, MaterialHue,
                                                               MaterialColorVariant) override {
        foreground[pos] = material;
        return {};
    }
    std::expected<void, StarException>
    set_background_material(Vec2I const&, MaterialId, MaterialHue, MaterialColorVariant) override {
        return {};
    }
    std::expected<void, StarException> set_foreground_mod(Vec2I const& pos, ModId mod,
                                                          MaterialHue) override {
        foregroundMods[pos] = mod;
        return {};
    }
    std::expected<void, StarException> set_background_mod(Vec2I const&, ModId,
                                                          MaterialHue) override {
        return {};
    }
    std::expected<void, StarException> place_object(Vec2I const&, String const&, Star::Direction,
                                                    Json const&) override {
        return {};
    }
    std::expected<void, StarException> place_vehicle(Vec2F const&, String const&,
                                                     Json const&) override {
        return {};
    }
    std::expected<void, StarException> place_surface_biome_items(Vec2I const& pos) override {
        biomeItems.push_back(pos);
        return {};
    }
    std::expected<void, StarException> place_biome_tree(Vec2I const&) override {
        return {};
    }
    std::expected<void, StarException> add_drop(Vec2F const&, ItemDescriptor const&) override {
        return {};
    }
    std::expected<void, StarException> spawn_npc(Vec2F const&, Json const& definition) override {
        spawns.push_back(definition);
        return {};
    }
    std::expected<void, StarException> spawn_stagehand(Vec2F const&, Json const&) override {
        return {};
    }
    std::expected<void, StarException> set_liquid(Vec2I const&, LiquidStore const&) override {
        return {};
    }
    std::expected<void, StarException> connect_wire_group(List<Vec2I> const&) override {
        return {};
    }
    std::expected<void, StarException> set_tile_protection(DungeonId, bool) override {
        return {};
    }
    std::expected<bool, StarException> check_solid(Vec2I const&, TileLayer layer) override {
        return !solidLayer || layer == *solidLayer;
    }
    std::expected<bool, StarException> check_open(Vec2I const& pos, TileLayer layer) override {
        openChecks.push_back(pos);
        return !solidLayer || layer != *solidLayer;
    }
    std::expected<bool, StarException> check_ocean_liquid(Vec2I const& pos) override {
        if (liquidError == pos)
            return std::unexpected(StarException("ocean probe failed"));
        return wet == pos || flood;
    }
    std::expected<DungeonId, StarException> get_dungeon_id_at(Vec2I const& pos) override {
        dungeonChecks.push_back(pos);
        return blocked == pos ? DungeonId(91) : NO_DUNGEON_ID;
    }
    std::expected<void, StarException> set_dungeon_id_at(Vec2I const& pos, DungeonId id) override {
        ids[pos] = id;
        return {};
    }
    std::expected<void, StarException> clear_tile_entities(RectI const&, Set<Vec2I> const&,
                                                           bool) override {
        return {};
    }
    WorldGeometry get_world_geometry() const override {
        return {};
    }
    std::expected<void, StarException> set_player_start(Vec2F const& pos) override {
        starts.push_back(pos);
        return {};
    }

    std::optional<Vec2I> blocked;
    std::optional<TileLayer> solidLayer;
    std::optional<Vec2I> wet, liquidError;
    bool flood = false;
    List<Vec2I> dungeonChecks;
    List<Vec2I> openChecks;
    List<Vec2F> starts;
    List<Json> spawns;
    List<Vec2I> biomeItems;
    Map<Vec2I, MaterialId> foreground;
    Map<Vec2I, ModId> foregroundMods;
    Map<Vec2I, DungeonId> ids;
};

template <typename T>
bool check_dungeon_part_result(GameTest& fixture, std::expected<T, StarException> const& result,
                               std::string_view action,
                               std::source_location location = std::source_location::current()) {
    if (result)
        return true;
    return fixture.check(false, Star::format("{}: {}", action, result.error().what()), location);
}

template <typename T>
bool check_dungeon_part_error(GameTest& fixture, std::expected<T, StarException> const& result,
                              std::string_view message,
                              std::source_location location = std::source_location::current()) {
    return fixture.check(!result && std::string_view(result.error().what()).contains(message),
                         result ? message : result.error().what(), location);
}

struct DungeonImageAsset {
    String path;
    unsigned width;
    std::initializer_list<Vec4B> pixels;
};

[[nodiscard]] std::expected<std::unique_ptr<Root>, StarException>
create_dungeon_image_root(GameTest& fixture, String const& directory, String const& owner,
                          std::initializer_list<DungeonImageAsset> images) {
    auto settings = isolation_settings(fixture.root_settings(), directory, owner);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto const overlay = File::relative_to(directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    settings->mixRandomEntropy = false;
    if (auto written = write_test_assets(overlay, {{"preload.config", "[]"}}); !written)
        return std::unexpected(std::move(written.error()));
    for (auto const& asset : images) {
        Image image(asset.width, static_cast<unsigned>(asset.pixels.size() / asset.width),
                    PixelFormat::RGBA32);
        unsigned i = 0;
        for (auto const& pixel : asset.pixels) {
            if (auto set = image.set(i % asset.width, i / asset.width, pixel); !set)
                return std::unexpected(std::move(set.error()));
            ++i;
        }
        Buffer png;
        if (auto encoded = image.write_png(fixture.root().logger(), png); !encoded)
            return std::unexpected(std::move(encoded.error()));
        if (auto written =
                File::write_file(png.take_data(), File::relative_to(overlay, asset.path));
            !written)
            return std::unexpected(std::move(written.error()));
    }
    return Root::create(std::move(*settings));
}

const GameTestRegistration DUNGEON_TILESET_LOADS(
    "DungeonPartTest", "ConcurrentTilesetsKeepLayerDefaultsAndStableDraws", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "tileset-loads");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {overlay};
        settings->mixRandomEntropy = false;
        auto written = write_test_assets(
            overlay,
            {{"preload.config", "[]"},
             {"stable.json", R"({"tilecount":1,"properties":{"layer":"front"},
                "tileproperties":{"0":{"npc":"human","seed":"stable"}}})"},
             {"layers.json", R"({"tilecount":3,"properties":{"allowOverdrawing":"true"},
                "tileproperties":{
                    "0":{"dungeonid":"7","connector":"exit"},
                    "1":{"clear":"true","dungeonid":"8"},
                    "2":{"layer":"back","surface":"2"}
                }})"},
             {"bad.json", R"({"tilecount":1,"tileproperties":{
                "0":{"npc":"human","seed":"stable","surface":"bad"}
             }})"}});
        ASSERT_TRUE(written) << written.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<TilesetDatabase>();
        ASSERT_TRUE(database) << database.error().what();

        constexpr std::uint64_t SEED = 71923;
        (*root)->random().seed(SEED);
        RandomSource expected(SEED);
        std::barrier start(3);
        auto load = [&](String const& path) {
            start.arrive_and_wait();
            return (*database)->get(path);
        };
        auto other = std::async(std::launch::async, load, String("/layers.json"));
        auto concurrent = std::async(std::launch::async, load, String("/stable.json"));
        auto stable = load("/stable.json");
        auto joined = concurrent.get();
        auto layers = other.get();
        ASSERT_TRUE(stable) << stable.error().what();
        ASSERT_TRUE(joined) << joined.error().what();
        ASSERT_TRUE(layers) << layers.error().what();
        EXPECT_EQ(*stable, *joined);
        expected.next_u64(); // Background and foreground each construct a stable spawn.
        expected.next_u64();
        EXPECT_EQ((*root)->random().next_u64(), expected.next_u64());

        auto const& front = (*layers)->tiles(TileLayer::Foreground);
        auto const& back = (*layers)->tiles(TileLayer::Background);
        ASSERT_TRUE(front[0] && front[1] && front[2] && back[0] && back[1]);
        EXPECT_EQ(front[0]->properties.get<String>("layer"), String("front"));
        EXPECT_EQ(back[0]->properties.get<String>("layer"), String("back"));
        EXPECT_EQ(front[0]->properties.contains("clear"), false);
        EXPECT_EQ(back[0]->properties.get<bool>("clear"), true);
        EXPECT_EQ(front[0]->brushes.size(), 1u);
        EXPECT_EQ(back[0]->brushes.size(), 2u);
        EXPECT_FALSE(front[0]->uses_places());
        ASSERT_TRUE(front[0]->connector);
        EXPECT_EQ(front[0]->connector->value, String("exit"));
        EXPECT_EQ(front[1]->brushes.size(), 2u);
        EXPECT_EQ(back[1]->brushes.size(), 2u);
        EXPECT_EQ(front[2]->properties.get<String>("layer"), String("back"));
        EXPECT_EQ(front[2]->properties.get<bool>("clear"), true);

        // A failed load commits the first spawn draw but must not poison the key.
        for (int i = 0; i < 2; ++i) {
            auto failed = (*database)->get("/bad.json");
            ASSERT_FALSE(failed);
            EXPECT_TRUE(std::string_view(failed.error().what()).contains("/bad.json"));
            expected.next_u64();
            EXPECT_EQ((*root)->random().next_u64(), expected.next_u64());
        }
    });

const GameTestRegistration DUNGEON_NATURAL_LAYOUT(
    "DungeonPartTest", "NaturalLayoutClipsOwnerChecksBeforeReadingBorders", [](GameTest&) {
        RectI const owner{{32, 64}, {39, 68}};
        auto const bounds = owner.padded(WORLD_SECTOR_SIZE - 1);
        Vec2U const size{39, 68};
        Vec2I const site{38, 66};
        auto const layout = MicroDungeonFactory::prepare_layout(bounds, size, site);
        ASSERT_TRUE(layout.matches(bounds, size, site, owner));
        EXPECT_FALSE(layout.matches(bounds, size, {38, 65}, owner));
        EXPECT_FALSE(layout.matches(bounds, {39, 69}, site, owner));
        EXPECT_FALSE(layout.matches(bounds, size, site, owner.padded(1)));
        // A probe may cross both edges of the short final sector. A wrapped
        // column is still a border and cannot be read by the common check.
        EXPECT_EQ(layout.owner_lanes({0, 0}), 0b0011110u);
        EXPECT_EQ(layout.owner_lanes({-6, -5}), 0b1000000u);
        EXPECT_EQ(layout.owner_lanes({-6, 4}), 0b0000001u);
        EXPECT_EQ(layout.owner_lanes({1, 0}), 0u);
        EXPECT_EQ(layout.owner_lanes({-7, 0}), 0u);
        EXPECT_EQ(layout.owner_lanes({0, std::numeric_limits<int>::max()}), 0u);
        EXPECT_EQ(layout.owner_lanes({0, std::numeric_limits<int>::min()}), 0u);
    });

const GameTestRegistration DUNGEON_TMX_PAINT_PLAN(
    "DungeonPartTest", "TmxPaintOrderDeferredConstraintsAndOffMapOffsets", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_dungeon_part_result(fixture, directory, "create TMX test directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_dungeon_part_result(fixture, File::remove_all(*directory),
                                      "remove TMX test directory");
        });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "tmx-paint-plan");
        if (!check_dungeon_part_result(fixture, settings, "configure isolated TMX root"))
            return;
        auto const overlay = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {overlay};
        settings->mixRandomEntropy = false;
        auto written = write_test_assets(
            overlay,
            {{"preload.config", "[]"},
             {"part-plan.dungeon", R"JSON({
      "metadata":{"name":"part-plan","species":"human","anchor":["ordered"]},
      "parts":[
        {"name":"ordered","rules":[],"def":["tmx",["first.json","second.json"]]},
        {"name":"invalid","rules":[],"def":["tmx","invalid.json"]},
        {"name":"offsets","rules":[],"def":["tmx","offsets.json"]},
        {"name":"always","rules":[],"overrideAllowAlways":true,"def":["tmx","offsets.json"]}
      ]
    })JSON"},
             {"failures.dungeon", R"JSON({
      "metadata":{"name":"failures","species":"human","anchor":["valid"]},
      "parts":[
        {"name":"valid","rules":[],"def":["tmx","first.json"]},
        {"name":"firstBroken","rules":[],"def":["tmx","badgid.json"]},
        {"name":"secondBroken","rules":[],"def":["tmx","badgid.json"]},
        {"name":"readFailure","rules":[],"def":["tmx","missing.json"]}
      ]
    })JSON"},
             {"badgid.json", R"JSON({"width":1,"height":1,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],
      "layers":[{"type":"tilelayer","name":"front","width":1,"height":1,"data":[42]}]})JSON"},
             {"layouts.dungeon", R"JSON({
      "metadata":{"name":"layouts","species":"human","anchor":["first"]},
      "parts":[
        {"name":"first","rules":[],"def":["tmx","seeded.json"]},
        {"name":"shifted","rules":[],"def":["tmx","shifted.json"]},
        {"name":"last","rules":[],"def":["tmx","seeded.json"]}
      ]
    })JSON"},
             {"seeded.json", R"JSON({"width":2,"height":1,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
        {"type":"tilelayer","name":"front","width":1,"height":1,"data":[2]},
        {"type":"objectgroup","name":"objects","objects":[
          {"id":1,"x":8,"y":0,"width":8,"height":8,"properties":{"npc":"human","seed":"stable"}}]}
      ]})JSON"},
             {"shifted.json", R"JSON({"width":2,"height":1,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":2}],"layers":[
        {"type":"tilelayer","name":"front","width":1,"height":1,"data":[2]}
      ]})JSON"},
             {"tileset.json", R"JSON({"tilecount":4,"tileproperties":{
      "0":{"surface":"2","playerstart":"true","dungeonid":"11"},
      "1":{"worldGenMustContainAir":"true"},
      "2":{"playerstart":"true","dungeonid":"22","allowOverdrawing":"true"},
      "3":{"clear":"true","playerstart":"true","dungeonid":"33"}
    }})JSON"},
             {"first.json", R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
        {"type":"objectgroup","name":"objects","objects":[
          {"id":1,"x":8,"y":8,"width":8,"height":8,"properties":{"playerstart":"true"}}]},
        {"type":"tilelayer","name":"front","x":-1,"y":1,"width":2,"height":1,"data":[1,2]},
        {"type":"tilelayer","name":"front","x":-1,"y":1,"width":1,"height":1,"data":[3]}
      ]})JSON"},
             {"second.json", R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
        {"type":"tilelayer","name":"front","x":-1,"y":1,"width":1,"height":1,"data":[4]}
      ]})JSON"},
             {"invalid.json",
              R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,"tilesets":[],"layers":[
      {"type":"objectgroup","name":"objects","objects":[
        {"id":1,"x":8,"y":24,"width":8,"height":8,"properties":{"worldGenMustContainSolid":"true"}},
        {"id":2,"x":16,"y":24,"width":8,"height":8,"properties":{"worldGenMustContainSolid":"true"}},
        {"id":3,"x":24,"y":32,"width":8,"height":8,"properties":{"worldGenMustContainAir":"true"}},
        {"id":4,"x":32,"y":32,"width":8,"height":8,"properties":{"worldGenMustContainAir":"true"}},
        {"id":5,"x":40,"y":8,"width":8,"height":8,"properties":{"worldGenMustNotContainLiquid":"true"}}
      ]}]})JSON"},
             {"offsets.json", R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
      {"type":"tilelayer","name":"front","x":-2,"y":3,"width":1,"height":1,"data":[0]},
      {"type":"objectgroup","name":"objects","objects":[
        {"id":1,"x":-8,"y":56,"width":8,"height":8,"properties":{"dungeonid":"11"}},
        {"id":2,"x":12000000000,"y":24,"width":8,"height":8,"properties":{"dungeonid":"11"}},
        {"id":3,"x":12000000000,"y":24,"width":8,"height":8,"properties":{"dungeonid":"11"}}
      ]}]})JSON"},
             {"bad-local.json", R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
      {"type":"tilelayer","name":"front","x":0,"y":-2147483648,"width":1,"height":1,"data":[0]}
    ]})JSON"}});
        if (!check_dungeon_part_result(fixture, written, "write TMX fixture assets"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!check_dungeon_part_result(fixture, root, "create isolated TMX root"))
            return;
        auto definitions = (*root)->content().get<DungeonDefinitions>();
        if (!check_dungeon_part_result(fixture, definitions, "open dungeon definitions"))
            return;
        // Report the first bad layout even when a later asset read fails
        // before the scans join. No partial graph may be published on retry.
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto failed = (*definitions)->get("failures");
            ASSERT_FALSE(failed);
            EXPECT_TRUE(std::string_view(failed.error().what()).contains("firstBroken"))
                << failed.error().what();
        }
        auto definition = (*definitions)->get("part-plan");
        if (!check_dungeon_part_result(fixture, definition,
                                       "load all test parts, including the invalid unselected "
                                       "part"))
            return;
        auto const& parts = (*definition)->parts();
        auto orderedEntry = parts.get("ordered");
        auto invalidEntry = parts.get("invalid");
        auto offsetsEntry = parts.get("offsets");
        auto alwaysEntry = parts.get("always");
        if (!fixture.check(orderedEntry && invalidEntry && offsetsEntry && alwaysEntry,
                           "find all four named TMX test parts"))
            return;
        auto const& ordered = *orderedEntry->get();
        auto const& invalid = *invalidEntry->get();
        auto const& offsets = *offsetsEntry->get();
        auto const& always = *alwaysEntry->get();

        // Compare the compact seven-lane projection to independent single-shift
        // admission, including off-map layers, a seam and a short final sector.
        dungeon::PrepareFootprint const noLoad;
        for (Vec2I site : {Vec2I{0, 2}, Vec2I{31, 22}, Vec2I{32, 34}}) {
            Vec2U const size{37, 36};
            RectI const owner = site.x() == 32 ? RectI{{32, 32}, {37, 36}}
                                               : RectI{{0, 0}, {32, 32}};
            auto const bounds = owner.padded(WORLD_SECTOR_SIZE - 1);
            auto const layout = MicroDungeonFactory::prepare_layout(bounds, size, site);
            ASSERT_TRUE(layout.matches(bounds, size, site, owner));
            dungeon::PlacementScope const scope{bounds, size, noLoad};
            for (auto const& entry : {std::cref(ordered), std::cref(offsets), std::cref(invalid)}) {
                auto const& part = entry.get();
                std::array<RectI, 7> footprints;
                constexpr auto LANES = 0b1110111u;
                auto const usable = layout.footprints(part, LANES, footprints);
                for (int i = 0; i < 7; ++i) {
                    auto const base = site + Vec2I{0, i - 3} - part.anchor_point();
                    auto const expected = part.worldgen_footprint(base, scope);
                    bool const admitted = expected && (LANES & (1u << i));
                    EXPECT_EQ(bool(usable & (1u << i)), admitted);
                    if (admitted && (usable & (1u << i)))
                        EXPECT_EQ(footprints[i], *expected);
                }
            }
        }

        DungeonPartCapture capture;
        dungeon::DungeonGeneratorWriter writer(**root, capture, {}, {});
        Vec2I const origin{10, 20}, overlap{9, 24};
        fixture.check(ordered.placement_level_constraint() == 4,
                      "ordered part uses its brushless air rule for the placement level");
        fixture.check(ordered.can_place(origin, writer) == true,
                      "allow the ordered TMX part at a valid origin");
        fixture.check(capture.dungeonChecks ==
                          List<Vec2I>{overlap, {10, 24}, overlap, {11, 24}, overlap},
                      "check every tile in reader order, including brushless tiles and duplicates");
        fixture.check(capture.openChecks == List<Vec2I>{{10, 24}},
                      "check the brushless tile's open rule");
        auto painted = ordered.place(origin, Set<Vec2I>{overlap}, writer);
        if (!check_dungeon_part_result(fixture, painted, "paint the ordered part"))
            return;
        fixture.check(capture.starts == List<Vec2F>{{9, 24}, {11, 24}, {9, 24}},
                      "keep layer, object-group and map order with duplicates, skipping the "
                      "preserved overdraw event");
        writer.finish_part();
        if (!check_dungeon_part_result(fixture, writer.flush(), "flush the ordered part"))
            return;
        // Clear is from the last map, but precedes the first map's Wall/Mods.
        fixture.check(capture.foreground[overlap] == BIOME2_MATERIAL_ID,
                      "run the first map's Wall after the last map's Clear");
        fixture.check(capture.foregroundMods[overlap] == BIOME_MOD_ID,
                      "run Mods after the biome wall is staged");
        fixture.check(capture.ids[overlap] == 33, "the last map's DungeonId paint wins");

        // The same source has different GIDs in the middle map. Repeating
        // a map shares its layout, not its stable-seeded object instances.
        constexpr std::uint64_t SEED = 78211;
        (*root)->random().seed(SEED);
        RandomSource expected(SEED);
        auto layouts = (*definitions)->get("layouts");
        ASSERT_TRUE(layouts) << layouts.error().what();
        auto firstSeed = expected.next_u64();
        auto lastSeed = expected.next_u64();
        auto again = (*definitions)->get("layouts");
        ASSERT_TRUE(again) << again.error().what();
        EXPECT_EQ((*root)->random().next_u64(), expected.next_u64());
        for (std::string_view name : {"first", "shifted", "last"}) {
            SCOPED_TRACE(name);
            auto entry = (*layouts)->parts().get(String(name));
            ASSERT_TRUE(entry);
            DungeonPartCapture placed;
            dungeon::DungeonGeneratorWriter layoutWriter(**root, placed, {}, {});
            ASSERT_TRUE(entry->get()->place(origin, {}, layoutWriter));
            layoutWriter.finish_part();
            ASSERT_TRUE(layoutWriter.flush());
            if (name == "shifted") {
                EXPECT_EQ(placed.ids[origin], 11);
                EXPECT_TRUE(placed.spawns.empty());
            } else {
                EXPECT_TRUE(placed.ids.empty());
                ASSERT_EQ(placed.spawns.size(), 1u);
                EXPECT_EQ(placed.spawns[0].get<std::uint64_t>("seed"),
                          name == "first" ? firstSeed : lastSeed);
                expected.uniform_uint(0);
            }
        }
        EXPECT_EQ((*root)->random().next_u64(), expected.next_u64());

        fixture.check(invalid.anchor_point() == Vec2I(2, 3),
                      "not-liquid raises the level constraint but not the anchor");
        auto constraint = invalid.placement_level_constraint();
        if (!fixture.check(!constraint,
                           "report the invalid ground/air constraint only when requested"))
            return;
        auto coordinates =
            Star::format("Ground {} can't be above air {}", Vec2I(1, 4), Vec2I(3, 1));
        fixture.check(std::string_view(constraint.error().what()).contains(coordinates),
                      constraint.error().what());
        fixture.check(offsets.anchor_point() == Vec2I(999999999, 6),
                      "the occupied x sum exceeds INT_MAX but its average still fits");
        fixture.check(offsets.placement_level_constraint() == 6,
                      "the unconstrained placement starts at map height");
        constexpr auto MIN = std::numeric_limits<int>::min(), MAX = std::numeric_limits<int>::max();
        Vec2I const negativeEdge{MIN + 1, 20};
        fixture.check(bool(offsets.placement_bounds(negativeEdge)),
                      "only the brushless offset underflows");
        capture.dungeonChecks.clear();
        fixture.check(!offsets.can_place(negativeEdge, writer),
                      "reject the first brushless world coordinate before narrowing");
        fixture.check(capture.dungeonChecks.empty(),
                      "do not query the facade at the underflowing position");

        Vec2I const positiveEdge{MAX - 10, 20};
        Vec2I const firstOccupied{MAX - 11, 18};
        Set<Vec2I> const empty;
        fixture.check(!offsets.placement_bounds(positiveEdge),
                      "reject an overflowing paint offset even when nominal bounds fit");
        fixture.check(!offsets.place(positiveEdge, empty, writer),
                      "reject paint before translating the overflowing positive offset");
        fixture.check(!offsets.collides_with_places(positiveEdge, empty),
                      "report the overflowing collision position if reached");
        fixture.check(offsets.collides_with_places(positiveEdge, Set<Vec2I>{firstOccupied}) == true,
                      "preserve the first collision before reaching the overflowing offset");
        capture.blocked = Vec2I(MAX - 12, 22);
        fixture.check(offsets.can_place(positiveEdge, writer) == false,
                      "an existing dungeon rejects the part before the overflow");
        fixture.check(capture.dungeonChecks == List<Vec2I>{*capture.blocked},
                      "stop after the blocked tile");
        capture.blocked.reset();
        fixture.check(!offsets.can_place(positiveEdge, writer),
                      "report world coordinate overflow when no earlier tile blocks placement");
        capture.dungeonChecks.clear();
        fixture.check(always.can_place(positiveEdge, writer) == true,
                      "override allows anchor placement without world checks");
        fixture.check(capture.dungeonChecks.empty(), "override never queries the facade");
        fixture.check(always.collides_with_places(positiveEdge, empty) == true,
                      "the same override reports connector collisions");
        fixture.check(!always.place(positiveEdge, empty, writer),
                      "override does not bypass coordinate safety when painting");

        auto malformed =
            Json::parse(R"JSON({"metadata":{"name":"bad-local","species":"human","anchor":["bad"]},
      "parts":[{"name":"bad","rules":[],"def":["tmx","bad-local.json"]}]})JSON");
        if (!check_dungeon_part_result(fixture, malformed,
                                       "parse definition with an overflowing local TMX coordinate"))
            return;
        auto data = malformed->as<JsonObject>();
        if (!check_dungeon_part_result(fixture, data, "decode malformed definition object"))
            return;
        fixture.check(!DungeonDefinition::create(**root, *data, "/"),
                      "reject a layer origin whose flipped local y overflows");
    });

const GameTestRegistration DUNGEON_IMAGE_PALETTE(
    "DungeonPartTest", "ImagePaletteValidatesAndParsesEveryDefinitionInOrder",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_dungeon_part_result(fixture, directory, "create image palette directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_dungeon_part_result(fixture, File::remove_all(*directory),
                                      "remove image palette directory");
        });
        auto root = create_dungeon_image_root(fixture, *directory, "image-palette", {});
        if (!check_dungeon_part_result(fixture, root, "create isolated image palette root"))
            return;
        auto config = Json::parse(R"JSON([
    {"value":[17,34,51,0],"brush":[["random",[]]],"connector":true,"connector-value":"transparent alias"},
    {"value":[0,0,0,128],"brush":[["random",[]]],"connector":true,"connector-value":"half-alpha alias"},
    {"value":[255.0,255,255,255],"brush":[["random",[["playerstart"],["biomeitems"]]]],"connector":true},
    {"value":[0,0,0,255],"connector":true,"connector-value":"black first","connectForwardOnly":true,"direction":"left"},
    {"value":[255,255,255,255],"brush":[["random",[["playerstart"],["biomeitems"]]]],"connector":true,"connector-value":"white duplicate","direction":"right"},
    {"value":[0,0,0,255],"connector":true,"connector-value":"black duplicate","direction":"up"},
    {"value":[5,7,9,255],"connector":true,"connector-value":[12,0,255,128],"direction":"down"},
    {"value":[1,2,3,255],"connector":false}
  ])JSON");
        if (!check_dungeon_part_result(fixture, config, "parse palette definitions"))
            return;
        auto entries = config->as<JsonArray>();
        if (!check_dungeon_part_result(fixture, entries, "decode palette definition array"))
            return;
        using dungeon::Direction;
        using dungeon::Phase;
        constexpr std::uint64_t SEED = 781;
        for (bool reversed : {false, true}) {
            if (reversed)
                std::ranges::reverse(*entries);
            (*root)->random().seed(SEED);
            auto palette = dungeon::ImageTileset::create(**root, Json(*entries));
            if (!check_dungeon_part_result(fixture, palette,
                                           "create palette with nonopaque aliases and duplicate "
                                           "opaque keys"))
                return;
            RandomSource expected(SEED);
            std::array<std::int64_t, 4> draws;
            for (auto& draw : draws)
                draw = expected.next_i64();
            fixture.check((*root)->random().next_i64() == expected.next_i64(),
                          "suppressed nonopaque and duplicate definitions still consume their "
                          "RandomBrush seeds");
            auto lookup = [&](Vec4B color) { return (*palette)->find_tile(color); };
            auto checkConnector = [&](Vec4B color, std::string_view value, bool forwardOnly,
                                      Direction direction) {
                auto tile = lookup(color);
                fixture.check(tile && tile->get().connector &&
                                  tile->get().connector->value.utf8() == value &&
                                  tile->get().connector->forwardOnly == forwardOnly &&
                                  tile->get().connector->direction == direction,
                              Star::format("resolve connector {} for palette color {}", value,
                                           color));
            };
            checkConnector({255, 255, 255, 255}, reversed ? "white duplicate" : "255,255,255,255",
                           false, reversed ? Direction::Right : Direction::Unknown);
            checkConnector({0, 0, 0, 255}, reversed ? "black duplicate" : "black first", !reversed,
                           reversed ? Direction::Up : Direction::Left);
            checkConnector({5, 7, 9, 255}, "12,0,255,128", false, Direction::Down);
            auto disabled = lookup({1, 2, 3, 255});
            fixture.check(disabled && !disabled->get().connector,
                          "connector false keeps the tile but does not attach a connector");
            for (Vec4B color : {Vec4B(17, 34, 51, 0), Vec4B(255, 255, 255, 0), Vec4B(0, 0, 0, 128),
                                Vec4B(17, 34, 51, 255)})
                fixture.check(!lookup(color),
                              Star::format("reject nonopaque or unregistered palette color {}",
                                           color));

            auto white = lookup({255, 255, 255, 255});
            if (!fixture.check(bool(white), "find the winning white tile"))
                return;
            DungeonPartCapture capture;
            dungeon::DungeonGeneratorWriter writer(**root, capture, {}, {});
            List<Vec2F> starts;
            List<Vec2I> biomeItems;
            for (int x = 0; x < 8; ++x) {
                Vec2I const pos{x, 9};
                auto const choice = static_cast<std::size_t>(
                                        static_random_i32(draws[reversed ? 0 : 2], x, pos.y())) %
                                    2;
                if (choice == 0)
                    starts.push_back(Vec2F(pos));
                else
                    biomeItems.push_back(pos);
                for (auto phase : {Phase::BiomeItemsPhase, Phase::NpcPhase})
                    if (!check_dungeon_part_result(fixture, white->get().place(pos, phase, writer),
                                                   "paint the winning white tile"))
                        return;
            }
            if (!check_dungeon_part_result(fixture, writer.flush(), "flush palette paint"))
                return;
            fixture.check(capture.starts == starts && capture.biomeItems == biomeItems,
                          "the winning tile uses its own seed from the original definition order");
        }

        for (Json const& channel : {Json(-1), Json(256), Json(std::int64_t{4294967296}), Json(0.5),
                                    Json(-0.5), Json(1e100), Json()}) {
            fixture.check(!dungeon::ImageTileset::create(**root,
                                                         JsonArray{JsonObject{
                                                             {"value",
                                                              JsonArray{0, 0, 0, channel}}}}),
                          "validate palette alpha before narrowing or suppressing the definition");
            fixture.check(!dungeon::ImageTileset::create(**root,
                                                         JsonArray{
                                                             JsonObject{{"value",
                                                                         JsonArray{0, 0, 0, 255}},
                                                                        {"connector", true},
                                                                        {"connector-value",
                                                                         JsonArray{0, channel, 0,
                                                                                   128}}}}),
                          "validate connector array channels before narrowing");
        }
        for (String const& field :
             {String("brush"), String("rules"), String("connector"), String("connectForwardOnly"),
              String("connector-value"), String("direction")}) {
            JsonObject bad{{"value", JsonArray{1, 2, 3, 255}}, {field, Json()}};
            if (field != "connector")
                bad["connector"] = true;
            fixture.check(!dungeon::ImageTileset::create(**root, JsonArray{std::move(bad)}),
                          Star::format("palette field {} must not treat explicit null as omission",
                                       field));
        }

        Json const random = JsonArray{JsonArray{"random", JsonArray{}}};
        Json const whiteSeed =
            JsonObject{{"value", JsonArray{255, 255, 255, 255}}, {"brush", random}};
        auto rejectInOrder = [&](JsonObject bad, unsigned consumed, std::string_view error) {
            (*root)->random().seed(SEED);
            auto result = dungeon::ImageTileset::create(**root, JsonArray{whiteSeed, std::move(bad),
                                                                          whiteSeed});
            if (error.empty())
                fixture.check(!result,
                              "an invalid palette value fails before consuming its brush seed");
            else
                check_dungeon_part_error(fixture, result, error);
            RandomSource expected(SEED);
            for (unsigned i = 0; i < consumed; ++i)
                expected.next_i64();
            fixture.check((*root)->random().next_i64() == expected.next_i64(),
                          "stop the RNG stream exactly at the first failing field");
        };
        rejectInOrder({{"value", JsonArray{256, 255, 255, 255}}, {"brush", random}}, 1, {});
        rejectInOrder({{"value", JsonArray{255, 255, 255, 255}},
                       {"rules", Json()},
                       {"brush",
                        JsonArray{JsonArray{"random", JsonArray{}}, JsonArray{"bad-image-brush"}}}},
                      2, "Unknown dungeon brush: bad-image-brush");
        rejectInOrder({{"value", JsonArray{0, 0, 0, 128}},
                       {"brush", random},
                       {"rules", Json()},
                       {"connector", Json()}},
                      2, "Improper conversion to JsonArray from null");
    });

const GameTestRegistration DUNGEON_IMAGE_LAYERS(
    "DungeonPartTest", "ImageLayersKeepReaderOrderAndReportFirstPixelError", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_dungeon_part_result(fixture, directory, "create image reader directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_dungeon_part_result(fixture, File::remove_all(*directory),
                                      "remove image reader directory");
        });
        Vec4B const white(255, 255, 255, 255), black(0, 0, 0, 255), cyan(0, 255, 255, 255);
        Vec4B const unknown(68, 85, 102, 255), transparent(17, 34, 51, 0), halfAlpha(0, 0, 0, 128);
        auto root =
            create_dungeon_image_root(fixture, *directory, "image-layers",
                                      {{"small.png", 2, {white, white}},
                                       {"wide.png", 3, {black, cyan, cyan}},
                                       {"mixed.png", 2, {white, unknown}},
                                       {"bad.png",
                                        3,
                                        {unknown, white, white, white, transparent, halfAlpha}}});
        if (!check_dungeon_part_result(fixture, root, "create isolated image reader root"))
            return;
        auto config = Json::parse(R"JSON([
    {"value":[255,255,255,255],"connector":true,"connector-value":"white"},
    {"value":[0,0,0,255],"connector":true,"connector-value":"black"},
    {"value":[0,255,255,255],"connector":true,"connector-value":"cyan"},
    {"value":[17,34,51,0]}, {"value":[0,0,0,128]}
  ])JSON");
        if (!check_dungeon_part_result(fixture, config, "parse reader palette"))
            return;
        auto palette = dungeon::ImageTileset::create(**root, *config);
        if (!check_dungeon_part_result(fixture, palette, "create reader palette"))
            return;
        std::weak_ptr<dungeon::ImageTileset const> paletteLifetime = *palette;
        auto borrowed = (*palette)->find_tile(white);
        if (!fixture.check(bool(borrowed), "borrow a tile before releasing the palette owner"))
            return;
        {
            dungeon::ImagePartReader smallFirst(**root, *palette), wideFirst(**root, *palette);
            dungeon::ImagePartReader badLater(**root, *palette), badFirst(**root, *palette);
            fixture.check(smallFirst.size() == Vec2U(0, 0), "an empty reader has no nominal size");
            check_dungeon_part_result(fixture, smallFirst.for_each_tile({}),
                                      "an empty reader needs no callback for a full traversal");
            check_dungeon_part_result(fixture, smallFirst.for_each_tile_at({0, 0}, {}),
                                      "an empty reader needs no callback for a point query");
            auto load = [&](dungeon::ImagePartReader& reader, std::initializer_list<String> paths) {
                for (auto const& path : paths)
                    if (!check_dungeon_part_result(fixture, reader.read_asset(path),
                                                   Star::format("load image layer {}", path)))
                        return false;
                return true;
            };
            if (!load(smallFirst, {"/small.png", "/wide.png"}) ||
                !load(wideFirst, {"/wide.png", "/small.png"}) ||
                !load(badLater, {"/mixed.png", "/bad.png"}) ||
                !load(badFirst, {"/bad.png", "/small.png"}))
                return;
            palette->reset();
            if (!fixture.check(!paletteLifetime.expired(), "readers keep the palette alive"))
                return;

            using Events = List<std::pair<Vec2I, String>>;
            Events events;
            dungeon::TileCallback record =
                [&](Vec2I pos, dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                if (!tile.connector)
                    return std::unexpected(
                        StarException("Expected connector on the resolved image tile"));
                events.emplace_back(pos, tile.connector->value);
                return false;
            };
            for (bool reversed : {false, true}) {
                auto const& reader = reversed ? wideFirst : smallFirst;
                fixture.check(reader.size() == Vec2U(reversed ? 3 : 2, 1),
                              "the first layer sets nominal size without clipping other layers");
                Events const narrow{{{0, 0}, "white"}, {{1, 0}, "white"}};
                Events const wide{{{0, 0}, "black"}, {{1, 0}, "cyan"}, {{2, 0}, "cyan"}};
                Events expected = reversed ? wide : narrow;
                auto const& secondLayer = reversed ? narrow : wide;
                for (auto const& event : secondLayer)
                    expected.push_back(event);
                events.clear();
                if (!check_dungeon_part_result(fixture, reader.for_each_tile(record),
                                               "visit all image events"))
                    return;
                fixture.check(events == expected, "visit layers and pixels in source order, "
                                                  "including adjacent same-color pixels");
                auto const full = events;
                for (Vec2I pos : {Vec2I(0, 0), Vec2I(1, 0), Vec2I(2, 0), Vec2I(-1, 0), Vec2I(0, -1),
                                  Vec2I(3, 0), Vec2I(0, 1)}) {
                    Events filtered;
                    for (auto const& event : full)
                        if (event.first == pos)
                            filtered.push_back(event);
                    events.clear();
                    if (!check_dungeon_part_result(fixture, reader.for_each_tile_at(pos, record),
                                                   Star::format("visit image point {}", pos)))
                        return;
                    fixture.check(events == filtered,
                                  Star::format("point {} matches the filtered full order", pos));
                    auto withoutCallback = reader.for_each_tile_at(pos, {});
                    if (filtered.empty())
                        check_dungeon_part_result(fixture, withoutCallback,
                                                  "an uncovered point needs no callback");
                    else
                        check_dungeon_part_error(fixture, withoutCallback,
                                                 "Empty dungeon tile callback");
                }
                check_dungeon_part_error(fixture, reader.for_each_tile({}),
                                         "Empty dungeon tile callback");
            }

            auto checkUnknown = [&](std::expected<void, StarException> const& result,
                                    std::string_view path, Vec2I pos, std::string_view rgba) {
                if (!fixture.check(!result, "unknown image color fails traversal"))
                    return;
                std::string_view message = result.error().what();
                fixture.check(message.contains(path) && message.contains(Star::format("{}", pos)) &&
                                  message.contains(rgba),
                              message);
            };
            events.clear();
            checkUnknown(badLater.for_each_tile(record), "/mixed.png", {1, 0}, "#445566ff");
            fixture.check(events == Events{{{0, 0}, "white"}},
                          "full traversal visits only events before the first bad pixel");
            events.clear();
            checkUnknown(badLater.for_each_tile_at({0, 0}, record), "/bad.png", {0, 0},
                         "#445566ff");
            fixture.check(events == Events{{{0, 0}, "white"}},
                          "point traversal visits the good layer before the bad layer");
            checkUnknown(badFirst.for_each_tile({}), "/bad.png", {0, 0}, "#445566ff");
            checkUnknown(badFirst.for_each_tile_at({1, 1}, {}), "/bad.png", {1, 1}, "#11223300");
            checkUnknown(badFirst.for_each_tile_at({2, 1}, {}), "/bad.png", {2, 1}, "#00000080");

            StarException const callbackError("image reader callback sentinel");
            for (bool point : {false, true}) {
                for (bool fail : {false, true}) {
                    unsigned calls = 0;
                    dungeon::TileCallback stop =
                        [&](Vec2I pos,
                            dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                        ++calls;
                        fixture.check(pos == Vec2I(0, 0) && tile.connector &&
                                          tile.connector->value == "white",
                                      "the first callback receives the good pixel");
                        if (fail)
                            return std::unexpected(callbackError);
                        return true;
                    };
                    auto result = point ? badLater.for_each_tile_at({0, 0}, stop)
                                        : badLater.for_each_tile(stop);
                    if (fail)
                        fixture.check(!result && std::string_view(result.error().what()) ==
                                                     callbackError.what(),
                                      "propagate the callback error unchanged before probing later "
                                      "pixels");
                    else
                        check_dungeon_part_result(fixture, result,
                                                  "callback true stops all layers before the bad "
                                                  "pixels");
                    fixture.check(calls == 1, "never call the callback again after true or error");
                }
            }
            fixture.check(borrowed->get().connector && borrowed->get().connector->value == "white",
                          "the borrowed tile stays valid through all traversals after the original "
                          "owner is gone");
        }
        fixture.check(paletteLifetime.expired(), "destroying the readers releases the palette");
    });

const GameTestRegistration DUNGEON_IMAGE_PAINT_PLAN(
    "DungeonPartTest", "ImagePlanReplaysSeededBrushesAndDefersEmptyRandomError",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_dungeon_part_result(fixture, directory, "create image test directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_dungeon_part_result(fixture, File::remove_all(*directory),
                                      "remove image test directory");
        });
        Vec4B const red(255, 0, 0, 255), green(0, 255, 0, 255), blue(0, 0, 255, 255);
        auto root = create_dungeon_image_root(fixture, *directory, "image-paint-plan",
                                              {{"first.png", 2, {red, green}},
                                               {"second.png", 2, {green, red}},
                                               {"empty-random.png", 2, {blue, red}},
                                               {"shore.png", 2, {{1, 2, 3, 255}, {4, 5, 6, 255}}}});
        if (!check_dungeon_part_result(fixture, root, "create isolated image root"))
            return;
        (*root)->random().seed(781);
        auto config = Json::parse(R"JSON({
    "metadata":{"name":"image-plan","species":"human","anchor":["ordered"]},
    "tiles":[
      {"value":[255,0,0,255],"brush":[["random",[["playerstart"],["biomeitems"]]]]},
      {"value":[0,255,0,255],"brush":[],"rules":[["worldGenMustContainAirForeground"]]},
      {"value":[0,0,255,255],"brush":[["random",[]]]},
      {"value":[1,2,3,255],"brush":[],"rules":[["worldGenMustContainSolidBackground"],
        ["worldGenMustContainAirForeground"],["worldGenMustContainLiquid"]]},
      {"value":[4,5,6,255],"brush":[],"rules":[["worldGenMustNotContainLiquid"]]}
    ],
    "parts":[
      {"name":"ordered","rules":[],"def":["image",["first.png","second.png"]]},
      {"name":"empty-random","rules":[],"def":["image","empty-random.png"]},
      {"name":"shore","rules":[],"def":["image","shore.png"]}
    ]
  })JSON");
        if (!check_dungeon_part_result(fixture, config, "parse image dungeon definition"))
            return;
        auto data = config->as<JsonObject>();
        if (!check_dungeon_part_result(fixture, data, "decode image dungeon definition object"))
            return;
        auto definition = DungeonDefinition::create(**root, *data, "/");
        if (!check_dungeon_part_result(fixture, definition,
                                       "load image parts before an empty RandomBrush can paint"))
            return;
        auto orderedEntry = (*definition)->parts().get("ordered");
        auto emptyEntry = (*definition)->parts().get("empty-random");
        if (!fixture.check(orderedEntry && emptyEntry, "find both named image test parts"))
            return;
        auto ordered = orderedEntry->get();
        auto emptyRandom = emptyEntry->get();
        auto shoreEntry = (*definition)->parts().get("shore");
        ASSERT_TRUE(shoreEntry);
        auto shore = shoreEntry->get();
        definition->reset();  // Keep just the parts and their readers alive.

        DungeonPartCapture coast;
        dungeon::DungeonGeneratorWriter coastWriter(**root, coast, {}, {});
        coast.solidLayer = TileLayer::Background;
        coast.wet = Vec2I{10, 20};
        EXPECT_EQ(shore->can_place({10, 20}, coastWriter), true);
        EXPECT_EQ(shore->can_place({11, 20}, coastWriter), false);
        coast.flood = true;
        EXPECT_EQ(shore->can_place({10, 20}, coastWriter), false);
        coast.flood = false;
        coast.liquidError = Vec2I{11, 20};
        check_dungeon_part_error(fixture, shore->can_place({10, 20}, coastWriter),
                                 "ocean probe failed");
        coast.liquidError = coast.wet;
        coast.solidLayer = TileLayer::Foreground;
        EXPECT_EQ(shore->can_place({10, 20}, coastWriter), false);
        coast.solidLayer = TileLayer::Background;
        check_dungeon_part_error(fixture, shore->can_place({10, 20}, coastWriter),
                                 "ocean probe failed");

        DungeonPartCapture placement;
        dungeon::DungeonGeneratorWriter placementWriter(**root, placement, {}, {});
        fixture.check(ordered->can_place({10, 20}, placementWriter) == true,
                      "allow an image part with brushless tiles at a valid origin");
        fixture.check(placement.dungeonChecks ==
                          List<Vec2I>{{10, 20}, {11, 20}, {10, 20}, {11, 20}},
                      "check brushless and painted tiles in layer order, without merging duplicate "
                      "positions");
        fixture.check(placement.openChecks == List<Vec2I>{{11, 20}, {10, 20}},
                      "still apply both brushless air rules");
        placement.dungeonChecks.clear();
        placement.blocked = Vec2I(11, 20);
        fixture.check(ordered->can_place({10, 20}, placementWriter) == false,
                      "a brushless tile can reject placement");
        fixture.check(placement.dungeonChecks == List<Vec2I>{{10, 20}, {11, 20}},
                      "stop placement checks at the first blocked tile");

        using dungeon::Phase;
        constexpr std::array PHASES{Phase::ClearPhase,      Phase::WallPhase,
                                    Phase::ModsPhase,       Phase::ObjectPhase,
                                    Phase::BiomeTreesPhase, Phase::BiomeItemsPhase,
                                    Phase::WirePhase,       Phase::ItemPhase,
                                    Phase::NpcPhase,        Phase::DungeonIdPhase};
        for (Vec2I pos : {Vec2I(7, 9), Vec2I(18, 24), Vec2I(29, 35)}) {
            DungeonPartCapture planned, reference;
            dungeon::DungeonGeneratorWriter writer(**root, planned, {}, {});
            dungeon::DungeonGeneratorWriter readerWriter(**root, reference, {}, {});
            if (!check_dungeon_part_result(fixture, ordered->place(pos, {}, writer),
                                           "paint all ten phases through the plan"))
                return;
            for (auto phase : PHASES) {
                auto replayed = ordered->for_each_tile(
                    [&](Vec2I offset,
                        dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                        auto result = tile.place(pos + offset, phase, readerWriter);
                        if (!result)
                            return std::unexpected(std::move(result.error()));
                        return false;
                    });
                if (!check_dungeon_part_result(fixture, replayed,
                                               "replay every reader tile in this phase"))
                    return;
            }
            if (!check_dungeon_part_result(fixture, writer.flush(),
                                           "flush the planned image paint"))
                return;
            if (!check_dungeon_part_result(fixture, readerWriter.flush(),
                                           "flush the reference image paint"))
                return;
            fixture.check(planned.starts == reference.starts,
                          "plan and reader replay choose the same ordered spawn positions");
            fixture.check(planned.biomeItems == reference.biomeItems,
                          "plan and reader replay choose the same biome item positions");
            fixture.check(planned.starts.size() + planned.biomeItems.size() == 2u,
                          "exactly two nonempty image events are painted");
        }
        DungeonPartCapture capture;
        dungeon::DungeonGeneratorWriter writer(**root, capture, {}, {});
        for (auto x : {10, std::numeric_limits<int>::max()}) {
            // The first brush still fails before translating the second tile at x=max.
            auto error = emptyRandom->place({x, 20}, {}, writer);
            if (!fixture.check(!error, "empty RandomBrush fails at paint time"))
                return;
            fixture.check(std::string_view(error.error().what())
                              .contains("Random brush has no options"),
                          error.error().what());
        }
        fixture.check(capture.starts.empty(), "the brush failure precedes player starts");
        if (!check_dungeon_part_result(fixture, writer.flush(),
                                       "flush any event staged before the brush failure"))
            return;
        fixture.check(capture.biomeItems.empty(), "the brush failure precedes biome item paint");
    });

}  // namespace
