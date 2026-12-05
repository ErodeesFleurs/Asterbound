#include <benchmark/benchmark.h>
#include <cstdio>

import std;
import star.format;
import star.line;
import star.rect;
import star.benchmark_runner;
import star.vector;

namespace {
template <typename T>
concept line_benchmark_real = std::same_as<T, float> || std::same_as<T, double>;

constexpr std::size_t BATCH_SIZE = 64;
enum class IntersectionFamily {
    nonparallel_finite,
    nonparallel_infinite,
    parallel_mixed,
    collinear_mixed
};

struct IntersectionFixture {
    std::array<double, 8> endpoints;
    std::array<double, 2> point;
    double t;
    bool intersects;
    bool coincides;
    bool glances;
};

// Hand-solved geometries: all coordinates, parameters and transformed results
// are exact binary fractions. These are not a second intersection algorithm.
constexpr std::array<IntersectionFixture, 8> NONPARALLEL_FIXTURES{{
    {{0, 0, 8, 0, 2, -4, 2, 4}, {2, 0}, 0.25, true, false, false},
    {{0, 0, 8, 0, 12, -4, 12, 4}, {12, 0}, 1.5, false, false, false},
    {{0, 0, 8, 0, 8, 0, 8, 4}, {8, 0}, 1, true, false, true},
    {{0, 0, 8, 0, 0, -4, 0, 4}, {0, 0}, 0, true, false, true},
    {{0, 0, 8, 8, 0, 8, 8, 0}, {4, 4}, 0.5, true, false, false},
    {{8, 0, 0, 8, 0, 0, 8, 8}, {4, 4}, 0.5, true, false, false},
    {{0, 0, 8, 0, 4, 4, 4, 8}, {4, 0}, 0.5, false, false, false},
    {{0, 0, 0, 8, -4, 4, 4, 4}, {0, 4}, 0.5, true, false, false},
}};
constexpr std::array<IntersectionFixture, 4> PARALLEL_FIXTURES{{
    {{0, 0, 8, 0, 0, 4, 8, 4}, {0, 0}, 0, false, false, false},
    {{0, 0, 0, 8, 4, 0, 4, 8}, {0, 0}, 0, false, false, false},
    {{0, 0, 8, 8, 0, 4, 8, 12}, {0, 0}, 0, false, false, false},
    {{0, 8, 8, 0, 0, 12, 8, 4}, {0, 0}, 0, false, false, false},
}};
constexpr std::array<IntersectionFixture, 8> COLLINEAR_FIXTURES{{
    {{0, 0, 8, 0, 4, 0, 12, 0}, {4, 0}, 0.5, true, true, true},
    {{0, 0, 8, 0, 12, 0, 16, 0}, {0, 0}, 1.5, false, true, false},
    {{0, 0, 8, 0, -4, 0, 4, 0}, {0, 0}, 0, true, true, true},
    {{0, 0, 8, 0, -8, 0, -4, 0}, {0, 0}, -0.5, false, true, false},
    {{0, 0, 0, 8, 0, 4, 0, 12}, {0, 4}, 0.5, true, true, true},
    {{0, 0, 0, 8, 0, 12, 0, 16}, {0, 0}, 1.5, false, true, false},
    {{0, 0, 8, 8, 4, 4, 12, 12}, {4, 4}, 0.5, true, true, true},
    {{0, 0, 8, 8, 12, 12, 16, 16}, {0, 0}, 1.5, false, true, false},
}};

struct DistanceFixture {
    std::array<double, 6> coordinates;
    double finite;
    double infinite;
};
constexpr std::array<DistanceFixture, 8> DISTANCE_FIXTURES{{
    {{0, 0, 8, 0, 4, 3}, 3, 3},
    {{0, 0, 8, 0, -4, 3}, 5, 3},
    {{0, 0, 8, 0, 12, -3}, 5, 3},
    {{0, 0, 0, 8, 3, 4}, 3, 3},
    {{0, 0, 0, 8, -3, -4}, 5, 3},
    {{0, 0, 0, 8, 3, 12}, 5, 3},
    {{0, 0, 6, 8, -4, 3}, 5, 5},
    {{0, 0, 6, 8, -1, 7}, 5, 5},
}};

struct Fingerprint {
    std::uint64_t value = 14695981039346656037ull;

