#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

import std;
import star.format;
import star.algorithm;
import star.actor_movement_controller;
import star.assets;
import star.behavior_state;
import star.behavior_database;
import star.behavior_lua_bindings;
import star.list;
import star.chat_types;
import star.configuration;
import star.content_runtime;
import star.listener;
import star.collection_database;
import star.casting;
import star.collision_block;
import star.damage;
import star.drawable;
import star.entity;
import star.entity_rendering;
import star.entity_rendering_types;
import star.file;
import star.game_test;
import star.game_types;
import star.generation_profile;
import star.message_types;
import star.humanoid;
import star.json;
import star.json_extra;
import star.input;
import star.input_event;
import star.map;
import star.unicode;
import star.lua;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_converters;
import star.lua_game_converters;
import star.lua_root;
import star.npc;
import star.net_compatibility;
import star.networked_animator;
import star.net_packets;
import star.npc_database;
import star.object;
import star.object_database;
import star.poly;
import star.root;
import star.rpc_promise;
import star.scripted_entity;
import star.scriptable_thread;
import star.stagehand;
import star.string;
import star.status_controller;
import star.status_types;
import star.test_universe;
import star.vector;
import star.thread;
import star.tile_entity;
import star.uuid;
import star.vehicle;
import star.vehicle_database;
import star.warping;
import star.world_client;
import star.world_server;
import star.world_lua_bindings;
import star.logging;

using namespace Star;
namespace Star {
struct SessionPromiseFactory {
    RpcPromise<Json> source;
};

template <>
struct LuaUserDataMethods<SessionPromiseFactory> {
    static std::expected<LuaMethods<SessionPromiseFactory>, StarException> make() {
        LuaMethods<SessionPromiseFactory> methods;
        if (auto registered = methods.register_method("request",
                                                      [](SessionPromiseFactory const& factory) {
                                                          return factory.source;
                                                      });
            !registered)
            return std::unexpected(std::move(registered.error()));
        return methods;
    }
};
}  // namespace Star

namespace {

static_assert(!std::is_copy_constructible_v<LuaMessageScript>);
static_assert(!std::is_move_constructible_v<LuaMessageScript>);
static_assert(!std::is_move_constructible_v<LuaStoredEntityScript>);
static_assert(!std::is_move_constructible_v<LuaActorScript>);
static_assert(!std::is_move_constructible_v<LuaActionScript>);

void expect_no_response(MessageResponseResult response) {
    ASSERT_TRUE(response) << response.error().what();
    EXPECT_FALSE(*response);
}

void expect_response(MessageResponseResult response, Json const& expected) {
    ASSERT_TRUE(response) << response.error().what();
    ASSERT_TRUE(*response);
    ASSERT_TRUE(std::holds_alternative<Json>(**response));
    EXPECT_EQ(std::get<Json>(**response), expected);
}

std::expected<RpcPromise<Json>, std::string> promise_response(MessageResponseResult response) {
    if (!response)
        return std::unexpected(std::string(response.error().what()));
    if (!*response)
        return std::unexpected(std::string("Message returned no response"));
    auto promise = std::get_if<RpcPromise<Json>>(&**response);
    if (!promise)
        return std::unexpected(std::string("Message response is not a promise"));
    return std::move(*promise);
}

void expect_pending(RpcPromise<Json> const& promise) {
    auto finished = promise.finished();
    ASSERT_TRUE(finished) << finished.error().what();
    EXPECT_FALSE(*finished);
}

void expect_promise_failure(RpcPromise<Json> const& promise) {
    auto finished = promise.finished();
    ASSERT_TRUE(finished) << finished.error().what();
    EXPECT_TRUE(*finished);
    auto error = promise.error();
    ASSERT_TRUE(error) << error.error().what();
    ASSERT_TRUE(*error);
}

void expect_promise_status(RpcPromise<Json> const& promise, RpcPromiseStatus expected) {
    auto status = promise.status();
    ASSERT_TRUE(status) << status.error().what();
    EXPECT_EQ(*status, expected);
}

template <typename Function>
auto expect_logged_failure(Function&& function, std::string_view detail,
                           std::initializer_list<std::string_view> context = {}) {
    testing::TestPartResultArray errors;
    auto result = [&] {
        testing::ScopedFakeTestPartResultReporter
            capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                    &errors);
        return std::forward<Function>(function)();
    }();
    EXPECT_EQ(errors.size(), 1);
    for (int i = 0; i < errors.size(); ++i) {
        auto const& error = errors.GetTestPartResult(i);
        EXPECT_EQ(error.type(), testing::TestPartResult::kNonFatalFailure);
        auto message = std::string_view(error.message());
        EXPECT_NE(message.find(detail), std::string_view::npos);
        for (auto field : context)
            EXPECT_NE(message.find(field), std::string_view::npos) << field << " in " << message;
    }
    return result;
}

template <typename Host>
void expect_storage_lifecycle(Root& root, WorldServer& world) {
    Host component(root);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
    JsonObject initial{{"total", 7}, {"saves", 0}};
    ASSERT_TRUE(component.set_script_storage(initial));
    auto beforeInit = component.get_script_storage();
    ASSERT_TRUE(beforeInit) << beforeInit.error().what();
    EXPECT_EQ(*beforeInit, initial);

    // Empty scripts still run the real host's context setup. In particular,
    // storage and self must exist before any script code accesses them.
    ASSERT_TRUE(component.init(world));
    ASSERT_TRUE(component.initialized());
    auto missing = component.template invoke<Json>("missingEntryPoint");
    ASSERT_TRUE(missing) << missing.error().what();
    EXPECT_FALSE(*missing);
    auto missingUpdate = component.template update<Json>(0.25f, 5);
    ASSERT_TRUE(missingUpdate) << missingUpdate.error().what();
    EXPECT_FALSE(*missingUpdate);

    auto defined = component.template eval<bool>(R"LUA(
    self.marker = "old context"
    function update(dt, amount)
      storage.total = storage.total + amount
      storage.lastDt = dt
      return {storage.total, dt}
    end
    function uninit()
      storage.saves = storage.saves + 1
    end
    return storage.total == 7 and storage.saves == 0
  )LUA");
    ASSERT_TRUE(defined) << defined.error().what();
    ASSERT_TRUE(*defined);
    EXPECT_TRUE(**defined);

    auto updated = component.template update<Json>(0.25f, 5);
    ASSERT_TRUE(updated) << updated.error().what();
    ASSERT_TRUE(*updated);
    EXPECT_EQ(**updated, Json(JsonArray{12, 0.25}));
    JsonObject live{{"total", 12}, {"saves", 0}, {"lastDt", 0.25}};
    auto liveStorage = component.get_script_storage();
    ASSERT_TRUE(liveStorage) << liveStorage.error().what();
    EXPECT_EQ(*liveStorage, live);

    // uninit must execute before the storage snapshot and context teardown.
    ASSERT_TRUE(component.uninit());
    EXPECT_FALSE(component.initialized());
    JsonObject saved{{"total", 12}, {"saves", 1}, {"lastDt", 0.25}};
    auto stored = component.get_script_storage();
    ASSERT_TRUE(stored) << stored.error().what();
    EXPECT_EQ(*stored, saved);
    auto stoppedUpdate = component.template update<Json>(0.25f, 5);
    ASSERT_TRUE(stoppedUpdate) << stoppedUpdate.error().what();
    EXPECT_FALSE(*stoppedUpdate);

    ASSERT_TRUE(component.init(world));
    auto restored = component.template eval<bool>(R"LUA(
    return storage.total == 12 and storage.saves == 1 and storage.lastDt == 0.25
      and self.marker == nil and update == nil and uninit == nil
  )LUA");
    ASSERT_TRUE(restored) << restored.error().what();
    ASSERT_TRUE(*restored);
    EXPECT_TRUE(**restored);
    ASSERT_TRUE(component.uninit());
    auto unchanged = component.get_script_storage();
    ASSERT_TRUE(unchanged) << unchanged.error().what();
    EXPECT_EQ(*unchanged, saved);
}

const GameTestRegistration PERSISTENT_STORAGE(
    "LuaComponentLifecycle", "PersistentHostsPreserveStorageAcrossContexts", [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        {
            SCOPED_TRACE("LuaStoredEntityScript");
            expect_storage_lifecycle<LuaStoredEntityScript>(fixture.root(), *world);
        }
        {
            SCOPED_TRACE("LuaActorScript");
            expect_storage_lifecycle<LuaActorScript>(fixture.root(), *world);
        }
        {
            SCOPED_TRACE("LuaActionScript");
            expect_storage_lifecycle<LuaActionScript>(fixture.root(), *world);
        }
    });

const GameTestRegistration EMPTY_OBJECT_SCRIPT(
    "LuaComponentLifecycle", "EmptyObjectKeepsPhaseStorageAndAttachmentCapabilities",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects);
        auto make = [&] {
            return (*objects)->create_object("stoneteleporter", JsonObject{{"scripts", JsonArray{}},
                                                                           {"scriptDelta", 3}});
        };
        auto first = make();
        auto second = make();
        ASSERT_TRUE(first && second);
        ASSERT_TRUE((*first)->init(**world, 11, EntityMode::Master));
        auto stopFirst = make_scope_exit([&] { EXPECT_TRUE((*first)->uninit()); });
        ASSERT_TRUE((*second)->init(**world, 12, EntityMode::Master));
        auto stopSecond = make_scope_exit([&] { EXPECT_TRUE((*second)->uninit()); });
        auto& object = **first;
        expect_no_response(object.receive_message(SERVER_CONNECTION_ID, "probe"));
        ASSERT_TRUE(object.update(0.25f, 1));

        // World startup can add services after dungeon object attachment.
        LuaCallbacks late;
        ASSERT_TRUE(late.register_callback("read", [] { return 42; }));
        auto lua = (*world)->lua_root();
        lua->add_callbacks("late", late);
        auto id = object.call_script("entity.id", {});
        ASSERT_TRUE(id && *id);
        ASSERT_TRUE(std::holds_alternative<LuaInt>(**id));
        EXPECT_EQ(std::get<LuaInt>(**id), 11);
        auto saved = object.eval_script(R"LUA(
            assert(late == nil and script.updateDt() == 0.75)
            assert(world.size()[1] == 128 and config.getParameter("scriptDelta") == 3)
            storage.ticks = 0
            function update(dt) storage.ticks = storage.ticks + dt end
            function uninit() storage.saved = object.name() end
            message.setHandler("probe", function() return storage.ticks end)
            return object.name
        )LUA");
        ASSERT_TRUE(saved && *saved);
        ASSERT_TRUE(std::holds_alternative<LuaFunction>(**saved));
        auto const& name = std::get<LuaFunction>(**saved);
        EXPECT_EQ(name.invoke<String>(), String("stoneteleporter"));
        ASSERT_TRUE(object.update(0.25f, 2));
        ASSERT_TRUE(object.update(0.25f, 3));
        expect_response(object.receive_message(SERVER_CONNECTION_ID, "probe"), Json(0));
        ASSERT_TRUE(object.update(0.25f, 4));
        expect_response(object.receive_message(SERVER_CONNECTION_ID, "probe"), Json(0.75));

        ASSERT_TRUE(lua->restart());
        expect_no_response(object.receive_message(SERVER_CONNECTION_ID, "probe"));
        EXPECT_FALSE(name.invoke<String>());
        auto restored = object.eval_script(R"LUA(
            return storage.saved == "stoneteleporter" and storage.ticks == 0.75 and late.read() == 42
        )LUA");
        ASSERT_TRUE(restored && *restored);
        EXPECT_TRUE(std::holds_alternative<bool>(**restored) && std::get<bool>(**restored));
        // First eval after a root restart sees the replacement, not the old snapshot.
        auto fresh = (*second)->eval_script("return late.read() == 42 and storage.ticks == nil");
        ASSERT_TRUE(fresh && *fresh);
        EXPECT_TRUE(std::holds_alternative<bool>(**fresh) && std::get<bool>(**fresh));
    });

const GameTestRegistration MESSAGE_LIFECYCLE(
    "LuaComponentLifecycle", "MessageArgumentsAndHandlersFollowContextLifetime",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        unsigned calls = 0;
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        LuaCallbacks observer;
        ASSERT_TRUE(observer.register_callback("record", [&] { ++calls; }));
        ASSERT_TRUE(component.add_callbacks("observer", std::move(observer)));
        auto initialized = component.init();
        ASSERT_TRUE(initialized) << initialized.error().what();
        ASSERT_TRUE(*initialized);
        auto defined = component.eval<bool>(R"LUA(
    message.setHandler("legacy", function(name, localMessage, value, tail)
      observer.record()
      return {name, localMessage, value, tail}
    end)
    message.setHandler({name = "localUnnamed", localOnly = true}, function(value)
      observer.record()
      return value * 2
    end)
    message.setHandler({name = "localNamed", localOnly = true, passName = true}, function(name, value)
      observer.record()
      return {name, value}
    end)
    message.setHandler({name = "remoteUnnamed"}, function(localMessage, value)
      observer.record()
      return {localMessage, value}
    end)
    return true
  )LUA");
        ASSERT_TRUE(defined) << defined.error().what();
        ASSERT_TRUE(*defined);
        EXPECT_TRUE(**defined);

        expect_no_response(component.handle_message("localUnnamed", false, {7}));
        EXPECT_EQ(calls, 0u);
        expect_response(component.handle_message("localUnnamed", true, {7}), Json(14));
        expect_response(component.handle_message("localNamed", true, {9}),
                        Json(JsonArray{"localNamed", 9}));
        expect_response(component.handle_message("remoteUnnamed", false, {11}),
                        Json(JsonArray{false, 11}));
        expect_response(component.handle_message("legacy", true, {13, "tail"}),
                        Json(JsonArray{"legacy", true, 13, "tail"}));
        EXPECT_EQ(calls, 4u);

        ASSERT_TRUE(component.uninit());
        expect_no_response(component.handle_message("legacy", true, {13, "tail"}));
        EXPECT_EQ(calls, 4u);
        auto reinitialized = component.init();
        ASSERT_TRUE(reinitialized) << reinitialized.error().what();
        ASSERT_TRUE(*reinitialized);
        // Checking after reinit catches retained LuaFunction handlers; checking only
        // while uninitialized would merely exercise the initialized() guard.
        for (std::string_view name : {"legacy", "localUnnamed", "localNamed", "remoteUnnamed"})
            expect_no_response(component.handle_message(name, true, {17, "unused"}));
        EXPECT_EQ(calls, 4u);
        auto registered = component.eval<bool>(R"LUA(
    message.setHandler({name = "replacement", localOnly = true}, function(value)
      observer.record()
      return value
    end)
    return true
  )LUA");
        ASSERT_TRUE(registered) << registered.error().what();
        ASSERT_TRUE(*registered);
        EXPECT_TRUE(**registered);
        expect_response(component.handle_message("replacement", true, {19}), Json(19));
        EXPECT_EQ(calls, 5u);
    });

const GameTestRegistration THREAD_MESSAGES(
    "LuaComponentLifecycle", "ThreadPromisesSettleOnUpdateUninitAndDestruction",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        std::optional<RpcPromise<Json>> destroyed;
        {
            // Heap ownership fixes callback targets' addresses through queue teardown.
            auto component = std::make_unique<LuaMessageScript>(fixture.root());
            ASSERT_TRUE(component->set_lua_root(*luaRoot));
            auto initialized = component->init();
            ASSERT_TRUE(initialized) << initialized.error().what();
            ASSERT_TRUE(*initialized);
            auto defined = component->eval<bool>(R"LUA(
      threads.setMessageHandler("echo", function(origin, name, value)
        return {origin, name, value}
      end)
      threads.setMessageHandler("once", function(origin, name, value)
        threads.setMessageHandler(name, nil)
        return {origin, value}
      end)
      return true
    )LUA");
            ASSERT_TRUE(defined) << defined.error().what();
            ASSERT_TRUE(*defined);
            EXPECT_TRUE(**defined);
            auto handled = component->thread_pass_message("worker", "echo", {23});
            auto missing = component->thread_pass_message("worker", "missing", {});
            auto once = component->thread_pass_message("first", "once", {37});
            auto removed = component->thread_pass_message("second", "once", {41});
            expect_pending(handled);
            expect_pending(missing);
            auto updated = component->update<Json>();
            ASSERT_TRUE(updated) << updated.error().what();
            EXPECT_FALSE(*updated);
            auto result = handled.result();
            ASSERT_TRUE(result) << result.error().what();
            ASSERT_TRUE(*result);
            EXPECT_EQ(**result, Json(JsonArray{"worker", "echo", 23}));
            expect_promise_failure(missing);
            auto first = once.result();
            ASSERT_TRUE(first && *first);
            EXPECT_EQ(**first, (Json(JsonArray{"first", 37})));
            expect_promise_status(removed, RpcPromiseStatus::Failed);
            auto missingHandler = removed.error();
            ASSERT_TRUE(missingHandler && *missingHandler);
            EXPECT_EQ(**missingHandler, "Message not handled");

            auto pending = component->thread_pass_message("worker", "echo", {29});
            expect_pending(pending);
            ASSERT_TRUE(component->uninit());
            expect_promise_failure(pending);
            auto reinitialized = component->init();
            ASSERT_TRUE(reinitialized) << reinitialized.error().what();
            ASSERT_TRUE(*reinitialized);
            auto oldHandler = component->thread_pass_message("worker", "echo", {31});
            auto afterReinit = component->update<Json>();
            ASSERT_TRUE(afterReinit) << afterReinit.error().what();
            EXPECT_FALSE(*afterReinit);
            expect_promise_failure(oldHandler);
            destroyed.emplace(component->thread_pass_message("worker", "echo", {37}));
            expect_pending(*destroyed);
        }
        ASSERT_TRUE(destroyed);
        expect_promise_failure(*destroyed);
    });

const GameTestRegistration SCRIPT_OPERATION_ORIGIN(
    "LuaComponentLifecycle", "NestedCallsAndDeferredSpawnsKeepTheInitiatingPlayer",
    [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto created = WorldServer::create(fixture.root(), Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_EQ(world.add_client(1, SpawnTargetPosition(Vec2F{32, 32}), true), true);
        auto session = world.connection_origin(1);
        auto first = session.for_player(-1);
        auto second = session.for_player(-2);
        auto add = [&](EntityId id, OperationOrigin origin) {
            OperationScope creation(world, origin);
            auto stagehand =
                Stagehand::create(fixture.root(), JsonObject{{"type", "Relay"},
                                                             {"position", JsonArray{32, 32}},
                                                             {"scripts", JsonArray{}}});
            ASSERT_TRUE(stagehand);
            ASSERT_TRUE(world.add_entity(*stagehand, id));
        };
        add(11, first);
        add(12, second);
        auto caller = world.entity(11);
        auto relay = as<Stagehand>(world.entity(12));
        ASSERT_TRUE(caller && relay);
        ASSERT_TRUE(relay->eval_script(R"LUA(
          function drop()
            return world.spawnItem("dirtmaterial", {32, 32})
          end
        )LUA"));
        LuaStoredEntityScript script(fixture.root());
        auto stop = make_scope_exit([&] { EXPECT_TRUE(script.uninit()); });
        ASSERT_TRUE(script.init(world, *caller));
        auto request = RpcPromise<Json>::make_pair();
        ASSERT_TRUE(script.context()->set("request", request.first));
        auto installed = script.eval<LuaValue>(R"LUA(
          local function drop() return world.callScriptedEntity(12, "drop") end
          immediate = drop()
          script.onCompletion(request, function() delayed = drop() end)
          threads.setMessageHandler("give", function() queued = drop() end)
        )LUA");
        ASSERT_TRUE(installed) << installed.error().what();
        auto checkDrop = [&](String const& variable, OperationOrigin const& expected) {
            auto id = script.eval<EntityId>("return " + variable);
            ASSERT_TRUE(id && *id);
            auto drop = world.entity(**id);
            ASSERT_TRUE(drop);
            EXPECT_EQ(drop->operation_origin(), expected);
        };
        checkDrop("immediate", first);
        {
            OperationScope sender(world, second);
            std::jthread worker([context = OperationScope::capture(), &script, &request] {
                OperationScope dispatch(context);
                (void)script.thread_pass_message("worker", "give", {});
                EXPECT_TRUE(request.second.fulfill(Json(true)));
            });
        }
        {
            OperationScope other(world, OperationOrigin::client(2));
            auto unrelated = world.operation_origin();
            ASSERT_TRUE(script.update());
            EXPECT_EQ(world.operation_origin(), unrelated);
        }
        checkDrop("queued", second);
        checkDrop("delayed", first);
        EXPECT_EQ(world.operation_origin(), OperationOrigin{});

        // Revoking after registration must affect the eventual call, not
        // just calls registered after the policy change.
        auto next = RpcPromise<Json>::make_pair();
        ASSERT_TRUE(script.context()->set("nextRequest", next.first));
        ASSERT_TRUE(script.eval<LuaValue>(R"LUA(
          script.onCompletion(nextRequest, function()
            blocked = not world.callScriptedEntity(12, "drop")
            blockedQuery = #world.entityQuery({32,32}, 3, {
              includedTypes = {"stagehand"}, withoutEntityId = 11, callScript = "drop"
            }) == 0
          end)
        )LUA"));
        world.set_connection_has_permission(1, WorldPermissionType::Build, false);
        world.set_connection_has_permission(1, WorldPermissionType::Interact, false);
        // Make the relay a trusted target, not another restricted descendant.
        ASSERT_TRUE(world.remove_entity(12, false));
        add(12, {});
        auto trusted = as<Stagehand>(world.entity(12));
        ASSERT_TRUE(trusted);
        ASSERT_TRUE(trusted->eval_script(R"LUA(
          function drop() error("denied callback entered the relay") end
        )LUA"));
        ASSERT_TRUE(next.second.fulfill(Json(true)));
        ASSERT_TRUE(script.update());
        auto blocked = script.eval<bool>("return blocked and blockedQuery");
        ASSERT_TRUE(blocked && *blocked && **blocked);
    });

const GameTestRegistration PROMISE_COMPLETION(
    "LuaComponentLifecycle", "CompletionResumesCoroutineOnlyOnOwnerUpdate", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        auto stop = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.init());
        auto producer = RpcPromise<Json>::make_pair();
        auto failed = RpcPromise<Json>::make_failed("remote failure");
        ASSERT_TRUE(component.context()->set("request", producer.first));
        ASSERT_TRUE(component.context()->set("failed", failed));
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
          script.setUpdateDelta(0)
          function update() error("periodic update is disabled") end
          phase = "waiting"
          local resume
          resume = coroutine.wrap(function()
            script.onCompletion(request, resume)
            phase = coroutine.yield():result()
            script.onCompletion(failed, resume)
            phase = coroutine.yield():error()
          end)
          resume()
        )LUA"));
        auto expectPhase = [&](String const& expected) {
            auto phase = component.eval<String>("return phase");
            ASSERT_TRUE(phase && *phase);
            EXPECT_EQ(**phase, expected);
        };
        ASSERT_TRUE(component.update());
        expectPhase("waiting");
        std::jthread worker([&] { EXPECT_TRUE(producer.second.fulfill(Json("done"))); });
        worker.join();
        expectPhase("waiting");
        ASSERT_TRUE(component.update());
        expectPhase("done");
        ASSERT_TRUE(component.update());
        expectPhase("remote failure");
        ASSERT_TRUE(component.update());
        expectPhase("remote failure");
    });

