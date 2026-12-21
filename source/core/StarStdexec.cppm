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
        struct Forward {
            std::stop_source source;
            void operator()() noexcept {
                auto keepAlive = source;
                keepAlive.request_stop();
            }
        };
        using Token = std::remove_cvref_t<decltype(stdexec::get_stop_token(
            stdexec::get_env(std::declval<Receiver const&>())))>;
        std::optional<stdexec::stop_callback_for_t<Token, Forward>> cancel;

        Operation(Task<T>&& task, Receiver&& receiver) noexcept
            : task(std::move(task)),
              receiver(std::move(receiver)) {}
        Operation(Operation&&) = delete;

        void start() noexcept {
            auto token = stdexec::get_stop_token(stdexec::get_env(receiver));
            std::stop_token stop;
            if constexpr (std::same_as<Token, std::stop_token>) {
                stop = token;
            } else if constexpr (!stdexec::unstoppable_token<Token>) {
                if (token.stop_possible()) {
                    std::stop_source local;
                    stop = local.get_token();
                    cancel.emplace(token, Forward{std::move(local)});
                }
            }
            // The caller keeps the operation alive until the terminal signal,
            // which may destroy it before start returns.
            std::move(task).start(
                [this](TaskResult<T> result) noexcept {
                    cancel.reset();
                    auto& out = receiver;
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
                },
                std::move(stop));
        }
    };

    template <stdexec::receiver Receiver>
    auto connect(Receiver receiver) && noexcept {
        return Operation<Receiver>{std::move(task), std::move(receiver)};
    }
};

// The awaiting coroutine owns the connected operation through its terminal
// signal. Reuse Task's inline/foreign-thread suspension handshake; a receiver
// may resume the coroutine and destroy this entire operation before returning.
template <typename T, typename Sender>
class SenderAwaitable {
    struct Receiver {
        using receiver_concept = stdexec::receiver_tag;
        TaskReceiver<T>& continuation;
        std::stop_token const& stop;
        auto get_env() const noexcept {
            return stdexec::prop{stdexec::get_stop_token, stop};
        }

        void finish(TaskResult<T> result) noexcept {
            auto deliver = std::move(continuation);
            (void)deliver(std::move(result));
        }
        template <typename... Values>
        requires(sizeof...(Values) == (std::is_void_v<T> ? 0 : 1) &&
                 std::constructible_from<TaskResult<T>, std::in_place_t, Values...>)
        void set_value(Values&&... values) && noexcept {
            finish(TaskResult<T>(std::in_place, std::forward<Values>(values)...));
        }
        void set_error(StarException error) && noexcept {
            finish(std::unexpected(std::move(error)));
        }
        void set_stopped() && noexcept {
            finish(std::unexpected(TaskStopped{}));
        }
    };

    TaskReceiver<T> continuation_;
    std::stop_token stop_;
    stdexec::connect_result_t<Sender, Receiver> operation_;
public:
    explicit SenderAwaitable(Sender&& sender)
        : operation_(
              stdexec::connect(std::forward<Sender>(sender), Receiver{continuation_, stop_})) {}
    SenderAwaitable(SenderAwaitable&&) = delete;

    auto operator co_await() && noexcept {
        return Task<T>::defer([this](TaskReceiver<T> continuation, std::stop_token stop) {
                   stop_ = std::move(stop);
                   continuation_ = std::move(continuation);
                   stdexec::start(operation_);
               })
            .operator co_await();
    }
};
}  // namespace stdexec_detail

template <typename T>
[[nodiscard]] auto as_stdexec_sender(Task<T> task) noexcept {
    return stdexec_detail::TaskSender<T>{std::move(task)};
}

template <typename T, stdexec::sender Sender>
[[nodiscard]] auto await_sender(Sender&& sender) {
    return stdexec_detail::SenderAwaitable<T, Sender>(std::forward<Sender>(sender));
}

template <typename Compute>
[[nodiscard]] auto as_stdexec_sender(SimulationBatches batches, std::size_t count,
                                     std::size_t grain, Compute&& compute) noexcept {
    return SimulationBatches::Sender<std::decay_t<Compute>>{batches, count, grain,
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
using ::Star::await_sender;
using ::Star::StdexecScheduler;
}  // namespace Star
