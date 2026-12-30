import std;
import star.format;
import star.hash;
import star.xx_hash;
import star.json;
import star.array;
import star.json_builder;
import star.json_codec;
import star.json_schema;
import star.color;
import star.directives;
import star.map;
import star.poly;
import star.rect;
import star.set;
import star.weighted_pool;
import star.json_extra;
import star.list;
import star.vector;
import star.string;
import star.string_view;
import star.data_stream_devices;
import star.bytes;
import star.io_device;
import star.text_formatter;
import star.unicode;

#include "gtest/gtest.h"

using namespace Star;

namespace {
template <typename Owner>
concept borrows_temporary_json = requires(Owner&& owner) { std::move(owner).find(std::size_t{0}); };
static_assert(!borrows_temporary_json<Json>);
static_assert(!borrows_temporary_json<Json const>);

template <typename Owner>
concept can_borrow_string = requires(Owner&& owner) { std::forward<Owner>(owner).string_ref(); };
template <typename Owner>
concept can_borrow_array = requires(Owner&& owner) { std::forward<Owner>(owner).array_ref(); };
static_assert(can_borrow_string<Json&> && can_borrow_string<Json const&>);
static_assert(!can_borrow_string<Json> && !can_borrow_string<Json const>);
static_assert(can_borrow_array<Json&> && can_borrow_array<Json const&>);
static_assert(!can_borrow_array<Json> && !can_borrow_array<Json const>);

void expect_equivalent_key_lookup(Json const& stored, Json const& equivalent) {
    ASSERT_EQ(stored, equivalent);
    EXPECT_EQ(Star::ValueHash<Json>()(stored), Star::ValueHash<Json>()(equivalent));
    std::unordered_map<Json, int, Star::ValueHash<Json>> values;
    values.emplace(stored, 42);
    auto found = values.find(equivalent);
    ASSERT_NE(found, values.end());
    EXPECT_EQ(found->second, 42);
    values.insert_or_assign(equivalent, 43);
    EXPECT_EQ(values.size(), 1u);
    auto updated = values.find(stored);
    ASSERT_NE(updated, values.end());
    EXPECT_EQ(updated->second, 43);
}
}  // namespace

namespace {
struct PixelOffset {
    Vec2I position;
};
struct PositiveId {
    int value;
};
struct Unchecked {};
struct ReadTicket {
    std::unique_ptr<int> number;
    static Json& document() {
        static thread_local Json root;
        return root;
    }
};
}  // namespace

template <>
struct Star::JsonCodec<PixelOffset> {
    static std::expected<PixelOffset, StarException> decode(Json const& value) {
        return value.as<Vec2I>().transform([](Vec2I p) { return PixelOffset{p}; });
    }
};

template <>
struct Star::JsonCodec<PositiveId> {
    static std::expected<Json, StarException> encode(PositiveId id) {
        if (id.value <= 0)
            return std::unexpected(JsonException::format("Invalid ID {}", id.value));
        return Json(id.value);
    }
};

template <>
struct Star::JsonCodec<ReadTicket> {
    static std::expected<ReadTicket, StarException> decode(Json const& value) {
        ReadTicket::document() = Json();
        return value.as<int>().transform(
            [](int id) { return ReadTicket{std::make_unique<int>(id)}; });
    }
};

template <>
struct Star::JsonCodec<Unchecked> {
    static Unchecked decode(Json const&) {
        return {};
    }
    static Json encode(Unchecked) {
        return {};
    }
};

static_assert(json_decodable<List<PixelOffset>> && !json_encodable<List<PixelOffset>>);
static_assert(!json_decodable<std::optional<PositiveId>> &&
              json_encodable<std::optional<PositiveId>>);
static_assert(!json_decodable<Unchecked> && !json_encodable<Unchecked>);
static_assert(!json_decodable<List<Unchecked>> && !json_encodable<List<Unchecked>>);

template <typename T>
concept typed_json_access = requires(Json const& source) {
    source.as<T>();
    source.get<T>("field");
    source.get<T>(0);
    source.opt<T>();
    source.opt<T>("field");
    source.opt<T>(0);
    source.query<T>("field");
    source.opt_query<T>("field");
};

static_assert(typed_json_access<PixelOffset> && typed_json_access<List<PixelOffset>>);
static_assert(!typed_json_access<PositiveId> && !typed_json_access<Unchecked>);

namespace {
struct SchemaRange {
    int low{};
    int high{};
    std::optional<int> label;

    static constexpr auto schema() {
        using namespace json_fields;
        auto readLabel = [](Json const& json) {
            return json.as<int>().transform([](int value) { return value - 1; });
        };
        auto writeLabel = [](int label) -> std::expected<Json, StarException> {
            if (label < 0)
                return std::unexpected(JsonException("Invalid label"));
            return Json(std::int64_t(label) + 1);
        };
        return json_schema(required("min", &SchemaRange::low),
                           defaulted("max", &SchemaRange::high, 10),
                           optional("label", &SchemaRange::label, converted(readLabel, writeLabel)))
            .validate_on_read([](SchemaRange const& range) -> std::expected<void, StarException> {
                if (range.low > range.high)
                    return std::unexpected(JsonException("Reversed range"));
                return {};
            });
    }
};

struct SchemaTable {
    List<SchemaRange> ranges;
    static constexpr auto schema() {
        return json_schema(json_fields::required("ranges", &SchemaTable::ranges));
    }
};

struct DerivedTable : SchemaTable {
    bool enabled{};
};

// Require constant evaluation, not just a well-formed call to the factory.
template <bool duplicate>
concept valid_schema_keys = requires {
    typename std::bool_constant<(static_cast<void>(
                                     json_schema(json_fields::required("key", &SchemaRange::low),
                                                 json_fields::defaulted(duplicate ? "key" : "other",
                                                                        &SchemaRange::high, 0))),
                                 true)>;
};
static_assert(valid_schema_keys<false> && !valid_schema_keys<true>);
static_assert(json_decodable<SchemaTable> && json_encodable<SchemaTable>);
static_assert(!json_decodable<DerivedTable> && !json_encodable<DerivedTable>);
}  // namespace

namespace {
enum class Choice { First, Second };
constexpr std::array<std::pair<Choice, std::string_view>, 2> CHOICES{{
    {Choice::First, "first"}, {Choice::Second, "second"}}};

static_assert([] {
    using namespace json_metadata;
    using namespace json_fields;
    static_assert(Type<StringMap<List<SchemaRange>>>::Element::Element::KIND == Kind::Object);
    static_assert(Type<Array<int, 3>>::extent == 3);
    static_assert(Type<DerivedTable>::KIND == Kind::Custom);
    constexpr auto DESCRIPTION =
        describe(SchemaRange::schema(), Notes{.key = "label",
                                              .description = "Legacy label",
                                              .since = "1",
                                              .deprecatedSince = "2",
                                              .converter = "one-based"});
    bool valid = true;
    std::size_t index = 0;
    DESCRIPTION.visit([&](auto field) {
        using F = decltype(field);
        if constexpr (F::REQUIRED)
            valid &= index == 0 && field.key == "min";
        else if constexpr (F::DEFAULT_KIND == DefaultKind::Literal)
            valid &= index == 1 && field.fallback == 10;
        else
            valid &= index == 2 && F::CUSTOM && F::Target::NULLABLE &&
                     field.notes.converter == "one-based" && field.notes.deprecatedSince == "2";
        ++index;
    });
    struct Config {
        int count;
        Choice choice;
        String name;
    };
    constexpr auto INPUT =
        describe(json_read_schema(read_required("count", &Config::count, bounded_value(1, 8)),
                                  read_required("choice", &Config::choice,
                                                enum_codec<CHOICES>().decode),
                                  read_defaulted("name", &Config::name)),
                 Notes{.key = "name", .pattern = "^[a-z]+$", .minLength = 1, .maxLength = 32});
    INPUT.visit([&](auto field) {
        using F = decltype(field);
        static_assert(F::EMISSION == Output::Never);
        if constexpr (F::Target::KIND == Kind::Enum)
            valid &= field.decoder.CHOICES[1].second == "second";
        else if constexpr (F::Target::KIND == Kind::Integer)
            valid &= field.decoder.low == 1 && field.decoder.high == 8;
        else
            valid &=
                field.notes.maxLength == 32 && F::DEFAULT_KIND == DefaultKind::ValueInitialized;
        ++index;
    });
    return valid && index == 6;
}());
}  // namespace

