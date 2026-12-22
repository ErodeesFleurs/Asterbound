module;
import std;
import star.math_common;

namespace Star {

// Check the authored value before narrowing. Non-positive cycles are valid;
// the consumer decides whether to hold a frame or advance a transition.
[[nodiscard]] inline std::optional<float> checked_animation_cycle(double const& cycle) {
    if (!is_finite(cycle) || std::abs(cycle) > std::numeric_limits<float>::max())
        return std::nullopt;
    return static_cast<float>(cycle);
}

// Keep each sampler's float arithmetic, but compare against the exact last
// frame before converting: even a valid frame count can round up to 2^31.
[[nodiscard]] inline unsigned animation_frame_index(double progress, unsigned frameCount) {
    if (!(progress > 0.0))
        return 0;
    unsigned last = frameCount - 1;
    return progress >= last ? last : static_cast<unsigned>(progress);
}

}  // namespace Star

export module star.animation_timing;

export namespace Star {
using ::Star::checked_animation_cycle;
using ::Star::animation_frame_index;
}  // namespace Star
