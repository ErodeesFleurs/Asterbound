import std;
import star.algorithm;
import star.assets;
import star.celestial_coordinate;
import star.celestial_database;
import star.celestial_graphics;
import star.celestial_parameters;
import star.celestial_types;
import star.either;
import star.file;
import star.format;
import star.game_types;
import star.game_test;
import star.json;
import star.list;
import star.map;
import star.net_packets;
import star.rect;
import star.root;
import star.sky_parameters;
import star.static_random;
import star.string;
import star.system_world;
import star.system_world_server;
import star.system_world_server_thread;
import star.time;
import star.uuid;
import star.vector;
import star.warping;

#include "gtest/gtest.h"

using namespace Star;

namespace {
CelestialBaseInformation base_info(int chunkSize = 4) {
    return {3, 2, chunkSize, {-100, 100}, {0, 10}, false};
}

void expect_system_request(CelestialSlaveDatabase& database, Vec3I const& location) {
    auto requests = database.pull_requests();
    ASSERT_EQ(requests.size(), 1u);
    ASSERT_TRUE(requests[0].is_right());
    EXPECT_EQ(requests[0].right_ref(), location);
}

void load_system_fixture(Root& root, std::shared_ptr<SystemWorldServer>& world) {
    Vec3I const location{1, 1, 7};
    auto assets = root.assets();
    ASSERT_TRUE(assets);
    auto database = CelestialSlaveDatabase::create(*assets, root.random(), base_info());
    ASSERT_TRUE(database);
    auto star = CelestialParameters::create(root, CelestialCoordinate{location}, 5, "Star",
                                            JsonObject{{"spaceThreatLevel", 1}});
    ASSERT_TRUE(star);
    CelestialChunk chunk;
    chunk.chunkIndex = {0, 0};
    chunk.systemParameters[location] = std::move(*star);
    CelestialSystemObjects bodies{location, {}};
    for (int orbit : {3, 1}) {
        auto planet = CelestialParameters::create(root, CelestialCoordinate{location, orbit}, orbit,
                                                  "Planet", JsonObject{});
        ASSERT_TRUE(planet);
        bodies.planets[orbit].planetParameters = std::move(*planet);
    }
    ASSERT_TRUE((*database)->push_responses({make_left(std::move(chunk)),
                                             make_right(std::move(bodies))}));
    auto loaded = SystemWorldServer::create(root,
        JsonObject{{"location", JsonArray{1, 1, 7}}, {"objects", JsonArray{}},
                   {"lastSpawn", 0}, {"objectSpawnTime", 1e10}},
        std::make_shared<Clock>(false), *database);
    ASSERT_TRUE(loaded) << loaded.error().what();
    world = std::move(*loaded);
}

const GameTestRegistration DOCK_EXPIRY(
    "SystemWorld", "SpawnBetweenOrbitsAndRetainExpiredDockUntilShipRemoval", [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world));
        Uuid const visitor{root.random()}, dock{root.random()}, ship{root.random()};
        auto packet = std::make_shared<SystemObjectSpawnPacket>("researchship", visitor,
                                                                std::nullopt, JsonObject{});
        ASSERT_TRUE(world->handle_incoming_packet(1, packet));
        auto spawned = world->get_object(visitor);
        ASSERT_TRUE(spawned);
        auto const radius = spawned->position().magnitude();
        auto const& config = world->system_config();
        float lower = config.starSize / 2 + config.objectSpawnPadding;
        bool inGap = false;
        // Position is stored as Cartesian floats; allow rounding when recovering its radius.
        constexpr float TOLERANCE = 0.001f;
        for (int orbit : {1, 3}) {
            CelestialCoordinate const planet{world->location(), orbit};
            auto distance = world->planet_orbit_distance(planet);
            auto size = world->cluster_size(planet);
            ASSERT_TRUE(distance && size);
            float upper = *distance - *size / 2 - config.objectSpawnPadding;
            inGap |= radius >= std::min(lower, upper) - TOLERANCE &&
                     radius <= std::max(lower, upper) + TOLERANCE;
            lower = *distance + *size / 2 + config.objectSpawnPadding;
        }
        EXPECT_TRUE(inGap || (radius >= lower - TOLERANCE &&
                              radius <= lower + config.objectSpawnPadding + TOLERANCE));

