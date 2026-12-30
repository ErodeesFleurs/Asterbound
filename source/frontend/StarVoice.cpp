#include <opus.h>
#include "SDL3/SDL.h"
import std;
import star.json;
import star.json_extra;
import star.bi_map;
import star.format;
import star.vector;
import star.game_types;
import star.thread;
import star.data_stream_devices;
import star.logging;
import star.audio;
import star.mixer;
import star.ordered_map;
import star.map;
import star.string;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.listener;

import star.byte_array;
import star.bytes;
import star.memory;
struct OpusDecoder;
struct OpusEncoder;
import star.voice;
import star.input_event;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

constexpr int VOICE_SAMPLE_RATE = 48000;
constexpr int VOICE_FRAME_SIZE = 960;

constexpr int VOICE_MAX_PACKET_SIZE = 3 * 1276;

constexpr std::uint16_t VOICE_VERSION = 1;

import star.math_common;
namespace Star {

namespace {
template <typename Sample>
Sample voice_sample(float value) {
    // Fast-math can discard floating NaN checks. Compare the unsigned
    // magnitude bits with the first positive value outside the PCM range.
    constexpr float LIMIT = -static_cast<float>(std::numeric_limits<Sample>::min());
    auto bits = std::bit_cast<std::uint32_t>(value);
    auto magnitude = bits & 0x7fffffffu;
    if (magnitude < std::bit_cast<std::uint32_t>(LIMIT))
        return static_cast<Sample>(value);
    if (magnitude > 0x7f800000u)
        return 0;
    return bits >> 31 ? std::numeric_limits<Sample>::min() : std::numeric_limits<Sample>::max();
}
}  // namespace

inline float get_audio_chunk_loudness(std::span<std::int16_t const> data, float volume) {
    if (data.empty())
        return 0.f;

    double rms = 0.;
    for (std::size_t i = 0; i != data.size(); ++i) {
        float sample = (static_cast<float>(data[i]) / 32767.f) * volume;
        rms += static_cast<double>(sample * sample);
    }

    float fRms = std::sqrtf(static_cast<float>(rms / static_cast<double>(data.size())));

    if (fRms > 0)
        return std::clamp<float>(20.f * std::log10f(fRms), -127.f, 0.f);
    else
        return -127.f;
}

float get_audio_loudness(std::span<std::int16_t const> data, float volume = 1.0f) {
    constexpr std::size_t CHUNK_SIZE = 50;

    float highest = -127.f;
    for (std::size_t i = 0; i < data.size(); i += CHUNK_SIZE) {
        float level =
            get_audio_chunk_loudness(data.subspan(i, std::min(CHUNK_SIZE, data.size() - i)),
                                     volume);
        if (level > highest)
            highest = level;
    }

    return highest;
}

class VoiceAudioStream {
public:
    // TODO: This should really be a ring buffer instead.
    std::queue<std::int16_t> samples;
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)>
        sdlAudioStreamMono{nullptr, SDL_DestroyAudioStream};
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)>
        sdlAudioStreamStereo{nullptr, SDL_DestroyAudioStream};
    std::mutex mutex;

    [[nodiscard]] static std::expected<std::shared_ptr<VoiceAudioStream>, StarException> create() {
        auto audio = std::make_shared<VoiceAudioStream>();
        SDL_AudioSpec srcSpec = {SDL_AUDIO_S16LE, 1, 48000};
        SDL_AudioSpec dstSpec = {SDL_AUDIO_S16, 1, 44100};
        audio->sdlAudioStreamMono.reset(SDL_CreateAudioStream(&srcSpec, &dstSpec));
        if (!audio->sdlAudioStreamMono)
            return std::unexpected(
                VoiceException::format("Could not create mono audio stream: {}", SDL_GetError()));
        srcSpec.channels = dstSpec.channels = 2;
        audio->sdlAudioStreamStereo.reset(SDL_CreateAudioStream(&srcSpec, &dstSpec));
        if (!audio->sdlAudioStreamStereo)
            return std::unexpected(
                VoiceException::format("Could not create stereo audio stream: {}", SDL_GetError()));
        return audio;
    }

    inline std::int16_t take() {
        std::int16_t sample = 0;
        if (!samples.empty()) {
            sample = samples.front();
            samples.pop();
        }
        return sample;
    }

    [[nodiscard]] std::expected<void, StarException>
    resample(std::span<std::int16_t const> in, std::vector<std::int16_t>& out, bool mono) {
        auto& stream = mono ? *sdlAudioStreamMono : *sdlAudioStreamStereo;
        if (!std::in_range<int>(in.size_bytes()))
            return std::unexpected(VoiceException("Voice input exceeds SDL buffer range"));
        if (!SDL_PutAudioStreamData(&stream, in.data(), static_cast<int>(in.size_bytes())))
            return std::unexpected(
                VoiceException::format("Could not resample voice data: {}", SDL_GetError()));
        int available = SDL_GetAudioStreamAvailable(&stream);
        if (available < 0)
            return std::unexpected(
                VoiceException::format("Could not inspect resampled voice data: {}",
                                       SDL_GetError()));
        out.resize(available / sizeof(std::int16_t));
        if (available) {
            int received = SDL_GetAudioStreamData(&stream, out.data(), available);
            if (received < 0)
                return std::unexpected(
                    VoiceException::format("Could not read resampled voice data: {}",
                                           SDL_GetError()));
            out.resize(received / sizeof(std::int16_t));
        }
        return {};
    }
};

