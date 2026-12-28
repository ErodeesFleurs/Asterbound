module;
import std;
import star.format;
import star.string;
import star.json;
import star.thread;
import star.vector;
// Match existing consumers' include order for SIMD intrinsics used by xxhash.
import star.game_types;

import star.lua;
import star.lua_converters;

import star.songbook;

export module star.songbook_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_songbook_callbacks(Songbook& songbook);
}

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_songbook_callbacks(Songbook& songbook) {
    LuaCallbacks callbacks;

    auto registration =
        callbacks.register_all(bind_method<&Songbook::play>("play", songbook),
                               bind_method<&Songbook::keep_alive>("keepAlive", songbook),
                               bind_method<&Songbook::stop>("stop", songbook),
                               bind_method<&Songbook::active>("active", songbook),
                               bind_method<&Songbook::time_source>("band", songbook),
                               bind_method<&Songbook::instrument>("instrument", songbook),
                               bind_method<&Songbook::instrument_playing>("instrumentPlaying",
                                                                          songbook),
                               bind_method<&Songbook::song>("song", songbook));
    if (!registration)
        return std::unexpected(std::move(registration.error()));

    return callbacks;
}

}  // namespace Star
