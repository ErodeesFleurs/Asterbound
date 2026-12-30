import std;
import star.audio;
import star.assets;
import star.configuration;
import star.format;
import star.json;
import star.json_codec;
import star.json_extra;
import star.list;
import star.main_mixer;
import star.mixer;
import star.player;
import star.root;
import star.string;
import star.universe_client;
import star.vector;
import star.voice;
import star.world_camera;
import star.world_client;
import star.world_geometry;
import star.world_painter;

namespace Star {

MainMixer::MainMixer(Root& root, unsigned sampleRate, unsigned channels) : root_(root) {
    mixer_ = std::make_shared<Mixer>(root.logger(), sampleRate, channels);
}

void MainMixer::set_universe_client(std::shared_ptr<UniverseClient> universeClient) {
    universeClient_ = std::move(universeClient);
}

void MainMixer::set_world_painter(
    std::optional<std::reference_wrapper<WorldPainter>> worldPainter) {
    worldPainter_ = worldPainter;
}

void MainMixer::set_voice(std::optional<std::reference_wrapper<Voice>> voice) {
    voice_ = voice;
}

std::expected<void, StarException> MainMixer::update(float dt, bool muteSfx, bool muteMusic) {
    auto assets = root_.get().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto configuration = root_.get().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto volumeSettings = (*configuration)->current_configuration();

    std::array<std::optional<float>, 3> currentSettings{};
    auto readVolumeSetting = [&](std::size_t settingIndex,
                                 String const& settingName) -> std::expected<float, StarException> {
        if (currentSettings[settingIndex])
            return *currentSettings[settingIndex];
        auto setting = volumeSettings.get(settingName, {});
        if (!setting)
            return std::unexpected(std::move(setting.error()));
        auto rawVolume = setting->as<float>();
        if (!rawVolume)
            return rawVolume;

        auto& cachedSetting = volumeSettings_[settingIndex];
        if (!cachedSetting.raw || *cachedSetting.raw != *rawVolume) {
            cachedSetting.amplitude = perceptual_to_amplitude(*rawVolume / 100.0f);
            cachedSetting.raw = *rawVolume;
        }
        currentSettings[settingIndex] = cachedSetting.amplitude;
        return cachedSetting.amplitude;
    };

    auto updateGroupVolume = [&](MixerGroup group, bool muted, std::size_t settingIndex,
                                 String const& settingName) -> std::expected<void, StarException> {
        auto groupIndex = static_cast<std::size_t>(group);
        if (muted) {
            if (!mutedGroups_[groupIndex])
                mixer_->set_group_volume(group, 0.0f, 1.0f);
            mutedGroups_[groupIndex] = true;
            return {};
        }
        auto volume = readVolumeSetting(settingIndex, settingName);
        if (!volume)
            return std::unexpected(std::move(volume.error()));
        auto& groupVolume = groupVolumes_[groupIndex];
        if (mutedGroups_[groupIndex]) {
            mixer_->set_group_volume(group, *volume, 1.0f);
            mutedGroups_[groupIndex] = false;
        } else if (!groupVolume || *groupVolume != *volume) {
            mixer_->set_group_volume(group, *volume);
        }
        groupVolume = *volume;
        return {};
    };

    if (auto result = updateGroupVolume(MixerGroup::Effects, muteSfx, 0, "sfxVol"); !result)
        return result;
    if (auto result = updateGroupVolume(MixerGroup::Music, muteMusic, 1, "musicVol"); !result)
        return result;
    if (auto result = updateGroupVolume(MixerGroup::Cinematic, false, 0, "sfxVol"); !result)
        return result;
    if (auto result = updateGroupVolume(MixerGroup::Instruments, muteSfx, 2, "instrumentVol");
        !result)
        return result;

    std::shared_ptr<WorldClient> currentWorld;
    if (universeClient_)
        currentWorld = universeClient_->world_client();

    if (currentWorld) {
        for (auto const& audioInstance : currentWorld->pull_pending_audio()) {
            if (auto played = mixer_->play(audioInstance); !played)
                return played;
        }

        for (auto const& audioInstance : currentWorld->pull_pending_music()) {
            audioInstance->set_mixer_group(MixerGroup::Music);
            if (auto played = mixer_->play(audioInstance); !played)
                return played;
        }

        if (universeClient_ && universeClient_->main_player()->underwater()) {
            if (!mixer_->resume_effect("lowpass", 0.50f)) {
                if (auto effect = mixer_->add_effect("lowpass", mixer_->low_pass(32), 0.50f);
                    !effect)
                    return effect;
            }
            if (!mixer_->resume_effect("echo", 0.50f)) {
                if (auto effect = mixer_->add_effect("echo", mixer_->echo(0.2f, 0.6f, 0.4f), 0.50f);
                    !effect)
                    return effect;
            }
        } else {
            mixer_->remove_effect("lowpass", 0.5f);
            mixer_->remove_effect("echo", 0.5f);
        }

        auto sfxConfig = (*assets)->json("/sfx.config");
        if (!sfxConfig)
            return std::unexpected(std::move(sfxConfig.error()));
        auto distance = sfxConfig->get<float>("baseMaxDistance");
        if (!distance)
            return std::unexpected(std::move(distance.error()));
        float baseMaxDistance = *distance;
        auto stereo = sfxConfig->get<Vec2F>("stereoAdjustmentRange");
        if (!stereo)
            return std::unexpected(std::move(stereo.error()));
        Vec2F stereoAdjustmentRange = *stereo;
        auto gamma = sfxConfig->get<float>("attenuationGamma");
        if (!gamma)
            return std::unexpected(std::move(gamma.error()));
        float inverseAttenuationGamma = 1.0f / *gamma;
        auto playerPosition = universeClient_->main_player()->position();
        auto cameraPosition = worldPainter_->get().camera().center_world_position();
        auto worldGeometry = currentWorld->geometry();

        Mixer::PositionalAttenuationFunction attenuationFunction =
            [&](Vec2F position, float rangeMultiplier,
                std::span<float> attenuation) -> std::expected<void, StarException> {
            if (attenuation.empty())
                return {};

            Vec2F playerDiff = worldGeometry.diff(position, playerPosition);
            Vec2F cameraDiff = worldGeometry.diff(position, cameraPosition);
            float playerMagnitudeSquared = playerDiff.magnitude_squared();
            float cameraMagnitudeSquared = cameraDiff.magnitude_squared();

            Vec2F diff;
            float diffMagnitude;
            if (playerMagnitudeSquared < cameraMagnitudeSquared) {
                diff = playerDiff;
                diffMagnitude = std::sqrt(playerMagnitudeSquared);
            } else {
                diff = cameraDiff;
                diffMagnitude = std::sqrt(cameraMagnitudeSquared);
            }

            if (diffMagnitude == 0.0f) {
                std::fill(attenuation.begin(), attenuation.end(), 0.0f);
                return {};
            }

            Vec2F diffNormal = diff / diffMagnitude;
            float sourceMaxDistance = baseMaxDistance * rangeMultiplier;
            auto channelAttenuation = [&](float stereoIncidence) {
                float maxDistance = sourceMaxDistance * std::lerp(stereoAdjustmentRange[0],
                                                                  stereoAdjustmentRange[1],
                                                                  (stereoIncidence + 1.0f) / 2.0f);
                return std::pow(std::clamp(diffMagnitude / maxDistance, 0.0f, 1.0f),
                                inverseAttenuationGamma);
            };

            attenuation.front() = channelAttenuation(-diffNormal[0]);
            if (attenuation.size() > 1)
                std::fill(attenuation.begin() + 1, attenuation.end(),
                          channelAttenuation(diffNormal[0]));
            return {};
        };

        if (voice_) {
            if (auto voice = voice_->get().update(dt, attenuationFunction); !voice)
                return voice;
        }

        if (auto mixer = mixer_->update(dt, attenuationFunction); !mixer)
            return mixer;

    } else {
        mixer_->remove_effect("lowpass", 0);
        mixer_->remove_effect("echo", 0);

        if (voice_) {
            if (auto voice = voice_->get().update(dt); !voice)
                return voice;
        }

        if (auto mixer = mixer_->update(dt); !mixer)
            return mixer;
    }
    return {};
}

std::shared_ptr<Mixer> MainMixer::mixer() const {
    return mixer_;
}

void MainMixer::set_speed(float speed) {
    mixer_->set_speed(std::max(speed, 0.0f));
}

void MainMixer::set_volume(float volume, float rampTime) {
    mixer_->set_volume(volume, rampTime);
}

std::expected<void, StarException> MainMixer::read(std::span<std::int16_t> sampleData,
                                                   std::size_t frameCount,
                                                   Mixer::ExtraMixFunction extraMixFunction,
                                                   bool muteOutput) {
    // Consume all sources, including voice and effect history, even during silence.
    if (auto mixed = mixer_->read(sampleData, frameCount, std::move(extraMixFunction)); !mixed)
        return mixed;
    if (!frameCount)
        return {};

    unsigned const rate = mixer_->sample_rate();
    unsigned const target = muteOutput ? 0 : rate;
    if (!outputGain_)
        outputGain_ = target;
    auto& gain = *outputGain_;
    if (gain == rate && !muteOutput)
        return {};

    unsigned const channels = mixer_->channels();
    auto samples = sampleData.first(frameCount * channels);
    // Full-scale fades take 50 ms out and 100 ms in. Reverse from the current gain.
    while (gain != target && !samples.empty()) {
        if (muteOutput)
            gain -= std::min(gain, 20u);
        else
            gain += std::min(rate - gain, 10u);
        float const scale = static_cast<float>(gain) / static_cast<float>(rate);
        for (auto& sample : samples.first(channels))
            sample = static_cast<std::int16_t>(static_cast<float>(sample) * scale);
        samples = samples.subspan(channels);
    }
    if (muteOutput)
        std::ranges::fill(samples, 0);
    return {};
}
}  // namespace Star