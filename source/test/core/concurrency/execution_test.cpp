import std;
import star.execution;
import star.simulation_batches;
import star.format;
import star.string;
import star.unique_function;
import star.worker_pool;

#include "gtest/gtest.h"

using namespace Star;

namespace {
ExecutionResult succeed(std::stop_token) {
    return ExecutionStatus::Succeeded;
}

TEST(SimulationBatches, CoversUnevenRangesAndRunsNestedWorkOnSingleWorker) {
    ExecutionRuntime runtime("simulation", 1);
    SimulationBatches batches(runtime);
    auto const owner = std::this_thread::get_id();
    std::array<unsigned, 37> values{};
    std::array<std::thread::id, 3> threads{};
    auto result = batches.run(values.size(), 10, [&](auto first, auto last, auto slot) {
        threads[slot] = std::this_thread::get_id();
        return batches.run(last - first, 3,
                           [&](auto from, auto to, auto) -> std::expected<void, StarException> {
                               for (auto i = from; i < to; ++i)
                                   values[first + i] += slot + 1;
                               return {};
                           });
    });
    ASSERT_TRUE(result) << result.error().what();
    EXPECT_EQ(threads[0], owner);
    EXPECT_NE(threads[1], owner);
    EXPECT_TRUE(threads[2] == threads[1] || threads[2] == owner);
    for (unsigned i = 0; i < values.size(); ++i)
        EXPECT_EQ(values[i], i < 13 ? 1u : i < 25 ? 2u : 3u);
}

TEST(SimulationBatches, StopSkipsOnlyUnstartedPartitionsAndPreservesCommittedResults) {
    SimulationBatches batches;
    std::stop_source stop;
    auto work = [&, count = std::make_unique<unsigned>(0)](auto first, auto last, auto slot)
        -> std::expected<void, StarException> {
        EXPECT_EQ(first, 0u);
        EXPECT_EQ(last, 10u);
        EXPECT_EQ(slot, 0u);
        EXPECT_LE(++*count, 2u);
        stop.request_stop();
        return {};
    };
    auto partial = batches.run(30, 10, work, stop.get_token());
    ASSERT_FALSE(partial);
    EXPECT_EQ(partial.error().what(), StarException("Simulation wave cancelled").what());

    stop = std::stop_source{};
    EXPECT_TRUE(batches.run(10, 10, std::ref(work), stop.get_token()));
    EXPECT_TRUE(stop.stop_requested());
    stop = std::stop_source{};
    auto failed = batches.run(
        30, 10,
        [&](auto, auto, auto) -> std::expected<void, StarException> {
            stop.request_stop();
            return std::unexpected(StarException("committed failure"));
        },
        stop.get_token());
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().what(), StarException("committed failure").what());
}

TEST(SimulationBatches, PreStartStopWinsOverPoolShutdown) {
    ExecutionRuntime runtime("stopped", 1);
    SimulationBatches batches(runtime);
    ASSERT_TRUE(runtime.finish());
    std::stop_source stop;
    stop.request_stop();
    unsigned calls = 0;
    auto work = [&](auto, auto, auto) -> std::expected<void, StarException> {
        ++calls;
        return {};
    };
    for (auto count : {0u, 1u, 8u}) {
        auto result = batches.run(count, 1, work, stop.get_token());
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().what(), StarException("Simulation wave cancelled").what());
    }
    EXPECT_EQ(calls, 0u);
}

TEST(SimulationBatches, WorldOwnerConsumesLastLaneWithoutChangingLogicalRanges) {
    ExecutionRuntime runtime("single lane", 1);
    WorldBudget::Turn turn(runtime.world_budget(), true, {});
    ASSERT_TRUE(turn);
    auto batches = SimulationBatches(runtime).shared_world();
    auto owner = std::this_thread::get_id();
    std::array<unsigned, 17> values{};
    auto result =
        batches.run(values.size(), 2,
                    [&](auto first, auto last, auto slot) -> std::expected<void, StarException> {
                        if (std::this_thread::get_id() != owner)
                            return std::unexpected(StarException("world exceeded its lane budget"));
                        for (auto i = first; i < last; ++i)
                            values[i] += slot + 1;
                        return {};
                    });
    ASSERT_TRUE(result) << result.error().what();
    EXPECT_EQ(values,
              (std::array<unsigned, 17>{1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8}));
}

