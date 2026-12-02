module;
import std;
import star.format;
import star.interpolation;
import star.list;
import star.math_common;

namespace Star {

namespace parametric_detail {
template <typename T>
concept ordered_key = requires(T const& a, T const& b) { a < b ? 0 : 0; };

// Only sort and consume storage whose ownership is known. Copying a span
// (or a tuple of references) would still mutate the caller's elements.
template <typename>
inline constexpr bool POINT_OWNER = false;
template <typename T, typename A>
inline constexpr bool POINT_OWNER<std::vector<T, A>> = true;
template <typename T, typename A>
inline constexpr bool POINT_OWNER<List<T, A>> = true;
template <typename T, std::size_t extent>
inline constexpr bool POINT_OWNER<std::array<T, extent>> = true;

struct PointLess {
    template <typename A, typename B>
    bool operator()(A const& a, B const& b) const {
        return std::get<0>(a) < std::get<0>(b) ? true : false;
    }
};

template <typename T>
concept vector_element = std::is_move_constructible_v<T> || std::is_copy_constructible_v<T>;

template <typename Range, typename Index, typename Value>
concept point_source =
    POINT_OWNER<std::remove_cvref_t<Range>> &&
    std::ranges::random_access_range<std::remove_cvref_t<Range>> && ordered_key<Index> &&
    vector_element<Index> && vector_element<Value> &&
    requires(std::ranges::range_value_t<Range>&& point) {
        requires std::tuple_size<std::ranges::range_value_t<Range>>::value == 2;
        requires !std::is_reference_v<std::tuple_element_t<0, std::ranges::range_value_t<Range>>>;
        requires !std::is_reference_v<std::tuple_element_t<1, std::ranges::range_value_t<Range>>>;
        std::get<0>(point) < std::get<0>(point) ? 0 : 0;
        Index(std::get<0>(std::move(point)));
        Value(std::get<1>(std::move(point)));
    } && std::sortable<std::ranges::iterator_t<std::remove_cvref_t<Range>>, PointLess> &&
    ((!std::is_lvalue_reference_v<Range> && !std::is_const_v<std::remove_reference_t<Range>>) ||
     std::is_copy_constructible_v<std::ranges::range_value_t<Range>>);

// Float-to-integer casts outside this half-open interval are undefined.
// The power-of-two upper bound stays exact even when INT_MAX rounds up.
#pragma float_control(precise, on, push)
template <std::integral I, std::floating_point F>
bool in_integer_range(F value) {
    F limit = std::ldexp(F(1), std::numeric_limits<I>::digits);
    return value >= (std::is_signed_v<I> ? -limit : F(0)) && value < limit;
}

template <typename To, typename From>
bool representable(From const& value) {
    if constexpr (std::same_as<To, From> || !std::is_arithmetic_v<To> ||
                  !std::is_arithmetic_v<From>) {
        return true;
    } else if constexpr (std::integral<From> && std::integral<To>) {
        return !std::cmp_less(+value, +std::numeric_limits<To>::lowest()) &&
               !std::cmp_greater(+value, +std::numeric_limits<To>::max());
    } else if constexpr (std::integral<To>) {
        return in_integer_range<To>(value) && static_cast<From>(static_cast<To>(value)) == value;
    } else if constexpr (std::integral<From>) {
        static_assert(std::numeric_limits<To>::max_exponent > std::numeric_limits<From>::digits);
        if constexpr (std::numeric_limits<To>::digits >= std::numeric_limits<From>::digits)
            return true;
        To converted = static_cast<To>(value);
        return in_integer_range<From>(converted) && static_cast<From>(converted) == value;
    } else if constexpr (std::numeric_limits<To>::max_exponent >=
                             std::numeric_limits<From>::max_exponent &&
                         std::numeric_limits<To>::digits >= std::numeric_limits<From>::digits) {
        return true;
    } else {
        constexpr auto LIMIT = std::numeric_limits<To>::max();
        return value >= -LIMIT && value <= LIMIT &&
               static_cast<From>(static_cast<To>(value)) == value;
    }
}

template <typename T>
bool valid_key(T const& key) {
    if constexpr (std::floating_point<T>)
        return key == key;  // NaNs do not meet sort's strict weak ordering precondition.
    else
        return true;
}

template <ordered_key T>
bool increasing(T const& left, T const& right) {
    return left < right ? true : false;
}
#pragma float_control(pop)

template <typename T>
concept nothrow_shiftable =
    std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>;

template <typename T>
concept insertable = nothrow_shiftable<T> || std::is_copy_constructible_v<T>;

// Prepare both columns before committing either insertion. Usual scalar
// and noexcept-movable columns just reserve geometrically; a throwing
// element shift instead builds a replacement without changing the original.
template <insertable T>
auto prepare_insert(std::vector<T>& column, std::size_t pos, T const& entry) {
    if constexpr (nothrow_shiftable<T>) {
        if (column.size() == column.capacity()) {
            auto capacity = column.capacity();
            column.reserve(
                capacity +
                std::max<std::size_t>(1, std::min(capacity, column.max_size() - capacity)));
        }
        return std::monostate{};
    } else {
        std::vector<T> next;
        next.reserve(column.size() + 1);
        for (std::size_t i = 0; i < pos; ++i)
            next.emplace_back(column[i]);
        next.emplace_back(entry);
        for (std::size_t i = pos; i < column.size(); ++i)
            next.emplace_back(column[i]);
        return next;
    }
}

template <insertable T, typename Staging>
void commit_insert(std::vector<T>& column, std::size_t pos, T& entry, Staging& staging) noexcept {
    if constexpr (nothrow_shiftable<T>)
        column.insert(column.begin() + pos, std::move(entry));
    else
        column.swap(staging);
}

template <typename T>
concept borrowable_slot = std::same_as<typename std::vector<T>::const_reference, T const&>;

template <typename Index, typename Value>
concept interpolatable =
    requires(std::vector<Index> const& indexes, std::vector<Value> const& values,
             Index const& index, BoundMode mode) {
        std::expected<Value, StarException>(Value{});
        parametric_interpolate2(indexes, values, index, StepWeightOperator<Index>(), mode);
        parametric_interpolate2(indexes, values, index, LinearWeightOperator<Index>(), mode);
        parametric_interpolate4(indexes, values, index, Cubic4WeightOperator<Index>(true), mode);
    };
}  // namespace parametric_detail

// Ordered index/value bins. Borrowed slots may be invalidated by mutation.
template <typename IndexType, typename ValueType = IndexType>
class ParametricTable {
public:
    using Index = IndexType;
    using Value = ValueType;