Voice::Speaker::Speaker(SpeakerId id)
    : decoderMono(nullptr, opus_decoder_destroy),
      decoderStereo(nullptr, opus_decoder_destroy) {
    speakerId = id;
}

std::expected<std::shared_ptr<Voice::Speaker>, StarException> Voice::Speaker::create(SpeakerId id) {
    auto speaker = std::shared_ptr<Speaker>(new Speaker(id));
    auto mono = create_decoder(1);
    if (!mono)
        return std::unexpected(std::move(mono.error()));
    speaker->decoderMono = std::move(*mono);
    auto stereo = create_decoder(2);
    if (!stereo)
        return std::unexpected(std::move(stereo.error()));
    speaker->decoderStereo = std::move(*stereo);
    auto stream = VoiceAudioStream::create();
    if (!stream)
        return std::unexpected(std::move(stream.error()));
    speaker->audioStream = std::move(*stream);
    return speaker;
}

Json Voice::Speaker::to_json() const {
    return JsonObject{{"speakerId", speakerId},
                      {"entityId", entityId},
                      {"name", name},
                      {"playing", static_cast<bool>(playing)},
                      {"muted", static_cast<bool>(muted)},
                      {"decibels", static_cast<float>(decibelLevel)},
                      {"smoothDecibels", static_cast<float>(smoothDb)},
                      {"position", json_from_vec2f(position)}};
}

Voice::Voice(Root& root, std::shared_ptr<ApplicationController> appController)
    : root_(root),
      encoder_(nullptr, opus_encoder_destroy) {

    inputMode_ = VoiceInputMode::PushToTalk;
    channelMode_ = VoiceChannelMode::Mono;
    applicationController_ = std::move(appController);
}

std::expected<std::shared_ptr<Voice>, StarException>
Voice::create(Root& root, std::shared_ptr<ApplicationController> appController) {
    auto voice = std::shared_ptr<Voice>(new Voice(root, std::move(appController)));
    auto speaker = Speaker::create(voice->speakerId_);
    if (!speaker)
        return std::unexpected(std::move(speaker.error()));
    voice->clientSpeaker_ = std::move(*speaker);
    voice->threadStopSource_ = std::stop_source{};
    auto thread = Thread::invoke("Voice::thread", std::mem_fn(&Voice::run_capture_thread_),
                                 std::ref(*voice), voice->threadStopSource_.get_token());
    if (!thread)
        return std::unexpected(std::move(thread.error()));
    voice->thread_ = std::move(*thread);
    return voice;
}

Voice::~Voice() {
    // Detach and finish capture callbacks before stopping their consumer.
    close_device_();

    {
        std::lock_guard locker(captureMutex_);
        threadStopSource_.request_stop();
        threadCond_.notify_all();
    }

    if (thread_) {
        if (auto result = thread_.finish(); !result) {
            auto logged = root_.logger().error("Voice: Error finishing capture thread: {}",
                                               result.error().what());
            if (!logged)
                EmergencyLog::error("Voice: Error logging capture thread failure: {}",
                                    logged.error().what());
        }
        if (!thread_.is_finished())
            Star::fatal_error("Cannot destroy Voice with an unjoined capture thread", false);
    }
    if (nextSaveTime_ !=
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>{}) {
        if (auto result = save(); !result) {
            auto logged =
                root_.logger().error("Voice: Error saving settings: {}", result.error().what());
            if (!logged)
                EmergencyLog::error("Voice: Error logging save failure: {}", logged.error().what());
        }
    }
}

