module;
import std;
import star.format;
import star.string;
import star.string_view;
import star.json;
import star.json_schema;
import star.json_codec;
import star.json_extra;

import star.bi_map;
import star.random;
import star.perlin;
import star.vector;
import star.math_common;

export module star.terrain_transform;
import star.terrain_database;

export namespace Star {

struct RotateSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<RotateSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters,
           TerrainDatabase const& database);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    RotateSelector(ConstructionKey, Json const& config, TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;

    float rotation;
    Vec2F rotationCenter;

    std::shared_ptr<TerrainSelector const> source;
};

struct DisplacementSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<DisplacementSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters,
           TerrainDatabase const& database);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    DisplacementSelector(ConstructionKey, Json const& config,
                         TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_in_column(int x, int y, Column& column) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_cave(int x, int y, CaveContext& context) const override;
    [[nodiscard]] std::expected<float, StarException> continuous(float x, float y) const override;
    [[nodiscard]] std::expected<DensityPoint, StarException>
    density_point(int x, int y, Column& column) const override;

    PerlinF xDisplacementFunction;
    PerlinF yDisplacementFunction;

    float xXInfluence;
    float xYInfluence;
    float yXInfluence;
    float yYInfluence;

    bool yClamp;
    Vec2F yClampRange;
    float yClampSmoothing;

    float clamp_y(float v) const;

    std::shared_ptr<TerrainSelector const> source;
};

}  // namespace Star

