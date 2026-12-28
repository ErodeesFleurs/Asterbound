import std;
import star.main_interface_types;
import star.test_universe;
import star.universe_client;
import star.warping;
import star.format;
import star.game_test;
import star.input_event;
import star.input;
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
import star.uuid;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.list_widget;
import star.root_lua_bindings;
import star.player;
import star.cinematic;
import star.logging;
import star.canvas_widget;
import star.camera_lua_bindings;
import star.widget_lua_bindings;
import star.world_camera;
import star.voice;
import star.renderer;
import star.mixer;
import star.widget_parsing;
#if defined(__linux__)
import star.world_client;
import star.interaction_types;
import star.world_painter;
import star.application;
import star.application_controller;
import star.player_storage;
import star.gui_types;
#endif
import star.frontend_test;
#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

#if defined(__linux__)
void exercise_chat_history(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface")));
    ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface/chat")));
    ASSERT_TRUE(File::write_file(String(R"({"config":{"chatHistoryLimit":3}})"),
                                 File::relative_to(overlay, "interface/chat/chat.config.patch")));
    // Observe only commands that the real log Canvas accepted; measurement and
    // drawing use its actual methods and the application's render-initialized fonts.
    ASSERT_TRUE(File::write_file(String(R"LUA(
    local initialize = init
    function init()
      local bind = widget.bindCanvas
      widget.bindCanvas = function(name)
        local surface = bind(name)
        if name ~= "log" then return surface end
        return setmetatable({}, {__index = function(_, method)
          return function(_, ...)
            local result = surface[method](surface, ...)
            if method == "clear" then drawn = {}
            elseif method == "drawText" then
              local text, placement = ...
              drawn[#drawn + 1] = {text = text:match("(%d+)$"), y = placement.position[2]}
            end
            return result
          end
        end})
      end
      initialize()
      widget.bindCanvas = bind
    end
    function message(n) return {context = {mode = "Broadcast"}, text = tostring(n)} end
    function assert_log(expected)
      assert(#storage.messages == #expected)
      for i, value in ipairs(expected) do assert(storage.messages[i].text == tostring(value)) end
    end
    function assert_drawn(expected)
      render()
      assert(#drawn == #expected)
      for i, value in ipairs(expected) do
        assert(drawn[i].text == tostring(value))
        assert(i == 1 or drawn[i-1].y < drawn[i].y)
      end
    end
  )LUA"),
                                 File::relative_to(overlay, "observe-chat.lua")));
    auto owned =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "chat.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto assets = root.assets();
    ASSERT_TRUE(assets);
    auto config = (*assets)->json("/interface/asterbound/chat/chat.config");
    ASSERT_TRUE(config);
    auto scripts = config->get<JsonArray>("scripts");
    ASSERT_TRUE(scripts);
    scripts->push_back("/observe-chat.lua");
    auto augmented = config->set("scripts", std::move(*scripts));
    ASSERT_TRUE(augmented);
    auto pane = ScriptTestPane::create(**context, *augmented);
    ASSERT_TRUE(pane) << pane.error().what();
    auto luaRoot = LuaRoot::create(root);
    ASSERT_TRUE(luaRoot);
    ASSERT_TRUE((*pane)->set_lua_root(*luaRoot));
    auto rootBindings = lua_bindings::make_root_callbacks(root);
    ASSERT_TRUE(rootBindings);
    ASSERT_TRUE((*pane)->add_callbacks("root", std::move(*rootBindings)));
    auto metadata = PlayerStorage::create(root, File::relative_to(*directory, "player"));
    ASSERT_TRUE(metadata) << metadata.error().what();
    ASSERT_TRUE((*metadata)->set_metadata("chatHistory", JsonArray{"previous", "earlier"}));
    LuaCallbacks client;
    ASSERT_TRUE(client.register_callback(
        "storage", [storage = *metadata](String key) -> std::expected<LuaCallbacks, StarException> {
            LuaCallbacks scope;
            if (auto get = scope.register_callback("get",
                                                   [storage, key](Json) {
                                                       return storage->get_metadata(key);
                                                   });
                !get)
                return std::unexpected(std::move(get.error()));
            if (auto set =
                    scope.register_callback("set",
                                            [storage, key](Json value) {
                                                return storage->set_metadata(key, std::move(value));
                                            });
                !set)
                return std::unexpected(std::move(set.error()));
            return scope;
        }));
    ASSERT_TRUE((*pane)->add_callbacks("client", std::move(client)));
    PaneManager panes(**context);
    ASSERT_TRUE(panes.display_pane(PaneLayer::Hud, *pane, {}));
    auto check = [&](String const& code) {
        auto result = (*pane)->evaluate(code);
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_TRUE(*result);
        EXPECT_EQ(**result, Json(true));
    };
    check(R"LUA(
    setCurrentChat("draft", true)
    incrementIndex()
    assert(currentChat() == "previous")
    -- Persist the exact message order of the old unversioned pane before restart.
    storage.messageOrderVersion = nil
    storage.messages = {message(3), message(2), message(1)}
    return true
  )LUA");
    ASSERT_TRUE((*pane)->stop_scripts());
    ASSERT_TRUE((*pane)->resume_scripts());
    check(R"LUA(
    assert_log({1, 2, 3})
    assert_drawn({3, 2, 1})
    assert(currentChat() == "previous")
    decrementIndex()
    assert(currentChat() == "draft")
    update(10000)
    assert(visible() == 0)
    receiveMessages({messages = {message(4), message(5)}, showPane = false})
    assert_log({3, 4, 5})
    assert(visible() == 0)
    assert_drawn({})
    addMessages({message(6)})
    assert(visible() == 1)
    assert_log({4, 5, 6})
    assert_drawn({6, 5, 4})
    scrollUp()
    assert(storage.scroll > 0)
    clear(2)
    assert(storage.scroll == 0)
    assert_log({4})
    assert_drawn({4})
    addMessages({message(7), message(8), message(9), message(10), message(11)})
    assert_log({9, 10, 11})
    addHistory("sent")
    return true
  )LUA");
    ASSERT_TRUE((*pane)->stop_scripts());
    ASSERT_TRUE((*pane)->resume_scripts());
    check(R"LUA(
    assert_log({9, 10, 11})
    assert_drawn({11, 10, 9})
    clear(0)
    assert_log({9, 10, 11})
    clear()
    assert_log({})
    assert_drawn({})
    assert(currentChat() == "draft")
    return true
  )LUA");
    check(R"LUA(
    addMessages({message(12)})
    startChat()
    setCurrentChat("A中文", true)
    assert_drawn({12})
    update(0.6)
    assert_drawn({12})
    assert(widget.getTextEditorState("input").cursor == 3)
    assert(onPointer({type = "buttonDown", button = 0, position = {44, 14}}))
    assert(onPointer({type = "move", position = {280, 14}}))
    assert(onPointer({type = "buttonUp", button = 0, position = {280, 14}}))
    local selection = widget.getTextEditorState("input")
    assert(selection.anchor == 0 and selection.cursor == 3)
    stopChat()
    assert(currentChat() == "")
    return true
  )LUA");
    auto history = (*metadata)->get_metadata("chatHistory");
    EXPECT_EQ(history, (JsonArray{"sent", "previous", "earlier"}));
    ASSERT_TRUE(panes.dismiss_all_panes());
}

const GameTestRegistration CHAT_HISTORY_SURFACE(
    "LuaChat", "ChronologicalBatchesKeepNewestAtBottomAcrossReload",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_chat_history); });
#endif

struct ScriptPaneContext {
    std::shared_ptr<GuiContext> context;
    std::shared_ptr<LuaRoot> luaRoot;
    std::shared_ptr<ScriptTestPane> pane;
};

std::expected<ScriptPaneContext, StarException> script_pane_context(GameTest& fixture,
                                                                    bool interactive = true) {
    auto context = text_editor_context(fixture);
    if (!context)
        return std::unexpected(std::move(context.error()));
    auto luaRoot = LuaRoot::create(fixture.root());
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    auto pane = ScriptTestPane::create(**context, interactive);
    if (!pane)
        return std::unexpected(std::move(pane.error()));
    auto bound = (*pane)->set_lua_root(*luaRoot);
    if (!bound)
        return std::unexpected(std::move(bound.error()));
    return ScriptPaneContext{std::move(*context), std::move(*luaRoot), std::move(*pane)};
}

std::expected<std::shared_ptr<TextBoxWidget>, StarException>
pane_input_editor(ScriptPaneContext& setup, bool editorRendering = true) {
    auto editor = text_editor(*setup.context, "A中");
    if (!editor)
        return std::unexpected(std::move(editor.error()));
    if (!editorRendering)
        (*editor)->set_editor_rendering(false);
    if (auto added = setup.pane->add_child("editor", *editor); !added)
        return std::unexpected(std::move(added.error()));
    if (auto focused = (*editor)->focus(); !focused)
        return std::unexpected(std::move(focused.error()));
    auto installed = setup.pane->evaluate(R"LUA(
    storage.inputs = 0
    function onInput(event)
      storage.inputs = storage.inputs + 1
      return true
    end
  )LUA");
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    return std::move(*editor);
}

void expect_pane_input_unchanged(ScriptTestPane& pane, TextBoxWidget const& editor) {
    auto inputs = pane.evaluate("return storage.inputs");
    ASSERT_TRUE(inputs) << inputs.error().what();
    ASSERT_TRUE(*inputs);
    EXPECT_EQ(**inputs, Json(0));
    EXPECT_EQ(editor.get_text(), String("A中"));
}
template <typename Function>
void expect_isolated_pane_error(Function&& operation) {
    testing::TestPartResultArray errors;
    {
        testing::ScopedFakeTestPartResultReporter
            capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                    &errors);
        std::forward<Function>(operation)();
    }
    ASSERT_EQ(errors.size(), 1);
    EXPECT_EQ(errors.GetTestPartResult(0).type(), testing::TestPartResult::kNonFatalFailure);
}

