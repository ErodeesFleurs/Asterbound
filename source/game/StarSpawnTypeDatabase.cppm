module;
import std;
import star.string;
import star.set;
import star.format;
import star.json;

import star.vector;
import star.bi_map;
import star.weighted_pool;

namespace Star {
class Assets;

struct SpawnTypeDatabaseExceptionTag {
  static constexpr std::string_view name() { return "SpawnTypeDatabaseException"; }
};
using SpawnTypeDatabaseException = StarError<SpawnTypeDatabaseExceptionTag, StarException>;

struct SpawnParameters {
  enum class Area : std::uint8_t {
    Surface,
    Ceiling,
    Air,
    Liquid,
    Solid
  };

  enum class Region : std::uint8_t {
    All,
    Enclosed,
    Exposed
  };

  enum class Time : std::uint8_t {
    All,
    Day,
    Night
  };

  static std::expected<EnumMap<Area>, StarException> const area_names;
  static std::expected<EnumMap<Region>, StarException> const region_names;
  static std::expected<EnumMap<Time>, StarException> const time_names;

  // Null config constructs SpawnParameters filled with All
  SpawnParameters();
  [[nodiscard]]
  static std::expected<SpawnParameters, StarException> create(Json const& config);
  SpawnParameters(Set<Area> areas, Region region, Time time);

  bool compatible(SpawnParameters const& parameters) const;

  Set<Area> areas;
  Region region;
  Time time;
};

struct SpawnType {
  String type_name;

  Vec2F day_level_adjustment;
  Vec2F night_level_adjustment;

  std::variant<String, WeightedPool<String>> monster_type;
  Json monster_parameters;

  Vec2I group_size;
  float spawn_chance;

  SpawnParameters spawn_parameters;
  std::uint64_t seed_mix;
};

[[nodiscard]]
std::expected<SpawnType, StarException> spawn_type_from_json(Json const& config);

struct SpawnProfile {
  SpawnProfile();
  [[nodiscard]]
  static std::expected<SpawnProfile, StarException> create(Json const& config);
  SpawnProfile(StringSet spawn_types, Json monster_parameters);

  Json to_json() const;

  StringSet spawn_types;
  Json monster_parameters;
};

[[nodiscard]]
std::expected<SpawnProfile, StarException> construct_spawn_profile(Assets const& assets, Json const& config, std::uint64_t seed);

class SpawnTypeDatabase {
  struct ConstructionKey {
    explicit ConstructionKey() = default;
  };

public:
  explicit SpawnTypeDatabase(ConstructionKey) {}

  [[nodiscard]]
  static std::expected<std::shared_ptr<SpawnTypeDatabase>, StarException> create(std::shared_ptr<Assets const> const& assets);

  // The reference remains valid while the caller retains this database generation.
  [[nodiscard]]
  std::expected<std::reference_wrapper<SpawnType const>, StarException> spawn_type(String const& type_name) const &;
  std::expected<std::reference_wrapper<SpawnType const>, StarException> spawn_type(String const&) const && = delete;

private:
  StringMap<SpawnType> m_spawn_types;
};

}

export module star.spawn_type_database;

export namespace Star {
  using ::Star::SpawnTypeDatabaseExceptionTag;
  using ::Star::SpawnTypeDatabaseException;
  using ::Star::SpawnTypeDatabase;
  using ::Star::SpawnParameters;
  using ::Star::SpawnType;
  using ::Star::SpawnProfile;
  using ::Star::spawn_type_from_json;
  using ::Star::construct_spawn_profile;
}
