import std;
import star.image_processing;
import star.image;
import star.color;
import star.vector;
import star.string;
import star.string_view;
import star.list;
import star.map;
import star.format;
import star.rect;

#include "gtest/gtest.h"

using namespace Star;

namespace {
struct InjectedOperationFailureTag {
    static constexpr std::string_view name() {
        return "InjectedOperationFailure";
    }
};
using InjectedOperationFailure = StarError<InjectedOperationFailureTag, StarException>;

struct InjectedReferenceFailureTag {
    static constexpr std::string_view name() {
        return "InjectedReferenceFailure";
    }
};
using InjectedReferenceFailure = StarError<InjectedReferenceFailureTag, StarException>;

Vec4B scalar_hsv(Vec4B pixel, ImageOperation const& operation) {
    if (pixel[3] == 0)
        return pixel;
    double r = pixel[0], g = pixel[1], b = pixel[2];
    double lo = std::min({r, g, b}), hi = std::max({r, g, b}), delta = hi - lo;
    double h = 0.0, s = hi == 0.0 ? 0.0 : delta / hi, v = hi;
    if (auto brightness = std::get_if<BrightnessMultiplyImageOperation>(&operation)) {
        double factor = std::max(0.0, double(brightness->brightnessMultiply));
        for (unsigned channel = 0; channel != 3; ++channel) {
            if (hi * factor > 255.0) {
                unsigned maxByte = static_cast<unsigned>(hi);
                pixel[channel] = (510 * pixel[channel] + maxByte) / (2 * maxByte);
            } else {
                pixel[channel] = std::round(pixel[channel] * factor);
            }
        }
        return pixel;
    }
    if (delta != 0.0) {
        if (hi == r)
            h = (g - b) / delta;
        else if (hi == g)
            h = 2.0 + (b - r) / delta;
        else
            h = 4.0 + (r - g) / delta;
    }
    if (auto shift = std::get_if<HueShiftImageOperation>(&operation))
        h += 6.0 * shift->hueShiftAmount;
    else if (auto shift = std::get_if<SaturationShiftImageOperation>(&operation))
        s = std::clamp(s + shift->saturationShiftAmount, 0.0, 1.0);
    h -= 6.0 * std::floor(h / 6.0);
    auto channel = [&](unsigned offset) {
        double k = std::fmod(h + offset, 6.0);
        return static_cast<std::uint8_t>(
            std::round(v * (1.0 - s * std::max(0.0, std::min({k, 4.0 - k, 1.0})))));
    };
    return Vec4B(channel(5), channel(3), channel(1), pixel[3]);
}

void expect_pixels(Image const& actual, Image const& expected) {
    EXPECT_EQ(actual.size(), expected.size());
    EXPECT_EQ(actual.pixel_format(), expected.pixel_format());
    if (actual.size() != expected.size() || actual.pixel_format() != expected.pixel_format())
        return;
    if (std::ranges::equal(actual.span(), expected.span()))
        return;
    ADD_FAILURE() << "image bytes differ";
    auto bytesPerPixel = actual.bytes_per_pixel();
    auto rowBytes = actual.width() * bytesPerPixel;
    for (size_t offset = 0; offset < actual.span().size(); ++offset) {
        EXPECT_EQ(actual.span()[offset], expected.span()[offset])
            << "pixel " << offset % rowBytes / bytesPerPixel << "," << offset / rowBytes
            << " channel byte " << offset % bytesPerPixel;
    }
}

std::expected<void, StarException> sequential_operations(List<ImageOperation> const& operations,
                                                         Image& image,
                                                         ImageReferenceCallback callback = {}) {
    for (auto const& operation : operations) {
        auto processed = process_image_operation(operation, image, callback);
        if (!processed)
            return std::unexpected(std::move(processed.error()));
    }
    return {};
}

void expect_optimized_operations(List<ImageOperation> const& operations, Image const& original,
                                 ImageReferenceCallback callback = {}) {
    Image expected = original;
    auto sequential = sequential_operations(operations, expected, callback);
    std::vector<std::reference_wrapper<ImageOperation const>> references;
    for (auto const& operation : operations)
        references.push_back(std::cref(operation));
    Image actual = original;
    auto optimized =
        process_image_operations(std::span<std::reference_wrapper<ImageOperation const> const>(
                                     references),
                                 actual, callback);
    EXPECT_EQ(bool(optimized), bool(sequential));
    if (bool(optimized) != bool(sequential))
        return;
    if (!sequential) {
        EXPECT_TRUE(sequential.error().is<ImageException>() ||
                    sequential.error().is<ImageOperationException>() ||
                    sequential.error().is<InjectedOperationFailure>() ||
                    sequential.error().is<InjectedReferenceFailure>());
        EXPECT_EQ(optimized.error().is<ImageException>(), sequential.error().is<ImageException>());
        EXPECT_EQ(optimized.error().is<ImageOperationException>(),
                  sequential.error().is<ImageOperationException>());
        EXPECT_EQ(optimized.error().is<InjectedOperationFailure>(),
                  sequential.error().is<InjectedOperationFailure>());
        EXPECT_EQ(optimized.error().is<InjectedReferenceFailure>(),
                  sequential.error().is<InjectedReferenceFailure>());
    }
    expect_pixels(actual, expected);
}
}  // namespace

