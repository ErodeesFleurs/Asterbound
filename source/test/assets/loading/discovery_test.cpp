import star.json;
import star.json_extra;
import star.ordered_map;
import star.bi_map;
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
import star.asset_changes;
import star.content_runtime;
import star.asset_source;
import star.directory_asset_source;
import star.memory_asset_source;
import star.packed_asset_source;
import star.data_stream_devices;
import star.data_stream_extra;
import star.buffer;
import star.image;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.set;
import star.algorithm;

#include "gtest/gtest.h"

import star.test_assets;

using namespace Star;

const GameTestRegistration ASSETS_ALL("AssetsTest", "All", [](GameTest&) {
    EXPECT_EQ(AssetPath::remove_directives("/foo/bar/baz??::?:??:asdfasdf??D?"), "/foo/bar/baz");
    EXPECT_EQ(AssetPath::directory("/foo/bar/baz"), "/foo/bar/");
    EXPECT_EQ(AssetPath::directory("foo/bar/baz"), "foo/bar/");
    EXPECT_EQ(AssetPath::directory("foo"), "");
    EXPECT_EQ(AssetPath::directory("/foo"), "/");
    EXPECT_EQ(AssetPath::filename(""), "");
    EXPECT_EQ(AssetPath::filename("foo"), "foo");
    EXPECT_EQ(AssetPath::filename("/foo"), "foo");
    EXPECT_EQ(AssetPath::filename("/foo/"), "");
    EXPECT_EQ(AssetPath::filename("/foo/bar"), "bar");

    EXPECT_EQ(AssetPath::relative_to("/foo/bar/baz:baf?whoa?there", "thing:sub?directive"),
              "/foo/bar/thing:sub?directive");
});

static_assert(asset_path_range<StringList> && asset_path_range<CaseInsensitiveStringSet>);
static_assert(asset_path_range<std::array<String, 2>> && !asset_path_range<std::vector<int>>);

const GameTestRegistration
    ASSETS_ATOMIC_BATCH_QUEUES("AssetsTest", "AtomicBatchQueues", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        // Zero workers: every published ID remains observable, including partial batches.
        auto created = Assets::create(fixture.root().logger(), fixture.root().random(),
                                      fixture.root().log_map(), Assets::Settings{}, {*directory});
        ASSERT_TRUE(created) << created.error().what();
        auto& assets = **created;
        ASSERT_TRUE(assets.queue_jsons(StringList{"/one.json:first", "/one.json:second"}));
        ASSERT_TRUE(assets.queue_images(
            std::array<String, 2>{"/tile.png:frame?flipx", "/tile.png:frame?flipx"}));
        auto audio = CaseInsensitiveString::create("/sound.ogg");
        ASSERT_TRUE(audio);
        ASSERT_TRUE(assets.queue_audios(CaseInsensitiveStringSet{*audio}));
        List<Assets::AssetId> expected{{Assets::AssetType::Json, "/one.json"},
                                       {Assets::AssetType::Image, "/tile.png:frame?flipx"},
                                       {Assets::AssetType::Audio, "/sound.ogg"}};
        ASSERT_EQ(AssetWorkerTestAccess::queued_ids(assets), expected);

        EXPECT_FALSE(assets.queue_jsons(StringList{"/two.json", "/three.json?flipx"}));
        EXPECT_FALSE(assets.queue_images(StringList{"/two.png", "relative.png"}));
        EXPECT_FALSE(assets.queue_audios(StringList{"/two.ogg", "/bad.ogg:sub"}));
        auto good = CaseInsensitiveString::create("/two.ogg");
        auto bad = CaseInsensitiveString::create("/bad.ogg?flipx");
        ASSERT_TRUE(good);
        ASSERT_TRUE(bad);
        EXPECT_FALSE(assets.queue_audios(CaseInsensitiveStringSet{*good, *bad}));
        EXPECT_FALSE(assets.queue_audios(std::array{*good, *bad}));
        EXPECT_EQ(AssetWorkerTestAccess::queued_ids(assets), expected);
    });

