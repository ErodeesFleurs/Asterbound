#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#endif
#include <cstdio>
#include <benchmark/benchmark.h>

import std;
import star.bi_map;
import star.input_event;
import star.hash;
import star.json;
import star.list;
import star.map;
import star.id_map;
import star.benchmark_runner;
import star.perlin;
import star.string;
import star.string_view;
import star.lua;
import star.lua_converters;
import star.vector;
import star.format;
import star.asset_path;
import star.text_formatter;
import star.a_star;
import star.encode;
import star.byte_array;
import star.curve25519;
import star.dynamic_lib;
import star.rpc_promise;
import star.json_rpc;
import star.logging;
import star.host_address;
import star.net_impl;
import star.listener;
import star.time;
import star.utility_lua_bindings;
import star.random;

namespace {
void adjust_running(benchmark::State& state) {
    Star::Clock clock;
    for (auto _ : state)
        clock.adjust_time(0.001);
}
void read_stopped(benchmark::State& state) {
    Star::Clock clock(false);
    for (auto _ : state) {
        auto elapsed = clock.milliseconds();
        benchmark::DoNotOptimize(elapsed);
    }
}
void restart_timer(benchmark::State& state) {
    Star::Timer timer;
    for (auto _ : state)
        timer.restart(1.0);
}
BENCHMARK(adjust_running)->Name("Clock/AdjustRunning");
BENCHMARK(read_stopped)->Name("Clock/ReadStopped");
BENCHMARK(restart_timer)->Name("Clock/RestartTimer");
}  // namespace

namespace listener_benchmarks {
using namespace Star;

void idle_consume(benchmark::State& state) {
    TrackerListener tracker;
    benchmark::DoNotOptimize(&tracker);
    for (auto _ : state) {
        auto consumed = tracker.consume();
        benchmark::DoNotOptimize(consumed);
    }
}

void trigger_consume(benchmark::State& state) {
    TrackerListener tracker;
    benchmark::DoNotOptimize(&tracker);
    for (auto _ : state) {
        if (auto result = static_cast<Listener&>(tracker).trigger(); !result) {
            state.SkipWithError(result.error().what());
            return;
        }
        auto consumed = tracker.consume();
        benchmark::DoNotOptimize(consumed);
    }
}

// Model dispatch after cancellation: both the disconnected handles and their
// listeners remain alive, so weak-pointer expiration cannot clean them up.
void dispatch(benchmark::State& state, int disconnected, bool resubscribe) {
    constexpr int LIVE = 64;
    std::int64_t calls = 0;
    ListenerGroup group;
    std::vector<std::shared_ptr<CallbackListener>> listeners;
    std::vector<ListenerSubscription> subscriptions;
    listeners.reserve(LIVE + disconnected);
    subscriptions.reserve(LIVE + disconnected);
    for (int i = 0; i < LIVE + disconnected; ++i) {
        auto& listener = listeners.emplace_back(
            std::make_shared<CallbackListener>([&calls]() -> std::expected<void, StarException> {
                ++calls;
                return {};
            }));
        auto& subscription = subscriptions.emplace_back(group.subscribe(listener));
        if (i >= LIVE)
            subscription.disconnect();
    }
    for (auto _ : state) {
        if (resubscribe) {
            subscriptions.front().disconnect();
            subscriptions.front() = group.subscribe(listeners.front());
        }
        if (auto result = group.trigger(); !result) {
            state.SkipWithError(result.error().what());
            return;
        }
    }
    if (calls != LIVE * state.iterations())
        state.SkipWithError("Unexpected number of listener invocations");
    state.SetItemsProcessed(calls);
}

BENCHMARK(idle_consume)->Name("Core/Listener/IdleConsume");
BENCHMARK(trigger_consume)->Name("Core/Listener/TriggerConsume");
BENCHMARK_CAPTURE(dispatch, Live, 0, false)->Name("Core/Listener/Dispatch64");
BENCHMARK_CAPTURE(dispatch, Retained, 256, false)
    ->Name("Core/Listener/Dispatch64RetainedDisconnected256");
BENCHMARK_CAPTURE(dispatch, Churn, 0, true)->Name("Core/Listener/Dispatch64ResubscribeEachTime");
}  // namespace listener_benchmarks

