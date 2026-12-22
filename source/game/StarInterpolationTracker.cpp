import std;
import star.assets;
import star.format;
import star.interpolation_tracker;
import star.json;
import star.math_common;
import star.root;
import star.string;

namespace Star {
namespace {
constexpr double VANILLA_STEPS_PER_SECOND = 60;
constexpr double MAX_FLOAT_SECONDS = std::numeric_limits<float>::max();
}  // namespace

std::expected<InterpolationTracker, StarException>
InterpolationTracker::create(Root& root, Json const& config) {
    if (!config.is_type(Json::Type::String))
        return from_config(config);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto path = config.string_ptr();
    if (!path)
        return std::unexpected(std::move(path.error()));
    auto loaded = (*assets)->json(**path);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return from_config(*loaded);
}

std::expected<InterpolationTracker, StarException>
InterpolationTracker::from_config(Json const& config) {
    InterpolationTracker tracker;
    if (config.is_null())
        return tracker;

    auto enabled = config.get<bool>("interpolationEnabled", false);
    if (!enabled)
        return std::unexpected(std::move(enabled.error()));
    tracker.interpolationEnabled_ = *enabled;

    auto interval = config.get<double>("entityUpdateDelta", 3);
    if (!interval)
        return std::unexpected(std::move(interval.error()));
    if (!is_finite(*interval) || *interval < 0 ||
        *interval > MAX_FLOAT_SECONDS * VANILLA_STEPS_PER_SECOND)
        return std::unexpected(JsonException(
            "entityUpdateDelta must be a finite nonnegative float interval in seconds"));
    tracker.entityUpdateDelta_ = static_cast<float>(*interval / VANILLA_STEPS_PER_SECOND);
    if (*interval != 0 && tracker.entityUpdateDelta_ == 0)
        return std::unexpected(
            JsonException("entityUpdateDelta underflows to a zero-second interval"));

    auto lead = config.get<double>("stepLead", 0);
    if (!lead)
        return std::unexpected(std::move(lead.error()));
    if (!is_finite(*lead))
        return std::unexpected(JsonException("stepLead must be finite"));
    tracker.timeLead_ = *lead / VANILLA_STEPS_PER_SECOND;

    auto hint = config.get<double>("extrapolationHint", 0);
    if (!hint)
        return std::unexpected(std::move(hint.error()));
    // Like Json::to_uint, truncate fractional values towards zero. Check the
    // destination range before converting (including floats outside uint64_t).
    if (!is_finite(*hint) || *hint <= -1 ||
        *hint >= std::ldexp(1.0, std::numeric_limits<unsigned>::digits))
        return std::unexpected(JsonException("extrapolationHint must fit in an unsigned integer"));
    if (*enabled)
        tracker.extrapolationHint_ = static_cast<unsigned>(*hint);

    auto factor = config.get<double>("stepTrackFactor", 1);
    if (!factor)
        return std::unexpected(std::move(factor.error()));
    if (!is_finite(*factor))
        return std::unexpected(JsonException("stepTrackFactor must be finite"));
    tracker.timeTrackFactor_ = *factor;

    auto distance = config.get<double>("stepMaxDistance", 0);
    if (!distance)
        return std::unexpected(std::move(distance.error()));
    if (!is_finite(*distance) || *distance < 0)
        return std::unexpected(JsonException("stepMaxDistance must be finite and nonnegative"));
    tracker.timeMaxDistance_ = *distance / VANILLA_STEPS_PER_SECOND;
    return tracker;
}

// Preserve the sequence of binary64 clock additions before correcting the
// prediction. Extreme finite heartbeats can overflow the difference itself.
#pragma float_control(precise, on, push)
void InterpolationTracker::update(double localTime) {
    if (!interpolationEnabled_)
        return;
    auto const dt = localTime - localTime_;
    localTime_ = localTime;
    if (!predictedTime_ || dt < 0) {
        predictedTime_ = remoteTime_;
        return;
    }
    // A prediction is only established from an actual heartbeat.
    auto& remote = *remoteTime_;
    auto& predicted = *predictedTime_;
    remote += dt;
    predicted += dt;
    predicted += (remote - predicted) * timeTrackFactor_;
    auto const lower = remote - timeMaxDistance_;
    auto const upper = remote + timeMaxDistance_;
    if (predicted < lower)
        predicted = lower;
    if (predicted > upper)
        predicted = upper;
    // The correction can be NaN (e.g. an overflowing difference times zero),
    // or an overflowing bound can leave an infinite correction unclipped.
    constexpr auto LIMIT = std::numeric_limits<double>::max();
    if (!(predicted >= -LIMIT && predicted <= LIMIT)) [[unlikely]]
        predicted = remote;
}

float InterpolationTracker::interpolation_lead_time() const {
    if (!predictedTime_)
        return 0;
    auto const lead = *remoteTime_ - *predictedTime_ + timeLead_;
    return static_cast<float>(std::clamp(lead, -MAX_FLOAT_SECONDS, MAX_FLOAT_SECONDS));
}
#pragma float_control(pop)

}  // namespace Star
