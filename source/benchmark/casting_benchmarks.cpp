#include <benchmark/benchmark.h>
#include <cstdio>

import std;
import star.casting;
import star.type_identity;
import star.ref_ptr;
import star.data_stream;
import star.data_stream_devices;
import star.net_element;
import star.net_element_group;
import star.net_element_sync_group;
import star.format;
import star.benchmark_runner;

namespace casting_api = Star;
namespace identity_api = Star;
namespace ref_api = Star;

namespace {
constexpr std::size_t BATCH_SIZE = 64;
constexpr std::uint64_t GUARD_VALUE = 0xd73a90b4c61e825full;

struct Fingerprint {
    std::uint64_t value = 14695981039346656037ull;
    void add(std::uint64_t number) {
        for (unsigned shift = 0; shift != 64; shift += 8)
            value = (value ^ ((number >> shift) & 255)) * 1099511628211ull;
    }
    void add_text(std::string_view text) {
        add(text.size());
        for (unsigned char byte : text)
            value = (value ^ byte) * 1099511628211ull;
    }
};

bool require(benchmark::State& state, bool condition) {
    if (!condition)
        state.SkipWithError("casting result/adjustment/owner/lifetime/error/guard oracle failed");
    return condition;
}

struct Lifetime {
    std::size_t created = 0;
    std::size_t destroyed = 0;
};
struct Root : virtual ref_api::RefCounter {
    std::uint64_t before = GUARD_VALUE;
    std::array<std::uint64_t, 5> payload{};
    std::uint64_t after = GUARD_VALUE;
    std::shared_ptr<Lifetime> lives;
    virtual ~Root() {
        if (lives)
            ++lives->destroyed;
    }
    void query_type(Star::TypeQuery& query) const noexcept override {
        identity_api::query_type_of<Root, ref_api::RefCounter>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return identity_api::type_name<Root>();
    }
};

template <class T>
concept query_base = Star::capability_queryable<T>;

template <unsigned tag, query_base... Bases>
struct Node : Bases... {
    void query_type(Star::TypeQuery& query) const noexcept override {
        identity_api::query_type_of<Node, Bases...>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return identity_api::type_name<Node>();
    }
};
template <unsigned tag>
struct VirtualBranch : virtual Root {
    void query_type(Star::TypeQuery& query) const noexcept override {
        identity_api::query_type_of<VirtualBranch, Root>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return identity_api::type_name<VirtualBranch>();
    }
};
using Single = Node<1, Root>;
using Deep = Node<2, Single>;
using Deepest = Node<3, Deep>;
using Left = VirtualBranch<4>;
using Right = VirtualBranch<5>;
using Multi = Node<6, Left, Right>;
using OtherSingle = Node<7, Root>;
using Repeated = Node<8, Single, OtherSingle>;
using Absent = Node<9, Root>;
using MultiChild = Node<10, Multi>;

enum class Population {
    single_hit,
    deep_hit,
    multi_hit,
    mixed,
    virtual_diamond,
    nonvirtual_diamond
};
enum class Operation {
    identity,
    static_upcast,
    query,
    nullable_borrow,
    borrowed,
    predicate,
    checked,
    checked_ref
};

struct Fixture {
    std::shared_ptr<Lifetime> lives = std::make_shared<Lifetime>();
    std::array<std::shared_ptr<Root>, BATCH_SIZE> owners;
    std::array<std::optional<std::reference_wrapper<Root>>, BATCH_SIZE> alternate;
    std::array<std::optional<std::reference_wrapper<Right>>, BATCH_SIZE> adjustedRight;
    std::array<unsigned, BATCH_SIZE> kinds{};

    static void initialize(Root& value, std::size_t index, std::shared_ptr<Lifetime> const& lives) {
        value.lives = lives;
        ++lives->created;
        for (std::size_t j = 0; j != value.payload.size(); ++j)
            value.payload[j] = (index + 1) * 7919 + j * 137;
    }

