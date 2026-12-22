import std;
import star.algorithm;
import star.asset_path;
import star.assets;
import star.buffer;
import star.casting;
import star.collision_block;
import star.color;
import star.content_runtime;
import star.drawable;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.image;
import star.item;
import star.image_metadata_database;
import star.item_database;
import star.json;
import star.liquid_types;
import star.list;
import star.logging;
import star.map;
import star.material_database;
import star.material_item;
import star.material_render_profile;
import star.material_types;
import star.particle_database;
import star.rect;
import star.root;
import star.static_random;
import star.string;
import star.tile_damage;
import star.tile_drawer;
import star.unicode;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

namespace Star {

struct MaterialItemTestAccess {
    static auto const& tile_area(MaterialItem const& item, float radius, Vec2F const& position) {
        return item.tile_area_(radius, position);
    }
};

}  // namespace Star

namespace {

const GameTestRegistration
    HUE_CONVERSION("MaterialHueTest", "FiniteDegreesTruncateAndWrap", [](GameTest& fixture) {
        struct HueCase {
            float degrees;
            unsigned hue;
        };
        HueCase const cases[] = {{0.0f, 0},    {45.0f, 31},  {-45.0f, 225},  {360.0f, 0},
                                 {-360.0f, 0}, {405.0f, 31}, {-405.0f, 225}, {359.0f, 254},
                                 {-359.0f, 2}, {0.5f, 0},    {-0.5f, 0}};
        for (auto const& test : cases) {
            if (!fixture.check(material_hue_from_degrees(test.degrees) == test.hue,
                               "truncate signed degrees before wrapping to a byte"))
                return;
        }
        constexpr std::array INVALID{std::numeric_limits<float>::quiet_NaN(),
                                     std::numeric_limits<float>::infinity(),
                                     -std::numeric_limits<float>::infinity()};
        for (float const& angle : INVALID) {
            if (!fixture.check(!material_hue_from_degrees(angle),
                               "reject nonfinite degrees before integer conversion"))
                return;
        }
        for (unsigned byte = 0; byte <= 255; ++byte) {
            auto decoded = material_hue_to_degrees(static_cast<MaterialHue>(byte));
            if (!fixture.check(std::abs(static_cast<double>(decoded) - byte * 360.0 / 255.0) <
                                   0.00004,
                               "decode all hue bytes on the 255-step scale"))
                return;
        }
        fixture.check(material_hue_from_degrees(material_hue_to_degrees(255)) == 0,
                      "the final byte decodes to a full turn");
    });

const GameTestRegistration MATERIAL_ID_CLASSES(
    "MaterialTypesTest", "LegacyIdRangesAndConnectivity", [](GameTest& fixture) {
        for (unsigned word = 0; word < 65536; ++word) {
            auto id = static_cast<MaterialId>(word);
            if (is_real_material(id) != (word < 65000) || is_real_mod(id) != (word < 65520) ||
                is_connectable_material(id) != (word != 65526 && word < 65534) ||
                is_biome_material(id) != (word >= 65527 && word <= 65532) ||
                is_biome_mod(id) != (word == 65533 || word == 65534)) {
                fixture.check(false, Star::format("classification changed for stored ID {}", word));
                return;
            }
        }
    });

const GameTestRegistration MATERIAL_ITEM_WIDTH(
    "MaterialTypesTest", "ItemIdCannotAliasAnotherBlock", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto items = root.content().get<ItemDatabase>();
        if (!fixture.check(bool(items), "load item definitions"))
            return;
        auto dirt = (*items)->item_config("dirtmaterial", JsonObject{});
        if (!fixture.check(bool(dirt), "load stock material item"))
            return;
        auto dirtId = dirt->config.get<std::int64_t>("materialId");
        if (!fixture.check(bool(dirtId), "read registered dirt ID"))
            return;
        auto make = [&](Json id) -> std::expected<std::shared_ptr<MaterialItem>, StarException> {
            auto config = dirt->config.set("materialId", std::move(id));
            if (!config)
                return std::unexpected(std::move(config.error()));
            return MaterialItem::create(root, *config, dirt->directory, dirt->parameters);
        };
        if (!fixture.check(bool(make(static_cast<double>(*dirtId))),
                           "a whole-valued JSON number still selects dirt"))
            return;
        for (Json id : {Json{*dirtId + 65536}, Json{*dirtId - 65536}, Json{*dirtId + 0.5}}) {
            auto item = make(std::move(id));
            if (!fixture.check(!item, "reject a value that would alias dirt when truncated"))
                return;
        }
    });

const GameTestRegistration MATERIAL_BRUSH_CACHE(
    "MaterialTypesTest", "BrushCacheReusesQuantizedOriginAndTracksRadius", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto items = root.content().get<ItemDatabase>();
        ASSERT_TRUE(items) << items.error().what();
        auto dirt = (*items)->item_config("dirtmaterial", JsonObject{});
        ASSERT_TRUE(dirt) << dirt.error().what();
        auto item = MaterialItem::create(root, dirt->config, dirt->directory, dirt->parameters);
        ASSERT_TRUE(item) << item.error().what();

        auto area = [&](float radius, Vec2F const& aim) -> auto const& {
            return MaterialItemTestAccess::tile_area(**item, radius, aim);
        };
        List<Vec2I> const original{{-1, 1}, {-2, 1}, {-1, 2}, {-2, 2}};
        auto const& first = area(2.0f, {-1.25f, 2.125f});
        ASSERT_EQ(first, original);
        auto const& same = area(2.0f, {-1.4375f, 2.375f});
        EXPECT_EQ(same, original);

        Vec2F const boundary{-1.5f, 2.375f};
        List<Vec2I> const shifted{{-2, 1}, {-2, 2}, {-3, 1}, {-3, 2}};
        EXPECT_EQ(area(2.0f, boundary), shifted);

        // The wider brush starts at the same tile; the radius still invalidates the entry.
        List<Vec2I> const enlarged{{-1, 1}, {-2, 1}, {-1, 2}, {-2, 2}, {-3, 1},
                                   {-1, 3}, {-3, 2}, {-2, 3}, {-3, 3}};
        EXPECT_EQ(area(2.25f, boundary), enlarged);
    });

