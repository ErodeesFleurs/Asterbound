import std;
import star.execution;
import star.format;
import star.string;
import star.unique_function;
import star.worker_pool;

namespace Star {
namespace {
using Clock = std::chrono::steady_clock;
using Nanoseconds = std::chrono::nanoseconds;

// stop_callbacks run synchronously and can reenter the owner before the
// operation they are cancelling has finished. Never join from such a callback.
class StopContext {
    using Link = std::optional<std::reference_wrapper<StopContext const>>;
    static inline thread_local constinit Link gCurrent;
    WorkerScheduler scheduler_;
    Link previous_;
public:
    explicit StopContext(WorkerScheduler scheduler) : scheduler_(scheduler), previous_(gCurrent) {
        gCurrent = std::cref(*this);
    }
    ~StopContext() {
        gCurrent = previous_;
    }
    static bool contains(WorkerScheduler scheduler) {
        for (auto link = gCurrent; link; link = link->get().previous_) {
            if (link->get().scheduler_ == scheduler)
                return true;
        }
        return false;
    }
};

struct ForwardStop {
    std::stop_source source;
    void operator()() noexcept {
        source.request_stop();
    }
};
}  // namespace

std::expected<WorkerScheduler, StarException> WorkerScheduler::from(WorkerPool& pool) {
    if (!pool.worker_count())
        return std::unexpected(WorkerPoolException("A scope needs a running worker pool"));
    return WorkerScheduler(pool);
}

ExecutionRuntime::ExecutionRuntime(String name, unsigned threads)
    : pool_(std::move(name)),
      threads_(std::max(1u, threads)) {}

ExecutionRuntime::~ExecutionRuntime() {
    if (!finish())
        Star::fatal_error("Cannot retire execution runtime with outstanding workers", false);
}

std::expected<std::reference_wrapper<WorkerPool>, StarException> ExecutionRuntime::workers() & {
    std::lock_guard lock(mutex_);
    if (phase_ == Phase::Cold) {
        auto started = pool_.start(threads_);
        if (!started)
            return std::unexpected(std::move(started.error()));
        phase_ = Phase::Running;
    }
    if (phase_ != Phase::Running)
        return std::unexpected(WorkerPoolException("Execution runtime is shutting down"));
    return std::ref(pool_);
}

std::expected<WorkerScheduler, StarException> ExecutionRuntime::scheduler() & {
    auto pool = workers();
    if (!pool)
        return std::unexpected(std::move(pool.error()));
    return WorkerScheduler(pool->get());
}

std::expected<void, StarException> ExecutionRuntime::finish() {
    if (pool_.is_worker_thread() || StopContext::contains(WorkerScheduler(pool_)))
        return std::unexpected(WorkerPoolException("Cannot drain from an execution callback"));
    {
        std::lock_guard lock(mutex_);
        if (phase_ == Phase::Draining)
            return std::unexpected(WorkerPoolException("Execution runtime already draining"));
        if (phase_ == Phase::Finished)
            return {};
        phase_ = Phase::Draining;
    }
    // finish can invoke arbitrary work on this thread and join workers that
    // themselves try to acquire a scheduler. Do not hold the runtime lock.
    auto result = pool_.finish();
    std::lock_guard lock(mutex_);
    phase_ = Phase::Finished;
    return result;
}

struct ExecutionScope::State {
    struct Tree {
        std::mutex mutex;
        std::condition_variable idle;
        std::uint64_t nextId = 1;
    };

    explicit State(WorkerScheduler scheduler)
        : scheduler(scheduler),
          tree(std::make_shared<Tree>()) {}
    explicit State(std::shared_ptr<State> owner)
        : scheduler(owner->scheduler),
          tree(owner->tree),
          parent(std::move(owner)) {
        propagate.emplace(parent->stop.get_token(), ForwardStop{stop});
    }

    WorkerScheduler scheduler;
    std::shared_ptr<Tree> tree;
    std::shared_ptr<State> parent;
    std::stop_source stop;
    std::optional<std::stop_callback<ForwardStop>> propagate;
    bool closed = false;
    ExecutionStats stats;
    std::optional<std::pair<std::uint64_t, StarException>> failure;

