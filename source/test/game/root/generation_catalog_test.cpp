import std;
import star.json;
import star.ordered_map;
import star.list;
import star.image_processing;
import star.image;
import star.hash;
import star.data_stream;
import star.asset_path;
import star.logging;
import star.format;
import star.assets;
import star.root_base;
import star.root;
import star.content_runtime;
import star.algorithm;
import star.file;
import star.game_test;
import star.random;
import star.string;
import star.game_types;
import star.map;
import star.material_types;
import star.tile_damage;
import star.vector;
import star.item;
import star.inventory_types;
import star.player_types;
import star.humanoid;
import star.npc;
import star.npc_database;
import star.net_compatibility;
import star.species_database;
import star.item_descriptor;
import star.plant;
import star.plant_database;
import star.quest_template_database;
import star.monster_database;
import star.monster;
import star.data_stream_devices;
import star.byte_array;
import star.buffer;
import star.data_stream_extra;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

const GameTestRegistration
    QUEST_TEMPLATE_ITEM_BOUNDARIES("RootTest", "QuestTemplateItemBoundaries", [](GameTest& test) {
        for (auto const& config : {Json(JsonObject{{"id", "borrowed-quest"}}),
                                   Json(JsonObject{{"id", "borrowed-quest"},
                                                   {"rewards", Json()},
                                                   {"requiredItems", Json()},
                                                   {"parameters", Json()},
                                                   {"scriptConfig", Json()},
                                                   {"requiredShipLevel", Json()},
                                                   {"updateDelta", Json()}})}) {
            auto quest = QuestTemplate::create(config);
            if (!test.check(quest.has_value(), "accept omitted and nullable fields"))
                return;
            auto const& entry = **quest;
            test.check(entry.rewards.empty() && entry.requiredItems.empty() &&
                           entry.parameterExamples.empty() && entry.moneyRange == Vec2U(0, 0) &&
                           entry.rewardParameters.empty() && entry.prerequisiteQuests.empty() &&
                           entry.scriptConfig == Json(JsonObject{}) && !entry.requiredShipLevel &&
                           entry.updateDelta == 10u,
                       "legacy template defaults");
        }
        auto config = Json::parse_json(R"JSON({
    "id": "borrowed-quest",
    "parameters": {
      "absent": {"type": "item"},
      "null": {"type": "item", "example": null},
      "value": {"type": "item", "example": {"name": "money", "count": 3}}
    },
    "scriptConfig": {"probe": {"source": "shared"}},
    "moneyRange": [3, 8],
    "rewardParameters": ["reward"],
    "prerequisites": ["prerequisite"],
    "requiredShipLevel": 0,
    "updateDelta": 0,
    "rewards": [[], ["money", ["torch", 2, {"colorIndex": 4}]]],
    "requiredItems": [null, {"name": "money", "count": 5}]
  })JSON");
        if (!test.check(config.has_value(), "parse template with examples"))
            return;
        auto quest = QuestTemplate::create(*config);
        if (!test.check(quest.has_value(), "load item-bearing template"))
            return;
        auto const& entry = **quest;
        auto const& examples = entry.parameterExamples;
        auto nullExample = examples.find_ref("null");
        auto valueExample = examples.find_ref("value");
        test.check(!examples.contains("absent") && nullExample &&
                       nullExample->get().type == "item" && nullExample->get().example.is_null(),
                   "distinguish omitted and explicit null examples");
        test.check(valueExample && valueExample->get().type == "item" &&
                       valueExample->get().example.get<std::uint64_t>("count") == 3u,
                   "retain typed item example");
        test.check(entry.scriptConfig.query("probe.source") == Json("shared"),
                   "script config keeps nested fields");
        test.check(entry.moneyRange == Vec2U(3, 8) &&
                       entry.rewardParameters == List<String>{"reward"} &&
                       entry.prerequisiteQuests == List<String>{"prerequisite"} &&
                       entry.requiredShipLevel == 0u && entry.updateDelta == 0u,
                   "accept explicit zero and nonempty requirements");
        test.check(entry.rewards.size() == 2 && entry.rewards[0].empty() &&
                       entry.rewards[1].size() == 2 && entry.rewards[1][0].name() == "money" &&
                       entry.rewards[1][1].name() == "torch" && entry.rewards[1][1].count() == 2 &&
                       entry.rewards[1][1].parameters().get<std::int64_t>("colorIndex") == 4,
                   "preserve empty option, item order, counts and item parameters");
        test.check(entry.requiredItems.size() == 2 && entry.requiredItems[0].is_null() &&
                       entry.requiredItems[1].count() == 5,
                   "retain null and nonempty required items");
        for (auto const& fields :
             {JsonObject{{"rewards", false}}, JsonObject{{"rewards", JsonArray{Json()}}},
              JsonObject{{"rewards", JsonArray{JsonArray{false}}}},
              JsonObject{{"requiredItems", false}}, JsonObject{{"requiredItems", JsonArray{false}}},
              JsonObject{{"parameters", false}}, JsonObject{{"moneyRange", Json()}},
              JsonObject{{"rewardParameters", Json()}}, JsonObject{{"prerequisites", Json()}},
              JsonObject{{"scriptConfig", false}}}) {
            auto invalid = Json(fields).set("id", "borrowed-quest");
            test.check(invalid && !QuestTemplate::create(*invalid),
                       "reject malformed field or explicit null list");
        }

        // Even a parameter without an example must validate before later fields.
        auto invalidType =
            QuestTemplate::create(JsonObject{{"id", "borrowed-quest"},
                                             {"parameters", JsonObject{{"unused", JsonObject{}}}},
                                             {"moneyRange", Json()}});
        test.check(!invalidType && std::string_view(invalidType.error().what())
                                       .contains("No such key in Json::get(\"type\")"),
                   "validate the type of a parameter without an example before moneyRange");

        auto maximum = std::numeric_limits<unsigned>::max();
        auto bounded = QuestTemplate::create(JsonObject{{"id", "borrowed-quest"},
                                                        {"requiredShipLevel", maximum},
                                                        {"updateDelta", maximum}});
        test.check(bounded && (*bounded)->requiredShipLevel == maximum &&
                       (*bounded)->updateDelta == maximum,
                   "accept largest representable level and delta");
        for (String const& key : {String("requiredShipLevel"), String("updateDelta")}) {
            for (auto const& value : {Json(-1), Json(std::uint64_t(maximum) + 1)}) {
                auto outOfRange =
                    QuestTemplate::create(JsonObject{{"id", "borrowed-quest"}, {key, value}});
                test.check(!outOfRange &&
                               std::string_view(outOfRange.error().what()).contains(key.utf8()),
                           "reject rather than wrap out-of-range unsigned fields");
            }
        }
    });

