import star.json;
import star.json_extra;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.io_device;
import star.string;
import star.file;
import star.format;
import std;

import star.assets;
import star.asset_changes;
import star.resource_budget;
import star.content_runtime;
import star.asset_source;
import star.directory_asset_source;
import star.memory_asset_source;
import star.packed_asset_source;
import star.data_stream_devices;
import star.data_stream_extra;
import star.sha256;
import star.animated_part_set;
import star.audio;
import star.buffer;
import star.image;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.random;
import star.logging;
import star.effect_source_database;
import star.effect_emitter;
import star.entity_rendering;
import star.entity_rendering_types;
import star.particle;
import star.particle_database;
import star.emote_processor;
import star.humanoid;
import star.set;
import star.net_compatibility;
import star.lua;
import star.lua_game_converters;
import star.mixer;
import star.dance_database;
import star.object;
import star.object_database;
import star.container_object;
import star.item;
import star.item_bag;
import star.item_descriptor;
import star.item_drop;
import star.tile_damage;
import star.tile_entity;
import star.plant;
import star.plant_database;
import star.universe_client;
import star.world_client;
import star.world_server;
import star.net_packets;
import star.warping;
import star.game_types;
import star.drawable;
import star.image_metadata_database;
import star.color;
import star.rect;
import star.line;
import star.matrix3;

#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

import star.algorithm;
namespace Star {
struct AssetWorkerTestAccess {
    static bool cached_frame_miss(Assets const& assets, String const& path) {
        std::lock_guard lock(assets.assetsMutex_);
        auto file = assets.frameFilesByImage_.find_ref(path);
        return file && file->get().path.empty();
    }

    static List<Assets::AssetId> queued_ids(Assets const& assets) {
        std::lock_guard lock(assets.assetsMutex_);
        return assets.queue_.keys();
    }

    static auto take_worker_task(Assets& assets) {
        std::lock_guard lock(assets.assetsMutex_);
        return assets.next_worker_task_();
    }

    static std::expected<std::shared_ptr<Assets::AssetData>, StarException>
    decode_post(Assets& assets, Assets::WorkerTask const& task) {
        if (!task.post)
            return std::unexpected(StarException("Expected an audio post-processing task"));
        return assets.post_process_audio_(*task.post);
    }

    static std::expected<bool, StarException>
    finish_post(Assets& assets, Assets::WorkerTask task,
                std::expected<std::shared_ptr<Assets::AssetData>, StarException> processed) {
        std::lock_guard lock(assets.assetsMutex_);
        return assets.publish_post_(task.id, std::move(*task.post), std::move(processed));
    }

    static std::expected<void, StarException> drain(Assets& assets) {
        std::unique_lock lock(assets.assetsMutex_);
        if (!assets.assetsDone_.wait_for(lock, std::chrono::seconds(60), [&] {
                return assets.queue_.empty() || assets.workerError_ ||
                       assets.workerStopSource_.stop_requested();
            }))
            return std::unexpected(StarException("Asset queue regression did not drain"));
        if (assets.workerError_)
            return std::unexpected(*assets.workerError_);
        if (assets.workerStopSource_.stop_requested())
            return std::unexpected(StarException("Asset queue stopped before draining"));
        return {};
    }

    static void age_cached_assets(Assets& assets, std::chrono::hours age) {
        std::lock_guard lock(assets.assetsMutex_);
        auto time = std::chrono::time_point_cast<std::chrono::duration<double>>(
            std::chrono::steady_clock::now() - age);
        for (auto const& entry : assets.assetsCache_) {
            if (entry.second)
                entry.second->time = time;
        }
    }

    // Retain the former reader-based algorithm as an independent byte oracle.
    static std::expected<ByteArray, StarException> reader_digest(Assets const& assets) {
        Sha256Hasher digest;
        StringList paths;
        for (auto const& entry : assets.files_) {
            auto lower = entry.first.string().to_lower();
            if (!lower)
                return std::unexpected(std::move(lower.error()));
            paths.push_back(std::move(*lower));
        }
        paths.sort();
        for (auto const& path : paths) {
            bool ignored = false;
            for (auto const& pattern : assets.settings_.digestIgnore) {
                auto matches = path.regex_match(pattern, false, false);
                if (!matches)
                    return std::unexpected(std::move(matches.error()));
                if (*matches) {
                    ignored = true;
                    break;
                }
            }
            if (ignored)
                continue;
            auto key = CaseInsensitiveStringView::create(path);
            if (!key)
                return std::unexpected(std::move(key.error()));
            auto descriptor = assets.files_.get(*key);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            digest.push(path);
            auto device = descriptor->get().source->open(descriptor->get().sourceName);
            if (!device)
                return std::unexpected(std::move(device.error()));
            auto size = (*device)->size();
            if (!size)
                return std::unexpected(std::move(size.error()));
            auto bytes = DataStreamBuffer::serialize(*size);
            if (!bytes)
                return std::unexpected(std::move(bytes.error()));
            digest.push(*bytes);
            for (auto const& patch : descriptor->get().patchSources) {
                auto patchDevice = patch.second->open(AssetPath::remove_sub_path(patch.first));
                if (!patchDevice)
                    return std::unexpected(std::move(patchDevice.error()));
                auto patchSize = (*patchDevice)->size();
                if (!patchSize)
                    return std::unexpected(std::move(patchSize.error()));
                auto patchBytes = DataStreamBuffer::serialize(*patchSize);
                if (!patchBytes)
                    return std::unexpected(std::move(patchBytes.error()));
                digest.push(*patchBytes);
            }
        }
        return digest.compute();
    }
};
}  // namespace Star

using namespace Star;

namespace {
std::filesystem::path fs_path(String const& path) {
    return std::filesystem::path(path.utf8());
}

void expect_batch_matches_scalar(AssetSource& source, std::span<String const> paths) {
    std::vector<std::reference_wrapper<String const>> requests;
    requests.reserve(paths.size());
    for (auto const& path : paths)
        requests.emplace_back(path);
    auto batch = source.file_sizes(requests);
    ASSERT_EQ(batch.size(), paths.size());
    for (std::size_t i = 0; i != paths.size(); ++i) {
        SCOPED_TRACE(paths[i].utf8());
        auto scalar = source.file_size(paths[i]);
        ASSERT_EQ(batch[i].has_value(), scalar.has_value());
        if (scalar)
            EXPECT_EQ(*batch[i], *scalar);
        else
            EXPECT_EQ(batch[i].error().what(), scalar.error().what());
    }
    EXPECT_TRUE(source.file_sizes({}).empty());
}

struct PngIoFailureTag {
    static constexpr std::string_view name() {
        return "PngIoFailure";
    }
};
using PngIoFailure = StarError<PngIoFailureTag, StarException>;

class FailingPngNameBuffer : public ExternalBuffer {
public:
    using ExternalBuffer::ExternalBuffer;
    [[nodiscard]] std::expected<String, StarException> device_name() const override {
        return std::unexpected(PngIoFailure("Injected PNG device-name failure"));
    }
};

template <class Device>
class FailingPngBuffer : public Device {
public:
    explicit FailingPngBuffer(StreamOffset failAt, auto&&... args)
        : Device(std::forward<decltype(args)>(args)...),
          failAt_(failAt) {}

    [[nodiscard]] std::expected<void, StarException> read_full(std::span<char> data) override {
        return transfer_(data, [this](auto prefix) { return Device::read_full(prefix); });
    }

    [[nodiscard]] std::expected<void, StarException>
    write_full(std::span<char const> data) override {
        return transfer_(data, [this](auto prefix) { return Device::write_full(prefix); });
    }

    unsigned unwound = 0;
private:
    template <class Byte, class Transfer>
    [[nodiscard]] std::expected<void, StarException> transfer_(std::span<Byte> data,
                                                               Transfer&& transferPrefix) {
        auto position = this->pos();
        if (!position)
            return std::unexpected(std::move(position.error()));
        // Fail at the same stream position even if a codec batches requests.
        auto allowed = *position < failAt_ ? static_cast<std::uint64_t>(failAt_ - *position) : 0;
        if (data.size() <= allowed)
            return transferPrefix(data);
        if (allowed != 0) {
            auto prefix = transferPrefix(data.first(static_cast<std::size_t>(allowed)));
            if (!prefix)
                return std::unexpected(std::move(prefix.error()));
        }
        struct CleanupWitness {
            unsigned& count;
            ~CleanupWitness() {
                ++count;
            }
        } witness{unwound};
        return std::unexpected(PngIoFailure("Injected PNG transfer failure"));
    }

    StreamOffset failAt_;
};

[[nodiscard]] std::expected<Image, StarException> png_test_image(PixelFormat format) {
    Image image(2, 2, format);
    for (auto const& [position, color] :
         std::array{std::pair{Vec2U{0, 0}, Vec4B{255, 0, 0, 64}},
                    std::pair{Vec2U{1, 0}, Vec4B{0, 255, 0, 128}},
                    std::pair{Vec2U{0, 1}, Vec4B{0, 0, 255, 192}},
                    std::pair{Vec2U{1, 1}, Vec4B{255, 255, 0, 255}}}) {
        auto set = image.set(position[0], position[1], color);
        if (!set)
            return std::unexpected(std::move(set.error()));
    }
    return image;
}

[[nodiscard]] std::expected<ByteArray, StarException> png_test_bytes(Logger& logger) {
    Buffer buffer;
    auto image = png_test_image(PixelFormat::RGBA32);
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto written = image->write_png(logger, buffer);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return buffer.take_data();
}

// Known 2x2 RGBA PNG with only IHDR, IDAT, and IEND. The corruption and
// failure offsets are independent of the engine writer's chunk layout.
using namespace std::string_view_literals;
constexpr auto PNG_FAILURE_FIXTURE =
    "\x89PNG\r\n\x1a\n"
    "\x00\x00\x00\x0d"
    "IHDR"
    "\x00\x00\x00\x02\x00\x00\x00\x02\x08\x06\x00\x00\x00\x72\xb6\x0d\x24"
    "\x00\x00\x00\x16"
    "IDAT"
    "\x78\x9c\x63\x60\x60\xf8\x7f\xe0\xff\x7f"
    "\x06\x10\x64\x70\x00\x12\x0d\x00\x49\x15\x07\x7b\xbc\x91\x28\x35"
    "\x00\x00\x00\x00"
    "IEND"
    "\xae\x42\x60\x82"sv;
constexpr StreamOffset PNG_FIXTURE_IDAT_OFFSET = 41;
}  // namespace

namespace {
constexpr std::array<unsigned char, 48> PCM_TEST_WAVE = {'R',  'I',  'F',  'F',  40,   0,   0,
                                                         0,    'W',  'A',  'V',  'E',  'f', 'm',
                                                         't',  ' ',  16,   0,    0,    0,   1,
                                                         0,    1,    0,    0x40, 0x1f, 0,   0,
                                                         0x80, 0x3e, 0,    0,    2,    0,   16,
                                                         0,    'd',  'a',  't',  'a',  4,   0,
                                                         0,    0,    0x34, 0x12, 0xfe, 0xff};

std::expected<std::unique_ptr<Root>, StarException>
effect_test_root(GameTest& fixture, String const& directory,
                 std::initializer_list<std::pair<String, String>> files,
                 bool includeGameAssets = false) {
    auto overlay = File::relative_to(directory, "assets");
    auto created = File::create_directory(overlay);
    if (!created)
        return std::unexpected(std::move(created.error()));
    for (auto const& [name, contents] : files) {
        auto written = File::write_file(contents, File::relative_to(overlay, name));
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    auto wave = std::bit_cast<std::array<char, PCM_TEST_WAVE.size()>>(PCM_TEST_WAVE);
    auto audio =
        File::write_file(std::span<char const>(wave), File::relative_to(overlay, "loop.wav"));
    if (!audio)
        return std::unexpected(std::move(audio.error()));
    if (!includeGameAssets) {
        auto preload = File::write_file(String("[]"), File::relative_to(overlay, "preload.config"));
        if (!preload)
            return std::unexpected(std::move(preload.error()));
    }
    auto settings = fixture.root_settings();
    if (!includeGameAssets) {
        settings.assetDirectories.clear();
        settings.assetSources.clear();
    }
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    settings.assetsSettings.missingAudio = {};
    return Root::create(std::move(settings));
}

struct EffectEventSink : NullRenderCallback {
    std::string accepted;
    std::optional<std::size_t> failAt;
    List<Vec2F> particles;
    List<std::shared_ptr<AudioInstance>> sounds;
    std::optional<Vec2F> rejectedParticle;
    std::shared_ptr<AudioInstance> rejectedAudio;

    std::expected<void, StarException> add_particle(Particle&& particle) override {
        if (accepted.size() == failAt) {
            failAt.reset();
            rejectedParticle = particle.position;
            return std::unexpected(StarException("Rejected particle"));
        }
        accepted += 'p';
        particles.push_back(particle.position);
        return {};
    }
    std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance> audio) override {
        if (accepted.size() == failAt) {
            failAt.reset();
            rejectedAudio = std::move(audio);
            return std::unexpected(StarException("Rejected audio"));
        }
        accepted += 'a';
        sounds.push_back(std::move(audio));
        return {};
    }
};
}  // namespace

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

const GameTestRegistration ANIMATION_DRAWABLE_TRANSFORM(
    "AssetsTest", "AnimationImageMatchesCenteredDirectiveComposition", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();
        AssetPath const image("/humanoid/human/malebody.png?flipx");
        DirectivesGroup const border(String("?border=3;ff0000"));
        Vec2F const offset(2.25f, -7.5f);
        auto color = Color::rgba(15, 92, 173, 201);
        for (bool centered : {false, true}) {
            auto expected = Drawable::make_image(**metadata, image, 0.375f, centered, offset);
            ASSERT_TRUE(expected) << expected.error().what();
            auto applied = expected->image_part().add_directives_group(**metadata, border, true);
            ASSERT_TRUE(applied) << applied.error().what();
            expected->rotate(0.7f);
            expected->color = color;

            auto actual = Drawable::make_animation_image(**metadata, image, 0.375f, centered,
                                                         offset, border, color);
            ASSERT_TRUE(actual) << actual.error().what();
            actual->rotate(0.7f);
            EXPECT_EQ(*actual, *expected);
        }
    });

const GameTestRegistration
    METADATA_OCCUPANCY("AssetsTest", "MetadataOccupancyQueryOrderAndLimits", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        Image pattern(8, 8, PixelFormat::RGBA32);
        for (unsigned y = 0; y < 8; ++y)
            for (unsigned x = 0; x < 8; ++x)
                ASSERT_TRUE(pattern.set(x, y, Vec4B(7, 11, 3, x <= y ? 1 : 0)));
        Buffer buffer;
        ASSERT_TRUE(pattern.write_png(fixture.root().logger(), buffer));
        ASSERT_TRUE(File::write_file(buffer.span(), File::relative_to(overlay, "pattern.png")));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(overlay, "preload.config")));
        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root);
        AssetPath path("/pattern.png");
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets);
        auto pixels = (*assets)->image(path);
        ASSERT_TRUE(pixels) << pixels.error().what();
        ASSERT_EQ((*pixels)->size(), Vec2U(8, 8));
        for (float direction : {-1.f, 1.f}) {
            ImageMetadataDatabase database((*root)->content(), (*root)->presentation_random());
            for (float x :
                 {direction * 0.25f, direction * -0.25f, direction * 0.5f, direction * -0.5f}) {
                Vec2F position(x, -0.5f);
                for (bool flip : {false, true}) {
                    for (float limit : {-1.f, 0.f, 1.f / 64, 0.51f, 1.f, 1.25f}) {
                        List<Vec2I> expected;
                        for (int ty = -1; ty <= 0; ++ty) {
                            for (int tx = x < 0 ? -1 : 0; tx <= (x < 0 ? 0 : 1); ++tx) {
                                unsigned count = 0;
                                for (int dy = 0; dy < 8; ++dy) {
                                    for (int dx = 0; dx < 8; ++dx) {
                                        int px = static_cast<int>(std::round(tx * 8 + dx - x));
                                        int py =
                                            static_cast<int>(std::round(ty * 8 + dy - position[1]));
                                        if (px < 0 || px >= 8 || py < 0 || py >= 8)
                                            continue;
                                        auto sample = (*pixels)->get(flip ? 7 - px : px, py);
                                        ASSERT_TRUE(sample);
                                        count += (*sample)[3] != 0;
                                    }
                                }
                                if (count / 64.f >= limit)
                                    expected.emplace_back(tx, ty);
                            }
                        }
                        auto actual = database.image_spaces(path, position, limit, flip);
                        ASSERT_TRUE(actual) << actual.error().what();
                        EXPECT_EQ(*actual, expected);
                    }
                }
            }
            // At this origin the entire 8px image fits between adjacent binary32
            // positions. Exactly 36 of its 64 pixels are occupied, in one tile.
            for (float origin : {-0x1p29f, 0x1p29f}) {
                Vec2F position(origin, 0);
                List<Vec2I> expected{{static_cast<int>(origin) / 8, 0}};
                for (bool flip : {false, true}) {
                    EXPECT_EQ(database.image_spaces(path, position, 36.f / 64, flip), expected);
                    EXPECT_EQ(database.image_spaces(path, position, 37.f / 64, flip),
                              List<Vec2I>{});
                }
            }
            // Materialize incoming IEEE bytes at runtime even in finite-math builds.
            for (volatile std::uint32_t bits : {0x7fc00000u, 0x7f800000u, 0xff800000u}) {
                auto value = std::bit_cast<float>(static_cast<std::uint32_t>(bits));
                EXPECT_FALSE(database.image_spaces(path, {value, 0}, 0, false));
                EXPECT_FALSE(database.image_spaces(path, {0, value}, 0, false));
                EXPECT_FALSE(database.image_spaces(path, {}, value, false));
            }
            for (float value : {-0x1p35f, 0x1p34f})
                EXPECT_FALSE(database.image_spaces(path, {value, 0}, 0, false));
            EXPECT_TRUE(database.image_spaces(path, {-0x1p34f, 0}, 0, false));
        }
    });

const GameTestRegistration DRAWABLE_DIRECTIVES_RETRY(
    "DrawableTest", "DirectivesRetryAndUncenteredFastPath", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto framesPath = File::relative_to(overlay, "sample.frames");
        String frames(R"({"frameList":{"tile":[0,0,2,2]}})");
        auto png = png_test_bytes(fixture.root().logger());
        ASSERT_TRUE(png);
        ASSERT_TRUE(File::write_file(*png, File::relative_to(overlay, "sample.png")));
        ASSERT_TRUE(File::write_file(*png, File::relative_to(overlay, "patched.png")));
        ASSERT_TRUE(File::write_file(*png, File::relative_to(overlay, "memory-input.png")));
        ASSERT_TRUE(
            File::write_file(String("function patch(image) return image:subImage({0,0},{1,1}) end"),
                             File::relative_to(overlay, "patched.png.patch.lua")));
        ASSERT_TRUE(File::write_file(String(R"({"scripts":{"postLoad":["/generate.lua"]}})"),
                                     File::relative_to(overlay, "_metadata")));
        ASSERT_TRUE(
            File::write_file(String("assets.add('/memory.png', assets.image('/memory-input.png'))"),
                             File::relative_to(overlay, "generate.lua")));
        ASSERT_TRUE(File::write_file(frames, framesPath));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(overlay, "preload.config")));
        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.assetsSettings.missingImage = {};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto database = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(database);
        auto const& metadata = **database;
        for (bool baseFirst : {false, true}) {
            ImageMetadataDatabase cold((*root)->content(), (*root)->presentation_random());
            for (String const& base : StringList{"/memory.png", "/patched.png"}) {
                auto image = (*assets)->image(base);
                ASSERT_TRUE(image) << image.error().what();
                EXPECT_EQ((*image)->size(), base == "/memory.png" ? Vec2U(2, 2) : Vec2U(1, 1));
                if (baseFirst)
                    EXPECT_EQ(cold.image_size(base), (*image)->size());
                for (String const& suffix :
                     StringList{"?border=2;ffffff", "?scalenearest=0.25", "?scale=0;2",
                                "?scale=-1;2", "?scalenearest=1000000000?crop=0;0;1;1"}) {
                    AssetPath derived(base + suffix);
                    auto actual = (*assets)->image(derived);
                    ASSERT_TRUE(actual) << actual.error().what();
                    EXPECT_EQ(cold.image_size(derived), (*actual)->size());
                }
                EXPECT_EQ(cold.image_size(base), (*image)->size());
            }
        }
        for (String const& suffix :
             StringList{"?border=4294967295;ffffff", "?border=1000000000;ffffff",
                        "?scalenearest=1000000000", "?scalebicubic=1000000000?crop=0;0;1;1"}) {
            AssetPath invalid(String("/sample.png") + suffix);
            EXPECT_FALSE((*assets)->image(invalid));
            EXPECT_FALSE(metadata.image_size(invalid));
        }
        auto transform = Mat3F::translation({4, 7}) * Mat3F::scaling({2, -3});
        Drawable::ImagePart const original{"/sample.png:tile?border=1;ffffff", transform};
        Directives border("?border=2;ffffff");
        DirectivesGroup group(String("?flipx"));
        group += border;
        auto single = original, grouped = original, removed = original;

        // The primed original and each candidate must see the malformed frame table.
        ASSERT_EQ(metadata.image_size(original.image), Vec2U(4, 4));
        ASSERT_TRUE(File::write_file(String("{"), framesPath));
        ASSERT_TRUE((*root)->hot_reload());
        EXPECT_FALSE(metadata.image_size(original.image));
        EXPECT_FALSE(single.add_directives(metadata, border, true));
        EXPECT_FALSE(grouped.add_directives_group(metadata, group, true));
        EXPECT_FALSE(removed.remove_directives(metadata, true));
        EXPECT_EQ(single, original);
        EXPECT_EQ(grouped, original);
        EXPECT_EQ(removed, original);

        ASSERT_TRUE(File::write_file(frames, framesPath));
        ASSERT_TRUE((*root)->hot_reload());
        ASSERT_TRUE(single.add_directives(metadata, border, true));
        ASSERT_TRUE(grouped.add_directives_group(metadata, group, true));
        ASSERT_TRUE(removed.remove_directives(metadata, true));
        EXPECT_EQ(AssetPath::join(single.image),
                  "/sample.png:tile?border=1;ffffff?border=2;ffffff");
        EXPECT_EQ(AssetPath::join(grouped.image),
                  "/sample.png:tile?border=1;ffffff?flipx?border=2;ffffff");
        EXPECT_EQ(AssetPath::join(removed.image), "/sample.png:tile");
        EXPECT_EQ(single.transformation, transform * Mat3F::translation({-2, -2}));
        EXPECT_EQ(grouped.transformation, single.transformation);
        EXPECT_EQ(removed.transformation, transform * Mat3F::translation({1, 1}));

        Drawable::ImagePart missing{"/missing.png", transform};
        ASSERT_FALSE(metadata.image_size(missing.image));
        ASSERT_TRUE(missing.remove_directives(metadata, true));
        ASSERT_TRUE(missing.add_directives(metadata, Directives{}, true));
        ASSERT_TRUE(missing.add_directives_group(metadata, DirectivesGroup{}, true));
        ASSERT_TRUE(missing.add_directives(metadata, border));
        ASSERT_TRUE(missing.add_directives_group(metadata, missing.image.directives));
        EXPECT_EQ(AssetPath::join(missing.image), "/missing.png?border=2;ffffff?border=2;ffffff");
        ASSERT_TRUE(missing.remove_directives(metadata));
        EXPECT_EQ(AssetPath::join(missing.image), "/missing.png");
        EXPECT_EQ(missing.transformation, transform);
    });

const GameTestRegistration
    DRAWABLE_GRADIENT_WIRE("DrawableTest", "GradientJsonAndLegacyWire", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata);
        auto solid =
            Drawable::make_line({{1, 2}, {-3, 4}}, 2.5f, Color::rgba(87, 220, 255, 204), {8, -9});
        solid.fullbright = true;
        auto legacyJson = solid.to_json();
        ASSERT_TRUE(legacyJson);
        EXPECT_EQ(legacyJson->contains("endColor"), false);
        EXPECT_EQ(Drawable::create(**metadata, *legacyJson), solid);
        auto gradient = solid;
        gradient.line_part().endColor = Color::rgba(87, 220, 255, 0);
        auto json = gradient.to_json();
        ASSERT_TRUE(json);
        EXPECT_EQ(json->get("endColor"), json_from_color(*gradient.line_part().endColor));
        EXPECT_EQ(Drawable::create(**metadata, *json), gradient);
        auto invalid = json->set("endColor", JsonArray{});
        ASSERT_TRUE(invalid);
        EXPECT_FALSE(Drawable::create(**metadata, *invalid));

        // Independent legacy packet: tag 1, endpoints, width, position, start RGBA, fullbright.
        DataStreamBuffer legacy;
        ASSERT_TRUE(legacy << std::uint8_t{1} << Vec2F(1, 2) << Vec2F(-3, 4) << 2.5f << Vec2F(8, -9)
                           << solid.color.to_rgba_f() << true);
        auto wire = DataStreamBuffer::serialize(gradient);
        ASSERT_TRUE(wire);
        EXPECT_EQ(*wire, legacy.data());
        ASSERT_TRUE(DataStreamBuffer::deserialize(gradient, legacy.span()));
        EXPECT_EQ(gradient, solid);
    });