    explicit Fixture(Population family) {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            unsigned kind =
                family == Population::single_hit                                           ? 1
                : family == Population::deep_hit                                           ? 3
                : family == Population::multi_hit || family == Population::virtual_diamond ? 6
                : family == Population::nonvirtual_diamond                                 ? 8
                                                           : unsigned(i % 5 == 0   ? 0
                                                                      : i % 5 == 1 ? 1
                                                                      : i % 5 == 2 ? 3
                                                                      : i % 5 == 3 ? 6
                                                                                   : 8);
            // Hit-only populations still mix concrete runtime types, not final objects
            // with a single compiler-visible dynamic type.
            if (family == Population::single_hit && i % 2)
                kind = 3;
            if (family == Population::deep_hit && i % 2)
                kind = 2;
            kinds[i] = kind;
            switch (kind) {
                case 0:
                    owners[i] = std::make_shared<Root>();
                    break;
                case 1:
                    owners[i] = std::make_shared<Single>();
                    break;
                case 2:
                    owners[i] = std::make_shared<Deep>();
                    break;
                case 3:
                    owners[i] = std::make_shared<Deepest>();
                    break;
                case 6:
                    {
                        if (i % 2) {
                            auto owner = std::make_shared<MultiChild>();
                            adjustedRight[i] = std::ref(static_cast<Right&>(*owner));
                            owners[i] = std::move(owner);
                        } else {
                            auto owner = std::make_shared<Multi>();
                            adjustedRight[i] = std::ref(static_cast<Right&>(*owner));
                            owners[i] = std::move(owner);
                        }
                        break;
                    }
                default:
                    {
                        auto owner = std::make_shared<Repeated>();
                        owners[i] = std::shared_ptr<Root>(owner, static_cast<Single*>(owner.get()));
                        alternate[i] =
                            std::ref(static_cast<Root&>(static_cast<OtherSingle&>(*owner)));
                        initialize(alternate[i]->get(), i + BATCH_SIZE, lives);
                        break;
                    }
            }
            initialize(*owners[i], i, lives);
        }
    }

    bool guards() const {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            auto intact = [](Root const& value, std::size_t index) {
                if (value.before != GUARD_VALUE || value.after != GUARD_VALUE)
                    return false;
                for (std::size_t j = 0; j != value.payload.size(); ++j)
                    if (value.payload[j] != (index + 1) * 7919 + j * 137)
                        return false;
                return true;
            };
            if (!intact(*owners[i], i) ||
                (alternate[i] && !intact(alternate[i]->get(), i + BATCH_SIZE)))
                return false;
        }
        return lives->destroyed == 0;
    }

    Fingerprint hash() const {
        Fingerprint result;
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            result.add(kinds[i]);
            auto add = [&](Root const& value) {
                result.add(value.before);
                for (auto number : value.payload)
                    result.add(number);
                result.add(value.after);
            };
            add(*owners[i]);
            result.add(bool(alternate[i]));
            if (alternate[i])
                add(alternate[i]->get());
        }
        return result;
    }
};

// Independent oracle uses construction tags and C++ static pointer adjustment,
// never the capability query being measured. Repeated roots are intentionally
// ambiguous even when the source is a particular root subobject.
template <query_base Target>
std::uintptr_t expected_address(Fixture const& data, std::size_t i) {
    auto const& source = data.owners[i];
    auto kind = data.kinds[i];
    if constexpr (std::same_as<Target, Root>) {
        if (kind != 8)
            return reinterpret_cast<std::uintptr_t>(source.get());
    } else if constexpr (std::same_as<Target, Single>) {
        if (kind == 1 || kind == 2 || kind == 3 || kind == 8)
            return reinterpret_cast<std::uintptr_t>(static_cast<Single*>(source.get()));
    } else if constexpr (std::same_as<Target, Deep>) {
        if (kind == 2 || kind == 3)
            return reinterpret_cast<std::uintptr_t>(static_cast<Deep*>(source.get()));
    } else if constexpr (std::same_as<Target, Right>) {
        if (data.adjustedRight[i])
            return reinterpret_cast<std::uintptr_t>(std::addressof(data.adjustedRight[i]->get()));
    }
    return 0;
}

template <typename T>
std::uintptr_t borrow_address(std::optional<std::reference_wrapper<T>> value) {
    return value ? reinterpret_cast<std::uintptr_t>(std::addressof(value->get())) : 0;
}

struct Observation {
    std::uintptr_t address = 0;
    bool error = false;
    std::optional<Star::StarException> diagnostic;
};

