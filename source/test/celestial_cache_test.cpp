import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.casting;
import star.celestial_coordinate;
import star.celestial_database;
import star.celestial_graphics;
import star.celestial_parameters;
import star.celestial_types;
import star.data_stream;
import star.data_stream_devices;
import star.either;
import star.file;
import star.format;
import star.game_types;
import star.game_test;
import star.hash;
import star.json;
import star.list;
import star.logging;
import star.map;
import star.material_database;
import star.net_packet_socket;
import star.net_packets;
import star.player_universe_map;
import star.rect;
import star.root;
import star.sky_parameters;
import star.static_random;
import star.string;
import star.system_world;
import star.system_world_client;
import star.system_world_server;
import star.system_world_server_thread;
import star.time;
import star.universe_server;
import star.universe_connection;
import star.universe_settings;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.warping;
import star.world_server;
import star.world_server_thread;

#include "gtest/gtest.h"

namespace Star {
struct UniverseServerTempWorldTestAccess {
    static void set_clock(UniverseServer& server, std::int64_t milliseconds) {
        server.universeClock_->stop();
        server.universeClock_->set_milliseconds(milliseconds);
    }

    static auto create_world(UniverseServer& server, InstanceWorldId const& id) {
        std::lock_guard mainLock(server.mainLock_);
        std::shared_lock clientsLock(server.clientsLock_);
        return server.create_world_(id);
    }

    static void register_system(UniverseServer& server,
                                std::shared_ptr<SystemWorldServerThread> const& system) {
        std::lock_guard lock(server.mainLock_);
        server.systemWorlds_.set(system->location(), system);
    }

    static auto expire(UniverseServer& server) {
        std::lock_guard lock(server.mainLock_);
        return server.expire_temp_worlds_();
    }

    static auto sweep(UniverseServer& server) {
        return server.shutdown_inactive_worlds_();
    }

    static auto process_flags(UniverseServer& server) {
        return server.process_universe_flags_();
    }
    static bool has_world_request(UniverseServer& server, InstanceWorldId const& id) {
        std::lock_guard lock(server.mainLock_);
        return server.worlds_.contains(id);
    }

    static std::expected<VersionedJson, StarException> checkpoint(UniverseServer& server,
                                                                  String const& path) {
        if (auto saved = server.save_temp_world_index_(); !saved)
            return std::unexpected(std::move(saved.error()));
        return VersionedJson::read_file(path);
    }
};
}  // namespace Star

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

struct SystemFixtureSettings {
    std::shared_ptr<Clock> clock = std::make_shared<Clock>(false);
    double spawnInterval = 1e10;
    bool innerPlanet = true;
    bool outerAsteroids = false;
};

void load_system_fixture(Root& root, std::shared_ptr<SystemWorldServer>& world,
                         SystemFixtureSettings settings = {}) {
    Vec3I const location{1, 1, 7};
    auto assets = root.assets();
    ASSERT_TRUE(assets);
    auto database = CelestialSlaveDatabase::create(*assets, root.random(), base_info());
    ASSERT_TRUE(database);
    auto star =
        CelestialParameters::create(root, CelestialCoordinate{location}, 5, "Star",
                                    JsonObject{{"spaceThreatLevel", 1}, {"typeName", "whitestar"}});
    ASSERT_TRUE(star);
    CelestialChunk chunk;
    chunk.chunkIndex = {0, 0};
    chunk.systemParameters[location] = std::move(*star);
    CelestialSystemObjects bodies{location, {}};
    for (int orbit : {3, 1}) {
        if (orbit == 1 && !settings.innerPlanet)
            continue;
        JsonObject parameters;
        if (orbit == 3 && settings.outerAsteroids)
            parameters["worldType"] = "Asteroids";
        auto planet = CelestialParameters::create(root, CelestialCoordinate{location, orbit}, orbit,
                                                  "Planet", std::move(parameters));
        ASSERT_TRUE(planet);
        bodies.planets[orbit].planetParameters = std::move(*planet);
    }
    ASSERT_TRUE(
        (*database)->push_responses({make_left(std::move(chunk)), make_right(std::move(bodies))}));
    auto loaded = SystemWorldServer::create(root,
                                            JsonObject{{"location", JsonArray{1, 1, 7}},
                                                       {"objects", JsonArray{}},
                                                       {"lastSpawn", 0},
                                                       {"objectSpawnTime", settings.spawnInterval}},
                                            std::move(settings.clock), *database);
    ASSERT_TRUE(loaded) << loaded.error().what();
    world = std::move(*loaded);
}

std::expected<void, StarException> write_temp_index(Root& root, String const& path,
                                                    JsonObject content) {
    auto database = root.content().get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto index = (*database)->make_current_versioned_json("TempWorldIndex", std::move(content));
    if (!index)
        return std::unexpected(std::move(index.error()));
    return VersionedJson::write_file(*index, path);
}

auto temp_index_root(GameTest& fixture, String const& directory,
                     std::optional<String> overlay = {}) {
    auto settings = fixture.root_settings();
    if (overlay)
        settings.assetSources.push_back(std::move(*overlay));
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = String("temp-index.config");
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(std::move(settings));
}

const GameTestRegistration INSTANCE_WORLD_LEVEL_KEYS(
    "Warping", "InstanceWorldLevelsHaveConsistentKeyOrder", [](GameTest&) {
        struct LevelCase {
            std::optional<std::uint32_t> bits;
            int rank;
        };
        constexpr auto LEVELS = std::to_array<LevelCase>({
            {{}, 0},
            {0xff800000u, 1},  // Negative infinity
            {0xbf800000u, 2},  // -1
            {0x80000001u, 3},  // Negative subnormal
            {0x80000000u, 4},  // -0
            {0x00000000u, 4},  // +0
            {0x00000001u, 5},  // Positive subnormal
            {0x3f800000u, 6},  // 1
            {0x40000000u, 7},  // 2
            {0x7f800000u, 8},  // Positive infinity
            {0x7fc00000u, 9},  // Quiet NaN
            {0xff800001u, 9},  // Negative signaling NaN
        });
        auto setLevel = [](InstanceWorldId& id, LevelCase const& level) {
            if (level.bits)
                std::memcpy(&id.level.emplace(), &*level.bits, sizeof(float));
            else
                id.level.reset();
        };
        InstanceWorldId lhs{"key-order"};
        InstanceWorldId rhs{"key-order"};
        ValueHash<InstanceWorldId> const hash;
        for (auto const& left : LEVELS) {
            setLevel(lhs, left);
            for (auto const& right : LEVELS) {
                SCOPED_TRACE(testing::Message() << "level bits " << left.bits.value_or(0) << " vs "
                                                << right.bits.value_or(0));
                setLevel(rhs, right);
                EXPECT_EQ(lhs < rhs, left.rank < right.rank);
                EXPECT_EQ(lhs == rhs, left.rank == right.rank);
                if (left.rank == right.rank)
                    EXPECT_EQ(hash(lhs), hash(rhs));
            }
        }
    });