const GameTestRegistration PANE_ERROR_ISOLATION(
    "ScriptPane", "ManagerIsolatesScriptFailuresAndCompletesLifecycle", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        // This renderer-free script/config pair also serves as a native PaneManager probe fixture.
        ASSERT_TRUE(File::write_file(String(R"LUA(
      local function hook(name)
        probe.reached(name)
        if probe.fail(name) then error("intentional pane hook failure") end
      end
      function init()
        probe.capture(function() return pane.isDisplayed() end)
        hook("init")
      end
      function displayed() hook("displayed") end
      function update() hook("update") end
      function dismissed() hook("dismissed") end
      function uninit() hook("uninit") end
    )LUA"),
                                     File::relative_to(overlay, "pane-recovery.lua")));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "pane-recovery.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        class ErrorSink final : public LogSink {
        public:
            ErrorSink() {
                set_level(LogLevel::Error);
            }
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                ADD_FAILURE() << message;
                return {};
            }
        };
        (*createdRoot)->logger().add_sink(std::make_shared<ErrorSink>());
        auto configuration = (*createdRoot)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(**createdRoot, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(**createdRoot);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        PaneManager manager(**context);
        auto healthy = ScriptTestPane::create(**context);
        ASSERT_TRUE(healthy) << healthy.error().what();
        ASSERT_TRUE((*healthy)->set_lua_root(*luaRoot));
        (*healthy)->set_anchor(PaneAnchor::BottomLeft);
        unsigned healthyUpdates = 0;
        LuaCallbacks healthyProbe;
        ASSERT_TRUE(healthyProbe.register_callback("updated", [&] { ++healthyUpdates; }));
        ASSERT_TRUE((*healthy)->add_callbacks("probe", std::move(healthyProbe)));
        auto created =
            ScriptTestPane::create(**context,
                                   JsonObject{{"gui", JsonObject{}},
                                              {"scripts", JsonArray{"/pane-recovery.lua"}}});
        ASSERT_TRUE(created) << created.error().what();
        auto pane = *created;
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        pane->set_anchor(PaneAnchor::BottomLeft);
        String failingHook;
        StringList reached;
        List<LuaFunction> retained;
        LuaCallbacks probe;
        ASSERT_TRUE(probe.register_callback("reached",
                                            [&](String const& hook) { reached.push_back(hook); }));
        ASSERT_TRUE(probe.register_callback("fail", [&](String const& hook) {
            return hook == failingHook;
        }));
        ASSERT_TRUE(probe.register_callback("capture", [&](LuaFunction callback) {
            retained.push_back(std::move(callback));
        }));
        ASSERT_TRUE(pane->add_callbacks("probe", std::move(probe)));
        unsigned dismissals = 0;
        auto display = [&] {
            return manager.display_pane(PaneLayer::Window, pane,
                                        [&](std::shared_ptr<Pane> const&)
                                            -> std::expected<void, StarException> {
                                            ++dismissals;
                                            return {};
                                        });
        };

        // The broken pane ticks before the healthy pane in the same real manager.
        ASSERT_TRUE(display());
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *healthy, {}));
        ASSERT_TRUE((*healthy)->evaluate("function update() probe.updated() end"));
        failingHook = "update";
        expect_isolated_pane_error([&] { EXPECT_TRUE(manager.update(0.01f)); });
        EXPECT_EQ(healthyUpdates, 1u);
        EXPECT_FALSE(pane->scripts_initialized());
        ASSERT_EQ(retained.size(), 1u);
        EXPECT_FALSE(retained.back().invoke<bool>());
        ASSERT_TRUE(manager.update(0.01f));
        EXPECT_EQ(healthyUpdates, 2u);
        ASSERT_TRUE(manager.dismiss_pane(pane));
        EXPECT_EQ(dismissals, 1u);

        for (std::string_view hook : {"init", "displayed", "dismissed", "uninit"}) {
            SCOPED_TRACE(hook);
            failingHook = hook;
            reached.clear();
            auto before = dismissals;
            if (failingHook == "init" || failingHook == "displayed")
                expect_isolated_pane_error([&] { EXPECT_TRUE(display()); });
            else
                ASSERT_TRUE(display());
            EXPECT_TRUE(manager.is_displayed(pane));
            ASSERT_FALSE(retained.empty());
            auto callback = retained.back();
            pane->dismiss();
            if (failingHook == "dismissed" || failingHook == "uninit")
                expect_isolated_pane_error([&] { EXPECT_TRUE(manager.update(0.01f)); });
            else
                ASSERT_TRUE(manager.update(0.01f));
            EXPECT_FALSE(manager.is_displayed(pane));
            EXPECT_FALSE(pane->scripts_initialized());
            EXPECT_FALSE(callback.invoke<bool>());
            EXPECT_EQ(dismissals, before + 1);
            EXPECT_NE(std::ranges::find(reached, String(hook)), reached.end());
            failingHook = {};
            ASSERT_TRUE(display());
            EXPECT_TRUE(pane->scripts_initialized());
            ASSERT_TRUE(pane->call("missing", {}));
            ASSERT_TRUE(manager.dismiss_pane(pane));
            EXPECT_FALSE(retained.back().invoke<bool>());
        }
        ASSERT_TRUE(manager.dismiss_all_panes());
    });

