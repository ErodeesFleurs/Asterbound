import std;
import star.unique_function;
import star.string;
import star.format;
import star.output_proxy;
import star.thread;
import star.worker_pool;
import star.performance;
import star.logging;

namespace Star {

bool WorkerPoolHandle::done() const {
    return state_->done();
}

std::expected<bool, StarException> WorkerPoolHandle::wait(unsigned millis) const {
    return state_->wait(millis);
}

std::expected<bool, StarException> WorkerPoolHandle::poll() const {
    return state_->wait(0);
}

std::expected<void, StarException> WorkerPoolHandle::finish() const {
    return state_->finish();
}

WorkerPoolHandle::WorkerPoolHandle(std::shared_ptr<CompletionState> state)
    : state_(std::move(state)) {}

namespace {

// A callback may drain another pool on this thread. Keep both identities
// until the inner scope ends; a single "current pool" would allow self-join.
class PoolCallbackScope {
    using Link = std::optional<std::reference_wrapper<PoolCallbackScope const>>;
    static inline thread_local constinit Link gActive;
    WorkerPool const& pool_;
    Link previous_;
public:
    explicit PoolCallbackScope(WorkerPool const& pool) noexcept : pool_(pool), previous_(gActive) {
        gActive = std::cref(*this);
    }
    PoolCallbackScope(PoolCallbackScope const&) = delete;
    PoolCallbackScope& operator=(PoolCallbackScope const&) = delete;
    ~PoolCallbackScope() {
        gActive = previous_;
    }

