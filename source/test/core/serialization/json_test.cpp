import std;
import star.format;
import star.json;
import star.json_codec;
import star.list;
import star.json_extra;
import star.text_formatter;
import star.string;
import star.unicode;
import star.file;
import star.lexical_cast;
import star.json_path;
import star.json_builder;
import star.json_parser;
import star.random;
import star.matrix3;
import star.vector;
import star.color;
import star.directives;
import star.line;
import star.poly;
import star.rect;

#include "gtest/gtest.h"
import star.json_patch;

import star.algorithm;
using namespace Star;

namespace {
struct JsonValueWithError {
    int value;
    int error() const {
        return value;
    }
};

struct RvalueJsonConverter {
    int& calls;
    std::expected<bool, StarException> operator()(Json const& value) && {
        ++calls;
        return value.as<bool>();
    }
};

template <typename T, typename Converter>
concept optional_json_decodable = requires(Json const& value, Converter&& converter) {
    json_to_optional<T>(value, std::forward<Converter>(converter));
};

using VoidJsonConverter = decltype([](Json const&) {});
using FallibleVoidJsonConverter =
    decltype([](Json const&) -> std::expected<void, StarException> { return {}; });
static_assert(!optional_json_decodable<int, VoidJsonConverter>);
static_assert(!optional_json_decodable<int, FallibleVoidJsonConverter>);
static_assert(!optional_json_decodable<int, decltype([](int) { return 1; })>);
static_assert(optional_json_decodable<bool, RvalueJsonConverter>);
static_assert(!optional_json_decodable<bool, RvalueJsonConverter&>);

template <typename Owner>
concept array_borrowable_from = requires(Owner&& owner) {
    {
        std::forward<Owner>(owner).array_ref()
    } -> std::same_as<std::expected<std::reference_wrapper<JsonArray const>, StarException>>;
};

static_assert(array_borrowable_from<Json&> && array_borrowable_from<Json const&>);
static_assert(!array_borrowable_from<Json> && !array_borrowable_from<Json const>);

template <typename Owner>
concept string_borrowable_from = requires(Owner&& owner) {
    {
        std::forward<Owner>(owner).string_ref()
    } -> std::same_as<std::expected<std::reference_wrapper<String const>, StarException>>;
};

template <typename Owner>
concept object_borrowable_from = requires(Owner&& owner) {
    {
        std::forward<Owner>(owner).object_ref()
    } -> std::same_as<std::expected<std::reference_wrapper<JsonObject const>, StarException>>;
};

static_assert(string_borrowable_from<Json&> && string_borrowable_from<Json const&>);
static_assert(!string_borrowable_from<Json> && !string_borrowable_from<Json const>);
static_assert(object_borrowable_from<Json&> && object_borrowable_from<Json const&>);
static_assert(!object_borrowable_from<Json> && !object_borrowable_from<Json const>);

template <typename Value>
void expect_json_error(std::expected<Value, StarException> const& result, std::string_view reason) {
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().template is<JsonException>());
    EXPECT_EQ(result.error().diagnostic_summary()->reason, reason);
}
template <typename T>
void expect_optional_read(std::expected<std::optional<T>, StarException> const& result,
                          std::type_identity_t<std::optional<T>> expected) {
    ASSERT_TRUE(result) << result.error().what();
    EXPECT_EQ(*result, expected);
}
}  // namespace

TEST(JsonTest, NativeAccessDoesNotNeedDomainCodecsOrDeduceFromDefaults) {
    Json object = JsonObject{{"x", 3.9}, {"null", Json()}, {"bad", "text"}};
    Json array = JsonArray{Json(), 4};
    static_assert(std::same_as<decltype(object.get("x", 1)), std::expected<Json, StarException>>);
    static_assert(std::same_as<decltype(array.get(0, 1)), std::expected<Json, StarException>>);
    static_assert(std::same_as<decltype(object.query("x", 1)), std::expected<Json, StarException>>);
    EXPECT_EQ(object.get<int>("x"), 3);
    EXPECT_EQ(object.get<double>("x"), 3.9);
    EXPECT_EQ(object.get<int>("null", 5), 5);
    EXPECT_EQ(object.get<Json>("null", 5), Json());
    EXPECT_EQ(object.get<String>("absent", "fallback"), String("fallback"));
    EXPECT_EQ(object.get<JsonArray>("absent", {}), JsonArray{});
    EXPECT_FALSE(object.get<int>("bad", 5));
    EXPECT_FALSE(array.get<int>(0, 5));
    EXPECT_EQ(array.get<int>(2, 5), 5);
    EXPECT_EQ(array.get<int>(1), 4);
    expect_optional_read(array.opt<int>(0), std::nullopt);
    expect_optional_read(array.opt<int>(1), 4);
    expect_optional_read(array.opt<int>(3), std::nullopt);
    EXPECT_FALSE(array.opt<int>("x"));
    EXPECT_FALSE(object.opt<int>(0));
    expect_optional_read(Json().opt<int>(), std::nullopt);
    expect_optional_read(Json(false).opt<bool>(), false);
    EXPECT_EQ(Json(3.5).as<std::int64_t>(), 3);
    EXPECT_FALSE(Json("true").as<bool>());
}

TEST(JsonTest, TemplateQueriesOnlyParseVisitedComponentsAndKeepErrorCategories) {
    Json source = JsonObject{{"a", JsonArray{Json(), 2, "bad"}}, {"0", false}};
    EXPECT_EQ(source.query<Json>(""), source);
    EXPECT_EQ(source.query<int>("a[1]"), 2);
    EXPECT_EQ(source.query<int>("a[0]", 9), 9);
    EXPECT_EQ(source.query<Json>("a[0]", 9), Json());
    EXPECT_EQ(source.query<int>("a[1].other", 9), 9);
    EXPECT_EQ(source.query<int>("missing.[x", 9), 9);
    expect_optional_read(source.opt_query<int>("a[0]"), std::nullopt);
    expect_optional_read(source.opt_query<int>("missing.[x"), std::nullopt);
    expect_optional_read(source.opt_query<int>("a[1]"), 2);
    EXPECT_FALSE(source.opt_query<int>("a[2]"));
    auto malformed = source.query<int>("a[x", 9);
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<json_path::ParsingException>());
    EXPECT_FALSE(source.opt_query<int>("a[x"));
    auto missing = source.query<int>("a[4].unvisited[x");
    ASSERT_FALSE(missing);
    EXPECT_TRUE(missing.error().is<json_path::TraversalException>());
    ASSERT_TRUE(missing.error().diagnostic_summary()->json);
    EXPECT_EQ(missing.error().diagnostic_summary()->json->path(), "a[4]");
    EXPECT_EQ(missing.error().diagnostic_summary()->json->actual, "missing");
    auto numericKey = source.query<int>("[0]");
    ASSERT_FALSE(numericKey);
    ASSERT_TRUE(numericKey.error().diagnostic_summary()->json);
    EXPECT_EQ(numericKey.error().diagnostic_summary()->json->path(), R"(["0"])");
    auto mismatch = source.query<std::int64_t>("a.2", 9);
    ASSERT_FALSE(mismatch);
    ASSERT_TRUE(mismatch.error().diagnostic_summary()->json);
    EXPECT_EQ(mismatch.error().diagnostic_summary()->json->path(), "a[2]");
    EXPECT_EQ(mismatch.error().diagnostic_summary()->json->value, R"("bad")");
}

TEST(JsonTest, ArrayRefBorrowsWithoutSharingOwnership) {
    Json const source = JsonArray{1, Json()};
    auto borrowed = source.array_ref();
    ASSERT_TRUE(borrowed);
    EXPECT_TRUE(source.unique());
    EXPECT_EQ(borrowed->get(), (JsonArray{1, Json()}));
    Json const wrongType = JsonObject{};
    expect_json_error(wrongType.array_ref(), "Improper conversion to JsonArray from object");
}

TEST(JsonTest, StringAndObjectRefsBorrowWithoutSharingOwnership) {
    Json const text = "café";
    Json const record = JsonObject{{"key", Json()}};
    auto textRef = text.string_ref();
    auto recordRef = record.object_ref();
    ASSERT_TRUE(textRef);
    ASSERT_TRUE(recordRef);
    EXPECT_TRUE(text.unique());
    EXPECT_TRUE(record.unique());
    EXPECT_EQ(textRef->get(), "café");
    EXPECT_EQ(recordRef->get(), (JsonObject{{"key", Json()}}));
    expect_json_error(record.string_ref(), "Cannot convert from object to string");
    expect_json_error(text.object_ref(), "Improper conversion to JsonObject from string");
}

TEST(JsonTest, ObjectBuilderClosePreservesKeyErrorsAndRecovery) {
    JsonBuilderStream stream;
    ASSERT_TRUE(stream.begin_object());
    ASSERT_TRUE(stream.put_integer("1"));
    ASSERT_TRUE(stream.put_null());
    expect_json_error(stream.end_object(), "Cannot convert from int to string");
    ASSERT_TRUE(stream.object_key_utf8("café"));
    ASSERT_TRUE(stream.put_null());
    ASSERT_TRUE(stream.end_object());
    auto closed = stream.take_top();
    ASSERT_TRUE(closed);
    EXPECT_EQ(*closed, (JsonObject{{"café", Json()}}));

    auto duplicate = Json::parse_json(R"({"café":1,"café":2})");
    ASSERT_FALSE(duplicate);
    EXPECT_TRUE(duplicate.error().is<JsonParsingException>());
    EXPECT_EQ(duplicate.error().diagnostic_summary()->reason,
              "Json object contains a duplicate entry for key 'café'");
}

TEST(JsonTest, VectorAndPolygonBorrowsPreserveConversionOrder) {
    EXPECT_EQ(json_decode<Vec4B>(JsonArray{-1, 256, 2.9, 3}), Vec4B(255, 0, 2, 3));
    expect_json_error(json_decode<Vec2U>(JsonArray{"bad"}),
                      "Json not an array of size 2 in jsonToVec2I");
    expect_json_error(json_decode<Vec3D>(JsonObject{}),
                      "Json not an array of size size 3 in jsonToVec3D");
    expect_json_error(json_decode<Vec2F>(JsonArray{"bad", Json()}),
                      "Improper conversion to double from string");

    auto polygon = json_decode<PolyF>(JsonArray{JsonArray{0, 0}, JsonArray{0, 1}, JsonArray{1, 0}});
    ASSERT_TRUE(polygon);
    EXPECT_EQ(json_from_polyf(*polygon),
              (JsonArray{JsonArray{1, 0}, JsonArray{0, 1}, JsonArray{0, 0}}));
    expect_json_error(json_decode<PolyF>(Json()), "Improper conversion to JsonArray from null");
    expect_json_error(json_decode<PolyF>(JsonArray{JsonArray{1, "bad"}, Json()}),
                      "Improper conversion to double from string");
}

