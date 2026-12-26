import std;
import star.format;
import star.execution;
import star.simulation_batches;
import star.simulation_graph;
import star.simulation_boundary;
import star.game_types;
import star.collision_block;
import star.collision_generator;
import star.cellular_liquid;
import star.rect;
import star.vector;
import star.list;

#if defined(STAR_ENABLE_STDEXEC)
import stdexec;
import star.stdexec;
import star.task;
#endif

#include "gtest/gtest.h"

using namespace Star;

namespace {

constexpr std::array<unsigned, 5> WORKER_COUNTS{1, 2, 4, 8, 16};
constexpr std::uint64_t TEST_SEED = 0x8f3a5c19d2e4b701ull;

std::uint64_t mix64(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ull;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
    return value ^ (value >> 31);
}

template <typename Body>
void for_each_parallel_runtime(Body&& body) {
    for (auto workers : WORKER_COUNTS) {
        ExecutionRuntime runtime(Star::format("simulation differential {}", workers), workers);
        SimulationBatches batches(runtime);
        body(workers, batches);
        EXPECT_TRUE(runtime.finish());
    }
}

enum class Stage { Plan, Gather, Reduce, Publish, Count };
using Graph = SystemGraph<Stage>;
using Resource = TickResource;
constexpr auto WORKER = SystemThread::Worker;
constexpr Graph PREPARE{{Stage::Plan, 0, RESOURCES<Resource::Motion>, RESOURCES<Resource::Plans>,
                         WORKER},
                        {Stage::Gather, 0, RESOURCES<Resource::Spatial>,
                         RESOURCES<Resource::Entries>, WORKER},
                        {Stage::Reduce, 0, RESOURCES<Resource::Plans>, RESOURCES<Resource::Entries>,
                         WORKER},
                        {Stage::Publish, 0, RESOURCES<Resource::Entries>,
                         RESOURCES<Resource::World>, SystemThread::Owner, true}};
static_assert(PREPARE.waves == 3 && PREPARE.offsets[1] == 2 && !PREPARE.worker_wave(2));
static_assert(!Graph::valid({Stage::Plan, 0, 0, RESOURCES<Resource::World>, WORKER}));
static_assert(!Graph::valid({Stage::Plan, 0, 0, RESOURCES<Resource::FlightState>, WORKER}));
static_assert(!Graph::valid({Stage::Gather, 0, 0, RESOURCES<Resource::Entries>, WORKER, true}));

TEST(SimulationDifferential, RemovalMembershipMatchesOrderedQueueAcrossSlotAndIdReuse) {
    for (unsigned count : {0u, 1u, 8u, 9u, 256u}) {
        SCOPED_TRACE(count);
        TickContext tick(1, 1, 1.f / 60);
        auto& queue = tick.scratch.removals;
        for (unsigned i = 0; i < count; ++i)
            queue.push_back({static_cast<EntityId>(i % 7 + 1), i % 13, i + 1});
        auto order = queue;
        TickEntitySet retiring(queue);
        for (auto handle : order) {
            EXPECT_TRUE(retiring.contains(handle));
            auto replacement = handle;
            replacement.generation += 1000;
            EXPECT_FALSE(retiring.contains(replacement));
            ++handle.id;
            EXPECT_FALSE(retiring.contains(handle));
        }
        EXPECT_FALSE(retiring.contains({1, 0, 1001}));
        EXPECT_EQ(queue, order);
    }
}

TEST(SimulationDifferential, JoinedWavesPublishOnOwnerAndRecoverAfterFailureAndStop) {
    for_each_parallel_runtime([](unsigned, SimulationBatches pool) {
        auto batches = pool.shared_world();
        auto owner = std::this_thread::get_id();
        int plans = 0, entries = 0, published = 0;
        bool fail = true;
        auto compute = [&](Stage stage) -> std::expected<void, StarException> {
            switch (stage) {
                case Stage::Plan:
                    if (fail)
                        return std::unexpected(StarException("first failure"));
                    plans = 11;
                    break;
                case Stage::Gather:
                    if (fail)
                        return std::unexpected(StarException("second failure"));
                    entries = 7;
                    break;
                case Stage::Reduce:
                    entries += plans;
                    break;
                case Stage::Publish:
                    EXPECT_EQ(owner, std::this_thread::get_id());
                    published = entries;
                    break;
                default:
                    std::unreachable();
            }
            return {};
        };
        auto error = PREPARE.run(batches, compute);
        ASSERT_FALSE(error);
        EXPECT_EQ(error.error().what(), StarException("first failure").what());
        EXPECT_EQ(published, 0);
        fail = false;
        std::stop_source stop;
        auto cancelled = PREPARE.run(
            batches,
            [&](Stage stage) {
                if (stage == Stage::Reduce)
                    stop.request_stop();
                return compute(stage);
            },
            stop.get_token());
        EXPECT_FALSE(cancelled);
        EXPECT_EQ(published, 0);
        ASSERT_TRUE(PREPARE.run(batches, compute));
        EXPECT_EQ(published, 18);
    });
}

TEST(SimulationDifferential, WorkerWaveStopSkipsUnstartedJobsAndPreservesErrors) {
    enum class Job { Classify, Bounds, Sample, Contacts, Commit, Count };
    constexpr SystemGraph<Job>
        GRAPH{{Job::Classify, 0, RESOURCES<Resource::Motion>, RESOURCES<Resource::Classification>,
               WORKER},
              {Job::Bounds, 0, RESOURCES<Resource::Motion>, RESOURCES<Resource::LocalBounds>,
               WORKER},
              {Job::Sample, 0, RESOURCES<Resource::Tiles>, RESOURCES<Resource::EnvironmentSamples>,
               WORKER},
              {Job::Contacts, 0, RESOURCES<Resource::Spatial>,
               RESOURCES<Resource::ContactCandidates>, WORKER},
              {Job::Commit, 0,
               RESOURCES<Resource::Classification, Resource::LocalBounds,
                         Resource::EnvironmentSamples, Resource::ContactCandidates>,
               RESOURCES<Resource::FlightState>}};
    static_assert(GRAPH.waves == 2 && GRAPH.offsets[1] == 4);

    ExecutionRuntime runtime("wave stop", 1);
    SimulationBatches batches(runtime);
    std::array<unsigned, 4> output{};
    unsigned published = 0;
    auto const owner = std::this_thread::get_id();
    for (bool fail : {false, true}) {
        std::stop_source stop;
        auto compute = [&](Job job) -> std::expected<void, StarException> {
            if (job == Job::Commit) {
                EXPECT_EQ(owner, std::this_thread::get_id());
                published = std::accumulate(output.begin(), output.end(), 0u);
                return {};
            }
            auto slot = std::size_t(job);
            output[slot] = slot + 1;
            if (stop.stop_possible()) {
                stop.request_stop();
                if (fail)
                    return std::unexpected(StarException("worker failure"));
            }
            return {};
        };
        auto result = GRAPH.run(batches, compute, stop.get_token());
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().what(),
                  StarException(fail ? "worker failure" : "Simulation wave cancelled").what());
        // Only the owner and one helper can have entered before stop.
        EXPECT_NE(output[0] + output[1], 0u);
        EXPECT_EQ(output[2] + output[3], 0u);
        EXPECT_EQ(published, 0u);
        output.fill(0);

        stop = std::stop_source(std::nostopstate);
        ASSERT_TRUE(GRAPH.run(batches, compute));
        EXPECT_EQ(published, 10u);
        published = 0;
        output.fill(0);
    }
    ASSERT_TRUE(runtime.finish());

    // Pre-start stop must not try to acquire the retired pool.
    std::stop_source stopped;
    stopped.request_stop();
    auto cancelled = GRAPH.run(
        batches,
        [](Job) -> std::expected<void, StarException> {
            return std::unexpected(StarException("unexpected wave execution"));
        },
        stopped.get_token());
    ASSERT_FALSE(cancelled);
    EXPECT_EQ(cancelled.error().what(), StarException("Simulation wave cancelled").what());
}

TEST(SimulationDifferential, SparseSystemsJoinBeforePublicationAndKeepGraphErrorOrder) {
    enum class Job { Actors, Motion, Damage, Collect, Publish, Count };
    using G = SystemGraph<Job>;
    using R = TickResource;
    constexpr G GRAPH{{Job::Collect, 0, RESOURCES<R::Spatial>, RESOURCES<R::Entries>, WORKER},
                      {Job::Damage, 0, RESOURCES<R::Spatial>, RESOURCES<R::DamageView>, WORKER},
                      {Job::Motion, 0, RESOURCES<R::Motion>, RESOURCES<R::Plans>, WORKER},
                      {Job::Actors, 0, RESOURCES<R::Spatial>, RESOURCES<R::ActorView>, WORKER},
                      {Job::Publish, 0, RESOURCES<R::DamageView, R::ActorView>, RESOURCES<R::World>,
                       SystemThread::Owner, true}};
    auto const owner = std::this_thread::get_id();
    ExecutionRuntime runtime("sparse systems", 4);
    auto batches = SimulationBatches(runtime).shared_world();
    std::array<std::thread::id, G::COUNT> lanes{};
    unsigned published = 0;
    bool fail = true;
    auto execute = [&](Job job) -> std::expected<void, StarException> {
        lanes[std::size_t(job)] = std::this_thread::get_id();
        if (job == Job::Publish) {
            EXPECT_EQ(std::this_thread::get_id(), owner);
            ++published;
        } else if (fail) {
            return std::unexpected(StarException(job == Job::Damage ? "damage" : "later"));
        }
        return {};
    };
    constexpr auto BOTH = G::bit(Job::Actors) | G::bit(Job::Damage);
    auto result = GRAPH.run(batches, execute, {}, BOTH);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().what(), StarException("damage").what());
    EXPECT_EQ(published, 0u);
    fail = false;
    lanes = {};
    ASSERT_TRUE(GRAPH.run(batches, execute, {}, BOTH));
    EXPECT_EQ(lanes[std::size_t(Job::Damage)], owner);
    EXPECT_NE(lanes[std::size_t(Job::Actors)], std::thread::id{});
    EXPECT_NE(lanes[std::size_t(Job::Actors)], owner);
    EXPECT_EQ(lanes[std::size_t(Job::Motion)], std::thread::id{});
    EXPECT_EQ(lanes[std::size_t(Job::Collect)], std::thread::id{});
    ASSERT_TRUE(runtime.finish());
    // Skipping the fork is observable: a retired runtime cannot admit work.
    lanes = {};
    ASSERT_TRUE(GRAPH.run(batches, execute, {}, G::bit(Job::Motion)));
    EXPECT_EQ(lanes[std::size_t(Job::Motion)], owner);
    ASSERT_TRUE(GRAPH.run(batches, execute, {}, 0));
    EXPECT_EQ(published, 3u);
}

