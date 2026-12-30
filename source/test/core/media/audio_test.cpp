import std;
import star.audio;
import star.buffer;
import star.byte_array;
import star.file;
import star.format;
import star.io_device;
import star.logging;
import star.mixer;
import star.random;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

namespace {
ByteArray make_wav(std::span<std::int16_t const> samples, unsigned channels, unsigned sampleRate) {
    ByteArray bytes;
    auto appendText = [&](std::string_view text) { bytes.append(std::span(text)); };
    auto appendLe = [&](std::uint32_t value, unsigned width) {
        for (unsigned i = 0; i != width; ++i)
            bytes.push_back(static_cast<char>(value >> (8 * i)));
    };
    auto dataSize = static_cast<std::uint32_t>(samples.size_bytes());
    bytes.reserve(44 + dataSize);
    appendText("RIFF");
    appendLe(36 + dataSize, 4);
    appendText("WAVEfmt ");
    appendLe(16, 4);
    appendLe(1, 2);
    appendLe(channels, 2);
    appendLe(sampleRate, 4);
    appendLe(sampleRate * channels * 2, 4);
    appendLe(channels * 2, 2);
    appendLe(16, 2);
    appendText("data");
    appendLe(dataSize, 4);
    for (auto sample : samples)
        appendLe(std::bit_cast<std::uint16_t>(sample), 2);
    return bytes;
}

std::expected<Audio, StarException> make_audio(std::span<std::int16_t const> samples,
                                               unsigned channels = 1, unsigned sampleRate = 8) {
    return Audio::create(std::make_unique<Buffer>(make_wav(samples, channels, sampleRate)),
                         "audio-regression.wav");
}
}  // namespace

TEST(AudioTest, WavLoadDoesNotRequireCloneableInput) {
    constexpr std::array<std::int16_t, 4> INPUT{100, -200, 300, -400};
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto wav = make_wav(INPUT, 2, 8);
    for (auto mode : {AudioReadMode::Buffered, AudioReadMode::Stream}) {
        SCOPED_TRACE(static_cast<int>(mode));
        auto file = File::ephemeral_file(**random);
        ASSERT_TRUE(file);
        ASSERT_TRUE((*file)->write_full(wav.span()));
        auto audio = Audio::create(std::move(*file), "unnamed.wav", mode);
        ASSERT_TRUE(audio);
        std::array<std::int16_t, 4> actual{};
        ASSERT_EQ(audio->read(actual), actual.size());
        EXPECT_EQ(actual, INPUT);
    }
}

TEST(AudioTest, PartialStereoReadAndCloneRetainScalarCursor) {
    constexpr std::array<std::int16_t, 6> INPUT{100, 200, 300, 400, 500, 600};
    for (auto mode : {AudioReadMode::Buffered, AudioReadMode::Stream}) {
        SCOPED_TRACE(static_cast<int>(mode));
        std::optional<Audio> survivor;
        {
            auto audio =
                Audio::create(std::make_unique<Buffer>(make_wav(INPUT, 2, 8)), "stereo.wav", mode);
            ASSERT_TRUE(audio);
            if (mode == AudioReadMode::Buffered) {
                EXPECT_GE(audio->pcm_storage_bytes().value_or(0), sizeof(INPUT));
            } else {
                EXPECT_FALSE(audio->pcm_storage_bytes());
            }
            std::array<std::int16_t, 3> first{};
            ASSERT_EQ(audio->read(first), first.size());
            EXPECT_EQ(first, (std::array<std::int16_t, 3>{100, 200, 300}));
            EXPECT_EQ(audio->current_sample(), 1u);
            auto cloned = audio->clone();
            ASSERT_TRUE(cloned);
            survivor.emplace(std::move(*cloned));
            ASSERT_TRUE(audio->seek_sample(2));
            ASSERT_EQ(audio->read(first), 2u);
            EXPECT_EQ(first[0], 500);
            EXPECT_EQ(first[1], 600);
        }
        std::array<std::int16_t, 3> tail{};
        EXPECT_EQ(survivor->current_sample(), 1u);
        ASSERT_EQ(survivor->read(tail), tail.size());
        EXPECT_EQ(tail, (std::array<std::int16_t, 3>{400, 500, 600}));
        EXPECT_EQ(survivor->read(tail), 0u);
    }
}