TEST(SimulationBatches, QueuedWorldCannotTakeAnInFlightHelperLane) {
    ExecutionRuntime runtime("joined budget", 2);
    auto& budget = runtime.world_budget();
    WorldBudget::Turn owner(budget, true, {});
    auto batches = SimulationBatches(runtime).shared_world();
    std::atomic<bool> entered = false;
    std::binary_semaphore release{0};
    std::jthread queued;
    auto done = batches.run(2, 1, [&](auto, auto, auto slot) -> std::expected<void, StarException> {
        if (slot) {
            if (!release.try_acquire_for(std::chrono::seconds(5)))
                return std::unexpected(StarException("helper was not released"));
            return std::unexpected(StarException("failed helper"));
        }
        queued = std::jthread([&](std::stop_token stop) {
            WorldBudget::Turn turn(budget, false, stop);
            entered = bool(turn);
        });
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (budget.demand() < 2 && !entered && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        EXPECT_EQ(budget.demand(), 2u);
        queued.request_stop();
        queued.join();
        release.release();
        return {};
    });
    ASSERT_FALSE(done);
    EXPECT_EQ(done.error().what(), StarException("failed helper").what());
    EXPECT_FALSE(entered);
    EXPECT_EQ(budget.demand(), 1u);
    // The failed wave has retired even though its owner is still admitted.
    WorldBudget::Helpers available(budget, 1);
    EXPECT_EQ(available.count(), 1u);
}

TEST(SimulationBatches, NestedOwnerCannotBorrowWorldHelpersTwice) {
    ExecutionRuntime runtime("nested owner", 2);
    WorldBudget::Turn turn(runtime.world_budget(), true, {});
    ASSERT_TRUE(turn);
    auto batches = SimulationBatches(runtime).shared_world();
    std::array<std::thread::id, 8> threads{};
    auto result = batches.run(threads.size(), 1, [&](auto, auto, auto slot) {
        auto lane = std::this_thread::get_id();
        threads[slot] = lane;
        return batches.run(4, 1, [&](auto, auto, auto) -> std::expected<void, StarException> {
            if (std::this_thread::get_id() != lane)
                return std::unexpected(StarException("nested batch borrowed another helper"));
            return {};
        });
    });
    ASSERT_TRUE(result) << result.error().what();
    EXPECT_EQ(threads[0], std::this_thread::get_id());
    EXPECT_NE(threads[1], threads[0]);
    for (auto thread : threads)
        EXPECT_TRUE(thread == threads[0] || thread == threads[1]);
}

TEST(SimulationBatches, SaturatedPoolUsesCallerWithoutWaitingForUnrelatedWork) {
    ExecutionRuntime runtime("busy", 1);
    auto pool = runtime.workers();
    ASSERT_TRUE(pool);
    std::binary_semaphore busy{0}, release{0};
    auto occupied = pool->get().add_work([&]() -> std::expected<void, StarException> {
        busy.release();
        if (!release.try_acquire_for(std::chrono::seconds(5)))
            return std::unexpected(StarException("batch blocked behind occupied lane"));
        return {};
    });
    busy.acquire();
    auto owner = std::this_thread::get_id();
    std::array<unsigned, 8> counts{};
    auto done =
        SimulationBatches(runtime).run(1024, 128,
                                       [&](auto first, auto last,
                                           auto slot) -> std::expected<void, StarException> {
                                           if (std::this_thread::get_id() != owner)
                                               return std::unexpected(
                                                   StarException("expected owner execution"));
                                           counts[slot] = static_cast<unsigned>(last - first);
                                           return {};
                                       });
    release.release();
    ASSERT_TRUE(occupied.finish());
    ASSERT_TRUE(done);
    EXPECT_TRUE(std::ranges::all_of(counts, [](auto n) { return n == 128; }));
}

TEST(SimulationBatches, DrainsBorrowedWorkAndReturnsFirstLogicalFailure) {
    ExecutionRuntime runtime("ordered", 2);
    SimulationBatches batches(runtime);
    std::binary_semaphore later{0};
    std::array<bool, 4> finished{};
    auto result =
        batches.run(40, 10, [&](auto, auto, auto slot) -> std::expected<void, StarException> {
            if (slot == 1 && !later.try_acquire_for(std::chrono::seconds(5)))
                return std::unexpected(StarException("worker did not run concurrently"));
            finished[slot] = true;
            if (slot == 2) {
                later.release();
                return std::unexpected(StarException("second"));
            }
            if (slot == 1)
                return std::unexpected(StarException("first"));
            return {};
        });
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().what(), StarException("first").what());
    EXPECT_TRUE(std::ranges::all_of(finished, std::identity{}));
    ASSERT_TRUE(runtime.finish());
    unsigned calls = 0;
    auto increment = [&](auto, auto, auto) -> std::expected<void, StarException> {
        ++calls;
        return {};
    };
    EXPECT_FALSE(batches.run(40, 10, increment));
    EXPECT_TRUE(batches.run(0, 10, increment));
    EXPECT_EQ(calls, 0u);
    EXPECT_TRUE(batches.run(19, 10, increment));
    EXPECT_EQ(calls, 1u);
}

