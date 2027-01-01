module;
#include "imgui.h"
#include "imgui_internal.h"

module star.imgui_presentation;
import std;

namespace Star {
namespace {

using enum ImGuiOperation;
using Op = ImGuiOperation;

thread_local std::optional<std::reference_wrapper<ImGuiContext>> gContext;
thread_local std::optional<std::reference_wrapper<ImGuiScriptScope>> gScript;
thread_local int gFrame;

bool presenting() noexcept {
    if (!gContext)
        return false;
    auto& context = gContext->get();
    return ImGui::GetCurrentContext() == &context && context.WithinFrameScope &&
           context.FrameCount == gFrame && context.CurrentWindow;
}

// ImGui's own recovery is diagnostic (it asserts), and does not cover every
// stack. Record only the inverse operations owed by this particular script.
// Keep the scratch storage across callbacks, lazily on the first ImGui call.
struct Callback {
    std::size_t base;
    bool logging;
    std::optional<ImGuiNextWindowData> nextWindow;
    std::optional<ImGuiNextItemData> nextItem;
    ImVector<ImVec2> outerPath;
    bool buildingPath = false;
    std::size_t popAt = 0;

    Callback(std::size_t base, ImGuiContext& context) : base(base), logging(context.LogEnabled) {
        if (context.NextWindowData.HasFlags) {
            nextWindow = context.NextWindowData;
            context.NextWindowData.ClearFlags();
        }
        if (context.NextItemData.HasFlags || context.NextItemData.ItemFlagsSet) {
            nextItem = context.NextItemData;
            context.NextItemData.ClearFlags();
        }
        auto& path = context.CurrentWindow->DrawList->_Path;
        if (!path.empty())
            outerPath.swap(path);
    }

    void clear_path(ImGuiContext& context) {
        if (buildingPath) {
            context.CurrentWindow->DrawList->PathClear();
            buildingPath = false;
        }
    }

