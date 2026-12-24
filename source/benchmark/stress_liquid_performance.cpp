#include <benchmark/benchmark.h>

import std;
import star.cellular_liquid;
import star.format;
import star.liquid_types;
import star.liquids_database;
import star.performance_benchmarks;
import star.rect;
import star.root;
import star.simulation_batches;
import star.stress_benchmarks;
import star.vector;

namespace Star {
struct LiquidActivationBenchmarkAccess {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start, boundary;
    Clock::duration reads{}, scan{}, index{};

    void begin_read() {
        boundary = Clock::now();
    }
    void end_read() {
        reads += Clock::now() - boundary;
    }
    void begin_index() {
        boundary = Clock::now();
        scan = boundary - start - reads;
    }
    void end_index() {
        index = Clock::now() - boundary;
    }

    auto run(LiquidCellEngine<LiquidId>& engine) {
        start = Clock::now();
        return engine.activate_(*this);
    }
};

namespace {

class StressLiquidBasin final : public CellularLiquidWorld<LiquidId> {
public:
    StressLiquidBasin(int width, int height)
        : width_(width),
          height_(height),
          cells_(static_cast<std::size_t>(width * height)) {}

    Vec2I unique_location(Vec2I const& position) const override {
        return {(position[0] % width_ + width_) % width_, position[1]};
    }

    std::expected<CellularLiquidCell<LiquidId>, StarException>
    cell(Vec2I const& position) const override {
        auto point = unique_location(position);
        if (point[1] < 0 || point[1] >= height_)
            return CellularLiquidCollisionCell{};
        return cells_[static_cast<std::size_t>(point[1] * width_ + point[0])];
    }

    std::expected<void, StarException>
    set_flow(Vec2I const& position, CellularLiquidFlowCell<LiquidId> const& flow) override {
        auto point = unique_location(position);
        if (point[1] < 0 || point[1] >= height_)
            return std::unexpected(StarException("Stress liquid basin wrote outside its bounds"));
        cells_[static_cast<std::size_t>(point[1] * width_ + point[0])] = flow;
        return {};
    }

    double mass() const {
        double result = 0.0;
        for (auto const& cell : cells_)
            result += cell.level;
        return result;
    }

    std::uint64_t digest() const {
        std::uint64_t hash = 1469598103934665603ULL;
        auto mix = [&](std::uint32_t value) { hash = (hash ^ value) * 1099511628211ULL; };
        for (auto const& cell : cells_) {
            mix(cell.liquid ? static_cast<std::uint32_t>(*cell.liquid) + 1 : 0);
            mix(std::bit_cast<std::uint32_t>(cell.level));
            mix(std::bit_cast<std::uint32_t>(cell.pressure));
        }
        return hash;
    }

    int width() const {
        return width_;
    }

    int height() const {
        return height_;
    }

    void fill(LiquidId water) {
        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                float const level = 0.75f + static_cast<float>((x * 13 + y * 7) % 9) / 32.0f;
                cells_[static_cast<std::size_t>(y * width_ + x)] = {water, level,
                                                                    static_cast<float>(height_ -
                                                                                       y)};
            }
        }
    }
private:
    int width_;
    int height_;
    std::vector<CellularLiquidFlowCell<LiquidId>> cells_;
};

// A generated empty sector still probes the full wrapped halo. Translating
// canonical coordinates by two periods keeps the same inputs and normalized
// read stream, but exercises direct hash membership outside the input grid.
class ColdLiquidBasin final : public CellularLiquidWorld<LiquidId> {
public:
    ColdLiquidBasin(int width, bool shifted) : mask_(width - 1), offset_(shifted ? 2 * width : 0) {}

    Vec2I unique_location(Vec2I const& point) const override {
        return {(point[0] & mask_) + offset_, point[1]};
    }

    std::expected<CellularLiquidCell<LiquidId>, StarException>
    cell(Vec2I const& point) const override {
        ++reads;
        digest = (digest ^ std::uint32_t(point[0] - offset_)) * 1099511628211ULL;
        digest = (digest ^ std::uint32_t(point[1])) * 1099511628211ULL;
        return CellularLiquidFlowCell<LiquidId>{};
    }