TEST(AudioTest, StreamedVorbisFromUnnamedFileSurvivesFailedCopies) {
    auto bytes = File::read_file(STAR_TEST_STEREO_OGG);
    ASSERT_TRUE(bytes);
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto file = File::ephemeral_file(**random);
    ASSERT_TRUE(file);
    ASSERT_TRUE((*file)->write_full(bytes->span()));
    auto audio = Audio::create(std::move(*file), "unnamed.ogg", AudioReadMode::Stream);
    ASSERT_TRUE(audio);
    auto frames = audio->total_samples();
    ASSERT_TRUE(frames);
    auto frame = *frames / 3;
    ASSERT_TRUE(audio->seek_sample(frame));
    std::array<std::int16_t, 64> reference{};
    ASSERT_EQ(audio->read(reference), reference.size());
    ASSERT_TRUE(audio->seek_sample(frame));
    auto clone = audio->clone();
    ASSERT_FALSE(clone);
    EXPECT_TRUE(clone.error().is<IOException>());
    auto pcm = audio->uncompressed_copy();
    ASSERT_FALSE(pcm);
    EXPECT_TRUE(pcm.error().is<IOException>());
    EXPECT_TRUE(audio->compressed());
    EXPECT_EQ(audio->current_sample(), frame);
    std::array<std::int16_t, 64> actual{};
    ASSERT_EQ(audio->read(actual), actual.size());
    EXPECT_EQ(actual, reference);
}

TEST(AudioTest, DecompressedVorbisCloneOwnsPcmAndRetainsPartialFrame) {
    for (auto mode : {AudioReadMode::Buffered, AudioReadMode::Stream}) {
        SCOPED_TRACE(static_cast<int>(mode));
        std::optional<Audio> survivor;
        std::array<std::int16_t, 64> reference{};
        {
            auto file = File::open(STAR_TEST_STEREO_OGG, IOMode::Read);
            ASSERT_TRUE(file);
            auto audio = Audio::create(std::move(*file), "voice_on.ogg", mode);
            ASSERT_TRUE(audio);
            ASSERT_TRUE(audio->compressed());
            ASSERT_EQ(audio->channels(), 2u);
            auto frames = audio->total_samples();
            ASSERT_TRUE(frames);
            auto frame = *frames / 3;
            ASSERT_TRUE(audio->seek_sample(frame));
            ASSERT_EQ(audio->read(reference), reference.size());
            ASSERT_TRUE(audio->seek_sample(frame));
            auto pcm = audio->uncompressed_copy();
            ASSERT_TRUE(pcm);
            EXPECT_TRUE(audio->compressed());
            EXPECT_EQ(audio->current_sample(), frame);
            EXPECT_FALSE(pcm->compressed());
            EXPECT_EQ(pcm->name(), audio->name());
            EXPECT_EQ(pcm->current_sample(), frame);
            EXPECT_GE(pcm->pcm_storage_bytes().value_or(0), *frames * 2 * sizeof(std::int16_t));
            std::array<std::int16_t, 1> first{};
            ASSERT_EQ(pcm->read(first), 1u);
            EXPECT_EQ(first.front(), reference.front());
            auto cloned = pcm->uncompressed_copy();
            ASSERT_TRUE(cloned);
            survivor.emplace(std::move(*cloned));
            ASSERT_TRUE(pcm->seek_sample(0));
            EXPECT_EQ(audio->current_sample(), frame);
            EXPECT_EQ(survivor->current_sample(), frame);
        }
        std::array<std::int16_t, 63> tail{};
        ASSERT_EQ(survivor->read(tail), tail.size());
        EXPECT_TRUE(std::ranges::equal(tail, std::span(reference).subspan(1)));
    }
}

