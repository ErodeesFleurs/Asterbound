module;
import std;
import star.format;
import star.json;
import star.string;
import star.string_view;

import star.bi_map;
import star.random;
import star.perlin;

export module star.terrain_perlin;
import star.terrain_database;

export namespace Star {

struct PerlinSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<PerlinSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    PerlinSelector(ConstructionKey, Json const& config, TerrainSelectorParameters const& parameters,
                   PerlinF value, float x, float y)
        : TerrainSelector(NAME, config, parameters),
          function(std::move(value)),
          xInfluence(x),
          yInfluence(y) {
        auto band = noise_band(function, xInfluence, yInfluence);
        if (band == NoiseBand::Smooth || band == NoiseBand::Gentle)
            density = Density::Smooth;
        smoothMask = band == NoiseBand::Gentle;
    }

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException> continuous(float x, float y) const override;

    PerlinF function;

    float xInfluence;
    float yInfluence;
};

}  // namespace Star

namespace Star {

std::string_view const PerlinSelector::NAME = "perlin";

std::expected<std::shared_ptr<PerlinSelector>, StarException>
PerlinSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    RandomSource random(parameters.seed);
    auto functionName = config.get<String>("function");
    if (!functionName)
        return std::unexpected(std::move(functionName.error()));
    auto type = enum_value<PERLIN_TYPE_NAMES>(StringView(*functionName));
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto octaves = config.get<double>("octaves");
    if (!octaves)
        return std::unexpected(std::move(octaves.error()));
    auto freq = config.get<double>("freq");
    if (!freq)
        return std::unexpected(std::move(freq.error()));
    auto amp = config.get<double>("amp");
    if (!amp)
        return std::unexpected(std::move(amp.error()));
    auto bias = config.get<double>("bias", 0.0);
    if (!bias)
        return std::unexpected(std::move(bias.error()));
    auto alpha = config.get<double>("alpha", 2.0);
    if (!alpha)
        return std::unexpected(std::move(alpha.error()));
    auto beta = config.get<double>("beta", 2.0);
    if (!beta)
        return std::unexpected(std::move(beta.error()));
    auto function =
        PerlinF::create(*type, *octaves, *freq, *amp, *bias, *alpha, *beta, random.next_u64());
    if (!function)
        return std::unexpected(std::move(function.error()));
    auto xInfluence = config.get<float>("xInfluence", 1.0f);
    if (!xInfluence)
        return std::unexpected(std::move(xInfluence.error()));
    auto yInfluence = config.get<float>("yInfluence", 1.0f);
    if (!yInfluence)
        return std::unexpected(std::move(yInfluence.error()));
    return std::make_shared<PerlinSelector>(ConstructionKey{}, config, parameters,
                                            std::move(*function), *xInfluence, *yInfluence);
}

std::expected<float, StarException> PerlinSelector::get(int x, int y) const {
    return PerlinSelector::continuous(x, y);
}

std::expected<float, StarException> PerlinSelector::continuous(float x, float y) const {
    return function.get(x * xInfluence, y * yInfluence);
}

}  // namespace Star
