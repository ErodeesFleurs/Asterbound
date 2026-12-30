import std;
import star.algorithm;
import star.animation;
import star.asset_path;
import star.asset_dependencies;
import star.asset_changes;
import star.assets;
import star.buffer;
import star.byte_array;
import star.directory_asset_source;
import star.directives;
import star.data_stream_devices;
import star.drawable;
import star.file;
import star.format;
import star.game_test;
import star.image;
import star.io_device;
import star.json;
import star.json_schema;
import star.list;
import star.logging;
import star.lua;
import star.lua_root;
import star.root_lua_bindings;
import star.networked_animator;
import star.packed_asset_source;
import star.resource_budget;
import star.root;
import star.set;
import star.string;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

namespace {
std::filesystem::path patch_fs_path(String const& path) {
    return std::filesystem::path(path.utf8());
}

std::expected<void, StarException>
write_json_patch_fixture(String const& directory, String const& suffix, String const& patch) {
    return write_test_assets(directory, {{"preload.config", "[]"},
                                         {"target.json", R"({"base":true})"},
                                         {String("target.json") + suffix, patch},
                                         {"target.json.patch1", R"({"later":true})"}});
}

std::expected<std::shared_ptr<Assets>, StarException>
patch_test_assets(GameTest& fixture, String const& directory, Logger& logger) {
    Assets::Settings settings{};
    settings.workerPoolSize = 1;
    settings.assetTimeToLive = 600;
    return Assets::create(logger, fixture.root().random(), fixture.root().log_map(), settings,
                          {directory});
}

class PatchErrors : public LogSink {
public:
    PatchErrors() {
        set_level(LogLevel::Error);
    }
    std::expected<void, StarException> log(std::string_view message, LogLevel) override {
        messages.append(message);
        return {};
    }
    std::string messages;
};

struct PatchReadContext {
    std::expected<void, StarException> init(GameTest& fixture, String const& directory,
                                            String const& suffix) {
        auto written =
            write_json_patch_fixture(directory, suffix,
                                     suffix == ".patch"
                                         ? String("{}")
                                         : String("function patch(data) return data end"));
        if (!written)
            return std::unexpected(std::move(written.error()));
        auto indexed = patch_test_assets(fixture, directory, logger);
        if (!indexed)
            return std::unexpected(std::move(indexed.error()));
        assets = std::move(*indexed);
        patchPath = File::relative_to(directory, "target.json" + suffix);
        return {};
    }

    String patchPath;
    Logger logger;
    std::shared_ptr<Assets> assets;
};

std::expected<void, StarException>
write_image_patch_fixture(GameTest& fixture, String const& directory, String const& patch) {
    auto written = File::write_file(String("[]"), File::relative_to(directory, "preload.config"));
    if (!written)
        return std::unexpected(std::move(written.error()));
    Image image(2, 1, PixelFormat::RGBA32);
    auto red = image.set(0, 0, Vec4B{255, 0, 0, 255});
    if (!red)
        return std::unexpected(std::move(red.error()));
    auto blue = image.set(1, 0, Vec4B{0, 0, 255, 255});
    if (!blue)
        return std::unexpected(std::move(blue.error()));
    Buffer buffer;
    auto encoded = image.write_png(fixture.root().logger(), buffer);
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    written = File::write_file(buffer.take_data(), File::relative_to(directory, "target.png"));
    if (!written)
        return std::unexpected(std::move(written.error()));
    written = File::write_file(patch, File::relative_to(directory, "target.png.patch.lua"));
    if (!written)
        return std::unexpected(std::move(written.error()));
    written = File::write_file(String("function patch(image) return image:process('?flipx') end"),
                               File::relative_to(directory, "later.lua"));
    if (!written)
        return std::unexpected(std::move(written.error()));
    // The patch list sorts after the target and its automatically indexed Lua patch.
    return File::write_file(String(R"([{"paths":["/target.png"],"patches":["/later.lua"]}])"),
                            File::relative_to(directory, "zz-later.patchlist"));
}

std::expected<void, StarException>
write_patch_provider(String const& directory,
                     std::initializer_list<std::pair<String, String>> files) {
    auto created = File::create_directory(directory);
    if (!created)
        return std::unexpected(std::move(created.error()));
    for (auto const& [path, contents] : files) {
        auto written = File::write_file(contents, File::relative_to(directory, path));
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    return {};
}
}  // namespace

const GameTestRegistration INHERITED_PATCH_READS(
    "AssetsPatchReadTest", "InheritedSelectorsReplayNestedReadsAndRejectStatefulResults",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(write_patch_provider(
            base,
            {{"preload.config", "[]"},
             {"target.json", R"({"state":{"key":"original"}})"},
             {"target.json.patch",
              R"(["/source.json:chosen",{"op":"replace","path":"/state/key","value":"patched"}])"},
             {"source.json", "{}"},
             {"source.json.patch",
              R"(["/leaf.json:value",{"op":"add","path":"/chosen","value":true}])"},
             {"leaf.json", R"({"value":true})"},
             {"seed.json", "{}"},
             {"dynamic.json", "{}"},
             {"derived.json", "{}"},
             {"derived.json.patch",
              R"(["/dynamic.json:ordinal",{"op":"add","path":"/ok","value":true}])"},
             {"shared.lua", R"(
                 local ordinal = 0
                 function patch(data)
                   ordinal = ordinal + 1
                   data.ordinal = ordinal
                   return data
                 end
             )"},
             {"zz.patchlist",
              R"([{"paths":["/seed.json","/dynamic.json"],"patches":["/shared.lua"]}])"}}));
        auto& host = fixture.root();
        Logger logger;
        logger.remove_stdout_sink();
        auto discover = [&] {
            return Assets::create_discovered(logger, host.random(), host.log_map(), {}, {}, {base},
                                             true);
        };
        auto first = discover();
        ASSERT_TRUE(first) << first.error().what();
        auto original = (*first)->json("/target.json:state");
        ASSERT_TRUE(original) << original.error().what();
        EXPECT_EQ(original->get<String>("key"), "patched");
        ASSERT_TRUE((*first)->json("/seed.json"));
        auto derived = (*first)->json("/derived.json");
        ASSERT_TRUE(derived);
        EXPECT_EQ((*first)->json("/dynamic.json:ordinal"), Json(2));

        auto second = discover();
        ASSERT_TRUE(second) << second.error().what();
        auto unchanged = AssetChanges::between(**first, **second, {});
        ASSERT_TRUE(unchanged);
        auto reused = (*second)->inherit_cache(**first, *unchanged);
        EXPECT_GT(reused.reusedJson, 0u);
        AssetReads inputs;
        {
            AssetReadScope capture(inputs);
            auto inherited = (*second)->json("/target.json:state");
            ASSERT_TRUE(inherited);
            auto before = original->object_ptr();
            auto after = inherited->object_ptr();
            ASSERT_TRUE(before && after);
            EXPECT_EQ(*after, *before);
        }
        EXPECT_EQ(inputs.paths, (StringSet{"/target.json", "/target.json.patch", "/source.json",
                                           "/source.json.patch", "/leaf.json"}));
        EXPECT_FALSE(inputs.generationLocal);
        // The chunk must start from scratch, even through a declarative patch.
        AssetReads dynamic;
        {
            AssetReadScope capture(dynamic);
            auto rebuilt = (*second)->json("/derived.json");
            ASSERT_TRUE(rebuilt);
            auto before = derived->object_ptr();
            auto after = rebuilt->object_ptr();
            ASSERT_TRUE(before && after);
            EXPECT_NE(*after, *before);
            EXPECT_EQ(rebuilt->get<bool>("ok"), true);
        }
        EXPECT_TRUE(dynamic.generationLocal);
        EXPECT_EQ((*second)->json("/dynamic.json:ordinal"), Json(1));

        // The previously inherited selector must still depend on the leaf.
        auto leaf = File::relative_to(base, "leaf.json");
        ASSERT_TRUE(File::write_file(String("invalid"), leaf));
        auto third = discover();
        ASSERT_TRUE(third);
        auto broken = AssetChanges::between(**second, **third, {});
        ASSERT_TRUE(broken);
        (*third)->inherit_cache(**second, *broken);
        EXPECT_EQ((*third)->json("/target.json:state.key"), Json("original"));
        EXPECT_FALSE((*third)->json("/leaf.json"));
        EXPECT_EQ((*second)->json("/target.json:state.key"), Json("patched"));
        ASSERT_TRUE(File::write_file(String(R"({"value":true})"), leaf));
        auto fourth = discover();
        ASSERT_TRUE(fourth);
        auto repaired = AssetChanges::between(**third, **fourth, {});
        ASSERT_TRUE(repaired);
        (*fourth)->inherit_cache(**third, *repaired);
        EXPECT_EQ((*fourth)->json("/target.json:state.key"), Json("patched"));
    });

const GameTestRegistration QUEUED_PATCH_READS(
    "AssetsPatchReadTest", "QueuedSelectorsReplayNestedAndSharedChunkReads", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(write_patch_provider(
            base,
            {{"preload.config", "[]"},
             {"seed.json", "{}"},
             {"target.json", "{}"},
             {"shared.lua", R"(
                       local prefix = assets.bytes("/prefix.txt")
                       local sources = assets.sourcePaths()
                       function patch(data, path)
                         if path == "/target.json" then
                           assert(not assets.exists("/optional.config"))
                           assert(#assets.scan("/custom/", ".entry") == 0)
                           data.value = prefix .. assets.json("/nested.json:key")
                         end
                         return data
                       end
                   )"},
             {"prefix.txt", "result:"},
             {"nested.json", R"({"key":"original"})"},
             {"nested.json.patch",
              R"(["/leaf.json:n",{"op":"replace","path":"/key","value":"patched"}])"},
             {"leaf.json", R"({"n":1})"},
             {"zz.patchlist",
              R"([{"paths":["/seed.json","/target.json"],"patches":["/shared.lua",{"inline":true}]}])"},
             {"fence.json", "{}"},
             {"fence.json.patch.lua",
              R"(function patch(data) sb.logInfo("queue drained") return data end)"}}));
        struct Fence : LogSink {
            std::binary_semaphore reached{0};
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message == "queue drained")
                    reached.release();
                return {};
            }
        };
        Logger logger;
        logger.remove_stdout_sink();
        auto fence = std::make_shared<Fence>();
        logger.add_sink(fence);
        auto assets = patch_test_assets(fixture, base, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        // The chunk first ran for an unrelated asset, outside the caller's scope.
        ASSERT_TRUE((*assets)->json("/seed.json"));
        ASSERT_TRUE((*assets)->queue_jsons(StringList{"/target.json:value", "/fence.json"}));
        ASSERT_TRUE(fence->reached.try_acquire_for(std::chrono::seconds(10)));
        AssetReads observed;
        {
            AssetReadScope scope(observed);
            auto selected = (*assets)->json("/target.json:value");
            ASSERT_TRUE(selected) << selected.error().what();
            EXPECT_EQ(*selected, Json("result:patched"));
        }
        std::weak_ptr<Assets> lifetime = *assets;
        assets->reset();
        EXPECT_TRUE(lifetime.expired());
        EXPECT_TRUE(observed.sources);
        EXPECT_EQ(observed.paths, (StringSet{"/target.json", "/zz.patchlist", "/shared.lua",
                                             "/prefix.txt", "/optional.config", "/nested.json",
                                             "/nested.json.patch", "/leaf.json"}));
        EXPECT_TRUE(observed.matches_scan("/CUSTOM/new.ENTRY"));
        EXPECT_FALSE(observed.matches_scan("/elsewhere/new.entry"));
        EXPECT_FALSE(observed.matches_scan("/custom/new.entry.old"));
    });

const GameTestRegistration FRAME_AND_DIRECTIVE_READS(
    "AssetsPatchReadTest", "CachedImageReplaysAliasReferenceAndFrameSearch", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_image_patch_fixture(fixture, *directory, R"(
            function patch(image) assets.exists("/flip.config") return image end
        )"));
        auto mask = File::read_file(File::relative_to(*directory, "target.png"));
        ASSERT_TRUE(mask);
        ASSERT_TRUE(File::write_file(*mask, File::relative_to(*directory, "mask.png")));
        ASSERT_TRUE(
            File::write_file(String(
                                 R"({"frameList":{"full":[0,0,2,1]},"aliases":{"alias":"full"}})"),
                             File::relative_to(*directory, "target.frames")));
        ASSERT_TRUE(File::write_file(
            String(R"(function patch(data) assets.exists("/layout.config") return data end)"),
            File::relative_to(*directory, "target.frames.patch.lua")));
        Logger logger;
        auto assets = patch_test_assets(fixture, *directory, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        auto path = String("/target.png:alias?blendmult=/mask.png");
        auto cached = (*assets)->image(path);
        ASSERT_TRUE(cached) << cached.error().what();
        auto inherited = (*assets)->image_frames("/child/target.png");
        ASSERT_TRUE(inherited && *inherited);
        AssetReads imageReads, frameReads;
        {
            AssetReadScope scope(imageReads);
            auto image = (*assets)->try_image(path);
            ASSERT_TRUE(image && *image);
            EXPECT_EQ(*image, *cached);
            AssetReadScope other(frameReads);
            auto frames = (*assets)->image_frames("/child/target.png");
            ASSERT_TRUE(frames && *frames);
            EXPECT_EQ(*frames, *inherited);
        }
        EXPECT_EQ(imageReads.paths,
                  (StringSet{"/target.png", "/target.png.patch.lua", "/flip.config", "/later.lua",
                             "/zz-later.patchlist", "/target.frames", "/target.frames.patch.lua",
                             "/layout.config", "/mask.png", "/mask.frames", "/default.frames"}));
        EXPECT_EQ(frameReads.paths,
                  (StringSet{"/child/target.frames", "/child/default.frames", "/target.frames",
                             "/target.frames.patch.lua", "/layout.config"}));
    });

const GameTestRegistration FALLBACK_READS(
    "AssetsPatchReadTest", "CachedPlaceholderRetainsMissingAndReplacementInputs",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_image_patch_fixture(fixture, *directory, R"(
            function patch(image) assets.exists("/placeholder.config") return image end
        )"));
        Assets::Settings settings{};
        settings.missingImage = "/target.png";
        Logger logger;
        logger.remove_stdout_sink();
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        auto missing = (*assets)->image("/missing.png");
        ASSERT_TRUE(missing) << missing.error().what();
        AssetReads reads;
        {
            AssetReadScope scope(reads);
            auto cached = (*assets)->try_image("/missing.png");
            ASSERT_TRUE(cached && *cached);
            EXPECT_EQ(*cached, *missing);
        }
        EXPECT_EQ(reads.paths, (StringSet{"/missing.png", "/target.png", "/target.png.patch.lua",
                                          "/placeholder.config", "/zz-later.patchlist",
                                          "/later.lua", "/target.frames", "/default.frames"}));
    });