std::expected<void, StarException> Voice::init() {
    if (auto result = reset_encoder_(); !result)
        return result;
    if (should_enable_input_())
        return open_device_();
    return {};
}

template <typename T>
inline bool change(T& value, T newValue, bool& out) {
    bool changed = value != newValue;
    out |= changed;
    value = std::move(newValue);
    return changed;
}

std::expected<void, StarException> Voice::load_json(Json const& config, bool skipSave) {
    auto enabled = config.get<bool>("enabled", enabled_);
    if (!enabled)
        return std::unexpected(std::move(enabled.error()));
    auto inputEnabled = config.get<bool>("inputEnabled", inputEnabled_);
    if (!inputEnabled)
        return std::unexpected(std::move(inputEnabled.error()));
    auto deviceName = config.opt<String>("deviceName");
    if (!deviceName)
        return std::unexpected(std::move(deviceName.error()));
    auto threshold = config.get<float>("threshold", threshold_);
    if (!threshold)
        return std::unexpected(std::move(threshold.error()));
    auto inputVolume = config.get<float>("inputVolume", inputVolume_);
    if (!inputVolume)
        return std::unexpected(std::move(inputVolume.error()));
    auto outputVolume = config.get<float>("outputVolume", outputVolume_);
    if (!outputVolume)
        return std::unexpected(std::move(outputVolume.error()));
    auto loopback = config.get<bool>("loopback", loopback_);
    if (!loopback)
        return std::unexpected(std::move(loopback.error()));
    auto inputModeName = config.opt<String>("inputMode");
    if (!inputModeName)
        return std::unexpected(std::move(inputModeName.error()));
    auto channelModeName = config.opt<String>("channelMode");
    if (!channelModeName)
        return std::unexpected(std::move(channelModeName.error()));
    auto inputMode = inputMode_;
    if (*inputModeName) {
        auto parsed = enum_value<VOICE_INPUT_MODE_NAMES>(**inputModeName);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        inputMode = *parsed;
    }
    auto channelMode = channelMode_;
    if (*channelModeName) {
        auto parsed = enum_value<VOICE_CHANNEL_MODE_NAMES>(**channelModeName);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        channelMode = *parsed;
    }
    auto bitrate = config.opt("bitrate");
    if (!bitrate)
        return std::unexpected(std::move(bitrate.error()));
    unsigned newBitrate = bitrate_;
    if (*bitrate) {
        newBitrate = 0;
        if ((**bitrate).can_convert(Json::Type::Int)) {
            auto value = (**bitrate).as<std::uint64_t>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            newBitrate = std::clamp(static_cast<unsigned>(*value), 6000u, 510000u);
        }
    }
    bool changed = false;
    bool wasEnabled = should_enable_input_();
    enabled_ = *enabled;
    inputEnabled_ = *inputEnabled;
    bool shouldResetDevice = wasEnabled != should_enable_input_();
    changed |= shouldResetDevice;
    auto hasDeviceName = config.contains("deviceName");
    if (!hasDeviceName)
        return std::unexpected(std::move(hasDeviceName.error()));
    if (*hasDeviceName && change(deviceName_, std::move(*deviceName), changed))
        shouldResetDevice = true;
    outputAmplitude_ = perceptual_to_amplitude(outputVolume_ = *outputVolume);
    {
        std::lock_guard lock(captureMutex_);
        threshold_ = *threshold;
        inputAmplitude_ = perceptual_to_amplitude(inputVolume_ = *inputVolume);
        if (change(loopback_, *loopback, changed))
            clientSpeaker_->playing = false;
        if (change(inputMode_, inputMode, changed))
            lastInputTime_ = {};
    }
    bool shouldResetEncoder = change(bitrate_, newBitrate, changed);
    if (change(channelMode_, channelMode, changed)) {
        close_device_();
        shouldResetEncoder = shouldResetDevice = true;
    }
    // Startup loads preferences before init() creates the encoder and opens capture.
    if (encoder_ && shouldResetEncoder) {
        if (auto result = reset_encoder_(); !result)
            return result;
    }
    if (encoder_ && shouldResetDevice) {
        if (auto result = reset_device_(); !result)
            return result;
    }
    if (changed && !skipSave)
        schedule_save();
    return {};
}