const GameTestRegistration
    PROMISE_RETIREMENT("LuaComponentLifecycle", "CompletionRetirementDropsRemainingCallbacks",
                       [](GameTest& fixture) {
                           auto luaRoot = LuaRoot::create(fixture.root());
                           ASSERT_TRUE(luaRoot);
                           int calls = 0;
                           LuaMessageScript component(fixture.root());
                           ASSERT_TRUE(component.set_lua_root(*luaRoot));
                           auto stop = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
                           LuaCallbacks host;
                           ASSERT_TRUE(host.register_callback("retire", [&] {
                               ++calls;
                               return component.uninit();
                           }));
                           ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
                           ASSERT_TRUE(component.init());
                           auto producer = RpcPromise<Json>::make_pair();
                           auto late = RpcPromise<Json>::make_pair();
                           ASSERT_TRUE(component.context()->set("request", producer.first));
                           ASSERT_TRUE(component.context()->set("late", late.first));
                           ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
          local function retire(p)
            assert(p:cancelled())
            host.retire()
          end
          script.onCompletion(request, retire)
          script.onCompletion(request, retire)
          script.onCompletion(late, function() host.retire() end)
          function update() error("retired") end
        )LUA"));
                           ASSERT_TRUE(producer.second.cancel("cancelled"));
                           ASSERT_TRUE(component.update());
                           EXPECT_EQ(calls, 1);
                           EXPECT_FALSE(component.initialized());
                           ASSERT_TRUE(component.init());
                           ASSERT_TRUE(late.second.fulfill(Json(1)));
                           ASSERT_TRUE(component.update());
                           EXPECT_TRUE(component.initialized());
                           EXPECT_EQ(calls, 1);
                       });

const GameTestRegistration DEFERRED_ACTOR_UPDATE(
    "LuaComponentLifecycle", "ThreadMessageCanRescheduleTheCurrentActorUpdate",
    [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        LuaActorScript actor(fixture.root());
        auto stop = make_scope_exit([&] { EXPECT_TRUE(actor.uninit()); });
        ASSERT_TRUE(actor.init(**world));
        ASSERT_TRUE(actor.eval<LuaValue>(R"LUA(
          script.setUpdateDelta(2)
          threads.setMessageHandler("schedule", function(_, _, delta)
            local previous = script.updateDt()
            script.setUpdateDelta(delta)
            return previous
          end)
          function update(args)
            self.last = {args.dt, script.updateDt()}
          end
        )LUA"));
        auto tick = [&](float frameDt) {
            return actor.update_with_deferred_arg(
                [dt = actor.update_dt(frameDt)] { return JsonObject{{"dt", dt}}; });
        };
        ASSERT_TRUE(tick(0.125f));
        // This would be a skipped frame without the queued change to period one.
        auto wake = actor.thread_pass_message("worker", "schedule", {1});
        ASSERT_TRUE(tick(0.25f));
        auto previous = wake.result();
        ASSERT_TRUE(previous && *previous);
        EXPECT_EQ(**previous, Json(0.5));
        auto last = actor.eval<Json>("return self.last");
        ASSERT_TRUE(last && *last);
        EXPECT_EQ(**last, (Json(JsonArray{0.5, 0.25})));

        // Conversely, disabling the update in a message must not call Lua update.
        auto pause = actor.thread_pass_message("worker", "schedule", {0});
        ASSERT_TRUE(tick(1.0f));
        previous = pause.result();
        ASSERT_TRUE(previous && *previous);
        EXPECT_EQ(**previous, Json(1.0));
        auto paused = actor.eval<Json>("return self.last");
        ASSERT_TRUE(paused && *paused);
        EXPECT_EQ(**paused, **last);
    });

const GameTestRegistration
    QUIET_SCRIPT_WAKE("LuaComponentLifecycle", "QuietTicksAdvancePhaseAndNoticeRootReplacement",
                      [](GameTest& fixture) {
                          auto root = LuaRoot::create(fixture.root());
                          ASSERT_TRUE(root);
                          LuaMessageScript component(fixture.root());
                          ASSERT_TRUE(component.set_lua_root(*root));
                          auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
                          ASSERT_TRUE(component.init());
                          ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
          calls = 0
          script.setUpdateDelta(3)
          function update()
            calls = calls + 1
            return calls
          end
        )LUA"));
                          auto tick = [&](std::optional<int> expected) {
                              auto result = component.update<int>();
                              ASSERT_TRUE(result) << result.error().what();
                              EXPECT_EQ(*result, expected);
                          };
                          tick(1);
                          tick({});
                          tick({});
                          tick(2);
                          ASSERT_TRUE((*root)->restart());
                          ASSERT_TRUE(component.update<int>());
                          // Read the context directly; component.eval would itself trigger reload.
                          ASSERT_TRUE(component.context());
                          EXPECT_EQ(component.context()->eval<bool>("return calls == nil"), true);
                      });

const GameTestRegistration RELOAD_FIRST_MESSAGE(
    "LuaComponentLifecycle", "FirstMessageConsumesPendingReloadBeforeSelectingHandlers",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    self.retired = true
    message.setHandler("old", function() error("retired ordinary handler") end)
    threads.setMessageHandler("old", function() error("retired thread handler") end)
  )LUA"));
        auto queued = component.thread_pass_message("worker", "old", {});
        ASSERT_TRUE((*luaRoot)->restart());
        // No invoke/eval/update may be needed to make ordinary dispatch reload-safe.
        expect_no_response(component.handle_message("old", true));
        expect_promise_failure(queued);
        auto fresh = component.eval<bool>("return self.retired == nil");
        ASSERT_TRUE(fresh);
        EXPECT_TRUE(fresh->value_or(false));
        auto afterReload = component.thread_pass_message("worker", "old", {});
        ASSERT_TRUE(component.update<LuaValue>());
        expect_promise_failure(afterReload);
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    threads.setMessageHandler("old", function() error("retired first thread handler") end)
  )LUA"));
        auto firstThreadMessage = component.thread_pass_message("worker", "old", {});
        ASSERT_TRUE((*luaRoot)->restart());
        ASSERT_TRUE(component.update<LuaValue>());
        expect_promise_failure(firstThreadMessage);
    });

const GameTestRegistration REENTRANT_MESSAGE_RELOAD(
    "LuaComponentLifecycle", "NativeReloadAndHandlerMutationRetainOnlyActiveFrame",
    [](GameTest& fixture) {
        for (bool threadMessage : {false, true}) {
            SCOPED_TRACE(threadMessage ? "thread message" : "ordinary message");
            auto luaRoot = LuaRoot::create(fixture.root());
            ASSERT_TRUE(luaRoot);
            LuaMessageScript component(fixture.root());
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
            ASSERT_TRUE(component.set_lua_root(*luaRoot));
            LuaCallbacks host;
            ASSERT_TRUE(
                host.register_callback("reload", [&]() -> std::expected<Json, StarException> {
                    if (auto restarted = (*luaRoot)->restart(); !restarted)
                        return std::unexpected(std::move(restarted.error()));
                    auto nested = component.invoke<Json>("probe");
                    if (!nested)
                        return std::unexpected(std::move(nested.error()));
                    if (!*nested)
                        return std::unexpected(
                            StarException("Reload retired the active message frame"));
                    return std::move(**nested);
                }));
            ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
            ASSERT_TRUE(component.init());
            ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
      self.marker = "active"
      function probe() return self.marker end
      message.setHandler("reload", function()
        message.setHandler("reload", nil)
        local nested = host.reload()
        return {nested, self.marker}
      end)
      threads.setMessageHandler("reload", function()
        threads.setMessageHandler("reload", nil)
        local nested = host.reload()
        return {nested, self.marker}
      end)
    )LUA"));
            Json expected = JsonArray{"active", "active"};
            if (threadMessage) {
                auto response = component.thread_pass_message("worker", "reload", {});
                ASSERT_TRUE(component.update<LuaValue>());
                auto result = response.result();
                ASSERT_TRUE(result);
                ASSERT_TRUE(*result);
                EXPECT_EQ(**result, expected);
            } else {
                expect_response(component.handle_message("reload", true), expected);
            }
            // The next top-level entry, not a nested native call, retires the frame.
            expect_no_response(component.handle_message("reload", true));
            auto fresh = component.eval<bool>("return self.marker == nil and probe == nil");
            ASSERT_TRUE(fresh);
            EXPECT_TRUE(fresh->value_or(false));
        }
    });

const GameTestRegistration THREAD_BATCH_FAILURE(
    "LuaComponentLifecycle", "LocalMessageBatchSettlesAfterHandlerDisablesSession",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    threads.setMessageHandler("fail", function()
      threads.setMessageHandler("fail", nil)
      error("local batch failure")
    end)
    threads.setMessageHandler("later", function() error("stale batch handler") end)
  )LUA"));
        auto first = component.thread_pass_message("worker", "fail", {});
        auto second = component.thread_pass_message("worker", "later", {});
        auto third = component.thread_pass_message("worker", "missing", {});
        auto result = expect_logged_failure([&] { return component.update<LuaValue>(); },
                                            "local batch failure",
                                            {"thread \"worker\"", "sendParentMessage \"fail\""});
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().is<LuaException>());
        EXPECT_FALSE(component.initialized());
        EXPECT_TRUE(component.error());
        expect_promise_failure(first);
        expect_promise_failure(second);
        expect_promise_failure(third);
        ASSERT_TRUE(component.init());
        auto retired = component.thread_pass_message("worker", "later", {});
        ASSERT_TRUE(component.update<LuaValue>());
        expect_promise_failure(retired);
    });

const GameTestRegistration EVAL_ERROR_POLICY(
    "LuaComponentLifecycle", "EvalFailureKeepsContextButInvokeFailureDisablesIt",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>(
            "self.marker = 41; function fail() error('invoke policy failure') end"));
        auto evaluated = expect_logged_failure(
            [&] { return component.eval<Json>("error('eval policy failure')"); },
            "eval policy failure");
        ASSERT_FALSE(evaluated);
        EXPECT_TRUE(evaluated.error().is<LuaException>());
        EXPECT_TRUE(component.initialized());
        EXPECT_FALSE(component.error());
        auto marker = component.eval<int>("return self.marker");
        ASSERT_TRUE(marker);
        EXPECT_EQ(marker->value_or(0), 41);
        auto invoked = expect_logged_failure([&] { return component.invoke<LuaValue>("fail"); },
                                             "invoke policy failure");
        ASSERT_FALSE(invoked);
        EXPECT_TRUE(invoked.error().is<LuaException>());
        EXPECT_FALSE(component.initialized());
        EXPECT_TRUE(component.error());
    });

class RecoveryBoundaryScript : public LuaBaseComponent {
public:
    explicit RecoveryBoundaryScript(Root& root) : LuaBaseComponent(root) {}
    bool failSetup = false;
    bool failCleanup = false;
protected:
    std::expected<void, StarException> context_setup() override {
        if (failSetup)
            return std::unexpected(LuaException("host setup failure"));
        return LuaBaseComponent::context_setup();
    }
    std::expected<void, StarException> context_shutdown() override {
        if (failCleanup)
            return std::unexpected(LuaException("host cleanup failure"));
        return LuaBaseComponent::context_shutdown();
    }
};

const GameTestRegistration SCRIPT_RECOVERY_CATEGORIES(
    "LuaComponentLifecycle", "HostRecoveryKeepsSetupAndCleanupFailuresFatal",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        for (bool failCleanup : {false, true}) {
            // Independent scenarios must not share the five-second diagnostic repeat window.
            fixture.root().logger().reset_exception_repeats();
            RecoveryBoundaryScript script(fixture.root());
            ASSERT_TRUE(script.set_lua_root(*luaRoot));
            ASSERT_TRUE(script.init());
            script.failCleanup = failCleanup;
            ASSERT_TRUE(
                script.eval<LuaValue>("function fail() error('isolated script fault', 0) end"));
            auto result = expect_logged_failure(
                [&] { return recover_lua_script_error(script.invoke<Json>("fail")); },
                "isolated script fault");
            EXPECT_FALSE(script.initialized());
            EXPECT_TRUE(script.error());
            if (failCleanup) {
                ASSERT_FALSE(result);
                EXPECT_NE(std::string_view(result.error().what()).find("host cleanup failure"),
                          std::string_view::npos);
                EXPECT_NE(std::string_view(result.error().what()).find("isolated script fault"),
                          std::string_view::npos);
            } else {
                ASSERT_TRUE(result);
                EXPECT_FALSE(*result);
            }
        }
        RecoveryBoundaryScript script(fixture.root());
        ASSERT_TRUE(script.set_lua_root(*luaRoot));
        script.failSetup = true;
        auto initialized =
            expect_logged_failure([&] { return recover_lua_script_error(script.init()); },
                                  "host setup failure");
        ASSERT_FALSE(initialized);
        EXPECT_FALSE(script.initialized());
    });

const GameTestRegistration NESTED_HOST_FAILURE(
    "LuaComponentLifecycle", "HostFailuresRemainFatalAcrossNestedLuaCallbacks",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        for (bool cleanupFailure : {false, true}) {
            RecoveryBoundaryScript inner(fixture.root());
            ASSERT_TRUE(inner.set_lua_root(*luaRoot));
            if (cleanupFailure) {
                ASSERT_TRUE(inner.init());
                ASSERT_TRUE(
                    inner.eval<LuaValue>("function fail() error('nested script fault', 0) end"));
                inner.failCleanup = true;
            } else {
                inner.failSetup = true;
            }
            LuaBaseComponent outer(fixture.root());
            ASSERT_TRUE(outer.set_lua_root(*luaRoot));
            LuaCallbacks host;
            ASSERT_TRUE(host.register_callback("fail", [&]() -> std::expected<void, StarException> {
                if (!cleanupFailure)
                    return inner.init().transform([](bool) {});
                return inner.invoke("fail").transform([](std::optional<LuaValue>) {});
            }));
            ASSERT_TRUE(outer.add_callbacks("host", std::move(host)));
            ASSERT_TRUE(outer.init());
            ASSERT_TRUE(outer.eval<LuaValue>("function fail() host.fail() end"));
            testing::TestPartResultArray errors;
            auto result = [&] {
                testing::ScopedFakeTestPartResultReporter
                    capture(testing::ScopedFakeTestPartResultReporter::
                                INTERCEPT_ONLY_CURRENT_THREAD,
                            &errors);
                return recover_lua_script_error(outer.invoke<Json>("fail"));
            }();
            ASSERT_FALSE(result);
            EXPECT_TRUE(result.error().is<LuaHostError>());
            EXPECT_FALSE(outer.initialized());
            EXPECT_FALSE(inner.initialized());
            EXPECT_NE(std::string_view(result.error().what())
                          .find(cleanupFailure ? "host cleanup failure" : "host setup failure"),
                      std::string_view::npos);
        }
    });

struct NpcRecoveryWorld {
    std::shared_ptr<WorldServer> world;
    std::shared_ptr<Npc> npc;
};

std::expected<NpcRecoveryWorld, StarException>
npc_recovery_world(Root& root, std::optional<Json> touchDamage = std::nullopt) {
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto database = root.content().get<NpcDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto variant = (*database)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject{});
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    variant->scripts.clear();
    variant->initialScriptDelta = 1;
    variant->dropPools.clear();
    if (touchDamage)
        variant->touchDamageConfig = std::move(*touchDamage);
    auto npc = (*database)->create_npc(std::move(*variant));
    if (!npc)
        return std::unexpected(std::move(npc.error()));
    (*npc)->set_position(Vec2F(1024, 1024));
    if (auto added = (*world)->add_entity(*npc); !added)
        return std::unexpected(std::move(added.error()));
    return NpcRecoveryWorld{std::move(*world), std::move(*npc)};
}

