module;
import std;
import star.execution;
import star.format;
import star.performance;
import star.worker_pool;
#if defined(STAR_ENABLE_STDEXEC)
import stdexec;
#endif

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
#if defined(STAR_ENABLE_STDEXEC)
        return dispatch_(count, grain, compute, stdexec::never_stop_token{});
#else
        return partitions_(count, grain, compute);
#endif
    }

    // Irregular kernels publish by input index, NOT slot. Workers can revisit
    // their scratch slot. Claims shrink towards the tail, never below grain
    // except for a final remainder. No extra pool jobs or per-row bookkeeping.
    template <typename Compute>
    [[nodiscard]] std::expected<void, StarException>
    run_balanced(std::size_t count, std::size_t grain, Compute&& compute) const {
        grain = std::max<std::size_t>(1, grain);
        if (!runtime_ || count / grain <= MAX_PARTITIONS)
            return run(count, grain, compute);

        std::atomic<std::size_t> cursor{0};
        std::mutex failure;
        std::size_t earliest = count;
        std::optional<StarException> error;
        auto drain = [&](std::size_t, std::size_t,
                         std::size_t slot) -> std::expected<void, StarException> {
            auto first = cursor.load(std::memory_order_relaxed);
            while (first < count) {
                auto remaining = count - first;
                auto width = std::max(grain, remaining / (2 * MAX_PARTITIONS));
                auto last = first + std::min(width, remaining);
                if (!cursor.compare_exchange_weak(first, last, std::memory_order_relaxed))
                    continue;
                if (auto result = compute(first, last, slot); !result) {
                    // All earlier claims are already in flight. Drain them and
                    // prefer the earliest input, regardless of the winning lane.
                    cursor.store(count, std::memory_order_relaxed);
                    std::lock_guard lock(failure);
                    if (first < earliest) {
                        earliest = first;
                        error = std::move(result.error());
                    }
                    break;
                }
                first = cursor.load(std::memory_order_relaxed);
            }
            return {};
        };
        if (auto ran = run(count, grain, drain); !ran)
            return ran;
        if (error)
            return std::unexpected(std::move(*error));
        return {};
    }

    template <typename Compute>
    [[nodiscard]] std::expected<void, StarException> run(std::size_t count, std::size_t grain,
                                                         Compute&& compute,
                                                         std::stop_token const& stop) const {
        if (!stop.stop_possible())
            return run(count, grain, compute);
#if defined(STAR_ENABLE_STDEXEC)
        return dispatch_(count, grain, compute, stop);
#else
        return joined_(execute_(count, grain, compute, stop));
#endif
    }

#if defined(STAR_ENABLE_STDEXEC)
    template <typename Compute>
    struct Sender;
#endif
private:
    static std::expected<void, StarException> joined_(ExecutionResult result) {
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result == ExecutionStatus::Stopped)
            return std::unexpected(StarException("Simulation wave cancelled"));
        return {};
    }

#if defined(STAR_ENABLE_STDEXEC)
    template <typename Stop>
    struct Receiver {
        using receiver_concept = stdexec::receiver_tag;
        ExecutionResult& result;
        Stop const& stop;

        auto get_env() const noexcept {
            return stdexec::prop{stdexec::get_stop_token, stop};
        }
        void set_value() && noexcept {
            result = ExecutionStatus::Succeeded;
        }
        void set_error(StarException error) && noexcept {
            result = std::unexpected(std::move(error));
        }
        void set_stopped() && noexcept {
            result = ExecutionStatus::Stopped;
        }
    };

    template <typename Compute, typename Stop>
    std::expected<void, StarException> dispatch_(std::size_t count, std::size_t grain,
                                                 Compute& compute, Stop const& stop) const {
        // Only this sender joins before start returns. Borrow the caller's
        // callable and keep publication on the submitting thread.
        ExecutionResult result;
        auto operation = stdexec::connect(Sender<decltype(std::ref(compute))>{*this, count, grain,
                                                                              std::ref(compute)},
                                          Receiver<Stop>{result, stop});
        stdexec::start(operation);
        return joined_(std::move(result));
    }
