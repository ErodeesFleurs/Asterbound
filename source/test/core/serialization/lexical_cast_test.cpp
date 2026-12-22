import star.lexical_cast;
import star.format;

import std;

#include "gtest/gtest.h"

using namespace Star;

namespace {
template <typename Type>
concept lexical_readable = requires(Type& value, std::string_view text, std::string const& owned,
                                    char const (&literal)[2]) {
    { try_lexical_cast(value, text) } -> std::same_as<bool>;
    { try_lexical_cast(value, owned) } -> std::same_as<bool>;
    { try_lexical_cast(value, literal) } -> std::same_as<bool>;
    { lexical_cast<Type>(text) } -> std::same_as<std::expected<Type, StarException>>;
    { maybe_lexical_cast<Type>(text) } -> std::same_as<std::optional<Type>>;
};

template <typename Type>
concept lexical_writable = requires(Type& value, std::string_view text) {
    { try_lexical_cast(value, text) } -> std::same_as<bool>;
};

struct ImmobileNumeric {
    double value = 0;
    ImmobileNumeric() = default;
    ImmobileNumeric(ImmobileNumeric const&) = delete;
    ImmobileNumeric(ImmobileNumeric&&) = delete;
    operator double&() {
        return value;
    }
};

struct ExplicitMoveNumeric {
    double value = 0;
    ExplicitMoveNumeric() = default;
    explicit ExplicitMoveNumeric(ExplicitMoveNumeric&& other) : value(other.value) {}
    operator double&() {
        return value;
    }
};

struct ExplicitCopyNumeric {
    double value = 0;
    ExplicitCopyNumeric() = default;
    explicit ExplicitCopyNumeric(ExplicitCopyNumeric const& other) : value(other.value) {}
    ExplicitCopyNumeric(ExplicitCopyNumeric&&) = delete;
    operator double&() {
        return value;
    }
};

struct NonDefaultNumeric {
    double value;
    explicit NonDefaultNumeric(double initial) : value(initial) {}
    operator double&() {
        return value;
    }
};

static_assert(lexical_writable<ImmobileNumeric>);
static_assert(!lexical_readable<ImmobileNumeric>);
static_assert(lexical_readable<ExplicitMoveNumeric>);
static_assert(lexical_readable<ExplicitCopyNumeric>);
static_assert(lexical_writable<NonDefaultNumeric>);
static_assert(!lexical_readable<NonDefaultNumeric>);

struct NonNumeric {};
static_assert(lexical_readable<bool>);
static_assert(lexical_readable<char>);
static_assert(lexical_readable<signed char>);
static_assert(lexical_readable<unsigned char>);
static_assert(lexical_readable<int>);
static_assert(lexical_readable<std::uint64_t>);
static_assert(lexical_readable<float>);
static_assert(lexical_readable<double>);
static_assert(!lexical_readable<NonNumeric>);
static_assert(!lexical_readable<std::string>);
static_assert(!lexical_readable<int const>);
static_assert(!lexical_readable<int volatile>);
}  // namespace

TEST(LexicalCastTest, BoolRequiresTheExactLiteral) {
    auto cast = [](std::string_view text) { return lexical_cast<bool>(text); };
    auto tryCast = [](bool& value, std::string_view text) { return try_lexical_cast(value, text); };

    auto trueResult = cast("true");
    ASSERT_TRUE(trueResult);
    EXPECT_TRUE(*trueResult);
    auto falseResult = cast("false");
    ASSERT_TRUE(falseResult);
    EXPECT_FALSE(*falseResult);

    // Prefixes and trailing bytes must not be accepted as boolean literals.
    for (std::string_view text : {"", "t", "tru", "fals", "truex"}) {
        auto result = cast(text);
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().is<BadLexicalCast>());
    }

    bool value = true;
    EXPECT_FALSE(tryCast(value, "tru"));
    EXPECT_TRUE(tryCast(value, "false"));
    EXPECT_FALSE(value);
    EXPECT_TRUE(tryCast(value, "true"));
    EXPECT_TRUE(value);
}

