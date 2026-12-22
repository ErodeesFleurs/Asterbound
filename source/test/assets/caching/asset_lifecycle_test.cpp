import star.json;
import star.json_extra;
import star.ordered_map;
import star.thread;
import star.list;
import star.hash;
import star.data_stream;
import star.string_view;
import star.asset_path;
import star.ref_ptr;
import star.io_device;
import star.string;
import star.file;
import star.format;
import std;
import star.assets;
import star.resource_budget;
import star.asset_source;
import star.directory_asset_source;
import star.memory_asset_source;
import star.packed_asset_source;
import star.data_stream_devices;
import star.data_stream_extra;
import star.audio;
import star.buffer;
import star.image;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.dance_database;
import star.algorithm;

#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

import star.test_assets;

using namespace Star;

const GameTestRegistration RELOAD_DURING_AUDIO_POST(
    "AssetsTest", "AudioPostClaimIsExclusiveAndCannotRemoveNewPost", [](GameTest& fixture) {
        auto source = fixture.root().assets();
        ASSERT_TRUE(source);
        auto ogg = (*source)->bytes("/sfx/interface/voice_on.ogg");
        ASSERT_TRUE(ogg) << ogg.error().what();
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(File::write_file(String(R"([{"type":"audio","path":"/test.ogg"}])"),
                                     File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(**ogg, File::relative_to(*directory, "test.ogg")));
        Assets::Settings settings{};
        // Drive production worker selection and decoding on two threads at known boundaries.
        settings.workerPoolSize = 0;
        settings.audioDecompressLimit = 600;
        auto service = Assets::create(fixture.root().logger(), fixture.root().random(),
                                      fixture.root().log_map(), settings, {*directory});
        ASSERT_TRUE(service) << service.error().what();
        auto& assets = **service;
        {
            auto preload = AssetWorkerTestAccess::take_worker_task(assets);
            ASSERT_TRUE(preload);
            auto pcm = AssetWorkerTestAccess::decode_post(assets, *preload);
            ASSERT_TRUE(pcm) << pcm.error().what();
            ASSERT_TRUE(
                AssetWorkerTestAccess::finish_post(assets, std::move(*preload), std::move(pcm)));
            std::weak_ptr<Audio const> lifetime;
            {
                auto preloaded = assets.audio("/test.ogg");
                ASSERT_TRUE(preloaded);
                EXPECT_FALSE((*preloaded)->compressed());
                lifetime = *preloaded;
            }
            assets.clear_cache();
            EXPECT_FALSE(lifetime.expired())
                << "Decompression discarded the preload persistence flag";
        }
        assets.hot_reload();
        auto original = assets.audio("/test.ogg");
        ASSERT_TRUE(original) << original.error().what();
        ASSERT_TRUE((*original)->compressed());

        std::binary_semaphore claimed{0}, resume{0};
        auto first = std::async(std::launch::async, [&]() -> std::expected<bool, StarException> {
            auto task = AssetWorkerTestAccess::take_worker_task(assets);
            if (!task)
                return std::unexpected(StarException("First worker did not receive an audio task"));
            auto pcm = AssetWorkerTestAccess::decode_post(assets, *task);
            claimed.release();  // Paused after real decompression, before publishing to the cache.
            if (!resume.try_acquire_for(std::chrono::seconds(30)))
                return std::unexpected(StarException("First worker was not resumed"));
            if (!pcm)
                return std::unexpected(std::move(pcm.error()));
            return AssetWorkerTestAccess::finish_post(assets, std::move(*task), std::move(pcm));
        });
        bool released = false;
        auto release = make_scope_exit([&] {
            if (!released)
                resume.release();
        });
        ASSERT_TRUE(claimed.try_acquire_for(std::chrono::seconds(30)));
        // Worker two has no decompression to dispatch while worker one owns this post.
        EXPECT_FALSE(AssetWorkerTestAccess::take_worker_task(assets));
        auto readable = assets.audio("/test.ogg");
        ASSERT_TRUE(readable);
        EXPECT_EQ(*readable, *original);
        assets.hot_reload();
        auto replacement = assets.audio("/test.ogg");
        ASSERT_TRUE(replacement) << replacement.error().what();
        ASSERT_NE(*replacement, *original);
        ASSERT_TRUE((*replacement)->compressed());
        resume.release();
        released = true;
        auto finished = first.get();
        ASSERT_TRUE(finished) << finished.error().what();
        EXPECT_TRUE(*finished);
        auto cached = assets.audio("/test.ogg");
        ASSERT_TRUE(cached);
        EXPECT_EQ(*cached, *replacement);
        auto next = AssetWorkerTestAccess::take_worker_task(assets);
        ASSERT_TRUE(next) << "Obsolete completion removed the new epoch's pending post";
        auto pcm = AssetWorkerTestAccess::decode_post(assets, *next);
        ASSERT_TRUE(pcm) << pcm.error().what();
        auto posted = AssetWorkerTestAccess::finish_post(assets, std::move(*next), std::move(pcm));
        ASSERT_TRUE(posted) << posted.error().what();
        auto decoded = assets.audio("/test.ogg");
        ASSERT_TRUE(decoded);
        EXPECT_FALSE((*decoded)->compressed());
        EXPECT_TRUE((*original)->compressed());
        EXPECT_TRUE((*replacement)->compressed());
        ASSERT_TRUE((*original)->promotion);
        ASSERT_TRUE((*replacement)->promotion);
        EXPECT_FALSE((*original)->promotion->pcm.load());
        EXPECT_EQ((*replacement)->promotion->pcm.load(), *decoded);
        EXPECT_FALSE((*decoded)->promotion);
        EXPECT_FALSE(AssetWorkerTestAccess::take_worker_task(assets));

        assets.hot_reload();
        auto compressed = assets.audio("/test.ogg");
        ASSERT_TRUE(compressed);
        auto failed = AssetWorkerTestAccess::take_worker_task(assets);
        ASSERT_TRUE(failed);
        std::expected<bool, StarException> fallbackPost;
        EXPECT_NONFATAL_FAILURE(fallbackPost = AssetWorkerTestAccess::
                                    finish_post(assets, std::move(*failed),
                                                std::unexpected(
                                                    AudioException("Test decoder failure"))),
                                "Error was logged: Error post-processing asset: /test.ogg: "
                                "Resource error: Test decoder failure");
        ASSERT_TRUE(fallbackPost) << fallbackPost.error().what();
        EXPECT_TRUE(*fallbackPost);
        auto fallback = assets.audio("/test.ogg");
        ASSERT_TRUE(fallback);
        EXPECT_EQ(*fallback, *compressed);
        EXPECT_TRUE((*fallback)->compressed());
        EXPECT_FALSE(AssetWorkerTestAccess::take_worker_task(assets));
    });

const GameTestRegistration HOT_AUDIO_PROMOTION(
    "AssetsTest", "ConcurrentCompressedClonesShareBudgetedPcm", [](GameTest& fixture) {
        auto source = fixture.root().assets();
        ASSERT_TRUE(source);
        auto ogg = (*source)->bytes("/sfx/interface/voice_on.ogg");
        ASSERT_TRUE(ogg) << ogg.error().what();
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(**ogg, File::relative_to(*directory, "loop.ogg")));

        for (bool allowPcm : {false, true}) {
            Assets::Settings settings{};
            settings.workerPoolSize = 2;
            settings.audioDecompressLimit = 0;  // Exercise the long-clip path with a small fixture.
            if (!allowPcm)
                settings.budget.audioBytes = 0;
            auto service = Assets::create(fixture.root().logger(), fixture.root().random(),
                                          fixture.root().log_map(), settings, {*directory});
            ASSERT_TRUE(service) << service.error().what();
            auto& assets = **service;
            std::optional<Audio> playing;
            std::weak_ptr<Audio const> promoted;
            {
                auto original = assets.audio("/loop.ogg");
                ASSERT_TRUE(original) << original.error().what();
                ASSERT_TRUE((*original)->compressed());
                auto first = (*original)->clone();
                ASSERT_TRUE(first);
                ASSERT_TRUE(first->promotion);
                std::weak_ptr<Audio const> cached = *original;
                original->reset();
                assets.clear_cache();
                assets.cleanup();
                ASSERT_TRUE(AssetWorkerTestAccess::drain(assets));
                ASSERT_FALSE(cached.expired());
                EXPECT_FALSE(first->promotion->pcm.load());

                auto second = first->clone();
                ASSERT_TRUE(second);
                assets.cleanup();
                ASSERT_TRUE(AssetWorkerTestAccess::drain(assets));
                auto pcm = first->promotion->pcm.load();
                if (!allowPcm) {
                    EXPECT_FALSE(pcm);
                    EXPECT_EQ(assets.audio("/loop.ogg"), cached.lock());
                    continue;
                }
                ASSERT_TRUE(pcm);
                EXPECT_FALSE(pcm->compressed());
                EXPECT_EQ(second->promotion->pcm.load(), pcm);
                EXPECT_EQ(assets.audio("/loop.ogg"), pcm);
                EXPECT_EQ(assets.cache_usage().audioBytes, pcm->storage_bytes());
                auto cursor = pcm->clone();
                ASSERT_TRUE(cursor);
                playing.emplace(std::move(*cursor));
                promoted = pcm;
            }
            assets.clear_cache();
            EXPECT_FALSE(promoted.expired());
            playing.reset();
            assets.clear_cache();
            EXPECT_TRUE(promoted.expired());
            EXPECT_EQ(assets.cache_usage().audioBytes, 0u);
        }
    });