const GameTestRegistration DISCOVERY_MIXED_ORDER_AND_DIGEST(
    "AssetsTest", "DiscoveryMixedOrderAndDigest", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto mods = File::relative_to(*directory, "mods");
        auto packInput = File::relative_to(*directory, "pack-input");
        auto packed = File::relative_to(mods, "z-archive.pak");
        auto shadowed = File::relative_to(mods, "common-first");
        auto lower = File::relative_to(mods, "common-lower");
        auto other = File::relative_to(mods, "a-other");
        auto driver = File::relative_to(*directory, "driver");
        auto common = File::relative_to(*directory, "common-manual");
        for (auto const& path : {mods, packInput, shadowed, lower, other, driver, common})
            ASSERT_TRUE(File::create_directory(path));

        ASSERT_TRUE(File::write_file(String(R"({"name":"Zulu","priority":10,"version":2})"),
                                     File::relative_to(packInput, ".metadata")));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(packInput, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"origin":"pak"})"),
                                     File::relative_to(packInput, "overlay.json")));
        ASSERT_TRUE(File::write_file(String("1"), File::relative_to(packInput, "ignored.json")));
        auto packSource = DirectoryAssetSource::create(fixture.root().logger(), packInput);
        ASSERT_TRUE(packSource) << packSource.error().what();
        ASSERT_TRUE(PackedAssetSource::build(**packSource, packed));

        ASSERT_TRUE(File::write_file(String(R"({"name":"Common","priority":20})"),
                                     File::relative_to(shadowed, "_metadata")));
        ASSERT_TRUE(File::write_file(String("0"), File::relative_to(shadowed, "shadowed.json")));
        ASSERT_TRUE(File::write_file(String(R"({"name":"Common","priority":19})"),
                                     File::relative_to(lower, "_metadata")));
        ASSERT_TRUE(File::write_file(String("0"), File::relative_to(lower, "lower.json")));
        ASSERT_TRUE(
            File::write_file(String(R"({"name":"Common","priority":20,"version":"manual"})"),
                             File::relative_to(common, "_metadata")));
        ASSERT_TRUE(File::write_file(String(R"({"common":true})"),
                                     File::relative_to(common, "overlay.json.patch")));
        ASSERT_TRUE(File::write_file(String("2"), File::relative_to(common, "IGNORED.json")));
        ASSERT_TRUE(File::write_file(
            String(
                R"({"name":"A-driver","priority":-5,"includes":["Zulu","missing-optional"],"requires":["Common"]})"),
            File::relative_to(driver, "_metadata")));
        ASSERT_TRUE(File::write_file(String(R"({"driver":true})"),
                                     File::relative_to(driver, "overlay.json.patch")));
        ASSERT_TRUE(
            File::write_file(String(R"({"name":"B-other","priority":-5,"scripts":{"onLoad":[]}})"),
                             File::relative_to(other, "_metadata")));
        ASSERT_TRUE(File::write_file(String("3"), File::relative_to(other, "other.json")));

        auto& host = fixture.root();
        Assets::Settings settings{};
        settings.pathIgnore = {"^/Ignored\\.json$"};
        auto rootSettings = fixture.root_settings();
        rootSettings.assetsSettings = settings;
        rootSettings.assetDirectories = {mods};
        rootSettings.assetSources = {driver, common};
        rootSettings.storageDirectory = File::relative_to(*directory, "storage");
        rootSettings.logDirectory = {};
        rootSettings.logFile = {};
        rootSettings.runtimeConfigFile = {};
        rootSettings.includeUGC = false;
        auto root = Root::create(std::move(rootSettings));
        ASSERT_TRUE(root) << root.error().what();
        auto discovered = (*root)->assets();
        ASSERT_TRUE(discovered) << discovered.error().what();
        StringList expected{packed, common, driver, other};
        EXPECT_EQ((*discovered)->asset_sources(), expected);
        auto direct =
            Assets::create(host.logger(), host.random(), host.log_map(), settings, expected);
        ASSERT_TRUE(direct) << direct.error().what();
        EXPECT_EQ((*discovered)->digest(), (*direct)->digest());
        EXPECT_EQ(AssetWorkerTestAccess::reader_digest(**discovered), (*direct)->digest());
        EXPECT_EQ((*discovered)->asset_source("/ignored.json"), packed);
        EXPECT_EQ((*discovered)->asset_exists("/shadowed.json"), false);
        EXPECT_EQ((*discovered)->asset_exists("/lower.json"), false);
        EXPECT_EQ((*discovered)->json("/overlay.json"),
                  Json(JsonObject{{"origin", "pak"}, {"common", true}, {"driver", true}}));
        EXPECT_EQ((*discovered)->asset_source_metadata(common),
                  (JsonObject{{"name", "Common"}, {"priority", 20}, {"version", "manual"}}));
    });

