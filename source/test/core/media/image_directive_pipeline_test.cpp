import std;
import star.data_stream;
import star.data_stream_devices;
import star.directives;
import star.image_processing;
import star.image;
import star.vector;
import star.rect;
import star.string;
import star.string_view;
import star.format;

#include "gtest/gtest.h"

using namespace Star;

namespace {
struct DirectiveReferenceFailureTag {
    static constexpr std::string_view name() {
        return "DirectiveReferenceFailure";
    }
};
using DirectiveReferenceFailure = StarError<DirectiveReferenceFailureTag, StarException>;

Image directive_source(PixelFormat format = PixelFormat::RGBA32) {
    Image image(7, 5, format);
    for (unsigned y = 0; y < image.height(); ++y)
        for (unsigned x = 0; x < image.width(); ++x)
            EXPECT_TRUE(
                image.set_rgb(x, y, Vec4B(17 + x * 23, 31 + y * 29, 83, (x + y) % 3 ? 191 : 0)));
    return image;
}

void expect_directive_image(Image const& actual, Image const& expected) {
    ASSERT_EQ(actual.size(), expected.size());
    ASSERT_EQ(actual.pixel_format(), expected.pixel_format());
    ASSERT_EQ(actual.span().size(), expected.span().size());
    EXPECT_TRUE(std::equal(actual.span().begin(), actual.span().end(), expected.span().begin()));
}

std::expected<void, StarException> sequential_valid_group(DirectivesGroup const& group,
                                                          Image& image) {
    return group.for_each([&](Directives::Entry const& entry,
                              Directives const& directives) -> std::expected<void, StarException> {
        return process_image_operation(directives.entry_operation(entry), image);
    });
}

struct ReentrantDirectiveReference {
    ReentrantDirectiveReference(DirectivesGroup& group, Image const& mask,
                                std::vector<String>& calls, bool clearOnCopy)
        : group(group),
          mask(mask),
          calls(calls),
          clearOnCopy(clearOnCopy) {}

    ReentrantDirectiveReference(ReentrantDirectiveReference const& other)
        : group(other.group),
          mask(other.mask),
          calls(other.calls),
          clearOnCopy(other.clearOnCopy) {
        if (clearOnCopy)
            group.clear();
    }

    ReentrantDirectiveReference(ReentrantDirectiveReference&&) noexcept = default;

    std::reference_wrapper<Image const> operator()(String const& path) const {
        if (!clearOnCopy)
            group = DirectivesGroup(String("?scale=9"));
        calls.push_back(path);
        return std::cref(mask);
    }

    DirectivesGroup& group;
    Image const& mask;
    std::vector<String>& calls;
    bool clearOnCopy;
};

template <typename Owner>
concept borrowable_directives = requires(Owner&& owner, Directives::Entry const& entry) {
    std::forward<Owner>(owner).entries();
    std::forward<Owner>(owner).operations();
    std::forward<Owner>(owner).entry_string(entry);
    std::forward<Owner>(owner).entry_operation(entry);
    std::forward<Owner>(owner).prefix();
    std::forward<Owner>(owner).maybe_string();
};

template <typename Owner>
concept borrowable_directive_group = requires(Owner&& owner) { std::forward<Owner>(owner).list(); };

static_assert(borrowable_directives<Directives&> && borrowable_directives<Directives const&>);
static_assert(!borrowable_directives<Directives> && !borrowable_directives<Directives const>);
static_assert(borrowable_directive_group<DirectivesGroup&> &&
              borrowable_directive_group<DirectivesGroup const&>);
static_assert(!borrowable_directive_group<DirectivesGroup> &&
              !borrowable_directive_group<DirectivesGroup const>);
}  // namespace

TEST(ImageDirectivePipelineTest, ColorTerminatorDoesNotTruncateFollowingDirectives) {
    using namespace std::literals;
    Image image(1, 1, PixelFormat::RGBA32);
    image.fill(Vec4B(255, 255, 255, 255));
    DirectivesGroup group(String("?multiply=fff\0?replace;fff\0=1234\0"sv));
    ASSERT_TRUE(group.apply_existing_image(image));
    EXPECT_EQ(image.get32(0, 0), Vec4B(17, 34, 51, 68));

    for (auto invalid : {"?multiply=ff\0f"sv, "?multiply=fff\0x"sv, "?multiply=fff\0\0"sv}) {
        DirectivesGroup malformed{String(invalid)};
        EXPECT_FALSE(malformed.apply_existing_image(image));
    }
}

