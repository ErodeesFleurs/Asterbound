import star.json;
import star.json_extra;
import star.list;
import star.string_view;
import star.io_device;
import star.string;
import star.file;
import star.format;
import std;
import star.assets;
import star.audio;
import star.buffer;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.lua;
import star.lua_game_converters;
import star.mixer;
import star.algorithm;

#include "gtest/gtest.h"

import star.test_assets;

using namespace Star;

const GameTestRegistration ASSETS_WAV_SIGNATURES_AND_PCM_SAMPLES(
    "AssetsTest", "WavSignaturesAndPcmSamples", [](GameTest&) {
        auto bytes = PCM_TEST_WAVE;
        auto device = [&]() -> std::expected<std::unique_ptr<Buffer>, StarException> {
            auto buffer = std::make_unique<Buffer>();
            auto written =
                buffer->write_full({reinterpret_cast<char const*>(bytes.data()), bytes.size()});
            if (!written)
                return std::unexpected(std::move(written.error()));
            auto sought = buffer->seek(0);
            if (!sought)
                return std::unexpected(std::move(sought.error()));
            return buffer;
        };
        auto input = device();
        ASSERT_TRUE(input);
        auto audio = Audio::create(std::move(*input), "signature-regression.wav");
        ASSERT_TRUE(audio);
        EXPECT_FALSE(audio->compressed());
        EXPECT_EQ(audio->channels(), 1u);
        EXPECT_EQ(audio->sample_rate(), 8000u);
        std::array<std::int16_t, 2> samples{};
        auto read = audio->read(samples);
        ASSERT_TRUE(read);
        ASSERT_EQ(*read, samples.size());
        EXPECT_EQ(samples[0], 0x1234);
        EXPECT_EQ(samples[1], -2);

        ASSERT_TRUE(audio->seek_sample(1));
        auto cloned = audio->clone();
        ASSERT_TRUE(cloned);
        ASSERT_TRUE(audio->seek_sample(0));
        EXPECT_EQ(cloned->current_sample(), 1u);
        Audio moved(std::move(*audio));
        *audio = std::move(*cloned);
        // Replacing the original decoder must not invalidate a clone's shared PCM storage.
        ASSERT_TRUE(audio->seek_sample(0));
        moved = std::move(*audio);
        EXPECT_FALSE(moved.seek_sample(3));
        EXPECT_EQ(moved.current_sample(), 0u);
        read = moved.read(samples);
        ASSERT_TRUE(read);
        EXPECT_EQ(*read, samples.size());
        EXPECT_EQ(samples[0], 0x1234);
        EXPECT_EQ(samples[1], -2);

        // High-bit signature bytes must be classified as unsigned characters.
        bytes[12] = 0xff;
        auto invalidFmtInput = device();
        ASSERT_TRUE(invalidFmtInput);
        auto invalidFmt = Audio::create(std::move(*invalidFmtInput), "invalid-fmt.wav");
        ASSERT_FALSE(invalidFmt);
        EXPECT_TRUE(invalidFmt.error().is<AudioException>());
        bytes[12] = 'f';
        bytes[36] = 0x80;
        auto invalidDataInput = device();
        ASSERT_TRUE(invalidDataInput);
        auto invalidData = Audio::create(std::move(*invalidDataInput), "invalid-data.wav");
        ASSERT_FALSE(invalidData);
        EXPECT_TRUE(invalidData.error().is<AudioException>());
    });