const GameTestRegistration ASSETS_CLEANUP_BOUNDARIES(
    "AssetsTest", "CleanupRetainsExpiredQueuedAudioAndRefreshesPersistentAssets",
    [](GameTest& fixture) {
        auto source = fixture.root().assets();
        ASSERT_TRUE(source);
        auto ogg = (*source)->bytes("/sfx/interface/voice_on.ogg");
        ASSERT_TRUE(ogg) << ogg.error().what();
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(**ogg, File::relative_to(*directory, "queued.ogg")));
        for (auto const& path : StringList{"expired.bin", "held.bin", "fresh.bin"})
            ASSERT_TRUE(File::write_file(String("data"), File::relative_to(*directory, path)));

        Assets::Settings settings{};
        settings.workerPoolSize = 0;  // Keep the compressed audio queued until after cleanup.
        settings.audioDecompressLimit = 600;
        settings.assetTimeToLive = 3600;
        auto service = Assets::create(fixture.root().logger(), fixture.root().random(),
                                      fixture.root().log_map(), settings, {*directory});
        ASSERT_TRUE(service) << service.error().what();
        auto& assets = **service;
        std::weak_ptr<Audio const> queued;
        std::weak_ptr<ByteArray const> expired, fresh;
        {
            auto audio = assets.audio("/queued.ogg");
            auto bytes = assets.bytes("/expired.bin");
            ASSERT_TRUE(audio) << audio.error().what();
            ASSERT_TRUE((*audio)->compressed());
            ASSERT_TRUE(bytes) << bytes.error().what();
            queued = *audio;
            expired = *bytes;
        }
        auto held = assets.bytes("/held.bin");
        ASSERT_TRUE(held) << held.error().what();
        std::weak_ptr<ByteArray const> persistent = *held;
        AssetWorkerTestAccess::age_cached_assets(assets, std::chrono::hours(2));
        {
            auto bytes = assets.bytes("/fresh.bin");
            ASSERT_TRUE(bytes) << bytes.error().what();
            fresh = *bytes;
        }

        assets.cleanup();
        EXPECT_TRUE(expired.expired());
        EXPECT_FALSE(fresh.expired());
        EXPECT_FALSE(persistent.expired());
        ASSERT_FALSE(queued.expired());
        auto task = AssetWorkerTestAccess::take_worker_task(assets);
        ASSERT_TRUE(task);
        auto pcm = AssetWorkerTestAccess::decode_post(assets, *task);
        ASSERT_TRUE(pcm) << pcm.error().what();
        auto posted = AssetWorkerTestAccess::finish_post(assets, std::move(*task), std::move(pcm));
        ASSERT_TRUE(posted) << posted.error().what();
        auto decoded = assets.audio("/queued.ogg");
        ASSERT_TRUE(decoded) << decoded.error().what();
        EXPECT_FALSE((*decoded)->compressed());

        held->reset();
        assets.cleanup();
        // A held, expired asset stays fresh after the last caller drops it.
        EXPECT_FALSE(persistent.expired());
    });