const GameTestRegistration
    MATERIAL_FALLING_BEHAVIOR("MaterialDatabaseTest", "FallingBehavior", [](GameTest& fixture) {
        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        for (auto const& [name, expected] :
             {std::pair{String("dirt"), FallingBehavior::Stationary},
              std::pair{String("redtoyblock"), FallingBehavior::Falling},
              std::pair{String("sand"), FallingBehavior::Cascading}}) {
            auto id = (*materials)->material_id(name);
            ASSERT_TRUE(id) << id.error().what();
            auto behavior = (*materials)->falling_behavior(*id);
            ASSERT_TRUE(behavior) << behavior.error().what();
            EXPECT_EQ(*behavior, expected);
        }
        for (auto id :
             {FIRST_META_MATERIAL_ID, STRUCTURE_MATERIAL_ID, EMPTY_MATERIAL_ID, NULL_MATERIAL_ID}) {
            auto behavior = (*materials)->falling_behavior(id);
            ASSERT_TRUE(behavior) << behavior.error().what();
            EXPECT_EQ(*behavior, FallingBehavior::Stationary);
        }
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));
        EXPECT_FALSE((*materials)->falling_behavior(missing));
    });

const GameTestRegistration MATERIAL_RULE_JOIN_NAMES(
    "MaterialRenderProfile", "RuleJoinNamesPreserveDefaultsCaseAndErrors", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        if (!fixture.check(bool(metadata), "load image metadata for material rules"))
            return;
        auto makeSpec = [](Json rule) -> Json {
            return JsonObject{{"representativePiece", ""},
                              {"rules", JsonObject{{"test", std::move(rule)}}},
                              {"pieces", JsonObject{}},
                              {"matches",
                               JsonArray{JsonArray{"main", JsonArray{JsonObject{
                                                               {"matchAllPoints",
                                                                JsonArray{JsonArray{JsonArray{0, 0},
                                                                                    "test"}}}}}}}}};
        };
        for (auto const& [rule, expected] :
             {std::pair{Json(JsonObject{}), MaterialJoinType::All},
              std::pair{Json(JsonObject{{"join", "aLl"}}), MaterialJoinType::All},
              std::pair{Json(JsonObject{{"join", "aNy"}}), MaterialJoinType::Any}}) {
            auto profile = parse_material_render_profile(**metadata, makeSpec(rule));
            if (!fixture.check(bool(profile), "compile material join"))
                return;
            if (!fixture.check(!profile->main_matches().empty(), "compile the root match"))
                return;
            auto points = profile->match_points(profile->main_matches().front());
            if (!fixture.check(points.size() == 1, "keep authored point"))
                return;
            fixture.check(profile->rule(points.front().ruleIndex).join == expected,
                          "preserve join default and spelling");
        }
        for (String const& name :
             {String("unknown"), String("日本語"), String(std::string_view("All\0", 4))}) {
            auto profile =
                parse_material_render_profile(**metadata, makeSpec(JsonObject{{"join", name}}));
            fixture.check(!profile && profile.error().is<MapException>(),
                          "reject unknown material join");
        }
        auto invalid =
            parse_material_render_profile(**metadata,
                                          makeSpec(JsonObject{
                                              {"join", String(std::string_view("All\xff", 4))}}));
        fixture.check(!invalid && invalid.error().is<UnicodeException>(),
                      "report malformed UTF-8 in material join");
    });

const GameTestRegistration PROFILE_GEOMETRY(
    "MaterialRenderProfile", "AtlasRowsPreserveExplicitSelectionAndWrap", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        if (!fixture.check(bool(metadata), "load image metadata"))
            return;
        String const texture = "/asterbound/modicon.png";
        auto dimensions = (*metadata)->image_size(texture);
        if (!fixture.check(bool(dimensions), "measure the actual atlas image"))
            return;
        JsonObject tile{{"texturePosition", JsonArray{1, 2}},
                        {"textureSize", JsonArray{3, 4}},
                        {"variantStride", JsonArray{5, 0}},
                        {"colorStride", JsonArray{0, 3}}};
        JsonObject spec{{"representativePiece", "tile"},
                        {"texture", texture},
                        {"variants", 2},
                        {"multiColored", true},
                        {"colorVariants", 2},
                        {"rules", JsonObject{}},
                        {"pieces", JsonObject{{"tile", tile}}},
                        {"matches", JsonArray{JsonArray{"main", JsonArray{}}}}};
        auto profile = parse_material_render_profile(**metadata, spec);
        if (!fixture.check(bool(profile), profile ? "compile atlas" : profile.error().what()))
            return;
        auto expected =
            Star::format("{}?crop=6;{};9;{}", texture, (*dimensions)[1] - 12, (*dimensions)[1] - 8);
        fixture.check(profile->piece_image("tile", 3, 2) == String(expected),
                      "explicit lookup keeps the final authored color row, wraps the random "
                      "variant and flips atlas Y");
        fixture.check(!profile->piece_image("tile", 0, 3),
                      "explicit lookup rejects an absent color");
        auto piece = profile->find_piece("tile");
        if (!fixture.check(bool(piece), "resolve tile piece"))
            return;
        auto fallback = piece->get().world_rectangle(3, 3);
        auto base = piece->get().world_rectangle(1, 0);
        fixture.check(fallback && base && fallback->get() == base->get(),
                      "world lookup falls back to color zero");
        auto crack = profile->damage_image(1.f, TileDamageType::Blockish);
        auto protection = profile->damage_image(0.f, TileDamageType::Protected);
        fixture.check(crack && crack->get().first == "/tiles/blockdamage.png:5" && protection &&
                          protection->get().first == "/tiles/blockprotection.png:1",
                      "select distinct overlay endpoints");

        spec["variants"] = 0;
        auto noVariants = parse_material_render_profile(**metadata, spec);
        if (!fixture.check(bool(noVariants), "zero variants remain loadable"))
            return;
        auto emptyPiece = noVariants->find_piece("tile");
        fixture.check(emptyPiece && !emptyPiece->get().world_rectangle(0, 0) &&
                          !noVariants->piece_image("tile", 0),
                      "an empty piece does not silently draw a rectangle");
        tile["colorStride"] = JsonArray{0, 0};
        spec["pieces"] = JsonObject{{"tile", tile}};
        spec["colorVariants"] = 255;
        spec["variants"] = 1;
        auto full = parse_material_render_profile(**metadata, spec);
        if (!fixture.check(bool(full), "compile all 256 authored rows"))
            return;
        auto lastRow = full->piece_image("tile", 0, 255);
        fixture.check(lastRow && full->piece_image("tile", 0, 0) == *lastRow,
                      "select row 255 without wrapping the row count");
        spec["variants"] = std::int64_t{1} << 32;
        fixture.check(!parse_material_render_profile(**metadata, spec),
                      "reject unrepresentable atlas size before allocation");
    });

