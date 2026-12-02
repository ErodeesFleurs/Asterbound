#include <cstdio>
#include <benchmark/benchmark.h>
#include <zlib-ng.h>
#include <zstd.h>

import std;
import star.byte_array;
import star.compression;
import star.encode;
import star.format;
import star.benchmark_runner;
import star.string;
import star.zstd_compression;
import star.benchmark_byte_fingerprint;

namespace {
using Star::ByteArray;
using Star::StarException;
constexpr std::size_t BATCH_SIZE = 32;
constexpr std::size_t CODEC_BATCH_SIZE = 4;

using benchmark_fixtures::fingerprint;
std::string fixture(std::size_t size) {
    std::string bytes(size, '\0');
    for (std::size_t i = 0; i != size; ++i)
        bytes[i] = char((i * 37 + i / 7 + 11) & 255);
    return bytes;
}
bool require(benchmark::State& state, bool condition, char const* message) {
    if (!condition)
        state.SkipWithError(message);
    return condition;
}
template <class Result>
concept checked_result = requires(Result const& result) {
    { static_cast<bool>(result) } -> std::same_as<bool>;
    { result.error().what() } -> std::same_as<std::string const&>;
};
template <checked_result Result>
bool checked(benchmark::State& state, Result const& result) {
    if (result)
        return true;
    state.SkipWithError(result.error().what());
    return false;
}
bool equal_bytes(std::span<char const> actual, std::string_view expected) {
    return actual.size() == expected.size() &&
           std::equal(actual.begin(), actual.end(), expected.begin());
}
void label(benchmark::State& state, std::span<char const> input, std::span<char const> output,
           std::size_t batch) {
    state.SetLabel(std::format("fixture-fnv1a={:016x}; complete-result-fnv1a={:016x}; "
                               "result-bytes={}; batch={}; ownership/destruction timed",
                               fingerprint(input), fingerprint(output), output.size(), batch));
}
void account(benchmark::State& state, std::size_t bytes, std::size_t batch) {
    state.SetItemsProcessed(state.iterations() * batch);
    state.SetBytesProcessed(state.iterations() * batch * bytes);
}

enum class Operation {
    append,
    append_reserved,
    push_back,
    push_back_reserved,
    terminated_text,
    insert,
    combine_extend,
    compare_equal,
    compare_unequal,
    owning_substr,
    borrowed_subspan
};

template <Operation operation>
void measure_bytes(benchmark::State& state) {
    auto bytes = fixture(static_cast<std::size_t>(state.range(0)));
    auto input = ByteArray::from_string(bytes);
    auto other = ByteArray::from_string(bytes);
    if constexpr (operation == Operation::compare_unequal)
        other[other.size() - 1] ^= 1;
    if constexpr (operation == Operation::combine_extend)
        other.remove_suffix(other.size() / 3);
    auto expected = bytes;
    if constexpr (operation == Operation::terminated_text)
        expected += '\0';
    if constexpr (operation == Operation::insert)
        expected.insert(expected.size() / 2, 1, '\x5a');
    if constexpr (operation == Operation::combine_extend)
        for (std::size_t i = 0; i != other.size(); ++i)
            expected[i] =
                char(static_cast<unsigned char>(bytes[i]) ^ static_cast<unsigned char>(bytes[i]));
    if constexpr (operation == Operation::owning_substr || operation == Operation::borrowed_subspan)
        expected = bytes.substr(bytes.size() / 4, bytes.size() / 2);

    auto evaluate = [&]() {
        if constexpr (operation == Operation::terminated_text)
            return ByteArray::from_string_with_null(bytes);
        else if constexpr (operation == Operation::owning_substr)
            return input.substr(bytes.size() / 4, bytes.size() / 2);
        else if constexpr (operation == Operation::borrowed_subspan)
            return input.span().subspan(bytes.size() / 4, bytes.size() / 2);
        else if constexpr (operation == Operation::compare_equal ||
                           operation == Operation::compare_unequal)
            return input == other;
        else if constexpr (operation == Operation::combine_extend)
            return input.combine(
                [](char a, char b) {
                    return char(static_cast<unsigned char>(a) ^ static_cast<unsigned char>(b));
                },
                other, true);
        else if constexpr (operation == Operation::insert) {
            ByteArray output(input);
            output.insert(output.size() / 2, '\x5a');
            return output;
        } else {
            ByteArray output;
            if constexpr (operation == Operation::append_reserved ||
                          operation == Operation::push_back_reserved)
                output.reserve(bytes.size());
            if constexpr (operation == Operation::push_back ||
                          operation == Operation::push_back_reserved) {
                for (char byte : bytes)
                    output.push_back(byte);
            } else {
                for (std::size_t offset = 0; offset < bytes.size(); offset += 13)
                    output.append(
                        std::span<char const>(bytes.data() + offset,
                                              std::min(std::size_t(13), bytes.size() - offset)));
            }
            return output;
        }
    };
    {
        auto validation = evaluate();
        if constexpr (operation == Operation::compare_equal ||
                      operation == Operation::compare_unequal) {
            constexpr bool EXPECTED_COMPARISON = operation == Operation::compare_equal;
            if (!require(state, validation == EXPECTED_COMPARISON,
                         "comparison differs from independent fixture"))
                return;
            expected.assign(1, char(EXPECTED_COMPARISON));
            // Both complete comparison operands belong to the fixture fingerprint.
            bytes.append(std::string_view(other.span()));
        } else if constexpr (operation == Operation::borrowed_subspan) {
            if (!require(state, equal_bytes(validation, expected),
                         "complete borrowed result differs"))
                return;
        } else if (!require(state, equal_bytes(validation.span(), expected),
                            "complete owning result differs"))
            return;
    }
    label(state, std::span<char const>(bytes), std::span<char const>(expected), BATCH_SIZE);
    for (auto _ : state) {
        (void)_;
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            benchmark::ClobberMemory();
            auto output = evaluate();
            if constexpr (operation == Operation::compare_equal ||
                          operation == Operation::compare_unequal)
                benchmark::DoNotOptimize(output);
            else if constexpr (operation == Operation::borrowed_subspan) {
                benchmark::DoNotOptimize(output.data());
                benchmark::DoNotOptimize(output.size());
            } else {
                benchmark::DoNotOptimize(output.span().data());
                benchmark::DoNotOptimize(output.size());
            }
            benchmark::ClobberMemory();
        }
    }
    account(state, input.size(), BATCH_SIZE);
}

