import std;
import star.image_scaling;
import star.image;
import star.rect;
import star.directives;
import star.vector;
import star.string;
import star.format;

#include "gtest/gtest.h"

using namespace Star;

namespace {
// Independent small-image reference. Its test positions and scale products
// are far below the range where binary64 could obscure a half-integer.
#pragma float_control(precise, on, push)
[[gnu::noinline]] int scalar_nearest_index(unsigned position, float scale) {
    return static_cast<int>(std::round(static_cast<double>(position) / static_cast<double>(scale)));
}
#pragma float_control(pop)

// Preserve the original byte-oriented get/set behavior without vector division.
std::expected<Image, StarException> scalar_nearest(Image const& source, Vec2F const& scale) {
    Vec2U size;
    for (unsigned axis = 0; axis < 2; ++axis)
        size[axis] = std::max(static_cast<unsigned>(std::round(
                                  static_cast<double>(source.size()[axis]) * scale[axis])),
                              1u);
    Image result(size, source.pixel_format());
    for (unsigned y = 0; y < size[1]; ++y) {
        for (unsigned x = 0; x < size[0]; ++x) {
            auto pixel = source.clamp(
                Vec2I(scalar_nearest_index(x, scale[0]), scalar_nearest_index(y, scale[1])));
            auto assigned = result.set(x, y, pixel);
            if (!assigned)
                return std::unexpected(std::move(assigned.error()));
        }
    }
    return result;
}

Image patterned_image(Vec2U size, PixelFormat format) {
    Image image(size, format);
    for (unsigned y = 0; y < size[1]; ++y) {
        for (unsigned x = 0; x < size[0]; ++x) {
            EXPECT_TRUE(image.set_rgb(x, y,
                                      Vec4B(17 + 7 * x, 31 + 11 * y, 213 - 3 * x - 2 * y,
                                            (x + y) % 3 == 0   ? 0
                                            : (x + y) % 3 == 1 ? 71
                                                               : 255)));
        }
    }
    return image;
}

void expect_same_image(Image const& actual, Image const& expected) {
    ASSERT_EQ(actual.size(), expected.size());
    ASSERT_EQ(actual.pixel_format(), expected.pixel_format());
    ASSERT_EQ(actual.span().size(), expected.span().size());
    EXPECT_TRUE(std::equal(actual.span().begin(), actual.span().end(), expected.span().begin()));
}

void expect_cropped_matches_full(Image const& source, Vec2F const& scale) {
    for (bool nearest : {true, false}) {
        auto full = nearest ? scale_nearest(source, scale) : scale_bilinear(source, scale);
        ASSERT_TRUE(full);
        Vec2I end(full->size());
        Vec2I inset(end[0] / 3, end[1] / 3);
        std::array windows{RectI(Vec2I(), end),
                           RectI(inset, end),
                           RectI(end - Vec2I(1, 1), end),
                           RectI(Vec2I(), Vec2I(1, 1)),
                           RectI(end, end),
                           RectI(Vec2I(end[0], 0), end),
                           RectI(Vec2I(0, end[1]), end)};
        for (size_t index = 0; index < windows.size(); ++index) {
            auto const& window = windows[index];
            auto earlier = std::span(windows).first(index);
            if (std::ranges::find(earlier, window) != earlier.end())
                continue;
            ASSERT_TRUE(scaled_crop_fits(source, scale, window));
            auto expected = full->sub_image(Vec2U(window.min()), Vec2U(window.size()));
            auto actual = nearest ? scale_nearest_cropped(source, scale, window)
                                  : scale_bilinear_cropped(source, scale, window);
            ASSERT_TRUE(expected);
            ASSERT_TRUE(actual);
            expect_same_image(*actual, *expected);
        }
    }
}
}  // namespace