TEST(ImageDirectivePipelineTest, LongOutfitPalettePreservesAllAddressesAndHiddenColors) {
    Image source(256, 256);
    std::string expression = "?replace";
    expression.reserve(expression.size() + 65536 * 18);
    for (unsigned y = 0; y < 256; ++y) {
        for (unsigned x = 0; x < 256; ++x) {
            source.set32(x, y, Vec4B(0, x, y, 255));
            std::format_to(std::back_inserter(expression), ";00{:02x}{:02x}ff={:02x}80{:02x}{:02x}",
                           x, y, y, 255 - x, x);
        }
    }
    DirectivesGroup group{String(std::move(expression))};
    auto outfit = group.apply_new_image(source);
    ASSERT_TRUE(outfit) << outfit.error().what();
    ASSERT_EQ(outfit->size(), source.size());
    for (unsigned y = 0; y < 256; ++y)
        for (unsigned x = 0; x < 256; ++x)
            ASSERT_EQ(outfit->get32(x, y), Vec4B(y, 128, 255 - x, x)) << x << "," << y;
}

TEST(ImageDirectivePipelineTest, LimitsAllocatedWindowsNotVirtualScaleOrSourcePalette) {
    auto source = Image::filled(Vec2U(1, 1), Vec4B(11, 22, 33, 255));
    auto row = DirectivesGroup(String("?scalenearest=16384;1")).apply_new_image(source);
    ASSERT_TRUE(row);
    EXPECT_EQ(row->size(), Vec2U(16384, 1));
    EXPECT_EQ(row->get32(16383, 0), source.get32(0, 0));
    for (std::string_view text : {"?scalenearest=16385;1", "?scale=4097;4096",
                                  "?scalebicubic=3000?crop=0;0;1;1", "?outline=64;ffffff",
                                  "?scale=20000;1?crop=0;0;16385;1"}) {
        auto rejected = DirectivesGroup(String(text)).apply_new_image(source);
        ASSERT_FALSE(rejected) << text;
        EXPECT_TRUE(rejected.error().is<ImageOperationException>()) << text;
    }
    DirectivesGroup cropped(String("?scalenearest=1000000?replace;0b1621=123456"));
    cropped.append(Directives("?crop=50;50;52;53"));
    auto window = cropped.apply_new_image(source);
    ASSERT_TRUE(window) << window.error().what();
    expect_directive_image(*window, Image::filled(Vec2U(2, 3), Vec4B(18, 52, 86, 255)));
    EXPECT_EQ(source.get32(0, 0), Vec4B(11, 22, 33, 255));
}

TEST(ImageDirectivePipelineTest, BudgetSpansGroupsAndPreservesSuccessfulPrefix) {
    auto image = Image::filled(Vec2U(256, 256), Vec4B(10, 20, 30, 255));
    auto tile = Image::filled(Vec2U(1, 1), Vec4B(255, 255, 255, 255));
    // Charge a full reference pass, but place the tiny references out of bounds
    // so that the regression fixture needs no expensive pixel loop.
    std::string blends = "?blendmult=tile";
    for (unsigned i = 1; i < 2048; ++i)
        blends += "+tile";
    blends += ";512;512";
    DirectivesGroup group{String(std::move(blends))};
    group.append(Directives("?setcolor=ff0000?multiply=fff"));
    auto applied = group.apply_existing_image(image, [&](String const&) { return std::cref(tile); });
    ASSERT_FALSE(applied);
    EXPECT_EQ(applied.error().diagnostic_summary()->directiveGroup, 1u);
    EXPECT_EQ(applied.error().diagnostic_summary()->operation, "setcolor");
    EXPECT_EQ(image.get32(0, 0), Vec4B(10, 20, 30, 255));
    ASSERT_TRUE(DirectivesGroup(String("?setcolor=ff0000")).apply_existing_image(image));
    EXPECT_EQ(image.get32(0, 0), Vec4B(255, 0, 0, 255));
}