TEST(AudioTest, RejectsNonfiniteSeekAndVelocityWithoutConsumingInput) {
    std::array<std::int16_t, 16> input{};
    auto audio = make_audio(input);
    ASSERT_TRUE(audio);
    ASSERT_TRUE(audio->seek_sample(1));
    std::array<std::int16_t, 4> output{};
    for (auto value :
         {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
          -std::numeric_limits<double>::infinity()}) {
        EXPECT_FALSE(audio->seek_time(value));
        EXPECT_FALSE(audio->resample(1, 8, output, value));
        EXPECT_EQ(audio->current_sample(), 1u);
    }
    EXPECT_FALSE(audio->resample(1, 8, output, 0));
    EXPECT_FALSE(audio->resample(1, 8, output, -1));
    EXPECT_EQ(audio->current_sample(), 1u);
}

TEST(MixerTest, EmptyInfiniteLoopFinishesWithoutBlockingCallback) {
    auto audio = make_audio({});
    ASSERT_TRUE(audio);
    auto instance = AudioInstance::create(*audio);
    ASSERT_TRUE(instance);
    (*instance)->set_loops(-1);
    Logger logger;
    logger.remove_stdout_sink();
    Mixer mixer(logger, 8, 1);
    ASSERT_TRUE(mixer.play(*instance));
    std::array<std::int16_t, 8> output;
    output.fill(123);
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 8>{}));
    EXPECT_TRUE((*instance)->finished());
}

TEST(MixerTest, InstanceAmplitudeIsAppliedOnce) {
    std::array<std::int16_t, 32> input;
    input.fill(12000);
    auto audio = make_audio(input);
    ASSERT_TRUE(audio);
    auto instance = AudioInstance::create(*audio);
    ASSERT_TRUE(instance);
    (*instance)->set_volume(0.5f);
    Logger logger;
    logger.remove_stdout_sink();
    Mixer mixer(logger, 8, 1);
    ASSERT_TRUE(mixer.play(*instance));
    std::array<std::int16_t, 4> output{};
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{6000, 6000, 6000, 6000}));
    mixer.set_volume(0.5f, 0);
    mixer.set_group_volume(MixerGroup::Effects, 0.5f);
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{3000, 2625, 2250, 1875}));
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{1500, 1500, 1500, 1500}));
}

TEST(MixerTest, PitchRampAdvancesWithoutAccumulatingGlobalSpeed) {
    std::array<std::int16_t, 64> input;
    input.fill(1000);
    for (auto const& [speed, consumed] :
         std::array<std::pair<float, unsigned>, 2>{{{1, 14}, {2, 26}}}) {
        auto audio = make_audio(input);
        ASSERT_TRUE(audio);
        auto instance = AudioInstance::create(*audio);
        ASSERT_TRUE(instance);
        (*instance)->set_pitch_multiplier(2, 1);
        Logger logger;
        logger.remove_stdout_sink();
        Mixer mixer(logger, 8, 1);
        mixer.set_speed(speed);
        ASSERT_TRUE(mixer.play(*instance));
        std::array<std::int16_t, 2> output{};
        for (unsigned i = 0; i != 4; ++i)
            ASSERT_TRUE(mixer.read(output, output.size()));
        auto time = (*instance)->current_time();
        ASSERT_TRUE(time);
        EXPECT_DOUBLE_EQ(*time, consumed / 8.0);
        EXPECT_FALSE((*instance)->finished());
    }
}

