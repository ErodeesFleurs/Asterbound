import std;
import star.anchor_types;
import star.format;
import star.json;
import star.map;
import star.string;
import star.text_painter;
import star.unicode;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

TEST(TextPositioning, DefaultsAndTranslatedLimitsRoundTrip) {
    EXPECT_EQ(TextPositioning{}.vAnchor, VerticalAnchor::BottomAnchor);
    for (Json config : {Json(JsonObject{}), Json(JsonObject{{"horizontalAnchor", Json()},
                                                            {"verticalAnchor", Json()},
                                                            {"charLimit", Json()}})}) {
        auto parsed = TextPositioning::create(config);
        ASSERT_TRUE(parsed);
        EXPECT_EQ(parsed->hAnchor, HorizontalAnchor::LeftAnchor);
        EXPECT_EQ(parsed->vAnchor, VerticalAnchor::TopAnchor);
        EXPECT_FALSE(parsed->charLimit);
        auto saved = parsed->to_json();
        ASSERT_TRUE(saved);
        auto restored = TextPositioning::create(*saved);
        ASSERT_TRUE(restored);
        EXPECT_FALSE(restored->charLimit);
    }
    for (unsigned limit : {0u, 7u}) {
        auto parsed = TextPositioning::create(JsonObject{{"horizontalAnchor", "RiGhT"},
                                                         {"verticalAnchor", "mId"},
                                                         {"wrapWidth", 60},
                                                         {"charLimit", limit}});
        ASSERT_TRUE(parsed);
        auto saved = parsed->translated({2, -3}).to_json();
        ASSERT_TRUE(saved);
        EXPECT_EQ(saved->get<String>("horizontalAnchor"), String("right"));
        EXPECT_EQ(saved->get<String>("verticalAnchor"), String("mid"));
        auto restored = TextPositioning::create(*saved);
        ASSERT_TRUE(restored);
        EXPECT_EQ(restored->pos, Vec2F(2, -3));
        EXPECT_EQ(restored->charLimit, limit);
        EXPECT_EQ(restored->wrapWidth, 60u);
    }
}

TEST(TextPositioning, RejectsInvalidNamesBeforeReadingNextAxis) {
    for (std::string_view name :
         {std::string_view(), std::string_view("top"), std::string_view("mid\0", 4)}) {
        auto parsed =
            TextPositioning::create(JsonObject{{"horizontalAnchor", name}, {"verticalAnchor", 1}});
        ASSERT_FALSE(parsed);
        EXPECT_TRUE(parsed.error().is<MapException>());
    }
    auto badType = TextPositioning::create(JsonObject{{"verticalAnchor", false}});
    ASSERT_FALSE(badType);
    EXPECT_TRUE(badType.error().is<JsonException>());
    auto malformed =
        TextPositioning::create(JsonObject{{"verticalAnchor", std::string_view("\xff", 1)}});
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<UnicodeException>());
    TextPositioning invalid;
    invalid.hAnchor = static_cast<HorizontalAnchor>(99);
    EXPECT_FALSE(invalid.to_json());
    invalid.hAnchor = HorizontalAnchor::HMidAnchor;
    invalid.vAnchor = static_cast<VerticalAnchor>(99);
    EXPECT_FALSE(invalid.to_json());
}