Json Voice::save_json() const {
    return JsonObject{{"enabled", enabled_},
                      {"deviceName", deviceName_ ? Json(*deviceName_) : Json()},
                      {"inputEnabled", inputEnabled_},
                      {"threshold", threshold_},
                      {"inputVolume", inputVolume_},
                      {"outputVolume", outputVolume_},
                      {"inputMode", inputMode_ == VoiceInputMode::PushToTalk
                                        ? std::string_view("PushToTalk")
                                        : std::string_view("VoiceActivity")},
                      {"channelMode", channelMode_ == VoiceChannelMode::Mono
                                          ? std::string_view("Mono")
                                          : std::string_view("Stereo")},
                      {"loopback", loopback_},
                      {"version", 1}};
}

std::expected<void, StarException> Voice::save() const {
    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    return (*configuration)->set("voice", save_json());
}

void Voice::schedule_save() {
    if (nextSaveTime_ ==
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>{})
        nextSaveTime_ = std::chrono::time_point_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() + std::chrono::microseconds(500)) +
                        std::chrono::milliseconds(2000);
}

std::shared_ptr<Voice::Speaker> Voice::set_local_speaker(SpeakerId speakerId) {
    if (speakers_.contains(speakerId_))
        speakers_.remove(speakerId_);

    clientSpeaker_->speakerId = speakerId_ = speakerId;
    return speakers_.insert(speakerId_, clientSpeaker_).first->second;
}

std::shared_ptr<Voice::Speaker> Voice::local_speaker() {
    return clientSpeaker_;
}

std::expected<std::shared_ptr<Voice::Speaker>, StarException> Voice::speaker(SpeakerId speakerId) {
    if (speakerId_ == speakerId)
        return clientSpeaker_;
    if (auto speaker = speakers_.find_ref(speakerId))
        return speaker->get();
    auto created = Speaker::create(speakerId);
    if (!created)
        return created;
    return speakers_.emplace(speakerId, std::move(*created)).first->second;
}

HashMap<Voice::SpeakerId, std::shared_ptr<Voice::Speaker>>& Voice::speakers() {
    return speakers_;
}

List<std::shared_ptr<Voice::Speaker>> Voice::sorted_speakers(bool onlyPlaying) {
    List<std::shared_ptr<Speaker>> result;

    auto sorter = [](std::shared_ptr<Speaker> const& a, std::shared_ptr<Speaker> const& b) -> bool {
        if (a->lastPlayTime != b->lastPlayTime)
            return a->lastPlayTime < b->lastPlayTime;
        else
            return a->speakerId < b->speakerId;
    };

    // Keep the local speaker's capture timestamp stable throughout the sort.
    std::lock_guard lock(captureMutex_);
    for (auto&& p : speakers_) {
        if (!onlyPlaying || p.second->playing)
            result.insert_sorted(p.second, sorter);
    }

    return result;
}

void Voice::clear_speakers() {
    auto it = speakers_.begin();
    while (it != speakers_.end()) {
        if (it->second == clientSpeaker_)
            it = ++it;
        else
            it = speakers_.erase(it);
    }
}

void Voice::read_audio_data(std::span<std::uint8_t> stream) {
    std::lock_guard captureLock(captureMutex_);
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    bool active = encoder_ && encodedChunksLength_ < 2048 &&
                  (inputMode_ == VoiceInputMode::VoiceActivity || now < lastInputTime_);

    std::size_t sampleCount = stream.size() / sizeof(std::int16_t);
    // The application capture boundary supplies native signed 16-bit samples.
    std::span<std::int16_t const> samples(reinterpret_cast<std::int16_t const*>(stream.data()),
                                          sampleCount);

    if (active) {
        float decibels = get_audio_loudness(samples);

        if (inputMode_ == VoiceInputMode::VoiceActivity) {
            if (decibels > threshold_)
                lastThresholdTime_ = now;
            active = now - lastThresholdTime_ < std::chrono::milliseconds(50);
        }
    }

    clientSpeaker_->decibelLevel = get_audio_loudness(samples, inputAmplitude_);

    if (!loopback_) {
        if (active && !clientSpeaker_->playing)
            clientSpeaker_->lastPlayTime = now;

        clientSpeaker_->playing = active;
    }

    if (active) {
        auto data = std::make_unique_for_overwrite<std::int16_t[]>(sampleCount);
        std::memcpy(data.get(), stream.data(), sampleCount * sizeof(std::int16_t));
        capturedChunks_.emplace(std::move(data), sampleCount);
        capturedChunksFrames_ += sampleCount / deviceChannels_;
        if (capturedChunksFrames_ >= VOICE_FRAME_SIZE)
            threadCond_.notify_one();
    } else {
        clear_capture_();
    }
}