const GameTestRegistration PROFILE_REBINDING(
    "MaterialRenderProfile", "EarlierListsKeepOriginalChildren", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        if (!fixture.check(bool(metadata), "load image metadata"))
            return;
        JsonObject spec{{"representativePiece", ""},
                        {"pieces", JsonObject{}},
                        {"rules", JsonObject{}},
                        {"matches",
                         JsonArray{JsonArray{"leaf", JsonArray{JsonObject{{"occlude", true}}}},
                                   JsonArray{"first",
                                             JsonArray{JsonObject{{"subMatches", "leaf"}}}},
                                   JsonArray{"leaf", JsonArray{JsonObject{{"occlude", false}}}},
                                   JsonArray{"main",
                                             JsonArray{JsonObject{{"subMatches", "first"}},
                                                       JsonObject{{"subMatches", "leaf"}}}}}}};
        auto profile = parse_material_render_profile(**metadata, spec);
        if (!fixture.check(bool(profile), profile ? "compile named lists" : profile.error().what()))
            return;
        auto main = profile->main_matches();
        if (!fixture.check(main.size() == 2, "keep both root branches"))
            return;
        auto first = profile->sub_matches(main[0]);
        auto newest = profile->sub_matches(main[1]);
        if (!fixture.check(first.size() == 1 && newest.size() == 1, "resolve both child lists"))
            return;
        auto original = profile->sub_matches(first.front());
        fixture.check(original.size() == 1 && original.front().occlude == true &&
                          newest.front().occlude == false,
                      "earlier references keep their binding after a name is reused");
    });

const GameTestRegistration PROFILE_BOUNDS(
    "MaterialRenderProfile", "RejectsWrappedIdsCountsAndNeighborOffsets", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        if (!fixture.check(bool(metadata), "load image metadata"))
            return;
        auto parse = [&](std::int64_t colors, std::int64_t z, std::int64_t id, std::int64_t x) {
            Json rule =
                JsonObject{{"entries", JsonArray{JsonObject{{"type", "EqualsId"}, {"id", id}}}}};
            Json match =
                JsonObject{{"matchAllPoints", JsonArray{JsonArray{JsonArray{x, 0}, "id"}}}};
            Json spec = JsonObject{{"representativePiece", ""},
                                   {"pieces", JsonObject{}},
                                   {"multiColored", true},
                                   {"colorVariants", colors},
                                   {"zLevel", z},
                                   {"rules", JsonObject{{"id", rule}}},
                                   {"matches", JsonArray{JsonArray{"main", JsonArray{match}}}}};
            return parse_material_render_profile(**metadata, spec);
        };
        constexpr std::int64_t HIGH_BIT = std::int64_t{1} << 32;
        auto valid = parse(255, HIGH_BIT - 1, 65535, -2);
        fixture.check(valid && valid->colorVariants == 255 && valid->zLevel == HIGH_BIT - 1,
                      "accept representable counts and sort keys without requiring a texture for "
                      "an empty piece table");
        fixture.check(!parse(256, 0, 1, 0), "color count cannot alias zero");
        fixture.check(!parse(0, HIGH_BIT, 1, 0), "sort key cannot alias the lowest layer");
        fixture.check(!parse(0, 0, 65536, 0), "EqualsId cannot alias material zero");
        fixture.check(!parse(0, 0, 1, std::numeric_limits<int>::min()) && !parse(0, 0, 1, HIGH_BIT),
                      "reject distant neighbors before absolute value or narrowing");
    });

JsonObject material_fixture(std::int64_t id, String name = "fixture") {
    return {{"materialId", id}, {"materialName", std::move(name)}, {"category", "fixture"}};
}