TEST(ExecutionScope, ExternalStopReachesDescendantsWithoutJoiningInsideCallback) {
    ExecutionRuntime runtime("parent lifetime", 1);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    std::stop_source lifetime;
    ExecutionScope root(*worker, lifetime.get_token());
    auto child = root.child();
    std::binary_semaphore entered{0}, release{0};
    bool refused = false;
    child.submit([&](std::stop_token stop) {
        std::stop_callback callback(stop, [&] {
            refused = !root.join();
            release.release();
        });
        entered.release();
        if (!release.try_acquire_for(std::chrono::seconds(5)))
            return ExecutionStatus::Succeeded;
        return ExecutionStatus::Stopped;
    });
    entered.acquire();
    lifetime.request_stop();
    ASSERT_TRUE(root.join());
    EXPECT_TRUE(refused);
    EXPECT_EQ(child.submit(succeed), 0u);
    EXPECT_EQ(root.stats().stopped, 1u);
    EXPECT_EQ(root.stats().pending, 0u);
    ExecutionScope late(*worker, lifetime.get_token());
    EXPECT_EQ(late.submit(succeed), 0u);
}

TEST(ExecutionScope, JoinsDescendantsAndKeepsSubmissionOrderOnFailure) {
    ExecutionRuntime runtime("descendants", 2);
    auto scheduler = runtime.scheduler();
    ASSERT_TRUE(scheduler);
    ExecutionScope root(*scheduler);
    auto child = root.child();
    auto leaf = child.child();
    std::latch firstStarted(1), secondCompleted(1);
    std::optional<ExecutionTrace> first, second;
    auto id = leaf.submit(
        [&](std::stop_token) -> ExecutionResult {
            firstStarted.count_down();
            secondCompleted.wait();
            return std::unexpected(StarException("first"));
        },
        [&](auto const& trace, auto const&) { first = trace; });
    firstStarted.wait();
    auto next =
        root.submit([](std::stop_token)
                        -> ExecutionResult { return std::unexpected(StarException("second")); },
                    [&](auto const& trace, auto const&) {
                        second = trace;
                        secondCompleted.count_down();
                    });
    auto result = root.join();
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().what(), StarException("first").what());
    ASSERT_TRUE(first && second);
    EXPECT_EQ(first->id, id);
    EXPECT_EQ(second->id, next);
    EXPECT_LT(id, next);
    EXPECT_NE(first->thread, second->thread);
    auto stats = root.stats();
    EXPECT_EQ(stats.failed, 2u);
    EXPECT_EQ(stats.pending, 0u);
    EXPECT_EQ(stats.queued, first->queued + second->queued);
    EXPECT_EQ(stats.elapsed, first->elapsed + second->elapsed);
    EXPECT_EQ(child.stats().failed, 1u);
    EXPECT_FALSE(leaf.join());
    bool rejected = false;
    EXPECT_EQ(child.submit(succeed,
                           [&](auto const&, auto const& outcome) {
                               rejected = outcome == ExecutionStatus::Stopped;
                           }),
              0u);
    EXPECT_TRUE(rejected);
}