const GameTestRegistration RETRIED_PATCH_READS(
    "AssetsPatchReadTest", "SupersededDecoderDoesNotLeakReadsIntoRetry", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(write_patch_provider(base, {{"preload.config", "[]"},
                                                {"target.json", "{}"},
                                                {"phase.txt", "retired"},
                                                {"target.json.patch.lua", R"(
            local phase = assets.bytes("/phase.txt")
            assets.exists("/" .. phase)
            if phase == "retired" then sb.logInfo("decoder paused") end
            function patch(data)
              data.phase = phase
              return data
            end
        )"}}));
        struct Gate : LogSink {
            std::binary_semaphore entered{0}, resume{0};
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message == "decoder paused") {
                    entered.release();
                    if (!resume.try_acquire_for(std::chrono::seconds(10)))
                        return std::unexpected(StarException("Patch was not resumed"));
                }
                return {};
            }
        };
        Logger logger;
        logger.remove_stdout_sink();
        auto gate = std::make_shared<Gate>();
        logger.add_sink(gate);
        auto assets = patch_test_assets(fixture, base, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        AssetReads observed;
        auto pending = std::async(std::launch::async, [&] {
            AssetReadScope scope(observed);
            return (*assets)->json("/target.json");
        });
        auto resume = make_scope_exit([&] { gate->resume.release(); });
        ASSERT_TRUE(gate->entered.try_acquire_for(std::chrono::seconds(10)));
        ASSERT_TRUE(File::write_file(String("current"), File::relative_to(base, "phase.txt")));
        (*assets)->hot_reload();
        gate->resume.release();
        resume.release();
        auto result = pending.get();
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(*result, Json(JsonObject{{"phase", "current"}}));
        EXPECT_EQ(observed.paths,
                  (StringSet{"/target.json", "/target.json.patch.lua", "/phase.txt", "/current"}));
    });

const GameTestRegistration FAILED_PATCH_READS(
    "AssetsPatchReadTest", "CachedFailureAndEmptyScansKeepTheirOwnInputs", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(write_patch_provider(base, {{"preload.config", "[]"},
                                                {"target.json", "{}"},
                                                {"target.json.patch.lua", R"(
            function patch(data)
              assets.byExtension("Missing")
              assets.scan("/sub/", ".test.json")
              assets.json("/absent.json")
            end
        )"}}));
        Logger logger;
        logger.remove_stdout_sink();
        auto assets = patch_test_assets(fixture, base, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_FALSE((*assets)->json("/target.json"));
        AssetReads reads;
        {
            AssetReadScope scope(reads);
            EXPECT_FALSE((*assets)->json("/target.json:optional"));
            EXPECT_FALSE((*assets)->open_file("/missing.file"));
        }
        EXPECT_EQ(reads.paths, (StringSet{"/target.json", "/target.json.patch.lua", "/absent.json",
                                          "/missing.file"}));
        EXPECT_TRUE(reads.matches_scan("/new.MISSING"));
        EXPECT_TRUE(reads.matches_scan("/SUB/row.Test.JSON"));
        EXPECT_FALSE(reads.matches_scan("/sub/row.json"));
        EXPECT_FALSE(reads.matches_scan("/other/row.test.json"));
        EXPECT_FALSE(reads.sources);
    });

const GameTestRegistration SHARED_FRAME_FILES(
    "AssetsTest", "UnpatchedFrameFilesShareAndParseErrorsRemainRetryable", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(write_patch_provider(base, {{"preload.config", "[]"},
                                                {"default.frames", "{}"},
                                                {"broken.frames", "{broken"},
                                                {"unique.frames", "{}"}}));
        Logger logger;
        auto assets = patch_test_assets(fixture, base, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        auto first = (*assets)->image_frames("/first.png");
        ASSERT_TRUE(first && *first);
        EXPECT_EQ((*first)->framesFile, "/default.frames");
        // A different image in a descendant directory must not re-read the same file.
        ASSERT_TRUE(File::write_file(String("{broken"), File::relative_to(base, "default.frames")));
        auto sibling = (*assets)->image_frames("/nested/second.png");
        ASSERT_TRUE(sibling && *sibling);
        EXPECT_EQ(*first, *sibling);
        auto unique = (*assets)->image_frames("/nested/unique.png");
        ASSERT_TRUE(unique && *unique);
        EXPECT_EQ((*unique)->framesFile, "/unique.frames");
        EXPECT_NE(*unique, *first);
        EXPECT_FALSE((*assets)->image_frames("/broken.png"));
        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(base, "broken.frames")));
        auto repaired = (*assets)->image_frames("/broken.png");
        ASSERT_TRUE(repaired && *repaired);
        EXPECT_EQ((*repaired)->framesFile, "/broken.frames");
        (*assets)->hot_reload();
        EXPECT_FALSE((*assets)->image_frames("/first.png"));
        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(base, "default.frames")));
        auto reloaded = (*assets)->image_frames("/first.png");
        ASSERT_TRUE(reloaded && *reloaded);
        EXPECT_NE(*reloaded, *first);
    });