const GameTestRegistration MATERIAL_PREVIEW(
    "MaterialTypesTest", "GeneratedPreviewKeepsAtlasSeedAndRetries", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto put = [&](String const& name, String const& contents) {
            return File::write_file(contents, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(put("preview.template", R"json({
          "representativePiece":"tile", "texture":"/previewatlas.png", "variants":4,
          "pieces":{
            "tile":{"texturePosition":[0,0],"textureSize":[4,4],"variantStride":[4,0]},
            "edge":{"texturePosition":[0,4],"textureSize":[4,4],"variantStride":[4,0]}
          },
          "rules":{
            "self":{"entries":[{"type":"EqualsSelf","matchHue":true}]},
            "space":{"entries":[{"type":"Connects","inverse":true}]}
          },
          "matches":[["main",[
            {"requiredLayer":"foreground","matchAllPoints":[
              [[0,0],"self"],[[-2,0],"space"],[[1,0],"space"],[[0,2],"space"]
            ],"pieces":[["tile",[0,0]]],"subMatches":[{"pieces":[["edge",[8,0]]]}]}
          ]]]
        })json"));
        Buffer atlas;
        ASSERT_TRUE(
            Image::filled({16, 8}, {13, 17, 19, 255}).write_png(fixture.root().logger(), atlas));
        ASSERT_TRUE(
            File::write_file(atlas.take_data(), File::relative_to(overlay, "previewatlas.png")));

        auto stockMaterials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(stockMaterials) << stockMaterials.error().what();
        struct PreviewCase {
            MaterialId id;
            std::string_view collision;
            TileDrawer::TerrainLayer layer;
        };
        using enum TileDrawer::TerrainLayer;
        constexpr std::array CASES{PreviewCase{64000, "block", Foreground},
                                   PreviewCase{64001, "platform", Midground}};
        for (auto const& test : CASES) {
            ASSERT_FALSE((*stockMaterials)->is_valid_material_id(test.id));
            auto name = Star::format("asterboundpreview{}", test.id);
            auto material = material_fixture(test.id, name);
            material["collisionKind"] = String(test.collision);
            material["renderTemplate"] = "/preview.template";
            material["renderParameters"] = JsonObject{};
            auto text = Json(std::move(material)).repr();
            ASSERT_TRUE(text) << text.error().what();
            ASSERT_TRUE(put(name + ".material", *text));
        }

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile.reset();
        settings.logDirectory.reset();
        settings.logFile.reset();
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto drawer = TileDrawer::create(**root);
        ASSERT_TRUE(drawer) << drawer.error().what();
        auto missingDrawer = TileDrawer::create(fixture.root());
        ASSERT_TRUE(missingDrawer) << missingDrawer.error().what();
        auto metadata = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();
        auto items = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(items) << items.error().what();
        auto dirt = (*items)->item_config("dirtmaterial", JsonObject{});
        ASSERT_TRUE(dirt) << dirt.error().what();

        constexpr Vec2I FIRST_POSITION{-39, 17};
        for (auto const& test : CASES) {
            auto config = dirt->config.set("materialId", test.id);
            ASSERT_TRUE(config) << config.error().what();
            auto item = MaterialItem::create(**root, *config, dirt->directory,
                                             JsonObject{{"materialHueShift", 90}});
            ASSERT_TRUE(item) << item.error().what();

            // Cold item cache with a real drawer, authored match graph and atlas.
            auto first = (*item)->generated_preview(std::ref(**drawer), FIRST_POSITION);
            ASSERT_TRUE(first) << first.error().what();
            auto const& drawables = first->get();
            ASSERT_EQ(drawables.size(), 2);
            auto cropX = [&](Vec2I const& seed) {
                return (static_random_u32(seed[0], seed[1], static_cast<int>(test.layer), "main") %
                        4) *
                       4;
            };
            auto hue = material_hue_to_degrees((*item)->material_hue_shift());
            auto imagePath = [&](Vec2I const& seed, int cropY) {
                auto x = cropX(seed);
                return Star::format("/previewatlas.png?crop={};{};{};{}?hueshift={}", x, cropY,
                                    x + 4, cropY + 4, hue);
            };
            for (std::size_t i = 0; i != drawables.size(); ++i) {
                auto const& drawable = drawables[i];
                ASSERT_TRUE(drawable.is_image());
                auto cropY = i == 0 ? 4 : 0;
                EXPECT_EQ(AssetPath::join(drawable.image_part().image),
                          imagePath(FIRST_POSITION, cropY));
            }
            auto bounds = Drawable::bound_box_all(**metadata, drawables, true);
            ASSERT_TRUE(bounds) << bounds.error().what();
            ASSERT_FALSE(bounds->is_empty());
            EXPECT_EQ(bounds->center(), Vec2F());
            EXPECT_EQ(drawables[1].position - drawables[0].position, Vec2F(1, 0));
            auto expected = drawables;

            auto icons = (*item)->icon_drawables();
            ASSERT_TRUE(icons) << icons.error().what();
            auto fallback = (*item)->generated_preview(std::nullopt);
            ASSERT_TRUE(fallback) << fallback.error().what();
            EXPECT_EQ(fallback->get(), *icons);
            for (int attempt = 0; attempt != 2; ++attempt) {
                auto failed = (*item)->generated_preview(std::ref(**missingDrawer), FIRST_POSITION);
                ASSERT_FALSE(failed);
                EXPECT_TRUE(failed.error().is<MaterialException>());
            }
            auto retained = (*item)->generated_preview(std::nullopt, FIRST_POSITION);
            ASSERT_TRUE(retained) << retained.error().what();
            EXPECT_EQ(retained->get(), *icons);
            auto retried = (*item)->generated_preview(std::ref(**drawer), FIRST_POSITION);
            ASSERT_TRUE(retried) << retried.error().what();
            EXPECT_EQ(retried->get(), expected);

            // Keep the equivalence/retry path above independent of the cache-key
            // regression: both the tooltip and the drop can be the first caller.
            constexpr Vec2I TOOLTIP_POSITION{};
            constexpr std::array DROP_POSITIONS{FIRST_POSITION, Vec2I{-40, 17}, Vec2I{-41, 17},
                                                Vec2I{-42, 17}, Vec2I{-43, 17}};
            auto drop = std::ranges::find_if(DROP_POSITIONS, [&](Vec2I const& seed) {
                return cropX(seed) != cropX(TOOLTIP_POSITION);
            });
            ASSERT_NE(drop, DROP_POSITIONS.end());
            auto checkVariant = [&](List<Drawable> const& preview, Vec2I const& seed) {
                ASSERT_EQ(preview.size(), 2);
                ASSERT_TRUE(preview.front().is_image());
                EXPECT_EQ(AssetPath::join(preview.front().image_part().image), imagePath(seed, 4));
            };
            auto droppedFirst = (*item)->generated_preview(std::ref(**drawer), *drop);
            ASSERT_TRUE(droppedFirst) << droppedFirst.error().what();
            checkVariant(droppedFirst->get(), *drop);
            auto clonedItem = (*item)->clone();
            ASSERT_TRUE(clonedItem) << clonedItem.error().what();
            auto clone = as_ref<MaterialItem>(**clonedItem);
            ASSERT_TRUE(clone);
            auto cloneTooltip = clone->get().preview(std::ref(**drawer));
            ASSERT_TRUE(cloneTooltip) << cloneTooltip.error().what();
            checkVariant(*cloneTooltip, TOOLTIP_POSITION);
            auto cloneDrop = clone->get().generated_preview(std::ref(**drawer), *drop);
            ASSERT_TRUE(cloneDrop) << cloneDrop.error().what();
            checkVariant(cloneDrop->get(), *drop);

            auto tooltipAfterDrop = (*item)->preview(std::ref(**drawer));
            ASSERT_TRUE(tooltipAfterDrop) << tooltipAfterDrop.error().what();
            checkVariant(*tooltipAfterDrop, TOOLTIP_POSITION);
            auto tooltipFirst = MaterialItem::create(**root, *config, dirt->directory,
                                                     JsonObject{{"materialHueShift", 90}});
            ASSERT_TRUE(tooltipFirst) << tooltipFirst.error().what();
            auto tooltip = (*tooltipFirst)->preview(std::ref(**drawer));
            ASSERT_TRUE(tooltip) << tooltip.error().what();
            checkVariant(*tooltip, TOOLTIP_POSITION);
            auto dropAfterTooltip = (*tooltipFirst)->generated_preview(std::ref(**drawer), *drop);
            ASSERT_TRUE(dropAfterTooltip) << dropAfterTooltip.error().what();
            checkVariant(dropAfterTooltip->get(), *drop);
            // A same-position hit must still validate the drawer's provider.
            auto wrongRoot = (*tooltipFirst)->generated_preview(std::ref(**missingDrawer), *drop);
            ASSERT_FALSE(wrongRoot);
            EXPECT_TRUE(wrongRoot.error().is<MaterialException>());
            if (test.id == CASES.back().id) {
                auto const oldColor = dropAfterTooltip->get().front().color;
                auto const newColor = Color::rgb(13, 17, 19);
                ASSERT_NE(oldColor, newColor);
                ASSERT_TRUE(
                    put("rendering.config.patch", R"({"foregroundLayerColor":[13,17,19,255]})"));
                {
                    auto binding = (*root)->content().pin();
                    ASSERT_TRUE((*root)->reload());
                    auto pinned = (*tooltipFirst)->generated_preview(std::ref(**drawer), *drop);
                    ASSERT_TRUE(pinned) << pinned.error().what();
                    EXPECT_EQ(pinned->get().front().color, oldColor);
                }
                auto refreshed = (*tooltipFirst)->generated_preview(std::ref(**drawer), *drop);
                ASSERT_TRUE(refreshed) << refreshed.error().what();
                EXPECT_EQ(refreshed->get().front().color, newColor);
            }
        }
    });

JsonObject mod_fixture(std::int64_t id, String name = "fixture") {
    return {{"modId", id}, {"modName", std::move(name)}};
}

std::expected<std::shared_ptr<MaterialDatabase>, StarException>
load_material_fixtures(GameTest& fixture, String const& directory, Logger& logger,
                       std::initializer_list<std::pair<String, Json>> files,
                       Json const& metamaterials = JsonArray{}) {
    auto write = [&](String const& name, Json const& json) -> std::expected<void, StarException> {
        auto path = File::relative_to(directory, name);
        auto parent = File::create_directories(File::dir_name(path));
        if (!parent)
            return std::unexpected(std::move(parent.error()));
        auto contents = json.print_json();
        if (!contents)
            return std::unexpected(std::move(contents.error()));
        return File::write_file(*contents, path);
    };
    for (auto const& [name, json] :
         std::initializer_list<std::pair<String, Json>>{{"preload.config", JsonArray{}},
                                                        {"metamaterials.config", metamaterials},
                                                        {"client.config",
                                                         JsonObject{{"defaultFootstepSound",
                                                                     "/fixture.ogg"}}},
                                                        {"tiles/defaultDamage.config",
                                                         JsonObject{{"damageFactors", JsonObject{}},
                                                                    {"damageRecovery", 0}}}}) {
        auto written = write(name, json);
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    for (auto const& [name, json] : files) {
        auto written = write(name, json);
        if (!written)
            return std::unexpected(std::move(written.error()));
    }

    auto& root = fixture.root();
    auto particles = root.content().get<ParticleDatabase>();
    if (!particles)
        return std::unexpected(std::move(particles.error()));
    auto imageMetadata = root.content().get<ImageMetadataDatabase>();
    if (!imageMetadata)
        return std::unexpected(std::move(imageMetadata.error()));
    Assets::Settings settings{};
    settings.workerPoolSize = 1;
    settings.assetTimeToLive = 10;
    auto assets = Assets::create(logger, root.random(), root.log_map(), settings, {directory});
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return MaterialDatabase::create(**assets, **particles, **imageMetadata, logger, root.random());
}

const GameTestRegistration MATERIAL_CATALOG_GUARDS(
    "MaterialDatabaseTest", "RejectsInvalidRegistrationAndFieldWidths", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create isolated material fixtures"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove material fixtures"); });
        Logger logger;
        unsigned caseNumber = 0;
        auto reject = [&](String const& filename, Json spec, std::string_view field,
                          bool requireField = true) {
            auto loaded =
                load_material_fixtures(fixture,
                                       File::relative_to(*directory, std::to_string(caseNumber++)),
                                       logger, {{filename, std::move(spec)}});
            fixture.check(!loaded && loaded.error().is<MaterialException>() &&
                              loaded.error().what().contains(filename.utf8()) &&
                              (!requireField || loaded.error().what().contains(field)),
                          std::format("{} rejects {}: {}", filename.utf8(), field,
                                      loaded ? "unexpectedly loaded" : loaded.error().what()));
        };

        constexpr auto ID_OVERFLOW = std::int64_t{std::numeric_limits<MaterialId>::max()} + 1;
        constexpr auto LIQUID_OVERFLOW = std::int64_t{std::numeric_limits<LiquidId>::max()} + 1;
        constexpr auto HARVEST_OVERFLOW = std::int64_t{std::numeric_limits<unsigned>::max()} + 1;
        for (auto id : {std::int64_t{-1}, std::int64_t{FIRST_META_MATERIAL_ID}, ID_OVERFLOW + 1})
            reject("fixture.material", material_fixture(id), "materialId");
        for (auto id : {std::int64_t{-1}, std::int64_t{FIRST_META_MOD}, ID_OVERFLOW + 1})
            reject("fixture.matmod", mod_fixture(id), "modId");

        constexpr std::pair<std::string_view, std::int64_t> MATERIAL_LIMITS[] =
            {{"tillableMod", ID_OVERFLOW}, {"requiredHarvestLevel", HARVEST_OVERFLOW}};
        for (auto const& [field, overflow] : MATERIAL_LIMITS) {
            for (auto value : {std::int64_t{-1}, overflow}) {
                auto material = material_fixture(1);
                material[String(field)] = value;
                reject("fixture.material", std::move(material), field);
            }
        }
        for (auto value : {std::int64_t{-1}, HARVEST_OVERFLOW}) {
            auto mod = mod_fixture(1);
            mod["harvestLevel"] = value;
            reject("fixture.matmod", std::move(mod), "harvestLevel");
        }
        for (bool mod : {false, true}) {
            std::string_view transform = mod ? "transformModId" : "transformMaterialId";
            std::pair<std::string_view, std::int64_t> limits[] = {{"liquidId", -1},
                                                                  {"liquidId", LIQUID_OVERFLOW},
                                                                  {transform, -1},
                                                                  {transform, ID_OVERFLOW}};
            for (auto const& [field, value] : limits) {
                auto spec = mod ? mod_fixture(1) : material_fixture(1);
                JsonObject rule{{"liquidId", 1}};
                rule[String(field)] = value;
                spec["liquidInteractions"] = JsonArray{std::move(rule)};
                reject(mod ? String("fixture.matmod") : String("fixture.material"), std::move(spec),
                       field);
            }
        }

        for (bool mod : {false, true}) {
            auto spec = mod ? mod_fixture(1) : material_fixture(1);
            spec["shortdescription"] = false;
            reject(mod ? String("fixture.matmod") : String("fixture.material"), std::move(spec),
                   "shortdescription", false);
        }

        auto bothDeclarations = [](StarException const& error, std::string_view a,
                                   std::string_view b) {
            auto brief = exception_summary(error);
            return brief.contains(a) && brief.contains(b) &&
                   brief.contains("first declaration provider: asset source '") &&
                   brief.contains("Asset provider: asset source '");
        };
        for (bool duplicateId : {false, true}) {
            auto secondId = duplicateId ? 1 : 2;
            auto secondName = duplicateId ? String("other") : String("fixture");
            auto materials =
                load_material_fixtures(fixture,
                                       File::relative_to(*directory, std::to_string(caseNumber++)),
                                       logger,
                                       {{"a.material", material_fixture(1)},
                                        {"b.material", material_fixture(secondId, secondName)}});
            fixture.check(!materials && materials.error().is<MaterialException>() &&
                              bothDeclarations(materials.error(), "/a.material", "/b.material"),
                          materials ? "reject duplicate material identity"
                                    : materials.error().what());
            auto mods =
                load_material_fixtures(fixture,
                                       File::relative_to(*directory, std::to_string(caseNumber++)),
                                       logger,
                                       {{"a.matmod", mod_fixture(1)},
                                        {"b.matmod", mod_fixture(secondId, secondName)}});
            fixture.check(!mods && mods.error().is<MaterialException>() &&
                              bothDeclarations(mods.error(), "/a.matmod", "/b.matmod"),
                          mods ? "reject duplicate mod identity" : mods.error().what());
        }
    });