// Independent fixture encoders: never manufacture expected decoded bytes with the API under test.
std::string encode_hex(std::string_view bytes) {
    constexpr std::string_view DIGITS = "0123456789abcdef";
    std::string output;
    for (unsigned char byte : bytes) {
        output += DIGITS[byte >> 4];
        output += DIGITS[byte & 15];
    }
    return output;
}
std::string encode_base64(std::string_view bytes) {
    constexpr std::string_view ALPHABET =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string output;
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        auto remaining = bytes.size() - i;
        auto word = unsigned(static_cast<unsigned char>(bytes[i])) << 16;
        if (remaining > 1)
            word |= unsigned(static_cast<unsigned char>(bytes[i + 1])) << 8;
        if (remaining > 2)
            word |= unsigned(static_cast<unsigned char>(bytes[i + 2]));
        output += ALPHABET[(word >> 18) & 63];
        output += ALPHABET[(word >> 12) & 63];
        output += remaining > 1 ? ALPHABET[(word >> 6) & 63] : '=';
        output += remaining > 2 ? ALPHABET[word & 63] : '=';
    }
    return output;
}
void measure_decode(benchmark::State& state, bool base64, bool permissive) {
    auto expected = fixture(static_cast<std::size_t>(state.range(0)));
    auto encoded = base64 ? encode_base64(expected) : encode_hex(expected);
    if (permissive) {
        if (base64) {
            // Missing padding and a nonalphabet suffix terminate decoding without an error.
            while (encoded.ends_with('='))
                encoded.pop_back();
            encoded += "!ignored";
        } else {
            // Invalid hex nibbles map to zero; the final odd nibble is ignored.
            encoded[0] = '?';
            expected[0] = char(static_cast<unsigned char>(expected[0]) & 15);
            encoded += 'f';
        }
    }
    Star::String text{std::string_view(encoded)};
    auto evaluate = [&]() {
        return base64 ? Star::base64_decode(text.utf8()) : Star::hex_decode(text.utf8());
    };
    auto validation = evaluate();
    if (!require(state, equal_bytes(validation.span(), expected),
                 "complete decoded bytes differ from independent fixture"))
        return;
    label(state, std::span<char const>(encoded), validation.span(), BATCH_SIZE);
    for (auto _ : state) {
        (void)_;
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            auto output = evaluate();
            benchmark::DoNotOptimize(output.span().data());
            benchmark::DoNotOptimize(output.size());
            benchmark::ClobberMemory();
        }
    }
    account(state, encoded.size(), BATCH_SIZE);
}