        auto dockConfig = world->system_object_config("researchship", dock);
        ASSERT_TRUE(dockConfig);
        dockConfig->permanent = false;
        dockConfig->moving = true;
        dockConfig->lifeTime = 0;
        auto object = SystemObject::create(root, std::move(*dockConfig), dock, {20, 30}, -1.0);
        ASSERT_TRUE(object);
        ASSERT_EQ(world->add_object(*object), true);
        ASSERT_TRUE(world->add_client_ship(1, ship, 1, dock));
        ASSERT_TRUE(world->update(0));
        EXPECT_EQ(world->get_object(dock), *object);
        ASSERT_TRUE(world->remove_client_ship(1));
        ASSERT_TRUE(world->update(0));
        EXPECT_EQ(world->get_object(dock), *object);
        ASSERT_TRUE(world->update(0));
        EXPECT_FALSE(world->get_object(dock));
    });

const GameTestRegistration REUSED_CONNECTION(
    "SystemWorld", "ReusedConnectionDoesNotInheritDockWarp", [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world));
        Uuid const dock{root.random()};
        auto config = world->system_object_config("playerstation", dock);
        ASSERT_TRUE(config);
        config->warpAction = WarpToWorld{InstanceWorldId{"Dock"}};
        config->threatLevel = 2;
        auto station = SystemObject::create(root, std::move(*config), dock, {20, 30});
        ASSERT_TRUE(station);
        ASSERT_EQ(world->add_object(*station), true);
        SystemWorldServerThread thread{world->location(), world, {}};
        thread.set_pause(std::make_shared<std::atomic<bool>>(true));
        ASSERT_TRUE(thread.add_client(1, Uuid{root.random()}, 1, dock));
        ASSERT_TRUE(thread.update());
        auto snapshot = thread.active_instance_worlds();
        List<InstanceWorldId> const expected{InstanceWorldId{"Dock", dock, 2}};
        ASSERT_EQ(snapshot, expected);
        ASSERT_TRUE(thread.client_warp_action(1));
        ASSERT_TRUE(thread.remove_client(1));
        ASSERT_TRUE(thread.add_client(1, Uuid{root.random()}, 1, Vec2F{0, 0}));
        EXPECT_FALSE(thread.client_warp_action(1));
        ASSERT_TRUE(thread.update());
        EXPECT_TRUE(thread.active_instance_worlds().empty());
        EXPECT_EQ(snapshot, expected);
    });

const GameTestRegistration IN_FLIGHT_REQUESTS(
    "CelestialDatabase", "SystemRequestIsDeduplicatedUntilResponse", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto database =
            CelestialSlaveDatabase::create(*assets, fixture.root().random(), base_info());
        ASSERT_TRUE(database) << database.error().what();
        auto& slave = **database;
        Vec3I location{1, -1, 7};
        CelestialCoordinate system(location);
        CelestialChunk chunk;
        chunk.chunkIndex = {0, -1};
        ASSERT_TRUE(slave.push_responses({make_left(chunk)}));

        ASSERT_TRUE(slave.signal_system(system));
        ASSERT_NO_FATAL_FAILURE(expect_system_request(slave, location));
        auto orbits = slave.child_orbits(system);
        ASSERT_TRUE(orbits);
        EXPECT_TRUE(orbits->empty());
        ASSERT_TRUE(slave.signal_system(system));
        EXPECT_TRUE(slave.pull_requests().empty());

        ASSERT_TRUE(slave.push_responses({make_right(CelestialSystemObjects{location, {}})}));
        auto children = slave.has_children(system);
        ASSERT_TRUE(children);
        EXPECT_EQ(*children, std::optional<bool>(false));
        EXPECT_TRUE(slave.pull_requests().empty());
        // A fresh summary lacks details. The previous response cleared its pending timer.
        ASSERT_TRUE(slave.push_responses({make_left(std::move(chunk))}));
        ASSERT_TRUE(slave.signal_system(system));
        ASSERT_NO_FATAL_FAILURE(expect_system_request(slave, location));
    });