namespace {

template <typename Type>
auto cast_number(std::string_view text) {
    return lexical_cast<Type>(text);
}

template <typename Type>
void check_numbers(std::initializer_list<std::pair<std::string_view, Type>> cases) {
    for (auto const& [text, expected] : cases) {
        SCOPED_TRACE(text);
        auto result = cast_number<Type>(text);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(*result, expected);
    }
}

template <typename Type>
bool try_number(Type& value, std::string_view text) {
    return try_lexical_cast(value, text);
}

template <typename Type>
using FloatingBits =
    std::conditional_t<sizeof(Type) == sizeof(std::uint32_t), std::uint32_t, std::uint64_t>;

template <typename Type>
constexpr FloatingBits<Type> INFINITY_BITS =
    sizeof(Type) == sizeof(std::uint32_t) ? FloatingBits<Type>(0x7f800000u)
                                          : FloatingBits<Type>(0x7ff0000000000000ULL);

template <typename Type>
FloatingBits<Type> magnitude_bits(Type const& value) {
    FloatingBits<Type> bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits & (std::numeric_limits<FloatingBits<Type>>::max() >> 1);
}

template <typename Type>
void check_floating_ranges() {
    for (std::string_view text : {"1e99999", "-1e99999", "1e-99999", "-1e-99999"}) {
        SCOPED_TRACE(text);
        auto result = cast_number<Type>(text);
        ASSERT_TRUE(result);
        EXPECT_EQ(std::signbit(*result), text[0] == '-');
        if (std::string_view(text).find("e-") == std::string_view::npos)
            EXPECT_EQ(magnitude_bits(*result), INFINITY_BITS<Type>);
        else
            EXPECT_EQ(*result, Type(0));
        Type value = Type(37);
        EXPECT_TRUE(try_number(value, text));
        EXPECT_EQ(value, *result);
        EXPECT_EQ(std::signbit(value), std::signbit(*result));
    }

    // The mantissa's decimal position may oppose even a huge explicit exponent.
    for (auto text :
         {std::string(400, '9'), "0." + std::string(400, '0') + "1e999999999999999999999999"}) {
        auto result = cast_number<Type>(text);
        ASSERT_TRUE(result);
        EXPECT_EQ(magnitude_bits(*result), INFINITY_BITS<Type>);
    }
    for (auto text : {"0." + std::string(400, '0') + "1",
                      std::string(400, '9') + "e-999999999999999999999999"}) {
        auto result = cast_number<Type>(text);
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, Type(0));
    }
    for (std::string_view text : {"0e999999999999999999999999", "-0e-999999999999999999999999"}) {
        auto result = cast_number<Type>(text);
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, Type(0));
        EXPECT_EQ(std::signbit(*result), text[0] == '-');
    }

    // Failed full consumption still exposes the parsed prefix through tryCast.
    Type value = Type(37);
    EXPECT_FALSE(try_number(value, "-1e99999x"));
    EXPECT_EQ(magnitude_bits(value), INFINITY_BITS<Type>);
    EXPECT_TRUE(std::signbit(value));
    EXPECT_FALSE(try_number(value, "-1e-99999x"));
    EXPECT_EQ(value, Type(0));
    EXPECT_TRUE(std::signbit(value));
    EXPECT_FALSE(cast_number<Type>("1e99999x"));
    EXPECT_FALSE(cast_number<Type>("1e-99999x"));
}

}  // namespace

