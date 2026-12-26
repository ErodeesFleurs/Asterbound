import star.json;
import star.json_extra;
import star.thread;
import star.list;
import star.string_view;
import star.string;
import star.file;
import star.format;
import std;
import star.asset_path;
import star.assets;
import star.resource_budget;
import star.asset_source;
import star.directory_asset_source;
import star.memory_asset_source;
import star.image;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.algorithm;

#include "gtest/gtest.h"

import star.test_assets;

using namespace Star;

const GameTestRegistration ASSETS_FAILED_STARTUP_JOINS_WORKERS(
    "AssetsTest", "FailedStartupJoinsWorkers", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto tempDir = std::move(*directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(tempDir)); });
        Assets::Settings settings{};
        settings.workerPoolSize = 4;
        settings.assetTimeToLive = 10;
        // Fail after worker launch, including completed preload work followed by failure.
        Logger logger;
        for (unsigned attempt = 0; attempt < 4; ++attempt) {
            auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                         settings, {tempDir});
            ASSERT_FALSE(assets);
            EXPECT_TRUE(assets.error().is<AssetException>());
        }

        ASSERT_TRUE(
            File::write_file(String("not json"), File::relative_to(tempDir, "preload.config")));
        auto malformed = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                        settings, {tempDir});
        ASSERT_FALSE(malformed);
        EXPECT_TRUE(malformed.error().is<AssetException>());

        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(tempDir, "present.json")));
        ASSERT_TRUE(
            File::write_file(String(
                                 "[{\"type\":\"json\",\"path\":\"/"
                                 "present.json\"},{\"type\":\"json\",\"path\":\"/absent.json\"}]"),
                             File::relative_to(tempDir, "preload.config")));
        auto missing = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                      settings, {tempDir});
        ASSERT_FALSE(missing);
        EXPECT_TRUE(missing.error().is<AssetException>());

        ASSERT_TRUE(File::write_file(String("[{\"type\":\"image\",\"path\":\"relative.png\"}]"),
                                     File::relative_to(tempDir, "preload.config")));
        auto invalid = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                      settings, {tempDir});
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<AssetException>());
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(tempDir, "preload.config")));
        auto valid = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                    settings, {tempDir});
        ASSERT_TRUE(valid);
        auto recovered = (*valid)->json("/present.json");
        ASSERT_TRUE(recovered);
        EXPECT_EQ(*recovered, Json(JsonObject{}));
    });

const GameTestRegistration ASSETS_SHUTDOWN_WITH_QUEUED_IMAGE_DEPENDENCIES(
    "AssetsTest", "ShutdownWithQueuedImageDependencies", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto tempDir = std::move(*directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(tempDir)); });
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(tempDir, "preload.config")));
        auto bytes = png_test_bytes(fixture.root().logger());
        ASSERT_TRUE(bytes);
        ASSERT_TRUE(File::write_file(*bytes, File::relative_to(tempDir, "sample.png")));
        Assets::Settings settings{};
        settings.workerPoolSize = 4;
        settings.assetTimeToLive = 10;
        for (unsigned attempt = 0; attempt < 16; ++attempt) {
            auto assets = Assets::create(fixture.root().logger(), fixture.root().random(),
                                         fixture.root().log_map(), settings, {tempDir});
            ASSERT_TRUE(assets);
            ASSERT_TRUE((*assets)->queue_images(
                StringList{"/sample.png?flipx", "/sample.png?flipy", "/sample.png"}));
        }
    });

