import std;
import star.fixed_scheduler;

#include "gtest/gtest.h"

using namespace Star;

namespace {
constexpr auto scheduler_time(double seconds) {
    return std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>(
        std::chrono::duration<double>(seconds));
}
}  // namespace

TEST(RenderTimelineTest, RepeatedFramesAndCatchUpUseOnlyTheLastTickInterval) {
    RenderTimeline timeline;
    auto now = std::chrono::steady_clock::time_point{};
    timeline.update(.02);
    auto first = timeline.sample(.25f, now);
    EXPECT_DOUBLE_EQ(first.time, .005);
    EXPECT_DOUBLE_EQ(first.delta, 0);
    auto repeated = timeline.sample(.75f, now + std::chrono::milliseconds(8));
    EXPECT_DOUBLE_EQ(repeated.time, .015);
    EXPECT_DOUBLE_EQ(repeated.delta, .008);
    timeline.update(.02);
    timeline.update(.01);
    auto caughtUp = timeline.sample(.5f, now + std::chrono::milliseconds(41));
    EXPECT_DOUBLE_EQ(caughtUp.time, .045);
    EXPECT_DOUBLE_EQ(caughtUp.delta, .033);
}

TEST(RenderTimelineTest, PausingHoldsThePoseNotTheDisplayInterval) {
    RenderTimeline timeline;
    auto now = std::chrono::steady_clock::time_point{};
    timeline.update(.02);
    EXPECT_DOUBLE_EQ(timeline.sample(1, now).time, .02);
    timeline.update(0);
    auto paused = timeline.sample(1, now + std::chrono::milliseconds(50));
    EXPECT_DOUBLE_EQ(paused.time, .02);
    EXPECT_DOUBLE_EQ(paused.delta, .05);
    timeline.update(.01);
    EXPECT_DOUBLE_EQ(timeline.sample(.5f, now + std::chrono::milliseconds(60)).time, .025);
}

TEST(FixedSchedulerTest, HighRefreshCanRenderWithoutAnyLogicTick) {
    FixedScheduler scheduler(64.0, 256.0);
    scheduler.reset(scheduler_time(10.0));
    EXPECT_EQ(scheduler.epoch(), 1u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(10.0)), 1.0f);
    for (unsigned frame = 0; frame != 4; ++frame) {
        double now = 10.0 + frame / 256.0;
        EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 0u);
        EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
        EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(now)), 1.0f);
    }
    EXPECT_EQ(scheduler.updates_due(scheduler_time(10.0 + 1.0 / 64.0), 5), 1u);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(10.0 + 1.0 / 64.0)));
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(10.0 + 1.0 / 64.0)), 0.0f);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(10.0 + 5.0 / 256.0), 5), 0u);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(10.0 + 5.0 / 256.0)));
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(10.0 + 5.0 / 256.0)), 0.25f);
    EXPECT_EQ(scheduler.epoch(), 1u);
}

TEST(FixedSchedulerTest, SlowBlockingRenderCatchesUpWithoutAnotherSleep) {
    FixedScheduler scheduler(64.0, 32.0);
    scheduler.reset(scheduler_time(0.0));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(0.0)));

    // The initial present took three logic intervals. Neither logic nor render
    // gets a fresh relative sleep budget after that blocking present.
    double now = 3.0 / 64.0;
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(now)).count(), 0.0);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 3u);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(now)), 0.0f);
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(now)).count(), 1.0 / 64.0);

    now = 5.0 / 64.0;
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(now)).count(), 0.0);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 2u);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
    EXPECT_EQ(scheduler.epoch(), 1u);
}

TEST(FixedSchedulerTest, LowRenderCapDoesNotReduceLogicCadence) {
    FixedScheduler scheduler(64.0, 16.0);
    scheduler.reset(scheduler_time(0.0));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(0.0)));
    for (unsigned tick = 1; tick <= 8; ++tick) {
        double now = tick / 64.0;
        EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 1u);
        EXPECT_EQ(scheduler.begin_render(scheduler_time(now)), tick % 4 == 0);
    }
    EXPECT_EQ(scheduler.epoch(), 1u);
}