const GameTestRegistration TEMP_WORLD_LEVEL_IDENTITY(
    "UniverseServerTempWorlds", "RetainsDistinctLevelsAcrossIndexReopenAndExpiry",
    [](GameTest& fixture) {
        using Access = UniverseServerTempWorldTestAccess;
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto const overlay = File::relative_to(*directory, "assets");
        auto const storage = File::relative_to(*directory, "universe");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(storage));
        ASSERT_TRUE(File::write_file(String(R"([
                {"op":"add","path":"/outpost/persistent","value":false},
                {"op":"add","path":"/outpost/tempWorldDeleteTime","value":1000}
            ])"),
                                     File::relative_to(overlay, "instance_worlds.config.patch")));
        auto root = temp_index_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();

        Uuid const uuid{(*root)->random()};
        auto const prefix = Star::format("outpost-{}", uuid.hex());
        auto const indexFile = File::relative_to(storage, "tempworlds.index");
        std::array<String, 3> const files{
            File::relative_to(storage, prefix + ".tempworld"),
            File::relative_to(storage, prefix + "-1.tempworld"),
            File::relative_to(storage, prefix + "-2.tempworld"),
        };
        std::array<std::optional<float>, 3> const levels{std::nullopt, 1.0f, 2.0f};
        std::array<std::int64_t, 3> const timestamps{200, 100, 300};
        std::array<String, 3> keys;
        JsonObject allEntries;
        {
            auto universe = UniverseServer::create(**root, storage, true);
            ASSERT_TRUE(universe) << universe.error().what();
            for (std::size_t i = 0; i < levels.size(); ++i) {
                InstanceWorldId const id{"outpost", uuid, levels[i]};
                auto key = print_world_id(id);
                ASSERT_TRUE(key) << key.error().what();
                keys[i] = std::move(*key);
                allEntries.set(keys[i], JsonArray{timestamps[i], 1000});

                Access::set_clock(**universe, timestamps[i]);
                auto world = Access::create_world(**universe, id);
                ASSERT_TRUE(world && *world)
                    << (world ? "instance producer did not start a world" : world.error().what());
                EXPECT_EQ((*world)->world_id(), WorldId(id));
                EXPECT_EQ(File::is_regular_file(files[i]), true);
            }
            auto closed = (*universe)->close();
            ASSERT_TRUE(closed) << closed.error().what();
        }
        auto saved = VersionedJson::read_file(indexFile);
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(saved->content, Json(allEntries));
        {
            auto universe = UniverseServer::create(**root, storage, true);
            ASSERT_TRUE(universe) << universe.error().what();
            for (auto const& path : files)
                EXPECT_EQ(File::is_regular_file(path), true);

            Access::set_clock(**universe, 1101);
            auto expired = Access::expire(**universe);
            ASSERT_TRUE(expired) << expired.error().what();
            EXPECT_EQ(File::is_regular_file(files[0]), true);
            EXPECT_EQ(File::is_regular_file(files[1]), false);
            EXPECT_EQ(File::is_regular_file(files[2]), true);

            auto closed = (*universe)->close();
            ASSERT_TRUE(closed) << closed.error().what();
        }
        auto remaining = VersionedJson::read_file(indexFile);
        ASSERT_TRUE(remaining) << remaining.error().what();
        Json const expected = JsonObject{{keys[0], JsonArray{timestamps[0], 1000}},
                                         {keys[2], JsonArray{timestamps[2], 1000}}};
        EXPECT_EQ(remaining->content, expected);
    });

const GameTestRegistration TEMP_WORLD_LIFECYCLE(
    "UniverseServerTempWorlds", "PublishesAndExpiresOnlyInactiveUndockedWorlds",
    [](GameTest& fixture) {
        using Access = UniverseServerTempWorldTestAccess;
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto storage = File::relative_to(*directory, "universe");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(storage));
        ASSERT_TRUE(File::write_file(String(R"([
                {"op":"add","path":"/outpost/persistent","value":false},
                {"op":"add","path":"/outpost/tempWorldDeleteTime","value":1000}
            ])"),
                                     File::relative_to(overlay, "instance_worlds.config.patch")));
        auto root = temp_index_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();

        Uuid const dockUuid{(*root)->random()};
        InstanceWorldId const dockId{"temp-index-dock", dockUuid, 2};
        InstanceWorldId const idleId{"temp-index-idle"};
        InstanceWorldId const producedId{"outpost"};
        auto const dockKey = print_world_id(dockId);
        auto const idleKey = print_world_id(idleId);
        auto const producedKey = print_world_id(producedId);
        ASSERT_TRUE(dockKey && idleKey && producedKey);
        auto const dockFile =
            File::relative_to(storage,
                              Star::format("temp-index-dock-{}-2.tempworld", dockUuid.hex()));
        auto const idleFile = File::relative_to(storage, "temp-index-idle.tempworld");
        auto const producedFile = File::relative_to(storage, "outpost.tempworld");
        auto const indexFile = File::relative_to(storage, "tempworlds.index");
        Json const initialExpiry = JsonArray{100, 1000};
        ASSERT_TRUE(File::write_file(String("docked instance"), dockFile));
        ASSERT_TRUE(File::write_file(String("idle instance"), idleFile));
        auto seeded =
            write_temp_index(**root, indexFile,
                             JsonObject{{*dockKey, initialExpiry}, {*idleKey, initialExpiry}});
        ASSERT_TRUE(seeded) << seeded.error().what();

        auto universe = UniverseServer::create(**root, storage, true);
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] {
            auto closed = (*universe)->close();
            EXPECT_TRUE(closed) << closed.error().what();
        });
        auto& server = **universe;
        Access::set_clock(server, 100);
        // This waits under the main lock for the real worker to publish the entry.
        auto produced = Access::create_world(server, producedId);
        ASSERT_TRUE(produced && *produced)
            << (produced ? "instance producer did not start a world" : produced.error().what());
        ASSERT_EQ(File::is_regular_file(producedFile), true);
        auto published = Access::checkpoint(server, indexFile);
        ASSERT_TRUE(published) << published.error().what();
        EXPECT_EQ(published->content.get(*producedKey), initialExpiry);

        std::shared_ptr<SystemWorldServer> system;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(**root, system));
        auto dockConfig = system->system_object_config("playerstation", dockUuid);
        ASSERT_TRUE(dockConfig) << dockConfig.error().what();
        dockConfig->warpAction = WarpToWorld{InstanceWorldId(dockId.instance)};
        dockConfig->threatLevel = 2;
        auto station = SystemObject::create(**root, std::move(*dockConfig), dockUuid, {20, 30});
        ASSERT_TRUE(station) << station.error().what();
        ASSERT_EQ(system->add_object(*station), true);
        auto systemThread =
            std::make_shared<SystemWorldServerThread>(system->location(), system,
                                                      File::relative_to(storage,
                                                                        "temp-index.system"));
        systemThread->set_pause(std::make_shared<std::atomic<bool>>(true));
        ASSERT_TRUE(systemThread->add_client(1, Uuid{(*root)->random()}, 1, dockUuid));
        ASSERT_TRUE(systemThread->update());
        List<InstanceWorldId> const activeDocks{dockId};
        ASSERT_EQ(systemThread->active_instance_worlds(), activeDocks);
        Access::register_system(server, systemThread);

        Access::set_clock(server, 1100);
        auto atDeadline = Access::expire(server);
        ASSERT_TRUE(atDeadline) << atDeadline.error().what();
        EXPECT_EQ(File::is_regular_file(idleFile), true);
        Access::set_clock(server, 1101);
        auto afterDeadline = Access::expire(server);
        ASSERT_TRUE(afterDeadline) << afterDeadline.error().what();
        EXPECT_EQ(File::is_regular_file(idleFile), false);
        EXPECT_EQ(File::is_regular_file(dockFile), true);
        EXPECT_EQ(File::is_regular_file(producedFile), true);

        Access::set_clock(server, 1200);
        ASSERT_TRUE((*produced)->stop());
        auto retired = Access::sweep(server);
        ASSERT_TRUE(retired) << retired.error().what();
        auto afterRetirement = Access::checkpoint(server, indexFile);
        ASSERT_TRUE(afterRetirement) << afterRetirement.error().what();
        EXPECT_EQ(afterRetirement->content.contains(*idleKey), false);
        EXPECT_EQ(afterRetirement->content.get(*dockKey), initialExpiry);
        Json const retiredExpiry = JsonArray{1200, 1000};
        EXPECT_EQ(afterRetirement->content.get(*producedKey), retiredExpiry);

        ASSERT_TRUE(systemThread->remove_client(1));
        ASSERT_TRUE(systemThread->update());
        ASSERT_TRUE(systemThread->active_instance_worlds().empty());
        Access::set_clock(server, 2201);
        auto expired = Access::sweep(server);
        ASSERT_TRUE(expired) << expired.error().what();
        EXPECT_EQ(File::is_regular_file(dockFile), false);
        EXPECT_EQ(File::is_regular_file(producedFile), false);
        auto finalIndex = Access::checkpoint(server, indexFile);
        ASSERT_TRUE(finalIndex) << finalIndex.error().what();
        EXPECT_EQ(finalIndex->content, Json(JsonObject{}));
    });

