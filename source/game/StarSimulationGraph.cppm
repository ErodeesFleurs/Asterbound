module;
import std;
import star.format;
import star.game_types;
import star.simulation_boundary;
import star.performance;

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

struct SimulationGraph {
    static constexpr auto COUNT = std::size_t(TickPhase::Count);
    struct Node {
        TickPhase phase;
        std::uint32_t dependencies;
    };
    static constexpr std::uint32_t bit(TickPhase phase) {
        return 1u << unsigned(phase);
    }
    std::array<TickPhase, COUNT> order{};
    std::size_t size = 0;

    // Stable Kahn order: declaration order breaks ties. Invalid graphs fail
    // during constant evaluation, never at world startup.
    consteval SimulationGraph(std::initializer_list<Node> nodes) {
        std::uint32_t scheduled = 0;
        while (size < nodes.size()) {
            auto before = size;
            for (auto const& node : nodes) {
                if (node.phase == TickPhase::Count)
                    std::abort();
                if ((scheduled & bit(node.phase)) || (node.dependencies & ~scheduled))
                    continue;
                order[size++] = node.phase;
                scheduled |= bit(node.phase);
                break;
            }
            if (size == before)
                std::abort();  // Duplicate phase, missing predecessor or cycle.
        }
    }
};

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
    static inline thread_local std::function<void(TickTrace const&, TickPhase)> phaseObserver;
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
            if (phaseObserver)
                phaseObserver(tick.trace, phase);
            if (!result || tick.trace.interrupted) {
                finish(end);
                return result;
            }
            start = phaseObserver ? Clock::now() : end;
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
using ::Star::TickTrace;
using ::Star::TickContext;
using ::Star::SimulationExecutor;
}  // namespace Star
