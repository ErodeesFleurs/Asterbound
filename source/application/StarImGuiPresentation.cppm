module;
#include "imgui.h"

export module star.imgui_presentation;
import std;

export namespace Star {

// Names here are the Lua-facing overload names. Classification is folded into
// the binding, never a string lookup on a widget's hot path.
enum class ImGuiOperation : std::uint8_t {
    None,
    Begin,
    BeginChild,
    BeginCombo,
    BeginListBox,
    BeginMenuBar,
    BeginMainMenuBar,
    BeginMenu,
    BeginTooltip,
    BeginPopup,
    BeginTable,
    BeginTabBar,
    BeginTabItem,
    BeginDragDropSource,
    BeginDragDropTarget,
    Columns,
    BeginGroup,
    BeginDisabled,
    TreePush,
    PushID,
    PushStyleColor,
    PushStyleVar,
    PushItemFlag,
    PushItemWidth,
    PushTextWrapPos,
    PushClipRect,
    DrawPushClipRect,
    DrawPushTexture,
    End,
    EndChild,
    EndCombo,
    EndListBox,
    EndMenuBar,
    EndMainMenuBar,
    EndMenu,
    EndTooltip,
    EndPopup,
    EndTable,
    EndTabBar,
    EndTabItem,
    EndDragDropSource,
    EndDragDropTarget,
    EndGroup,
    EndDisabled,
    TreePop,
    PopID,
    PopStyleColor,
    PopStyleVar,
    PopItemFlag,
    PopItemWidth,
    PopTextWrapPos,
    PopClipRect,
    DrawPopClipRect,
    DrawPopTexture,
    PopFont,
    TreeNodeEx,
    Table,
    Column,
    TabItemButton,
    Path,
    LogFinish,
    Query
};

[[nodiscard]] constexpr ImGuiOperation imgui_operation(std::string_view name) {
    using enum ImGuiOperation;
    if (name.starts_with("DrawList_")) {
        name.remove_prefix(9);
        if (name == "PushClipRect" || name == "PushClipRectFullScreen")
            return DrawPushClipRect;
        if (name == "PopClipRect")
            return DrawPopClipRect;
        if (name == "PushTextureID")
            return DrawPushTexture;
        if (name == "PopTextureID")
            return DrawPopTexture;
        if (name.starts_with("Path") || name.starts_with("_Path"))
            return Path;
        return None;
    }
    name = name.substr(0, name.find('_'));
    if (name == "Begin")
        return Begin;
    if (name == "End")
        return End;
    if (name == "BeginChild")
        return BeginChild;
    if (name == "EndChild")
        return EndChild;
    if (name == "BeginCombo")
        return BeginCombo;
    if (name == "EndCombo")
        return EndCombo;
    if (name == "BeginListBox")
        return BeginListBox;
    if (name == "EndListBox")
        return EndListBox;
    if (name == "BeginMenuBar")
        return BeginMenuBar;
    if (name == "EndMenuBar")
        return EndMenuBar;
    if (name == "BeginMainMenuBar")
        return BeginMainMenuBar;
    if (name == "EndMainMenuBar")
        return EndMainMenuBar;
    if (name == "BeginMenu")
        return BeginMenu;
    if (name == "EndMenu")
        return EndMenu;
    if (name == "BeginTooltip" || name == "BeginItemTooltip")
        return BeginTooltip;
    if (name == "EndTooltip")
        return EndTooltip;
    if (name.starts_with("BeginPopup"))
        return BeginPopup;
    if (name == "EndPopup")
        return EndPopup;
    if (name == "BeginTable")
        return BeginTable;
    if (name == "EndTable")
        return EndTable;
    if (name.starts_with("Table"))
        return Table;
    if (name == "Columns")
        return Columns;
    if (name == "NextColumn" || name == "SetColumnWidth" || name == "SetColumnOffset")
        return Column;
    if (name == "BeginTabBar")
        return BeginTabBar;
    if (name == "EndTabBar")
        return EndTabBar;
    if (name == "BeginTabItem")
        return BeginTabItem;
    if (name == "EndTabItem")
        return EndTabItem;
    if (name == "TabItemButton")
        return TabItemButton;
    if (name == "BeginDragDropSource")
        return BeginDragDropSource;
    if (name == "EndDragDropSource")
        return EndDragDropSource;
    if (name == "BeginDragDropTarget")
        return BeginDragDropTarget;
    if (name == "EndDragDropTarget")
        return EndDragDropTarget;
    if (name == "BeginGroup")
        return BeginGroup;
    if (name == "EndGroup")
        return EndGroup;
    if (name == "BeginDisabled")
        return BeginDisabled;
    if (name == "EndDisabled")
        return EndDisabled;
    if (name == "TreePush" || name == "TreeNode")
        return TreePush;
    if (name == "TreeNodeEx")
        return TreeNodeEx;
    if (name == "TreePop")
        return TreePop;
    if (name == "PushID")
        return PushID;
    if (name == "PopID")
        return PopID;
    if (name == "PushStyleColor")
        return PushStyleColor;
    if (name == "PopStyleColor")
        return PopStyleColor;
    if (name.starts_with("PushStyleVar"))
        return PushStyleVar;
    if (name == "PopStyleVar")
        return PopStyleVar;
    if (name == "PushItemFlag")
        return PushItemFlag;
    if (name == "PopItemFlag")
        return PopItemFlag;
    if (name == "PushItemWidth")
        return PushItemWidth;
    if (name == "PopItemWidth")
        return PopItemWidth;
    if (name == "PushTextWrapPos")
        return PushTextWrapPos;
    if (name == "PopTextWrapPos")
        return PopTextWrapPos;
    if (name == "PushClipRect")
        return PushClipRect;
    if (name == "PopClipRect")
        return PopClipRect;
    if (name == "PopFont")
        return PopFont;
    if (name == "LogFinish")
        return LogFinish;
    if (name.starts_with("Get") || name.starts_with("Is") || name.starts_with("Calc") ||
        name.starts_with("ColorConvert"))
        return Query;
    return None;
}

struct ImGuiReservation {
    int indices = 0;
    int vertices = 0;
};

// Call before the native function (after argument conversion), then immediately
// after it returns, before any Lua result conversion can raise an error.
[[nodiscard]] char const* imgui_before(ImGuiOperation operation, int argument = 1);
void imgui_after(ImGuiOperation operation, bool opened = true, int argument = 1);
[[nodiscard]] ImGuiReservation& imgui_reservation();

class ImGuiScriptScope {
public:
    ImGuiScriptScope() noexcept;
    ~ImGuiScriptScope();
    ImGuiScriptScope(ImGuiScriptScope const&) = delete;
    ImGuiScriptScope& operator=(ImGuiScriptScope const&) = delete;
private:
    friend char const* imgui_before(ImGuiOperation, int);
    friend ImGuiReservation& imgui_reservation();
    std::optional<std::reference_wrapper<ImGuiScriptScope>> previous_;
    ImGuiReservation reservation_;
    bool entered_ = false;
};

class ImGuiPresentationScope {
public:
    ImGuiPresentationScope() noexcept;
    ~ImGuiPresentationScope();
    ImGuiPresentationScope(ImGuiPresentationScope const&) = delete;
    ImGuiPresentationScope& operator=(ImGuiPresentationScope const&) = delete;
private:
    std::optional<std::reference_wrapper<ImGuiContext>> previousContext_;
    std::optional<std::reference_wrapper<ImGuiScriptScope>> previousScript_;
    int previousFrame_;
};

}  // namespace Star