TEST(ImageProcessingTest, HsvRepeatedColorsCollisionsAndHiddenRgb) {
    // More than 256 distinct opaque colors force collisions in the recent cache.
    // Replay them in reverse and in runs, including equal RGB with different alpha.
    for (auto format : {PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        Image original(1208, 1, format);
        for (unsigned x = 0; x < original.width(); ++x) {
            unsigned n = x < 604 ? x / 2 : (1207 - x) / 2;
            Vec4B pixel(n % 256, 37 + n / 256, 173, n % 3 == 0 ? 61 : 255);
            if (n == 0)
                pixel = Vec4B(91, 47, 213, 0);
            ASSERT_TRUE(original.set(x, 0, pixel));
        }
        for (ImageOperation operation : {ImageOperation(HueShiftImageOperation{0.173f}),
                                         ImageOperation(HueShiftImageOperation{-1.0f}),
                                         ImageOperation(SaturationShiftImageOperation{-0.31f}),
                                         ImageOperation(BrightnessMultiplyImageOperation{1.37f})}) {
            Image expected = original;
            expected.for_each_pixel(
                [&](unsigned, unsigned, Vec4B& pixel) { pixel = scalar_hsv(pixel, operation); });
            Image actual = original;
            ASSERT_TRUE(process_image_operation(operation, actual));
            expect_pixels(actual, expected);
            EXPECT_EQ(actual.get32(0, 0), Vec4B(91, 47, 213, 0));
        }
    }
}

TEST(ImageProcessingTest, ExactHsvIdentitiesKeepBytesAfterFormatConversion) {
    // These fixed outputs deliberately specify the new identity semantics, not
    // an assertion that the former floating-point HSV round trip was lossless.
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        for (auto directive : {"hueshift=0", "hueshift=-0", "saturation=0", "brightness=0"}) {
            Image image(3, 1, format);
            ASSERT_TRUE(image.set(0, 0, Vec4B(17, 91, 203, 127)));
            ASSERT_TRUE(image.set(1, 0, Vec4B(91, 47, 213, 0)));
            ASSERT_TRUE(image.set(2, 0, Vec4B(255, 1, 127, 255)));
            ASSERT_TRUE(process_image_operation(image_operation_from_string(
                                                    StringView(std::string_view(directive))),
                                                image));
            bool was24 = format == PixelFormat::RGB24 || format == PixelFormat::BGR24;
            EXPECT_EQ(image.pixel_format(), format == PixelFormat::BGR24   ? PixelFormat::BGRA32
                                            : format == PixelFormat::RGB24 ? PixelFormat::RGBA32
                                                                           : format);
            EXPECT_EQ(image.get32(0, 0), Vec4B(17, 91, 203, was24 ? 255 : 127));
            EXPECT_EQ(image.get32(1, 0), Vec4B(91, 47, 213, was24 ? 255 : 0));
            EXPECT_EQ(image.get32(2, 0), Vec4B(255, 1, 127, 255));
        }
    }
}

