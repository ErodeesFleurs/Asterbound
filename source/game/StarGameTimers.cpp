import star.format;
import std;
import star.data_stream;
import star.json;
import star.json_schema;
import star.data_stream_extra;

import star.game_timers;

import star.math_common;
namespace Star {

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            GameTimer& timer) {
    GameTimer decoded;
    auto read = ds >> decoded.duration >> decoded.remaining;
    if (read)
        timer = decoded;
    return read;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, GameTimer const& timer) {
    return ds << timer.duration << timer.remaining;
}

std::expected<SlidingWindow, StarException>
SlidingWindow::create(float const& windowSize, std::size_t resolution, float const& initialValue) {
    if (!resolution || resolution > std::vector<float>().max_size())
        return std::unexpected(
            StarException("Invalid immersionResolution: expected a positive sample count"));
    if (!is_finite(windowSize) || windowSize <= 0)
        return std::unexpected(
            StarException("Invalid immersionWindow: expected a positive finite duration"));
    float period = windowSize / static_cast<float>(resolution);
    if (period == 0)
        return std::unexpected(StarException(
            "Invalid immersionWindow / immersionResolution: sample period underflows"));
    if (!is_finite(initialValue))
        return std::unexpected(StarException("Invalid initial immersion: expected a finite value"));
    return SlidingWindow(period, resolution, initialValue);
}

SlidingWindow::SlidingWindow(float period, std::size_t resolution, float initialValue)
    : sampleTimer_(period),
      average_(initialValue),
      window_(resolution, initialValue) {}

void SlidingWindow::record_sample_(float value) {
#ifdef __clang__
#pragma clang fp reassociate(off)
#endif
    if (++index_ == window_.size())
        index_ = 0;
    window_[index_] = value;

    // The physical slot order matters at the crop's immersion threshold.
    float total = 0;
    for (float entry : window_)
        total += entry;
    average_ = total / static_cast<float>(window_.size());
}

auto EpochTimer::save_fields_() {
    using namespace json_fields;
    // The key is mandatory even when the timer has no previous epoch.
    return json_schema(required("lastEpochTime", &EpochTimer::lastEpochTime_,
                                converted(json_decode<std::optional<double>>,
                                          [](std::optional<double> last) {
                                              return last ? Json(*last) : Json();
                                          })),
                       required("elapsedTime", &EpochTimer::elapsedTime_));
}

std::expected<EpochTimer, StarException> EpochTimer::from_json(Json const& json) {
    EpochTimer timer;
    if (auto read = save_fields_().read_into(json, timer); !read)
        return std::unexpected(std::move(read.error()));
    return timer;
}

Json EpochTimer::to_json() const {
    return save_fields_().encode_infallible(*this);
}

void EpochTimer::update(double epochTime) noexcept {
    if (lastEpochTime_) {
        double delta = epochTime - *lastEpochTime_;
        if (delta > 0.0)
            elapsedTime_ += delta;
    }
    lastEpochTime_ = epochTime;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            EpochTimer& timer) {
    EpochTimer decoded;
    auto read = ds >> decoded.lastEpochTime_ >> decoded.elapsedTime_;
    if (read)
        timer = decoded;
    return read;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, EpochTimer const& timer) {
    return ds << timer.lastEpochTime_ << timer.elapsedTime_;
}

}  // namespace Star
