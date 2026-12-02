import star.json_extra;
import star.json;
import star.rect;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.weighted_pool;
import star.set;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.either;
import star.vector;
import star.game_types;
import star.color;
import star.bi_map;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.perlin;
import star.lexical_cast;
import star.casting;
import star.file;
import star.data_stream_extra;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.optional;
import star.string;
import star.map;
import star.format;

import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

import star.celestial_database;
import star.versioning_database;
import star.compression;

import star.static_random;
import star.line;
import star.math_common;
import star.algorithm;
namespace Star {

CelestialDatabase::~CelestialDatabase() = default;

RectI CelestialDatabase::xy_range() const {
    auto range = baseInformation.xyCoordRange;
    return RectI(range[0], range[0], range[1], range[1]);
}

int CelestialDatabase::planet_orbital_levels() const {
    return baseInformation.planetOrbitalLevels;
}

int CelestialDatabase::satellite_orbital_levels() const {
    return baseInformation.satelliteOrbitalLevels;
}

Vec2I CelestialDatabase::chunk_index_for(CelestialCoordinate const& coordinate) const {
    return chunk_index_for(coordinate.location().vec2());
}

Vec2I CelestialDatabase::chunk_index_for(Vec2I const& systemXy) const {
    auto floorIndex = [size = baseInformation.chunkSize](int position) {
        return position / size - (position % size < 0);
    };
    return {floorIndex(systemXy[0]), floorIndex(systemXy[1])};
}

std::expected<void, StarException>
CelestialDatabase::validate_base_information(CelestialBaseInformation const& info) {
    if (info.chunkSize <= 0)
        return std::unexpected(CelestialException("chunkSize must be positive"));
    if (info.zCoordRange[0] >= info.zCoordRange[1])
        return std::unexpected(
            CelestialException("zCoordRange must be a nonempty half-open interval"));
    return {};
}

bool CelestialDatabase::contains_system(RectI const& region, Vec2I const& position) {
    // Chunk enumeration is half-open; within a visited chunk, legacy scans
    // include systems exactly on the upper edge of the requested rectangle.
    return region.contains(position);
}

std::expected<RectI, StarException> CelestialDatabase::chunk_region(Vec2I const& chunkIndex) const {
    Vec2I first, end;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        std::int64_t lower = std::int64_t(chunkIndex[axis]) * baseInformation.chunkSize;
        auto upper = lower + baseInformation.chunkSize;
        if (!std::in_range<int>(lower) || !std::in_range<int>(upper))
            return std::unexpected(
                CelestialException("Celestial chunk region exceeds the coordinate range"));
        first[axis] = static_cast<int>(lower);
        end[axis] = static_cast<int>(upper);
    }
    return RectI(first, end);
}

CelestialMasterDatabase::CelestialMasterDatabase(ConstructionKey, Root& root)
    : root_(root),
      chunkCache_(root.random()),
      database_(root.logger()) {}

std::expected<std::shared_ptr<CelestialMasterDatabase>, StarException>
CelestialMasterDatabase::create(Root& root, std::optional<String> databaseFile) {
    auto database = std::make_shared<CelestialMasterDatabase>(ConstructionKey{}, root);
    auto initialized = database->init_(databaseFile);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return database;
}