TEST(ImageScalingTest, ExtentsRoundExactBinaryFactorsBeforeCheckingRange) {
    auto ordinary = scaled_image_size(Vec2U(5, 3), Vec2F(0.5f, 1.5f));
    ASSERT_TRUE(ordinary);
    EXPECT_EQ(*ordinary, Vec2U(3, 5));

    auto wide = scaled_image_size(Vec2U(16777217, 2147483649u), Vec2F(1, 1));
    ASSERT_TRUE(wide);
    EXPECT_EQ(*wide, Vec2U(16777217, 2147483649u));
    auto max = std::numeric_limits<unsigned>::max();
    auto limit = scaled_image_size(Vec2U(max, max), Vec2F(1, 1));
    ASSERT_TRUE(limit);
    EXPECT_EQ(*limit, Vec2U(max, max));
    EXPECT_FALSE(scaled_image_size(Vec2U(2, 1), Vec2F(2147483648.0f, 1)));

    // (2^32 - 2^23 + 1) * (1 - 2^-24)
    // = 4286578433.5 - 2^-24. A binary64 product already rounds to the tie.
    auto belowHalf = scaled_image_size(Vec2U(4286578689u, 1), Vec2F(0x1.fffffep-1f, 1));
    ASSERT_TRUE(belowHalf);
    EXPECT_EQ(*belowHalf, Vec2U(4286578433u, 1));

    auto tiny = std::bit_cast<float>(0x00000001u);
    auto zeroExtent = scaled_image_size(Vec2U(max, max), Vec2F(tiny, -0.0f));
    ASSERT_TRUE(zeroExtent);
    EXPECT_EQ(*zeroExtent, Vec2U(1, 1));
    EXPECT_FALSE(scaled_image_size(Vec2U(1, 1), Vec2F(std::bit_cast<float>(0x80000001u), 1)));
}

TEST(ImageScalingTest, DirectivesRetainBinary32ExtentsForScaleAndCrop) {
    auto source = patterned_image(Vec2U(3, 1), PixelFormat::RGB24);
    // The exact binary-factor product is below 2.5, but the historical
    // binary32 product is 2.5. Textual crops can name that third column.
    auto exact = scale_nearest(source, Vec2F(0.8333333f, 1));
    ASSERT_TRUE(exact);
    EXPECT_EQ(exact->size(), Vec2U(2, 1));
    for (auto mode : {"scale", "scalenearest", "scalebilinear", "scalebicubic"}) {
        SCOPED_TRACE(mode);
        auto scale = std::format("?{}=0.8333333;1", mode);
        DirectivesGroup full{String(scale)};
        auto scaled = full.apply_new_image(source);
        ASSERT_TRUE(scaled);
        ASSERT_EQ(scaled->size(), Vec2U(3, 1));
        EXPECT_EQ(scaled->pixel_format(), PixelFormat::RGBA32);

        DirectivesGroup valid{String(scale + "?crop=2;0;3;1")};
        auto cropped = valid.apply_new_image(source);
        ASSERT_TRUE(cropped);
        auto expected = scaled->sub_image(Vec2U(2, 0), Vec2U(1, 1));
        ASSERT_TRUE(expected);
        expect_same_image(*cropped, *expected);

        DirectivesGroup overshoot{String(scale + "?crop=2;0;4;1")};
        auto rejected = overshoot.apply_new_image(source);
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().is<ImageException>());
    }
}

TEST(ImageScalingTest, DirectiveExtentPolicyKeepsAdjacentLargeCoordinatesExact) {
    constexpr auto LEGACY = ImageScaleExtent::LegacyDirective;
    // The first axis must not round the input; the second must not round the
    // product (3 * 5592405.5 = 16777216.5) before taking its half-up extent.
    auto size = scaled_image_size(Vec2U(16777217, 3), Vec2F(1, 5592405.5f), LEGACY);
    ASSERT_TRUE(size);
    EXPECT_EQ(*size, Vec2U(16777217, 16777217));

    auto source = patterned_image(Vec2U(3, 1), PixelFormat::RGBA32);
    Vec2F scale(5592409, 1);
    // The exact extent is 16777227, not the binary32 product 16777228.
    RectI last(16777226, 0, 16777227, 1);
    ASSERT_TRUE(scaled_crop_fits(source, scale, last, LEGACY));
    auto cropped = scale_nearest_cropped(source, scale, last, LEGACY);
    ASSERT_TRUE(cropped);
    EXPECT_EQ(cropped->get32(0, 0), source.get32(2, 0));
    RectI overshoot(16777227, 0, 16777228, 1);
    EXPECT_FALSE(scaled_crop_fits(source, scale, overshoot, LEGACY));
    EXPECT_FALSE(scale_bilinear_cropped(source, scale, overshoot, LEGACY));
    EXPECT_FALSE(scaled_image_size(Vec2U(2, 1), Vec2F(2147483648.0f, 1), LEGACY));
}