const GameTestRegistration
    CELESTIAL_SKY("CelestialDatabase", "SkyKeepsChildOrderAndShadowSources", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto checkResult = [&]<typename Value>(std::expected<Value, StarException> const& result,
                                               std::source_location location =
                                                   std::source_location::current()) {
            return result || fixture.check(false, result.error().what(), location);
        };
        auto assets = root.assets();
        if (!checkResult(assets))
            return;
        auto database = CelestialSlaveDatabase::create(*assets, root.random(), base_info());
        if (!checkResult(database))
            return;

        Vec3I const location(1, 1, 7);
        CelestialCoordinate const system(location);
        CelestialCoordinate const planetCoordinate(location, 1);
        auto star = CelestialParameters::create(root, system, 5, "Star",
                                                JsonObject{{"typeName", "whitestar"}});
        if (!checkResult(star))
            return;
        CelestialChunk chunk;
        chunk.chunkIndex = {0, 0};
        chunk.systemParameters[location] = std::move(*star);
        if (!checkResult((*database)->push_responses({make_left(std::move(chunk))})))
            return;
        auto unloaded = SkyParameters::create(root, planetCoordinate, *database);
        if (!checkResult(unloaded))
            return;
        fixture.check(unloaded->sunType.empty(), "Unloaded planet sky has no sun type");
        fixture.check(unloaded->nearbyMoons.empty(), "Unloaded planet sky has no moons");

        CelestialSystemObjects objects{location, {}};
        auto& planet = objects.planets[1];
        auto parent =
            CelestialParameters::create(root, planetCoordinate, 41, "Planet",
                                        JsonObject{{"worldType", "Terrestrial"},
                                                   {"worldSize", "small"},
                                                   {"terrestrialType", JsonArray{"garden"}}});
        if (!checkResult(parent))
            return;
        planet.planetParameters = std::move(*parent);
        for (int orbit : {2, 1}) {
            auto moon = CelestialParameters::create(root, CelestialCoordinate(location, 1, orbit),
                                                    41 + orbit, "Moon",
                                                    JsonObject{{"worldType", "GasGiant"},
                                                               {"imageScale", 1.0f / orbit}});
            if (!checkResult(moon))
                return;
            planet.satelliteParameters[orbit] = std::move(*moon);
        }
        if (!checkResult((*database)->push_responses({make_right(std::move(objects))})))
            return;
        auto children = (*database)->children(planetCoordinate);
        if (!checkResult(children) ||
            !fixture.check(children->size() == 2u, "Fixture planet has two moon coordinates"))
            return;
        auto planetSnapshot = (*database)->parameters(planetCoordinate);
        if (!checkResult(planetSnapshot) ||
            !fixture.check(bool(*planetSnapshot), "Planet snapshot is present"))
            return;
        auto firstMoon = (*database)->parameters((*children)[0]);
        if (!checkResult(firstMoon) ||
            !fixture.check(bool(*firstMoon), "First moon snapshot is present"))
            return;
        auto secondMoon = (*database)->parameters((*children)[1]);
        if (!checkResult(secondMoon) ||
            !fixture.check(bool(*secondMoon), "Second moon snapshot is present"))
            return;

        auto checkBody =
            [&](SkyBody const& body, std::uint64_t observerSeed, CelestialParameters const& world,
                std::optional<std::reference_wrapper<CelestialParameters const>> shadow) {
                auto layers = CelestialGraphics::draw_world(root, world, shadow);
                if (!checkResult(layers))
                    return;
                fixture.check(body.layers == *layers,
                              "Body layers match the chosen world and shadow");
                fixture.check(body.position ==
                                  Vec2F(static_random_float(observerSeed, world.seed(), "x"),
                                        static_random_float(observerSeed, world.seed(), "y")),
                              "Body position preserves the observer/world random keys");
            };
        auto planetSky = SkyParameters::create(root, planetCoordinate, *database);
        if (!checkResult(planetSky))
            return;
        fixture.check(planetSky->sunType == "whitestar",
                      "Sky uses the celestial system's sun type");
        fixture.check(planetSky->seed == static_random_u64((**planetSnapshot).seed(), "SkySeed"),
                      "Planet sky seed matches the body seed");
        fixture.check(!planetSky->nearbyPlanet, "Planet sky has no nearby parent");
        if (!fixture.check(planetSky->nearbyMoons.size() == 2u, "Planet sky has both moons"))
            return;
        auto parentShadow = std::cref(**planetSnapshot);
        checkBody(planetSky->nearbyMoons[0], (**planetSnapshot).seed(), **firstMoon, parentShadow);
        checkBody(planetSky->nearbyMoons[1], (**planetSnapshot).seed(), **secondMoon, parentShadow);

        auto moonSky = SkyParameters::create(root, (*children)[0], *database);
        if (!checkResult(moonSky) ||
            !fixture.check(bool(moonSky->nearbyPlanet), "Moon sky has a nearby parent"))
            return;
        checkBody(*moonSky->nearbyPlanet, (**firstMoon).seed(), **planetSnapshot, std::nullopt);
        if (!fixture.check(moonSky->nearbyMoons.size() == 1u,
                           "Moon sky excludes the observer moon"))
            return;
        checkBody(moonSky->nearbyMoons[0], (**firstMoon).seed(), **secondMoon, parentShadow);

        auto server = SystemWorldServer::create(root,
                                                JsonObject{{"location", JsonArray{1, 1, 7}},
                                                           {"objects", JsonArray{}},
                                                           {"lastSpawn", 0},
                                                           {"objectSpawnTime", 1}},
                                                std::make_shared<Clock>(false), *database);
        if (!checkResult(server))
            return;
        constexpr ConnectionId CLIENT_ID = MIN_CLIENT_CONNECTION_ID;
        auto shipId = Uuid::from_hex("00000000000000000000000000000001");
        if (!checkResult(shipId))
            return;
        if (!checkResult((*server)->add_client_ship(CLIENT_ID, *shipId, 1.0f,
                                                    CelestialOrbit{planetCoordinate, 1, 0.0,
                                                                   Vec2F(200, 0)})))
            return;
        auto orbitSky = (*server)->client_sky_parameters(CLIENT_ID);
        if (!checkResult(orbitSky))
            return;
        auto first = (*server)->system_config().emptySkyParameters.nearbyMoons.size();
        if (!fixture.check(orbitSky->nearbyMoons.size() == first + 3,
                           "Orbit sky appends the parent and both moons"))
            return;
        auto orbitSeed = static_random_u64(Star::to_string(location));
        CelestialParameters const defaultShadow;
        checkBody(orbitSky->nearbyMoons[first], orbitSeed, **planetSnapshot,
                  std::cref(defaultShadow));
        auto selfLayers = CelestialGraphics::draw_world(root, **planetSnapshot, std::nullopt);
        if (!checkResult(selfLayers))
            return;
        fixture.check(orbitSky->nearbyMoons[first].layers != *selfLayers,
                      "Orbit's first body uses default shadow instead of its own");
        checkBody(orbitSky->nearbyMoons[first + 1], orbitSeed, **firstMoon, parentShadow);
        checkBody(orbitSky->nearbyMoons[first + 2], orbitSeed, **secondMoon, parentShadow);
    });