namespace id_map_benchmarks {

using Ordered = Star::IdMap<int, int>;
using Hashed = Star::IdHashMap<int, int>;

template <class Map>
concept benchmark_id_map = std::same_as<Map, Ordered> || std::same_as<Map, Hashed>;

template <benchmark_id_map Map>
void sparse_insert(benchmark::State& state) {
    constexpr int BATCH = 256;
    auto ids = Map::template with_range<0, 65535>();
    while (state.KeepRunningBatch(BATCH)) {
        state.PauseTiming();
        ids.clear();
        state.ResumeTiming();
        for (int id = 0; id < BATCH; ++id) {
            auto result = ids.emplace(id);
            if (!result || *result != id) {
                state.SkipWithError("Unexpected sparse ID");
                return;
            }
            benchmark::DoNotOptimize(result);
        }
    }
    state.SetItemsProcessed(state.iterations());
}

template <benchmark_id_map Map, bool insert>
void occupied_run(benchmark::State& state) {
    constexpr int STRIDE = 257;
    constexpr int BATCH = 16;
    auto ids = Map::template with_range<0, STRIDE * BATCH - 1>();
    for (int id = 0; id < STRIDE * BATCH; ++id) {
        if ((id + 1) % STRIDE != 0 && !ids.try_emplace(id, id)) {
            state.SkipWithError("Failed to populate occupied ID run");
            return;
        }
    }
    // The last hole wraps the cursor to zero: every measured call starts at
    // the first of 256 occupied keys, including the first call of each batch.
    while (state.KeepRunningBatch(BATCH)) {
        for (int hole = STRIDE - 1; hole < STRIDE * BATCH; hole += STRIDE) {
            auto result = [&] {
                if constexpr (insert)
                    return ids.emplace(hole);
                else
                    return ids.next_id();
            }();
            if (!result || *result != hole) {
                state.SkipWithError("Unexpected hole after occupied ID run");
                return;
            }
            benchmark::DoNotOptimize(result);
        }
        if constexpr (insert) {
            state.PauseTiming();
            for (int hole = STRIDE - 1; hole < STRIDE * BATCH; hole += STRIDE)
                ids.remove(hole);
            state.ResumeTiming();
        }
    }
    state.SetItemsProcessed(state.iterations());
}

template <benchmark_id_map Map>
void explicit_duplicate(benchmark::State& state) {
    Map ids;
    if (!ids.try_emplace(42, 1)) {
        state.SkipWithError("Failed to populate duplicate ID");
        return;
    }
    for (auto _ : state) {
        auto result = ids.try_emplace(42, 2);
        if (result) {
            state.SkipWithError("Duplicate ID unexpectedly accepted");
            return;
        }
        benchmark::DoNotOptimize(result);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_TEMPLATE(sparse_insert, Ordered)->Name("Core/IdMap/Ordered/SparseInsert");
BENCHMARK_TEMPLATE(sparse_insert, Hashed)->Name("Core/IdMap/Hash/SparseInsert");
BENCHMARK_TEMPLATE(occupied_run, Ordered, false)->Name("Core/IdMap/Ordered/FindHole256");
BENCHMARK_TEMPLATE(occupied_run, Hashed, false)->Name("Core/IdMap/Hash/FindHole256");
BENCHMARK_TEMPLATE(occupied_run, Ordered, true)->Name("Core/IdMap/Ordered/InsertAfterRun256");
BENCHMARK_TEMPLATE(occupied_run, Hashed, true)->Name("Core/IdMap/Hash/InsertAfterRun256");
BENCHMARK_TEMPLATE(explicit_duplicate, Ordered)->Name("Core/IdMap/Ordered/ExplicitDuplicate");
BENCHMARK_TEMPLATE(explicit_duplicate, Hashed)->Name("Core/IdMap/Hash/ExplicitDuplicate");

}  // namespace id_map_benchmarks

namespace host_benchmarks {
using namespace Star;

constexpr std::array<std::uint8_t, 4> IPV4{192, 0, 2, 255};
constexpr std::array<std::uint8_t, 16> IPV6{0xfd, 0, 0x80, 1, 2,    3,    4,    5,
                                            6,    7, 8,    9, 0xaa, 0xbb, 0xcc, 0xff};

HostAddress fixture(bool v6) {
    return v6 ? HostAddress(std::span{IPV6}) : HostAddress(std::span{IPV4});
}

void parse_endpoint(benchmark::State& state, bool v6) {
    String text(std::string_view(v6 ? "[::]:65535" : "*:65535"));
    auto parse = [&] { return HostAddressWithPort::lookup(text); };
    auto check = parse();
    if (!check || check->port() != 65535 ||
        check->address().mode() != (v6 ? NetworkMode::IPv6 : NetworkMode::IPv4) ||
        !check->address().is_zero()) {
        state.SkipWithError("Wildcard endpoint differs from fixture");
        return;
    }
    for (auto _ : state) {
        auto result = parse();
        benchmark::DoNotOptimize(result);
    }
}

void format_address(benchmark::State& state, bool v6) {
    auto address = fixture(v6);
    if (std::format("{}", address) !=
        (v6 ? "fd00:8001:0203:0405:0607:0809:aabb:ccff" : "192.0.2.255")) {
        state.SkipWithError("Address text differs from fixture");
        return;
    }
    for (auto _ : state) {
        auto text = std::format("{}", address);
        benchmark::DoNotOptimize(text);
    }
}

void hash_address(benchmark::State& state) {
    auto address = fixture(true);
    std::size_t expected = 0;
    for (auto byte : IPV6)
        expected = expected * 101 + byte;
    if (ValueHash<HostAddress>{}(address) != expected) {
        state.SkipWithError("Address hash differs from unsigned fixture");
        return;
    }
    for (auto _ : state) {
        benchmark::DoNotOptimize(address);
        auto result = ValueHash<HostAddress>{}(address);
        benchmark::DoNotOptimize(result);
    }
}

void native_round_trip(benchmark::State& state, bool v6) {
    HostAddressWithPort endpoint(fixture(v6), 0xbeef);
    sockaddr_storage native{};
    auto convert = [&]() -> std::expected<HostAddressWithPort, StarException> {
        auto length = native_from_address(endpoint, native);
        benchmark::DoNotOptimize(native);
        return address_from_native(native, length, v6 ? AF_INET6 : AF_INET);
    };
    auto check = convert();
    if (!check || *check != endpoint) {
        state.SkipWithError("Native endpoint round trip differs from fixture");
        return;
    }
    for (auto _ : state) {
        auto result = convert();
        benchmark::DoNotOptimize(result);
    }
}

BENCHMARK_CAPTURE(parse_endpoint, V4, false)->Name("Core/HostAddress/ParseWildcard4");
BENCHMARK_CAPTURE(parse_endpoint, V6, true)->Name("Core/HostAddress/ParseWildcard6");
BENCHMARK_CAPTURE(format_address, V4, false)->Name("Core/HostAddress/Format4");
BENCHMARK_CAPTURE(format_address, V6, true)->Name("Core/HostAddress/Format6");
BENCHMARK(hash_address)->Name("Core/HostAddress/HashHighBit6");
BENCHMARK_CAPTURE(native_round_trip, V4, false)->Name("Core/HostAddress/NativeRoundTrip4");
BENCHMARK_CAPTURE(native_round_trip, V6, true)->Name("Core/HostAddress/NativeRoundTrip6");
}  // namespace host_benchmarks

namespace rpc_benchmarks {

using namespace Star;

constexpr int CHAIN_DEPTH = 256;
constexpr int PAYLOAD = 41;

template <typename Outcome>
concept diagnostic_outcome = requires(Outcome const& value) {
    typename Outcome::value_type;
    requires std::same_as<Outcome, std::expected<typename Outcome::value_type, StarException>>;
};

template <diagnostic_outcome Outcome>
bool checked(benchmark::State& state, Outcome const& outcome) {
    if (!outcome)
        state.SkipWithError(outcome.error().what());
    return outcome.has_value();
}

template <std::equality_comparable T>
requires std::copy_constructible<T>
bool validate(benchmark::State& state, RpcPromise<T> const& promise, T const& expected) {
    auto status = promise.status();
    auto value = promise.result();
    if (!checked(state, status) || !checked(state, value))
        return false;
    if (*status != RpcPromiseStatus::Succeeded || !*value || **value != expected) {
        state.SkipWithError("RPC status or payload differs from the fixture");
        return false;
    }
    return true;
}

// Link forward into pending nodes. This measures ordinary incremental delegation,
// not repeatedly attaching a new root to an already-complete deep chain.
std::expected<RpcPromise<int>, StarException> make_chain(int depth) {
    auto [root, tail] = RpcPromise<int>::make_pair();
    for (int i = 0; i < depth; ++i) {
        auto [next, keeper] = RpcPromise<int>::make_pair();
        if (auto linked = tail.chain(std::move(next)); !linked)
            return std::unexpected(std::move(linked.error()));
        tail = std::move(keeper);
    }
    if (auto terminal = tail.fulfill(PAYLOAD); !terminal)
        return std::unexpected(std::move(terminal.error()));
    return root;
}

// Only query the status inside the timed loop; never copy the payload there.
void measure_status(benchmark::State& state, RpcPromise<int> const& promise, int expected) {
    if (!validate(state, promise, expected))
        return;
    auto status = promise.status();
    for (auto _ : state) {
        status = promise.status();
        benchmark::DoNotOptimize(status);
    }
    if (checked(state, status) && *status != RpcPromiseStatus::Succeeded)
        state.SkipWithError("Timed status query returned the wrong outcome");
    state.SetItemsProcessed(state.iterations());
}

void chain_status(benchmark::State& state, int depth) {
    auto promise = make_chain(depth);
    if (checked(state, promise))
        measure_status(state, *promise, PAYLOAD);
}

void cached_wrapper_status(benchmark::State& state) {
    int calls = 0;
    auto source = RpcPromise<int>::make_fulfilled(PAYLOAD);
    auto wrapped = source.wrap([&](int value) -> std::expected<int, StarException> {
        ++calls;
        return value + 1;
    });
    if (!checked(state, wrapped))
        return;
    // measure_status validates (and therefore primes the cache) before timing.
    measure_status(state, *wrapped, PAYLOAD + 1);
    if (calls != 1)
        state.SkipWithError("Hot RPC wrapper did not reuse its published value");
}

void fresh_wrapper_result(benchmark::State& state) {
    auto source = make_chain(CHAIN_DEPTH);
    if (!checked(state, source) || !validate(state, *source, PAYLOAD))
        return;
    constexpr int BATCH_SIZE = 16;
    std::array<RpcPromise<int>, BATCH_SIZE> wrappers;
    std::array<std::expected<std::optional<int>, StarException>, BATCH_SIZE> results;
    while (state.KeepRunningBatch(BATCH_SIZE)) {
        state.PauseTiming();
        for (auto& wrapper : wrappers) {
            auto fresh = source->wrap(
                [](int value) -> std::expected<int, StarException> { return value + 1; });
            if (!checked(state, fresh))
                return;
            wrapper = std::move(*fresh);
        }
        state.ResumeTiming();
        for (int i = 0; i < BATCH_SIZE; ++i) {
            results[i] = wrappers[i].result();
            benchmark::DoNotOptimize(results[i]);
        }
    }
    for (int i = 0; i < BATCH_SIZE; ++i) {
        if (!checked(state, results[i]))
            return;
        if (results[i]->value_or(0) != PAYLOAD + 1) {
            state.SkipWithError("Fresh wrapper returned the wrong payload");
            return;
        }
        if (!validate(state, wrappers[i], PAYLOAD + 1))
            return;
    }
    state.SetItemsProcessed(state.iterations());
}

// Keep the last produced promise for untimed validation; replacing it includes
// the ordinary release cost in the measured construction/transport workload.
template <class Operation, std::equality_comparable T>
requires std::copy_constructible<T> && std::invocable<Operation&> &&
         std::same_as<std::invoke_result_t<Operation&>, std::expected<RpcPromise<T>, StarException>>
void measure_production(benchmark::State& state, Operation operation, T const& expected) {
    auto promise = operation();
    if (!checked(state, promise) || !validate(state, *promise, expected))
        return;
    for (auto _ : state) {
        promise = operation();
        if (!checked(state, promise))
            return;
        benchmark::DoNotOptimize(promise);
    }
    if (validate(state, *promise, expected))
        state.SetItemsProcessed(state.iterations());
}

void chain_construction(benchmark::State& state) {
    measure_production(state, [] { return make_chain(CHAIN_DEPTH); }, PAYLOAD);
}

void json_round_trip(benchmark::State& state) {
    Logger logger;
    JsonRpc client(logger), server(logger);
    String const method = "echo";
    Json const arguments =
        JsonObject{{"message", "round trip"}, {"values", JsonArray{1, false, Json()}}};
    auto registered =
        server.register_handler(method,
                                [](Json const& value) -> std::expected<Json, StarException> {
                                    return value;
                                });
    if (!checked(state, registered))
        return;
    measure_production(
        state,
        [&]() -> std::expected<RpcPromise<Json>, StarException> {
            auto promise = client.invoke_remote(method, arguments);
            if (!promise)
                return promise;
            auto request = client.send();
            if (!request)
                return std::unexpected(std::move(request.error()));
            if (auto delivered = server.receive(request->span()); !delivered)
                return std::unexpected(std::move(delivered.error()));
            auto response = server.send();
            if (!response)
                return std::unexpected(std::move(response.error()));
            if (auto delivered = client.receive(response->span()); !delivered)
                return std::unexpected(std::move(delivered.error()));
            return promise;
        },
        arguments);
}

BENCHMARK_CAPTURE(chain_status, direct, 0)->Name("Core/Rpc/DirectStatus");
BENCHMARK_CAPTURE(chain_status, deep, CHAIN_DEPTH)->Name("Core/Rpc/ChainStatus256");
BENCHMARK(chain_construction)->Name("Core/Rpc/ChainBuildRelease256");
BENCHMARK(cached_wrapper_status)->Name("Core/Rpc/CachedWrapperStatus");
BENCHMARK(fresh_wrapper_result)->Name("Core/Rpc/FreshWrapperResultOnChain256");
BENCHMARK(json_round_trip)->Name("Core/Rpc/JsonRequestReply");

}  // namespace rpc_benchmarks

namespace dynamic_lib_benchmarks {

using Star::DynamicLib;
using Star::String;

enum class Operation { Open, Reopen, Find };

static std::expected<int, Star::StarException> lookup_and_call(DynamicLib const& library,
                                                               String const& name) {
    auto symbol = library.find<int(int)>(name);
    if (!symbol)
        return std::unexpected(std::move(symbol.error()));
    return (*symbol)(7);
}

static void measure(benchmark::State& state, Operation operation) {
    String const path(STAR_DYNAMIC_LIB_FIXTURE);
    String const name("asterbound_fixture_transform");
    // Check the same exported ABI and result before timing either implementation.
    auto resident = DynamicLib::open(path);
    if (!resident) {
        state.SkipWithError(resident.error().what());
        return;
    }
    auto result = lookup_and_call(*resident, name);
    if (!result || *result != 22) {
        state.SkipWithError(result ? "unexpected fixture result" : result.error().what());
        return;
    }
    if (operation == Operation::Open) {
        // Release the validation reference before measuring open/last-close.
        auto release = std::move(*resident);
    }
    for (auto _ : state) {
        if (operation == Operation::Find) {
            auto value = lookup_and_call(*resident, name);
            if (!value || *value != 22) {
                state.SkipWithError(value ? "unexpected fixture result" : value.error().what());
                break;
            }
        } else {
            auto library = DynamicLib::open(path);
            if (!library) {
                state.SkipWithError(library.error().what());
                break;
            }
        }
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_CAPTURE(measure, Open, Operation::Open)->Name("Core/DynamicLib/OpenClose")->UseRealTime();
BENCHMARK_CAPTURE(measure, Reopen, Operation::Reopen)
    ->Name("Core/DynamicLib/ResidentOpenClose")
    ->UseRealTime();
BENCHMARK_CAPTURE(measure, Find, Operation::Find)
    ->Name("Core/DynamicLib/FindAndCall")
    ->UseRealTime();

}  // namespace dynamic_lib_benchmarks

namespace ed25519_benchmarks {

struct Vector {
    std::string_view seed;
    std::string_view publicKey;
    std::string_view message;
    std::string_view signature;
};

// RFC 8032 section 7.1: independent complete key/signature oracles.
constexpr std::array
    VECTORS{Vector{"9d61b19deffd5a60ba844af492ec2cc4"
                   "4449c5697b326919703bac031cae7f60",
                   "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
                   "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                   "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"},
            Vector{"4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
                   "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
                   "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
                   "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"},
            Vector{"833fe62409237b9d62ec77587520911e9a759cec1d19755b7da901b96dca3d42",
                   "ec172b93ad5e563bf4932c70e1245034c35467ef2efd4d64ebf819683467e2bf",
                   "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                   "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
                   "dc2a4459e7369633a52b1bf277839a00201009a3efbf3ecb69bea2186c26b589"
                   "09351fc9ac90b3ecfdfbc7c66431e0303dca179c138ac17ad9bef1177331a704"}};

template <std::size_t extent>
std::array<std::uint8_t, extent> decode_fixed(std::string_view text) {
    if (text.size() != extent * 2)
        Star::fatal_error("Invalid Ed25519 benchmark hex length", false);
    auto bytes = Star::hex_decode(text);
    if (bytes.size() != extent)
        Star::fatal_error("Invalid Ed25519 benchmark vector", false);
    std::array<std::uint8_t, extent> result;
    std::ranges::copy(bytes, result.begin());
    return result;
}

// Only these adapters differ from the frozen original native implementation;
// fixtures, full-result validation and measured operations stay identical.
class Identity {
public:
    explicit Identity(std::span<std::uint8_t const, 32> seed) : key_(make_key_(seed)) {}
    auto const& public_key() const {
        return key_.public_key();
    }
    auto sign(std::span<char const> message) const {
        return key_.sign(message);
    }
private:
    static Star::curve25519::KeySet make_key_(std::span<std::uint8_t const, 32> seed) {
        auto key = Star::curve25519::KeySet::from_seed(seed);
        if (!key)
            Star::fatal_error(key.error().what(), false);
        return std::move(*key);
    }
    Star::curve25519::KeySet key_;
};

class Verifier {
public:
    explicit Verifier(std::span<std::uint8_t const, 32> publicKey) : key_(make_key_(publicKey)) {}
    bool verify(std::span<std::uint8_t const, 64> signature, std::span<char const> message) const {
        return key_.verify(signature, message);
    }
private:
    static Star::curve25519::Verifier make_key_(std::span<std::uint8_t const, 32> publicKey) {
        auto key = Star::curve25519::Verifier::create(publicKey);
        if (!key)
            Star::fatal_error(key.error().what(), false);
        return std::move(*key);
    }
    Star::curve25519::Verifier key_;
};

bool verify(std::span<std::uint8_t const, 64> signature,
            std::span<std::uint8_t const, 32> publicKey, std::span<char const> message) {
    return Star::curve25519::verify(signature, publicKey, message);
}

enum class Operation { Keygen, Sign, Verify, ReusedVerifier };

void measure(benchmark::State& state, Operation operation) {
    auto const& vector = VECTORS[state.range(0)];
    auto seed = decode_fixed<32>(vector.seed);
    auto publicKey = decode_fixed<32>(vector.publicKey);
    auto signature = decode_fixed<64>(vector.signature);
    auto message = Star::hex_decode(vector.message);
    Identity identity(seed);
    Verifier verifier(publicKey);
    if (identity.public_key() != publicKey || identity.sign(message.span()) != signature ||
        !verify(signature, publicKey, message.span()) ||
        !verifier.verify(signature, message.span())) {
        state.SkipWithError("Ed25519 differs from independent RFC 8032 vector");
        return;
    }
    auto corrupt = signature;
    corrupt[0] ^= 1;
    if (verify(corrupt, publicKey, message.span()) || verifier.verify(corrupt, message.span())) {
        state.SkipWithError("Ed25519 accepts a corrupted RFC signature");
        return;
    }
    state.SetLabel(std::format("RFC8032/7.1; seed={}; pk={}; signature={}; message={}; "
                               "operations/batch=1; deterministic seed, not OS RNG",
                               vector.seed, vector.publicKey, vector.signature, vector.message));
    for (auto _ : state) {
        (void)_;
        if (operation == Operation::Keygen) {
            Identity generated(seed);
            benchmark::DoNotOptimize(generated.public_key());
        } else if (operation == Operation::Sign) {
            auto result = identity.sign(message.span());
            benchmark::DoNotOptimize(result);
        } else {
            auto result = operation == Operation::Verify
                              ? verify(signature, publicKey, message.span())
                              : verifier.verify(signature, message.span());
            benchmark::DoNotOptimize(result);
        }
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_CAPTURE(measure, Keygen, Operation::Keygen)
    ->Name("Core/Ed25519/Keygen")
    ->Arg(0)
    ->Arg(1)
    ->Arg(2);
BENCHMARK_CAPTURE(measure, Sign, Operation::Sign)
    ->Name("Core/Ed25519/Sign")
    ->Arg(0)
    ->Arg(1)
    ->Arg(2);
BENCHMARK_CAPTURE(measure, Verify, Operation::Verify)
    ->Name("Core/Ed25519/Verify")
    ->Arg(0)
    ->Arg(1)
    ->Arg(2);
BENCHMARK_CAPTURE(measure, ReusedVerifier, Operation::ReusedVerifier)
    ->Name("Core/Ed25519/ReusedVerifier")
    ->Arg(0)
    ->Arg(1)
    ->Arg(2);
}  // namespace ed25519_benchmarks

namespace a_star_benchmarks {

struct Edge {
    double cost;
    unsigned source;
    unsigned target;

    friend bool operator==(Edge const&, Edge const&) = default;
};

using Search = Star::a_star::Search<Edge, unsigned>;

enum class Shape { Chain, Tree, UnreachableBest };

struct Fixture {
    std::vector<std::vector<Edge>> adjacency;
    std::vector<Edge> expected;
    unsigned goal;
    bool success;
    bool returnBest;
};

void fingerprint(std::uint64_t& value, std::uint64_t word) {
    for (unsigned shift = 0; shift != 64; shift += 8) {
        value ^= (word >> shift) & 255;
        value *= 1099511628211ULL;
    }
}

void fingerprint_edge(std::uint64_t& value, Edge const& edge) {
    fingerprint(value, std::bit_cast<std::uint64_t>(edge.cost));
    fingerprint(value, edge.source);
    fingerprint(value, edge.target);
}

Fixture make_fixture(Shape shape, unsigned nodeCount) {
    Fixture fixture{std::vector<std::vector<Edge>>(nodeCount),
                    {},
                    shape == Shape::UnreachableBest ? nodeCount + 17 : nodeCount - 1,
                    shape != Shape::UnreachableBest,
                    shape == Shape::UnreachableBest};
    for (unsigned node = 0; node < nodeCount; ++node) {
        if (shape == Shape::Chain) {
            if (node + 1 < nodeCount)
                fixture.adjacency[node].push_back({1.0, node, node + 1});
        } else {
            for (unsigned child : {2 * node + 1, 2 * node + 2}) {
                if (child < nodeCount)
                    fixture.adjacency[node].push_back({1.0, node, child});
            }
        }
    }
    // A chain has exactly one path. A heap-indexed directed tree has exactly
    // one parent per child: the oracle is arithmetic, not a second graph search.
    // UnreachableBest's |goal-node| heuristic uniquely selects the largest leaf.
    for (unsigned node = nodeCount - 1; node != 0;) {
        unsigned parent = shape == Shape::Chain ? node - 1 : (node - 1) / 2;
        fixture.expected.push_back({1.0, parent, node});
        node = parent;
    }
    std::ranges::reverse(fixture.expected);
    return fixture;
}

Search make_search(Fixture const& fixture) {
    return Search(
        [fixture = std::cref(
             fixture)](unsigned node, unsigned goal) -> std::expected<double, Star::StarException> {
            return fixture.get().returnBest ? static_cast<double>(goal - node) : 0.0;
        },
        [fixture = std::cref(fixture)](unsigned node, Star::List<Edge>& neighbors)
            -> std::expected<void, Star::StarException> {
            for (auto const& edge : fixture.get().adjacency[node])
                neighbors.push_back(edge);
            return {};
        },
        [goal = fixture.goal](unsigned node) -> std::expected<bool, Star::StarException> {
            return node == goal;
        },
        fixture.returnBest);
}

std::expected<bool, Star::StarException> run_search(Search& search, Fixture const& fixture,
                                                    unsigned budget) {
    auto started = search.start(0, fixture.goal);
    if (!started)
        return std::unexpected(std::move(started.error()));
    // Unique-parent graphs enqueue at most node_count candidates. This bound
    // catches a stalled incremental search without timing an unbounded loop.
    for (std::size_t call = 0; call < fixture.adjacency.size() + 2; ++call) {
        auto status = search.explore(budget ? std::optional<unsigned>(budget) : std::nullopt);
        if (!status)
            return std::unexpected(std::move(status.error()));
        if (status->has_value())
            return **status;
    }
    return std::unexpected(
        Star::StarException("AStar benchmark exceeded its bounded exploration calls"));
}

void record_diagnostics() {
    auto enabled = std::getenv("ASTERBOUND_ASTAR_DIAGNOSTICS");
    if (!enabled || std::string_view(enabled) != "1")
        return;
    // Opt-in, once per process, before State timing. These deliberately broken
    // old domains are observations, never equivalent performance/oracle rows.
    static bool const recorded = [] {
        auto printOutcome =
            [](char const* name,
               std::expected<std::optional<bool>, Star::StarException> const& status,
               Search const& search) {
                if (!status) {
                    std::fprintf(stderr, "AStar diagnostic %s: error=%s\n", name,
                                 status.error().what().c_str());
                    return;
                }
                std::fprintf(stderr, "AStar diagnostic %s: status=%s; path=", name,
                             !status->has_value() ? "pending"
                             : **status           ? "true"
                                                  : "false");
                auto const& path = search.result();
                if (!path) {
                    std::fprintf(stderr, "none\n");
                    return;
                }
                double cost = 0.0;
                for (auto const& edge : *path) {
                    std::fprintf(stderr, "[%u>%u:%.17g]", edge.source, edge.target, edge.cost);
                    cost += edge.cost;
                }
                std::fprintf(stderr, "; edges=%zu; cost=%.17g\n", path->size(), cost);
            };
        Fixture rediscovery{{{{100.0, 0, 1}, {1.0, 0, 2}}, {{1.0, 1, 3}}, {{1.0, 2, 1}}, {}},
                            {},
                            3,
                            true,
                            false};
        for (bool pruned : {false, true}) {
            // Construct explicitly to change only maxFScore, not the graph/callbacks.
            Search search([](unsigned, unsigned)
                              -> std::expected<double, Star::StarException> { return 0.0; },
                          [fixture = std::cref(rediscovery)](unsigned node,
                                                             Star::List<Edge>& neighbors)
                              -> std::expected<void, Star::StarException> {
                              for (auto const& edge : fixture.get().adjacency[node])
                                  neighbors.push_back(edge);
                              return {};
                          },
                          [](unsigned node) -> std::expected<bool, Star::StarException> {
                              return node == 3;
                          },
                          false, {}, pruned ? std::optional<double>(3.0) : std::nullopt);
            auto started = search.start(0, 3);
            if (!started)
                std::fprintf(stderr, "AStar diagnostic start: error=%s\n",
                             started.error().what().c_str());
            else
                printOutcome(pruned ? "pruned_rediscovery" : "cheaper_rediscovery",
                             search.explore(), search);
        }
        auto partialFixture = make_fixture(Shape::UnreachableBest, 3);
        auto partial = make_search(partialFixture);
        auto started = partial.start(0, partialFixture.goal);
        if (!started)
            std::fprintf(stderr, "AStar diagnostic start: error=%s\n",
                         started.error().what().c_str());
        else {
            printOutcome("partial_first", partial.explore(), partial);
            printOutcome("partial_repeat", partial.explore(), partial);
        }
        return true;
    }();
    (void)recorded;
}

bool validate(benchmark::State& state, Fixture const& fixture, unsigned budget, unsigned restarts,
              std::uint64_t& inputFingerprint, std::uint64_t& outputFingerprint) {
    fingerprint(inputFingerprint, fixture.adjacency.size());
    fingerprint(inputFingerprint, fixture.goal);
    fingerprint(inputFingerprint, fixture.success);
    fingerprint(inputFingerprint, fixture.returnBest);
    fingerprint(inputFingerprint, budget);
    fingerprint(inputFingerprint, restarts);
    for (auto const& neighbors : fixture.adjacency) {
        fingerprint(inputFingerprint, neighbors.size());
        for (auto const& edge : neighbors)
            fingerprint_edge(inputFingerprint, edge);
    }
    auto search = make_search(fixture);
    for (unsigned restart = 0; restart < restarts; ++restart) {
        auto status = run_search(search, fixture, budget);
        if (!status) {
            state.SkipWithError(status.error().what());
            return false;
        }
        auto const& path = search.result();
        if (*status != fixture.success || !path || path->size() != fixture.expected.size()) {
            state.SkipWithError(
                "AStar status/path size differs from independent unique-parent oracle");
            return false;
        }
        fingerprint(outputFingerprint, *status);
        fingerprint(outputFingerprint, path.has_value());
        fingerprint(outputFingerprint, path->size());
        for (std::size_t index = 0; index < path->size(); ++index) {
            if ((*path)[index] != fixture.expected[index]) {
                state.SkipWithError(
                    "AStar complete path differs from independent unique-parent oracle");
                return false;
            }
            fingerprint_edge(outputFingerprint, (*path)[index]);
        }
        // Deliberately stop at the first terminal answer: the old returnBest
        // terminal-repeat bug is a regression-test domain, not comparable timing.
    }
    return true;
}

void benchmark_astar(benchmark::State& state, Shape shape, unsigned nodeCount, unsigned budget,
                     unsigned restarts) {
    record_diagnostics();
    auto fixture = make_fixture(shape, nodeCount);
    std::uint64_t inputFingerprint = 14695981039346656037ULL;
    std::uint64_t outputFingerprint = 14695981039346656037ULL;
    if (!validate(state, fixture, budget, restarts, inputFingerprint, outputFingerprint))
        return;
    state.SetLabel(std::format("nodes={}; searches/batch={}; budget={} (0=unlimited); "
                               "input={:016x}; output={:016x}",
                               nodeCount, restarts, budget, inputFingerprint, outputFingerprint));
    // Fixture/oracle construction and complete checks are untimed. One timed
    // batch owns one Search, restarts it 1 or 4 times, and destroys it (including
    // its final result). Earlier results are destroyed by the next start().
    // Thus restart rows amortize callback construction but do not leak the last
    // result's destruction outside timing. No result copies/extraction are used.
    for (auto _ : state) {
        (void)_;
        auto search = make_search(fixture);
        for (unsigned restart = 0; restart < restarts; ++restart) {
            auto status = run_search(search, fixture, budget);
            if (!status) {
                state.SkipWithError(status.error().what());
                return;
            }
            benchmark::DoNotOptimize(*status);
            benchmark::DoNotOptimize(search.result());
        }
    }
    std::uint64_t checkedInput = 14695981039346656037ULL;
    std::uint64_t checkedOutput = 14695981039346656037ULL;
    if (validate(state, fixture, budget, restarts, checkedInput, checkedOutput) &&
        (checkedInput != inputFingerprint || checkedOutput != outputFingerprint))
        state.SkipWithError("AStar fixture or complete output fingerprint changed after timing");
    state.SetItemsProcessed(state.iterations() * restarts);
}

BENCHMARK_CAPTURE(benchmark_astar, Chain128, Shape::Chain, 128, 0, 1)
    ->Name("Core/AStar/chain128")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(benchmark_astar, Chain1024, Shape::Chain, 1024, 0, 1)
    ->Name("Core/AStar/chain1024")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(benchmark_astar, Tree255, Shape::Tree, 255, 0, 1)
    ->Name("Core/AStar/branch255")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(benchmark_astar, Best255, Shape::UnreachableBest, 255, 0, 1)
    ->Name("Core/AStar/unreachable_best255")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(benchmark_astar, Chain128Restart, Shape::Chain, 128, 1, 4)
    ->Name("Core/AStar/chain128_restart4_budget1")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(benchmark_astar, Chain1024Restart, Shape::Chain, 1024, 8, 4)
    ->Name("Core/AStar/chain1024_restart4_budget8")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(benchmark_astar, Tree255Restart, Shape::Tree, 255, 8, 4)
    ->Name("Core/AStar/branch255_restart4_budget8")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(benchmark_astar, Best255Restart, Shape::UnreachableBest, 255, 8, 4)
    ->Name("Core/AStar/unreachable_best255_restart4_budget8")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);

}  // namespace a_star_benchmarks

namespace {

namespace asset_path_benchmarks {

using Star::String;

constexpr std::size_t BATCH_SIZE = 64;

enum class Operation {
    Split,
    Construct,
    Join,
    Filename,
    Extension,
    Directory,
    SetSubPath,
    RemoveSubPath,
    AddDirectives,
    RelativeTo,
    WriteText
};

struct Fixture {
    String input;
    String base;
    String replacement;
    String addedDirectives;
    String relative;
    Star::AssetPath locator;
    std::string original;
    std::string canonical;
    std::string originalSubpath;
    std::array<std::string, 11> expected;
};

std::vector<Fixture> make_fixtures(std::size_t directoryBytes) {
    std::vector<Fixture> fixtures;
    fixtures.reserve(BATCH_SIZE);
    for (std::size_t index = 0; index < BATCH_SIZE; ++index) {
        std::string directory = "/";
        while (directory.size() + std::string_view("星/").size() <= directoryBytes)
            directory += "星/";
        while (directory.size() < directoryBytes)
            directory += '/';
        auto filename = std::format("image{:02}.png", index);
        auto base = directory + filename;
        auto subpath = std::format("frame:{}:星", index);
        std::string directives = "?flipx?multiply=ffffff";
        auto original = base + ":" + subpath + "??flipx???multiply=ffffff?";
        auto canonical = base + ":" + subpath + directives;
        auto replacement = std::format("other:{}:月", index);
        std::string added = "?flipy";
        auto relative = std::format("next{:02}.png:idle??flipx", index);
        Fixture fixture{String(original),
                        String(base),
                        String(replacement),
                        String(added),
                        String(relative),
                        Star::AssetPath::split(String(original)),
                        original,
                        canonical,
                        subpath,
                        {canonical, canonical, canonical, filename, "png", directory,
                         base + ":" + replacement + directives, base + directives,
                         original + "flipy", directory + relative, canonical}};
        fixtures.push_back(std::move(fixture));
    }
    return fixtures;
}

template <Operation operation>
concept asset_path_operation = operation >= Operation::Split && operation <= Operation::WriteText;

template <Operation operation>
requires asset_path_operation<operation>
auto execute(Fixture const& fixture) {
    using Star::AssetPath;
    if constexpr (operation == Operation::Split)
        return AssetPath::split(fixture.input);
    else if constexpr (operation == Operation::Construct)
        return AssetPath(std::string_view(fixture.input.utf8()));
    else if constexpr (operation == Operation::Join)
        return AssetPath::join(fixture.locator);
    else if constexpr (operation == Operation::Filename)
        return AssetPath::filename(fixture.base);
    else if constexpr (operation == Operation::Extension)
        return AssetPath::extension(fixture.base);
    else if constexpr (operation == Operation::Directory)
        return AssetPath::directory(fixture.input);
    else if constexpr (operation == Operation::SetSubPath)
        return AssetPath::set_sub_path(fixture.input, fixture.replacement);
    else if constexpr (operation == Operation::RemoveSubPath)
        return AssetPath::remove_sub_path(fixture.input);
    else if constexpr (operation == Operation::AddDirectives)
        return AssetPath::add_directives(fixture.input, fixture.addedDirectives);
    else if constexpr (operation == Operation::RelativeTo)
        return AssetPath::relative_to(fixture.input, fixture.relative);
    else {
        Star::TextBuffer output;
        Star::write_text(output, fixture.locator);
        return output;
    }
}

// Stable byte fingerprints, not std::hash: labels remain comparable across builds.
void fingerprint(std::uint64_t& value, std::string_view text) {
    for (unsigned char byte : text) {
        value ^= byte;
        value *= 1099511628211ULL;
    }
    value ^= 255;
    value *= 1099511628211ULL;
}

template <Operation operation>
requires asset_path_operation<operation>
bool validate(benchmark::State& state, std::vector<Fixture> const& fixtures,
              std::uint64_t& fixtureFingerprint, std::uint64_t& resultFingerprint) {
    for (auto const& fixture : fixtures) {
        auto result = execute<operation>(fixture);
        auto text = [&]() -> std::string {
            if constexpr (operation == Operation::Split || operation == Operation::Construct) {
                if (result.basePath != fixture.base || !result.subPath ||
                    result.subPath->utf8() != fixture.originalSubpath)
                    return {};
                return Star::AssetPath::join(result).utf8();
            } else if constexpr (operation == Operation::WriteText)
                return std::string(result.view());
            else
                return result.utf8();
        }();
        if (text != fixture.expected[static_cast<std::size_t>(operation)] ||
            fixture.input.utf8() != fixture.original ||
            Star::AssetPath::join(fixture.locator).utf8() != fixture.canonical) {
            state.SkipWithError(
                "AssetPath output or original fixture differs from independent oracle");
            return false;
        }
        fingerprint(fixtureFingerprint, fixture.original);
        fingerprint(fixtureFingerprint, fixture.base.utf8());
        fingerprint(fixtureFingerprint, fixture.replacement.utf8());
        fingerprint(fixtureFingerprint, fixture.addedDirectives.utf8());
        fingerprint(fixtureFingerprint, fixture.relative.utf8());
        fingerprint(fixtureFingerprint, fixture.canonical);
        fingerprint(resultFingerprint, text);
    }
    return true;
}

template <Operation operation>
requires asset_path_operation<operation>
void benchmark_asset_path(benchmark::State& state) {
    auto fixtures = make_fixtures(static_cast<std::size_t>(state.range(0)));
    std::uint64_t fixtureFingerprint = 14695981039346656037ULL;
    std::uint64_t resultFingerprint = 14695981039346656037ULL;
    if (!validate<operation>(state, fixtures, fixtureFingerprint, resultFingerprint))
        return;
    state.SetLabel(std::format("batch=64; directory_bytes={}; fixture={:016x}; result={:016x}",
                               state.range(0), fixtureFingerprint, resultFingerprint));
    // Fixtures, independent oracles and full validation are untimed. Each result
    // is destroyed inside the timed batch; join/write_text use prebuilt locators.
    for (auto _ : state) {
        (void)_;
        for (auto const& fixture : fixtures) {
            benchmark::DoNotOptimize(fixture);
            auto result = execute<operation>(fixture);
            benchmark::DoNotOptimize(result);
        }
    }
    fixtureFingerprint = 14695981039346656037ULL;
    resultFingerprint = 14695981039346656037ULL;
    validate<operation>(state, fixtures, fixtureFingerprint, resultFingerprint);
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(BATCH_SIZE));
}

BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::Split)
    ->Name("Core/AssetPath/split")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::Construct)
    ->Name("Core/AssetPath/constructor_string_view")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::Join)
    ->Name("Core/AssetPath/join")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::Filename)
    ->Name("Core/AssetPath/filename_base_only")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::Extension)
    ->Name("Core/AssetPath/extension_base_only")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::Directory)
    ->Name("Core/AssetPath/directory")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::SetSubPath)
    ->Name("Core/AssetPath/setSubPath")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::RemoveSubPath)
    ->Name("Core/AssetPath/removeSubPath")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::AddDirectives)
    ->Name("Core/AssetPath/addDirectives")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::RelativeTo)
    ->Name("Core/AssetPath/relative_to")
    ->Arg(32)
    ->Arg(1024);
