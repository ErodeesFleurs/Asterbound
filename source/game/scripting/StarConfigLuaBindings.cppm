module;

import std;
import star.format;
import star.json;
import star.lua;

namespace Star {
class Json;
class String;
class LuaCallbacks;
}  // namespace Star

export module star.config_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException> make_config_callbacks(
    std::function<std::expected<Json, StarException>(String const&, Json const&)> getParameter);
}
