module;
import std;
import star.format;
import star.string;
import star.unique_function;
import star.worker_pool;

namespace Star {

class ExecutionRuntime;
class ExecutionScope;

// Borrowed CPU execution domain, not a fixed OS thread. A cooperative drain
// also runs jobs on the finishing thread. Never use this for SDL or GPU work.
class WorkerScheduler final {
public:
    // Borrow an existing running pool. Do not restart it while borrowed.
    [[nodiscard]] static std::expected<WorkerScheduler, StarException> from(WorkerPool& pool);
    bool is_current() const noexcept {
        return pool_.is_worker_thread();
    }
    bool operator==(WorkerScheduler const& other) const noexcept {
        return std::addressof(pool_) == std::addressof(other.pool_);
    }
private:
    friend class ExecutionRuntime;
    friend class ExecutionScope;
    explicit WorkerScheduler(WorkerPool& pool) : pool_(pool) {}
    void enqueue_(UniqueFunction<void(std::optional<StarException>)> work) const {
        pool_.queue_work_(std::move(work));
    }
    WorkerPool& pool_;
};

// Owns a lazily started pool. Borrowers must retire before this runtime dies.
// Shutdown is terminal: a stale scheduler cannot enqueue into a new generation.
class ExecutionRuntime final {
public:
    explicit ExecutionRuntime(String name, unsigned threads = std::thread::hardware_concurrency());
    ~ExecutionRuntime();
    [[nodiscard]] std::expected<WorkerScheduler, StarException> scheduler() &;
    [[nodiscard]] std::expected<std::reference_wrapper<WorkerPool>, StarException> workers() &;
    [[nodiscard]] std::expected<void, StarException> finish();
private:
    enum class Phase { Cold, Running, Draining, Finished };
    WorkerPool pool_;
    unsigned const threads_;
    std::mutex mutex_;
    Phase phase_ = Phase::Cold;
};

// Cancellation before invocation skips work. Once running, work explicitly
// acknowledges cancellation; a late stop cannot erase a committed value/error.
enum class ExecutionStatus { Succeeded, Stopped };
using ExecutionResult = std::expected<ExecutionStatus, StarException>;
using ExecutionWork = UniqueFunction<ExecutionResult(std::stop_token)>;

struct ExecutionTrace {
    std::uint64_t id;
    std::thread::id thread;
    std::chrono::nanoseconds queued;
    std::chrono::nanoseconds elapsed;
};
using ExecutionReceiver = UniqueFunction<void(ExecutionTrace const&, ExecutionResult const&)>;

struct ExecutionStats {
    std::uint64_t pending = 0;
    std::uint64_t succeeded = 0;
    std::uint64_t failed = 0;
    std::uint64_t stopped = 0;
    std::chrono::nanoseconds queued{};
    std::chrono::nanoseconds elapsed{};
};

// Owner-side lifetime boundary. Children inherit stop and admission from their
// ancestors. Joining closes admission, waits through receivers and capture
// destruction, and reports the first error in submission (not completion) order.
class ExecutionScope final {
public:
    explicit ExecutionScope(WorkerScheduler scheduler);
    ExecutionScope(ExecutionScope const&) = delete;
    ExecutionScope& operator=(ExecutionScope const&) = delete;
    ~ExecutionScope();

    [[nodiscard]] ExecutionScope child() const;
    // Receivers run inline at completion, including on the submitting thread
    // for rejection (id zero for closed scopes). They must not block on this pool.
    std::uint64_t submit(ExecutionWork work, ExecutionReceiver receiver = {}) const;
    void request_stop() const;
    [[nodiscard]] std::expected<void, StarException> join() const;
    [[nodiscard]] ExecutionStats stats() const;
private:
    struct State;
    explicit ExecutionScope(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

}  // namespace Star

export module star.execution;

export namespace Star {
using ::Star::ExecutionReceiver;
using ::Star::ExecutionResult;
using ::Star::ExecutionRuntime;
using ::Star::ExecutionScope;
using ::Star::ExecutionStats;
using ::Star::ExecutionStatus;
using ::Star::ExecutionTrace;
using ::Star::ExecutionWork;
using ::Star::WorkerScheduler;
}  // namespace Star