TEST(ExecutionScope, StopSkipsQueuedWorkButDoesNotOverrideRunningResults) {
    ExecutionRuntime runtime("stop", 1);
    auto scheduler = runtime.scheduler();
    ASSERT_TRUE(scheduler);
    ExecutionScope root(*scheduler);
    auto child = root.child();
    auto leaf = child.child();
    auto sibling = root.child();
    std::latch running(1), release(1);
    int skipped = 0;
    leaf.submit([&](std::stop_token stop) {
        std::stop_callback onStop(stop, [&] {
            EXPECT_FALSE(leaf.join());
            EXPECT_FALSE(runtime.finish());
            EXPECT_GT(root.stats().pending, 0u);
        });
        running.count_down();
        release.wait();
        EXPECT_TRUE(stop.stop_requested());
        return ExecutionStatus::Succeeded;
    });
    running.wait();
    leaf.submit([&](std::stop_token) {
        ++skipped;
        return ExecutionStatus::Succeeded;
    });
    sibling.submit(succeed);
    child.request_stop();
    release.count_down();
    ASSERT_TRUE(root.join());
    EXPECT_EQ(skipped, 0);
    EXPECT_EQ(root.stats().succeeded, 2u);
    EXPECT_EQ(leaf.stats().stopped, 1u);
    EXPECT_EQ(sibling.stats().succeeded, 1u);
}

TEST(ExecutionScope, ConcurrentStopAndAdmissionCompleteExactlyOnce) {
    ExecutionRuntime runtime("race", 2);
    auto scheduler = runtime.scheduler();
    ASSERT_TRUE(scheduler);
    ExecutionScope root(*scheduler);
    auto child = root.child();
    std::atomic<unsigned> deliveries = 0;
    std::barrier race(2);
    constexpr unsigned COUNT = 128;
    std::thread producer([&] {
        for (unsigned i = 0; i < COUNT; ++i) {
            if (i == COUNT / 2)
                race.arrive_and_wait();
            child.submit(succeed, [&](auto const&, auto const&) { ++deliveries; });
        }
    });
    race.arrive_and_wait();
    root.request_stop();
    producer.join();
    ASSERT_TRUE(root.join());
    EXPECT_EQ(deliveries, COUNT);
    auto stats = root.stats();
    EXPECT_GE(stats.succeeded + stats.stopped, COUNT / 2);
    EXPECT_LE(stats.succeeded + stats.stopped, COUNT);
    EXPECT_EQ(stats.pending, 0u);
}

TEST(ExecutionScope, DestructionWaitsForCooperativeStopReceiverAndCaptures) {
    ExecutionRuntime runtime("destruction", 1);
    auto scheduler = runtime.scheduler();
    ASSERT_TRUE(scheduler);
    std::latch running(1), stopSeen(1);
    bool delivered = false;
    auto lifetime = std::make_shared<int>(17);
    std::weak_ptr<int> observed(lifetime);
    {
        ExecutionScope scope(*scheduler);
        scope.submit(
            [&, owned = std::move(lifetime)](std::stop_token token) {
                std::stop_callback release(token, [&] { stopSeen.count_down(); });
                running.count_down();
                stopSeen.wait();
                EXPECT_EQ(*owned, 17);
                return ExecutionStatus::Stopped;
            },
            [&](auto const&, auto const& outcome) {
                delivered = outcome == ExecutionStatus::Stopped;
            });
        running.wait();
    }
    EXPECT_TRUE(delivered);
    EXPECT_TRUE(observed.expired());
}

