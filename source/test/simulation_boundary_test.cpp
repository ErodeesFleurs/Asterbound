import std;
import star.simulation_boundary;
import star.format;
import star.game_types;
import star.simulation_graph;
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

TEST(SimulationGraph, StableOrderStopsAtFailureAndResetsOnNextTurn) {
    using P = TickPhase;
    static constexpr SimulationGraph graph{{P::Finish, SimulationGraph::bit(P::Scripts) |
                                                           SimulationGraph::bit(P::Damage)},
                                           {P::Entities, 0},
                                           {P::Scripts, SimulationGraph::bit(P::Entities)},
                                           {P::Damage, SimulationGraph::bit(P::Entities)}};
    SimulationExecutor executor;
    TickContext first(12, 7, 0.125f);
    std::vector<P> calls;
    auto failed =
        executor.execute(graph, first, [&](P phase) -> std::expected<void, StarException> {
            calls.push_back(phase);
            if (phase == P::Scripts)
                return std::unexpected(StarException("script failed"));
            return {};
        });
    ASSERT_FALSE(failed);
    EXPECT_EQ(calls, (std::vector<P>{P::Entities, P::Scripts}));
    EXPECT_EQ(executor.last_tick().failed, P::Scripts);
    TickContext second(13, 8, 0.125f);
    calls.clear();
    ASSERT_TRUE(executor.execute(graph, second, [&](P phase) -> std::expected<void, StarException> {
        calls.push_back(phase);
        return {};
    }));
    EXPECT_EQ(calls, (std::vector<P>{P::Entities, P::Scripts, P::Damage, P::Finish}));
    EXPECT_FALSE(executor.last_tick().failed);
    EXPECT_EQ(executor.last_tick().publication, 8u);
}

TEST(SimulationClock, PauseAndRetargetDoNotChangeAnAdmittedStep) {
    GameTiming timing;
    timing.set_server_time_step(0.125f);
    timing.set_time_step(0.25f);
    timing.set_time_scale(0.5f);
    auto server = SimulationClock::server(timing);
    auto client = SimulationClock::client(timing.client_snapshot());
    timing.set_time_scale(0);
    EXPECT_FALSE(server.advances(true));
    EXPECT_TRUE(server.advances(false));
    EXPECT_EQ(server.delta, 0.0625f);
    EXPECT_EQ(client.delta, 0.125f);
    EXPECT_FALSE(SimulationClock::server(timing).advances(false));
    EXPECT_FALSE(SimulationClock::client(timing.client_snapshot()).advances(false));
}
}  // namespace Star