    // Sort a private copy of an lvalue input, or consume an owning rvalue.
    // Validate the destination keys, not just the source ordering.
    template <typename Range>
    requires parametric_detail::point_source<Range, Index, Value>
    [[nodiscard]] static std::expected<ParametricTable, StarException> create(Range&& input) {
        // Bind rvalue storage directly: moving an inline array into another
        // local owner would move all its points before even starting the sort.
        using Storage =
            std::conditional_t<std::is_lvalue_reference_v<Range> || std::is_const_v<Range>,
                               std::remove_cvref_t<Range>, Range&>;
        Storage points(input);
        if constexpr (std::floating_point<
                          std::tuple_element_t<0, std::ranges::range_value_t<Range>>>) {
            for (auto const& point : points)
                if (!parametric_detail::valid_key(std::get<0>(point)))
                    return std::unexpected(MathException("Unordered index in ParametricTable"));
        }
        std::ranges::sort(points, parametric_detail::PointLess{});
        ParametricTable table;
        table.reserve_(points.size());
        for (auto& point : points) {
            auto appended =
                table.append_checked_(std::get<0>(std::move(point)), std::get<1>(std::move(point)));
            if (!appended)
                return std::unexpected(std::move(appended.error()));
        }
        return table;
    }

    template <typename OtherIndex, typename OtherValue>
    requires parametric_detail::ordered_key<Index> &&
             std::constructible_from<Index, OtherIndex const&> &&
             std::constructible_from<Value, OtherValue const&> &&
             parametric_detail::vector_element<Index> && parametric_detail::vector_element<Value>
    [[nodiscard]] static std::expected<ParametricTable, StarException>
    convert(ParametricTable<OtherIndex, OtherValue> const& source) {
        ParametricTable table;
        table.reserve_(source.size());
        for (std::size_t i = 0; i < source.size(); ++i) {
            OtherIndex const& key = source.indexes_[i];
            OtherValue const& value = source.values_[i];
            auto appended = table.append_checked_(key, value);
            if (!appended)
                return std::unexpected(std::move(appended.error()));
        }
        return table;
    }

