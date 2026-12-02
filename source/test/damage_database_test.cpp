#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.damage_database;
import star.damage_types;
import star.damage;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.game_types;
import star.line;
import star.poly;
import star.status_types;
import star.vector;
import star.lua;
import star.lua_game_converters;
import star.unicode;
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
    auto damage_directory = File::create_directories(File::relative_to(directory, "damage"));
    if (!damage_directory)
        return std::unexpected(std::move(damage_directory.error()));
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
    settings.worker_pool_size = 1;
    settings.asset_time_to_live = 10;
    return Assets::create(logger, fixture.root().random(), fixture.root().logMap(), settings,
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

TEST(DamageValueTest, DefaultValuesAndRepeatIdentity) {
    DamageSource source;
    EXPECT_TRUE(source.track_source_entity);
    EXPECT_FALSE(source.ray_check);
    EXPECT_EQ(source.damage_type, DamageType::NoDamage);
    EXPECT_EQ(source.source_entity_id, null_entity_id);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(source.damage_area));
    auto stored = source.to_json();
    ASSERT_TRUE(stored);
    EXPECT_EQ(DamageSource::create(*stored), source);
    auto other = source;
    other.damage_repeat_group = "";
    EXPECT_NE(other, source);
    other = source;
    other.damage_repeat_timeout = 0;
    EXPECT_NE(other, source);

    DamageNotification notification;
    EXPECT_EQ(notification.source_entity_id, null_entity_id);
    EXPECT_EQ(notification.target_entity_id, null_entity_id);
    EXPECT_EQ(notification.hit_type, HitType::Hit);
    auto event = notification.to_json();
    ASSERT_TRUE(event);
    EXPECT_EQ(event->get_string("hitType"), "Hit");
    EXPECT_EQ(DamageNotification::create(*event), notification);
}

TEST(DamageValueTest, ConfigAndStoredGeometryKeepTheirType) {
    Json const points = JsonArray{JsonArray{3, 5}, JsonArray{1, 2}};
    Json const ambiguous = JsonObject{{"damage", 4}, {"damageArea", points}};
    auto rejected = DamageSource::create(ambiguous);
    ASSERT_FALSE(rejected);
    EXPECT_NE(std::string_view(rejected.error().what()).find("Ambiguous"), std::string_view::npos);
    for (String const& type : {String("poly"), String("line")}) {
        JsonObject config{{"damage", 4},
                          {type, points},
                          {"knockback", JsonArray{1, 2}},
                          {"damageRepeatGroup", "arm"},
                          {"damageRepeatTimeout", 0.5},
                          {"statusEffects", JsonArray{"slow"}}};
        auto source = DamageSource::create(config);
        ASSERT_TRUE(source);
        EXPECT_EQ(std::holds_alternative<Line2F>(source->damage_area), type == "line");
        auto stored = source->to_json();
        ASSERT_TRUE(stored);
        EXPECT_EQ(stored->get("damageArea"), points);
        EXPECT_EQ(stored->get_string("damageAreaType"), type);
        EXPECT_EQ(DamageSource::create(*stored), *source);
        auto tagged = ambiguous.set("damageAreaType", type);
        ASSERT_TRUE(tagged);
        auto restored = DamageSource::create(*tagged);
        ASSERT_TRUE(restored);
        EXPECT_EQ(restored->damage_area, source->damage_area);
    }
    // Config polygons retain precedence over line and presentation keys. Untagged
    // legacy polygons with a point count other than two have unambiguous winding.
    auto both = DamageSource::create(
        JsonObject{{"damage", 4}, {"line", 3}, {"poly", points}, {"damageArea", 42}});
    ASSERT_TRUE(both);
    EXPECT_TRUE(std::holds_alternative<PolyF>(both->damage_area));
    Json const clockwise = JsonArray{JsonArray{0, 0}, JsonArray{0, 1}, JsonArray{1, 0}};
    auto legacy = DamageSource::create(JsonObject{{"damage", 4}, {"damageArea", clockwise}});
    ASSERT_TRUE(legacy);
    auto stored = legacy->to_json();
    ASSERT_TRUE(stored);
    EXPECT_EQ(stored->get("damageArea"), clockwise);
    EXPECT_FALSE(DamageSource::create(
        JsonObject{{"damage", 4}, {"damageArea", clockwise}, {"damageAreaType", "line"}}));
    EXPECT_FALSE(DamageSource::create(
        JsonObject{{"damage", 4}, {"damageArea", points}, {"damageAreaType", "unknown"}}));
}