const GameTestRegistration NPC_UPDATE_PHASES(
    "LuaComponentLifecycle", "VillagersSpreadFirstUpdatesWithoutChangingDelta",
    [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto database = fixture.root().content().get<NpcDatabase>();
        ASSERT_TRUE(database);
        for (int id = 10; id < 20; ++id) {
            SCOPED_TRACE(id);
            auto variant =
                (*database)->generate_npc_variant("human", "villager", 1, 1234 + id, JsonObject{});
            ASSERT_TRUE(variant) << variant.error().what();
            auto npc = (*database)->create_npc(std::move(*variant));
            ASSERT_TRUE(npc) << npc.error().what();
            (*npc)->set_position(Vec2F(1024, 1024));
            ASSERT_TRUE((*world)->add_entity(*npc, id));
            // Keep the phase selected by the real init, isolate the timing from roaming AI.
            ASSERT_TRUE((*npc)->eval_script(R"LUA(
              self.calls = 0
              function update(dt)
                assert(dt == 1.25 and script.updateDt() == dt)
                self.calls = self.calls + 1
              end
            )LUA"));
            for (int tick = 0; tick < 20; ++tick) {
                ASSERT_TRUE((*npc)->update(0.125f, tick));
                auto calls = (*npc)->eval_script("return self.calls");
                ASSERT_TRUE(calls && *calls);
                ASSERT_TRUE(std::holds_alternative<LuaInt>(**calls));
                EXPECT_EQ(std::get<LuaInt>(**calls), tick / 10 + (tick % 10 >= id % 10));
            }
        }
    });

const GameTestRegistration NPC_CONTACT_DAMAGE(
    "RootTest", "NpcContactDamageUsesCurrentShapeAndStats", [](GameTest& fixture) {
        std::array<Json, 3> const
            shapes{JsonObject{{"damage", 3}, {"line", JsonArray{JsonArray{1, 2}, JsonArray{4, 8}}}},
                   JsonObject{{"damage", 3},
                              {"poly",
                               JsonArray{JsonArray{1, 3}, JsonArray{4, 7}, JsonArray{9, 3}}}},
                   JsonObject{{"damage", 3}, {"damageArea", false}}};
        for (auto const& config : shapes) {
            auto setup = npc_recovery_world(fixture.root(), config);
            ASSERT_TRUE(setup) << setup.error().what();
            auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
            auto& npc = *setup->npc;
            ASSERT_TRUE(npc.eval_script("npc.setDamageOnTouch(true)"));
            auto& movement = npc.movement_controller();
            float initialPower = npc.status_controller().stat("powerMultiplier");
            for (int step : {1, 2}) {
                if (step == 1)
                    movement.set_collision_poly({{0, 1}, {1, -1}, {2, 3}});
                else
                    movement.set_collision_poly({{0, 1}, {3, 4}, {2, -1}});
                movement.set_rotation(float(step) * 0.25f);
                ASSERT_TRUE(npc.eval_script(step == 1
                                                ? "npc.setDamageTeam({type='friendly', team=1})"
                                                : "npc.setDamageTeam({type='friendly', team=2})"));
                ASSERT_TRUE(
                    npc.status_controller()
                        .set_persistent_effects("contact-test",
                                                {StatModifier(StatValueModifier{"powerMultiplier",
                                                                                float(step)})}));
                auto expectedConfig = config;
                if (config == shapes.back()) {
                    auto withPoly = config.set("poly", json_from_polyf(movement.collision_poly()));
                    ASSERT_TRUE(withPoly) << withPoly.error().what();
                    expectedConfig = std::move(*withPoly);
                }
                auto expected = DamageSource::create(expectedConfig);
                ASSERT_TRUE(expected) << expected.error().what();
                if (std::holds_alternative<PolyF>(expected->damageArea))
                    std::get<PolyF>(expected->damageArea).rotate(movement.rotation());
                auto power = npc.status_controller().stat("powerMultiplier");
                EXPECT_NE(power, initialPower);
                initialPower = power;
                expected->damage *= power;
                expected->team = npc.get_team();
                EXPECT_EQ(expected->team.team, step);
                expected->sourceEntityId = npc.entity_id();
                auto actual = npc.damage_sources();
                ASSERT_TRUE(actual) << actual.error().what();
                ASSERT_FALSE(actual->empty());
                EXPECT_EQ(actual->back(), *expected);
                auto repeated = npc.damage_sources();
                ASSERT_TRUE(repeated) << repeated.error().what();
                EXPECT_EQ(*repeated, *actual);
            }
        }

        auto invalid = npc_recovery_world(fixture.root(), JsonObject{{"line", false}});
        ASSERT_TRUE(invalid) << invalid.error().what();
        auto closed = make_scope_exit([&] { EXPECT_TRUE(invalid->world->close()); });
        EXPECT_TRUE(invalid->npc->damage_sources());
        ASSERT_TRUE(invalid->npc->eval_script("npc.setDamageOnTouch(true)"));
        EXPECT_FALSE(invalid->npc->damage_sources());
        ASSERT_TRUE(invalid->npc->eval_script("npc.setDamageOnTouch(false)"));
        EXPECT_TRUE(invalid->npc->damage_sources());
    });

const GameTestRegistration NPC_ORDERED_DRAWABLES(
    "RootTest", "NpcDrawablesPreserveOrderAndWorldPosition", [](GameTest& fixture) {
        struct Drawables : NullRenderCallback {
            std::expected<void, StarException> add_drawable(Drawable drawable,
                                                            EntityRenderLayer layer) override {
                parts.emplace_back(std::move(drawable), layer);
                return {};
            }
            List<std::pair<Drawable, EntityRenderLayer>> parts;
        };
        auto setup = npc_recovery_world(fixture.root());
        ASSERT_TRUE(setup) << setup.error().what();
        auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
        auto& npc = *setup->npc;
        Drawables first;
        ASSERT_TRUE(npc.render(first));
        auto pose = npc.humanoid();
        ASSERT_TRUE(pose) << pose.error().what();
        auto expected = (*pose)->render(true, true, first.presentation().interpolation());
        ASSERT_TRUE(expected) << expected.error().what();
        ASSERT_FALSE(expected->empty());
        ASSERT_GE(first.parts.size(), expected->size());
        for (std::size_t i = 0; i < expected->size(); ++i) {
            (*expected)[i].translate(npc.position());
            EXPECT_EQ(first.parts[i].first, (*expected)[i]);
            EXPECT_EQ(first.parts[i].second, RENDER_LAYER_NPC);
        }
        Drawables repeated;
        ASSERT_TRUE(npc.render(repeated));
        EXPECT_EQ(repeated.parts, first.parts);
    });

const GameTestRegistration NPC_APPEARANCE_TRANSACTION(
    "RootTest", "NpcAppearanceReplacementRetainsLiveStateOnFailure", [](GameTest& fixture) {
        auto setup = npc_recovery_world(fixture.root());
        ASSERT_TRUE(setup) << setup.error().what();
        auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
        auto& npc = *setup->npc;
        auto script = npc.eval_script(R"LUA(
    -- Keep vanilla body sprites but do not carry species-specific hair
    -- sprites through setSpecies, which deliberately changes only species.
    local appearance = npc.humanoidIdentity()
    appearance.hairType = ""
    appearance.facialHairType = ""
    appearance.facialMaskType = ""
    npc.setHumanoidIdentity(appearance)
    storage.refreshes = 0
    function refreshHumanoidParameters()
      storage.refreshes = storage.refreshes + 1
      local species = npc.humanoidIdentity().species
      assert(species == "apex" or species == "floran")
      animator.setAnimationRate(species == "apex" and 0.5 or 1.25)
    end
    npc.setSpecies("apex")
    assert(storage.refreshes == 1 and animator.animationRate() == 0.5)
    return true
  )LUA");
        ASSERT_TRUE(script && *script);
        auto body = npc.humanoid();
        ASSERT_TRUE(body) << body.error().what();
        ASSERT_EQ((*body)->identity().species, "apex");
        ASSERT_EQ(npc.identity().species, "apex");
        auto portrait = npc.portrait(PortraitMode::Full);
        ASSERT_TRUE(portrait) << portrait.error().what();
        ASSERT_FALSE(portrait->empty());
        auto disk = npc.disk_store();
        ASSERT_TRUE(disk) << disk.error().what();

        NetCompatibilityRules rules(OPEN_PROTOCOL_VERSION);
        auto initial = npc.net_store(rules);
        ASSERT_TRUE(initial) << initial.error().what();
        auto replica = Npc::create(fixture.root(), *initial, rules);
        ASSERT_TRUE(replica) << replica.error().what();
        ASSERT_TRUE((*replica)->init(*setup->world, 101, EntityMode::Slave));
        auto uninit = make_scope_exit([&] { EXPECT_TRUE((*replica)->uninit()); });
        auto full = npc.write_net_state(0, rules);
        ASSERT_TRUE(full) << full.error().what();
        ASSERT_TRUE((*replica)->read_net_state(full->first, 0.0f, rules));
        ASSERT_EQ((*replica)->identity().species, "apex");
        ASSERT_TRUE((*replica)->enable_interpolation(0.0f));

        auto rejected = npc.identity();
        rejected.name = "unpublished";
        rejected.gender = static_cast<Gender>(255);
        EXPECT_FALSE(npc.set_identity(rejected));  // Same-body update.
        rejected.species = "floran";
        EXPECT_FALSE(npc.set_identity(std::move(rejected)));  // Replacement build.
        auto failedScript = npc.eval_script(R"LUA(
    local ok = pcall(npc.setSpecies, "missing-appearance-test-species")
    assert(not ok and storage.refreshes == 1)
    assert(npc.humanoidIdentity().species == "apex" and animator.animationRate() == 0.5)
    return true
  )LUA");
        ASSERT_TRUE(failedScript && *failedScript);
        auto retainedBody = npc.humanoid();
        ASSERT_TRUE(retainedBody) << retainedBody.error().what();
        EXPECT_EQ(*retainedBody, *body);
        auto retainedPortrait = npc.portrait(PortraitMode::Full);
        ASSERT_TRUE(retainedPortrait) << retainedPortrait.error().what();
        EXPECT_EQ(*retainedPortrait, *portrait);
        auto retainedDisk = npc.disk_store();
        ASSERT_TRUE(retainedDisk) << retainedDisk.error().what();
        EXPECT_EQ(*retainedDisk, *disk);
        auto unchanged = npc.write_net_state(full->second, rules);
        ASSERT_TRUE(unchanged) << unchanged.error().what();
        EXPECT_TRUE(unchanged->first.empty());
        ASSERT_TRUE((*replica)->read_net_state(unchanged->first, 0.0f, rules));
        EXPECT_EQ((*replica)->identity().species, "apex");

        auto recovered = npc.eval_script(R"LUA(
    local previous = animator.animationRate
    npc.setSpecies("floran")
    assert(storage.refreshes == 2 and npc.humanoidIdentity().species == "floran")
    assert(animator.animationRate() == 1.25 and not pcall(previous))
    return true
  )LUA");
        ASSERT_TRUE(recovered && *recovered);
        auto current = npc.humanoid();
        ASSERT_TRUE(current) << current.error().what();
        EXPECT_NE(*current, *body);
        EXPECT_EQ((*body)->identity().species, "apex");
        EXPECT_EQ((*body)->networked_animator()->get().animation_rate(), 0.5f);
        EXPECT_EQ(npc.identity().species, "floran");
        EXPECT_EQ((*current)->networked_animator()->get().animation_rate(), 1.25f);
        auto delta = npc.write_net_state(unchanged->second, rules);
        ASSERT_TRUE(delta) << delta.error().what();
        ASSERT_TRUE((*replica)->read_net_state(delta->first, 0.25f, rules));
        auto replicaBody = (*replica)->humanoid();
        ASSERT_TRUE(replicaBody) << replicaBody.error().what();
        EXPECT_EQ((*replicaBody)->identity().species, "floran");
        EXPECT_EQ((*replica)->identity().species, "floran");
        ASSERT_TRUE((*replica)->disable_interpolation());
        auto finalizedReplicaBody = (*replica)->humanoid();
        ASSERT_TRUE(finalizedReplicaBody) << finalizedReplicaBody.error().what();
        EXPECT_EQ(*finalizedReplicaBody, *replicaBody);
        EXPECT_EQ((*replica)->identity().species, "floran");
        EXPECT_TRUE((*replica)->portrait(PortraitMode::Full));
    });

const GameTestRegistration BOUNDED_ENTITY_TRIGGERS(
    "EntityDiagnostic", "RepeatedCallsAreBoundedAndDoNotLeakAcrossDispatch", [](GameTest&) {
        using Chain = ExceptionSummary::TriggerChain;
        EntityTrace saved;
        {
            EntityTraceScope caller(17, "message", "open");
            EntityTraceScope target(19, "callScriptedEntity", "check");
            EntityTraceScope reentry(17, "message", "open");
            EntityTraceScope duplicate(17, "message", "open");
            saved = capture_entity_trace();
        }
        ASSERT_TRUE(saved);
        EXPECT_TRUE(saved->cycle);
        ASSERT_EQ(saved->frames.size(), 2u);
        EXPECT_EQ(saved->frames.front().id, 17);
        EXPECT_EQ(saved->frames.back().id, 19);
        EXPECT_FALSE(capture_entity_trace());
        EntityTraceScope unrelated(42, "update");
        {
            EntityTraceScope resumed(saved);
            EntityTraceScope hidden(21, "thread", "00112233445566778899aabbccddeeff");
            auto diagnostic = with_entity_trace(EntityException("failed", false));
            EXPECT_FALSE(diagnostic.what().contains("00112233"));
            EXPECT_FALSE(diagnostic.what().contains("#42"));
            EXPECT_TRUE(diagnostic.what().contains("cycle collapsed"));
            auto nest = [](auto&& self, int depth) -> EntityTrace {
                EntityTraceScope frame(100 + depth, "invoke");
                return depth ? self(self, depth - 1) : capture_entity_trace();
            };
            auto deep = nest(nest, int(Chain::MAX_DEPTH) + 1);
            ASSERT_TRUE(deep && deep->truncated);
            ASSERT_EQ(deep->frames.size(), Chain::MAX_DEPTH);
            EXPECT_EQ(deep->frames.back().id, 100);
        }
        auto restored = capture_entity_trace();
        ASSERT_TRUE(restored);
        ASSERT_EQ(restored->frames.size(), 1u);
        EXPECT_EQ(restored->frames.front().id, 42);
    });

const GameTestRegistration NESTED_ENTITY_SCRIPT_DIAGNOSTICS(
    "EntityDiagnostic", "ScriptFailureIdentifiesCalleeAndLeavesCallerUsable",
    [](GameTest& fixture) {
        auto setup = npc_recovery_world(fixture.root());
        ASSERT_TRUE(setup) << setup.error().what();
        auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
        auto target =
            Stagehand::create(fixture.root(), JsonObject{{"type", "callee"},
                                                         {"position", JsonArray{1024, 1024}},
                                                         {"scripts", JsonArray{}}});
        ASSERT_TRUE(target) << target.error().what();
        ASSERT_TRUE(setup->world->add_entity(*target));
        auto id = (*target)->entity_id();
        ASSERT_TRUE((*target)->eval_script("function explode() error('callee fault', 0) end"));
        auto called = expect_logged_failure(
            [&] {
                return setup->npc->eval_script(
                    Star::format("world.callScriptedEntity({}, 'explode'); return true", id));
            },
            "callee fault",
            {std::format("Entity: stagehand #{} (Master)", id), "Stage: lua.invoke",
             "Trigger chain:", std::format("npc #{}", setup->npc->entity_id()),
             "callScriptedEntity \"explode\""});
        ASSERT_TRUE(called && *called);
        EXPECT_EQ(std::get<LuaBoolean>(**called), true);
        auto caller = expect_logged_failure(
            [&] { return setup->npc->eval_script("error('caller eval fault', 0)"); },
            "caller eval fault",
            {std::format("Entity: npc #{} (Master)", setup->npc->entity_id()), "Stage: lua.eval"});
        ASSERT_TRUE(caller);
        EXPECT_FALSE(*caller);
        auto healthy = setup->npc->eval_script("return true");
        ASSERT_TRUE(healthy && *healthy);
    });

const GameTestRegistration ENTITY_MESSAGE_CONTINUATION(
    "EntityDiagnostic", "CompletionRetainsTheOriginalEntityMessageAcrossLuaEntries",
    [](GameTest& fixture) {
        auto setup = npc_recovery_world(fixture.root());
        ASSERT_TRUE(setup);
        auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
        auto target =
            Stagehand::create(fixture.root(), JsonObject{{"type", "responder"},
                                                         {"position", JsonArray{1024, 1024}},
                                                         {"scripts", JsonArray{}}});
        ASSERT_TRUE(target);
        ASSERT_TRUE(setup->world->add_entity(*target));
        ASSERT_TRUE((*target)->eval_script(R"LUA(
            message.setHandler("ask", function() return 23 end)
            message.setHandler("bad", function() error("responder fault", 0) end)
        )LUA"));
        auto id = (*target)->entity_id();
        LuaEntityScript sender(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(sender.uninit()); });
        ASSERT_TRUE(sender.init(*setup->world, *setup->npc));
        ASSERT_TRUE(sender.eval<LuaValue>(
            Star::format("request = world.sendEntityMessage({}, 'ask', 'private-argument')", id)));
        ASSERT_TRUE(sender.eval<LuaValue>(R"LUA(
            script.onCompletion(request, function(p)
              assert(p:result() == 23)
              error("reply fault", 0)
            end)
        )LUA"));
        auto bad = expect_logged_failure(
            [&] {
                return sender.eval<LuaValue>(
                    Star::format("world.sendEntityMessage({}, 'bad'); return true", id));
            },
            "responder fault",
            {"Stage: lua.message", "sendEntityMessage \"bad\"",
             std::format("npc #{}", setup->npc->entity_id())});
        ASSERT_TRUE(bad);
        auto completed = expect_logged_failure([&] { return sender.update(); }, "reply fault",
                                               {"Stage: lua.callback",
                                                std::format("#{}: sendEntityMessage \"ask\"", id),
                                                "onCompletion"});
        ASSERT_FALSE(completed);
        auto const& diagnostic = completed.error();
        EXPECT_FALSE(diagnostic.what().contains("private-argument"));
        EXPECT_FALSE(diagnostic.what().contains("sendEntityMessage \"bad\""));
        ASSERT_TRUE(diagnostic.diagnostic_summary()->entity);
        EXPECT_EQ(diagnostic.diagnostic_summary()->entity->id, setup->npc->entity_id());
    });

const GameTestRegistration LUA_SESSION_OWNER_LIFETIME(
    "EntityDiagnostic", "OwnerSurvivesDeferredShutdownButNotWorldDetach", [](GameTest& fixture) {
        auto setup = npc_recovery_world(fixture.root());
        ASSERT_TRUE(setup) << setup.error().what();
        auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
        LuaEntityScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("retire", [&] { return component.uninit(); }));
        ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
        ASSERT_TRUE(component.init(*setup->world, *setup->npc));
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
            function uninit() error("deferred hook fault", 0) end
            message.setHandler("retire", function() host.retire() end)
        )LUA"));
        auto retired =
            expect_logged_failure([&] { return component.handle_message("retire", true); },
                                  "deferred hook fault", {"Stage: lua.uninit"});
        ASSERT_FALSE(retired);
        EXPECT_TRUE(retired.error().is<LuaScriptError>());
        auto detail = retired.error().diagnostic_summary()->entity;
        ASSERT_TRUE(detail);
        EXPECT_EQ(detail->id, setup->npc->entity_id());
        EXPECT_FALSE(component.initialized());

        ASSERT_TRUE(component.init(*setup->world));
        auto unbound = expect_logged_failure(
            [&] { return component.eval<LuaValue>("error('world eval fault', 0)"); },
            "world eval fault");
        ASSERT_FALSE(unbound);
        EXPECT_FALSE(unbound.error().diagnostic_summary()->entity);
        ASSERT_TRUE(component.uninit());

        ASSERT_TRUE(component.init(*setup->world, *setup->npc));
        auto request = RpcPromise<Json>::make_pair();
        ASSERT_TRUE(component.context()->set("request", request.first));
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
            message.setHandler("arm", function()
              script.onCompletion(request, function() error("completion fault", 0) end)
            end)
        )LUA"));
        ASSERT_TRUE(component.handle_message("arm", true));
        ASSERT_TRUE(request.second.fulfill(Json(true)));
        setup->npc->set_position({1010, 1011});
        auto completed =
            expect_logged_failure([&] { return component.update(); }, "completion fault",
                                  {"Stage: lua.callback", "message \"arm\"", "onCompletion"});
        ASSERT_FALSE(completed);
        EXPECT_TRUE(completed.error().is<LuaScriptError>());
        auto origin = completed.error().diagnostic_summary()->entity;
        ASSERT_TRUE(origin && origin->position);
        EXPECT_EQ(origin->id, detail->id);
        EXPECT_EQ((*origin->position)[0], 1010);
        EXPECT_NE(origin->position, detail->position);
        EXPECT_FALSE(component.initialized());
    });

const GameTestRegistration ENTITY_COMPLETION_RELOAD(
    "EntityDiagnostic", "HotReloadRetiresOldCompletionsButKeepsOwnerAndPriorFault",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto script = File::relative_to(overlay, "entity-reload.lua");
        ASSERT_TRUE(File::write_file(String(R"LUA(
            function init()
              message.setHandler("beforeReload", function()
                script.onCompletion(request, function() host.retired() end)
                return request
              end)
            end
            function probe() error("old generation fault", 0) end
        )LUA"),
                                     script));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto setup = npc_recovery_world(**root);
        ASSERT_TRUE(setup) << setup.error().what();
        auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
        auto source = RpcPromise<Json>::make_pair();
        unsigned retiredCalls = 0;
        LuaEntityScript component(**root);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("retired", [&] { ++retiredCalls; }));
        ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
        ASSERT_TRUE(component.set_script("/entity-reload.lua"));
        ASSERT_TRUE(component.init(*setup->world, *setup->npc));
        ASSERT_TRUE(component.context()->set("request", source.first));
        auto oldReply = promise_response(component.handle_message("beforeReload", true));
        ASSERT_TRUE(oldReply) << oldReply.error();
        expect_pending(*oldReply);
        // An eval error is recoverable: the old observer is still live at publication.
        auto old = component.eval<LuaValue>("probe()");
        ASSERT_FALSE(old);
        ASSERT_TRUE(component.initialized());
        expect_pending(*oldReply);

        ASSERT_TRUE(File::write_file(String(R"LUA(
            function init()
              message.setHandler("afterReload", function()
                script.onCompletion(request, function(p)
                  assert(p:result() == 37)
                  error("new generation fault", 0)
                end)
              end)
            end
        )LUA"),
                                     script));
        auto published = (*root)->hot_reload();
        ASSERT_TRUE(published) << published.error().what();
        ASSERT_TRUE(component.update());
        expect_promise_status(*oldReply, RpcPromiseStatus::Cancelled);
        expect_pending(source.first);

        // Observe the same producer again. Only the current registration may run.
        setup->npc->set_position({1010, 1011});
        ASSERT_TRUE(component.context()->set("request", source.first));
        ASSERT_TRUE(component.handle_message("afterReload", true));
        ASSERT_TRUE(source.second.fulfill(Json(37)));
        auto current = component.update();
        EXPECT_EQ(retiredCalls, 0u);
        ASSERT_FALSE(current);
        EXPECT_TRUE(current.error().what().contains("new generation fault"));
        auto const& fresh = *current.error().diagnostic_summary();
        ASSERT_TRUE(fresh.entity && fresh.entity->position && fresh.triggers);
        EXPECT_EQ(fresh.entity->id, setup->npc->entity_id());
        EXPECT_EQ(fresh.entity->stage, "lua.callback");
        EXPECT_EQ((*fresh.entity->position)[0], 1010);
        ASSERT_FALSE(fresh.triggers->frames.empty());
        EXPECT_EQ(fresh.triggers->frames.front().detail, "afterReload");
        EXPECT_FALSE(current.error().what().contains("beforeReload"));
        EXPECT_FALSE(capture_entity_trace());

        EXPECT_TRUE(old.error().what().contains("old generation fault"));
        auto const& prior = *old.error().diagnostic_summary();
        ASSERT_TRUE(prior.entity && prior.entity->position && prior.triggers);
        EXPECT_EQ(prior.entity->id, fresh.entity->id);
        EXPECT_EQ(prior.entity->stage, "lua.eval");
        EXPECT_EQ((*prior.entity->position)[0], 1024);
        ASSERT_FALSE(prior.triggers->frames.empty());
        EXPECT_EQ(prior.triggers->frames.back().detail, "eval");
    });

const GameTestRegistration NPC_UPDATE_RECOVERY(
    "LuaHostRecovery", "NpcUpdateFailureRemovesNpcWithoutFailingWorld", [](GameTest& fixture) {
        auto setup = npc_recovery_world(fixture.root());
        ASSERT_TRUE(setup) << setup.error().what();
        auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
        auto id = setup->npc->entity_id();
        ASSERT_TRUE(setup->npc->eval_script(
            "function update(dt) error('npc update recovery fault', 0) end"));
        auto updated = expect_logged_failure(
            [&] { return setup->world->update(fixture.root().timing().server_time_step()); },
            "npc update recovery fault",
            {std::format("Entity: npc #{} (Master)", id), "Stage: lua.update"});
        ASSERT_TRUE(updated) << updated.error().what();
        EXPECT_FALSE(setup->world->entity(id));
        ASSERT_TRUE(setup->world->update(fixture.root().timing().server_time_step()));
    });

const GameTestRegistration NPC_MESSAGE_RECOVERY(
    "LuaHostRecovery", "NpcMessageFailureRepliesWithoutRemovingClient", [](GameTest& fixture) {
        auto setup = npc_recovery_world(fixture.root());
        ASSERT_TRUE(setup) << setup.error().what();
        auto closed = make_scope_exit([&] { EXPECT_TRUE(setup->world->close()); });
        auto client = MIN_CLIENT_CONNECTION_ID;
        auto added = setup->world->add_client(client, SpawnTargetPosition(Vec2F(1024, 1024)), true);
        ASSERT_TRUE(added) << added.error().what();
        ASSERT_TRUE(*added);
        ASSERT_TRUE(
            setup->world
                ->handle_incoming_packets(client,
                                          {std::make_shared<WorldStartAcknowledgePacket>()}));
        ASSERT_TRUE(setup->npc->eval_script("message.setHandler('recoveryProbe', function() "
                                            "error('npc message recovery fault', 0) end)"));
        Uuid uuid(fixture.root().random());
        auto packet =
            std::make_shared<EntityMessagePacket>(setup->npc->entity_id(), "recoveryProbe",
                                                  JsonArray{}, uuid, client);
        auto handled = expect_logged_failure(
            [&] { return setup->world->handle_incoming_packets(client, {packet}); },
            "npc message recovery fault",
            {std::format("Entity: npc #{} (Master)", setup->npc->entity_id()), "Stage: lua.message",
             "recoveryProbe"});
        ASSERT_TRUE(handled) << handled.error().what();
        EXPECT_TRUE(setup->world->has_client(client));
        auto packets = setup->world->get_outgoing_packets(client);
        ASSERT_TRUE(packets) << packets.error().what();
        std::shared_ptr<EntityMessageResponsePacket> reply;
        for (auto const& outgoing : *packets) {
            if (auto candidate = as<EntityMessageResponsePacket>(outgoing);
                candidate && candidate->uuid == uuid)
                reply = candidate;
        }
        ASSERT_TRUE(reply);
        ASSERT_FALSE(reply->response);
        EXPECT_EQ(reply->response.error(), "Message not handled by entity");
    });

