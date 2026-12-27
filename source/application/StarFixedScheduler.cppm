module;
import std;
import star.math_common;

export module star.fixed_scheduler;

export namespace Star {

// Simulation endpoints advance only on ticks. Display intervals use real
// elapsed time, including when several frames share the same paused pose.
class RenderTimeline {
public:
    struct Sample {
        double time;
        double delta;
    };

    void update(double step) {
        previous_ = current_;
        current_ += step;
    }

    Sample sample(float interpolation, std::chrono::steady_clock::time_point now) {
        double delta = lastFrame_ ? std::chrono::duration<double>(now - *lastFrame_).count() : 0;
        lastFrame_ = now;
        return {std::lerp(previous_, current_, static_cast<double>(interpolation)), delta};
    }

private:
    double previous_ = 0;
    double current_ = 0;
    std::optional<std::chrono::steady_clock::time_point> lastFrame_;
};

// Owner-thread deadline bookkeeping only; callers supply a monotonic time point.
// Double-second deadlines preserve the original absolute-second rounding after
// conversion from the caller's quantized microseconds. No clock reads live here.
// Deadline comparisons must observe rounded sums, not fast-math reassociations.
#pragma float_control(precise, on, push)
class FixedScheduler {
    using Duration = std::chrono::duration<double>;
    using TimePoint = std::chrono::time_point<std::chrono::steady_clock, Duration>;
public:
    static constexpr Duration MAXIMUM_DEBT{0.25};
    static constexpr Duration MAXIMUM_SLEEP{0.05};

    explicit FixedScheduler(double updateRate = 60.0, double renderRate = 0.0)
        : updatePeriod_(period_for_(updateRate).value_or(Duration(1.0 / 60.0))),
          renderPeriod_(period_for_(renderRate).value_or(Duration::zero())) {}

    // Start with no logic debt and an immediately eligible render. There is no
    // previous simulation sample until the first update, so initial alpha is 1.
    void reset(TimePoint now) {
        lastObserved_ = now;
        nextRender_ = now;
        initialized_ = true;
        reset_simulation_(now);
    }

    void set_update_rate(double rate, TimePoint now) {
        if (auto period = period_for_(rate); period && *period != updatePeriod_) {
            updatePeriod_ = *period;
            // A new step invalidates motion history, not an already reserved frame.
            if (initialized_ && now >= lastObserved_ && now - lastObserved_ <= MAXIMUM_DEBT) {
                lastObserved_ = now;
                reset_simulation_(now);
            } else {
                reset(now);
            }
        }
    }

    void set_render_rate(double rate, TimePoint now) {
        if (!is_finite(rate))
            return;
        // Exact signed zero means uncapped; a subnormal with an overflowing reciprocal does not.
        auto period = (std::bit_cast<std::uint64_t>(rate) << 1) == 0
                          ? std::optional(Duration::zero())
                          : period_for_(rate);
        if (period && *period != renderPeriod_) {
            observe_(now);
            // Changing only the cap must not invalidate a displayed input camera
            // or discard the two simulation endpoints used by the next sample.
            renderPeriod_ = *period;
            nextRender_ = now;
        }
    }

    // Reserve 0..maxFrameSkip+1 fixed updates. If the bounded batch cannot pay
    // the debt, discard whole overdue ticks while retaining the fractional phase
    // and invalidate presentation history. Never turn a stall into unbounded work.
    unsigned updates_due(TimePoint now, unsigned maxFrameSkip) {
        observe_(now);
        if (now < nextUpdate_)
            return 0;
        double due = advance_(nextUpdate_, now, updatePeriod_);
        unsigned limit =
            maxFrameSkip == std::numeric_limits<unsigned>::max() ? maxFrameSkip : maxFrameSkip + 1;
        unsigned count = static_cast<unsigned>(std::min(due, static_cast<double>(limit)));
        hasUpdated_ = true;
        if (due > count)
            ++epoch_;
        return count;
    }

    // Consume one render deadline at frame START, not after a potentially
    // blocking present. Missed render slots are skipped rather than caught up.
    bool begin_render(TimePoint now) {
        observe_(now);
        if (renderPeriod_ != Duration::zero()) {
            if (now < nextRender_)
                return false;
            advance_(nextRender_, now, renderPeriod_);
        }
        return true;
    }

    float interpolation(TimePoint now) const {
        if (!hasUpdated_)
            return 1.0f;
        return static_cast<float>(std::clamp(1.0 - (nextUpdate_ - now) / updatePeriod_, 0.0, 1.0));
    }

    // Re-read the clock after present. If present already crossed either
    // deadline this returns zero, so VSync cannot incur a second frame delay.
    // Bound idle waits so events, audio errors, and quit remain serviced even
    // when both configured rates are low.
    Duration sleep_time(TimePoint now) {
        observe_(now);
        if (renderPeriod_ == Duration::zero())
            return Duration::zero();
        return bounded_wait_(std::min(nextUpdate_, nextRender_), now);
    }

    // While a sealed frame is being presented, only simulation can become due.
    // An unlimited render rate must not turn that backpressure into a busy loop.
    Duration update_sleep_time(TimePoint now) {
        observe_(now);
        return bounded_wait_(nextUpdate_, now);
    }

    std::uint64_t epoch() const {
        return epoch_;
    }
    std::uint64_t update_epoch() const {
        return updateEpoch_;
    }
private:
    static std::optional<Duration> period_for_(double rate) {
        if (!is_finite(rate) || rate <= 0.0)
            return {};
        Duration period(1.0 / rate);
        if (!is_finite(period.count()))
            return {};
        return period;
    }

    static Duration bounded_wait_(TimePoint deadline, TimePoint now) {
        return std::clamp(deadline - now, Duration::zero(), MAXIMUM_SLEEP);
    }

    static TimePoint after_(TimePoint deadline, TimePoint now) {
        if (deadline > now)
            return deadline;
        // A sub-ULP period can round an absolute deadline back onto the sampled instant.
        return TimePoint(Duration(
            std::nextafter(now.time_since_epoch().count(), std::numeric_limits<double>::max())));
    }

    void reset_simulation_(TimePoint now) {
        nextUpdate_ = after_(now + updatePeriod_, now);
        hasUpdated_ = false;
        ++updateEpoch_;
        ++epoch_;
    }

    static double advance_(TimePoint& deadline, TimePoint now, Duration period) {
        // Compare the rounded absolute deadline. Subtracting two large time
        // points can make an exactly due second tick look a fraction early.
        auto following = deadline + period;
        if (following > now) {
            deadline = following;
            return 1.0;
        }
        double due = std::floor((now - deadline) / period) + 1.0;
        // A capped render may remain suspended long enough for the quotient to overflow.
        if (!is_finite(due)) {
            deadline = after_(now, now);
            return due;
        }
        auto next = deadline + due * period;
        if (next <= now && following > deadline) {
            // The quotient rounded down across an integer boundary. Consume
            // that slot now instead of scheduling another nearly immediate tick.
            ++due;
            next = deadline + due * period;
        }
        deadline = after_(next, now);
        return due;
    }

    void observe_(TimePoint now) {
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

    Duration updatePeriod_;
    Duration renderPeriod_;
    TimePoint lastObserved_{};
    TimePoint nextUpdate_{};
    TimePoint nextRender_{};
    std::uint64_t epoch_ = 0;
    std::uint64_t updateEpoch_ = 0;
    bool initialized_ = false;
    bool hasUpdated_ = false;
};
#pragma float_control(pop)

}  // namespace Star
