module;

import std;
import star.format;
import star.list;
import star.rect;
import star.vector;

import star.math_common;
namespace Star {

// Scalar and RGB are the two point-kernel instantiations provided by this module.
struct ScalarLightTraits {
    using Value = float;

    static float subtract(float value, float drop) {
        return std::max(value - drop, 0.0f);
    }
    static float max_intensity(float value) {
        return value;
    }
    static float max(float left, float right) {
        return std::max(left, right);
    }
};

struct ColoredLightTraits {
    using Value = Vec3F;

    static Vec3F subtract(Vec3F value, float drop);
    static void limit(Vec3F& color, float peak, float maximum) {
        if (peak > maximum) {
            double scale = static_cast<double>(maximum) / peak;
            for (auto& channel : color)
                channel = static_cast<float>(channel * scale);
        }
    }
    static float max_intensity(Vec3F const& value) {
        return value.max();
    }
    static Vec3F max(Vec3F const& left, Vec3F const& right) {
        return vmax(left, right);
    }
};

template <typename Traits>
concept light_traits =
    std::same_as<Traits, ScalarLightTraits> || std::same_as<Traits, ColoredLightTraits>;

// Only validated parameter sets can be applied. The direct array API and both
// JSON calculators consequently share the same range and conversion rules.
class LightParameters {
public:
    struct Source {
        float air = 1.0f;
        // Absent preserves uncapped source colors and the legacy unit reach.
        std::optional<float> maxValue;

        bool operator==(Source const&) const = default;
    };
    Source const& source(bool spread) const {
        return spread ? spread_ : point_;
    }

    [[nodiscard]] static std::expected<LightParameters, StarException>
    create(std::int64_t passes, float spreadAir, float spreadObstacle, float pointAir,
           float pointObstacle, float boost, bool additive, std::optional<float> pointMaxValue = {},
           std::optional<float> spreadMaxValue = {});
    bool operator==(LightParameters const&) const = default;
private:
    template <light_traits>
    friend class CellularLightArray;
    LightParameters() = default;
    unsigned spreadPasses_ = 0;
    Source spread_;
    float spreadMaxObstacle_ = 1.0f;
    Source point_;
    float pointMaxObstacle_ = 1.0f;
    float spreadDropAir_ = 1.0f;
    float spreadDropObstacle_ = 1.0f;
    float spreadDropAirDiag_ = std::numbers::sqrt2;
    float spreadDropObstacleDiag_ = std::numbers::sqrt2;
    float pointObstacleBoost_ = 0.0f;
    bool pointAdditive_ = false;
    std::size_t spreadBorder_ = 1;
    std::size_t border_ = 1;
};

template <light_traits LightTraits>
class CellularLightArray {
public:
    using LightValue = typename LightTraits::Value;

    CellularLightArray() = default;
    CellularLightArray(CellularLightArray&&) noexcept = default;
    CellularLightArray& operator=(CellularLightArray&&) noexcept = default;

    struct Cell {
        LightValue light;
        bool obstacle;
    };

    struct SpreadLight {
        Vec2F position;
        LightValue value;
    };

    struct PointLight {
        Vec2F position;
        LightValue value;
        float beam;
        float beamAngle;
        float beamAmbience;
        bool asSpread;
    };

    void set_parameters(LightParameters const& parameters) {
        parameters_ = parameters;
    }

    // The border around the target lighting array where initial lighting / light
    // source data is required.  Based on parameters.
    std::size_t border_cells() const {
        return parameters_.border_;
    }

    // Retain capacity across shape changes. A rejected size leaves the current frame intact.
    [[nodiscard]] std::expected<void, StarException> begin(std::size_t width, std::size_t height);

    // Position is in index space, spread lights will have no effect if they are
    // outside of the array.  Integer points are assumed to be on the corners of
    // the grid (not the center)
    void add_spread_light(SpreadLight spreadLight);
    void add_point_light(PointLight pointLight);

    // Directly set the lighting values for this position.
    void set_light(std::size_t x, std::size_t y, LightValue const& light);

    // Get current light value.  Call after calling calculate() to pull final
    // data out.
    LightValue get_light(std::size_t x, std::size_t y) const;

    // Set obstacle values for this position
    void set_obstacle(std::size_t x, std::size_t y, bool obstacle);
    bool get_obstacle(std::size_t x, std::size_t y) const;

    Cell const& cell(std::size_t x, std::size_t y) const;
    Cell& cell(std::size_t x, std::size_t y);

    Cell const& cell_at_index(std::size_t index) const;
    Cell& cell_at_index(std::size_t index);

