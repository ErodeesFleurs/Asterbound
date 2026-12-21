import std;
import star.image;
import star.image_scaling;
import star.image_processing;
import star.buffer;
import star.logging;
import star.rect;
import star.vector;
import star.format;

#include "gtest/gtest.h"
#include <climits>

using namespace Star;

namespace {
Image patterned_image(Vec2U size, PixelFormat format) {
    Image image(size, format);
    for (std::size_t i = 0; i < image.span().size(); ++i)
        image.span()[i] = static_cast<std::uint8_t>(i * 37 + 19);
    return image;
}

void expect_png_pixels(std::string_view name, std::string_view png, Vec2U size, PixelFormat format,
                       std::span<Vec4B const> bottomUpPixels) {
    SCOPED_TRACE(name);
    Logger logger;
    logger.remove_stdout_sink();
    ExternalBuffer source(png);
    auto metadata = Image::read_png_metadata(logger, source);
    ASSERT_TRUE(metadata) << metadata.error().what();
    auto [metadataSize, metadataFormat] = *metadata;
    EXPECT_EQ(metadataSize, size);
    EXPECT_EQ(metadataFormat, format);

    ASSERT_TRUE(source.seek(0));
    auto decoded = Image::read_png(logger, source);
    ASSERT_TRUE(decoded) << decoded.error().what();
    ASSERT_EQ(decoded->size(), size);
    ASSERT_EQ(decoded->pixel_format(), format);
    ASSERT_EQ(bottomUpPixels.size(), size[0] * size[1]);
    for (unsigned y = 0; y < size[1]; ++y)
        for (unsigned x = 0; x < size[0]; ++x) {
            auto pixel = decoded->get(x, y);
            ASSERT_TRUE(pixel) << pixel.error().what();
            EXPECT_EQ(*pixel, bottomUpPixels[y * size[0] + x]) << "at (" << x << ", " << y << ")";
        }
}
}  // namespace

TEST(ImageStorageTest, LayoutUsesFullWidthArithmeticAndRejectsUnaddressableStorage) {
    auto large = Image::size_bytes({65536, 65536}, PixelFormat::RGBA32);
    if constexpr (sizeof(std::ptrdiff_t) > 4) {
        ASSERT_TRUE(large);
        EXPECT_EQ(*large, 17179869184ULL);
    } else {
        EXPECT_FALSE(large);
    }
    auto invalid = Image::size_bytes({UINT_MAX, UINT_MAX}, PixelFormat::RGBA_F);
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<ImageException>());
    EXPECT_DEATH((Image(Vec2U(UINT_MAX, UINT_MAX), PixelFormat::RGBA_F)), "");
    Image empty(Vec2U(0, UINT_MAX), PixelFormat::RGBA_F);
    EXPECT_TRUE(empty.empty());
    EXPECT_EQ(empty.size(), Vec2U(0, UINT_MAX));
    EXPECT_TRUE(empty.span().empty());
}

TEST(ImageStorageTest, RectangleClippingDoesNotWrapUnsignedEndpoints) {
    Image image = Image::filled({4, 3}, {11, 22, 33, 44});
    ASSERT_TRUE(image.fill_rect({1, 0}, {UINT_MAX, UINT_MAX}, Vec4B(7, 8, 9, 10)));
    for (unsigned y = 0; y < 3; ++y)
        for (unsigned x = 0; x < 4; ++x)
            EXPECT_EQ(image.get32(x, y), x == 0 ? Vec4B(11, 22, 33, 44) : Vec4B(7, 8, 9, 10));
    auto invalid = image.sub_image({UINT_MAX, 0}, {2, 1});
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<ImageException>());
    auto empty = image.sub_image({4, 1}, {0, 2});
    ASSERT_TRUE(empty);
    EXPECT_EQ(empty->size(), Vec2U(0, 2));
    EXPECT_EQ(empty->pixel_format(), image.pixel_format());
}

