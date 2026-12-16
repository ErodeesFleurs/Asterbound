module;
import std;
import star.execution;
import star.format;
import star.unique_function;

namespace Star {

struct TaskStopped {};
using TaskError = std::variant<StarException, TaskStopped>;
template <typename T>
using TaskResult = std::expected<T, TaskError>;
template <typename T>
using TaskReceiver = UniqueFunction<void(TaskResult<T>)>;

namespace task_detail {
// A synchronous completion need not recursively resume the awaiting coroutine.
// Foreign threads never see this slot: they always resume on the completing
// thread, even if completion races the return from start().
inline thread_local std::coroutine_handle<> gStarting;

template <typename Promise>
struct ColdFrame {
    using Handle = std::coroutine_handle<Promise>;
    Handle handle;
    explicit ColdFrame(Handle value) noexcept : handle(value) {}
    ColdFrame(ColdFrame&& other) noexcept : handle(std::exchange(other.handle, {})) {}
    ~ColdFrame() {
        if (handle)
            handle.destroy();
    }
    void operator()(typename Promise::Receiver receiver) {
        auto active = std::exchange(handle, {});
        active.promise().receiver = std::move(receiver);
        active.resume();
    }
};

struct FinalTransfer : std::suspend_always {
    template <typename Promise>
    void await_suspend(std::coroutine_handle<Promise> frame) const noexcept {
        auto receiver = std::move(frame.promise().receiver);
        auto result = std::move(*frame.promise().result);
        frame.destroy();
        (void)receiver(std::move(result));
    }
};
}  // namespace task_detail

// Single-shot, lazy and move-only. After start, the operation owns its receiver
// until exactly one terminal signal. Cancellation is data, never an exception.
template <typename T>
class [[nodiscard]] Task {
    using Start = UniqueFunction<void(TaskReceiver<T>)>;
    Task(std::in_place_t, Start start) : start_(std::move(start)) {}
    Start start_;

    struct Awaiter {
        Start start;
        std::optional<TaskResult<T>> result;
        bool await_ready() const noexcept {
            return false;
        }
        bool await_suspend(std::coroutine_handle<> continuation) noexcept {
            auto const previous = std::exchange(task_detail::gStarting, continuation);
            Task::defer(std::move(start)).start([this, continuation](TaskResult<T> outcome) {
                result.emplace(std::move(outcome));
                if (task_detail::gStarting == continuation)
                    task_detail::gStarting = {};
                else
                    continuation.resume();
            });
            // Another thread may already have destroyed the frame.
            return static_cast<bool>(std::exchange(task_detail::gStarting, previous));
        }
        TaskResult<T> await_resume() noexcept {
            return std::move(*result);
        }
    };
public:
    struct promise_type {
        using Receiver = TaskReceiver<T>;
        Receiver receiver;
        std::optional<TaskResult<T>> result;
        promise_type() noexcept = default;
        Task get_return_object() noexcept {
            using Frame = task_detail::ColdFrame<promise_type>;
            return Task::defer(Frame(Frame::Handle::from_promise(*this)));
        }
        std::suspend_always initial_suspend() const noexcept {
            return {};
        }
        task_detail::FinalTransfer final_suspend() const noexcept {
            return {};
        }
        void return_value(TaskResult<T> outcome) noexcept {
            result.emplace(std::move(outcome));
        }
        void unhandled_exception() const noexcept {
            std::terminate();
        }
    };

