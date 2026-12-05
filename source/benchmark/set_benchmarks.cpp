#include <cstdio>
#include <benchmark/benchmark.h>

import std;
import star.format;
import star.list;
import star.benchmark_runner;
import star.ordered_set;
import star.set;
import star.string;

namespace {

// Freeze this consumer for both builds. The PRIVATE old-source copy changes only
// .insert_range( to .addAll( and .take_first( to .takeFirst(.
// In particular, std::move below is intentional even when old OrderedHashSet
// resolves it to its copy constructor. No synthetic move API is supplied.
std::uint64_t gRuntimeSalt;

template <typename T>
concept bench_key = std::same_as<T, int> || std::same_as<T, Star::String>;

template <typename S>
concept bench_set =
    std::ranges::forward_range<S const> && bench_key<typename S::value_type> &&
    std::copy_constructible<S> &&
    requires(S& set, S const& source, std::vector<typename S::value_type> const& input) {
        S(input.begin(), input.end());
        { source.contains(input.front()) } -> std::convertible_to<bool>;
        source.values();
        source.intersection(source);
        source.difference(source);
        set.insert_range(input);
        set.take_first();
    };

enum class Operation {
    construct,
    copy,
    values,
    move,
    hit,
    miss,
    intersection,
    difference,
    duplicates,
    take_first
};

template <bench_key T>
T make_key(std::size_t index) {
    if constexpr (std::same_as<T, int>)
        return static_cast<int>(index + gRuntimeSalt);
    else {
        auto bytes = std::format("/set/{:08}/{:08}/", gRuntimeSalt, index);
        bytes.append(96, static_cast<char>('a' + index % 26));
        bytes[3] = '\0';
        bytes[8] = '\xc3';
        bytes[9] = '\xa9';
        return Star::String(std::string_view(bytes));
    }
}

template <typename T>
void escape(T const& value) {
    benchmark::DoNotOptimize(std::addressof(value));
    benchmark::ClobberMemory();
}

template <bench_key T>
void escape_key(T const& value) {
    if constexpr (std::same_as<T, Star::String>) {
        benchmark::DoNotOptimize(value.utf8().data());
        benchmark::DoNotOptimize(value.utf8().size());
    } else
        benchmark::DoNotOptimize(value);
}

// Independent standard-tree membership validates every complete value, including
// the long String suffix after NUL/UTF-8. Never use legacy HashSet equality.
// For ordered containers, compare the complete sequence as well as membership.
template <std::ranges::input_range R, bench_key T>
bool validate_values(R const& actual, std::vector<T> const& expected, bool ordered) {
    std::set<T> remaining(expected.begin(), expected.end());
    auto position = expected.begin();
    for (auto const& value : actual) {
        if (remaining.erase(value) != 1)
            return false;
        if (ordered && (position == expected.end() || value != *position))
            return false;
        if (position != expected.end())
            ++position;
    }
    return remaining.empty() && position == expected.end();
}

template <bench_set S>
bool validate_members(S const& actual, std::vector<typename S::value_type> const& expected,
                      std::vector<typename S::value_type> const& misses, bool ordered) {
    if (actual.size() != expected.size() || !validate_values(actual, expected, ordered))
        return false;
    for (auto const& value : expected)
        if (!actual.contains(value))
            return false;
    for (auto const& value : misses)
        if (actual.contains(value))
            return false;
    return true;
}

template <bench_set S, Operation kind, bool ordered>
void measure_set(benchmark::State& state) {
    using Key = typename S::value_type;
    auto count = static_cast<std::size_t>(state.range(0));
    std::vector<Key> input, rhsInput, misses, duplicates;
    input.reserve(count);
    rhsInput.reserve(count);
    misses.reserve(count);
    duplicates.reserve(4 * count);
    // Odd multiplication permutes each power-of-two size; RHS reverses that
    // permutation and overlaps exactly half the keys, exercising ordered algebra.
    for (std::size_t i = 0; i < count; ++i) {
        input.push_back(make_key<Key>((17 * i) % count));
        rhsInput.push_back(make_key<Key>(count / 2 + (17 * (count - 1 - i)) % count));
        misses.push_back(make_key<Key>(2 * count + i));
    }
    for (std::size_t i = 0; i < 4 * count; ++i)
        duplicates.push_back(input[i % count]);
    S source(input.begin(), input.end());
    S rhs(rhsInput.begin(), rhsInput.end());
    if (!validate_members(source, input, misses, ordered) ||
        !validate_members(rhs, rhsInput, misses, ordered)) {
        state.SkipWithError(
            "set fixture membership/full values/order differ from independent input");
        return;
    }
    std::vector<Key> expected = input;
    if constexpr (kind == Operation::intersection || kind == Operation::difference) {
        expected.clear();
        std::set<Key> lhsMembers(input.begin(), input.end());
        std::set<Key> rhsMembers(rhsInput.begin(), rhsInput.end());
        auto const& sequence = kind == Operation::intersection ? rhsInput : input;
        for (auto const& value : sequence)
            if (kind == Operation::intersection ? lhsMembers.contains(value)
                                                : !rhsMembers.contains(value))
                expected.push_back(value);
    }

    auto validateOperation = [&]() -> bool {
        if constexpr (kind == Operation::values) {
            auto snapshot = source.values();
            S independent(source);
            auto ownedSnapshot = independent.values();
            independent.clear();
            return validate_values(snapshot, input, ordered) &&
                   validate_values(ownedSnapshot, input, ordered);
        } else if constexpr (kind == Operation::take_first) {
            S remaining(source);
            std::set<Key> members(input.begin(), input.end());
            for (std::size_t i = 0; i < count; ++i) {
                auto value = remaining.take_first();
                if (!value || members.erase(*value) != 1 || (ordered && *value != input[i]))
                    return false;
                if (remaining.contains(*value) || remaining.size() != count - i - 1)
                    return false;
            }
            return members.empty() && remaining.empty() && !remaining.take_first();
        } else if constexpr (kind == Operation::hit || kind == Operation::miss) {
            auto const& queries = kind == Operation::hit ? input : misses;
            for (auto const& query : queries)
                if (source.contains(query) != (kind == Operation::hit))
                    return false;
            return true;
        } else {
            auto result = [&]() -> S {
                if constexpr (kind == Operation::construct)
                    return S(input.begin(), input.end());
                else if constexpr (kind == Operation::copy)
                    return S(source);
                else if constexpr (kind == Operation::move) {
                    S reset(source);
                    return S(std::move(reset));
                } else if constexpr (kind == Operation::intersection)
                    return source.intersection(rhs);
                else if constexpr (kind == Operation::difference)
                    return source.difference(rhs);
                else {
                    S result;
                    result.insert_range(duplicates);
                    return result;
                }
            }();
            return validate_members(result, expected, misses, ordered);
        }
    };
    if (!validateOperation()) {
        state.SkipWithError(
            "set operation differs from independent full-value/membership/order expectations");
        return;
    }

    if constexpr (kind == Operation::move)
        state.SetLabel(
            "one move-expression construction + result destruction timed; fixture copy/reset and "
            "moved-from destruction untimed; old ordered implementation copies");
    else if constexpr (kind == Operation::take_first)
        state.SetLabel("N checked take_first calls + extracted value destruction timed; fixture "
                       "copy/reset/destruction untimed");
    else if constexpr (kind == Operation::hit || kind == Operation::miss)
        state.SetLabel("N owning-key queries timed; key construction/validation untimed");
    else if constexpr (kind == Operation::duplicates)
        state.SetLabel(
            "empty construction + 4N insert_range attempts (N unique) + result destruction timed");
    else
        state.SetLabel("one named result construction/materialization + full destruction timed; "
                       "fixtures/checks untimed");

    std::size_t lastHits = 0;
    for (auto _ : state) {
        (void)_;
        escape(source);
        escape(rhs);
        benchmark::DoNotOptimize(input.data());
        benchmark::DoNotOptimize(duplicates.data());
        if constexpr (kind == Operation::move || kind == Operation::take_first) {
            state.PauseTiming();
            std::optional<S> reset(std::in_place, source);
            state.ResumeTiming();
            if constexpr (kind == Operation::move) {
                S result(std::move(*reset));
                escape(result);
            } else {
                for (std::size_t i = 0; i < count; ++i) {
                    auto value = reset->take_first();
                    if (!value) {
                        state.SkipWithError(value.error().what());
                        return;
                    }
                    escape_key(*value);
                }
            }
            state.PauseTiming();
            reset.reset();
            state.ResumeTiming();
        } else if constexpr (kind == Operation::hit || kind == Operation::miss) {
            auto const& queries = kind == Operation::hit ? input : misses;
            benchmark::DoNotOptimize(queries.data());
            lastHits = 0;
            for (auto const& query : queries)
                lastHits += source.contains(query);
            benchmark::DoNotOptimize(lastHits);
        } else if constexpr (kind == Operation::values) {
            auto result = source.values();
            escape(result);
        } else {
            auto result = [&]() -> S {
                if constexpr (kind == Operation::construct)
                    return S(input.begin(), input.end());
                else if constexpr (kind == Operation::copy)
                    return S(source);
                else if constexpr (kind == Operation::intersection)
                    return source.intersection(rhs);
                else if constexpr (kind == Operation::difference)
                    return source.difference(rhs);
                else {
                    S result;
                    result.insert_range(duplicates);
                    return result;
                }
            }();
            escape(result);
        }
    }
    if constexpr (kind == Operation::hit || kind == Operation::miss) {
        if (lastHits != (kind == Operation::hit ? count : 0))
            state.SkipWithError("timed contains batch returned incorrect hit count");
    }
    if (!validateOperation() || !validate_members(source, input, misses, ordered))
        state.SkipWithError("post-timing set semantic/full-value/order validation failed");
    // Default ns reports one iteration. Items normalize batched lookups/extraction
    // and duplicate insertion attempts; materializing operations report N inputs.
    auto items = kind == Operation::duplicates ? 4 * count : count;
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(items));
}

