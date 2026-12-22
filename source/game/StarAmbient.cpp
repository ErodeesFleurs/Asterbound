import star.format;
import star.json;
import star.json_extra;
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
    auto day = config.opt("day");
    if (!day)
        return std::unexpected(std::move(day.error()));
    if (*day) {
        auto sounds = AmbientTrackGroup::create(**day, directory);
        if (!sounds)
            return std::unexpected(std::move(sounds.error()));
        result.daySounds = std::move(*sounds);
    }
    auto night = config.opt("night");
    if (!night)
        return std::unexpected(std::move(night.error()));
    if (*night) {
        auto sounds = AmbientTrackGroup::create(**night, directory);
        if (!sounds)
            return std::unexpected(std::move(sounds.error()));
        result.nightSounds = std::move(*sounds);
    }
    auto loops = config.opt<std::int64_t>("loops");
    if (!loops)
        return std::unexpected(std::move(loops.error()));
    if (*loops)
        result.trackLoops = **loops;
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
    return update_tracks(tracks, current ? current->trackLoops : 0);
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
AmbientManager::update_tracks(std::span<String const> tracks, int loops,
                              std::optional<std::reference_wrapper<std::size_t>> failedIndex) {

    if (currentTrack_) {
        if (currentTrack_->finished()) {
            currentTrack_.reset();
        } else {
            auto now = std::chrono::steady_clock::now();
            if (std::ranges::contains(tracks, currentTrackName_))
                trackGraceTimestamp_ = now;
            else if (now - trackGraceTimestamp_ >= trackSwitchGrace_)
                stop_ambient(trackFadeInTime_);
        }
    }
    if (!currentTrack_ && !tracks.empty()) {
        while (recentTracks_.size() / 2 >= tracks.size()) {
            auto removed = recentTracks_.pop_front_checked();
            if (!removed)
                return std::unexpected(std::move(removed.error()));
        }
        while (true) {
            auto sampled = root_.random().sample_ref(tracks);
            if (!sampled)
                return std::unexpected(std::move(sampled.error()));
            auto const& track = sampled->get();
            if (track.empty())
                break;
            if (recentTracks_.contains(track)) {
                auto removed = recentTracks_.pop_front_checked();
                if (!removed)
                    return std::unexpected(std::move(removed.error()));
                continue;
            }
            auto assets = root_.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto audio = (*assets)->try_audio(track);
            if (!audio) {
                if (failedIndex)
                    failedIndex->get() = std::addressof(track) - tracks.data();
                return std::unexpected(std::move(audio.error()));
            }
            if (!*audio)
                break;
            recentTracks_.push_back(track);
            auto instance = AudioInstance::create(**audio);
            if (!instance) {
                if (failedIndex)
                    failedIndex->get() = std::addressof(track) - tracks.data();
                return std::unexpected(std::move(instance.error()));
            }
            currentTrack_ = std::move(*instance);
            currentTrackName_ = track;
            currentTrack_->set_loops(loops);
            currentTrack_->set_volume(0.0f);
            currentTrack_->set_volume(volume_, trackFadeInTime_);
            delay_ = 0;
            duration_ = 0;
            volumeChanged_ = false;
            return currentTrack_;
        }
    }
    if (volumeChanged_) {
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

std::expected<std::shared_ptr<AudioInstance>, StarException>
AmbientManager::update_weather(std::span<String const> tracks) {
    if (weatherTrack_) {
        if (weatherTrack_->finished()) {
            weatherTrack_.reset();
        } else if (!std::ranges::contains(tracks, weatherTrackName_)) {
            weatherTrack_->stop(10.0f);
            weatherTrack_.reset();
        }
    }

    if (!weatherTrack_ && !tracks.empty()) {
        auto sampled = root_.random().sample_ref(tracks);
        if (!sampled)
            return std::unexpected(std::move(sampled.error()));
        auto const& track = sampled->get();
        if (!track.empty()) {
            auto assets = root_.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto audio = (*assets)->try_audio(track);
            if (!audio)
                return std::unexpected(std::move(audio.error()));
            if (*audio) {
                auto instance = AudioInstance::create(**audio);
                if (!instance)
                    return std::unexpected(std::move(instance.error()));
                weatherTrack_ = std::move(*instance);
                weatherTrackName_ = track;
                weatherTrack_->set_loops(-1);
                weatherTrack_->set_volume(0.0f);
                weatherTrack_->set_volume(1, trackFadeInTime_);
                return weatherTrack_;
            }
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