const GameTestRegistration TEMP_WORLD_EXPIRY_FAILURE(
    "UniverseServerTempWorlds", "ExpiryFailureRetainsCurrentAndLaterEntries",
    [](GameTest& fixture) {
        using Access = UniverseServerTempWorldTestAccess;
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        // The shared game-test root clears universe files during server startup.
        auto root = temp_index_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto const indexFile = File::relative_to(*directory, "tempworlds.index");
        auto const firstFile = File::relative_to(*directory, "a-first.tempworld");
        auto const lastFile = File::relative_to(*directory, "z-last.tempworld");
        // Real path lookup fails on this component without relying on permissions.
        String const blockedName(std::string(4096, 'm'));
        auto const blockedFile = File::relative_to(*directory, blockedName + ".tempworld");
        ASSERT_FALSE(File::is_regular_file(blockedFile));
        auto const firstKey = print_world_id(InstanceWorldId{"a-first"});
        auto const blockedKey = print_world_id(InstanceWorldId{blockedName});
        auto const lastKey = print_world_id(InstanceWorldId{"z-last"});
        ASSERT_TRUE(firstKey && blockedKey && lastKey);
        ASSERT_TRUE(File::write_file(String("first"), firstFile));
        ASSERT_TRUE(File::write_file(String("last"), lastFile));
        Json const expiry = JsonArray{5, 10};
        auto seeded = write_temp_index(**root, indexFile,
                                       JsonObject{{*firstKey, expiry},
                                                  {*blockedKey, expiry},
                                                  {*lastKey, expiry}});
        ASSERT_TRUE(seeded) << seeded.error().what();

        auto universe = UniverseServer::create(**root, *directory, true);
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] {
            auto closed = (*universe)->close();
            EXPECT_TRUE(closed) << closed.error().what();
        });
        Access::set_clock(**universe, 16);
        auto failed = Access::sweep(**universe);
        ASSERT_FALSE(failed);
        EXPECT_EQ(File::is_regular_file(firstFile), false);
        EXPECT_EQ(File::is_regular_file(lastFile), true);
        auto published = Access::checkpoint(**universe, indexFile);
        ASSERT_TRUE(published) << published.error().what();
        Json const remaining = JsonObject{{*blockedKey, expiry}, {*lastKey, expiry}};
        EXPECT_EQ(published->content, remaining);
    });

const GameTestRegistration FLAG_ACTION_DELIVERY(
    "UniverseServerFlags", "RetriesLookupAndPlacementWithoutReorderingOrReplaying",
    [](GameTest& fixture) {
        using Access = UniverseServerTempWorldTestAccess;
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto storage = File::relative_to(*directory, "universe");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(storage));
        auto write = [&](String const& name, String const& content) {
            return File::write_file(content, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(write("dungeon_worlds.config.patch", R"([
            {"op":"add","path":"/asterboundFlagProbe","value":{
                "worldSize":[128,128],"gravity":80,"ambientLightLevel":[64,64,64],
                "dungeonBaseHeight":20,"primaryDungeon":"asterboundFlagProbe"
            }}
        ])"));
        ASSERT_TRUE(write("instance_worlds.config.patch", R"([
            {"op":"add","path":"/flag-active","value":{
                "type":"FloatingDungeon","dungeonWorld":"asterboundFlagProbe","persistent":true,
                "seed":17,"spawningEnabled":false
            }},
            {"op":"copy","from":"/flag-active","path":"/flag-fresh"}
        ])"));
        ASSERT_TRUE(write("flag-probe.dungeon", R"({
            "metadata":{"name":"asterboundFlagProbe","species":"generic","anchor":["anchor"]},
            "parts":[{"name":"anchor","rules":[],"overrideAllowAlways":true,
                      "def":["tmx","flag-probe.json"]}]
        })"));
        ASSERT_TRUE(write("flag-probe.json", R"({
            "width":1,"height":1,"tilewidth":8,"tileheight":8,
            "tilesets":[{"source":"/flag-probe-tiles.json","firstgid":1}],
            "layers":[{"type":"tilelayer","name":"front","width":1,"height":1,"data":[1]}]
        })"));
        ASSERT_TRUE(write("flag-probe-tiles.json",
                          R"({"tilecount":1,"tileproperties":{"0":{"material":"dirt"}}})"));
        ASSERT_TRUE(write("universeflags.config.patch", R"([
            {"op":"add","path":"/asterboundFlagFirst","value":{"actions":[
                {"type":"placeDungeon","dungeonId":"asterboundFlagProbe",
                 "targetInstance":"flag-active","targetPosition":[20,48]},
                {"type":"placeDungeon","dungeonId":"asterboundFlagProbe",
                 "targetInstance":"flag-blocked","targetPosition":[44,48]},
                {"type":"placeDungeon","dungeonId":"asterboundFlagProbe",
                 "targetInstance":"flag-active","targetPosition":[44,48]}
            ]}},
            {"op":"add","path":"/asterboundFlagLater","value":{"actions":[
                {"type":"placeDungeon","dungeonId":"asterboundFlagProbe",
                 "targetInstance":"flag-active","targetPosition":[76,48]},
                {"type":"placeDungeon","dungeonId":"asterboundFlagProbe",
                 "targetInstance":"flag-fresh","targetPosition":[100,48]}
            ]}}
        ])"));
        auto const blockedPath = File::relative_to(storage, "unique-flag-blocked.world");
        auto const freshPath = File::relative_to(storage, "unique-flag-fresh.world");
        std::error_code linkError;
        std::filesystem::create_symlink("unique-flag-blocked.world", blockedPath.utf8(), linkError);
        if (linkError)
            GTEST_SKIP() << "cannot create the world lookup loop: " << linkError.message();
        if (File::is_regular_file(blockedPath))
            GTEST_SKIP() << "the native file lookup does not follow the world lookup loop";

        auto root = temp_index_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = UniverseServer::create(**root, storage, true);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] {
            auto closed = server.close();
            EXPECT_TRUE(closed) << closed.error().what();
        });
        ASSERT_TRUE(server.set_pause(true));
        auto active = Access::create_world(server, InstanceWorldId{"flag-active"});
        ASSERT_TRUE(active && *active)
            << (active ? "fixture instance did not start" : active.error().what());
        auto materials = (*root)->content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();

        class PlacementLog final : public LogSink {
        public:
            PlacementLog() {
                set_level(LogLevel::Info);
                for (auto x : {20, 44, 76, 100})
                    messages_.push_back(
                        Star::format("Placing dungeon asterboundFlagProbe at {}", Vec2I{x, 48}));
            }
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                for (std::size_t i = 0; i < messages_.size(); ++i) {
                    if (message != messages_[i].utf8())
                        continue;
                    attempts.push_back(i);
                    if (i == 1 && std::exchange(failOnce_, false))
                        return std::unexpected(StarException("flag dungeon placement interrupted"));
                    break;
                }
                return {};
            }
            List<std::size_t> attempts;
        private:
            List<String> messages_;
            bool failOnce_ = true;
        };
        auto sink = std::make_shared<PlacementLog>();
        auto& logger = (*root)->logger();
        logger.add_sink(sink);
        auto removeSink = make_scope_exit([&] { logger.remove_sink(sink); });

        auto expectMarker = [&](WorldServerThread& thread, int x, bool painted) {
            auto checked = thread.execute_action(
                [&](WorldServerThread&, WorldServer& world) -> std::expected<void, StarException> {
                    Vec2I const marker{x, 47};  // The one-tile TMX anchor paints one tile below.
                    auto loaded = world.generate_region(RectI::with_size(marker, {1, 1}));
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    EXPECT_EQ(world.material(marker, TileLayer::Foreground) == *dirt, painted);
                    return {};
                });
            ASSERT_TRUE(checked) << checked.error().what();
        };
        auto settings = server.universe_settings();
        ASSERT_TRUE(settings->set_flag("asterboundFlagFirst"));
        auto lookupFailure = Access::process_flags(server);
        ASSERT_FALSE(lookupFailure);
        EXPECT_TRUE(lookupFailure.error().what().contains("unique-flag-blocked.world"));
        EXPECT_TRUE(sink->attempts.empty());

        // Retrying admission must reach the old suffix before this newer flag.
        ASSERT_TRUE(settings->set_flag("asterboundFlagLater"));
        ASSERT_TRUE(File::remove(blockedPath));
        auto placementFailure = Access::process_flags(server);
        ASSERT_FALSE(placementFailure);
        EXPECT_TRUE(placementFailure.error().what().contains("flag dungeon placement interrupted"));
        EXPECT_EQ(sink->attempts, (List<std::size_t>{0, 1}));
        ASSERT_NO_FATAL_FAILURE(expectMarker(**active, 20, true));
        ASSERT_NO_FATAL_FAILURE(expectMarker(**active, 44, false));
        ASSERT_NO_FATAL_FAILURE(expectMarker(**active, 76, false));

        auto retried = Access::process_flags(server);
        ASSERT_TRUE(retried) << retried.error().what();
        EXPECT_EQ(sink->attempts, (List<std::size_t>{0, 1, 1, 2}));
        ASSERT_NO_FATAL_FAILURE(expectMarker(**active, 44, true));
        ASSERT_NO_FATAL_FAILURE(expectMarker(**active, 76, true));
        EXPECT_EQ(File::is_regular_file(freshPath), false);

        // An absent target was not queued for eager creation. When explicitly
        // requested, a new instance replays current flags, but stored worlds do not.
        InstanceWorldId const freshId{"flag-fresh"};
        EXPECT_FALSE(Access::has_world_request(server, freshId));
        auto fresh = Access::create_world(server, freshId);
        ASSERT_TRUE(fresh && *fresh)
            << (fresh ? "new flag instance did not start" : fresh.error().what());
        EXPECT_EQ(sink->attempts, (List<std::size_t>{0, 1, 1, 2, 3}));
        ASSERT_NO_FATAL_FAILURE(expectMarker(**fresh, 100, true));
        ASSERT_TRUE((*fresh)->stop());
        auto retired = Access::sweep(server);
        ASSERT_TRUE(retired) << retired.error().what();
        auto reloaded = Access::create_world(server, freshId);
        ASSERT_TRUE(reloaded && *reloaded)
            << (reloaded ? "stored flag instance did not start" : reloaded.error().what());
        ASSERT_NE(*reloaded, *fresh);
        ASSERT_NO_FATAL_FAILURE(expectMarker(**reloaded, 100, true));
        ASSERT_TRUE(Access::process_flags(server));
        EXPECT_EQ(sink->attempts, (List<std::size_t>{0, 1, 1, 2, 3}));
    });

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

