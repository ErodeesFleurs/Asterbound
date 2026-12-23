import std;
import star.game_types;
import star.interpolation_tracker;
import star.json;
import star.map;
import star.string;
import star.test_check;

#include "gtest/gtest.h"

using namespace Star;

TEST(GameTimingTest, SnapshotRetainsItsValuesAndServerStepIsIndependent) {
    GameTiming timing;
    auto const initial = timing.client_snapshot();
    EXPECT_FLOAT_EQ(initial.timeStep, 1.0f / 60.0f);
    EXPECT_FLOAT_EQ(initial.timeScale, 1.0f);
    EXPECT_FLOAT_EQ(timing.server_time_step(), 1.0f / 60.0f);

    timing.set_time_scale(0.0f);
    EXPECT_FLOAT_EQ(timing.client_snapshot().scaled_time_step(), 0.0f);
    timing.set_time_step(0.125f);
    EXPECT_FLOAT_EQ(timing.time_step(), 0.125f);
    EXPECT_FLOAT_EQ(timing.time_scale(), 0.0f);
    timing.set_time_scale(1.5f);
    EXPECT_FLOAT_EQ(timing.server_time_step(), 1.0f / 60.0f);

    timing.set_server_time_step(0.25f);
    auto const current = timing.client_snapshot();
    EXPECT_FLOAT_EQ(current.timeStep, 0.125f);
    EXPECT_FLOAT_EQ(current.timeScale, 1.5f);
    EXPECT_FLOAT_EQ(current.scaled_time_step(), 0.1875f);
    EXPECT_FLOAT_EQ(timing.server_time_step(), 0.25f);
    EXPECT_FLOAT_EQ(initial.scaled_time_step(), 1.0f / 60.0f);
}

TEST(GameTimingTest, ConcurrentWritersPreserveBothChanges) {
    GameTiming timing;
    constexpr int ROUNDS = 1024;
    std::barrier phase(3);
    std::jthread stepWriter([&] {
        for (int i = 1; i <= ROUNDS; ++i) {
            phase.arrive_and_wait();
            timing.set_time_step(static_cast<float>(i));
            phase.arrive_and_wait();
        }
    });
    std::jthread scaleWriter([&] {
        for (int i = 1; i <= ROUNDS; ++i) {
            phase.arrive_and_wait();
            timing.set_time_scale(static_cast<float>(i));
            phase.arrive_and_wait();
        }
    });
    for (int i = 1; i <= ROUNDS; ++i) {
        phase.arrive_and_wait();
        phase.arrive_and_wait();
        auto const snapshot = timing.client_snapshot();
        EXPECT_EQ(snapshot.timeStep, static_cast<float>(i)) << "round " << i;
        EXPECT_EQ(snapshot.timeScale, static_cast<float>(i)) << "round " << i;
    }
}

TEST(GameTimingTest, SnapshotNeverMixesDifferentPublications) {
    GameTiming timing;
    timing.set_time_step(0.0f);
    timing.set_time_scale(0.0f);
    constexpr int ROUNDS = 32'768;
    std::barrier start(2);
    std::jthread writer([&] {
        start.arrive_and_wait();
        for (int i = 1; i <= ROUNDS; ++i) {
            timing.set_time_step(static_cast<float>(i));
            timing.set_time_scale(static_cast<float>(i));
        }
    });
    start.arrive_and_wait();
    for (int i = 0; i != ROUNDS; ++i) {
        auto const snapshot = timing.client_snapshot();
        ASSERT_TRUE(snapshot.timeStep == snapshot.timeScale ||
                    snapshot.timeStep == snapshot.timeScale + 1.0f)
            << snapshot.timeStep << ", " << snapshot.timeScale;
    }
}

TEST(InterpolationTracker, ConfigBoundsAndFirstError) {
    auto reject = [](std::string_view key, Json const& value) {
        auto result = InterpolationTracker::from_config(JsonObject{{String(key), value}});
        test_check(!result && result.error().is<JsonException>() &&
                       result.error().what().contains(key),
                   key);
    };
    for (auto bits : {0x7ff8000000000001ull, 0x7ff0000000000000ull, 0xfff0000000000000ull}) {
        volatile std::uint64_t input = bits;
        Json invalid(std::bit_cast<double>(static_cast<std::uint64_t>(input)));
        auto stored = invalid.as<double>();
        if (!test_check(stored && std::bit_cast<std::uint64_t>(*stored) == bits,
                        "nonfinite fixture bits"))
            return;
        for (std::string_view key : {"entityUpdateDelta", "stepLead", "extrapolationHint",
                                     "stepTrackFactor", "stepMaxDistance"})
            reject(key, invalid);
    }
    auto const maxInterval = static_cast<double>(std::numeric_limits<float>::max()) * 60;
    auto const maxHint = std::numeric_limits<unsigned>::max();
    reject("entityUpdateDelta", -0.25);
    reject("entityUpdateDelta", 0x1p-200);
    reject("entityUpdateDelta", std::nextafter(maxInterval, std::numeric_limits<double>::max()));
    reject("extrapolationHint", -1);
    reject("extrapolationHint", std::ldexp(1.0, std::numeric_limits<unsigned>::digits));
    reject("stepMaxDistance", -1);
    auto limits = InterpolationTracker::from_config(JsonObject{{"interpolationEnabled", true},
                                                               {"entityUpdateDelta", maxInterval},
                                                               {"extrapolationHint", maxHint}});
    test_check(limits && limits->entity_update_delta() == std::numeric_limits<float>::max() &&
                   limits->extrapolation_hint() == maxHint,
               "inclusive float and unsigned maxima");
    auto fraction = InterpolationTracker::from_config(
        JsonObject{{"interpolationEnabled", true}, {"extrapolationHint", 7.75}});
    test_check(fraction && fraction->extrapolation_hint() == 7,
               "existing fractional hint truncation");

    // Compare the exact first diagnostic with that key in isolation, regardless
    // of the hash table's iteration order or which later field would also fail.
    std::array<std::pair<String, Json>, 6> const badFields{{{"interpolationEnabled", 1},
                                                            {"entityUpdateDelta", -3},
                                                            {"stepLead", JsonObject{}},
                                                            {"extrapolationHint", -2},
                                                            {"stepTrackFactor", false},
                                                            {"stepMaxDistance", -5}}};
    JsonObject combined;
    for (auto const& [key, value] : badFields | std::views::reverse) {
        combined[key] = value;
        auto single = InterpolationTracker::from_config(JsonObject{{key, value}});
        auto many = InterpolationTracker::from_config(combined);
        test_check(!single && !many && single.error().what() == many.error().what(), key.utf8());
    }
}

