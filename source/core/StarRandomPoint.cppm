module;
import std;
import star.format;
import star.list;

import star.random;
import star.poly;
import star.math_common;
import star.ttl_cache;
import star.static_random;
import star.vector;
import star.rect;
namespace Star {

namespace random_point_detail {
template <typename Value, typename Result>
struct CallbackResult : std::bool_constant<std::is_constructible_v<Value, Result>> {
    static constexpr bool CHECKED = false;
};

template <typename Value, typename Result>
struct CallbackResult<Value, std::expected<Result, StarException>>
    : std::bool_constant<std::is_constructible_v<Value, std::add_rvalue_reference_t<Result>>> {
    static constexpr bool CHECKED = true;
};
}  // namespace random_point_detail

template <typename Callback, typename Value>
concept point_callback =
    std::invocable<Callback&, RandomSource&> &&
    random_point_detail::CallbackResult<Value,
                                        std::invoke_result_t<Callback&, RandomSource&>>::value;

// A deterministic grid-cell field, not exact polygon clipping: all points from
// every intersecting cell are returned, in x/y/point order. Callbacks must be
// deterministic in their use of the per-cell RandomSource.
// The cache keeps the existing sliding 10s TTL with +/-1s random smear and no
// arbitrary capacity limit. Each generate removes expired cells before lookup;
// revisiting an evicted cell re-executes its callback (including side effects).
// Coordinate types match the fast-math-safe finite classifier (float/double).
template <typename PointData, finite_classifiable DataType = float>
requires std::is_constructible_v<PointData, PointData const&>
class Random2dPointGenerator {
public:
    using Poly = Star::Polygon<DataType>;
    using Point = Star::Vector<DataType, 2>;
    using Rect = Star::Rect<DataType>;
    using Sector = Star::Vector<std::int64_t, 2>;
    using PointSet = List<std::pair<Point, PointData>>;
    Random2dPointGenerator(RandomService& random, std::uint64_t seed, float cellSize,
                           Vec2I const& densityRange);

    // Immutable configuration is validated once. Invalid configuration is reported
    // here before arithmetic, cache mutation, random draws or callback invocation.
    template <typename PointCallback>
    requires point_callback<PointCallback, PointData>
    [[nodiscard]] std::expected<PointSet, StarException> generate(Poly const& area,
                                                                  PointCallback&& callback) {
        PointSet result;
        if (auto generated = generate_into(result, area, std::forward<PointCallback>(callback));
            !generated)
            return std::unexpected(std::move(generated.error()));
        return result;
    }

    // Replace the output, retaining its capacity. A failed query leaves no partial cells.
    template <typename PointCallback>
    requires point_callback<PointCallback, PointData>
    [[nodiscard]] std::expected<void, StarException>
    generate_into(PointSet& result, Poly const& area, PointCallback&& callback);
private:
    HashTtlCache<Sector, PointSet> cache_;