TEST(SimulationDifferential, ConcurrentWorldsDrainNestedWorkWithoutSharingResults) {
    ExecutionRuntime runtime("shared worlds", 2);
    auto batches = SimulationBatches(runtime).shared_world();
    std::array<int, 3> published{};
    std::barrier start(3);
    auto world = [&](int id) {
        std::array<int, 8> parts{};
        int total = 0;
        start.arrive_and_wait();
        auto result = PREPARE.run(batches, [&](Stage stage) -> std::expected<void, StarException> {
            if (stage == Stage::Gather)
                return batches.run(parts.size(), 1,
                                   [&](auto first, auto end,
                                       auto) -> std::expected<void, StarException> {
                                       for (auto i = first; i != end; ++i)
                                           parts[i] += id + 1;
                                       return {};
                                   });
            if (stage == Stage::Plan)
                total = 2;
            if (stage == Stage::Reduce)
                for (auto part : parts)
                    total += part;
            if (stage == Stage::Publish)
                published[id] = total;
            return {};
        });
        EXPECT_TRUE(result);
    };
    {
        std::jthread a(world, 0), b(world, 1);
        world(2);
    }
    EXPECT_TRUE(runtime.finish());
    EXPECT_EQ(published, (std::array<int, 3>{10, 18, 26}));
}

// --- SimulationBatches contract -------------------------------------------------

TEST(SimulationDifferential, GuidedClaimsDrainEarlierErrorsBeforePublishingAndRecover) {
    using R = TickResource;
    static_assert(!Graph::valid({Stage::Plan, 0, 0, RESOURCES<R::PerceptionInputs>, WORKER}));
    constexpr Graph pipeline{{Stage::Plan, 0, RESOURCES<R::PerceptionInputs>,
                              RESOURCES<R::PerceptionResults>, WORKER},
                             {Stage::Reduce, 0, RESOURCES<R::PerceptionResults>,
                              RESOURCES<R::CombatResults>, WORKER},
                             {Stage::Publish, 0, RESOURCES<R::CombatResults>, ALL_TICK_RESOURCES,
                              SystemThread::Owner, true}};
    static_assert(pipeline.waves == 3);
    for_each_parallel_runtime([&](unsigned, SimulationBatches pool) {
        auto batches = pool.shared_world();
        std::array<unsigned, 513> rows{};
        std::counting_semaphore<> later{0};
        bool fail = true;
        unsigned sum = 0, published = 0;
        auto execute = [&](Stage stage) -> std::expected<void, StarException> {
            if (stage == Stage::Plan)
                return batches
                    .run_balanced(rows.size(), 7,
                                  [&](auto first, auto last,
                                      auto) -> std::expected<void, StarException> {
                                      if (fail) {
                                          if (first) {
                                              later.release();
                                              return std::unexpected(StarException("later claim"));
                                          }
                                          if (!later.try_acquire_for(std::chrono::seconds(5)))
                                              return std::unexpected(
                                                  StarException("no parallel claim"));
                                          return std::unexpected(StarException("earliest claim"));
                                      }
                                      for (auto i = first; i != last; ++i)
                                          rows[i] += i + 1;
                                      return {};
                                  });
            if (stage == Stage::Reduce)
                sum = std::accumulate(rows.begin(), rows.end(), 0u);
            if (stage == Stage::Publish)
                published = sum;
            return {};
        };
        auto result = pipeline.run(batches, execute);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().what(), StarException("earliest claim").what());
        EXPECT_EQ(published, 0u);
        fail = false;
        ASSERT_TRUE(pipeline.run(batches, execute));
        EXPECT_EQ(published, rows.size() * (rows.size() + 1) / 2);
        for (unsigned i = 0; i < rows.size(); ++i)
            ASSERT_EQ(rows[i], i + 1);
    });
}

TEST(SimulationDifferential, SharedWorldTurnsRetainSeparateResultsUnderSustainedLoad) {
    constexpr unsigned LANES = 6, WORLDS = 4, TICKS = 1024;
    ExecutionRuntime runtime("mixed turns", LANES);
    auto batches = SimulationBatches(runtime).shared_world();
    auto& budget = runtime.world_budget();
    std::barrier start(WORLDS);
    std::atomic<unsigned> occupied = 0;
    std::array<unsigned, WORLDS> completed{};
    std::vector<std::jthread> owners;
    for (unsigned id = 0; id < WORLDS; ++id) {
        owners.emplace_back([&, id] {
            auto owner = std::this_thread::get_id();
            std::array<std::uint64_t, 257> rows{};
            start.arrive_and_wait();
            for (unsigned tick = 0; tick < TICKS; ++tick) {
                WorldBudget::Turn turn(budget, id != 0, {});
                ASSERT_TRUE(turn);
                EXPECT_LE(++occupied, LANES);
                auto seed = mix64(TEST_SEED ^ (std::uint64_t(id) << 32) ^ tick);
                auto ran = batches.run_balanced(rows.size(), 4,
                                                [&](auto first, auto last,
                                                    auto) -> std::expected<void, StarException> {
                                                    bool helper =
                                                        std::this_thread::get_id() != owner;
                                                    if (helper)
                                                        EXPECT_LE(++occupied, LANES);
                                                    for (auto i = first; i < last; ++i)
                                                        rows[i] ^= mix64(seed + i);
                                                    if (helper)
                                                        --occupied;
                                                    return {};
                                                });
                --occupied;
                ASSERT_TRUE(ran);
                ++completed[id];
            }
            for (std::size_t i = 0; i < rows.size(); ++i) {
                std::uint64_t expected = 0;
                for (unsigned tick = 0; tick < TICKS; ++tick)
                    expected ^= mix64(mix64(TEST_SEED ^ (std::uint64_t(id) << 32) ^ tick) + i);
                ASSERT_EQ(rows[i], expected);
            }
        });
    }
    for (auto& owner : owners)
        owner.join();
    EXPECT_EQ(occupied.load(), 0u);
    EXPECT_EQ(budget.demand(), 0u);
    for (auto count : completed)
        EXPECT_EQ(count, TICKS);
    EXPECT_TRUE(runtime.finish());
}

TEST(SimulationDifferential, SharedHelpersDrainSurplusPartitionsBeforeSelectingError) {
    ExecutionRuntime runtime("shared assist", 2);
    auto batches = SimulationBatches(runtime).shared_world();
    // One admitted helper, six unassigned slots. Neither a failure on
    // a claimed slot nor its completion order may lose subsequent work.
    std::array<unsigned, 8> calls{};
    auto result =
        batches.run(8, 1, [&](auto first, auto, auto) -> std::expected<void, StarException> {
            ++calls[first];
            if (first == 2 || first == 6)
                return std::unexpected(StarException(first == 2 ? "earlier" : "later"));
            return {};
        });
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().what(), StarException("earlier").what());
    EXPECT_EQ(calls, (std::array<unsigned, 8>{1, 1, 1, 1, 1, 1, 1, 1}));
    EXPECT_TRUE(runtime.finish());
}

struct BatchCase {
    std::size_t count;
    std::size_t grain;
};

struct BatchLogEntry {
    std::size_t index;
    std::uint64_t value;
    bool operator==(BatchLogEntry const&) const = default;
};

struct BatchObservation {
    std::size_t slots = 0;
    bool ok = false;
    std::string error;
    std::vector<std::uint64_t> values;
    std::vector<std::vector<BatchLogEntry>> logs;
    std::vector<std::pair<std::size_t, std::size_t>> ranges;
    std::vector<std::size_t> invocations;
    std::vector<std::size_t> committedSlots;
    std::vector<std::uint64_t> committed;
    std::vector<std::array<std::uint64_t, SimulationBatches::MAX_PARTITIONS>> nestedParts;
    std::vector<std::array<std::size_t, SimulationBatches::MAX_PARTITIONS>> nestedInvocations;
};

BatchObservation run_batch_observation(SimulationBatches batches, BatchCase test,
                                       std::uint64_t seed, bool nested) {
    BatchObservation observation;
    observation.slots = SimulationBatches::partition_count(test.count, test.grain);
    auto const slots = observation.slots;
    observation.values.assign(test.count, 0);
    observation.logs.resize(slots);
    observation.ranges.assign(slots, {0, 0});
    observation.invocations.assign(slots, 0);
    observation.nestedParts.assign(slots,
                                   std::array<std::uint64_t, SimulationBatches::MAX_PARTITIONS>{});
    observation.nestedInvocations
        .assign(slots, std::array<std::size_t, SimulationBatches::MAX_PARTITIONS>{});

    auto ran =
        batches.run(test.count, test.grain,
                    [&](std::size_t first, std::size_t last,
                        std::size_t slot) -> std::expected<void, StarException> {
                        if (slot >= slots)
                            return std::unexpected(StarException("batch slot out of range"));
                        ++observation.invocations[slot];
                        observation.ranges[slot] = {first, last};
                        if (nested) {
                            auto inner =
                                batches.run(7, 3,
                                            [&](std::size_t innerFirst, std::size_t innerLast,
                                                std::size_t innerSlot)
                                                -> std::expected<void, StarException> {
                                                if (innerSlot >= SimulationBatches::MAX_PARTITIONS)
                                                    return std::unexpected(
                                                        StarException("nested slot out of range"));
                                                ++observation.nestedInvocations[slot][innerSlot];
                                                auto value = mix64(
                                                    seed ^ (std::uint64_t(slot) << 40) ^
                                                    (std::uint64_t(innerSlot) << 32) ^ innerFirst);
                                                for (auto i = innerFirst + 1; i < innerLast; ++i)
                                                    value = mix64(value ^ i);
                                                observation.nestedParts[slot][innerSlot] = value;
                                                return {};
                                            });
                            if (!inner)
                                return inner;
                        }
                        for (auto i = first; i < last; ++i) {
                            auto value = mix64(seed ^ (std::uint64_t(slot) << 40) ^ i);
                            observation.values[i] = value;
                            observation.logs[slot].push_back({i, value});
                        }
                        return {};
                    });
    observation.ok = bool(ran);
    if (!ran)
        observation.error = ran.error().what();
    if (observation.ok) {
        for (std::size_t slot = 0; slot < slots; ++slot) {
            observation.committedSlots.push_back(slot);
            for (auto const& entry : observation.logs[slot])
                observation.committed.push_back(entry.value);
        }
    }
    return observation;
}

std::vector<std::pair<std::size_t, std::size_t>> expected_batch_ranges(std::size_t count,
                                                                       std::size_t grain) {
    std::vector<std::pair<std::size_t, std::size_t>> result;
    auto slots = SimulationBatches::partition_count(count, grain);
    if (!slots)
        return result;
    auto width = count / slots;
    auto extra = count % slots;
    for (std::size_t slot = 0; slot < slots; ++slot) {
        auto first = slot * width + std::min(slot, extra);
        result.emplace_back(first, first + width + (slot < extra ? 1 : 0));
    }
    return result;
}

