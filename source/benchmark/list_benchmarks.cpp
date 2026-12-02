#include <cstdio>
#include <benchmark/benchmark.h>

import std;
import star.format;
import star.list;
import star.benchmark_runner;
import star.string;

namespace {

std::uint64_t gRuntimeSalt;

template <typename T>
concept bench_element = std::same_as<T, std::int64_t> || std::same_as<T, Star::String>;

enum class Operation {
    append,
    reserved_append,
    chunks,
    move_append,
    slice,
    stride_slice,
    filtered,
    sorted
};

template <bench_element T>
T make_element(std::size_t index) {
    if constexpr (std::same_as<T, std::int64_t>)
        return static_cast<std::int64_t>(index + gRuntimeSalt);
    else {
        auto bytes = std::string(80, 'x') + std::format("/asset/{:06}", index + gRuntimeSalt);
        bytes[3] = '\0';
        bytes[8] = '\xc3';
        bytes[9] = '\xa9';
        return Star::String(std::string_view(bytes));
    }
}

template <bench_element T>
bool keep_element(T const& value) {
    if constexpr (std::same_as<T, std::int64_t>)
        return value % 2 == 0;
    else
        return value.utf8().back() % 2 == 0;
}

template <Operation operation, bench_element T>
Star::List<T> materialize(Star::List<T> const& source, std::vector<T> const& input) {
    if constexpr (operation == Operation::slice)
        return source.slice();
    else if constexpr (operation == Operation::stride_slice)
        return source.slice(0, {}, 3);
    else if constexpr (operation == Operation::filtered)
        return source.filtered([](T const& value) { return keep_element(value); });
    else if constexpr (operation == Operation::sorted)
        return source.sorted();
    else {
        Star::List<T> result;
        if constexpr (operation == Operation::reserved_append)
            result.reserve(input.size());
        if constexpr (operation == Operation::chunks) {
            std::span<T const> view(input);
            for (std::size_t offset = 0; offset < view.size(); offset += 16)
                result.append_range(
                    view.subspan(offset, std::min<std::size_t>(16, view.size() - offset)));
        } else if constexpr (operation == Operation::move_append) {
            auto ownedInput = input;
            result.append_range(std::move(ownedInput));
        } else
            result.append_range(input);
        return result;
    }
}

template <Operation operation, bench_element T>
void list_materialize(benchmark::State& state) {
    auto count = static_cast<std::size_t>(state.range(0));
    std::vector<T> input;
    input.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        input.push_back(make_element<T>(i));
    Star::List<T> source(input.begin(), input.end());
    std::vector<T> expected;
    for (std::size_t i = 0; i < input.size(); ++i) {
        if constexpr (operation == Operation::stride_slice) {
            if (i % 3 != 0)
                continue;
        } else if constexpr (operation == Operation::filtered) {
            if (!keep_element(input[i]))
                continue;
        }
        expected.push_back(input[i]);
    }
    if constexpr (operation == Operation::sorted)
        std::sort(expected.begin(), expected.end());
    auto actual = materialize<operation>(source, input);
    if (actual.size() != expected.size() ||
        !std::equal(actual.begin(), actual.end(), expected.begin())) {
        state.SkipWithError("materialized values/order differ from independent expected values");
        return;
    }
    state.SetLabel(
        operation == Operation::move_append
            ? "source copy + move append + full construction/destruction timed; fixture/validation "
              "untimed"
            : "result construction/materialization/destruction timed; fixture/validation untimed");
    for (auto _ : state) {
        (void)_;
        benchmark::ClobberMemory();
        auto result = materialize<operation>(source, input);
        benchmark::DoNotOptimize(result.data());
        benchmark::DoNotOptimize(result.size());
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(expected.size()));
}

template <bench_element T>
void register_element(char const* element) {
    auto add = [element](char const* operationName, void (*function)(benchmark::State&)) {
        auto name = std::format("List/{}/{}", element, operationName);
        benchmark::RegisterBenchmark(name.c_str(), function)->Arg(64)->Arg(1024);
    };
    add("AppendCopyConstructDestroy", &list_materialize<Operation::append, T>);
    add("ReservedAppendCopyConstructDestroy", &list_materialize<Operation::reserved_append, T>);
    add("AppendChunks16ConstructDestroy", &list_materialize<Operation::chunks, T>);
    add("SourceCopyMoveAppendConstructDestroy", &list_materialize<Operation::move_append, T>);
    add("SliceCopyConstructDestroy", &list_materialize<Operation::slice, T>);
    add("Stride3SliceCopyConstructDestroy", &list_materialize<Operation::stride_slice, T>);
    add("FilteredCopyConstructDestroy", &list_materialize<Operation::filtered, T>);
    add("SortedCopyConstructDestroy", &list_materialize<Operation::sorted, T>);
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int argc) {
        gRuntimeSalt = static_cast<std::uint64_t>(argc + 73);
        benchmark::DoNotOptimize(gRuntimeSalt);
        register_element<std::int64_t>("Int64");
        register_element<Star::String>("OwningString");
        return 0;
    });
}