std::expected<std::shared_ptr<SystemWorldClient>, StarException> make_system_replica(Root& root) {
    auto map = std::make_shared<PlayerUniverseMap>();
    map->set_server_uuid(Uuid::nil());
    return SystemWorldClient::create(root, std::make_shared<Clock>(false), {}, std::move(map));
}

void apply_system_packets(SystemWorldClient& client, List<std::shared_ptr<Packet>> const& packets) {
    for (auto const& packet : packets) {
        auto handled = client.handle_incoming_packet(packet);
        ASSERT_TRUE(handled) << handled.error().what();
        ASSERT_TRUE(*handled);
    }
}

void expect_state_kind(ByteArray const& state, bool full) {
    DataStreamReader reader(state.span());
    EXPECT_EQ(reader.read<bool>(), full);
}

std::expected<ByteArray, StarException> packet_bytes(Packet const& packet) {
    DataStreamBuffer stream;
    return packet.write(stream).transform([&] { return stream.take_data(); });
}

const GameTestRegistration THREAD_OUTBOXES(
    "SystemWorld", "ThreadOutboxesKeepOrderedBatchesAcrossIndependentSendFailure",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world));
        auto pause = std::make_shared<std::atomic<bool>>(true);
        SystemWorldServerThread thread{world->location(), world, {}};
        thread.set_pause(pause);
        constexpr auto FIRST = MIN_CLIENT_CONNECTION_ID;
        constexpr std::array<ConnectionId, 4> CLIENTS{FIRST, FIRST + 1, FIRST + 2, FIRST + 3};
        std::array const ships{Uuid{root.random()}, Uuid{root.random()}, Uuid{root.random()},
                               Uuid{root.random()}};
        for (std::size_t index = 0; index < CLIENTS.size(); ++index)
            ASSERT_TRUE(thread.add_client(CLIENTS[index], ships[index], 1.0f,
                                          Vec2F{100.0f + float(index), 20.0f}));
        EXPECT_TRUE(std::ranges::is_permutation(thread.clients(), CLIENTS));
        ASSERT_TRUE(thread.update());
        for (std::size_t index = 0; index < CLIENTS.size(); ++index) {
            auto packets = thread.pull_outgoing_packets(CLIENTS[index]);
            ASSERT_EQ(packets.size(), CLIENTS.size() - index);
            auto start = as<SystemWorldStartPacket>(packets.front());
            ASSERT_TRUE(start);
            EXPECT_EQ(start->clientShip.first, ships[index]);
            for (std::size_t packet = 1; packet < packets.size(); ++packet)
                ASSERT_TRUE(as<SystemShipCreatePacket>(packets[packet]));
        }

        constexpr std::size_t TICKS = 16;
        // Empty-outbox sample: paused updates and destructive pulls for all four clients.
        for (std::size_t tick = 0; tick < TICKS; ++tick) {
            ASSERT_TRUE(thread.update());
            for (auto client : CLIENTS)
                EXPECT_TRUE(thread.pull_outgoing_packets(client).empty());
        }

        pause->store(false);
        // Accumulating-outbox sample: unpaused updates with no pulls or membership changes.
        for (std::size_t tick = 0; tick < TICKS; ++tick)
            ASSERT_TRUE(thread.update());

        ASSERT_TRUE(thread.remove_client(CLIENTS.back()));
        EXPECT_TRUE(thread.pull_outgoing_packets(CLIENTS.back()).empty());
        ASSERT_TRUE(thread.update());
        auto members = thread.clients();
        ASSERT_TRUE(std::ranges::is_permutation(members, CLIENTS | std::views::take(3)));

        auto transport = UniverseConnectionServer::create(
            root.logger(),
            [](UniverseConnectionServer&, ConnectionId,
               List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> {
                return std::unexpected(StarException("Unexpected inbound system test packet"));
            },
            1);
        ASSERT_TRUE(transport) << transport.error().what();
        // A failed send consumes the pulled batch, not the outboxes of other clients.
        auto const missing = members.front();
        auto rejected = thread.pull_outgoing_packets(missing);
        ASSERT_EQ(rejected.size(), TICKS + 2);
        EXPECT_FALSE((*transport)->send_packets(missing, std::move(rejected)));
        EXPECT_TRUE(thread.pull_outgoing_packets(missing).empty());
        for (auto client : members | std::views::drop(1)) {
            SCOPED_TRACE(client);
            auto [serverSocket, clientSocket] = LocalPacketSocket::open_pair();
            ASSERT_TRUE(
                (*transport)->add_connection(client, UniverseConnection(std::move(serverSocket))));
            ASSERT_TRUE((*transport)->send_packets(client, thread.pull_outgoing_packets(client)));
            auto delivered = clientSocket->receive_packets();
            ASSERT_TRUE(delivered) << delivered.error().what();
            ASSERT_EQ(delivered->size(), TICKS + 2);
            for (std::size_t tick = 0; tick <= TICKS; ++tick) {
                auto update = as<SystemWorldUpdatePacket>((*delivered)[tick]);
                ASSERT_TRUE(update);
                EXPECT_TRUE(update->objectUpdates.empty());
                ASSERT_EQ(update->shipUpdates.size(), tick == 0 ? ships.size() : 0u);
                if (tick == 0) {
                    for (auto const& ship : ships) {
                        auto state = update->shipUpdates.find_ref(ship);
                        ASSERT_TRUE(state);
                        expect_state_kind(state->get(), true);
                    }
                }
            }
            auto destroyed = as<SystemShipDestroyPacket>(delivered->back());
            ASSERT_TRUE(destroyed);
            EXPECT_EQ(destroyed->shipUuid, ships.back());
            EXPECT_TRUE(thread.pull_outgoing_packets(client).empty());
        }
        ASSERT_TRUE((*transport)->close());
    });

