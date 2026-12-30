module;
import std;
import star.format;
import star.game_types;
import star.simulation_boundary;
import star.simulation_batches;
import star.performance;
import star.flat_hash_set;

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
    ActorView,
    DamageView,
    Visibility,
    Departures,
    DisplaySpeeds,
    DisplayIntervals,
    MotionInputs,
    MotionResults,
    StatInputs,
    StatResults,
    CombatInputs,
    CombatResults,
    PerceptionInputs,
    PerceptionResults,
    Count
};

static_assert(unsigned(TickResource::Count) <= 32);
inline constexpr std::uint32_t ALL_TICK_RESOURCES =
    std::numeric_limits<std::uint32_t>::max() >> (32 - unsigned(TickResource::Count));

template <TickResource... fields>
inline constexpr std::uint32_t RESOURCES = (0u | ... | (1u << unsigned(fields)));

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
        if (std::size_t(node.phase) >= COUNT || ((node.reads | node.writes) & ~ALL_TICK_RESOURCES))
            return false;
        if (node.thread == SystemThread::Owner)
            return true;
        constexpr auto OUTPUTS =
            RESOURCES<TickResource::Plans, TickResource::Entries, TickResource::Classification,
                      TickResource::LocalBounds, TickResource::EnvironmentSamples,
                      TickResource::ContactCandidates, TickResource::ActorView,
                      TickResource::DamageView, TickResource::Visibility, TickResource::Departures,
                      TickResource::DisplaySpeeds, TickResource::DisplayIntervals,
                      TickResource::MotionResults, TickResource::StatResults,
                      TickResource::CombatResults, TickResource::PerceptionResults>;
        return !node.callbacks && node.writes && !(node.writes & ~OUTPUTS) &&
               !(node.reads & RESOURCES<TickResource::World, TickResource::Scripts,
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

    // Omitted worker outputs are already current or not required this turn.
    // Compact within each wave, never across a hazard or an owner barrier. A
    // lone remaining system can use the full batch budget for its own ranges.
    [[nodiscard]] std::expected<void, StarException> run(SimulationBatches batches, auto&& compute,
                                                         std::stop_token stop = {},
                                                         std::uint32_t activeWorkers = ~0u) const {
        for (std::size_t w = 0; w < waves; ++w) {
            std::array<Phase, SimulationBatches::MAX_PARTITIONS> selected;
            auto jobs = std::span(order).subspan(offsets[w], offsets[w + 1] - offsets[w]);
            if (activeWorkers != ~0u && worker_wave(w)) {
                std::size_t n = 0;
                for (auto job : jobs)
                    if (activeWorkers & bit(job))
                        selected[n++] = job;
                jobs = std::span(selected).first(n);
            }
            auto count = jobs.size();
            if (count <= 1 || !batches.parallel(count, 1)) {
                for (auto job : jobs) {
                    if (stop.stop_requested())
                        return std::unexpected(StarException("Simulation wave cancelled"));
                    if (auto result = compute(job); !result)
                        return result;
                }
                continue;
            }
            // A wave fits in MAX_PARTITIONS; grain one assigns exactly one job per slot.
            auto dispatch = [&](std::size_t slot, std::size_t, std::size_t) {
                return compute(jobs[slot]);
            };
            // Two jobs have no later helper to suppress on failure. Both
            // are joined before error selection, with slot zero taking priority.
            if (count == 2) {
                if (auto result = batches.run(count, 1, dispatch, stop); !result)
                    return result;
                continue;
            }
            std::atomic<std::size_t> cutoff{count};
            auto invoke = [&](std::size_t first, std::size_t end,
                              std::size_t slot) -> std::expected<void, StarException> {
                if (slot > cutoff.load(std::memory_order_relaxed))
                    return {};
                auto result = dispatch(first, end, slot);
                if (!result) {
                    auto limit = cutoff.load(std::memory_order_relaxed);
                    while (slot < limit &&
                           !cutoff.compare_exchange_weak(limit, slot, std::memory_order_relaxed)) {}
                }
                return result;
            };
            if (auto result = batches.run(count, 1, invoke, stop); !result)
                return result;
        }
        return {};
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
        node.reads = RESOURCES<R::Clock>;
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
                node.reads |= RESOURCES<R::World>;
                node.writes = ALL_TICK_RESOURCES;
                break;
            case P::Finish:
                node.reads |= RESOURCES<R::Entities, R::Tiles, R::Scripts>;
                node.writes = RESOURCES<R::Clock, R::Presentation>;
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

// Read-only membership view over a completed tick queue. Leave the original
// sequence intact for ordered playback. Short queues need no extra storage.
class TickEntitySet {
    struct Hash {
        std::size_t operator()(EntityHandle h) const noexcept {
            return std::hash<std::uint64_t>{}(h.generation);
        }
    };
    using Index = FlatHashSet<EntityHandle, Hash, std::equal_to<EntityHandle>,
                              std::pmr::polymorphic_allocator<EntityHandle>>;
    std::span<EntityHandle const> small_;
    std::optional<Index> index_;
public:
    explicit TickEntitySet(std::pmr::vector<EntityHandle> const& queue) {
        if (queue.size() <= 8)
            small_ = queue;
        else
            index_.emplace(queue.begin(), queue.end(), 0, Hash{}, std::equal_to<EntityHandle>{},
                           queue.get_allocator());
    }
    TickEntitySet(std::pmr::vector<EntityHandle>&&) = delete;
    bool contains(EntityHandle handle) const {
        return index_ ? index_->contains(handle) : std::ranges::contains(small_, handle);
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
        using M = performance::Metric;
        static_assert(unsigned(M::Finish) - unsigned(M::Timers) + 1 == SimulationGraph::COUNT);
        auto const allocations = performance::ENABLED ? performance::gAllocations : 0;
        performance::EntityWork outer;
        if (performance::ENABLED)
            outer = std::exchange(performance::gEntityWork, {});
        auto const begin = Clock::now();
        auto start = begin;
        auto finish = [&](Clock::time_point end) {
            last_ = tick.trace;
            if (performance::ENABLED) {
                auto count = performance::gAllocations - allocations;
                performance::duration(M::Tick, begin, end, last_.step);
                auto publishCount = [&](M metric, std::uint64_t value) {
                    constexpr auto MAX_COUNT = std::numeric_limits<std::int64_t>::max();
                    performance::counter(metric,
                                         value > MAX_COUNT ? MAX_COUNT
                                                           : static_cast<std::int64_t>(value),
                                         last_.step);
                };
                publishCount(M::Allocations, count);
                publishCount(M::ScratchBytes, tick.scratch.peak_bytes());
                std::exchange(performance::gEntityWork, outer).publish(last_.step);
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
            performance::duration(M(unsigned(M::Timers) + unsigned(phase)), start, end,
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
using ::Star::RESOURCES;
using ::Star::ALL_TICK_RESOURCES;
using ::Star::world_graph;
using ::Star::TickTrace;
using ::Star::TickEntitySet;
using ::Star::TickContext;
using ::Star::SimulationExecutor;
}  // namespace Star