std::expected<void, StarException>
CelestialMasterDatabase::init_(std::optional<String> const& databaseFile) {
    auto assetsResult = root_.assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto const& assets = *assetsResult;
    auto configResult = assets->json("/celestial.config");
    if (!configResult)
        return std::unexpected(assets->with_asset_context(std::move(configResult.error()),
                                                          "/celestial.config",
                                                          "Loading celestial configuration"));
    auto const& config = *configResult;
    auto configured = [&]() -> std::expected<void, StarException> {
        {
            auto value = config.get_bool("saveAllChunks", false);
            if (!value)
                return std::unexpected(std::move(value.error()));
            chunksAlwaysPersistent_ = *value;
        }
        {
            auto value = config.get("planetOrbitalLevels").and_then(celestial_integer<>);
            if (!value)
                return std::unexpected(std::move(value.error()));
            baseInformation.planetOrbitalLevels = *value;
        }
        {
            auto value = config.get("satelliteOrbitalLevels").and_then(celestial_integer<>);
            if (!value)
                return std::unexpected(std::move(value.error()));
            baseInformation.satelliteOrbitalLevels = *value;
        }
        {
            auto value = config.get("chunkSize").and_then(celestial_integer<>);
            if (!value)
                return std::unexpected(std::move(value.error()));
            baseInformation.chunkSize = *value;
        }
        {
            auto value = config.get("xyCoordRange").and_then(celestial_integer_vector<2>);
            if (!value)
                return std::unexpected(std::move(value.error()));
            baseInformation.xyCoordRange = *value;
        }
        {
            auto value = config.get("zCoordRange").and_then(celestial_integer_vector<2>);
            if (!value)
                return std::unexpected(std::move(value.error()));
            baseInformation.zCoordRange = *value;
        }
        {
            auto value = config.get_bool("enforceCoordRange", false);
            if (!value)
                return std::unexpected(std::move(value.error()));
            baseInformation.enforceCoordRange = *value;
        }
        auto validated = validate_base_information(baseInformation);
        if (!validated)
            return std::unexpected(std::move(validated.error()));
        {
            auto value = config.get_float("systemProbability");
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.systemProbability = *value;
        }
        {
            auto value = config.get_float("constellationProbability");
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.constellationProbability = *value;
        }
        {
            auto value = config.get("constellationLineCountRange")
                             .and_then(celestial_integer_vector<2, unsigned>);
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.constellationLineCountRange = *value;
        }
        {
            auto value = config.get("constellationMaxTries").and_then(celestial_integer<unsigned>);
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.constellationMaxTries = *value;
        }
        {
            auto value = config.get_float("maximumConstellationLineLength");
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.maximumConstellationLineLength = *value;
        }
        {
            auto value = config.get_float("minimumConstellationLineLength");
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.minimumConstellationLineLength = *value;
        }
        {
            auto value = config.get_float("minimumConstellationMagnitude");
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.minimumConstellationMagnitude = *value;
        }
        {
            auto value = config.get_float("minimumConstellationLineCloseness");
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.minimumConstellationLineCloseness = *value;
        }

        // Sorted maps preserve weighted-pool population order and deterministic generation.
        auto systemTypes = config.get_object("systemTypes");
        if (!systemTypes)
            return std::unexpected(std::move(systemTypes.error()));
        for (auto const& pair : Map<String, Json>::from(*systemTypes)) {
            SystemType type;
            {
                auto value = pair.second.get("baseParameters");
                if (!value)
                    return std::unexpected(std::move(value.error()));
                type.baseParameters = std::move(*value);
            }
            {
                auto value = pair.second.get_array("variationParameters", JsonArray());
                if (!value)
                    return std::unexpected(std::move(value.error()));
                type.variationParameters = std::move(*value);
            }
            auto regions = pair.second.get_array("orbitRegions", JsonArray());
            if (!regions)
                return std::unexpected(std::move(regions.error()));
            for (auto const& regionJson : *regions) {
                CelestialOrbitRegion region;
                {
                    auto value = regionJson.get_string("regionName");
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    region.regionName = std::move(*value);
                }
                {
                    auto value = regionJson.get("orbitRange").and_then(celestial_integer_vector<2>);
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    region.orbitRange = std::move(*value);
                }
                {
                    auto value = regionJson.get_float("bodyProbability");
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    region.bodyProbability = std::move(*value);
                }
                {
                    auto value = regionJson.get("planetaryTypes").and_then([](Json const& value) {
                        return json_to_weighted_pool<String>(value);
                    });
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    region.planetaryTypes = std::move(*value);
                }
                {
                    auto value = regionJson.get("satelliteTypes").and_then([](Json const& value) {
                        return json_to_weighted_pool<String>(value);
                    });
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    region.satelliteTypes = std::move(*value);
                }
                type.orbitRegions.push_back(std::move(region));
            }
            auto added = generationInformation_.systemTypes.add(pair.first, std::move(type));
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        {
            auto value = config.get("systemTypePerlin").and_then([](Json const& value) {
                return PerlinD::create(value, static_random_u64("SystemTypePerlin"));
            });
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.systemTypePerlin = std::move(*value);
        }
        {
            auto value = config.get("systemTypeBins");
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.systemTypeBins = std::move(*value);
        }
        auto planetaryTypes = config.get_object("planetaryTypes");
        if (!planetaryTypes)
            return std::unexpected(std::move(planetaryTypes.error()));
        for (auto const& pair : Map<String, Json>::from(*planetaryTypes)) {
            PlanetaryType type;
            {
                auto value = pair.second.get_float("satelliteProbability");
                if (!value)
                    return std::unexpected(std::move(value.error()));
                type.satelliteProbability = std::move(*value);
            }
            {
                auto count = pair.second.get("maxSatelliteCount", Json());
                if (!count)
                    return std::unexpected(std::move(count.error()));
                if (count->is_null()) {
                    type.maxSatelliteCount =
                        static_cast<std::size_t>(baseInformation.satelliteOrbitalLevels);
                } else {
                    auto value = celestial_integer<std::size_t>(*count);
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    type.maxSatelliteCount = *value;
                }
            }
            {
                auto value = pair.second.get("baseParameters");
                if (!value)
                    return std::unexpected(std::move(value.error()));
                type.baseParameters = std::move(*value);
            }
            {
                auto value = pair.second.get_array("variationParameters", JsonArray());
                if (!value)
                    return std::unexpected(std::move(value.error()));
                type.variationParameters = std::move(*value);
            }
            generationInformation_.planetaryTypes[pair.first] = std::move(type);
        }
        auto satelliteTypes = config.get_object("satelliteTypes");
        if (!satelliteTypes)
            return std::unexpected(std::move(satelliteTypes.error()));
        for (auto const& pair : Map<String, Json>::from(*satelliteTypes)) {
            SatelliteType type;
            {
                auto value = pair.second.get("baseParameters");
                if (!value)
                    return std::unexpected(std::move(value.error()));
                type.baseParameters = std::move(*value);
            }
            {
                auto value = pair.second.get_array("variationParameters", JsonArray());
                if (!value)
                    return std::unexpected(std::move(value.error()));
                type.variationParameters = std::move(*value);
            }
            {
                auto value = pair.second.get_object("orbitParameters", JsonObject());
                if (!value)
                    return std::unexpected(std::move(value.error()));
                type.orbitParameters = std::move(*value);
            }
            generationInformation_.satelliteTypes[pair.first] = std::move(type);
        }
        return {};
    }();
    if (!configured)
        return std::unexpected(assets->with_asset_context(std::move(configured.error()),
                                                          "/celestial.config",
                                                          "Loading celestial configuration"));
    auto named = [&]() -> std::expected<void, StarException> {
        auto namesResult = assets->json("/celestial/names.config");
        if (!namesResult)
            return std::unexpected(std::move(namesResult.error()));
        auto const& names = *namesResult;
        {
            auto value = names.get("planetarySuffixes").and_then([](Json const& value) {
                return json_to_string_list(value);
            });
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.planetarySuffixes = std::move(*value);
        }
        {
            auto value = names.get("satelliteSuffixes").and_then([](Json const& value) {
                return json_to_string_list(value);
            });
            if (!value)
                return std::unexpected(std::move(value.error()));
            generationInformation_.satelliteSuffixes = std::move(*value);
        }
        {
            auto entries = names.get_array("systemPrefixNames");
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                auto weight = entry.get_float(0);
                if (!weight)
                    return std::unexpected(std::move(weight.error()));
                auto name = entry.get_string(1);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto inserted =
                    generationInformation_.systemPrefixNames.insert(*weight, std::move(*name));
                if (!inserted)
                    return std::unexpected(std::move(inserted.error()));
            }
        }
        {
            auto entries = names.get_array("systemNames");
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                auto weight = entry.get_float(0);
                if (!weight)
                    return std::unexpected(std::move(weight.error()));
                auto name = entry.get_string(1);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto inserted =
                    generationInformation_.systemNames.insert(*weight, std::move(*name));
                if (!inserted)
                    return std::unexpected(std::move(inserted.error()));
            }
        }
        {
            auto entries = names.get_array("systemSuffixNames");
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                auto weight = entry.get_float(0);
                if (!weight)
                    return std::unexpected(std::move(weight.error()));
                auto name = entry.get_string(1);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto inserted =
                    generationInformation_.systemSuffixNames.insert(*weight, std::move(*name));
                if (!inserted)
                    return std::unexpected(std::move(inserted.error()));
            }
        }
        return {};
    }();
    if (!named)
        return std::unexpected(assets->with_asset_context(std::move(named.error()),
                                                          "/celestial/names.config",
                                                          "Loading celestial names"));
    if (databaseFile) {
        auto const blockSize = database_.block_size();
        auto identified = database_.set_content_identifier("Celestial2");
        if (!identified)
            return std::unexpected(std::move(identified.error()));
        auto file = File::open(*databaseFile, IOMode::ReadWrite);
        if (!file)
            return std::unexpected(std::move(file.error()));
        auto device = database_.set_io_device(std::move(*file));
        if (!device)
            return std::unexpected(std::move(device.error()));
        auto opened = database_.open();
        if (!opened)
            return std::unexpected(std::move(opened.error()));
        if (database_.content_identifier() != "Celestial2" || database_.key_size() != 32) {
            auto logged = root_.logger().warn("Backing up incompatible celestial database '{}' "
                                              "(identifier '{}', key size {})",
                                              *databaseFile, database_.content_identifier(),
                                              database_.key_size());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            auto closed = database_.close(true);
            if (!closed)
                return std::unexpected(std::move(closed.error()));
            auto restoredIdentifier = database_.set_content_identifier("Celestial2");
            if (!restoredIdentifier)
                return std::unexpected(std::move(restoredIdentifier.error()));
            auto restoredKeys = database_.reset_key_size();
            if (!restoredKeys)
                return std::unexpected(std::move(restoredKeys.error()));
            auto restoredBlocks = database_.set_block_size(blockSize);
            if (!restoredBlocks)
                return std::unexpected(std::move(restoredBlocks.error()));
            auto renamed =
                File::rename(*databaseFile, Star::format("{}.{}.fail", *databaseFile,
                                                         time::milliseconds_since_epoch()));
            if (!renamed)
                return std::unexpected(std::move(renamed.error()));
            auto replacement = File::open(*databaseFile, IOMode::ReadWrite);
            if (!replacement)
                return std::unexpected(std::move(replacement.error()));
            auto replaced = database_.set_io_device(std::move(*replacement));
            if (!replaced)
                return std::unexpected(std::move(replaced.error()));
            auto reopened = database_.open();
            if (!reopened)
                return std::unexpected(std::move(reopened.error()));
        }
        auto manualCommit = database_.set_auto_commit(false);
        if (!manualCommit)
            return std::unexpected(std::move(manualCommit.error()));
    }
    {
        auto value = config.get_float("commitInterval");
        if (!value)
            return std::unexpected(assets->with_asset_context(std::move(value.error()),
                                                              "/celestial.config",
                                                              "Loading celestial configuration"));
        commitInterval_ = *value;
    }
    commitTimer_.restart(commitInterval_);
    return {};
}

