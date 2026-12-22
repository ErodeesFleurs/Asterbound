#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.damage_database;
import star.damage_types;
import star.byte_array;
import star.file;
import star.format;
import star.game_test;
import star.json;
import star.logging;
import star.map;
import star.root;
import star.string;

using namespace Star;

namespace {

// Only these assets participate in each database load; the shared game Root
// supplies runtime services, not damage definitions from the installed game.
std::expected<std::shared_ptr<Assets>, StarException>
damage_assets(GameTest& fixture, Logger& logger, String const& directory,
              std::initializer_list<std::pair<String, String>> files) {
    auto damageDirectory = File::create_directories(File::relative_to(directory, "damage"));
    if (!damageDirectory)
        return std::unexpected(std::move(damageDirectory.error()));
    auto preload = File::write_file(String("[]"), File::relative_to(directory, "preload.config"));
    if (!preload)
        return std::unexpected(std::move(preload.error()));
    auto metadata = File::write_file(String(R"({"name":"damage-catalog-test-provider"})"),
                                     File::relative_to(directory, "_metadata"));
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto elements = File::write_file(String(R"({
    "default":{"resistanceStat":"defaultResistance","damageNumberParticles":{}},
    "ElementOnly":{"resistanceStat":"elementResistance","damageNumberParticles":{}}
  })"),
                                     File::relative_to(directory, "damage/elementaltypes.config"));
    if (!elements)
        return std::unexpected(std::move(elements.error()));
    for (auto const& [path, contents] : files) {
        auto written = File::write_file(contents, File::relative_to(directory, path));
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    Assets::Settings settings{};
    settings.workerPoolSize = 1;
    settings.assetTimeToLive = 10;
    return Assets::create(logger, fixture.root().random(), fixture.root().log_map(), settings,
                          {directory});
}

std::expected<std::shared_ptr<DamageDatabase>, StarException>
damage_fixture(GameTest& fixture, String const& directory,
               std::initializer_list<std::pair<String, String>> files) {
    Logger logger;
    auto assets = damage_assets(fixture, logger, directory, files);
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return DamageDatabase::create(**assets);
}

}  // namespace

const GameTestRegistration DAMAGE_LOOKUP(
    "DamageDatabaseTest", "CaseInsensitiveKindsAndIndependentElementalTypes",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto database = damage_fixture(fixture, *directory,
                                       {{"damage/default.damage", R"({"kind":"DeFaUlT"})"},
                                        {"damage/mixed.damage",
                                         R"({"kind":"MiXeD","elementalType":"ElementOnly"})"},
                                        {"damage/kindonly.damage",
                                         R"({"kind":"KindOnly","elementalType":null})"}});
        ASSERT_TRUE(database) << database.error().what();
        auto mixed = (*database)->damage_kind("MiXeD");
        ASSERT_TRUE(mixed);
        EXPECT_EQ(mixed->get().name, "MiXeD");
        for (String const& query : {String("mixed"), String("MIXED"), String("mIxEd")}) {
            auto found = (*database)->damage_kind(query);
            ASSERT_TRUE(found) << found.error().what();
            EXPECT_EQ(&found->get(), &mixed->get());
        }
        auto defaultKind = (*database)->damage_kind("");
        auto namedDefault = (*database)->damage_kind("DEFAULT");
        ASSERT_TRUE(defaultKind);
        ASSERT_TRUE(namedDefault);
        EXPECT_EQ(&defaultKind->get(), &namedDefault->get());
        EXPECT_EQ(defaultKind->get().name, "DeFaUlT");
        EXPECT_FALSE((*database)->damage_kind("unknown"));

        // This type has no damage kind with the same name. Conversely, a damage kind
        // is not an elemental type, and must get the domain's unknown-type error.
        auto element = (*database)->elemental_type("ElementOnly");
        ASSERT_TRUE(element) << element.error().what();
        EXPECT_EQ(element->get().resistanceStat, "elementResistance");
        fixture.check(element->get().name == "ElementOnly", "element retains its declared name");
        fixture.check(std::addressof(mixed->get().elementalType.get()) ==
                          std::addressof(element->get()),
                      "kind references the element in its own catalog");
        auto kindOnly = (*database)->elemental_type("KindOnly");
        ASSERT_FALSE(kindOnly);
        EXPECT_NE(std::string_view(kindOnly.error().what()).find("Unknown elemental type"),
                  std::string_view::npos);
        EXPECT_FALSE((*database)->elemental_type("elementonly"));

        auto defaultElement = (*database)->elemental_type("default");
        auto nullElementKind = (*database)->damage_kind("KindOnly");
        if (!fixture.check(bool(defaultElement) && bool(nullElementKind),
                           "default element and null-element kind resolve"))
            return;
        fixture.check(std::addressof(defaultKind->get().elementalType.get()) ==
                          std::addressof(defaultElement->get()),
                      "missing elementalType binds the default element");
        fixture.check(std::addressof(nullElementKind->get().elementalType.get()) ==
                          std::addressof(defaultElement->get()),
                      "null elementalType binds the default element");
    });