BENCHMARK_TEMPLATE(benchmark_asset_path, Operation::WriteText)
    ->Name("Core/AssetPath/write_text")
    ->Arg(32)
    ->Arg(1024);

}  // namespace asset_path_benchmarks

using Star::EnumMap;
using Star::Json;
using Star::JsonArray;
using Star::JsonObject;
using Star::PerlinType;
using Star::String;

// Fixture construction and semantic validation precede the State iteration
// range, so Google Benchmark excludes them from timing. Only the explicitly
// named ConstructDestroy case times table construction and destruction.
constexpr auto FIXED_PERLIN_NAMES = Star::sorted_enum_names(std::array{
    std::pair{PerlinType::Uninitialized, std::string_view("uninitialized")},
    std::pair{PerlinType::Perlin, std::string_view("perlin")},
    std::pair{PerlinType::Billow, std::string_view("billow")},
    std::pair{PerlinType::RidgedMulti, std::string_view("ridgedMulti")},
});

auto make_perlin_map() {
    std::array<std::pair<PerlinType, String>, FIXED_PERLIN_NAMES.size()> entries;
    for (std::size_t i = 0; i < entries.size(); ++i)
        entries[i] = {FIXED_PERLIN_NAMES[i].first, String(FIXED_PERLIN_NAMES[i].second)};
    return EnumMap<PerlinType>::from(entries);
}