class MetamaterialLog final : public LogSink {
public:
    MetamaterialLog() {
        set_level(LogLevel::Info);
    }

    std::expected<void, StarException> log(std::string_view message, LogLevel) override {
        if (message.contains("metamaterial:"))
            messages.emplace_back(message);
        return {};
    }

    std::vector<std::string> messages;
};

const GameTestRegistration MATERIAL_META_CATALOG(
    "MaterialDatabaseTest", "LogsAndSkipsInvalidMetamaterials", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create isolated metamaterial fixtures"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove metamaterial fixtures");
        });
        Logger logger;
        auto sink = std::make_shared<MetamaterialLog>();
        logger.add_sink(sink);
        constexpr auto META_ID = FIRST_META_MATERIAL_ID;
        constexpr auto WRAPPED_ID =
            std::int64_t{std::numeric_limits<MaterialId>::max()} + 1 + META_ID;
        auto meta = [](String name, std::int64_t id) -> Json {
            return JsonObject{{"name", std::move(name)},
                              {"materialId", id},
                              {"collisionKind", "platform"}};
        };
        auto loaded =
            load_material_fixtures(fixture, *directory, logger, {},
                                   JsonArray{meta("negative", -1), meta("wrapped", WRAPPED_ID),
                                             meta("real", META_ID - 1),
                                             meta("engine", FIRST_ENGINE_META_MATERIAL_ID),
                                             meta("fixture", META_ID), meta("collision", META_ID),
                                             meta("fixture", META_ID + 1),
                                             meta("next", META_ID + 2)});
        if (!fixture.check(bool(loaded), loaded ? "load catalog after logging invalid metamaterials"
                                                : loaded.error().what()))
            return;
        auto const& catalog = **loaded;
        constexpr std::string_view SKIPPED[] = {"negative", "wrapped",   "real",
                                                "engine",   "collision", "fixture"};
        for (auto name : SKIPPED) {
            auto qualified = "metamaterial:" + std::string(name);
            fixture.check(std::ranges::any_of(sink->messages,
                                              [&](std::string const& message) {
                                                  return message.contains(qualified);
                                              }),
                          "log skipped " + qualified);
            if (name != "fixture")
                fixture.check(!catalog.is_material_name(String(qualified)), "skip " + qualified);
        }
        fixture.check(catalog.is_meta_material_name("metamaterial:fixture") &&
                          catalog.material_id("metamaterial:fixture") == META_ID &&
                          !catalog.is_valid_material_id(META_ID + 1) &&
                          catalog.material_id("metamaterial:next") == META_ID + 2,
                      "retain first registration and continue loading after duplicates");
        fixture.check(catalog.material_collision_kind(META_ID) == CollisionKind::Platform &&
                          catalog.blocks_liquid_flow(META_ID) == false &&
                          catalog.material_collision_kind(META_ID + 1) == CollisionKind::Block &&
                          !catalog.blocks_liquid_flow(META_ID + 1),
                      "registered meta flags differ from an unregistered meta-range ID");
    });

