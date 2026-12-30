module;
import std;
import star.format;
import star.small_vector;
import star.json;
import star.json_schema;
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

    using namespace json_fields;
    struct WormSettings {
        Vec2F countRange, sizeRange, lengthRange;
        float taperDistance;
        Vec2F angleRange;
        float turnChance, turnRate, speed;
        std::int64_t radius;
    } settings;
    constexpr auto SPEC =
        json_read_schema(read_required("numberOfWormsPerSectorRange", &WormSettings::countRange),
                         read_required("wormSizeRange", &WormSettings::sizeRange),
                         read_required("wormLengthRange", &WormSettings::lengthRange),
                         read_required("wormTaperDistance", &WormSettings::taperDistance),
                         read_required("wormAngleRange", &WormSettings::angleRange),
                         read_required("wormTurnChance", &WormSettings::turnChance),
                         read_required("wormTurnRate", &WormSettings::turnRate),
                         read_defaulted("wormSpeed", &WormSettings::speed, 1.0f),
                         read_required("sectorRadius", &WormSettings::radius));
    if (auto fields = SPEC.read_into(config, settings); !fields)
        return std::unexpected(std::move(fields.error()));
    auto const& [numberOfWormsPerSectorRange, wormSizeRange, wormLengthRange, wormTaperDistance,
                 wormAngleRange, wormTurnChance, wormTurnRate, wormSpeed, configuredRadius] = settings;
    float twoPi = std::numbers::pi * 2;

    // determine worms for the neighbouring sectors
    if (configuredRadius < 0 || configuredRadius > std::numeric_limits<int>::max() / sectorSize)
        return std::unexpected(TerrainException("Invalid worm cave sector radius"));
    auto const sectorRadius = sectorSize * configuredRadius;
    if (!std::in_range<int>(std::min(sector[0], sector[1]) - sectorRadius) ||
        !std::in_range<int>(std::max(sector[0], sector[1]) + sectorRadius))
        return std::unexpected(TerrainException("Worm cave neighbors outside tile range"));
    float const extent = static_cast<float>(sectorSize);
    // Widen loop increments past the last neighbor, but keep the original int seed keys.
    for (auto x = sector[0] - sectorRadius; x <= sector[0] + sectorRadius; x += sectorSize)
        for (auto y = sector[1] - sectorRadius; y <= sector[1] + sectorRadius; y += sectorSize) {
            RandomSource rs(static_random_u64(static_cast<int>(x), static_cast<int>(y), seed));
            auto drawnCount =
                rs.uniform_float(numberOfWormsPerSectorRange[0], numberOfWormsPerSectorRange[1]);
            if (!drawnCount)
                return std::unexpected(std::move(drawnCount.error()));
            float numberOfWorms = *drawnCount * commonality;
            if (!fits_tile(numberOfWorms))
                return std::unexpected(TerrainException("Invalid worm cave count"));
            int intNumberOfWorms = static_cast<int>(numberOfWorms);
            if (rs.uniform_float() < (numberOfWorms - static_cast<float>(intNumberOfWorms)))
                intNumberOfWorms++;
            for (int n = 0; n < intNumberOfWorms; ++n) {
                Worm worm;
                auto xOffset = rs.uniform_float(0, extent);
                if (!xOffset)
                    return std::unexpected(std::move(xOffset.error()));
                auto yOffset = rs.uniform_float(0, extent);
                if (!yOffset)
                    return std::unexpected(std::move(yOffset.error()));
                worm.pos =
                    Vec2F(static_cast<float>(x), static_cast<float>(y)) + Vec2F(*xOffset, *yOffset);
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
                taperFactor = static_cast<float>(
                    std::sin(0.5 * std::numbers::pi * worm.length / wormTaperDistance));
            else if (worm.goalLength - worm.length < wormTaperDistance)
                taperFactor = static_cast<float>(std::sin(
                    0.5 * std::numbers::pi * (worm.goalLength - worm.length) / wormTaperDistance));
            wormRadius *= taperFactor;

            // Distant worms must still turn and advance. Reject only their
            // brush, retaining floor(offset + position) even at negative seams.
            float size = std::ceil(wormRadius);
            // A unit brush step cannot advance past 2^24 in single precision.
            if (size >= 0x1p24f)
                return std::unexpected(TerrainException("Worm cave brush exceeds unit-step range"));
            if (double(worm.pos[0] + size) >= sector[0] && double(worm.pos[0] - size) < endX &&
                double(worm.pos[1] + size) >= sector[1] && double(worm.pos[1] - size) < endY) {
                for (float dy = -size; dy <= size; dy += 1) {
                    double const y = std::floor(dy + worm.pos[1]);
                    if (y < sector[1] || y >= endY)
                        continue;
                    auto row = std::size_t(static_cast<int>(y) - sector[1]) * sectorSize;
                    for (float dx = -size; dx <= size; dx += 1) {
                        double const x = std::floor(dx + worm.pos[0]);
                        if (x < sector[0] || x >= endX)
                            continue;
                        float m = std::sqrt((dx * dx) + (dy * dy));
                        if (m <= wormRadius) {
                            auto& value = result->values[row + (static_cast<int>(x) - sector[0])];
                            value = std::max(value > 0 ? value : -result->maxValue, wormRadius - m);
                        }
                    }
                }
            }

            // move the worm, slowing down a bit as we reach the ends to reduce
            // stutter
            float thisSpeed = std::max(0.75f, wormSpeed * taperFactor);
            worm.pos += Vec2F::with_angle(worm.angle) * thisSpeed;
            float const nextLength = worm.length + thisSpeed;
            if (!(nextLength > worm.length))
                return std::unexpected(TerrainException("Worm cave length cannot advance"));
            worm.length = nextLength;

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
    auto result = std::make_shared<WormCaveSelector>(ConstructionKey{}, config, parameters,
                                                     static_cast<int>(*sectorSize));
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