TEST(ImageScalingTest, DirectiveCropPreservesAdjacentLargeEndpointsAndFractionalTruncation) {
    Image source(2, 1);
    source.set32(0, 0, Vec4B(10, 20, 30, 40));
    source.set32(1, 0, Vec4B(50, 60, 70, 80));
    // The first textual endpoint samples source coordinate 1/2. The second
    // endpoint must remain distinct, even though binary32 merges both.
    DirectivesGroup scaled(String("?scalenearest=33554432;1?crop=16777216;0;16777217;1"));
    auto window = scaled.apply_new_image(source);
    ASSERT_TRUE(window);
    ASSERT_EQ(window->size(), Vec2U(1, 1));
    EXPECT_EQ(window->get32(0, 0), source.get32(1, 0));

    DirectivesGroup fractional(String("?crop=-0.75;0.99;1.99;1.75"));
    auto cropped = fractional.apply_new_image(source);
    ASSERT_TRUE(cropped);
    ASSERT_EQ(cropped->size(), Vec2U(1, 1));
    EXPECT_EQ(cropped->get32(0, 0), source.get32(0, 0));
}

TEST(ImageScalingTest, DirectiveCropRejectsNonfiniteAndOutOfRangeEndpoints) {
    Image source(1, 1);
    for (std::string_view expression :
         {"?crop=nan;0;1;1", "?crop=0;0;inf;1", "?crop=0;-inf;1;1", "?crop=0;0;1;1e400",
          "?crop=0;0;2147483648;1", "?crop=-2147483649;0;1;1", "?crop=-2147483648;0;1;1",
          "?crop=2147483647;0;-2147483648;1"}) {
        DirectivesGroup directives{String(expression)};
        EXPECT_FALSE(directives.apply_new_image(source)) << expression;
    }
}

TEST(ImageScalingTest, NearestMatchesScalarReferenceAcrossByteFormatsAndSizes) {
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        for (auto size :
             {Vec2U(1, 1), Vec2U(1, 7), Vec2U(7, 1), Vec2U(2, 3), Vec2U(7, 5), Vec2U(31, 17)}) {
            Image source = patterned_image(size, format);
            for (auto scale :
                 {Vec2F(1, 1), Vec2F(2, 2), Vec2F(0.5f, 0.75f), Vec2F(1.5f, 2.5f),
                  Vec2F(0.15384616f, 0.15384616f), Vec2F(2.0f / 3.0f, 1.125f), Vec2F(0.01f, 3)}) {
                auto expected = scalar_nearest(source, scale);
                auto actual = scale_nearest(source, scale);
                ASSERT_TRUE(expected);
                ASSERT_TRUE(actual);
                expect_same_image(*actual, *expected);
            }
        }
    }
}

TEST(ImageScalingTest, NearestRoundsHalfUpAndClampsLastPixel) {
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        Image source = patterned_image(Vec2U(3, 3), format);
        auto actual = scale_nearest(source, Vec2F(2, 2));
        ASSERT_TRUE(actual);
        ASSERT_EQ(actual->size(), Vec2U(6, 6));
        constexpr std::array<unsigned, 6> INDICES{0, 1, 1, 2, 2, 2};
        for (unsigned y = 0; y < 6; ++y) {
            for (unsigned x = 0; x < 6; ++x) {
                auto pixel = actual->get_rgb(x, y);
                auto expected = source.get_rgb(INDICES[x], INDICES[y]);
                ASSERT_TRUE(pixel);
                ASSERT_TRUE(expected);
                EXPECT_EQ(*pixel, *expected) << "pixel " << x << "," << y;
            }
        }
        auto first = actual->get_rgb(0, 0);
        ASSERT_TRUE(first);
        EXPECT_EQ(*first, Vec4B(17, 31, 213, source.bytes_per_pixel() == 4 ? 0 : 255));
    }
}