void expect_batch_observations_equal(BatchObservation const& expected,
                                     BatchObservation const& actual, std::string const& context) {
    EXPECT_EQ(actual.slots, expected.slots) << context;
    EXPECT_EQ(actual.ok, expected.ok) << context;
    EXPECT_EQ(actual.error, expected.error) << context;
    EXPECT_EQ(actual.values, expected.values) << context;
    EXPECT_EQ(actual.ranges, expected.ranges) << context;
    EXPECT_EQ(actual.invocations, expected.invocations) << context;
    EXPECT_EQ(actual.committedSlots, expected.committedSlots) << context;
    EXPECT_EQ(actual.committed, expected.committed) << context;
    ASSERT_EQ(actual.logs.size(), expected.logs.size()) << context;
    for (std::size_t slot = 0; slot < expected.logs.size(); ++slot) {
        ASSERT_EQ(actual.logs[slot].size(), expected.logs[slot].size())
            << context << " slot " << slot;
        for (std::size_t entry = 0; entry < expected.logs[slot].size(); ++entry) {
            EXPECT_EQ(actual.logs[slot][entry].index, expected.logs[slot][entry].index)
                << context << " slot " << slot << " entry " << entry;
            EXPECT_EQ(actual.logs[slot][entry].value, expected.logs[slot][entry].value)
                << context << " slot " << slot << " entry " << entry;
        }
    }
    ASSERT_EQ(actual.nestedParts.size(), expected.nestedParts.size()) << context;
    ASSERT_EQ(actual.nestedInvocations.size(), expected.nestedInvocations.size()) << context;
    for (std::size_t slot = 0; slot < expected.nestedParts.size(); ++slot) {
        for (std::size_t inner = 0; inner < SimulationBatches::MAX_PARTITIONS; ++inner) {
            EXPECT_EQ(actual.nestedParts[slot][inner], expected.nestedParts[slot][inner])
                << context << " slot " << slot << " nested " << inner;
            EXPECT_EQ(actual.nestedInvocations[slot][inner],
                      expected.nestedInvocations[slot][inner])
                << context << " slot " << slot << " nested " << inner;
        }
    }
}

TEST(SimulationDifferential, BatchesRangesStatesAndCallbacksMatchSerial) {
    std::array<BatchCase, 11> const cases{{
        {0, 1},
        {1, 1},
        {7, 3},
        {17, 1},
        {37, 7},
        {64, 5},
        {127, 16},
        {257, 31},
        {1023, 128},
        {1024, 1},
        {1024, 1024},
    }};

    std::vector<BatchObservation> references;
    references.reserve(cases.size());
    for (std::size_t i = 0; i < cases.size(); ++i)
        references.push_back(run_batch_observation(SimulationBatches{}, cases[i], TEST_SEED + i,
                                                   cases[i].count > 0));

    for (std::size_t i = 0; i < cases.size(); ++i) {
        SCOPED_TRACE(Star::format("serial case {}", i));
        auto const& reference = references[i];
        auto expectedRanges = expected_batch_ranges(cases[i].count, cases[i].grain);
        ASSERT_TRUE(reference.ok) << reference.error;
        ASSERT_EQ(reference.ranges.size(), expectedRanges.size());
        for (std::size_t slot = 0; slot < expectedRanges.size(); ++slot) {
            EXPECT_EQ(reference.ranges[slot], expectedRanges[slot]) << "slot " << slot;
            EXPECT_EQ(reference.invocations[slot], 1u) << "slot " << slot;
        }
        for (std::size_t slot = 0; slot < expectedRanges.size(); ++slot) {
            auto [first, last] = expectedRanges[slot];
            for (auto index = first; index < last; ++index)
                EXPECT_EQ(reference.values[index],
                          mix64((TEST_SEED + i) ^ (std::uint64_t(slot) << 40) ^ index))
                    << "slot " << slot << " index " << index;
        }
    }

    for_each_parallel_runtime([&](unsigned workers, SimulationBatches batches) {
        EXPECT_FALSE(SimulationBatches{}.parallel(37, 7));
        for (std::size_t i = 0; i < cases.size(); ++i) {
            SCOPED_TRACE(Star::format("workers={} case={}", workers, i));
            EXPECT_EQ(batches.parallel(cases[i].count, cases[i].grain),
                      SimulationBatches::partition_count(cases[i].count, cases[i].grain) > 1);
            auto actual =
                run_batch_observation(batches, cases[i], TEST_SEED + i, cases[i].count > 0);
            expect_batch_observations_equal(references[i], actual,
                                            Star::format("workers={} case={}", workers, i));
        }
    });
}

struct ErrorBatchCase {
    std::size_t count;
    std::size_t grain;
    std::size_t higherFailureSlot;
};

struct ErrorBatchObservation {
    bool ok = false;
    std::string error;
    std::vector<std::size_t> invocations;
    std::vector<std::uint64_t> slotValues;
    std::vector<std::size_t> completionOrder;
    std::size_t published = 0;
};

ErrorBatchObservation run_error_batch(SimulationBatches batches, unsigned workers,
                                      ErrorBatchCase test) {
    ErrorBatchObservation observation;
    auto const slots = SimulationBatches::partition_count(test.count, test.grain);
    observation.invocations.assign(slots, 0);
    observation.slotValues.assign(slots, 0);
    std::mutex completionMutex;
    std::binary_semaphore higherDone{0};

    auto ran = batches.run(test.count, test.grain,
                           [&](std::size_t, std::size_t last,
                               std::size_t slot) -> std::expected<void, StarException> {
                               ++observation.invocations[slot];
                               if (slot == 1 && workers >= 2) {
                                   if (!higherDone.try_acquire_for(std::chrono::seconds(10)))
                                       return std::unexpected(StarException(
                                           "higher failing slot did not complete concurrently"));
                               }
                               observation.slotValues[slot] =
                                   mix64(TEST_SEED ^ (std::uint64_t(slot) << 32) ^ (last - 1));
                               {
                                   std::lock_guard lock(completionMutex);
                                   observation.completionOrder.push_back(slot);
                               }
                               if (slot == 1)
                                   return std::unexpected(StarException("slot 1 failure"));
                               if (slot == test.higherFailureSlot) {
                                   higherDone.release();
                                   return std::unexpected(StarException("higher slot failure"));
                               }
                               return {};
                           });
    observation.ok = bool(ran);
    if (!ran)
        observation.error = ran.error().what();
    if (observation.ok)
        ++observation.published;
    return observation;
}

TEST(SimulationDifferential, BatchesErrorOrderAndDrainingAreDeterministic) {
    std::array<ErrorBatchCase, 2> const cases{{
        {40, 10, 3},
        {70, 10, 5},
    }};

    for (std::size_t index = 0; index < cases.size(); ++index) {
        auto const& test = cases[index];
        auto const slots = SimulationBatches::partition_count(test.count, test.grain);
        ASSERT_GE(slots, 2u);
        auto expectedRanges = expected_batch_ranges(test.count, test.grain);
        auto expectedSlotValue = [&](std::size_t slot) {
            return mix64(TEST_SEED ^ (std::uint64_t(slot) << 32) ^
                         (expectedRanges[slot].second - 1));
        };
        auto serial = run_error_batch(SimulationBatches{}, 0, test);
        SCOPED_TRACE(Star::format("serial case {}", index));
        EXPECT_FALSE(serial.ok);
        EXPECT_EQ(serial.error, StarException("slot 1 failure").what());
        EXPECT_EQ(serial.published, 0u);
        EXPECT_EQ(serial.completionOrder, (std::vector<std::size_t>{0, 1}));
        EXPECT_EQ(serial.invocations[0], 1u);
        EXPECT_EQ(serial.invocations[1], 1u);
        EXPECT_EQ(serial.slotValues[0], expectedSlotValue(0));
        EXPECT_EQ(serial.slotValues[1], expectedSlotValue(1));
        for (std::size_t slot = 2; slot < slots; ++slot) {
            EXPECT_EQ(serial.invocations[slot], 0u) << "slot " << slot;
            EXPECT_EQ(serial.slotValues[slot], 0u) << "slot " << slot;
        }

        for_each_parallel_runtime([&](unsigned workers, SimulationBatches batches) {
            SCOPED_TRACE(Star::format("workers={} case={}", workers, index));
            auto actual = run_error_batch(batches, workers, test);
            EXPECT_FALSE(actual.ok);
            EXPECT_EQ(actual.error, serial.error);
            EXPECT_EQ(actual.published, 0u);
            ASSERT_EQ(actual.invocations.size(), slots);
            for (std::size_t slot = 0; slot < slots; ++slot) {
                EXPECT_EQ(actual.invocations[slot], 1u) << "slot " << slot;
                EXPECT_EQ(actual.slotValues[slot], expectedSlotValue(slot)) << "slot " << slot;
            }
            EXPECT_EQ(actual.completionOrder.size(), slots);
            std::vector<std::size_t> sorted = actual.completionOrder;
            std::ranges::sort(sorted);
            for (std::size_t slot = 0; slot < slots; ++slot)
                EXPECT_EQ(sorted[slot], slot);
            if (workers >= 2) {
                auto higher = std::ranges::find(actual.completionOrder, test.higherFailureSlot);
                auto first = std::ranges::find(actual.completionOrder, std::size_t{1});
                ASSERT_NE(higher, actual.completionOrder.end());
                ASSERT_NE(first, actual.completionOrder.end());
                EXPECT_LT(higher - actual.completionOrder.begin(),
                          first - actual.completionOrder.begin());
            }
        });
    }
}

// --- Collision generation kernel ------------------------------------------------

CollisionKind differential_collision_kind(int x, int y) {
    std::uint32_t hash = static_cast<std::uint32_t>(x) * 0x9e3779b1u +
                         static_cast<std::uint32_t>(y) * 0x85ebca6bu + 0x27d4eb2fu;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;
    auto const roll = hash % 16;
    if (roll < 7)
        return CollisionKind::None;
    if (roll < 10)
        return CollisionKind::Platform;
    if (roll < 13)
        return CollisionKind::Dynamic;
    if (roll < 14)
        return CollisionKind::Slippery;
    return CollisionKind::Block;
}

struct CollisionObservation {
    bool offOwner = false;
    std::optional<std::string> error;
    std::optional<List<CollisionBlock>> blocks;
    std::vector<Vec2I> reads;
};

CollisionObservation run_collision_observation(SimulationBatches batches, RectI region,
                                               std::optional<Vec2I> failAt) {
    CollisionObservation observation;
    auto const owner = std::this_thread::get_id();
    std::mutex logMutex;
    CollisionGenerator generator;
    generator.init(
        [&](int x, int y) -> std::expected<CollisionKind, StarException> {
            {
                std::lock_guard lock(logMutex);
                if (std::this_thread::get_id() != owner)
                    observation.offOwner = true;
                observation.reads.push_back({x, y});
            }
            if (failAt && Vec2I(x, y) == *failAt)
                return std::unexpected(StarException("collision accessor failure"));
            return differential_collision_kind(x, y);
        },
        batches);
    auto blocks = generator.get_blocks(region);
    if (!blocks)
        observation.error = blocks.error().what();
    else
        observation.blocks.emplace(std::move(*blocks));
    return observation;
}