const GameTestRegistration FROZEN_INCREMENTAL_INDEX(
    "AssetsTest", "FrozenIncrementalBlobReuseAndOverrides", [](GameTest& fixture) {
        auto& host = fixture.root();
        auto temp = File::temporary_directory(host.random());
        ASSERT_TRUE(temp);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*temp)); });
        auto root = File::full_path(*temp);
        ASSERT_TRUE(root);
        auto base = File::relative_to(*root, "base");
        auto extra = File::relative_to(*root, "extra");
        ASSERT_TRUE(File::create_directory(base));
        ASSERT_TRUE(File::create_directory(extra));
        auto value = File::relative_to(base, "value.json");
        auto copy = File::relative_to(base, "copy");
        auto overlay = File::relative_to(extra, "value.json");
        auto added = File::relative_to(extra, "added");
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(base, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"v":1})"), value));
        ASSERT_TRUE(File::copy(value, copy));
        ASSERT_TRUE(File::write_file(String("keep"), File::relative_to(extra, "anchor")));
        Assets::Settings settings{};
        settings.budget.rawBytes = 0;
        auto discover = [&](std::shared_ptr<Assets const> previous = {},
                            std::optional<StringList> dirty = {}) {
            return Assets::create_discovered(host.logger(), host.random(), host.log_map(), settings,
                                             {*root}, {}, true, std::move(previous),
                                             std::move(dirty));
        };
        auto before = discover();
        ASSERT_TRUE(before) << before.error().what();
        auto source = (*before)->asset_descriptor("/value.json");
        ASSERT_TRUE(source && *source);
        auto blob = (**source).source->blob("/value.json");
        ASSERT_TRUE(blob);
        EXPECT_EQ(blob, (**source).source->blob("/copy"));
        EXPECT_EQ((*before)->index_stats().rawBytes, 2u + 7u + 4u);
        EXPECT_EQ((*before)->index_size(), 4u);
        auto anchor = (*before)->asset_descriptor("/anchor");
        ASSERT_TRUE(anchor && *anchor);

        std::error_code ec;
        auto stamp = std::filesystem::last_write_time(fs_path(value), ec);
        ASSERT_FALSE(ec) << ec.message();
        ASSERT_TRUE(File::write_file(String(R"({"v":2})"), value));
        std::filesystem::last_write_time(fs_path(value), stamp, ec);
        ASSERT_FALSE(ec) << ec.message();
        auto changed = discover(*before, StringList{value, value});
        ASSERT_TRUE(changed) << changed.error().what();
        auto reused = (*changed)->asset_descriptor("/anchor");
        ASSERT_TRUE(reused && *reused);
        EXPECT_EQ((**anchor).source, (**reused).source);
        auto stats = (*changed)->index_stats();
        EXPECT_EQ(stats.filesRead, 1u);
        EXPECT_EQ(stats.bytesRead, 7u);
        EXPECT_EQ(stats.reusedProviders, 1u);
        EXPECT_EQ(stats.scannedDirectories, 0u);
        EXPECT_EQ(stats.reusedBytes, 2u + 7u + 4u);
        EXPECT_EQ(stats.rawBytes, 2u + 7u + 7u + 4u);
        EXPECT_EQ((*changed)->shared_raw_bytes(**before), 2u + 7u + 4u);
        EXPECT_EQ((*changed)->digest(), (*before)->digest());
        EXPECT_EQ((*changed)->json("/value.json:v"), Json(2));
        EXPECT_EQ((*before)->json("/value.json:v"), Json(1));
        auto delta = AssetChanges::between(**before, **changed, {});
        ASSERT_TRUE(delta);
        ASSERT_EQ(delta->paths.size(), 1u);
        EXPECT_EQ(delta->paths.front().string(), "/value.json");
        EXPECT_TRUE(delta->membership.empty());
        auto hinted = AssetChanges::between(**before, **changed,
                                            {"/VALUE.JSON:v", "/value.json", "/other?flipx",
                                             "/Other:selector"});
        ASSERT_TRUE(hinted);
        ASSERT_EQ(hinted->paths.size(), 2u);
        EXPECT_EQ(hinted->paths.front().string(), "/value.json");
        EXPECT_TRUE(CaseInsensitiveStringCompare{}(hinted->paths.back(),
                                                   *CaseInsensitiveString::create("/other")));

        // Identical bytes in an overriding provider change origin, not content.
        ASSERT_TRUE(File::copy(value, overlay));
        auto overridden = discover(*changed, StringList{overlay});
        ASSERT_TRUE(overridden) << overridden.error().what();
        auto a = (*changed)->fingerprint("/value.json");
        auto b = (*overridden)->fingerprint("/VALUE.JSON");
        ASSERT_TRUE(a && *a && b && *b);
        EXPECT_EQ((**a).primary.provider, base);
        EXPECT_EQ((**b).primary.provider, extra);
        EXPECT_EQ((**a).primary.payload, (**b).primary.payload);
        EXPECT_EQ((**b).primary.size, 7u);
        EXPECT_EQ((*overridden)->index_stats().rawBytes, stats.rawBytes);
        auto winners = AssetChanges::between(**changed, **overridden, {});
        ASSERT_TRUE(winners);
        ASSERT_EQ(winners->paths.size(), 1u);
        EXPECT_EQ(winners->paths.front().string(), "/value.json");
        EXPECT_TRUE(winners->membership.empty());
        EXPECT_EQ((*overridden)->digest(), (*changed)->digest());

        ASSERT_TRUE(File::remove(overlay));
        ASSERT_TRUE(File::remove(copy));
        ASSERT_TRUE(File::write_file(String("new"), added));
        auto removed = discover(*overridden, StringList{overlay, copy, added});
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_EQ((*removed)->index_stats().filesRead, 1u);
        EXPECT_EQ((*removed)->index_stats().scannedDirectories, 0u);
        EXPECT_EQ((*removed)->asset_source("/value.json"), base);
        EXPECT_EQ((*removed)->asset_exists("/copy"), false);
        EXPECT_EQ((*removed)->asset_exists("/added"), true);
        auto membership = AssetChanges::between(**overridden, **removed, {});
        ASSERT_TRUE(membership);
        membership->membership.sort();
        EXPECT_EQ(membership->membership, (StringList{"/added", "/copy"}));
        EXPECT_EQ(AssetWorkerTestAccess::reader_digest(**removed), (*removed)->digest());

        // No coverage: reread bytes even at the old length and timestamp.
        auto old = std::weak_ptr<Assets>(*removed);
        std::weak_ptr<AssetBlob const> oldValue;
        {
            auto descriptor = (*removed)->asset_descriptor("/added");
            ASSERT_TRUE(descriptor && *descriptor);
            oldValue = (**descriptor).source->blob("/added");
            ASSERT_FALSE(oldValue.expired());
        }
        ASSERT_TRUE(File::write_file(String(R"({"v":3})"), value));
        std::filesystem::last_write_time(fs_path(value), stamp, ec);
        ASSERT_FALSE(ec) << ec.message();
        ASSERT_TRUE(File::write_file(String("now"), added));
        auto full = discover(*removed);
        ASSERT_TRUE(full) << full.error().what();
        EXPECT_EQ((*full)->json("/value.json:v"), Json(3));
        EXPECT_EQ((*full)->index_stats().filesRead, 4u);
        EXPECT_EQ((*full)->digest(), (*removed)->digest());
        removed->reset();
        EXPECT_TRUE(old.expired());
        EXPECT_TRUE(oldValue.expired());
        auto independent = discover();
        ASSERT_TRUE(independent);
        auto equivalent = AssetChanges::between(**full, **independent, {});
        ASSERT_TRUE(equivalent);
        EXPECT_TRUE(equivalent->paths.empty());
        EXPECT_TRUE(equivalent->membership.empty());
        EXPECT_FALSE(equivalent->sources);
    });

