import std;
import star.asset_path;
import star.assets;
import star.bi_map;
import star.format;
import star.json;
import star.json_extra;
import star.list;
import star.map;
import star.set;
import star.spawn_type_database;
import star.string;
import star.vector;
import star.weighted_pool;

namespace Star {

SpawnParameters::SpawnParameters(Set<Area> areas, Region region, Time time)
    : areas(std::move(areas)), region(region), time(time) {}

SpawnParameters::SpawnParameters()
  : areas{Area::Surface, Area::Ceiling, Area::Air, Area::Liquid, Area::Solid}, region(Region::All), time(Time::All) {}

std::expected<SpawnParameters, StarException> SpawnParameters::create(Json const& config) {
  if (config.is_null())
    return SpawnParameters{};
  SpawnParameters result({}, Region::All, Time::All);
  if (!area_names) return std::unexpected(area_names.error());
  if (!region_names) return std::unexpected(region_names.error());
  if (!time_names) return std::unexpected(time_names.error());
  auto area_name = config.opt_string("area");
  if (!area_name) return std::unexpected(std::move(area_name.error()));
  if (*area_name) {
    if (**area_name == "all")
      result.areas = {Area::Surface, Area::Ceiling, Area::Air, Area::Liquid, Area::Solid};
    else {
      auto area = area_names->get_left(**area_name);
      if (!area) return std::unexpected(std::move(area.error()));
      result.areas.add(area->get());
    }
  } else {
    auto names = config.opt_array("areas");
    if (!names) return std::unexpected(std::move(names.error()));
    if (*names) {
      for (auto const& entry : **names) {
        auto name = entry.to_string();
        if (!name) return std::unexpected(std::move(name.error()));
        auto area = area_names->get_left(*name);
        if (!area) return std::unexpected(std::move(area.error()));
        result.areas.add(area->get());
      }
    }
  }
  auto region_name = config.get_string("region");
  if (!region_name) return std::unexpected(std::move(region_name.error()));
  auto region = region_names->get_left(*region_name);
  if (!region) return std::unexpected(std::move(region.error()));
  result.region = region->get();
  auto time_name = config.get_string("time");
  if (!time_name) return std::unexpected(std::move(time_name.error()));
  auto time = time_names->get_left(*time_name);
  if (!time) return std::unexpected(std::move(time.error()));
  result.time = time->get();
  return result;
}

bool SpawnParameters::compatible(SpawnParameters const& parameters) const {
  return areas.has_intersection(parameters.areas)
      && (region == Region::All || parameters.region == Region::All || region == parameters.region)
      && (time == Time::All || parameters.time == Time::All || time == parameters.time);
}

std::expected<EnumMap<SpawnParameters::Area>, StarException> const SpawnParameters::area_names = EnumMap<Area>::create({
  {Area::Surface, "surface"}, {Area::Ceiling, "ceiling"}, {Area::Air, "air"}, {Area::Liquid, "liquid"}, {Area::Solid, "solid"}});

std::expected<EnumMap<SpawnParameters::Region>, StarException> const SpawnParameters::region_names = EnumMap<Region>::create({
  {Region::All, "all"}, {Region::Enclosed, "enclosed"}, {Region::Exposed, "exposed"}});

std::expected<EnumMap<SpawnParameters::Time>, StarException> const SpawnParameters::time_names = EnumMap<Time>::create({
  {Time::All, "all"}, {Time::Day, "day"}, {Time::Night, "night"}});

std::expected<SpawnType, StarException> spawn_type_from_json(Json const& config) {
  SpawnType result;
  auto name = config.get_string("name");
  if (!name) return std::unexpected(std::move(name.error()));
  result.type_name = std::move(*name);
  auto day_config = config.get("dayLevelAdjustment", JsonArray{0, 0});
  if (!day_config) return std::unexpected(std::move(day_config.error()));
  auto day = json_to_vec2f(*day_config);
  if (!day) return std::unexpected(std::move(day.error()));
  result.day_level_adjustment = *day;
  auto night_config = config.get("nightLevelAdjustment", JsonArray{0, 0});
  if (!night_config) return std::unexpected(std::move(night_config.error()));
  auto night = json_to_vec2f(*night_config);
  if (!night) return std::unexpected(std::move(night.error()));
  result.night_level_adjustment = *night;
  auto monster_config = config.get("monsterType");
  if (!monster_config) return std::unexpected(std::move(monster_config.error()));
  if (monster_config->type() == Json::Type::Array) {
    auto pool = json_to_weighted_pool<String>(*monster_config);
    if (!pool) return std::unexpected(std::move(pool.error()));
    result.monster_type = std::move(*pool);
  } else {
    auto monster_name = monster_config->to_string();
    if (!monster_name) return std::unexpected(std::move(monster_name.error()));
    result.monster_type = std::move(*monster_name);
  }
  auto parameters = config.get("monsterParameters", JsonObject{});
  if (!parameters) return std::unexpected(std::move(parameters.error()));
  result.monster_parameters = std::move(*parameters);
  auto size_config = config.get("groupSize", JsonArray{1, 1});
  if (!size_config) return std::unexpected(std::move(size_config.error()));
  auto size = json_to_vec2i(*size_config);
  if (!size) return std::unexpected(std::move(size.error()));
  result.group_size = *size;
  auto chance = config.get_float("spawnChance");
  if (!chance) return std::unexpected(std::move(chance.error()));
  result.spawn_chance = *chance;
  auto spawn_config = config.get("spawnParameters", {});
  if (!spawn_config) return std::unexpected(std::move(spawn_config.error()));
  auto spawn = SpawnParameters::create(*spawn_config);
  if (!spawn) return std::unexpected(std::move(spawn.error()));
  result.spawn_parameters = std::move(*spawn);
  auto seed = config.get_uint("seedMix", 0);
  if (!seed) return std::unexpected(std::move(seed.error()));
  result.seed_mix = *seed;
  return result;
}

SpawnProfile::SpawnProfile() = default;

std::expected<SpawnProfile, StarException> SpawnProfile::create(Json const& config) {
  auto types_config = config.get("spawnTypes", JsonArray());
  if (!types_config) return std::unexpected(std::move(types_config.error()));
  auto types = json_to_string_set(*types_config);
  if (!types) return std::unexpected(std::move(types.error()));
  auto parameters = config.get("monsterParameters", {});
  if (!parameters) return std::unexpected(std::move(parameters.error()));
  return SpawnProfile(std::move(*types), std::move(*parameters));
}

SpawnProfile::SpawnProfile(StringSet spawn_types, Json monster_parameters)
  : spawn_types(std::move(spawn_types)), monster_parameters(std::move(monster_parameters)) {}

Json SpawnProfile::to_json() const {
  return JsonObject{
    {"spawnTypes", json_from_string_set(spawn_types)},
    {"monsterParameters", monster_parameters}
  };
}

std::expected<SpawnProfile, StarException> construct_spawn_profile(Assets const& assets, Json const& config, std::uint64_t seed) {
  SpawnProfile result;
  auto common_groups = assets.json("/spawning.config:spawnGroups");
  if (!common_groups) return std::unexpected(assets.with_asset_context(std::move(common_groups.error()), "/spawning.config:spawnGroups", "Loading common spawn groups"));
  auto groups = config.get_array("groups", JsonArray());
  if (!groups) return std::unexpected(std::move(groups.error()));
  for (auto const& group : *groups) {
    auto pool_config = group.get("pool");
    if (!pool_config) return std::unexpected(std::move(pool_config.error()));
    bool common_pool = false;
    if (pool_config->can_convert(Json::Type::String)) {
      auto name = pool_config->to_string();
      if (!name) return std::unexpected(std::move(name.error()));
      auto common = common_groups->get(*name);
      if (!common) return std::unexpected(assets.with_asset_context(std::move(common.error()), "/spawning.config:spawnGroups", "Loading common spawn group"));
      pool_config = std::move(common);
      common_pool = true;
    }
    auto pool = json_to_weighted_pool<String>(*pool_config);
    if (!pool) {
      if (common_pool)
        return std::unexpected(assets.with_asset_context(std::move(pool.error()), "/spawning.config:spawnGroups", "Loading common spawn group"));
      return std::unexpected(std::move(pool.error()));
    }
    auto count = group.get_uint("select");
    if (!count) return std::unexpected(std::move(count.error()));
    result.spawn_types.insert_range(pool->select_unique(*count, ++seed));
  }
  auto parameters = config.get_object("monsterParameters", JsonObject());
  if (!parameters) return std::unexpected(std::move(parameters.error()));
  result.monster_parameters = std::move(*parameters);
  return result;
}

std::expected<std::shared_ptr<SpawnTypeDatabase>, StarException> SpawnTypeDatabase::create(std::shared_ptr<Assets const> const& assets) {
  auto result = std::make_shared<SpawnTypeDatabase>(ConstructionKey{});
  auto files = assets->scan_extension("spawntypes");
  if (!files) return std::unexpected(std::move(files.error()));
  auto queued = assets->queue_jsons(files->get());
  if (!queued) return std::unexpected(std::move(queued.error()));
  std::uint64_t seed_mix = 0;
  for (auto const& path : files->get()) {
    auto const& file = path.string();
    auto read_file = [&]() -> std::expected<void, StarException> {
      auto config = assets->json(file);
      if (!config)
        return std::unexpected(std::move(config.error()));
      auto entries = config->iterate_array();
      if (!entries)
        return std::unexpected(std::move(entries.error()));
      for (auto const& entry : *entries) {
        auto type = spawn_type_from_json(entry);
        if (!type)
          return std::unexpected(std::move(type.error()));
        auto has_seed_mix = entry.contains("seedMix");
        if (!has_seed_mix)
          return std::unexpected(std::move(has_seed_mix.error()));
        if (!*has_seed_mix)
          type->seed_mix = ++seed_mix;
        if (!result->m_spawn_types.try_emplace(type->type_name, std::move(*type)).second)
          return std::unexpected(SpawnTypeDatabaseException::format("Duplicate spawnType named '{}' in config file '{}'", type->type_name, file));
      }
      return {};
    };
    auto loaded = read_file();
    if (!loaded)
      return std::unexpected(SpawnTypeDatabaseException(Star::format("Error reading spawnType config file {}", file), assets->with_asset_context(std::move(loaded.error()), file, "Loading spawn types")));
  }
  return result;
}

std::expected<std::reference_wrapper<SpawnType const>, StarException> SpawnTypeDatabase::spawn_type(String const& type_name) const & {
  if (auto type = m_spawn_types.find_ref(type_name))
    return *type;
  return std::unexpected(SpawnTypeDatabaseException::format("No such spawnType '{}'", type_name));
}

}
