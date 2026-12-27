import std;
import star.json;
import star.ordered_map;
import star.io_device;
import star.list;
import star.hash;
import star.data_stream;
import star.ref_ptr;
import star.logging;
import star.format;
import star.root_base;
import star.root;
import star.content_runtime;
import star.algorithm;
import star.file;
import star.game_test;
import star.lua;
import star.lua_converters;
import star.lua_root;
import star.random;
import star.string;
import star.game_types;
import star.map;
import star.vector;
import star.world_server;
import star.object;
import star.object_database;
import star.item;
import star.inventory_types;
import star.player;
import star.player_factory;
import star.npc;
import star.npc_database;
import star.world_parameters;
import star.world_template;
import star.net_compatibility;
import star.net_element;
import star.networked_animator;
import star.actor_movement_controller;
import star.damage;
import star.stat_set;
import star.status_controller;
import star.status_controller_lua_bindings;
import star.status_effect_database;
import star.status_types;
import star.consumable_item;
import star.light_source;
import star.lua_game_converters;
import star.entity;
import star.net_packets;
import star.rpc_promise;
import star.message_types;
import star.data_stream_devices;
import star.byte_array;
import star.data_stream_extra;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

bool check_status_catalog_result(auto const& result, std::string_view operation,
                                 std::source_location at = std::source_location::current()) {
    return result ||
           GameTest::check(false, Star::format("{}: {}", operation, result.error().what()), at);
}

void with_status_catalog_root(GameTest& fixture,
                              std::initializer_list<std::pair<String, String>> definitions,
                              auto&& body) {
    auto directory = File::temporary_directory(fixture.root().random());
    if (!check_status_catalog_result(directory, "create status effect fixture directory"))
        return;
    auto cleanup = make_scope_exit([&] {
        check_status_catalog_result(File::remove_all(*directory),
                                    "remove status effect fixture directory");
    });
    auto settings = isolation_settings(fixture.root_settings(), *directory, "status-catalog");
    if (!check_status_catalog_result(settings, "isolate status effect assets"))
        return;
    auto overlay = File::relative_to(*directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    if (!check_status_catalog_result(File::create_directory(File::relative_to(overlay, "effects")),
                                     "create effect directory") ||
        !check_status_catalog_result(write_test_assets(overlay,
                                                       {
                                                           {"preload.config", "[]"},
                                                           {"_metadata",
                                                            R"({"name":"StatusCatalogFixture"})"},
                                                       }),
                                     "write minimal asset source") ||
        !check_status_catalog_result(write_test_assets(overlay, definitions),
                                     "write status effect definitions"))
        return;
    auto root = Root::create(std::move(*settings));
    if (!check_status_catalog_result(root, "create isolated status effect Root"))
        return;
    body(**root, overlay);
}

void check_status_catalog_error(GameTest& fixture, StarException const& error,
                                String const& overlay, std::string_view path,
                                std::string_view reason) {
    auto const& summary = *error.diagnostic_summary();
    fixture.check(summary.asset == path && summary.assetProvider.contains(overlay.utf8()) &&
                      summary.assetProvider.contains("StatusCatalogFixture"),
                  error.what());
    fixture.check(error.what().contains(reason),
                  Star::format("Expected {} in diagnostic: {}", reason, error.what()));
}

const GameTestRegistration STATUS_CATALOG_INVALID(
    "StatusEffectDatabaseTest", "RejectsMalformedAssetsInFieldOrderWithSourceContext",
    [](GameTest& fixture) {
        with_status_catalog_root(fixture, {}, [&](Root& root, String const& overlay) {
            struct InvalidEffect {
                String content;
                std::string_view reason;
            };
            for (auto const& [content, reason] : std::initializer_list<InvalidEffect>{
                     {"{\"name\":", "Cannot parse json file"},
                     {R"({"blockingStat":false,"defaultDuration":"bad"})",
                      R"(No such key in Json::get("name"))"},
                     {R"({"name":"bad","blockingStat":false,"defaultDuration":"bad"})",
                      "Cannot convert from bool to string"},
                     {R"({"name":"bad","defaultDuration":"bad","scripts":null})",
                      "Improper conversion to double from string"},
                     {R"({"name":"bad","scripts":null,"scriptDelta":false})",
                      "Improper conversion to JsonArray from null"},
                     {R"({"name":"bad","scripts":["good.lua",7],"scriptDelta":false})",
                      "Cannot convert from int to string"},
                     {R"({"name":"bad","animationConfig":false,"label":[]})",
                      "Cannot convert from bool to string"},
                 }) {
                if (!check_status_catalog_result(write_test_assets(overlay,
                                                                   {{"effects/"
                                                                     "invalid.statuseffect",
                                                                     content}}),
                                                 "write malformed effect") ||
                    !check_status_catalog_result(root.reload(),
                                                 "reload isolated status effect assets"))
                    return;
                auto catalog = root.content().get<StatusEffectDatabase>();
                if (fixture.check(!catalog,
                                  Star::format("Reject malformed status effect: {}", content)))
                    check_status_catalog_error(fixture, catalog.error(), overlay,
                                               "/effects/invalid.statuseffect", reason);
            }
        });
    });

const GameTestRegistration STATUS_CATALOG_DUPLICATE(
    "StatusEffectDatabaseTest", "RejectsDuplicateNamesWithSourceContext", [](GameTest& fixture) {
        with_status_catalog_root(fixture,
                                 {
                                     {"effects/first.statuseffect",
                                      R"({"name":"duplicate-catalog-probe"})"},
                                     {"effects/second.statuseffect",
                                      R"({"name":"duplicate-catalog-probe"})"},
                                 },
                                 [&](Root& root, String const& overlay) {
                                     auto catalog = root.content().get<StatusEffectDatabase>();
                                     if (!fixture.check(!catalog, "duplicate status effects fail "
                                                                  "the entire catalog"))
                                         return;
                                     auto const& error = catalog.error();
                                     auto const& path = error.diagnostic_summary()->asset;
                                     fixture.check(path == "/effects/first.statuseffect" ||
                                                       path == "/effects/second.statuseffect",
                                                   error.what());
                                     check_status_catalog_error(fixture, error, overlay, path,
                                                                "Duplicate stat effect named "
                                                                "'duplicate-catalog-probe'");
                                     fixture.check(error.diagnostic_summary()->operation ==
                                                       "Loading status effect",
                                                   error.what());
                                 });
    });

const GameTestRegistration STATUS_CATALOG_DELTA(
    "StatusEffectDatabaseTest", "ValidatesScriptDeltaBeforeNarrowing", [](GameTest& fixture) {
        constexpr auto MAXIMUM = std::numeric_limits<unsigned>::max();
        with_status_catalog_root(
            fixture,
            {
                {"effects/omitted.statuseffect", R"({"name":"omitted"})"},
                {"effects/zero.statuseffect", R"({"name":"zero","scriptDelta":0})"},
                {"effects/max.statuseffect",
                 String(Star::format(R"({{"name":"max","scriptDelta":{}}})", MAXIMUM))},
            },
            [&](Root& root, String const& overlay) {
                auto catalog = root.content().get<StatusEffectDatabase>();
                if (!check_status_catalog_result(catalog, "load valid script deltas"))
                    return;
                for (auto const& [name, expectedDelta] :
                     {std::pair{String("omitted"), 1u}, std::pair{String("zero"), 0u},
                      std::pair{String("max"), MAXIMUM}}) {
                    auto effect = (*catalog)->unique_effect_config(name);
                    if (check_status_catalog_result(effect, "look up valid script delta"))
                        fixture.check(effect->get().scriptDelta == expectedDelta,
                                      Star::format("Expected scriptDelta {} for {}", expectedDelta,
                                                   name));
                }

                constexpr auto OVERFLOW = static_cast<std::uint64_t>(MAXIMUM) + 1;
                for (auto const& delta : {std::string("-1"), Star::format("{}", OVERFLOW)}) {
                    auto content = String(
                        Star::format(R"({{"name":"invalid-delta","scriptDelta":{}}})", delta));
                    if (!check_status_catalog_result(write_test_assets(overlay,
                                                                       {{"effects/"
                                                                         "range.statuseffect",
                                                                         content}}),
                                                     "write invalid script delta"))
                        return;
                    auto invalid = root.reload();
                    if (fixture.check(!invalid, Star::format("Reject scriptDelta {}", delta)))
                        check_status_catalog_error(fixture, invalid.error(), overlay,
                                                   "/effects/range.statuseffect", "scriptDelta");
                }
            });
    });

const GameTestRegistration STATUS_CATALOG_EXPORT(
    "StatusEffectDatabaseTest", "PreservesDefaultsPathOrderAndLuaExport", [](GameTest& fixture) {
        with_status_catalog_root(
            fixture,
            {
                {"effects/defaults.statuseffect", R"({"name":"defaults"})"},
                {"effects/relative.statuseffect", R"({
        "name":"relative","blockingStat":"ward","effectConfig":{"power":2},"defaultDuration":2.5,
        "scripts":["logic.lua","/shared/logic.lua","logic.lua","other.lua"],"scriptDelta":0,
        "animationConfig":"art/effect.animation","label":"Relative","description":"Metadata","icon":"art/icon.png"
      })"},
                {"effects/absolute.statuseffect", R"({
        "name":"absolute","effectConfig":null,"animationConfig":"/shared/effect.animation","icon":"/shared/icon.png"
      })"},
            },
            [&](Root& root, String const&) {
                auto catalog = root.content().get<StatusEffectDatabase>();
                if (!check_status_catalog_result(catalog, "load effect definitions"))
                    return;
                auto defaults = (*catalog)->unique_effect_config("defaults");
                auto relative = (*catalog)->unique_effect_config("relative");
                auto absolute = (*catalog)->unique_effect_config("absolute");
                if (!check_status_catalog_result(defaults, "look up default definition") ||
                    !check_status_catalog_result(relative, "look up relative definition") ||
                    !check_status_catalog_result(absolute, "look up absolute definition"))
                    return;
                auto const& defaultConfig = defaults->get();
                fixture.check(!defaultConfig.blockingStat &&
                                  defaultConfig.effectConfig == Json(JsonObject{}) &&
                                  defaultConfig.defaultDuration == 0.0f &&
                                  defaultConfig.scripts.empty() &&
                                  defaultConfig.scriptDelta == 1u &&
                                  !defaultConfig.animationConfig && defaultConfig.label.empty() &&
                                  defaultConfig.description.empty() && !defaultConfig.icon,
                              "omitted fields get their native defaults");
                auto const& relativeConfig = relative->get();
                fixture.check(relativeConfig.scripts ==
                                  StringList{"/effects/logic.lua", "/shared/logic.lua",
                                             "/effects/logic.lua", "/effects/other.lua"},
                              "resolve scripts in order, retaining duplicates and absolute paths");
                fixture.check(relativeConfig.animationConfig ==
                                      String("/effects/art/effect.animation") &&
                                  relativeConfig.icon == String("/effects/art/icon.png"),
                              "resolve relative animation and icon paths");
                auto const& absoluteConfig = absolute->get();
                auto const exportedAbsolute = Json(absoluteConfig.to_json());
                fixture.check(absoluteConfig.effectConfig.is_null() &&
                                  exportedAbsolute.get("effectConfig") == Json{} &&
                                  absoluteConfig.animationConfig ==
                                      String("/shared/effect.animation") &&
                                  absoluteConfig.icon == String("/shared/icon.png"),
                              "keep explicit config null and absolute metadata paths");
                auto borrowed = (*catalog)->find_unique_effect("relative");
                fixture.check(borrowed &&
                                  std::addressof(borrowed->get()) == std::addressof(relativeConfig),
                              "strict and optional hits borrow the same definition");

                auto lua = isolation_lua(root);
                if (!check_status_catalog_result(lua, "create Lua root with native callbacks"))
                    return;
                auto context = (*lua)->create_context(StringList{});
                if (!check_status_catalog_result(context, "create effectConfig Lua context"))
                    return;
                check_status_catalog_result(context->eval<void>(R"LUA(
      local defaults = root.effectConfig("defaults")
      assert(defaults.name == "defaults" and defaults.defaultDuration == 0 and defaults.scriptDelta == 1)
      assert(defaults.blockingStat == nil and defaults.animationConfig == nil and defaults.icon == nil)
      assert(defaults.label == "" and defaults.description == "")
      assert(type(defaults.effectConfig) == "table" and next(defaults.effectConfig) == nil)
      assert(type(defaults.scripts) == "table" and next(defaults.scripts) == nil)

      local relative = root.effectConfig("relative")
      assert(relative.name == "relative" and relative.blockingStat == "ward" and relative.effectConfig.power == 2)
      assert(relative.defaultDuration == 2.5 and relative.scriptDelta == 0)
      assert(relative.animationConfig == "/effects/art/effect.animation" and relative.icon == "/effects/art/icon.png")
      assert(relative.label == "Relative" and relative.description == "Metadata")
      assert(#relative.scripts == 4 and relative.scripts[1] == "/effects/logic.lua"
        and relative.scripts[2] == "/shared/logic.lua" and relative.scripts[3] == "/effects/logic.lua"
        and relative.scripts[4] == "/effects/other.lua")

      local absolute = root.effectConfig("absolute")
      assert(absolute.effectConfig == nil)
      assert(absolute.animationConfig == "/shared/effect.animation" and absolute.icon == "/shared/icon.png")
    )LUA"),
                                            "exercise normalized root.effectConfig from Lua");
                auto missing = context->eval<Json>(R"(root.effectConfig("missing-catalog-probe"))");
                if (fixture.check(!missing, "root.effectConfig is strict for unknown names"))
                    fixture.check(missing.error().what().contains(
                                      "No such unique stat effect 'missing-catalog-probe'"),
                                  missing.error().what());
            });
    });

