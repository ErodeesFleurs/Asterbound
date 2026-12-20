module;
import std;
import stdexec;
import star.execution;
import star.format;
import star.simulation_batches;
import star.task;
import star.unique_function;

namespace Star {
namespace stdexec_detail {
template <typename... Values>
using Completions =
    stdexec::completion_signatures<stdexec::set_value_t(Values...),
                                   stdexec::set_error_t(StarException), stdexec::set_stopped_t()>;

template <typename T>
struct TaskSender {
    using sender_concept = stdexec::sender_tag;
    Task<T> task;

    template <typename, typename...>
    static consteval auto get_completion_signatures() noexcept {
        if constexpr (std::is_void_v<T>)
            return Completions<>{};
        else
            return Completions<T>{};
    }

    template <typename Receiver>
    struct Operation {
        using operation_state_concept = stdexec::operation_state_tag;
        Task<T> task;
        Receiver receiver;

        Operation(Task<T>&& task, Receiver&& receiver) noexcept
            : task(std::move(task)),
              receiver(std::move(receiver)) {}
        Operation(Operation&&) = delete;

        void start() noexcept {
            // Once started, the task owns cancellation. Never turn a committed
            // value or error into stopped because of a late receiver request.
            if (stdexec::get_stop_token(stdexec::get_env(receiver)).stop_requested()) {
                stdexec::set_stopped(std::move(receiver));
                return;
            }
            // The caller keeps the operation alive until the terminal signal,
            // which may destroy it before start returns.
            std::move(task).start([&out = receiver](TaskResult<T> result) noexcept {
                if (!result) {
                    if (std::holds_alternative<TaskStopped>(result.error()))
                        stdexec::set_stopped(std::move(out));
                    else
                        stdexec::set_error(std::move(out),
                                           std::get<StarException>(std::move(result.error())));
                } else if constexpr (std::is_void_v<T>) {
                    stdexec::set_value(std::move(out));
                } else {
                    stdexec::set_value(std::move(out), std::move(*result));
                }
            });
        }
    };

    template <stdexec::receiver Receiver>
    auto connect(Receiver receiver) && noexcept {
        return Operation<Receiver>{std::move(task), std::move(receiver)};
    }
};
}  // namespace stdexec_detail

template <typename T>
[[nodiscard]] auto as_stdexec_sender(Task<T> task) noexcept {
    return stdexec_detail::TaskSender<T>{std::move(task)};
}

// Cold sender around one SimulationBatches::run. It borrows the configured
// runtime pool rather than creating another; neither connect nor a pre-start
// stop touches the pool.
template <typename Compute>
class SimulationBatchSender {
public:
    using sender_concept = stdexec::sender_tag;
    using completion_signatures = stdexec_detail::Completions<>;

    SimulationBatchSender(SimulationBatches batches, std::size_t count, std::size_t grain,
                          Compute compute) noexcept
        : batches_(batches),
          count_(count),
          grain_(grain),
          compute_(std::move(compute)) {}

    template <stdexec::receiver Receiver>
    struct Operation {
        using operation_state_concept = stdexec::operation_state_tag;
        SimulationBatches batches;
        std::size_t count;
        std::size_t grain;
        Compute compute;
        Receiver receiver;

        Operation(SimulationBatchSender&& sender, Receiver&& receiver) noexcept
            : batches(std::move(sender.batches_)),
              count(sender.count_),
              grain(sender.grain_),
              compute(std::move(sender.compute_)),
              receiver(std::move(receiver)) {}
        Operation(Operation&&) = delete;

        void start() noexcept {
            auto token = stdexec::get_stop_token(stdexec::get_env(receiver));
            if (token.stop_requested()) {
                stdexec::set_stopped(std::move(receiver));
                return;
            }
            std::atomic<bool> skipped{false};
            auto guarded = [&](std::size_t first, std::size_t last,
                               std::size_t slot) -> std::expected<void, StarException> {
                // Only unstarted partitions acknowledge stop. A late stop must
                // not replace committed values or errors.
                if (token.stop_requested()) {
                    skipped.store(true, std::memory_order_relaxed);
                    return {};
                }
                return std::invoke(compute, first, last, slot);
            };
            auto result = batches.run(count, grain, guarded);
            if (!result)
                stdexec::set_error(std::move(receiver), std::move(result.error()));
            else if (skipped.load(std::memory_order_relaxed))
                stdexec::set_stopped(std::move(receiver));
            else
                stdexec::set_value(std::move(receiver));
        }
    };

