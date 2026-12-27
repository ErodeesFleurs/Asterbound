module;
import std;
import star.format;
import star.json;
import star.json_schema;

import star.bi_map;
import star.random;
import star.perlin;

export module star.terrain_ridge_blocks;
import star.terrain_database;

export namespace Star {

struct RidgeBlocksSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<RidgeBlocksSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    RidgeBlocksSelector(ConstructionKey, Json const& config,
                        TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;

    float commonality;

    float bias;

    PerlinF ridgePerlin1;
    PerlinF ridgePerlin2;
    PerlinF noisePerlin;
};

}  // namespace Star

namespace Star {

std::string_view const RidgeBlocksSelector::NAME = "ridgeblocks";

std::expected<std::shared_ptr<RidgeBlocksSelector>, StarException>
RidgeBlocksSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    auto result = std::make_shared<RidgeBlocksSelector>(ConstructionKey{}, config, parameters);
    result->commonality = parameters.commonality;
    using namespace json_fields;
    struct Ridge {
        double amplitude, frequency;
        float bias;
        double noiseAmplitude, noiseFrequency;
    } settings;
    constexpr auto spec = json_read_schema(
        read_required("amplitude", &Ridge::amplitude),
        read_required("frequency", &Ridge::frequency),
        read_required("bias", &Ridge::bias),
        read_required("noiseAmplitude", &Ridge::noiseAmplitude),
        read_required("noiseFrequency", &Ridge::noiseFrequency));
    if (auto fields = spec.read_into(config, settings); !fields)
        return std::unexpected(std::move(fields.error()));
    result->bias = settings.bias;
    RandomSource random(parameters.seed);
    auto ridge = PerlinF::make_parameters(PerlinType::RidgedMulti, 2, settings.frequency,
                                          settings.amplitude, 0, 2, 2);
    if (!ridge)
        return std::unexpected(std::move(ridge.error()));
    result->ridgePerlin1 = PerlinF(*ridge, random.next_u64());
    result->ridgePerlin2 = PerlinF(*ridge, random.next_u64());
    auto noise = PerlinF::create(PerlinType::Perlin, 1, settings.noiseFrequency,
                                 settings.noiseAmplitude, 0, 1, 2, random.next_u64());
    if (!noise)
        return std::unexpected(std::move(noise.error()));
    result->noisePerlin = std::move(*noise);
    return result;
}

std::expected<float, StarException> RidgeBlocksSelector::get(int x, int y) const {
    if (commonality <= 0.0f)
        return 0.0f;
    auto xNoise = noisePerlin.get(x, y);
    if (!xNoise)
        return xNoise;
    x += *xNoise;
    auto yNoise = noisePerlin.get(y, x);
    if (!yNoise)
        return yNoise;
    y += *yNoise;
    auto first = ridgePerlin1.get(x, y);
    if (!first)
        return first;
    auto second = ridgePerlin2.get(x, y);
    if (!second)
        return second;
    return (*first - *second) * commonality + bias;
}

}  // namespace Star
