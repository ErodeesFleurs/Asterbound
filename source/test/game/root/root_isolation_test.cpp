import std;
import star.json;
import star.ordered_map;
import star.io_device;
import star.list;
import star.image_processing;
import star.image;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.format;
import star.assets;
import star.root_base;
import star.configuration;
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
import star.tech_database;
import star.collision_block;
import star.game_types;
import star.map;
import star.material_database;
import star.material_types;
import star.rect;
import star.tile_modification;
import star.vector;
import star.world_server;
import star.drawable;
import star.image_metadata_database;
import star.set;
import star.world_geometry;
import star.player_types;
import star.humanoid;
import star.net_compatibility;
import star.net_element;
import star.monster_database;
import star.monster;
import star.actor_movement_controller;
import star.damage;
import star.damage_types;
import star.line;
import star.poly;
import star.stored_functions;
import star.status_types;
import star.lua_game_converters;
import star.entity;
import star.entity_rendering_types;
import star.data_stream_devices;
import star.byte_array;
import star.buffer;
import star.data_stream_extra;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

class RootIsolationErrorSink : public LogSink {
public:
    RootIsolationErrorSink() {
        set_level(LogLevel::Error);
    }
    [[nodiscard]] std::expected<void, StarException> log(std::string_view message,
                                                         LogLevel) override {
        ADD_FAILURE() << "Error was logged: " << message;
        return {};
    }
};

[[nodiscard]] std::expected<void, StarException>
expect_isolation_consumers(Root& root, LuaContext& context, String const& owner,
                           String const& scriptOwner, String const& configurationOwner) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/root-isolation.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    EXPECT_EQ(config->get<String>("owner"), owner);
    auto database = root.content().get<TechDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto tech = (*database)->require_tech("root-isolation");
    if (!tech)
        return std::unexpected(std::move(tech.error()));
    EXPECT_EQ(*tech->get().description, owner);
    auto configuration = root.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto value = (*configuration)->get("rootIsolationOwner");
    if (!value)
        return std::unexpected(std::move(value.error()));
    EXPECT_EQ(value->as<String>(), configurationOwner);
    EXPECT_EQ(context.eval<String>("root.assetJson('/root-isolation.config').owner"), owner);
    EXPECT_EQ(context.eval<String>("root.techConfig('root-isolation').description"), owner);
    EXPECT_EQ(context.eval<String>("root.getConfiguration('rootIsolationOwner')"),
              configurationOwner);
    EXPECT_EQ(context.invoke_path<String>("isolationScriptOwner"), scriptOwner);
    return {};
}

[[nodiscard]] std::expected<bool, StarException> isolation_log_contains(String const& path,
                                                                        String const& text) {
    auto content = File::read_file_string(path);
    if (!content)
        return std::unexpected(std::move(content.error()));
    return content->contains(text);
}

[[nodiscard]] std::expected<String, StarException> isolation_stored_owner(String const& directory) {
    auto content = File::read_file_string(File::relative_to(directory, "root-isolation.config"));
    if (!content)
        return std::unexpected(std::move(content.error()));
    auto json = Json::parse_json(*content);
    if (!json)
        return std::unexpected(std::move(json.error()));
    return json->get<String>("rootIsolationOwner");
}

void expect_isolation_module_error(Json const& result, String const& field,
                                   String const& fragment) {
    auto message = result.get<String>(field);
    ASSERT_TRUE(message) << message.error().what();
    EXPECT_TRUE(message->contains(fragment)) << message->utf8();
}

const GameTestRegistration LUA_MODULES_EXECUTE_ONCE_PER_CONTEXT(
    "RootTest", "LuaModulesExecuteOncePerContext", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "modules");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_test_assets(overlay, {{"p5-top.lua", R"LUA(
      topRuns = (topRuns or 0) + 1
      state = {value = 10}
      function advance() state.value = state.value + 1; return state.value end
    )LUA"},
                                                {"p5-dependency.lua",
                                                 "dependencyRuns = (dependencyRuns or 0) + 1"},
                                                {"p5-entry.lua", R"LUA(
      entryRuns = (entryRuns or 0) + 1
      topResults = select("#", require("/p5-top.lua"))
      dependencyResults = select("#", require("/p5-dependency.lua"))
      require("/p5-dependency.lua")
    )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        (*root)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        StringList scripts{"/p5-top.lua", "/p5-entry.lua", "/p5-top.lua", "/p5-dependency.lua",
                           "/p5-entry.lua"};
        auto first = (*lua)->create_context(scripts);
        ASSERT_TRUE(first) << first.error().what();
        auto second = (*lua)->create_context(scripts);
        ASSERT_TRUE(second) << second.error().what();
        for (auto* context : {&*first, &*second}) {
            auto result = context->eval<Json>(R"LUA(
      assert(unpack == table.unpack and select("#", unpack({1,nil,3},1,3)) == 3)
      assert(math.atan2(1, -1) == math.atan(1, -1) and math.pow(2, 3) == 8)
      assert(math.log10(100) == 2 and math.cosh(0) == 1)
      assert(math.sinh(0) == 0 and math.tanh(0) == 0)
      assert(_SBLOADED["/p5-top.lua"] and _SBLOADED["/p5-entry.lua"])
      savedMarks = _SBLOADED
      _SBLOADED = {}
      return {
        top = topRuns, entry = entryRuns, dependency = dependencyRuns,
        topResults = topResults, dependencyResults = dependencyResults,
        repeatedResults = select("#", require("/p5-top.lua")), value = state.value
      }
    )LUA");
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(*result, Json(JsonObject{{"top", 1},
                                               {"entry", 1},
                                               {"dependency", 1},
                                               {"topResults", 0},
                                               {"dependencyResults", 0},
                                               {"repeatedResults", 0},
                                               {"value", 10}}));
            EXPECT_EQ(context->eval<int>("topRuns"), 1);
        }
        auto reload = first->eval<int>(R"LUA(
          local path = "/p5-entry.lua"
          savedMarks[path] = nil
          assert(savedMarks[path] == nil)
          require(path)
          assert(savedMarks[path] and dependencyRuns == 1)
          savedMarks[path] = false
          assert(savedMarks[path] == nil)
          savedMarks[path] = true
          require(path)
          return entryRuns
        )LUA");
        ASSERT_TRUE(reload) << reload.error().what();
        EXPECT_EQ(*reload, 2);
        EXPECT_EQ(second->eval<int>("entryRuns"), 1);
        EXPECT_EQ(first->invoke_path<int>("advance"), 11);
        EXPECT_EQ(first->invoke_path<int>("advance"), 12);
        EXPECT_EQ(second->eval<int>("state.value"), 10);
        EXPECT_EQ(second->invoke_path<int>("advance"), 11);
        EXPECT_EQ(first->eval<int>("state.value"), 12);
    });

const GameTestRegistration LEGACY_LOOP_MODULES(
    "RootTest", "LuaModulesPreserveLegacyLoopCapturesAcrossCacheHits", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "legacy-loops");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_test_assets(overlay, {{"entry.lua", R"LUA(
          require("/legacy.lua")
          for i = 1, 3 do
            i -= 1
            assert(readers[i]() == i * 10)
          end
        )LUA"},
                                               {"legacy.lua", R"LUA(
          readers = {}
          for key, value in ipairs({0, 10, 20}) do
            local read = function() return key end
            assert(readers[key - 1] == nil)
            readers[key - 1] = read
            key = value
          end
        )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        for (int run = 0; run < 2; ++run) {
            auto context = (*lua)->create_context("/entry.lua");
            ASSERT_TRUE(context) << context.error().what();
            EXPECT_EQ(context->eval<int>("readers[2]()"), 20);
        }
    });