TEST(DamageValueTest, SourceWireRetainsLegacyOrderAndVariantTags) {
    PolyF const poly{Vec2F(1, 2), Vec2F(3, 4), Vec2F(5, -6)};
    Line2F const line(Vec2F(-3, 2), Vec2F(1, 8));
    Vec2F const vector(19, -2);
    for (std::uint8_t tag : std::array<std::uint8_t, 3>{0, 1, 2}) {
        SCOPED_TRACE(static_cast<unsigned>(tag));
        DamageSource source{DamageType::IgnoresDef,
                            {},
                            2.5f,
                            false,
                            31,
                            EntityDamageTeam(TeamType::PVP, 7),
                            String("arm"),
                            0.5f,
                            "frost",
                            {{"slow", 3.0f}},
                            {},
                            true};
        DataStreamBuffer legacy;
        ASSERT_TRUE(legacy << source.damage_type << tag);
        if (tag == 1) {
            source.damage_area = poly;
            source.knockback = 3.5f;
            ASSERT_TRUE(legacy << poly);
        } else if (tag == 2) {
            source.damage_area = line;
            source.knockback = vector;
            ASSERT_TRUE(legacy << line);
        }
        ASSERT_TRUE(legacy << source.damage << source.track_source_entity << source.source_entity_id
                           << source.team << source.damage_repeat_group
                           << source.damage_repeat_timeout << source.damage_source_kind
                           << source.status_effects << tag);
        if (tag == 1)
            ASSERT_TRUE(legacy << 3.5f);
        else if (tag == 2)
            ASSERT_TRUE(legacy << vector);
        ASSERT_TRUE(legacy << source.ray_check);
        auto encoded = DataStreamBuffer::serialize(source);
        ASSERT_TRUE(encoded);
        EXPECT_EQ(*encoded, legacy.data());
        EXPECT_EQ(DataStreamBuffer::deserialize<DamageSource>(legacy.span()), source);
    }
}

TEST(DamageValueTest, RequestAndNotificationRetainLegacyLayout) {
    DamageRequest request{HitType::Kill, DamageType::Status, 12, Vec2F(3, -1), -37,
                          "ice",         {{"slow", 1.5f}}};
    DataStreamBuffer hit;
    ASSERT_TRUE(hit << request.hit_type << request.damage_type << request.damage
                    << request.knockback_momentum << request.source_entity_id
                    << request.damage_source_kind << request.status_effects);
    EXPECT_EQ(DataStreamBuffer::serialize(request), hit.data());
    EXPECT_EQ(DataStreamBuffer::deserialize<DamageRequest>(hit.span()), request);

    DamageNotification event{-37, 65, Vec2F(0.5f, -1), 12, 6, HitType::Kill, "ice", "metal"};
    DataStreamBuffer legacy;
    ASSERT_TRUE(legacy.viwrite(event.source_entity_id));
    ASSERT_TRUE(legacy.viwrite(event.target_entity_id));
    ASSERT_TRUE(legacy.vfwrite(event.position[0], 0.01f));
    ASSERT_TRUE(legacy.vfwrite(event.position[1], 0.01f));
    ASSERT_TRUE(legacy << event.damage_dealt << event.health_lost << event.hit_type
                       << event.damage_source_kind << event.target_material_kind);
    EXPECT_EQ(DataStreamBuffer::serialize(event), legacy.data());
    EXPECT_EQ(DataStreamBuffer::deserialize<DamageNotification>(legacy.span()), event);
}

const GameTestRegistration damage_lookup(
    "DamageDatabaseTest", "CaseInsensitiveKindsAndIndependentElementalTypes",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto default_kind = (*database)->damage_kind("");
        auto named_default = (*database)->damage_kind("DEFAULT");
        ASSERT_TRUE(default_kind);
        ASSERT_TRUE(named_default);
        EXPECT_EQ(&default_kind->get(), &named_default->get());
        EXPECT_EQ(default_kind->get().name, "DeFaUlT");
        EXPECT_FALSE((*database)->damage_kind("unknown"));

        // This type has no damage kind with the same name. Conversely, a damage kind
        // is not an elemental type, and must get the domain's unknown-type error.
        auto element = (*database)->elemental_type("ElementOnly");
        ASSERT_TRUE(element) << element.error().what();
        EXPECT_EQ(element->get().resistance_stat, "elementResistance");
        fixture.check(element->get().name == "ElementOnly", "element retains its declared name");
        fixture.check(std::addressof(mixed->get().elemental_type.get()) ==
                          std::addressof(element->get()),
                      "kind references the element in its own catalog");
        auto kind_only = (*database)->elemental_type("KindOnly");
        ASSERT_FALSE(kind_only);
        EXPECT_NE(std::string_view(kind_only.error().what()).find("Unknown elemental type"),
                  std::string_view::npos);
        EXPECT_FALSE((*database)->elemental_type("elementonly"));

        auto default_element = (*database)->elemental_type("default");
        auto null_element_kind = (*database)->damage_kind("KindOnly");
        if (!fixture.check(bool(default_element) && bool(null_element_kind),
                           "default element and null-element kind resolve"))
            return;
        fixture.check(std::addressof(default_kind->get().elemental_type.get()) ==
                          std::addressof(default_element->get()),
                      "missing elementalType binds the default element");
        fixture.check(std::addressof(null_element_kind->get().elemental_type.get()) ==
                          std::addressof(default_element->get()),
                      "null elementalType binds the default element");
    });