TEST(JsonTest, RectanglesDecodeBothShapesWithExistingErrors) {
    Json const flat = JsonArray{1, 2, 3, 4};
    auto fromFlat = flat.as<RectI>();
    auto fromEndpoints = json_decode<RectI>(JsonArray{JsonArray{1, 2}, JsonArray{3, 4}});
    ASSERT_TRUE(fromFlat);
    ASSERT_TRUE(fromEndpoints);
    EXPECT_EQ(json_from_recti(*fromFlat), flat);
    EXPECT_EQ(json_from_recti(*fromEndpoints), flat);
    EXPECT_TRUE(json_decode<RectU>(JsonArray{-1.5, 2, 3, 4}));
    expect_json_error(json_decode<RectI>(JsonObject{}), "Json not an array in jsonToRectI");
    expect_json_error(json_decode<RectI>(JsonArray{1, 2, 3}),
                      "Json not an array of proper size in jsonToRectI");
    auto malformed = json_decode<RectI>(JsonArray{JsonArray{"bad", 2}, Json()});
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<JsonException>());
    auto const& reason = malformed.error().diagnostic_summary()->reason;
    EXPECT_TRUE(reason.starts_with("Inner position not well formed in jsonToRectI: "));
    EXPECT_TRUE(reason.contains("Improper conversion to int from string"));
}

TEST(JsonTest, LineChecksBothIndicesBeforeDecodingEitherEndpoint) {
    Json const first = JsonArray{1, 2};
    Json const second = JsonArray{3, 4};
    auto line = json_decode<Line2F>(JsonArray{first, second, Json()});
    ASSERT_TRUE(line);
    EXPECT_EQ(json_from_line2f(*line), (JsonArray{first, second}));
    expect_json_error(json_decode<Line2F>(JsonObject{}),
                      "Cannot call get with index on Json type object, must be Array type");
    expect_json_error(json_decode<Line2F>(JsonArray{}), "Json::get(0) out of range");
    expect_json_error(json_decode<Line2F>(JsonArray{"bad"}), "Json::get(1) out of range");
    expect_json_error(json_decode<Line2F>(JsonArray{JsonArray{"bad", 2}, Json()}),
                      "Improper conversion to double from string");
    expect_json_error(json_decode<Line2F>(JsonArray{first, Json()}),
                      "Json not an array of size 2 in jsonToVec2F");
}

TEST(JsonTest, MatrixRowsRetainAllNineScalars) {
    Mat3F const matrix(1, 2, 3, 4, 5, 6, 7, 8, 9);
    Json const rows = JsonArray{JsonArray{1, 2, 3}, JsonArray{4, 5, 6}, JsonArray{7, 8, 9}};
    EXPECT_EQ(json_from_mat3f(matrix), rows);
    auto decoded = rows.as<Mat3F>();
    ASSERT_TRUE(decoded) << decoded.error().what();
    EXPECT_EQ(*decoded, matrix);
    EXPECT_EQ((*decoded)[2], Vec3F(7, 8, 9));
    decoded = json_decode<Mat3F>(
        JsonArray{JsonArray{1, 2, 3}, JsonArray{4, 5, 6}, JsonArray{7, 8, 9}, Json()});
    ASSERT_TRUE(decoded);
    EXPECT_EQ(*decoded, matrix);
    expect_json_error(json_decode<Mat3F>(Json()),
                      "Cannot call get with index on Json type null, must be Array type");
    expect_json_error(json_decode<Mat3F>(JsonArray{JsonArray{1, 2, 3}, JsonArray{4, 5, 6}}),
                      "Json::get(2) out of range");
    expect_json_error(json_decode<Mat3F>(JsonArray{JsonArray{1, "bad", 3}}),
                      "Improper conversion to double from string");
    expect_json_error(json_decode<Mat3F>(JsonArray{JsonArray{1, 2, 3}, JsonArray{4, 5, 6},
                                                   JsonArray{7, Json(), 9}}),
                      "Improper conversion to double from null");
}

TEST(JsonTest, ColorChannelsRetainIntegerCoercionAndAlphaQuantization) {
    auto fractional = json_decode<Color>(JsonArray{0.5, 1.0, 255.9});
    ASSERT_TRUE(fractional);
    EXPECT_EQ(fractional->to_rgba(), Vec4B(0, 1, 255, 255));
    auto narrowed = json_decode<Color>(JsonArray{256, -1, 258, 128});
    ASSERT_TRUE(narrowed);
    EXPECT_EQ(narrowed->to_rgba(), Vec4B(0, 255, 2, 128));
    EXPECT_EQ(json_from_color(Color::rgba_f(0.5f, 0.0f, 1.0f, 0.5f)),
              (Json(JsonArray{128, 0, 255, 127})));
    EXPECT_EQ(json_from_color(Color::rgba_f(0.5f, 0.0f, 1.0f, 1.0f)),
              (Json(JsonArray{128, 0, 255})));
}

TEST(JsonTest, ColorErrorsRetainTypeAndValidParsingRecovers) {
    for (auto const& value : {Json(), Json(JsonArray{1, 2}), Json(JsonArray{1, "bad", 3})}) {
        auto decoded = value.as<Color>();
        ASSERT_FALSE(decoded);
        EXPECT_TRUE(decoded.error().is<JsonException>());
    }
    auto malformed = json_decode<Color>(Json("#ggg"));
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<ColorException>());
    EXPECT_EQ(json_decode<Color>(Json("RED")), Color::PALETTE_RED);
    EXPECT_EQ(json_decode<Color>(Json("#1234")), Color::rgba(0x11, 0x22, 0x33, 0x44));
}

TEST(JsonTest, ParsedDirectivesOwnTheirTextAfterSourceReplacement) {
    Json source = JsonArray{"?replace;112233=445566", "?flipx"};
    auto directives = source.as<List<Directives>>();
    ASSERT_TRUE(directives);
    source = Json();
    EXPECT_EQ(json_from_directives_list(*directives),
              (Json(JsonArray{"?replace;112233=445566", "?flipx"})));
}

TEST(JsonTest, BinnedChoiceValidatesAllThresholdsButOnlyReadsSelectedPayload) {
    Json bins = JsonArray{JsonArray{8}, JsonArray{1, "low"}, JsonArray{4, "middle"}};
    EXPECT_EQ(binned_choice_from_json(bins, 4), Json("middle"));
    EXPECT_EQ(binned_choice_from_json(bins, 0, "fallback"), Json("fallback"));
    EXPECT_FALSE(binned_choice_from_json(bins, 8));
    EXPECT_FALSE(
        binned_choice_from_json(JsonArray{JsonArray{1, "match"}, JsonArray{"invalid"}}, 1));
}

TEST(JsonTest, WeightedChoicePreservesNumericPayloadsAndDrawOrder) {
    RandomService random(273), reference(273);
    EXPECT_EQ(weighted_choice_from_json(random, JsonArray{}, "fallback"), Json("fallback"));
    EXPECT_FALSE(weighted_choice_from_json(random, JsonArray{"valid", 7}, {}));
    EXPECT_EQ(random.next_u64(), reference.next_u64());

    Json options = JsonArray{"plain", 2.5, 42, 1, "last"};
    for (unsigned i = 0; i < 32; ++i) {
        float choice = reference.uniform_float() * 4.5f;
        Json expected = choice <= 1 ? Json("plain") : choice - 1 <= 2.5f ? Json(42) : Json("last");
        EXPECT_EQ(weighted_choice_from_json(random, options, {}), expected);
    }
    // Zero total selects the first zero weight at the inclusive boundary.
    EXPECT_EQ(weighted_choice_from_json(random, JsonArray{0, "first", 0, "second"}, {}),
              Json("first"));
    reference.uniform_float();
    EXPECT_EQ(weighted_choice_from_json(random, JsonArray{-1, "only"}, {}), Json("only"));
    reference.uniform_float();
    EXPECT_EQ(random.next_u64(), reference.next_u64());
}

TEST(JsonTest, OptionalNullSkipsConvertersAndFalseRemainsPresent) {
    int calls = 0;
    auto fromJson = [&calls](Json const& value) {
        ++calls;
        return value.as<bool>();
    };
    auto empty = json_to_optional<bool>(Json(), RvalueJsonConverter{calls});
    ASSERT_TRUE(empty);
    EXPECT_FALSE(*empty);
    EXPECT_EQ(calls, 0);
    auto present = json_to_optional<bool>(Json(false), RvalueJsonConverter{calls});
    ASSERT_TRUE(present);
    ASSERT_TRUE(*present);
    EXPECT_FALSE(**present);
    EXPECT_EQ(calls, 1);
    auto invalid = json_to_optional<bool>(Json("not a bool"), fromJson);
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<JsonException>());
    EXPECT_EQ(calls, 2);

    auto toJson = [&calls](bool value) {
        ++calls;
        return Json(value);
    };
    auto absentJson = json_from_optional(std::optional<bool>{}, toJson);
    ASSERT_TRUE(absentJson);
    EXPECT_TRUE(absentJson->is_null());
    EXPECT_EQ(calls, 2);
    auto falseJson = json_from_optional(std::optional<bool>{false}, toJson);
    ASSERT_TRUE(falseJson);
    EXPECT_EQ(*falseJson, Json(false));
    EXPECT_EQ(calls, 3);
}

TEST(JsonTest, OptionalConvertersPreserveErrorsWithoutFlatteningOtherValues) {
    std::function<std::expected<bool, StarException>(Json const&)> reader;
    auto empty = json_to_optional<bool>(Json(), reader);
    ASSERT_TRUE(empty);
    EXPECT_FALSE(*empty);
    auto missingReader = json_to_optional<bool>(Json(false), reader);
    ASSERT_FALSE(missingReader);
    EXPECT_TRUE(missingReader.error().is<JsonException>());

    std::function<std::expected<Json, StarException>(bool)> writer;
    auto absentJson = json_from_optional(std::optional<bool>{}, writer);
    ASSERT_TRUE(absentJson);
    EXPECT_TRUE(absentJson->is_null());
    auto missingWriter = json_from_optional(std::optional<bool>{false}, writer);
    ASSERT_FALSE(missingWriter);
    EXPECT_TRUE(missingWriter.error().is<JsonException>());

    auto rejected =
        json_to_optional<bool>(Json(false), [](Json const&) -> std::expected<bool, StarException> {
            return std::unexpected(OutOfRangeException("Rejected conversion"));
        });
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<OutOfRangeException>());
    auto rejectedJson =
        json_from_optional(std::optional<bool>{false},
                           [](bool) -> std::expected<Json, StarException> {
                               return std::unexpected(OutOfRangeException("Rejected conversion"));
                           });
    ASSERT_FALSE(rejectedJson);
    EXPECT_TRUE(rejectedJson.error().is<OutOfRangeException>());

    auto derivedError =
        json_to_optional<bool>(Json(false), [](Json const&) -> std::expected<bool, JsonException> {
            return std::unexpected(JsonException("Rejected conversion"));
        });
    ASSERT_FALSE(derivedError);
    EXPECT_TRUE(derivedError.error().is<JsonException>());

    auto ordinary = json_to_optional<JsonValueWithError>(Json(false), [](Json const&) {
        return JsonValueWithError{17};
    });
    ASSERT_TRUE(ordinary);
    ASSERT_TRUE(*ordinary);
    EXPECT_EQ((**ordinary).value, 17);
}

