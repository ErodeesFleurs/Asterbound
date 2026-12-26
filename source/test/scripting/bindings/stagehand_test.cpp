import std;
import star.algorithm;
import star.asset_path;
import star.assets;
import star.behavior_state;
import star.byte_array;
import star.casting;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.entity;
import star.entity_factory;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.logging;
import star.lua;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.lua_root;
import star.list;
import star.map;
import star.message_types;
import star.net_compatibility;
import star.net_packets;
import star.random;
import star.root;
import star.rect;
import star.rpc_promise;
import star.stagehand;
import star.stagehand_database;
import star.string;
import star.universe_client;
import star.vector;
import star.warping;
import star.world_client;
import star.world_geometry;
import star.world_server;

using namespace Star;

namespace {

template <typename T>
concept stagehand_result = requires(T const& result) {
    { result.has_value() } -> std::same_as<bool>;
    { result.error() } -> std::same_as<StarException const&>;
};

bool checked(stagehand_result auto const& result, std::string_view operation,
             std::source_location at = std::source_location::current()) {
    return result ||
           GameTest::check(false, Star::format("{}: {}", operation, result.error().what()), at);
}

Root::Settings isolated_settings(GameTest const& test, String const& directory) {
    auto settings = private_root_settings(test.root_settings(), directory);
    settings.mixRandomEntropy = false;
    return settings;
}

std::expected<std::shared_ptr<WorldServer>, StarException> make_server(Root& root,
                                                                       Vec2U size = {128, 128}) {
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return WorldServer::create(root, size, std::move(*storage));
}

std::expected<std::weak_ptr<BehaviorState>, StarException> behavior_handle(Stagehand& stagehand) {
    auto handle = stagehand.call_script("getBehavior", {});
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    if (!*handle || !std::holds_alternative<LuaUserData>(**handle))
        return std::unexpected(StarException("Expected a Lua behavior handle"));
    auto state = std::get<LuaUserData>(**handle).get<std::weak_ptr<BehaviorState>>();
    if (!state)
        return std::unexpected(std::move(state.error()));
    return state->get();
}

bool check_shutdown(Stagehand const& stagehand, int starts, int stops, EntityId id,
                    unsigned width) {
    auto saved = stagehand.disk_store();
    if (!checked(saved, "save the Stagehand's active or retired storage"))
        return false;
    return GameTest::check(saved->get("scriptStorage") ==
                               Json(JsonObject{{"starts", starts},
                                               {"stops", stops},
                                               {"stagehandId", id},
                                               {"entityId", id},
                                               {"worldWidth", width},
                                               {"behaviorRan", true},
                                               {"typeName", "LifecycleProbe"},
                                               {"configMarker", "asset-parameter"}}),
                           "shutdown sees the departing ID, world, behavior and Lua callback "
                           "groups, and commits its storage once");
}

const GameTestRegistration STAGEHAND_SESSIONS(
    "StagehandLifecycle", "WorldSessionsAndReentrantReloadRetireBehavior", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!checked(directory, "create private Stagehand directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove Stagehand directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!checked(File::create_directory(overlay), "create Stagehand asset overlay") ||
            !checked(File::write_file(String(R"({"stagehandLifecycleProbe":{}})"),
                                      File::relative_to(overlay, "stagehand-lifecycle.nodes")),
                     "write the probe behavior node") ||
            !checked(File::write_file(String(R"LUA(
    function stagehandLifecycleProbe()
      storage.behaviorRan = true
      return true
    end
    function init()
      storage.starts = (storage.starts or 0) + 1
      self.tree = behavior.behavior({name = "stagehand-lifecycle", root = {
        type = "action", name = "stagehandLifecycleProbe"}}, {}, _ENV)
    end
    function uninit()
      if self.detachDuringReload then testStagehand.detach() end
      storage.stops = (storage.stops or 0) + 1
      storage.stagehandId = stagehand.id()
      storage.entityId = entity.id()
      storage.worldWidth = world.size()[1]
      storage.typeName = stagehand.typeName()
      storage.configMarker = config.getParameter("marker", "default")
      storage.behaviorRan = false
      self.tree:run(0)
    end
    function getBehavior() return self.tree end
  )LUA"),
                                      File::relative_to(overlay, "stagehand-lifecycle.lua")),
                     "write the probe Stagehand script"))
            return;
        auto settings = isolated_settings(test, *directory);
        settings.assetSources.push_back(overlay);
        auto root = Root::create(std::move(settings));
        if (!checked(root, "start the isolated Stagehand root"))
            return;
        auto first = make_server(**root);
        if (!checked(first, "open the first native world"))
            return;
        auto closeFirst =
            make_scope_exit([&] { checked((*first)->close(), "close the first native world"); });
        auto second = make_server(**root, {192, 128});
        if (!checked(second, "open the second native world"))
            return;
        auto closeSecond =
            make_scope_exit([&] { checked((*second)->close(), "close the second native world"); });
        auto stagehand =
            Stagehand::create(**root,
                              JsonObject{{"type", "LifecycleProbe"},
                                         {"marker", "asset-parameter"},
                                         {"position", JsonArray{24, 32}},
                                         {"scripts", JsonArray{"/stagehand-lifecycle.lua"}}});
        if (!checked(stagehand, "construct the scripted Stagehand"))
            return;

        constexpr EntityId FIRST_ID = 11;
        constexpr EntityId SECOND_ID = 21;
        unsigned detachCalls = 0;
        auto remove = make_scope_exit([&] {
            checked((*first)->remove_entity(FIRST_ID, false),
                    "release the first Stagehand membership");
            checked((*second)->remove_entity(SECOND_ID, false),
                    "release the second Stagehand membership");
        });
        if (!checked((*first)->add_entity(*stagehand, FIRST_ID), "enter the first world"))
            return;
        auto original = behavior_handle(**stagehand);
        if (!checked(original, "obtain the first Lua behavior") ||
            !GameTest::check(!original->expired(), "initial behavior is live"))
            return;
        if (!checked((*first)->lua_root()->restart(), "request a reload in the first world"))
            return;
        auto reloaded = behavior_handle(**stagehand);
        if (!checked(reloaded, "obtain the fresh behavior after reload") ||
            !GameTest::check(original->expired() && !reloaded->expired(),
                             "reload retires only the departing behavior") ||
            !check_shutdown(**stagehand, 2, 1, FIRST_ID, 128) ||
            !checked((*first)->remove_entity(FIRST_ID, false), "leave the first world"))
            return;
        auto detached = (*stagehand)->call_script("getBehavior", {});
        if (!checked(detached, "query the retired session") ||
            !GameTest::check(!(*stagehand)->in_world() && reloaded->expired() && !*detached,
                             "leaving retires the reloaded session") ||
            !check_shutdown(**stagehand, 2, 2, FIRST_ID, 128))
            return;

        // A real WorldServer removal reenters Stagehand while Lua is on the stack.
        LuaCallbacks probe;
        if (!checked(probe.register_callback("detach",
                                             [&]() {
                                                 ++detachCalls;
                                                 return (*second)->remove_entity(SECOND_ID, false);
                                             }),
                     "install the native reentrant removal probe"))
            return;
        (*second)->lua_root()->add_callbacks("testStagehand", probe);
        if (!checked((*second)->add_entity(*stagehand, SECOND_ID),
                     "enter the second world with the same Stagehand"))
            return;
        auto nextWorld = behavior_handle(**stagehand);
        if (!checked(nextWorld, "obtain the second world's fresh behavior") ||
            !GameTest::check(!nextWorld->expired(), "entering a new world creates a behavior") ||
            !checked((*stagehand)->eval_script("self.detachDuringReload = true"),
                     "arm removal from the next shutdown hook") ||
            !checked((*second)->lua_root()->restart(),
                     "request a reload that retires the entity reentrantly"))
            return;
        auto retired = (*stagehand)->call_script("getBehavior", {});
        if (!checked(retired, "reach the reentrant shutdown boundary"))
            return;
        GameTest::check(!*retired && detachCalls == 1 && !(*stagehand)->in_world() &&
                            !(*second)->entity(SECOND_ID) && nextWorld->expired(),
                        "reentrant removal finishes once and does not install a new Lua context");
        check_shutdown(**stagehand, 3, 3, SECOND_ID, 192);
    });