const GameTestRegistration PLANT_GENERATION_LEGACY_ORDER(
    "PlantGenerationTest", "LegacyOrderAndIndependentRandomStreams", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto rootResult = effect_test_root(fixture, *directory, {});
        ASSERT_TRUE(rootResult) << rootResult.error().what();
        auto& root = **rootResult;
        auto png = png_test_bytes(root.logger());
        ASSERT_TRUE(png) << png.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        for (auto const& file : {"a.png", "b.png", "c.png", "front.png", "back.png"})
            ASSERT_TRUE(
                File::write_file(*png, File::relative_to(overlay, String(std::string_view(file)))));
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto metadata = root.content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();

        JsonObject stems, leaves;
        for (auto const& key : {String("c"), String("a"), String("b")}) {
            stems[key] = JsonObject{
                {"image", Star::format("{}.png", key)},
                {"attachment", JsonObject{{"bx", 1}, {"by", 2}, {"x", 4}, {"y", 8}, {"h", 16}}},
            };
            leaves[key] = JsonObject{
                {"image", Json(key == "b" ? std::string_view{} : std::string_view("front.png"))},
                {"backimage", "back.png"},
                {"attachment", JsonObject{{"bx", 4}, {"by", -2}}},
            };
        }
        TreeVariant variant;
        variant.stemName = "fixed-stem";
        variant.foliageName = "fixed-foliage";
        variant.stemDirectory = variant.foliageDirectory = "/";
        variant.stemHueShift = 12.0f;
        variant.foliageHueShift = 24.0f;
        variant.ephemeral = true;
        variant.stemSettings = JsonObject{
            {"base", stems},  {"middle", stems},    {"branch", stems},
            {"crown", stems}, {"middleMinSize", 3}, {"middleMaxSize", 6},
        };
        variant.foliageSettings = JsonObject{
            {"baseLeaves", leaves},
            {"trunkLeaves", leaves},
            {"branchLeaves", leaves},
            {"crownLeaves", leaves},
        };

        // Model the old ordered keys() sampling and attachment rules independently
        // of the plant's cached candidate/leaf pools.
        constexpr std::uint64_t ROOT_SEED = 0x54524545;
        constexpr std::uint64_t TREE_SEED = 0x4c454146;
        auto keys = stems.keys();
        for (bool ceiling : {false, true}) {
            for (bool hasLeaves : {false, true}) {
                auto config = variant;
                config.ceiling = ceiling;
                if (!hasLeaves) {
                    config.foliageName = {};
                    config.foliageSettings = JsonObject{};
                }
                root.random().seed(ROOT_SEED);
                RandomSource wind(ROOT_SEED), local(TREE_SEED);
                float initialPhase = wind.uniform_float() * 0.5f;
                auto phase = [&] { return wind.uniform_float() + initialPhase; };
                auto pick = [&]() -> String const& {
                    return keys[local.uniform_uint(keys.size() - 1)];
                };
                List<Plant::PlantPiece> expected;
                int segment = 0;
                auto emit = [&](String const& image, Vec2F offset, bool structural,
                                Plant::PlantPieceKind kind, float z, Plant::RotationType rotation,
                                float rotationPhase) {
                    auto& piece = expected.emplace_back();
                    piece.image =
                        Star::format("/{}?hueshift={}", image, kind == Plant::Stem ? 12.0f : 24.0f);
                    piece.offset = offset;
                    piece.segmentIdx = segment;
                    piece.structuralSegment = structural;
                    piece.kind = kind;
                    piece.zLevel = z;
                    piece.rotationType = ceiling ? Plant::DontRotate : rotation;
                    piece.rotationOffset = rotationPhase;
                };
                auto emitLeaves = [&](String const& key, Vec2F offset, Plant::RotationType rotation,
                                      std::optional<float> shared = {}) {
                    if (!hasLeaves)
                        return;
                    offset += Vec2F(0.5f, -0.25f);
                    if (key != "b")
                        emit("front.png", offset, false, Plant::Foliage, 3.0f, rotation,
                             shared ? *shared : phase());
                    emit("back.png", offset, false, Plant::Foliage, -1.0f, rotation,
                         shared ? *shared : phase());
                };
                auto emitStem = [&](String const& key, Vec2F offset, bool structural, float z,
                                    Plant::RotationType rotation, float rotationPhase) {
                    emit(Star::format("{}.png", key), offset, structural, Plant::Stem, z, rotation,
                         rotationPhase);
                };
                auto const& base = pick();
                Vec2F offset(0.125f, ceiling ? 0.75f : 0.25f);
                emitStem(base, offset, true, 0.0f, Plant::DontRotate, phase());
                emitLeaves(base, offset, Plant::RotateLeaves);
                offset += Vec2F(0.5f, 1.0f);
                float branchY = offset.y();
                int height = static_cast<int>(3 + local.uniform_uint(3));
                ++segment;
                for (int i = 0; i < height; ++i, ++segment) {
                    auto const& stem = pick();
                    offset += Vec2F(0.125f, 0.25f);
                    emitStem(stem, offset, true, 1.0f, Plant::DontRotate, phase());
                    emitLeaves(stem, offset, Plant::RotateLeaves);
                    offset += Vec2F(0.5f, 1.0f);
                    while (offset.y() >= branchY) {
                        auto const& branch = pick();
                        if (offset.y() < branchY + 1.0f)
                            break;
                        if (!local.uniform_uint(2 + i)) {
                            branchY += 2.0 / static_cast<float>(1 + local.uniform_uint(4));
                            continue;
                        }
                        auto branchOffset = Vec2F(offset.x() + 0.125f, branchY + 0.25f);
                        auto branchPhase = phase();
                        emitStem(branch, branchOffset, false, 0.0f, Plant::RotateBranch,
                                 branchPhase);
                        branchY += 2.0f;
                        emitLeaves(branch, branchOffset, Plant::RotateLeaves, branchPhase);
                    }
                }
                auto const& crown = pick();
                offset += Vec2F(0.125f, 0.25f);
                auto crownPhase = phase();
                emitStem(crown, offset, false, 0.0f, Plant::RotateCrownBranch, crownPhase);
                emitLeaves(crown, offset, Plant::RotateCrownLeaves, crownPhase);
                std::sort(expected.begin(), expected.end(),
                          [](auto const& a, auto const& b) { return a.zLevel < b.zLevel; });
                struct DrawSink final : NullRenderCallback {
                    List<Drawable> drawables;
                    std::expected<void, StarException>
                    add_drawable(Drawable drawable, EntityRenderLayer layer) override {
                        EXPECT_EQ(layer, RENDER_LAYER_PLANT);
                        drawables.push_back(std::move(drawable));
                        return {};
                    }
                };

                auto plant = Plant::create(root, config, TREE_SEED);
                ASSERT_TRUE(plant) << plant.error().what();
                auto pieces = (*plant)->pieces();
                ASSERT_EQ(pieces.size(), expected.size());
                for (std::size_t i = 0; i < pieces.size(); ++i) {
                    SCOPED_TRACE(i);
                    EXPECT_EQ(pieces[i].image, expected[i].image);
                    EXPECT_EQ(pieces[i].offset, expected[i].offset);
                    EXPECT_EQ(pieces[i].segmentIdx, expected[i].segmentIdx);
                    EXPECT_EQ(pieces[i].structuralSegment, expected[i].structuralSegment);
                    EXPECT_EQ(pieces[i].kind, expected[i].kind);
                    EXPECT_EQ(pieces[i].zLevel, expected[i].zLevel);
                    EXPECT_EQ(pieces[i].rotationType, expected[i].rotationType);
                    EXPECT_EQ(pieces[i].rotationOffset, expected[i].rotationOffset);
                }
                ASSERT_TRUE((*plant)->set_tile_position(Vec2I(11, 5)));
                DrawSink firstFrame, repeatedFrame;
                ASSERT_TRUE((*plant)->render(firstFrame));
                ASSERT_TRUE((*plant)->render(repeatedFrame));
                ASSERT_EQ(firstFrame.drawables.size(), pieces.size());
                EXPECT_EQ(firstFrame.drawables, repeatedFrame.drawables);
                for (std::size_t i = 0; i < pieces.size(); ++i) {
                    auto const& piece = pieces[i];
                    auto drawable = Drawable::make_image(**metadata, piece.imagePath,
                                                         1.0f / TILE_PIXELS, false, piece.offset);
                    ASSERT_TRUE(drawable) << drawable.error().what();
                    auto size = Vec2F(piece.imageSize) / TILE_PIXELS;
                    if (piece.rotationType == Plant::RotateCrownBranch ||
                        piece.rotationType == Plant::RotateCrownLeaves) {
                        drawable->rotate(0.0f, piece.offset + Vec2F(size.x() / 2.0f, 0));
                        drawable->translate(Vec2F(0, -0.40f));
                    } else if (piece.rotationType != Plant::DontRotate) {
                        drawable->rotate(0.0f, piece.offset + size / 2.0f);
                    }
                    drawable->translate(Vec2F(11, 5));
                    EXPECT_EQ(firstFrame.drawables[i], *drawable);
                }
                EXPECT_EQ(root.random().next_u64(), wind.next_u64());
                EXPECT_TRUE((*plant)->ephemeral());
                EXPECT_EQ((*plant)->primary_root(), Vec2I(0, ceiling ? 1 : -1));
                auto stored = (*plant)->disk_store();
                ASSERT_TRUE(stored) << stored.error().what();
                auto sapling = stored->get("saplingDropConfig");
                ASSERT_TRUE(sapling);
                EXPECT_EQ(*sapling, (Json(JsonObject{
                                        {"stemName", config.stemName},
                                        {"foliageName", config.foliageName},
                                        {"stemHueShift", config.stemHueShift},
                                        {"foliageHueShift", config.foliageHueShift},
                                    })));
            }
        }

        root.random().seed(ROOT_SEED);
        GrassVariant grass;
        grass.directory = "/";
        grass.images = {"a.png", "c.png"};
        grass.ceiling = true;
        RandomSource grassOracle(TREE_SEED);
        auto grassImage = grass.images[grassOracle.uniform_uint(grass.images.size() - 1)];
        auto grassPlant = Plant::create(root, grass, TREE_SEED);
        ASSERT_TRUE(grassPlant) << grassPlant.error().what();
        auto grassPieces = (*grassPlant)->pieces();
        ASSERT_EQ(grassPieces.size(), 1u);
        EXPECT_EQ(grassPieces.front().image, Star::format("/{}?hueshift=0", grassImage));
        EXPECT_EQ(grassPieces.front().offset, Vec2F(0.0f, 0.75f));
        EXPECT_TRUE(grassPieces.front().structuralSegment);

        BushVariant bush;
        bush.directory = "/";
        bush.shapes = {{"a.png", {"back.png", "front.png"}}, {"b.png", {"front.png", "back.png"}}};
        bush.ceiling = true;
        RandomSource bushOracle(TREE_SEED);
        auto const& shape = bush.shapes[bushOracle.uniform_uint(bush.shapes.size() - 1)];
        auto bushPlant = Plant::create(root, bush, TREE_SEED);
        ASSERT_TRUE(bushPlant) << bushPlant.error().what();
        auto bushPieces = (*bushPlant)->pieces();
        ASSERT_EQ(bushPieces.size(), 2u);
        EXPECT_EQ(bushPieces.front().image, Star::format("/{}?hueshift=0", shape.image));
        EXPECT_EQ(bushPieces.front().offset, Vec2F(0.0f, 0.75f));
        auto const& mod = shape.mods[bushOracle.uniform_uint(shape.mods.size() - 1)];
        EXPECT_EQ(bushPieces.back().image, Star::format("/{}?hueshift=0", mod));
        EXPECT_EQ(bushPieces.back().offset, bushPieces.front().offset);
        EXPECT_FALSE(bushPieces.back().structuralSegment);
        for (auto& shape : bush.shapes)
            shape.mods.clear();
        auto bareBush = Plant::create(root, bush, TREE_SEED);
        ASSERT_TRUE(bareBush) << bareBush.error().what();
        EXPECT_EQ((*bareBush)->pieces().size(), 1u);
        EXPECT_EQ(root.random().next_u64(), RandomSource(ROOT_SEED).next_u64());

        auto malformed = variant;
        auto invalidHeight =
            variant.stemSettings.set("middleMaxSize", std::numeric_limits<std::int64_t>::max());
        ASSERT_TRUE(invalidHeight);
        malformed.stemSettings = *invalidHeight;
        EXPECT_FALSE(Plant::create(root, malformed, TREE_SEED));
        for (double height : {0.0, -1.0, 1.0e-12}) {
            auto invalidBranch =
                variant.stemSettings
                    .set("branch",
                         JsonObject{
                             {"bad", JsonObject{{"image", "a.png"},
                                                {"attachment",
                                                 JsonObject{{"h", height}, {"bx", 0}, {"by", 0}}}}},
                         });
            ASSERT_TRUE(invalidBranch);
            malformed.stemSettings = *invalidBranch;
            EXPECT_FALSE(Plant::create(root, malformed, TREE_SEED));
        }
    });

const GameTestRegistration OBJECT_CURSOR_PREVIEW_RANDOM_ISOLATION(
    "AssetsTest", "ObjectCursorPreviewColdAndWarmCachesPreserveGameplayRandom",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = fixture.root_settings();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto isolatedRoot = Root::create(std::move(settings));
        ASSERT_TRUE(isolatedRoot) << isolatedRoot.error().what();
        auto& root = **isolatedRoot;
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto files = (*assets)->scan_extension("object");
        ASSERT_TRUE(files) << files.error().what();
        String objectName;
        for (auto const& path : files->get()) {
            auto config = (*assets)->json(path.string());
            ASSERT_TRUE(config) << config.error().what();
            auto flickering = config->contains("flickerPeriod");
            ASSERT_TRUE(flickering);
            if (*flickering) {
                auto name = config->get<String>("objectName");
                ASSERT_TRUE(name);
                objectName = std::move(*name);
                break;
            }
        }
        ASSERT_FALSE(objectName.empty())
            << "The installed assets must supply a flickering object for this regression";
        SCOPED_TRACE(objectName.utf8());

        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        (*world)->set_spawning_enabled(false);
        Vec2I const position(1024, 1024);
        ASSERT_TRUE(
            (*world)->generate_region(RectI::with_size(position - Vec2I(64, 64), Vec2I(128, 128))));

        // There is no UniverseServer or world thread. Finish world/database setup
        // before seeding, and use a fresh database so the first preview really
        // parses the installed config, including its randomized light flicker.
        for (auto direction : {Direction::Left, Direction::Right}) {
            auto database = root.content().construct<ObjectDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            constexpr std::uint64_t SEED = 0x435552534f525052;
            root.random().seed(SEED);
            RandomSource untouchedGameplay(SEED);
            auto cold = (*database)->cursor_hint_drawables(**world, objectName, position, direction,
                                                           JsonObject{});
            ASSERT_TRUE(cold) << cold.error().what();
            ASSERT_FALSE(cold->drawables.empty());
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64()) << "cold preview";
            auto cachedConfig = (*database)->get_config(objectName);
            ASSERT_TRUE(cachedConfig) << cachedConfig.error().what();
            ASSERT_TRUE((*cachedConfig)->lightFlickering);
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64())
                << "warm config lookup";
            auto warm = (*database)->cursor_hint_drawables(**world, objectName, position, direction,
                                                           JsonObject{});
            ASSERT_TRUE(warm) << warm.error().what();
            EXPECT_EQ(warm->drawables, cold->drawables);
            EXPECT_EQ(warm->placeable, cold->placeable);
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64()) << "warm preview";
        }
    });

const GameTestRegistration OBJECT_EFFECTIVE_ORIENTATION(
    "ObjectDatabase", "CustomOrientationsDrivePlacementPreviewAndEntity", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto isolated = effect_test_root(
            fixture, *directory,
            {{"orientation-effective-open.object", R"({
        "objectName":"orientation-effective-open", "orientations":[
          {"image":"orientation-effective.png","imagePosition":[8,0],"direction":"left"},
          {"image":"orientation-effective.png","imagePosition":[24,0],"direction":"left","anchors":["background"]}
        ]
      })"},
             {"orientation-effective-blocked.object", R"({
        "objectName":"orientation-effective-blocked", "orientations":[
          {"image":"orientation-effective.png","imagePosition":[8,0],"direction":"left","anchors":["background"]},
          {"image":"orientation-effective.png","imagePosition":[24,0],"direction":"left","anchors":["background"]}
        ]
      })"},
             {"orientation-effective.animation",
              R"({"frames":"orientation-effective.png","variants":4,"frameNumber":1})"}},
            true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto database = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Vec2I position(64, 64);
        constexpr auto DIRECTION = Direction::Left;
        String open = "orientation-effective-open";
        String blocked = "orientation-effective-blocked";
        EXPECT_EQ((*database)->can_place_object(**world, position, open), true);
        EXPECT_EQ((*database)->can_place_object(**world, position, blocked), false);

        Json reject = JsonObject{
            {"customOrientations", JsonArray{JsonObject{{"anchors", JsonArray{"background"}}}}}};
        EXPECT_EQ((*database)->can_place_object(**world, position, open, reject), false);
        auto rejected =
            (*database)->create_for_placement(**world, open, position, DIRECTION, reject);
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_FALSE(*rejected);
        auto preview =
            (*database)->cursor_hint_drawables(**world, open, position, DIRECTION, reject);
        ASSERT_TRUE(preview) << preview.error().what();
        EXPECT_FALSE(preview->placeable);
        ASSERT_EQ(preview->drawables.size(), 1u);
        EXPECT_EQ(preview->drawables.front().position,
                  Vec2F(position) + Vec2F(3, 0));  // Database: last affinity.
        auto unplaced = (*database)->create_object(open, reject);
        ASSERT_TRUE(unplaced) << unplaced.error().what();
        auto hint = (*unplaced)->cursor_hint_drawables();
        ASSERT_TRUE(hint) << hint.error().what();
        ASSERT_EQ(hint->size(), 1u);
        EXPECT_EQ(hint->front().position, Vec2F(1, 0));  // Unplaced entity: first affinity.

        auto permit = Json::parse(R"({"customOrientations":[{},{
    "anchors":null, "spaces":[[1,0],[2,0]],
    "particleEmitter":{"emissionRate":1,"particle":{"type":"animated","animation":"orientation-effective.animation"}}
  }]})");
        ASSERT_TRUE(permit);
        constexpr std::uint64_t SEED = 0x6f7269656e746174;
        root.random().seed(SEED);
        RandomSource unchanged(SEED);
        EXPECT_EQ((*database)->can_place_object(**world, position, blocked, *permit), true);
        auto permitted =
            (*database)->cursor_hint_drawables(**world, blocked, position, DIRECTION, *permit);
        ASSERT_TRUE(permitted) << permitted.error().what();
        EXPECT_TRUE(permitted->placeable);
        ASSERT_EQ(permitted->drawables.size(), 1u);
        EXPECT_EQ(permitted->drawables.front().position, Vec2F(position) + Vec2F(3, 0));
        EXPECT_EQ(root.random().next_u64(), unchanged.next_u64())
            << "Selecting an orientation must not sample its particle variant";

        auto placed =
            (*database)->create_for_placement(**world, blocked, position, DIRECTION, *permit);
        ASSERT_TRUE(placed) << placed.error().what();
        ASSERT_TRUE(*placed);
        ASSERT_TRUE((*placed)->init(**world, 1, EntityMode::Master));
        auto detach = make_scope_exit([&] { EXPECT_TRUE((*placed)->uninit()); });
        List<Vec2I> occupied{{1, 0}, {2, 0}};
        EXPECT_EQ((*placed)->spaces(), occupied);
        ASSERT_TRUE((*placed)->set_tile_position(position + Vec2I(2, 0)));
        EXPECT_EQ((*placed)->spaces(), occupied);
        auto entityHint = (*placed)->cursor_hint_drawables();
        ASSERT_TRUE(entityHint) << entityHint.error().what();
        ASSERT_EQ(entityHint->size(), 1u);
        EXPECT_EQ(entityHint->front().position, Vec2F(3, 0));
    });

const GameTestRegistration OBJECT_PLACEHOLDER_RECOVERY(
    "ObjectDatabase", "RestoresMissingModObjectFromSavedPlaceholder", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create temporary object recovery fixture"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove object recovery fixture");
        });
        auto overlay = File::relative_to(*directory, "mod");
        if (!fixture.check(bool(File::create_directory(overlay)), "create object mod directory"))
            return;
        if (!fixture.check(File::write_file(String(R"({"name":"object_recovery_fixture"})"),
                                            File::relative_to(overlay, "_metadata")) &&
                               File::write_file(String(R"({
        "objectName":"object-recovery-probe",
        "hasObjectItem":false,
        "orientations":[{"imageLayers":[]}]
      })"),
                                                File::relative_to(overlay, "recovery.object")),
                           "write the object mod"))
            return;

        auto openRoot = [&](bool withMod) {
            auto settings = fixture.root_settings();
            if (withMod)
                settings.assetSources.push_back(overlay);
            settings.storageDirectory = File::relative_to(*directory, "storage");
            settings.runtimeConfigFile = {};
            settings.logDirectory = {};
            settings.logFile = {};
            settings.includeUGC = false;
            return Root::create(std::move(settings));
        };
        String const objectName = "object-recovery-probe";
        String const placeholderName = "perfectlygenericitem";
        Vec2I const position(37, 91);
        Json originalStore;
        {
            auto root = openRoot(true);
            if (!fixture.check(bool(root),
                               root ? "open root with the object mod" : root.error().what()))
                return;
            auto database = (*root)->content().get<ObjectDatabase>();
            if (!fixture.check(bool(database),
                               database ? "load object catalog" : database.error().what()))
                return;
            auto object =
                (*database)->create_object(objectName, JsonObject{{"shortdescription",
                                                                   "Recovery fixture instance"}});
            if (!fixture.check(bool(object),
                               object ? "instantiate the mod object" : object.error().what()))
                return;
            (*object)->set_unique_id(String("object-recovery-identity"));
            (*object)->set_direction(Direction::Right);
            if (!fixture.check(bool((*object)->set_tile_position(position)),
                               "set original object position"))
                return;
            auto saved = (*object)->disk_store();
            if (!fixture.check(bool(saved),
                               saved ? "save the original object" : saved.error().what()))
                return;
            originalStore = std::move(*saved);
        }

        Json placeholderStore;
        {
            auto root = openRoot(false);
            if (!fixture.check(bool(root),
                               root ? "open root without the object mod" : root.error().what()))
                return;
            auto database = (*root)->content().get<ObjectDatabase>();
            if (!fixture.check(bool(database), database ? "load object catalog without the mod"
                                                        : database.error().what()))
                return;
            if (!fixture.check(!(*database)->is_object(objectName),
                               "the original object asset is absent"))
                return;
            auto placeholder = (*database)->disk_load_object(originalStore);
            if (!fixture.check(bool(placeholder), placeholder
                                                      ? "load missing object as a placeholder"
                                                      : placeholder.error().what()))
                return;
            if (!fixture.check((*placeholder)->config()->name == placeholderName,
                               "missing object loads as a PGI"))
                return;
            auto saved = (*placeholder)->disk_store();
            if (!fixture.check(bool(saved), saved ? "save the placeholder" : saved.error().what()))
                return;
            placeholderStore = std::move(*saved);
            auto parameters = placeholderStore.get("parameters");
            if (!fixture.check(parameters &&
                                   parameters->get("genericItemStorage") == originalStore &&
                                   placeholderStore.contains("genericItemStorage") == false,
                               "the placeholder stores the complete original save only inside "
                               "parameters"))
                return;

            for (bool explicitNull : {false, true}) {
                JsonObject pgiParameters;
                if (explicitNull)
                    pgiParameters["genericItemStorage"] = Json();
                auto generic =
                    (*database)->create_object(placeholderName, std::move(pgiParameters));
                if (!fixture.check(generic && (*generic)->set_tile_position(position),
                                   "prepare a PGI with saved position"))
                    return;
                auto genericStore = (*generic)->disk_store();
                if (!fixture.check(bool(genericStore), "save the PGI"))
                    return;
                auto loaded = (*database)->disk_load_object(*genericStore);
                if (!fixture.check(loaded &&
                                       ((*loaded)->tile_position() == position) != explicitNull,
                                   explicitNull
                                       ? "a null payload takes the fallback path, not the ordinary "
                                         "PGI load"
                                       : "a PGI without a payload loads its own stored state"))
                    return;
            }
        }

        auto root = openRoot(true);
        if (!fixture.check(bool(root),
                           root ? "reopen root with the restored mod" : root.error().what()))
            return;
        auto database = (*root)->content().get<ObjectDatabase>();
        if (!fixture.check(bool(database), database ? "load object catalog with the restored mod"
                                                    : database.error().what()))
            return;
        auto restored = (*database)->disk_load_object(placeholderStore);
        if (!fixture.check(bool(restored),
                           restored ? "restore the saved placeholder" : restored.error().what()))
            return;
        if (!fixture.check((*restored)->config()->name == objectName,
                           "restore the mod object rather than the PGI"))
            return;
        fixture.check((*restored)->disk_store() == originalStore,
                      "restore the original object's complete state and parameters");
    });

const GameTestRegistration OBJECT_TREASURE_CONSUMERS(
    "ObjectTreasureConsumers", "ContainerFillAndDropPrecedence", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto isolated =
            effect_test_root(fixture, *directory, {{"object-treasure-probe.treasurepools", R"({
            "objectTreasureProbe": [[0, {"fill": [{"item": "bandage"}], "poolRounds": 0}]]
        })"}},
                             true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();

        for (bool hasPool : {true, false}) {
            auto object =
                (*objects)->create_object("woodenchest",
                                          JsonObject{{"scripts", JsonArray{}},
                                                     {"slotCount", 3},
                                                     {"initialItems", JsonArray{"plantfibre"}},
                                                     {"treasureSeed", 123},
                                                     {"treasurePools",
                                                      hasPool ? JsonArray{"objectTreasureProbe"}
                                                              : JsonArray{}}});
            ASSERT_TRUE(object) << object.error().what();
            auto chest = as<ContainerObject>(*object);
            ASSERT_TRUE(chest);
            ASSERT_TRUE(chest->set_tile_position({32, 32}));
            auto initialized = chest->init(**world, 1, EntityMode::Master);
            auto uninit = make_scope_exit([&] {
                if (chest->in_world())
                    EXPECT_TRUE(chest->uninit());
            });
            if (hasPool) {
                ASSERT_TRUE(initialized) << initialized.error().what();
            } else {
                ASSERT_FALSE(initialized);
                EXPECT_TRUE(initialized.error().is<JsonException>());
                EXPECT_FALSE(chest->in_world());
            }
            auto const& slots = chest->item_bag()->items();
            ASSERT_EQ(slots.size(), 3u);
            ASSERT_TRUE(slots[0]);
            EXPECT_EQ(slots[0]->name(), String("plantfibre"));
            if (hasPool) {
                ASSERT_TRUE(slots[1]);
                EXPECT_EQ(slots[1]->name(), String("bandage"));
            } else {
                EXPECT_FALSE(slots[1]);
            }
            EXPECT_FALSE(slots[2]);
        }

        auto chair = (*objects)->get_config("woodenchair");
        auto breakItem = ItemDescriptor::create("dirtmaterial", 1);
        auto smashItem = ItemDescriptor::create("copperore", 1);
        ASSERT_TRUE(chair && breakItem && smashItem);
        auto config = std::make_shared<ObjectConfig>(**chair);
        ASSERT_TRUE(config->hasObjectItem);
        config->breakDropOptions = {{*breakItem}};
        config->smashDropOptions = {{*smashItem}};
        auto checkDrops = [&](std::string_view test, bool smash, Json breakPool, Json smashPool,
                              StringList const& expected) {
            SCOPED_TRACE(test);
            auto object = Object::create(root, config,
                                         JsonObject{{"scripts", JsonArray{}},
                                                    {"smashOnBreak", false},
                                                    {"breakDropPool", std::move(breakPool)},
                                                    {"smashDropPool", std::move(smashPool)}});
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->set_tile_position({32, 32}));
            ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
            auto uninit = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
            auto removeDrops = make_scope_exit([&] {
                for (auto id : (*world)->entity_ids())
                    EXPECT_TRUE((*world)->remove_entity(id, false));
            });
            ASSERT_TRUE((*object)->break_object(smash));
            ASSERT_TRUE((*object)->destroy(std::nullopt));
            StringList actual;
            for (auto id : (*world)->entity_ids()) {
                auto drop = as<ItemDrop>((*world)->entity(id));
                ASSERT_TRUE(drop && drop->item());
                actual.push_back(drop->item()->name());
            }
            EXPECT_EQ(actual, expected);
        };
        checkDrops("break options", false, "", 42, {"dirtmaterial"});
        checkDrops("smash options", true, 42, "", {"copperore"});
        checkDrops("break pool overrides options", false, "objectTreasureProbe", 42, {"bandage"});
        checkDrops("smash pool overrides options", true, 42, "objectTreasureProbe", {"bandage"});
        checkDrops("malformed selected pool does not fall through", false, 42, "", {});
        checkDrops("missing selected pool does not fall through", true, "", "missingObjectProbe",
                   {});
        config->breakDropOptions = {List<ItemDescriptor>{}};
        checkDrops("empty option group suppresses fallback", false, "", "", {});
        config->breakDropOptions.clear();
        config->smashDropOptions.clear();
        checkDrops("break fallback", false, "", "", {"woodenchair"});
        checkDrops("smash has no fallback", true, "", "", {});
    });

const GameTestRegistration OBJECT_OPTIONAL_LISTS(
    "ObjectDatabase", "OptionalListsDistinguishMissingFromNull", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto object = [](String name, String fields) {
            return Star::format(R"({{"objectName":"{}","orientations":[{{"imageLayers":[]}}]{}}})",
                                name, fields);
        };
        auto isolated = effect_test_root(
            fixture, *directory,
            {{"absent.object", object("list-absent", "")},
             {"present.object",
              object(
                  "list-present",
                  R"(,"colonyTags":["b","a"],"scripts":["one.lua","/two.lua"],"animationScripts":["anim.lua"])")},
             {"null-tags.object", object("list-null-tags", R"(,"colonyTags":null)")},
             {"null-scripts.object", object("list-null-scripts", R"(,"scripts":null)")},
             {"null-animation.object",
              object("list-null-animation", R"(,"animationScripts":null)")}},
            true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto database = (*isolated)->content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto absent = (*database)->get_config("list-absent");
        ASSERT_TRUE(absent) << absent.error().what();
        EXPECT_TRUE((*absent)->colonyTags.empty());
        EXPECT_TRUE((*absent)->scripts.empty());
        EXPECT_TRUE((*absent)->animationScripts.empty());
        auto present = (*database)->get_config("list-present");
        ASSERT_TRUE(present) << present.error().what();
        EXPECT_EQ((*present)->colonyTags, (StringList{"b", "a"}));
        EXPECT_EQ((*present)->scripts, (StringList{"/one.lua", "/two.lua"}));
        EXPECT_EQ((*present)->animationScripts, StringList{"/anim.lua"});
        for (auto const& name : std::array{String{"list-null-tags"}, String{"list-null-scripts"},
                                           String{"list-null-animation"}}) {
            auto invalid = (*database)->get_config(name);
            ASSERT_FALSE(invalid) << name.utf8();
            EXPECT_TRUE(std::string_view(invalid.error().what()).contains("JsonArray"))
                << invalid.error().what();
        }
    });

const GameTestRegistration OBJECT_CATALOG_RETRY(
    "ObjectDatabase", "ConcurrentReadersShareRetriedConfig", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto isolated = effect_test_root(fixture, *directory, {{"orientation-retry.object", R"({
      "objectName":"orientation-retry", "orientations":[{"imageLayers":[],"frames":0}]
    })"}},
                                         true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto database = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto broken = (*database)->get_config("orientation-retry");
        ASSERT_FALSE(broken);
        EXPECT_TRUE(std::string_view(broken.error().what()).contains("frames"));

        auto path = File::relative_to(*directory, "assets/orientation-retry.object");
        ASSERT_TRUE(File::write_file(String(R"({
      "objectName":"orientation-retry", "orientations":[{"imageLayers":[],"frames":3}]
    })"),
                                     path));
        ASSERT_TRUE(root.hot_reload());
        database = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();

        using Config = std::expected<std::shared_ptr<ObjectConfig>, StarException>;
        std::latch start(1);
        std::array<std::future<Config>, 8> readers;
        for (auto& reader : readers)
            reader = std::async(std::launch::async, [&] {
                start.wait();
                return (*database)->get_config("orientation-retry");
            });
        start.count_down();
        auto first = readers.front().get();
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_EQ((*first)->orientations.size(), 1u);
        EXPECT_EQ((*first)->orientations.front()->frames, 3);
        for (auto& reader : std::span(readers).subspan(1)) {
            auto result = reader.get();
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(*result, *first);
        }
        auto cached = (*database)->get_config("orientation-retry");
        ASSERT_TRUE(cached) << cached.error().what();
        EXPECT_EQ(*cached, *first);
    });

