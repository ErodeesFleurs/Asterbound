module;
import std;
import star.format;
import star.json;
import star.json_schema;
import star.json_extra;
import star.string;

import star.small_vector;
import star.vector;
import star.perlin;
import star.math_common;

export module star.terrain_karst_cave;
import star.terrain_database;

import star.static_random;
export namespace Star {

class KarstCaveSelector : public TerrainSelector {
public:
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<KarstCaveSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    KarstCaveSelector(ConstructionKey, Json const& config,
                      TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_cave(int x, int y, CaveContext& context) const override;
private:
    struct LayerPerlins {
        PerlinF caveDecision;
        // No variation tables are needed until this layer actually has a cave.
        mutable std::once_flag variations;
        mutable PerlinF layerHeight;
        mutable PerlinF caveHeight;
        mutable PerlinF caveFloor;
    };

    [[nodiscard]] std::expected<std::shared_ptr<CaveSector const>, StarException>
    create_sector_(Vec2I sector, std::optional<std::reference_wrapper<CaveStats>> stats) const;

    int sectorSize_;
    int layerResolution_;
    float layerDensity_;
    int bufferHeight_;
    float caveTaperPoint_;

    PerlinF::Parameters caveDecisionParameters_;
    PerlinF::Parameters layerHeightParameters_;
    PerlinF::Parameters caveHeightParameters_;
    PerlinF::Parameters caveFloorParameters_;

    int worldWidth_;
    std::uint64_t seed_;

    CaveCache<int, LayerPerlins> layerCache_;
    CaveCache<Vec2I, CaveSector> sectorCache_;
};

}  // namespace Star

namespace Star {

std::string_view const KarstCaveSelector::NAME = "karstcave";

std::expected<std::shared_ptr<KarstCaveSelector>, StarException>
KarstCaveSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    auto result = std::make_shared<KarstCaveSelector>(ConstructionKey{}, config, parameters);
    auto sectorSize = config.get<std::uint64_t>("sectorSize", 64);
    if (!sectorSize)
        return std::unexpected(std::move(sectorSize.error()));
    if (!*sectorSize || !std::in_range<int>(*sectorSize))
        return std::unexpected(TerrainException("Invalid karst cave sector size"));
    result->sectorSize_ = static_cast<int>(*sectorSize);
    auto layerResolution = config.get<std::int64_t>("layerResolution");
    if (!layerResolution)
        return std::unexpected(std::move(layerResolution.error()));
    if (!*layerResolution || !std::in_range<int>(*layerResolution))
        return std::unexpected(TerrainException("Invalid karst cave layer resolution"));
    result->layerResolution_ = static_cast<int>(*layerResolution);
    using namespace json_fields;
    constexpr auto GEOMETRY =
        json_read_schema(read_required("layerDensity", &KarstCaveSelector::layerDensity_),
                         read_required("bufferHeight", &KarstCaveSelector::bufferHeight_,
                                       [](Json const& value) {
                                           return value.as<std::int64_t>().transform(
                                               [](auto n) { return static_cast<int>(n); });
                                       }),
                         read_required("caveTaperPoint", &KarstCaveSelector::caveTaperPoint_));
    if (auto fields = GEOMETRY.read_into(config, *result); !fields)
        return std::unexpected(std::move(fields.error()));

    struct Layers {
        Json decision, layerHeight, caveHeight, caveFloor;
        std::uint64_t layerCacheSize, sectorCacheSize;
    } layers;
    constexpr auto SPEC =
        json_read_schema(read_required("caveDecision", &Layers::decision),
                         read_required("layerHeightVariation", &Layers::layerHeight),
                         read_required("caveHeightVariation", &Layers::caveHeight),
                         read_required("caveFloorVariation", &Layers::caveFloor),
                         read_defaulted("layerPerlinsCacheSize", &Layers::layerCacheSize, 16),
                         read_defaulted("sectorCacheSize", &Layers::sectorCacheSize, 16));
    if (auto fields = SPEC.read_into(config, layers); !fields)
        return std::unexpected(std::move(fields.error()));
    if (!parameters.worldWidth || !std::in_range<int>(parameters.worldWidth))
        return std::unexpected(TerrainException("Invalid karst cave world width"));
    result->worldWidth_ = static_cast<int>(parameters.worldWidth);
    result->seed_ = parameters.seed;
    result->layerCache_.set_capacity(layers.layerCacheSize);
    result->sectorCache_.set_capacity(layers.sectorCacheSize);