const GameTestRegistration STAGEHAND_ROLLBACK(
    "StagehandLifecycle", "FailedNativeInitializationCanRetry", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!checked(directory, "create the foreign root directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove the foreign root directory"); });
        auto foreignRoot = Root::create(isolated_settings(test, *directory));
        if (!checked(foreignRoot, "open the foreign root"))
            return;
        auto foreign = make_server(**foreignRoot);
        if (!checked(foreign, "open the foreign world"))
            return;
        auto closeForeign =
            make_scope_exit([&] { checked((*foreign)->close(), "close the foreign world"); });
        auto local = make_server(test.root());
        if (!checked(local, "open the owning root's world"))
            return;
        auto closeLocal =
            make_scope_exit([&] { checked((*local)->close(), "close the local world"); });
        auto stagehand = Stagehand::create(test.root(), JsonObject{{"type", "RollbackProbe"},
                                                                   {"scripts", JsonArray{}}});
        if (!checked(stagehand, "construct the rollback probe"))
            return;
        constexpr EntityId ID = 23;
        auto release = make_scope_exit([&] {
            if ((*stagehand)->in_world())
                checked((*stagehand)->uninit(), "detach the direct initialization probe");
        });
        // Call init directly so WorldServer::addEntity cannot perform a second rollback for us.
        auto failed = (*stagehand)->init(**foreign, ID, EntityMode::Master);
        if (!GameTest::check(!failed && failed.error().is<LuaComponentException>() &&
                                 std::string_view(failed.error().what()).contains("same Root"),
                             "native setup fails after registering the Stagehand groups") ||
            !GameTest::check(!(*stagehand)->in_world() &&
                                 (*stagehand)->entity_id() == NULL_ENTITY_ID,
                             "partial initialization rolls back the world attachment") ||
            !checked((*stagehand)->init(**local, ID, EntityMode::Master),
                     "retry with the owning world and same Stagehand"))
            return;
        auto callbacks = (*stagehand)
                             ->eval_script("return stagehand.id() == entity.id() and "
                                           "type(behavior.behavior) == 'function'");
        GameTest::check(callbacks && *callbacks && **callbacks == LuaValue(true),
                        "retry restores the native callback groups");
    });

const GameTestRegistration STAGEHAND_CONFIG(
    "StagehandLifecycle", "ConfigurationDefaultsAndValidationOrder", [](GameTest& test) {
        struct ModeCase {
            Json config;
            ClientEntityMode expected;
        };
        for (auto const& [config, expected] : std::array<ModeCase, 3>{{
                 {JsonObject{{"type", "ConfigProbe"}}, ClientEntityMode::ClientSlaveOnly},
                 {JsonObject{{"type", "ConfigProbe"}, {"clientEntityMode", Json()}},
                  ClientEntityMode::ClientSlaveOnly},
                 {JsonObject{{"type", "ConfigProbe"}, {"clientEntityMode", "ClientMasterAllowed"}},
                  ClientEntityMode::ClientMasterAllowed},
             }}) {
            auto stagehand = Stagehand::create(test.root(), config);
            if (checked(stagehand, "construct a Stagehand with omitted, null, or explicit mode"))
                GameTest::check((*stagehand)->client_entity_mode() == expected,
                                "omitted or null client mode defaults, explicit mode is retained");
        }

        auto invalidNullScripts = Stagehand::create(test.root(), JsonObject{{"type", "ConfigProbe"},
                                                                            {"scripts", Json()},
                                                                            {"scriptDelta", -1}});
        GameTest::check(!invalidNullScripts && invalidNullScripts.error().is<JsonException>() &&
                            invalidNullScripts.error().what().contains("scriptDelta"),
                        "present null scripts still validate script-only fields");

        struct InvalidField {
            String key;
            Json value;
            std::string_view reason;
        };
        JsonObject invalid{{"type", "ConfigProbe"}, {"scripts", JsonArray{}}};
        // Introduce each earlier failure while retaining all the later ones.
        for (auto const& [key, value, reason] : std::array<InvalidField, 7>{{
                 {"keepAlive", "bad flag", "conversion to bool"},
                 {"scriptStorage", 1, "conversion to JsonObject"},
                 {"scriptDelta", -1, "scriptDelta"},
                 {"scripts", JsonArray{false}, "from bool to string"},
                 {"broadcastArea", JsonArray{1}, "array of proper size"},
                 {"position", JsonArray{1}, "array of size 2"},
                 {"clientEntityMode", 1, "from int to string"},
             }}) {
            invalid.insert_or_assign(key, value);
            auto failed = Stagehand::create(test.root(), invalid);
            GameTest::check(!failed && failed.error().is<JsonException>() &&
                                failed.error().what().contains(reason),
                            failed ? Star::format("Expected {} to fail before later fields", key)
                                   : Star::format("Expected {} to fail first, got {}", key,
                                                  failed.error().what()));
        }
        invalid.insert_or_assign("clientEntityMode", "UnknownClientMode");
        auto badMode = Stagehand::create(test.root(), invalid);
        GameTest::check(!badMode && badMode.error().is<MapException>() &&
                            badMode.error().what().contains("UnknownClientMode"),
                        "an unrecognized client mode fails before geometry and script validation");
    });