TEST(JsonSchemaTest, ReadOnlyUsesContextLazyDefaultsAndOrderedValidation) {
    struct Child {
        double scale = 1;
    };
    struct Config {
        Child child;
        int count = 0;
        int limit = 0;
        std::optional<int> tag;
        int revision = 4;
    };
    struct Context {
        int defaults = 0;
        Json document;
    };
    using namespace json_fields;
    constexpr auto SCHEMA =
        json_read_schema(read_required("scale", member_path(&Config::child, &Child::scale),
                                       bounded_value(0., 2.)),
                         read_required("count", &Config::count,
                                       [](Json const& input, Context& context) {
                                           context.document = Json();
                                           return input.as<int>();
                                       }),
                         read_defaulted("limit", &Config::limit,
                                        [](Config const& value, Context& context) {
                                            ++context.defaults;
                                            return value.count * 2;
                                        }),
                         read_optional("tag", &Config::tag),
                         read_default_if_missing("revision", &Config::revision, 1));
    Context context;
    Config config;
    context.document = JsonObject{{"scale", 0}, {"count", 3}, {"limit", 0}, {"tag", 5}};
    ASSERT_TRUE(SCHEMA.read_into(context.document, config, context));
    EXPECT_EQ(config.child.scale, 0);
    EXPECT_EQ(config.limit, 0);
    EXPECT_EQ(config.tag, 5);
    EXPECT_EQ(config.revision, 1);
    EXPECT_EQ(context.defaults, 0);
    auto failed = SCHEMA.read_into(JsonObject{{"scale", 2},
                                              {"count", 6},
                                              {"limit", Json()},
                                              {"revision", Json()}},
                                   config, context);
    ASSERT_FALSE(failed);
    ASSERT_TRUE(failed.error().diagnostic_summary()->json);
    EXPECT_EQ(failed.error().diagnostic_summary()->json->path(), "revision");
    EXPECT_EQ(config.limit, 12);
    EXPECT_FALSE(config.tag);
    EXPECT_EQ(context.defaults, 1);
    for (double invalid : {-1., 3., std::numeric_limits<double>::infinity(),
                           std::numeric_limits<double>::quiet_NaN()}) {
        auto rejected = SCHEMA.read_into(JsonObject{{"scale", invalid}}, config, context);
        ASSERT_FALSE(rejected);
        ASSERT_TRUE(rejected.error().diagnostic_summary()->json);
        EXPECT_EQ(rejected.error().diagnostic_summary()->json->path(), "scale");
        EXPECT_EQ(config.child.scale, 2);
    }
    EXPECT_EQ(context.defaults, 1);
}

TEST(JsonSchemaTest, SparseFieldsDistinguishOmissionNullAndReadOnlyInput) {
    struct Settings {
        int count = 1;
        int offset = 2;
        std::optional<int> limit;
        std::optional<bool> legacy;
    };
    using namespace json_fields;
    constexpr auto SCHEMA = json_schema(default_if_missing("count", &Settings::count, 5),
                                        if_present("offset", &Settings::offset),
                                        optional_omit("limit", &Settings::limit),
                                        optional_read_only("legacy", &Settings::legacy));
    Settings value;
    ASSERT_TRUE(SCHEMA.read_into(JsonObject{{"offset", 7}, {"legacy", true}, {"limit", 0}}, value));
    EXPECT_EQ(value.legacy, true);
    Json expected = JsonObject{{"count", 5}, {"offset", 7}, {"limit", 0}};
    EXPECT_EQ(SCHEMA.encode_infallible(value), expected);
    EXPECT_EQ(SCHEMA.encode(value), expected);
    ASSERT_TRUE(SCHEMA.read_into(JsonObject{{"limit", Json()}}, value));
    EXPECT_FALSE(value.legacy);
    EXPECT_EQ(SCHEMA.encode_infallible(value), (JsonObject{{"count", 5}, {"offset", 7}}));
    for (std::string_view key : {"count", "offset"}) {
        auto error = SCHEMA.read_into(JsonObject{{String(key), Json()}}, value);
        ASSERT_FALSE(error);
        ASSERT_TRUE(error.error().diagnostic_summary()->json);
        EXPECT_EQ(error.error().diagnostic_summary()->json->path(), key);
    }
    JsonObject output{{"offset", 42}};
    EXPECT_FALSE(SCHEMA.encode_into(output, value));
    EXPECT_EQ(Json(output).get<int>("offset"), 42);
}

TEST(JsonSchemaTest, NestedMembersNormalizeDefaultsAndPreserveWireNames) {
    Json input =
        JsonObject{{"ranges", JsonArray{JsonObject{{"min", 2}, {"extra", 3}},
                                        JsonObject{{"min", 4}, {"max", Json()}, {"label", 1}}}}};
    auto table = input.as<SchemaTable>();
    ASSERT_TRUE(table) << table.error().what();
    ASSERT_EQ(table->ranges.size(), 2u);
    EXPECT_EQ(table->ranges[0].high, 10);
    EXPECT_FALSE(table->ranges[0].label);
    EXPECT_EQ(table->ranges[1].label, 0);
    auto saved = json_encode(*table);
    ASSERT_TRUE(saved) << saved.error().what();
    Json expected =
        JsonObject{{"ranges", JsonArray{JsonObject{{"min", 2}, {"max", 10}, {"label", Json()}},
                                        JsonObject{{"min", 4}, {"max", 10}, {"label", 1}}}}};
    EXPECT_EQ(*saved, expected);
    auto restored = saved->get<List<SchemaRange>>("ranges");
    ASSERT_TRUE(restored);
    EXPECT_FALSE(restored->front().label);
    EXPECT_EQ(restored->back().label, 0);
}

TEST(JsonSchemaTest, FirstFieldFailurePrecedesValidationAndKeepsBothPathDirections) {
    Json input =
        JsonObject{{"ranges", JsonArray{JsonObject{{"min", 2}},
                                        JsonObject{{"min", 12}, {"label", false}}, JsonObject{}}}};
    auto invalid = input.as<SchemaTable>();
    ASSERT_FALSE(invalid);
    ASSERT_TRUE(invalid.error().diagnostic_summary()->json);
    EXPECT_EQ(invalid.error().diagnostic_summary()->json->path(), "ranges[1].label");
    auto reversed = input.set_path("ranges[1].label", Json());
    ASSERT_TRUE(reversed);
    auto checked = reversed->as<SchemaTable>();
    ASSERT_FALSE(checked);
    ASSERT_TRUE(checked.error().diagnostic_summary()->json);
    EXPECT_EQ(checked.error().diagnostic_summary()->json->path(), "ranges[1]");
    EXPECT_TRUE(checked.error().diagnostic_summary()->reason.contains("Reversed range"));
    SchemaTable table{{SchemaRange{0, 1, {}}, SchemaRange{2, 3, -1}}};
    auto failed = json_encode(table);
    ASSERT_FALSE(failed);
    ASSERT_TRUE(failed.error().diagnostic_summary()->json);
    EXPECT_EQ(failed.error().diagnostic_summary()->json->path(), "ranges[1].label");
    EXPECT_TRUE(failed.error().diagnostic_summary()->reason.contains("Invalid label"));
}

TEST(JsonCodecTest, MemberAccessComposesWithDomainTypesAndNestedDiagnostics) {
    Json source = JsonObject{{"sprites", JsonArray{JsonArray{3, 4}, JsonArray{0, "bad"}}}};
    auto first = source.query<PixelOffset>("sprites[0]");
    ASSERT_TRUE(first);
    EXPECT_EQ(first->position, Vec2I(3, 4));
    auto failure = source.get<List<PixelOffset>>("sprites");
    ASSERT_FALSE(failure);
    auto nested = source.opt_query<PixelOffset>("sprites[1]");
    ASSERT_FALSE(nested);
    source = Json();
    for (auto const& error : {failure.error(), nested.error()}) {
        ASSERT_TRUE(error.diagnostic_summary()->json);
        EXPECT_EQ(error.diagnostic_summary()->json->path(), "sprites[1][1]");
        EXPECT_EQ(error.diagnostic_summary()->json->value, R"("bad")");
    }
    auto inherited = Json(JsonObject{}).get<PixelOffset>("offset", PixelOffset{Vec2I(1, 2)});
    ASSERT_TRUE(inherited);
    EXPECT_EQ(inherited->position, Vec2I(1, 2));
    auto channel = Json(JsonObject{{"color", JsonArray{0, "bad", 255}}}).get<Color>("color");
    ASSERT_FALSE(channel);
    ASSERT_TRUE(channel.error().diagnostic_summary()->json);
    EXPECT_EQ(channel.error().diagnostic_summary()->json->path(), "color[1]");
}

TEST(JsonCodecTest, ReentrantCodecRetainsDocumentAndMovesOnlySelectedDefaults) {
    auto& root = ReadTicket::document();
    root = JsonObject{{"id", 8}};
    ReadTicket fallback{std::make_unique<int>(42)};
    auto id = root.get<ReadTicket>("id", std::move(fallback));
    ASSERT_TRUE(id);
    EXPECT_TRUE(root.is_null());
    EXPECT_EQ(*id->number, 8);
    ASSERT_TRUE(fallback.number);
    root = JsonObject{{"id", "bad"}};
    auto key = root.object_ref()->get().begin();
    auto invalid = root.get<ReadTicket>(StringView(key->first));
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(root.is_null());
    EXPECT_EQ(invalid.error().diagnostic_summary()->json->path(), "id");
    root = JsonObject{{"id", JsonArray{"bad"}}};
    auto failed = root.query<ReadTicket>("id[0]");
    ASSERT_FALSE(failed);
    EXPECT_TRUE(root.is_null());
    ASSERT_TRUE(failed.error().diagnostic_summary()->json);
    EXPECT_EQ(failed.error().diagnostic_summary()->json->path(), "id[0]");
    EXPECT_EQ(failed.error().diagnostic_summary()->json->value, R"("bad")");
    auto selected = root.query<ReadTicket>("absent", std::move(fallback));
    ASSERT_TRUE(selected);
    EXPECT_EQ(*selected->number, 42);
    EXPECT_FALSE(fallback.number);
    root = 12;
    auto direct = root.opt<ReadTicket>();
    ASSERT_TRUE(direct && *direct);
    EXPECT_EQ(*(*direct)->number, 12);
    EXPECT_TRUE(root.is_null());
}