CelestialBaseInformation CelestialMasterDatabase::base_information() const {
    return baseInformation;
}

std::expected<CelestialResponse, StarException>
CelestialMasterDatabase::respond_to_request(CelestialRequest const& request) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto location = request.maybe_left_ref()) {
        auto loaded = get_chunk_locked_(location->get());
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        auto const& cached = loaded->get();
        // System objects stay in the cache for separate system requests. Copy the
        // parameter map itself, not its entries, to retain bucket (wire) order.
        std::expected<CelestialResponse, StarException> response(std::in_place);
        auto& chunk = response->left_ref();
        chunk.chunkIndex = cached.chunkIndex;
        chunk.constellations = cached.constellations;
        chunk.systemParameters = cached.systemParameters;
        chunk.persistent = cached.persistent;
        return response;
    }
    auto const& location = request.right_ref();
    auto chunk = get_chunk_locked_(chunk_index_for(location));
    if (!chunk)
        return std::unexpected(std::move(chunk.error()));
    auto planets = chunk->get().systemObjects.get(location);
    if (!planets)
        return std::unexpected(std::move(planets.error()));
    return make_right(CelestialSystemObjects{location, planets->get()});
}

std::expected<void, StarException> CelestialMasterDatabase::cleanup_and_commit() {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    chunkCache_.cleanup();
    if (database_.is_open() && commitTimer_.time_up()) {
        auto committed = database_.commit();
        if (!committed)
            return std::unexpected(std::move(committed.error()));
        commitTimer_.restart(commitInterval_);
    }
    return {};
}

std::expected<void, StarException> CelestialMasterDatabase::close() {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (std::exchange(closeAttempted_, true))
        return {};
    return database_.close(true);
}

std::expected<std::optional<CelestialMasterDatabase::ResolvedCoordinate>, StarException>
CelestialMasterDatabase::resolve_locked_(CelestialCoordinate const& coordinate) {
    if (!coordinate)
        return std::nullopt;
    auto chunk = get_chunk_locked_(chunk_index_for(coordinate));
    if (!chunk)
        return std::unexpected(std::move(chunk.error()));
    auto system = chunk->get().systemObjects.find_ref(coordinate.location());
    if (!system)
        return std::nullopt;
    if (coordinate.is_system())
        return ResolvedCoordinate{chunk->get(), std::cref(system->get())};
    auto planet = system->get().find_ref(coordinate.planetary_orbit_number());
    if (!planet)
        return std::nullopt;
    if (coordinate.is_planetary_body())
        return ResolvedCoordinate{chunk->get(), *planet};
    auto satellite =
        planet->get().satelliteParameters.find_ref(coordinate.satellite_orbit_number());
    if (!satellite)
        return std::nullopt;
    return ResolvedCoordinate{chunk->get(), *satellite};
}

std::expected<CelestialMasterDatabase::ResolvedCoordinate, StarException>
CelestialMasterDatabase::require_locked_(CelestialCoordinate const& coordinate) {
    auto resolved = resolve_locked_(coordinate);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    if (!*resolved)
        return std::unexpected(
            CelestialException::format("Invalid celestial coordinate {}", coordinate));
    return **resolved;
}

std::expected<std::reference_wrapper<CelestialParameters const>, StarException>
CelestialMasterDatabase::parameters_locked_(CelestialCoordinate const& coordinate) {
    auto resolved = require_locked_(coordinate);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    if (std::holds_alternative<SystemRef>(resolved->body))
        return std::as_const(resolved->chunk).systemParameters.get(coordinate.location());
    if (std::holds_alternative<PlanetRef>(resolved->body))
        return std::cref(std::get<PlanetRef>(resolved->body).get().planetParameters);
    return std::cref(std::get<SatelliteRef>(resolved->body).get());
}

std::expected<bool, StarException>
CelestialMasterDatabase::coordinate_valid(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return resolve_locked_(coordinate)
        .transform(
            [](std::optional<ResolvedCoordinate> const& resolved) { return resolved.has_value(); });
}

