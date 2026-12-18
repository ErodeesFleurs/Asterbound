import std;
import star.thread;
import star.format;
import star.thread_native;
import star.unique_function;
import star.string;
import star.logging;
import star.output_proxy;
import star.performance;

namespace Star {

// Leave identity installed through native thread exit (including its TLS
// destructors). The state remains alive until that thread has been joined.
static constinit thread_local std::optional<std::reference_wrapper<NativeThread const>>
    gCurrentWorker;

static bool is_current_worker(NativeThread const& thread) noexcept {
    return gCurrentWorker && std::addressof(gCurrentWorker->get()) == std::addressof(thread);
}

void NativeThread::run_worker() {
    gCurrentWorker = std::cref(*this);
    execute_(*this);
    phase_.store(Phase::Finished, std::memory_order_release);
}

std::expected<void, StarException> NativeThread::launch() {
    // Publish first: a short task may finish before creation returns. Only a
    // failed create (no worker) can roll this publication back.
    phase_.store(Phase::Running, std::memory_order_release);
    auto result = launch_native_();
    if (!result)
        phase_.store(Phase::Joined, std::memory_order_release);
    return result;
}

std::expected<bool, StarException> NativeThread::start() {
    // External start/join operations serialize; the worker itself must never
    // block on its joiner's lock, even while running its TLS destructors.
    if (is_current_worker(*this))
        return false;
    std::lock_guard lock(mutex_);
    if (!is_joined())
        return false;
    auto started = launch();
    if (!started)
        return std::unexpected(std::move(started.error()));
    return true;
}

std::expected<bool, StarException>
NativeThread::join(std::optional<std::reference_wrapper<Execute>> afterExit) {
    if (is_current_worker(*this))
        return std::unexpected(StarException("Cannot join the current thread"));
    std::lock_guard lock(mutex_);
    if (is_joined())
        return false;
    auto joined = join_native_();
    if (!joined)
        return std::unexpected(std::move(joined.error()));
    if (afterExit)
        afterExit->get()(*this);
    // Native exit, including the worker's final publication, precedes restart.
    phase_.store(Phase::Joined, std::memory_order_release);
    return true;
}

struct ThreadImpl final : NativeThread {
    ThreadImpl(Thread& owner, String const& name) : NativeThread(name, execute), owner(owner) {}

    static void execute(NativeThread& thread) {
        auto& worker = static_cast<ThreadImpl&>(thread);
        if (auto result = worker.owner.run(); !result) {
            // The reporter owns the original frames and starts even if nobody
            // is joining. Neither the worker nor its joiner resolves symbols.
            auto report =
                Thread::invoke("Thread diagnostic",
                               [name = thread.name, failure = ExceptionDiagnostic(result.error())]()
                                   -> std::expected<void, StarException> {
                                   report_failure(name, failure);
                                   return {};
                               });
            if (report)
                worker.report = std::move(*report);
            else
                report_failure(thread.name, std::move(result.error())
                                                .with_related(report.error(),
                                                              "Failed to start diagnostic thread"));
        }
    }

    static void report_failure(String const& name, ExceptionDiagnostic const& failure) {
        Performance::Span diagnostic(Performance::Metric::ThreadDiagnostic);
        EmergencyLog::error("Thread {} failed: {}", name, Star::output_exception(failure, true));
    }

    static void finish_report(NativeThread& thread) {
        // Retire the owned one-shot before permitting another run.
        static_cast<ThreadImpl&>(thread).report = {};
    }

    Thread& owner;
    ThreadFunction<void> report;
};

Thread::Thread(String const& name) : impl_(std::make_unique<ThreadImpl>(*this, name)) {}

Thread::~Thread() {
    if (!is_joined()) {
        EmergencyLog::error("Thread {} destroyed without joining", impl_->name);
        Star::fatal_error("Cannot destroy an unjoined thread", false);
    }
}

std::expected<bool, StarException> Thread::start() {
    return impl_->start();
}
std::expected<bool, StarException> Thread::join() {
    return impl_->join(std::ref(ThreadImpl::finish_report));
}
bool Thread::is_joined() const noexcept {
    return impl_->is_joined();
}
bool Thread::is_running() const noexcept {
    return impl_->is_running();
}
String Thread::name() const {
    return impl_->name;
}

struct ThreadFunctionImpl final : NativeThread {
    using TaskResult = std::expected<void, StarException>;
    using Task = UniqueFunction<TaskResult()>;

    ThreadFunctionImpl(Task&& function, String const& name)
        : NativeThread(name, execute),
          function(std::move(function)) {}

    static void execute(NativeThread& thread) {
        auto& task = static_cast<ThreadFunctionImpl&>(thread);
        task.result = task.function();
    }

    TaskResult finish() {
        auto joined = join(std::nullopt);
        if (!joined)
            return std::unexpected(std::move(joined.error()));
        if (!*joined)
            return {};
        // Only the join winner owns this result and callback. Join has released
        // its lock, and a reentrant finish observes Joined, never the task error.
        auto observed = std::move(result);
        function = nullptr;
        return observed;
    }

