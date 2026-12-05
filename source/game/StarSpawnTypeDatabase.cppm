module;
import std;
import star.string;
import star.format;
import star.json;

import star.vector;
import star.bi_map;
import star.weighted_pool;

namespace Star {
class Assets;

struct SpawnTypeDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "SpawnTypeDatabaseException";
    }
};
using SpawnTypeDatabaseException = StarError<SpawnTypeDatabaseExceptionTag, StarException>;

struct SpawnParameters {
    enum class Area : std::uint8_t { Surface, Ceiling, Air, Liquid, Solid };

    enum class Region : std::uint8_t { All, Enclosed, Exposed };

    enum class Time : std::uint8_t { All, Day, Night };

    static constexpr auto AREA_NAMES = sorted_enum_names(
        std::to_array<std::pair<Area, std::string_view>>({{Area::Surface, "surface"},
                                                          {Area::Ceiling, "ceiling"},
                                                          {Area::Air, "air"},
                                                          {Area::Liquid, "liquid"},
                                                          {Area::Solid, "solid"}}));
    static constexpr auto REGION_NAMES =
        sorted_enum_names(std::to_array<std::pair<Region, std::string_view>>(
            {{Region::All, "all"}, {Region::Enclosed, "enclosed"}, {Region::Exposed, "exposed"}}));
    static constexpr auto TIME_NAMES =
        sorted_enum_names(std::to_array<std::pair<Time, std::string_view>>(
            {{Time::All, "all"}, {Time::Day, "day"}, {Time::Night, "night"}}));

    class AreaMask {
    public:
        constexpr void insert(Area area) {
            bits_ |= bit_(area);
        }
        constexpr bool contains(Area area) const {
            return (bits_ & bit_(area)) != 0;
        }
        constexpr bool empty() const {
            return bits_ == 0;
        }
        constexpr bool intersects(AreaMask other) const {
            return (bits_ & other.bits_) != 0;
        }
    private:
        static_assert(std::to_underlying(AREA_NAMES.back().first) + 1u == AREA_NAMES.size());
        static_assert(AREA_NAMES.size() <= std::numeric_limits<std::uint8_t>::digits);

        static constexpr std::uint8_t bit_(Area area) {
            auto const index = std::to_underlying(area);
            return index < AREA_NAMES.size() ? static_cast<std::uint8_t>(1u << index) : 0;
        }

        std::uint8_t bits_ = 0;
    };

    // Null config uses the default: all areas, regions, and times.
    constexpr SpawnParameters() = default;
    [[nodiscard]]
    static std::expected<SpawnParameters, StarException> create(Json const& config);
    constexpr SpawnParameters(AreaMask areas, Region region, Time time)
        : areas(areas),
          region(region),
          time(time) {}

    constexpr bool compatible(SpawnParameters const& parameters) const {
        return areas.intersects(parameters.areas) &&
               (region == Region::All || parameters.region == Region::All ||
                region == parameters.region) &&
               (time == Time::All || parameters.time == Time::All || time == parameters.time);
    }

    AreaMask areas = all_areas_();
    Region region = Region::All;
    Time time = Time::All;
private:
    static constexpr AreaMask all_areas_() {
        AreaMask result;
        for (auto const& entry : AREA_NAMES)
            result.insert(entry.first);
        return result;
    }
};

struct SpawnType {
    Vec2F dayLevelAdjustment;
    Vec2F nightLevelAdjustment;

    std::variant<String, WeightedPool<String>> monsterType;
    Json monsterParameters;

    Vec2I groupSize;
    float spawnChance;

    SpawnParameters spawnParameters;
    std::uint64_t seedMix;
};

struct SpawnProfile {
    [[nodiscard]]
    static std::expected<SpawnProfile, StarException> create(Json const& config);

    Json to_json() const;

    StringSet spawnTypes;
    Json monsterParameters;
};

class SpawnProfileCache;

[[nodiscard]]
std::expected<SpawnProfile, StarException>
construct_spawn_profile(std::shared_ptr<Assets const> const& assets, Json const& config,
                        std::uint64_t seed, SpawnProfileCache const& cache);

// Own one cache per biome catalog. Pools are lazy and scoped to the supplied Assets generation.
class SpawnProfileCache {
    friend std::expected<SpawnProfile, StarException>
    construct_spawn_profile(std::shared_ptr<Assets const> const&, Json const&, std::uint64_t,
                            SpawnProfileCache const&);

    struct Generation;
    mutable std::mutex mutex_;
    mutable std::shared_ptr<Generation> generation_;
};

class SpawnTypeDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit SpawnTypeDatabase(ConstructionKey) {}

    [[nodiscard]]
    static std::expected<std::shared_ptr<SpawnTypeDatabase>, StarException>
    create(Assets const& assets);

    // The reference remains valid while the caller retains this database generation.
    [[nodiscard]]
    std::expected<std::reference_wrapper<SpawnType const>, StarException>
    spawn_type(String const& typeName) const&;
    std::expected<std::reference_wrapper<SpawnType const>, StarException>
    spawn_type(String const&) const&& = delete;
private:
    StringMap<SpawnType> spawnTypes_;
};

}  // namespace Star

export module star.spawn_type_database;

export namespace Star {
using ::Star::SpawnTypeDatabaseExceptionTag;
using ::Star::SpawnTypeDatabaseException;
using ::Star::SpawnTypeDatabase;
using ::Star::SpawnParameters;
using ::Star::SpawnType;
using ::Star::SpawnProfile;
using ::Star::SpawnProfileCache;
using ::Star::construct_spawn_profile;
}  // namespace Star