TEST(ImageStorageTest, CropsAndClippedCopiesPreserveRawChannelsAcrossByteFormats) {
    // One case per 3/4-byte width path, including raw BGR ordering.
    constexpr std::array FORMATS{std::pair{PixelFormat::RGB24, PixelFormat::BGR24},
                                 std::pair{PixelFormat::BGR24, PixelFormat::RGBA32},
                                 std::pair{PixelFormat::RGBA32, PixelFormat::RGB24},
                                 std::pair{PixelFormat::BGRA32, PixelFormat::RGBA32}};
    for (auto [sourceFormat, targetFormat] : FORMATS) {
        Image source = patterned_image({5, 3}, sourceFormat);
        auto original = std::vector<std::uint8_t>(source.span().begin(), source.span().end());
        unsigned from = source.bytes_per_pixel();
        auto cropped = source.sub_image({2, 1}, {3, 2});
        ASSERT_TRUE(cropped);
        EXPECT_EQ(cropped->pixel_format(), sourceFormat);
        for (unsigned y = 0; y < 2; ++y)
            for (unsigned x = 0; x < 3; ++x)
                for (unsigned c = 0; c < from; ++c)
                    EXPECT_EQ(cropped->span()[(y * 3 + x) * from + c],
                              original[((y + 1) * 5 + x + 2) * from + c]);
        Image target = Image::filled({4, 3}, {91, 92, 93, 94}, targetFormat);
        auto expected = std::vector<std::uint8_t>(target.span().begin(), target.span().end());
        unsigned to = target.bytes_per_pixel();
        for (unsigned y = 0; y < 2; ++y)
            for (unsigned x = 0; x < 3; ++x)
                for (unsigned c = 0; c < to; ++c)
                    expected[((y + 1) * 4 + x + 1) * to + c] =
                        c < from ? original[(y * 5 + x) * from + c] : 255;
        ASSERT_TRUE(target.copy_into({1, 1}, source));
        EXPECT_TRUE(std::ranges::equal(target.span(), expected));
        Image converted = source.convert(targetFormat);
        EXPECT_EQ(converted.pixel_format(), targetFormat);
        for (std::size_t p = 0; p < 15; ++p)
            for (unsigned c = 0; c < to; ++c)
                EXPECT_EQ(converted.span()[p * to + c], c < from ? original[p * from + c] : 255);
        EXPECT_TRUE(std::ranges::equal(source.span(), original));
    }
}

TEST(ImageStorageTest, FullWidthRowsPreserveRawChannelsAndClippedTail) {
    for (auto from : {PixelFormat::BGR24, PixelFormat::BGRA32}) {
        auto source = patterned_image({37, 4}, from);
        for (auto to : {PixelFormat::RGB24, PixelFormat::RGBA32}) {
            auto target = Image::filled({37, 4}, {5, 6, 7, 8}, to);
            ASSERT_TRUE(target.copy_into({0, 1}, source));
            auto crop = target.sub_image({0, 1}, {37, 3});
            ASSERT_TRUE(crop);
            for (unsigned x = 0; x < 37; ++x) {
                EXPECT_EQ(*target.get(x, 0), Vec4B(5, 6, 7, to == PixelFormat::RGB24 ? 255 : 8));
                for (unsigned y = 0; y < 3; ++y) {
                    auto expected = *source.get(x, y);
                    if (to == PixelFormat::RGB24)
                        expected[3] = 255;
                    EXPECT_EQ(*crop->get(x, y), expected);
                }
            }
            if (from == PixelFormat::BGR24) {
                Image drawn(37, 3, to);
                ASSERT_TRUE(drawn.draw_into({0, 0}, source));
                EXPECT_TRUE(std::ranges::equal(drawn.span(), crop->span()));
            }
        }
    }
}

TEST(ImageStorageTest, ForwardSelfPasteRepeatsPartialPrefixesAndFeedsLaterRows) {
    for (auto format : {PixelFormat::BGR24, PixelFormat::RGBA32}) {
        auto original = patterned_image({37, 5}, format);
        for (auto offset : {Vec2U(3, 0), Vec2U(23, 0), Vec2U(3, 1)}) {
            auto expected = original;
            for (unsigned y = offset[1]; y < 5; ++y)
                for (unsigned x = offset[0]; x < 37; ++x)
                    ASSERT_TRUE(expected.set(x, y, *expected.get(x - offset[0], y - offset[1])));
            auto actual = original;
            ASSERT_TRUE(actual.copy_into(offset, actual));
            EXPECT_TRUE(std::ranges::equal(actual.span(), expected.span()));
            if (format == PixelFormat::BGR24) {
                actual = original;
                ASSERT_TRUE(actual.draw_into(offset, actual));
                EXPECT_TRUE(std::ranges::equal(actual.span(), expected.span()));
            }
        }
    }
}

