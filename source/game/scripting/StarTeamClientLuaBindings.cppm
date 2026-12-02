module;
import std;
import star.format;
import star.lua;

namespace Star {
class LuaCallbacks;
class TeamClient;
}  // namespace Star

export module star.team_client_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_team_client_callbacks(TeamClient& teamClient);
}
