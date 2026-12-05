module;
import std;
export module star.tick_rate_monitor;

export namespace Star {

// Positive, finite binary64 even under the production fast-math flags.
[[nodiscard]] inline bool valid_tick_interval(double value) noexcept {
    volatile std::uint64_t representation = std::bit_cast<std::uint64_t>(value);
    auto bits = representation;
    return bits != 0 && bits < 0x7ff0000000000000ULL;
}
class TickRateMonitor {
    friend class TickRateApproacher;
    using Seconds = std::chrono::duration<double>;
    using TimePoint = std::chrono::time_point<std::chrono::steady_clock, Seconds>;
    static TimePoint now_() noexcept {
        return std::chrono::time_point_cast<Seconds>(std::chrono::steady_clock::now());
    }
    double windowSeconds_;
    TimePoint lastTick_;
    double ticks_ = 0;

    double remaining_(TimePoint time) const noexcept {
        if (time == lastTick_)
            return ticks_;
        if (time < lastTick_)
            return 0;
        return std::max(0.0, ticks_ - (time - lastTick_).count() * (ticks_ / windowSeconds_));
    }
public:
    explicit TickRateMonitor(double window) noexcept : windowSeconds_(window), lastTick_(now_()) {}
    [[nodiscard]] double window() const noexcept {
        return windowSeconds_;
    }
    void reset() noexcept {
        ticks_ = 0;
        lastTick_ = now_();
    }
    double tick(unsigned count = 1, TimePoint time = now_()) noexcept {
        ticks_ = remaining_(time) + count;
        lastTick_ = time;
        return ticks_ / windowSeconds_;
    }
    [[nodiscard]] double rate(TimePoint time = now_()) const noexcept {
        return remaining_(time) / windowSeconds_;
    }
};

class TickRateApproacher {
    TickRateMonitor monitor_;
    double targetHz_;
public:
    TickRateApproacher(double targetRate, double window) noexcept
        : monitor_(window),
          targetHz_(targetRate) {}
    [[nodiscard]] double window() const noexcept {
        return monitor_.window();
    }
    void set_window(double seconds) noexcept {
        if (seconds == window())
            return;
        monitor_.windowSeconds_ = seconds;
        reset();
    }
    [[nodiscard]] double target_rate() const noexcept {
        return targetHz_;
    }
    void set_target_rate(double rate) noexcept {
        targetHz_ = rate;
    }
    void reset() noexcept {
        monitor_.lastTick_ = TickRateMonitor::now_();
        monitor_.ticks_ = targetHz_ * window();
    }
    double tick(unsigned count = 1) noexcept {
        return monitor_.tick(count);
    }
    [[nodiscard]] double rate() const noexcept {
        return monitor_.rate();
    }
    [[nodiscard]] double spare_time(double sampledRate) const noexcept {
        return (sampledRate - targetHz_) * window() / targetHz_;
    }
    [[nodiscard]] double spare_time() const noexcept {
        return spare_time(rate());
    }
};
}  // namespace Star
