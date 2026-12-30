import star.format;
import star.json;
import star.json_extra;
import star.json_schema;
import star.thread;
import star.audio;
import star.list;
import star.map;
import star.set;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.string;
import star.random;
import star.game_types;

import star.mixer;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.event_isolation;

import star.ambient;

namespace Star {

AmbientTrackGroup::AmbientTrackGroup(StringList tracks) : tracks(std::move(tracks)) {}

std::expected<AmbientTrackGroup, StarException> AmbientTrackGroup::create(Json const& config,
                                                                          String const& directory) {
    auto trackConfig = config.find("tracks");
    if (!trackConfig)
        return std::unexpected(std::move(trackConfig.error()));
    AmbientTrackGroup group;
    if (!*trackConfig)
        return group;
    auto values = (*trackConfig)->get().array_ptr();
    if (!values)
        return std::unexpected(std::move(values.error()));
    group.tracks.reserve((*values)->size());
    for (auto const& value : **values) {
        auto track = value.string_ptr();
        if (!track)
            return std::unexpected(std::move(track.error()));
        group.tracks.push_back(AssetPath::relative_to(directory, **track));
    }
    return group;
}

Json AmbientTrackGroup::to_json() const {
    return JsonObject{{"tracks", json_from_string_list(tracks)}};
}

AmbientNoisesDescription::AmbientNoisesDescription(AmbientTrackGroup day, AmbientTrackGroup night,
                                                   int loops)
    : daySounds(std::move(day)),
      nightSounds(std::move(night)),
      trackLoops(loops) {}

std::expected<AmbientNoisesDescription, StarException>
AmbientNoisesDescription::create(Json const& config, String const& directory) {
    AmbientNoisesDescription result;
    using namespace json_fields;
    constexpr auto SCHEMA =
        json_read_schema(read_defaulted("day", &AmbientNoisesDescription::daySounds, {},
                                        AmbientTrackGroup::create),
                         read_defaulted("night", &AmbientNoisesDescription::nightSounds, {},
                                        AmbientTrackGroup::create),
                         read_defaulted("loops", &AmbientNoisesDescription::trackLoops, -1,
                                        [](Json const& value) {
                                            return value.as<std::int64_t>().transform(
                                                [](auto n) { return static_cast<int>(n); });
                                        }));
    if (auto read = SCHEMA.read_into(config, result, directory); !read)
        return std::unexpected(std::move(read.error()));
    return result;
}

Json AmbientNoisesDescription::to_json() const {
    return JsonObject{{"day", daySounds.to_json()},
                      {"night", nightSounds.to_json()},
                      {"loops", trackLoops}};
}

AmbientManager::AmbientManager(Root& root) : root_(root) {}

AmbientManager::~AmbientManager() {
    cancel_all();
}

void AmbientManager::set_track_switch_grace(float grace) {
    trackSwitchGrace_ = std::chrono::duration<float>(grace);
}

void AmbientManager::set_track_fade_in_time(float fadeInTime) {
    trackFadeInTime_ = fadeInTime;
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
AmbientManager::update_ambient(std::shared_ptr<AmbientNoisesDescription const> const& current,
                               bool dayTime) {
    std::span<String const> tracks;
    if (current)
        tracks = dayTime ? current->daySounds.tracks : current->nightSounds.tracks;
    return update_tracks_(TrackKind::Ambient, tracks, current ? current->trackLoops : 0);
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
AmbientManager::update_tracks(std::span<String const> tracks, int loops,
                              std::optional<std::reference_wrapper<std::size_t>> failedIndex) {
    return update_tracks_(TrackKind::Manual, tracks, loops, failedIndex);
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
AmbientManager::update_weather(std::span<String const> tracks) {
    return update_tracks_(TrackKind::Weather, tracks, -1);
}

static std::expected<std::shared_ptr<AudioInstance>, StarException>
try_track(Assets const& assets, String const& track) {
    auto audio = assets.try_audio(track);
    if (!audio)
        return std::unexpected(std::move(audio.error()));
    if (!*audio)
        return {};  // Still loading; leave it eligible on the next update.
    return AudioInstance::create(**audio);
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
AmbientManager::update_tracks_(TrackKind kind, std::span<String const> tracks, int loops,
                               std::optional<std::reference_wrapper<std::size_t>> failedIndex) {
    bool const weather = kind == TrackKind::Weather;
    auto& current = weather ? weatherTrack_ : currentTrack_;
    auto& name = weather ? weatherTrackName_ : currentTrackName_;
    if (current) {
        if (current->finished()) {
            current.reset();
        } else if (weather) {
            if (!std::ranges::contains(tracks, name)) {
                current->stop(10.0f);
                current.reset();
            }
        } else {
            auto now = std::chrono::steady_clock::now();
            if (std::ranges::contains(tracks, name))
                trackGraceTimestamp_ = now;
            else if (now - trackGraceTimestamp_ >= trackSwitchGrace_)
                stop_ambient(trackFadeInTime_);
        }
    }
    if (!current && !tracks.empty()) {
        if (kind != TrackKind::Manual) {
            auto generation = root_.assets_generation();
            if (generation != trackGeneration_) {
                failedTracks_.clear();
                trackGeneration_ = generation;
            }
        }
        while (true) {
            // Filter by path, preserving all weights of the surviving choices. Never
            // redraw from an exhausted list or let automatic skips mask manual errors.
            bool const filter = kind != TrackKind::Manual && !failedTracks_.empty();
            auto playable = tracks | std::views::filter([&](String const& path) {
                                return !failedTracks_.contains(path);
                            });
            auto count = filter ? static_cast<std::size_t>(std::ranges::distance(playable))
                                : tracks.size();
            if (!count)
                break;
            while (!weather && recentTracks_.size() / 2 >= count) {
                if (auto removed = recentTracks_.pop_front_checked(); !removed)
                    return std::unexpected(std::move(removed.error()));
            }
            auto sampled = filter ? root_.random().sample_ref(
                                        std::ranges::subrange(playable.begin(), playable.end(), count))
                                  : root_.random().sample_ref(tracks);
            if (!sampled)
                return std::unexpected(std::move(sampled.error()));
            auto const& track = sampled->get();
            if (track.empty())
                break;
            if (!weather && recentTracks_.contains(track)) {
                if (auto removed = recentTracks_.pop_front_checked(); !removed)
                    return std::unexpected(std::move(removed.error()));
                continue;
            }
            auto assets = root_.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto instance = try_track(**assets, track);
            if (!instance) {
                if (kind == TrackKind::Manual) {
                    if (failedIndex)
                        failedIndex->get() = std::addressof(track) - tracks.data();
                    return std::unexpected(std::move(instance.error()));
                }
                if (auto recovered = recover_event_error(root_.logger(),
                                                         weather ? "Skipping weather track"
                                                                 : "Skipping ambient track",
                                                         std::move(instance.error()));
                    !recovered)
                    return std::unexpected(std::move(recovered.error()));
                failedTracks_.add(track);
                continue;
            }
            if (!*instance)
                break;
            current = std::move(*instance);
            name = track;
            current->set_loops(loops);
            current->set_volume(0.0f);
            current->set_volume(weather ? 1.0f : volume_, trackFadeInTime_);
            if (!weather) {
                recentTracks_.push_back(track);
                delay_ = 0;
                duration_ = 0;
                volumeChanged_ = false;
            }
            return current;
        }
    }
    if (!weather && volumeChanged_) {
        if (delay_ > 0)
            delay_ -= root_.timing().time_step();
        else {
            volumeChanged_ = false;
            if (currentTrack_)
                currentTrack_->set_volume(volume_, duration_);
        }
    }

    return {};
}

void AmbientManager::stop_ambient(float fadeTime) {
    if (currentTrack_) {
        currentTrack_->stop(fadeTime);
        currentTrack_.reset();
    }
}

void AmbientManager::cancel_all() {
    if (weatherTrack_) {
        weatherTrack_->stop();
        weatherTrack_.reset();
    }
    stop_ambient(0.0f);
}

void AmbientManager::set_volume(float volume, float delay, float duration) {
    if (volume_ == volume)
        return;
    volume_ = volume;
    delay_ = delay;
    duration_ = duration;
    volumeChanged_ = true;
}

}  // namespace Star
