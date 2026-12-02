module;

import std;
import star.format;
import star.math_common;
import star.random;

namespace Star {

namespace periodic_function_detail {
template <typename T>
void implicit_result(T);

template <typename Operator, typename Float>
concept weight_operator =
    requires(Operator& op, Float const& time, std::invoke_result_t<Operator&, Float>& weights) {
        op(Float(time));
        implicit_result<Float>(time * weights[0] + time * weights[1]);
    };
}  // namespace periodic_function_detail

// Repeating, periodic function with optional period and magnitude variance.
// Each cycle of the function will randomize the min and max values of the
// function by the magnitude variance, and the period by the period variance.
// Can approximate a randomized sin wave, triangle wave, square wave, etc based
// on the weight operator provided to the value method.
template <finite_classifiable Float>
class PeriodicFunction {
public:
    explicit PeriodicFunction(RandomService& random)
        : PeriodicFunction(random, HalfCycle{Float{0.5}, 0}, 0, 1, 0) {}

    // Keep unchecked floating-point inputs behind references: the optimized
    // by-value ABI may assume they are finite before validation runs.
    [[nodiscard]] static std::expected<PeriodicFunction, StarException>
    create(RandomService& random, Float const& period, Float const& min = 0, Float const& max = 1,
           Float const& periodVariance = 0, Float const& magnitudeVariance = 0);

    void update(Float delta) {
        timer_ -= delta;

        // Advance only once, even when delta spans multiple cycles.
        if (timer_ <= 0) {
            source_ = target_;
            target_ = sample_(targetMode_ ? max_ : min_, magnitudeVariance_);
            targetMode_ = !targetMode_;
            // Stock flickering lights may have variance larger than the period.
            timerMax_ = std::max(Float{0}, sample_(halfCycle_.period, halfCycle_.variance));
            timer_ = std::max(Float{0}, timer_ + timerMax_);
        }
    }

    template <typename WeightOperator>
    requires periodic_function_detail::weight_operator<WeightOperator, Float>
    Float value(WeightOperator&& weightOperator) const {
        // Time counts down from the full sampled duration to zero.
        // A sampled zero-duration half-cycle is already at its target.
        auto&& weights = weightOperator(timerMax_ == 0 ? Float{0} : timer_ / timerMax_);
        return target_ * weights[0] + source_ * weights[1];
    }
private:
    struct HalfCycle {
        Float period;
        Float variance;
    };

    PeriodicFunction(RandomService& random, HalfCycle halfCycle, Float min, Float max,
                     Float magnitudeVariance)
        : random_(random),
          halfCycle_(halfCycle),
          min_(min),
          max_(max),
          magnitudeVariance_(magnitudeVariance),
          timerMax_(halfCycle.period),
          source_(sample_(max, magnitudeVariance)),
          target_(sample_(min, magnitudeVariance)) {}

    Float sample_(Float center, Float variance) {
#ifdef __clang__
#pragma clang fp reassociate(off)
#endif
        return center + (random_.get().uniform_float() * 2 - 1) * variance;
    }

    std::reference_wrapper<RandomService> random_;
    HalfCycle halfCycle_;
    Float min_;
    Float max_;
    Float magnitudeVariance_;
    Float timerMax_;
    Float timer_ = 0;
    Float source_;
    Float target_;
    bool targetMode_ = true;
};

// Check the rounded half-period and the largest reachable sample before drawing.
#pragma float_control(precise, on, push)
template <finite_classifiable Float>
std::expected<PeriodicFunction<Float>, StarException>
PeriodicFunction<Float>::create(RandomService& random, Float const& period, Float const& min,
                                Float const& max, Float const& periodVariance,
                                Float const& magnitudeVariance) {
    auto finite = classify_finite(period, min, max, periodVariance, magnitudeVariance);
    if (!std::ranges::all_of(finite, std::identity{}))
        return std::unexpected(MathException("Periodic function parameters must be finite"));
    if (period <= 0 || periodVariance < 0 || magnitudeVariance < 0)
        return std::unexpected(MathException(
            "Periodic function requires a positive period and nonnegative variances"));

    HalfCycle halfCycle{period / 2, periodVariance / 2};
    // The named min/max are alternating phase endpoints; stock lights can run
    // from bright to dim. Order them only for the sample overflow check.
    auto [lower, upper] = std::minmax(min, max);
    auto bounds = classify_finite(halfCycle.period + halfCycle.variance, lower - magnitudeVariance,
                                  upper + magnitudeVariance);
    if (halfCycle.period <= 0 || !std::ranges::all_of(bounds, std::identity{}))
        return std::unexpected(MathException(
            "Periodic function requires a representable half-period and finite sample bounds"));
    return PeriodicFunction(random, halfCycle, min, max, magnitudeVariance);
}
#pragma float_control(pop)

}  // namespace Star

export module star.periodic_function;

export namespace Star {
using ::Star::PeriodicFunction;
}