const GameTestRegistration REGISTERED_SHIP_SPEED(
    "SystemWorld", "SameUuidRejoinRejectsDeferredAndLateSpeedCommands", [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world));
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto delayValue = (*assets)->json("/systemworld.config:clientShip.spaceDepartTime");
        ASSERT_TRUE(delayValue) << delayValue.error().what();
        auto delay = delayValue->as<float>();
        ASSERT_TRUE(delay) << delay.error().what();
        float const departureStep = std::max(1.0f, *delay);

        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        Uuid const uuid{root.random()};
        SystemWorldServerThread thread{world->location(), world, {}};
        thread.set_pause(std::make_shared<std::atomic<bool>>(true));
        ASSERT_TRUE(thread.add_client(CLIENT, uuid, 2.0f, Vec2F{10, 20}));
        auto original = thread.client_registration(CLIENT);
        ASSERT_TRUE(original);
        ASSERT_TRUE(thread.set_client_ship_speed(CLIENT, *original, 100.0f));
        ASSERT_TRUE(thread.remove_client(CLIENT));
        EXPECT_TRUE(thread.no_clients());
        EXPECT_FALSE(thread.client_registration(CLIENT));
        ASSERT_TRUE(thread.add_client(CLIENT, uuid, 3.0f, Vec2F{0, 0}));
        EXPECT_FALSE(thread.no_clients());
        auto current = thread.client_registration(CLIENT);
        ASSERT_TRUE(current);
        thread.set_client_destination(CLIENT, Vec2F{1000.0f * departureStep, 0});
        ASSERT_TRUE(thread.update());
        auto ship = world->client_ship(CLIENT);
        ASSERT_TRUE(ship);
        ASSERT_EQ(ship->uuid(), uuid);
        ASSERT_TRUE(ship->server_update(*world, departureStep));
        EXPECT_FLOAT_EQ(ship->position().x(), 3.0f * departureStep);

        EXPECT_FALSE(thread.set_client_ship_speed(CLIENT, *original, 200.0f));
        ASSERT_TRUE(thread.update());
        ASSERT_TRUE(ship->server_update(*world, 1.0f));
        EXPECT_FLOAT_EQ(ship->position().x(), 3.0f * departureStep + 3.0f);

        ASSERT_TRUE(thread.set_client_ship_speed(CLIENT, *current, 7.0f));
        ASSERT_TRUE(thread.update());
        ASSERT_TRUE(ship->server_update(*world, 1.0f));
        EXPECT_FLOAT_EQ(ship->position().x(), 3.0f * departureStep + 10.0f);
    });

void expect_system_save(SystemWorldServer& world, String const& path) {
    auto expected = world.disk_store();
    ASSERT_TRUE(expected) << expected.error().what();
    auto saved = VersionedJson::read_file(path);
    ASSERT_TRUE(saved) << saved.error().what();
    EXPECT_EQ(saved->identifier, "System");
    EXPECT_EQ(saved->content, *expected);
}

const GameTestRegistration FAILED_THREAD_CLOSE(
    "SystemWorld", "CloseSavesAfterWorkerFailureAndRetriesFailedFinalWrite", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        constexpr char WORKER_ERROR[] = "system fixture worker failure";
        for (bool blocked : {false, true}) {
            SCOPED_TRACE(blocked);
            std::shared_ptr<SystemWorldServer> world;
            ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world));
            auto folder =
                File::relative_to(*directory, blocked ? String("blocked") : String("writable"));
            auto path = File::relative_to(folder, "final.system");
            if (blocked)
                ASSERT_TRUE(File::write_file(String("this is a file, not a directory"), folder));
            else
                ASSERT_TRUE(File::create_directory(folder));

            SystemWorldServerThread thread{world->location(), world, path};
            thread.set_pause(std::make_shared<std::atomic<bool>>(true));
            thread.set_update_action(
                [&](SystemWorldServerThread&) -> std::expected<void, StarException> {
                    return std::unexpected(StarException(WORKER_ERROR));
                });
            auto started = thread.start();
            ASSERT_TRUE(started && *started);
            while (thread.is_running())
                std::this_thread::yield();

            auto closed = thread.close();
            ASSERT_FALSE(closed);
            EXPECT_TRUE(thread.is_joined());
            auto diagnostic = std::string_view(closed.error().what());
            EXPECT_TRUE(diagnostic.contains(WORKER_ERROR)) << diagnostic;
            EXPECT_EQ(diagnostic.contains("final.system"), blocked) << diagnostic;
            if (blocked) {
                ASSERT_TRUE(File::remove(folder));
                ASSERT_TRUE(File::create_directory(folder));
                auto retried = thread.close();
                ASSERT_FALSE(retried);
                auto retryDiagnostic = std::string_view(retried.error().what());
                EXPECT_TRUE(retryDiagnostic.contains(WORKER_ERROR)) << retryDiagnostic;
                EXPECT_FALSE(retryDiagnostic.contains("final.system")) << retryDiagnostic;
            }
            ASSERT_NO_FATAL_FAILURE(expect_system_save(*world, path));
            ASSERT_TRUE(thread.close());
        }
    });

const GameTestRegistration NORMAL_THREAD_CLOSE(
    "SystemWorld", "FirstWorkerTickCheckpointsAndNormalCloseSavesOnlyOnce", [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world));
        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "checkpoint.system");
        std::optional<std::expected<VersionedJson, StarException>> checkpoint;
        std::atomic<bool> sampled{false};
        unsigned updates = 0;
        SystemWorldServerThread thread{world->location(), world, path};
        thread.set_pause(std::make_shared<std::atomic<bool>>(true));
        thread.set_update_action(
            [&](SystemWorldServerThread&) -> std::expected<void, StarException> {
                if (++updates == 2) {
                    checkpoint = VersionedJson::read_file(path);
                    // Make the independent final write observable even after a successful checkpoint.
                    if (*checkpoint) {
                        auto removed = File::remove(path);
                        if (!removed)
                            return std::unexpected(std::move(removed.error()));
                    }
                    sampled.store(true, std::memory_order_release);
                }
                return {};
            });
        auto started = thread.start();
        ASSERT_TRUE(started && *started);
        while (!sampled.load(std::memory_order_acquire) && thread.is_running())
            std::this_thread::yield();
        auto closed = thread.close();
        ASSERT_TRUE(closed) << closed.error().what();
        EXPECT_TRUE(thread.is_joined());
        ASSERT_TRUE(checkpoint);
        ASSERT_TRUE(*checkpoint) << checkpoint->error().what();
        EXPECT_EQ((*checkpoint)->identifier, "System");
        ASSERT_NO_FATAL_FAILURE(expect_system_save(*world, path));

        // The owner may reuse the path once the final write has settled.
        String const sentinel("already closed");
        ASSERT_TRUE(File::write_file(sentinel, path));
        ASSERT_TRUE(thread.close());
        auto preserved = File::read_file(path);
        ASSERT_TRUE(preserved) << preserved.error().what();
        EXPECT_EQ(*preserved, ByteArray::from_string(sentinel.utf8()));
    });