const GameTestRegistration STATEFUL_FRAME_FILES(
    "AssetsTest", "StatefulFramePatchesKeepPerImageExecutionAndRequestSpelling",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(write_patch_provider(base, {{"preload.config", "[]"},
                                                {"default.frames", "{}"},
                                                {"default.frames.patch.lua", R"(
        local calls = 0
        function patch(data, path)
          calls = calls + 1
          data.frameList = {[path .. calls] = {0, 0, 1, 1}}
          return data
        end
      )"}}));
        Logger logger;
        auto assets = patch_test_assets(fixture, base, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        auto first = (*assets)->image_frames("/a.png");
        auto again = (*assets)->image_frames("/a.png");
        auto second = (*assets)->image_frames("/b.png");
        auto mixed = (*assets)->image_frames("/DEFAULT.png");
        ASSERT_TRUE(first && *first && again && *again && second && *second && mixed && *mixed);
        EXPECT_EQ(*first, *again);
        EXPECT_TRUE((*first)->frames.contains("/default.frames1"));
        EXPECT_TRUE((*second)->frames.contains("/default.frames2"));
        EXPECT_TRUE((*mixed)->frames.contains("/DEFAULT.frames3"));
    });

const GameTestRegistration CATALOG_FRAME_FILES(
    "AssetsTest", "LoadScriptsInvalidatePositiveNegativeAndPatchedFrameSelections",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(write_patch_provider(
            base,
            {{"preload.config", "[]"},
             {"a.frames", "{}"},
             {"b.png", ""},
             {"_metadata", R"({"scripts":{"onLoad":["/prepare.lua"],"postLoad":["/check.lua"]}})"},
             {"prepare.lua", R"(
        assert(assets.frames("/b.png") == nil)
        assert(assets.frames("/a.png").file == "/a.frames")
        assets.add("/extra.patch", '{"frameList":{"patched":[0,0,1,1]}}')
        assert(assets.patch("/a.frames", "/extra.patch"))
        assert(assets.frames("/a.png").frames.patched)
        assets.add("/extra.patch", '{"frameList":{"overwritten":[0,0,1,1]}}')
        local updated = assets.frames("/a.png")
        assert(updated.frames.overwritten and not updated.frames.patched)
        assert(assets.erase("/A.frames"))
        assert(assets.frames("/a.png") == nil)
        assets.add("/default.frames", '{}')
        assets.add("/on-load-ok.json", 'true')
      )"},
             {"check.lua", R"(
        assert(assets.frames("/a.png").file == "/default.frames")
        assert(assets.frames("/b.png").file == "/default.frames")
        assets.add("/post-load-ok.json", 'true')
      )"}}));
        Logger logger;
        auto assets = patch_test_assets(fixture, base, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        // A failing Lua assertion aborts its group but does not fail Assets::create.
        EXPECT_EQ((*assets)->asset_exists("/on-load-ok.json"), true);
        EXPECT_EQ((*assets)->asset_exists("/post-load-ok.json"), true);
    });

const GameTestRegistration ASSETS_REMOVED_LOOSE_JSON_PATCHES(
    "AssetsPatchReadTest", "RemovedLooseJsonPatchesKeepBaseAndLaterPatch", [](GameTest& fixture) {
        for (String const& suffix : {String(".patch"), String(".patch.lua")}) {
            SCOPED_TRACE(suffix.utf8());
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            auto patch = suffix == ".patch"
                             ? String(R"({"removed":true})")
                             : String("function patch(data) data.removed = true return data end");
            ASSERT_TRUE(write_json_patch_fixture(*directory, suffix, patch));
            Logger logger;
            auto assets = patch_test_assets(fixture, *directory, logger);
            ASSERT_TRUE(assets) << assets.error().what();
            // Removal happens only after Assets has indexed the genuine loose patch.
            ASSERT_TRUE(File::remove(File::relative_to(*directory, "target.json" + suffix)));
            auto loaded = (*assets)->json("/target.json");
            ASSERT_TRUE(loaded) << loaded.error().what();
            EXPECT_EQ(*loaded, Json(JsonObject{{"base", true}, {"later", true}}));
        }
    });

const GameTestRegistration
    ASSETS_NESTED_PATCH_GROUPS("AssetsPatchReadTest", "NestedGroupsCommitOnlySuccessfulGroups",
                               [](GameTest& fixture) {
                                   TestDirectory directory(fixture.root().random());
                                   ASSERT_TRUE(directory);
                                   ASSERT_TRUE(write_json_patch_fixture(*directory, ".patch", R"([
      {"op":"add","path":"/before","value":true},
      [
        {"op":"add","path":"/discarded","value":true},
        {"op":"test","path":"/base","value":false}
      ],
      [
        {"op":"add","path":"/committed","value":true},
        {"op":"test","path":"/base","value":true}
      ],
      {"op":"add","path":"/after","value":true}
    ])"));
                                   Logger logger;
                                   auto assets = patch_test_assets(fixture, *directory, logger);
                                   ASSERT_TRUE(assets) << assets.error().what();
                                   auto loaded = (*assets)->json("/target.json");
                                   ASSERT_TRUE(loaded) << loaded.error().what();
                                   EXPECT_EQ(*loaded, Json(JsonObject{{"base", true},
                                                                      {"before", true},
                                                                      {"committed", true},
                                                                      {"after", true},
                                                                      {"later", true}}));
                               });

const GameTestRegistration ASSETS_PATCH_BURST(
    "AssetsPatchReadTest", "OrderedFilesKeepGroupRollbackAndLuaBoundaries", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(
            write_patch_provider(base,
                                 {{"preload.config", "[]"},
                                  {"target.json", R"({"items":[],"meta":{"keep":1,"drop":2}})"},
                                  {"reference.json", R"({"ok":true})"},
                                  {"rejected.ops", R"([
                {"op":"replace","path":"/items/0","value":1234},
                [{"op":"remove","path":"/items/1"},
                 {"op":"add","path":"/items/2","value":999},
                 {"op":"add","path":"/ghost","value":true}],
                {"op":"move","from":"/items/0","path":"/missing/~2"}
             ])"},
                                  {"nested.ops", R"([
                {"op":"add","path":"/items/-","value":48},
                [{"op":"add","path":"/items/-","value":888},"/absent.json"],
                [{"op":"add","path":"/items/-","value":49},"/reference.json:ok",
                 {"op":"test","path":"/items/49","value":49}],
                [{"op":"replace","path":"","value":{"gone":true}},
                 {"op":"test","path":"/gone","value":false}],
                {"op":"test","path":"/items/48","value":48}
             ])"},
                                  {"read.lua", R"(
                function patch(data)
                  assert(not data.ghost and #data.items == 50)
                  for i = 1, 50 do assert(data.items[i] == i - 1) end
                  data.items[51] = 50
                  return data
                end
             )"},
                                  {"clear.ops", R"({"meta":{"drop":null,"added":true}})"},
                                  {"last.ops", R"([
                {"op":"test","path":"/items/50","value":50},
                {"op":"add","path":"/items/-","value":51}
             ])"}}));

        JsonArray patches;
        for (int i = 0; i < 48; ++i) {
            String name = Star::format("append-{}.ops", i);
            String contents = Star::format(R"([{{"op":"add","path":"/items/-","value":{}}}])", i);
            ASSERT_TRUE(File::write_file(contents, File::relative_to(base, name)));
            patches.push_back("/" + name);
        }
        for (auto name : {"/rejected.ops", "/nested.ops", "/read.lua", "/clear.ops", "/last.ops"})
            patches.push_back(Json(std::string_view(name)));
        Json list = JsonArray{
            JsonObject{{"paths", JsonArray{"/target.json"}}, {"patches", std::move(patches)}}};
        auto contents = list.repr();
        ASSERT_TRUE(contents);
        ASSERT_TRUE(File::write_file(*contents, File::relative_to(base, "zz.patchlist")));

        Logger logger;
        logger.remove_stdout_sink();
        auto assets = patch_test_assets(fixture, base, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        auto result = (*assets)->json("/target.json");
        ASSERT_TRUE(result) << result.error().what();
        JsonArray items;
        for (int i = 0; i < 52; ++i)
            items.push_back(i);
        EXPECT_EQ(*result, Json(JsonObject{{"items", std::move(items)},
                                           {"meta", JsonObject{{"keep", 1}, {"added", true}}}}));
    });

const GameTestRegistration ASSETS_REMOVED_CACHED_LUA_PATCH(
    "AssetsPatchReadTest", "RemovedCachedLuaPatchIsNotInvokedForAnotherTarget",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            write_json_patch_fixture(*directory, ".patch.lua",
                                     "function patch(data) data.removed = true return data end"));
        ASSERT_TRUE(File::write_file(String(R"({"warmup":true})"),
                                     File::relative_to(*directory, "warmup.json")));
        ASSERT_TRUE(File::write_file(
            String(R"([{"paths":["/warmup.json"],"patches":["/target.json.patch.lua"]}])"),
            File::relative_to(*directory, "zz-warmup.patchlist")));
        Logger logger;
        auto assets = patch_test_assets(fixture, *directory, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        auto warmup = (*assets)->json("/warmup.json");
        ASSERT_TRUE(warmup) << warmup.error().what();
        EXPECT_EQ(*warmup, Json(JsonObject{{"warmup", true}, {"removed", true}}));
        ASSERT_TRUE(File::remove(File::relative_to(*directory, "target.json.patch.lua")));
        // This target is uncached, while the same source/path Lua context is already cached.
        auto loaded = (*assets)->json("/target.json");
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_EQ(*loaded, Json(JsonObject{{"base", true}, {"later", true}}));
    });

const GameTestRegistration ASSETS_PATCH_SYNTAX_AND_RUNTIME_ERRORS(
    "AssetsPatchReadTest", "JsonAndLuaSyntaxAndLuaRuntimeErrorsRemainFailures",
    [](GameTest& fixture) {
        for (auto const& [suffix, patch] :
             std::array{std::pair{String(".patch"), String("{ not valid json")},
                        std::pair{String(".patch.lua"),
                                  String("function patch(data) this is not Lua end")},
                        std::pair{String(".patch.lua"),
                                  String("function patch(data) error('deliberate patch failure') "
                                         "end")}}) {
            SCOPED_TRACE(patch.utf8());
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            ASSERT_TRUE(write_json_patch_fixture(*directory, suffix, patch));
            Logger logger;
            auto assets = patch_test_assets(fixture, *directory, logger);
            ASSERT_TRUE(assets) << assets.error().what();
            auto loaded = (*assets)->json("/target.json");
            ASSERT_FALSE(loaded);
            EXPECT_TRUE(loaded.error().is<AssetException>());
        }
    });

const GameTestRegistration ASSETS_PATCH_REPLACED_WITH_DIRECTORY(
    "AssetsPatchReadTest", "PatchReplacedWithDirectoryRemainsFailure", [](GameTest& fixture) {
        for (String const& suffix : {String(".patch"), String(".patch.lua")}) {
            SCOPED_TRACE(suffix.utf8());
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            PatchReadContext setup;
            auto initialized = setup.init(fixture, *directory, suffix);
            ASSERT_TRUE(initialized) << initialized.error().what();
            auto const& patchPath = setup.patchPath;
            ASSERT_TRUE(File::remove(patchPath));
            std::error_code ec;
            ASSERT_TRUE(std::filesystem::create_directory(patch_fs_path(patchPath), ec))
                << ec.message();
            auto loaded = setup.assets->json("/target.json");
            ASSERT_FALSE(loaded);
            EXPECT_TRUE(loaded.error().is<AssetException>());
        }
    });

const GameTestRegistration ASSETS_PATCH_REPLACED_WITH_BROKEN_SYMLINK(
    "AssetsPatchReadTest", "PatchReplacedWithBrokenSymlinkRemainsFailure", [](GameTest& fixture) {
        for (String const& suffix : {String(".patch"), String(".patch.lua")}) {
            SCOPED_TRACE(suffix.utf8());
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            PatchReadContext setup;
            auto initialized = setup.init(fixture, *directory, suffix);
            ASSERT_TRUE(initialized) << initialized.error().what();
            auto const& patchPath = setup.patchPath;
            ASSERT_TRUE(File::remove(patchPath));
            std::error_code ec;
            std::filesystem::create_symlink(patch_fs_path(File::relative_to(*directory,
                                                                            "absent-link-target")),
                                            patch_fs_path(patchPath), ec);
            if (ec)
                GTEST_SKIP() << "cannot create symlinks here: " << ec.message();
            auto status = std::filesystem::symlink_status(patch_fs_path(patchPath), ec);
            ASSERT_FALSE(ec) << ec.message();
            ASSERT_TRUE(std::filesystem::is_symlink(status));
            auto loaded = setup.assets->json("/target.json");
            ASSERT_FALSE(loaded);
            EXPECT_TRUE(loaded.error().is<AssetException>());
        }
    });

const GameTestRegistration ASSETS_UNREADABLE_PATCH(
    "AssetsPatchReadTest", "UnreadablePatchRemainsFailure", [](GameTest& fixture) {
        for (String const& suffix : {String(".patch"), String(".patch.lua")}) {
            SCOPED_TRACE(suffix.utf8());
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            PatchReadContext setup;
            auto initialized = setup.init(fixture, *directory, suffix);
            ASSERT_TRUE(initialized) << initialized.error().what();
            auto path = patch_fs_path(setup.patchPath);
            std::error_code ec;
            auto original = std::filesystem::status(path, ec).permissions();
            ASSERT_FALSE(ec) << ec.message();
            auto restorePermissions = make_scope_exit([&] {
                std::error_code restoreError;
                std::filesystem::permissions(path, original, restoreError);
                EXPECT_FALSE(restoreError) << restoreError.message();
            });
            std::filesystem::permissions(path, std::filesystem::perms::none, ec);
            if (ec)
                GTEST_SKIP() << "cannot remove file read permissions here: " << ec.message();
            // Root/CAP_DAC_OVERRIDE and some filesystems can still read a mode-000 file.
            if (File::read_file(setup.patchPath))
                GTEST_SKIP() << "this process can still read a mode-000 patch";
            auto loaded = setup.assets->json("/target.json");
            ASSERT_FALSE(loaded);
            EXPECT_TRUE(loaded.error().is<AssetException>());
        }
    });

const GameTestRegistration ASSETS_REMOVED_LOOSE_IMAGE_LUA_PATCH(
    "AssetsPatchReadTest", "RemovedLooseImageLuaPatchKeepsPixelsAndLaterPatch",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            write_image_patch_fixture(fixture, *directory,
                                      "function patch(image) return image:process('?flipx') end"));
        Logger logger;
        auto assets = patch_test_assets(fixture, *directory, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_TRUE(File::remove(File::relative_to(*directory, "target.png.patch.lua")));
        auto loaded = (*assets)->image("/target.png");
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_EQ((*loaded)->size(), Vec2U(2, 1));
        auto left = (*loaded)->get(0, 0);
        auto right = (*loaded)->get(1, 0);
        ASSERT_TRUE(left);
        ASSERT_TRUE(right);
        EXPECT_EQ(*left, (Vec4B{0, 0, 255, 255}));
        EXPECT_EQ(*right, (Vec4B{255, 0, 0, 255}));
    });

const GameTestRegistration ASSETS_IMAGE_LUA_BUDGET(
    "AssetsPatchReadTest", "ImageProcessRejectsOverBudgetAndKeepsTheSource",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_image_patch_fixture(fixture, *directory, R"lua(
            function patch(image)
              local ok = pcall(function() image:process("?setcolor=00ff00?scale=9000;1") end)
              assert(not ok)
              return image:process("?scalenearest=1000000?crop=0;0;2;1")
            end
        )lua"));
        Logger logger;
        auto assets = patch_test_assets(fixture, *directory, logger);
        ASSERT_TRUE(assets);
        auto loaded = (*assets)->image("/target.png");
        ASSERT_TRUE(loaded) << loaded.error().what();
        ASSERT_EQ((*loaded)->size(), Vec2U(2, 1));
        EXPECT_EQ((*loaded)->get32(0, 0), Vec4B(255, 0, 0, 255));
        EXPECT_EQ((*loaded)->get32(1, 0), Vec4B(255, 0, 0, 255));
    });

const GameTestRegistration ASSETS_IMAGE_LUA_PATCH_ERRORS(
    "AssetsPatchReadTest", "ImageLuaSyntaxAndRuntimeErrorsRemainFailures", [](GameTest& fixture) {
        for (String const& patch :
             {String("function patch(image) this is not Lua end"),
              String("function patch(image) error('deliberate image patch failure') end")}) {
            SCOPED_TRACE(patch.utf8());
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            ASSERT_TRUE(write_image_patch_fixture(fixture, *directory, patch));
            Logger logger;
            auto assets = patch_test_assets(fixture, *directory, logger);
            ASSERT_TRUE(assets) << assets.error().what();
            auto loaded = (*assets)->image("/target.png");
            ASSERT_FALSE(loaded);
        }
    });

const GameTestRegistration REENTRANT_IMAGE_PATCH_CONTEXT(
    "AssetsPatchReadTest", "ImageAndJsonShareContextAfterReentrantChunkLoad",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_image_patch_fixture(fixture, *directory, R"lua(
            local sum = 0
            for i = 1, 32 do
              sum = sum + assets.json("/piece" .. i .. ".json").delta
            end
            local calls = 0
            function patch(value, path)
              calls = calls + 1
              if path == "/target.png" then
                assert(sum == 32)
                return value:subImage({1,0},{1,1})
              end
              value.sum = sum
              value.calls = calls
              return value
            end
        )lua"));
        for (unsigned i = 1; i <= 32; ++i) {
            auto piece = File::relative_to(*directory, String(Star::format("piece{}.json", i)));
            ASSERT_TRUE(File::write_file(String("{}"), piece));
            ASSERT_TRUE(
                File::write_file(String("function patch(data) data.delta = 1 return data end"),
                                 piece + ".patch.lua"));
        }
        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(*directory, "check.json")));
        ASSERT_TRUE(File::write_file(
            String(R"([{"paths":["/check.json"],"patches":["/target.png.patch.lua"]}])"),
            File::relative_to(*directory, "zz-check.patchlist")));

        Logger logger;
        auto assets = patch_test_assets(fixture, *directory, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        auto image = (*assets)->image("/target.png");
        ASSERT_TRUE(image) << image.error().what();
        EXPECT_EQ((*image)->size(), Vec2U(1, 1));
        EXPECT_EQ((*image)->get(0, 0), (Vec4B{0, 0, 255, 255}));
        auto checked = (*assets)->json("/check.json");
        ASSERT_TRUE(checked) << checked.error().what();
        EXPECT_EQ(checked->get<std::int64_t>("sum"), 32);
        EXPECT_EQ(checked->get<std::int64_t>("calls"), 2);
    });

const GameTestRegistration MEDIA_FALLBACK_PROVIDERS(
    "AssetsPatchReadTest", "PlaceholderLogsSeparateMediaFramesAndPatchProviders",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        auto layout = File::relative_to(*directory, "layout");
        auto overlay = File::relative_to(*directory, "overlay");
        ASSERT_TRUE(write_patch_provider(base, {{"_metadata", R"({"name":"media_owner"})"},
                                                {"broken.ogg", "not an audio stream"}}));
        ASSERT_TRUE(write_image_patch_fixture(fixture, base, "function patch(i) return i end"));
        ASSERT_TRUE(
            write_patch_provider(layout, {{"_metadata", R"({"name":"layout_owner"})"},
                                          {"default.frames", R"({"frameList":{"1":[0,0,1,1]}})"},
                                          {"broken.frames", "{invalid"}}));
        ASSERT_TRUE(
            write_patch_provider(overlay,
                                 {{"_metadata", R"({"name":"media_overlay"})"},
                                  {"target.png.patch.lua", "function patch(i) return i end"},
                                  {"default.frames.patch", R"({"frameList":{"4":null}})"},
                                  {"broken.ogg.patch", "{}"}}));
        auto installed = fixture.root().assets();
        ASSERT_TRUE(installed);
        auto audio = (*installed)->bytes("/sfx/interface/voice_on.ogg");
        ASSERT_TRUE(audio);
        ASSERT_TRUE(File::write_file(**audio, File::relative_to(layout, "fallback.ogg")));

        Logger logger;
        logger.remove_stdout_sink();
        auto errors = std::make_shared<PatchErrors>();
        logger.add_sink(errors);
        Assets::Settings settings{};
        settings.missingImage = "/target.png";
        settings.missingAudio = "/fallback.ogg";
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {base, layout, overlay});
        ASSERT_TRUE(assets) << assets.error().what();
        auto& log = errors->messages;
        auto color = (*assets)->image("/target.png?replace;010=373737;110=1c1d1c.2");
        ASSERT_TRUE(color) << color.error().what();
        EXPECT_TRUE(log.contains("Invalid hex digit in color '1c1d1c.2'")) << log;
        EXPECT_TRUE(log.contains("Asset provider: asset source '" + base.utf8() + "'"));
        EXPECT_TRUE(log.contains("Candidate patch: /target.png.patch.lua from asset source '" +
                                 overlay.utf8() + "'"));
        EXPECT_TRUE(log.contains("Candidate patch: /later.lua"));
        EXPECT_FALSE(log.contains("Frames provider:"));
        EXPECT_FALSE(log.contains("Patch provider:"));

        log.clear();
        auto frame = (*assets)->image("/target.png:4");
        ASSERT_TRUE(frame) << frame.error().what();
        EXPECT_TRUE(log.contains("No such frame 4 in frames spec /default.frames")) << log;
        EXPECT_TRUE(log.contains("Asset: /target.png"));
        EXPECT_TRUE(log.contains("name 'media_owner'"));
        EXPECT_TRUE(log.contains("Frames: /default.frames"));
        EXPECT_TRUE(log.contains("Frames provider: asset source '" + layout.utf8() + "'"));
        EXPECT_TRUE(
            log.contains("Candidate frames patch: /default.frames.patch from asset source '" +
                         overlay.utf8() + "'"));

        log.clear();
        AssetRenderScope audioOwner(AssetRenderContext{.part = {},
                                                       .type = "object",
                                                       .id = 80,
                                                       .master = true,
                                                       .layer = {},
                                                       .layerName = {}});
        auto clip = (*assets)->audio("/broken.ogg");
        ASSERT_TRUE(clip) << clip.error().what();
        EXPECT_TRUE(log.contains("Asset: /broken.ogg")) << log;
        EXPECT_TRUE(log.contains("name 'media_owner'"));
        EXPECT_TRUE(log.contains("Candidate patch: /broken.ogg.patch"));
        EXPECT_FALSE(log.contains("layout_owner"));
        EXPECT_TRUE(log.contains("Render entity: object #80 (Master)"));
        log.clear();
        {
            AssetRenderScope other(AssetRenderContext{.part = {},
                                                      .type = "object",
                                                      .id = 81,
                                                      .master = true,
                                                      .layer = {},
                                                      .layerName = {}});
            EXPECT_EQ((*assets)->try_audio("/broken.ogg"), *clip);
            EXPECT_TRUE(log.contains("Additional requester"));
            EXPECT_TRUE(log.contains("Render entity: object #81 (Master)"));
            EXPECT_FALSE(log.contains("object #80"));
            log.clear();
            ASSERT_TRUE((*assets)->queue_audios(StringList{"/broken.ogg"}));
            EXPECT_TRUE(log.empty());
        }

        auto broken = (*assets)->image_frames("/broken.png");
        ASSERT_FALSE(broken);
        auto const& summary = *broken.error().diagnostic_summary();
        EXPECT_TRUE(summary.assetProvider.empty());
        ASSERT_TRUE(summary.media);
        EXPECT_EQ(summary.media->frames, "/broken.frames");
        EXPECT_TRUE(summary.media->framesProvider.contains("layout_owner"));
    });