const GameTestRegistration FROZEN_ORDERED_FINGERPRINT(
    "AssetsTest", "FrozenFingerprintTracksPatchOrderAndShadowedChanges", [](GameTest& fixture) {
        auto& host = fixture.root();
        auto temp = File::temporary_directory(host.random());
        ASSERT_TRUE(temp);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*temp)); });
        auto base = File::relative_to(*temp, "base");
        auto first = File::relative_to(*temp, "first");
        auto second = File::relative_to(*temp, "second");
        for (auto const& dir : {base, first, second})
            ASSERT_TRUE(File::create_directory(dir));
        auto metadata = File::relative_to(first, "_metadata");
        auto shadow = File::relative_to(second, "data.json.patch");
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(base, "preload.config")));
        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(base, "data.json")));
        ASSERT_TRUE(File::write_file(String(R"({"priority":1})"), metadata));
        ASSERT_TRUE(
            File::write_file(String(R"({"priority":2})"), File::relative_to(second, "_metadata")));
        ASSERT_TRUE(
            File::write_file(String(R"({"n":1})"), File::relative_to(first, "data.json.patch")));
        ASSERT_TRUE(File::write_file(String(R"({"n":2})"), shadow));
        auto discover = [&](std::shared_ptr<Assets const> previous, StringList dirty) {
            return Assets::create_discovered(host.logger(), host.random(), host.log_map(), {},
                                             {*temp}, {}, true, std::move(previous),
                                             std::move(dirty));
        };
        auto initial = discover({}, {});
        ASSERT_TRUE(initial) << initial.error().what();
        EXPECT_EQ((*initial)->json("/data.json:n"), Json(2));
        auto before = (*initial)->fingerprint("/data.json");
        ASSERT_TRUE(before && *before);
        ASSERT_EQ((**before).patches.size(), 2u);
        EXPECT_EQ((**before).patches[0].provider, first);
        EXPECT_EQ((**before).patches[1].provider, second);

        ASSERT_TRUE(File::write_file(String(R"({"priority":3})"), metadata));
        auto reordered = discover(*initial, {metadata});
        ASSERT_TRUE(reordered) << reordered.error().what();
        auto after = (*reordered)->fingerprint("/data.json");
        ASSERT_TRUE(after && *after);
        EXPECT_EQ((**before).primary, (**after).primary);
        ASSERT_EQ((**after).patches.size(), 2u);
        EXPECT_EQ((**after).patches[0], (**before).patches[1]);
        EXPECT_EQ((**after).patches[1].payload, (**before).patches[0].payload);
        EXPECT_NE((**after).patches[1].metadata, (**before).patches[0].metadata);
        EXPECT_EQ((*reordered)->json("/data.json:n"), Json(1));
        EXPECT_EQ((*reordered)->digest(), (*initial)->digest());
        auto order = AssetChanges::between(**initial, **reordered, {});
        ASSERT_TRUE(order);
        EXPECT_TRUE(order->sources);
        EXPECT_TRUE(std::ranges::any_of(order->paths, [](auto const& path) {
            return path.string() == "/data.json";
        }));

        // The winner for the standalone .patch name has not changed, but
        // the first patch applied to the target still comes from "second".
        ASSERT_TRUE(File::write_file(String(R"({"n":4})"), shadow));
        auto edited = discover(*reordered, {shadow});
        ASSERT_TRUE(edited) << edited.error().what();
        auto delta = AssetChanges::between(**reordered, **edited, {});
        ASSERT_TRUE(delta);
        EXPECT_TRUE(delta->sources);
        ASSERT_EQ(delta->paths.size(), 1u);
        EXPECT_EQ(delta->paths.front().string(), "/data.json");
        auto editedFingerprint = (*edited)->fingerprint("/data.json");
        ASSERT_TRUE(editedFingerprint && *editedFingerprint);
        EXPECT_NE(**editedFingerprint, **after);
        EXPECT_EQ((*edited)->digest(), (*reordered)->digest());
        EXPECT_EQ(AssetWorkerTestAccess::reader_digest(**edited), (*edited)->digest());
    });