constexpr ConnectionId ORIGIN_OWNER = MIN_CLIENT_CONNECTION_ID;
constexpr ConnectionId ORIGIN_REMOTE = MIN_CLIENT_CONNECTION_ID + 1;

void close_origin_server(GameTest& fixture, WorldServer& server) {
    // Client-owned replicas must be disconnected before the persistence path.
    for (auto connection : {ORIGIN_REMOTE, ORIGIN_OWNER}) {
        if (server.has_client(connection)) {
            auto removed = server.remove_client(connection);
            if (!removed)
                fixture.check(false, removed.error().what());
        }
    }
    auto closed = server.close();
    if (!closed)
        fixture.check(false, closed.error().what());
}

bool expect_forwarded_origin(GameTest& fixture, WorldServer& server, WorldClient& owner,
                             ConnectionId sender, List<std::shared_ptr<Packet>> const& outgoing,
                             std::optional<std::reference_wrapper<WorldClient>> requester) {
    if (!fixture.check(outgoing.size() == 1u, "sender queued one entity request"))
        return false;
    auto request = as<EntityMessagePacket>(outgoing.front());
    if (!fixture.check(bool(request), "sender queued an entity message"))
        return false;
    auto const originalUuid = request->uuid;
    if (!fixture.check(bool(server.handle_incoming_packets(sender, outgoing)),
                       "server accepts the relay request"))
        return false;
    auto forwarded = server.get_outgoing_packets(ORIGIN_OWNER);
    if (!fixture.check(forwarded && forwarded->size() == 1u,
                       "server forwarded one packet to the owner"))
        return false;
    auto stamped = as<EntityMessagePacket>(forwarded->front());
    if (!fixture.check(bool(stamped), "owner received the forwarded entity message"))
        return false;
    fixture.check(stamped->fromConnection == sender,
                  "forwarded origin is the authenticated sender");
    if (!fixture.check(bool(owner.handle_incoming_packets(*forwarded)),
                       "owner accepts the forwarded request"))
        return false;
    auto ownerReplies = owner.get_outgoing_packets();
    if (!fixture.check(ownerReplies.size() == 1u, "owner queued one reply"))
        return false;
    auto ownerReply = as<EntityMessageResponsePacket>(ownerReplies.front());
    if (!fixture.check(bool(ownerReply), "owner replied with an entity response"))
        return false;
    fixture.check(ownerReply->uuid == stamped->uuid, "owner replies using the transport UUID");
    if (!fixture.check(bool(server.handle_incoming_packets(ORIGIN_OWNER, ownerReplies)),
                       "server accepts the owner's reply"))
        return false;
    auto replies = server.get_outgoing_packets(sender);
    if (!fixture.check(replies && replies->size() == 1u,
                       "server routed one reply to the requester"))
        return false;
    auto reply = as<EntityMessageResponsePacket>(replies->front());
    if (!fixture.check(reply && reply->response, "requester received a successful entity response"))
        return false;
    fixture.check(reply->uuid == originalUuid, "requester receives its original UUID");
    fixture.check(*reply->response == Json(JsonArray{sender == ORIGIN_OWNER, "relay"}),
                  "Lua reports a forwarded message as local only when the sender owns the entity");
    return !requester || fixture.check(bool(requester->get().handle_incoming_packets(*replies)),
                                       "remote requester accepts its reply");
}

std::optional<EntityId> install_origin_probe(GameTest& fixture, WorldServer& server,
                                             WorldClient& owner, Vec2F const& position) {
    auto objects = fixture.root().content().get<ObjectDatabase>();
    if (!fixture.check(bool(objects), "load object database"))
        return std::nullopt;
    auto object = (*objects)->create_object("stoneteleporter",
                                            JsonObject{{"clientEntityMode", "ClientMasterAllowed"},
                                                       {"scripts", JsonArray{}},
                                                       {"unbreakable", true}});
    if (!fixture.check(bool(object), "create client-owned probe object"))
        return std::nullopt;
    TileEntity& tile = **object;
    if (!fixture.check(bool(tile.set_tile_position(Vec2I::floor(position))),
                       "position probe object"))
        return std::nullopt;
    if (!fixture.check(bool(owner.add_entity(*object)), "publish probe object"))
        return std::nullopt;
    if (!fixture.check((*object)->is_master(), "probe object is authoritative on the owner"))
        return std::nullopt;
    auto const id = (*object)->entity_id();
    if (!fixture.check(bool(server.handle_incoming_packets(ORIGIN_OWNER,
                                                           owner.get_outgoing_packets())),
                       "server accepts probe replication"))
        return std::nullopt;
    auto replica = server.entity(id);
    if (!fixture.check(replica && replica->is_slave(),
                       "server holds a replica of the probe object"))
        return std::nullopt;

    ScriptedEntity& scripted = **object;
    auto script = scripted.eval_script(R"LUA(
    message.setHandler("originProbe", function(_, localMessage, label)
      return {localMessage, label}
    end)
    return true
  )LUA");
    if (!fixture.check(script && *script, "install Lua origin probe"))
        return std::nullopt;
    return id;
}

void check_origin_messages(GameTest& fixture, WorldServer& server, WorldClient& owner,
                           WorldClient& remote, EntityId id) {
    auto direct = owner.send_entity_message(id, "originProbe", {"direct"});
    if (!fixture.check(bool(direct), "send direct message"))
        return;
    auto directResult = direct->result();
    if (!fixture.check(directResult && *directResult, "direct message resolves immediately"))
        return;
    fixture.check(**directResult == Json(JsonArray{true, "direct"}),
                  "Lua reports the direct message as local");
    fixture.check(owner.get_outgoing_packets().empty(), "direct message did not emit a packet");

    auto fromServer = server.send_entity_message(id, "originProbe", {"server"});
    if (!fixture.check(bool(fromServer), "send server-originated message"))
        return;
    auto requests = server.get_outgoing_packets(ORIGIN_OWNER);
    if (!fixture.check(requests && requests->size() == 1u,
                       "server queued one request to the owner"))
        return;
    auto request = as<EntityMessagePacket>(requests->front());
    if (!fixture.check(bool(request), "server queued an entity message"))
        return;
    fixture.check(request->fromConnection == SERVER_CONNECTION_ID,
                  "server-originated packet identifies the server");
    if (!fixture.check(bool(owner.handle_incoming_packets(*requests)),
                       "owner accepts server request"))
        return;
    if (!fixture.check(bool(server.handle_incoming_packets(ORIGIN_OWNER,
                                                           owner.get_outgoing_packets())),
                       "server accepts owner reply"))
        return;
    auto serverResult = fromServer->result();
    if (!fixture.check(serverResult && *serverResult,
                       "server-originated message completes its promise"))
        return;
    fixture.check(**serverResult == Json(JsonArray{false, "server"}),
                  "Lua does not report the server as local");

    auto selfRequest =
        std::make_shared<EntityMessagePacket>(id, "originProbe", JsonArray{"relay"},
                                              Uuid(fixture.root().random()), SERVER_CONNECTION_ID);
    if (!expect_forwarded_origin(fixture, server, owner, ORIGIN_OWNER, {selfRequest}, std::nullopt))
        return;
    auto sent = remote.send_entity_message(id, "originProbe", {"relay"});
    if (!fixture.check(bool(sent), "remote requester sends a message to the owner"))
        return;
    auto outgoing = remote.get_outgoing_packets();
    if (!expect_forwarded_origin(fixture, server, owner, ORIGIN_REMOTE, outgoing, std::ref(remote)))
        return;
    auto remoteResult = sent->result();
    if (fixture.check(remoteResult && *remoteResult,
                      "forwarded remote reply completes its original promise"))
        fixture.check(**remoteResult == Json(JsonArray{false, "relay"}),
                      "remote promise returns the non-local Lua reply");
}

void expect_entity_message_origins(GameTest& fixture) {
    auto& root = fixture.root();
    auto universe = TestUniverse::create(root, {100, 100});
    if (!fixture.check(bool(universe), "create test universe"))
        return;
    auto closeUniverse =
        make_scope_exit([&] { fixture.check(bool((*universe)->close()), "close test universe"); });

    // Pump an isolated world manually so the server's stamped packet and each reply can be inspected.
    auto storage = File::ephemeral_file(root.random());
    if (!fixture.check(bool(storage), "create isolated world storage"))
        return;
    auto server = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
    if (!fixture.check(bool(server), "create isolated world server"))
        return;
    auto closeServer = make_scope_exit([&] { close_origin_server(fixture, **server); });
    auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID, *(*universe)->client());
    if (!fixture.check(bool(client), "create owner world client"))
        return;
    auto closeClient = make_scope_exit(
        [&] { fixture.check(bool((*client)->close()), "close owner world client"); });
    auto remote = WorldClient::create(root, MAIN_CLIENT_WORLD_ID, *(*universe)->client());
    if (!fixture.check(bool(remote), "create remote world client"))
        return;
    auto closeRemote = make_scope_exit(
        [&] { fixture.check(bool((*remote)->close()), "close remote world client"); });

    Vec2F const position(1024, 1024);
    for (auto connection : {ORIGIN_OWNER, ORIGIN_REMOTE}) {
        auto accepted = (*server)->add_client(connection, SpawnTargetPosition(position), true);
        if (!fixture.check(accepted && *accepted, "server accepts fixture client"))
            return;
        auto start = (*server)->get_outgoing_packets(connection);
        if (!fixture.check(bool(start), "read world start packets"))
            return;
        auto& world = connection == ORIGIN_OWNER ? **client : **remote;
        if (!fixture.check(bool(world.handle_incoming_packets(*start)),
                           "client accepts world start packets"))
            return;
        if (!fixture.check(bool((*server)->handle_incoming_packets(connection,
                                                                   world.get_outgoing_packets())),
                           "server accepts world start acknowledgement"))
            return;
    }
    if (!fixture.check((*client)->connection() == ORIGIN_OWNER,
                       "world start sets the owner connection"))
        return;

    if (auto id = install_origin_probe(fixture, **server, **client, position))
        check_origin_messages(fixture, **server, **client, **remote, *id);
}

const GameTestRegistration ENTITY_MESSAGE_ORIGINS("LuaComponentLifecycle",
                                                  "ClientEntityMessagesPreserveOrigin",
                                                  expect_entity_message_origins);

const GameTestRegistration CHAINED_MESSAGE_RESULT(
    "LuaComponentLifecycle", "AsyncMessageResultsDistinguishPendingFailureAndSuccess",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        auto remote = RpcPromise<Json>::make_pair();
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("promise", [&] { return remote.first; }));
        ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    threads.setMessageHandler("async", function() return host.promise() end)
    threads.setMessageHandler("immediate", function(_, _, value) return {value = value} end)
  )LUA"));
        auto response = component.thread_pass_message("worker", "async", {});
        auto immediate = component.thread_pass_message("worker", "immediate", {59});
        auto missing = component.thread_pass_message("worker", "missing", {});
        ASSERT_TRUE(component.update<LuaValue>());
        expect_pending(response);
        auto immediateResult = immediate.result();
        ASSERT_TRUE(immediateResult && *immediateResult);
        EXPECT_EQ(**immediateResult, (Json(JsonObject{{"value", 59}})));
        expect_promise_status(missing, RpcPromiseStatus::Failed);
        auto pendingResult = response.result();
        ASSERT_TRUE(pendingResult);
        EXPECT_FALSE(*pendingResult);
        auto pendingError = response.error();
        ASSERT_TRUE(pendingError);
        EXPECT_FALSE(*pendingError);
        ASSERT_TRUE(remote.second.fail("remote failure"));
        expect_promise_failure(response);
        auto failedResult = response.result();
        ASSERT_TRUE(failedResult);
        EXPECT_FALSE(*failedResult);
        remote = RpcPromise<Json>::make_pair();
        auto success = component.thread_pass_message("worker", "async", {});
        ASSERT_TRUE(component.update<LuaValue>());
        expect_pending(success);
        ASSERT_TRUE(remote.second.fulfill(Json(53)));
        auto successfulResult = success.result();
        ASSERT_TRUE(successfulResult);
        ASSERT_TRUE(*successfulResult);
        EXPECT_EQ(**successfulResult, Json(53));
    });

const GameTestRegistration WORKER_STARTUP_FAILURE(
    "LuaComponentLifecycle", "ActualFailedWorkerSettlesMessagesAndPublishesRecyclableOnExit",
    [](GameTest& fixture) {
        LuaMessageScript parent(fixture.root());
        auto created = [&] {
            EntityTraceScope creator(127, "message", "launch");
            return ScriptableThread::create(JsonObject{{"name", "startup-failure"},
                                                       {"scripts", false}},
                                            parent);
        }();
        ASSERT_TRUE(created) << created.error().what();
        auto worker = std::move(*created);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(worker->stop()); });
        auto accepted = RpcPromise<Json>::make_pair();
        ASSERT_TRUE(worker->pass_message({"queued-before-start", {}, accepted.second}));
        expect_pending(accepted.first);
        testing::TestPartResultArray errors;
        {
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ALL_THREADS, &errors);
            auto started = worker->start();
            ASSERT_TRUE(started);
            ASSERT_TRUE(*started);
            // Join waits for the actual OS worker, not a fabricated failure flag.
            auto joined = worker->join();
            ASSERT_TRUE(joined);
            EXPECT_TRUE(*joined);
        }
        ASSERT_EQ(errors.size(), 1);
        std::string_view logged = errors.GetTestPartResult(0).message();
        EXPECT_TRUE(logged.contains("#127: message \"launch\"")) << logged;
        EXPECT_TRUE(logged.contains("thread \"startup-failure\"")) << logged;
        EXPECT_TRUE(worker->error_occurred());
        EXPECT_TRUE(worker->should_expire());
        EXPECT_TRUE(worker->is_joined());
        expect_promise_failure(accepted.first);
        expect_promise_status(accepted.first, RpcPromiseStatus::Failed);
        auto late = RpcPromise<Json>::make_pair();
        ASSERT_TRUE(worker->pass_message({"after-failure", {}, late.second}));
        expect_promise_failure(late.first);
        expect_promise_status(late.first, RpcPromiseStatus::Failed);
        ASSERT_TRUE(worker->stop());
        cleanup.release();
    });

const GameTestRegistration DEFERRED_WORLD_SHUTDOWN(
    "LuaComponentLifecycle", "DeferredWorldShutdownKeepsCapabilitiesThroughLuaHooks",
    [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        LuaStoredEntityScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("retire", [&] { return component.uninit(); }));
        ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
        ASSERT_TRUE(component.init(**world));
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    function uninit() storage.width = world.size()[1] end
    message.setHandler("retire", function()
      host.retire()
      return world.size()[1]
    end)
  )LUA"));
        expect_response(component.handle_message("retire", true), Json(2048));
        EXPECT_FALSE(component.initialized());
        auto saved = component.get_script_storage();
        ASSERT_TRUE(saved);
        EXPECT_EQ(*saved, (JsonObject{{"width", 2048}}));
    });

const GameTestRegistration DEFERRED_CALLBACK_REMOVAL(
    "LuaComponentLifecycle", "DeferredUninitKeepsHostServicesUntilShutdownHookReturns",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        int cleanups = 0;
        LuaCallbacks capability;
        ASSERT_TRUE(capability.register_callback("cleanup", [&] { ++cleanups; }));
        ASSERT_TRUE(component.add_callbacks("capability", capability));
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("close", [&]() -> std::expected<void, StarException> {
            auto stopped = component.uninit();
            if (!stopped)
                return stopped;
            auto removed = component.remove_callbacks("capability");
            if (!removed)
                return std::unexpected(std::move(removed.error()));
            return {};
        }));
        ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
      function uninit() capability.cleanup() end
      message.setHandler("close", function()
        host.close()
        return "closed"
      end)
    )LUA"));
        auto saved = component.context()->get_path<LuaFunction>("capability.cleanup");
        ASSERT_TRUE(saved);
        expect_response(component.handle_message("close", true), Json("closed"));
        EXPECT_EQ(cleanups, 1);
        EXPECT_FALSE(component.initialized());
        EXPECT_FALSE(saved->invoke<LuaValue>());
        ASSERT_TRUE(component.add_callbacks("capability", capability));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>("function uninit() capability.cleanup() end"));
        ASSERT_TRUE(component.uninit());
        EXPECT_EQ(cleanups, 2);
    });

struct FailingLuaLogTag {
    static constexpr std::string_view name() {
        return "FailingLuaLog";
    }
};
using FailingLuaLog = StarError<FailingLuaLogTag, StarException>;

const GameTestRegistration VEHICLE_ANIMATION_SHUTDOWN(
    "LuaComponentLifecycle", "RetainedClientVehicleShutsDownAnimationBeforeDetaching",
    [](GameTest& fixture) {
        struct Drawables final : NullRenderCallback {
            std::expected<void, StarException> add_drawable(Drawable, EntityRenderLayer) override {
                ++count;
                return {};
            }
            unsigned count = 0;
        };
        class ShutdownLog final : public LogSink {
        public:
            ShutdownLog() {
                set_level(LogLevel::Info);
            }
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (level == LogLevel::Info) {
                    if (message == "vehicle probe behavior shutdown" && failBehavior)
                        return std::unexpected(
                            FailingLuaLog("vehicle behavior shutdown log failed"));
                    if (message.starts_with("vehicle probe animation shutdown: "))
                        animationHooks.emplace_back(message);
                }
                return {};
            }
            bool failBehavior = false;
            std::vector<std::string> animationHooks;
        };

        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto write = [&](String const& name, String const& content) {
            return File::write_file(content, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(write("_metadata", R"({"name":"vehicle_diagnostics"})"));
        ASSERT_TRUE(write("vehicle-shutdown-probe.vehicle", R"({
    "name":"vehicle-shutdown-probe", "clientEntityMode":"ClientMasterAllowed",
    "script":"/vehicle-shutdown-behavior.lua", "animationScript":"/vehicle-shutdown-animation.lua",
    "boundBox":[-1,-1,1,1], "slaveControlTimeout":1, "slaveControlHeartbeat":1,
    "movementSettings":{}, "animation":{"animatedParts":{"stateTypes":{},"parts":{}}}
  })"));
        ASSERT_TRUE(write("vehicle-shutdown-behavior.lua", R"LUA(
    function uninit()
      sb.logInfo("vehicle probe behavior shutdown")
    end
  )LUA"));
        ASSERT_TRUE(write("vehicle-shutdown-animation.lua", R"LUA(
    function init()
      self.id = entity.id()
      localAnimator.addJsonDrawable({line={{0,0},{1,1}}, width=1})
    end
    function uninit()
      assert(entity.id() == self.id and world.size()[1] > 0)
      assert(config.getParameter("name") == "vehicle-shutdown-probe")
      assert(animationConfig.animationParameter("missing", 73) == 73)
      sb.logInfo("vehicle probe animation shutdown: " .. self.id)
    end
  )LUA"));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = TestUniverse::create(**root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] {
            auto closed = (*universe)->close();
            EXPECT_TRUE(closed) << closed.error().what();
        });
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);
        auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!world->in_world()) {
            ASSERT_LT(std::chrono::steady_clock::now(), deadline);
            auto updated = (*universe)->update();
            ASSERT_TRUE(updated) << updated.error().what();
        }

        auto vehicles = (*root)->content().get<VehicleDatabase>();
        ASSERT_TRUE(vehicles) << vehicles.error().what();
        auto vehicle = (*vehicles)->create("vehicle-shutdown-probe", JsonObject{});
        ASSERT_TRUE(vehicle) << vehicle.error().what();
        (*vehicle)->set_position({8, 8});
        auto log = std::make_shared<ShutdownLog>();
        (*root)->logger().add_sink(log);
        auto removeSink = make_scope_exit([&] { (*root)->logger().remove_sink(log); });
        std::vector<std::string> expectedHooks;
        for (bool failBehavior : {true, false}) {
            SCOPED_TRACE(failBehavior);
            log->failBehavior = failBehavior;
            auto added = world->add_entity(*vehicle);
            ASSERT_TRUE(added) << added.error().what();
            auto id = (*vehicle)->entity_id();
            ASSERT_EQ(world->entity(id), *vehicle);
            Drawables active;
            ASSERT_TRUE((*vehicle)->render(active));
            EXPECT_EQ(active.count, 1u);

            auto removed = world->remove_entity(id, false);
            if (failBehavior) {
                ASSERT_FALSE(removed);
                EXPECT_TRUE(removed.error().is<LuaHostError>()) << removed.error().what();
                auto origin = removed.error().diagnostic_summary()->entity;
                ASSERT_TRUE(origin);
                EXPECT_EQ(origin->type, "vehicle");
                EXPECT_EQ(origin->id, id);
                EXPECT_EQ(origin->stage, "lua.uninit");
                EXPECT_EQ(origin->name, "vehicle-shutdown-probe");
                EXPECT_EQ(origin->configPath, "/vehicle-shutdown-probe.vehicle");
                EXPECT_TRUE(origin->configProvider.contains("vehicle_diagnostics"));
            } else {
                ASSERT_TRUE(removed) << removed.error().what();
            }
            EXPECT_FALSE(world->entity(id));
            EXPECT_FALSE((*vehicle)->in_world());
            expectedHooks.push_back("vehicle probe animation shutdown: " + std::to_string(id));
            EXPECT_EQ(log->animationHooks, expectedHooks);
            Drawables retired;
            ASSERT_TRUE((*vehicle)->render(retired));
            EXPECT_EQ(retired.count, 0u);
        }
    });