void expect_collision_observations_equal(CollisionObservation const& expected,
                                         CollisionObservation const& actual,
                                         std::string const& context) {
    EXPECT_FALSE(actual.offOwner) << context;
    EXPECT_EQ(actual.error.has_value(), expected.error.has_value()) << context;
    if (expected.error && actual.error)
        EXPECT_EQ(*actual.error, *expected.error) << context;
    EXPECT_EQ(actual.reads.size(), expected.reads.size()) << context;
    for (std::size_t i = 0; i < std::min(actual.reads.size(), expected.reads.size()); ++i) {
        EXPECT_EQ(actual.reads[i], expected.reads[i]) << context << " read " << i;
    }
    ASSERT_EQ(actual.blocks.has_value(), expected.blocks.has_value()) << context;
    if (expected.blocks && actual.blocks) {
        ASSERT_EQ(actual.blocks->size(), expected.blocks->size()) << context;
        for (std::size_t i = 0; i < expected.blocks->size(); ++i) {
            SCOPED_TRACE(context + " block " + std::to_string(i));
            EXPECT_EQ((*actual.blocks)[i].kind, (*expected.blocks)[i].kind);
            EXPECT_EQ((*actual.blocks)[i].space, (*expected.blocks)[i].space);
            EXPECT_EQ((*actual.blocks)[i].polyBounds, (*expected.blocks)[i].polyBounds);
            EXPECT_EQ((*actual.blocks)[i].poly, (*expected.blocks)[i].poly);
        }
    }
}

TEST(SimulationDifferential, CollisionKernelCallbacksAndOutputsMatchAcrossSchedulers) {
    std::array<RectI, 8> const regions{
        RectI::with_size({-5, 7}, {24, 24}),   RectI::with_size({0, 0}, {48, 32}),
        RectI::with_size({3, -4}, {70, 33}),   RectI::with_size({-12, 9}, {96, 32}),
        RectI::with_size({7, 11}, {130, 31}),  RectI::with_size({2, 5}, {150, 33}),
        RectI::with_size({-20, 3}, {180, 31}), RectI::with_size({10, 10}, {192, 32}),
    };
    struct CollisionCase {
        RectI region;
        std::optional<Vec2I> failAt;
    };
    std::vector<CollisionCase> cases;
    for (auto const& region : regions)
        cases.push_back({region, std::nullopt});
    cases.push_back({RectI::with_size({0, 0}, {64, 32}), Vec2I(10, 20)});

    std::vector<CollisionObservation> references;
    references.reserve(cases.size());
    for (auto const& test : cases)
        references.push_back(
            run_collision_observation(SimulationBatches{}, test.region, test.failAt));

    for (std::size_t index = 0; index < cases.size(); ++index) {
        SCOPED_TRACE(Star::format("serial case {}", index));
        auto const& reference = references[index];
        EXPECT_FALSE(reference.offOwner);
        auto const& region = cases[index].region;
        auto const haloWidth = static_cast<std::size_t>(region.width() + 4);
        auto const haloHeight = static_cast<std::size_t>(region.height() + 4);
        if (!cases[index].failAt) {
            ASSERT_FALSE(reference.error.has_value());
            ASSERT_TRUE(reference.blocks.has_value());
            EXPECT_FALSE(reference.blocks->empty());
            EXPECT_EQ(reference.reads.size(), haloWidth * haloHeight);
        } else {
            ASSERT_TRUE(reference.error.has_value());
            EXPECT_EQ(*reference.error, StarException("collision accessor failure").what());
            auto const fail = *cases[index].failAt;
            auto const failX = static_cast<std::size_t>(fail[0] - (region.x_min() - 2));
            auto const failY = static_cast<std::size_t>(fail[1] - (region.y_min() - 2));
            EXPECT_EQ(reference.reads.size(), failX * haloHeight + failY + 1);
            ASSERT_FALSE(reference.reads.empty());
            EXPECT_EQ(reference.reads.back(), fail);
        }
        auto const xMin = region.x_min() - 2;
        auto const yMin = region.y_min() - 2;
        for (std::size_t i = 0; i < reference.reads.size(); ++i) {
            auto const x = static_cast<int>(i / haloHeight);
            auto const y = static_cast<int>(i % haloHeight);
            EXPECT_EQ(reference.reads[i], Vec2I(xMin + x, yMin + y)) << "read " << i;
        }
    }

    for_each_parallel_runtime([&](unsigned workers, SimulationBatches batches) {
        for (std::size_t index = 0; index < cases.size(); ++index) {
            SCOPED_TRACE(Star::format("workers={} case={}", workers, index));
            auto actual =
                run_collision_observation(batches, cases[index].region, cases[index].failAt);
            expect_collision_observations_equal(references[index], actual,
                                                Star::format("workers={} case={}", workers, index));
        }
    });
}

// --- Liquid pressure and flow kernels -------------------------------------------

using TestLiquidId = int;
constexpr TestLiquidId WATER = 1;
constexpr TestLiquidId LAVA = 2;

struct DifferentialLiquidBasin final : CellularLiquidWorld<TestLiquidId> {
    struct Write {
        Vec2I position;
        std::optional<TestLiquidId> liquid;
        float level;
        float pressure;
    };
    struct Interaction {
        Vec2I a;
        TestLiquidId aLiquid;
        Vec2I b;
        TestLiquidId bLiquid;
    };
    struct Collision {
        Vec2I position;
        TestLiquidId liquid;
        Vec2I block;
    };

    DifferentialLiquidBasin(int width, int height)
        : width(width),
          height(height),
          cells(static_cast<std::size_t>(width) * height) {
        for (auto& cell : cells)
            cell = CellularLiquidFlowCell<TestLiquidId>{std::nullopt, 0.0f, 0.0f};
    }

    Vec2I unique_location(Vec2I const& position) const override {
        return {(position[0] % width + width) % width, position[1]};
    }

    std::expected<CellularLiquidCell<TestLiquidId>, StarException>
    cell(Vec2I const& position) const override {
        if (readsBeforeFailure) {
            if (*readsBeforeFailure == 0) {
                readsBeforeFailure.reset();
                return std::unexpected(StarException(failureMessage));
            }
            --*readsBeforeFailure;
        }
        ++reads;
        auto point = unique_location(position);
        if (point[1] < 0 || point[1] >= height)
            return CellularLiquidCollisionCell{};
        return cells[static_cast<std::size_t>(point[1] * width + point[0])];
    }

    std::expected<void, StarException>
    set_flow(Vec2I const& position, CellularLiquidFlowCell<TestLiquidId> const& flow) override {
        auto point = unique_location(position);
        if (point[1] < 0 || point[1] >= height)
            return std::unexpected(StarException("Differential liquid flow outside basin"));
        auto& target = cells[static_cast<std::size_t>(point[1] * width + point[0])];
        if (!std::holds_alternative<CellularLiquidFlowCell<TestLiquidId>>(target)) {
            ++invalidWrites;
            return std::unexpected(StarException("Differential liquid wrote a non-flow cell"));
        }
        writes.push_back(Write{point, flow.liquid, flow.level, flow.pressure});
        target = flow;
        return {};
    }

    std::expected<void, StarException> liquid_interaction(Vec2I const& a, TestLiquidId aLiquid,
                                                          Vec2I const& b,
                                                          TestLiquidId bLiquid) override {
        interactions.push_back(Interaction{a, aLiquid, b, bLiquid});
        return {};
    }

    std::expected<void, StarException> liquid_collision(Vec2I const& position, TestLiquidId liquid,
                                                        Vec2I const& block) override {
        collisions.push_back(Collision{position, liquid, block});
        return {};
    }

    int width;
    int height;
    std::vector<CellularLiquidCell<TestLiquidId>> cells;
    std::string failureMessage = "Differential liquid read failure";
    mutable std::optional<unsigned> readsBeforeFailure;
    mutable std::size_t reads = 0;
    unsigned invalidWrites = 0;
    std::vector<Write> writes;
    std::vector<Interaction> interactions;
    std::vector<Collision> collisions;
};

LiquidCellEngineParameters flow_parameters() {
    LiquidCellEngineParameters parameters{};
    parameters.lateralMoveFactor = 0.25f;
    parameters.spreadOverfillUpFactor = 0.5f;
    parameters.spreadOverfillLateralFactor = 0.25f;
    parameters.spreadOverfillDownFactor = 0.5f;
    parameters.pressureEqualizeFactor = 0.25f;
    parameters.pressureMoveFactor = 0.25f;
    parameters.maximumPressureLevelImbalance = 0.25f;
    parameters.minimumLivenPressureChange = 0.001f;
    parameters.minimumLivenLevelChange = 0.001f;
    parameters.minimumLiquidLevel = 0.001f;
    parameters.interactTransformationLevel = 0.1f;
    return parameters;
}

LiquidCellEngineParameters special_parameters() {
    LiquidCellEngineParameters parameters{};
    parameters.minimumLiquidLevel = 0.0f;
    return parameters;
}

std::shared_ptr<DifferentialLiquidBasin> make_flow_basin(int width, int height,
                                                         unsigned variant = 0) {
    auto basin = std::make_shared<DifferentialLiquidBasin>(width, height);
    auto flowCell = [&](int x, int y) {
        auto liquid = x < width / 2 + static_cast<int>(variant % 3) ? WATER : LAVA;
        auto level =
            0.35f +
            static_cast<float>((x * 13 + y * 7 + static_cast<int>(variant) * 3) % 13) * 0.09f;
        auto pressure =
            0.1f + static_cast<float>((x * 5 + y * 3 + static_cast<int>(variant)) % 9) * 0.17f;
        return CellularLiquidFlowCell<TestLiquidId>{liquid, level, pressure};
    };
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            auto index = static_cast<std::size_t>(y * width + x);
            if (y == 0) {
                if (x == width / 6)
                    basin->cells[index] = CellularLiquidSourceCell<TestLiquidId>{WATER, 1.0f};
                else if (x == width - width / 6 - 1)
                    basin->cells[index] = CellularLiquidSourceCell<TestLiquidId>{LAVA, 1.0f};
                else if ((x + static_cast<int>(variant)) % 3 == 0)
                    basin->cells[index] = CellularLiquidCollisionCell{};
                else
                    basin->cells[index] = flowCell(x, y);
                continue;
            }
            if ((x * 7 + y * 11 + static_cast<int>(variant) * 13) % 31 == 0)
                basin->cells[index] = CellularLiquidCollisionCell{};
            else
                basin->cells[index] = flowCell(x, y);
        }
    }
    return basin;
}

constexpr float SPECIAL_NAN_A = std::bit_cast<float>(0x7fc01234u);
constexpr float SPECIAL_NAN_B = std::bit_cast<float>(0x7fc05678u);
constexpr float SPECIAL_NAN_C = std::bit_cast<float>(0x7fa12345u);
constexpr float SPECIAL_NAN_D = std::bit_cast<float>(0xffc09876u);
constexpr float SPECIAL_NEGATIVE_ZERO = std::bit_cast<float>(0x80000000u);

struct PressurePair {
    float pressure;
    float level;
};

