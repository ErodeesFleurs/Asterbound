#include <benchmark/benchmark.h>
#include <cstdio>

import std;
import star.block_allocator;
import star.small_vector;
import star.format;
import star.benchmark_runner;

namespace {
namespace allocator_api = Star;
namespace vector_api = Star;

constexpr std::size_t SMALL_BATCH = 64;
constexpr std::uint64_t GUARD_VALUE = 0x94e7a9f10c38bd62ull;

struct TinyValue {
    std::uint8_t byte;
    bool operator==(TinyValue const&) const = default;
};
struct OddValue {
    std::array<std::uint8_t, 3> bytes;
    bool operator==(OddValue const&) const = default;
};
struct alignas(64) AlignedValue {
    std::array<std::uint64_t, 8> words;
    AlignedValue() = default;
    AlignedValue(std::uint64_t number) {
        for (std::size_t i = 0; i != words.size(); ++i)
            words[i] = number ^ ((i + 1) * 0x9e3779b97f4a7c15ull);
    }
    bool operator==(AlignedValue const&) const = default;
};
static_assert(sizeof(TinyValue) == 1 && sizeof(OddValue) == 3 && alignof(AlignedValue) == 64);

template <typename T>
concept benchmark_value = std::same_as<T, TinyValue> || std::same_as<T, OddValue> ||
                          std::same_as<T, std::uint64_t> || std::same_as<T, AlignedValue>;
template <typename T>
concept vector_value = std::same_as<T, std::uint64_t> || std::same_as<T, AlignedValue>;

constexpr std::uint32_t number(std::size_t index) {
    return static_cast<std::uint32_t>(1009 + index * 17);
}

template <benchmark_value T>
T make_value(std::uint64_t value) {
    if constexpr (std::same_as<T, TinyValue>)
        return {static_cast<std::uint8_t>(value)};
    else if constexpr (std::same_as<T, OddValue>)
        return {{{static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8),
                  static_cast<std::uint8_t>(value >> 16)}}};
    else
        return T(value);
}

struct Fingerprint {
    std::uint64_t value = 14695981039346656037ull;
    void add(std::uint64_t word) {
        for (unsigned shift = 0; shift != 64; shift += 8)
            value = (value ^ ((word >> shift) & 255)) * 1099511628211ull;
    }
    template <benchmark_value T>
    void add_value(T const& object) {
        if constexpr (std::same_as<T, TinyValue>)
            add(object.byte);
        else if constexpr (std::same_as<T, OddValue>) {
            for (auto byte : object.bytes)
                add(byte);
        } else if constexpr (std::same_as<T, AlignedValue>) {
            for (auto word : object.words)
                add(word);
        } else
            add(object);
    }
};

template <typename T>
concept guard_comparable =
    requires(T const& left, T const& right) { (left == right) ? true : false; };

template <guard_comparable T>
bool guard_equal(T const& left, T const& right) {
    return (left == right) ? true : false;
}

template <benchmark_value T>
bool guard_equal(std::optional<std::reference_wrapper<T>> const& left,
                 std::optional<std::reference_wrapper<T>> const& right) {
    return left.has_value() == right.has_value() &&
           (!left || std::addressof(left->get()) == std::addressof(right->get()));
}

// Guard elements live in the same allocation as the fixture/output array.
// They detect indexing overruns; they are not claims about allocator redzones.
// Allocator-owned objects are borrowed only through reference_wrapper below.
template <typename T>
concept guarded_value =
    std::default_initializable<T> && std::copyable<T> && requires(T const& left, T const& right) {
        { guard_equal(left, right) } -> std::same_as<bool>;
    };

template <guarded_value T>
class GuardedArray {
public:
    GuardedArray(std::size_t size, T sentinel)
        : storage_(size + 2),
          sentinel_(std::move(sentinel)) {
        storage_.front() = sentinel_;
        storage_.back() = sentinel_;
    }
    std::span<T> elements() {
        return std::span(storage_).subspan(1, storage_.size() - 2);
    }
    std::span<T const> elements() const {
        return std::span(storage_).subspan(1, storage_.size() - 2);
    }
    bool intact() const {
        return guard_equal(storage_.front(), sentinel_) && guard_equal(storage_.back(), sentinel_);
    }
private:
    std::vector<T> storage_;
    T sentinel_;
};