const GameTestRegistration QUEST_TEMPLATE_CATALOG_BOUNDARIES(
    "RootTest", "QuestTemplateCatalogBoundaries", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(directory.has_value(), "allocate private template catalog"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove catalog fixture"); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "quest-template-catalog");
        if (!fixture.check(settings.has_value(), "prepare isolated template settings"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetSources = {overlay};
        if (!fixture.check(bool(write_isolation_modules(
                               overlay,
                               {{"preload.config", "[]"},
                                {"catalog-probe.questtemplate",
                                 R"({"id":"catalog-probe","scriptConfig":{"value":1}})"}})),
                           "write first template generation"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(root.has_value(), "create isolated Root"))
            return;
        auto catalog = (*root)->content().get<QuestTemplateDatabase>();
        if (!fixture.check(catalog.has_value(), "load first template catalog"))
            return;

        auto owned = (*catalog)->quest_template("catalog-probe");
        auto borrowed = (*catalog)->find_quest_template("catalog-probe");
        if (!fixture.check(owned && *owned && borrowed && *borrowed,
                           "both lookup modes find published template"))
            return;

        class LookupLogSink : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (message != "No quest template found for id 'missing-catalog-probe'")
                    return {};
                if (level != LogLevel::Error)
                    return std::unexpected(StarException("Unexpected missing-template log level"));
                ++misses;
                if (fail)
                    return std::unexpected(StarException("Quest template sink failed"));
                return {};
            }

            unsigned misses = 0;
            bool fail = false;
        };
        auto sink = std::make_shared<LookupLogSink>();
        sink->set_level(LogLevel::Error);
        (*root)->logger().add_sink(sink);
        auto missingOwned = (*catalog)->quest_template("missing-catalog-probe");
        fixture.check(missingOwned && !*missingOwned && sink->misses == 1,
                      "owning miss logs once and returns null");
        auto missingBorrowed = (*catalog)->find_quest_template("missing-catalog-probe");
        fixture.check(missingBorrowed && !*missingBorrowed && sink->misses == 2,
                      "borrowed miss logs once and returns empty");
        sink->fail = true;
        fixture.check(!(*catalog)->quest_template("missing-catalog-probe"),
                      "owning lookup propagates logger failure");
        fixture.check(!(*catalog)->find_quest_template("missing-catalog-probe") &&
                          sink->misses == 4,
                      "borrowed lookup propagates logger failure without retry");

        if (!fixture.check(bool(write_isolation_modules(
                               overlay,
                               {{"catalog-probe.questtemplate",
                                 R"({"id":"catalog-probe","scriptConfig":{"value":2}})"}})) &&
                               bool((*root)->reload()),
                           "publish second generation"))
            return;
        auto reloaded = (*root)->content().get<QuestTemplateDatabase>();
        if (!fixture.check(reloaded.has_value(), "load second template catalog"))
            return;
        auto current = (*reloaded)->find_quest_template("catalog-probe");
        fixture.check(current && *current &&
                          current->value().get().scriptConfig.get<std::uint64_t>("value") == 2u &&
                          borrowed->value().get().scriptConfig.get<std::uint64_t>("value") == 1u,
                      "each live catalog exposes its own template generation");
        borrowed->reset();
        catalog->reset();
        fixture.check((*owned)->scriptConfig.get<std::uint64_t>("value") == 1u,
                      "owned template outlives released catalog");

        auto overflow = static_cast<std::uint64_t>(std::numeric_limits<unsigned>::max()) + 1;
        if (!fixture.check(bool(write_isolation_modules(
                               overlay,
                               {{"catalog-probe.questtemplate",
                                 String(Star::format(R"({{"id":"catalog-probe","updateDelta":{}}})",
                                                     overflow))}})),
                           "write malformed catalog generation"))
            return;
        auto invalid = (*root)->reload();
        EXPECT_EQ((*root)->content().get<QuestTemplateDatabase>(), *reloaded);
        if (!fixture.check(!invalid, "reject catalog with unrepresentable update interval"))
            return;
        auto const& summary = invalid.error().diagnostic_summary();
        fixture.check(summary->asset == "/catalog-probe.questtemplate" &&
                          summary->operation == "Loading quest template" &&
                          std::string_view(invalid.error().what()).contains("updateDelta"),
                      "numeric failure identifies the template asset, operation and field");
    });

const GameTestRegistration
    BUSH_SHAPE_BOUNDARIES("RootTest", "BushShapeBoundaries", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "bush-shapes");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_isolation_modules(
            overlay,
            {{"borrowed-no-mods.bush",
              R"JSON({"name":"borrowed-no-mods","shapes":[{"base":"base.png"}]})JSON"},
             {"borrowed-mods.bush", R"JSON({"name":"borrowed-mods","shapes":[
      {"base":"first.png","mods":{"flower":["red.png","blue.png"]}},
      {"base":"second.png","mods":{}}
    ]})JSON"},
             {"borrowed-null-mods.bush",
              R"JSON({"name":"borrowed-null-mods","shapes":[{"base":"base.png","mods":null}]})JSON"},
             {"borrowed-null-selection.bush",
              R"JSON({"name":"borrowed-null-selection","shapes":[{"base":"base.png","mods":{"flower":null}}]})JSON"},
             {"borrowed-invalid-base.bush",
              R"JSON({"name":"borrowed-invalid-base","shapes":[{"mods":{}}]})JSON"},
             {"borrowed-null-shape.bush",
              R"JSON({"name":"borrowed-null-shape","shapes":[null]})JSON"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<PlantDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        for (auto const& name : {"borrowed-no-mods", "borrowed-null-mods"}) {
            auto variant =
                (*database)->build_bush_variant(String(std::string_view(name)), 12.0f, "", 24.0f);
            ASSERT_TRUE(variant) << variant.error().what();
            ASSERT_EQ(variant->shapes.size(), 1u);
            EXPECT_EQ(variant->shapes[0].image, "base.png");
            EXPECT_TRUE(variant->shapes[0].mods.empty());
            EXPECT_EQ(variant->baseHueShift, 12.0f);
            EXPECT_EQ(variant->modHueShift, 24.0f);
            EXPECT_FALSE((*database)->build_bush_variant(String(std::string_view(name)), 0.0f,
                                                         "flower", 0.0f));
        }
        auto variant = (*database)->build_bush_variant("borrowed-mods", 12.0f, "flower", 24.0f);
        ASSERT_TRUE(variant) << variant.error().what();
        ASSERT_EQ(variant->shapes.size(), 2u);
        EXPECT_EQ(variant->shapes[0].image, "first.png");
        EXPECT_EQ(variant->shapes[0].mods, (StringList{"red.png", "blue.png"}));
        EXPECT_EQ(variant->shapes[1].image, "second.png");
        EXPECT_TRUE(variant->shapes[1].mods.empty());
        for (auto const& name :
             {"borrowed-null-selection", "borrowed-invalid-base", "borrowed-null-shape"})
            EXPECT_FALSE((*database)->build_bush_variant(String(std::string_view(name)), 0.0f,
                                                         "flower", 0.0f));
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto store = variant->to_json();
        ASSERT_TRUE(store) << store.error().what();
        EXPECT_EQ(store->get<String>("bushName"), String("borrowed-mods"));
        EXPECT_EQ(store->get<String>("modName"), String("flower"));
        auto restored = BushVariant::create(**assets, *store);
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(restored->to_json(), *store);
    });

