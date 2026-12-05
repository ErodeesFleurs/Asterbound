module;
import std;

import star.format;

namespace Star {

class Json;
class Root;

class InterpolationTracker {
public:
    [[nodiscard]] static std::expected<InterpolationTracker, StarException>
    from_config(Json const& config);
    [[nodiscard]] static std::expected<InterpolationTracker, StarException>
    create(Root& root, Json const& config);

    [[nodiscard]] bool interpolation_enabled() const {
        return interpolationEnabled_;
    }
    [[nodiscard]] unsigned extrapolation_hint() const {
        return extrapolationHint_;
    }
    // Seconds between entity updates, even when interpolation is disabled.
    [[nodiscard]] float entity_update_delta() const {
        return entityUpdateDelta_;
    }

    // The packet decoder has already validated the remote timestamp. Local time
    // is the world's own simulation clock; it may stay still or roll back.
    void receive_time_update(double remoteTime) {
        if (interpolationEnabled_)
            remoteTime_ = remoteTime;
    }
    void update(double localTime);

    // Evaluated against the latest heartbeat, even before the next update().
    [[nodiscard]] float interpolation_lead_time() const;
private:
    bool interpolationEnabled_ = false;
    unsigned extrapolationHint_ = 0;
    float entityUpdateDelta_ = 0.05f;
    double timeLead_ = 0;
    double timeTrackFactor_ = 1;
    double timeMaxDistance_ = 0;

    double localTime_ = 0;
    std::optional<double> remoteTime_;
    std::optional<double> predictedTime_;
};

}  // namespace Star

export module star.interpolation_tracker;

export namespace Star {
using ::Star::InterpolationTracker;
}
