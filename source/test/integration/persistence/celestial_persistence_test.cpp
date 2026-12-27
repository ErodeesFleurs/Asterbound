#include "gtest/gtest.h"
#if defined(STAR_SYSTEM_LINUX) && GTEST_HAS_DEATH_TEST
#include <signal.h>
#include <sys/resource.h>
#endif

import std;
import star.algorithm;
import star.casting;
import star.btree_database;
import star.byte_array;
import star.celestial_coordinate;
import star.celestial_database;
import star.celestial_parameters;
import star.celestial_types;
import star.either;
import star.data_stream_devices;
import star.data_stream_extra;
import star.file;
import star.format;
import star.game_test;
import star.io_device;
import star.json;
import star.list;
import star.map;
import star.logging;
import star.rect;
import star.string;
import star.root;
import star.test_universe;
import star.universe_client;
import star.universe_server;
import star.vector;
import star.versioning_database;

using namespace Star;

namespace {
const GameTestRegistration CHUNK_KEYS(
    "CelestialDatabase", "DiskLocationsReplaceButOrbitCollisionsFail", [](GameTest&) {
        Json const location = JsonArray{1, 2, 3};
        Json const parameters = JsonObject{{"coordinate", Json()},
                                           {"seed", 37},
                                           {"name", "station"},
                                           {"parameters", Json()},
                                           {"visitableParameters", Json()}};
        Json const moon = JsonArray{2, parameters};
        auto planet = [&](JsonArray satellites) {
            return Json(JsonArray{1, JsonObject{{"parameters", parameters},
                                                {"satellites", std::move(satellites)}}});
        };
        auto chunk = [&](JsonArray systems) {
            return Json(JsonObject{{"chunkIndex", JsonArray{-1, 2}},
                                   {"constellations", JsonArray{}},
                                   {"systemParameters", JsonArray{}},
                                   {"systemObjects", std::move(systems)}});
        };
        Json const empty = JsonArray{location, JsonArray{}};
        Json const occupied = JsonArray{location, JsonArray{planet({moon})}};
        auto loaded = CelestialChunk::create(chunk({empty, occupied}));
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_TRUE(loaded->persistent);
        auto stored = loaded->to_json();
        ASSERT_TRUE(stored) << stored.error().what();
        EXPECT_EQ(*stored, chunk({occupied}));
        EXPECT_FALSE(CelestialChunk::create(
            chunk({JsonArray{location, JsonArray{planet({}), planet({moon})}}})));
        EXPECT_FALSE(CelestialChunk::create(
            chunk({JsonArray{location, JsonArray{planet({moon, moon})}}})));
        EXPECT_FALSE(CelestialChunk::create(
            chunk({JsonArray{location, JsonArray{planet({JsonArray{2.5, parameters}})}}})));
    });

const GameTestRegistration
    PERSISTENCE("CelestialDatabase", "PublishesPersistenceOnlyWithBackingStorage",
                [](GameTest& fixture) {
                    auto& root = fixture.root();
                    Vec2I const chunk{0, 0};
                    CelestialCoordinate const coordinate(Vec3I(1, 1, 1));
                    TestDirectory directory(root.random());
                    ASSERT_TRUE(directory);
                    auto path = File::relative_to(*directory, "universe.chunks");
                    auto check = [&](CelestialMasterDatabase& database, bool persisted) {
                        auto response = database.respond_to_request(make_left(chunk));
                        ASSERT_TRUE(response) << response.error().what();
                        ASSERT_TRUE(response->is_left());
                        EXPECT_EQ(response->left_ref().persistent, persisted);
                    };
                    {
                        auto memory = CelestialMasterDatabase::create(root);
                        ASSERT_TRUE(memory) << memory.error().what();
                        ASSERT_TRUE((*memory)->mark_persistent(coordinate));
                        check(**memory, false);
                    }
                    {
                        auto disk = CelestialMasterDatabase::create(root, path);
                        ASSERT_TRUE(disk) << disk.error().what();
                        auto close = make_scope_exit([&] { EXPECT_TRUE((*disk)->close()); });
                        for (int pass = 0; pass != 2; ++pass) {
                            auto marked = (*disk)->mark_persistent(coordinate);
                            ASSERT_TRUE(marked) << marked.error().what();
                            check(**disk, true);
                        }
                    }
                    auto reopened = CelestialMasterDatabase::create(root, path);
                    ASSERT_TRUE(reopened) << reopened.error().what();
                    auto close = make_scope_exit([&] { EXPECT_TRUE((*reopened)->close()); });
                    check(**reopened, true);
                });

const GameTestRegistration CHUNK_SUB_MIGRATION(
    "CelestialDatabase", "AppliesChunkSubMigrationOnlyOnceAcrossReopens", [](GameTest& fixture) {
        auto& baseRoot = fixture.root();
        TestDirectory directory(baseRoot.random());
        ASSERT_TRUE(directory);
        auto path = File::relative_to(*directory, "universe.chunks");
        Vec2I const index{0, 0};
        std::size_t originalCount{};
        {
            auto database = CelestialMasterDatabase::create(baseRoot, path);
            ASSERT_TRUE(database) << database.error().what();
            auto marked = (*database)->mark_persistent(CelestialCoordinate(Vec3I(1, 1, 1)));
            ASSERT_TRUE(marked) << marked.error().what();
            auto response = (*database)->respond_to_request(make_left(index));
            ASSERT_TRUE(response) << response.error().what();
            ASSERT_TRUE(response->is_left());
            ASSERT_TRUE(response->left_ref().persistent);
            originalCount = response->left_ref().constellations.size();
            auto closed = (*database)->close();
            ASSERT_TRUE(closed) << closed.error().what();
        }

        auto baseVersions = baseRoot.content().get<VersioningDatabase>();
        ASSERT_TRUE(baseVersions) << baseVersions.error().what();
        auto baseChunk =
            (*baseVersions)->make_current_versioned_json("CelestialChunk", JsonObject{});
        ASSERT_TRUE(baseChunk) << baseChunk.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        auto versioning = File::relative_to(overlay, "versioning");
        ASSERT_TRUE(File::create_directories(versioning));
        ASSERT_TRUE(File::write_file(
            String(R"([{"op":"add","path":"/CelestialChunk","value":{"chunkrestartproof":1}}])"),
            File::relative_to(versioning, "subVersioning.config.patch")));
        auto script =
            String(std::format("CelestialChunk_{}_chunkrestartproof_0_1.lua", baseChunk->version));
        // Reapplying this submigration would grow the persisted collection again.
        ASSERT_TRUE(File::write_file(String(R"(
            function update(chunk)
                table.insert(chunk.constellations, {{{123, 456}, {124, 457}}})
                return chunk
            end
        )"),
                                     File::relative_to(versioning, script)));

        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        for (int reopen = 1; reopen <= 2; ++reopen) {
            SCOPED_TRACE(reopen);
            auto database = CelestialMasterDatabase::create(**root, path);
            ASSERT_TRUE(database) << database.error().what();
            auto response = (*database)->respond_to_request(make_left(index));
            ASSERT_TRUE(response) << response.error().what();
            ASSERT_TRUE(response->is_left());
            auto const& chunk = response->left_ref();
            EXPECT_TRUE(chunk.persistent);
            EXPECT_EQ(chunk.chunkIndex, index);
            ASSERT_EQ(chunk.constellations.size(), originalCount + 1);
            auto const& added = chunk.constellations.back();
            ASSERT_EQ(added.size(), 1u);
            EXPECT_EQ(added.front().first, Vec2I(123, 456));
            EXPECT_EQ(added.front().second, Vec2I(124, 457));
            auto closed = (*database)->close();
            ASSERT_TRUE(closed) << closed.error().what();
        }
    });

const GameTestRegistration REPLACE_INCOMPATIBLE(
    "CelestialDatabase", "ReplacesIncompatibleStorageOnlyOnce", [](GameTest& fixture) {
        auto& root = fixture.root();
        for (auto const& identifier : std::array{String("Celestial1"), String("Celestial2")}) {
            SCOPED_TRACE(identifier.utf8());
            TestDirectory directory(root.random());
            ASSERT_TRUE(directory);
            auto path = File::relative_to(*directory, "universe.chunks");
            ByteArray const key(4, 'k'), value(8, 'v');
            {
                BTreeDatabase old(root.logger(), identifier, 4);
                auto file = File::open(path, IOMode::ReadWrite);
                ASSERT_TRUE(file);
                ASSERT_TRUE(old.set_io_device(std::move(*file)));
                ASSERT_TRUE(old.open());
                ASSERT_TRUE(old.insert(key, value));
                ASSERT_TRUE(old.close(true));
            }
            {
                auto database = CelestialMasterDatabase::create(root, path);
                ASSERT_TRUE(database) << database.error().what();
                auto close = make_scope_exit([&] { EXPECT_TRUE((*database)->close()); });
                ASSERT_TRUE((*database)->mark_persistent(CelestialCoordinate(Vec3I(1, 1, 1))));
            }
            auto entries = File::directory_entries(*directory);
            ASSERT_TRUE(entries);
            ASSERT_EQ(entries->size(), 2u);
            auto const& backupName =
                (*entries)[(*entries)[0].first == "universe.chunks" ? 1 : 0].first;
            ASSERT_TRUE(backupName.utf8().ends_with(".fail"));
            {
                BTreeDatabase backup(root.logger());
                auto file = File::open(File::relative_to(*directory, backupName), IOMode::Read);
                ASSERT_TRUE(file);
                ASSERT_TRUE(backup.set_io_device(std::move(*file)));
                ASSERT_TRUE(backup.open());
                EXPECT_EQ(backup.content_identifier(), identifier);
                EXPECT_EQ(backup.key_size(), 4u);
                auto saved = backup.find(key);
                ASSERT_TRUE(saved && *saved);
                EXPECT_EQ(**saved, value);
                ASSERT_TRUE(backup.close(true));
            }
            {
                BTreeDatabase replacement(root.logger());
                auto file = File::open(path, IOMode::Read);
                ASSERT_TRUE(file);
                ASSERT_TRUE(replacement.set_io_device(std::move(*file)));
                ASSERT_TRUE(replacement.open());
                EXPECT_EQ(replacement.content_identifier(), "Celestial2");
                EXPECT_EQ(replacement.key_size(), 32u);
                ASSERT_TRUE(replacement.close(true));
            }
            auto reopened = CelestialMasterDatabase::create(root, path);
            ASSERT_TRUE(reopened) << reopened.error().what();
            auto close = make_scope_exit([&] { EXPECT_TRUE((*reopened)->close()); });
            auto response = (*reopened)->respond_to_request(make_left(Vec2I(0, 0)));
            ASSERT_TRUE(response && response->is_left());
            EXPECT_TRUE(response->left_ref().persistent);
            auto finalEntries = File::directory_entries(*directory);
            ASSERT_TRUE(finalEntries);
            EXPECT_EQ(finalEntries->size(), 2u);
            auto backupExists = File::exists(File::relative_to(*directory, backupName));
            ASSERT_TRUE(backupExists);
            EXPECT_TRUE(*backupExists);
        }
    });

const GameTestRegistration MIXED_QUEUE(
    "CelestialDatabase", "ServerDeliversMapDataAfterOneChunkFails", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        // A client retry must not mask a lost successful response from the first batch.
        ASSERT_TRUE(
            File::write_file(String(R"([{"op":"replace","path":"/requestTimeout","value":300}])"),
                             File::relative_to(overlay, "celestial.config.patch")));
        auto settings = private_root_settings(fixture.root_settings(), *directory, overlay);
        settings.defaultConfiguration =
            settings.defaultConfiguration.set("clearUniverseFiles", false).value();
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();

        // Only this record in the test-owned save is unreadable. All requests,
        // including the failing one, are ordinary native client map scans.
        Vec2I const badIndex(7, -11);
        auto chunks = File::relative_to(*directory, "damaged.chunks");
        {
            BTreeSha256Database saved((*root)->logger());
            ASSERT_TRUE(saved.set_content_identifier("Celestial2"));
            auto file = File::open(chunks, IOMode::ReadWrite);
            ASSERT_TRUE(file) << file.error().what();
            ASSERT_TRUE(saved.set_io_device(std::move(*file)));
            ASSERT_TRUE(saved.open());
            auto key = DataStreamBuffer::serialize(badIndex);
            ASSERT_TRUE(key) << key.error().what();
            ASSERT_TRUE(saved.insert(*key, ByteArray(2, 'x')));
            ASSERT_TRUE(saved.close(true));
        }
        auto universe = TestUniverse::create(**root, {100, 100}, false, chunks);
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        struct Diagnostics : LogSink {
            std::atomic<unsigned> dropped = 0;
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (message.starts_with("UniverseServer: Dropping celestial request for client ")) {
                    EXPECT_EQ(level, LogLevel::Warn);
                    ++dropped;
                } else if (level == LogLevel::Error) {
                    ADD_FAILURE() << message;
                }
                return {};
            }
        };
        auto diagnostics = std::make_shared<Diagnostics>();
        diagnostics->set_level(LogLevel::Warn);
        (*root)->logger().add_sink(diagnostics);