const GameTestRegistration STATUS_CATALOG_MISSING(
    "StatusEffectDatabaseTest", "MissingLookupsKeepControllerWarningAndErrorPolicy",
    [](GameTest& fixture) {
        with_status_catalog_root(fixture, {}, [&](Root& root, String const&) {
            class MissingEffectLogSink final : public LogSink {
            public:
                std::expected<void, StarException> log(std::string_view message,
                                                       LogLevel level) override {
                    if (message == "Unique status effect 'missing-catalog-probe' not found in "
                                   "status effect database") {
                        if (level == LogLevel::Warn)
                            ++warnings;
                        else
                            ++wrongLevel;
                    }
                    return {};
                }

                std::atomic<unsigned> warnings = 0;
                std::atomic<unsigned> wrongLevel = 0;
            };
            auto sink = std::make_shared<MissingEffectLogSink>();
            sink->set_level(LogLevel::Debug);
            root.logger().add_sink(sink);
            auto catalog = root.content().get<StatusEffectDatabase>();
            if (!check_status_catalog_result(catalog, "load empty status effect catalog"))
                return;
            UniqueStatusEffect const missing = "missing-catalog-probe";
            auto strict = (*catalog)->unique_effect_config(missing);
            if (!fixture.check(!strict, "strict lookup rejects unknown effects"))
                return;
            fixture.check(strict.error().is<StatusEffectDatabaseException>() &&
                              strict.error().what().contains(
                                  "No such unique stat effect 'missing-catalog-probe'"),
                          strict.error().what());
            fixture.check(!(*catalog)->find_unique_effect(missing) && sink->warnings == 0 &&
                              sink->wrongLevel == 0,
                          "optional lookup silently returns empty");

            auto status =
                StatusController::create(root,
                                         JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                    {"appliesEnvironmentStatusEffects", false},
                                                    {"appliesWeatherStatusEffects", false}});
            if (!check_status_catalog_result(status, "create status controller"))
                return;
            check_status_catalog_result((*status)->add_persistent_effect("equipment", missing),
                                        "ignore missing persistent effect");
            auto equipment = (*status)->persistent_effects_json("equipment");
            fixture.check(sink->warnings == 1 && sink->wrongLevel == 0 && equipment &&
                              equipment->empty() &&
                              !(*status)->unique_status_effect_active(missing),
                          "missing persistent effect warns once and is not installed");

            auto ephemeral = (*status)->add_ephemeral_effect({missing, {}}, 751);
            ASSERT_FALSE(ephemeral);
            EXPECT_TRUE(ephemeral.error().is<StatusEffectDatabaseException>());
            EXPECT_EQ(ephemeral.error().diagnostic_summary()->reason,
                      strict.error().diagnostic_summary()->reason);
            EXPECT_TRUE(
                ephemeral.error().what().contains("#751: statusEffect \"missing-catalog-probe\""));
            auto trace = ephemeral.error().diagnostic_summary()->triggers;
            ASSERT_TRUE(trace);
            ASSERT_FALSE(trace->frames.empty());
            EXPECT_EQ(trace->frames.back().operation, "statusEffect");
            EXPECT_EQ(trace->frames.back().detail, missing.utf8());
            EXPECT_EQ(trace->frames.back().id, 751);
            fixture.check(sink->warnings == 1 && sink->wrongLevel == 0 &&
                              !(*status)->unique_status_effect_active(missing),
                          "missing ephemeral effect adds neither a warning nor an active effect");
        });
    });