TEST(JsonCodecTest, FixedArraysCheckShapeFirstAndPreserveTheFailingComponent) {
    using Pair = Array<float, 2>;
    Json source = JsonObject{{"cycle", JsonArray{1.25, 0.5}}};
    auto values = source.get<Pair>("cycle");
    ASSERT_TRUE(values);
    EXPECT_EQ(json_encode(*values), (Json(JsonArray{1.25, 0.5})));
    auto wrongSize = Json(JsonArray{"bad"}).as<Pair>();
    ASSERT_FALSE(wrongSize);
    EXPECT_TRUE(wrongSize.error().diagnostic_summary()->reason.contains("size 2"));
    auto wrongValue = Json(JsonObject{{"cycle", JsonArray{1, "bad"}}}).get<Pair>("cycle");
    ASSERT_FALSE(wrongValue);
    ASSERT_TRUE(wrongValue.error().diagnostic_summary()->json);
    EXPECT_EQ(wrongValue.error().diagnostic_summary()->json->path(), "cycle[1]");
    auto nested = Json(JsonArray{JsonArray{1, 2}, JsonArray{3, 4}}).as<Array<PixelOffset, 2>>();
    ASSERT_TRUE(nested);
    EXPECT_EQ((*nested)[1].position, Vec2I(3, 4));
}

TEST(JsonCodecTest, OneWayExtensionsComposeAndStopAtTheFirstFailure) {
    auto offsets = json_decode<List<PixelOffset>>(JsonArray{JsonArray{-2, 4.5}});
    ASSERT_TRUE(offsets);
    ASSERT_EQ(offsets->size(), 1u);
    EXPECT_EQ(offsets->front().position, Vec2I(-2, 4));

    List<std::optional<PositiveId>> ids{std::nullopt, PositiveId{17}};
    EXPECT_EQ(json_encode(ids), (Json(JsonArray{Json(), 17})));
    ids.push_back(PositiveId{-5});
    ids.push_back(PositiveId{-7});
    auto failed = json_encode(ids);
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<JsonException>());
    EXPECT_TRUE(failed.error().diagnostic_summary()->reason.contains("-5"));
}

TEST(JsonCodecTest, NestedMapListAndOptionalOwnConvertedValues) {
    using Points = StringMap<List<std::optional<Vec2F>>>;
    Json source = JsonObject{{"points", JsonArray{JsonArray{1.5, -2}, Json()}}};
    auto points = source.as<Points>();
    ASSERT_TRUE(points);
    source = Json();
    auto encoded = json_encode(*points);
    ASSERT_TRUE(encoded);
    EXPECT_EQ(*encoded, (Json(JsonObject{{"points", JsonArray{JsonArray{1.5, -2}, Json()}}})));

    auto invalid = json_decode<Points>(JsonObject{{"points", JsonArray{JsonArray{1}, "bad"}}});
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<JsonException>());
    EXPECT_TRUE(invalid.error().diagnostic_summary()->reason.contains("size 2"));
}

TEST(JsonCodecTest, DomainEncodersPreserveCanonicalShapesAndCoercions) {
    auto rect = json_decode<RectI>(JsonArray{JsonArray{1, 2}, JsonArray{3, 4}});
    ASSERT_TRUE(rect);
    EXPECT_EQ(json_encode(*rect), (Json(JsonArray{1, 2, 3, 4})));
    auto polygon = json_decode<PolyI>(JsonArray{JsonArray{0, 0}, JsonArray{0, 1}, JsonArray{1, 0}});
    ASSERT_TRUE(polygon);
    EXPECT_EQ(json_encode(*polygon),
              (Json(JsonArray{JsonArray{1, 0}, JsonArray{0, 1}, JsonArray{0, 0}})));
    auto bytes = json_decode<List<Vec4B>>(JsonArray{JsonArray{-1, 256, 2.9, 3}});
    ASSERT_TRUE(bytes);
    EXPECT_EQ(json_encode(*bytes), (Json(JsonArray{JsonArray{255, 0, 2, 3}})));
    auto directives = json_decode<List<Directives>>(JsonArray{"", "?flipx"});
    ASSERT_TRUE(directives);
    EXPECT_EQ(json_encode(*directives), (Json(JsonArray{"?flipx"})));
}

TEST(JsonCodecTest, WeightedColorsAcceptBothEntryFormsAndPreserveDomainErrors) {
    using Palette = WeightedPool<Color>;
    auto empty = json_decode<Palette>(Json());
    ASSERT_TRUE(empty);
    EXPECT_EQ(json_encode(*empty), Json(JsonArray{}));
    auto palette = json_decode<Palette>(
        JsonArray{JsonArray{2, "#1234"}, JsonObject{{"weight", 1}, {"item", JsonArray{1, 2, 3}}}});
    ASSERT_TRUE(palette);
    Json expected = JsonArray{JsonObject{{"weight", 2}, {"item", JsonArray{17, 34, 51, 68}}},
                              JsonObject{{"weight", 1}, {"item", JsonArray{1, 2, 3}}}};
    EXPECT_EQ(json_encode(*palette), expected);
    auto invalid = json_decode<Palette>(JsonArray{JsonArray{0, "#ggg"}, JsonArray{"bad"}});
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<ColorException>());
}

TEST(JsonFieldsTest, MissingAndNullHaveDistinctUpdatePolicies) {
    using namespace json_fields;
    for (Json const& input : {Json(JsonObject{}), Json(JsonObject{{"x", Json()}})}) {
        int fallback = 2;
        std::optional<int> cleared = 7;
        Json kept = 11;
        ASSERT_TRUE(read_fields(input, defaulted("x", fallback, 4), optional("x", cleared),
                                if_present("x", kept)));
        EXPECT_EQ(fallback, 4);
        EXPECT_FALSE(cleared);
        EXPECT_EQ(kept, input.get("x", 11));
    }

    Json raw = 1;
    int typed = 2;
    auto failed =
        read_fields(JsonObject{{"x", Json()}}, required("x", raw), if_present("x", typed));
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<JsonException>());
    EXPECT_TRUE(raw.is_null());
    EXPECT_EQ(typed, 2);
    EXPECT_FALSE(read_fields(JsonObject{}, required("x", raw)));
    EXPECT_FALSE(read_fields(JsonArray{}, defaulted("x", typed, 9)));
    EXPECT_EQ(typed, 2);
}

TEST(JsonFieldsTest, InferredCodecsAndCustomConversionsCommitOnlyTheSuccessfulPrefix) {
    using namespace json_fields;
    struct Reader {
        int calls = 0;
        Reader() = default;
        Reader(Reader const&) = delete;
        std::expected<int, StarException> operator()(Json const& value) & {
            ++calls;
            if (value.is_null())
                return std::unexpected(ColorException("missing channel"));
            return value.as<int>().transform([&](int n) { return calls * n; });
        }
    } reader;
    Json input = JsonObject{{"position", JsonArray{3, -2}}, {"a", 4}, {"b", 5}, {"c", Json()}};
    Vec2I position;
    int first = 0, skipped = 1, bad = 2, tail = 3;
    std::optional<int> second;
    auto result = read_fields(input, required("position", position), required("a", first, reader),
                              defaulted("c", skipped, 9, reader), optional("b", second, reader),
                              if_present("c", bad, reader), required("a", tail, reader),
                              required("absent", tail));
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().is<ColorException>());
    EXPECT_EQ(position, Vec2I(3, -2));
    EXPECT_EQ(first, 4);
    EXPECT_EQ(skipped, 9);
    EXPECT_EQ(second, 10);
    EXPECT_EQ(reader.calls, 3);
    EXPECT_EQ(bad, 2);
    EXPECT_EQ(tail, 3);
}

TEST(JsonFieldsTest, AssigningTheSourceAndReentrantConversionKeepTheOriginalSnapshot) {
    using namespace json_fields;
    Json source = JsonObject{{"first", 1}, {"next", 2}, {"last", 3}};
    int next = 0, last = 0;
    auto replace = [&](Json const& value) {
        source = JsonObject{{"last", 9}};
        return value.as<std::int64_t>();
    };
    ASSERT_TRUE(read_fields(source, required("first", source), required("next", next, replace),
                            required("last", last)));
    EXPECT_EQ(next, 2);
    EXPECT_EQ(last, 3);
    EXPECT_EQ(source, Json(JsonObject{{"last", 9}}));
}

