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

// Cache only raw storage, never a live promise. A frame can outlive its
// creating thread: return it to the completing thread, not to its origin.
struct FrameSlot {
    struct Release {
        void operator()(auto address) const noexcept {
            ::operator delete(address);
        }
    };
    using Block = std::unique_ptr<void, Release>;
    static constexpr std::size_t MAX_BYTES = 1024;
    static inline thread_local constinit bool gRetired = false;
    Block block;
    std::size_t size = 0;

    ~FrameSlot() {
        // A later TLS or static destructor may still release a cold task.
        gRetired = true;
    }
};

inline FrameSlot& frame_slot() noexcept {
    static thread_local FrameSlot slot;
    return slot;
}

struct FrameStorage {
    static FrameSlot::Block::pointer operator new(std::size_t size) {
        if (size <= FrameSlot::MAX_BYTES && !FrameSlot::gRetired) {
            auto& slot = frame_slot();
            if (slot.size == size) {
                slot.size = 0;
                return slot.block.release();
            }
        }
        return ::operator new(size);
    }
    static void operator delete(FrameSlot::Block::pointer address, std::size_t size) noexcept {
        if (size <= FrameSlot::MAX_BYTES && !FrameSlot::gRetired) {
            auto& slot = frame_slot();
            slot.block.reset(address);
            slot.size = size;
        } else {
            ::operator delete(address);
        }
    }
};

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
    void operator()(typename Promise::Receiver receiver, std::stop_token stop) {
        auto active = std::exchange(handle, {});
        active.promise().taskStop = std::move(stop);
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
    using Start = UniqueFunction<void(TaskReceiver<T>, std::stop_token)>;
    Task(std::in_place_t, Start start) : start_(std::move(start)) {}
    Start start_;

    static void launch_(Start operation, TaskReceiver<T> receiver, std::stop_token stop) {
        if (stop.stop_requested()) {
            (void)receiver(std::unexpected(TaskStopped{}));
            return;
        }
        if (!operation) {
            (void)receiver(std::unexpected(StarException("Task has no start operation")));
            return;
        }
        (void)operation(std::move(receiver), std::move(stop));
    }

    struct Awaiter {
        // Transfer start out before publishing the continuation. Even an
        // inline completion can now construct its result in the same storage.
        std::variant<Start, TaskResult<T>> state;
        bool await_ready() const noexcept {
            return false;
        }
        template <typename Promise>
        bool await_suspend(std::coroutine_handle<Promise> continuation) noexcept {
            std::stop_token stop;
            if constexpr (requires { continuation.promise().taskStop; })
                stop = continuation.promise().taskStop;
            auto const previous = std::exchange(task_detail::gStarting, continuation);
            launch_(
                std::move(std::get<0>(state)),
                [this, continuation](TaskResult<T> outcome) {
                    state.template emplace<1>(std::move(outcome));
                    if (task_detail::gStarting == continuation)
                        task_detail::gStarting = {};
                    else
                        continuation.resume();
                },
                std::move(stop));
            // Another thread may already have destroyed the frame.
            return static_cast<bool>(std::exchange(task_detail::gStarting, previous));
        }
        TaskResult<T> await_resume() noexcept {
            return std::move(std::get<1>(state));
        }
    };
public:
    struct PromiseType : task_detail::FrameStorage {
        using Receiver = TaskReceiver<T>;
        Receiver receiver;
        std::stop_token taskStop;
        std::optional<TaskResult<T>> result;
        PromiseType() noexcept = default;
        Task get_return_object() noexcept {
            using Frame = task_detail::ColdFrame<PromiseType>;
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
    using promise_type = PromiseType;

    template <typename F>
    static Task defer(F start) {
        if constexpr (std::invocable<F&, TaskReceiver<T>, std::stop_token>)
            return Task(std::in_place, std::move(start));
        else
            return Task(std::in_place, [start = std::move(start)](TaskReceiver<T> receiver,
                                                                  const std::stop_token&) mutable {
                start(std::move(receiver));
            });
    }
    void start(TaskReceiver<T> receiver, std::stop_token stop = {}) && {
        launch_(std::move(start_), std::move(receiver), std::move(stop));
    }
    auto operator co_await() && noexcept {
        return Awaiter{std::move(start_)};
    }
};

// Bind a stored lvalue callable to a scope without borrowing the scope object.
// Its result lives through the completion callback, including pool rejection.
template <typename T, typename Function>
Task<T> schedule(ExecutionScope const& scope, Function&& function) {
    struct Operation {
        std::decay_t<Function> work;
        TaskReceiver<T> receiver;
        std::optional<TaskResult<T>> result;
        explicit Operation(Function&& function) : work(std::forward<Function>(function)) {}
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
    // Both erased callbacks fit inline: the cold one holds the weak submission
    // and the operation, the completion owns that same operation after start.
    return Task<T>::defer([target = scope.submission(),
                           operation = std::make_unique<Operation>(std::forward<Function>(
                               function))](TaskReceiver<T> receiver, std::stop_token stop) mutable {
        operation->receiver = std::move(receiver);
        auto invoke = std::ref(*operation);
        target.submit(
            invoke,
            [operation = std::move(operation)](ExecutionTrace const&, ExecutionResult const&) {
                if (operation->result)
                    (void)operation->receiver(std::move(*operation->result));
                else
                    (void)operation->receiver(std::unexpected(TaskStopped{}));
            },
            std::move(stop));
    });
}

// All branches retire, even after a failure. Results and errors follow input
// order, independent of completion timing; errors take precedence over stop.
template <typename T>
auto when_all(std::vector<Task<T>> tasks) {
    using Output = std::conditional_t<std::is_void_v<T>, void, std::vector<T>>;
    struct Batch {
        explicit Batch(std::size_t count, TaskReceiver<Output> done)
            : remaining(count),
              receiver(std::move(done)),
              firstError(count) {
            if constexpr (!std::is_void_v<T>)
                results.resize(count);
        }
        std::atomic<std::size_t> remaining;
        TaskReceiver<Output> receiver;
        std::conditional_t<std::is_void_v<T>, std::monostate, std::vector<std::optional<T>>>
            results;
        std::mutex failureMutex;
        std::size_t firstError;
        std::optional<TaskError> failure;

        void complete(std::size_t index, TaskResult<T> result) {
            if (!result) {
                std::lock_guard lock(failureMutex);
                if (std::holds_alternative<StarException>(result.error())) {
                    if (index < firstError) {
                        firstError = index;
                        failure.emplace(std::move(result.error()));
                    }
                } else if (!failure) {
                    failure.emplace(TaskStopped{});
                }
            } else if constexpr (!std::is_void_v<T>) {
                results[index].emplace(std::move(*result));
            }
            // The final arrival observes all slot writes and failures. Never
            // call a receiver under the failure lock, even on inline rejection.
            if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1)
                (void)receiver(collect());
        }

        TaskResult<Output> collect() {
            if (failure)
                return std::unexpected(std::move(*failure));
            if constexpr (std::is_void_v<T>) {
                return {};
            } else {
                Output values;
                values.reserve(results.size());
                for (auto& result : results)
                    values.emplace_back(std::move(*result));
                return values;
            }
        }
    };
    if constexpr (std::is_void_v<T>) {
        if (tasks.size() == 1)
            return std::move(tasks.front());
    }
    return Task<Output>::defer([tasks = std::move(tasks)](TaskReceiver<Output> receiver,
                                                          std::stop_token stop) mutable {
        if (tasks.empty()) {
            (void)receiver(TaskResult<Output>{});
            return;
        }
        auto batch = std::make_shared<Batch>(tasks.size(), std::move(receiver));
        for (std::size_t i = 0; i < tasks.size(); ++i) {
            std::move(tasks[i])
                .start([batch, i](TaskResult<T> result) { batch->complete(i, std::move(result)); },
                       stop);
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
    bool stopped() const noexcept {
        if (!done())
            return false;
        auto const& result = *state_->result;
        return !result && std::holds_alternative<TaskStopped>(result.error());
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