TEST(ExecutionScope, CooperativeDrainAndSynchronousRejection) {
    ExecutionRuntime runtime("drain", 1);
    auto scheduler = runtime.scheduler();
    ASSERT_TRUE(scheduler);
    auto owner = std::this_thread::get_id();
    ExecutionScope scope(*scheduler);
    std::latch busy(1), release(1);
    scope.submit([&](std::stop_token) {
        busy.count_down();
        release.wait();
        return ExecutionStatus::Succeeded;
    });
    busy.wait();
    scope.submit([&](std::stop_token) {
        EXPECT_EQ(owner, std::this_thread::get_id());
        EXPECT_TRUE(scheduler->is_current());
        EXPECT_FALSE(runtime.scheduler());
        EXPECT_FALSE(runtime.finish());
        release.count_down();
        return ExecutionStatus::Succeeded;
    });
    ASSERT_TRUE(runtime.finish());
    bool returned = false;
    scope.submit(succeed, [&](auto const& trace, auto const& outcome) {
        EXPECT_EQ(trace.thread, owner);
        returned = outcome == ExecutionStatus::Stopped;
    });
    EXPECT_TRUE(returned);
    ASSERT_TRUE(scope.join());
    EXPECT_EQ(scope.stats().succeeded, 2u);
    EXPECT_EQ(scope.stats().stopped, 1u);
}

TEST(ExecutionScope, BorrowedPoolStopDeliversStoppedToQueuedReceiver) {
    WorkerPool pool("borrowed");
    EXPECT_FALSE(WorkerScheduler::from(pool));
    ASSERT_TRUE(pool.start(1));
    auto scheduler = WorkerScheduler::from(pool);
    ASSERT_TRUE(scheduler);
    ExecutionScope scope(*scheduler);
    std::latch busy(1), release(1);
    scope.submit([&](std::stop_token) {
        busy.count_down();
        release.wait();
        return ExecutionStatus::Succeeded;
    });
    busy.wait();
    scope.submit(succeed, [&](auto const&, auto const& result) {
        EXPECT_TRUE(result == ExecutionStatus::Stopped);
        release.count_down();
    });
    ASSERT_TRUE(pool.stop());
    ASSERT_TRUE(scope.join());
    EXPECT_EQ(scope.stats().stopped, 1u);
}

TEST(ExecutionScope, AncestorStopSkipsPendingDescendantsAndKeepsRunningFailure) {
    ExecutionRuntime runtime("cancel-failure", 1);
    auto scheduler = runtime.scheduler();
    ASSERT_TRUE(scheduler);
    ExecutionScope root(*scheduler);
    auto child = root.child();
    auto leaf = child.child();
    std::latch running(1), release(1);
    int skipped = 0;
    root.submit([&](std::stop_token stop) -> ExecutionResult {
        running.count_down();
        release.wait();
        EXPECT_TRUE(stop.stop_requested());
        return std::unexpected(StarException("committed running failure"));
    });
    running.wait();
    leaf.submit([&](std::stop_token) -> ExecutionResult {
        ++skipped;
        return ExecutionStatus::Succeeded;
    });
    root.request_stop();
    release.count_down();
    auto joined = root.join();
    ASSERT_FALSE(joined);
    EXPECT_EQ(joined.error().what(), StarException("committed running failure").what());
    EXPECT_EQ(skipped, 0);
    auto stats = root.stats();
    EXPECT_EQ(stats.failed, 1u);
    EXPECT_EQ(stats.stopped, 1u);
    EXPECT_EQ(stats.pending, 0u);

    bool rejected = false;
    EXPECT_EQ(leaf.submit([](std::stop_token)
                              -> ExecutionResult { return ExecutionStatus::Succeeded; },
                          [&](auto const&, auto const& outcome) {
                              rejected = outcome == ExecutionStatus::Stopped;
                          }),
              0u);
    EXPECT_TRUE(rejected);
    ASSERT_TRUE(runtime.finish());
}

}  // namespace