        auto master = as<CelestialMasterDatabase>((*universe)->server()->celestial_database());
        ASSERT_TRUE(master);
        auto slave = (*universe)->client()->celestial_database();
        int size = master->base_information().chunkSize;
        ASSERT_GT(size, 0);
        ASSERT_LE(size, std::numeric_limits<int>::max() / 11);
        Vec2I origin = badIndex * size;
        RectI batch = RectI::with_size(origin, {3 * size, size});
        RectI good = RectI::with_size(origin + Vec2I(size, 0), {2 * size, size});
        ASSERT_FALSE(slave->scan_region_fully_loaded(batch).value());
        ASSERT_FALSE(slave->scan_region_fully_loaded(good).value());
        auto waitFor = [&](auto&& ready) -> testing::AssertionResult {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
            do {
                auto updated = (*universe)->update();
                if (!updated)
                    return testing::AssertionFailure() << updated.error().what();
                if (ready())
                    return testing::AssertionSuccess();
            } while (!testing::Test::HasFailure() && std::chrono::steady_clock::now() < deadline);
            return testing::AssertionFailure()
                   << "Celestial queue did not deliver the expected result";
        };
        ASSERT_TRUE(waitFor([&] {
            return diagnostics->dropped.load() && slave->scan_region_fully_loaded(good).value();
        }));
        auto systems = slave->scan_systems(good).value();
        ASSERT_FALSE(systems.empty());
        EXPECT_TRUE(std::ranges::is_permutation(systems, master->scan_systems(good).value()));