TEST(JsonTest, ImplicitSharing) {
    Json map1 = JsonObject{{"foo", 1}, {"bar", 10}};

    Json map2 = JsonObject{{"foo", 5}, {"bar", 50}};

    std::swap(map1, map2);
    Json map3 = map1;
    map1 = map2;
    map2 = map3;

    auto result1 = map1.get("foo");
    ASSERT_TRUE(result1);
    EXPECT_EQ((*result1), 1);
    auto result2 = map2.get("bar");
    ASSERT_TRUE(result2);
    EXPECT_EQ((*result2), 50);
}

TEST(JsonTest, Merging) {
    JsonObject a{{"I", "feel"}, {"friendly", "now"}};
    JsonObject b{{"hello", "there"}, {"leg", "friend"}};
    JsonObject c{{"hello", "you"}, {"leg", "fiend"}};
    JsonObject d{{"goodbye", "you"}, {"friendly", "leg"}};

    Json merged = json_merge(a, b, c, d);

    auto result7 = merged.get("I");
    ASSERT_TRUE(result7);
    EXPECT_EQ((*result7), "feel");
    auto result8 = merged.get("hello");
    ASSERT_TRUE(result8);
    EXPECT_EQ((*result8), "you");
    auto result9 = merged.get("friendly");
    ASSERT_TRUE(result9);
    EXPECT_EQ((*result9), "leg");
    auto result10 = merged.get("leg");
    ASSERT_TRUE(result10);
    EXPECT_EQ((*result10), "fiend");

    Json e = JsonObject();
    auto result11 = e.set("1", 2);
    ASSERT_TRUE(result11);
    e = (*result11);
    auto result12 = e.set_all({{"a", "b"}, {"c", "d"}});
    ASSERT_TRUE(result12);
    e = (*result12);
    Json f = JsonObject{{"1", 2}, {"a", "b"}, {"c", "d"}};

    EXPECT_EQ(e, f);

    Json g = JsonObject{{"a", "a"}, {"sub", JsonObject()}};
    auto result13 = g.set_path("sub.field", 1);
    ASSERT_TRUE(result13);
    g = (*result13);
    auto result14 = g.set_path("sub.field2", 2);
    ASSERT_TRUE(result14);
    g = (*result14);
    auto result15 = g.erase_path("sub.field2");
    ASSERT_TRUE(result15);
    g = (*result15);
    Json h = JsonObject{{"a", "a"}, {"sub", JsonObject{{"field", 1}}}};
    EXPECT_EQ(g, h);
}

TEST(JsonTest, Unicode) {
    auto result16 = Json::parse("{ \"first\" : \"日本語\", \"second\" : \"foobar\\u0019\" }");
    ASSERT_TRUE(result16);
    Json v = (*result16);
    auto result17 = v.get<String>("first");
    ASSERT_TRUE(result17);
    EXPECT_EQ((*result17), String("日本語"));
    auto result18 = v.get("second");
    ASSERT_TRUE(result18);
    auto result19 = (*result18).repr();
    ASSERT_TRUE(result19);
    EXPECT_EQ((*result19), String("\"foobar\\u0019\""));

    auto result20 = v.print_json();
    ASSERT_TRUE(result20);
    String json = (*result20);
    auto result21 = Json::parse_json(json);
    ASSERT_TRUE(result21);
    Json v2 = (*result21);
    auto result22 = v2.get<String>("first");
    ASSERT_TRUE(result22);
    EXPECT_EQ((*result22), String("日本語"));

    EXPECT_EQ(v, v2);

    auto result23 = Json::parse("\"\\ud83d\\ude00\"");
    ASSERT_TRUE(result23);
    EXPECT_EQ(Json("😀"), (*result23));
    auto result25 = (*result23).as<String>();
    ASSERT_TRUE(result25);
    auto result26 = (*result25).size();
    ASSERT_TRUE(result26);
    EXPECT_EQ((*result26), 1u);
}

TEST(JsonTest, UnicodeEscapesValidateEveryAsciiHexDigit) {
    for (char digit : std::string_view("0123456789abcdefABCDEF")) {
        unsigned value =
            digit <= '9' ? digit - '0' : (digit <= 'F' ? digit - 'A' : digit - 'a') + 10;
        for (std::size_t position = 0; position < 4; ++position) {
            std::string text = R"("\u0000")";
            text[3 + position] = digit;
            auto parsed = Json::parse(String(text));
            ASSERT_TRUE(parsed) << text;
            char32_t expected = static_cast<char32_t>(value << (4 * (3 - position)));
            char bytes[4];
            auto width = utf8_encode_char(std::span<char>(bytes), expected);
            ASSERT_TRUE(width);
            EXPECT_EQ(*parsed, Json(String(std::string_view(bytes, *width))));
            std::u32string wide(text.begin(), text.end());
            auto generic = input_utf32_json(wide.begin(), wide.end(), JsonParseType::Value);
            ASSERT_TRUE(generic);
            EXPECT_EQ(*generic, *parsed);
        }
    }
    for (char invalid : std::string_view("gGzZ/:@`+-_ ")) {
        for (std::size_t position = 0; position < 4; ++position) {
            std::string text = R"("\u1234")";
            text[3 + position] = invalid;
            auto parsed = Json::parse(String(text));
            ASSERT_FALSE(parsed) << text;
            EXPECT_TRUE(parsed.error().is<JsonParsingException>());
            std::list<char> bytes(text.begin(), text.end());
            auto generic = input_utf8_json(bytes.begin(), bytes.end(), JsonParseType::Value);
            EXPECT_FALSE(generic) << text;
        }
    }
    auto allInvalid = Json::parse(R"("\uGGGG")");
    EXPECT_FALSE(allInvalid);
    auto interiorInvalid = Json::parse(R"("\u12g4")");
    EXPECT_FALSE(interiorInvalid);
}

TEST(JsonTest, UnicodeEscapeTruncationAndSurrogateContracts) {
    for (std::string_view text :
         {R"("\u)", R"("\u0)", R"("\u00)", R"("\u000)", R"("\u")", R"("\u1")", R"("\u12")",
          R"("\u123")", R"("\uD83D")", R"("\uD83D\u)", R"("\uD83D\uDE0")", R"("\uD83D\u0041")",
          R"("\uD83D\uDE0g")", R"("\u１２３４")"}) {
        auto parsed = Json::parse(String(text));
        EXPECT_FALSE(parsed) << text;
        std::u32string wide;
        ASSERT_TRUE(for_each_codepoint(text, [&](char32_t point, std::size_t, std::size_t) {
            wide += point;
        }));
        auto generic = input_utf32_json(wide.begin(), wide.end(), JsonParseType::Value);
        EXPECT_FALSE(generic) << text;
    }
    for (std::string_view text : {R"("\uD83D\uDE00")", R"("\ud83d\ude00")"}) {
        auto parsed = Json::parse(String(text));
        ASSERT_TRUE(parsed);
        EXPECT_EQ(*parsed, Json("😀"));
    }
    // Isolated trail surrogates remain accepted by the permissive project codec.
    auto trail = Json::parse(R"("\uDC00")");
    ASSERT_TRUE(trail);
    EXPECT_EQ(*trail, Json(String(std::string_view("\xed\xb0\x80", 3))));
}

TEST(JsonTest, UnicodeEscapeErrorsStopBeforeSuffixOrStringCallbacks) {
    struct RejectStrings : JsonBuilderStream {
        unsigned calls = 0;
        std::expected<void, StarException> put_string(std::span<char32_t const>) override {
            ++calls;
            return std::unexpected(JsonException("rejected string"));
        }
    };
    for (auto text : {std::u32string_view(U"[\"\\uGGGG\",\"later\"]"),
                      std::u32string_view(U"[\"\\u12g4\",\"later\"]")}) {
        RejectStrings stream;
        JsonParser<std::u32string_view::const_iterator> parser(stream);
        auto parsed = parser.parse(text.begin(), text.end());
        ASSERT_FALSE(parsed);
        EXPECT_TRUE(parsed.error().is<JsonParserException>());
        EXPECT_FALSE(parsed.error().is<JsonException>());
        EXPECT_EQ(stream.calls, 0u);
    }
    std::u32string_view text = U"[\"\\u0061\",\"\\uGGGG\"]";
    RejectStrings stream;
    JsonParser<std::u32string_view::const_iterator> parser(stream);
    auto parsed = parser.parse(text.begin(), text.end());
    ASSERT_FALSE(parsed);
    EXPECT_TRUE(parsed.error().is<JsonException>());
    EXPECT_FALSE(parsed.error().is<JsonParserException>());
    EXPECT_EQ(stream.calls, 1u);

    for (std::string_view invalid :
         {"\"\\uG\xff\"", "\"\\u12g4 \xff\"", "\"\\uD83D\\uDE0g\xff\""}) {
        auto rejected = Json::parse(String(invalid));
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().is<JsonParsingException>());
        EXPECT_FALSE(rejected.error().is<UnicodeException>());
    }
}

TEST(JsonTest, WriterRejectsInvalidCodepointWithoutFallbackEscape) {
    std::u32string output;
    JsonWriter<std::back_insert_iterator<std::u32string>> writer(std::back_inserter(output));
    std::array<char32_t, 2> invalid{0x110000, U'x'};
    auto written = writer.put_string(invalid);
    ASSERT_FALSE(written);
    EXPECT_TRUE(written.error().is<UnicodeException>());
    EXPECT_EQ(output, U"\"");
    std::string utf8Output;
    JsonWriter<std::back_insert_iterator<std::string>, true> utf8Writer(
        std::back_inserter(utf8Output));
    auto utf8Written = utf8Writer.put_string(invalid);
    ASSERT_FALSE(utf8Written);
    EXPECT_TRUE(utf8Written.error().is<UnicodeException>());
    EXPECT_EQ(utf8Output, "\"");
}

TEST(JsonTest, UnicodeFile) {
    auto result27 = Json::parse("{ \"first\" : \"日本語\", \"second\" : \"foobar\\u0019\" }");
    ASSERT_TRUE(result27);
    Json v = (*result27);
    RandomService random(0);
    auto result31 = File::temporary_file_name(random);
    ASSERT_TRUE(result31);
    String file = (*result31);
    auto finallyGuard = make_scope_exit([&file]() { EXPECT_TRUE(File::remove(file)); });

    auto result32 = v.print_json();
    ASSERT_TRUE(result32);
    auto result33 = File::write_file((*result32), file);
    ASSERT_TRUE(result33);
    auto result34 = File::read_file_string(file);
    ASSERT_TRUE(result34);
    auto result35 = Json::parse_json((*result34));
    ASSERT_TRUE(result35);
    Json v2 = (*result35);
    EXPECT_EQ(v, v2);
}

TEST(JsonTest, JsonParsingEdge) {
    auto isValidFragment = [](String const& json) -> bool {
        auto result = Json::parse(json);
        if (!result)
            EXPECT_TRUE(result.error().is<JsonParsingException>());
        return result.has_value();
    };

    auto isValidJson = [](String const& json) -> bool {
        auto result = Json::parse_json(json);
        if (!result)
            EXPECT_TRUE(result.error().is<JsonParsingException>());
        return result.has_value();
    };

    EXPECT_TRUE(isValidFragment(" \t 0.0 "));
    EXPECT_TRUE(isValidFragment("-0.0\t "));
    EXPECT_FALSE(isValidFragment("-.0"));
    EXPECT_FALSE(isValidFragment("00.0"));

    EXPECT_FALSE(isValidJson(" 0.0"));
    EXPECT_FALSE(isValidJson("true"));
    EXPECT_TRUE(isValidJson("\t[]"));
    EXPECT_TRUE(isValidJson(" {} "));
}

