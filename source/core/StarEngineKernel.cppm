module;
import std;
import star.format;
import star.logging;
import star.worker_pool;

namespace Star {

// A narrow infrastructure scope borrowed from the owning runtime. The kernel
// does not own its services yet; it centralizes the lifetime and worker
// boundary that future domain runtimes will consume.
class EngineKernel final {
public:
    EngineKernel(Logger& logger, WorkerPool& workers) : logger_(logger), workers_(workers) {}

    EngineKernel(EngineKernel const&) = delete;
    EngineKernel& operator=(EngineKernel const&) = delete;
    EngineKernel(EngineKernel&&) = delete;
    EngineKernel& operator=(EngineKernel&&) = delete;

    Logger& logger() const noexcept {
        return logger_;
    }

    WorkerPool& workers() const noexcept {
        return workers_;
    }

    [[nodiscard]] std::expected<void, StarException> start_workers(unsigned threadCount) {
        std::lock_guard lock(lifecycleMutex_);
        if (workersStarted_)
            return {};
        auto started = workers_.start(threadCount);
        if (!started)
            return std::unexpected(std::move(started.error()));
        workersStarted_ = true;
        return {};
    }

    [[nodiscard]] std::expected<void, StarException> finish_workers() {
        std::lock_guard lock(lifecycleMutex_);
        if (!workersStarted_)
            return {};
        auto finished = workers_.finish();
        if (finished)
            workersStarted_ = false;
        return finished;
    }

    bool workers_started() const noexcept {
        std::lock_guard lock(lifecycleMutex_);
        return workersStarted_;
    }
private:
    Logger& logger_;
    WorkerPool& workers_;
    mutable std::mutex lifecycleMutex_;
    bool workersStarted_ = false;
};

}  // namespace Star

export module star.engine_kernel;

export namespace Star {
using ::Star::EngineKernel;
}  // namespace Star