TEST(ImageStorageTest, AliasedPasteAndSourceOverRetainForwardFeedback) {
    Image paste(3, 1);
    for (unsigned x = 0; x < 3; ++x)
        paste.set32(x, 0, {static_cast<std::uint8_t>(x + 1), 0, 0, 255});
    ASSERT_TRUE(paste.copy_into({1, 0}, paste));
    EXPECT_EQ(paste.get32(1, 0), Vec4B(1, 0, 0, 255));
    EXPECT_EQ(paste.get32(2, 0), Vec4B(1, 0, 0, 255));
    Image vertical = patterned_image({2, 3}, PixelFormat::RGB24);
    std::array<std::uint8_t, 6> firstRow;
    std::copy_n(vertical.span().begin(), firstRow.size(), firstRow.begin());
    ASSERT_TRUE(vertical.copy_into({0, 1}, vertical));
    for (unsigned y = 1; y < 3; ++y)
        EXPECT_TRUE(
            std::ranges::equal(vertical.span().subspan(y * firstRow.size(), firstRow.size()),
                               firstRow));
    Image draw(3, 1);
    draw.set32(0, 0, {50, 0, 0, 128});
    draw.set32(1, 0, {100, 0, 0, 64});
    draw.set32(2, 0, {150, 0, 0, 255});
    ASSERT_TRUE(draw.draw_into({1, 0}, draw));
    EXPECT_EQ(draw.get32(1, 0), Vec4B(37, 0, 0, 159));
    EXPECT_EQ(draw.get32(2, 0), Vec4B(79, 0, 0, 255));
    Image hidden = Image::filled({1, 1}, {90, 80, 70, 0});
    ASSERT_TRUE(hidden.draw_into({0, 0}, hidden));
    EXPECT_EQ(hidden.get32(0, 0), Vec4B(0, 0, 0, 0));
}

TEST(ImageStorageTest, SourceOverTruncatesOnlyTheFinalPremultipliedChannels) {
    for (auto format :
         {PixelFormat::RGBA32, PixelFormat::BGRA32, PixelFormat::RGB24, PixelFormat::BGR24}) {
        auto target = Image::filled({256, 2}, {11, 127, 255, 253}, format);
        Image source(256, 1, PixelFormat::BGRA32);
        for (unsigned alpha = 0; alpha != 256; ++alpha)
            source.set32(alpha, 0, {11, 127, 255, static_cast<std::uint8_t>(alpha)});
        ASSERT_TRUE(target.draw_into({0, 1}, source));
        auto destinationAlpha = target.bytes_per_pixel() == 4 ? 253 : 255;
        for (unsigned alpha = 0; alpha != 256; ++alpha) {
            auto actual = target.get(alpha, 1);
            ASSERT_TRUE(actual);
            auto coverage = alpha * 255 + destinationAlpha * (255 - alpha);
            EXPECT_EQ(*actual, Vec4B(11 * coverage / 65025, 127 * coverage / 65025, coverage / 255,
                                     coverage / 255));
            EXPECT_EQ(*target.get(alpha, 0), Vec4B(11, 127, 255, destinationAlpha));
        }
    }
}

TEST(ImageStorageTest, ResetAndFloatOwnershipPreserveTheirStorageContracts) {
    Image image = patterned_image({3, 2}, PixelFormat::RGB24);
    Image snapshot = image;
    image.reset({3, 2});
    EXPECT_TRUE(std::ranges::equal(image.span(), snapshot.span()));
    image.reset({2, 3});
    EXPECT_TRUE(std::ranges::all_of(image.span(), [](auto byte) { return byte == 0; }));
    Image floating({2, 1}, PixelFormat::RGBA_F);
    constexpr std::array<std::uint32_t, 8> BITS{0x7fc00019, 0x80000000, 0x3f800000, 0,
                                                0xffc00123, 1,          0x7f800000, 0xff800000};
    std::memcpy(floating.span().data(), BITS.data(), sizeof(BITS));
    Image copy = floating;
    Image assigned;
    assigned = floating;
    floating.span()[0] ^= 0xff;
    EXPECT_EQ(std::memcmp(copy.span().data(), BITS.data(), sizeof(BITS)), 0);
    EXPECT_EQ(std::memcmp(assigned.span().data(), BITS.data(), sizeof(BITS)), 0);
}

