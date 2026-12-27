import star.json;
import star.json_extra;
import star.ordered_map;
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
import star.image_metadata_database;
import star.rect;
import star.algorithm;

#include "gtest/gtest.h"

import star.test_assets;

using namespace Star;

namespace {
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.logDirectory = fixture.root_settings().logDirectory;
        settings.assetDirectories.clear();
        settings.assetSources = {*directory};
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

const GameTestRegistration METADATA_PLACEHOLDER_REQUESTERS(
    "ImageMetadataTest", "CachedPlaceholderReportsLayoutAndGeometryRequesters",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto png = png_test_bytes(fixture.root().logger());
        ASSERT_TRUE(png);
        ASSERT_TRUE(File::write_file(*png, File::relative_to(*directory, "fallback.png")));
        ASSERT_TRUE(write_test_assets(*directory, {{"preload.config", "[]"}}));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetDirectories.clear();
        settings.assetSources = {*directory};
        settings.assetsSettings.missingImage = "/fallback.png";
        settings.assetsSettings.workerPoolSize = 0;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        ImageMetadataDatabase metadata((*root)->content(), (*root)->presentation_random());

        struct Requests : LogSink {
            std::vector<std::string> messages;
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message.contains("/absent.png"))
                    messages.emplace_back(message);
                return {};
            }
        };
        auto requests = std::make_shared<Requests>();
        (*root)->logger().remove_stdout_sink();
        (*root)->logger().add_sink(requests);
        auto check = [&](int id, auto query) {
            SCOPED_TRACE(id);
            AssetRenderScope render(AssetRenderContext{.part = {},
                                                        .type = "player",
                                                        .id = id,
                                                        .master = false,
                                                        .layer = {},
                                                        .layerName = {}});
            requests->messages.clear();
            query();
            query();
            ASSERT_EQ(requests->messages.size(), 1u);
            auto const& message = requests->messages.front();
            EXPECT_EQ(message.contains("Additional requester"), id != 51) << message;
            EXPECT_TRUE(message.contains(std::format("Render entity: player #{} (Slave)", id)))
                << message;
        };
        AssetPath const base("/absent.png"), scaled("/absent.png?scalenearest=2");
        AssetPath const tinted("/absent.png?setcolor=123456");
        auto region = RectU::with_size({0, 0}, {2, 2});
        List<Vec2I> const spaces{{0, 0}};
        check(51, [&] {
            EXPECT_EQ(metadata.image_size(base), Vec2U(2, 2));
            EXPECT_EQ(metadata.non_empty_region(tinted), region);
            EXPECT_EQ(metadata.image_spaces(base, {}, 1.f / 64, false), spaces);
        });

        // Evict the pixels. The derived layout must inherit the base hit's trace,
        // and both directions of the color alias must work without fetching pixels.
        (*assets)->clear_cache();
        auto before = (*assets)->cache_usage();
        check(52, [&] { EXPECT_EQ(metadata.image_size(scaled), Vec2U(4, 4)); });
        check(53, [&] { EXPECT_EQ(metadata.image_size(scaled), Vec2U(4, 4)); });
        check(54, [&] { EXPECT_EQ(metadata.non_empty_region(base), region); });
        check(55, [&] { EXPECT_EQ(metadata.image_spaces(tinted, {}, 1.f / 64, false), spaces); });
        check(56, [&] { EXPECT_EQ(metadata.image_spaces(tinted, {}, 1.f / 64, false), spaces); });
        auto after = (*assets)->cache_usage();
        EXPECT_EQ(after.hits, before.hits);
        EXPECT_EQ(after.misses, before.misses);
    });

const GameTestRegistration METADATA_RELOAD_DURING_FRAME_PATCH(
    "ImageMetadataTest", "ReloadFencesInFlightLayout", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.logDirectory = fixture.root_settings().logDirectory;
        settings.assetDirectories.clear();
        settings.assetSources = {*directory};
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
        auto epoch = (*root)->logger().fault_epoch();
        ASSERT_TRUE((*root)->reload_changed({"/sprite.png"}));
        EXPECT_NE((*root)->logger().fault_epoch(), epoch);
        ASSERT_EQ(metadata.image_size("/sprite.png"), Vec2U(1, 2));
        gate->resume.release();
        release.release();
        auto oldSize = previous.get();
        ASSERT_TRUE(oldSize) << oldSize.error().what();
        EXPECT_EQ(*oldSize, Vec2U(2, 2));
        EXPECT_TRUE((*assets)->image(frame));
        EXPECT_FALSE(metadata.image_size(frame));
        auto current = (*root)->assets();
        ASSERT_TRUE(current);
        EXPECT_FALSE((*current)->image(frame));
    });

const GameTestRegistration NEGATIVE_FRAME_FILE_CACHE(
    "AssetsTest", "OnlyCatalogFrameMissesAreInterned", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
            auto const& summary = *frames.error().diagnostic_summary();
            EXPECT_EQ(summary.reason, expected.diagnostic_summary()->reason);
            ASSERT_TRUE(summary.media);
            EXPECT_TRUE(summary.media->framesProvider.contains((*directory).utf8()));
            EXPECT_TRUE(frames.error().what().contains(summary.media->framesProvider));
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
                TestDirectory directory(fixture.root().random());
                ASSERT_TRUE(directory);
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