const GameTestRegistration ASSETS_QUEUED_LUA_PATCHES(
    "AssetsTest", "QueuedLuaPatchErrorsDoNotDiscardOtherResults", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(*directory, "broken.json")));
        ASSERT_TRUE(
            File::write_file(String("function patch() error('deliberate patch failure') end"),
                             File::relative_to(*directory, "broken.json.patch.lua")));
        StringList paths{"/broken.json"};
        for (unsigned i = 0; i != 32; ++i) {
            auto name = Star::format("queued{}.json", i);
            ASSERT_TRUE(File::write_file(String(Star::format("{{\"index\":{}}}", i)),
                                         File::relative_to(*directory, name)));
            ASSERT_TRUE(File::write_file(String(R"lua(function patch(asset)
      local garbage = {}
      for i = 1, 128 do
        local node = {value = i}
        node.self = node
        garbage[i] = node
      end
      asset.result = asset.index + garbage[128].value
      return asset
    end)lua"),
                                         File::relative_to(*directory, name + ".patch.lua")));
            paths.push_back("/" + name);
        }
        Assets::Settings settings{};
        settings.workerPoolSize = 4;
        settings.assetTimeToLive = 600;
        Logger logger;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        ASSERT_TRUE((*assets)->queue_jsons(paths));
        EXPECT_FALSE((*assets)->json("/broken.json"));
        for (unsigned i = 0; i != 32; ++i) {
            auto result = (*assets)->json(paths[i + 1]);
            ASSERT_TRUE(result);
            EXPECT_EQ(*result, Json(JsonObject{{"index", i}, {"result", i + 128}}));
        }
        EXPECT_FALSE((*assets)->json("/broken.json"));
    });

const GameTestRegistration ASSETS_SHARED_PATCH_STATE_ACROSS_DRAINS(
    "AssetsTest", "SharedPatchStateSurvivesQueueDrainsAndErrors", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        StringList paths;
        JsonArray targets;
        for (unsigned i = 0; i <= 32; ++i) {
            auto name = Star::format("shared{}.json", i);
            ASSERT_TRUE(File::write_file(String(Star::format("{{\"index\":{}}}", i)),
                                         File::relative_to(*directory, name)));
            paths.push_back("/" + name);
            targets.emplace_back(paths.back());
        }
        Json patchList = JsonArray{
            JsonObject{{"paths", std::move(targets)}, {"patches", JsonArray{"/shared.lua"}}}};
        auto encoded = patchList.repr();
        ASSERT_TRUE(encoded);
        // Patch lists attach to already registered targets in source scan order.
        ASSERT_TRUE(
            File::write_file(*encoded, File::relative_to(*directory, "zz-shared.patchlist")));
        ASSERT_TRUE(File::write_file(String(R"lua(counter = 0
function patch(asset)
  counter = counter + 1
  local garbage = {}
  for i = 1, 128 do
    local node = {value = i}
    node.self = node
    garbage[i] = node
  end
  if asset.index == 17 then error("shared patch failure") end
  asset.serial = counter
  return asset
end
)lua"),
                                     File::relative_to(*directory, "shared.lua")));
        for (unsigned workerCount : {1u, 4u}) {
            Assets::Settings settings{};
            settings.workerPoolSize = workerCount;
            settings.assetTimeToLive = 600;
            Logger logger;
            auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                         settings, {*directory});
            ASSERT_TRUE(assets);
            std::set<std::int64_t> serials;
            for (unsigned begin = 0; begin < 32; begin += 8) {
                StringList batch;
                for (unsigned i = begin; i < begin + 8; ++i)
                    batch.push_back(paths[i]);
                ASSERT_TRUE((*assets)->queue_jsons(batch));
                auto drained = AssetWorkerTestAccess::drain(**assets);
                ASSERT_TRUE(drained) << drained.error().what();
                for (unsigned i = begin; i < begin + 8; ++i) {
                    auto loaded = (*assets)->json(paths[i]);
                    if (i == 17) {
                        EXPECT_FALSE(loaded);
                        continue;
                    }
                    ASSERT_TRUE(loaded) << loaded.error().what();
                    auto serial = loaded->get<std::int64_t>("serial");
                    ASSERT_TRUE(serial);
                    EXPECT_GE(*serial, 1);
                    EXPECT_LE(*serial, 32);
                    EXPECT_TRUE(serials.insert(*serial).second);
                }
            }
            EXPECT_EQ(serials.size(), 31u);
            auto final = (*assets)->json(paths[32]);
            ASSERT_TRUE(final) << final.error().what();
            auto count = final->get<std::int64_t>("serial");
            ASSERT_TRUE(count);
            EXPECT_EQ(*count, 33);
            EXPECT_FALSE((*assets)->json(paths[17]));
            assets->reset();
        }
    });