const GameTestRegistration OBJECT_SIGNED_EMISSION_COOLDOWN(
    "ObjectRenderTest", "StockNegativeAndZeroSampledRatesPreserveCooldown", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto isolated = effect_test_root(fixture, *directory, {{"signed-emission-probe.object", R"({
    "objectName":"signed-emission-probe","hasObjectItem":false,"orientations":[{"imageLayers":[]}]
  })"}},
                                         true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();
        auto booster = (*objects)->get_config("boosterflamehuman");
        ASSERT_TRUE(booster) << booster.error().what();
        auto const& emitters = (*booster)->orientations.front()->particleEmitters;
        ASSERT_FALSE(emitters.empty());
        auto const rate = emitters.front().particleEmissionRate;
        auto const variance = emitters.front().particleEmissionRateVariance;
        ASSERT_EQ(rate, 0.4f);
        ASSERT_EQ(variance, 0.5f);
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });

        // Use the same RNG stream as a real emission: eleven particle variance
        // components, then one rate draw. Pick a well-bounded negative sample.
        std::uint64_t seed = 0;
        float sampledVariance = 0.0f;
        std::uint64_t nextRandom = 0;
        for (; seed < 1024; ++seed) {
            RandomSource oracle(seed);
            for (int component = 0; component < 11; ++component)
                (void)oracle.uniform_float();
            auto sample = oracle.uniform_float(-variance, variance);
            ASSERT_TRUE(sample) << sample.error().what();
            if (*sample < -0.45f) {
                sampledVariance = *sample;
                nextRandom = oracle.next_u64();
                break;
            }
        }
        ASSERT_LT(seed, 1024u);

        for (float baseRate : {rate, -sampledVariance}) {
            Json parameters = JsonObject{
                {"customOrientations",
                 JsonArray{JsonObject{{"particleEmitter",
                                       JsonObject{{"emissionRate", baseRate},
                                                  {"emissionVariance", variance},
                                                  {"particle", JsonObject{{"type", "ember"}}}}}}}}};
            auto object = (*objects)->create_object("signed-emission-probe", parameters);
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->set_tile_position({64, 64}));
            ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
            auto uninit = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
            root.random().seed(seed);
            EffectEventSink sink;
            sink.failAt = 0;
            ASSERT_FALSE((*object)->collect_render_events(sink));
            ASSERT_TRUE((*object)->collect_render_events(sink));
            ASSERT_EQ(sink.particles.size(), 1u);
            EXPECT_EQ(root.random().next_u64(), nextRandom);

            if (baseRate == rate) {
                float halfCooldown = -0.5f / (rate + sampledVariance);
                ASSERT_TRUE((*object)->update(halfCooldown, 1));
                ASSERT_TRUE((*object)->collect_render_events(sink));
                EXPECT_EQ(sink.particles.size(), 1u);
                ASSERT_TRUE((*object)->update(halfCooldown, 2));
                ASSERT_TRUE((*object)->collect_render_events(sink));
                EXPECT_EQ(sink.particles.size(), 2u);
            } else {
                // Exact cancellation historically produced an infinite cooldown, not a
                // disabled emitter or a retry every tick. Only an orientation reset re-arms it.
                ASSERT_TRUE((*object)->update(1000.0f, 1));
                ASSERT_TRUE((*object)->collect_render_events(sink));
                EXPECT_EQ(sink.particles.size(), 1u);
                ASSERT_TRUE((*object)->update_orientation());
                ASSERT_TRUE((*object)->collect_render_events(sink));
                EXPECT_EQ(sink.particles.size(), 2u);
            }
        }
    });

const GameTestRegistration DIRECTORY_IGNORE_ORDER(
    "AssetsTest", "DirectoryIgnoreCompilesOnlyReachedCaseInsensitivePartialPatterns",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto branch = File::relative_to(*directory, "branch");
        ASSERT_TRUE(File::create_directory(branch));
        StringList patterns{"^/branch$", "IXE", "[", "("};
        auto build = [&] {
            return DirectoryAssetSource::create(fixture.root().logger(), *directory, patterns);
        };
        auto empty = build();
        ASSERT_TRUE(empty) << empty.error().what();
        EXPECT_EQ((*empty)->size(), 0u);

        ASSERT_TRUE(File::write_file(String("x"), File::relative_to(branch, "mixed.txt")));
        auto masked = build();
        ASSERT_TRUE(masked) << masked.error().what();
        EXPECT_EQ((*masked)->size(), 0u);
        // A directory matching the first pattern must still be descended into.
        ASSERT_TRUE(File::write_file(String("y"), File::relative_to(branch, "keep.txt")));
        auto rejected = build();
        ASSERT_FALSE(rejected);
        auto expectedError = String("/branch/keep.txt").regex_match("[", false, false);
        ASSERT_FALSE(expectedError);
        EXPECT_TRUE(rejected.error().is<StringException>());
        EXPECT_EQ(rejected.error().what(), expectedError.error().what());

        // Built-in metadata exclusions run after user patterns, not before them.
        ASSERT_TRUE(File::remove(File::relative_to(branch, "keep.txt")));
        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(*directory, "_metadata")));
        auto metadataRejected = build();
        ASSERT_FALSE(metadataRejected);
        EXPECT_EQ(metadataRejected.error().what(), expectedError.error().what());
    });

const GameTestRegistration DIRECTORY_INDEX_AND_METADATA(
    "AssetsTest", "DirectoryBorrowsSortedPathsAndUpdatesPreferredMetadataFile",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto preferred = File::relative_to(*directory, "_metadata");
        auto fallback = File::relative_to(*directory, ".metadata");
        ASSERT_TRUE(File::write_file(String(R"({"version":1})"), preferred));
        ASSERT_TRUE(File::write_file(String(R"({"version":0})"), fallback));
        ASSERT_TRUE(File::write_file(String("last"), File::relative_to(*directory, "z")));
        ASSERT_TRUE(File::write_file(String("first"), File::relative_to(*directory, "a")));
        auto created = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(created) << created.error().what();
        auto& source = **created;
        AssetSource const& base = source;
        static_assert(std::same_as<decltype(base.metadata()), JsonObject const&>);
        static_assert(std::same_as<decltype(source.path_view()), std::span<String const>>);

        auto const& metadata = base.metadata();
        EXPECT_EQ(metadata, (JsonObject{{"version", 1}}));
        auto paths = source.path_view();
        ASSERT_EQ(base.size(), 2u);
        ASSERT_EQ(paths.size(), base.size());
        EXPECT_EQ(paths[0], "/a");
        EXPECT_EQ(paths[1], "/z");
        auto snapshot = base.asset_paths();
        ASSERT_EQ(snapshot, (StringList{"/a", "/z"}));
        snapshot.clear();
        std::size_t visited = 0;
        auto visit =
            base.for_each_path([&](String const& path) -> std::expected<void, StarException> {
                EXPECT_LT(visited, paths.size());
                if (visited < paths.size())
                    EXPECT_EQ(std::addressof(path), std::addressof(paths[visited]));
                ++visited;
                return {};
            });
        ASSERT_TRUE(visit) << visit.error().what();
        EXPECT_EQ(visited, paths.size());

        ASSERT_TRUE(source.set_metadata({{"version", 2}}));
        EXPECT_EQ(metadata, (JsonObject{{"version", 2}}));
        auto updated = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(updated) << updated.error().what();
        EXPECT_EQ((*updated)->metadata(), metadata);
        ASSERT_TRUE(source.set_metadata({}));
        auto remaining = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(remaining) << remaining.error().what();
        EXPECT_EQ((*remaining)->metadata(), (JsonObject{{"version", 0}}));
        EXPECT_EQ(source.missing_file_path("/_metadata"), std::optional<String>(preferred));
        EXPECT_FALSE(source.missing_file_path("/.metadata"));
        EXPECT_FALSE(source.missing_file_path("relative"));
    });

const GameTestRegistration DIRECTORY_METADATA_NUMERIC_TYPES(
    "AssetsTest", "DirectoryMetadataDistinguishesDiskRepresentationFromMemoryEquality",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto metadataPath = File::relative_to(*directory, "_metadata");
        ASSERT_TRUE(File::write_file(String(R"({"count":1})"), metadataPath));
        ASSERT_TRUE(File::write_file(String("x"), File::relative_to(*directory, "x")));
        auto created = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(created) << created.error().what();
        auto& source = **created;
        auto const& metadata = source.metadata();
        EXPECT_EQ(metadata, (JsonObject{{"count", 1}}));

        // 1 and 1.0 have identical disk representation in print_json(2, true).
        ASSERT_TRUE(source.set_metadata({{"count", 1.0}}));
        ASSERT_EQ(metadata.get("count")->get().type(), Json::Type::Float);
        auto diskContent = File::read_file_string(metadataPath);
        ASSERT_TRUE(diskContent) << diskContent.error().what();
        EXPECT_EQ(*diskContent, String(R"({"count":1})"));

        // Large integer and scientific notation differ in disk representation.
        ASSERT_TRUE(source.set_metadata({{"large", std::int64_t{1000000000000000}}}));
        diskContent = File::read_file_string(metadataPath);
        ASSERT_TRUE(diskContent) << diskContent.error().what();
        auto parsed = Json::parse_json(*diskContent);
        ASSERT_TRUE(parsed);
        ASSERT_EQ(parsed->get("large")->type(), Json::Type::Int);

        ASSERT_TRUE(source.set_metadata({{"large", 1e15}}));
        diskContent = File::read_file_string(metadataPath);
        ASSERT_TRUE(diskContent) << diskContent.error().what();
        parsed = Json::parse_json(*diskContent);
        ASSERT_TRUE(parsed);
        ASSERT_EQ(parsed->get("large")->type(), Json::Type::Float);

        // Borrowing metadata() reference before update preserves reference stability.
        auto const& borrowed = source.metadata();
        ASSERT_TRUE(source.set_metadata({{"after", "borrow"}}));
        EXPECT_EQ(std::addressof(borrowed), std::addressof(source.metadata()));
        EXPECT_EQ(borrowed, (JsonObject{{"after", "borrow"}}));

        // Write failure preserves old metadata.
        EXPECT_TRUE(File::remove(metadataPath));
        EXPECT_TRUE(File::create_directory(metadataPath));
        auto writeFailure = source.set_metadata({{"fail", true}});
        EXPECT_FALSE(writeFailure);
        EXPECT_EQ(source.metadata(), (JsonObject{{"after", "borrow"}}));
    });

const GameTestRegistration DIRECTORY_ANCESTOR_WARNINGS(
    "AssetsTest", "DirectoryCyclesWarnForEachLexicalAliasAndPropagateLoggingFailure",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto real = File::relative_to(*directory, "real");
        auto deep = File::relative_to(real, "deep");
        ASSERT_TRUE(File::create_directory(real));
        ASSERT_TRUE(File::create_directory(deep));
        ASSERT_TRUE(File::write_file(String("payload"), File::relative_to(deep, "leaf")));
        std::error_code ec;
        std::filesystem::create_directory_symlink(fs_path(real),
                                                  fs_path(File::relative_to(deep, "back")), ec);
        if (ec)
            GTEST_SKIP() << "cannot create directory symlinks here: " << ec.message();
        std::filesystem::create_directory_symlink(fs_path(real),
                                                  fs_path(File::relative_to(*directory, "alias")),
                                                  ec);
        ASSERT_FALSE(ec) << ec.message();

        struct Warnings : LogSink {
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                EXPECT_EQ(level, LogLevel::Warn);
                messages.emplace_back(message);
                if (fail)
                    return std::unexpected(IOException("Directory warning could not be written"));
                return {};
            }
            std::vector<std::string> messages;
            bool fail = false;
        };
        Logger logger;
        logger.remove_stdout_sink();
        auto warnings = std::make_shared<Warnings>();
        logger.add_sink(warnings);
        auto source = DirectoryAssetSource::create(logger, *directory);
        ASSERT_TRUE(source) << source.error().what();
        EXPECT_EQ((*source)->asset_paths(), (StringList{"/alias/deep/leaf", "/real/deep/leaf"}));
        ASSERT_EQ(warnings->messages.size(), 2u);
        for (std::string_view path : {"/alias/deep/back", "/real/deep/back"})
            EXPECT_EQ(std::ranges::count_if(warnings->messages,
                                            [&](auto const& warning) {
                                                return warning.contains(path);
                                            }),
                      1);
        warnings->messages.clear();
        warnings->fail = true;
        auto failed = DirectoryAssetSource::create(logger, *directory);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<IOException>());
        EXPECT_EQ(warnings->messages.size(), 1u);
    });

const GameTestRegistration ASSETS_SYMLINK_LOOP_IS_NOT_FOLLOWED(
    "AssetsTest", "SymlinkLoopIsNotFollowed", [](GameTest& fixture) {
        // A link back to an ancestor must not make asset scanning fail with ELOOP.
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto tempDir = std::move(*directory);
        auto finallyGuard =
            make_scope_exit([&tempDir]() { EXPECT_TRUE(File::remove_all(tempDir)); });

        std::error_code ec;
        std::filesystem::create_directories(fs_path(File::relative_to(tempDir, "real")), ec);
        ASSERT_FALSE(ec) << ec.message();
        ASSERT_TRUE(
            File::write_file(String("data"),
                             File::relative_to(File::relative_to(tempDir, "real"), "asset.txt")));
        std::filesystem::create_directory_symlink(fs_path(File::relative_to(tempDir, "real")),
                                                  fs_path(File::relative_to(tempDir, "link")), ec);
        if (ec)
            GTEST_SKIP() << "cannot create directory symlinks here: " << ec.message();
        std::filesystem::create_directory_symlink(fs_path(tempDir),
                                                  fs_path(File::relative_to(tempDir, "loop")), ec);
        if (ec)
            GTEST_SKIP() << "cannot create directory symlinks here: " << ec.message();

        auto source = DirectoryAssetSource::create(fixture.root().logger(), tempDir);
        ASSERT_TRUE(source);
        auto paths = (*source)->asset_paths();
        auto real = paths.contains("/real/asset.txt");
        ASSERT_TRUE(real);
        EXPECT_TRUE(*real);
        auto sibling = paths.contains("/link/asset.txt");
        ASSERT_TRUE(sibling);
        EXPECT_TRUE(*sibling);
        auto loopReal = paths.contains("/loop/real/asset.txt");
        ASSERT_TRUE(loopReal);
        EXPECT_FALSE(*loopReal);
        auto loopSibling = paths.contains("/loop/link/asset.txt");
        ASSERT_TRUE(loopSibling);
        EXPECT_FALSE(*loopSibling);
    });

const GameTestRegistration ASSET_METADATA_LENGTHS(
    "AssetsTest", "MetadataLengthsStayFreshAndRejectMissingOrReplacedFiles", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "mutable.json");
        ASSERT_TRUE(File::write_file(String("{}"), path));
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(source);
        auto size = (*source)->file_size("/mutable.json");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, 2);
        EXPECT_FALSE((*source)->file_size("/MUTABLE.json"));
        EXPECT_FALSE((*source)->file_size("/../mutable.json"));
        EXPECT_FALSE((*source)->file_size("/"));
        auto added = File::relative_to(*directory, "unindexed.txt");
        ASSERT_TRUE(File::write_file(String("not enumerated"), added));
        EXPECT_FALSE((*source)->file_size("/unindexed.txt"));
        EXPECT_EQ((*source)->read("/unindexed.txt"), ByteArray::from_string("not enumerated"));
        std::array<String, 7> requests{"/mutable.json", "/missing",         "/mutable.json",
                                       "/MUTABLE.json", "/../mutable.json", "/",
                                       "/unindexed.txt"};
        expect_batch_matches_scalar(**source, requests);

        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(fixture.root().logger(), fixture.root().random(),
                                     fixture.root().log_map(), settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_TRUE((*assets)->json("/mutable.json"));
        String replacement(R"({"recovered":42})");
        ASSERT_TRUE(File::write_file(replacement, path));
        (*assets)->hot_reload();
        size = (*source)->file_size("/mutable.json");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, static_cast<StreamOffset>(replacement.utf8_size()));
        expect_batch_matches_scalar(**source, requests);
        auto recovered = (*assets)->json("/mutable.json");
        ASSERT_TRUE(recovered);
        EXPECT_EQ(recovered->get<std::int64_t>("recovered"), 42);

        ASSERT_TRUE(File::remove(path));
        auto missing = (*source)->file_size("/mutable.json");
        ASSERT_FALSE(missing);
        EXPECT_TRUE(missing.error().is<IOException>());
        expect_batch_matches_scalar(**source, requests);
        std::error_code ec;
        ASSERT_TRUE(std::filesystem::create_directory(fs_path(path), ec));
        ASSERT_FALSE(ec) << ec.message();
        auto replaced = (*source)->file_size("/mutable.json");
        ASSERT_FALSE(replaced);
        EXPECT_TRUE(replaced.error().is<IOException>());
        EXPECT_FALSE((*source)->open("/mutable.json"));
        expect_batch_matches_scalar(**source, requests);
        ASSERT_TRUE(std::filesystem::remove(fs_path(path), ec));
        ASSERT_FALSE(ec) << ec.message();
        ASSERT_TRUE(File::write_file(String("{}"), path));
        size = (*source)->file_size("/mutable.json");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, 2);
        expect_batch_matches_scalar(**source, requests);
        (*assets)->hot_reload();
        EXPECT_TRUE((*assets)->json("/mutable.json"));

        MemoryAssetSource memory("metadata-test");
        memory.set("/bytes", ByteArray(std::span("one\0two", 7)));
        memory.set("/image", Image(3, 2, PixelFormat::RGBA32));
        auto bytesSize = memory.file_size("/bytes");
        ASSERT_TRUE(bytesSize);
        EXPECT_EQ(*bytesSize, 7);
        auto imageSize = memory.file_size("/image");
        ASSERT_TRUE(imageSize);
        EXPECT_EQ(*imageSize, 24);
        std::array<String, 4> memoryRequests{"/bytes", "/missing", "/image", "/bytes"};
        expect_batch_matches_scalar(memory, memoryRequests);
        auto snapshot = memory.asset_paths();
        std::size_t visited = 0;
        auto stopAfterFirst = [&, token = std::make_unique<int>(7)](
                                  String const& path) -> std::expected<void, StarException> {
            EXPECT_EQ(path, snapshot.front());
            EXPECT_EQ(*token, 7);
            ++visited;
            return std::unexpected(AssetSourceException("stop enumerating"));
        };
        auto stopped = memory.for_each_path(stopAfterFirst);
        ASSERT_FALSE(stopped);
        EXPECT_TRUE(stopped.error().is<AssetSourceException>());
        EXPECT_EQ(visited, 1u);
        for (auto const& assetPath : snapshot) {
            auto reader = memory.open(assetPath);
            ASSERT_TRUE(reader);
            auto readerSize = (*reader)->size();
            ASSERT_TRUE(readerSize);
            auto metadataSize = memory.file_size(assetPath);
            ASSERT_TRUE(metadataSize);
            EXPECT_EQ(*metadataSize, *readerSize);
        }
        memory.set("/bytes", ByteArray{});
        bytesSize = memory.file_size("/bytes");
        ASSERT_TRUE(bytesSize);
        EXPECT_EQ(*bytesSize, 0);
        expect_batch_matches_scalar(memory, memoryRequests);
        ASSERT_TRUE(memory.erase("/bytes"));
        EXPECT_FALSE(memory.file_size("/bytes"));
        expect_batch_matches_scalar(memory, memoryRequests);
    });

const GameTestRegistration PACKED_STREAMED_BUILD(
    "AssetsTest", "PackedBuildStreamsExactBytesInProgressOrderBeforeReplacement",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto input = File::relative_to(*directory, "input");
        ASSERT_TRUE(File::create_directory(input));
        ByteArray large;
        large.resize(145123);
        for (std::size_t i = 0; i < large.size(); ++i)
            large.span()[i] = static_cast<char>(i % 251);
        auto first = File::relative_to(input, "Mixed.TXT");
        auto second = File::relative_to(input, "A.bin");
        auto laterPayload = std::span("after\0capture", 13);
        ASSERT_TRUE(File::write_file(large, first));
        ASSERT_TRUE(File::write_file(std::span("a\0b", 3), second));
        ASSERT_TRUE(File::write_file(ByteArray{}, File::relative_to(input, "empty")));
        ASSERT_TRUE(File::write_file(String(R"({"name":"archive"})"),
                                     File::relative_to(input, "_metadata")));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), input);
        ASSERT_TRUE(source);
        auto target = File::relative_to(*directory, "target.pak");
        ASSERT_TRUE(File::write_file(String("previous"), target));
        StringList visited;
        auto progress = [&](std::size_t i, std::size_t total, String const& filename,
                            String const& path) -> std::expected<void, StarException> {
            EXPECT_EQ(i, visited.size());
            EXPECT_EQ(total, 3u);
            visited.push_back(path);
            EXPECT_EQ((*source)->to_filesystem(path), filename);
            EXPECT_EQ(File::read_file_string(target), String("previous"));
            if (i == 0) {
                auto changed = File::write_file(String("changed after capture"), filename);
                if (!changed)
                    return changed;
                return File::write_file(laterPayload, second);
            }
            return {};
        };
        ASSERT_TRUE(PackedAssetSource::build(**source, target, {"TXT", "txt", "bIN"}, progress));
        EXPECT_EQ(visited, (StringList{"/Mixed.TXT", "/A.bin", "/empty"}));

        // Independent construction of the legacy header, raw payloads and map.
        DataStreamBuffer expected;
        std::uint64_t next = 16 + large.size();
        ASSERT_TRUE(expected.write_data(std::span("SBAsset6", 8)));
        ASSERT_TRUE(expected.write(next + laterPayload.size()));
        ASSERT_TRUE(expected.write_data(large.span()));
        ASSERT_TRUE(expected.write_data(laterPayload));
        ASSERT_TRUE(expected.write_data(std::span("INDEX", 5)));
        ASSERT_TRUE(expected.write((*source)->metadata()));
        StringMap<std::pair<std::uint64_t, std::uint64_t>> index;
        ASSERT_TRUE(index.add("/Mixed.TXT", {16, large.size()}));
        ASSERT_TRUE(index.add("/A.bin", {next, laterPayload.size()}));
        ASSERT_TRUE(index.add("/empty", {next + laterPayload.size(), 0}));
        ASSERT_TRUE(expected.write(index));
        EXPECT_EQ(File::read_file(target), expected.data());
        auto packed = PackedAssetSource::create(target);
        ASSERT_TRUE(packed);
        EXPECT_EQ((*packed)->read("/Mixed.TXT"), large);
        EXPECT_EQ((*packed)->read("/empty"), ByteArray{});
        StringList enumerated;
        ASSERT_TRUE(
            (*packed)->for_each_path([&](String const& path) -> std::expected<void, StarException> {
                enumerated.push_back(path);
                return {};
            }));
        EXPECT_EQ(enumerated, (*packed)->asset_paths());
        EXPECT_EQ((*packed)->size(), enumerated.size());

        auto reader = (*packed)->open("/Mixed.TXT");
        ASSERT_TRUE(reader);
        ASSERT_TRUE((*reader)->seek(2, IOSeek::End));
        auto start = static_cast<StreamOffset>(large.size() - 2);
        EXPECT_EQ((*reader)->pos(), start);
        EXPECT_FALSE((*reader)->seek(-1));
        EXPECT_EQ((*reader)->pos(), start);
        auto writable = File::open(target, IOMode::ReadWrite);
        ASSERT_TRUE(writable);
        ASSERT_TRUE((*writable)->resize(next - 1));
        std::array<char, 2> tail;
        EXPECT_FALSE((*reader)->read(tail));
        EXPECT_EQ((*reader)->pos(), start);
        ASSERT_TRUE((*writable)->close());
    });

const GameTestRegistration PACKED_BUILD_FOLDED_TIES(
    "AssetsTest", "PackedBuildKeepsLegacyOrderForEquivalentFoldedPaths", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto input = File::relative_to(*directory, "input");
        ASSERT_TRUE(File::create_directory(input));

        std::map<String, std::array<char, 1>> payloads;
        for (std::size_t mask = 0; mask < 64; ++mask) {
            std::string name = "abcdef.txt";
            for (std::size_t bit = 0; bit < 6; ++bit)
                if (mask & (std::size_t{1} << bit))
                    name[bit] = "ABCDEF"[bit];
            auto filename = File::relative_to(input, String(name));
            auto exists = File::exists(filename);
            ASSERT_TRUE(exists);
            if (*exists)
                GTEST_SKIP() << "case variants are not distinct in the fixture directory";
            auto payload = std::array{static_cast<char>(mask)};
            ASSERT_TRUE(File::write_file(payload, filename));
            payloads.emplace(String("/" + name), payload);
        }
        auto binaryPayload = std::array{'!'};
        ASSERT_TRUE(File::write_file(binaryPayload, File::relative_to(input, "z.BIN")));
        payloads.emplace("/z.BIN", binaryPayload);
        auto source = DirectoryAssetSource::create(fixture.root().logger(), input);
        ASSERT_TRUE(source);

        // An unstable sort can permute equivalent keys; use the legacy records on this STL
        // rather than assuming lexical order or baking in one platform's tie permutation.
        struct LegacyEntry {
            String path;
            std::size_t order;
            String foldedPath;
        };
        std::vector<LegacyEntry> legacyEntries;
        for (auto const& path : (*source)->path_view()) {
            auto folded = path.to_lower();
            ASSERT_TRUE(folded);
            legacyEntries.push_back({path, path == "/z.BIN" ? 0u : 1u, std::move(*folded)});
        }
        std::sort(legacyEntries.begin(), legacyEntries.end(),
                  [](LegacyEntry const& a, LegacyEntry const& b) {
                      return std::tie(a.order, a.foldedPath) < std::tie(b.order, b.foldedPath);
                  });

        StringList expectedProgress;
        DataStreamBuffer expected;
        ASSERT_TRUE(expected.write_data(std::span("SBAsset6", 8)));
        std::uint64_t offset = 16;
        ASSERT_TRUE(expected.write(offset + legacyEntries.size()));
        StringMap<std::pair<std::uint64_t, std::uint64_t>> index;
        for (auto const& entry : legacyEntries) {
            expectedProgress.push_back(entry.path);
            ASSERT_TRUE(expected.write_data(payloads.at(entry.path)));
            ASSERT_TRUE(index.add(entry.path, {offset++, 1}));
        }
        ASSERT_TRUE(expected.write_data(std::span("INDEX", 5)));
        ASSERT_TRUE(expected.write((*source)->metadata()));
        ASSERT_TRUE(expected.write(index));

        StringList visited;
        auto progress = [&](std::size_t, std::size_t, String const&,
                            String const& path) -> std::expected<void, StarException> {
            visited.push_back(path);
            return {};
        };
        auto target = File::relative_to(*directory, "target.pak");
        ASSERT_TRUE(PackedAssetSource::build(**source, target, {"BIN", "bIn", "TXT"}, progress));
        EXPECT_EQ(visited, expectedProgress);
        EXPECT_EQ(File::read_file(target), expected.data());
    });

const GameTestRegistration PACKED_BUILD_ROLLBACK(
    "AssetsTest", "PackedBuildDiscardsOnlyItsStageOnCallbackAndInputErrors", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto input = File::relative_to(*directory, "input");
        ASSERT_TRUE(File::create_directory(input));
        auto a = File::relative_to(input, "a");
        auto b = File::relative_to(input, "b");
        ASSERT_TRUE(File::write_file(String("old"), a));
        ASSERT_TRUE(File::write_file(String("two"), b));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), input);
        ASSERT_TRUE(source);
        auto target = File::relative_to(*directory, "target.pak");
        auto stage = target + ".new";
        ASSERT_TRUE(PackedAssetSource::build(**source, target));
        auto original = File::read_file(target);
        ASSERT_TRUE(original);
        ASSERT_TRUE(File::write_file(String("replacement"), a));
        std::size_t calls = 0;
        auto stop = [&](std::size_t, std::size_t, String const&,
                        String const& path) -> std::expected<void, StarException> {
            ++calls;
            EXPECT_EQ(path, "/a");
            return std::unexpected(AssetSourceException("stop packing"));
        };
        auto failed = PackedAssetSource::build(**source, target, {}, stop);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<AssetSourceException>());
        EXPECT_EQ(calls, 1u);
        EXPECT_EQ(File::read_file(target), *original);
        EXPECT_EQ(File::exists(stage), false);

        ASSERT_TRUE(File::write_file(String("not ours"), stage));
        EXPECT_FALSE(PackedAssetSource::build(**source, target, {}, stop));
        EXPECT_EQ(calls, 1u);
        EXPECT_EQ(File::read_file_string(stage), String("not ours"));
        EXPECT_EQ(File::read_file(target), *original);
        ASSERT_TRUE(File::remove(stage));

        ASSERT_TRUE(File::remove(b));
        EXPECT_FALSE(PackedAssetSource::build(**source, target));
        EXPECT_EQ(File::read_file(target), *original);
        EXPECT_EQ(File::exists(stage), false);
        ASSERT_TRUE(File::remove(target));
        EXPECT_FALSE(PackedAssetSource::build(**source, target));
        EXPECT_EQ(File::exists(target), false);
        EXPECT_EQ(File::exists(stage), false);
    });

const GameTestRegistration PACKED_INDEX_BOUNDARIES(
    "AssetsTest", "PackedIndexCrossesBuffersAndIgnoresTrailingData", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "index.pak");
        DataStreamBuffer pack;
        ASSERT_TRUE(pack.write_data(std::span("SBAsset6", 8)));
        ASSERT_TRUE(pack.write(std::uint64_t{17}));
        ASSERT_TRUE(pack.write_data(std::span("x", 1)));
        ASSERT_TRUE(pack.write_data(std::span("INDEX", 5)));
        String text(std::string(12000, 'z'));
        ASSERT_TRUE(pack.write(JsonObject{{"notes", text}}));
        StringMap<std::pair<std::uint64_t, std::uint64_t>> entries;
        for (int i = 0; i < 1000; ++i)
            entries[Star::format("/item-{}", i)] = {16, 1};
        ASSERT_TRUE(pack.write(entries));
        auto encoded = pack.take_data();
        auto indexEnd = encoded.size();
        encoded.resize(indexEnd + 40000, '!');
        ASSERT_TRUE(File::write_file(encoded, path));
        auto source = PackedAssetSource::create(path);
        ASSERT_TRUE(source) << source.error().what();
        EXPECT_EQ((*source)->metadata().value("notes"), Json(text));
        EXPECT_EQ((*source)->size(), entries.size());
        EXPECT_EQ((*source)->read("/item-999"), ByteArray::from_string("x"));
        source->reset();
        encoded.resize(indexEnd - 1);
        ASSERT_TRUE(File::write_file(encoded, path));
        EXPECT_FALSE(PackedAssetSource::create(path));
    });