std::expected<std::optional<CelestialCoordinate>, StarException>
CelestialMasterDatabase::find_random_world(
    unsigned tries, unsigned trySpatialRange,
    std::function<std::expected<bool, StarException>(CelestialCoordinate)> filter,
    std::optional<std::uint64_t> seed) {
    RandomSource random(root_.random().next_u64());
    if (seed)
        random.seed(*seed);
    auto selectWorld = [&](CelestialCoordinate const& system)
        -> std::expected<std::optional<CelestialCoordinate>, StarException> {
        std::unique_lock locker(mutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        auto resolved = require_locked_(system);
        if (!resolved)
            return std::unexpected(std::move(resolved.error()));
        auto const& planets = std::get<SystemRef>(resolved->body).get();
        if (planets.empty())
            return std::nullopt;
        // Sampling map iteration directly has the same order as its keys snapshot.
        auto planet =
            std::next(planets.begin(),
                      static_cast<std::ptrdiff_t>(random.uniform_uint(planets.size() - 1)));
        auto world = system.child(planet->first);
        if (!world)
            return std::unexpected(std::move(world.error()));
        auto const& satellites = planet->second.satelliteParameters;
        if (!satellites.empty() && random.next_bool()) {
            auto satellite =
                std::next(satellites.begin(),
                          static_cast<std::ptrdiff_t>(random.uniform_uint(satellites.size() - 1)));
            world = world->child(satellite->first);
            if (!world)
                return std::unexpected(std::move(world.error()));
        }
        return *world;
    };
    auto range = xy_range();
    auto half = static_cast<std::int64_t>(trySpatialRange / 2);
    for (unsigned i = 0; i < tries; ++i) {
        auto x = random.uniform_int(range.x_min(), range.x_max());
        if (!x)
            return std::unexpected(std::move(x.error()));
        auto y = random.uniform_int(range.y_min(), range.y_max());
        if (!y)
            return std::unexpected(std::move(y.error()));
        if (!std::in_range<int>(*x - half) || !std::in_range<int>(*y - half) ||
            !std::in_range<int>(*x + half) || !std::in_range<int>(*y + half))
            return std::unexpected(
                CelestialException("Random search region exceeds the supported coordinate range"));
        auto systems =
            scan_systems(RectI(static_cast<int>(*x - half), static_cast<int>(*y - half),
                               static_cast<int>(*x + half), static_cast<int>(*y + half)));
        if (!systems)
            return std::unexpected(std::move(systems.error()));
        for (auto const& system : *systems) {
            auto selected = selectWorld(system);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            if (!*selected)
                continue;
            auto const& world = **selected;
            if (filter) {
                auto accepted = filter(world);
                if (!accepted)
                    return std::unexpected(std::move(accepted.error()));
                if (!*accepted)
                    continue;
            }
            return world;
        }
    }
    return std::optional<CelestialCoordinate>();
}

std::expected<std::optional<CelestialParameters>, StarException>
CelestialMasterDatabase::parameters(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto value = parameters_locked_(coordinate);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return value->get();
}

std::expected<std::optional<String>, StarException>
CelestialMasterDatabase::name(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto value = parameters_locked_(coordinate);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return value->get().name();
}

std::expected<std::optional<bool>, StarException>
CelestialMasterDatabase::has_children(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto resolved = require_locked_(coordinate);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    if (std::holds_alternative<SystemRef>(resolved->body))
        return !std::get<SystemRef>(resolved->body).get().empty();
    if (std::holds_alternative<PlanetRef>(resolved->body))
        return !std::get<PlanetRef>(resolved->body).get().satelliteParameters.empty();
    return false;
}

std::expected<List<CelestialCoordinate>, StarException>
CelestialMasterDatabase::children(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto resolved = require_locked_(coordinate);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    auto collect = [&](std::ranges::sized_range auto const& orbits)
        -> std::expected<List<CelestialCoordinate>, StarException> {
        List<CelestialCoordinate> children;
        children.reserve(std::ranges::size(orbits));
        for (int orbit : orbits) {
            auto child = coordinate.child(orbit);
            if (!child)
                return std::unexpected(std::move(child.error()));
            children.push_back(std::move(*child));
        }
        return children;
    };
    if (std::holds_alternative<SystemRef>(resolved->body))
        return collect(std::get<SystemRef>(resolved->body).get().key_view());
    if (std::holds_alternative<PlanetRef>(resolved->body))
        return collect(std::get<PlanetRef>(resolved->body).get().satelliteParameters.key_view());
    return std::unexpected(CelestialException("A satellite has no child orbits"));
}

std::expected<List<int>, StarException>
CelestialMasterDatabase::child_orbits(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto resolved = require_locked_(coordinate);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    if (std::holds_alternative<SystemRef>(resolved->body))
        return std::get<SystemRef>(resolved->body).get().keys();
    if (std::holds_alternative<PlanetRef>(resolved->body))
        return std::get<PlanetRef>(resolved->body).get().satelliteParameters.keys();
    return std::unexpected(CelestialException("A satellite has no child orbits"));
}

std::expected<List<CelestialCoordinate>, StarException>
CelestialMasterDatabase::scan_systems(RectI const& region,
                                      std::optional<StringSet> const& includedTypes) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    List<CelestialCoordinate> systems;
    auto visited =
        for_each_chunk_index(region,
                             [&](Vec2I const& location) -> std::expected<void, StarException> {
                                 auto chunk = get_chunk_locked_(location, std::ref(locker));
                                 if (!chunk)
                                     return std::unexpected(std::move(chunk.error()));
                                 for (auto const& pair : chunk->get().systemParameters) {
                                     if (contains_system(region, pair.first.vec2())) {
                                         if (includedTypes) {
                                             auto type = pair.second.get_parameter("typeName", "")
                                                             .and_then([](Json const& value) {
                                                                 return value.to_string();
                                                             });
                                             if (!type)
                                                 return std::unexpected(std::move(type.error()));
                                             if (!includedTypes->contains(*type))
                                                 continue;
                                         }
                                         systems.emplace_back(pair.first);
                                     }
                                 }
                                 return {};
                             });
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    return systems;
}

std::expected<List<std::pair<Vec2I, Vec2I>>, StarException>
CelestialMasterDatabase::scan_constellation_lines(RectI const& region) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    List<std::pair<Vec2I, Vec2I>> lines;
    auto visited =
        for_each_chunk_index(region,
                             [&](Vec2I const& location) -> std::expected<void, StarException> {
                                 auto chunk = get_chunk_locked_(location);
                                 if (!chunk)
                                     return std::unexpected(std::move(chunk.error()));
                                 for (auto const& constellation : chunk->get().constellations)
                                     for (auto const& line : constellation)
                                         if (region.intersects(Line2I(line.first, line.second)))
                                             lines.push_back(line);
                                 return {};
                             });
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    return lines;
}

std::expected<bool, StarException> CelestialMasterDatabase::scan_region_fully_loaded(RectI const&) {
    return true;
}

std::expected<void, StarException>
CelestialMasterDatabase::update_parameters(CelestialCoordinate const& coordinate,
                                           CelestialParameters const& parameters) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!database_.is_open())
        return std::unexpected(CelestialException("Celestial database is not open for writing"));
    auto resolved = require_locked_(coordinate);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    if (std::holds_alternative<SystemRef>(resolved->body))
        return std::unexpected(
            CelestialException("Only planetary and satellite parameters can be updated"));
    auto& target = std::holds_alternative<PlanetRef>(resolved->body)
                       ? std::get<PlanetRef>(resolved->body).get().planetParameters
                       : std::get<SatelliteRef>(resolved->body).get();
    auto previous = std::exchange(target, parameters);
    auto rollback = make_scope_exit([&] { target = std::move(previous); });
    auto stored = persist_chunk_locked_(chunk_index_for(coordinate), resolved->chunk);
    if (!stored)
        return stored;
    rollback.release();
    return {};
}

