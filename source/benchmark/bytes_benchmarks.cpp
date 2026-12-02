#include <benchmark/benchmark.h>
#include <cstdio>

import std;
import star.bytes;
import star.format;
import star.benchmark_runner;
import star.benchmark_byte_fingerprint;

namespace {
using Star::ByteOrder;
constexpr std::size_t BATCH_SIZE = 64;

template <class T>
concept scalar_value = (std::unsigned_integral<T> && std::has_unique_object_representations_v<T>) ||
                       (std::floating_point<T> && (sizeof(T) == 4 || sizeof(T) == 8));

enum class ScalarOperation { to_big, to_little, to_mixed };
enum class RawOperation { reverse, reverse_copy, to_mixed, to_mixed_copy };

ByteOrder mixed_order(std::size_t index) {
    constexpr std::array ORDERS{ByteOrder::BigEndian, ByteOrder::NoConversion,
                                ByteOrder::LittleEndian};
    return ORDERS[index % ORDERS.size()];
}

bool needs_reverse(ByteOrder order) {
    // Independent oracle: no API under test, including the native-order helper.
    return order != ByteOrder::NoConversion &&
           ((order == ByteOrder::LittleEndian) != (std::endian::native == std::endian::little));
}

using benchmark_fixtures::fingerprint;

bool require(benchmark::State& state, bool condition) {
    if (!condition)
        state.SkipWithError("complete result differs from independent byte oracle");
    return condition;
}

void label(benchmark::State& state, std::span<std::byte const> input,
           std::span<std::byte const> output, std::string_view detail) {
    state.SetLabel(std::format("fixture-fnv1a={:016x}; complete-result-fnv1a={:016x}; "
                               "result-bytes={}; batch={}; {}",
                               fingerprint(input), fingerprint(output), output.size(), BATCH_SIZE,
                               detail));
}

void account(benchmark::State& state, std::size_t bytesPerItem) {
    state.SetItemsProcessed(state.iterations() * BATCH_SIZE);
    state.SetBytesProcessed(state.iterations() * BATCH_SIZE * bytesPerItem);
}

template <scalar_value T, ScalarOperation operation>
T convert_scalar(T value, ByteOrder order) {
    if constexpr (operation == ScalarOperation::to_big)
        return Star::to_big_endian(value);
    else if constexpr (operation == ScalarOperation::to_little)
        return Star::to_little_endian(value);
    else
        return Star::to_byte_order(order, value);
}

template <scalar_value T>
T scalar_fixture(std::size_t index) {
    using BitsType =
        std::conditional_t<sizeof(T) == 2, std::uint16_t,
                           std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>;
    auto bits = static_cast<BitsType>((0x9e3779b97f4a7c15ull * (index + 1)) ^ (index << 9));
    if constexpr (std::floating_point<T>) {
        // Include signed zeros, infinities, subnormals, quiet/signaling NaNs with
        // nontrivial payloads. Comparisons below inspect bytes, never FP equality.
        if constexpr (sizeof(T) == 4) {
            constexpr std::array<std::uint32_t, 8> SPECIAL{0,           0x80000000u, 0x7f800000u,
                                                           0xff800000u, 1,           0x80000001u,
                                                           0x7fc12345u, 0x7f812345u};
            if (index < SPECIAL.size())
                bits = SPECIAL[index];
        } else {
            constexpr std::array<std::uint64_t, 8>
                SPECIAL{0, 0x8000000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
                        1, 0x8000000000000001ull, 0x7ff8123456789abcull, 0x7ff0123456789abcull};
            if (index < SPECIAL.size())
                bits = SPECIAL[index];
        }
    } else if (index == 0)
        bits = 0;
    return std::bit_cast<T>(bits);
}

template <scalar_value T, ScalarOperation operation>
void measure_scalar(benchmark::State& state) {
    std::array<T, BATCH_SIZE> input;
    std::array<T, BATCH_SIZE> output;
    std::array<ByteOrder, BATCH_SIZE> orders;
    std::array<std::byte, sizeof(input)> expected;
    for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
        input[i] = scalar_fixture<T>(i);
        if constexpr (operation == ScalarOperation::to_big)
            orders[i] = ByteOrder::BigEndian;
        else if constexpr (operation == ScalarOperation::to_little)
            orders[i] = ByteOrder::LittleEndian;
        else
            orders[i] = mixed_order(i);
        auto bytes = std::as_bytes(std::span<T const>(&input[i], 1));
        for (std::size_t j = 0; j != sizeof(T); ++j)
            expected[i * sizeof(T) + j] = bytes[needs_reverse(orders[i]) ? sizeof(T) - 1 - j : j];
    }
    auto evaluate = [&] {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i)
            output[i] = convert_scalar<T, operation>(input[i], orders[i]);
    };
    auto validate = [&] {
        return require(state, std::ranges::equal(std::as_bytes(std::span(output)), expected));
    };
    evaluate();
    if (!validate())
        return;
    label(state, std::as_bytes(std::span(input)), expected,
          "scalar conversion; bit-preserving oracle");
    for (auto _ : state) {
        (void)_;
        benchmark::DoNotOptimize(input.data());
        benchmark::DoNotOptimize(orders.data());
        benchmark::ClobberMemory();
        evaluate();
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    if (!validate())
        return;
    account(state, sizeof(T));
}