const GameTestRegistration MULTIPLAYER_REPLICATION(
    "SystemWorld", "MultiplayerReplicationKeepsPacketOrderAndBytes", [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world));
        for (auto [hex, position] :
             std::array{std::pair{"00000000000000000000000000000011", Vec2F{20, 0}},
                        std::pair{"00000000000000000000000000000012", Vec2F{40, 0}}}) {
            auto id = Uuid::from_hex(hex);
            ASSERT_TRUE(id) << id.error().what();
            auto const& uuid = *id;
            auto config = world->system_object_config("playerstation", uuid);
            ASSERT_TRUE(config) << config.error().what();
            auto station = SystemObject::create(root, std::move(*config), uuid, position);
            ASSERT_TRUE(station) << station.error().what();
            (*station)->enter_orbit(CelestialCoordinate(world->location()), Vec2F{}, 0);
            ASSERT_EQ(world->add_object(*station), true);
        }
        List<ByteArray> objectStores;
        for (auto const& uuid : world->object_keys()) {
            auto store = world->get_object(uuid)->net_store();
            ASSERT_TRUE(store) << store.error().what();
            objectStores.push_back(std::move(*store));
        }

        constexpr std::size_t INITIAL_CLIENTS = 5, TOTAL_CLIENTS = INITIAL_CLIENTS + 1;
        auto connection = [](std::size_t index) {
            return static_cast<ConnectionId>(MIN_CLIENT_CONNECTION_ID + index);
        };
        std::array<std::shared_ptr<SystemWorldClient>, TOTAL_CLIENTS> clients;
        List<std::pair<Uuid, SystemLocation>> ships;
        List<ByteArray> shipStores;
        auto join = [&](std::size_t index) {
            std::array<char, UUID_SIZE> bytes{};
            bytes.back() = static_cast<char>(index + 1);
            auto uuid = Uuid::from_bytes(bytes);
            ASSERT_TRUE(uuid) << uuid.error().what();
            SystemLocation const location{Vec2F{100 + static_cast<float>(index), 20}};
            ASSERT_TRUE(world->add_client_ship(connection(index), *uuid, 1, location));
            auto replica = make_system_replica(root);
            ASSERT_TRUE(replica) << replica.error().what();
            clients[index] = std::move(*replica);
            ships.emplace_back(*uuid, location);
            auto store = world->client_ship(connection(index))->net_store();
            ASSERT_TRUE(store) << store.error().what();
            shipStores.push_back(std::move(*store));
        };
        for (std::size_t index = 0; index < INITIAL_CLIENTS; ++index)
            ASSERT_NO_FATAL_FAILURE(join(index));

        auto expectStart = [&](Packet const& packet, std::size_t index) {
            auto start = as_ref<SystemWorldStartPacket>(packet);
            ASSERT_TRUE(start);
            EXPECT_EQ(start->get().location, world->location());
            EXPECT_EQ(start->get().clientShip, ships[index]);
            EXPECT_EQ(start->get().objectStores, objectStores);
            EXPECT_TRUE(std::ranges::is_permutation(start->get().shipStores,
                                                    std::views::take(shipStores, index)));
        };
        auto expectCreate = [&](Packet const& packet, std::size_t index) {
            auto create = as_ref<SystemShipCreatePacket>(packet);
            ASSERT_TRUE(create);
            EXPECT_EQ(create->get().shipStore, shipStores[index]);
        };
        auto expectFullUpdate = [&](SystemWorldUpdatePacket const& update, std::size_t count) {
            ASSERT_EQ(update.objectUpdates.size(), objectStores.size());
            for (auto const& uuid : world->object_keys()) {
                auto state = update.objectUpdates.find_ref(uuid);
                ASSERT_TRUE(state);
                expect_state_kind(state->get(), true);
            }
            ASSERT_EQ(update.shipUpdates.size(), count);
            for (std::size_t index = 0; index < count; ++index) {
                auto state = update.shipUpdates.find_ref(ships[index].first);
                ASSERT_TRUE(state);
                expect_state_kind(state->get(), true);
            }
        };
        ASSERT_TRUE(world->update(0));
        std::optional<ByteArray> firstUpdateBytes;
        for (std::size_t index = 0; index < INITIAL_CLIENTS; ++index) {
            SCOPED_TRACE(index);
            auto packets = world->pull_outgoing_packets(connection(index));
            ASSERT_EQ(packets.size(), INITIAL_CLIENTS - index + 1);
            ASSERT_NO_FATAL_FAILURE(expectStart(*packets.front(), index));
            for (std::size_t other = index + 1; other < INITIAL_CLIENTS; ++other)
                ASSERT_NO_FATAL_FAILURE(expectCreate(*packets[other - index], other));
            auto update = as<SystemWorldUpdatePacket>(packets.back());
            ASSERT_TRUE(update);
            ASSERT_NO_FATAL_FAILURE(expectFullUpdate(*update, INITIAL_CLIENTS));
            auto wire = packet_bytes(*update);
            ASSERT_TRUE(wire) << wire.error().what();
            if (!firstUpdateBytes)
                firstUpdateBytes = std::move(*wire);
            else
                EXPECT_EQ(*wire, *firstUpdateBytes);
            ASSERT_NO_FATAL_FAILURE(apply_system_packets(*clients[index], packets));
            EXPECT_EQ(clients[index]->ship_location(), ships[index].second);
            for (auto const& uuid : world->object_keys()) {
                auto object = clients[index]->get_object(uuid);
                ASSERT_TRUE(object);
                auto serverObject = world->get_object(uuid);
                EXPECT_EQ(object->position(), serverObject->position());
                EXPECT_EQ(object->orbit(), serverObject->orbit());
            }
        }

        ASSERT_NO_FATAL_FAILURE(join(INITIAL_CLIENTS));
        // Existing clients need only the departing ship's delta and the newcomer's full
        // state; the newcomer needs full state for every entity on that same tick.
        ASSERT_TRUE(world->set_client_destination(connection(0), Vec2F{200, 100}));
        ASSERT_TRUE(world->update(0));
        std::optional<ByteArray> mixedUpdateBytes;
        for (std::size_t index = 0; index < TOTAL_CLIENTS; ++index) {
            SCOPED_TRACE(index);
            auto packets = world->pull_outgoing_packets(connection(index));
            ASSERT_EQ(packets.size(), 2u);
            auto update = as<SystemWorldUpdatePacket>(packets.back());
            ASSERT_TRUE(update);
            if (index == INITIAL_CLIENTS) {
                ASSERT_NO_FATAL_FAILURE(expectStart(*packets.front(), index));
                ASSERT_NO_FATAL_FAILURE(expectFullUpdate(*update, TOTAL_CLIENTS));
            } else {
                ASSERT_NO_FATAL_FAILURE(expectCreate(*packets.front(), INITIAL_CLIENTS));
                ASSERT_TRUE(update->objectUpdates.empty());
                ASSERT_EQ(update->shipUpdates.size(), 2u);
                auto changed = update->shipUpdates.find_ref(ships.front().first);
                auto joined = update->shipUpdates.find_ref(ships.back().first);
                ASSERT_TRUE(changed && joined);
                expect_state_kind(changed->get(), false);
                expect_state_kind(joined->get(), true);
                auto wire = packet_bytes(*update);
                ASSERT_TRUE(wire) << wire.error().what();
                if (!mixedUpdateBytes)
                    mixedUpdateBytes = std::move(*wire);
                else
                    EXPECT_EQ(*wire, *mixedUpdateBytes);
            }
            ASSERT_NO_FATAL_FAILURE(apply_system_packets(*clients[index], packets));
            if (index == 0) {
                EXPECT_TRUE(clients[index]->flying());
            } else {
                auto moving = clients[index]->get_ship(ships.front().first);
                ASSERT_TRUE(moving);
                EXPECT_TRUE(moving->flying());
            }
        }

        ASSERT_TRUE(world->update(0));
        for (std::size_t index = 0; index < TOTAL_CLIENTS; ++index) {
            SCOPED_TRACE(index);
            auto packets = world->pull_outgoing_packets(connection(index));
            ASSERT_EQ(packets.size(), 1u);
            auto stable = as<SystemWorldUpdatePacket>(packets.front());
            ASSERT_TRUE(stable);
            EXPECT_TRUE(stable->shipUpdates.empty());
            EXPECT_TRUE(stable->objectUpdates.empty());
            ASSERT_NO_FATAL_FAILURE(apply_system_packets(*clients[index], packets));
        }
    });