const GameTestRegistration TIMEOUT_REREGISTRATION(
    "CelestialDatabase", "ExpiredSystemRequestCanBeRegisteredAgain", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"requestTimeout":0})"),
                                     File::relative_to(*directory, "celestial.config")));
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets =
            Assets::create(root.logger(), root.random(), root.log_map(), settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        auto database = CelestialSlaveDatabase::create(*assets, root.random(), base_info());
        ASSERT_TRUE(database) << database.error().what();
        auto& slave = **database;
        Vec3I location{1, -1, 7};
        CelestialChunk chunk;
        chunk.chunkIndex = {0, -1};
        ASSERT_TRUE(slave.push_responses({make_left(std::move(chunk))}));
        ASSERT_TRUE(slave.signal_system(CelestialCoordinate(location)));
        ASSERT_NO_FATAL_FAILURE(expect_system_request(slave, location));
        EXPECT_TRUE(slave.pull_requests().empty());  // Reap the zero-duration in-flight timer.
        ASSERT_TRUE(slave.signal_system(CelestialCoordinate(location)));
        ASSERT_NO_FATAL_FAILURE(expect_system_request(slave, location));
    });

const GameTestRegistration REGION_PREFETCH(
    "CelestialDatabase", "EachScanReturnsCachedDataAndRequestsEveryMissingChunk",
    [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        Vec3I included{-3, -3, 1};
        RectI region(-3, -3, 3, 3);
        for (int scan = 0; scan < 4; ++scan) {
            SCOPED_TRACE(scan);
            auto database =
                CelestialSlaveDatabase::create(*assets, fixture.root().random(), base_info());
            ASSERT_TRUE(database) << database.error().what();
            auto& slave = **database;
            CelestialChunk cached;
            cached.chunkIndex = {-1, -1};
            cached.systemParameters[included] = CelestialParameters();
            cached.constellations = {{{{-3, -3}, {-1, -1}}}};
            ASSERT_TRUE(slave.push_responses({make_left(std::move(cached))}));
            if (scan == 0) {
                auto loaded = slave.scan_region_fully_loaded(region);
                ASSERT_TRUE(loaded);
                EXPECT_FALSE(*loaded);
            } else if (scan == 1) {
                auto systems = slave.scan_systems(region);
                ASSERT_TRUE(systems);
                EXPECT_EQ(*systems, List<CelestialCoordinate>{CelestialCoordinate(included)});
            } else if (scan == 2) {
                auto lines = slave.scan_constellation_lines(region);
                ASSERT_TRUE(lines);
                ASSERT_EQ(lines->size(), 1u);
                EXPECT_EQ((*lines)[0].first, Vec2I(-3, -3));
                EXPECT_EQ((*lines)[0].second, Vec2I(-1, -1));
            } else {
                ASSERT_TRUE(slave.signal_region(region));
            }
            std::set<std::pair<int, int>> pending;
            auto requests = slave.pull_requests();
            ASSERT_EQ(requests.size(), 3u);
            for (auto const& request : requests) {
                ASSERT_TRUE(request.is_left());
                auto index = request.left_ref();
                pending.emplace(index[0], index[1]);
                CelestialChunk chunk;
                chunk.chunkIndex = index;
                if (index == Vec2I(0, 0)) {
                    chunk.systemParameters[Vec3I(3, 1, 2)] = CelestialParameters();
                    chunk.systemParameters[Vec3I(1, 3, 2)] = CelestialParameters();
                }
                ASSERT_TRUE(slave.push_responses({make_left(std::move(chunk))}));
            }
            EXPECT_EQ(pending, (std::set<std::pair<int, int>>{{-1, 0}, {0, -1}, {0, 0}}));
            auto loaded = slave.scan_region_fully_loaded(region);
            ASSERT_TRUE(loaded);
            EXPECT_TRUE(*loaded);
            auto systems = slave.scan_systems(region);
            ASSERT_TRUE(systems);
            std::set<CelestialCoordinate> expected{CelestialCoordinate(included),
                                                   CelestialCoordinate(Vec3I(3, 1, 2)),
                                                   CelestialCoordinate(Vec3I(1, 3, 2))};
            EXPECT_EQ((std::set<CelestialCoordinate>(systems->begin(), systems->end())), expected);
            EXPECT_TRUE(slave.pull_requests().empty());
        }
    });