TEST(ImageScalingTest, DirectiveNearestRetainsLegacyDivisionHalfBoundary) {
    // The exact quotient at position 3 is just below 19.5; the textual
    // directive rounds the binary32 quotient of 19.5 up to source index 20.
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        Image source = patterned_image(Vec2U(27, 27), format);
        auto expected = scalar_nearest(source, Vec2F(0.15384616f, 0.15384616f));
        ASSERT_TRUE(expected);
        auto direct = scale_nearest(source, Vec2F(0.15384616f, 0.15384616f));
        ASSERT_TRUE(direct);
        expect_same_image(*direct, *expected);
        ASSERT_EQ(direct->size(), Vec2U(4, 4));
        constexpr std::array<unsigned, 4> INDICES{0, 6, 13, 19};
        for (unsigned y = 0; y < INDICES.size(); ++y) {
            for (unsigned x = 0; x < INDICES.size(); ++x) {
                auto selected = source.get_rgb(INDICES[x], INDICES[y]);
                auto actual = direct->get_rgb(x, y);
                ASSERT_TRUE(selected);
                ASSERT_TRUE(actual);
                EXPECT_EQ(*actual, *selected) << "pixel " << x << "," << y;
            }
        }

        DirectivesGroup directives(String("?scalenearest=0.15384616;0.15384616"));
        auto processed = directives.apply_new_image(source);
        ASSERT_TRUE(processed);
        constexpr std::array<unsigned, 4> LEGACY_INDICES{0, 6, 13, 20};
        ASSERT_EQ(processed->size(), Vec2U(4, 4));
        for (unsigned y = 0; y < LEGACY_INDICES.size(); ++y) {
            for (unsigned x = 0; x < LEGACY_INDICES.size(); ++x) {
                auto selected = source.get_rgb(LEGACY_INDICES[x], LEGACY_INDICES[y]);
                auto actual = processed->get_rgb(x, y);
                ASSERT_TRUE(selected);
                ASSERT_TRUE(actual);
                EXPECT_EQ(*actual, *selected) << "pixel " << x << "," << y;
            }
        }
        DirectivesGroup fused(String("?scalenearest=0.15384616;0.15384616?crop=3;3;4;4"));
        auto cropped = fused.apply_new_image(source);
        auto last = processed->sub_image(Vec2U(3, 3), Vec2U(1, 1));
        ASSERT_TRUE(cropped);
        ASSERT_TRUE(last);
        expect_same_image(*cropped, *last);
    }
}

TEST(ImageScalingTest, NearestEmptyAxesProduceZeroedMinimumDimensions) {
    for (auto format : {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32,
                        PixelFormat::BGRA32, PixelFormat::RGB_F, PixelFormat::RGBA_F}) {
        for (auto size : {Vec2U(0, 0), Vec2U(0, 3), Vec2U(4, 0)}) {
            Image source(size, format);
            auto actual = scale_nearest(source, Vec2F(2, 1.5f));
            ASSERT_TRUE(actual);
            EXPECT_EQ(actual->size(), Vec2U(size[0] == 0 ? 1 : 8, size[1] == 0 ? 1 : 5));
            EXPECT_EQ(actual->pixel_format(), format);
            EXPECT_TRUE(std::all_of(actual->span().begin(), actual->span().end(),
                                    [](auto byte) { return byte == 0; }));
            if (actual->bytes_per_pixel() <= 4) {
                auto pixel = actual->get(0, 0);
                ASSERT_TRUE(pixel);
                EXPECT_EQ(*pixel, Vec4B(0, 0, 0, actual->bytes_per_pixel() == 3 ? 255 : 0));
            }
        }
    }
    auto empty = scale_nearest(Image(), Vec2F(0, 0));
    ASSERT_TRUE(empty);
    EXPECT_EQ(empty->size(), Vec2U(1, 1));
    EXPECT_EQ(empty->get32(0, 0), Vec4B(0, 0, 0, 0));
}

