#include <cstdio>
#include <benchmark/benchmark.h>

import std;
import star.format;
import star.array;
import star.benchmark_runner;
import star.string;

namespace {

using Star::Array;
using Star::String;

// The same callable harness measures genuine old/current Array implementations.
// For a private historical consumer, substitute to_size -> toSize and
// copy_from -> copyFrom only. Do not copy the implementation into this file
// or add production API aliases.
// The PrivateCandidate cases return std::array, never a new Array interface.
struct OperationCounts {
    std::uint64_t defaults = 0;
    std::uint64_t conversions = 0;
    std::uint64_t copyConstructions = 0;
    std::uint64_t moveConstructions = 0;
    std::uint64_t copyAssignments = 0;
    std::uint64_t moveAssignments = 0;
    std::uint64_t destructions = 0;
};

struct AssignmentDiagnostic {
    static inline OperationCounts gCounts;

    AssignmentDiagnostic() {
        ++gCounts.defaults;
    }
    AssignmentDiagnostic(int v) : value(v) {
        ++gCounts.conversions;
    }
    AssignmentDiagnostic(AssignmentDiagnostic const& other) : value(other.value) {
        ++gCounts.copyConstructions;
    }
    AssignmentDiagnostic(AssignmentDiagnostic&& other) noexcept : value(other.value) {
        other.value = -1;
        ++gCounts.moveConstructions;
    }
    AssignmentDiagnostic& operator=(AssignmentDiagnostic const& other) {
        value = other.value;
        ++gCounts.copyAssignments;
        return *this;
    }
    AssignmentDiagnostic& operator=(AssignmentDiagnostic&& other) noexcept {
        value = other.value;
        other.value = -1;
        ++gCounts.moveAssignments;
        return *this;
    }
    AssignmentDiagnostic& operator=(int v) {
        value = v;
        ++gCounts.copyAssignments;
        return *this;
    }
    ~AssignmentDiagnostic() {
        ++gCounts.destructions;
    }
    bool operator==(AssignmentDiagnostic const& other) const {
        return value == other.value;
    }

    int value = 0;
};

enum class Operation {
    default_construct,
    arguments,
    filled,
    copy_from,
    cross_construct,
    cross_assign,
    shrink,
    grow,
    private_direct_copy,
    temporary_arguments,
    private_direct_move
};

template <typename T>
using SourceElement = std::conditional_t<
    std::same_as<T, String>, std::string,
    std::conditional_t<std::same_as<T, AssignmentDiagnostic>, int, std::int16_t>>;

template <typename T>
T fixture_value(std::size_t index) {
    if constexpr (std::same_as<T, String> || std::same_as<T, std::string>) {
        auto text = std::format("/items/materials/fixture-{:03}/", index);
        text.append(80 + index % 7, static_cast<char>('a' + index % 26));
        text.push_back('\0');
        text += "/owned-payload";
        return T(std::move(text));
    } else {
        return T(static_cast<int>(index * 7 + 3));
    }
}

template <typename T, std::size_t n, std::size_t... i>
Array<T, n> argument_copy(Array<T, n> const& source, std::index_sequence<i...>) {
    return Array<T, n>(source[i]...);
}

// These candidates intentionally have different class-element semantics:
// direct initialization bypasses default construction followed by assignment.
// Keep them private measurements, not an API or a semantic-equivalence claim.
template <typename T, std::size_t n, std::size_t... i>
std::array<T, n> direct_copy(Array<T, n> const& source, std::index_sequence<i...>) {
    return std::array<T, n>{source[i]...};
}

template <typename T, std::size_t n, std::size_t... i>
std::array<T, n> direct_move(Array<T, n>& source, std::index_sequence<i...>) {
    return std::array<T, n>{std::move(source[i])...};
}

template <typename Result, typename Expected>
bool validate(benchmark::State& state, Result const& result, Expected const& expected) {
    if (result.size() != expected.size()) {
        state.SkipWithError("Array result size differs from independently prepared expectation");
        return false;
    }
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (!(result[i] == expected[i])) {
            state.SkipWithError(
                "Array result element differs from independently prepared expectation");
            return false;
        }
    }
    return true;
}

template <typename T, typename Factory, typename Expected>
void measure(benchmark::State& state, Factory&& factory, Expected const& expected) {
    // Both full-result checks and fixture setup are outside the State range.
    // The owning result's entire lifetime, including destruction, is timed.
    AssignmentDiagnostic::gCounts = {};
    {
        auto result = factory();
        if (!validate(state, result, expected))
            return;
    }
    auto counts = AssignmentDiagnostic::gCounts;
    if constexpr (std::same_as<T, AssignmentDiagnostic>) {
        state.SetLabel(std::format("diagnostic only; per call default={}, convert={}, "
                                   "copy-ctor={}, move-ctor={}, "
                                   "copy-assign={}, move-assign={}, destroy={}",
                                   counts.defaults, counts.conversions, counts.copyConstructions,
                                   counts.moveConstructions, counts.copyAssignments,
                                   counts.moveAssignments, counts.destructions));
    } else {
        state.SetLabel("full data checked untimed; construction + destruction timed");
    }
    for (auto _ : state) {
        (void)_;
        // Input fixtures escape through the callable; the barriers prevent hoisting
        // a constant result and retain element stores and owning destructors.
        benchmark::ClobberMemory();
        auto result = factory();
        benchmark::DoNotOptimize(std::ranges::data(result));
        benchmark::ClobberMemory();
    }
    {
        auto result = factory();
        if (!validate(state, result, expected))
            return;
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(expected.size()));
}