const GameTestRegistration LOGGING_FAILURE_CATEGORY(
    "LuaComponentLifecycle", "LoggingFailureRemainsInfrastructureFailure", [](GameTest& fixture) {
        class FailingSink final : public LogSink {
        public:
            FailingSink() {
                set_level(LogLevel::Error);
            }
            std::expected<void, StarException> log(std::string_view, LogLevel) override {
                return std::unexpected(FailingLuaLog("log sink unavailable"));
            }
        };
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(
            component.eval<LuaValue>("function fail() error('original script failure') end"));
        auto sink = std::make_shared<FailingSink>();
        fixture.root().logger().add_sink(sink);
        auto removeSink = make_scope_exit([&] { fixture.root().logger().remove_sink(sink); });
        auto result = [&] {
            // Sink iteration may fail before the test reporter receives the log.
            testing::TestPartResultArray errors;
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ALL_THREADS, &errors);
            return component.invoke<LuaValue>("fail");
        }();
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().is<FailingLuaLog>());
        EXPECT_FALSE(result.error().is<LuaException>());
        EXPECT_FALSE(component.initialized());
    });

const GameTestRegistration NATIVE_LOGGING_FAILURE(
    "LuaComponentLifecycle", "InfoSinkFailureIsNotRecoveredAsScriptError", [](GameTest& fixture) {
        class InfoFailingSink final : public LogSink {
        public:
            InfoFailingSink() {
                set_level(LogLevel::Info);
            }
            unsigned writes = 0;
            std::expected<void, StarException> log(std::string_view, LogLevel level) override {
                if (level == LogLevel::Info) {
                    ++writes;
                    return std::unexpected(FailingLuaLog("info sink unavailable"));
                }
                return {};
            }
        };
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaBaseComponent script(fixture.root());
        ASSERT_TRUE(script.set_lua_root(*luaRoot));
        ASSERT_TRUE(script.init());
        ASSERT_TRUE(script.eval<LuaValue>("function write() sb.logInfo('native info write') end"));
        auto sink = std::make_shared<InfoFailingSink>();
        fixture.root().logger().add_sink(sink);
        auto removed = make_scope_exit([&] { fixture.root().logger().remove_sink(sink); });
        auto result = expect_logged_failure(
            [&] { return recover_lua_script_error(script.invoke<Json>("write")); },
            "info sink unavailable");
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().is<LuaHostError>());
        EXPECT_EQ(sink->writes, 1u);
        EXPECT_FALSE(script.initialized());
    });

const GameTestRegistration DEFERRED_LIFECYCLE(
    "LuaComponentLifecycle", "ExplicitLifecycleReentryDefersRetirementUntilHandlerReturns",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("reinit", [&] { return component.init(); }));
        ASSERT_TRUE(host.register_callback("uninit", [&] { return component.uninit(); }));
        ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    self.marker = "before reinit"
    message.setHandler("reinit", function()
      host.reinit()
      return self.marker
    end)
  )LUA"));
        expect_response(component.handle_message("reinit", true), Json("before reinit"));
        expect_no_response(component.handle_message("reinit", true));
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    self.marker = "before uninit"
    function uninit()
      host.uninit()
      host.reinit()
    end
    message.setHandler("uninit", function()
      host.uninit()
      return self.marker
    end)
  )LUA"));
        expect_response(component.handle_message("uninit", true), Json("before uninit"));
        EXPECT_FALSE(component.initialized());
        expect_no_response(component.handle_message("uninit", true));
        EXPECT_TRUE(component.initialized());
    });

const GameTestRegistration ACTOR_INTENT_REPLAY(
    "LuaComponentBindings", "ActorIntentsReplayIndependentlyAcrossDecisionFrames",
    [](GameTest& fixture) {
        auto file = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*file));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ActorMovementParameters params;
        params.gravityEnabled = false;
        params.collisionEnabled = false;
        params.frictionEnabled = false;
        auto controller = ActorMovementController::create(fixture.root(), params);
        ASSERT_TRUE(controller);
        auto& body = **controller;
        body.init(**world);
        auto release = make_scope_exit([&] { body.uninit(); });
        body.set_position({1024, 1024});
        LuaActorScript slow(fixture.root()), fast(fixture.root());
        auto stop = make_scope_exit([&] {
            EXPECT_TRUE(fast.uninit());
            EXPECT_TRUE(slow.uninit());
        });
        for (auto& actor : {std::ref(slow), std::ref(fast)}) {
            ASSERT_TRUE(actor.get().add_actor_movement_callbacks(body));
            ASSERT_TRUE(actor.get().init(**world));
        }
        ASSERT_TRUE(slow.eval<LuaValue>(R"(
            script.setUpdateDelta(2)
            function update()
              if not self.sent then
                mcontroller.controlAcceleration({2,0})
                mcontroller.controlAcceleration({6,0})
                self.sent = true
              end
            end
        )"));
        ASSERT_TRUE(fast.eval<LuaValue>(R"(
            script.setUpdateDelta(1)
            mcontroller.setAutoClearControls(false)
            function update()
              self.tick = (self.tick or 0) + 1
              if self.tick == 1 then mcontroller.controlAcceleration({4,0}) end
              if self.tick == 4 then mcontroller.clearControls() end
            end
        )"));
        constexpr float DT = 0.125f;
        for (float expected : {1.5f, 3.f, 3.5f, 3.5f}) {
            body.set_timestep(DT);
            ASSERT_TRUE(slow.update(slow.update_dt(DT)));
            ASSERT_TRUE(fast.update(fast.update_dt(DT)));
            ASSERT_TRUE(body.tick_master(DT));
            EXPECT_FLOAT_EQ(body.x_velocity(), expected);
        }
    });

const GameTestRegistration ACTOR_PARAMETER_CODEC(
    "LuaComponentBindings", "ActorParametersRoundtripAndReachRealMovementControls",
    [](GameTest& fixture) {
        ActorMovementParameters parameters;
        parameters.stopOnFirstBounce = true;
        parameters.enableSurfaceSlopeCorrection = false;
        parameters.pathExploreRate = 23.5f;
        parameters.gravityMultiplier = 1.0f;
        parameters.airJumpProfile.jumpSpeed = 2.0f;
        parameters.airJumpProfile.jumpInitialPercentage = 1.0f;
        auto controller = ActorMovementController::create(fixture.root(), parameters);
        ASSERT_TRUE(controller) << controller.error().what();
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        (*controller)->init(**world);
        (*controller)->set_position(Vec2F(1024, 1024));
        auto unbind = make_scope_exit([&] { (*controller)->uninit(); });
        LuaActorScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.add_actor_movement_callbacks(**controller));
        ASSERT_TRUE(component.init(**world));
        ASSERT_TRUE(component.context()->set("roundtripInput", parameters));
        auto decoded = component.eval<ActorMovementParameters>("return roundtripInput");
        ASSERT_TRUE(decoded) << decoded.error().what();
        ASSERT_TRUE(*decoded);
        EXPECT_EQ((**decoded).stopOnFirstBounce, parameters.stopOnFirstBounce);
        EXPECT_EQ((**decoded).enableSurfaceSlopeCorrection,
                  parameters.enableSurfaceSlopeCorrection);
        EXPECT_EQ((**decoded).pathExploreRate, parameters.pathExploreRate);
        auto base = component.eval<Json>(R"LUA(
    local p = mcontroller.baseParameters()
    return {p.stopOnFirstBounce, p.enableSurfaceSlopeCorrection, p.pathExploreRate}
  )LUA");
        ASSERT_TRUE(base);
        ASSERT_TRUE(*base);
        EXPECT_EQ(**base, (Json(JsonArray{true, false, 23.5})));
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    function update()
      if self.sent then return end
      self.sent = true
      mcontroller.controlParameters({
        stopOnFirstBounce = false,
        enableSurfaceSlopeCorrection = true,
        airJumpProfile = {jumpSpeed = 12},
        frictionEnabled = false,
        gravityEnabled = false,
        collisionEnabled = false
      })
      mcontroller.controlParameters({
        airJumpProfile = {reJumpDelay = 0},
        gravityMultiplier = 0
      })
      mcontroller.controlJump(true)
    end
  )LUA"));
        ActorMovementParameters nativePatch;
        nativePatch.airJumpProfile.jumpInitialPercentage = 0.25f;
        (*controller)->control_parameters(nativePatch);
        ASSERT_TRUE(component.update<LuaValue>());
        ASSERT_TRUE((*controller)->tick_master(1.0f / 60.0f));
        // The jump uses the speed queued by Lua and the fraction
        // queued natively; later sparse patches must retain both.
        EXPECT_FLOAT_EQ((*controller)->y_velocity(), 3.0f);
        auto active = component.eval<Json>(R"LUA(
    local p = mcontroller.parameters()
    return {p.stopOnFirstBounce, p.enableSurfaceSlopeCorrection, p.gravityMultiplier}
  )LUA");
        ASSERT_TRUE(active);
        ASSERT_TRUE(*active);
        EXPECT_EQ(**active, (Json(JsonArray{false, true, 0})));
        ASSERT_TRUE(component.update<LuaValue>());
        ASSERT_TRUE((*controller)->tick_master(1.0f / 60.0f));
        auto restored = component.eval<Json>(R"LUA(
    local p = mcontroller.parameters()
    return {p.stopOnFirstBounce, p.enableSurfaceSlopeCorrection, p.gravityMultiplier}
  )LUA");
        ASSERT_TRUE(restored);
        ASSERT_TRUE(*restored);
        EXPECT_EQ(**restored, (Json(JsonArray{true, false, 1})));
    });

const GameTestRegistration CLEARED_MOD_BIND(
    "InputBindings", "ExplicitUnbindSurvivesReopeningInput", [](GameTest& fixture) {
        auto config = fixture.root().configuration();
        ASSERT_TRUE(config);
        auto original = (*config)->get("modBindings");
        ASSERT_TRUE(original);
        auto restore =
            make_scope_exit([&] { EXPECT_TRUE((*config)->set("modBindings", *original)); });
        ASSERT_TRUE((*config)->set("modBindings", JsonObject{}));
        auto input = Input::create(fixture.root());
        ASSERT_TRUE(input) << input.error().what();
        auto defaults = (*input)->get_default_binds("asterbound", "zoomIn");
        ASSERT_TRUE(defaults);
        ASSERT_NE(*defaults, Json(JsonArray{}));
        EXPECT_EQ((*input)->get_binds("asterbound", "zoomIn").value(), *defaults);
        ASSERT_TRUE((*input)->set_binds("asterbound", "zoomIn", JsonArray{}));
        auto reopened = Input::create(fixture.root());
        ASSERT_TRUE(reopened) << reopened.error().what();
        EXPECT_EQ((*reopened)->get_binds("asterbound", "zoomIn").value(), Json(JsonArray{}));
        ASSERT_TRUE((*reopened)->reset_binds("asterbound", "zoomIn"));
        EXPECT_EQ((*reopened)->get_binds("asterbound", "zoomIn").value(), *defaults);
    });

std::expected<Root::Settings, StarException> binding_test_settings(GameTest& fixture,
                                                                   String const& directory) {
    auto assets = File::relative_to(directory, "assets");
    if (auto r = File::create_directory(assets); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = File::write_file(String("[]"), File::relative_to(assets, "preload.config")); !r)
        return std::unexpected(std::move(r.error()));
    auto settings = private_root_settings(fixture.root_settings(), directory, {}, "input.config");
    settings.logDirectory = fixture.root_settings().logDirectory;
    settings.assetDirectories.clear();
    settings.assetSources = {assets};
    settings.assetsSettings.workerPoolSize = 1;
    return settings;
}

const GameTestRegistration DUNGEON_LUA_PROFILE(
    "LuaComponentLifecycle", "GenerationBreakdownSeparatesNestedSectorsAndSharedModuleHits",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = binding_test_settings(fixture, *directory);
        ASSERT_TRUE(settings);
        auto put = [&](String const& path, String const& data) {
            return File::write_file(data, File::relative_to(settings->assetSources[0], path));
        };
        ASSERT_TRUE(put("dependency.lua", "loads = (loads or 0) + 1"));
        ASSERT_TRUE(put("entry.lua", R"LUA(
            require("/dependency.lua")
            require("/dependency.lua")
            function init()
              assert(loads == 1 and inherited.value() == 17)
              self.started = host.start()
            end
        )LUA"));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root);
        auto lua = LuaRoot::create(**root);
        ASSERT_TRUE(lua);
        LuaCallbacks inherited;
        ASSERT_TRUE(inherited.register_callback("value", [] { return 17; }));
        (*lua)->add_callbacks("inherited", inherited);
        LuaMessageScript outer(**root), inner(**root);
        auto stop = make_scope_exit([&] {
            EXPECT_TRUE(outer.uninit());
            EXPECT_TRUE(inner.uninit());
        });
        ASSERT_TRUE(outer.set_lua_root(*lua));
        ASSERT_TRUE(inner.set_lua_root(*lua));
        ASSERT_TRUE(outer.set_script("/entry.lua"));
        ASSERT_TRUE(inner.set_script("/dependency.lua"));
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("start", [&] {
            generation::Scope nested(generation::Stage::Micro);
            return inner.init();
        }));
        ASSERT_TRUE(outer.add_callbacks("host", std::move(host)));

        generation::gProfile.emplace();
        auto& details = generation::gDetails.emplace();
        auto reset = make_scope_exit([] {
            generation::gDetails.reset();
            generation::gProfile.reset();
        });
        {
            generation::Scope stage(generation::Stage::Dungeons);
            auto started = outer.init();
            ASSERT_TRUE(started && *started);
            EXPECT_EQ(outer.context()->eval<bool>("self.started"), true);
            EXPECT_EQ(inner.context()->eval<int>("loads"), 1);
            // A standalone builder context in the same stage is not a component.
            ASSERT_TRUE((*lua)->create_context(String("/dependency.lua")));
        }

        using enum generation::Detail;
        auto calls = [](auto const& timings, generation::Detail detail) {
            return timings[std::size_t(detail)].calls;
        };
        EXPECT_EQ(calls(details.large, LuaInit), 1u);
        EXPECT_EQ(calls(details.large, LuaInherited), 1u);
        EXPECT_EQ(calls(details.large, LuaCache), 2u);
        EXPECT_EQ(calls(details.large, LuaMiss), 2u);
        EXPECT_EQ(calls(details.micro, LuaCache), 1u);
        EXPECT_EQ(calls(details.micro, LuaMiss), 0u);
        EXPECT_EQ(calls(details.micro, LuaAbsent), 1u);
        EXPECT_EQ(calls(details.micro, LuaInit), 0u);
        auto accounted = [](auto const& timings) {
            generation::Clock::duration sum{};
            for (auto const& timing : timings)
                sum += timing.self;
            return sum;
        };
        auto nested =
            generation::gProfile->timings[std::size_t(generation::Stage::Micro)].inclusive;
        EXPECT_EQ(accounted(details.large) + nested, details.large[std::size_t(Lua)].inclusive);
        EXPECT_EQ(accounted(details.micro), details.micro[std::size_t(Lua)].inclusive);
    });

const GameTestRegistration LUA_CONTENT_PUBLICATION(
    "LuaComponentLifecycle", "CandidateIsolationAndNestedReloadUseOnePublication",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = binding_test_settings(fixture, *directory);
        ASSERT_TRUE(settings);
        auto assets = settings->assetSources[0];
        auto put = [&](String const& path, String const& data) {
            return File::write_file(data, File::relative_to(assets, path));
        };
        ASSERT_TRUE(put("_metadata", R"({"name":"LuaPublication"})"));
        ASSERT_TRUE(put("version.config", R"({"version":1})"));
        ASSERT_TRUE(put("lazy.lua", "lazy = 1"));
        ASSERT_TRUE(put("probe.lua", R"LUA(
            function version()
              self.calls = (self.calls or 0) + 1
              return {1, root.assetJson("/version.config").version, self.calls}
            end
            function publish()
              local nested = host.reload()
              require("/lazy.lua")
              return {nested, version(), lazy}
            end
        )LUA"));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto lua = LuaRoot::create(root);
        ASSERT_TRUE(lua) << lua.error().what();
        LuaMessageScript outer(root), inner(root);
        auto stop = make_scope_exit([&] {
            EXPECT_TRUE(outer.uninit());
            EXPECT_TRUE(inner.uninit());
        });
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("reload", [&]() -> std::expected<Json, StarException> {
            if (auto result = root.hot_reload(); !result)
                return std::unexpected(std::move(result.error()));
            auto nested = inner.invoke<Json>("version");
            if (!nested)
                return std::unexpected(std::move(nested.error()));
            if (!*nested)
                return std::unexpected(StarException("Nested Lua session retired during reload"));
            return std::move(**nested);
        }));
        ASSERT_TRUE(outer.add_callbacks("host", std::move(host)));
        for (auto component : {std::ref(outer), std::ref(inner)}) {
            ASSERT_TRUE(component.get().set_lua_root(*lua));
            ASSERT_TRUE(component.get().set_script("/probe.lua"));
            ASSERT_TRUE(component.get().init());
        }
        auto expectVersion = [](LuaMessageScript& component, Json const& expected) {
            auto result = component.invoke<Json>("version");
            ASSERT_TRUE(result) << result.error().what();
            ASSERT_TRUE(*result);
            EXPECT_EQ(**result, expected);
        };
        expectVersion(outer, JsonArray{1, 1, 1});
        ASSERT_TRUE(
            outer.eval<bool>("root.setModStorage('saved', 17, 'LuaPublication'); return true"));
        auto old = root.content().capture();
        ASSERT_TRUE(put("version.config", R"({"version":2})"));
        ASSERT_TRUE(put("lazy.lua", "lazy = 2"));
        ASSERT_TRUE(put("probe.lua", R"LUA(
            function version()
              require("/lazy.lua")
              return {2, root.assetJson("/version.config").version, lazy}
            end
        )LUA"));

        // A real candidate VM can read new files and saved state but cannot
        // mutate the live session, configuration, storage or launch workers.
        auto validator =
            std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
                auto staged = LuaRoot::create(root);
                if (!staged)
                    return std::unexpected(std::move(staged.error()));
                LuaMessageScript candidate(root);
                auto retire = make_scope_exit([&] { EXPECT_TRUE(candidate.uninit()); });
                if (auto set = candidate.set_lua_root(*staged); !set)
                    return std::unexpected(std::move(set.error()));
                if (auto set = candidate.set_script("/probe.lua"); !set)
                    return std::unexpected(std::move(set.error()));
                if (auto init = candidate.init(); !init)
                    return std::unexpected(std::move(init.error()));
                auto probe = candidate.eval<bool>(R"LUA(
                local v = version()
                return v[1] == 2 and v[2] == 2 and v[3] == 2
                  and root.getModStorage("saved", "LuaPublication") == 17
                  and not pcall(root.setModStorage, "saved", 18, "LuaPublication")
                  and not pcall(root.clearModStorage, "LuaPublication")
                  and not pcall(root.flushModStorage)
                  and not pcall(root.setConfiguration, "probe", 2)
                  and not pcall(root.setConfigurationPath, "probe", 2)
                  and not pcall(threads.create, {name = "probe", scripts = {}})
            )LUA");
                if (!probe)
                    return std::unexpected(std::move(probe.error()));
                if (!probe->value_or(false))
                    return std::unexpected(StarException("Unexpected Lua validation capabilities"));
                if ((*lua)->create_context("/probe.lua") || outer.invoke<Json>("version"))
                    return std::unexpected(StarException("Validator entered a live session"));
                return std::unexpected(StarException("Rejected staged Lua content"));
            });
        auto validation = root.subscribe_validation(validator);
        auto failed = root.hot_reload();
        ASSERT_FALSE(failed);
        ASSERT_TRUE(std::string_view(failed.error().what()).contains("Rejected staged Lua content"))
            << failed.error().what();
        validation.disconnect();
        EXPECT_EQ(root.assets_generation(), old.publication());
        EXPECT_TRUE((*lua)->script_loaded("/probe.lua"));
        EXPECT_EQ(outer.eval<int>("root.getModStorage('saved', 'LuaPublication')"), 17);
        expectVersion(outer, JsonArray{1, 1, 2});

        auto published = outer.invoke<Json>("publish");
        ASSERT_TRUE(published) << published.error().what();
        EXPECT_EQ(*published,
                  std::optional<Json>(JsonArray{JsonArray{1, 1, 1}, JsonArray{1, 1, 3}, 1}));
        EXPECT_NE(root.assets_generation(), old.publication());
        EXPECT_FALSE((*lua)->script_loaded("/lazy.lua"));
        expectVersion(outer, JsonArray{2, 2, 2});
        expectVersion(inner, JsonArray{2, 2, 2});
        {
            auto binding = old.bind();
            auto previous = (*lua)->create_context(StringList{"/probe.lua", "/lazy.lua"});
            ASSERT_TRUE(previous) << previous.error().what();
            EXPECT_EQ(previous->eval<int>("lazy"), 1);
        }
        auto current = (*lua)->create_context("/lazy.lua");
        ASSERT_TRUE(current) << current.error().what();
        EXPECT_EQ(current->eval<int>("lazy"), 2);
    });