    static bool contains(WorkerPool const& pool) noexcept {
        for (auto scope = gActive; scope; scope = scope->get().previous_) {
            if (std::addressof(scope->get().pool_) == std::addressof(pool))
                return true;
        }
        return false;
    }
};

void log_pool_failure(String const& name, std::string_view operation, StarException const& error) {
    EmergencyLog::error("Worker pool {} {} failed: {}", name, operation,
                        Star::output_exception(ExceptionDiagnostic(error), true));
}

void record_failure(std::optional<StarException>& first, String const& name,
                    std::string_view operation, StarException&& error) {
    if (!first)
        first.emplace(std::move(error));
    else
        log_pool_failure(name, operation, error);
}

}  // namespace

WorkerPool::WorkerPool(String name) : name_(std::move(name)) {}

std::expected<std::unique_ptr<WorkerPool>, StarException> WorkerPool::create(String name,
                                                                             unsigned threadCount) {
    auto result = std::make_unique<WorkerPool>(std::move(name));
    auto started = result->start(threadCount);
    if (!started)
        return std::unexpected(std::move(started.error()));
    return result;
}

WorkerPool::~WorkerPool() {
    // A callback may already hold the lifecycle lock or be the worker another
    // thread is joining. Neither case can safely destroy this pool.
    if (is_worker_thread())
        Star::fatal_error("Cannot destroy a worker pool from one of its jobs", false);
    std::lock_guard lifecycleLock(lifecycleMutex_);
    auto result = stop_workers_();
    if (!result)
        log_pool_failure(name_, "destruction", result.error());
    if (!workerThreads_.empty())
        Star::fatal_error("Cannot destroy a worker pool with unjoined workers", false);
}

std::expected<void, StarException> WorkerPool::start(unsigned threadCount) {
    if (is_worker_thread())
        return std::unexpected(
            WorkerPoolException("Cannot reconfigure a worker pool from one of its jobs"));
    std::lock_guard lifecycleLock(lifecycleMutex_);
    if (threadCount == 0)
        return stop_workers_();

    if (!workerThreads_.empty()) {
        {
            std::lock_guard workLock(workMutex_);
            workerStopSource_.request_stop();
        }
        workCondition_.notify_all();
        auto joined = join_workers_();
        if (!joined)
            return joined;
    }

    std::optional<StarException> failure;
    {
        std::lock_guard workLock(workMutex_);
        workerStopSource_ = std::stop_source{};
        workerThreads_.reserve(threadCount);
        for (unsigned i = 0; i < threadCount; ++i) {
            auto worker = std::make_unique<WorkerThread>(*this, workerStopSource_.get_token());
            auto started = worker->start();
            if (!started) {
                failure.emplace(std::move(started.error()));
                break;
            }
            workerThreads_.push_back(std::move(worker));
        }
        acceptingWork_ = !failure;
        // No worker from a partially started generation may begin a queued job.
        if (failure)
            workerStopSource_.request_stop();
    }
    if (failure) {
        auto stopped = stop_workers_();
        if (!stopped)
            log_pool_failure(name_, "rollback", stopped.error());
        return std::unexpected(std::move(*failure));
    }
    return {};
}

std::expected<void, StarException> WorkerPool::stop() {
    if (is_worker_thread())
        return std::unexpected(
            WorkerPoolException("Cannot stop a worker pool from one of its jobs"));
    std::lock_guard lifecycleLock(lifecycleMutex_);
    return stop_workers_();
}

std::expected<void, StarException> WorkerPool::stop_workers_() {
    PoolCallbackScope callbacks(*this);
    std::deque<QueuedWork> cancelled;
    {
        std::lock_guard workLock(workMutex_);
        acceptingWork_ = false;
        workerStopSource_.request_stop();
        cancelled.swap(pendingWork_);
    }
    if (!workerThreads_.empty())
        workCondition_.notify_all();

    std::optional<StarException> failure;
    if (!cancelled.empty()) {
        std::optional<StarException> reason(
            WorkerPoolException("Worker pool stopped before work began"));
        do {
            auto result = cancelled.front()(reason);
            if (!result)
                record_failure(failure, name_, "cancellation", std::move(result.error()));
            cancelled.pop_front();
        } while (!cancelled.empty());
    }
    return join_workers_(std::move(failure));
}

std::expected<void, StarException>
WorkerPool::join_workers_(std::optional<StarException> workFailure) {
    std::optional<StarException> failure;
    if (!workerThreads_.empty()) {
        for (auto const& worker : workerThreads_) {
            auto result = worker->join();
            if (!result)
                record_failure(failure, name_, "join", std::move(result.error()));
        }
        std::lock_guard workLock(workMutex_);
        if (failure)
            std::erase_if(workerThreads_, [](std::unique_ptr<WorkerThread> const& worker) {
                return worker->is_joined();
            });
        else
            workerThreads_.clear();
    }
    if (failure) {
        if (workFailure)
            log_pool_failure(name_, "queued work", *workFailure);
        return std::unexpected(std::move(*failure));
    }
    if (workFailure)
        return std::unexpected(std::move(*workFailure));
    return {};
}

std::expected<void, StarException> WorkerPool::finish() {
    if (is_worker_thread())
        return std::unexpected(
            WorkerPoolException("Cannot finish a worker pool from one of its jobs"));
    std::lock_guard lifecycleLock(lifecycleMutex_);
    PoolCallbackScope callbacks(*this);
    std::optional<StarException> failure;
    auto execute = [&](QueuedWork& work) {
        auto result = work({});
        if (!result)
            record_failure(failure, name_, "completion", std::move(result.error()));
    };

    std::unique_lock workLock(workMutex_);
    acceptingWork_ = false;
    if (workerThreads_.empty()) {
        std::deque<QueuedWork> pending;
        pending.swap(pendingWork_);
        workLock.unlock();
        while (!pending.empty()) {
            execute(pending.front());
            pending.pop_front();
        }
    } else {
        // Leave the remaining queue available while the caller executes each job.
        while (!pendingWork_.empty()) {
            {
                auto work = take_work_();
                workLock.unlock();
                execute(work);
            }
            std::this_thread::yield();
            workLock.lock();
        }
        workerStopSource_.request_stop();
        workLock.unlock();
        workCondition_.notify_all();
    }
    return join_workers_(std::move(failure));
}

std::size_t WorkerPool::worker_count() const {
    std::lock_guard lock(workMutex_);
    return workerThreads_.size();
}

bool WorkerPool::is_worker_thread() const {
    return PoolCallbackScope::contains(*this);
}

bool WorkerPool::can_parallelize() const {
    // This is a scheduling hint, not a reservation against a concurrent stop.
    return !is_worker_thread() && worker_count() != 0;
}

WorkerPool::WorkerThread::WorkerThread(WorkerPool& parent, std::stop_token stopToken)
    : Thread(Star::format("WorkerThread for WorkerPool '{}'", parent.name_)),
      parent(parent),
      stopToken(std::move(stopToken)) {}

WorkerPool::QueuedWork WorkerPool::take_work_() {
    auto work = std::move(pendingWork_.front());
    pendingWork_.pop_front();
    return work;
}

std::expected<void, StarException> WorkerPool::WorkerThread::run() {
    PoolCallbackScope callbacks(parent);
    std::unique_lock workLock(parent.workMutex_);
    for (;;) {
        if (parent.pendingWork_.empty()) {
            auto const idle = Performance::enabled ? Performance::Clock::now()
                                                   : Performance::Clock::time_point{};
            parent.workCondition_.wait(workLock, [&] {
                return !parent.pendingWork_.empty() || stopToken.stop_requested();
            });
            if (Performance::enabled) {
                auto const awake = Performance::Clock::now();
                Performance::duration(Performance::Metric::WorkerIdle, idle, awake);
                if (!parent.pendingWork_.empty() && parent.published_ >= idle)
                    Performance::duration(Performance::Metric::Wake, parent.published_, awake);
            }
        }
        if (stopToken.stop_requested())
            return {};
        {
            auto work = parent.take_work_();
            ++parent.runningWorkers_;
            workLock.unlock();
            auto result = work({});
            if (!result) {
                std::lock_guard lock(parent.workMutex_);
                --parent.runningWorkers_;
                return std::unexpected(std::move(result.error()));
            }
        }
        workLock.lock();
        --parent.runningWorkers_;
    }
}

void WorkerPool::queue_work_(QueuedWork work) {
    std::unique_lock workLock(workMutex_);
    if (acceptingWork_) {
        // Running workers check the queue under this lock before sleeping.
        // Each previously queued job already reserved a wakeup or a busy lane.
        bool const notify = runningWorkers_ + pendingWork_.size() < workerThreads_.size();
        pendingWork_.push_back(std::move(work));
        if (notify && pendingWork_.size() == 1 && Performance::enabled) [[unlikely]]
            published_ = Performance::Clock::now();
        workLock.unlock();
        if (notify)
            workCondition_.notify_one();
    } else {
        workLock.unlock();
        PoolCallbackScope callbacks(*this);
        auto result = work(WorkerPoolException("Cannot submit work to a stopped worker pool"));
        if (!result)
            log_pool_failure(name_, "cancellation", result.error());
        work = nullptr;  // Release the queue owner before restoring the outer identity.
    }
}

}  // namespace Star
