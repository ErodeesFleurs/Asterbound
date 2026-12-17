module;
import std;
import star.format;
import star.list;
import star.simulation_boundary;

namespace Star {
class WorldTemplate;
class EntityMap;
class Sky;

// The live scene is never copied to a reader. Storage and presentation can
// retain individual owners, but the authority to replace them stays here.
template <typename Tiles>
struct WorldScene final : WorldState {
    WorldScene() = default;
    WorldScene(WorldScene const&) = delete;
    WorldScene& operator=(WorldScene const&) = delete;

    std::shared_ptr<WorldTemplate> worldTemplate;
    std::shared_ptr<EntityMap> entities;
    std::shared_ptr<Tiles> tiles;
    std::shared_ptr<Sky> sky;
};

class WorldSimulation final {
public:
    WorldSimulation() = default;
    WorldSimulation(WorldSimulation const&) = delete;
    WorldSimulation& operator=(WorldSimulation const&) = delete;

    void schedule(float delay, WorldAction action);
    void clear();
    [[nodiscard]] bool has_pending_timers() const noexcept {
        return !timers_.empty();
    }
    // Observations in declaration order; callbacks themselves are not serializable.
    [[nodiscard]] std::vector<float> timer_remaining() const {
        std::vector<float> remaining;
        remaining.reserve(timers_.size());
        for (auto const& timer : timers_)
            remaining.push_back(timer.remaining);
        return remaining;
    }

    // Step and interpolation are visible to callbacks. Detach the entire
    // due batch first: reentrant scheduling is for a later tick, and changing
    // worlds can invalidate the remainder of a client's batch.
    template <std::invocable<double> Interpolate>
    [[nodiscard]] List<WorldAction> begin_tick(WorldState& state, float dt,
                                               Interpolate&& interpolate) {
        state.advance_step(dt);
        std::invoke(std::forward<Interpolate>(interpolate), state.elapsed());
        return take_due_(dt);
    }
private:
    struct Timer {
        float remaining;
        WorldAction action;
    };
    [[nodiscard]] List<WorldAction> take_due_(float dt);
    List<Timer> timers_;
};
}  // namespace Star

export module star.world_simulation;
export namespace Star {
using ::Star::WorldScene;
using ::Star::WorldSimulation;
}  // namespace Star