// A borrowed optional array access candidate, not a replacement enum_name API:
// enum_name is checked and constructs a diagnostic on a missing enum value.
std::optional<std::string_view> array_perlin_name(PerlinType value) {
    auto found = std::lower_bound(FIXED_PERLIN_NAMES.begin(), FIXED_PERLIN_NAMES.end(), value,
                                  [](auto const& pair, auto key) { return pair.first < key; });
    if (found == FIXED_PERLIN_NAMES.end() || found->first != value)
        return std::nullopt;
    return found->second;
}

struct PerlinQueries {
    std::array<PerlinType, 4> hits{PerlinType::Uninitialized, PerlinType::Perlin,
                                   PerlinType::Billow, PerlinType::RidgedMulti};
    std::array<PerlinType, 4> misses{static_cast<PerlinType>(4), static_cast<PerlinType>(5),
                                     static_cast<PerlinType>(6), static_cast<PerlinType>(7)};
    std::array<String, 12> reverseHits{"uninitialized", "perlin", "billow", "ridgedMulti",
                                       "UNINITIALIZED", "PERLIN", "BILLOW", "RIDGEDMULTI",
                                       "uNiNiTiAlIzEd", "pErLiN", "bIlLoW", "rIdGeDmUlTi"};
    std::array<String, 4> reverseMisses{"", "perlin-extra", "ridgedMult", "日本語"};
};