const GameTestRegistration damage_duplicates(
    "DamageDatabaseTest", "RejectsExactAndCaseOnlyKindDuplicates", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        for (String const& duplicate : {String("MiXeD"), String("mIxEd")}) {
            SCOPED_TRACE(duplicate.utf8());
            auto case_directory = File::relative_to(*directory, duplicate);
            auto database = damage_fixture(fixture, case_directory,
                                           {{"damage/first.damage", R"({"kind":"MiXeD"})"},
                                            {"damage/second.damage",
                                             Star::format(R"({{"kind":"{}"}})", duplicate)}});
            ASSERT_FALSE(database);
            auto message = std::string_view(database.error().what());
            EXPECT_NE(message.find("Duplicate damage kind Name"), std::string_view::npos);
            EXPECT_NE(message.find(".damage"), std::string_view::npos);
        }
    });

const GameTestRegistration damage_duplicate_payload(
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
        auto const& duplicate_path = std::next(files->get().begin())->string();
        auto duplicate_file = File::relative_to(*directory, duplicate_path.utf8().substr(1));
        if (!fixture.check(
                bool(File::write_file(String(R"({"kind":"mixed","effects":[],"elementalType":3})"),
                                      duplicate_file)),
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
        fixture.check(summary->asset == duplicate_path.utf8(),
                      "duplicate identifies its defining file");
        fixture.check(summary->asset_provider.contains("damage-catalog-test-provider"),
                      "duplicate identifies its asset provider");
    });

const GameTestRegistration damage_undefined_element(
    "DamageDatabaseTest", "RejectsUndefinedElementalTypeDuringLoad", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto database =
            damage_fixture(fixture, *directory,
                           {{"damage/invalid.damage",
                             R"({"kind":"MissingElementKind","elementalType":"MissingElement"})"}});
        ASSERT_FALSE(database);
        auto message = std::string_view(database.error().what());
        EXPECT_NE(message.find("Undefined elemental type MissingElement"), std::string_view::npos);
        EXPECT_NE(message.find("MissingElementKind"), std::string_view::npos);
    });

const GameTestRegistration damage_nested_effects(
    "DamageDatabaseTest", "NestedEffectsPreservePayloadsAndNullDefaults", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto number_particle = elemental->get().damage_number_particles.get(HitType::Kill);
        ASSERT_TRUE(number_particle);
        EXPECT_EQ(number_particle->get(), "finish");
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

const GameTestRegistration damage_nested_failures(
    "DamageDatabaseTest", "NestedTypesAndHitNamesRetainFirstErrorOrder", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        struct Failure {
            String elements;
            String damage;
            bool map_error;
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
            auto case_directory = File::relative_to(*directory, Star::format("case{}", index++));
            auto database =
                failure.elements.empty()
                    ? damage_fixture(fixture, case_directory,
                                     {{"damage/invalid.damage", failure.damage}})
                    : damage_fixture(fixture, case_directory,
                                     {{"damage/elementaltypes.config", failure.elements},
                                      {"damage/invalid.damage", failure.damage}});
            ASSERT_FALSE(database);
            EXPECT_EQ(database.error().is<MapException>(), failure.map_error);
            EXPECT_EQ(database.error().is<JsonException>(), !failure.map_error);
            auto summary = database.error().diagnostic_summary();
            fixture.check(summary->asset == (failure.elements.empty()
                                                 ? "/damage/invalid.damage"
                                                 : "/damage/elementaltypes.config"),
                          "the first failing asset is retained");
            fixture.check(summary->asset_provider.contains("damage-catalog-test-provider"),
                          "nested error retains its asset provider");
        }
    });

