module;
import std;
import star.format;
import star.game_types;
import star.world_geometry;

namespace Star {

class World;

// Process-local registration identity, never serialized. The same EntityId can
// be live in multiple worlds or reused during a single tick.
struct EntityHandle {
    EntityId id = NULL_ENTITY_ID;
    std::uint32_t slot = 0;
    std::uint64_t generation = 0;

    bool operator==(EntityHandle const&) const = default;
};
using WorldAction = std::function<std::expected<void, StarException>(World&)>;

// This value never borrows mutable scene data.
struct WorldSnapshot {
    ConnectionId connection;
    WorldGeometry geometry;
    std::uint64_t currentStep;

    bool operator==(WorldSnapshot const&) const = default;
};

struct AdvanceSimulation {
    float delta;
};

struct SetSimulationPaused {
    bool paused;
};

using SimulationCommandPayload = std::variant<AdvanceSimulation, SetSimulationPaused>;

struct SimulationCommand {
    std::uint64_t sequence;
    SimulationCommandPayload payload;
};

struct SimulationTickAdvanced {
    std::uint64_t step;
    float delta;
};

struct SimulationTickSkipped {
    std::uint64_t step;
};

struct SimulationPauseChanged {
    bool paused;
};

using SimulationEventPayload =
    std::variant<SimulationTickAdvanced, SimulationTickSkipped, SimulationPauseChanged>;

struct SimulationEvent {
    std::uint64_t sequence;
    SimulationEventPayload payload;
};

// The command boundary and both live scene types use the same clock.
class WorldState {
public:
    WorldState(ConnectionId connection = SERVER_CONNECTION_ID, WorldGeometry geometry = {},
               std::uint64_t currentStep = 0)
        : connection_(connection),
          geometry_(std::move(geometry)),
          currentStep_(currentStep) {}

    void set_connection(ConnectionId connection) noexcept {
        connection_ = connection;
    }

    void set_geometry(WorldGeometry geometry) noexcept {
        geometry_ = std::move(geometry);
    }

    void reset_clock(std::uint64_t step = 0, double elapsed = 0) noexcept {
        currentStep_ = step;
        elapsed_ = elapsed;
    }

    std::uint64_t advance_step(float delta) noexcept {
        elapsed_ += delta;
        return ++currentStep_;
    }

    double elapsed() const noexcept {
        return elapsed_;
    }

    ConnectionId connection() const noexcept {
        return connection_;
    }

    WorldGeometry const& geometry() const& noexcept {
        return geometry_;
    }

    std::uint64_t current_step() const noexcept {
        return currentStep_;
    }

    bool paused() const noexcept {
        return paused_;
    }

    WorldSnapshot snapshot() const {
        return {connection_, geometry_, currentStep_};
    }

    [[nodiscard]] std::expected<SimulationEvent, StarException>
    apply(SimulationCommand const& command) {
        return std::visit(
            [this, &command](auto const& payload) -> std::expected<SimulationEvent, StarException> {
                using Payload = std::remove_cvref_t<decltype(payload)>;
                if constexpr (std::same_as<Payload, AdvanceSimulation>) {
                    // Keep the command boundary integer-only even with ThinLTO and
                    // -fno-honor-{nans,infinities}. Both signed zeros are valid.
                    static_assert(std::numeric_limits<float>::is_iec559);
                    volatile auto representation = std::bit_cast<std::uint32_t>(payload.delta);
                    auto const bits = representation;
                    if (bits >= 0x7f800000u && bits != 0x80000000u)
                        return std::unexpected(
                            StarException("Simulation tick delta must be finite and nonnegative"));
                    if (paused_)
                        return SimulationEvent{
                            command.sequence,
                            SimulationTickSkipped{currentStep_},
                        };
                    advance_step(payload.delta);
                    return SimulationEvent{
                        command.sequence,
                        SimulationTickAdvanced{currentStep_, payload.delta},
                    };
                } else {
                    paused_ = payload.paused;
                    return SimulationEvent{
                        command.sequence,
                        SimulationPauseChanged{paused_},
                    };
                }
            },
            command.payload);
    }
private:
    ConnectionId connection_;
    WorldGeometry geometry_;
    std::uint64_t currentStep_;
    double elapsed_ = 0;
    bool paused_ = false;
};

}  // namespace Star

export module star.simulation_boundary;

export namespace Star {
using ::Star::EntityHandle;
using ::Star::WorldAction;
using ::Star::WorldSnapshot;
using ::Star::AdvanceSimulation;
using ::Star::SetSimulationPaused;
using ::Star::SimulationCommandPayload;
using ::Star::SimulationCommand;
using ::Star::SimulationTickAdvanced;
using ::Star::SimulationTickSkipped;
using ::Star::SimulationPauseChanged;
using ::Star::SimulationEventPayload;
using ::Star::SimulationEvent;
using ::Star::WorldState;
}  // namespace Star
