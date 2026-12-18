import std;
import star.simulation_boundary;
import star.format;
import star.game_types;
import star.simulation_graph;
import star.performance;
import star.world_geometry;

#include <gtest/gtest.h>

namespace Star {

TEST(PerformanceTrace, WrapRetainsRecentEventsInTimeOrder) {
    Performance::Ring<3> ring;
    for (int i = 0; i < 8; ++i)
        ring.push({Performance::Metric::Tick, {}, i, 0});
    std::vector<int> values;
    ring.visit([&](auto const& event) { values.push_back(event.value); });
    EXPECT_EQ(values, (std::vector<int>{5, 6, 7}));
    EXPECT_EQ(ring.overwritten(), 5u);
}

TEST(PerformanceTrace, StreamingSummariesDistinguishSamplesFromEventTotals) {
    using Performance::Metric;
    using Performance::summarize;
    std::array<std::int64_t, 101> samples;
    std::iota(samples.rbegin(), samples.rend(), 0);
    auto hits = summarize(Metric::PrefetchHit, samples);
    ASSERT_TRUE(hits);
    EXPECT_EQ(hits->name, "prefetch.hit");
    EXPECT_EQ(hits->unit, "count");
    EXPECT_EQ(hits->count, 101u);
    EXPECT_EQ(hits->sum, 5050);
    EXPECT_EQ(hits->p50, 50);
    EXPECT_EQ(hits->p95, 95);
    EXPECT_EQ(hits->p99, 99);
    EXPECT_EQ(hits->max, 100);

    std::array<std::int64_t, 2> pair{4000, 2000};
    for (auto metric : {Metric::WorldDrain, Metric::WorldDiagnostic, Metric::ThreadDiagnostic,
                        Metric::SectorDecode, Metric::SectorActivation}) {
        auto duration = summarize(metric, pair);
        ASSERT_TRUE(duration);
        EXPECT_EQ(duration->unit, "ns");
        EXPECT_EQ(duration->p50, 2000);
        EXPECT_EQ(duration->p99, 4000);
    }
    for (auto metric : {Metric::ResidentTileBytes, Metric::PendingTileSaveBytes,
                        Metric::PrefetchReservedBytes}) {
        auto bytes = summarize(metric, pair);
        ASSERT_TRUE(bytes);
        EXPECT_EQ(bytes->unit, "bytes");
    }
    for (auto metric : {Metric::PrefetchMiss, Metric::PrefetchDuplicate, Metric::PrefetchCancelled,
                        Metric::ResidentEntities}) {
        auto count = summarize(metric, pair);
        ASSERT_TRUE(count);
        EXPECT_EQ(count->unit, "count");
    }
    EXPECT_FALSE(summarize(Metric::PrefetchHit, {}));
    pair = {1, std::numeric_limits<std::int64_t>::max()};
    auto overflow = summarize(Metric::ResidentTileBytes, pair);
    ASSERT_TRUE(overflow);
    EXPECT_FALSE(overflow->sum);
    EXPECT_EQ(overflow->max, pair.back());

    auto min = std::numeric_limits<std::int64_t>::min();
    std::array<std::int64_t, 3> deltas{min, -1, 1};
    auto balanced = summarize(Metric::PrefetchHit, deltas);
    ASSERT_TRUE(balanced);
    EXPECT_EQ(balanced->sum, min);
}

TEST(PerformanceTrace, ScratchPeakIncludesRetainedArenaSpills) {
    TickContext tick(1, 0, 0.125f);
    auto initial = tick.scratch.peak_bytes();
    tick.scratch.removals.resize(256);
    auto first = tick.scratch.peak_bytes();
    EXPECT_GE(first, initial + 256 * sizeof(tick.scratch.removals.front()));
    tick.scratch.removals.resize(1024);
    tick.scratch.removals.clear();
    EXPECT_GE(tick.scratch.peak_bytes(), first + 1024 * sizeof(tick.scratch.removals.front()));
}

TEST(PerformanceTrace, InterruptionPublishesOnlyExecutedPhases) {
    using P = TickPhase;
    static constexpr SimulationGraph graph{{P::Entities, 0}, {P::Scripts, 0}};
    SimulationExecutor executor;
    TickContext tick(73, 19, 0.125f);
    std::vector<P> observed;
    SimulationExecutor::phase_observer() = [&](TickTrace const& trace, P phase) {
        EXPECT_EQ(trace.step, 73u);
        EXPECT_TRUE(trace.interrupted);
        observed.push_back(phase);
    };
    auto result = executor.execute(graph, tick, [&](P) -> std::expected<void, StarException> {
        tick.interrupt();
        return {};
    });
    SimulationExecutor::phase_observer() = {};
    EXPECT_TRUE(result);
    EXPECT_EQ(observed, (std::vector<P>{P::Entities}));
    EXPECT_EQ(executor.last_tick().executed, SimulationGraph::bit(P::Entities));
}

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
