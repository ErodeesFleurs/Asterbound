module;
import std;
import star.format;
import star.json;
import star.json_schema;
import star.math_common;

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
    [[nodiscard]] std::expected<float, StarException> continuous(float x, float y) const override;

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
    [[nodiscard]] std::expected<float, StarException> continuous(float x, float y) const override;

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
      value(value) {
    if (is_finite(this->value) && std::abs(this->value) <= 0x1p24f) {
        density = Density::Affine;
        smoothMask = true;
    }
}

std::expected<float, StarException> ConstantSelector::get(int, int) const {
    return value;
}

std::expected<float, StarException> ConstantSelector::continuous(float, float) const {
    return value;
}

std::string_view const FlatSurfaceSelector::NAME = "flatSurface";

std::expected<std::shared_ptr<FlatSurfaceSelector>, StarException>
FlatSurfaceSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    using namespace json_fields;
    struct Surface {
        float adjustment;
        bool flip;
    } surface;
    constexpr auto SPEC = json_read_schema(read_defaulted("adjustment", &Surface::adjustment, 0.0f),
                                           read_defaulted("flip", &Surface::flip, false));
    if (auto fields = SPEC.read_into(config, surface); !fields)
        return std::unexpected(std::move(fields.error()));
    return std::make_shared<FlatSurfaceSelector>(ConstructionKey{}, config, parameters,
                                                 surface.adjustment, surface.flip ? -1.0f : 1.0f);
}

FlatSurfaceSelector::FlatSurfaceSelector(ConstructionKey, Json const& config,
                                         TerrainSelectorParameters const& parameters,
                                         float adjustmentValue, float flipValue)
    : TerrainSelector(NAME, config, parameters),
      surfaceLevel(parameters.baseHeight),
      adjustment(adjustmentValue),
      flip(flipValue) {
    if (is_finite(surfaceLevel) && is_finite(adjustment) && std::abs(surfaceLevel) <= 0x1p24f &&
        std::abs(adjustment) <= 0x1p24f)
        density = Density::Affine;
}

std::expected<float, StarException> FlatSurfaceSelector::get(int, int y) const {
    return FlatSurfaceSelector::continuous(0, static_cast<float>(y));
}

std::expected<float, StarException> FlatSurfaceSelector::continuous(float, float y) const {
    return flip * (surfaceLevel - (y - adjustment));
}

}  // namespace Star
