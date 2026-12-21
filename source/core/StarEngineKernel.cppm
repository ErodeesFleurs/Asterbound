module;
import std;
import star.string;
import star.execution;
import star.logging;

namespace Star {

class EngineKernel final {
public:
    explicit EngineKernel(String name, unsigned threads = std::thread::hardware_concurrency())
        : execution_(std::move(name), threads) {}
    EngineKernel(EngineKernel const&) = delete;
    EngineKernel& operator=(EngineKernel const&) = delete;

    Logger& logger() & noexcept {
        return logger_;
    }
    ExecutionRuntime& execution() & noexcept {
        return execution_;
    }
private:
    // Worker cleanup can still emit diagnostics during the final drain.
    Logger logger_;
    ExecutionRuntime execution_;
};

}  // namespace Star

export module star.engine_kernel;
export namespace Star {
using ::Star::EngineKernel;
}  // namespace Star