std::expected<void, StarException>
CelestialMasterDatabase::mark_persistent(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!database_.is_open())
        return {};
    auto index = chunk_index_for(coordinate);
    auto loaded = get_chunk_locked_(index);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    if (loaded->get().persistent)
        return {};
    return persist_chunk_locked_(index, loaded->get());
}

std::expected<void, StarException>
CelestialMasterDatabase::persist_chunk_locked_(Vec2I const& chunkIndex, CelestialChunk& chunk) {
    auto versioning = root_.versioning_database();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    auto versioned = chunk.to_json().and_then([&](Json const& value) {
        return (*versioning)->make_current_versioned_json("CelestialChunk", value);
    });
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    auto stored = store_versioned_chunk_(chunkIndex, *versioned);
    if (!stored)
        return stored;
    chunk.persistent = true;
    return {};
}

std::expected<void, StarException>
CelestialMasterDatabase::store_versioned_chunk_(Vec2I const& chunkIndex,
                                                VersionedJson const& chunk) {
    DataStreamBuffer stream;
    auto written = stream.write(chunk);
    if (!written)
        return std::unexpected(std::move(written.error()));
    auto subVersioning = VersionedJson::write_sub_versioning(stream, chunk);
    if (!subVersioning)
        return std::unexpected(std::move(subVersioning.error()));
    auto key = DataStreamBuffer::serialize(chunkIndex);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto compressed = compress(stream.data());
    if (!compressed)
        return std::unexpected(std::move(compressed.error()));
    return database_.insert(*key, *compressed).transform([](bool) {});
}

std::expected<std::reference_wrapper<CelestialChunk>, StarException>
CelestialMasterDatabase::get_chunk_locked_(
    Vec2I const& chunkIndex,
    std::optional<std::reference_wrapper<std::unique_lock<std::mutex>>> generationLock) {
    auto cached =
        chunkCache_.get(chunkIndex,
                        [&](Vec2I const& index) -> std::expected<CelestialChunk, StarException> {
                            if (database_.is_open()) {
                                auto key = DataStreamBuffer::serialize(index);
                                if (!key)
                                    return std::unexpected(std::move(key.error()));
                                auto data = database_.find(*key);
                                if (!data)
                                    return std::unexpected(std::move(data.error()));
                                if (*data) {
                                    auto decompressed = decompress(**data);
                                    if (!decompressed)
                                        return std::unexpected(std::move(decompressed.error()));
                                    auto versioned = DataStreamBuffer::deserialize<VersionedJson>(
                                        decompressed->span());
                                    if (!versioned)
                                        return std::unexpected(std::move(versioned.error()));
                                    auto versioning = root_.versioning_database();
                                    if (!versioning)
                                        return std::unexpected(std::move(versioning.error()));
                                    auto current =
                                        (*versioning)->versioned_json_current(*versioned);
                                    if (!current)
                                        return std::unexpected(std::move(current.error()));
                                    if (!*current) {
                                        auto upgraded =
                                            (*versioning)->update_versioned_json(*versioned);
                                        if (!upgraded)
                                            return std::unexpected(std::move(upgraded.error()));
                                        versioned = std::move(upgraded);
                                        auto stored = store_versioned_chunk_(index, *versioned);
                                        if (!stored)
                                            return std::unexpected(std::move(stored.error()));
                                    }
                                    return CelestialChunk::create(versioned->content);
                                }
                            }
                            if (!generationLock)
                                return produce_chunk_(index);
                            auto& lock = generationLock->get();
                            lock.unlock();
                            auto relock = make_scope_exit([&] { lock_with_diagnostics(lock); });
                            return produce_chunk_(index);
                        });
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    // Another request can win the cache insertion during unlocked generation.
    // Persist only the resident version, not the losing producer's result.
    if (chunksAlwaysPersistent_ && !cached->get().persistent && database_.is_open()) {
        auto stored = persist_chunk_locked_(chunkIndex, cached->get());
        if (!stored)
            return std::unexpected(std::move(stored.error()));
    }
    return cached;
}

std::expected<CelestialChunk, StarException>
CelestialMasterDatabase::produce_chunk_(Vec2I const& chunkIndex) const {
    CelestialChunk chunk;
    chunk.chunkIndex = chunkIndex;
    auto bounds = chunk_region(chunkIndex);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    auto const& region = *bounds;
    if (baseInformation.enforceCoordRange && !xy_range().contains(region, true))
        return chunk;
    RandomSource random(static_random_u64(chunkIndex[0], chunkIndex[1], "ChunkIndexMix"));
    auto zMin = static_cast<std::int64_t>(baseInformation.zCoordRange[0]);
    auto zWidth = static_cast<std::int64_t>(baseInformation.zCoordRange[1]) - zMin;
    List<Vec3I> locations;
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        for (int y = region.y_min(); y < region.y_max(); ++y) {
            if (random.uniform_float() < generationInformation_.systemProbability) {
                // Keep the signed remainder: negative draws are part of existing universe seeds.
                auto z = zMin + random.next_i32() % zWidth;
                if (!std::in_range<int>(z))
                    return std::unexpected(CelestialException(
                        "Generated Z coordinate is outside the supported range"));
                locations.emplace_back(x, y, static_cast<int>(z));
            }
        }
    }
    List<Vec2I> candidates;
    for (auto const& location : locations) {
        auto information = produce_system_(random, location);
        if (!information)
            return std::unexpected(std::move(information.error()));
        if (*information) {
            auto& system = **information;
            auto magnitude =
                system.first.get_parameter("magnitude").and_then([](Json const& value) {
                    return value.to_float();
                });
            if (!magnitude)
                return std::unexpected(std::move(magnitude.error()));
            chunk.systemParameters[location] = std::move(system.first);
            chunk.systemObjects[location] = std::move(system.second);
            if (*magnitude >= generationInformation_.minimumConstellationMagnitude)
                candidates.push_back(location.vec2());
        }
    }
    auto constellations = produce_constellations_(random, candidates);
    if (!constellations)
        return std::unexpected(std::move(constellations.error()));
    chunk.constellations = std::move(*constellations);
    return chunk;
}

std::expected<std::optional<std::pair<CelestialParameters, HashMap<int, CelestialPlanet>>>,
              StarException>