const GameTestRegistration PLANT_CATALOG_VARIANTS(
    "PlantCatalogTest", "TreeIdentityLegacyFlagsAndDuplicatePriority", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "plant-catalog");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "catalog-a")));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "catalog-b")));
        ASSERT_TRUE(
            write_isolation_modules(overlay, {
                                                 {"catalog-a/duplicate.modularstem", R"JSON({
      "name":"catalog-probe","shape":"catalog-probe","ephemeral":true,"allowsBlockPlacement":false,
      "avianDescription":"First fixture", "health":5, "dropConfig":{"catalogKind":"stem"},
      "base":{"base":{"image":"/catalog-stem.png","attachment":{"bx":0,"by":0,"x":0,"y":8}}},
      "middle":{},"middleMinSize":0,"middleMaxSize":0
    })JSON"},
                                                 {"catalog-b/duplicate.modularstem", R"JSON({
      "name":"catalog-probe","shape":"catalog-probe","ephemeral":true,"allowsBlockPlacement":false,
      "avianDescription":"Second fixture", "health":5, "dropConfig":{"catalogKind":"stem"},
      "base":{"base":{"image":"/catalog-stem.png","attachment":{"bx":0,"by":0,"x":0,"y":8}}},
      "middle":{},"middleMinSize":0,"middleMaxSize":0
    })JSON"},
                                                 {"catalog-reverse.modularstem", R"JSON({
      "name":"catalog-reverse","shape":"catalog-probe","ephemeral":false,"allowsBlockPlacement":true
    })JSON"},
                                                 {"catalog-fixture.modularfoliage", R"JSON({
      "name":"catalog-leaf","shape":"catalog-probe","dropConfig":{"catalogKind":"foliage"}
    })JSON"},
                                                 {"catalog-fixture.grass", R"JSON({
      "name":"catalog-grass","images":["first.png","second.png"],"description":"Catalog grass","ephemeral":false
    })JSON"},
                                             }));
        Image image(TILE_PIXELS, TILE_PIXELS, PixelFormat::RGBA32);
        for (unsigned y = 0; y < TILE_PIXELS; ++y)
            for (unsigned x = 0; x < TILE_PIXELS; ++x)
                ASSERT_TRUE(image.set(x, y, Vec4B(120, 80, 40, 255)));
        Buffer png;
        ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
        ASSERT_TRUE(
            File::write_file(png.take_data(), File::relative_to(overlay, "catalog-stem.png")));

        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto scanned = (*assets)->scan_extension("modularstem");
        ASSERT_TRUE(scanned) << scanned.error().what();
        auto const& scanOrder = scanned->get();
        auto isDuplicate = [](CaseInsensitiveString const& asset) {
            return asset.string() == "/catalog-a/duplicate.modularstem" ||
                   asset.string() == "/catalog-b/duplicate.modularstem";
        };
        ASSERT_EQ(std::ranges::count_if(scanOrder, isDuplicate), 2);
        auto first = std::ranges::find_if(scanOrder, isDuplicate);
        ASSERT_TRUE(first != scanOrder.end());
        auto firstSettings = (*assets)->json(first->string());
        ASSERT_TRUE(firstSettings) << firstSettings.error().what();
        auto firstObject = firstSettings->object_ptr();
        ASSERT_TRUE(firstObject) << firstObject.error().what();

        auto database = (*root)->content().get<PlantDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto const& catalog = **database;
        auto winningDirectory = AssetPath::directory(first->string());
        EXPECT_EQ(catalog.tree_stem_directory("catalog-probe"), winningDirectory);
        EXPECT_EQ(catalog.tree_stem_shape("catalog-probe"), String("catalog-probe"));
        EXPECT_EQ(catalog.tree_foliage_shape("catalog-leaf"), String("catalog-probe"));
        auto listedConfig = catalog.tree_stem_config("catalog-probe");
        ASSERT_TRUE(listedConfig) << listedConfig.error().what();
        EXPECT_EQ(listedConfig->get("config"), *firstSettings);
        EXPECT_EQ(listedConfig->get<String>("path"), winningDirectory);

        auto leafless = catalog.build_tree_variant("catalog-probe", 12.0f);
        ASSERT_TRUE(leafless) << leafless.error().what();
        auto leafy = catalog.build_tree_variant("catalog-probe", 12.0f, "catalog-leaf", -6.0f);
        ASSERT_TRUE(leafy) << leafy.error().what();
        EXPECT_EQ(leafless->stemName, "catalog-probe");
        EXPECT_EQ(leafless->stemDirectory, winningDirectory);
        EXPECT_EQ(leafless->stemSettings.object_ptr(), *firstObject);
        auto avian = firstSettings->get("avianDescription");
        ASSERT_TRUE(avian) << avian.error().what();
        EXPECT_EQ(leafless->descriptions.get("avianDescription"), *avian);
        EXPECT_EQ(leafless->descriptions.get<String>("description"), String("catalog-probe"));
        EXPECT_EQ(leafless->stemDropConfig.get<String>("catalogKind"), String("stem"));
        EXPECT_TRUE(leafless->ephemeral);
        EXPECT_TRUE(leafless->foliageName.empty());
        EXPECT_EQ(leafless->foliageSettings, Json(JsonObject{}));
        EXPECT_EQ(leafless->foliageDropConfig, Json(JsonObject{}));
        EXPECT_EQ(leafy->stemSettings.object_ptr(), *firstObject);
        EXPECT_EQ(leafy->foliageName, "catalog-leaf");
        EXPECT_EQ(leafy->foliageHueShift, -6.0f);
        EXPECT_EQ(leafy->descriptions.get<String>("description"),
                  String("catalog-probe with catalog-leaf"));
        EXPECT_EQ(leafy->foliageDropConfig.get<String>("catalogKind"), String("foliage"));
        EXPECT_FALSE(leafy->ephemeral);

        auto reverseLeafless = catalog.build_tree_variant("catalog-reverse", 0.0f);
        ASSERT_TRUE(reverseLeafless) << reverseLeafless.error().what();
        auto reverseLeafy =
            catalog.build_tree_variant("catalog-reverse", 0.0f, "catalog-leaf", 0.0f);
        ASSERT_TRUE(reverseLeafy) << reverseLeafy.error().what();
        EXPECT_FALSE(reverseLeafless->ephemeral);
        EXPECT_TRUE(reverseLeafy->ephemeral);

        auto grass = catalog.build_grass_variant("catalog-grass", 17.0f);
        ASSERT_TRUE(grass) << grass.error().what();
        EXPECT_EQ(grass->images, (StringList{"first.png", "second.png"}));
        EXPECT_EQ(grass->descriptions.get<String>("description"), String("Catalog grass"));
        EXPECT_FALSE(grass->ephemeral);
        auto grassStore = grass->to_json();
        ASSERT_TRUE(grassStore) << grassStore.error().what();
        EXPECT_EQ(grassStore->get<float>("hueShift"), 17.0f);
        auto grassRestored = GrassVariant::create(**assets, *grassStore);
        ASSERT_TRUE(grassRestored) << grassRestored.error().what();
        EXPECT_EQ(grassRestored->to_json(), *grassStore);

        auto stored = leafless->to_json();
        ASSERT_TRUE(stored) << stored.error().what();
        EXPECT_EQ(stored->get<String>("stemName"), String("catalog-probe"));
        EXPECT_EQ(stored->get<float>("stemHueShift"), 12.0f);
        EXPECT_EQ(stored->query<float>("tileDamageParameters.totalHealth"), 5.0f);
        auto restored = TreeVariant::create(**assets, *stored);
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(restored->to_json(), *stored);

        auto plant = catalog.create_plant(*restored, 0x9123ull);
        ASSERT_TRUE(plant) << plant.error().what();
        auto plantStore = (*plant)->disk_store();
        ASSERT_TRUE(plantStore) << plantStore.error().what();
        EXPECT_EQ(plantStore->get("saplingDropConfig"),
                  Json(JsonObject{{"stemName", "catalog-probe"},
                                  {"stemHueShift", 12.0f},
                                  {"foliageName", ""},
                                  {"foliageHueShift", 0.0f}}));
    });

