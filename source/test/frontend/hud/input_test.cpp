import std;
import star.main_interface_types;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.key_bindings;
import star.list;
import star.rect;
import star.vector;
import star.string;
import star.root;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.stack_widget;
import star.button_widget;
import star.button_group;
import star.text_box_widget;
import star.base_script_pane;
import star.lua;
import star.lua_root;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.map;
import star.pane;
import star.pane_manager;
import star.registered_pane_manager;
import star.main_interface;
import star.assets;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.list_widget;
import star.root_lua_bindings;
import star.player;
import star.player_factory;
import star.player_codexes;
import star.codex;
import star.player_lua_bindings;
import star.image_widget;
import star.widget_lua_bindings;
import star.widget_parsing;
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

class InputOrderPane : public Pane {
public:
    static std::expected<std::shared_ptr<InputOrderPane>, StarException> create(GuiContext& context,
                                                                                bool consumes) {
        auto pane = std::shared_ptr<InputOrderPane>(new InputOrderPane(context, consumes));
        if (auto result = pane->initialize_pane(); !result)
            return std::unexpected(std::move(result.error()));
        pane->set_anchor(PaneAnchor::BottomLeft);
        pane->set_size({10, 10});
        return pane;
    }
    std::expected<bool, StarException> send_event(InputEvent const& event) override {
        return consumes_ && std::holds_alternative<MouseButtonDownEvent>(event);
    }
private:
    InputOrderPane(GuiContext& context, bool consumes) : Pane(context), consumes_(consumes) {}
    bool consumes_;
};

const GameTestRegistration STABLE_HUD_ORDER(
    "ScriptedHud", "PointerConsumptionRaisesWindowsButNotFixedLayers", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        for (auto layer : {PaneLayer::Hud, PaneLayer::World, PaneLayer::Window}) {
            PaneManager manager(**context);
            auto back = InputOrderPane::create(**context, true);
            auto front = InputOrderPane::create(**context, false);
            ASSERT_TRUE(back) << back.error().what();
            ASSERT_TRUE(front) << front.error().what();
            ASSERT_TRUE(manager.display_pane(layer, *back, {}));
            ASSERT_TRUE(manager.display_pane(layer, *front, {}));
            EXPECT_EQ(manager.top_pane({layer}), *front);
            auto consumed =
                manager.send_input_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}});
            ASSERT_TRUE(consumed) << consumed.error().what();
            EXPECT_TRUE(*consumed);
            EXPECT_EQ(manager.top_pane({layer}), layer == PaneLayer::Window ? *back : *front);
            ASSERT_TRUE(manager.dismiss_all_panes());
        }
    });