const GameTestRegistration PACKED_METADATA_LENGTHS(
    "AssetsTest", "PackedMetadataLengthsValidateFreshExtentAndMalformedEntries",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto original = File::relative_to(*directory, "original");
        std::error_code ec;
        ASSERT_TRUE(std::filesystem::create_directory(fs_path(original), ec));
        ASSERT_FALSE(ec) << ec.message();
        ASSERT_TRUE(File::write_file(String(std::string_view("one\0two", 7)),
                                     File::relative_to(original, "binary")));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), original);
        ASSERT_TRUE(source);
        auto packedPath = File::relative_to(*directory, "assets.pak");
        ASSERT_TRUE(PackedAssetSource::build(**source, packedPath));
        auto originalBytes = File::read_file(packedPath);
        ASSERT_TRUE(originalBytes);
        auto packed = PackedAssetSource::create(packedPath);
        ASSERT_TRUE(packed);
        auto size = (*packed)->file_size("/binary");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, 7);
        EXPECT_FALSE((*packed)->file_size("/missing"));
        std::array<String, 4> requests{"/binary", "/missing", "/binary", "/BINARY"};
        expect_batch_matches_scalar(**packed, requests);
        expect_batch_matches_scalar(**packed, std::array<String, 2>{"/missing", "/BINARY"});
        expect_batch_matches_scalar(**packed, std::array<String, 2>{"/binary", "/missing"});
        expect_batch_matches_scalar(**packed, std::array<String, 2>{"/missing", "/binary"});
        std::array<String, 2> duplicatePaths{"/binary", "/binary"};
        std::array<std::reference_wrapper<String const>, 2>
            duplicateRequests{std::cref(duplicatePaths[0]), std::cref(duplicatePaths[1])};
        auto beforeTruncation = (*packed)->file_sizes(duplicateRequests);
        ASSERT_EQ(beforeTruncation.size(), duplicateRequests.size());
        ASSERT_TRUE(beforeTruncation[0]);
        ASSERT_TRUE(beforeTruncation[1]);
        auto payload = (*packed)->read("/binary");
        ASSERT_TRUE(payload);
        EXPECT_EQ(*payload, ByteArray(std::span("one\0two", 7)));
        auto stream = (*packed)->open("/binary");
        ASSERT_TRUE(stream);
        ASSERT_TRUE((*stream)->seek(2));
        auto cloned = (*stream)->clone();
        ASSERT_TRUE(cloned);
        std::array<char, 3> part{'!', '!', '!'};
        EXPECT_FALSE((*cloned)->read_absolute(-1, part));
        EXPECT_FALSE((*cloned)->read_absolute(8, part));
        EXPECT_EQ((*cloned)->read_absolute(7, part), 0u);
        EXPECT_EQ((*cloned)->read_absolute(6, part), 1u);
        EXPECT_EQ((std::array<char, 3>{'o', '!', '!'}), part);
        EXPECT_EQ((*packed)->read("/binary"), *payload);
        EXPECT_EQ((*stream)->pos(), 2);
        EXPECT_EQ((*cloned)->pos(), 2);
        EXPECT_EQ((*stream)->read_bytes(5), ByteArray(std::span("e\0two", 5)));
        EXPECT_EQ((*cloned)->pos(), 2);
        stream->reset();
        EXPECT_EQ((*cloned)->read_bytes(5), ByteArray(std::span("e\0two", 5)));
        auto writable = File::open(packedPath, IOMode::ReadWrite);
        ASSERT_TRUE(writable);
        ASSERT_TRUE((*writable)->resize(22));  // Asset starts at 16 and needs seven bytes.
        auto truncated = (*packed)->file_size("/binary");
        ASSERT_FALSE(truncated);
        EXPECT_TRUE(truncated.error().is<AssetSourceException>());
        expect_batch_matches_scalar(**packed, requests);
        auto duringTruncation = (*packed)->file_sizes(duplicateRequests);
        ASSERT_EQ(duringTruncation.size(), duplicateRequests.size());
        EXPECT_FALSE(duringTruncation[0]);
        EXPECT_FALSE(duringTruncation[1]);
        // A snapshot is the captured extent of one call, not a cross-call cache
        // and not a promise that the corresponding payload remains immutable.
        EXPECT_EQ(*beforeTruncation[0], 7);
        EXPECT_EQ(*beforeTruncation[1], 7);
        EXPECT_FALSE((*cloned)->read_absolute(5, part));
        EXPECT_EQ((*cloned)->pos(), 7);  // The preceding sequential read reached EOF.
        EXPECT_FALSE((*packed)->open("/binary"));
        EXPECT_FALSE((*packed)->read("/binary"));
        EXPECT_FALSE(PackedAssetSource::create(packedPath));
        ASSERT_TRUE((*writable)->close());
        ASSERT_TRUE(File::write_file(*originalBytes, packedPath));
        size = (*packed)->file_size("/binary");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, 7);
        EXPECT_TRUE((*packed)->read("/binary"));
        expect_batch_matches_scalar(**packed, requests);
        auto afterRecovery = (*packed)->file_sizes(duplicateRequests);
        ASSERT_EQ(afterRecovery.size(), duplicateRequests.size());
        ASSERT_TRUE(afterRecovery[0]);
        ASSERT_TRUE(afterRecovery[1]);
        EXPECT_EQ(*afterRecovery[0], 7);
        EXPECT_EQ(*afterRecovery[1], 7);
        packed->reset();
        ASSERT_TRUE((*cloned)->seek(0));
        EXPECT_EQ((*cloned)->read_bytes(7), *payload);

        for (auto const& entry :
             std::array{std::pair<std::uint64_t,
                                  std::uint64_t>{std::numeric_limits<std::uint64_t>::max(), 1},
                        std::pair<std::uint64_t,
                                  std::uint64_t>{16, std::numeric_limits<std::uint64_t>::max()}}) {
            auto malformedPath = File::relative_to(*directory, "malformed.pak");
            DataStreamBuffer malformed;
            ASSERT_TRUE(malformed.write_data(std::span("SBAsset6", 8)));
            ASSERT_TRUE(malformed.write(std::uint64_t(16)));
            ASSERT_TRUE(malformed.write_data(std::span("INDEX", 5)));
            ASSERT_TRUE(malformed.write(JsonObject{}));
            ASSERT_TRUE(malformed.write(
                StringMap<std::pair<std::uint64_t, std::uint64_t>>{{"/bad", entry}}));
            ASSERT_TRUE(File::write_file(malformed.data(), malformedPath));
            auto invalid = PackedAssetSource::create(malformedPath);
            ASSERT_TRUE(invalid);
            auto invalidSize = (*invalid)->file_size("/bad");
            ASSERT_FALSE(invalidSize);
            EXPECT_TRUE(invalidSize.error().is<AssetSourceException>());
            std::array<String, 3> invalidRequests{"/missing", "/bad", "/bad"};
            expect_batch_matches_scalar(**invalid, invalidRequests);
            EXPECT_FALSE((*invalid)->open("/bad"));
            EXPECT_FALSE((*invalid)->read("/bad"));
        }
    });

const GameTestRegistration PACKED_EMPTY_READ_EXTENT(
    "AssetsTest", "PackedEmptyReadsValidateFreshExtentBeforeReturning", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "empty.pak");
        DataStreamBuffer bytes;
        ASSERT_TRUE(bytes.write_data(std::span("SBAsset6", 8)));
        ASSERT_TRUE(bytes.write(std::uint64_t(16)));
        ASSERT_TRUE(bytes.write_data(std::span("INDEX", 5)));
        ASSERT_TRUE(bytes.write(JsonObject{}));
        ASSERT_TRUE(
            bytes.write(StringMap<std::pair<std::uint64_t, std::uint64_t>>{{"/empty", {16, 0}},
                                                                           {"/past", {17, 0}}}));
        ASSERT_TRUE(File::write_file(bytes.data(), path));
        auto source = PackedAssetSource::create(path);
        ASSERT_TRUE(source);
        auto writable = File::open(path, IOMode::ReadWrite);
        ASSERT_TRUE(writable);
        ASSERT_TRUE((*writable)->resize(16));
        EXPECT_EQ((*source)->read("/empty"), ByteArray{});
        auto past = (*source)->read("/past");
        ASSERT_FALSE(past);
        EXPECT_TRUE(past.error().is<AssetSourceException>());
        EXPECT_NE(std::string_view(past.error().what()).find("out of range size"),
                  std::string_view::npos);
        ASSERT_TRUE((*writable)->resize(0));
        auto empty = (*source)->read("/empty");
        ASSERT_FALSE(empty);
        EXPECT_TRUE(empty.error().is<AssetSourceException>());
        auto missing = (*source)->read("/missing");
        ASSERT_FALSE(missing);
        EXPECT_TRUE(missing.error().is<AssetSourceException>());
        EXPECT_NE(std::string_view(missing.error().what()).find("does not exist"),
                  std::string_view::npos);
        ASSERT_TRUE((*writable)->close());
    });

const GameTestRegistration DIRECTORY_OVERSIZED_READ(
    "AssetsTest", "DirectoryReadRejectsUnrepresentableBufferLength", [](GameTest& fixture) {
        constexpr auto MAXIMUM = ByteArray::max_size();
        if constexpr (std::cmp_less(MAXIMUM, std::numeric_limits<StreamOffset>::max())) {
            auto directory = File::temporary_directory(fixture.root().random());
            ASSERT_TRUE(directory);
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
            auto path = File::relative_to(*directory, "oversized");
            ASSERT_TRUE(File::write_file(String("x"), path));
            auto source = DirectoryAssetSource::create(fixture.root().logger(), *directory);
            ASSERT_TRUE(source) << source.error().what();

            auto writable = File::open(path, IOMode::ReadWrite);
            ASSERT_TRUE(writable);
            auto resized = (*writable)->resize(static_cast<StreamOffset>(MAXIMUM + 1));
            if (!resized)
                GTEST_SKIP() << "test filesystem does not support the required sparse extent";
            ASSERT_TRUE((*writable)->close());
            auto size = (*source)->file_size("/oversized");
            ASSERT_TRUE(size) << size.error().what();
            if (!std::cmp_greater(*size, MAXIMUM))
                GTEST_SKIP() << "native file lengths cannot represent the required sparse extent";
            auto read = (*source)->read("/oversized");
            ASSERT_FALSE(read);
            EXPECT_TRUE(read.error().is<AssetSourceException>());
            EXPECT_TRUE(std::string_view(read.error().what()).contains("/oversized"));
        } else {
            GTEST_SKIP() << "all nonnegative stream offsets fit in a ByteArray on this target";
        }
    });

#ifdef STAR_SYSTEM_LINUX
const GameTestRegistration DIRECTORY_READ_METADATA_EXTENT(
    "AssetsTest", "DirectoryReadsUseMetadataExtentRatherThanReadingToEof", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "command-line");
        std::error_code ec;
        std::filesystem::create_symlink("/proc/self/cmdline", fs_path(path), ec);
        ASSERT_FALSE(ec) << ec.message();
        auto source = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(source);
        EXPECT_EQ((*source)->read("/command-line"), ByteArray{});
        auto whole = File::read_file(path);
        ASSERT_TRUE(whole);
        EXPECT_FALSE(whole->empty());
    });

const GameTestRegistration DIRECTORY_SHORT_READ(
    "AssetsTest", "DirectoryReadsReportShortReadsDespiteReportedExtent", [](GameTest& fixture) {
        // A sysfs text attribute has a page-sized stat length but a short actual payload.
        constexpr std::string_view ATTRIBUTE = "/sys/devices/system/cpu/possible";
        auto contents = File::read_file(String(ATTRIBUTE));
        auto size = File::file_size(String(ATTRIBUTE));
        if (!contents || !size || !std::cmp_greater(*size, contents->size()))
            GTEST_SKIP() << "page-sized sysfs metadata is unavailable";

        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        std::error_code ec;
        std::filesystem::create_symlink(ATTRIBUTE, fs_path(File::relative_to(*directory, "cpus")),
                                        ec);
        ASSERT_FALSE(ec) << ec.message();
        auto source = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(source) << source.error().what();
        auto read = (*source)->read("/cpus");
        ASSERT_FALSE(read);
        EXPECT_TRUE(read.error().is<IOException>());
        EXPECT_TRUE(std::string_view(read.error().what()).contains("Failed to read full buffer"));
    });
#endif

const GameTestRegistration ASSET_METADATA_DIGEST(
    "AssetsTest", "MetadataDigestMatchesFormerReaderBytesForDirectoryAndPackedSources",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto original = File::relative_to(*directory, "original");
        std::error_code ec;
        ASSERT_TRUE(std::filesystem::create_directory(fs_path(original), ec));
        ASSERT_FALSE(ec) << ec.message();
        auto patchDirectory = File::relative_to(*directory, "patches");
        ASSERT_TRUE(std::filesystem::create_directory(fs_path(patchDirectory), ec));
        ASSERT_FALSE(ec) << ec.message();
        for (auto const& [name, bytes] :
             std::array{std::pair{"preload.config", "[]"},
                        std::pair{"Mixed.json", R"({"original":true})"},
                        std::pair{"ignored.txt", "excluded"},
                        std::pair{"generated.lua",
                                  "assets.add('/memory.json', {generated = true})"},
                        std::pair{"_metadata", R"({"scripts":{"postLoad":["/generated.lua"]}})"}}) {
            ASSERT_TRUE(
                File::write_file(String(std::string_view(bytes)),
                                 File::relative_to(original, String(std::string_view(name)))));
        }
        ASSERT_TRUE(File::write_file(String(R"([{"op":"add","path":"/patched","value":true}])"),
                                     File::relative_to(patchDirectory, "Mixed.json.patch")));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), original);
        ASSERT_TRUE(source);
        auto packedPath = File::relative_to(*directory, "assets.pak");
        ASSERT_TRUE(PackedAssetSource::build(**source, packedPath));
        auto patchSource = DirectoryAssetSource::create(fixture.root().logger(), patchDirectory);
        ASSERT_TRUE(patchSource);
        auto packedPatchPath = File::relative_to(*directory, "patches.pak");
        ASSERT_TRUE(PackedAssetSource::build(**patchSource, packedPatchPath));
        std::optional<ByteArray> directoryDigest;
        // Explicit provider order, independent of directory versus packed index traversal.
        for (auto const& [sourcePath, patchPath] :
             std::array{std::pair{original, patchDirectory},
                        std::pair{packedPath, packedPatchPath}}) {
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            settings.digestIgnore = {"^/ignored\\.txt$"};
            auto assets =
                Assets::create(fixture.root().logger(), fixture.root().random(),
                               fixture.root().log_map(), settings, {sourcePath, patchPath});
            ASSERT_TRUE(assets) << assets.error().what();
            auto historical = AssetWorkerTestAccess::reader_digest(**assets);
            ASSERT_TRUE(historical) << historical.error().what();
            EXPECT_EQ((*assets)->digest(), *historical);
            if (directoryDigest)
                EXPECT_EQ((*assets)->digest(), *directoryDigest);
            else
                directoryDigest = (*assets)->digest();
            auto generated = (*assets)->json("/memory.json");
            ASSERT_TRUE(generated);
            EXPECT_EQ(*generated, Json(JsonObject{{"generated", true}}));
            auto patched = (*assets)->json("/mixed.json");
            ASSERT_TRUE(patched);
            EXPECT_EQ(*patched, Json(JsonObject{{"original", true}, {"patched", true}}));
        }
    });

const GameTestRegistration DIGEST_IGNORE_PATTERN_ORDER(
    "AssetsTest", "DigestIgnoreCompilesOnlyReachedCaseInsensitivePartialPatterns",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String("hello"), File::relative_to(*directory, "mixed.txt")));
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        settings.digestIgnore = {"IXE", "LOAD", "[", "("};
        auto build = [&] {
            return Assets::create(fixture.root().logger(), fixture.root().random(),
                                  fixture.root().log_map(), settings, {*directory});
        };
        {
            auto assets = build();
            ASSERT_TRUE(assets) << assets.error().what();
            EXPECT_EQ((*assets)->digest(), Sha256Hasher{}.compute());
        }

        // Only the new final path reaches an invalid pattern. Report the first one.
        ASSERT_TRUE(File::write_file(String("extra"), File::relative_to(*directory, "zzz.txt")));
        auto rejected = build();
        ASSERT_FALSE(rejected);
        auto firstError = String("/zzz.txt").regex_match("[", false, false);
        ASSERT_FALSE(firstError);
        EXPECT_TRUE(rejected.error().is<StringException>());
        EXPECT_EQ(rejected.error().what(), firstError.error().what());

        settings.digestIgnore = {"IXE", "LOAD"};
        auto assets = build();
        ASSERT_TRUE(assets) << assets.error().what();
        auto historical = AssetWorkerTestAccess::reader_digest(**assets);
        ASSERT_TRUE(historical) << historical.error().what();
        EXPECT_EQ((*assets)->digest(), *historical);
        EXPECT_NE((*assets)->digest(), Sha256Hasher{}.compute());
    });

const GameTestRegistration ASSET_BATCH_DIGEST_PATCH_PROVIDERS(
    "AssetsTest", "BatchDigestMatchesReaderOracleWithInlineAndMemoryPatchProviders",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto original = File::relative_to(*directory, "original");
        auto patches = File::relative_to(*directory, "patches");
        ASSERT_TRUE(File::create_directory(original));
        ASSERT_TRUE(File::create_directory(patches));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(original, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"original":true})"),
                                     File::relative_to(original, "target.json")));
        ASSERT_TRUE(File::write_file(String(R"({"scripts":{"postLoad":["/generated.lua"]}})"),
                                     File::relative_to(original, "_metadata")));
        ASSERT_TRUE(File::write_file(String(R"lua(
assets.add('/memory.json', {generated = true})
assets.add('/target.json.patch', '[{"op":"add","path":"/memory","value":9}]')
)lua"),
                                     File::relative_to(original, "generated.lua")));
        ASSERT_TRUE(File::write_file(
            String(
                R"([{"paths":["/target.json"],"patches":[[{"op":"add","path":"/inline","value":7}]]}])"),
            File::relative_to(patches, "inline.patchlist")));
        auto originalSource = DirectoryAssetSource::create(fixture.root().logger(), original);
        auto patchSource = DirectoryAssetSource::create(fixture.root().logger(), patches);
        ASSERT_TRUE(originalSource);
        ASSERT_TRUE(patchSource);
        auto packed = File::relative_to(*directory, "original.pak");
        auto packedPatches = File::relative_to(*directory, "patches.pak");
        ASSERT_TRUE(PackedAssetSource::build(**originalSource, packed));
        ASSERT_TRUE(PackedAssetSource::build(**patchSource, packedPatches));
        std::optional<ByteArray> directoryDigest;
        for (auto const& [sourcePath, patchPath] :
             std::array{std::pair{original, patches}, std::pair{packed, packedPatches}}) {
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            auto assets =
                Assets::create(fixture.root().logger(), fixture.root().random(),
                               fixture.root().log_map(), settings, {sourcePath, patchPath});
            ASSERT_TRUE(assets) << assets.error().what();
            auto oracle = AssetWorkerTestAccess::reader_digest(**assets);
            ASSERT_TRUE(oracle) << oracle.error().what();
            EXPECT_EQ((*assets)->digest(), *oracle);
            if (directoryDigest)
                EXPECT_EQ((*assets)->digest(), *directoryDigest);
            else
                directoryDigest = (*assets)->digest();
            auto target = (*assets)->json("/target.json");
            ASSERT_TRUE(target) << target.error().what();
            EXPECT_EQ(*target, Json(JsonObject{{"original", true}, {"inline", 7}, {"memory", 9}}));
            auto memory = (*assets)->json("/memory.json");
            ASSERT_TRUE(memory);
            EXPECT_EQ(*memory, Json(JsonObject{{"generated", true}}));
        }
    });

const GameTestRegistration ASSET_BATCH_DIGEST_ERROR_ORDER(
    "AssetsTest", "BatchDigestRetainsGlobalFirstErrorAcrossInterleavedProvidersAndPatches",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        using Index = StringMap<std::pair<std::uint64_t, std::uint64_t>>;
        auto writePacked = [](String const& path,
                              Index const& index) -> std::expected<void, StarException> {
            DataStreamBuffer bytes;
            if (auto result = bytes.write_data(std::span("SBAsset6", 8)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write(std::uint64_t(18)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write_data(std::span("[]", 2)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write_data(std::span("INDEX", 5)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write(JsonObject{}); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write(index); !result)
                return std::unexpected(std::move(result.error()));
            return File::write_file(bytes.data(), path);
        };
        auto valid = std::pair<std::uint64_t, std::uint64_t>{16, 2};
        auto invalid =
            std::pair<std::uint64_t, std::uint64_t>{16, std::numeric_limits<std::uint64_t>::max()};
        for (unsigned scenario = 0; scenario != 3; ++scenario) {
            SCOPED_TRACE(scenario);
            auto firstPath = File::relative_to(*directory, "first.pak");
            auto secondPath = File::relative_to(*directory, "second.pak");
            Index first{{"/a.json", scenario == 1 ? invalid : valid},
                        {"/preload.config", valid},
                        {"/z.json", invalid}};
            Index second{{"/b.json", invalid}};
            if (scenario != 2)
                second["/a.json.patch"] = invalid;
            ASSERT_TRUE(writePacked(firstPath, first));
            ASSERT_TRUE(writePacked(secondPath, second));
            auto firstSource = PackedAssetSource::create(firstPath);
            auto secondSource = PackedAssetSource::create(secondPath);
            ASSERT_TRUE(firstSource);
            ASSERT_TRUE(secondSource);
            // Source A is visited first and contains a later failure (/z.json).
            // The first global failure is instead A's base, B's patch, or B's base.
            auto expectedError =
                scenario == 1
                    ? (*firstSource)->file_size("/a.json")
                    : (*secondSource)
                          ->file_size(scenario == 0 ? String("/a.json.patch") : String("/b.json"));
            ASSERT_FALSE(expectedError);
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            auto assets =
                Assets::create(fixture.root().logger(), fixture.root().random(),
                               fixture.root().log_map(), settings, {firstPath, secondPath});
            ASSERT_FALSE(assets);
            EXPECT_EQ(assets.error().what(), expectedError.error().what());
        }
    });

const GameTestRegistration ASSETS_CONST_ANIMATION_CACHES_REFRESH_FRAMES_AND_PARTS(
    "AssetsTest", "ConstAnimationCachesRefreshFramesAndParts", [](GameTest&) {
        auto config = Json::parse(R"({
    "stateTypes": {
      "movement": {
        "default": "walk",
        "states": {
          "walk": {
            "frames": 2,
            "cycle": 1.0,
            "mode": "loop",
            "frameProperties": {"stateFrame": [10, 20]}
          }
        }
      }
    },
    "parts": {
      "body": {
        "properties": {"base": true},
        "partStates": {
          "movement": {
            "walk": {"frameProperties": {"partFrame": [30, 40]}}
          }
        }
      }
    }
  })");
        ASSERT_TRUE(config);
        auto created = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(created);
        auto animation = std::move(*created);
        ASSERT_TRUE(animation.update(0.75f));
        AnimatedPartSet const frozen = animation;
        auto partResult = frozen.active_part("body");
        ASSERT_TRUE(partResult);
        auto const& part = partResult->get();
        ASSERT_TRUE(part.activeState);
        EXPECT_EQ(part.activeState->frame, 1u);
        auto partFrame = part.properties.get("partFrame");
        ASSERT_TRUE(partFrame);
        auto partFrameValue = partFrame->get().as<std::int64_t>();
        ASSERT_TRUE(partFrameValue);
        EXPECT_EQ(*partFrameValue, 40);
        auto nextPartFrame = part.nextProperties.get("partFrame");
        ASSERT_TRUE(nextPartFrame);
        auto nextPartFrameValue = nextPartFrame->get().as<std::int64_t>();
        ASSERT_TRUE(nextPartFrameValue);
        EXPECT_EQ(*nextPartFrameValue, 30);
        auto stateResult = frozen.active_state("movement");
        ASSERT_TRUE(stateResult);
        auto const& state = stateResult->get();
        EXPECT_EQ(state.frame, 1u);
        EXPECT_EQ(state.nextFrame, 0u);
        EXPECT_FLOAT_EQ(state.frameProgress, 0.5f);
        auto stateFrame = state.properties.get("stateFrame");
        ASSERT_TRUE(stateFrame);
        auto stateFrameValue = stateFrame->get().as<std::int64_t>();
        ASSERT_TRUE(stateFrameValue);
        EXPECT_EQ(*stateFrameValue, 20);

        AnimatedPartSet const callbackCopy = animation;
        unsigned stateCount = 0;
        ASSERT_TRUE(callbackCopy.for_each_active_state(
            [&](String const& name, auto const& active) -> std::expected<void, StarException> {
                EXPECT_EQ(name, "movement");
                EXPECT_EQ(active.frame, 1u);
                ++stateCount;
                return {};
            }));
        unsigned partCount = 0;
        ASSERT_TRUE(callbackCopy.for_each_active_part(
            [&](String const& name, auto const& active) -> std::expected<void, StarException> {
                EXPECT_EQ(name, "body");
                auto frame = active.properties.get("partFrame");
                if (!frame)
                    return std::unexpected(std::move(frame.error()));
                auto value = frame->get().template as<std::int64_t>();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                EXPECT_EQ(*value, 40);
                ++partCount;
                return {};
            }));
        EXPECT_EQ(stateCount, 1u);
        EXPECT_EQ(partCount, 1u);

        auto writablePart = animation.parts().get("body");
        ASSERT_TRUE(writablePart);
        writablePart->get().partProperties["base"] = false;
        writablePart->get().activePartDirty = true;
        auto updatedPart = animation.active_part("body");
        ASSERT_TRUE(updatedPart);
        auto base = updatedPart->get().properties.get("base");
        ASSERT_TRUE(base);
        auto baseValue = base->get().as<bool>();
        ASSERT_TRUE(baseValue);
        EXPECT_FALSE(*baseValue);
        ASSERT_TRUE(animation.set_state_type_enabled("movement", false));
        auto disabledPart = animation.active_part("body");
        ASSERT_TRUE(disabledPart);
        EXPECT_FALSE(disabledPart->get().activeState);
    });

const GameTestRegistration ASSETS_ANIMATION_TRANSFORM_CENTERS(
    "AssetsTest", "TransformCentersPreserveValidationAndRecovery", [](GameTest&) {
        auto config = Json::parse(
            R"({"parts":{"body":{"properties":{"transforms":[["reset"],["scale",[2,3]]]}}}})");
        ASSERT_TRUE(config);
        auto animation = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(animation);
        auto part = animation->active_part("body");
        ASSERT_TRUE(part);
        EXPECT_FLOAT_EQ(part->get().xScaleAnimation, 2);
        EXPECT_FLOAT_EQ(part->get().yScaleAnimation, 3);
        EXPECT_FLOAT_EQ(part->get().xTranslationAnimation, 0);
        EXPECT_FLOAT_EQ(part->get().yTranslationAnimation, 0);
        auto definition = animation->parts().get("body");
        ASSERT_TRUE(definition);
        definition->get().partProperties["transforms"] =
            JsonArray{JsonArray{"reset"}, JsonArray{"scale", JsonArray{2, 3}, JsonArray{1, 2}}};
        definition->get().partProperties["scalingCenter"] = JsonArray{"unused invalid coordinate"};
        definition->get().activePartDirty = true;
        auto explicitCenter = animation->active_part("body");
        ASSERT_TRUE(explicitCenter);
        EXPECT_FLOAT_EQ(explicitCenter->get().xTranslationAnimation, -1);
        EXPECT_FLOAT_EQ(explicitCenter->get().yTranslationAnimation, -4);
        // A supplied default's array type is still checked before using an explicit center.
        definition->get().partProperties["scalingCenter"] = 7;
        definition->get().activePartDirty = true;
        auto invalidDefault = animation->active_part("body");
        ASSERT_FALSE(invalidDefault);
        EXPECT_TRUE(invalidDefault.error().is<JsonException>());
        definition->get().partProperties["scalingCenter"] = JsonArray{0, 0};
        definition->get().activePartDirty = true;
        auto recovered = animation->active_part("body");
        ASSERT_TRUE(recovered);
        EXPECT_FLOAT_EQ(recovered->get().xTranslationAnimation, -1);
        EXPECT_FLOAT_EQ(recovered->get().yTranslationAnimation, -4);
    });

const GameTestRegistration ASSETS_SAMPLE_DISCRETE_PROPERTIES(
    "AssetsTest", "SamplePropertiesPreservePriorityFramesAndContinuousPose", [](GameTest&) {
        auto config = Json::parse(R"({
      "stateTypes": {
        "movement": {
          "priority": 1, "default": "walk", "properties": {"value": "type", "typeOnly": true},
          "states": {
            "walk": {
              "frames": 2, "cycle": 1, "mode": "loop", "properties": {"value": "state"},
              "frameProperties": {"value": ["state0", "state1"]}
            },
            "idle": {"properties": {"value": "idle"}}
          }
        },
        "overlay": {
          "priority": 2, "enabled": false, "default": "on",
          "states": {"on": {}, "invalid": {"frameProperties": {"unused": 7}}}
        }
      },
      "parts": {
        "body": {
          "properties": {"value": "base", "baseOnly": true, "interpolated": true},
          "partStates": {
            "movement": {
              "walk": {
                "properties": {"value": "part"},
                "frameProperties": {
                  "value": ["part0", "part1"],
                  "transforms": [[["reset"], ["translate", [0, 0]]], [["reset"], ["translate", [10, 0]]]]
                }
              },
              "idle": {"properties": {"value": "idlePart"}}
            },
            "overlay": {"on": {"properties": {"value": "overlay"}}}
          }
        }
      }
    })");
        ASSERT_TRUE(config);
        auto animation = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(animation);
        ASSERT_TRUE(animation->update(0.4f));
        AnimatedPartSet::Sample early;
        AnimatedPartSet::Sample late;
        auto check = [&](AnimatedPartSet::Sample& sample, unsigned frame, String const& value,
                         String const& next, float translation) {
            auto result = animation->active_part("body", sample);
            ASSERT_TRUE(result);
            auto const& part = result->get();
            ASSERT_TRUE(part.activeState);
            EXPECT_EQ(part.activeState->frame, frame);
            auto currentValue = part.properties.get("value");
            auto nextValue = part.nextProperties.get("value");
            ASSERT_TRUE(currentValue);
            ASSERT_TRUE(nextValue);
            EXPECT_EQ(currentValue->get(), Json(value));
            EXPECT_EQ(nextValue->get(), Json(next));
            EXPECT_NEAR(part.xTranslationAnimation, translation, 0.0001f);
            auto base = part.properties.get("baseOnly");
            ASSERT_TRUE(base);
            EXPECT_EQ(base->get(), Json(true));
        };
        animation->prepare_sample(early, 0.25f);
        animation->prepare_sample(late, 0.75f);
        check(early, 0, "part0", "part1", 2);
        check(late, 0, "part0", "part1", 6);
        check(early, 0, "part0", "part1", 2);
        animation->prepare_sample(early, 0.5f);
        check(early, 0, "part0", "part1", 4);
        auto state = animation->active_state("movement", early);
        ASSERT_TRUE(state);
        auto stateValue = state->get().properties.get("value");
        auto nextStateValue = state->get().nextProperties.get("value");
        ASSERT_TRUE(stateValue);
        ASSERT_TRUE(nextStateValue);
        EXPECT_EQ(stateValue->get(), Json("state0"));
        EXPECT_EQ(nextStateValue->get(), Json("state1"));
        auto typeOnly = state->get().properties.get("typeOnly");
        ASSERT_TRUE(typeOnly);
        EXPECT_EQ(typeOnly->get(), Json(true));

        ASSERT_TRUE(animation->set_presentation_state("movement", "idle", false, false, early));
        check(early, 0, "idlePart", "idlePart", 0);
        check(late, 0, "part0", "part1", 6);
        auto logical = animation->active_state("movement");
        ASSERT_TRUE(logical);
        EXPECT_EQ(logical->get().stateName, "walk");
        animation->prepare_sample(early, 0.5f);
        check(early, 0, "part0", "part1", 4);

        ASSERT_TRUE(animation->update(0.4f));
        animation->prepare_sample(early, 0.5f);
        check(early, 1, "part1", "part0", 8);
        ASSERT_TRUE(animation->set_active_state("movement", "walk", true, true));
        ASSERT_TRUE(animation->update(0.4f));
        animation->prepare_sample(early, 0.25f);
        check(early, 1, "part1", "part0", 8);
        animation->prepare_sample(early, 0.75f);
        check(early, 1, "part1", "part0", 4);
        auto reversed = animation->active_part("body", early);
        ASSERT_TRUE(reversed);
        EXPECT_TRUE(reversed->get().activeState->reverse);

        ASSERT_TRUE(animation->set_state_type_enabled("overlay", true));
        animation->prepare_sample(early, 0.5f);
        check(early, 0, "overlay", "overlay", 0);
        ASSERT_TRUE(animation->set_presentation_state("overlay", "invalid", false, false, early));
        auto invalid = animation->active_part("body", early);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>());
        // Preparing again discards the local override, including its failed cache.
        animation->prepare_sample(early, 0.5f);
        check(early, 0, "overlay", "overlay", 0);
        ASSERT_TRUE(animation->set_state_type_enabled("overlay", false));
        animation->prepare_sample(early, 0.5f);
        check(early, 1, "part1", "part0", 6);
    });

