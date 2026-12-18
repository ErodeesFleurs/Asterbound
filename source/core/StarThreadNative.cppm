module;
import std;
import star.format;
import star.string;

namespace Star {

// Shared lifecycle policy; only launch_native_, join_native_ and their C ABI
// entry trampolines depend on the platform. The handle is never observed by
// queries or read by the worker.
class NativeThread {
public:
    using Execute = void(NativeThread&);

    // For a newly constructed, unpublished one-shot state, or under mutex_.
    [[nodiscard]] std::expected<void, StarException> launch();
    [[nodiscard]] std::expected<bool, StarException> start();
    // Only the successful native joiner can consume per-run state. The callback
    // runs under the lifecycle lock, before a restart can overwrite that state.
    [[nodiscard]] std::expected<bool, StarException>
    join(std::optional<std::reference_wrapper<Execute>> afterExit = {});
    bool is_joined() const noexcept {
        return phase_.load(std::memory_order_acquire) == Phase::Joined;
    }
    bool is_running() const noexcept {
        return phase_.load(std::memory_order_acquire) == Phase::Running;
    }
    void run_worker();
    String const name;
protected:
    NativeThread(String const& name, Execute& execute) : name(name), execute_(execute) {}
    ~NativeThread() = default;
private:
    enum class Phase : unsigned char { Joined, Running, Finished };
    static_assert(std::atomic<Phase>::is_always_lock_free);
    [[nodiscard]] std::expected<void, StarException> launch_native_();
    [[nodiscard]] std::expected<void, StarException> join_native_();

    Execute& execute_;
    std::atomic<Phase> phase_{Phase::Joined};
    std::mutex mutex_;
#ifdef STAR_SYSTEM_WINDOWS
    std::uintptr_t handle_{};
#else
    std::thread::native_handle_type handle_{};
#endif
};

}  // namespace Star

export module star.thread_native;
export namespace Star {
using ::Star::NativeThread;
}