    void finish_and_report(std::string_view operation) {
        if (is_joined())
            return;
        auto observed = finish();
        if (!observed)
            EmergencyLog::error("Thread function {} failed during {}: {}", name, operation,
                                Star::output_exception(ExceptionDiagnostic(observed.error()),
                                                       true));
        if (!is_joined())
            Star::fatal_error("Cannot discard an unjoined thread function", false);
    }

    Task function;
    TaskResult result;
};

ThreadFunction<void>::ThreadFunction() = default;
ThreadFunction<void>::ThreadFunction(ThreadFunction&&) noexcept = default;

std::expected<ThreadFunction<void>, StarException>
ThreadFunction<void>::create_erased_(UniqueFunction<std::expected<void, StarException>()> function,
                                     String const& name) {
    ThreadFunction result;
    result.impl_ = std::make_shared<ThreadFunctionImpl>(std::move(function), name);
    auto started = result.impl_->launch();
    if (!started)
        return std::unexpected(std::move(started.error()));
    return result;
}

ThreadFunction<void>::~ThreadFunction() {
    // A retired capture may replace this handle while it is being destroyed.
    while (auto retired = std::move(impl_))
        retired->finish_and_report("destruction");
}

ThreadFunction<void>& ThreadFunction<void>::operator=(ThreadFunction&& other) {
    if (this != &other) {
        if (auto retired = std::exchange(impl_, std::move(other.impl_)))
            retired->finish_and_report("reassignment");
    }
    return *this;
}

std::expected<void, StarException> ThreadFunction<void>::finish() {
    if (is_finished())
        return {};
    // A capture's destructor may itself release or replace the handle. Pin the
    // existing allocation until all of the erased target has been destroyed.
    auto impl = impl_;
    return impl->finish();
}

bool ThreadFunction<void>::is_finished() const noexcept {
    return !impl_ || impl_->is_joined();
}
bool ThreadFunction<void>::is_running() const noexcept {
    return impl_ && impl_->is_running();
}
ThreadFunction<void>::operator bool() const noexcept {
    return !is_finished();
}
String ThreadFunction<void>::name() const {
    return impl_ ? impl_->name : String();
}

#ifdef STAR_SYSTEM_WINDOWS
void lock_with_diagnostics(std::unique_lock<std::mutex>& lock) {
    lock.lock();
}
void lock_with_diagnostics(std::unique_lock<std::recursive_mutex>& lock) {
    lock.lock();
}
#endif

void Thread::sleep_precise(std::uint64_t millis) {
    using namespace std::chrono;
    using namespace std::chrono_literals;

    // Bound both the native timeout and conversion to steady_clock ticks.
    constexpr auto CHUNK = 24h;
    constexpr auto CHUNK_MILLIS = duration_cast<milliseconds>(CHUNK).count();
    while (millis > CHUNK_MILLIS) {
        std::this_thread::sleep_for(CHUNK);
        millis -= CHUNK_MILLIS;
    }
    if (millis == 0)
        return;

    auto now = steady_clock::now();
    auto deadline = now + milliseconds(millis);
    do {
        auto remaining = deadline - now;
        if (remaining > 10ms)
            std::this_thread::sleep_for(remaining - 10ms);
        else
            sleep_tail_(remaining);
        now = steady_clock::now();
    } while (now < deadline);
}

void ReadersWriterMutex::lock_shared() {
    std::unique_lock locker(mutex_);
    if (writing_ || waitingWriters_) {
        ++waitingReaders_;
        readCond_.wait(locker, [&] { return !writing_ && !waitingWriters_; });
        --waitingReaders_;
    }
    readers_++;
}

bool ReadersWriterMutex::try_lock_shared() {
    std::lock_guard locker(mutex_);
    if (writing_ || waitingWriters_)
        return false;
    readers_++;
    return true;
}

void ReadersWriterMutex::unlock_shared() {
    std::lock_guard locker(mutex_);
    if (--readers_ == 0 && waitingWriters_)
        writeCond_.notify_one();
}

void ReadersWriterMutex::lock() {
    std::unique_lock locker(mutex_);
    if (readers_ || writing_) {
        ++waitingWriters_;
        writeCond_.wait(locker, [&] { return !readers_ && !writing_; });
        --waitingWriters_;
    }
    writing_ = true;
}

bool ReadersWriterMutex::try_lock() {
    std::lock_guard locker(mutex_);
    if (readers_ || writing_)
        return false;
    writing_ = true;
    return true;
}

void ReadersWriterMutex::unlock() {
    std::lock_guard locker(mutex_);
    writing_ = false;
    if (waitingWriters_)
        writeCond_.notify_one();
    else if (waitingReaders_)
        readCond_.notify_all();
}

}  // namespace Star