TEST(ImageStorageTest, BorrowedMoveOnlyCallbacksCommitOnlySuccessfulPixels) {
    Image image = Image::filled({3, 1}, {1, 2, 3, 4});
    auto callback = [count = std::make_unique<unsigned>(
                         0)](unsigned, unsigned,
                             Vec4B& pixel) mutable -> std::expected<void, StarException> {
        pixel = {9, 8, 7, 6};
        if (++*count == 2)
            return std::unexpected(ImageException("injected pixel failure"));
        return {};
    };
    static_assert(pixel_writer<decltype(callback)>);
    static_assert(!pixel_reader<decltype(callback)>);
    static_assert(!pixel_result<int>);
    auto result = image.for_each_pixel(callback);
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().is<ImageException>());
    EXPECT_EQ(image.get32(0, 0), Vec4B(9, 8, 7, 6));
    EXPECT_EQ(image.get32(1, 0), Vec4B(1, 2, 3, 4));
    EXPECT_EQ(image.get32(2, 0), Vec4B(1, 2, 3, 4));
    Image const& reader = image;
    unsigned visits = 0;
    auto read = reader.for_each_pixel(
        [&](unsigned, unsigned, Vec4B const&) -> std::expected<void, StarException> {
            if (++visits == 2)
                return std::unexpected(ImageException("injected reader failure"));
            return {};
        });
    EXPECT_FALSE(read);
    EXPECT_EQ(visits, 2u);
    EXPECT_EQ(image.get32(1, 0), Vec4B(1, 2, 3, 4));
}

TEST(ImageStorageTest, ScalingRejectsInvalidExtentsButAllowsSmallWindowsOfHugeOutputs) {
    Image source = Image::filled({2, 2}, {12, 34, 56, 78});
    for (auto scale : {Vec2F(-1, 1), Vec2F(std::numeric_limits<float>::infinity(), 1),
                       Vec2F(std::numeric_limits<float>::quiet_NaN(), 1), Vec2F(1e30f, 1)}) {
        EXPECT_FALSE(scale_nearest(source, scale));
        EXPECT_FALSE(scale_bilinear(source, scale));
        EXPECT_FALSE(scale_bicubic(source, scale));
    }
    auto scale = Vec2F(1e9f, 1e9f);
    RectI window({0, 0}, {2, 2});
    ASSERT_TRUE(scaled_crop_fits(source, scale, window));
    auto nearest = scale_nearest_cropped(source, scale, window);
    auto linear = scale_bilinear_cropped(source, scale, window);
    ASSERT_TRUE(nearest);
    ASSERT_TRUE(linear);
    EXPECT_EQ(nearest->size(), Vec2U(2, 2));
    EXPECT_EQ(linear->size(), Vec2U(2, 2));
    EXPECT_EQ(nearest->get32(1, 1), source.get32(0, 0));
    EXPECT_EQ(linear->get32(0, 0), source.get32(0, 0));
}

TEST(ImageStorageTest, OverflowingBorderReportsAnOperationErrorWithoutChangingPixels) {
    Image source = Image::filled({2, 2}, {12, 34, 56, 78});
    auto before = std::vector<std::uint8_t>(source.span().begin(), source.span().end());
    auto result = process_image_operation(BorderImageOperation{UINT_MAX,
                                                               {1, 2, 3, 4},
                                                               {5, 6, 7, 8},
                                                               false,
                                                               true},
                                          source);
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().is<ImageOperationException>());
    EXPECT_EQ(source.size(), Vec2U(2, 2));
    EXPECT_TRUE(std::ranges::equal(source.span(), before));
}

TEST(ImageStorageTest, PngUsesThreeRawChannelsForBgrStorageAndRejectsEmptyImages) {
    Logger logger;
    logger.remove_stdout_sink();
    Image source = patterned_image({3, 2}, PixelFormat::BGR24);
    Buffer encoded;
    ASSERT_TRUE(source.write_png(logger, encoded));
    ASSERT_TRUE(encoded.seek(0));
    auto decoded = Image::read_png(logger, encoded);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->pixel_format(), PixelFormat::RGB24);
    EXPECT_EQ(decoded->size(), source.size());
    EXPECT_TRUE(std::ranges::equal(decoded->span(), source.span()));
    Image empty(Vec2U(0, UINT_MAX));
    Buffer output;
    EXPECT_FALSE(empty.write_png(logger, output));
}