const GameTestRegistration DAMAGE_DUPLICATES(
    "DamageDatabaseTest", "RejectsExactAndCaseOnlyKindDuplicates", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        for (String const& duplicate : {String("MiXeD"), String("mIxEd")}) {
            SCOPED_TRACE(duplicate.utf8());
            auto caseDirectory = File::relative_to(*directory, duplicate);
            auto database = damage_fixture(fixture, caseDirectory,
                                           {{"damage/first.damage", R"({"kind":"MiXeD"})"},
                                            {"damage/second.damage",
                                             Star::format(R"({{"kind":"{}"}})", duplicate)}});
            ASSERT_FALSE(database);
            auto message = std::string_view(database.error().what());
            EXPECT_NE(message.find("Duplicate damage kind Name"), std::string_view::npos);
            EXPECT_NE(message.find(".damage"), std::string_view::npos);
        }
    });

const GameTestRegistration DAMAGE_DUPLICATE_PAYLOAD(
    "DamageDatabaseTest", "DuplicateKindPrecedesMalformedEffectsAndKeepsProvider",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create damage fixture directory"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove damage fixture directory");
        });
        Logger logger;
        auto assets = damage_assets(fixture, logger, *directory,
                                    {{"damage/first.damage", R"({"kind":"MiXeD"})"},
                                     {"damage/second.damage", R"({"kind":"MiXeD"})"}});
        if (!fixture.check(bool(assets),
                           assets ? "load damage fixture assets" : assets.error().what()))
            return;
        auto files = (*assets)->scan_extension("damage");
        if (!fixture.check(bool(files),
                           files ? "scan damage fixture assets" : files.error().what()))
            return;
        if (!fixture.check(files->get().size() == 2, "both candidate kinds are indexed"))
            return;
        // Detect the second asset in traversal order instead of assuming filenames are sorted.
        auto const& duplicatePath = std::next(files->get().begin())->string();
        auto duplicateFile = File::relative_to(*directory, duplicatePath.utf8().substr(1));
        if (!fixture.check(
                bool(File::write_file(String(R"({"kind":"mixed","effects":[],"elementalType":3})"),
                                      duplicateFile)),
                "write malformed duplicate payload"))
            return;

        auto database = DamageDatabase::create(**assets);
        if (!fixture.check(!database, "duplicate kind must reject catalog creation"))
            return;
        auto const& error = database.error();
        auto summary = error.diagnostic_summary();
        fixture.check(std::string_view(error.what()).contains("Duplicate damage kind Name mixed"),
                      error.what());
        fixture.check(!error.is<JsonException>(), "duplicate error precedes malformed payload");
        fixture.check(summary->asset == duplicatePath.utf8(),
                      "duplicate identifies its defining file");
        fixture.check(summary->assetProvider.contains("damage-catalog-test-provider"),
                      "duplicate identifies its asset provider");
    });

const GameTestRegistration DAMAGE_UNDEFINED_ELEMENT(
    "DamageDatabaseTest", "RejectsUndefinedElementalTypeDuringLoad", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto database =
            damage_fixture(fixture, *directory,
                           {{"damage/invalid.damage",
                             R"({"kind":"MissingElementKind","elementalType":"MissingElement"})"}});
        ASSERT_FALSE(database);
        auto message = std::string_view(database.error().what());
        EXPECT_NE(message.find("Undefined elemental type MissingElement"), std::string_view::npos);
        EXPECT_NE(message.find("MissingElementKind"), std::string_view::npos);
    });

