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

    static constexpr auto area_names = sorted_enum_names(
        std::to_array<std::pair<Area, std::string_view>>({{Area::Surface, "surface"},
                                                          {Area::Ceiling, "ceiling"},
                                                          {Area::Air, "air"},
                                                          {Area::Liquid, "liquid"},
                                                          {Area::Solid, "solid"}}));
    static constexpr auto region_names =
        sorted_enum_names(std::to_array<std::pair<Region, std::string_view>>(
            {{Region::All, "all"}, {Region::Enclosed, "enclosed"}, {Region::Exposed, "exposed"}}));
    static constexpr auto time_names =
        sorted_enum_names(std::to_array<std::pair<Time, std::string_view>>(
            {{Time::All, "all"}, {Time::Day, "day"}, {Time::Night, "night"}}));

    class AreaMask {
    public:
        constexpr void insert(Area area) {
            m_bits |= bit(area);
        }
        constexpr bool contains(Area area) const {
            return (m_bits & bit(area)) != 0;
        }
        constexpr bool empty() const {
            return m_bits == 0;
        }
        constexpr bool intersects(AreaMask other) const {
            return (m_bits & other.m_bits) != 0;
        }
    private:
        static_assert(std::to_underlying(area_names.back().first) + 1u == area_names.size());
        static_assert(area_names.size() <= std::numeric_limits<std::uint8_t>::digits);

        static constexpr std::uint8_t bit(Area area) {
            auto const index = std::to_underlying(area);
            return index < area_names.size() ? static_cast<std::uint8_t>(1u << index) : 0;
        }

        std::uint8_t m_bits = 0;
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

    AreaMask areas = all_areas();
    Region region = Region::All;
    Time time = Time::All;
private:
    static constexpr AreaMask all_areas() {
        AreaMask result;
        for (auto const& entry : area_names)
            result.insert(entry.first);
        return result;
    }
};

struct SpawnType {
    Vec2F day_level_adjustment;
    Vec2F night_level_adjustment;

    std::variant<String, WeightedPool<String>> monster_type;
    Json monster_parameters;

    Vec2I group_size;
    float spawn_chance;

    SpawnParameters spawn_parameters;
    std::uint64_t seed_mix;
};

struct SpawnProfile {
    [[nodiscard]]
    static std::expected<SpawnProfile, StarException> create(Json const& config);

    Json to_json() const;

    StringSet spawn_types;
    Json monster_parameters;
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
    mutable std::mutex m_mutex;
    mutable std::shared_ptr<Generation> m_generation;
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
    spawn_type(String const& type_name) const&;
    std::expected<std::reference_wrapper<SpawnType const>, StarException>
    spawn_type(String const&) const&& = delete;
private:
    StringMap<SpawnType> m_spawn_types;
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