const GameTestRegistration GENDER_NAME_RULES(
    "NameGeneratorConsumerTest", "SpeciesAndNpcUseTheirOwnGenderRules", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "gender-name-rules");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "species")));
        auto written = write_isolation_modules(
            overlay,
            {
                {"species/human.species.patch",
                 R"([{"op":"replace","path":"/nameGen","value":["/species-male-fixture.namegen","/species-female-fixture.namegen"]}])"},
                {"species-male-fixture.namegen", R"([{"mode":"serie"},"SpeciesMaleFixture"])"},
                {"species-female-fixture.namegen", R"([{"mode":"serie"},"SpeciesFemaleFixture"])"},
                {"npc-male-fixture.namegen", R"([{"mode":"serie"},"NpcMaleFixture"])"},
                {"npc-female-fixture.namegen", R"([{"mode":"serie"},"NpcFemaleFixture"])"},
            });
        ASSERT_TRUE(written) << written.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto species = (*root)->content().get<SpeciesDatabase>();
        ASSERT_TRUE(species) << species.error().what();
        auto npcs = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(npcs) << npcs.error().what();

        auto generateNpc = [&](std::uint64_t seed, JsonObject overrides) {
            return (*npcs)->generate_npc_variant("human", "villager", 1.0f, seed,
                                                 std::move(overrides));
        };
        constexpr std::uint64_t MALE_SEED = 1;
        constexpr std::uint64_t FEMALE_SEED = 0;
        JsonArray fullRules{"/npc-male-fixture.namegen", "/npc-female-fixture.namegen"};
        for (auto gender : {Gender::Male, Gender::Female}) {
            bool male = gender == Gender::Male;
            // Force the species gender opposite to the one selected by this seed.
            auto humanoid =
                (*species)->generate_humanoid("human", male ? FEMALE_SEED : MALE_SEED, gender);
            ASSERT_TRUE(humanoid) << humanoid.error().what();
            EXPECT_EQ(humanoid->identity.gender, gender);
            EXPECT_EQ(humanoid->identity.name,
                      std::string_view(male ? "SpeciesMaleFixture" : "SpeciesFemaleFixture"));

            auto npc =
                generateNpc(male ? MALE_SEED : FEMALE_SEED, JsonObject{{"nameGen", fullRules}});
            ASSERT_TRUE(npc) << npc.error().what();
            EXPECT_EQ(npc->humanoidIdentity.gender, gender);
            EXPECT_EQ(npc->humanoidIdentity.name,
                      std::string_view(male ? "NpcMaleFixture" : "NpcFemaleFixture"));
        }

        JsonArray maleOnly{"/npc-male-fixture.namegen"};
        auto maleNpc =
            generateNpc(MALE_SEED, JsonObject{{"nameGen", maleOnly},
                                              {"identity", JsonObject{{"gender", "female"}}}});
        ASSERT_TRUE(maleNpc) << maleNpc.error().what();
        EXPECT_EQ(maleNpc->humanoidIdentity.gender, Gender::Female);
        EXPECT_EQ(maleNpc->humanoidIdentity.name, "NpcMaleFixture");

        auto missingFemale = generateNpc(FEMALE_SEED, JsonObject{{"nameGen", maleOnly}});
        ASSERT_FALSE(missingFemale);
        EXPECT_TRUE(missingFemale.error().is<NpcException>());
        EXPECT_NE(std::string_view(missingFemale.error().what()).find("gender index 1"),
                  std::string_view::npos);
        auto missingMale = generateNpc(MALE_SEED, JsonObject{{"nameGen", JsonArray{}}});
        ASSERT_FALSE(missingMale);
        EXPECT_TRUE(missingMale.error().is<NpcException>());
        EXPECT_NE(std::string_view(missingMale.error().what()).find("gender index 0"),
                  std::string_view::npos);

        auto literal = generateNpc(FEMALE_SEED, JsonObject{{"npcname", "LiteralFixture"},
                                                           {"nameGen", JsonArray{}}});
        ASSERT_TRUE(literal) << literal.error().what();
        EXPECT_EQ(literal->humanoidIdentity.name, "LiteralFixture");
    });