    void add(bool bit) {
        value = (value ^ static_cast<unsigned char>(bit)) * 1099511628211ull;
    }

    template <line_benchmark_real T>
    void add(T number) {
        using BitsType = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
        // Signed zero is not distinguished by the mathematical result contract.
        auto bits = std::bit_cast<BitsType>(number == T(0) ? T(0) : number);
        for (std::size_t i = 0; i < sizeof(T); ++i) {
            value = (value ^ static_cast<unsigned char>(bits & 255)) * 1099511628211ull;
            bits >>= 8;
        }
    }
};

template <line_benchmark_real T>
struct ExpectedIntersection {
    std::array<T, 2> point;
    T t;
    bool intersects;
    bool coincides;
    bool glances;
};

template <line_benchmark_real T>
void add_result(Fingerprint& hash, ExpectedIntersection<T> const& result) {
    hash.add(result.intersects);
    hash.add(result.point[0]);
    hash.add(result.point[1]);
    hash.add(result.t);
    hash.add(result.coincides);
    hash.add(result.glances);
}

bool require(benchmark::State& state, bool condition) {
    if (!condition)
        state.SkipWithError("complete result differs from independently solved line fixtures");
    return condition;
}

void label(benchmark::State& state, Fingerprint input, Fingerprint output,
           std::string_view detail) {
    state.SetLabel(std::format("fixture-fnv1a={:016x}; complete-result-fnv1a={:016x}; batch={}; {}",
                               input.value, output.value, BATCH_SIZE, detail));
}

template <line_benchmark_real T>
T scale(std::size_t index) {
    return T(1u << (index % 4)) * T(0.5);
}

template <line_benchmark_real T>
T translation(std::size_t index, std::size_t axis) {
    return T(static_cast<int>((index / 4 + axis * 3) % 11) - 5) * T(0.25);
}

template <IntersectionFamily family>
constexpr auto const& fixtures() {
    if constexpr (family == IntersectionFamily::parallel_mixed)
        return PARALLEL_FIXTURES;
    else if constexpr (family == IntersectionFamily::collinear_mixed)
        return COLLINEAR_FIXTURES;
    else
        return NONPARALLEL_FIXTURES;
}

template <line_benchmark_real T, IntersectionFamily family, bool full>
void measure_intersection(benchmark::State& state) {
    using LineType = Star::Line<T, 2>;
    using VectorType = Star::Vector<T, 2>;
    using result_type = std::conditional_t<full, typename LineType::IntersectResult, bool>;
    std::array<LineType, BATCH_SIZE> first;
    std::array<LineType, BATCH_SIZE> second;
    std::array<bool, BATCH_SIZE> infinite;
    std::array<ExpectedIntersection<T>, BATCH_SIZE> expected;
    std::array<result_type, BATCH_SIZE> output;
    Fingerprint inputHash;
    auto const& table = fixtures<family>();
    for (std::size_t i = 0; i < BATCH_SIZE; ++i) {
        auto const& fixture = table[i % table.size()];
        std::array<T, 8> coordinates;
        for (std::size_t j = 0; j < coordinates.size(); ++j) {
            coordinates[j] = T(fixture.endpoints[j]) * scale<T>(i) + translation<T>(i, j % 2);
            inputHash.add(coordinates[j]);
        }
        first[i] = LineType(VectorType(coordinates[0], coordinates[1]),
                            VectorType(coordinates[2], coordinates[3]));
        second[i] = LineType(VectorType(coordinates[4], coordinates[5]),
                             VectorType(coordinates[6], coordinates[7]));
        if constexpr (family == IntersectionFamily::nonparallel_finite)
            infinite[i] = false;
        else if constexpr (family == IntersectionFamily::nonparallel_infinite)
            infinite[i] = true;
        else
            infinite[i] = (i / table.size()) % 2 != 0;
        inputHash.add(infinite[i]);
        auto& result = expected[i];
        result = {{T(fixture.point[0]) * scale<T>(i) + translation<T>(i, 0),
                   T(fixture.point[1]) * scale<T>(i) + translation<T>(i, 1)},
                  T(fixture.t),
                  fixture.intersects,
                  fixture.coincides,
                  fixture.glances};
        if constexpr (family == IntersectionFamily::nonparallel_infinite) {
            result.intersects = true;
            result.glances = false;
        } else if constexpr (family == IntersectionFamily::parallel_mixed) {
            result.point = {T(0), T(0)};
            result.t = std::numeric_limits<T>::max();
        } else if constexpr (family == IntersectionFamily::collinear_mixed) {
            if (infinite[i]) {
                result.intersects = true;
                result.glances = true;
                result.point.fill(-std::numeric_limits<T>::max());
            } else if (!result.intersects) {
                // The default-constructed point is zero for finite collinear misses.
                result.point = {T(0), T(0)};
            }
        }
    }
    auto evaluate = [&] {
        for (std::size_t i = 0; i < BATCH_SIZE; ++i) {
            if constexpr (full)
                output[i] = first[i].intersection(second[i], infinite[i]);
            else
                output[i] = first[i].intersects(second[i], infinite[i]);
        }
    };
    auto validate = [&] {
        for (std::size_t i = 0; i < BATCH_SIZE; ++i) {
            auto const& want = expected[i];
            if constexpr (full) {
                auto const& actual = output[i];
                if (actual.intersects != want.intersects || actual.point[0] != want.point[0] ||
                    actual.point[1] != want.point[1] || actual.t != want.t ||
                    actual.coincides != want.coincides || actual.glances != want.glances)
                    return require(state, false);
            } else if (output[i] != want.intersects) {
                return require(state, false);
            }
        }
        return true;
    };
    evaluate();
    if (!validate())
        return;
    Fingerprint resultHash;
    for (std::size_t i = 0; i < BATCH_SIZE; ++i) {
        if constexpr (full) {
            auto const& result = output[i];
            add_result(resultHash, ExpectedIntersection<T>{{result.point[0], result.point[1]},
                                                           result.t,
                                                           result.intersects,
                                                           result.coincides,
                                                           result.glances});
        } else {
            resultHash.add(output[i]);
        }
    }
    label(state, inputHash, resultHash,
          full ? "all result fields checked; exact oracle"
               : "boolean result checked; exact oracle");
    for (auto _ : state) {
        (void)_;
        benchmark::DoNotOptimize(first.data());
        benchmark::DoNotOptimize(second.data());
        benchmark::DoNotOptimize(infinite.data());
        benchmark::ClobberMemory();
        evaluate();
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    if (!validate())
        return;
    state.SetItemsProcessed(state.iterations() * BATCH_SIZE);
}

template <line_benchmark_real T, bool infinite>
void measure_distance(benchmark::State& state) {
    using VectorType = Star::Vector<T, 2>;
    std::array<Star::Line<T, 2>, BATCH_SIZE> lines;
    std::array<VectorType, BATCH_SIZE> points;
    std::array<T, BATCH_SIZE> expected;
    std::array<T, BATCH_SIZE> output;
    Fingerprint inputHash;
    for (std::size_t i = 0; i < BATCH_SIZE; ++i) {
        auto const& fixture = DISTANCE_FIXTURES[i % DISTANCE_FIXTURES.size()];
        std::array<T, 6> coordinates;
        for (std::size_t j = 0; j < coordinates.size(); ++j) {
            coordinates[j] = T(fixture.coordinates[j]) * scale<T>(i) + translation<T>(i, j % 2);
            inputHash.add(coordinates[j]);
        }
        inputHash.add(infinite);
        lines[i] = Star::Line<T, 2>(VectorType(coordinates[0], coordinates[1]),
                                    VectorType(coordinates[2], coordinates[3]));
        points[i] = VectorType(coordinates[4], coordinates[5]);
        expected[i] = T(infinite ? fixture.infinite : fixture.finite) * scale<T>(i);
    }
    auto evaluate = [&] {
        for (std::size_t i = 0; i < BATCH_SIZE; ++i)
            output[i] = lines[i].distance_to(points[i], infinite);
    };
    auto validate = [&] { return require(state, output == expected); };
    evaluate();
    if (!validate())
        return;
    Fingerprint resultHash;
    for (auto result : output)
        resultHash.add(result);
    label(state, inputHash, resultHash, "nonzero lines; exact 3-4-5 distance oracle");
    for (auto _ : state) {
        (void)_;
        benchmark::DoNotOptimize(lines.data());
        benchmark::DoNotOptimize(points.data());
        benchmark::ClobberMemory();
        evaluate();
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    if (!validate())
        return;
    state.SetItemsProcessed(state.iterations() * BATCH_SIZE);
}

template <line_benchmark_real T, IntersectionFamily family>
void register_intersection(std::string_view type, std::string_view geometry) {
    benchmark::RegisterBenchmark(std::format("Line/{}/Intersection/{}", type, geometry).c_str(),
                                 measure_intersection<T, family, true>);
    benchmark::RegisterBenchmark(std::format("Line/{}/Intersects/{}", type, geometry).c_str(),
                                 measure_intersection<T, family, false>);
}

template <line_benchmark_real T>
void register_family(std::string_view type) {
    benchmark::RegisterBenchmark(std::format("Rect/{}/EdgeIntersection", type).c_str(),
                                 [](benchmark::State& state) {
                                     Star::Rect<T> box(0, 0, 8, 8);
                                     Star::Line<T, 2> line({-4, 4}, {12, 4});
                                     auto hit = box.edge_intersection(line);
                                     if (!require(state, hit.intersects && hit.t == T(0.25) &&
                                                             !hit.glances && !hit.coincides &&
                                                             hit.point == Star::Vector<T, 2>(0, 4)))
                                         return;
                                     for (auto _ : state) {
                                         benchmark::DoNotOptimize(box);
                                         benchmark::DoNotOptimize(line);
                                         auto result = box.edge_intersection(line);
                                         benchmark::DoNotOptimize(result);
                                     }
                                 });
    benchmark::RegisterBenchmark(std::format("Rect/{}/SubtractInterior", type).c_str(),
                                 [](benchmark::State& state) {
                                     Star::Rect<T> box(0, 0, 8, 8), cut(2, 2, 6, 6);
                                     auto pieces = box.subtract(cut);
                                     if (!require(state,
                                                  pieces.size() == 4 &&
                                                      pieces[0] == Star::Rect<T>(0, 0, 2, 8) &&
                                                      pieces[1] == Star::Rect<T>(6, 0, 8, 8) &&
                                                      pieces[2] == Star::Rect<T>(2, 0, 6, 2) &&
                                                      pieces[3] == Star::Rect<T>(2, 6, 6, 8)))
                                         return;
                                     for (auto _ : state) {
                                         benchmark::DoNotOptimize(box);
                                         benchmark::DoNotOptimize(cut);
                                         auto result = box.subtract(cut);
                                         benchmark::DoNotOptimize(result.data());
                                         benchmark::ClobberMemory();
                                     }
                                 });
    register_intersection<T, IntersectionFamily::nonparallel_finite>(type, "NonparallelFinite");
    register_intersection<T, IntersectionFamily::nonparallel_infinite>(type, "NonparallelInfinite");
    register_intersection<T, IntersectionFamily::parallel_mixed>(type, "ParallelFiniteInfinite");
    register_intersection<T,
                          IntersectionFamily::collinear_mixed>(type,
                                                               "PositiveCollinearFiniteInfinite");
    benchmark::RegisterBenchmark(std::format("Line/{}/Distance/Finite", type).c_str(),
                                 measure_distance<T, false>);
    benchmark::RegisterBenchmark(std::format("Line/{}/Distance/Infinite", type).c_str(),
                                 measure_distance<T, true>);
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int) {
        register_family<float>("Float");
        register_family<double>("Double");
        return 0;
    });
}