const GameTestRegistration FROZEN_ALIAS_FALLBACK(
    "AssetsTest", "FrozenSymlinkDisablesEventOnlyRefresh", [](GameTest& fixture) {
        auto& host = fixture.root();
        auto temp = File::temporary_directory(host.random());
        ASSERT_TRUE(temp);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*temp)); });
        auto source = File::relative_to(*temp, "assets");
        ASSERT_TRUE(File::create_directory(source));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto outside = File::relative_to(*temp, "external");
        ASSERT_TRUE(File::write_file(String(R"({"v":1})"), outside));
        std::error_code error;
        std::filesystem::create_symlink(fs_path(outside),
                                        fs_path(File::relative_to(source, "input.json")), error);
        if (error)
            GTEST_SKIP() << "cannot create symlinks here: " << error.message();
        auto before = Assets::create_discovered(host.logger(), host.random(), host.log_map(), {},
                                                {}, {source}, true);
        ASSERT_TRUE(before) << before.error().what();
        ASSERT_TRUE(File::write_file(String(R"({"v":2})"), outside));
        auto after = Assets::create_discovered(host.logger(), host.random(), host.log_map(), {}, {},
                                               {source}, true, *before, StringList{});
        ASSERT_TRUE(after) << after.error().what();
        EXPECT_EQ((*before)->json("/input.json:v"), Json(1));
        EXPECT_EQ((*after)->json("/input.json:v"), Json(2));
        EXPECT_GT((*after)->index_stats().scannedDirectories, 0u);
    });

const GameTestRegistration FROZEN_DIRECTORY_GENERATIONS(
    "AssetsTest", "FrozenDirectorySurvivesFailedReloadAndUnreportedEdits", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root =
            effect_test_root(fixture, *directory,
                             {{"_metadata",
                               R"({"name":"loose","scripts":{"postLoad":["/generate.lua"]}})"},
                              {"generate.lua",
                               "assets.add('/made.json', assets.bytes('/input.json'))"},
                              {"input.json", R"({"n":1})"},
                              {"target.json", R"({"base":1})"},
                              {"target.json.patch", R"({"patch":1})"},
                              {"cold.txt", "old"},
                              {"removed.txt", "still here"}});
        ASSERT_TRUE(root) << root.error().what();
        auto before = (*root)->assets();
        ASSERT_TRUE(before) << before.error().what();
        auto source = File::relative_to(*directory, "assets");
        auto write = [&](String const& path, String const& bytes) {
            return File::write_file(bytes, File::relative_to(source, path));
        };
        ASSERT_TRUE(write("input.json", R"({"n":2})"));
        ASSERT_TRUE(write("target.json.patch", R"({"patch":2})"));
        ASSERT_TRUE(write("cold.txt", "new"));
        ASSERT_TRUE(File::remove(File::relative_to(source, "removed.txt")));
        ASSERT_TRUE(write("preload.config", "{"));
        EXPECT_FALSE((*root)->hot_reload());
        ASSERT_EQ((*root)->assets(), *before);
        (*before)->clear_cache();
        EXPECT_EQ((*before)->json("/target.json:patch"), Json(1));
        EXPECT_EQ((*before)->json("/made.json:n"), Json(1));
        auto cold = (*before)->open_file("/cold.txt");
        ASSERT_TRUE(cold) << cold.error().what();
        EXPECT_EQ((*cold)->device_name(), File::relative_to(source, "cold.txt"));
        EXPECT_EQ((*cold)->read_bytes(3), ByteArray::from_string("old"));
        auto removed = (*before)->bytes("/removed.txt");
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_EQ(**removed, ByteArray::from_string("still here"));

        ASSERT_TRUE(write("preload.config", "[]"));
        ASSERT_TRUE((*root)->reload_changed({"/input.json"}));
        auto after = (*root)->assets();
        ASSERT_TRUE(after) << after.error().what();
        EXPECT_EQ((*after)->json("/target.json:patch"), Json(2));
        EXPECT_EQ((*after)->json("/made.json:n"), Json(2));
        EXPECT_EQ((*after)->asset_exists("/removed.txt"), false);
        (*before)->clear_cache();
        EXPECT_EQ((*before)->json("/target.json:patch"), Json(1));

        auto delta = AssetChanges::between(**before, **after, {});
        ASSERT_TRUE(delta) << delta.error().what();
        auto changed = [&](String const& name) {
            return std::ranges::any_of(delta->paths,
                                       [&](auto const& key) { return key.string() == name; });
        };
        EXPECT_TRUE(changed("/cold.txt"));
        EXPECT_TRUE(changed("/target.json"));
        EXPECT_TRUE(changed("/target.json.patch"));
        EXPECT_TRUE(changed("/made.json"));
        EXPECT_FALSE(changed("/generate.lua"));
        EXPECT_FALSE(changed("/preload.config"));
    });

