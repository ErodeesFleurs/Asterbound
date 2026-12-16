import std;
import star.list;
import star.simulation_boundary;
import star.world_simulation;

namespace Star {
void WorldSimulation::schedule(float delay, WorldAction action) {
    timers_.push_back({delay, std::move(action)});
}

void WorldSimulation::clear() {
    timers_.clear();
}

List<WorldAction> WorldSimulation::take_due_(float dt) {
    List<WorldAction> due;
    timers_.filter([&](Timer& timer) {
        timer.remaining -= dt;
        if (timer.remaining <= 0) {
            due.push_back(std::move(timer.action));
            return false;
        }
        return true;
    });
    return due;
}
}  // namespace Star