const GameTestRegistration STAGEHAND_DELTA(
    "StagehandLifecycle", "ScriptPresenceAndDeltaPreserveMessageDispatch", [](GameTest& test) {
        auto world = make_server(test.root());
        if (!checked(world, "open the script cadence world"))
            return;
        auto close =
            make_scope_exit([&] { checked((*world)->close(), "close the script cadence world"); });
        auto scriptless =
            Stagehand::create(test.root(), JsonObject{{"type", "NoScriptProbe"},
                                                      {"scriptDelta", "unused"},
                                                      {"scriptStorage", "raw value"}});
        if (!checked(scriptless, "absent scripts do not interpret script-only fields") ||
            !checked((*scriptless)->init(**world, 15, EntityMode::Master),
                     "enter the world without scripts"))
            return;
        auto stopScriptless = make_scope_exit(
            [&] { checked((*scriptless)->uninit(), "detach the scriptless Stagehand"); });
        auto inactive = (*scriptless)->eval_script("return true");
        auto rawDisk = (*scriptless)->disk_store();
        auto ignored = (*scriptless)->receive_message(SERVER_CONNECTION_ID, "probe", {});
        GameTest::
            check(inactive && !*inactive && ignored && !*ignored && rawDisk &&
                      rawDisk->get("scriptStorage") == Json("raw value"),
                  "absent scripts create no Lua context or handlers and preserve raw storage");

        {
            auto nullScripts =
                Stagehand::create(test.root(),
                                  JsonObject{{"type", "NullScriptsProbe"},
                                             {"scripts", Json()},
                                             {"scriptStorage", JsonObject{{"probe", true}}}});
            if (!checked(nullScripts, "construct Stagehand with null scripts") ||
                !checked((*nullScripts)->init(**world, 16, EntityMode::Master),
                         "initialize the context for null scripts"))
                return;
            auto stop = make_scope_exit(
                [&] { checked((*nullScripts)->uninit(), "detach the null-script Stagehand"); });
            auto initialized = (*nullScripts)->eval_script("return storage.probe");
            GameTest::check(initialized && *initialized && **initialized == LuaValue(true),
                            "null scripts still start a Lua context with the configured storage");
        }

        constexpr unsigned MAXIMUM = std::numeric_limits<unsigned>::max();
        for (Json const& value : std::array<Json, 2>{-1, std::uint64_t{MAXIMUM} + 1}) {
            auto invalid = Stagehand::create(test.root(), JsonObject{{"type", "InvalidDelta"},
                                                                     {"scripts", JsonArray{}},
                                                                     {"scriptDelta", value}});
            GameTest::check(!invalid &&
                                std::string_view(invalid.error().what()).contains("scriptDelta"),
                            "scriptDelta cannot wrap when narrowed to the update counter");
        }

        std::optional<RpcPromise<Json>> queued;
        LuaCallbacks probe;
        if (!checked(probe.register_callback("queue",
                                             [&]() -> std::expected<void, StarException> {
                                                 auto issuer = LuaBaseComponent::active_component();
                                                 if (!issuer)
                                                     return std::unexpected(
                                                         StarException("Stagehand callback has no "
                                                                       "active Lua session"));
                                                 queued = issuer->get()
                                                              .thread_pass_message("fixture-worker",
                                                                                   "probe", {19});
                                                 return {};
                                             }),
                     "install a deterministic producer for the real thread-message queue"))
            return;
        (*world)->lua_root()->add_callbacks("testStagehand", probe);
        for (unsigned delta : {0u, 2u, MAXIMUM}) {
            auto active = Stagehand::create(test.root(), JsonObject{{"type", "CadenceProbe"},
                                                                    {"scripts", JsonArray{}},
                                                                    {"scriptDelta", delta}});
            if (!checked(active, "construct Stagehand with an explicit empty script list") ||
                !checked((*active)->init(**world, 16, EntityMode::Master),
                         "initialize the empty Lua context"))
                return;
            auto stop = make_scope_exit(
                [&] { checked((*active)->uninit(), "detach the scripted Stagehand"); });
            queued.reset();
            if (!checked((*active)->eval_script(R"LUA(
      storage.updates = 0
      function update(dt)
        storage.updates = storage.updates + 1
        storage.lastDt = dt
      end
      message.setHandler({name = "probe", localOnly = true}, function(value) return value * 2 end)
      threads.setMessageHandler("probe", function(origin, name, value) return {origin, name, value} end)
      testStagehand.queue()
    )LUA"),
                         "install message and update handlers in the empty Lua context"))
                return;
            auto response = (*active)->receive_message(SERVER_CONNECTION_ID, "probe", {7});
            GameTest::check(response && *response && std::holds_alternative<Json>(**response) &&
                                std::get<Json>(**response) == Json(14),
                            "ordinary entity messaging is independent of update cadence");
            if (!GameTest::check(queued && queued->finished() == false,
                                 "the worker message waits for the Stagehand tick"))
                return;
            constexpr float TICK_DT = 0.25f;
            for (std::uint64_t step = 0; step != 3; ++step)
                if (!checked((*active)->update(TICK_DT, step), "run one Stagehand tick"))
                    return;
            auto responseFromTick = queued->result();
            GameTest::
                check(responseFromTick && *responseFromTick &&
                          **responseFromTick == Json(JsonArray{"fixture-worker", "probe", 19}),
                      "the zero, normal and maximum cadences all drain queued thread messages");
            auto saved = (*active)->disk_store();
            // The native update callback receives a float; UINT_MAX rounds before scaling.
            auto expectedDt = delta == 0
                                  ? Json()
                                  : Json(static_cast<double>(TICK_DT * static_cast<float>(delta)));
            GameTest::
                check(saved &&
                          saved->query("scriptStorage.updates") == Json(delta == 0   ? 0
                                                                        : delta == 2 ? 2
                                                                                     : 1) &&
                          saved->query("scriptStorage.lastDt", Json()) == expectedDt,
                      "periodic update runs on the configured ticks and receives the scaled dt");
        }
    });

