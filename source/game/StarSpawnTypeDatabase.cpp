import std;
import star.asset_path;
import star.assets;
import star.bi_map;
import star.format;
import star.json;
import star.json_extra;
import star.list;
import star.map;
import star.math_common;
import star.set;
import star.spawn_type_database;
import star.string;
import star.vector;
import star.weighted_pool;

namespace Star {

std::expected<SpawnParameters, StarException> SpawnParameters::create(Json const& config) {
    if (config.is_null())
        return SpawnParameters{};
    AreaMask areas;
    auto area_config = config.find("area");
    if (!area_config)
        return std::unexpected(std::move(area_config.error()));
    if (*area_config && !(*area_config)->get().is_null()) {
        auto name = (*area_config)->get().string_ptr();
        if (!name)
            return std::unexpected(std::move(name.error()));
        // Only this exact scalar spelling is a wildcard; a scalar overrides the array.
        if (**name == "all")
            areas = all_areas();
        else {
            auto area = enum_value<area_names>(**name);
            if (!area)
                return std::unexpected(std::move(area.error()));
            areas.insert(*area);
        }
    } else {
        auto areas_config = config.find("areas");
        if (!areas_config)
            return std::unexpected(std::move(areas_config.error()));
        if (*areas_config && !(*areas_config)->get().is_null()) {
            auto names = (*areas_config)->get().array_ptr();
            if (!names)
                return std::unexpected(std::move(names.error()));
            for (auto const& entry : **names) {
                auto name = entry.string_ptr();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto area = enum_value<area_names>(**name);
                if (!area)
                    return std::unexpected(std::move(area.error()));
                areas.insert(*area);
            }
        }
    }
    auto required_name = [&config](String const& key) {
        return config.get(key).and_then([](Json const& value) { return value.string_ptr(); });
    };
    auto region_name = required_name("region");
    if (!region_name)
        return std::unexpected(std::move(region_name.error()));
    auto region = enum_value<region_names>(**region_name);
    if (!region)
        return std::unexpected(std::move(region.error()));
    auto time_name = required_name("time");
    if (!time_name)
        return std::unexpected(std::move(time_name.error()));
    auto time = enum_value<time_names>(**time_name);
    if (!time)
        return std::unexpected(std::move(time.error()));
    return SpawnParameters(areas, *region, *time);
}

namespace {

std::expected<double, StarException> float_in_range(Json const& value) {
    auto number = value.to_double();
    if (!number)
        return std::unexpected(std::move(number.error()));
    if (!is_finite(*number) || std::abs(*number) > std::numeric_limits<float>::max())
        return std::unexpected(SpawnTypeDatabaseException("Expected a finite float"));
    return *number;
}

std::expected<int, StarException> member_count(Json const& value) {
    auto number = value.exact_int();
    if (!number || *number < 0 || !std::in_range<int>(*number))
        return std::unexpected(
            SpawnTypeDatabaseException("Expected a nonnegative integer in range"));
    return static_cast<int>(*number);
}

template <typename T>
concept spawn_range_component = std::same_as<T, int> || std::same_as<T, float>;

template <spawn_range_component T>
std::expected<Vector<T, 2>, StarException> read_range(JsonObject const& object, String const& field,
                                                      Vector<T, 2> fallback) {
    auto value = object.find_ref(field);
    if (!value)
        return fallback;
    auto entries = value->get().array_ptr();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    if ((*entries)->size() != 2)
        return std::unexpected(SpawnTypeDatabaseException("Expected a two-element range"));
    auto decode = [](Json const& endpoint) {
        if constexpr (std::same_as<T, int>)
            return member_count(endpoint);
        else
            return float_in_range(endpoint);
    };
    auto low = decode((**entries)[0]);
    if (!low)
        return std::unexpected(std::move(low.error()));
    auto high = decode((**entries)[1]);
    if (!high)
        return std::unexpected(std::move(high.error()));
    if (*low > *high)
        return std::unexpected(SpawnTypeDatabaseException("Range endpoints are reversed"));
    return Vector<T, 2>(static_cast<T>(*low), static_cast<T>(*high));
}

std::expected<std::variant<String, WeightedPool<String>>, StarException>
read_monster_type(Json const& value) {
    if (value.is_type(Json::Type::Array)) {
        auto pool = json_to_weighted_pool<String>(value);
        if (!pool)
            return std::unexpected(std::move(pool.error()));
        if (pool->empty() ||
            std::ranges::any_of(pool->items(), [](WeightedPool<String>::value_type const& entry) {
                return entry.second.empty();
            }))
            return std::unexpected(
                SpawnTypeDatabaseException("Expected a nonempty pool of named monsters"));
        return std::move(*pool);
    }
    auto name = value.to_string();
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (name->empty())
        return std::unexpected(SpawnTypeDatabaseException("Expected a nonempty monster name"));
    return std::move(*name);
}

std::expected<SpawnType, StarException>
read_spawn_type(Json const& config, JsonObject const& object, std::uint64_t& automatic_seed) {
    auto day = read_range(object, "dayLevelAdjustment", Vec2F(0, 0));
    if (!day)
        return std::unexpected(std::move(day.error()).with_context("dayLevelAdjustment"));
    auto night = read_range(object, "nightLevelAdjustment", Vec2F(0, 0));
    if (!night)
        return std::unexpected(std::move(night.error()).with_context("nightLevelAdjustment"));
    auto monster = config.get("monsterType").and_then(read_monster_type);
    if (!monster)
        return std::unexpected(std::move(monster.error()).with_context("monsterType"));
    auto parameters = object.find_ref("monsterParameters");
    auto size = read_range(object, "groupSize", Vec2I(1, 1));
    if (!size)
        return std::unexpected(std::move(size.error()).with_context("groupSize"));
    auto chance = config.get("spawnChance").and_then(float_in_range);
    if (!chance)
        return std::unexpected(std::move(chance.error()).with_context("spawnChance"));
    auto restrictions = object.find_ref("spawnParameters");
    auto spawn = restrictions ? SpawnParameters::create(restrictions->get())
                              : std::expected<SpawnParameters, StarException>{std::in_place};
    if (!spawn)
        return std::unexpected(std::move(spawn.error()).with_context("spawnParameters"));
    auto seed = object.find_ref("seedMix");
    std::uint64_t mix = 0;
    if (!seed) {
        mix = ++automatic_seed;
    } else if (!seed->get().is_null()) {
        auto decoded = seed->get().to_uint();
        if (!decoded)
            return std::unexpected(std::move(decoded.error()).with_context("seedMix"));
        mix = *decoded;
    }
    // Explicit JSON null is distinct from an absent monsterParameters field.
    static Json const empty_parameters = JsonObject{};
    return SpawnType{*day,
                     *night,
                     std::move(*monster),
                     parameters ? parameters->get() : empty_parameters,
                     *size,
                     static_cast<float>(*chance),
                     std::move(*spawn),
                     mix};
}

}  // namespace

std::expected<SpawnProfile, StarException> SpawnProfile::create(Json const& config) {
    auto types = config.find("spawnTypes");
    if (!types)
        return std::unexpected(std::move(types.error()));
    SpawnProfile profile;
    if (*types) {
        auto names = json_to_string_set((*types)->get());
        if (!names)
            return std::unexpected(std::move(names.error()));
        profile.spawn_types = std::move(*names);
    }
    auto parameters = config.get("monsterParameters", {});
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    profile.monster_parameters = std::move(*parameters);
    return profile;
}

Json SpawnProfile::to_json() const {
    return JsonObject{{"spawnTypes", json_from_string_set(spawn_types)},
                      {"monsterParameters", monster_parameters}};
}

namespace {

using SpawnGroupPool = WeightedPool<String>;
using SharedSpawnGroupPool = std::shared_ptr<SpawnGroupPool const>;

struct ParsedSpawnProfile {
    struct Group {
        SpawnGroupPool::size_type count;
        std::variant<SpawnGroupPool, SharedSpawnGroupPool> pool;
    };