TEST(ImageProcessingTest, ParsedNegativeAndMultipleHueTurnsUseIndependentPixelValues) {
    for (auto format : {PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        for (std::string_view directive : {"hueshift=-90", "hueshift=-450", "hueshift=630"}) {
            Image image(3, 1, format);
            ASSERT_TRUE(image.set(0, 0, Vec4B(255, 0, 0, 127)));
            ASSERT_TRUE(image.set(1, 0, Vec4B(17, 91, 203, 0)));
            ASSERT_TRUE(image.set(2, 0, Vec4B(255, 0, 0, 255)));
            ASSERT_TRUE(
                process_image_operation(image_operation_from_string(StringView(directive)), image));
            EXPECT_EQ(image.get32(0, 0), Vec4B(128, 0, 255, 127));
            EXPECT_EQ(image.get32(1, 0), Vec4B(17, 91, 203, 0));
            EXPECT_EQ(image.get32(2, 0), Vec4B(128, 0, 255, 255));
        }
    }
}

TEST(ImageProcessingTest, HsvDirectivesQuantizeOnceInByteSpace) {
    Image image(2, 1);
    image.set32(0, 0, {101, 77, 1, 61});
    image.set32(1, 0, {127, 127, 127, 129});
    ASSERT_TRUE(process_image_operation(SaturationShiftImageOperation{-0.5f}, image));
    EXPECT_EQ(image.get32(0, 0), Vec4B(101, 89, 52, 61));
    ASSERT_TRUE(process_image_operation(SaturationShiftImageOperation{0.5f}, image));
    EXPECT_EQ(image.get32(1, 0), Vec4B(127, 64, 64, 129));

    image.set32(0, 0, {101, 73, 1, 61});
    image.set32(1, 0, {240, 120, 1, 129});
    ASSERT_TRUE(process_image_operation(BrightnessMultiplyImageOperation{1.5f}, image));
    EXPECT_EQ(image.get32(0, 0), Vec4B(152, 110, 2, 61));
    EXPECT_EQ(image.get32(1, 0), Vec4B(255, 128, 1, 129));
}

TEST(ImageProcessingTest, FadeKeepsLinearLightPrecisionAtByteBoundaries) {
    Image image(1, 1);
    image.set32(0, 0, {0, 3, 11, 73});
    // The normalized output is just enough below 133.5 in the blue channel
    // to distinguish quantization from an intermediate binary32 round-up.
    ASSERT_TRUE(
        process_image_operation(FadeToColorImageOperation(Vec3B(236, 236, 236), 0x1.1dbc22p-2f),
                                image));
    EXPECT_EQ(image.get32(0, 0)[2], 133);
    EXPECT_EQ(image.get32(0, 0)[3], 73);

    image.set32(0, 0, {0, 0, 0, 0});
    ASSERT_TRUE(
        process_image_operation(FadeToColorImageOperation(Vec3B(255, 255, 255), 0.5f), image));
    EXPECT_EQ(image.get32(0, 0), Vec4B(188, 188, 188, 0));
}

TEST(ImageProcessingTest, FadeClampsZeroWithoutSwallowingSmallPositiveWeight) {
    for (float amount : {-1.0f, -0.0f, 0.0f, 0x1p-12f}) {
        Image image = Image::filled({1, 1}, {0, 0, 0, 73});
        FadeToColorImageOperation fade(Vec3B(255, 255, 255), amount);
        EXPECT_EQ(fade.amount, amount);
        ASSERT_TRUE(process_image_operation(fade, image));
        auto channel = amount > 0.0f ? 1 : 0;
        EXPECT_EQ(image.get32(0, 0), Vec4B(channel, channel, channel, 73));
    }
}

TEST(ImageProcessingTest, BorderGradientAndCoverageUseExactByteFractions) {
    Image image = Image::filled({1, 1}, {89, 123, 215, 85});
    BorderImageOperation border{2, Vec4B(89, 123, 215, 153), Vec4B(2, 186, 11, 3), false, true};
    ASSERT_TRUE(process_image_operation(border, image));
    EXPECT_EQ(image.get32(2, 2), Vec4B(89, 123, 215, 187));
    EXPECT_EQ(image.get32(0, 1), Vec4B(31, 165, 79, 53));
    EXPECT_EQ(image.get32(0, 0), border.endColor);

    image = Image::filled({1, 1}, {89, 123, 215, 65});
    border.outlineOnly = true;
    ASSERT_TRUE(process_image_operation(border, image));
    EXPECT_EQ(image.get32(2, 2), Vec4B(89, 123, 215, 96));
}

TEST(ImageProcessingTest, ReplaceThresholdRunsTransparentKeysAndSingleStepChains) {
    Vec4B a(19, 37, 83, 255), b(71, 43, 5, 255), c(11, 113, 79, 127);
    Vec4B transparent(91, 47, 213, 0), hidden(1, 2, 3, 0);
    for (unsigned extraKeys : {0u, 200u}) {
        ColorReplaceImageOperation operation;
        operation.colorReplaceMap[a] = b;
        operation.colorReplaceMap[b] = c;
        operation.colorReplaceMap[transparent] = hidden;
        operation.colorReplaceMap[Vec4B(0, 0, 0, 0)] = hidden;
        for (unsigned i = 0; i < extraKeys; ++i)
            operation.colorReplaceMap[Vec4B(i, 231, 17, 255)] = Vec4B(3, i, 71, 61);
        for (unsigned width : {0u, 1023u, 1024u, 2049u}) {
            for (auto format : {PixelFormat::RGBA32, PixelFormat::BGRA32, PixelFormat::RGB24,
                                PixelFormat::BGR24}) {
                Image image(width, 1, format);
                std::array palette{Vec4B(0, 0, 0, 0),
                                   a,
                                   b,
                                   transparent,
                                   Vec4B(29, 31, 97, 255),
                                   c,
                                   Vec4B(17, 231, 17, 255)};
                for (unsigned x = 0; x < width; ++x)
                    ASSERT_TRUE(image.set(x, 0, palette[(x / 7) % palette.size()]));
                Image expected = image.convert(format == PixelFormat::BGR24   ? PixelFormat::BGRA32
                                               : format == PixelFormat::RGB24 ? PixelFormat::RGBA32
                                                                              : format);
                expected.for_each_pixel([&](unsigned, unsigned, Vec4B& pixel) {
                    if (auto replacement = operation.colorReplaceMap.maybe(pixel))
                        pixel = *replacement;
                });
                ASSERT_TRUE(process_image_operation(operation, image));
                expect_pixels(image, expected);
            }
        }
    }
    Image image = Image::filled(Vec2U(1024, 1), transparent);
    Image expected = image;
    ASSERT_TRUE(process_image_operation(ColorReplaceImageOperation{}, image));
    expect_pixels(image, expected);
}

TEST(ImageProcessingTest, BlendMatchesOrderedFourChannelScalarSemantics) {
    Image first = Image::filled(Vec2U(2, 3), Vec4B(61, 137, 203, 79), PixelFormat::BGRA32);
    Image second = Image::filled(Vec2U(4, 1), Vec4B(173, 29, 89, 151), PixelFormat::RGB24);
    Image empty;
    std::array<std::reference_wrapper<Image const>, 3> references{std::cref(first),
                                                                  std::cref(second),
                                                                  std::cref(empty)};
    for (auto mode : {BlendImageOperation::Multiply, BlendImageOperation::Screen}) {
        for (auto offset :
             {Vec2I(0, 0), Vec2I(-1, -2), Vec2I(1, 1), Vec2I(9, -9),
              Vec2I(std::numeric_limits<int>::min(), 0), Vec2I(0, std::numeric_limits<int>::min()),
              Vec2I(std::numeric_limits<int>::max(), 0),
              Vec2I(std::numeric_limits<int>::max(), std::numeric_limits<int>::max())}) {
            for (auto format : {PixelFormat::RGBA32, PixelFormat::BGRA32, PixelFormat::RGB24,
                                PixelFormat::BGR24}) {
                Image actual = Image::filled(Vec2U(5, 4), Vec4B(97, 181, 43, 113), format);
                ASSERT_TRUE(actual.set(1, 1, Vec4B(91, 47, 213, 0)));
                Image expected = actual.convert(format == PixelFormat::BGR24   ? PixelFormat::BGRA32
                                                : format == PixelFormat::RGB24 ? PixelFormat::RGBA32
                                                                               : format);
                // Full-image scalar oracle: no bounding-box or cache implementation.
                for (unsigned y = 0; y < expected.height(); ++y) {
                    for (unsigned x = 0; x < expected.width(); ++x) {
                        Vec4B result = expected.get32(x, y);
                        for (unsigned channel = 0; channel < 4; ++channel) {
                            bool screen = mode == BlendImageOperation::Screen;
                            std::uint64_t numerator =
                                screen ? 255 - result[channel] : result[channel];
                            std::uint64_t denominator = 1;
                            for (auto referenceWrapper : references) {
                                auto const& reference = referenceWrapper.get();
                                std::int64_t px = std::int64_t(x) + offset[0],
                                             py = std::int64_t(y) + offset[1];
                                if (px < 0 || py < 0 || px >= reference.width() ||
                                    py >= reference.height())
                                    continue;
                                auto pixel = reference.get(Vec2U(px, py));
                                ASSERT_TRUE(pixel);
                                numerator *= screen ? 255 - (*pixel)[channel] : (*pixel)[channel];
                                denominator *= 255;
                            }
                            result[channel] =
                                (screen ? 255 * denominator - numerator : numerator) / denominator;
                        }
                        expected.set32(x, y, result);
                    }
                }
                unsigned calls = 0;
                BlendImageOperation operation{mode, {"first", "second", "empty"}, offset};
                ASSERT_TRUE(
                    process_image_operation(operation, actual,
                                            [&](String const& name)
                                                -> std::expected<
                                                    std::optional<
                                                        std::reference_wrapper<Image const>>,
                                                    StarException> {
                                                EXPECT_EQ(name.utf8(),
                                                          std::string_view(calls == 0   ? "first"
                                                                           : calls == 1 ? "second"
                                                                                        : "empty"));
                                                return references[calls++];
                                            }));
                EXPECT_EQ(calls, 3u);
                expect_pixels(actual, expected);
            }
        }
    }
}

TEST(ImageProcessingTest, BlendHandlesIntegralResultsAndPositiveScreenResiduals) {
    Image reference = Image::filled({1, 1}, {17, 254, 0, 255});
    auto lookup = [&](String const&)
        -> std::expected<std::optional<std::reference_wrapper<Image const>>, StarException> {
        return std::cref(reference);
    };
    Image image = Image::filled({1, 1}, {15, 127, 255, 37});
    ASSERT_TRUE(
        process_image_operation(BlendImageOperation{BlendImageOperation::Multiply, {"ref"}, {}},
                                image, lookup));
    EXPECT_EQ(image.get32(0, 0), Vec4B(1, 126, 0, 37));
    image.set32(0, 0, {240, 127, 0, 37});
    reference.set32(0, 0, {238, 0, 255, 0});
    ASSERT_TRUE(
        process_image_operation(BlendImageOperation{BlendImageOperation::Screen, {"ref"}, {}},
                                image, lookup));
    EXPECT_EQ(image.get32(0, 0), Vec4B(254, 127, 255, 37));

    BlendImageOperation operation{BlendImageOperation::Screen, {}, {}};
    for (unsigned i = 0; i < 256; ++i)
        operation.blendImages.emplace_back("ref");
    reference.set32(0, 0, {254, 0, 255, 254});
    image.set32(0, 0, {0, 127, 0, 0});
    ASSERT_TRUE(process_image_operation(operation, image, lookup));
    EXPECT_EQ(image.get32(0, 0), Vec4B(254, 127, 255, 254));
}

TEST(ImageProcessingTest, BlendErrorsPrecedeOverlapAndRetainReferenceOrder) {
    Image image = Image::filled(Vec2U(1, 1), Vec4B(7, 19, 31, 0), PixelFormat::BGR24);
    BlendImageOperation operation{BlendImageOperation::Multiply,
                                  {"missing", "later"},
                                  Vec2I(std::numeric_limits<int>::min(),
                                        std::numeric_limits<int>::max())};
    auto absentCallback = process_image_operation(operation, image);
    ASSERT_FALSE(absentCallback);
    EXPECT_NE(std::string_view(absentCallback.error().what()).find("Missing image ref callback"),
              std::string_view::npos);
    EXPECT_EQ(image.pixel_format(), PixelFormat::BGRA32);
    unsigned calls = 0;
    auto missing =
        process_image_operation(operation, image,
                                [&](String const& name)
                                    -> std::expected<
                                        std::optional<std::reference_wrapper<Image const>>,
                                        StarException> {
                                    ++calls;
                                    EXPECT_EQ(name, "missing");
                                    return std::nullopt;
                                });
    ASSERT_FALSE(missing);
    EXPECT_EQ(calls, 1u);
    EXPECT_NE(std::string_view(missing.error().what()).find("Missing blend image 'missing'"),
              std::string_view::npos);
    calls = 0;
    auto failed =
        process_image_operation(operation, image,
                                [&](String const&)
                                    -> std::expected<
                                        std::optional<std::reference_wrapper<Image const>>,
                                        StarException> {
                                    ++calls;
                                    return std::unexpected(
                                        ImageOperationException("reference failure"));
                                });
    ASSERT_FALSE(failed);
    EXPECT_EQ(calls, 1u);
    EXPECT_NE(std::string_view(failed.error().what()).find("reference failure"),
              std::string_view::npos);
    calls = 0;
    Image unchanged = image;
    auto laterFailure =
        process_image_operation(operation, image,
                                [&](String const& name)
                                    -> std::expected<
                                        std::optional<std::reference_wrapper<Image const>>,
                                        StarException> {
                                    ++calls;
                                    if (name == "missing")
                                        return std::cref(unchanged);
                                    EXPECT_EQ(name, "later");
                                    return std::unexpected(
                                        ImageOperationException("later reference failure"));
                                });
    ASSERT_FALSE(laterFailure);
    EXPECT_EQ(calls, 2u);
    EXPECT_NE(std::string_view(laterFailure.error().what()).find("later reference failure"),
              std::string_view::npos);
    expect_pixels(image, unchanged);
    operation.blendImages.clear();
    Image before = image;
    ASSERT_TRUE(process_image_operation(operation, image));
    expect_pixels(image, before);
    Image invalid(1, 1, PixelFormat::RGB24);
    auto malformed =
        process_image_operation(ErrorImageOperation{ImageOperationException("invalid directive")},
                                invalid);
    ASSERT_FALSE(malformed);
    EXPECT_EQ(invalid.pixel_format(), PixelFormat::RGB24);
}

TEST(ImageProcessingTest, OptimizedDeterministicColorScaleCropChainsMatchSequential) {
    std::uint32_t state = 0x57a12b9u;
    auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return state;
    };
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        for (unsigned trial = 0; trial < 24; ++trial) {
            SCOPED_TRACE(trial);
            Image original(7, 5, format);
            for (unsigned y = 0; y < original.height(); ++y) {
                for (unsigned x = 0; x < original.width(); ++x) {
                    auto value = next();
                    ASSERT_TRUE(original.set(x, y,
                                             Vec4B(value, value >> 8, value >> 16,
                                                   x % 3 ? value >> 24 : 0)));
                }
            }
            ColorReplaceImageOperation replace;
            replace.colorReplaceMap[Vec4B(17, 31, 71, 0)] = Vec4B(61, 19, 13, 0);
            replace.colorReplaceMap[Vec4B(61, 19, 13, 0)] = Vec4B(7, 11, 23, 127);
            List<ImageOperation> colors{HueShiftImageOperation{0.173f},
                                        SaturationShiftImageOperation{-0.31f},
                                        BrightnessMultiplyImageOperation{1.37f},
                                        FadeToColorImageOperation(Vec3B(71, 139, 213), 0.23f),
                                        SetColorImageOperation{Vec3B(17, 31, 71)},
                                        replace,
                                        MultiplyImageOperation{Vec4B(179, 93, 233, 113)}};
            List<ImageOperation> operations;
            for (unsigned k = 0; k < colors.size(); ++k)
                operations.push_back(colors[(k + trial) % colors.size()]);
            operations.push_back(CropImageOperation{RectI(1, 1, 7, 5)});
            operations.push_back(
                ScaleImageOperation{ScaleImageOperation::Nearest, Vec2F(2.7f, 2.0f)});
            for (unsigned k = 0; k < colors.size(); ++k)
                operations.push_back(colors[(k + trial + 3) % colors.size()]);
            operations.push_back(CropImageOperation{RectI(1, 1, 12, 6)});
            operations.push_back(
                ScaleImageOperation{ScaleImageOperation::Bilinear, Vec2F(0.75f, 1.25f)});
            operations.push_back(CropImageOperation{RectI(1, 1, 6, 4)});
            operations.push_back(
                ScanLinesImageOperation{FadeToColorImageOperation(Vec3B(13, 71, 131), 0.3f),
                                        FadeToColorImageOperation(Vec3B(191, 37, 19), 0.6f)});
            operations.push_back(FlipImageOperation{FlipImageOperation::FlipXY});
            expect_optimized_operations(operations, original);
        }
    }
}

