module;
import std;
import star.format;
import star.game_types;
import star.simulation_boundary;
import star.simulation_batches;
import star.performance;
#if defined(STAR_ENABLE_STDEXEC)
import stdexec;
import star.stdexec;
#endif

namespace Star {

// The scheduler owns deadlines and catches up by running another turn. Never
// integrate the wall time spent sleeping, waiting for ownership or doing IO.
struct SimulationClock {
    float delta;
    static SimulationClock server(GameTiming const& timing) {
        return {timing.server_time_step() * timing.time_scale()};
    }
    static SimulationClock client(GameTiming::ClientSnapshot timing) {
        return {timing.scaled_time_step()};
    }
    bool advances(bool paused) const noexcept {
        auto const bits = std::bit_cast<std::uint32_t>(delta);
        return !paused && bits > 0 && bits < 0x7f800000u;
    }
};

enum class TickPhase : std::uint8_t {
    Timers,
    Entities,
    Scripts,
    Damage,
    Environment,
    Blocks,
    Storage,
    Effects,
    Removal,
    Replies,
    Replication,
    Finish,
    Count
};

// World callbacks may re-enter arbitrary systems. Only preparations over
// disjoint borrowed inputs and private outputs may share a wave.
enum class SystemThread : std::uint8_t { Owner, Worker };
enum class TickResource : std::uint32_t {
    World,
    Entities,
    Spatial,
    Motion,
    Plans,
    Entries,
    Scripts,
    Tiles,
    Damage,
    Storage,
    Network,
    Presentation,
    Clock,
    Classification,
    LocalBounds,
    EnvironmentSamples,
    ContactCandidates,
    FlightState,
    Count
};

template <TickResource... Fields>
inline constexpr std::uint32_t resources = (0u | ... | (1u << unsigned(Fields)));

template <typename Phase>
struct SystemGraph {
    static constexpr auto COUNT = std::size_t(Phase::Count);
    static_assert(COUNT <= 32);
    struct Node {
        Phase phase;
        std::uint32_t dependencies = 0;
        std::uint32_t reads = 0;
        std::uint32_t writes = 0;
        SystemThread thread = SystemThread::Owner;
        bool callbacks = false;
    };
    static constexpr std::uint32_t bit(Phase phase) {
        return 1u << unsigned(phase);
    }
    std::array<Phase, COUNT> order{};
    std::array<Node, COUNT> nodes{};
    std::array<std::size_t, COUNT + 1> offsets{};
    std::size_t size = 0;
    std::size_t waves = 0;

    static constexpr bool valid(Node const& node) {
        constexpr auto known = (1u << unsigned(TickResource::Count)) - 1;
        if (std::size_t(node.phase) >= COUNT || ((node.reads | node.writes) & ~known))
            return false;
        if (node.thread == SystemThread::Owner)
            return true;
        constexpr auto outputs =
            resources<TickResource::Plans, TickResource::Entries, TickResource::Classification,
                      TickResource::LocalBounds, TickResource::EnvironmentSamples,
                      TickResource::ContactCandidates>;
        return !node.callbacks && node.writes && !(node.writes & ~outputs) &&
               !(node.reads & resources<TickResource::World, TickResource::Scripts,
                                        TickResource::Network, TickResource::Storage>);
    }

    // Stable Kahn order for explicit edges. Add hazards in that order, then
    // group only adjacent independent jobs; never move work across a callback.
    consteval SystemGraph(std::initializer_list<Node> declarations)
        : SystemGraph(std::span<Node const>(declarations.begin(), declarations.size())) {}

    consteval explicit SystemGraph(std::span<Node const> declarations) {
        std::uint32_t scheduled = 0;
        std::uint32_t wave = 0;
        while (size < declarations.size()) {
            auto before = size;
            for (auto node : declarations) {
                if (!valid(node))
                    std::abort();
                if ((scheduled & bit(node.phase)) || (node.dependencies & ~scheduled))
                    continue;
                for (std::size_t i = 0; i < size; ++i) {
                    auto const& prior = nodes[std::size_t(order[i])];
                    if (node.thread == SystemThread::Owner || prior.thread == SystemThread::Owner ||
                        (prior.writes & (node.reads | node.writes)) || (prior.reads & node.writes))
                        node.dependencies |= bit(prior.phase);
                }
                if (!size || (node.dependencies & wave) ||
                    size - offsets[waves - 1] == SimulationBatches::MAX_PARTITIONS) {
                    offsets[waves++] = size;
                    wave = 0;
                }
                nodes[std::size_t(node.phase)] = node;
                order[size++] = node.phase;
                wave |= bit(node.phase);
                scheduled |= bit(node.phase);
                break;
            }
            if (size == before)
                std::abort();
        }
        offsets[waves] = size;
    }

    constexpr bool worker_wave(std::size_t wave) const {
        return wave < waves &&
               nodes[std::size_t(order[offsets[wave]])].thread == SystemThread::Worker;
    }

