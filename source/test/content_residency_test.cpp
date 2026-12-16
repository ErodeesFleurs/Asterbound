#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.content_runtime;
import star.file;
import star.format;
import star.game_test;
import star.json;
import star.list;
import star.listener;
import star.resource_budget;
import star.root;
import star.string;

using namespace Star;

namespace {

void with_source(GameTest& fixture, bool automatic, auto exercise) {
    auto dir = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(dir);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*dir)); });
    auto settings = fixture.root_settings();
    settings.storageDirectory = File::relative_to(*dir, "storage");
    settings.runtimeConfigFile.reset();
    settings.logFile.reset();
    settings.logDirectory.reset();
    settings.assetDirectories.clear();
    auto source = File::relative_to(*dir, "assets");
    settings.assetSources = {source};
    settings.assetsSettings.autoReload = automatic;
    settings.mixRandomEntropy = false;
    ASSERT_TRUE(File::create_directory(source));
    auto write = [&](String const& name, String const& contents) {
        return File::write_file(contents, File::relative_to(source, name));
    };
    ASSERT_TRUE(write("preload.config", "[]"));
    ASSERT_TRUE(write("stable.json", R"({"value":42})"));
    ASSERT_TRUE(write("key.json", R"({"value":10})"));
    ASSERT_TRUE(write("data.bin", String(std::string(65536, 'x'))));
    auto created = Root::create(std::move(settings));
    ASSERT_TRUE(created) << created.error().what();
    exercise(**created, write);
}

const GameTestRegistration RESTART_INDEX(
    "ContentRuntime", "RestartChecksLiveNamesFiltersAndBytesBeforeReusingOrder",
    [](GameTest& fixture) {
        auto dir = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(dir);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*dir)); });
        auto source = File::relative_to(*dir, "input");
        ASSERT_TRUE(File::create_directory(source));
        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources = {source};
        settings.storageDirectory = File::relative_to(*dir, "storage");
        settings.runtimeConfigFile.reset();
        settings.logFile.reset();
        settings.logDirectory.reset();
        settings.mixRandomEntropy = false;
        auto write = [&](String const& name, String const& body) {
            return File::write_file(body, File::relative_to(source, name));
        };
        ASSERT_TRUE(write("preload.config", "[]"));
        for (int i = 0; i != 80; ++i)
            ASSERT_TRUE(write(Star::format("file{}.json", i), R"({"n":10})"));
        auto open = [&](int expected, bool visible, bool restored) {
            auto root = Root::create(settings);
            ASSERT_TRUE(root);
            auto assets = (*root)->assets();
            ASSERT_TRUE(assets) << assets.error().what();
            EXPECT_EQ((*assets)->index_stats().restoredIndexes, restored ? 1u : 0u);
            EXPECT_EQ((*assets)->json("/file1.json:n"), Json(expected));
            EXPECT_EQ((*assets)->asset_exists("/file0.json"), visible);
        };
        open(10, true, false);
        ASSERT_TRUE(write("file1.json", R"({"n":11})"));
        open(11, true, true);
        auto index = File::relative_to(settings.storageDirectory, ".asset-index-v1");
        auto entries = File::directory_entries(index);
        ASSERT_TRUE(entries);
        ASSERT_EQ(entries->size(), 1u);
        ASSERT_TRUE(
            File::write_file(String("bad"), File::relative_to(index, entries->front().first)));
        open(11, true, false);
        settings.assetsSettings.pathIgnore.push_back(R"(/file0\.json$)");
        open(11, false, false);
        open(11, false, true);
        ASSERT_TRUE(write("new.json", "20"));
        open(11, false, false);
    });