CelestialMasterDatabase::produce_system_(RandomSource& random, Vec3I const& location) const {
    auto selector = generationInformation_.systemTypePerlin.get(location[0], location[1]);
    if (!selector)
        return std::unexpected(std::move(selector.error()));
    float typeSelector = *selector;
    auto typeName = binned_choice_from_json(generationInformation_.systemTypeBins, typeSelector, "")
                        .and_then([](Json const& value) { return value.to_string(); });
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    if (typeName->empty())
        return std::optional<std::pair<CelestialParameters, HashMap<int, CelestialPlanet>>>();
    auto typeResult = generationInformation_.systemTypes.get(*typeName);
    if (!typeResult)
        return std::unexpected(std::move(typeResult.error()));
    auto const& type = typeResult->get();
    CelestialCoordinate systemCoordinate(location);
    std::uint64_t systemSeed = random.next_u64();
    String const emptyName;
    auto selectName = [&](WeightedPool<String> const& pool) -> String const& {
        return pool.empty() ? emptyName : pool.items()[pool.select_index(random)].second;
    };
    auto const& prefix = selectName(generationInformation_.systemPrefixNames);
    auto const& mid = selectName(generationInformation_.systemNames);
    auto const& suffix = selectName(generationInformation_.systemSuffixNames);
    auto systemName = String(Star::format("{} {} {}", prefix, mid, suffix)).trim();
    if (!systemName)
        return std::unexpected(std::move(systemName.error()));
    auto oneDigit =
        systemName->replace("<onedigit>", Star::format("{:01d}", random.next_u32() % 10));
    if (!oneDigit)
        return std::unexpected(std::move(oneDigit.error()));
    auto twoDigits =
        oneDigit->replace("<twodigit>", Star::format("{:02d}", random.next_u32() % 100));
    if (!twoDigits)
        return std::unexpected(std::move(twoDigits.error()));
    auto threeDigits =
        twoDigits->replace("<threedigit>", Star::format("{:03d}", random.next_u32() % 1000));
    if (!threeDigits)
        return std::unexpected(std::move(threeDigits.error()));
    auto fourDigits =
        threeDigits->replace("<fourdigit>", Star::format("{:04d}", random.next_u32() % 10000));
    if (!fourDigits)
        return std::unexpected(std::move(fourDigits.error()));
    systemName = std::move(fourDigits);
    auto systemVariation = random.sample_value(type.variationParameters);
    if (!systemVariation)
        return std::unexpected(std::move(systemVariation.error()));
    auto systemParameters =
        CelestialParameters::create(root_, systemCoordinate, systemSeed, *systemName,
                                    json_merge(type.baseParameters, *systemVariation));
    if (!systemParameters)
        return std::unexpected(std::move(systemParameters.error()));
    struct SelectedOrbit {
        int number;
        std::reference_wrapper<CelestialOrbitRegion const> region;
    };
    List<SelectedOrbit> planetaryOrbits;
    // Sample all occupancies before drawing any types or variations. The first
    // matching region wins, even when its occupancy draw rejects the orbit.
    for (int slot = 0; slot < baseInformation.planetOrbitalLevels; ++slot) {
        int orbit = slot + 1;
        for (auto const& region : type.orbitRegions) {
            if (orbit < region.orbitRange[0] || orbit > region.orbitRange[1])
                continue;
            if (random.uniform_float() <= region.bodyProbability)
                planetaryOrbits.emplace_back(orbit, std::cref(region));
            break;
        }
    }
    HashMap<int, CelestialPlanet> objects;
    for (auto [planetIndex, selected] : std::views::enumerate(planetaryOrbits)) {
        int planetOrbit = selected.number;
        auto const& region = selected.region.get();
        auto const& planetaryTypeName = selectName(region.planetaryTypes);
        if (auto planetType = generationInformation_.planetaryTypes.find_ref(planetaryTypeName)) {
            auto planetaryVariation = random.sample_value(planetType->get().variationParameters);
            if (!planetaryVariation)
                return std::unexpected(std::move(planetaryVariation.error()));
            auto planetaryParameters =
                json_merge(planetType->get().baseParameters, *planetaryVariation);
            CelestialCoordinate planetCoordinate(location, planetOrbit);
            std::uint64_t planetSeed = random.next_u64();
            auto planetarySuffix =
                generationInformation_.planetarySuffixes.at(static_cast<std::size_t>(planetIndex));
            if (!planetarySuffix)
                return std::unexpected(std::move(planetarySuffix.error()));
            String planetName = Star::format("{} {}", *systemName, planetarySuffix->get());
            auto parameters = CelestialParameters::create(root_, planetCoordinate, planetSeed,
                                                          planetName, planetaryParameters);
            if (!parameters)
                return std::unexpected(std::move(parameters.error()));
            CelestialPlanet planet;
            planet.planetParameters = std::move(*parameters);
            List<int> satelliteOrbits;
            for (int slot = 0; slot < baseInformation.satelliteOrbitalLevels &&
                               satelliteOrbits.size() < planetType->get().maxSatelliteCount;
                 ++slot)
                if (random.uniform_float() < planetType->get().satelliteProbability)
                    satelliteOrbits.push_back(slot + 1);
            for (auto [satelliteIndex, satelliteOrbit] : std::views::enumerate(satelliteOrbits)) {
                auto const& satelliteTypeName = selectName(region.satelliteTypes);
                if (auto satelliteType =
                        generationInformation_.satelliteTypes.find_ref(satelliteTypeName)) {
                    auto variation = random.sample_value(satelliteType->get().variationParameters);
                    if (!variation)
                        return std::unexpected(std::move(variation.error()));
                    Json orbitVariation;
                    if (auto configured =
                            satelliteType->get().orbitParameters.find_ref(region.regionName)) {
                        auto choices = configured->get().array_ptr();
                        if (!choices)
                            return std::unexpected(std::move(choices.error()));
                        auto sampled = random.sample_value(**choices);
                        if (!sampled)
                            return std::unexpected(std::move(sampled.error()));
                        orbitVariation = std::move(*sampled);
                    }
                    auto satelliteParameters =
                        json_merge(satelliteType->get().baseParameters, *variation, orbitVariation);
                    CelestialCoordinate satelliteCoordinate(location, planetOrbit, satelliteOrbit);
                    std::uint64_t satelliteSeed = random.next_u64();
                    auto satelliteSuffix = generationInformation_.satelliteSuffixes.at(
                        static_cast<std::size_t>(satelliteIndex));
                    if (!satelliteSuffix)
                        return std::unexpected(std::move(satelliteSuffix.error()));
                    String satelliteName =
                        Star::format("{} {}", planetName, satelliteSuffix->get());
                    auto parameters =
                        CelestialParameters::create(root_, satelliteCoordinate, satelliteSeed,
                                                    satelliteName, satelliteParameters);
                    if (!parameters)
                        return std::unexpected(std::move(parameters.error()));
                    planet.satelliteParameters[satelliteOrbit] = std::move(*parameters);
                }
            }
            objects[planetOrbit] = std::move(planet);
        }
    }
    return std::pair<CelestialParameters, HashMap<int, CelestialPlanet>>{std::move(
                                                                             *systemParameters),
                                                                         std::move(objects)};
}

