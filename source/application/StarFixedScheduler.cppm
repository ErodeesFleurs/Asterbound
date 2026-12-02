module;
import std;
import star.math_common;

export module star.fixed_scheduler;

export namespace Star {

// Owner-thread deadline bookkeeping only; callers supply a monotonic time point.
// Double-second deadlines preserve the original absolute-second rounding after
// conversion from the caller's quantized microseconds. No clock reads live here.
class FixedScheduler {
public:
    static constexpr std::chrono::duration<double> MAXIMUM_DEBT{0.25};
    static constexpr std::chrono::duration<double> MAXIMUM_SLEEP{0.05};

    explicit FixedScheduler(double updateRate = 60.0, double renderRate = 0.0)
        : updatePeriod_(1.0 / updateRate),
          renderPeriod_(renderRate > 0.0 ? 1.0 / renderRate : 0.0) {}

    // Start with no logic debt and an immediately eligible render. There is no
    // previous simulation sample until the first update, so initial alpha is 1.
    void
    reset(std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now) {
        lastObserved_ = now;
        nextUpdate_ = now + updatePeriod_;
        nextRender_ = now;
        ++updateEpoch_;
        hasUpdated_ = false;
        initialized_ = true;
        ++epoch_;
    }

    void set_update_rate(
        double rate,
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now) {
        if (!is_finite(rate) || rate <= 0.0)
            return;
        std::chrono::duration<double> period(1.0 / rate);
        if (period != updatePeriod_) {
            updatePeriod_ = period;
            reset(now);
        }
    }

    void set_render_rate(
        double rate,
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now) {
        if (!is_finite(rate) || rate < 0.0)
            return;
        std::chrono::duration<double> period(rate > 0.0 ? 1.0 / rate : 0.0);
        if (period != renderPeriod_) {
            observe_(now);
            renderPeriod_ = period;
            nextRender_ = now;
            ++epoch_;
        }
    }

    // Reserve 0..maxFrameSkip+1 fixed updates. If the bounded batch cannot pay
    // the debt, discard whole overdue ticks while retaining the fractional phase
    // and invalidate presentation history. Never turn a stall into unbounded work.
    unsigned updates_due(
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now,
        unsigned maxFrameSkip) {
        observe_(now);
        if (now < nextUpdate_)
            return 0;
        double due = std::floor((now - nextUpdate_) / updatePeriod_) + 1.0;
        unsigned limit =
            maxFrameSkip == std::numeric_limits<unsigned>::max() ? maxFrameSkip : maxFrameSkip + 1;
        unsigned count = static_cast<unsigned>(std::min(due, static_cast<double>(limit)));
        nextUpdate_ += due * updatePeriod_;
        hasUpdated_ = true;
        if (due > count)
            ++epoch_;
        return count;
    }

    // Consume one render deadline at frame START, not after a potentially
    // blocking present. Missed render slots are skipped rather than caught up.
    bool begin_render(
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now) {
        observe_(now);
        if (renderPeriod_ > std::chrono::duration<double>::zero() && now < nextRender_)
            return false;
        if (renderPeriod_ > std::chrono::duration<double>::zero())
            nextRender_ += (std::floor((now - nextRender_) / renderPeriod_) + 1.0) * renderPeriod_;
        return true;
    }

    float interpolation(
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now)
        const {
        if (!hasUpdated_)
            return 1.0f;
        return static_cast<float>(std::clamp(1.0 - (nextUpdate_ - now) / updatePeriod_, 0.0, 1.0));
    }

    // Re-read the clock after present. If present already crossed either
    // deadline this returns zero, so VSync cannot incur a second frame delay.
    // Bound idle waits so events, audio errors, and quit remain serviced even
    // when both configured rates are low.
    std::chrono::duration<double> sleep_time(
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now) {
        observe_(now);
        auto next = renderPeriod_ > std::chrono::duration<double>::zero()
                        ? std::min(nextUpdate_, nextRender_)
                        : now;
        return std::clamp(next - now, std::chrono::duration<double>::zero(), MAXIMUM_SLEEP);
    }

    // While a sealed frame is being presented, only simulation can become due.
    // An unlimited render rate must not turn that backpressure into a busy loop.
    std::chrono::duration<double> update_sleep_time(
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now) {
        observe_(now);
        return std::clamp(nextUpdate_ - now, std::chrono::duration<double>::zero(), MAXIMUM_SLEEP);
    }

    std::uint64_t epoch() const {
        return epoch_;
    }
    std::uint64_t update_epoch() const {
        return updateEpoch_;
    }
private:
    void observe_(
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> now) {
        if (!initialized_) {
            reset(now);
        } else if (now < lastObserved_ || now - lastObserved_ > MAXIMUM_DEBT ||
                   now - nextUpdate_ > MAXIMUM_DEBT) {
            reset(now);
            // Retain one due tick: a sequence of slow presents must not repeatedly
            // postpone the next update and starve simulation/input-driven menus.
            nextUpdate_ = now;
        }
        lastObserved_ = now;
    }

    std::chrono::duration<double> updatePeriod_;
    std::chrono::duration<double> renderPeriod_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>
        lastObserved_{};
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> nextUpdate_{};
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> nextRender_{};
    std::uint64_t epoch_ = 0;
    std::uint64_t updateEpoch_ = 0;
    bool initialized_ = false;
    bool hasUpdated_ = false;
};

}  // namespace Star