TEST(JsonTest, CommentHeavyParsingRetainsValuesAndUnicodeValidation) {
    std::string text = "\xef\xbb\xbf";
    for (unsigned i = 0; i < 256; ++i)
        text += " \t/* 水😀\n ** nested-looking /* text */ // é\n";
    text += R"JSON({
    /* before key */ "values" /* before colon */ : /* before value */
    [1 /* before comma */, // before next value
     -2.5e+1, /* before null */ null],
    "text": "水😀" // before closing object
  } /* after document */)JSON";
    auto parsed = Json::parse_json(String(text));
    ASSERT_TRUE(parsed);
    EXPECT_EQ(*parsed,
              (Json{JsonObject{{"values", JsonArray{1, -25.0, Json()}}, {"text", "水😀"}}}));

    // Discarding comment text must still decode every visited codepoint.
    auto invalid = Json::parse_json(String(std::string_view("[0] /*\xff*/", 9)));
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<UnicodeException>());
}

TEST(JsonTest, TokenFailuresRetainCodepointPositions) {
    struct Failure {
        std::string_view input;
        std::string_view position;
    };
    for (auto const& failure :
         std::array<Failure, 5>{Failure{"[\n /*水\n*/ 1,\n /x]", "4:3"},
                                Failure{"[\n /*水*/ 1,\n ]", "3:2"}, Failure{"/*水\nabc", "2:4"},
                                Failure{"[\n 1e+,\n 2]", "2:5"},
                                Failure{"[\n \"水😀\", /x]", "2:9"}}) {
        auto parsed = Json::parse(String(failure.input));
        ASSERT_FALSE(parsed);
        EXPECT_TRUE(parsed.error().is<JsonParsingException>());
        auto diagnostic = Star::print_exception(parsed.error(), false);
        EXPECT_NE(diagnostic.find(Star::format("Error parsing json at {}", failure.position)),
                  std::string::npos);
    }
}

TEST(JsonTest, NumericParsingPreservesFullTokenRangeSemantics) {
    // The existing lexical policy accepts fully consumed range errors: an
    // overflowed integer keeps its value-initialized zero, not a clamped value.
    for (std::string_view text :
         std::array<std::string_view,
                    3>{"9223372036854775808", "-9223372036854775809",
                       "999999999999999999999999999999999999999999999999999999999999999999"}) {
        auto parsed = Json::parse(String(text));
        ASSERT_TRUE(parsed);
        EXPECT_EQ(parsed->type(), Json::Type::Int);
        auto value = parsed->as<std::int64_t>();
        ASSERT_TRUE(value);
        EXPECT_EQ(*value, 0);
    }

    // Pinned libc++ writes signed infinity/zero on floating range errors.
    // Inspect the representation, not fast-math-sensitive floating predicates.
    for (auto const& [text, bits] : std::array<std::pair<std::string_view, std::uint64_t>, 6>{
             {{"1e99999", 0x7ff0000000000000},
              {"-1e99999", 0xfff0000000000000},
              {"1e-99999", 0x0000000000000000},
              {"-1e-99999", 0x8000000000000000},
              {"1.", 0x3ff0000000000000},
              {"-0.", 0x8000000000000000}}}) {
        auto parsed = Json::parse(String(text));
        ASSERT_TRUE(parsed);
        EXPECT_EQ(parsed->type(), Json::Type::Float);
        auto value = parsed->as<double>();
        ASSERT_TRUE(value);
        std::uint64_t actual;
        std::memcpy(&actual, &*value, sizeof(actual));
        EXPECT_EQ(actual, bits);
    }

    for (std::string_view text : std::array<std::string_view, 5>{"1e", "1e+", "1.e-", "-", "-.0"}) {
        auto parsed = Json::parse(String(text));
        ASSERT_FALSE(parsed);
        EXPECT_TRUE(parsed.error().is<JsonParsingException>());
    }
}

TEST(JsonTest, LazyUtf8PreservesFirstError) {
    auto syntaxError = Json::parse(String(std::string_view("! \xff", 3)));
    ASSERT_FALSE(syntaxError);
    EXPECT_TRUE(syntaxError.error().is<JsonParsingException>());
    EXPECT_FALSE(syntaxError.error().is<UnicodeException>());

    auto decodeError = Json::parse(String(std::string_view("1 \xff", 3)));
    ASSERT_FALSE(decodeError);
    EXPECT_TRUE(decodeError.error().is<UnicodeException>());
    EXPECT_FALSE(decodeError.error().is<JsonParsingException>());

    for (auto text : {std::string_view("/x \xff", 4), std::string_view("[1e+ \xff]", 7)}) {
        auto firstError = Json::parse(String(text));
        ASSERT_FALSE(firstError);
        EXPECT_TRUE(firstError.error().is<JsonParsingException>());
        EXPECT_FALSE(firstError.error().is<UnicodeException>());
    }
    // A malformed codepoint needed to finish the numeric token is visited
    // before the builder can diagnose its incomplete exponent.
    auto numericDecodeError = Json::parse(String(std::string_view("[1e+\xff]", 6)));
    ASSERT_FALSE(numericDecodeError);
    EXPECT_TRUE(numericDecodeError.error().is<UnicodeException>());

    auto valid = Json::parse(R"({"valid":true})");
    ASSERT_TRUE(valid);
    EXPECT_EQ(*valid, (Json{JsonObject{{"valid", true}}}));
}

TEST(JsonTest, Utf8TokensMatchGenericInputAcrossEscapesAndSequence) {
    struct Input {
        std::string_view text;
        JsonParseType type;
        Json expected;
    };
    for (auto const& input : std::array<
             Input,
             3>{Input{R"({"ASCII":"plain","水😀":"é水😀","escaped\u006b":"水\n\uD83D\uDE00"})",
                      JsonParseType::Value,
                      JsonObject{{"ASCII", "plain"}, {"水😀", "é水😀"}, {"escapedk", "水\n😀"}}},
                Input{R"(["","ASCII","é水😀","水\\尾","\u0000水"])", JsonParseType::Top,
                      JsonArray{"", "ASCII", "é水😀", "水\\尾",
                                String(std::string_view("\0水", 4))}},
                Input{R"("ASCII" "水😀" "水\n\uD83D\uDE00" tail)", JsonParseType::Sequence,
                      JsonArray{"ASCII", "水😀", "水\n😀", "tail"}}}) {
        auto contiguous = input_utf8_json(input.text.begin(), input.text.end(), input.type);
        std::list<char> bytes(input.text.begin(), input.text.end());
        auto generic = input_utf8_json(bytes.begin(), bytes.end(), input.type);
        ASSERT_TRUE(contiguous);
        ASSERT_TRUE(generic);
        EXPECT_EQ(*contiguous, input.expected);
        EXPECT_EQ(*generic, input.expected);
    }
}

TEST(JsonTest, Utf8StringRunsTrackRawNewlinesAndStopAtNul) {
    using namespace std::string_view_literals;
    auto valid = Json::parse_json(String("[\"abc水\né\txyz\",\"abc水\né\txyz\\n\"]"sv));
    ASSERT_TRUE(valid);
    EXPECT_EQ(*valid, (JsonArray{"abc水\né\txyz", "abc水\né\txyz\n"}));

    for (auto [input, unicode] : std::array<std::pair<std::string_view, bool>, 3>{
             {{"[\"alpha水é\nxyz水abc\xff\"]"sv, true},
              {"[\"alpha水é\nxyz水abc\0\xff\"]"sv, false},
              {"[\"alpha水é\n水é\txyz\\q\xff\"]"sv, false}}}) {
        auto result = input_utf8_json(input.begin(), input.end(), JsonParseType::Top);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().is<UnicodeException>(), unicode);
        EXPECT_EQ(result.error().is<JsonParsingException>(), !unicode);
        auto diagnostic = Star::print_exception(result.error(), false);
        EXPECT_NE(diagnostic.find("Error parsing json at 2:8"), std::string::npos);
    }
}

TEST(JsonTest, Utf8StringBoundariesPreserveFirstError) {
    struct RejectStrings : JsonBuilderStream {
        std::expected<void, StarException> put_string(std::span<char32_t const>) override {
            return std::unexpected(JsonException("rejected string"));
        }
        std::expected<void, StarException> put_string_utf8(std::string_view bytes) override {
            return JsonStream::put_string_utf8(bytes);
        }
    };
    for (auto const& [text, unicode] : std::array<std::pair<std::string_view, bool>, 3>{
             {{"\"水\"\xff", true}, {"[\"水\", \xff]", false}, {"[\"水\\n\", \xff]", false}}}) {
        auto parsed =
            input_utf8_json<std::string_view::const_iterator, RejectStrings>(text.begin(),
                                                                             text.end(),
                                                                             JsonParseType::Value);
        ASSERT_FALSE(parsed);
        EXPECT_EQ(parsed.error().is<UnicodeException>(), unicode);
        EXPECT_EQ(parsed.error().is<JsonException>(), !unicode);
    }
    // Invalid escape syntax wins before an unvisited malformed UTF-8 suffix.
    auto escape = Json::parse(String(std::string_view("\"水\\q \xff\"")));
    ASSERT_FALSE(escape);
    EXPECT_TRUE(escape.error().is<JsonParsingException>());
    EXPECT_FALSE(escape.error().is<UnicodeException>());
}

TEST(JsonTest, Types) {
    Json v;
    EXPECT_EQ(v.type(), Json::Type::Null);
    v = 0;
    EXPECT_EQ(v.type(), Json::Type::Int);
    v = 0.0;
    EXPECT_EQ(v.type(), Json::Type::Float);
    v = true;
    EXPECT_EQ(v.type(), Json::Type::Bool);
    v = "";
    EXPECT_EQ(v.type(), Json::Type::String);
    v = JsonArray();
    EXPECT_EQ(v.type(), Json::Type::Array);
    v = JsonObject();
    EXPECT_EQ(v.type(), Json::Type::Object);
}

TEST(JsonTest, NumericOutputPreservesIntegerExtrema) {
    Json numbers = JsonArray{std::numeric_limits<std::int64_t>::min(),
                             std::numeric_limits<std::int64_t>::max(), 0, -1};
    auto text = numbers.repr();
    ASSERT_TRUE(text);
    EXPECT_EQ(*text, "[-9223372036854775808,9223372036854775807,0,-1]");

    auto parsed = Json::parse_json(*text);
    ASSERT_TRUE(parsed);
    EXPECT_EQ(*parsed, numbers);
}

