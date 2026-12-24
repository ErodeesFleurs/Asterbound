#include "gtest/gtest.h"
#include "imgui.h"
#include "imgui_internal.h"

import star.imgui_bindings;
import star.imgui_presentation;

import std;
import star.lua;
import star.string;
import star.lua_converters;

using namespace Star;

TEST(LuaTest, ImGuiRejectsSimulationCallsWithoutAbortingOrPoisoningLua) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    ASSERT_TRUE((*engine)->install_bindings(install_imgui_bindings));
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ASSERT_TRUE(context->load("assert(type(imgui.Begin) == 'function')"));
    auto rejected = context->eval("imgui.Begin('simulation must not draw')");
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<LuaException>());
    ASSERT_TRUE(context->load("afterRejectedDrawing = 6 * 7"));
    EXPECT_EQ(context->get<int>("afterRejectedDrawing"), 42);
}

namespace {
class ImGuiLua : public testing::Test {
protected:
    void SetUp() override {
        previous_ = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(ImGui::CreateContext());
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = {800, 600};
        unsigned char* pixels;
        int width, height;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        io.Fonts->SetTexID(1);
        ImGui::NewFrame();
    }

    void TearDown() override {
        ImGui::EndFrame();
        ImGui::DestroyContext();
        ImGui::SetCurrentContext(previous_);
    }
private:
    ImGuiContext* previous_ = nullptr;
};
}  // namespace

TEST_F(ImGuiLua, PreservesOptionalOutputsLiteralTextAndDrawOrder) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    ASSERT_TRUE((*engine)->install_bindings(install_imgui_bindings));
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ImGuiPresentationScope presentation;
    ImGuiScriptScope script;
    auto result = context->load(R"lua(
        local ui = imgui
        assert(ui.constant.WindowFlags.NoTitleBar == 1)
        assert(not ui.Render and not ui.EndFrame and not ui.NewFrame)
        ui.SetNextWindowSize(400, 300)
        assert(select("#", ui.Begin("plain")) == 1)
        local changed, value = ui.Checkbox("option", true)
        assert(changed == false and value == true)
        local edited, lo, hi = ui.DragIntRange2("range", -4, 7, 1, -10, 10, "%d")
        assert(not edited and lo == -4 and hi == 7)
        assert(ui.CalcTextSize("prefix-tail", "-tail") == ui.CalcTextSize("prefix"))
        ui.Text("100% %n %s")
        ui.TextColored(1, 0, 1, 1, "%*d")
        ui.SliderFloat("scale", 0.25, 0, 1, "%.2f %%")
        ui.DrawList_PrimReserve(12, 8)
        ui.DrawList_PrimRect(1, 1, 3, 3, 0xffabcdef)
        ui.DrawList_PrimUnreserve(6, 4)
        ui.End()
        local visible, open = ui.Begin("with close button", true)
        assert(visible and open)
        ui.End()
        local _, closed = ui.Begin("explicit nil", nil)
        assert(closed == false)
        ui.End()
    )lua");
    ASSERT_TRUE(result) << result.error().what();
}

TEST_F(ImGuiLua, DrawListLinesStayCenteredOnPixels) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    ASSERT_TRUE((*engine)->install_bindings(install_imgui_bindings));
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ImGuiPresentationScope presentation;
    ImGuiScriptScope script;
    ASSERT_TRUE(context->load("imgui.Begin('pixel positions')"));
    auto const& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
    int first = vertices.Size;
    ASSERT_TRUE(context->load("imgui.DrawList_AddLine(100, 120, 150, 120, 0xffffffff)"));
    ASSERT_GT(vertices.Size, first);
    auto [top, bottom] = std::ranges::minmax_element(
        vertices.begin() + first, vertices.end(), {}, [](auto const& v) { return v.pos.y; });
    EXPECT_FLOAT_EQ((top->pos.y + bottom->pos.y) / 2, 120.5f);
    ASSERT_TRUE(context->load("imgui.End()"));
}