TEST(MixerTest, ZeroSpeedPausesEffectsButNotMusicAndCanResume) {
    std::array<std::int16_t, 32> input;
    input.fill(1000);
    auto audio = make_audio(input);
    ASSERT_TRUE(audio);
    auto effect = AudioInstance::create(*audio);
    auto music = AudioInstance::create(*audio);
    ASSERT_TRUE(effect);
    ASSERT_TRUE(music);
    (*music)->set_mixer_group(MixerGroup::Music);
    Logger logger;
    logger.remove_stdout_sink();
    Mixer mixer(logger, 8, 1);
    ASSERT_TRUE(mixer.play(*effect));
    ASSERT_TRUE(mixer.play(*music));
    mixer.set_speed(0);
    std::array<std::int16_t, 4> output{};
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{1000, 1000, 1000, 1000}));
    EXPECT_EQ((*effect)->current_time(), 0.0);
    EXPECT_EQ((*music)->current_time(), 0.5);
    EXPECT_FALSE((*effect)->finished());
    mixer.set_speed(1);
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{2000, 2000, 2000, 2000}));
    EXPECT_EQ((*effect)->current_time(), 0.5);
    EXPECT_EQ((*music)->current_time(), 1.0);
}

TEST(MixerTest, BatchedPositionAttenuationControlsEachChannel) {
    std::array<std::int16_t, 32> input;
    input.fill(1000);
    auto audio = make_audio(input);
    ASSERT_TRUE(audio);
    auto instance = AudioInstance::create(*audio);
    ASSERT_TRUE(instance);
    (*instance)->set_position(Vec2F(3, 4));
    (*instance)->set_range_multiplier(2);
    Logger logger;
    logger.remove_stdout_sink();
    Mixer mixer(logger, 8, 2);
    ASSERT_TRUE(mixer.play(*instance));
    ASSERT_TRUE(mixer.update(0,
                             [](Vec2F position, float rangeMultiplier, std::span<float> attenuation)
                                 -> std::expected<void, StarException> {
                                 EXPECT_FLOAT_EQ(position[0], 3);
                                 EXPECT_FLOAT_EQ(position[1], 4);
                                 EXPECT_FLOAT_EQ(rangeMultiplier, 2);
                                 if (attenuation.size() != 2)
                                     return std::unexpected(
                                         AudioException("Unexpected attenuation channel count"));
                                 attenuation[0] = 0;
                                 attenuation[1] = 0.5f;
                                 return {};
                             }));
    std::array<std::int16_t, 4> output{};
    ASSERT_TRUE(mixer.read(output, 2));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{1000, 500, 1000, 500}));
    (*instance)->set_position({});
    ASSERT_TRUE(mixer.update(0));
    ASSERT_TRUE(mixer.read(output, 2));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{1000, 1000, 1000, 1000}));
}

TEST(AudioTest, SilentAdvanceMatchesPartialResamplingAtEnd) {
    constexpr std::array<std::int16_t, 7> INPUT{11, 22, 33, 44, 55, 66, 77};
    auto source = make_audio(INPUT);
    ASSERT_TRUE(source);
    std::array<std::int16_t, 10> output{};
    for (unsigned rate : {3u, 8u, 13u, 32u}) {
        for (std::uint64_t start = 0; start <= INPUT.size(); ++start) {
            ASSERT_TRUE(source->seek_sample(start));
            auto frame = start;
            auto advanced = source->advance_silent(frame, 2, rate, output.size(), 1.0);
            ASSERT_TRUE(advanced);
            EXPECT_EQ(source->current_sample(), start);
            EXPECT_EQ(source->resample(2, rate, output), *advanced);
            EXPECT_EQ(source->current_sample(), frame);
        }
    }
}

