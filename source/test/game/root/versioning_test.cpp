import std;
import star.json;
import star.ordered_map;
import star.io_device;
import star.list;
import star.format;
import star.root_base;
import star.root;
import star.content_runtime;
import star.algorithm;
import star.file;
import star.game_test;
import star.random;
import star.string;
import star.map;
import star.versioning_database;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

std::expected<std::unique_ptr<Root>, StarException>
make_versioning_test_root(GameTest& fixture, String const& directory,
                          std::initializer_list<std::pair<String, String>> definitions) {
    auto settings = isolation_settings(fixture.root_settings(), directory, "versioning");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto overlay = File::relative_to(directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    if (auto made = File::create_directory(File::relative_to(overlay, "versioning")); !made)
        return std::unexpected(std::move(made.error()));
    if (auto written = write_test_assets(overlay, {{"preload.config", "[]"}}); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = write_test_assets(overlay, definitions); !written)
        return std::unexpected(std::move(written.error()));
    return Root::create(std::move(*settings));
}

const GameTestRegistration VERSIONING_VERSION_BOUNDS(
    "VersioningDatabase", "ValidatesConfigurationAndFilenameVersions", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root =
            make_versioning_test_root(fixture, *directory,
                                      {{"versioning.config", R"({"Edge":4294967295,"Zero":0})"},
                                       {"versioning/subVersioning.config",
                                        R"({"Edge":{"steps":4294967295,"none":0}})"},
                                       {"versioning/Edge_0_4294967295.lua",
                                        "function update(s) return s .. 'main' end"},
                                       {"versioning/Edge_4294967295_steps_0_4294967295.lua",
                                        "function update(s) return s .. 'sub' end"}});
        ASSERT_TRUE(root) << root.error().what();
        {
            auto database = (*root)->content().get<VersioningDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            auto zero = (*database)->make_current_versioned_json("Zero", Json(""));
            ASSERT_TRUE(zero) << zero.error().what();
            EXPECT_EQ(zero->version, 0u);
            auto edge = (*database)->update_versioned_json({"Edge", 0, "", {}});
            ASSERT_TRUE(edge) << edge.error().what();
            const auto maxVersion = std::numeric_limits<VersionNumber>::max();
            EXPECT_EQ(edge->version, maxVersion);
            EXPECT_EQ(edge->subVersions.value("steps"), maxVersion);
            EXPECT_EQ(edge->content, Json("mainsub"));
            auto current = (*database)->make_current_versioned_json("Edge", Json(""));
            ASSERT_TRUE(current) << current.error().what();
            EXPECT_EQ(current->subVersions.size(), 2u);
            EXPECT_EQ(current->subVersions.value("none"), 0u);
        }

        auto expectOverflow = [&](String const& relativePath, String const& source) {
            SCOPED_TRACE(relativePath.utf8());
            auto path = File::relative_to(*directory, "assets/" + relativePath);
            ASSERT_TRUE(File::write_file(source, path));
            auto rejected = (*root)->reload();
            ASSERT_FALSE(rejected);
            ASSERT_TRUE((*root)->content().get<VersioningDatabase>());
            auto message = std::string_view(rejected.error().what());
            EXPECT_TRUE(message.contains(relativePath.utf8())) << message;
            EXPECT_TRUE(message.contains("4294967296")) << message;
        };
        for (auto const& filename :
             StringList{"versioning/Edge_4294967296_1.lua", "versioning/Edge_0_4294967296.lua",
                        "versioning/Edge_4294967296_steps_0_1.lua",
                        "versioning/Edge_0_steps_4294967296_1.lua",
                        "versioning/Edge_0_steps_0_4294967296.lua"}) {
            expectOverflow(filename, "function update(s) return s end");
            ASSERT_TRUE(File::remove(File::relative_to(*directory, "assets/" + filename)));
        }
        expectOverflow("versioning/subVersioning.config", R"({"Edge":{"steps":4294967296}})");
        ASSERT_TRUE(File::write_file(String("{}"),
                                     File::relative_to(*directory,
                                                       "assets/versioning/subVersioning.config")));
        expectOverflow("versioning.config", R"({"Edge":4294967296})");
    });