const GameTestRegistration FAILED_BINDING_RELOAD(
    "InputBindings", "FailedAssetReloadKeepsHeldEntriesAndMappings", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = binding_test_settings(fixture, *directory);
        ASSERT_TRUE(settings);
        auto const& assets = settings->assetSources[0];
        ASSERT_TRUE(File::write_file(String(R"({"test":{"binds":{"hold":{"tags":["held"]}}}})"),
                                     File::relative_to(assets, "tags.binds")));
        auto path = File::relative_to(assets, "controls.binds");
        ASSERT_TRUE(File::write_file(
            String(R"({"test":{"binds":{"hold":{"default":[42,{"type":"key","value":"A"}]}}}})"),
            path));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root);
        auto config = (*root)->configuration();
        ASSERT_TRUE(config);
        // A nonempty override containing only malformed descriptors still falls back.
        ASSERT_TRUE((*config)->set("modBindings",
                                   JsonObject{{"test", JsonObject{{"hold", JsonArray{false}}}}}));
        auto input = Input::create(**root);
        ASSERT_TRUE(input) << input.error().what();
        Json keyA = JsonArray{JsonObject{{"type", "key"}, {"value", "A"}}};
        EXPECT_EQ((*input)->get_binds("test", "hold"), keyA);
        (*input)->handle_input(KeyDownEvent{Key::A, KeyMod::NoMod}, false);
        ASSERT_TRUE((*input)->bind_held("test", "hold"));
        EXPECT_EQ((*input)->get_tag("held"), 1u);

        // The Root listener must not publish partially rebuilt state.
        ASSERT_TRUE(File::write_file(String(R"({"test":{"binds":{"broken":{"tags":17}}}})"), path));
        EXPECT_FALSE((*root)->reload());
        EXPECT_EQ((*input)->get_default_binds("test", "hold"), keyA);
        EXPECT_FALSE((*input)->get_binds("test", "broken"));
        EXPECT_TRUE((*input)->bind_held("test", "hold"));
        EXPECT_EQ((*input)->get_tag("held"), 1u);
        (*input)->handle_input(KeyUpEvent{Key::A}, true);
        EXPECT_EQ((*input)->bind_up("test", "hold"), 1u);
        (*input)->finish_tick();
        EXPECT_EQ((*input)->get_tag("held"), 0u);
        (*input)->handle_input(KeyDownEvent{Key::A, KeyMod::NoMod}, false);
        EXPECT_TRUE((*input)->bind_held("test", "hold"));

        ASSERT_TRUE(File::write_file(
            String(R"({"test":{"binds":{"hold":{"default":[{"type":"key","value":"B"}]}}}})"),
            path));
        ASSERT_TRUE((*root)->reload());
        EXPECT_FALSE((*input)->bind_held("test", "hold"));
        EXPECT_EQ((*input)->get_tag("held"), 0u);
        (*input)->handle_input(KeyDownEvent{Key::A, KeyMod::NoMod}, false);
        EXPECT_FALSE((*input)->bind_down("test", "hold"));
        (*input)->handle_input(KeyDownEvent{Key::B, KeyMod::NoMod}, false);
        EXPECT_EQ((*input)->bind_down("test", "hold"), 1u);
    });

const GameTestRegistration LITERAL_BINDING_IDS(
    "InputBindings", "LiteralOverridesPreserveSiblingsAcrossColdStart", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = binding_test_settings(fixture, *directory);
        ASSERT_TRUE(settings);
        ASSERT_TRUE(
            File::write_file(String(R"({"cat.a[0]":{"binds":{
    "do.[1]":{"default":[{"type":"key","value":"A"}]}, "also.b":{}
  }}})"),
                             File::relative_to(settings->assetSources[0], "literal.binds")));
        String category = "cat.a[0]", action = "do.[1]";
        Json keyB = JsonArray{JsonObject{{"type", "key"}, {"value", "B"}}};
        Json empty = JsonArray{};
        Json originals = JsonObject{{"cat", 12}, {category, JsonObject{{"keep[0]", 34}}}};
        Json expected =
            JsonObject{{"cat", 12},
                       {category, JsonObject{{"keep[0]", 34}, {action, empty}, {"also.b", keyB}}}};
        Json game = JsonObject{{"same.id", JsonArray{17}}};
        {
            auto root = Root::create(*settings);
            ASSERT_TRUE(root);
            auto config = (*root)->configuration();
            ASSERT_TRUE(config);
            ASSERT_TRUE((*config)->set("bindings", game));
            ASSERT_TRUE((*config)->set("modBindings", originals));
            auto first = Input::create(**root);
            auto second = Input::create(**root);
            ASSERT_TRUE(first && second);
            (*first)->handle_input(KeyDownEvent{Key::A, KeyMod::NoMod}, false);
            ASSERT_TRUE((*first)->bind_held(category, action));
            auto revision = (*config)->snapshot().revision;
            EXPECT_FALSE(
                (*first)->set_binds(category, action,
                                    JsonArray{JsonObject{{"type", "key"}, {"value", "C"}}, 17}));
            EXPECT_EQ((*config)->snapshot().revision, revision);
            EXPECT_EQ((*config)->get("modBindings"), originals);
            EXPECT_TRUE((*first)->bind_held(category, action));
            ASSERT_TRUE((*first)->set_binds(category, action, empty));
            EXPECT_FALSE((*first)->bind_held(category, action));
            ASSERT_TRUE(
                (*second)->set_binds(category, "also.b",
                                     JsonArray{JsonObject{{"type", "key"}, {"value", "b"}}}));
            EXPECT_EQ((*config)->snapshot().revision, revision + 2);
            EXPECT_EQ((*config)->get("modBindings"), expected);
        }
        auto reopened = Root::create(std::move(*settings));
        ASSERT_TRUE(reopened);
        auto config = (*reopened)->configuration();
        ASSERT_TRUE(config);
        auto input = Input::create(**reopened);
        ASSERT_TRUE(input);
        EXPECT_EQ((*config)->get("bindings"), game);
        EXPECT_EQ((*config)->get("modBindings"), expected);
        EXPECT_EQ((*input)->get_binds(category, action), empty);
        EXPECT_EQ((*input)->get_binds(category, "also.b"), keyB);
        ASSERT_TRUE((*input)->reset_binds(category, action));
        EXPECT_EQ((*input)->get_binds(category, action),
                  Json(JsonArray{JsonObject{{"type", "key"}, {"value", "A"}}}));
        EXPECT_EQ((*input)->get_binds(category, "also.b"), keyB);
    });

const GameTestRegistration MIGRATED_BINDINGS(
    "InputBindings", "LegacyActionsMigrateOnceAcrossColdStart", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = binding_test_settings(fixture, *directory);
        ASSERT_TRUE(settings);
        ASSERT_TRUE(
            File::write_file(String(R"({"asterbound":{"binds":{"zoomIn":{},"pushToTalk":{}}}})"),
                             File::relative_to(settings->assetSources[0], "camera.binds")));
        Json key = JsonArray{JsonObject{{"type", "key"}, {"value", "B"}}};
        Json saved = JsonObject{{"opensb",
                                 JsonObject{{"zoomIn", key}, {"pushToTalk", key}, {"custom", key}}},
                                {"asterbound", JsonObject{{"zoomIn", JsonArray{}}}},
                                {"other", 17}};
        Json expected =
            JsonObject{{"opensb", JsonObject{{"custom", key}}},
                       {"asterbound", JsonObject{{"zoomIn", JsonArray{}}, {"pushToTalk", key}}},
                       {"other", 17}};
        for (bool first : {true, false}) {
            auto root = Root::create(*settings);
            ASSERT_TRUE(root);
            auto config = (*root)->configuration();
            ASSERT_TRUE(config);
            if (first)
                ASSERT_TRUE((*config)->set("modBindings", saved));
            auto revision = (*config)->snapshot().revision;
            auto input = Input::create(**root);
            ASSERT_TRUE(input);
            EXPECT_EQ((*config)->get("modBindings"), expected);
            EXPECT_EQ((*config)->snapshot().revision, revision + (first ? 1 : 0));
            (*input)->handle_input(KeyDownEvent{Key::B, KeyMod::NoMod}, false);
            EXPECT_TRUE((*input)->bind_held("asterbound", "pushToTalk"));
            EXPECT_FALSE((*input)->bind_held("asterbound", "zoomIn"));
        }
    });

const GameTestRegistration FAILED_BINDING_WRITE(
    "InputBindings", "FailedConfigurationReloadKeepsWritableBindingsAndHeldSource",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = binding_test_settings(fixture, *directory);
        ASSERT_TRUE(settings);
        auto path = File::relative_to(settings->storageDirectory, *settings->runtimeConfigFile);
        ASSERT_TRUE(File::write_file(
            String(R"({"test":{"binds":{"hold":{"default":[{"type":"key","value":"A"}]}}}})"),
            File::relative_to(settings->assetSources[0], "controls.binds")));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root);
        auto input = Input::create(**root);
        ASSERT_TRUE(input);
        Json keyB = JsonArray{JsonObject{{"type", "key"}, {"value", "B"}}};
        Json keyC = JsonArray{JsonObject{{"type", "key"}, {"value", "C"}}};
        ASSERT_TRUE((*input)->set_binds("test", "hold", keyB));
        ASSERT_TRUE((*root)->reload());
        auto published = (*root)->configuration();
        ASSERT_TRUE(published);
        auto original = File::read_file_string(path);
        ASSERT_TRUE(original);
        (*input)->handle_input(KeyDownEvent{Key::B, KeyMod::NoMod}, false);
        ASSERT_TRUE((*input)->bind_held("test", "hold"));

        // Real configuration load failure: corrupt input cannot be backed up over a directory.
        ASSERT_TRUE(File::create_directory(path + ".old"));
        ASSERT_TRUE(File::write_file(String("{broken"), path));
        ASSERT_FALSE((*root)->reload());
        auto retained = (*root)->configuration();
        ASSERT_TRUE(retained);
        EXPECT_EQ(*retained, *published);
        EXPECT_EQ((*input)->get_binds("test", "hold"), keyB);
        EXPECT_TRUE((*input)->bind_held("test", "hold"));
        (*input)->handle_input(KeyUpEvent{Key::B}, true);
        EXPECT_EQ((*input)->bind_up("test", "hold"), 1u);

        ASSERT_TRUE((*input)->set_binds("test", "hold", keyC));
        EXPECT_EQ((*input)->get_binds("test", "hold"), keyC);
        ASSERT_TRUE((*input)->reset_binds("test", "hold"));
        auto defaults = (*input)->get_default_binds("test", "hold");
        ASSERT_TRUE(defaults);
        EXPECT_EQ((*input)->get_binds("test", "hold"), *defaults);
        ASSERT_TRUE(File::write_file(*original, path));
        ASSERT_TRUE((*input)->set_binds("test", "hold", keyC));
        EXPECT_FALSE((*input)->bind_up("test", "hold"));
        (*input)->handle_input(KeyDownEvent{Key::C, KeyMod::NoMod}, false);
        EXPECT_TRUE((*input)->bind_held("test", "hold"));
    });

const GameTestRegistration LUA_WORLD_PERMISSIONS(
    "LuaEntityBindings", "WorldPermissionsFollowTheOperationNotTheScriptHost",
    [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto created = WorldServer::create(fixture.root(), Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { close_origin_server(fixture, world); });
        auto admitted = world.add_client(ORIGIN_OWNER, SpawnTargetPosition(Vec2F(64, 64)), false);
        ASSERT_TRUE(admitted && *admitted);

        // The same server-owned host runs both autonomous code and client requests.
        auto host = Stagehand::create(fixture.root(), JsonObject{{"type", "PermissionProbe"},
                                                                 {"position", JsonArray{64, 64}},
                                                                 {"scripts", JsonArray{}}});
        ASSERT_TRUE(host);
        ASSERT_TRUE(world.add_entity(*host));
        auto run = [&](String const& source) {
            auto result = (*host)->eval_script(source);
            ASSERT_TRUE(result) << result.error().what();
            ASSERT_TRUE(*result && std::holds_alternative<bool>(**result));
            EXPECT_TRUE(std::get<bool>(**result));
        };
        run(R"LUA(
          assert(world.permissionConnection() == 0 and world.havePermission())
          assert(world.connectionHasPermission(0) and not world.connectionHasPermission(2))
          assert(not pcall(world.havePermission, "Unknown"))
          assert(not pcall(world.connectionHasPermission, 1, "Unknown"))
          assert(not pcall(world.setConnectionHasPermission, 1, "Unknown", false))
          assert(not pcall(world.setConnectionHasPermission, 1, "Build", "false"))
          for _, id in ipairs({-65535, 65537, 1.5}) do
            assert(not pcall(world.connectionHasPermission, id))
            assert(not pcall(world.setConnectionHasPermission, id, "Build", false))
          end
          assert(world.connectionHasPermission(1))
          world.setConnectionHasPermission(1, "Containers", false)
          assert(world.connectionHasPermission(1, "Container"))
          world.setConnectionHasPermission(1, "Build", false)
          assert(not world.connectionHasPermission(1, "Container"))
          world.setConnectionHasPermission(1, "Container", true)
          assert(world.connectionHasPermission(1, "Containers"))
          world.setConnectionHasPermission(1, "Interact", false)
          assert(not world.connectionHasPermission(1, "Containers"))
          world.setProperty("permissionProbe", "server")
          world.setExpiryTime(47)
          stagehand.setUniqueId("original")
          return entity.uniqueId() == "original"
        )LUA");
        auto sender = world.connection_origin(ORIGIN_OWNER);
        {
            OperationScope request(world, sender);
            run(R"LUA(
              assert(world.permissionConnection() == 1)
              world.setConnectionHasPermission(1, "Build", true, 0)
              assert(not world.havePermission() and not world.havePermission("Interact"))
              assert(not world.havePermission("Container"))
              world.setProperty("permissionProbe", "client")
              world.setExpiryTime(0)
              world.setUniqueId(entity.id(), "world-write")
              stagehand.setUniqueId("self-write")
              assert(not world.placeMaterial({64, 64}, "foreground", "dirt"))
              assert(not world.replaceMaterials({}, "foreground", "dirt"))
              assert(not world.spawnLiquid({64, 64}, 1, 1))
              local placement = world.enqueuePlacement({})
              assert(placement:finished() and not placement:succeeded())
              return entity.uniqueId() == "original" and world.expiryTime() == 47
                  and world.getProperty("permissionProbe") == "server"
            )LUA");
        }
        run(R"LUA(
          world.setConnectionHasPermission(1, "Build", true)
          return world.connectionHasPermission(1)
        )LUA");
        {
            OperationScope request(world, sender);
            run(R"LUA(
              world.setConnectionHasPermission(1, "Build", false)
              world.setProperty("permissionProbe", "allowed")
              return world.havePermission() and world.getProperty("permissionProbe") == "allowed"
            )LUA");
        }
        ASSERT_TRUE(world.remove_client(ORIGIN_OWNER));
        auto rejoined = world.add_client(ORIGIN_OWNER, SpawnTargetPosition(Vec2F(64, 64)), false);
        ASSERT_TRUE(rejoined && *rejoined);
        OperationScope stale(world, sender);
        run(R"LUA(
          world.setProperty("permissionProbe", "stale")
          return world.permissionConnection() == 1 and world.connectionHasPermission(1)
              and not world.havePermission() and world.getProperty("permissionProbe") == "allowed"
        )LUA");
    });

const GameTestRegistration LUA_ENTITY_IDENTIFIERS(
    "LuaEntityBindings", "EmbeddedNullIdentifiersSurviveFreshAndRestartedEngines",
    [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto database = fixture.root().content().get<NpcDatabase>();
        ASSERT_TRUE(database);
        auto variant =
            (*database)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject());
        ASSERT_TRUE(variant);
        auto npc = (*database)->create_npc(std::move(*variant));
        ASSERT_TRUE(npc);
        ASSERT_TRUE((*world)->add_entity(*npc));
        String identifier(std::string_view("\0before\0\0after\0", 15));
        (*npc)->set_unique_id(identifier);
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        for (bool restart : {false, true}) {
            SCOPED_TRACE(restart ? "restarted engine" : "fresh engine");
            if (restart)
                ASSERT_TRUE((*luaRoot)->restart());
            auto context = (*luaRoot)->lua_engine().create_context();
            ASSERT_TRUE(context);
            auto callbacks =
                lua_bindings::make_world_callbacks(fixture.root().spatial_logger(), **world);
            ASSERT_TRUE(callbacks);
            ASSERT_TRUE(context->set_callbacks("world", *callbacks));
            ASSERT_TRUE(context->set("id", (*npc)->entity_id()));
            // A nil ID must fail conversion, not clear the existing unique ID.
            auto rejected = context->eval<bool>("return not pcall(world.setUniqueId, id, nil)");
            ASSERT_TRUE(rejected) << rejected.error().what();
            EXPECT_TRUE(*rejected);
            auto identifiers =
                context->eval<Json>("{world.entityUniqueId(id), world.entity(id):uniqueId()}");
            ASSERT_TRUE(identifiers) << identifiers.error().what();
            EXPECT_EQ(*identifiers, Json(JsonArray{identifier, identifier}));
            auto lengths =
                context->eval<Json>("{#world.entityUniqueId(id), #world.entity(id):uniqueId()}");
            ASSERT_TRUE(lengths);
            EXPECT_EQ(*lengths, Json(JsonArray{15, 15}));
        }
    });

const GameTestRegistration CHAINED_REPLY_SHUTDOWN(
    "LuaComponentLifecycle", "ClosingSessionSettlesChainedReplyAndIgnoresLateCompletion",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        auto remote = RpcPromise<Json>::make_pair();
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("promise", [&] { return remote.first; }));
        ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
      threads.setMessageHandler("async", function() return host.promise() end)
    )LUA"));
        auto response = component.thread_pass_message("worker", "async", {});
        ASSERT_TRUE(component.update<LuaValue>());
        expect_pending(response);
        ASSERT_TRUE(component.uninit());
        EXPECT_EQ(response.finished(), true);
        expect_promise_status(response, RpcPromiseStatus::Cancelled);
        expect_promise_status(remote.first, RpcPromiseStatus::Pending);
        EXPECT_EQ(response.succeeded(), false);
        ASSERT_TRUE(remote.second.fulfill(Json(53)));
        EXPECT_EQ(response.succeeded(), false);
        auto result = response.result();
        ASSERT_TRUE(result);
        EXPECT_FALSE(*result);
    });

const GameTestRegistration INJECTED_REPLY_RETIREMENT(
    "LuaComponentLifecycle", "InjectedRepliesRetireOnUninitReinitAndReloadWithoutCancellingSource",
    [](GameTest& fixture) {
        enum class Retirement { Uninit, Reinit, Reload };
        for (auto [retirement, name] :
             {std::pair{Retirement::Uninit, "uninit"}, std::pair{Retirement::Reinit, "reinit"},
              std::pair{Retirement::Reload, "reload"}}) {
            SCOPED_TRACE(name);
            auto luaRoot = LuaRoot::create(fixture.root());
            ASSERT_TRUE(luaRoot);
            LuaMessageScript component(fixture.root());
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
            ASSERT_TRUE(component.set_lua_root(*luaRoot));
            ASSERT_TRUE(component.init());
            auto producer = RpcPromise<Json>::make_pair();
            ASSERT_TRUE(component.context()->set("injected", producer.first));
            ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
        message.setHandler("async", function() return injected end)
        threads.setMessageHandler("async", function() return injected end)
      )LUA"));
            auto ordinary = promise_response(component.handle_message("async", true));
            ASSERT_TRUE(ordinary) << ordinary.error();
            auto reply = std::move(*ordinary);
            auto queued = component.thread_pass_message("worker", "async", {});
            ASSERT_TRUE(component.update<LuaValue>());
            expect_promise_status(reply, RpcPromiseStatus::Pending);
            expect_promise_status(queued, RpcPromiseStatus::Pending);
            if (retirement == Retirement::Uninit) {
                ASSERT_TRUE(component.uninit());
            } else if (retirement == Retirement::Reinit) {
                ASSERT_TRUE(component.init());
            } else {
                ASSERT_TRUE((*luaRoot)->restart());
                expect_no_response(component.handle_message("async", true));
            }
            expect_promise_status(reply, RpcPromiseStatus::Cancelled);
            expect_promise_status(queued, RpcPromiseStatus::Cancelled);
            expect_promise_status(producer.first, RpcPromiseStatus::Pending);
            ASSERT_TRUE(producer.second.fulfill(Json(67)));
            expect_promise_status(producer.first, RpcPromiseStatus::Succeeded);
            expect_promise_status(reply, RpcPromiseStatus::Cancelled);
            expect_promise_status(queued, RpcPromiseStatus::Cancelled);
            auto result = producer.first.result();
            ASSERT_TRUE(result);
            ASSERT_TRUE(*result);
            EXPECT_EQ(**result, Json(67));
        }
    });

const GameTestRegistration PUBLISHED_NULL_REPLY(
    "LuaComponentLifecycle", "PublishedAndDirectNullRepliesSurviveSessionClose",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE(component.init());
        for (bool completedBeforeDispatch : {true, false}) {
            SCOPED_TRACE(completedBeforeDispatch ? "completed before dispatch"
                                                 : "completed after dispatch");
            auto producer = RpcPromise<Json>::make_pair();
            if (completedBeforeDispatch)
                ASSERT_TRUE(producer.second.fulfill(Json()));
            ASSERT_TRUE(component.context()->set("injected", producer.first));
            ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
        message.setHandler("async", function() return injected end)
      )LUA"));
            auto response = promise_response(component.handle_message("async", true));
            ASSERT_TRUE(response) << response.error();
            auto reply = std::move(*response);
            if (!completedBeforeDispatch)
                ASSERT_TRUE(producer.second.fulfill(Json()));
            expect_promise_status(reply, RpcPromiseStatus::Succeeded);
            ASSERT_TRUE(component.uninit());
            expect_promise_status(reply, RpcPromiseStatus::Succeeded);
            auto result = reply.result();
            ASSERT_TRUE(result);
            ASSERT_TRUE(*result);
            EXPECT_EQ(**result, Json());
            EXPECT_EQ(reply.failed(), false);
            EXPECT_EQ(reply.cancelled(), false);
            ASSERT_TRUE(component.init());
        }
    });

