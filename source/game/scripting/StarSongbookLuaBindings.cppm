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

    if (auto registration =
            callbacks.register_callback_with_signature<
                void, Json, String>("play",
                                    [&songbook](Json const& song, String const& time_source) {
                                        return songbook.play(song, time_source);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                void, String, Vec2F>("keepAlive",
                                     [&songbook](String const& instrument, Vec2F const& position) {
                                         return songbook.keep_alive(instrument, position);
                                     });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<void>("stop",
                                                             [&songbook]() {
                                                                 return songbook.stop();
                                                             });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<bool>("active",
                                                             [&songbook]() {
                                                                 return songbook.active();
                                                             });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::optional<String>>("band", [&songbook]() { return songbook.time_source(); });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<std::optional<String>>("instrument",
                                                                              [&songbook]() {
                                                                                  return songbook
                                                                                      .instrument();
                                                                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<bool>("instrumentPlaying",
                                                             [&songbook]() {
                                                                 return songbook
                                                                     .instrument_playing();
                                                             });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<Json>("song",
                                                             [&songbook]() {
                                                                 return songbook.song();
                                                             });
        !registration)
        return std::unexpected(std::move(registration.error()));

    return callbacks;
}

}  // namespace Star