const GameTestRegistration LUA_MODULES_RETRY_FAILURES_AND_CYCLES(
    "RootTest", "LuaModulesRetryFailuresAndCycles", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "module-retries");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_test_assets(overlay, {{"p5-dependency.lua",
                                                 "dependencyRuns = (dependencyRuns or 0) + 1"},
                                                {"p5-failure.lua", R"LUA(
      failureRuns = (failureRuns or 0) + 1
      require("/p5-dependency.lua")
      if not allowSuccess then error("controlled module failure") end
      failureReady = true
    )LUA"},
                                                {"p5-self.lua", R"LUA(
      selfRuns = (selfRuns or 0) + 1
      if not allowSelf then
        _SBLOADED["/p5-self.lua"] = true
        require("/p5-self.lua")
      end
      selfReady = true
    )LUA"},
                                                {"p5-cycle-a.lua", R"LUA(
      cycleARuns = (cycleARuns or 0) + 1
      if not allowCycle then require("/p5-cycle-b.lua") end
      cycleAReady = true
    )LUA"},
                                                {"p5-cycle-b.lua", R"LUA(
      cycleBRuns = (cycleBRuns or 0) + 1
      if not allowCycle then _SBLOADED["/p5-cycle-a.lua"] = nil end
      require("/p5-cycle-a.lua")
      cycleBReady = true
    )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        (*root)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto failures = context->eval<Json>(R"LUA(
    local firstOk, firstError = pcall(require, "/p5-failure.lua")
    local secondOk, secondError = pcall(require, "/p5-failure.lua")
    return {
      firstOk = firstOk, secondOk = secondOk,
      firstError = tostring(firstError), secondError = tostring(secondError),
      attempts = failureRuns, dependencies = dependencyRuns, ready = failureReady == true
    }
  )LUA");
        ASSERT_TRUE(failures) << failures.error().what();
        EXPECT_EQ(failures->get<bool>("firstOk"), false);
        EXPECT_EQ(failures->get<bool>("secondOk"), false);
        expect_isolation_module_error(*failures, "firstError", "controlled module failure");
        expect_isolation_module_error(*failures, "secondError", "controlled module failure");
        EXPECT_EQ(failures->get<std::int64_t>("attempts"), 2);
        EXPECT_EQ(failures->get<std::int64_t>("dependencies"), 1);
        EXPECT_EQ(failures->get<bool>("ready"), false);
        auto retry = context->eval<Json>(R"LUA(
    allowSuccess = true
    local results = select("#", require("/p5-failure.lua"))
    require("/p5-failure.lua")
    return {results = results, attempts = failureRuns, dependencies = dependencyRuns, ready = failureReady}
  )LUA");
        ASSERT_TRUE(retry) << retry.error().what();
        EXPECT_EQ(*retry, Json(JsonObject{{"results", 0},
                                          {"attempts", 3},
                                          {"dependencies", 1},
                                          {"ready", true}}));
        auto cycles = context->eval<Json>(R"LUA(
    local selfOk, selfError = pcall(require, "/p5-self.lua")
    local cycleOk, cycleError = pcall(require, "/p5-cycle-a.lua")
    return {
      selfOk = selfOk, selfError = tostring(selfError),
      cycleOk = cycleOk, cycleError = tostring(cycleError),
      selfAttempts = selfRuns, aAttempts = cycleARuns, bAttempts = cycleBRuns,
      selfReady = selfReady == true, aReady = cycleAReady == true, bReady = cycleBReady == true
    }
  )LUA");
        ASSERT_TRUE(cycles) << cycles.error().what();
        EXPECT_EQ(cycles->get<bool>("selfOk"), false);
        EXPECT_EQ(cycles->get<bool>("cycleOk"), false);
        expect_isolation_module_error(*cycles, "selfError", "/p5-self.lua -> /p5-self.lua");
        expect_isolation_module_error(*cycles, "cycleError",
                                      "/p5-cycle-a.lua -> /p5-cycle-b.lua -> /p5-cycle-a.lua");
        EXPECT_EQ(cycles->get<std::int64_t>("selfAttempts"), 1);
        EXPECT_EQ(cycles->get<std::int64_t>("aAttempts"), 1);
        EXPECT_EQ(cycles->get<std::int64_t>("bAttempts"), 1);
        EXPECT_EQ(cycles->get<bool>("selfReady"), false);
        EXPECT_EQ(cycles->get<bool>("aReady"), false);
        EXPECT_EQ(cycles->get<bool>("bReady"), false);
        auto recovered = context->eval<Json>(R"LUA(
    allowSelf = true
    allowCycle = true
    local selfResults = select("#", require("/p5-self.lua"))
    local aResults = select("#", require("/p5-cycle-a.lua"))
    local bResults = select("#", require("/p5-cycle-b.lua"))
    require("/p5-self.lua")
    require("/p5-cycle-a.lua")
    require("/p5-cycle-b.lua")
    return {
      selfResults = selfResults, aResults = aResults, bResults = bResults,
      selfAttempts = selfRuns, aAttempts = cycleARuns, bAttempts = cycleBRuns,
      selfReady = selfReady, aReady = cycleAReady, bReady = cycleBReady
    }
  )LUA");
        ASSERT_TRUE(recovered) << recovered.error().what();
        EXPECT_EQ(*recovered, Json(JsonObject{{"selfResults", 0},
                                              {"aResults", 0},
                                              {"bResults", 0},
                                              {"selfAttempts", 2},
                                              {"aAttempts", 2},
                                              {"bAttempts", 2},
                                              {"selfReady", true},
                                              {"aReady", true},
                                              {"bReady", true}}));

        // Fresh contexts must still fail, without publishing the same native-origin
        // require error and Debug stack for every attempt.
        class CycleLogSink : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view, LogLevel level) override {
                if (level == LogLevel::Error)
                    ++errors;
                else if (level == LogLevel::Debug)
                    ++details;
                return {};
            }
            unsigned errors = 0;
            unsigned details = 0;
        };
        Logger logger;
        logger.remove_stdout_sink();
        auto sink = std::make_shared<CycleLogSink>();
        sink->set_level(LogLevel::Debug);
        logger.add_sink(sink);
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            auto failure = (*lua)->create_context("/p5-cycle-a.lua");
            ASSERT_FALSE(failure);
            EXPECT_TRUE(failure.error().is<LuaException>());
            EXPECT_EQ(failure.error().diagnostic_summary()->kind,
                      ExceptionSummaryKind::ScriptRuntime);
            ASSERT_TRUE(
                logger.error_exception("Require cycle", ExceptionDiagnostic(failure.error())));
        }
        EXPECT_EQ(sink->errors, 1u);
        EXPECT_EQ(sink->details, 1u);
    });