const GameTestRegistration REJOINED_UUID(
    "SystemWorld", "RejoinedUuidRecreatesPeerWithoutDeferredDestroy", [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world));
        auto replica = make_system_replica(root);
        ASSERT_TRUE(replica) << replica.error().what();
        constexpr ConnectionId PEER = MIN_CLIENT_CONNECTION_ID, ORIGINAL = PEER + 1,
                               REJOINED = PEER + 2;
        Uuid const peer{root.random()}, ship{root.random()};
        SystemLocation const oldPosition{Vec2F{11, 12}}, newPosition{Vec2F{21, 22}};
        ASSERT_TRUE(world->add_client_ship(PEER, peer, 1, Vec2F{1, 2}));
        ASSERT_TRUE(world->add_client_ship(ORIGINAL, ship, 1, oldPosition));
        ASSERT_TRUE(world->update(0));
        ASSERT_NO_FATAL_FAILURE(
            apply_system_packets(**replica, world->pull_outgoing_packets(PEER)));
        auto original = (*replica)->get_ship(ship);
        ASSERT_TRUE(original);
        ASSERT_EQ(original->system_location(), oldPosition);

        ASSERT_TRUE(world->remove_client_ship(ORIGINAL));
        ASSERT_TRUE(world->add_client_ship(REJOINED, ship, 1, newPosition));
        ASSERT_TRUE(world->update(0));
        auto packets = world->pull_outgoing_packets(PEER);
        ASSERT_EQ(packets.size(), 2u) << "A stale destroy must not follow the replacement state";
        auto create = as<SystemShipCreatePacket>(packets[0]);
        auto update = as<SystemWorldUpdatePacket>(packets[1]);
        ASSERT_TRUE(create && update);
        ASSERT_EQ(update->shipUpdates.size(), 1u);
        auto state = update->shipUpdates.find_ref(ship);
        ASSERT_TRUE(state);
        expect_state_kind(state->get(), true);
        auto serverShip = world->client_ship(REJOINED);
        ASSERT_TRUE(serverShip);
        auto store = serverShip->net_store();
        ASSERT_TRUE(store) << store.error().what();
        EXPECT_EQ(create->shipStore, *store);
        ASSERT_NO_FATAL_FAILURE(apply_system_packets(**replica, packets));
        auto replacement = (*replica)->get_ship(ship);
        ASSERT_TRUE(replacement);
        EXPECT_NE(replacement, original);
        EXPECT_EQ(replacement->system_location(), newPosition);
        EXPECT_EQ(world->client_ship_location(REJOINED), newPosition);

        ASSERT_TRUE(world->remove_client_ship(REJOINED));
        ASSERT_TRUE(world->update(0));
        packets = world->pull_outgoing_packets(PEER);
        ASSERT_EQ(packets.size(), 2u);
        ASSERT_TRUE(as<SystemWorldUpdatePacket>(packets[0]));
        auto destroy = as<SystemShipDestroyPacket>(packets[1]);
        ASSERT_TRUE(destroy);
        EXPECT_EQ(destroy->shipUuid, ship);
        ASSERT_NO_FATAL_FAILURE(apply_system_packets(**replica, packets));
        EXPECT_FALSE((*replica)->get_ship(ship));
        ASSERT_TRUE(world->update(0));
        packets = world->pull_outgoing_packets(PEER);
        ASSERT_EQ(packets.size(), 1u);
        ASSERT_TRUE(as<SystemWorldUpdatePacket>(packets[0]));
    });

const GameTestRegistration EXPLICIT_SPAWN_RANGE(
    "SystemWorld", "ExplicitObjectSpawnHonorsInclusiveRangeAndStrictClearances",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world, {.innerPlanet = false}));
        CelestialCoordinate const planet{world->location(), 3};
        auto distance = world->planet_orbit_distance(planet);
        auto size = world->cluster_size(planet);
        ASSERT_TRUE(distance && size);
        auto const& config = world->system_config();
        float const padding = config.clientObjectSpawnPadding;
        float const minRange = config.starSize / 2 + padding;
        float const clearance = *size / 2 + padding;
        float const innerEdge = *distance - clearance, outerEdge = *distance + clearance;
        float const maxRange = outerEdge + padding;
        constexpr float STEP = 0.25f;
        float const stationRadius = std::midpoint(minRange, innerEdge);
        ASSERT_GT(stationRadius - padding - STEP, minRange);
        ASSERT_LT(stationRadius + padding + STEP, innerEdge);

        Uuid const stationId{root.random()};
        auto stationConfig = world->system_object_config("playerstation", stationId);
        ASSERT_TRUE(stationConfig) << stationConfig.error().what();
        stationConfig->permanent = true;
        auto station =
            SystemObject::create(root, std::move(*stationConfig), stationId, {stationRadius, 0});
        ASSERT_TRUE(station) << station.error().what();
        ASSERT_EQ(world->add_object(*station), true);
        for (auto [radius, accepted] :
             std::array{std::pair{minRange - STEP, false}, std::pair{minRange, true},
                        std::pair{stationRadius - padding, true},
                        std::pair{stationRadius - padding + STEP, false},
                        std::pair{stationRadius + padding - STEP, false},
                        std::pair{stationRadius + padding, true}, std::pair{innerEdge, true},
                        std::pair{innerEdge + STEP, false}, std::pair{outerEdge - STEP, false},
                        std::pair{outerEdge, true}, std::pair{maxRange, true},
                        std::pair{maxRange + STEP, false}}) {
            SCOPED_TRACE(radius);
            Uuid const uuid{root.random()};
            Vec2F const position{radius, 0};
            auto packet = std::make_shared<SystemObjectSpawnPacket>("researchship", uuid, position,
                                                                    JsonObject{});
            ASSERT_TRUE(world->handle_incoming_packet(MIN_CLIENT_CONNECTION_ID, packet));
            auto spawned = world->get_object(uuid);
            ASSERT_EQ(bool(spawned), accepted);
            if (spawned)
                EXPECT_EQ(spawned->position(), position);
        }
    });