TEST(ImageProcessingTest, OptimizedEmptyAndZeroScaleSchedulingKeepsSynthesizedPixels) {
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        for (auto size : {Vec2U(0, 0), Vec2U(0, 3), Vec2U(3, 0), Vec2U(2, 3)}) {
            for (auto scale : {Vec2F(3, 2), Vec2F(0, 2), Vec2F(2, 0), Vec2F(0, 0)}) {
                Image original = Image::filled(size, Vec4B(29, 71, 139, 0), format);
                List<ImageOperation> operations{ScaleImageOperation{ScaleImageOperation::Nearest,
                                                                    scale},
                                                SetColorImageOperation{Vec3B(17, 91, 203)},
                                                MultiplyImageOperation{Vec4B(255, 127, 31, 79)},
                                                CropImageOperation{RectI(0, 0, 1, 1)}};
                expect_optimized_operations(operations, original);
            }
        }
        for (auto crop : {RectI(4, 0, 4, 3), RectI(0, 3, 4, 3), RectI(4, 3, 4, 3)}) {
            Image original = Image::filled(Vec2U(4, 3), Vec4B(91, 47, 213, 0), format);
            expect_optimized_operations({SetColorImageOperation{Vec3B(17, 31, 71)},
                                         CropImageOperation{crop}},
                                        original);
            expect_optimized_operations({ScaleImageOperation{ScaleImageOperation::Nearest,
                                                             Vec2F(1, 1)},
                                         CropImageOperation{crop}},
                                        original);
            expect_optimized_operations({ScaleImageOperation{ScaleImageOperation::Bilinear,
                                                             Vec2F(1, 1)},
                                         CropImageOperation{crop}},
                                        original);
        }
    }
}