const GameTestRegistration FROZEN_PACKED_GENERATIONS(
    "AssetsTest", "FrozenPackFollowsOpenFileAndRejectsInPlaceWrites", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto input = File::relative_to(*directory, "input");
        ASSERT_TRUE(File::create_directory(input));
        auto packed = File::relative_to(*directory, "source.pak");
        auto payload = File::relative_to(input, "payload");
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(input, "preload.config")));
        ASSERT_TRUE(File::write_file(String("old"), payload));
        auto& host = fixture.root();
        auto loose = DirectoryAssetSource::create(host.logger(), input);
        ASSERT_TRUE(loose);
        ASSERT_TRUE(PackedAssetSource::build(**loose, packed));
        auto original = File::read_file(packed);
        ASSERT_TRUE(original);
        // This fixture deliberately triggers a decoder error on the changed archive.
        Logger logger;
        auto discover = [&](std::shared_ptr<Assets const> previous = {}) {
            return Assets::create_discovered(logger, host.random(), host.log_map(), {}, {},
                                             {packed}, true, std::move(previous), StringList{});
        };
        auto before = discover();
        ASSERT_TRUE(before) << before.error().what();
        auto same = discover(*before);
        ASSERT_TRUE(same) << same.error().what();
        EXPECT_EQ((*same)->index_stats().reusedProviders, 1u);
        EXPECT_EQ((*same)->index_stats().rawBytes, 0u);
        auto oldReader = (*before)->open_file("/payload");
        ASSERT_TRUE(oldReader);
        ASSERT_TRUE(File::write_file(String("new"), payload));
        ASSERT_TRUE(PackedAssetSource::build(**loose, packed));
        auto after = discover(*same);
        ASSERT_TRUE(after) << after.error().what();
        auto originalHash = (*before)->fingerprint("/payload");
        auto replacementHash = (*after)->fingerprint("/payload");
        ASSERT_TRUE(originalHash && *originalHash && replacementHash && *replacementHash);
        EXPECT_NE((**originalHash).primary.payload, (**replacementHash).primary.payload);
        EXPECT_EQ((**originalHash).primary.size, 3u);
        EXPECT_EQ((*after)->index_stats().reusedProviders, 0u);
        EXPECT_EQ((*oldReader)->read_bytes(3), ByteArray::from_string("old"));
        auto oldBytes = (*before)->bytes("/payload");
        ASSERT_TRUE(oldBytes);
        EXPECT_EQ(**oldBytes, ByteArray::from_string("old"));
        auto reader = (*after)->open_file("/payload");
        ASSERT_TRUE(reader);
        auto clone = (*reader)->clone();
        ASSERT_TRUE(clone);
        EXPECT_EQ((*reader)->read_bytes(3), ByteArray::from_string("new"));
        auto delta = AssetChanges::between(**before, **after, {});
        ASSERT_TRUE(delta);
        EXPECT_TRUE(std::ranges::any_of(delta->paths, [](auto const& key) {
            return key.string() == "/payload";
        }));

        // Force distinct write times even on coarse filesystems. The two
        // archives have identical member lengths and the same network digest.
        ASSERT_EQ((*before)->digest(), (*after)->digest());
        std::error_code error;
        auto stamp = std::filesystem::last_write_time(fs_path(packed), error);
        ASSERT_FALSE(error) << error.message();
        ASSERT_TRUE(File::write_file(*original, packed));
        std::filesystem::last_write_time(fs_path(packed), stamp + std::chrono::minutes(5), error);
        ASSERT_FALSE(error) << error.message();
        EXPECT_FALSE((*clone)->read_bytes(3));
        EXPECT_EQ((*clone)->pos(), 0);
        EXPECT_FALSE((*after)->open_file("/payload"));
        auto invalid = (*after)->bytes("/payload");
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().what().contains("changed in place"));
    });

