import std;
import star.execution;
import star.format;
import star.owner_scheduler;
import star.string;
import star.task;
import star.unique_function;

#include "gtest/gtest.h"

using namespace Star;

namespace {
Task<int> chain(Task<int> input, std::shared_ptr<int> increment) {
    auto value = co_await std::move(input);
    if (!value)
        co_return std::unexpected(std::move(value.error()));
    co_return *value + *increment;
}

TEST(Task, ColdFramesAndExpiredScopesReleaseWithoutRunning) {
    int calls = 0;
    std::weak_ptr<int> frame;
    auto cold = [&] {
        ExecutionRuntime runtime("expired", 1);
        auto worker = runtime.scheduler();
        ExecutionScope scope(worker.value());
        auto add = std::make_shared<int>(3);
        frame = add;
        auto make = [&] {
            return chain(schedule<int>(scope,
                                       [&](std::stop_token) -> TaskResult<int> { return ++calls; }),
                         add);
        };
        { auto discarded = make(); }
        EXPECT_EQ(add.use_count(), 1);
        return make();
    }();
    EXPECT_FALSE(frame.expired());
    bool stopped = false;
    std::move(cold).start([&](TaskResult<int> result) {
        stopped = !result && std::holds_alternative<TaskStopped>(result.error());
        EXPECT_TRUE(frame.expired());
    });
    EXPECT_TRUE(stopped);
    EXPECT_EQ(calls, 0);
}

Task<unsigned> inline_loop() {
    unsigned total = 0;
    for (unsigned i = 0; i < 20000; ++i) {
        auto value = co_await Task<unsigned>::defer(
            [](TaskReceiver<unsigned> receiver) { (void)receiver(2u); });
        if (!value)
            co_return std::unexpected(std::move(value.error()));
        total += *value;
    }
    co_return total;
}

TEST(Task, InlineCompletionDoesNotGrowTheCoroutineStack) {
    TaskFuture result(inline_loop());
    ASSERT_TRUE(result.done());
    ASSERT_TRUE(result.get());
    EXPECT_EQ(result.get()->get(), 40000u);
}

TEST(Task, SuspendedFramesOutliveCreatorAndCanCompleteReentrantly) {
    std::array<TaskReceiver<int>, 2> pending;
    std::array<std::weak_ptr<int>, 2> increments;
    std::array<int, 2> outputs{};
    auto launch = [&](this auto& self, unsigned index) -> void {
        auto increment = std::make_shared<int>(index + 1);
        increments[index] = increment;
        auto input = Task<int>::defer(
            [&, index](TaskReceiver<int> next) { pending[index] = std::move(next); });
        chain(std::move(input), std::move(increment)).start([&, index](TaskResult<int> result) {
            EXPECT_TRUE(increments[index].expired());
            outputs[index] = result.value_or(-1);
            if (index == 0)
                self(1);
        });
    };
    std::jthread creator([&] { launch(0); });
    creator.join();
    ASSERT_TRUE(pending[0]);
    EXPECT_FALSE(increments[0].expired());
    ASSERT_TRUE(pending[0](10));
    EXPECT_EQ(outputs[0], 11);
    ASSERT_TRUE(pending[1]);
    EXPECT_FALSE(increments[1].expired());
    ASSERT_TRUE(pending[1](20));
    EXPECT_EQ(outputs[1], 22);
}

TEST(Task, BatchPreservesEarliestErrorWhenCompletionOrderIsReversed) {
    std::array<TaskReceiver<int>, 4> pending;
    std::vector<Task<int>> tasks;
    for (auto& slot : pending)
        tasks.push_back(
            Task<int>::defer([&slot](TaskReceiver<int> next) { slot = std::move(next); }));
    TaskFuture batch(when_all(std::move(tasks)));
    ASSERT_TRUE(pending[3](std::unexpected(StarException("later"))));
    ASSERT_TRUE(pending[2](std::unexpected(StarException("first"))));
    ASSERT_TRUE(pending[1](std::unexpected(TaskStopped{})));
    EXPECT_FALSE(batch.done());
    ASSERT_TRUE(pending[0](42));
    auto result = batch.get();
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().what(), StarException("first").what());
}