constexpr std::array<PressurePair, 16> PRESSURE_CASES{{
    {SPECIAL_NAN_A, 0.5f},
    {SPECIAL_NAN_B, 1.25f},
    {0.25f, 0.125f},
    {0.75f, 1.5f},
    {-2.0f, 0.5f},
    {2.0f, 0.25f},
    {std::numeric_limits<float>::infinity(), 0.75f},
    {-std::numeric_limits<float>::infinity(), 0.5f},
    {0.5f, std::numeric_limits<float>::infinity()},
    {SPECIAL_NEGATIVE_ZERO, 0.5f},
    {std::numeric_limits<float>::denorm_min(), 2.0f},
    {std::numeric_limits<float>::max(), 0.5f},
    {-std::numeric_limits<float>::max(), 1.5f},
    {0.5f, SPECIAL_NAN_C},
    {SPECIAL_NAN_D, SPECIAL_NEGATIVE_ZERO},
    {0.5f, std::numeric_limits<float>::denorm_min()},
}};

struct LiquidWriteObservation {
    Vec2I position;
    std::optional<TestLiquidId> liquid;
    std::uint32_t levelBits;
    std::uint32_t pressureBits;
};

struct LiquidInteractionObservation {
    Vec2I a;
    TestLiquidId aLiquid;
    Vec2I b;
    TestLiquidId bLiquid;
};

struct LiquidCollisionObservation {
    Vec2I position;
    TestLiquidId liquid;
    Vec2I block;
};

struct LiquidCellObservation {
    std::size_t index = 0;
    int kind = 0;
    std::optional<TestLiquidId> liquid;
    std::uint32_t levelBits = 0;
    std::uint32_t pressureBits = 0;
};

struct LiquidSnapshot {
    std::size_t activeCells = 0;
    std::size_t activeWater = 0;
    std::size_t activeLava = 0;
    std::vector<std::uint8_t> activePositions;
    std::size_t reads = 0;
    unsigned invalidWrites = 0;
    std::vector<LiquidCellObservation> cells;
    std::vector<LiquidWriteObservation> writes;
    std::vector<LiquidInteractionObservation> interactions;
    std::vector<LiquidCollisionObservation> collisions;
};

LiquidSnapshot capture_liquid_state(LiquidCellEngine<TestLiquidId> const& engine,
                                    DifferentialLiquidBasin& basin, TestLiquidId water,
                                    TestLiquidId lava) {
    LiquidSnapshot snapshot;
    snapshot.activeCells = engine.active_cells();
    snapshot.activeWater = engine.active_cells(water);
    snapshot.activeLava = engine.active_cells(lava);
    snapshot.activePositions.reserve(basin.cells.size());
    snapshot.cells.reserve(basin.cells.size());
    for (int y = 0; y < basin.height; ++y) {
        for (int x = 0; x < basin.width; ++x) {
            auto index = static_cast<std::size_t>(y * basin.width + x);
            snapshot.activePositions.push_back(engine.is_active({x, y}) ? 1u : 0u);
            auto const& cell = basin.cells[index];
            LiquidCellObservation observation;
            observation.index = index;
            if (auto const* flow = std::get_if<CellularLiquidFlowCell<TestLiquidId>>(&cell)) {
                observation.kind = 1;
                observation.liquid = flow->liquid;
                observation.levelBits = std::bit_cast<std::uint32_t>(flow->level);
                observation.pressureBits = std::bit_cast<std::uint32_t>(flow->pressure);
            } else if (auto const* source =
                           std::get_if<CellularLiquidSourceCell<TestLiquidId>>(&cell)) {
                observation.kind = 2;
                observation.liquid = source->liquid;
                observation.pressureBits = std::bit_cast<std::uint32_t>(source->pressure);
            }
            snapshot.cells.push_back(observation);
        }
    }
    snapshot.reads = basin.reads;
    snapshot.invalidWrites = basin.invalidWrites;
    snapshot.writes.reserve(basin.writes.size());
    for (auto const& write : basin.writes) {
        snapshot.writes.push_back({write.position, write.liquid,
                                   std::bit_cast<std::uint32_t>(write.level),
                                   std::bit_cast<std::uint32_t>(write.pressure)});
    }
    snapshot.interactions.reserve(basin.interactions.size());
    for (auto const& interaction : basin.interactions) {
        snapshot.interactions.push_back(
            {interaction.a, interaction.aLiquid, interaction.b, interaction.bLiquid});
    }
    snapshot.collisions.reserve(basin.collisions.size());
    for (auto const& collision : basin.collisions) {
        snapshot.collisions.push_back({collision.position, collision.liquid, collision.block});
    }
    basin.reads = 0;
    basin.writes.clear();
    basin.interactions.clear();
    basin.collisions.clear();
    return snapshot;
}

struct LiquidRunResult {
    std::vector<std::optional<std::string>> errors;
    std::vector<LiquidSnapshot> ticks;
};

void expect_liquid_snapshots_equal(LiquidSnapshot const& expected, LiquidSnapshot const& actual,
                                   std::string const& context) {
    EXPECT_EQ(actual.activeCells, expected.activeCells) << context;
    EXPECT_EQ(actual.activeWater, expected.activeWater) << context;
    EXPECT_EQ(actual.activeLava, expected.activeLava) << context;
    EXPECT_EQ(actual.reads, expected.reads) << context;
    EXPECT_EQ(actual.invalidWrites, expected.invalidWrites) << context;
    ASSERT_EQ(actual.activePositions.size(), expected.activePositions.size()) << context;
    for (std::size_t i = 0; i < expected.activePositions.size(); ++i)
        EXPECT_EQ(actual.activePositions[i], expected.activePositions[i])
            << context << " active " << i;
    ASSERT_EQ(actual.cells.size(), expected.cells.size()) << context;
    for (std::size_t i = 0; i < expected.cells.size(); ++i) {
        auto const& left = expected.cells[i];
        auto const& right = actual.cells[i];
        EXPECT_EQ(right.index, left.index) << context << " cell " << i;
        EXPECT_EQ(right.kind, left.kind) << context << " cell " << i;
        EXPECT_EQ(right.liquid, left.liquid) << context << " cell " << i;
        EXPECT_EQ(right.levelBits, left.levelBits) << context << " cell " << i;
        EXPECT_EQ(right.pressureBits, left.pressureBits) << context << " cell " << i;
    }
    ASSERT_EQ(actual.writes.size(), expected.writes.size()) << context;
    for (std::size_t i = 0; i < expected.writes.size(); ++i) {
        auto const& left = expected.writes[i];
        auto const& right = actual.writes[i];
        EXPECT_EQ(right.position, left.position) << context << " write " << i;
        EXPECT_EQ(right.liquid, left.liquid) << context << " write " << i;
        EXPECT_EQ(right.levelBits, left.levelBits) << context << " write " << i;
        EXPECT_EQ(right.pressureBits, left.pressureBits) << context << " write " << i;
    }
    ASSERT_EQ(actual.interactions.size(), expected.interactions.size()) << context;
    for (std::size_t i = 0; i < expected.interactions.size(); ++i) {
        auto const& left = expected.interactions[i];
        auto const& right = actual.interactions[i];
        EXPECT_EQ(right.a, left.a) << context << " interaction " << i;
        EXPECT_EQ(right.aLiquid, left.aLiquid) << context << " interaction " << i;
        EXPECT_EQ(right.b, left.b) << context << " interaction " << i;
        EXPECT_EQ(right.bLiquid, left.bLiquid) << context << " interaction " << i;
    }
    ASSERT_EQ(actual.collisions.size(), expected.collisions.size()) << context;
    for (std::size_t i = 0; i < expected.collisions.size(); ++i) {
        auto const& left = expected.collisions[i];
        auto const& right = actual.collisions[i];
        EXPECT_EQ(right.position, left.position) << context << " collision " << i;
        EXPECT_EQ(right.liquid, left.liquid) << context << " collision " << i;
        EXPECT_EQ(right.block, left.block) << context << " collision " << i;
    }
}

void expect_liquid_runs_equal(LiquidRunResult const& expected, LiquidRunResult const& actual,
                              std::string const& context) {
    ASSERT_EQ(actual.errors.size(), expected.errors.size()) << context;
    for (std::size_t i = 0; i < expected.errors.size(); ++i) {
        EXPECT_EQ(actual.errors[i].has_value(), expected.errors[i].has_value())
            << context << " error " << i;
        if (expected.errors[i] && actual.errors[i])
            EXPECT_EQ(*actual.errors[i], *expected.errors[i]) << context << " error " << i;
    }
    ASSERT_EQ(actual.ticks.size(), expected.ticks.size()) << context;
    for (std::size_t i = 0; i < expected.ticks.size(); ++i)
        expect_liquid_snapshots_equal(expected.ticks[i], actual.ticks[i],
                                      Star::format("{} tick {}", context, i));
}

std::optional<std::string> first_liquid_error(LiquidRunResult const& run) {
    for (auto const& error : run.errors)
        if (error)
            return error;
    return std::nullopt;
}

std::shared_ptr<DifferentialLiquidBasin> make_open_pressure_basin(std::size_t count) {
    auto width = static_cast<int>(count * 2);
    auto basin = std::make_shared<DifferentialLiquidBasin>(width, 3);
    for (int x = 0; x < width; ++x) {
        basin->cells[static_cast<std::size_t>(x)] = CellularLiquidCollisionCell{};
        basin->cells[static_cast<std::size_t>(width + x)] = CellularLiquidCollisionCell{};
        basin->cells[static_cast<std::size_t>(2 * width + x)] = CellularLiquidCollisionCell{};
    }
    for (std::size_t k = 0; k < count; ++k) {
        auto x = static_cast<int>(k * 2);
        auto const& value = PRESSURE_CASES[k % PRESSURE_CASES.size()];
        basin->cells[static_cast<std::size_t>(width + x)] =
            CellularLiquidFlowCell<TestLiquidId>{WATER, value.level, value.pressure};
        if (k % 2 == 0)
            basin->cells[static_cast<std::size_t>(2 * width + x)] =
                CellularLiquidFlowCell<TestLiquidId>{std::nullopt, 0.0f, 0.0f};
    }
    return basin;
}

std::shared_ptr<DifferentialLiquidBasin> make_apply_pressure_basin(std::size_t columns) {
    auto width = static_cast<int>(columns * 2);
    auto basin = std::make_shared<DifferentialLiquidBasin>(width, 3);
    for (int x = 0; x < width; ++x) {
        basin->cells[static_cast<std::size_t>(x)] = CellularLiquidCollisionCell{};
        basin->cells[static_cast<std::size_t>(width + x)] = CellularLiquidCollisionCell{};
        basin->cells[static_cast<std::size_t>(2 * width + x)] = CellularLiquidCollisionCell{};
    }
    for (std::size_t k = 0; k < columns; ++k) {
        auto x = static_cast<int>(k * 2);
        auto const& value = PRESSURE_CASES[k % PRESSURE_CASES.size()];
        basin->cells[static_cast<std::size_t>(width + x)] =
            CellularLiquidFlowCell<TestLiquidId>{WATER, value.level, value.pressure};
        basin->cells[static_cast<std::size_t>(2 * width + x)] =
            CellularLiquidFlowCell<TestLiquidId>{WATER, 0.75f,
                                                 0.5f + static_cast<float>((k * 3) % 11) * 0.2f};
    }
    return basin;
}