TEST(ImageStorageTest, PngExpandsPackedGrayAndIndexedTransparency) {
    using namespace std::string_view_literals;
    // Hand-packed scanlines in PNG order (top row first), compressed with zlib.
    // The palette's third entry is absent from tRNS and must default to opaque.
    constexpr auto INDEXED = "\x89PNG\r\n\x1a\n"
                             "\x00\x00\x00\x0d"
                             "IHDR"
                             "\x00\x00\x00\x03\x00\x00\x00\x02\x02\x03\x00\x00\x00\xe0\x1a\x8e\x89"
                             "\x00\x00\x00\x09"
                             "PLTE"
                             "\x0d\x17\x25\x29\x35\x43\x47\x59\x61\x7d\x0d\x98\xd3"
                             "\x00\x00\x00\x02"
                             "tRNS"
                             "\x00\x6d\x45\x90\xd0\xdd"
                             "\x00\x00\x00\x0c"
                             "IDAT"
                             "\x78\x9c\x63\x90\x60\x98\x00\x00\x00\xdc\x00\xa9\x6c\xe7\xc0\x23"
                             "\x00\x00\x00\x00"
                             "IEND"
                             "\xae\x42\x60\x82"sv;
    constexpr auto PACKED_GRAY =
        "\x89PNG\r\n\x1a\n"
        "\x00\x00\x00\x0d"
        "IHDR"
        "\x00\x00\x00\x03\x00\x00\x00\x02\x04\x00\x00\x00\x00\x7d\xef\xd4\xc7"
        "\x00\x00\x00\x0e"
        "IDAT"
        "\x78\x9c\x63\x90\xf8\xc0\xf0\xc8\x01\x00\x06\x42\x02\x2b\xe6\x74\x9f\xbe"
        "\x00\x00\x00\x00"
        "IEND"
        "\xae\x42\x60\x82"sv;
    constexpr auto KEYED_GRAY =
        "\x89PNG\r\n\x1a\n"
        "\x00\x00\x00\x0d"
        "IHDR"
        "\x00\x00\x00\x03\x00\x00\x00\x02\x02\x00\x00\x00\x00\xf2\xaf\x21\x67"
        "\x00\x00\x00\x02"
        "tRNS"
        "\x00\x02\x98\x9d\xac\x14"
        "\x00\x00\x00\x0c"
        "IDAT"
        "\x78\x9c\x63\x90\x60\x78\x02\x00\x01\x30\x00\xfd\x56\xcd\x1c\x73"
        "\x00\x00\x00\x00"
        "IEND"
        "\xae\x42\x60\x82"sv;

    constexpr Vec4B TRANSPARENT(13, 23, 37, 0), PARTIAL(41, 53, 67, 109), OPAQUE(71, 89, 97, 255);
    expect_png_pixels("2-bit palette with short tRNS", INDEXED, {3, 2}, PixelFormat::RGBA32,
                      std::array{OPAQUE, PARTIAL, TRANSPARENT, TRANSPARENT, PARTIAL, OPAQUE});
    expect_png_pixels("4-bit grayscale", PACKED_GRAY, {3, 2}, PixelFormat::RGB24,
                      std::array{Vec4B(238, 238, 238, 255), Vec4B(34, 34, 34, 255),
                                 Vec4B(68, 68, 68, 255), Vec4B(17, 17, 17, 255),
                                 Vec4B(136, 136, 136, 255), Vec4B(255, 255, 255, 255)});
    expect_png_pixels("2-bit grayscale with tRNS", KEYED_GRAY, {3, 2}, PixelFormat::RGBA32,
                      std::array{Vec4B(255, 255, 255, 255), Vec4B(170, 170, 170, 0),
                                 Vec4B(85, 85, 85, 255), Vec4B(0, 0, 0, 255),
                                 Vec4B(85, 85, 85, 255), Vec4B(170, 170, 170, 0)});
}