const GameTestRegistration PANE_ERROR_DEFAULTS(
    "ScriptPane", "HostDefaultsRecoverButInfrastructureErrorsPropagate", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        ASSERT_TRUE(pane.displayed());
        auto prepare = [&](String const& method) {
            EXPECT_TRUE(pane.resume_scripts());
            EXPECT_TRUE(pane.evaluate("function " + method +
                                      "() error('intentional pane call failure') end"));
        };
        prepare("invokeFailure");
        expect_isolated_pane_error([&] {
            auto result = pane.call("invokeFailure", {});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        EXPECT_FALSE(pane.scripts_initialized());
        prepare("cursorOverride");
        expect_isolated_pane_error([&] {
            auto result = pane.cursor_override({});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        prepare("createTooltip");
        expect_isolated_pane_error([&] {
            auto result = pane.create_tooltip({});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        prepare("onInput");
        expect_isolated_pane_error([&] {
            auto result = pane.send_event(TextInputEvent{"ignored"});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        EXPECT_FALSE(pane.scripts_initialized());
        ASSERT_TRUE(pane.resume_scripts());
        auto duplicate = pane.add_callbacks("pane", LuaCallbacks{});
        EXPECT_FALSE(duplicate);
        auto malformed =
            ScriptTestPane::create(*setup->context,
                                   JsonObject{
                                       {"gui",
                                        JsonObject{{"broken",
                                                    JsonObject{{"type", "missingWidgetType"}}}}}});
        EXPECT_FALSE(malformed);
        // Measuring a textured widget needs renderInit, but not a native window or its display scale.
        ASSERT_TRUE(pane.evaluate(R"LUA(
      function createTooltip()
        local image = "/interface/fuel/fuelgauge.png"
        return {meter = {type = "progress", background = image, progressSet = {inner = image}}}
      end
    )LUA"));
        auto tooltip = pane.create_tooltip({});
        ASSERT_FALSE(tooltip);
        EXPECT_TRUE(tooltip.error().is<GuiContextException>()) << tooltip.error().what();
        ASSERT_TRUE(pane.dismissed());

        auto manager = PaneManager::create(*setup->context);
        ASSERT_TRUE(manager);
        pane.set_anchor(PaneAnchor::BottomLeft);
        pane.set_size({32, 32});
        ASSERT_TRUE((*manager)->display_pane(PaneLayer::Window, setup->pane, {}));
        ASSERT_TRUE(pane.evaluate(R"LUA(
      storage.hovers = 0
      storage.ticks = 0
      function createTooltip()
        storage.hovers = storage.hovers + 1
        return {broken = {type = 'missingWidgetType'}}
      end
      function update() storage.ticks = storage.ticks + 1 end
    )LUA"));
        ASSERT_TRUE((*manager)->update(10.0f));
        auto counts = pane.evaluate("return {storage.hovers, storage.ticks}");
        ASSERT_TRUE(counts && *counts);
        EXPECT_EQ(**counts, (JsonArray{1, 1}));
        EXPECT_FALSE((*manager)->top_pane({PaneLayer::Tooltip}));
        EXPECT_TRUE((*manager)->is_displayed(setup->pane));
        EXPECT_TRUE(pane.scripts_initialized());
        ASSERT_TRUE((*manager)->dismiss_all_panes());
    });

const GameTestRegistration SCRIPT_STORAGE(
    "ScriptPane", "StorageSurvivesLifecycleReloadAndEngineReplacement", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        ASSERT_TRUE(pane.displayed());
        ASSERT_TRUE(pane.evaluate(
            "storage.count = 17; storage.events = jarray(); table.insert(storage.events, false)"));
        ASSERT_TRUE(pane.dismissed());
        ASSERT_TRUE(pane.displayed());
        auto saved = pane.evaluate("return {storage.count, #storage.events, storage.events[1]}");
        ASSERT_TRUE(saved) << saved.error().what();
        ASSERT_TRUE(*saved);
        EXPECT_EQ(**saved, (Json(JsonArray{17, 1, false})));

        ASSERT_TRUE(fixture.root().reload());
        auto reloaded = pane.evaluate("return {storage.count, #storage.events, storage.events[1]}");
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        ASSERT_TRUE(*reloaded);
        EXPECT_EQ(**reloaded, **saved);
        auto previousGeneration = setup->luaRoot->generation();
        ASSERT_TRUE(setup->luaRoot->restart());
        EXPECT_GT(setup->luaRoot->generation(), previousGeneration);
        auto restarted =
            pane.evaluate("return {storage.count, #storage.events, storage.events[1]}");
        ASSERT_TRUE(restarted) << restarted.error().what();
        ASSERT_TRUE(*restarted);
        EXPECT_EQ(**restarted, **saved);
        ASSERT_TRUE(pane.dismissed());
        auto stopped = pane.call("missing", {});
        ASSERT_TRUE(stopped) << stopped.error().what();
        EXPECT_FALSE(*stopped);
    });

const GameTestRegistration CANVAS_KEY_BUFFER(
    "CanvasWidget", "CapturedKeysKeepFirstEventsAcrossLimitChanges", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto surface = CanvasWidget::create(**context);
        ASSERT_TRUE(surface) << surface.error().what();
        auto& canvas = **surface;
        canvas.set_capture_keyboard_events(true);
        canvas.maximumEventBuffer = 2;
        auto press = [&](Key key) { return canvas.send_event(KeyDownEvent{key, KeyMod::NoMod}); };
        EXPECT_EQ(press(Key::A), true);
        EXPECT_EQ(press(Key::B), true);
        EXPECT_EQ(press(Key::C), true);
        auto keys = canvas.pull_key_events();
        ASSERT_EQ(keys.size(), 2u);
        EXPECT_EQ(keys[0].key, Key::A);
        EXPECT_TRUE(keys[0].keyDown);
        EXPECT_EQ(keys[1].key, Key::B);
        EXPECT_TRUE(keys[1].keyDown);

        EXPECT_EQ(canvas.send_event(KeyUpEvent{Key::B}), true);
        EXPECT_EQ(press(Key::C), true);
        canvas.maximumEventBuffer = 1;
        EXPECT_EQ(canvas.send_event(KeyUpEvent{Key::C}), true);
        keys = canvas.pull_key_events();
        ASSERT_EQ(keys.size(), 1u);
        EXPECT_EQ(keys[0].key, Key::B);
        EXPECT_FALSE(keys[0].keyDown);

        EXPECT_EQ(press(Key::A), true);
        canvas.maximumEventBuffer = 0;
        EXPECT_EQ(press(Key::B), true);
        EXPECT_TRUE(canvas.pull_key_events().empty());
        EXPECT_EQ(canvas.send_event(KeyUpEvent{Key::B}), true);
        EXPECT_TRUE(canvas.pull_key_events().empty());
    });

#if defined(__linux__)
void exercise_canvas_pointer_input(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2);
    Widget parent(gui);
    parent.set_position({7, 4});
    parent.set_size({8, 9});
    auto surface = CanvasWidget::create(gui);
    ASSERT_TRUE(surface) << surface.error().what();
    auto& canvas = **surface;
    canvas.set_position({3, 2});
    canvas.set_size({12, 10});
    canvas.set_capture_mouse_events(true);
    ASSERT_TRUE(parent.add_child("surface", *surface));
    ASSERT_TRUE(parent.render(parent.screen_bound_rect()));

    MouseButtonDownEvent down{MouseButton::Left, {25.9f, 17.8f}};
    MouseButtonUpEvent up{MouseButton::Left, {43.5f, 35.9f}};
    for (bool physical : {false, true}) {
        canvas.set_ignore_interface_scale(physical);
        // Raw pixels inside the bounds but interface coordinates outside; then parent-clipped.
        EXPECT_EQ(canvas.send_event(MouseButtonDownEvent{MouseButton::Right, {12, 8}}), false);
        EXPECT_EQ(canvas.send_event(MouseButtonDownEvent{MouseButton::Right, {36, 18}}), false);
        EXPECT_EQ(canvas.send_event(MouseMoveEvent{{}, down.mousePosition}), false);
        auto local = physical ? Vec2I(15, 11) : Vec2I(2, 2);
        EXPECT_EQ(canvas.mouse_position(), local);
        EXPECT_EQ(canvas.send_event(down), true);
        EXPECT_EQ(canvas.send_event(up), true);
        auto clicks = canvas.pull_click_events();
        ASSERT_EQ(clicks.size(), 2u);
        EXPECT_EQ(clicks[0].position, local);
        EXPECT_EQ(clicks[0].button, MouseButton::Left);
        EXPECT_TRUE(clicks[0].buttonDown);
        EXPECT_EQ(clicks[1].position, physical ? Vec2I(33, 29) : Vec2I(11, 11));
        EXPECT_FALSE(clicks[1].buttonDown);
    }

    canvas.maximumEventBuffer = 2;
    EXPECT_EQ(canvas.send_event(down), true);
    EXPECT_EQ(canvas.send_event(up), true);
    canvas.maximumEventBuffer = 1;
    EXPECT_EQ(canvas.send_event(down), true);
    EXPECT_EQ(canvas.send_event(up), true);
    auto clicks = canvas.pull_click_events();
    ASSERT_EQ(clicks.size(), 1u);
    EXPECT_TRUE(clicks[0].buttonDown);
    EXPECT_EQ(clicks[0].position, Vec2I(15, 11));
    canvas.maximumEventBuffer = 0;
    EXPECT_EQ(canvas.send_event(down), true);
    EXPECT_EQ(canvas.send_event(up), true);
    EXPECT_TRUE(canvas.pull_click_events().empty());
}

const GameTestRegistration CANVAS_POINTER_INPUT(
    "CanvasWidget", "InterfaceHitsAndCanvasLocalPointerEvents",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_canvas_pointer_input); });

using MainInterfaceScenario = void(MainInterface&, Application const&);

template <MainInterfaceScenario& scenario>
void exercise_main_interface(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    for (auto const& [name, value] : JsonObject{{"bindings", JsonObject{}},
                                                {"fullscreenResolution", JsonArray{800, 600}},
                                                {"fullscreen", false},
                                                {"borderless", false},
                                                {"speechBubbles", true},
                                                {"interactiveHighlight", true},
                                                {"monochromeLighting", false}})
        ASSERT_TRUE((*configuration)->set(name, value));

    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(input && voice && context);
    auto& gui = **context;
    gui.bind_input(**input);
    gui.bind_voice(**voice);
    ASSERT_TRUE(gui.render_init(application.renderer()));
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
    auto client = (*universe)->client();
    client->main_player()->log().set_intro_complete(true);
    auto id = client->main_player()->uuid();
    ASSERT_TRUE(id);
    ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*id)));
    auto painter = WorldPainter::create(root);
    auto cinema = Cinematic::create(gui);
    ASSERT_TRUE(painter && cinema);
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera);
    ASSERT_TRUE(client->set_lua_callbacks("camera", *camera));
    auto interface = MainInterface::create(gui, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();

    scenario(**interface, application);
}

void exercise_canvas_rebinding(MainInterface& interface, Application const& application) {
    auto& gui = interface.context();
    gui.set_interface_scale(2);
    auto surface = interface.fetch_canvas("scaleProbe");
    ASSERT_TRUE(surface) << surface.error().what();
    auto logical = gui.window_interface_size();
    ASSERT_TRUE(logical);
    EXPECT_EQ((*surface)->size(), Vec2I(*logical));
    // Both bindings must see the change before any update or render.
    auto physical = interface.fetch_canvas("scaleProbe", true);
    ASSERT_TRUE(physical) << physical.error().what();
    ASSERT_EQ(*surface, *physical);
    EXPECT_EQ((*surface)->size(), Vec2I(application.renderer()->screen_size()));
    ASSERT_TRUE(interface.fetch_canvas("scaleProbe", false));
    EXPECT_EQ((*physical)->size(), Vec2I(*logical));
    gui.set_interface_scale(2.5f);
    auto resized = gui.window_interface_size();
    ASSERT_TRUE(resized);
    ASSERT_TRUE(interface.fetch_canvas("scaleProbe", false));
    EXPECT_EQ((*surface)->size(), Vec2I(*resized));
}

const GameTestRegistration CANVAS_REBINDING(
    "CanvasWidget", "RebindingInterfaceCanvasUpdatesSizeImmediately", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_main_interface<exercise_canvas_rebinding>);
    });

