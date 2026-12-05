module;
import star.net_compatibility;
import star.format;

import std;
import star.list;
import star.data_stream;
import star.data_stream_extra;
import star.string;
import star.byte_array;

import star.net_element;

import star.algorithm;
namespace Star {

template <typename Mutator, typename T>
concept net_field_mutator = requires(Mutator& mutator, T& value) { mutator(value) ? true : false; };

template <typename T>
class NetElementBasicField : public NetElement {
public:
    ~NetElementBasicField() override = default;

    T const& get() const;

    // Updates the value if the value is different than the existing value,
    // requires T have operator==
    void set(T const& value);

    // Always updates the value and marks it as updated.
    void push(T value);

    // Has this field been updated since the last call to pull_updated?
    bool pull_updated();

    // Update the value in place.  The mutator will be called as bool
    // mutator(T&), return true to signal that the value was updated.
    template <typename Mutator>
    requires net_field_mutator<Mutator, T>
    void update(Mutator&& mutator);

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
protected:
    [[nodiscard]] virtual std::expected<void, StarException> read_data(DataStream& ds,
                                                                       T& t) const = 0;
    [[nodiscard]] virtual std::expected<void, StarException> write_data(DataStream& ds,
                                                                        T const& t) const = 0;

    virtual void updated();
    bool has_updated() const {
        return updated_;
    }
    // Publish the newest queued value without notifying consumers.
    bool flush_interpolated_value();
private:
    T const& wire_value_() const&;
    void mark_local_update_();

    std::optional<std::reference_wrapper<NetElementVersion const>> netVersion_ = std::nullopt;
    std::uint64_t latestUpdateVersion_ = 0;
    T value_ = T();
    bool updated_ = false;
    std::optional<Deque<std::pair<float, T>>> pendingInterpolatedValues_;
};

template <typename T>
class NetElementIntegral : public NetElementBasicField<T> {
protected:
    [[nodiscard]] std::expected<void, StarException> read_data(DataStream& ds, T& v) const override;
    [[nodiscard]] std::expected<void, StarException> write_data(DataStream& ds,
                                                                T const& v) const override;
};

using NetElementInt = NetElementIntegral<std::int64_t>;
using NetElementUInt = NetElementIntegral<std::uint64_t>;

// Properly encodes npos no matter the platform width of size_t NetElement
// size_t values are NOT clamped when setting.
class NetElementSize : public NetElementBasicField<std::size_t> {
protected:
    [[nodiscard]] std::expected<void, StarException> read_data(DataStream& ds,
                                                               std::size_t& v) const override;
    [[nodiscard]] std::expected<void, StarException>
    write_data(DataStream& ds, std::size_t const& v) const override;
};

class NetElementBool : public NetElementBasicField<bool> {
protected:
    [[nodiscard]] std::expected<void, StarException> read_data(DataStream& ds,
                                                               bool& v) const override;
    [[nodiscard]] std::expected<void, StarException> write_data(DataStream& ds,
                                                                bool const& v) const override;
};

template <typename Enum>
class NetElementEnum : public NetElementBasicField<Enum> {
protected:
    [[nodiscard]] std::expected<void, StarException> read_data(DataStream& ds,
                                                               Enum& v) const override;
    [[nodiscard]] std::expected<void, StarException> write_data(DataStream& ds,
                                                                Enum const& v) const override;
};

// Wraps a uint64_t to give a simple event stream.  Every trigger is an
// increment to a held uint64_t value, and slaves can see how many triggers
// have occurred since the last check.
class NetElementEvent : public NetElementUInt {
public:
    void trigger();

    // Returns the number of times this event has been triggered since the last
    // pull_occurrences call.
    std::uint64_t pull_occurrences();

    // Pulls whether this event occurred at all, ignoring the number
    bool pull_occurred();

    // Ignore all the existing ocurrences
    void ignore_occurrences();
    void set_ignore_occurrences_on_net_load(bool ignoreOccurrencesOnNetLoad);

    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;
protected:
    void updated() override;
private:
    using NetElementUInt::get;
    using NetElementUInt::set;
    using NetElementUInt::push;
    using NetElementUInt::update;

