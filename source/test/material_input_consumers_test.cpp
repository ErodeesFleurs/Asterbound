import std;
import star.algorithm;
import star.buffer;
import star.dungeon_generator;
import star.file;
import star.format;
import star.game_types;
import star.game_test;
import star.image;
import star.item_descriptor;
import star.json;
import star.material_types;
import star.random;
import star.root;
import star.string;
import star.tileset_database;
import star.vector;
import star.world_generation;
import star.world_server;
import star.world_structure;

namespace {
using namespace Star;

bool check(bool passed, std::string_view message,
           std::source_location at = std::source_location::current()) {
    return GameTest::check(passed, message, at);
}

template <typename T>
bool check_result(std::expected<T, StarException> const& result, std::string_view message,
                  std::source_location at = std::source_location::current()) {
    return check(result.has_value(), result ? message : std::string_view(result.error().what()),
                 at);
}

Json structure_store(Json background, Json foreground) {
    return JsonObject{{"region", JsonArray{0, 0, 2, 1}},
                      {"anchorPosition", JsonArray{0, 0}},
                      {"config", JsonObject{}},
                      {"backgroundOverlays", JsonArray{}},
                      {"foregroundOverlays", JsonArray{}},
                      {"backgroundBlocks", JsonArray{std::move(background)}},
                      {"foregroundBlocks", JsonArray{std::move(foreground)}},
                      {"objects", JsonArray{}},
                      {"flaggedBlocks", JsonObject{}}};
}

const GameTestRegistration STORED_MATERIAL_VALUES(
    "WorldStructureMaterialInput", "StoredFieldsCheckWidthAndPreserveLayout", [](GameTest&) {
        Json legacy = JsonObject{{"position", JsonArray{0, 0}},
                                 {"materialId", STRUCTURE_MATERIAL_ID},
                                 {"residual", false}};
        Json explicitDefaults = JsonObject{{"position", JsonArray{0, 0}},
                                           {"materialId", STRUCTURE_MATERIAL_ID},
                                           {"residual", false},
                                           {"materialColor", 0},
                                           {"materialHue", 0},
                                           {"modId", NO_MOD_ID}};
        Json extended = JsonObject{{"position", JsonArray{1, 0}},
                                   {"materialId", 65499},
                                   {"residual", true},
                                   {"materialColor", 255},
                                   {"materialHue", 255.0},
                                   {"modId", BIOME_MOD_ID}};
        auto restored = WorldStructure::create(structure_store(legacy, extended));
        if (!check_result(restored, "read a legacy save"))
            return;
        auto stored = restored->store();
        check(stored && *stored == structure_store(explicitDefaults, extended),
              "legacy defaults, forward ID and byte extrema round-trip");

        for (std::string_view field : {"materialId", "modId", "materialColor", "materialHue"}) {
            int overflow = field.ends_with("Id") ? 65536 : 256;
            for (Json const& value :
                 std::array<Json, 5>{-1, overflow, 0.5, std::int64_t{1} << 32, "0"}) {
                auto invalid = extended.set(field, value);
                if (!check(invalid.has_value(), "prepare invalid stored field"))
                    return;
                check(!WorldStructure::create(structure_store(legacy, *invalid)),
                      Star::format("reject invalid stored {}", field));
            }
            auto nullable = explicitDefaults.set(field, Json());
            if (!check(nullable.has_value(), "prepare explicit null"))
                return;
            auto parsed = WorldStructure::create(structure_store(*nullable, extended));
            if (field == "materialId") {
                check(!parsed && parsed.error().is<JsonException>(),
                      "required material ID rejects explicit null");
            } else if (check(parsed.has_value(), "optional fields accept explicit null")) {
                auto canonical = parsed->store();
                check(canonical && *canonical == structure_store(explicitDefaults, extended),
                      "null uses the legacy default");
            }
        }
        Json missing = JsonObject{{"position", JsonArray{0, 0}}, {"residual", false}};
        auto noId = WorldStructure::create(structure_store(missing, extended));
        check(!noId && noId.error().is<JsonException>(),
              "required material ID rejects missing field");
    });

const GameTestRegistration AUTHORED_BLOCK_KEYS(
    "WorldStructureMaterialInput", "BlockImageKeyChecksChannelsAndMaterialBytes",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check(directory.has_value(), "create block key fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check(bool(File::remove_all(*directory)), "remove block key fixture directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!check(bool(File::create_directory(overlay)), "create loose asset source"))
            return;
        auto write = [&](String const& path, String const& text) {
            return File::write_file(text, File::relative_to(overlay, path));
        };
        if (!check(write("preload.config", "[]") && write("metamaterials.config", "[]") &&
                       write("client.config", R"({"defaultFootstepSound":"/unused.ogg"})"),
                   "write minimal catalog settings"))
            return;
        Buffer buffer;
        if (!check(Image::filled({1, 1}, {13, 17, 19, 255})
                           .write_png(fixture.root().logger(), buffer) &&
                       File::write_file(buffer.take_data(),
                                        File::relative_to(overlay, "blocks.png")),
                   "write block key image"))
            return;
        auto writeStructure = [&](String const& file,
                                  Json const& key) -> std::expected<void, StarException> {
            auto text =
                Json(JsonObject{{"blockImage", "blocks.png"}, {"blockKey", JsonArray{key}}}).repr();
            if (!text)
                return std::unexpected(std::move(text.error()));
            return write(file, *text);
        };
        Json valid =
            JsonObject{{"foregroundBlock", true},          {"foregroundMat", "metamaterial:biome"},
                       {"foregroundMod", "metamod:biome"}, {"foregroundMatColor", 255},
                       {"foregroundMatHue", 225},          {"backgroundBlock", true},
                       {"backgroundMatColor", Json()}};
        std::array<Json, 3> validColors{JsonArray{13.0, 17, 19}, JsonArray{13, 17, 19, 255},
                                        "#0d1113"};
        for (std::size_t i = 0; i < validColors.size(); ++i) {
            auto key = valid.set("value", validColors[i]);
            if (!check(key && writeStructure(Star::format("valid-{}.structure", i), *key),
                       "write valid block key"))
                return;
        }
        auto baseKey = valid.set("value", validColors[0]);
        if (!check(baseKey.has_value(), "prepare block key"))
            return;
        std::array<std::pair<std::string_view, Json>, 10> invalidValues{
            {{"foregroundMatColor", 256},
             {"backgroundMatColor", -1},
             {"foregroundMatHue", 0.5},
             {"backgroundMatHue", std::int64_t{1} << 32},
             {"value", JsonArray{269, 17, 19}},
             {"value", JsonArray{13, 17, 19, -1}},
             {"value", JsonArray{13, 17, "19"}},
             {"value", JsonArray{13.5, 17, 19}},
             {"value", JsonArray{13, 17}},
             {"foregroundMat", 1}}};
        for (std::size_t i = 0; i < invalidValues.size(); ++i) {
            auto const& [field, value] = invalidValues[i];
            auto key = baseKey->set(field, value);
            if (!check(key && writeStructure(Star::format("invalid-{}.structure", i), *key),
                       "write invalid block key"))
                return;
        }
        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        settings.includeUGC = false;
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        auto root = Root::create(std::move(settings));
        if (!check_result(root, "create dedicated fixture root"))
            return;
        for (std::size_t i = 0; i < validColors.size(); ++i) {
            auto structure = WorldStructure::create(**root, Star::format("/valid-{}.structure", i));
            if (!check_result(structure, "load a valid structure"))
                return;
            auto const& foreground = structure->foreground_blocks();
            auto const& background = structure->background_blocks();
            if (!check(foreground.size() == 1 && background.size() == 1,
                       "valid key matches the image pixel in both layers"))
                return;
            auto const& block = foreground[0];
            check(block.materialId == BIOME_MATERIAL_ID && block.materialMod == BIOME_MOD_ID &&
                      block.materialColor == 255 && block.materialHue == 225,
                  "registered names and raw byte values reach the structure block");
            check(background[0].materialId == STRUCTURE_MATERIAL_ID &&
                      background[0].materialColor == 0,
                  "omitted name and null variant use their legacy defaults");
        }
        for (std::size_t i = 0; i < invalidValues.size(); ++i) {
            auto invalid = WorldStructure::create(**root, Star::format("/invalid-{}.structure", i));
            check(!invalid, Star::format("reject out-of-domain block key {} (case {})",
                                         invalidValues[i].first, i));
        }
    });