TEST(MixerTest, VirtualLoopSkipsDeviceAndAcceptsControlsDuringRead) {
    struct ObservedBuffer : Buffer {
        using Buffer::Buffer;
        std::function<void()>* onRead = nullptr;
        std::expected<std::unique_ptr<IODevice>, StarException> clone() override {
            return std::make_unique<ObservedBuffer>(*this);
        }
        std::expected<std::size_t, StarException> read(std::span<char> bytes) override {
            if (*onRead)
                (*onRead)();
            return Buffer::read(bytes);
        }
    };
    constexpr std::array<std::int16_t, 4> INPUT{11, 22, 33, 44};
    std::function<void()> onRead;
    auto device = std::make_unique<ObservedBuffer>(make_wav(INPUT, 1, 8));
    device->onRead = &onRead;
    auto audio = Audio::create(std::move(device), "loop.wav", AudioReadMode::Stream);
    ASSERT_TRUE(audio);
    auto voice = AudioInstance::create(*audio);
    ASSERT_TRUE(voice);
    (*voice)->set_loops(1);
    (*voice)->set_position(Vec2F(1, 1));
    Logger logger;
    Mixer mixer(logger, 8, 1);
    ASSERT_TRUE(mixer.play(*voice));
    ASSERT_TRUE(mixer.update(0,
                             [](Vec2F, float, std::span<float> attenuation)
                                 -> std::expected<void, StarException> {
                                 attenuation.front() = 1;
                                 return {};
                             }));
    onRead = [] { ADD_FAILURE() << "silent voice read the stream"; };
    std::array<std::int16_t, 5> silent{};
    ASSERT_TRUE(mixer.read(silent, 5));
    EXPECT_EQ(silent, (std::array<std::int16_t, 5>{}));
    EXPECT_EQ((*voice)->loops(), 0);
    EXPECT_EQ((*voice)->current_time(), 0.125);
    ASSERT_TRUE(mixer.update(0));
    std::binary_semaphore entered(0), changed(0);
    onRead = [&] {
        entered.release();
        EXPECT_TRUE(changed.try_acquire_for(std::chrono::seconds(2)));
    };
    std::jthread controls([&] {
        if (entered.try_acquire_for(std::chrono::seconds(2))) {
            EXPECT_TRUE((*voice)->seek_time(0.25));
            changed.release();
        }
    });
    std::array<std::int16_t, 2> output{};
    ASSERT_TRUE(mixer.read(output, 2));
    controls.join();
    EXPECT_EQ(output, (std::array<std::int16_t, 2>{22, 33}));
    EXPECT_EQ((*voice)->current_time(), 0.25);
    onRead = {};
    ASSERT_TRUE(mixer.read(output, 2));
    EXPECT_EQ(output, (std::array<std::int16_t, 2>{33, 44}));
    ASSERT_TRUE(mixer.read(output, 2));
    EXPECT_TRUE((*voice)->finished());
}

TEST(MixerTest, PromotedVorbisResumesAtVirtualResampledFrame) {
    auto file = File::open(STAR_TEST_STEREO_OGG, IOMode::Read);
    ASSERT_TRUE(file);
    auto audio = Audio::create(std::move(*file));
    ASSERT_TRUE(audio);
    audio->promotion = std::make_shared<AudioPromotion>();
    auto voice = AudioInstance::create(*audio);
    ASSERT_TRUE(voice);
    auto pcm = audio->uncompressed_copy();
    ASSERT_TRUE(pcm);
    Logger logger;
    auto rate = audio->sample_rate() * 2;
    Mixer mixer(logger, rate, 2);
    ASSERT_TRUE(mixer.play(*voice));
    (*voice)->set_volume(0);
    std::array<std::int16_t, 62> output{}, expected{};
    ASSERT_TRUE(mixer.read(output, 31));
    ASSERT_EQ(pcm->resample(2, rate, expected), expected.size());
    ASSERT_TRUE(pcm->current_time());
    EXPECT_EQ((*voice)->current_time(), *pcm->current_time());
    auto reference = pcm->clone();
    ASSERT_TRUE(reference);
    ASSERT_TRUE(pcm->seek_sample(0));
    audio->promotion->pcm.store(std::make_shared<Audio>(std::move(*pcm)));
    (*voice)->set_volume(1);
    ASSERT_TRUE(mixer.read(output, 31));
    ASSERT_EQ(reference->resample(2, rate, expected), expected.size());
    EXPECT_EQ(output, expected);
    ASSERT_TRUE(reference->current_time());
    EXPECT_EQ((*voice)->current_time(), *reference->current_time());
    EXPECT_EQ(audio->promotion.use_count(), 1);
}