const GameTestRegistration ASSETS_LOAD_GROUP_INVALIDATES_RESULTS(
    "AssetsTest", "LoadScriptGroupPublicationInvalidatesSuccessfulAndFailedReads",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        constexpr std::pair<std::string_view, std::string_view> FILES[] = {
            {"_metadata", R"({"scripts":{"onLoad":["/stage.lua"],"postLoad":["/observe.lua"]}})"},
            {"preload.config", "[]"},
            {"readable.json", R"({"value":1})"},
            {"unreadable.json", "{ invalid json"},
            {"stage.lua", R"LUA(
              assert(assets.json("/readable.json").value == 1)
              assert(not pcall(assets.json, "/unreadable.json"))
              assets.add("/readable.json", '{"value":2}')
              assets.add("/unreadable.json", '{"value":3}')
            )LUA"},
            {"observe.lua", R"LUA(
              assets.add("/observed.json", {
                replaced = assets.json("/readable.json").value,
                repaired = assets.json("/unreadable.json").value
              })
            )LUA"},
        };
        for (auto const& [path, contents] : FILES)
            ASSERT_TRUE(File::write_file(String(contents), File::relative_to(*directory, path)));

        Logger logger;
        logger.remove_stdout_sink();
        Assets::Settings settings{};
        settings.workerPoolSize = 0;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        auto observed = (*assets)->json("/observed.json");
        ASSERT_TRUE(observed) << observed.error().what();
        EXPECT_EQ(observed->get<std::int64_t>("replaced"), 2);
        EXPECT_EQ(observed->get<std::int64_t>("repaired"), 3);
    });

