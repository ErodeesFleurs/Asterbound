#include <benchmark/benchmark.h>

import std;
import star.format;
import star.native_runtime;
import star.benchmark_runner;
import star.random;
import star.string;
#ifdef ASTERBOUND_LRU_BEFORE
import star.lru_before;
import star.ttl_before;
#else
import star.lru_cache;
import star.ttl_cache;
#endif

namespace {
#ifdef ASTERBOUND_LRU_BEFORE
namespace cache_api = Star::LruBefore;
#else
namespace cache_api = Star;
#endif
using Star::String;

struct Payload {
    String name;
    std::array<std::uint64_t, 8> words;
    bool operator==(Payload const&) const = default;
};
using OwnedValue = std::shared_ptr<Payload const>;

struct Fingerprint {
    std::uint64_t value = 14695981039346656037ull;
    void add(std::uint64_t number) {
        for (unsigned shift = 0; shift != 64; shift += 8)
            value = (value ^ ((number >> shift) & 255)) * 1099511628211ull;
    }
    void add(String const& text) {
        add(text.utf8_size());
        for (unsigned char byte : text.utf8())
            value = (value ^ byte) * 1099511628211ull;
    }
    void add(Payload const& object) {
        add(object.name);
        for (auto word : object.words)
            add(word);
    }
};

struct Entry {
    String key;
    OwnedValue value;
    OwnedValue replacement;
};

struct Fixture {
    std::vector<Entry> entries;
    std::vector<std::size_t> permutation;
    Fingerprint hash;

    explicit Fixture(std::size_t capacity) {
        entries.reserve(capacity * 2);
        permutation.reserve(capacity);
        for (std::size_t i = 0; i != capacity * 2; ++i) {
            String key(std::format("statistics/event/{:08}/persistent-name", i));
            Payload original{key, {}};
            Payload replacement{String(std::format("updated/event/{:08}/persistent-name", i)), {}};
            for (std::size_t word = 0; word != original.words.size(); ++word) {
                original.words[word] =
                    (i + 1) * 0x9e3779b97f4a7c15ull ^ (word + 7) * 0xd6e8feb86659fd93ull;
                replacement.words[word] = original.words[word] ^ 0xa5a5f00dcafebeefull;
            }
            hash.add(key);
            hash.add(original);
            hash.add(replacement);
            entries.push_back({std::move(key), std::make_shared<Payload const>(std::move(original)),
                               std::make_shared<Payload const>(std::move(replacement))});
        }
        // 17 is coprime to every registered capacity, including 1000 and 20000.
        for (std::size_t i = 0; i != capacity; ++i) {
            permutation.push_back(i * 17 % capacity);
            hash.add(permutation.back());
        }
    }
};

enum class Operation { hit, peek, full_miss, assign, insert_trim, shrink };

template <bool hashed>
using LruCache = std::conditional_t<hashed, cache_api::HashLruCache<String, OwnedValue>,
                                    cache_api::LruCache<String, OwnedValue>>;

// No payload allocation is hidden in the producer: fixtures own immutable
// objects before timing. Cache node/key allocation and shared ownership copies
// remain inside the measured operation, using the production BlockAllocator.
template <typename Cache>
concept fixture_cache = requires(Cache& cache, Cache const& observed, String const& key,
                                 OwnedValue value, std::size_t capacity) {
    requires std::same_as<typename Cache::key_type, String>;
    requires std::same_as<typename Cache::mapped_type, OwnedValue>;
    cache.clear();
    cache.set_capacity(capacity);
    cache.insert_or_assign(key, value);
    observed.keys();
    { observed.size() } -> std::same_as<std::size_t>;
    {
        observed.find_ref(key)
    } -> std::same_as<std::optional<std::reference_wrapper<OwnedValue const>>>;
};

template <Operation op>
concept lru_workload =
    op == Operation::hit || op == Operation::peek || op == Operation::full_miss ||
    op == Operation::assign || op == Operation::insert_trim || op == Operation::shrink;

void consume(OwnedValue const& value) {
    auto returned = value;
    benchmark::DoNotOptimize(returned);
    benchmark::DoNotOptimize(returned->words[3]);
}

template <fixture_cache Cache>
bool fill(Cache& cache, Fixture const& input, std::size_t capacity) {
    cache.clear();
    cache.set_capacity(capacity);
    for (std::size_t i = 0; i != capacity; ++i) {
        auto const& item = input.entries[i];
        if constexpr (std::same_as<decltype(cache.insert_or_assign(item.key, item.value)), void>) {
            cache.insert_or_assign(item.key, item.value);
        } else {
            if (!cache.insert_or_assign(item.key, item.value))
                return false;
        }
    }
    return true;
}

// Full ordered keys AND every byte/word of every resident payload are checked.
// Expected order comes from the workload's complete sweeps, not another LRU.
// TTL timestamps are deliberately excluded: they are not consumer-visible data.
template <fixture_cache Cache>
bool validate(Cache const& cache, Fixture const& input, std::span<std::size_t const> expected,
              bool replacement, Fingerprint& content) {
    auto keys = cache.keys();
    if (cache.size() != expected.size() || keys.size() != expected.size())
        return false;
    content.add(expected.size());
    for (std::size_t i = 0; i != expected.size(); ++i) {
        auto const& item = input.entries[expected[i]];
        auto const& wanted = replacement ? item.replacement : item.value;
        if (keys[i] != item.key)
            return false;
        auto actual = cache.find_ref(item.key);
        if (!actual || !actual->get() || *actual->get() != *wanted)
            return false;
        content.add(keys[i]);
        content.add(*actual->get());
    }
    return true;
}

void label(benchmark::State& state, Fixture const& input, Fingerprint content,
           std::size_t operations, std::string_view detail) {
    state.SetLabel(std::format("fixture-fnv1a={:016x}; complete-content-fnv1a={:016x}; batch={}; "
                               "ns/batch (divide by batch for amortized "
                               "ns/item); "
                               "String/shared_ptr<const payload>; prebuilt keys/payloads; node/key "
                               "allocation+shared_ptr copy/release included; "
                               "payload allocation, setup, reset, complete validation and "
                               "destruction excluded; BlockAllocator/1024; {}",
                               input.hash.value, content.value, operations, detail));
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(operations));
}

