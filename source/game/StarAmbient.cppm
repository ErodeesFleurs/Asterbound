module;
import star.format;

import std;
import star.string;
import star.list;
import star.set;
import star.json;

namespace Star {

class AudioInstance;
class Root;

struct AmbientTrackGroup {
    AmbientTrackGroup() = default;
    AmbientTrackGroup(StringList tracks);
    [[nodiscard]] static std::expected<AmbientTrackGroup, StarException>
    create(Json const& config, String const& directory = "");

    Json to_json() const;

    StringList tracks;
};

// represents the ambient sounds data for a biome
struct AmbientNoisesDescription {
    AmbientNoisesDescription() = default;
    AmbientNoisesDescription(AmbientTrackGroup day, AmbientTrackGroup night, int loops = -1);
    [[nodiscard]] static std::expected<AmbientNoisesDescription, StarException>
    create(Json const& config, String const& directory = "");

    Json to_json() const;

    AmbientTrackGroup daySounds;
    AmbientTrackGroup nightSounds;
    int trackLoops = -1;
};

// manages the running ambient sounds
class AmbientManager {
public:
    explicit AmbientManager(Root& root);

    ~AmbientManager();

    void set_track_switch_grace(float grace);
    void set_track_fade_in_time(float fadeInTime);

    // Returns a new AudioInstance if a new ambient sound is to be started.
    [[nodiscard]] std::expected<std::shared_ptr<AudioInstance>, StarException>
    update_ambient(std::shared_ptr<AmbientNoisesDescription const> const& current,
                   bool dayTime = false);
    // On an audio asset/instance error only, identifies the offending entry in tracks.
    [[nodiscard]] std::expected<std::shared_ptr<AudioInstance>, StarException>
    update_tracks(std::span<String const> tracks, int loops,
                  std::optional<std::reference_wrapper<std::size_t>> failedIndex = {});
    [[nodiscard]] std::expected<std::shared_ptr<AudioInstance>, StarException>
    update_weather(std::span<String const> tracks);
    void stop_ambient(float fadeTime);
    void cancel_all();

    void set_volume(float volume, float delay, float duration);
private:
    enum class TrackKind { Ambient, Weather, Manual };

    [[nodiscard]] std::expected<std::shared_ptr<AudioInstance>, StarException>
    update_tracks_(TrackKind kind, std::span<String const> tracks, int loops,
                   std::optional<std::reference_wrapper<std::size_t>> failedIndex = {});

    Root& root_;
    StringSet failedTracks_;
    std::uint64_t trackGeneration_ = 0;
    std::shared_ptr<AudioInstance> currentTrack_;
    std::shared_ptr<AudioInstance> weatherTrack_;
    String currentTrackName_;
    String weatherTrackName_;
    float trackFadeInTime_ = 0.0f;
    std::chrono::duration<float> trackSwitchGrace_{};
    std::chrono::steady_clock::time_point trackGraceTimestamp_{};
    Deque<String> recentTracks_;
    float volume_ = 1.0f;
    float delay_ = 0.0f;
    float duration_ = 0.0f;
    bool volumeChanged_ = false;
};

}  // namespace Star

export module star.ambient;

export namespace Star {
using ::Star::AudioInstance;
using ::Star::AmbientTrackGroup;
using ::Star::AmbientNoisesDescription;
using ::Star::AmbientManager;
}  // namespace Star
