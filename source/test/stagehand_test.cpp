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
import star.lua_game_converters;
import star.lua_root;
import star.map;
import star.message_types;
import star.net_compatibility;
import star.net_packets;
import star.root;
import star.rpc_promise;
import star.stagehand;
import star.stagehand_database;
import star.string;
import star.universe_client;
import star.vector;
import star.warping;
import star.world_client;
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
    auto settings = test.rootSettings();
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logFile = {};
    settings.logDirectory = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    return settings;
}

std::expected<std::shared_ptr<WorldServer>, StarException> make_server(Root& root,
                                                                       Vec2U size = {128, 128}) {
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return WorldServer::create(root, size, *storage);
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

const GameTestRegistration stagehand_sessions(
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
        auto close_first =
            make_scope_exit([&] { checked((*first)->close(), "close the first native world"); });
        auto second = make_server(**root, {192, 128});
        if (!checked(second, "open the second native world"))
            return;
        auto close_second =
            make_scope_exit([&] { checked((*second)->close(), "close the second native world"); });
        auto stagehand =
            Stagehand::create(**root,
                              JsonObject{{"type", "LifecycleProbe"},
                                         {"marker", "asset-parameter"},
                                         {"position", JsonArray{24, 32}},
                                         {"scripts", JsonArray{"/stagehand-lifecycle.lua"}}});
        if (!checked(stagehand, "construct the scripted Stagehand"))
            return;

        constexpr EntityId first_id = 11;
        constexpr EntityId second_id = 21;
        unsigned detach_calls = 0;
        auto remove = make_scope_exit([&] {
            checked((*first)->remove_entity(first_id, false),
                    "release the first Stagehand membership");
            checked((*second)->remove_entity(second_id, false),
                    "release the second Stagehand membership");
        });
        if (!checked((*first)->add_entity(*stagehand, first_id), "enter the first world"))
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
            !check_shutdown(**stagehand, 2, 1, first_id, 128) ||
            !checked((*first)->remove_entity(first_id, false), "leave the first world"))
            return;
        auto detached = (*stagehand)->call_script("getBehavior", {});
        if (!checked(detached, "query the retired session") ||
            !GameTest::check(!(*stagehand)->in_world() && reloaded->expired() && !*detached,
                             "leaving retires the reloaded session") ||
            !check_shutdown(**stagehand, 2, 2, first_id, 128))
            return;

        // A real WorldServer removal reenters Stagehand while Lua is on the stack.
        LuaCallbacks probe;
        if (!checked(probe.register_callback("detach",
                                             [&]() {
                                                 ++detach_calls;
                                                 return (*second)->remove_entity(second_id, false);
                                             }),
                     "install the native reentrant removal probe"))
            return;
        (*second)->lua_root()->add_callbacks("testStagehand", probe);
        if (!checked((*second)->add_entity(*stagehand, second_id),
                     "enter the second world with the same Stagehand"))
            return;
        auto next_world = behavior_handle(**stagehand);
        if (!checked(next_world, "obtain the second world's fresh behavior") ||
            !GameTest::check(!next_world->expired(), "entering a new world creates a behavior") ||
            !checked((*stagehand)->eval_script("self.detachDuringReload = true"),
                     "arm removal from the next shutdown hook") ||
            !checked((*second)->lua_root()->restart(),
                     "request a reload that retires the entity reentrantly"))
            return;
        auto retired = (*stagehand)->call_script("getBehavior", {});
        if (!checked(retired, "reach the reentrant shutdown boundary"))
            return;
        GameTest::check(!*retired && detach_calls == 1 && !(*stagehand)->in_world() &&
                            !(*second)->entity(second_id) && next_world->expired(),
                        "reentrant removal finishes once and does not install a new Lua context");
        check_shutdown(**stagehand, 3, 3, second_id, 192);
    });