const GameTestRegistration ASSETS_SAMPLE_RETAINED_MUTABLE_DEFINITIONS(
    "AssetsTest", "SamplePropertiesRecoverFromRetainedEditsAndOwnerReplacement", [](GameTest&) {
        auto config = Json::parse(R"({
      "parts":{"body":{"properties":{"value": 1, "transforms":[["reset"],["scale",[2,3]]]}}}
    })");
        auto otherConfig = Json::parse(R"({"parts":{"body":{"properties":{"value": 9}}}})");
        ASSERT_TRUE(config);
        ASSERT_TRUE(otherConfig);
        auto animation = AnimatedPartSet::create(*config, 1);
        auto other = AnimatedPartSet::create(*otherConfig, 1);
        ASSERT_TRUE(animation);
        ASSERT_TRUE(other);
        AnimatedPartSet::Sample sample;
        auto check = [&](AnimatedPartSet& owner, int expected) {
            owner.prepare_sample(sample, 0.5f);
            auto result = owner.active_part("body", sample);
            ASSERT_TRUE(result);
            auto value = result->get().properties.get("value");
            ASSERT_TRUE(value);
            EXPECT_EQ(value->get(), Json(expected));
        };
        check(*animation, 1);
        check(*other, 9);
        check(*animation, 1);
        auto& retainedParts = animation->parts();
        auto definition = retainedParts.get("body");
        ASSERT_TRUE(definition);
        definition->get().partProperties["value"] = 2;
        definition->get().activePartDirty = true;
        check(*animation, 2);
        // No further parts() call: a reference escaped before the previous prepare.
        definition->get().partProperties["value"] = 3;
        definition->get().partProperties["scalingCenter"] = 7;
        definition->get().activePartDirty = true;
        animation->prepare_sample(sample, 0.5f);
        auto invalid = animation->active_part("body", sample);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>());
        definition->get().partProperties["scalingCenter"] = JsonArray{0, 0};
        definition->get().activePartDirty = true;
        // A failed query remains retryable even without preparing again.
        auto recovered = animation->active_part("body", sample);
        ASSERT_TRUE(recovered);
        auto recoveredValue = recovered->get().properties.get("value");
        ASSERT_TRUE(recoveredValue);
        EXPECT_EQ(recoveredValue->get(), Json(3));
        EXPECT_FLOAT_EQ(recovered->get().xScaleAnimation, 2);
        check(*animation, 3);
        AnimatedPartSet copy = *animation;
        check(copy, 3);
        definition->get().partProperties["value"] = 4;
        definition->get().activePartDirty = true;
        check(*animation, 4);
        check(copy, 3);

        // Assignment must not forget the escaped map reference in the destination,
        // even when its source has never exposed mutable definitions.
        *animation = *other;
        check(*animation, 9);
        auto replacement = retainedParts.get("body");
        ASSERT_TRUE(replacement);
        replacement->get().partProperties["value"] = 10;
        replacement->get().activePartDirty = true;
        check(*animation, 10);
        auto fresh = AnimatedPartSet::create(*otherConfig, 1);
        ASSERT_TRUE(fresh);
        *animation = std::move(*fresh);
        check(*animation, 9);
        replacement = retainedParts.get("body");
        ASSERT_TRUE(replacement);
        replacement->get().partProperties["value"] = 11;
        replacement->get().activePartDirty = true;
        check(*animation, 11);
        check(*other, 9);
    });

const GameTestRegistration
    ASSETS_ANIMATION_ENABLED_NAMES("AssetsTest", "AnimationEnabledNamesAreAtomic", [](GameTest&) {
        auto config = Json::parse(R"({"stateTypes":{
    "base":{"default":"on","states":{"on":{}}},
    "overlay":{"enabled":false,"default":"on","states":{"on":{}}}
  }})");
        ASSERT_TRUE(config);
        auto set = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(set);
        EXPECT_FALSE(set->set_enabled_state_types({"overlay", "missing"}));
        auto base = set->state_type_enabled("base");
        auto overlay = set->state_type_enabled("overlay");
        ASSERT_TRUE(base);
        ASSERT_TRUE(overlay);
        EXPECT_TRUE(*base);
        EXPECT_FALSE(*overlay);
    });

static std::expected<AnimatedPartSet, StarException> animation_cursor_fixture() {
    auto config = Json::parse(R"({
      "stateTypes": {
        "movement": {
          "priority": 2, "default": "start",
          "states": {
            "start": {"mode": "transition", "transition": "stop", "frames": 4,
                "frameProperties": {"value": [10, 11, 12, 13]}},
            "stop": {"frames": 2, "frameProperties": {"value": [20, 21]}}
          }
        },
        "overlay": {
          "default": "missingStart",
          "states": {
            "missingStart": {"mode": "transition", "transition": "missingLink", "frames": 4,
                "frameProperties": {"value": [30, 31, 32, 33]}},
            "missingLink": {"mode": "transition", "transition": "missingTarget", "frames": 4,
                "frameProperties": {"value": [40, 41, 42, 43]}},
            "ringStart": {"mode": "transition", "transition": "ringA", "frames": 4,
                "frameProperties": {"value": [50, 51, 52, 53]}},
            "ringA": {"mode": "transition", "transition": "ringB"},
            "ringB": {"mode": "transition", "transition": "ringA"},
            "idle": {"frames": 2, "frameProperties": {"value": [60, 61]}}
          }
        }
      },
      "parts": {
        "body": {"partStates": {"movement": {
          "start": {"frameProperties": {"value": [100, 101, 102, 103]}},
          "stop": {"frameProperties": {"value": [200, 201]}}
        }}},
        "effect": {"partStates": {"overlay": {
          "missingStart": {"frameProperties": {"value": [300, 301, 302, 303]}},
          "missingLink": {"frameProperties": {"value": [400, 401, 402, 403]}},
          "ringStart": {"frameProperties": {"value": [500, 501, 502, 503]}},
          "idle": {"frameProperties": {"value": [600, 601]}}
        }}}
      }
    })");
    if (!config)
        return std::unexpected(std::move(config.error()));
    return AnimatedPartSet::create(std::move(*config), 1);
}

static void expect_animation_cursor(
    AnimatedPartSet const& set, String const& type, String const& partName, String const& stateName,
    float timer, unsigned frame, int stateValue, int partValue,
    std::optional<std::reference_wrapper<AnimatedPartSet::Sample>> sample = std::nullopt) {
    auto state = sample ? set.active_state(type, sample->get()) : set.active_state(type);
    ASSERT_TRUE(state);
    EXPECT_EQ(state->get().stateName, stateName);
    EXPECT_FLOAT_EQ(state->get().timer, timer);
    EXPECT_EQ(state->get().frame, frame);
    auto stateProperty = state->get().properties.get("value");
    ASSERT_TRUE(stateProperty);
    EXPECT_EQ(stateProperty->get(), Json(stateValue));

    auto part = sample ? set.active_part(partName, sample->get()) : set.active_part(partName);
    ASSERT_TRUE(part);
    ASSERT_TRUE(part->get().activeState);
    EXPECT_EQ(part->get().activeState->stateName, stateName);
    EXPECT_EQ(part->get().activeState->frame, frame);
    auto partProperty = part->get().properties.get("value");
    ASSERT_TRUE(partProperty);
    EXPECT_EQ(partProperty->get(), Json(partValue));
}

const GameTestRegistration ASSETS_ANIMATION_FINISH_ATOMIC(
    "AssetsTest", "AnimationFinishIsAtomicAcrossStateTypes", [](GameTest&) {
        for (bool ring : {false, true}) {
            SCOPED_TRACE(ring ? "transition ring" : "missing transition target");
            auto set = animation_cursor_fixture();
            ASSERT_TRUE(set);
            String stateName = ring ? String("ringStart") : String("missingStart");
            int value = ring ? 51 : 31;
            int partValue = ring ? 501 : 301;
            ASSERT_TRUE(set->set_active_state("overlay", stateName));
            ASSERT_TRUE(set->update(0.125f));
            ASSERT_TRUE(set->update(0.25f));
            AnimatedPartSet::Sample sample;
            auto check = [&] {
                expect_animation_cursor(*set, "movement", "body", "start", 0.375f, 1, 11, 101);
                expect_animation_cursor(*set, "overlay", "effect", stateName, 0.375f, 1, value,
                                        partValue);
                set->prepare_sample(sample, 0.25f);
                expect_animation_cursor(*set, "movement", "body", "start", 0.1875f, 0, 10, 100,
                                        std::ref(sample));
            };
            check();

            auto finish = set->finish_animations();
            ASSERT_FALSE(finish);
            if (ring)
                EXPECT_TRUE(finish.error().is<AnimatedPartSetException>());
            else
                EXPECT_NE(std::string_view(finish.error().what()).find("missingTarget"),
                          std::string_view::npos);
            check();
            EXPECT_FALSE(set->finish_animations());
            check();

            ASSERT_TRUE(set->set_active_state("overlay", "idle"));
            ASSERT_TRUE(set->finish_animations());
            expect_animation_cursor(*set, "movement", "body", "stop", 1.f, 1, 21, 201);
            expect_animation_cursor(*set, "overlay", "effect", "idle", 1.f, 1, 61, 601);
            set->prepare_sample(sample, 0.25f);
            expect_animation_cursor(*set, "movement", "body", "stop", 1.f, 1, 21, 201,
                                    std::ref(sample));
        }
    });

const GameTestRegistration ASSETS_ANIMATION_UPDATE_ATOMIC(
    "AssetsTest", "AnimationUpdateIsAtomicAcrossStateTypes", [](GameTest&) {
        auto set = animation_cursor_fixture();
        ASSERT_TRUE(set);
        ASSERT_TRUE(set->set_active_state("overlay", "missingLink"));
        ASSERT_TRUE(set->update(0.125f));
        ASSERT_TRUE(set->update(0.25f));
        AnimatedPartSet::Sample sample;
        auto check = [&] {
            expect_animation_cursor(*set, "movement", "body", "start", 0.375f, 1, 11, 101);
            expect_animation_cursor(*set, "overlay", "effect", "missingLink", 0.375f, 1, 41, 401);
            set->prepare_sample(sample, 0.25f);
            expect_animation_cursor(*set, "movement", "body", "start", 0.1875f, 0, 10, 100,
                                    std::ref(sample));
            expect_animation_cursor(*set, "overlay", "effect", "missingLink", 0.1875f, 0, 40, 400,
                                    std::ref(sample));
        };
        check();

        auto update = set->update(0.75f);
        ASSERT_FALSE(update);
        EXPECT_NE(std::string_view(update.error().what()).find("missingTarget"),
                  std::string_view::npos);
        check();
        EXPECT_FALSE(set->update(0.75f));
        check();

        // Both transitions succeed. Even with time left over, only one hop is taken.
        ASSERT_TRUE(set->set_active_state("overlay", "missingStart"));
        ASSERT_TRUE(set->update(1.125f));
        expect_animation_cursor(*set, "movement", "body", "stop", 0.f, 0, 20, 200);
        expect_animation_cursor(*set, "overlay", "effect", "missingLink", 0.f, 0, 40, 400);
        set->prepare_sample(sample, 0.25f);
        expect_animation_cursor(*set, "movement", "body", "stop", 0.f, 0, 20, 200,
                                std::ref(sample));
        expect_animation_cursor(*set, "overlay", "effect", "missingLink", 0.f, 0, 40, 400,
                                std::ref(sample));
    });

const GameTestRegistration ASSETS_ANIMATION_DURATION_LIMITS(
    "AssetsTest", "AnimationRejectsInvalidFrameAndCycleBounds", [](GameTest&) {
        auto create = [](Json frames, Json cycle, String const& mode) {
            JsonObject state{{"frames", std::move(frames)},
                             {"cycle", std::move(cycle)},
                             {"mode", mode}};
            JsonObject type{{"default", "idle"},
                            {"states", JsonObject{{"idle", std::move(state)}}}};
            return AnimatedPartSet::create(JsonObject{{"stateTypes",
                                                       JsonObject{{"movement", std::move(type)}}}},
                                           1);
        };
        EXPECT_FALSE(create(0, 1, "end"));
        EXPECT_FALSE(create(-1, 1, "end"));
        EXPECT_FALSE(create(std::int64_t{2147483648}, 1, "end"));
        EXPECT_FALSE(create(1, 1e100, "end"));
        EXPECT_FALSE(create(1, -1e100, "end"));
        // A fast-math caller need not materialize literal infinity or NaN arguments.
        for (auto bits : {0x7ff0000000000000ULL, 0x7ff8000000000001ULL}) {
            volatile std::uint64_t input = bits;
            Json cycle(std::bit_cast<double>(static_cast<std::uint64_t>(input)));
            auto stored = cycle.as<double>();
            ASSERT_TRUE(stored);
            ASSERT_EQ(std::bit_cast<std::uint64_t>(*stored), bits);
            EXPECT_FALSE(create(1, std::move(cycle), "end"));
        }
        // Mods use non-positive cycles to hold a frame; upstream never rejected them.
        for (auto [frames, cycle, mode] :
             std::initializer_list<std::tuple<int, double, char const*>>{{2, 0.0, "end"},
                                                                         {1, 0.0, "loop"},
                                                                         {3, 0.0, "loop"},
                                                                         {1, -1.0, "end"},
                                                                         {3, -2.5, "loop"}}) {
            auto set = create(Json(frames), Json(cycle), String(std::string_view(mode)));
            ASSERT_TRUE(set);
            ASSERT_TRUE(set->update(0.5f));
            AnimatedPartSet::Sample sample;
            set->prepare_sample(sample, 0.5f);
            auto frame = set->active_state("movement", sample);
            ASSERT_TRUE(frame);
            EXPECT_EQ(frame->get().frame, 0u);
            EXPECT_FLOAT_EQ(frame->get().frameProgress, 0.f);
        }
        // A zero-duration transition still advances to its target on the next update.
        auto transitionConfig = Json::parse(R"({
            "stateTypes":{"movement":{"default":"firing","states":{
              "firing":{"frames":2,"cycle":0,"mode":"transition","transition":"armed"},
              "armed":{"frames":1,"cycle":1,"mode":"end"}}}}})");
        ASSERT_TRUE(transitionConfig);
        auto transition = AnimatedPartSet::create(*transitionConfig, 1);
        ASSERT_TRUE(transition);
        ASSERT_TRUE(transition->update(0.1f));
        AnimatedPartSet::Sample transitionSample;
        transition->prepare_sample(transitionSample, 0.5f);
        auto armed = transition->active_state("movement", transitionSample);
        ASSERT_TRUE(armed);
        EXPECT_EQ(armed->get().stateName, String("armed"));
        // State diagnostics name the state type and state.
        auto badFrames = create(0, 1, "end");
        ASSERT_FALSE(badFrames);
        EXPECT_NE(std::string_view(badFrames.error().what()).find("movement/idle"),
                  std::string_view::npos);
        auto badCycle = create(1, 1e100, "end");
        ASSERT_FALSE(badCycle);
        EXPECT_NE(std::string_view(badCycle.error().what()).find("movement/idle"),
                  std::string_view::npos);
    });

const GameTestRegistration ASSETS_ANIMATION_SAMPLE_VALIDATION(
    "AssetsTest", "AnimationSampleErrorsAreRecoverable", [](GameTest&) {
        auto config = Json::parse(
            R"({"stateTypes":{"movement":{"default":"idle","states":{"idle":{}}}},"parts":{"body":{}}})");
        auto otherConfig = Json::parse(
            R"({"stateTypes":{"color":{"default":"on","states":{"on":{}}}},"parts":{"head":{}}})");
        ASSERT_TRUE(config);
        ASSERT_TRUE(otherConfig);
        auto set = AnimatedPartSet::create(*config, 1);
        auto other = AnimatedPartSet::create(*otherConfig, 1);
        ASSERT_TRUE(set);
        ASSERT_TRUE(other);
        AnimatedPartSet::Sample sample;
        EXPECT_FALSE(set->active_state("movement", sample));
        EXPECT_FALSE(set->active_part("body", sample));
        EXPECT_FALSE(set->set_presentation_state("movement", "idle", true, false, sample));
        other->prepare_sample(sample, 1);
        EXPECT_FALSE(set->active_part("body", sample));
        EXPECT_FALSE(set->active_state("movement", sample));
        set->prepare_sample(sample, 1);
        EXPECT_TRUE(set->active_part("body", sample));
        EXPECT_TRUE(set->active_state("movement", sample));
        auto copy = *set;
        EXPECT_FALSE(copy.active_state("movement", sample));
        unsigned visits = 0;
        auto visit = [&](String const&, auto const&) -> std::expected<void, StarException> {
            ++visits;
            return {};
        };
        EXPECT_FALSE(copy.for_each_active_part(visit, sample));
        EXPECT_EQ(visits, 0u);
        copy.prepare_sample(sample, 1);
        EXPECT_TRUE(copy.for_each_active_part(visit, sample));
        EXPECT_EQ(visits, 1u);
    });

const GameTestRegistration ASSETS_LOGICAL_ANIMATION_DISCRETE_PROPERTIES(
    "AssetsTest", "LogicalAnimationReusesAndRefreshesDiscreteProperties", [](GameTest&) {
        auto config = Json::parse(R"({"stateTypes":{"movement":{"default":"walk","states":{
          "walk":{"frames":3,"cycle":3,"mode":"loop","frameProperties":{"step":[10,20,30]}},
          "run":{"frames":3,"cycle":3,"mode":"loop","frameProperties":{"step":[40,50,60]}},
          "invalid":{"frames":3,"cycle":3,"frameProperties":{"step":7}}
        }}}})");
        ASSERT_TRUE(config);
        auto set = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(set);
        auto check = [](AnimatedPartSet const& animation, unsigned frame, unsigned nextFrame,
                        float progress, int value, int nextValue) {
            auto result = animation.active_state("movement");
            ASSERT_TRUE(result);
            auto const& state = result->get();
            EXPECT_EQ(state.frame, frame);
            EXPECT_EQ(state.nextFrame, nextFrame);
            EXPECT_FLOAT_EQ(state.frameProgress, progress);
            auto current = state.properties.get("step");
            auto next = state.nextProperties.get("step");
            ASSERT_TRUE(current);
            ASSERT_TRUE(next);
            EXPECT_EQ(current->get(), Json(value));
            EXPECT_EQ(next->get(), Json(nextValue));
        };
        ASSERT_TRUE(set->update(1.25f));
        check(*set, 1, 2, 0.25f, 20, 30);
        auto copy = *set;
        ASSERT_TRUE(copy.update(0.25f));
        check(copy, 1, 2, 0.5f, 20, 30);
        ASSERT_TRUE(set->set_active_state("movement", "walk", false, true));
        ASSERT_TRUE(set->update(1.25f));
        check(*set, 1, 0, 0.25f, 20, 10);
        ASSERT_TRUE(set->set_active_state("movement", "invalid"));
        for (unsigned attempt = 0; attempt != 2; ++attempt) {
            auto invalid = set->active_state("movement");
            ASSERT_FALSE(invalid);
            EXPECT_TRUE(invalid.error().is<JsonException>());
        }
        ASSERT_TRUE(set->set_active_state("movement", "walk", false, true));
        ASSERT_TRUE(set->update(1.25f));
        check(*set, 1, 0, 0.25f, 20, 10);
        ASSERT_TRUE(set->set_active_state("movement", "run", false, true));
        ASSERT_TRUE(set->update(1.25f));
        check(*set, 1, 0, 0.25f, 50, 40);
        check(copy, 1, 2, 0.5f, 20, 30);
    });

const GameTestRegistration ASSETS_SAMPLE_DEFERRED_FRAME_VALIDATION(
    "AssetsTest", "SampleOnlyValidatesTransformFramesWhenConsumed", [](GameTest&) {
        auto config = Json::parse(R"({
      "stateTypes":{"movement":{"default":"walk","states":{"walk":{"frames":3,"cycle":3,"mode":"loop"}}}},
      "parts":{"body":{
        "properties":{"interpolated":false},
        "partStates":{"movement":{"walk":{"frameProperties":{
          "transforms":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[10,0]]],7]
        }}}}
      }}
    })");
        ASSERT_TRUE(config);
        auto animation = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(animation);
        ASSERT_TRUE(animation->update(1.25f));
        AnimatedPartSet::Sample sample;
        animation->prepare_sample(sample, 1);
        auto currentOnly = animation->active_part("body", sample);
        ASSERT_TRUE(currentOnly);
        EXPECT_FLOAT_EQ(currentOnly->get().xTranslationAnimation, 10);
        animation->prepare_sample(sample, 1);
        ASSERT_TRUE(animation->active_part("body", sample));
        auto definition = animation->parts().get("body");
        ASSERT_TRUE(definition);
        definition->get().partProperties["interpolated"] = true;
        definition->get().activePartDirty = true;
        animation->prepare_sample(sample, 1);
        auto invalidNext = animation->active_part("body", sample);
        ASSERT_FALSE(invalidNext);
        EXPECT_TRUE(invalidNext.error().is<JsonException>());
        definition->get().partProperties["interpolated"] = false;
        definition->get().activePartDirty = true;
        auto recovered = animation->active_part("body", sample);
        ASSERT_TRUE(recovered);
        EXPECT_FLOAT_EQ(recovered->get().xTranslationAnimation, 10);
        ASSERT_TRUE(animation->update(1));
        animation->prepare_sample(sample, 1);
        auto invalidCurrent = animation->active_part("body", sample);
        ASSERT_FALSE(invalidCurrent);
        EXPECT_TRUE(invalidCurrent.error().is<JsonException>());
        ASSERT_TRUE(animation->set_state_type_enabled("movement", false));
        animation->prepare_sample(sample, 1);
        auto unused = animation->active_part("body", sample);
        ASSERT_TRUE(unused);
        EXPECT_FALSE(unused->get().activeState);
        EXPECT_FLOAT_EQ(unused->get().xTranslationAnimation, 0);
    });

const GameTestRegistration EFFECT_SOURCE_PARTICLE_CACHE(
    "EffectSourceTest", "LazyParticleChoicesRetainOwnedResultsAndStageErrors",
    [](GameTest& fixture) {
        Json definition =
            JsonObject{{"duration", 1},
                       {"durationVariance", 0},
                       {"loops", true},
                       {"start",
                        JsonObject{{"particles", JsonArray{JsonArray{"start-a", "start-b"}}}}},
                       {"particles", JsonArray{JsonArray{"loop"}}},
                       {"stop", JsonObject{{"particles", JsonArray{7}}}}};
        auto source = EffectSource::create(fixture.root(), "normal", definition);
        ASSERT_TRUE(source);
        auto initial = (*source)->particles();
        ASSERT_TRUE(initial);
        EXPECT_EQ(*initial, (List<String>{"start-a", "start-b"}));
        (*initial)[0] = "caller-owned change";
        auto repeated = (*source)->particles();
        ASSERT_TRUE(repeated);
        EXPECT_EQ(*repeated, (List<String>{"start-a", "start-b"}));
        (*source)->finish_event_collection();
        (*source)->tick(2);
        auto loop = (*source)->particles();
        ASSERT_TRUE(loop);
        EXPECT_EQ(*loop, (List<String>{"loop"}));
        (*source)->finish_event_collection();
        auto afterCollection = (*source)->particles();
        ASSERT_TRUE(afterCollection);
        EXPECT_EQ(*afterCollection, List<String>{});
        (*source)->stop();
        (*source)->tick(0);
        auto final = (*source)->particles();
        ASSERT_FALSE(final);
        EXPECT_TRUE(final.error().is<JsonException>());
        auto repaired =
            definition.set("stop", JsonObject{{"particles", JsonArray{JsonArray{"stop"}}}});
        ASSERT_TRUE(repaired);
        auto replacement = EffectSource::create(fixture.root(), "normal", *repaired);
        ASSERT_TRUE(replacement);
        (*replacement)->finish_event_collection();
        (*replacement)->stop();
        (*replacement)->tick(0);
        auto freshFinal = (*replacement)->particles();
        ASSERT_TRUE(freshFinal);
        EXPECT_EQ(*freshFinal, (List<String>{"stop"}));
    });

const GameTestRegistration EFFECT_DUPLICATE_KINDS(
    "EffectSourceTest", "RejectsCaseAliasesInEitherFileOrder", [](GameTest& fixture) {
        for (bool reversed : {false, true}) {
            auto directory = File::temporary_directory(fixture.root().random());
            if (!GameTest::check(bool(directory), "create duplicate effect-source fixture"))
                return;
            auto cleanup = make_scope_exit([&] {
                GameTest::check(bool(File::remove_all(*directory)), "remove duplicate fixture");
            });
            String mixed = R"({"kind":"Spark"})";
            String lower = R"({"kind":"spark"})";
            auto root = effect_test_root(fixture, *directory,
                                         {{"first.effectsource", reversed ? mixed : lower},
                                          {"second.effectsource", reversed ? lower : mixed}});
            if (!GameTest::check(bool(root), root ? "open duplicate fixture" : root.error().what()))
                return;
            auto assets = (*root)->assets();
            if (!GameTest::check(bool(assets), "open duplicate fixture assets"))
                return;
            auto paths = (*assets)->scan_extension("effectsource");
            if (!GameTest::check(paths && paths->get().size() == 2,
                                 "find both effect sources in scan order"))
                return;
            auto const& duplicatePath = std::next(paths->get().begin())->string();
            auto duplicate = (*assets)->json(duplicatePath);
            auto kind =
                duplicate ? duplicate->get<String>("kind") : std::unexpected(duplicate.error());
            if (!GameTest::check(bool(kind), "read the second asset's exact kind spelling"))
                return;

            auto database = (*root)->content().get<EffectSourceDatabase>();
            if (!GameTest::check(!database,
                                 "reject case-insensitive duplicates even without definitions"))
                return;
            auto const& summary = database.error().diagnostic_summary();
            GameTest::check(summary && summary->asset == duplicatePath.utf8() &&
                                summary->operation == "Loading effect source" &&
                                summary->assetProvider.contains(
                                    File::relative_to(*directory, "assets").utf8()) &&
                                summary->reason.contains(
                                    Star::format("Duplicate effect source asset kind Name {}.",
                                                 *kind)),
                            "diagnose the second source's actual path, provider, and original kind "
                            "spelling");
        }
    });

