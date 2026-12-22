import std;
import star.ambient;
import star.json;
import star.list;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

TEST(AmbientConfigTest, TrackConfiguration) {
    Json config =
        JsonObject{{"day",
                    JsonObject{{"tracks", JsonArray{"bird.ogg", "/music/rain.ogg", "bird.ogg"}}}},
                   {"night", JsonObject{}},
                   {"loops", 0}};
    auto parsed = AmbientNoisesDescription::create(config, "/biomes/test.biome");
    ASSERT_TRUE(parsed);
    EXPECT_EQ(parsed->daySounds.tracks,
              (StringList{"/biomes/bird.ogg", "/music/rain.ogg", "/biomes/bird.ogg"}));
    EXPECT_TRUE(parsed->nightSounds.tracks.empty());
    EXPECT_EQ(parsed->trackLoops, 0);
    auto stored = parsed->to_json();
    auto restored = AmbientNoisesDescription::create(stored);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored->to_json(), stored);
    auto defaults = AmbientNoisesDescription::create(JsonObject{});
    ASSERT_TRUE(defaults);
    EXPECT_EQ(defaults->trackLoops, -1);
    EXPECT_FALSE(AmbientTrackGroup::create(JsonObject{{"tracks", Json{}}}));
    EXPECT_FALSE(AmbientTrackGroup::create(JsonObject{{"tracks", JsonArray{"valid", 42}}}));
}