void Voice::mix(std::span<std::int16_t> buffer, std::size_t frameCount, unsigned channels) {
    std::size_t samples = frameCount * channels;
    auto& finalBuffer = mixFinalBuffer_;
    auto& speakerBuffer = mixSpeakerBuffer_;
    auto& sharedBuffer = mixSharedBuffer_;  // int32 to reduce clipping
    speakerBuffer.resize(samples);
    sharedBuffer.resize(samples);

    bool mix = false;
    {
        std::lock_guard lock(activeSpeakersMutex_);
        auto it = activeSpeakers_.begin();
        while (it != activeSpeakers_.end()) {
            std::shared_ptr<Speaker> const& speaker = *it;
            auto& audio = *speaker->audioStream;
            std::unique_lock audioLock(audio.mutex);
            if (speaker->playing && !audio.samples.empty()) {
                for (std::size_t i = 0; i != samples; ++i)
                    speakerBuffer[i] = audio.take();

                if (speaker != clientSpeaker_)
                    speaker->decibelLevel = get_audio_loudness(speakerBuffer);

                if (!speaker->muted) {
                    mix = true;

                    float volume = speaker->volume;
                    std::array<float, 2> levels;
                    {
                        std::lock_guard locker(speaker->mutex);
                        std::ranges::copy(speaker->channelVolumes, levels.begin());
                    }
                    for (std::size_t i = 0; i != samples; ++i)
                        sharedBuffer[i] = voice_sample<std::int32_t>(
                            static_cast<float>(sharedBuffer[i]) +
                            static_cast<float>(speakerBuffer[i]) * levels[i % 2] * volume);
                }
                ++it;
            } else {
                speaker->playing = false;
                if (speaker != clientSpeaker_)
                    speaker->decibelLevel = -96.0f;
                // After clear_speakers() this may drop the stream's last owner.
                audioLock.unlock();
                it = activeSpeakers_.erase(it);
            }
        }
    }

    if (mix) {
        finalBuffer.resize(sharedBuffer.size(), 0);

        float vol = outputAmplitude_;
        for (std::size_t i = 0; i != sharedBuffer.size(); ++i)
            finalBuffer[i] = voice_sample<std::int16_t>(static_cast<float>(sharedBuffer[i]) * vol);

        SDL_MixAudio(reinterpret_cast<Uint8*>(buffer.data()),
                     reinterpret_cast<Uint8 const*>(finalBuffer.data()), SDL_AUDIO_S16LE,
                     finalBuffer.size() * sizeof(std::int16_t), 1.0f);
        std::memset(sharedBuffer.data(), 0, sharedBuffer.size() * sizeof(std::int32_t));
    }
}