TEST(ImageDirectivePipelineTest, GeneratedEquipmentCanAddressEveryPixelByItsLegacyColor) {
    // This encoding constructs a 22x22 lookup table from one pixel. The RGB
    // under alpha zero in the border is data, not padding or a visible color.
    DirectivesGroup group(
        String("?crop=0;0;1;1?multiply=0000?replace;0000=4444?border=1;ccc0;0000"
               "?scale=.8;.6?replace;0000=007575;4440=008b75;8881=008b8b;9990=00758b"
               "?scale=1;21.499989?crop=0;0;2;22?scale=21.499989;1?crop=0;0;22;22"));
    Image source = directive_source();
    auto coordinates = group.apply_new_image(source);
    ASSERT_TRUE(coordinates) << coordinates.error().what();
    ASSERT_EQ(coordinates->size(), Vec2U(22, 22));
    for (unsigned y = 0; y < 22; ++y)
        for (unsigned x = 0; x < 22; ++x)
            ASSERT_EQ(coordinates->get32(x, y), Vec4B(0, 117 + y, 117 + x, 255)) << x << "," << y;

    group.append(Directives(
        "?replace;007579=000;008a8a=001?multiply=fff0?replace;0000=151515;0010=6ee7ff37"));
    ASSERT_TRUE(group.apply_existing_image(source));
    EXPECT_EQ(source.get32(4, 0), Vec4B(21, 21, 21, 255));
    EXPECT_EQ(source.get32(21, 21), Vec4B(110, 231, 255, 55));
    EXPECT_EQ(source.get32(0, 0), Vec4B(0, 117, 117, 0));
}

TEST(ImageDirectivePipelineTest, GeneratedFrameSelectorsKeepLegacyGradientAndScreenKeys) {
    Image source(1, 1, PixelFormat::RGBA32);
    source.fill(Vec4B(0, 255, 0, 255));
    DirectivesGroup border(String("?border=2;f00;00f?replace;a90055fe=112233;5400aaff=445566"));
    auto expanded = border.apply_new_image(source);
    ASSERT_TRUE(expanded) << expanded.error().what();
    EXPECT_EQ(expanded->get32(0, 2), Vec4B(17, 34, 51, 255));
    EXPECT_EQ(expanded->get32(0, 1), Vec4B(68, 85, 102, 255));

    Image mask(1, 1, PixelFormat::RGBA32);
    mask.fill(Vec4B(1, 2, 3, 0));
    source.fill(Vec4B(0, 0, 0, 0));
    DirectivesGroup screen(String("?blendscreen=/mask.png?replace;00010200=abcdef"));
    auto selected = screen.apply_new_image(source, [&](String const&) { return std::cref(mask); });
    ASSERT_TRUE(selected) << selected.error().what();
    EXPECT_EQ(selected->get32(0, 0), Vec4B(171, 205, 239, 255));
}

TEST(ImageDirectivePipelineTest, ReferenceApplicationPinsOperationsAcrossCallbackAndCopy) {
    Image mask(1, 1, PixelFormat::RGBA32);
    mask.fill(Vec4B(1, 2, 3, 0));
    for (bool newImage : {false, true}) {
        for (bool clearOnCopy : {false, true}) {
            SCOPED_TRACE(::testing::Message()
                         << "new_image=" << newImage << ", clear_on_copy=" << clearOnCopy);
            Image image(2, 2, PixelFormat::RGBA32);
            image.fill(Vec4B(0, 0, 0, 0));
            DirectivesGroup group(String("?setcolor=000000?crop=0;0;1;1"));
            group.append(Directives("?blendscreen=/mask.png"));
            group.append(Directives("?replace;00010200=abcdef"));
            std::vector<String> calls;
            ImageReferenceCallback callback =
                ReentrantDirectiveReference(group, mask, calls, clearOnCopy);
            if (newImage) {
                auto result = group.apply_new_image(image, std::move(callback));
                ASSERT_TRUE(result) << result.error().what();
                EXPECT_EQ(image.size(), Vec2U(2, 2));
                image = std::move(*result);
            } else {
                auto result = group.apply_existing_image(image, std::move(callback));
                ASSERT_TRUE(result) << result.error().what();
            }
            EXPECT_EQ(calls, (std::vector<String>{"/mask.png"}));
            EXPECT_EQ(group, clearOnCopy ? DirectivesGroup{} : DirectivesGroup(String("?scale=9")));
            ASSERT_EQ(image.size(), Vec2U(1, 1));
            EXPECT_EQ(image.get32(0, 0), Vec4B(171, 205, 239, 255));
        }
    }
}