TEST(MixerTest, EchoFeedsBackSaturatedSamplesAcrossBlocks) {
    Logger logger;
    Mixer mixer(logger, 4, 2);
    auto echo = mixer.echo(0.25f, 2.0f, 0.5f);
    std::array<std::int16_t, 2> samples{20000, -20000};
    ASSERT_TRUE(echo(samples, 1, 2));
    EXPECT_EQ(samples[0], 32767);
    EXPECT_EQ(samples[1], -32768);
    samples.fill(0);
    ASSERT_TRUE(echo(samples, 1, 2));
    EXPECT_EQ(samples[0], 16383);
    EXPECT_EQ(samples[1], -16384);
}

TEST(MixerTest, FiltersPreserveHistoryAcrossBlockBoundaries) {
    constexpr unsigned CHANNELS = 2;
    constexpr std::size_t FRAMES = 24;
    constexpr std::size_t WINDOW = 5;
    std::array<std::int16_t, FRAMES * CHANNELS> input{};
    for (std::size_t i = 0; i != input.size(); ++i)
        input[i] = static_cast<std::int16_t>(static_cast<int>((i * 7919) % 20001) - 10000);
    Logger logger;
    logger.remove_stdout_sink();
    Mixer mixer(logger, 12, CHANNELS);
    for (bool echo : {false, true}) {
        auto whole = input;
        auto split = input;
        auto expected = input;
        if (echo) {
            for (std::size_t frame = 0; frame != FRAMES; ++frame)
                for (unsigned channel = 0; channel != CHANNELS; ++channel) {
                    auto index = frame * CHANNELS + channel;
                    expected[index] = static_cast<std::int16_t>(
                        input[index] * 0.5f +
                        (frame < 3 ? 0.0f : expected[(frame - 3) * CHANNELS + channel] * 0.25f));
                }
        } else {
            for (std::size_t frame = 0; frame != FRAMES; ++frame)
                for (unsigned channel = 0; channel != CHANNELS; ++channel) {
                    std::int64_t sum = 0;
                    for (std::size_t back = 0; back != WINDOW && back <= frame; ++back)
                        sum += input[(frame - back) * CHANNELS + channel];
                    expected[frame * CHANNELS + channel] =
                        static_cast<std::int16_t>(sum / static_cast<std::int64_t>(WINDOW));
                }
        }
        auto fullFilter = echo ? mixer.echo(0.25f, 0.5f, 0.25f) : mixer.low_pass(WINDOW);
        auto splitFilter = echo ? mixer.echo(0.25f, 0.5f, 0.25f) : mixer.low_pass(WINDOW);
        ASSERT_TRUE(fullFilter(whole, FRAMES, CHANNELS));
        std::size_t offset = 0;
        for (auto count : {1u, 7u, 3u, 13u}) {
            ASSERT_TRUE(splitFilter(std::span(split).subspan(offset * CHANNELS, count * CHANNELS),
                                    count, CHANNELS));
            offset += count;
        }
        EXPECT_EQ(whole, split);
        for (std::size_t i = 0; i != expected.size(); ++i)
            EXPECT_LE(std::abs(static_cast<int>(whole[i]) - expected[i]), echo ? 0 : 1)
                << "sample " << i;
    }
}