const GameTestRegistration
    NPC_EQUIPMENT_BOUNDARIES("RootTest", "NpcEquipmentBoundaries", [](GameTest& fixture) {
        auto database = fixture.root().content().get<NpcDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto overrides = Json::parse_json(R"JSON({
    "levelVariance":[0,0], "npcname":"Borrowed", "matchColorIndices":true,
    "items":{"override":[
      [0,[{"head":["early"]}]],
      [8,[{"head":["higher"]}]],
      [2,[{
        "head":[{"name":"late-head","parameters":{"colorIndex":[2,4]}}],
        "chest":[{"name":"late-chest","parameters":{"colorIndex":[2,4]}}]
      }]],
      [20,[{"head":["unqualified"]}]]
    ]}
  })JSON");
        ASSERT_TRUE(overrides) << overrides.error().what();
        auto variant =
            (*database)->generate_npc_variant("human", "villager", 10.0f, 0x12345678, *overrides);
        ASSERT_TRUE(variant) << variant.error().what();
        auto head = variant->items.get("head");
        auto chest = variant->items.get("chest");
        ASSERT_TRUE(head) << head.error().what();
        ASSERT_TRUE(chest) << chest.error().what();
        EXPECT_EQ(head->get().name(), "late-head");
        EXPECT_EQ(chest->get().name(), "late-chest");
        auto color = head->get().parameters().get<std::int64_t>("colorIndex");
        ASSERT_TRUE(color) << color.error().what();
        EXPECT_TRUE(*color == 2 || *color == 4);
        EXPECT_EQ(chest->get().parameters().get<std::int64_t>("colorIndex"), *color);

        // Removing unselected levels cannot change any generated variant field or
        // equipment RNG draw. The last qualifying entry wins, not the greatest level.
        auto items = overrides->get("items");
        ASSERT_TRUE(items) << items.error().what();
        auto levels = items->get("override");
        ASSERT_TRUE(levels) << levels.error().what();
        auto lastSelected = levels->get(2);
        ASSERT_TRUE(lastSelected) << lastSelected.error().what();
        auto collapsed =
            overrides->set("items", JsonObject{{"override", JsonArray{*lastSelected}}});
        ASSERT_TRUE(collapsed) << collapsed.error().what();
        auto expected =
            (*database)->generate_npc_variant("human", "villager", 10.0f, 0x12345678, *collapsed);
        ASSERT_TRUE(expected) << expected.error().what();
        expected->overrides = *overrides;
        auto actualJson = (*database)->write_npc_variant_to_json(*variant);
        auto expectedJson = (*database)->write_npc_variant_to_json(*expected);
        ASSERT_TRUE(actualJson) << actualJson.error().what();
        ASSERT_TRUE(expectedJson) << expectedJson.error().what();
        EXPECT_EQ(*actualJson, *expectedJson);
        auto actualBytes = (*database)->write_npc_variant(*variant);
        auto expectedBytes = (*database)->write_npc_variant(*expected);
        ASSERT_TRUE(actualBytes) << actualBytes.error().what();
        ASSERT_TRUE(expectedBytes) << expectedBytes.error().what();
        EXPECT_EQ(*actualBytes, *expectedBytes);

        for (
            auto const& source :
            {R"JSON({"items":{"override":[[0,[]]]}})JSON",
             R"JSON({"items":{"override":[[0,[{"head":[]}]]]}})JSON",
             R"JSON({"items":{"override":[[0,[{"head":[{"name":"empty-color","parameters":{"colorIndex":[]}}]}]]]}})JSON"}) {
            auto invalid = Json::parse_json(String(std::string_view(source)));
            ASSERT_TRUE(invalid) << invalid.error().what();
            EXPECT_FALSE((*database)->generate_npc_variant("human", "villager", 10.0f, 0x12345678,
                                                           *invalid));
        }
    });

const GameTestRegistration NPC_INHERITANCE_AND_LEGACY_VARIANT(
    "RootTest", "NpcInheritanceAndLegacyVariant", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "npc-inheritance");
        ASSERT_TRUE(settings) << settings.error().what();
        auto written = write_isolation_modules(
            File::relative_to(*directory, "assets"),
            {
                {"npc-fixture-base.npctype",
                 R"JSON({"type":"npc-fixture-base","baseType":"villager",
      "probe":{"grandparent":1,"preserve":2},"description":"configured description",
      "humanoidParameters":{"fixtureConfigured":true},"items":{"override":[]}})JSON"},
                {"npc-fixture-mid.npctype",
                 R"JSON({"type":"npc-fixture-mid","baseType":"npc-fixture-base","probe":5})JSON"},
                {"npc-fixture-child.npctype",
                 R"JSON({"type":"npc-fixture-child","baseType":"npc-fixture-mid","probe":{"child":3}})JSON"},
                {"npc-cycle-a.npctype",
                 R"JSON({"type":"npc-cycle-a","baseType":"npc-cycle-b"})JSON"},
                {"npc-cycle-b.npctype",
                 R"JSON({"type":"npc-cycle-b","baseType":"npc-cycle-a"})JSON"},
                {"npc-cycle-tail.npctype",
                 R"JSON({"type":"npc-cycle-tail","baseType":"npc-cycle-a"})JSON"},
                {"npc-self-cycle.npctype",
                 R"JSON({"type":"npc-self-cycle","baseType":"npc-self-cycle"})JSON"},
            });
        ASSERT_TRUE(written) << written.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto const& catalog = **database;
        for (String const& name : StringList{"npc-cycle-a", "npc-cycle-tail", "npc-self-cycle"}) {
            auto result = catalog.build_config(name, JsonObject{{"baseType", "villager"}});
            ASSERT_FALSE(result);
            EXPECT_TRUE(result.error().is<NpcException>());
            EXPECT_NE(std::string_view(result.error().what()).find("inheritance cycle"),
                      std::string_view::npos);
        }

        Json overrides = JsonObject{{"probe", JsonObject{{"preserve", Json()}, {"override", 4}}}};
        auto config = catalog.build_config("npc-fixture-child", overrides);
        ASSERT_TRUE(config) << config.error().what();
        auto probe = config->get("probe");
        ASSERT_TRUE(probe) << probe.error().what();
        EXPECT_EQ(*probe, Json(JsonObject{{"grandparent", 1},
                                          {"preserve", 2},
                                          {"child", 3},
                                          {"override", 4}}));
        auto mid = catalog.build_config("npc-fixture-mid");
        ASSERT_TRUE(mid) << mid.error().what();
        EXPECT_EQ(mid->get<std::int64_t>("probe"), 5);

        auto generated =
            catalog.generate_npc_variant("human", "npc-fixture-child", 1.0f, 1234, overrides);
        ASSERT_TRUE(generated) << generated.error().what();
        generated->description = "encoded description";
        generated->humanoidParameters = JsonObject{{"fixtureEncoded", true}};
        generated->initialScriptDelta = 42;
        generated->persistent = true;
        generated->keepAlive = true;
        generated->damageTeam = 7;
        for (unsigned version : {10u, 11u}) {
            SCOPED_TRACE(version);
            NetCompatibilityRules rules(version);
            auto bytes = catalog.write_npc_variant(*generated, rules);
            ASSERT_TRUE(bytes) << bytes.error().what();
            auto result = catalog.read_npc_variant(*bytes, rules);
            ASSERT_TRUE(result) << result.error().what();
            auto description =
                version == 10 ? String("configured description") : String("encoded description");
            auto parameter = version == 10 ? String("fixtureConfigured") : String("fixtureEncoded");
            EXPECT_EQ(result->description, std::optional<String>(std::move(description)));
            EXPECT_EQ(result->humanoidParameters, (JsonObject{{std::move(parameter), true}}));
            EXPECT_EQ(result->initialScriptDelta, 42u);
            EXPECT_TRUE(result->persistent);
            EXPECT_TRUE(result->keepAlive);
            EXPECT_EQ(result->damageTeam, 7u);
            EXPECT_EQ(result->damageTeamType, generated->damageTeamType);
            EXPECT_EQ(catalog.write_npc_variant(*result, rules), *bytes);
        }
        auto store = catalog.write_npc_variant_to_json(*generated);
        ASSERT_TRUE(store) << store.error().what();
        auto oldStore = store->erase("description").and_then([](Json const& json) {
            return json.erase("humanoidParameters");
        });
        ASSERT_TRUE(oldStore) << oldStore.error().what();
        auto disk = catalog.read_npc_variant_from_json(*oldStore);
        ASSERT_TRUE(disk) << disk.error().what();
        EXPECT_FALSE(disk->description);
        EXPECT_TRUE(disk->humanoidParameters.empty());
    });