const GameTestRegistration UI_WORLD_SCOPE(
    "LuaUiManager", "WorldAndPlayerTransitionsDropScopedEventsBeforeReleasingNativePane",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto script = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(script) << script.error().what();
        PaneManager panes(**context);
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        auto worldPane = std::move(*created);
        ASSERT_TRUE(worldPane->set_lua_root(*luaRoot));
        worldPane->set_anchor(PaneAnchor::BottomLeft);
        auto displayed = panes.display_pane(PaneLayer::Window, worldPane, {});
        ASSERT_TRUE(displayed) << displayed.error().what();
        std::weak_ptr<Pane> released = worldPane;
        auto retained = worldPane->make_pane_callbacks();
        ASSERT_TRUE(retained) << retained.error().what();
        ASSERT_TRUE(script->set_callbacks("retained", *retained));
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        unsigned destroyed = 0;
        ASSERT_TRUE(
            callbacks
                .register_callback("destroyPane",
                                   [&](String const& id) -> std::expected<void, StarException> {
                                       if ((id == "worldOpen" || id == "playerOpen") && worldPane) {
                                           if (auto dismissed = panes.dismiss_pane(worldPane);
                                               !dismissed)
                                               return std::unexpected(std::move(dismissed.error()));
                                           worldPane.reset();
                                           ++destroyed;
                                       }
                                       return {};
                                   }));
        ASSERT_TRUE(
            callbacks.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!worldPane)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = worldPane->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            callbacks.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (!worldPane)
                                                return std::unexpected(
                                                    GuiException("Missing scoped pane"));
                                            return worldPane->show();
                                        }));
        ASSERT_TRUE(script->set_callbacks("interface", callbacks));
        // Suspension releases a real displayed Pane before any queued dispatch.
        // No callPane echo exists: dispatch before teardown fails.
        auto suspended = script->eval<Json>(R"LUA(
    local state = {
      session = {inWorld = true, worldGeneration = 1, playerGeneration = 1},
      open = {worldOpen = true, worldClosed = false, sessionPane = true}
    }
    local definitions = {
      worldOpen = {config = {}, scope = "world"},
      worldClosed = {config = {}, scope = "world"},
      sessionPane = {config = {}, scope = "session"}
    }
    manager = UiManager.new(state, definitions, state.session)
    manager:enqueue("worldOpen", "message", {old = true})
    manager:enqueue("worldClosed", "message", {old = true})
    manager:enqueue("$ui", "open", {id = "worldOpen"})
    manager:enqueue("$ui", "close", {id = "worldClosed"})
    manager:enqueue("sessionPane", "message", {keep = true})
    manager:enqueue("$ui", "open", {id = "sessionPane"})
    manager:enqueue("$ui", "register", {id = "worldOpen", definition = definitions.worldOpen})
    manager:suspend({inWorld = true, worldGeneration = 1, playerGeneration = 2})
    local alive = pcall(retained.isDisplayed)
    return {#state.queue, state.queue[1].id, state.queue[2].payload.id,
      state.queue[3].event, state.open.worldOpen == nil,
      state.open.worldClosed == nil, state.open.sessionPane, alive}
  )LUA");
        ASSERT_TRUE(suspended) << suspended.error().what();
        EXPECT_EQ(*suspended, (Json(JsonArray{3, "sessionPane", "sessionPane", "register", true,
                                              true, true, false})));
        EXPECT_EQ(destroyed, 1u);
        EXPECT_TRUE(released.expired());
        EXPECT_FALSE(panes.top_pane());

        created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        worldPane = std::move(*created);
        ASSERT_TRUE(worldPane->set_lua_root(*luaRoot));
        worldPane->set_anchor(PaneAnchor::BottomLeft);
        displayed = panes.display_pane(PaneLayer::Window, worldPane, {});
        ASSERT_TRUE(displayed) << displayed.error().what();
        released = worldPane;
        // Engine replacement can bypass suspend. Restoring the real Lua checkpoint
        // must apply the same old-world event filtering before adopting instances.
        auto restored = script->eval<Json>(R"LUA(
    local state = {
      session = {inWorld = true, worldGeneration = 1},
      open = {worldOpen = true},
      queue = jarray()
    }
    manager = UiManager.new(state, {worldOpen = {config = {}, scope = "world"}},
      {inWorld = true, worldGeneration = 2})
    manager:enqueue("worldOpen", "message", {old = true})
    manager:restore()
    return {#state.queue, state.open.worldOpen == nil}
  )LUA");
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(*restored, (Json(JsonArray{0, true})));
        EXPECT_EQ(destroyed, 2u);
        EXPECT_TRUE(released.expired());
        EXPECT_FALSE(panes.top_pane());

        // Player scope survives a warp (including controller restore) but must drop
        // both direct events and control requests before another player can see them.
        for (bool restoreTransition : {false, true}) {
            created = ScriptTestPane::create(**context);
            ASSERT_TRUE(created) << created.error().what();
            worldPane = std::move(*created);
            ASSERT_TRUE(worldPane->set_lua_root(*luaRoot));
            worldPane->set_anchor(PaneAnchor::BottomLeft);
            ASSERT_TRUE(panes.display_pane(PaneLayer::Window, worldPane, {}));
            released = worldPane;
            auto survived = script->eval<Json>(R"LUA(
      checkpoint = {
        session = {hasPlayer = true, inWorld = true, worldGeneration = 1, playerGeneration = 1},
        open = {playerOpen = true},
        queue = jarray()
      }
      definitions = {playerOpen = {config = {}, scope = "player", open = false}}
      manager = UiManager.new(checkpoint, definitions, checkpoint.session)
      manager:enqueue("playerOpen", "show", {message = "old player"})
      manager:enqueue("$ui", "open", {id = "playerOpen"})
      manager:suspend({hasPlayer = true, inWorld = false, worldGeneration = 2, playerGeneration = 1})
      manager = UiManager.new(checkpoint, definitions,
        {hasPlayer = true, inWorld = true, worldGeneration = 3, playerGeneration = 1})
      manager:restore()
      return {checkpoint.open.playerOpen, #checkpoint.queue}
    )LUA");
            ASSERT_TRUE(survived) << survived.error().what();
            EXPECT_EQ(*survived, (Json(JsonArray{true, 2})));
            EXPECT_FALSE(released.expired());
            EXPECT_EQ(panes.top_pane(), worldPane);
            auto dropped = script->eval<Json>(String(std::string_view(restoreTransition ? R"LUA(
      manager = UiManager.new(checkpoint, definitions,
        {hasPlayer = true, inWorld = true, worldGeneration = 3, playerGeneration = 2})
      manager:restore()
      return {checkpoint.open.playerOpen == nil, #checkpoint.queue}
    )LUA"
                                                                                        : R"LUA(
      manager:suspend({hasPlayer = true, inWorld = true, worldGeneration = 3, playerGeneration = 2})
      return {checkpoint.open.playerOpen == nil, #checkpoint.queue}
    )LUA")));
            ASSERT_TRUE(dropped) << dropped.error().what();
            EXPECT_EQ(*dropped, (Json(JsonArray{true, 0})));
            EXPECT_TRUE(released.expired());
            EXPECT_FALSE(panes.top_pane());
        }
        auto unavailable = script->eval<bool>(R"LUA(
    manager = UiManager.new({}, definitions, {hasPlayer = false, inWorld = false, playerGeneration = 2})
    return manager:open("playerOpen")
  )LUA");
        ASSERT_TRUE(unavailable) << unavailable.error().what();
        EXPECT_FALSE(*unavailable);
    });

const GameTestRegistration UI_INPUT_AND_QUEUE(
    "LuaUiManager", "NativePriorityReloadPairingAndDeferredHandlerEvents", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        PaneManager panes(**context);
        Map<String, std::shared_ptr<ScriptTestPane>> instances;
        LuaUpdateScript controller(fixture.root());
        ASSERT_TRUE(controller.set_script("/interface/asterbound/ui/manager.lua"));
        ASSERT_TRUE(controller.set_lua_root(*luaRoot));
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(callbacks.register_callback("paneDisplayed", [&](String const& id) {
            auto instance = instances.find_ref(id);
            return instance && instance->get()->is_displayed();
        }));
        ASSERT_TRUE(
            callbacks.register_callback("bindRegisteredPane",
                                        [&](String const& id)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            auto instance = instances.find_ref(id);
                                            if (!instance)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = instance->get()->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            callbacks.register_callback("callPane",
                                        [&](String const& id, String const& method,
                                            JsonArray const& args)
                                            -> std::expected<std::optional<Json>, StarException> {
                                            auto instance = instances.find_ref(id);
                                            if (!instance)
                                                return std::unexpected(
                                                    GuiException("Missing test pane"));
                                            return instance->get()->call(method, args);
                                        }));
        ASSERT_TRUE(callbacks.register_callback("displayRegisteredPane",
                                                [&](String const& id)
                                                    -> std::expected<void, StarException> {
                                                    auto instance = instances.find_ref(id);
                                                    if (!instance)
                                                        return std::unexpected(
                                                            GuiException("Missing test pane"));
                                                    if (panes.is_displayed(instance->get()))
                                                        return instance->get()->show();
                                                    return panes.display_pane(PaneLayer::Window,
                                                                              instance->get(), {});
                                                }));
        ASSERT_TRUE(
            callbacks
                .register_callback("destroyPane",
                                   [&](String const& id) -> std::expected<void, StarException> {
                                       auto instance = instances.find_ref(id);
                                       if (!instance)
                                           return {};
                                       if (panes.is_displayed(instance->get())) {
                                           if (auto dismissed = panes.dismiss_pane(instance->get());
                                               !dismissed)
                                               return std::unexpected(std::move(dismissed.error()));
                                       }
                                       instances.remove(id);
                                       return {};
                                   }));
        ASSERT_TRUE(callbacks.register_callback("paneLayerOccupied", [&](String const&) {
            return panes.has_pane({PaneLayer::ModalWindow});
        }));
        ASSERT_TRUE(callbacks.register_callback("paneInputTargets",
                                                [&]() -> std::expected<JsonArray, StarException> {
                                                    auto targets = panes.input_target_panes();
                                                    if (!targets)
                                                        return std::unexpected(
                                                            std::move(targets.error()));
                                                    JsonArray ids;
                                                    for (auto const& pane : *targets)
                                                        for (auto const& entry : instances)
                                                            if (entry.second == pane)
                                                                ids.push_back(entry.first);
                                                    return ids;
                                                }));
        ASSERT_TRUE(controller.add_callbacks("interface", callbacks));
        ASSERT_TRUE(controller.init());
        unsigned cancellations = 0;
        for (auto const& id : {String("a"), String("b")}) {
            auto created = ScriptTestPane::create(**context);
            ASSERT_TRUE(created) << created.error().what();
            auto pane = std::move(*created);
            pane->set_anchor(PaneAnchor::BottomLeft);
            ASSERT_TRUE(pane->set_lua_root(*luaRoot));
            LuaCallbacks host;
            ASSERT_TRUE(
                host.register_callback("send",
                                       [&, id](String const& event,
                                               Json payload) -> std::expected<void, StarException> {
                                           auto queued =
                                               controller.invoke<Json>("enqueue", id, event,
                                                                       std::move(payload));
                                           if (!queued)
                                               return std::unexpected(std::move(queued.error()));
                                           return {};
                                       }));
            ASSERT_TRUE(host.register_callback("cancelled", [&]() { ++cancellations; }));
            ASSERT_TRUE(pane->add_callbacks("host", std::move(host)));
            auto displayed = panes.display_pane(PaneLayer::Window, pane, {});
            ASSERT_TRUE(displayed) << displayed.error().what();
            ASSERT_TRUE(pane->evaluate(R"LUA(
      function onAction(action, pressed, event)
        storage.held = pressed
        if event and event.cancelled then host.cancelled() end
        return true
      end
      function onEvent(name, payload)
        storage.events = (storage.events or 0) + 1
        host.send(name, payload)
      end
    )LUA"));
            instances.set(id, std::move(pane));
        }
        String setup = R"LUA(
    local definitions = {
      a = {config = {}, scope = "session", order = 100, actions = {Probe = "hold"}},
      b = {config = {}, scope = "session", order = 0, actions = {Probe = "hold"}}
    }
    storage.open = storage.open or {a = true, b = true}
    manager = UiManager.new(storage, definitions, {inWorld = true, worldGeneration = 1})
    manager:restore()
    function enqueue(id, event, payload) manager:enqueue(id, event, payload) end
    return true
  )LUA";
        ASSERT_TRUE(controller.eval<Json>(setup));
        auto initial = controller.eval<Json>(R"LUA(
    local order = UiManager.new({}, {b = {config = {}, order = 1}}, {})
    assert(order:ordered()[1] == "b")
    order:register("a", {config = {}, order = 1})
    assert(table.concat(order:ordered()) == "ab")
    order:register("a", {config = {}, order = 2})
    assert(table.concat(order:ordered()) == "ba")
    local configured = pcall(UiManager.new, {}, {Inventory = {config = {}}}, {})
    local registered = pcall(function() manager:register("Inventory", {config = {}, open = true}) end)
    local handled = manager:input({type = "keyDown", key = 1, actions = {"Probe"}})
    return {configured, registered, manager.definitions.Inventory == nil,
      storage.registered.Inventory == nil, handled, storage.pressed["1"].id}
  )LUA");
        ASSERT_TRUE(initial) << initial.error().what();
        ASSERT_TRUE(*initial);
        EXPECT_EQ(**initial, (Json(JsonArray{false, false, true, true, true, "b"})));

        auto a = instances.value("a");
        auto b = instances.value("b");
        ASSERT_TRUE(a);
        ASSERT_TRUE(b);
        ASSERT_TRUE(panes.dismiss_pane(a));
        auto redisplayed = panes.display_pane(PaneLayer::Window, a, {});
        ASSERT_TRUE(redisplayed) << redisplayed.error().what();
        // Native redisplay raises A above B despite the fixed declaration order.
        ASSERT_TRUE(
            a->evaluate("function onAction(action, pressed, event) storage.held = pressed; if "
                        "event and event.cancelled then host.cancelled() end; return true end"));
        auto raised = controller.eval<Json>("manager:input({type='keyDown', key=2, "
                                            "actions={'Probe'}}); return storage.pressed['2'].id");
        ASSERT_TRUE(raised) << raised.error().what();
        ASSERT_TRUE(*raised);
        EXPECT_EQ(**raised, Json("a"));
        auto modal = InputOrderPane::create(**context, false);
        ASSERT_TRUE(modal) << modal.error().what();
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *modal, {}));
        auto blocked = controller.eval<Json>(
            "return manager:input({type='keyDown', key=3, actions={'Probe'}})");
        ASSERT_TRUE(blocked) << blocked.error().what();
        ASSERT_TRUE(*blocked);
        EXPECT_EQ(**blocked, Json(false));
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        auto editor = text_editor(**context, "");
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE(b->add_child("editor", *editor));
        ASSERT_TRUE((*editor)->focus());
        auto captured = panes.input_target_panes();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_EQ(*captured, (List<std::shared_ptr<Pane>>{b}));
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *modal));
        auto covered = controller.eval<Json>(R"LUA(
    return #interface.paneInputTargets() == 0 and
      not manager:input({type = "keyDown", key = 3, actions = {"Probe"}})
  )LUA");
        ASSERT_TRUE(covered && *covered);
        EXPECT_EQ(**covered, Json(true));
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        ASSERT_TRUE((*editor)->blur());

        ASSERT_TRUE(controller.uninit());
        ASSERT_TRUE(controller.init());
        ASSERT_TRUE(controller.eval<Json>(setup));
        auto released = controller.eval<Json>(R"LUA(
    local paired = manager:input({type = "keyUp", key = 1, actions = {}})
    manager:close("a")
    return {paired, storage.pressed["1"] == nil, storage.pressed["2"] == nil}
  )LUA");
        ASSERT_TRUE(released) << released.error().what();
        ASSERT_TRUE(*released);
        EXPECT_EQ(**released, (Json(JsonArray{true, true, true})));
        EXPECT_EQ(cancellations, 1u);
        auto held = b->evaluate("return storage.held");
        ASSERT_TRUE(held) << held.error().what();
        ASSERT_TRUE(*held);
        EXPECT_EQ(**held, Json(false));

        auto first = controller.eval<Json>(
            "manager:enqueue('b','pulse',{}); manager:update(); return #storage.queue");
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(*first);
        EXPECT_EQ(**first, Json(1));
        auto events = b->evaluate("return storage.events");
        ASSERT_TRUE(events) << events.error().what();
        ASSERT_TRUE(*events);
        EXPECT_EQ(**events, Json(1));
        auto second = controller.eval<Json>("manager:update(); return #storage.queue");
        ASSERT_TRUE(second) << second.error().what();
        ASSERT_TRUE(*second);
        EXPECT_EQ(**second, Json(1));
        events = b->evaluate("return storage.events");
        ASSERT_TRUE(events) << events.error().what();
        ASSERT_TRUE(*events);
        EXPECT_EQ(**events, Json(2));
        // The first event echoes into the next batch. On failure the untouched
        // tail must precede that echo; the failing operation must not replay.
        auto recovery = controller.eval<Json>(R"LUA(
    manager:enqueue("$ui", "missing", {})
    manager:enqueue("b", "tail1", {})
    manager:enqueue("b", "tail2", {})
    local ok, err = pcall(manager.flush, manager)
    assert(not ok and tostring(err):find("Unknown UI operation: missing", 1, true))
    manager:flush()
    return {storage.queue[1].event, storage.queue[2].event, storage.queue[3].event, #storage.queue}
  )LUA");
        ASSERT_TRUE(recovery && *recovery);
        EXPECT_EQ(**recovery, (Json(JsonArray{"tail1", "tail2", "pulse", 3})));
        ASSERT_TRUE(controller.eval<Json>("manager:shutdown()"));
        ASSERT_TRUE(controller.uninit());
        EXPECT_TRUE(instances.empty());
        EXPECT_FALSE(panes.top_pane());
    });

