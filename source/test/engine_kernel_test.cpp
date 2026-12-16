import std;
import star.engine_kernel;
import star.execution;
import star.format;
import star.logging;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

TEST(EngineKernel, NestedSchedulingAndShutdownReentry) {
    Logger logger;
    ExecutionRuntime runtime("kernel", 1);
    EngineKernel kernel(logger, runtime);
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
    ASSERT_TRUE(runtime.finish());
    EXPECT_FALSE(kernel.execution().scheduler());
    EXPECT_TRUE(runtime.finish());
}