std::expected<List<CelestialConstellation>, StarException>
CelestialMasterDatabase::produce_constellations_(RandomSource& random,
                                                 List<Vec2I> const& constellationCandidates) const {
    List<CelestialConstellation> constellations;

    if (random.uniform_float() < generationInformation_.constellationProbability &&
        constellationCandidates.size() > 2) {
        auto targetConstellationLineCount =
            random.uniform_uint(generationInformation_.constellationLineCountRange[0],
                                generationInformation_.constellationLineCountRange[1]);
        if (!targetConstellationLineCount)
            return std::unexpected(std::move(targetConstellationLineCount.error()));
        Set<Vec2I> constellationPoints;
        Set<Line2I> constellationLines;

        unsigned tries = 0;

        while (constellationLines.size() < *targetConstellationLineCount &&
               tries < generationInformation_.constellationMaxTries) {
            ++tries;

            auto startPoint = constellationPoints.empty()
                                  ? random.sample_value(constellationCandidates)
                                  : random.sample_value(constellationPoints);
            if (!startPoint)
                return std::unexpected(std::move(startPoint.error()));
            Vec2I start = *startPoint;

            auto endPoint = random.sample_value(constellationCandidates);
            if (!endPoint)
                return std::unexpected(std::move(endPoint.error()));
            Vec2I end = *endPoint;

            Line2I proposedLine(start, end);
            Line2D proposedLineD(proposedLine);

            if (start == end)
                continue;

            if (constellationLines.contains(proposedLine) ||
                constellationLines.contains(proposedLine.reversed()))
                continue;

            auto length = proposedLineD.diff().magnitude();
            if (length > generationInformation_.maximumConstellationLineLength ||
                length < generationInformation_.minimumConstellationLineLength)
                continue;

            bool valid = true;
            for (auto const& constellationLine : constellationLines) {
                Line2D constellationLineD(constellationLine);
                auto intersection = proposedLineD.intersection(constellationLineD);
                if (intersection.intersects &&
                    Vec2I::round(intersection.point) != proposedLine.min() &&
                    Vec2I::round(intersection.point) != proposedLine.max()) {
                    valid = false;
                    break;
                }

                if (proposedLine.min() != constellationLine.min() &&
                    proposedLine.min() != constellationLine.max() &&
                    constellationLineD.distance_to(proposedLineD.min()) <
                        generationInformation_.minimumConstellationLineCloseness) {
                    valid = false;
                    break;
                }

                if (proposedLine.max() != constellationLine.min() &&
                    proposedLine.max() != constellationLine.max() &&
                    constellationLineD.distance_to(proposedLineD.max()) <
                        generationInformation_.minimumConstellationLineCloseness) {
                    valid = false;
                    break;
                }
            }

            if (valid) {
                constellationLines.add(proposedLine);
                constellationPoints.add(proposedLine.min());
                constellationPoints.add(proposedLine.max());
            }
        }

        if (constellationLines.size() > 1) {
            CelestialConstellation constellation;
            for (auto const& line : constellationLines)
                constellation.push_back({line.min(), line.max()});
            constellations.push_back(std::move(constellation));
        }
    }

    return constellations;
}

CelestialSlaveDatabase::CelestialSlaveDatabase(ConstructionKey, RandomService& random)
    : chunkCache_(random) {}

std::expected<std::shared_ptr<CelestialSlaveDatabase>, StarException>
CelestialSlaveDatabase::create(std::shared_ptr<Assets const> const& assets, RandomService& random,
                               CelestialBaseInformation baseInformation) {
    if (auto valid = validate_base_information(baseInformation); !valid)
        return std::unexpected(std::move(valid.error()));
    auto config = assets->json("/celestial.config");
    if (!config)
        return std::unexpected(assets->with_asset_context(std::move(config.error()),
                                                          "/celestial.config",
                                                          "Loading celestial configuration"));
    auto timeout = config->get_float("requestTimeout");
    if (!timeout)
        return std::unexpected(assets->with_asset_context(std::move(timeout.error()),
                                                          "/celestial.config",
                                                          "Loading celestial configuration"));
    auto database = std::make_shared<CelestialSlaveDatabase>(ConstructionKey{}, random);
    database->baseInformation = std::move(baseInformation);
    database->requestTimeout_ = *timeout;
    return database;
}

std::expected<std::optional<std::reference_wrapper<CelestialChunk const>>, StarException>
CelestialSlaveDatabase::find_or_request_chunk_(Vec2I const& index) {
    auto chunk = chunkCache_.find_ref(index);
    if (!chunk)
        return std::unexpected(std::move(chunk.error()));
    if (*chunk)
        return std::cref((*chunk)->get());
    pendingChunkRequests_.try_emplace(index);
    return std::nullopt;
}

std::expected<std::optional<std::reference_wrapper<CelestialSlaveDatabase::SystemPlanets const>>,
              StarException>
CelestialSlaveDatabase::find_or_request_objects_(CelestialCoordinate const& coordinate) {
    auto chunk = find_or_request_chunk_(chunk_index_for(coordinate));
    if (!chunk)
        return std::unexpected(std::move(chunk.error()));
    if (*chunk) {
        auto location = coordinate.location();
        if (auto planets = (*chunk)->get().systemObjects.find_ref(location))
            return planets;
        pendingSystemRequests_.try_emplace(location);
    }
    return std::nullopt;
}

std::expected<void, StarException> CelestialSlaveDatabase::signal_region(RectI const& region) {
    return scan_region_fully_loaded(region).transform([](bool) {});
}

std::expected<void, StarException>
CelestialSlaveDatabase::signal_system(CelestialCoordinate const& system) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto found = find_or_request_objects_(system); !found)
        return std::unexpected(std::move(found.error()));
    return {};
}

List<CelestialRequest> CelestialSlaveDatabase::pull_requests() {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);

    List<CelestialRequest> requests;

    for (auto chunkIt = pendingChunkRequests_.begin(); chunkIt != pendingChunkRequests_.end();) {
        auto&& pair = *chunkIt;
        if (!pair.second.running()) {
            requests.push_back(make_left(pair.first));
            pair.second.restart(requestTimeout_);
            ++chunkIt;
        } else if (pair.second.time_up()) {
            chunkIt = pendingChunkRequests_.erase(chunkIt);
        } else {
            ++chunkIt;
        }
    }

    for (auto systemIt = pendingSystemRequests_.begin();
         systemIt != pendingSystemRequests_.end();) {
        auto&& pair = *systemIt;
        if (!pair.second.running()) {
            requests.push_back(make_right(pair.first));
            pair.second.restart(requestTimeout_);
            ++systemIt;
        } else if (pair.second.time_up()) {
            systemIt = pendingSystemRequests_.erase(systemIt);
        } else {
            ++systemIt;
        }
    }

    return requests;
}

std::expected<void, StarException>
CelestialSlaveDatabase::push_responses(List<CelestialResponse> responses) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    for (auto& response : responses) {
        if (auto chunk = response.maybe_left_ref()) {
            pendingChunkRequests_.remove(chunk->get().chunkIndex);
            auto stored =
                chunkCache_.insert_or_assign(chunk->get().chunkIndex, std::move(chunk->get()));
            if (!stored)
                return std::unexpected(std::move(stored.error()));
        } else if (auto objects = response.maybe_right_ref()) {
            pendingSystemRequests_.remove(objects->get().systemLocation);
            auto chunk =
                chunkCache_.find_ref(chunk_index_for(objects->get().systemLocation.vec2()));
            if (!chunk)
                return std::unexpected(std::move(chunk.error()));
            if (*chunk)
                (*chunk)->get().systemObjects[objects->get().systemLocation] =
                    std::move(objects->get().planets);
        }
    }
    return {};
}