template <bench_set S, bool ordered = false>
void register_set(char const* family, char const* keyName) {
    auto add = [=](char const* name, void (*function)(benchmark::State&)) {
        auto path = std::format("Set/{}/{}/{}", family, keyName, name);
        benchmark::RegisterBenchmark(path.c_str(), function)->Arg(32)->Arg(1024);
    };
    add("RangeConstructDestroy", &measure_set<S, Operation::construct, ordered>);
    add("CopyConstructDestroy", &measure_set<S, Operation::copy, ordered>);
    add("OwningValuesConstructDestroy", &measure_set<S, Operation::values, ordered>);
    add("MoveConstructDestroyResetCopyUntimed", &measure_set<S, Operation::move, ordered>);
    add("ContainsHitBatch", &measure_set<S, Operation::hit, ordered>);
    add("ContainsMissBatch", &measure_set<S, Operation::miss, ordered>);
    add("IntersectionConstructDestroy", &measure_set<S, Operation::intersection, ordered>);
    add("DifferenceConstructDestroy", &measure_set<S, Operation::difference, ordered>);
    add("Duplicate4xInsertRangeConstructDestroy", &measure_set<S, Operation::duplicates, ordered>);
    add("TakeFirstDrainResetCopyUntimed", &measure_set<S, Operation::take_first, ordered>);
}

template <bench_key T>
void register_key(char const* name) {
    register_set<Star::Set<T>>("Tree", name);
    register_set<Star::HashSet<T>>("FlatHash", name);
    register_set<Star::StableHashSet<T>>("StableHash", name);
    register_set<Star::OrderedHashSet<T>, true>("OrderedHash", name);
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int argc) {
        gRuntimeSalt = static_cast<std::uint64_t>(argc + 73);
        benchmark::DoNotOptimize(gRuntimeSalt);
        register_key<int>("Int");
        register_key<Star::String>("OwningLongString");
        return 0;
    });
}
