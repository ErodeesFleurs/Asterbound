module;
import std;
import star.format;
import star.lua;

namespace Star {
class Root;
class LuaCallbacks;
class WorldCamera;
}  // namespace Star

export module star.camera_lua_bindings;

export namespace Star { namespace lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException> make_camera_callbacks(Root& root,
                                                                               WorldCamera& camera);
}}  // namespace Star::lua_bindings