TEST(FixedSchedulerTest, BoundedCatchupDropsOnlyWholeOverdueTicks) {
    FixedScheduler scheduler(64.0, 0.0);
    scheduler.reset(scheduler_time(0.0));
    auto updateEpoch = scheduler.update_epoch();
    double now = 4.5 / 64.0;
    EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 0), 1u);
    EXPECT_EQ(scheduler.epoch(), 2u);
    EXPECT_EQ(scheduler.update_epoch(), updateEpoch);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(now)), 0.5f);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 0), 0u);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
    EXPECT_EQ(scheduler.updates_due(scheduler_time(5.0 / 64.0), 0), 1u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(5.0 / 64.0)), 0.0f);

    // maxFrameSkip is the number of EXTRA updates, not the total batch size.
    scheduler.reset(scheduler_time(1.0));
    EXPECT_EQ(scheduler.updates_due(scheduler_time(1.0 + 6.0 / 64.0), 2), 3u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(1.0 + 6.0 / 64.0), 2), 0u);
    EXPECT_EQ(scheduler.epoch(), 4u);
}

TEST(FixedSchedulerTest, MaximumFrameSkipSaturatesAndConsumesOverdueTicks) {
    constexpr double RATE{0x1p36};
    constexpr unsigned MAX_FRAME_SKIP{std::numeric_limits<unsigned>::max()};
    FixedScheduler scheduler{RATE, 0.0};
    scheduler.reset(scheduler_time(0.0));
    auto updateEpoch = scheduler.update_epoch();

    // An eighth of a second accumulates 2^33 ticks without a clock-gap reset.
    auto now = scheduler_time(0.125);
    EXPECT_EQ(scheduler.updates_due(now, MAX_FRAME_SKIP), MAX_FRAME_SKIP);
    EXPECT_EQ(scheduler.update_epoch(), updateEpoch);
    EXPECT_EQ(scheduler.updates_due(now, MAX_FRAME_SKIP), 0u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.125 + 1.0 / RATE), MAX_FRAME_SKIP), 1u);
}

TEST(FixedSchedulerTest, RenderCapSwitchPreservesLogicDeadlineAndPhase) {
    FixedScheduler scheduler(64.0, 128.0);
    scheduler.reset(scheduler_time(0.0));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(0.0)));
    double now = 3.0 / 128.0;
    EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 1u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(now)), 0.5f);
    auto updateEpoch = scheduler.update_epoch();

    auto history = scheduler.epoch();
    scheduler.set_render_rate(32.0, scheduler_time(now));
    EXPECT_EQ(scheduler.epoch(), history);
    EXPECT_EQ(scheduler.update_epoch(), updateEpoch);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 0u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(now)), 0.5f);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
    EXPECT_FALSE(scheduler.begin_render(scheduler_time(now)));
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(now)).count(), 1.0 / 128.0);
    scheduler.set_render_rate(32.0, scheduler_time(now));
    EXPECT_EQ(scheduler.epoch(), history);

    scheduler.set_render_rate(0.0, scheduler_time(now));
    EXPECT_EQ(scheduler.epoch(), history);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(now)).count(), 0.0);
    EXPECT_DOUBLE_EQ(scheduler.update_sleep_time(scheduler_time(now)).count(), 1.0 / 128.0);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(4.0 / 128.0), 5), 1u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(4.0 / 128.0)), 0.0f);
}

TEST(FixedSchedulerTest, StepChangeDoesNotReissueAReservedDisplaySlot) {
    FixedScheduler scheduler(60.0, 32.0);
    scheduler.reset(scheduler_time(1.0));
    ASSERT_TRUE(scheduler.begin_render(scheduler_time(1.0)));
    scheduler.set_update_rate(128.0, scheduler_time(1.0 + 1.0 / 128.0));
    EXPECT_EQ(scheduler.updates_due(scheduler_time(1.0 + 2.0 / 128.0), 5), 1u);
    EXPECT_FALSE(scheduler.begin_render(scheduler_time(1.0 + 3.0 / 128.0)));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(1.0 + 4.0 / 128.0)));
}

