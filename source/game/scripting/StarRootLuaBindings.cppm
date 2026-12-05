module;
import std;
import star.lua;
import star.format;

namespace Star {
class Root;
class ItemDatabase;
}  // namespace Star

export module star.root_lua_bindings;

export namespace Star::lua_bindings {
// Root and an optional ready builder catalog are borrowed by the callbacks.
// The override breaks ItemDatabase construction cycles and must outlive them.
[[nodiscard]] std::expected<LuaCallbacks, StarException> make_root_callbacks(
    Root& root,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = std::nullopt);
}  // namespace Star::lua_bindings
