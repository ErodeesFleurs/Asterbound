module;

import std;

namespace Star {

// Perform some action every X ticks.  Setting the tick count to 0 means never
// perform the action, 1 performs the action every call, 2 performs the action
// every other call, and so forth.
class Periodic {
public:
    constexpr Periodic(unsigned stepCount = 1) noexcept : stepCount_(stepCount) {}

    [[nodiscard]] constexpr unsigned step_count() const noexcept {
        return stepCount_;
    }

    constexpr void set_step_count(unsigned stepCount) noexcept {
        stepCount_ = stepCount;
        remaining_ = stepCount ? std::min(remaining_, stepCount - 1) : 0;
    }

    constexpr void set_phase(unsigned phase) noexcept {
        remaining_ = stepCount_ > 1 ? phase % stepCount_ : 0;
    }

    // Will the next tick() return true?
    [[nodiscard]] constexpr bool ready() const noexcept {
        return stepCount_ != 0 && remaining_ == 0;
    }

    constexpr bool tick() noexcept {
        if (remaining_ != 0) {
            --remaining_;
            return false;
        }
        if (stepCount_ == 0)
            return false;
        remaining_ = stepCount_ - 1;
        return true;
    }

    template <typename Function>
    requires std::invocable<Function&>
    constexpr void tick(Function&& function) noexcept(std::is_nothrow_invocable_v<Function&>) {
        if (tick())
            std::invoke(function);
    }
private:
    unsigned remaining_ = 0;
    unsigned stepCount_;
};

}  // namespace Star

export module star.periodic;

export namespace Star {
using ::Star::Periodic;
}