TEST(FixedSchedulerTest, ExactRoundedCatchupDoesNotLeaveAMicroTick) {
    FixedScheduler scheduler(60.0, 60.0);
    scheduler.reset(scheduler_time(1.0));
    ASSERT_TRUE(scheduler.begin_render(scheduler_time(1.0)));
    // Adding 1/60 twice to 1.0 rounds down, so second - first < 1/60.
    auto second = scheduler_time(0x1.0888888888888p+0);
    EXPECT_EQ(scheduler.updates_due(second, 5), 2u);
    EXPECT_NEAR(scheduler.interpolation(second), 0.0f, 1e-6f);
    EXPECT_TRUE(scheduler.begin_render(second));
    auto later = second + std::chrono::microseconds(1);
    EXPECT_EQ(scheduler.updates_due(later, 5), 0u);
    EXPECT_FALSE(scheduler.begin_render(later));
}

TEST(FixedSchedulerTest, DisplayCadenceAndBackpressureDoNotChangeTheTickSequence) {
    for (double rate : {0.0, 30.0, 60.0, 90.0, 117.5, 120.0, 144.0, 165.0, 240.0, 360.0}) {
        SCOPED_TRACE(rate);
        FixedScheduler scheduler(60.0, rate);
        auto start = scheduler_time(1000.0);
        scheduler.reset(start);
        unsigned ticks = 0;
        unsigned frames = 0;
        auto available = start;
        for (unsigned us = 0; us < 1'000'000; us += 500) {
            auto now = start + std::chrono::microseconds(us);
            ticks += scheduler.updates_due(now, 1);
            if (now < available) {
                EXPECT_GT(scheduler.update_sleep_time(now).count(), 0.0);
                continue;
            }
            if (!scheduler.begin_render(now))
                continue;
            ++frames;
            if (ticks) {
                double sampled = ticks - 1 + scheduler.interpolation(now);
                EXPECT_NEAR(sampled, us * 0.000060 - 1.0, 1e-5);
            }
            if (rate == 0.0)
                available = now + std::chrono::milliseconds(50);
        }
        EXPECT_EQ(frames, rate == 0.0 ? 20u : static_cast<unsigned>(std::ceil(rate)));
        EXPECT_EQ(ticks, 59u);
        EXPECT_EQ(scheduler.epoch(), 1u);
    }
}

TEST(FixedSchedulerTest, LongClockGapAndClockReversalResetPresentation) {
    FixedScheduler scheduler(64.0, 128.0);
    scheduler.reset(scheduler_time(1.0));
    EXPECT_EQ(scheduler.updates_due(scheduler_time(1.0 + 1.0 / 64.0), 5), 1u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(1.0 + 1.0 / 64.0)), 0.0f);

    EXPECT_EQ(scheduler.updates_due(scheduler_time(2.0), 5), 1u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(2.0), 5), 0u);
    EXPECT_EQ(scheduler.epoch(), 2u);
    EXPECT_EQ(scheduler.update_epoch(), 2u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(2.0)), 0.0f);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(2.0)));
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(2.0)).count(), 1.0 / 128.0);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(2.0 + 1.0 / 64.0), 5), 1u);

    EXPECT_EQ(scheduler.updates_due(scheduler_time(1.5), 5), 1u);
    EXPECT_EQ(scheduler.epoch(), 3u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(1.5)), 0.0f);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(1.5)));
}

TEST(FixedSchedulerTest, LongPresentResetsInsteadOfAccumulatingDebt) {
    FixedScheduler scheduler(64.0, 128.0);
    scheduler.reset(scheduler_time(0.0));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(0.0)));
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(1.0)).count(), 0.0);
    EXPECT_EQ(scheduler.epoch(), 2u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(1.0), 5), 1u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(1.0)), 0.0f);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(1.0)));
}

TEST(FixedSchedulerTest, RepeatedSlowPresentsCannotStarveSimulation) {
    FixedScheduler scheduler(60.0, 0.0);
    scheduler.reset(scheduler_time(0.0));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(0.0)));
    for (unsigned frame = 1; frame <= 8; ++frame) {
        double now = frame * 0.375;
        EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(now)).count(), 0.0);
        EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 1u);
        EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
    }
}