const GameTestRegistration EFFECT_DEFINITION_SNAPSHOTS(
    "EffectSourceTest", "ValidatesDefinitionOnUseAndKeepsRetiredSnapshots", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!GameTest::check(bool(directory), "create effect-source snapshot fixture"))
            return;
        auto cleanup = make_scope_exit([&] {
            GameTest::check(bool(File::remove_all(*directory)), "remove snapshot fixture");
        });
        auto root = effect_test_root(
            fixture, *directory,
            {{"missing.effectsource", R"({"kind":"Missing"})"},
             {"wrong.effectsource", R"({"kind":"Wrong","definition":[]})"},
             {"null.effectsource", R"({"kind":"Null","definition":null})"},
             {"retained.effectsource",
              R"({"kind":"Retained","definition":{"start":{"particles":[["old"]]}}})"}});
        if (!GameTest::check(bool(root), root ? "open snapshot fixture" : root.error().what()))
            return;
        auto& random = (*root)->random();
        constexpr std::uint64_t SEED = 0x535041524bull;
        random.seed(SEED);
        auto oldDatabase = (*root)->content().get<EffectSourceDatabase>();
        if (!GameTest::check(bool(oldDatabase),
                             "register kinds without validating their definitions"))
            return;
        for (String const& kind : StringList{"mISSING", "wRONG", "nULL"}) {
            auto rejected = (*oldDatabase)->create_source(kind, "hand");
            GameTest::check(!rejected && rejected.error().is<JsonException>(),
                            Star::format("instantiating kind '{}' validates its missing or "
                                         "non-object definition",
                                         kind));
        }
        auto unknown = (*oldDatabase)->create_source("NotRegistered", "hand");
        GameTest::check(!unknown && unknown.error().what().contains("NotRegistered"),
                        "unknown-kind lookup preserves the caller's spelling");
        GameTest::check(random.next_u64() == RandomSource(SEED).next_u64(),
                        "registration and rejected definitions do not consume RNG");

        auto retained = (*oldDatabase)->create_source("rETAINED", "hand");
        if (!GameTest::check(retained && (*retained)->effect_spawn_location() == String("hand"),
                             "instantiate the original definition with the suggested location"))
            return;
        auto path =
            File::relative_to(File::relative_to(*directory, "assets"), "retained.effectsource");
        auto rewritten = File::write_file(
            String(
                R"({"kind":"Retained","definition":{"location":"back","start":{"particles":[["new"]]}}})"),
            path);
        if (!GameTest::check(rewritten && (*root)->reload(), "replace the asset and reload Root"))
            return;
        auto newDatabase = (*root)->content().get<EffectSourceDatabase>();
        if (!GameTest::check(newDatabase && *newDatabase != *oldDatabase,
                             "open the replacement catalog"))
            return;
        auto fromOld = (*oldDatabase)->create_source("Retained", "hand");
        auto fromNew = (*newDatabase)->create_source("Retained", "hand");
        if (!GameTest::check(fromOld && fromNew &&
                                 (*fromOld)->effect_spawn_location() == String("hand") &&
                                 (*fromNew)->effect_spawn_location() == String("back"),
                             "old and new catalogs keep their own locations"))
            return;

        std::weak_ptr oldLifetime(*oldDatabase);
        oldDatabase->reset();
        if (!GameTest::check(oldLifetime.expired(),
                             "retire the old catalog before reading its instances' stages"))
            return;
        auto initial = (*retained)->particles();
        auto retired = (*fromOld)->particles();
        auto replacement = (*fromNew)->particles();
        GameTest::check(initial && retired && replacement && *initial == List<String>{"old"} &&
                            *retired == *initial && *replacement == List<String>{"new"},
                        "lazy stage reads retain the original definition after catalog retirement");
    });

const GameTestRegistration EFFECT_PARTICLE_PAYLOAD(
    "EffectSourceTest", "ParticleHelperPreservesChoiceOrderPositionsAndRandomDraws",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!GameTest::check(bool(directory), "create effect particle fixture"))
            return;
        auto cleanup = make_scope_exit([&] {
            GameTest::check(bool(File::remove_all(*directory)), "remove effect particle fixture");
        });
        auto root = effect_test_root(
            fixture, *directory,
            {{"spark.particle",
              R"({"kind":"Spark","definition":{"type":"ember","size":4,"position":[4,5],"variance":{"size":0.5}}})"}});
        if (!GameTest::check(bool(root),
                             root ? "open effect particle fixture" : root.error().what()))
            return;
        if (!GameTest::check(bool((*root)->content().get<ParticleDatabase>()),
                             "warm the named particle catalog"))
            return;
        Json const named("sPaRk");
        Json const inlineDefinition = JsonObject{{"type", "streak"},
                                                 {"size", 2},
                                                 {"position", JsonArray{1, 2}},
                                                 {"variance", Json()}};
        Vec2F const offset(10, 20);
        constexpr std::uint64_t SEED = 0x535041524bull;
        auto& random = (*root)->random();
        random.seed(SEED);
        RandomSource oracle(SEED);
        auto checkParticles = [&](Json const& config, std::initializer_list<Particle::Type> types) {
            auto particles = particles_from_definition(**root, config, offset);
            if (!GameTest::check(particles && particles->size() == types.size(),
                                 particles ? "selected particle count matches"
                                           : particles.error().what()))
                return false;
            std::size_t index = 0;
            for (auto type : types) {
                bool const isNamed = type == Particle::Type::Ember;
                auto sizeDraw = oracle.uniform_float() * 2.0f - 1.0f;
                for (unsigned draw = 1; draw < 11; ++draw)
                    oracle.uniform_float();
                auto const& particle = (*particles)[index++];
                if (!GameTest::check(particle.type == type &&
                                         std::abs(particle.size -
                                                  (isNamed ? 4 + 0.5f * sizeDraw : 2)) < 0.0001f &&
                                         particle.position ==
                                             (isNamed ? Vec2F(4, 5) : offset + Vec2F(1, 2)),
                                     "selection preserves particle order and variance; only inline "
                                     "particles receive the offset"))
                    return false;
            }
            return GameTest::check(random.next_u64() == oracle.next_u64(),
                                   "particle helper preserves the next RNG value");
        };
        if (!checkParticles(named, {Particle::Type::Ember}) ||
            !checkParticles(inlineDefinition, {Particle::Type::Streak}) ||
            !checkParticles(Json(), {}) || !checkParticles(JsonArray{}, {}))
            return;

        auto first = oracle.uniform_uint(1) == 0 ? Particle::Type::Ember : Particle::Type::Streak;
        auto second =
            first == Particle::Type::Ember ? Particle::Type::Streak : Particle::Type::Ember;
        if (!checkParticles(JsonArray{JsonArray{named, inlineDefinition},
                                      JsonArray{inlineDefinition, named}},
                            {first, second}))
            return;
        oracle.uniform_uint(0);
        if (!checkParticles(JsonArray{Json()}, {}))
            return;
        oracle.uniform_uint(0);
        if (!checkParticles(JsonArray{JsonArray{}}, {}))
            return;

        oracle.uniform_uint(0);
        auto invalid = particles_from_definition(**root, JsonArray{JsonArray{Json()}}, offset);
        GameTest::
            check(!invalid && invalid.error().is<JsonException>() &&
                      random.next_u64() == oracle.next_u64(),
                  "null inside a selected particle list is invalid; a null selection is empty");
    });

const GameTestRegistration EFFECT_SOUND_PAYLOAD(
    "EffectSourceTest", "SoundHelperPreservesChoiceOrderPositionsAndRandomDraws",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!GameTest::check(bool(directory), "create effect sound fixture"))
            return;
        auto cleanup = make_scope_exit([&] {
            GameTest::check(bool(File::remove_all(*directory)), "remove effect sound fixture");
        });
        auto root = effect_test_root(fixture, *directory, {});
        if (!GameTest::check(bool(root), root ? "open effect sound fixture" : root.error().what()))
            return;
        auto assets = (*root)->assets();
        if (!GameTest::check(bool(assets), "open effect sound assets"))
            return;
        auto clip = (*assets)->audio("/loop.wav");
        if (!GameTest::check(bool(clip), "load the reference PCM clip"))
            return;
        Json const resource("/loop.wav");
        Json const configured =
            JsonObject{{"resource", resource},     {"volume", 0.5}, {"pitch", 0.5},
                       {"pitchVariability", 0.25}, {"loops", 2},    {"audioRangeMultiplier", 3}};
        Vec2F const position(9, 12);
        constexpr std::uint64_t SEED = 0x535041524bull;
        auto& random = (*root)->random();
        random.seed(SEED);
        RandomSource oracle(SEED);
        auto checkSounds = [&](Json const& config, std::initializer_list<bool> configuredEntries) {
            auto sounds = sounds_from_definition(**root, config, position);
            if (!GameTest::check(sounds && sounds->size() == configuredEntries.size(),
                                 sounds ? "selected sound count matches" : sounds.error().what()))
                return false;
            std::size_t index = 0;
            for (bool isConfigured : configuredEntries) {
                auto pitchDraw = oracle.uniform_float() * 2.0f - 1.0f;
                auto const& sound = (*sounds)[index++];
                int const loops = isConfigured ? 2 : 0;
                if (!GameTest::check(sound->position() == position && sound->loops() == loops &&
                                         sound->range_multiplier() == (isConfigured ? 3.0f : 1.0f),
                                     "sound order, position, loop count, and range match the "
                                     "selected entries"))
                    return false;
                auto reference = AudioInstance::create(**clip);
                if (!GameTest::check(bool(reference), "create the independent sound reference"))
                    return false;
                (*reference)->set_position(position);
                (*reference)->set_loops(loops);
                (*reference)->set_volume(isConfigured ? 0.5f : 1.0f);
                (*reference)->set_pitch_multiplier(isConfigured ? 0.5f + 0.25f * pitchDraw : 1.0f);
                Mixer actualMixer((*root)->logger(), 8000, 1),
                    referenceMixer((*root)->logger(), 8000, 1);
                std::array<std::int16_t, 8> actualPcm, referencePcm;
                if (!GameTest::check(actualMixer.play(sound) && referenceMixer.play(*reference) &&
                                         actualMixer.read(actualPcm, actualPcm.size()) &&
                                         referenceMixer.read(referencePcm, referencePcm.size()),
                                     "mix a short PCM sample from each sound"))
                    return false;
                if (!GameTest::check(actualPcm == referencePcm &&
                                         std::ranges::any_of(referencePcm,
                                                             [](std::int16_t value) {
                                                                 return value != 0;
                                                             }),
                                     "the public helper preserves sound volume and sampled pitch"))
                    return false;
            }
            return GameTest::check(random.next_u64() == oracle.next_u64(),
                                   "sound helper preserves the next RNG value");
        };
        if (!checkSounds(resource, {false}) || !checkSounds(configured, {true}) ||
            !checkSounds(Json(), {}) || !checkSounds(JsonArray{}, {}))
            return;

        auto configuredFirst = oracle.uniform_uint(1) == 0;
        if (!checkSounds(JsonArray{JsonArray{configured, resource},
                                   JsonArray{resource, configured}},
                         {configuredFirst, !configuredFirst}))
            return;
        oracle.uniform_uint(0);
        if (!checkSounds(JsonArray{Json()}, {}))
            return;
        oracle.uniform_uint(0);
        if (!checkSounds(JsonArray{JsonArray{}}, {}))
            return;

        oracle.uniform_uint(0);
        auto invalid = sounds_from_definition(**root, JsonArray{JsonArray{Json()}}, position);
        GameTest::check(!invalid && invalid.error().is<JsonException>() &&
                            random.next_u64() == oracle.next_u64(),
                        "null inside a selected sound list is invalid; a null selection is empty");
    });

const GameTestRegistration PARTICLE_CATALOG_DUPLICATE_KINDS(
    "ParticleDatabase", "CaseAliasesAttributeDuplicatesToTheSecondDefinition",
    [](GameTest& fixture) {
        for (bool reversed : {false, true}) {
            SCOPED_TRACE(reversed);
            auto directory = File::temporary_directory(fixture.root().random());
            ASSERT_TRUE(directory);
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
            String mixed = R"({"kind":"Spark","definition":{}})";
            String lower = R"({"kind":"spark","definition":{}})";
            auto root = effect_test_root(fixture, *directory,
                                         {{"first.particle", reversed ? mixed : lower},
                                          {"second.particle", reversed ? lower : mixed}});
            ASSERT_TRUE(root) << root.error().what();
            auto assets = (*root)->assets();
            ASSERT_TRUE(assets) << assets.error().what();
            auto files = (*assets)->scan_extension("particle");
            ASSERT_TRUE(files) << files.error().what();
            ASSERT_EQ(files->get().size(), 2u);
            auto const& duplicatePath = std::next(files->get().begin())->string();
            auto duplicate = (*assets)->json(duplicatePath);
            ASSERT_TRUE(duplicate) << duplicate.error().what();
            auto duplicateKind = duplicate->get<String>("kind");
            ASSERT_TRUE(duplicateKind) << duplicateKind.error().what();

            auto database = (*root)->content().get<ParticleDatabase>();
            ASSERT_FALSE(database);
            auto const& summary = database.error().diagnostic_summary();
            ASSERT_TRUE(summary);
            EXPECT_EQ(summary->asset, duplicatePath.utf8());
            EXPECT_EQ(summary->operation, "Loading particle");
            EXPECT_TRUE(
                summary->assetProvider.contains(File::relative_to(*directory, "assets").utf8()));
            EXPECT_TRUE(summary->reason.contains(
                Star::format("Duplicate particle asset kind Name {}.", *duplicateKind)));
        }
    });

const GameTestRegistration PARTICLE_CATALOG_VARIANTS(
    "ParticleDatabase", "NamedAndInlineDirectAndReusableParticlesMatchEveryDraw",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        String definition = R"({
      "type":"textured","image":"spark.png","size":20,"position":[21,22],
      "initialVelocity":[23,24],"finalVelocity":[25,26],"rotation":60,"angularVelocity":120,
      "approach":[27,28],"length":29,"timeToLive":30,
      "variance":{"size":1,"position":[2,3],"initialVelocity":[4,5],"finalVelocity":[6,7],
        "rotation":30,"angularVelocity":45,"length":10,"timeToLive":11}
    })";
        auto root =
            effect_test_root(fixture, *directory,
                             {{"spark.particle",
                               String(R"({"kind":"SpArK","definition":)") + definition + "}"}});
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<ParticleDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto mixedConfig = (*database)->config("SpArK");
        ASSERT_TRUE(mixedConfig) << mixedConfig.error().what();
        EXPECT_EQ((*mixedConfig)->kind(), String("SpArK"));
        for (String const& spelling : {String("spark"), String("SPARK"), String("sPaRk")}) {
            auto config = (*database)->config(spelling);
            ASSERT_TRUE(config) << config.error().what();
            EXPECT_EQ(*config, *mixedConfig);
        }
        EXPECT_FALSE((*database)->config("missing"));

        auto inlineConfig = Json::parse(definition);
        ASSERT_TRUE(inlineConfig) << inlineConfig.error().what();
        auto zeroVarianceConfig =
            Json::parse(R"({"type":"ember","size":20,"variance":{"length":0}})");
        ASSERT_TRUE(zeroVarianceConfig) << zeroVarianceConfig.error().what();
        Json const name("sPaRk");
        constexpr std::uint64_t SEED = 0x535041524bull;
        auto& random = (*root)->random();
        struct VariantCase {
            Json const& specification;
            Json const& definition;
            String relativePath;
            bool zeroVariance = false;
        };
        for (auto const& test :
             std::array{VariantCase{name, *inlineConfig, ""},
                        VariantCase{*inlineConfig, *inlineConfig, "/local/definition.animation"},
                        VariantCase{*zeroVarianceConfig, *zeroVarianceConfig, "", true}}) {
            auto base = Particle::create(**root, test.definition, test.relativePath);
            ASSERT_TRUE(base) << base.error().what();
            random.seed(SEED);
            RandomSource oracle(SEED);
            auto creator = (*database)->particle_creator(test.specification, test.relativePath);
            ASSERT_TRUE(creator) << creator.error().what();
            for (unsigned trial = 0; trial != 4; ++trial) {
                std::array<float, 11> draws;
                for (auto& draw : draws)
                    draw = oracle.uniform_float() * 2.0f - 1.0f;
                Particle actual;
                if ((trial & 1) == 0) {
                    auto direct = (*database)->particle(test.specification, test.relativePath);
                    ASSERT_TRUE(direct) << direct.error().what();
                    actual = std::move(*direct);
                } else {
                    actual = (*creator)();
                }
                auto delta = [&](std::size_t index, float scale) {
                    return test.zeroVariance ? 0.0f : draws[index] * scale;
                };
                EXPECT_FLOAT_EQ(actual.size, base->size + delta(0, 1));
                EXPECT_FLOAT_EQ(actual.position[0], base->position[0] + delta(1, 2));
                EXPECT_FLOAT_EQ(actual.position[1], base->position[1] + delta(2, 3));
                EXPECT_FLOAT_EQ(actual.velocity[0], base->velocity[0] + delta(3, 4));
                EXPECT_FLOAT_EQ(actual.velocity[1], base->velocity[1] + delta(4, 5));
                EXPECT_FLOAT_EQ(actual.finalVelocity[0], base->finalVelocity[0] + delta(5, 6));
                EXPECT_FLOAT_EQ(actual.finalVelocity[1], base->finalVelocity[1] + delta(6, 7));
                EXPECT_FLOAT_EQ(actual.rotation,
                                base->rotation + delta(7, 30 * std::numbers::pi / 180.0f));
                EXPECT_FLOAT_EQ(actual.angularVelocity,
                                base->angularVelocity + delta(8, 45 * std::numbers::pi / 180.0f));
                EXPECT_FLOAT_EQ(actual.length, base->length + delta(9, 10));
                EXPECT_FLOAT_EQ(actual.timeToLive, base->timeToLive + delta(10, 11));
                EXPECT_EQ(actual.baseSize, base->baseSize);
                EXPECT_EQ(actual.approach, base->approach);
                EXPECT_EQ(actual.string, base->string);
                EXPECT_EQ(random.next_u64(), oracle.next_u64());
            }
        }
    });

const GameTestRegistration EFFECT_IDENTITY_WIRE(
    "EffectSourceTest", "CanonicalRunningIdentityPreservesRawWireAndDisk", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = effect_test_root(
            fixture, *directory,
            {{"spark.effectsource",
              R"({"kind":"Spark","definition":{"duration":200,"start":{"sounds":"/loop.wav"}}})"},
             {"pulse.effectsource",
              R"({"kind":"Pulse","definition":{"start":{"sounds":"/loop.wav"}}})"},
             {"invalid.particle", R"({"kind":false})"}});
        ASSERT_TRUE(root) << root.error().what();
        auto master = EffectEmitter::create(**root);
        auto slave = EffectEmitter::create(**root);
        ASSERT_TRUE(master);
        ASSERT_TRUE(slave);
        EffectEventSink sink;
        ASSERT_TRUE((*master)->collect_render_events(sink));
        ASSERT_TRUE((*slave)->collect_render_events(sink));
        (*master)->add_effect_sources("hand", {"SPARK", "spark"});
        ASSERT_TRUE((*master)->tick(0, EntityMode::Master));
        auto disk = Json::parse(
            R"({"activeSources":[{"position":"hand","source":"SPARK"},{"position":"hand","source":"spark"}]})");
        ASSERT_TRUE(disk);
        EXPECT_EQ((*master)->to_json(), *disk);
        Set<std::pair<String, String>> const raw{{"hand", "SPARK"}, {"hand", "spark"}};
        DataStreamBuffer packet, legacy;
        ASSERT_TRUE(legacy << raw);
        ASSERT_TRUE((*master)->net_store(packet, {}));
        EXPECT_TRUE(std::ranges::equal(packet.span(), legacy.span()));
        ASSERT_TRUE(packet.seek(0));
        ASSERT_TRUE((*slave)->net_load(packet, {}));
        ASSERT_TRUE((*slave)->tick(0, EntityMode::Slave));
        EXPECT_FALSE(
            (*slave)->collect_render_events(sink));  // Position errors still precede event work.
        (*slave)->set_source_position("hand", {1, 2});
        ASSERT_TRUE((*slave)->collect_render_events(
            sink));  // Pure audio must not load the invalid particle DB.
        ASSERT_EQ(sink.accepted, "a");
        for (auto const& spelling : StringList{"sParK", "spark", "SPARK"}) {
            Json updated =
                JsonObject{{"activeSources",
                            JsonArray{JsonObject{{"position", "hand"}, {"source", spelling}}}}};
            ASSERT_TRUE((*slave)->from_json(updated));
            ASSERT_TRUE((*slave)->tick(0, EntityMode::Slave));
            ASSERT_TRUE((*slave)->collect_render_events(sink));
            EXPECT_EQ((*slave)->to_json(), updated);
            EXPECT_EQ(sink.accepted, "a");
        }
        // Expiry, unlike a mere case change, must restart a still-requested one-shot.
        (*master)->reset();
        (*master)->set_source_position("hand", {5, 6});
        for (std::size_t frame = 0; frame != 5; ++frame) {
            (*master)->add_effect_sources("hand", {"PULSE"});
            ASSERT_TRUE((*master)->tick(0, EntityMode::Master));
            ASSERT_TRUE((*master)->collect_render_events(sink));
        }
        EXPECT_EQ(sink.accepted, "aaaa");  // start, final, start, final, start

        // A failed reconciliation is retried even with an unchanged network field.
        (*master)->reset();
        for (std::size_t frame = 0; frame != 2; ++frame) {
            (*master)->add_effect_sources("hand", {"Spark", "unknown"});
            EXPECT_FALSE((*master)->tick(0, EntityMode::Master));
            ASSERT_TRUE((*master)->collect_render_events(sink));
            EXPECT_EQ(sink.accepted, "aaaaa");
        }
    });

const GameTestRegistration EFFECT_EMISSION_RETRY(
    "EffectSourceTest", "RetriesOnlyUnacceptedEventsWithoutNewDraws", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = effect_test_root(
            fixture, *directory,
            {{"sample.particle",
              R"({"kind":"sample","definition":{"type":"ember","variance":{"position":[1,1]}}})"},
             {"burst.effectsource", R"({
      "kind":"Burst","definition":{"duration":100,"start":{"particles":[["sample","sample"]]},
      "sounds":[[{"resource":"/loop.wav","loops":-1,"pitchVariability":0.2},
                 {"resource":"/loop.wav","loops":-1,"pitchVariability":0.2}]]}})"}});
        ASSERT_TRUE(root) << root.error().what();
        // Database construction is outside the compared RNG sequences.
        ASSERT_TRUE((*root)->content().get<EffectSourceDatabase>());
        ASSERT_TRUE((*root)->content().get<ParticleDatabase>());
        List<Vec2F> baselineParticles;
        std::uint64_t baselineRng = 0;
        for (auto failure : std::array<std::optional<std::size_t>, 4>{std::nullopt, 1u, 3u, 4u}) {
            (*root)->random().seed(0x535041524bull);
            auto emitter = EffectEmitter::create(**root);
            ASSERT_TRUE(emitter);
            EffectEventSink sink;
            ASSERT_TRUE((*emitter)->collect_render_events(sink));
            (*emitter)->set_source_position("a", {5, 6});
            (*emitter)->set_source_position("b", {7, 8});
            (*emitter)->add_effect_sources("a", {"burst"});
            (*emitter)->add_effect_sources("b", {"BURST"});
            ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
            sink.failAt = failure;
            auto result = (*emitter)->collect_render_events(sink);
            if (failure) {
                ASSERT_FALSE(result);
                ASSERT_EQ(sink.accepted.size(), *failure);
                auto particleIndex = sink.particles.size();
                auto audioIndex = sink.sounds.size();
                ASSERT_TRUE((*emitter)->collect_render_events(sink));
                if (sink.rejectedParticle) {
                    ASSERT_LT(particleIndex, sink.particles.size());
                    EXPECT_EQ(sink.particles[particleIndex], *sink.rejectedParticle);
                }
                if (sink.rejectedAudio) {
                    ASSERT_LT(audioIndex, sink.sounds.size());
                    EXPECT_EQ(sink.sounds[audioIndex], sink.rejectedAudio);
                }
            } else {
                ASSERT_TRUE(result) << result.error().what();
            }
            ASSERT_EQ(sink.accepted, "ppaappaa");
            ASSERT_TRUE((*emitter)->collect_render_events(sink));
            ASSERT_EQ(sink.accepted, "ppaappaa");
            auto next = (*root)->random().next_u64();
            if (!failure) {
                baselineParticles = sink.particles;
                baselineRng = next;
            } else {
                EXPECT_EQ(sink.particles, baselineParticles);
                EXPECT_EQ(next, baselineRng);
            }
            // Stopping the sources must still stop the exact main loops handed to the sink.
            Mixer mixer((*root)->logger(), 8000, 1);
            for (auto const& sound : sink.sounds) {
                EXPECT_EQ(sound->loops(), -1);
                ASSERT_TRUE(mixer.play(sound));
            }
            for (std::size_t frame = 0; frame < 2; ++frame) {
                ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
                ASSERT_TRUE((*emitter)->collect_render_events(sink));
            }
            std::array<std::int16_t, 8> samples;
            ASSERT_TRUE(mixer.read(samples, samples.size()));
            for (auto const& sound : sink.sounds)
                EXPECT_TRUE(sound->finished());
        }
        // A reset discards a rejected submission, even when the same source is requested again.
        auto emitter = EffectEmitter::create(**root);
        ASSERT_TRUE(emitter);
        EffectEventSink sink;
        ASSERT_TRUE((*emitter)->collect_render_events(sink));
        (*emitter)->set_source_position("a", {0, 0});
        (*emitter)->add_effect_sources("a", {"burst"});
        ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
        sink.failAt = 1;
        ASSERT_FALSE((*emitter)->collect_render_events(sink));
        (*emitter)->reset();
        (*emitter)->set_source_position("a", {100, 100});
        (*emitter)->add_effect_sources("a", {"burst"});
        ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
        ASSERT_TRUE((*emitter)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "pppaa");
        ASSERT_EQ(sink.particles.size(), 3u);
        EXPECT_GT(sink.particles[1][0], 98);
    });

const GameTestRegistration OBJECT_EVENT_RETRY(
    "ObjectRenderTest", "RetriesRejectedItemsAndPreservesRandomStream", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = effect_test_root(fixture, *directory,
                                     {{"event-retry-probe.object", R"({
      "objectName":"event-retry-probe","hasObjectItem":false,"health":10,
      "soundEffect":"/loop.wav","soundEffectRangeMultiplier":4,
      "damageTable":{"damageFactors":{"blockish":1},"damageRecovery":0,"maximumEffectTime":1},
      "orientations":[{"imageLayers":[],"spaces":[[0,0],[1,0]],"anchors":[]}],
      "particleEmitters":[
        {"emissionRate":1,"emissionVariance":0.2,"placeInSpaces":true,
         "particle":{"type":"text","text":"configured-a"},"particleVariance":{"position":[1,1]}},
        {"emissionRate":1,"emissionVariance":0.2,
         "particle":{"type":"text","text":"configured-b"},"particleVariance":{"position":[1,1]}}
      ],
      "animation":{"animatedParts":{"stateTypes":{"probe":{"default":"idle","states":{
        "idle":{"properties":{"persistentSound":"/loop.wav","persistentSoundRangeMultiplier":2,
                              "immediateSound":"/loop.wav","immediateSoundRangeMultiplier":3}}
      }}}},"particleEmitters":{"probe":{"active":true,"particles":[
        {"particle":{"type":"text","text":"animator-a","variance":{"position":[1,1]}}},
        {"particle":{"type":"text","text":"animator-b","variance":{"position":[1,1]}}}
      ]}}},
      "animationScripts":["/event-retry-probe.lua"]
    })"},
                                      {"event-retry-probe.lua", R"(
      function init()
        localAnimator.spawnParticle({type="text", text="scripted-a", variance={position={1,1}}}, {10,20})
        localAnimator.spawnParticle({type="text", text="scripted-b", variance={position={1,1}}}, {30,40})
        localAnimator.playAudio("/loop.wav", 0, 0.25)
        localAnimator.playAudio("/loop.wav", 0, 0.75)
      end
    )"}},
                                     true);
        ASSERT_TRUE(root) << root.error().what();
        auto& game = **root;
        auto assets = game.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_TRUE((*assets)->audio("/loop.wav"));
        ASSERT_TRUE(game.content().get<ParticleDatabase>());

        // Start a real headless client world by pumping its handshake without running a
        // background simulation that could consume the fixture's seeded random stream.
        auto universe =
            UniverseClient::create(game, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto storage = File::ephemeral_file(game.random());
        ASSERT_TRUE(storage);
        auto server = WorldServer::create(game, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto closeServer = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto client = WorldClient::create(game, MAIN_CLIENT_WORLD_ID, **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto closeClient = make_scope_exit([&] { EXPECT_TRUE((*client)->close()); });
        auto accepted = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                              SpawnTargetPosition(Vec2F(31, 42)), true);
        ASSERT_TRUE(accepted) << accepted.error().what();
        ASSERT_TRUE(*accepted);
        auto startPackets = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(startPackets) << startPackets.error().what();
        auto started = (*client)->handle_incoming_packets(*startPackets);
        ASSERT_TRUE(started) << started.error().what();
        auto acknowledged = (*server)->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                               (*client)->get_outgoing_packets());
        ASSERT_TRUE(acknowledged) << acknowledged.error().what();
        ASSERT_EQ((*client)->connection(), MIN_CLIENT_CONNECTION_ID);
        auto objects = game.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();
        auto master = (*objects)->create_object("event-retry-probe");
        ASSERT_TRUE(master) << master.error().what();
        TileEntity& masterTile = **master;
        ASSERT_TRUE(masterTile.set_tile_position({31, 42}));
        ASSERT_TRUE((*master)->init(**server, 1, EntityMode::Master));
        auto releaseMaster = make_scope_exit([&] { EXPECT_TRUE((*master)->uninit()); });
        auto stored = (*master)->net_store();
        ASSERT_TRUE(stored) << stored.error().what();
        auto state = (*master)->write_net_state();
        ASSERT_TRUE(state) << state.error().what();

        using SoundFingerprint = std::tuple<int, float, std::optional<Vec2F>, double>;
        List<Vec2F> baselineParticles;
        List<SoundFingerprint> baselineSounds;
        std::uint64_t baselineRng = 0;
        for (auto failure :
             std::array<std::optional<std::size_t>, 7>{std::nullopt, 1u, 2u, 4u, 6u, 8u, 10u}) {
            SCOPED_TRACE(failure.value_or(11u));
            auto object = (*objects)->net_load_object(*stored);
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->read_net_state(state->first));
            game.random().seed(0x4f424a454354ull);
            ASSERT_TRUE((*object)->init(**client, 1, EntityMode::Slave));
            auto releaseObject = make_scope_exit([&] {
                if ((*object)->in_world())
                    EXPECT_TRUE((*object)->uninit());
            });
            TileEntity& tile = **object;
            auto damaged = tile.damage_tiles({}, {}, {TileDamageType::Blockish, 1.0f});
            ASSERT_TRUE(damaged) << damaged.error().what();
            ASSERT_FALSE(*damaged);
            auto updated = (*object)->update(0, 0);
            ASSERT_TRUE(updated) << updated.error().what();

            struct ObjectEventSink : EffectEventSink {
                StringList labels;
                std::expected<void, StarException> add_particle(Particle&& particle) override {
                    auto submitted = EffectEventSink::add_particle(std::move(particle));
                    if (submitted)
                        labels.push_back(std::move(particle.string));
                    return submitted;
                }
            } sink;
            if (failure) {
                sink.failAt = failure;
                ASSERT_FALSE((*object)->collect_render_events(sink));
                ASSERT_EQ(sink.accepted.size(), *failure);
                auto const particleIndex = sink.particles.size();
                auto const audioIndex = sink.sounds.size();
                auto const rejectedParticle = sink.rejectedParticle;
                auto const rejectedAudio = sink.rejectedAudio;
                sink.failAt = failure;
                ASSERT_FALSE((*object)->collect_render_events(sink));
                ASSERT_EQ(sink.accepted.size(), *failure);
                EXPECT_EQ(sink.rejectedParticle, rejectedParticle);
                EXPECT_EQ(sink.rejectedAudio, rejectedAudio);
                ASSERT_TRUE((*object)->collect_render_events(sink));
                if (rejectedParticle) {
                    ASSERT_LT(particleIndex, sink.particles.size());
                    EXPECT_EQ(sink.particles[particleIndex], *rejectedParticle);
                } else {
                    ASSERT_TRUE(rejectedAudio);
                    ASSERT_LT(audioIndex, sink.sounds.size());
                    EXPECT_EQ(sink.sounds[audioIndex], rejectedAudio);
                }
            } else {
                auto result = (*object)->collect_render_events(sink);
                ASSERT_TRUE(result) << result.error().what();
            }
            ASSERT_EQ(sink.accepted, "ppaaappppaa");
            EXPECT_EQ(sink.labels, (StringList{"configured-a", "configured-b", "animator-a",
                                               "animator-b", "scripted-a", "scripted-b"}));
            ASSERT_TRUE((*object)->collect_render_events(sink));
            ASSERT_EQ(sink.accepted, "ppaaappppaa");
            auto nextRng = game.random().next_u64();
            List<SoundFingerprint> sounds;
            for (auto const& sound : sink.sounds) {
                auto time = sound->current_time();
                ASSERT_TRUE(time) << time.error().what();
                sounds.emplace_back(sound->loops(), sound->range_multiplier(), sound->position(),
                                    *time);
            }
            EXPECT_EQ(sink.sounds[0]->range_multiplier(), 4.0f);
            EXPECT_EQ(sink.sounds[1]->range_multiplier(), 2.0f);
            EXPECT_EQ(sink.sounds[2]->range_multiplier(), 3.0f);
            if (!failure) {
                baselineParticles = sink.particles;
                baselineSounds = std::move(sounds);
                baselineRng = nextRng;
            } else {
                EXPECT_EQ(sink.particles, baselineParticles);
                EXPECT_EQ(sounds, baselineSounds);
                EXPECT_EQ(nextRng, baselineRng);
            }
            Mixer mixer(game.logger(), 8000, 1);
            ASSERT_EQ(sink.sounds[0]->loops(), -1);
            ASSERT_TRUE(mixer.play(sink.sounds[0]));
            ASSERT_TRUE((*object)->uninit());
            std::array<std::int16_t, 8> output{};
            ASSERT_TRUE(mixer.read(output, output.size()));
            EXPECT_TRUE(sink.sounds[0]->finished());
        }
    });