const GameTestRegistration LUA_MODULES_REJECT_STALE_CONTEXTS(
    "RootTest", "LuaModulesRejectStaleContexts", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "module-revisions");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(
            write_test_assets(overlay,
                              {{"p5-version.lua", "versionRuns = (versionRuns or 0) + 1; "
                                                  "function version() return 1 end"},
                               {"p5-after-reload.lua", "function afterReload() return 1 end"},
                               {"p5-after-restart.lua", "function afterRestart() return 1 end"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        (*root)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto original = (*lua)->create_context("/p5-version.lua");
        ASSERT_TRUE(original) << original.error().what();
        EXPECT_EQ(original->invoke_path<int>("version"), 1);
        ASSERT_TRUE(
            write_test_assets(overlay,
                              {{"p5-version.lua", "versionRuns = (versionRuns or 0) + "
                                                  "1; function version() return 2 end"},
                               {"p5-after-reload.lua", "function afterReload() return 2 end"}}));
        ASSERT_TRUE((*root)->reload());
        auto staleReload = original->eval<Json>(R"LUA(
    local ok, message = pcall(require, "/p5-after-reload.lua")
    return {
      ok = ok, message = tostring(message), version = version(),
      loadedResults = select("#", require("/p5-version.lua")), runs = versionRuns,
      unseenAbsent = afterReload == nil
    }
  )LUA");
        ASSERT_TRUE(staleReload) << staleReload.error().what();
        EXPECT_EQ(staleReload->get<bool>("ok"), false);
        expect_isolation_module_error(*staleReload, "message", "/p5-after-reload.lua");
        EXPECT_EQ(staleReload->get<std::int64_t>("version"), 1);
        EXPECT_EQ(staleReload->get<std::int64_t>("loadedResults"), 0);
        EXPECT_EQ(staleReload->get<std::int64_t>("runs"), 1);
        EXPECT_EQ(staleReload->get<bool>("unseenAbsent"), true);
        auto reloaded =
            (*lua)->create_context(StringList{"/p5-version.lua", "/p5-after-reload.lua"});
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        EXPECT_EQ(reloaded->invoke_path<int>("version"), 2);
        EXPECT_EQ(reloaded->invoke_path<int>("afterReload"), 2);
        auto beforeRestart = (*lua)->create_context("/p5-version.lua");
        ASSERT_TRUE(beforeRestart) << beforeRestart.error().what();
        // The asset has never been fetched. Restart retires the engine but
        // cannot make a disk edit visible in this frozen content generation.
        ASSERT_TRUE(write_test_assets(overlay, {{"p5-after-restart.lua",
                                                 "function afterRestart() return 3 end"}}));
        ASSERT_TRUE((*lua)->restart());
        auto staleRestart = beforeRestart->eval<Json>(R"LUA(
    local ok, message = pcall(require, "/p5-after-restart.lua")
    return {
      ok = ok, message = tostring(message), version = version(),
      loadedResults = select("#", require("/p5-version.lua")), runs = versionRuns,
      unseenAbsent = afterRestart == nil
    }
  )LUA");
        ASSERT_TRUE(staleRestart) << staleRestart.error().what();
        EXPECT_EQ(staleRestart->get<bool>("ok"), false);
        expect_isolation_module_error(*staleRestart, "message", "/p5-after-restart.lua");
        EXPECT_EQ(staleRestart->get<std::int64_t>("version"), 2);
        EXPECT_EQ(staleRestart->get<std::int64_t>("loadedResults"), 0);
        EXPECT_EQ(staleRestart->get<std::int64_t>("runs"), 1);
        EXPECT_EQ(staleRestart->get<bool>("unseenAbsent"), true);
        EXPECT_EQ(original->invoke_path<int>("version"), 1);
        EXPECT_EQ(reloaded->invoke_path<int>("afterReload"), 2);
        auto restarted =
            (*lua)->create_context(StringList{"/p5-version.lua", "/p5-after-restart.lua"});
        ASSERT_TRUE(restarted) << restarted.error().what();
        EXPECT_EQ(restarted->invoke_path<int>("version"), 2);
        EXPECT_EQ(restarted->invoke_path<int>("afterRestart"), 1);
        ASSERT_TRUE((*root)->hot_reload());
        auto refreshed = (*lua)->create_context("/p5-after-restart.lua");
        ASSERT_TRUE(refreshed) << refreshed.error().what();
        EXPECT_EQ(refreshed->invoke_path<int>("afterRestart"), 3);
    });

const GameTestRegistration LUA_MODULES_REJECT_REENTRANT_INVALIDATION(
    "RootTest", "LuaModulesRejectReentrantInvalidation", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "module-reentrancy");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_test_assets(overlay, {{"p5-late.lua", "lateVersion = 1"},
                                                {"p5-reentrant.lua", R"LUA(
      moduleRuns = (moduleRuns or 0) + 1
      if invalidateDuringLoad then test.invalidate() end
      function retainedValue() return moduleRuns end
    )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        (*root)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        for (bool restart : {false, true}) {
            SCOPED_TRACE(restart ? "native restart" : "native hot reload");
            int invalidations = 0;
            LuaCallbacks callbacks;
            ASSERT_TRUE(callbacks.register_callback("invalidate",
                                                    [&]() -> std::expected<void, StarException> {
                                                        ++invalidations;
                                                        return restart ? (*lua)->restart()
                                                                       : (*root)->hot_reload();
                                                    }));
            auto context = (*lua)->create_context(StringList{});
            ASSERT_TRUE(context) << context.error().what();
            ASSERT_TRUE(context->set_callbacks("test", callbacks));
            if (!restart)
                ASSERT_TRUE(write_test_assets(overlay, {{"p5-late.lua", "lateVersion = 2"}}));
            auto interrupted = context->eval<Json>(R"LUA(
      invalidateDuringLoad = true
      local ok, message = pcall(require, "/p5-reentrant.lua")
      local late = pcall(require, "/p5-late.lua")
      return {ok = ok, message = tostring(message), runs = moduleRuns, retained = retainedValue(),
              version = late and lateVersion or -1}
    )LUA");
            ASSERT_TRUE(interrupted) << interrupted.error().what();
            // A published replacement does not interrupt the bound call.
            // Explicit engine retirement still invalidates the loader immediately.
            EXPECT_EQ(interrupted->get<bool>("ok"), !restart);
            EXPECT_EQ(interrupted->get<std::int64_t>("version"), restart ? -1 : 1);
            if (restart)
                expect_isolation_module_error(*interrupted, "message", "/p5-reentrant.lua");
            EXPECT_EQ(interrupted->get<std::int64_t>("runs"), 1);
            EXPECT_EQ(interrupted->get<std::int64_t>("retained"), 1);
            EXPECT_EQ(invalidations, 1);
            auto staleRetry = context->eval<Json>(R"LUA(
      invalidateDuringLoad = false
      local ok, message = pcall(require, "/p5-reentrant.lua")
      return {ok = ok, message = tostring(message), runs = moduleRuns}
    )LUA");
            ASSERT_TRUE(staleRetry) << staleRetry.error().what();
            EXPECT_EQ(staleRetry->get<bool>("ok"), !restart);
            if (restart)
                expect_isolation_module_error(*staleRetry, "message", "/p5-reentrant.lua");
            EXPECT_EQ(staleRetry->get<std::int64_t>("runs"), 1);
            EXPECT_EQ(invalidations, 1);
            auto fresh = (*lua)->create_context("/p5-reentrant.lua");
            ASSERT_TRUE(fresh) << fresh.error().what();
            EXPECT_EQ(fresh->invoke_path<int>("retainedValue"), 1);
            EXPECT_EQ(fresh->eval<int>("require('/p5-late.lua'); return lateVersion"), 2);
            EXPECT_EQ(fresh->eval<int>("select('#', require('/p5-reentrant.lua'))"), 0);
            EXPECT_EQ(fresh->eval<int>("moduleRuns"), 1);
            EXPECT_EQ(context->invoke_path<int>("retainedValue"), 1);
        }
    });

const GameTestRegistration
    SIMULTANEOUS_ROOTS("RootTest", "SimultaneousRoots", [](GameTest& fixture) {
        TestDirectory directoryA(fixture.root().random());
        ASSERT_TRUE(directoryA);
        TestDirectory directoryB(fixture.root().random());
        ASSERT_TRUE(directoryB);
        auto settingsResultA = isolation_settings(fixture.root_settings(), *directoryA, "A");
        ASSERT_TRUE(settingsResultA) << settingsResultA.error().what();
        auto settingsA = std::move(*settingsResultA);
        auto settingsResultB = isolation_settings(fixture.root_settings(), *directoryB, "B");
        ASSERT_TRUE(settingsResultB) << settingsResultB.error().what();
        auto settingsB = std::move(*settingsResultB);
        auto overlayA = File::relative_to(*directoryA, "assets");
        auto overlayB = File::relative_to(*directoryB, "assets");
        auto createdA = Root::create(settingsA);
        ASSERT_TRUE(createdA) << createdA.error().what();
        auto rootA = std::move(*createdA);
        rootA->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto createdB = Root::create(settingsB);
        ASSERT_TRUE(createdB) << createdB.error().what();
        auto rootB = std::move(*createdB);
        rootB->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto logPathA = File::relative_to(*directoryA, "isolation.log");
        auto logPathB = File::relative_to(*directoryB, "isolation.log");
        auto sinkA = FileLogSink::create(logPathA, LogLevel::Info, true);
        ASSERT_TRUE(sinkA) << sinkA.error().what();
        auto sinkB = FileLogSink::create(logPathB, LogLevel::Info, true);
        ASSERT_TRUE(sinkB) << sinkB.error().what();
        rootA->logger().add_sink(*sinkA);
        rootB->logger().add_sink(*sinkB);

        EXPECT_NE(rootA->to_storage_path("root-isolation.config"),
                  rootB->to_storage_path("root-isolation.config"));
        {
            auto createdLuaA = isolation_lua(*rootA, true);
            ASSERT_TRUE(createdLuaA) << createdLuaA.error().what();
            auto luaA = std::move(*createdLuaA);
            auto createdLuaB = isolation_lua(*rootB, true);
            ASSERT_TRUE(createdLuaB) << createdLuaB.error().what();
            auto luaB = std::move(*createdLuaB);
            auto createdContextA = luaA->create_context("/root-isolation.lua");
            ASSERT_TRUE(createdContextA) << createdContextA.error().what();
            auto contextA = std::make_unique<LuaContext>(std::move(*createdContextA));
            auto contextB = luaB->create_context("/root-isolation.lua");
            ASSERT_TRUE(contextB) << contextB.error().what();
            ASSERT_TRUE(expect_isolation_consumers(*rootA, *contextA, "A", "A", "A"));
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B"));

            // Exercise writes through the real Lua root table, not only C++ getters.
            ASSERT_TRUE(contextA->eval("root.setConfiguration('rootIsolationOwner', 'A-written')"));
            ASSERT_TRUE(contextB->eval("root.setConfiguration('rootIsolationOwner', 'B-written')"));
            ASSERT_TRUE(expect_isolation_consumers(*rootA, *contextA, "A", "A", "A-written"));
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-written"));
            ASSERT_TRUE(contextA->eval(
                "sb.logInfo('root-isolation-log-A'); sb.setLogMap('root-isolation', 'A')"));
            ASSERT_TRUE(contextB->eval(
                "sb.logInfo('root-isolation-log-B'); sb.setLogMap('root-isolation', 'B')"));
            EXPECT_EQ(rootA->log_map().get_value("root-isolation"), "A");
            EXPECT_EQ(rootB->log_map().get_value("root-isolation"), "B");
            EXPECT_EQ(rootA->log_map().drain().value("root-isolation"), "A");
            EXPECT_TRUE(rootA->log_map().snapshot().empty());
            EXPECT_EQ(rootB->log_map().get_value("root-isolation"), "B");
            EXPECT_EQ(isolation_log_contains(logPathA, "root-isolation-log-A"), true);
            EXPECT_EQ(isolation_log_contains(logPathA, "root-isolation-log-B"), false);
            EXPECT_EQ(isolation_log_contains(logPathB, "root-isolation-log-B"), true);
            EXPECT_EQ(isolation_log_contains(logPathB, "root-isolation-log-A"), false);

            // A real filesystem failure must leave both live owners usable and must
            // not prevent a subsequent successful Root construction.
            auto failedSettings = settingsA;
            failedSettings.storageDirectory = File::relative_to(*directoryA, "not-a-directory");
            ASSERT_TRUE(File::write_file(String("regular file"), failedSettings.storageDirectory));
            auto failedRoot = Root::create(failedSettings);
            EXPECT_FALSE(failedRoot);
            auto recoveredSettings = settingsA;
            recoveredSettings.storageDirectory =
                File::relative_to(*directoryA, "recovered-storage");
            {
                auto recovered = Root::create(recoveredSettings);
                ASSERT_TRUE(recovered) << recovered.error().what();
                (*recovered)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
                auto recoveredLua = isolation_lua(**recovered);
                ASSERT_TRUE(recoveredLua) << recoveredLua.error().what();
                auto recoveredContext = (*recoveredLua)->create_context("/root-isolation.lua");
                ASSERT_TRUE(recoveredContext) << recoveredContext.error().what();
                ASSERT_TRUE(
                    expect_isolation_consumers(**recovered, *recoveredContext, "A", "A", "A"));
            }
            ASSERT_TRUE(expect_isolation_consumers(*rootA, *contextA, "A", "A", "A-written"));
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-written"));

            auto listenerA = std::make_shared<TrackerListener>();
            auto listenerB = std::make_shared<TrackerListener>();
            auto subscriptionA = rootA->subscribe_reload(listenerA);
            auto subscriptionB = rootB->subscribe_reload(listenerB);
            {
                auto assetsA = rootA->assets();
                ASSERT_TRUE(assetsA) << assetsA.error().what();
                auto assetsB = rootB->assets();
                ASSERT_TRUE(assetsB) << assetsB.error().what();
                auto databaseA = rootA->content().get<TechDatabase>();
                ASSERT_TRUE(databaseA) << databaseA.error().what();
                auto databaseB = rootB->content().get<TechDatabase>();
                ASSERT_TRUE(databaseB) << databaseB.error().what();
                ASSERT_TRUE(write_isolation_assets(overlayA, "A-reloaded"));
                ASSERT_TRUE(write_isolation_assets(overlayB, "B-reloaded"));

                ASSERT_TRUE(rootA->reload());
                EXPECT_TRUE(listenerA->consume());
                EXPECT_FALSE(listenerB->consume());
                EXPECT_FALSE(luaA->script_loaded("/root-isolation.lua"));
                EXPECT_TRUE(luaB->script_loaded("/root-isolation.lua"));
                auto reloadedAssetsA = rootA->assets();
                ASSERT_TRUE(reloadedAssetsA) << reloadedAssetsA.error().what();
                auto reloadedDatabaseA = rootA->content().get<TechDatabase>();
                ASSERT_TRUE(reloadedDatabaseA) << reloadedDatabaseA.error().what();
                auto retainedAssetsB = rootB->assets();
                ASSERT_TRUE(retainedAssetsB) << retainedAssetsB.error().what();
                auto retainedDatabaseB = rootB->content().get<TechDatabase>();
                ASSERT_TRUE(retainedDatabaseB) << retainedDatabaseB.error().what();
                EXPECT_NE(reloadedAssetsA->get(), assetsA->get());
                EXPECT_NE(*reloadedDatabaseA, *databaseA);
                EXPECT_EQ(retainedAssetsB->get(), assetsB->get());
                EXPECT_EQ(*retainedDatabaseB, *databaseB);
                auto retainedTech = (*databaseA)->require_tech("root-isolation");
                ASSERT_TRUE(retainedTech) << retainedTech.error().what();
                EXPECT_EQ(*retainedTech->get().description, "A");
                // Existing closures follow their own owner's reloaded services, while
                // already instantiated Lua functions keep their original script body.
                ASSERT_TRUE(
                    expect_isolation_consumers(*rootA, *contextA, "A-reloaded", "A", "A-written"));
                auto reloadedContextA = luaA->create_context("/root-isolation.lua");
                ASSERT_TRUE(reloadedContextA) << reloadedContextA.error().what();
                ASSERT_TRUE(expect_isolation_consumers(*rootA, *reloadedContextA, "A-reloaded",
                                                       "A-reloaded", "A-written"));
                ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-written"));
                auto cachedContextB = luaB->create_context("/root-isolation.lua");
                ASSERT_TRUE(cachedContextB) << cachedContextB.error().what();
                ASSERT_TRUE(
                    expect_isolation_consumers(*rootB, *cachedContextB, "B", "B", "B-written"));
            }

            // Destroy all A script borrowers before A. B remains live throughout.
            contextA.reset();
            luaA.reset();
            subscriptionA.disconnect();
            rootA.reset();
            EXPECT_FALSE(listenerB->consume());
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-written"));
            ASSERT_TRUE(
                contextB->eval("root.setConfiguration('rootIsolationOwner', 'B-survives')"));
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-survives"));
            EXPECT_EQ(rootB->log_map().get_value("root-isolation"), "B");
            ASSERT_TRUE(contextB->eval("sb.logInfo('root-isolation-log-B-survives'); "
                                       "sb.setLogMap('root-isolation', 'B-survives')"));
            EXPECT_EQ(rootB->log_map().get_value("root-isolation"), "B-survives");
            EXPECT_EQ(isolation_log_contains(logPathB, "root-isolation-log-B-survives"), true);
            EXPECT_EQ(isolation_log_contains(logPathA, "root-isolation-log-B-survives"), false);

            ASSERT_TRUE(rootB->reload());
            EXPECT_TRUE(listenerB->consume());
            EXPECT_FALSE(luaB->script_loaded("/root-isolation.lua"));
            ASSERT_TRUE(
                expect_isolation_consumers(*rootB, *contextB, "B-reloaded", "B", "B-survives"));
            auto reloadedContextB = luaB->create_context("/root-isolation.lua");
            ASSERT_TRUE(reloadedContextB) << reloadedContextB.error().what();
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *reloadedContextB, "B-reloaded",
                                                   "B-reloaded", "B-survives"));
        }
        rootB.reset();
        EXPECT_EQ(isolation_stored_owner(settingsA.storageDirectory), "A-written");
        EXPECT_EQ(isolation_stored_owner(settingsB.storageDirectory), "B-survives");
    });