const GameTestRegistration damageEnumJsonBoundaries(
    "DamageTypesTest", "JsonDefaultsCanonicalNamesAndFirstError", [](GameTest&) {
        for (Json const& input :
             {Json(JsonObject{{"damage", 3}}),
              Json(JsonObject{{"damage", 3}, {"hitType", Json()}, {"damageType", Json()}})}) {
            auto request = DamageRequest::create(input);
            ASSERT_TRUE(request);
            EXPECT_EQ(request->hit_type, HitType::Hit);
            EXPECT_EQ(request->damage_type, DamageType::Damage);
            auto stored = request->to_json();
            ASSERT_TRUE(stored);
            EXPECT_EQ(stored->get_string("hitType"), "Hit");
            EXPECT_EQ(stored->get_string("damageType"), "Damage");
        }
        auto mixedCase = DamageRequest::create(
            JsonObject{{"damage", 3}, {"hitType", "sTrOnGhIt"}, {"damageType", "iGnOrEsDeF"}});
        ASSERT_TRUE(mixedCase);
        EXPECT_EQ(mixedCase->hit_type, HitType::StrongHit);
        EXPECT_EQ(mixedCase->damage_type, DamageType::IgnoresDef);
        auto stored = mixedCase->to_json();
        ASSERT_TRUE(stored);
        EXPECT_EQ(stored->get_string("hitType"), "StrongHit");
        EXPECT_EQ(stored->get_string("damageType"), "IgnoresDef");

        // An unknown first enum wins over a later malformed UTF-8 name or missing damage.
        for (String const& name :
             {String("unknown"), String("日本語"), String(std::string_view("Hit\0", 4))}) {
            auto rejected = DamageRequest::create(
                JsonObject{{"hitType", name},
                           {"damageType", String(std::string_view("Damage\xff", 7))}});
            ASSERT_FALSE(rejected);
            EXPECT_TRUE(rejected.error().is<MapException>());
        }
        auto malformed =
            DamageRequest::create(JsonObject{{"hitType", String(std::string_view("Hit\xff", 4))},
                                             {"damageType", "unknown"}});
        ASSERT_FALSE(malformed);
        EXPECT_TRUE(malformed.error().is<UnicodeException>());
        auto team = EntityDamageTeam::create(JsonObject{{"type", "FrIeNdLy"}});
        ASSERT_TRUE(team);
        EXPECT_EQ(team->type, TeamType::Friendly);
        EXPECT_EQ(team->team, 0);
        EXPECT_EQ(team->to_json(), Json(JsonObject{{"type", "friendly"}, {"team", 0}}));
    });

const GameTestRegistration damageEnumLuaBoundaries(
    "DamageTypesTest", "LuaOptionalLookupAndCanonicalRoundTrip", [](GameTest&) {
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto context = (*engine)->create_context();
        ASSERT_TRUE(context);
        auto defaults = context->eval<DamageRequest>("return {damage = 3}");
        ASSERT_TRUE(defaults);
        EXPECT_EQ(defaults->hit_type, HitType::Hit);
        EXPECT_EQ(defaults->damage_type, DamageType::Damage);
        auto request = context->eval<DamageRequest>(
            "return {damage = 3, hitType = 'sTrOnGhIt', damageType = 'iGnOrEsDeF'}");
        ASSERT_TRUE(request);
        ASSERT_TRUE(context->set_path("request", *request));
        auto rendered = context->eval<bool>(
            "return request.hitType == 'StrongHit' and request.damageType == 'IgnoresDef'");
        ASSERT_TRUE(rendered);
        EXPECT_TRUE(*rendered);

        for (String const& name :
             {String("unknown"), String("日本語"), String(std::string_view("Hit\0", 4))}) {
            ASSERT_TRUE(context->set_path("name", name));
            auto value = context->eval<LuaValue>(
                "return {damage = 3, hitType = name, damageType = string.char(255)}");
            ASSERT_TRUE(value);
            auto rejected = (*engine)->lua_maybe_to<DamageRequest>(*value);
            ASSERT_TRUE(rejected);
            EXPECT_FALSE(*rejected);
        }
        auto malformed = context->eval<LuaValue>(
            "return {damage = 3, hitType = 'Hit' .. string.char(255), damageType = 'unknown'}");
        ASSERT_TRUE(malformed);
        auto rejected = (*engine)->lua_maybe_to<DamageRequest>(*malformed);
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().is<UnicodeException>());

        DamageNotification notification;
        notification.hit_type = HitType::ShieldHit;
        ASSERT_TRUE(context->set_path("notification", notification));
        auto roundTrip = context->eval<DamageNotification>("return notification");
        ASSERT_TRUE(roundTrip);
        EXPECT_EQ(roundTrip->hit_type, HitType::ShieldHit);
        auto unknown =
            context->eval<LuaValue>("notification.hitType = 'unknown'; return notification");
        ASSERT_TRUE(unknown);
        auto noNotification = (*engine)->lua_maybe_to<DamageNotification>(*unknown);
        ASSERT_TRUE(noNotification);
        EXPECT_FALSE(*noNotification);
    });
