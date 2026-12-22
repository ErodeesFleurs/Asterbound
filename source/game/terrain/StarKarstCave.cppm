module;
import std;
import star.format;
import star.list;
import star.json;
import star.json_extra;

import star.ordered_map;
import star.lru_cache;
import star.vector;
import star.bi_map;
import star.random;
import star.perlin;
import star.game_types;
import star.logging;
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
private:
    struct LayerPerlins {
        PerlinF caveDecision;
        PerlinF layerHeight;
        PerlinF caveHeight;
        PerlinF caveFloor;
    };

    struct Sector {
        Sector(KarstCaveSelector const& parent, Vec2I sector)
            : parent(parent),
              sector(sector),
              values(square(parent.sectorSize_)) {}
        [[nodiscard]] static std::expected<Sector, StarException>
        create(KarstCaveSelector const& parent, Vec2I sector);

        float get(int x, int y) const;

        bool inside(int x, int y);
        void set(int x, int y, float value);

        std::reference_wrapper<KarstCaveSelector const> parent;
        Vec2I sector;
        List<float> values;

        float maxValue = 0;
    };

    [[nodiscard]] std::expected<std::shared_ptr<LayerPerlins const>, StarException>
    layer_perlins_(int y) const;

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

    mutable HashLruCache<int, std::shared_ptr<LayerPerlins const>> layerCache_;
    mutable std::mutex layerCacheMutex_;
    mutable HashLruCache<Vec2I, Sector> sectorCache_;
    mutable std::mutex sectorCacheMutex_;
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
    result->sectorSize_ = *sectorSize;
    auto layerResolution = config.get<std::int64_t>("layerResolution");
    if (!layerResolution)
        return std::unexpected(std::move(layerResolution.error()));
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
    Vec2I key = Vec2I(x - positive_mod(x, sectorSize_), y - positive_mod(y, sectorSize_));
    {
        std::lock_guard lock(sectorCacheMutex_);
        if (auto cached = sectorCache_.find_ref(key))
            return cached->get().get(x, y);
    }

    auto sector = Sector::create(*this, key);
    if (!sector)
        return std::unexpected(std::move(sector.error()));
    auto value = sector->get(x, y);
    {
        // Generated sectors are pure for an immutable selector; publish after computing.
        std::lock_guard lock(sectorCacheMutex_);
        (void)sectorCache_.get(key, [&sector](Vec2I const&) { return std::move(*sector); });
    }
    return value;
}

std::expected<KarstCaveSelector::Sector, StarException>
KarstCaveSelector::Sector::create(KarstCaveSelector const& parent, Vec2I sector) {
    Sector result(parent, sector);

    for (int y = sector[1] - parent.bufferHeight_;
         y < sector[1] + parent.sectorSize_ + parent.bufferHeight_; y++) {
        float layerChance = parent.layerDensity_ * parent.layerResolution_;
        // determine whether this layer has caves
        if (y % parent.layerResolution_ == 0 &&
            static_random_float(parent.seed_, y) <= layerChance) {
            auto perlins = parent.layer_perlins_(y);
            if (!perlins)
                return std::unexpected(std::move(perlins.error()));
            LayerPerlins const& layer = **perlins;

            // carve out cave layer
            for (int x = sector[0]; x < sector[0] + parent.sectorSize_; x++) {
                // use wrapping noise
                float noiseAngle = 2 * std::numbers::pi * x / parent.worldWidth_;
                float noiseX = (std::cos(noiseAngle) * parent.worldWidth_) / (2 * std::numbers::pi);
                float noiseY = (std::sin(noiseAngle) * parent.worldWidth_) / (2 * std::numbers::pi);

                // determine where caves be at
                auto caveDecision = layer.caveDecision.get(noiseX, noiseY);
                if (!caveDecision)
                    return std::unexpected(std::move(caveDecision.error()));
                float isThereACaveHere = *caveDecision;
                if (isThereACaveHere > 0) {
                    float taperFactor = isThereACaveHere < parent.caveTaperPoint_
                                            ? std::sin((0.5 * std::numbers::pi * isThereACaveHere) /
                                                       parent.caveTaperPoint_)
                                            : 1.0f;

                    auto layerHeight = layer.layerHeight.get(noiseX, noiseY);
                    if (!layerHeight)
                        return std::unexpected(std::move(layerHeight.error()));
                    int baseY = y + *layerHeight;
                    auto caveHeight = layer.caveHeight.get(noiseX, noiseY);
                    if (!caveHeight)
                        return std::unexpected(std::move(caveHeight.error()));
                    int ceilingY = baseY + *caveHeight * taperFactor;
                    auto caveFloor = layer.caveFloor.get(noiseX, noiseY);
                    if (!caveFloor)
                        return std::unexpected(std::move(caveFloor.error()));
                    int floorY = baseY + *caveFloor * taperFactor;
                    float halfHeight = std::abs(ceilingY - floorY + 1) / 2.0f;
                    float midpointY = (floorY + ceilingY) / 2.0f;

                    result.maxValue = std::max(result.maxValue, halfHeight);

                    for (int pointY = floorY; pointY < ceilingY; pointY++)
                        if (result.inside(x, pointY))
                            result.set(x, pointY,
                                       std::max(result.get(x, pointY),
                                                halfHeight - std::abs(midpointY - pointY)));
                }
            }
        }
    }
    return result;
}

float KarstCaveSelector::Sector::get(int x, int y) const {
    auto val = values[(x - sector[0]) + parent.get().sectorSize_ * (y - sector[1])];
    if (val > 0)
        return val;
    else
        return -maxValue;
}

bool KarstCaveSelector::Sector::inside(int x, int y) {
    int localX = x - sector[0];
    if (localX < 0 || localX >= parent.get().sectorSize_)
        return false;
    int localY = y - sector[1];
    if (localY < 0 || localY >= parent.get().sectorSize_)
        return false;
    return true;
}

void KarstCaveSelector::Sector::set(int x, int y, float value) {
    values[(x - sector[0]) + parent.get().sectorSize_ * (y - sector[1])] = value;
}

std::expected<std::shared_ptr<KarstCaveSelector::LayerPerlins const>, StarException>
KarstCaveSelector::layer_perlins_(int y) const {
    {
        std::lock_guard lock(layerCacheMutex_);
        if (auto cached = layerCache_.find_ref(y))
            return cached->get();
    }

    auto layer = std::make_shared<LayerPerlins>();
    layer->caveDecision =
        PerlinF(caveDecisionParameters_, static_random_u64(y, seed_, "CaveDecision"));
    layer->layerHeight =
        PerlinF(layerHeightParameters_, static_random_u64(y, seed_, "LayerHeightVariation"));
    layer->caveHeight =
        PerlinF(caveHeightParameters_, static_random_u64(y, seed_, "CaveHeightVariation"));
    layer->caveFloor =
        PerlinF(caveFloorParameters_, static_random_u64(y, seed_, "CaveFloorVariation"));
    std::shared_ptr<LayerPerlins const> shared = std::move(layer);
    {
        // Layer noise recipes are pure for an immutable selector; publish after computing.
        std::lock_guard lock(layerCacheMutex_);
        auto cached = layerCache_.get(y, [&shared](int const&) { return shared; });
        if (!cached)
            return std::unexpected(std::move(cached.error()));
        return cached->get();
    }
}

}  // namespace Star
