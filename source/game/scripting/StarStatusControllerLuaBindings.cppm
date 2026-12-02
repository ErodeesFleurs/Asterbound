module;
import std;
import star.format;
import star.lua;

namespace Star {
class LuaCallbacks;
class StatusController;
}  // namespace Star

export module star.status_controller_lua_bindings;

export namespace Star::LuaBindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_status_controller_callbacks(StatusController& stat_controller);
}