TEST(ImageDirectivePipelineTest, OptimizationCrossesGroupsWithoutChangingPixelsOrSource) {
    for (auto [format, bilinear] :
         {std::pair{PixelFormat::RGB24, false}, std::pair{PixelFormat::BGR24, true},
          std::pair{PixelFormat::RGBA32, true}, std::pair{PixelFormat::BGRA32, false}}) {
        auto source = directive_source(format);
        Image untouched = source;
        DirectivesGroup group(String("?brightness=17?multiply=f1e3d5a7"));
        group.append(Directives(bilinear ? std::string_view("?scalebilinear=2.5;1.75")
                                         : std::string_view("?scalenearest=2.5;1.75")));
        group.append(Directives("?crop=2;1;13;8"));
        group.append(Directives("?saturation=-12?flipy?setcolor=123456"));
        Image expected = source;
        ASSERT_TRUE(sequential_valid_group(group, expected));
        auto actual = group.apply_new_image(source);
        ASSERT_TRUE(actual) << actual.error().what();
        expect_directive_image(*actual, expected);
        expect_directive_image(source, untouched);
    }
}

TEST(ImageDirectivePipelineTest, LaterParseErrorRetainsSuccessfullyExecutedPrefix) {
    DirectivesGroup prefix(String("?setcolor=123456?scalenearest=2;3"));
    Image expected = directive_source();
    ASSERT_TRUE(sequential_valid_group(prefix, expected));
    for (bool separateGroup : {false, true}) {
        DirectivesGroup group(String("?setcolor=123456?scalenearest=2;3"));
        if (separateGroup)
            group.append(Directives("?crop=not-a-number"));
        else
            group = DirectivesGroup(String("?setcolor=123456?scalenearest=2;3?crop=not-a-number"));
        Image actual = directive_source();
        auto result = group.apply_existing_image(actual);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().diagnostic_summary()->operation, "crop");
        expect_directive_image(actual, expected);
    }
}

TEST(ImageDirectivePipelineTest, EarlierExecutionErrorWinsOverLaterInvalidOperation) {
    Image expected = directive_source();
    ASSERT_TRUE(process_image_operation(SetColorImageOperation{Vec3B(18, 52, 86)}, expected));
    auto firstError = process_image_operation(CropImageOperation{RectI(0, 0, 99, 99)}, expected);
    ASSERT_FALSE(firstError);
    EXPECT_TRUE(firstError.error().is<ImageException>());
    for (auto suffix :
         {std::string_view("?notAnOperation"), std::string_view("?crop=not-a-number")}) {
        DirectivesGroup group(String("?setcolor=123456?crop=0;0;99;99"));
        group.append(Directives(suffix));
        Image actual = directive_source();
        auto result = group.apply_existing_image(actual);
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().is<ImageException>());
        expect_directive_image(actual, expected);
        EXPECT_EQ(result.error().diagnostic_summary()->operation, "crop");
        EXPECT_EQ(result.error().diagnostic_summary()->directiveGroup, 0u);
    }
}

TEST(ImageDirectivePipelineTest, FailedReferenceKeepsEarlierBlendAndPrecedesParseError) {
    Image tile(2, 2, PixelFormat::RGBA32);
    tile.fill(Vec4B(127, 213, 83, 191));
    std::vector<String> calls;
    auto reference = [&](String const& path)
        -> std::expected<std::optional<std::reference_wrapper<Image const>>, StarException> {
        calls.push_back(path);
        if (path == "/tile.png")
            return std::cref(tile);
        return std::unexpected(DirectiveReferenceFailure());
    };
    DirectivesGroup prefix(String("?blendmult=/tile.png;1;1"));
    Image expected = directive_source();
    ASSERT_TRUE(prefix.apply_existing_image(expected, reference));
    EXPECT_EQ(calls, (std::vector<String>{"/tile.png"}));
    calls.clear();
    DirectivesGroup group(
        String("?blendmult=/tile.png;1;1?blendscreen=/missing.png?crop=not-a-number"));
    Image actual = directive_source();
    auto result = group.apply_existing_image(actual, reference);
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().is<DirectiveReferenceFailure>());
    EXPECT_EQ(result.error().diagnostic_summary()->operation, "blendscreen");
    EXPECT_EQ(calls, (std::vector<String>{"/tile.png", "/missing.png"}));
    expect_directive_image(actual, expected);
}