    // Unlike create(), insert accepts duplicates, after existing equal keys.
    // The supplied key must belong to the ordered domain (not a floating NaN).
    std::size_t insert(Index key, Value value)
    requires parametric_detail::ordered_key<Index> && parametric_detail::insertable<Index> &&
             parametric_detail::insertable<Value>
    {
        auto pos = static_cast<std::size_t>(
            std::upper_bound(indexes_.begin(), indexes_.end(), key) - indexes_.begin());
        auto indexes = parametric_detail::prepare_insert(indexes_, pos, key);
        auto values = parametric_detail::prepare_insert(values_, pos, value);
        parametric_detail::commit_insert(indexes_, pos, key, indexes);
        parametric_detail::commit_insert(values_, pos, value, values);
        return pos;
    }

    void clear() {
        indexes_.clear();
        values_.clear();
    }
    std::size_t size() const {
        return indexes_.size();
    }
    bool empty() const {
        return indexes_.empty();
    }

    [[nodiscard]] std::expected<std::reference_wrapper<Index const>, StarException>
    index(std::size_t i) const&
    requires parametric_detail::borrowable_slot<Index>
    {
        if (i >= size())
            return std::unexpected(MathException("Index out of bounds in ParametricTable::index"));
        return std::reference_wrapper<Index const>(indexes_[i]);
    }
    void index(std::size_t) const&& = delete;

    [[nodiscard]] std::expected<std::reference_wrapper<Value const>, StarException>
    value(std::size_t i) const&
    requires parametric_detail::borrowable_slot<Value>
    {
        if (i >= size())
            return std::unexpected(MathException("Index out of bounds in ParametricTable::value"));
        return std::reference_wrapper<Value const>(values_[i]);
    }
    void value(std::size_t) const&& = delete;

    bool is_invertible() const
    requires parametric_detail::ordered_key<Value>
    {
        if constexpr (std::floating_point<Value>)
            if (size() == 1)
                return parametric_detail::valid_key(values_.front());
        for (std::size_t i = 1; i < size(); ++i)
            if (!parametric_detail::increasing<Value>(values_[i - 1], values_[i]))
                return false;
        return true;
    }

    [[nodiscard]] std::expected<void, StarException> invert()
    requires std::same_as<Index, Value> && parametric_detail::ordered_key<Value>
    {
        if (!is_invertible())
            return std::unexpected(
                MathException("invert() called on non-invertible ParametricTable"));
        indexes_.swap(values_);
        return {};
    }

    // Strict predecessor, clamped to the first value at/below the first key.
    [[nodiscard]] std::expected<std::reference_wrapper<Value const>, StarException>
    get(Index const& key) const&
    requires parametric_detail::ordered_key<Index> && parametric_detail::borrowable_slot<Value>
    {
        if (empty())
            return std::unexpected(MathException("get called on empty ParametricTable"));
        auto i = std::lower_bound(indexes_.begin(), indexes_.end(), key);
        if (i != indexes_.begin())
            --i;
        return std::reference_wrapper<Value const>(values_[i - indexes_.begin()]);
    }
    void get(Index const&) const&& = delete;
protected:
    auto const& indexes() const& {
        return indexes_;
    }
    auto const& values() const& {
        return values_;
    }
    void indexes() const&& = delete;
    void values() const&& = delete;
private:
    template <typename, typename>
    friend class ParametricTable;

    void reserve_(std::size_t count) {
        indexes_.reserve(count);
        values_.reserve(count);
    }

