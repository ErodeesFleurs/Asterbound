module;
import std;
import star.format;
import star.lua;

namespace Star {
class LuaCallbacks;
class Entity;
}  // namespace Star

export module star.entity_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_entity_callbacks(Entity const& entity);
}