TEST(ImageDirectivePipelineTest, EmptyIdentitySkipsChildrenAndTruthinessMatchesContent) {
    Directives empty;
    Directives separators("???");
    EXPECT_EQ(empty, separators);
    EXPECT_EQ(empty.hash(), separators.hash());
    EXPECT_FALSE(separators);
    EXPECT_TRUE(separators.entries().empty());
    EXPECT_TRUE(separators.operations().empty());
    EXPECT_FALSE(separators.maybe_string());
    EXPECT_TRUE(separators.prefix().empty());

    DirectivesGroup group;
    auto emptyHash = group.hash();
    group.append(empty);
    group += separators;
    EXPECT_TRUE(group.empty());
    EXPECT_FALSE(group);
    EXPECT_TRUE(group.list().empty());
    EXPECT_EQ(group.hash(), emptyHash);
    EXPECT_EQ(group, DirectivesGroup{});

    group.append(Directives("?flipy"));
    DirectivesGroup expected(String("?flipy"));
    EXPECT_TRUE(group);
    EXPECT_FALSE(group.empty());
    EXPECT_EQ(group, expected);
    auto nonemptyHash = group.hash();
    group.append(Directives{});
    EXPECT_EQ(group, expected);
    EXPECT_EQ(group.hash(), nonemptyHash);
    group.clear();
    EXPECT_FALSE(group);
    EXPECT_EQ(group.hash(), emptyHash);
}

TEST(ImageDirectivePipelineTest, ExactTextAndStructuralBoundariesDefineIdentity) {
    String text("prefix??brightness=1?flipy?");
    Directives directives(text);
    Directives equal(text);
    EXPECT_EQ(directives, equal);
    EXPECT_EQ(directives.string(), text);
    EXPECT_EQ(directives.build_string(), "prefix?brightness=1?flipy");
    EXPECT_NE(directives, Directives("prefix?brightness=1?flipy"));
    EXPECT_NE(directives, Directives("prefix??brightness=2?flipy?"));

    Directives utf8("前缀?blendmult=/图像.png;1;2?flipy");
    EXPECT_EQ(utf8.prefix().utf8(), "前缀");
    EXPECT_EQ(utf8.entry_string(utf8.entries()[1]).utf8(), "blendmult=/图像.png;1;2");
    EXPECT_EQ(utf8.entry_string(utf8.entries()[2]).utf8(), "flipy");
    EXPECT_EQ(std::get<BlendImageOperation>(utf8.operations()[1]).blendImages[0], "/图像.png");
    EXPECT_EQ(Directives("?flipy").string(), "?flipy");

    DirectivesGroup split(String("?brightness=1"));
    split.append(Directives("?flipy"));
    DirectivesGroup same = split;
    DirectivesGroup flat(split.to_string());
    EXPECT_EQ(split, same);
    EXPECT_EQ(split.hash(), same.hash());
    EXPECT_EQ(split.to_string(), flat.to_string());
    EXPECT_NE(split, flat);
    DirectivesGroup reversed(String("?flipy"));
    reversed.append(Directives("?brightness=1"));
    EXPECT_NE(split, reversed);
}

TEST(ImageDirectivePipelineTest, SingleDirectivesWireKeepsOriginalStringAcrossReentry) {
    String longText(std::string(1024, 'x') + "??flipy?");
    for (auto const& original : {String{}, longText}) {
        for (bool nullTerminated : {false, true}) {
            Directives directives(original);
            DataStreamBuffer expected;
            expected.set_null_terminated_strings(nullTerminated);
            ASSERT_TRUE(expected.write(original));
            std::string bytes;
            bool replaced = false;
            DataStreamFunctions stream({},
                                       [&](std::span<char const> chunk)
                                           -> std::expected<std::size_t, StarException> {
                                           if (!std::exchange(replaced, true))
                                               directives = "?flipx";
                                           bytes.append(chunk.begin(), chunk.end());
                                           return chunk.size();
                                       });
            stream.set_null_terminated_strings(nullTerminated);
            ASSERT_TRUE(stream.write(directives));
            EXPECT_TRUE(replaced);
            EXPECT_EQ(directives.string(), "?flipx");
            EXPECT_TRUE(std::ranges::equal(bytes, expected.span()));
        }
    }
}

