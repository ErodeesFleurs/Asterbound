module;
import std;
import star.format;
import star.lua;

namespace Star {
class World;
class SpatialLogger;
namespace lua_bindings {
// The script domain's debug sink and the target world must outlive the callbacks.
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_world_thread_callbacks(SpatialLogger& debug, World& world);
[[nodiscard]] std::expected<LuaCallbacks, StarException> make_world_callbacks(SpatialLogger& debug,
                                                                              World& world);
// Extend the thread-safe base for the main world context only.
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_world_callbacks(World& world, LuaCallbacks callbacks);
}  // namespace lua_bindings
}  // namespace Star

export module star.world_lua_bindings;

export namespace Star::lua_bindings {
using ::Star::lua_bindings::make_world_thread_callbacks;
using ::Star::lua_bindings::make_world_callbacks;
}  // namespace Star::lua_bindings