void exercise_bad_interactions(MainInterface& ui, Application const&) {
    auto& manager = ui.pane_manager();
    auto open = [&](Json config) {
        return ui.handle_interact_action({InteractActionType::ScriptPane, 17, std::move(config)});
    };
    Json valid = JsonObject{{"gui", JsonObject{}}, {"size", JsonArray{24, 16}}};
    ASSERT_TRUE(open(valid));
    auto previous = manager.top_pane({PaneLayer::Window});
    ASSERT_TRUE(previous);
    for (auto const& config : JsonArray{
             JsonObject{{"baseConfig", 42}},
             JsonObject{{"gui", JsonObject{{"bad", JsonObject{{"type", "unknownWidget"}}}}}},
             JsonObject{{"gui", JsonObject{}}, {"paneLayer", "notALayer"}},
             JsonObject{{"gui", JsonObject{}}, {"openWithInventory", true},
                        {"closeWithInventory", JsonArray{}}}}) {
        auto rejected = open(config);
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_EQ(manager.top_pane({PaneLayer::Window}), previous);
        EXPECT_FALSE(previous->is_dismissed());
    }
    testing::TestPartResultArray diagnostics;
    for (auto type : {InteractActionType::OpenCraftingInterface,
                      InteractActionType::OpenNpcCraftingInterface,
                      InteractActionType::OpenMerchantInterface}) {
        auto rejected = [&] {
            testing::ScopedFakeTestPartResultReporter capture(
                testing::ScopedFakeTestPartResultReporter::INTERCEPT_ALL_THREADS, &diagnostics);
            return ui.handle_interact_action(
                {type, NULL_ENTITY_ID, JsonObject{{"config", "/missing/invalid-pane.config"}}});
        }();
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_EQ(manager.top_pane({PaneLayer::Window}), previous);
    }
    // The asset loader reports the first failed read and caches the failure.
    ASSERT_EQ(diagnostics.size(), 1);
    EXPECT_NE(std::string_view(diagnostics.GetTestPartResult(0).message())
                  .find("Error loading asset: /missing/invalid-pane.config"),
              std::string_view::npos);
    Json malformedOffer = JsonObject{{"item", JsonObject{}}};
    auto rejected = ui.handle_interact_action(
        {InteractActionType::OpenMerchantInterface, NULL_ENTITY_ID,
         JsonObject{{"items", JsonArray{malformedOffer}}}});
    ASSERT_TRUE(rejected) << rejected.error().what();
    EXPECT_EQ(manager.top_pane({PaneLayer::Window}), previous);
    ASSERT_TRUE(open(valid));
    EXPECT_TRUE(previous->is_dismissed());
    EXPECT_NE(manager.top_pane({PaneLayer::Window}), previous);
}

const GameTestRegistration BAD_INTERACTIONS(
    "MainInterface", "RejectedPaneConfigurationKeepsPreviousAndAcceptsNext",
    [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_main_interface<exercise_bad_interactions>);
    });

void exercise_pane_instances(MainInterface& ui, Application const&) {
    auto& panes = ui.pane_manager();
    String const id = "instanceProbe";
    Json config = JsonObject{{"gui", JsonObject{}},
                             {"size", JsonArray{24, 16}},
                             {"paneLayer", "ModalWindow"}};
    ASSERT_TRUE(ui.create_pane(id, config, "ModalWindow"));
    auto original = ui.find_registered_pane(id);
    ASSERT_TRUE(original && *original);
    auto replace = [&ui, id,
                    config](std::shared_ptr<Pane> const&) -> std::expected<void, StarException> {
        if (auto removed = ui.destroy_pane(id); !removed)
            return removed;
        if (auto created = ui.create_pane(id, config, "ModalWindow"); !created)
            return created;
        return ui.display_registered_pane(id);
    };
    ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *original, std::move(replace)));
    ASSERT_TRUE(ui.destroy_pane(id));
    auto replacement = ui.find_registered_pane(id);
    ASSERT_TRUE(replacement && *replacement && *replacement != *original);
    EXPECT_EQ(panes.top_pane({PaneLayer::ModalWindow}), *replacement);
    auto targets = ui.pane_input_targets();
    ASSERT_TRUE(targets);
    EXPECT_EQ(*targets, JsonArray{id});

    // A retained native handle must not claim the new instance's Lua actions.
    ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *original));
    targets = ui.pane_input_targets();
    ASSERT_TRUE(targets);
    EXPECT_TRUE(targets->empty());
    ASSERT_TRUE(panes.dismiss_pane(*original));
    ASSERT_TRUE(ui.destroy_pane(id));

    ASSERT_TRUE(
        ui.handle_interact_action({InteractActionType::ScriptPane, NULL_ENTITY_ID, config}));
    auto hidden = panes.top_pane({PaneLayer::ModalWindow});
    ASSERT_TRUE(hidden);
    Vec2I const position{9, 13};
    hidden->set_position(position);
    ASSERT_TRUE(hidden->hide());
    ASSERT_TRUE(ui.prepare_player_reload());
    EXPECT_FALSE(panes.is_displayed(hidden));
    ASSERT_TRUE(ui.finish_player_reload(true, false));
    auto revived = panes.top_pane({PaneLayer::ModalWindow});
    ASSERT_TRUE(revived && revived != hidden);
    EXPECT_FALSE(revived->visibility());
    EXPECT_FALSE(revived->is_dismissed());
    EXPECT_EQ(revived->relative_position(), position);
}

const GameTestRegistration PANE_INSTANCES(
    "MainInterface", "ReentrantReplacementAndHiddenScriptReload", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_main_interface<exercise_pane_instances>);
    });
#endif