template <Operation op, fixture_cache Cache>
requires lru_workload<op>
bool apply(Cache& cache, Fixture const& input, std::size_t capacity, std::size_t window,
           std::uint64_t& produced) {
    if constexpr (op == Operation::shrink) {
        cache.set_capacity(capacity / 2);
    } else {
        for (std::size_t i = 0; i != capacity; ++i) {
            auto index = (op == Operation::hit || op == Operation::assign || op == Operation::peek)
                             ? input.permutation[i]
                             : window * capacity + i;
            auto const& item = input.entries[index];
            if constexpr (op == Operation::hit || op == Operation::full_miss) {
                auto result = cache.get(item.key, [&](String const&) {
                    ++produced;
                    return item.value;
                });
                if (!result)
                    return false;
                consume(result->get());
            } else if constexpr (op == Operation::peek) {
                auto result = std::as_const(cache).find_ref(item.key);
                if (!result)
                    return false;
                consume(result->get());
            } else if constexpr (op == Operation::assign) {
                cache.insert_or_assign(item.key, item.replacement);
            } else if constexpr (op == Operation::insert_trim) {
                cache.insert_or_assign(item.key, item.value);
            }
        }
        if constexpr (op == Operation::insert_trim)
            cache.set_capacity(capacity);  // set is deliberately not a hard limit.
    }
    benchmark::DoNotOptimize(cache);
    benchmark::ClobberMemory();
    return true;
}

template <Operation op>
requires lru_workload<op>
std::vector<std::size_t> expected_order(Fixture const& input, std::size_t capacity,
                                        std::size_t window) {
    if constexpr (op == Operation::hit || op == Operation::assign)
        return input.permutation;
    std::vector<std::size_t> result;
    auto start = op == Operation::shrink ? capacity / 2 : window * capacity;
    auto count = op == Operation::shrink ? capacity / 2 : capacity;
    for (std::size_t i = 0; i != count; ++i)
        result.push_back(start + i);
    return result;
}

