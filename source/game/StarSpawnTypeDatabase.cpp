import std;
import star.asset_path;
import star.assets;
import star.bi_map;
import star.format;
import star.json;
import star.json_codec;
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
    auto areaConfig = config.find("area");
    if (!areaConfig)
        return std::unexpected(std::move(areaConfig.error()));
    if (*areaConfig && !(*areaConfig)->get().is_null()) {
        auto name = (*areaConfig)->get().string_ptr();
        if (!name)
            return std::unexpected(std::move(name.error()));
        // Only this exact scalar spelling is a wildcard; a scalar overrides the array.
        if (**name == "all")
            areas = all_areas_();
        else {
            auto area = enum_value<AREA_NAMES>(**name);
            if (!area)
                return std::unexpected(std::move(area.error()));
            areas.insert(*area);
        }
    } else {
        auto areasConfig = config.find("areas");
        if (!areasConfig)
            return std::unexpected(std::move(areasConfig.error()));
        if (*areasConfig && !(*areasConfig)->get().is_null()) {
            auto names = (*areasConfig)->get().array_ptr();
            if (!names)
                return std::unexpected(std::move(names.error()));
            for (auto const& entry : **names) {
                auto name = entry.string_ptr();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto area = enum_value<AREA_NAMES>(**name);
                if (!area)
                    return std::unexpected(std::move(area.error()));
                areas.insert(*area);
            }
        }
    }
    auto requiredName = [&config](String const& key) {
        return config.get(key).and_then([](Json const& value) { return value.string_ptr(); });
    };
    auto regionName = requiredName("region");
    if (!regionName)
        return std::unexpected(std::move(regionName.error()));
    auto region = enum_value<REGION_NAMES>(**regionName);
    if (!region)
        return std::unexpected(std::move(region.error()));
    auto timeName = requiredName("time");
    if (!timeName)
        return std::unexpected(std::move(timeName.error()));
    auto time = enum_value<TIME_NAMES>(**timeName);
    if (!time)
        return std::unexpected(std::move(time.error()));
    return SpawnParameters(areas, *region, *time);
}

namespace {

std::expected<double, StarException> float_in_range(Json const& value) {
    auto number = value.as<double>();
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
        auto pool = value.as<WeightedPool<String>>();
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
    auto name = value.as<String>();
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (name->empty())
        return std::unexpected(SpawnTypeDatabaseException("Expected a nonempty monster name"));
    return std::move(*name);
}

std::expected<SpawnType, StarException>
read_spawn_type(Json const& config, JsonObject const& object, std::uint64_t& automaticSeed) {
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
        mix = ++automaticSeed;
    } else if (!seed->get().is_null()) {
        auto decoded = seed->get().as<std::uint64_t>();
        if (!decoded)
            return std::unexpected(std::move(decoded.error()).with_context("seedMix"));
        mix = *decoded;
    }
    // Explicit JSON null is distinct from an absent monsterParameters field.
    static Json const emptyParameters = JsonObject{};
    return SpawnType{*day,
                     *night,
                     std::move(*monster),
                     parameters ? parameters->get() : emptyParameters,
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
        auto names = json_decode<StringSet>((*types)->get());
        if (!names)
            return std::unexpected(std::move(names.error()));
        profile.spawnTypes = std::move(*names);
    }
    auto parameters = config.get("monsterParameters", {});
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    profile.monsterParameters = std::move(*parameters);
    return profile;
}

Json SpawnProfile::to_json() const {
    return JsonObject{{"spawnTypes", json_from_string_set(spawnTypes)},
                      {"monsterParameters", monsterParameters}};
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
    Json monsterParameters;

    SpawnProfile sample(std::uint64_t seed) const {
        SpawnProfile result;
        for (auto const& [count, pool] : groups) {
            auto const& entries = std::holds_alternative<SpawnGroupPool>(pool)
                                      ? std::get<SpawnGroupPool>(pool)
                                      : *std::get<SharedSpawnGroupPool>(pool);
            result.spawnTypes.insert_range(entries.select_unique(count, ++seed));
        }
        result.monsterParameters = monsterParameters;
        return result;
    }
};