const GameTestRegistration UI_RETAINED_WINDOW(
    "LuaUiManager", "RetainedDismissalReopensNativeStateButPlayerExpiryAndShutdownDestroy",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto script = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(script) << script.error().what();
        auto rootCallbacks = lua_bindings::make_root_callbacks(fixture.root());
        ASSERT_TRUE(rootCallbacks) << rootCallbacks.error().what();
        ASSERT_TRUE(script->set_callbacks("root", *rootCallbacks));
        PaneManager panes(**context);
        std::shared_ptr<ScriptTestPane> instance;
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(callbacks.register_callback("paneDisplayed", [&](String const&) {
            return instance && instance->is_displayed();
        }));
        ASSERT_TRUE(
            callbacks.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!instance)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = instance->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            callbacks.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (!instance)
                                                return std::unexpected(
                                                    GuiException("Missing retained pane"));
                                            return panes.display_pane(PaneLayer::Window, instance,
                                                                      {});
                                        }));
        ASSERT_TRUE(
            callbacks.register_callback("destroyPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (!instance)
                                                return {};
                                            if (panes.is_displayed(instance)) {
                                                if (auto dismissed = panes.dismiss_pane(instance);
                                                    !dismissed)
                                                    return std::unexpected(
                                                        std::move(dismissed.error()));
                                            }
                                            instance.reset();
                                            return {};
                                        }));
        ASSERT_TRUE(script->set_callbacks("interface", callbacks));
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        instance = std::move(*created);
        instance->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(instance->set_lua_root(*luaRoot));
        auto textbox = text_editor(**context, "Retained band Ω");
        ASSERT_TRUE(textbox) << textbox.error().what();
        ASSERT_TRUE(instance->add_child("band", *textbox));
        std::weak_ptr<Pane> released = instance;
        auto opened = script->eval<bool>(R"LUA(
    local definition = root.assetJson("/interface.config:panes.songbook")
    checkpoint = {}
    definitions = {songbook = definition}
    session = {hasPlayer = true, inWorld = true, playerGeneration = 1, worldGeneration = 1}
    manager = UiManager.new(checkpoint, definitions, session)
    return manager:open("songbook")
  )LUA");
        ASSERT_TRUE(opened) << opened.error().what();
        EXPECT_TRUE(*opened);
        ASSERT_TRUE(panes.dismiss_pane(instance));
        ASSERT_TRUE(script->eval<LuaValue>("manager:update()"));
        EXPECT_FALSE(released.expired());
        EXPECT_FALSE(panes.top_pane());
        auto reopened = script->eval<bool>(R"LUA(
    manager = UiManager.new(checkpoint, definitions,
      {hasPlayer = true, inWorld = true, playerGeneration = 1, worldGeneration = 2})
    manager:restore()
    assert(not checkpoint.open.songbook)
    return manager:open("songbook")
  )LUA");
        ASSERT_TRUE(reopened) << reopened.error().what();
        EXPECT_TRUE(*reopened);
        EXPECT_EQ((*textbox)->get_text(), String("Retained band Ω"));
        EXPECT_EQ(panes.top_pane(), instance);
        ASSERT_TRUE(panes.dismiss_pane(instance));
        ASSERT_TRUE(script->eval<LuaValue>("manager:update()"));
        auto expired = script->eval<bool>(R"LUA(
    manager:enqueue("$ui", "open", {id = "songbook"})
    manager:suspend({hasPlayer = true, inWorld = true, playerGeneration = 2, worldGeneration = 2})
    return checkpoint.open.songbook == nil and #checkpoint.queue == 0
  )LUA");
        ASSERT_TRUE(expired) << expired.error().what();
        EXPECT_TRUE(*expired);
        EXPECT_TRUE(released.expired());
        for (auto const& operation :
             {String("manager:close('songbook')"), String("manager:shutdown()"),
              String("manager:register('songbook', definitions.songbook)")}) {
            auto replacement = ScriptTestPane::create(**context);
            ASSERT_TRUE(replacement) << replacement.error().what();
            instance = std::move(*replacement);
            ASSERT_TRUE(instance->set_lua_root(*luaRoot));
            released = instance;
            // This is an allocated but normally dismissed retained instance.
            ASSERT_TRUE(script->eval<LuaValue>("checkpoint.open.songbook = false"));
            ASSERT_TRUE(script->eval<LuaValue>(operation));
            EXPECT_TRUE(released.expired());
        }
    });