bool validate_perlin(benchmark::State& state, EnumMap<PerlinType> const& dynamic,
                     PerlinQueries const& queries) {
    if (dynamic.size() != FIXED_PERLIN_NAMES.size()) {
        state.SkipWithError("Perlin table size differs from the four-entry candidate");
        return false;
    }
    for (auto const& [value, spelling] : FIXED_PERLIN_NAMES) {
        auto dynamicOptional = dynamic.maybe_right(value);
        auto dynamicChecked = dynamic.get_right(value);
        auto fixedChecked = Star::enum_name<FIXED_PERLIN_NAMES>(value);
        auto fixedOptional = array_perlin_name(value);
        if (!dynamicOptional || !dynamicChecked || !fixedChecked || !fixedOptional ||
            dynamicOptional->utf8() != spelling || dynamicChecked->get().utf8() != spelling ||
            *fixedChecked != spelling || *fixedOptional != spelling) {
            state.SkipWithError("Perlin forward candidates disagree");
            return false;
        }
    }
    for (auto value : queries.misses) {
        if (dynamic.maybe_right(value) || array_perlin_name(value)) {
            state.SkipWithError("Perlin optional forward miss unexpectedly matched");
            return false;
        }
    }
    for (std::size_t i = 0; i < queries.reverseHits.size(); ++i) {
        auto dynamicValue = dynamic.maybe_left(queries.reverseHits[i]);
        auto fixedValue =
            Star::maybe_enum_value<FIXED_PERLIN_NAMES>(Star::StringView(queries.reverseHits[i]));
        auto expected = queries.hits[i % queries.hits.size()];
        if (!dynamicValue || !fixedValue || !*dynamicValue || !*fixedValue ||
            **dynamicValue != expected || **fixedValue != expected) {
            state.SkipWithError("Perlin reverse candidates disagree on case-insensitive hits");
            return false;
        }
    }
    for (auto const& text : queries.reverseMisses) {
        auto dynamicValue = dynamic.maybe_left(text);
        auto fixedValue = Star::maybe_enum_value<FIXED_PERLIN_NAMES>(Star::StringView(text));
        if (!dynamicValue || !fixedValue || *dynamicValue || *fixedValue) {
            state.SkipWithError("Perlin reverse optional miss returned an error or a match");
            return false;
        }
    }
    return true;
}