[[nodiscard]] std::expected<void, StarException>
write_isolation_material(String const& overlay, MaterialId material, String const& collisionKind) {
    // These are the required MaterialDatabase parser fields. Omit the optional
    // render profile: the consumer is the real headless world's collision path.
    auto content = Json(JsonObject{{"materialId", material},
                                   {"materialName", "root-isolation"},
                                   {"category", "materials"},
                                   {"collisionKind", collisionKind}})
                       .repr();
    if (!content)
        return std::unexpected(std::move(content.error()));
    return File::write_file(*content, File::relative_to(overlay, "root-isolation.material"));
}

[[nodiscard]] std::expected<void, StarException> place_isolation_material(WorldServer& world,
                                                                          Vec2I const& position,
                                                                          MaterialId material,
                                                                          bool collides) {
    auto generated = world.generate_region(RectI::with_size(position - Vec2I(4, 4), Vec2I(9, 9)));
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    world.set_tile_protection_enabled(false);
    auto tile = world.modify_server_tile(position, true);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    if (!*tile)
        return std::unexpected(StarException("Isolation material tile is unavailable"));
    EXPECT_EQ((*tile)->get().foreground, EMPTY_MATERIAL_ID);
    if ((*tile)->get().foreground != EMPTY_MATERIAL_ID)
        return std::unexpected(StarException("Isolation material tile is not empty"));
    auto center = Vec2F(position) + Vec2F(0.5f, 0.5f);
    EXPECT_EQ(world.point_tile_collision(center), false);
    // Supply a legitimate attachment surface, then let WorldServer perform the
    // placement and derive its collision from this world's MaterialDatabase.
    (*tile)->get().background = STRUCTURE_MATERIAL_ID;
    auto placed =
        world.force_modify_tile(position,
                                PlaceMaterial{TileLayer::Foreground, material, MaterialHue(0)},
                                true);
    if (!placed)
        return std::unexpected(std::move(placed.error()));
    if (!*placed)
        return std::unexpected(StarException("Isolation material placement was rejected"));
    EXPECT_EQ(world.material(position, TileLayer::Foreground), material);
    EXPECT_EQ(world.point_tile_collision(center), collides);
    EXPECT_EQ(world.line_tile_collision(center - Vec2F(0.25f, 0), center + Vec2F(0.25f, 0)),
              collides);
    return {};
}