    // Calculate within the half-open rectangle clipped to the grid. Supply
    // initial light and obstacle data for its ambient border as well.
    void calculate(std::size_t xMin, std::size_t yMin, std::size_t xMax, std::size_t yMax);
private:
    static bool limit_source_(LightValue& value, float maximum) {
        if (maximum == 0)
            return false;
        if constexpr (std::same_as<LightTraits, ScalarLightTraits>) {
            if (!is_finite(value))
                return false;
            value = std::min(value, maximum);
        } else {
            if (!std::ranges::all_of(classify_finite(value[0], value[1], value[2]),
                                     std::identity{}))
                return false;
            ColoredLightTraits::limit(value, value.max(), maximum);
        }
        return true;
    }

    // Set 4 points based on interpolated light position and free space
    // attenuation.
    void set_spread_lighting_points_();

    // Spreads light out in an octagonal based cellular automata
    void calculate_light_spread_(std::size_t xMin, std::size_t yMin, std::size_t xMax,
                                 std::size_t yMax);

    friend class CellularLightingCalculator;
    // Classify rays against the whole query once, before clipping independent
    // destinations to work tiles. Splitting a footprint must not change its math.
    struct PointPlan {
        PointLight source;
        RectI bounds;
        Vec2F beamDirection;
        float maxIntensity;
        float perBlockAir;
        float obstacleRange;
        bool beamed;
        bool interior;
        bool traceObstacles;
    };
    std::optional<PointPlan> plan_point_(PointLight const& light, RectI const& query,
                                         std::optional<bool>& hasObstacles) const;
    void apply_point_(PointPlan const& plan, RectI const& bounds,
                      std::span<std::uint8_t const> obstacles);
    void calculate_point_lighting_(std::size_t xMin, std::size_t yMin, std::size_t xMax,
                                   std::size_t yMax);

    std::size_t width_ = 0;
    std::size_t height_ = 0;
    std::vector<Cell> cells_;
    List<SpreadLight> spreadLights_;
    List<PointLight> pointLights_;
    LightParameters parameters_;
};

using ColoredCellularLightArray = CellularLightArray<ColoredLightTraits>;
using ScalarCellularLightArray = CellularLightArray<ScalarLightTraits>;

inline Vec3F ColoredLightTraits::subtract(Vec3F c, float drop) {
    float max = std::max(std::max(c[0], c[1]), c[2]);
    if (max <= 0.0f)
        return c;

    for (std::size_t i = 0; i < 3; ++i) {
        float proportionalDrop = (drop * c[i]) / max;
        if (c[i] > proportionalDrop)
            c[i] -= proportionalDrop;
        else
            c[i] = 0;
    }
    return c;
}

inline std::expected<LightParameters, StarException>
LightParameters::create(std::int64_t passes, float spreadAir, float spreadObstacle, float pointAir,
                        float pointObstacle, float boost, bool additive,
                        std::optional<float> pointMaxValue, std::optional<float> spreadMaxValue) {
    if (!std::in_range<unsigned>(passes))
        return std::unexpected(
            StarException("Light spread passes must be representable as unsigned"));
    auto finite = classify_finite(spreadAir, spreadObstacle, pointAir, pointObstacle, boost);
    if (!std::ranges::all_of(finite, std::identity{}) || spreadAir <= 0 || spreadObstacle <= 0 ||
        pointAir <= 0 || pointObstacle <= 0 || boost < 0)
        return std::unexpected(StarException(
            "Lighting requires finite positive distances and a finite nonnegative obstacle boost"));

    float point = pointMaxValue.value_or(1.0f);
    float spread = spreadMaxValue.value_or(1.0f);
    if (!is_finite(point) || !is_finite(spread) || point < 0 || spread < 0)
        return std::unexpected(StarException("Light source limits must be finite and nonnegative"));

    double spreadReach = double(spreadAir) * spread;
    double pointReach = double(pointAir) * point;
    // The ray component of PointAsSpread attenuates over spread air distance.
    if (additive)
        pointReach = std::max(pointReach, double(spreadAir) * point);
    // A coordinate-sized but unbounded halo would allocate a quadratic grid.
    constexpr double MAX_SOURCE_REACH = 1024;
    if ((pointMaxValue && pointReach > MAX_SOURCE_REACH) ||
        (spreadMaxValue && spreadReach > MAX_SOURCE_REACH))
        return std::unexpected(StarException("Configured light source reach exceeds 1024 tiles"));
    double border = std::ceil(std::max(spreadReach, pointReach));
    if (border > std::numeric_limits<int>::max())
        return std::unexpected(StarException("Light border exceeds the coordinate range"));

    LightParameters result;
    result.spreadPasses_ = static_cast<unsigned>(passes);
    result.spread_ = {spreadAir, spreadMaxValue};
    result.spreadMaxObstacle_ = spreadObstacle;
    result.point_ = {pointAir, pointMaxValue};
    result.pointMaxObstacle_ = pointObstacle;
    result.spreadDropAir_ = 1.0f / spreadAir;
    result.spreadDropObstacle_ = 1.0f / spreadObstacle;
    result.spreadDropAirDiag_ = result.spreadDropAir_ * std::numbers::sqrt2;
    result.spreadDropObstacleDiag_ = result.spreadDropObstacle_ * std::numbers::sqrt2;
    float pointDropAir = 1.0f / pointAir;
    float pointDropObstacle = 1.0f / pointObstacle;
    if (!std::ranges::all_of(classify_finite(result.spreadDropAirDiag_,
                                             result.spreadDropObstacleDiag_, pointDropAir,
                                             pointDropObstacle),
                             std::identity{}))
        return std::unexpected(StarException("Light attenuation exceeds the floating-point range"));
    result.pointObstacleBoost_ = boost;
    result.pointAdditive_ = additive;
    result.spreadBorder_ = static_cast<std::size_t>(std::ceil(spreadReach));
    result.border_ = static_cast<std::size_t>(border);
    return result;
}

template <light_traits LightTraits>
std::expected<void, StarException> CellularLightArray<LightTraits>::begin(std::size_t width,
                                                                          std::size_t height) {
    if (!width || !height || !std::in_range<int>(width) || !std::in_range<int>(height) ||
        width > cells_.max_size() / height)
        return std::unexpected(StarException("Invalid cellular lighting dimensions"));

    cells_.assign(width * height, Cell{});
    width_ = width;
    height_ = height;
    spreadLights_.clear();
    pointLights_.clear();
    return {};
}

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::add_spread_light(SpreadLight spreadLight) {
    if (auto cap = parameters_.spread_.maxValue; cap && !limit_source_(spreadLight.value, *cap))
        return;
    spreadLights_.push_back(spreadLight);
}

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::add_point_light(PointLight pointLight) {
    if (auto cap = parameters_.point_.maxValue; cap && !limit_source_(pointLight.value, *cap))
        return;
    pointLights_.push_back(pointLight);
}

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::set_light(std::size_t x, std::size_t y,
                                                LightValue const& lightValue) {
    cell(x, y).light = lightValue;
}

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::set_obstacle(std::size_t x, std::size_t y, bool obstacle) {
    cell(x, y).obstacle = obstacle;
}

template <light_traits LightTraits>
auto CellularLightArray<LightTraits>::get_light(std::size_t x, std::size_t y) const -> LightValue {
    return cell(x, y).light;
}

template <light_traits LightTraits>
bool CellularLightArray<LightTraits>::get_obstacle(std::size_t x, std::size_t y) const {
    return cell(x, y).obstacle;
}

template <light_traits LightTraits>
auto CellularLightArray<LightTraits>::cell(std::size_t x, std::size_t y) const -> Cell const& {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((x < width_ && y < height_));
    }
    return cells_[x * height_ + y];
}

