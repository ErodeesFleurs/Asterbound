import std;
import star.algorithm;
import star.asset_path;
import star.assets;
import star.collision_block;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.image_metadata_database;
import star.item_database;
import star.json;
import star.liquid_types;
import star.logging;
import star.map;
import star.material_database;
import star.material_item;
import star.material_render_profile;
import star.material_types;
import star.particle_database;
import star.rect;
import star.root;
import star.string;
import star.tile_damage;
import star.unicode;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

namespace {

const GameTestRegistration
    hue_conversion("MaterialHueTest", "FiniteDegreesTruncateAndWrap", [](GameTest& fixture) {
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
        constexpr std::array invalid{std::numeric_limits<float>::quiet_NaN(),
                                     std::numeric_limits<float>::infinity(),
                                     -std::numeric_limits<float>::infinity()};
        for (float const& angle : invalid) {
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

const GameTestRegistration material_id_classes(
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

const GameTestRegistration material_item_width(
    "MaterialTypesTest", "ItemIdCannotAliasAnotherBlock", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto items = root.itemDatabase();
        if (!fixture.check(bool(items), "load item definitions"))
            return;
        auto dirt = (*items)->item_config("dirtmaterial", JsonObject{});
        if (!fixture.check(bool(dirt), "load stock material item"))
            return;
        auto dirt_id = dirt->config.get_int("materialId");
        if (!fixture.check(bool(dirt_id), "read registered dirt ID"))
            return;
        auto make = [&](Json id) -> std::expected<std::shared_ptr<MaterialItem>, StarException> {
            auto config = dirt->config.set("materialId", std::move(id));
            if (!config)
                return std::unexpected(std::move(config.error()));
            return MaterialItem::create(root, *config, dirt->directory, dirt->parameters);
        };
        if (!fixture.check(bool(make(static_cast<double>(*dirt_id))),
                           "a whole-valued JSON number still selects dirt"))
            return;
        for (Json id : {Json{*dirt_id + 65536}, Json{*dirt_id - 65536}, Json{*dirt_id + 0.5}}) {
            auto item = make(std::move(id));
            if (!fixture.check(!item, "reject a value that would alias dirt when truncated"))
                return;
        }
    });

const GameTestRegistration
    material_falling_behavior("MaterialDatabaseTest", "FallingBehavior", [](GameTest& fixture) {
        auto materials = fixture.root().material_database();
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
             {first_meta_material_id, structure_material_id, empty_material_id, null_material_id}) {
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

const GameTestRegistration material_rule_join_names(
    "MaterialRenderProfile", "RuleJoinNamesPreserveDefaultsCaseAndErrors", [](GameTest& fixture) {
        auto metadata = fixture.root().image_metadata_database();
        if (!fixture.check(bool(metadata), "load image metadata for material rules"))
            return;
        auto make_spec = [](Json rule) -> Json {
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
            auto profile = parse_material_render_profile(**metadata, make_spec(rule));
            if (!fixture.check(bool(profile), "compile material join"))
                return;
            if (!fixture.check(!profile->main_matches().empty(), "compile the root match"))
                return;
            auto points = profile->match_points(profile->main_matches().front());
            if (!fixture.check(points.size() == 1, "keep authored point"))
                return;
            fixture.check(profile->rule(points.front().rule_index).join == expected,
                          "preserve join default and spelling");
        }
        for (String const& name :
             {String("unknown"), String("日本語"), String(std::string_view("All\0", 4))}) {
            auto profile =
                parse_material_render_profile(**metadata, make_spec(JsonObject{{"join", name}}));
            fixture.check(!profile && profile.error().is<MapException>(),
                          "reject unknown material join");
        }
        auto invalid =
            parse_material_render_profile(**metadata,
                                          make_spec(JsonObject{
                                              {"join", String(std::string_view("All\xff", 4))}}));
        fixture.check(!invalid && invalid.error().is<UnicodeException>(),
                      "report malformed UTF-8 in material join");
    });

const GameTestRegistration profile_geometry(
    "MaterialRenderProfile", "AtlasRowsPreserveExplicitSelectionAndWrap", [](GameTest& fixture) {
        auto metadata = fixture.root().image_metadata_database();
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
        auto no_variants = parse_material_render_profile(**metadata, spec);
        if (!fixture.check(bool(no_variants), "zero variants remain loadable"))
            return;
        auto empty_piece = no_variants->find_piece("tile");
        fixture.check(empty_piece && !empty_piece->get().world_rectangle(0, 0) &&
                          !no_variants->piece_image("tile", 0),
                      "an empty piece does not silently draw a rectangle");
        tile["colorStride"] = JsonArray{0, 0};
        spec["pieces"] = JsonObject{{"tile", tile}};
        spec["colorVariants"] = 255;
        spec["variants"] = 1;
        auto full = parse_material_render_profile(**metadata, spec);
        if (!fixture.check(bool(full), "compile all 256 authored rows"))
            return;
        auto last_row = full->piece_image("tile", 0, 255);
        fixture.check(last_row && full->piece_image("tile", 0, 0) == *last_row,
                      "select row 255 without wrapping the row count");
        spec["variants"] = std::int64_t{1} << 32;
        fixture.check(!parse_material_render_profile(**metadata, spec),
                      "reject unrepresentable atlas size before allocation");
    });

const GameTestRegistration profile_rebinding(
    "MaterialRenderProfile", "EarlierListsKeepOriginalChildren", [](GameTest& fixture) {
        auto metadata = fixture.root().image_metadata_database();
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

const GameTestRegistration profile_bounds(
    "MaterialRenderProfile", "RejectsWrappedIdsCountsAndNeighborOffsets", [](GameTest& fixture) {
        auto metadata = fixture.root().image_metadata_database();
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
        constexpr std::int64_t high_bit = std::int64_t{1} << 32;
        auto valid = parse(255, high_bit - 1, 65535, -2);
        fixture.check(valid && valid->color_variants == 255 && valid->z_level == high_bit - 1,
                      "accept representable counts and sort keys without requiring a texture for "
                      "an empty piece table");
        fixture.check(!parse(256, 0, 1, 0), "color count cannot alias zero");
        fixture.check(!parse(0, high_bit, 1, 0), "sort key cannot alias the lowest layer");
        fixture.check(!parse(0, 0, 65536, 0), "EqualsId cannot alias material zero");
        fixture.check(!parse(0, 0, 1, std::numeric_limits<int>::min()) && !parse(0, 0, 1, high_bit),
                      "reject distant neighbors before absolute value or narrowing");
    });

JsonObject material_fixture(std::int64_t id, String name = "fixture") {
    return {{"materialId", id}, {"materialName", std::move(name)}, {"category", "fixture"}};
}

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
    auto particles = root.particle_database();
    if (!particles)
        return std::unexpected(std::move(particles.error()));
    auto image_metadata = root.image_metadata_database();
    if (!image_metadata)
        return std::unexpected(std::move(image_metadata.error()));
    Assets::Settings settings{};
    settings.worker_pool_size = 1;
    settings.asset_time_to_live = 10;
    auto assets = Assets::create(logger, root.random(), root.logMap(), settings, {directory});
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return MaterialDatabase::create(**assets, **particles, **image_metadata, logger, root.random());
}

const GameTestRegistration material_catalog_guards(
    "MaterialDatabaseTest", "RejectsInvalidRegistrationAndFieldWidths", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create isolated material fixtures"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove material fixtures"); });
        Logger logger;
        unsigned case_number = 0;
        auto reject = [&](String const& filename, Json spec, std::string_view field,
                          bool require_field = true) {
            auto loaded =
                load_material_fixtures(fixture,
                                       File::relative_to(*directory, std::to_string(case_number++)),
                                       logger, {{filename, std::move(spec)}});
            fixture.check(!loaded && loaded.error().is<MaterialException>() &&
                              loaded.error().what().contains(filename.utf8()) &&
                              (!require_field || loaded.error().what().contains(field)),
                          std::format("{} rejects {}: {}", filename.utf8(), field,
                                      loaded ? "unexpectedly loaded" : loaded.error().what()));
        };

        constexpr auto id_overflow = std::int64_t{std::numeric_limits<MaterialId>::max()} + 1;
        constexpr auto liquid_overflow = std::int64_t{std::numeric_limits<LiquidId>::max()} + 1;
        constexpr auto harvest_overflow = std::int64_t{std::numeric_limits<unsigned>::max()} + 1;
        for (auto id : {std::int64_t{-1}, std::int64_t{first_meta_material_id}, id_overflow + 1})
            reject("fixture.material", material_fixture(id), "materialId");
        for (auto id : {std::int64_t{-1}, std::int64_t{first_meta_mod}, id_overflow + 1})
            reject("fixture.matmod", mod_fixture(id), "modId");

        constexpr std::pair<std::string_view, std::int64_t> material_limits[] =
            {{"tillableMod", id_overflow}, {"requiredHarvestLevel", harvest_overflow}};
        for (auto const& [field, overflow] : material_limits) {
            for (auto value : {std::int64_t{-1}, overflow}) {
                auto material = material_fixture(1);
                material[String(field)] = value;
                reject("fixture.material", std::move(material), field);
            }
        }
        for (auto value : {std::int64_t{-1}, harvest_overflow}) {
            auto mod = mod_fixture(1);
            mod["harvestLevel"] = value;
            reject("fixture.matmod", std::move(mod), "harvestLevel");
        }
        for (bool mod : {false, true}) {
            std::string_view transform = mod ? "transformModId" : "transformMaterialId";
            std::pair<std::string_view, std::int64_t> limits[] = {{"liquidId", -1},
                                                                  {"liquidId", liquid_overflow},
                                                                  {transform, -1},
                                                                  {transform, id_overflow}};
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

        auto both_declarations = [](StarException const& error, std::string_view a,
                                    std::string_view b) {
            auto brief = exception_summary(error);
            return brief.contains(a) && brief.contains(b) &&
                   brief.contains("first declaration provider: asset source '") &&
                   brief.contains("Asset provider: asset source '");
        };
        for (bool duplicate_id : {false, true}) {
            auto second_id = duplicate_id ? 1 : 2;
            auto second_name = duplicate_id ? String("other") : String("fixture");
            auto materials =
                load_material_fixtures(fixture,
                                       File::relative_to(*directory, std::to_string(case_number++)),
                                       logger,
                                       {{"a.material", material_fixture(1)},
                                        {"b.material", material_fixture(second_id, second_name)}});
            fixture.check(!materials && materials.error().is<MaterialException>() &&
                              both_declarations(materials.error(), "/a.material", "/b.material"),
                          materials ? "reject duplicate material identity"
                                    : materials.error().what());
            auto mods =
                load_material_fixtures(fixture,
                                       File::relative_to(*directory, std::to_string(case_number++)),
                                       logger,
                                       {{"a.matmod", mod_fixture(1)},
                                        {"b.matmod", mod_fixture(second_id, second_name)}});
            fixture.check(!mods && mods.error().is<MaterialException>() &&
                              both_declarations(mods.error(), "/a.matmod", "/b.matmod"),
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

const GameTestRegistration material_meta_catalog(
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
        constexpr auto meta_id = first_meta_material_id;
        constexpr auto wrapped_id =
            std::int64_t{std::numeric_limits<MaterialId>::max()} + 1 + meta_id;
        auto meta = [](String name, std::int64_t id) -> Json {
            return JsonObject{{"name", std::move(name)},
                              {"materialId", id},
                              {"collisionKind", "platform"}};
        };
        auto loaded =
            load_material_fixtures(fixture, *directory, logger, {},
                                   JsonArray{meta("negative", -1), meta("wrapped", wrapped_id),
                                             meta("real", meta_id - 1),
                                             meta("engine", first_engine_meta_material_id),
                                             meta("fixture", meta_id), meta("collision", meta_id),
                                             meta("fixture", meta_id + 1),
                                             meta("next", meta_id + 2)});
        if (!fixture.check(bool(loaded), loaded ? "load catalog after logging invalid metamaterials"
                                                : loaded.error().what()))
            return;
        auto const& catalog = **loaded;
        constexpr std::string_view skipped[] = {"negative", "wrapped",   "real",
                                                "engine",   "collision", "fixture"};
        for (auto name : skipped) {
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
                          catalog.material_id("metamaterial:fixture") == meta_id &&
                          !catalog.is_valid_material_id(meta_id + 1) &&
                          catalog.material_id("metamaterial:next") == meta_id + 2,
                      "retain first registration and continue loading after duplicates");
        fixture.check(catalog.material_collision_kind(meta_id) == CollisionKind::Platform &&
                          catalog.blocks_liquid_flow(meta_id) == false &&
                          catalog.material_collision_kind(meta_id + 1) == CollisionKind::Block &&
                          !catalog.blocks_liquid_flow(meta_id + 1),
                      "registered meta flags differ from an unregistered meta-range ID");
    });

const GameTestRegistration material_catalog_lookup(
    "MaterialDatabaseTest", "PreservesBorrowedAssetsAndLookupSemantics", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create isolated lookup fixtures"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove lookup fixtures"); });
        Logger logger;
        constexpr MaterialId material_id = 1;
        constexpr MaterialId next_material_id = 2;
        constexpr ModId mod_id = 1;
        constexpr ModId next_mod_id = 2;

        auto material = material_fixture(material_id);
        material["description"] = "material fallback";
        material["shortdescription"] = "material short";
        material["humanDescription"] = "human material";
        material["avianDescription"] = false;
        material["soil"] = true;
        material["foregroundOnly"] = true;
        material["tillableMod"] = next_mod_id;
        material["renderTemplate"] = "probe.template";
        material["renderParameters"] = JsonObject{{"foregroundLightTransparent", true}};
        material["requiredHarvestLevel"] = 7;
        material["harvestLevel"] = "not read for a material";
        material["liquidInteractions"] =
            JsonArray{JsonObject{{"liquidId", std::numeric_limits<LiquidId>::max()},
                                 {"transformMaterialId", next_material_id},
                                 {"consumeLiquid", 0.25},
                                 {"topOnly", true}},
                      JsonObject{{"liquidId", 0}, {"transformMaterialId", null_material_id}},
                      JsonObject{{"liquidId", 1}, {"transformMaterialId", first_meta_material_id}}};
        auto next_material = material_fixture(next_material_id, "second");
        next_material["tillableMod"] = no_mod_id;
        next_material["liquidInteractions"] =
            JsonArray{JsonObject{{"liquidId", std::numeric_limits<LiquidId>::max()},
                                 {"transformMaterialId", material_id}},
                      JsonObject{{"liquidId", 1}}};

        auto mod = mod_fixture(mod_id);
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
                                 {"transformModId", next_mod_id},
                                 {"consumeLiquid", 0.5},
                                 {"topOnly", true}},
                      JsonObject{{"liquidId", 0}, {"transformModId", no_mod_id}},
                      JsonObject{{"liquidId", 1}, {"transformModId", biome_mod_id}}};
        auto next_mod = mod_fixture(next_mod_id, "second");
        next_mod["shortdescription"] = Json{};
        next_mod["harvestLevel"] = std::numeric_limits<unsigned>::max();
        next_mod["liquidInteractions"] =
            JsonArray{JsonObject{{"liquidId", std::numeric_limits<LiquidId>::max()},
                                 {"transformModId", mod_id}},
                      JsonObject{{"liquidId", 1}}};

        auto render_template = [](unsigned z_level) -> Json {
            return JsonObject{{"zLevel", z_level},
                              {"representativePiece", ""},
                              {"rules", JsonObject{}},
                              {"pieces", JsonObject{}},
                              {"matches", JsonArray{JsonArray{"main", JsonArray{}}}}};
        };
        auto loaded = load_material_fixtures(fixture, *directory, logger,
                                             {{"nested/a.material", std::move(material)},
                                              {"nested/a.matmod", std::move(mod)},
                                              {"nested/z.material", std::move(next_material)},
                                              {"nested/z.matmod", std::move(next_mod)},
                                              {"probe.template", render_template(3)},
                                              {"nested/probe.template", render_template(5)}});
        if (!fixture.check(bool(loaded), loaded ? "load lookup fixtures" : loaded.error().what()))
            return;
        auto const& catalog = **loaded;

        fixture.check(catalog.material_id("fixture") == material_id &&
                          catalog.mod_id("fixture") == mod_id &&
                          catalog.is_material_name("fixture") &&
                          !catalog.is_meta_material_name("fixture") &&
                          catalog.is_valid_material_id(material_id) &&
                          catalog.is_valid_mod_id(mod_id),
                      "register real materials and mods with independent names");
        fixture.check(catalog.is_material_name("metamaterial:empty") &&
                          catalog.is_meta_material_name("metamaterial:empty") &&
                          catalog.is_valid_material_id(empty_material_id) &&
                          catalog.is_valid_mod_id(no_mod_id) &&
                          catalog.is_mod_name("metamod:none") &&
                          catalog.mod_id("metamod:none") == no_mod_id,
                      "built-in meta names and IDs are registered too");
        fixture.check(catalog.is_soil(material_id) == true &&
                          catalog.blocks_liquid_flow(material_id) == true &&
                          catalog.supports_mod(material_id, mod_id) == true &&
                          catalog.is_tilled_mod(mod_id) == true &&
                          catalog.mod_breaks_with_tile(mod_id) == true &&
                          catalog.can_place_in_layer(material_id, TileLayer::Foreground) == true &&
                          catalog.can_place_in_layer(material_id, TileLayer::Background) == false,
                      "real records retain configured flags and block defaults");
        fixture.check(catalog.is_soil(structure_material_id) == false &&
                          catalog.blocks_liquid_flow(structure_material_id) == true &&
                          catalog.blocks_liquid_flow(empty_material_id) == false &&
                          catalog.is_tilled_mod(no_mod_id) == false &&
                          catalog.mod_breaks_with_tile(no_mod_id) == false &&
                          catalog.supports_mod(structure_material_id, mod_id) == false &&
                          catalog.supports_mod(structure_material_id, no_mod_id) == true,
                      "meta properties and explicit NoMod support preserve their defaults");

        constexpr auto max_liquid = std::numeric_limits<LiquidId>::max();
        auto material_forward = catalog.liquid_material_interaction(max_liquid, material_id);
        auto material_back = catalog.liquid_material_interaction(max_liquid, next_material_id);
        auto mod_forward = catalog.liquid_mod_interaction(max_liquid, mod_id);
        auto mod_back = catalog.liquid_mod_interaction(max_liquid, next_mod_id);
        // Mutual references exercise a forward target regardless of scan order.
        fixture.check(material_forward && material_forward->transform_to == next_material_id &&
                          material_forward->consume_liquid == 0.25f && material_forward->top_only &&
                          material_back && material_back->transform_to == material_id &&
                          mod_forward && mod_forward->transform_to == next_mod_id &&
                          mod_forward->consume_liquid == 0.5f && mod_forward->top_only &&
                          mod_back && mod_back->transform_to == mod_id,
                      "preserve forward transforms and the largest liquid ID");
        auto material_sentinel = catalog.liquid_material_interaction(0, material_id);
        auto material_meta = catalog.liquid_material_interaction(1, material_id);
        auto material_default = catalog.liquid_material_interaction(1, next_material_id);
        fixture.check(material_sentinel && material_sentinel->transform_to == null_material_id &&
                          material_meta && material_meta->transform_to == first_meta_material_id &&
                          material_default && material_default->transform_to == null_material_id &&
                          !material_default->top_only && material_default->consume_liquid == 0 &&
                          !catalog.is_valid_material_id(first_meta_material_id),
                      "stored material transforms may reference sentinels or unregistered "
                      "meta-range IDs");
        auto mod_sentinel = catalog.liquid_mod_interaction(0, mod_id);
        auto mod_meta = catalog.liquid_mod_interaction(1, mod_id);
        auto mod_default = catalog.liquid_mod_interaction(1, next_mod_id);
        fixture.check(mod_sentinel && mod_sentinel->transform_to == no_mod_id && mod_meta &&
                          mod_meta->transform_to == biome_mod_id && mod_default &&
                          mod_default->transform_to == no_mod_id && !mod_default->top_only &&
                          mod_default->consume_liquid == 0 &&
                          catalog.tilled_mod_for(material_id) == next_mod_id &&
                          catalog.tilled_mod_for(next_material_id) == no_mod_id,
                      "preserve sentinel and forward mod IDs in reactions and tillableMod");

        fixture.check(catalog.material_description(material_id) == String("material fallback") &&
                          catalog.material_description(material_id, "floran") ==
                              String("material fallback") &&
                          catalog.material_description(material_id, "human") ==
                              String("human material") &&
                          catalog.material_short_description(material_id) ==
                              String("material short"),
                      "material descriptions honor fallback, species and short values");
        fixture.check(catalog.mod_description(mod_id) == String("mod fallback") &&
                          catalog.mod_description(mod_id, "floran") == String("mod fallback") &&
                          catalog.mod_description(mod_id, "human") == String("human mod") &&
                          catalog.mod_short_description(mod_id) == String("mod short"),
                      "mod descriptions honor fallback, species and short values");
        auto bad_material_description = catalog.material_description(material_id, "avian");
        auto bad_mod_description = catalog.mod_description(mod_id, "avian");
        fixture.check(!bad_material_description &&
                          bad_material_description.error().is<JsonException>() &&
                          !bad_mod_description && bad_mod_description.error().is<JsonException>() &&
                          catalog.material_description(next_material_id) == String{} &&
                          catalog.mod_description(next_mod_id) == String{} &&
                          catalog.material_short_description(next_material_id) == String{} &&
                          catalog.mod_short_description(next_mod_id) == String{},
                      "malformed species values fail on lookup, while omitted descriptions return "
                      "empty strings");

        auto material_asset = catalog.material_asset(material_id);
        auto mod_asset = catalog.mod_asset(mod_id);
        fixture.check(material_asset && *material_asset &&
                          (**material_asset).get().path == String("/nested/a.material") &&
                          (**material_asset).get().config.get_string("materialName") ==
                              String("fixture") &&
                          mod_asset && *mod_asset &&
                          (**mod_asset).get().path == String("/nested/a.matmod") &&
                          (**mod_asset).get().config.get_string("modName") == String("fixture"),
                      "each real asset supplies its original path and config together");
        auto meta_material_asset = catalog.material_asset(first_meta_material_id);
        auto meta_mod_asset = catalog.mod_asset(first_meta_mod);
        fixture.check(meta_material_asset && !*meta_material_asset && meta_mod_asset &&
                          !*meta_mod_asset && !catalog.material_asset(0) && !catalog.mod_asset(0),
                      "reserved-range asset lookups are empty, but real holes are errors");

        auto material_render = catalog.material_render_profile(material_id);
        auto mod_render = catalog.mod_render_profile(mod_id);
        static_assert(
            std::same_as<decltype(material_render),
                         std::optional<std::reference_wrapper<MaterialRenderProfile const>>>);
        static_assert(std::same_as<decltype(mod_render), decltype(material_render)>);
        fixture.check(material_render && material_render->get().z_level == 5 && mod_render &&
                          mod_render->get().z_level == 3 &&
                          catalog.foreground_light_transparent(material_id) == true &&
                          catalog.background_light_transparent(material_id) == false,
                      "material resolves its template relative to the asset, while mod resolves "
                      "from the asset root");
        fixture.check(!catalog.material_render_profile(0) && !catalog.mod_render_profile(0) &&
                          !catalog.material_render_profile(next_material_id) &&
                          !catalog.mod_render_profile(next_mod_id) &&
                          !catalog.material_render_profile(structure_material_id) &&
                          !catalog.mod_render_profile(no_mod_id) &&
                          catalog.foreground_light_transparent(next_material_id) == true &&
                          catalog.foreground_light_transparent(structure_material_id) == false,
                      "render profile absence covers holes, unrendered real records, and meta IDs");

        auto material_damage = catalog.material_damage_parameters(material_id);
        auto mod_damage = catalog.mod_damage_parameters(mod_id);
        static_assert(
            std::same_as<
                decltype(material_damage),
                std::expected<std::reference_wrapper<TileDamageParameters const>, StarException>>);
        static_assert(std::same_as<decltype(mod_damage), decltype(material_damage)>);
        fixture.check(material_damage && material_damage->get().required_harvest_level() == 7 &&
                          mod_damage && mod_damage->get().required_harvest_level() == 9,
                      "material and mod read different harvest override keys");
        auto real_default = catalog.material_damage_parameters(next_material_id);
        auto maximum_harvest = catalog.mod_damage_parameters(next_mod_id);
        fixture.check(maximum_harvest && maximum_harvest->get().required_harvest_level() ==
                                             std::numeric_limits<unsigned>::max(),
                      "harvest level accepts the largest representable value");
        auto meta_material_damage = catalog.material_damage_parameters(first_meta_material_id);
        auto meta_mod_damage = catalog.mod_damage_parameters(no_mod_id);
        fixture
            .check(real_default && real_default->get().required_harvest_level() == 1 &&
                       real_default->get().total_health() == 1 && meta_material_damage &&
                       meta_material_damage->get().required_harvest_level() == 0 &&
                       meta_material_damage->get().total_health() == 0 && meta_mod_damage &&
                       meta_mod_damage->get().required_harvest_level() == 0 &&
                       meta_mod_damage->get().total_health() == 0 &&
                       !catalog.material_damage_parameters(0) && !catalog.mod_damage_parameters(0),
                   "real holes fail, while real config defaults and meta damage defaults differ");
    });

}  // namespace
