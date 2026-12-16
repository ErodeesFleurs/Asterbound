module;
import std;
import star.execution;
import star.format;
import star.worker_pool;

namespace Star {

// Borrow the CPU domain for one fork/join at a time. A slot owns its output;
// only the caller may publish it, in slot order, after run returns success.
class SimulationBatches {
    static constexpr std::size_t MAX_PARTITIONS = 8;
public:
    SimulationBatches() = default;
    explicit SimulationBatches(ExecutionRuntime& runtime) : runtime_(runtime) {}

    // Partition boundaries are independent of scheduling and hardware concurrency.
    static constexpr std::size_t partition_count(std::size_t count, std::size_t grain) {
        if (!count)
            return 0;
        return std::clamp<std::size_t>(count / std::max<std::size_t>(grain, 1), 1, MAX_PARTITIONS);
    }

    [[nodiscard]] bool parallel(std::size_t count, std::size_t grain) const {
        return runtime_ && partition_count(count, grain) > 1;
    }

    template <typename Compute>
    [[nodiscard]] std::expected<void, StarException> run(std::size_t count, std::size_t grain,
                                                         Compute&& compute) const {
        auto const slots = partition_count(count, grain);
        if (!slots)
            return {};
        if (slots == 1)
            return compute(std::size_t{0}, count, std::size_t{0});

        auto const width = count / slots;
        auto const extra = count % slots;
        auto invoke = [&](std::size_t slot) {
            auto first = slot * width + std::min(slot, extra);
            return compute(first, first + width + (slot < extra), slot);
        };
        auto serial = [&]() -> std::expected<void, StarException> {
            for (std::size_t slot = 0; slot < slots; ++slot)
                if (auto result = invoke(slot); !result)
                    return result;
            return {};
        };
        if (!runtime_)
            return serial();
        auto pool = runtime_->get().workers();
        if (!pool)
            return std::unexpected(std::move(pool.error()));
        // Even a one-worker pool must be able to invoke nested batches.
        if (!pool->get().can_parallelize())
            return serial();

        std::array<std::optional<WorkerPoolHandle>, MAX_PARTITIONS - 1> pending;
        for (std::size_t slot = 1; slot < slots; ++slot)
            pending[slot - 1].emplace(
                pool->get().add_work([&invoke, slot] { return invoke(slot); }));
        auto result = invoke(0);
        // Cancellation, rejection and an owner error all still owe a join on
        // every borrowed range. Completion order must not select the error.
        for (std::size_t slot = 1; slot < slots; ++slot) {
            auto done = pending[slot - 1]->finish();
            if (result && !done)
                result = std::move(done);
        }
        return result;
    }
private:
    std::optional<std::reference_wrapper<ExecutionRuntime>> runtime_;
};

}  // namespace Star

export module star.simulation_batches;
export namespace Star {
using ::Star::SimulationBatches;
}