TEST(ImageScalingTest, NearestZeroScaleKeepsFirstSourceCoordinate) {
    constexpr std::array<unsigned, 6> COLUMNS{0, 1, 1, 2, 2, 2};
    constexpr std::array<unsigned, 8> ROWS{0, 1, 1, 2, 2, 3, 3, 3};
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        Image source = patterned_image(Vec2U(3, 4), format);
        for (auto scale : {Vec2F(0, 2), Vec2F(2, 0), Vec2F(0, 0)}) {
            auto actual = scale_nearest(source, scale);
            ASSERT_TRUE(actual);
            ASSERT_EQ(actual->size(), Vec2U(scale[0] == 0 ? 1 : 6, scale[1] == 0 ? 1 : 8));
            EXPECT_EQ(actual->pixel_format(), format);
            for (unsigned y = 0; y < actual->height(); ++y) {
                for (unsigned x = 0; x < actual->width(); ++x) {
                    auto pixel = actual->get(x, y);
                    auto expected =
                        source.get(scale[0] == 0 ? 0 : COLUMNS[x], scale[1] == 0 ? 0 : ROWS[y]);
                    ASSERT_TRUE(pixel);
                    ASSERT_TRUE(expected);
                    EXPECT_EQ(*pixel, *expected);
                }
            }
        }
    }
}

TEST(ImageScalingTest, NearestFloatFormatsRetainLegacyByteSetterBehavior) {
    for (auto format : {PixelFormat::RGB_F, PixelFormat::RGBA_F}) {
        Image source(3, 2, format);
        constexpr std::array<float, 4> PIXEL{0.125f, 0.25f, 0.75f, 0.5f};
        for (std::size_t offset = 0; offset < source.span().size();
             offset += source.bytes_per_pixel())
            std::memcpy(source.span().data() + offset, PIXEL.data(), source.bytes_per_pixel());
        for (auto scale : {Vec2F(1, 1), Vec2F(2, 1.5f), Vec2F(0.5f, 0.75f)}) {
            auto expected = scalar_nearest(source, scale);
            auto actual = scale_nearest(source, scale);
            ASSERT_TRUE(expected);
            ASSERT_TRUE(actual);
            expect_same_image(*actual, *expected);
            // Image::set(Vec4B) currently leaves float storage zeroed; copying the
            // raw float pixels here would silently introduce different semantics.
            EXPECT_TRUE(std::all_of(actual->span().begin(), actual->span().end(),
                                    [](auto byte) { return byte == 0; }));
        }
    }
}

TEST(ImageScalingTest, CroppedScalesMatchFullScaleThenSubImageAcrossByteFormats) {
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        for (auto size : {Vec2U(1, 1), Vec2U(1, 7), Vec2U(7, 1), Vec2U(2, 3), Vec2U(27, 27)}) {
            auto source = patterned_image(size, format);
            for (auto scale :
                 {Vec2F(1, 1), Vec2F(2, 2), Vec2F(0.5f, 0.75f), Vec2F(1.5f, 2.5f),
                  Vec2F(0.15384616f, 0.15384616f), Vec2F(2.0f / 3.0f, 1.125f), Vec2F(0.01f, 3)})
                expect_cropped_matches_full(source, scale);
        }
    }
}

