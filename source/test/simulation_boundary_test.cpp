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

    auto beforePause = state.snapshot();
    ASSERT_TRUE(state.apply({13, SetSimulationPaused{true}}));
    auto skipped = *state.apply({14, AdvanceSimulation{1.0f}});
    ASSERT_TRUE(std::holds_alternative<SimulationTickSkipped>(skipped.payload));
    EXPECT_EQ(state.snapshot(), beforePause);

    auto invalid = state.apply({15, AdvanceSimulation{std::numeric_limits<float>::infinity()}});
    EXPECT_FALSE(invalid);
    EXPECT_EQ(state.current_step(), 2u);
}

TEST(WorldState, ReconfiguresPublishedMetadata) {
    WorldState state;
    state.set_connection(23);
    state.set_geometry(WorldGeometry(256, 128));
    state.set_current_step(41);

    EXPECT_EQ(state.snapshot(), (WorldSnapshot{23, WorldGeometry(256, 128), 41}));
    EXPECT_EQ(state.advance_step(), 42u);
    EXPECT_EQ(state.current_step(), 42u);
}

}  // namespace Star