const GameTestRegistration EXTREME_GEOMETRY(
    "CelestialDatabase", "ChunkGeometryIsHalfOpenAndUsesSafeFloorDivision", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        constexpr int LOW = std::numeric_limits<int>::min(), HIGH = std::numeric_limits<int>::max();
        auto database =
            CelestialSlaveDatabase::create(*assets, fixture.root().random(), base_info(3));
        ASSERT_TRUE(database) << database.error().what();
        auto& slave = **database;
        ASSERT_TRUE(slave.signal_region(RectI(LOW, -3, LOW + 1, 0)));
        ASSERT_TRUE(slave.signal_region(RectI(0, 0, 0, HIGH)));
        ASSERT_TRUE(slave.signal_system(CelestialCoordinate(Vec3I(HIGH, LOW, 1))));
        auto requests = slave.pull_requests();
        ASSERT_EQ(requests.size(), 2u);
        std::set<std::pair<int, int>> indexes;
        for (auto const& request : requests) {
            ASSERT_TRUE(request.is_left());
            auto index = request.left_ref();
            indexes.emplace(index[0], index[1]);
        }
        EXPECT_EQ(indexes,
                  (std::set<std::pair<int, int>>{{-715827883, -1}, {715827882, -715827883}}));

        auto master = CelestialMasterDatabase::create(fixture.root());
        ASSERT_TRUE(master) << master.error().what();
        EXPECT_FALSE((*master)->respond_to_request(make_left(Vec2I(HIGH, HIGH))));
        ASSERT_TRUE((*master)->close());
    });

