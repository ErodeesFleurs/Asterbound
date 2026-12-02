module;
import std;
import star.format;
import star.list;

import star.multi_array;
import star.interpolation;
import star.multi_array_interpolator;

import star.array;
import star.math_common;
namespace Star {

template <typename Op, typename Point, typename Reference>
concept multi_table_evaluator =
    requires(Op& op, Point& point, Reference element) { element = std::invoke(op, point); };

template <typename Range>
concept multi_table_ordered_range =
    requires(typename Range::value_type const& left, typename Range::value_type const& right) {
        (left < right) ? true : false;
    };

// Provides a method for storing, retrieving, and interpolating uneven
// n-variate data.  Access times involve a binary search over the domain of
// each dimension, so is O(log(n)*m) where n is the size of the largest
// dimension, and m is tableRank.
template <typename ElementT, typename PositionT, std::size_t tableRank>
requires(tableRank > 0)
class MultiTable {
public:
    using Element = ElementT;
    using Position = PositionT;
    static constexpr std::size_t RANK = tableRank;

    using MultiArray = Star::MultiArray<ElementT, tableRank>;

    using Interpolator2 = Star::MultiArrayInterpolator2<MultiArray, Position>;
    using Interpolator4 = Star::MultiArrayInterpolator4<MultiArray, Position>;
    using PiecewiseInterpolator = Star::MultiArrayPiecewiseInterpolator<MultiArray, Position>;

    using PositionArray = Array<Position, RANK>;
    using SizeArray = typename MultiArray::SizeArray;
    using IndexArray = typename MultiArray::IndexArray;
    using Range = List<Position>;
    using RangeArray = Array<Range, RANK>;

    MultiTable() = default;
    MultiTable(MultiTable const&) = default;
    MultiTable& operator=(MultiTable const&) = default;

    MultiTable(MultiTable&&) = default;

    MultiTable&
    operator=(MultiTable&& other) noexcept(std::is_nothrow_move_assignable_v<RangeArray> &&
                                           std::is_nothrow_move_assignable_v<MultiArray>) {
        if (this != std::addressof(other)) {
            ranges_ = std::move(other.ranges_);
            array_ = std::move(other.array_);
            interpolationMode_ = other.interpolationMode_;
            boundMode_ = other.boundMode_;
        }
        return *this;
    }

    // Axes are nondecreasing: duplicates and empty ranges are supported.
    // Validate before changing either the axes or the coordinate-preserving grid.
    [[nodiscard]] std::expected<void, StarException> set_range(std::size_t dim, Range range)
    requires(multi_table_ordered_range<Range> &&
             requires(MultiArray& array, SizeArray const& shape, Range& target, Range&& source) {
                 array.resize(shape);
                 target = std::move(source);
             })
    {
        if (dim >= RANK)
            return std::unexpected(MathException("MultiTable range dimension is out of bounds"));
        if (!std::is_sorted(range.begin(), range.end()))
            return std::unexpected(MathException("MultiTable ranges must be nondecreasing"));
        SizeArray sizes = array_.extents();
        sizes[dim] = range.size();
        auto resized = array_.resize(sizes);
        if (!resized)
            return std::unexpected(std::move(resized.error()));
        ranges_[dim] = std::move(range);
        return {};
    }

    [[nodiscard]] std::expected<void, StarException> set_ranges(RangeArray ranges)
    requires(multi_table_ordered_range<Range> &&
             requires(MultiArray& array, SizeArray const& shape, RangeArray& target,
                      RangeArray&& source) {
                 array.resize(shape);
                 target = std::move(source);
             })
    {
        SizeArray sizes;
        for (std::size_t dim = 0; dim < RANK; ++dim) {
            if (!std::is_sorted(ranges[dim].begin(), ranges[dim].end()))
                return std::unexpected(MathException("MultiTable ranges must be nondecreasing"));
            sizes[dim] = ranges[dim].size();
        }
        auto resized = array_.resize(sizes);
        if (!resized)
            return std::unexpected(std::move(resized.error()));
        ranges_ = std::move(ranges);
        return {};
    }

    // Adopt an already populated grid without allocating another one.
    [[nodiscard]] std::expected<void, StarException> assign(RangeArray ranges, MultiArray data)
    requires(multi_table_ordered_range<Range> &&
             requires(RangeArray& targetRanges, RangeArray&& sourceRanges, MultiArray& targetData,
                      MultiArray&& sourceData) {
                 targetRanges = std::move(sourceRanges);
                 targetData = std::move(sourceData);
             })
    {
        for (std::size_t dim = 0; dim < RANK; ++dim) {
            if (!std::is_sorted(ranges[dim].begin(), ranges[dim].end()))
                return std::unexpected(MathException("MultiTable ranges must be nondecreasing"));
            if (ranges[dim].size() != data.extent(dim))
                return std::unexpected(
                    MathException("MultiTable ranges do not match the data extents"));
        }
        ranges_ = std::move(ranges);
        array_ = std::move(data);
        return {};
    }

    void clear() {
        for (auto& range : ranges_)
            range.clear();
        array_.clear();
    }

    [[nodiscard]] std::expected<void, StarException> set(IndexArray const& index, Element element)
    requires requires(MultiArray& array, Element&& value) { array.set(index, std::move(value)); }
    {
        return array_.set(index, std::move(element));
    }