TEST(ImageStorageTest, PngKeepsSixteenBitHighBytesAndComparesFullTransparencyKey) {
    using namespace std::string_view_literals;
    // The first two samples have identical high bytes, but only the first
    // matches the 16-bit tRNS key (12ef, 5680, 9a7f).
    constexpr auto KEYED_RGB16 =
        "\x89PNG\r\n\x1a\n"
        "\x00\x00\x00\x0d"
        "IHDR"
        "\x00\x00\x00\x03\x00\x00\x00\x01\x10\x02\x00\x00\x00\xc4\x12\x5f\xa0"
        "\x00\x00\x00\x06"
        "tRNS"
        "\x12\xef\x56\x80\x9a\x7f\xce\x7b\xb1\xcc"
        "\x00\x00\x00\x19"
        "IDAT"
        "\x78\x9c\x63\x10\x7a\x1f\xd6\x30\xab\x5e"
        "\xe8\x1d\x88\xfc\xcf\xc0\xf8\x7f\x66\x3d\x00\x52\xd8\x08\xf7\x09\xda\x8c\x5c"
        "\x00\x00\x00\x00"
        "IEND"
        "\xae\x42\x60\x82"sv;
    constexpr auto GRAY_ALPHA16 =
        "\x89PNG\r\n\x1a\n"
        "\x00\x00\x00\x0d"
        "IHDR"
        "\x00\x00\x00\x02\x00\x00\x00\x01\x10\x04\x00\x00\x00\x0e\xbb\x6b\x42"
        "\x00\x00\x00\x11"
        "IDAT"
        "\x78\x9c\x63\x30\xff\xcf\xf0\x9f\xb1\x61\xce\x7b\x00\x11\x60\x04\x42\x52\x95\x38\x30"
        "\x00\x00\x00\x00"
        "IEND"
        "\xae\x42\x60\x82"sv;

    expect_png_pixels("16-bit RGB with tRNS", KEYED_RGB16, {3, 1}, PixelFormat::RGBA32,
                      std::array{Vec4B(0x12, 0x56, 0x9a, 0), Vec4B(0x12, 0x56, 0x9a, 255),
                                 Vec4B(0xff, 0x01, 0x99, 255)});
    expect_png_pixels("16-bit grayscale with alpha", GRAY_ALPHA16, {2, 1}, PixelFormat::RGBA32,
                      std::array{Vec4B(0x37, 0x37, 0x37, 0), Vec4B(0x01, 0x01, 0x01, 0x9c)});
}

TEST(ImageStorageTest, PngDecodesAdam7BottomUpAndPreservesHiddenRgb) {
    using namespace std::string_view_literals;
    // Independently packed RGBA pixels (all seven passes, with a Sub filter
    // that restarts at each pass row). The coordinate pattern is asymmetric.
    constexpr auto ADAM7 =
        "\x89PNG\r\n\x1a\n"
        "\x00\x00\x00\x0d"
        "IHDR"
        "\x00\x00\x00\x05\x00\x00\x00\x06\x08\x06\x00\x00\x01\x7c\xfc\x64\xdd"
        "\x00\x00\x00\x72"
        "IDAT"
        "\x78\x9c\x63\xe4\x16\x96\x67\x60\x4c\x77"
        "\x4f\x36\x67\x54\x6f\xf7\x4e\x8f\x31\x71\x99\xc9\x68\xa9\xeb\xa8\xcb\x18"
        "\xba\x30\xb7\x90\x51\xd2\xd7\xd4\x55\x4f\x4a\x69\x37\x10\x47\x32\x2a\x29"
        "\x18\x68\x00\x19\x37\x18\x0d\xa2\xdc\xbc\x80\x0c\x2e\x46\xbb\x29\x31\x0c"
        "\x40\x46\x19\xa3\x90\x81\x96\x89\x38\xaf\xe0\x19\x20\xb6\x03\x62\x56\x20"
        "\xde\xcb\xa8\x90\xe5\xc0\x00\x64\x44\x43\x05\x16\x00\x71\x16\xa3\xde\x92"
        "\xb0\x0a\xa8\x40\x33\x10\xb7\x83\xd8\x00\x08\x41\x19\x17\x47\x6a\xf8\x90"
        "\x00\x00\x00\x00"
        "IEND"
        "\xae\x42\x60\x82"sv;
    std::array<Vec4B, 30> expected;
    for (unsigned y = 0; y < 6; ++y) {
        unsigned topDownY = 5 - y;
        for (unsigned x = 0; x < 5; ++x)
            expected[y * 5 + x] =
                Vec4B(11 + 23 * x + 7 * topDownY, 19 + 13 * x + 29 * topDownY,
                      31 + 17 * x + 11 * topDownY,
                      (x + 2 * topDownY) % 3 == 0 ? 0 : 35 + 5 * x + 17 * topDownY);
    }
    expect_png_pixels("5x6 Adam7 RGBA", ADAM7, {5, 6}, PixelFormat::RGBA32, expected);
}