const GameTestRegistration DISCOVERY_VALIDATES_SHADOWED_PACKED_INDEX(
    "AssetsTest", "DiscoveryValidatesShadowedPackedIndex", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto input = File::relative_to(*directory, "input");
        auto winner = File::relative_to(*directory, "winner");
        auto packed = File::relative_to(*directory, "shadowed.pak");
        ASSERT_TRUE(File::create_directory(input));
        ASSERT_TRUE(File::create_directory(winner));
        ASSERT_TRUE(File::write_file(String(R"({"name":"duplicate","priority":1})"),
                                     File::relative_to(input, "_metadata")));
        ASSERT_TRUE(File::write_file(String("payload"), File::relative_to(input, "test")));
        ASSERT_TRUE(File::write_file(String(R"({"name":"duplicate","priority":2})"),
                                     File::relative_to(winner, "_metadata")));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(winner, "preload.config")));
        auto& root = fixture.root();
        auto source = DirectoryAssetSource::create(root.logger(), input);
        ASSERT_TRUE(source) << source.error().what();
        ASSERT_TRUE(PackedAssetSource::build(**source, packed));
        {
            auto valid = Assets::create_discovered(root.logger(), root.random(), root.log_map(), {},
                                                   {}, {winner, packed});
            ASSERT_TRUE(valid) << valid.error().what();
            EXPECT_EQ((*valid)->asset_sources(), StringList{winner});
        }
        auto bytes = File::read_file(packed);
        ASSERT_TRUE(bytes) << bytes.error().what();
        ASSERT_FALSE(bytes->empty());
        // Leave the header and duplicate metadata intact; damage only the index.
        bytes->resize(bytes->size() - 1);
        ASSERT_TRUE(File::write_file(*bytes, packed));
        auto malformed = PackedAssetSource::create(packed);
        ASSERT_FALSE(malformed);
        auto rejected = Assets::create_discovered(root.logger(), root.random(), root.log_map(), {},
                                                  {}, {winner, packed});
        ASSERT_FALSE(rejected);
        EXPECT_EQ(rejected.error().what(), malformed.error().what());
    });