const GameTestRegistration STATUS_LUA_CODEC(
    "StatusControllerTest", "LuaBatchDecodingAndLegacyPersistentExportOrder",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_status_catalog_result(directory, "create status Lua fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_status_catalog_result(File::remove_all(*directory),
                                        "remove status Lua fixture directory");
        });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "status-lua-codec");
        if (!check_status_catalog_result(settings, "isolate status Lua fixture assets"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        StringList names{"status-lua-g", "status-lua-d", "status-lua-e", "status-lua-a",
                         "status-lua-f", "status-lua-b", "status-lua-c"};
        for (auto const& name : names) {
            auto path = File::relative_to(overlay, name + ".statuseffect");
            auto content = String(Star::format(R"({{"name":"{}","defaultDuration":5}})", name));
            if (!check_status_catalog_result(File::write_file(content, path),
                                             "write status Lua effect definition"))
                return;
        }
        auto root = Root::create(std::move(*settings));
        if (!check_status_catalog_result(root, "create isolated status Lua Root"))
            return;
        auto players = (*root)->content().get<PlayerFactory>();
        auto objects = (*root)->content().get<ObjectDatabase>();
        if (!check_status_catalog_result(players, "load player factory") ||
            !check_status_catalog_result(objects, "load object database"))
            return;
        auto player = (*players)->create();
        auto object = (*objects)->create_object("stoneteleporter");
        if (!check_status_catalog_result(player, "create player") ||
            !check_status_catalog_result(object, "create nonactor object"))
            return;
        auto& status = (*player)->status_controller();
        auto engine = LuaEngine::create();
        if (!check_status_catalog_result(engine, "create Lua engine"))
            return;
        auto context = (*engine)->create_context();
        auto callbacks = lua_bindings::make_status_controller_callbacks(status);
        if (!check_status_catalog_result(context, "create status Lua context") ||
            !check_status_catalog_result(callbacks, "make status Lua callbacks") ||
            !check_status_catalog_result(context->set_callbacks("status", *callbacks),
                                         "install status callbacks") ||
            !check_status_catalog_result(context->set("actor",
                                                      std::static_pointer_cast<Entity>(*player)),
                                         "install actor userdata") ||
            !check_status_catalog_result(context->set("nonactor",
                                                      std::static_pointer_cast<Entity>(*object)),
                                         "install nonactor userdata") ||
            !check_status_catalog_result(context->set("names", names), "install effect names"))
            return;

        StringMap<bool> legacyKeys;
        auto checkExport = [&](JsonArray expected) {
            // Model the old Lua getter: snapshot the hash map before traversing keys.
            auto snapshot = legacyKeys;
            for (auto const& name : snapshot.key_view())
                expected.emplace_back(name);
            auto callbackExport =
                context->eval<JsonArray>("return status.getPersistentEffects('codec')");
            auto actorExport =
                context->eval<JsonArray>("return actor:getPersistentEffects('codec')");
            auto disk = status.disk_store();
            if (!check_status_catalog_result(callbackExport,
                                             "export category through status callbacks") ||
                !check_status_catalog_result(actorExport,
                                             "export category through entity userdata") ||
                !check_status_catalog_result(disk, "store status categories"))
                return;
            auto diskExport =
                disk->get("persistentEffectCategories").and_then([](Json const& categories) {
                    return categories.get<JsonArray>("codec");
                });
            fixture.check(callbackExport == expected && actorExport == expected &&
                              diskExport == expected,
                          "status callbacks, entity userdata and disk preserve modifier order and "
                          "the legacy key snapshot order");
        };

        if (!check_status_catalog_result(context->eval<void>(R"LUA(
    assert(type(status.getPersistentEffects("missing")) == "table" and #status.getPersistentEffects("missing") == 0)
    assert(type(actor:getPersistentEffects("missing")) == "table" and #actor:getPersistentEffects("missing") == 0)
    assert(nonactor:getPersistentEffects("missing") == nil)
    status.addPersistentEffect("codec", {stat = "powerMultiplier", amount = 2})
    local effects = {names[1], {stat = "protection", amount = 3}}
    for i = 2, #names - 1 do effects[#effects + 1] = names[i] end
    effects[#effects + 1] = names[1]
    status.addPersistentEffects("codec", effects)
    assert(not pcall(status.addPersistentEffects, "codec", {{stat = "protection", amount = 123}, 99}))
    assert(not pcall(status.setPersistentEffects, "codec", {{stat = "powerMultiplier", amount = 123}, 99}))
    assert(not pcall(status.addEphemeralEffects, {names[#names], {effect = names[#names], duration = {}}}))
    assert(not status.uniqueStatusEffectActive(names[#names]))
    status.addEphemeralEffect(names[#names], 2)
    assert(status.uniqueStatusEffectActive(names[#names]))
  )LUA"),
                                         "apply single and mixed effects and reject malformed "
                                         "batches"))
            return;
        for (std::size_t i = 0; i + 1 < names.size(); ++i)
            legacyKeys.try_emplace(names[i], false);
        checkExport({JsonObject{{"stat", "powerMultiplier"}, {"amount", 2}},
                     JsonObject{{"stat", "protection"}, {"amount", 3}}});

        if (!check_status_catalog_result(context->eval<void>(R"LUA(
    status.clearPersistentEffects("codec")
    assert(#actor:getPersistentEffects("codec") == 0)
    status.setPersistentEffects("codec", {names[5], names[3], {stat = "protection", baseMultiplier = 2}})
    status.addPersistentEffect("codec", names[1])
  )LUA"),
                                         "clear and repopulate persistent category"))
            return;
        legacyKeys = StringMap<bool>{};
        for (std::size_t index : {4u, 2u, 0u})
            legacyKeys.try_emplace(names[index], false);
        checkExport({JsonObject{{"stat", "protection"}, {"baseMultiplier", 2}}});

        auto wide = context->eval<void>(R"LUA(
    local entries = {}
    for i = 1, 257 do
      for n = 1, 8 do
        entries[#entries + 1] = {stat = "wide" .. i, amount = n}
      end
    end
    status.setPersistentEffects("wide", entries)
    assert(status.stat("wide257") == 36)
    status.addPersistentEffect("wide", {stat = "wide257", amount = 4})
    assert(status.stat("wide257") == 40)
    entries[1].amount = -5
    status.setPersistentEffects("wide", entries)
    assert(status.stat("wide1") == 30 and status.stat("wide257") == 36)
    assert(status.getPersistentEffects("wide")[1].amount == -5)
    status.clearPersistentEffects("wide")
    assert(status.stat("wide1") == 0 and status.stat("wide257") == 0)
  )LUA");
        ASSERT_TRUE(wide) << wide.error().what();
    });

const GameTestRegistration
    STATUS_RESOURCE_TIMERS("StatusControllerTest",
                           "ResourceCooldownSurvivesCompactionAndRateChanges", [](GameTest&) {
                               StatSet stats;
                               ASSERT_TRUE(stats.add_stat("rate", -1.0f));
                               ASSERT_TRUE(stats.add_resource("unused"));
                               ASSERT_TRUE(stats.add_resource("charge", 10.0f, 2.0f));
                               ASSERT_TRUE(stats.add_resource("cooldown", {}, String("rate")));
                               stats.advance_resources(5.0f);
                               EXPECT_EQ(stats.resource_value("charge"), 10.0f);
                               ASSERT_TRUE(stats.set_resource_locked("cooldown", true));
                               EXPECT_EQ(stats.give_resource_value("cooldown", 4.0f), 4.0f);
                               // A rounded-away step does not mean the timer has finished.
                               stats.advance_resources(0x1p-30f);
                               stats.advance_resources(0.5f);
                               EXPECT_EQ(stats.resource_value("cooldown"), 3.5f);
                               ASSERT_TRUE(stats.remove_resource("unused"));
                               ASSERT_TRUE(stats.add_resource("unused", 3.0f));
                               EXPECT_EQ(stats.resource_value("cooldown"), 3.5f);
                               EXPECT_EQ(stats.resource_locked("cooldown"), true);
                               EXPECT_EQ(stats.resource_value("unused"), 0.0f);
                               stats.advance_resources(4.0f);
                               EXPECT_EQ(stats.resource_value("cooldown"), 0.0f);

                               ASSERT_TRUE(stats.set_stat_base_value("rate", 0.5f));
                               stats.advance_resources(2.0f);
                               EXPECT_EQ(stats.resource_value("cooldown"), 1.0f);
                               ASSERT_TRUE(stats.set_stat_base_value("rate", 0.0f));
                               stats.advance_resources(1.0f);
                               EXPECT_EQ(stats.consume_resource_value("charge", 3.0f), true);
                               stats.advance_resources(2.0f);
                               EXPECT_EQ(stats.resource_value("charge"), 10.0f);
                               stats.advance_resources(-1.0f);
                               EXPECT_EQ(stats.resource_value("charge"), 8.0f);
                               EXPECT_EQ(stats.resource_value("cooldown"), 1.0f);
                           });

const GameTestRegistration STATUS_LIFECYCLE(
    "StatusControllerTest", "ReentrantLuaRemovalPreservesInstanceIdentity", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "status-lifecycle");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_test_assets(
            overlay,
            {{"sample-a.statuseffect", R"({"name":"sample-a","defaultDuration":5})"},
             {"sample-b.statuseffect", R"({"name":"sample-b","defaultDuration":5})"},
             {"sample-ward.statuseffect", R"({"name":"sample-ward","blockingStat":"ward"})"},
             {"release-a.statuseffect", R"({"name":"release-a","scripts":["release.lua"]})"},
             {"release-b.statuseffect", R"({"name":"release-b","scripts":["release.lua"]})"},
             {"release.lua", R"LUA(
      function init()
        message.setHandler("retireEarlier", function()
          if status.statusProperty("earlier") == effect.name() then
            status.setStatusProperty("afterCountdown", effect.duration())
            effect.modifyDuration(-effect.duration())
          end
        end)
      end
      function update()
        if not status.statusProperty("observeCountdown") then return end
        local earlier = status.statusProperty("earlier")
        if not earlier then
          status.setStatusProperty("earlier", effect.name())
          status.setStatusProperty("beforeCountdown", effect.duration())
        elseif earlier ~= effect.name() then
          world.sendEntityMessage(entity.id(), "retireEarlier")
        end
      end
      function onExpire()
        status.clearPersistentEffects("temporary-immunity")
        if status.statusProperty("rescuePeer") then
          local peer = effect.name() == "release-a" and "release-b" or "release-a"
          status.setStatusProperty("rescued", peer)
          status.addEphemeralEffect(peer, 3)
        end
      end
    )LUA"},
             {"sample-retry.statuseffect",
              R"({"name":"sample-retry","animationConfig":"/sample-retry.animation"})"},
             {"sample-retry.animation", R"({"version":"malformed"})"},
             {"fallback.statuseffect",
              R"({"name":"reply-fallback","defaultDuration":5,"scripts":["fallback.lua"]})"},
             {"fallback.lua", R"LUA(
      function init()
        local function fallback()
          status.setStatusProperty("fallbackVisits", status.statusProperty("fallbackVisits", 0) + 1)
          return "fallback"
        end
        message.setHandler("handledNil", fallback)
        message.setHandler("onlyFallback", fallback)
      end
    )LUA"},
             {"probe-a.statuseffect",
              R"({"name":"probe-a","defaultDuration":5,"scripts":["probe.lua"],"animationConfig":"probe.animation"})"},
             {"probe-b.statuseffect",
              R"({"name":"probe-b","defaultDuration":5,"scripts":["probe.lua"],"animationConfig":"probe.animation"})"},
             {"probe.animation", R"({"lights":{"lamp":{}}})"},
             {"probe.lua", R"LUA(
      local function bump(key)
        local n = status.statusProperty(key, 0) + 1
        status.setStatusProperty(key, n)
        return n
      end
      function init()
        self.serial = bump("inits")
        effect.addStatModifierGroup({{stat="probePower", amount=1}})
        effect.setToolUsageSuppressed(self.serial <= 2)
        message.setHandler("broadcast", function()
          if bump("broadcastVisits") == 1 then return nil end
          return "second"
        end)
        message.setHandler("observe", function()
          status.setStatusProperty("source", effect.sourceEntity())
          status.setStatusProperty("duration", effect.duration())
        end)
        message.setHandler("mark", function()
          effect.expire()
          assert(status.uniqueStatusEffectActive(effect.name()))
        end)
        message.setHandler("remove", function()
          status.removeEphemeralEffect(effect.name())
          animator.setLightActive("lamp", false)
          status.setStatusProperty("removedInMessage", effect.name())
        end)
      end
      function update()
        bump("updates")
        if self.serial > 2 then return end
        local name = effect.name()
        status.setStatusProperty("winner", name)
        status.removeEphemeralEffect(name == "probe-a" and "probe-b" or "probe-a")
        status.removeEphemeralEffect(name)
        -- onExpire installed a new namesake. These callbacks still address
        -- the outgoing instance, not its new animator, metadata or stat groups.
        assert(status.uniqueStatusEffectActive(name) and effect.sourceEntity() == 11)
        effect.setDuration(123)
        effect.addStatModifierGroup({{stat="probePower", amount=100}})
        animator.setLightActive("lamp", false)
        status.setStatusProperty("returned", true)
      end
      function onExpire()
        local name = effect.name()
        assert(not status.uniqueStatusEffectActive(name))
        status.removeEphemeralEffect(name)
        bump("expirations")
        if self.serial <= 2 and name == status.statusProperty("winner") then
          status.addEphemeralEffect(name, 8, 77)
        end
      end
      function uninit()
        bump("uninits")
      end
    )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto npcs = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(npcs) << npcs.error().what();
        auto variant = (*npcs)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject{});
        ASSERT_TRUE(variant) << variant.error().what();
        auto npc = (*npcs)->create_npc(std::move(*variant));
        ASSERT_TRUE(npc) << npc.error().what();
        (*npc)->set_position(Vec2F(100, 100));
        ASSERT_TRUE((*world)->add_entity(*npc));
        auto installed = (*npc)->eval_script(R"(
    status.addEphemeralEffect("reply-fallback")
    message.setHandler("handledNil", function() return nil end)
  )");
        if (!fixture.check(bool(installed), "install NPC and status handlers"))
            return;
        auto handled = (*world)->send_entity_message((*npc)->entity_id(), "handledNil");
        auto fallback = (*world)->send_entity_message((*npc)->entity_id(), "onlyFallback");
        if (!fixture.check(handled && fallback, "dispatch both local NPC messages"))
            return;
        auto first = handled->result();
        auto second = fallback->result();
        if (!fixture.check(first && *first && (**first).is_null() && second && *second &&
                               **second == Json("fallback") &&
                               (*npc)->status_controller().status_property("fallbackVisits") ==
                                   Json(1),
                           "handled nil stops dispatch; only an unhandled message visits the "
                           "status script"))
            return;
        Json config = JsonObject{{"stats", JsonObject{{"probePower", JsonObject{}}}},
                                 {"minimumLiquidStatusEffectPercentage", 1},
                                 {"appliesEnvironmentStatusEffects", false},
                                 {"appliesWeatherStatusEffects", false},
                                 {"environmentStatusEffectUpdateTimer", 100}};
        auto created = StatusController::create(**root, config);
        ASSERT_TRUE(created) << created.error().what();
        auto& status = **created;
        ASSERT_TRUE(status.init(**npc, (*npc)->movement_controller()));
        auto stop = make_scope_exit([&] { EXPECT_TRUE(status.uninit()); });
        ASSERT_TRUE(status.add_ephemeral_effects({{"probe-a", {}}, {"probe-b", {}}}, 11));
        ASSERT_TRUE(status.tool_usage_suppressed());
        auto broadcast = status.receive_message("broadcast", true);
        if (!fixture
                 .check(broadcast && *broadcast && std::holds_alternative<Json>(**broadcast) &&
                            std::get<Json>(**broadcast).is_null() &&
                            status.status_property("broadcastVisits") == Json(2),
                        "both effects run, but the first handled reply wins even when it is null"))
            return;
        ASSERT_TRUE(status.tick_master(1.0f));
        EXPECT_EQ(status.status_property("updates"), Json(1));
        EXPECT_EQ(status.status_property("returned"), Json(true));
        EXPECT_EQ(status.status_property("inits"), Json(3));
        EXPECT_EQ(status.status_property("expirations"), Json(2));
        EXPECT_EQ(status.status_property("uninits"), Json(2));
        EXPECT_EQ(status.stat("probePower"), 1.0f);
        EXPECT_FALSE(status.tool_usage_suppressed());
        auto name = status.status_property("winner").as<String>();
        ASSERT_TRUE(name) << name.error().what();
        auto summary = status.active_unique_status_effect_summary();
        ASSERT_EQ(summary.size(), 1u);
        EXPECT_EQ(summary.front().first, *name);
        EXPECT_EQ(summary.front().second, 1.0f);
        ASSERT_TRUE(status.add_ephemeral_effect({*name, 8},
                                                88));  // Equal duration must not steal the source.
        ASSERT_TRUE(status.receive_message("observe", true));
        EXPECT_EQ(status.status_property("duration"), Json(8));
        EXPECT_EQ(status.status_property("source"), Json(77));
        ASSERT_TRUE(status.tick_master(2.0f));
        ASSERT_TRUE(status.add_ephemeral_effect({*name, {}}, 90));  // Default 5 < remaining 6.
        ASSERT_TRUE(status.receive_message("observe", true));
        EXPECT_EQ(status.status_property("source"), Json(77));
        EXPECT_EQ(status.status_property("duration"), Json(6));
        ASSERT_TRUE(
            status.add_ephemeral_effect({*name, 7},
                                        91));  // Extends duration but not the historical peak.
        ASSERT_TRUE(status.receive_message("observe", true));
        EXPECT_EQ(status.status_property("source"), Json(91));
        DataStreamBuffer wire;
        ASSERT_TRUE(status.net_store(wire));
        ASSERT_TRUE(wire.seek(0));
        auto receiver = StatusController::create(**root, config);
        ASSERT_TRUE(receiver) << receiver.error().what();
        ASSERT_TRUE((*receiver)->init(**npc, (*npc)->movement_controller()));
        auto stopReceiver = make_scope_exit([&] { EXPECT_TRUE((*receiver)->uninit()); });
        ASSERT_TRUE((*receiver)->net_load(wire, {}));
        auto replicated = (*receiver)->active_unique_status_effect_summary();
        ASSERT_EQ(replicated.size(), 1u);
        EXPECT_EQ(replicated.front().second, 7.0f / 8.0f);
        List<LightSource> lightSources;
        if (!fixture.check(bool((*receiver)->append_light_sources(lightSources)),
                           "collect replicated effect lights"))
            return;
        fixture.check(lightSources.size() == 1, "replica emits only the surviving effect's light");

        ASSERT_TRUE(status.receive_message("mark", true));
        EXPECT_TRUE(status.unique_status_effect_active(
            *name));  // effect.expire schedules, it does not remove.
        ASSERT_TRUE(status.tick_master(0.5f));
        EXPECT_FALSE(status.unique_status_effect_active(*name));
        EXPECT_EQ(status.status_property("expirations"), Json(3));
        EXPECT_EQ(status.status_property("uninits"), Json(3));
        ASSERT_TRUE(status.add_ephemeral_effect({*name, {}}, {}));
        ASSERT_TRUE(status.receive_message("remove", true));
        EXPECT_EQ(status.status_property("removedInMessage"), Json(*name));
        EXPECT_EQ(status.status_property("expirations"), Json(4));
        EXPECT_EQ(status.status_property("uninits"), Json(4));
        EXPECT_EQ(status.stat("probePower"), 0.0f);
        EXPECT_TRUE(status.active_unique_status_effect_summary().empty());

        if (!fixture.check(bool(status.add_ephemeral_effect({*name, 0.0f})),
                           "add a zero-duration effect"))
            return;
        auto zero = status.active_unique_status_effect_summary();
        fixture
            .check(zero.size() == 1 && zero.front().first == *name && zero.front().second == 0.0f &&
                       status.unique_status_effect_active(*name) &&
                       status.status_property("expirations") == Json(4),
                   "a zero-duration effect remains named with zero progress until its expire tick");
        if (!fixture.check(bool(status.tick_master(0.5f)), "tick zero-duration effect"))
            return;
        fixture.check(!status.unique_status_effect_active(*name) &&
                          status.status_property("expirations") == Json(5),
                      "zero duration still expires through the normal callback on the next tick");

        ASSERT_TRUE(status.add_ephemeral_effect({"sample-a", 1.0f}));
        ASSERT_TRUE(status.tick_master(0.5f));
        EXPECT_TRUE(status.unique_status_effect_active("sample-a"));
        ASSERT_TRUE(status.tick_master(0.5f));
        EXPECT_FALSE(status.unique_status_effect_active("sample-a"));

        // Replacing ten float steps with one absolute deadline loses the
        // positive remainder. Renewing a peer must not reset this clock.
        ASSERT_TRUE(status.add_ephemeral_effects({{"sample-a", 0.1f}, {"sample-b", 0.1f}}));
        for (int i = 0; i < 10; ++i) {
            if (i == 5) {
                ASSERT_TRUE(status.add_ephemeral_effect({"sample-b", 0.25f}));
            }
            ASSERT_TRUE(status.tick_master(0.01f));
        }
        ASSERT_TRUE(status.unique_status_effect_active("sample-a"));
        auto named = NetCompatibilityRules(OPEN_PROTOCOL_VERSION).with_status_effect_names(true);
        DataStreamBuffer countdowns;
        countdowns.set_stream_compatibility_version(named);
        ASSERT_TRUE(status.net_store(countdowns, named));
        ASSERT_TRUE(countdowns.seek(0));
        ASSERT_TRUE((*receiver)->net_load(countdowns, named));
        auto clocks = (*receiver)->active_unique_status_effect_summary();
        auto extended = std::ranges::find_if(clocks, [](auto const& entry) {
            return entry.first == "sample-b";
        });
        ASSERT_NE(extended, clocks.end());
        ASSERT_TRUE(extended->second);
        EXPECT_FLOAT_EQ(*extended->second, 0.8f);
        ASSERT_EQ(status.remove_ephemeral_effect("sample-b"), true);
        auto stored = status.disk_store();
        ASSERT_TRUE(stored);
        constexpr float REMAINDER = [] {
            float remaining = 0.1f;
            for (int i = 0; i < 10; ++i)
                remaining -= 0.01f;
            return remaining;
        }();
        EXPECT_EQ(stored->query("ephemeralEffects[0].duration"), Json(REMAINDER));
        ASSERT_TRUE(status.tick_master(REMAINDER));
        EXPECT_FALSE(status.unique_status_effect_active("sample-a"));

        // Promotion keeps the same identity but leaves only the blocking
        // stat able to retire it.
        ASSERT_TRUE(status.add_ephemeral_effect({"sample-ward", 2.0f}));
        ASSERT_TRUE(status.tick_master(1.0f));
        auto halfway = status.active_unique_status_effect_summary();
        ASSERT_EQ(halfway.size(), 1u);
        EXPECT_EQ(halfway.front().second, 0.5f);
        ASSERT_TRUE(status.add_persistent_effect("promoted", String("sample-ward")));
        ASSERT_TRUE(status.tick_master(2.0f));
        ASSERT_TRUE(status.tick_master(2.0f));
        EXPECT_TRUE(status.unique_status_effect_active("sample-ward"));
        ASSERT_TRUE(
            status.add_persistent_effect("block", StatModifier{StatValueModifier{"ward", 1.0f}}));
        ASSERT_TRUE(status.tick_master(0.0f));
        EXPECT_FALSE(status.unique_status_effect_active("sample-ward"));
        ASSERT_TRUE(status.clear_persistent_effects("promoted"));
        ASSERT_TRUE(status.clear_persistent_effects("block"));

        // Whichever effect goes first removes immunity from onExpire. The
        // second must keep the time it already lost in the update pass.
        ASSERT_TRUE(status.add_ephemeral_effects({{"release-a", 4.0f}, {"release-b", 4.0f}}));
        ASSERT_TRUE(
            status.add_persistent_effect("temporary-immunity",
                                         StatModifier{StatValueModifier{"statusImmunity", 1.0f}}));
        ASSERT_TRUE(status.tick_master(1.0f));
        auto survivor = status.active_unique_status_effect_summary();
        ASSERT_EQ(survivor.size(), 1u);
        EXPECT_EQ(survivor.front().second, 0.75f);
        ASSERT_TRUE(status.tick_master(3.0f));
        EXPECT_TRUE(status.active_unique_status_effect_summary().empty());

        // Both timers cross zero together. The first expiry renews the
        // second, which must not be removed by a precomputed victim list.
        status.set_status_property("rescuePeer", true);
        ASSERT_TRUE(status.add_ephemeral_effects({{"release-a", 1.0f}, {"release-b", 1.0f}}));
        ASSERT_TRUE(status.tick_master(0.5f));
        ASSERT_TRUE(status.tick_master(0.5f));
        auto rescued = status.active_unique_status_effect_summary();
        ASSERT_EQ(rescued.size(), 1u);
        EXPECT_EQ(Json(rescued.front().first), status.status_property("rescued"));
        EXPECT_EQ(rescued.front().second, 1.0f);
        status.set_status_property("rescuePeer", {});
        ASSERT_TRUE(status.tick_master(3.0f));
        EXPECT_TRUE(status.active_unique_status_effect_summary().empty());

        auto consumableConfig =
            JsonObject{{"itemName", "status-block-test"},
                       {"rarity", "common"},
                       {"inventoryIcon", JsonArray{}},
                       {"blockingEffects", JsonArray{"absent-blocker", "reply-fallback"}},
                       {"effects", JsonArray{Json(JsonArray{"probe-a"})}},
                       {"emote", ""},
                       {"emitters", JsonArray{}}};
        auto unowned = ConsumableItem::create(**root, consumableConfig, "/",
                                              JsonObject{{"blockingEffects", JsonArray{}}});
        if (!fixture.check(bool(unowned), "create consumable without blocking effects"))
            return;
        fixture.check(!(*unowned)->fire_triggered(),
                      "an empty blocking set must not hide the missing owner error");
        auto consumable = ConsumableItem::create(**root, consumableConfig, "/", JsonObject{});
        if (!fixture.check(consumable && (*consumable)->init(**npc, ToolHand::Primary),
                           "equip a consumable on the fixture NPC"))
            return;
        auto unequip = make_scope_exit(
            [&] { fixture.check(bool((*consumable)->uninit()), "unequip the consumable"); });
        auto& npcStatus = (*npc)->status_controller();
        fixture.check(npcStatus.unique_status_effect_active("reply-fallback"),
                      "fixture holds a blocking effect");
        fixture.check((*consumable)->fire_triggered() &&
                          !npcStatus.unique_status_effect_active("probe-a"),
                      "the consumable does not apply its effect while a blocker is active");
        auto unblocked = npcStatus.remove_ephemeral_effect("reply-fallback");
        if (!fixture.check(unblocked && *unblocked, "remove the only matching blocker"))
            return;
        fixture.check((*consumable)->fire_triggered() &&
                          npcStatus.unique_status_effect_active("probe-a"),
                      "the same consumable applies its effect when no blocker matches");
        auto cleared = npcStatus.remove_ephemeral_effect("probe-a");
        fixture.check(cleared && *cleared, "remove the effect applied by the consumable");

        // Use the actual owner so a local message from the later update
        // synchronously shortens an already counted-down effect.
        ASSERT_TRUE(npcStatus.add_ephemeral_effects({{"release-a", 4.0f}, {"release-b", 4.0f}}));
        ASSERT_TRUE(npcStatus.tick_master(0.5f));
        npcStatus.set_status_property("observeCountdown", true);
        ASSERT_TRUE(npcStatus.tick_master(0.5f));
        EXPECT_EQ(npcStatus.status_property("beforeCountdown"), Json(3.5f));
        EXPECT_EQ(npcStatus.status_property("afterCountdown"), Json(3.0f));
        auto earlier = npcStatus.status_property("earlier").as<String>();
        ASSERT_TRUE(earlier);
        EXPECT_FALSE(npcStatus.unique_status_effect_active(*earlier));
        String later = *earlier == "release-a" ? "release-b" : "release-a";
        EXPECT_EQ(npcStatus.remove_ephemeral_effect(later), true);

        auto sampled =
            StatusController::create(**root, JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                        {"appliesEnvironmentStatusEffects", true},
                                                        {"appliesWeatherStatusEffects", false},
                                                        {"environmentStatusEffectUpdateTimer", 0}});
        if (!fixture.check(sampled && (*sampled)->init(**npc, (*npc)->movement_controller()),
                           "attach sampled status controller"))
            return;
        auto& controller = **sampled;
        auto stopSample = make_scope_exit(
            [&] { fixture.check(bool(controller.uninit()), "detach sampled status controller"); });
        auto sampleNames = [&](StringList names) -> std::expected<void, StarException> {
            auto parameters = std::make_shared<FloatingDungeonWorldParameters>();
            parameters->environmentStatusEffects = std::move(names);
            auto changed = (*world)->world_template()->set_world_parameters(std::move(parameters));
            if (!changed)
                return changed;
            return controller.tick_master(0.0f);
        };
        if (!fixture.check(bool(sampleNames({"sample-a", "sample-b"})) &&
                               controller.unique_status_effect_active("sample-b"),
                           "environment installs both names"))
            return;
        if (!fixture.check(bool(sampleNames({"sample-a", "sample-a"})) &&
                               !controller.unique_status_effect_active("sample-b"),
                           "duplicate names cannot mask removal of a different effect"))
            return;
        if (!fixture.check(bool(controller.add_ephemeral_effect({"sample-b", 10})),
                           "install independent temporary effect"))
            return;
        controller.set_applies_environment_status_effects(false);
        if (!fixture.check(controller.tick_master(0.0f) &&
                               !controller.unique_status_effect_active("sample-a") &&
                               controller.unique_status_effect_active("sample-b"),
                           "disabled environment only withdraws its own category"))
            return;
        controller.set_applies_environment_status_effects(true);
        if (!fixture.check(controller.tick_master(0.0f) &&
                               controller.unique_status_effect_active("sample-a"),
                           "restore environment"))
            return;
        if (!fixture.check(controller.add_persistent_effect("immunity",
                                                            StatModifier{
                                                                StatValueModifier{"statusImmunity",
                                                                                  1.0f}}) &&
                               controller.tick_master(0.0f) &&
                               !controller.unique_status_effect_active("sample-a"),
                           "immunity withdraws sampled category"))
            return;
        if (!fixture.check(bool(controller.clear_persistent_effects("immunity")),
                           "release immunity"))
            return;
        // Missing visuals are optional, but a failed diagnostic still aborts
        // publication and must leave the same environment sample retryable.
        class RejectWarning final : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (level == LogLevel::Warn && message.contains("Skipping status animation"))
                    return std::unexpected(StarException("status warning unavailable"));
                return {};
            }
        };
        auto failed = [&] {
            auto sink = std::make_shared<RejectWarning>();
            sink->set_level(LogLevel::Warn);
            (*root)->logger().add_sink(sink);
            auto remove = make_scope_exit([&] { (*root)->logger().remove_sink(sink); });
            return sampleNames({"sample-retry"});
        }();
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().what().contains("status warning unavailable"));
        EXPECT_FALSE(controller.unique_status_effect_active("sample-retry"));
        if (!fixture.check(File::write_file(String("{}"),
                                            File::relative_to(overlay, "sample-retry.animation")) &&
                               (*root)->hot_reload(),
                           "repair animation for identical next sample"))
            return;
        fixture.check(controller.tick_master(0.0f) &&
                          controller.unique_status_effect_active("sample-retry"),
                      "unchanged requested category retries failed application");
    });

const GameTestRegistration STATUS_TRIGGER_HISTORY(
    "StatusControllerTest", "RecoveredEffectFailuresKeepTheApplyingDamageSource",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "status-trace");
        ASSERT_TRUE(settings) << settings.error().what();
        ASSERT_TRUE(write_test_assets(File::relative_to(*directory, "assets"),
                                      {{"history.statuseffect",
                                        R"({"name":"trace-burn","scripts":["history.lua"]})"},
                                       {"history.lua", R"LUA(
                local function probe(phase)
                  if status.statusProperty("faultAt") == phase then
                    error("effect-history-fault:" .. phase, 0)
                  end
                end
                function init()
                  probe("init")
                  message.setHandler("observeHistory", function() probe("message") end)
                  message.setHandler("changeTimer", function()
                    effect.setDuration(math.huge)
                    local capped = effect.duration()
                    effect.modifyDuration(0/0)
                    assert(effect.duration() == capped and capped > 0 and capped < math.huge)
                    effect.setDuration(2)
                    effect.modifyDuration(math.huge)
                    assert(effect.duration() == capped)
                    effect.modifyDuration(-math.huge)
                    status.setStatusProperty("expires", effect.duration())
                  end)
                end
                function update() probe("update") end
                function onExpire() probe("expiry") end
                function uninit() probe("shutdown") end
              )LUA"},
                                       {"apply.lua", R"LUA(
                function applyDamageRequest(request)
                  status.addEphemeralEffect("trace-burn", request.damage, request.sourceEntityId)
                  return {}
                end
              )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        class EffectLog final : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message.contains("effect-history-fault:"))
                    failure.assign(message);
                if (message.contains("Status effect duration:"))
                    durationLog.append(message);
                return {};
            }
            std::string failure;
            std::string durationLog;
        };
        auto sink = std::make_shared<EffectLog>();
        sink->set_level(LogLevel::Warn);
        (*root)->logger().add_sink(sink);
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto npcs = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(npcs) << npcs.error().what();
        auto variant = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(variant) << variant.error().what();
        auto npc = (*npcs)->create_npc(std::move(*variant));
        ASSERT_TRUE(npc) << npc.error().what();
        (*npc)->set_position(Vec2F(100, 100));
        ASSERT_TRUE((*world)->add_entity(*npc, 750));
        Json config = JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                 {"appliesEnvironmentStatusEffects", false},
                                 {"appliesWeatherStatusEffects", false},
                                 {"primaryScriptSources", JsonArray{"/apply.lua"}}};
        auto created = StatusController::create(**root, config);
        ASSERT_TRUE(created) << created.error().what();
        auto& status = **created;
        auto stop = make_scope_exit([&] { EXPECT_TRUE(status.uninit()); });
        auto expectFault = [&](std::string_view phase, std::string_view source) {
            auto message = std::exchange(sink->failure, {});
            EXPECT_TRUE(message.contains(std::format("effect-history-fault:{}", phase))) << message;
            EXPECT_TRUE(message.contains("Entity: npc #750 (Master)")) << message;
            EXPECT_TRUE(message.contains(R"(statusEffect "trace-burn")")) << message;
            EXPECT_TRUE(message.contains(source)) << message;
        };

        // Installed before the script host exists: retain the ID, not the init caller.
        ASSERT_TRUE(status.add_ephemeral_effect({"trace-burn", 1}, 751));
        status.set_status_property("faultAt", "init");
        ASSERT_TRUE(status.init(**npc, (*npc)->movement_controller()));
        expectFault("init", "#751: statusEffect");
        ASSERT_TRUE(status.clear_ephemeral_effects());

        DamageRequest hit;
        hit.damage = 2;
        hit.sourceEntityId = 752;
        hit.damageSourceKind = "initial-hit";
        status.set_status_property("faultAt", "message");
        ASSERT_TRUE(status.apply_damage_request(hit));
        hit.damage = 3;
        hit.sourceEntityId = 753;
        hit.damageSourceKind = "accepted-extension";
        ASSERT_TRUE(status.apply_self_damage_request(hit));
        hit.sourceEntityId = 754;
        hit.damageSourceKind = "equal-duration";
        ASSERT_TRUE(status.apply_damage_request(hit));
        ASSERT_TRUE(status.receive_message("observeHistory", true));
        EXPECT_TRUE(sink->failure.contains("selfDamage")) << sink->failure;
        EXPECT_TRUE(sink->failure.contains("accepted-extension")) << sink->failure;
        EXPECT_FALSE(sink->failure.contains("initial-hit") ||
                     sink->failure.contains("equal-duration"));
        expectFault("message", "#753: statusEffect");
        ASSERT_TRUE(status.clear_ephemeral_effects());

        status.set_status_property("faultAt", "update");
        ASSERT_TRUE(status.apply_damage_request(hit));
        ASSERT_TRUE(status.tick_master(0.25f));
        EXPECT_TRUE(sink->failure.contains("equal-duration")) << sink->failure;
        EXPECT_FALSE(sink->failure.contains("selfDamage"));
        expectFault("update", "#754: statusEffect");
        ASSERT_TRUE(status.clear_ephemeral_effects());

        status.set_status_property("faultAt", "expiry");
        ASSERT_TRUE(status.add_ephemeral_effect({"trace-burn", 0}, 755));
        ASSERT_TRUE(status.tick_master(0.25f));
        expectFault("expiry", "#755: statusEffect");
        EXPECT_FALSE(status.unique_status_effect_active("trace-burn"));

        status.set_status_property("faultAt", Json());
        hit.damageSourceKind = "timer-origin";
        hit.sourceEntityId = 756;
        ASSERT_TRUE(status.apply_damage_request(hit));
        ASSERT_TRUE(status.receive_message("changeTimer", true));
        EXPECT_EQ(status.status_property("expires"), Json(0));
        EXPECT_TRUE(status.unique_status_effect_active("trace-burn"));
        ASSERT_TRUE(status.tick_master(0.25f));
        EXPECT_FALSE(status.unique_status_effect_active("trace-burn"));
        for (auto field : {"effect.setDuration", "effect.modifyDuration", "Ignored NaN",
                           "duration=inf", "sourceEntityId=756", "timer-origin", "Entity: npc #750",
                           "/history.statuseffect", "Asset provider:"})
            EXPECT_TRUE(sink->durationLog.contains(field)) << field << ": " << sink->durationLog;

        status.set_status_property("faultAt", "shutdown");
        ASSERT_TRUE(status.add_ephemeral_effect({"trace-burn", 1}));
        ASSERT_TRUE(status.uninit());
        stop.release();
        expectFault("shutdown", R"(npc #750 "villager": statusEffect)");
    });

const GameTestRegistration STATUS_GENERATION(
    "StatusControllerTest", "ExistingDefaultDurationSurvivesAssetReload", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "status-generation");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetSources = {overlay};
        ASSERT_TRUE(write_test_assets(overlay, {{"preload.config", "[]"},
                                                {"probe.statuseffect",
                                                 R"({"name":"probe","defaultDuration":5})"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto status =
            StatusController::create(**root, JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                        {"appliesEnvironmentStatusEffects", false},
                                                        {"appliesWeatherStatusEffects", false}});
        ASSERT_TRUE(status) << status.error().what();
        ASSERT_TRUE((*status)->add_ephemeral_effect({"probe", 1}));
        ASSERT_TRUE(write_test_assets(overlay, {{"probe.statuseffect",
                                                 R"({"name":"probe","defaultDuration":9})"}}));
        ASSERT_TRUE((*root)->reload());
        ASSERT_TRUE((*status)->add_ephemeral_effect({"probe", {}}));
        auto old = (*status)->disk_store();
        ASSERT_TRUE(old) << old.error().what();
        EXPECT_EQ(old->query("ephemeralEffects[0].duration"), Json(5));
        ASSERT_EQ((*status)->remove_ephemeral_effect("probe"), true);
        ASSERT_TRUE((*status)->add_ephemeral_effect({"probe", {}}));
        auto current = (*status)->disk_store();
        ASSERT_TRUE(current) << current.error().what();
        EXPECT_EQ(current->query("ephemeralEffects[0].duration"), Json(9));
        ASSERT_TRUE((*status)->add_persistent_effect("equipment", UniqueStatusEffect("probe")));
        ASSERT_TRUE((*status)->add_ephemeral_effect({"probe", 100}));
        EXPECT_EQ((*status)->remove_ephemeral_effect("probe"), false);
    });

const GameTestRegistration STATUS_DURATION_LIMITS(
    "StatusControllerTest", "AbnormalDurationsStayEphemeralAcrossSaveAndReplication",
    [](GameTest& fixture) {
        with_status_catalog_root(fixture,
                                 {{"limit.statuseffect",
                                   R"({"name":"lease","defaultDuration":1e30})"}},
                                 [](Root& root, String const&) {
                                     class DurationLog final : public LogSink {
                                     public:
                                         std::expected<void, StarException>
                                         log(std::string_view text, LogLevel level) override {
                                             if (level == LogLevel::Warn &&
                                                 text.contains("Status effect duration:"))
                                                 messages.emplace_back(text);
                                             return {};
                                         }
                                         std::vector<std::string> messages;
                                     };
                                     auto sink = std::make_shared<DurationLog>();
                                     sink->set_level(LogLevel::Warn);
                                     root.logger().add_sink(sink);
                                     Json config =
                                         JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                    {"appliesEnvironmentStatusEffects", false},
                                                    {"appliesWeatherStatusEffects", false}};
                                     auto sender = StatusController::create(root, config);
                                     auto receiver = StatusController::create(root, config);
                                     ASSERT_TRUE(sender && receiver);
                                     auto& status = **sender;
                                     NetElementVersion clock;
                                     status.init_net_version(std::cref(clock));
                                     clock.increment();
                                     constexpr auto QUIET_NAN =
                                         std::numeric_limits<float>::quiet_NaN();
                                     constexpr auto INF = std::numeric_limits<float>::infinity();
                                     constexpr auto BOUNDARY = 0x1p63f * 0.01f;
                                     ASSERT_TRUE(
                                         status.add_ephemeral_effect({"lease", QUIET_NAN}, 31));
                                     EXPECT_FALSE(status.unique_status_effect_active("lease"));
                                     ASSERT_TRUE(status.add_ephemeral_effect({"lease", {}}, 32));
                                     auto saved = status.disk_store();
                                     ASSERT_TRUE(saved);
                                     auto entries = saved->get<JsonArray>("ephemeralEffects");
                                     ASSERT_TRUE(entries && entries->size() == 1);
                                     auto duration = entries->front().get<float>("duration");
                                     ASSERT_TRUE(duration && *duration > 0 && *duration < BOUNDARY);
                                     ASSERT_TRUE(status.disk_load(*saved));
                                     EXPECT_EQ(status.remove_ephemeral_effect("lease"), true);
                                     ASSERT_TRUE(status.disk_load(
                                         JsonObject{{"statusProperties", JsonObject{}},
                                                    {"ephemeralEffects",
                                                     JsonArray{JsonObject{{"effect", "lease"},
                                                                          {"duration", INF}}}}}));
                                     ASSERT_FALSE(sink->messages.empty());
                                     EXPECT_TRUE(sink->messages.back().contains("diskLoad"))
                                         << sink->messages.back();
                                     auto rules = NetCompatibilityRules(OPEN_PROTOCOL_VERSION)
                                                      .with_status_effect_names(true);
                                     auto exchange = [&](std::optional<std::uint64_t> since,
                                                         float progress) {
                                         DataStreamBuffer packet;
                                         packet.set_stream_compatibility_version(rules);
                                         if (since)
                                             ASSERT_EQ(status.write_net_delta(packet, *since,
                                                                              rules),
                                                       true);
                                         else
                                             ASSERT_TRUE(status.net_store(packet, rules));
                                         ASSERT_TRUE(packet.seek(0));
                                         if (since)
                                             ASSERT_TRUE(
                                                 (*receiver)->read_net_delta(packet, 0, rules));
                                         else
                                             ASSERT_TRUE((*receiver)->net_load(packet, rules));
                                         EXPECT_EQ(packet.at_end(), true);
                                         auto summary =
                                             (*receiver)->active_unique_status_effect_summary();
                                         ASSERT_EQ(summary.size(), 1u);
                                         EXPECT_EQ(summary.front().first, "lease");
                                         ASSERT_TRUE(summary.front().second);
                                         EXPECT_FLOAT_EQ(*summary.front().second, progress);
                                     };
                                     exchange({}, 1.0f);
                                     auto replace = clock.increment();
                                     ASSERT_EQ(status.remove_ephemeral_effect("lease"), true);
                                     ASSERT_TRUE(status.add_ephemeral_effect({"lease", -INF}, 33));
                                     exchange(replace, 0.0f);
                                     auto renew = clock.increment();
                                     ASSERT_TRUE(status.add_ephemeral_effect({"lease", 4}, 34));
                                     ASSERT_TRUE(
                                         status.add_ephemeral_effect({"lease", QUIET_NAN}, 35));
                                     auto unchanged = status.disk_store();
                                     ASSERT_TRUE(unchanged);
                                     EXPECT_EQ(unchanged->query("ephemeralEffects[0].duration"),
                                               Json(4));
                                     auto before = sink->messages.size();
                                     for (int i = 0; i != 3; ++i)
                                         ASSERT_TRUE(
                                             status.add_ephemeral_effect({"lease", BOUNDARY}, 36));
                                     ASSERT_EQ(sink->messages.size(), before + 1);
                                     auto records = root.logger().recent_faults(1);
                                     ASSERT_EQ(records.size(), 1u);
                                     EXPECT_EQ(records.front().count, 3u);
                                     auto const& warning = sink->messages.back();
                                     for (auto field :
                                          {"refreshEphemeralEffect", "maxDuration=4",
                                           "sourceEntityId=36", "/limit.statuseffect",
                                           "StatusCatalogFixture", "#36: statusEffect"})
                                         EXPECT_TRUE(warning.contains(field))
                                             << field << ": " << warning;
                                     exchange(renew, 1.0f);
                                     auto add = clock.increment();
                                     ASSERT_EQ(status.remove_ephemeral_effect("lease"), true);
                                     ASSERT_TRUE(status.add_ephemeral_effect({"lease", INF}, 37));
                                     exchange(add, 1.0f);
                                     exchange({}, 1.0f);
                                     ASSERT_TRUE(
                                         status.add_persistent_effect("equipment",
                                                                      UniqueStatusEffect("lease")));
                                     ASSERT_TRUE(status.add_ephemeral_effect({"lease", INF}));
                                     EXPECT_EQ(status.remove_ephemeral_effect("lease"), false);
                                 });
    });

const GameTestRegistration STATUS_ANIMATOR_WIRE(
    "StatusControllerTest", "ForwardsAnimatorBackFlagsByRecipientVersion", [](GameTest& fixture) {
        with_status_catalog_root(
            fixture,
            {
                {"effects/primary.animation", "{}"},
                {"effects/added.animation", "{}"},
                {"effects/default.animation", "{}"},
                {"effects/added.statuseffect",
                 R"({"name":"added","animationConfig":"added.animation","includeBack":true})"},
                {"effects/default.statuseffect",
                 R"({"name":"default","animationConfig":"default.animation"})"},
            },
            [&](Root& root, String const&) {
                Json config = JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                         {"appliesEnvironmentStatusEffects", false},
                                         {"appliesWeatherStatusEffects", false},
                                         {"primaryAnimationConfig", "/effects/primary.animation"},
                                         {"primaryAnimationIncludeBack", true}};
                // Match the complete length-prefixed child, not just a round trip between
                // two controllers which could agree on the wrong field order or padding.
                auto reference = NetworkedAnimator::create(root, JsonObject{});
                ASSERT_TRUE(reference) << reference.error().what();
                auto checkRecord = [&](DataStreamBuffer const& packet, NetCompatibilityRules rules,
                                       String const& path, bool includeBack) {
                    DataStreamBuffer child;
                    child.set_stream_compatibility_version(rules);
                    ASSERT_TRUE(child.write(std::optional<String>(path)));
                    if (rules.version() >= 19)
                        ASSERT_TRUE(child.write(includeBack));
                    ASSERT_TRUE((*reference)->net_store(child, rules));
                    DataStreamBuffer framed;
                    ASSERT_TRUE(framed.write(child.data()));
                    EXPECT_FALSE(std::ranges::search(packet.span(), framed.span()).empty())
                        << path.utf8() << " protocol " << rules.version();
                };

                for (auto incoming : {NetCompatibilityRules(18u).with_status_effect_names(true),
                                      NetCompatibilityRules(19u)}) {
                    NetElementVersion clock;
                    auto sender = StatusController::create(root, config);
                    auto relay = StatusController::create(root, config);
                    ASSERT_TRUE(sender && relay);
                    (*sender)->init_net_version(std::cref(clock));
                    (*relay)->init_net_version(std::cref(clock));
                    clock.increment();
                    DataStreamBuffer full;
                    full.set_stream_compatibility_version(incoming);
                    ASSERT_TRUE((*sender)->net_store(full, incoming));
                    checkRecord(full, incoming, "/effects/primary.animation", true);
                    ASSERT_TRUE(full.seek(0));
                    ASSERT_TRUE((*relay)->net_load(full, incoming));
                    ASSERT_EQ(full.at_end(), true);

                    auto since = clock.increment();
                    ASSERT_TRUE((*sender)->add_ephemeral_effect({"added", 5.0f}));
                    ASSERT_TRUE((*sender)->add_ephemeral_effect({"default", 5.0f}));
                    DataStreamBuffer delta;
                    delta.set_stream_compatibility_version(incoming);
                    ASSERT_EQ((*sender)->write_net_delta(delta, since, incoming), true);
                    checkRecord(delta, incoming, "/effects/added.animation", true);
                    checkRecord(delta, incoming, "/effects/default.animation", false);
                    ASSERT_TRUE(delta.seek(0));
                    ASSERT_TRUE((*relay)->read_net_delta(delta, 0.0f, incoming));
                    ASSERT_EQ(delta.at_end(), true);

                    bool receivedBack = incoming.version() >= 19;
                    for (auto outgoing : {NetCompatibilityRules(LEGACY_VERSION),
                                          NetCompatibilityRules(18u), NetCompatibilityRules(21u)}) {
                        DataStreamBuffer forwarded;
                        forwarded.set_stream_compatibility_version(outgoing);
                        ASSERT_TRUE((*relay)->net_store(forwarded, outgoing));
                        checkRecord(forwarded, outgoing, "/effects/primary.animation",
                                    receivedBack);
                        checkRecord(forwarded, outgoing, "/effects/added.animation", receivedBack);
                        checkRecord(forwarded, outgoing, "/effects/default.animation", false);
                        forwarded.clear();
                        ASSERT_EQ((*relay)->write_net_delta(forwarded, since, outgoing), true);
                        checkRecord(forwarded, outgoing, "/effects/added.animation", receivedBack);
                        checkRecord(forwarded, outgoing, "/effects/default.animation", false);
                    }
                }
            });
    });

const GameTestRegistration STATUS_METADATA_WIRE(
    "StatusControllerTest", "ReplicatesNamesOnlyForNegotiatedPeers", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "status-wire");
        if (!fixture.check(bool(settings), "configure isolated status wire root"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetSources = {overlay};
        if (!fixture
                 .check(bool(write_test_assets(overlay,
                                               {{"preload.config", "[]"},
                                                {"first.statuseffect",
                                                 R"({"name":"wire-first","defaultDuration":4})"},
                                                {"second.statuseffect",
                                                 R"({"name":"wire-added","defaultDuration":6})"}})),
                        "install two independently named status effects"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), "load status wire root"))
            return;
        Json config = JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                 {"appliesEnvironmentStatusEffects", false},
                                 {"appliesWeatherStatusEffects", false}};
        auto const existing = NetCompatibilityRules(OPEN_PROTOCOL_VERSION);
        auto const negotiated = existing.with_status_effect_names(true);
        fixture.check(negotiated != existing && negotiated.version() == existing.version(),
                      "same-version transport rules distinguish recipients which negotiated names");
        auto const previous = NetCompatibilityRules(18u);
        auto const previousNegotiated = previous.with_status_effect_names(true);
        for (auto rules : {negotiated, existing, previousNegotiated, previous,
                           NetCompatibilityRules(LEGACY_VERSION).with_status_effect_names(true)}) {
            bool named = rules == negotiated || rules == previousNegotiated;
            NetElementVersion clock;
            auto sender = StatusController::create(**root, config);
            auto receiver = StatusController::create(**root, config);
            if (!fixture.check(sender && receiver, "create sender and receiver status controllers"))
                return;
            (*sender)->init_net_version(std::cref(clock));
            (*receiver)->init_net_version(std::cref(clock));
            clock.increment();
            if (!fixture.check(bool((*sender)->add_ephemeral_effect({"wire-first", {}})),
                               "add the initial effect"))
                return;

            auto exchange = [&](std::optional<std::uint64_t> since, std::string_view nameOnWire) {
                DataStreamBuffer packet;
                packet.set_stream_compatibility_version(rules);
                if (since) {
                    auto written = (*sender)->write_net_delta(packet, *since, rules);
                    if (!fixture.check(written && *written,
                                       "serialize an incremental status update"))
                        return false;
                } else if (!fixture.check(bool((*sender)->net_store(packet, rules)),
                                          "serialize a full status update")) {
                    return false;
                }
                auto hasName = !std::ranges::search(packet.span(), nameOnWire).empty();
                fixture.check(hasName == named, "only negotiated records contain the name bytes");
                if (!fixture.check(bool(packet.seek(0)), "rewind status update"))
                    return false;
                auto loaded = since ? (*receiver)->read_net_delta(packet, 0.0f, rules)
                                    : (*receiver)->net_load(packet, rules);
                return fixture.check(loaded && packet.at_end() == true,
                                     "read the entire status update using the receiving rules");
            };

            if (!exchange({}, "wire-first"))
                return;
            auto full = (*receiver)->active_unique_status_effect_summary();
            String firstName = named ? String("wire-first") : String();
            fixture.check(full.size() == 1 && full.front() == std::pair(firstName, 1.0f) &&
                              (*receiver)->unique_status_effect_active("wire-first") == named &&
                              !(*receiver)->unique_status_effect_active(""),
                          "full status replication keeps timing; legacy records have no queryable "
                          "name");

            auto addedVersion = clock.increment();
            if (!fixture.check(bool((*sender)->add_ephemeral_effect({"wire-added", {}})),
                               "add another effect after the full snapshot"))
                return;
            if (!exchange(addedVersion, "wire-added"))
                return;
            auto added = (*receiver)->active_unique_status_effect_summary();
            String addedName = named ? String("wire-added") : String();
            fixture.check(added.size() == 2 &&
                              std::ranges::find(added, std::pair(addedName, 1.0f)) != added.end() &&
                              (*receiver)->any_unique_status_effect_active(
                                  {"unknown", "wire-added"}) == named &&
                              !(*receiver)->any_unique_status_effect_active({"unknown", ""}) &&
                              !(*receiver)->any_unique_status_effect_active({}),
                          "delta-added names take part in set membership without matching unknown "
                          "or empty names");

            auto replacementVersion = clock.increment();
            auto removed = (*sender)->remove_ephemeral_effect("wire-first");
            if (!fixture.check(removed && *removed &&
                                   (*sender)->add_ephemeral_effect({"wire-first", 0.0f}),
                               "remove and replace a namesake before sending a delta"))
                return;
            if (!exchange(replacementVersion, "wire-first"))
                return;
            auto replacement = (*receiver)->active_unique_status_effect_summary();
            fixture.check(replacement.size() == 2 &&
                              std::ranges::find(replacement, std::pair(firstName, 0.0f)) !=
                                  replacement.end() &&
                              std::ranges::find(replacement, std::pair(addedName, 1.0f)) !=
                                  replacement.end() &&
                              (*receiver)->unique_status_effect_active("wire-first") == named,
                          "same-name replacement carries the new record and zero progress without "
                          "removing the other effect");
        }
    });

}  // namespace