template <bool fixed, bool hit>
void bm_perlin_forward_optional(benchmark::State& state) {
    auto fixture = make_perlin_map();
    if (!fixture) {
        state.SkipWithError("Perlin EnumMap fixture construction failed");
        return;
    }
    auto const& dynamic = *fixture;
    PerlinQueries queries;
    if (!validate_perlin(state, dynamic, queries))
        return;
    auto const& values = hit ? queries.hits : queries.misses;
    state.SetLabel(fixed ? "borrowed string_view optional; prebuilt array"
                         : "owning String optional; existing EnumMap");
    for (auto _ : state) {
        (void)_;
        for (auto value : values) {
            benchmark::DoNotOptimize(value);
            if constexpr (fixed) {
                auto result = array_perlin_name(value);
                benchmark::DoNotOptimize(result);
            } else {
                auto result = dynamic.maybe_right(value);
                benchmark::DoNotOptimize(result);
            }
        }
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(values.size()));
}

template <bool fixed>
void bm_perlin_forward_checked_hit(benchmark::State& state) {
    auto fixture = make_perlin_map();
    if (!fixture) {
        state.SkipWithError("Perlin EnumMap fixture construction failed");
        return;
    }
    auto const& dynamic = *fixture;
    PerlinQueries queries;
    if (!validate_perlin(state, dynamic, queries))
        return;
    state.SetLabel(fixed ? "checked borrowed string_view; enum_name helper"
                         : "checked borrowed String reference; EnumMap::get_right");
    for (auto _ : state) {
        (void)_;
        for (auto value : queries.hits) {
            benchmark::DoNotOptimize(value);
            if constexpr (fixed) {
                auto result = Star::enum_name<FIXED_PERLIN_NAMES>(value);
                if (!result) {
                    state.SkipWithError("enum_name failed for a validated hit");
                    return;
                }
                benchmark::DoNotOptimize(*result);
            } else {
                auto result = dynamic.get_right(value);
                if (!result) {
                    state.SkipWithError("EnumMap::get_right failed for a validated hit");
                    return;
                }
                benchmark::DoNotOptimize(result->get().utf8());
            }
        }
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(queries.hits.size()));
}

template <bool fixed, bool hit>
void bm_perlin_reverse_optional(benchmark::State& state) {
    auto fixture = make_perlin_map();
    if (!fixture) {
        state.SkipWithError("Perlin EnumMap fixture construction failed");
        return;
    }
    auto const& dynamic = *fixture;
    PerlinQueries queries;
    if (!validate_perlin(state, dynamic, queries))
        return;
    auto const& texts = [&]() -> auto const& {
        if constexpr (hit)
            return queries.reverseHits;
        else
            return queries.reverseMisses;
    }();
    state.SetLabel(hit ? "prebuilt String queries; canonical/upper/mixed ASCII case"
                       : "prebuilt String queries; successful empty optionals, no diagnostics");
    for (auto _ : state) {
        (void)_;
        for (auto const& text : texts) {
            benchmark::DoNotOptimize(text);
            auto result = [&] {
                if constexpr (fixed)
                    return Star::maybe_enum_value<FIXED_PERLIN_NAMES>(Star::StringView(text));
                else
                    return dynamic.maybe_left(text);
            }();
            if (!result) {
                state.SkipWithError("Perlin reverse lookup failed for validated UTF-8");
                return;
            }
            benchmark::DoNotOptimize(*result);
        }
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(texts.size()));
}

void bm_perlin_dynamic_construct_destroy(benchmark::State& state) {
    std::array<std::pair<PerlinType, String>, 4> entries;
    for (std::size_t i = 0; i < entries.size(); ++i)
        entries[i] = {FIXED_PERLIN_NAMES[i].first,
                      String(std::string(FIXED_PERLIN_NAMES[i].second))};
    auto validation = EnumMap<PerlinType>::from(entries);
    PerlinQueries queries;
    if (!validation || !validate_perlin(state, *validation, queries)) {
        state.SkipWithError("EnumMap construction validation failed");
        return;
    }
    state.SetLabel("EnumMap::from prebuilt owning Strings + destruction; NOT process startup");
    for (auto _ : state) {
        (void)_;
        auto result = EnumMap<PerlinType>::from(entries);
        if (!result) {
            state.SkipWithError("EnumMap::from failed for validated unique entries");
            return;
        }
        benchmark::DoNotOptimize(*result);
    }
    state.SetItemsProcessed(state.iterations());
}

namespace key_name_benchmarks {
using Star::Key;
using Star::KEY_NAMES;
using Keys = Star::PerfectEnumMap<KEY_NAMES>;

// Keep the sorted-index baseline independent of the checked enum lookup API.
constexpr int compare_ascii(std::string_view a, std::string_view b) {
    auto fold = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        if (int difference = fold(a[i]) - fold(b[i]))
            return difference;
    }
    return (a.size() > b.size()) - (a.size() < b.size());
}

std::optional<Key> binary_value(std::string_view text) {
    static constexpr auto INDICES = [] {
        std::array<std::size_t, KEY_NAMES.size()> indices{};
        std::iota(indices.begin(), indices.end(), 0);
        std::sort(indices.begin(), indices.end(), [](auto a, auto b) {
            return compare_ascii(KEY_NAMES[a].second, KEY_NAMES[b].second) < 0;
        });
        return indices;
    }();
    auto found = std::lower_bound(INDICES.begin(), INDICES.end(), text, [](auto index, auto query) {
        return compare_ascii(KEY_NAMES[index].second, query) < 0;
    });
    if (found == INDICES.end() || compare_ascii(KEY_NAMES[*found].second, text) != 0)
        return std::nullopt;
    return KEY_NAMES[*found].first;
}

template <bool perfect, bool hit>
void reverse_lookup(benchmark::State& state) {
    std::array<std::string, KEY_NAMES.size()> queries;
    for (std::size_t i = 0; i < queries.size(); ++i) {
        auto const& [key, spelling] = KEY_NAMES[i];
        auto& query = queries[i];
        query = spelling;
        for (char& c : query)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        if constexpr (!hit)
            query += '~';
        auto expected = hit ? std::optional{key} : std::nullopt;
        if (Keys::find_value(query) != expected || binary_value(query) != expected) {
            state.SkipWithError("Unexpected key name lookup result");
            return;
        }
    }
    for (auto _ : state) {
        for (std::string_view query : queries) {
            benchmark::DoNotOptimize(query);
            auto result = perfect ? Keys::find_value(query) : binary_value(query);
            benchmark::DoNotOptimize(result);
        }
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(queries.size()));
}

BENCHMARK_TEMPLATE(reverse_lookup, true, true)->Name("Core/EnumMap/Key/Reverse/Perfect/Hit");
BENCHMARK_TEMPLATE(reverse_lookup, false, true)->Name("Core/EnumMap/Key/Reverse/Binary/Hit");
BENCHMARK_TEMPLATE(reverse_lookup, true, false)->Name("Core/EnumMap/Key/Reverse/Perfect/Miss");
BENCHMARK_TEMPLATE(reverse_lookup, false, false)->Name("Core/EnumMap/Key/Reverse/Binary/Miss");
}  // namespace key_name_benchmarks

void measure_bimap_move(benchmark::State& state) {
    Star::BiMap<int, int> table;
    for (int i = 0; i < 128; ++i)
        table.insert(i, i + 1);
    for (auto _ : state) {
        Star::BiMap<int, int> moved(std::move(table));
        benchmark::DoNotOptimize(moved);
        table = std::move(moved);
        benchmark::DoNotOptimize(table);
    }
    if (table.size() != 128 || table.maybe_left(128) != 127)
        state.SkipWithError("Move lost a mapping");
}

void measure_bimap_conflict(benchmark::State& state, bool leftConflict) {
    Star::BiMap<int, int> table;
    for (int i = 0; i < 128; ++i)
        table.insert(i, i + 1);
    for (auto _ : state) {
        auto result = leftConflict ? table.insert({64, 200}) : table.insert({200, 65});
        if (result.second || (*result.first).first != 64) {
            state.SkipWithError("Duplicate returned the wrong mapping");
            break;
        }
        benchmark::DoNotOptimize(result);
    }
}

BENCHMARK(measure_bimap_move)->Name("Core/BiMap/MoveRoundTrip128");
BENCHMARK_CAPTURE(measure_bimap_conflict, Left, true)->Name("Core/BiMap/LeftConflict128");
BENCHMARK_CAPTURE(measure_bimap_conflict, Right, false)->Name("Core/BiMap/RightConflict128");

Json numeric_array(std::size_t count) {
    JsonArray values;
    values.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto value = static_cast<std::int64_t>((i * 7919) % 2000001) - 1000000;
        if (i % 2)
            values.push_back(Json(static_cast<double>(value) / 8.0));
        else
            values.push_back(Json(value));
    }
    return Json(std::move(values));
}

Json unicode_document(std::size_t count) {
    JsonArray rows;
    rows.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        rows.push_back(Json(JsonObject{
            {"index", Json(i)},
            {"日本語", Json("星の世界 — café é 😀")},
            {"escapes", Json("quote: \"; slash: \\; newline:\n tab:\t control:\x01")},
            {"active", Json(i % 2 == 0)},
            {"nested", Json(JsonObject{{"nothing", Json()}, {"numbers", numeric_array(8)}})},
        }));
    }
    return Json(JsonObject{{"title", Json("Unicode mixed document / Ελληνικά")},
                           {"rows", Json(std::move(rows))}});
}