    // Only called while building a private, unpublished result.
    template <typename Key, typename Payload>
    std::expected<void, StarException> append_checked_(Key&& key, Payload&& payload) {
        if (!parametric_detail::representable<Index>(key) ||
            !parametric_detail::representable<Value>(payload))
            return std::unexpected(MathException("Inexact conversion in ParametricTable"));
        auto i = indexes_.size();
        indexes_.emplace_back(std::forward<Key>(key));
        if (i ? !parametric_detail::increasing<Index>(indexes_[i - 1], indexes_[i])
              : !parametric_detail::valid_key(indexes_.back()))
            return std::unexpected(
                MathException("ParametricTable indexes must be strictly increasing"));
        values_.emplace_back(std::forward<Payload>(payload));
        return {};
    }

    std::vector<Index> indexes_;
    std::vector<Value> values_;
};

template <typename Index, typename Value = Index>
class ParametricFunction : public ParametricTable<Index, Value> {
public:
    using Base = ParametricTable<Index, Value>;

    ParametricFunction() = default;
    explicit ParametricFunction(InterpolationMode interpolationMode,
                                BoundMode boundMode = BoundMode::Clamp)
        : interpolationMode_(interpolationMode),
          boundMode_(boundMode) {}

    template <typename Range>
    requires parametric_detail::point_source<Range, Index, Value>
    [[nodiscard]] static std::expected<ParametricFunction, StarException>
    create(Range&& points, InterpolationMode interpolationMode = InterpolationMode::Linear,
           BoundMode boundMode = BoundMode::Clamp) {
        auto base = Base::create(std::forward<Range>(points));
        if (!base)
            return std::unexpected(std::move(base.error()));
        return ParametricFunction(std::move(*base), interpolationMode, boundMode);
    }

    template <typename OtherIndex, typename OtherValue>
    requires requires(ParametricTable<OtherIndex, OtherValue> const& table) {
        Base::convert(table);
    }
    [[nodiscard]] static std::expected<ParametricFunction, StarException>
    convert(ParametricFunction<OtherIndex, OtherValue> const& source) {
        auto base = Base::convert(source);
        if (!base)
            return std::unexpected(std::move(base.error()));
        return ParametricFunction(std::move(*base), source.interpolation_mode(),
                                  source.bound_mode());
    }

    InterpolationMode interpolation_mode() const {
        return interpolationMode_;
    }
    void set_interpolation_mode(InterpolationMode mode) {
        interpolationMode_ = mode;
    }
    BoundMode bound_mode() const {
        return boundMode_;
    }
    void set_bound_mode(BoundMode mode) {
        boundMode_ = mode;
    }

    [[nodiscard]] std::expected<Value, StarException> interpolate(Index const& index) const
    requires parametric_detail::interpolatable<Index, Value>
    {
        if (Base::empty())
            return Value();
        switch (interpolationMode_) {
            case InterpolationMode::HalfStep:
                return parametric_interpolate2(Base::indexes(), Base::values(), index,
                                               StepWeightOperator<Index>(), boundMode_);
            case InterpolationMode::Linear:
                return parametric_interpolate2(Base::indexes(), Base::values(), index,
                                               LinearWeightOperator<Index>(), boundMode_);
            case InterpolationMode::Cubic:
                return parametric_interpolate4(Base::indexes(), Base::values(), index,
                                               Cubic4WeightOperator<Index>(true), boundMode_);
        }
        return std::unexpected(
            MathException("Unsupported interpolation type in ParametricFunction::interpolate"));
    }

    [[nodiscard]] std::expected<Value, StarException> operator()(Index const& index) const
    requires parametric_detail::interpolatable<Index, Value>
    {
        return interpolate(index);
    }
private:
    ParametricFunction(Base&& table, InterpolationMode interpolationMode, BoundMode boundMode)
        : Base(std::move(table)),
          interpolationMode_(interpolationMode),
          boundMode_(boundMode) {}

    InterpolationMode interpolationMode_ = InterpolationMode::Linear;
    BoundMode boundMode_ = BoundMode::Clamp;
};

}  // namespace Star

export module star.parametric_function;

export namespace Star {
using ::Star::ParametricTable;
using ::Star::ParametricFunction;
}  // namespace Star