TEST(ImageProcessingTest, OptimizedInvalidCropsAndErrorsRetainSequentialPrefixMutations) {
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        Image original = Image::filled(Vec2U(3, 2), Vec4B(91, 47, 213, 0), format);
        for (auto crop : {RectI(0, 0, 100, 2), RectI(4, 0, 5, 1)}) {
            expect_optimized_operations({SetColorImageOperation{Vec3B(17, 31, 71)},
                                         CropImageOperation{crop},
                                         ErrorImageOperation{
                                             InjectedOperationFailure("later parse failure")}},
                                        original);
            expect_optimized_operations({ScaleImageOperation{ScaleImageOperation::Nearest,
                                                             Vec2F(2, 2)},
                                         SetColorImageOperation{Vec3B(17, 31, 71)},
                                         CropImageOperation{crop}},
                                        original);
            expect_optimized_operations({ScaleImageOperation{ScaleImageOperation::Bilinear,
                                                             Vec2F(2, 2)},
                                         CropImageOperation{crop}},
                                        original);
        }
        expect_optimized_operations({ErrorImageOperation{
                                         InjectedOperationFailure("first parse failure")},
                                     SetColorImageOperation{Vec3B(17, 31, 71)}},
                                    original);
        expect_optimized_operations({ScaleImageOperation{ScaleImageOperation::Nearest, Vec2F(2, 2)},
                                     SetColorImageOperation{Vec3B(17, 31, 71)},
                                     CropImageOperation{RectI(1, 1, 4, 3)},
                                     ErrorImageOperation{
                                         InjectedOperationFailure("after fused prefix")}},
                                    original);
        expect_optimized_operations({ScaleImageOperation{ScaleImageOperation::Bicubic, Vec2F(2, 2)},
                                     CropImageOperation{RectI(1, 1, 4, 3)}},
                                    original);
    }
}