const GameTestRegistration
    MONSTER_NUMERIC_FIELDS("RootTest", "MonsterNumericFieldBounds", [](GameTest& fixture) {
        auto database = fixture.root().content().get<MonsterDatabase>();
        if (!fixture.check(bool(database), "load monster catalog"))
            return;
        auto variant = [&](String const& field, Json value) {
            return (*database)->monster_variant("poptop", 123,
                                                JsonObject{{field, std::move(value)}});
        };
        auto team = variant("damageTeam", 255.0);
        auto delta = variant("initialScriptDelta", 0);
        fixture.check(team && team->damageTeam == 255 && delta && delta->initialScriptDelta == 0,
                      "accept exact team and script interval boundaries");
        for (auto value : std::array<Json, 3>{-1, 1.5, 256})
            fixture.check(!variant("damageTeam", value), "reject team alias before narrowing");
        for (auto value : std::array<Json, 3>{-1, 0.5, std::int64_t{1} << 32})
            fixture.check(!variant("initialScriptDelta", value),
                          "reject invalid script interval before narrowing");
    });

const GameTestRegistration
    MONSTER_DROP_POOL_BOUNDARIES("RootTest", "MonsterDropPoolBoundaries", [](GameTest& fixture) {
        auto database = fixture.root().content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto pool = Json(JsonObject{{"default", "borrowed-pool"}, {"fire", "borrowed-fire-pool"}});
        for (auto const& config :
             {Json(JsonArray{}), Json("borrowed-pool"), Json(JsonArray{pool})}) {
            auto variant = (*database)->monster_variant("poptop", 0x12345678,
                                                        JsonObject{{"dropPools", config}});
            ASSERT_TRUE(variant) << variant.error().what();
            auto expected = config.is_type(Json::Type::Array)
                                ? (config == Json(JsonArray{}) ? Json() : pool)
                                : config;
            EXPECT_EQ(variant->dropPoolConfig, expected);
        }
    });