template <light_traits LightTraits>
auto CellularLightArray<LightTraits>::cell(std::size_t x, std::size_t y) -> Cell& {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((x < width_ && y < height_));
    }
    return cells_[x * height_ + y];
}

template <light_traits LightTraits>
auto CellularLightArray<LightTraits>::cell_at_index(std::size_t index) const -> Cell const& {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((index < width_ * height_));
    }
    return cells_[index];
}

template <light_traits LightTraits>
auto CellularLightArray<LightTraits>::cell_at_index(std::size_t index) -> Cell& {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((index < width_ * height_));
    }
    return cells_[index];
}

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::calculate(std::size_t xMin, std::size_t yMin,
                                                std::size_t xMax, std::size_t yMax) {
    xMax = std::min(xMax, width_);
    yMax = std::min(yMax, height_);
    if (cells_.empty() || xMin >= xMax || yMin >= yMax)
        return;
    set_spread_lighting_points_();
    calculate_light_spread_(xMin, yMin, xMax, yMax);
    calculate_point_lighting_(xMin, yMin, xMax, yMax);
}

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::set_spread_lighting_points_() {
    for (SpreadLight const& light : spreadLights_) {
        // Retain the original float subtraction/floor near half-cell boundaries.
        // Check the bounded footprint before converting to int (including remote sources).
        auto const& position = light.position;
        auto finite = classify_finite(position[0], position[1]);
        if (!finite[0] || !finite[1])
            continue;
        float baseX = std::floor(position[0] - 0.5f);
        float baseY = std::floor(position[1] - 0.5f);
        if (baseX < -1 || baseY < -1 || static_cast<double>(baseX) >= width_ ||
            static_cast<double>(baseY) >= height_)
            continue;
        int minX = static_cast<int>(baseX);
        int minY = static_cast<int>(baseY);
        float xDist = position[0] - minX - 0.5f;
        float yDist = position[1] - minY - 0.5f;
        int nearestX = static_cast<int>(std::floor(position[0]));
        int nearestY = static_cast<int>(std::floor(position[1]));
        auto inside = [&](int x, int y) {
            return static_cast<unsigned>(x) < width_ && static_cast<unsigned>(y) < height_;
        };
        float attenuation = inside(nearestX, nearestY) && get_obstacle(nearestX, nearestY)
                                ? parameters_.spreadDropObstacle_
                                : parameters_.spreadDropAir_;
        auto seed = [&](int x, int y, float xWeight, float yWeight) {
            if (inside(x, y)) {
                auto& dest = cell(x, y).light;
                dest = LightTraits::max(dest, LightTraits::subtract(light.value,
                                                                    attenuation * (2.0f - xWeight -
                                                                                   yWeight)));
            }
        };
        seed(minX, minY, 1.0f - xDist, 1.0f - yDist);
        seed(minX, minY + 1, 1.0f - xDist, yDist);
        seed(minX + 1, minY, xDist, 1.0f - yDist);
        seed(minX + 1, minY + 1, xDist, yDist);
    }
}

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::calculate_light_spread_(std::size_t xMin, std::size_t yMin,
                                                              std::size_t xMax, std::size_t yMax) {
    if (!parameters_.spreadPasses_)
        return;
    auto border = parameters_.spreadBorder_;
    xMin -= std::min(xMin, border);
    yMin -= std::min(yMin, border);
    xMax += std::min(width_ - xMax, border);
    yMax += std::min(height_ - yMax, border);
    if (xMax - xMin < 3 || yMax - yMin < 3)
        return;

    float air = parameters_.spreadDropAir_;
    float obstacle = parameters_.spreadDropObstacle_;
    float airDiag = parameters_.spreadDropAirDiag_;
    float obstacleDiag = parameters_.spreadDropObstacleDiag_;
    auto propagate = [=](Cell const& source, Cell& straightA, Cell& straightB, Cell& diagonalA,
                         Cell& diagonalB) {
        float straightDrop = source.obstacle ? obstacle : air;
        float diagonalDrop = source.obstacle ? obstacleDiag : airDiag;
        auto combine = [&](LightValue const& straight, LightValue const& diagonal) {
            straightA.light = LightTraits::max(straight, straightA.light);
            straightB.light = LightTraits::max(straight, straightB.light);
            diagonalA.light = LightTraits::max(diagonal, diagonalA.light);
            diagonalB.light = LightTraits::max(diagonal, diagonalB.light);
        };
        if constexpr (std::same_as<LightTraits, ScalarLightTraits>) {
            combine(source.light - straightDrop, source.light - diagonalDrop);
        } else {
            auto const& color = source.light;
            float peak = std::max(color[0], std::max(color[1], color[2]));
            if (peak <= 0.0f)
                return;
            // Spread divides first, then subtracts channel * drop. Point subtraction
            // multiplies first and clamps at zero; those are not interchangeable.
            auto candidate = [&](float drop) {
                drop /= peak;
                return Vec3F(color[0] - color[0] * drop, color[1] - color[1] * drop,
                             color[2] - color[2] * drop);
            };
            combine(candidate(straightDrop), candidate(diagonalDrop));
        }
    };

    // The clipped rectangle has an interior and its one-cell halo. Slice
    // columns once, rather than checking five full-grid offsets at every cell.
    auto height = yMax - yMin;
    auto column = [&](std::size_t x) {
        return std::span{cells_}.subspan(x * height_ + yMin, height);
    };
    auto sweepColumn = [&]<bool reverse>(std::size_t x) {
        auto source = column(x);
        auto target = column(reverse ? x - 1 : x + 1);
        auto spread = [&](std::size_t y) {
            auto ahead = reverse ? y - 1 : y + 1;
            auto behind = reverse ? y + 1 : y - 1;
            propagate(source[y], target[y], source[ahead], target[ahead], target[behind]);
        };
        if constexpr (reverse) {
            for (std::size_t y = height - 2; y != 0; --y)
                spread(y);
        } else {
            for (std::size_t y = 1; y < height - 1; ++y)
                spread(y);
        }
    };
    for (unsigned p = 0; p < parameters_.spreadPasses_; ++p) {
        for (std::size_t x = xMin + 1; x < xMax - 1; ++x)
            sweepColumn.template operator()<false>(x);
        for (std::size_t x = xMax - 2; x > xMin; --x)
            sweepColumn.template operator()<true>(x);
    }
}

}  // namespace Star

export module star.cellular_light_array;

export namespace Star {
using ::Star::ScalarLightTraits;
using ::Star::ColoredLightTraits;
using ::Star::light_traits;
using ::Star::LightParameters;
using ::Star::CellularLightArray;
using ::Star::ColoredCellularLightArray;
using ::Star::ScalarCellularLightArray;
}  // namespace Star
