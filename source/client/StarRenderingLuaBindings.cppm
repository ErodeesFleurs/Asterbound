module;
import std;
import star.format;

namespace Star {
class LuaCallbacks;
class ClientApplication;
class RootBase;
}  // namespace Star

export module star.rendering_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_rendering_callbacks(ClientApplication& app, RootBase& root);
}