TEST(ImageScalingTest, CroppedNearestRetainsAbsoluteDivisionHalfBoundary) {
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        auto source = patterned_image(Vec2U(27, 27), format);
        auto scale = Vec2F(0.15384616f, 0.15384616f);
        auto full = scale_nearest(source, scale);
        ASSERT_TRUE(full);
        RectI window(Vec2I(2, 2), Vec2I(4, 4));
        auto cropped = scale_nearest_cropped(source, scale, window);
        auto expected = full->sub_image(Vec2U(2, 2), Vec2U(2, 2));
        ASSERT_TRUE(cropped);
        ASSERT_TRUE(expected);
        expect_same_image(*cropped, *expected);
        auto selected = source.get(19, 19);
        auto pixel = cropped->get(1, 1);
        ASSERT_TRUE(selected);
        ASSERT_TRUE(pixel);
        EXPECT_EQ(*pixel, *selected);
    }
}

TEST(ImageScalingTest, CroppedScalesRetainEmptyZeroAndFloatBehavior) {
    for (auto format : {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32,
                        PixelFormat::BGRA32, PixelFormat::RGB_F, PixelFormat::RGBA_F}) {
        for (auto size : {Vec2U(0, 0), Vec2U(0, 3), Vec2U(4, 0), Vec2U(3, 2)}) {
            Image source(size, format);
            if (source.bytes_per_pixel() > 4) {
                constexpr std::array<float, 4> PIXEL{0.125f, 0.25f, 0.75f, 0.5f};
                for (std::size_t offset = 0; offset < source.span().size();
                     offset += source.bytes_per_pixel())
                    std::memcpy(source.span().data() + offset, PIXEL.data(),
                                source.bytes_per_pixel());
            } else {
                source = patterned_image(size, format);
            }
            for (auto scale : {Vec2F(1, 1), Vec2F(2, 1.5f), Vec2F(0.5f, 0.75f), Vec2F(0, 2),
                               Vec2F(2, 0), Vec2F(0, 0)})
                expect_cropped_matches_full(source, scale);
        }
    }
}

TEST(ImageScalingTest, CroppedBilinearPreservesUnpremultipliedAlphaAndHiddenRgb) {
    for (auto format : {PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        Image source(2, 1, format);
        ASSERT_TRUE(source.set_rgb(0, 0, Vec4B(255, 0, 0, 0)));
        ASSERT_TRUE(source.set_rgb(1, 0, Vec4B(0, 0, 255, 255)));
        auto full = scale_bilinear(source, Vec2F(2, 1));
        auto cropped = scale_bilinear_cropped(source, Vec2F(2, 1), RectI(Vec2I(), Vec2I(2, 1)));
        ASSERT_TRUE(full);
        ASSERT_TRUE(cropped);
        auto expected = full->sub_image(Vec2U(), Vec2U(2, 1));
        ASSERT_TRUE(expected);
        expect_same_image(*cropped, *expected);
        auto hidden = cropped->get_rgb(0, 0);
        auto interpolated = cropped->get_rgb(1, 0);
        ASSERT_TRUE(hidden);
        ASSERT_TRUE(interpolated);
        EXPECT_EQ(*hidden, Vec4B(255, 0, 0, 0));
        EXPECT_EQ(*interpolated, Vec4B(127, 0, 127, 127));
    }
}

TEST(ImageScalingTest, BilinearCombinesBothRationalWeightsBeforeTruncating) {
    Image source(2, 2);
    source.set32(0, 0, Vec4B(30, 255, 10, 0));
    source.set32(1, 0, Vec4B(60, 0, 10, 0));
    source.set32(0, 1, Vec4B(90, 255, 10, 0));
    source.set32(1, 1, Vec4B(105, 0, 9, 255));
    auto scaled = scale_bilinear(source, Vec2F(1.5f, 1.25f));
    ASSERT_TRUE(scaled);
    EXPECT_EQ(scaled->size(), Vec2U(3, 3));
    // At (1,1), source coordinates are (2/3, 4/5), so channel sums
    // with weights (1,2,4,8)/15 are (1350,1275,142,2040)/15.
    auto expected = Vec4B(90, 85, 9, 136);
    EXPECT_EQ(scaled->get32(1, 1), expected);
    EXPECT_EQ(scaled->get32(2, 2), Vec4B(105, 0, 9, 255));
}

TEST(ImageScalingTest, DirectiveBilinearCropUsesTheSameSamplesAsFullScale) {
    auto source = patterned_image(Vec2U(7, 5), PixelFormat::RGBA32);
    DirectivesGroup full(String("?scalebilinear=1.5;1.25"));
    auto scaled = full.apply_new_image(source);
    ASSERT_TRUE(scaled);
    DirectivesGroup fused(String("?scalebilinear=1.5;1.25?crop=1;1;9;5"));
    auto cropped = fused.apply_new_image(source);
    auto expected = scaled->sub_image(Vec2U(1, 1), Vec2U(8, 4));
    ASSERT_TRUE(cropped);
    ASSERT_TRUE(expected);
    expect_same_image(*cropped, *expected);
}

TEST(ImageScalingTest, BicubicRetainsShiftedTapsSignedOvershootAndChannelIndependence) {
    Image source(4, 4, PixelFormat::BGRA32);
    constexpr std::array<std::uint8_t, 4> OVERSHOOT{255, 0, 0, 255};
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 4; ++x)
            source.set32(x, y,
                         Vec4B(OVERSHOOT[x], 255 - OVERSHOOT[x], 5 + 10 * x + 20 * y + 4 * x * y,
                               OVERSHOOT[y]));

    auto scaled = scale_bicubic(source, Vec2F(2, 2));
    ASSERT_TRUE(scaled);
    ASSERT_EQ(scaled->size(), Vec2U(8, 8));
    EXPECT_EQ(scaled->pixel_format(), PixelFormat::BGRA32);
    // Phase zero selects the second tap. Phase 1/2 uses (-1,9,9,-1)/16
    // per axis, giving raw values -31.875, 286.875, 59 and -31.875.
    EXPECT_EQ(scaled->get32(0, 0), Vec4B(0, 255, 39, 0));
    EXPECT_EQ(scaled->get32(1, 1), Vec4B(0, 255, 59, 0));
    EXPECT_EQ(scaled->get32(7, 7), source.get32(3, 3));
}