LiquidRunResult run_open_pressure_case(std::size_t count, SimulationBatches batches,
                                       std::size_t grain) {
    auto basin = make_open_pressure_basin(count);
    LiquidCellEngine<TestLiquidId> engine(TEST_SEED, special_parameters(), basin, batches, grain);
    LiquidRunResult result;
    auto width = static_cast<int>(count * 2);
    auto region = RectI(0, 1, width, 3);
    for (int tick = 0; tick < 2; ++tick) {
        engine.visit_region(region);
        auto updated = engine.update();
        if (!updated)
            result.errors.push_back(updated.error().what());
        else
            result.errors.push_back(std::nullopt);
        result.ticks.push_back(capture_liquid_state(engine, *basin, WATER, LAVA));
    }
    return result;
}

LiquidRunResult run_apply_pressure_case(std::size_t columns, SimulationBatches batches,
                                        std::size_t grain) {
    auto basin = make_apply_pressure_basin(columns);
    LiquidCellEngine<TestLiquidId> engine(TEST_SEED, special_parameters(), basin, batches, grain);
    LiquidRunResult result;
    auto width = static_cast<int>(columns * 2);
    auto region = RectI(0, 1, width, 3);
    for (int tick = 0; tick < 2; ++tick) {
        engine.visit_region(region);
        auto updated = engine.update();
        if (!updated)
            result.errors.push_back(updated.error().what());
        else
            result.errors.push_back(std::nullopt);
        result.ticks.push_back(capture_liquid_state(engine, *basin, WATER, LAVA));
    }
    return result;
}

TEST(SimulationDifferential, LiquidPressureSimdAndScalarMatchAcrossSchedulersAndGrains) {
    struct Scenario {
        std::string name;
        bool apply;
        std::size_t amount;
    };
    std::array<Scenario, 6> const scenarios{{
        {"open scalar", false, 3},
        {"open vector", false, 64},
        {"open vector tail", false, 67},
        {"apply scalar", true, 1},
        {"apply vector", true, 16},
        {"apply vector tail", true, 17},
    }};
    std::array<std::size_t, 6> const grains{1, 2, 3, 5, 7, 64};

    std::vector<LiquidRunResult> references;
    references.reserve(scenarios.size());
    for (auto const& scenario : scenarios) {
        auto reference = scenario.apply
                             ? run_apply_pressure_case(scenario.amount, SimulationBatches{}, 1)
                             : run_open_pressure_case(scenario.amount, SimulationBatches{}, 1);
        auto referenceError = first_liquid_error(reference);
        ASSERT_FALSE(referenceError.has_value())
            << scenario.name << (referenceError ? ": " + *referenceError : std::string{});
        EXPECT_FALSE(reference.ticks.empty());
        EXPECT_GT(reference.ticks[0].activeCells, 0u) << scenario.name;
        references.push_back(std::move(reference));
    }

    for_each_parallel_runtime([&](unsigned workers, SimulationBatches batches) {
        for (auto grain : grains) {
            for (std::size_t index = 0; index < scenarios.size(); ++index) {
                SCOPED_TRACE(Star::format("workers={} grain={} scenario={}", workers, grain,
                                          scenarios[index].name));
                auto actual = scenarios[index].apply
                                  ? run_apply_pressure_case(scenarios[index].amount, batches, grain)
                                  : run_open_pressure_case(scenarios[index].amount, batches, grain);
                expect_liquid_runs_equal(references[index], actual,
                                         Star::format("{} workers={} grain={}",
                                                      scenarios[index].name, workers, grain));
            }
        }
    });
}

LiquidRunResult run_flow_liquid(int ticks, SimulationBatches batches, std::size_t grain) {
    auto basin = make_flow_basin(40, 18, 0);
    LiquidCellEngine<TestLiquidId> engine(TEST_SEED, flow_parameters(), basin, batches, grain);
    engine.set_liquid_tick_delta(LAVA, 2);
    LiquidRunResult result;
    auto region = RectI(0, 1, 40, 18);
    for (int tick = 0; tick < ticks; ++tick) {
        engine.visit_region(region);
        auto updated = engine.update();
        if (!updated)
            result.errors.push_back(updated.error().what());
        else
            result.errors.push_back(std::nullopt);
        result.ticks.push_back(capture_liquid_state(engine, *basin, WATER, LAVA));
    }
    return result;
}

TEST(SimulationDifferential, LiquidFlowStatesMatchSerialAcrossSchedulersAndGrains) {
    auto reference = run_flow_liquid(6, SimulationBatches{}, 1);
    ASSERT_FALSE(first_liquid_error(reference).has_value());
    ASSERT_EQ(reference.ticks.size(), 6u);
    EXPECT_GT(reference.ticks.front().activeCells, 0u);
    for (auto const& snapshot : reference.ticks)
        EXPECT_EQ(snapshot.invalidWrites, 0u);

    std::array<std::size_t, 6> const grains{1, 5, 64, 128, 256, 1024};
    for_each_parallel_runtime([&](unsigned workers, SimulationBatches batches) {
        for (auto grain : grains) {
            SCOPED_TRACE(Star::format("workers={} grain={}", workers, grain));
            auto actual = run_flow_liquid(6, batches, grain);
            expect_liquid_runs_equal(reference, actual,
                                     Star::format("workers={} grain={}", workers, grain));
        }
    });
}

std::shared_ptr<DifferentialLiquidBasin> make_failure_basin(int width) {
    auto basin = std::make_shared<DifferentialLiquidBasin>(width, 2);
    for (int x = 0; x < width; ++x) {
        basin->cells[static_cast<std::size_t>(x)] =
            CellularLiquidFlowCell<TestLiquidId>{WATER, 1.0f, 0.5f};
        basin->cells[static_cast<std::size_t>(width + x)] = CellularLiquidCollisionCell{};
    }
    return basin;
}

LiquidRunResult run_failure_liquid(SimulationBatches batches, std::size_t grain) {
    constexpr int WIDTH = 160;
    constexpr unsigned APPLIED_BEFORE_FAILURE = 37;
    auto basin = make_failure_basin(WIDTH);
    LiquidCellEngine<TestLiquidId> engine(TEST_SEED, special_parameters(), basin, batches, grain);
    LiquidRunResult result;
    auto region = RectI(0, 0, WIDTH, 1);
    auto record = [&](std::expected<void, StarException> const& updated) {
        if (!updated)
            result.errors.push_back(updated.error().what());
        else
            result.errors.push_back(std::nullopt);
        result.ticks.push_back(capture_liquid_state(engine, *basin, WATER, LAVA));
    };

    // First update activates queued row cells; the second runs real physics.
    engine.visit_region(region);
    record(engine.update());
    record(engine.update());

    for (int x = 0; x < WIDTH; ++x)
        basin->cells[static_cast<std::size_t>(WIDTH + x)] =
            CellularLiquidFlowCell<TestLiquidId>{WATER, 0.75f, 2.0f};
    basin->readsBeforeFailure = static_cast<unsigned>(WIDTH) + APPLIED_BEFORE_FAILURE;
    record(engine.update());

    for (int recovery = 0; recovery < 2; ++recovery) {
        engine.visit_region(region);
        record(engine.update());
    }
    return result;
}

TEST(SimulationDifferential, LiquidFailurePrefixMatchesAcrossSchedulersAndGrains) {
    auto reference = run_failure_liquid(SimulationBatches{}, 1);
    ASSERT_EQ(reference.errors.size(), 5u);
    EXPECT_FALSE(reference.errors[0].has_value());
    EXPECT_FALSE(reference.errors[1].has_value());
    ASSERT_TRUE(reference.errors[2].has_value());
    EXPECT_EQ(*reference.errors[2], StarException("Differential liquid read failure").what());
    EXPECT_FALSE(reference.errors[3].has_value());
    EXPECT_FALSE(reference.errors[4].has_value());
    ASSERT_EQ(reference.ticks.size(), 5u);
    EXPECT_TRUE(reference.ticks[0].writes.empty());
    EXPECT_FALSE(reference.ticks[1].writes.empty());
    EXPECT_TRUE(reference.ticks[2].writes.empty());
    EXPECT_GT(reference.ticks[0].activeCells, 0u);

    std::array<std::size_t, 4> const grains{1, 7, 64, 128};
    for_each_parallel_runtime([&](unsigned workers, SimulationBatches batches) {
        for (auto grain : grains) {
            SCOPED_TRACE(Star::format("workers={} grain={}", workers, grain));
            auto actual = run_failure_liquid(batches, grain);
            expect_liquid_runs_equal(reference, actual,
                                     Star::format("workers={} grain={}", workers, grain));
        }
    });
}

// --- SimulationExecutor phase order and intermediate state -----------------------

struct ExecutorScenario {
    unsigned ticks;
    int failCollisionTick;
    int interruptEntitiesTick;
};

struct ExecutorObservation {
    std::vector<TickPhase> phaseCallbacks;
    std::vector<TickPhase> observedPhases;
    std::vector<std::uint32_t> observedExecuted;
    std::vector<std::optional<TickPhase>> observedFailed;
    std::vector<bool> observedInterrupted;
    std::vector<LiquidSnapshot> liquidSnapshots;
    std::vector<List<CollisionBlock>> collisionOutputs;
    std::vector<std::optional<std::string>> tickErrors;
    std::vector<std::uint32_t> executedMasks;
    std::vector<std::optional<TickPhase>> failedPhases;
    std::vector<bool> interruptedFlags;
    std::size_t timers = 0;
};