const GameTestRegistration TILED_MATERIAL_SETTINGS(
    "TilesetMaterialInput", "TiledPropertiesCheckIntegerTextAndFiniteDegrees",
    [](GameTest& fixture) {
        auto create = [&](std::string_view brush, Json settings) {
            return tiled::Tileset::create(fixture.root(),
                                          JsonObject{{"tilecount", 1},
                                                     {"properties", std::move(settings)},
                                                     {"tileproperties",
                                                      JsonObject{
                                                          {"0",
                                                           JsonObject{
                                                               {brush, "forward-reference"}}}}}});
        };
        for (auto brush : {"material", "front", "back"}) {
            auto valid = create(brush, JsonObject{{"colorVariant", "255"},
                                                  {"hueshift", "-45"},
                                                  {"modhueshift", "720"},
                                                  {"mod", "forward-mod"}});
            if (check_result(valid,
                             "accept raw variant byte, signed degree and forward references")) {
                auto foreground = (*valid)->get_tile(0, TileLayer::Foreground);
                auto background = (*valid)->get_tile(0, TileLayer::Background);
                check(foreground && *foreground && (*foreground)->brushes.size() == 1 &&
                          background && *background && (*background)->brushes.size() == 2,
                      "foreground material and background clear/material retain the legacy tile "
                      "layout");
            }
            check(bool(create(brush, JsonObject{})), "accept omitted Tiled material settings");
            check(bool(create(brush, JsonObject{{"colorVariant", Json()},
                                                {"hueshift", Json()},
                                                {"modhueshift", Json()},
                                                {"mod", Json()}})),
                  "null Tiled settings remain optional");
            for (auto const& value :
                 std::array<Json, 5>{"-1", "256", "18446744073709551616", "0.5", 1})
                check(!create(brush, JsonObject{{"colorVariant", value}}),
                      "reject invalid Tiled color variant");
            for (std::string_view field : {"hueshift", "modhueshift"}) {
                for (auto const& value : std::array<Json, 4>{"nan", "inf", "-inf", 45})
                    check(!create(brush, JsonObject{{field, value}}),
                          "reject nonfinite or mistyped Tiled degree input");
            }
            check(!create(brush, JsonObject{{"mod", 1}}),
                  "mod remains a name, not a numeric material field");
        }
    });

