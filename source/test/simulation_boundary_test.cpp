import std;
import star.simulation_boundary;
import star.world_geometry;

#include <gtest/gtest.h>

namespace Star {

TEST(WorldState, AppliesCommandsAndPublishesStableSnapshots) {
    WorldState state(7, WorldGeometry(128, 64));
    EXPECT_EQ(state.current_step(), 0u);
    EXPECT_FALSE(state.paused());

    ASSERT_TRUE(state.apply({11, AdvanceSimulation{1.0f}}));
    auto advanced = *state.apply({12, AdvanceSimulation{1.0f}});
    ASSERT_TRUE(std::holds_alternative<SimulationTickAdvanced>(advanced.payload));
    EXPECT_EQ(std::get<SimulationTickAdvanced>(advanced.payload).step, 2u);

    EXPECT_DOUBLE_EQ(state.elapsed(), 2.0);
    auto beforePause = state.snapshot();
    ASSERT_TRUE(state.apply({13, SetSimulationPaused{true}}));
    auto skipped = *state.apply({14, AdvanceSimulation{1.0f}});
    ASSERT_TRUE(std::holds_alternative<SimulationTickSkipped>(skipped.payload));
    EXPECT_EQ(state.snapshot(), beforePause);

    for (std::uint32_t bits : {0xbf800000u, 0x7f800000u, 0xff800000u, 0x7fc00000u}) {
        SCOPED_TRACE(bits);
        auto invalid = state.apply({15, AdvanceSimulation{std::bit_cast<float>(bits)}});
        EXPECT_FALSE(invalid);
        EXPECT_EQ(state.snapshot(), beforePause);
        EXPECT_DOUBLE_EQ(state.elapsed(), 2.0);
    }
    ASSERT_TRUE(state.apply({16, SetSimulationPaused{false}}));
    ASSERT_TRUE(state.apply({17, AdvanceSimulation{0.125f}}));
    EXPECT_EQ(state.current_step(), 3u);
    EXPECT_DOUBLE_EQ(state.elapsed(), 2.125);
    ASSERT_TRUE(state.apply({18, AdvanceSimulation{-0.0f}}));
    EXPECT_EQ(state.current_step(), 4u);
    EXPECT_DOUBLE_EQ(state.elapsed(), 2.125);
}

TEST(WorldState, ReconfiguresPublishedMetadata) {
    WorldState state;
    state.set_connection(23);
    state.set_geometry(WorldGeometry(256, 128));
    state.reset_clock(41, 2.0);

    EXPECT_EQ(state.snapshot(), (WorldSnapshot{23, WorldGeometry(256, 128), 41}));
    EXPECT_EQ(state.advance_step(0.25f), 42u);
    EXPECT_DOUBLE_EQ(state.elapsed(), 2.25);
    state.reset_clock();
    EXPECT_EQ(state.current_step(), 0u);
    EXPECT_DOUBLE_EQ(state.elapsed(), 0.0);
}

}  // namespace Star