    // Check the selector's own fields first, as before. Only the layer seed
    // changes on a cache miss; the four noise recipes belong to the selector.
    auto decisionParameters = PerlinF::parse_parameters(layers.decision);
    if (!decisionParameters)
        return std::unexpected(std::move(decisionParameters.error()));
    result->caveDecisionParameters_ = *decisionParameters;
    auto layerParameters = PerlinF::parse_parameters(layers.layerHeight);
    if (!layerParameters)
        return std::unexpected(std::move(layerParameters.error()));
    result->layerHeightParameters_ = *layerParameters;
    auto heightParameters = PerlinF::parse_parameters(layers.caveHeight);
    if (!heightParameters)
        return std::unexpected(std::move(heightParameters.error()));
    result->caveHeightParameters_ = *heightParameters;
    auto floorParameters = PerlinF::parse_parameters(layers.caveFloor);
    if (!floorParameters)
        return std::unexpected(std::move(floorParameters.error()));
    result->caveFloorParameters_ = *floorParameters;
    return result;
}

std::expected<float, StarException> KarstCaveSelector::get(int x, int y) const {
    return sectorCache_.sample(*this, x, y, sectorSize_, std::nullopt,
                               [&](Vec2I sector) { return create_sector_(sector, std::nullopt); });
}

std::expected<float, StarException>
KarstCaveSelector::get_cave(int x, int y, CaveContext& context) const {
    if (context.stats)
        ++context.stats->get().karst;
    return sectorCache_.sample(*this, x, y, sectorSize_, context,
                               [&](Vec2I sector) { return create_sector_(sector, context.stats); });
}

std::expected<std::shared_ptr<TerrainSelector::CaveSector const>, StarException>
KarstCaveSelector::create_sector_(Vec2I sector,
                                  std::optional<std::reference_wrapper<CaveStats>> stats) const {
    auto result = std::make_shared<CaveSector>(sectorSize_, sector[0], sector[1]);
    struct Columns {
        std::array<float, 4> xs, ys;
    };
    SmallVector<Columns, 16> columns;  // One default 64-column sector fits inline.
    auto sample = [&](PerlinF const& noise, float const& x, float const& y) {
        if (stats)
            ++stats->get().noise;
        return noise.get(x, y);
    };

    // Step directly between candidate layers, including below y=0.
    float const layerChance = layerDensity_ * static_cast<float>(layerResolution_);
    auto const stride = std::abs(std::int64_t(layerResolution_));
    auto const first = std::int64_t(sector[1]) - bufferHeight_;
    auto const end = std::int64_t(sector[1]) + sectorSize_ + bufferHeight_;
    for (auto row = first + positive_mod(-first, stride); row < end; row += stride) {
        int const y = static_cast<int>(row);
        if (!(static_random_float(seed_, y) <= layerChance))
            continue;
        auto perlins = layerCache_.get(y, [&](int key) {
            auto layer = std::make_shared<LayerPerlins>();
            layer->caveDecision =
                PerlinF(caveDecisionParameters_, static_random_u64(key, seed_, "CaveDecision"));
            return layer;
        });
        if (!perlins)
            return std::unexpected(std::move(perlins.error()));
        LayerPerlins const& layer = **perlins;

        // All layers wrap at the same world coordinates. Compute these once,
        // only if at least one layer needs sampling.
        if (columns.empty()) {
            columns.resize((std::size_t(sectorSize_) + 3) / 4);
            for (int col = 0; col < sectorSize_; ++col) {
                auto& group = columns[col / 4];
                std::tie(group.xs[col % 4], group.ys[col % 4]) =
                    wrapped_noise_point(sector[0] + col, worldWidth_);
            }
        }

        for (int col = 0; col < sectorSize_; col += 4) {
            auto const& [xs, ys] = columns[col / 4];
            int const count = std::min(4, sectorSize_ - col);
            std::expected<std::array<float, 4>, StarException> decisions;
            if (count == 4) {
                if (stats) {
                    stats->get().noise += 4;
                    ++stats->get().batches;
                }
                decisions = layer.caveDecision.get4(xs, ys);
            }
            for (int lane = 0; lane < count; ++lane) {
                float decision;
                if (count == 4 && decisions) {
                    decision = (*decisions)[lane];
                } else {
                    // A short tail is scalar. On batch failure, visit the lanes
                    // in original order so earlier variation errors still win.
                    auto value = sample(layer.caveDecision, xs[lane], ys[lane]);
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    decision = *value;
                }
                if (!(decision > 0))
                    continue;

                std::call_once(layer.variations, [&] {
                    layer.layerHeight = PerlinF(layerHeightParameters_,
                                                static_random_u64(y, seed_, "LayerHeightVariation"));
                    layer.caveHeight = PerlinF(caveHeightParameters_,
                                               static_random_u64(y, seed_, "CaveHeightVariation"));
                    layer.caveFloor = PerlinF(caveFloorParameters_,
                                              static_random_u64(y, seed_, "CaveFloorVariation"));
                });
                float const taperFactor =
                    decision < caveTaperPoint_
                        ? static_cast<float>(
                              std::sin((0.5 * std::numbers::pi * decision) / caveTaperPoint_))
                        : 1.0f;
                auto layerHeight = sample(layer.layerHeight, xs[lane], ys[lane]);
                if (!layerHeight)
                    return std::unexpected(std::move(layerHeight.error()));
                float const base = static_cast<float>(y) + *layerHeight;
                if (!fits_tile(base))
                    return std::unexpected(TerrainException("Karst cave base outside tile range"));
                float const baseY = static_cast<float>(static_cast<int>(base));
                auto caveHeight = sample(layer.caveHeight, xs[lane], ys[lane]);
                if (!caveHeight)
                    return std::unexpected(std::move(caveHeight.error()));
                float const ceiling = baseY + *caveHeight * taperFactor;
                if (!fits_tile(ceiling))
                    return std::unexpected(
                        TerrainException("Karst cave ceiling outside tile range"));
                int const ceilingY = static_cast<int>(ceiling);
                auto caveFloor = sample(layer.caveFloor, xs[lane], ys[lane]);
                if (!caveFloor)
                    return std::unexpected(std::move(caveFloor.error()));
                float const floor = baseY + *caveFloor * taperFactor;
                if (!fits_tile(floor))
                    return std::unexpected(TerrainException("Karst cave floor outside tile range"));
                int const floorY = static_cast<int>(floor);
                auto const height = std::abs(std::int64_t(ceilingY) - floorY + 1);
                float const halfHeight = static_cast<float>(height) / 2.0f;
                float const midpointY = static_cast<float>(std::int64_t(floorY) + ceilingY) / 2.0f;

                // Even columns outside this sector affect the empty-cell value.
                result->maxValue = std::max(result->maxValue, halfHeight);
                int const stop = std::min(ceilingY, sector[1] + sectorSize_);
                for (int py = std::max(floorY, sector[1]); py < stop; ++py) {
                    auto index = std::size_t(py - sector[1]) * sectorSize_ + col + lane;
                    auto& value = result->values[index];
                    float const distance = std::abs(midpointY - static_cast<float>(py));
                    value = std::max(value, halfHeight - distance);
                }
            }
            if (!decisions)
                return std::unexpected(std::move(decisions.error()));
        }
    }
    return result;
}

}  // namespace Star