const GameTestRegistration MEDIA_AGGREGATION(
    "AssetsPatchReadTest", "ChangingDirectivesGroupByCauseAcrossEvictionButNotReload",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            write_image_patch_fixture(fixture, *directory, "function patch(i) return i end"));
        ASSERT_TRUE(
            write_test_assets(*directory, {{"target.frames",
                                            R"({"frameList":{"0":[0,0,1,1],"1":[1,0,2,1]}})"}}));
        Logger logger;
        logger.remove_stdout_sink();
        auto errors = std::make_shared<PatchErrors>();
        logger.add_sink(errors);
        Assets::Settings settings{};
        settings.missingImage = "/target.png";
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        auto& service = **assets;
        auto& log = errors->messages;
        std::string prefix = "/target.png:0?replace";
        for (int index = 0; index < 200; ++index)
            prefix += std::format(";{:06x}=110", index);
        auto request = [&](int variant, int player) {
            AssetPath path(String(
                std::format("{};ffffff={:06x}?replace;110=1c1d1c.2?flipx", prefix, variant)));
            path.render = {.part = {},
                           .type = "player",
                           .id = player,
                           .master = false,
                           .layer = 12,
                           .layerName = "Player"};
            return path;
        };
        ASSERT_TRUE(service.image(request(0, 51)));
        EXPECT_TRUE(log.contains("/target.png:0 [3 directives, hash "));
        EXPECT_TRUE(log.contains("Operation: replace"));
        EXPECT_TRUE(log.contains("Invalid hex digit in color '1c1d1c.2'"));
        EXPECT_TRUE(log.contains("player #51 (Slave)"));
        EXPECT_FALSE(log.contains(prefix));
        auto begin = log.find("media #");
        ASSERT_NE(begin, std::string::npos);
        auto number = log.substr(begin, log.find(']', begin) - begin);
        log.clear();
        ASSERT_TRUE(service.image(request(1, 52)));
        EXPECT_TRUE(log.contains("Additional requester for " + number)) << log;
        EXPECT_TRUE(log.contains("player #52 (Slave)"));
        EXPECT_FALSE(log.contains("Invalid hex digit"));
        log.clear();
        service.clear_cache();
        for (int i = 2; i < 63; ++i)
            ASSERT_TRUE(service.image(request(i, 51)));
        EXPECT_TRUE(log.empty()) << log;
        ASSERT_TRUE(service.image(request(63, 51)));
        EXPECT_TRUE(log.contains("64 failed loads (63 repeats)"));
        log.clear();
        for (int i = 0; i < 100; ++i)
            ASSERT_TRUE(service.image(request(63, 52)));
        EXPECT_TRUE(log.empty());
        ASSERT_TRUE(service.image("/target.png:1?replace;110=1c1d1c.2"));
        EXPECT_TRUE(log.contains("/target.png:1?replace;110=1c1d1c.2"));
        ASSERT_TRUE(service.image("/target.png:0?replace;110=1c1d1c.3"));
        EXPECT_TRUE(log.contains("1c1d1c.3"));
        log.clear();
        service.hot_reload();
        ASSERT_TRUE(service.image(request(0, 51)));
        EXPECT_TRUE(log.contains("Invalid hex digit"));
        EXPECT_FALSE(log.contains("[" + number + "]"));
        log.clear();
        errors->set_level(LogLevel::Debug);
        ASSERT_TRUE(service.image(request(1, 51)));
        EXPECT_TRUE(log.contains("Full media locator: " + prefix));
        errors->set_level(LogLevel::Error);
        service.hot_reload();
        // Only the oldest cause expires. The surviving report still recognizes
        // a different directive chain even after its placeholder has gone away.
        for (int i = 0; i <= 128; ++i) {
            auto path = String(std::format("/target.png?replace;110={:06x}.2", i));
            ASSERT_TRUE(service.image(path));
        }
        service.clear_cache();
        log.clear();
        ASSERT_TRUE(service.image("/target.png?flipx?replace;110=000001.2"));
        EXPECT_TRUE(log.empty()) << log;
        ASSERT_TRUE(service.image("/target.png?flipx?replace;110=000000.2"));
        EXPECT_TRUE(log.contains("Invalid hex digit in color '000000.2'"));
    });

const GameTestRegistration MEDIA_HARD_FAILURES(
    "AssetsPatchReadTest", "FailedDependenciesShareReportsWithoutChangingReturnedErrors",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            write_image_patch_fixture(fixture, *directory, "function patch(i) return i end"));
        ASSERT_TRUE(
            write_test_assets(*directory, {{"target.frames", R"({"frameList":{"0":[0,0,1,1]}})"}}));
        Logger logger;
        logger.remove_stdout_sink();
        auto errors = std::make_shared<PatchErrors>();
        logger.add_sink(errors);
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     Assets::Settings{}, {*directory});
        ASSERT_TRUE(assets);
        auto& log = errors->messages;
        auto load = [&](String const& locator, int id) {
            AssetPath path(locator);
            path.render = {.part = {},
                           .type = "player",
                           .id = id,
                           .master = true,
                           .layer = {},
                           .layerName = {}};
            return (*assets)->image(path);
        };
        auto frame = load("/target.png:4?flipx", 61);
        ASSERT_FALSE(frame);
        EXPECT_TRUE(frame.error().diagnostic_summary()->reason.contains("No such frame 4"));
        auto first = log.find("No such frame 4");
        ASSERT_NE(first, std::string::npos);
        EXPECT_EQ(log.find("No such frame 4", first + 1), std::string::npos);
        log.clear();
        auto other = load("/target.png:4?flipy", 62);
        ASSERT_FALSE(other);
        EXPECT_TRUE(other.error().diagnostic_summary()->reason.contains("No such frame 4"));
        EXPECT_TRUE(log.contains("Additional requester"));
        EXPECT_TRUE(log.contains("player #62 (Master)"));
        EXPECT_FALSE(log.contains("No such frame"));
        log.clear();
        ASSERT_FALSE(load("/target.png:5?flipx", 62));
        EXPECT_TRUE(log.contains("No such frame 5"));
        log.clear();
        for (auto path :
             {"/target.png?replace;110=1c1d1c.2", "/target.png?flipx?replace;110=1c1d1c.2"}) {
            auto result = load(String(std::string_view(path)), 62);
            ASSERT_FALSE(result);
            EXPECT_TRUE(result.error().diagnostic_summary()->reason.contains("1c1d1c.2"));
        }
        first = log.find("Invalid hex digit");
        ASSERT_NE(first, std::string::npos);
        EXPECT_EQ(log.find("Invalid hex digit", first + 1), std::string::npos);

        // An invalid fallback must not echo the original generated locator,
        // nor hide the separate error that prevented placeholder recovery.
        Assets::Settings settings{};
        settings.missingImage = "/missing-fallback.png";
        auto broken = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(broken);
        log.clear();
        std::string chain = "/target.png";
        for (int i = 0; i < 100; ++i)
            chain += "?flipx";
        ASSERT_FALSE((*broken)->image(String(chain + "?replace;110=1c1d1c.2")));
        EXPECT_TRUE(log.contains("Invalid hex digit"));
        EXPECT_TRUE(log.contains("Error loading asset: /missing-fallback.png"));
        EXPECT_FALSE(log.contains(chain));
    });

const GameTestRegistration MEDIA_REQUESTER_LIFETIME(
    "AssetsPatchReadTest", "DerivedFallbackRemembersQueuedAndLaterCallersUntilReload",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            write_image_patch_fixture(fixture, *directory, "function patch(i) return i end"));
        ASSERT_TRUE(
            write_test_assets(*directory, {{"target.frames", R"({"frameList":{"0":[0,0,1,1]}})"},
                                           {"first.config", "{}"},
                                           {"second.config", "{}"}}));
        Logger logger;
        logger.remove_stdout_sink();
        auto errors = std::make_shared<PatchErrors>();
        logger.add_sink(errors);
        Assets::Settings settings{};
        settings.missingImage = "/target.png";
        // Explicitly let the blocking request overtake the pending try_image.
        settings.workerPoolSize = 0;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        auto& service = **assets;
        auto& log = errors->messages;
        auto request = [&](int id, String const& origin, std::string_view slot = "head") {
            AssetPath path("/target.png:4?flipx");
            path.referrer = service.origin(origin);
            path.render = {.part = asset_render_part("helmet", slot, "hat"),
                           .type = "player",
                           .id = id,
                           .master = false,
                           .layer = 12,
                           .layerName = "Player"};
            return path;
        };
        auto queued = service.try_image(request(11, "/first.config"));
        ASSERT_TRUE(queued);
        ASSERT_FALSE(*queued);
        Assets::MediaTrace trace;
        auto first = service.image_for_cache(request(12, "/second.config"), false, trace);
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(trace);
        EXPECT_TRUE(log.contains("No such frame 4"));
        EXPECT_TRUE(log.contains("player #11 (Slave)"));
        EXPECT_TRUE(log.contains("player #12 (Slave)"));
        EXPECT_TRUE(log.contains("Referenced by: /first.config"));
        EXPECT_TRUE(log.contains("Referenced by: /second.config"));
        EXPECT_TRUE(log.contains("Additional requester"));
        log.clear();
        for (int id : {11, 12, 11, 12})
            EXPECT_EQ(service.try_image(request(id, id == 11 ? String("/first.config")
                                                             : String("/second.config"))),
                      *first);
        EXPECT_TRUE(log.empty()) << log;
        EXPECT_EQ(service.image(request(12, "/second.config", "cosmetic1")), *first);
        EXPECT_TRUE(log.contains("Equipment slot: cosmetic1 (hat)"));
        EXPECT_FALSE(log.contains("No such frame"));
        log.clear();
        for (int id = 13; id <= 17; ++id)
            EXPECT_EQ(service.image(request(id, "/first.config")), *first);
        EXPECT_TRUE(log.contains("player #17 (Slave)"));
        EXPECT_FALSE(log.contains("further requesters omitted"));
        log.clear();
        EXPECT_EQ(service.image(request(18, "/first.config")), *first);
        EXPECT_TRUE(log.contains("further requesters omitted"));
        log.clear();
        EXPECT_EQ(service.image(request(19, "/first.config")), *first);
        EXPECT_TRUE(log.empty());

        Assets::MediaTrace normal = trace;
        ASSERT_TRUE(service.image_for_cache("/target.png?flipx", false, normal));
        EXPECT_FALSE(normal);
        EXPECT_TRUE(log.empty());
        service.hot_reload();
        auto refreshed = service.image(request(18, "/second.config"));
        ASSERT_TRUE(refreshed);
        EXPECT_TRUE(log.contains("No such frame 4"));
        EXPECT_TRUE(log.contains("player #18 (Slave)"));
        EXPECT_FALSE(log.contains("player #11"));
        log.clear();
        Assets::MediaTrace beforeReload;
        ASSERT_TRUE(service.image_for_cache(request(18, "/second.config"), false, beforeReload));
        ASSERT_TRUE(beforeReload);
        service.hot_reload();
        ASSERT_TRUE(service.report_media_request(beforeReload, request(20, "/first.config")));
        EXPECT_TRUE(log.empty());
    });

const GameTestRegistration MEDIA_SCRIPT_WAITERS(
    "AssetsPatchReadTest", "EqualBadDirectivesReportEachLuaSiteButNotUnrelatedGroups",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            write_image_patch_fixture(fixture, *directory, "function patch(i) return i end"));
        Logger logger;
        logger.remove_stdout_sink();
        auto errors = std::make_shared<PatchErrors>();
        logger.add_sink(errors);
        Assets::Settings settings{};
        settings.missingImage = "/target.png";
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        auto request = [](int line, int other) {
            AssetPath path("/target.png");
            auto add = [&](int at, String text) {
                ImageScriptScope scope(
                    std::make_shared<ExceptionSummary::ImageCall const>("/paint.lua", at, "probe",
                                                                        "addDrawable"));
                path.directives.append(Directives(std::move(text)));
            };
            add(other, "?flipx");
            add(line, "?replace;110=1c1d1c.2");
            return path;
        };
        auto& log = errors->messages;
        for (int line : {41, 42, 41}) {
            auto result = (*assets)->try_image(request(line, 100));
            ASSERT_TRUE(result);
            ASSERT_FALSE(*result);
        }
        auto loaded = (*assets)->image(request(43, 100));
        ASSERT_TRUE(loaded);
        for (int line : {41, 42, 43})
            EXPECT_TRUE(log.contains(std::format("addDrawable at /paint.lua:{}", line))) << log;
        EXPECT_FALSE(log.contains("paint.lua:100"));
        log.clear();
        EXPECT_EQ((*assets)->image(request(42, 101)), *loaded);
        EXPECT_TRUE(log.empty()) << log;
        EXPECT_EQ((*assets)->try_image(request(44, 101)), *loaded);
        EXPECT_TRUE(log.contains("Additional requester"));
        EXPECT_TRUE(log.contains("addDrawable at /paint.lua:44"));
        EXPECT_FALSE(log.contains("1c1d1c.2"));
    });

