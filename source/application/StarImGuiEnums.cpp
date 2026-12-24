#include "imgui.h"
#include "imgui_internal.h"
extern "C" {
#include "lua.h"
}

import std;

namespace Star::imgui {
bool valid_style_var(int index, unsigned components) {
    return ImGui::GetStyleVarInfo(index)->Count == components;
}

bool valid_column_count(int count) {
    return count > 0 && count <= IMGUI_TABLE_MAX_COLUMNS;
}

namespace {
struct Constant {
    char const* name;
    int value;
};

constexpr Constant WINDOW_FLAGS[] = {
    {"None", ImGuiWindowFlags_None},
    {"NoTitleBar", ImGuiWindowFlags_NoTitleBar},
    {"NoResize", ImGuiWindowFlags_NoResize},
    {"NoMove", ImGuiWindowFlags_NoMove},
    {"NoScrollbar", ImGuiWindowFlags_NoScrollbar},
    {"NoScrollWithMouse", ImGuiWindowFlags_NoScrollWithMouse},
    {"NoCollapse", ImGuiWindowFlags_NoCollapse},
    {"AlwaysAutoResize", ImGuiWindowFlags_AlwaysAutoResize},
    {"NoBackground", ImGuiWindowFlags_NoBackground},
    {"NoSavedSettings", ImGuiWindowFlags_NoSavedSettings},
    {"NoMouseInputs", ImGuiWindowFlags_NoMouseInputs},
    {"MenuBar", ImGuiWindowFlags_MenuBar},
    {"HorizontalScrollbar", ImGuiWindowFlags_HorizontalScrollbar},
    {"NoFocusOnAppearing", ImGuiWindowFlags_NoFocusOnAppearing},
    {"NoBringToFrontOnFocus", ImGuiWindowFlags_NoBringToFrontOnFocus},
    {"AlwaysVerticalScrollbar", ImGuiWindowFlags_AlwaysVerticalScrollbar},
    {"AlwaysHorizontalScrollbar", ImGuiWindowFlags_AlwaysHorizontalScrollbar},
    {"NoNavInputs", ImGuiWindowFlags_NoNavInputs},
    {"NoNavFocus", ImGuiWindowFlags_NoNavFocus},
    {"UnsavedDocument", ImGuiWindowFlags_UnsavedDocument},
    {"NoNav", ImGuiWindowFlags_NoNav},
    {"NoDecoration", ImGuiWindowFlags_NoDecoration},
    {"NoInputs", ImGuiWindowFlags_NoInputs},
    {"ChildWindow", ImGuiWindowFlags_ChildWindow},
    {"Tooltip", ImGuiWindowFlags_Tooltip},
    {"Popup", ImGuiWindowFlags_Popup},
    {"Modal", ImGuiWindowFlags_Modal},
    {"ChildMenu", ImGuiWindowFlags_ChildMenu},
};

constexpr Constant CHILD_FLAGS[] = {
    {"None", ImGuiChildFlags_None},
    {"Borders", ImGuiChildFlags_Borders},
    {"AlwaysUseWindowPadding", ImGuiChildFlags_AlwaysUseWindowPadding},
    {"ResizeX", ImGuiChildFlags_ResizeX},
    {"ResizeY", ImGuiChildFlags_ResizeY},
    {"AutoResizeX", ImGuiChildFlags_AutoResizeX},
    {"AutoResizeY", ImGuiChildFlags_AutoResizeY},
    {"AlwaysAutoResize", ImGuiChildFlags_AlwaysAutoResize},
    {"FrameStyle", ImGuiChildFlags_FrameStyle},
    {"NavFlattened", ImGuiChildFlags_NavFlattened},
};

constexpr Constant ITEM_FLAGS[] = {
    {"None", ImGuiItemFlags_None},
    {"NoTabStop", ImGuiItemFlags_NoTabStop},
    {"NoNav", ImGuiItemFlags_NoNav},
    {"NoNavDefaultFocus", ImGuiItemFlags_NoNavDefaultFocus},
    {"ButtonRepeat", ImGuiItemFlags_ButtonRepeat},
    {"AutoClosePopups", ImGuiItemFlags_AutoClosePopups},
    {"AllowDuplicateId", ImGuiItemFlags_AllowDuplicateId},
};

constexpr Constant INPUT_TEXT_FLAGS[] = {
    {"None", ImGuiInputTextFlags_None},
    {"CharsDecimal", ImGuiInputTextFlags_CharsDecimal},
    {"CharsHexadecimal", ImGuiInputTextFlags_CharsHexadecimal},
    {"CharsScientific", ImGuiInputTextFlags_CharsScientific},
    {"CharsUppercase", ImGuiInputTextFlags_CharsUppercase},
    {"CharsNoBlank", ImGuiInputTextFlags_CharsNoBlank},
    {"AllowTabInput", ImGuiInputTextFlags_AllowTabInput},
    {"EnterReturnsTrue", ImGuiInputTextFlags_EnterReturnsTrue},
    {"EscapeClearsAll", ImGuiInputTextFlags_EscapeClearsAll},
    {"CtrlEnterForNewLine", ImGuiInputTextFlags_CtrlEnterForNewLine},
    {"ReadOnly", ImGuiInputTextFlags_ReadOnly},
    {"Password", ImGuiInputTextFlags_Password},
    {"AlwaysOverwrite", ImGuiInputTextFlags_AlwaysOverwrite},
    {"AutoSelectAll", ImGuiInputTextFlags_AutoSelectAll},
    {"ParseEmptyRefVal", ImGuiInputTextFlags_ParseEmptyRefVal},
    {"DisplayEmptyRefVal", ImGuiInputTextFlags_DisplayEmptyRefVal},
    {"NoHorizontalScroll", ImGuiInputTextFlags_NoHorizontalScroll},
    {"NoUndoRedo", ImGuiInputTextFlags_NoUndoRedo},
    {"ElideLeft", ImGuiInputTextFlags_ElideLeft},
    {"CallbackCompletion", ImGuiInputTextFlags_CallbackCompletion},
    {"CallbackHistory", ImGuiInputTextFlags_CallbackHistory},
    {"CallbackAlways", ImGuiInputTextFlags_CallbackAlways},
    {"CallbackCharFilter", ImGuiInputTextFlags_CallbackCharFilter},
    {"CallbackResize", ImGuiInputTextFlags_CallbackResize},
    {"CallbackEdit", ImGuiInputTextFlags_CallbackEdit},
};

constexpr Constant TREE_NODE_FLAGS[] = {
    {"None", ImGuiTreeNodeFlags_None},
    {"Selected", ImGuiTreeNodeFlags_Selected},
    {"Framed", ImGuiTreeNodeFlags_Framed},
    {"AllowOverlap", ImGuiTreeNodeFlags_AllowOverlap},
    {"NoTreePushOnOpen", ImGuiTreeNodeFlags_NoTreePushOnOpen},
    {"NoAutoOpenOnLog", ImGuiTreeNodeFlags_NoAutoOpenOnLog},
    {"DefaultOpen", ImGuiTreeNodeFlags_DefaultOpen},
    {"OpenOnDoubleClick", ImGuiTreeNodeFlags_OpenOnDoubleClick},
    {"OpenOnArrow", ImGuiTreeNodeFlags_OpenOnArrow},
    {"Leaf", ImGuiTreeNodeFlags_Leaf},
    {"Bullet", ImGuiTreeNodeFlags_Bullet},
    {"FramePadding", ImGuiTreeNodeFlags_FramePadding},
    {"SpanAvailWidth", ImGuiTreeNodeFlags_SpanAvailWidth},
    {"SpanFullWidth", ImGuiTreeNodeFlags_SpanFullWidth},
    {"SpanLabelWidth", ImGuiTreeNodeFlags_SpanLabelWidth},
    {"SpanAllColumns", ImGuiTreeNodeFlags_SpanAllColumns},
    {"LabelSpanAllColumns", ImGuiTreeNodeFlags_LabelSpanAllColumns},
    {"NavLeftJumpsBackHere", ImGuiTreeNodeFlags_NavLeftJumpsBackHere},
    {"CollapsingHeader", ImGuiTreeNodeFlags_CollapsingHeader},
    {"SpanTextWidth", ImGuiTreeNodeFlags_SpanLabelWidth},
};

constexpr Constant POPUP_FLAGS[] = {
    {"None", ImGuiPopupFlags_None},
    {"MouseButtonLeft", ImGuiPopupFlags_MouseButtonLeft},
    {"MouseButtonRight", ImGuiPopupFlags_MouseButtonRight},
    {"MouseButtonMiddle", ImGuiPopupFlags_MouseButtonMiddle},
    {"NoReopen", ImGuiPopupFlags_NoReopen},
    {"NoOpenOverExistingPopup", ImGuiPopupFlags_NoOpenOverExistingPopup},
    {"NoOpenOverItems", ImGuiPopupFlags_NoOpenOverItems},
    {"AnyPopupId", ImGuiPopupFlags_AnyPopupId},
    {"AnyPopupLevel", ImGuiPopupFlags_AnyPopupLevel},
    {"AnyPopup", ImGuiPopupFlags_AnyPopup},
};

constexpr Constant SELECTABLE_FLAGS[] = {
    {"None", ImGuiSelectableFlags_None},
    {"NoAutoClosePopups", ImGuiSelectableFlags_NoAutoClosePopups},
    {"SpanAllColumns", ImGuiSelectableFlags_SpanAllColumns},
    {"AllowDoubleClick", ImGuiSelectableFlags_AllowDoubleClick},
    {"Disabled", ImGuiSelectableFlags_Disabled},
    {"AllowOverlap", ImGuiSelectableFlags_AllowOverlap},
    {"Highlight", ImGuiSelectableFlags_Highlight},
    {"DontClosePopups", ImGuiSelectableFlags_DontClosePopups},
};

constexpr Constant COMBO_FLAGS[] = {
    {"None", ImGuiComboFlags_None},
    {"PopupAlignLeft", ImGuiComboFlags_PopupAlignLeft},
    {"HeightSmall", ImGuiComboFlags_HeightSmall},
    {"HeightRegular", ImGuiComboFlags_HeightRegular},
    {"HeightLarge", ImGuiComboFlags_HeightLarge},
    {"HeightLargest", ImGuiComboFlags_HeightLargest},
    {"NoArrowButton", ImGuiComboFlags_NoArrowButton},
    {"NoPreview", ImGuiComboFlags_NoPreview},
    {"WidthFitPreview", ImGuiComboFlags_WidthFitPreview},
};

constexpr Constant TAB_BAR_FLAGS[] = {
    {"None", ImGuiTabBarFlags_None},
    {"Reorderable", ImGuiTabBarFlags_Reorderable},
    {"AutoSelectNewTabs", ImGuiTabBarFlags_AutoSelectNewTabs},
    {"TabListPopupButton", ImGuiTabBarFlags_TabListPopupButton},
    {"NoCloseWithMiddleMouseButton", ImGuiTabBarFlags_NoCloseWithMiddleMouseButton},
    {"NoTabListScrollingButtons", ImGuiTabBarFlags_NoTabListScrollingButtons},
    {"NoTooltip", ImGuiTabBarFlags_NoTooltip},
    {"DrawSelectedOverline", ImGuiTabBarFlags_DrawSelectedOverline},
    {"FittingPolicyResizeDown", ImGuiTabBarFlags_FittingPolicyResizeDown},
    {"FittingPolicyScroll", ImGuiTabBarFlags_FittingPolicyScroll},
};

constexpr Constant TAB_ITEM_FLAGS[] = {
    {"None", ImGuiTabItemFlags_None},
    {"UnsavedDocument", ImGuiTabItemFlags_UnsavedDocument},
    {"SetSelected", ImGuiTabItemFlags_SetSelected},
    {"NoCloseWithMiddleMouseButton", ImGuiTabItemFlags_NoCloseWithMiddleMouseButton},
    {"NoPushId", ImGuiTabItemFlags_NoPushId},
    {"NoTooltip", ImGuiTabItemFlags_NoTooltip},
    {"NoReorder", ImGuiTabItemFlags_NoReorder},
    {"Leading", ImGuiTabItemFlags_Leading},
    {"Trailing", ImGuiTabItemFlags_Trailing},
    {"NoAssumedClosure", ImGuiTabItemFlags_NoAssumedClosure},
};

constexpr Constant FOCUSED_FLAGS[] = {
    {"None", ImGuiFocusedFlags_None},
    {"ChildWindows", ImGuiFocusedFlags_ChildWindows},
    {"RootWindow", ImGuiFocusedFlags_RootWindow},
    {"AnyWindow", ImGuiFocusedFlags_AnyWindow},
    {"NoPopupHierarchy", ImGuiFocusedFlags_NoPopupHierarchy},
    {"RootAndChildWindows", ImGuiFocusedFlags_RootAndChildWindows},
};

constexpr Constant HOVERED_FLAGS[] = {
    {"None", ImGuiHoveredFlags_None},
    {"ChildWindows", ImGuiHoveredFlags_ChildWindows},
    {"RootWindow", ImGuiHoveredFlags_RootWindow},
    {"AnyWindow", ImGuiHoveredFlags_AnyWindow},
    {"NoPopupHierarchy", ImGuiHoveredFlags_NoPopupHierarchy},
    {"AllowWhenBlockedByPopup", ImGuiHoveredFlags_AllowWhenBlockedByPopup},
    {"AllowWhenBlockedByActiveItem", ImGuiHoveredFlags_AllowWhenBlockedByActiveItem},
    {"AllowWhenOverlappedByItem", ImGuiHoveredFlags_AllowWhenOverlappedByItem},
    {"AllowWhenOverlappedByWindow", ImGuiHoveredFlags_AllowWhenOverlappedByWindow},
    {"AllowWhenDisabled", ImGuiHoveredFlags_AllowWhenDisabled},
    {"NoNavOverride", ImGuiHoveredFlags_NoNavOverride},
    {"AllowWhenOverlapped", ImGuiHoveredFlags_AllowWhenOverlapped},
    {"RectOnly", ImGuiHoveredFlags_RectOnly},
    {"RootAndChildWindows", ImGuiHoveredFlags_RootAndChildWindows},
    {"ForTooltip", ImGuiHoveredFlags_ForTooltip},
    {"Stationary", ImGuiHoveredFlags_Stationary},
    {"DelayNone", ImGuiHoveredFlags_DelayNone},
    {"DelayShort", ImGuiHoveredFlags_DelayShort},
    {"DelayNormal", ImGuiHoveredFlags_DelayNormal},
    {"NoSharedDelay", ImGuiHoveredFlags_NoSharedDelay},
};

constexpr Constant DRAG_DROP_FLAGS[] = {
    {"None", ImGuiDragDropFlags_None},
    {"SourceNoPreviewTooltip", ImGuiDragDropFlags_SourceNoPreviewTooltip},
    {"SourceNoDisableHover", ImGuiDragDropFlags_SourceNoDisableHover},
    {"SourceNoHoldToOpenOthers", ImGuiDragDropFlags_SourceNoHoldToOpenOthers},
    {"SourceAllowNullID", ImGuiDragDropFlags_SourceAllowNullID},
    {"SourceExtern", ImGuiDragDropFlags_SourceExtern},
    {"PayloadAutoExpire", ImGuiDragDropFlags_PayloadAutoExpire},
    {"PayloadNoCrossContext", ImGuiDragDropFlags_PayloadNoCrossContext},
    {"PayloadNoCrossProcess", ImGuiDragDropFlags_PayloadNoCrossProcess},
    {"AcceptBeforeDelivery", ImGuiDragDropFlags_AcceptBeforeDelivery},
    {"AcceptNoDrawDefaultRect", ImGuiDragDropFlags_AcceptNoDrawDefaultRect},
    {"AcceptNoPreviewTooltip", ImGuiDragDropFlags_AcceptNoPreviewTooltip},
    {"AcceptPeekOnly", ImGuiDragDropFlags_AcceptPeekOnly},
    {"SourceAutoExpirePayload", ImGuiDragDropFlags_PayloadAutoExpire},
};

constexpr Constant DATA_TYPE[] = {
    {"S8", ImGuiDataType_S8},       {"U8", ImGuiDataType_U8},
    {"S16", ImGuiDataType_S16},     {"U16", ImGuiDataType_U16},
    {"S32", ImGuiDataType_S32},     {"U32", ImGuiDataType_U32},
    {"S64", ImGuiDataType_S64},     {"U64", ImGuiDataType_U64},
    {"Float", ImGuiDataType_Float}, {"Double", ImGuiDataType_Double},
    {"Bool", ImGuiDataType_Bool},   {"String", ImGuiDataType_String},
    {"COUNT", ImGuiDataType_COUNT},
};

constexpr Constant INPUT_FLAGS[] = {
    {"None", ImGuiInputFlags_None},
    {"Repeat", ImGuiInputFlags_Repeat},
    {"RouteActive", ImGuiInputFlags_RouteActive},
    {"RouteFocused", ImGuiInputFlags_RouteFocused},
    {"RouteGlobal", ImGuiInputFlags_RouteGlobal},
    {"RouteAlways", ImGuiInputFlags_RouteAlways},
    {"RouteOverFocused", ImGuiInputFlags_RouteOverFocused},
    {"RouteOverActive", ImGuiInputFlags_RouteOverActive},
    {"RouteUnlessBgFocused", ImGuiInputFlags_RouteUnlessBgFocused},
    {"RouteFromRootWindow", ImGuiInputFlags_RouteFromRootWindow},
    {"Tooltip", ImGuiInputFlags_Tooltip},
};

constexpr Constant CONFIG_FLAGS[] = {
    {"None", ImGuiConfigFlags_None},
    {"NavEnableKeyboard", ImGuiConfigFlags_NavEnableKeyboard},
    {"NavEnableGamepad", ImGuiConfigFlags_NavEnableGamepad},
    {"NoMouse", ImGuiConfigFlags_NoMouse},
    {"NoMouseCursorChange", ImGuiConfigFlags_NoMouseCursorChange},
    {"NoKeyboard", ImGuiConfigFlags_NoKeyboard},
    {"IsSRGB", ImGuiConfigFlags_IsSRGB},
    {"IsTouchScreen", ImGuiConfigFlags_IsTouchScreen},
    {"NavEnableSetMousePos", ImGuiConfigFlags_NavEnableSetMousePos},
    {"NavNoCaptureKeyboard", ImGuiConfigFlags_NavNoCaptureKeyboard},
};

constexpr Constant BACKEND_FLAGS[] = {
    {"None", ImGuiBackendFlags_None},
    {"HasGamepad", ImGuiBackendFlags_HasGamepad},
    {"HasMouseCursors", ImGuiBackendFlags_HasMouseCursors},
    {"HasSetMousePos", ImGuiBackendFlags_HasSetMousePos},
    {"RendererHasVtxOffset", ImGuiBackendFlags_RendererHasVtxOffset},
};

constexpr Constant COL[] = {
    {"Text", ImGuiCol_Text},
    {"TextDisabled", ImGuiCol_TextDisabled},
    {"WindowBg", ImGuiCol_WindowBg},
    {"ChildBg", ImGuiCol_ChildBg},
    {"PopupBg", ImGuiCol_PopupBg},
    {"Border", ImGuiCol_Border},
    {"BorderShadow", ImGuiCol_BorderShadow},
    {"FrameBg", ImGuiCol_FrameBg},
    {"FrameBgHovered", ImGuiCol_FrameBgHovered},
    {"FrameBgActive", ImGuiCol_FrameBgActive},
    {"TitleBg", ImGuiCol_TitleBg},
    {"TitleBgActive", ImGuiCol_TitleBgActive},
    {"TitleBgCollapsed", ImGuiCol_TitleBgCollapsed},
    {"MenuBarBg", ImGuiCol_MenuBarBg},
    {"ScrollbarBg", ImGuiCol_ScrollbarBg},
    {"ScrollbarGrab", ImGuiCol_ScrollbarGrab},
    {"ScrollbarGrabHovered", ImGuiCol_ScrollbarGrabHovered},
    {"ScrollbarGrabActive", ImGuiCol_ScrollbarGrabActive},
    {"CheckMark", ImGuiCol_CheckMark},
    {"SliderGrab", ImGuiCol_SliderGrab},
    {"SliderGrabActive", ImGuiCol_SliderGrabActive},
    {"Button", ImGuiCol_Button},
    {"ButtonHovered", ImGuiCol_ButtonHovered},
    {"ButtonActive", ImGuiCol_ButtonActive},
    {"Header", ImGuiCol_Header},
    {"HeaderHovered", ImGuiCol_HeaderHovered},
    {"HeaderActive", ImGuiCol_HeaderActive},
    {"Separator", ImGuiCol_Separator},
    {"SeparatorHovered", ImGuiCol_SeparatorHovered},
    {"SeparatorActive", ImGuiCol_SeparatorActive},
    {"ResizeGrip", ImGuiCol_ResizeGrip},
    {"ResizeGripHovered", ImGuiCol_ResizeGripHovered},
    {"ResizeGripActive", ImGuiCol_ResizeGripActive},
    {"InputTextCursor", ImGuiCol_InputTextCursor},
    {"TabHovered", ImGuiCol_TabHovered},
    {"Tab", ImGuiCol_Tab},
    {"TabSelected", ImGuiCol_TabSelected},
    {"TabSelectedOverline", ImGuiCol_TabSelectedOverline},
    {"TabDimmed", ImGuiCol_TabDimmed},
    {"TabDimmedSelected", ImGuiCol_TabDimmedSelected},
    {"TabDimmedSelectedOverline", ImGuiCol_TabDimmedSelectedOverline},
    {"PlotLines", ImGuiCol_PlotLines},
    {"PlotLinesHovered", ImGuiCol_PlotLinesHovered},
    {"PlotHistogram", ImGuiCol_PlotHistogram},
    {"PlotHistogramHovered", ImGuiCol_PlotHistogramHovered},
    {"TableHeaderBg", ImGuiCol_TableHeaderBg},
    {"TableBorderStrong", ImGuiCol_TableBorderStrong},
    {"TableBorderLight", ImGuiCol_TableBorderLight},
    {"TableRowBg", ImGuiCol_TableRowBg},
    {"TableRowBgAlt", ImGuiCol_TableRowBgAlt},
    {"TextLink", ImGuiCol_TextLink},
    {"TextSelectedBg", ImGuiCol_TextSelectedBg},
    {"DragDropTarget", ImGuiCol_DragDropTarget},
    {"NavCursor", ImGuiCol_NavCursor},
    {"NavWindowingHighlight", ImGuiCol_NavWindowingHighlight},
    {"NavWindowingDimBg", ImGuiCol_NavWindowingDimBg},
    {"ModalWindowDimBg", ImGuiCol_ModalWindowDimBg},
    {"COUNT", ImGuiCol_COUNT},
    {"TabActive", ImGuiCol_TabActive},
    {"TabUnfocused", ImGuiCol_TabUnfocused},
    {"TabUnfocusedActive", ImGuiCol_TabUnfocusedActive},
    {"NavHighlight", ImGuiCol_NavHighlight},
};

constexpr Constant STYLE_VAR[] = {
    {"Alpha", ImGuiStyleVar_Alpha},
    {"DisabledAlpha", ImGuiStyleVar_DisabledAlpha},
    {"WindowPadding", ImGuiStyleVar_WindowPadding},
    {"WindowRounding", ImGuiStyleVar_WindowRounding},
    {"WindowBorderSize", ImGuiStyleVar_WindowBorderSize},
    {"WindowMinSize", ImGuiStyleVar_WindowMinSize},
    {"WindowTitleAlign", ImGuiStyleVar_WindowTitleAlign},
    {"ChildRounding", ImGuiStyleVar_ChildRounding},
    {"ChildBorderSize", ImGuiStyleVar_ChildBorderSize},
    {"PopupRounding", ImGuiStyleVar_PopupRounding},
    {"PopupBorderSize", ImGuiStyleVar_PopupBorderSize},
    {"FramePadding", ImGuiStyleVar_FramePadding},
    {"FrameRounding", ImGuiStyleVar_FrameRounding},
    {"FrameBorderSize", ImGuiStyleVar_FrameBorderSize},
    {"ItemSpacing", ImGuiStyleVar_ItemSpacing},
    {"ItemInnerSpacing", ImGuiStyleVar_ItemInnerSpacing},
    {"IndentSpacing", ImGuiStyleVar_IndentSpacing},
    {"CellPadding", ImGuiStyleVar_CellPadding},
    {"ScrollbarSize", ImGuiStyleVar_ScrollbarSize},
    {"ScrollbarRounding", ImGuiStyleVar_ScrollbarRounding},
    {"GrabMinSize", ImGuiStyleVar_GrabMinSize},
    {"GrabRounding", ImGuiStyleVar_GrabRounding},
    {"ImageBorderSize", ImGuiStyleVar_ImageBorderSize},
    {"TabRounding", ImGuiStyleVar_TabRounding},
    {"TabBorderSize", ImGuiStyleVar_TabBorderSize},
    {"TabBarBorderSize", ImGuiStyleVar_TabBarBorderSize},
    {"TabBarOverlineSize", ImGuiStyleVar_TabBarOverlineSize},
    {"TableAngledHeadersAngle", ImGuiStyleVar_TableAngledHeadersAngle},
    {"TableAngledHeadersTextAlign", ImGuiStyleVar_TableAngledHeadersTextAlign},
    {"ButtonTextAlign", ImGuiStyleVar_ButtonTextAlign},
    {"SelectableTextAlign", ImGuiStyleVar_SelectableTextAlign},
    {"SeparatorTextBorderSize", ImGuiStyleVar_SeparatorTextBorderSize},
    {"SeparatorTextAlign", ImGuiStyleVar_SeparatorTextAlign},
    {"SeparatorTextPadding", ImGuiStyleVar_SeparatorTextPadding},
    {"COUNT", ImGuiStyleVar_COUNT},
};

constexpr Constant BUTTON_FLAGS[] = {
    {"None", ImGuiButtonFlags_None},
    {"MouseButtonLeft", ImGuiButtonFlags_MouseButtonLeft},
    {"MouseButtonRight", ImGuiButtonFlags_MouseButtonRight},
    {"MouseButtonMiddle", ImGuiButtonFlags_MouseButtonMiddle},
    {"EnableNav", ImGuiButtonFlags_EnableNav},
};

constexpr Constant COLOR_EDIT_FLAGS[] = {
    {"None", ImGuiColorEditFlags_None},
    {"NoAlpha", ImGuiColorEditFlags_NoAlpha},
    {"NoPicker", ImGuiColorEditFlags_NoPicker},
    {"NoOptions", ImGuiColorEditFlags_NoOptions},
    {"NoSmallPreview", ImGuiColorEditFlags_NoSmallPreview},
    {"NoInputs", ImGuiColorEditFlags_NoInputs},
    {"NoTooltip", ImGuiColorEditFlags_NoTooltip},
    {"NoLabel", ImGuiColorEditFlags_NoLabel},
    {"NoSidePreview", ImGuiColorEditFlags_NoSidePreview},
    {"NoDragDrop", ImGuiColorEditFlags_NoDragDrop},
    {"NoBorder", ImGuiColorEditFlags_NoBorder},
    {"AlphaOpaque", ImGuiColorEditFlags_AlphaOpaque},
    {"AlphaNoBg", ImGuiColorEditFlags_AlphaNoBg},
    {"AlphaPreviewHalf", ImGuiColorEditFlags_AlphaPreviewHalf},
    {"AlphaBar", ImGuiColorEditFlags_AlphaBar},
    {"HDR", ImGuiColorEditFlags_HDR},
    {"DisplayRGB", ImGuiColorEditFlags_DisplayRGB},
    {"DisplayHSV", ImGuiColorEditFlags_DisplayHSV},
    {"DisplayHex", ImGuiColorEditFlags_DisplayHex},
    {"Uint8", ImGuiColorEditFlags_Uint8},
    {"Float", ImGuiColorEditFlags_Float},
    {"PickerHueBar", ImGuiColorEditFlags_PickerHueBar},
    {"PickerHueWheel", ImGuiColorEditFlags_PickerHueWheel},
    {"InputRGB", ImGuiColorEditFlags_InputRGB},
    {"InputHSV", ImGuiColorEditFlags_InputHSV},
    {"AlphaPreview", ImGuiColorEditFlags_AlphaPreview},
};

constexpr Constant SLIDER_FLAGS[] = {
    {"None", ImGuiSliderFlags_None},
    {"Logarithmic", ImGuiSliderFlags_Logarithmic},
    {"NoRoundToFormat", ImGuiSliderFlags_NoRoundToFormat},
    {"NoInput", ImGuiSliderFlags_NoInput},
    {"WrapAround", ImGuiSliderFlags_WrapAround},
    {"ClampOnInput", ImGuiSliderFlags_ClampOnInput},
    {"ClampZeroRange", ImGuiSliderFlags_ClampZeroRange},
    {"NoSpeedTweaks", ImGuiSliderFlags_NoSpeedTweaks},
    {"AlwaysClamp", ImGuiSliderFlags_AlwaysClamp},
};

constexpr Constant MOUSE_BUTTON[] = {
    {"Left", ImGuiMouseButton_Left},
    {"Right", ImGuiMouseButton_Right},
    {"Middle", ImGuiMouseButton_Middle},
    {"COUNT", ImGuiMouseButton_COUNT},
};

constexpr Constant MOUSE_CURSOR[] = {
    {"None", ImGuiMouseCursor_None},
    {"Arrow", ImGuiMouseCursor_Arrow},
    {"TextInput", ImGuiMouseCursor_TextInput},
    {"ResizeAll", ImGuiMouseCursor_ResizeAll},
    {"ResizeNS", ImGuiMouseCursor_ResizeNS},
    {"ResizeEW", ImGuiMouseCursor_ResizeEW},
    {"ResizeNESW", ImGuiMouseCursor_ResizeNESW},
    {"ResizeNWSE", ImGuiMouseCursor_ResizeNWSE},
    {"Hand", ImGuiMouseCursor_Hand},
    {"Wait", ImGuiMouseCursor_Wait},
    {"Progress", ImGuiMouseCursor_Progress},
    {"NotAllowed", ImGuiMouseCursor_NotAllowed},
    {"COUNT", ImGuiMouseCursor_COUNT},
};

constexpr Constant COND[] = {
    {"None", ImGuiCond_None},           {"Always", ImGuiCond_Always},
    {"Once", ImGuiCond_Once},           {"FirstUseEver", ImGuiCond_FirstUseEver},
    {"Appearing", ImGuiCond_Appearing},
};

constexpr Constant TABLE_FLAGS[] = {
    {"None", ImGuiTableFlags_None},
    {"Resizable", ImGuiTableFlags_Resizable},
    {"Reorderable", ImGuiTableFlags_Reorderable},
    {"Hideable", ImGuiTableFlags_Hideable},
    {"Sortable", ImGuiTableFlags_Sortable},
    {"NoSavedSettings", ImGuiTableFlags_NoSavedSettings},
    {"ContextMenuInBody", ImGuiTableFlags_ContextMenuInBody},
    {"RowBg", ImGuiTableFlags_RowBg},
    {"BordersInnerH", ImGuiTableFlags_BordersInnerH},
    {"BordersOuterH", ImGuiTableFlags_BordersOuterH},
    {"BordersInnerV", ImGuiTableFlags_BordersInnerV},
    {"BordersOuterV", ImGuiTableFlags_BordersOuterV},
    {"BordersH", ImGuiTableFlags_BordersH},
    {"BordersV", ImGuiTableFlags_BordersV},
    {"BordersInner", ImGuiTableFlags_BordersInner},
    {"BordersOuter", ImGuiTableFlags_BordersOuter},
    {"Borders", ImGuiTableFlags_Borders},
    {"NoBordersInBody", ImGuiTableFlags_NoBordersInBody},
    {"NoBordersInBodyUntilResize", ImGuiTableFlags_NoBordersInBodyUntilResize},
    {"SizingFixedFit", ImGuiTableFlags_SizingFixedFit},
    {"SizingFixedSame", ImGuiTableFlags_SizingFixedSame},
    {"SizingStretchProp", ImGuiTableFlags_SizingStretchProp},
    {"SizingStretchSame", ImGuiTableFlags_SizingStretchSame},
    {"NoHostExtendX", ImGuiTableFlags_NoHostExtendX},
    {"NoHostExtendY", ImGuiTableFlags_NoHostExtendY},
    {"NoKeepColumnsVisible", ImGuiTableFlags_NoKeepColumnsVisible},
    {"PreciseWidths", ImGuiTableFlags_PreciseWidths},
    {"NoClip", ImGuiTableFlags_NoClip},
    {"PadOuterX", ImGuiTableFlags_PadOuterX},
    {"NoPadOuterX", ImGuiTableFlags_NoPadOuterX},
    {"NoPadInnerX", ImGuiTableFlags_NoPadInnerX},
    {"ScrollX", ImGuiTableFlags_ScrollX},
    {"ScrollY", ImGuiTableFlags_ScrollY},
    {"SortMulti", ImGuiTableFlags_SortMulti},
    {"SortTristate", ImGuiTableFlags_SortTristate},
    {"HighlightHoveredColumn", ImGuiTableFlags_HighlightHoveredColumn},
};

constexpr Constant TABLE_COLUMN_FLAGS[] = {
    {"None", ImGuiTableColumnFlags_None},
    {"Disabled", ImGuiTableColumnFlags_Disabled},
    {"DefaultHide", ImGuiTableColumnFlags_DefaultHide},
    {"DefaultSort", ImGuiTableColumnFlags_DefaultSort},
    {"WidthStretch", ImGuiTableColumnFlags_WidthStretch},
    {"WidthFixed", ImGuiTableColumnFlags_WidthFixed},
    {"NoResize", ImGuiTableColumnFlags_NoResize},
    {"NoReorder", ImGuiTableColumnFlags_NoReorder},
    {"NoHide", ImGuiTableColumnFlags_NoHide},
    {"NoClip", ImGuiTableColumnFlags_NoClip},
    {"NoSort", ImGuiTableColumnFlags_NoSort},
    {"NoSortAscending", ImGuiTableColumnFlags_NoSortAscending},
    {"NoSortDescending", ImGuiTableColumnFlags_NoSortDescending},
    {"NoHeaderLabel", ImGuiTableColumnFlags_NoHeaderLabel},
    {"NoHeaderWidth", ImGuiTableColumnFlags_NoHeaderWidth},
    {"PreferSortAscending", ImGuiTableColumnFlags_PreferSortAscending},
    {"PreferSortDescending", ImGuiTableColumnFlags_PreferSortDescending},
    {"IndentEnable", ImGuiTableColumnFlags_IndentEnable},
    {"IndentDisable", ImGuiTableColumnFlags_IndentDisable},
    {"AngledHeader", ImGuiTableColumnFlags_AngledHeader},
    {"IsEnabled", ImGuiTableColumnFlags_IsEnabled},
    {"IsVisible", ImGuiTableColumnFlags_IsVisible},
    {"IsSorted", ImGuiTableColumnFlags_IsSorted},
    {"IsHovered", ImGuiTableColumnFlags_IsHovered},
};

constexpr Constant TABLE_ROW_FLAGS[] = {
    {"None", ImGuiTableRowFlags_None},
    {"Headers", ImGuiTableRowFlags_Headers},
};

constexpr Constant TABLE_BG_TARGET[] = {
    {"None", ImGuiTableBgTarget_None},
    {"RowBg0", ImGuiTableBgTarget_RowBg0},
    {"RowBg1", ImGuiTableBgTarget_RowBg1},
    {"CellBg", ImGuiTableBgTarget_CellBg},
};

constexpr Constant MULTI_SELECT_FLAGS[] = {
    {"None", ImGuiMultiSelectFlags_None},
    {"SingleSelect", ImGuiMultiSelectFlags_SingleSelect},
    {"NoSelectAll", ImGuiMultiSelectFlags_NoSelectAll},
    {"NoRangeSelect", ImGuiMultiSelectFlags_NoRangeSelect},
    {"NoAutoSelect", ImGuiMultiSelectFlags_NoAutoSelect},
    {"NoAutoClear", ImGuiMultiSelectFlags_NoAutoClear},
    {"NoAutoClearOnReselect", ImGuiMultiSelectFlags_NoAutoClearOnReselect},
    {"BoxSelect1d", ImGuiMultiSelectFlags_BoxSelect1d},
    {"BoxSelect2d", ImGuiMultiSelectFlags_BoxSelect2d},
    {"BoxSelectNoScroll", ImGuiMultiSelectFlags_BoxSelectNoScroll},
    {"ClearOnEscape", ImGuiMultiSelectFlags_ClearOnEscape},
    {"ClearOnClickVoid", ImGuiMultiSelectFlags_ClearOnClickVoid},
    {"ScopeWindow", ImGuiMultiSelectFlags_ScopeWindow},
    {"ScopeRect", ImGuiMultiSelectFlags_ScopeRect},
    {"SelectOnClick", ImGuiMultiSelectFlags_SelectOnClick},
    {"SelectOnClickRelease", ImGuiMultiSelectFlags_SelectOnClickRelease},
    {"NavWrapX", ImGuiMultiSelectFlags_NavWrapX},
};

constexpr Constant VIEWPORT_FLAGS[] = {
    {"None", ImGuiViewportFlags_None},
    {"IsPlatformWindow", ImGuiViewportFlags_IsPlatformWindow},
    {"IsPlatformMonitor", ImGuiViewportFlags_IsPlatformMonitor},
    {"OwnedByApp", ImGuiViewportFlags_OwnedByApp},
};

void add_group(lua_State* state, char const* name, std::span<Constant const> values) {
    lua_createtable(state, 0, static_cast<int>(values.size()));
    for (auto [key, value] : values) {
        lua_pushnumber(state, value);
        lua_setfield(state, -2, key);
    }
    lua_setfield(state, -2, name);
}
}  // namespace

void install_constants(lua_State* state) {
    lua_createtable(state, 0, 31);
    add_group(state, "WindowFlags", WINDOW_FLAGS);
    add_group(state, "ChildFlags", CHILD_FLAGS);
    add_group(state, "ItemFlags", ITEM_FLAGS);
    add_group(state, "InputTextFlags", INPUT_TEXT_FLAGS);
    add_group(state, "TreeNodeFlags", TREE_NODE_FLAGS);
    add_group(state, "PopupFlags", POPUP_FLAGS);
    add_group(state, "SelectableFlags", SELECTABLE_FLAGS);
    add_group(state, "ComboFlags", COMBO_FLAGS);
    add_group(state, "TabBarFlags", TAB_BAR_FLAGS);
    add_group(state, "TabItemFlags", TAB_ITEM_FLAGS);
    add_group(state, "FocusedFlags", FOCUSED_FLAGS);
    add_group(state, "HoveredFlags", HOVERED_FLAGS);
    add_group(state, "DragDropFlags", DRAG_DROP_FLAGS);
    add_group(state, "DataType", DATA_TYPE);
    add_group(state, "InputFlags", INPUT_FLAGS);
    add_group(state, "ConfigFlags", CONFIG_FLAGS);
    add_group(state, "BackendFlags", BACKEND_FLAGS);
    add_group(state, "Col", COL);
    add_group(state, "StyleVar", STYLE_VAR);
    add_group(state, "ButtonFlags", BUTTON_FLAGS);
    add_group(state, "ColorEditFlags", COLOR_EDIT_FLAGS);
    add_group(state, "SliderFlags", SLIDER_FLAGS);
    add_group(state, "MouseButton", MOUSE_BUTTON);
    add_group(state, "MouseCursor", MOUSE_CURSOR);
    add_group(state, "Cond", COND);
    add_group(state, "TableFlags", TABLE_FLAGS);
    add_group(state, "TableColumnFlags", TABLE_COLUMN_FLAGS);
    add_group(state, "TableRowFlags", TABLE_ROW_FLAGS);
    add_group(state, "TableBgTarget", TABLE_BG_TARGET);
    add_group(state, "MultiSelectFlags", MULTI_SELECT_FLAGS);
    add_group(state, "ViewportFlags", VIEWPORT_FLAGS);
    lua_setfield(state, -2, "constant");
}
}  // namespace Star::imgui
