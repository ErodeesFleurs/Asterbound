#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.bi_map;
import star.configuration;
import star.game_test;
import star.input;
import star.input_event;
import star.input_lua_bindings;
import star.json;
import star.list;
import star.lua;
import star.map;
import star.root;
import star.root_base;
import star.string;
import star.string_view;
import star.vector;

using namespace Star;

namespace {

const GameTestRegistration
    INPUT_TICK_STATE("InputBindings", "KeySnapshotsAndMousePositionsBelongToOneLogicTick",
                     [](GameTest& fixture) {
                         auto created = Input::create(fixture.root());
                         ASSERT_TRUE(created) << created.error().what();
                         auto& input = **created;

                         input.handle_input(KeyDownEvent{Key::K, KeyMod::Caps});
                         input.handle_input(KeyUpEvent{Key::K}, true);
                         input.handle_input(KeyUpEvent{Key::K});
                         input.handle_input(KeyDownEvent{Key::K, KeyMod::LCtrl});
                         input.handle_input(KeyDownEvent{Key::K, KeyMod::LCtrl | KeyMod::Num});
                         EXPECT_EQ(input.key_down(Key::K, {}), 3u);
                         EXPECT_EQ(input.key_down(Key::K, KeyMod::NoMod), 1u);
                         EXPECT_EQ(input.key_down(Key::K, KeyMod::Caps), 1u);
                         EXPECT_EQ(input.key_down(Key::K, KeyMod::LCtrl), 2u);
                         EXPECT_EQ(input.key_down(Key::K, KeyMod::LCtrl | KeyMod::Num), 1u);
                         EXPECT_FALSE(input.key_down(Key::K, KeyMod::RCtrl));
                         EXPECT_FALSE(input.key_down(Key::K, KeyMod::LCtrl | KeyMod::Scroll));
                         EXPECT_EQ(input.key_up(Key::K), 1u);
                         EXPECT_TRUE(input.key_held(Key::K));

                         constexpr auto BUTTON = MouseButton::Right;
                         input.handle_input(MouseButtonDownEvent{BUTTON, Vec2F(1, 2)});
                         input.handle_input(MouseButtonUpEvent{BUTTON, Vec2F(3, 4)}, true);
                         input.handle_input(MouseButtonUpEvent{BUTTON, Vec2F(5, 6)});
                         input.handle_input(MouseButtonDownEvent{BUTTON, Vec2F(7, 8)});
                         EXPECT_EQ(input.mouse_down(BUTTON).size(), 2u);
                         EXPECT_EQ(input.mouse_up(BUTTON).size(), 1u);
                         EXPECT_EQ(input.input_events_this_frame().size(), 9u);
                         EXPECT_TRUE(input.input_events_this_frame()[1].second);
                         input.finish_tick();
                         EXPECT_TRUE(input.key_held(Key::K));
                         EXPECT_FALSE(input.key_down(Key::K, {}));
                         EXPECT_FALSE(input.key_up(Key::K));
                         EXPECT_TRUE(input.mouse_held(BUTTON));
                         EXPECT_TRUE(input.mouse_down(BUTTON).empty());
                         EXPECT_TRUE(input.mouse_up(BUTTON).empty());
                         EXPECT_TRUE(input.input_events_this_frame().empty());
                         input.handle_input(MouseButtonUpEvent{BUTTON, Vec2F(9, 10)});
                         input.handle_input(MouseButtonDownEvent{BUTTON, Vec2F(11, 12)});
                         ASSERT_EQ(input.mouse_up(BUTTON).size(), 1u);
                         EXPECT_EQ(input.mouse_up(BUTTON).front(), Vec2F(9, 10));
                         ASSERT_EQ(input.mouse_down(BUTTON).size(), 1u);
                         EXPECT_EQ(input.mouse_down(BUTTON).front(), Vec2F(11, 12));
                         EXPECT_EQ(input.mouse_position(), Vec2F(11, 12));

                         input.set_text_input_active(true);
                         input.handle_input(KeyDownEvent{Key::X, KeyMod::NoMod});
                         input.handle_input(KeyUpEvent{Key::K}, true);
                         EXPECT_FALSE(input.key_down(Key::X, {}));
                         EXPECT_FALSE(input.key_held(Key::K));
                         EXPECT_EQ(input.key_up(Key::K), 1u);
                     });

const GameTestRegistration INPUT_LUA_SNAPSHOTS(
    "InputBindings", "LuaDistinguishesOmittedModifiersAndRetainsMouseSnapshots",
    [](GameTest& fixture) {
        auto input = Input::create(fixture.root());
        auto engine = LuaEngine::create();
        ASSERT_TRUE(input && engine);
        auto callbacks = lua_bindings::make_input_callbacks(**input);
        auto script = (*engine)->create_context();
        ASSERT_TRUE(callbacks && script && script->set_callbacks("input", *callbacks));
        (*input)->handle_input(KeyDownEvent{Key::K, KeyMod::LCtrl});
        (*input)->handle_input(MouseButtonDownEvent{MouseButton::Right, Vec2F(1, 2)});
        auto first = script->eval<void>(R"LUA(
            assert(input.keyDown("K") == 1 and input.keyDown("K", {}) == nil)
            assert(input.keyDown("K", {"LCtrl"}) == 1 and input.key("K") and input.keyHeld("K"))
            assert(not pcall(input.keyDown, "K", {"invalid"}))
            assert(input.mouse("MouseRight") and input.mouseHeld("MouseRight"))
            down = input.mouseDown("MouseRight")
            assert(#down == 1 and input.mouseUp("MouseRight") == nil)
            assert(input.events()[2].data.mousePosition[2] == 2)
        )LUA");
        ASSERT_TRUE(first) << first.error().what();
        (*input)->finish_tick();
        (*input)->handle_input(MouseButtonUpEvent{MouseButton::Right, Vec2F(3, 4)});
        auto next = script->eval<void>(R"LUA(
            assert(input.mouseDown("MouseRight") == nil and down[1][1] == 1)
            assert(input.mouseUp("MouseRight")[1][2] == 4 and not input.mouse("MouseRight"))
            assert(input.keyDown("K") == nil and input.key("K"))
        )LUA");
        ASSERT_TRUE(next) << next.error().what();
    });

const GameTestRegistration INPUT_SOURCE_ATTRIBUTION(
    "InputBindings", "PressAttributionSurvivesRepeatsTiesAndOtherDevices", [](GameTest& fixture) {
        auto config = fixture.root().configuration();
        ASSERT_TRUE(config);
        auto previous = (*config)->get("modBindings");
        ASSERT_TRUE(previous);
        auto restore =
            make_scope_exit([&] { EXPECT_TRUE((*config)->set("modBindings", *previous)); });
        Json chord = JsonObject{{"type", "key"}, {"value", "A"}, {"mods", JsonArray{"LCtrl"}}};
        Json alternate = JsonObject{{"type", "key"}, {"value", "A"}, {"mods", JsonArray{"LShift"}}};
        Json mouse =
            JsonObject{{"type", "mouse"}, {"value", "MouseLeft"}, {"mods", JsonArray{"LCtrl"}}};
        Json pad = JsonObject{{"type", "controller"}, {"value", "X"}, {"controller", 3}};
        Json otherPad = JsonObject{{"type", "controller"}, {"value", "X"}, {"controller", 4}};
        Json plain = JsonObject{{"type", "key"}, {"value", "A"}};
        // Legacy mod-binding selection ignores lock state even for a named lock.
        Json otherKey = JsonObject{{"type", "key"}, {"value", "B"}, {"mods", JsonArray{"Caps"}}};
        ASSERT_TRUE(
            (*config)->set("modBindings",
                           JsonObject{{"opensb",
                                       JsonObject{{"editingCopyItemJson",
                                                   JsonArray{chord, chord, alternate, mouse, pad}},
                                                  {"zoomIn", JsonArray{chord, otherPad}},
                                                  {"zoomOut", JsonArray{plain, otherKey}}}}}));
        auto created = Input::create(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& input = **created;
        String const category = "asterbound";
        String const action = "editingCopyItemJson";
        input.handle_input(KeyDownEvent{Key::B, KeyMod::NoMod});
        input.handle_input(KeyDownEvent{Key::A, KeyMod::LCtrl | KeyMod::LShift});
        input.handle_input(KeyDownEvent{Key::A, KeyMod::NoMod});
        EXPECT_EQ(input.bind_down(category, action), 2u);
        EXPECT_EQ(input.bind_down(category, "zoomIn"), 2u);
        EXPECT_EQ(input.bind_down(category, "zoomOut"), 1u);
        EXPECT_EQ(input.get_tag("clipboard"), 1u);
        input.handle_input(ControllerButtonDownEvent{3, ControllerButton::X});
        input.handle_input(KeyUpEvent{Key::A}, true);
        input.handle_input(KeyUpEvent{Key::A});
        EXPECT_TRUE(input.bind_held(category, action));
        EXPECT_EQ(input.bind_up(category, action), 1u);
        EXPECT_FALSE(input.bind_held(category, "zoomIn"));
        EXPECT_TRUE(input.bind_held(category, "zoomOut"));
        EXPECT_FALSE(input.bind_up(category, "zoomOut"));

        input.finish_tick();
        input.handle_input(ControllerButtonDownEvent{4, ControllerButton::X});
        input.handle_input(ControllerButtonUpEvent{4, ControllerButton::X}, true);
        input.handle_input(ControllerButtonUpEvent{4, ControllerButton::X});
        EXPECT_TRUE(input.bind_held(category, action));
        EXPECT_FALSE(input.bind_up(category, action));
        EXPECT_EQ(input.bind_up(category, "zoomIn"), 1u);
        input.handle_input(ControllerButtonUpEvent{3, ControllerButton::X});
        EXPECT_FALSE(input.bind_held(category, action));
        EXPECT_EQ(input.bind_up(category, action), 1u);
        EXPECT_TRUE(input.clipboard_allowed());
        input.finish_tick();
        EXPECT_FALSE(input.clipboard_allowed());

        input.handle_input(KeyDownEvent{Key::LCtrl, KeyMod::LCtrl}, true);
        input.handle_input(MouseButtonDownEvent{MouseButton::Left, {}});
        EXPECT_TRUE(input.clipboard_allowed());
        ASSERT_TRUE(input.set_binds(category, action, JsonArray{mouse}));
        EXPECT_FALSE(input.clipboard_allowed());
        EXPECT_FALSE(input.mouse_held(MouseButton::Left));
        EXPECT_EQ(input.input_events_this_frame().size(), 2u);
        input.handle_input(MouseButtonDownEvent{MouseButton::Left, {}});
        EXPECT_TRUE(input.bind_held(category, action));
        input.clear_input_state();
        EXPECT_FALSE(input.clipboard_allowed());
        {
            auto unlock = input.unlock_clipboard();
            input.clear_input_state();
            EXPECT_TRUE(input.clipboard_allowed());
        }
        EXPECT_FALSE(input.clipboard_allowed());
        EXPECT_TRUE(input.input_events_this_frame().empty());
        input.handle_input(MouseButtonDownEvent{MouseButton::Left, {}});
        EXPECT_FALSE(input.bind_down(category, action));
    });

}  // namespace