template <bool hashed, Operation op>
requires lru_workload<op>
void bm_lru(benchmark::State& state) {
    auto runtime = Star::NativeRuntime::create();
    if (!runtime) {
        state.SkipWithError(runtime.error().what());
        return;
    }
    auto capacity = static_cast<std::size_t>(state.range(0));
    Fixture input(capacity);
    LruCache<hashed> cache(capacity);
    if (!fill(cache, input, capacity)) {
        state.SkipWithError("LRU fixture fill failed");
        return;
    }
    constexpr bool ALTERNATING = op == Operation::full_miss || op == Operation::insert_trim;
    std::size_t window = ALTERNATING ? 1 : 0;
    std::uint64_t produced = 0;
    auto check = [&] {
        Fingerprint content;
        auto expected = expected_order<op>(input, capacity, window);
        if (!validate(std::as_const(cache), input, expected, op == Operation::assign, content)) {
            state.SkipWithError("Complete LRU content/order differs from sweep contract");
            return false;
        }
        return true;
    };
    if (!apply<op>(cache, input, capacity, window, produced) || !check() ||
        produced != (op == Operation::full_miss ? capacity : 0)) {
        state.SkipWithError("LRU untimed sweep or producer count failed");
        return;
    }
    if (!fill(cache, input, capacity)) {
        state.SkipWithError("LRU reset failed");
        return;
    }
    produced = 0;
    window = 0;
    for (auto _ : state) {
        (void)_;
        if constexpr (op == Operation::shrink) {
            state.PauseTiming();
            bool ready = fill(cache, input, capacity);
            state.ResumeTiming();
            if (!ready) {
                state.SkipWithError("LRU shrink reset failed");
                return;
            }
        }
        if constexpr (ALTERNATING)
            window ^= 1;
        if (!apply<op>(cache, input, capacity, window, produced)) {
            state.SkipWithError("LRU timed sweep failed");
            return;
        }
    }
    if (!check())
        return;
    auto expectedProduced = op == Operation::full_miss ? state.iterations() * capacity : 0;
    if (produced != expectedProduced) {
        state.SkipWithError("LRU timed producer count differs");
        return;
    }
    // Calibration chooses different iteration counts before/after. Validate the
    // actual timed state above, then canonicalize alternating rows OFF the clock
    // so the reported complete-content hash is directly comparable across runs.
    if constexpr (ALTERNATING) {
        if (window == 0) {
            window = 1;
            if (!apply<op>(cache, input, capacity, window, produced)) {
                state.SkipWithError("LRU untimed canonical sweep failed");
                return;
            }
        }
    }
    Fingerprint content;
    auto expected = expected_order<op>(input, capacity, window);
    if (!validate(std::as_const(cache), input, expected, op == Operation::assign, content)) {
        state.SkipWithError("LRU final complete validation failed");
        return;
    }
    label(state, input, content, op == Operation::shrink ? capacity / 2 : capacity,
          op == Operation::insert_trim ? "batch inserts capacity entries then one explicit trim"
          : op == Operation::shrink
              ? "one set_capacity call; batch counts evicted entries; untimed refill"
              : "one complete capacity sweep; hits/assign use a coprime permutation");
}

enum class TtlOperation { hit_no_refresh, hit_refresh, cleanup_keep, cleanup_drop };

template <TtlOperation op>
concept ttl_workload = op == TtlOperation::hit_no_refresh || op == TtlOperation::hit_refresh ||
                       op == TtlOperation::cleanup_keep || op == TtlOperation::cleanup_drop;