void label(benchmark::State& state, Fingerprint input, Fingerprint result,
           std::string_view boundary) {
    state.SetLabel(std::format("fixture-fnv1a={:016x}; complete-result-fnv1a={:016x}; batch={}; {}",
                               input.value, result.value, BATCH_SIZE, boundary));
}

template <query_base Target, Operation operation, bool constValue = false>
void measure_borrow(benchmark::State& state, Population family) {
    Fixture data(family);
    std::array<Observation, BATCH_SIZE> output{};
    using SourceType = std::conditional_t<constValue, Root const, Root>;
    auto evaluate = [&] {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            SourceType& source = *data.owners[i];
            Observation result;
            if constexpr (operation == Operation::identity ||
                          operation == Operation::static_upcast) {
                if constexpr (operation == Operation::identity)
                    result.address = borrow_address(casting_api::as_ref<Root>(source));
                else
                    result.address =
                        borrow_address(casting_api::as_ref<ref_api::RefCounter>(source));
            } else if constexpr (operation == Operation::query) {
                result.address = borrow_address(identity_api::query_type<Target>(source));
            } else if constexpr (operation == Operation::nullable_borrow) {
                result.address =
                    borrow_address(casting_api::as_ref<Target>(std::optional{std::ref(source)}));
            } else if constexpr (operation == Operation::predicate) {
                result.address = casting_api::is<Target>(data.owners[i]);
            } else if constexpr (operation == Operation::borrowed) {
                auto value = casting_api::as_ref<Target>(source);
                if (value)
                    result.address = reinterpret_cast<std::uintptr_t>(std::addressof(value->get()));
            } else if constexpr (operation == Operation::checked) {
                auto value = casting_api::convert_ref<Target>(std::optional{std::ref(source)});
                if (value)
                    result.address = reinterpret_cast<std::uintptr_t>(std::addressof(value->get()));
                else {
                    result.error = true;
                    result.diagnostic = std::move(value.error());
                }
            } else {
                auto value = casting_api::convert_ref<Target>(source);
                if (value)
                    result.address = reinterpret_cast<std::uintptr_t>(std::addressof(value->get()));
                else {
                    result.error = true;
                    result.diagnostic = std::move(value.error());
                }
            }
            output[i] = std::move(result);
        }
    };
    auto validate = [&] {
        if (!require(state, data.guards()))
            return false;
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            auto want = expected_address<Target>(data, i);
            if constexpr (operation == Operation::identity)
                want = reinterpret_cast<std::uintptr_t>(data.owners[i].get());
            if constexpr (operation == Operation::static_upcast)
                want = reinterpret_cast<std::uintptr_t>(
                    static_cast<ref_api::RefCounter*>(data.owners[i].get()));
            // A static identity cast does not perform capability traversal.
            if constexpr (operation != Operation::query && operation != Operation::static_upcast &&
                          std::same_as<Target, Root>)
                want = reinterpret_cast<std::uintptr_t>(data.owners[i].get());
            if constexpr (operation == Operation::predicate)
                want = bool(want);
            bool error =
                (operation == Operation::checked || operation == Operation::checked_ref) && !want;
            bool correctError =
                !error ? !output[i].diagnostic
                       : output[i].diagnostic &&
                             output[i].diagnostic->template is<Star::PointerConvertException>();
            if (!require(state, output[i].address == want && output[i].error == error &&
                                    correctError && data.owners[i].use_count() == 1))
                return false;
        }
        return true;
    };
    evaluate();
    if (!validate())
        return;
    Fingerprint complete;
    for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
        complete.add(bool(output[i].address));
        complete.add(output[i].error);
        complete.add(1);
        complete.add(i);
        if (output[i].diagnostic)
            complete.add_text(output[i].diagnostic->what());
        for (auto value : data.owners[i]->payload)
            complete.add(value);
        complete.add(data.owners[i].use_count());
    }
    label(state, data.hash(), complete,
          "64 queries/casts; checked failures include typed error construction; no "
          "setup/validation");
    for (auto _ : state) {
        (void)_;
        benchmark::DoNotOptimize(data.owners.data());
        benchmark::ClobberMemory();
        evaluate();
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    if (!validate())
        return;
    auto lives = data.lives;
    data.alternate.fill(std::nullopt);
    data.adjustedRight.fill(std::nullopt);
    for (auto& owner : data.owners)
        owner.reset();
    if (!require(state, lives->created == lives->destroyed))
        return;
    state.SetItemsProcessed(state.iterations() * BATCH_SIZE);
}