    std::expected<void, StarException> set_flow(Vec2I const&,
                                                CellularLiquidFlowCell<LiquidId> const&) override {
        return std::unexpected(StarException("Cold activation wrote a flow"));
    }

    mutable std::size_t reads = 0;
    mutable std::uint64_t digest = 1469598103934665603ULL;
private:
    int mask_;
    int offset_;
};

void benchmark_cold_activation(benchmark::State& state, PerformanceBenchmarkSession& session,
                               LiquidCellEngineParameters parameters, bool shifted,
                               bool profile = false) {
    auto const width = static_cast<int>(state.range(0));
    auto basin = std::make_shared<ColdLiquidBasin>(width, shifted);
    LiquidCellEngine<LiquidId> engine(43, parameters, basin);
    engine.visit_region(RectI(0, 0, width, width));
    LiquidActivationBenchmarkAccess phases;
    for (auto _ : state) {
        (void)_;
        auto activated = profile ? phases.run(engine) : engine.update();
        if (!activated) {
            session.fail(state, activated.error());
            return;
        }
    }
    if (basin->reads != std::size_t(width) * (width + 2) || engine.active_cells() != 0) {
        session.fail(state, "Cold liquid activation did not read exactly the wrapped empty basin");
        return;
    }
    if (profile) {
        using Milliseconds = std::chrono::duration<double, std::milli>;
        state.counters["scan_ms"] = Milliseconds(phases.scan).count();
        state.counters["read_ms"] = Milliseconds(phases.reads).count();
        state.counters["index_ms"] = Milliseconds(phases.index).count();
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(basin->reads));
    state.counters["reads"] = double(basin->reads);
    state.counters["digest_hi"] = double(basin->digest >> 32);
    state.counters["digest_lo"] = double(basin->digest & 0xffffffffull);
}

struct LiquidScenarioConfig {
    std::string_view name;
    int width;
    int height;
};

struct LiquidStressRun {
    LiquidStressRun(LiquidScenarioConfig const& scenario, LiquidCellEngineParameters parameters,
                    LiquidId water, SimulationBatches batches)
        : basin(std::make_shared<StressLiquidBasin>(scenario.width, scenario.height)),
          engine(0x5354524553534c51ULL, parameters, basin, batches) {
        basin->fill(water);
        engine.visit_region(RectI(0, 0, scenario.width, scenario.height));
    }

    std::expected<void, StarException> activate() {
        return engine.update();
    }

    std::shared_ptr<StressLiquidBasin> basin;
    LiquidCellEngine<LiquidId> engine;
};

std::uint64_t liquid_digest(StressLiquidBasin const& basin,
                            LiquidCellEngine<LiquidId> const& engine) {
    std::uint64_t hash = basin.digest();
    auto mix = [&](std::uint32_t value) { hash = (hash ^ value) * 1099511628211ULL; };
    for (int y = 0; y < basin.height(); ++y)
        for (int x = 0; x < basin.width(); ++x)
            mix(engine.is_active({x, y}) ? 1u : 0u);
    return hash;
}

}  // namespace

