module;
import std;
import star.string;
import star.lua;
import star.random;
import star.logging;
import star.format;

namespace Star { namespace lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_utility_callbacks(RandomService& random, Logger& logger, LogMap& logMap);

[[nodiscard]] std::expected<String, StarException> format_lua(String const& format,
                                                              std::span<LuaValue const> args);
}}  // namespace Star::lua_bindings

export module star.utility_lua_bindings;

export namespace Star::lua_bindings {
using ::Star::lua_bindings::make_utility_callbacks;
using ::Star::lua_bindings::format_lua;
}  // namespace Star::lua_bindings