const GameTestRegistration
    MONSTER_PART_MERGE("RootTest", "MonsterPartShallowMerge", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "monster-part-merge");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_isolation_modules(overlay, {{"merge-probe.animation", "{}"},
                                                      {"merge-probe.monstertype", R"JSON({
      "type":"merge-probe","categories":["merge-probe"],"parts":["body","tail","eyes","legs"],
      "animation":"merge-probe.animation",
      "baseParameters":{"scripts":["/base.lua"],"baseSkills":null,"specialSkills":["merge-skill-b"],
        "scale":1,"metaBoundBox":[0,0,1,1],"mouthOffset":[0,0],"feetOffset":[0,0],
        "statusSettings":{},"selfDamagePoly":[[0,0],[1,0],[0,1]]},
      "partParameterDescription":{
        "list":["mErGe",[1,2]],"map":["merge",{"left":1,"nested":{"old":1}}],
        "same":["merge",1],"different":["merge",1],"absent":["merge",null],"ignored":["merge",true],
        "reset":["merge",[-1]],"keepNull":["merge",[1]],"unknown":["future",42],"latent":[false,"untouched"],
        "sum":["aDD",10],"product":["MULTIPLY",2],"overrideValue":["oVerride","default"],
        "scripts":["merge",["/default.lua"]],"baseSkills":["merge",["merge-skill-a"]],
        "specialSkills":["merge",null]
      }
    })JSON"},
                                                      {"merge-probe.monsterpart", R"JSON({
      "name":"merge-probe-body","category":"merge-probe","type":"body","frames":{},
      "parameters":{"list":[3,4],"map":{"right":2,"nested":{"new":2}},
        "same":2,"different":"changed","absent":[5],"ignored":null,"reset":[0],"keepNull":[2],
        "unknown":"unused input","sum":3,"product":4,"overrideValue":"body","scripts":["/body.lua"]}
    })JSON"},
                                                      {"merge-tail.monsterpart", R"JSON({
      "name":"tail","category":"merge-probe","type":"tail","frames":{},
      "parameters":{"list":[5],"reset":false,"keepNull":null,"sum":-1,"product":3,"overrideValue":null}
    })JSON"},
                                                      {"merge-eyes.monsterpart", R"JSON({
      "name":"eyes","category":"merge-probe","type":"eyes","frames":{},
      "parameters":{"reset":[1],"scripts":[]}
    })JSON"},
                                                      {"merge-legs.monsterpart", R"JSON({
      "name":"legs","category":"merge-probe","type":"legs","frames":{},
      "parameters":{"list":[6],"reset":[2],"keepNull":[],"scripts":["/legs.lua"]}
    })JSON"},
                                                      {"merge-bad-method.monsterpart", R"JSON({
      "name":"bad-method","category":"merge-probe","type":"body","frames":{},"parameters":{"latent":null}
    })JSON"},
                                                      {"merge-missing-rule.monsterpart", R"JSON({
      "name":"missing-rule","category":"merge-probe","type":"body","frames":{},"parameters":{"missing":1}
    })JSON"},
                                                      {"merge-bad-default.monstertype", R"JSON({
      "type":"merge-bad-default","categories":["merge-probe"],"parts":[],"animation":"merge-probe.animation",
      "partParameterDescription":{"unused":["merge"]}
    })JSON"},
                                                      {"merge-skill-a.monsterskill", R"JSON({
      "name":"merge-skill-a","label":"a","image":"a.png",
      "parameters":{"scripts":["/skill-a.lua"],"baseSkills":["later-a"],"specialSkills":null}
    })JSON"},
                                                      {"merge-skill-b.monsterskill", R"JSON({
      "name":"merge-skill-b","label":"b","image":"b.png",
      "parameters":{"scripts":["/skill-b.lua"],"baseSkills":["later-b"],"specialSkills":["later-special"]}
    })JSON"},
                                                      {"merge-bad-script.monsterskill", R"JSON({
      "name":"merge-bad-script","label":"broken","image":"broken.png","parameters":{"scripts":false}
    })JSON"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto selectedBody = [](String const& name) {
            return JsonObject{{"selectedParts", JsonObject{{"body", name}}}};
        };
        auto variant =
            (*database)->monster_variant("merge-probe", 42, selectedBody("merge-probe-body"));
        ASSERT_TRUE(variant) << variant.error().what();
        auto expected = Json::parse_json(R"JSON({
    "list":[1,2,3,4,5,6],"map":{"left":1,"nested":{"new":2},"right":2},
    "same":1,"different":"changed","absent":[5],"ignored":true,"reset":[1,2],"keepNull":[1,2],
    "unknown":42,"latent":"untouched","sum":12,"product":24,"overrideValue":"body",
    "scripts":["/base.lua","/default.lua","/body.lua","/legs.lua","/skill-a.lua","/skill-b.lua"],
    "skills":["merge-skill-a","merge-skill-b"],"baseSkills":["merge-skill-a","later-a","later-b"],
    "specialSkills":["merge-skill-b","later-special"]
  })JSON");
        ASSERT_TRUE(expected) << expected.error().what();
        auto fields = expected->iterate_object();
        ASSERT_TRUE(fields) << fields.error().what();
        for (auto const& [key, value] : *fields)
            EXPECT_EQ(variant->parameters.get(key), value) << key.utf8();

        auto badMethod =
            (*database)->monster_variant("merge-probe", 42, selectedBody("bad-method"));
        ASSERT_FALSE(badMethod);
        EXPECT_NE(std::string_view(badMethod.error().what())
                      .find("Cannot convert from bool to string"),
                  std::string_view::npos);
        auto missingRule =
            (*database)->monster_variant("merge-probe", 42, selectedBody("missing-rule"));
        ASSERT_FALSE(missingRule);
        EXPECT_NE(std::string_view(missingRule.error().what())
                      .find("No such key in Json::get(\"missing\")"),
                  std::string_view::npos);
        auto badDefault = (*database)->monster_variant("merge-bad-default", 42);
        ASSERT_FALSE(badDefault);
        EXPECT_NE(std::string_view(badDefault.error().what()).find("Json::get(1) out of range"),
                  std::string_view::npos);
        auto badScriptParameters = selectedBody("merge-probe-body");
        badScriptParameters["specialSkills"] = JsonArray{"merge-bad-script"};
        auto badScript =
            (*database)->monster_variant("merge-probe", 42, std::move(badScriptParameters));
        ASSERT_FALSE(badScript);
        EXPECT_NE(std::string_view(badScript.error().what())
                      .find("Improper conversion to JsonArray from bool"),
                  std::string_view::npos);
    });