const GameTestRegistration ASSETS_FAILURE_CACHE_RELOAD(
    "AssetsTest", "QueuedFailureSurvivesCacheClearAndRecoversAfterReload", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        auto path = File::relative_to(*directory, "failure.json");
        ASSERT_TRUE(File::write_file(String("{ invalid json"), path));
        ASSERT_TRUE(File::write_file(String(R"({"following":17})"),
                                     File::relative_to(*directory, "following.json")));
        Assets::Settings settings{};
        settings.workerPoolSize = 2;
        settings.assetTimeToLive = 600;
        Logger logger;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        ASSERT_TRUE((*assets)->queue_jsons(StringList{"/failure.json"}));
        ASSERT_TRUE(AssetWorkerTestAccess::drain(**assets));
        auto first = (*assets)->json("/failure.json");
        ASSERT_FALSE(first);
        EXPECT_TRUE(first.error().is<AssetException>());
        EXPECT_EQ(first.error().diagnostic_summary()->asset, "/failure.json");
        auto reason = first.error().diagnostic_summary()->reason;
        ASSERT_TRUE(File::write_file(String(R"({"recovered":42})"), path));
        (*assets)->clear_cache();
        ASSERT_TRUE((*assets)->queue_jsons(StringList{"/failure.json", "/following.json"}));
        ASSERT_TRUE(AssetWorkerTestAccess::drain(**assets));
        auto following = (*assets)->json("/following.json");
        ASSERT_TRUE(following);
        EXPECT_EQ(following->get<std::int64_t>("following"), 17);
        auto cached = (*assets)->json("/failure.json");
        ASSERT_FALSE(cached);
        EXPECT_EQ(cached.error().diagnostic_summary()->reason, reason);
        (*assets)->hot_reload();
        ASSERT_TRUE((*assets)->queue_jsons(StringList{"/failure.json"}));
        ASSERT_TRUE(AssetWorkerTestAccess::drain(**assets));
        auto recovered = (*assets)->json("/failure.json");
        ASSERT_TRUE(recovered);
        EXPECT_EQ(recovered->get<std::int64_t>("recovered"), 42);
    });

