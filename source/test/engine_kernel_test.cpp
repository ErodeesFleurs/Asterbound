import std;
import star.engine_kernel;
import star.logging;
import star.worker_pool;

#include <gtest/gtest.h>

namespace Star {

TEST(EngineKernel, OwnsWorkerLifecycleBoundaryWithoutOwningServices) {
    Logger logger;
    WorkerPool workers("EngineKernelTest");
    EngineKernel kernel(logger, workers);

    EXPECT_FALSE(kernel.workers_started());
    ASSERT_TRUE(kernel.start_workers(1));
    EXPECT_TRUE(kernel.workers_started());
    EXPECT_EQ(&kernel.logger(), &logger);
    EXPECT_EQ(&kernel.workers(), &workers);

    ASSERT_TRUE(kernel.finish_workers());
    EXPECT_FALSE(kernel.workers_started());
    ASSERT_TRUE(kernel.finish_workers());
}

}  // namespace Star
