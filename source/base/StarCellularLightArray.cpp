import std;
import star.cellular_light_array;
import star.math_common;
import star.rect;
import star.vector;

namespace Star {
namespace {

// The major axis is selected once per ray. The ordinary interior path uses the
// original int arithmetic. Clipped rays use wider signed indices so a
// rounded coordinate at an INT_MAX-sized grid edge is still representable.
template <unsigned majorAxis, bool clip, typename Cell>
float wu_axis(std::span<Cell const> cells, std::size_t width, std::size_t height, float major1,
              float minor1, float major2, float minor2, float gradient, float perObstacle,
              float maxAttenuation) {
    using Index = std::conditional_t<clip, std::int64_t, int>;
    auto integerPart = [](auto value) {
        Index whole = static_cast<Index>(value);
        if constexpr (clip)
            return whole - static_cast<Index>(value < static_cast<decltype(value)>(whole));
        else
            return whole;  // Interior Wu coordinates are nonnegative.
    };
    auto fractionalPart = [&](auto value) -> decltype(value) { return value - integerPart(value); };
    auto reverseFractionalPart = [&](auto value) -> decltype(value) {
        return 1.0 - fractionalPart(value);
    };
    auto nearest = [](float major) -> Index {
        if constexpr (clip)
            return static_cast<Index>(std::round(major));
        else
            return static_cast<Index>(major + 0.5);
    };
    auto obstacle = [&](Index major, Index minor) {
        auto x = majorAxis == 0 ? major : minor;
        auto y = majorAxis == 0 ? minor : major;
        if constexpr (clip)
            if (static_cast<std::size_t>(x) >= width || static_cast<std::size_t>(y) >= height)
                return false;
        auto const index = static_cast<std::size_t>(x) * height + static_cast<std::size_t>(y);
        if constexpr (std::same_as<Cell, std::uint8_t>)
            return cells[index] != 0;
        else
            return cells[index].obstacle;
    };

    if (major2 < major1) {
        std::swap(major1, major2);
        std::swap(minor1, minor2);
    }
    float attenuation = 0.0f;
    auto endpoint = [&](Index major, float minor, float gap) {
        auto base = integerPart(minor);
        if (obstacle(major, base))
            attenuation += reverseFractionalPart(minor) * gap * perObstacle;
        if (obstacle(major, base + 1))
            attenuation += fractionalPart(minor) * gap * perObstacle;
    };
    // Both endpoints precede the interior recurrence, including saturation.
    Index first = nearest(major1);
    float firstMinor = minor1 + gradient * (static_cast<float>(first) - major1);
    endpoint(first, firstMinor, reverseFractionalPart(major1 + 0.5));
    if (attenuation >= maxAttenuation)
        return maxAttenuation;
    float minor = firstMinor + gradient;

    Index last = nearest(major2);
    float lastMinor = minor2 + gradient * (static_cast<float>(last) - major2);
    endpoint(last, lastMinor, fractionalPart(major2 + 0.5));
    if (attenuation >= maxAttenuation)
        return maxAttenuation;

    for (Index major = first + 1; major < last; ++major) {
        Index base = integerPart(minor);
        float part = minor - base;
        float reversePart = 1.0 - part;
        if (obstacle(major, base))
            attenuation += reversePart * perObstacle;
        if (obstacle(major, base + 1))
            attenuation += part * perObstacle;
        if (attenuation >= maxAttenuation)
            return maxAttenuation;
        minor += gradient;
    }
    return std::min(attenuation, maxAttenuation);
}

template <bool clip, typename Cell>
float line_attenuation(std::span<Cell const> cells, std::size_t width, std::size_t height,
                       Vec2F const& start, Vec2F const& end, float perObstacle,
                       float maxAttenuation) {
    float x1 = start[0] - 0.5;
    float y1 = start[1] - 0.5;
    float x2 = end[0] - 0.5;
    float y2 = end[1] - 0.5;
    float dx = x2 - x1;
    float dy = y2 - y1;
    if (std::fabs(dx) < std::fabs(dy))
        return wu_axis<1, clip>(cells, width, height, y1, x1, y2, x2, dx / dy, perObstacle,
                                maxAttenuation);
    if (dx == 0.0f)
        return 0.0f;
    return wu_axis<0, clip>(cells, width, height, x1, y1, x2, y2, dy / dx, perObstacle,
                            maxAttenuation);
}

}  // namespace

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::calculate_point_lighting_(std::size_t xMin, std::size_t yMin,
                                                                std::size_t xMax,
                                                                std::size_t yMax) {
    RectI query(static_cast<int>(xMin), static_cast<int>(yMin), static_cast<int>(xMax),
                static_cast<int>(yMax));
    // Mutable cell references may have changed obstacles since the last call.
    std::optional<bool> hasObstacles;
    for (auto const& light : pointLights_)
        if (auto plan = plan_point_(light, query, hasObstacles))
            apply_point_(*plan, plan->bounds, {});
}

template <light_traits LightTraits>
auto CellularLightArray<LightTraits>::plan_point_(PointLight const& light, RectI const& query,
                                                  std::optional<bool>& hasObstacles) const
    -> std::optional<PointPlan> {
    constexpr float BEAM_CUTOFF = std::same_as<LightTraits, ScalarLightTraits> ? 0.0001f : 0.0f;
    auto const& params = parameters_;
    auto allFinite = [](auto const&... values) {
        return std::ranges::all_of(classify_finite(values...), std::identity{});
    };
    bool finite;
    if constexpr (std::same_as<LightTraits, ScalarLightTraits>)
        finite = allFinite(light.position[0], light.position[1], light.value, light.beam);
    else
        finite = allFinite(light.position[0], light.position[1], light.value[0], light.value[1],
                           light.value[2], light.beam);
    if (!finite || light.position[0] < 0 || light.position[0] > width_ - 1 ||
        light.position[1] < 0 || light.position[1] > height_ - 1)
        return {};

    bool beamed = light.beam > BEAM_CUTOFF;
    if (beamed && !allFinite(light.beamAngle, light.beamAmbience))
        return {};

    float maxIntensity = LightTraits::max_intensity(light.value);
    float airRange = params.source(light.asSpread).air;
    float obstacleRange = light.asSpread ? params.spreadMaxObstacle_ : params.pointMaxObstacle_;

    // Clip before conversion even for finite HDR sources whose product overflows float.
    float range = static_cast<float>(
        std::clamp(static_cast<double>(maxIntensity) * airRange, -0x1p32, 0x1p32));
    auto lower = [&](float pos, int lo, int hi) -> int {
        return std::floor(std::clamp<double>(pos - range, lo, hi));
    };
    auto upper = [&](float pos, int lo, int hi) -> int {
        return std::ceil(std::clamp<double>(pos + range, lo, hi));
    };
    auto firstX = lower(light.position[0], query.x_min(), query.x_max());
    auto firstY = lower(light.position[1], query.y_min(), query.y_max());
    auto lastX = upper(light.position[0], query.x_min(), query.x_max());
    auto lastY = upper(light.position[1], query.y_min(), query.y_max());
    if (firstX >= lastX || firstY >= lastY)
        return {};

    if (!hasObstacles) {
        float reach = params.point_.maxValue ? range : std::min(range, airRange);
        if (reach >= 8.0f) {
            double footprint = std::min<double>(lastX - firstX, 2.0 * reach) *
                               std::min<double>(lastY - firstY, 2.0 * reach);
            if (footprint * reach >= 8.0 * cells_.size())
                hasObstacles = std::ranges::any_of(cells_, &Cell::obstacle);
        }
    }

    // With at most 1/256 cell rounding per step the two-cell inset covers
    // drift over 128 steps, rounded endpoints and the second Wu neighbor.
    auto inside = [](double pos, int first, int last, std::size_t extent) {
        return pos >= 2 && pos <= extent - 2.0 && first >= 2 && last <= extent - 2.0 &&
               pos - first <= 126 && last - pos <= 126;
    };
    bool interior = std::max(width_, height_) <= 65536 &&
                    inside(light.position[0], firstX, lastX, width_) &&
                    inside(light.position[1], firstY, lastY, height_);
    return PointPlan{light,
                     RectI(firstX, firstY, lastX, lastY),
                     beamed ? Vec2F(1, 0).rotate(light.beamAngle) : Vec2F{},
                     maxIntensity,
                     1.0f / airRange,
                     obstacleRange,
                     beamed,
                     interior,
                     hasObstacles.value_or(true)};
}

template <light_traits LightTraits>
void CellularLightArray<LightTraits>::apply_point_(PointPlan const& plan, RectI const& bounds,
                                                   std::span<std::uint8_t const> obstacles) {
    auto const& light = plan.source;
    auto const& params = parameters_;
    float const cutoff = params.point_.maxValue ? std::max(1.0f, plan.maxIntensity) : 1.0f;
    auto illuminate = [&]<bool traceObstacles, typename T>(std::span<T const> grid) {
        for (std::size_t x = bounds.x_min(); x < std::size_t(bounds.x_max()); ++x) {
            auto column = std::span(cells_).subspan(x * height_, height_);
            for (std::size_t y = bounds.y_min(); y < std::size_t(bounds.y_max()); ++y) {
                Vec2F blockPos(x + 0.5f, y + 0.5f);
                Vec2F relativePosition = blockPos - light.position;
                float distance = relativePosition.magnitude();
                auto& dest = column[y].light;
                if (distance == 0.0f) {
                    // At the source center even non-additive and hybrid lights add in full.
                    dest = light.value + dest;
                    continue;
                }

                float attenuation = distance * plan.perBlockAir;
                if (attenuation >= cutoff)
                    continue;
                Vec2F direction;
                if (traceObstacles || plan.beamed)
                    direction = relativePosition / distance;
                if (plan.beamed) {
                    attenuation += (1.0f - light.beamAmbience) *
                                   std::clamp(light.beam * (1.0f - direction * plan.beamDirection),
                                              0.0f, cutoff);
                    if (attenuation >= cutoff)
                        continue;
                }

                float remaining = plan.maxIntensity - attenuation;
                if (remaining <= 0.0f)
                    continue;
                if constexpr (traceObstacles) {
                    float circularized = (1.0f / plan.obstacleRange) /
                                         std::max(std::fabs(direction[0]), std::fabs(direction[1]));
                    float obstacle =
                        plan.interior
                            ? line_attenuation<false>(grid, width_, height_, blockPos,
                                                      light.position, circularized, remaining)
                            : line_attenuation<true>(grid, width_, height_, blockPos,
                                                     light.position, circularized, remaining);
                    attenuation += obstacle;
                    if (!light.asSpread)
                        attenuation +=
                            std::min(obstacle, circularized) * params.pointObstacleBoost_;
                }

                if (attenuation < cutoff) {
                    auto contribution = LightTraits::subtract(light.value, attenuation);
                    if (params.pointAdditive_) {
                        if (LightTraits::max_intensity(contribution) > 0.0001f)
                            dest = dest + (light.asSpread ? contribution * 0.15f : contribution);
                    } else {
                        dest = LightTraits::max(contribution, dest);
                    }
                }
            }
        }
    };
    if (!plan.traceObstacles)
        illuminate.template operator()<false>(obstacles);
    else if (!obstacles.empty())
        illuminate.template operator()<true>(obstacles);
    else
        illuminate.template operator()<true>(std::span<Cell const>(cells_));
}

template auto ScalarCellularLightArray::plan_point_(PointLight const&, RectI const&,
                                                    std::optional<bool>&) const
    -> std::optional<PointPlan>;
template auto ColoredCellularLightArray::plan_point_(PointLight const&, RectI const&,
                                                     std::optional<bool>&) const
    -> std::optional<PointPlan>;
template void ScalarCellularLightArray::apply_point_(PointPlan const&, RectI const&,
                                                     std::span<std::uint8_t const>);
template void ColoredCellularLightArray::apply_point_(PointPlan const&, RectI const&,
                                                      std::span<std::uint8_t const>);
template void CellularLightArray<ScalarLightTraits>::calculate_point_lighting_(std::size_t,
                                                                               std::size_t,
                                                                               std::size_t,
                                                                               std::size_t);
template void CellularLightArray<ColoredLightTraits>::calculate_point_lighting_(std::size_t,
                                                                                std::size_t,
                                                                                std::size_t,
                                                                                std::size_t);

}  // namespace Star