std::expected<void, StarException>
Voice::update(float, Mixer::PositionalAttenuationFunction positionalAttenuation) {
    for (auto&& entry : speakers_) {
        if (std::shared_ptr<Speaker>& speaker = entry.second) {
            Vec2F channelVolumes{1.0f, 1.0f};
            if (positionalAttenuation) {
                std::array<float, 2> attenuation{};
                if (auto result = positionalAttenuation(speaker->position, 1.0f, attenuation);
                    !result)
                    return result;
                channelVolumes = Vec2F{1.0f - attenuation[0], 1.0f - attenuation[1]};
            }
            {
                std::lock_guard locker(speaker->mutex);
                speaker->channelVolumes = channelVolumes;
            }
            auto& dbHistory = speaker->dbHistory;
            std::move_backward(dbHistory.begin(), std::prev(dbHistory.end()), dbHistory.end());
            dbHistory[0] = speaker->decibelLevel;
            float smoothDb = 0.0f;
            for (float decibels : dbHistory)
                smoothDb += decibels;

            speaker->smoothDb = smoothDb / dbHistory.size();
        }
    }

    if (nextSaveTime_ !=
            std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>{} &&
        std::chrono::time_point_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() + std::chrono::microseconds(500)) > nextSaveTime_) {
        nextSaveTime_ = {};
        if (auto result = save(); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> Voice::set_device_name(std::optional<String> deviceName) {
    if (deviceName_ == deviceName)
        return {};
    deviceName_ = std::move(deviceName);
    if (encoder_ && should_enable_input_())
        return reset_device_();
    return {};
}

StringList Voice::available_devices() {
    StringList list;
    if (!SDL_WasInit(SDL_INIT_AUDIO))
        return list;
    int numDevices;
    std::unique_ptr<SDL_AudioDeviceID, decltype(&SDL_free)> devices(SDL_GetAudioRecordingDevices(
                                                                        &numDevices),
                                                                    SDL_free);
    if (devices) {
        list.reserve(numDevices);
        for (auto device : std::span<SDL_AudioDeviceID const>(devices.get(), numDevices))
            if (auto name = SDL_GetAudioDeviceName(device))
                list.emplace_back(std::string_view(name));
    }
    list.sort();
    return list;
}

std::expected<int, StarException> Voice::send(DataStreamBuffer& out, std::size_t budget) {
    out.set_byte_order(ByteOrder::LittleEndian);
    if (auto result = out.write<std::uint16_t>(VOICE_VERSION); !result)
        return std::unexpected(std::move(result.error()));

    std::unique_lock encodeLock(encodeMutex_);

    if (encodedChunks_.empty())
        return 0;

    std::vector<ByteArray> encodedChunks = std::move(encodedChunks_);
    encodedChunksLength_ = 0;

    encodeLock.unlock();

    for (auto& chunk : encodedChunks) {
        if (auto result = out.write<std::uint32_t>(chunk.size()); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = out.write_bytes(chunk); !result)
            return std::unexpected(std::move(result.error()));
        if (budget && (budget -= std::min<std::size_t>(budget, chunk.size())) == 0)
            break;
    }

    lastSentTime_ = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (loopback_) {
        if (auto received = receive(clientSpeaker_, std::string_view(out.span())); !received)
            return std::unexpected(std::move(received.error()));
    }
    return 1;
}

std::expected<bool, StarException> Voice::receive(std::shared_ptr<Speaker> speaker,
                                                  std::string_view view) {
    if (!enabled_ || !speaker || view.empty())
        return false;

    auto decoded = decode_(speaker, view);
    if (!decoded) {
        if (auto logged =
                root_.logger().error("Voice: Error receiving voice data for speaker #{} ('{}'): {}",
                                     speaker->speakerId, speaker->name, decoded.error().what());
            !logged)
            return std::unexpected(std::move(logged.error()));
        return false;
    }
    return *decoded;
}

std::expected<bool, StarException> Voice::decode_(std::shared_ptr<Speaker> const& speaker,
                                                  std::string_view view) {
    DataStreamReader reader{std::span<char const>(view)};
    reader.set_byte_order(ByteOrder::LittleEndian);
    auto version = reader.read<std::uint16_t>();
    if (!version)
        return std::unexpected(std::move(version.error()));
    if (*version > VOICE_VERSION)
        return false;
    while (true) {
        auto atEnd = reader.at_end();
        if (!atEnd)
            return atEnd;
        if (*atEnd)
            break;
        auto opusLength = reader.read<std::uint32_t>();
        if (!opusLength)
            return std::unexpected(std::move(opusLength.error()));
        auto position = reader.pos();
        if (!position)
            return std::unexpected(std::move(position.error()));
        if (*position > reader.size() || *opusLength > reader.size() - *position)
            return std::unexpected(
                VoiceException("Opus packet length goes past end of buffer", false));
        auto packet = reader.span().subspan(*position, *opusLength);
        if (auto result = reader.seek(*opusLength, IOSeek::Relative); !result)
            return std::unexpected(std::move(result.error()));
        if (!*opusLength)
            return std::unexpected(VoiceException("Empty Opus packet", false));
        if (!std::in_range<opus_int32>(packet.size()))
            return std::unexpected(
                VoiceException("Opus packet exceeds decoder length range", false));
        auto packetLength = static_cast<opus_int32>(packet.size());
        int channels =
            opus_packet_get_nb_channels(reinterpret_cast<unsigned char const*>(packet.data()));
        if (channels == OPUS_INVALID_PACKET)
            continue;
        bool mono = channels == 1;
        OpusDecoder* decoder = mono ? speaker->decoderMono.get() : speaker->decoderStereo.get();
        int samples =
            opus_decoder_get_nb_samples(decoder,
                                        reinterpret_cast<unsigned char const*>(packet.data()),
                                        packetLength);
        if (samples < 0)
            return std::unexpected(
                VoiceException::format("Decoder error: {}", opus_strerror(samples)));

        decodeBuffer_.resize(samples * static_cast<std::size_t>(channels));

        int decodedSamples =
            opus_decode(decoder, reinterpret_cast<unsigned char const*>(packet.data()),
                        packetLength, decodeBuffer_.data(), samples, 0);
        if (decodedSamples < 0)
            return std::unexpected(
                VoiceException::format("Decoder error: {}", opus_strerror(decodedSamples)));
        if (!decodedSamples)
            return true;
        if (auto resampled =
                speaker->audioStream->resample(std::span<std::int16_t const>(decodeBuffer_)
                                                   .first(static_cast<std::size_t>(decodedSamples) *
                                                          channels),
                                               resampleBuffer_, mono);
            !resampled)
            return std::unexpected(std::move(resampled.error()));

        {
            std::lock_guard lock(speaker->audioStream->mutex);
            auto& samples = speaker->audioStream->samples;

            auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() + std::chrono::microseconds(500));
            if (now - speaker->lastReceiveTime < std::chrono::milliseconds(1000)) {
                auto limit = static_cast<std::size_t>(speaker->minimumPlaySamples) + 22050;
                if (samples.size() > limit) {  // skip ahead if we're getting too far
                    for (std::size_t i = samples.size(); i >= limit; --i)
                        samples.pop();
                }
            } else
                samples = std::queue<std::int16_t>();

            speaker->lastReceiveTime = now;

            if (mono) {
                for (std::int16_t sample : resampleBuffer_) {
                    samples.push(sample);
                    samples.push(sample);
                }
            } else {
                for (std::int16_t sample : resampleBuffer_)
                    samples.push(sample);
            }
        }
        play_speaker_(speaker, channels);
    }
    return true;
}

void Voice::set_input(bool input) {
    std::lock_guard lock(captureMutex_);
    lastInputTime_ =
        (deviceOpen_ && input)
            ? std::chrono::time_point_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() + std::chrono::microseconds(500)) +
                  std::chrono::milliseconds(1000)
            : std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>{};
}