    List<Group> groups;
    Json monster_parameters;

    SpawnProfile sample(std::uint64_t seed) const {
        SpawnProfile result;
        for (auto const& [count, pool] : groups) {
            auto const& entries = std::holds_alternative<SpawnGroupPool>(pool)
                                      ? std::get<SpawnGroupPool>(pool)
                                      : *std::get<SharedSpawnGroupPool>(pool);
            result.spawn_types.insert_range(entries.select_unique(count, ++seed));
        }
        result.monster_parameters = monster_parameters;
        return result;
    }
};

template <typename ResolveNamedPool>
std::expected<ParsedSpawnProfile, StarException>
parse_spawn_profile(Json const& config, ResolveNamedPool&& resolve_named_pool) {
    ParsedSpawnProfile result;
    auto groups = config.find("groups");
    if (!groups)
        return std::unexpected(std::move(groups.error()));
    if (*groups && !(*groups)->get().is_null()) {
        auto entries = (*groups)->get().array_ptr();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        result.groups.reserve((*entries)->size());
        for (auto const& group : **entries) {
            auto pool_config = group.get("pool");
            if (!pool_config)
                return std::unexpected(std::move(pool_config.error()));
            auto read_pool =
                [&]() -> std::expected<decltype(ParsedSpawnProfile::Group::pool), StarException> {
                if (pool_config->type() == Json::Type::String)
                    return resolve_named_pool(**pool_config->string_ptr());
                return json_to_weighted_pool<String>(*pool_config);
            };
            auto pool = read_pool();
            if (!pool)
                return std::unexpected(std::move(pool.error()));
            auto count = group.get_uint("select");
            if (!count)
                return std::unexpected(std::move(count.error()));
            result.groups.emplace_back(static_cast<SpawnGroupPool::size_type>(*count),
                                       std::move(*pool));
        }
    }

    auto parameters = config.find("monsterParameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (*parameters && !(*parameters)->get().is_null()) {
        auto const& value = (*parameters)->get();
        if (value.type() != Json::Type::Object)
            return std::unexpected(std::move(value.object_ptr().error()));
        result.monster_parameters = value;
    } else {
        static Json const empty_parameters = JsonObject{};
        result.monster_parameters = empty_parameters;
    }
    return result;
}

}  // namespace

struct SpawnProfileCache::Generation {
    Generation(std::shared_ptr<Assets const> const& assets, std::uint64_t epoch)
        : assets(assets),
          epoch(epoch) {}