const GameTestRegistration MEDIA_REFERENCE_CACHE(
    "AssetsPatchReadTest", "DeferredAnimationErrorsUseCurrentReferrerNotFirstCacheUser",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        auto definitions = File::relative_to(*directory, "definitions");
        ASSERT_TRUE(
            write_patch_provider(base, {{"_metadata", R"({"name":"sheet_owner"})"},
                                        {"target.frames", R"({"frameList":{"0":[0,0,1,1]}})"}}));
        ASSERT_TRUE(write_image_patch_fixture(fixture, base, "function patch(i) return i end"));
        ASSERT_TRUE(write_patch_provider(definitions,
                                         {{"_metadata", R"({"name":"animation_owner"})"},
                                          {"sprite.animation",
                                           R"({"frames":"target.png:<index>","frameNumber":5,
                                       "animationCycle":1,"centered":false})"},
                                          {"parts.animation",
                                           R"({"animatedParts":{"stateTypes":{},"parts":{"body":{
                 "properties":{"image":"target.png:4","centered":false}}}}})"},
                                          {"third.config", R"({"icon":"target.png:4"})"}}));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetDirectories.clear();
        settings.assetSources = {base, definitions};
        settings.assetsSettings.missingImage = {};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto sprite = Animation::create(**root, "/sprite.animation");
        ASSERT_TRUE(sprite) << sprite.error().what();
        sprite->update(0.85f);
        sprite->update(0);
        auto first = [&] {
            AssetRenderScope renderer(
                AssetRenderContext{.part = asset_render_part("head", "cosmetic1", "testhat"),
                                   .type = "player",
                                   .id = -41,
                                   .master = false,
                                   .layer = {},
                                   .layerName = {}});
            return sprite->drawable(1);
        }();
        ASSERT_TRUE(first) << first.error().what();
        auto const& path = first->image_part().image;
        ASSERT_EQ(AssetPath::join(path), "/target.png:4");
        auto failed = (*assets)->image(path);
        ASSERT_FALSE(failed);
        auto const& summary = *failed.error().diagnostic_summary();
        EXPECT_EQ(summary.referrer, "/sprite.animation");
        EXPECT_TRUE(summary.referrerProvider.contains("animation_owner"));
        ASSERT_TRUE(summary.render);
        EXPECT_EQ(summary.render->id, -41);
        EXPECT_EQ(summary.render->slot, "cosmetic1");
        EXPECT_TRUE(failed.error().what().contains("Render entity: player #-41 (Slave)"));
        EXPECT_TRUE(summary.assetProvider.contains("sheet_owner"));
        EXPECT_TRUE(failed.error().what().contains("Referenced by: /sprite.animation"));

        auto animator = NetworkedAnimator::create(**root, "/parts.animation");
        ASSERT_TRUE(animator) << animator.error().what();
        auto copy = NetworkedAnimator::create(**animator);
        ASSERT_TRUE(copy);
        auto parts = [&] {
            AssetRenderScope renderer(AssetRenderContext{.part = {},
                                                         .type = "npc",
                                                         .id = 42,
                                                         .master = true,
                                                         .layer = {},
                                                         .layerName = {}});
            return (*copy)->drawables();
        }();
        ASSERT_TRUE(parts) << parts.error().what();
        ASSERT_EQ(parts->size(), 1u);
        auto const& other = parts->front().image_part().image;
        ASSERT_EQ(other, path);
        auto cached = (*assets)->try_image(other);
        ASSERT_FALSE(cached);
        EXPECT_EQ(cached.error().diagnostic_summary()->referrer, "/parts.animation");
        auto const& current = cached.error().diagnostic_summary()->render;
        ASSERT_TRUE(current);
        EXPECT_EQ(current->type, "npc");
        EXPECT_EQ(current->id, 42);
        EXPECT_EQ(current->part, "body");
        EXPECT_TRUE(current->slot.empty());

        auto config = (*assets)->read_json("/third.config:icon", [&](Json const& value) {
            return (*assets)->image(AssetPath::relative_to("/", value.string_ref()->get()));
        });
        ASSERT_FALSE(config);
        EXPECT_EQ(config.error().diagnostic_summary()->referrer, "/third.config");
        EXPECT_EQ(config.error().diagnostic_summary()->asset, "/target.png");
        EXPECT_EQ(summary.referrer, "/sprite.animation");

        auto wire = DataStreamBuffer::serialize(path);
        ASSERT_TRUE(wire);
        AssetPath received = other;
        ASSERT_TRUE(DataStreamBuffer::deserialize(received, wire->span()));
        ASSERT_EQ(received, path);
        auto bare = (*assets)->try_image(received);
        ASSERT_FALSE(bare);
        EXPECT_TRUE(bare.error().diagnostic_summary()->referrer.empty());
        EXPECT_FALSE(bare.error().diagnostic_summary()->render);
    });

const GameTestRegistration SCRIPT_IMAGE_REQUESTS(
    "AssetsPatchReadTest", "LuaImageRequestsResolveTheFailingGroupOnEachCacheHit",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        auto scripts = File::relative_to(*directory, "scripts");
        ASSERT_TRUE(
            write_patch_provider(base, {{"_metadata", R"({"name":"image_owner"})"},
                                        {"target.frames", R"({"frameList":{"0":[0,0,1,1]}})"}}));
        ASSERT_TRUE(write_image_patch_fixture(fixture, base, "function patch(i) return i end"));
        ASSERT_TRUE(write_patch_provider(scripts, {{"_metadata", R"({"name":"drawing_owner"})"},
                                                   {"entry.lua", R"(require "/helper.lua"
function draw()
  output.image("/target.png?flipx")
  coroutine.wrap(drawOverlay)()
  output.post("?flipx")
end
function frame() return root.assetImage("/target.png:4") end)"},
                                                   {"helper.lua", R"(function drawOverlay()
  local color = "1c1d1c" .. ".2"
  output.post(string.rep("?flipx", 200) .. "?replace;110=" .. color)
end)"}}));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetDirectories.clear();
        settings.assetSources = {base, scripts};
        settings.assetsSettings.missingImage = {};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets);
        AssetPath submitted;
        {
            auto lua = LuaRoot::create(**root);
            ASSERT_TRUE(lua) << lua.error().what();
            auto callbacks = lua_bindings::make_root_callbacks(**root);
            ASSERT_TRUE(callbacks);
            (*lua)->add_callbacks("root", *callbacks);
            LuaCallbacks output;
            ASSERT_TRUE(output.register_image_callback("image", [&](String path) {
                submitted = AssetPath::split(path);
            }));
            ASSERT_TRUE(output.register_image_callback("post", [&](String operation) {
                submitted.directives.append(Directives(std::move(operation)));
            }));
            (*lua)->add_callbacks("output", output);
            auto context = (*lua)->create_context("/entry.lua");
            ASSERT_TRUE(context) << context.error().what();
            auto drawn = context->invoke_path<void>("draw");
            ASSERT_TRUE(drawn) << drawn.error().what();
            auto frame = context->invoke_path<void>("frame");
            ASSERT_FALSE(frame);
            auto const& detail = *frame.error().diagnostic_summary();
            ASSERT_TRUE(detail.imageCall) << frame.error().what();
            EXPECT_EQ(detail.imageCall->source, "/entry.lua");
            EXPECT_EQ(detail.imageCall->line, 7);
            EXPECT_EQ(detail.imageCall->api, "assetImage");
            ASSERT_TRUE(detail.media);
            EXPECT_EQ(detail.media->frames, "/target.frames");
        }
        auto failure = (*assets)->image(submitted);
        ASSERT_FALSE(failure);
        auto const& detail = *failure.error().diagnostic_summary();
        EXPECT_TRUE(detail.reason.contains("1c1d1c.2"));
        ASSERT_TRUE(detail.imageCall) << failure.error().what();
        EXPECT_EQ(detail.imageCall->source, "/helper.lua");
        EXPECT_EQ(detail.imageCall->line, 3);
        EXPECT_EQ(detail.imageCall->api, "post");
        EXPECT_TRUE(detail.imageCall->provider.contains("drawing_owner"));
        EXPECT_TRUE(detail.assetProvider.contains("image_owner"));
        EXPECT_TRUE(failure.error().what().contains("Lua image call: post at /helper.lua:3"));

        AssetPath runtime("/target.png?crop=0;0;1;1");
        {
            ImageScriptScope script(detail.imageCall);
            runtime.directives.append(Directives("?crop=0;0;99;99"));
            runtime.directives.append(Directives("?invalid"));
        }
        runtime.script = submitted.script;
        auto badCrop = (*assets)->image(runtime);
        ASSERT_FALSE(badCrop);
        ASSERT_TRUE(badCrop.error().diagnostic_summary()->imageCall);
        EXPECT_EQ(badCrop.error().diagnostic_summary()->imageCall->source, "/helper.lua");

        AssetPath mask("/target.png?flipx");
        {
            ImageScriptScope script(detail.imageCall);
            mask.directives.append(Directives("?blendmult=/missing.png"));
        }
        auto missing = (*assets)->image(mask);
        ASSERT_FALSE(missing);
        ASSERT_TRUE(missing.error().diagnostic_summary()->imageCall);
        EXPECT_EQ(missing.error().diagnostic_summary()->imageCall->source, "/helper.lua");
        EXPECT_EQ(missing.error().diagnostic_summary()->asset, "/missing.png");

        // Equal cache key, but a different call site supplied the same bytes.
        AssetPath other;
        {
            ImageScriptScope script(submitted.script);
            other = AssetPath("/target.png?flipx");
            other.directives.append(
                Directives(submitted.directives.list()[1].maybe_string()->get()));
            other.directives.append(Directives(String("?flipx")));
        }
        ASSERT_EQ(other, submitted);
        auto cached = (*assets)->try_image(other);
        ASSERT_FALSE(cached);
        ASSERT_TRUE(cached.error().diagnostic_summary()->imageCall);
        EXPECT_EQ(cached.error().diagnostic_summary()->imageCall->source, "/entry.lua");
        EXPECT_EQ(detail.imageCall->source, "/helper.lua");
        auto wire = DataStreamBuffer::serialize(submitted);
        ASSERT_TRUE(wire);
        AssetPath received = submitted;
        {
            ImageScriptScope unrelated(submitted.script);
            ASSERT_TRUE(DataStreamBuffer::deserialize(received, wire->span()));
        }
        auto receivedError = (*assets)->image(received);
        ASSERT_FALSE(receivedError);
        EXPECT_FALSE(receivedError.error().diagnostic_summary()->imageCall);
        auto nativeFrame = (*assets)->try_image("/target.png:4");
        ASSERT_FALSE(nativeFrame);
        EXPECT_FALSE(nativeFrame.error().diagnostic_summary()->imageCall);
    });

const GameTestRegistration MEDIA_REFERENCE_FALLBACK(
    "AssetsPatchReadTest", "NestedConfigAndWorkerFallbacksReportTheirOwnDirectReference",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            write_image_patch_fixture(fixture, *directory, "function patch(i) return i end"));
        ASSERT_TRUE(
            write_test_assets(*directory, {{"outer.config", R"({"sound":"/missing.ogg"})"},
                                           {"inner.config", R"({"image":"/missing.png:4?flipx"})"},
                                           {"queued.config", R"({"image":"/queued.png"})"}}));
        struct Errors : PatchErrors {
            std::binary_semaphore delivered{0};
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                auto result = PatchErrors::log(message, level);
                if (message.contains("/queued.png"))
                    delivered.release();
                return result;
            }
        };
        Logger logger;
        logger.remove_stdout_sink();
        auto errors = std::make_shared<Errors>();
        logger.add_sink(errors);
        Assets::Settings settings{};
        settings.missingImage = "/target.png";
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        auto result = (*assets)->read_json("/outer.config", [&](Json const& outer) {
            auto nested = (*assets)->read_json("/inner.config", [&](Json const& inner) {
                return (*assets)->image(inner.get<String>("image").value());
            });
            EXPECT_TRUE(nested);
            EXPECT_TRUE(errors->messages.contains("Referenced by: /inner.config"));
            EXPECT_FALSE(errors->messages.contains("/outer.config"));
            return (*assets)->audio(outer.get<String>("sound").value());
        });
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().diagnostic_summary()->referrer, "/outer.config");
        errors->messages.clear();
        auto queued = (*assets)->read_json("/queued.config", [&](Json const& config) {
            AssetRenderScope renderer(AssetRenderContext{.part = {},
                                                         .type = "player",
                                                         .id = 51,
                                                         .master = false,
                                                         .layer = 0,
                                                         .layerName = {}});
            AssetRenderScope held(asset_render_part("heldItem", "alt", "probe"));
            auto engine = LuaEngine::create();
            if (!engine)
                return std::expected<void, StarException>(
                    std::unexpected(std::move(engine.error())));
            auto context = (*engine)->create_context();
            if (!context)
                return std::expected<void, StarException>(
                    std::unexpected(std::move(context.error())));
            LuaCallbacks callbacks;
            auto registered = callbacks.register_image_callback("queue", [&](String path) {
                return (*assets)->queue_images(StringList{std::move(path)});
            });
            if (!registered)
                return registered;
            if (auto set = context->set_callbacks("images", callbacks); !set)
                return set;
            if (auto loaded =
                    context->load("function submit(path) images.queue(path) end", "/worker.lua");
                !loaded)
                return loaded;
            return context->invoke_path<void>("submit", config.get<String>("image").value());
        });
        ASSERT_TRUE(queued);
        ASSERT_TRUE(errors->delivered.try_acquire_for(std::chrono::seconds(10)));
        EXPECT_TRUE(errors->messages.contains("Referenced by: /queued.config"));
        EXPECT_TRUE(errors->messages.contains("Referrer provider: asset source '"));
        EXPECT_TRUE(errors->messages.contains("Render entity: player #51 (Slave)"));
        EXPECT_TRUE(errors->messages.contains("Render layer: 0"));
        EXPECT_TRUE(errors->messages.contains("Equipment slot: alt (probe)"));
        EXPECT_TRUE(errors->messages.contains("Lua image call: queue at /worker.lua:1"));
    });