std::expected<std::unique_ptr<OpusDecoder, void (*)(OpusDecoder*)>, StarException>
Voice::create_decoder(int channels) {
    int error;
    OpusDecoder* decoder = opus_decoder_create(VOICE_SAMPLE_RATE, channels, &error);
    if (error != OPUS_OK)
        return std::unexpected(
            VoiceException::format("Could not create decoder: {}", opus_strerror(error)));
    else
        return std::unique_ptr<OpusDecoder, void (*)(OpusDecoder*)>(decoder, opus_decoder_destroy);
}

std::expected<std::unique_ptr<OpusEncoder, void (*)(OpusEncoder*)>, StarException>
Voice::create_encoder(int channels) {
    int error;
    OpusEncoder* encoder =
        opus_encoder_create(VOICE_SAMPLE_RATE, channels, OPUS_APPLICATION_AUDIO, &error);
    if (error != OPUS_OK)
        return std::unexpected(
            VoiceException::format("Could not create encoder: {}", opus_strerror(error)));
    else
        return std::unique_ptr<OpusEncoder, void (*)(OpusEncoder*)>(encoder, opus_encoder_destroy);
}

std::expected<void, StarException> Voice::reset_encoder_() {
    int channels = encoder_channels();
    auto created = create_encoder(channels);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto encoder = std::move(*created);
    int bitrate = bitrate_ > 0 ? static_cast<int>(bitrate_) : (channels == 2 ? 50000 : 24000);
    int error = opus_encoder_ctl(encoder.get(), OPUS_SET_BITRATE(bitrate));
    if (error != OPUS_OK)
        return std::unexpected(
            VoiceException::format("Could not configure encoder: {}", opus_strerror(error)));
    std::lock_guard locker(captureMutex_);
    if (deviceChannels_ != channels) {
        // A partial frame has the old interleaving and cannot feed the new encoder.
        clear_capture_();
        deviceChannels_ = channels;
    }
    encoder_ = std::move(encoder);
    return {};
}

std::expected<void, StarException> Voice::reset_device_() {
    close_device_();
    if (should_enable_input_())
        return open_device_();
    return {};
}