TEST(ImageScalingTest, CroppedSamplingResolvesAdjacentPositionsAboveBinary32Range) {
    Image source(3, 1, PixelFormat::BGRA32);
    source.set32(0, 0, Vec4B(255, 51, 0, 0));
    source.set32(1, 0, Vec4B(100, 50, 10, 100));
    source.set32(2, 0, Vec4B(99, 1, 11, 255));
    constexpr int FACTOR = 100000000;
    Vec2F scale(FACTOR, 1);
    RectI nearestWindow(FACTOR / 2 - 1, 0, FACTOR / 2 + 2, 1);
    auto nearest = scale_nearest_cropped(source, scale, nearestWindow);
    ASSERT_TRUE(nearest);
    ASSERT_EQ(nearest->size(), Vec2U(3, 1));
    EXPECT_EQ(nearest->get32(0, 0), source.get32(0, 0));
    EXPECT_EQ(nearest->get32(1, 0), source.get32(1, 0));
    EXPECT_EQ(nearest->get32(2, 0), source.get32(1, 0));

    RectI linearWindow(FACTOR - 1, 0, FACTOR + 2, 1);
    auto linear = scale_bilinear_cropped(source, scale, linearWindow);
    ASSERT_TRUE(linear);
    ASSERT_EQ(linear->size(), Vec2U(3, 1));
    // The outer samples differ from index 1 by exactly 1/factor, so
    // every decreasing channel drops by a byte only on the right.
    EXPECT_EQ(linear->get32(0, 0), Vec4B(100, 50, 9, 99));
    EXPECT_EQ(linear->get32(1, 0), Vec4B(100, 50, 10, 100));
    EXPECT_EQ(linear->get32(2, 0), Vec4B(99, 49, 10, 100));
}