const GameTestRegistration INDEPENDENT_SESSION_REPLIES(
    "LuaComponentLifecycle", "SharedNativeSourceHasIndependentSessionObservers",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        auto producer = RpcPromise<Json>::make_pair();
        LuaMessageScript first(fixture.root());
        LuaMessageScript second(fixture.root());
        auto cleanup = make_scope_exit([&] {
            EXPECT_TRUE(first.uninit());
            EXPECT_TRUE(second.uninit());
        });
        for (auto component : {&first, &second}) {
            ASSERT_TRUE(component->set_lua_root(*luaRoot));
            ASSERT_TRUE(component->init());
            ASSERT_TRUE(component->context()->set("injected", producer.first));
            ASSERT_TRUE(component->eval<LuaValue>(R"LUA(
        message.setHandler("async", function() return injected end)
      )LUA"));
        }
        auto firstResponse = promise_response(first.handle_message("async", true));
        auto secondResponse = promise_response(second.handle_message("async", true));
        ASSERT_TRUE(firstResponse) << firstResponse.error();
        ASSERT_TRUE(secondResponse) << secondResponse.error();
        auto firstReply = std::move(*firstResponse);
        auto secondReply = std::move(*secondResponse);
        ASSERT_TRUE(first.uninit());
        expect_promise_status(firstReply, RpcPromiseStatus::Cancelled);
        expect_promise_status(secondReply, RpcPromiseStatus::Pending);
        expect_promise_status(producer.first, RpcPromiseStatus::Pending);
        ASSERT_TRUE(producer.second.fulfill(Json()));
        expect_promise_status(secondReply, RpcPromiseStatus::Succeeded);
        expect_promise_status(producer.first, RpcPromiseStatus::Succeeded);
        expect_promise_status(firstReply, RpcPromiseStatus::Cancelled);
    });

const GameTestRegistration METHOD_PROMISE_LIFETIME(
    "LuaComponentLifecycle", "UserdataMethodsInheritSessionScopeAndRestoreOuterEngineMarker",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE(component.init());
        auto producer = RpcPromise<Json>::make_pair();
        auto userdata = component.context()->create_userdata(SessionPromiseFactory{producer.first});
        ASSERT_TRUE(userdata);
        ASSERT_TRUE(component.context()->set("factory", *userdata));
        std::stop_source outer;
        auto& engine = (*luaRoot)->lua_engine();
        auto previous = engine.set_promise_lifetime(outer.get_token());
        auto restore = make_scope_exit([&] { engine.set_promise_lifetime(previous); });
        ASSERT_TRUE(component.eval<LuaValue>("savedRequest = factory:request()"));
        EXPECT_EQ(engine.promise_lifetime(), outer.get_token());
        auto saved = component.context()->get<RpcPromise<Json>>("savedRequest");
        ASSERT_TRUE(saved);
        expect_promise_status(*saved, RpcPromiseStatus::Pending);
        ASSERT_TRUE(component.uninit());
        expect_promise_status(*saved, RpcPromiseStatus::Cancelled);
        expect_promise_status(producer.first, RpcPromiseStatus::Pending);
        EXPECT_EQ(engine.promise_lifetime(), outer.get_token());
        ASSERT_TRUE(producer.second.fulfill(Json(79)));
        expect_promise_status(*saved, RpcPromiseStatus::Cancelled);
    });

const GameTestRegistration DEFERRED_REPLY_CANCELLATION(
    "LuaComponentLifecycle", "DeferredCloseCancelsPendingReplyButPreservesDirectNull",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        for (bool completed : {false, true}) {
            SCOPED_TRACE(completed ? "completed before deferred close"
                                   : "pending at deferred close");
            LuaMessageScript component(fixture.root());
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
            ASSERT_TRUE(component.set_lua_root(*luaRoot));
            auto producer = RpcPromise<Json>::make_pair();
            if (completed)
                ASSERT_TRUE(producer.second.fulfill(Json()));
            LuaCallbacks host;
            ASSERT_TRUE(host.register_callback("close", [&] { return component.uninit(); }));
            ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
            ASSERT_TRUE(component.init());
            ASSERT_TRUE(component.context()->set("injected", producer.first));
            ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
        message.setHandler("close", function()
          host.close()
          return injected
        end)
      )LUA"));
            auto response = promise_response(component.handle_message("close", true));
            ASSERT_TRUE(response) << response.error();
            auto reply = std::move(*response);
            EXPECT_FALSE(component.initialized());
            expect_promise_status(reply, completed ? RpcPromiseStatus::Succeeded
                                                   : RpcPromiseStatus::Cancelled);
            if (completed) {
                auto result = reply.result();
                ASSERT_TRUE(result);
                ASSERT_TRUE(*result);
                EXPECT_EQ(**result, Json());
            } else {
                expect_promise_status(producer.first, RpcPromiseStatus::Pending);
                ASSERT_TRUE(producer.second.fulfill(Json(83)));
                expect_promise_status(reply, RpcPromiseStatus::Cancelled);
            }
        }
    });

const GameTestRegistration CLOSED_WORKER_MESSAGES(
    "LuaComponentLifecycle", "ActualWorkerClosureCancelsLateMessagesAndPrestartQueue",
    [](GameTest& fixture) {
        LuaMessageScript parent(fixture.root());
        auto created = ScriptableThread::create(JsonObject{{"name", "clean-close"},
                                                           {"scripts", JsonObject{}},
                                                           {"logMapped", false}},
                                                parent);
        ASSERT_TRUE(created);
        auto worker = *created;
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(worker->stop()); });
        auto beforeStart = RpcPromise<Json>::make_pair();
        ASSERT_TRUE(worker->pass_message({"queued", {}, beforeStart.second}));
        ASSERT_TRUE(worker->stop());
        expect_promise_status(beforeStart.first, RpcPromiseStatus::Cancelled);
        for (unsigned generation = 0; generation < 2; ++generation) {
            SCOPED_TRACE(generation);
            auto started = worker->start();
            ASSERT_TRUE(started);
            ASSERT_TRUE(*started);
            auto alreadyStarted = worker->start();
            ASSERT_TRUE(alreadyStarted);
            EXPECT_FALSE(*alreadyStarted);
            auto running = RpcPromise<Json>::make_pair();
            ASSERT_TRUE(worker->pass_message({"no-handler", {}, running.second}));
            auto status = running.first.status();
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (status && *status == RpcPromiseStatus::Pending &&
                   (deadline - std::chrono::steady_clock::now()).count() > 0) {
                std::this_thread::yield();
                status = running.first.status();
            }
            ASSERT_TRUE(status);
            // Failed means the real worker dispatched the message; cancellation
            // would hide a stale token that prevented the restarted loop from running.
            EXPECT_EQ(*status, RpcPromiseStatus::Failed);
            ASSERT_TRUE(worker->stop());
            EXPECT_TRUE(worker->is_joined());
            EXPECT_TRUE(worker->should_expire());
            EXPECT_FALSE(worker->error_occurred());
        }
        auto late = RpcPromise<Json>::make_pair();
        ASSERT_TRUE(worker->pass_message({"after-close", {}, late.second}));
        expect_promise_status(late.first, RpcPromiseStatus::Cancelled);
    });

const GameTestRegistration THREAD_CALLBACK_CHANGES(
    "LuaComponentLifecycle", "RunningChildrenRejectCallbackChangesWithoutPartialApplication",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"LUA(
      function init()
        message.setHandler("callbacks", function()
          return {before and before.value() or "absent", after and after.value() or "absent"}
        end)
      end
    )LUA"),
                                     File::relative_to(overlay, "thread-callbacks.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                "thread-callbacks.config");
        ASSERT_TRUE(root);
        auto luaRoot = LuaRoot::create(**root);
        ASSERT_TRUE(luaRoot);
        LuaMessageScript parent(**root);
        auto stop = make_scope_exit([&] { EXPECT_TRUE(parent.uninit()); });
        ASSERT_TRUE(parent.set_lua_root(std::move(*luaRoot)));
        LuaCallbacks before;
        LuaCallbacks after;
        ASSERT_TRUE(before.register_callback("value", [] { return String("original"); }));
        ASSERT_TRUE(after.register_callback("value", [] { return String("updated"); }));
        ASSERT_TRUE(parent.add_thread_callbacks("before", std::move(before)));
        ASSERT_TRUE(parent.init());
        ASSERT_TRUE(parent.eval<LuaValue>(R"LUA(
      function createWorker(name)
        return threads.create{ name = name, logMapped = false,
                               scripts = { worker = {"/thread-callbacks.lua"} } }
      end
      function readCallbacks(name)
        return threads.sendMessage(name, "callbacks")
      end
      createWorker("first")
      createWorker("second")
    )LUA"));

        auto added = parent.add_thread_callbacks("after", after);
        ASSERT_FALSE(added);
        EXPECT_TRUE(added.error().is<LuaComponentException>());
        auto removed = parent.remove_thread_callbacks("before");
        ASSERT_FALSE(removed);
        EXPECT_TRUE(removed.error().is<LuaComponentException>());
        // A subsequently created worker must see the unchanged parent registry too.
        ASSERT_TRUE(parent.invoke<String>("createWorker", String("third")));
        auto checkWorker = [&](String const& name, JsonArray expected) {
            auto response = parent.invoke<RpcPromise<Json>>("readCallbacks", name);
            ASSERT_TRUE(response && *response);
            auto status = (**response).status();
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (status && *status == RpcPromiseStatus::Pending &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                status = (**response).status();
            }
            ASSERT_TRUE(status);
            ASSERT_EQ(*status, RpcPromiseStatus::Succeeded);
            auto result = (**response).result();
            ASSERT_TRUE(result && *result);
            EXPECT_EQ(**result, Json(std::move(expected)));
        };
        for (auto name : {"first", "second", "third"}) {
            SCOPED_TRACE(name);
            checkWorker(String(std::string_view(name)), {"original", "absent"});
        }
        ASSERT_TRUE(parent.eval<LuaValue>(R"LUA(
      threads.stop("first")
      threads.stop("second")
      threads.stop("third")
    )LUA"));
        removed = parent.remove_thread_callbacks("before");
        ASSERT_TRUE(removed && *removed);
        ASSERT_TRUE(parent.add_thread_callbacks("after", std::move(after)));
        ASSERT_TRUE(parent.invoke<String>("createWorker", String("fourth")));
        checkWorker("fourth", {"absent", "updated"});
    });

const GameTestRegistration WORKER_CHAINED_REPLY_CLOSURE(
    "LuaComponentLifecycle", "ActualWorkerClosureCancelsDelegatedReplyWithoutCancellingProducer",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"LUA(
      function init()
        message.setHandler("pending", function() return host.promise() end)
      end
    )LUA"),
                                     File::relative_to(overlay, "p6-worker.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                "p6-worker.config");
        ASSERT_TRUE(root);
        auto producer = RpcPromise<Json>::make_pair();
        std::promise<void> entered;
        auto handlerEntered = entered.get_future();
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("promise", [&] {
            entered.set_value();
            return producer.first;
        }));
        StringMap<LuaCallbacks> callbacks;
        callbacks.insert("host", std::move(host));
        LuaMessageScript parent(**root);
        auto created =
            ScriptableThread::create(JsonObject{{"name", "chained-close"},
                                                {"scripts",
                                                 JsonObject{
                                                     {"worker", JsonArray{"/p6-worker.lua"}}}},
                                                {"tickRate", 0.05},
                                                {"logMapped", false}},
                                     parent, std::move(callbacks));
        ASSERT_TRUE(created);
        auto worker = *created;
        auto response = RpcPromise<Json>::make_pair();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(worker->stop()); });
        ASSERT_TRUE(worker->pass_message({"pending", {}, response.second}));
        auto started = worker->start();
        ASSERT_TRUE(started);
        ASSERT_TRUE(*started);
        ASSERT_EQ(handlerEntered.wait_for(std::chrono::seconds(10)), std::future_status::ready);
        // A low tick rate must not make session shutdown wait for the next tick.
        auto stopped = std::async(std::launch::async, [&] { return worker->stop(); });
        EXPECT_EQ(stopped.wait_for(std::chrono::seconds(5)), std::future_status::ready);
        ASSERT_TRUE(stopped.get());
        EXPECT_TRUE(worker->is_joined());
        EXPECT_TRUE(worker->should_expire());
        EXPECT_FALSE(worker->error_occurred());
        expect_promise_status(response.first, RpcPromiseStatus::Cancelled);
        expect_promise_status(producer.first, RpcPromiseStatus::Pending);
        ASSERT_TRUE(producer.second.fulfill(Json(89)));
        expect_promise_status(producer.first, RpcPromiseStatus::Succeeded);
        expect_promise_status(response.first, RpcPromiseStatus::Cancelled);
    });

const GameTestRegistration SHUT_DOWN_ROOT_SETUP(
    "LuaComponentLifecycle", "ShutDownRootFailsSetupAndRestartRecovers", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE((*luaRoot)->shutdown());
        auto failed = [&] {
            testing::TestPartResultArray errors;
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                        &errors);
            return recover_lua_script_error(component.init());
        }();
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<LuaException>());
        EXPECT_FALSE(component.initialized());
        ASSERT_TRUE((*luaRoot)->restart());
        auto recovered = component.init();
        ASSERT_TRUE(recovered);
        EXPECT_TRUE(*recovered);
        EXPECT_TRUE(component.initialized());
    });

const GameTestRegistration REMOVED_CAPABILITY(
    "LuaComponentBindings", "RemovingGroupRevokesSavedFunctionsWithoutClosingOtherGroups",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        int oldCalls = 0;
        LuaCallbacks old;
        ASSERT_TRUE(old.register_callback("read", [&] { return ++oldCalls; }));
        ASSERT_TRUE(component.add_callbacks("capability", std::move(old)));
        ASSERT_TRUE(component.init());
        auto saved = component.context()->get_path<LuaFunction>("capability.read");
        ASSERT_TRUE(saved);
        EXPECT_EQ(saved->invoke<int>(), 1);
        ASSERT_TRUE(component.remove_callbacks("capability"));
        EXPECT_FALSE(saved->invoke<int>());
        EXPECT_EQ(oldCalls, 1);
        EXPECT_EQ(component.eval<bool>(
                      "return capability == nil and type(sb.makePromise) == 'function'"),
                  true);
        LuaCallbacks fresh;
        ASSERT_TRUE(fresh.register_callback("read", [] { return 73; }));
        ASSERT_TRUE(component.add_callbacks("capability", std::move(fresh)));
        EXPECT_EQ(component.eval<int>("return capability.read()"), 73);
        EXPECT_FALSE(saved->invoke<int>());
        EXPECT_EQ(oldCalls, 1);
    });

const GameTestRegistration BUILTIN_CAPABILITY(
    "LuaComponentBindings", "SharedBuiltinDefinitionsKeepTablesAndRevocationLocal",
    [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        LuaMessageScript first(fixture.root()), second(fixture.root());
        auto cleanup = make_scope_exit([&] {
            EXPECT_TRUE(first.uninit());
            EXPECT_TRUE(second.uninit());
        });
        for (auto host : {std::ref(first), std::ref(second)}) {
            ASSERT_TRUE(host.get().set_lua_root(*lua));
            ASSERT_TRUE(host.get().init());
        }
        auto saved = first.context()->get_path<LuaFunction>("sb.printJson");
        ASSERT_TRUE(saved);
        ASSERT_TRUE(first.eval<LuaValue>("root.assetJson = nil"));
        EXPECT_EQ(second.eval<bool>("return type(root.assetJson) == 'function'"), true);
        ASSERT_TRUE(first.remove_callbacks("sb"));
        EXPECT_FALSE(saved->invoke<String>(Json(1)));
        EXPECT_EQ(second.eval<String>("return sb.printJson(1)"), String("1"));
        LuaCallbacks override;
        ASSERT_TRUE(override.register_callback("read", [] { return 7; }));
        ASSERT_TRUE(first.add_callbacks("sb", std::move(override)));
        ASSERT_TRUE((*lua)->restart());
        EXPECT_EQ(first.eval<int>("return sb.read()"), 7);
        EXPECT_EQ(second.eval<String>("return sb.printJson(2)"), String("2"));
        EXPECT_FALSE(saved->invoke<String>(Json(1)));
    });

const GameTestRegistration INHERITED_CAPABILITY(
    "LuaComponentBindings", "InheritedCapabilitiesRetireWithTheirSession", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        int calls = 0;
        LuaCallbacks inherited;
        ASSERT_TRUE(inherited.register_callback("read", [&] { return ++calls; }));
        (*luaRoot)->add_callbacks("inherited", inherited);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE(component.init());
        auto saved = component.context()->get_path<LuaFunction>("inherited.read");
        ASSERT_TRUE(saved);
        EXPECT_EQ(saved->invoke<int>(), 1);
        ASSERT_TRUE(component.uninit());
        EXPECT_FALSE(saved->invoke<int>());
        EXPECT_EQ(calls, 1);
        ASSERT_TRUE(component.init());
        EXPECT_EQ(component.eval<int>("return inherited.read()"), 2);
        EXPECT_FALSE(saved->invoke<int>());
        EXPECT_EQ(calls, 2);
    });

const GameTestRegistration NESTED_CAPABILITY(
    "LuaComponentBindings", "ReturnedCallbackTablesInheritGroupRevocation", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        int calls = 0;
        LuaCallbacks host;
        ASSERT_TRUE(
            host.register_callback("nested", [&]() -> std::expected<LuaCallbacks, StarException> {
                LuaCallbacks nested;
                auto result = nested.register_callback("read", [&] { return ++calls; });
                if (!result)
                    return std::unexpected(std::move(result.error()));
                return nested;
            }));
        ASSERT_TRUE(component.add_callbacks("host", std::move(host)));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>("nested = host.nested()"));
        auto read = component.context()->get_path<LuaFunction>("nested.read");
        ASSERT_TRUE(read);
        EXPECT_EQ(read->invoke<int>(), 1);
        ASSERT_TRUE(component.remove_callbacks("host"));
        EXPECT_FALSE(read->invoke<int>());
        EXPECT_EQ(calls, 1);
    });

const GameTestRegistration SCOPED_PATH_FINDER(
    "LuaComponentBindings", "PathFinderCannotExploreRetiredWorldButKeepsResultSnapshot",
    [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        LuaStoredEntityScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.init(**world));
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
      finder = world.platformerPathStart({10, 10}, {10, 10}, {}, {boundBox = {-0.5, -0.5, 0.5, 0.5}})
      finder:explore(1)
      function exploreSaved() return finder:explore(1) end
      function resultSaved() return finder:result() end
    )LUA"));
        auto explore = component.context()->get<LuaFunction>("exploreSaved");
        auto result = component.context()->get<LuaFunction>("resultSaved");
        ASSERT_TRUE(explore);
        ASSERT_TRUE(result);
        auto before = result->invoke<Json>();
        ASSERT_TRUE(before);
        ASSERT_TRUE(component.uninit());
        ASSERT_TRUE((*world)->close());
        EXPECT_FALSE(explore->invoke<LuaValue>());
        auto after = result->invoke<Json>();
        ASSERT_TRUE(after);
        EXPECT_EQ(*after, *before);
    });

const GameTestRegistration FAILED_CAPABILITY_INSTALLATION(
    "LuaComponentBindings", "FailedInstallationRevokesFunctionsEscapedThroughMetamethod",
    [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*lua));
        ASSERT_TRUE(component.init());
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
      setmetatable(_ENV, {__newindex = function(env, name, value)
        if name == "candidate" and value ~= nil then
          rawset(env, "escaped", value.read)
          error("installation rejected")
        end
        rawset(env, name, value)
      end})
    )LUA"));
        int calls = 0;
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("read", [&] { return ++calls; }));
        EXPECT_FALSE(component.add_callbacks("candidate", std::move(callbacks)));
        auto escaped = component.context()->get<LuaFunction>("escaped");
        ASSERT_TRUE(escaped);
        EXPECT_FALSE(escaped->invoke<int>());
        ASSERT_TRUE(component.uninit());
        EXPECT_FALSE(escaped->invoke<int>());
        EXPECT_EQ(calls, 0);
    });

const GameTestRegistration REENTRANT_CAPABILITY_REMOVAL(
    "LuaComponentBindings", "ReentrantRemovalPreservesReplacementRegistration",
    [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*lua));
        LuaCallbacks old;
        ASSERT_TRUE(old.register_callback("read", [] { return 17; }));
        ASSERT_TRUE(component.add_callbacks("candidate", std::move(old)));
        LuaCallbacks control;
        ASSERT_TRUE(
            control.register_callback("replace", [&]() -> std::expected<void, StarException> {
                auto removed = component.remove_callbacks("candidate");
                if (!removed)
                    return std::unexpected(std::move(removed.error()));
                LuaCallbacks fresh;
                auto registered = fresh.register_callback("read", [] { return 83; });
                if (!registered)
                    return std::unexpected(std::move(registered.error()));
                return component.add_callbacks("candidate", std::move(fresh));
            }));
        ASSERT_TRUE(component.add_callbacks("control", std::move(control)));
        ASSERT_TRUE(component.init());
        auto oldRead = component.context()->get_path<LuaFunction>("candidate.read");
        ASSERT_TRUE(oldRead);
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
      rawset(_ENV, "candidate", nil)
      local removing = false
      setmetatable(_ENV, {__newindex = function(env, name, value)
        if name == "candidate" and value == nil and not removing then
          removing = true
          control.replace()
          removing = false
          return
        end
        rawset(env, name, value)
      end})
    )LUA"));
        ASSERT_TRUE(component.remove_callbacks("candidate"));
        EXPECT_EQ(component.eval<int>("return candidate.read()"), 83);
        EXPECT_FALSE(oldRead->invoke<int>());
        auto freshRead = component.context()->get_path<LuaFunction>("candidate.read");
        ASSERT_TRUE(freshRead);
        ASSERT_TRUE(component.uninit());
        EXPECT_FALSE(freshRead->invoke<int>());
    });

const GameTestRegistration RETIRING_CAPABILITY_INSTALLATION(
    "LuaComponentBindings", "SessionRetirementDuringInstallationRevokesEscapedFunctions",
    [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        LuaMessageScript component(fixture.root());
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(component.uninit()); });
        ASSERT_TRUE(component.set_lua_root(*lua));
        LuaCallbacks control;
        ASSERT_TRUE(control.register_callback("close", [&] { return component.uninit(); }));
        ASSERT_TRUE(component.add_callbacks("control", std::move(control)));
        ASSERT_TRUE(component.init());
        auto retained = *component.context();
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
      setmetatable(_ENV, {__newindex = function(env, name, value)
        if name == "candidate" and value ~= nil then
          rawset(env, "escaped", value.read)
          control.close()
        end
        rawset(env, name, value)
      end})
    )LUA"));
        int calls = 0;
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("read", [&] { return ++calls; }));
        EXPECT_FALSE(component.add_callbacks("candidate", std::move(callbacks)));
        EXPECT_FALSE(component.initialized());
        auto escaped = retained.get<LuaFunction>("escaped");
        ASSERT_TRUE(escaped);
        EXPECT_FALSE(escaped->invoke<int>());
        EXPECT_EQ(calls, 0);
    });
