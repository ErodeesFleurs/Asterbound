module;
import std;
import star.format;

namespace Star {
class LuaCallbacks;
class MainInterface;
class UniverseClient;
}  // namespace Star

export module star.interface_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_interface_callbacks(MainInterface& mainInterface);
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_chat_callbacks(MainInterface& mainInterface, UniverseClient& client);
}  // namespace Star::lua_bindings