const GameTestRegistration RECOVERABLE_DATABASE_PROVIDER(
    "AssetsTest", "RecoverableDatabaseFailureReportsProviderAndKeepsFallback",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(
            String(R"({"name":"dance_recovery","friendlyName":"Dance Recovery Provider"})"),
            File::relative_to(*directory, "_metadata")));
        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(*directory, "broken.dance")));
        ASSERT_TRUE(File::write_file(
            String(
                R"({"name":"assetmissing","states":[],"cycle":0,"cyclic":true,"duration":1,"steps":[]})"),
            File::relative_to(*directory, "fallback.dance")));
        struct InvalidDance {
            std::string_view name, cycle, duration, steps;
        };
        constexpr InvalidDance INVALID[] = {
            {"zero_cycle", "0", "1", "[{}]"},
            {"negative_cycle", "-1", "1", "[{}]"},
            {"huge_cycle", "1e100", "1", "[{}]"},
            {"negative_duration", "1", "-1", "[]"},
            {"huge_duration", "1", "1e100", "[]"},
            {"short_step", "1", "1", "[[null,null,null,null,null]]"},
            {"bad_angle", "1", "1", R"([{"backArmRotation":"oops"}])"},
            {"huge_angle", "1", "1", R"([{"frontArmRotation":1e100}])"},
            {"huge_offset", "1", "1", R"([{"headOffset":[1e100,0]}])"},
        };
        for (auto const& entry : INVALID) {
            auto config = Star::format(
                R"({{"name":"{}","states":["idle"],"cycle":{},"cyclic":true,"duration":{},"steps":{}}})",
                entry.name, entry.cycle, entry.duration, entry.steps);
            ASSERT_TRUE(
                File::write_file(String(std::move(config)),
                                 File::relative_to(*directory, String(entry.name) + ".dance")));
        }
        class Errors : public LogSink {
        public:
            Errors() {
                set_level(LogLevel::Error);
            }
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                messages.append(message);
                return {};
            }
            std::string messages;
        };
        Logger logger;
        logger.remove_stdout_sink();
        auto errors = std::make_shared<Errors>();
        logger.add_sink(errors);
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        auto database = DanceDatabase::create(**assets, logger);
        ASSERT_TRUE(database);
        EXPECT_NE(errors->messages.find("/broken.dance"), std::string::npos);
        EXPECT_NE(errors->messages.find("JsonException"), std::string::npos);
        EXPECT_NE(errors->messages.find("Dance Recovery Provider"), std::string::npos);
        EXPECT_NE(errors->messages.find(directory->utf8()), std::string::npos);
        auto recovered = (*database)->get_dance("broken");
        ASSERT_TRUE(recovered);
        EXPECT_EQ((*recovered)->name, "assetmissing");
        EXPECT_FALSE((*recovered)->step_at(0));
        for (auto const& entry : INVALID) {
            SCOPED_TRACE(entry.name);
            EXPECT_NE(errors->messages.find(Star::format("/{}.dance", entry.name)),
                      std::string::npos);
            auto result = (*database)->get_dance(String(entry.name));
            ASSERT_TRUE(result);
            EXPECT_EQ(*result, *recovered);
        }
    });