const GameTestRegistration
    MONSTER_GENERATION_RNG("RootTest", "MonsterGenerationRng", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "monster-generation");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_isolation_modules(overlay, {{"generation-probe.animation", "{}"},
                                                      {"generation-probe.monstertype", R"JSON({
      "type":"generation-probe","categories":["generation-probe"],"parts":["body","tail"],
      "animation":"generation-probe.animation","dropPools":["pool0","pool1","pool2"],
      "baseParameters":{"scripts":[],"scale":1,"metaBoundBox":[0,0,1,1],"mouthOffset":[0,0],"feetOffset":[0,0],
        "statusSettings":{"minimumLiquidStatusEffectPercentage":1,"appliesEnvironmentStatusEffects":false,
          "appliesWeatherStatusEffects":false},"selfDamagePoly":[[0,0],[1,0],[0,1]]}
    })JSON"},
                                                      {"generation-empty.monstertype", R"JSON({
      "type":"generation-empty","categories":["generation-empty"],"parts":[],
      "animation":"generation-probe.animation",
      "baseParameters":{"scripts":[],"scale":1,"metaBoundBox":[0,0,1,1],"mouthOffset":[0,0],"feetOffset":[0,0],
        "statusSettings":{},"selfDamagePoly":[[0,0],[1,0],[0,1]]}
    })JSON"},
                                                      {"generation-a.monsterpart", R"JSON({
      "name":"a","category":"generation-probe","type":"body","frames":{"body":"body-a.png","shared":"body-a.png"}
    })JSON"},
                                                      {"generation-b.monsterpart", R"JSON({
      "name":"b","category":"generation-probe","type":"body","frames":{"body":"body-b.png","shared":"body-b.png"}
    })JSON"},
                                                      {"generation-c.monsterpart", R"JSON({
      "name":"c","category":"generation-probe","type":"body","frames":{"body":5}
    })JSON"},
                                                      {"generation-x.monsterpart", R"JSON({
      "name":"x","category":"generation-probe","type":"tail","frames":{"tail":"tail-x.png","shared":"tail-x.png"}
    })JSON"},
                                                      {"generation-y.monsterpart", R"JSON({
      "name":"y","category":"generation-probe","type":"tail","frames":{"tail":"tail-y.png","shared":"tail-y.png"}
    })JSON"},
                                                      {"generation-a.monsterskill", R"JSON({
      "name":"generation-a","label":"a","image":"a.png",
      "parameters":{"generationMarker":"a"},"animationParameters":{"generationAnimation":"a"}
    })JSON"},
                                                      {"generation-d.monsterskill", R"JSON({
      "name":"generation-d","label":"d","image":"d.png",
      "parameters":{"generationMarker":"d"},"animationParameters":{"generationAnimation":"d"}
    })JSON"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto& monsters = **database;
        constexpr std::uint64_t SEED = 0x8123456789abcdef;

        Json parameters =
            JsonObject{{"seed", "9305357566071262703"},
                       {"skills", JsonArray{"generation-a", "generation-b", "generation-c",
                                            "generation-d", "generation-e"}},
                       {"skillCount", 3}};
        auto generated = monsters.random_monster("generation-probe", parameters);
        ASSERT_TRUE(generated) << generated.error().what();
        EXPECT_EQ(generated->seed, SEED);
        EXPECT_EQ(generated->animatorPartTags.value("body"), "/body-b.png");
        EXPECT_EQ(generated->animatorPartTags.value("tail"), "/tail-y.png");
        EXPECT_EQ(generated->animatorPartTags.value("shared"), "/tail-y.png");
        auto generatedSkills = generated->parameters.get("skills");
        ASSERT_TRUE(generatedSkills) << generatedSkills.error().what();
        EXPECT_EQ(*generatedSkills,
                  Json(JsonArray{"generation-d", "generation-b", "generation-a"}));
        EXPECT_EQ(generated->parameters.get("generationMarker"), Json("a"));
        EXPECT_EQ(generated->animatorConfig.get("generationAnimation"), Json("a"));
        EXPECT_EQ(generated->dropPoolConfig, Json("pool1"));

        auto numericSeed = parameters.set("seed", SEED);
        ASSERT_TRUE(numericSeed) << numericSeed.error().what();
        auto numeric = monsters.random_monster("generation-probe", *numericSeed);
        ASSERT_TRUE(numeric) << numeric.error().what();
        EXPECT_EQ(numeric->seed, SEED);
        EXPECT_EQ(numeric->animatorPartTags, generated->animatorPartTags);
        EXPECT_EQ(numeric->parameters.get("skills"), *generatedSkills);

        auto selectedParts =
            parameters.set("selectedParts", JsonObject{{"body", "a"}, {"tail", "x"}});
        ASSERT_TRUE(selectedParts) << selectedParts.error().what();
        auto selected = monsters.random_monster("generation-probe", *selectedParts);
        ASSERT_TRUE(selected) << selected.error().what();
        EXPECT_EQ(selected->animatorPartTags.value("body"), "/body-a.png");
        EXPECT_EQ(selected->animatorPartTags.value("tail"), "/tail-x.png");
        EXPECT_EQ(selected->animatorPartTags.value("shared"), "/tail-x.png");
        EXPECT_EQ(selected->parameters.get("skills"), *generatedSkills);
        EXPECT_EQ(selected->dropPoolConfig, generated->dropPoolConfig);

        // A binary lookup must reject a non-equal successor as well as the end of the pool.
        for (String const& name : {String("B"), String("z")}) {
            auto missing =
                monsters.monster_variant("generation-probe", SEED,
                                         JsonObject{{"selectedParts", JsonObject{{"body", name}}}});
            ASSERT_FALSE(missing);
            auto message = std::string_view(missing.error().what());
            EXPECT_NE(message.find(Star::format("Key '{}' not found in Map::get()", name)),
                      std::string_view::npos)
                << message;
        }

        auto split =
            monsters.monster_variant("generation-probe", SEED,
                                     JsonObject{{"baseSkills", JsonArray{"base0", "base1"}},
                                                {"specialSkills",
                                                 JsonArray{"generation-a", "generation-b",
                                                           "generation-c", "generation-d"}},
                                                {"skillCount", 5}});
        ASSERT_TRUE(split) << split.error().what();
        EXPECT_EQ(split->parameters.get("skills"), Json(JsonArray{"base1", "base0", "generation-a",
                                                                  "generation-c", "generation-b"}));
        EXPECT_EQ(split->dropPoolConfig, Json("pool0"));

        // A malformed frame is parsed only if its part survives selection. Even a
        // category with no parts must not inspect selectedParts.
        constexpr std::uint64_t MALFORMED_SEED = 0xffffffffffffffff;
        EXPECT_FALSE(monsters.monster_variant("generation-probe", MALFORMED_SEED));
        auto rescued = monsters.monster_variant("generation-probe", MALFORMED_SEED, *selectedParts);
        ASSERT_TRUE(rescued) << rescued.error().what();
        auto empty =
            monsters.monster_variant("generation-empty", SEED, JsonObject{{"selectedParts", 7}});
        ASSERT_TRUE(empty) << empty.error().what();
        EXPECT_TRUE(empty->animatorPartTags.empty());

        auto stored = monsters.write_monster_variant_to_json(*selected);
        ASSERT_TRUE(stored) << stored.error().what();
        EXPECT_EQ(stored->get<std::uint64_t>("seed"), SEED);
        auto fromDisk = monsters.read_monster_variant_from_json(*stored);
        ASSERT_TRUE(fromDisk) << fromDisk.error().what();
        EXPECT_EQ(fromDisk->seed, SEED);
        EXPECT_EQ(fromDisk->uniqueParameters, *selectedParts);
        EXPECT_EQ(fromDisk->animatorPartTags, selected->animatorPartTags);

        auto wire = monsters.write_monster_variant(*selected);
        ASSERT_TRUE(wire) << wire.error().what();
        auto fromWire = monsters.read_monster_variant(*wire);
        ASSERT_TRUE(fromWire) << fromWire.error().what();
        EXPECT_EQ(fromWire->seed, SEED);
        EXPECT_EQ(fromWire->uniqueParameters, *selectedParts);
        EXPECT_EQ(fromWire->animatorPartTags, selected->animatorPartTags);
        auto created = monsters.create_monster(std::move(*fromWire), 1.0f);
        ASSERT_TRUE(created) << created.error().what();
        EXPECT_EQ((*created)->net_store(), *wire);
    });

const GameTestRegistration
    MONSTER_PART_POOL_DUPLICATE("RootTest", "MonsterPartPoolDuplicate", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "monster-part-pool-duplicate");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        String part =
            R"({"name":"repeated","category":"part-pool-probe","type":"body","frames":{}})";
        ASSERT_TRUE(write_isolation_modules(overlay, {{"part-pool-first.monsterpart", part},
                                                      {"part-pool-second.monsterpart", part}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto parts = (*assets)->scan_extension("monsterpart");
        ASSERT_TRUE(parts) << parts.error().what();
        String duplicateFile;
        for (auto const& file : parts->get()) {
            if (file.string() == "/part-pool-first.monsterpart" ||
                file.string() == "/part-pool-second.monsterpart")
                duplicateFile = file.string();
        }
        ASSERT_FALSE(duplicateFile.empty());
        auto database = (*root)->content().get<MonsterDatabase>();
        ASSERT_FALSE(database);
        auto message = std::string_view(database.error().what());
        EXPECT_NE(message.find(Star::format("Error loading monster part '{}'", duplicateFile)),
                  std::string_view::npos)
            << message;
        EXPECT_NE(message.find(
                      "Repeat monster part name 'repeated' for category 'part-pool-probe'"),
                  std::string_view::npos)
            << message;
    });

}  // namespace