TEST(FixedSchedulerTest, UpdateRateChangeRebasesWithoutAnImmediateExtraTick) {
    FixedScheduler scheduler(64.0, 128.0);
    scheduler.reset(scheduler_time(0.0));
    EXPECT_EQ(scheduler.updates_due(scheduler_time(1.0 / 64.0), 5), 1u);
    scheduler.set_update_rate(64.0, scheduler_time(3.0 / 128.0));
    EXPECT_EQ(scheduler.epoch(), 1u);

    double now = 3.0 / 128.0;
    scheduler.set_update_rate(128.0, scheduler_time(now));
    EXPECT_EQ(scheduler.epoch(), 2u);
    EXPECT_EQ(scheduler.update_epoch(), 2u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 0u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(now)), 1.0f);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(now)));
    EXPECT_EQ(scheduler.updates_due(scheduler_time(4.0 / 128.0), 5), 1u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(scheduler_time(4.0 / 128.0)), 0.0f);
}

TEST(FixedSchedulerTest, InvalidConstructorRatesFallBackIndependently) {
    auto start = scheduler_time(0.0);
    for (double invalid :
         {0.0, -1.0, std::numeric_limits<double>::infinity(),
          std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::denorm_min()}) {
        SCOPED_TRACE(invalid);

        FixedScheduler invalidUpdate{invalid, 128.0};
        invalidUpdate.reset(start);
        EXPECT_TRUE(invalidUpdate.begin_render(start));
        EXPECT_FALSE(invalidUpdate.begin_render(start));
        EXPECT_EQ(invalidUpdate.updates_due(scheduler_time(1.0 / 64.0), 5), 0u);
        EXPECT_EQ(invalidUpdate.updates_due(scheduler_time(1.0 / 60.0), 5), 1u);

        FixedScheduler invalidRender{64.0, invalid};
        invalidRender.reset(start);
        EXPECT_TRUE(invalidRender.begin_render(start));
        EXPECT_TRUE(invalidRender.begin_render(start));
        EXPECT_EQ(invalidRender.updates_due(scheduler_time(1.0 / 64.0), 5), 1u);
    }
}

TEST(FixedSchedulerTest, SubUlpPeriodsDoNotMakeTheSameInstantDueTwice) {
    constexpr double ORIGIN{0x1p40};
    constexpr double RATE{0x1p900};
    FixedScheduler scheduler{RATE, RATE};
    auto start = scheduler_time(ORIGIN);
    scheduler.reset(start);

    EXPECT_EQ(scheduler.updates_due(start, 5), 0u);
    EXPECT_EQ(scheduler.updates_due(start, 5), 0u);
    EXPECT_TRUE(scheduler.begin_render(start));
    EXPECT_FALSE(scheduler.begin_render(start));

    auto later = scheduler_time(std::nextafter(ORIGIN, std::numeric_limits<double>::max()));
    EXPECT_GT(scheduler.updates_due(later, 5), 0u);
    EXPECT_EQ(scheduler.updates_due(later, 5), 0u);
    EXPECT_TRUE(scheduler.begin_render(later));
    EXPECT_FALSE(scheduler.begin_render(later));
}

TEST(FixedSchedulerTest, InvalidRateChangesLeaveTheScheduleUntouched) {
    FixedScheduler scheduler{64.0, 128.0};
    scheduler.reset(scheduler_time(0.0));
    auto tick = scheduler_time(1.0 / 64.0);
    ASSERT_EQ(scheduler.updates_due(tick, 5), 1u);
    ASSERT_TRUE(scheduler.begin_render(tick));
    auto epoch = scheduler.epoch();
    auto updateEpoch = scheduler.update_epoch();
    auto now = scheduler_time(5.0 / 256.0);

    for (double invalid :
         {-1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(),
          std::numeric_limits<double>::denorm_min()}) {
        scheduler.set_render_rate(invalid, now);
        scheduler.set_update_rate(invalid, now);
    }
    scheduler.set_update_rate(0.0, now);

    EXPECT_EQ(scheduler.epoch(), epoch);
    EXPECT_EQ(scheduler.update_epoch(), updateEpoch);
    EXPECT_FLOAT_EQ(scheduler.interpolation(now), 0.25f);
    EXPECT_FALSE(scheduler.begin_render(now));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(3.0 / 128.0)));
    EXPECT_EQ(scheduler.updates_due(scheduler_time(2.0 / 64.0), 5), 1u);
}