const GameTestRegistration
    MONSTER_DAMAGE_SOURCES("RootTest", "MonsterDamageSources", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Vec2I origin(1024, 1024);
        ASSERT_TRUE(
            (*world)->generate_region(RectI::with_size(origin - Vec2I(24, 5), Vec2I(48, 10))));

        auto database = root.content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto variant =
            (*database)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(variant) << variant.error().what();
        auto animation = Json::parse_json(R"JSON({
    "transformationGroups":{"probe":{}},
    "animatedParts":{"parts":{"body":{"properties":{"transformationGroups":["probe"]}}}}
  })JSON");
        ASSERT_TRUE(animation) << animation.error().what();
        variant->animatorConfig = std::move(*animation);
        variant->animatorPartTags.clear();
        variant->scale = 1;
        auto parts = Json::parse_json(R"JSON({
    "omitted":{"anchorPart":"body","damageSource":{"damage":4,"line":[[0,0],[18,0]],"damageSourceKind":"omitted"}},
    "unchecked":{"anchorPart":"body","checkLineCollision":false,"bounces":"ignored","damageSource":{"damage":4,"line":[[0,0],[18,0]],"damageSourceKind":"unchecked"}},
    "ray":{"anchorPart":"body","checkLineCollision":true,"bounces":2,"damageSource":{"damage":4,"line":[[0,0],[18,0]],"knockback":[2,1],"sourceEntityId":61,"teamType":"enemy","teamNumber":7,"damageSourceKind":"ray"}},
    "poly":{"anchorPart":"body","checkLineCollision":"ignored","damageSource":{"damage":3,"poly":[[0,0],[1,0],[0,1]],"damageSourceKind":"poly"}},
    "shapeless":{"anchorPart":"not-a-part","damageSource":{"damage":5,"damageArea":null,"damageSourceKind":"shapeless"}},
    "brokenSource":{"anchorPart":"body","damageSource":{"damage":"invalid","damageArea":null}},
    "brokenTransform":{"anchorPart":"not-a-part","checkLineCollision":false,"damageSource":{"damage":4,"line":[[0,0],[18,0]]}},
    "brokenFlag":{"anchorPart":"body","checkLineCollision":"invalid","damageSource":{"damage":4,"line":[[0,0],[18,0]]}},
    "brokenBounces":{"anchorPart":"body","checkLineCollision":true,"bounces":"invalid","damageSource":{"damage":4,"line":[[0,0],[18,0]]}}
  })JSON");
        ASSERT_TRUE(parts) << parts.error().what();
        auto partMap = parts->as<JsonObject>();
        ASSERT_TRUE(partMap) << partMap.error().what();
        variant->animationDamageParts = std::move(*partMap);
        StringList partOrder;
        for (auto const& [name, config] : variant->animationDamageParts) {
            if (name == "ray" || name == "poly" || name == "shapeless")
                partOrder.push_back(name);
        }
        variant->touchDamageConfig =
            JsonObject{{"damage", 7},
                       {"poly", JsonArray{JsonArray{0, 0}, JsonArray{1, 0}, JsonArray{0, 1}}},
                       {"sourceEntityId", 62},
                       {"teamType", "enemy"},
                       {"teamNumber", 8},
                       {"damageSourceKind", "touch"}};
        variant->touchDamageMultiplier = 2;
        variant->damageTeamType = TeamType::Enemy;
        variant->damageTeam = 4;

        auto functions = root.content().get<FunctionDatabase>();
        ASSERT_TRUE(functions) << functions.error().what();
        auto power = (*functions)->function(variant->powerLevelFunction);
        ASSERT_TRUE(power) << power.error().what();
        constexpr float LEVEL = 2.5f;
        auto levelPower = (*power)->evaluate(LEVEL);
        ASSERT_TRUE(levelPower) << levelPower.error().what();
        {
            auto uninitialized = Monster::create(root, MonsterVariant(*variant));
            ASSERT_TRUE(uninitialized) << uninitialized.error().what();
            auto idleError = (*uninitialized)->damage_sources();
            ASSERT_FALSE(idleError);
            EXPECT_NE(std::string_view(idleError.error().what())
                          .find("Monster level is not initialized"),
                      std::string_view::npos);
        }
        auto monster = Monster::create(root, MonsterVariant(*variant), LEVEL);
        ASSERT_TRUE(monster) << monster.error().what();
        (*monster)->movement_controller().set_position(Vec2F(origin) + Vec2F(0.5f, 0.5f));
        ASSERT_TRUE((*world)->add_entity(*monster, 17));

        auto script = [&](String const& code) {
            auto result = (*monster)->eval_script(code + "\nreturn true");
            ASSERT_TRUE(result) << result.error().what();
            ASSERT_TRUE(*result);
        };
        auto query = [&] { return (*monster)->damage_sources(); };
        auto sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        EXPECT_TRUE(sources->empty());
        ASSERT_NO_FATAL_FAILURE(script(R"LUA(
    monster.setDamageParts({"omitted", "unchecked"})
  )LUA"));
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        EXPECT_TRUE(sources->empty());

        // Inactive malformed templates must not poison another source or creation.
        // A false collision flag still requires resolving the line's live anchor.
        for (auto name : {"brokenSource", "brokenTransform", "brokenFlag", "brokenBounces"}) {
            SCOPED_TRACE(name);
            ASSERT_NO_FATAL_FAILURE(
                script(String(Star::format("monster.setDamageParts({{\"{}\"}})", name))));
            auto failed = query();
            auto retried = query();
            ASSERT_FALSE(failed);
            ASSERT_FALSE(retried);
            EXPECT_EQ(std::string_view(failed.error().what()),
                      std::string_view(retried.error().what()));
            if (std::string_view(name) == "brokenTransform")
                EXPECT_NE(std::string_view(failed.error().what()).find("not-a-part"),
                          std::string_view::npos);
        }
        ASSERT_NO_FATAL_FAILURE(script(R"LUA(
    monster.setDamageOnTouch(true)
    monster.setDamageParts({"omitted", "unchecked", "ray", "poly", "shapeless"})
    monster.setDamageSources({{damage=9, line={{0,0},{1,0}}, damageSourceKind="script", sourceEntityId=60, teamType="enemy", teamNumber=6}})
  )LUA"));

        struct Segment {
            Line2F line;
            Vec2F knockback;
        };
        auto checkSources = [&](List<DamageSource> const& damage, std::span<Segment const> segments,
                                float statusPower, bool changed) {
            ASSERT_EQ(damage.size(), 4 + segments.size());
            auto const& scriptSource = damage[0];
            EXPECT_EQ(scriptSource.damageSourceKind,
                      std::string_view(changed ? "scriptChanged" : "script"));
            EXPECT_EQ(scriptSource.damage, changed ? 11 : 9);
            EXPECT_EQ(scriptSource.sourceEntityId, changed ? 63 : 60);
            EXPECT_EQ(scriptSource.team, changed ? EntityDamageTeam(TeamType::Passive)
                                                 : EntityDamageTeam(TeamType::Enemy, 6));

            auto const& touch = damage[1];
            EXPECT_EQ(touch.damageSourceKind, "touch");
            EXPECT_FLOAT_EQ(touch.damage,
                            7.0f * (2.0f * static_cast<float>(*levelPower) * statusPower));
            EXPECT_EQ(touch.sourceEntityId, 17);
            EXPECT_EQ(touch.team, changed ? EntityDamageTeam(TeamType::Friendly, 9)
                                          : EntityDamageTeam(TeamType::Enemy, 4));
            ASSERT_TRUE(std::holds_alternative<PolyF>(touch.damageArea));
            auto const& touchPoly = std::get<PolyF>(touch.damageArea);
            EXPECT_TRUE(touchPoly.contains(changed ? Vec2F(-0.25f, 0.25f) : Vec2F(0.25f, 0.25f)));
            EXPECT_FALSE(touchPoly.contains(changed ? Vec2F(0.25f, 0.25f) : Vec2F(-0.25f, 0.25f)));

            std::size_t next = 2;
            for (auto const& part : partOrder) {
                if (part == "ray") {
                    for (auto const& segment : segments) {
                        auto const& ray = damage[next++];
                        EXPECT_EQ(ray.damageSourceKind, part);
                        EXPECT_FLOAT_EQ(ray.damage,
                                        4.0f * (static_cast<float>(*levelPower) * statusPower));
                        EXPECT_EQ(ray.sourceEntityId, 61);
                        EXPECT_EQ(ray.team, EntityDamageTeam(TeamType::Enemy, 7));
                        ASSERT_TRUE(std::holds_alternative<Line2F>(ray.damageArea));
                        ASSERT_TRUE(std::holds_alternative<Vec2F>(ray.knockback));
                        auto const& line = std::get<Line2F>(ray.damageArea);
                        auto const& knockback = std::get<Vec2F>(ray.knockback);
                        EXPECT_NEAR(line.min()[0], segment.line.min()[0], 0.0002f);
                        EXPECT_NEAR(line.min()[1], segment.line.min()[1], 0.0002f);
                        EXPECT_NEAR(line.max()[0], segment.line.max()[0], 0.0002f);
                        EXPECT_NEAR(line.max()[1], segment.line.max()[1], 0.0002f);
                        EXPECT_NEAR(knockback[0], segment.knockback[0], 0.00001f);
                        EXPECT_NEAR(knockback[1], segment.knockback[1], 0.00001f);
                    }
                } else {
                    auto const& source = damage[next++];
                    EXPECT_EQ(source.damageSourceKind, part);
                    EXPECT_FLOAT_EQ(source.damage,
                                    (part == "poly" ? 3.0f : 5.0f) *
                                        (static_cast<float>(*levelPower) * statusPower));
                    EXPECT_EQ(source.sourceEntityId, NULL_ENTITY_ID);
                    EXPECT_EQ(source.team, EntityDamageTeam(TeamType::Passive));
                    if (part == "poly") {
                        ASSERT_TRUE(std::holds_alternative<PolyF>(source.damageArea));
                        EXPECT_TRUE(
                            std::get<PolyF>(source.damageArea)
                                .contains(changed ? Vec2F(1.75f, 2.25f) : Vec2F(0.25f, 0.25f)));
                    } else {
                        EXPECT_TRUE(std::holds_alternative<std::monostate>(source.damageArea));
                    }
                }
            }
        };
        constexpr float STATUS_POWER = 1;
        ASSERT_NO_FATAL_FAILURE(script("assert(status.stat('powerMultiplier') == 1)"));
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        std::array clearSegments{Segment{Line2F({0, 0}, {18, 0}), {2, 1}}};
        ASSERT_NO_FATAL_FAILURE(checkSources(*sources, clearSegments, STATUS_POWER, false));

        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        (*world)->set_tile_protection_enabled(false);
        for (int wallX : {-4, 4}) {
            auto position = origin + Vec2I(wallX, 0);
            auto tile = (*world)->modify_server_tile(position, true);
            ASSERT_TRUE(tile && *tile);
            (*tile)->get().background = STRUCTURE_MATERIAL_ID;
            auto placed = (*world)->force_modify_tile(position,
                                                      PlaceMaterial{TileLayer::Foreground, *dirt,
                                                                    MaterialHue(0),
                                                                    TileCollisionOverride::Block},
                                                      true);
            ASSERT_TRUE(placed && *placed);
        }
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        std::array bouncedSegments{Segment{Line2F({0, 0}, {3.5f, 0}), {2, 1}},
                                   Segment{Line2F({3.5f, 0}, {-3.5f, 0}), {-2, -1}},
                                   Segment{Line2F({-3.5f, 0}, {3.5f, 0}), {2, 1}}};
        ASSERT_NO_FATAL_FAILURE(checkSources(*sources, bouncedSegments, STATUS_POWER, false));

        ASSERT_NO_FATAL_FAILURE(script(R"LUA(
    animator.translateTransformationGroup("probe", {0, 2})
    animator.setFlipped(true, 1)
    mcontroller.setRotation(math.pi / 2)
    monster.setDamageTeam({type="friendly", team=9})
    status.setPersistentEffects("probe", {{stat="powerMultiplier", amount=0.75}})
    assert(status.stat("powerMultiplier") == 1.75)
    monster.setDamageSources({{damage=11, line={{0,0},{1,0}}, damageSourceKind="scriptChanged", sourceEntityId=63}})
  )LUA"));
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        std::array movedSegments{Segment{Line2F({2, 2}, {-16, 2}), {-2, 3}}};
        ASSERT_NO_FATAL_FAILURE(checkSources(*sources, movedSegments, 1.75f, true));

        ASSERT_NO_FATAL_FAILURE(script(R"LUA(
    monster.setDamageOnTouch(false)
    monster.setDamageParts({})
    monster.setDamageSources()
    status.clearPersistentEffects("probe")
  )LUA"));
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        EXPECT_TRUE(sources->empty());

        // A level arriving through the existing wire path must change a warm query's
        // level scaling, even when the receiver reuses the same touch template.
        constexpr float NEW_LEVEL = 6.5f;
        auto newLevelPower = (*power)->evaluate(NEW_LEVEL);
        ASSERT_TRUE(newLevelPower) << newLevelPower.error().what();
        ASSERT_NE(*newLevelPower, *levelPower);
        variant->touchDamageConfig = JsonObject{{"damage", "invalid"}, {"damageArea", Json()}};
        auto donor = Monster::create(root, std::move(*variant), NEW_LEVEL);
        ASSERT_TRUE(donor) << donor.error().what();
        ASSERT_TRUE((*world)->add_entity(*donor, 18));
        auto inactive = (*donor)->damage_sources();
        ASSERT_TRUE(inactive) << inactive.error().what();
        EXPECT_TRUE(inactive->empty());
        auto enabled = (*donor)->eval_script("monster.setDamageOnTouch(true); return true");
        ASSERT_TRUE(enabled && *enabled);
        EXPECT_FALSE((*donor)->damage_sources());
        auto state = (*donor)->write_net_state();
        ASSERT_TRUE(state) << state.error().what();
        ASSERT_TRUE((*monster)->read_net_state(state->first));
        EXPECT_EQ((*monster)->monster_level(), NEW_LEVEL);
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        ASSERT_EQ(sources->size(), 1u);
        EXPECT_EQ(sources->front().damageSourceKind, "touch");
        EXPECT_FLOAT_EQ(sources->front().damage,
                        7.0f * (2.0f * static_cast<float>(*newLevelPower) * STATUS_POWER));
    });

const GameTestRegistration
    MONSTER_APPEARANCE("RootTest", "MonsterAppearanceScaleAndPalettes", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "monster-appearance");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(
            write_test_assets(overlay, {{"appearance-probe.animation", R"JSON({
      "animatedParts":{"parts":{"body":{"properties":{"image":"<partImage>"}}}}
    })JSON"},
                                        {"appearance-probe.monstertype", R"JSON({
      "type":"appearance-probe","categories":["appearance-probe"],"parts":["body"],
      "animation":"appearance-probe.animation",
      "baseParameters":{
        "scripts":[],"scale":1,"metaBoundBox":[-8,-8,8,8],"mouthOffset":[0,0],"feetOffset":[0,0],
        "colors":"appearance-palette",
        "movementSettings":{
          "standingPoly":[[-1,-2],[1,-2],[1,2],[-1,2]],
          "crouchingPoly":[[-1,-1],[1,-1],[1,1],[-1,1]]
        },
        "statusSettings":{"minimumLiquidStatusEffectPercentage":1,
          "appliesEnvironmentStatusEffects":false,"appliesWeatherStatusEffects":false}
      }
    })JSON"},
                                        {"appearance-probe.monsterpart", R"JSON({
      "name":"body","category":"appearance-probe","type":"body","frames":{"body":"appearance-probe.png"}
    })JSON"},
                                        {"appearance-palette.monstercolors", R"JSON({
      "name":"appearance-palette","swaps":[{"ff0000":"0000ff","00ff00":"ffff00"}]
    })JSON"},
                                        {"appearance-empty.monstercolors",
                                         R"JSON({"name":"appearance-empty","swaps":[{}]})JSON"}}));

        std::array sourcePixels{Vec4B(255, 0, 0, 255), Vec4B(0, 255, 0, 255)};
        std::array palettePixels{Vec4B(0, 0, 255, 255), Vec4B(255, 255, 0, 255)};
        std::array explicitPixels{Vec4B(255, 0, 255, 255), sourcePixels[1]};
        Image image(2, 1, PixelFormat::RGBA32);
        ASSERT_TRUE(image.set(0, 0, sourcePixels[0]));
        ASSERT_TRUE(image.set(1, 0, sourcePixels[1]));
        Buffer png;
        ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
        ASSERT_TRUE(
            File::write_file(png.take_data(), File::relative_to(overlay, "appearance-probe.png")));

        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto metadata = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();

        auto checkPortrait = [&](std::expected<List<Drawable>, StarException> const& portrait,
                                 float scale, std::array<Vec4B, 2> const& colors) {
            ASSERT_TRUE(portrait) << portrait.error().what();
            ASSERT_EQ(portrait->size(), 1u);
            auto const& drawable = portrait->front();
            ASSERT_TRUE(drawable.is_image());
            auto const& path = drawable.image_part().image;
            EXPECT_EQ(path.basePath, "/appearance-probe.png");
            EXPECT_EQ(path.directives.empty(), colors == sourcePixels);
            auto bounds = drawable.bound_box(**metadata, false);
            ASSERT_TRUE(bounds) << bounds.error().what();
            EXPECT_FLOAT_EQ(bounds->width(), 2 * scale);
            EXPECT_FLOAT_EQ(bounds->height(), scale);
            auto decoded = (*assets)->image(path);
            ASSERT_TRUE(decoded) << decoded.error().what();
            for (unsigned x = 0; x != colors.size(); ++x) {
                auto pixel = (*decoded)->get(x, 0);
                ASSERT_TRUE(pixel) << pixel.error().what();
                EXPECT_EQ(*pixel, colors[x]);
            }
        };

        auto base = (*database)->monster_variant("appearance-probe", 53);
        ASSERT_TRUE(base) << base.error().what();
        ASSERT_NO_FATAL_FAILURE(
            checkPortrait((*database)->monster_portrait(*base), 1.0f, palettePixels));
        JsonObject overrides{{"scale", 2.5f}, {"colorSwap", JsonObject{{"ff0000", "ff00ff"}}}};
        auto monster = (*database)->create_monster(*base, 1.0f, overrides);
        ASSERT_TRUE(monster) << monster.error().what();
        EXPECT_EQ((*monster)->collision_area(), RectF(-2.5f, -5, 2.5f, 5));
        auto& movement = (*monster)->movement_controller();
        ASSERT_TRUE(movement.load_state(JsonObject{{"position", JsonArray{0, 0}},
                                                   {"velocity", JsonArray{0, 0}},
                                                   {"rotation", 0.0f},
                                                   {"movingDirection", "left"},
                                                   {"facingDirection", "left"},
                                                   {"crouching", true}}));
        ASSERT_TRUE(movement.update_base_parameters(ActorMovementParameters{}));
        EXPECT_EQ((*monster)->collision_area(), RectF(-2.5f, -2.5f, 2.5f, 2.5f));
        ASSERT_NO_FATAL_FAILURE(
            checkPortrait((*monster)->portrait(PortraitMode::Full), 2.5f, explicitPixels));
        auto generated = (*database)->monster_variant("appearance-probe", 53, overrides);
        ASSERT_TRUE(generated) << generated.error().what();
        ASSERT_NO_FATAL_FAILURE(
            checkPortrait((*database)->monster_portrait(*generated), 2.5f, explicitPixels));

        for (auto const& empty : {JsonObject{{"colorSwap", JsonObject{}}},
                                  JsonObject{{"colors", "appearance-empty"}}}) {
            auto variant = (*database)->monster_variant("appearance-probe", 53, empty);
            ASSERT_TRUE(variant) << variant.error().what();
            ASSERT_NO_FATAL_FAILURE(
                checkPortrait((*database)->monster_portrait(*variant), 1.0f, sourcePixels));
            auto entity = (*database)->create_monster(std::move(*variant), 1.0f);
            ASSERT_TRUE(entity) << entity.error().what();
            ASSERT_NO_FATAL_FAILURE(
                checkPortrait((*entity)->portrait(PortraitMode::Full), 1.0f, sourcePixels));
        }

        auto cached = (*database)->monster_variant("appearance-probe", 53);
        ASSERT_TRUE(cached) << cached.error().what();
        EXPECT_FALSE(cached->colorSwap);
        auto cachedEntity = (*database)->create_monster(*cached, 1.0f);
        ASSERT_TRUE(cachedEntity) << cachedEntity.error().what();
        EXPECT_EQ((*cachedEntity)->collision_area(), RectF(-1, -2, 1, 2));
        ASSERT_NO_FATAL_FAILURE(
            checkPortrait((*cachedEntity)->portrait(PortraitMode::Full), 1.0f, palettePixels));

        auto withDefault =
            (*database)->monster_variant("appearance-probe", 53, JsonObject{{"colors", "default"}});
        ASSERT_TRUE(withDefault) << withDefault.error().what();
        auto withMissing =
            (*database)->monster_variant("appearance-probe", 53,
                                         JsonObject{{"colors", "appearance-missing"}});
        ASSERT_TRUE(withMissing) << withMissing.error().what();
        auto defaultPortrait = (*database)->monster_portrait(*withDefault);
        auto fallbackPortrait = (*database)->monster_portrait(*withMissing);
        ASSERT_TRUE(defaultPortrait) << defaultPortrait.error().what();
        ASSERT_TRUE(fallbackPortrait) << fallbackPortrait.error().what();
        ASSERT_EQ(defaultPortrait->size(), 1u);
        ASSERT_EQ(fallbackPortrait->size(), 1u);
        EXPECT_TRUE(defaultPortrait->front().image_part() ==
                    fallbackPortrait->front().image_part());

        // An empty list defines no palette; unlike [{}], it cannot supply a fallback.
        // Override the real default asset in the test's private source only.
        auto paletteAssets = (*assets)->scan_extension("monstercolors");
        ASSERT_TRUE(paletteAssets) << paletteAssets.error().what();
        std::optional<String> defaultPath;
        for (auto const& asset : paletteAssets->get()) {
            auto config = (*assets)->json(asset.string());
            ASSERT_TRUE(config) << config.error().what();
            if (!config->is_null() && config->get<String>("name") == String("default")) {
                auto relativePath = asset.string().substr(1);
                ASSERT_TRUE(relativePath) << relativePath.error().what();
                defaultPath = File::relative_to(overlay, *relativePath);
                break;
            }
        }
        ASSERT_TRUE(defaultPath);
        ASSERT_TRUE(File::create_directories(File::dir_name(*defaultPath)));
        ASSERT_TRUE(
            File::write_file(String(R"JSON({"name":"default","swaps":[]})JSON"), *defaultPath));
        ASSERT_TRUE((*root)->reload());
        auto reloaded = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        for (auto const& swaps : {JsonObject{{"ff0000", "ff00ff"}}, JsonObject{}}) {
            auto missing = (*reloaded)->monster_variant("appearance-probe", 53,
                                                        JsonObject{{"colors", "appearance-missing"},
                                                                   {"colorSwap", swaps}});
            ASSERT_TRUE(missing) << missing.error().what();
            auto portraitError = (*reloaded)->monster_portrait(*missing);
            auto entityError = (*reloaded)->create_monster(std::move(*missing), 1.0f);
            ASSERT_FALSE(portraitError);
            ASSERT_FALSE(entityError);
            EXPECT_EQ(entityError.error().what(), portraitError.error().what());
            EXPECT_NE(std::string_view(entityError.error().what()).find("default"),
                      std::string_view::npos);
        }

        auto malformed =
            (*reloaded)->monster_variant("appearance-probe", 53,
                                         JsonObject{{"colors", false},
                                                    {"colorSwap",
                                                     JsonObject{{"ff0000", "ff00ff"}}}});
        ASSERT_TRUE(malformed) << malformed.error().what();
        auto invalidColors = malformed->parameters.get<String>("colors", "default");
        auto portraitError = (*reloaded)->monster_portrait(*malformed);
        auto entityError = (*reloaded)->create_monster(std::move(*malformed), 1.0f);
        ASSERT_FALSE(invalidColors);
        ASSERT_FALSE(portraitError);
        ASSERT_FALSE(entityError);
        EXPECT_EQ(entityError.error().what(), invalidColors.error().what());
        EXPECT_EQ(portraitError.error().what(), invalidColors.error().what());
    });