TEST(JsonFieldsTest, OptionalConversionFailureKeepsThePreviousPayload) {
    using namespace json_fields;
    std::optional<int> value = 3;
    std::function<int(Json const&)> empty;
    ASSERT_TRUE(read_fields(JsonObject{}, if_present("x", value, empty)));
    EXPECT_FALSE(read_fields(JsonObject{{"x", 5}}, optional("x", value, empty)));
    EXPECT_EQ(value, 3);
    ASSERT_TRUE(
        read_fields(JsonObject{{"x", true}},
                    optional("x", value, [offset = std::make_unique<int>(7)](Json const& v) {
                        return v.is_type(Json::Type::Bool) ? *offset : 0;
                    })));
    EXPECT_EQ(value, 7);
}

TEST(JsonDiagnosticTest, NestedKeysIndicesAndConvertedComponentsRetainTheLeaf) {
    using namespace json_fields;
    auto decode = [] {
        StringMap<List<Vec2F>> tracks;
        Json source = JsonObject{
            {"tracks", JsonObject{{"a.b[2]", JsonArray{JsonArray{1, 2}, JsonArray{3, "normal"}}}}}};
        return read_fields(source, required("tracks", tracks));
    };
    auto result = decode();
    ASSERT_FALSE(result);
    auto const& error = result.error();
    EXPECT_TRUE(error.is<JsonException>());
    auto detail = error.diagnostic_summary()->json;
    ASSERT_TRUE(detail);
    EXPECT_EQ(detail->path(), R"(tracks["a.b[2]"][1][1])");
    EXPECT_EQ(detail->expected, "float");
    EXPECT_EQ(detail->actual, "string");
    EXPECT_EQ(detail->value, R"("normal")");
    EXPECT_TRUE(exception_summary(error).contains(detail->path()));
    EXPECT_TRUE(error.what().contains(detail->path()));
    EXPECT_EQ(error.what().find("JSON path:"), error.what().rfind("JSON path:"));
}

TEST(JsonDiagnosticTest, MissingNullWrongContainerAndInvalidWeightAreDistinct) {
    using namespace json_fields;
    int number = 7;
    auto missing = read_fields(JsonObject{}, required("x", number));
    auto null = read_fields(JsonObject{{"x", Json()}}, required("x", number));
    auto scalar = read_fields(Json(false), required("x", number));
    ASSERT_FALSE(missing);
    ASSERT_FALSE(null);
    ASSERT_FALSE(scalar);
    for (auto const& error : {missing.error(), null.error(), scalar.error()})
        ASSERT_TRUE(error.diagnostic_summary()->json);
    EXPECT_EQ(missing.error().diagnostic_summary()->json->path(), "x");
    EXPECT_EQ(missing.error().diagnostic_summary()->json->actual, "missing");
    EXPECT_EQ(null.error().diagnostic_summary()->json->actual, "null");
    EXPECT_EQ(scalar.error().diagnostic_summary()->json->path(), "$");
    EXPECT_EQ(scalar.error().diagnostic_summary()->json->expected, "object");
    EXPECT_EQ(number, 7);

    auto weight = json_decode<WeightedPool<int>>(JsonArray{JsonArray{0, 2}, JsonArray{"bad"}});
    ASSERT_FALSE(weight);
    ASSERT_TRUE(weight.error().diagnostic_summary()->json);
    EXPECT_EQ(weight.error().diagnostic_summary()->json->path(), "[1][0]");
    auto item =
        json_decode<WeightedPool<Color>>(JsonArray{JsonObject{{"weight", 0}, {"item", "#ggg"}}});
    ASSERT_FALSE(item);
    EXPECT_TRUE(item.error().is<ColorException>());
    ASSERT_TRUE(item.error().diagnostic_summary()->json);
    EXPECT_EQ(item.error().diagnostic_summary()->json->path(), "[0].item");
    EXPECT_EQ(item.error().diagnostic_summary()->json->value, R"("#ggg")");
}

TEST(JsonDiagnosticTest, ConverterContextDoesNotMutateSharedCausesOrRenderWholeInputs) {
    using namespace json_fields;
    auto cause = ColorException("bad channel", false).with_context("reading palette");
    auto reject = [&](Json const&) -> std::expected<int, StarException> {
        return std::unexpected(cause);
    };
    int value = 0;
    std::string text = "a\n\"b";
    text.append(91, 'x');
    text += "雪not-visible";
    auto bad =
        read_fields(JsonObject{{"line\nbreak", text}}, required("line\nbreak", value, reject));
    ASSERT_FALSE(bad);
    EXPECT_TRUE(bad.error().is<ColorException>());
    EXPECT_TRUE(bad.error().what().contains("reading palette"));
    EXPECT_TRUE(bad.error().what().contains("bad channel"));
    EXPECT_FALSE(cause.diagnostic_summary()->json);
    auto detail = bad.error().diagnostic_summary()->json;
    ASSERT_TRUE(detail);
    EXPECT_EQ(detail->path(), R"(["line\nbreak"])");
    EXPECT_TRUE(detail->value.starts_with(R"("a\n\"b)"));
    EXPECT_FALSE(detail->value.contains("not-visible"));
    EXPECT_TRUE(detail->value.ends_with("..."));
    auto object = json_decode<float>(JsonObject{{"private", "not-visible"}});
    ASSERT_FALSE(object);
    ASSERT_TRUE(object.error().diagnostic_summary()->json);
    EXPECT_EQ(object.error().diagnostic_summary()->json->value, "object (1 member)");
    EXPECT_FALSE(object.error().what().contains("not-visible"));
}

TEST(JsonDiagnosticTest, EncodeAndSetFailuresUseInputPositionsRatherThanUniqueCount) {
    auto ids =
        json_encode(List<List<PositiveId>>{{PositiveId{2}}, {PositiveId{5}, PositiveId{-1}}});
    ASSERT_FALSE(ids);
    ASSERT_TRUE(ids.error().diagnostic_summary()->json);
    EXPECT_EQ(ids.error().diagnostic_summary()->json->path(), "[1][1]");
    auto names = json_decode<StringSet>(JsonArray{"ok", "ok", false});
    ASSERT_FALSE(names);
    ASSERT_TRUE(names.error().diagnostic_summary()->json);
    EXPECT_EQ(names.error().diagnostic_summary()->json->path(), "[2]");
}

TEST(JsonContractTest, VectorConversionChecksShapeBeforeFirstInvalidComponent) {
    auto wrongShape = json_decode<Vec2F>(JsonArray{JsonObject()});
    ASSERT_FALSE(wrongShape);
    EXPECT_NE(std::string_view(wrongShape.error().what()).find("array of size 2"),
              std::string_view::npos);
    auto wrongComponent = json_decode<Vec2F>(JsonArray{"first", JsonObject()});
    ASSERT_FALSE(wrongComponent);
    EXPECT_NE(std::string_view(wrongComponent.error().what()).find("string"),
              std::string_view::npos);
    auto valid = json_decode<Vec2F>(JsonArray{2, -0.25});
    ASSERT_TRUE(valid);
    EXPECT_EQ((*valid)[0], 2.0f);
    EXPECT_EQ((*valid)[1], -0.25f);
}

TEST(JsonContractTest, ListConversionUsesOneMutableLvalueConverter) {
    struct Converter {
        int total = 0;
        std::expected<int, StarException> operator()(Json const& value) & {
            auto number = value.as<std::int64_t>();
            if (!number)
                return std::unexpected(std::move(number.error()));
            return total += static_cast<int>(*number);
        }
    };
    auto result = json_to_list<int>(JsonArray{2, 3, 4}, Converter{});
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (List<int>{2, 5, 9}));
}

TEST(JsonContractTest, EqualNumericKeysShareHashesRecursively) {
    for (auto const& [integer, floating] : std::array<std::pair<Json, Json>, 7>{
             {{Json(1), Json(1.0)},
              {Json(0), Json(-0.0)},
              {Json(0.0), Json(-0.0)},
              {Json(std::numeric_limits<std::int64_t>::min()), Json(-0x1p63)},
              {Json(std::int64_t{9007199254740992}), Json(0x1p53)},
              {Json(JsonArray{1, JsonObject{{"level", 0}}}),
               Json(JsonArray{1.0, JsonObject{{"level", -0.0}}})},
              {Json(JsonObject{{"level", 1}, {"fraction", 1.25}}),
               Json(JsonObject{{"fraction", 1.25}, {"level", 1.0}})}}}) {
        expect_equivalent_key_lookup(integer, floating);
    }
}

TEST(JsonContractTest, NumericHashKeepsLargeIntegersDistinctFromRoundedFloats) {
    Json exact(std::int64_t{9007199254740992});
    Json adjacent(std::int64_t{9007199254740993});
    Json rounded(0x1p53);
    EXPECT_EQ(exact, rounded);
    EXPECT_NE(adjacent, rounded);
    EXPECT_NE(Json(std::numeric_limits<std::int64_t>::max()), Json(0x1p63));

    std::unordered_map<Json, int, Star::ValueHash<Json>> values;
    values.emplace(exact, 1);
    values.emplace(adjacent, 2);
    values.emplace(Json(std::numeric_limits<std::int64_t>::max()), 3);
    values.emplace(Json(0x1p63), 4);
    ASSERT_EQ(values.size(), 4u);
    auto first = values.find(rounded);
    ASSERT_NE(first, values.end());
    EXPECT_EQ(first->second, 1);
    auto second = values.find(adjacent);
    ASSERT_NE(second, values.end());
    EXPECT_EQ(second->second, 2);
    auto outside = values.find(Json(0x1p63));
    ASSERT_NE(outside, values.end());
    EXPECT_EQ(outside->second, 4);
}