template <RawOperation operation>
void convert_raw(ByteOrder order, std::span<std::byte> dest, std::span<std::byte const> src) {
    if constexpr (operation == RawOperation::reverse)
        Star::reverse_bytes(dest);
    else if constexpr (operation == RawOperation::reverse_copy)
        Star::reverse_bytes_copy(dest, src);
    else if constexpr (operation == RawOperation::to_mixed)
        Star::to_byte_order(order, dest);
    else
        Star::to_byte_order(order, dest, src);
}

template <std::size_t size, RawOperation operation>
void measure_raw(benchmark::State& state) {
    constexpr bool COPYING =
        operation == RawOperation::reverse_copy || operation == RawOperation::to_mixed_copy;
    constexpr bool REVERSING =
        operation == RawOperation::reverse || operation == RawOperation::reverse_copy;
    // Every lane starts at +1 from an eight-byte-aligned stride. Both guards and
    // all payload bytes participate in the untimed oracle and fingerprints.
    constexpr std::size_t STRIDE = ((size + 2 + 7) / 8) * 8;
    alignas(8) std::array<std::byte, STRIDE * BATCH_SIZE> input;
    alignas(8) std::array<std::byte, STRIDE * BATCH_SIZE> output;
    std::array<ByteOrder, BATCH_SIZE> orders;
    for (std::size_t i = 0; i != input.size(); ++i)
        input[i] = std::byte((i * 37 + i / 7 + 11) & 255);
    for (std::size_t i = 0; i != BATCH_SIZE; ++i)
        orders[i] = mixed_order(i);
    auto initial = input;
    if constexpr (COPYING)
        initial.fill(std::byte{0xa5});
    output = initial;
    auto oracle = [&](bool odd) {
        auto expected = initial;
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            bool reverse = (REVERSING || needs_reverse(orders[i])) && (COPYING || odd);
            for (std::size_t j = 0; j != size; ++j)
                expected[i * STRIDE + 1 + j] = input[i * STRIDE + 1 + (reverse ? size - 1 - j : j)];
        }
        return expected;
    };
    auto evaluate = [&] {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i)
            convert_raw<operation>(orders[i], std::span(output).subspan(i * STRIDE + 1, size),
                                   std::span(input).subspan(i * STRIDE + 1, size));
    };
    evaluate();
    auto expected = oracle(true);
    if (!require(state, output == expected))
        return;
    label(state, input, expected,
          COPYING
              ? "misaligned copy; guards included; allocation untimed"
              : "misaligned in-place; repeated involution; guards included; allocation untimed");
    output = initial;
    for (auto _ : state) {
        (void)_;
        benchmark::DoNotOptimize(input.data());
        benchmark::DoNotOptimize(orders.data());
        benchmark::ClobberMemory();
        evaluate();
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    if (!require(state, output == oracle((state.iterations() & 1) != 0)))
        return;
    account(state, size);
}

template <scalar_value T>
void register_scalar(std::string_view name) {
    benchmark::RegisterBenchmark(std::format("Bytes/Scalar/{}/ToBig", name).c_str(),
                                 measure_scalar<T, ScalarOperation::to_big>);
    benchmark::RegisterBenchmark(std::format("Bytes/Scalar/{}/ToLittle", name).c_str(),
                                 measure_scalar<T, ScalarOperation::to_little>);
    benchmark::RegisterBenchmark(std::format("Bytes/Scalar/{}/ToMixed", name).c_str(),
                                 measure_scalar<T, ScalarOperation::to_mixed>);
}

template <std::size_t size>
void register_reverse() {
    benchmark::RegisterBenchmark(std::format("Bytes/Raw/ReverseInPlace/{}", size).c_str(),
                                 measure_raw<size, RawOperation::reverse>);
    benchmark::RegisterBenchmark(std::format("Bytes/Raw/ReverseCopy/{}", size).c_str(),
                                 measure_raw<size, RawOperation::reverse_copy>);
}

template <std::size_t size>
void register_mixed() {
    benchmark::RegisterBenchmark(std::format("Bytes/Raw/ToMixedInPlace/{}", size).c_str(),
                                 measure_raw<size, RawOperation::to_mixed>);
    benchmark::RegisterBenchmark(std::format("Bytes/Raw/ToMixedCopy/{}", size).c_str(),
                                 measure_raw<size, RawOperation::to_mixed_copy>);
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int) {
        register_scalar<std::uint16_t>("U16");
        register_scalar<std::uint32_t>("U32");
        register_scalar<std::uint64_t>("U64");
        register_scalar<float>("F32");
        register_scalar<double>("F64");
        register_reverse<0>();
        register_reverse<2>();
        register_reverse<4>();
        register_reverse<8>();
        register_reverse<3>();
        register_reverse<17>();
        register_reverse<256>();
        register_reverse<4096>();
        register_mixed<17>();
        register_mixed<256>();
        return 0;
    });
}