const GameTestRegistration ASSETS_LUA_PATCH_PROVIDER(
    "AssetsPatchReadTest", "LuaPatchFailureUsesExecutingProviderInsteadOfOverriddenPath",
    [](GameTest& fixture) {
        for (bool image : {false, true}) {
            for (bool syntax : {false, true}) {
                SCOPED_TRACE(image ? "image" : "json");
                SCOPED_TRACE(syntax ? "compile" : "invoke");
                auto target = File::temporary_directory(fixture.root().random());
                auto failing = File::temporary_directory(fixture.root().random());
                auto shadow = File::temporary_directory(fixture.root().random());
                ASSERT_TRUE(target);
                ASSERT_TRUE(failing);
                ASSERT_TRUE(shadow);
                auto cleanup = make_scope_exit([&] {
                    EXPECT_TRUE(File::remove_all(*target));
                    EXPECT_TRUE(File::remove_all(*failing));
                    EXPECT_TRUE(File::remove_all(*shadow));
                });
                ASSERT_TRUE(File::write_file(String(R"({"name":"diagnostic_target"})"),
                                             File::relative_to(*target, "_metadata")));
                ASSERT_TRUE(File::write_file(
                    String(
                        R"({"name":"diagnostic_failure","friendlyName":"Failing patch provider"})"),
                    File::relative_to(*failing, "_metadata")));
                ASSERT_TRUE(File::write_file(
                    String(
                        R"({"name":"diagnostic_shadow","friendlyName":"Unexecuted shadow provider"})"),
                    File::relative_to(*shadow, "_metadata")));
                String pass = "function patch(value) return value end";
                if (image) {
                    ASSERT_TRUE(write_image_patch_fixture(fixture, *target, pass));
                } else {
                    ASSERT_TRUE(write_json_patch_fixture(*target, ".patch.lua", pass));
                }
                String patchFile =
                    image ? String("target.png.patch.lua") : String("target.json.patch.lua");
                String patchPath = "/" + patchFile;
                String failure =
                    syntax ? String("function patch(value) invalid syntax end")
                           : String("function patch(value) error('provider_runtime_failure') end");
                ASSERT_TRUE(File::write_file(failure, File::relative_to(*failing, patchFile)));
                ASSERT_TRUE(File::write_file(pass, File::relative_to(*shadow, patchFile)));
                String targetPath = image ? String("/target.png") : String("/target.json");
                ASSERT_TRUE(
                    File::write_file(String("{}"), File::relative_to(*target, "caller.json")));
                ASSERT_TRUE(
                    File::write_file(image ? String("function patch(value) "
                                                    "assets.image('/target.png') return value end")
                                           : String("function patch(value) "
                                                    "assets.json('/target.json') return value end"),
                                     File::relative_to(*target, "caller.json.patch.lua")));
                Logger logger;
                Assets::Settings settings{};
                settings.workerPoolSize = 1;
                settings.assetTimeToLive = 600;
                auto assets =
                    Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                   settings, {*target, *failing, *shadow});
                ASSERT_TRUE(assets) << assets.error().what();
                auto descriptor = (*assets)->asset_descriptor(patchPath);
                ASSERT_TRUE(descriptor);
                ASSERT_TRUE(*descriptor);
                auto indexedSource = (*assets)->asset_source_path((*descriptor)->source);
                ASSERT_TRUE(indexedSource);
                EXPECT_EQ(*indexedSource, *shadow);
                auto checkFailure = [&](auto const& loaded) {
                    ASSERT_FALSE(loaded);
                    auto const& summary = loaded.error().diagnostic_summary();
                    ASSERT_TRUE(summary);
                    EXPECT_EQ(summary->kind, syntax ? ExceptionSummaryKind::PatchSyntax
                                                    : ExceptionSummaryKind::PatchRuntime);
                    EXPECT_EQ(summary->asset, targetPath.utf8());
                    if (image)
                        EXPECT_TRUE(summary->assetProvider.contains("diagnostic_target"));
                    EXPECT_EQ(summary->patch, patchPath.utf8());
                    EXPECT_NE(summary->patchProvider.find(failing->utf8()), std::string::npos);
                    EXPECT_NE(summary->patchProvider.find("diagnostic_failure"), std::string::npos);
                    EXPECT_EQ(summary->patchProvider.find(shadow->utf8()), std::string::npos);
                    if (!syntax)
                        EXPECT_NE(summary->reason.find("provider_runtime_failure"),
                                  std::string::npos);
                    std::size_t patchLocations = 0;
                    for (auto const& location : summary->locations) {
                        if (location.source == patchPath.utf8()) {
                            ++patchLocations;
                            if (!syntax)
                                EXPECT_EQ(location.line, 1);
                            EXPECT_EQ(location.provider, summary->patchProvider);
                        }
                    }
                    EXPECT_EQ(patchLocations, 1u);
                    std::string_view diagnostic = loaded.error().what();
                    EXPECT_NE(diagnostic.find(failing->utf8()), std::string_view::npos);
                    EXPECT_NE(diagnostic.find("diagnostic_failure"), std::string_view::npos);
                    EXPECT_NE(diagnostic.find("Failing patch provider"), std::string_view::npos);
                    EXPECT_NE(diagnostic.find(patchPath.utf8()), std::string_view::npos);
                    EXPECT_EQ(diagnostic.find("Unexecuted shadow provider"),
                              std::string_view::npos);
                    if (!syntax)
                        EXPECT_NE(diagnostic.find("provider_runtime_failure"),
                                  std::string_view::npos);
                };
                if (image)
                    checkFailure((*assets)->image("/target.png"));
                else
                    checkFailure((*assets)->json("/target.json"));
                // The real asset callback must carry the failing inner patch through
                // Lua's C bridge without replacing it with the outer caller's patch.
                checkFailure((*assets)->json("/caller.json"));
            }
        }
    });

const GameTestRegistration ASSETS_MISSING_RESOURCE_SUMMARY(
    "AssetsPatchReadTest", "MissingResourceKeepsUnderlyingReasonInStructuredSummary",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        Logger logger;
        auto assets = patch_test_assets(fixture, *directory, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        auto loaded = (*assets)->json("/missing-summary.json");
        ASSERT_FALSE(loaded);
        auto const& summary = loaded.error().diagnostic_summary();
        ASSERT_TRUE(summary);
        EXPECT_EQ(summary->kind, ExceptionSummaryKind::Resource);
        EXPECT_EQ(summary->asset, "/missing-summary.json");
        EXPECT_NE(summary->reason.find("/missing-summary.json"), std::string::npos);
        EXPECT_TRUE(summary->patch.empty());
        EXPECT_TRUE(summary->patchProvider.empty());
    });

