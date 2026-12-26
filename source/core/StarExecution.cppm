module;
import std;
import star.format;
import star.string;
import star.unique_function;
import star.worker_pool;
import star.world_pressure;

namespace Star {

class ExecutionRuntime;
class ExecutionScope;

enum class ExecutionDomain { Cpu, Io, Background };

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

// Owner threads retain their queues and affinity. Admission happens before
// acquiring world/content locks, never inside a worker or a simulation stage.
class WorldBudget final : public WorldPressure {
    using Clock = std::chrono::steady_clock;
public:
    explicit WorldBudget(unsigned lanes) : lanes_(std::max(1u, lanes)) {}
    class Turn {
    public:
        Turn(WorldBudget& budget, bool foreground, std::stop_token stop);
        Turn(Turn const&) = delete;
        Turn& operator=(Turn const&) = delete;
        ~Turn();
        explicit operator bool() const {
            return admitted_;
        }
    private:
        WorldBudget& budget_;
        Clock::time_point start_;
        bool admitted_ = false;
    };

    std::size_t demand() const {
        return demand_.load(std::memory_order_relaxed);
    }
    // A joined wave can borrow spare lanes, never wait for one. A queued
    // owner has priority over the next wave, even on a different pool thread.
    class Helpers {
    public:
        Helpers(WorldBudget& budget, std::size_t requested);
        Helpers(Helpers const&) = delete;
        Helpers& operator=(Helpers const&) = delete;
        ~Helpers() {
            if (count_)
                retain(0);
        }
        std::size_t count() const {
            return count_;
        }
        void retain(std::size_t count);
    private:
        WorldBudget& budget_;
        std::size_t count_ = 0;
    };
    bool saturated() const {
        return demand() >= lanes_;
    }
private:
    void refill_(Clock::time_point now);
    unsigned const lanes_;
    std::atomic<std::size_t> demand_{0};
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::array<std::deque<std::uint64_t>, 2> queues_;
    std::uint64_t next_ = 0;
    unsigned running_ = 0;
    std::size_t borrowed_ = 0;
    unsigned streak_ = 0;
    Clock::time_point sampled_ = Clock::now();
    double credit_ = 0;
};

// Owns a lazily started pool. Borrowers must retire before this runtime dies.
// Shutdown is terminal: a stale scheduler cannot enqueue into a new generation.
class ExecutionRuntime final {
public:
    explicit ExecutionRuntime(String name, unsigned threads = std::thread::hardware_concurrency());
    ~ExecutionRuntime();
    WorldBudget& world_budget() & {
        return worldBudget_;
    }
    [[nodiscard]] std::expected<WorkerScheduler, StarException>
    scheduler(ExecutionDomain domain = ExecutionDomain::Cpu) &;
    [[nodiscard]] std::expected<std::reference_wrapper<WorkerPool>, StarException> workers() &;
    [[nodiscard]] std::expected<void, StarException> finish();
private:
    enum class Phase { Cold, Running, Draining, Finished };
    WorkerPool pool_;
    // Keep blocking IO and low-priority work out of the CPU worker budget.
    std::unique_ptr<WorkerPool> io_;
    std::unique_ptr<WorkerPool> background_;
    unsigned const threads_;
    WorldBudget worldBudget_;
    // Startup takes a pool lifecycle lock. Cooperative drain callbacks can
    // reenter this runtime while holding that lock, so never nest them.
    std::mutex mutex_;
    std::condition_variable started_;
    bool starting_ = false;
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
    struct State;
public:
    // Cold operations can outlive their owner. Lock admission at start, not
    // construction; an expired scope delivers stopped without touching its pool.
    class Submission {
    public:
        std::uint64_t submit(ExecutionWork work, ExecutionReceiver receiver = {},
                             std::stop_token stop = {}) const {
            return submit_(state_.lock(), std::move(work), std::move(receiver), std::move(stop));
        }
        bool operator==(Submission const& other) const noexcept {
            return !state_.owner_before(other.state_) && !other.state_.owner_before(state_);
        }
    private:
        friend class ExecutionScope;
        explicit Submission(std::shared_ptr<State> const& state) : state_(state) {}
        std::weak_ptr<State> state_;
    };

    explicit ExecutionScope(WorkerScheduler scheduler, std::stop_token parent = {});
    ExecutionScope(ExecutionScope const&) = delete;
    ExecutionScope& operator=(ExecutionScope const&) = delete;
    ~ExecutionScope();

    [[nodiscard]] ExecutionScope child() const;
    [[nodiscard]] Submission submission() const noexcept {
        return Submission(state_);
    }
    [[nodiscard]] std::stop_token stop_token() const noexcept;
    // Receivers run inline at completion, including on the submitting thread
    // for rejection (id zero for closed scopes). They must not block on this pool.
    std::uint64_t submit(ExecutionWork work, ExecutionReceiver receiver = {}) const;
    void request_stop() const;
    [[nodiscard]] std::expected<void, StarException> join() const;
    [[nodiscard]] std::expected<void, StarException> stop_and_join() const {
        request_stop();
        return join();
    }
    [[nodiscard]] ExecutionStats stats() const;
private:
    static std::uint64_t submit_(std::shared_ptr<State> state, ExecutionWork work,
                                 ExecutionReceiver receiver, std::stop_token stop = {});
    explicit ExecutionScope(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

}  // namespace Star

export module star.execution;

export namespace Star {
using ::Star::ExecutionDomain;
using ::Star::ExecutionReceiver;
using ::Star::ExecutionResult;
using ::Star::ExecutionRuntime;
using ::Star::WorldBudget;
using ::Star::ExecutionScope;
using ::Star::ExecutionStats;
using ::Star::ExecutionStatus;
using ::Star::ExecutionTrace;
using ::Star::ExecutionWork;
using ::Star::WorkerScheduler;
}  // namespace Star