const GameTestRegistration QUEUED_IMAGE_REQUESTERS(
    "AssetsTest", "QueuedImageFailuresKeepDistinctRenderRequesters", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        String pausePatch = R"(
            function patch(data)
              sb.logInfo("image queue paused")
              return data
            end
        )";
        ASSERT_TRUE(write_test_assets(*directory, {{"preload.config", "[]"},
                                                   {"gate.json", "{}"},
                                                   {"gate.json.patch.lua", pausePatch},
                                                   {"fence.json", "{}"},
                                                   {"fence.json.patch.lua", pausePatch},
                                                   {"broken.png", "not a PNG"}}));
        auto png = png_test_bytes(fixture.root().logger());
        ASSERT_TRUE(png);
        ASSERT_TRUE(File::write_file(*png, File::relative_to(*directory, "fallback.png")));

        struct Gate : LogSink {
            std::binary_semaphore entered{0}, resume{0};
            std::vector<std::string> failures;

            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message == "image queue paused") {
                    entered.release();
                    if (!resume.try_acquire_for(std::chrono::seconds(10)))
                        return std::unexpected(StarException("Image queue was not resumed"));
                } else if (message.contains("/broken.png")) {
                    failures.emplace_back(message);
                }
                return {};
            }
        };
        auto player = [](int id) {
            return AssetRenderContext{.part = {},
                                      .type = "player",
                                      .id = id,
                                      .master = false,
                                      .layer = {},
                                      .layerName = {}};
        };
        for (bool fallback : {false, true}) {
            SCOPED_TRACE(fallback);
            Logger logger;
            logger.remove_stdout_sink();
            auto gate = std::make_shared<Gate>();
            logger.add_sink(gate);
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            settings.assetTimeToLive = 600;
            if (fallback)
                settings.missingImage = "/fallback.png";
            auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                         settings, {*directory});
            ASSERT_TRUE(assets) << assets.error().what();

            // Keep the sole worker in an unrelated patch until all three callers have joined.
            ASSERT_TRUE((*assets)->queue_jsons(StringList{"/gate.json"}));
            auto resume = make_scope_exit([&] { gate->resume.release(); });
            ASSERT_TRUE(gate->entered.try_acquire_for(std::chrono::seconds(10)));
            StringList paths{"/broken.png"};
            for (int id : {51, 52, 51, 52}) {
                AssetRenderScope renderer(player(id));
                ASSERT_TRUE((*assets)->queue_images(paths));
            }
            for (int repeat = 0; repeat < 2; ++repeat) {
                AssetRenderScope renderer(player(53));
                auto pending = (*assets)->try_image(paths.front());
                ASSERT_TRUE(pending) << pending.error().what();
                ASSERT_FALSE(*pending);
            }
            gate->resume.release();
            resume.release();
            auto drained = AssetWorkerTestAccess::drain(**assets);
            ASSERT_TRUE(drained) << drained.error().what();

            // A second patch on the same worker fences publication of the failure logs.
            ASSERT_TRUE((*assets)->queue_jsons(StringList{"/fence.json"}));
            auto releaseFence = make_scope_exit([&] { gate->resume.release(); });
            ASSERT_TRUE(gate->entered.try_acquire_for(std::chrono::seconds(10)));
            EXPECT_EQ(gate->failures.size(), 3u);
            gate->resume.release();
            releaseFence.release();
            ASSERT_TRUE(AssetWorkerTestAccess::drain(**assets));
            // A cache hit must not inherit the worker's first caller or log it again.
            for (int id : {53, 52, 51, 52}) {
                AssetRenderScope renderer(player(id));
                auto cached = (*assets)->try_image(paths.front());
                if (fallback) {
                    ASSERT_TRUE(cached) << cached.error().what();
                    ASSERT_TRUE(*cached);
                    EXPECT_EQ((*cached)->size(), Vec2U(2, 2));
                } else {
                    ASSERT_FALSE(cached);
                    auto const& render = cached.error().diagnostic_summary()->render;
                    ASSERT_TRUE(render);
                    EXPECT_EQ(render->id, id);
                }
            }
            assets->reset();
            auto count = [&](std::string_view text) {
                return std::ranges::count_if(gate->failures, [&](auto const& message) {
                    return message.contains(text);
                });
            };
            EXPECT_EQ(gate->failures.size(), 3u);
            EXPECT_EQ(count("Additional requester"), 2);
            for (int id : {51, 52, 53})
                EXPECT_EQ(count(std::format("Render entity: player #{} (Slave)", id)), 1);
        }
    });

