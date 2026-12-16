module;
import star.execution;
import star.logging;

namespace Star {

class EngineKernel final {
public:
    EngineKernel(Logger& logger, ExecutionRuntime& execution)
        : logger_(logger),
          execution_(execution) {}
    EngineKernel(EngineKernel const&) = delete;
    EngineKernel& operator=(EngineKernel const&) = delete;

    Logger& logger() const noexcept {
        return logger_;
    }
    ExecutionRuntime& execution() const noexcept {
        return execution_;
    }
private:
    Logger& logger_;
    ExecutionRuntime& execution_;
};

}  // namespace Star

export module star.engine_kernel;
export namespace Star {
using ::Star::EngineKernel;
}  // namespace Star