TEST(JsonContractTest, UnchangedNumericHashDomainsKeepNativeBytes) {
    // Integer and nonintegral floating hashes retain their pre-cutover domain
    // byte and native scalar bytes; normalization changes only integral floats.
    for (auto integer :
         {std::int64_t{0}, std::int64_t{-17}, std::numeric_limits<std::int64_t>::min(),
          std::numeric_limits<std::int64_t>::max()}) {
        XXHash3 historical;
        char tag = 3;
        historical.push(std::span<char const>(&tag, 1));
        historical.push(
            std::span<char const>(reinterpret_cast<char const*>(&integer), sizeof(integer)));
        EXPECT_EQ(Star::ValueHash<Json>()(Json(integer)), historical.digest());
    }
    for (double floating : {0.5, -1.25, 0x1p63, std::numeric_limits<double>::denorm_min()}) {
        XXHash3 historical;
        char tag = 1;
        historical.push(std::span<char const>(&tag, 1));
        historical.push(
            std::span<char const>(reinterpret_cast<char const*>(&floating), sizeof(floating)));
        EXPECT_EQ(Star::ValueHash<Json>()(Json(floating)), historical.digest());
    }
}

TEST(JsonContractTest, ObjectHashFastPathsPreserveHistoricalStreamAndEquivalentKeys) {
    // Build the historical stream explicitly: object tag, sorted UTF-8 keys,
    // then recursive value bytes, with no member counts or key lengths.
    auto objectBytes = [] { return std::string(1, static_cast<char>(Json::Type::Object)); };
    auto integerBytes = [](std::int64_t value) {
        std::string bytes(1, static_cast<char>(Json::Type::Int));
        bytes.append(reinterpret_cast<char const*>(&value), sizeof(value));
        return bytes;
    };
    for (auto count : {8, 9}) {
        JsonObject object;
        auto bytes = objectBytes();
        for (int i = 0; i < count; ++i) {
            object.try_emplace(String(std::to_string(count - i - 1)), count - i - 1);
            bytes += std::to_string(i) + integerBytes(i);
        }
        XXHash3 historical;
        historical.push(std::span<char const>(bytes));
        EXPECT_EQ(Star::ValueHash<Json>()(Json(std::move(object))), historical.digest());
    }
    auto emptyBytes = objectBytes();
    auto singletonBytes = objectBytes() + "value" + integerBytes(0);
    auto nestedBytes = objectBytes() + "child" + singletonBytes;
    auto multiBytes =
        objectBytes() + "a" + nestedBytes + "empty" + emptyBytes + "z" + integerBytes(1);

    struct Case {
        Json stored;
        Json equivalent;
        std::string historicalBytes;
    };
    for (auto const& entry : std::array<Case, 4>{
             {{JsonObject{}, JsonObject{}, emptyBytes},
              {JsonObject{{"value", 0}}, JsonObject{{"value", -0.0}}, singletonBytes},
              {JsonObject{{"child", JsonObject{{"value", 0}}}},
               JsonObject{{"child", JsonObject{{"value", 0.0}}}}, nestedBytes},
              {JsonObject{{"z", 1},
                          {"empty", JsonObject{}},
                          {"a", JsonObject{{"child", JsonObject{{"value", 0}}}}}},
               JsonObject{{"a", JsonObject{{"child", JsonObject{{"value", -0.0}}}}},
                          {"empty", JsonObject{}},
                          {"z", 1.0}},
               multiBytes}}}) {
        expect_equivalent_key_lookup(entry.stored, entry.equivalent);
        XXHash3 historical;
        historical.push(std::span<char const>(entry.historicalBytes));
        EXPECT_EQ(Star::ValueHash<Json>()(entry.stored), historical.digest());
        EXPECT_EQ(Star::ValueHash<Json>()(entry.equivalent), historical.digest());
    }
}

TEST(JsonContractTest, HeterogeneousKeysDistinguishBoundedArraysFromByteViews) {
    char const key[] = {'a', '\0', 'b'};
    char const raw[] = {'a', 'b'};
    std::string bytes(key, sizeof(key));
    Json object = JsonObject{{"a", 1}, {"ab", 2}, {String(bytes), 3}, {"0", 4}};
    EXPECT_EQ(object.get<int>(key), 1);
    EXPECT_EQ(object.get<int>(raw), 2);
    EXPECT_EQ(object.get<int>(std::string_view(bytes)), 3);
    EXPECT_EQ(object.get<int>(StringView(bytes), 0), 3);
    EXPECT_EQ(object.get<int>(std::string("0")), 4);
    EXPECT_EQ(object.get<int>(String("ab")), 2);
    EXPECT_EQ(object.contains(StringView(bytes)), true);
    auto value = object.find(std::string_view(bytes));
    ASSERT_TRUE(value && *value);
    EXPECT_EQ((**value).get(), Json(3));
    auto optional = object.opt<int>(StringView(bytes));
    ASSERT_TRUE(optional);
    EXPECT_EQ(*optional, 3);
    EXPECT_EQ(Json(JsonArray{9}).get<int>(0), 9);
    auto absent = object.get<int>(std::string_view("absent-tail", 6));
    ASSERT_FALSE(absent);
    EXPECT_EQ(absent.error().diagnostic_summary()->json->path(), "absent");
}

TEST(JsonContractTest, CheckedBorrowsPreserveSnapshotsAndConversionErrors) {
    Json const original = JsonArray{"old"};
    auto items = original.array_ref();
    ASSERT_TRUE(items);
    ASSERT_EQ(items->get().size(), 1u);
    auto text = items->get()[0].string_ref();
    ASSERT_TRUE(text);
    auto changed = original.set(0, "new");
    ASSERT_TRUE(changed);
    EXPECT_EQ(*changed, Json(JsonArray{"new"}));
    EXPECT_EQ(text->get(), String("old"));
    auto wrongString = original.string_ref();
    ASSERT_FALSE(wrongString);
    EXPECT_TRUE(wrongString.error().is<JsonException>());
    EXPECT_NE(std::string_view(wrongString.error().what())
                  .find("Cannot convert from array to string"),
              std::string_view::npos);
    auto wrongArray = items->get()[0].array_ref();
    ASSERT_FALSE(wrongArray);
    EXPECT_TRUE(wrongArray.error().is<JsonException>());
    EXPECT_NE(std::string_view(wrongArray.error().what())
                  .find("Improper conversion to JsonArray from string"),
              std::string_view::npos);
}

TEST(JsonContractTest, BorrowedLookupDistinguishesMissingNullAndWrongContainer) {
    Json object = JsonObject{{"null", Json()}, {"child", JsonObject{{"value", 7}}}};
    auto missing = object.find("missing");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(*missing);
    auto null = object.find("null");
    ASSERT_TRUE(null);
    ASSERT_TRUE(*null);
    EXPECT_TRUE((*null)->get().is_null());
    auto child = object.find("child");
    ASSERT_TRUE(child);
    ASSERT_TRUE(*child);

    auto changed = object.set("child", 99);
    ASSERT_TRUE(changed);
    auto originalValue = (*child)->get().get<std::int64_t>("value");
    ASSERT_TRUE(originalValue);
    EXPECT_EQ(*originalValue, 7);
    auto changedValue = changed->get<std::int64_t>("child");
    ASSERT_TRUE(changedValue);
    EXPECT_EQ(*changedValue, 99);

    Json array = JsonArray{Json(), 8};
    auto first = array.find(std::size_t{0});
    ASSERT_TRUE(first);
    ASSERT_TRUE(*first);
    EXPECT_TRUE((*first)->get().is_null());
    auto outside = array.find(std::size_t{2});
    ASSERT_TRUE(outside);
    EXPECT_FALSE(*outside);
    auto wrongIndex = object.find(std::size_t{0});
    ASSERT_FALSE(wrongIndex);
    EXPECT_TRUE(wrongIndex.error().is<JsonException>());
    auto wrongKey = array.find("value");
    ASSERT_FALSE(wrongKey);
    EXPECT_TRUE(wrongKey.error().is<JsonException>());
}