const GameTestRegistration CANVAS_SESSION_LIFETIME(
    "ScriptPane", "CanvasCapabilitiesRetireWithoutChangingSurfaceOwnership", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& context = setup->context;
        auto& luaRoot = setup->luaRoot;
        auto pane = std::move(setup->pane);
        auto surface = CanvasWidget::create(*context);
        ASSERT_TRUE(surface) << surface.error().what();
        (*surface)->set_size({31, 17});
        std::weak_ptr<CanvasWidget> ownedSurface = *surface;
        ASSERT_TRUE(pane->add_child("surface", *surface));
        List<LuaFunction> retained;
        LuaCallbacks probe;
        ASSERT_TRUE(probe.register_callback("capture", [&](LuaFunction function) {
            retained.push_back(std::move(function));
        }));
        ASSERT_TRUE(pane->add_callbacks("probe", std::move(probe)));
        ASSERT_TRUE(pane->displayed());
        String capture = R"LUA(
    local canvas = widget.bindCanvas("surface")
    assert(canvas.setPosition == nil and canvas.dismiss == nil)
    probe.capture(function() canvas:clear(); return canvas:size() end)
  )LUA";
        ASSERT_TRUE(pane->evaluate(capture));
        ASSERT_EQ(retained.size(), 1u);
        auto initial = retained[0].invoke<Vec2I>();
        ASSERT_TRUE(initial) << initial.error().what();
        EXPECT_EQ(*initial, (Vec2I{31, 17}));
        ASSERT_TRUE(pane->dismissed());
        EXPECT_FALSE(retained[0].invoke<Vec2I>());
        ASSERT_TRUE(pane->displayed());
        ASSERT_TRUE(pane->evaluate(capture));
        ASSERT_EQ(retained.size(), 2u);
        EXPECT_TRUE(retained[1].invoke<Vec2I>());
        EXPECT_FALSE(retained[0].invoke<Vec2I>());

        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE(pane->evaluate(capture));
        ASSERT_EQ(retained.size(), 3u);
        EXPECT_FALSE(retained[1].invoke<Vec2I>());
        EXPECT_TRUE(retained[2].invoke<Vec2I>());
        auto removed = pane->remove_callbacks("widget");
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_TRUE(*removed);
        EXPECT_FALSE(retained[2].invoke<Vec2I>());
        auto callbacks = lua_bindings::make_widget_callbacks(*context, *pane);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(pane->add_callbacks("widget", std::move(*callbacks)));
        ASSERT_TRUE(pane->evaluate(capture));
        ASSERT_EQ(retained.size(), 4u);
        EXPECT_TRUE(retained[3].invoke<Vec2I>());

        // Lua still owns the surface after its native parent releases it.
        EXPECT_TRUE(pane->remove_child("surface"));
        surface->reset();
        EXPECT_FALSE(ownedSurface.expired());
        EXPECT_TRUE(retained[3].invoke<Vec2I>());
        pane.reset();
        EXPECT_FALSE(retained[3].invoke<Vec2I>());
        retained.clear();
        ASSERT_TRUE(luaRoot->collect_garbage());
        EXPECT_TRUE(ownedSurface.expired());
    });

const GameTestRegistration CANVAS_HOST_LIFETIME(
    "WidgetBorrow", "CanvasRejectsDestroyedOwnerAndRetiredInterfaceHost", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua) << lua.error().what();
        auto owner = std::make_shared<Widget>(**context);
        auto surface = CanvasWidget::create(**context);
        ASSERT_TRUE(surface) << surface.error().what();
        ASSERT_TRUE(owner->add_child("surface", *surface));
        auto callbacks = lua_bindings::make_widget_callbacks(**context, *owner);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(lua->set_callbacks("widget", *callbacks));
        auto retained = lua->eval<LuaFunction>("local canvas = widget.bindCanvas('surface'); "
                                               "return function() return canvas:size() end");
        ASSERT_TRUE(retained) << retained.error().what();
        EXPECT_TRUE(retained->invoke<Vec2I>());
        owner.reset();
        EXPECT_FALSE(retained->invoke<Vec2I>());

        std::stop_source host;
        auto interfaceCanvas =
            (*engine)->create_userdata(LuaCanvas{*surface, {}, host.get_token(), {}});
        ASSERT_TRUE(interfaceCanvas) << interfaceCanvas.error().what();
        ASSERT_TRUE(lua->set("surface", *interfaceCanvas));
        auto beforeStop = lua->eval<Json>("return surface:size()");
        ASSERT_TRUE(beforeStop) << beforeStop.error().what();
        auto recording = lua->eval<bool>(R"LUA(
            local pos = {position = {0, 0}}
            for _, size in ipairs({-1, 4294967296, {fontSize = 4294967296}}) do
                assert(not pcall(function() surface:drawText("x", pos, size) end))
                assert(not pcall(function() surface:measureText("x", pos, size) end))
            end
            for _, scale in ipairs({0, -1, 1/0, 0/0}) do
                assert(not pcall(function()
                    surface:drawTiledImage("/tile.png", {0, 0}, {0, 0, 8, 8}, scale)
                end), tostring(scale))
            end
            assert(not pcall(function()
                surface:drawTriangles({{{0, 0}, {1, 0}, {1, 1}, {0, 1}}})
            end))
            assert(not pcall(function()
                surface:drawTriangles({{{0,0},{1,0},{0,1}}, {{0,0},{1,0}}})
            end))
            surface:drawTriangles({{{0,0},{1,0},{0,1}}})
            surface:drawText("x", pos, 12)
            surface:drawText("x", pos, {fontSize = 12})
            surface:pushClipRect({0, 0, 8, 8})
            return true
        )LUA");
        ASSERT_TRUE(recording) << recording.error().what();
        ASSERT_TRUE(host.request_stop());
        EXPECT_FALSE(lua->eval<Json>("return surface:size()"));
        EXPECT_FALSE(lua->eval<bool>("surface:clear(); return true"));
        ASSERT_TRUE((*surface)->pop_clip_rect());
        EXPECT_FALSE((*surface)->pop_clip_rect());
    });

const GameTestRegistration WIDGET_MEMBER_LIFETIME(
    "ScriptPane", "RetiringMemberCallbacksReleasesLuaRootsAndLeavesOldRowsInert",
    [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& context = setup->context;
        auto& luaRoot = setup->luaRoot;
        auto pane = std::move(setup->pane);
        auto schema = Json::parse_json(R"JSON({
    "spacing":[0,0], "memberSize":[80,12],
    "listTemplate":{"edit":{"type":"textbox","position":[0,0],"maxWidth":-1}}
  })JSON");
        ASSERT_TRUE(schema) << schema.error().what();
        auto list = ListWidget::create(*context, *schema);
        ASSERT_TRUE(list) << list.error().what();
        ASSERT_TRUE(pane->add_child("list", *list));
        int calls = 0;
        std::weak_ptr<int> sentinel;
        LuaCallbacks probe;
        ASSERT_TRUE(probe.register_callback("sentinel",
                                            [&](LuaEngine& engine)
                                                -> std::expected<LuaUserData, StarException> {
                                                auto value = std::make_shared<int>(0);
                                                sentinel = value;
                                                return engine.create_userdata(std::move(value));
                                            }));
        ASSERT_TRUE(probe.register_callback("called", [&]() { ++calls; }));
        ASSERT_TRUE(probe.register_callback("retire", [&]() -> std::expected<void, StarException> {
            auto removed = pane->remove_callbacks("widget");
            if (!removed)
                return std::unexpected(std::move(removed.error()));
            return {};
        }));
        ASSERT_TRUE(pane->add_callbacks("probe", std::move(probe)));
        ASSERT_TRUE(pane->displayed());
        String registerMember = R"LUA(
    local sentinel = probe.sentinel()
    widget.registerMemberCallback("list", "edit", function()
      assert(sentinel ~= nil)
      probe.called()
    end)
  )LUA";
        ASSERT_TRUE(pane->evaluate(registerMember));
        auto row = (*list)->add_item();
        ASSERT_TRUE(row) << row.error().what();
        auto oldEditor = (*row)->fetch_child<TextBoxWidget>("edit");
        ASSERT_TRUE(oldEditor) << oldEditor.error().what();
        ASSERT_TRUE(*oldEditor);
        ASSERT_TRUE((*oldEditor)->set_text("active"));
        EXPECT_EQ(calls, 1);
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(luaRoot->collect_garbage());
        EXPECT_TRUE(sentinel.expired());
        ASSERT_TRUE((*oldEditor)->set_text("retired"));
        EXPECT_EQ(calls, 1);

        ASSERT_TRUE(pane->displayed());
        ASSERT_TRUE(pane->evaluate(registerMember));
        auto freshRow = (*list)->add_item();
        ASSERT_TRUE(freshRow) << freshRow.error().what();
        auto freshEditor = (*freshRow)->fetch_child<TextBoxWidget>("edit");
        ASSERT_TRUE(freshEditor) << freshEditor.error().what();
        ASSERT_TRUE(*freshEditor);
        ASSERT_TRUE((*freshEditor)->set_text("fresh"));
        EXPECT_EQ(calls, 2);
        ASSERT_TRUE((*oldEditor)->set_text("still retired"));
        EXPECT_EQ(calls, 2);
        ASSERT_TRUE(pane->evaluate(R"LUA(
    widget.registerMemberCallback("list", "edit", function()
      probe.called()
      probe.retire()
    end)
  )LUA"));
        auto retiringRow = (*list)->add_item();
        ASSERT_TRUE(retiringRow) << retiringRow.error().what();
        auto retiringEditor = (*retiringRow)->fetch_child<TextBoxWidget>("edit");
        ASSERT_TRUE(retiringEditor) << retiringEditor.error().what();
        ASSERT_TRUE(*retiringEditor);
        ASSERT_TRUE((*retiringEditor)->set_text("retire inside callback"));
        EXPECT_EQ(calls, 3);
        ASSERT_TRUE((*retiringEditor)->set_text("retired inside callback"));
        EXPECT_EQ(calls, 3);
        ASSERT_TRUE(luaRoot->collect_garbage());
        EXPECT_TRUE(sentinel.expired());
        ASSERT_TRUE(pane->dismissed());
    });