TEST(InterpolationTracker, HeartbeatTickRollbackAndReplacement) {
    Json const config = JsonObject{{"interpolationEnabled", true},
                                   {"stepLead", 30},
                                   {"stepTrackFactor", 0.25},
                                   {"stepMaxDistance", 120}};
    auto tracker = InterpolationTracker::from_config(config);
    if (!test_check(tracker.has_value(), "enabled tracker"))
        return;
    auto lead = [&](float expected, std::source_location at = std::source_location::current()) {
        test_check(tracker->interpolation_lead_time() == expected, "exact lead after clock event",
                   at);
    };
    tracker->update(5);
    lead(0);
    tracker->receive_time_update(12);
    lead(0);
    tracker->receive_time_update(16);
    lead(0);
    tracker->update(7);
    lead(0.5f);
    tracker->receive_time_update(20);
    lead(4.5f);
    tracker->receive_time_update(24);
    lead(8.5f);
    tracker->update(8);
    lead(2.5f);
    tracker->update(8);
    lead(2);
    tracker->update(9);
    lead(1.625f);
    tracker->receive_time_update(18);
    lead(-6.375f);
    tracker->update(9);
    lead(-1.5f);
    tracker->update(3);
    lead(0.5f);
    tracker->receive_time_update(19);
    lead(1.5f);
    tracker->update(4);
    lead(1.25f);
    tracker = InterpolationTracker::from_config(config);
    if (!test_check(tracker.has_value(), "world replacement"))
        return;
    lead(0);
    tracker->receive_time_update(800);
    lead(0);
    tracker->update(0);
    lead(0.5f);

    for (auto [factor, expected] : {std::pair{-1, 1.75f}, std::pair{2, -1.25f}}) {
        auto signedTracker =
            InterpolationTracker::from_config(JsonObject{{"interpolationEnabled", true},
                                                         {"stepLead", -15},
                                                         {"stepTrackFactor", factor},
                                                         {"stepMaxDistance", 240}});
        if (!test_check(signedTracker.has_value(), "signed lead and unrestricted finite factor"))
            return;
        signedTracker->receive_time_update(1);
        signedTracker->update(0);
        signedTracker->receive_time_update(2);
        signedTracker->update(0);
        test_check(signedTracker->interpolation_lead_time() == expected,
                   "track factor is not clamped");
    }
}

TEST(InterpolationTracker, AdvanceOrderAndFiniteLead) {
    auto tracker = InterpolationTracker::from_config(JsonObject{{"interpolationEnabled", true},
                                                                {"stepMaxDistance", 480},
                                                                {"stepTrackFactor", 0.5}});
    if (!test_check(tracker.has_value(), "ordered clock"))
        return;
    // Clock additions round in opposite directions. Cancelling dt from the
    // correction term before adding it to the clocks would give the wrong lead.
    tracker->receive_time_update(0x1p53);
    tracker->update(0);
    tracker->receive_time_update(0x1p53 + 2);
    tracker->update(1);
    test_check(tracker->interpolation_lead_time() == 2,
               "advance both clocks before computing their difference");

    auto extreme = InterpolationTracker::from_config(
        JsonObject{{"interpolationEnabled", true}, {"stepTrackFactor", 0}});
    if (!test_check(extreme.has_value(), "zero correction"))
        return;
    constexpr auto LARGE = std::numeric_limits<double>::max();
    constexpr auto LIMIT = std::numeric_limits<float>::max();
    extreme->receive_time_update(-LARGE);
    extreme->update(0);
    for (double sample : {LARGE, -LARGE}) {
        extreme->receive_time_update(sample);
        test_check(extreme->interpolation_lead_time() == (sample > 0 ? LIMIT : -LIMIT),
                   "opposite finite heartbeat saturates lead");
        extreme->update(0);
        test_check(extreme->interpolation_lead_time() == 0,
                   "overflow did not poison subsequent prediction");
    }
}