    std::weak_ptr<Assets const> assets;
    std::uint64_t epoch;
    StringMap<SharedSpawnGroupPool> named_pools;
    // Json containers are immutable and shared, so identity avoids hashing or copying their contents.
    std::unordered_map<std::shared_ptr<JsonObject const>, std::shared_ptr<ParsedSpawnProfile const>>
        profiles;
};

std::expected<SpawnProfile, StarException>
construct_spawn_profile(std::shared_ptr<Assets const> const& assets, Json const& config,
                        std::uint64_t seed, SpawnProfileCache const& cache) {
    if (config.type() != Json::Type::Object)
        return std::unexpected(std::move(config.find("groups").error()));
    auto key = *config.object_ptr();

    for (;;) {
        auto epoch = assets->reload_epoch();
        std::shared_ptr<SpawnProfileCache::Generation> generation;
        std::shared_ptr<SpawnProfileCache::Generation> retired;
        std::shared_ptr<ParsedSpawnProfile const> parsed;
        {
            std::lock_guard lock(cache.m_mutex);
            if (cache.m_generation && !cache.m_generation->assets.owner_before(assets) &&
                !assets.owner_before(cache.m_generation->assets)) {
                if (cache.m_generation->epoch > epoch)
                    continue;  // Another call already saw the reload.
                if (cache.m_generation->epoch == epoch)
                    generation = cache.m_generation;
            }
            if (!generation) {
                generation = std::make_shared<SpawnProfileCache::Generation>(assets, epoch);
                retired = std::exchange(cache.m_generation, generation);
            }
            auto found = generation->profiles.find(key);
            if (found != generation->profiles.end())
                parsed = found->second;
        }
        retired.reset();
        if (parsed)
            return parsed->sample(seed);

        std::optional<Json> common_groups;
        auto resolve_named_pool =
            [&](String const& name) -> std::expected<SharedSpawnGroupPool, StarException> {
            {
                std::lock_guard lock(cache.m_mutex);
                if (auto found = generation->named_pools.find_ref(name))
                    return found->get();
            }

            static String const path = "/spawning.config:spawnGroups";
            if (!common_groups) {
                auto loaded = assets->json(path);
                if (!loaded)
                    return std::unexpected(
                        assets->with_asset_context(std::move(loaded.error()), path,
                                                   "Loading common spawn groups"));
                common_groups.emplace(std::move(*loaded));
            }
            auto loaded = common_groups->get(name).and_then(
                [](Json const& pool) { return json_to_weighted_pool<String>(pool); });
            if (!loaded)
                return std::unexpected(assets->with_asset_context(std::move(loaded.error()), path,
                                                                  "Loading common spawn group"));

            auto pool = std::make_shared<SpawnGroupPool const>(std::move(*loaded));
            std::lock_guard lock(cache.m_mutex);
            return generation->named_pools.try_emplace(name, std::move(pool)).first->second;
        };
        auto loaded = parse_spawn_profile(config, resolve_named_pool);
        // Asset reads and patch callbacks run unlocked. Never publish a profile assembled across a reload.
        if (assets->reload_epoch() != epoch)
            continue;
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));