TEST(AudioTest, ResamplingShortInputPreservesTailAndChannelMapping) {
    auto mono = make_audio(std::array<std::int16_t, 2>{100, 300});
    ASSERT_TRUE(mono);
    std::array<std::int16_t, 14> output;
    output.fill(-777);
    auto count = mono->resample(2, 16, std::span(output).subspan(2, 10));
    ASSERT_EQ(count, 8u);
    EXPECT_EQ(output, (std::array<std::int16_t, 14>{-777, -777, 100, 100, 150, 150, 300, 300, 300,
                                                    300, -777, -777, -777, -777}));
    EXPECT_EQ(mono->current_sample(), 2u);
    EXPECT_EQ(mono->read(output), 0u);

    auto stereo = make_audio(std::array<std::int16_t, 6>{10, 110, 20, 120, 30, 130}, 2);
    ASSERT_TRUE(stereo);
    output.fill(-777);
    ASSERT_EQ(stereo->resample(1, 8, std::span(output).first(5)), 3u);
    EXPECT_EQ(output[0], 10);
    EXPECT_EQ(output[1], 20);
    EXPECT_EQ(output[2], 30);
    EXPECT_TRUE(std::ranges::all_of(std::span(output).subspan(3),
                                    [](std::int16_t sample) { return sample == -777; }));
}

TEST(MixerTest, FailedEffectDoesNotPublishItsScratchOutput) {
    std::array<std::int16_t, 32> input;
    input.fill(1000);
    auto audio = make_audio(input);
    ASSERT_TRUE(audio);
    auto instance = AudioInstance::create(*audio);
    ASSERT_TRUE(instance);
    Logger logger;
    logger.remove_stdout_sink();
    Mixer mixer(logger, 8, 1);
    ASSERT_TRUE(mixer.play(*instance));
    ASSERT_TRUE(mixer.add_effect(
        "broken",
        [](std::span<std::int16_t> buffer, std::size_t,
           unsigned) -> std::expected<void, StarException> {
            std::ranges::fill(buffer, 777);
            return std::unexpected(AudioException("Expected filter failure"));
        },
        0));
    std::array<std::int16_t, 4> output{};
    EXPECT_FALSE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{1000, 1000, 1000, 1000}));
    EXPECT_EQ((*instance)->current_time(), 0.5);
}

TEST(MixerTest, EffectCanRemoveItselfAndChangeNextBufferVolume) {
    std::array<std::int16_t, 32> input;
    input.fill(1000);
    auto audio = make_audio(input);
    ASSERT_TRUE(audio);
    auto instance = AudioInstance::create(*audio);
    ASSERT_TRUE(instance);
    Logger logger;
    logger.remove_stdout_sink();
    Mixer mixer(logger, 8, 1);
    ASSERT_TRUE(mixer.play(*instance));
    ASSERT_TRUE(mixer.add_effect(
        "self",
        [&mixer](std::span<std::int16_t>, std::size_t,
                 unsigned) -> std::expected<void, StarException> {
            mixer.remove_effect("self", 0);
            mixer.set_volume(0.5f, 0);
            return {};
        },
        0));
    std::array<std::int16_t, 4> output{};
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{1000, 1000, 1000, 1000}));
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{1000, 875, 750, 625}));
    ASSERT_TRUE(mixer.update(0));
    ASSERT_TRUE(mixer.read(output, output.size()));
    EXPECT_EQ(output, (std::array<std::int16_t, 4>{500, 500, 500, 500}));
}

TEST(MixerTest, EmptyBlockKeepsFadeInAndResumingEchoPreservesTail) {
    Logger logger;
    Mixer mixer(logger, 8, 1);
    ASSERT_TRUE(mixer.add_effect("echo", mixer.echo(0.5f, 1, 1), 0));
    std::array<std::int16_t, 4> block{};
    ASSERT_TRUE(mixer.read(block, 0));
    ASSERT_TRUE(mixer.update(0));
    ASSERT_TRUE(mixer.has_effect("echo"));
    ASSERT_TRUE(
        mixer.read(block, 4, [](auto samples, auto, auto) -> std::expected<void, StarException> {
            samples[0] = 800;
            return {};
        }));
    mixer.remove_effect("echo", 0.5f);
    ASSERT_TRUE(mixer.read(block, 2));
    ASSERT_TRUE(mixer.resume_effect("echo", 0.5f));
    ASSERT_TRUE(mixer.read(block, 2));
    ASSERT_TRUE(mixer.read(block, 1));
    EXPECT_EQ(block[0], 800);
}
