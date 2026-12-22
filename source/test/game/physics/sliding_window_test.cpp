import std;
import star.format;
import star.game_timers;

#include "gtest/gtest.h"

using namespace Star;

namespace {

TEST(SlidingWindow, RejectsInvalidConfiguration) {
    static_assert(!std::default_initializable<SlidingWindow>);
    auto empty = SlidingWindow::create(1, 0, 0);
    ASSERT_FALSE(empty);
    EXPECT_NE(std::string_view(empty.error().what()).find("immersionResolution"),
              std::string_view::npos);
    EXPECT_FALSE(SlidingWindow::create(1, std::numeric_limits<std::size_t>::max(), 0));
    EXPECT_FALSE(SlidingWindow::create(-1, 1, 0));
    EXPECT_FALSE(SlidingWindow::create(0, 1, 0));
    constexpr float INFINITE_WINDOW = std::numeric_limits<float>::infinity();
    constexpr float NAN_SAMPLE = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SlidingWindow::create(INFINITE_WINDOW, 1, 0));
    EXPECT_FALSE(SlidingWindow::create(1, 1, NAN_SAMPLE));
}

TEST(SlidingWindow, FailedSampleConsumesPeriodWithoutReplacingSlot) {
    auto window = SlidingWindow::create(3, 3, -1);
    ASSERT_TRUE(window);
    int calls = 0;
    auto fail = [&]() -> std::expected<float, StarException> {
        ++calls;
        return std::unexpected(StarException("liquid query failed"));
    };
    ASSERT_TRUE(window->update(0.75f, fail));
    EXPECT_EQ(calls, 0);
    EXPECT_FALSE(window->update(0.25f, fail));
    ASSERT_TRUE(window->update(0.75f, fail));
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(window->average(), -1);

    // Slots 1, 2, 0 receive the samples. Physical-order float addition loses
    // the unit in (1 + 2^24) - 2^24; chronological or double sums retain it.
    for (float value : {0x1p24f, -0x1p24f, 1.f}) {
        ASSERT_TRUE(window->update(10.f, [value, &calls]() -> std::expected<float, StarException> {
            ++calls;
            return value;
        }));
    }
    EXPECT_EQ(calls, 4);
    EXPECT_EQ(window->average(), 0);
}

}  // namespace