template <typename T, std::size_t n, Operation kind>
void array_operation(benchmark::State& state) {
    Array<T, n> input;
    Array<SourceElement<T>, n> crossInput;
    for (std::size_t i = 0; i < n; ++i) {
        input[i] = fixture_value<T>(i);
        crossInput[i] = fixture_value<SourceElement<T>>(i);
    }
    constexpr auto RESULT_SIZE = kind == Operation::shrink ? n / 2
                                 : kind == Operation::grow ? n + n / 2
                                                           : n;
    std::array<T, RESULT_SIZE> expected{};
    for (std::size_t i = 0; i < RESULT_SIZE; ++i) {
        if constexpr (kind == Operation::default_construct) {
            // The independently value-initialized standard array is the expectation.
        } else if constexpr (kind == Operation::filled) {
            expected[i] = fixture_value<T>(0);
        } else {
            if (i < n)
                expected[i] = fixture_value<T>(i);
        }
    }
    auto factory = [&] {
        if constexpr (kind == Operation::default_construct) {
            return Array<T, n>();
        } else if constexpr (kind == Operation::arguments) {
            return argument_copy(input, std::make_index_sequence<n>{});
        } else if constexpr (kind == Operation::filled) {
            return Array<T, n>::filled(input[0]);
        } else if constexpr (kind == Operation::copy_from) {
            return Array<T, n>::copy_from(input.begin(), n);
        } else if constexpr (kind == Operation::cross_construct) {
            return Array<T, n>(crossInput);
        } else if constexpr (kind == Operation::cross_assign) {
            Array<T, n> result;
            result = crossInput;
            return result;
        } else if constexpr (kind == Operation::shrink || kind == Operation::grow) {
            return input.template to_size<RESULT_SIZE>();
        } else if constexpr (kind == Operation::private_direct_copy) {
            return direct_copy(input, std::make_index_sequence<n>{});
        } else if constexpr (kind == Operation::temporary_arguments) {
            auto temporary = input;
            return argument_copy(temporary, std::make_index_sequence<n>{});
        } else if constexpr (kind == Operation::private_direct_move) {
            // Both move-candidate and TemporaryArguments pay the same source copy
            // and temporary destruction; there is no untimed replenishment shortcut.
            auto temporary = input;
            return direct_move(temporary, std::make_index_sequence<n>{});
        }
    };
    measure<T>(state, factory, expected);
}

template <typename T, std::size_t n, Operation kind>
void register_case(char const* type, char const* name) {
    auto fullName = std::format("Array/{}/{}/{}", type, name, n);
    benchmark::RegisterBenchmark(fullName.c_str(), &array_operation<T, n, kind>);
}

template <typename T, std::size_t n>
void register_family(char const* type) {
    register_case<T, n, Operation::default_construct>(type, "DefaultConstructDestroy");
    register_case<T, n, Operation::arguments>(type, "ArgumentsConstructDestroy");
    register_case<T, n, Operation::filled>(type, "FilledConstructDestroy");
    register_case<T, n, Operation::copy_from>(type, "CopyFromConstructDestroy");
    register_case<T, n, Operation::cross_construct>(type, "CrossTypeConstructDestroy");
    register_case<T, n, Operation::cross_assign>(type, "CrossTypeAssignConstructDestroy");
    register_case<T, n, Operation::shrink>(type, "ToSizeShrinkConstructDestroy");
    register_case<T, n, Operation::grow>(type, "ToSizeGrowConstructDestroy");
    register_case<T, n,
                  Operation::private_direct_copy>(type,
                                                  "PrivateCandidate/DirectCopyConstructDestroy");
    register_case<T, n, Operation::temporary_arguments>(type, "TemporaryArgumentsConstructDestroy");
    register_case<
        T, n,
        Operation::private_direct_move>(type,
                                        "PrivateCandidate/TemporaryDirectMoveConstructDestroy");
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int) {
        register_family<std::int64_t, 2>("Scalar");
        register_family<std::int64_t, 4>("Scalar");
        register_family<std::int64_t, 16>("Scalar");
        register_family<std::int64_t, 64>("Scalar");
        register_family<String, 4>("OwningString");
        register_family<String, 16>("OwningString");
        register_family<AssignmentDiagnostic, 4>("AssignmentDiagnostic");
        register_family<AssignmentDiagnostic, 16>("AssignmentDiagnostic");
        return 0;
    });
}