namespace Star {

std::string_view const RotateSelector::NAME = "rotate";

std::expected<std::shared_ptr<RotateSelector>, StarException>
RotateSelector::create(Json const& config, TerrainSelectorParameters const& parameters,
                       TerrainDatabase const& database) {
    auto result = std::make_shared<RotateSelector>(ConstructionKey{}, config, parameters);
    auto rotation = config.get<float>("rotation");
    if (!rotation)
        return std::unexpected(std::move(rotation.error()));
    result->rotation = *rotation;
    auto const centerTile = parameters.worldWidth / 2;
    result->rotationCenter = Vec2F(static_cast<float>(centerTile), 0);
    auto sourceConfig = config.get("source");
    if (!sourceConfig)
        return std::unexpected(std::move(sourceConfig.error()));
    auto sourceType = sourceConfig->get<String>("type");
    if (!sourceType)
        return std::unexpected(std::move(sourceType.error()));
    auto source = database.create_selector_type(*sourceType, *sourceConfig, parameters);
    if (!source)
        return std::unexpected(std::move(source.error()));
    result->source = std::move(*source);
    return result;
}

std::expected<float, StarException> RotateSelector::get(int x, int y) const {
    Vec2F const point(static_cast<float>(x), static_cast<float>(y));
    auto const pos = (point - rotationCenter).rotate(rotation) + rotationCenter;
    if (!fits_tile(pos[0]) || !fits_tile(pos[1]))
        return std::unexpected(TerrainException("Rotated point outside tile range"));
    return source->get(static_cast<int>(pos[0]), static_cast<int>(pos[1]));
}

std::string_view const DisplacementSelector::NAME = "displacement";

std::expected<std::shared_ptr<DisplacementSelector>, StarException>
DisplacementSelector::create(Json const& config, TerrainSelectorParameters const& parameters,
                             TerrainDatabase const& database) {
    auto result = std::make_shared<DisplacementSelector>(ConstructionKey{}, config, parameters);
    RandomSource random(parameters.seed);
    auto readFunction = [&](char axis) -> std::expected<PerlinF, StarException> {
        auto key = [axis](std::string_view suffix) { return Star::format("{}{}", axis, suffix); };
        auto name = config.get<String>(key("Type"));
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto type = enum_value<PERLIN_TYPE_NAMES>(StringView(*name));
        if (!type)
            return std::unexpected(std::move(type.error()));
        auto octaves = config.get<double>(key("Octaves"));
        if (!octaves)
            return std::unexpected(std::move(octaves.error()));
        auto freq = config.get<double>(key("Freq"));
        if (!freq)
            return std::unexpected(std::move(freq.error()));
        auto amp = config.get<double>(key("Amp"));
        if (!amp)
            return std::unexpected(std::move(amp.error()));
        auto bias = config.get<double>(key("Bias"), 0.0);
        if (!bias)
            return std::unexpected(std::move(bias.error()));
        auto alpha = config.get<double>(key("Alpha"), 2.0);
        if (!alpha)
            return std::unexpected(std::move(alpha.error()));
        auto beta = config.get<double>(key("Beta"), 2.0);
        if (!beta)
            return std::unexpected(std::move(beta.error()));
        return PerlinF::create(*type, *octaves, *freq, *amp, *bias, *alpha, *beta,
                               random.next_u64());
    };
    auto xFunction = readFunction('x');
    if (!xFunction)
        return std::unexpected(std::move(xFunction.error()));
    result->xDisplacementFunction = std::move(*xFunction);
    auto yFunction = readFunction('y');
    if (!yFunction)
        return std::unexpected(std::move(yFunction.error()));
    result->yDisplacementFunction = std::move(*yFunction);
    using namespace json_fields;
    constexpr auto INFLUENCES =
        json_read_schema(read_defaulted("xXInfluence", &DisplacementSelector::xXInfluence, 1.0f),
                         read_defaulted("xYInfluence", &DisplacementSelector::xYInfluence, 1.0f),
                         read_defaulted("yXInfluence", &DisplacementSelector::yXInfluence, 1.0f),
                         read_defaulted("yYInfluence", &DisplacementSelector::yYInfluence, 1.0f));
    if (auto fields = INFLUENCES.read_into(config, *result); !fields)
        return std::unexpected(std::move(fields.error()));
    auto yClamp = config.contains("yClamp");
    if (!yClamp)
        return std::unexpected(std::move(yClamp.error()));
    result->yClamp = *yClamp;
    if (*yClamp) {
        constexpr auto CLAMP =
            json_read_schema(read_required("yClamp", &DisplacementSelector::yClampRange),
                             read_defaulted("yClampSmoothing",
                                            &DisplacementSelector::yClampSmoothing, 0.0f));
        if (auto fields = CLAMP.read_into(config, *result); !fields)
            return std::unexpected(std::move(fields.error()));
    }
    auto sourceConfig = config.get("source");
    if (!sourceConfig)
        return std::unexpected(std::move(sourceConfig.error()));
    auto sourceType = sourceConfig->get<String>("type");
    if (!sourceType)
        return std::unexpected(std::move(sourceType.error()));
    auto source = database.create_selector_type(*sourceType, *sourceConfig, parameters);
    if (!source)
        return std::unexpected(std::move(source.error()));
    result->source = std::move(*source);
    if (!result->source->has_continuous_density())
        return result;
    if (result->yClamp) {
        auto const& range = result->yClampRange;
        auto const& smoothing = result->yClampSmoothing;
        if (!is_finite(range[0]) || !is_finite(range[1]) || !is_finite(smoothing) ||
            range[0] > range[1] || range[0] < -4096 || range[1] > 4096 ||
            smoothing < 0 || smoothing > 4096)
            return result;
    }
    auto xBand = noise_band(result->xDisplacementFunction, result->xXInfluence, result->xYInfluence);
    auto yBand = noise_band(result->yDisplacementFunction, result->yXInfluence, result->yYInfluence);
    if (xBand == NoiseBand::Unsafe || yBand == NoiseBand::Unsafe)
        return result;
    if (xBand == NoiseBand::Rough || yBand == NoiseBand::Rough) {
        if (result->source->density == Density::Smooth)
            result->density = Density::Warped;
    } else {
        result->density = Density::Smooth;
    }
    return result;
}

std::expected<float, StarException> DisplacementSelector::continuous(float x, float y) const {
    auto shift = [=](PerlinF const& noise, float ix, float iy) -> std::expected<float, StarException> {
        if (noise.amplitude() == 0)
            return noise.bias();
        return noise.get(x * ix, y * iy);
    };
    auto dx = shift(xDisplacementFunction, xXInfluence, xYInfluence);
    if (!dx)
        return dx;
    auto dy = shift(yDisplacementFunction, yXInfluence, yYInfluence);
    if (!dy)
        return dy;
    return source->continuous(x + *dx, y + clamp_y(*dy));
}

std::expected<float, StarException> DisplacementSelector::get(int x, int y) const {
    Column column;
    return get_in_column(x, y, column);
}

std::expected<float, StarException>
DisplacementSelector::get_in_column(int x, int y, Column& column) const {
    auto point = DisplacementSelector::density_point(x, y, column);
    if (!point)
        return std::unexpected(std::move(point.error()));
    return point->field.get().get(point->x, point->y);
}

std::expected<float, StarException>
DisplacementSelector::get_cave(int x, int y, CaveContext& context) const {
    auto scalar = [&]() -> std::expected<float, StarException> {
        Column column;
        auto point = density_point(x, y, column);
        if (!point)
            return std::unexpected(std::move(point.error()));
        if (context.stats)
            context.stats->get().noise += 2;
        return source->get_cave(point->x, point->y, context);
    };
    if (!context.batch)
        return scalar();

    // Displace each tile before selecting its worm sector. Batching must not
    // round a shift at a coarser resolution or move a one-tile passage.
    int bottom = y & ~3;
    auto& warp = context.column(*this, x, bottom);
    float const fx = static_cast<float>(x);
    if (!warp.owner) {
        auto shifts = [&](PerlinF const& noise, float ix, float iy) {
            std::array<float, 4> xs, ys;
            xs.fill(fx * ix);
            for (int i = 0; i < 4; ++i)
                ys[i] = static_cast<float>(bottom + i) * iy;
            return noise.get4(xs, ys);
        };
        auto dx = shifts(xDisplacementFunction, xXInfluence, xYInfluence);
        auto dy = shifts(yDisplacementFunction, yXInfluence, yYInfluence);
        if (!dx || !dy)
            return scalar();  // An unrequested lane may have failed.
        warp = {std::cref(*this), x, bottom, *dx, *dy};
        if (context.stats) {
            context.stats->get().noise += 8;
            context.stats->get().batches += 2;
        }
    }
    int lane = y - bottom;
    float const shiftedX = fx + warp.values[lane];
    float const shiftedY = static_cast<float>(y) + clamp_y(warp.offsets[lane]);
    if (!fits_tile(shiftedX) || !fits_tile(shiftedY))
        return std::unexpected(TerrainException("Displaced point outside tile range"));
    return source->get_cave(static_cast<int>(shiftedX), static_cast<int>(shiftedY), context);
}

std::expected<TerrainSelector::DensityPoint, StarException>
DisplacementSelector::density_point(int x, int y, Column& column) const {
    float const fx = static_cast<float>(x);
    float const fy = static_cast<float>(y);
    if (xYInfluence != 0 || !column.xShift) {
        auto shift = xDisplacementFunction.get(fx * xXInfluence, fy * xYInfluence);
        if (!shift)
            return std::unexpected(std::move(shift.error()));
        column.xShift = *shift;
    }
    if (yYInfluence != 0 || !column.yShift) {
        auto shift = yDisplacementFunction.get(fx * yXInfluence, fy * yYInfluence);
        if (!shift)
            return std::unexpected(std::move(shift.error()));
        column.yShift = clamp_y(*shift);
    }
    float const shiftedX = fx + *column.xShift;
    float const shiftedY = fy + *column.yShift;
    if (!fits_tile(shiftedX) || !fits_tile(shiftedY))
        return std::unexpected(TerrainException("Displaced point outside tile range"));
    return DensityPoint{std::cref(*source), static_cast<int>(shiftedX), static_cast<int>(shiftedY)};
}

float DisplacementSelector::clamp_y(float v) const {
    if (!yClamp)
        return v;
    if (yClampSmoothing == 0)
        return clamp(v, yClampRange[0], yClampRange[1]);

    return 0.2f * (clamp(v - yClampSmoothing, yClampRange[0], yClampRange[1]) +
                   clamp(v - 0.5f * yClampSmoothing, yClampRange[0], yClampRange[1]) +
                   clamp(v, yClampRange[0], yClampRange[1]) +
                   clamp(v + 0.5f * yClampSmoothing, yClampRange[0], yClampRange[1]) +
                   clamp(v + yClampSmoothing, yClampRange[0], yClampRange[1]));
}

}  // namespace Star