    std::uint64_t pulledOccurrences_ = 0;
    bool ignoreOccurrencesOnNetLoad_ = false;
};

template <typename T>
concept net_field_value = requires(T& value) {
    T();
    T(std::move(value));
    value = std::move(value);
};

// The common case needs only the payload and field state.
template <net_field_value T>
requires(stream_readable<T> && stream_writable<T>)
class NetElementData : public NetElementBasicField<T> {
protected:
    [[nodiscard]] std::expected<void, StarException> read_data(DataStream& ds,
                                                               T& v) const override {
        return ds.read(v);
    }
    [[nodiscard]] std::expected<void, StarException> write_data(DataStream& ds,
                                                                T const& v) const override {
        return ds.write(v);
    }
};

template <net_field_value T>
class NetElementCustomData : public NetElementBasicField<T> {
public:
    NetElementCustomData(
        std::function<std::expected<void, StarException>(DataStream&, T&)> reader,
        std::function<std::expected<void, StarException>(DataStream&, T const&)> writer)
        : reader_(std::move(reader)),
          writer_(std::move(writer)) {}
protected:
    [[nodiscard]] std::expected<void, StarException> read_data(DataStream& ds,
                                                               T& v) const override {
        if (!reader_)
            return std::unexpected(StarException("Missing NetElementData reader"));
        return reader_(ds, v);
    }
    [[nodiscard]] std::expected<void, StarException> write_data(DataStream& ds,
                                                                T const& v) const override {
        if (!writer_)
            return std::unexpected(StarException("Missing NetElementData writer"));
        return writer_(ds, v);
    }
private:
    std::function<std::expected<void, StarException>(DataStream&, T&)> reader_;
    std::function<std::expected<void, StarException>(DataStream&, T const&)> writer_;
};

using NetElementString = NetElementData<String>;
using NetElementBytes = NetElementData<ByteArray>;

template <typename T>
T const& NetElementBasicField<T>::get() const {
    return value_;
}

template <typename T>
T const& NetElementBasicField<T>::wire_value_() const& {
    return pendingInterpolatedValues_ && !pendingInterpolatedValues_->empty()
               ? pendingInterpolatedValues_->back().second
               : value_;
}

template <typename T>
void NetElementBasicField<T>::set(T const& value) {
    if (!(value_ == value))
        push(value);
}

template <typename T>
void NetElementBasicField<T>::push(T value) {
    value_ = std::move(value);
    mark_local_update_();
}

template <typename T>
void NetElementBasicField<T>::mark_local_update_() {
    updated();
    latestUpdateVersion_ = netVersion_ ? netVersion_->get().current() : 0;
    if (pendingInterpolatedValues_)
        pendingInterpolatedValues_->clear();
}

template <typename T>
bool NetElementBasicField<T>::pull_updated() {
    return std::exchange(updated_, false);
}

template <typename T>
template <typename Mutator>
requires net_field_mutator<Mutator, T>
void NetElementBasicField<T>::update(Mutator&& mutator) {
    if (mutator(value_))
        mark_local_update_();
}

template <typename T>
void NetElementBasicField<T>::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    netVersion_ = version;
    latestUpdateVersion_ = 0;
}

template <typename T>
[[nodiscard]] std::expected<void, StarException>
NetElementBasicField<T>::enable_net_interpolation(float) {
    if (!pendingInterpolatedValues_)
        pendingInterpolatedValues_.emplace();
    return {};
}

template <typename T>
[[nodiscard]] std::expected<void, StarException>
NetElementBasicField<T>::disable_net_interpolation() {
    flush_interpolated_value();
    return {};
}

template <typename T>
bool NetElementBasicField<T>::flush_interpolated_value() {
    if (!pendingInterpolatedValues_)
        return false;
    bool hadValue = !pendingInterpolatedValues_->empty();
    if (hadValue)
        value_ = std::move(pendingInterpolatedValues_->back().second);
    pendingInterpolatedValues_.reset();
    return hadValue;
}

template <typename T>
[[nodiscard]] std::expected<void, StarException>
NetElementBasicField<T>::tick_net_interpolation(float dt) {
    if (pendingInterpolatedValues_) {
        for (auto& p : *pendingInterpolatedValues_)
            p.first -= dt;
        while (!pendingInterpolatedValues_->empty() &&
               pendingInterpolatedValues_->front().first <= 0.0f) {
            value_ = std::move(pendingInterpolatedValues_->front().second);
            pendingInterpolatedValues_->pop_front();
            updated();
        }
    }
    return {};
}