const GameTestRegistration
    AUDIO_MIXER_GROUP_BINDINGS("AssetsTest", "AudioMixerGroupLuaContract", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto input = (*assets)->open_file("/sfx/interface/voice_on.ogg");
        ASSERT_TRUE(input);
        auto audio = Audio::create(std::move(*input), "mixer-group.ogg");
        ASSERT_TRUE(audio);
        auto instance = AudioInstance::create(*audio);
        ASSERT_TRUE(instance);
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto context = (*engine)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->set("audio", *instance));
        ASSERT_TRUE(context->load(R"LUA(
    function selectGroup(group)
      audio:setMixerGroup(group)
      return audio:mixerGroup()
    end
  )LUA"));
        struct GroupCase {
            std::string_view input;
            std::string_view canonical;
            MixerGroup group;
        };
        for (auto const& [inputName, canonical, group] :
             std::to_array<GroupCase>({{"eFfEcTs", "Effects", MixerGroup::Effects},
                                       {"MUSIC", "Music", MixerGroup::Music},
                                       {"cinematic", "Cinematic", MixerGroup::Cinematic},
                                       {"Instruments", "Instruments", MixerGroup::Instruments}})) {
            auto selected = context->invoke_path<String>("selectGroup", String(inputName));
            ASSERT_TRUE(selected);
            EXPECT_EQ((*instance)->mixer_group(), group);
            EXPECT_EQ(selected->utf8(), canonical);
        }
        for (auto const& invalid :
             {String("unknown"), String("Músic"), String(std::string("Music\0Effects", 13)),
              String(std::string(1, static_cast<char>(0xff)))}) {
            auto selected = context->invoke_path<String>("selectGroup", invalid);
            EXPECT_FALSE(selected);
            EXPECT_EQ((*instance)->mixer_group(), MixerGroup::Instruments);
        }
        auto recovered = context->invoke_path<String>("selectGroup", String("effects"));
        ASSERT_TRUE(recovered);
        EXPECT_EQ(*recovered, "Effects");
        EXPECT_EQ((*instance)->mixer_group(), MixerGroup::Effects);
    });

const GameTestRegistration ASSETS_OGG_CLONE_LIFETIMES(
    "AssetsTest", "OggCloneIndependentCursorsAndLifetime", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto input = (*assets)->open_file("/sfx/interface/voice_on.ogg");
        ASSERT_TRUE(input);
        auto created = Audio::create(std::move(*input), "clone-lifetime.ogg");
        ASSERT_TRUE(created);
        std::optional<Audio> owner(std::move(*created));
        ASSERT_TRUE(owner->compressed());
        auto total = owner->total_samples();
        ASSERT_TRUE(total);
        ASSERT_GT(*total, 0u);
        ASSERT_TRUE(owner->seek_sample(*total / 2));
        auto cloned = owner->clone();
        ASSERT_TRUE(cloned);
        EXPECT_EQ(cloned->current_sample(), *total / 2);
        ASSERT_TRUE(owner->seek_sample(0));
        EXPECT_EQ(cloned->current_sample(), *total / 2);

        // A rejected seek leaves the original decoder usable at its existing cursor.
        EXPECT_FALSE(owner->seek_sample(*total + 1));
        EXPECT_EQ(owner->current_sample(), 0u);
        std::array<std::int16_t, 64> original{};
        auto read = owner->read(original);
        ASSERT_TRUE(read);
        ASSERT_GT(*read, 0u);
        owner.reset();
        ASSERT_TRUE(cloned->seek_sample(0));
        std::array<std::int16_t, 64> replay{};
        auto replayed = cloned->read(replay);
        ASSERT_TRUE(replayed);
        EXPECT_EQ(*replayed, *read);
        EXPECT_EQ(replay, original);

        auto pivot = *total / 2;
        ASSERT_TRUE(cloned->seek_sample(pivot));
        auto compressedReference = cloned->clone();
        ASSERT_TRUE(compressedReference);
        std::array<std::int16_t, 64> suffix{};
        auto suffixCount = compressedReference->read(suffix);
        ASSERT_TRUE(suffixCount);
        ASSERT_TRUE(cloned->uncompress());
        EXPECT_EQ(cloned->total_samples(), *total);
        EXPECT_EQ(cloned->current_sample(), pivot);
        replay.fill(0);
        replayed = cloned->read(replay);
        ASSERT_TRUE(replayed);
        EXPECT_EQ(*replayed, *suffixCount);
        EXPECT_EQ(replay, suffix);

        ASSERT_TRUE(compressedReference->seek_sample(*total));
        ASSERT_TRUE(compressedReference->uncompress());
        EXPECT_EQ(compressedReference->total_samples(), *total);
        EXPECT_EQ(compressedReference->current_sample(), *total);
        EXPECT_EQ(compressedReference->read(replay), 0u);

        ASSERT_TRUE(cloned->seek_sample(0));
        ASSERT_TRUE(cloned->uncompress());
        EXPECT_FALSE(cloned->compressed());
        ASSERT_TRUE(cloned->seek_sample(0));
        auto pcmClone = cloned->clone();
        ASSERT_TRUE(pcmClone);
        Audio moved(std::move(*pcmClone));
        *cloned = std::move(moved);
        replay.fill(0);
        replayed = cloned->read(replay);
        ASSERT_TRUE(replayed);
        EXPECT_EQ(*replayed, *read);
        EXPECT_EQ(replay, original);
    });