    void restore(ImGuiContext& context) {
        if (!logging && context.LogEnabled)
            ImGui::LogFinish();
        if (nextWindow)
            context.NextWindowData = *nextWindow;
        else
            context.NextWindowData.ClearFlags();
        if (nextItem)
            context.NextItemData = *nextItem;
        else
            context.NextItemData.ClearFlags();
        if (!outerPath.empty())
            outerPath.swap(context.CurrentWindow->DrawList->_Path);
    }
};

struct Scratch {
    std::vector<Callback> callbacks;
    std::vector<Op> pending;
};

Scratch& scratch() {
    static thread_local Scratch storage;
    return storage;
}

Op inverse(Op op) {
    switch (op) {
        case Begin:
            return End;
        case BeginChild:
            return EndChild;
        case BeginCombo:
            return EndCombo;
        case BeginListBox:
            return EndListBox;
        case BeginMenuBar:
            return EndMenuBar;
        case BeginMainMenuBar:
            return EndMainMenuBar;
        case BeginMenu:
            return EndMenu;
        case BeginTooltip:
            return EndTooltip;
        case BeginPopup:
            return EndPopup;
        case BeginTable:
            return EndTable;
        case BeginTabBar:
            return EndTabBar;
        case BeginTabItem:
            return EndTabItem;
        case BeginDragDropSource:
            return EndDragDropSource;
        case BeginDragDropTarget:
            return EndDragDropTarget;
        case BeginGroup:
            return EndGroup;
        case BeginDisabled:
            return EndDisabled;
        case TreeNodeEx:
        case TreePush:
            return TreePop;
        case PushID:
            return PopID;
        case PushStyleColor:
            return PopStyleColor;
        case PushStyleVar:
            return PopStyleVar;
        case PushItemFlag:
            return PopItemFlag;
        case PushItemWidth:
            return PopItemWidth;
        case PushTextWrapPos:
            return PopTextWrapPos;
        case PushClipRect:
            return PopClipRect;
        case DrawPushClipRect:
            return DrawPopClipRect;
        case DrawPushTexture:
            return DrawPopTexture;
        default:
            return None;
    }
}

void undo(Op op) {
    switch (op) {
        case End:
            return ImGui::End();
        case EndChild:
            return ImGui::EndChild();
        case EndCombo:
            return ImGui::EndCombo();
        case EndListBox:
            return ImGui::EndListBox();
        case EndMenuBar:
            return ImGui::EndMenuBar();
        case EndMainMenuBar:
            return ImGui::EndMainMenuBar();
        case EndMenu:
            return ImGui::EndMenu();
        case EndTooltip:
            return ImGui::EndTooltip();
        case EndPopup:
            return ImGui::EndPopup();
        case EndTable:
            return ImGui::EndTable();
        case EndTabBar:
            return ImGui::EndTabBar();
        case EndTabItem:
            return ImGui::EndTabItem();
        case EndDragDropSource:
            return ImGui::EndDragDropSource();
        case EndDragDropTarget:
            return ImGui::EndDragDropTarget();
        case EndGroup:
            return ImGui::EndGroup();
        case EndDisabled:
            return ImGui::EndDisabled();
        case TreePop:
            return ImGui::TreePop();
        case PopID:
            return ImGui::PopID();
        case PopStyleColor:
            return ImGui::PopStyleColor();
        case PopStyleVar:
            return ImGui::PopStyleVar();
        case PopItemFlag:
            return ImGui::PopItemFlag();
        case PopItemWidth:
            return ImGui::PopItemWidth();
        case PopTextWrapPos:
            return ImGui::PopTextWrapPos();
        case PopClipRect:
            return ImGui::PopClipRect();
        case DrawPopClipRect:
            return ImGui::GetWindowDrawList()->PopClipRect();
        case DrawPopTexture:
            return ImGui::GetWindowDrawList()->PopTexture();
        case Columns:
            return ImGui::Columns(1);
        default:
            std::unreachable();
    }
}

// Separate stacks can be popped independently. Window-local stacks cannot
// cross a Begin boundary; several API pairs also share a native stack.
constexpr bool barrier(Op pop, Op pending) noexcept {
    if (pop == PopStyleColor)
        return false;
    if (pop == PopStyleVar)
        return pending == EndDisabled;
    if ((pop >= End && pop <= EndDragDropTarget) ||
        (pending >= End && pending <= EndDragDropTarget) || pending == Columns)
        return true;
    switch (pop) {
        case PopID:
            return pending == TreePop;
        case TreePop:
            return pending == PopID;
        case PopItemFlag:
            return pending == EndDisabled;
        case EndDisabled:
            return pending == PopItemFlag || pending == PopStyleVar;
        case PopClipRect:
            return pending == DrawPopClipRect;
        case DrawPopClipRect:
            return pending == PopClipRect;
        default:
            return false;
    }
}

constexpr bool ends_window(Op op) noexcept {
    return op == End || op == EndChild || op == EndListBox || op == EndPopup || op == EndCombo ||
           op == EndTooltip || op == EndMenu;
}

}  // namespace

ImGuiPresentationScope::ImGuiPresentationScope() noexcept
    : previousContext_(std::exchange(gContext, std::nullopt)),
      previousScript_(std::exchange(gScript, std::nullopt)),
      previousFrame_(gFrame) {
    if (auto context = ImGui::GetCurrentContext(); context && context->WithinFrameScope) {
        gContext = std::ref(*context);
        gFrame = context->FrameCount;
    }
}

ImGuiPresentationScope::~ImGuiPresentationScope() {
    gContext = previousContext_;
    gScript = previousScript_;
    gFrame = previousFrame_;
}

ImGuiScriptScope::ImGuiScriptScope() noexcept : previous_(std::exchange(gScript, std::nullopt)) {
    if (presenting())
        gScript = std::ref(*this);
}

ImGuiScriptScope::~ImGuiScriptScope() {
    gScript = previous_;
    if (!entered_)
        return;
    auto& storage = scratch();
    auto& callback = storage.callbacks.back();
    auto& pending = storage.pending;
    if (presenting()) {
        auto& context = gContext->get();
        callback.clear_path(context);
        while (pending.size() > callback.base) {
            undo(pending.back());
            pending.pop_back();
        }
        callback.restore(context);
    } else {
        pending.resize(callback.base);
    }
    storage.callbacks.pop_back();
}

ImGuiReservation& imgui_reservation() {
    return gScript->get().reservation_;
}

char const* imgui_before(Op op, int argument) {
    if (!gScript || !presenting())
        return "imgui functions must be called from a render callback, not update";
    // Read-only callbacks cannot owe an End/Pop or consume a pending SetNext*.
    if (op == Query)
        return nullptr;
    auto& context = gContext->get();
    auto& storage = scratch();
    auto& script = gScript->get();
    if (!script.entered_) {
        storage.callbacks.emplace_back(storage.pending.size(), context);
        script.entered_ = true;
    }
    auto& callback = storage.callbacks.back();
    if (op != Path)
        callback.clear_path(context);
    if (op == None)
        return nullptr;

    auto pending = std::span(storage.pending).subspan(callback.base);
    auto top = pending.empty() ? None : pending.back();
    auto& window = *context.CurrentWindow;
    if (op >= End && op <= PopFont) {
        int count = op == PopStyleVar || op == PopStyleColor ? argument : 1;
        if (count < 0)
            return "imgui pop count cannot be negative";
        // End() itself closes legacy columns, including for child windows.
        if (ends_window(op) && top == Columns)
            pending = pending.first(pending.size() - 1);
        while (count && !pending.empty()) {
            auto last = pending.back();
            if (last == op)
                --count;
            else if (barrier(op, last))
                break;
            pending = pending.first(pending.size() - 1);
        }
        if (count)
            return "imgui stack underflow or mismatched End/Pop in render callback";
        callback.popAt = callback.base + pending.size();
    } else if (op == Columns || op == Column) {
        if (window.DC.CurrentColumns ? top != Columns : op == Column)
            return "imgui column operation outside the current columns scope";
    } else if (op == Table) {
        if (!context.CurrentTable || context.CurrentTable->InnerWindow != &window ||
            !std::ranges::contains(pending, EndTable))
            return "imgui table operation outside BeginTable";
    } else if (op == BeginTabItem || op == TabItemButton) {
        auto parent = std::ranges::find_if(pending | std::views::reverse, [](Op entry) {
            return entry == EndTabBar || entry == EndTabItem;
        });
        if (!context.CurrentTabBar || context.CurrentTabBar->Window != &window ||
            parent == pending.rend() || *parent != EndTabBar)
            return "imgui tab item outside BeginTabBar";
    } else if ((op == BeginMenuBar && window.DC.MenuBarAppending) ||
               (op == BeginMainMenuBar && std::ranges::contains(storage.pending, EndMainMenuBar)) ||
               ((op == BeginDragDropSource || op == BeginDragDropTarget) &&
                (context.DragDropWithinSource || context.DragDropWithinTarget))) {
        return "imgui scope is already active";
    } else if (op == LogFinish && callback.logging) {
        return "imgui cannot finish logging started outside this render callback";
    }

    // A failed allocation must never strand a native Begin/Push. Grow before
    // calling ImGui, not while recording the successful call in imgui_after.
    if ((op < End || op == TreeNodeEx) && storage.pending.size() == storage.pending.capacity())
        storage.pending.reserve(std::max<std::size_t>(8, storage.pending.size() * 2));
    return nullptr;
}

void imgui_after(Op op, bool opened, int argument) {
    auto& storage = scratch();
    auto& pending = storage.pending;
    auto& callback = storage.callbacks.back();
    if (op >= End && op <= PopFont) {
        if (ends_window(op) && pending.back() == Columns)
            pending.pop_back();
        // A counted pop may span unrelated style, ID or window operations.
        auto first = pending.begin() + static_cast<std::ptrdiff_t>(callback.popAt);
        pending.erase(std::remove(first, pending.end(), op), pending.end());
    } else if (op == Columns) {
        if (pending.size() > callback.base && pending.back() == Columns)
            pending.pop_back();
        if (argument > 1)
            pending.push_back(Columns);
    } else if (op == Path) {
        callback.buildingPath = true;
    } else if (opened || op == Begin || op == BeginChild) {
        if (op == TreeNodeEx && (argument & ImGuiTreeNodeFlags_NoTreePushOnOpen))
            return;
        if (auto close = inverse(op); close != None)
            pending.push_back(close);
    }
}

}  // namespace Star