    std::uint64_t seed_;
    float cellSize_;
    Vec2I densityRange_;
    bool cellSizeValid_;
    bool densityRangeValid_;
};

template <typename PointData, finite_classifiable DataType>
requires std::is_constructible_v<PointData, PointData const&>
inline Random2dPointGenerator<PointData, DataType>::Random2dPointGenerator(
    RandomService& random, std::uint64_t seed, float cellSize, Vec2I const& densityRange)
    : cache_(random),
      seed_(seed),
      cellSize_(cellSize),
      densityRange_(densityRange),
      cellSizeValid_(is_finite(cellSize) && cellSize > 0),
      densityRangeValid_(densityRange[0] >= 0 && densityRange[1] >= densityRange[0]) {}

template <typename PointData, finite_classifiable DataType>
requires std::is_constructible_v<PointData, PointData const&>
template <typename PointCallback>
requires point_callback<PointCallback, PointData>
auto Random2dPointGenerator<PointData, DataType>::generate_into(PointSet& result, Poly const& area,
                                                                PointCallback&& callback)
    -> std::expected<void, StarException> {
    result.clear();
    if (!cellSizeValid_)
        return std::unexpected(
            StarException("Point generator cell size must be finite and positive"));
    if (!densityRangeValid_)
        return std::unexpected(
            StarException("Point generator density must be ordered and nonnegative"));
    for (auto const& vertex : area.vertices()) {
        auto finite = classify_finite(vertex[0], vertex[1]);
        if (!finite[0] || !finite[1])
            return std::unexpected(
                StarException("Point generator area coordinates must be finite"));
    }
    if (area.empty()) {
        cache_.cleanup();
        return {};
    }

    auto bound = area.bounding_box();
    auto sectorCoordinate = [&](DataType coordinate,
                                bool upper) -> std::expected<std::int64_t, StarException> {
        auto quotient = coordinate / cellSize_;
        if (!is_finite(quotient))
            return std::unexpected(StarException("Point generator sector coordinate overflow"));
        auto rounded = upper ? std::ceil(quotient) : std::floor(quotient);
        // The positive int64 endpoint rounds to 2^63 in floating point, so the
        // upper check must be exclusive, not a comparison to converted INT64_MAX.
        if (rounded < -0x1p63 || rounded >= 0x1p63)
            return std::unexpected(
                StarException("Point generator sector coordinate is outside int64 range"));
        return static_cast<std::int64_t>(rounded);
    };
    auto xMin = sectorCoordinate(bound.x_min(), false);
    auto yMin = sectorCoordinate(bound.y_min(), false);
    auto xMax = sectorCoordinate(bound.x_max(), true);
    auto yMax = sectorCoordinate(bound.y_max(), true);
    if (!xMin)
        return std::unexpected(std::move(xMin.error()));
    if (!yMin)
        return std::unexpected(std::move(yMin.error()));
    if (!xMax)
        return std::unexpected(std::move(xMax.error()));
    if (!yMax)
        return std::unexpected(std::move(yMax.error()));

    auto sectorExtent = [](std::int64_t lower,
                           std::int64_t upper) -> std::expected<std::size_t, StarException> {
        auto difference = static_cast<std::uint64_t>(upper) - static_cast<std::uint64_t>(lower);
        if (upper < lower || difference >= std::numeric_limits<std::size_t>::max())
            return std::unexpected(StarException("Point generator sector extent overflow"));
        return static_cast<std::size_t>(difference) + 1;
    };
    auto width = sectorExtent(*xMin, *xMax);
    auto height = sectorExtent(*yMin, *yMax);
    if (!width)
        return std::unexpected(std::move(width.error()));
    if (!height)
        return std::unexpected(std::move(height.error()));
    if (*width > std::numeric_limits<std::size_t>::max() / *height)
        return std::unexpected(StarException("Point generator sector count overflow"));
    auto sectorCount = *width * *height;
    auto maxDensity = static_cast<std::size_t>(densityRange_[1]);
    if (maxDensity > result.max_size() ||
        (maxDensity && sectorCount > result.max_size() / maxDensity))
        return std::unexpected(StarException("Point generator point reserve overflow"));

    // Check extrema before narrowing or multiplying in the coordinate type.
    // Long double has ample range for int64 * finite float on supported targets.
    auto validAxis = [&](std::int64_t lower, std::int64_t upper) {
        auto minimum = static_cast<long double>(static_cast<DataType>(lower)) * cellSize_;
        auto maximum = (static_cast<long double>(static_cast<DataType>(upper)) + 1) * cellSize_;
        auto limit = static_cast<long double>(std::numeric_limits<DataType>::max());
        if (minimum < -limit || maximum > limit)
            return false;
        auto origin = static_cast<DataType>(upper) * cellSize_;
        return static_cast<long double>(origin) + cellSize_ <= limit;
    };
    if (!validAxis(*xMin, *xMax) || !validAxis(*yMin, *yMax))
        return std::unexpected(StarException("Point generator cell coordinate overflow"));

    // Eager reservation avoids growth for small dense queries. A thin diagonal can
    // intersect O(n) cells inside an O(n²) box: never speculate unbounded storage.
    constexpr std::size_t EAGER_RESERVE_BYTES = 4096;
    auto maximumPoints = sectorCount * maxDensity;
    if (maximumPoints <= EAGER_RESERVE_BYTES / sizeof(typename PointSet::value_type))
        result.reserve(maximumPoints);
    cache_.cleanup();
    // Break before incrementing inclusive endpoints, including INT64_MAX.
    for (std::int64_t x = *xMin;;) {
        for (std::int64_t y = *yMin;;) {
            auto sector = Rect::with_size({static_cast<DataType>(x) * cellSize_,
                                           static_cast<DataType>(y) * cellSize_},
                                          Point::filled(cellSize_));
            if (area.intersects_rect(sector)) {
                auto points =
                    cache_.get(Sector(x, y),
                               [&](Sector const&) -> std::expected<PointSet, StarException> {
                                   PointSet sectorPoints;
                                   RandomSource sectorRandom(static_random_u64(seed_, x, y));
                                   auto count =
                                       sectorRandom.uniform_int(densityRange_[0], densityRange_[1]);
                                   if (!count)
                                       return std::unexpected(std::move(count.error()));
                                   sectorPoints.reserve(static_cast<std::size_t>(*count));
                                   for (std::int64_t i = 0; i < *count; ++i) {
                                       // Pinned native order: x, y, then the callback on the same stream.
                                       auto xOffset =
                                           static_cast<DataType>(sectorRandom.uniform_double());
                                       auto yOffset =
                                           static_cast<DataType>(sectorRandom.uniform_double());
                                       auto point = Point(x + xOffset, y + yOffset) * cellSize_;
                                       if constexpr (random_point_detail::CallbackResult<
                                                         PointData, std::invoke_result_t<
                                                                        PointCallback&,
                                                                        RandomSource&>>::CHECKED) {
                                           auto data = std::invoke(callback, sectorRandom);
                                           if (!data)
                                               return std::unexpected(std::move(data.error()));
                                           sectorPoints.emplace_back(point, std::move(*data));
                                       } else {
                                           sectorPoints.emplace_back(point,
                                                                     std::invoke(callback,
                                                                                 sectorRandom));
                                       }
                                   }
                                   return sectorPoints;
                               });
                if (!points) {
                    result.clear();
                    return std::unexpected(std::move(points.error()));
                }
                result.append_range(std::as_const(points->get()));
            }
            if (y == *yMax)
                break;
            ++y;
        }
        if (x == *xMax)
            break;
        ++x;
    }
    return {};
}

}  // namespace Star

export module star.random_point;

export namespace Star {
using ::Star::point_callback;
using ::Star::Random2dPointGenerator;
}  // namespace Star
