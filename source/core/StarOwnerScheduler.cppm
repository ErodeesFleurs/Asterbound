module;
import std;
import star.format;
import star.task;
import star.unique_function;

namespace Star {

enum class OwnerDomain { Main, Render, Simulation };

// An owner pumps only at its safe points. Main and render can be on the same
// physical thread but must not recursively consume each other's frame work.
class OwnerScheduler {
    friend class OwnerQueue;
    struct Entry {
        TaskReceiver<void> receiver;
        std::stop_token stop;
        std::stop_token inherited;
    };
    struct State {
        std::mutex mutex;
        std::list<Entry> pending;
        std::atomic<bool> ready = false;
        std::atomic<bool> closed = false;
        std::thread::id const owner = std::this_thread::get_id();
        bool draining = false;
    };
    OwnerScheduler(OwnerDomain domain, std::shared_ptr<State> const& state)
        : domain_(domain),
          state_(state) {}
    OwnerDomain domain_;
    std::weak_ptr<State> state_;
public:
    OwnerDomain domain() const noexcept {
        return domain_;
    }
    bool is_current() const noexcept {
        auto state = state_.lock();
        return state && !state->closed && state->owner == std::this_thread::get_id();
    }

    // Always defer, even on the owner. Expired handles report stopped inline;
    // only a successful result guarantees that the caller is on the owner.
    [[nodiscard]] Task<void> resume(std::stop_token stop = {}) const {
        return Task<void>::defer(
            [weak = state_, stop](TaskReceiver<void> receiver, std::stop_token inherited) {
                auto state = weak.lock();
                if (!state || stop.stop_requested()) {
                    (void)receiver(std::unexpected(TaskStopped{}));
                    return;
                }
                // Never move or destroy user captures under the queue lock.
                std::list<Entry> entry;
                entry.emplace_back(std::move(receiver), stop, std::move(inherited));
                {
                    std::lock_guard lock(state->mutex);
                    if (!state->closed) {
                        state->pending.splice(state->pending.end(), entry);
                        state->ready.store(true, std::memory_order_release);
                        return;
                    }
                }
                (void)entry.front().receiver(std::unexpected(TaskStopped{}));
            });
    }
};

class OwnerQueue {
    using State = OwnerScheduler::State;
    using Entry = OwnerScheduler::Entry;
    OwnerDomain domain_;
    std::shared_ptr<State> state_ = std::make_shared<State>();
public:
    explicit OwnerQueue(OwnerDomain domain) : domain_(domain) {}
    OwnerQueue(OwnerQueue const&) = delete;
    OwnerQueue& operator=(OwnerQueue const&) = delete;
    ~OwnerQueue() {
        close();
    }
    OwnerScheduler scheduler() const {
        return OwnerScheduler(domain_, state_);
    }

    // A bounded snapshot prevents a self-rescheduling continuation from
    // starving the next tick. No user code runs under the queue lock.
    [[nodiscard]] std::expected<void, StarException> drain() {
        if (state_->owner != std::this_thread::get_id() || state_->draining)
            return std::unexpected(StarException("Invalid owner queue drain"));
        if (!state_->ready.load(std::memory_order_acquire))
            return {};
        auto state = state_;
        std::list<Entry> batch;
        {
            std::lock_guard lock(state->mutex);
            batch.swap(state->pending);
            state->ready.store(false, std::memory_order_relaxed);
        }
        state->draining = true;
        for (auto& entry : batch) {
            if (state->closed || entry.stop.stop_requested() || entry.inherited.stop_requested())
                (void)entry.receiver(std::unexpected(TaskStopped{}));
            else
                (void)entry.receiver(TaskResult<void>{});
        }
        state->draining = false;
        return {};
    }
    void close() {
        std::list<Entry> pending;
        {
            std::lock_guard lock(state_->mutex);
            state_->closed = true;
            pending.swap(state_->pending);
            state_->ready.store(false, std::memory_order_relaxed);
        }
        for (auto& entry : pending)
            (void)entry.receiver(std::unexpected(TaskStopped{}));
    }
};

// Forward all three channels, including failures, to an explicit owner.
template <typename T>
Task<T> continues_on(Task<T> source, OwnerScheduler destination, std::stop_token stop = {}) {
    auto result = co_await std::move(source);
    auto resumed = co_await destination.resume(stop);
    if (!resumed && (result || std::holds_alternative<TaskStopped>(result.error())))
        co_return std::unexpected(std::move(resumed.error()));
    co_return std::move(result);
}

}  // namespace Star

export module star.owner_scheduler;
export namespace Star {
using ::Star::OwnerDomain;
using ::Star::OwnerQueue;
using ::Star::OwnerScheduler;
using ::Star::continues_on;
}  // namespace Star
