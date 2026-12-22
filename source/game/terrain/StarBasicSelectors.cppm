module;
import std;
import star.format;
import star.json;

export module star.terrain_basic;
import star.terrain_database;

export namespace Star {

struct ConstantSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<ConstantSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    ConstantSelector(ConstructionKey, Json const& config,
                     TerrainSelectorParameters const& parameters, float value);

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;

    float value;
};

struct FlatSurfaceSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<FlatSurfaceSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    FlatSurfaceSelector(ConstructionKey, Json const& config,
                        TerrainSelectorParameters const& parameters, float adjustment, float flip);

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;

    float surfaceLevel;
    float adjustment;
    float flip;
};

}  // namespace Star

namespace Star {

std::string_view const ConstantSelector::NAME = "constant";

std::expected<std::shared_ptr<ConstantSelector>, StarException>
ConstantSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    auto value = config.get<float>("value");
    if (!value)
        return std::unexpected(std::move(value.error()));
    return std::make_shared<ConstantSelector>(ConstructionKey{}, config, parameters, *value);
}

ConstantSelector::ConstantSelector(ConstructionKey, Json const& config,
                                   TerrainSelectorParameters const& parameters, float value)
    : TerrainSelector(NAME, config, parameters),
      value(value) {}

std::expected<float, StarException> ConstantSelector::get(int, int) const {
    return value;
}

std::string_view const FlatSurfaceSelector::NAME = "flatSurface";

std::expected<std::shared_ptr<FlatSurfaceSelector>, StarException>
FlatSurfaceSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    auto adjustment = config.get<float>("adjustment", 0);
    if (!adjustment)
        return std::unexpected(std::move(adjustment.error()));
    auto flip = config.get<bool>("flip", false);
    if (!flip)
        return std::unexpected(std::move(flip.error()));
    return std::make_shared<FlatSurfaceSelector>(ConstructionKey{}, config, parameters, *adjustment,
                                                 *flip ? -1.0f : 1.0f);
}

FlatSurfaceSelector::FlatSurfaceSelector(ConstructionKey, Json const& config,
                                         TerrainSelectorParameters const& parameters,
                                         float adjustmentValue, float flipValue)
    : TerrainSelector(NAME, config, parameters),
      surfaceLevel(parameters.baseHeight),
      adjustment(adjustmentValue),
      flip(flipValue) {}

std::expected<float, StarException> FlatSurfaceSelector::get(int, int y) const {
    return flip * (surfaceLevel - (y - adjustment));
}

}  // namespace Star
