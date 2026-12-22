import std;
import star.audio;
import star.buffer;
import star.format;
import star.io_device;
import star.string;
import star.test_wave;

#include "gtest/gtest.h"

using namespace Star;

TEST(AssetsTest, WavSignaturesAndPcmSamples) {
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
}