TEST_F(ImGuiLua, NestedCallbacksCannotConsumeOuterStacksOrStaleTextureIds) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    ASSERT_TRUE((*engine)->install_bindings(install_imgui_bindings));
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);

    // Publish the atlas through the same per-frame texture list the renderer reads.
    auto& atlas = *ImGui::GetIO().Fonts->TexRef._TexData;
    atlas.SetStatus(ImTextureStatus_OK);
    ImGui::Render();
    ImGui::NewFrame();
    ImGuiPresentationScope presentation;
    ImGuiScriptScope outer;
    auto opened = context->load(R"lua(
        imgui.Begin("outer")
        imgui.PushID("owned")
        imgui.PushStyleColor(imgui.constant.Col.TabSelected, 0xff0022ff)
        imgui.Image(1, 8, 8)
        imgui.DrawList_PushTexture(1)
        imgui.SetNextItemAllowOverlap()
    )lua");
    ASSERT_TRUE(opened) << opened.error().what();
    {
        ImGuiScriptScope nested;
        auto inner = context->load(R"lua(
            assert(imgui.GetWindowWidth() > 0)
            assert(not pcall(imgui.PopID))
            assert(not pcall(imgui.PopStyleColor))
            assert(not pcall(imgui.DrawList_PopTexture))
            assert(not pcall(imgui.End))
            imgui.Button("nested item")
        )lua");
        ASSERT_TRUE(inner) << inner.error().what();
        EXPECT_FALSE(ImGui::GetItemFlags() & ImGuiItemFlags_AllowOverlap);
        ASSERT_TRUE(context->load("imgui.Begin('inner'); imgui.PushID('unclosed')"));
    }
    ASSERT_TRUE(context->load("imgui.Button('outer item')"));
    EXPECT_TRUE(ImGui::GetItemFlags() & ImGuiItemFlags_AllowOverlap);
    atlas.SetTexID(2);
    auto closed = context->load(R"lua(
        imgui.DrawList_PopTexture()
        assert(not pcall(imgui.Image, 1, 8, 8))
        imgui.Image(2, 8, 8)
        imgui.PopStyleColor()
        imgui.PopID()
        imgui.End()
    )lua");
    ASSERT_TRUE(closed) << closed.error().what();
}

TEST_F(ImGuiLua, FailedCallbackCannotCorruptAnotherWindowOrFrame) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    ASSERT_TRUE((*engine)->install_bindings(install_imgui_bindings));
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    auto original = ImGui::GetStyle().Alpha;
    {
        ImGuiPresentationScope presentation;
        ASSERT_FALSE(context->load("imgui.Begin('outside callback')"));
        ImGuiScriptScope script;
        auto failed = context->load(R"lua(
            imgui.Begin("abandoned")
            imgui.PushStyleVar(imgui.constant.StyleVar.Alpha, 0.25)
            imgui.PushID("lost")
            imgui.DrawList_PushClipRect(1, 2, 4, 5)
            imgui.DrawList_PrimReserve(6, 4)
            error("failure during render")
        )lua");
        EXPECT_FALSE(failed);
        EXPECT_FLOAT_EQ(ImGui::GetStyle().Alpha, 0.25f);
    }
    EXPECT_FLOAT_EQ(ImGui::GetStyle().Alpha, original);
    for (int frame = 0; frame < 2; ++frame) {
        {
            ImGuiPresentationScope presentation;
            ImGuiScriptScope script;
            auto result = context->load(R"lua(
                local ui = imgui
                assert(not pcall(ui.End))
                ui.Begin("healthy")
                assert(not pcall(ui.PopID))
                assert(not pcall(ui.PopStyleColor, -1))
                assert(not pcall(ui.PushStyleVar, ui.constant.StyleVar.WindowPadding, 4))
                assert(not pcall(ui.EndChild))
                assert(not pcall(ui.Image, 999999, 10, 10))
                assert(not pcall(ui.DrawList_PrimRect, 1, 2, 3, 4, 0xffffffff))
                assert(not pcall(ui.DrawList__ClearFreeMemory))
                assert(not pcall(ui.BeginTable, "invalid", 0))
                assert(not pcall(ui.CalcTextSize, "hello", "world"))
                for _, fmt in ipairs({"%n", "%*d", "%d%d", "%lld", "%s", "%f"}) do
                    assert(not pcall(ui.SliderInt, "bad format", 1, 0, 2, fmt))
                end
                ui.Text("still drawing")
                ui.End()
            )lua");
            ASSERT_TRUE(result) << result.error().what();
        }
        ImGui::Render();
        EXPECT_TRUE(ImGui::GetDrawData()->Valid);
        ImGui::NewFrame();
    }
}