template <benchmark_value T>
struct Fixture {
    GuardedArray<T> values;
    GuardedArray<std::size_t> order;
    Fingerprint hash;

    explicit Fixture(std::size_t count)
        : values(count * 2, make_value<T>(GUARD_VALUE)),
          order(count, static_cast<std::size_t>(GUARD_VALUE)) {
        for (std::size_t i = 0; i != values.elements().size(); ++i) {
            values.elements()[i] = make_value<T>(number(i));
            hash.add_value(values.elements()[i]);
        }
        std::iota(order.elements().begin(), order.elements().end(), 0);
        // Fixed Fisher-Yates permutation, independent of libc++ random engines.
        std::uint64_t random = 0xd6e8feb86659fd93ull;
        for (std::size_t i = count; i > 1; --i) {
            random ^= random << 13;
            random ^= random >> 7;
            random ^= random << 17;
            std::swap(order.elements()[i - 1], order.elements()[random % i]);
        }
        for (auto index : order.elements())
            hash.add(index);
    }
    bool intact() const {
        return values.intact() && order.intact();
    }
};

bool require(benchmark::State& state, bool condition) {
    if (!condition)
        state.SkipWithError(
            "complete values/order, alignment, family identity or boundary sentinel differs");
    return condition;
}

void label(benchmark::State& state, Fingerprint input, Fingerprint output, std::size_t batch,
           std::string_view detail) {
    state.SetLabel(std::format("fixture-fnv1a={:016x}; complete-content-fnv1a={:016x}; batch={}; "
                               "ns/batch (divide by batch for "
                               "amortized ns/item); fixture allocation, complete validation and "
                               "fingerprints excluded; {}",
                               input.value, output.value, batch, detail));
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(batch));
}

enum class MetadataOperation { empty, rebind };
template <MetadataOperation op>
concept metadata_workload = op == MetadataOperation::empty || op == MetadataOperation::rebind;

template <benchmark_value T, MetadataOperation op>
requires metadata_workload<op>
void measure_metadata(benchmark::State& state) {
    using allocator_type = allocator_api::BlockAllocator<T, 1024>;
    using BaseType = allocator_api::BlockAllocator<std::uint32_t, 1024>;
    std::array<std::optional<BaseType>, SMALL_BATCH> bases;
    std::array<std::optional<allocator_type>, SMALL_BATCH> output;
    auto reset = [&] {
        for (auto& item : output)
            item.reset();
        if constexpr (op == MetadataOperation::rebind)
            for (auto& base : bases) {
                base.reset();
                base.emplace();
            }
    };
    auto apply = [&] {
        for (std::size_t i = 0; i != SMALL_BATCH; ++i) {
            if constexpr (op == MetadataOperation::empty)
                output[i].emplace();
            else
                output[i].emplace(*bases[i]);
            benchmark::DoNotOptimize(*output[i]);
        }
        benchmark::ClobberMemory();
    };
    auto validate = [&] {
        for (std::size_t i = 0; i != SMALL_BATCH; ++i) {
            if (!output[i])
                return false;
            auto copy = *output[i];
            if (!(copy == *output[i]))
                return false;
            if constexpr (op == MetadataOperation::rebind) {
                BaseType back(*output[i]);
                if (!(back == *bases[i]))
                    return false;
            }
        }
        return true;
    };
    reset();
    apply();
    if (!require(state, validate()))
        return;
    reset();
    for (auto _ : state) {
        (void)_;
        apply();
        state.PauseTiming();
        bool valid = validate();
        reset();
        state.ResumeTiming();
        if (!require(state, valid))
            return;
    }
    Fingerprint input;
    input.add(sizeof(T));
    input.add(alignof(T));
    Fingerprint outputHash;
    for (std::size_t i = 0; i != SMALL_BATCH; ++i) {
        outputHash.add(i);
        outputHash.add(1);
    }
    label(state, input, outputHash, SMALL_BATCH,
          op == MetadataOperation::empty ? "64 independent allocator constructions included; "
                                           "allocation(1), destruction and reset excluded"
                                         : "64 first cross-type rebind constructions included; "
                                           "source construction, destruction and reset excluded");
}