    // The same partition callable is accepted by SimulationBatches and the
    // optional stdexec batch sender. The graph must outlive the joined wave.
    auto partition(std::size_t wave, auto compute) const& {
        auto start = offsets[wave];
        return [this, start,
                compute =
                    std::move(compute)](std::size_t first, std::size_t end,
                                        std::size_t) mutable -> std::expected<void, StarException> {
            for (auto i = first; i < end; ++i)
                if (auto result = compute(order[start + i]); !result)
                    return result;
            return {};
        };
    }

    [[nodiscard]] std::expected<void, StarException> run(SimulationBatches batches, auto&& compute,
                                                         std::stop_token stop = {}) const {
        for (std::size_t w = 0; w < waves; ++w) {
            auto count = offsets[w + 1] - offsets[w];
            if (count == 1 || !batches.parallel(count, 1)) {
                for (auto i = offsets[w]; i < offsets[w + 1]; ++i) {
                    if (stop.stop_requested())
                        return std::unexpected(StarException("Simulation wave cancelled"));
                    if (auto result = compute(order[i]); !result)
                        return result;
                }
                continue;
            }
            // Two jobs have no later helper to suppress on failure. Both
            // are joined before error selection, with slot zero taking priority.
            if (count == 2) {
                if (auto result = dispatch_(batches, count, partition(w, std::ref(compute)), stop);
                    !result)
                    return result;
                continue;
            }
            std::atomic<std::size_t> cutoff{count};
            auto invoke = [&](std::size_t first, std::size_t end,
                              std::size_t slot) -> std::expected<void, StarException> {
                if (slot > cutoff.load(std::memory_order_relaxed))
                    return {};
                auto result = partition(w, std::ref(compute))(first, end, slot);
                if (!result) {
                    auto limit = cutoff.load(std::memory_order_relaxed);
                    while (slot < limit &&
                           !cutoff.compare_exchange_weak(limit, slot, std::memory_order_relaxed)) {}
                }
                return result;
            };
            if (auto result = dispatch_(batches, count, invoke, stop); !result)
                return result;
        }
        return {};
    }
private:
#if defined(STAR_ENABLE_STDEXEC)
    struct WaveReceiver {
        using receiver_concept = stdexec::receiver_tag;
        std::expected<void, StarException>& result;
        std::stop_token const& stop;

        auto get_env() const noexcept {
            return stdexec::prop{stdexec::get_stop_token, stop};
        }
        void set_value() && noexcept {
            result.emplace();
        }
        void set_error(StarException error) && noexcept {
            result = std::unexpected(std::move(error));
        }
        void set_stopped() && noexcept {
            result = std::unexpected(StarException("Simulation wave cancelled"));
        }
    };
#endif