template <bool unicode>
void bm_json_serialize(benchmark::State& state) {
    auto count = static_cast<std::size_t>(state.range(0));
    auto document = unicode ? unicode_document(count) : numeric_array(count);
    auto reference = document.repr(0, false);
    if (!reference) {
        state.SkipWithError("JSON fixture serialization failed");
        return;
    }
    auto parsed = Json::parse_json(*reference);
    if (!parsed || *parsed != document) {
        state.SkipWithError("JSON serialization did not round-trip the deterministic fixture");
        return;
    }
    auto repeated = document.repr(0, false);
    if (!repeated || *repeated != *reference) {
        state.SkipWithError("JSON serialization output is inconsistent");
        return;
    }
    auto bytes = static_cast<std::int64_t>(reference->utf8().size());
    state.SetLabel(unicode
                       ? "repr(0,false); nested Unicode/escaped strings/numbers/bools/null; rows"
                       : "repr(0,false); alternating signed integers and exact eighths; elements");
    for (auto _ : state) {
        (void)_;
        auto result = document.repr(0, false);
        if (!result) {
            state.SkipWithError("JSON serialization failed for a validated fixture");
            return;
        }
        benchmark::DoNotOptimize(result->utf8().data());
        benchmark::DoNotOptimize(result->utf8().size());
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(count));
    state.SetBytesProcessed(state.iterations() * bytes);
}

using FlatLookupMap =
    Star::HashMap<String, std::uint64_t, Star::ValueHash<String>, std::equal_to<>>;
using StandardLookupMap =
    std::unordered_map<String, std::uint64_t, Star::ValueHash<String>, std::equal_to<>>;

struct MapQueries {
    std::vector<String> hits;
    std::vector<String> misses;

    explicit MapQueries(std::size_t count) {
        hits.reserve(count);
        misses.reserve(count);
        // Counts are powers of two. An odd multiplier permutes the complete set,
        // independently of map layout, without timing RNG or key construction.
        for (std::size_t i = 0; i < count; ++i) {
            auto key = (i * 4051) & (count - 1);
            hits.emplace_back(std::format("asset/{:08x}/deterministic-key", key));
            misses.emplace_back(std::format("absent/{:08x}/deterministic-key", key));
        }
    }
};

template <typename Map, bool hit>
void bm_map_lookup(benchmark::State& state) {
    auto count = static_cast<std::size_t>(state.range(0));
    MapQueries queries(count);
    Map map;
    map.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto inserted = map.emplace(queries.hits[i], static_cast<std::uint64_t>(i + 1));
        if (!inserted.second) {
            state.SkipWithError("Deterministic map keys are not unique");
            return;
        }
    }
    if (map.size() != count) {
        state.SkipWithError("Map fixture cardinality differs from the dataset");
        return;
    }
    for (std::size_t i = 0; i < count; ++i) {
        auto found = map.find(queries.hits[i]);
        if (found == map.end() || found->second != i + 1 ||
            map.find(queries.misses[i]) != map.end()) {
            state.SkipWithError("Map hit/miss semantics differ from the deterministic dataset");
            return;
        }
    }
    auto const& lookup = std::as_const(map);
    auto const& keys = hit ? queries.hits : queries.misses;
    state.SetLabel("Star::ValueHash<String>/std::equal_to<>; reserve(count); prebuilt permuted "
                   "String queries");
    for (auto _ : state) {
        (void)_;
        std::uint64_t checksum = 0;
        for (auto const& key : keys) {
            benchmark::DoNotOptimize(key);
            auto found = lookup.find(key);
            if (found != lookup.end())
                checksum += found->second;
        }
        benchmark::DoNotOptimize(checksum);
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(count));
}

BENCHMARK_TEMPLATE(bm_json_serialize, false)
    ->Name("Core/Json/NumericArraySerialize")
    ->Arg(16)
    ->Arg(256)
    ->Arg(4096)
    ->Arg(65536);
BENCHMARK_TEMPLATE(bm_json_serialize, true)
    ->Name("Core/Json/UnicodeMixedSerialize")
    ->Arg(1)
    ->Arg(16)
    ->Arg(256);

BENCHMARK_TEMPLATE(bm_perlin_forward_optional, false, true)
    ->Name("Core/Perlin/DynamicMaybeRight/Hit");
BENCHMARK_TEMPLATE(bm_perlin_forward_optional, false, false)
    ->Name("Core/Perlin/DynamicMaybeRight/Miss");
BENCHMARK_TEMPLATE(bm_perlin_forward_optional, true, true)
    ->Name("Core/Perlin/ArrayOptionalName/Hit");
BENCHMARK_TEMPLATE(bm_perlin_forward_optional, true, false)
    ->Name("Core/Perlin/ArrayOptionalName/Miss");
BENCHMARK_TEMPLATE(bm_perlin_forward_checked_hit, false)->Name("Core/Perlin/DynamicGetRight/Hit");
BENCHMARK_TEMPLATE(bm_perlin_forward_checked_hit, true)->Name("Core/Perlin/EnumNameHelper/Hit");
BENCHMARK_TEMPLATE(bm_perlin_reverse_optional, false, true)
    ->Name("Core/Perlin/DynamicMaybeLeft/Hit");
BENCHMARK_TEMPLATE(bm_perlin_reverse_optional, false, false)
    ->Name("Core/Perlin/DynamicMaybeLeft/Miss");
BENCHMARK_TEMPLATE(bm_perlin_reverse_optional, true, true)
    ->Name("Core/Perlin/MaybeEnumValueHelper/Hit");
BENCHMARK_TEMPLATE(bm_perlin_reverse_optional, true, false)
    ->Name("Core/Perlin/MaybeEnumValueHelper/Miss");
BENCHMARK(bm_perlin_dynamic_construct_destroy)
    ->Name("Core/Perlin/DynamicFromPrebuiltStringsConstructDestroy");

BENCHMARK_TEMPLATE(bm_map_lookup, FlatLookupMap, true)
    ->Name("Core/Map/HashMap/Hit")
    ->Arg(4)
    ->Arg(32)
    ->Arg(4096)
    ->Arg(65536);
BENCHMARK_TEMPLATE(bm_map_lookup, FlatLookupMap, false)
    ->Name("Core/Map/HashMap/Miss")
    ->Arg(4)
    ->Arg(32)
    ->Arg(4096)
    ->Arg(65536);
BENCHMARK_TEMPLATE(bm_map_lookup, StandardLookupMap, true)
    ->Name("Core/Map/UnorderedMap/Hit")
    ->Arg(4)
    ->Arg(32)
    ->Arg(4096)
    ->Arg(65536);
BENCHMARK_TEMPLATE(bm_map_lookup, StandardLookupMap, false)
    ->Name("Core/Map/UnorderedMap/Miss")
    ->Arg(4)
    ->Arg(32)
    ->Arg(4096)
    ->Arg(65536);

}  // namespace