void CelestialSlaveDatabase::cleanup() {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    chunkCache_.cleanup();
}

std::expected<std::optional<std::reference_wrapper<CelestialParameters const>>, StarException>
CelestialSlaveDatabase::find_or_request_parameters_(CelestialCoordinate const& coordinate) {
    if (!coordinate)
        return std::unexpected(
            CelestialException("CelestialSlaveDatabase::parameters called on null coordinate"));
    if (coordinate.is_system()) {
        auto chunk = find_or_request_chunk_(chunk_index_for(coordinate));
        if (!chunk)
            return std::unexpected(std::move(chunk.error()));
        if (*chunk)
            return (*chunk)->get().systemParameters.find_ref(coordinate.location());
        return std::nullopt;
    }
    auto system = find_or_request_objects_(coordinate);
    if (!system)
        return std::unexpected(std::move(system.error()));
    if (!*system)
        return std::nullopt;
    auto planetCoordinate = coordinate.planet();
    if (!planetCoordinate)
        return std::unexpected(std::move(planetCoordinate.error()));
    auto planetOrbit = planetCoordinate->orbit_number();
    if (!planetOrbit)
        return std::unexpected(std::move(planetOrbit.error()));
    auto planet = (*system)->get().get(*planetOrbit);
    if (!planet)
        return std::unexpected(std::move(planet.error()));
    if (coordinate.is_planetary_body())
        return std::cref(planet->get().planetParameters);
    auto orbit = coordinate.orbit_number();
    if (!orbit)
        return std::unexpected(std::move(orbit.error()));
    auto satellite = planet->get().satelliteParameters.get(*orbit);
    if (!satellite)
        return std::unexpected(std::move(satellite.error()));
    return *satellite;
}

std::expected<std::optional<CelestialParameters>, StarException>
CelestialSlaveDatabase::parameters(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto value = find_or_request_parameters_(coordinate);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return (*value)->get();
    return std::nullopt;
}

std::expected<std::optional<String>, StarException>
CelestialSlaveDatabase::name(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto value = find_or_request_parameters_(coordinate);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return (*value)->get().name();
    return std::nullopt;
}

std::expected<std::optional<bool>, StarException>
CelestialSlaveDatabase::has_children(CelestialCoordinate const& coordinate) {
    if (!coordinate)
        return std::unexpected(
            CelestialException("CelestialSlaveDatabase::has_children called on null coordinate"));
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto system = find_or_request_objects_(coordinate);
    if (!system)
        return std::unexpected(std::move(system.error()));
    if (*system) {
        if (coordinate.is_system())
            return !(*system)->get().empty();
        if (coordinate.is_planetary_body()) {
            auto orbit = coordinate.orbit_number();
            if (!orbit)
                return std::unexpected(std::move(orbit.error()));
            auto planet = (*system)->get().get(*orbit);
            if (!planet)
                return std::unexpected(std::move(planet.error()));
            return !planet->get().satelliteParameters.empty();
        }
    }
    return std::optional<bool>();
}

std::expected<List<CelestialCoordinate>, StarException>
CelestialSlaveDatabase::children(CelestialCoordinate const& coordinate) {
    auto orbits = child_orbits(coordinate);
    if (!orbits)
        return std::unexpected(std::move(orbits.error()));
    List<CelestialCoordinate> children;
    children.reserve(orbits->size());
    for (auto orbit : *orbits) {
        auto child = coordinate.child(orbit);
        if (!child)
            return std::unexpected(std::move(child.error()));
        children.push_back(std::move(*child));
    }
    return children;
}

std::expected<List<int>, StarException>
CelestialSlaveDatabase::child_orbits(CelestialCoordinate const& coordinate) {
    if (!coordinate)
        return std::unexpected(
            CelestialException("CelestialSlaveDatabase::child_orbits called on null coordinate"));
    if (coordinate.is_satellite_body())
        return std::unexpected(
            CelestialException("CelestialSlaveDatabase::child_orbits called on improper type!"));
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto system = find_or_request_objects_(coordinate);
    if (!system)
        return std::unexpected(std::move(system.error()));
    if (*system) {
        if (coordinate.is_system())
            return (*system)->get().keys();
        if (coordinate.is_planetary_body()) {
            auto orbit = coordinate.orbit_number();
            if (!orbit)
                return std::unexpected(std::move(orbit.error()));
            auto planet = (*system)->get().get(*orbit);
            if (!planet)
                return std::unexpected(std::move(planet.error()));
            return planet->get().satelliteParameters.keys();
        }
    }
    return List<int>();
}

std::expected<List<CelestialCoordinate>, StarException>
CelestialSlaveDatabase::scan_systems(RectI const& region,
                                     std::optional<StringSet> const& includedTypes) {
    List<CelestialCoordinate> systems;
    auto scanned =
        scan_chunks_(region,
                     [&](CelestialChunk const& chunk) -> std::expected<void, StarException> {
                         for (auto const& [location, parameters] : chunk.systemParameters) {
                             if (!contains_system(region, location.vec2()))
                                 continue;
                             if (includedTypes) {
                                 auto type = parameters.get_parameter("typeName", "")
                                                 .and_then([](Json const& value) {
                                                     return value.to_string();
                                                 });
                                 if (!type)
                                     return std::unexpected(std::move(type.error()));
                                 if (!includedTypes->contains(*type))
                                     continue;
                             }
                             systems.emplace_back(location);
                         }
                         return {};
                     });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    return systems;
}

std::expected<List<std::pair<Vec2I, Vec2I>>, StarException>
CelestialSlaveDatabase::scan_constellation_lines(RectI const& region) {
    List<std::pair<Vec2I, Vec2I>> lines;
    auto scanned =
        scan_chunks_(region,
                     [&](CelestialChunk const& chunk) -> std::expected<void, StarException> {
                         for (auto const& constellation : chunk.constellations)
                             for (auto const& line : constellation)
                                 if (region.intersects(Line2I(line.first, line.second)))
                                     lines.push_back(line);
                         return {};
                     });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    return lines;
}

std::expected<bool, StarException>
CelestialSlaveDatabase::scan_region_fully_loaded(RectI const& region) {
    return scan_chunks_(region, [](CelestialChunk const&) -> std::expected<void, StarException> {
        return {};
    });
}

void CelestialSlaveDatabase::invalidate_cache_for(CelestialCoordinate const& coordinate) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);

    chunkCache_.erase(chunk_index_for(coordinate));
}

}  // namespace Star