const GameTestRegistration RESIDENCY(
    "ContentRuntime", "RetainedGenerationSharesBlobsUntilLastGraphLease", [](GameTest& fixture) {
        with_source(fixture, false, [](Root& root, auto write) {
            EXPECT_FALSE(root.content().diagnostics().current);
            {
                auto before = root.content().snapshot();
                ASSERT_TRUE(before);
                auto const& old = before->assets();
                ASSERT_EQ(old.json("/stable.json:value"), Json(42));
                ASSERT_EQ(old.json("/key.json:value"), Json(10));
                ASSERT_TRUE(write("key.json", R"({"value":20})"));
                ASSERT_TRUE(root.reload_changed({}));
                auto after = root.content().snapshot();
                ASSERT_TRUE(after);
                EXPECT_EQ(after->assets().json("/key.json:value"), Json(20));
                EXPECT_EQ(old.json("/key.json:value"), Json(10));
                EXPECT_EQ(after->assets().json("/stable.json:value"), Json(42));
                auto usage = root.content().diagnostics();
                ASSERT_TRUE(usage.current);
                ASSERT_EQ(usage.retained.size(), 1u);
                EXPECT_EQ(usage.retained.front().publication, before->generation().publication);
                EXPECT_GE(usage.retained.front().sharedWithCurrent, 65536u);
                EXPECT_LT(usage.retained.front().sharedWithCurrent, usage.current->index.rawBytes);
                auto analysis = root.content().reload_progress().analysis;
                ASSERT_TRUE(analysis);
                EXPECT_GT(analysis->inherited.reusedJson, 0u);
                EXPECT_GE(analysis->index.reusedBytes, 65536u);
                EXPECT_EQ(analysis->changedPaths, 1u);
                if (analysis->incremental)
                    EXPECT_LT(analysis->index.bytesRead, 65536u);
            }
            auto drained = root.content().diagnostics();
            EXPECT_TRUE(drained.retained.empty());
            EXPECT_GT(drained.pendingRetirements + drained.retired, 0u);
            ASSERT_TRUE(root.hot_reload());
            auto reloaded = root.content().reload_progress().analysis;
            ASSERT_TRUE(reloaded);
            EXPECT_FALSE(reloaded->incremental);
            EXPECT_GE(reloaded->index.bytesRead, 65536u);
            EXPECT_GT(reloaded->inherited.reusedJson, 0u);
        });
    });

const GameTestRegistration WATCHED_RELOAD(
    "ContentRuntime", "WatchPublishesValidatedEditsAndRetriesRejectedInputs",
    [](GameTest& fixture) {
        with_source(fixture, true, [](Root& root, auto write) {
            auto initial = root.assets();
            ASSERT_TRUE(initial);
            if (!root.content().diagnostics().watching)
                GTEST_SKIP() << "Native recursive notifications unavailable";
            std::binary_semaphore rejected(0);
            std::counting_semaphore<> published(0);
            std::atomic<bool> reject = true;
            auto gate =
                std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
                    if (reject.exchange(false)) {
                        rejected.release();
                        return std::unexpected(StarException("reject edited input"));
                    }
                    return {};
                });
            auto listener =
                std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
                    published.release();
                    return {};
                });
            auto validate = root.subscribe_validation(gate);
            auto notify = root.subscribe_reload(listener);
            ASSERT_TRUE(write("key.json", R"({"value":11})"));
            ASSERT_TRUE(rejected.try_acquire_for(std::chrono::seconds(5)));
            EXPECT_EQ(root.assets(), *initial);
            ASSERT_TRUE(write("stable.json", R"({"value":43})"));
            ASSERT_TRUE(published.try_acquire_for(std::chrono::seconds(5)));
            auto updated = root.assets();
            ASSERT_TRUE(updated);
            EXPECT_EQ((*updated)->json("/key.json:value"), Json(11));
            EXPECT_EQ((*updated)->json("/stable.json:value"), Json(43));
            EXPECT_EQ((*initial)->json("/key.json:value"), Json(10));
            auto analysis = root.content().reload_progress().analysis;
            ASSERT_TRUE(analysis);
            EXPECT_TRUE(analysis->incremental);
            EXPECT_LT(analysis->index.bytesRead, 65536u);
            EXPECT_EQ(analysis->changedPaths, 2u);
        });
    });

}  // namespace