    static Task defer(Start start) {
        return Task(std::in_place, std::move(start));
    }
    void start(TaskReceiver<T> receiver) && {
        auto operation = std::move(start_);
        if (!operation) {
            (void)receiver(std::unexpected(StarException("Task has no start operation")));
            return;
        }
        (void)operation(std::move(receiver));
    }
    auto operator co_await() && noexcept {
        return Awaiter{std::move(start_), {}};
    }
};

// Bind a stored lvalue callable to a scope without borrowing the scope object.
// Its result lives through the completion callback, including pool rejection.
template <typename T, typename Function>
Task<T> schedule(ExecutionScope const& scope, Function&& function) {
    struct Operation {
        std::decay_t<Function> work;
        std::optional<TaskResult<T>> result;
        ExecutionResult operator()(std::stop_token stop) {
            result.emplace(std::invoke(work, stop));
            if (*result)
                return ExecutionStatus::Succeeded;
            auto& error = result->error();
            if (std::holds_alternative<TaskStopped>(error))
                return ExecutionStatus::Stopped;
            return std::unexpected(std::get<StarException>(error));
        }
    };
    return Task<T>::defer([target = scope.submission(), work = std::forward<Function>(function)](
                              TaskReceiver<T> receiver) mutable {
        auto operation = std::make_unique<Operation>(std::move(work), std::nullopt);
        auto invoke = std::ref(*operation);
        // submit owns both callbacks and calls the receiver only after work returned.
        target.submit(invoke, [operation = std::move(operation),
                               receiver = std::move(receiver)](ExecutionTrace const&,
                                                               ExecutionResult const&) mutable {
            if (operation->result)
                (void)receiver(std::move(*operation->result));
            else
                (void)receiver(std::unexpected(TaskStopped{}));
        });
    });
}

// All branches retire, even after a failure. Results and errors follow input
// order, independent of completion timing; errors take precedence over stop.
template <typename T>
auto when_all(std::vector<Task<T>> tasks) {
    using Output = std::conditional_t<std::is_void_v<T>, void, std::vector<T>>;
    struct Batch {
        explicit Batch(std::size_t count, TaskReceiver<Output> done)
            : results(count),
              remaining(count),
              receiver(std::move(done)) {}
        std::vector<std::optional<TaskResult<T>>> results;
        std::atomic<std::size_t> remaining;
        TaskReceiver<Output> receiver;
        TaskResult<Output> collect() {
            bool stopped = false;
            for (auto& result : results) {
                if (!*result) {
                    if (std::holds_alternative<StarException>(result->error()))
                        return std::unexpected(std::move(result->error()));
                    stopped = true;
                }
            }
            if (stopped)
                return std::unexpected(TaskStopped{});
            if constexpr (std::is_void_v<T>) {
                return {};
            } else {
                Output values;
                values.reserve(results.size());
                for (auto& result : results)
                    values.emplace_back(std::move(**result));
                return values;
            }
        }
    };
    return Task<Output>::defer([tasks = std::move(tasks)](TaskReceiver<Output> receiver) mutable {
        if (tasks.empty()) {
            (void)receiver(TaskResult<Output>{});
            return;
        }
        auto batch = std::make_shared<Batch>(tasks.size(), std::move(receiver));
        for (std::size_t i = 0; i < tasks.size(); ++i) {
            std::move(tasks[i]).start([batch, i](TaskResult<T> result) {
                batch->results[i].emplace(std::move(result));
                if (batch->remaining.fetch_sub(1, std::memory_order_acq_rel) == 1)
                    (void)batch->receiver(batch->collect());
            });
        }
    });
}

// Read-only bridge for synchronous owners and legacy polling loops. Never wait
// on the worker or owner thread needed by an unfinished task.
template <typename T>
class TaskFuture {
    struct State {
        std::optional<TaskResult<T>> result;
        std::atomic<bool> ready = false;
    };
    std::shared_ptr<State> state_ = std::make_shared<State>();
public:
    explicit TaskFuture(Task<T> task) {
        std::move(task).start([state = state_](TaskResult<T> outcome) {
            state->result.emplace(std::move(outcome));
            state->ready.store(true, std::memory_order_release);
            state->ready.notify_all();
        });
    }
    bool done() const noexcept {
        return state_->ready.load(std::memory_order_acquire);
    }
    [[nodiscard]] std::expected<bool, StarException> poll() const {
        if (!done())
            return false;
        if (auto const& result = *state_->result; !result) {
            if (std::holds_alternative<TaskStopped>(result.error()))
                return std::unexpected(StarException("Task stopped before completion"));
            return std::unexpected(std::get<StarException>(result.error()));
        }
        return true;
    }
    using Value = std::conditional_t<std::is_void_v<T>, void, std::reference_wrapper<T const>>;
    [[nodiscard]] std::expected<Value, StarException> get() const& {
        state_->ready.wait(false, std::memory_order_acquire);
        if (auto ready = poll(); !ready)
            return std::unexpected(std::move(ready.error()));
        if constexpr (std::is_void_v<T>)
            return {};
        else
            return std::cref(**state_->result);
    }
    void get() const&& = delete;
};

}  // namespace Star

export module star.task;
export namespace Star {
using ::Star::Task;
using ::Star::TaskError;
using ::Star::TaskFuture;
using ::Star::TaskReceiver;
using ::Star::TaskResult;
using ::Star::TaskStopped;
using ::Star::schedule;
using ::Star::when_all;
}  // namespace Star