namespace lua_benchmarks {
using namespace Star;

// Run core_benchmarks --benchmark_filter=Lua/ against both engine versions.
template <typename T>
bool checked(benchmark::State& state, std::expected<T, StarException> const& result) {
    if (result)
        return true;
    std::string message(result.error().what());
    state.SkipWithError(message.c_str());
    return false;
}

bool require(benchmark::State& state, bool condition, char const* message) {
    if (!condition)
        state.SkipWithError(message);
    return condition;
}

std::expected<LuaContext, StarException> make_context() {
    auto engine = LuaEngine::create();
    if (!engine)
        return std::unexpected(std::move(engine.error()));
    return (*engine)->create_context();
}

template <typename Function>
bool install_callback(benchmark::State& state, LuaContext& context, Function&& callback) {
    auto function = context.create_function(std::forward<Function>(callback));
    return checked(state, function) && checked(state, context.set("native", *function)) &&
           checked(state, context.load(R"LUA(
        function entry(...)
          return native(...)
        end
      )LUA"));
}

template <typename Operation, typename Validate>
bool measure(benchmark::State& state, Operation&& operation, Validate&& validate) {
    // Retain only the final output for untimed validation. Moving the next result
    // over the previous one includes ordinary output release in each sample.
    auto result = operation();
    if (!checked(state, result) || !validate(result))
        return false;
    for (auto _ : state) {
        result = operation();
        if (!checked(state, result))
            return false;
        benchmark::DoNotOptimize(result);
    }
    if (!validate(result))
        return false;
    state.SetItemsProcessed(state.iterations());
    return true;
}

template <bool usePath>
void bm_invoke(benchmark::State& state) {
    auto context = make_context();
    if (!checked(state, context) || !checked(state, context->load(R"LUA(
        api = {nested = {}}
        function api.nested.add(a, b) return a + b end
      )LUA")))
        return;
    String const path = "api.nested.add";
    auto function = context->get_path<LuaFunction>(path.utf8());
    if (!checked(state, function))
        return;
    measure(
        state,
        [&] {
            if constexpr (usePath)
                return context->invoke_path<int>(path.utf8(), 17, 25);
            else
                return function->invoke<int>(17, 25);
        },
        [&](auto const& result) {
            return require(state, *result == 42, "Lua invocation returned the wrong sum");
        });
}

template <typename T>
T payload();

template <>
int payload<int>() {
    return 42;
}

template <>
String payload<String>() {
    static constexpr char TEXT[] =
        "native callback payload: UTF-8 \xc3\xa9 / \xe6\xb0\xb4 / embedded\0NUL";
    return String(std::string_view(TEXT, sizeof(TEXT) - 1));
}

template <>
Vec2F payload<Vec2F>() {
    return Vec2F(1.25f, -3.5f);
}

template <>
Json payload<Json>() {
    return JsonObject{{"name", "nested callback"},
                      {"enabled", true},
                      {"rows", JsonArray{JsonObject{{"id", 1}, {"samples", JsonArray{1, 2, 3}}},
                                         JsonObject{{"id", 2}, {"samples", JsonArray{5, 8, 13}}}}},
                      {"metadata", JsonObject{{"empty", JsonArray{}}, {"missing", Json()}}}};
}

template <typename T>
void bm_callback_round_trip(benchmark::State& state) {
    auto context = make_context();
    if (!checked(state, context) ||
        !install_callback(state, *context, [](T value) { return value; }))
        return;
    auto input = payload<T>();
    auto function = context->get<LuaFunction>("entry");
    if (!checked(state, function))
        return;
    measure(
        state, [&] { return function->template invoke<T>(input); },
        [&](auto const& result) {
            return require(state, *result == input,
                           "Native callback round-trip changed the payload");
        });
}

enum class ReturnKind { Void, Single, Tuple, Variadic };

template <ReturnKind kind>
using ReturnType = std::conditional_t<
    kind == ReturnKind::Void, void,
    std::conditional_t<
        kind == ReturnKind::Single, int,
        std::conditional_t<kind == ReturnKind::Tuple, LuaTupleReturn<int, int>, LuaVariadic<int>>>>;

template <ReturnKind kind>
auto return_callback(std::uint64_t& calls) {
    if constexpr (kind == ReturnKind::Void) {
        return [&calls] { ++calls; };
    } else if constexpr (kind == ReturnKind::Single) {
        return [&calls] {
            ++calls;
            return 11;
        };
    } else if constexpr (kind == ReturnKind::Tuple) {
        return [&calls] {
            ++calls;
            return lua_tuple_return(11, 22);
        };
    } else {
        return [&calls] {
            ++calls;
            return LuaVariadic<int>{11, 22, 33};
        };
    }
}

template <ReturnKind kind>
bool validate_return(benchmark::State& state,
                     std::expected<ReturnType<kind>, StarException> const& result) {
    if constexpr (kind == ReturnKind::Void) {
        return true;
    } else if constexpr (kind == ReturnKind::Single) {
        return require(state, *result == 11, "Single Lua return changed");
    } else if constexpr (kind == ReturnKind::Tuple) {
        int first = 0;
        int second = 0;
        lua_tie(first, second) = *result;
        return require(state, first == 11 && second == 22, "Tuple Lua returns changed");
    } else {
        return require(state, *result == LuaVariadic<int>{11, 22, 33},
                       "Variadic Lua returns changed");
    }
}

template <ReturnKind kind>
void bm_callback_return(benchmark::State& state) {
    // The callback's borrowed capture outlives the context and engine.
    std::uint64_t calls = 0;
    auto context = make_context();
    if (!checked(state, context) ||
        !install_callback(state, *context, return_callback<kind>(calls)))
        return;
    auto function = context->get<LuaFunction>("entry");
    if (!checked(state, function))
        return;
    if (measure(
            state, [&] { return function->template invoke<ReturnType<kind>>(); },
            [&](auto const& result) { return validate_return<kind>(state, result); }))
        require(state, calls == static_cast<std::uint64_t>(state.iterations()) + 1,
                "Native return callback did not run exactly once per invocation");
}

template <ReturnKind kind>
void bm_declared_return(benchmark::State& state) {
    auto context = make_context();
    if (!checked(state, context) ||
        !checked(state, context->load("function entry() return 11, 22, 33 end")))
        return;
    auto function = context->get<LuaFunction>("entry");
    if (!checked(state, function))
        return;
    // Identical Lua producer: only the caller's declared return arity varies.
    measure(
        state, [&] { return function->template invoke<ReturnType<kind>>(); },
        [&](auto const& result) { return validate_return<kind>(state, result); });
}

void bm_context_create_destroy(benchmark::State& state) {
    auto engine = LuaEngine::create();
    if (!checked(state, engine))
        return;
    auto retained = (*engine)->create_context();
    if (!checked(state, retained) || !checked(state, retained->set("sentinel", 42)))
        return;
    {
        auto independent = (*engine)->create_context();
        if (!checked(state, independent))
            return;
        auto sentinel = independent->get<LuaValue>("sentinel");
        if (!checked(state, sentinel) ||
            !require(state, std::holds_alternative<LuaNilType>(*sentinel),
                     "Lua contexts share globals"))
            return;
    }
    state.SetLabel("context creation + host reference destruction; automatic Lua GC");
    if (!measure(
            state,
            [&]() -> std::expected<void, StarException> {
                auto context = (*engine)->create_context();
                if (!context)
                    return std::unexpected(std::move(context.error()));
                benchmark::DoNotOptimize(*context);
                return {};
            },
            [](auto const&) { return true; }))
        return;
    auto sentinel = retained->get<int>("sentinel");
    if (checked(state, sentinel))
        require(state, *sentinel == 42, "Context creation changed a retained context");
}

void bm_coroutine_yield_resume(benchmark::State& state) {
    auto context = make_context();
    if (!checked(state, context) || !checked(state, context->load(R"LUA(
        function run(value)
          while true do
            value = coroutine.yield(value * 2)
          end
        end
      )LUA")))
        return;
    auto function = context->get<LuaFunction>("run");
    auto thread = context->engine().create_thread();
    if (!checked(state, function) || !checked(state, thread) ||
        !checked(state, thread->push_function(*function)))
        return;
    if (measure(
            state, [&] { return thread->resume<int>(7); },
            [&](auto const& result) {
                return require(state, result->has_value() && **result == 14,
                               "Coroutine yielded the wrong value");
            }))
        require(state, thread->status() == LuaThread::Status::Active,
                "Yielding coroutine stopped unexpectedly");
}

void read_path_string(benchmark::State& state) {
    auto context = make_context();
    String path = "nested.child.value";
    String text = payload<String>();
    if (!checked(state, context) || !checked(state, context->set_path(path.utf8(), text)))
        return;
    measure(
        state, [&] { return context->get_path<String>(path.utf8()); },
        [&](auto const& result) {
            return require(state, *result == text, "Path changed binary string");
        });
}

void install_callback_group(benchmark::State& state) {
    auto context = make_context();
    if (!checked(state, context))
        return;
    LuaCallbacks callbacks;
    for (int i = 0; i < 16; ++i) {
        if (!checked(state, callbacks.register_callback(Star::format("f{}", i),
                                                        [i](int value) { return value + i; })))
            return;
    }
    String name = "group";
    for (auto _ : state) {
        if (!checked(state, context->remove(name)) ||
            !checked(state, context->set_callbacks(name, callbacks)))
            return;
    }
    auto result = context->eval<int>("group.f0(1) + group.f15(2)");
    if (checked(state, result))
        require(state, *result == 18, "Installed group lost callable state");
}

void utility_calls(benchmark::State& state) {
    RandomService random(42);
    Logger logger;
    LogMap logMap;
    auto context = make_context();
    auto callbacks = lua_bindings::make_utility_callbacks(random, logger, logMap);
    if (!checked(state, context) || !checked(state, callbacks) ||
        !checked(state, context->set_callbacks("sb", *callbacks)))
        return;
    auto loaded = context->load(R"LUA(
    local text = string.rep("abcdef", 60)
    local tags = {}
    for i=1,64 do tags["key"..i] = "value"..i end
    function plain() sb.logInfo(text) end
    function formatted() sb.logInfo("%s/%s/%s/%s", 1, 2, 3, 4) end
    function tagged() return sb.formatTags("<key1>/<key64>", tags) end
  )LUA");
    if (!checked(state, loaded))
        return;
    std::string_view name = state.range(0) == 0   ? "plain"
                            : state.range(0) == 1 ? "formatted"
                                                  : "tagged";
    auto fn = context->get<LuaFunction>(name);
    if (!checked(state, fn))
        return;
    for (auto _ : state) {
        auto result = fn->invoke<LuaValue>();
        if (!checked(state, result))
            return;
        benchmark::DoNotOptimize(result);
    }
}
BENCHMARK(utility_calls)->Name("Lua/Utility")->Arg(0)->Arg(1)->Arg(2);
BENCHMARK(read_path_string)->Name("Lua/Path/ReadNestedBinaryString");
BENCHMARK(install_callback_group)->Name("Lua/Bindings/Replace16Callbacks");
BENCHMARK_TEMPLATE(bm_invoke, false)->Name("Lua/Invoke/Direct");
BENCHMARK_TEMPLATE(bm_invoke, true)->Name("Lua/Invoke/Path");
BENCHMARK_TEMPLATE(bm_callback_round_trip, int)->Name("Lua/Callback/Scalar");
BENCHMARK_TEMPLATE(bm_callback_round_trip, String)->Name("Lua/Callback/String");
BENCHMARK_TEMPLATE(bm_callback_round_trip, Vec2F)->Name("Lua/Callback/Vector");
BENCHMARK_TEMPLATE(bm_callback_round_trip, Json)->Name("Lua/Callback/NestedJson");
BENCHMARK_TEMPLATE(bm_callback_return, ReturnKind::Void)->Name("Lua/CallbackReturn/Void");
BENCHMARK_TEMPLATE(bm_callback_return, ReturnKind::Single)->Name("Lua/CallbackReturn/Single");
BENCHMARK_TEMPLATE(bm_callback_return, ReturnKind::Tuple)->Name("Lua/CallbackReturn/Tuple");
BENCHMARK_TEMPLATE(bm_callback_return, ReturnKind::Variadic)->Name("Lua/CallbackReturn/Variadic");
BENCHMARK_TEMPLATE(bm_declared_return, ReturnKind::Void)->Name("Lua/DeclaredReturn/Void");
BENCHMARK_TEMPLATE(bm_declared_return, ReturnKind::Single)->Name("Lua/DeclaredReturn/Single");
BENCHMARK_TEMPLATE(bm_declared_return, ReturnKind::Tuple)->Name("Lua/DeclaredReturn/Tuple");
BENCHMARK_TEMPLATE(bm_declared_return, ReturnKind::Variadic)->Name("Lua/DeclaredReturn/Variadic");
BENCHMARK(bm_context_create_destroy)->Name("Lua/Context/CreateDestroy");
BENCHMARK(bm_coroutine_yield_resume)->Name("Lua/Coroutine/YieldResume");
}  // namespace lua_benchmarks

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv);
}