    static std::expected<void, StarException> dispatch_(SimulationBatches batches,
                                                        std::size_t count, auto&& invoke,
                                                        std::stop_token const& stop) {
#if defined(STAR_ENABLE_STDEXEC)
        // This sender joins the borrowed pool before start returns. Never move
        // the continuation (especially the next owner wave) to a worker.
        std::expected<void, StarException> result;
        auto operation = stdexec::connect(as_stdexec_sender(batches, count, 1, std::ref(invoke)),
                                          WaveReceiver{result, stop});
        stdexec::start(operation);
        return result;
#else
        if (!stop.stop_possible())
            return batches.run(count, 1, invoke);
        if (stop.stop_requested())
            return std::unexpected(StarException("Simulation wave cancelled"));
        // Match the sender: only skipped partitions acknowledge cancellation,
        // and a joined error always outranks a concurrent stop.
        std::atomic<bool> skipped{false};
        auto result =
            batches.run(count, 1,
                        [&](auto first, auto end, auto slot) -> std::expected<void, StarException> {
                            if (stop.stop_requested()) {
                                skipped.store(true, std::memory_order_relaxed);
                                return {};
                            }
                            return invoke(first, end, slot);
                        });
        if (result && skipped.load(std::memory_order_relaxed))
            return std::unexpected(StarException("Simulation wave cancelled"));
        return result;
#endif
    }
};

using SimulationGraph = SystemGraph<TickPhase>;

consteval SimulationGraph world_graph(std::initializer_list<TickPhase> phases) {
    using R = TickResource;
    using P = TickPhase;
    // All top-level phases own live state. The independent work is explicitly
    // extracted below this boundary, not inferred from virtual callbacks.
    auto describe = [](P phase) {
        SimulationGraph::Node node{phase};
        node.reads = resources<R::Clock>;
        switch (phase) {
            case P::Timers:
            case P::Entities:
            case P::Scripts:
            case P::Damage:
            case P::Environment:
            case P::Blocks:
            case P::Storage:
            case P::Removal:
            case P::Replies:
            case P::Replication:
            case P::Effects:
                node.callbacks = true;
                node.reads |= resources<R::World>;
                node.writes = (1u << unsigned(R::Count)) - 1;
                break;
            case P::Finish:
                node.reads |= resources<R::Entities, R::Tiles, R::Scripts>;
                node.writes = resources<R::Clock, R::Presentation>;
                break;
            case P::Count:
                std::abort();
        }
        return node;
    };
    std::array<SimulationGraph::Node, SimulationGraph::COUNT> nodes{};
    std::size_t count = 0;
    for (auto phase : phases)
        nodes.at(count++) = describe(phase);
    return SimulationGraph(std::span(nodes).first(count));
}

struct TickTrace {
    std::uint64_t step;
    std::uint64_t publication;
    float delta;
    std::array<std::chrono::nanoseconds, SimulationGraph::COUNT> elapsed{};
    std::uint32_t executed = 0;
    std::optional<TickPhase> failed;
    bool interrupted = false;
};

// Stack lifetime also isolates nested ticks. Oversized batches spill to the
// upstream allocator and are released on every exit, including failed ticks.
class TickArena {
    alignas(EntityId) std::array<std::byte, 64 * sizeof(EntityId)> buffer_;
    // The monotonic arena retains every spill block until its destruction.
    struct Spill final : std::pmr::memory_resource {
        using Address = decltype(std::declval<std::pmr::memory_resource&>().allocate(1));
        std::pmr::memory_resource& upstream = *std::pmr::get_default_resource();
        std::size_t bytes = 0;
        Address do_allocate(std::size_t size, std::size_t alignment) override {
            bytes += size;
            return upstream.allocate(size, alignment);
        }
        void do_deallocate(Address data, std::size_t size, std::size_t alignment) override {
            upstream.deallocate(data, size, alignment);
        }
        bool do_is_equal(std::pmr::memory_resource const& other) const noexcept override {
            return this == &other;
        }
    } spill_;
    std::pmr::monotonic_buffer_resource arena_{buffer_.data(), buffer_.size(), &spill_};
public:
    std::pmr::vector<EntityHandle> removals{&arena_};
    std::size_t peak_bytes() const noexcept {
        return buffer_.size() + spill_.bytes;
    }
};

struct TickContext {
    TickTrace trace;
    TickArena scratch;
    TickContext(std::uint64_t step, std::uint64_t publication, float delta)
        : trace{step, publication, delta, {}, 0, {}, false} {}
    void interrupt() noexcept {
        trace.interrupted = true;
    }
};

class SimulationExecutor final {
public:
    using PhaseObserver = std::function<void(TickTrace const&, TickPhase)>;
    static PhaseObserver& phase_observer() noexcept {
        static thread_local PhaseObserver observer;
        return observer;
    }
    template <typename Run>
    [[nodiscard]] std::expected<void, StarException> execute(SimulationGraph const& graph,
                                                             TickContext& tick, Run&& run) {
        using Clock = std::chrono::steady_clock;
        using M = Performance::Metric;
        static_assert(unsigned(M::Finish) - unsigned(M::Timers) + 1 == SimulationGraph::COUNT);
        auto const allocations = Performance::enabled ? Performance::allocations : 0;
        auto const begin = Clock::now();
        auto start = begin;
        auto finish = [&](Clock::time_point end) {
            last_ = tick.trace;
            if (Performance::enabled) {
                auto count = Performance::allocations - allocations;
                Performance::duration(M::Tick, begin, end, last_.step);
                Performance::counter(M::Allocations, count, last_.step);
                Performance::counter(M::ScratchBytes, tick.scratch.peak_bytes(), last_.step);
            }
        };
        for (std::size_t i = 0; i < graph.size; ++i) {
            auto phase = graph.order[i];
            auto result = run(phase);
            auto end = Clock::now();
            tick.trace.elapsed[std::size_t(phase)] =
                std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
            tick.trace.executed |= SimulationGraph::bit(phase);
            if (!result)
                tick.trace.failed = phase;
            Performance::duration(M(unsigned(M::Timers) + unsigned(phase)), start, end,
                                  tick.trace.step);
            auto& observer = phase_observer();
            if (observer)
                observer(tick.trace, phase);
            if (!result || tick.trace.interrupted) {
                finish(end);
                return result;
            }
            start = observer ? Clock::now() : end;
        }
        finish(start);
        return {};
    }
    TickTrace last_tick() const noexcept {
        return last_;
    }
private:
    TickTrace last_{};
};
}  // namespace Star

export module star.simulation_graph;
export namespace Star {
using ::Star::SimulationClock;
using ::Star::TickPhase;
using ::Star::SimulationGraph;
using ::Star::SystemGraph;
using ::Star::SystemThread;
using ::Star::TickResource;
using ::Star::resources;
using ::Star::world_graph;
using ::Star::TickTrace;
using ::Star::TickContext;
using ::Star::SimulationExecutor;
}  // namespace Star