    template <stdexec::receiver Receiver>
    auto connect(Receiver receiver) && noexcept {
        return Operation<Receiver>{std::move(*this), std::move(receiver)};
    }
private:
    SimulationBatches batches_;
    std::size_t count_;
    std::size_t grain_;
    Compute compute_;
};

template <typename Compute>
[[nodiscard]] auto as_stdexec_sender(SimulationBatches batches, std::size_t count,
                                     std::size_t grain, Compute&& compute) noexcept {
    return SimulationBatchSender<std::decay_t<Compute>>{batches, count, grain,
                                                        std::forward<Compute>(compute)};
}

// Only cold, worker-safe waves can be composed onto another scheduler.
// Owner barriers (including publication) belong to the originating tick.
template <auto const& Graph, std::size_t Wave, typename Compute>
[[nodiscard]] auto as_stdexec_sender(SimulationBatches batches, Compute&& compute) noexcept {
    static_assert(Wave < Graph.waves && Graph.worker_wave(Wave));
    constexpr auto count = Graph.offsets[Wave + 1] - Graph.offsets[Wave];
    return as_stdexec_sender(batches, count, 1,
                             Graph.partition(Wave, std::forward<Compute>(compute)));
}

// One execution resource per scope: scopes sharing a WorkerScheduler can
// still differ in admission, cancellation and the lifetime covered by join.
class StdexecScheduler {
    ExecutionScope::Submission target_;
    explicit StdexecScheduler(ExecutionScope::Submission target) noexcept
        : target_(std::move(target)) {}

    template <typename Receiver>
    struct Operation {
        using operation_state_concept = stdexec::operation_state_tag;
        ExecutionScope::Submission target;
        Receiver receiver;

        Operation(ExecutionScope::Submission const& target, Receiver&& receiver) noexcept
            : target(target),
              receiver(std::move(receiver)) {}
        Operation(Operation&&) = delete;

        void start() noexcept {
            target.submit(
                [token = stdexec::get_stop_token(stdexec::get_env(receiver))](std::stop_token) {
                    return token.stop_requested() ? ExecutionStatus::Stopped
                                                  : ExecutionStatus::Succeeded;
                },
                [&out = receiver](ExecutionTrace const&, ExecutionResult const& result) noexcept {
                    if (!result)
                        stdexec::set_error(std::move(out), StarException(result.error()));
                    else if (*result == ExecutionStatus::Stopped)
                        stdexec::set_stopped(std::move(out));
                    else
                        stdexec::set_value(std::move(out));
                });
        }
    };

    struct Sender {
        using sender_concept = stdexec::sender_tag;
        using completion_signatures = stdexec_detail::Completions<>;
        ExecutionScope::Submission target;

        // Only value completion has worker affinity. Rejection may be inline.
        struct Attributes {
            ExecutionScope::Submission target;
            StdexecScheduler
            query(stdexec::get_completion_scheduler_t<stdexec::set_value_t>) const noexcept {
                return StdexecScheduler(target);
            }
        };
        Attributes get_env() const noexcept {
            return {target};
        }
        template <stdexec::receiver Receiver>
        auto connect(Receiver receiver) const noexcept {
            return Operation<Receiver>{target, std::move(receiver)};
        }
    };
public:
    using scheduler_concept = stdexec::scheduler_tag;
    explicit StdexecScheduler(ExecutionScope const& scope) noexcept : target_(scope.submission()) {}
    bool operator==(StdexecScheduler const&) const noexcept = default;
    [[nodiscard]] auto schedule() const noexcept {
        return Sender{target_};
    }
};

}  // namespace Star

export module star.stdexec;
export namespace Star {
using ::Star::as_stdexec_sender;
using ::Star::StdexecScheduler;
}  // namespace Star
