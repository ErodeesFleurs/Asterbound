module;
import std;
import star.format;
import star.lua;

namespace Star {
class LuaCallbacks;
class Input;
}  // namespace Star

export module star.input_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException> make_input_callbacks(Input& input);
}
