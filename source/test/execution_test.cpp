import std;
import star.execution;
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
    constexpr unsigned count = 128;
    std::thread producer([&] {
        for (unsigned i = 0; i < count; ++i) {
            if (i == count / 2)
                race.arrive_and_wait();
            child.submit(succeed, [&](auto const&, auto const&) { ++deliveries; });
        }
    });
    race.arrive_and_wait();
    root.request_stop();
    producer.join();
    ASSERT_TRUE(root.join());
    EXPECT_EQ(deliveries, count);
    auto stats = root.stats();
    EXPECT_GE(stats.succeeded + stats.stopped, count / 2);
    EXPECT_LE(stats.succeeded + stats.stopped, count);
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

// Feasibility probe, deliberately independent of a particular P2300 library.
// The operation owns its work until start; the scope owns it through resume.
struct ProbeSender {
    ExecutionScope& scope;
    ExecutionWork work;

    struct Operation {
        ExecutionScope& scope;
        ExecutionWork work;
        ExecutionReceiver receiver;
        void start() && noexcept {
            scope.submit(std::move(work), std::move(receiver));
        }
    };
    Operation connect(ExecutionReceiver receiver) && noexcept {
        return {scope, std::move(work), std::move(receiver)};
    }
};

struct ProbeAwaiter {
    ProbeSender sender;
    ExecutionResult result;
    bool await_ready() const noexcept {
        return false;
    }
    void await_suspend(std::coroutine_handle<> continuation) noexcept {
        // Completion may resume and destroy this frame before start returns.
        auto operation =
            std::move(sender).connect([this, continuation](auto const&, auto const& outcome) {
                result = outcome;
                continuation.resume();
            });
        std::move(operation).start();
    }
    ExecutionResult await_resume() noexcept {
        return std::move(result);
    }
};

struct ProbeTask {
    struct promise_type {
        ProbeTask get_return_object() noexcept {
            return {};
        }
        std::suspend_never initial_suspend() noexcept {
            return {};
        }
        std::suspend_never final_suspend() noexcept {
            return {};
        }
        void return_void() noexcept {}
        void unhandled_exception() noexcept {
            std::terminate();
        }
    };
};

struct Observation {
    std::thread::id resumed;
    ExecutionResult outcome;
};

ProbeTask observe(ProbeSender sender, Observation& observation) {
    observation.outcome = co_await ProbeAwaiter{std::move(sender), {}};
    observation.resumed = std::this_thread::get_id();
}

TEST(ExecutionScope, ColdSenderResumesCoroutineOnCompletingThreadWithoutExceptions) {
    ExecutionRuntime runtime("coroutine", 1);
    auto scheduler = runtime.scheduler();
    ASSERT_TRUE(scheduler);
    ExecutionScope scope(*scheduler);
    Observation value, error, stopped;
    auto caller = std::this_thread::get_id();
    std::thread::id invoked;
    ProbeSender sender{scope, [&](std::stop_token) {
                           invoked = std::this_thread::get_id();
                           return ExecutionStatus::Succeeded;
                       }};
    EXPECT_EQ(invoked, std::thread::id{});
    observe(std::move(sender), value);
    observe({scope,
             [](std::stop_token) -> ExecutionResult {
                 return std::unexpected(StarException("probe failure"));
             }},
            error);
    EXPECT_FALSE(scope.join());
    EXPECT_NE(invoked, caller);
    EXPECT_EQ(value.resumed, invoked);
    EXPECT_TRUE(value.outcome == ExecutionStatus::Succeeded);
    EXPECT_EQ(error.resumed, invoked);
    EXPECT_FALSE(error.outcome);
    observe({scope, succeed}, stopped);
    EXPECT_EQ(stopped.resumed, caller);
    EXPECT_TRUE(stopped.outcome == ExecutionStatus::Stopped);
}
}  // namespace