const GameTestRegistration
    SIMULTANEOUS_WORLD_MATERIALS("RootTest", "SimultaneousWorldMaterials", [](GameTest& fixture) {
        // Select a genuinely unused real ID, rather than assuming a mod collection
        // leaves a hard-coded material slot free.
        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        MaterialId material = 0;
        while (material < FIRST_META_MATERIAL_ID && (*materials)->is_valid_material_id(material))
            ++material;
        ASSERT_LT(material, FIRST_META_MATERIAL_ID);

        TestDirectory directoryA(fixture.root().random());
        ASSERT_TRUE(directoryA);
        TestDirectory directoryB(fixture.root().random());
        ASSERT_TRUE(directoryB);
        auto settingsA = isolation_settings(fixture.root_settings(), *directoryA, "A");
        ASSERT_TRUE(settingsA) << settingsA.error().what();
        auto settingsB = isolation_settings(fixture.root_settings(), *directoryB, "B");
        ASSERT_TRUE(settingsB) << settingsB.error().what();
        auto overlayA = File::relative_to(*directoryA, "assets");
        auto overlayB = File::relative_to(*directoryB, "assets");
        ASSERT_TRUE(write_isolation_material(overlayA, material, "block"));
        ASSERT_TRUE(write_isolation_material(overlayB, material, "none"));

        auto createdA = Root::create(*settingsA);
        ASSERT_TRUE(createdA) << createdA.error().what();
        auto rootA = std::move(*createdA);
        rootA->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto createdB = Root::create(*settingsB);
        ASSERT_TRUE(createdB) << createdB.error().what();
        auto rootB = std::move(*createdB);
        rootB->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto storageA = File::ephemeral_file(rootA->random());
        ASSERT_TRUE(storageA) << storageA.error().what();
        auto createdWorldA = WorldServer::create(*rootA, Vec2U(2048, 2048), std::move(*storageA));
        ASSERT_TRUE(createdWorldA) << createdWorldA.error().what();
        auto worldA = std::move(*createdWorldA);
        auto closeWorldA = make_scope_exit([&] {
            if (worldA)
                EXPECT_TRUE(worldA->close());
        });
        auto storageB = File::ephemeral_file(rootB->random());
        ASSERT_TRUE(storageB) << storageB.error().what();
        auto createdWorldB = WorldServer::create(*rootB, Vec2U(2048, 2048), std::move(*storageB));
        ASSERT_TRUE(createdWorldB) << createdWorldB.error().what();
        auto worldB = std::move(*createdWorldB);
        auto closeWorldB = make_scope_exit([&] { EXPECT_TRUE(worldB->close()); });
        {
            auto materialsA = rootA->content().get<MaterialDatabase>();
            ASSERT_TRUE(materialsA) << materialsA.error().what();
            auto materialsB = rootB->content().get<MaterialDatabase>();
            ASSERT_TRUE(materialsB) << materialsB.error().what();
            EXPECT_EQ((*materialsA)->material_id("root-isolation"), material);
            EXPECT_EQ((*materialsB)->material_id("root-isolation"), material);
        }

        // Identical material IDs and placement requests produce different actual
        // world collision behavior, not merely different catalog properties.
        ASSERT_TRUE(place_isolation_material(*worldA, Vec2I(1024, 1024), material, true));
        ASSERT_TRUE(place_isolation_material(*worldB, Vec2I(1024, 1024), material, false));
        ASSERT_TRUE(write_isolation_material(overlayA, material, "none"));
        ASSERT_TRUE(write_isolation_material(overlayB, material, "block"));
        ASSERT_TRUE(rootA->reload());
        ASSERT_TRUE(place_isolation_material(*worldA, Vec2I(1032, 1024), material, false));
        ASSERT_TRUE(place_isolation_material(*worldB, Vec2I(1032, 1024), material, false));

        ASSERT_TRUE(worldA->close());
        worldA.reset();
        rootA.reset();
        ASSERT_TRUE(place_isolation_material(*worldB, Vec2I(1040, 1024), material, false));
        ASSERT_TRUE(rootB->reload());
        ASSERT_TRUE(place_isolation_material(*worldB, Vec2I(1048, 1024), material, true));
    });

}  // namespace