const GameTestRegistration EFFECT_AUDIO_REPAIR(
    "EffectSourceTest", "AudioRepairResumesBatchAndPreservesLaterTick", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = effect_test_root(fixture, *directory,
                                     {{"sample.particle",
                                       R"({"kind":"sample","definition":{"type":"ember"}})"},
                                      {"broken.wav", "invalid audio"},
                                      {"burst.effectsource", R"({
      "kind":"Burst","definition":{"duration":1,"particles":[["sample"]],
      "start":{"particles":[["sample"]]},"sounds":[["/loop.wav","/broken.wav"]]}})"}});
        ASSERT_TRUE(root) << root.error().what();
        auto emitter = EffectEmitter::create(**root);
        ASSERT_TRUE(emitter);
        EffectEventSink sink;
        ASSERT_TRUE((*emitter)->collect_render_events(sink));
        (*emitter)->set_source_position("hand", {2, 3});
        (*emitter)->add_effect_sources("hand", {"Burst"});
        ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
        ASSERT_FALSE((*emitter)->collect_render_events(sink));
        ASSERT_EQ(sink.accepted, "p");
        (*emitter)->set_source_position("hand", {12, 13});
        (*emitter)->add_effect_sources("hand", {"BURST"});
        ASSERT_TRUE((*emitter)->tick(2, EntityMode::Master));
        auto wave = std::bit_cast<std::array<char, PCM_TEST_WAVE.size()>>(PCM_TEST_WAVE);
        ASSERT_TRUE(File::write_file(std::span<char const>(wave),
                                     File::relative_to(*directory, "assets/broken.wav")));
        ASSERT_TRUE((*root)->hot_reload());
        auto resumed = (*emitter)->collect_render_events(sink);
        ASSERT_TRUE(resumed) << resumed.error().what();
        EXPECT_EQ(sink.accepted, "paap");
        EXPECT_EQ(sink.particles, (List<Vec2F>{{2, 3}, {12, 13}}));
        ASSERT_EQ(sink.sounds.size(), 2u);
        for (auto const& sound : sink.sounds)
            EXPECT_EQ(sound->position(), Vec2F(2, 3));
    });

const GameTestRegistration ASSETS_WAV_SIGNATURES_AND_PCM_SAMPLES(
    "AssetsTest", "WavSignaturesAndPcmSamples", [](GameTest&) {
        auto bytes = PCM_TEST_WAVE;
        auto device = [&]() -> std::expected<std::unique_ptr<Buffer>, StarException> {
            auto buffer = std::make_unique<Buffer>();
            auto written =
                buffer->write_full({reinterpret_cast<char const*>(bytes.data()), bytes.size()});
            if (!written)
                return std::unexpected(std::move(written.error()));
            auto sought = buffer->seek(0);
            if (!sought)
                return std::unexpected(std::move(sought.error()));
            return buffer;
        };
        auto input = device();
        ASSERT_TRUE(input);
        auto audio = Audio::create(std::move(*input), "signature-regression.wav");
        ASSERT_TRUE(audio);
        EXPECT_FALSE(audio->compressed());
        EXPECT_EQ(audio->channels(), 1u);
        EXPECT_EQ(audio->sample_rate(), 8000u);
        std::array<std::int16_t, 2> samples{};
        auto read = audio->read(samples);
        ASSERT_TRUE(read);
        ASSERT_EQ(*read, samples.size());
        EXPECT_EQ(samples[0], 0x1234);
        EXPECT_EQ(samples[1], -2);

        ASSERT_TRUE(audio->seek_sample(1));
        auto cloned = audio->clone();
        ASSERT_TRUE(cloned);
        ASSERT_TRUE(audio->seek_sample(0));
        EXPECT_EQ(cloned->current_sample(), 1u);
        Audio moved(std::move(*audio));
        *audio = std::move(*cloned);
        // Replacing the original decoder must not invalidate a clone's shared PCM storage.
        ASSERT_TRUE(audio->seek_sample(0));
        moved = std::move(*audio);
        EXPECT_FALSE(moved.seek_sample(3));
        EXPECT_EQ(moved.current_sample(), 0u);
        read = moved.read(samples);
        ASSERT_TRUE(read);
        EXPECT_EQ(*read, samples.size());
        EXPECT_EQ(samples[0], 0x1234);
        EXPECT_EQ(samples[1], -2);

        // High-bit signature bytes must be classified as unsigned characters.
        bytes[12] = 0xff;
        auto invalidFmtInput = device();
        ASSERT_TRUE(invalidFmtInput);
        auto invalidFmt = Audio::create(std::move(*invalidFmtInput), "invalid-fmt.wav");
        ASSERT_FALSE(invalidFmt);
        EXPECT_TRUE(invalidFmt.error().is<AudioException>());
        bytes[12] = 'f';
        bytes[36] = 0x80;
        auto invalidDataInput = device();
        ASSERT_TRUE(invalidDataInput);
        auto invalidData = Audio::create(std::move(*invalidDataInput), "invalid-data.wav");
        ASSERT_FALSE(invalidData);
        EXPECT_TRUE(invalidData.error().is<AudioException>());
    });

const GameTestRegistration
    AUDIO_MIXER_GROUP_BINDINGS("AssetsTest", "AudioMixerGroupLuaContract", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto input = (*assets)->open_file("/sfx/interface/voice_on.ogg");
        ASSERT_TRUE(input);
        auto audio = Audio::create(std::move(*input), "mixer-group.ogg");
        ASSERT_TRUE(audio);
        auto instance = AudioInstance::create(*audio);
        ASSERT_TRUE(instance);
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto context = (*engine)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->set("audio", *instance));
        ASSERT_TRUE(context->load(R"LUA(
    function selectGroup(group)
      audio:setMixerGroup(group)
      return audio:mixerGroup()
    end
  )LUA"));
        struct GroupCase {
            std::string_view input;
            std::string_view canonical;
            MixerGroup group;
        };
        for (auto const& [inputName, canonical, group] :
             std::to_array<GroupCase>({{"eFfEcTs", "Effects", MixerGroup::Effects},
                                       {"MUSIC", "Music", MixerGroup::Music},
                                       {"cinematic", "Cinematic", MixerGroup::Cinematic},
                                       {"Instruments", "Instruments", MixerGroup::Instruments}})) {
            auto selected = context->invoke_path<String>("selectGroup", String(inputName));
            ASSERT_TRUE(selected);
            EXPECT_EQ((*instance)->mixer_group(), group);
            EXPECT_EQ(selected->utf8(), canonical);
        }
        for (auto const& invalid :
             {String("unknown"), String("Músic"), String(std::string("Music\0Effects", 13)),
              String(std::string(1, static_cast<char>(0xff)))}) {
            auto selected = context->invoke_path<String>("selectGroup", invalid);
            EXPECT_FALSE(selected);
            EXPECT_EQ((*instance)->mixer_group(), MixerGroup::Instruments);
        }
        auto recovered = context->invoke_path<String>("selectGroup", String("effects"));
        ASSERT_TRUE(recovered);
        EXPECT_EQ(*recovered, "Effects");
        EXPECT_EQ((*instance)->mixer_group(), MixerGroup::Effects);
    });

const GameTestRegistration ASSETS_OGG_CLONE_LIFETIMES(
    "AssetsTest", "OggCloneIndependentCursorsAndLifetime", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto input = (*assets)->open_file("/sfx/interface/voice_on.ogg");
        ASSERT_TRUE(input);
        auto created = Audio::create(std::move(*input), "clone-lifetime.ogg");
        ASSERT_TRUE(created);
        std::optional<Audio> owner(std::move(*created));
        ASSERT_TRUE(owner->compressed());
        auto total = owner->total_samples();
        ASSERT_TRUE(total);
        ASSERT_GT(*total, 0u);
        ASSERT_TRUE(owner->seek_sample(*total / 2));
        auto cloned = owner->clone();
        ASSERT_TRUE(cloned);
        EXPECT_EQ(cloned->current_sample(), *total / 2);
        ASSERT_TRUE(owner->seek_sample(0));
        EXPECT_EQ(cloned->current_sample(), *total / 2);

        // A rejected seek leaves the original decoder usable at its existing cursor.
        EXPECT_FALSE(owner->seek_sample(*total + 1));
        EXPECT_EQ(owner->current_sample(), 0u);
        std::array<std::int16_t, 64> original{};
        auto read = owner->read(original);
        ASSERT_TRUE(read);
        ASSERT_GT(*read, 0u);
        owner.reset();
        ASSERT_TRUE(cloned->seek_sample(0));
        std::array<std::int16_t, 64> replay{};
        auto replayed = cloned->read(replay);
        ASSERT_TRUE(replayed);
        EXPECT_EQ(*replayed, *read);
        EXPECT_EQ(replay, original);

        auto pivot = *total / 2;
        ASSERT_TRUE(cloned->seek_sample(pivot));
        auto compressedReference = cloned->clone();
        ASSERT_TRUE(compressedReference);
        std::array<std::int16_t, 64> suffix{};
        auto suffixCount = compressedReference->read(suffix);
        ASSERT_TRUE(suffixCount);
        ASSERT_TRUE(cloned->uncompress());
        EXPECT_EQ(cloned->total_samples(), *total);
        EXPECT_EQ(cloned->current_sample(), pivot);
        replay.fill(0);
        replayed = cloned->read(replay);
        ASSERT_TRUE(replayed);
        EXPECT_EQ(*replayed, *suffixCount);
        EXPECT_EQ(replay, suffix);

        ASSERT_TRUE(compressedReference->seek_sample(*total));
        ASSERT_TRUE(compressedReference->uncompress());
        EXPECT_EQ(compressedReference->total_samples(), *total);
        EXPECT_EQ(compressedReference->current_sample(), *total);
        EXPECT_EQ(compressedReference->read(replay), 0u);

        ASSERT_TRUE(cloned->seek_sample(0));
        ASSERT_TRUE(cloned->uncompress());
        EXPECT_FALSE(cloned->compressed());
        ASSERT_TRUE(cloned->seek_sample(0));
        auto pcmClone = cloned->clone();
        ASSERT_TRUE(pcmClone);
        Audio moved(std::move(*pcmClone));
        *cloned = std::move(moved);
        replay.fill(0);
        replayed = cloned->read(replay);
        ASSERT_TRUE(replayed);
        EXPECT_EQ(*replayed, *read);
        EXPECT_EQ(replay, original);
    });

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
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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

const GameTestRegistration IMAGE_PATCH_WORKER_RESULTS(
    "AssetsTest", "ImageLuaPatchResultsSurviveWorkerErrors", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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

const GameTestRegistration PNG_ROUND_TRIP_PRESERVES_PIXELS_AND_METADATA(
    "ImageTest", "PngRoundTripPreservesPixelsAndMetadata", [](GameTest& fixture) {
        for (auto format : {PixelFormat::RGB24, PixelFormat::RGBA32}) {
            auto image = png_test_image(format);
            ASSERT_TRUE(image);
            if (format == PixelFormat::RGBA32)
                image->set32(0, 0, {19, 31, 127, 0});
            Buffer buffer;
            ASSERT_TRUE(image->write_png(fixture.root().logger(), buffer));
            ASSERT_TRUE(buffer.seek(0));
            auto metadata = Image::read_png_metadata(fixture.root().logger(), buffer);
            ASSERT_TRUE(metadata);
            auto [size, decodedFormat] = *metadata;
            EXPECT_EQ(size, image->size());
            EXPECT_EQ(decodedFormat, format);
            ASSERT_TRUE(buffer.seek(0));
            auto decoded = Image::read_png(fixture.root().logger(), buffer);
            ASSERT_TRUE(decoded);
            EXPECT_EQ(decoded->pixel_format(), format);
            for (unsigned y = 0; y < 2; ++y)
                for (unsigned x = 0; x < 2; ++x) {
                    auto actual = decoded->get(x, y);
                    ASSERT_TRUE(actual);
                    auto expected = image->get(x, y);
                    ASSERT_TRUE(expected);
                    EXPECT_EQ(*actual, *expected);
                }
        }
    });

const GameTestRegistration DAMAGED_PNG_HEADER_AND_IMAGE_DATA_THROW(
    "ImageTest", "DamagedPngHeaderAndImageDataThrow", [](GameTest& fixture) {
        auto bytes = ByteArray::from_string(PNG_FAILURE_FIXTURE);
        ExternalBuffer input(bytes.span());
        bytes[29] ^= 1;  // IHDR CRC: signature intact, metadata parsing fails.
        auto headerMetadata = Image::read_png_metadata(fixture.root().logger(), input);
        ASSERT_FALSE(headerMetadata);
        EXPECT_TRUE(headerMetadata.error().is<ImageException>());
        ASSERT_TRUE(input.seek(0));
        auto headerImage = Image::read_png(fixture.root().logger(), input);
        ASSERT_FALSE(headerImage);
        EXPECT_TRUE(headerImage.error().is<ImageException>());
        bytes[29] ^= 1;
        auto zlibHeader = bytes[PNG_FIXTURE_IDAT_OFFSET];
        bytes[PNG_FIXTURE_IDAT_OFFSET] = 0;  // Invalid zlib header; metadata should not consume it.
        ASSERT_TRUE(input.seek(0));
        auto pixelMetadata = Image::read_png_metadata(fixture.root().logger(), input);
        ASSERT_TRUE(pixelMetadata);
        ASSERT_TRUE(input.seek(0));
        auto pixelImage = Image::read_png(fixture.root().logger(), input);
        ASSERT_FALSE(pixelImage);
        EXPECT_TRUE(pixelImage.error().is<ImageException>());

        bytes[PNG_FIXTURE_IDAT_OFFSET] = zlibHeader;
        bytes[bytes.size() - 13] ^=
            1;  // Last CRC byte before the 12-byte IEND; compressed pixels are intact.
        ASSERT_TRUE(input.seek(0));
        auto crcMetadata = Image::read_png_metadata(fixture.root().logger(), input);
        ASSERT_TRUE(crcMetadata);
        ASSERT_TRUE(input.seek(0));
        auto crcImage = Image::read_png(fixture.root().logger(), input);
        ASSERT_FALSE(crcImage);
        EXPECT_TRUE(crcImage.error().is<ImageException>());
    });

const GameTestRegistration PNG_CALLBACKS_RETHROW_ORIGINAL_IO_EXCEPTION(
    "ImageTest", "PngCallbacksRethrowOriginalIoException", [](GameTest& fixture) {
        FailingPngBuffer<ExternalBuffer> metadata(8, PNG_FAILURE_FIXTURE);
        auto metadataResult = Image::read_png_metadata(fixture.root().logger(), metadata);
        ASSERT_FALSE(metadataResult);
        EXPECT_TRUE(metadataResult.error().is<PngIoFailure>());
        EXPECT_EQ(metadata.unwound, 1u);
        FailingPngBuffer<ExternalBuffer> header(8, PNG_FAILURE_FIXTURE);
        auto headerResult = Image::read_png(fixture.root().logger(), header);
        ASSERT_FALSE(headerResult);
        EXPECT_TRUE(headerResult.error().is<PngIoFailure>());
        EXPECT_EQ(header.unwound, 1u);
        FailingPngBuffer<ExternalBuffer> pixels(PNG_FIXTURE_IDAT_OFFSET, PNG_FAILURE_FIXTURE);
        auto pixelMetadata = Image::read_png_metadata(fixture.root().logger(), pixels);
        ASSERT_TRUE(pixelMetadata);
        EXPECT_EQ(pixels.unwound, 0u);
        ASSERT_TRUE(pixels.seek(0));
        auto pixelResult = Image::read_png(fixture.root().logger(), pixels);
        ASSERT_FALSE(pixelResult);
        EXPECT_TRUE(pixelResult.error().is<PngIoFailure>());
        EXPECT_EQ(pixels.unwound, 1u);
        for (StreamOffset failAt : {StreamOffset{0}, PNG_FIXTURE_IDAT_OFFSET}) {
            FailingPngBuffer<Buffer> output(failAt);
            auto image = png_test_image(PixelFormat::RGBA32);
            ASSERT_TRUE(image);
            auto written = image->write_png(fixture.root().logger(), output);
            ASSERT_FALSE(written);
            EXPECT_TRUE(written.error().is<PngIoFailure>());
            EXPECT_EQ(output.unwound, 1u);
        }
    });

const GameTestRegistration PNG_ERROR_CALLBACK_CONTAINS_DIAGNOSTIC_EXCEPTIONS(
    "ImageTest", "PngErrorCallbackContainsDiagnosticExceptions", [](GameTest& fixture) {
        auto damaged = ByteArray::from_string(PNG_FAILURE_FIXTURE);
        damaged[29] ^= 1;
        FailingPngNameBuffer input(damaged.span());
        auto metadata = Image::read_png_metadata(fixture.root().logger(), input);
        ASSERT_FALSE(metadata);
        EXPECT_TRUE(metadata.error().is<PngIoFailure>());
        ASSERT_TRUE(input.seek(0));
        auto image = Image::read_png(fixture.root().logger(), input);
        ASSERT_FALSE(image);
        EXPECT_TRUE(image.error().is<PngIoFailure>());
    });

const GameTestRegistration
    INVALID_PNG_WRITE_THROWS("ImageTest", "InvalidPngWriteThrows", [](GameTest& fixture) {
        Buffer output;
        auto written = Image().write_png(fixture.root().logger(), output);
        ASSERT_FALSE(written);
        EXPECT_TRUE(written.error().is<ImageException>());
    });

namespace {
struct PatchGate : LogSink {
    std::binary_semaphore entered{0};
    std::binary_semaphore resume{0};
    std::expected<void, StarException> log(std::string_view message, LogLevel) override {
        if (message == "epoch checkpoint") {
            entered.release();
            if (!resume.try_acquire_for(std::chrono::seconds(30)))
                return std::unexpected(
                    StarException("Reload test did not release the old Lua patch"));
        }
        return {};
    }
};
}  // namespace

const GameTestRegistration METADATA_RELOAD(
    "ImageMetadataTest", "ReloadRefreshesLayoutOccupancyAndRegion", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto file = File::relative_to(*directory, "sprite.png");
        auto writeSprite = [&](unsigned width) {
            Image image(width, 8, PixelFormat::RGBA32);
            ASSERT_TRUE(image.set(width - 1, 3, Vec4B(255, 255, 255, 255)));
            Buffer bytes;
            ASSERT_TRUE(image.write_png(fixture.root().logger(), bytes));
            ASSERT_TRUE(File::write_file(bytes.span(), file));
        };
        ASSERT_NO_FATAL_FAILURE(writeSprite(8));
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources = {*directory};
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.assetsSettings.missingImage = {};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto database = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(database);
        auto const& metadata = **database;
        AssetPath const base("/sprite.png"), tinted("/sprite.png?setcolor=123456");
        AssetPath const enlarged("/sprite.png?scalenearest=2");
        auto check = [&](unsigned width) {
            SCOPED_TRACE(width);
            EXPECT_EQ(metadata.image_size(enlarged), Vec2U(width * 2, 16));
            for (auto const& path : {tinted, base}) {
                EXPECT_EQ(metadata.image_size(path), Vec2U(width, 8));
                EXPECT_EQ(metadata.image_spaces(path, {}, 1.f / 64, false),
                          (List<Vec2I>{{static_cast<int>((width - 1) / 8), 0}}));
                EXPECT_EQ(metadata.non_empty_region(path),
                          RectU::with_size({width - 1, 3}, {1, 1}));
            }
        };

        check(8);
        ASSERT_NO_FATAL_FAILURE(writeSprite(17));
        ASSERT_TRUE((*root)->hot_reload());
        check(17);
        ASSERT_NO_FATAL_FAILURE(writeSprite(9));
        ASSERT_TRUE((*root)->hot_reload());
        check(9);

        auto damaged = ByteArray::from_string(PNG_FAILURE_FIXTURE);
        damaged[29] ^= 1;
        ASSERT_TRUE(File::write_file(damaged, file));
        ASSERT_TRUE((*root)->hot_reload());
        auto failed = metadata.image_size(enlarged);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<ImageException>());
        EXPECT_FALSE(metadata.image_spaces(tinted, {}, 1.f / 64, false));
        EXPECT_FALSE(metadata.non_empty_region(base));
        ASSERT_NO_FATAL_FAILURE(writeSprite(8));
        ASSERT_TRUE((*root)->hot_reload());
        check(8);

        // A retained database must follow replacement even if the old Assets is still alive.
        ASSERT_NO_FATAL_FAILURE(writeSprite(16));
        ASSERT_TRUE((*root)->reload());
        check(16);
    });

const GameTestRegistration METADATA_RELOAD_DURING_FRAME_PATCH(
    "ImageMetadataTest", "ReloadFencesInFlightLayout", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto file = File::relative_to(*directory, "sprite.png");
        auto png = png_test_bytes(fixture.root().logger());
        ASSERT_TRUE(png);
        ASSERT_TRUE(File::write_file(*png, file));
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"frameList":{"tile":[0,0,2,2]}})"),
                                     File::relative_to(*directory, "sprite.frames")));
        ASSERT_TRUE(File::write_file(
            String(R"(function patch(data) sb.logInfo("epoch checkpoint") return data end)"),
            File::relative_to(*directory, "sprite.frames.patch.lua")));
        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources = {*directory};
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.assetsSettings.missingImage = {};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        ImageMetadataDatabase metadata((*root)->content(), (*root)->presentation_random());
        auto gate = std::make_shared<PatchGate>();
        // The old patch owns the log dispatch lock until released. No sinks
        // remain during rediscovery, so progress messages need no dispatch.
        (*root)->logger().remove_stdout_sink();
        (*root)->logger().add_sink(gate);
        AssetPath const frame("/sprite.png:tile");
        auto previous = std::async(std::launch::async, [&] {
            auto binding = (*root)->content().pin();
            return metadata.image_size(frame);
        });
        auto release = make_scope_exit([&] { gate->resume.release(); });
        ASSERT_TRUE(gate->entered.try_acquire_for(std::chrono::seconds(30)));
        (*root)->logger().remove_sink(gate);

        // The bound lookup must finish against the old 2x2 base layout.
        // Its frame no longer fits in the newly published layout.
        Buffer smaller;
        ASSERT_TRUE(Image(1, 2, PixelFormat::RGBA32).write_png(fixture.root().logger(), smaller));
        ASSERT_TRUE(File::write_file(smaller.span(), file));
        ASSERT_TRUE((*root)->reload_changed({"/sprite.png"}));
        ASSERT_EQ(metadata.image_size("/sprite.png"), Vec2U(1, 2));
        gate->resume.release();
        release.release();
        EXPECT_EQ(previous.get(), Vec2U(2, 2));
        EXPECT_TRUE((*assets)->image(frame));
        EXPECT_FALSE(metadata.image_size(frame));
        auto current = (*root)->assets();
        ASSERT_TRUE(current);
        EXPECT_FALSE((*current)->image(frame));
    });

const GameTestRegistration NEGATIVE_FRAME_FILE_CACHE(
    "AssetsTest", "OnlyCatalogFrameMissesAreInterned", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(""), File::relative_to(*directory, "catalog.png")));
        Assets::Settings settings{};
        auto assets = Assets::create(fixture.root().logger(), fixture.root().random(),
                                     fixture.root().log_map(), settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        for (String const& path :
             {String("/catalog.png"), String("/missing.png"), String("/CATALOG.png")}) {
            auto frames = (*assets)->image_frames(path);
            ASSERT_TRUE(frames) << frames.error().what();
            EXPECT_FALSE(*frames);
        }
        EXPECT_TRUE(AssetWorkerTestAccess::cached_frame_miss(**assets, "/catalog.png"));
        EXPECT_FALSE(AssetWorkerTestAccess::cached_frame_miss(**assets, "/missing.png"));
        EXPECT_FALSE(AssetWorkerTestAccess::cached_frame_miss(**assets, "/CATALOG.png"));
        (*assets)->hot_reload();  // The catalog still names exactly the same files.
        EXPECT_TRUE(AssetWorkerTestAccess::cached_frame_miss(**assets, "/catalog.png"));
    });

const GameTestRegistration FRAME_ALIAS_RESOLUTION(
    "AssetsTest", "FrameAliasesCompressSharedChainsAndOverridePhysicalFrames",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"frameList":{"target":[1,2,3,4],"shared":[5,6,7,8]},
                       "aliases":{"a":"shared","b":"shared","shared":"tail","tail":"target"}})"),
                                     File::relative_to(*directory, "short.frames")));

        constexpr int CHAIN_LENGTH = 2048;
        String longFrames(R"({"frameList":{"target":[1,2,3,4]},"aliases":{)");
        for (int i = 0; i < CHAIN_LENGTH; ++i) {
            longFrames += Star::format(R"("link{}":"link{}","branch{}":"link{}",)", i, i + 1, i, i);
        }
        longFrames += Star::format(R"("link{}":"target"}}}})", CHAIN_LENGTH);
        ASSERT_TRUE(File::write_file(longFrames, File::relative_to(*directory, "long.frames")));
        auto assets = Assets::create(fixture.root().logger(), fixture.root().random(),
                                     fixture.root().log_map(), Assets::Settings{}, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();

        auto shortSpec = (*assets)->image_frames("/short.png");
        ASSERT_TRUE(shortSpec && *shortSpec);
        RectU const target(1, 2, 3, 4);
        EXPECT_EQ((*shortSpec)->frames.maybe("shared"), (RectU(5, 6, 7, 8)));
        for (String const& name : {String("a"), String("b"), String("shared"), String("tail")}) {
            auto rect = (*shortSpec)->get_rect(name);
            ASSERT_TRUE(rect);
            EXPECT_EQ(*rect, target) << name.utf8();
        }
        auto longSpec = (*assets)->image_frames("/long.png");
        ASSERT_TRUE(longSpec && *longSpec);
        for (int i = 0; i < CHAIN_LENGTH; ++i) {
            auto rect = (*longSpec)->get_rect(Star::format("branch{}", i));
            ASSERT_TRUE(rect);
            EXPECT_EQ(*rect, target) << i;
        }
    });