const GameTestRegistration UI_GLOBAL_ACTIONS(
    "LuaUiManager", "LazyGlobalToggleRespectsNativeModalFocusRepeatAndReload",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto script = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(script) << script.error().what();
        PaneManager panes(**context);
        std::shared_ptr<ScriptTestPane> instance;
        bool modalMenu = false;
        unsigned created = 0;
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(callbacks.register_callback("paneLayerOccupied", [&](String const&) {
            return panes.has_pane({PaneLayer::ModalWindow});
        }));
        ASSERT_TRUE(callbacks.register_callback("paneInputTargets", [&] {
            if (!instance || panes.top_pane() != instance)
                return JsonArray{};
            return modalMenu ? JsonArray{"EscapeDialog"} : JsonArray{"probe"};
        }));
        ASSERT_TRUE(
            callbacks.register_callback("createPane",
                                        [&](String const&, Json const&,
                                            String const&) -> std::expected<void, StarException> {
                                            auto result = ScriptTestPane::create(**context);
                                            if (!result)
                                                return std::unexpected(std::move(result.error()));
                                            instance = std::move(*result);
                                            instance->set_anchor(PaneAnchor::BottomLeft);
                                            ++created;
                                            return instance->set_lua_root(*luaRoot);
                                        }));
        ASSERT_TRUE(callbacks.register_callback("paneDisplayed", [&](String const&) {
            return instance && instance->is_displayed();
        }));
        ASSERT_TRUE(
            callbacks.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!instance)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = instance->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            callbacks
                .register_callback("displayRegisteredPane",
                                   [&](String const&) -> std::expected<void, StarException> {
                                       if (panes.is_displayed(instance))
                                           return instance->show();
                                       auto displayed =
                                           panes.display_pane(modalMenu ? PaneLayer::ModalWindow
                                                                        : PaneLayer::Window,
                                                              instance, {});
                                       if (!displayed)
                                           return std::unexpected(std::move(displayed.error()));
                                       if (modalMenu) {
                                           // Exercise the production action handler without initializing renderer-backed labels.
                                           auto loaded = instance->evaluate(
                                               "require "
                                               "'/interface/asterbound/escapemenu/escapemenu.lua'");
                                           if (!loaded)
                                               return std::unexpected(std::move(loaded.error()));
                                       }
                                       return {};
                                   }));
        ASSERT_TRUE(
            callbacks.register_callback("destroyPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (instance && panes.is_displayed(instance)) {
                                                if (auto dismissed = panes.dismiss_pane(instance);
                                                    !dismissed)
                                                    return std::unexpected(
                                                        std::move(dismissed.error()));
                                            }
                                            instance.reset();
                                            return {};
                                        }));
        ASSERT_TRUE(callbacks.register_callback("callPane", [&](String const&, String const& method,
                                                                JsonArray const& arguments) {
            return instance->call(method, arguments);
        }));
        ASSERT_TRUE(script->set_callbacks("interface", callbacks));
        ASSERT_TRUE(script->eval<LuaValue>(R"LUA(
    state = {}
    definitions = {probe = {config = {}, scope = "player", retain = true, globalActions = {Probe = "toggle"}}}
    session = {hasPlayer = true, playerGeneration = 1, worldGeneration = 1}
    engineAction = "Probe"
    manager = UiManager.new(state, definitions, session)
    function press(captured)
      return manager:input({type = "keyDown", key = 7, keyboardCaptured = captured, actions = {engineAction}})
    end
    function release()
      return manager:input({type = "keyUp", key = 7, actions = {}})
    end
  )LUA"));
        auto modal = InputOrderPane::create(**context, false);
        ASSERT_TRUE(modal) << modal.error().what();
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *modal, {}));
        auto blocked = script->eval<bool>("return press(false)");
        ASSERT_TRUE(blocked) << blocked.error().what();
        EXPECT_FALSE(*blocked);
        EXPECT_EQ(created, 0u);
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        auto focused = InputOrderPane::create(**context, false);
        ASSERT_TRUE(focused) << focused.error().what();
        auto editor = text_editor(**context, "");
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE((*focused)->add_child("editor", *editor));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, *focused, {}));
        ASSERT_TRUE((*editor)->focus());
        auto captured = panes.keyboard_captured_pane();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_EQ(*captured, *focused);
        blocked = script->eval<bool>("return press(true)");
        ASSERT_TRUE(blocked) << blocked.error().what();
        EXPECT_FALSE(*blocked);
        EXPECT_EQ(created, 0u);
        ASSERT_TRUE((*editor)->blur());
        auto opened = script->eval<bool>("return press(false)");
        ASSERT_TRUE(opened) << opened.error().what();
        EXPECT_TRUE(*opened);
        EXPECT_EQ(created, 1u);
        EXPECT_EQ(panes.top_pane(), instance);
        // Reconstruct the production manager checkpoint while a key remains held.
        auto repeated = script->eval<bool>("manager = UiManager.new(state, definitions, session); "
                                           "manager:restore(); return press(false)");
        ASSERT_TRUE(repeated) << repeated.error().what();
        EXPECT_TRUE(*repeated);
        EXPECT_FALSE(instance->is_dismissed());
        ASSERT_TRUE(script->eval<bool>("return release()"));
        ASSERT_TRUE(script->eval<bool>("return press(false)"));
        EXPECT_TRUE(instance->is_dismissed());
        ASSERT_TRUE(panes.update(0));
        ASSERT_TRUE(script->eval<LuaValue>("manager:update(); release()"));
        ASSERT_TRUE(script->eval<bool>("return press(false)"));
        EXPECT_EQ(created, 1u);
        EXPECT_FALSE(instance->is_dismissed());
        ASSERT_TRUE(script->eval<LuaValue>(
            "release(); manager:suspend({hasPlayer=true, playerGeneration=2})"));
        EXPECT_FALSE(instance);
        EXPECT_EQ(panes.top_pane(), *focused);
        ASSERT_TRUE(panes.dismiss_all_panes());

        // A remapped opener need not also be GuiClose. Its local action must close
        // its own modal while unrelated modal barriers still block global opening.
        modalMenu = true;
        auto rootCallbacks = lua_bindings::make_root_callbacks(fixture.root());
        ASSERT_TRUE(rootCallbacks);
        ASSERT_TRUE(script->set_callbacks("root", *rootCallbacks));
        ASSERT_TRUE(script->eval<LuaValue>(R"LUA(
    state = {}
    definitions = {EscapeDialog = root.assetJson("/interface.config:panes.EscapeDialog")}
    engineAction = "InterfaceEscapeMenu"
    manager = UiManager.new(state, definitions, session)
  )LUA"));
        auto menuOpened = script->eval<bool>("return press(false)");
        ASSERT_TRUE(menuOpened);
        EXPECT_TRUE(*menuOpened);
        EXPECT_FALSE(instance->is_dismissed());
        ASSERT_TRUE(script->eval<bool>("return press(false)"));
        EXPECT_FALSE(instance->is_dismissed());
        ASSERT_TRUE(script->eval<bool>("return release()"));
        auto menuClosed = script->eval<bool>("return press(false)");
        ASSERT_TRUE(menuClosed);
        EXPECT_TRUE(*menuClosed);
        EXPECT_TRUE(instance->is_dismissed());
        ASSERT_TRUE(panes.update(0));
        ASSERT_TRUE(script->eval<LuaValue>("manager:update(); release()"));
        ASSERT_TRUE(script->eval<bool>("return press(false)"));
        EXPECT_FALSE(instance->is_dismissed());
        EXPECT_EQ(created, 2u);
        ASSERT_TRUE(script->eval<LuaValue>("release(); manager:shutdown()"));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration UI_PAUSE_POLICY(
    "LuaUiManager", "OnlyDisplayedPauseMenusPauseRegardlessOfOtherModals", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto script = (*luaRoot)->create_context("/interface/asterbound/ui/controller.lua");
        ASSERT_TRUE(script) << script.error().what();
        PaneManager panes(**context);
        std::shared_ptr<Pane> escape, options;
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("paneDisplayed", [&](String const& id) {
            auto pane = id == "EscapeDialog" ? escape : id == "Options" ? options : nullptr;
            return pane && pane->is_displayed();
        }));
        ASSERT_TRUE(script->set_callbacks("interface", callbacks));
        auto checkPause = [&](bool expected) {
            auto paused = script->eval<bool>("return pauseRequested()");
            ASSERT_TRUE(paused) << paused.error().what();
            EXPECT_EQ(*paused, expected);
        };
        checkPause(false);

        auto createPane = [&]() -> std::expected<std::shared_ptr<Pane>, StarException> {
            auto pane = Pane::create(**context);
            if (!pane)
                return std::unexpected(std::move(pane.error()));
            (*pane)->set_anchor(PaneAnchor::BottomLeft);
            return *pane;
        };
        auto escapePane = createPane();
        auto optionsPane = createPane();
        auto otherModal = createPane();
        ASSERT_TRUE(escapePane);
        ASSERT_TRUE(optionsPane);
        ASSERT_TRUE(otherModal);
        escape = *escapePane;
        options = *optionsPane;
        checkPause(false);
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *otherModal, {}));
        checkPause(false);

        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, escape, {}));
        checkPause(true);
        ASSERT_TRUE(escape->hide());
        checkPause(true);
        ASSERT_TRUE(panes.dismiss_pane(escape));
        checkPause(false);

        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, options, {}));
        checkPause(true);
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, escape, {}));
        checkPause(true);
        ASSERT_TRUE(panes.dismiss_pane(options));
        checkPause(true);
        ASSERT_TRUE(panes.dismiss_pane(escape));
        checkPause(false);

        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, options, {}));
        checkPause(true);
        ASSERT_TRUE(panes.dismiss_pane(options));
        checkPause(false);
        ASSERT_TRUE(panes.dismiss_pane(*otherModal));
    });

