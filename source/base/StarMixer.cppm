module;

import std;
import star.format;
import star.audio;
import star.string;
import star.list;
import star.map;
import star.vector;
import star.bi_map;

namespace Star {

class Logger;

class Mixer;

struct RampedValue {
    float value;
    float target;
    float velocity;
};

enum class MixerGroup : std::uint8_t { Effects, Music, Cinematic, Instruments };
inline constexpr auto MIXER_GROUP_NAMES =
    sorted_enum_names(std::to_array<std::pair<MixerGroup, std::string_view>>(
        {{MixerGroup::Effects, "Effects"},
         {MixerGroup::Music, "Music"},
         {MixerGroup::Cinematic, "Cinematic"},
         {MixerGroup::Instruments, "Instruments"}}));

class AudioInstance {
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    AudioInstance(ConstructionKey, Audio audio);
    [[nodiscard]] static std::expected<std::shared_ptr<AudioInstance>, StarException>
    create(Audio const& audio);

    std::optional<Vec2F> position() const;
    void set_position(std::optional<Vec2F> position);
    // If the audio has no position, sets the position to zero before translating
    void translate(Vec2F const& distance);

    float range_multiplier() const;
    void set_range_multiplier(float rangeMultiplier);

    void set_volume(float targetValue, float rampTime = 0.0f);
    void set_pitch_multiplier(float targetValue, float rampTime = 0.0f);

    // Returns the currently remaining loops
    int loops() const;
    // Sets the remaining loops, set to 0 to stop looping
    void set_loops(int loops);

    // Returns the current audio playing time position
    [[nodiscard]] std::expected<double, StarException> current_time() const;
    // Total length of time of the audio in seconds
    [[nodiscard]] std::expected<double, StarException> total_time() const;
    // Seeks the audio to the current time in seconds
    [[nodiscard]] std::expected<void, StarException> seek_time(double time);

    // The MixerGroup defaults to Effects
    MixerGroup mixer_group() const;
    void set_mixer_group(MixerGroup mixerGroup);

    // If set, uses wall clock time in milliseconds to set precise start and stop
    // times for the AudioInstance
    void set_clock_start(std::optional<std::int64_t> clockStartTime);
    void set_clock_stop(std::optional<std::int64_t> clockStopTime, std::int64_t fadeOutTime = 0);

    void stop(float rampTime = 0.0f);
    bool finished() const;
private:
    friend class Mixer;

    mutable std::mutex mutex_;

    // Only readers serialize on the decoder. Controls never wait for I/O.
    std::mutex readerMutex_;
    Audio audio_;
    unsigned sampleRate_;
    std::uint64_t totalFrames_;
    double duration_;
    std::uint64_t frame_ = 0;
    bool seekPending_ = false;
    bool decoderBehind_ = false;
    std::uint64_t loopRevision_ = 0;

    MixerGroup mixerGroup_;

    RampedValue volume_;

    RampedValue pitchMultiplier_;

    int loops_;
    bool stopping_;
    bool finished_;

    std::optional<Vec2F> position_;
    float rangeMultiplier_;

    std::optional<std::int64_t> clockStart_;
    std::optional<std::int64_t> clockStop_;
    std::int64_t clockStopFadeOut_;
};

// Thread safe mixer class with basic effects support.
class Mixer {
public:
    using ExtraMixFunction =
        std::function<std::expected<void, StarException>(std::span<std::int16_t> buffer,
                                                         std::size_t frames, unsigned channels)>;
    using EffectFunction =
        std::function<std::expected<void, StarException>(std::span<std::int16_t> buffer,
                                                         std::size_t frames, unsigned channels)>;
    using PositionalAttenuationFunction =
        std::function<std::expected<void, StarException>(Vec2F position, float rangeMultiplier,
                                                         std::span<float> attenuation)>;

    Mixer(Logger& logger, unsigned sampleRate, unsigned channels);

    unsigned sample_rate() const;
    unsigned channels() const;

    // Moving-average low-pass filter with zero-padded history.
    EffectFunction low_pass(std::size_t averageSize) const;
    // Construct a very simple echo filter.
    EffectFunction echo(float time, float dry, float wet) const;

    // Adds / removes effects that affect all playback.
    [[nodiscard]] std::expected<void, StarException>
    add_effect(String const& effectName, EffectFunction effectFunction, float rampTime);
    void remove_effect(String const& effectName, float rampTime);
    // Resume the existing effect without resetting its filter history.
    bool resume_effect(String const& effectName, float rampTime);
    StringList current_effects();
    bool has_effect(String const& effectName);

    // Global speed. Zero pauses Effects/Instruments cursors, not fades or wall clocks.
    void set_speed(float speed);

    // Global volume
    void set_volume(float volume, float rampTime);

    // per mixer group volume
    void set_group_volume(MixerGroup group, float targetValue, float rampTime = 0.0f);

    [[nodiscard]] std::expected<void, StarException> play(std::shared_ptr<AudioInstance> sample);

    // Reads pending audio data.  This is thread safe with the other Mixer
    // methods, but only one call to read may be active at a time.
    [[nodiscard]] std::expected<void, StarException> read(std::span<std::int16_t> samples,
                                                          std::size_t frameCount,
                                                          ExtraMixFunction extraMixFunction = {});

    // Call within the main loop of the program using Mixer, calculates
    // positional attenuation of audio and does cleanup.
    [[nodiscard]] std::expected<void, StarException>
    update(float dt, PositionalAttenuationFunction positionalAttenuationFunction = {});
private:
    friend struct MixerTestAccess;
    [[nodiscard]] std::expected<void, StarException> read_(std::span<std::int16_t> samples,
                                                           std::size_t frameCount,
                                                           ExtraMixFunction const& extraMixFunction,
                                                           std::optional<std::int64_t> clockMs);

    struct EffectInfo {
        EffectFunction effectFunction;
        float amount;
        float velocity;
        bool finished;
    };

    struct AudioState {
        std::shared_ptr<AudioInstance> audio;
        // Protected by audio->mutex_, together with the corresponding instance state.
        std::vector<float> positionalChannelVolumes;
    };

    Logger& logger_;
    std::mutex mutex_;
    unsigned sampleRate_;
    unsigned channels_;

    RampedValue volume_;

    std::mutex queueMutex_;
    HashMap<std::shared_ptr<AudioInstance>, std::shared_ptr<AudioState>> audios_;

    std::mutex effectsMutex_;
    StringMap<std::shared_ptr<EffectInfo>> effects_;

    List<std::int16_t> mixBuffer_;
    std::vector<float> readChannelVolumes_;
    // Single-reader scratch: retain capacity and owning states, never borrowed map slots.
    std::vector<std::shared_ptr<AudioState>> readAudios_;
    std::vector<std::shared_ptr<EffectInfo>> readEffects_;

    std::mutex updateMutex_;
    std::vector<std::shared_ptr<AudioState>> updateAudios_;
    std::vector<float> attenuationBuffer_;

    std::array<RampedValue, 4> groupVolumes_;
    std::atomic<float> speed_;
};

}  // namespace Star

export module star.mixer;

export namespace Star {
using ::Star::AudioInstance;
using ::Star::Mixer;
using ::Star::MIXER_GROUP_NAMES;
using ::Star::MixerGroup;
using ::Star::RampedValue;
}  // namespace Star
