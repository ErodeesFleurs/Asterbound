import std;
import star.execution;
#include "gtest/gtest.h"

using namespace Star;

namespace {
// Hold the single lane until the exact arrival order is established. Neither
// sleep intervals nor thread completion order decide the expected schedule.
TEST(WorldBudget, WeightedFifoAndQueuedCancellation) {
    WorldBudget budget(1);
    std::vector<int> order;
    std::vector<std::jthread> owners;
    auto waitDemand = [&](std::size_t count) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (budget.demand() != count) {
            if (std::chrono::steady_clock::now() >= deadline)
                return false;
            std::this_thread::yield();
        }
        return true;
    };
    {
        WorldBudget::Turn held(budget, true, {});
        for (int i = 0; i < 10; ++i) {
            owners.emplace_back([&, i](std::stop_token stop) {
                WorldBudget::Turn turn(budget, i >= 3, stop);
                if (turn)
                    order.push_back(i);
            });
            ASSERT_TRUE(waitDemand(i + 2));
        }
        owners[0].request_stop();
        owners[4].request_stop();
        ASSERT_TRUE(waitDemand(9));
    }
    for (auto& owner : owners)
        owner.join();
    EXPECT_EQ(order, (std::vector<int>{3, 5, 6, 1, 7, 8, 9, 2}));
    EXPECT_EQ(budget.demand(), 0u);
}

TEST(WorldBudget, MixedWorldsBoundOccupancyAndDrainAllTurns) {
    ExecutionRuntime runtime("worlds", 3);
    auto& budget = runtime.world_budget();
    std::atomic<unsigned> running = 0, peak = 0;
    std::array<unsigned, 16> completed{};
    std::barrier start(16);
    std::vector<std::jthread> owners;
    for (std::size_t i = 0; i < completed.size(); ++i) {
        owners.emplace_back([&, i] {
            start.arrive_and_wait();
            for (unsigned tick = 0; tick < 64; ++tick) {
                WorldBudget::Turn turn(budget, i % 4 != 0, {});
                auto concurrent = ++running;
                auto previous = peak.load();
                while (previous < concurrent && !peak.compare_exchange_weak(previous, concurrent)) {
                }
                std::this_thread::yield();
                ++completed[i];
                --running;
            }
        });
    }
    for (auto& owner : owners)
        owner.join();
    EXPECT_LE(peak.load(), 3u);
    for (auto count : completed)
        EXPECT_EQ(count, 64u);
    EXPECT_EQ(budget.demand(), 0u);
}
}  // namespace