TEST(ImageScalingTest, CroppedScaleComputesSmallWindowOfLargeOutput) {
    auto source = patterned_image(Vec2U(2, 2), PixelFormat::RGBA32);
    auto scale = Vec2F(256, 256);
    RectI window(Vec2I(101, 222), Vec2I(225, 227));
    for (bool nearest : {true, false}) {
        auto full = nearest ? scale_nearest(source, scale) : scale_bilinear(source, scale);
        auto cropped = nearest ? scale_nearest_cropped(source, scale, window)
                               : scale_bilinear_cropped(source, scale, window);
        ASSERT_TRUE(full);
        ASSERT_TRUE(cropped);
        auto expected = full->sub_image(Vec2U(window.min()), Vec2U(window.size()));
        ASSERT_TRUE(expected);
        expect_same_image(*cropped, *expected);
    }

    // The hypothetical full image here would occupy 160 petabytes. The cropped
    // APIs must allocate only the requested pixels (and nearest's window columns).
    source = Image::filled(Vec2U(2, 2), Vec4B(73, 129, 211, 0));
    scale = Vec2F(100000000, 100000000);
    window = RectI(Vec2I(100000000, 100000000), Vec2I(100000002, 100000003));
    ASSERT_TRUE(scaled_crop_fits(source, scale, window));
    for (bool nearest : {true, false}) {
        auto cropped = nearest ? scale_nearest_cropped(source, scale, window)
                               : scale_bilinear_cropped(source, scale, window);
        ASSERT_TRUE(cropped);
        expect_same_image(*cropped, Image::filled(Vec2U(2, 3), Vec4B(73, 129, 211, 0)));
    }
}

TEST(ImageScalingTest, ScaledCropFitsRejectsInvalidBoundsWithoutOverflow) {
    Image source(2, 3);
    for (auto window : {RectI(Vec2I(-1, 0), Vec2I(1, 1)), RectI(Vec2I(0, -1), Vec2I(1, 1)),
                        RectI(Vec2I(2, 2), Vec2I(1, 3)), RectI(Vec2I(), Vec2I(5, 6)),
                        RectI(Vec2I(), Vec2I(4, 7)), RectI(Vec2I(5, 0), Vec2I(5, 0)),
                        RectI(Vec2I(std::numeric_limits<int>::min(), 0),
                              Vec2I(std::numeric_limits<int>::max(), 1)),
                        RectI(Vec2I(std::numeric_limits<int>::max() - 1, 0),
                              Vec2I(std::numeric_limits<int>::max(), 1))}) {
        EXPECT_FALSE(scaled_crop_fits(source, Vec2F(2, 2), window));
        EXPECT_FALSE(scale_nearest_cropped(source, Vec2F(2, 2), window));
        EXPECT_FALSE(scale_bilinear_cropped(source, Vec2F(2, 2), window));
    }
    EXPECT_TRUE(scaled_crop_fits(source, Vec2F(2, 2), RectI(Vec2I(4, 6), Vec2I(4, 6))));
    EXPECT_TRUE(scaled_crop_fits(source, Vec2F(0, 0), RectI(Vec2I(), Vec2I(1, 1))));
    // No signed narrowing of a valid scaled size above INT_MAX.
    EXPECT_TRUE(scaled_crop_fits(source, Vec2F(1500000000, 1),
                                 RectI(Vec2I(std::numeric_limits<int>::max() - 1, 0),
                                       Vec2I(std::numeric_limits<int>::max(), 1))));
    for (auto scale : {Vec2F(-1, 1), Vec2F(1, -1), Vec2F(std::bit_cast<float>(0x7f800000u), 1),
                       Vec2F(1, std::bit_cast<float>(0x7fc00000u)), Vec2F(2147483648.0f, 1),
                       Vec2F(std::numeric_limits<float>::max(), 1)}) {
        EXPECT_FALSE(scaled_crop_fits(source, scale, RectI(Vec2I(), Vec2I(1, 1))));
        EXPECT_FALSE(scale_nearest_cropped(source, scale, RectI(Vec2I(), Vec2I(1, 1))));
        EXPECT_FALSE(scale_bilinear_cropped(source, scale, RectI(Vec2I(), Vec2I(1, 1))));
    }
}