enum class PoolOperation { cold_single, reuse, random_release };
template <PoolOperation op>
concept pool_workload = op == PoolOperation::cold_single || op == PoolOperation::reuse ||
                        op == PoolOperation::random_release;

template <benchmark_value T, std::size_t blockSize, PoolOperation op>
requires pool_workload<op> && (blockSize > 0)
void measure_pool(benchmark::State& state) {
    using allocator_type = allocator_api::BlockAllocator<T, blockSize>;
    using Traits = std::allocator_traits<allocator_type>;
    auto count =
        op == PoolOperation::cold_single ? SMALL_BATCH : static_cast<std::size_t>(state.range(0));
    Fixture<T> input(count);
    // The pool owns storage; these optional references own no allocations.
    T sentinel = make_value<T>(GUARD_VALUE);
    using Borrow = std::optional<std::reference_wrapper<T>>;
    GuardedArray<Borrow> live(count, std::ref(sentinel));
    GuardedArray<std::uintptr_t> addresses(count, static_cast<std::uintptr_t>(GUARD_VALUE));
    auto owners =
        std::vector<std::optional<allocator_type>>(op == PoolOperation::cold_single ? count : 1);
    auto reset = [&] {
        for (auto& owner : owners) {
            owner.reset();
            owner.emplace();
        }
    };
    auto allocator = [&](std::size_t index) -> allocator_type& {
        if constexpr (op == PoolOperation::cold_single)
            return *owners[index];
        else
            return *owners[0];
    };
    auto allocate = [&] {
        benchmark::DoNotOptimize(input.values.elements().data());
        benchmark::ClobberMemory();
        for (std::size_t i = 0; i != count; ++i) {
            auto& owner = allocator(i);
            auto address = Traits::allocate(owner, 1);
            Traits::construct(owner, address, input.values.elements()[i]);
            live.elements()[i] = std::ref(*address);
            benchmark::DoNotOptimize(address);
        }
        benchmark::ClobberMemory();
    };
    auto release = [&] {
        for (std::size_t position = 0; position != count; ++position) {
            auto index = op == PoolOperation::random_release ? input.order.elements()[position]
                                                             : count - 1 - position;
            auto& owner = allocator(index);
            auto address = std::addressof(live.elements()[index]->get());
            Traits::destroy(owner, address);
            Traits::deallocate(owner, address, 1);
            live.elements()[index].reset();
            benchmark::DoNotOptimize(owner);
        }
        benchmark::ClobberMemory();
    };
    auto validate = [&](Fingerprint& result) {
        if (!input.intact() || !live.intact() || !addresses.intact() ||
            sentinel != make_value<T>(GUARD_VALUE))
            return false;
        for (std::size_t i = 0; i != count; ++i) {
            if (!live.elements()[i])
                return false;
            auto const& object = live.elements()[i]->get();
            if (object != make_value<T>(number(i)) ||
                reinterpret_cast<std::uintptr_t>(std::addressof(object)) % alignof(T) != 0)
                return false;
            result.add_value(object);
            addresses.elements()[i] = reinterpret_cast<std::uintptr_t>(std::addressof(object));
        }
        std::ranges::sort(addresses.elements());
        for (std::size_t i = 1; i != count; ++i)
            if (addresses.elements()[i] - addresses.elements()[i - 1] < sizeof(T))
                return false;
        return true;
    };
    reset();
    allocate();
    Fingerprint content;
    bool valid = validate(content);
    release();
    if (!require(state, valid))
        return;
    if constexpr (op == PoolOperation::cold_single)
        reset();
    for (auto _ : state) {
        (void)_;
        allocate();
        state.PauseTiming();
        Fingerprint ignored;
        valid = validate(ignored);
        if constexpr (op == PoolOperation::cold_single) {
            release();
            reset();
            state.ResumeTiming();
        } else {
            state.ResumeTiming();
            release();
        }
        if (!require(state, valid))
            return;
    }
    if (!require(state, input.intact() && live.intact() &&
                            std::ranges::all_of(live.elements(),
                                                [](Borrow const& item) { return !item; })))
        return;
    label(state, input.hash, content, count,
          op == PoolOperation::cold_single
              ? "64 fresh pools; allocate(1)+allocator_traits::construct included; "
                "destroy/deallocate, pool destruction/reset excluded"
          : op == PoolOperation::reuse
              ? "warm retained block; allocate(1)+construct+reverse destroy/deallocate "
                "included; pool destruction/reset excluded"
              : "allocate(1)+construct+fixed random destroy/deallocate included; first sweep "
                "untimed; pool destruction/reset excluded");
}

