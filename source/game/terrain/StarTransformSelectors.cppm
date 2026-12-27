module;
import std;
import star.format;
import star.string;
import star.string_view;
import star.json;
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
    result->rotationCenter = Vec2F(parameters.worldWidth / 2, 0);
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
    auto pos = (Vec2F(x, y) - rotationCenter).rotate(rotation) + rotationCenter;
    return source->get(pos[0], pos[1]);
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
    auto xXInfluence = config.get<float>("xXInfluence", 1.0f);
    if (!xXInfluence)
        return std::unexpected(std::move(xXInfluence.error()));
    result->xXInfluence = *xXInfluence;
    auto xYInfluence = config.get<float>("xYInfluence", 1.0f);
    if (!xYInfluence)
        return std::unexpected(std::move(xYInfluence.error()));
    result->xYInfluence = *xYInfluence;
    auto yXInfluence = config.get<float>("yXInfluence", 1.0f);
    if (!yXInfluence)
        return std::unexpected(std::move(yXInfluence.error()));
    result->yXInfluence = *yXInfluence;
    auto yYInfluence = config.get<float>("yYInfluence", 1.0f);
    if (!yYInfluence)
        return std::unexpected(std::move(yYInfluence.error()));
    result->yYInfluence = *yYInfluence;
    auto yClamp = config.contains("yClamp");
    if (!yClamp)
        return std::unexpected(std::move(yClamp.error()));
    result->yClamp = *yClamp;
    if (*yClamp) {
        auto range = config.get<Vec2F>("yClamp");
        if (!range)
            return std::unexpected(std::move(range.error()));
        result->yClampRange = *range;
        auto smoothing = config.get<float>("yClampSmoothing", 0);
        if (!smoothing)
            return std::unexpected(std::move(smoothing.error()));
        result->yClampSmoothing = *smoothing;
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
    return result;
}

std::expected<float, StarException> DisplacementSelector::get(int x, int y) const {
    Column column;
    return get_in_column(x, y, column);
}

std::expected<float, StarException>
DisplacementSelector::get_in_column(int x, int y, Column& column) const {
    if (xYInfluence != 0 || !column.xShift) {
        auto shift = xDisplacementFunction.get(x * xXInfluence, y * xYInfluence);
        if (!shift)
            return std::unexpected(std::move(shift.error()));
        column.xShift = *shift;
    }
    if (yYInfluence != 0 || !column.yShift) {
        auto shift = yDisplacementFunction.get(x * yXInfluence, y * yYInfluence);
        if (!shift)
            return std::unexpected(std::move(shift.error()));
        column.yShift = clamp_y(*shift);
    }
    return source->get(x + *column.xShift, y + *column.yShift);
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