        parsed = std::make_shared<ParsedSpawnProfile const>(std::move(*loaded));
        {
            std::lock_guard lock(cache.m_mutex);
            parsed = generation->profiles.try_emplace(key, parsed).first->second;
        }
        return parsed->sample(seed);
    }
}

std::expected<std::shared_ptr<SpawnTypeDatabase>, StarException>
SpawnTypeDatabase::create(Assets const& assets) {
    auto result = std::make_shared<SpawnTypeDatabase>(ConstructionKey{});
    auto files = assets.scan_extension("spawntypes");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    std::uint64_t seed_mix = 0;
    for (auto const& path : files->get()) {
        auto const& file = path.string();
        auto read_file = [&]() -> std::expected<void, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto entries = config->iterate_array();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                auto name = entry.get_string("name");
                if (!name)
                    return std::unexpected(std::move(name.error()).with_context("spawn type name"));
                auto object =
                    entry.object_ptr();  // get_string above established that entry is an object.
                auto type = read_spawn_type(entry, **object, seed_mix);
                if (!type)
                    return std::unexpected(
                        std::move(type.error())
                            .with_context(Star::format("Reading spawn type '{}'", *name)));
                auto [it, inserted] =
                    result->m_spawn_types.try_emplace(std::move(*name), std::move(*type));
                if (!inserted)
                    return std::unexpected(
                        SpawnTypeDatabaseException::
                            format("Duplicate spawnType named '{}' in config file '{}'", it->first,
                                   file));
            }
            return {};
        };
        auto loaded = read_file();
        if (!loaded)
            return std::unexpected(
                SpawnTypeDatabaseException(Star::format("Error reading spawnType config file {}",
                                                        file),
                                           assets.with_asset_context(std::move(loaded.error()),
                                                                     file, "Loading spawn types")));
    }
    return result;
}

std::expected<std::reference_wrapper<SpawnType const>, StarException>
SpawnTypeDatabase::spawn_type(String const& type_name) const& {
    if (auto type = m_spawn_types.find_ref(type_name))
        return *type;
    return std::unexpected(SpawnTypeDatabaseException::format("No such spawnType '{}'", type_name));
}

}  // namespace Star