const GameTestRegistration WORLD_QUERY_CALL_SCRIPT(
    "StagehandLua", "WorldQueriesPreserveArgumentsOrderAndErrors", [](GameTest& test) {
        auto world = make_server(test.root());
        if (!checked(world, "create the query world"))
            return;
        auto close = make_scope_exit([&] { checked((*world)->close(), "close the query world"); });
        constexpr std::array TARGETS{std::array{11, 36, 32}, std::array{12, 34, 32},
                                     std::array{13, 36, 36}};
        auto remove = make_scope_exit([&] {
            for (auto const& target : TARGETS) {
                if (auto id = target[0]; (*world)->entity(id))
                    checked((*world)->remove_entity(id, false), "detach the query target");
            }
        });
        for (auto [id, x, y] : TARGETS) {
            auto target = Stagehand::create(test.root(), JsonObject{{"type", "QueryTarget"},
                                                                    {"position", JsonArray{x, y}},
                                                                    {"scripts", JsonArray{}}});
            if (!checked(target, "create a scripted query target") ||
                !checked((*world)->add_entity(*target, id), "add the query target") ||
                !checked((*target)->eval_script(R"LUA(
      function queryProbe(...)
        local count = select("#", ...)
        local trace = world.getProperty("queryTrace", "")
        world.setProperty("queryTrace", trace .. string.format("%d:%d;", stagehand.id(), count))
        if count == 0 then return true end
        local label, number, shared = ...
        if count == 3 and label == "payload" and number == 17 then
          shared[#shared + 1] = stagehand.id()
          return "matched"
        end
      end
      function nestedQuery(seen)
        local id = stagehand.id()
        seen[#seen + 1] = id
        return world.entityQueryCount({32, 32}, 10, {
          includedTypes = {"stagehand"}, withoutEntityId = id, boundMode = "Position"
        })
      end
      function notify(payload)
        local trace = payload.trace
        trace[#trace + 1] = stagehand.id()
        payload.visits = (payload.visits or 0) + 1
        if payload.nested and payload.visits == 1 then
          payload.matches = world.notifyEntities({27, 27}, 4.5, {"stagehand"}, payload.nested)
        end
        return stagehand.id() ~= 12
      end
      function moveQueryTarget(position)
        stagehand.setPosition(position)
      end
      function moveEarlierMatch(ids)
        if stagehand.id() == ids[1] then
          stagehand.setPosition({32, 32})
          return true
        elseif stagehand.id() == ids[2] then
          world.callScriptedEntity(ids[1], "moveQueryTarget", {42, 32})
          stagehand.setPosition({33, 32})
          return true
        end
        return false
      end
    )LUA"),
                         "install the real Stagehand selector"))
                return;
        }

        LuaStoredEntityScript caller(test.root());
        auto cleanup =
            make_scope_exit([&] { checked(caller.uninit(), "retire the query caller"); });
        if (!checked(caller.init(**world), "attach the query caller"))
            return;
        auto result = caller.eval<bool>(R"LUA(
    local function checkIds(actual, expected)
      assert(#actual == #expected, "unexpected number of queried IDs")
      for i, id in ipairs(expected) do
        assert(actual[i] == id, "unexpected queried ID at index " .. i)
      end
    end
    local function checkTrace(ids, count)
      local expected = {}
      for i, id in ipairs(ids) do
        expected[i] = string.format("%d:%d;", id, count)
      end
      local trace = world.getProperty("queryTrace", "")
      expected = table.concat(expected)
      assert(trace == expected, "unexpected selector trace: " .. trace .. " (expected " .. expected .. ")")
      world.setProperty("queryTrace", nil)
    end

    -- The global traversal is not sorted; use its native encounter order.
    local types = {"stagehand"}
    local allIds = world.entities({includedTypes = types})
    assert(#allIds == 3)
    -- Only target 12's collision fallback overlaps x = 30, not its position.
    checkIds(world.entityQuery({30, 32}, 0.5), {12})
    checkIds(world.entityQuery({29.5, 31}, {30.5, 33}), {12})
    checkIds(world.entityLineQuery({30, 31}, {30, 33}), {12})
    checkIds(world.entities({includedTypes = {}}), {})
    local fields = {includedTypes = {"stagehand", "stagehand"}, boundMode = "Position"}
    local proxy = setmetatable({}, {
      __index = fields,
      __newindex = function(_, key, value)
        if key == "radius" then
          assert(fields.center[1] == 32 and value == 9)
          checkIds(world.entities({includedTypes = {"creature", "mobile"}}), {})
          value = 3
        end
        fields[key] = value
      end
    })
    checkIds(world.entityQuery({32, 32}, 9, proxy), {12})
    fields.center, fields.radius = nil, nil
    assert(world.entityQueryCount({32, 32}, 9, proxy) == 1 and fields.radius == 3)
    assert(world.entityQueryCount({30, 32}, 0.5) == 1)
    assert(world.entityQueryCount({29.5, 31}, {30.5, 33}) == 1)
    local samples = world.entityPositions({12, 2147483647, 11, 12})
    assert(#samples == 4 and samples[2] == false)
    for i, id in pairs({[1]=12, [3]=11, [4]=12}) do
      local p = world.entityPosition(id)
      assert(samples[i][1] == p[1] and samples[i][2] == p[2])
    end
    samples[1][1] = -999
    assert(samples[4][1] == world.entityPosition(12)[1])
    local points = {samples[3], samples[4]}
    local gravity = world.gravitySamples(points)
    assert(#gravity == 2 and gravity[1] == world.gravity(points[1])
      and gravity[2] == world.gravity(points[2]))
    assert(#world.entityPositions({}) == 0 and #world.gravitySamples({}) == 0)
    assert(not pcall(world.gravitySamples, {points[1], false}))
    local ids = {}
    for i = 1, 4096 do ids[i] = 2147483647 end
    assert(#world.entityPositions(ids) == 4096)
    ids[4097] = 12
    assert(not pcall(world.entityPositions, ids))
    checkIds(world.entities({includedTypes = types, callScript = "queryProbe"}), allIds)
    checkTrace(allIds, 0)
    local filtered = {}
    for _, id in ipairs(allIds) do
      if id ~= 13 then filtered[#filtered + 1] = id end
    end
    checkIds(world.entities({includedTypes = types, withoutEntityId = 13,
      callScript = "queryProbe", callScriptArgs = {}}), filtered)
    checkTrace(filtered, 0)

    local bounds = {includedTypes = types, boundMode = "Position"}
    local candidates = world.entityQuery({27, 27}, {37, 37}, bounds)
    assert(#candidates == 3 and bounds.rect[1] == 27 and bounds.rect[4] == 37)
    bounds.rect = nil
    assert(world.entityQueryCount({27, 27}, {37, 37}, bounds) == #candidates)
    assert(bounds.rect[1] == 27 and bounds.rect[4] == 37)
    -- Every outer selector runs in encounter order, including the corner that
    -- fails the final radius check. Nested counts exclude just the caller.
    local seen = {}
    local nested = {includedTypes = types, boundMode = "Position",
      callScript = "nestedQuery", callScriptArgs = {seen}, callScriptResult = 2}
    assert(world.entityQueryCount({32, 32}, 5, nested) == 2)
    assert(nested.center[1] == 32 and nested.center[2] == 32 and nested.radius == 5)
    checkIds(seen, candidates)
    assert(world.entityQueryCount({32, 32}, 5, {
      includedTypes = types, callScript = "queryProbe", callScriptResult = false
    }) == 0)
    checkTrace(candidates, 0)
    -- The broad phase includes the corner; the compacted nearest keys must
    -- still refer to the two circle matches, in order, without a selector.
    checkIds(world.entityQuery({32, 32}, 5, {
      includedTypes = types, boundMode = "Position", order = "nearest"
    }), {12, 11})
    checkIds(world.entityQuery({32, 32}, 3, {
      includedTypes = types, boundMode = "Position", order = "nearest"
    }), {12})
    local shared = {}
    local args = {"payload", 17, shared}
    local options = {includedTypes = types, boundMode = "Position", order = "nearest",
      callScript = "queryProbe", callScriptArgs = args, callScriptResult = "matched"}
    checkIds(world.entityQuery({32, 32}, 5, options), {12, 11})
    assert(options.center[1] == 32 and options.center[2] == 32 and options.radius == 5)
    assert(options.callScriptArgs == args)
    -- The corner target in the broad-phase square lies outside the actual circle.
    checkTrace(candidates, 3)
    checkIds(shared, candidates)
    args[3] = {}
    assert(world.entityQueryCount({32, 32}, 5, options) == 2)
    checkTrace(candidates, 3)
    checkIds(args[3], candidates)

    -- Stagehand 13's box touches the broad-phase square but misses the circle;
    -- 12 receives the notification and returns false. Every callback (including
    -- the nested walk) mutates the same table supplied by its caller.
    local broad = world.entityQuery({22.5, 22.5}, {31.5, 31.5}, {includedTypes = types})
    assert(#broad == 3)
    local payload = {trace = {}, nested = {trace = {}}}
    assert(world.notifyEntities({27, 27}, 4.5, types, payload) == 1)
    assert(payload.matches == 1 and payload.visits == 3 and payload.nested.visits == 3)
    checkIds(payload.trace, broad)
    checkIds(payload.nested.trace, broad)
    assert(world.notifyEntities({27, 27}, 4.5, {}, payload) == 0)
    assert(not pcall(world.notifyEntities, {27, 27}, 4.5, {"badType"}, payload))
    assert(not pcall(world.notifyEntities, {27, 27}, 4.5, types, false))
    assert(payload.visits == 3)

    local ok, err = pcall(world.entities, {includedTypes = types, callScriptArgs = false,
      order = "invalid-query-order"})
    assert(not ok and err:find("Error converting LuaValue", 1, true))
    checkTrace({}, 0)
    ok, err = pcall(world.entities, {includedTypes = types, callScript = "queryProbe",
      order = "invalid-query-order"})
    assert(not ok and err:find("Unsupported query order invalid-query-order", 1, true))
    checkTrace(allIds, 0)
    ok, err = pcall(world.entityQueryCount, {32, 32}, 5, {
      includedTypes = types, callScript = "queryProbe", callScriptArgs = false,
      order = "invalid-query-order"})
    assert(not ok and err:find("Error converting LuaValue", 1, true))
    checkTrace({}, 0)
    ok, err = pcall(world.entityQueryCount, {32, 32}, 5, {
      includedTypes = types, callScript = "queryProbe", order = "invalid-query-order"})
    assert(not ok and err:find("Unsupported query order invalid-query-order", 1, true))
    checkTrace(candidates, 0)
    -- The first candidate matched before it moved out of range; the distance
    -- sort, unlike the filter, must observe the second callback's mutation.
    checkIds(world.entityQuery({32, 32}, 5, {
      includedTypes = types, boundMode = "Position", order = "nearest",
      callScript = "moveEarlierMatch", callScriptArgs = {candidates}
    }), {candidates[2], candidates[1]})
    return true
  )LUA");
        if (!checked(result, "run queries from the real Lua world context") ||
            !GameTest::check(*result == true, "the query receipt completed"))
            return;

        auto& random = test.root().random();
        auto before = random.capture_state();
        auto restore = make_scope_exit([&] { random.restore_state(before); });
        auto shuffled = caller.eval<int>(R"LUA(
            return #world.entityQuery({32, 32}, 20, {order = "random"})
                 + #world.entityQuery({32, 32}, 20, {order = "random", includedTypes = {}})
        )LUA");
        if (!checked(shuffled, "shuffle matching and empty entity lists"))
            return;
        auto after = random.capture_state();
        random.restore_state(before);
        auto counted = caller.eval<int>(R"LUA(
            return world.entityQueryCount({32, 32}, 20, {order = "random"})
                 + world.entityQueryCount({32, 32}, 20, {order = "random", includedTypes = {}})
        )LUA");
        if (checked(counted, "count the same randomly ordered queries"))
            GameTest::check(*shuffled == 3 && *counted == *shuffled && random.capture_state() == after,
                            "counts preserve the world random stream even on an empty shuffle");
    });

const GameTestRegistration WORLD_QUERY_PARALLEL_GEOMETRY(
    "StagehandLua", "WorldEntityQueriesParallelizeWithValueSnapshots", [](GameTest& test) {
        auto world = make_server(test.root());
        if (!checked(world, "create the parallel query world"))
            return;
        auto close =
            make_scope_exit([&] { checked((*world)->close(), "close the parallel query world"); });

        constexpr std::size_t COLUMNS = 16;
        // Cross a full count window with a partial tail and repeated nearest keys.
        constexpr std::size_t ROWS = 33;
        constexpr std::size_t TARGET_COUNT = COLUMNS * ROWS;
        constexpr std::array<std::size_t, 4> SCRIPTED_PROBES{0, 37, 128, 255};
        std::vector<std::shared_ptr<Stagehand>> targets;
        targets.reserve(TARGET_COUNT);
        auto removeTargets = make_scope_exit([&] {
            for (auto const& target : targets) {
                if (!target->in_world())
                    continue;
                auto id = target->entity_id();
                if ((*world)->entity(id))
                    checked((*world)->remove_entity(id, false), "remove the parallel query target");
            }
        });
        for (std::size_t i = 0; i < TARGET_COUNT; ++i) {
            Vec2F position(10.0f + 6.0f * static_cast<float>(i % COLUMNS),
                           20.0f + 6.0f * static_cast<float>((i / COLUMNS) % 16));
            auto target =
                Stagehand::create(test.root(),
                                  JsonObject{{"type", "ParallelQueryTarget"},
                                             {"position",
                                              JsonArray{static_cast<double>(position[0]),
                                                        static_cast<double>(position[1])}},
                                             {"scripts", JsonArray{}}});
            if (!checked(target, "create a parallel query target") ||
                !checked((*world)->add_entity(*target), "add the parallel query target"))
                return;
            targets.push_back(std::move(*target));
        }
        for (auto index : SCRIPTED_PROBES) {
            if (!checked(targets[index]->eval_script(R"LUA(
                  function parallelProbe()
                    local trace = world.getProperty("parallelTrace", "")
                    world.setProperty("parallelTrace", trace .. stagehand.id() .. ";")
                    return "matched"
                  end
                )LUA"),
                         "install a parallel query probe"))
                return;
        }

        auto geometry = (*world)->geometry();
        Vec2F const center(55.0f, 65.0f);
        auto circleCandidates = (*world)->query<Stagehand>(RectF(20.0f, 30.0f, 90.0f, 100.0f));
        if (!checked(circleCandidates, "query reference collision-area candidates"))
            return;
        List<EntityId> expectedCircle;
        for (auto const& entity : *circleCandidates) {
            auto area = entity->collision_area();
            if (area.is_null())
                area = entity->meta_bound_box();
            area.translate(entity->position());
            auto matches = geometry.rect_intersects_circle(area, center, 35.0f);
            if (!checked(matches, "compute a reference collision-area circle match"))
                return;
            if (*matches)
                expectedCircle.push_back(entity->entity_id());
        }

        auto candidates = (*world)->query<Stagehand>(RectF(0.0f, 10.0f, 110.0f, 120.0f));
        if (!checked(candidates, "query reference broad-phase candidates"))
            return;
        List<std::shared_ptr<Stagehand>> nearestEntities;
        for (auto const& entity : *candidates) {
            if (geometry.diff(center, entity->position()).magnitude() <= 55.0f)
                nearestEntities.push_back(entity);
        }
        sort_by_key(nearestEntities,
                    [&geometry, center](std::shared_ptr<Stagehand> const& entity) -> float {
                        return geometry.diff(entity->position(), center).magnitude();
                    });
        List<EntityId> expectedNearest;
        for (auto const& entity : nearestEntities)
            expectedNearest.push_back(entity->entity_id());

        std::array<EntityId, SCRIPTED_PROBES.size()> probeIds{};
        for (std::size_t i = 0; i < SCRIPTED_PROBES.size(); ++i)
            probeIds[i] = targets[SCRIPTED_PROBES[i]]->entity_id();
        auto isProbe = [&](EntityId id) {
            return std::ranges::find(probeIds, id) != probeIds.end();
        };
        String expectedTrace;
        List<std::shared_ptr<Stagehand>> probeEntities;
        for (auto const& entity : *candidates) {
            auto id = entity->entity_id();
            if (!isProbe(id))
                continue;
            expectedTrace += std::to_string(id);
            expectedTrace += ";";
            if (geometry.diff(center, entity->position()).magnitude() <= 55.0f)
                probeEntities.push_back(entity);
        }
        sort_by_key(probeEntities,
                    [&geometry, center](std::shared_ptr<Stagehand> const& entity) -> float {
                        return geometry.diff(entity->position(), center).magnitude();
                    });
        List<EntityId> expectedCallbacks;
        for (auto const& entity : probeEntities)
            expectedCallbacks.push_back(entity->entity_id());

        LuaStoredEntityScript caller(test.root());
        auto cleanup =
            make_scope_exit([&] { checked(caller.uninit(), "retire the parallel query caller"); });
        if (!checked(caller.init(**world), "attach the parallel query caller"))
            return;
        auto result = caller.eval<Json>(R"LUA(
            assert(#world.visibleToPlayers({}) == 0)
            local seen = world.visibleToPlayers({{1,2,3,4}, {10,20,30,40}})
            assert(#seen == 2 and seen[1] == false and seen[2] == false)
            local types = {"stagehand"}
            local circle = world.entityQuery({55, 65}, 35,
              {includedTypes = types, boundMode = "CollisionArea"})
            local nearest = world.entityQuery({55, 65}, 55,
              {includedTypes = types, boundMode = "Position", order = "nearest"})
            assert(world.entityQueryCount({55, 65}, 35,
              {includedTypes = types, boundMode = "CollisionArea"}) == #circle)
            assert(world.entityQueryCount({55, 65}, 55,
              {includedTypes = types, boundMode = "Position", order = "nearest"}) == #nearest)
            world.setProperty("parallelTrace", "")
            local callbacks = world.entityQuery({55, 65}, 55,
              {includedTypes = types, boundMode = "Position", order = "nearest",
               callScript = "parallelProbe", callScriptArgs = {},
               callScriptResult = "matched"})
            return table.concat(circle, ",") .. "|" .. table.concat(nearest, ",") .. "|" ..
                   table.concat(callbacks, ",") .. "|" ..
                   world.getProperty("parallelTrace", "")
          )LUA");
        if (!checked(result, "run the parallel-sized entity queries") ||
            !GameTest::check(result->has_value(), "the parallel query returns a Lua receipt"))
            return;

        auto joinIds = [](auto const& ids) {
            String joined;
            bool first = true;
            for (auto id : ids) {
                if (!first)
                    joined += ",";
                first = false;
                joined += std::to_string(id);
            }
            return joined;
        };
        String expected;
        expected += joinIds(expectedCircle);
        expected += "|";
        expected += joinIds(expectedNearest);
        expected += "|";
        expected += joinIds(expectedCallbacks);
        expected += "|";
        expected += expectedTrace;
        GameTest::check(**result == Json(expected),
                        "parallel geometry, nearest ties and owner script callbacks match serial");
    });

const GameTestRegistration WORLD_CALLBACK_PERMISSIONS(
    "StagehandLua", "WorldCallbackGroupsKeepWorkerPermissionsAcrossWorlds", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!checked(directory, "create the private worker directory"))
            return;
        auto remove = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove the worker directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!checked(File::create_directory(overlay), "create the worker asset overlay") ||
            !checked(File::write_file(String(R"LUA(
      function init()
        message.setHandler("capabilities", function()
          local wrote = pcall(function() world.setProperty("permissionProbe", "worker") end)
          return {world.size()[1], world.magnitude({3, 4}), type(world.entityQuery), wrote,
                  type(world.notifyEntities), type(world.supportedTilePositions)}
        end)
      end
    )LUA"),
                                      File::relative_to(overlay, "world-permissions-worker.lua")),
                     "write the real worker Lua script"))
            return;
        auto settings = isolated_settings(test, *directory);
        settings.assetSources.push_back(overlay);
        auto root = Root::create(std::move(settings));
        if (!checked(root, "create the isolated worker root"))
            return;

        LuaStoredEntityScript component(**root);
        for (unsigned width : {128u, 192u}) {
            auto world = make_server(**root, {width, 128});
            if (!checked(world, "open the native worker world"))
                return;
            auto close = make_scope_exit(
                [&] { checked((*world)->close(), "close the native worker world"); });
            auto cleanup =
                make_scope_exit([&] { checked(component.uninit(), "retire the world component"); });
            if (!checked(component.init(**world), "initialize the world component"))
                return;
            auto main = component.eval<Json>(R"LUA(
      world.setProperty("permissionProbe", "main")
      return {world.size()[1], world.magnitude({3, 4}), #world.entityQuery({16, 16}, 2)}
    )LUA");
            if (!checked(main, "use the main world's geometry, query and mutation bindings") ||
                !GameTest::check(*main == Json(JsonArray{width, 5, 0}),
                                 "the main context retains all world bindings"))
                return;
            auto savedSize = component.context()->get_path<LuaFunction>("world.size");
            if (!checked(savedSize, "save a borrowed main-context callback"))
                return;
            auto worker = component.eval<RpcPromise<Json>>(R"LUA(
      local name = threads.create({name = "world-permissions", logMapped = false,
        scripts = {probe = {"/world-permissions-worker.lua"}}})
      return threads.sendMessage(name, "capabilities")
    )LUA");
            if (!checked(worker, "send the permission query to the Lua worker") ||
                !GameTest::check(worker->has_value(), "the worker request returns a real promise"))
                return;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            auto status = (**worker).status();
            while (status && *status == RpcPromiseStatus::Pending &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                status = (**worker).status();
            }
            auto reply = (**worker).result();
            auto marker = (*world)->get_property("permissionProbe", {});
            if (!checked(reply, "receive the Lua worker's capability receipt") ||
                !GameTest::check(*reply == Json(JsonArray{width, 5, "nil", false, "nil", "nil"}),
                                 "the worker uses current-world geometry without query or write "
                                 "permissions") ||
                !checked(marker, "read the persisted world marker") ||
                !GameTest::check(*marker == Json("main"), "the worker did not mutate the world") ||
                !checked(component.uninit(), "shut down the active world component"))
                return;
            cleanup.release();
            auto expired = savedSize->invoke<Vec2U>();
            GameTest::check(!expired && std::string_view(expired.error().what())
                                            .contains("Lua callback scope is retired"),
                            "a saved world callback cannot survive session retirement");
        }
    });

const GameTestRegistration STAGEHAND_STORES(
    "StagehandPersistence", "DiskUsesLiveStateAndClientPacketPublishesFirstNetState",
    [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!checked(directory, "create a private client storage directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove client storage"); });
        auto isolatedRoot = Root::create(isolated_settings(test, *directory));
        if (!checked(isolatedRoot, "create isolated replication test root"))
            return;
        auto& root = **isolatedRoot;
        struct ReplacementDiagnostics final : LogSink {
            ReplacementDiagnostics() {
                set_level(LogLevel::Error);
            }
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message.contains("duplicate entity id 16319"))
                    ++replacements;
                else
                    GameTest::check(false, message);
                return {};
            }
            std::atomic<unsigned> replacements = 0;
        };
        auto diagnostics = std::make_shared<ReplacementDiagnostics>();
        root.logger().add_sink(diagnostics);
        auto server = make_server(root);
        if (!checked(server, "open the authoritative world"))
            return;
        auto closeServer =
            make_scope_exit([&] { checked((*server)->close(), "close the authoritative world"); });
        auto universe = UniverseClient::create(root, {}, {}, *directory);
        if (!checked(universe, "start the headless universe client"))
            return;
        auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID, **universe);
        if (!checked(client, "open the native client world"))
            return;
        auto closeClient =
            make_scope_exit([&] { checked((*client)->close(), "close the client world"); });
        auto accepted = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                              SpawnTargetPosition(Vec2F(31, 42)), true);
        if (!checked(accepted, "accept the client") ||
            !GameTest::check(*accepted, "client has a spawn target"))
            return;
        auto start = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        if (!checked(start, "read the world-start packets") ||
            !checked((*client)->handle_incoming_packets(*start), "join the native client world") ||
            !checked((*server)->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                        (*client)->get_outgoing_packets()),
                     "acknowledge the world start"))
            return;

        Json const unknown = JsonObject{{"schema", JsonArray{1, "future", false}}};
        Json const config = JsonObject{{"type", "StoreProbe"},
                                       {"uniqueId", "stagehand-construction"},
                                       {"position", JsonArray{24, 32}},
                                       {"broadcastArea", JsonArray{-2, -1, 3, 4}},
                                       {"scripts", JsonArray{}},
                                       {"scriptStorage", JsonObject{{"counter", 3}}},
                                       {"futureProperty", unknown}};
        auto master = Stagehand::create(root, config);
        auto factory = root.content().get<EntityFactory>();
        constexpr EntityId ID = 16319;
        if (!checked(factory, "load the entity factory") ||
            !checked(master, "create Stagehand from construction config") ||
            !checked((*server)->add_entity(*master, ID), "publish the Stagehand master"))
            return;
        auto release = make_scope_exit(
            [&] { checked((*server)->remove_entity(ID, false), "detach the Stagehand master"); });
        (*master)->set_position({40.5f, 48.25f});
        (*master)->set_unique_id(String("stagehand-live"));
        if (!checked((*master)->eval_script("storage.counter = storage.counter + 4"),
                     "mutate active Lua storage"))
            return;

        auto disk = (*factory)->disk_store_entity(*master);
        if (!checked(disk, "store the active entity through the disk factory"))
            return;
        GameTest::check(disk->get("position") == Json(JsonArray{40.5, 48.25}) &&
                            disk->get("uniqueId") == Json("stagehand-live") &&
                            disk->get("scriptStorage") == Json(JsonObject{{"counter", 7}}) &&
                            disk->get("futureProperty") == unknown,
                        "disk snapshot combines the live identity, position and Lua storage with "
                        "unknown config keys");
        auto restored = (*factory)->disk_load_entity(EntityType::Stagehand, *disk);
        if (!checked(restored, "restore the disk entity"))
            return;
        GameTest::
            check((*restored)->position() == (*master)->position() &&
                      (*restored)->unique_id() == (*master)->unique_id() &&
                      (*factory)->disk_store_entity(*restored) == *disk,
                  "disk load immediately restores the live state and round-trips unknown fields");

        auto store = (*factory)->net_store_entity(*master);
        auto firstState = (*master)->write_net_state();
        if (!checked(store, "encode the creation config") ||
            !checked(firstState, "encode the authoritative first state"))
            return;
        GameTest::check(DataStreamBuffer::deserialize<Json>(store->span()) == config,
                        "wire creation data contains the original config verbatim");
        auto checkFirstState = [&](ByteArray const& bytes, NetCompatibilityRules rules) {
            DataStreamBuffer legacyLayout;
            legacyLayout.set_stream_compatibility_version(rules);
            if (checked((legacyLayout << true << 40.5f << 48.25f
                                      << std::optional<String>("stagehand-live")),
                        "encode the established full-state marker, X, Y and optional ID"))
                GameTest::check(bytes == legacyLayout.data(),
                                "first-state wire field order and encoding are unchanged");
        };
        checkFirstState(firstState->first, {});
        constexpr NetCompatibilityRules LEGACY_RULES(LEGACY_VERSION);
        auto legacyState = (*master)->write_net_state(0, LEGACY_RULES);
        if (!checked(legacyState, "encode the first state with legacy compatibility rules"))
            return;
        checkFirstState(legacyState->first, LEGACY_RULES);
        auto beforeFirstState = (*factory)->net_load_entity(EntityType::Stagehand, *store);
        if (!checked(beforeFirstState, "decode creation config without the first state"))
            return;
        GameTest::
            check((*beforeFirstState)->position() == Vec2F(24, 32) &&
                      !(*beforeFirstState)->unique_id(),
                  "wire creation does not publish the saved ID before first state is applied");
        if (!checked((*client)->handle_incoming_packets(
                         {std::make_shared<EntityCreatePacket>(EntityType::Stagehand,
                                                               std::move(*store),
                                                               std::move(firstState->first), ID)}),
                     "publish the replica through the real client packet path"))
            return;
        auto replica = as<Stagehand>((*client)->entity(ID));
        if (!GameTest::check(replica && replica->is_slave() &&
                                 replica->position() == (*master)->position() &&
                                 replica->unique_id() == (*master)->unique_id() &&
                                 replica->config_value("futureProperty") == unknown,
                             "client publication installs the live position and identity as a "
                             "slave without discarding unknown config"))
            return;
        auto indexed = (*client)->find_unique_entity("stagehand-live");
        if (!checked(indexed, "resolve the new ID locally without a server round trip"))
            return;
        auto indexedPosition = indexed->result();
        GameTest::check(indexedPosition && *indexedPosition &&
                            **indexedPosition == replica->position(),
                        "first net state is installed before the client indexes the replica by "
                        "unique ID");
        auto slaveScript = replica->eval_script("return true");
        GameTest::check(slaveScript && !*slaveScript,
                        "network slave never initializes its Lua scripts");

        // Tick the installed replica directly to isolate its geometry from other world entities.
        auto& logger = root.spatial_logger();
        auto wasObserved = logger.observed();
        auto restoreLogger = make_scope_exit([&] { logger.set_observed(wasObserved); });
        logger.get_lines("world", true);
        logger.set_observed(false);
        if (!checked(replica->update(0, 0), "tick with no spatial observer"))
            return;
        GameTest::check(logger.get_lines("world", true).empty(),
                        "unobserved replica emits no lines");
        logger.set_observed(true);
        if (!checked((*master)->update(0, 0), "tick the observed server master"))
            return;
        GameTest::check(logger.get_lines("world", true).empty(),
                        "server tick never emits Stagehand debug geometry");
        if (!checked(replica->update(0, 1), "tick the observed replica"))
            return;
        auto lines = logger.get_lines("world", true);
        constexpr Vec2F BOTTOM_LEFT(38.5f, 47.25f), BOTTOM_RIGHT(43.5f, 47.25f);
        constexpr Vec2F TOP_LEFT(38.5f, 52.25f), TOP_RIGHT(43.5f, 52.25f);
        constexpr std::array<std::pair<Vec2F, Vec2F>, 6> EXPECTED{{{BOTTOM_LEFT, BOTTOM_RIGHT},
                                                                   {BOTTOM_RIGHT, TOP_RIGHT},
                                                                   {TOP_RIGHT, TOP_LEFT},
                                                                   {TOP_LEFT, BOTTOM_LEFT},
                                                                   {BOTTOM_LEFT, TOP_RIGHT},
                                                                   {TOP_LEFT, BOTTOM_RIGHT}}};
        GameTest::
            check(lines.size() == EXPECTED.size() &&
                      std::ranges::all_of(EXPECTED,
                                          [&](std::pair<Vec2F, Vec2F> const& endpoints) {
                                              auto const& [a, b] = endpoints;
                                              return std::ranges::
                                                  any_of(lines,
                                                         [&](SpatialLogger::Line const& line) {
                                                             return line.color ==
                                                                        Vec4B(0, 255, 255, 255) &&
                                                                    ((line.begin == a &&
                                                                      line.end == b) ||
                                                                     (line.begin == b &&
                                                                      line.end == a));
                                                         });
                                          }),
                  "observed client produces exactly four translated cyan edges and both diagonals");

        (*master)->set_position({52, 54});
        auto replacementStore = (*master)->net_store({});
        auto replacementState = (*master)->write_net_state(0, {});
        auto unknownMode =
            DataStreamBuffer::serialize(Json(JsonObject{{"clientEntityMode", "unavailable-mode"}}));
        if (!checked(replacementStore, "serialize replacement config") ||
            !checked(replacementState, "serialize replacement state") ||
            !checked(unknownMode, "encode config with an unavailable entity mode"))
            return;
        auto replace = [&](ByteArray const& creation, ByteArray const& state) {
            return (*client)->handle_incoming_packets(
                {std::make_shared<EntityCreatePacket>(EntityType::Stagehand, creation, state, ID)});
        };
        auto unchanged = [&] {
            return (*client)->entity(ID) == replica && replica->in_world() &&
                   replica->position() == Vec2F(40.5f, 48.25f);
        };
        auto unavailable = replace(*unknownMode, replacementState->first);
        if (!GameTest::check(!unavailable && unchanged(),
                             "an unavailable creation config leaves the existing replica attached"))
            return;
        auto checkOrigin = [&](StarException const& error, std::string_view stage) {
            auto const& origin = error.diagnostic_summary()->entity;
            GameTest::check(origin && origin->type == "stagehand" && origin->id == ID &&
                                origin->stage == stage && origin->mode == "Slave" &&
                                !origin->position && origin->uniqueId.empty(),
                            "report the incoming packet without borrowing the old replica's state");
        };
        checkOrigin(unavailable.error(), "netLoad");
        auto partialState = replacementState->first;
        if (!GameTest::check(partialState.size() > 1, "first state contains a payload"))
            return;
        partialState.resize(partialState.size() - 1);
        auto incomplete = replace(*replacementStore, partialState);
        if (!GameTest::check(!incomplete && unchanged(),
                             "an incomplete first state leaves the existing replica attached"))
            return;
        checkOrigin(incomplete.error(), "firstNetState");
        if (!checked(replace(*replacementStore, replacementState->first),
                     "apply the complete replacement"))
            return;
        auto successor = (*client)->entity(ID);
        GameTest::check(successor && successor != replica && !replica->in_world() &&
                            successor->position() == (*master)->position() &&
                            successor->unique_id() == (*master)->unique_id(),
                        "a complete replacement takes over the ID and first state");
        GameTest::check(diagnostics->replacements.load() == 1,
                        "only the decoded replacement reaches duplicate-ID removal");
    });

const GameTestRegistration STAGEHAND_CATALOG(
    "StagehandCatalog", "CaseSensitiveCatalogMergesOverridesAndReportsAssetContext",
    [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!checked(directory, "create the catalog fixture directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove the catalog fixture directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        auto put = [&](String const& name, String const& contents) {
            return File::write_file(contents, File::relative_to(overlay, name));
        };
        if (!checked(File::create_directory(overlay), "create the isolated catalog overlay") ||
            !checked(put("preload.config", "[]"), "give the isolated catalog no preloads") ||
            !checked(put("_metadata",
                         R"({"name":"stagehand_source","friendlyName":"Stagehand Pack"})"),
                     "identify the defining source") ||
            !checked(
                put("a.stagehand",
                    R"({"type":"CaseProbe","position":[12,34],"meta":{"old":7,"overridden":8}})"),
                "write the upper-case type") ||
            !checked(put("b.stagehand", R"({"type":"caseprobe","position":[21,43]})"),
                     "write the lower-case type") ||
            !checked(put("repair.stagehand", R"({"type":"RepairProbe","position":false})"),
                     "write a type with an invalid spawn field"))
            return;
        auto settings = isolated_settings(test, *directory);
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        auto root = Root::create(std::move(settings));
        if (!checked(root, "open the isolated catalog root"))
            return;
        auto catalog = (*root)->content().get<StagehandDatabase>();
        if (!checked(catalog, "load case-distinct Stagehand types"))
            return;
        auto upper = (*catalog)->create_stagehand("CaseProbe", Json());
        auto empty = (*catalog)->create_stagehand("CaseProbe", JsonObject{});
        auto lower = (*catalog)->create_stagehand("caseprobe");
        auto merged =
            (*catalog)->create_stagehand("CaseProbe",
                                         JsonObject{{"position", JsonArray{56, 78}},
                                                    {"type", "caseprobe"},
                                                    {"meta", JsonObject{{"overridden", 9}}},
                                                    {"extra", true}});
        if (!checked(upper, "create with null overrides") ||
            !checked(empty, "create with empty object overrides") ||
            !checked(lower, "create the lower-case type") ||
            !checked(merged, "create with actual overrides"))
            return;
        auto defaultConfig = (*upper)->disk_store();
        GameTest::check(defaultConfig && (*empty)->disk_store() == *defaultConfig &&
                            (*upper)->position() == Vec2F(12, 34) &&
                            (*upper)->type_name() == String("CaseProbe") &&
                            (*lower)->type_name() == String("caseprobe") &&
                            (*lower)->position() == Vec2F(21, 43),
                        "null and empty overrides agree, while the case-distinct types retain "
                        "their configs");
        GameTest::check((*merged)->position() == Vec2F(56, 78) &&
                            (*merged)->config_value("meta") ==
                                Json(JsonObject{{"old", 7}, {"overridden", 9}}) &&
                            (*merged)->config_value("extra") == Json(true) &&
                            (*upper)->config_value("meta.overridden") == Json(8),
                        "overrides merge nested values without mutating the base catalog entries");
        GameTest::check((*merged)->type_name() == String("caseprobe") &&
                            (*merged)->config_value("meta.old") == Json(7),
                        "a type override changes the entity's reported type without replacing its "
                        "requested catalog definition");
        auto error =
            with_entity_context(EntityException("stagehand probe", false), **merged, "update");
        auto const& origin = error.diagnostic_summary()->entity;
        GameTest::check(origin && origin->name == "caseprobe" &&
                            origin->configPath == "/a.stagehand" &&
                            origin->configProvider.contains("Stagehand Pack") &&
                            origin->configProvider.contains("stagehand_source"),
                        "the effective type does not redirect the original config provider");
        auto restored = Stagehand::create(**root, *defaultConfig);
        if (!checked(restored, "restore an inline stagehand config"))
            return;
        auto inlineError =
            with_entity_context(EntityException("inline", false), **restored, "update");
        GameTest::check(inlineError.diagnostic_summary()->entity->configPath.empty(),
                        "a type spelling alone cannot establish a saved stagehand's provider");

        auto unknown = (*catalog)->create_stagehand("CASEPROBE");
        GameTest::check(!unknown && unknown.error().is<MapException>() &&
                            unknown.error().what().contains("stagehand type 'CASEPROBE'") &&
                            unknown.error().what().contains("not found"),
                        "an unknown exact spelling reports the requested type and retains the map "
                        "lookup cause");

        auto unrepaired = (*catalog)->create_stagehand("RepairProbe");
        auto repaired = (*catalog)->create_stagehand("RepairProbe",
                                                     JsonObject{{"position", JsonArray{63, 74}}});
        GameTest::check(!unrepaired && unrepaired.error().is<JsonException>(),
                        "invalid catalog fields fail if not repaired");
        if (checked(repaired, "spawn after repairing the invalid base field with an override"))
            GameTest::check((*repaired)->position() == Vec2F(63, 74),
                            "only the merged configuration is validated for spawning");

        Json const invalidOverrides = JsonObject{{"type", "caseprobe"}, {"uniqueId", false}};
        auto rejected = (*catalog)->create_stagehand("CaseProbe", invalidOverrides);
        auto direct = Stagehand::create(**root, invalidOverrides);
        GameTest::check(!rejected && !direct && rejected.error().is<JsonException>() &&
                            rejected.error().what().contains("requested type 'CaseProbe'") &&
                            rejected.error().what().contains(direct.error().what()) &&
                            rejected.error().diagnostic_summary()->asset.empty() &&
                            !rejected.error().what().contains(".stagehand"),
                        "invalid caller overrides report the requested type and JSON cause, not "
                        "asset provenance");

        auto assets = (*root)->assets();
        if (!checked(assets, "open catalog assets"))
            return;
        auto paths = (*assets)->scan_extension("stagehand");
        if (!checked(paths, "find catalog scan order") ||
            !GameTest::check(paths->get().size() == 3, "fixture has exactly three definitions"))
            return;
        auto secondPath = std::next(paths->get().begin())->string();
        String secondFile(secondPath.utf8().substr(1));
        if (!checked(put("a.stagehand", R"({"type":"RepeatedProbe"})"),
                     "replace the first definition") ||
            !checked(put("b.stagehand", R"({"type":"RepeatedProbe"})"),
                     "replace the second definition") ||
            !checked(put("repair.stagehand", R"({"type":"RepeatedProbe"})"),
                     "replace the repair definition"))
            return;
        auto duplicate = (*root)->reload();
        GameTest::check((*root)->content().get<StagehandDatabase>() == *catalog,
                        "a duplicate cannot displace the live stagehand catalog");
        GameTest::
            check(!duplicate && duplicate.error().is<StagehandDatabaseException>() &&
                      Star::print_exception(duplicate.error(), false).contains("RepeatedProbe") &&
                      duplicate.error().diagnostic_summary()->asset == secondPath.utf8(),
                  "duplicate error names the type and identifies the second asset in scan order");
        if (!checked(put(secondFile, R"({"type":false})"),
                     "replace the duplicate with invalid data"))
            return;
        auto invalid = (*root)->reload();
        GameTest::check(!invalid && invalid.error().is<StagehandDatabaseException>() &&
                            invalid.error().diagnostic_summary()->asset == secondPath.utf8(),
                        "malformed catalog type preserves source-path context");
    });

}  // namespace
