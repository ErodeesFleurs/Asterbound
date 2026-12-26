import std;
import star.execution;
import star.performance;
import star.format;
import star.string;
import star.unique_function;
import star.worker_pool;
import star.world_pressure;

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
    WorkerScheduler scheduler;
    std::stop_source source;
    void operator()() noexcept {
        StopContext context(scheduler);
        auto keepAlive = source;
        keepAlive.request_stop();
    }
};
}  // namespace

std::expected<WorkerScheduler, StarException> WorkerScheduler::from(WorkerPool& pool) {
    if (!pool.worker_count())
        return std::unexpected(WorkerPoolException("A scope needs a running worker pool"));
    return WorkerScheduler(pool);
}

// Budget owner-lane seconds, not simulation dt. Include blocking work: a
// stalled turn still occupies a lane. Cap both bursts and debt at one window.
void WorldBudget::refill_(Clock::time_point now) {
    auto elapsed = std::chrono::duration<double>(now - sampled_).count();
    credit_ = std::min(0.016 * lanes_, credit_ + elapsed * lanes_ * 0.9);
    sampled_ = now;
}

WorldBudget::Helpers::Helpers(WorldBudget& budget, std::size_t requested) : budget_(budget) {
    std::unique_lock lock(budget.mutex_, std::try_to_lock);
    if (!lock)
        return;
    auto worlds = budget.demand();
    auto occupied = worlds + budget.borrowed_;
    if (occupied >= budget.lanes_)
        return;
    auto spare = budget.lanes_ - occupied;
    auto share = worlds ? budget.lanes_ / worlds - 1 : spare;
    count_ = std::min({requested, spare, share});
    budget.borrowed_ += count_;
}

void WorldBudget::Helpers::retain(std::size_t count) {
    if (count >= count_)
        return;
    std::unique_lock lock(budget_.mutex_);
    budget_.borrowed_ -= count_ - count;
    count_ = count;
    bool waiting = budget_.running_ < budget_.demand();
    lock.unlock();
    if (waiting)
        budget_.wake_.notify_all();
}

WorldBudget::Turn::Turn(WorldBudget& budget, bool foreground, std::stop_token stop)
    : budget_(budget) {
    if (stop.stop_requested())
        return;
    auto before = Clock::now();
    std::unique_lock lock(budget.mutex_);
    auto const ticket = budget.next_++;
    auto& queue = budget.queues_[foreground ? 0 : 1];
    queue.push_back(ticket);
    budget.demand_.fetch_add(1, std::memory_order_relaxed);
    auto eligible = [&] {
        auto const& active = budget.queues_[0];
        auto const& idle = budget.queues_[1];
        bool preferActive = idle.empty() || (!active.empty() && budget.streak_ < 3);
        return budget.running_ + budget.borrowed_ < budget.lanes_ && foreground == preferActive &&
               queue.front() == ticket;
    };
    while (!stop.stop_requested()) {
        if (!budget.wake_.wait(lock, stop, eligible))
            break;
        auto now = Clock::now();
        budget.refill_(now);
        if (budget.credit_ >= 0) {
            if (stop.stop_requested())
                break;
            queue.pop_front();
            ++budget.running_;
            budget.streak_ = foreground && !budget.queues_[1].empty() ? budget.streak_ + 1 : 0;
            admitted_ = true;
            start_ = now;
            lock.unlock();
            budget.wake_.notify_all();
            using M = performance::Metric;
            if (performance::ENABLED) {
                performance::duration(M::WorldAdmission, before, now);
                performance::counter(M::WorldDemand, budget.demand());
                performance::counter(M::WorldIo, budget.pending_io());
                performance::counter(M::WorldMemory, budget.resident_bytes());
            }
            return;
        }
        auto delay = std::chrono::duration<double>(-budget.credit_ / (budget.lanes_ * 0.9));
        budget.wake_.wait_until(lock, stop, now + delay, [&] { return !eligible(); });
    }
    queue.erase(std::find(queue.begin(), queue.end(), ticket));
    budget.demand_.fetch_sub(1, std::memory_order_relaxed);
    lock.unlock();
    budget.wake_.notify_all();
}

WorldBudget::Turn::~Turn() {
    if (!admitted_)
        return;
    auto end = Clock::now();
    {
        std::lock_guard lock(budget_.mutex_);
        budget_.refill_(Clock::now());
        auto seconds = std::chrono::duration<double>(end - start_).count();
        budget_.credit_ = std::max(-0.016 * budget_.lanes_, budget_.credit_ - seconds);
        --budget_.running_;
        budget_.demand_.fetch_sub(1, std::memory_order_relaxed);
    }
    budget_.wake_.notify_all();
    performance::duration(performance::Metric::WorldTurn, start_, end);
}

ExecutionRuntime::ExecutionRuntime(String name, unsigned threads)
    : pool_(std::move(name)),
      threads_(std::max(1u, threads)),
      worldBudget_(threads_) {}

ExecutionRuntime::~ExecutionRuntime() {
    if (!finish())
        Star::fatal_error("Cannot retire execution runtime with outstanding workers", false);
}