TEST(JsonTest, NumericOutputPreservesFloatingBoundaries) {
    Json numbers = JsonArray{0.0,
                             std::bit_cast<double>(std::uint64_t{0x8000000000000000}),
                             1.5,
                             1e100,
                             1e-100,
                             std::numeric_limits<double>::max(),
                             std::numeric_limits<double>::lowest(),
                             std::numeric_limits<double>::min(),
                             std::numeric_limits<double>::denorm_min()};
    auto text = numbers.repr();
    ASSERT_TRUE(text);
    EXPECT_EQ(*text, "[0,-0,1.5,1e+100,1e-100,1.7976931348623157e+308,-1.7976931348623157e+308,"
                     "2.2250738585072014e-308,5e-324]");
}

TEST(JsonTest, NumericOutputPreservesNonfiniteSpellings) {
    Json numbers = JsonArray{std::bit_cast<double>(std::uint64_t{0x7ff0000000000000}),
                             std::bit_cast<double>(std::uint64_t{0xfff0000000000000}),
                             std::bit_cast<double>(std::uint64_t{0x7ff8000000000000})};
    auto text = numbers.repr();
    ASSERT_TRUE(text);
    // Preserve the existing spellings, even though strict JSON cannot parse them.
    EXPECT_EQ(*text, "[inf,-inf,nan]");
}

TEST(JsonTest, NumericStreamPreservesKindsAndSignedZero) {
    JsonArray numbers{std::numeric_limits<std::int64_t>::min(),
                      std::numeric_limits<std::int64_t>::max(),
                      0,
                      0.0,
                      std::bit_cast<double>(std::uint64_t{0x8000000000000000}),
                      std::numeric_limits<double>::max(),
                      std::numeric_limits<double>::denorm_min()};
    for (auto const& number : numbers) {
        JsonBuilderStream sink;
        auto written = JsonStreamer<Json>::to_json_stream(number, sink, false);
        ASSERT_TRUE(written);
        auto rebuilt = sink.take_top();
        ASSERT_TRUE(rebuilt);
        EXPECT_EQ(rebuilt->type(), number.type());
        if (number.type() == Json::Type::Int) {
            auto original = number.as<std::int64_t>();
            auto actual = rebuilt->as<std::int64_t>();
            ASSERT_TRUE(original);
            ASSERT_TRUE(actual);
            EXPECT_EQ(*actual, *original);
        } else {
            auto original = number.as<double>();
            auto actual = rebuilt->as<double>();
            ASSERT_TRUE(original);
            ASSERT_TRUE(actual);
            EXPECT_EQ(std::bit_cast<std::uint64_t>(*actual),
                      std::bit_cast<std::uint64_t>(*original));
        }
    }
}

TEST(JsonTest, StreamCallbacksCanReplaceSourceWithoutInvalidatingPayload) {
    struct ResettingBuilder : JsonBuilderStream {
        explicit ResettingBuilder(Json& source) : source_(source) {}

        std::expected<void, StarException> begin_array() override {
            source_ = Json();
            return JsonBuilderStream::begin_array();
        }

        std::expected<void, StarException> begin_object() override {
            source_ = Json();
            return JsonBuilderStream::begin_object();
        }

        std::expected<void, StarException> put_string_utf8(std::string_view text) override {
            source_ = Json();
            return JsonBuilderStream::put_string_utf8(text);
        }
    private:
        Json& source_;
    };

    for (std::string_view input : {R"({"nested":[7,"café"]})", R"([{"nested":"café"}])",
                                   R"("a string longer than the small-string optimization")"}) {
        auto source = Json::parse(String(input));
        ASSERT_TRUE(source);
        ASSERT_TRUE(source->unique());
        ResettingBuilder stream(*source);
        ASSERT_TRUE(JsonStreamer<Json>::to_json_stream(*source, stream, true));
        EXPECT_TRUE(source->is_null());
        auto rebuilt = stream.take_top();
        ASSERT_TRUE(rebuilt);
        auto output = rebuilt->repr(0, true);
        ASSERT_TRUE(output);
        EXPECT_EQ(*output, input);
    }
}

TEST(JsonTest, StandaloneObjectMemberSurvivesReplacementDuringTextOutput) {
    JsonObject object{{"items", JsonArray{1, JsonObject{{"label", "original"}}}}};
    struct ReplaceMember : JsonBuilderStream {
        explicit ReplaceMember(Json& member) : member(member) {}
        std::expected<void, StarException> begin_array() override {
            member = Json("replacement");
            return JsonBuilderStream::begin_array();
        }
        Json& member;
    } stream(object["items"]);
    ASSERT_TRUE(JsonStreamer<Json>::stream_object(object, stream, false));
    EXPECT_EQ(object["items"], Json("replacement"));
    auto rebuilt = stream.take_top();
    ASSERT_TRUE(rebuilt);
    EXPECT_EQ(*rebuilt, (JsonObject{{"items", JsonArray{1, JsonObject{{"label", "original"}}}}}));
}

TEST(JsonTest, NumericOutputStopsAtFirstSinkError) {
    struct Sink {
        std::u32string& prefix;
        std::size_t& calls;
        std::size_t limit;

        std::expected<void, StarException> push(char32_t c) {
            ++calls;
            if (prefix.size() == limit)
                return std::unexpected(JsonException("numeric sink failure"));
            prefix.push_back(c);
            return {};
        }
    };

    JsonArray numbers{std::numeric_limits<std::int64_t>::min(), std::numeric_limits<double>::max()};
    for (auto const& number : numbers) {
        for (std::size_t limit : {std::size_t{1}, std::size_t{6}}) {
            std::u32string prefix;
            std::size_t calls = 0;
            // The invalid string must not replace the earlier numeric sink failure.
            Json input = JsonArray{number, String(std::string_view("\xff", 1))};
            auto written = output_utf32_json(input, Sink{prefix, calls, limit}, 0, false);
            ASSERT_FALSE(written);
            EXPECT_TRUE(written.error().is<JsonException>());
            EXPECT_FALSE(written.error().is<UnicodeException>());
            EXPECT_EQ(calls, limit + 1);
            EXPECT_EQ(prefix.size(), limit);
            if (limit == 1)
                EXPECT_EQ(prefix, U"[");
            else if (number.type() == Json::Type::Int)
                EXPECT_EQ(prefix, U"[-9223");
            else
                EXPECT_EQ(prefix, U"[1.797");
        }
    }
}

TEST(JsonTest, Utf8OutputPreservesExactEscapesUnicodeAndFormatting) {
    String controls(std::string_view("A\0\1\b\f\n\r\t\"\\", 10));
    Json input = JsonObject{{"é", 1}, {"a", JsonArray{controls, "é水😀", Json(), true}}};
    std::string escaped = "\"A\\u0000\\u0001\\b\\f\\n\\r\\t\\\"\\\\\"";
    std::string compact = "{\"a\":[" + escaped + ",\"é水😀\",null,true],\"é\":1}";
    std::string pretty = "{\n  \"a\" : [" + escaped + ", \"é水😀\", null, true],\n  \"é\" : 1\n}";
    JsonBuilderStream builder;
    auto streamed = JsonStreamer<Json>::to_json_stream(input, builder, true);
    ASSERT_TRUE(streamed);
    auto rebuilt = builder.take_top();
    ASSERT_TRUE(rebuilt);
    EXPECT_EQ(*rebuilt, input);
    for (int indentation : {0, 2}) {
        auto repr = input.repr(indentation, true);
        ASSERT_TRUE(repr);
        EXPECT_EQ(repr->utf8(), indentation == 0 ? compact : pretty);
        auto parsed = Json::parse_json(*repr);
        ASSERT_TRUE(parsed);
        EXPECT_EQ(*parsed, input);
        for (bool sort : {false, true}) {
            String wideOutput;
            auto wide =
                output_utf32_json(input, JsonStringOutputIterator(wideOutput), indentation, sort);
            ASSERT_TRUE(wide);
            std::string byteOutput;
            auto bytes = output_utf8_json(input, std::back_inserter(byteOutput), indentation, sort);
            ASSERT_TRUE(bytes);
            EXPECT_EQ(byteOutput, wideOutput.utf8());
            std::string appendedOutput;
            auto appended = output_utf8_json(input, JsonUtf8StringOutputIterator(appendedOutput),
                                             indentation, sort);
            ASSERT_TRUE(appended);
            EXPECT_EQ(appendedOutput, wideOutput.utf8());
        }
    }
}

TEST(JsonTest, Utf8EscapedKeysValidateBeforeIndentAndDispatchToStringOverride) {
    using namespace std::string_view_literals;
    struct Writer : JsonWriter<JsonUtf8StringOutputIterator, true, true> {
        using JsonWriter::JsonWriter;
        std::expected<void, StarException> put_string_utf8(std::string_view text) override {
            EXPECT_EQ(text, "水\0tail"sv);
            return JsonWriter::put_string_utf8("a\"水\\b\0c"sv);
        }
    };
    std::string output;
    Writer writer{JsonUtf8StringOutputIterator(output), 2};
    ASSERT_TRUE(writer.begin_object());
    auto invalid = writer.object_key_utf8("水\0\xff"sv);
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<UnicodeException>());
    EXPECT_EQ(output, "{");
    ASSERT_TRUE(writer.object_key_utf8("水\0tail"sv));
    EXPECT_EQ(output, "{\n  \"a\\\"水\\\\b\\u0000c\" ");
}

TEST(JsonTest, Utf8OutputValidatesCurrentStringBeforeWriting) {
    struct Sink {
        std::string& prefix;
        std::size_t& calls;
        std::expected<void, StarException> push(char c) {
            ++calls;
            prefix.push_back(c);
            return std::unexpected(JsonException("unexpected output callback"));
        }
    };
    for (auto const& invalid :
         {String(std::string_view("valid\xff", 6)), String(std::string_view("valid\0\xff", 7)),
          String(std::string_view("valid\xe2\x82", 7)),
          String(std::string_view("valid\xc0\x80", 7)),
          String(std::string_view("valid\xf4\x90\x80\x80", 9))}) {
        std::string prefix;
        std::size_t calls = 0;
        auto written = output_utf8_json(Json(invalid), Sink{prefix, calls}, 2, false);
        ASSERT_FALSE(written);
        EXPECT_TRUE(written.error().is<UnicodeException>());
        EXPECT_EQ(calls, 0u);
        EXPECT_TRUE(prefix.empty());

        // A genuine UTF-32 builder must also receive no partial string callback.
        struct Builder : JsonBuilderStream {
            std::size_t strings = 0;
            std::expected<void, StarException> put_string(std::span<char32_t const> text) override {
                ++strings;
                return JsonBuilderStream::put_string(text);
            }
            std::expected<void, StarException> put_string_utf8(std::string_view bytes) override {
                return JsonStream::put_string_utf8(bytes);
            }
        } builder;
        auto built = JsonStreamer<Json>::to_json_stream(Json(invalid), builder, false);
        ASSERT_FALSE(built);
        EXPECT_TRUE(built.error().is<UnicodeException>());
        EXPECT_EQ(builder.strings, 0u);
    }
}

