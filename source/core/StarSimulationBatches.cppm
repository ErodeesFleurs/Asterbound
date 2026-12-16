module;
import std;
import star.execution;
import star.format;
import star.worker_pool;

namespace Star {

// Borrow the CPU domain for one fork/join at a time. A slot owns its output;
// only the caller may publish it, in slot order, after run returns success.
class SimulationBatches {
public:
    static constexpr std::size_t MAX_PARTITIONS = 8;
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
        if (pool->get().is_worker_thread())
            return serial();

        // The queue borrows one stack frame. No per-partition promise, shared
        // ownership or completion mutex. A lane may service several logical slots.
        std::array<std::optional<StarException>, MAX_PARTITIONS> errors;
        std::latch joined(static_cast<std::ptrdiff_t>(slots));
        std::atomic<std::size_t> extraSlot{0};
        auto assist = [&](std::size_t helpers) {
            if (helpers + 1 == slots)
                return;
            for (;;) {
                auto slot = helpers + 1 + extraSlot.fetch_add(1, std::memory_order_relaxed);
                if (slot >= slots)
                    break;
                if (auto done = invoke(slot); !done)
                    errors[slot] = std::move(done.error());
            }
        };
        auto lane = [&](std::size_t index, std::size_t helpers, std::optional<StarException> error) {
            if (error) {
                errors[index + 1] = std::move(error);
            } else {
                if (auto done = invoke(index + 1); !done)
                    errors[index + 1] = std::move(done.error());
                assist(helpers);
            }
            joined.count_down();
        };
        auto helpers = pool->get().admit_batch_(slots - 1, lane);
        if (!helpers)
            return serial();
        auto result = invoke(0);
        assist(helpers);
        joined.arrive_and_wait(static_cast<std::ptrdiff_t>(slots - helpers));
        if (!result)
            return result;
        for (std::size_t slot = 1; slot < slots; ++slot)
            if (errors[slot])
                return std::unexpected(std::move(*errors[slot]));
        return {};
    }
private:
    std::optional<std::reference_wrapper<ExecutionRuntime>> runtime_;
};

}  // namespace Star

export module star.simulation_batches;
export namespace Star {
using ::Star::SimulationBatches;
}
