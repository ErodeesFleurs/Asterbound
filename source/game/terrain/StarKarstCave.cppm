module;
import std;
import star.format;
import star.json;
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
    result->sectorSize_ = *sectorSize;
    auto layerResolution = config.get<std::int64_t>("layerResolution");
    if (!layerResolution)
        return std::unexpected(std::move(layerResolution.error()));
    if (!*layerResolution || !std::in_range<int>(*layerResolution))
        return std::unexpected(TerrainException("Invalid karst cave layer resolution"));
    result->layerResolution_ = *layerResolution;
    auto layerDensity = config.get<float>("layerDensity");
    if (!layerDensity)
        return std::unexpected(std::move(layerDensity.error()));
    result->layerDensity_ = *layerDensity;
    auto bufferHeight = config.get<std::int64_t>("bufferHeight");
    if (!bufferHeight)
        return std::unexpected(std::move(bufferHeight.error()));
    result->bufferHeight_ = *bufferHeight;
    auto caveTaperPoint = config.get<float>("caveTaperPoint");
    if (!caveTaperPoint)
        return std::unexpected(std::move(caveTaperPoint.error()));
    result->caveTaperPoint_ = *caveTaperPoint;
    auto caveDecision = config.get("caveDecision");
    if (!caveDecision)
        return std::unexpected(std::move(caveDecision.error()));
    auto layerHeight = config.get("layerHeightVariation");
    if (!layerHeight)
        return std::unexpected(std::move(layerHeight.error()));
    auto caveHeight = config.get("caveHeightVariation");
    if (!caveHeight)
        return std::unexpected(std::move(caveHeight.error()));
    auto caveFloor = config.get("caveFloorVariation");
    if (!caveFloor)
        return std::unexpected(std::move(caveFloor.error()));
    result->worldWidth_ = parameters.worldWidth;
    result->seed_ = parameters.seed;
    auto layerCacheSize = config.get<std::uint64_t>("layerPerlinsCacheSize", 16);
    if (!layerCacheSize)
        return std::unexpected(std::move(layerCacheSize.error()));
    result->layerCache_.set_capacity(*layerCacheSize);
    auto sectorCacheSize = config.get<std::uint64_t>("sectorCacheSize", 16);
    if (!sectorCacheSize)
        return std::unexpected(std::move(sectorCacheSize.error()));
    result->sectorCache_.set_capacity(*sectorCacheSize);

    // Check the selector's own fields first, as before. Only the layer seed
    // changes on a cache miss; the four noise recipes belong to the selector.
    auto decisionParameters = PerlinF::parse_parameters(*caveDecision);
    if (!decisionParameters)
        return std::unexpected(std::move(decisionParameters.error()));
    result->caveDecisionParameters_ = *decisionParameters;
    auto layerParameters = PerlinF::parse_parameters(*layerHeight);
    if (!layerParameters)
        return std::unexpected(std::move(layerParameters.error()));
    result->layerHeightParameters_ = *layerParameters;
    auto heightParameters = PerlinF::parse_parameters(*caveHeight);
    if (!heightParameters)
        return std::unexpected(std::move(heightParameters.error()));
    result->caveHeightParameters_ = *heightParameters;
    auto floorParameters = PerlinF::parse_parameters(*caveFloor);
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
    float const layerChance = layerDensity_ * layerResolution_;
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
                int x = sector[0] + col;
                float angle = 2 * std::numbers::pi * x / worldWidth_;
                auto& group = columns[col / 4];
                group.xs[col % 4] = (std::cos(angle) * worldWidth_) / (2 * std::numbers::pi);
                group.ys[col % 4] = (std::sin(angle) * worldWidth_) / (2 * std::numbers::pi);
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
                float taperFactor = decision < caveTaperPoint_
                                        ? std::sin((0.5 * std::numbers::pi * decision) /
                                                   caveTaperPoint_)
                                        : 1.0f;
                auto layerHeight = sample(layer.layerHeight, xs[lane], ys[lane]);
                if (!layerHeight)
                    return std::unexpected(std::move(layerHeight.error()));
                int baseY = y + *layerHeight;
                auto caveHeight = sample(layer.caveHeight, xs[lane], ys[lane]);
                if (!caveHeight)
                    return std::unexpected(std::move(caveHeight.error()));
                int ceilingY = baseY + *caveHeight * taperFactor;
                auto caveFloor = sample(layer.caveFloor, xs[lane], ys[lane]);
                if (!caveFloor)
                    return std::unexpected(std::move(caveFloor.error()));
                int floorY = baseY + *caveFloor * taperFactor;
                float halfHeight = std::abs(ceilingY - floorY + 1) / 2.0f;
                float midpointY = (floorY + ceilingY) / 2.0f;

                // Even columns outside this sector affect the empty-cell value.
                result->maxValue = std::max(result->maxValue, halfHeight);
                int const stop = std::min(ceilingY, sector[1] + sectorSize_);
                for (int py = std::max(floorY, sector[1]); py < stop; ++py) {
                    auto index = std::size_t(py - sector[1]) * sectorSize_ + col + lane;
                    auto& value = result->values[index];
                    value = std::max(value, halfHeight - std::abs(midpointY - py));
                }
            }
            if (!decisions)
                return std::unexpected(std::move(decisions.error()));
        }
    }
    return result;
}

}  // namespace Star