ExecutorObservation run_executor_scenario(SimulationBatches batches, std::size_t grain,
                                          ExecutorScenario scenario) {
    using P = TickPhase;
    static constexpr SimulationGraph GRAPH{
        {P::Timers, 0},
        {P::Entities, SimulationGraph::bit(P::Timers)},
        {P::Damage, SimulationGraph::bit(P::Entities)},
        {P::Environment, SimulationGraph::bit(P::Damage)},
        {P::Finish, SimulationGraph::bit(P::Environment)},
    };
    ExecutorObservation observation;
    auto basin = make_flow_basin(24, 12, 0);
    LiquidCellEngine<TestLiquidId> engine(0x5151, flow_parameters(), basin, batches, grain);
    auto liquidRegion = RectI(0, 0, 24, 12);
    auto collisionRegion = RectI::with_size({5, 7}, {64, 32});
    bool failCollision = false;
    CollisionGenerator generator;
    generator.init(
        [&](int x, int y) -> std::expected<CollisionKind, StarException> {
            if (failCollision && x == 20 && y == 18)
                return std::unexpected(StarException("collision phase failure"));
            return differential_collision_kind(x, y);
        },
        batches);
    SimulationExecutor executor;
    auto previousObserver = SimulationExecutor::phase_observer();
    SimulationExecutor::phase_observer() = [&](TickTrace const& trace, P phase) {
        observation.observedPhases.push_back(phase);
        observation.observedExecuted.push_back(trace.executed);
        observation.observedFailed.push_back(trace.failed);
        observation.observedInterrupted.push_back(trace.interrupted);
    };
    for (unsigned tickIndex = 0; tickIndex < scenario.ticks; ++tickIndex) {
        TickContext tickContext(tickIndex + 1, tickIndex + 10, 0.25f);
        failCollision = static_cast<int>(scenario.failCollisionTick) == static_cast<int>(tickIndex);
        auto result =
            executor.execute(GRAPH, tickContext,
                             [&](P phase) -> std::expected<void, StarException> {
                                 observation.phaseCallbacks.push_back(phase);
                                 switch (phase) {
                                     case P::Timers:
                                         ++observation.timers;
                                         return {};
                                     case P::Entities:
                                         {
                                             engine.visit_region(liquidRegion);
                                             if (auto updated = engine.update(); !updated)
                                                 return updated;
                                             observation.liquidSnapshots.push_back(
                                                 capture_liquid_state(engine, *basin, WATER, LAVA));
                                             if (static_cast<int>(scenario.interruptEntitiesTick) ==
                                                 static_cast<int>(tickIndex))
                                                 tickContext.interrupt();
                                             return {};
                                         }
                                     case P::Damage:
                                         {
                                             auto blocks = generator.get_blocks(collisionRegion);
                                             if (!blocks)
                                                 return std::unexpected(std::move(blocks.error()));
                                             observation.collisionOutputs.emplace_back(
                                                 std::move(*blocks));
                                             return {};
                                         }
                                     case P::Environment:
                                     case P::Finish:
                                         return {};
                                     default:
                                         std::unreachable();
                                 }
                             });
        failCollision = false;
        if (!result)
            observation.tickErrors.push_back(result.error().what());
        else
            observation.tickErrors.push_back(std::nullopt);
        observation.executedMasks.push_back(tickContext.trace.executed);
        observation.failedPhases.push_back(tickContext.trace.failed);
        observation.interruptedFlags.push_back(tickContext.trace.interrupted);
        auto last = executor.last_tick();
        EXPECT_EQ(last.executed, tickContext.trace.executed);
        EXPECT_EQ(last.interrupted, tickContext.trace.interrupted);
        EXPECT_EQ(last.step, tickContext.trace.step);
        EXPECT_EQ(last.publication, tickContext.trace.publication);
        EXPECT_EQ(last.failed.has_value(), tickContext.trace.failed.has_value());
        if (last.failed && tickContext.trace.failed)
            EXPECT_EQ(*last.failed, *tickContext.trace.failed);
    }
    SimulationExecutor::phase_observer() = std::move(previousObserver);
    return observation;
}

void expect_executor_observations_equal(ExecutorObservation const& expected,
                                        ExecutorObservation const& actual,
                                        std::string const& context) {
    EXPECT_EQ(actual.timers, expected.timers) << context;
    ASSERT_EQ(actual.phaseCallbacks.size(), expected.phaseCallbacks.size()) << context;
    for (std::size_t i = 0; i < expected.phaseCallbacks.size(); ++i)
        EXPECT_EQ(actual.phaseCallbacks[i], expected.phaseCallbacks[i])
            << context << " callback " << i;
    ASSERT_EQ(actual.observedPhases.size(), expected.observedPhases.size()) << context;
    EXPECT_EQ(actual.observedPhases, expected.observedPhases) << context;
    EXPECT_EQ(actual.observedExecuted, expected.observedExecuted) << context;
    EXPECT_EQ(actual.observedInterrupted, expected.observedInterrupted) << context;
    ASSERT_EQ(actual.observedFailed.size(), expected.observedFailed.size()) << context;
    for (std::size_t i = 0; i < expected.observedFailed.size(); ++i) {
        EXPECT_EQ(actual.observedFailed[i].has_value(), expected.observedFailed[i].has_value())
            << context << " observer " << i;
        if (expected.observedFailed[i] && actual.observedFailed[i])
            EXPECT_EQ(*actual.observedFailed[i], *expected.observedFailed[i])
                << context << " observer " << i;
    }
    ASSERT_EQ(actual.tickErrors.size(), expected.tickErrors.size()) << context;
    for (std::size_t i = 0; i < expected.tickErrors.size(); ++i) {
        EXPECT_EQ(actual.tickErrors[i].has_value(), expected.tickErrors[i].has_value())
            << context << " tick " << i;
        if (expected.tickErrors[i] && actual.tickErrors[i])
            EXPECT_EQ(*actual.tickErrors[i], *expected.tickErrors[i]) << context << " tick " << i;
    }
    EXPECT_EQ(actual.executedMasks, expected.executedMasks) << context;
    EXPECT_EQ(actual.interruptedFlags, expected.interruptedFlags) << context;
    ASSERT_EQ(actual.failedPhases.size(), expected.failedPhases.size()) << context;
    for (std::size_t i = 0; i < expected.failedPhases.size(); ++i) {
        EXPECT_EQ(actual.failedPhases[i].has_value(), expected.failedPhases[i].has_value())
            << context << " tick " << i;
        if (expected.failedPhases[i] && actual.failedPhases[i])
            EXPECT_EQ(*actual.failedPhases[i], *expected.failedPhases[i])
                << context << " tick " << i;
    }
    ASSERT_EQ(actual.liquidSnapshots.size(), expected.liquidSnapshots.size()) << context;
    for (std::size_t i = 0; i < expected.liquidSnapshots.size(); ++i)
        expect_liquid_snapshots_equal(expected.liquidSnapshots[i], actual.liquidSnapshots[i],
                                      Star::format("{} liquid {}", context, i));
    ASSERT_EQ(actual.collisionOutputs.size(), expected.collisionOutputs.size()) << context;
    for (std::size_t i = 0; i < expected.collisionOutputs.size(); ++i) {
        ASSERT_EQ(actual.collisionOutputs[i].size(), expected.collisionOutputs[i].size())
            << context << " collision phase " << i;
        for (std::size_t block = 0; block < expected.collisionOutputs[i].size(); ++block) {
            SCOPED_TRACE(context + " collision " + std::to_string(i) + " block " +
                         std::to_string(block));
            EXPECT_EQ(actual.collisionOutputs[i][block].kind,
                      expected.collisionOutputs[i][block].kind);
            EXPECT_EQ(actual.collisionOutputs[i][block].space,
                      expected.collisionOutputs[i][block].space);
            EXPECT_EQ(actual.collisionOutputs[i][block].polyBounds,
                      expected.collisionOutputs[i][block].polyBounds);
            EXPECT_EQ(actual.collisionOutputs[i][block].poly,
                      expected.collisionOutputs[i][block].poly);
        }
    }
}

TEST(SimulationDifferential, ExecutorPhaseCallbacksAndFailuresMatchAcrossSchedulers) {
    using P = TickPhase;
    constexpr std::uint32_t FULL_MASK =
        SimulationGraph::bit(P::Timers) | SimulationGraph::bit(P::Entities) |
        SimulationGraph::bit(P::Damage) | SimulationGraph::bit(P::Environment) |
        SimulationGraph::bit(P::Finish);
    std::array<ExecutorScenario, 3> const scenarios{{
        {3, -1, -1},
        {3, 1, -1},
        {2, -1, 0},
    }};

    std::vector<ExecutorObservation> references;
    references.reserve(scenarios.size());
    for (std::size_t index = 0; index < scenarios.size(); ++index) {
        references.push_back(run_executor_scenario(SimulationBatches{}, 1, scenarios[index]));
        auto const& reference = references[index];
        SCOPED_TRACE(Star::format("serial scenario {}", index));
        EXPECT_EQ(reference.tickErrors.size(), scenarios[index].ticks);
        EXPECT_EQ(reference.executedMasks.size(), scenarios[index].ticks);
        if (index == 0) {
            EXPECT_EQ(reference.phaseCallbacks.size(), 15u);
            EXPECT_EQ(reference.liquidSnapshots.size(), 3u);
            EXPECT_EQ(reference.collisionOutputs.size(), 3u);
            for (auto mask : reference.executedMasks)
                EXPECT_EQ(mask, FULL_MASK);
            for (auto const& error : reference.tickErrors)
                EXPECT_FALSE(error.has_value());
            EXPECT_EQ(reference.observedPhases, reference.phaseCallbacks);
            EXPECT_EQ(reference.observedPhases.size(), 15u);
            for (auto const& failed : reference.observedFailed)
                EXPECT_FALSE(failed.has_value());
        } else if (index == 1) {
            ASSERT_EQ(reference.tickErrors.size(), 3u);
            ASSERT_TRUE(reference.tickErrors[1].has_value());
            EXPECT_EQ(*reference.tickErrors[1], StarException("collision phase failure").what());
            EXPECT_FALSE(reference.tickErrors[0].has_value());
            EXPECT_FALSE(reference.tickErrors[2].has_value());
            EXPECT_EQ(reference.executedMasks[1], SimulationGraph::bit(P::Timers) |
                                                      SimulationGraph::bit(P::Entities) |
                                                      SimulationGraph::bit(P::Damage));
            ASSERT_TRUE(reference.failedPhases[1].has_value());
            EXPECT_EQ(*reference.failedPhases[1], P::Damage);
            EXPECT_EQ(reference.observedPhases, reference.phaseCallbacks);
            ASSERT_EQ(reference.observedPhases.size(), 13u);
            ASSERT_EQ(reference.observedFailed.size(), 13u);
            for (std::size_t i = 0; i < reference.observedFailed.size(); ++i) {
                if (i == 7) {
                    ASSERT_TRUE(reference.observedFailed[i].has_value());
                    EXPECT_EQ(*reference.observedFailed[i], P::Damage);
                } else {
                    EXPECT_FALSE(reference.observedFailed[i].has_value()) << i;
                }
            }
            EXPECT_EQ(reference.observedExecuted[7], SimulationGraph::bit(P::Timers) |
                                                         SimulationGraph::bit(P::Entities) |
                                                         SimulationGraph::bit(P::Damage));
            EXPECT_EQ(reference.executedMasks[0], FULL_MASK);
            EXPECT_EQ(reference.executedMasks[2], FULL_MASK);
        } else {
            ASSERT_EQ(reference.executedMasks.size(), 2u);
            EXPECT_EQ(reference.executedMasks[0],
                      SimulationGraph::bit(P::Timers) | SimulationGraph::bit(P::Entities));
            EXPECT_TRUE(reference.interruptedFlags[0]);
            EXPECT_FALSE(reference.interruptedFlags[1]);
            EXPECT_FALSE(reference.failedPhases[0].has_value());
            EXPECT_EQ(reference.executedMasks[1], FULL_MASK);
            for (auto const& error : reference.tickErrors)
                EXPECT_FALSE(error.has_value());
            EXPECT_EQ(reference.observedPhases, reference.phaseCallbacks);
            ASSERT_EQ(reference.observedPhases.size(), 7u);
            ASSERT_EQ(reference.observedInterrupted.size(), 7u);
            for (std::size_t i = 0; i < reference.observedInterrupted.size(); ++i)
                EXPECT_EQ(reference.observedInterrupted[i], i == 1) << i;
            for (auto const& failed : reference.observedFailed)
                EXPECT_FALSE(failed.has_value());
        }
    }

    std::array<std::size_t, 3> const grains{1, 64, 1024};
    for_each_parallel_runtime([&](unsigned workers, SimulationBatches batches) {
        for (auto grain : grains) {
            for (std::size_t index = 0; index < scenarios.size(); ++index) {
                SCOPED_TRACE(
                    Star::format("workers={} grain={} scenario={}", workers, grain, index));
                auto actual = run_executor_scenario(batches, grain, scenarios[index]);
                expect_executor_observations_equal(references[index], actual,
                                                   Star::format("workers={} grain={} scenario={}",
                                                                workers, grain, index));
            }
        }
    });
}

