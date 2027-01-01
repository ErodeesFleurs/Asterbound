import std;
import star.audio;
import star.string;
import star.format;
import star.list;
import star.map;
import star.vector;
import star.bi_map;
import star.mixer;
import star.interpolation;
import star.time;
import star.logging;

import star.math_common;
import star.algorithm;
namespace Star {

namespace {
constexpr float rate_of_change_from_ramp_time(float rampTime) noexcept {
    constexpr float MAX_RATE = 10000.0f;
    return rampTime < 1.0f / MAX_RATE ? MAX_RATE : 1.0f / rampTime;
}

constexpr bool valid_mixer_group(MixerGroup group) noexcept {
    return std::to_underlying(group) < 4;
}

constexpr bool valid_buffer_shape(std::span<std::int16_t const> buffer, std::size_t frames,
                                  unsigned channels) noexcept {
    return channels != 0 && frames <= buffer.size() / channels;
}
}  // namespace

std::expected<std::shared_ptr<AudioInstance>, StarException>
AudioInstance::create(Audio const& audio) {
    auto copy = audio.clone();
    if (!copy)
        return std::unexpected(std::move(copy.error()));
    auto frame = copy->current_sample();
    if (!frame)
        return std::unexpected(std::move(frame.error()));
    auto instance = std::make_shared<AudioInstance>(ConstructionKey{}, std::move(*copy));
    instance->frame_ = *frame;
    return instance;
}

AudioInstance::AudioInstance(ConstructionKey, Audio audio)
    : audio_(std::move(audio)),
      sampleRate_(audio_.sample_rate()),
      totalFrames_(*audio_.total_samples()),
      duration_(*audio_.total_time()),
      mixerGroup_(MixerGroup::Effects),
      volume_{.value = 1.0f, .target = 1.0f, .velocity = 0.0f},
      pitchMultiplier_{.value = 1.0f, .target = 1.0f, .velocity = 0.0f},
      loops_(0),
      stopping_(false),
      finished_(false),
      rangeMultiplier_(1.0f),
      clockStopFadeOut_(0) {}

std::optional<Vec2F> AudioInstance::position() const {
    std::lock_guard locker(mutex_);
    return position_;
}

void AudioInstance::set_position(std::optional<Vec2F> position) {
    std::lock_guard locker(mutex_);
    position_ = position;
}

void AudioInstance::translate(Vec2F const& distance) {
    std::lock_guard locker(mutex_);
    if (position_)
        *position_ += distance;
    else
        position_ = distance;
}

float AudioInstance::range_multiplier() const {
    std::lock_guard locker(mutex_);
    return rangeMultiplier_;
}

void AudioInstance::set_range_multiplier(float rangeMultiplier) {
    std::lock_guard locker(mutex_);
    rangeMultiplier_ = rangeMultiplier;
}

void AudioInstance::set_volume(float targetValue, float rampTime) {
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed((targetValue >= 0));
    std::lock_guard locker(mutex_);
    if (stopping_)
        return;
    if (rampTime <= 0.0f)
        volume_ = {.value = targetValue, .target = targetValue, .velocity = 0.0f};
    else {
        volume_.target = targetValue;
        volume_.velocity = rate_of_change_from_ramp_time(rampTime);
    }
}

void AudioInstance::set_pitch_multiplier(float targetValue, float rampTime) {
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed((targetValue >= 0));
    std::lock_guard locker(mutex_);
    if (stopping_)
        return;
    if (rampTime <= 0.0f)
        pitchMultiplier_ = {.value = targetValue, .target = targetValue, .velocity = 0.0f};
    else {
        pitchMultiplier_.target = targetValue;
        pitchMultiplier_.velocity = rate_of_change_from_ramp_time(rampTime);
    }
}

int AudioInstance::loops() const {
    std::lock_guard locker(mutex_);
    return loops_;
}

void AudioInstance::set_loops(int loops) {
    std::lock_guard locker(mutex_);
    loops_ = loops;
    ++loopRevision_;
}

std::expected<double, StarException> AudioInstance::current_time() const {
    std::lock_guard locker(mutex_);
    return static_cast<double>(frame_) / sampleRate_;
}

std::expected<double, StarException> AudioInstance::total_time() const {
    return duration_;
}

std::expected<void, StarException> AudioInstance::seek_time(double time) {
    std::lock_guard locker(mutex_);
    if (!is_finite(time) || time < 0 || time > duration_)
        return std::unexpected(AudioException("Invalid audio instance seek time"));
    auto frame = static_cast<long double>(time) * sampleRate_;
    frame_ = frame >= totalFrames_ ? totalFrames_ : static_cast<std::uint64_t>(frame);
    seekPending_ = true;
    return {};
}

MixerGroup AudioInstance::mixer_group() const {
    std::lock_guard locker(mutex_);
    return mixerGroup_;
}

void AudioInstance::set_mixer_group(MixerGroup mixerGroup) {
    if (!valid_mixer_group(mixerGroup))
        return;
    std::lock_guard locker(mutex_);
    mixerGroup_ = mixerGroup;
}

void AudioInstance::set_clock_start(std::optional<std::int64_t> clockStartTime) {
    std::lock_guard locker(mutex_);
    clockStart_ = clockStartTime;
}

void AudioInstance::set_clock_stop(std::optional<std::int64_t> clockStopTime,
                                   std::int64_t fadeOutTime) {
    std::lock_guard locker(mutex_);
    clockStop_ = clockStopTime;
    clockStopFadeOut_ = fadeOutTime;
}

void AudioInstance::stop(float rampTime) {
    std::lock_guard locker(mutex_);
    if (rampTime <= 0.0f) {
        volume_ = {.value = 0.0f, .target = 0.0f, .velocity = 0.0f};
        pitchMultiplier_.target = 0.0f;
        pitchMultiplier_.velocity = 0.0f;
    } else {
        volume_.target = 0.0f;
        volume_.velocity = rate_of_change_from_ramp_time(rampTime);
    }
    stopping_ = true;
}

bool AudioInstance::finished() const {
    std::lock_guard locker(mutex_);
    return finished_;
}

Mixer::Mixer(Logger& logger, unsigned sampleRate, unsigned channels)
    : logger_(logger),
      sampleRate_(sampleRate),
      channels_(channels),
      volume_{.value = 1.0f, .target = 1.0f, .velocity = 0.0f},
      speed_(1.0f) {
    groupVolumes_.fill({.value = 1.0f, .target = 1.0f, .velocity = 0.0f});
}

unsigned Mixer::sample_rate() const {
    return sampleRate_;
}

unsigned Mixer::channels() const {
    return channels_;
}

std::expected<void, StarException>
Mixer::add_effect(String const& effectName, EffectFunction effectFunction, float rampTime) {
    if (!effectFunction)
        return std::unexpected(AudioException("Cannot add an empty audio effect"));
    auto effectInfo =
        std::make_shared<EffectInfo>(EffectInfo{.effectFunction = std::move(effectFunction),
                                                .amount = 0.0f,
                                                .velocity = rate_of_change_from_ramp_time(rampTime),
                                                .finished = false});
    std::lock_guard locker(effectsMutex_);
    effects_[effectName] = std::move(effectInfo);
    return {};
}

void Mixer::remove_effect(String const& effectName, float rampTime) {
    std::lock_guard locker(effectsMutex_);
    if (auto effect = effects_.find(effectName); effect != effects_.end())
        effect->second->velocity = -rate_of_change_from_ramp_time(rampTime);
}

bool Mixer::resume_effect(String const& effectName, float rampTime) {
    std::lock_guard locker(effectsMutex_);
    auto effect = effects_.find(effectName);
    if (effect == effects_.end())
        return false;
    if (effect->second->velocity < 0) {
        effect->second->velocity = rate_of_change_from_ramp_time(rampTime);
        effect->second->finished = false;
    }
    return true;
}

StringList Mixer::current_effects() {
    std::lock_guard locker(effectsMutex_);
    return effects_.keys();
}

bool Mixer::has_effect(String const& effectName) {
    std::lock_guard locker(effectsMutex_);
    return effects_.contains(effectName);
}

void Mixer::set_speed(float speed) {
    speed_ = speed;
}

void Mixer::set_volume(float volume, float rampTime) {
    std::lock_guard locker(mutex_);
    volume_.target = volume;
    volume_.velocity = rate_of_change_from_ramp_time(rampTime);
}

std::expected<void, StarException> Mixer::play(std::shared_ptr<AudioInstance> sample) {
    if (!sample)
        return std::unexpected(AudioException("Cannot play an empty audio instance"));
    auto state =
        std::make_shared<AudioState>(AudioState{sample, std::vector<float>(channels_, 1.0f)});
    std::lock_guard locker(queueMutex_);
    auto added = audios_.add(std::move(sample), std::move(state));
    if (!added)
        return std::unexpected(std::move(added.error()));
    return {};
}

std::expected<void, StarException> Mixer::read(std::span<std::int16_t> outBuffer,
                                               std::size_t frameCount,
                                               ExtraMixFunction extraMixFunction) {
    return read_(outBuffer, frameCount, extraMixFunction, std::nullopt);
}

std::expected<void, StarException> Mixer::read_(std::span<std::int16_t> outBuffer,
                                                std::size_t frameCount,
                                                ExtraMixFunction const& extraMixFunction,
                                                std::optional<std::int64_t> clockMs) {
    if (sampleRate_ == 0 || !valid_buffer_shape(outBuffer, frameCount, channels_))
        return std::unexpected(AudioException("Invalid mixer output buffer shape or sample rate"));
    auto clearSnapshots = make_scope_exit([&] {
        readAudios_.clear();
        readEffects_.clear();
    });

    auto const bufferSize = frameCount * channels_;
    outBuffer = outBuffer.first(bufferSize);
    mixBuffer_.resize(bufferSize);
    readChannelVolumes_.resize(channels_);
    float const blockFrames = static_cast<float>(frameCount);
    float const time = blockFrames / static_cast<float>(sampleRate_);
    float const speed = speed_;
    float beginVolume;
    float endVolume;
    std::array<RampedValue, 4> groupVolumes;
    std::array<float, 4> groupEndVolumes;
    {
        std::lock_guard locker(mutex_);
        beginVolume = volume_.value;
        endVolume = approach(volume_.target, beginVolume, volume_.velocity * time);
        volume_.value = endVolume;
        groupVolumes = groupVolumes_;
        for (std::size_t group = 0; group < groupVolumes.size(); ++group) {
            auto const& volume = groupVolumes[group];
            groupEndVolumes[group] = approach(volume.target, volume.value, volume.velocity * time);
            groupVolumes_[group].value = groupEndVolumes[group];
        }
    }

    auto const sampleStartTime = clockMs ? *clockMs : time::milliseconds_since_epoch();
    // Wall-clock scheduling and all ramps continue while global speed is zero.
    long double const sampleEndTime =
        sampleStartTime + std::floor(static_cast<long double>(frameCount) * 1000 / sampleRate_);
    std::ranges::fill(outBuffer, 0);
    readAudios_.clear();
    {
        std::lock_guard locker(queueMutex_);
        readAudios_.reserve(audios_.size());
        for (auto const& entry : audios_)
            readAudios_.push_back(entry.second);
    }

    // Preserve the map's voice order and saturate after every voice, not once at the end.
    for (auto const& audioState : readAudios_) {
        auto const& audioInstance = audioState->audio;
        std::lock_guard reader(audioInstance->readerMutex_);
        std::unique_lock audioLocker(audioInstance->mutex_);
        if (audioInstance->finished_)
            continue;
        if (audioInstance->clockStart_ && *audioInstance->clockStart_ > sampleEndTime)
            continue;

        auto const group = std::to_underlying(audioInstance->mixerGroup_);
        float const groupVolume = groupVolumes[group].value;
        float const groupEndVolume = groupEndVolumes[group];
        float const audioVolumeBegin = audioInstance->volume_.value;
        float const audioVolumeEnd = approach(audioInstance->volume_.target, audioVolumeBegin,
                                              audioInstance->volume_.velocity * time);
        audioInstance->volume_.value = audioVolumeEnd;

        // Persist the instance's unscaled pitch before applying the independent global speed.
        auto& pitch = audioInstance->pitchMultiplier_;
        pitch.value = approach(pitch.target, pitch.value, pitch.velocity * time);
        float pitchMultiplier = pitch.value;
        if (audioInstance->mixerGroup_ == MixerGroup::Effects ||
            audioInstance->mixerGroup_ == MixerGroup::Instruments)
            pitchMultiplier *= speed;

        bool const stopped = audioVolumeEnd == 0.0f && audioInstance->stopping_;
        bool finished = stopped;
        bool const clockFinished =
            audioInstance->clockStop_ && *audioInstance->clockStop_ < sampleEndTime &&
            sampleEndTime > static_cast<long double>(*audioInstance->clockStop_) +
                                audioInstance->clockStopFadeOut_;

        // A zero rate is a pause, not EOF or an Audio::resample error. Fades and scheduled
        // stops still retire a paused voice; otherwise its decoder and loops are untouched.
        if (pitchMultiplier == 0.0f) {
            audioInstance->finished_ = finished || clockFinished;
            continue;
        }

        auto frameCursor = audioInstance->frame_;
        auto loops = audioInstance->loops_;
        auto loopRevision = audioInstance->loopRevision_;
        auto clockStart = audioInstance->clockStart_;
        auto clockStop = audioInstance->clockStop_;
        auto fadeOut = audioInstance->clockStopFadeOut_;
        std::ranges::copy(audioState->positionalChannelVolumes, readChannelVolumes_.begin());
        if (std::exchange(audioInstance->seekPending_, false))
            audioInstance->decoderBehind_ = true;
        audioLocker.unlock();

        float const firstGain = beginVolume * groupVolume * audioVolumeBegin;
        float const lastGain = endVolume * groupEndVolume * audioVolumeEnd;
        bool const silent =
            (firstGain == 0 && lastGain == 0) ||
            std::ranges::all_of(readChannelVolumes_, [](float v) { return v == 0; });
        auto& audio = audioInstance->audio_;
        auto& behind = audioInstance->decoderBehind_;
        std::size_t readAmount = 0;
        if (clockStart && *clockStart > sampleStartTime) {
            // Reciprocal multiplication can put an exact frame boundary one frame early.
            // Split the unsigned clock distance before scaling to keep both products in range.
            auto const delayMs = static_cast<std::uint64_t>(*clockStart) -
                                 static_cast<std::uint64_t>(sampleStartTime);
            auto const seconds = delayMs / 1000;
            auto silentFrames = frameCount;
            if (seconds <= frameCount / sampleRate_) {
                auto const wholeFrames = static_cast<std::size_t>(seconds) * sampleRate_;
                auto const partialFrames = (delayMs % 1000) * sampleRate_ / 1000;
                silentFrames =
                    wholeFrames + std::min<std::uint64_t>(partialFrames, frameCount - wholeFrames);
            }
            readAmount = silentFrames * channels_;
            if (!silent)
                std::fill_n(mixBuffer_.begin(), readAmount, 0);
        }
        auto mixed = [&]() -> std::expected<void, StarException> {
            if (audio.promotion) {
                if (auto pcm = audio.promotion->pcm.load()) {
                    auto copy = pcm->clone();
                    if (!copy)
                        return std::unexpected(std::move(copy.error()));
                    audio = std::move(*copy);
                    behind = true;
                }
            }
            auto consume = [&]() -> std::expected<std::size_t, StarException> {
                if (silent) {
                    behind = true;
                    return audio.advance_silent(frameCursor, channels_, sampleRate_,
                                                bufferSize - readAmount, pitchMultiplier);
                }
                if (behind) {
                    if (auto sought = audio.seek_sample(frameCursor); !sought)
                        return std::unexpected(std::move(sought.error()));
                    behind = false;
                }
                return audio.resample(channels_, sampleRate_,
                                      std::span(mixBuffer_).subspan(readAmount), pitchMultiplier);
            };
            if (readAmount < bufferSize) {
                auto count = consume();
                if (!count)
                    return std::unexpected(std::move(count.error()));
                readAmount += *count;
                while (readAmount < bufferSize && !finished) {
                    if (loops == 0) {
                        finished = true;
                        break;
                    }
                    frameCursor = 0;
                    behind = true;
                    count = consume();
                    if (!count)
                        return std::unexpected(std::move(count.error()));
                    if (loops > 0)
                        --loops;
                    if (*count == 0) {
                        finished = true;
                        break;
                    }
                    readAmount += *count;
                }
                if (!silent) {
                    auto current = audio.current_sample();
                    if (!current)
                        return std::unexpected(std::move(current.error()));
                    frameCursor = *current;
                }
            }
            if (silent)
                return {};

            if (clockStop && *clockStop < sampleEndTime) {
                for (std::size_t frame = 0; frame < readAmount / channels_; ++frame) {
                    long double const sampleTime =
                        sampleStartTime +
                        std::floor(static_cast<long double>(frame) * 1000 / sampleRate_);
                    if (sampleTime > *clockStop) {
                        float volume = 0.0f;
                        if (fadeOut > 0)
                            volume = 1.0f - static_cast<float>(sampleTime - *clockStop) /
                                                static_cast<float>(fadeOut);
                        for (std::size_t channel = 0; channel < channels_; ++channel) {
                            auto& sample = mixBuffer_[frame * channels_ + channel];
                            sample = static_cast<std::int16_t>(
                                volume <= 0.0f ? 0.0f : static_cast<float>(sample) * volume);
                        }
                    }
                }
            }

            auto mixFrame = [&](std::size_t frame, float volume) {
                for (std::size_t channel = 0; channel < channels_; ++channel) {
                    auto const index = frame * channels_ + channel;
                    float const sample = static_cast<float>(mixBuffer_[index]) * volume *
                                         readChannelVolumes_[channel];
                    auto& outSample = outBuffer[index];
                    outSample = static_cast<std::int16_t>(
                        std::clamp(sample + static_cast<float>(outSample), -32767.0f, 32767.0f));
                }
            };
            auto const frames = readAmount / channels_;
            if (firstGain == lastGain) {
                for (std::size_t frame = 0; frame < frames; ++frame)
                    mixFrame(frame, firstGain);
            } else {
                for (std::size_t frame = 0; frame < frames; ++frame)
                    mixFrame(frame, std::lerp(firstGain, lastGain,
                                              static_cast<float>(frame) / blockFrames));
            }
            return {};
        }();
        if (!mixed) {
            if (!mixed.error().is<AudioException>())
                return std::unexpected(std::move(mixed.error()));
            finished = true;
            {
                std::lock_guard lock(audioInstance->mutex_);
                audioInstance->finished_ = true;
            }
            if (auto logged = logger_.error("Error reading audio '{}': {}",
                                            audioInstance->audio_.name(), mixed.error().what());
                !logged)
                return logged;
        }
        audioLocker.lock();
        if (!audioInstance->seekPending_)
            audioInstance->frame_ = frameCursor;
        if (loopRevision == audioInstance->loopRevision_)
            audioInstance->loops_ = loops;
        else if (audioInstance->loops_ != 0)
            finished = false;
        audioInstance->finished_ =
            !mixed || stopped || clockFinished || (finished && !audioInstance->seekPending_);
    }
    readAudios_.clear();

    if (extraMixFunction) {
        if (auto mixed = extraMixFunction(outBuffer, frameCount, channels_); !mixed)
            return mixed;
    }

    readEffects_.clear();
    {
        std::lock_guard locker(effectsMutex_);
        readEffects_.reserve(effects_.size());
        for (auto const& entry : effects_)
            readEffects_.push_back(entry.second);
    }
    for (auto const& effectInfo : readEffects_) {
        float effectBegin;
        float effectEnd;
        {
            std::lock_guard locker(effectsMutex_);
            if (effectInfo->finished)
                continue;
            effectBegin = effectInfo->amount;
            effectEnd = effectInfo->velocity < 0
                            ? approach(0.0f, effectBegin, -effectInfo->velocity * time)
                            : approach(1.0f, effectBegin, effectInfo->velocity * time);
        }

        // User effects run without registry locks and only publish scratch on success.
        std::ranges::copy(outBuffer, mixBuffer_.begin());
        if (auto effected =
                effectInfo->effectFunction(std::span(mixBuffer_), frameCount, channels_);
            !effected)
            return effected;
        if (effectBegin == 1.0f && effectEnd == 1.0f) {
            std::ranges::copy(mixBuffer_, outBuffer.begin());
        } else
            for (std::size_t frame = 0; frame < frameCount; ++frame) {
                float const amount =
                    std::lerp(effectBegin, effectEnd, static_cast<float>(frame) / blockFrames);
                for (std::size_t channel = 0; channel < channels_; ++channel) {
                    auto& sample = outBuffer[frame * channels_ + channel];
                    sample = lerp(amount, sample, mixBuffer_[frame * channels_ + channel]);
                }
            }
        {
            std::lock_guard locker(effectsMutex_);
            effectInfo->amount = effectEnd;
            effectInfo->finished = effectEnd <= 0.0f && effectInfo->velocity < 0.0f;
        }
    }
    return {};
}

Mixer::EffectFunction Mixer::low_pass(std::size_t averageSize) const {
    struct FilterChannel {
        std::vector<std::int16_t> ring;
        std::size_t cursor = 0;
        std::int64_t sum = 0;
    };
    struct LowPass {
        std::size_t averageSize;
        std::vector<FilterChannel> filter;

        [[nodiscard]] std::expected<void, StarException>
        operator()(std::span<std::int16_t> buffer, std::size_t frames, unsigned channels) {
            if (!valid_buffer_shape(buffer, frames, channels) || averageSize == 0 ||
                averageSize > std::numeric_limits<std::int64_t>::max() / 32768 ||
                averageSize > std::vector<std::int16_t>().max_size() ||
                channels > filter.max_size())
                return std::unexpected(AudioException("Invalid low-pass window or buffer shape"));
            if (frames == 0)
                return {};
            filter.resize(channels);
            for (auto& channel : filter) {
                if (channel.ring.empty())
                    channel.ring.resize(averageSize, 0);
            }
            for (std::size_t frame = 0; frame < frames; ++frame) {
                for (std::size_t channel = 0; channel < channels; ++channel) {
                    auto& history = filter[channel];
                    auto& sample = buffer[frame * channels + channel];
                    history.sum -= history.ring[history.cursor];
                    history.sum += sample;
                    history.ring[history.cursor] = sample;
                    if (++history.cursor == averageSize)
                        history.cursor = 0;
                    // Mathematical box average, with truncation toward zero. Integer state
                    // cannot drift; the old normalized-float fold may differ by one int16 LSB.
                    sample = static_cast<std::int16_t>(history.sum /
                                                       static_cast<std::int64_t>(averageSize));
                }
            }
            return {};
        }
    };
    return LowPass{.averageSize = averageSize, .filter = {}};
}

Mixer::EffectFunction Mixer::echo(float time, float dry, float wet) const {
    struct FilterChannel {
        std::vector<std::int16_t> ring;
        std::size_t cursor = 0;
    };
    struct Echo {
        unsigned echoLength;
        float dry;
        float wet;
        bool validParameters;
        std::vector<FilterChannel> filter;

        [[nodiscard]] std::expected<void, StarException>
        operator()(std::span<std::int16_t> buffer, std::size_t frames, unsigned channels) {
            if (!validParameters || !valid_buffer_shape(buffer, frames, channels) ||
                echoLength > std::vector<std::int16_t>().max_size() || channels > filter.max_size())
                return std::unexpected(AudioException("Invalid echo parameters or buffer shape"));
            if (echoLength == 0 || frames == 0)
                return {};
            filter.resize(channels);
            for (auto& channel : filter) {
                if (channel.ring.empty())
                    channel.ring.resize(echoLength, 0);
            }
            for (std::size_t frame = 0; frame < frames; ++frame) {
                for (std::size_t channel = 0; channel < channels; ++channel) {
                    auto& history = filter[channel];
                    auto& sample = buffer[frame * channels + channel];
                    float const mixed = static_cast<float>(sample) * dry +
                                        static_cast<float>(history.ring[history.cursor]) * wet;
                    if (!is_finite(mixed))
                        return std::unexpected(AudioException("Nonfinite echo sample"));
                    sample = static_cast<std::int16_t>(std::clamp(mixed, -32768.0f, 32767.0f));
                    // Feedback is the quantized processed output, not the dry input.
                    history.ring[history.cursor] = sample;
                    if (++history.cursor == echoLength)
                        history.cursor = 0;
                }
            }
            return {};
        }
    };

    // Preserve float multiplication and truncation of the original unsigned delay.
    float const delayFrames = time * static_cast<float>(sampleRate_);
    bool const validParameters =
        is_finite(time) && is_finite(dry) && is_finite(wet) && is_finite(delayFrames) &&
        time >= 0.0f &&
        static_cast<double>(delayFrames) <
            static_cast<double>(std::numeric_limits<unsigned>::max()) + 1.0;
    return Echo{.echoLength = validParameters ? static_cast<unsigned>(delayFrames) : 0,
                .dry = dry,
                .wet = wet,
                .validParameters = validParameters,
                .filter = {}};
}

void Mixer::set_group_volume(MixerGroup group, float targetValue, float rampTime) {
    if (!valid_mixer_group(group))
        return;
    std::lock_guard locker(mutex_);
    auto& volume = groupVolumes_[std::to_underlying(group)];
    if (rampTime <= 0.0f)
        volume = {.value = targetValue, .target = targetValue, .velocity = 0.0f};
    else {
        volume.target = targetValue;
        volume.velocity = rate_of_change_from_ramp_time(rampTime);
    }
}

std::expected<void, StarException>
Mixer::update(float, PositionalAttenuationFunction positionalAttenuationFunction) {
    std::lock_guard updateLocker(updateMutex_);
    auto clearSnapshot = make_scope_exit([&] { updateAudios_.clear(); });
    updateAudios_.clear();
    {
        std::lock_guard locker(queueMutex_);
        // Queue -> instance is the only nested lock order.
        updateAudios_.reserve(audios_.size());
        for (auto entry = audios_.begin(); entry != audios_.end();) {
            if (entry->first->finished())
                entry = audios_.erase(entry);
            else {
                updateAudios_.push_back(entry->second);
                ++entry;
            }
        }
    }
    attenuationBuffer_.resize(channels_);
    for (auto const& audioState : updateAudios_) {
        auto const& audioInstance = audioState->audio;
        std::optional<Vec2F> position;
        float rangeMultiplier;
        {
            std::lock_guard locker(audioInstance->mutex_);
            position = audioInstance->position_;
            if (!position || !positionalAttenuationFunction) {
                std::ranges::fill(audioState->positionalChannelVolumes, 1.0f);
                continue;
            }
            rangeMultiplier = audioInstance->rangeMultiplier_;
        }
        std::ranges::fill(attenuationBuffer_, 0.0f);
        // One synchronous batch per source; external geometry code holds no instance
        // or queue lock and may safely inspect or change the audio instance.
        if (auto attenuated =
                positionalAttenuationFunction(*position, rangeMultiplier, attenuationBuffer_);
            !attenuated)
            return attenuated;
        {
            std::lock_guard locker(audioInstance->mutex_);
            for (std::size_t channel = 0; channel < channels_; ++channel)
                audioState->positionalChannelVolumes[channel] = 1.0f - attenuationBuffer_[channel];
        }
    }
    {
        std::lock_guard locker(effectsMutex_);
        for (auto effect = effects_.begin(); effect != effects_.end();) {
            if (effect->second->finished)
                effect = effects_.erase(effect);
            else
                ++effect;
        }
    }
    return {};
}
}  // namespace Star