    // One short critical section covers admission and accounting throughout
    // the tree. A parent cannot miss work admitted concurrently by a child.
    template <typename Visit>
    void ancestors(Visit visit) {
        auto cursor = std::ref(*this);
        for (;;) {
            auto& node = cursor.get();
            visit(node);
            if (!node.parent)
                break;
            cursor = std::ref(*node.parent);
        }
    }

    std::uint64_t admit() {
        std::lock_guard lock(tree->mutex);
        bool accepting = true;
        ancestors([&](State& node) { accepting &= !node.closed && !node.stop.stop_requested(); });
        if (!accepting)
            return 0;
        ancestors([](State& node) { ++node.stats.pending; });
        return tree->nextId++;
    }

    void complete(ExecutionTrace const& trace, ExecutionResult const& result) {
        std::lock_guard lock(tree->mutex);
        bool wake = false;
        ancestors([&](State& node) {
            auto& counters = node.stats;
            counters.queued += trace.queued;
            counters.elapsed += trace.elapsed;
            if (!result) {
                ++counters.failed;
                if (!node.failure || trace.id < node.failure->first)
                    node.failure.emplace(trace.id, result.error());
            } else if (*result == ExecutionStatus::Stopped) {
                ++counters.stopped;
            } else {
                ++counters.succeeded;
            }
            wake |= --counters.pending == 0 && node.closed;
        });
        if (wake)
            tree->idle.notify_all();
    }
};

ExecutionScope::ExecutionScope(WorkerScheduler scheduler)
    : state_(std::make_shared<State>(scheduler)) {}

ExecutionScope::ExecutionScope(std::shared_ptr<State> state) : state_(std::move(state)) {}

ExecutionScope ExecutionScope::child() const {
    return ExecutionScope(std::make_shared<State>(state_));
}

ExecutionScope::~ExecutionScope() {
    {
        std::lock_guard lock(state_->tree->mutex);
        state_->closed = true;
        if (!state_->stats.pending)
            return;
    }
    request_stop();
    if (state_->scheduler.is_current() || StopContext::contains(state_->scheduler))
        Star::fatal_error("Cannot destroy a busy scope from an execution callback", false);
    (void)join();
}

std::uint64_t ExecutionScope::submit(ExecutionWork work, ExecutionReceiver receiver) const {
    auto const id = state_->admit();
    if (!id) {
        if (receiver)
            (void)receiver({0, std::this_thread::get_id(), {}, {}}, ExecutionStatus::Stopped);
        return 0;
    }
    state_->scheduler.enqueue_(
        [state = state_, id, submitted = Clock::now(), work = std::move(work),
         receiver = std::move(receiver)](std::optional<StarException> rejected) mutable {
            auto const started = Clock::now();
            ExecutionResult result = ExecutionStatus::Stopped;
            if (!rejected && !state->stop.stop_requested())
                result = work(state->stop.get_token());
            ExecutionTrace trace{id, std::this_thread::get_id(),
                                 std::chrono::duration_cast<Nanoseconds>(started - submitted),
                                 std::chrono::duration_cast<Nanoseconds>(Clock::now() - started)};
            if (receiver)
                (void)receiver(trace, result);
            receiver = nullptr;
            work = nullptr;
            state->complete(trace, result);
        });
    return id;
}

void ExecutionScope::request_stop() const {
    auto state = state_;
    StopContext context(state->scheduler);
    state->stop.request_stop();
}

std::expected<void, StarException> ExecutionScope::join() const {
    std::unique_lock lock(state_->tree->mutex);
    if (state_->stats.pending &&
        (state_->scheduler.is_current() || StopContext::contains(state_->scheduler)))
        return std::unexpected(WorkerPoolException("Cannot join a busy scope from a callback"));
    state_->closed = true;
    state_->tree->idle.wait(lock, [&] { return !state_->stats.pending; });
    if (state_->failure)
        return std::unexpected(state_->failure->second);
    return {};
}

ExecutionStats ExecutionScope::stats() const {
    std::lock_guard lock(state_->tree->mutex);
    return state_->stats;
}

}  // namespace Star