        // The first packet contained summaries only. A later, separate request
        // must still bring real orbital data back through the same player's queue.
        auto const& system = systems.front();
        ASSERT_FALSE(slave->has_children(system).value().has_value());
        ASSERT_TRUE(waitFor([&] { return slave->has_children(system).value().has_value(); }));
        EXPECT_EQ(slave->child_orbits(system).value(), master->child_orbits(system).value());
        EXPECT_EQ(diagnostics->dropped.load(), 1u);
    });

#if defined(STAR_SYSTEM_LINUX) && GTEST_HAS_DEATH_TEST
const GameTestRegistration
    RETRY("CelestialDatabase", "RetriesPersistenceAfterFileGrowthFails", [](GameTest& fixture) {
        auto oldStyle = GTEST_FLAG_GET(death_test_style);
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        auto restoreStyle =
            make_scope_exit([&] { GTEST_FLAG_SET(death_test_style, std::move(oldStyle)); });
        // Re-exec: neither SIGXFSZ nor the soft file size limit affects the test runner.
        auto exercise = [&] {
            auto& root = fixture.root();
            TestDirectory directory(root.random());
            ASSERT_TRUE(directory);
            auto disk = CelestialMasterDatabase::create(root, File::relative_to(*directory,
                                                                                "retry.chunks"));
            ASSERT_TRUE(disk) << disk.error().what();
            auto close = make_scope_exit([&] { EXPECT_TRUE((*disk)->close()); });
            Vec2I const chunk{0, 0};
            CelestialCoordinate const coord(Vec3I(1, 1, 1));
            auto before = (*disk)->respond_to_request(make_left(chunk));
            ASSERT_TRUE(before);
            if (before->left_ref().persistent)
                GTEST_SKIP() << "Asset configuration persists all generated chunks";
            std::optional<CelestialCoordinate> planet;
            for (auto const& [location, star] : before->left_ref().systemParameters) {
                auto children = (*disk)->children(CelestialCoordinate(location));
                ASSERT_TRUE(children);
                if (!children->empty()) {
                    planet = children->front();
                    break;
                }
            }
            ASSERT_TRUE(planet);
            auto oldName = (*disk)->name(*planet);
            ASSERT_TRUE(oldName && *oldName);
            auto replacement =
                CelestialParameters::create(root, *planet, 1, "Updated", JsonObject{});
            ASSERT_TRUE(replacement);
            struct rlimit original{};
            ASSERT_EQ(::getrlimit(RLIMIT_FSIZE, &original), 0);
            auto limited = original;
            limited.rlim_cur = 1;
            ASSERT_NE(::signal(SIGXFSZ, SIG_IGN), SIG_ERR);
            ASSERT_EQ(::setrlimit(RLIMIT_FSIZE, &limited), 0);
            auto failed = (*disk)->mark_persistent(coord);
            auto failedUpdate = (*disk)->update_parameters(*planet, *replacement);
            ASSERT_EQ(::setrlimit(RLIMIT_FSIZE, &original), 0);
            ASSERT_FALSE(failed);
            EXPECT_FALSE(failedUpdate);
            auto retainedName = (*disk)->name(*planet);
            ASSERT_TRUE(retainedName);
            EXPECT_EQ(*retainedName, *oldName);
            auto unchanged = (*disk)->respond_to_request(make_left(chunk));
            ASSERT_TRUE(unchanged);
            EXPECT_FALSE(unchanged->left_ref().persistent);
            auto saved = (*disk)->mark_persistent(coord);
            ASSERT_TRUE(saved) << saved.error().what();
            auto committed = (*disk)->respond_to_request(make_left(chunk));
            ASSERT_TRUE(committed);
            EXPECT_TRUE(committed->left_ref().persistent);
            ASSERT_TRUE((*disk)->update_parameters(*planet, *replacement));
            auto updatedName = (*disk)->name(*planet);
            ASSERT_TRUE(updatedName);
            EXPECT_EQ(*updatedName, std::optional<String>("Updated"));
        };
        EXPECT_EXIT((exercise(), std::_Exit(testing::Test::HasFailure() ? 1 : 0)),
                    testing::ExitedWithCode(0), "");
    });
#endif
}  // namespace