TEST(JsonContractTest, DefaultsPreserveKeyIndexAndUntypedNullPolicies) {
    Json object = JsonObject{{"null", Json()}, {"wrong", "text"}};
    Json array = JsonArray{Json(), "text"};
    auto keyed = object.get<std::int64_t>("null", 5);
    ASSERT_TRUE(keyed);
    EXPECT_EQ(*keyed, 5);
    auto missing = object.get<std::int64_t>("missing", 5);
    ASSERT_TRUE(missing);
    EXPECT_EQ(*missing, 5);
    auto indexed = array.get<std::int64_t>(std::size_t{0}, 5);
    ASSERT_FALSE(indexed);
    EXPECT_TRUE(indexed.error().is<JsonException>());
    auto outside = array.get<std::int64_t>(std::size_t{2}, 5);
    ASSERT_TRUE(outside);
    EXPECT_EQ(*outside, 5);
    auto outsideWithoutDefault = array.get<std::int64_t>(std::size_t{2});
    ASSERT_FALSE(outsideWithoutDefault);
    EXPECT_TRUE(outsideWithoutDefault.error().is<JsonException>());
    auto wrongKey = object.get<std::int64_t>("wrong", 5);
    ASSERT_FALSE(wrongKey);
    auto wrongIndex = array.get<std::int64_t>(std::size_t{1}, 5);
    ASSERT_FALSE(wrongIndex);

    auto rawKey = object.get("null", 5);
    ASSERT_TRUE(rawKey);
    EXPECT_TRUE(rawKey->is_null());
    auto rawIndex = array.get(std::size_t{0}, 5);
    ASSERT_TRUE(rawIndex);
    EXPECT_TRUE(rawIndex->is_null());
    auto optional = object.opt<std::int64_t>("null");
    ASSERT_TRUE(optional);
    EXPECT_FALSE(*optional);
    auto absentOptional = object.opt<std::int64_t>("missing");
    ASSERT_TRUE(absentOptional);
    EXPECT_FALSE(*absentOptional);
    auto invalidOptional = object.opt<std::int64_t>("wrong");
    ASSERT_FALSE(invalidOptional);
    auto scalar = Json(1).get<std::int64_t>(std::size_t{0}, 5);
    ASSERT_FALSE(scalar);
}

TEST(JsonContractTest, TypedQueriesPreserveNullDefaultsAndConversionErrors) {
    Json owner = JsonObject{{"array", JsonArray{Json(), 12}}, {"wrong", false}};
    auto nullDefault = owner.query<std::int64_t>("array[0]", 5);
    ASSERT_TRUE(nullDefault);
    EXPECT_EQ(*nullDefault, 5);
    auto missingDefault = owner.query<std::int64_t>("array[8]", 5);
    ASSERT_TRUE(missingDefault);
    EXPECT_EQ(*missingDefault, 5);
    auto value = owner.query<std::int64_t>("array[1]");
    ASSERT_TRUE(value);
    EXPECT_EQ(*value, 12);
    auto nullRequired = owner.query<std::int64_t>("array[0]");
    ASSERT_FALSE(nullRequired);
    auto rawNull = owner.query("array[0]", 5);
    ASSERT_TRUE(rawNull);
    EXPECT_TRUE(rawNull->is_null());
    auto wrong = owner.query<std::int64_t>("wrong", 5);
    ASSERT_FALSE(wrong);
    auto optionalNull = owner.opt_query<std::int64_t>("array[0]");
    ASSERT_TRUE(optionalNull);
    EXPECT_FALSE(*optionalNull);
    auto optionalMissing = owner.opt_query<std::int64_t>("absent");
    ASSERT_TRUE(optionalMissing);
    EXPECT_FALSE(*optionalMissing);
    auto optionalWrong = owner.opt_query<std::int64_t>("wrong");
    ASSERT_FALSE(optionalWrong);
}

TEST(JsonContractTest, NumericHashNormalizationDoesNotNormalizeWireTypes) {
    for (auto const& [value, tag] :
         std::array<std::pair<Json, unsigned char>, 7>{{{Json(), 1},
                                                        {Json(1.0), 2},
                                                        {Json(true), 3},
                                                        {Json(1), 4},
                                                        {Json("text"), 5},
                                                        {Json(JsonArray{1}), 6},
                                                        {Json(JsonObject{{"level", 1}}), 7}}}) {
        DataStreamBuffer stream;
        auto written = stream << value;
        ASSERT_TRUE(written);
        ASSERT_GT(stream.size(), 0u);
        EXPECT_EQ(static_cast<unsigned char>(stream.span()[0]), tag);
        auto sought = stream.seek(0);
        ASSERT_TRUE(sought);
        Json restored;
        auto decoded = stream >> restored;
        ASSERT_TRUE(decoded);
        EXPECT_EQ(restored.type(), value.type());
        EXPECT_EQ(restored, value);
    }
}

TEST(JsonContractTest, RecursiveMergeDistinguishesNullFromDeletion) {
    Json base = JsonObject{{"nested", JsonObject{{"keep", 1}, {"remove", 2}}}};
    Json patch = JsonObject{{"nested", JsonObject{{"remove", Json()}}}};
    EXPECT_EQ(json_merge(base, patch), base);
    EXPECT_EQ(json_merge_nulling(base, patch), (JsonObject{{"nested", JsonObject{{"keep", 1}}}}));
}

TEST(JsonContractTest, WritableMergeMatchesImmutableMergeAndConversion) {
    Json base = JsonObject{{"shared", JsonObject{{"keep", 1}, {"replace", 2}}}};
    Json patch =
        JsonObject{{"shared", JsonObject{{"keep", Json()}, {"replace", 3}}}, {"added", true}};
    for (Json const& left : {Json(), Json(1), base}) {
        for (Json const& right : {Json(), Json(false), Json(JsonArray{}), patch}) {
            auto expected = json_merge(left, right).as<JsonObject>();
            auto actual = json_merge_object(left, right);
            ASSERT_EQ(actual.has_value(), expected.has_value());
            if (expected) {
                EXPECT_EQ(*actual, *expected);
                actual->insert_or_assign("independent", true);
                EXPECT_FALSE(expected->contains("independent"));
            } else {
                EXPECT_EQ(actual.error().what(), expected.error().what());
            }
        }
    }
}

TEST(JsonContractTest, EmptyObjectMergePreservesObjectsAndReplacesOtherValues) {
    auto makeBase = [] {
        return Json(JsonObject{{"object", JsonObject{{"keep", 1}}},
                               {"array", JsonArray{1}},
                               {"scalar", 2},
                               {"null", Json()},
                               {"keepOnNull", 3},
                               {"recursive", JsonObject{{"keep", 4}, {"replace", 5}}}});
    };
    Json const base = makeBase();
    Json const snapshot = makeBase();
    Json const empty = JsonObject{};
    auto expectMerge = [](Json const& left, Json const& overlay, Json const& expected) {
        EXPECT_EQ(json_merge(left, overlay), expected);
        auto object = json_merge_object(left, overlay);
        ASSERT_TRUE(object);
        EXPECT_EQ(Json(std::move(*object)), expected);
    };

    expectMerge(base, empty, snapshot);
    for (Json const& nonObject : {Json(), Json(2), Json(JsonArray{1})})
        expectMerge(nonObject, empty, empty);

    Json const overlay =
        JsonObject{{"object", empty},   {"array", empty},
                   {"scalar", empty},   {"null", empty},
                   {"newEmpty", empty}, {"keepOnNull", Json()},
                   {"newNull", Json()}, {"recursive", JsonObject{{"replace", 6}, {"added", 7}}}};
    Json const expected =
        JsonObject{{"object", JsonObject{{"keep", 1}}},
                   {"array", empty},
                   {"scalar", empty},
                   {"null", empty},
                   {"newEmpty", empty},
                   {"keepOnNull", 3},
                   {"newNull", Json()},
                   {"recursive", JsonObject{{"keep", 4}, {"replace", 6}, {"added", 7}}}};
    expectMerge(base, overlay, expected);
    EXPECT_EQ(base, snapshot);
}

TEST(JsonContractTest, PartialMatchPreservesSharedObjectsAndArrayPatternDirection) {
    Json shared = JsonObject{{"value", std::numeric_limits<double>::quiet_NaN()}};
    Json snapshot = shared;
    EXPECT_TRUE(json_partial_match(shared, snapshot));
    EXPECT_TRUE(json_partial_match(shared, JsonObject{}));

    Json subset = JsonObject{{"id", 1}};
    Json superset = JsonObject{{"id", 1}, {"extra", 2}};
    EXPECT_TRUE(json_partial_match(superset, subset));
    EXPECT_FALSE(json_partial_match(subset, superset));
    EXPECT_TRUE(json_partial_match(JsonArray{subset}, JsonArray{superset}));
    EXPECT_FALSE(json_partial_match(JsonArray{superset}, JsonArray{subset}));
    EXPECT_TRUE(json_partial_match(JsonArray{1, 2, 1}, JsonArray{1, 2, 1}));
}

TEST(JsonContractTest, BinaryStringPreservesLongEmbeddedNullAndCommitsOnlyCompletePayload) {
    std::string bytes(4096, 'x');
    bytes[127] = '\0';
    String text(std::move(bytes));
    Json value(text);
    auto encoded = DataStreamBuffer::serialize(value);
    ASSERT_TRUE(encoded);
    DataStreamBuffer expected;
    ASSERT_TRUE(expected.write<std::uint8_t>(5));
    ASSERT_TRUE(expected.write(text));
    EXPECT_EQ(*encoded, expected.data());

    Json decoded;
    ASSERT_TRUE(DataStreamBuffer::deserialize(decoded, encoded->span()));
    EXPECT_EQ(decoded, value);
    encoded->resize(encoded->size() - 1);
    Json retained = JsonObject{{"keep", 17}};
    auto failed = DataStreamBuffer::deserialize(retained, encoded->span());
    ASSERT_FALSE(failed);
    EXPECT_EQ(retained, Json(JsonObject{{"keep", 17}}));
}