const GameTestRegistration
    BEHAVIOR_LUA("Behavior", "LuaFactoryUsesShippedCatalogAndSharedBlackboard",
                 [](GameTest& fixture) {
                     auto lua = LuaRoot::create(fixture.root());
                     ASSERT_TRUE(lua);
                     auto context = (*lua)->create_context();
                     ASSERT_TRUE(context);
                     List<std::shared_ptr<BehaviorState>> states;
                     auto callbacks = lua_bindings::make_behavior_callbacks(fixture.root(), states);
                     ASSERT_TRUE(callbacks);
                     ASSERT_TRUE(context->set_callbacks("behavior", std::move(*callbacks)));
                     auto result = context->eval<bool>(R"(
    local config = {name = "integration", root = {type = "Composite", name = "sequence", children = jarray()}}
    local owner = behavior.behavior(config, {}, _ENV)
    local borrowed = behavior.behavior(config, {}, _ENV, owner:blackboard())
    owner:blackboard():setNumber("shared", 13)
    return owner:run(0) and borrowed:run(0) and borrowed:blackboard():getNumber("shared") == 13
  )");
                     ASSERT_TRUE(result) << result.error().what();
                     EXPECT_TRUE(*result);
                 });

const GameTestRegistration
    BEHAVIOR_MODULES("Behavior", "ModuleCyclesAndEmptyComposites", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto put = [&](String const& name, String const& data) {
            return File::write_file(data, File::relative_to(*directory, name));
        };
        ASSERT_TRUE(put("preload.config", "[]"));
        ASSERT_TRUE(put("test.nodes", R"({"Sequence":{},"Randomize":{},"Dynamic":{}})"));
        ASSERT_TRUE(put(
            "a.behavior",
            R"({"name":"A","root":{"type":"Composite","name":"Sequence","children":[{"type":"Module","name":"B"},{"type":"Module","name":"B"}]}})"));
        ASSERT_TRUE(put("b.behavior", R"({"name":"B","root":{"type":"Module","name":"A"}})"));
        auto create = [&]() -> std::expected<std::shared_ptr<BehaviorDatabase>, StarException> {
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            auto assets = Assets::create(root.logger(), root.random(), root.log_map(), settings,
                                         {*directory});
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            return BehaviorDatabase::create(std::move(*assets));
        };
        auto cyclic = create();
        ASSERT_FALSE(cyclic);
        auto diagnostic = std::string(cyclic.error().what());
        EXPECT_TRUE(diagnostic.contains("A -> B -> A") || diagnostic.contains("B -> A -> B"))
            << diagnostic;
        ASSERT_TRUE(
            put("b.behavior",
                R"({"name":"B","root":{"type":"Composite","name":"Sequence","children":[]}})"));
        auto database = create();
        ASSERT_TRUE(database) << database.error().what();
        EXPECT_TRUE((*database)->behavior_tree("A"));
        for (String name : {String("Randomize"), String("Dynamic")}) {
            EXPECT_FALSE((*database)->build_tree(
                JsonObject{{"name", "invalid"},
                           {"root", JsonObject{{"type", "Composite"}, {"name", name}}}}));
        }
    });

const GameTestRegistration BEHAVIOR_SUBSCRIPTIONS(
    "Behavior", "FailedParameterBuildLeavesSharedBoardWritable", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load("function probe() return true end"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        auto board = std::make_shared<Blackboard>(*env);
        StringMap<NodeParameter> parameters;
        parameters.set("first", {NodeParameterType::Number, String("source")});
        parameters.set("second", {NodeParameterType::Number, String("source")});
        // Dict iteration order is not part of the contract. Fail after the first subscription.
        std::next(parameters.begin())->second = {NodeParameterType::Vec2, Json(JsonArray{})};
        auto tree = std::make_shared<BehaviorTree>();
        tree->functions.add("probe");
        tree->root = std::make_shared<BehaviorNode>(ActionNode("probe", std::move(parameters), {}));
        auto state = BehaviorState::create(tree, *env, std::weak_ptr(board));
        ASSERT_TRUE(state) << state.error().what();
        EXPECT_FALSE((*state)->run(0));
        auto written = board->set(NodeParameterType::Number, "source", LuaInt{42});
        EXPECT_TRUE(written) << written.error().what();
        EXPECT_EQ(board->get(NodeParameterType::Number, "source"), LuaValue(LuaInt{42}));
    });

const GameTestRegistration BEHAVIOR_NOTIFICATIONS(
    "Behavior", "ReentrantSubscriptionAndLastStateRelease", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load(R"(
    deliveries = 0
    function install_first(p, board, id)
      first_id = id
      setmetatable(p, {__newindex = function(t, k, v)
        rawset(t, k, v)
        assert(later:run(0))
      end})
      return true
    end
    function install_later(p, board, id)
      assert(first_id ~= id)
      assert(p.input == 41)
      p.input = nil
      setmetatable(p, {__newindex = function() deliveries = deliveries + 1 end})
      return true
    end
  )"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        auto board = std::make_shared<Blackboard>(*env);
        auto create = [&](String const& name) {
            StringMap<NodeParameter> parameters;
            parameters.set("input", {NodeParameterType::Number, String("source")});
            auto tree = std::make_shared<BehaviorTree>();
            tree->functions.add(name);
            tree->root =
                std::make_shared<BehaviorNode>(ActionNode(name, std::move(parameters), {}));
            return BehaviorState::create(std::move(tree), *env, std::weak_ptr(board));
        };
        auto first = create("install_first");
        auto later = create("install_later");
        ASSERT_TRUE(first);
        ASSERT_TRUE(later);
        ASSERT_TRUE(context->set("later", std::weak_ptr(*later)));
        ASSERT_EQ((*first)->run(0), NodeStatus::Success);
        ASSERT_TRUE(board->set(NodeParameterType::Number, "source", LuaInt{41}));
        EXPECT_EQ(context->get<int>("deliveries"), 0);
        ASSERT_TRUE(board->set(NodeParameterType::Number, "source", LuaInt{42}));
        EXPECT_EQ(context->get<int>("deliveries"), 1);
        later->reset();
        ASSERT_TRUE(board->set(NodeParameterType::Number, "source", LuaInt{43}));
        EXPECT_EQ(context->get<int>("deliveries"), 1);
    });

const GameTestRegistration BEHAVIOR_SHARED_BINDINGS(
    "Behavior", "SharedParametersKeepStateLocalFunctionsAndLiveDecoratorInputs",
    [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load(R"(
    function gate(p, board)
      assert(p.limit == board:getNumber("source"))
      if gateInputs then assert(gateInputs == p) end
      gateInputs = p
      local success = coroutine.yield(nil)
      return success
    end
    function probe(p, board)
      if actionInputs then assert(actionInputs == p) end
      actionInputs = p
      p.visits = (p.visits or 0) + 1
      board:setNumber("source", p.visits)
      assert(other:run(0) == false)
      return gateInputs.limit == p.visits
    end
  )"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        auto tree = std::make_shared<BehaviorTree>();
        tree->functions.add("gate");
        tree->functions.add("probe");
        StringMap<NodeParameter> parameters;
        parameters.set("limit", {NodeParameterType::Number, String("source")});
        auto child = std::make_shared<BehaviorNode>(ActionNode("probe", {}, {}));
        tree->root = std::make_shared<BehaviorNode>(
            DecoratorNode("gate", std::move(parameters), std::move(child)));
        auto owner = BehaviorState::create(tree, *env);
        ASSERT_TRUE(owner);
        auto board = (*owner)->blackboard();
        ASSERT_TRUE(context->load(R"(
    function probe(p)
      assert(p == actionInputs and p.visits == gateInputs.limit)
      return false
    end
  )"));
        auto other = BehaviorState::create(tree, *env, board);
        ASSERT_TRUE(other);
        ASSERT_TRUE(context->set("other", std::weak_ptr(*other)));
        ASSERT_EQ((*owner)->run(0), NodeStatus::Success);
        (*owner)->clear();
        ASSERT_EQ((*owner)->run(0), NodeStatus::Success);
        EXPECT_EQ(context->eval<int>("actionInputs.visits"), 2);
        owner->reset();
        EXPECT_TRUE(board.expired());
        EXPECT_FALSE((*other)->run(0));
    });

const GameTestRegistration BEHAVIOR_RUN_FUNCTION(
    "Behavior", "RunFunctionKeepsMutableAndMetatableInputsAcrossYield", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        List<std::shared_ptr<BehaviorState>> states;
        auto callbacks = lua_bindings::make_behavior_callbacks(fixture.root(), states);
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(context->set_callbacks("behavior", std::move(*callbacks)));
        auto checked = context->eval<bool>(R"LUA(
            local reads, saved = 0, nil
            function runFunction(args)
              if not saved then
                assert(args.func == 'first,"name"' and args.script == "/first.lua")
                saved = args
                args.func, args.script = "second", "/second.lua"
                assert(coroutine.yield() == 2)
                return true
              end
              assert(args == saved)
              if rawget(args, "func") then
                assert(args.func == "second" and args.script == "/second.lua")
                args.func, args.script = nil, nil
                setmetatable(args, {__index = function(_, key)
                  reads = reads + 1
                  return key
                end})
                return true
              end
              return args.func == "func" and args.script == "script"
            end
            local state = behavior.behavior({name = "mutable-dispatch",
              root = {type = "action", name = "runFunction", parameters = {
                func = {value = 'first,"name"'}, script = {value = "/first.lua"}
              }}}, {}, _ENV)
            assert(state:run(1) == nil and state:run(2))
            return state:run(3) and state:run(4) and reads == 2
        )LUA");
        ASSERT_TRUE(checked) << checked.error().what();
        EXPECT_TRUE(*checked);
    });

const GameTestRegistration BEHAVIOR_SLOT_LIFETIME(
    "Behavior", "RecursivePublishKeepsFieldAndVectorSubscriptionsAfterNil", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load(R"LUA(
            function observe(p, board)
              if saved then
                return saved ~= p and p.input == 43 and p.pos[1] == 43 and p.pos[2] == 43
              end
              saved = p
              setmetatable(p, {__newindex = function(t, k, value)
                if value == 41 then
                  for i = 1, 64 do board:setNumber("extra" .. i, i) end
                  board:setNumber("source", 42)
                end
                rawset(t, k, value)
              end})
              return true
            end
            function delivered(value)
              return saved.input == value and saved.pos[1] == value and saved.pos[2] == value
            end
        )LUA"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        auto board = std::make_shared<Blackboard>(*env);
        StringMap<NodeParameter> inputs;
        inputs.set("input", {NodeParameterType::Number, String("source")});
        inputs.set("pos", {NodeParameterType::Vec2, Json(JsonArray{"source", "source"})});
        auto tree = std::make_shared<BehaviorTree>();
        tree->functions.add("observe");
        tree->root = std::make_shared<BehaviorNode>(ActionNode("observe", std::move(inputs), {}));
        auto first = BehaviorState::create(tree, *env, std::weak_ptr(board));
        ASSERT_TRUE(first);
        ASSERT_EQ((*first)->run(0), NodeStatus::Success);
        ASSERT_TRUE(board->set(NodeParameterType::Number, "source", LuaInt{41}));
        // Outer delivery retains its original payload, not a borrowed map slot.
        EXPECT_EQ(board->get(NodeParameterType::Number, "source"), LuaValue(LuaInt{42}));
        EXPECT_EQ(context->invoke_path<bool>("delivered", 41), true);
        ASSERT_TRUE(board->set(NodeParameterType::Number, "source", LUA_NIL));
        EXPECT_EQ(context->invoke_path<bool>("delivered", LUA_NIL), true);
        ASSERT_TRUE(board->set(NodeParameterType::Number, "source", LuaInt{43}));
        EXPECT_EQ(context->invoke_path<bool>("delivered", 43), true);
        first->reset();
        auto next = BehaviorState::create(tree, *env, std::weak_ptr(board));
        ASSERT_TRUE(next);
        EXPECT_EQ((*next)->run(0), NodeStatus::Success);
        ASSERT_TRUE(board->set(NodeParameterType::Number, "source", LUA_NIL));
        EXPECT_EQ(context->invoke_path<bool>("delivered", 43), true);
    });

const GameTestRegistration BEHAVIOR_PREDICATES(
    "Behavior", "GuardedPredicatesAndDecoratorsKeepYieldingOverrides", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        List<std::shared_ptr<BehaviorState>> states;
        auto callbacks = lua_bindings::make_behavior_callbacks(fixture.root(), states);
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(context->set_callbacks("behavior", std::move(*callbacks)));
        auto checked = context->eval<bool>(R"LUA(
            __asterboundBehavior = {}
            require "/scripts/behavior.lua"
            local function make()
              local child = {type = "action", name = "entityExists",
                parameters = {entity = {key = "candidate"}}}
              for _,name in ipairs({"inverter", "optional"}) do
                child = {type = "decorator", name = name, child = child,
                  parameters = {shouldRun = {key = "enabled"}}}
              end
              return behavior.behavior({name = "test", root = child}, {}, _ENV)
            end
            local function suspend(args, board, id, dt)
              assert(dt == 1 and args.entity == 43 and board:getEntity("candidate") == 43)
              local original = coroutine.running()
              local nextDt = coroutine.yield()
              assert(nextDt == 2 and coroutine.running() == original)
              return true
            end
            local enabled = true
            entityExists = suspend
            __asterboundBehavior[suspend] = function(args)
              if enabled then return args.entity == 43 end
            end
            local function enter(state)
              local b = state:blackboard()
              b:setBool("enabled", true)
              b:setEntity("candidate", 43)
              assert(state:run(1) == nil)
              b:setBool("enabled", false)
              -- A running optional gate must not short-circuit its child.
              assert(state:run(2) == false)
              assert(state:run(1) == false)
            end
            local original = make()
            local b = original:blackboard()
            b:setBool("enabled", true)
            b:setEntity("candidate", 42)
            assert(original:run(1) == true)
            b:setEntity("candidate", 43)
            assert(original:run(1) == false)
            enabled = false
            enter(original)
            enabled = true
            entityExists = function(...) return suspend(...) end
            enter(make())
            -- An override of a registered decorator has its own continuation.
            inverter = function()
              local child = coroutine.yield()
              return child
            end
            entityExists = suspend
            local changed = make()
            changed:blackboard():setBool("enabled", true)
            changed:blackboard():setEntity("candidate", 43)
            return changed:run(1) == true
        )LUA");
        ASSERT_TRUE(checked) << checked.error().what();
        EXPECT_TRUE(*checked);
    });

const GameTestRegistration BEHAVIOR_ESCAPED_THREAD(
    "Behavior", "EscapedCoroutineCannotControlTheNextAction", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load(R"(
    function probe()
      local current = coroutine.running()
      if previous then
        assert(previous ~= current and coroutine.status(previous) == "dead")
        previous = current
        return true, "not an output table"
      end
      previous = current
      coroutine.yield(nil)
      assert(previous == coroutine.running())
      return true
    end
  )"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        auto tree = std::make_shared<BehaviorTree>();
        tree->functions.add("probe");
        tree->root = std::make_shared<BehaviorNode>(ActionNode("probe", {}, {}));
        auto state = BehaviorState::create(tree, *env);
        ASSERT_TRUE(state);
        ASSERT_EQ((*state)->run(0), NodeStatus::Running);
        ASSERT_EQ((*state)->run(0), NodeStatus::Success);
        ASSERT_EQ((*state)->run(0), NodeStatus::Success);
        EXPECT_EQ((*state)->run(0), NodeStatus::Success);
    });

const GameTestRegistration BEHAVIOR_REPEATED_NOTIFICATION(
    "Behavior", "RepeatedValueStillNotifiesMutableParametersAfterError", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load(R"(
    function probe(p)
      assert(p.input == 42)
      p.input = nil
      local reject = true
      setmetatable(p, {__newindex = function(t, k, v)
        if reject then
          reject = false
          error("reject first notification")
        end
        rawset(t, k, v)
      end})
      return true
    end
  )"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        auto tree = std::make_shared<BehaviorTree>();
        tree->functions.add("probe");
        StringMap<NodeParameter> parameters;
        parameters.set("input", {NodeParameterType::Number, String("source")});
        tree->root = std::make_shared<BehaviorNode>(ActionNode("probe", std::move(parameters), {}));
        auto state = BehaviorState::create(tree, *env);
        ASSERT_TRUE(state);
        auto board = (*state)->blackboard().lock();
        ASSERT_TRUE(board);
        auto publish = [&] { return board->set(NodeParameterType::Number, "source", LuaInt{42}); };
        ASSERT_TRUE(publish());
        ASSERT_EQ((*state)->run(0), NodeStatus::Success);
        auto rejected = publish();
        ASSERT_FALSE(rejected);
        EXPECT_NE(std::string_view(rejected.error().what()).find("reject first notification"),
                  std::string_view::npos);
        ASSERT_TRUE(publish());
        EXPECT_EQ((*state)->run(0), NodeStatus::Success);
    });

const GameTestRegistration BEHAVIOR_PARALLEL(
    "Behavior", "ParallelRetainsDecoratorOnChildErrorAfterEarlyExit", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load(R"LUA(
            starts = 0
            function early(_, _, _, dt) return dt == 1 end
            function gate()
              starts = starts + 1
              return coroutine.yield()
            end
            function child(_, _, _, dt)
              if dt == 2 then error("interrupted") end
              assert(dt == 3)
              return coroutine.yield() == 4
            end
        )LUA"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        auto tree = std::make_shared<BehaviorTree>();
        tree->functions.add("early");
        tree->functions.add("gate");
        tree->functions.add("child");
        auto early = std::make_shared<BehaviorNode>(ActionNode("early", {}, {}));
        auto child = std::make_shared<BehaviorNode>(ActionNode("child", {}, {}));
        auto gate = std::make_shared<BehaviorNode>(DecoratorNode("gate", {}, std::move(child)));
        tree->root = std::make_shared<BehaviorNode>(
            CompositeNode(ParallelNode{1, 2, {std::move(early), std::move(gate)}}));
        auto state = BehaviorState::create(tree, *env);
        ASSERT_TRUE(state);
        ASSERT_EQ((*state)->run(1), NodeStatus::Success);
        EXPECT_EQ(context->get<int>("starts"), 0);
        auto failed = (*state)->run(2);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(std::string_view(failed.error().what()).contains("interrupted"));
        ASSERT_EQ((*state)->run(3), NodeStatus::Running);
        ASSERT_EQ((*state)->run(4), NodeStatus::Success);
        EXPECT_EQ(context->get<int>("starts"), 1);
    });

const GameTestRegistration BEHAVIOR_PRIORITY(
    "Behavior", "DynamicPreemptionDropsLowerPriorityCoroutine", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load(R"(
    starts, finishes = 0, 0
    function high() return enabled == true end
    function low()
      starts = starts + 1
      coroutine.yield(nil)
      finishes = finishes + 1
      return true
    end
  )"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        auto tree = std::make_shared<BehaviorTree>();
        DynamicNode dynamic{{}};
        for (String name : {String("high"), String("low")}) {
            tree->functions.add(name);
            dynamic.children.push_back(std::make_shared<BehaviorNode>(ActionNode(name, {}, {})));
        }
        tree->root = std::make_shared<BehaviorNode>(CompositeNode(std::move(dynamic)));
        auto state = BehaviorState::create(tree, *env);
        ASSERT_TRUE(state);
        EXPECT_EQ((*state)->run(0), NodeStatus::Running);
        ASSERT_TRUE(context->set("enabled", true));
        EXPECT_EQ((*state)->run(0), NodeStatus::Success);
        ASSERT_TRUE(context->set("enabled", false));
        EXPECT_EQ((*state)->run(0), NodeStatus::Running);
        EXPECT_EQ((*state)->run(0), NodeStatus::Success);
        EXPECT_EQ(context->get<int>("starts"), 2);
        EXPECT_EQ(context->get<int>("finishes"), 1);
    });

const GameTestRegistration BEHAVIOR_EPHEMERAL(
    "Behavior", "ExpiredOutputsSurviveFailedTickForCleanup", [](GameTest& fixture) {
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->load(R"(
    function probe()
      if mode == 1 then return true, {old=41, renewed=17} end
      if mode == 2 then error("interrupted") end
      return true
    end
  )"));
        auto env = context->eval<LuaTable>("_ENV");
        ASSERT_TRUE(env);
        StringMap<NodeOutput> outputs;
        outputs.set("old", NodeOutput{NodeParameterType::Number, String("old"), true});
        outputs.set("renewed", NodeOutput{NodeParameterType::Number, String("renewed"), true});
        auto tree = std::make_shared<BehaviorTree>();
        tree->name = "temporary";
        tree->functions.add("probe");
        tree->root = std::make_shared<BehaviorNode>(ActionNode("probe", {}, std::move(outputs)));
        auto state = BehaviorState::create(tree, *env);
        ASSERT_TRUE(state) << state.error().what();
        auto board = (*state)->blackboard().lock();
        ASSERT_TRUE(board);
        ASSERT_TRUE(context->set("mode", 1));
        EXPECT_EQ((*state)->run(0), NodeStatus::Success);
        EXPECT_EQ(board->get(NodeParameterType::Number, "old"), LuaValue(LuaInt{41}));
        ASSERT_TRUE(context->set("mode", 2));
        EXPECT_FALSE((*state)->run(0));
        ASSERT_TRUE(context->set("mode", 3));
        EXPECT_EQ((*state)->run(0), NodeStatus::Success);
        EXPECT_EQ(board->get(NodeParameterType::Number, "old"), LuaValue(LUA_NIL));
        EXPECT_EQ(board->get(NodeParameterType::Number, "renewed"), LuaValue(LUA_NIL));
    });
}  // namespace
