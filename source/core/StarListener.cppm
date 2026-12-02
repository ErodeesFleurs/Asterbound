module;
import std;
import star.format;
import star.unique_function;

namespace Star {

class Listener {
public:
    virtual ~Listener();
    [[nodiscard]] virtual std::expected<void, StarException> trigger() = 0;
};

class CallbackListener : public Listener {
    using Callback = UniqueFunction<std::expected<void, StarException>()>;
public:
    template <typename Function>
    requires std::constructible_from<Callback, Function&&>
    explicit CallbackListener(Function&& callback) : callback_(std::forward<Function>(callback)) {}

    // An empty std::function is invocable by type, but has no target.
    explicit CallbackListener(std::function<std::expected<void, StarException>()> callback);
protected:
    [[nodiscard]] std::expected<void, StarException> trigger() override;
private:
    Callback callback_;
};

class TrackerListener : public Listener {
public:
    [[nodiscard]] bool consume() noexcept;
protected:
    [[nodiscard]] std::expected<void, StarException> trigger() override;
private:
    std::atomic<bool> triggered_{false};
};

struct ListenerRegistration;

// Scoped cancellation. Disconnect prevents subsequent invocations and waits for
// a callback already in progress, except when called by that callback itself.
// Duplicate registrations share cancellation, identified by shared owner identity.
class ListenerSubscription {
public:
    ListenerSubscription() = default;
    ListenerSubscription(ListenerSubscription const&) = delete;
    ListenerSubscription& operator=(ListenerSubscription const&) = delete;
    ListenerSubscription(ListenerSubscription&& other) noexcept;
    ListenerSubscription& operator=(ListenerSubscription&& other) noexcept;
    ~ListenerSubscription();

    void disconnect();
private:
    friend class ListenerGroup;
    explicit ListenerSubscription(std::shared_ptr<ListenerRegistration> registration);
    std::shared_ptr<ListenerRegistration> registration_;
};

class ListenerGroup {
public:
    ~ListenerGroup();
    [[nodiscard]] ListenerSubscription subscribe(std::weak_ptr<Listener> listener);
    void prune();
    void clear();

    [[nodiscard]] std::expected<void, StarException> trigger();
private:
    using Snapshot = std::vector<std::shared_ptr<ListenerRegistration>>;

    void invalidate_snapshot_locked_();

    // Registry access never invokes callbacks. Dispatch is serial within a group,
    // but permits a callback to trigger that same group recursively.
    std::mutex mutex_;
    std::recursive_mutex dispatchMutex_;
    // An inactive registration may still be running when its owner re-subscribes.
    std::multimap<std::weak_ptr<Listener>, std::shared_ptr<ListenerRegistration>,
                  std::owner_less<std::weak_ptr<Listener>>>
        listeners_;
    std::shared_ptr<Snapshot const> snapshot_;
    bool cacheNextSnapshot_ = false;
};

inline bool TrackerListener::consume() noexcept {
    return triggered_.load() && triggered_.exchange(false);
}

[[nodiscard]] inline std::expected<void, StarException> TrackerListener::trigger() {
    triggered_ = true;
    return {};
}

}  // namespace Star

export module star.listener;

export namespace Star {
using ::Star::Listener;
using ::Star::CallbackListener;
using ::Star::TrackerListener;
using ::Star::ListenerSubscription;
using ::Star::ListenerGroup;
}  // namespace Star
