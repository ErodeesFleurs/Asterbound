import std;
import star.dungeon_tmx_part;
import star.json;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

namespace {

using namespace Star::dungeon;

TEST(DungeonTmxLayerTest, ChecksFiniteLayerBoundsAndExactPayloadLength) {
    auto layer = [](std::int64_t w, std::int64_t h, std::int64_t x, std::int64_t y, Json data) {
        return TmxTileLayer::create(JsonObject{{"name", "front"},
                                               {"width", w},
                                               {"height", h},
                                               {"x", x},
                                               {"y", y},
                                               {"data", std::move(data)}});
    };
    constexpr auto LAST = std::numeric_limits<int>::max();
    EXPECT_TRUE(layer(1, 1, LAST, LAST, JsonArray{0}));
    EXPECT_FALSE(layer(2, 1, LAST, 0, JsonArray{0, 0}));
    EXPECT_FALSE(layer(1, 2, 0, LAST, JsonArray{0, 0}));
    EXPECT_FALSE(layer(1, 1, 0, static_cast<std::int64_t>(LAST) + 1, JsonArray{0}));
    EXPECT_FALSE(layer(-1, 1, 0, 0, JsonArray{}));
    EXPECT_FALSE(layer(0, 3, 0, 0, JsonArray{}));
    EXPECT_FALSE(layer(65536, 65536, 0, 0, JsonArray{}));
    EXPECT_FALSE(layer(1, 1, 0, 0, JsonArray{0, 0}));
    EXPECT_FALSE(layer(1, 1, 0, 0, JsonArray{std::int64_t{1} << 32}));
    for (String const& data :
         {String("AAAA"), String("AQAA4CE="), String("AQAA4CEh"), String("AQAA4CEhIQ==")})
        EXPECT_FALSE(TmxTileLayer::create(JsonObject{{"name", "front"},
                                                     {"width", 1},
                                                     {"height", 1},
                                                     {"compression", ""},
                                                     {"data", data}}));
}

}  // namespace