    typename MultiArray::Storage::reference operator[](IndexArray const& index) {
        return array_(index);
    }

    typename MultiArray::Storage::const_reference operator[](IndexArray const& index) const {
        return array_(index);
    }

    [[nodiscard]] auto at(IndexArray const& index) &
    requires requires(MultiArray& array) { array.at(index); }
    {
        return array_.at(index);
    }

    [[nodiscard]] auto at(IndexArray const& index) const&
    requires requires(MultiArray const& array) { array.at(index); }
    {
        return array_.at(index);
    }

    void at(IndexArray const&) && = delete;
    void at(IndexArray const&) const&& = delete;

    MultiArray const& array() const& {
        return array_;
    }
    MultiArray const& array() const&& = delete;

    auto view() &
    requires requires(MultiArray& array) { array.view(); }
    {
        return array_.view();
    }
    auto view() const&
    requires requires(MultiArray const& array) { array.view(); }
    {
        return array_.view();
    }
    void view() && = delete;
    void view() const&& = delete;

    auto elements() &
    requires requires(MultiArray& array) { array.elements(); }
    {
        return array_.elements();
    }
    auto elements() const&
    requires requires(MultiArray const& array) { array.elements(); }
    {
        return array_.elements();
    }
    void elements() && = delete;
    void elements() const&& = delete;

    InterpolationMode interpolation_mode() const {
        return interpolationMode_;
    }

    void set_interpolation_mode(InterpolationMode interpolationMode) {
        interpolationMode_ = interpolationMode;
    }

    BoundMode bound_mode() const {
        return boundMode_;
    }

    void set_bound_mode(BoundMode boundMode) {
        boundMode_ = boundMode;
    }

    [[nodiscard]] std::expected<Element, StarException>
    interpolate(PositionArray const& coord) const
    requires requires(Interpolator2 const& linear, Interpolator4 const& cubic,
                      PiecewiseInterpolator const& piecewise, MultiArray const& array) {
        linear.interpolate(array, coord);
        cubic.interpolate(array, coord);
        piecewise.interpolate(array, coord);
    }
    {
        for (std::size_t dim = 0; dim < RANK; ++dim) {
            if (ranges_[dim].empty() || array_.extent(dim) == 0)
                return std::unexpected(
                    MathException("Cannot interpolate a MultiTable with an empty axis"));
        }

        if (interpolationMode_ == InterpolationMode::HalfStep) {
            PiecewiseInterpolator piecewiseInterpolator(StepWeightOperator<Position>(), boundMode_);
            return piecewiseInterpolator.interpolate(array_, to_index_space_(coord));

        } else if (interpolationMode_ == InterpolationMode::Linear) {
            Interpolator2 interpolator2(LinearWeightOperator<Position>(), boundMode_);
            return interpolator2.interpolate(array_, to_index_space_(coord));

        } else if (interpolationMode_ == InterpolationMode::Cubic) {
            // MultiTable uses cubic weights with linear extrapolation (not
            // configurable atm)
            Interpolator4 interpolator4(Cubic4WeightOperator<Position>(true), boundMode_);
            return interpolator4.interpolate(array_, to_index_space_(coord));

        } else {
            return std::unexpected(
                MathException("Unsupported interpolation type in MultiTable::interpolate"));
        }
    }

    // Synonym for interpolate
    [[nodiscard]] std::expected<Element, StarException> operator()(PositionArray const& coord) const
    requires requires { interpolate(coord); }
    {
        return interpolate(coord);
    }

    // op should take a PositionArray parameter and return an element.
    template <typename OpType>
    requires(
        multi_table_evaluator<OpType, PositionArray, typename MultiArray::Storage::reference> &&
        std::is_default_constructible_v<PositionArray> &&
        requires(Position& target, typename Range::reference source) { target = source; })
    void eval(OpType&& op) {
        array_.for_each([&](IndexArray const& index, auto&& element) {
            PositionArray point;
            for (std::size_t dim = 0; dim < RANK; ++dim)
                point[dim] = ranges_[dim][index[dim]];
            element = std::invoke(op, point);
        });
    }
private:
    PositionArray to_index_space_(PositionArray const& coord) const {
        PositionArray indexCoord;
        for (std::size_t i = 0; i < RANK; ++i)
            indexCoord[i] =
                inverse_linear_interpolate_lower(ranges_[i].begin(), ranges_[i].end(), coord[i]);
        return indexCoord;
    }

    RangeArray ranges_;
    MultiArray array_;
    InterpolationMode interpolationMode_ = InterpolationMode::Linear;
    BoundMode boundMode_ = BoundMode::Clamp;
};

using MultiTable2F = MultiTable<float, float, 2>;
using MultiTable2D = MultiTable<double, double, 2>;

using MultiTable3F = MultiTable<float, float, 3>;
using MultiTable3D = MultiTable<double, double, 3>;

using MultiTable4F = MultiTable<float, float, 4>;
using MultiTable4D = MultiTable<double, double, 4>;
}  // namespace Star

export module star.multi_table;

export namespace Star {
using ::Star::multi_table_evaluator;
using ::Star::multi_table_ordered_range;
using ::Star::MultiTable;
using ::Star::MultiTable2F;
using ::Star::MultiTable2D;
using ::Star::MultiTable3F;
using ::Star::MultiTable3D;
using ::Star::MultiTable4F;
using ::Star::MultiTable4D;
}  // namespace Star