TEST(LexicalCastTest, IntegersPreserveSignednessAndBoundaryValues) {
    using Signed = std::numeric_limits<std::int64_t>;
    check_numbers<std::int64_t>({{"-9223372036854775808", Signed::min()},
                                 {"9223372036854775807", Signed::max()}});
    check_numbers<std::uint64_t>({{"18446744073709551615", std::numeric_limits<std::uint64_t>::max()}});
    EXPECT_FALSE(cast_number<std::uint64_t>("-1"));
    EXPECT_FALSE(cast_number<std::uint64_t>("-0"));
    check_numbers<std::int8_t>({{"-128", -128}});
    check_numbers<std::uint8_t>({{"255", 255}});
    check_numbers<int>({{"-000001", -1}});
}

TEST(LexicalCastTest, IntegerOverflowSucceedsWithoutChangingTheDestination) {
    for (std::string_view text : {"9223372036854775808", "-9223372036854775809",
                                  "18446744073709551616", "999999999999999999999999999999999999"}) {
        SCOPED_TRACE(text);
        std::int64_t value = 37;
        EXPECT_TRUE(try_number(value, text));
        EXPECT_EQ(value, 37);
        auto result = cast_number<std::int64_t>(text);
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, 0);
        auto maybe = maybe_lexical_cast<std::int64_t>(std::string_view(text));
        ASSERT_TRUE(maybe);
        EXPECT_EQ(*maybe, 0);
    }
    std::uint64_t unsignedValue = 37;
    EXPECT_TRUE(try_number(unsignedValue, "18446744073709551616"));
    EXPECT_EQ(unsignedValue, 37u);
    std::int8_t narrowValue = 37;
    EXPECT_TRUE(try_number(narrowValue, "128"));
    EXPECT_EQ(narrowValue, 37);
    std::uint8_t narrowUnsignedValue = 37;
    EXPECT_TRUE(try_number(narrowUnsignedValue, "256"));
    EXPECT_EQ(narrowUnsignedValue, 37);
    std::int64_t value = 37;
    EXPECT_FALSE(try_number(value, "9223372036854775808x"));
    EXPECT_EQ(value, 37);
}

TEST(LexicalCastTest, UnsignedOverflowDoesNotWrapTwentyDigitTokens) {
    for (std::string_view text : {"28446744073709551616", "30000000000000000000",
                                  "000030000000000000000000", "99999999999999999999"}) {
        SCOPED_TRACE(text);
        std::uint64_t value = 37;
        EXPECT_TRUE(try_number(value, text));
        EXPECT_EQ(value, 37u);
        auto result = cast_number<std::uint64_t>(text);
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, 0u);
    }
    std::uint64_t value = 37;
    EXPECT_FALSE(try_number(value, "30000000000000000000x"));
    EXPECT_EQ(value, 37u);
    EXPECT_FALSE(cast_number<std::uint64_t>("30000000000000000000x"));
}

TEST(LexicalCastTest, NumbersRequireTheEntireUnpaddedDecimalToken) {
    for (std::string_view text : {"", "-", "+1", " 1", "1 ", "1x", "0x1", "1e", "1e+", "1,5"}) {
        SCOPED_TRACE(text);
        auto integer = cast_number<int>(text);
        ASSERT_FALSE(integer);
        EXPECT_TRUE(integer.error().is<BadLexicalCast>());
        auto floating = cast_number<double>(text);
        ASSERT_FALSE(floating);
        EXPECT_TRUE(floating.error().is<BadLexicalCast>());
    }
    EXPECT_FALSE(cast_number<int>(std::string_view("1\0", 2)));
    EXPECT_FALSE(cast_number<double>(std::string_view("1\0", 2)));
    int integer = 37;
    EXPECT_FALSE(try_number(integer, "12x"));
    EXPECT_EQ(integer, 12);
    double floating = 37;
    EXPECT_FALSE(try_number(floating, "1.25x"));
    EXPECT_EQ(floating, 1.25);
}

TEST(LexicalCastTest, FloatingRangeErrorsProduceSignedInfinityAndZero) {
    check_floating_ranges<float>();
    check_floating_ranges<double>();
}