const GameTestRegistration MEMBER_CALLBACK_ERROR_ISOLATION(
    "ScriptPane", "MemberCallbackFailureRetiresIssuerNotTargetPane", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto target = ScriptTestPane::create(*setup->context);
        ASSERT_TRUE(target) << target.error().what();
        ASSERT_TRUE((*target)->set_lua_root(setup->luaRoot));
        auto schema = Json::parse_json(R"JSON({
      "spacing":[0,0], "memberSize":[80,12],
      "listTemplate":{"edit":{"type":"textbox","position":[0,0],"maxWidth":-1}}
    })JSON");
        ASSERT_TRUE(schema) << schema.error().what();
        auto list = ListWidget::create(*setup->context, *schema);
        ASSERT_TRUE(list) << list.error().what();
        ASSERT_TRUE((*target)->add_child("list", *list));
        LuaCallbacks probe;
        ASSERT_TRUE(
            probe.register_callback("target", [&] { return (*target)->make_pane_callbacks(); }));
        ASSERT_TRUE(setup->pane->add_callbacks("probe", std::move(probe)));
        ASSERT_TRUE((*target)->displayed());
        ASSERT_TRUE(setup->pane->displayed());
        ASSERT_TRUE(setup->pane->evaluate(R"LUA(
      local target = probe.target()
      target.toWidget().registerMemberCallback("list", "edit", function()
        error("intentional cross-pane member callback failure")
      end)
    )LUA"));
        auto row = (*list)->add_item();
        ASSERT_TRUE(row) << row.error().what();
        auto editor = (*row)->fetch_child<TextBoxWidget>("edit");
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE(*editor);
        expect_isolated_pane_error([&] { EXPECT_TRUE((*editor)->set_text("failure")); });
        EXPECT_FALSE(setup->pane->scripts_initialized());
        EXPECT_TRUE((*target)->scripts_initialized());
        ASSERT_TRUE((*editor)->set_text("retired"));
        setup->pane.reset();
        ASSERT_TRUE((*editor)->set_text("destroyed issuer"));
        ASSERT_TRUE((*target)->dismissed());
    });

const GameTestRegistration COMPONENT_CALLBACK_OWNERSHIP(
    "ScriptPane", "ComponentCallbacksReplaceInheritedTargetsWithoutRevivingRetiredOnes",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        std::stop_source previousLifetime;
        LuaCallbacks previous;
        ASSERT_TRUE(previous.register_callback("session",
                                               [lifetime = previousLifetime.get_token()]()
                                                   -> std::expected<String, StarException> {
                                                   if (lifetime.stop_requested())
                                                       return std::unexpected(StarException(
                                                           "Previous interface is detached"));
                                                   return String("previous");
                                               }));
        (*luaRoot)->add_callbacks("interface", previous);
        (*luaRoot)->add_callbacks("world", previous);
        (*luaRoot)->add_callbacks("inheritedOnly", previous);

        LuaBaseComponent first(fixture.root());
        ASSERT_TRUE(first.add_callbacks("interface", previous));
        ASSERT_TRUE(first.set_lua_root(*luaRoot));
        ASSERT_TRUE(first.init());
        auto firstSession = first.eval<String>("return interface.session()");
        ASSERT_TRUE(firstSession) << firstSession.error().what();
        ASSERT_TRUE(*firstSession);
        EXPECT_EQ(**firstSession, String("previous"));
        auto retainedSession = first.context()->get_path<LuaFunction>("interface.session");
        ASSERT_TRUE(retainedSession) << retainedSession.error().what();
        ASSERT_TRUE(first.uninit());
        ASSERT_TRUE(previousLifetime.request_stop());
        auto retired = retainedSession->invoke<String>();
        ASSERT_FALSE(retired);

        std::stop_source currentLifetime;
        LuaCallbacks current;
        ASSERT_TRUE(current.register_callback("session",
                                              [lifetime = currentLifetime.get_token()]()
                                                  -> std::expected<String, StarException> {
                                                  if (lifetime.stop_requested())
                                                      return std::unexpected(StarException(
                                                          "Current interface is detached"));
                                                  return String("current");
                                              }));
        LuaBaseComponent second(fixture.root());
        ASSERT_TRUE(second.add_callbacks("interface", current));
        ASSERT_TRUE(second.add_callbacks("world", LuaCallbacks{}));
        ASSERT_TRUE(second.set_lua_root(*luaRoot));
        ASSERT_TRUE(second.init());
        auto secondSession = second.eval<String>("return interface.session()");
        ASSERT_TRUE(secondSession) << secondSession.error().what();
        ASSERT_TRUE(*secondSession);
        EXPECT_EQ(**secondSession, String("current"));
        auto unavailableWorld =
            second.eval<bool>("return type(world) == 'table' and world.session == nil");
        ASSERT_TRUE(unavailableWorld) << unavailableWorld.error().what();
        EXPECT_TRUE(unavailableWorld->value_or(false));
        auto inherited = second.eval<bool>("return not pcall(inheritedOnly.session)");
        ASSERT_TRUE(inherited) << inherited.error().what();
        EXPECT_TRUE(inherited->value_or(false));
        ASSERT_TRUE(second.init());
        auto reinitialized = second.eval<String>("return interface.session()");
        ASSERT_TRUE(reinitialized) << reinitialized.error().what();
        ASSERT_TRUE(*reinitialized);
        EXPECT_EQ(**reinitialized, String("current"));
        ASSERT_TRUE(second.uninit());

        // Adding an explicit group to an already-running component has the same
        // precedence, without altering inherited tables in sibling contexts.
        LuaBaseComponent live(fixture.root());
        ASSERT_TRUE(live.set_lua_root(*luaRoot));
        ASSERT_TRUE(live.init());
        auto inheritedBeforeBinding = live.eval<bool>("return not pcall(interface.session)");
        ASSERT_TRUE(inheritedBeforeBinding) << inheritedBeforeBinding.error().what();
        EXPECT_TRUE(inheritedBeforeBinding->value_or(false));
        ASSERT_TRUE(live.add_callbacks("interface", current));
        auto liveSession = live.eval<String>("return interface.session()");
        ASSERT_TRUE(liveSession) << liveSession.error().what();
        ASSERT_TRUE(*liveSession);
        EXPECT_EQ(**liveSession, String("current"));
        ASSERT_TRUE(live.add_callbacks("world", LuaCallbacks{}));
        auto shadowedWorld =
            live.eval<bool>("return type(world) == 'table' and world.session == nil");
        ASSERT_TRUE(shadowedWorld) << shadowedWorld.error().what();
        EXPECT_TRUE(shadowedWorld->value_or(false));
        ASSERT_TRUE(live.uninit());

        auto rootContext = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(rootContext) << rootContext.error().what();
        auto stillRetired = rootContext->eval<bool>(
            "return not pcall(interface.session) and not pcall(world.session)");
        ASSERT_TRUE(stillRetired) << stillRetired.error().what();
        EXPECT_TRUE(*stillRetired);
        auto retainedStillRetired = retainedSession->invoke<String>();
        EXPECT_FALSE(retainedStillRetired);
    });