template <class Owner>
concept root_owner = requires(Owner const& owner) {
    typename Owner::element_type;
    { *owner } -> std::same_as<Root&>;
};

template <bool intrusive, bool move, bool hit, bool checked = false>
void measure_owned(benchmark::State& state) {
    Fixture data(hit ? Population::multi_hit : Population::single_hit);
    using OwnerType = std::conditional_t<intrusive, ref_api::RefPtr<Root>, std::shared_ptr<Root>>;
    using result_type =
        std::conditional_t<intrusive, ref_api::RefPtr<Right>, std::shared_ptr<Right>>;
    static_assert(root_owner<OwnerType>);
    std::array<OwnerType, BATCH_SIZE> input;
    std::array<result_type, BATCH_SIZE> output;
    std::array<std::optional<std::reference_wrapper<Right>>, BATCH_SIZE> adjustedRight;
    std::array<bool, BATCH_SIZE> errors{};
    std::array<std::optional<Star::StarException>, BATCH_SIZE> diagnostics;
    // Intrusive fixtures are separately allocated; never put shared and intrusive
    // owners on the same object. The shared fixture supplies only the oracle tags.
    for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
        if constexpr (intrusive) {
            if constexpr (hit) {
                if (i % 2) {
                    auto owner = ref_api::make_ref<MultiChild>();
                    adjustedRight[i] = std::ref(static_cast<Right&>(*owner));
                    input[i] = std::move(owner);
                } else {
                    auto owner = ref_api::make_ref<Multi>();
                    adjustedRight[i] = std::ref(static_cast<Right&>(*owner));
                    input[i] = std::move(owner);
                }
            } else if (i % 2)
                input[i] = ref_api::make_ref<Deepest>();
            else
                input[i] = ref_api::make_ref<Single>();
            Fixture::initialize(*input[i], i, data.lives);
        } else
            input[i] = data.owners[i];
    }
    auto evaluate = [&] {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            errors[i] = false;
            if constexpr (checked) {
                auto result = [&] {
                    if constexpr (move)
                        return casting_api::convert<Right>(std::move(input[i]));
                    else
                        return casting_api::convert<Right>(input[i]);
                }();
                if (result)
                    output[i] = std::move(*result);
                else {
                    errors[i] = true;
                    diagnostics[i] = std::move(result.error());
                }
            } else if constexpr (move)
                output[i] = casting_api::as<Right>(std::move(input[i]));
            else
                output[i] = casting_api::as<Right>(input[i]);
        }
    };
    auto validate = [&] {
        if (!require(state, data.guards()))
            return false;
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            if (!require(state, bool(output[i]) == hit && (output[i] || input[i])))
                return false;
            auto const& live = output[i] ? static_cast<Root&>(*output[i]) : *input[i];
            bool correctError =
                errors[i]
                    ? diagnostics[i] && diagnostics[i]->template is<Star::PointerConvertException>()
                    : !diagnostics[i];
            if (!require(state, errors[i] == (checked && !hit) && correctError &&
                                    live.before == GUARD_VALUE && live.after == GUARD_VALUE &&
                                    live.payload == data.owners[i]->payload))
                return false;
            if constexpr (!intrusive) {
                if constexpr (hit) {
                    if (!require(state, reinterpret_cast<std::uintptr_t>(output[i].get()) ==
                                                expected_address<Right>(data, i) &&
                                            !output[i].owner_before(data.owners[i]) &&
                                            !data.owners[i].owner_before(output[i]) &&
                                            data.owners[i].use_count() == (input[i] ? 3 : 2)))
                        return false;
                } else if (!require(state, input[i].get() == data.owners[i].get() &&
                                               input[i].use_count() == 2))
                    return false;
            } else {
                if constexpr (hit)
                    if (!require(state,
                                 adjustedRight[i] && std::addressof(*output[i]) ==
                                                         std::addressof(adjustedRight[i]->get())))
                        return false;
            }
            if constexpr (!move || !hit)
                if (!require(state, bool(input[i])))
                    return false;
        }
        return true;
    };
    // Restore only outside timing. Old APIs copy rvalues; new APIs transfer them.
    // Both are benchmarked by the identical consumer body, with exact respective
    // owner counts checked. Labels fingerprint semantic results, not this policy.
    auto restore = [&] {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            if constexpr (move && hit) {
                if (!input[i])
                    input[i] = std::move(output[i]);
            }
            output[i].reset();
            diagnostics[i].reset();
        }
    };
    evaluate();
    if (!validate())
        return;
    Fingerprint complete;
    for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
        complete.add(hit);
        complete.add(errors[i]);
        complete.add(1);
        complete.add(i);
        if (diagnostics[i])
            complete.add_text(diagnostics[i]->what());
        for (auto value : data.owners[i]->payload)
            complete.add(value);
    }
    restore();
    label(state, data.hash(), complete,
          "64 owner casts; output release/input restore excluded; checked failures include error "
          "construction");
    for (auto _ : state) {
        (void)_;
        benchmark::DoNotOptimize(input.data());
        benchmark::ClobberMemory();
        evaluate();
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
        state.PauseTiming();
        if (!validate())
            break;
        restore();
        state.ResumeTiming();
    }
    // A fresh untimed pass also handles a zero-iteration calibration consistently.
    restore();
    evaluate();
    if (!validate())
        return;
    adjustedRight.fill(std::nullopt);
    data.adjustedRight.fill(std::nullopt);
    for (auto& owner : output)
        owner.reset();
    for (auto& owner : input)
        owner.reset();
    auto lives = data.lives;
    data.alternate.fill(std::nullopt);
    for (auto& owner : data.owners)
        owner.reset();
    if (!require(state, lives->created == lives->destroyed))
        return;
    state.SetItemsProcessed(state.iterations() * BATCH_SIZE);
}