TEST(JsonTest, Utf8OutputPreservesFirstSinkErrorBeforeInvalidLaterValues) {
    struct Sink {
        std::string& prefix;
        std::size_t& calls;
        std::size_t limit;
        std::expected<void, StarException> push(char c) {
            ++calls;
            if (prefix.size() == limit)
                return std::unexpected(JsonException("UTF-8 sink failure"));
            prefix.push_back(c);
            return {};
        }
    };
    Json input = JsonArray{"é水😀", String(std::string_view("bad\xff", 4))};
    std::string validPrefix = "[\"é水😀\",";
    for (std::size_t limit = 0; limit < validPrefix.size(); ++limit) {
        std::string prefix;
        std::size_t calls = 0;
        auto written = output_utf8_json(input, Sink{prefix, calls, limit}, 0, false);
        ASSERT_FALSE(written);
        EXPECT_TRUE(written.error().is<JsonException>());
        EXPECT_FALSE(written.error().is<UnicodeException>());
        EXPECT_EQ(calls, limit + 1);
        EXPECT_EQ(prefix, validPrefix.substr(0, limit));
    }
    for (Json const& invalid :
         {input, Json(JsonObject{{String(std::string_view("key\0\xff", 5)), 1}})}) {
        std::string prefix;
        std::size_t calls = 0;
        auto written = output_utf8_json(invalid, Sink{prefix, calls, 100}, 2, true);
        ASSERT_FALSE(written);
        EXPECT_TRUE(written.error().is<UnicodeException>());
        // Invalid keys are checked after '{', but before indentation or quotes.
        if (invalid.type() == Json::Type::Object) {
            EXPECT_EQ(prefix, "{");
            EXPECT_EQ(calls, 1u);
        } else {
            EXPECT_EQ(prefix, validPrefix);
        }
    }
}

TEST(JsonTest, CheckedTextPreservesEscapesNumbersAndFailurePrefix) {
    Json input = JsonArray{String(std::string_view("a\0b\n", 4)),
                           "é水😀",
                           Json(std::int64_t(-9223372036854775807ll - 1)),
                           Json(1.2345678901234567),
                           true,
                           Json()};
    auto expected = input.repr();
    ASSERT_TRUE(expected);
    TextBuffer output;
    output.append("prefix:");
    auto written = write_text(output, input);
    static_assert(std::same_as<decltype(written), std::expected<void, StarException>>);
    ASSERT_TRUE(written);
    EXPECT_EQ(output.view(), std::string("prefix:") + expected->utf8());

    TextBuffer invalidOutput;
    invalidOutput.append("prefix:");
    auto invalid =
        write_text(invalidOutput, Json(JsonArray{1, String(std::string_view("bad\xff", 4)), 2}));
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<UnicodeException>());
    EXPECT_EQ(invalidOutput.view(), "prefix:[1,");
}

TEST(JsonTest, Utf8WhitespaceValidatesBeforeOutputAndPreservesBytes) {
    std::string output = "prefix";
    JsonWriter<JsonUtf8StringOutputIterator, true> writer{JsonUtf8StringOutputIterator(output)};
    auto invalid = writer.put_whitespace_utf8(std::string_view(" /*水*/\xff"));
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<UnicodeException>());
    EXPECT_EQ(output, "prefix");
    auto valid = writer.put_whitespace_utf8(" /*水😀*/\n\t");
    ASSERT_TRUE(valid);
    EXPECT_EQ(output, "prefix /*水😀*/\n\t");

    // The default UTF-32 adapter also validates completely before its callback.
    struct Builder : JsonBuilderStream {
        std::u32string whitespace;
        std::expected<void, StarException> put_whitespace(std::span<char32_t const> text) override {
            whitespace.append(text.data(), text.size());
            return {};
        }
    } builder;
    auto rejected = builder.put_whitespace_utf8(std::string_view(" /*水*/\xff"));
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<UnicodeException>());
    EXPECT_TRUE(builder.whitespace.empty());
    auto accepted = builder.put_whitespace_utf8(" /*水😀*/\n\t");
    ASSERT_TRUE(accepted);
    EXPECT_EQ(builder.whitespace, U" /*水😀*/\n\t");
}

TEST(JsonTest, Query) {
    auto result37 = Json::parse(R"JSON(
      {
        "foo" : "bar",
        "baz" : {
          "baf" : [1, 2],
          "bal" : 2
        },

        "baf" : null
      }
    )JSON");
    ASSERT_TRUE(result37);
    Json v = (*result37);

    auto result38 = v.query("foo");
    ASSERT_TRUE(result38);
    EXPECT_EQ((*result38), Json("bar"));
    auto result39 = v.query("baz.baf[1]");
    ASSERT_TRUE(result39);
    EXPECT_EQ((*result39), Json(2));
    auto result40 = v.query("baz.bal");
    ASSERT_TRUE(result40);
    EXPECT_EQ((*result40), Json(2));
    auto result41 = v.query("blargh", Json("default"));
    ASSERT_TRUE(result41);
    EXPECT_EQ((*result41), Json("default"));
    auto result42 = v.query("blargh", Json("default"));
    ASSERT_TRUE(result42);
    EXPECT_EQ((*result42), Json("default"));
    auto result43 = v.query("baz.baf[3]", Json("default"));
    ASSERT_TRUE(result43);
    EXPECT_EQ((*result43), Json("default"));
    auto result44 = v.query("baz.bal[0]", Json("default"));
    ASSERT_TRUE(result44);
    EXPECT_EQ((*result44), Json("default"));
    auto result45 = v.query("baz[1]", Json("default"));
    ASSERT_TRUE(result45);
    EXPECT_EQ((*result45), Json("default"));
    auto result46 = v.query("baz.bal.a", Json("default"));
    ASSERT_TRUE(result46);
    EXPECT_EQ((*result46), Json("default"));
    auto result47 = v.query("baz[0]", Json("default"));
    ASSERT_TRUE(result47);
    EXPECT_EQ((*result47), Json("default"));
    auto result48 = v.query("baz.baf.a", Json("default"));
    ASSERT_TRUE(result48);
    EXPECT_EQ((*result48), Json("default"));
    auto error49 = v.query("blargh");
    ASSERT_FALSE(error49);
    EXPECT_TRUE(error49.error().is<json_path::TraversalException>());
    auto error50 = v.query("baz.funk");
    ASSERT_FALSE(error50);
    EXPECT_TRUE(error50.error().is<json_path::TraversalException>());
    auto error51 = v.query("baz.baf[3]");
    ASSERT_FALSE(error51);
    EXPECT_TRUE(error51.error().is<json_path::TraversalException>());
    auto error52 = v.query("baz.baf[whee]", Json());
    ASSERT_FALSE(error52);
    EXPECT_TRUE(error52.error().is<json_path::ParsingException>());
    auto error53 = v.query("baz.baf[[]", Json());
    ASSERT_FALSE(error53);
    EXPECT_TRUE(error53.error().is<json_path::ParsingException>());
    auto error54 = v.query("baz..baf", Json());
    ASSERT_FALSE(error54);
    EXPECT_TRUE(error54.error().is<json_path::ParsingException>());
    auto error55 = v.query("baf.nothing");
    ASSERT_FALSE(error55);
    EXPECT_TRUE(error55.error().is<JsonException>());
}

TEST(JsonTest, PatchingAdd) {
    auto result56 = Json::parse(R"JSON(
      {
        "foo" : "bar",
        "baz" : {
          "baf" : 1,
          "bal" : 2
        },
        "rab" : [0, 1, 2, "foo", false]
      }
    )JSON");
    ASSERT_TRUE(result56);
    Json before = (*result56);

    auto result57 = Json::parse(R"JSON(
      {
        "foo" : "xyzzy",
        "bar" : "foo",
        "baz" : {
          "baf" : 1,
          "bal" : 2,
          "0" : "derp",
          "rebar" : {
            "after" : "party"
          }
        },
        "rab" : [0, 0, 1, 2, "foo", false, true, { "baz" : "bar"} ]
      }
    )JSON");
    ASSERT_TRUE(result57);
    Json after = (*result57);

    auto result58 = Json::parse(R"JSON(
      [
        {"op" : "add", "path" : "/foo", "value" : "xyzzy"},
        {"op" : "add", "path" : "/bar", "value" : "foo"},
        {"op" : "add", "path" : "/baz/rebar", "value" : {}},
        {"op" : "add", "path" : "/baz/rebar/after", "value" : "party"},
        {"op" : "add", "path" : "/baz/0", "value" : "derp"},
        {"op" : "add", "path" : "/rab/0", "value" : 0},
        {"op" : "add", "path" : "/rab/6", "value" : true},
        {"op" : "add", "path" : "/rab/-", "value" : {"baz" : "bar"} }
      ]
  )JSON");
    ASSERT_TRUE(result58);
    Json patch = (*result58);

    // Past end of list
    auto result59 = Json::parse(R"JSON(
      [
        {"op" : "add", "path" : "/rab/6", "value" : {"baz" : "bar"} }
      ]
  )JSON");
    ASSERT_TRUE(result59);
    Json badPatch1 = (*result59);

    // Parent does not exist, map
    auto result60 = Json::parse(R"JSON(
      [
        {"op" : "add", "path" : "/bar/baz", "value" : {"baz" : "bar"} }
      ]
  )JSON");
    ASSERT_TRUE(result60);
    Json badPatch2 = (*result60);

    // Parent does not exist, list
    auto result61 = Json::parse(R"JSON(
      [
        {"op" : "add", "path" : "/bar/0", "value" : {"baz" : "bar"} }
      ]
  )JSON");
    ASSERT_TRUE(result61);
    Json badPatch3 = (*result61);

    auto result62 = patch.as<JsonArray>();
    ASSERT_TRUE(result62);
    auto result63 = json_patch(before, (*result62));
    ASSERT_TRUE(result63);
    EXPECT_EQ((*result63), after);
    auto result64 = badPatch1.as<JsonArray>();
    ASSERT_TRUE(result64);
    auto error65 = json_patch(before, (*result64));
    ASSERT_FALSE(error65);
    EXPECT_TRUE(error65.error().is<JsonPatchException>());
    auto result66 = badPatch2.as<JsonArray>();
    ASSERT_TRUE(result66);
    auto error67 = json_patch(before, (*result66));
    ASSERT_FALSE(error67);
    EXPECT_TRUE(error67.error().is<JsonPatchException>());
    auto result68 = badPatch3.as<JsonArray>();
    ASSERT_TRUE(result68);
    auto error69 = json_patch(before, (*result68));
    ASSERT_FALSE(error69);
    EXPECT_TRUE(error69.error().is<JsonPatchException>());
}