std::expected<void, StarException> Voice::open_device_() {
    if (deviceOpen_)
        return {};

    std::uint32_t deviceId = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    if (deviceName_ && SDL_WasInit(SDL_INIT_AUDIO)) {
        int numDevices;
        std::unique_ptr<SDL_AudioDeviceID, decltype(&SDL_free)>
            devices(SDL_GetAudioRecordingDevices(&numDevices), SDL_free);
        if (devices) {
            for (auto device : std::span<SDL_AudioDeviceID const>(devices.get(), numDevices)) {
                if (auto name = SDL_GetAudioDeviceName(device);
                    name && *deviceName_ == std::string_view(name)) {
                    deviceId = device;
                    break;
                }
            }
        }
    }
    auto opened =
        applicationController_->open_audio_input_device(deviceId, VOICE_SAMPLE_RATE,
                                                        deviceChannels_,
                                                        [this](std::span<std::uint8_t> stream) {
                                                            read_audio_data(stream);
                                                        });
    if (!opened)
        return std::unexpected(std::move(opened.error()));
    deviceOpen_ = *opened;
    return {};
}

void Voice::close_device_() {
    if (!deviceOpen_)
        return;

    applicationController_->close_audio_input_device();
    std::lock_guard lock(captureMutex_);
    clear_capture_();
    clientSpeaker_->playing = false;
    clientSpeaker_->decibelLevel = -96.0f;
    deviceOpen_ = false;
}

bool Voice::play_speaker_(std::shared_ptr<Speaker> const& speaker, int) {
    std::lock_guard lock(activeSpeakersMutex_);
    std::lock_guard audioLock(speaker->audioStream->mutex);
    if (speaker->playing || speaker->audioStream->samples.size() < speaker->minimumPlaySamples)
        return false;

    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (speaker == clientSpeaker_) {
        std::lock_guard captureLock(captureMutex_);
        speaker->lastPlayTime = now;
    } else {
        speaker->lastPlayTime = now;
    }
    speaker->playing = true;
    activeSpeakers_.insert(speaker);
    return true;
}

std::expected<void, StarException> Voice::run_capture_thread_(std::stop_token stopToken) {
    while (true) {
        std::unique_lock lock(captureMutex_);
        threadCond_.wait(lock, [&] {
            return stopToken.stop_requested() || capturedChunksFrames_ >= VOICE_FRAME_SIZE;
        });
        if (stopToken.stop_requested())
            return {};

        {
            ByteArray encoded(VOICE_MAX_PACKET_SIZE, 0);
            std::size_t frameSamples = VOICE_FRAME_SIZE * static_cast<std::size_t>(deviceChannels_);
            while (capturedChunksFrames_ >= VOICE_FRAME_SIZE) {
                std::vector<opus_int16> samples;
                samples.reserve(frameSamples);
                std::size_t samplesLeft = frameSamples;
                while (samplesLeft && !capturedChunks_.empty()) {
                    auto& front = capturedChunks_.front();
                    if (front.exhausted())
                        capturedChunks_.pop();
                    else
                        samplesLeft -= front.take_samples(samples, samplesLeft);
                }
                capturedChunksFrames_ -= VOICE_FRAME_SIZE;

                if (inputAmplitude_ != 1.0f) {
                    for (std::size_t i = 0; i != samples.size(); ++i)
                        samples[i] = voice_sample<std::int16_t>(static_cast<float>(samples[i]) *
                                                                inputAmplitude_);
                }

                int encodedSize =
                    opus_encode(encoder_.get(), samples.data(), VOICE_FRAME_SIZE,
                                reinterpret_cast<unsigned char*>(encoded.span().data()),
                                VOICE_MAX_PACKET_SIZE);
                if (encodedSize > 0) {
                    if (encodedSize == 1)
                        continue;

                    encoded.resize(encodedSize);

                    {
                        std::lock_guard locker(encodeMutex_);
                        encodedChunks_.emplace_back(std::move(encoded));
                        encodedChunksLength_ += encodedSize;

                        encoded = ByteArray(VOICE_MAX_PACKET_SIZE, 0);
                    }

                } else if (encodedSize < 0) {
                    lock.unlock();
                    if (auto logged = root_.logger().error("Voice: Opus encode error {}",
                                                           opus_strerror(encodedSize));
                        !logged)
                        return logged;
                    break;
                }
            }
        }
    }
}

}  // namespace Star