template <bool ordered>
using NodeContainer = std::conditional_t<
    ordered,
    std::map<std::uint64_t, std::uint64_t, std::less<std::uint64_t>,
             allocator_api::BlockAllocator<std::pair<std::uint64_t const, std::uint64_t>, 1024>>,
    std::list<std::uint64_t, allocator_api::BlockAllocator<std::uint64_t, 1024>>>;

enum class NodeOperation { cold, churn };
template <NodeOperation op>
concept node_workload = op == NodeOperation::cold || op == NodeOperation::churn;

template <bool ordered, NodeOperation op>
requires node_workload<op>
void measure_nodes(benchmark::State& state) {
    auto count = static_cast<std::size_t>(state.range(0));
    Fixture<std::uint64_t> input(count);
    std::optional<NodeContainer<ordered>> nodes;
    auto fill = [&] {
        nodes.emplace();
        for (auto index : input.order.elements()) {
            if constexpr (ordered)
                nodes->emplace(index, input.values.elements()[index]);
            else
                nodes->push_back(input.values.elements()[index]);
        }
        benchmark::DoNotOptimize(*nodes);
        benchmark::ClobberMemory();
    };
    auto churn = [&](std::size_t window) {
        for (auto index : input.order.elements()) {
            auto replacement = window * count + index;
            if constexpr (ordered) {
                nodes->erase((window ^ 1) * count + index);
                nodes->emplace(replacement, input.values.elements()[replacement]);
            } else {
                nodes->pop_front();
                nodes->push_back(input.values.elements()[replacement]);
            }
        }
        benchmark::DoNotOptimize(*nodes);
        benchmark::ClobberMemory();
    };
    auto validate = [&](std::size_t window, Fingerprint& result) {
        if (!input.intact() || !nodes || nodes->size() != count)
            return false;
        std::size_t position = 0;
        for (auto const& item : *nodes) {
            auto index = window * count + (ordered ? position : input.order.elements()[position]);
            if constexpr (ordered) {
                if (item.first != index || item.second != number(index))
                    return false;
                result.add(item.first);
                result.add(item.second);
            } else {
                if (item != number(index))
                    return false;
                result.add(item);
            }
            ++position;
        }
        return true;
    };
    fill();
    std::size_t window = 0;
    if constexpr (op == NodeOperation::churn) {
        window = 1;
        churn(window);
    }
    Fingerprint content;
    if (!require(state, validate(window, content)))
        return;
    nodes.reset();
    window = 0;
    if constexpr (op == NodeOperation::churn)
        fill();
    for (auto _ : state) {
        (void)_;
        if constexpr (op == NodeOperation::cold)
            fill();
        else {
            window ^= 1;
            churn(window);
        }
        state.PauseTiming();
        Fingerprint ignored;
        bool valid = validate(window, ignored);
        if constexpr (op == NodeOperation::cold)
            nodes.reset();
        state.ResumeTiming();
        if (!require(state, valid))
            return;
    }
    // The timed iteration count may differ across builds. Canonicalize the
    // alternating churn state off-clock before producing a comparable hash.
    if constexpr (op == NodeOperation::churn) {
        if (window == 0)
            churn(1);
        content = {};
        if (!require(state, validate(1, content)))
            return;
    }
    label(state, input.hash, content, count,
          op == NodeOperation::cold
              ? "default std node allocator; container construction+node insert/allocation "
                "included; clear/destruction/reset excluded"
              : "warm real std nodes; full erase+insert sweep included (map lookup included); "
                "clear/destruction/reset excluded");
}

