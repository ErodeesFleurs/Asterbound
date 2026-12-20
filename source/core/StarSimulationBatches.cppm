module;
import std;
import star.execution;
import star.format;
import star.performance;
import star.worker_pool;

namespace Star {

// Borrow the CPU domain for one fork/join at a time. A slot owns its output;
// only the caller may publish it, in slot order, after run returns success.
class SimulationBatches {
public:
    static constexpr std::size_t MAX_PARTITIONS = 8;
    SimulationBatches() = default;
    explicit SimulationBatches(ExecutionRuntime& runtime) : runtime_(runtime) {}

    // World threads already contribute a lane. Bound their fan-out so one
    // large world cannot take the entire shared CPU pool. Logical partitions
    // stay unchanged; the caller assists or runs serially under contention.
    [[nodiscard]] SimulationBatches shared_world() const {
        auto view = *this;
        view.sharedWorld_ = true;
        return view;
    }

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
        if (slots == 1) {
            Performance::Span local(Performance::Metric::BatchCompute);
            return compute(std::size_t{0}, count, std::size_t{0});
        }

        auto const width = count / slots;
        auto const extra = count % slots;
        using Clock = Performance::Clock;
        using M = Performance::Metric;
        std::array<Clock::duration, MAX_PARTITIONS> busy;
        auto invoke = [&](std::size_t slot) -> std::expected<void, StarException> {
            auto first = slot * width + std::min(slot, extra);
            auto end = first + width + (slot < extra);
            if (!Performance::enabled)
                return compute(first, end, slot);
            auto start = Clock::now();
            auto result = compute(first, end, slot);
            auto finish = Clock::now();
            busy[slot] = finish - start;
            Performance::duration(M::BatchCompute, start, finish, slot);
            return result;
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
        alignas(64) std::atomic<std::size_t> extraSlot{0};
        Clock::time_point published{};
        auto assist = [&](std::size_t helpers) {
            if (helpers + 1 == slots)
                return;
            while (extraSlot.load(std::memory_order_relaxed) < slots - helpers - 1) {
                auto slot = helpers + 1 + extraSlot.fetch_add(1, std::memory_order_relaxed);
                if (slot >= slots)
                    break;
                if (auto done = invoke(slot); !done)
                    errors[slot] = std::move(done.error());
            }
        };
        auto lane = [&](std::size_t index, std::size_t helpers,
                        std::optional<StarException> error) {
            if (Performance::enabled)
                Performance::duration(M::BatchQueue, published, Clock::now(), index + 1);
            if (error) {
                errors[index + 1] = std::move(error);
            } else {
                if (auto done = invoke(index + 1); !done)
                    errors[index + 1] = std::move(done.error());
                assist(helpers);
            }
            joined.count_down();
        };
        auto start = Performance::enabled ? Clock::now() : Clock::time_point{};
        auto helpers = pool->get().admit_batch_(slots - 1, lane, sharedWorld_, published);
        if (Performance::enabled) {
            Performance::duration(M::BatchSubmit, start, Clock::now());
            Performance::counter(M::BatchHelpers, helpers);
        }
        if (!helpers)
            return serial();
        auto result = invoke(0);
        assist(helpers);
        auto wait = Performance::enabled ? Clock::now() : Clock::time_point{};
        joined.arrive_and_wait(static_cast<std::ptrdiff_t>(slots - helpers));
        if (Performance::enabled) {
            auto end = Clock::now();
            Performance::duration(M::BatchBarrier, wait, end);
            if (result && end > start &&
                std::ranges::none_of(errors, [](auto const& e) { return e.has_value(); })) {
                auto work = std::accumulate(busy.begin(), busy.begin() + slots, Clock::duration{});
                Performance::counter(M::BatchAssisted, slots - helpers - 1);
                Performance::counter(M::BatchUtilization,
                                     work.count() * 1000 / ((end - start).count() * (helpers + 1)));
            }
        }
        if (!result)
            return result;
        for (std::size_t slot = 1; slot < slots; ++slot)
            if (errors[slot])
                return std::unexpected(std::move(*errors[slot]));
        return {};
    }
private:
    std::optional<std::reference_wrapper<ExecutionRuntime>> runtime_;
    bool sharedWorld_ = false;
};

}  // namespace Star

export module star.simulation_batches;
export namespace Star {
using ::Star::SimulationBatches;
}
