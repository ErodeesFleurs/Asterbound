import std;
import star.listener;
import star.format;
import star.unique_function;

namespace Star {

struct ListenerRegistration {
    explicit ListenerRegistration(std::weak_ptr<Listener> listener) : target(std::move(listener)) {}

    std::weak_ptr<Listener> const target;
    std::mutex mutex;
    std::condition_variable idle;
    std::atomic<bool> active{true};
    std::size_t running = 0;
    std::thread::id invokingThread;

    bool prunable() {
        if (active.load(std::memory_order_relaxed) && !target.expired())
            return false;
        // Neither expiration nor cancellation alone guarantees callback teardown is over.
        std::lock_guard lock(mutex);
        return running == 0;
    }

    void deactivate() {
        std::lock_guard lock(mutex);
        active.store(false, std::memory_order_relaxed);
    }

    void disconnect() {
        std::unique_lock lock(mutex);
        active.store(false, std::memory_order_relaxed);
        // Dispatch is serial per group. Nested invocations run on the same thread;
        // self-disconnection cannot wait for its own stack frames to return.
        if (running && invokingThread == std::this_thread::get_id())
            return;
        idle.wait(lock, [&] { return running == 0; });
    }

    [[nodiscard]] std::expected<void, StarException> invoke() {
        std::shared_ptr<Listener> listener;
        {
            std::lock_guard lock(mutex);
            if (!active.load(std::memory_order_relaxed) || !(listener = target.lock()))
                return {};
            ++running;
            invokingThread = std::this_thread::get_id();
        }
        auto result = listener->trigger();
        listener.reset();
        complete();
        return result;
    }

    void complete() {
        std::lock_guard lock(mutex);
        if (--running == 0 && !active.load(std::memory_order_relaxed))
            idle.notify_all();
    }
};

Listener::~Listener() = default;

CallbackListener::CallbackListener(std::function<std::expected<void, StarException>()> callback)
    : callback_(callback ? Callback(std::move(callback)) : Callback{}) {}

[[nodiscard]] std::expected<void, StarException> CallbackListener::trigger() {
    if (callback_)
        return callback_();
    return std::unexpected(StarException("Cannot invoke an empty listener callback"));
}

ListenerSubscription::ListenerSubscription(std::shared_ptr<ListenerRegistration> registration)
    : registration_(std::move(registration)) {}

ListenerSubscription::ListenerSubscription(ListenerSubscription&& other) noexcept = default;

ListenerSubscription& ListenerSubscription::operator=(ListenerSubscription&& other) noexcept {
    if (this != &other) {
        disconnect();
        registration_ = std::move(other.registration_);
    }
    return *this;
}

ListenerSubscription::~ListenerSubscription() {
    disconnect();
}

void ListenerSubscription::disconnect() {
    // Keep the handle itself intact: concurrent disconnect calls on a subscription
    // synchronize through the registration, without racing a shared_ptr reset.
    if (registration_)
        registration_->disconnect();
}

ListenerGroup::~ListenerGroup() {
    clear();
}

ListenerSubscription ListenerGroup::subscribe(std::weak_ptr<Listener> listener) {
    std::lock_guard lock(mutex_);
    auto const [first, end] = listeners_.equal_range(listener);
    auto slot = end;
    if (first != end) {
        // The newest registration is last among equivalent owners.
        auto previous = std::prev(end);
        if (previous->second->active.load(std::memory_order_relaxed))
            return ListenerSubscription(previous->second);
        if (previous->second->prunable())
            slot = previous;
    }
    auto registration = std::make_shared<ListenerRegistration>(listener);
    if (slot != end)
        slot->second = registration;
    else
        listeners_.emplace_hint(end, std::move(listener), registration);
    invalidate_snapshot_locked_();
    return ListenerSubscription(std::move(registration));
}

void ListenerGroup::prune() {
    std::lock_guard lock(mutex_);
    if (std::erase_if(listeners_, [](decltype(listeners_)::value_type const& entry) {
            return entry.second->prunable();
        }))
        invalidate_snapshot_locked_();
}

void ListenerGroup::invalidate_snapshot_locked_() {
    snapshot_.reset();
    cacheNextSnapshot_ = false;
}

void ListenerGroup::clear() {
    decltype(listeners_) listeners;
    {
        std::lock_guard lock(mutex_);
        for (auto const& entry : listeners_)
            entry.second->deactivate();
        listeners.swap(listeners_);
        invalidate_snapshot_locked_();
    }
    for (auto const& entry : listeners)
        entry.second->disconnect();
}

[[nodiscard]] std::expected<void, StarException> ListenerGroup::trigger() {
    std::lock_guard dispatchLock(dispatchMutex_);
    Snapshot transient;
    std::shared_ptr<Snapshot const> cached;
    std::span<Snapshot::value_type const> registrations;
    {
        std::lock_guard registryLock(mutex_);
        if (snapshot_ && std::ranges::none_of(*snapshot_, [](auto const& registration) {
                return registration->prunable();
            })) {
            cached = snapshot_;
        } else {
            snapshot_.reset();
            transient.reserve(listeners_.size());
            for (auto it = listeners_.begin(); it != listeners_.end();) {
                if (it->second->prunable()) {
                    it = listeners_.erase(it);
                } else {
                    transient.push_back(it->second);
                    ++it;
                }
            }
            // A group that keeps changing uses only the transient vector. After an
            // unchanged dispatch, subsequent triggers share an immutable snapshot.
            if (cacheNextSnapshot_ && !transient.empty())
                cached = snapshot_ = std::make_shared<Snapshot const>(std::move(transient));
            else {
                cacheNextSnapshot_ = !transient.empty();
                registrations = transient;
            }
        }
        if (cached)
            registrations = *cached;
    }
    for (auto const& registration : registrations) {
        if (auto result = registration->invoke(); !result)
            return result;
    }
    return {};
}

}  // namespace Star
