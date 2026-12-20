module;

#include <benchmark/benchmark.h>

import std;
import star.format;
import star.performance_benchmarks;

namespace Star {

[[nodiscard]] std::expected<void, StarException>
register_stress_save_benchmarks(PerformanceBenchmarkSession& session);
[[nodiscard]] std::expected<void, StarException>
register_stress_network_benchmarks(PerformanceBenchmarkSession& session);
[[nodiscard]] std::expected<void, StarException>
register_stress_liquid_benchmarks(PerformanceBenchmarkSession& session);

}  // namespace Star

export module star.stress_benchmarks;

export namespace Star {
using ::Star::register_stress_liquid_benchmarks;
using ::Star::register_stress_network_benchmarks;
using ::Star::register_stress_save_benchmarks;
}  // namespace Star