const GameTestRegistration stagehand_rollback(
    "StagehandLifecycle", "FailedNativeInitializationCanRetry", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!checked(directory, "create the foreign root directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove the foreign root directory"); });
        auto foreign_root = Root::create(isolated_settings(test, *directory));
        if (!checked(foreign_root, "open the foreign root"))
            return;
        auto foreign = make_server(**foreign_root);
        if (!checked(foreign, "open the foreign world"))
            return;
        auto close_foreign =
            make_scope_exit([&] { checked((*foreign)->close(), "close the foreign world"); });
        auto local = make_server(test.root());
        if (!checked(local, "open the owning root's world"))
            return;
        auto close_local =
            make_scope_exit([&] { checked((*local)->close(), "close the local world"); });
        auto stagehand = Stagehand::create(test.root(), JsonObject{{"type", "RollbackProbe"},
                                                                   {"scripts", JsonArray{}}});
        if (!checked(stagehand, "construct the rollback probe"))
            return;
        constexpr EntityId id = 23;
        auto release = make_scope_exit([&] {
            if ((*stagehand)->in_world())
                checked((*stagehand)->uninit(), "detach the direct initialization probe");
        });
        // Call init directly so WorldServer::addEntity cannot perform a second rollback for us.
        auto failed = (*stagehand)->init(**foreign, id, EntityMode::Master);
        if (!GameTest::check(!failed && failed.error().is<LuaComponentException>() &&
                                 std::string_view(failed.error().what()).contains("same Root"),
                             "native setup fails after registering the Stagehand groups") ||
            !GameTest::check(!(*stagehand)->in_world() &&
                                 (*stagehand)->entity_id() == NULL_ENTITY_ID,
                             "partial initialization rolls back the world attachment") ||
            !checked((*stagehand)->init(**local, id, EntityMode::Master),
                     "retry with the owning world and same Stagehand"))
            return;
        auto callbacks = (*stagehand)
                             ->eval_script("return stagehand.id() == entity.id() and "
                                           "type(behavior.behavior) == 'function'");
        GameTest::check(callbacks && *callbacks && **callbacks == LuaValue(true),
                        "retry restores the native callback groups");
    });

const GameTestRegistration stagehand_config(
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

        auto invalid_null_scripts =
            Stagehand::create(test.root(), JsonObject{{"type", "ConfigProbe"},
                                                      {"scripts", Json()},
                                                      {"scriptDelta", -1}});
        GameTest::check(!invalid_null_scripts && invalid_null_scripts.error().is<JsonException>() &&
                            invalid_null_scripts.error().what().contains("scriptDelta"),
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
        auto bad_mode = Stagehand::create(test.root(), invalid);
        GameTest::check(!bad_mode && bad_mode.error().is<MapException>() &&
                            bad_mode.error().what().contains("UnknownClientMode"),
                        "an unrecognized client mode fails before geometry and script validation");
    });

const GameTestRegistration stagehand_delta(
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
        auto stop_scriptless = make_scope_exit(
            [&] { checked((*scriptless)->uninit(), "detach the scriptless Stagehand"); });
        auto inactive = (*scriptless)->eval_script("return true");
        auto raw_disk = (*scriptless)->disk_store();
        auto ignored = (*scriptless)->receive_message(SERVER_CONNECTION_ID, "probe", {});
        GameTest::
            check(inactive && !*inactive && ignored && !*ignored && raw_disk &&
                      raw_disk->get("scriptStorage") == Json("raw value"),
                  "absent scripts create no Lua context or handlers and preserve raw storage");

        {
            auto null_scripts =
                Stagehand::create(test.root(),
                                  JsonObject{{"type", "NullScriptsProbe"},
                                             {"scripts", Json()},
                                             {"scriptStorage", JsonObject{{"probe", true}}}});
            if (!checked(null_scripts, "construct Stagehand with null scripts") ||
                !checked((*null_scripts)->init(**world, 16, EntityMode::Master),
                         "initialize the context for null scripts"))
                return;
            auto stop = make_scope_exit(
                [&] { checked((*null_scripts)->uninit(), "detach the null-script Stagehand"); });
            auto initialized = (*null_scripts)->eval_script("return storage.probe");
            GameTest::check(initialized && *initialized && **initialized == LuaValue(true),
                            "null scripts still start a Lua context with the configured storage");
        }

        constexpr unsigned maximum = std::numeric_limits<unsigned>::max();
        for (Json const& value : std::array<Json, 2>{-1, std::uint64_t{maximum} + 1}) {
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
        for (unsigned delta : {0u, 2u, maximum}) {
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
            constexpr float tick_dt = 0.25f;
            for (std::uint64_t step = 0; step != 3; ++step)
                if (!checked((*active)->update(tick_dt, step), "run one Stagehand tick"))
                    return;
            auto response_from_tick = queued->result();
            GameTest::
                check(response_from_tick && *response_from_tick &&
                          **response_from_tick == Json(JsonArray{"fixture-worker", "probe", 19}),
                      "the zero, normal and maximum cadences all drain queued thread messages");
            auto saved = (*active)->disk_store();
            // The native update callback receives a float; UINT_MAX rounds before scaling.
            auto expected_dt = delta == 0
                                   ? Json()
                                   : Json(static_cast<double>(tick_dt * static_cast<float>(delta)));
            GameTest::
                check(saved &&
                          saved->query("scriptStorage.updates") == Json(delta == 0   ? 0
                                                                        : delta == 2 ? 2
                                                                                     : 1) &&
                          saved->query("scriptStorage.lastDt", Json()) == expected_dt,
                      "periodic update runs on the configured ticks and receives the scaled dt");
        }
    });

