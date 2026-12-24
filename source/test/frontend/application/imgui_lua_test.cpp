#include "gtest/gtest.h"
#include "imgui_lua_bindings.hpp"

import std;
import star.lua;
import star.string;
import star.lua_converters;

using namespace Star;

TEST(LuaTest, ImGuiRejectsSimulationCallsWithoutAbortingOrPoisoningLua) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    ASSERT_TRUE((*engine)->install_bindings(installImguiBindings));
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ASSERT_TRUE(context->load("assert(type(imgui.Begin) == 'function')"));
    auto rejected = context->eval("imgui.Begin('simulation must not draw')");
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<LuaException>());
    ASSERT_TRUE(context->load("afterRejectedDrawing = 6 * 7"));
    EXPECT_EQ(context->get<int>("afterRejectedDrawing"), 42);
}