TEST(LexicalCastTest, FloatingRoundingPreservesNormalAndSubnormalBoundaries) {
    using Float = std::numeric_limits<float>;
    using Double = std::numeric_limits<double>;
    check_numbers<float>({{"3.4028234663852886e38", Float::max()},
                          {"1.401298464324817e-45", Float::denorm_min()},
                          {"7.006492321624085e-46", 0.0f},
                          {"7.006492321624086e-46", Float::denorm_min()}});
    check_numbers<double>({{"1.7976931348623157e308", Double::max()},
                           {"4.9406564584124654e-324", Double::denorm_min()},
                           {"2.4703282292062327e-324", 0.0},
                           {"2.4703282292062328e-324", Double::denorm_min()}});
}

TEST(LexicalCastTest, FloatingSpecialValuesKeepSignsAndDiscardNanPayloads) {
    for (std::string_view text : {"inf", "-INF", "infinity", "-Infinity"}) {
        auto result = cast_number<double>(text);
        ASSERT_TRUE(result);
        EXPECT_EQ(magnitude_bits(*result), INFINITY_BITS<double>);
        EXPECT_EQ(std::signbit(*result), text[0] == '-');
    }
    for (std::string_view text :
         {"NaN", "-NaN", "nan()", "nan(123)", "nan(foo_bar)", "-nan(123)"}) {
        auto result = cast_number<double>(text);
        ASSERT_TRUE(result);
        // Observe the object representation without producing NaNs through fast-math FP expressions.
        std::uint64_t bits;
        std::memcpy(&bits, &*result, sizeof(bits));
        EXPECT_EQ(bits, text[0] == '-' ? 0xfff8000000000000ULL : 0x7ff8000000000000ULL);
    }
    for (std::string_view text : {"+inf", "nan(a-b)", "nan(foo", "infinityx"})
        EXPECT_FALSE(cast_number<double>(text));
}

TEST(LexicalCastTest, CompactParserRejectsPartialTokensAndPreservesBoolFailureOutput) {
    for (std::string_view text : {"x", "12x", "999999999999999999999999x"}) {
        auto parsed = lexical_cast<int>(text);
        ASSERT_FALSE(parsed);
        EXPECT_TRUE(parsed.error().is<BadLexicalCast>());
    }
    for (std::string_view text : {"", "TRUE", "False", "0", "1", "true ", "falsex"}) {
        for (bool initial : {false, true}) {
            bool value = initial;
            EXPECT_FALSE(try_lexical_cast(value, text));
            EXPECT_EQ(value, initial);
        }
        auto parsed = lexical_cast<bool>(text);
        ASSERT_FALSE(parsed);
        EXPECT_TRUE(parsed.error().is<BadLexicalCast>());
    }
}

TEST(LexicalCastTest, ActualParserCapabilityAndOwningConstructionAreIndependent) {
    ImmobileNumeric immobile;
    ASSERT_TRUE(try_lexical_cast(immobile, "1.25"));
    EXPECT_EQ(immobile.value, 1.25);
    NonDefaultNumeric nonDefault(37);
    ASSERT_TRUE(try_lexical_cast(nonDefault, "2.5"));
    EXPECT_EQ(nonDefault.value, 2.5);

    auto moved = lexical_cast<ExplicitMoveNumeric>("3.75");
    ASSERT_TRUE(moved);
    EXPECT_EQ(moved->value, 3.75);
    auto maybeMoved = maybe_lexical_cast<ExplicitMoveNumeric>("4.5");
    ASSERT_TRUE(maybeMoved);
    EXPECT_EQ(maybeMoved->value, 4.5);
    auto copied = lexical_cast<ExplicitCopyNumeric>("5.25");
    ASSERT_TRUE(copied);
    EXPECT_EQ(copied->value, 5.25);
    auto maybeCopied = maybe_lexical_cast<ExplicitCopyNumeric>("6.5");
    ASSERT_TRUE(maybeCopied);
    EXPECT_EQ(maybeCopied->value, 6.5);
}