enum class VectorOperation { push, initializer, cross_copy, range, fill, copy };
template <VectorOperation op>
concept vector_workload = op == VectorOperation::push || op == VectorOperation::initializer ||
                          op == VectorOperation::cross_copy || op == VectorOperation::range ||
                          op == VectorOperation::fill || op == VectorOperation::copy;

template <vector_value T, VectorOperation op>
requires vector_workload<op>
void measure_vector(benchmark::State& state) {
    using VectorType = vector_api::SmallVector<T, 8>;
    auto count = op == VectorOperation::initializer ? std::size_t(9)
                                                    : static_cast<std::size_t>(state.range(0));
    Fixture<T> input(count);
    VectorType source(input.values.elements().begin(), input.values.elements().begin() + count);
    vector_api::SmallVector<std::uint32_t, 8> crossSource;
    for (std::size_t i = 0; i != count; ++i)
        crossSource.push_back(number(i));
    struct GuardedVector {
        std::uint64_t before = GUARD_VALUE;
        std::optional<VectorType> object;
        std::uint64_t after = GUARD_VALUE;
    };
    std::array<GuardedVector, SMALL_BATCH> output;
    auto construct = [&] {
        benchmark::DoNotOptimize(input.values.elements().data());
        benchmark::DoNotOptimize(source);
        benchmark::DoNotOptimize(crossSource);
        benchmark::ClobberMemory();
        for (auto& holder : output) {
            auto& slot = holder.object;
            if constexpr (op == VectorOperation::push) {
                slot.emplace();
                for (std::size_t i = 0; i != count; ++i)
                    slot->push_back(input.values.elements()[i]);
            } else if constexpr (op == VectorOperation::initializer) {
                auto values = input.values.elements();
                slot.emplace(std::initializer_list<T>{values[0], values[1], values[2], values[3],
                                                      values[4], values[5], values[6], values[7],
                                                      values[8]});
            } else if constexpr (op == VectorOperation::cross_copy)
                slot.emplace(crossSource);
            else if constexpr (op == VectorOperation::range)
                slot.emplace(input.values.elements().begin(),
                             input.values.elements().begin() + count);
            else if constexpr (op == VectorOperation::fill)
                slot.emplace(count, input.values.elements()[0]);
            else
                slot.emplace(source);
            benchmark::DoNotOptimize(*slot);
        }
        benchmark::ClobberMemory();
    };
    auto reset = [&] {
        for (auto& holder : output)
            holder.object.reset();
    };
    auto validate = [&](Fingerprint& result) {
        if (!input.intact())
            return false;
        for (auto const& holder : output) {
            if (holder.before != GUARD_VALUE || holder.after != GUARD_VALUE)
                return false;
            auto const& slot = holder.object;
            if (!slot || slot->size() != count ||
                static_cast<std::size_t>(slot->end() - slot->begin()) != count ||
                reinterpret_cast<std::uintptr_t>(std::to_address(slot->begin())) % alignof(T) != 0)
                return false;
            for (std::size_t i = 0; i != count; ++i) {
                auto expected = make_value<T>(number(op == VectorOperation::fill ? 0 : i));
                if ((*slot)[i] != expected)
                    return false;
                result.add_value((*slot)[i]);
            }
        }
        // Check every source value as well as the destination and its boundaries.
        if (source.size() != count || crossSource.size() != count)
            return false;
        for (std::size_t i = 0; i != count; ++i)
            if (source[i] != make_value<T>(number(i)) || crossSource[i] != number(i))
                return false;
        return true;
    };
    construct();
    Fingerprint content;
    bool valid = validate(content);
    reset();
    if (!require(state, valid))
        return;
    for (auto _ : state) {
        (void)_;
        construct();
        state.PauseTiming();
        Fingerprint ignored;
        valid = validate(ignored);
        reset();
        state.ResumeTiming();
        if (!require(state, valid))
            return;
    }
    if (!require(state, std::ranges::all_of(output, [](GuardedVector const& holder) {
                     return holder.before == GUARD_VALUE && holder.after == GUARD_VALUE &&
                            !holder.object;
                 })))
        return;
    label(state, input.hash, content, SMALL_BATCH,
          "SmallVector<T,8>; 64 complete vector constructions, element copies/moves and spill "
          "allocations included; "
          "clear/destruction/reset excluded; amortized ns/vector, not ns/element");
}