const GameTestRegistration TILED_TILE_INDICES(
    "TilesetMaterialInput", "TilePropertiesIndicesCheckUnsignedTextAndBounds",
    [](GameTest& fixture) {
        auto create = [&](JsonObject entries) {
            return tiled::Tileset::create(
                fixture.root(),
                JsonObject{{"tilecount", 3}, {"tileproperties", std::move(entries)}});
        };
        Json tile = JsonObject{{"playerstart", "true"}};
        auto valid = create(JsonObject{{"0", tile}, {"2", tile}});
        if (!check_result(valid, "create entries at zero and at the last tile index"))
            return;
        for (auto layer : {TileLayer::Background, TileLayer::Foreground}) {
            auto first = (*valid)->get_tile(0, layer);
            auto hole = (*valid)->get_tile(1, layer);
            auto last = (*valid)->get_tile(2, layer);
            check(first && *first && hole && !*hole && last && *last,
                  "materialize both indexed tiles without filling the hole");
        }

        auto maxIndex = Star::format("{}", std::numeric_limits<std::size_t>::max());
        for (String const& index : std::array<String, 2>{"3", maxIndex}) {
            auto result = create(JsonObject{{index, tile}});
            check(!result &&
                      std::string_view(result.error().what()).contains("exceeds tileset size"),
                  "well-formed index reaches the tileset bounds check");
        }
        for (String const& index :
             std::array<String, 5>{"", "-1", "0junk", "+0", Star::format("{}0", maxIndex)}) {
            auto result = create(JsonObject{{index, tile}});
            check(!result &&
                      std::string_view(result.error().what()).contains("tileproperties index"),
                  "reject malformed or overflowing index before placing any tile");
        }
    });

class TiledIntegerCapture final : public DungeonGeneratorWorld {
public:
    explicit TiledIntegerCapture(WorldServer& world) : DungeonGeneratorWorld(world, false) {}

    std::expected<void, StarException> add_drop(Vec2F const&, ItemDescriptor const& item) override {
        count = item.count();
        return {};
    }

    std::expected<void, StarException> spawn_npc(Vec2F const&, Json const& npc) override {
        spawn = npc;
        return {};
    }

    std::optional<std::uint64_t> count;
    std::optional<Json> spawn;
};

