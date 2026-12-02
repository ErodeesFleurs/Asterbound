#include <cstdio>
#include <benchmark/benchmark.h>

import std;
import star.format;
import star.benchmark_runner;
import star.vector;

namespace {

constexpr std::size_t BATCH_SIZE = 64;
enum class Operation {
    add,
    compound_add,
    subtract,
    piecewise_multiply,
    scalar_multiply,
    componentwise_chain,
    dot,
    magnitude,
    normalized,
    projection,
    transform,
    absolute,
    rotate,
    fly_repeated,
    fly_cached
};

template <std::floating_point T, std::size_t n, Operation kind>
using result_type = std::conditional_t<kind == Operation::dot || kind == Operation::magnitude, T,
                                       Star::Vector<T, n>>;

template <std::floating_point T, std::size_t n, Operation kind>
result_type<T, n, kind> evaluate(Star::Vector<T, n> const& a, Star::Vector<T, n> const& b) {
    if constexpr (kind == Operation::add) {
        return a + b;
    } else if constexpr (kind == Operation::compound_add) {
        auto result = a;
        result += b;
        return result;
    } else if constexpr (kind == Operation::subtract) {
        return a - b;
    } else if constexpr (kind == Operation::piecewise_multiply) {
        return a.piecewise_multiply(b);
    } else if constexpr (kind == Operation::scalar_multiply) {
        return a * T(1.25);
    } else if constexpr (kind == Operation::componentwise_chain) {
        return (a + b).piecewise_multiply(b) - a * T(0.5);
    } else if constexpr (kind == Operation::dot) {
        return a * b;
    } else if constexpr (kind == Operation::magnitude) {
        return a.magnitude();
    } else if constexpr (kind == Operation::normalized) {
        return a.normalized();
    } else if constexpr (kind == Operation::projection) {
        return a.project_onto(b);
    } else if constexpr (kind == Operation::transform) {
        return a.transformed([](T const& value) { return value * T(1.25) + T(0.5); });
    } else if constexpr (kind == Operation::absolute) {
        return a.abs();
    } else if constexpr (kind == Operation::rotate) {
        return a.rotate(T(0.375));
    } else if constexpr (kind == Operation::fly_repeated) {
        auto angleFactor = b.normalized() * a.normalized();
        auto speedAlongAngle = angleFactor * b.magnitude();
        return a.normalized() * std::fmin(T(32), speedAlongAngle + T(3.25) / T(1.75) * T(0.016));
    } else {
        auto direction = a.normalized();
        auto angleFactor = b.normalized() * direction;
        auto speedAlongAngle = angleFactor * b.magnitude();
        return direction * std::fmin(T(32), speedAlongAngle + T(3.25) / T(1.75) * T(0.016));
    }
}

template <std::floating_point T, std::size_t n, Operation kind>
std::array<T, n> expected_value(Star::Vector<T, n> const& a, Star::Vector<T, n> const& b) {
    T dot = 0;
    T aSquared = 0;
    T bSquared = 0;
    for (std::size_t j = 0; j < n; ++j) {
        dot += a[j] * b[j];
        aSquared += a[j] * a[j];
        bSquared += b[j] * b[j];
    }
    auto length = std::sqrt(aSquared);
    std::array<T, n> result{};
    for (std::size_t j = 0; j < n; ++j) {
        if constexpr (kind == Operation::add || kind == Operation::compound_add)
            result[j] = a[j] + b[j];
        else if constexpr (kind == Operation::subtract)
            result[j] = a[j] - b[j];
        else if constexpr (kind == Operation::piecewise_multiply)
            result[j] = a[j] * b[j];
        else if constexpr (kind == Operation::scalar_multiply)
            result[j] = a[j] * T(1.25);
        else if constexpr (kind == Operation::componentwise_chain)
            result[j] = (a[j] + b[j]) * b[j] - a[j] * T(0.5);
        else if constexpr (kind == Operation::dot)
            result[j] = dot;
        else if constexpr (kind == Operation::magnitude)
            result[j] = length;
        else if constexpr (kind == Operation::normalized)
            result[j] = a[j] / length;
        else if constexpr (kind == Operation::projection)
            result[j] = (dot * b[j]) / bSquared;
        else if constexpr (kind == Operation::transform)
            result[j] = a[j] * T(1.25) + T(0.5);
        else if constexpr (kind == Operation::absolute)
            result[j] = std::fabs(a[j]);
        else if constexpr (kind == Operation::rotate)
            result[j] = j == 0 ? a[0] * std::cos(T(0.375)) - a[1] * std::sin(T(0.375))
                               : a[0] * std::sin(T(0.375)) + a[1] * std::cos(T(0.375));
        else
            result[j] =
                a[j] / length * std::fmin(T(32), dot / length + T(3.25) / T(1.75) * T(0.016));
    }
    return result;
}

template <std::floating_point T>
bool near(T actual, T expected) {
    return std::fabs(actual - expected) <=
           T(32) * std::numeric_limits<T>::epsilon() * std::max(T(1), std::fabs(expected));
}

template <std::floating_point T, std::size_t n, Operation kind>
void measure(benchmark::State& state) {
    using VectorType = Star::Vector<T, n>;
    std::array<VectorType, BATCH_SIZE> a;
    std::array<VectorType, BATCH_SIZE> b;
    std::array<std::array<T, n>, BATCH_SIZE> expected;
    for (std::size_t i = 0; i < BATCH_SIZE; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            a[i][j] = T((i % 13 + 1) * (j + 1)) * (i % 3 ? T(0.125) : T(-0.125));
            b[i][j] = T((i % 7 + 2) * (n - j)) * T(0.25);
        }
        expected[i] = expected_value<T, n, kind>(a[i], b[i]);
    }
    std::array<result_type<T, n, kind>, BATCH_SIZE> output;
    for (std::size_t i = 0; i < BATCH_SIZE; ++i)
        output[i] = evaluate<T, n, kind>(a[i], b[i]);
    auto validate = [&] {
        for (std::size_t i = 0; i < BATCH_SIZE; ++i) {
            auto const& result = output[i];
            if constexpr (kind == Operation::dot || kind == Operation::magnitude) {
                if (!near(result, expected[i][0]))
                    return false;
            } else {
                for (std::size_t j = 0; j < n; ++j)
                    if (!near(result[j], expected[i][j]))
                        return false;
            }
        }
        return true;
    };
    if (!validate()) {
        state.SkipWithError("Vector result differs from independently evaluated scalar fixture");
        return;
    }
    // Escape input storage so each iteration's memory barrier retains its loads.
    benchmark::DoNotOptimize(a.data());
    benchmark::DoNotOptimize(b.data());
    for (auto _ : state) {
        (void)_;
        benchmark::ClobberMemory();
        for (std::size_t i = 0; i < BATCH_SIZE; ++i)
            output[i] = evaluate<T, n, kind>(a[i], b[i]);
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    if (!validate())
        state.SkipWithError("Vector result differs after timed execution");
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(BATCH_SIZE));
    state.SetLabel("64 public vector operations and result writes; fixtures/checks untimed");
}