const GameTestRegistration stagehand_stores(
    "StagehandPersistence", "DiskUsesLiveStateAndClientPacketPublishesFirstNetState",
    [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!checked(directory, "create a private client storage directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(File::remove_all(*directory), "remove client storage"); });
        auto isolated_root = Root::create(isolated_settings(test, *directory));
        if (!checked(isolated_root, "create isolated replication test root"))
            return;
        auto& root = **isolated_root;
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
        auto close_server =
            make_scope_exit([&] { checked((*server)->close(), "close the authoritative world"); });
        auto universe = UniverseClient::create(root, {}, {}, *directory);
        if (!checked(universe, "start the headless universe client"))
            return;
        auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID, **universe);
        if (!checked(client, "open the native client world"))
            return;
        auto close_client =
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
        auto factory = root.entity_factory();
        constexpr EntityId id = 16319;
        if (!checked(factory, "load the entity factory") ||
            !checked(master, "create Stagehand from construction config") ||
            !checked((*server)->add_entity(*master, id), "publish the Stagehand master"))
            return;
        auto release = make_scope_exit(
            [&] { checked((*server)->remove_entity(id, false), "detach the Stagehand master"); });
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
        auto first_state = (*master)->write_net_state();
        if (!checked(store, "encode the creation config") ||
            !checked(first_state, "encode the authoritative first state"))
            return;
        GameTest::check(DataStreamBuffer::deserialize<Json>(store->span()) == config,
                        "wire creation data contains the original config verbatim");
        auto check_first_state = [&](ByteArray const& bytes, NetCompatibilityRules rules) {
            DataStreamBuffer legacy_layout;
            legacy_layout.set_stream_compatibility_version(rules);
            if (checked((legacy_layout << true << 40.5f << 48.25f
                                       << std::optional<String>("stagehand-live")),
                        "encode the established full-state marker, X, Y and optional ID"))
                GameTest::check(bytes == legacy_layout.data(),
                                "first-state wire field order and encoding are unchanged");
        };
        check_first_state(first_state->first, {});
        constexpr NetCompatibilityRules legacy_rules(LEGACY_VERSION);
        auto legacy_state = (*master)->write_net_state(0, legacy_rules);
        if (!checked(legacy_state, "encode the first state with legacy compatibility rules"))
            return;
        check_first_state(legacy_state->first, legacy_rules);
        auto before_first_state = (*factory)->net_load_entity(EntityType::Stagehand, *store);
        if (!checked(before_first_state, "decode creation config without the first state"))
            return;
        GameTest::
            check((*before_first_state)->position() == Vec2F(24, 32) &&
                      !(*before_first_state)->unique_id(),
                  "wire creation does not publish the saved ID before first state is applied");
        if (!checked((*client)->handle_incoming_packets(
                         {std::make_shared<EntityCreatePacket>(EntityType::Stagehand,
                                                               std::move(*store),
                                                               std::move(first_state->first), id)}),
                     "publish the replica through the real client packet path"))
            return;
        auto replica = as<Stagehand>((*client)->entity(id));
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
        auto indexed_position = indexed->result();
        GameTest::check(indexed_position && *indexed_position &&
                            **indexed_position == replica->position(),
                        "first net state is installed before the client indexes the replica by "
                        "unique ID");
        auto slave_script = replica->eval_script("return true");
        GameTest::check(slave_script && !*slave_script,
                        "network slave never initializes its Lua scripts");

        // Tick the installed replica directly to isolate its geometry from other world entities.
        auto& logger = root.spatial_logger();
        auto was_observed = logger.observed();
        auto restore_logger = make_scope_exit([&] { logger.set_observed(was_observed); });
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
        constexpr Vec2F bottom_left(38.5f, 47.25f), bottom_right(43.5f, 47.25f);
        constexpr Vec2F top_left(38.5f, 52.25f), top_right(43.5f, 52.25f);
        constexpr std::array<std::pair<Vec2F, Vec2F>, 6> expected{{{bottom_left, bottom_right},
                                                                   {bottom_right, top_right},
                                                                   {top_right, top_left},
                                                                   {top_left, bottom_left},
                                                                   {bottom_left, top_right},
                                                                   {top_left, bottom_right}}};
        GameTest::
            check(lines.size() == expected.size() &&
                      std::ranges::all_of(expected,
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
        auto replacement_store = (*master)->net_store({});
        auto replacement_state = (*master)->write_net_state(0, {});
        auto unknown_mode =
            DataStreamBuffer::serialize(Json(JsonObject{{"clientEntityMode", "unavailable-mode"}}));
        if (!checked(replacement_store, "serialize replacement config") ||
            !checked(replacement_state, "serialize replacement state") ||
            !checked(unknown_mode, "encode config with an unavailable entity mode"))
            return;
        auto replace = [&](ByteArray const& creation, ByteArray const& state) {
            return (*client)->handle_incoming_packets(
                {std::make_shared<EntityCreatePacket>(EntityType::Stagehand, creation, state, id)});
        };
        auto unchanged = [&] {
            return (*client)->entity(id) == replica && replica->in_world() &&
                   replica->position() == Vec2F(40.5f, 48.25f);
        };
        if (!GameTest::check(!replace(*unknown_mode, replacement_state->first) && unchanged(),
                             "an unavailable creation config leaves the existing replica attached"))
            return;
        auto partial_state = replacement_state->first;
        if (!GameTest::check(partial_state.size() > 1, "first state contains a payload"))
            return;
        partial_state.resize(partial_state.size() - 1);
        if (!GameTest::check(!replace(*replacement_store, partial_state) && unchanged(),
                             "an incomplete first state leaves the existing replica attached"))
            return;
        if (!checked(replace(*replacement_store, replacement_state->first),
                     "apply the complete replacement"))
            return;
        auto successor = (*client)->entity(id);
        GameTest::check(successor && successor != replica && !replica->in_world() &&
                            successor->position() == (*master)->position() &&
                            successor->unique_id() == (*master)->unique_id(),
                        "a complete replacement takes over the ID and first state");
        GameTest::check(diagnostics->replacements.load() == 1,
                        "only the decoded replacement reaches duplicate-ID removal");
    });

const GameTestRegistration stagehand_catalog(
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
        auto catalog = (*root)->stagehand_database();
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
        auto default_config = (*upper)->disk_store();
        GameTest::check(default_config && (*empty)->disk_store() == *default_config &&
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

        Json const invalid_overrides = JsonObject{{"type", "caseprobe"}, {"uniqueId", false}};
        auto rejected = (*catalog)->create_stagehand("CaseProbe", invalid_overrides);
        auto direct = Stagehand::create(**root, invalid_overrides);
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
        auto second_path = std::next(paths->get().begin())->string();
        String second_file(second_path.utf8().substr(1));
        if (!checked(put("a.stagehand", R"({"type":"RepeatedProbe"})"),
                     "replace the first definition") ||
            !checked(put("b.stagehand", R"({"type":"RepeatedProbe"})"),
                     "replace the second definition") ||
            !checked(put("repair.stagehand", R"({"type":"RepeatedProbe"})"),
                     "replace the repair definition") ||
            !checked((*root)->reload(), "reload the duplicated definitions"))
            return;
        auto duplicate = (*root)->stagehand_database();
        GameTest::
            check(!duplicate && duplicate.error().is<StagehandDatabaseException>() &&
                      Star::print_exception(duplicate.error(), false).contains("RepeatedProbe") &&
                      duplicate.error().diagnostic_summary()->asset == second_path.utf8(),
                  "duplicate error names the type and identifies the second asset in scan order");
        if (!checked(put(second_file, R"({"type":false})"),
                     "replace the duplicate with invalid data") ||
            !checked((*root)->reload(), "reload the malformed definition"))
            return;
        auto invalid = (*root)->stagehand_database();
        GameTest::check(!invalid && invalid.error().is<StagehandDatabaseException>() &&
                            invalid.error().diagnostic_summary()->asset == second_path.utf8(),
                        "malformed catalog type preserves source-path context");
    });

}  // namespace