const GameTestRegistration FRAME_ALIAS_FAILURES(
    "AssetsTest", "FrameAliasDiagnosticsPreserveErrorTypeAndDefinitionOrder",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        String const cycle(R"({"aliases":{"entry":"a","a":"b","b":"a"}})");
        String const mixed(R"({"aliases":{"entry":"bad","bad":7,"missing":"gone","loop":"loop"}})");
        for (auto const& [file, config] :
             std::array{std::pair{"cycle.frames", cycle}, std::pair{"mixed.frames", mixed},
                        std::pair{"bad.frames", String(R"({"aliases":{"link":"bad","bad":7}})")},
                        std::pair{"missing.frames", String(R"({"aliases":{"link":"gone"}})")},
                        std::pair{"container.frames", String(R"({"aliases":[]})")}}) {
            ASSERT_TRUE(
                File::write_file(config,
                                 File::relative_to(*directory, String(std::string_view(file)))));
        }
        auto assets = Assets::create(fixture.root().logger(), fixture.root().random(),
                                     fixture.root().log_map(), Assets::Settings{}, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();

        auto firstAlias = [](String const& text) {
            return Json::parse(text).value().get<JsonObject>("aliases").value().begin()->first;
        };
        auto checkError = [&](String const& image, StarException const& expected) {
            auto frames = (*assets)->image_frames(image);
            ASSERT_FALSE(frames) << image.utf8();
            EXPECT_EQ(frames.error().is<AssetException>(), expected.is<AssetException>());
            EXPECT_EQ(frames.error().is<JsonException>(), expected.is<JsonException>());
            EXPECT_EQ(std::string_view(frames.error().what()), std::string_view(expected.what()));
        };
        checkError("/cycle.png",
                   AssetException(Star::format("Infinite alias loop detected for alias '{}'",
                                               firstAlias(cycle))));
        Json badAlias = JsonObject{{"aliases", JsonObject{{"bad", 7}}}};
        auto badType = badAlias.query<String>("aliases.bad");
        auto badContainer = Json(JsonObject{{"aliases", JsonArray{}}}).get<JsonObject>("aliases");
        ASSERT_FALSE(badType);
        ASSERT_FALSE(badContainer);
        checkError("/bad.png", badType.error());
        checkError("/container.png", badContainer.error());
        AssetException missing("No such frame 'gone' found for alias 'link'");
        checkError("/missing.png", missing);
        auto first = firstAlias(mixed);
        if (first == "missing")
            checkError("/mixed.png",
                       AssetException("No such frame 'gone' found for alias 'missing'"));
        else if (first == "loop")
            checkError("/mixed.png",
                       AssetException("Infinite alias loop detected for alias 'loop'"));
        else
            checkError("/mixed.png", badType.error());
    });

const GameTestRegistration RELOAD_DURING_FRAME_PATCH(
    "AssetsTest", "ReloadFencesFramePublicationAndRetriesTopLevelLookup", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "default.frames");
        auto patch = File::relative_to(*directory, "default.frames.patch.lua");
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"frameList":{"old":[0,0,1,1]}})"), path));
        ASSERT_TRUE(File::write_file(
            String(R"(function patch(data) sb.logInfo("epoch checkpoint") return data end)"),
            patch));
        Logger logger;
        logger.remove_stdout_sink();
        auto gate = std::make_shared<PatchGate>();
        logger.add_sink(gate);
        Assets::Settings settings{};
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        auto previous =
            std::async(std::launch::async, [&] { return (*assets)->image_frames("/a.png"); });
        bool released = false;
        auto release = make_scope_exit([&] {
            if (!released)
                gate->resume.release();
        });
        ASSERT_TRUE(gate->entered.try_acquire_for(std::chrono::seconds(30)));
        logger.remove_sink(gate);
        ASSERT_TRUE(File::remove(patch));
        ASSERT_TRUE(File::write_file(String(R"({"frameList":{"new":[0,0,1,1]}})"), path));
        (*assets)->hot_reload();
        auto current = (*assets)->image_frames("/a.png");
        ASSERT_TRUE(current && *current);
        ASSERT_TRUE((*current)->frames.contains("new"));
        gate->resume.release();
        released = true;
        auto retried = previous.get();
        ASSERT_TRUE(retried && *retried);
        EXPECT_EQ(*retried, *current);
        auto cached = (*assets)->image_frames("/a.png");
        ASSERT_TRUE(cached && *cached);
        EXPECT_EQ(*cached, *current);
    });

const GameTestRegistration RELOAD_DURING_LUA_PATCH(
    "AssetsTest", "ReloadFencesOldSuccessFailureAndNestedLuaReads", [](GameTest& fixture) {
        for (bool worker : {false, true}) {
            for (bool fail : {false, true}) {
                SCOPED_TRACE(::testing::Message()
                             << "worker=" << worker << ", old failure=" << fail);
                auto directory = File::temporary_directory(fixture.root().random());
                ASSERT_TRUE(directory);
                auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
                auto target = File::relative_to(*directory, "target.json");
                auto dependency = File::relative_to(*directory, "dependency.json");
                auto patch = File::relative_to(*directory, "target.json.patch.lua");
                ASSERT_TRUE(File::write_file(String("[]"),
                                             File::relative_to(*directory, "preload.config")));
                auto oldJson = fail ? String(R"({"epoch":1,"fail":true})")
                                    : String(R"({"epoch":1,"fail":false})");
                ASSERT_TRUE(File::write_file(oldJson, target));
                ASSERT_TRUE(File::write_file(String(R"({"value":1})"), dependency));
                ASSERT_TRUE(
                    File::write_file(String("{}"), File::relative_to(*directory, "fence.json")));
                ASSERT_TRUE(File::write_file(String(R"(
          function patch(data)
            sb.logInfo("epoch checkpoint")
            pcall(assets.json, "/dependency.json")
            if data.fail then error("failure in old snapshot") end
            return data
          end
        )"),
                                             patch));
                Logger logger;
                logger.remove_stdout_sink();
                auto gate = std::make_shared<PatchGate>();
                logger.add_sink(gate);
                Assets::Settings settings{};
                settings.workerPoolSize = worker ? 1 : 0;
                auto assets = Assets::create(logger, fixture.root().random(),
                                             fixture.root().log_map(), settings, {*directory});
                ASSERT_TRUE(assets) << assets.error().what();
                std::future<std::expected<Json, StarException>> previous;
                if (worker) {
                    ASSERT_TRUE((*assets)->queue_jsons(StringList{"/target.json"}));
                } else {
                    previous = std::async(std::launch::async,
                                          [&] { return (*assets)->json("/target.json"); });
                }
                bool released = false;
                auto release = make_scope_exit([&] {
                    if (!released)
                        gate->resume.release();
                });
                ASSERT_TRUE(gate->entered.try_acquire_for(std::chrono::seconds(30)));
                // No Lua or logging in the new read: the old callback still owns those locks.
                logger.remove_sink(gate);
                ASSERT_TRUE(File::remove(patch));
                ASSERT_TRUE(File::write_file(String(R"({"epoch":2})"), target));
                (*assets)->hot_reload();
                auto current = (*assets)->json("/target.json");
                ASSERT_TRUE(current) << current.error().what();
                ASSERT_EQ(current->get<std::int64_t>("epoch"), 2);
                if (worker)
                    ASSERT_TRUE((*assets)->queue_jsons(StringList{"/fence.json"}));
                gate->resume.release();
                released = true;
                if (worker) {
                    // A single worker drains this fence only after returning from the old patch.
                    ASSERT_TRUE(AssetWorkerTestAccess::drain(**assets));
                } else {
                    auto retried = previous.get();
                    ASSERT_TRUE(retried) << retried.error().what();
                    EXPECT_EQ(*retried, *current);
                }
                auto cached = (*assets)->json("/target.json");
                ASSERT_TRUE(cached) << cached.error().what();
                EXPECT_EQ(*cached, *current);
                // An old task that acquired the new epoch would already have cached value 1.
                ASSERT_TRUE(File::write_file(String(R"({"value":2})"), dependency));
                auto nested = (*assets)->json("/dependency.json");
                ASSERT_TRUE(nested) << nested.error().what();
                EXPECT_EQ(nested->get<std::int64_t>("value"), 2);
            }
        }
    });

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

const GameTestRegistration
    EMOTE_MATCHER_DIFFERENTIAL("AssetsTest", "EmoteMatcherDifferential", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        std::string longBinding(160, 'x');
        longBinding.front() = 'y';  // Its 1.60 length bonus beats "x" one codepoint later.
        // The later "x" is at codepoint 1 but byte 3 in both messages.
        // The first fixture exposes byte offsets; the second exposes byte lengths.
        std::string multibyteOffsetBinding = "界" + std::string(159, 'x');
        std::string multibyteLengthBinding = "界x";
        for (int i = 0; i != 60; ++i)
            multibyteLengthBinding += "界";
        std::optional<HumanoidEmote> firstTie;
        for (bool withEmpty : {false, true}) {
            // The extra empty groups change the hash layout so "碰杯" ties in opposite orders.
            String config(
                std::string(
                    R"json({"emoteBindings":{"notAnEmote":[],"Happy":[":)",":o","共享",")json") +
                longBinding + "\",\"" + multibyteOffsetBinding + "\",\"" + multibyteLengthBinding +
                R"("],"Oh":[":O",":D","共享","中","x","碰杯"],"Idle":["碰杯"])" +
                (withEmpty ? R"(,"Sad":[""],"alsoNotAnEmote":[])" : "") + "}}");
            ASSERT_TRUE(File::write_file(config, File::relative_to(*directory, "emotes.config")));
            auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                         settings, {*directory});
            ASSERT_TRUE(assets);
            auto processor = EmoteProcessor::create(**assets);
            ASSERT_TRUE(processor);
            auto json = (*assets)->json("/emotes.config");
            ASSERT_TRUE(json);
            // The legacy constructor iterated a copy, so ties use the copied object's order.
            auto groups = json->get<JsonObject>("emoteBindings");
            ASSERT_TRUE(groups);
            for (String const& message : List<String>{"",
                                                      "ABC",
                                                      "Aa",
                                                      "aAB",
                                                      "ABabc",
                                                      "好ABC啊",
                                                      "界aABàé",
                                                      "界AbÉÖ",
                                                      "中:) :D :)",
                                                      ":) :D :)",
                                                      ":O",
                                                      ":o",
                                                      "共享",
                                                      "碰杯",
                                                      String(longBinding),
                                                      String(multibyteOffsetBinding),
                                                      String(multibyteLengthBinding),
                                                      String(std::string("a\0:D", 4)),
                                                      String(std::string(":)\xff")),
                                                      String(std::string("\xe4\xb8"))}) {
                SCOPED_TRACE(message.utf8());
                auto result = (*processor)->detect_emotes(message);
                auto begin = message.begin();
                if (!begin) {
                    ASSERT_FALSE(result);
                    EXPECT_EQ(result.error().what(), begin.error().what());
                    continue;
                }
                int balance = 0;
                for (auto it = *begin; it != message.end(); ++it) {
                    auto point = *it;
                    if (String::to_upper(point) != String::to_lower(point))
                        balance += String::to_upper(point) == point ? 1 : -1;
                }
                auto expected = message.empty() ? HumanoidEmote::Idle
                                : balance > 0   ? HumanoidEmote::Shouting
                                                : HumanoidEmote::Blabbering;
                float best = -1;
                for (auto const& [name, group] : *groups) {
                    auto bindings = group.as<JsonArray>();
                    ASSERT_TRUE(bindings);
                    for (auto const& binding : *bindings) {
                        auto text = binding.as<String>();
                        ASSERT_TRUE(text);
                        auto position = message.find(*text);
                        ASSERT_TRUE(position);
                        if (*position == std::string::npos)
                            continue;
                        auto length = text->length();
                        ASSERT_TRUE(length);
                        float score = *position + static_cast<float>(*length) * 0.01f;
                        if (score > best) {
                            auto emote = enum_value<HUMANOID_EMOTE_NAMES>(name);
                            ASSERT_TRUE(emote);
                            expected = *emote;
                            best = score;
                        }
                    }
                }
                ASSERT_TRUE(result);
                EXPECT_EQ(*result, expected);
                if (message == "碰杯") {
                    if (firstTie)
                        EXPECT_NE(*firstTie, expected);
                    else
                        firstTie = expected;
                }
            }
        }

        // JSON source parsing rejects malformed UTF-8. The Lua asset patch injects
        // the raw binding into the in-memory JSON value after validation of the file.
        ASSERT_TRUE(File::write_file(String(R"({"emoteBindings":{"Happy":["za"],"Oh":["x"]}})"),
                                     File::relative_to(*directory, "emotes.config")));
        ASSERT_TRUE(File::write_file(String(R"lua(
      function patch(asset)
        asset.emoteBindings.Happy[1] = "za" .. string.char(255)
        return asset
      end
    )lua"),
                                     File::relative_to(*directory, "emotes.config.patch.lua")));
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        auto binding =
            (*assets)->json("/emotes.config:emoteBindings.Happy[0]").and_then(&Json::as<String>);
        ASSERT_TRUE(binding);
        EXPECT_EQ(*binding, String(std::string("za\xff")));
        auto processor = EmoteProcessor::create(**assets);
        ASSERT_TRUE(processor);
        for (auto const& [message, expected] :
             std::array{std::pair{String(""), HumanoidEmote::Idle},
                        std::pair{String("x"), HumanoidEmote::Oh},
                        std::pair{String("界x"), HumanoidEmote::Oh},
                        std::pair{String("zb"), HumanoidEmote::Blabbering},
                        std::pair{String("za"), HumanoidEmote::Blabbering}}) {
            SCOPED_TRACE(message.utf8());
            auto result = (*processor)->detect_emotes(message);
            ASSERT_TRUE(result);
            EXPECT_EQ(*result, expected);
        }
        auto bindingFailure = String("zab").find(*binding);
        ASSERT_FALSE(bindingFailure);
        for (String const& message : List<String>{"zab", "界zab"}) {
            SCOPED_TRACE(message.utf8());
            auto result = (*processor)->detect_emotes(message);
            ASSERT_FALSE(result);
            EXPECT_EQ(result.error().what(), bindingFailure.error().what());
        }
        String invalidMessage(std::string("za\xe4\xb8"));
        auto messageFailure = invalidMessage.begin();
        ASSERT_FALSE(messageFailure);
        EXPECT_NE(messageFailure.error().what(), bindingFailure.error().what());
        auto result = (*processor)->detect_emotes(invalidMessage);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().what(), messageFailure.error().what());
    });

#pragma float_control(precise, on, push)
const GameTestRegistration
    DANCE_STEP_FORMATS("AssetsTest", "DanceStepFormatsAndFrameBoundaries", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"poses","states":["idle"],"cycle":1,"cyclic":true,"duration":0.25,
      "steps":[
        ["idle.1",null,"idle.4",[1,2],null,[3,4]],
        {"frontArmFrame":"front","frontArmOffset":[5,6],"frontArmRotation":0.25},
        {"backArmRotation":-0.5},
        {"frontArmRotation":0.5,"backArmRotation":-0.25}
      ]
    })"),
                                     File::relative_to(*directory, "poses.dance")));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        auto database = DanceDatabase::create(**assets, logger);
        ASSERT_TRUE(database);
        auto poses = (*database)->get_dance("poses");
        ASSERT_TRUE(poses);
        auto const& dance = **poses;
        ASSERT_EQ(dance.steps.size(), 4u);
        auto first = dance.step_at(-std::numeric_limits<float>::max());
        ASSERT_TRUE(first);
        EXPECT_EQ(first->get().bodyFrame, String("idle.1"));
        EXPECT_FALSE(first->get().frontArmFrame);
        EXPECT_EQ(first->get().backArmFrame, String("idle.4"));
        EXPECT_EQ(first->get().headOffset, Vec2F(1, 2));
        EXPECT_EQ(first->get().frontArmOffset, Vec2F{});
        EXPECT_EQ(first->get().backArmOffset, Vec2F(3, 4));
        EXPECT_EQ(first->get().frontArmRotation, 0.f);
        EXPECT_EQ(first->get().backArmRotation, 0.f);
        auto front = dance.step_at(0.25f);
        ASSERT_TRUE(front);
        EXPECT_EQ(front->get().frontArmFrame, String("front"));
        EXPECT_EQ(front->get().frontArmOffset, Vec2F(5, 6));
        EXPECT_EQ(front->get().frontArmRotation, 0.25f);
        EXPECT_EQ(front->get().backArmRotation, 0.25f);
        auto back = dance.step_at(0.5f);
        ASSERT_TRUE(back);
        EXPECT_EQ(back->get().frontArmRotation, 0.f);
        EXPECT_EQ(back->get().backArmRotation, -0.5f);
        auto both = dance.step_at(1.75f);
        ASSERT_TRUE(both);
        EXPECT_EQ(both->get().frontArmRotation, 0.5f);
        EXPECT_EQ(both->get().backArmRotation, -0.25f);
        auto wrapped = dance.step_at(1.f);
        ASSERT_TRUE(wrapped);
        EXPECT_EQ(wrapped->get().bodyFrame, first->get().bodyFrame);
        constexpr float NAN = std::numeric_limits<float>::quiet_NaN();
        constexpr float INFINITY = std::numeric_limits<float>::infinity();
        EXPECT_FALSE(dance.step_at(NAN));
        EXPECT_FALSE(dance.step_at(INFINITY));

        Dance once;
        once.steps.resize(2);
        once.steps[1].bodyFrame = "last";
        once.cycle = std::numeric_limits<float>::max();
        for (float timer : {once.cycle * 0.75f, once.cycle}) {
            auto last = once.step_at(timer);
            ASSERT_TRUE(last);
            EXPECT_EQ(last->get().bodyFrame, String("last"));
        }
        once.cycle = 1;
        auto ended = once.step_at(std::numeric_limits<float>::max());
        ASSERT_TRUE(ended);
        EXPECT_EQ(ended->get().bodyFrame, String("last"));
        once.cycle = 0;
        EXPECT_FALSE(once.step_at(0));
    });
#pragma float_control(pop)

const GameTestRegistration MEMORY_READER_LIFETIME(
    "AssetsTest", "MemoryReadersPinBytesAndPixelsAcrossReplacementAndDestruction", [](GameTest&) {
        auto const original = ByteArray::from_string(std::string_view("A\0\x80\xff"
                                                                      "xy",
                                                                      6));
        for (bool useImage : {false, true}) {
            SCOPED_TRACE(useImage ? "image" : "bytes");
            std::unique_ptr<IODevice> reader;
            std::unique_ptr<IODevice> clone;
            std::unique_ptr<IODevice> latest;
            auto const replacement = useImage ? ByteArray::from_string("new") : ByteArray(3, 0);
            {
                MemoryAssetSource source("pinned");
                if (useImage) {
                    Image pixels(2, 1, PixelFormat::RGB24);
                    std::ranges::copy(std::as_bytes(original.span()),
                                      std::as_writable_bytes(pixels.span()).begin());
                    source.set("/entry", pixels);
                    std::ranges::fill(pixels.span(), 0);
                } else {
                    source.set("/entry", original);
                }
                auto bytes = source.read("/entry");
                ASSERT_TRUE(bytes);
                EXPECT_EQ(*bytes, original);
                auto opened = source.open("/entry");
                ASSERT_TRUE(opened);
                reader = std::move(*opened);
                ASSERT_TRUE(reader->seek(2));
                auto copied = reader->clone();
                ASSERT_TRUE(copied);
                clone = std::move(*copied);

                for (unsigned i = 0; i != 64; ++i)
                    source.set(Star::format("/other-{}", i), ByteArray{});
                if (useImage)
                    source.set("/entry", replacement);
                else
                    source.set("/entry", Image(1, 1, PixelFormat::RGB24));
                auto reopened = source.open("/entry");
                ASSERT_TRUE(reopened);
                latest = std::move(*reopened);
                // Leave the new image in its source until destruction; explicitly erase the new bytes.
                if (useImage) {
                    ASSERT_TRUE(source.erase("/entry"));
                    EXPECT_FALSE(source.open("/entry"));
                }
            }
            auto newBytes = latest->read_bytes(replacement.size());
            ASSERT_TRUE(newBytes);
            EXPECT_EQ(*newBytes, replacement);
            auto tail = reader->read_bytes(4);
            ASSERT_TRUE(tail);
            EXPECT_EQ(*tail, original.substr(2, 4));
            reader.reset();
            auto clonedTail = clone->read_bytes(4);
            ASSERT_TRUE(clonedTail);
            EXPECT_EQ(*clonedTail, original.substr(2, 4));
            ASSERT_TRUE(clone->seek(0));
            auto all = clone->read_bytes(6);
            ASSERT_TRUE(all);
            EXPECT_EQ(*all, original);
        }
    });

const GameTestRegistration
    MEMORY_READER_SEEKS("AssetsTest",
                        "MemoryReaderSeeksClampFromCorrectOriginAndLeaveFailedAbsoluteUnchanged",
                        [](GameTest&) {
                            MemoryAssetSource source("seek");
                            source.set("/entry", ByteArray::from_string("012345"));
                            auto stream = source.open("/entry");
                            ASSERT_TRUE(stream);
                            auto& reader = **stream;
                            ASSERT_TRUE(reader.seek(2));
                            ASSERT_TRUE(reader.seek(1, IOSeek::End));
                            EXPECT_EQ(reader.pos(), 5);
                            EXPECT_FALSE(reader.seek(-1));
                            EXPECT_FALSE(reader.seek(7));
                            EXPECT_EQ(reader.pos(), 5);
                            std::array<char, 3> buffer{'!', '!', '!'};
                            EXPECT_EQ(reader.read(buffer), 1u);
                            EXPECT_EQ((std::array<char, 3>{'5', '!', '!'}), buffer);
                            EXPECT_EQ(reader.at_end(), true);
                            EXPECT_EQ(reader.read(buffer), 0u);

                            constexpr auto LOW = std::numeric_limits<StreamOffset>::min();
                            constexpr auto HIGH = std::numeric_limits<StreamOffset>::max();
                            ASSERT_TRUE(reader.seek(LOW, IOSeek::Relative));
                            EXPECT_EQ(reader.pos(), 0);
                            EXPECT_EQ(reader.read({}), 0u);
                            EXPECT_EQ(reader.pos(), 0);
                            ASSERT_TRUE(reader.seek(HIGH, IOSeek::Relative));
                            EXPECT_EQ(reader.pos(), 6);
                            ASSERT_TRUE(reader.seek(HIGH, IOSeek::End));
                            EXPECT_EQ(reader.pos(), 0);
                            ASSERT_TRUE(reader.seek(LOW, IOSeek::End));
                            EXPECT_EQ(reader.pos(), 6);

                            source.set("/empty", ByteArray{});
                            auto empty = source.open("/empty");
                            ASSERT_TRUE(empty);
                            ASSERT_TRUE((*empty)->seek(0, IOSeek::End));
                            EXPECT_EQ((*empty)->at_end(), true);
                            EXPECT_EQ((*empty)->read(buffer), 0u);
                            EXPECT_FALSE((*empty)->seek(1));
                        });

const GameTestRegistration SLICE_READER_CONTRACTS(
    "AssetsTest", "AssetSliceReadersKeepPositionAndBackendSpecificCloneMode",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        String entry("/slice");
        ASSERT_TRUE(File::write_file(String("abcdef"), File::relative_to(*directory, "slice")));
        auto loose = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(loose);
        auto packedPath = File::relative_to(*directory, "assets.pak");
        ASSERT_TRUE(PackedAssetSource::build(**loose, packedPath));
        auto packed = PackedAssetSource::create(packedPath);
        ASSERT_TRUE(packed);
        MemoryAssetSource memory("slice test");
        memory.set(entry, ByteArray::from_string("abcdef"));

        for (auto* source : std::array<AssetSource*, 2>{&memory, packed->get()}) {
            bool isPacked = source != &memory;
            SCOPED_TRACE(isPacked ? "packed" : "memory");
            auto stream = source->open(entry);
            ASSERT_TRUE(stream);
            auto& reader = **stream;
            EXPECT_EQ(reader.device_name(),
                      isPacked ? Star::format("{}:{}", packedPath, entry) : entry);
            EXPECT_EQ(reader.size(), 6);
            ASSERT_TRUE(reader.seek(4, IOSeek::End));
            EXPECT_EQ(reader.pos(), 2);
            EXPECT_EQ(reader.at_end(), false);

            std::array<char, 3> output{'!', '!', '!'};
            EXPECT_EQ(reader.read_absolute(5, output), 1u);
            EXPECT_EQ((std::array<char, 3>{'f', '!', '!'}), output);
            EXPECT_EQ(reader.pos(), 2);
            auto outside = reader.read_absolute(7, output);
            ASSERT_FALSE(outside);
            EXPECT_TRUE(outside.error().is<IOException>());
            EXPECT_NE(outside.error().what().find("Asset seek position is out of range"),
                      std::string::npos);
            EXPECT_EQ(reader.pos(), 2);

            auto write = reader.write_absolute(0, std::span<char const>("x", 1));
            ASSERT_FALSE(write);
            EXPECT_TRUE(write.error().is<IOException>());
            EXPECT_NE(write.error().what().find("Assets IODevices are read-only"),
                      std::string::npos);
            EXPECT_EQ(reader.pos(), 2);

            ASSERT_TRUE(reader.close());
            auto clone = reader.clone();
            ASSERT_TRUE(clone);
            EXPECT_EQ(reader.mode(), IOMode::Closed);
            EXPECT_EQ((*clone)->mode(), isPacked ? IOMode::Read : IOMode::Closed);
            EXPECT_EQ(reader.read_bytes(1), ByteArray::from_string("c"));
            EXPECT_EQ((*clone)->pos(), 2);
            EXPECT_EQ((*clone)->read_bytes(2), ByteArray::from_string("cd"));

            if (isPacked) {
                ASSERT_TRUE(reader.seek(1));
                auto writable = File::open(packedPath, IOMode::ReadWrite);
                ASSERT_TRUE(writable);
                ASSERT_TRUE(
                    (*writable)->resize(18));  // Keep two bytes of the payload at offset 16.
                EXPECT_EQ(reader.read({}), 0u);
                auto partial = reader.read(output);
                ASSERT_FALSE(partial);
                EXPECT_TRUE(partial.error().is<IOException>());
                EXPECT_NE(partial.error().what().find(
                              "Failed to read full buffer in read_full_absolute"),
                          std::string::npos);
                EXPECT_EQ(reader.pos(), 1);
                EXPECT_EQ(reader.read_bytes(1), ByteArray::from_string("b"));
            }
        }
    });

const GameTestRegistration MEMORY_READER_POSITIONAL(
    "AssetsTest", "MemoryReaderPositionalReadSharesCopyAndPreservesPosition", [](GameTest&) {
        ByteArray const original = ByteArray::from_string("0123456789ab");
        for (bool useImage : {false, true}) {
            SCOPED_TRACE(useImage ? "image" : "bytes");
            std::unique_ptr<IODevice> reader;
            std::unique_ptr<IODevice> clone;
            {
                MemoryAssetSource source("positional");
                if (useImage) {
                    Image pixels(4, 1, PixelFormat::RGB24);
                    std::ranges::copy(std::as_bytes(original.span()),
                                      std::as_writable_bytes(pixels.span()).begin());
                    source.set("/data", pixels);
                } else {
                    source.set("/data", original);
                }
                auto stream = source.open("/data");
                ASSERT_TRUE(stream);
                reader = std::move(*stream);

                // Negative offset rejected
                std::array<char, 3> buffer{'!', '!', '!'};
                auto negative = reader->read_absolute(-1, buffer);
                ASSERT_FALSE(negative);
                EXPECT_TRUE(negative.error().is<IOException>());
                EXPECT_NE(negative.error().what().find("Asset seek position is out of range"),
                          std::string::npos);
                EXPECT_EQ(reader->pos(), 0);

                // Past end rejected
                auto pastEnd = reader->read_absolute(13, buffer);
                ASSERT_FALSE(pastEnd);
                EXPECT_TRUE(pastEnd.error().is<IOException>());
                EXPECT_NE(pastEnd.error().what().find("Asset seek position is out of range"),
                          std::string::npos);
                EXPECT_EQ(reader->pos(), 0);

                // At end returns 0
                EXPECT_EQ(reader->read_absolute(12, buffer), 0u);
                EXPECT_EQ((std::array<char, 3>{'!', '!', '!'}), buffer);
                EXPECT_EQ(reader->pos(), 0);

                // Short read near end
                EXPECT_EQ(reader->read_absolute(10, buffer), 2u);
                EXPECT_EQ((std::array<char, 3>{'a', 'b', '!'}), buffer);
                EXPECT_EQ(reader->pos(), 0);

                // Position-preserving read
                ASSERT_TRUE(reader->seek(5));
                std::fill(buffer.begin(), buffer.end(), '!');
                EXPECT_EQ(reader->read_absolute(2, buffer), 3u);
                EXPECT_EQ((std::array<char, 3>{'2', '3', '4'}), buffer);
                EXPECT_EQ(reader->pos(), 5);

                // Clone inherits position but reads independently
                auto cloned = reader->clone();
                ASSERT_TRUE(cloned);
                clone = std::move(*cloned);
                EXPECT_EQ(clone->pos(), 5);
                std::fill(buffer.begin(), buffer.end(), '!');
                EXPECT_EQ(clone->read_absolute(7, buffer), 3u);
                EXPECT_EQ((std::array<char, 3>{'7', '8', '9'}), buffer);
                EXPECT_EQ(clone->pos(), 5);
                EXPECT_EQ(reader->pos(), 5);

                // Sequential read after positional
                EXPECT_EQ(reader->read(buffer), 3u);
                EXPECT_EQ((std::array<char, 3>{'5', '6', '7'}), buffer);
                EXPECT_EQ(reader->pos(), 8);

                // Replace entry; old reader still valid
                source.set("/data", ByteArray::from_string("new"));
                std::fill(buffer.begin(), buffer.end(), '!');
                EXPECT_EQ(reader->read_absolute(0, buffer), 3u);
                EXPECT_EQ((std::array<char, 3>{'0', '1', '2'}), buffer);
                EXPECT_EQ(clone->read_absolute(11, buffer), 1u);
                EXPECT_EQ((std::array<char, 3>{'b', '1', '2'}), buffer);
            }

            // Readers survive source destruction
            std::array<char, 2> tail{'!', '!'};
            EXPECT_EQ(reader->read_absolute(8, tail), 2u);
            EXPECT_EQ((std::array<char, 2>{'8', '9'}), tail);
            EXPECT_EQ(reader->pos(), 8);
            EXPECT_EQ(clone->read(tail), 2u);
            EXPECT_EQ((std::array<char, 2>{'5', '6'}), tail);
            EXPECT_EQ(clone->pos(), 7);
        }
    });
