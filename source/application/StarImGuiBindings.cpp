#include "imgui.h"
extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

import std;
import star.imgui_bindings;
import star.imgui_presentation;

namespace Star::imgui {
void install_constants(lua_State* state);
bool valid_style_var(int index, unsigned components);
bool valid_column_count(int count);

namespace {
using Label = char const*;

// No owning values may be live across a Lua error. Label bytes are rooted by the
// original Lua arguments; in/out pointers only refer to this invocation's tuple.
template <typename T>
struct InOut {
    T value;
    bool present = true;
};

struct Open : std::type_identity<InOut<bool>> {};
struct Texture : std::type_identity<ImTextureRef> {};
struct ComboItems : std::type_identity<Label> {};
struct Segments : std::type_identity<int> {};
struct AutoSegments : std::type_identity<int> {};
struct ArcSample : std::type_identity<int> {};
struct TextEnd : std::type_identity<Label> {};
struct Half : std::type_identity<float> {};
struct Available : std::type_identity<ImVec2> {};

template <typename T, int... values>
struct Default : std::type_identity<T> {
    static T value() {
        return T(values...);
    }
};

template <bool integer>
struct Format : std::type_identity<Label> {};
template <typename T>
struct OptionalFormat : std::type_identity<Label> {
    using Required = T;
};

template <typename T>
struct Decoded : std::type_identity<T> {};

template <typename T>
requires requires { typename T::type; }
struct Decoded<T> : T {};
using FloatFormat = Format<false>;
using IntFormat = Format<true>;

// One scalar is passed to printf. Never allow a second conversion, a size
// modifier, positional arguments, dynamic width/precision or a write via %n.
bool valid_format(std::string_view format, bool integer) {
    bool found = false;
    while (true) {
        auto marker = format.find('%');
        if (marker == format.npos)
            return true;
        format.remove_prefix(marker + 1);
        if (format.starts_with('%')) {
            format.remove_prefix(1);
            continue;
        }
        if (std::exchange(found, true))
            return false;
        while (!format.empty() && std::string_view("-+ #0").contains(format.front()))
            format.remove_prefix(1);
        auto digits = [&] {
            int value = 0;
            while (!format.empty() && format.front() >= '0' && format.front() <= '9') {
                value = 10 * value + (format.front() - '0');
                if (value > 128)
                    return false;
                format.remove_prefix(1);
            }
            return true;
        };
        if (!digits())
            return false;
        if (format.starts_with('.')) {
            format.remove_prefix(1);
            if (!digits())
                return false;
        }
        if (format.empty() ||
            !std::string_view(integer ? "diouxX" : "fFeEgGaA").contains(format.front()))
            return false;
        format.remove_prefix(1);
    }
}

ImTextureRef texture(lua_State* state, int index) {
    auto id = static_cast<ImTextureID>(luaL_checkinteger(state, index));
    // Resolve the owner every frame. Never submit a user integer as a Vulkan
    // descriptor, or retain a stale ID across atlas rebuilds or context changes.
    if (id != ImTextureID_Invalid) {
        for (auto data : ImGui::GetPlatformIO().Textures) {
            if (data->TexID == id &&
                (data->Status == ImTextureStatus_OK || data->Status == ImTextureStatus_WantUpdates))
                return data->GetTexRef();
        }
    }
    luaL_argerror(state, index, "unknown ImGui texture");
    std::unreachable();
}

struct Arguments {
    lua_State* state;
    int count;
    int next = 1;