class ReentrantReloadScript : public LuaBaseComponent {
public:
    explicit ReentrantReloadScript(Root& root) : LuaBaseComponent(root) {}
protected:
    std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        auto defined = context()->eval<LuaValue>(R"LUA(
      function probe() return true end
      function init() host.reenter("init") end
      function uninit() host.reenter("uninit") end
      function dismissed() host.reenter("dismissed") end
    )LUA");
        if (!defined)
            return std::unexpected(std::move(defined.error()));
        return {};
    }
};

const GameTestRegistration SCRIPT_RELOAD_REENTRY(
    "ScriptPane", "ExplicitInitAndAutomaticReloadAllowHookReentry", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        ReentrantReloadScript script(fixture.root());
        ASSERT_TRUE(script.set_lua_root(*luaRoot));
        script.set_auto_reinit(true);
        int initialized = 0;
        int uninitialized = 0;
        int dismissed = 0;
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("reenter",
                                        [&](String const& hook)
                                            -> std::expected<void, StarException> {
                                            if (hook == "init")
                                                ++initialized;
                                            else if (hook == "uninit")
                                                ++uninitialized;
                                            else
                                                ++dismissed;
                                            auto result = script.invoke<bool>("probe");
                                            if (!result)
                                                return std::unexpected(std::move(result.error()));
                                            if (!result->value_or(false))
                                                return std::unexpected(StarException(
                                                    "Reentrant hook lost its script context"));
                                            return {};
                                        }));
        ASSERT_TRUE(script.add_callbacks("host", std::move(callbacks)));
        ASSERT_TRUE(script.init());
        EXPECT_EQ(initialized, 1);
        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE(script.init());
        EXPECT_EQ(initialized, 2);
        EXPECT_EQ(uninitialized, 1);
        ASSERT_TRUE(fixture.root().reload());
        auto reloaded = script.invoke<bool>("probe");
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        EXPECT_TRUE(reloaded->value_or(false));
        EXPECT_EQ(initialized, 3);
        EXPECT_EQ(uninitialized, 2);
        ASSERT_TRUE((*luaRoot)->restart());
        auto restarted = script.invoke<bool>("probe");
        ASSERT_TRUE(restarted) << restarted.error().what();
        EXPECT_TRUE(restarted->value_or(false));
        EXPECT_EQ(initialized, 4);
        EXPECT_EQ(uninitialized, 3);
        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE((*luaRoot)->restart());
        ASSERT_TRUE(script.uninit("dismissed"));
        EXPECT_EQ(initialized, 4);
        EXPECT_EQ(dismissed, 1);
        EXPECT_EQ(uninitialized, 4);
    });

class ShutdownFailureScript : public LuaBaseComponent {
public:
    explicit ShutdownFailureScript(Root& root) : LuaBaseComponent(root) {}
    unsigned shutdowns = 0;
protected:
    std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        auto defined = context()->eval<LuaValue>(R"LUA(
      function fail() error("shutdown reentry failure") end
      function dismissed() host.reenterFailure() end
      function uninit() host.uninitReached() end
    )LUA");
        if (!defined)
            return std::unexpected(std::move(defined.error()));
        return {};
    }
    std::expected<void, StarException> context_shutdown() override {
        ++shutdowns;
        return LuaBaseComponent::context_shutdown();
    }
};

const GameTestRegistration SCRIPT_SHUTDOWN_FAILURE(
    "ScriptPane", "ReentrantOwnerHookFailureShutsContextDownOnce", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        ShutdownFailureScript script(fixture.root());
        ASSERT_TRUE(script.set_lua_root(*luaRoot));
        unsigned uninitReached = 0;
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("reenterFailure",
                                                [&]() -> std::expected<void, StarException> {
                                                    auto result = script.invoke("fail");
                                                    if (!result)
                                                        return std::unexpected(
                                                            std::move(result.error()));
                                                    return {};
                                                }));
        ASSERT_TRUE(callbacks.register_callback("uninitReached", [&]() { ++uninitReached; }));
        ASSERT_TRUE(script.add_callbacks("host", std::move(callbacks)));
        ASSERT_TRUE(script.init());
        std::expected<void, StarException> stopped;
        testing::TestPartResultArray expectedErrors;
        {
            // The shared execution boundary logs the original reentrant failure once.
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                        &expectedErrors);
            stopped = script.uninit("dismissed");
        }
        ASSERT_EQ(expectedErrors.size(), 1);
        for (int i = 0; i < expectedErrors.size(); ++i) {
            auto const& result = expectedErrors.GetTestPartResult(i);
            EXPECT_EQ(result.type(), testing::TestPartResult::kNonFatalFailure);
            auto message = std::string_view(result.message());
            EXPECT_NE(message.find("shutdown reentry failure"), std::string_view::npos);
        }
        ASSERT_FALSE(stopped);
        EXPECT_TRUE(stopped.error().is<LuaException>());
        EXPECT_FALSE(script.initialized());
        EXPECT_EQ(script.shutdowns, 1u);
        EXPECT_EQ(uninitReached, 0u);
    });

const GameTestRegistration SCRIPT_HIDDEN_INPUT(
    "ScriptPane", "HiddenDisplayedPaneRejectsInputBeforeScriptHook", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        ASSERT_TRUE(pane.displayed());
        auto editor = pane_input_editor(*setup, false);
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE(pane.hide());
        EXPECT_TRUE(pane.is_displayed());
        for (InputEvent const& event :
             {InputEvent{MouseButtonDownEvent{MouseButton::Left, {1, 1}}},
              InputEvent{KeyDownEvent{Key::A, KeyMod::NoMod}}, InputEvent{TextInputEvent{"🙂"}}}) {
            auto consumed = pane.send_event(event);
            ASSERT_TRUE(consumed) << consumed.error().what();
            EXPECT_FALSE(*consumed);
        }
        ASSERT_NO_FATAL_FAILURE(expect_pane_input_unchanged(pane, **editor));
        ASSERT_TRUE(pane.dismissed());
    });

const GameTestRegistration SCRIPT_TRANSPARENT_INPUT(
    "ScriptPane", "NoninteractivePaneRejectsInputAndHitTests", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture, false);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        pane.set_anchor(PaneAnchor::BottomLeft);
        pane.set_size({100, 100});
        PaneManager manager(*setup->context);
        ASSERT_TRUE(manager.display_pane(PaneLayer::Background, setup->pane));
        EXPECT_TRUE(pane.is_displayed());
        EXPECT_FALSE(manager.get_pane_at({1, 1}));
        EXPECT_FALSE(manager.get_pane_at({PaneLayer::Background}, {1, 1}));
        auto editor = pane_input_editor(*setup);
        ASSERT_TRUE(editor) << editor.error().what();
        auto captured = manager.keyboard_captured_pane();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_FALSE(*captured);
        auto capturedWidget = manager.keyboard_captured_widget();
        ASSERT_TRUE(capturedWidget) << capturedWidget.error().what();
        EXPECT_FALSE(*capturedWidget);
        auto targets = manager.input_target_panes();
        ASSERT_TRUE(targets) << targets.error().what();
        EXPECT_TRUE(targets->empty());
        pane.set_drag_active(true, {1, 1});
        for (InputEvent const& event :
             {InputEvent{MouseButtonDownEvent{MouseButton::Left, {1, 1}}},
              InputEvent{MouseButtonUpEvent{MouseButton::Left, {1, 1}}},
              InputEvent{KeyDownEvent{Key::A, KeyMod::NoMod}}, InputEvent{TextInputEvent{"🙂"}}}) {
            auto directlyConsumed = pane.send_event(event);
            ASSERT_TRUE(directlyConsumed) << directlyConsumed.error().what();
            EXPECT_FALSE(*directlyConsumed);
            auto consumed = manager.send_input_event(event);
            ASSERT_TRUE(consumed) << consumed.error().what();
            EXPECT_FALSE(*consumed);
        }
        ASSERT_NO_FATAL_FAILURE(expect_pane_input_unchanged(pane, **editor));

        // A normal pane still participates in hit testing and real keyboard capture.
        auto back = Pane::create(*setup->context);
        ASSERT_TRUE(back) << back.error().what();
        (*back)->set_anchor(PaneAnchor::BottomLeft);
        (*back)->set_size({100, 100});
        auto backEditor = text_editor(*setup->context, "B");
        ASSERT_TRUE(backEditor) << backEditor.error().what();
        ASSERT_TRUE((*back)->add_child("editor", *backEditor));
        ASSERT_TRUE(manager.display_pane(PaneLayer::Hud, *back));
        ASSERT_TRUE((*backEditor)->focus());
        EXPECT_EQ(manager.get_pane_at({1, 1}), *back);
        captured = manager.keyboard_captured_pane();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_EQ(*captured, *back);
        auto committed = manager.send_input_event(TextInputEvent{"界"});
        ASSERT_TRUE(committed) << committed.error().what();
        EXPECT_TRUE(*committed);
        EXPECT_EQ((*backEditor)->get_text(), String("B界"));
        ASSERT_TRUE(manager.dismiss_all_panes());
    });

