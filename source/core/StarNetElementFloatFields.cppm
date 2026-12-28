module;
import star.net_compatibility;

import std;
import star.list;
import star.format;
import star.data_stream;
import star.interpolation;

import star.net_element;

import star.math_common;
namespace Star {

struct StepStreamExceptionTag {
    static constexpr std::string_view name() {
        return "StepStreamException";
    }
};
using StepStreamException = StarError<StepStreamExceptionTag, StarException>;

template <std::floating_point T, typename Storage = T>
class NetElementFloating : public NetElement {
public:
    NetElementFloating()
    requires std::is_default_constructible_v<Storage>
    = default;
    explicit NetElementFloating(Storage storage) : storage_(std::move(storage)) {}
    NetElementFloating(NetElementFloating const&) = default;
    NetElementFloating& operator=(NetElementFloating const&) = default;
    NetElementFloating(NetElementFloating&& other);
    NetElementFloating& operator=(NetElementFloating&& other);

    DeltaTracking delta_tracking() const noexcept override {
        return DeltaTracking::Field;
    }

    T get() const;
    void set(T value);

    // If a fixed point base is given, then instead of transmitting the value as
    // a float, it is transmitted as a VLQ of the value divided by the fixed
    // point base.  Any NetElementFloating that is transmitted to must also have
    // the same fixed point base set.
    void set_fixed_point_base(std::optional<T> fixedPointBase = {});

    // If interpolation is enabled on the NetStepStates parent, and an
    // interpolator is set, then on steps in between data points this will be
    // used to interpolate this value.  It is not necessary that senders and
    // receivers both have matching interpolation functions, or any interpolation
    // functions at all.
    void set_interpolator(std::function<T(T, T, T)> interpolator);

    void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>> version =
                              std::nullopt) override;