    template <typename T>
    typename Decoded<T>::type read() {
        if constexpr (std::same_as<T, OptionalFormat<FloatFormat>> ||
                      std::same_as<T, OptionalFormat<IntFormat>>) {
            if (next > count || lua_isnil(state, next)) {
                ++next;
                return static_cast<Label>(nullptr);
            }
            return read<typename T::Required>();
        } else if constexpr (requires { T::value(); }) {
            using Value = decltype(T::value());
            if (next > count)
                return T::value();
            if constexpr (std::same_as<Value, Label>)
                return lua_tostring(state, next++);
            else
                return read<Value>();
        } else if constexpr (std::same_as<T, AutoSegments>) {
            return next > count ? 0 : read<Segments>();
        } else if constexpr (std::same_as<T, Half>) {
            return next > count ? 0.5f : read<float>();
        } else if constexpr (std::same_as<T, Available>) {
            return next > count ? ImVec2(-std::numeric_limits<float>::min(), 0) : read<ImVec2>();
        } else if constexpr (std::same_as<T, Open>) {
            return next > count ? InOut<bool>{false, false} : read<InOut<bool>>();
        } else if constexpr (std::same_as<T, Segments> || std::same_as<T, ArcSample>) {
            int value = read<int>();
            if (value > 16384 || value < (std::same_as<T, Segments> ? 0 : -16384))
                luaL_argerror(state, next - 1, "invalid draw segment count");
            return value;
        } else if constexpr (std::same_as<T, Texture>) {
            return texture(state, next++);
        } else if constexpr (std::same_as<T, Label>) {
            return luaL_checkstring(state, next++);
        } else if constexpr (std::same_as<T, TextEnd>) {
            // Dear ImGui expects a pointer into the previous string, never the
            // address of a second, unrelated Lua allocation. Accept a suffix.
            auto begin = lua_tostring(state, next - 1);
            auto length = lua_rawlen(state, next - 1);
            auto suffix = read<Default<Label>>();
            if (!suffix)
                return static_cast<Label>(nullptr);
            auto size = lua_rawlen(state, next - 1);
            if (!std::string_view(begin, length).ends_with(std::string_view(suffix, size)))
                luaL_argerror(state, next - 1, "end must be a suffix of the preceding string");
            return begin + (length - size);
        } else if constexpr (std::same_as<T, ComboItems>) {
            auto items = read<Label>();
            auto length = lua_rawlen(state, next - 1);
            if (length && items[length - 1] != '\0')
                luaL_argerror(state, next - 1, "expected NUL-terminated combo items");
            return items;
        } else if constexpr (std::same_as<T, FloatFormat> || std::same_as<T, IntFormat>) {
            auto format = read<Label>();
            if (!valid_format(format, std::same_as<T, IntFormat>))
                luaL_argerror(state, next - 1, "invalid numeric format");
            return format;
        } else if constexpr (std::same_as<T, bool>) {
            return lua_toboolean(state, next++) != 0;
        } else if constexpr (std::same_as<T, float>) {
            return static_cast<float>(luaL_checknumber(state, next++));
        } else if constexpr (std::same_as<T, ImVec2>) {
            return ImVec2{read<float>(), read<float>()};
        } else if constexpr (std::same_as<T, ImVec4>) {
            return ImVec4{read<float>(), read<float>(), read<float>(), read<float>()};
        } else if constexpr (std::same_as<T, int> || std::is_enum_v<T>) {
            auto value = luaL_checkinteger(state, next++);
            if (!std::in_range<int>(value))
                luaL_argerror(state, next - 1, "integer out of range");
            if constexpr (std::same_as<T, ImGuiDir>) {
                if (value < 0 || value >= ImGuiDir_COUNT)
                    luaL_argerror(state, next - 1, "invalid direction");
            } else if constexpr (std::same_as<T, ImGuiKey>) {
                if (!(value >= ImGuiKey_NamedKey_BEGIN && value < ImGuiKey_NamedKey_END) &&
                    value != ImGuiMod_Ctrl && value != ImGuiMod_Shift && value != ImGuiMod_Alt &&
                    value != ImGuiMod_Super)
                    luaL_argerror(state, next - 1, "invalid key");
            }
            return static_cast<T>(value);
        } else if constexpr (std::same_as<T, unsigned>) {
            return static_cast<unsigned>(luaL_checkinteger(state, next++));
        } else {
            return T{read<decltype(T::value)>()};
        }
    }
};

template <typename T>
auto& native(T& value) {
    return value;
}

template <typename T>
auto native(InOut<T>& value) {
    return value.present ? &value.value : nullptr;
}

template <typename T>
int push(lua_State* state, T value) {
    if constexpr (std::same_as<T, ImVec2>) {
        lua_pushnumber(state, value.x);
        lua_pushnumber(state, value.y);
        return 2;
    } else if constexpr (std::same_as<T, ImVec4>) {
        lua_pushnumber(state, value.x);
        lua_pushnumber(state, value.y);
        lua_pushnumber(state, value.z);
        lua_pushnumber(state, value.w);
        return 4;
    } else if constexpr (std::same_as<T, Label>) {
        lua_pushstring(state, value);
    } else if constexpr (std::same_as<T, bool>) {
        lua_pushboolean(state, value);
    } else {
        lua_pushnumber(state, value);
    }
    return 1;
}

template <typename T>
int output(lua_State*, T const&) {
    return 0;
}

template <typename T>
int output(lua_State* state, InOut<T> const& value) {
    return value.present ? push(state, value.value) : 0;
}

// Lua names are part of the ABI (including suffixes on overloads), not derived
// from compiler spelling or the order of declarations in imgui.h.
template <std::size_t n>
struct Name {
    char text[n];
    consteval Name(char const (&source)[n]) {
        std::copy_n(source, n, text);
    }
};

template <std::size_t n>
Name(char const (&)[n]) -> Name<n>;

void check_index(lua_State* state, int index, int count) {
    if (index < 0 || index >= count)
        luaL_error(state, "ImGui index %d out of range", index);
}

void check_window_flags(lua_State* state, int flags) {
    if (static_cast<unsigned>(flags) >= ImGuiWindowFlags_ChildWindow)
        luaL_error(state, "internal ImGui window flags");
}

template <Name id, typename Tuple>
void validate(lua_State* state, Tuple const& values) {
    constexpr std::string_view NAME = id.text;
    if constexpr (NAME == "Begin" || NAME == "BeginPopupModal") {
        if (!*std::get<0>(values))
            luaL_error(state, "empty window name");
        check_window_flags(state, std::get<2>(values));
    } else if constexpr (NAME == "BeginPopup") {
        check_window_flags(state, std::get<1>(values));
    } else if constexpr (NAME == "BeginChild" || NAME == "BeginChild_4") {
        auto child = std::get<2>(values);
        auto flags = std::get<3>(values);
        check_window_flags(state, flags);
        if (static_cast<unsigned>(child) >= (ImGuiChildFlags_NavFlattened << 1) ||
            (flags & ImGuiWindowFlags_AlwaysAutoResize) ||
            ((child & ImGuiChildFlags_AlwaysAutoResize) &&
             ((child & (ImGuiChildFlags_ResizeX | ImGuiChildFlags_ResizeY)) ||
              !(child & (ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY)))))
            luaL_error(state, "invalid child flags");
    } else if constexpr (NAME == "BeginTabItem" || NAME == "TabItemButton") {
        auto flags = std::get<std::tuple_size_v<Tuple> - 1>(values);
        if (static_cast<unsigned>(flags) >= (1u << 20) ||
            ((flags & ImGuiTabItemFlags_Leading) && (flags & ImGuiTabItemFlags_Trailing)))
            luaL_error(state, "invalid tab flags");
    } else if constexpr (NAME == "PushStyleVar" || NAME == "PushStyleVar_2" ||
                         NAME == "PushStyleVarX" || NAME == "PushStyleVarY") {
        auto index = std::get<0>(values);
        check_index(state, index, ImGuiStyleVar_COUNT);
        if (!valid_style_var(index, NAME == "PushStyleVar" ? 1 : 2))
            luaL_error(state, "incorrect style variable type");
    } else if constexpr (NAME.starts_with("PushStyleColor") || NAME == "GetColorU32" ||
                         NAME == "GetStyleColorName" || NAME == "DebugFlashStyleColor") {
        check_index(state, std::get<0>(values), ImGuiCol_COUNT);
    } else if constexpr (NAME == "BeginTable" || NAME == "Columns") {
        int count = std::get<NAME == "BeginTable" ? 1 : 0>(values);
        if (!valid_column_count(count))
            luaL_error(state, "invalid column count");
    } else if constexpr (NAME == "TableSetColumnIndex" || NAME == "TableSetColumnEnabled") {
        check_index(state, std::get<0>(values), ImGui::TableGetColumnCount());
    } else if constexpr (NAME == "TableGetColumnName" || NAME == "TableGetColumnFlags" ||
                         NAME == "TableSetBgColor") {
        auto index = std::get<std::tuple_size_v<Tuple> - 1>(values);
        if (index != -1)
            check_index(state, index, ImGui::TableGetColumnCount());
    } else if constexpr (NAME == "GetColumnWidth" || NAME == "SetColumnWidth" ||
                         NAME == "GetColumnOffset" || NAME == "SetColumnOffset") {
        auto column = std::get<0>(values);
        if (column != -1)
            check_index(state, column, ImGui::GetColumnsCount());
    } else if constexpr (NAME == "TableSetupScrollFreeze") {
        auto [columns, rows] = values;
        if (columns < 0 || columns > ImGui::TableGetColumnCount() || rows < 0 || rows >= 128)
            luaL_error(state, "invalid frozen table region");
    } else if constexpr (NAME == "IsMouseDown" || NAME == "IsMouseClicked" ||
                         NAME == "IsMouseReleased" || NAME == "IsMouseDoubleClicked" ||
                         NAME == "IsMouseReleasedWithDelay" || NAME == "GetMouseClickedCount" ||
                         NAME == "IsMouseDragging" || NAME == "GetMouseDragDelta" ||
                         NAME == "ResetMouseDragDelta") {
        check_index(state, std::get<0>(values), ImGuiMouseButton_COUNT);
    } else if constexpr (NAME == "SetMouseCursor") {
        int cursor = std::get<0>(values);
        if (cursor != ImGuiMouseCursor_None)
            check_index(state, cursor, ImGuiMouseCursor_COUNT);
    }
}

// Do not expose partially initialized vertex/index buffers to the renderer if
// Lua raises between PrimReserve and PrimRect. Only commit complete quads.
template <Name id, auto method, typename... Args>
void draw(lua_State* state, Args... args) {
    constexpr std::string_view NAME = id.text;
    auto& list = *ImGui::GetWindowDrawList();
    if constexpr (NAME == "DrawList_PrimReserve" || NAME == "DrawList_PrimUnreserve") {
        auto [indices, vertices] = std::tuple{args...};
        auto& available = imgui_reservation();
        if (indices < 0 || vertices < 0)
            luaL_error(state, "negative primitive reservation");
        if constexpr (NAME == "DrawList_PrimReserve") {
            if (indices > std::numeric_limits<int>::max() - available.indices ||
                vertices > std::numeric_limits<int>::max() - available.vertices)
                luaL_error(state, "primitive reservation overflow");
            available.indices += indices;
            available.vertices += vertices;
        } else {
            if (indices > available.indices || vertices > available.vertices)
                luaL_error(state, "primitive reservation underflow");
            available.indices -= indices;
            available.vertices -= vertices;
        }
    } else if constexpr (NAME.starts_with("DrawList__") && !NAME.starts_with("DrawList__Path")) {
        luaL_error(state, "draw buffer lifecycle belongs to the renderer");
    } else {
        if constexpr (NAME.starts_with("DrawList_Prim")) {
            auto& available = imgui_reservation();
            if (available.indices < 6 || available.vertices < 4)
                luaL_error(state, "reserve six indices and four vertices before drawing a quad");
            available.indices -= 6;
            available.vertices -= 4;
            list.PrimReserve(6, 4);
        }
        if constexpr (NAME.starts_with("DrawList_PathBezier")) {
            if (list._Path.empty())
                luaL_error(state, "a Bezier segment needs a starting point");
        }
        std::invoke(method, list, args...);
    }
}

template <Name id, auto function, typename... Params>
int invoke(lua_State* state) {
    constexpr std::string_view NAME = id.text;
    constexpr auto OPERATION = imgui_operation(NAME);
    constexpr bool COUNTED =
        OPERATION == ImGuiOperation::PopStyleColor || OPERATION == ImGuiOperation::PopStyleVar;
    constexpr bool TRACK = OPERATION != ImGuiOperation::None && OPERATION != ImGuiOperation::Query;
    if constexpr (!COUNTED) {
        if (auto error = imgui_before(OPERATION))
            return luaL_error(state, "%s", error);
    }
    [[maybe_unused]] Arguments args{state, sizeof...(Params) == 0 ? 0 : lua_gettop(state)};
    // List initialization sequences reads left-to-right, including vector
    // components and optional out parameters. Function arguments would not.
    auto values = std::tuple{args.read<Params>()...};
    static_assert(std::is_trivially_destructible_v<decltype(values)>);
    int argument = 1;
    if constexpr (NAME == "PopStyleColor" || NAME == "PopStyleVar" || NAME == "Columns")
        argument = std::get<0>(values);
    if constexpr (NAME == "TreeNodeEx" || NAME == "TreeNodeEx_4")
        argument = std::get<1>(values);
    if constexpr (COUNTED) {
        if (auto error = imgui_before(OPERATION, argument))
            return luaL_error(state, "%s", error);
    }
    validate<id>(state, values);
    return std::apply(
        [&](auto&... value) {
            auto call = [&] {
                if constexpr (NAME.starts_with("DrawList_"))
                    return draw<id, function>(state, native(value)...);
                else
                    return function(native(value)...);
            };
            int count = 0;
            if constexpr (std::is_void_v<decltype(call())>) {
                call();
                if constexpr (TRACK)
                    imgui_after(OPERATION, true, argument);
            } else {
                auto result = call();
                if constexpr (TRACK) {
                    if constexpr (std::same_as<decltype(result), bool>)
                        imgui_after(OPERATION, result, argument);
                    else
                        imgui_after(OPERATION, true, argument);
                }
                count = push(state, result);
            }
            ((count += output(state, value)), ...);
            return count;
        },
        values);
}

template <Name id, auto function, typename... Params>
consteval luaL_Reg bind() {
    return {id.text, invoke<id, function, Params...>};
}

// Lua draw lists use the pre-1.93 pixel centers and stroke placement.
template <Name id, auto method, typename... Params>
consteval luaL_Reg bind_stroke() {
    constexpr auto STROKE = [](ImDrawList& list, auto... args) {
        (list.*method)(args..., ImDrawFlags_StrokeLegacy);
    };
    return bind<id, STROKE, Params...>();
}

constexpr luaL_Reg BINDINGS[] =
    {bind<"ShowDemoWindow", ImGui::ShowDemoWindow, Open>(),
     bind<"ShowMetricsWindow", ImGui::ShowMetricsWindow, Open>(),
     bind<"ShowDebugLogWindow", ImGui::ShowDebugLogWindow, Open>(),
     bind<"ShowIDStackToolWindow", ImGui::ShowIDStackToolWindow, Open>(),
     bind<"ShowAboutWindow", ImGui::ShowAboutWindow, Open>(),
     bind<"ShowStyleSelector", ImGui::ShowStyleSelector, Label>(),
     bind<"ShowFontSelector", ImGui::ShowFontSelector, Label>(),
     bind<"ShowUserGuide", ImGui::ShowUserGuide>(),
     bind<"GetVersion", ImGui::GetVersion>(),
     bind<"Begin", ImGui::Begin, Label, Open, Default<int, 0>>(),
     bind<"End", ImGui::End>(),
     bind<"BeginChild", [](auto... args) { return ImGui::BeginChild(args...); }, Label,
          Default<ImVec2, 0, 0>, Default<int, 0>, Default<int, 0>>(),
     bind<"BeginChild_4", [](auto... args) { return ImGui::BeginChild(args...); }, unsigned,
          Default<ImVec2, 0, 0>, Default<int, 0>, Default<int, 0>>(),
     bind<"EndChild", ImGui::EndChild>(),
     bind<"IsWindowAppearing", ImGui::IsWindowAppearing>(),
     bind<"IsWindowCollapsed", ImGui::IsWindowCollapsed>(),
     bind<"IsWindowFocused", ImGui::IsWindowFocused, Default<int, 0>>(),
     bind<"IsWindowHovered", ImGui::IsWindowHovered, Default<int, 0>>(),
     bind<"GetWindowPos", ImGui::GetWindowPos>(),
     bind<"GetWindowSize", ImGui::GetWindowSize>(),
     bind<"GetWindowWidth", ImGui::GetWindowWidth>(),
     bind<"GetWindowHeight", ImGui::GetWindowHeight>(),
     bind<"SetNextWindowPos", ImGui::SetNextWindowPos, ImVec2, Default<int, 0>,
          Default<ImVec2, 0, 0>>(),
     bind<"SetNextWindowSize", ImGui::SetNextWindowSize, ImVec2, Default<int, 0>>(),
     bind<"SetNextWindowContentSize", ImGui::SetNextWindowContentSize, ImVec2>(),
     bind<"SetNextWindowCollapsed", ImGui::SetNextWindowCollapsed, bool, Default<int, 0>>(),
     bind<"SetNextWindowFocus", ImGui::SetNextWindowFocus>(),
     bind<"SetNextWindowScroll", ImGui::SetNextWindowScroll, ImVec2>(),
     bind<"SetNextWindowBgAlpha", ImGui::SetNextWindowBgAlpha, float>(),
     bind<"SetWindowPos", [](auto... args) { return ImGui::SetWindowPos(args...); }, ImVec2,
          Default<int, 0>>(),
     bind<"SetWindowSize", [](auto... args) { return ImGui::SetWindowSize(args...); }, ImVec2,
          Default<int, 0>>(),
     bind<"SetWindowCollapsed", [](auto... args) { return ImGui::SetWindowCollapsed(args...); },
          bool, Default<int, 0>>(),
     bind<"SetWindowFocus", [](auto... args) { return ImGui::SetWindowFocus(args...); }>(),
     bind<"SetWindowFontScale", ImGui::SetWindowFontScale, float>(),
     bind<"SetWindowPos_3", [](auto... args) { return ImGui::SetWindowPos(args...); }, Label,
          ImVec2, Default<int, 0>>(),
     bind<"SetWindowSize_3", [](auto... args) { return ImGui::SetWindowSize(args...); }, Label,
          ImVec2, Default<int, 0>>(),
     bind<"SetWindowCollapsed_3", [](auto... args) { return ImGui::SetWindowCollapsed(args...); },
          Label, bool, Default<int, 0>>(),
     bind<"SetWindowFocus_1", [](auto... args) { return ImGui::SetWindowFocus(args...); }, Label>(),
     bind<"GetScrollX", ImGui::GetScrollX>(),
     bind<"GetScrollY", ImGui::GetScrollY>(),
     bind<"SetScrollX", ImGui::SetScrollX, float>(),
     bind<"SetScrollY", ImGui::SetScrollY, float>(),
     bind<"GetScrollMaxX", ImGui::GetScrollMaxX>(),
     bind<"GetScrollMaxY", ImGui::GetScrollMaxY>(),
     bind<"SetScrollHereX", ImGui::SetScrollHereX, Half>(),
     bind<"SetScrollHereY", ImGui::SetScrollHereY, Half>(),
     bind<"SetScrollFromPosX", ImGui::SetScrollFromPosX, float, Half>(),
     bind<"SetScrollFromPosY", ImGui::SetScrollFromPosY, float, Half>(),
     bind<"PopFont", ImGui::PopFont>(),
     bind<"PushStyleColor", [](auto... args) { return ImGui::PushStyleColor(args...); }, int,
          unsigned>(),
     bind<"PushStyleColor_2", [](auto... args) { return ImGui::PushStyleColor(args...); }, int,
          ImVec4>(),
     bind<"PopStyleColor", ImGui::PopStyleColor, Default<int, 1>>(),
     bind<"PushStyleVar", [](auto... args) { return ImGui::PushStyleVar(args...); }, int, float>(),
     bind<"PushStyleVar_2", [](auto... args) { return ImGui::PushStyleVar(args...); }, int,
          ImVec2>(),
     bind<"PushStyleVarX", ImGui::PushStyleVarX, int, float>(),
     bind<"PushStyleVarY", ImGui::PushStyleVarY, int, float>(),
     bind<"PopStyleVar", ImGui::PopStyleVar, Default<int, 1>>(),
     bind<"PushItemFlag", ImGui::PushItemFlag, int, bool>(),
     bind<"PopItemFlag", ImGui::PopItemFlag>(),
     bind<"PushItemWidth", ImGui::PushItemWidth, float>(),
     bind<"PopItemWidth", ImGui::PopItemWidth>(),
     bind<"SetNextItemWidth", ImGui::SetNextItemWidth, float>(),
     bind<"CalcItemWidth", ImGui::CalcItemWidth>(),
     bind<"PushTextWrapPos", ImGui::PushTextWrapPos, Default<float, 0>>(),
     bind<"PopTextWrapPos", ImGui::PopTextWrapPos>(),
     bind<"GetFontSize", ImGui::GetFontSize>(),
     bind<"GetFontTexUvWhitePixel", ImGui::GetFontTexUvWhitePixel>(),
     bind<"GetColorU32", [](auto... args) { return ImGui::GetColorU32(args...); }, int,
          Default<float, 1>>(),
     bind<"GetColorU32_1", [](auto... args) { return ImGui::GetColorU32(args...); }, ImVec4>(),
     bind<"GetColorU32_2", [](auto... args) { return ImGui::GetColorU32(args...); }, unsigned,
          Default<float, 1>>(),
     bind<"GetCursorScreenPos", ImGui::GetCursorScreenPos>(),
     bind<"SetCursorScreenPos", ImGui::SetCursorScreenPos, ImVec2>(),
     bind<"GetContentRegionAvail", ImGui::GetContentRegionAvail>(),
     bind<"GetCursorPos", ImGui::GetCursorPos>(),
     bind<"GetCursorPosX", ImGui::GetCursorPosX>(),
     bind<"GetCursorPosY", ImGui::GetCursorPosY>(),
     bind<"SetCursorPos", ImGui::SetCursorPos, ImVec2>(),
     bind<"SetCursorPosX", ImGui::SetCursorPosX, float>(),
     bind<"SetCursorPosY", ImGui::SetCursorPosY, float>(),
     bind<"GetCursorStartPos", ImGui::GetCursorStartPos>(),
     bind<"Separator", ImGui::Separator>(),
     bind<"SameLine", ImGui::SameLine, Default<float, 0>, Default<float, -1>>(),
     bind<"NewLine", ImGui::NewLine>(),
     bind<"Spacing", ImGui::Spacing>(),
     bind<"Dummy", ImGui::Dummy, ImVec2>(),
     bind<"Indent", ImGui::Indent, Default<float, 0>>(),
     bind<"Unindent", ImGui::Unindent, Default<float, 0>>(),
     bind<"BeginGroup", ImGui::BeginGroup>(),
     bind<"EndGroup", ImGui::EndGroup>(),
     bind<"AlignTextToFramePadding", ImGui::AlignTextToFramePadding>(),
     bind<"GetTextLineHeight", ImGui::GetTextLineHeight>(),
     bind<"GetTextLineHeightWithSpacing", ImGui::GetTextLineHeightWithSpacing>(),
     bind<"GetFrameHeight", ImGui::GetFrameHeight>(),
     bind<"GetFrameHeightWithSpacing", ImGui::GetFrameHeightWithSpacing>(),
     bind<"PushID", [](auto... args) { return ImGui::PushID(args...); }, Label>(),
     bind<"PushID_2", [](auto... args) { return ImGui::PushID(args...); }, Label, TextEnd>(),
     bind<"PushID_1", [](auto... args) { return ImGui::PushID(args...); }, int>(),
     bind<"PopID", ImGui::PopID>(),
     bind<"GetID", [](auto... args) { return ImGui::GetID(args...); }, Label>(),
     bind<"GetID_2", [](auto... args) { return ImGui::GetID(args...); }, Label, TextEnd>(),
     bind<"GetID_1", [](auto... args) { return ImGui::GetID(args...); }, int>(),
     bind<"TextUnformatted", ImGui::TextUnformatted, Label, TextEnd>(),
     bind<"Text", [](Label text) { ImGui::TextUnformatted(text); }, Label>(),
     bind<"TextColored", [](ImVec4 col, Label fmt) { return ImGui::TextColored(col, "%s", fmt); },
          ImVec4, Label>(),
     bind<"TextDisabled", [](Label fmt) { return ImGui::TextDisabled("%s", fmt); }, Label>(),
     bind<"TextWrapped", [](Label fmt) { return ImGui::TextWrapped("%s", fmt); }, Label>(),
     bind<"LabelText", [](Label label, Label fmt) { return ImGui::LabelText(label, "%s", fmt); },
          Label, Label>(),
     bind<"BulletText", [](Label fmt) { return ImGui::BulletText("%s", fmt); }, Label>(),
     bind<"SeparatorText", ImGui::SeparatorText, Label>(),
     bind<"Button", ImGui::Button, Label, Default<ImVec2, 0, 0>>(),
     bind<"SmallButton", ImGui::SmallButton, Label>(),
     bind<"InvisibleButton", ImGui::InvisibleButton, Label, ImVec2, Default<int, 0>>(),
     bind<"ArrowButton", ImGui::ArrowButton, Label, ImGuiDir>(),
     bind<"Checkbox", ImGui::Checkbox, Label, InOut<bool>>(),
     bind<"CheckboxFlags", [](auto... args) { return ImGui::CheckboxFlags(args...); }, Label,
          InOut<int>, int>(),
     bind<"CheckboxFlags_3", [](auto... args) { return ImGui::CheckboxFlags(args...); }, Label,
          InOut<unsigned>, unsigned>(),
     bind<"RadioButton", [](auto... args) { return ImGui::RadioButton(args...); }, Label, bool>(),
     bind<"RadioButton_3", [](auto... args) { return ImGui::RadioButton(args...); }, Label,
          InOut<int>, int>(),
     bind<"ProgressBar", ImGui::ProgressBar, float, Available, Default<Label>>(),
     bind<"Bullet", ImGui::Bullet>(),
     bind<"TextLink", ImGui::TextLink, Label>(),
     bind<"TextLinkOpenURL", ImGui::TextLinkOpenURL, Label, Default<Label>>(),
     bind<"Image", [](auto... args) { return ImGui::Image(args...); }, Texture, ImVec2,
          Default<ImVec2, 0, 0>, Default<ImVec2, 1, 1>>(),
     bind<"ImageWithBg", ImGui::ImageWithBg, Texture, ImVec2, Default<ImVec2, 0, 0>,
          Default<ImVec2, 1, 1>, Default<ImVec4, 0, 0, 0, 0>, Default<ImVec4, 1, 1, 1, 1>>(),
     bind<"ImageButton", ImGui::ImageButton, Label, Texture, ImVec2, Default<ImVec2, 0, 0>,
          Default<ImVec2, 1, 1>, Default<ImVec4, 0, 0, 0, 0>, Default<ImVec4, 1, 1, 1, 1>>(),
     bind<"BeginCombo", ImGui::BeginCombo, Label, Label, Default<int, 0>>(),
     bind<"EndCombo", ImGui::EndCombo>(),
     bind<"Combo", [](auto... args) { return ImGui::Combo(args...); }, Label, InOut<int>,
          ComboItems, Default<int, -1>>(),
     bind<"DragFloat", ImGui::DragFloat, Label, InOut<float>, Default<float, 1>, Default<float, 0>,
          Default<float, 0>, FloatFormat, Default<int, 0>>(),
     bind<"DragFloatRange2", ImGui::DragFloatRange2, Label, InOut<float>, InOut<float>,
          Default<float, 1>, Default<float, 0>, Default<float, 0>, FloatFormat,
          OptionalFormat<FloatFormat>, Default<int, 0>>(),
     bind<"DragInt", ImGui::DragInt, Label, InOut<int>, Default<float, 1>, Default<int, 0>,
          Default<int, 0>, IntFormat, Default<int, 0>>(),
     bind<"DragIntRange2", ImGui::DragIntRange2, Label, InOut<int>, InOut<int>, Default<float, 1>,
          Default<int, 0>, Default<int, 0>, IntFormat, OptionalFormat<IntFormat>,
          Default<int, 0>>(),
     bind<"SliderFloat", ImGui::SliderFloat, Label, InOut<float>, float, float, FloatFormat,
          Default<int, 0>>(),
     bind<"SliderAngle", ImGui::SliderAngle, Label, InOut<float>, Default<float, -360>,
          Default<float, 360>, FloatFormat, Default<int, 0>>(),
     bind<"SliderInt", ImGui::SliderInt, Label, InOut<int>, int, int, IntFormat, Default<int, 0>>(),
     bind<"VSliderFloat", ImGui::VSliderFloat, Label, ImVec2, InOut<float>, float, float,
          FloatFormat, Default<int, 0>>(),
     bind<"VSliderInt", ImGui::VSliderInt, Label, ImVec2, InOut<int>, int, int, IntFormat,
          Default<int, 0>>(),
     bind<"InputFloat", ImGui::InputFloat, Label, InOut<float>, Default<float, 0>,
          Default<float, 0>, FloatFormat, Default<int, 0>>(),
     bind<"InputInt", ImGui::InputInt, Label, InOut<int>, Default<int, 1>, Default<int, 100>,
          Default<int, 0>>(),
     bind<"ColorButton", ImGui::ColorButton, Label, ImVec4, Default<int, 0>,
          Default<ImVec2, 0, 0>>(),
     bind<"SetColorEditOptions", ImGui::SetColorEditOptions, int>(),
     bind<"TreeNode", [](auto... args) { return ImGui::TreeNode(args...); }, Label>(),
     bind<"TreeNode_3", [](Label strId, Label fmt) { return ImGui::TreeNode(strId, "%s", fmt); },
          Label, Label>(),
     bind<"TreeNodeEx", [](auto... args) { return ImGui::TreeNodeEx(args...); }, Label,
          Default<int, 0>>(),
     bind<"TreeNodeEx_4",
          [](Label strId, int flags, Label fmt) {
              return ImGui::TreeNodeEx(strId, flags, "%s", fmt);
          },
          Label, int, Label>(),
     bind<"TreePush", [](auto... args) { return ImGui::TreePush(args...); }, Label>(),
     bind<"TreePop", ImGui::TreePop>(),
     bind<"GetTreeNodeToLabelSpacing", ImGui::GetTreeNodeToLabelSpacing>(),
     bind<"CollapsingHeader", [](auto... args) { return ImGui::CollapsingHeader(args...); }, Label,
          Default<int, 0>>(),
     bind<"CollapsingHeader_3", [](auto... args) { return ImGui::CollapsingHeader(args...); },
          Label, InOut<bool>, Default<int, 0>>(),
     bind<"SetNextItemOpen", ImGui::SetNextItemOpen, bool, Default<int, 0>>(),
     bind<"SetNextItemStorageID", ImGui::SetNextItemStorageID, unsigned>(),
     bind<"Selectable", [](auto... args) { return ImGui::Selectable(args...); }, Label,
          Default<bool, false>, Default<int, 0>, Default<ImVec2, 0, 0>>(),
     bind<"Selectable_4", [](auto... args) { return ImGui::Selectable(args...); }, Label,
          InOut<bool>, Default<int, 0>, Default<ImVec2, 0, 0>>(),
     bind<"IsItemToggledSelection", ImGui::IsItemToggledSelection>(),
     bind<"BeginListBox", ImGui::BeginListBox, Label, Default<ImVec2, 0, 0>>(),
     bind<"EndListBox", ImGui::EndListBox>(),
     bind<"Value", [](auto... args) { return ImGui::Value(args...); }, Label, bool>(),
     bind<"Value_2", [](auto... args) { return ImGui::Value(args...); }, Label, int>(),
     bind<"Value_2_2", [](auto... args) { return ImGui::Value(args...); }, Label, unsigned>(),
     bind<"Value_3", [](auto... args) { return ImGui::Value(args...); }, Label, float,
          OptionalFormat<FloatFormat>>(),
     bind<"BeginMenuBar", ImGui::BeginMenuBar>(),
     bind<"EndMenuBar", ImGui::EndMenuBar>(),
     bind<"BeginMainMenuBar", ImGui::BeginMainMenuBar>(),
     bind<"EndMainMenuBar", ImGui::EndMainMenuBar>(),
     bind<"BeginMenu", ImGui::BeginMenu, Label, Default<bool, true>>(),
     bind<"EndMenu", ImGui::EndMenu>(),
     bind<"MenuItem", [](auto... args) { return ImGui::MenuItem(args...); }, Label, Default<Label>,
          Default<bool, false>, Default<bool, true>>(),
     bind<"MenuItem_4", [](auto... args) { return ImGui::MenuItem(args...); }, Label, Label,
          InOut<bool>, Default<bool, true>>(),
     bind<"BeginTooltip", ImGui::BeginTooltip>(),
     bind<"EndTooltip", ImGui::EndTooltip>(),
     bind<"SetTooltip", [](Label fmt) { return ImGui::SetTooltip("%s", fmt); }, Label>(),
     bind<"BeginItemTooltip", ImGui::BeginItemTooltip>(),
     bind<"SetItemTooltip", [](Label fmt) { return ImGui::SetItemTooltip("%s", fmt); }, Label>(),
     bind<"BeginPopup", ImGui::BeginPopup, Label, Default<int, 0>>(),
     bind<"BeginPopupModal", ImGui::BeginPopupModal, Label, Open, Default<int, 0>>(),
     bind<"EndPopup", ImGui::EndPopup>(),
     bind<"OpenPopup", [](auto... args) { return ImGui::OpenPopup(args...); }, Label,
          Default<int, 0>>(),
     bind<"OpenPopup_2", [](auto... args) { return ImGui::OpenPopup(args...); }, unsigned,
          Default<int, 0>>(),
     bind<"OpenPopupOnItemClick", ImGui::OpenPopupOnItemClick, Default<Label>, Default<int, 1>>(),
     bind<"CloseCurrentPopup", ImGui::CloseCurrentPopup>(),
     bind<"BeginPopupContextItem", ImGui::BeginPopupContextItem, Default<Label>, Default<int, 1>>(),
     bind<"BeginPopupContextWindow", ImGui::BeginPopupContextWindow, Default<Label>,
          Default<int, 1>>(),
     bind<"BeginPopupContextVoid", ImGui::BeginPopupContextVoid, Default<Label>, Default<int, 1>>(),
     bind<"IsPopupOpen", ImGui::IsPopupOpen, Label, Default<int, 0>>(),
     bind<"BeginTable", ImGui::BeginTable, Label, int, Default<int, 0>, Default<ImVec2, 0, 0>,
          Default<float, 0>>(),
     bind<"EndTable", ImGui::EndTable>(),
     bind<"TableNextRow", ImGui::TableNextRow, Default<int, 0>, Default<float, 0>>(),
     bind<"TableNextColumn", ImGui::TableNextColumn>(),
     bind<"TableSetColumnIndex", ImGui::TableSetColumnIndex, int>(),
     bind<"TableSetupColumn", ImGui::TableSetupColumn, Label, Default<int, 0>, Default<float, 0>,
          unsigned>(),
     bind<"TableSetupScrollFreeze", ImGui::TableSetupScrollFreeze, int, int>(),
     bind<"TableHeader", ImGui::TableHeader, Label>(),
     bind<"TableHeadersRow", ImGui::TableHeadersRow>(),
     bind<"TableAngledHeadersRow", ImGui::TableAngledHeadersRow>(),
     bind<"TableGetColumnCount", ImGui::TableGetColumnCount>(),
     bind<"TableGetColumnIndex", ImGui::TableGetColumnIndex>(),
     bind<"TableGetRowIndex", ImGui::TableGetRowIndex>(),
     bind<"TableGetColumnName", ImGui::TableGetColumnName, Default<int, -1>>(),
     bind<"TableGetColumnFlags", ImGui::TableGetColumnFlags, Default<int, -1>>(),
     bind<"TableSetColumnEnabled", ImGui::TableSetColumnEnabled, int, bool>(),
     bind<"TableGetHoveredColumn", ImGui::TableGetHoveredColumn>(),
     bind<"TableSetBgColor", ImGui::TableSetBgColor, int, unsigned, Default<int, -1>>(),
     bind<"Columns", ImGui::Columns, Default<int, 1>, Default<Label>, Default<bool, true>>(),
     bind<"NextColumn", ImGui::NextColumn>(),
     bind<"GetColumnIndex", ImGui::GetColumnIndex>(),
     bind<"GetColumnWidth", ImGui::GetColumnWidth, Default<int, -1>>(),
     bind<"SetColumnWidth", ImGui::SetColumnWidth, int, float>(),
     bind<"GetColumnOffset", ImGui::GetColumnOffset, Default<int, -1>>(),
     bind<"SetColumnOffset", ImGui::SetColumnOffset, int, float>(),
     bind<"GetColumnsCount", ImGui::GetColumnsCount>(),
     bind<"BeginTabBar", ImGui::BeginTabBar, Label, Default<int, 0>>(),
     bind<"EndTabBar", ImGui::EndTabBar>(),
     bind<"BeginTabItem", ImGui::BeginTabItem, Label, Open, Default<int, 0>>(),
     bind<"EndTabItem", ImGui::EndTabItem>(),
     bind<"TabItemButton", ImGui::TabItemButton, Label, Default<int, 0>>(),
     bind<"SetTabItemClosed", ImGui::SetTabItemClosed, Label>(),
     bind<"LogToTTY", ImGui::LogToTTY, Default<int, -1>>(),
     bind<"LogToFile", ImGui::LogToFile, Default<int, -1>, Default<Label>>(),
     bind<"LogToClipboard", ImGui::LogToClipboard, Default<int, -1>>(),
     bind<"LogFinish", ImGui::LogFinish>(),
     bind<"LogButtons", ImGui::LogButtons>(),
     bind<"LogText", [](Label fmt) { return ImGui::LogText("%s", fmt); }, Label>(),
     bind<"BeginDragDropSource", ImGui::BeginDragDropSource, Default<int, 0>>(),
     bind<"EndDragDropSource", ImGui::EndDragDropSource>(),
     bind<"BeginDragDropTarget", ImGui::BeginDragDropTarget>(),
     bind<"EndDragDropTarget", ImGui::EndDragDropTarget>(),
     bind<"BeginDisabled", ImGui::BeginDisabled, Default<bool, true>>(),
     bind<"EndDisabled", ImGui::EndDisabled>(),
     bind<"PushClipRect", ImGui::PushClipRect, ImVec2, ImVec2, bool>(),
     bind<"PopClipRect", ImGui::PopClipRect>(),
     bind<"SetItemDefaultFocus", ImGui::SetItemDefaultFocus>(),
     bind<"SetKeyboardFocusHere", ImGui::SetKeyboardFocusHere, Default<int, 0>>(),
     bind<"SetNavCursorVisible", ImGui::SetNavCursorVisible, bool>(),
     bind<"SetNextItemAllowOverlap", ImGui::SetNextItemAllowOverlap>(),
     bind<"IsItemHovered", ImGui::IsItemHovered, Default<int, 0>>(),
     bind<"IsItemActive", ImGui::IsItemActive>(),
     bind<"IsItemFocused", ImGui::IsItemFocused>(),
     bind<"IsItemClicked", ImGui::IsItemClicked, Default<int, 0>>(),
     bind<"IsItemVisible", ImGui::IsItemVisible>(),
     bind<"IsItemEdited", ImGui::IsItemEdited>(),
     bind<"IsItemActivated", ImGui::IsItemActivated>(),
     bind<"IsItemDeactivated", ImGui::IsItemDeactivated>(),
     bind<"IsItemDeactivatedAfterEdit", ImGui::IsItemDeactivatedAfterEdit>(),
     bind<"IsItemToggledOpen", ImGui::IsItemToggledOpen>(),
     bind<"IsAnyItemHovered", ImGui::IsAnyItemHovered>(),
     bind<"IsAnyItemActive", ImGui::IsAnyItemActive>(),
     bind<"IsAnyItemFocused", ImGui::IsAnyItemFocused>(),
     bind<"GetItemID", ImGui::GetItemID>(),
     bind<"GetItemRectMin", ImGui::GetItemRectMin>(),
     bind<"GetItemRectMax", ImGui::GetItemRectMax>(),
     bind<"GetItemRectSize", ImGui::GetItemRectSize>(),
     bind<"IsRectVisible", [](auto... args) { return ImGui::IsRectVisible(args...); }, ImVec2>(),
     bind<"IsRectVisible_2", [](auto... args) { return ImGui::IsRectVisible(args...); }, ImVec2,
          ImVec2>(),
     bind<"GetTime", ImGui::GetTime>(),
     bind<"GetFrameCount", ImGui::GetFrameCount>(),
     bind<"GetStyleColorName", ImGui::GetStyleColorName, int>(),
     bind<"CalcTextSize", ImGui::CalcTextSize, Label, TextEnd, Default<bool, false>,
          Default<float, -1>>(),
     bind<"ColorConvertU32ToFloat4", ImGui::ColorConvertU32ToFloat4, unsigned>(),
     bind<"ColorConvertFloat4ToU32", ImGui::ColorConvertFloat4ToU32, ImVec4>(),
     bind<"IsKeyDown", ImGui::IsKeyDown, ImGuiKey>(),
     bind<"IsKeyPressed", ImGui::IsKeyPressed, ImGuiKey, Default<bool, true>>(),
     bind<"IsKeyReleased", ImGui::IsKeyReleased, ImGuiKey>(),
     bind<"GetKeyPressedAmount", ImGui::GetKeyPressedAmount, ImGuiKey, float, float>(),
     bind<"GetKeyName", ImGui::GetKeyName, ImGuiKey>(),
     bind<"SetNextFrameWantCaptureKeyboard", ImGui::SetNextFrameWantCaptureKeyboard, bool>(),
     bind<"SetItemKeyOwner", ImGui::SetItemKeyOwner, ImGuiKey>(),
     bind<"IsMouseDown", ImGui::IsMouseDown, int>(),
     bind<"IsMouseClicked", ImGui::IsMouseClicked, int, Default<bool, false>>(),
     bind<"IsMouseReleased", ImGui::IsMouseReleased, int>(),
     bind<"IsMouseDoubleClicked", ImGui::IsMouseDoubleClicked, int>(),
     bind<"IsMouseReleasedWithDelay", ImGui::IsMouseReleasedWithDelay, int, float>(),
     bind<"GetMouseClickedCount", ImGui::GetMouseClickedCount, int>(),
     bind<"IsMouseHoveringRect", ImGui::IsMouseHoveringRect, ImVec2, ImVec2, Default<bool, true>>(),
     bind<"IsAnyMouseDown", ImGui::IsAnyMouseDown>(),
     bind<"GetMousePos", ImGui::GetMousePos>(),
     bind<"GetMousePosOnOpeningCurrentPopup", ImGui::GetMousePosOnOpeningCurrentPopup>(),
     bind<"IsMouseDragging", ImGui::IsMouseDragging, int, Default<float, -1>>(),
     bind<"GetMouseDragDelta", ImGui::GetMouseDragDelta, Default<int, 0>, Default<float, -1>>(),
     bind<"ResetMouseDragDelta", ImGui::ResetMouseDragDelta, Default<int, 0>>(),
     bind<"GetMouseCursor", ImGui::GetMouseCursor>(),
     bind<"SetMouseCursor", ImGui::SetMouseCursor, int>(),
     bind<"SetNextFrameWantCaptureMouse", ImGui::SetNextFrameWantCaptureMouse, bool>(),
     bind<"GetClipboardText", ImGui::GetClipboardText>(),
     bind<"SetClipboardText", ImGui::SetClipboardText, Label>(),
     bind<"LoadIniSettingsFromDisk", ImGui::LoadIniSettingsFromDisk, Label>(),
     bind<"SaveIniSettingsToDisk", ImGui::SaveIniSettingsToDisk, Label>(),
     bind<"DebugTextEncoding", ImGui::DebugTextEncoding, Label>(),
     bind<"DebugFlashStyleColor", ImGui::DebugFlashStyleColor, int>(),
     bind<"DebugStartItemPicker", ImGui::DebugStartItemPicker>(),
     bind<"DebugLog", [](Label fmt) { return ImGui::DebugLog("%s", fmt); }, Label>(),
     bind<"DrawList_PushClipRect", &ImDrawList::PushClipRect, ImVec2, ImVec2,
          Default<bool, false>>(),
     bind<"DrawList_PushClipRectFullScreen", &ImDrawList::PushClipRectFullScreen>(),
     bind<"DrawList_PopClipRect", &ImDrawList::PopClipRect>(),
     bind<"DrawList_PushTexture", &ImDrawList::PushTexture, Texture>(),
     bind<"DrawList_PopTexture", &ImDrawList::PopTexture>(),
     bind_stroke<"DrawList_AddLine", &ImDrawList::AddLine, ImVec2, ImVec2, unsigned,
                 Default<float, 1>>(),
     bind<"DrawList_AddRectFilledMultiColor", &ImDrawList::AddRectFilledMultiColor, ImVec2, ImVec2,
          unsigned, unsigned, unsigned, unsigned>(),
     bind_stroke<"DrawList_AddQuad", &ImDrawList::AddQuad, ImVec2, ImVec2, ImVec2, ImVec2,
                 unsigned, Default<float, 1>>(),
     bind<"DrawList_AddQuadFilled", &ImDrawList::AddQuadFilled, ImVec2, ImVec2, ImVec2, ImVec2,
          unsigned>(),
     bind_stroke<"DrawList_AddTriangle", &ImDrawList::AddTriangle, ImVec2, ImVec2, ImVec2,
                 unsigned, Default<float, 1>>(),
     bind<"DrawList_AddTriangleFilled", &ImDrawList::AddTriangleFilled, ImVec2, ImVec2, ImVec2,
          unsigned>(),
     bind_stroke<"DrawList_AddCircle", &ImDrawList::AddCircle, ImVec2, float, unsigned,
                 AutoSegments, Default<float, 1>>(),
     bind<"DrawList_AddCircleFilled", &ImDrawList::AddCircleFilled, ImVec2, float, unsigned,
          AutoSegments>(),
     bind_stroke<"DrawList_AddNgon", &ImDrawList::AddNgon, ImVec2, float, unsigned, Segments,
                 Default<float, 1>>(),
     bind<"DrawList_AddNgonFilled", &ImDrawList::AddNgonFilled, ImVec2, float, unsigned,
          Segments>(),
     bind_stroke<"DrawList_AddEllipse", &ImDrawList::AddEllipse, ImVec2, ImVec2, unsigned,
                 Default<float, 0>, AutoSegments, Default<float, 1>>(),
     bind<"DrawList_AddEllipseFilled", &ImDrawList::AddEllipseFilled, ImVec2, ImVec2, unsigned,
          Default<float, 0>, AutoSegments>(),
     bind<"DrawList_AddText", [](ImDrawList& list, auto... args) { list.AddText(args...); }, ImVec2,
          unsigned, Label, TextEnd>(),
     bind_stroke<"DrawList_AddBezierCubic", &ImDrawList::AddBezierCubic, ImVec2, ImVec2, ImVec2,
                 ImVec2, unsigned, float, AutoSegments>(),
     bind_stroke<"DrawList_AddBezierQuadratic", &ImDrawList::AddBezierQuadratic, ImVec2, ImVec2,
                 ImVec2, unsigned, float, AutoSegments>(),
     bind<"DrawList_AddImage", &ImDrawList::AddImage, Texture, ImVec2, ImVec2,
          Default<ImVec2, 0, 0>, Default<ImVec2, 1, 1>, unsigned>(),
     bind<"DrawList_AddImageQuad", &ImDrawList::AddImageQuad, Texture, ImVec2, ImVec2, ImVec2,
          ImVec2, Default<ImVec2, 0, 0>, Default<ImVec2, 1, 0>, Default<ImVec2, 1, 1>,
          Default<ImVec2, 0, 1>, unsigned>(),
     bind<"DrawList_PathArcTo", &ImDrawList::PathArcTo, ImVec2, float, float, float,
          AutoSegments>(),
     bind<"DrawList_PathArcToFast", &ImDrawList::PathArcToFast, ImVec2, float, ArcSample,
          ArcSample>(),
     bind<"DrawList_PathEllipticalArcTo", &ImDrawList::PathEllipticalArcTo, ImVec2, ImVec2, float,
          float, float, AutoSegments>(),
     bind<"DrawList_PathBezierCubicCurveTo", &ImDrawList::PathBezierCubicCurveTo, ImVec2, ImVec2,
          ImVec2, AutoSegments>(),
     bind<"DrawList_PathBezierQuadraticCurveTo", &ImDrawList::PathBezierQuadraticCurveTo, ImVec2,
          ImVec2, AutoSegments>(),
     bind<"DrawList_AddDrawCmd", &ImDrawList::AddDrawCmd>(),
     bind<"DrawList_PrimReserve", &ImDrawList::PrimReserve, int, int>(),
     bind<"DrawList_PrimUnreserve", &ImDrawList::PrimUnreserve, int, int>(),
     bind<"DrawList_PrimRect", &ImDrawList::PrimRect, ImVec2, ImVec2, unsigned>(),
     bind<"DrawList_PrimRectUV", &ImDrawList::PrimRectUV, ImVec2, ImVec2, ImVec2, ImVec2,
          unsigned>(),
     bind<"DrawList_PrimQuadUV", &ImDrawList::PrimQuadUV, ImVec2, ImVec2, ImVec2, ImVec2, ImVec2,
          ImVec2, ImVec2, ImVec2, unsigned>(),
     bind<"DrawList__ResetForNewFrame", &ImDrawList::_ResetForNewFrame>(),
     bind<"DrawList__ClearFreeMemory", &ImDrawList::_ClearFreeMemory>(),
     bind<"DrawList__PopUnusedDrawCmd", &ImDrawList::_PopUnusedDrawCmd>(),
     bind<"DrawList__TryMergeDrawCmds", &ImDrawList::_TryMergeDrawCmds>(),
     bind<"DrawList__OnChangedClipRect", &ImDrawList::_OnChangedClipRect>(),
     bind<"DrawList__OnChangedVtxOffset", &ImDrawList::_OnChangedVtxOffset>(),
     bind<"DrawList__PathArcToFastEx", &ImDrawList::_PathArcToFastEx, ImVec2, float, ArcSample,
          ArcSample, Segments>(),
     bind<"DrawList__PathArcToN", &ImDrawList::_PathArcToN, ImVec2, float, float, float,
          Segments>(),
     {nullptr, nullptr}};
}  // namespace
}  // namespace Star::imgui

namespace Star {
int install_imgui_bindings(lua_State* state) {
    lua_createtable(state, 0, static_cast<int>(std::size(imgui::BINDINGS)));
    luaL_setfuncs(state, imgui::BINDINGS, 0);
    imgui::install_constants(state);
    lua_setfield(state, 1, "imgui");
    return 0;
}
}  // namespace Star