std::expected<void, StarException>
register_stress_liquid_benchmarks(PerformanceBenchmarkSession& session) {
    auto database = session.root.content().get<LiquidsDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto water = (*database)->liquid_id("water");
    if (!water)
        return std::unexpected(std::move(water.error()));
    auto parameters = (*database)->liquid_engine_parameters();
    parameters.minimumLiquidLevel = 0.0f;
    for (bool shifted : {false, true}) {
        benchmark::RegisterBenchmark(shifted ? "Stress/Liquid/ActivationShifted"
                                             : "Stress/Liquid/Activation",
                                     [&session, parameters, shifted](benchmark::State& state) {
                                         benchmark_cold_activation(state, session, parameters,
                                                                   shifted);
                                     })
            ->Arg(32)
            ->Arg(64)
            ->Arg(256)
            ->Arg(512)
            ->Iterations(1)
            ->UseRealTime()
            ->Unit(benchmark::kMillisecond);
    }
    benchmark::RegisterBenchmark("Stress/Liquid/ActivationPhases",
                                 [&session, parameters](benchmark::State& state) {
                                     benchmark_cold_activation(state, session, parameters, false,
                                                               true);
                                 })
        ->Arg(256)
        ->Arg(512)
        ->Iterations(1)
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    auto registerCase = [&](LiquidScenarioConfig scenario, SimulationBatches batches,
                            std::string const& name) {
        benchmark::
            RegisterBenchmark(name.c_str(),
                              [&session, scenario, parameters, water = *water,
                               batches](benchmark::State& state) {
                                  auto const cells =
                                      static_cast<std::size_t>(scenario.width * scenario.height);
                                  double massBefore = 0.0;
                                  double activeBefore = 0.0;
                                  double activeAfter = 0.0;
                                  std::uint64_t digest = 0;
                                  // Exclude lazy worker startup and compare the full production step
                                  // with an independent serial run at the same seed and dimensions.
                                  auto untimed = [&](SimulationBatches mode)
                                      -> std::expected<std::uint64_t, StarException> {
                                      LiquidStressRun run(scenario, parameters, water, mode);
                                      if (auto activated = run.activate(); !activated)
                                          return std::unexpected(std::move(activated.error()));
                                      if (auto updated = run.engine.update(); !updated)
                                          return std::unexpected(std::move(updated.error()));
                                      return liquid_digest(*run.basin, run.engine);
                                  };
                                  auto reference = untimed({});
                                  if (!reference) {
                                      session.fail(state, reference.error());
                                      return;
                                  }
                                  if (batches.parallel(cells, 1)) {
                                      auto warmup = untimed(batches);
                                      if (!warmup) {
                                          session.fail(state, warmup.error());
                                          return;
                                      }
                                      if (*warmup != *reference) {
                                          session
                                              .fail(state,
                                                    "Liquid warmup differs from serial reference");
                                          return;
                                      }
                                  }
                                  for (auto _ : state) {
                                      (void)_;
                                      state.PauseTiming();
                                      LiquidStressRun run(scenario, parameters, water, batches);
                                      auto activated = run.activate();
                                      if (!activated) {
                                          state.ResumeTiming();
                                          session.fail(state, activated.error());
                                          break;
                                      }
                                      massBefore = run.basin->mass();
                                      activeBefore = double(run.engine.active_cells());
                                      state.ResumeTiming();
                                      auto updated = run.engine.update();
                                      benchmark::DoNotOptimize(updated.has_value());
                                      state.PauseTiming();
                                      if (!updated) {
                                          state.ResumeTiming();
                                          session.fail(state, updated.error());
                                          break;
                                      }
                                      auto const massAfter = run.basin->mass();
                                      activeAfter = double(run.engine.active_cells());
                                      if (activeBefore == 0.0 || activeAfter == 0.0 ||
                                          std::abs(massAfter - massBefore) >
                                              massBefore * 0.000001) {
                                          state.ResumeTiming();
                                          session.fail(state, "Scaled liquid stress lost mass or "
                                                              "active cells after one full step");
                                          break;
                                      }
                                      digest = liquid_digest(*run.basin, run.engine);
                                      state.ResumeTiming();
                                      if (digest != *reference) {
                                          session
                                              .fail(state,
                                                    "Liquid state differs from serial reference");
                                          break;
                                      }
                                  }
                                  state.SetItemsProcessed(state.iterations() * cells);
                                  state.counters["cells"] = double(cells);
                                  state.counters["active_before"] = activeBefore;
                                  state.counters["active_after"] = activeAfter;
                                  state.counters["mass_before"] = massBefore;
                                  state.counters["digest_hi"] = double(digest >> 32);
                                  state.counters["digest_lo"] = double(digest & 0xffffffffull);
                              })
                ->Iterations(1)
                ->UseRealTime()
                ->Unit(benchmark::kMillisecond);
    };
    for (auto scenario :
         {LiquidScenarioConfig{"4096", 64, 64}, LiquidScenarioConfig{"16384", 128, 128},
          LiquidScenarioConfig{"32768", 256, 128}, LiquidScenarioConfig{"65536", 256, 256},
          LiquidScenarioConfig{"262144", 512, 512}}) {
        registerCase(scenario, {}, Star::format("Stress/Liquid/Serial/{}", scenario.name));
        registerCase(scenario, session.root.simulation_batches(),
                     Star::format("Stress/Liquid/Cells/{}", scenario.name));
    }
    return {};
}

}  // namespace Star
