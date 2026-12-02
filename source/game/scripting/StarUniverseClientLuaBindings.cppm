module;
import std;
import star.format;

namespace Star {
class LuaCallbacks;
class UniverseClient;
class Root;
}  // namespace Star

export module star.universe_client_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_universe_client_thread_callbacks(Root& root,
                                      UniverseClient& universe);  // thread-safe callbacks
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_universe_client_callbacks(Root& root, UniverseClient& universe);  // non-thread-safe callbacks
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_client_character_callbacks(UniverseClient& universe,
                                std::stop_token lifetime = {});  // client logic owner only
}  // namespace Star::lua_bindings
