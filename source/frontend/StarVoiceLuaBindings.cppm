module;
import std;
import star.format;

namespace Star {
class LuaCallbacks;
class Voice;
}  // namespace Star

export module star.voice_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException> make_voice_callbacks(Voice& voice);
}