const GameTestRegistration TILED_BRUSH_INTEGERS(
    "TilesetMaterialInput", "BrushSeedsAndItemCountsCheckUnsignedText",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        if (!check_result(storage, "create temporary world storage"))
            return;
        auto world = WorldServer::create(root, Vec2U{128, 128}, std::move(*storage));
        if (!check_result(world, "create world for the dungeon writer"))
            return;
        auto closeWorld = make_scope_exit([&] {
            check_result((*world)->close(), "close the dungeon writer world");
        });
        TiledIntegerCapture capture(**world);
        auto create = [&](std::string_view brush, JsonObject properties) {
            properties[brush] = "forward-reference";
            return tiled::Tileset::create(
                root, JsonObject{{"tilecount", 1},
                                 {"tileproperties", JsonObject{{"0", std::move(properties)}}}});
        };
        auto paint = [&](tiled::Tileset const& tileset, TileLayer layer, dungeon::Phase phase) {
            auto tile = tileset.get_tile(0, layer);
            if (!check(tile && *tile, "get the created tile"))
                return false;
            capture.count.reset();
            capture.spawn.reset();
            dungeon::DungeonGeneratorWriter writer(root, capture, {}, {});
            if (!check_result((*tile)->place({1, 1}, phase, writer), "paint the created tile"))
                return false;
            writer.finish_part();
            return check_result(writer.flush(), "flush the painted tile to the facade");
        };

        constexpr auto MAX_COUNT = std::numeric_limits<std::size_t>::max();
        auto maxCountText = Star::format("{}", MAX_COUNT);
        for (auto const& [properties, expectedCount] :
             std::array<std::pair<JsonObject, std::uint64_t>, 4>{
                 {{JsonObject{}, 1},
                  {JsonObject{{"count", Json()}}, 1},
                  {JsonObject{{"count", "0"}}, 0},
                  {JsonObject{{"count", maxCountText}}, MAX_COUNT}}}) {
            auto tile = create("item", properties);
            if (!check_result(tile, "accept the item count") ||
                !paint(**tile, TileLayer::Foreground, dungeon::Phase::ItemPhase))
                return;
            check(capture.count == expectedCount, "write the exact item count to the facade");
        }
        for (auto const& count :
             std::array<Json, 7>{"", "-1", "0junk", "+0", "null",
                                 Star::format("{}0", maxCountText), 1})
            check(!create("item", JsonObject{{"count", count}}), "reject invalid item count text");

        constexpr auto MAX_SEED = std::numeric_limits<std::uint64_t>::max();
        constexpr std::uint64_t RNG_SEED = 0x1a492ba;
        for (auto brush : {"npc", "monster"}) {
            for (auto const& [text, seed] :
                 std::array<std::pair<String, std::uint64_t>, 2>{
                     {{"0", 0}, {"18446744073709551615", MAX_SEED}}}) {
                auto tile = create(brush, JsonObject{{"seed", text}});
                if (!check_result(tile, "accept the numeric spawn seed") ||
                    !paint(**tile, TileLayer::Foreground, dungeon::Phase::NpcPhase))
                    return;
                check(capture.spawn && capture.spawn->get_uint("seed") == seed,
                      "write the exact numeric spawn seed to the facade");
            }
            for (auto const& seed :
                 std::array<Json, 7>{"", "-1", "0junk", "+0", "null", "18446744073709551616", 1})
                check(!create(brush, JsonObject{{"seed", seed}}), "reject invalid spawn seed text");
            auto nullSeed = create(brush, JsonObject{{"seed", Json()}});
            check(!nullSeed && nullSeed.error().is<JsonException>(),
                  "explicit null is not an omitted spawn seed");

            auto unseeded = create(brush, JsonObject{});
            if (!check_result(unseeded, "accept an omitted spawn seed") ||
                !paint(**unseeded, TileLayer::Foreground, dungeon::Phase::NpcPhase))
                return;
            check(capture.spawn && capture.spawn->contains("seed") == false,
                  "omitted seed remains absent when painting");

            root.random().seed(RNG_SEED);
            RandomSource expected(RNG_SEED);
            auto stable = create(brush, JsonObject{{"seed", "stable"}});
            if (!check_result(stable, "accept a stable spawn seed"))
                return;
            auto backSeed = expected.next_u64();
            auto frontSeed = expected.next_u64();
            check(root.random().next_u64() == expected.next_u64(),
                  "construct background and foreground stable seeds before painting");
            for (auto const& [layer, seed] :
                 std::array<std::pair<TileLayer, std::uint64_t>, 2>{
                     {{TileLayer::Background, backSeed}, {TileLayer::Foreground, frontSeed}}}) {
                if (!paint(**stable, layer, dungeon::Phase::NpcPhase))
                    return;
                check(capture.spawn && capture.spawn->get_uint("seed") == seed,
                      "paint each layer with its own stable seed");
            }
        }
    });
}  // namespace