template <TtlOperation op>
requires ttl_workload<op>
void bm_ttl(benchmark::State& state) {
    auto runtime = Star::NativeRuntime::create();
    if (!runtime) {
        state.SkipWithError(runtime.error().what());
        return;
    }
    auto capacity = static_cast<std::size_t>(state.range(0));
    Fixture input(capacity);
    Star::RandomService random(0x5a17);
    constexpr bool CLEANUP = op == TtlOperation::cleanup_keep || op == TtlOperation::cleanup_drop;
    cache_api::HashTtlCache<String, OwnedValue> cache(random,
                                                      CLEANUP ? std::chrono::milliseconds(-1)
                                                              : std::chrono::milliseconds(86400000),
                                                      std::chrono::milliseconds(CLEANUP ? 0 : 17),
                                                      capacity, op == TtlOperation::hit_refresh);
    if (!fill(cache, input, capacity)) {
        state.SkipWithError("TTL fixture fill failed");
        return;
    }
    std::uint64_t produced = 0;
    auto sweep = [&] {
        if constexpr (op == TtlOperation::cleanup_keep) {
            cache.cleanup([](String const&, OwnedValue const&) { return true; });
        } else if constexpr (op == TtlOperation::cleanup_drop) {
            cache.cleanup();
        } else {
            return apply<Operation::hit>(cache, input, capacity, 0, produced);
        }
        return true;
    };
    std::vector<std::size_t> expected;
    if constexpr (!CLEANUP)
        expected = input.permutation;
    else if constexpr (op == TtlOperation::cleanup_keep)
        for (std::size_t i = 0; i != capacity; ++i)
            expected.push_back(i);
    auto check = [&](Fingerprint& content) {
        if (produced != 0 || !validate(std::as_const(cache), input, expected, false, content)) {
            state.SkipWithError("Complete TTL content/order or hit producer count differs");
            return false;
        }
        return true;
    };
    Fingerprint preflight;
    if (!sweep() || !check(preflight))
        return;
    if (!fill(cache, input, capacity)) {
        state.SkipWithError("TTL reset failed");
        return;
    }
    for (auto _ : state) {
        (void)_;
        if constexpr (op == TtlOperation::cleanup_drop) {
            state.PauseTiming();
            bool ready = fill(cache, input, capacity);
            state.ResumeTiming();
            if (!ready) {
                state.SkipWithError("TTL cleanup reset failed");
                return;
            }
        }
        if (!sweep()) {
            state.SkipWithError("TTL hit/cleanup failed");
            return;
        }
        benchmark::DoNotOptimize(cache);
        benchmark::ClobberMemory();
    }
    Fingerprint content;
    if (!check(content))
        return;
    label(state, input, content, capacity,
          CLEANUP ? "TTL seed=23063; smear=0ms; ttl=-1ms; one cleanup call/batch; refresh-filter "
                    "keep or no-filter erase"
                  : "TTL seed=23063; smear=17ms; ttl=24h; refresh on/off named in row; no "
                    "read-time expiry");
}

#define LRU_CASE(HASHED, OP, NAME)                                                                 \
    BENCHMARK_TEMPLATE(bm_lru, HASHED, Operation::OP)                                              \
        ->Name("Lru/" NAME)                                                                        \
        ->Arg(64)                                                                                  \
        ->Arg(256)                                                                                 \
        ->Arg(1000)                                                                                \
        ->Arg(20000)
#define LRU_FAMILY(HASHED, NAME)                                                                   \
    LRU_CASE(HASHED, hit, NAME "/Hit");                                                            \
    LRU_CASE(HASHED, peek, NAME "/ConstPeek");                                                     \
    LRU_CASE(HASHED, full_miss, NAME "/FullMiss");                                                 \
    LRU_CASE(HASHED, assign, NAME "/InsertOrAssignUpdate");                                        \
    LRU_CASE(HASHED, insert_trim, NAME "/InsertThenTrim");                                         \
    LRU_CASE(HASHED, shrink, NAME "/ShrinkHalf")

LRU_FAMILY(false, "Ordered");
LRU_FAMILY(true, "Hash");
#undef LRU_FAMILY
#undef LRU_CASE

BENCHMARK_TEMPLATE(bm_ttl, TtlOperation::hit_no_refresh)->Name("Ttl/Hash/HitRefreshOff")->Arg(256);
BENCHMARK_TEMPLATE(bm_ttl, TtlOperation::hit_refresh)->Name("Ttl/Hash/HitRefreshOn")->Arg(256);
BENCHMARK_TEMPLATE(bm_ttl, TtlOperation::cleanup_keep)->Name("Ttl/Hash/CleanupKeep")->Arg(256);
BENCHMARK_TEMPLATE(bm_ttl, TtlOperation::cleanup_drop)->Name("Ttl/Hash/CleanupDrop")->Arg(256);
}  // namespace

int main(int argc, char** argv) {
    // Retain this family's default reporter and historical non-fatal skips.
    return Star::run_benchmarks(argc, argv,
                                {.requireMatches = false, .checkBenchmarkErrors = false});
}