const GameTestRegistration VERSIONING_MIGRATIONS(
    "VersioningDatabase", "RunsLuaAtEachReachedVersion", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = make_versioning_test_root(
            fixture, *directory,
            {// No migration may require a usable celestial catalog until the Lua call.
             {"celestial.config", "{}"},
             {"versioning.config", R"({"Chain":2,"OnlySub":4,"Gap":2,"MainGap":2,"Celestial":1})"},
             {"versioning/subVersioning.config",
              R"({"Chain":{"steps":3},"OnlySub":{"steps":1},"Gap":{"steps":3}})"},
             {"versioning/Chain_0_steps_0_1.lua", "function update(s) return s .. 'a' end"},
             {"versioning/Chain_0_1.lua", "function update(s) return s .. 'b' end"},
             {"versioning/Chain_0_2.lua",
              "function update(s) error('skipped ordered main edge') end"},
             {"versioning/Chain_1_steps_1_2.lua", "function update(s) return s .. 'c' end"},
             {"versioning/Chain_1_2.lua", "function update(s) return s .. 'd' end"},
             {"versioning/Chain_2_steps_2_3.lua", "function update(s) return s .. 'e' end"},
             {"versioning/OnlySub_4_steps_0_1.lua", "function update(s) return s .. 'only' end"},
             {"versioning/OnlySub_4_steps_0_2.lua",
              "function update(s) error('skipped ordered sub edge') end"},
             {"versioning/Gap_2_steps_0_1.lua", "function update(s) return s .. 'partial' end"},
             {"versioning/Gap_2_steps_2_3.lua", "function update(s) error('unreachable') end"},
             {"versioning/MainGap_0_1.lua", "function update(s) return s .. 'partial' end"},
             {"versioning/Celestial_0_1.lua", R"(
      function update(s)
        assert(type(celestial.parameters) == 'function')
        local ok, err = pcall(celestial.parameters, '1:2:3')
        assert(not ok, 'invalid celestial catalog unexpectedly accepted')
        return tostring(err)
      end
    )"}});
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<VersioningDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto const& versions = **database;
        VersionedJson old{"Chain", 0, "", {{"removed-mod", 17}}};
        auto updated = versions.update_versioned_json(old);
        ASSERT_TRUE(updated) << updated.error().what();
        EXPECT_EQ(updated->content, Json("abcde"));
        EXPECT_EQ(updated->version, 2u);
        EXPECT_EQ(updated->subVersions.value("steps"), 3u);
        EXPECT_EQ(updated->subVersions.value("removed-mod"), 17u);
        EXPECT_EQ(versions.versioned_json_current(*updated), true);

        VersionedJson onlySub{"OnlySub", 4, "", {}};
        EXPECT_EQ(versions.versioned_json_current(onlySub), false);
        EXPECT_EQ(versions.load_versioned_json(onlySub, "OnlySub"), Json("only"));
        onlySub.subVersions["steps"] = 5;
        EXPECT_FALSE(versions.update_versioned_json(
            onlySub));  // Do not silently downgrade a known sub-version.
        VersionedJson gap{"Gap", 2, "", {}};
        auto broken = versions.update_versioned_json(gap);
        ASSERT_FALSE(broken);
        EXPECT_NE(std::string_view(broken.error().what())
                      .find("requires sub identifier 'steps' version 3, reached 1"),
                  std::string_view::npos);
        EXPECT_FALSE(versions.load_versioned_json(gap, "Gap"));
        EXPECT_FALSE(versions.update_versioned_json({"MainGap", 0, "", {}}));
        auto celestial = versions.load_versioned_json({"Celestial", 0, "", {}}, "Celestial");
        ASSERT_TRUE(celestial) << celestial.error().what();
        auto message = celestial->as<String>();
        ASSERT_TRUE(message) << message.error().what();
        EXPECT_EQ(message->contains("celestial.config"), true) << message->utf8();
    });

const GameTestRegistration VERSIONING_MIGRATION_SCOPE(
    "VersioningDatabase", "IsolatesNestedLuaContextsAndKeepsMigrationFlagSticky",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = make_versioning_test_root(fixture, *directory,
                                              {{"versioning.config",
                                                R"({"Outer":2,"Nested":1,"Failure":2,"Probe":1})"},
                                               {"versioning/subVersioning.config", "{}"},
                                               {"versioning/Outer_0_1.lua", R"LUA(
      function update(s)
        assert(migrationContext == nil)
        migrationContext = "outer"
        math.versioningOuterAsset = root.assetJson
        math.versioningOuterLog = sb.logInfo
        math.versioningOuterCelestial = celestial.parameters
        math.versioningOuterLoad = versioning.loadVersionedJson
        math.assertRetiredVersioningCallback = function(callback, ...)
          assert(type(callback) == "function")
          local ok, err = pcall(callback, ...)
          assert(not ok and tostring(err):find("Lua callback scope is retired", 1, true),
            tostring(err))
        end
        root.assetJson = false
        sb.logInfo = false
        local nested = versioning.loadVersionedJson("nested.bin")
        assert(migrationContext == "outer" and root.assetJson == false and sb.logInfo == false)
        math.assertRetiredVersioningCallback(math.versioningNestedAsset, "/versioning.config")
        return s .. ":" .. nested
      end
    )LUA"},
                                               {"versioning/Nested_0_1.lua", R"LUA(
      function update(s)
        assert(migrationContext == nil)
        migrationContext = "nested"
        assert(root.assetJson("/versioning.config").Nested == 1)
        assert(math.versioningOuterAsset("/versioning.config").Outer == 2)
        math.versioningNestedAsset = root.assetJson
        return s .. "-migrated"
      end
    )LUA"},
                                               {"versioning/Outer_1_2.lua", R"LUA(
      function update(s)
        assert(migrationContext == nil and type(sb.logInfo) == "function")
        assert(root.assetJson("/versioning.config").Outer == 2)
        assert(math.versioningOuterAsset("/versioning.config").Outer == 2)
        return s .. ":finish"
      end
    )LUA"},
                                               {"versioning/Failure_0_1.lua", R"LUA(
      function update(s)
        math.versioningFailedAsset = root.assetJson
        return s .. "-partial"
      end
    )LUA"},
                                               {"versioning/Failure_1_2.lua", R"LUA(
      function update(s)
        error("intentional migration failure")
      end
    )LUA"},
                                               {"versioning/Probe_0_1.lua", R"LUA(
      function update(s)
        local retired = math.assertRetiredVersioningCallback
        retired(math.versioningOuterAsset, "/versioning.config")
        retired(math.versioningOuterLog, "retired logger")
        retired(math.versioningOuterCelestial, "1:2:3")
        retired(math.versioningOuterLoad, "nested.bin")
        retired(math.versioningFailedAsset, "/versioning.config")
        math.assertRetiredVersioningCallback = nil
        math.versioningOuterAsset, math.versioningOuterLog = nil, nil
        math.versioningOuterCelestial, math.versioningOuterLoad = nil, nil
        math.versioningFailedAsset, math.versioningNestedAsset = nil, nil
        return s
      end
    )LUA"}});
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<VersioningDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto const& versions = **database;
        auto nested = VersionedJson::write_file({"Nested", 0, "nested", {}},
                                                (*root)->to_storage_path("nested.bin"));
        ASSERT_TRUE(nested) << nested.error().what();

        bool migrationUsed = false;
        const VersionedJson current{"Outer", 2, "current", {{"removed-mod", 17}}};
        auto unchanged = versions.update_versioned_json(current);
        ASSERT_TRUE(unchanged) << unchanged.error().what();
        EXPECT_EQ(unchanged->to_json(), current.to_json());
        auto loadOuter = [&](VersionedJson const& input) {
            return versions.load_versioned_json(input, "Outer", std::nullopt,
                                                std::ref(migrationUsed));
        };
        EXPECT_EQ(loadOuter(current), Json("current"));
        EXPECT_FALSE(migrationUsed);
        EXPECT_FALSE(
            versions.load_versioned_json(current, "Wrong", std::nullopt, std::ref(migrationUsed)));
        EXPECT_FALSE(migrationUsed);

        const VersionedJson failure{"Failure", 0, "", {}};
        auto loadFailure = [&] {
            auto failed = versions.load_versioned_json(failure, "Failure", std::nullopt,
                                                       std::ref(migrationUsed));
            ASSERT_FALSE(failed);
            EXPECT_TRUE(
                std::string_view(failed.error().what()).contains("intentional migration failure"))
                << failed.error().what();
        };
        loadFailure();
        EXPECT_FALSE(migrationUsed);

        auto loaded = loadOuter({"Outer", 0, "outer", {}});
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_EQ(*loaded, Json("outer:nested-migrated:finish"));
        EXPECT_TRUE(migrationUsed);
        EXPECT_EQ(loadOuter(current), Json("current"));
        EXPECT_TRUE(migrationUsed);
        loadFailure();
        EXPECT_TRUE(migrationUsed);

        auto probe = versions.load_versioned_json({"Probe", 0, "retired", {}}, "Probe");
        ASSERT_TRUE(probe) << probe.error().what();
        EXPECT_EQ(*probe, Json("retired"));
    });

}  // namespace