const GameTestRegistration DISCOVERY_REOPENS_AFTER_ON_LOAD(
    "AssetsTest", "DiscoveryReopensAfterOnLoad", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto first = File::relative_to(*directory, "first");
        auto later = File::relative_to(*directory, "later");
        auto packInput = File::relative_to(*directory, "input");
        auto packed = File::relative_to(*directory, "assets.pak");
        auto replacement = File::relative_to(*directory, "replacement.pak");
        for (auto const& path : {first, later, packInput})
            ASSERT_TRUE(File::create_directory(path));
        ASSERT_TRUE(File::write_file(
            String(R"({"name":"First","priority":0,"scripts":{"onLoad":["/first.lua"]}})"),
            File::relative_to(first, "_metadata")));
        ASSERT_TRUE(File::write_file(String(R"LUA(
    assert(not assets.exists("/old-pak.json"))
    sb.logInfo("discovery change pending sources")
    assets.add("/first-ran.json", '{"origin":"script"}')
  )LUA"),
                                     File::relative_to(first, "first.lua")));
        auto metadata = File::relative_to(later, "_metadata");
        ASSERT_TRUE(File::write_file(String(R"({"name":"Before","priority":1})"), metadata));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(packInput, "preload.config")));
        auto packMetadata = File::relative_to(packInput, "_metadata");
        ASSERT_TRUE(File::write_file(String(R"({"name":"PakBefore","priority":2})"), packMetadata));
        ASSERT_TRUE(File::write_file(String(R"({"origin":"old-pak"})"),
                                     File::relative_to(packInput, "old-pak.json")));

        Logger logger;
        logger.remove_stdout_sink();
        auto& root = fixture.root();
        auto packSource = DirectoryAssetSource::create(logger, packInput);
        ASSERT_TRUE(packSource) << packSource.error().what();
        ASSERT_TRUE(PackedAssetSource::build(**packSource, packed));
        auto oldAssets = Assets::create(logger, root.random(), root.log_map(), {}, {later, packed});
        ASSERT_TRUE(oldAssets) << oldAssets.error().what();
        ASSERT_TRUE(File::write_file(String(R"({"name":"PakAfter","priority":2})"), packMetadata));
        ASSERT_TRUE(File::write_file(String(R"({"origin":"new-pak"})"),
                                     File::relative_to(packInput, "new-pak.json")));
        packSource = DirectoryAssetSource::create(logger, packInput);
        ASSERT_TRUE(packSource) << packSource.error().what();
        ASSERT_TRUE(PackedAssetSource::build(**packSource, replacement));
        auto replacementBytes = File::read_file(replacement);
        ASSERT_TRUE(replacementBytes) << replacementBytes.error().what();

        struct MutateOnLoad : LogSink {
            String metadata;
            String addedPath;
            String packedPath;
            ByteArray replacement;
            unsigned calls = 0;

            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message != "discovery change pending sources")
                    return {};
                ++calls;
                if (auto written =
                        File::write_file(String(R"({"name":"After","priority":1})"), metadata);
                    !written)
                    return written;
                if (auto written = File::write_file(String(R"({"origin":"loose"})"), addedPath);
                    !written)
                    return written;
                return File::write_file(replacement, packedPath);
            }
        };
        auto sink = std::make_shared<MutateOnLoad>();
        sink->set_level(LogLevel::Info);
        sink->metadata = std::move(metadata);
        sink->addedPath = File::relative_to(later, "new-loose.json");
        sink->packedPath = packed;
        sink->replacement = std::move(*replacementBytes);
        logger.add_sink(sink);

        auto assets = Assets::create_discovered(logger, root.random(), root.log_map(), {}, {},
                                                {later, packed, first});
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_EQ(sink->calls, 1u);
        EXPECT_EQ((*assets)->asset_sources(), (StringList{first, later, packed}));
        for (auto const& [path, origin] : std::array{std::pair{"/first-ran.json", "script"},
                                                     std::pair{"/new-loose.json", "loose"},
                                                     std::pair{"/new-pak.json", "new-pak"}}) {
            SCOPED_TRACE(path);
            auto value = (*assets)->json(String(std::string_view(path)));
            ASSERT_TRUE(value) << value.error().what();
            EXPECT_EQ(value->get<String>("origin"), String(std::string_view(origin)));
        }
        EXPECT_TRUE((*assets)->asset_source_path_for_name("After"));
        EXPECT_TRUE((*assets)->asset_source_path_for_name("PakAfter"));
        EXPECT_TRUE((*oldAssets)->asset_source_path_for_name("Before"));
        EXPECT_TRUE((*oldAssets)->asset_source_path_for_name("PakBefore"));
        EXPECT_EQ((*oldAssets)->asset_exists("/new-loose.json"), false);
        EXPECT_EQ((*oldAssets)->asset_exists("/new-pak.json"), false);
    });

const GameTestRegistration
    ASSETS_FILTERED_SCANS("AssetsTest", "FilteredScanOrderAndErrors", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        for (auto const& name : StringList{"水One.item.JSON", "水Two.item.json",
                                           "水Three.ITEM.JSON", "else.item.json"})
            ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(*directory, name)));
        auto created = Assets::create(fixture.root().logger(), fixture.root().random(),
                                      fixture.root().log_map(), Assets::Settings{}, {*directory});
        ASSERT_TRUE(created) << created.error().what();
        auto& assets = **created;
        String prefix = "/水t";
        for (auto const& suffix : StringList{".jSoN", ".itEM.json", ""}) {
            // Independent candidate order: the extension index and file map need not agree.
            StringList candidates;
            if (suffix == ".jSoN") {
                auto indexed = assets.scan_extension("json");
                ASSERT_TRUE(indexed);
                for (auto const& key : indexed->get())
                    candidates.push_back(key.string());
            } else {
                auto all = assets.scan("");
                ASSERT_TRUE(all);
                candidates = std::move(*all);
            }
            StringList expected;
            for (auto const& path : candidates) {
                auto tail = path.ends_with(suffix, String::CaseInsensitive);
                auto head = path.starts_with(prefix, String::CaseInsensitive);
                ASSERT_TRUE(tail && head);
                if (*tail && *head)
                    expected.push_back(path);
            }
            ASSERT_EQ(expected.size(), 2u);
            auto filtered = assets.scan(prefix, suffix);
            ASSERT_TRUE(filtered) << filtered.error().what();
            EXPECT_EQ(*filtered, expected);
        }
        String invalid(std::string_view("\xff", 1));
        EXPECT_FALSE(assets.scan(invalid, ".json"));
        EXPECT_FALSE(assets.scan(invalid, ".item.json"));
        EXPECT_FALSE(assets.scan("/not-present", invalid));
        EXPECT_FALSE(assets.scan("/not-present", "." + invalid));
        for (auto const& suffix : StringList{".unknown", ".item.unknown"}) {
            auto noCandidates = assets.scan(invalid, suffix);
            ASSERT_TRUE(noCandidates);
            EXPECT_TRUE(noCandidates->empty());
        }
    });