// Native one-shot codecs are independent untimed fixture producers/validators.
// Full decompressed golden bytes are fixture(size), not a production round trip.
void measure_codec(benchmark::State& state, bool zstd, bool decompress) {
    auto golden = fixture(static_cast<std::size_t>(state.range(0)));
    std::string compressed(zstd ? ZSTD_compressBound(golden.size())
                                : zng_compressBound(golden.size()),
                           '\0');
    if (zstd) {
        auto size =
            ZSTD_compress(compressed.data(), compressed.size(), golden.data(), golden.size(), 3);
        if (!require(state, !ZSTD_isError(size), "independent zstd fixture compression failed"))
            return;
        compressed.resize(size);
    } else {
        auto size = compressed.size();
        auto status = zng_compress2(reinterpret_cast<unsigned char*>(compressed.data()), &size,
                                    reinterpret_cast<unsigned char const*>(golden.data()),
                                    golden.size(), Star::MEDIUM_COMPRESSION);
        if (!require(state, status == Z_OK, "independent zlib fixture compression failed"))
            return;
        compressed.resize(size);
    }
    auto input = ByteArray::from_string(decompress ? std::string_view(compressed)
                                                   : std::string_view(golden));
    auto evaluate = [&]() -> std::expected<ByteArray, StarException> {
        if (zstd)
            return decompress ? Star::ZstdCompression::decompress(input)
                              : Star::ZstdCompression::compress(input, 3);
        return decompress ? Star::decompress(input) : Star::compress(input);
    };
    auto validation = evaluate();
    if (!checked(state, validation))
        return;
    if (decompress) {
        if (!require(state, equal_bytes(validation->span(), golden),
                     "complete decompressed bytes differ from independent golden"))
            return;
    } else {
        std::string decoded(golden.size(), '\0');
        if (zstd) {
            auto size = ZSTD_decompress(decoded.data(), decoded.size(), validation->span().data(),
                                        validation->size());
            if (!require(state, !ZSTD_isError(size) && size == golden.size(),
                         "independent zstd result validation failed"))
                return;
        } else {
            auto size = decoded.size();
            auto status =
                zng_uncompress(reinterpret_cast<unsigned char*>(decoded.data()), &size,
                               reinterpret_cast<unsigned char const*>(validation->span().data()),
                               validation->size());
            if (!require(state, status == Z_OK && size == golden.size(),
                         "independent zlib result validation failed"))
                return;
        }
        if (!require(state, decoded == golden,
                     "complete compressed result does not decode to independent golden"))
            return;
    }
    state.SetLabel(
        std::format("fixture-fnv1a={:016x}; complete-result-fnv1a={:016x}; result-bytes={}; "
                    "decompressed-golden-fnv1a={:016x}; batch={}; ownership/destruction timed",
                    fingerprint(input.span()), fingerprint(validation->span()), validation->size(),
                    fingerprint(std::span<char const>(golden)), CODEC_BATCH_SIZE));
    for (auto _ : state) {
        (void)_;
        for (std::size_t i = 0; i != CODEC_BATCH_SIZE; ++i) {
            auto output = evaluate();
            if (!checked(state, output))
                return;
            benchmark::DoNotOptimize(output->span().data());
            benchmark::DoNotOptimize(output->size());
            benchmark::ClobberMemory();
        }
    }
    account(state, golden.size(), CODEC_BATCH_SIZE);
}

template <Operation operation>
void register_bytes(char const* name) {
    auto entry = benchmark::RegisterBenchmark(name, measure_bytes<operation>);
    entry->Arg(17)->Arg(4096);
    if constexpr (operation == Operation::append || operation == Operation::append_reserved)
        for (auto size : {51, 52, 53, 3327, 3328, 3329})
            entry->Arg(size);
}
}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int) {
        register_bytes<Operation::append>("ByteArray/AppendChunks13");
        register_bytes<Operation::append_reserved>("ByteArray/AppendChunks13Reserved");
        register_bytes<Operation::push_back>("ByteArray/PushBack");
        register_bytes<Operation::push_back_reserved>("ByteArray/PushBackReserved");
        register_bytes<Operation::terminated_text>("ByteArray/TerminatedText");
        register_bytes<Operation::insert>("ByteArray/InsertMiddle");
        register_bytes<Operation::combine_extend>("ByteArray/CombineExtend");
        register_bytes<Operation::compare_equal>("ByteArray/CompareEqual");
        register_bytes<Operation::compare_unequal>("ByteArray/CompareUnequalLast");
        register_bytes<Operation::owning_substr>("ByteArray/OwningSubstring");
        register_bytes<Operation::borrowed_subspan>("ByteArray/BorrowedSubspan");
        for (bool base64 : {false, true})
            for (bool permissive : {false, true}) {
                auto name = std::format("ByteArray/Decode/{}/{}", base64 ? "Base64" : "Hex",
                                        permissive ? "Permissive" : "Valid");
                benchmark::RegisterBenchmark(name.c_str(),
                                             [base64, permissive](benchmark::State& state) {
                                                 measure_decode(state, base64, permissive);
                                             })
                    ->Arg(17)
                    ->Arg(4096);
            }
        for (bool zstd : {false, true})
            for (bool decompress : {false, true}) {
                auto name = std::format("ByteArray/{}/{}", zstd ? "Zstd" : "Zlib",
                                        decompress ? "Decompress" : "Compress");
                benchmark::RegisterBenchmark(name.c_str(),
                                             [zstd, decompress](benchmark::State& state) {
                                                 measure_codec(state, zstd, decompress);
                                             })
                    ->Arg(17)
                    ->Arg(4096);
            }
        return 0;
    });
}