const GameTestRegistration ASTEROID_SPACE_PRESENTATION(
    "SystemWorld", "FreeSpaceAsteroidEdgePublishesMatchingWarpAndSky", [](GameTest& fixture) {
        auto& root = fixture.root();
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(load_system_fixture(root, world, {.outerAsteroids = true}));
        CelestialCoordinate const rockBelt{world->location(), 3}, planet{world->location(), 1};
        auto beltPosition = world->planet_position(rockBelt);
        auto planetPosition = world->planet_position(planet);
        ASSERT_TRUE(beltPosition && planetPosition);
        float const outerEdge =
            beltPosition->magnitude() + world->system_config().asteroidBeamDistance;
        auto emptySky = world->system_config().emptySkyParameters.to_json();
        ASSERT_TRUE(emptySky) << emptySky.error().what();
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto size = (*assets)->json("/asteroids_worlds.config:worldSize");
        ASSERT_TRUE(size) << size.error().what();
        auto width = size->get<std::int64_t>(0);
        ASSERT_TRUE(width) << width.error().what();

        SystemWorldServerThread thread{world->location(), world, {}};
        thread.set_pause(std::make_shared<std::atomic<bool>>(true));
        constexpr ConnectionId NON_ASTEROID = MIN_CLIENT_CONNECTION_ID, EDGE = NON_ASTEROID + 1,
                               OUTSIDE = EDGE + 1;
        SystemLocation const edge{Vec2F{0, -outerEdge}};
        ASSERT_TRUE(thread.add_client(NON_ASTEROID, Uuid{root.random()}, 1, *planetPosition));
        ASSERT_TRUE(thread.add_client(EDGE, Uuid{root.random()}, 1, edge));
        ASSERT_TRUE(
            thread.add_client(OUTSIDE, Uuid{root.random()}, 1, Vec2F{0, -outerEdge - 0.25f}));
        ASSERT_TRUE(thread.update());

        for (auto client : {NON_ASTEROID, OUTSIDE}) {
            EXPECT_FALSE(thread.client_warp_action(client));
            auto sky = thread.client_sky_parameters(client);
            ASSERT_TRUE(sky) << sky.error().what();
            EXPECT_EQ(sky->to_json(), *emptySky);
        }
        EXPECT_EQ(thread.client_ship_location(EDGE), edge);
        auto warp = thread.client_warp_action(EDGE);
        ASSERT_TRUE(warp);
        EXPECT_EQ(warp->second, WarpMode::DeployOnly);
        ASSERT_TRUE(std::holds_alternative<WarpToWorld>(warp->first));
        auto const& worldWarp = std::get<WarpToWorld>(warp->first);
        EXPECT_EQ(worldWarp.world, WorldId{CelestialWorldId{rockBelt}});
        ASSERT_TRUE(std::holds_alternative<SpawnTargetX>(worldWarp.target));
        EXPECT_FLOAT_EQ(std::get<SpawnTargetX>(worldWarp.target).value, -float(*width) / 4.0f);
        auto sky = thread.client_sky_parameters(EDGE);
        ASSERT_TRUE(sky) << sky.error().what();
        EXPECT_EQ(sky->seed, static_random_u64(std::uint64_t{3}, "SkySeed"));
        EXPECT_EQ(sky->sunType, "whitestar");
        EXPECT_FALSE(sky->horizonImages.empty());
    });

const GameTestRegistration TIMED_SPAWN_CATCH_UP(
    "SystemWorld", "TimedSpawnCatchUpCapsHistoryAndPublishesCreatesBeforeState",
    [](GameTest& fixture) {
        constexpr double FIRST_INTERVAL = 10;
        auto& root = fixture.root();
        auto clock = std::make_shared<Clock>(false);
        std::shared_ptr<SystemWorldServer> world;
        ASSERT_NO_FATAL_FAILURE(
            load_system_fixture(root, world, {.clock = clock, .spawnInterval = FIRST_INTERVAL}));
        auto const& config = world->system_config();
        ASSERT_GT(config.objectSpawnCycle, FIRST_INTERVAL + config.objectSpawnInterval[1]);
        ASSERT_GT(config.objectSpawnInterval[0], 0);
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        ASSERT_TRUE(world->add_client_ship(CLIENT, Uuid{root.random()}, 1, Vec2F{0, 0}));
        auto replica = make_system_replica(root);
        ASSERT_TRUE(replica) << replica.error().what();
        ASSERT_NO_FATAL_FAILURE(
            apply_system_packets(**replica, world->pull_outgoing_packets(CLIENT)));

        clock->set_time(FIRST_INTERVAL);
        ASSERT_TRUE(world->update(0));
        auto waiting = world->pull_outgoing_packets(CLIENT);
        ASSERT_EQ(waiting.size(), 1u);
        ASSERT_TRUE(as<SystemWorldUpdatePacket>(waiting.front()));
        EXPECT_TRUE(world->objects().empty());
        ASSERT_NO_FATAL_FAILURE(apply_system_packets(**replica, waiting));

        clock->set_time(2 * config.objectSpawnCycle);
        ASSERT_TRUE(world->update(0));
        auto packets = world->pull_outgoing_packets(CLIENT);
        ASSERT_GE(packets.size(), 3u);
        auto update = as<SystemWorldUpdatePacket>(packets.back());
        ASSERT_TRUE(update);
        ASSERT_EQ(update->objectUpdates.size(), packets.size() - 1);
        double lastSpawn = clock->time() - config.objectSpawnCycle;
        std::set<CelestialCoordinate> occupiedOrbits;
        std::shared_ptr<SystemObject> newest;
        for (std::size_t index = 0; index + 1 < packets.size(); ++index) {
            SCOPED_TRACE(index);
            auto create = as<SystemObjectCreatePacket>(packets[index]);
            ASSERT_TRUE(create);
            DataStreamReader store(create->objectStore.span());
            auto uuid = store.read<Uuid>();
            ASSERT_TRUE(uuid) << uuid.error().what();
            auto state = update->objectUpdates.find_ref(*uuid);
            ASSERT_TRUE(state);
            expect_state_kind(state->get(), true);
            newest = world->get_object(*uuid);
            ASSERT_TRUE(newest);
            auto type = SystemWorld::system_object_type_config(root, newest->name());
            ASSERT_TRUE(type) << type.error().what();
            auto moving = type->get<bool>("moving");
            ASSERT_TRUE(moving) << moving.error().what();
            auto target = newest->orbit_target();
            bool const hasLaterSpawn = index + 2 < packets.size();
            ASSERT_EQ(bool(target), hasLaterSpawn && *moving && occupiedOrbits.size() < 2);
            if (target) {
                EXPECT_TRUE(*target == CelestialCoordinate(world->location(), 1) ||
                            *target == CelestialCoordinate(world->location(), 3));
                EXPECT_TRUE(occupiedOrbits.insert(*target).second);
            }
            auto disk = newest->disk_store();
            ASSERT_TRUE(disk) << disk.error().what();
            auto spawn = disk->get<double>("spawnTime");
            ASSERT_TRUE(spawn) << spawn.error().what();
            if (index == 0) {
                EXPECT_DOUBLE_EQ(*spawn, lastSpawn + FIRST_INTERVAL);
            } else {
                EXPECT_GE(*spawn - lastSpawn, config.objectSpawnInterval[0]);
                EXPECT_LE(*spawn - lastSpawn, config.objectSpawnInterval[1]);
            }
            EXPECT_LT(*spawn, clock->time());
            lastSpawn = *spawn;
        }
        ASSERT_TRUE(newest);
        EXPECT_FALSE(newest->orbit_target());
        ASSERT_NO_FATAL_FAILURE(apply_system_packets(**replica, packets));
        EXPECT_EQ((*replica)->object_keys().size(), packets.size() - 1);
        auto saved = world->disk_store();
        ASSERT_TRUE(saved) << saved.error().what();
        auto savedLast = saved->get<double>("lastSpawn");
        auto nextInterval = saved->get<double>("objectSpawnTime");
        ASSERT_TRUE(savedLast && nextInterval);
        EXPECT_DOUBLE_EQ(*savedLast, lastSpawn);
        EXPECT_LE(clock->time() - *savedLast, *nextInterval);
        EXPECT_GE(*nextInterval, config.objectSpawnInterval[0]);
        EXPECT_LE(*nextInterval, config.objectSpawnInterval[1]);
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
