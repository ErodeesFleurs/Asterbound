import std;
import star.engine_kernel;
import star.execution;
import star.format;
import star.logging;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

TEST(EngineKernel, NestedSchedulingAndShutdownReentry) {
    EngineKernel kernel("kernel", 1);
    auto scheduler = kernel.execution().scheduler();
    ASSERT_TRUE(scheduler);
    ExecutionScope scope(*scheduler);
    std::latch queued(1);
    int value = 0;
    scope.submit([&](std::stop_token) {
        EXPECT_FALSE(kernel.execution().finish());
        EXPECT_FALSE(scope.join());
        auto nested = kernel.execution().scheduler();
        EXPECT_TRUE(nested && nested->is_current());
        scope.submit([&](std::stop_token) {
            value = 42;
            return ExecutionStatus::Succeeded;
        });
        queued.count_down();
        return ExecutionStatus::Succeeded;
    });
    queued.wait();
    ASSERT_TRUE(scope.join());
    EXPECT_EQ(value, 42);
    EXPECT_EQ(scope.stats().succeeded, 2u);
    ASSERT_TRUE(kernel.execution().finish());
    EXPECT_FALSE(kernel.execution().scheduler());
    EXPECT_TRUE(kernel.execution().finish());
}

TEST(EngineKernel, DrainingOneHostDoesNotStopAnother) {
    EngineKernel first("first", 1), second("second", 1);
    auto disk = first.execution().scheduler(ExecutionDomain::Io);
    auto other = second.execution().scheduler(ExecutionDomain::Io);
    ASSERT_TRUE(disk && other);
    ExecutionScope writes(*disk);
    bool committed = false;
    writes.submit([&](std::stop_token) {
        committed = true;
        return ExecutionStatus::Succeeded;
    });
    ASSERT_TRUE(first.execution().finish());
    EXPECT_TRUE(committed);
    EXPECT_FALSE(first.execution().scheduler(ExecutionDomain::Io));
    EXPECT_FALSE(first.execution().workers());
    EXPECT_FALSE(first.execution().scheduler(ExecutionDomain::Background));

    ExecutionScope remaining(*other);
    int value = 0;
    remaining.submit([&](std::stop_token) {
        value = 42;
        return ExecutionStatus::Succeeded;
    });
    ASSERT_TRUE(remaining.join());
    EXPECT_EQ(value, 42);
}
