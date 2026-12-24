module;

#include <benchmark/benchmark.h>

import std;
import star.format;
import star.performance_benchmarks;
import star.rect;
import star.root;
import star.world_server;

namespace Star {

struct StressScene {
    std::shared_ptr<WorldServer> world;
    RectI region;
    std::function<std::expected<std::size_t, StarException>()> validate;
    std::function<std::expected<void, StarException>()> beforeTick;

    [[nodiscard]] std::expected<void, StarException>
    place_floors(Root& root, int left, int width, int bottom, int pitch, unsigned rows);
};

[[nodiscard]] std::expected<void, StarException>
prepare_stress_building(StressScene& scene, Root& root, unsigned count, bool churn);
[[nodiscard]] std::expected<void, StarException>
prepare_stress_drops(StressScene& scene, Root& root, unsigned count);
[[nodiscard]] std::expected<void, StarException> prepare_stress_factory(StressScene& scene,
                                                                        Root& root, unsigned count);
[[nodiscard]] std::expected<void, StarException> prepare_stress_city(StressScene& scene,
                                                                     Root& root);

[[nodiscard]] std::expected<void, StarException>
register_stress_save_benchmarks(PerformanceBenchmarkSession& session);
[[nodiscard]] std::expected<void, StarException>
register_stress_network_benchmarks(PerformanceBenchmarkSession& session);
[[nodiscard]] std::expected<void, StarException>
register_stress_liquid_benchmarks(PerformanceBenchmarkSession& session);

}  // namespace Star

export module star.stress_benchmarks;

export namespace Star {
using ::Star::StressScene;
using ::Star::prepare_stress_building;
using ::Star::prepare_stress_drops;
using ::Star::prepare_stress_city;
using ::Star::prepare_stress_factory;
using ::Star::register_stress_liquid_benchmarks;
using ::Star::register_stress_network_benchmarks;
using ::Star::register_stress_save_benchmarks;
}  // namespace Star