enum class ProductionOperation {
    reader_base_query,
    reader_external,
    reader_self,
    reader_miss,
    stream_mixed,
    net_sync,
    net_callback,
    net_miss
};

template <ProductionOperation operation>
void measure_production(benchmark::State& state) {
    std::array<std::array<char, 19>, BATCH_SIZE> bytes;
    std::array<std::shared_ptr<Star::DataStream>, BATCH_SIZE> streams;
    std::array<std::shared_ptr<Star::NetElement>, BATCH_SIZE> nets;
    std::array<std::uintptr_t, BATCH_SIZE> expected{};
    std::array<std::uintptr_t, BATCH_SIZE> output{};
    Fingerprint inputHash;
    for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
        for (std::size_t j = 0; j != bytes[i].size(); ++j) {
            bytes[i][j] = char((i * 37 + j * 11) & 127);
            inputHash.add(static_cast<unsigned char>(bytes[i][j]));
        }
        if constexpr (operation <= ProductionOperation::stream_mixed) {
            if constexpr (operation == ProductionOperation::stream_mixed) {
                if (i % 2)
                    streams[i] = std::make_shared<Star::DataStreamBuffer>();
                else
                    streams[i] =
                        std::make_shared<Star::DataStreamReader>(std::span<char const>(bytes[i]));
            } else
                streams[i] =
                    std::make_shared<Star::DataStreamReader>(std::span<char const>(bytes[i]));
            if constexpr (operation == ProductionOperation::reader_base_query)
                expected[i] = reinterpret_cast<std::uintptr_t>(streams[i].get());
            else if constexpr (operation == ProductionOperation::reader_external)
                expected[i] = reinterpret_cast<std::uintptr_t>(
                    static_cast<Star::DataStreamExternalBuffer*>(streams[i].get()));
            else if constexpr (operation != ProductionOperation::reader_miss) {
                if (operation != ProductionOperation::stream_mixed || i % 2 == 0)
                    expected[i] = reinterpret_cast<std::uintptr_t>(
                        static_cast<Star::DataStreamReader*>(streams[i].get()));
            }
            inputHash.add(operation == ProductionOperation::stream_mixed && i % 2 ? 2 : 1);
        } else {
            if (i % 3 == 0)
                nets[i] = std::make_shared<Star::NetElementGroup>();
            else if (i % 3 == 1)
                nets[i] = std::make_shared<Star::NetElementSyncGroup>();
            else
                nets[i] = std::make_shared<Star::NetElementCallbackGroup>();
            if constexpr (operation == ProductionOperation::net_sync) {
                if (i % 3 != 0)
                    expected[i] = reinterpret_cast<std::uintptr_t>(
                        static_cast<Star::NetElementSyncGroup*>(nets[i].get()));
            } else if constexpr (operation == ProductionOperation::net_callback) {
                if (i % 3 == 2)
                    expected[i] = reinterpret_cast<std::uintptr_t>(
                        static_cast<Star::NetElementCallbackGroup*>(nets[i].get()));
            }
            inputHash.add(i % 3);
        }
    }
    auto evaluate = [&] {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            if constexpr (operation == ProductionOperation::reader_base_query)
                output[i] = borrow_address(identity_api::query_type<Star::DataStream>(*streams[i]));
            else if constexpr (operation == ProductionOperation::reader_external)
                output[i] = borrow_address(
                    casting_api::as_ref<Star::DataStreamExternalBuffer>(*streams[i]));
            else if constexpr (operation == ProductionOperation::reader_self ||
                               operation == ProductionOperation::stream_mixed)
                output[i] =
                    borrow_address(casting_api::as_ref<Star::DataStreamReader>(*streams[i]));
            else if constexpr (operation == ProductionOperation::reader_miss)
                output[i] =
                    borrow_address(casting_api::as_ref<Star::DataStreamBuffer>(*streams[i]));
            else if constexpr (operation == ProductionOperation::net_sync)
                output[i] =
                    borrow_address(casting_api::as_ref<Star::NetElementSyncGroup>(*nets[i]));
            else if constexpr (operation == ProductionOperation::net_callback)
                output[i] =
                    borrow_address(casting_api::as_ref<Star::NetElementCallbackGroup>(*nets[i]));
            else
                output[i] = borrow_address(casting_api::as_ref<Star::DataStream>(*nets[i]));
        }
    };
    auto validate = [&] {
        if (!require(state, output == expected))
            return false;
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            if constexpr (operation <= ProductionOperation::stream_mixed) {
                if (!require(state, streams[i].use_count() == 1))
                    return false;
                if (operation != ProductionOperation::stream_mixed || i % 2 == 0) {
                    auto& reader = static_cast<Star::DataStreamReader&>(*streams[i]);
                    auto position = reader.pos();
                    if (!require(state, position && *position == 0 &&
                                            std::ranges::equal(reader.span(), bytes[i])))
                        return false;
                } else if (!require(state, static_cast<Star::DataStreamBuffer const&>(*streams[i])
                                               .empty()))
                    return false;
            } else {
                auto const& group = static_cast<Star::NetElementGroup const&>(*nets[i]);
                if (!require(state, nets[i].use_count() == 1 && !group.net_version() &&
                                        !group.net_interpolation_enabled() &&
                                        group.net_extrapolation_hint() == 0))
                    return false;
            }
            for (std::size_t j = 0; j != bytes[i].size(); ++j)
                if (!require(state, bytes[i][j] == char((i * 37 + j * 11) & 127)))
                    return false;
        }
        return true;
    };
    evaluate();
    if (!validate())
        return;
    Fingerprint complete;
    for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
        complete.add(bool(output[i]));
        complete.add(1);
        complete.add(0);
        for (auto byte : bytes[i])
            complete.add(static_cast<unsigned char>(byte));
    }
    label(state, inputHash, complete,
          "real production module graphs; 64 queries; constructors/content/cursor/owner checks "
          "untimed; no assets");
    for (auto _ : state) {
        (void)_;
        benchmark::DoNotOptimize(streams.data());
        benchmark::DoNotOptimize(nets.data());
        benchmark::ClobberMemory();
        evaluate();
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    if (!validate())
        return;
    state.SetItemsProcessed(state.iterations() * BATCH_SIZE);
}