    // Values are never interpolated, but they will be delayed for the given
    // interpolationTime passed to read_net_delta().
    [[nodiscard]] std::expected<void, StarException>
    enable_net_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
    [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;

    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                    NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    blank_net_delta(float interpolationTime = 0.0f) override;
private:
    [[nodiscard]] std::expected<void, StarException> write_value_(DataStream& ds, T t) const;
    [[nodiscard]] std::expected<T, StarException> read_value_(DataStream& ds) const;

    T interpolate_() const;
    void store_value_(T value);

    std::optional<T> fixedPointBase_;
    std::optional<std::reference_wrapper<NetElementVersion const>> netVersion_ = std::nullopt;
    std::uint64_t latestUpdateVersion_ = 0;
    Storage storage_ = Storage();

    std::function<T(T, T, T)> interpolator_;
    float extrapolation_ = 0.0f;
    std::optional<Deque<std::pair<float, T>>> interpolationDataPoints_;
};

using NetElementFloat = NetElementFloating<float>;
using NetElementDouble = NetElementFloating<double>;

template <std::floating_point T, typename Storage>
NetElementFloating<T, Storage>::NetElementFloating(NetElementFloating&& other)
    : NetElement(static_cast<NetElement&&>(other)),
      fixedPointBase_(std::move(other.fixedPointBase_)),
      netVersion_(other.netVersion_),
      latestUpdateVersion_(other.latestUpdateVersion_),
      storage_(std::move(other.storage_)),
      interpolator_(std::move(other.interpolator_)),
      extrapolation_(other.extrapolation_),
      interpolationDataPoints_(std::move(other.interpolationDataPoints_)) {
    // A moved-from field must no longer advertise fixed-point or interpolation state.
    other.fixedPointBase_.reset();
    other.interpolationDataPoints_.reset();
}

template <std::floating_point T, typename Storage>
NetElementFloating<T, Storage>&
NetElementFloating<T, Storage>::operator=(NetElementFloating&& other) {
    if (this == &other)
        return *this;
    NetElement::operator=(static_cast<NetElement&&>(other));
    fixedPointBase_ = std::move(other.fixedPointBase_);
    other.fixedPointBase_.reset();
    netVersion_ = other.netVersion_;
    latestUpdateVersion_ = other.latestUpdateVersion_;
    storage_ = std::move(other.storage_);
    interpolator_ = std::move(other.interpolator_);
    extrapolation_ = other.extrapolation_;
    interpolationDataPoints_ = std::move(other.interpolationDataPoints_);
    other.interpolationDataPoints_.reset();
    return *this;
}

template <std::floating_point T, typename Storage>
T NetElementFloating<T, Storage>::get() const {
    if constexpr (std::same_as<Storage, T>)
        return storage_;
    else
        return storage_.get();
}

template <std::floating_point T, typename Storage>
void NetElementFloating<T, Storage>::store_value_(T value) {
    if constexpr (std::same_as<Storage, T>)
        storage_ = value;
    else
        storage_.set(std::move(value));
}

template <std::floating_point T, typename Storage>
void NetElementFloating<T, Storage>::set(T value) {
    T current = get();
    if (current != value) {
        // Only mark the step as updated here if it actually would change the
        // transmitted value.
        if (!fixedPointBase_ ||
            std::round(current / *fixedPointBase_) != std::round(value / *fixedPointBase_))
            latestUpdateVersion_ = mark_net_update(netVersion_);

        store_value_(value);

        if (interpolationDataPoints_) {
            interpolationDataPoints_->clear();
            interpolationDataPoints_->push_back({0.0f, value});
        }
    }
}

template <std::floating_point T, typename Storage>
void NetElementFloating<T, Storage>::set_fixed_point_base(std::optional<T> fixedPointBase) {
    fixedPointBase_ = fixedPointBase;
}

template <std::floating_point T, typename Storage>
void NetElementFloating<T, Storage>::set_interpolator(std::function<T(T, T, T)> interpolator) {
    interpolator_ = std::move(interpolator);
}

template <std::floating_point T, typename Storage>
void NetElementFloating<T, Storage>::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    netVersion_ = version;
    latestUpdateVersion_ = 0;
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<void, StarException>
NetElementFloating<T, Storage>::enable_net_interpolation(float extrapolationHint) {
    extrapolation_ = extrapolationHint;
    if (!interpolationDataPoints_) {
        interpolationDataPoints_.emplace();
        interpolationDataPoints_->push_back({0.0f, get()});
    }
    return {};
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<void, StarException>
NetElementFloating<T, Storage>::disable_net_interpolation() {
    if (interpolationDataPoints_) {
        store_value_(interpolationDataPoints_->back().second);
        interpolationDataPoints_.reset();
    }
    return {};
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<void, StarException>
NetElementFloating<T, Storage>::tick_net_interpolation(float dt) {
    if (interpolationDataPoints_) {
        for (auto& p : *interpolationDataPoints_)
            p.first -= dt;

        while (interpolationDataPoints_->size() > 2 && (*interpolationDataPoints_)[1].first <= 0.0f)
            interpolationDataPoints_->pop_front();

        store_value_(interpolate_());
    }
    return {};
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<void, StarException>
NetElementFloating<T, Storage>::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    if (interpolationDataPoints_)
        return write_value_(ds, interpolationDataPoints_->back().second);
    else
        return write_value_(ds, get());
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<void, StarException>
NetElementFloating<T, Storage>::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    auto result = read_value_(ds);
    if (!result)
        return std::unexpected(std::move(result.error()));
    store_value_(*result);
    latestUpdateVersion_ = mark_net_update(netVersion_);
    if (interpolationDataPoints_) {
        interpolationDataPoints_->clear();
        interpolationDataPoints_->push_back({0.0f, *result});
    }
    return {};
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<bool, StarException>
NetElementFloating<T, Storage>::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                                NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return false;
    if (latestUpdateVersion_ < fromVersion)
        return false;

    auto result = interpolationDataPoints_
                      ? write_value_(ds, interpolationDataPoints_->back().second)
                      : write_value_(ds, get());
    if (!result)
        return std::unexpected(std::move(result.error()));

    return true;
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<void, StarException>
NetElementFloating<T, Storage>::read_net_delta(DataStream& ds, float interpolationTime,
                                               NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    auto result = read_value_(ds);
    if (!result)
        return std::unexpected(std::move(result.error()));
    T t = *result;

    latestUpdateVersion_ = mark_net_update(netVersion_);
    if (interpolationDataPoints_) {
        if (interpolationTime < interpolationDataPoints_->back().first)
            interpolationDataPoints_->clear();
        interpolationDataPoints_->push_back({interpolationTime, t});
        store_value_(interpolate_());
    } else {
        store_value_(t);
    }
    return {};
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<void, StarException>
NetElementFloating<T, Storage>::blank_net_delta(float interpolationTime) {
    if (interpolationDataPoints_) {
        auto lastPoint = interpolationDataPoints_->back();
        float lastTime = lastPoint.first;
        lastPoint.first = interpolationTime;
        if (interpolationTime < lastTime)
            *interpolationDataPoints_ = {lastPoint};
        else
            interpolationDataPoints_->push_back(lastPoint);

        store_value_(interpolate_());
    }
    return {};
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<void, StarException>
NetElementFloating<T, Storage>::write_value_(DataStream& ds, T t) const {
    if (fixedPointBase_) {
        auto value = std::round(t / *fixedPointBase_);
        if (!std::isfinite(value) ||
            value < static_cast<T>(std::numeric_limits<std::int64_t>::min()) ||
            value >= -static_cast<T>(std::numeric_limits<std::int64_t>::min()))
            return std::unexpected(
                StepStreamException("Fixed point value outside signed VLQ range"));
        return ds.viwrite(static_cast<std::int64_t>(value));
    }
    return ds.write(t);
}

template <std::floating_point T, typename Storage>
[[nodiscard]] std::expected<T, StarException>
NetElementFloating<T, Storage>::read_value_(DataStream& ds) const {
    if (fixedPointBase_) {
        auto result = ds.read_vlq_i();
        if (!result)
            return std::unexpected(std::move(result.error()));
        return *result * *fixedPointBase_;
    }
    return ds.read<T>();
}

template <std::floating_point T, typename Storage>
T NetElementFloating<T, Storage>::interpolate_() const {
    auto& dataPoints = *interpolationDataPoints_;

    float ipos = inverse_linear_interpolate_upper(
        dataPoints.begin(), dataPoints.end(), 0.0f,
        [](float lhs, auto const& rhs) { return lhs < rhs.first; },
        [](auto const& dataPoint) { return dataPoint.first; });
    auto bound = get_bound2(ipos, dataPoints.size(), BoundMode::Extrapolate);

    if (interpolator_) {
        auto const& minPoint = dataPoints[bound.i0];
        auto const& maxPoint = dataPoints[bound.i1];

        // If step separation is less than 1.0, don't normalize extrapolation to
        // the very small step difference, because this can result in large jumps
        // during jitter.
        float stepDist = std::max(maxPoint.first - minPoint.first, 1.0f);
        float offset = clamp<float>(bound.offset, 0.0f, 1.0f + extrapolation_ / stepDist);
        return interpolator_(offset, minPoint.second, maxPoint.second);

    } else {
        if (bound.offset < 1.0f)
            return dataPoints[bound.i0].second;
        else
            return dataPoints[bound.i1].second;
    }
}

}  // namespace Star

export module star.net_element_float_fields;

export namespace Star {
using ::Star::StepStreamExceptionTag;
using ::Star::StepStreamException;
using ::Star::NetElementFloating;
using ::Star::NetElementFloat;
using ::Star::NetElementDouble;
}  // namespace Star
