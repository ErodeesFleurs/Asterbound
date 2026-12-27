module;
import std;
import star.format;
import star.small_vector;
import star.json;
import star.json_codec;
import star.string;
import star.json_extra;

import star.vector;
import star.random;
import star.math_common;

export module star.terrain_worm_cave;
import star.terrain_database;

import star.static_random;
export namespace Star {

class WormCaveSelector : public TerrainSelector {
public:
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<WormCaveSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    WormCaveSelector(ConstructionKey, Json const& config,
                     TerrainSelectorParameters const& parameters, int sectorSize)
        : TerrainSelector(NAME, config, parameters),
          sectorSize_(sectorSize) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_cave(int x, int y, CaveContext& context) const override;
private:
    [[nodiscard]] std::expected<std::shared_ptr<CaveSector const>, StarException>
    create_sector_(Vec2I sector) const;

    int sectorSize_;
    CaveCache<Vec2I, CaveSector> cache_;
};

}  // namespace Star

namespace Star {

std::string_view const WormCaveSelector::NAME = "wormcave";

std::expected<std::shared_ptr<TerrainSelector::CaveSector const>, StarException>
WormCaveSelector::create_sector_(Vec2I sector) const {
    int const sectorSize = sectorSize_;
    std::size_t const seed = parameters.seed;
    float const commonality = parameters.commonality;
    struct Worm {
        Vec2F pos;
        float angle;
        float goalAngle;
        float size;
        float length;
        float goalLength;
    };
    SmallVector<Worm, 16> worms;

    auto readRange = [&](String const& name) -> std::expected<Vec2F, StarException> {
        auto value = config.get(name);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return value->as<Vec2F>();
    };
    auto countRange = readRange("numberOfWormsPerSectorRange");
    if (!countRange)
        return std::unexpected(std::move(countRange.error()));
    Vec2F numberOfWormsPerSectorRange = *countRange;
    auto sizeRange = readRange("wormSizeRange");
    if (!sizeRange)
        return std::unexpected(std::move(sizeRange.error()));
    Vec2F wormSizeRange = *sizeRange;
    auto lengthRange = readRange("wormLengthRange");
    if (!lengthRange)
        return std::unexpected(std::move(lengthRange.error()));
    Vec2F wormLengthRange = *lengthRange;
    auto taperDistance = config.get<float>("wormTaperDistance");
    if (!taperDistance)
        return std::unexpected(std::move(taperDistance.error()));
    float wormTaperDistance = *taperDistance;
    auto angleRange = readRange("wormAngleRange");
    if (!angleRange)
        return std::unexpected(std::move(angleRange.error()));
    Vec2F wormAngleRange = *angleRange;
    auto turnChance = config.get<float>("wormTurnChance");
    if (!turnChance)
        return std::unexpected(std::move(turnChance.error()));
    float wormTurnChance = *turnChance;
    auto turnRate = config.get<float>("wormTurnRate");
    if (!turnRate)
        return std::unexpected(std::move(turnRate.error()));
    float wormTurnRate = *turnRate;
    auto speed = config.get<float>("wormSpeed", 1);
    if (!speed)
        return std::unexpected(std::move(speed.error()));
    float wormSpeed = *speed;

    float twoPi = std::numbers::pi * 2;

    // determine worms for the neighbouring sectors
    auto configuredRadius = config.get<std::int64_t>("sectorRadius");
    if (!configuredRadius)
        return std::unexpected(std::move(configuredRadius.error()));
    int sectorRadius = sectorSize * *configuredRadius;
    for (int x = sector[0] - sectorRadius; x <= sector[0] + sectorRadius; x += sectorSize)
        for (int y = sector[1] - sectorRadius; y <= sector[1] + sectorRadius; y += sectorSize) {
            RandomSource rs(static_random_u64(x, y, seed));
            auto drawnCount =
                rs.uniform_float(numberOfWormsPerSectorRange[0], numberOfWormsPerSectorRange[1]);
            if (!drawnCount)
                return std::unexpected(std::move(drawnCount.error()));
            float numberOfWorms = *drawnCount * commonality;
            int intNumberOfWorms = static_cast<int>(numberOfWorms);
            if (rs.uniform_float() < (numberOfWorms - intNumberOfWorms))
                intNumberOfWorms++;
            for (int n = 0; n < intNumberOfWorms; ++n) {
                Worm worm;
                auto xOffset = rs.uniform_float(0, sectorSize);
                if (!xOffset)
                    return std::unexpected(std::move(xOffset.error()));
                auto yOffset = rs.uniform_float(0, sectorSize);
                if (!yOffset)
                    return std::unexpected(std::move(yOffset.error()));
                worm.pos = Vec2F(x, y) + Vec2F(*xOffset, *yOffset);
                auto angle = rs.uniform_float(wormAngleRange[0], wormAngleRange[1]);
                if (!angle)
                    return std::unexpected(std::move(angle.error()));
                worm.angle = *angle;
                auto goalAngle = rs.uniform_float(wormAngleRange[0], wormAngleRange[1]);
                if (!goalAngle)
                    return std::unexpected(std::move(goalAngle.error()));
                worm.goalAngle = *goalAngle;
                auto size = rs.uniform_float(wormSizeRange[0], wormSizeRange[1]);
                if (!size)
                    return std::unexpected(std::move(size.error()));
                worm.size = *size * commonality;
                worm.length = 0;
                auto length = rs.uniform_float(wormLengthRange[0], wormLengthRange[1]);
                if (!length)
                    return std::unexpected(std::move(length.error()));
                worm.goalLength = *length * commonality;
                worms.push_back(worm);
            }
        }

    auto result = std::make_shared<CaveSector>(sectorSize, sector[0], sector[1]);
    result->maxValue = wormSizeRange[1] / 2;
    int const endX = sector[0] + sectorSize;
    int const endY = sector[1] + sectorSize;
    while (true) {
        bool idle = true;

        for (auto& worm : worms) {
            if (worm.length >= worm.goalLength)
                continue;

            idle = false;

            // taper size
            float wormRadius = worm.size / 2;
            float taperFactor = 1.0f;
            if (worm.length < wormTaperDistance)
                taperFactor = std::sin(0.5 * std::numbers::pi * worm.length / wormTaperDistance);
            else if (worm.goalLength - worm.length < wormTaperDistance)
                taperFactor = std::sin(0.5 * std::numbers::pi * (worm.goalLength - worm.length) /
                                       wormTaperDistance);
            wormRadius *= taperFactor;

            // Distant worms must still turn and advance. Reject only their
            // brush, retaining floor(offset + position) even at negative seams.
            float size = std::ceil(wormRadius);
            if (double(worm.pos[0] + size) >= sector[0] && double(worm.pos[0] - size) < endX &&
                double(worm.pos[1] + size) >= sector[1] && double(worm.pos[1] - size) < endY) {
                for (float dy = -size; dy <= size; dy += 1) {
                    int y = std::floor(dy + worm.pos[1]);
                    if (y < sector[1] || y >= endY)
                        continue;
                    auto row = std::size_t(y - sector[1]) * sectorSize;
                    for (float dx = -size; dx <= size; dx += 1) {
                        int x = std::floor(dx + worm.pos[0]);
                        if (x < sector[0] || x >= endX)
                            continue;
                        float m = std::sqrt((dx * dx) + (dy * dy));
                        if (m <= wormRadius) {
                            auto& value = result->values[row + (x - sector[0])];
                            value = std::max(value > 0 ? value : -result->maxValue, wormRadius - m);
                        }
                    }
                }
            }

            // move the worm, slowing down a bit as we reach the ends to reduce
            // stutter
            float thisSpeed = std::max(0.75f, wormSpeed * taperFactor);
            worm.pos += Vec2F::with_angle(worm.angle) * thisSpeed;
            worm.length += thisSpeed;

            // maybe set new goal angle
            if (static_random_float(worm.pos[0], worm.pos[1], seed, 1) <
                wormTurnChance * thisSpeed) {
                auto goalAngle = static_random_float_range(wormAngleRange[0], wormAngleRange[1],
                                                           worm.pos[0], worm.pos[1], seed, 2);
                if (!goalAngle)
                    return std::unexpected(std::move(goalAngle.error()));
                worm.goalAngle = positive_mod(*goalAngle, twoPi);
            }

            if (worm.angle != worm.goalAngle) {
                // turn the worm toward goal angle
                float angleDifference = worm.goalAngle - worm.angle;

                // stop if we're close enough
                if (std::abs(angleDifference) < wormTurnRate * thisSpeed)
                    worm.angle = worm.goalAngle;
                else {
                    // turn the shortest angular distance
                    if (std::abs(angleDifference) > twoPi)
                        angleDifference = -angleDifference;
                    worm.angle = positive_mod(worm.angle + std::copysign(wormTurnRate * thisSpeed,
                                                                         angleDifference),
                                              twoPi);
                }
            }
        }
        if (idle)
            break;
    }
    return result;
}

std::expected<std::shared_ptr<WormCaveSelector>, StarException>
WormCaveSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    auto sectorSize = config.get<std::uint64_t>("sectorSize", 64);
    if (!sectorSize)
        return std::unexpected(std::move(sectorSize.error()));
    if (!*sectorSize || !std::in_range<int>(*sectorSize))
        return std::unexpected(TerrainException("Invalid worm cave sector size"));
    auto result =
        std::make_shared<WormCaveSelector>(ConstructionKey{}, config, parameters, *sectorSize);
    auto cacheSize = config.get<std::uint64_t>("lruCacheSize", 16);
    if (!cacheSize)
        return std::unexpected(std::move(cacheSize.error()));
    result->cache_.set_capacity(*cacheSize);
    return result;
}

std::expected<float, StarException> WormCaveSelector::get(int x, int y) const {
    return cache_.sample(*this, x, y, sectorSize_, std::nullopt,
                         [&](Vec2I sector) { return create_sector_(sector); });
}

std::expected<float, StarException>
WormCaveSelector::get_cave(int x, int y, CaveContext& context) const {
    if (context.stats)
        ++context.stats->get().worm;
    return cache_.sample(*this, x, y, sectorSize_, context,
                         [&](Vec2I sector) { return create_sector_(sector); });
}

}  // namespace Star