TEST(Task, ParallelMoveOnlyResultsAreOrderedAndRemainObservable) {
    ExecutionRuntime runtime("parallel", 2);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    ExecutionScope scope(*worker);
    using Payload = std::unique_ptr<unsigned>;
    std::vector<Task<Payload>> tasks;
    std::latch entered(1), release(1);
    tasks.emplace_back(schedule<Payload>(scope, [&](std::stop_token) -> TaskResult<Payload> {
        entered.count_down();
        release.wait();
        return std::make_unique<unsigned>(1);
    }));
    tasks.emplace_back(schedule<Payload>(scope,
                                         [&, value = std::make_unique<unsigned>(2)](
                                             std::stop_token) mutable -> TaskResult<Payload> {
                                             entered.wait();
                                             release.count_down();
                                             return std::move(value);
                                         }));
    TaskFuture batch(when_all(std::move(tasks)));
    auto observer = batch;
    ASSERT_TRUE(scope.join());
    ASSERT_TRUE(batch.poll() == true);
    auto values = observer.get();
    ASSERT_TRUE(values);
    ASSERT_EQ(values->get().size(), 2u);
    EXPECT_EQ(*values->get()[0], 1u);
    EXPECT_EQ(*values->get()[1], 2u);
    EXPECT_EQ(batch.get()->get()[0], values->get()[0]);
}

TEST(Task, ErrorOutranksStopAndWaitsForEverySibling) {
    ExecutionRuntime runtime("siblings", 2);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    ExecutionScope scope(*worker);
    auto child = scope.child();
    std::latch ready(1), release(1);
    std::vector<Task<void>> tasks;
    tasks.push_back(schedule<void>(child, [&](std::stop_token stop) -> TaskResult<void> {
        ready.count_down();
        release.wait();
        EXPECT_TRUE(stop.stop_requested());
        return std::unexpected(TaskStopped{});
    }));
    tasks.push_back(
        schedule<void>(scope, [](std::stop_token) -> std::expected<void, StarException> {
            return std::unexpected(StarException("failed sibling"));
        }));
    TaskFuture batch(when_all(std::move(tasks)));
    ready.wait();
    EXPECT_EQ(batch.poll(), false);
    child.request_stop();
    release.count_down();
    EXPECT_FALSE(scope.join());
    auto result = batch.get();
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().what(), StarException("failed sibling").what());
    EXPECT_EQ(scope.stats().stopped, 1u);
    EXPECT_EQ(scope.stats().failed, 1u);
    TaskFuture empty(when_all(std::vector<Task<void>>{}));
    EXPECT_TRUE(empty.get());
}

TEST(Task, CpuIoAndBackgroundHaveIndependentProgressAndShutdown) {
    ExecutionRuntime runtime("isolation", 1);
    auto cpu = runtime.scheduler();
    auto io = runtime.scheduler(ExecutionDomain::Io);
    auto background = runtime.scheduler(ExecutionDomain::Background);
    ASSERT_TRUE(cpu && io && background);
    ExecutionScope compute(*cpu), blocking(*io), maintenance(*background);
    std::latch blocked(2), release(1);
    auto hold = [&](std::stop_token) -> TaskResult<void> {
        EXPECT_FALSE(cpu->is_current());
        EXPECT_FALSE(runtime.finish());
        blocked.count_down();
        release.wait();
        return {};
    };
    TaskFuture disk(schedule<void>(blocking, hold));
    TaskFuture low(schedule<void>(maintenance, hold));
    blocked.wait();
    TaskFuture foreground(schedule<int>(compute, [&](std::stop_token) -> TaskResult<int> {
        release.count_down();
        return cpu->is_current() ? 42 : -1;
    }));
    ASSERT_TRUE(foreground.get());
    EXPECT_EQ(foreground.get()->get(), 42);
    ASSERT_TRUE(runtime.finish());
    EXPECT_TRUE(disk.get());
    EXPECT_TRUE(low.get());
    EXPECT_FALSE(runtime.scheduler(ExecutionDomain::Io));
    EXPECT_FALSE(runtime.scheduler(ExecutionDomain::Background));
}