TEST(FixedScheduler, InFlightFrameWaitUsesOnlyLogicDeadline) {
    FixedScheduler scheduler(60.0, 0.0);
    scheduler.reset(scheduler_time(0.0));
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(0.0)).count(), 0.0);
    EXPECT_NEAR(scheduler.update_sleep_time(scheduler_time(0.0)).count(), 1.0 / 60.0, 1e-12);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.02), 5), 1u);
    EXPECT_NEAR(scheduler.update_sleep_time(scheduler_time(0.02)).count(), 1.0 / 30.0 - 0.02,
                1e-12);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.4), 5), 1u);
    EXPECT_GT(scheduler.update_sleep_time(scheduler_time(0.4)).count(), 0.0);
}

TEST(FixedSchedulerTest, LowRateIdleWaitStillServicesTheOuterLoop) {
    FixedScheduler scheduler(1.0, 1.0);
    scheduler.reset(scheduler_time(0.0));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(0.0)));
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(scheduler_time(0.0)).count(),
                     FixedScheduler::MAXIMUM_SLEEP.count());
    for (unsigned poll = 1; poll < 8; ++poll) {
        double now = poll / 8.0;
        EXPECT_EQ(scheduler.updates_due(scheduler_time(now), 5), 0u);
        EXPECT_FALSE(scheduler.begin_render(scheduler_time(now)));
        EXPECT_LE(scheduler.sleep_time(scheduler_time(now)), FixedScheduler::MAXIMUM_SLEEP);
    }
    EXPECT_EQ(scheduler.updates_due(scheduler_time(1.0), 5), 1u);
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(1.0)));
    EXPECT_EQ(scheduler.epoch(), 1u);
}

TEST(FixedSchedulerTest, QuantizedMicrosecondInputsKeepAbsoluteDeadlines) {
    FixedScheduler scheduler(64.0, 32.0);
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::microseconds> start(
        std::chrono::microseconds(9'876'543'210'987));
    scheduler.reset(start);
    EXPECT_TRUE(scheduler.begin_render(start));
    EXPECT_EQ(scheduler.updates_due(start + std::chrono::microseconds(15'624), 5), 0u);
    EXPECT_EQ(scheduler.updates_due(start + std::chrono::microseconds(15'625), 5), 1u);
    EXPECT_FLOAT_EQ(scheduler.interpolation(start + std::chrono::microseconds(15'625)), 0.0f);
    EXPECT_FALSE(scheduler.begin_render(start + std::chrono::microseconds(31'249)));
    EXPECT_TRUE(scheduler.begin_render(start + std::chrono::microseconds(31'250)));
    EXPECT_EQ(scheduler.updates_due(start + std::chrono::microseconds(31'250), 5), 1u);
    EXPECT_EQ(scheduler.epoch(), 1u);
}

TEST(FixedSchedulerTest, NonBinaryPeriodsRetainTheirDeadlinesAfterLatePolls) {
    FixedScheduler scheduler{60.0, 144.0};
    auto start = scheduler_time(0.0);
    scheduler.reset(start);
    ASSERT_TRUE(scheduler.begin_render(start));

    // Poll a microsecond either side of the rounded deadlines. The first late
    // poll must consume only one slot and leave the second slot on schedule.
    EXPECT_FALSE(scheduler.begin_render(scheduler_time(0.006944)));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(0.013888)));
    EXPECT_FALSE(scheduler.begin_render(scheduler_time(0.013888)));
    EXPECT_TRUE(scheduler.begin_render(scheduler_time(0.013889)));

    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.016666), 5), 0u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.033333), 5), 1u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.033333), 5), 0u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.033334), 5), 1u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.049999), 5), 0u);
    EXPECT_EQ(scheduler.updates_due(scheduler_time(0.050000), 5), 1u);
}