const GameTestRegistration ASSETS_SOURCE_SPECIFIC_PATCH_REPLACEMENT(
    "AssetsPatchReadTest", "SourceSpecificReplacementPreservesOrderAndSameContextReads",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        auto original = File::relative_to(*directory, "original");
        auto shadow = File::relative_to(*directory, "shadow");
        auto repair = File::relative_to(*directory, "repair");
        ASSERT_TRUE(
            write_patch_provider(base, {{"preload.config", "[]"},
                                        {"target.json", R"({"trace":[]})"},
                                        {"target.json.patch",
                                         R"([{"op":"add","path":"/trace/-","value":"before"}])"}}));
        ASSERT_TRUE(write_patch_provider(
            original,
            {{"_metadata", R"({"name":"original_provider"})"},
             {"shared.patch", R"([{"op":"add","path":"/trace/-","value":"original"}])"},
             {"zz.patchlist",
              R"([{"paths":["/target.json"],"patches":["/shared.patch","/shared.patch"]}])"}}));
        ASSERT_TRUE(write_patch_provider(
            shadow,
            {{"_metadata", R"({"name":"shadow_provider"})"},
             {"shared.patch", R"([{"op":"add","path":"/trace/-","value":"shadow"}])"},
             {"later.lua", R"(function patch(data)
        assert(assets.patchReplace == nil and assets.loadScriptReplace == nil and assets.patch == nil and assets.add == nil and assets.erase == nil)
        table.insert(data.trace, "later")
        return data
      end)"},
             {"zz.patchlist",
              R"([{"paths":["/target.json"],"patches":["/shared.patch","/later.lua"]}])"}}));
        ASSERT_TRUE(write_patch_provider(
            repair,
            {{"_metadata", R"({"name":"repair_provider","scripts":{"postLoad":["/repair.lua"]}})"},
             {"repair.lua", R"(
        local original, shadow
        for path, metadata in pairs(assets.sourcePaths(true)) do
          if metadata.name == "original_provider" then original = path end
          if metadata.name == "shadow_provider" then shadow = path end
        end
        assert(original and shadow)
        local originalBytes = assets.sourceBytes(original, "/shared.patch")
        assert(originalBytes:find('"original"', 1, true))
        assert(assets.sourceBytes(shadow, "/shared.patch") == assets.bytes("/shared.patch"))
        assert(originalBytes ~= assets.bytes("/shared.patch"))
        local function trace() return table.concat(assets.json("/target.json").trace, ",") end
        local before = "before,original,original,shadow,later"
        assert(trace() == before)
        assets.add("/repaired.patch", '[{"op":"add","path":"/trace/-","value":"repaired"}]')
        assert(not assets.patchReplace("/absent.json", "/shared.patch", original, "/repaired.patch"))
        assert(not assets.patchReplace("/target.json", "/absent.patch", original, "/repaired.patch"))
        assert(not assets.patchReplace("/target.json", "/shared.patch", "unknown-provider", "/repaired.patch"))
        assert(not assets.patchReplace("/target.json", "/shared.patch", original, "/absent.patch"))
        assert(trace() == before)
        local ok, message = pcall(assets.sourceBytes, "unknown-provider", "/shared.patch")
        assert(not ok and message:find("unknown-provider", 1, true) and message:find("/shared.patch", 1, true))
        ok, message = pcall(assets.sourceBytes, original, "/../shadow/shared.patch")
        assert(not ok and message:find(original, 1, true) and message:find("/../shadow/shared.patch", 1, true))
        ok, message = pcall(assets.sourceBytes, original, "/SHARED.patch")
        assert(not ok and message:find(original, 1, true) and message:find("/SHARED.patch", 1, true))
        assert(assets.patchReplace("/target.json", "/shared.patch", original, "/repaired.patch"))
        assert(trace() == "before,repaired,repaired,shadow,later")
        assert(assets.sourceBytes(original, "/shared.patch") == originalBytes)
        assert(not assets.patchReplace("/target.json", "/shared.patch", original, "/repaired.patch"))
        assets.add("/same-context.json", assets.json("/target.json"))
      )"}}));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        settings.assetTimeToLive = 600;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {base, original, shadow, repair});
        ASSERT_TRUE(assets) << assets.error().what();
        auto expected =
            Json::parse_json(R"({"trace":["before","repaired","repaired","shadow","later"]})");
        ASSERT_TRUE(expected);
        auto observed = (*assets)->json("/same-context.json");
        ASSERT_TRUE(observed) << observed.error().what();
        EXPECT_EQ(*observed, *expected);
        auto loaded = (*assets)->json("/target.json");
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_EQ(*loaded, *expected);
    });

const GameTestRegistration ASSETS_REPLACE_PREVIOUSLY_FAILED_PATCH(
    "AssetsPatchReadTest", "SourceSpecificReplacementInvalidatesEarlierFailure",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        auto repair = File::relative_to(*directory, "repair");
        ASSERT_TRUE(
            write_patch_provider(base,
                                 {{"preload.config", "[]"},
                                  {"target.json", R"({"base":true})"},
                                  {"target.json.patch.lua",
                                   "function patch(data) error('replace_cached_failure') end"}}));
        ASSERT_TRUE(write_patch_provider(repair, {{"_metadata",
                                                   R"({"scripts":{"postLoad":["/repair.lua"]}})"},
                                                  {"repair.lua", R"(
        local original = assets.origin("/target.json.patch.lua")
        assert(not pcall(assets.json, "/target.json"))
        assets.add("/replacement.lua", "function patch(data) data.repaired = true return data end")
        assert(assets.patchReplace("/target.json", "/target.json.patch.lua", original, "/replacement.lua"))
        local data = assets.json("/target.json")
        assert(data.base and data.repaired)
        assets.add("/same-context.json", data)
      )"}}));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {base, repair});
        ASSERT_TRUE(assets) << assets.error().what();
        auto observed = (*assets)->json("/same-context.json");
        ASSERT_TRUE(observed) << observed.error().what();
        EXPECT_EQ(*observed, Json(JsonObject{{"base", true}, {"repaired", true}}));
    });

const GameTestRegistration ASSETS_REPLACEMENT_PATCH_PROVIDER(
    "AssetsPatchReadTest", "ReplacementFailureUsesHeldReplacementProvider", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        auto replacement = File::relative_to(*directory, "replacement");
        auto shadow = File::relative_to(*directory, "shadow");
        ASSERT_TRUE(write_patch_provider(base, {{"preload.config", "[]"},
                                                {"target.json", R"({"base":true})"}}));
        ASSERT_TRUE(write_patch_provider(
            replacement,
            {{"_metadata",
              R"({"name":"actual_replacement","friendlyName":"Actual replacement provider","scripts":{"onLoad":["/repair.lua"]}})"},
             {"target.json.patch.lua", "function patch(data) return data end"},
             {"replacement.lua", "function patch(data) error('actual_replacement_failure') end"},
             {"repair.lua", R"(
        local original = assets.origin("/target.json.patch.lua")
        assert(assets.patchReplace("/target.json", "/target.json.patch.lua", original, "/replacement.lua"))
      )"}}));
        ASSERT_TRUE(write_patch_provider(
            shadow,
            {{"_metadata",
              R"({"name":"unexecuted_shadow","friendlyName":"Unexecuted replacement shadow"})"},
             {"target.json.patch.lua", "function patch(data) data.shadow = true return data end"},
             {"replacement.lua", "function patch(data) return data end"}}));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {base, replacement, shadow});
        ASSERT_TRUE(assets) << assets.error().what();
        auto origin = (*assets)->asset_descriptor("/replacement.lua");
        ASSERT_TRUE(origin);
        ASSERT_TRUE(*origin);
        EXPECT_EQ((*assets)->asset_source_path((*origin)->source), std::optional<String>(shadow));
        auto loaded = (*assets)->json("/target.json");
        ASSERT_FALSE(loaded);
        auto const& summary = loaded.error().diagnostic_summary();
        ASSERT_TRUE(summary);
        EXPECT_EQ(summary->kind, ExceptionSummaryKind::PatchRuntime);
        EXPECT_EQ(summary->asset, "/target.json");
        EXPECT_EQ(summary->patch, "/replacement.lua");
        EXPECT_NE(summary->reason.find("actual_replacement_failure"), std::string::npos);
        EXPECT_NE(summary->patchProvider.find(replacement.utf8()), std::string::npos);
        EXPECT_NE(summary->patchProvider.find("actual_replacement"), std::string::npos);
        EXPECT_EQ(summary->patchProvider.find(shadow.utf8()), std::string::npos);
        std::string_view diagnostic = loaded.error().what();
        EXPECT_NE(diagnostic.find("Actual replacement provider"), std::string_view::npos);
        EXPECT_EQ(diagnostic.find("Unexecuted replacement shadow"), std::string_view::npos);
    });

const GameTestRegistration FROZEN_SHADOWED_PATCH_DELTA(
    "AssetsPatchReadTest", "HiddenPatchEditInvalidatesTargetButNotRawWinner",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        auto overlay = File::relative_to(*directory, "overlay");
        ASSERT_TRUE(write_patch_provider(base, {{"_metadata", R"({"name":"first"})"},
                                                {"preload.config", "[]"},
                                                {"target.json", "{}"},
                                                {"target.json.patch", R"({"n":1})"}}));
        ASSERT_TRUE(write_patch_provider(overlay, {{"_metadata", R"({"name":"last","priority":1})"},
                                                   {"target.json.patch", R"({"other":true})"}}));
        auto& host = fixture.root();
        auto discover = [&] {
            return Assets::create_discovered(host.logger(), host.random(), host.log_map(), {}, {},
                                             {base, overlay}, true);
        };
        auto old = discover();
        ASSERT_TRUE(old) << old.error().what();
        ASSERT_TRUE(
            File::write_file(String(R"({"n":2})"), File::relative_to(base, "target.json.patch")));
        auto current = discover();
        ASSERT_TRUE(current) << current.error().what();
        EXPECT_EQ((*old)->json("/target.json"), Json(JsonObject{{"n", 1}, {"other", true}}));
        EXPECT_EQ((*current)->json("/target.json"), Json(JsonObject{{"n", 2}, {"other", true}}));
        EXPECT_EQ((*current)->asset_source("/target.json.patch"), overlay);
        auto delta = AssetChanges::between(**old, **current, {});
        ASSERT_TRUE(delta) << delta.error().what();
        EXPECT_TRUE(delta->sources);
        ASSERT_EQ(delta->paths.size(), 1u);
        EXPECT_EQ(delta->paths.front().string(), "/target.json");
    });

const GameTestRegistration JSON_FIELD_PROVENANCE(
    "AssetsPatchReadTest", "JsonFieldFailureKeepsSelectedProviderAndCandidatePatches",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto original = File::relative_to(*directory, "original");
        auto overlay = File::relative_to(*directory, "overlay");
        ASSERT_TRUE(
            write_patch_provider(original, {{"_metadata", R"({"name":"settings_owner"})"},
                                            {"preload.config", "[]"},
                                            {"outer.json", "{}"},
                                            {"profile.json", R"({"active":{"speed":5}})"}}));
        ASSERT_TRUE(
            write_patch_provider(overlay,
                                 {{"_metadata",
                                   R"({"name":"settings_patch","friendlyName":"Settings Patch"})"},
                                  {"profile.json.patch", R"({"active":{"speed":"normal"}})"}}));
        Logger logger;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(), {},
                                     {original, overlay});
        ASSERT_TRUE(assets) << assets.error().what();
        auto patched = (*assets)->json_as<String>("/profile.json:active.speed");
        ASSERT_TRUE(patched) << patched.error().what();
        EXPECT_EQ(*patched, "normal");
        auto wrongType = (*assets)->json_as<float>("/profile.json:active.speed");
        ASSERT_FALSE(wrongType);
        EXPECT_TRUE(wrongType.error().is<JsonException>());
        EXPECT_FALSE((*assets)->json_as<String>("/profile.json:active.unknown"));

        struct Profile {
            float speed = 7;
        } profile;
        constexpr auto SCHEMA =
            json_read_schema(json_fields::read_required("speed", &Profile::speed));
        auto read = (*assets)->read_json("/outer.json", [&](Json const&) {
            return (*assets)->read_json("/profile.json:active", [&](Json const& config) {
                return SCHEMA.read_into(config, profile);
            });
        });
        ASSERT_FALSE(read);
        EXPECT_TRUE(read.error().is<JsonException>());
        auto summary = read.error().diagnostic_summary();
        ASSERT_TRUE(summary->json);
        EXPECT_EQ(summary->asset, "/profile.json:active");
        EXPECT_TRUE(summary->assetProvider.contains("settings_owner"));
        EXPECT_FALSE(summary->assetProvider.contains("settings_patch"));
        EXPECT_EQ(summary->json->path(), "speed");
        ASSERT_EQ(summary->json->patchSources.size(), 1u);
        EXPECT_TRUE(summary->json->patchSources.front().second.contains("Settings Patch"));
        EXPECT_TRUE(exception_summary(read.error()).contains("/profile.json.patch"));
        EXPECT_TRUE(read.error().what().contains("settings_owner"));
        EXPECT_EQ(profile.speed, 7);

        auto origin = (*assets)->origin("/PROFILE.JSON");
        ASSERT_TRUE(origin);
        EXPECT_EQ(origin->path, "/profile.json");
        EXPECT_FALSE((*assets)->origin("/missing.json"));
        std::weak_ptr<Assets> generation = *assets;
        assets->reset();
        EXPECT_TRUE(generation.expired());
        EXPECT_EQ(origin->provider_diagnostic(), summary->assetProvider);
    });

const GameTestRegistration ASSETS_SOURCE_BYTES_READ_FAILURE(
    "AssetsPatchReadTest", "SourceBytesReadFailureKeepsRequestedProvider", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto original = File::relative_to(*directory, "original");
        auto shadow = File::relative_to(*directory, "shadow");
        ASSERT_TRUE(write_patch_provider(
            original,
            {{"_metadata", R"({"name":"raw_original","friendlyName":"Raw original provider"})"},
             {"preload.config", "[]"},
             {"raw.txt", "original bytes"},
             {"caller.json", "{}"},
             {"caller.json.patch.lua", R"(function patch(data)
        for path, metadata in pairs(assets.sourcePaths(true)) do
          if metadata.name == "raw_original" then
            data.raw = assets.sourceBytes(path, "/raw.txt")
            return data
          end
        end
        error("missing raw provider")
      end)"}}));
        ASSERT_TRUE(
            write_patch_provider(shadow,
                                 {{"_metadata",
                                   R"({"name":"raw_shadow","friendlyName":"Raw shadow provider"})"},
                                  {"raw.txt", "shadow bytes"}}));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {original, shadow});
        ASSERT_TRUE(assets) << assets.error().what();
        auto selected = (*assets)->origin("/raw.txt");
        ASSERT_TRUE(selected);
        EXPECT_TRUE(selected->provider_diagnostic().contains("Raw shadow provider"));
        EXPECT_FALSE(selected->provider_diagnostic().contains("raw_original"));
        ASSERT_TRUE(File::remove(File::relative_to(original, "raw.txt")));
        auto loaded = (*assets)->json("/caller.json");
        ASSERT_FALSE(loaded);
        auto const& summary = loaded.error().diagnostic_summary();
        ASSERT_TRUE(summary);
        EXPECT_EQ(summary->asset, "/caller.json");
        EXPECT_NE(summary->assetProvider.find(original.utf8()), std::string::npos);
        EXPECT_NE(summary->assetProvider.find("raw_original"), std::string::npos);
        EXPECT_EQ(summary->assetProvider.find(shadow.utf8()), std::string::npos);
        std::string_view diagnostic = loaded.error().what();
        EXPECT_NE(diagnostic.find("Raw original provider"), std::string_view::npos);
        EXPECT_NE(diagnostic.find("/raw.txt"), std::string_view::npos);
        EXPECT_EQ(diagnostic.find("Raw shadow provider"), std::string_view::npos);
    });

const GameTestRegistration ASSETS_RETARGET_SOURCE_SPECIFIC_PATCH(
    "AssetsPatchReadTest", "SourceSpecificRetargetAppendsAndPreservesForeignPatches",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        auto original = File::relative_to(*directory, "original");
        auto foreign = File::relative_to(*directory, "foreign");
        auto repair = File::relative_to(*directory, "repair");
        ASSERT_TRUE(
            write_patch_provider(base,
                                 {{"preload.config", "[]"},
                                  {"old.json", R"({"weights":{"old":1},"trace":[]})"},
                                  {"new.json", R"({"weights":{"new":1},"trace":[]})"},
                                  {"old.json.patch",
                                   R"([{"op":"add","path":"/trace/-","value":"early-old"}])"},
                                  {"new.json.patch",
                                   R"([{"op":"add","path":"/trace/-","value":"early-new"}])"}}));
        ASSERT_TRUE(write_patch_provider(
            original,
            {{"_metadata", R"({"name":"retarget_original"})"},
             {"disable.patch",
              R"([{"op":"replace","path":"/weights/old","value":0},{"op":"add","path":"/trace/-","value":"original"}])"},
             {"zz.patchlist",
              R"([{"paths":["/old.json"],"patches":["/disable.patch","/disable.patch"]}])"}}));
        ASSERT_TRUE(write_patch_provider(
            foreign, {{"disable.patch", R"([{"op":"add","path":"/trace/-","value":"foreign"}])"},
                      {"zz.patchlist",
                       R"([{"paths":["/old.json","/new.json"],"patches":["/disable.patch"]}])"}}));
        ASSERT_TRUE(write_patch_provider(repair, {{"_metadata",
                                                   R"({"scripts":{"postLoad":["/retarget.lua"]}})"},
                                                  {"retarget.lua", R"(
        local original
        for path, metadata in pairs(assets.sourcePaths(true)) do
          if metadata.name == "retarget_original" then original = path end
        end
        assert(original)
        assets.add("/replacement.patch", '[{"op":"replace","path":"/weights/new","value":0},{"op":"add","path":"/trace/-","value":"repaired"}]')
        assert(not assets.patchReplace("/old.json", "/disable.patch", original, "/replacement.patch", "/missing.json"))
        local old, new = assets.json("/old.json"), assets.json("/new.json")
        assert(old.weights.old == 0 and table.concat(old.trace, ",") == "early-old,original,original,foreign")
        assert(new.weights.new == 1 and table.concat(new.trace, ",") == "early-new,foreign")
        assert(assets.patchReplace("/old.json", "/disable.patch", original, "/replacement.patch", "/new.json"))
        old, new = assets.json("/old.json"), assets.json("/new.json")
        assert(old.weights.old == 1 and table.concat(old.trace, ",") == "early-old,foreign")
        assert(new.weights.new == 0 and table.concat(new.trace, ",") == "early-new,foreign,repaired,repaired")
        assets.add("/retarget-observed.json", {old = old, new = new})
      )"}}));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {base, original, foreign, repair});
        ASSERT_TRUE(assets) << assets.error().what();
        auto expected = Json::parse_json(
            R"({"old":{"weights":{"old":1},"trace":["early-old","foreign"]},"new":{"weights":{"new":0},"trace":["early-new","foreign","repaired","repaired"]}})");
        ASSERT_TRUE(expected);
        auto observed = (*assets)->json("/retarget-observed.json");
        ASSERT_TRUE(observed) << observed.error().what();
        EXPECT_EQ(*observed, *expected);
        auto old = (*assets)->json("/old.json");
        auto replacement = (*assets)->json("/new.json");
        ASSERT_TRUE(old);
        ASSERT_TRUE(replacement);
        auto expectedOld = expected->get("old");
        auto expectedNew = expected->get("new");
        ASSERT_TRUE(expectedOld);
        ASSERT_TRUE(expectedNew);
        EXPECT_EQ(*old, *expectedOld);
        EXPECT_EQ(*replacement, *expectedNew);
    });

const GameTestRegistration ASSETS_LOAD_SCRIPT_REPLACEMENT(
    "AssetsPatchReadTest", "LoadScriptReplacementPreservesDeclarationsAndProviderIsolation",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto original = File::relative_to(*directory, "original");
        auto shadow = File::relative_to(*directory, "shadow");
        auto repair = File::relative_to(*directory, "repair");
        ASSERT_TRUE(write_patch_provider(
            original,
            {{"_metadata",
              R"({"name":"load_original","scripts":{"onLoad":["/already.lua"],"postLoad":["/first.lua","/shared-load.lua","/last.lua"]}})"},
             {"preload.config", "[]"},
             {"already.lua", "assets.add('/already.json', {executed = true})"},
             {"first.lua", "loadOrder = 'before'"},
             {"shared-load.lua", "loadOrder = loadOrder .. ',original'"},
             {"last.lua", "assets.add('/load-observed.json', {trace = loadOrder .. ',after'})"},
             {"ordinary.lua", "error('ordinary game script must remain ordinary')"},
             {"replacement.lua",
              "error('indexed replacement must not run instead of newFiles')"}}));
        ASSERT_TRUE(write_patch_provider(
            shadow,
            {{"_metadata", R"({"name":"load_shadow","scripts":{"postLoad":["/shared-load.lua"]}})"},
             {"shared-load.lua", "assets.add('/shadow-load.json', {executed = true})"}}));
        ASSERT_TRUE(write_patch_provider(
            repair,
            {{"_metadata",
              R"({"name":"load_repair","scripts":{"onLoad":["/setup.lua"],"postLoad":["/check.lua"]}})"},
             {"setup.lua", R"(
        local original
        for path, metadata in pairs(assets.sourcePaths(true)) do
          if metadata.name == "load_original" then original = path end
        end
        assert(original)
        assets.add("/replacement.lua", "loadOrder = loadOrder .. ',repaired'")
        local own = assets.origin("/setup.lua")
        assert(not assets.loadScriptReplace(own, "/setup.lua", "/replacement.lua"))
        assert(not assets.loadScriptReplace(original, "/already.lua", "/replacement.lua"))
        assert(not assets.loadScriptReplace("unknown-source", "/shared-load.lua", "/replacement.lua"))
        assert(not assets.loadScriptReplace(original, "/ordinary.lua", "/replacement.lua"))
        assert(not assets.loadScriptReplace(original, "/../shared-load.lua", "/replacement.lua"))
        assert(assets.loadScriptReplace(original, "/shared-load.lua", "/replacement.lua"))
        assert(not assets.loadScriptReplace(original, "/shared-load.lua", "/missing.lua"))
        assets.add("/setup-observed.json", {registered = true})
      )"},
             {"check.lua", R"lua(
        local original
        for path, metadata in pairs(assets.sourcePaths(true)) do
          if metadata.name == "load_original" then original = path end
        end
        assert(not assets.loadScriptReplace(original, "/shared-load.lua", "/replacement.lua"))
        assert(assets.sourceBytes(original, "/shared-load.lua") == "loadOrder = loadOrder .. ',original'")
        assert(assets.bytes("/shared-load.lua") == "assets.add('/shadow-load.json', {executed = true})")
        assets.add("/check-observed.json", {unchanged = true})
      )lua"}}));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {original, shadow, repair});
        ASSERT_TRUE(assets) << assets.error().what();
        auto observed = (*assets)->json("/load-observed.json");
        ASSERT_TRUE(observed) << observed.error().what();
        EXPECT_EQ(*observed, Json(JsonObject{{"trace", "before,repaired,after"}}));
        for (String const& path :
             {String("/already.json"), String("/shadow-load.json"), String("/setup-observed.json"),
              String("/check-observed.json")}) {
            auto loaded = (*assets)->json(path);
            ASSERT_TRUE(loaded) << loaded.error().what();
        }
        auto ordinary = (*assets)->bytes("/ordinary.lua");
        ASSERT_TRUE(ordinary);
        EXPECT_EQ(String(std::string_view((*ordinary)->begin(), (*ordinary)->end())),
                  "error('ordinary game script must remain ordinary')");
    });

const GameTestRegistration ASSETS_LOAD_SCRIPT_REPLACEMENT_PROVIDER(
    "AssetsPatchReadTest", "LoadScriptReplacementFailureUsesHeldProviderAndKeepsFailurePolicy",
    [](GameTest& fixture) {
        for (bool syntax : {false, true}) {
            SCOPED_TRACE(syntax ? "compile" : "invoke");
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            auto original = File::relative_to(*directory, "original");
            auto replacement = File::relative_to(*directory, "replacement");
            auto shadow = File::relative_to(*directory, "shadow");
            ASSERT_TRUE(write_patch_provider(
                original,
                {{"_metadata",
                  R"({"name":"load_target","scripts":{"postLoad":["/shared-load.lua","/skipped.lua"]}})"},
                 {"preload.config", "[]"},
                 {"shared-load.lua", "assets.add('/unexecuted-original.json', {})"},
                 {"skipped.lua", "assets.add('/skipped.json', {})"}}));
            ASSERT_TRUE(write_patch_provider(
                replacement,
                {{"_metadata",
                  R"({"name":"actual_load_replacement","friendlyName":"Actual load replacement provider","scripts":{"onLoad":["/setup.lua"],"postLoad":["/check-skipped.lua"]}})"},
                 {"replacement.lua", syntax ? String("this is invalid Lua syntax")
                                            : String("error('held_load_replacement_failure')")},
                 {"setup.lua", R"(
          local original = assets.origin("/shared-load.lua")
          assert(assets.loadScriptReplace(original, "/shared-load.lua", "/replacement.lua"))
          assets.add("/setup-observed.json", {registered = true})
        )"},
                 {"check-skipped.lua", R"(
          local original
          for path, metadata in pairs(assets.sourcePaths(true)) do
            if metadata.name == "load_target" then original = path end
          end
          assert(not assets.loadScriptReplace(original, "/skipped.lua", "/replacement.lua"))
          assets.add("/skipped-check.json", {closed = true})
        )"}}));
            ASSERT_TRUE(write_patch_provider(
                shadow,
                {{"_metadata",
                  R"({"name":"unexecuted_load_shadow","friendlyName":"Unexecuted load replacement shadow","scripts":{"postLoad":["/shared-load.lua"]}})"},
                 {"shared-load.lua", "assets.add('/shadow-load.json', {executed = true})"},
                 {"replacement.lua", "error('wrong_shadow_load_failure')"}}));
            Logger logger;
            logger.remove_stdout_sink();
            auto errors = std::make_shared<PatchErrors>();
            logger.add_sink(errors);
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                         settings, {original, replacement, shadow});
            ASSERT_TRUE(assets) << assets.error().what();
            EXPECT_NE(errors->messages.find("/replacement.lua"), std::string::npos);
            EXPECT_NE(errors->messages.find("Actual load replacement provider"), std::string::npos);
            EXPECT_NE(errors->messages.find(replacement.utf8()), std::string::npos);
            EXPECT_EQ(errors->messages.find("Unexecuted load replacement shadow"),
                      std::string::npos);
            EXPECT_EQ(errors->messages.find("wrong_shadow_load_failure"), std::string::npos);
            if (!syntax)
                EXPECT_NE(errors->messages.find("held_load_replacement_failure"),
                          std::string::npos);
            for (String const& path :
                 {String("/unexecuted-original.json"), String("/skipped.json")}) {
                auto exists = (*assets)->asset_exists(path);
                ASSERT_TRUE(exists);
                EXPECT_FALSE(*exists);
            }
            for (String const& path :
                 {String("/setup-observed.json"), String("/skipped-check.json"),
                  String("/shadow-load.json")}) {
                auto loaded = (*assets)->json(path);
                ASSERT_TRUE(loaded) << loaded.error().what();
            }
        }
    });

const GameTestRegistration ASSETS_PACKED_SOURCE_BYTES(
    "AssetsPatchReadTest", "SourceBytesPreservesExactPackedMembershipAndRawBinary",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto original = File::relative_to(*directory, "original");
        auto shadow = File::relative_to(*directory, "shadow");
        auto packed = File::relative_to(*directory, "original.pak");
        ASSERT_TRUE(write_patch_provider(original, {{"_metadata", R"({"name":"packed_original"})"},
                                                    {"preload.config", "[]"},
                                                    {"CaseSensitive.txt",
                                                     String(std::string_view("one\0two", 7))}}));
        ASSERT_TRUE(
            write_patch_provider(shadow,
                                 {{"_metadata", R"({"scripts":{"postLoad":["/read-packed.lua"]}})"},
                                  {"CaseSensitive.txt", "shadow"},
                                  {"read-packed.lua", R"(
        local original
        for path, metadata in pairs(assets.sourcePaths(true)) do
          if metadata.name == "packed_original" then original = path end
        end
        assert(original)
        local raw = assets.sourceBytes(original, "/CaseSensitive.txt")
        assert(raw == "one\0two" and #raw == 7)
        assert(assets.bytes("/CaseSensitive.txt") == "shadow")
        for _, path in ipairs({"/casesensitive.txt", "/_metadata", "/../original/CaseSensitive.txt"}) do
          local ok, message = pcall(assets.sourceBytes, original, path)
          assert(not ok and message:find(original, 1, true) and message:find(path, 1, true))
        end
        assets.add("/packed-observed.json", {length = #raw, exact = true})
      )"}}));
        Logger logger;
        auto source = DirectoryAssetSource::create(logger, original);
        ASSERT_TRUE(source) << source.error().what();
        auto built = PackedAssetSource::build(**source, packed, {}, {});
        ASSERT_TRUE(built) << built.error().what();
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {packed, shadow});
        ASSERT_TRUE(assets) << assets.error().what();
        auto observed = (*assets)->json("/packed-observed.json");
        ASSERT_TRUE(observed) << observed.error().what();
        EXPECT_EQ(*observed, Json(JsonObject{{"length", 7}, {"exact", true}}));
    });

const GameTestRegistration GUARDED_COLLECTION_REPAIRS(
    "AssetsPatchReadTest", "CollectionRepairsKeepUnknownContentAndRejectPartialEdits",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto known = File::relative_to(*directory, "known");
        auto future = File::relative_to(*directory, "future");
        auto foreign = File::relative_to(*directory, "foreign");
        auto base = File::relative_to(*directory, "base");
        auto repair = File::relative_to(*directory, "repair");
        ASSERT_TRUE(
            write_patch_provider(known, {{"_metadata", R"({"name":"fixture_known","version":"1"})"},
                                         {"preload.config", "[]"},
                                         {"accepted.json", "{\r\n\"value\":1\r\n}"},
                                         {"changed.json", "{\n\"value\":3\n}"},
                                         {"partial.json", "{\n\"value\":1\n}"},
                                         {"too-many.json", "{\n\"value\":1\n}"},
                                         {"shadow.json", "{\n\"value\":1\n}"},
                                         {"guarded.json", "{\n\"value\":1\n}"},
                                         {"last.json", "{\n\"value\":1\n}"}}));
        ASSERT_TRUE(write_patch_provider(base, {{"_metadata",
                                                 R"({"name":"asterbound_base","version":"next"})"},
                                                {"layout.json", "{\n\"value\":1\n}"},
                                                {"custom.json", "{\n\"value\":3\n}"}}));
        ASSERT_TRUE(write_patch_provider(future, {{"_metadata",
                                                   R"({"name":"fixture_future","version":"2"})"},
                                                  {"future.json", "{\n\"value\":1\n}"}}));
        ASSERT_TRUE(write_patch_provider(foreign, {{"_metadata",
                                                    R"({"name":"fixture_foreign","version":"1"})"},
                                                   {"foreign.json", "{\n\"value\":1\n}"},
                                                   {"shadow.json", "{\n\"value\":1\n}"}}));
        auto bundled = fixture.root().assets();
        ASSERT_TRUE(bundled);
        auto common = (*bundled)->bytes("/scripts/asterbound/compat/common.lua");
        auto loader = (*bundled)->bytes("/scripts/asterbound/compat/collection.lua");
        ASSERT_TRUE(common && loader);
        ASSERT_TRUE(
            write_patch_provider(repair,
                                 {{"_metadata",
                                   R"({"scripts":{"onLoad":["/common.lua","/repair.lua"]}})"},
                                  {"common.lua",
                                   String(std::string_view((*common)->begin(), (*common)->end()))},
                                  {"repair.lua", String(std::string_view((*loader)->begin(),
                                                                         (*loader)->end()))}}));
        for (std::string_view component :
             {"scripts", "scripts/asterbound", "scripts/asterbound/compat"})
            ASSERT_TRUE(File::create_directory(File::relative_to(repair, component)));
        std::string original = "{\n\"value\":1\n}";
        std::uint64_t hash = 0xcbf29ce484222325ULL;
        for (unsigned char byte : original)
            hash = (hash ^ byte) * 0x100000001b3ULL;
        auto makeRule = [&](String path, String name) {
            return JsonObject{{"path", std::move(path)},
                              {"name", std::move(name)},
                              {"version", "1"},
                              {"size", original.size()},
                              {"hash", Star::format("{:016x}", hash)},
                              {"edits", JsonArray{JsonObject{{"before", "\"value\":1"},
                                                             {"after", "\"value\":2"},
                                                             {"count", 1}}}}};
        };
        JsonArray rules{makeRule("/accepted.json", "fixture_known"),
                        makeRule("/changed.json", "fixture_known"),
                        makeRule("/future.json", "fixture_future"),
                        makeRule("/foreign.json", "fixture_known"),
                        makeRule("/shadow.json", "fixture_known")};
        auto excess = makeRule("/too-many.json", "fixture_known");
        excess["edits"] = JsonArray{JsonObject{{"before", "\n"}, {"after", " "}, {"count", 1}}};
        rules.push_back(std::move(excess));
        auto layoutGuard = [&](String path) {
            return JsonObject{{"path", path},
                              {"name", "asterbound_base"},
                              {"size", original.size()},
                              {"hash", Star::format("{:016x}", hash)}};
        };
        auto guarded = makeRule("/guarded.json", "fixture_known");
        guarded["guards"] = JsonArray{layoutGuard("/custom.json")};
        rules.push_back(std::move(guarded));
        auto partial = makeRule("/partial.json", "fixture_known");
        partial["edits"] =
            JsonArray{JsonObject{{"before", "\"value\":1"}, {"after", "\"value\":2"}, {"count", 1}},
                      JsonObject{{"before", "absent second edit"},
                                 {"after", "never published"},
                                 {"count", 1}}};
        rules.push_back(std::move(partial));
        auto ruleText = Json(std::move(rules)).repr();
        ASSERT_TRUE(ruleText);
        ASSERT_TRUE(
            File::write_file(*ruleText, File::relative_to(repair, "scripts/asterbound/compat/"
                                                                  "collection_runtime.config")));
        // The absent provider has no payload. Reading it would abort the
        // script group after publishing the first repair but before the last.
        ASSERT_TRUE(
            File::write_file(String(R"([{"group":"runtime","providers":["fixture_known"]},
                       {"group":"absent","providers":["fixture_missing"]},
                       {"group":"durations","providers":["fixture_future","fixture_known"]}])"),
                             File::relative_to(repair,
                                               "scripts/asterbound/compat/collection.config")));
        auto last = makeRule("/last.json", "fixture_known");
        last["guards"] = JsonArray{layoutGuard("/layout.json")};
        last["edits"] = JsonArray{JsonObject{{"before", "\n"}, {"after", "// %\n"}, {"count", 2}}};
        auto finalRules = Json(JsonArray{std::move(last)}).repr();
        ASSERT_TRUE(finalRules);
        ASSERT_TRUE(File::write_file(*finalRules,
                                     File::relative_to(repair, "scripts/asterbound/compat/"
                                                               "collection_durations.config")));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {known, future, foreign, base, repair});
        ASSERT_TRUE(assets) << assets.error().what();
        auto accepted = (*assets)->json("/accepted.json");
        ASSERT_TRUE(accepted);
        EXPECT_EQ(*accepted, Json(JsonObject{{"value", 2}}));
        auto futureAsset = (*assets)->json("/future.json");
        ASSERT_TRUE(futureAsset);
        EXPECT_EQ(*futureAsset, Json(JsonObject{{"value", 2}}));
        for (std::string_view path : {"/changed.json", "/foreign.json", "/partial.json",
                                      "/shadow.json", "/guarded.json"}) {
            auto loaded = (*assets)->json(path);
            ASSERT_TRUE(loaded);
            EXPECT_EQ(*loaded, Json(JsonObject{{"value", path == "/changed.json" ? 3 : 1}}));
        }
        auto bytes = (*assets)->bytes("/accepted.json");
        ASSERT_TRUE(bytes);
        EXPECT_EQ(String(std::string_view((*bytes)->begin(), (*bytes)->end())),
                  "{\r\n\"value\":2\r\n}");
        auto excessBytes = (*assets)->bytes("/too-many.json");
        ASSERT_TRUE(excessBytes);
        EXPECT_EQ(std::string_view((*excessBytes)->begin(), (*excessBytes)->end()), original);
        auto finalBytes = (*assets)->bytes("/last.json");
        ASSERT_TRUE(finalBytes);
        EXPECT_EQ(std::string_view((*finalBytes)->begin(), (*finalBytes)->end()),
                  "{// %\n\"value\":1// %\n}");
    });

const GameTestRegistration STAGED_PATCH_RESULTS(
    "AssetsPatchReadTest", "StagedPatchesKeepTargetBytesAndImageResults", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto base = File::relative_to(*directory, "base");
        ASSERT_TRUE(
            write_patch_provider(base,
                                 {{"preload.config", "[]"},
                                  {"_metadata", R"({"scripts":{"onLoad":["/setup.lua"]}})"},
                                  {"crop.lua",
                                   "function patch(image) return image:subImage({0,0},{1,1}) end"},
                                  {"paint.lua", "function patch(image) image:copyInto({0,0}, "
                                                "image:subImage({1,0},{1,1})) end"},
                                  {"setup.lua", R"lua(
                assets.add("/invalid.json", "{")
                assert(not assets.patch("/invalid.json", "/missing.patch"))
                assets.add("/self.json", '{"same":true}')
                assert(assets.patch("/self.json", "/self.json"))
                assets.add("/change", '{"changed":true}')
                for _, n in ipairs({8, 65536}) do
                    local path = "/text" .. n .. ".json"
                    assets.add(path, '{"payload":"' .. string.rep("a", n) .. '"}')
                    assert(assets.patch(path, "/change"))
                end
                assets.add("/staged.png", assets.image("/base.png"))
                assert(assets.patch("/staged.png", "/paint.lua"))
                assert(assets.patch("/staged.png", "/crop.lua"))
            )lua"}}));
        Image original(256, 256, PixelFormat::RGBA32);
        ASSERT_TRUE(original.set(0, 0, Vec4B{255, 0, 0, 255}));
        ASSERT_TRUE(original.set(1, 0, Vec4B{0, 0, 255, 255}));
        Buffer buffer;
        ASSERT_TRUE(original.write_png(fixture.root().logger(), buffer));
        ASSERT_TRUE(File::write_file(buffer.take_data(), File::relative_to(base, "base.png")));
        Logger logger;
        auto assets = patch_test_assets(fixture, base, logger);
        ASSERT_TRUE(assets) << assets.error().what();
        EXPECT_EQ((*assets)->json("/self.json"), Json(JsonObject{{"same", true}}));
        for (auto n : {8, 65536}) {
            auto result = (*assets)->json(Star::format("/text{}.json", n));
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(result->get<bool>("changed"), true);
            EXPECT_EQ(result->get<String>("payload"), String(std::string(n, 'a')));
        }
        auto result = (*assets)->image("/staged.png");
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ((*result)->size(), Vec2U(1, 1));
        EXPECT_EQ((*result)->get(0, 0), (Vec4B{0, 0, 255, 255}));
    });