const GameTestRegistration SCRIPT_PASTE_GRANT(
    "ScriptPane", "NativePasteGrantsClipboardOnlyDuringFocusedTextInput", [](GameTest& fixture) {
        auto input = Input::create(fixture.root());
        ASSERT_TRUE(input) << input.error().what();
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        setup->context->bind_input(**input);
        auto& pane = *setup->pane;
        LuaCallbacks probe;
        ASSERT_TRUE(probe.register_callback("allowed", [&] { return (*input)->clipboard_allowed(); }));
        ASSERT_TRUE(pane.add_callbacks("probe", std::move(probe)));
        ASSERT_TRUE(pane.displayed());
        auto editor = pane_input_editor(*setup, false);
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE(pane.evaluate(R"LUA(
            function onInput(event)
              storage.allowed = probe.allowed()
              return true
            end
            onInput({type = "keyDown", key = "V", mods = 64})
            assert(not storage.allowed)
        )LUA"));
        auto check = [&](InputEvent const& event, bool allowed) {
            auto consumed = pane.send_event(event);
            ASSERT_TRUE(consumed) << consumed.error().what();
            ASSERT_TRUE(*consumed);
            EXPECT_FALSE((*input)->clipboard_allowed());
            auto observed = pane.evaluate("return storage.allowed");
            ASSERT_TRUE(observed && *observed);
            EXPECT_EQ(**observed, Json(allowed));
        };
        check(KeyDownEvent{Key::V, KeyMod::LCtrl}, true);
        check(KeyUpEvent{Key::V}, false);
        check(KeyDownEvent{Key::V, KeyMod::RCtrl | KeyMod::Num}, true);
        check(KeyDownEvent{Key::V, KeyMod::LCtrl | KeyMod::LAlt}, false);
        check(KeyDownEvent{Key::V, KeyMod::NoMod}, false);
        check(KeyDownEvent{Key::C, KeyMod::LCtrl}, false);
        ASSERT_TRUE((*editor)->blur());
        check(KeyDownEvent{Key::V, KeyMod::LCtrl}, false);
        ASSERT_TRUE(pane.dismissed());
    });

const GameTestRegistration SCRIPT_INPUT_EDITOR(
    "ScriptPane", "ConsumingInputPrecedesFocusedNativeEditor", [](GameTest& fixture) {
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        auto bindings = Json::parse_json(R"JSON({
    "ChatStop":[{"type":"key","value":"Backspace","mods":[]}],
    "GuiClose":[{"type":"key","value":"Esc","mods":[]}]
  })JSON");
        ASSERT_TRUE(bindings) << bindings.error().what();
        ASSERT_TRUE((*configuration)->set("bindings", *bindings));
        auto context = GuiContext::create(fixture.root(), {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        auto& pane = **created;
        ASSERT_TRUE(pane.set_lua_root(*luaRoot));
        ASSERT_TRUE(pane.displayed());
        ASSERT_TRUE(pane.evaluate(R"LUA(
    function onInput(event)
      storage.event = event
      return event.actions[1] == "ChatStop"
    end
    function read() return storage.event end
  )LUA"));
        auto editor = text_editor(**context, "A中");
        ASSERT_TRUE(editor) << editor.error().what();
        (*editor)->set_editor_rendering(false);
        ASSERT_TRUE(pane.add_child("editor", *editor));
        ASSERT_TRUE((*editor)->focus());
        auto consumed = pane.send_event(KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        ASSERT_TRUE(consumed) << consumed.error().what();
        EXPECT_TRUE(*consumed);
        EXPECT_EQ((*editor)->get_text(), String("A中"));
        auto action = pane.call("read", {});
        ASSERT_TRUE(action) << action.error().what();
        ASSERT_TRUE(*action);
        auto actions = (**action).get<JsonArray>("actions");
        ASSERT_TRUE(actions) << actions.error().what();
        EXPECT_EQ(*actions, (JsonArray{"ChatStop"}));
        auto release = pane.input_json(KeyUpEvent{Key::Backspace});
        ASSERT_TRUE(release) << release.error().what();
        auto releaseActions = release->get<JsonArray>("actions");
        ASSERT_TRUE(releaseActions) << releaseActions.error().what();
        EXPECT_TRUE(releaseActions->empty());
        auto committed = pane.send_event(TextInputEvent{"🙂"});
        ASSERT_TRUE(committed) << committed.error().what();
        EXPECT_TRUE(*committed);
        EXPECT_EQ((*editor)->get_text(), String("A中🙂"));
        auto forwarded = pane.forward_event(KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        ASSERT_TRUE(forwarded) << forwarded.error().what();
        EXPECT_TRUE(*forwarded);
        EXPECT_EQ((*editor)->get_text(), String("A中"));
        ASSERT_TRUE(pane.evaluate("onInput = nil"));
        EXPECT_FALSE(pane.is_dismissed());
        auto closed = pane.send_event(KeyDownEvent{Key::Escape, KeyMod::NoMod});
        ASSERT_TRUE(closed) << closed.error().what();
        EXPECT_TRUE(*closed);
        EXPECT_TRUE(pane.is_dismissed());
        ASSERT_TRUE(pane.dismissed());
    });

const GameTestRegistration SCRIPT_RELOAD_DURING_EDITOR_CALLBACK(
    "ScriptPane", "ReloadDuringNativeTextChangeDefersRetirementUntilOuterScriptReturns",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        auto pane = std::move(*created);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        std::optional<LuaFunction> escapedGetText;
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("reload", [&]() { return fixture.root().reload(); }));
        ASSERT_TRUE(host.register_callback("retain", [&](LuaFunction function) {
            escapedGetText = std::move(function);
        }));
        ASSERT_TRUE(pane->add_callbacks("host", std::move(host)));
        auto editor =
            TextBoxWidget::create(**context, "before", "",
                                  [&pane](Widget&) -> std::expected<void, StarException> {
                                      // The same synchronous native callback boundary used by GuiReader's
                                      // scriptWidgetCallbacks: setText reenters the active pane's Lua component.
                                      auto changed = pane->call("inputChanged", {});
                                      if (!changed)
                                          return std::unexpected(std::move(changed.error()));
                                      return {};
                                  });
        ASSERT_TRUE(editor) << editor.error().what();
        (*editor)->set_max_width(-1);
        ASSERT_TRUE(pane->add_child("input", *editor));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        ASSERT_TRUE(pane->evaluate(R"LUA(
    storage.changes = 0
    function inputChanged()
      storage.changes = storage.changes + 1
      storage.nestedRead = widget.getText("input")
    end
    function submit()
      host.retain(widget.getText)
      host.reload()
      widget.setText("input", "after reload")
      storage.completed = widget.getText("input")
      return storage.completed
    end
  )LUA"));
        // Chat command submission reloads assets, then clears its real editor, whose
        // callback reenters Lua. The outer frame must finish using its valid lease.
        auto submitted = pane->call("submit", {});
        ASSERT_TRUE(submitted) << submitted.error().what();
        ASSERT_TRUE(*submitted);
        EXPECT_EQ(**submitted, Json("after reload"));
        ASSERT_TRUE(escapedGetText);
        EXPECT_EQ(escapedGetText->invoke<String>("input"), String("after reload"));
        // The next top-level entry consumes the pending reload. Checkpoint extraction
        // must see the completed outer operation, not an intermediate callback state.
        auto restored =
            pane->evaluate("return {storage.changes, storage.nestedRead, storage.completed}");
        ASSERT_TRUE(restored) << restored.error().what();
        ASSERT_TRUE(*restored);
        EXPECT_EQ(**restored, (Json(JsonArray{1, "after reload", "after reload"})));
        EXPECT_FALSE(escapedGetText->invoke<String>("input"));
        EXPECT_EQ((*editor)->get_text(), String("after reload"));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

}  // namespace