template <std::floating_point T, std::size_t n, Operation kind>
void register_case(char const* type, char const* name) {
    auto fullName = std::format("Vector/{}/{}/{}D", type, name, n);
    benchmark::RegisterBenchmark(fullName.c_str(), &measure<T, n, kind>);
}

template <std::floating_point T, std::size_t n>
void register_family(char const* type) {
    register_case<T, n, Operation::add>(type, "AddBatch64");
    register_case<T, n, Operation::compound_add>(type, "CompoundAddBatch64");
    register_case<T, n, Operation::subtract>(type, "SubtractBatch64");
    register_case<T, n, Operation::piecewise_multiply>(type, "PiecewiseMultiplyBatch64");
    register_case<T, n, Operation::scalar_multiply>(type, "ScalarMultiplyBatch64");
    register_case<T, n, Operation::componentwise_chain>(type, "ComponentwiseChainBatch64");
    register_case<T, n, Operation::dot>(type, "DotBatch64");
    register_case<T, n, Operation::magnitude>(type, "MagnitudeBatch64");
    register_case<T, n, Operation::normalized>(type, "NormalizedBatch64");
    register_case<T, n, Operation::projection>(type, "ProjectionBatch64");
    register_case<T, n, Operation::transform>(type, "TransformBatch64");
    register_case<T, n, Operation::absolute>(type, "AbsBatch64");
    if constexpr (n == 2) {
        register_case<T, n, Operation::rotate>(type, "RotateBatch64");
        register_case<T, n, Operation::fly_repeated>(type, "FlyArithmeticRepeatedBatch64");
        register_case<T, n, Operation::fly_cached>(type, "FlyArithmeticCachedBatch64");
    }
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int) {
        register_family<float, 2>("Float");
        register_family<float, 3>("Float");
        register_family<float, 4>("Float");
        register_family<double, 2>("Double");
        register_family<double, 3>("Double");
        register_family<double, 4>("Double");
        return 0;
    });
}