#if defined(STAR_ENABLE_STDEXEC)
// --- Optional stdexec adapters ---------------------------------------------------

struct StdexecObservation {
    unsigned calls = 0;
    std::optional<int> value;
    std::optional<StarException> error;
    bool stopped = false;
};

struct StdexecReceiver {
    using receiver_concept = stdexec::receiver_tag;
    StdexecObservation& result;
    stdexec::inplace_stop_token token{};
    std::optional<std::reference_wrapper<std::latch>> terminal{};

    auto get_env() const noexcept {
        return stdexec::prop{stdexec::get_stop_token, token};
    }
    void set_value() && noexcept {
        ++result.calls;
        if (terminal)
            terminal->get().count_down();
    }
    void set_value(int value) && noexcept {
        ++result.calls;
        result.value = value;
        if (terminal)
            terminal->get().count_down();
    }
    void set_error(StarException error) && noexcept {
        ++result.calls;
        result.error.emplace(std::move(error));
        if (terminal)
            terminal->get().count_down();
    }
    void set_stopped() && noexcept {
        ++result.calls;
        result.stopped = true;
        if (terminal)
            terminal->get().count_down();
    }
};

constexpr std::size_t STDEXEC_PARTITIONS = 10;

LiquidRunResult run_liquid_partition(std::size_t partition, SimulationBatches batches,
                                     std::size_t grain,
                                     std::optional<std::string> const& failureMessage) {
    auto basin = make_flow_basin(12, 6, static_cast<unsigned>(partition));
    if (failureMessage) {
        basin->failureMessage = *failureMessage;
        basin->readsBeforeFailure = 5;
    }
    LiquidCellEngine<TestLiquidId> engine(0x1000 + partition, flow_parameters(), basin, batches,
                                          grain);
    LiquidRunResult result;
    auto region = RectI(0, 0, 12, 6);
    for (int tick = 0; tick < 2; ++tick) {
        engine.visit_region(region);
        auto updated = engine.update();
        if (!updated) {
            result.errors.push_back(updated.error().what());
            return result;
        }
        result.errors.push_back(std::nullopt);
        result.ticks.push_back(capture_liquid_state(engine, *basin, WATER, LAVA));
    }
    return result;
}

TEST(SimulationDifferential, ColdWaveSenderDrainsBeforeContinuationAndRespectsStop) {
    ExecutionRuntime runtime("wave sender", 2);
    std::array<int, 2> values{};
    auto makeSender = [&] {
        return as_stdexec_sender<PREPARE, 0>(SimulationBatches(runtime).shared_world(),
                                             [&](Stage stage)
                                                 -> std::expected<void, StarException> {
                                                 ++values[std::size_t(stage)];
                                                 return {};
                                             }) |
               stdexec::then([&]() noexcept { return values[0] + values[1]; });
    };
    stdexec::inplace_stop_source stop;
    StdexecObservation cancelled;
    auto first = stdexec::connect(makeSender(), StdexecReceiver{cancelled, stop.get_token()});
    stop.request_stop();
    stdexec::start(first);
    EXPECT_TRUE(cancelled.stopped);
    EXPECT_EQ(values, (std::array<int, 2>{}));
    StdexecObservation result;
    auto second = stdexec::connect(makeSender(), StdexecReceiver{result});
    stdexec::start(second);
    EXPECT_EQ(result.value, 2);
    EXPECT_EQ(result.calls, 1u);
    EXPECT_TRUE(runtime.finish());
}

TEST(SimulationDifferential, StdexecBatchSenderMatchesSerialLiquidKernel) {
    std::vector<LiquidRunResult> references;
    references.reserve(STDEXEC_PARTITIONS);
    for (std::size_t partition = 0; partition < STDEXEC_PARTITIONS; ++partition) {
        references.push_back(run_liquid_partition(partition, SimulationBatches{}, 1, std::nullopt));
        ASSERT_FALSE(first_liquid_error(references.back()).has_value());
    }

    std::array<std::size_t, 3> const grains{1, 5, 10};
    for_each_parallel_runtime([&](unsigned workers, SimulationBatches batches) {
        for (auto grain : grains) {
            SCOPED_TRACE(Star::format("workers={} grain={}", workers, grain));
            std::vector<LiquidRunResult> actual(STDEXEC_PARTITIONS);
            std::array<std::size_t, STDEXEC_PARTITIONS> invocations{};
            auto sender =
                as_stdexec_sender(batches, STDEXEC_PARTITIONS, grain,
                                  [&](std::size_t first, std::size_t last,
                                      std::size_t) -> std::expected<void, StarException> {
                                      for (auto partition = first; partition < last; ++partition) {
                                          ++invocations[partition];
                                          actual[partition] =
                                              run_liquid_partition(partition, SimulationBatches{},
                                                                   1, std::nullopt);
                                          if (auto error = first_liquid_error(actual[partition]))
                                              return std::unexpected(StarException(*error));
                                      }
                                      return {};
                                  }) |
                stdexec::then([]() noexcept { return 7; });
            StdexecObservation observation;
            auto operation = stdexec::connect(std::move(sender), StdexecReceiver{observation});
            stdexec::start(operation);
            EXPECT_EQ(observation.calls, 1u);
            EXPECT_EQ(observation.value, 7);
            EXPECT_FALSE(observation.error.has_value());
            EXPECT_FALSE(observation.stopped);
            for (std::size_t partition = 0; partition < STDEXEC_PARTITIONS; ++partition) {
                EXPECT_EQ(invocations[partition], 1u) << "partition " << partition;
                expect_liquid_runs_equal(references[partition], actual[partition],
                                         Star::format("workers={} grain={} partition={}", workers,
                                                      grain, partition));
            }
        }

        for (auto grain : grains) {
            SCOPED_TRACE(Star::format("error workers={} grain={}", workers, grain));
            auto sender =
                as_stdexec_sender(batches, STDEXEC_PARTITIONS, grain,
                                  [&](std::size_t first, std::size_t last,
                                      std::size_t) -> std::expected<void, StarException> {
                                      for (auto partition = first; partition < last; ++partition) {
                                          std::optional<std::string> failure;
                                          if (partition == 3)
                                              failure = "partition 3 failure";
                                          else if (partition == 7)
                                              failure = "partition 7 failure";
                                          auto ran =
                                              run_liquid_partition(partition, SimulationBatches{},
                                                                   1, failure);
                                          if (auto error = first_liquid_error(ran))
                                              return std::unexpected(StarException(*error));
                                      }
                                      return {};
                                  });
            StdexecObservation observation;
            auto operation = stdexec::connect(std::move(sender), StdexecReceiver{observation});
            stdexec::start(operation);
            EXPECT_EQ(observation.calls, 1u);
            ASSERT_TRUE(observation.error.has_value());
            auto serial = run_liquid_partition(3, SimulationBatches{}, 1, "partition 3 failure");
            auto first = first_liquid_error(serial);
            ASSERT_TRUE(first);
            EXPECT_EQ(observation.error->what(), StarException(*first).what());
            EXPECT_FALSE(observation.stopped);
            EXPECT_FALSE(observation.value.has_value());
        }

        stdexec::inplace_stop_source stop;
        stop.request_stop();
        std::array<std::size_t, STDEXEC_PARTITIONS> invoked{};
        auto stoppedSender =
            as_stdexec_sender(batches, STDEXEC_PARTITIONS, 1,
                              [&](std::size_t first, std::size_t last,
                                  std::size_t) -> std::expected<void, StarException> {
                                  for (auto partition = first; partition < last; ++partition)
                                      ++invoked[partition];
                                  return {};
                              });
        StdexecObservation stoppedObservation;
        auto stoppedOperation =
            stdexec::connect(std::move(stoppedSender),
                             StdexecReceiver{stoppedObservation, stop.get_token()});
        stdexec::start(stoppedOperation);
        EXPECT_EQ(stoppedObservation.calls, 1u);
        EXPECT_TRUE(stoppedObservation.stopped);
        EXPECT_FALSE(stoppedObservation.error.has_value());
        for (auto count : invoked)
            EXPECT_EQ(count, 0u);
    });
}

TEST(SimulationDifferential, StdexecSchedulerRunsKernelAndPropagatesFailure) {
    auto reference = run_liquid_partition(0, SimulationBatches{}, 1, std::nullopt);
    ASSERT_FALSE(first_liquid_error(reference).has_value());

    for (auto workers : WORKER_COUNTS) {
        SCOPED_TRACE(Star::format("workers={}", workers));
        ExecutionRuntime runtime(Star::format("stdexec scheduler {}", workers), workers);
        SimulationBatches batches(runtime);
        auto worker = runtime.scheduler();
        ASSERT_TRUE(worker);

        {
            ExecutionScope scope(*worker);
            std::latch terminal{1};
            StdexecObservation observation;
            std::thread::id executionThread{};
            LiquidRunResult actual;
            auto sender =
                stdexec::schedule(StdexecScheduler(scope)) | stdexec::then([&]() noexcept {
                    executionThread = std::this_thread::get_id();
                    actual = run_liquid_partition(0, batches, 1, std::nullopt);
                    return 42;
                });
            auto operation =
                stdexec::connect(std::move(sender),
                                 StdexecReceiver{observation, stdexec::inplace_stop_token{},
                                                 std::ref(terminal)});
            stdexec::start(operation);
            terminal.wait();
            EXPECT_TRUE(scope.join());
            EXPECT_EQ(observation.calls, 1u);
            EXPECT_EQ(observation.value, 42);
            EXPECT_FALSE(observation.error.has_value());
            EXPECT_FALSE(observation.stopped);
            EXPECT_NE(executionThread, std::this_thread::get_id());
            expect_liquid_runs_equal(reference, actual, Star::format("workers={}", workers));
        }

        {
            ExecutionScope scope(*worker);
            std::latch terminal{1};
            StdexecObservation observation;
            auto failure =
                stdexec::schedule(StdexecScheduler(scope)) | stdexec::let_value([&]() noexcept {
                    return as_stdexec_sender(
                        schedule<void>(scope, [](std::stop_token) -> TaskResult<void> {
                            return std::unexpected(StarException("scheduler failure"));
                        }));
                });
            auto operation =
                stdexec::connect(std::move(failure),
                                 StdexecReceiver{observation, stdexec::inplace_stop_token{},
                                                 std::ref(terminal)});
            stdexec::start(operation);
            terminal.wait();
            auto joined = scope.join();
            EXPECT_FALSE(joined);
            EXPECT_EQ(joined.error().what(), StarException("scheduler failure").what());
            EXPECT_EQ(observation.calls, 1u);
            ASSERT_TRUE(observation.error.has_value());
            EXPECT_EQ(observation.error->what(), StarException("scheduler failure").what());
            EXPECT_FALSE(observation.stopped);
        }
        EXPECT_TRUE(runtime.finish());
    }
}
#endif

}  // namespace