const GameTestRegistration DAMAGE_NESTED_EFFECTS(
    "DamageDatabaseTest", "NestedEffectsPreservePayloadsAndNullDefaults", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto database =
            damage_fixture(fixture, *directory,
                           {{"damage/elementaltypes.config", R"({
        "default":{"resistanceStat":"health","damageNumberParticles":{"hIt":"normal","kIlL":"finish"}}
      })"},
                            {"damage/nested.damage", R"({
        "kind":"Nested","effects":{
          "flesh":{"hIt":{"sounds":["impact"],"particles":{"type":"spark"}},"kIlL":{}},
          "metal":{"sTrOnGhIt":{"sounds":null,"particles":null}}
        }
      })"},
                            {"damage/missing.damage", R"({"kind":"Missing"})"},
                            {"damage/null.damage", R"({"kind":"Null","effects":null})"}});
        ASSERT_TRUE(database) << database.error().what();
        auto elemental = (*database)->elemental_type("default");
        ASSERT_TRUE(elemental);
        auto numberParticle = elemental->get().damageNumberParticles.get(HitType::Kill);
        ASSERT_TRUE(numberParticle);
        EXPECT_EQ(numberParticle->get(), "finish");
        auto nested = (*database)->damage_kind("nested");
        ASSERT_TRUE(nested);
        auto flesh = nested->get().effects.get("flesh");
        ASSERT_TRUE(flesh);
        auto hit = flesh->get().get(HitType::Hit);
        ASSERT_TRUE(hit);
        EXPECT_EQ(hit->get().sounds, Json(JsonArray{"impact"}));
        EXPECT_EQ(hit->get().particles, Json(JsonObject{{"type", "spark"}}));
        auto kill = flesh->get().get(HitType::Kill);
        ASSERT_TRUE(kill);
        EXPECT_EQ(kill->get().sounds, Json(JsonArray{}));
        EXPECT_EQ(kill->get().particles, Json(JsonArray{}));
        auto metal = nested->get().effects.get("metal");
        ASSERT_TRUE(metal);
        auto strong = metal->get().get(HitType::StrongHit);
        ASSERT_TRUE(strong);
        EXPECT_TRUE(strong->get().sounds.is_null());
        EXPECT_TRUE(strong->get().particles.is_null());
        for (String const& name : {String("Missing"), String("Null")}) {
            auto empty = (*database)->damage_kind(name);
            ASSERT_TRUE(empty);
            EXPECT_TRUE(empty->get().effects.empty());
        }
    });

const GameTestRegistration DAMAGE_NESTED_FAILURES(
    "DamageDatabaseTest", "NestedTypesAndHitNamesRetainFirstErrorOrder", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        struct Failure {
            String elements;
            String damage;
            bool mapError;
        };
        Failure const cases[] = {
            // Resistance is read before the unknown particle name.
            {R"({"default":{"resistanceStat":3,"damageNumberParticles":{"UnknownHit":3}}})",
             R"({"kind":"Invalid"})", false},
            // Particle names are resolved before particle strings or damage files.
            {R"({"default":{"resistanceStat":"health","damageNumberParticles":{"UnknownHit":3}}})",
             R"({"kind":3})", true},
            {R"({"default":{"resistanceStat":"health","damageNumberParticles":[]}})",
             R"({"kind":"Invalid","elementalType":"unknown"})", false},
            // The effects object and each material's hit object precede elemental lookup.
            {"", R"({"kind":"Invalid","effects":[],"elementalType":"unknown"})", false},
            {"", R"({"kind":"Invalid","effects":{"flesh":[]},"elementalType":"unknown"})", false},
            // A hit payload is queried for sounds/particles before resolving its name.
            {"", R"({"kind":"Invalid","effects":{"flesh":{"UnknownHit":3}}})", false},
            {"", R"({"kind":"Invalid","effects":{"flesh":{"Hit":null}}})", false},
            {"",
             R"({"kind":"Invalid","effects":{"flesh":{"UnknownHit":{}}},"elementalType":"unknown"})",
             true}};
        unsigned index = 0;
        for (auto const& failure : cases) {
            SCOPED_TRACE(index);
            auto caseDirectory = File::relative_to(*directory, Star::format("case{}", index++));
            auto database =
                failure.elements.empty()
                    ? damage_fixture(fixture, caseDirectory,
                                     {{"damage/invalid.damage", failure.damage}})
                    : damage_fixture(fixture, caseDirectory,
                                     {{"damage/elementaltypes.config", failure.elements},
                                      {"damage/invalid.damage", failure.damage}});
            ASSERT_FALSE(database);
            EXPECT_EQ(database.error().is<MapException>(), failure.mapError);
            EXPECT_EQ(database.error().is<JsonException>(), !failure.mapError);
            auto summary = database.error().diagnostic_summary();
            fixture.check(summary->asset == (failure.elements.empty()
                                                 ? "/damage/invalid.damage"
                                                 : "/damage/elementaltypes.config"),
                          "the first failing asset is retained");
            fixture.check(summary->assetProvider.contains("damage-catalog-test-provider"),
                          "nested error retains its asset provider");
        }
    });