TEST(ImageProcessingTest, DirtyReplaceSettledSubsetConsecutiveBlendsAndResetsMatchSequential) {
    Vec4B black(0, 0, 0, 0), red(255, 0, 0, 255), blue(0, 0, 255, 255), green(0, 255, 0, 255);
    ColorReplaceImageOperation settled, subset, expanded, overlap;
    settled.colorReplaceMap[black] = red;
    settled.colorReplaceMap[blue] = red;
    subset.colorReplaceMap[black] = green;
    expanded.colorReplaceMap[black] = green;
    expanded.colorReplaceMap[red] = blue;
    overlap.colorReplaceMap[black] = red;
    overlap.colorReplaceMap[red] =
        blue;  // Not settled: the second replace must still run globally.
    Image zero = Image::filled(Vec2U(3, 2), black);
    Image one = Image::filled(Vec2U(4, 3), Vec4B(255, 255, 255, 255), PixelFormat::BGRA32);
    Image empty;
    auto callback = [&](String const& name)
        -> std::expected<std::optional<std::reference_wrapper<Image const>>, StarException> {
        if (name == "zero")
            return std::cref(zero);
        if (name == "one")
            return std::cref(one);
        return std::cref(empty);
    };
    BlendImageOperation first{BlendImageOperation::Multiply, {"zero", "one"}, Vec2I(-1, -1)};
    BlendImageOperation second{BlendImageOperation::Multiply, {"zero"}, Vec2I(-15, -10)};
    BlendImageOperation outside{BlendImageOperation::Screen, {"one", "empty"}, Vec2I(1000, -1000)};
    for (auto format :
         {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32, PixelFormat::BGRA32}) {
        Image original = Image::filled(Vec2U(64, 40), black, format);
        ASSERT_TRUE(original.set(63, 39, blue));
        for (auto next : {settled, subset, expanded, overlap}) {
            List<ImageOperation> operations{settled,
                                            first,
                                            second,
                                            outside,
                                            next,
                                            first,
                                            next,
                                            MultiplyImageOperation{Vec4B(0, 0, 0, 0)},
                                            first,
                                            settled,
                                            SetColorImageOperation{Vec3B(0, 0, 0)},
                                            first,
                                            settled};
            expect_optimized_operations(operations, original, callback);
        }
        expect_optimized_operations({overlap, first, overlap, overlap}, original, callback);
        expect_optimized_operations({settled, outside, subset, first, subset, outside,
                                     ColorReplaceImageOperation{}},
                                    original, callback);
        // A large dirty rectangle takes the bitmap/run-cache replacement path, too.
        Image wideZero = Image::filled(Vec2U(64, 32), black);
        expect_optimized_operations({settled, first, subset, first, subset}, original,
                                    [&](String const&)
                                        -> std::expected<
                                            std::optional<std::reference_wrapper<Image const>>,
                                            StarException> { return std::cref(wideZero); });
    }
}

