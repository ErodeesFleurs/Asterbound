module;
import std;
import star.format;
import star.json;
import star.string;
import star.lua;
import star.widget;
import star.gui_context;
import star.gui_reader;

namespace Star {

class Widget;
class CanvasWidget;

// Keep the native surface owned, but retire its script access with its issuer.
struct LuaCanvas {
    std::shared_ptr<CanvasWidget> canvas;
    std::stop_token lifetime;
    std::stop_token hostLifetime;
    std::optional<std::weak_ptr<Widget>> owner;
};

template <>
struct LuaConverter<LuaCanvas> : LuaUserDataConverter<LuaCanvas> {};

template <>
struct LuaUserDataMethods<LuaCanvas> {
    [[nodiscard]] static std::expected<LuaMethods<LuaCanvas>, StarException> make();
};

namespace lua_bindings {
[[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
add_widget(Widget& parent, GuiReader& reader, Json const& config,
           std::optional<String> const& name);

[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_widget_callbacks(GuiContext& context, Widget& parentWidget,
                      std::shared_ptr<GuiReader> reader = {});
}  // namespace lua_bindings

}  // namespace Star

export module star.widget_lua_bindings;

export namespace Star {
template <>
struct LuaConverter<LuaCanvas>;

template <>
struct LuaUserDataMethods<LuaCanvas>;

using ::Star::CanvasWidget;
using ::Star::LuaCanvas;
using ::Star::LuaConverter;
using ::Star::LuaUserDataMethods;
using ::Star::Widget;
}  // namespace Star

export namespace Star::lua_bindings {
using ::Star::lua_bindings::add_widget;
using ::Star::lua_bindings::make_widget_callbacks;
}  // namespace Star::lua_bindings
