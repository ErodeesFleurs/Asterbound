module;
import std;
import star.vector;
import star.json;
import star.lua;
import star.string;
import star.list;
import star.lua_converters;
import star.bi_map;
import star.format;
import star.game_types;
import star.thread;
import star.data_stream_devices;
import star.input_event;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
struct OpusDecoder;
struct OpusEncoder;
import star.voice;

module star.voice_lua_bindings;

namespace Star {

using SpeakerId = Voice::SpeakerId;
std::expected<LuaCallbacks, StarException> lua_bindings::make_voice_callbacks(Voice& voice) {
    LuaCallbacks callbacks;
    if (auto r = callbacks.register_callback("devices",
                                             [&voice]() { return voice.available_devices(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("getSettings", [&voice]() { return voice.save_json(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("mergeSettings",
                                             [&voice](Json const& settings) {
                                                 return voice.load_json(settings);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setSpeakerMuted",
                                        [&voice](SpeakerId id,
                                                 bool muted) -> std::expected<void, StarException> {
                                            auto speaker = voice.speaker(id);
                                            if (!speaker)
                                                return std::unexpected(std::move(speaker.error()));
                                            (*speaker)->muted = muted;
                                            return {};
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("speakerMuted",
                                        [&voice](
                                            SpeakerId id) -> std::expected<bool, StarException> {
                                            auto speaker = voice.speaker(id);
                                            if (!speaker)
                                                return std::unexpected(std::move(speaker.error()));
                                            return static_cast<bool>((*speaker)->muted);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setSpeakerVolume",
                                        [&voice](SpeakerId id, float volume)
                                            -> std::expected<void, StarException> {
                                            auto speaker = voice.speaker(id);
                                            if (!speaker)
                                                return std::unexpected(std::move(speaker.error()));
                                            (*speaker)->volume = volume;
                                            return {};
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("speakerVolume",
                                        [&voice](
                                            SpeakerId id) -> std::expected<float, StarException> {
                                            auto speaker = voice.speaker(id);
                                            if (!speaker)
                                                return std::unexpected(std::move(speaker.error()));
                                            return static_cast<float>((*speaker)->volume);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("speakerPosition",
                                        [&voice](
                                            SpeakerId id) -> std::expected<Vec2F, StarException> {
                                            auto speaker = voice.speaker(id);
                                            if (!speaker)
                                                return std::unexpected(std::move(speaker.error()));
                                            return (*speaker)->position;
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("speaker",
                                        [&voice](std::optional<SpeakerId> id)
                                            -> std::expected<Json, StarException> {
                                            if (!id)
                                                return voice.local_speaker()->to_json();
                                            auto speaker = voice.speaker(*id);
                                            if (!speaker)
                                                return std::unexpected(std::move(speaker.error()));
                                            return (*speaker)->to_json();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("speakers",
                                        [&voice](std::optional<bool> onlyPlaying) -> List<Json> {
                                            List<Json> list;
                                            for (auto& speaker :
                                                 voice.sorted_speakers(onlyPlaying.value_or(true)))
                                                list.push_back(speaker->to_json());
                                            return list;
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    return callbacks;
}

}  // namespace Star
