#include "gtest/gtest.h"

import std;
import star.bi_map;
import star.game_types;
import star.humanoid;
import star.string;
import star.string_view;

using namespace Star;

namespace {

TEST(HumanoidEmoteTest, WireAndAssetLayout) {
    struct ExpectedDescription {
        std::string_view name;
        std::string_view frame;
        bool cyclic;
    };
    constexpr ExpectedDescription EXPECTED[] =
        {{"Idle", "idle", false},     {"Blabbering", "blabber", true},
         {"Shouting", "shout", true}, {"Happy", "happy", false},
         {"Sad", "sad", true},        {"NEUTRAL", "neutral", false},
         {"Laugh", "laugh", true},    {"Annoyed", "annoyed", false},
         {"Oh", "oh", false},         {"OOOH", "oooh", false},
         {"Blink", "blink", false},   {"Wink", "wink", false},
         {"Eat", "eat", true},        {"Sleep", "sleep", true}};
    static_assert(std::size(EXPECTED) == EMOTE_SIZE);
    for (std::size_t i = 0; i < EMOTE_SIZE; ++i) {
        auto emote = static_cast<HumanoidEmote>(i);
        auto name = enum_name<HUMANOID_EMOTE_NAMES>(emote);
        ASSERT_TRUE(name);
        EXPECT_EQ(*name, EXPECTED[i].name);
        EXPECT_EQ(EMOTE_DESCRIPTIONS[i].frame, EXPECTED[i].frame);
        EXPECT_EQ(Humanoid::HumanoidTiming::cyclic_emote_state(emote), EXPECTED[i].cyclic);
    }
}

}  // namespace