template <typename T>
[[nodiscard]] std::expected<void, StarException>
NetElementBasicField<T>::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    return write_data(ds, wire_value_());
}

template <typename T>
[[nodiscard]] std::expected<void, StarException>
NetElementBasicField<T>::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    {
        auto result = read_data(ds, value_);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    latestUpdateVersion_ = netVersion_ ? netVersion_->get().current() : 0;
    updated();
    if (pendingInterpolatedValues_)
        pendingInterpolatedValues_->clear();
    return {};
}

template <typename T>
[[nodiscard]] std::expected<bool, StarException>
NetElementBasicField<T>::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                         NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return false;
    if (latestUpdateVersion_ < fromVersion)
        return false;

    auto result = write_data(ds, wire_value_());
    if (!result)
        return std::unexpected(std::move(result.error()));

    return true;
}

template <typename T>
[[nodiscard]] std::expected<void, StarException>
NetElementBasicField<T>::read_net_delta(DataStream& ds, float interpolationTime,
                                        NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    T t;
    {
        auto result = read_data(ds, t);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    latestUpdateVersion_ = netVersion_ ? netVersion_->get().current() : 0;
    // A non-forward step replaces the visible value and cancels queued steps.
    if (pendingInterpolatedValues_ && interpolationTime > 0.0f &&
        (pendingInterpolatedValues_->empty() ||
         interpolationTime >= pendingInterpolatedValues_->back().first)) {
        pendingInterpolatedValues_->emplace_back(interpolationTime, std::move(t));
        return {};
    }
    value_ = std::move(t);
    if (pendingInterpolatedValues_)
        pendingInterpolatedValues_->clear();
    updated();
    return {};
}

template <typename T>
void NetElementBasicField<T>::updated() {
    updated_ = true;
}

template <typename T>
[[nodiscard]] std::expected<void, StarException> NetElementIntegral<T>::read_data(DataStream& ds,
                                                                                  T& v) const {
    if constexpr (sizeof(T) == 1) {
        return ds.read(v);
    } else if constexpr (std::is_unsigned_v<T>) {
        auto result = ds.read_vlq_u();
        if (!result)
            return std::unexpected(std::move(result.error()));
        v = *result;
    } else {
        auto result = ds.read_vlq_i();
        if (!result)
            return std::unexpected(std::move(result.error()));
        v = *result;
    }
    return {};
}

template <typename T>
[[nodiscard]] std::expected<void, StarException>
NetElementIntegral<T>::write_data(DataStream& ds, T const& v) const {
    if constexpr (sizeof(T) == 1)
        return ds.write(v);
    else if constexpr (std::is_unsigned_v<T>)
        return ds.vuwrite(v);
    else
        return ds.viwrite(v);
}

template <typename Enum>
[[nodiscard]] std::expected<void, StarException> NetElementEnum<Enum>::read_data(DataStream& ds,
                                                                                 Enum& v) const {
    if constexpr (sizeof(Enum) == 1)
        return ds.read(v);
    else {
        auto result = ds.read_vlq_i();
        if (!result)
            return std::unexpected(std::move(result.error()));
        v = static_cast<Enum>(*result);
        return {};
    }
}

template <typename Enum>
[[nodiscard]] std::expected<void, StarException>
NetElementEnum<Enum>::write_data(DataStream& ds, Enum const& v) const {
    if constexpr (sizeof(Enum) == 1)
        return ds.write(v);
    else
        return ds.viwrite(static_cast<std::int64_t>(v));
}

}  // namespace Star

export module star.net_element_basic_fields;

export namespace Star {
using ::Star::NetElementBasicField;
using ::Star::NetElementIntegral;
using ::Star::NetElementInt;
using ::Star::NetElementUInt;
using ::Star::NetElementSize;
using ::Star::NetElementBool;
using ::Star::NetElementEnum;
using ::Star::NetElementEvent;
using ::Star::NetElementData;
using ::Star::NetElementCustomData;
using ::Star::NetElementString;
using ::Star::NetElementBytes;
}  // namespace Star
