module;
import std;
import star.format;
import star.game_types;
import star.world_geometry;

namespace Star {

// Immutable metadata published at a simulation boundary. The payload is
// deliberately small for this first migration step; entity and lighting data
// will join it only after their owners move behind the same boundary.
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

// Transitional state machine for the future World actor. It owns only the
// boundary state and has no dependency on Root, SDL, networking or rendering.
class WorldState final {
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

    void set_current_step(std::uint64_t currentStep) noexcept {
        currentStep_ = currentStep;
    }

    std::uint64_t advance_step() noexcept {
        return ++currentStep_;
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
                    if (!std::isfinite(payload.delta) || payload.delta < 0)
                        return std::unexpected(
                            StarException("Simulation tick delta must be finite and nonnegative"));
                    if (paused_)
                        return SimulationEvent{
                            command.sequence,
                            SimulationTickSkipped{currentStep_},
                        };
                    ++currentStep_;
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
    bool paused_ = false;
};

}  // namespace Star

export module star.simulation_boundary;

export namespace Star {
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