void measure_null_alias(benchmark::State& state, bool checked) {
    Fixture data(Population::single_hit);
    std::array<std::shared_ptr<Root>, BATCH_SIZE> aliases;
    std::array<std::shared_ptr<Right>, BATCH_SIZE> output;
    std::array<bool, BATCH_SIZE> failed{};
    std::array<std::optional<Star::StarException>, BATCH_SIZE> diagnostics;
    for (std::size_t i = 0; i != BATCH_SIZE; ++i)
        aliases[i] = std::shared_ptr<Root>(data.owners[i], nullptr);
    auto evaluate = [&] {
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            if (checked) {
                auto result = casting_api::convert<Right>(std::move(aliases[i]));
                failed[i] = !result;
                if (!result)
                    diagnostics[i] = std::move(result.error());
            } else {
                output[i] = casting_api::as<Right>(std::move(aliases[i]));
            }
        }
    };
    auto validate = [&] {
        if (!require(state, data.guards()))
            return false;
        for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
            bool valid = checked ? failed[i] && diagnostics[i] &&
                                       diagnostics[i]->template is<Star::PointerConvertException>()
                                 : !output[i] && output[i].use_count() == 0;
            if (!require(state, valid && !aliases[i] && aliases[i].use_count() == 2 &&
                                    data.owners[i].use_count() == 2))
                return false;
        }
        return true;
    };
    evaluate();
    if (!validate())
        return;
    Fingerprint complete;
    for (std::size_t i = 0; i != BATCH_SIZE; ++i) {
        complete.add(1);
        complete.add(0);
        complete.add(2);
        if (diagnostics[i])
            complete.add_text(diagnostics[i]->what());
    }
    label(state, data.hash(), complete,
          checked
              ? "64 null-alias checked failures; typed nullptr errors included"
              : "64 null stored-pointer alias casts; empty result; source control block preserved");
    for (auto _ : state) {
        (void)_;
        benchmark::DoNotOptimize(aliases.data());
        benchmark::ClobberMemory();
        evaluate();
        benchmark::DoNotOptimize(failed.data());
        benchmark::DoNotOptimize(diagnostics.data());
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    if (!validate())
        return;
    for (auto& owner : aliases)
        owner.reset();
    auto lives = data.lives;
    for (auto& owner : data.owners)
        owner.reset();
    if (!require(state, lives->created == lives->destroyed))
        return;
    state.SetItemsProcessed(state.iterations() * BATCH_SIZE);
}