TEST(JsonTest, PatchingRemove) {
    auto result70 = Json::parse(R"JSON(
      {
        "foo" : "xyzzy",
        "bar" : "foo",
        "baz" : {
          "baf" : 1,
          "bal" : 2,
          "rebar" : true
        },
        "rab" : [0, 0, 1, 2, "foo", false, {"baz" : "bar"} ]
      }
    )JSON");
    ASSERT_TRUE(result70);
    Json before = (*result70);

    auto result71 = Json::parse(R"JSON(
      {
        "bar" : "foo",
        "baz" : {
          "baf" : 1,
          "bal" : 2
        },
        "rab" : [0, 1, 2, "foo", false]
      }
    )JSON");
    ASSERT_TRUE(result71);
    Json after = (*result71);

    auto result72 = Json::parse(R"JSON(
      [
        {"op" : "remove", "path" : "/foo"},
        {"op" : "remove", "path" : "/baz/rebar"},
        {"op" : "remove", "path" : "/rab/0"},
        {"op" : "remove", "path" : "/rab/5"}
      ]
  )JSON");
    ASSERT_TRUE(result72);
    Json patch = (*result72);

    // Removing end of list
    auto result73 = Json::parse(R"JSON(
      [
        {"op" : "remove", "path" : "/rab/-"}
      ]
  )JSON");
    ASSERT_TRUE(result73);
    Json badPatch1 = (*result73);

    // Removing past end of list
    auto result74 = Json::parse(R"JSON(
      [
        {"op" : "add", "path" : "/rab/7"}
      ]
  )JSON");
    ASSERT_TRUE(result74);
    Json badPatch2 = (*result74);

    // Path wrong type
    auto result75 = Json::parse(R"JSON(
      [
        {"op" : "remove", "path" : "/bar/baz"}
      ]
  )JSON");
    ASSERT_TRUE(result75);
    Json badPatch3 = (*result75);

    auto result76 = patch.as<JsonArray>();
    ASSERT_TRUE(result76);
    auto result77 = json_patch(before, (*result76));
    ASSERT_TRUE(result77);
    EXPECT_EQ((*result77), after);
    auto result78 = badPatch1.as<JsonArray>();
    ASSERT_TRUE(result78);
    auto error79 = json_patch(before, (*result78));
    ASSERT_FALSE(error79);
    EXPECT_TRUE(error79.error().is<JsonPatchException>());
    auto result80 = badPatch2.as<JsonArray>();
    ASSERT_TRUE(result80);
    auto error81 = json_patch(before, (*result80));
    ASSERT_FALSE(error81);
    EXPECT_TRUE(error81.error().is<JsonPatchException>());
    auto result82 = badPatch3.as<JsonArray>();
    ASSERT_TRUE(result82);
    auto error83 = json_patch(before, (*result82));
    ASSERT_FALSE(error83);
    EXPECT_TRUE(error83.error().is<JsonPatchException>());
}

TEST(JsonTest, PatchingReplace) {
    auto result84 = Json::parse(R"JSON(
      {
        "foo" : "bar",
        "bar" : {
          "baf" : 1,
          "bal" : 2
        },
        "baz" : {
          "baf" : 1,
          "bal" : 2
        },
        "rab" : [0, 1, 2, "foo", false],
        "rabby" : [0, 1, 2, "foo", false]
      }
    )JSON");
    ASSERT_TRUE(result84);
    Json before = (*result84);

    auto result85 = Json::parse(R"JSON(
      {
        "foo" : "xyzzy",
        "bar" : [3, 2, 1, "contact"],
        "baz" : {
          "baf" : 1,
          "bal" : "touched"
        },
        "rab" : [{"omg" : "no"}, 1, 2, "foo", false],
        "rabby" : false
      }
    )JSON");
    ASSERT_TRUE(result85);
    Json after = (*result85);

    auto result86 = Json::parse(R"JSON(
      [
        {"op" : "replace", "path" : "/foo", "value" : "xyzzy"},
        {"op" : "replace", "path" : "/bar", "value" : [3, 2, 1, "contact"]},
        {"op" : "replace", "path" : "/baz/bal", "value" : "touched"},
        {"op" : "replace", "path" : "/rab/0", "value" : {"omg" : "yes"}},
        {"op" : "replace", "path" : "/rab/0/omg", "value" : "no"},
        {"op" : "replace", "path" : "/rab/2", "value" : 2},
        {"op" : "replace", "path" : "/rabby", "value" : false}
      ]
  )JSON");
    ASSERT_TRUE(result86);
    Json patch = (*result86);

    // End of list
    auto result87 = Json::parse(R"JSON(
      [
        {"op" : "replace", "path" : "/rab/-", "value" : {"baz" : "bar"} }
      ]
  )JSON");
    ASSERT_TRUE(result87);
    Json badPatch1 = (*result87);

    // Past end of list
    auto result88 = Json::parse(R"JSON(
      [
        {"op" : "replace", "path" : "/rab/5", "value" : {"baz" : "bar"} }
      ]
  )JSON");
    ASSERT_TRUE(result88);
    Json badPatch2 = (*result88);

    // Key does not exist
    auto result89 = Json::parse(R"JSON(
      [
        {"op" : "replace", "path" : "/bar/baz", "value" : {"baz" : "bar"} }
      ]
  )JSON");
    ASSERT_TRUE(result89);
    Json badPatch3 = (*result89);

    auto result90 = patch.as<JsonArray>();
    ASSERT_TRUE(result90);
    auto result91 = json_patch(before, (*result90));
    ASSERT_TRUE(result91);
    EXPECT_EQ((*result91), after);
    auto result92 = badPatch1.as<JsonArray>();
    ASSERT_TRUE(result92);
    auto error93 = json_patch(before, (*result92));
    ASSERT_FALSE(error93);
    EXPECT_TRUE(error93.error().is<JsonPatchException>());
    auto result94 = badPatch2.as<JsonArray>();
    ASSERT_TRUE(result94);
    auto error95 = json_patch(before, (*result94));
    ASSERT_FALSE(error95);
    EXPECT_TRUE(error95.error().is<JsonPatchException>());
    auto result96 = badPatch3.as<JsonArray>();
    ASSERT_TRUE(result96);
    auto error97 = json_patch(before, (*result96));
    ASSERT_FALSE(error97);
    EXPECT_TRUE(error97.error().is<JsonPatchException>());
}

TEST(JsonTest, PatchingMove) {
    auto result98 = Json::parse(R"JSON(
      {
        "foo" : "bar",
        "bar" : [1, 2, 3, "contact"],
        "baz" : {
          "baf" : 1,
          "bar" : 2
        },
        "rab" : [0, 1, 2, "foo", false],
        "rabby" : [0, 1, 2, "foo", true]
      }
    )JSON");
    ASSERT_TRUE(result98);
    Json before = (*result98);

    auto result99 = Json::parse(R"JSON(
      {
        "foot" : "bar",
        "baz" : {
          "baf" : 1,
          "bar" : [3, 2, 1, "contact"]
        },
        "bar" : 2,
        "rab" : [0, 1, 2, true, "foo"]
      }
    )JSON");
    ASSERT_TRUE(result99);
    Json after = (*result99);

    auto result100 = Json::parse(R"JSON(
      [
        {"op" : "move", "from" : "/foo", "path" : "/foot"},
        {"op" : "move", "from" : "/bar", "path" : "/baz/bal"},
        {"op" : "move", "from" : "/baz/bar", "path" : "/bar"},
        {"op" : "move", "from" : "/baz/bal", "path" : "/baz/bar"},
        {"op" : "move", "from" : "/baz/bar/0", "path" : "/baz/bar/1"},
        {"op" : "move", "from" : "/baz/bar/2", "path" : "/baz/bar/0"},
        {"op" : "move", "from" : "/rabby", "path" : "/rab"},
        {"op" : "move", "from" : "/rab/3", "path" : "/rab/-"}
      ]
  )JSON");
    ASSERT_TRUE(result100);
    Json patch = (*result100);

    // From end of list
    auto result101 = Json::parse(R"JSON(
      [
        {"op" : "move", "from" : "/rab/-", "path" : "/doesnotmatter"}
      ]
  )JSON");
    ASSERT_TRUE(result101);
    Json badPatch1 = (*result101);

    // From past end of list
    auto result102 = Json::parse(R"JSON(
      [
        {"op" : "move", "from" : "/rab/5", "path" : "/doesnotmatter"}
      ]
  )JSON");
    ASSERT_TRUE(result102);
    Json badPatch2 = (*result102);

    // To past end of list
    auto result103 = Json::parse(R"JSON(
      [
        {"op" : "move", "from" : "/rab/0", "path" : "/rab/5"}
      ]
  )JSON");
    ASSERT_TRUE(result103);
    Json badPatch3 = (*result103);

    // Source path does not exist
    auto result104 = Json::parse(R"JSON(
      [
        {"op" : "move", "from" : "/omgomg", "path" : "/doesntmatter"}
      ]
  )JSON");
    ASSERT_TRUE(result104);
    Json badPatch4 = (*result104);

    // Dest path wrong type
    auto result105 = Json::parse(R"JSON(
      [
        {"op" : "move", "from" : "/baz/bar", "path" : "/rabby/bar"}
      ]
  )JSON");
    ASSERT_TRUE(result105);
    Json badPatch5 = (*result105);

    auto result106 = patch.as<JsonArray>();
    ASSERT_TRUE(result106);
    auto result107 = json_patch(before, (*result106));
    ASSERT_TRUE(result107);
    EXPECT_EQ((*result107), after);
    auto result108 = badPatch1.as<JsonArray>();
    ASSERT_TRUE(result108);
    auto error109 = json_patch(before, (*result108));
    ASSERT_FALSE(error109);
    EXPECT_TRUE(error109.error().is<JsonPatchException>());
    auto result110 = badPatch2.as<JsonArray>();
    ASSERT_TRUE(result110);
    auto error111 = json_patch(before, (*result110));
    ASSERT_FALSE(error111);
    EXPECT_TRUE(error111.error().is<JsonPatchException>());
    auto result112 = badPatch3.as<JsonArray>();
    ASSERT_TRUE(result112);
    auto error113 = json_patch(before, (*result112));
    ASSERT_FALSE(error113);
    EXPECT_TRUE(error113.error().is<JsonPatchException>());
    auto result114 = badPatch4.as<JsonArray>();
    ASSERT_TRUE(result114);
    auto error115 = json_patch(before, (*result114));
    ASSERT_FALSE(error115);
    EXPECT_TRUE(error115.error().is<JsonPatchException>());
    auto result116 = badPatch5.as<JsonArray>();
    ASSERT_TRUE(result116);
    auto error117 = json_patch(before, (*result116));
    ASSERT_FALSE(error117);
    EXPECT_TRUE(error117.error().is<JsonPatchException>());
}

