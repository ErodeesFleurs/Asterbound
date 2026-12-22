#if defined(__linux__)
import std;
import star.scroll_area;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

TEST(ScrollAreaRepeat, HoldDistanceDoesNotDependOnRenderRate) {
    using namespace std::chrono;
    auto const start = steady_clock::time_point{};
    Vec2I const down{0, -1};
    for (auto hz : {30, 60, 144, 240}) {
        SCOPED_TRACE(hz);
        ScrollArea::ButtonRepeat repeat;
        Vec2I offset = repeat.advance(down, 1, 7, start);
        EXPECT_EQ(offset, Vec2I(0, -7));
        for (int frame = 1; frame <= hz; ++frame)
            offset += repeat.advance(down, 1, 7, start + microseconds(1000000 * frame / hz));
        EXPECT_EQ(offset, Vec2I(0, -77));
        EXPECT_EQ(repeat.advance(down, 1, 7, start + seconds(4)), Vec2I(0, -7));
    }

    ScrollArea::ButtonRepeat repeat;
    EXPECT_EQ(repeat.advance(down, 1, 7, start), Vec2I(0, -7));
    EXPECT_EQ(repeat.advance(down, 1, 7, start + milliseconds(14)), Vec2I());
    EXPECT_EQ(repeat.advance(down, 2, 7, start + milliseconds(15)), Vec2I(0, -7));
    EXPECT_EQ(repeat.advance(down, 2, 7, start + milliseconds(16)), Vec2I());
    EXPECT_EQ(repeat.advance({1, 0}, 2, 7, start + milliseconds(16)), Vec2I(7, 0));
    EXPECT_EQ(repeat.advance({1, 0}, 2, 7, start + milliseconds(30)), Vec2I());
    EXPECT_EQ(repeat.advance({1, 0}, 2, 7, start + milliseconds(31)), Vec2I(1, 0));
}
#endif