template <query_base Target, Operation operation, bool constValue = false>
void add_borrow(char const* name, Population family) {
    benchmark::RegisterBenchmark(name, [family](benchmark::State& state) {
        measure_borrow<Target, operation, constValue>(state, family);
    });
}

void register_cases() {
    add_borrow<Root, Operation::identity>("Casting/Control/Identity", Population::mixed);
    add_borrow<Root, Operation::static_upcast>("Casting/Control/StaticUpcast", Population::mixed);
    add_borrow<Single, Operation::nullable_borrow>("Casting/Single/NullableBorrowHit",
                                                   Population::single_hit);
    add_borrow<Absent, Operation::nullable_borrow>("Casting/Single/NullableBorrowMiss",
                                                   Population::single_hit);
    add_borrow<Deep, Operation::nullable_borrow>("Casting/Deep/NullableBorrowHit",
                                                 Population::deep_hit);
    add_borrow<Absent, Operation::nullable_borrow>("Casting/Deep/NullableBorrowMiss",
                                                   Population::deep_hit);
    add_borrow<Right, Operation::nullable_borrow>("Casting/Multi/AdjustedHit",
                                                  Population::multi_hit);
    add_borrow<Absent, Operation::nullable_borrow>("Casting/Multi/NullableBorrowMiss",
                                                   Population::multi_hit);
    add_borrow<Root, Operation::query>("Casting/Diamond/VirtualSameAddress",
                                       Population::virtual_diamond);
    add_borrow<Root, Operation::query>("Casting/Diamond/NonvirtualAmbiguous",
                                       Population::nonvirtual_diamond);
    add_borrow<Single, Operation::query>("Casting/Diamond/NonvirtualUniqueBranch",
                                         Population::nonvirtual_diamond);
    add_borrow<Right, Operation::nullable_borrow>("Casting/Mixed/NullableBorrow",
                                                  Population::mixed);
    add_borrow<Right, Operation::borrowed>("Casting/Mixed/Borrowed", Population::mixed);
    add_borrow<Right, Operation::predicate>("Casting/Mixed/Is", Population::mixed);
    add_borrow<Right, Operation::nullable_borrow, true>("Casting/Mixed/ConstNullableBorrow",
                                                        Population::mixed);
    add_borrow<Right, Operation::borrowed, true>("Casting/Mixed/ConstBorrowed", Population::mixed);
    add_borrow<Right, Operation::checked>("Casting/Checked/NullableBorrowSuccess",
                                          Population::multi_hit);
    add_borrow<Absent, Operation::checked>("Casting/Checked/NullableBorrowFailureTypedError",
                                           Population::single_hit);
    add_borrow<Right, Operation::checked_ref>("Casting/Checked/ReferenceSuccess",
                                              Population::multi_hit);
    add_borrow<Absent, Operation::checked_ref>("Casting/Checked/ReferenceFailureTypedError",
                                               Population::single_hit);
    add_borrow<Right, Operation::checked_ref, true>("Casting/Checked/ConstReferenceSuccess",
                                                    Population::multi_hit);
    benchmark::RegisterBenchmark("Casting/Shared/LvalueHit", measure_owned<false, false, true>);
    benchmark::RegisterBenchmark("Casting/Shared/LvalueMiss", measure_owned<false, false, false>);
    benchmark::RegisterBenchmark("Casting/Shared/RvalueHit", measure_owned<false, true, true>);
    benchmark::RegisterBenchmark("Casting/Shared/RvalueMiss", measure_owned<false, true, false>);
    benchmark::RegisterBenchmark("Casting/Intrusive/LvalueHit", measure_owned<true, false, true>);
    benchmark::RegisterBenchmark("Casting/Intrusive/LvalueMiss", measure_owned<true, false, false>);
    benchmark::RegisterBenchmark("Casting/Intrusive/RvalueHit", measure_owned<true, true, true>);
    benchmark::RegisterBenchmark("Casting/Intrusive/RvalueMiss", measure_owned<true, true, false>);
    benchmark::RegisterBenchmark("Casting/Checked/SharedRvalueSuccess",
                                 measure_owned<false, true, true, true>);
    benchmark::RegisterBenchmark("Casting/Checked/SharedRvalueFailureTypedError",
                                 measure_owned<false, true, false, true>);
    benchmark::RegisterBenchmark("Casting/Checked/IntrusiveRvalueSuccess",
                                 measure_owned<true, true, true, true>);
    benchmark::RegisterBenchmark("Casting/Checked/IntrusiveRvalueFailureTypedError",
                                 measure_owned<true, true, false, true>);
    benchmark::RegisterBenchmark("Casting/Shared/NullStoredAlias",
                                 [](benchmark::State& state) { measure_null_alias(state, false); });
    benchmark::RegisterBenchmark("Casting/Checked/NullStoredAliasTypedError",
                                 [](benchmark::State& state) { measure_null_alias(state, true); });
    benchmark::RegisterBenchmark("Casting/Production/ReaderBaseQuery",
                                 measure_production<ProductionOperation::reader_base_query>);
    benchmark::RegisterBenchmark("Casting/Production/ReaderExternalHit",
                                 measure_production<ProductionOperation::reader_external>);
    benchmark::RegisterBenchmark("Casting/Production/ReaderSelfHit",
                                 measure_production<ProductionOperation::reader_self>);
    benchmark::RegisterBenchmark("Casting/Production/ReaderMiss",
                                 measure_production<ProductionOperation::reader_miss>);
    benchmark::RegisterBenchmark("Casting/Production/StreamMixed",
                                 measure_production<ProductionOperation::stream_mixed>);
    benchmark::RegisterBenchmark("Casting/Production/NetSyncMixed",
                                 measure_production<ProductionOperation::net_sync>);
    benchmark::RegisterBenchmark("Casting/Production/NetCallbackMixed",
                                 measure_production<ProductionOperation::net_callback>);
    benchmark::RegisterBenchmark("Casting/Production/NetMissingCapability",
                                 measure_production<ProductionOperation::net_miss>);
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int) {
        register_cases();
        return 0;
    });
}