template <typename ResolveNamedPool>
std::expected<ParsedSpawnProfile, StarException>
parse_spawn_profile(Json const& config, ResolveNamedPool&& resolveNamedPool) {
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
            auto poolConfig = group.get("pool");
            if (!poolConfig)
                return std::unexpected(std::move(poolConfig.error()));
            auto readPool =
                [&]() -> std::expected<decltype(ParsedSpawnProfile::Group::pool), StarException> {
                if (poolConfig->type() == Json::Type::String)
                    return resolveNamedPool(**poolConfig->string_ptr());
                return poolConfig->as<WeightedPool<String>>();
            };
            auto pool = readPool();
            if (!pool)
                return std::unexpected(std::move(pool.error()));
            auto count = group.get<std::uint64_t>("select");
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
        result.monsterParameters = value;
    } else {
        static Json const emptyParameters = JsonObject{};
        result.monsterParameters = emptyParameters;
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
    StringMap<SharedSpawnGroupPool> namedPools;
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
            std::lock_guard lock(cache.mutex_);
            if (cache.generation_ && !cache.generation_->assets.owner_before(assets) &&
                !assets.owner_before(cache.generation_->assets)) {
                if (cache.generation_->epoch > epoch)
                    continue;  // Another call already saw the reload.
                if (cache.generation_->epoch == epoch)
                    generation = cache.generation_;
            }
            if (!generation) {
                generation = std::make_shared<SpawnProfileCache::Generation>(assets, epoch);
                retired = std::exchange(cache.generation_, generation);
            }
            auto found = generation->profiles.find(key);
            if (found != generation->profiles.end())
                parsed = found->second;
        }
        retired.reset();
        if (parsed)
            return parsed->sample(seed);

        std::optional<Json> commonGroups;
        auto resolveNamedPool =
            [&](String const& name) -> std::expected<SharedSpawnGroupPool, StarException> {
            {
                std::lock_guard lock(cache.mutex_);
                if (auto found = generation->namedPools.find_ref(name))
                    return found->get();
            }

            static String const path = "/spawning.config:spawnGroups";
            if (!commonGroups) {
                auto loaded = assets->json(path);
                if (!loaded)
                    return std::unexpected(
                        assets->with_asset_context(std::move(loaded.error()), path,
                                                   "Loading common spawn groups"));
                commonGroups.emplace(std::move(*loaded));
            }
            auto loaded = commonGroups->get(name).and_then(
                [](Json const& pool) { return pool.as<WeightedPool<String>>(); });
            if (!loaded)
                return std::unexpected(assets->with_asset_context(std::move(loaded.error()), path,
                                                                  "Loading common spawn group"));

            auto pool = std::make_shared<SpawnGroupPool const>(std::move(*loaded));
            std::lock_guard lock(cache.mutex_);
            return generation->namedPools.try_emplace(name, std::move(pool)).first->second;
        };
        auto loaded = parse_spawn_profile(config, resolveNamedPool);
        // Asset reads and patch callbacks run unlocked. Never publish a profile assembled across a reload.
        if (assets->reload_epoch() != epoch)
            continue;
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));

        parsed = std::make_shared<ParsedSpawnProfile const>(std::move(*loaded));
        {
            std::lock_guard lock(cache.mutex_);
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
    std::uint64_t seedMix = 0;
    for (auto const& path : files->get()) {
        auto const& file = path.string();
        auto readFile = [&]() -> std::expected<void, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto entries = config->iterate_array();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                auto name = entry.get<String>("name");
                if (!name)
                    return std::unexpected(std::move(name.error()).with_context("spawn type name"));
                auto object =
                    entry.object_ptr();  // get<String> above established that entry is an object.
                auto type = read_spawn_type(entry, **object, seedMix);
                if (!type)
                    return std::unexpected(
                        std::move(type.error())
                            .with_context(Star::format("Reading spawn type '{}'", *name)));
                auto [it, inserted] =
                    result->spawnTypes_.try_emplace(std::move(*name), std::move(*type));
                if (!inserted)
                    return std::unexpected(
                        SpawnTypeDatabaseException::
                            format("Duplicate spawnType named '{}' in config file '{}'", it->first,
                                   file));
            }
            return {};
        };
        auto loaded = readFile();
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
SpawnTypeDatabase::spawn_type(String const& typeName) const& {
    if (auto type = spawnTypes_.find_ref(typeName))
        return *type;
    return std::unexpected(SpawnTypeDatabaseException::format("No such spawnType '{}'", typeName));
}

}  // namespace Star