const GameTestRegistration IMAGE_PATCH_WORKER_RESULTS(
    "AssetsTest", "ImageLuaPatchResultsSurviveWorkerErrors", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        Logger logger;
        auto png = png_test_bytes(logger);
        ASSERT_TRUE(png) << png.error().what();

        StringList batch;
        for (auto const& [name, script] : std::
                 array{std::pair{"nil.png", R"(
               function patch(image)
                 image:copyInto({0,0}, image:subImage({1,0},{1,1}))
                 return nil
               end
             )"},
                       std::pair{"new.png",
                                 "function patch(image) return image:subImage({0,1},{1,1}) end"},
                       std::pair{"table.png", "function patch() return {ignored = true} end"},
                       std::pair{"userdata.png",
                                 "function patch() return sb.makeRandomSource(1) end"},
                       std::pair{"error.png",
                                 "function patch() error('deliberate worker image failure') end"},
                       std::pair{"following.png",
                                 "function patch(image) return image:subImage({1,1},{1,1}) end"}}) {
            String fileName{std::string_view(name)};
            auto file = File::relative_to(*directory, fileName);
            ASSERT_TRUE(File::write_file(*png, file));
            ASSERT_TRUE(File::write_file(String(std::string_view(script)), file + ".patch.lua"));
            if (fileName != "following.png")
                batch.push_back("/" + fileName);
        }

        Assets::Settings settings{};
        settings.workerPoolSize = 4;
        settings.assetTimeToLive = 600;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_TRUE((*assets)->queue_images(batch));
        auto drained = AssetWorkerTestAccess::drain(**assets);
        ASSERT_TRUE(drained) << drained.error().what();

        auto checkImage = [&](String const& path, Vec2U size, Vec4B origin) {
            auto loaded = (*assets)->image(path);
            ASSERT_TRUE(loaded) << loaded.error().what();
            EXPECT_EQ((*loaded)->size(), size) << path.utf8();
            EXPECT_EQ((*loaded)->get(0, 0), origin) << path.utf8();
        };
        checkImage("/nil.png", {2, 2}, {0, 255, 0, 128});
        checkImage("/new.png", {1, 1}, {0, 0, 255, 192});
        checkImage("/table.png", {2, 2}, {255, 0, 0, 64});
        checkImage("/userdata.png", {2, 2}, {255, 0, 0, 64});
        auto failed = (*assets)->image("/error.png");
        ASSERT_FALSE(failed);
        auto const& summary = *failed.error().diagnostic_summary();
        EXPECT_EQ(summary.kind, ExceptionSummaryKind::PatchRuntime);
        EXPECT_EQ(summary.patch, "/error.png.patch.lua");
        EXPECT_NE(summary.reason.find("deliberate worker image failure"), std::string::npos);

        ASSERT_TRUE((*assets)->queue_images(StringList{"/following.png"}));
        drained = AssetWorkerTestAccess::drain(**assets);
        ASSERT_TRUE(drained) << drained.error().what();
        checkImage("/following.png", {1, 1}, {255, 255, 0, 255});
    });