const GameTestRegistration MATERIAL_CATALOG_LOOKUP(
    "MaterialDatabaseTest", "PreservesBorrowedAssetsAndLookupSemantics", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create isolated lookup fixtures"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove lookup fixtures"); });
        Logger logger;
        constexpr MaterialId MATERIAL_ID = 1;
        constexpr MaterialId NEXT_MATERIAL_ID = 2;
        constexpr ModId MOD_ID = 1;
        constexpr ModId NEXT_MOD_ID = 2;

        auto material = material_fixture(MATERIAL_ID);
        material["description"] = "material fallback";
        material["shortdescription"] = "material short";
        material["humanDescription"] = "human material";
        material["avianDescription"] = false;
        material["soil"] = true;
        material["foregroundOnly"] = true;
        material["tillableMod"] = NEXT_MOD_ID;
        material["renderTemplate"] = "probe.template";
        material["renderParameters"] = JsonObject{{"foregroundLightTransparent", true}};
        material["requiredHarvestLevel"] = 7;
        material["harvestLevel"] = "not read for a material";
        material["liquidInteractions"] =
            JsonArray{JsonObject{{"liquidId", std::numeric_limits<LiquidId>::max()},
                                 {"transformMaterialId", NEXT_MATERIAL_ID},
                                 {"consumeLiquid", 0.25},
                                 {"topOnly", true}},
                      JsonObject{{"liquidId", 0}, {"transformMaterialId", NULL_MATERIAL_ID}},
                      JsonObject{{"liquidId", 1}, {"transformMaterialId", FIRST_META_MATERIAL_ID}}};
        auto nextMaterial = material_fixture(NEXT_MATERIAL_ID, "second");
        nextMaterial["tillableMod"] = NO_MOD_ID;
        nextMaterial["liquidInteractions"] =
            JsonArray{JsonObject{{"liquidId", std::numeric_limits<LiquidId>::max()},
                                 {"transformMaterialId", MATERIAL_ID}},
                      JsonObject{{"liquidId", 1}}};

        auto mod = mod_fixture(MOD_ID);
        mod["description"] = "mod fallback";
        mod["shortdescription"] = "mod short";
        mod["humanDescription"] = "human mod";
        mod["avianDescription"] = false;
        mod["tilled"] = true;
        mod["breaksWithTile"] = true;
        mod["renderTemplate"] = "probe.template";
        mod["renderParameters"] = JsonObject{};
        mod["harvestLevel"] = 9;
        mod["requiredHarvestLevel"] = "not read for a mod";
        mod["liquidInteractions"] =
            JsonArray{JsonObject{{"liquidId", std::numeric_limits<LiquidId>::max()},
                                 {"transformModId", NEXT_MOD_ID},
                                 {"consumeLiquid", 0.5},
                                 {"topOnly", true}},
                      JsonObject{{"liquidId", 0}, {"transformModId", NO_MOD_ID}},
                      JsonObject{{"liquidId", 1}, {"transformModId", BIOME_MOD_ID}}};
        auto nextMod = mod_fixture(NEXT_MOD_ID, "second");
        nextMod["shortdescription"] = Json{};
        nextMod["harvestLevel"] = std::numeric_limits<unsigned>::max();
        nextMod["liquidInteractions"] =
            JsonArray{JsonObject{{"liquidId", std::numeric_limits<LiquidId>::max()},
                                 {"transformModId", MOD_ID}},
                      JsonObject{{"liquidId", 1}}};

        auto renderTemplate = [](unsigned zLevel) -> Json {
            return JsonObject{{"zLevel", zLevel},
                              {"representativePiece", ""},
                              {"rules", JsonObject{}},
                              {"pieces", JsonObject{}},
                              {"matches", JsonArray{JsonArray{"main", JsonArray{}}}}};
        };
        auto loaded = load_material_fixtures(fixture, *directory, logger,
                                             {{"nested/a.material", std::move(material)},
                                              {"nested/a.matmod", std::move(mod)},
                                              {"nested/z.material", std::move(nextMaterial)},
                                              {"nested/z.matmod", std::move(nextMod)},
                                              {"probe.template", renderTemplate(3)},
                                              {"nested/probe.template", renderTemplate(5)}});
        if (!fixture.check(bool(loaded), loaded ? "load lookup fixtures" : loaded.error().what()))
            return;
        auto const& catalog = **loaded;

        fixture.check(catalog.material_id("fixture") == MATERIAL_ID &&
                          catalog.mod_id("fixture") == MOD_ID &&
                          catalog.is_material_name("fixture") &&
                          !catalog.is_meta_material_name("fixture") &&
                          catalog.is_valid_material_id(MATERIAL_ID) &&
                          catalog.is_valid_mod_id(MOD_ID),
                      "register real materials and mods with independent names");
        fixture.check(catalog.is_material_name("metamaterial:empty") &&
                          catalog.is_meta_material_name("metamaterial:empty") &&
                          catalog.is_valid_material_id(EMPTY_MATERIAL_ID) &&
                          catalog.is_valid_mod_id(NO_MOD_ID) &&
                          catalog.is_mod_name("metamod:none") &&
                          catalog.mod_id("metamod:none") == NO_MOD_ID,
                      "built-in meta names and IDs are registered too");
        fixture.check(catalog.is_soil(MATERIAL_ID) == true &&
                          catalog.blocks_liquid_flow(MATERIAL_ID) == true &&
                          catalog.supports_mod(MATERIAL_ID, MOD_ID) == true &&
                          catalog.is_tilled_mod(MOD_ID) == true &&
                          catalog.mod_breaks_with_tile(MOD_ID) == true &&
                          catalog.can_place_in_layer(MATERIAL_ID, TileLayer::Foreground) == true &&
                          catalog.can_place_in_layer(MATERIAL_ID, TileLayer::Background) == false,
                      "real records retain configured flags and block defaults");
        fixture.check(catalog.is_soil(STRUCTURE_MATERIAL_ID) == false &&
                          catalog.blocks_liquid_flow(STRUCTURE_MATERIAL_ID) == true &&
                          catalog.blocks_liquid_flow(EMPTY_MATERIAL_ID) == false &&
                          catalog.is_tilled_mod(NO_MOD_ID) == false &&
                          catalog.mod_breaks_with_tile(NO_MOD_ID) == false &&
                          catalog.supports_mod(STRUCTURE_MATERIAL_ID, MOD_ID) == false &&
                          catalog.supports_mod(STRUCTURE_MATERIAL_ID, NO_MOD_ID) == true,
                      "meta properties and explicit NoMod support preserve their defaults");

        constexpr auto MAX_LIQUID = std::numeric_limits<LiquidId>::max();
        auto materialForward = catalog.liquid_material_interaction(MAX_LIQUID, MATERIAL_ID);
        auto materialBack = catalog.liquid_material_interaction(MAX_LIQUID, NEXT_MATERIAL_ID);
        auto modForward = catalog.liquid_mod_interaction(MAX_LIQUID, MOD_ID);
        auto modBack = catalog.liquid_mod_interaction(MAX_LIQUID, NEXT_MOD_ID);
        // Mutual references exercise a forward target regardless of scan order.
        fixture.check(materialForward && materialForward->transformTo == NEXT_MATERIAL_ID &&
                          materialForward->consumeLiquid == 0.25f && materialForward->topOnly &&
                          materialBack && materialBack->transformTo == MATERIAL_ID && modForward &&
                          modForward->transformTo == NEXT_MOD_ID &&
                          modForward->consumeLiquid == 0.5f && modForward->topOnly && modBack &&
                          modBack->transformTo == MOD_ID,
                      "preserve forward transforms and the largest liquid ID");
        auto materialSentinel = catalog.liquid_material_interaction(0, MATERIAL_ID);
        auto materialMeta = catalog.liquid_material_interaction(1, MATERIAL_ID);
        auto materialDefault = catalog.liquid_material_interaction(1, NEXT_MATERIAL_ID);
        fixture.check(materialSentinel && materialSentinel->transformTo == NULL_MATERIAL_ID &&
                          materialMeta && materialMeta->transformTo == FIRST_META_MATERIAL_ID &&
                          materialDefault && materialDefault->transformTo == NULL_MATERIAL_ID &&
                          !materialDefault->topOnly && materialDefault->consumeLiquid == 0 &&
                          !catalog.is_valid_material_id(FIRST_META_MATERIAL_ID),
                      "stored material transforms may reference sentinels or unregistered "
                      "meta-range IDs");
        auto modSentinel = catalog.liquid_mod_interaction(0, MOD_ID);
        auto modMeta = catalog.liquid_mod_interaction(1, MOD_ID);
        auto modDefault = catalog.liquid_mod_interaction(1, NEXT_MOD_ID);
        fixture.check(modSentinel && modSentinel->transformTo == NO_MOD_ID && modMeta &&
                          modMeta->transformTo == BIOME_MOD_ID && modDefault &&
                          modDefault->transformTo == NO_MOD_ID && !modDefault->topOnly &&
                          modDefault->consumeLiquid == 0 &&
                          catalog.tilled_mod_for(MATERIAL_ID) == NEXT_MOD_ID &&
                          catalog.tilled_mod_for(NEXT_MATERIAL_ID) == NO_MOD_ID,
                      "preserve sentinel and forward mod IDs in reactions and tillableMod");

        fixture.check(catalog.material_description(MATERIAL_ID) == String("material fallback") &&
                          catalog.material_description(MATERIAL_ID, "floran") ==
                              String("material fallback") &&
                          catalog.material_description(MATERIAL_ID, "human") ==
                              String("human material") &&
                          catalog.material_short_description(MATERIAL_ID) ==
                              String("material short"),
                      "material descriptions honor fallback, species and short values");
        fixture.check(catalog.mod_description(MOD_ID) == String("mod fallback") &&
                          catalog.mod_description(MOD_ID, "floran") == String("mod fallback") &&
                          catalog.mod_description(MOD_ID, "human") == String("human mod") &&
                          catalog.mod_short_description(MOD_ID) == String("mod short"),
                      "mod descriptions honor fallback, species and short values");
        auto badMaterialDescription = catalog.material_description(MATERIAL_ID, "avian");
        auto badModDescription = catalog.mod_description(MOD_ID, "avian");
        fixture.check(!badMaterialDescription &&
                          badMaterialDescription.error().is<JsonException>() &&
                          !badModDescription && badModDescription.error().is<JsonException>() &&
                          catalog.material_description(NEXT_MATERIAL_ID) == String{} &&
                          catalog.mod_description(NEXT_MOD_ID) == String{} &&
                          catalog.material_short_description(NEXT_MATERIAL_ID) == String{} &&
                          catalog.mod_short_description(NEXT_MOD_ID) == String{},
                      "malformed species values fail on lookup, while omitted descriptions return "
                      "empty strings");

        auto materialAsset = catalog.material_asset(MATERIAL_ID);
        auto modAsset = catalog.mod_asset(MOD_ID);
        fixture.check(materialAsset && *materialAsset &&
                          (**materialAsset).get().path == String("/nested/a.material") &&
                          (**materialAsset).get().config.get<String>("materialName") ==
                              String("fixture") &&
                          modAsset && *modAsset &&
                          (**modAsset).get().path == String("/nested/a.matmod") &&
                          (**modAsset).get().config.get<String>("modName") == String("fixture"),
                      "each real asset supplies its original path and config together");
        auto metaMaterialAsset = catalog.material_asset(FIRST_META_MATERIAL_ID);
        auto metaModAsset = catalog.mod_asset(FIRST_META_MOD);
        fixture.check(metaMaterialAsset && !*metaMaterialAsset && metaModAsset && !*metaModAsset &&
                          !catalog.material_asset(0) && !catalog.mod_asset(0),
                      "reserved-range asset lookups are empty, but real holes are errors");

        auto materialRender = catalog.material_render_profile(MATERIAL_ID);
        auto modRender = catalog.mod_render_profile(MOD_ID);
        static_assert(
            std::same_as<decltype(materialRender),
                         std::optional<std::reference_wrapper<MaterialRenderProfile const>>>);
        static_assert(std::same_as<decltype(modRender), decltype(materialRender)>);
        fixture.check(materialRender && materialRender->get().zLevel == 5 && modRender &&
                          modRender->get().zLevel == 3 &&
                          catalog.foreground_light_transparent(MATERIAL_ID) == true &&
                          catalog.background_light_transparent(MATERIAL_ID) == false,
                      "material resolves its template relative to the asset, while mod resolves "
                      "from the asset root");
        fixture.check(!catalog.material_render_profile(0) && !catalog.mod_render_profile(0) &&
                          !catalog.material_render_profile(NEXT_MATERIAL_ID) &&
                          !catalog.mod_render_profile(NEXT_MOD_ID) &&
                          !catalog.material_render_profile(STRUCTURE_MATERIAL_ID) &&
                          !catalog.mod_render_profile(NO_MOD_ID) &&
                          catalog.foreground_light_transparent(NEXT_MATERIAL_ID) == true &&
                          catalog.foreground_light_transparent(STRUCTURE_MATERIAL_ID) == false,
                      "render profile absence covers holes, unrendered real records, and meta IDs");

        auto materialDamage = catalog.material_damage_parameters(MATERIAL_ID);
        auto modDamage = catalog.mod_damage_parameters(MOD_ID);
        static_assert(
            std::same_as<
                decltype(materialDamage),
                std::expected<std::reference_wrapper<TileDamageParameters const>, StarException>>);
        static_assert(std::same_as<decltype(modDamage), decltype(materialDamage)>);
        fixture.check(materialDamage && materialDamage->get().required_harvest_level() == 7 &&
                          modDamage && modDamage->get().required_harvest_level() == 9,
                      "material and mod read different harvest override keys");
        auto realDefault = catalog.material_damage_parameters(NEXT_MATERIAL_ID);
        auto maximumHarvest = catalog.mod_damage_parameters(NEXT_MOD_ID);
        fixture.check(maximumHarvest && maximumHarvest->get().required_harvest_level() ==
                                            std::numeric_limits<unsigned>::max(),
                      "harvest level accepts the largest representable value");
        auto metaMaterialDamage = catalog.material_damage_parameters(FIRST_META_MATERIAL_ID);
        auto metaModDamage = catalog.mod_damage_parameters(NO_MOD_ID);
        fixture
            .check(realDefault && realDefault->get().required_harvest_level() == 1 &&
                       realDefault->get().total_health() == 1 && metaMaterialDamage &&
                       metaMaterialDamage->get().required_harvest_level() == 0 &&
                       metaMaterialDamage->get().total_health() == 0 && metaModDamage &&
                       metaModDamage->get().required_harvest_level() == 0 &&
                       metaModDamage->get().total_health() == 0 &&
                       !catalog.material_damage_parameters(0) && !catalog.mod_damage_parameters(0),
                   "real holes fail, while real config defaults and meta damage defaults differ");
    });

}  // namespace