TEST(JsonTest, PatchingCopy) {
    auto result118 = Json::parse(R"JSON(
      {
        "foo" : "bar",
        "foot" : "bar",
        "bar" : [1, 2, 3, "contact"],
        "baz" : {
          "baf" : 1,
          "bar" : 2
        },
        "rab" : [0, 1, 2, "foo", false],
        "rabby" : [0, 1, 2, "foo", true]
      }
    )JSON");
    ASSERT_TRUE(result118);
    Json before = (*result118);

    auto result119 = Json::parse(R"JSON(
      {
        "foo" : "bar",
        "foot" : "bar",
        "baz" : {
          "baf" : 1,
          "bar" : [2, 1, 1, 2, 3, "contact"],
          "bal" : [1, 2, 3, "contact"]
        },
        "bar" : 2,
        "rab" : [0, 1, 2, "foo", true, "foo"],
        "rabby" : [0, 1, 2, "foo", true]
      }
    )JSON");
    ASSERT_TRUE(result119);
    Json after = (*result119);

    auto result120 = Json::parse(R"JSON(
      [
        {"op" : "copy", "from" : "/foo", "path" : "/foot"},
        {"op" : "copy", "from" : "/bar", "path" : "/baz/bal"},
        {"op" : "copy", "from" : "/baz/bar", "path" : "/bar"},
        {"op" : "copy", "from" : "/baz/bal", "path" : "/baz/bar"},
        {"op" : "copy", "from" : "/baz/bar/0", "path" : "/baz/bar/1"},
        {"op" : "copy", "from" : "/baz/bar/2", "path" : "/baz/bar/0"},
        {"op" : "copy", "from" : "/rabby", "path" : "/rab"},
        {"op" : "copy", "from" : "/rab/3", "path" : "/rab/-"}
      ]
  )JSON");
    ASSERT_TRUE(result120);
    Json patch = (*result120);

    // From end of list
    auto result121 = Json::parse(R"JSON(
      [
        {"op" : "copy", "from" : "/rab/-", "path" : "/doesnotmatter"}
      ]
  )JSON");
    ASSERT_TRUE(result121);
    Json badPatch1 = (*result121);

    // From past end of list
    auto result122 = Json::parse(R"JSON(
      [
        {"op" : "copy", "from" : "/rab/5", "path" : "/doesnotmatter"}
      ]
  )JSON");
    ASSERT_TRUE(result122);
    Json badPatch2 = (*result122);

    // To past end of list
    auto result123 = Json::parse(R"JSON(
      [
        {"op" : "copy", "from" : "/rab/0", "path" : "/rab/6"}
      ]
  )JSON");
    ASSERT_TRUE(result123);
    Json badPatch3 = (*result123);

    // Source path does not exist
    auto result124 = Json::parse(R"JSON(
      [
        {"op" : "copy", "from" : "/omgomg", "path" : "/doesntmatter"}
      ]
  )JSON");
    ASSERT_TRUE(result124);
    Json badPatch4 = (*result124);

    // Dest path wrong type
    auto result125 = Json::parse(R"JSON(
      [
        {"op" : "copy", "from" : "/baz/bar", "path" : "/rabby/bar"}
      ]
  )JSON");
    ASSERT_TRUE(result125);
    Json badPatch5 = (*result125);

    auto result126 = patch.as<JsonArray>();
    ASSERT_TRUE(result126);
    auto result127 = json_patch(before, (*result126));
    ASSERT_TRUE(result127);
    EXPECT_EQ((*result127), after);
    auto result128 = badPatch1.as<JsonArray>();
    ASSERT_TRUE(result128);
    auto error129 = json_patch(before, (*result128));
    ASSERT_FALSE(error129);
    EXPECT_TRUE(error129.error().is<JsonPatchException>());
    auto result130 = badPatch2.as<JsonArray>();
    ASSERT_TRUE(result130);
    auto error131 = json_patch(before, (*result130));
    ASSERT_FALSE(error131);
    EXPECT_TRUE(error131.error().is<JsonPatchException>());
    auto result132 = badPatch3.as<JsonArray>();
    ASSERT_TRUE(result132);
    auto error133 = json_patch(before, (*result132));
    ASSERT_FALSE(error133);
    EXPECT_TRUE(error133.error().is<JsonPatchException>());
    auto result134 = badPatch4.as<JsonArray>();
    ASSERT_TRUE(result134);
    auto error135 = json_patch(before, (*result134));
    ASSERT_FALSE(error135);
    EXPECT_TRUE(error135.error().is<JsonPatchException>());
    auto result136 = badPatch5.as<JsonArray>();
    ASSERT_TRUE(result136);
    auto error137 = json_patch(before, (*result136));
    ASSERT_FALSE(error137);
    EXPECT_TRUE(error137.error().is<JsonPatchException>());
}

TEST(JsonTest, PatchingTest) {
    auto result138 = Json::parse(R"JSON(
      {
        "foo" : "bar",
        "foot" : "bart",
        "bar" : [1, 2, 3, "contact"],
        "baz" : {
          "baf" : 1,
          "bar" : 2,
          "0" : 3
        }
      }
    )JSON");
    ASSERT_TRUE(result138);
    Json base = (*result138);

    auto result139 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/foo", "value" : "bar"},
        {"op" : "test", "path" : "/foo", "value" : "bark", "inverse" : true},
        {"op" : "test", "path" : "/foot", "value" : "bart"},
        {"op" : "test", "path" : "/bar", "value" : [1, 2, 3, "contact"]},
        {"op" : "test", "path" : "/bar/0", "value" : 1},
        {"op" : "test", "path" : "/bar/1", "value" : 2},
        {"op" : "test", "path" : "/bar/2", "value" : 3},
        {"op" : "test", "path" : "/bar/3", "value" : "contact"},
        {"op" : "test", "path" : "/baz", "value" : {"0" : 3, "baf" : 1, "bar" : 2}},
        {"op" : "test", "path" : "/baz/baf", "value" : 1},
        {"op" : "test", "path" : "/baz/bar", "value" : 2},
        {"op" : "test", "path" : "/baz/0", "value" : 3},
        {"op" : "test", "path" : "/nothere", "inverse" : true},
        {"op" : "test", "path" : "/foo" }
      ]
  )JSON");
    ASSERT_TRUE(result139);
    Json goodTest = (*result139);

    auto result140 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/bar", "value" : [1, 3, 2, "contact"]}
      ]
  )JSON");
    ASSERT_TRUE(result140);
    Json failTest1 = (*result140);

    auto result141 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/bar/-", "value" : "contact"}
      ]
  )JSON");
    ASSERT_TRUE(result141);
    Json failTest2 = (*result141);

    auto result142 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/xyzzy", "value" : null}
      ]
  )JSON");
    ASSERT_TRUE(result142);
    Json failTest3 = (*result142);

    auto result143 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/xyzzy/zop", "value" : null}
      ]
  )JSON");
    ASSERT_TRUE(result143);
    Json failTest4 = (*result143);

    auto result144 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/nothere" }
      ]
  )JSON");
    ASSERT_TRUE(result144);
    Json failTest5 = (*result144);

    auto result145 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/bar", "inverse" : true }
      ]
  )JSON");
    ASSERT_TRUE(result145);
    Json failTest6 = (*result145);

    auto result146 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/foo", "value" : "bar", "inverse" : true }
      ]
  )JSON");
    ASSERT_TRUE(result146);
    Json failTest7 = (*result146);

    auto result147 = goodTest.as<JsonArray>();
    ASSERT_TRUE(result147);
    auto result148 = json_patch(base, (*result147));
    ASSERT_TRUE(result148);

    auto result149 = failTest1.as<JsonArray>();
    ASSERT_TRUE(result149);
    auto error150 = json_patch(base, (*result149));
    ASSERT_FALSE(error150);
    EXPECT_TRUE(error150.error().is<JsonPatchTestFail>());
    auto result151 = failTest2.as<JsonArray>();
    ASSERT_TRUE(result151);
    auto error152 = json_patch(base, (*result151));
    ASSERT_FALSE(error152);
    EXPECT_TRUE(error152.error().is<JsonPatchTestFail>());
    auto result153 = failTest3.as<JsonArray>();
    ASSERT_TRUE(result153);
    auto error154 = json_patch(base, (*result153));
    ASSERT_FALSE(error154);
    EXPECT_TRUE(error154.error().is<JsonPatchTestFail>());
    auto result155 = failTest4.as<JsonArray>();
    ASSERT_TRUE(result155);
    auto error156 = json_patch(base, (*result155));
    ASSERT_FALSE(error156);
    EXPECT_TRUE(error156.error().is<JsonPatchTestFail>());
    auto result157 = failTest5.as<JsonArray>();
    ASSERT_TRUE(result157);
    auto error158 = json_patch(base, (*result157));
    ASSERT_FALSE(error158);
    EXPECT_TRUE(error158.error().is<JsonPatchTestFail>());
    auto result159 = failTest6.as<JsonArray>();
    ASSERT_TRUE(result159);
    auto error160 = json_patch(base, (*result159));
    ASSERT_FALSE(error160);
    EXPECT_TRUE(error160.error().is<JsonPatchTestFail>());
    auto result161 = failTest7.as<JsonArray>();
    ASSERT_TRUE(result161);
    auto error162 = json_patch(base, (*result161));
    ASSERT_FALSE(error162);
    EXPECT_TRUE(error162.error().is<JsonPatchTestFail>());
}

TEST(JsonTest, PatchingEscaping) {
    auto result163 = Json::parse(R"JSON(
      {
        "~" : true,
        "/" : false,
        "~~0" : "foo",
        "~~1" : "bar",
        "~~0~1/~0~" : "ugh"
      }
  )JSON");
    ASSERT_TRUE(result163);
    Json base1 = (*result163);

    auto result164 = Json::parse(R"JSON(
      [
        {"op" : "test", "path" : "/~0", "value" : true},
        {"op" : "test", "path" : "/~1", "value" : false},
        {"op" : "test", "path" : "/~0~00", "value" : "foo"},
        {"op" : "test", "path" : "/~0~01", "value" : "bar"},
        {"op" : "test", "path" : "/~0~00~01~1~00~0", "value" : "ugh"}
      ]
  )JSON");
    ASSERT_TRUE(result164);
    Json test1 = (*result164);

    auto result165 = test1.as<JsonArray>();
    ASSERT_TRUE(result165);
    auto result166 = json_patch(base1, (*result165));
    ASSERT_TRUE(result166);
}

TEST(JsonTest, MergeQuery) {
    auto result167 = Json::parse(R"JSON(
      {
        "foo" : "foo1",
        "bar" : "bar1",
        "baz" : {
          "1" : "1"
        },
        "fob" : {},
        "fizz" : 4
      }
    )JSON");
    ASSERT_TRUE(result167);
    Json json1 = (*result167);
    auto result168 = Json::parse(R"JSON(
      {
        "foo" : "foo2",
        "bar" : "bar2",
        "baz" : null,
        "baf" : {
          "2" : "2"
        },
        "fob" : 2
      }
    )JSON");
    ASSERT_TRUE(result168);
    Json json2 = (*result168);
    auto result169 = Json::parse(R"JSON(
      {
        "baz" : {
          "3" : "3"
        },
        "baf" : {
          "3" : "3"
        },
        "fizz" : {
        }
      }
    )JSON");
    ASSERT_TRUE(result169);
    Json json3 = (*result169);

    auto testIdentical = [&](String const& key) {
        auto result170 = json_merge_query(key, json1, json2, json3);
        ASSERT_TRUE(result170);
        auto result171 = json_merge(json1, json2, json3).query(key, {});
        ASSERT_TRUE(result171);
        EXPECT_EQ((*result170), (*result171));
    };

    testIdentical("foo");
    testIdentical("bar");
    testIdentical("baz");
    testIdentical("baf");
    testIdentical("baz.1");
    testIdentical("baz.2");
    testIdentical("baz.3");
    testIdentical("baf.0");
    testIdentical("baf.2");
    testIdentical("baf.3");
    testIdentical("baz.blip");
    testIdentical("boo.blip");
    testIdentical("fob");
    testIdentical("fizz");
    testIdentical("nothing");
    // With an explicit null override, the lower object's members still apply.
    EXPECT_EQ(json_merge_query("baz", json1, json2), (Json(JsonObject{{"1", "1"}})));
}