TEST(ImageProcessingTest, OptimizerDoesNotResolveReferencesPastEarlierErrors) {
    ColorReplaceImageOperation replace;
    replace.colorReplaceMap[Vec4B(0, 0, 0, 0)] = Vec4B(17, 31, 71, 0);
    Image reference = Image::filled(Vec2U(2, 2), Vec4B(0, 0, 0, 0));
    std::array<List<ImageOperation>, 5>
        chains{List<ImageOperation>{ErrorImageOperation{
                                        InjectedOperationFailure("first parse failure")},
                                    BlendImageOperation{BlendImageOperation::Multiply,
                                                        {"unreachable"},
                                                        Vec2I()}},
               List<ImageOperation>{CropImageOperation{RectI(0, 0, 100, 100)},
                                    BlendImageOperation{BlendImageOperation::Multiply,
                                                        {"unreachable"},
                                                        Vec2I()}},
               List<ImageOperation>{replace,
                                    BlendImageOperation{BlendImageOperation::Multiply,
                                                        {"good"},
                                                        Vec2I()},
                                    BlendImageOperation{BlendImageOperation::Screen,
                                                        {"missing", "unreachable"},
                                                        Vec2I()},
                                    replace,
                                    ErrorImageOperation{
                                        InjectedOperationFailure("later parse failure")}},
               List<ImageOperation>{replace,
                                    BlendImageOperation{BlendImageOperation::Multiply,
                                                        {"good", "failure"},
                                                        Vec2I()},
                                    replace,
                                    BlendImageOperation{BlendImageOperation::Multiply,
                                                        {"unreachable"},
                                                        Vec2I()}},
               List<ImageOperation>{replace,
                                    BlendImageOperation{BlendImageOperation::Multiply,
                                                        {"good"},
                                                        Vec2I()},
                                    ErrorImageOperation{InjectedOperationFailure("between blends")},
                                    BlendImageOperation{BlendImageOperation::Multiply,
                                                        {"unreachable"},
                                                        Vec2I()}}};
    std::array callsAtStop{std::vector<String>{}, std::vector<String>{},
                           std::vector<String>{"good", "missing"},
                           std::vector<String>{"good", "failure"}, std::vector<String>{"good"}};
    for (size_t index = 0; index < chains.size(); ++index) {
        auto const& operations = chains[index];
        std::vector<String> expectedCalls, actualCalls;
        auto callback = [&](std::vector<String>& calls) -> ImageReferenceCallback {
            return [&calls, &reference](String const& name)
                       -> std::expected<std::optional<std::reference_wrapper<Image const>>,
                                        StarException> {
                calls.push_back(name);
                if (name == "good")
                    return std::cref(reference);
                if (name == "failure")
                    return std::unexpected(InjectedReferenceFailure());
                return std::nullopt;
            };
        };
        Image original = Image::filled(Vec2U(4, 3), Vec4B(0, 0, 0, 0), PixelFormat::BGR24);
        Image expected = original, actual = original;
        auto sequential = sequential_operations(operations, expected, callback(expectedCalls));
        std::vector<std::reference_wrapper<ImageOperation const>> references;
        for (auto const& operation : operations)
            references.push_back(std::cref(operation));
        auto optimized =
            process_image_operations(std::span<std::reference_wrapper<ImageOperation const> const>(
                                         references),
                                     actual, callback(actualCalls));
        ASSERT_FALSE(sequential);
        ASSERT_FALSE(optimized);
        EXPECT_EQ(optimized.error().is<InjectedOperationFailure>(), index == 0 || index == 4);
        EXPECT_EQ(optimized.error().is<ImageException>(), index == 1);
        EXPECT_EQ(optimized.error().is<ImageOperationException>(), index == 2);
        EXPECT_EQ(optimized.error().is<InjectedReferenceFailure>(), index == 3);
        EXPECT_EQ(expectedCalls, callsAtStop[index]);
        EXPECT_EQ(actualCalls, callsAtStop[index]);
        expect_pixels(actual, expected);
    }
}

TEST(ImageProcessingTest, OptimizedMissingCallbacksAndFailedDirtyBlendKeepPromotionAndPrefix) {
    ColorReplaceImageOperation replace;
    replace.colorReplaceMap[Vec4B(0, 0, 0, 255)] = Vec4B(17, 31, 71, 113);
    Image original = Image::filled(Vec2U(8, 5), Vec4B(0, 0, 0, 255), PixelFormat::RGB24);
    expect_optimized_operations({BlendImageOperation{BlendImageOperation::Multiply,
                                                     {"missing"},
                                                     Vec2I()},
                                 ErrorImageOperation{
                                     InjectedOperationFailure("later parse failure")}},
                                original);
    expect_optimized_operations({replace,
                                 BlendImageOperation{BlendImageOperation::Screen,
                                                     {"missing"},
                                                     Vec2I()},
                                 replace},
                                original);
    expect_optimized_operations({replace,
                                 AlphaMaskImageOperation{AlphaMaskImageOperation::Additive,
                                                         {"missing"},
                                                         Vec2I()},
                                 replace},
                                original);
    expect_optimized_operations({}, original);
}

TEST(ImageProcessingTest, OptimizedScaleCropPreservesFloatFormatScalarByteSetters) {
    for (auto format : {PixelFormat::RGB_F, PixelFormat::RGBA_F}) {
        Image original(3, 2, format);
        // Nonzero raw storage must not be copied by a byte-pixel nearest fast path.
        std::fill(original.span().begin(), original.span().end(), std::uint8_t(0x3f));
        for (auto mode : {ScaleImageOperation::Nearest, ScaleImageOperation::Bilinear}) {
            expect_optimized_operations({ScaleImageOperation{mode, Vec2F(2, 2)},
                                         CropImageOperation{RectI(1, 1, 4, 3)}},
                                        original);
            expect_optimized_operations({ScaleImageOperation{mode, Vec2F(2, 2)},
                                         CropImageOperation{RectI(0, 0, 20, 20)},
                                         ErrorImageOperation{
                                             InjectedOperationFailure("later error")}},
                                        original);
        }
    }
}

TEST(ImageProcessingTest, DirtyBlendRetainsPerOperationCallbackValueSemantics) {
    ColorReplaceImageOperation replace;
    replace.colorReplaceMap[Vec4B(0, 0, 0, 0)] = Vec4B(17, 31, 71, 0);
    Image reference = Image::filled(Vec2U(2, 2), Vec4B(0, 0, 0, 0));
    ImageReferenceCallback callback = [calls = 0u, &reference](String const& name) mutable
        -> std::expected<std::optional<std::reference_wrapper<Image const>>, StarException> {
        if (name != std::string_view(calls++ == 0 ? "first" : "second"))
            return std::unexpected(
                InjectedReferenceFailure("callback state leaked across operations"));
        return std::cref(reference);
    };
    BlendImageOperation blend{BlendImageOperation::Multiply, {"first", "second"}, Vec2I()};
    List<ImageOperation> operations{replace, blend, replace, blend, blend, replace};
    Image original = Image::filled(Vec2U(8, 5), Vec4B(0, 0, 0, 0));
    ASSERT_NO_FATAL_FAILURE(expect_optimized_operations(operations, original, callback));
    Image expected = original;
    ASSERT_TRUE(sequential_operations(operations, expected, callback));
    auto listed = process_image_operations(operations, original, callback);
    ASSERT_TRUE(listed);
    ASSERT_NO_FATAL_FAILURE(expect_pixels(*listed, expected));
    ASSERT_NO_FATAL_FAILURE(expect_pixels(original, Image::filled(Vec2U(8, 5), Vec4B(0, 0, 0, 0))));
}