TEST(JsonContractTest, BinaryNestedValuesPreserveWireBytesAndStreamOptions) {
    using namespace std::string_view_literals;
    Json value = JsonArray{JsonObject{{"a", JsonArray{"b", -65, 1.25, true, Json()}}}};
    for (bool legacy : {false, true}) {
        DataStreamBuffer stream;
        stream.set_byte_order(legacy ? ByteOrder::LittleEndian : ByteOrder::BigEndian);
        stream.set_null_terminated_strings(legacy);
        auto expected = legacy ? "\x06\x01\x07\x01"
                                 "a\0"
                                 "\x06\x05\x05"
                                 "b\0"
                                 "\x04\x81\x01\x02\0\0\0\0\0\0\xf4\x3f\x03\x01\x01"sv
                               : "\x06\x01\x07\x01\x01"
                                 "a"
                                 "\x06\x05\x05\x01"
                                 "b"
                                 "\x04\x81\x01\x02\x3f\xf4\0\0\0\0\0\0\x03\x01\x01"sv;
        ASSERT_TRUE(stream << value);
        EXPECT_EQ(std::string_view(stream.span().data(), stream.size()), expected);
        ASSERT_TRUE(stream.seek(0));
        Json decoded;
        ASSERT_TRUE(stream >> decoded);
        EXPECT_EQ(decoded, value);
    }
}

TEST(JsonContractTest, BinaryWriterPinsTheRootAfterTheReentrantHeader) {
    using namespace std::string_view_literals;
    Json value = true;
    std::weak_ptr<JsonArray const> payloadRoot;
    std::string bytes;
    auto beforeStringLength = "\x03\x02\x07\x01\x01"
                              "k"
                              "\x06\x02\x05"sv;
    DataStreamFunctions
        stream({}, [&](std::span<char const> chunk) -> std::expected<std::size_t, StarException> {
            if (bytes.empty()) {
                // The bool tag is already chosen; the payload must use the replacement.
                value = JsonArray{JsonObject{{"k", JsonArray{"text", 9}}}, false};
                payloadRoot = value.array_ptr().value();
            } else if (bytes == beforeStringLength) {
                // Replace the last external owner before the string body is written.
                value = Json();
                EXPECT_FALSE(payloadRoot.expired());
            }
            bytes.append(chunk.data(), chunk.size());
            return chunk.size();
        });
    ASSERT_TRUE(stream << value);
    EXPECT_TRUE(value.is_null());
    EXPECT_TRUE(payloadRoot.expired());
    EXPECT_EQ(bytes, "\x03\x02\x07\x01\x01"
                     "k"
                     "\x06\x02\x05\x04"
                     "text"
                     "\x04\x12\x03\0"sv);
}

TEST(JsonContractTest, BinaryWriterStopsAtShortHeaderOrNestedPayloadWrite) {
    using namespace std::string_view_literals;
    Json value = JsonArray{JsonObject{{"k", "text"}}, false};
    auto expected = "\x06\x02\x07\x01\x01"
                    "k"
                    "\x05\x04"
                    "text"
                    "\x03\0"sv;
    for (std::size_t limit : {0u, 10u}) {
        std::string bytes;
        bool shortWrite = false;
        DataStreamFunctions stream({},
                                   [&](std::span<char const> chunk)
                                       -> std::expected<std::size_t, StarException> {
                                       EXPECT_FALSE(shortWrite);
                                       auto accepted = std::min(limit - bytes.size(), chunk.size());
                                       bytes.append(chunk.data(), accepted);
                                       shortWrite = accepted != chunk.size();
                                       return accepted;
                                   });
        auto result = stream << value;
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().is<EofException>());
        EXPECT_EQ(bytes, expected.substr(0, limit));
    }
}

TEST(JsonContractTest, ArrayMutationBoundsPreserveOriginalValues) {
    for (Json const& original : {Json(JsonArray{}), Json(JsonArray{1, Json(), 3})}) {
        auto snapshot = original;
        auto values = original.as<JsonArray>();
        ASSERT_TRUE(values);
        auto count = values->size();
        for (std::size_t index : {count, count + 1, std::numeric_limits<std::size_t>::max()}) {
            auto replaced = original.set(index, 9);
            auto erased = original.erase(index);
            ASSERT_FALSE(replaced);
            ASSERT_FALSE(erased);
            EXPECT_TRUE(replaced.error().is<JsonException>());
            EXPECT_TRUE(erased.error().is<JsonException>());
            if (index != count) {
                auto inserted = original.insert(index, 9);
                ASSERT_FALSE(inserted);
                EXPECT_TRUE(inserted.error().is<JsonException>());
            }
        }
        auto inserted = original.insert(count, 9);
        auto appended = original.append(9);
        ASSERT_TRUE(inserted);
        ASSERT_TRUE(appended);
        values->push_back(9);
        EXPECT_EQ(*inserted, Json(*values));
        EXPECT_EQ(*appended, Json(*values));
        EXPECT_EQ(original, snapshot);
    }

    Json scalar = 1;
    auto replaced = scalar.set(std::size_t{0}, 9);
    auto inserted = scalar.insert(std::size_t{0}, 9);
    auto appended = scalar.append(9);
    auto erased = scalar.erase(std::size_t{0});
    ASSERT_FALSE(replaced);
    ASSERT_FALSE(inserted);
    ASSERT_FALSE(appended);
    ASSERT_FALSE(erased);
    EXPECT_TRUE(replaced.error().is<JsonException>());
    EXPECT_TRUE(inserted.error().is<JsonException>());
    EXPECT_TRUE(appended.error().is<JsonException>());
    EXPECT_TRUE(erased.error().is<JsonException>());
}

TEST(JsonContractTest, ArrayMutationsAcceptSelfAndBorrowedChildrenWithoutChangingSnapshots) {
    Json original = JsonArray{JsonObject{{"value", 7}}, Json(), 3};
    auto snapshot = original;
    auto child = original.find(std::size_t{0});
    ASSERT_TRUE(child);
    ASSERT_TRUE(*child);
    Json childSnapshot = (*child)->get();

    for (std::size_t index : {std::size_t{0}, std::size_t{1}, std::size_t{2}}) {
        auto replaced = original.set(index, original);
        auto inserted = original.insert(index, original);
        auto erased = original.erase(index);
        ASSERT_TRUE(replaced);
        ASSERT_TRUE(inserted);
        ASSERT_TRUE(erased);
        JsonArray expected{childSnapshot, Json(), 3};
        expected[index] = snapshot;
        EXPECT_EQ(*replaced, Json(expected));
        expected = JsonArray{childSnapshot, Json(), 3};
        expected.insert(expected.begin() + index, snapshot);
        EXPECT_EQ(*inserted, Json(expected));
        expected = JsonArray{childSnapshot, Json(), 3};
        expected.erase(expected.begin() + index);
        EXPECT_EQ(*erased, Json(expected));
    }
    auto appended = original.append(original);
    auto borrowed = original.insert(std::size_t{1}, (*child)->get());
    ASSERT_TRUE(appended);
    ASSERT_TRUE(borrowed);
    EXPECT_EQ(*appended, (Json(JsonArray{childSnapshot, Json(), 3, snapshot})));
    EXPECT_EQ(*borrowed, (Json(JsonArray{childSnapshot, childSnapshot, Json(), 3})));
    original = *appended;
    EXPECT_EQ(snapshot, (Json(JsonArray{childSnapshot, Json(), 3})));
    EXPECT_EQ(childSnapshot, (Json(JsonObject{{"value", 7}})));
    EXPECT_EQ(*borrowed, (Json(JsonArray{childSnapshot, childSnapshot, Json(), 3})));
}

TEST(JsonContractTest, DirectObjectTextPreservesTraversalNestedValuesAndKeyQuirks) {
    JsonObject object{{"z", JsonArray{String(std::string_view("a\0b\n", 4)), "水😀", true, Json()}},
                      {"a", JsonObject{{"number", std::numeric_limits<std::int64_t>::min()}}},
                      {"empty", JsonObject{}}};
    auto expected = Json(object).repr(0, false);
    ASSERT_TRUE(expected);
    TextBuffer output;
    output.append("prefix:");
    ASSERT_TRUE(write_text(output, object));
    EXPECT_EQ(output.view(), std::string("prefix:") + expected->utf8());
    auto parsed = Json::parse_json(*expected);
    ASSERT_TRUE(parsed);
    EXPECT_EQ(*parsed, Json(object));

    TextBuffer emptyOutput;
    ASSERT_TRUE(write_text(emptyOutput, JsonObject{}));
    EXPECT_EQ(emptyOutput.view(), "{}");

    String key(std::string_view("é\"key\0suffix", 13));
    TextBuffer keyOutput;
    ASSERT_TRUE(write_text(keyOutput, JsonObject{{key, String(std::string_view("a\0b\n", 4))}}));
    // Raw keys stop at NUL without escaping quotes; values remain JSON-escaped.
    EXPECT_EQ(keyOutput.view(), R"({"é"key":"a\u0000b\n"})");
}