TEST(Task, FailureResumesOnOwnerAndNestedWorkWaitsForNextFrame) {
    ExecutionRuntime runtime("frame", 1);
    auto worker = runtime.scheduler();
    ASSERT_TRUE(worker);
    ExecutionScope scope(*worker);
    OwnerQueue main(OwnerDomain::Main);
    auto scheduler = main.scheduler();
    auto task = schedule<int>(scope, [&](std::stop_token) -> TaskResult<int> {
        EXPECT_FALSE(scheduler.is_current());
        EXPECT_FALSE(main.drain());
        return std::unexpected(StarException("decode"));
    });
    std::vector<int> events;
    continues_on(std::move(task), scheduler).start([&](TaskResult<int> result) {
        EXPECT_TRUE(scheduler.is_current());
        ASSERT_FALSE(result);
        ASSERT_TRUE(std::holds_alternative<StarException>(result.error()));
        EXPECT_EQ(std::get<StarException>(result.error()).what(), StarException("decode").what());
        events.push_back(1);
        scheduler.resume().start([&](TaskResult<void> next) {
            EXPECT_TRUE(next);
            events.push_back(2);
        });
        EXPECT_FALSE(main.drain());
    });
    EXPECT_FALSE(scope.join());
    EXPECT_TRUE(events.empty());
    ASSERT_TRUE(main.drain());
    EXPECT_EQ(events, std::vector{1});
    ASSERT_TRUE(main.drain());
    EXPECT_EQ(events, (std::vector{1, 2}));
}

TEST(Task, OwnerCancellationDoesNotEraseAnEarlierFailure) {
    OwnerQueue owner(OwnerDomain::Main);
    std::stop_source cancel;
    auto task = Task<int>::defer([](TaskReceiver<int> done) {
        (void)done(std::unexpected(StarException("decode failed")));
    });
    unsigned calls = 0;
    continues_on(std::move(task), owner.scheduler())
        .start(
            [&](TaskResult<int> result) {
                ++calls;
                ASSERT_FALSE(result);
                ASSERT_TRUE(std::holds_alternative<StarException>(result.error()));
                EXPECT_EQ(std::get<StarException>(result.error()).what(),
                          StarException("decode failed").what());
            },
            cancel.get_token());
    bool stopped = false;
    owner.scheduler().resume().start(
        [&](TaskResult<void> result) {
            stopped = !result && std::holds_alternative<TaskStopped>(result.error());
        },
        cancel.get_token());
    cancel.request_stop();
    EXPECT_EQ(calls, 0u);
    ASSERT_TRUE(owner.drain());
    EXPECT_TRUE(stopped);
    EXPECT_EQ(calls, 1u);
}

TEST(Task, CancellationAndClosedOwnerNeverExecuteQueuedWork) {
    unsigned stopped = 0;
    auto receive = [&](TaskResult<void> result) {
        if (!result && std::holds_alternative<TaskStopped>(result.error()))
            ++stopped;
    };
    auto stale = [&] {
        OwnerQueue render(OwnerDomain::Render);
        auto target = render.scheduler();
        std::stop_source cancel;
        target.resume(cancel.get_token()).start(receive);
        cancel.request_stop();
        EXPECT_TRUE(render.drain());
        EXPECT_EQ(stopped, 1u);
        target.resume().start(receive);
        return target;
    }();
    EXPECT_EQ(stopped, 2u);
    stale.resume().start(receive);
    EXPECT_EQ(stopped, 3u);
}
}  // namespace