template <benchmark_value T>
void register_pool(std::string_view type) {
    benchmark::RegisterBenchmark(std::format("BlockAllocator/{}/Empty", type).c_str(),
                                 measure_metadata<T, MetadataOperation::empty>);
    benchmark::RegisterBenchmark(std::format("BlockAllocator/{}/RebindCold", type).c_str(),
                                 measure_metadata<T, MetadataOperation::rebind>);
    benchmark::RegisterBenchmark(std::format("BlockAllocator/{}/AllocateCold", type).c_str(),
                                 measure_pool<T, 1024, PoolOperation::cold_single>);
    benchmark::RegisterBenchmark(std::format("BlockAllocator/{}/Reuse/1024", type).c_str(),
                                 measure_pool<T, 1024, PoolOperation::reuse>)
        ->Arg(64);
    benchmark::RegisterBenchmark(std::format("BlockAllocator/{}/RandomRelease/4", type).c_str(),
                                 measure_pool<T, 4, PoolOperation::random_release>)
        ->Arg(257);
}

template <vector_value T>
void register_vectors(std::string_view type) {
    benchmark::RegisterBenchmark(std::format("SmallVector/{}/Push", type).c_str(),
                                 measure_vector<T, VectorOperation::push>)
        ->Arg(8)
        ->Arg(9)
        ->Arg(64);
    benchmark::RegisterBenchmark(std::format("SmallVector/{}/Initializer", type).c_str(),
                                 measure_vector<T, VectorOperation::initializer>);
    benchmark::RegisterBenchmark(std::format("SmallVector/{}/CrossCopy", type).c_str(),
                                 measure_vector<T, VectorOperation::cross_copy>)
        ->Arg(64);
    benchmark::RegisterBenchmark(std::format("SmallVector/{}/KnownLengthRange", type).c_str(),
                                 measure_vector<T, VectorOperation::range>)
        ->Arg(64);
    benchmark::RegisterBenchmark(std::format("SmallVector/{}/KnownLengthFill", type).c_str(),
                                 measure_vector<T, VectorOperation::fill>)
        ->Arg(64);
    benchmark::RegisterBenchmark(std::format("SmallVector/{}/Copy", type).c_str(),
                                 measure_vector<T, VectorOperation::copy>)
        ->Arg(64);
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int) {
        register_pool<TinyValue>("Tiny1");
        register_pool<OddValue>("Odd3");
        register_pool<std::uint64_t>("U64");
        register_pool<AlignedValue>("Align64");
        benchmark::RegisterBenchmark("BlockAllocator/U64/RandomRelease/1024",
                                     measure_pool<std::uint64_t, 1024,
                                                  PoolOperation::random_release>)
            ->Arg(1024)
            ->Arg(1025)
            ->Arg(20000);
        benchmark::RegisterBenchmark("BlockAllocator/Align64/RandomRelease/1024",
                                     measure_pool<AlignedValue, 1024,
                                                  PoolOperation::random_release>)
            ->Arg(1024)
            ->Arg(1025)
            ->Arg(20000);
        benchmark::RegisterBenchmark("StdList/Cold", measure_nodes<false, NodeOperation::cold>)
            ->Arg(64)
            ->Arg(1025);
        benchmark::RegisterBenchmark("StdList/Churn", measure_nodes<false, NodeOperation::churn>)
            ->Arg(64)
            ->Arg(1025);
        benchmark::RegisterBenchmark("StdMap/Cold", measure_nodes<true, NodeOperation::cold>)
            ->Arg(64)
            ->Arg(1025);
        benchmark::RegisterBenchmark("StdMap/Churn", measure_nodes<true, NodeOperation::churn>)
            ->Arg(64)
            ->Arg(1025);
        register_vectors<std::uint64_t>("U64");
        register_vectors<AlignedValue>("Align64");
        return 0;
    });
}