TEST(JsonContractTest, DirectObjectTextValidatesEachKeyAndValueBeforeItsOwnOutput) {
    struct Case {
        JsonObject value;
        std::string prefix;
    };
    String invalid(std::string_view("bad\xff", 4));
    String invalidKey(std::string_view("key\0\xff", 5));
    for (auto const& entry : std::array<Case, 4>{
             {{JsonObject{{invalidKey, invalid}}, "prefix:{"},
              {JsonObject{{"key", invalid}}, "prefix:{\"key\":"},
              {JsonObject{{"key", JsonArray{1, invalid, 2}}}, "prefix:{\"key\":[1,"},
              {JsonObject{{"key", JsonObject{{invalidKey, 1}}}}, "prefix:{\"key\":{"}}}) {
        TextBuffer output;
        output.append("prefix:");
        auto written = write_text(output, entry.value);
        ASSERT_FALSE(written);
        EXPECT_TRUE(written.error().is<UnicodeException>());
        EXPECT_EQ(output.view(), entry.prefix);
    }
}

TEST(JsonContractTest, BuilderOwnedKeysValidateUnicodeBeforeChangingState) {
    using namespace std::string_view_literals;
    auto parsed = Json::parse_json(R"({"long UTF-8 key 水😀":{"水\u0000\ud83d\ude00":1}})");
    ASSERT_TRUE(parsed);
    EXPECT_EQ(*parsed,
              (Json(JsonObject{{"long UTF-8 key 水😀", JsonObject{{String("水\0😀"sv), 1}}}})));

    JsonBuilderStream builder;
    ASSERT_TRUE(builder.begin_object());
    std::array invalidUtf32{U'水', char32_t{0x110000}};
    auto utf32Error = builder.object_key(invalidUtf32);
    ASSERT_FALSE(utf32Error);
    EXPECT_TRUE(utf32Error.error().is<UnicodeException>());
    auto utf8Error = builder.object_key_utf8("水\0\xff"sv);
    ASSERT_FALSE(utf8Error);
    EXPECT_TRUE(utf8Error.error().is<UnicodeException>());
    EXPECT_EQ(builder.stack_size(), 1u);
    ASSERT_TRUE(builder.object_key_utf8("水\0😀"sv));
    ASSERT_TRUE(builder.put_integer("2"));
    ASSERT_TRUE(builder.end_object());
    auto result = builder.take_top();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (Json(JsonObject{{String("水\0😀"sv), 2}})));
}

TEST(JsonContractTest, BuilderKeysKeepBothVirtualStringCallbacks) {
    struct Builder : JsonBuilderStream {
        std::expected<void, StarException> put_string(std::span<char32_t const> text) override {
            EXPECT_TRUE(std::ranges::equal(text, std::u32string_view(U"utf32")));
            return JsonBuilderStream::put_string(std::u32string_view(U"replacement32"));
        }
        std::expected<void, StarException> put_string_utf8(std::string_view text) override {
            if (text == "reject")
                return std::unexpected(JsonParsingException("callback rejected key"));
            EXPECT_EQ(text, "utf8");
            return JsonBuilderStream::put_string_utf8("replacement8");
        }
    } builder;

    ASSERT_TRUE(builder.begin_object());
    auto rejected = builder.object_key_utf8("reject");
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().diagnostic_summary()->reason, "callback rejected key");
    EXPECT_EQ(builder.stack_size(), 1u);
    ASSERT_TRUE(builder.object_key_utf8("utf8"));
    ASSERT_TRUE(builder.put_integer("8"));
    ASSERT_TRUE(builder.object_key(std::u32string_view(U"utf32")));
    ASSERT_TRUE(builder.put_integer("32"));
    ASSERT_TRUE(builder.end_object());
    auto result = builder.take_top();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (Json(JsonObject{{"replacement8", 8}, {"replacement32", 32}})));
}

TEST(JsonContractTest, BuilderDuplicateKeysReportInReverseAndConsumeOnlyVisitedEntries) {
    JsonBuilderStream builder;
    ASSERT_TRUE(builder.begin_object());
    ASSERT_TRUE(builder.object_key_utf8("retained key"));
    ASSERT_TRUE(builder.put_integer("1"));
    ASSERT_TRUE(builder.object_key_utf8("first duplicate with a long key"));
    ASSERT_TRUE(builder.put_integer("2"));
    ASSERT_TRUE(builder.object_key(std::u32string_view(U"second duplicate with a long key")));
    ASSERT_TRUE(builder.put_integer("3"));
    ASSERT_TRUE(builder.object_key_utf8("first duplicate with a long key"));
    ASSERT_TRUE(builder.put_integer("4"));
    ASSERT_TRUE(builder.object_key_utf8("second duplicate with a long key"));
    ASSERT_TRUE(builder.put_integer("5"));
    auto duplicate = builder.end_object();
    ASSERT_FALSE(duplicate);
    EXPECT_TRUE(duplicate.error().is<JsonParsingException>());
    EXPECT_EQ(duplicate.error().diagnostic_summary()->reason,
              "Json object contains a duplicate entry for key 'second duplicate with a long key'");
    EXPECT_EQ(builder.stack_size(), 5u);
    ASSERT_TRUE(builder.end_object());
    auto recovered = builder.take_top();
    ASSERT_TRUE(recovered);
    EXPECT_EQ(*recovered,
              (Json(JsonObject{{"retained key", 1}, {"first duplicate with a long key", 2}})));
}

TEST(JsonContractTest, BuilderMalformedClosesKeepStringRolesAndConsumeIncompletePairs) {
    JsonBuilderStream builder;
    ASSERT_TRUE(builder.begin_object());
    ASSERT_TRUE(builder.object_key_utf8("orphan"));
    auto incomplete = builder.end_object();
    ASSERT_FALSE(incomplete);
    EXPECT_EQ(incomplete.error().diagnostic_summary()->reason, "Incomplete JSON builder stream");
    EXPECT_EQ(builder.stack_size(), 1u);

    ASSERT_TRUE(builder.object_key_utf8("child"));
    ASSERT_TRUE(builder.begin_object());
    ASSERT_TRUE(builder.object_key_utf8("first"));
    ASSERT_TRUE(builder.put_string_utf8("value"));
    ASSERT_TRUE(builder.object_key_utf8("last"));
    ASSERT_TRUE(builder.end_array());
    ASSERT_TRUE(builder.end_object());
    auto recovered = builder.take_top();
    ASSERT_TRUE(recovered);
    EXPECT_EQ(*recovered, (Json(JsonObject{{"child", JsonArray{"first", "value", "last"}}})));

    ASSERT_TRUE(builder.begin_array());
    ASSERT_TRUE(builder.object_key_utf8("ordinary JSON string key"));
    ASSERT_TRUE(builder.put_integer("7"));
    ASSERT_TRUE(builder.end_object());
    auto reversedClose = builder.take_top();
    ASSERT_TRUE(reversedClose);
    EXPECT_EQ(*reversedClose, (Json(JsonObject{{"ordinary JSON string key", 7}})));
}

TEST(JsonContractTest, BuilderCopyAndMoveKeepIndependentActiveNestedContainers) {
    JsonBuilderStream original;
    ASSERT_TRUE(original.begin_array());
    ASSERT_TRUE(original.put_integer("1"));
    ASSERT_TRUE(original.begin_object());
    ASSERT_TRUE(original.object_key_utf8("items in a long-lived nested container"));
    ASSERT_TRUE(original.begin_array());
    ASSERT_TRUE(original.put_integer("2"));

    JsonBuilderStream copied(original);
    JsonBuilderStream copyAssigned;
    ASSERT_TRUE(copyAssigned.begin_object());
    ASSERT_TRUE(copyAssigned.object_key_utf8("discarded copy destination key"));
    copyAssigned = original;
    JsonBuilderStream moved(std::move(original));
    JsonBuilderStream assigned;
    ASSERT_TRUE(assigned.begin_object());
    ASSERT_TRUE(assigned.object_key_utf8("discarded move destination key"));
    assigned = std::move(moved);

    for (auto builder : std::array{std::ref(copied), std::ref(copyAssigned), std::ref(assigned)}) {
        ASSERT_TRUE(builder.get().put_integer("3"));
        ASSERT_TRUE(builder.get().end_array());
        ASSERT_TRUE(builder.get().end_object());
        ASSERT_TRUE(builder.get().end_array());
        auto result = builder.get().take_top();
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, (Json(JsonArray{1, JsonObject{{"items in a long-lived nested container",
                                                          JsonArray{2, 3}}}})));
    }

    for (auto builder : std::array{std::ref(original), std::ref(moved)}) {
        ASSERT_TRUE(builder.get().begin_array());
        ASSERT_TRUE(builder.get().put_null());
        ASSERT_TRUE(builder.get().end_array());
        auto result = builder.get().take_top();
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, Json(JsonArray{Json()}));
        auto incomplete = builder.get().end_array();
        ASSERT_FALSE(incomplete);
        EXPECT_TRUE(incomplete.error().is<JsonParsingException>());
        ASSERT_TRUE(builder.get().begin_array());
        ASSERT_TRUE(builder.get().put_integer("7"));
        ASSERT_TRUE(builder.get().end_array());
        auto recovered = builder.get().take_top();
        ASSERT_TRUE(recovered);
        EXPECT_EQ(*recovered, Json(JsonArray{7}));
    }
}