const GameTestRegistration INVALID_GEOMETRY(
    "CelestialDatabase", "RejectsInvalidGeometryOnBothSides", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/celestial.config");
        ASSERT_TRUE(config) << config.error().what();
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(overlay, "preload.config")));
        for (auto [size, z] : std::array{std::pair{0, Vec2I(0, 1)}, std::pair{-1, Vec2I(0, 1)},
                                         std::pair{4, Vec2I(3, 3)}, std::pair{4, Vec2I(8, 3)}}) {
            auto info = base_info(size);
            info.zCoordRange = z;
            auto slave = CelestialSlaveDatabase::create(*assets, fixture.root().random(), info);
            EXPECT_FALSE(slave);
            auto const field = size <= 0 ? String("chunkSize") : String("zCoordRange");
            auto changed = config->set(field, size <= 0 ? Json(size) : Json(JsonArray{z[0], z[1]}));
            ASSERT_TRUE(changed);
            auto text = changed->repr();
            ASSERT_TRUE(text);
            ASSERT_TRUE(File::write_file(*text, File::relative_to(overlay, "celestial.config")));
            auto settings = fixture.root_settings();
            settings.assetDirectories.clear();
            settings.assetSources = {overlay};
            settings.storageDirectory = File::relative_to(*directory, "storage");
            settings.runtimeConfigFile = {};
            settings.logDirectory = {};
            settings.logFile = {};
            settings.includeUGC = false;
            settings.assetsSettings.workerPoolSize = 1;
            auto root = Root::create(std::move(settings));
            ASSERT_TRUE(root) << root.error().what();
            auto master = CelestialMasterDatabase::create(**root);
            ASSERT_FALSE(master);
            EXPECT_NE(std::string_view(master.error().what()).find(field.utf8()),
                      std::string_view::npos)
                << master.error().what();
        }
    });
}  // namespace