TEST(ImageDirectivePipelineTest, MovesTransferCountAndLeaveReusableEmptySources) {
    Directives directives("prefix?flipy");
    auto entry = directives.entries()[1];
    auto text = directives.entry_string(entry);
    auto operations = directives.operations();
    Directives retained = directives;
    Directives moved(std::move(directives));
    EXPECT_FALSE(directives);
    EXPECT_EQ(text.utf8(), "flipy");
    EXPECT_EQ(operations.data(), moved.operations().data());
    EXPECT_EQ(operations.data(), retained.operations().data());
    EXPECT_EQ(retained.entry_operation(entry).index(), moved.entry_operation(entry).index());
    directives = "?flipx";
    moved = std::move(directives);
    EXPECT_FALSE(directives);
    EXPECT_EQ(moved.string(), "?flipx");

    DirectivesGroup source(String("?brightness=1"));
    source.append(Directives("?flipy"));
    DirectivesGroup expected = source;
    auto hash = source.hash();
    DirectivesGroup destination(std::move(source));
    EXPECT_EQ(destination, expected);
    EXPECT_EQ(destination.hash(), hash);
    EXPECT_FALSE(source);
    EXPECT_TRUE(source.list().empty());
    EXPECT_EQ(source.hash(), DirectivesGroup{}.hash());
    source.append(Directives("?flipx"));
    destination = std::move(source);
    EXPECT_EQ(destination, DirectivesGroup(String("?flipx")));
    EXPECT_FALSE(source);
    EXPECT_TRUE(source.list().empty());
    source.append(Directives("?flipy"));
    destination = source;
    EXPECT_EQ(destination, source);
    EXPECT_EQ(destination.hash(), source.hash());
    std::size_t count = 0;
    destination.for_each([&](Directives::Entry const&, Directives const&) { ++count; });
    EXPECT_EQ(count, 1u);
}

TEST(ImageDirectivePipelineTest, LongSharedOperationsPublishStableValuesAcrossThreads) {
    String text("prefix");
    for (unsigned i = 0; i < 96; ++i)
        text += "?brightness=1";
    text += "?border=1;ffffffff?crop=invalid";
    ASSERT_GE(text.utf8().size(), 1000u);
    Directives owner(text);
    auto entries = owner.entries();
    ASSERT_EQ(entries.size(), 99u);
    EXPECT_EQ(owner.prefix().utf8(), "prefix");
    EXPECT_EQ(owner.entry_string(entries.front()).utf8(), "prefix");
    EXPECT_EQ(owner.entry_string(entries[96]).utf8(), "brightness=1");
    EXPECT_EQ(owner.entry_string(entries[97]).utf8(), "border=1;ffffffff");
    EXPECT_EQ(owner.entry_string(entries.back()).utf8(), "crop=invalid");

    constexpr std::size_t THREAD_COUNT = 8;
    std::barrier<> start(THREAD_COUNT);
    std::array<bool, THREAD_COUNT> valid{};
    DirectivesGroup group(String("?brightness=1?flipy"));
    DirectivesGroup expectedGroup = group;
    auto expectedHash = expectedGroup.hash();
    std::vector<std::jthread> workers;
    workers.reserve(THREAD_COUNT);
    for (std::size_t thread = 0; thread < THREAD_COUNT; ++thread) {
        workers.emplace_back([&, copy = owner, thread] {
            start.arrive_and_wait();
            bool matches = true;
            for (unsigned pass = 0; pass < 8; ++pass) {
                copy.load_operations();
                auto operations = copy.operations();
                matches &= operations.size() == entries.size() &&
                           std::holds_alternative<NullImageOperation>(operations.front()) &&
                           std::holds_alternative<ErrorImageOperation>(operations.back()) &&
                           operations.data() == owner.operations().data() &&
                           group.hash() == expectedHash;
                for (std::size_t i = 1; i <= 96; ++i) {
                    matches &=
                        std::holds_alternative<BrightnessMultiplyImageOperation>(operations[i]);
                    if (std::holds_alternative<BrightnessMultiplyImageOperation>(operations[i]))
                        matches &=
                            std::abs(std::get<BrightnessMultiplyImageOperation>(operations[i])
                                         .brightnessMultiply -
                                     1.01f) < 1e-6f;
                }
            }
            valid[thread] = matches;
        });
    }
    for (auto& worker : workers)
        worker.join();
    EXPECT_TRUE(std::ranges::all_of(valid, std::identity{}));
}

