module;

#include <benchmark/benchmark.h>

import std;
import star.format;
import star.root;

namespace Star {

struct PerformanceBenchmarkSession {
    Root& root;
    bool failed = false;

    void fail(benchmark::State& state, std::string_view message) {
        failed = true;
        state.SkipWithError(std::string(message).c_str());
    }

    void fail(benchmark::State& state, StarException const& error) {
        fail(state, std::string_view(error.what()));
    }
};

[[nodiscard]] std::expected<void, StarException>
register_collision_performance_benchmarks(PerformanceBenchmarkSession& session);
[[nodiscard]] std::expected<void, StarException>
register_lighting_performance_benchmarks(PerformanceBenchmarkSession& session);
[[nodiscard]] std::expected<void, StarException>
register_network_performance_benchmarks(PerformanceBenchmarkSession& session);
[[nodiscard]] std::expected<void, StarException>
register_liquid_performance_benchmarks(PerformanceBenchmarkSession& session);
[[nodiscard]] std::expected<void, StarException>
register_assets_performance_benchmarks(PerformanceBenchmarkSession& session);

}  // namespace Star

export module star.performance_benchmarks;

export namespace Star {
using ::Star::PerformanceBenchmarkSession;
using ::Star::register_assets_performance_benchmarks;
using ::Star::register_collision_performance_benchmarks;
using ::Star::register_lighting_performance_benchmarks;
using ::Star::register_liquid_performance_benchmarks;
using ::Star::register_network_performance_benchmarks;
}  // namespace Star
