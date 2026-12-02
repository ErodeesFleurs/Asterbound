module;
import std;
import star.format;
import star.lua;

namespace Star {
class World;
class Root;
namespace lua_bindings {
// Requires the script domain's root and world; both must outlive the callbacks.
[[nodiscard]] std::expected<LuaCallbacks, StarException> makeWorldThreadCallbacks(Root& root,
                                                                                  World& world);
[[nodiscard]] std::expected<LuaCallbacks, StarException> makeWorldCallbacks(Root& root,
                                                                            World& world);
}  // namespace lua_bindings
}  // namespace Star

export module star.world_lua_bindings;

export namespace Star::lua_bindings {
using ::Star::lua_bindings::makeWorldThreadCallbacks;
using ::Star::lua_bindings::makeWorldCallbacks;
}  // namespace Star::lua_bindings