TEST(ImageProcessingTest, ListOperationsPreserveInputOnSuccessAndReferenceFailure) {
    Image original = Image::filled(Vec2U(3, 2), Vec4B(91, 47, 213, 0), PixelFormat::BGR24);
    Image before = original;
    List<ImageOperation> operations{SetColorImageOperation{Vec3B(17, 31, 71)},
                                    ScaleImageOperation{ScaleImageOperation::Nearest, Vec2F(2, 2)},
                                    CropImageOperation{RectI(1, 1, 4, 3)}};
    Image expected = original;
    ASSERT_TRUE(sequential_operations(operations, expected));
    auto listed = process_image_operations(operations, original);
    ASSERT_TRUE(listed);
    ASSERT_NO_FATAL_FAILURE(expect_pixels(*listed, expected));
    ASSERT_NO_FATAL_FAILURE(expect_pixels(original, before));

    operations.push_back(
        BlendImageOperation{BlendImageOperation::Multiply, {"failure", "unreachable"}, Vec2I()});
    std::vector<String> calls;
    ImageReferenceCallback callback = [&](String const& name)
        -> std::expected<std::optional<std::reference_wrapper<Image const>>, StarException> {
        calls.push_back(name);
        return std::unexpected(InjectedReferenceFailure());
    };
    expected = original;
    auto sequential = sequential_operations(operations, expected, callback);
    ASSERT_FALSE(sequential);
    EXPECT_TRUE(sequential.error().is<InjectedReferenceFailure>());
    calls.clear();
    auto failed = process_image_operations(operations, original, callback);
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<InjectedReferenceFailure>());
    EXPECT_EQ(calls, (std::vector<String>{"failure"}));
    ASSERT_NO_FATAL_FAILURE(expect_pixels(original, before));
}

TEST(ImageProcessingTest, FadeAndScanLinesCopiesOutliveSourcesAndPreserveEveryChannelByte) {
    for (float amount : {-1.0f, 0.0f, 0.3f, 1.0f, 1.5f}) {
        for (bool scanlines : {false, true}) {
            std::optional<ImageOperation> copied;
            {
                FadeToColorImageOperation first(Vec3B(13, 71, 131), amount);
                FadeToColorImageOperation second(Vec3B(191, 37, 19), 0.6f);
                // Editing the public directive fields must not replace the selected tables.
                first.color = Vec3B(255, 0, 255);
                first.amount = amount <= 0.0f ? 1.0f : 0.0f;
                second.color = Vec3B(0, 255, 0);
                second.amount = 0.0f;
                ImageOperation source = scanlines
                                            ? ImageOperation(ScanLinesImageOperation{first, second})
                                            : ImageOperation(first);
                copied = source;
                source = NullImageOperation{};
            }
            ImageOperation moved = std::move(*copied);
            copied.reset();
            for (auto format : {PixelFormat::RGB24, PixelFormat::BGR24, PixelFormat::RGBA32,
                                PixelFormat::BGRA32}) {
                Image original(256, 4, format);
                for (unsigned y = 0; y < original.height(); ++y)
                    for (unsigned x = 0; x < original.width(); ++x)
                        ASSERT_TRUE(original.set(x, y, Vec4B(x, 255 - x, (x + 73) % 256, x)));
                Image expected =
                    original.convert(format == PixelFormat::BGR24   ? PixelFormat::BGRA32
                                     : format == PixelFormat::RGB24 ? PixelFormat::RGBA32
                                                                    : format);
                // Recompute the original scalar color expression independently of the
                // operation's retained tables, including hidden RGB and both parities.
                expected.for_each_pixel([&](unsigned, unsigned y, Vec4B& pixel) {
                    bool second = scanlines && y % 2 != 0;
                    auto target =
                        Color::rgb(second ? Vec3B(191, 37, 19) : Vec3B(13, 71, 131)).to_linear();
                    float fadeAmount = second ? 0.6f : amount;
                    for (unsigned channel = 0; channel < 3; ++channel) {
                        auto value = pixel[channel];
                        auto result = Color::rgb(Vec3B(value, value, value))
                                          .to_linear()
                                          .mix(target, fadeAmount)
                                          .to_srgb()
                                          .to_rgb();
                        pixel[channel] = result[channel];
                    }
                });
                Image actual = original;
                ASSERT_TRUE(process_image_operation(moved, actual));
                ASSERT_NO_FATAL_FAILURE(expect_pixels(actual, expected));

                // Two operations exercise the composed-table consumer as well.
                List<ImageOperation> operations{moved,
                                                MultiplyImageOperation{Vec4B(255, 127, 31, 79)}};
                expected.for_each_pixel([](unsigned, unsigned, Vec4B& pixel) {
                    Vec4B multiplier(255, 127, 31, 79);
                    for (unsigned channel = 0; channel < 4; ++channel)
                        pixel[channel] = unsigned(pixel[channel]) * multiplier[channel] / 255;
                });
                auto optimized = process_image_operations(operations, original);
                ASSERT_TRUE(optimized);
                ASSERT_NO_FATAL_FAILURE(expect_pixels(*optimized, expected));
            }
        }
    }
}