const GameTestRegistration CODEX_PRESENTATION(
    "LuaCodex", "DomainIdentityReadReorderPageBoundsModalDeferralAndReload", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface")));
        String firstPath = File::relative_to(overlay, "interface/zzcodex-one.codex");
        ASSERT_TRUE(File::write_file(String(R"JSON({
    "id":"zzcodex-one","title":"Duplicate","species":"apex","icon":"codex/iconBook.png",
    "contentPages":["First α","Second β"]
  })JSON"),
                                     firstPath));
        ASSERT_TRUE(File::write_file(String(R"JSON({
    "id":"zzcodex-two","title":"Duplicate","species":"apex","contentPages":["Other book"]
  })JSON"),
                                     File::relative_to(overlay, "interface/zzcodex-two.codex")));
        ASSERT_TRUE(File::write_file(String(R"JSON({
    "id":"zzcodex-empty","title":"Empty","contentPages":[]
  })JSON"),
                                     File::relative_to(overlay, "interface/zzcodex-empty.codex")));
        // Count calls through the production player bindings, without replacing
        // either the returned books or the pane's native list and its callbacks.
        ASSERT_TRUE(File::write_file(String(R"LUA(
      local initialize = init
      local lists, legacy, details = 0, 0, {}
      function init()
        local summaries, list, detail = player.getCodexSummaries, player.getCodexList, player.getCodex
        player.getCodexSummaries = function() lists = lists + 1; return summaries() end
        player.getCodexList = function() legacy = legacy + 1; return list() end
        player.getCodex = function(id) details[#details + 1] = id; return detail(id) end
        initialize()
      end
      function codexQueries() return {lists, legacy, details} end
    )LUA"),
                                     File::relative_to(overlay, "observe-codex.lua")));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "codex.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks) << playerCallbacks.error().what();
        auto controller = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(controller) << controller.error().what();
        ASSERT_TRUE(controller->set_callbacks("player", *playerCallbacks));
        auto emptyLists = controller->eval<Json>(R"LUA(
      local legacy, summaries = player.getCodexList(), player.getCodexSummaries()
      assert(#legacy == 0 and #summaries == 0)
      assert(getmetatable(legacy).__typehint == getmetatable(jarray()).__typehint)
      assert(getmetatable(summaries) == nil)
      return {legacy, summaries}
    )LUA");
        ASSERT_TRUE(emptyLists) << emptyLists.error().what();
        EXPECT_EQ(*emptyLists, (Json(JsonArray{JsonArray{}, JsonObject{}})));
        auto domain = (*player)->codexes();
        auto first = domain->learn("zzcodex-one");
        auto second = domain->learn("zzcodex-two");
        auto empty = domain->learn("zzcodex-empty", true);
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(second) << second.error().what();
        ASSERT_TRUE(empty) << empty.error().what();
        ASSERT_EQ(*first, CodexLearnResult::Learned);
        ASSERT_EQ(*second, CodexLearnResult::Learned);
        ASSERT_EQ(*empty, CodexLearnResult::Learned);
        auto firstBook = domain->find("zzcodex-one");
        ASSERT_TRUE(firstBook);
        EXPECT_EQ(firstBook->icon(), String("/interface/codex/iconBook.png"));
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/interface/asterbound/codex/codex.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        paneConfig->set("gui", JsonObject{});
        paneConfig->set("scripts",
                        JsonArray{"/interface/asterbound/codex/codex.lua", "/observe-codex.lua"});
        auto createdPane = BaseScriptPane::create(**context, *paneConfig);
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        // Actual native controls and domain callbacks; only renderer-dependent label
        // drawing is replaced by the same widget.setText-capable native TextBox.
        for (auto const& name : {String("pageText"), String("titleLabel"), String("pageLabel"),
                                 String("pageNum"), String("selectLabel")}) {
            auto text = text_editor(**context, "");
            ASSERT_TRUE(text) << text.error().what();
            (*text)->set_max_width(-1);
            ASSERT_TRUE(pane->add_child(name, *text));
        }
        for (auto const& name : {String("prevButton"), String("nextButton")}) {
            auto button = ButtonWidget::create(**context);
            ASSERT_TRUE(button) << button.error().what();
            ASSERT_TRUE(pane->add_child(name, *button));
        }
        auto group = std::make_shared<ButtonGroupWidget>(**context);
        for (auto const& entry : {std::pair{-1, String("apex")}, std::pair{5, String("other")}}) {
            auto button = ButtonWidget::create(**context);
            ASSERT_TRUE(button) << button.error().what();
            (*button)->set_data(JsonObject{{"species", entry.second}});
            ASSERT_TRUE((*button)->set_button_group(group, entry.first));
            ASSERT_TRUE(group->add_child(entry.second, *button));
        }
        ASSERT_TRUE(group->select(-1));
        ASSERT_TRUE(pane->add_child("speciesTabs", group));
        group->set_callback([&](Widget&) -> std::expected<void, StarException> {
            auto result = pane->call("updateSpecies", {});
            if (!result)
                return std::unexpected(std::move(result.error()));
            return {};
        });
        auto scroll = std::make_shared<Widget>(**context);
        auto schema = Json::parse_json(R"JSON({
    "spacing":[0,0],"memberSize":[160,12],
    "listTemplate":{
      "bookName":{"type":"textbox","position":[0,0],"maxWidth":-1},
      "bookIcon":{"type":"image","position":[0,0],"file":""}
    }
  })JSON");
        ASSERT_TRUE(schema) << schema.error().what();
        auto list = ListWidget::create(**context, *schema);
        ASSERT_TRUE(list) << list.error().what();
        (*list)->register_member_callback("bookName",
                                          [](Widget&) -> std::expected<void, StarException> {
                                              return {};
                                          });
        (*list)->set_callback([&](Widget&) -> std::expected<void, StarException> {
            auto result = pane->call("selectCodex", {});
            if (!result)
                return std::unexpected(std::move(result.error()));
            return {};
        });
        ASSERT_TRUE(scroll->add_child("bookList", *list));
        ASSERT_TRUE(pane->add_child("scrollArea", scroll));
        PaneManager panes(**context);
        auto rootCallbacks = lua_bindings::make_root_callbacks(root);
        ASSERT_TRUE(rootCallbacks) << rootCallbacks.error().what();
        ASSERT_TRUE(controller->set_callbacks("root", *rootCallbacks));
        auto listContracts = controller->eval<Json>(R"LUA(
      local function check_fields(row, fields)
        local count = 0
        for key, value in pairs(row) do
          assert(type(value) == fields[key], "unexpected field: " .. key)
          count = count + 1
        end
        return count
      end
      local summaries, legacy = player.getCodexSummaries(), player.getCodexList()
      local array_hint, object_hint = getmetatable(jarray()).__typehint, getmetatable(jobject()).__typehint
      assert(#summaries == 3 and #legacy == 3)
      assert(getmetatable(summaries) == nil and getmetatable(legacy).__typehint == array_hint)
      for i, row in ipairs(summaries) do
        local old = legacy[i]
        assert(getmetatable(row) == nil and getmetatable(old).__typehint == object_hint)
        assert(check_fields(row, {id="string", read="boolean", title="string", icon="string", species="string"}) == 5)
        assert(check_fields(old, {id="string", read="boolean"}) == 2)
        assert(old.id == row.id and old.read == row.read)
      end
      assert(not summaries[1].read and not summaries[2].read)
      assert(summaries[1].title == "Duplicate" and summaries[2].title == "Duplicate")
      assert(summaries[3].id == "zzcodex-empty" and summaries[3].read)

      codex_saved_summaries, codex_saved_legacy = coroutine.wrap(function()
        return player.getCodexSummaries(), player.getCodexList()
      end)()
      local changed_summary, changed_row = summaries[1], legacy[1]
      assert(summaries ~= codex_saved_summaries and legacy ~= codex_saved_legacy)
      assert(changed_summary ~= codex_saved_summaries[1] and changed_row ~= codex_saved_legacy[1])
      changed_summary.title = "changed"
      changed_row.id = "changed"
      changed_row.read = true
      changed_row.nullField = nil
      assert(jsize(changed_row) == 3 and jsize(legacy[2]) == 2 and jsize(codex_saved_legacy[1]) == 2)
      assert(codex_saved_summaries[1].title == "Duplicate" and codex_saved_legacy[1].id ~= "changed")
      assert(player.getCodexSummaries()[1].title == "Duplicate" and player.getCodexList()[1].id ~= "changed")

      assert(player.markCodexRead("zzcodex-one"))
      local reordered, legacy_reordered = player.getCodexSummaries(), player.getCodexList()
      assert(reordered[1].id == "zzcodex-two" and not reordered[1].read)
      assert(reordered[2].id == "zzcodex-one" and reordered[2].read)
      assert(reordered[3].id == "zzcodex-empty" and reordered[3].read)
      for i, row in ipairs(reordered) do
        assert(row.id == legacy_reordered[i].id and row.read == legacy_reordered[i].read)
      end
      assert(not codex_saved_summaries[1].read and not codex_saved_summaries[2].read)
      assert(not codex_saved_legacy[1].read and not codex_saved_legacy[2].read)
      assert(player.markCodexUnread("zzcodex-one"))

      for i = #legacy, 1, -1 do legacy[i] = nil end
      legacy[1] = nil
      assert(#legacy == 0 and jsize(legacy) == 1 and #codex_saved_legacy == 3)
      return {legacy, changed_row}
    )LUA");
        ASSERT_TRUE(listContracts) << listContracts.error().what();
        EXPECT_EQ(*listContracts,
                  (Json(JsonArray{JsonArray{Json()}, JsonObject{{"id", "changed"},
                                                                {"read", true},
                                                                {"nullField", Json()}}})));
        LuaCallbacks interface;
        ASSERT_TRUE(
            interface.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(interface.register_callback("paneLayerOccupied", [&](String const&) {
            return panes.has_pane({PaneLayer::ModalWindow});
        }));
        ASSERT_TRUE(interface.register_callback("paneDisplayed", [&](String const&) {
            return pane && pane->is_displayed();
        }));
        ASSERT_TRUE(
            interface.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            auto result = pane->make_pane_callbacks();
                                            if (!result)
                                                return std::unexpected(std::move(result.error()));
                                            return std::optional<LuaCallbacks>(std::move(*result));
                                        }));
        ASSERT_TRUE(
            interface.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (panes.is_displayed(pane))
                                                return pane->show();
                                            return panes.display_pane(PaneLayer::Window, pane, {});
                                        }));
        ASSERT_TRUE(interface.register_callback("callPane", [&](String const&, String const& method,
                                                                JsonArray const& args) {
            return pane->call(method, args);
        }));
        ASSERT_TRUE(controller->set_callbacks("interface", interface));
        auto initialized = controller->eval<LuaValue>(R"LUA(
    require "/interface/asterbound/codex/unread.lua"
    definitions = {codex = root.assetJson("/interface.config:panes.codex")}
    session = {hasPlayer=true, playerGeneration=1, worldGeneration=1}
    checkpoint = {session = session}
    manager = UiManager.new(checkpoint, definitions, session)
    manager:restore()
  )LUA");
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto modal = InputOrderPane::create(**context, false);
        ASSERT_TRUE(modal) << modal.error().what();
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *modal, {}));
        auto pendingId = domain->first_unread()->id();
        ASSERT_TRUE(controller->eval<LuaValue>("CodexUnread.update(manager)"));
        EXPECT_FALSE(panes.is_displayed(pane));
        EXPECT_FALSE(domain->is_read(pendingId));
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        ASSERT_TRUE(controller->eval<LuaValue>("CodexUnread.update(manager)"));
        EXPECT_TRUE(panes.is_displayed(pane));
        EXPECT_TRUE(domain->is_read(pendingId));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json(pendingId));
        auto queries = pane->call("codexQueries");
        ASSERT_TRUE(queries && *queries);
        // Initial rows and the first read-state change each need one snapshot;
        // no detail query for the other visible title or the hidden species.
        EXPECT_EQ(**queries, (Json(JsonArray{2, 0, JsonArray{pendingId}})));
        auto selectedRow = (*list)->selected_widget();
        for (unsigned frame = 0; frame != 8; ++frame)
            ASSERT_TRUE(pane->call("update"));
        auto idleQueries = pane->call("codexQueries");
        ASSERT_TRUE(idleQueries && *idleQueries);
        EXPECT_EQ(**idleQueries, **queries);
        EXPECT_EQ((*list)->selected_widget(), selectedRow);
        // Selecting either identical title must retain ID, even when marking it read
        // changes unread-first domain order and synchronously rebuilds the real list.
        auto remainingId = domain->first_unread()->id();
        ASSERT_EQ((*list)->list_size(), 2u);
        EXPECT_EQ((*list)->item_at(0)->data(), Json(remainingId));
        ASSERT_TRUE((*list)->set_selected(0));
        EXPECT_TRUE(domain->is_read(remainingId));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json(remainingId));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-one"}));
        EXPECT_TRUE(domain->is_read("zzcodex-one"));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-one"));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-two"}));
        EXPECT_TRUE(domain->is_read("zzcodex-two"));
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-two"));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-one"}));
        ASSERT_TRUE(pane->call("nextButton", {}));
        ASSERT_TRUE(pane->call("nextButton", {}));
        auto text = pane->fetch_child<TextBoxWidget>("pageText");
        ASSERT_TRUE(text);
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-one"));
        // Scope survival on warp/controller reload cannot re-consume any read entry.
        ASSERT_TRUE(controller->eval<LuaValue>(R"LUA(
    manager = UiManager.new(checkpoint, definitions, {hasPlayer=true, playerGeneration=1, worldGeneration=2})
    manager:restore()
    CodexUnread.update(manager)
  )LUA"));
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:update(); CodexUnread.update(manager)"));
        EXPECT_FALSE(panes.is_displayed(pane));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:open('codex')"));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-empty"}));
        ASSERT_TRUE(pane->call("nextButton", {}));
        ASSERT_TRUE(pane->call("prevButton", {}));
        EXPECT_EQ((*text)->get_text(), String(""));
        auto pageNumber = pane->fetch_child<TextBoxWidget>("pageNum");
        ASSERT_TRUE(pageNumber) << pageNumber.error().what();
        EXPECT_EQ((*pageNumber)->get_text(), String("0 of 0"));
        ASSERT_TRUE(group->select(-1));
        EXPECT_FALSE((*list)->selected_widget());
        EXPECT_EQ((*text)->get_text(), String(""));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-one"}));
        ASSERT_TRUE(pane->call("nextButton", {}));
        ASSERT_TRUE(File::write_file(String(R"JSON({
    "id":"zzcodex-one","title":"Duplicate","species":"apex","icon":"codex/iconBook.png",
    "contentPages":["Reloaded only page"]
  })JSON"),
                                     firstPath));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->call("update", {}));
        // Known content is held by the native player domain, just like the old
        // reader, rather than replaced by a newer database generation on reload.
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        EXPECT_TRUE(domain->is_read("zzcodex-one"));
        // Compatibility API still returns title; the additive API returns identity.
        EXPECT_TRUE(domain->set_read("zzcodex-two", false));
        auto stable =
            controller->eval<Json>("return {player.getNewCodex(), player.getNewCodexId(), "
                                   "player.getCodex('missing') == nil}");
        ASSERT_TRUE(stable) << stable.error().what();
        EXPECT_EQ(*stable, (Json(JsonArray{"Duplicate", "zzcodex-two", true})));
        ASSERT_TRUE(File::remove(File::relative_to(overlay, "interface/zzcodex-two.codex")));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(controller->eval<LuaValue>("CodexUnread.update(manager)"));
        EXPECT_TRUE(domain->is_read("zzcodex-two"));
        EXPECT_EQ((*text)->get_text(), String("Other book"));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-one"}));
        ASSERT_TRUE(pane->call("nextButton"));
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        auto save = (*player)->disk_store();
        ASSERT_TRUE(save) << save.error().what();
        auto flags = save->get("codexes");
        ASSERT_TRUE(flags);
        auto withoutEmpty = flags->erase("zzcodex-empty");
        ASSERT_TRUE(withoutEmpty);
        auto firstSave = save->set("codexes", std::move(*withoutEmpty));
        ASSERT_TRUE(firstSave);
        auto loaded = (*player)->disk_load(*firstSave);
        ASSERT_TRUE(loaded) << loaded.error().what();
        ASSERT_TRUE(pane->call("update"));
        EXPECT_EQ((*text)->get_text(), String("Reloaded only page"));
        EXPECT_EQ((*pageNumber)->get_text(), String("1 of 1"));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-one"));

        // Same UUID, same initial revision, but the selected ID no longer exists.
        auto replacement = (*player)->codexes();
        auto withoutBook = flags->erase("zzcodex-one");
        ASSERT_TRUE(withoutBook);
        auto otherSave = save->set("codexes", std::move(*withoutBook));
        ASSERT_TRUE(otherSave);
        loaded = (*player)->disk_load(*otherSave);
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_NE(replacement->domain_id(), (*player)->codexes()->domain_id());
        EXPECT_EQ(replacement->revision(), (*player)->codexes()->revision());
        auto replacementLists = controller->eval<bool>(R"LUA(
      local function has(rows, id)
        for _, row in ipairs(rows) do
          if row.id == id then return true end
        end
        return false
      end
      local summaries, legacy = player.getCodexSummaries(), player.getCodexList()
      assert(has(codex_saved_summaries, "zzcodex-one") and has(codex_saved_legacy, "zzcodex-one"))
      assert(not has(summaries, "zzcodex-one") and not has(legacy, "zzcodex-one"))
      assert(has(summaries, "zzcodex-empty") and has(legacy, "zzcodex-empty"))
      return true
    )LUA");
        ASSERT_TRUE(replacementLists) << replacementLists.error().what();
        EXPECT_TRUE(*replacementLists);
        ASSERT_TRUE(pane->call("update"));
        EXPECT_EQ((*text)->get_text(), String(""));
        EXPECT_FALSE((*list)->selected_widget());
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

}  // namespace