std::expected<std::reference_wrapper<WorkerPool>, StarException> ExecutionRuntime::workers() & {
    std::unique_lock lock(mutex_);
    started_.wait(lock, [&] { return !starting_; });
    if (phase_ == Phase::Cold) {
        starting_ = true;
        lock.unlock();
        auto started = pool_.start(threads_);
        lock.lock();
        starting_ = false;
        started_.notify_all();
        if (!started)
            return std::unexpected(std::move(started.error()));
        phase_ = Phase::Running;
    }
    if (phase_ != Phase::Running)
        return std::unexpected(WorkerPoolException("Execution runtime is shutting down"));
    return std::ref(pool_);
}

std::expected<WorkerScheduler, StarException>
ExecutionRuntime::scheduler(ExecutionDomain domain) & {
    if (domain == ExecutionDomain::Cpu) {
        auto pool = workers();
        if (!pool)
            return std::unexpected(std::move(pool.error()));
        return WorkerScheduler(pool->get());
    }

    std::unique_lock lock(mutex_);
    started_.wait(lock, [&] { return !starting_; });
    if (phase_ == Phase::Draining || phase_ == Phase::Finished)
        return std::unexpected(WorkerPoolException("Execution runtime is shutting down"));
    bool const io = domain == ExecutionDomain::Io;
    auto& pool = io ? io_ : background_;
    if (!pool) {
        starting_ = true;
        lock.unlock();
        auto created =
            io ? WorkerPool::create("Blocking IO", 2) : WorkerPool::create("Background", 1);
        lock.lock();
        starting_ = false;
        started_.notify_all();
        if (!created)
            return std::unexpected(std::move(created.error()));
        pool = std::move(*created);
    }
    return WorkerScheduler(*pool);
}

std::expected<void, StarException> ExecutionRuntime::finish() {
    {
        std::unique_lock lock(mutex_);
        started_.wait(lock, [&] { return !starting_; });
        auto inCallback = [](WorkerPool& pool) {
            return pool.is_worker_thread() || StopContext::contains(WorkerScheduler(pool));
        };
        if (inCallback(pool_) || (io_ && inCallback(*io_)) ||
            (background_ && inCallback(*background_)))
            return std::unexpected(WorkerPoolException("Cannot drain from an execution callback"));
        if (phase_ == Phase::Draining)
            return std::unexpected(WorkerPoolException("Execution runtime already draining"));
        if (phase_ == Phase::Finished)
            return {};
        phase_ = Phase::Draining;
    }
    // finish can invoke arbitrary work on this thread and join workers that
    // themselves try to acquire a scheduler. Do not hold the runtime lock.
    auto result = pool_.finish();
    for (auto& optionalPool : {std::ref(io_), std::ref(background_)}) {
        if (auto& pool = optionalPool.get()) {
            if (auto finished = pool->finish(); !finished && result)
                result = std::unexpected(std::move(finished.error()));
        }
    }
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

    State(WorkerScheduler scheduler, std::stop_token token)
        : scheduler(scheduler),
          tree(std::make_shared<Tree>()) {
        if (token.stop_possible())
            propagate.emplace(token, ForwardStop{scheduler, stop});
    }
    explicit State(std::shared_ptr<State> owner)
        : scheduler(owner->scheduler),
          tree(owner->tree),
          parent(std::move(owner)) {
        propagate.emplace(parent->stop.get_token(), ForwardStop{scheduler, stop});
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

ExecutionScope::ExecutionScope(WorkerScheduler scheduler, std::stop_token parent)
    : state_(std::make_shared<State>(scheduler, std::move(parent))) {}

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

std::stop_token ExecutionScope::stop_token() const noexcept {
    return state_->stop.get_token();
}

std::uint64_t ExecutionScope::submit(ExecutionWork work, ExecutionReceiver receiver) const {
    return submit_(state_, std::move(work), std::move(receiver));
}

std::uint64_t ExecutionScope::submit_(std::shared_ptr<State> state, ExecutionWork work,
                                      ExecutionReceiver receiver, std::stop_token stop) {
    auto const id = state ? state->admit() : 0;
    if (!id) {
        if (receiver)
            (void)receiver({0, std::this_thread::get_id(), {}, {}}, ExecutionStatus::Stopped);
        return 0;
    }
    auto scheduler = state->scheduler;
    scheduler.enqueue_([state = std::move(state), id, submitted = Clock::now(),
                        stop = std::move(stop), work = std::move(work),
                        receiver =
                            std::move(receiver)](std::optional<StarException> rejected) mutable {
        auto const started = Clock::now();
        ExecutionResult result = ExecutionStatus::Stopped;
        if (!rejected && !state->stop.stop_requested() && !stop.stop_requested()) {
            if (!stop.stop_possible()) {
                result = work(state->stop.get_token());
            } else {
                // A receiver can stop this invocation, never its siblings.
                // Disconnect both callbacks before publishing the outcome.
                std::stop_source local;
                ForwardStop forward{state->scheduler, local};
                std::stop_callback scopeStop(state->stop.get_token(), forward);
                std::stop_callback receiverStop(stop, forward);
                if (!local.stop_requested())
                    result = work(local.get_token());
            }
        }
        ExecutionTrace trace{id, std::this_thread::get_id(),
                             std::chrono::duration_cast<Nanoseconds>(started - submitted),
                             std::chrono::duration_cast<Nanoseconds>(Clock::now() - started)};
        if (performance::ENABLED) {
            performance::duration(performance::Metric::Queue, submitted, started, id);
            performance::record({performance::Metric::Work, started, trace.elapsed.count(), id});
        }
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
    performance::Span span(performance::Metric::Join);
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
