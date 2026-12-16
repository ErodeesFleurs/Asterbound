module;
import std;
import star.format;
import star.game_types;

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
    std::pmr::monotonic_buffer_resource arena_{buffer_.data(), buffer_.size()};
public:
    std::pmr::vector<EntityId> removals{&arena_};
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
    template <typename Run>
    [[nodiscard]] std::expected<void, StarException> execute(SimulationGraph const& graph,
                                                             TickContext& tick, Run&& run) {
        using Clock = std::chrono::steady_clock;
        auto start = Clock::now();
        for (std::size_t i = 0; i < graph.size; ++i) {
            auto phase = graph.order[i];
            auto result = run(phase);
            auto end = Clock::now();
            tick.trace.elapsed[std::size_t(phase)] =
                std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
            tick.trace.executed |= SimulationGraph::bit(phase);
            if (!result) {
                tick.trace.failed = phase;
                last_ = tick.trace;
                return result;
            }
            if (tick.trace.interrupted)
                break;
            start = end;
        }
        last_ = tick.trace;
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
