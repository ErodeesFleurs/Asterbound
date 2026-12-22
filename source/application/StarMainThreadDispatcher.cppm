module;
#include <cassert>
import std;
import star.format;
import star.owner_scheduler;

export module star.main_thread_dispatcher;

export namespace Star {

// Synchronous native calls borrow their caller's stack until completion. The
// owner must keep draining until every producer has joined, including shutdown.
class MainThreadDispatcher {
public:
    MainThreadDispatcher() : mainThread_(std::this_thread::get_id()) {}
    MainThreadDispatcher(MainThreadDispatcher const&) = delete;
    MainThreadDispatcher& operator=(MainThreadDispatcher const&) = delete;

    OwnerScheduler main_scheduler() const {
        return main_.scheduler();
    }
    OwnerScheduler render_scheduler() const {
        return render_.scheduler();
    }

    void close_schedulers() {
        render_.close();
        main_.close();
    }

    bool is_main_thread() const {
        return std::this_thread::get_id() == mainThread_;
    }

    template <typename Function>
    auto invoke(Function&& function) -> std::invoke_result_t<Function&> {
        using Result = std::invoke_result_t<Function&>;
        if (is_main_thread())
            return std::invoke(function);
        using Value =
            std::conditional_t<std::is_reference_v<Result>,
                               std::reference_wrapper<std::remove_reference_t<Result>>, Result>;
        using Storage =
            std::conditional_t<std::is_void_v<Result>, std::monostate, std::optional<Value>>;
        struct Call : Task {
            Function& function;
            [[no_unique_address]] Storage result;
            explicit Call(Function& f) : function(f) {}
            void execute() override {
                if constexpr (std::is_void_v<Result>) {
                    std::invoke(function);
                } else if constexpr (std::is_reference_v<Result>) {
                    auto&& value = std::invoke(function);
                    result.emplace(value);
                } else {
                    result.emplace(std::invoke(function));
                }
            }
        } call(function);
        {
            std::unique_lock lock(mutex_);
            if (last_)
                last_->get().next = std::ref<Task>(call);
            else
                first_ = std::ref<Task>(call);
            last_ = std::ref<Task>(call);
            ++generation_;
            changed_.notify_all();
            call.finished.wait(lock, [&] { return call.completed; });
        }
        if constexpr (std::is_reference_v<Result>)
            return static_cast<Result>(call.result->get());
        else if constexpr (!std::is_void_v<Result>)
            return std::move(*call.result);
    }

    // Never called during backend consumption: a queued call may flush ordered
    // renderer commands, and must not interleave them with an immutable frame.
    void drain() {
        assert(is_main_thread());
        // Only between frames, before the next synchronous native barrier.
        if (!main_.drain() || !render_.drain())
            Star::fatal_error("Invalid native dispatcher drain", false);
        std::unique_lock lock(mutex_);
        while (first_) {
            auto& task = first_->get();
            first_ = task.next;
            if (!first_)
                last_.reset();
            lock.unlock();
            task.execute();
            lock.lock();
            task.completed = true;
            // Completion is private to the producer, not new work for the native
            // pump. Notify while locked: the condition variable lives on its stack.
            task.finished.notify_one();
        }
    }

    // Take the token BEFORE inspecting external work. Notifications occurring
    // between that inspection and wait are retained in the generation predicate.
    std::uint64_t generation() const {
        std::lock_guard lock(mutex_);
        return generation_;
    }

    void wake() {
        std::lock_guard lock(mutex_);
        ++generation_;
        changed_.notify_all();
    }

    template <typename Rep, typename Period>
    void wait(std::uint64_t observed, std::chrono::duration<Rep, Period> duration) {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, duration, [&] { return generation_ != observed; });
    }
private:
    struct Task {
        std::optional<std::reference_wrapper<Task>> next;
        virtual void execute() = 0;
        std::condition_variable finished;
        bool completed = false;
    protected:
        ~Task() = default;
    };
    std::thread::id const mainThread_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<std::reference_wrapper<Task>> first_;
    std::optional<std::reference_wrapper<Task>> last_;
    std::uint64_t generation_ = 0;
    OwnerQueue main_{OwnerDomain::Main};
    OwnerQueue render_{OwnerDomain::Render};
};

}  // namespace Star