TEST(ImageDirectivePipelineTest, ErrorReportsRetryFailuresAndShareSuccessfulSuppression) {
    Directives owner("?crop=invalid?brightness=invalid?flipy");
    Directives copy = owner;
    auto entries = owner.entries();
    ASSERT_EQ(entries.size(), 3u);
    unsigned calls = 0;
    auto failed = owner.report_error(entries[0], [&]() -> std::expected<void, StarException> {
        ++calls;
        EXPECT_TRUE(std::holds_alternative<ErrorImageOperation>(copy.entry_operation(entries[0])));
        return std::unexpected(DirectiveReferenceFailure());
    });
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<DirectiveReferenceFailure>());
    EXPECT_EQ(calls, 1u);
    ASSERT_TRUE(copy.report_error(entries[0], [&]() -> std::expected<void, StarException> {
        ++calls;
        owner.load_operations();
        return {};
    }));
    ASSERT_TRUE(owner.report_error(entries[0], [&]() -> std::expected<void, StarException> {
        ++calls;
        return std::unexpected(DirectiveReferenceFailure());
    }));
    EXPECT_EQ(calls, 2u);
    ASSERT_TRUE(copy.report_error(entries[1], [&]() -> std::expected<void, StarException> {
        ++calls;
        // Reentry on a different error also exercises callback invocation without
        // holding the publication or suppression lock.
        return owner.report_error(entries[0], []() -> std::expected<void, StarException> {
            return std::unexpected(DirectiveReferenceFailure());
        });
    }));
    EXPECT_EQ(calls, 3u);
    ASSERT_TRUE(owner.report_error(entries[2], [&]() -> std::expected<void, StarException> {
        ++calls;
        return {};
    }));
    EXPECT_EQ(calls, 3u);
}

TEST(ImageDirectivePipelineTest, ErrorReportPinsOriginalOwnerAcrossCallbackReplacement) {
    for (bool clearOwner : {false, true}) {
        Directives owner("?crop=invalid");
        Directives original = owner;
        auto const& entry = original.entries()[0];
        unsigned calls = 0;
        ASSERT_TRUE(owner.report_error(entry, [&]() -> std::expected<void, StarException> {
            ++calls;
            if (clearOwner)
                owner = Directives{};
            else
                owner = "?brightness=invalid";
            return {};
        }));
        ASSERT_TRUE(original.report_error(entry, [&]() -> std::expected<void, StarException> {
            ++calls;
            return std::unexpected(DirectiveReferenceFailure());
        }));
        EXPECT_EQ(calls, 1u);
        if (clearOwner)
            owner = "?brightness=invalid";
        ASSERT_TRUE(
            owner.report_error(owner.entries()[0], [&]() -> std::expected<void, StarException> {
                ++calls;
                return {};
            }));
        EXPECT_EQ(calls, 2u);
    }
}

TEST(ImageDirectivePipelineTest, AcceptedNullPrefixStillPromotesTwentyFourBitInput) {
    for (auto format : {PixelFormat::RGB24, PixelFormat::BGR24}) {
        Image source = directive_source(format);
        Image expected = source;
        ASSERT_TRUE(process_image_operation(NullImageOperation{}, expected));
        DirectivesGroup group(String("prefix"));
        auto actual = group.apply_new_image(source);
        ASSERT_TRUE(actual);
        expect_directive_image(*actual, expected);
        ASSERT_TRUE(group.apply_existing_image(source));
        expect_directive_image(source, expected);
    }
}

TEST(ImageDirectivePipelineTest, ChildPrefixesAreAcceptedOnlyInTheirContext) {
    Image source = directive_source(PixelFormat::RGB24);
    DirectivesGroup prefix(String("?brightness=1"));
    Image brightened = source;
    ASSERT_TRUE(prefix.apply_existing_image(brightened));
    DirectivesGroup accepted = prefix;
    accepted.append(Directives("prefix?flipy"));
    Image expected = brightened;
    ASSERT_TRUE(process_image_operation(FlipImageOperation{FlipImageOperation::FlipY}, expected));
    auto actual = accepted.apply_new_image(source);
    ASSERT_TRUE(actual);
    expect_directive_image(*actual, expected);

    DirectivesGroup rejected = prefix;
    rejected.append(Directives("?prefix?flipy"));
    Image partiallyApplied = source;
    auto result = rejected.apply_existing_image(partiallyApplied);
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().is<DirectivesException>());
    expect_directive_image(partiallyApplied, brightened);
}