#endif

    ExecutionResult execute_(std::size_t count, std::size_t grain, auto& compute,
                             auto const& stop) const {
        if (stop.stop_requested())
            return ExecutionStatus::Stopped;
        // Only skipped partitions acknowledge stop. A late stop cannot erase
        // committed results, and a joined failure always wins over cancellation.
        std::atomic<bool> skipped{false};
        auto guarded = [&](auto first, auto end, auto slot) -> std::expected<void, StarException> {
            if (stop.stop_requested()) {
                skipped.store(true, std::memory_order_relaxed);
                return {};
            }
            return compute(first, end, slot);
        };
        auto result = partitions_(count, grain, guarded);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return skipped.load(std::memory_order_relaxed) ? ExecutionStatus::Stopped
                                                       : ExecutionStatus::Succeeded;
    }

    std::expected<void, StarException> partitions_(std::size_t count, std::size_t grain,
                                                   auto& compute) const {
        auto const slots = partition_count(count, grain);
        if (!slots)
            return {};
        if (slots == 1) {
            performance::Span local(performance::Metric::BatchCompute);
            return compute(std::size_t{0}, count, std::size_t{0});
        }

        auto const width = count / slots;
        auto const extra = count % slots;
        using Clock = performance::Clock;
        using M = performance::Metric;
        std::array<Clock::duration, MAX_PARTITIONS> busy;
        auto invoke = [&](std::size_t slot) -> std::expected<void, StarException> {
            auto first = slot * width + std::min(slot, extra);
            auto end = first + width + (slot < extra);
            if (!performance::ENABLED)
                return compute(first, end, slot);
            auto start = Clock::now();
            auto result = compute(first, end, slot);
            auto finish = Clock::now();
            busy[slot] = finish - start;
            performance::duration(M::BatchCompute, start, finish, slot);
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
        // A nested fork on the world owner must not borrow the same helper
        // allowance twice. Pool callbacks already run nested batches inline.
        if (gSharingHelpers || pool->get().is_worker_thread())
            return serial();
        auto requested = slots - 1;
        std::optional<WorldBudget::Helpers> reservation;
        if (sharedWorld_) {
            reservation.emplace(runtime_->get().world_budget(), requested);
            requested = reservation->count();
            if (!requested)
                return serial();
        }

        // The queue borrows one stack frame. No per-partition promise, shared
        // ownership or completion mutex. A lane may service several logical slots.
        std::array<std::optional<StarException>, MAX_PARTITIONS> errors;
        std::latch joined(static_cast<std::ptrdiff_t>(slots));
        alignas(64) std::atomic<std::size_t> extraSlot{0};
        Clock::time_point published{};
        auto assist = [&](std::size_t helpers) {
            auto const lanes = helpers + 1;
            auto const surplus = slots - lanes;
            if (!surplus)
                return;
            // Coalesce surplus slots on narrow grants, retaining roughly two
            // claims per lane for load balancing. Slot boundaries never change.
            auto const chunk = (surplus + 2 * lanes - 1) / (2 * lanes);
            while (extraSlot.load(std::memory_order_relaxed) < surplus) {
                auto first = lanes + extraSlot.fetch_add(chunk, std::memory_order_relaxed);
                auto end = std::min(first + chunk, slots);
                for (auto slot = first; slot < end; ++slot)
                    if (auto done = invoke(slot); !done)
                        errors[slot] = std::move(done.error());
            }
        };
        auto lane = [&](std::size_t index, std::size_t helpers,
                        std::optional<StarException> error) {
            if (performance::ENABLED)
                performance::duration(M::BatchQueue, published, Clock::now(), index + 1);
            if (error) {
                errors[index + 1] = std::move(error);
            } else {
                if (auto done = invoke(index + 1); !done)
                    errors[index + 1] = std::move(done.error());
                assist(helpers);
            }
            joined.count_down();
        };
        auto start = performance::ENABLED ? Clock::now() : Clock::time_point{};
        auto helpers = pool->get().admit_batch_(requested, lane, sharedWorld_, published);
        if (reservation && helpers < requested)
            reservation->retain(helpers);
        if (performance::ENABLED) {
            performance::duration(M::BatchSubmit, start, Clock::now());
            performance::counter(M::BatchHelpers, helpers);
        }
        if (!helpers)
            return serial();
        gSharingHelpers = sharedWorld_;
        auto result = invoke(0);
        assist(helpers);
        gSharingHelpers = false;
        auto wait = performance::ENABLED ? Clock::now() : Clock::time_point{};
        joined.arrive_and_wait(static_cast<std::ptrdiff_t>(slots - helpers));
        if (performance::ENABLED) {
            auto end = Clock::now();
            performance::duration(M::BatchBarrier, wait, end);
            if (result && end > start &&
                std::ranges::none_of(errors, [](auto const& e) { return e.has_value(); })) {
                auto work = std::accumulate(busy.begin(), busy.begin() + slots, Clock::duration{});
                performance::counter(M::BatchAssisted, slots - helpers - 1);
                performance::counter(M::BatchUtilization,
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

    static inline thread_local constinit bool gSharingHelpers = false;
    std::optional<std::reference_wrapper<ExecutionRuntime>> runtime_;
    bool sharedWorld_ = false;
};

#if defined(STAR_ENABLE_STDEXEC)
// Cold until start. External senders own their callable, but borrow the same
// execution runtime and world helper budget as the synchronous entry point.
template <typename Compute>
struct SimulationBatches::Sender {
    using sender_concept = stdexec::sender_tag;
    using completion_signatures =
        stdexec::completion_signatures<stdexec::set_value_t(), stdexec::set_error_t(StarException),
                                       stdexec::set_stopped_t()>;
    SimulationBatches batches;
    std::size_t count;
    std::size_t grain;
    Compute compute;

    template <stdexec::receiver Out>
    struct Operation {
        using operation_state_concept = stdexec::operation_state_tag;
        Sender sender;
        Out out;

        Operation(Sender&& sender, Out&& out) noexcept
            : sender(std::move(sender)),
              out(std::move(out)) {}
        Operation(Operation&&) = delete;

        void start() noexcept {
            auto stop = stdexec::get_stop_token(stdexec::get_env(out));
            auto& [batches, count, grain, compute] = sender;
            auto result = [&]() -> ExecutionResult {
                if constexpr (stdexec::unstoppable_token<decltype(stop)>)
                    return batches.partitions_(count, grain, compute).transform([] {
                        return ExecutionStatus::Succeeded;
                    });
                else
                    return batches.execute_(count, grain, compute, stop);
            }();
            if (!result)
                stdexec::set_error(std::move(out), std::move(result.error()));
            else if (*result == ExecutionStatus::Stopped)
                stdexec::set_stopped(std::move(out));
            else
                stdexec::set_value(std::move(out));
        }
    };

    template <stdexec::receiver Out>
    auto connect(Out out) && noexcept {
        return Operation<Out>{std::move(*this), std::move(out)};
    }
};
#endif

}  // namespace Star

export module star.simulation_batches;
export namespace Star {
using ::Star::SimulationBatches;
}
