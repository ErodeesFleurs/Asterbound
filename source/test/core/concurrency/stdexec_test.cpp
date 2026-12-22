import std;
import stdexec;
import star.execution;
import star.format;
import star.simulation_batches;
import star.stdexec;
import star.string;
import star.task;
import star.unique_function;

#include "gtest/gtest.h"

using namespace Star;

namespace {
struct Observation {
    unsigned calls = 0;
    std::optional<int> value;
    std::optional<StarException> error;
    bool stopped = false;
};

struct Receiver {
    using receiver_concept = stdexec::receiver_tag;
    Observation& result;
    stdexec::inplace_stop_token token{};

    auto get_env() const noexcept {
        return stdexec::prop{stdexec::get_stop_token, token};
    }
    void set_value() && noexcept {
        ++result.calls;
    }
    void set_value(int value) && noexcept {
        ++result.calls;
        result.value = value;
    }
    void set_error(StarException error) && noexcept {
        ++result.calls;
        result.error.emplace(std::move(error));
    }
    void set_stopped() && noexcept {
        ++result.calls;
        result.stopped = true;
    }
};

Task<std::unique_ptr<int>> worker_value(WorkerScheduler worker) {
    co_return TaskResult<std::unique_ptr<int>>{
        std::make_unique<int>(worker.is_current() ? 40 : -1)};
}

TEST(Stdexec, ScheduleComposesWithColdMoveOnlyCoroutine) {
    static_assert(stdexec::scheduler<StdexecScheduler>);
    static_assert(stdexec::receiver<Receiver>);
    ExecutionRuntime runtime("stdexec", 1);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    ExecutionScope scope(*worker);
    StdexecScheduler scheduler(scope);
    auto hop = stdexec::schedule(scheduler);
    static_assert(stdexec::sender_in<decltype(hop)>);
    EXPECT_EQ(stdexec::get_completion_scheduler<stdexec::set_value_t>(stdexec::get_env(hop)),
              scheduler);
    auto sender = std::move(hop) | stdexec::let_value([worker = *worker]() noexcept {
                      return as_stdexec_sender(worker_value(worker));
                  }) |
                  stdexec::then([](std::unique_ptr<int> value) noexcept { return *value + 2; });
    static_assert(stdexec::sender_to<decltype(sender), Receiver>);
    Observation result;
    auto operation = stdexec::connect(std::move(sender), Receiver{result});
    static_assert(stdexec::operation_state<decltype(operation)>);
    EXPECT_EQ(scope.stats().pending, 0u);
    EXPECT_EQ(scope.stats().succeeded, 0u);
    stdexec::start(operation);
    ASSERT_TRUE(scope.join());
    EXPECT_EQ(scope.stats().succeeded, 1u);
    EXPECT_EQ(result.calls, 1u);
    EXPECT_EQ(result.value, 42);
}

template <typename T, typename Sender>
Task<T> collect_sender(Sender sender) {
    co_return co_await await_sender<T>(std::move(sender));
}

TEST(Stdexec, ReceiverStopCrossesCoroutineAndJoinButLeavesSiblingRunning) {
    ExecutionRuntime runtime("local cancellation", 1);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    ExecutionScope scope(*worker);
    std::binary_semaphore entered{0}, release{0};
    std::vector<Task<void>> tasks;
    tasks.push_back(schedule<void>(scope, [&](std::stop_token stop) -> TaskResult<void> {
        std::stop_callback wake(stop, [&] { release.release(); });
        entered.release();
        if (!release.try_acquire_for(std::chrono::seconds(5)))
            return std::unexpected(StarException("stop not delivered"));
        return std::unexpected(TaskStopped{});
    }));
    unsigned skipped = 0;
    tasks.push_back(schedule<void>(scope, [&](std::stop_token) -> TaskResult<void> {
        ++skipped;
        return {};
    }));
    auto nested = collect_sender<void>(as_stdexec_sender(when_all(std::move(tasks))));
    stdexec::inplace_stop_source stop;
    Observation result;
    auto op =
        stdexec::connect(as_stdexec_sender(std::move(nested)), Receiver{result, stop.get_token()});
    stdexec::start(op);
    entered.acquire();
    TaskFuture sibling(schedule<int>(scope, [](std::stop_token) -> TaskResult<int> { return 42; }));
    stop.request_stop();
    ASSERT_TRUE(scope.join());
    EXPECT_EQ(skipped, 0u);
    EXPECT_EQ(result.calls, 1u);
    EXPECT_TRUE(result.stopped);
    EXPECT_EQ(scope.stats().stopped, 2u);
    ASSERT_TRUE(sibling.get());
    EXPECT_EQ(sibling.get()->get(), 42);
}

TEST(Stdexec, RunningFailureOutranksReceiverStop) {
    ExecutionRuntime runtime("failure after stop", 1);
    ExecutionScope scope(runtime.scheduler().value());
    stdexec::inplace_stop_source stop;
    auto task = schedule<int>(scope, [&](std::stop_token token) -> TaskResult<int> {
        stop.request_stop();
        EXPECT_TRUE(token.stop_requested());
        return std::unexpected(StarException("write failed"));
    });
    Observation result;
    auto op =
        stdexec::connect(as_stdexec_sender(std::move(task)), Receiver{result, stop.get_token()});
    stdexec::start(op);
    EXPECT_FALSE(scope.join());
    ASSERT_TRUE(result.error);
    EXPECT_EQ(result.error->what(), StarException("write failed").what());
    EXPECT_FALSE(result.stopped);
    EXPECT_EQ(result.calls, 1u);
}

TEST(Stdexec, AwaitPipelineTransfersMoveOnlyValuesAcrossCpuAndIo) {
    ExecutionRuntime runtime("sender pipeline", 1);
    auto cpu = runtime.scheduler();
    auto io = runtime.scheduler(ExecutionDomain::Io);
    ASSERT_TRUE(cpu && io);
    ExecutionScope compute(*cpu), write(*io);
    auto pipeline =
        as_stdexec_sender(schedule<std::unique_ptr<int>>(compute,
                                                         [&](std::stop_token)
                                                             -> TaskResult<std::unique_ptr<int>> {
                                                             return std::make_unique<int>(
                                                                 cpu->is_current() ? 40 : -1);
                                                         })) |
        stdexec::let_value([&](std::unique_ptr<int>& value) noexcept {
            return as_stdexec_sender(
                schedule<std::unique_ptr<int>>(write,
                                               [&,
                                                payload = std::move(value)](std::stop_token) mutable
                                                   -> TaskResult<std::unique_ptr<int>> {
                                                   if (!io->is_current())
                                                       return std::unexpected(
                                                           StarException("wrong domain"));
                                                   *payload += 2;
                                                   return std::move(payload);
                                               }));
        });
    auto task = collect_sender<std::unique_ptr<int>>(std::move(pipeline));
    EXPECT_EQ(compute.stats().pending, 0u);
    TaskFuture future(std::move(task));
    ASSERT_TRUE(compute.join());
    ASSERT_TRUE(write.join());
    auto value = future.get();
    ASSERT_TRUE(value);
    EXPECT_EQ(*value->get(), 42);
    EXPECT_EQ(write.stats().succeeded, 1u);
}

TEST(Stdexec, AwaitJoinedTasksDrainsBeforeErrorAndNeverStartsWriterOnStop) {
    for (bool fail : {false, true}) {
        std::array<TaskReceiver<void>, 3> pending;
        std::vector<Task<void>> tasks;
        for (auto& slot : pending)
            tasks.push_back(
                Task<void>::defer([&slot](TaskReceiver<void> next) { slot = std::move(next); }));
        unsigned writes = 0;
        auto pipeline =
            as_stdexec_sender(when_all(std::move(tasks))) | stdexec::let_value([&]() noexcept {
                ++writes;
                return stdexec::just();
            });
        unsigned calls = 0;
        collect_sender<void>(std::move(pipeline)).start([&](TaskResult<void> result) {
            ++calls;
            ASSERT_FALSE(result);
            if (fail) {
                ASSERT_TRUE(std::holds_alternative<StarException>(result.error()));
                EXPECT_EQ(std::get<StarException>(result.error()).what(),
                          StarException("first").what());
            } else {
                EXPECT_TRUE(std::holds_alternative<TaskStopped>(result.error()));
            }
        });
        ASSERT_TRUE(pending[2](std::unexpected(TaskStopped{})));
        if (fail) {
            ASSERT_TRUE(pending[1](std::unexpected(StarException("later"))));
            EXPECT_EQ(calls, 0u);
            ASSERT_TRUE(pending[0](std::unexpected(StarException("first"))));
        } else {
            ASSERT_TRUE(pending[1]({}));
            EXPECT_EQ(calls, 0u);
            ASSERT_TRUE(pending[0]({}));
        }
        EXPECT_EQ(calls, 1u);
        EXPECT_EQ(writes, 0u);
    }
}

TEST(Stdexec, InlineSenderCompletionReleasesOperationBeforeTaskReceiver) {
    auto lifetime = std::make_shared<int>(41);
    std::weak_ptr<int> observed = lifetime;
    auto pipeline = stdexec::just() |
                    stdexec::then([value = std::move(lifetime)]() noexcept { return *value + 1; });
    auto task = collect_sender<int>(std::move(pipeline));
    ASSERT_FALSE(observed.expired());
    unsigned calls = 0;
    std::move(task).start([&](TaskResult<int> value) {
        ++calls;
        EXPECT_TRUE(observed.expired());
        EXPECT_EQ(value.value_or(-1), 42);
    });
    EXPECT_EQ(calls, 1u);
}

TEST(Stdexec, ScopeFailureAndStoppedUseSeparateChannels) {
    ExecutionRuntime runtime("stdexec", 1);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    ExecutionScope scope(*worker);
    auto failure = as_stdexec_sender(schedule<int>(scope, [](std::stop_token) -> TaskResult<int> {
        return std::unexpected(StarException("worker failure"));
    }));
    auto cancellation =
        as_stdexec_sender(schedule<int>(scope, [](std::stop_token) -> TaskResult<int> {
            return std::unexpected(TaskStopped{});
        }));
    Observation failed, stopped;
    auto first = stdexec::connect(std::move(failure), Receiver{failed});
    auto second = stdexec::connect(std::move(cancellation), Receiver{stopped});
    stdexec::start(first);
    stdexec::start(second);
    auto joined = scope.join();
    ASSERT_FALSE(joined);
    EXPECT_EQ(failed.calls, 1u);
    ASSERT_TRUE(failed.error);
    EXPECT_EQ(failed.error->what(), StarException("worker failure").what());
    EXPECT_EQ(joined.error().what(), failed.error->what());
    EXPECT_EQ(stopped.calls, 1u);
    EXPECT_TRUE(stopped.stopped);
    EXPECT_EQ(scope.stats().stopped, 1u);
}

TEST(Stdexec, ReceiverStopSkipsColdTaskButPreservesCommittedVoidValue) {
    ExecutionRuntime runtime("stdexec", 1);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    ExecutionScope scope(*worker);
    stdexec::inplace_stop_source early, late;
    early.request_stop();
    unsigned invoked = 0;
    auto make = [&] {
        auto task = schedule<void>(scope, [&](std::stop_token) -> TaskResult<void> {
            ++invoked;
            late.request_stop();
            return {};
        });
        return as_stdexec_sender(std::move(task)) | stdexec::then([]() noexcept { return 17; });
    };
    Observation skipped, committed;
    auto first = stdexec::connect(make(), Receiver{skipped, early.get_token()});
    auto second = stdexec::connect(make(), Receiver{committed, late.get_token()});
    stdexec::start(first);
    stdexec::start(second);
    ASSERT_TRUE(scope.join());
    EXPECT_EQ(invoked, 1u);
    EXPECT_EQ(skipped.calls, 1u);
    EXPECT_TRUE(skipped.stopped);
    EXPECT_EQ(committed.calls, 1u);
    EXPECT_EQ(committed.value, 17);
}

TEST(Stdexec, QueuedStopIsLocalAndExpiredSchedulerRejectsInline) {
    ExecutionRuntime runtime("stdexec", 1);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    ExecutionScope scope(*worker);
    auto expired = [&] {
        auto child = scope.child();
        return StdexecScheduler(child);
    }();
    StdexecScheduler scheduler(scope);
    EXPECT_NE(expired, scheduler);
    auto hop = [](StdexecScheduler target) {
        return stdexec::schedule(target) | stdexec::then([]() noexcept { return 1; });
    };
    Observation rejected, cancelled, sibling;
    auto stale = stdexec::connect(hop(expired), Receiver{rejected});
    stdexec::start(stale);
    EXPECT_EQ(rejected.calls, 1u);
    EXPECT_TRUE(rejected.stopped);

    std::latch busy(1), release(1);
    scope.submit([&](std::stop_token) {
        busy.count_down();
        release.wait();
        return ExecutionStatus::Succeeded;
    });
    busy.wait();
    stdexec::inplace_stop_source stop;
    auto queued = stdexec::connect(hop(scheduler), Receiver{cancelled, stop.get_token()});
    auto other = stdexec::connect(hop(scheduler), Receiver{sibling});
    stdexec::start(queued);
    stdexec::start(other);
    stop.request_stop();
    release.count_down();
    ASSERT_TRUE(scope.join());
    EXPECT_EQ(cancelled.calls, 1u);
    EXPECT_TRUE(cancelled.stopped);
    EXPECT_EQ(sibling.calls, 1u);
    EXPECT_EQ(sibling.value, 1);
    EXPECT_EQ(scope.stats().stopped, 1u);
}

TEST(Stdexec, BatchSenderIsColdAndStopBeforeStartSkipsInvocation) {
    ExecutionRuntime runtime("stdexec batch stop", 1);
    SimulationBatches batches(runtime);
    stdexec::inplace_stop_source stop;
    stop.request_stop();
    unsigned calls = 0;
    auto sender = as_stdexec_sender(batches, 30, 10,
                                    [&](auto, auto, auto) -> std::expected<void, StarException> {
                                        ++calls;
                                        return {};
                                    });
    static_assert(stdexec::sender_in<decltype(sender)>);
    Observation result;
    auto operation = stdexec::connect(std::move(sender), Receiver{result, stop.get_token()});
    static_assert(stdexec::operation_state<decltype(operation)>);
    EXPECT_EQ(calls, 0u);
    stdexec::start(operation);
    EXPECT_EQ(calls, 0u);
    EXPECT_EQ(result.calls, 1u);
    EXPECT_TRUE(result.stopped);
    EXPECT_FALSE(result.error);
    ASSERT_TRUE(runtime.finish());
}

TEST(Stdexec, BatchSenderRunsPartitionsAndLateStopPreservesCommittedValue) {
    ExecutionRuntime runtime("stdexec batch", 2);
    SimulationBatches batches(runtime);
    std::array<unsigned, 4> calls{};
    std::array<std::size_t, 4> widths{};
    auto sender = as_stdexec_sender(batches, 40, 10,
                                    [&](auto first, auto last,
                                        auto slot) -> std::expected<void, StarException> {
                                        ++calls[slot];
                                        widths[slot] = last - first;
                                        return {};
                                    }) |
                  stdexec::then([]() noexcept { return 7; });
    static_assert(stdexec::sender_to<decltype(sender), Receiver>);
    Observation result;
    auto operation = stdexec::connect(std::move(sender), Receiver{result});
    EXPECT_TRUE(std::ranges::all_of(calls, [](auto count) { return count == 0; }));
    stdexec::start(operation);
    EXPECT_EQ(result.calls, 1u);
    EXPECT_EQ(result.value, 7);
    EXPECT_FALSE(result.error);
    EXPECT_FALSE(result.stopped);
    for (auto slot = 0u; slot < calls.size(); ++slot) {
        EXPECT_EQ(calls[slot], 1u) << slot;
        EXPECT_EQ(widths[slot], 10u) << slot;
    }
    ASSERT_TRUE(runtime.finish());

    SimulationBatches serial;
    stdexec::inplace_stop_source stop;
    unsigned invoked = 0;
    auto committed = as_stdexec_sender(serial, 10, 10,
                                       [&](auto, auto, auto) -> std::expected<void, StarException> {
                                           ++invoked;
                                           stop.request_stop();
                                           return {};
                                       });
    Observation value;
    auto kept = stdexec::connect(std::move(committed), Receiver{value, stop.get_token()});
    stdexec::start(kept);
    EXPECT_EQ(invoked, 1u);
    EXPECT_EQ(value.calls, 1u);
    EXPECT_FALSE(value.stopped);
    EXPECT_FALSE(value.error);
}

TEST(Stdexec, BatchSenderStopsUnstartedPartitionsAndErrorsOutrankStop) {
    ExecutionRuntime runtime("stdexec batch cancel", 1);
    SimulationBatches batches(runtime);
    stdexec::inplace_stop_source stop;
    std::binary_semaphore workerStarted{0}, releaseWorker{0};
    std::array<unsigned, 3> calls{};
    auto sender =
        as_stdexec_sender(batches, 30, 10,
                          [&](auto, auto, auto slot) -> std::expected<void, StarException> {
                              ++calls[slot];
                              if (slot == 1) {
                                  workerStarted.release();
                                  releaseWorker.acquire();
                              } else if (slot == 0) {
                                  workerStarted.acquire();
                                  stop.request_stop();
                                  releaseWorker.release();
                              }
                              return {};
                          });
    Observation result;
    auto operation = stdexec::connect(std::move(sender), Receiver{result, stop.get_token()});
    stdexec::start(operation);
    EXPECT_EQ(result.calls, 1u);
    EXPECT_TRUE(result.stopped);
    EXPECT_FALSE(result.error);
    EXPECT_EQ(calls[0], 1u);
    EXPECT_EQ(calls[1], 1u);
    EXPECT_EQ(calls[2], 0u);
    ASSERT_TRUE(runtime.finish());

    ExecutionRuntime failingRuntime("stdexec batch error", 2);
    SimulationBatches failingBatches(failingRuntime);
    stdexec::inplace_stop_source failingStop;
    auto failing =
        as_stdexec_sender(failingBatches, 30, 10,
                          [&](auto, auto, auto slot) -> std::expected<void, StarException> {
                              if (slot == 0) {
                                  failingStop.request_stop();
                                  return std::unexpected(StarException("batch failure"));
                              }
                              return {};
                          });
    Observation failed;
    auto failedOperation =
        stdexec::connect(std::move(failing), Receiver{failed, failingStop.get_token()});
    stdexec::start(failedOperation);
    EXPECT_EQ(failed.calls, 1u);
    ASSERT_TRUE(failed.error);
    EXPECT_EQ(failed.error->what(), StarException("batch failure").what());
    EXPECT_FALSE(failed.stopped);
    ASSERT_TRUE(failingRuntime.finish());
}
}  // namespace
