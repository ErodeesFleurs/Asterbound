import std;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.format;
import star.hash;
import star.io_device;
import star.item_descriptor;
import star.json;
import star.set;
import star.string;
import star.test_check;
import star.test_item_printer;

#include "gtest/gtest.h"

using namespace Star;

namespace {

TEST(ItemDescriptorTest, UsesCustomGoogleTestPrinter) {
    auto descriptor = ItemDescriptor::create("fixture", 3);
    ASSERT_TRUE(descriptor);
    EXPECT_EQ(testing::PrintToString(*descriptor), "[fixture, 3, {}]");
}

TEST(ItemTest, ItemDescriptorConstruction) {
    struct ConstructionCase {
        char const* label;
        std::expected<ItemDescriptor, StarException> descriptor;
        String name;
        std::uint64_t count;
        Json parameters;
    };
    Json const emptyParameters = JsonObject();
    Json const customParameters = JsonObject{{"testParameter", "testValue"}};
    ConstructionCase const
        cases[]{{"default construction", ItemDescriptor(), "", 0, emptyParameters},
                {"null JSON", ItemDescriptor::create(Json()), "", 0, emptyParameters},
                {"name-only JSON", ItemDescriptor::create(Json("perfectlygenericitem")),
                 "perfectlygenericitem", 1, emptyParameters},
                {"array: omitted count and parameters",
                 ItemDescriptor::create(JsonArray{"perfectlygenericitem"}),
                 "perfectlygenericitem", 1, emptyParameters},
                {"array: omitted parameters",
                 ItemDescriptor::create(JsonArray{"perfectlygenericitem", 3}),
                 "perfectlygenericitem", 3, emptyParameters},
                {"array: empty parameters",
                 ItemDescriptor::create(JsonArray{"perfectlygenericitem", 3, emptyParameters}),
                 "perfectlygenericitem", 3, emptyParameters},
                {"array: custom parameters",
                 ItemDescriptor::create(JsonArray{"perfectlygenericitem", 3, customParameters}),
                 "perfectlygenericitem", 3, customParameters},
                {"object name: omitted count and parameters",
                 ItemDescriptor::create(JsonObject{{"name", "perfectlygenericitem"}}),
                 "perfectlygenericitem", 1, emptyParameters},
                {"object item: omitted count and parameters",
                 ItemDescriptor::create(JsonObject{{"item", "perfectlygenericitem"}}),
                 "perfectlygenericitem", 1, emptyParameters},
                {"object name: omitted parameters",
                 ItemDescriptor::create(
                     JsonObject{{"name", "perfectlygenericitem"}, {"count", 3}}),
                 "perfectlygenericitem", 3, emptyParameters},
                {"object name: empty parameters",
                 ItemDescriptor::create(JsonObject{{"name", "perfectlygenericitem"},
                                                   {"count", 3},
                                                   {"parameters", emptyParameters}}),
                 "perfectlygenericitem", 3, emptyParameters},
                {"object name: custom parameters",
                 ItemDescriptor::create(JsonObject{{"name", "perfectlygenericitem"},
                                                   {"count", 3},
                                                   {"parameters", customParameters}}),
                 "perfectlygenericitem", 3, customParameters},
                {"direct: omitted parameters",
                 ItemDescriptor::create("perfectlygenericitem", 3), "perfectlygenericitem", 3,
                 emptyParameters},
                {"direct: empty parameters",
                 ItemDescriptor::create("perfectlygenericitem", 3, emptyParameters),
                 "perfectlygenericitem", 3, emptyParameters},
                {"direct: custom parameters",
                 ItemDescriptor::create("perfectlygenericitem", 3, customParameters),
                 "perfectlygenericitem", 3, customParameters}};
    for (auto const& test : cases) {
        SCOPED_TRACE(test.label);
        ASSERT_TRUE(test.descriptor);
        EXPECT_EQ(test.descriptor->name(), test.name);
        EXPECT_EQ(test.descriptor->count(), test.count);
        EXPECT_EQ(test.descriptor->parameters(), test.parameters);
    }
}

TEST(ItemTest, ItemDescriptorTruncatedWirePreservesDestination) {
    auto original = ItemDescriptor::create("old-item", 7, JsonObject{{"old", true}});
    auto incoming =
        ItemDescriptor::create("new-item", 300,
                               JsonObject{{"new", JsonArray{1234, JsonObject{{"nested",
                                                                              "payload"}}}}});
    if (!test_check(original && incoming, "create distinct old and incoming descriptors"))
        return;
    DataStreamBuffer encoded;
    if (!test_check(bool(encoded.write(*incoming)), "serialize incoming descriptor"))
        return;

    auto destination = *original;
    auto originalHash = ValueHash<ItemDescriptor>{}(*original);
    for (std::size_t size = 0; size < encoded.span().size(); ++size) {
        auto read = DataStreamBuffer::deserialize(destination, encoded.span().first(size));
        if (!test_check(!read && read.error().is<EofException>(),
                        "each strict prefix reports EOF") ||
            !test_check(destination == *original &&
                            ValueHash<ItemDescriptor>{}(destination) == originalHash,
                        "truncation preserves the occupied destination and hash"))
            return;
    }
    test_check(DataStreamBuffer::deserialize(destination, encoded.span()) &&
                   destination == *incoming,
               "complete wire value replaces the destination");
}

TEST(ItemTest, ItemDescriptorLegacyWireAcceptsNonObjectParameters) {
    String const name = "legacy-item";
    constexpr std::uint64_t COUNT = 19;
    auto original = ItemDescriptor::create("occupied", 4, JsonObject{{"discard", true}});
    if (!test_check(bool(original), "create occupied destination"))
        return;
    for (Json const& parameters : {Json(), Json(false), Json(42), Json(2.5), Json("old"),
                                   Json(JsonArray{7, "stored"})}) {
        // Construct the wire layout directly: the public constructor requires an object.
        DataStreamBuffer legacy;
        if (!test_check(legacy.write(name) && legacy.write_vlq_u(COUNT) &&
                            legacy.write(parameters),
                        "write legacy descriptor fields directly"))
            return;
        auto destination = *original;
        if (!test_check(DataStreamBuffer::deserialize(destination, legacy.span()) &&
                            destination.name() == name && destination.count() == COUNT,
                        "decode legacy non-object parameters into occupied destination"))
            return;
        if (parameters.is_null()) {
            // A null tag historically yields empty parameters in a fresh destination.
            test_check(destination.parameters() == Json(JsonObject{}),
                       "null tag resets parameters to an empty object");
        } else {
            DataStreamBuffer encoded;
            test_check(destination.parameters() == parameters &&
                           encoded.write(destination) &&
                           std::ranges::equal(encoded.span(), legacy.span()),
                       "legacy scalar and array parameters survive byte-for-byte");
        }
    }
}

TEST(ItemTest, ItemDescriptorValueHashUsesParameterValues) {
    auto left =
        ItemDescriptor::create("item", 3,
                               JsonObject{{"settings", JsonObject{{"x", 0}, {"y", "sample"}}},
                                          {"level", 42},
                                          {"enabled", true}});
    auto equal = ItemDescriptor::create("item", 3,
                                        JsonObject{{"enabled", true},
                                                   {"level", 42.0},
                                                   {"settings",
                                                    JsonObject{{"y", "sample"}, {"x", 0.0}}}});
    if (!test_check(left && equal,
                    "create equal parameters with reordered keys and mixed numeric types"))
        return;
    ValueHash<ItemDescriptor> hash;
    test_check(*left == *equal && hash(*left) == hash(*equal),
               "equal descriptor values have equal hashes");

    HashSet<ItemDescriptor> keys{*left};
    HashSet<std::size_t> hashes{hash(*left)};
    for (int level : {43, 44, 45}) {
        auto variant = left->apply_parameters(JsonObject{{"level", level}});
        if (!test_check(variant && *variant != *left,
                        "different parameters produce a different value"))
            return;
        keys.insert(*variant);
        hashes.insert(hash(*variant));
    }
    test_check(keys.size() == 4 && keys.contains(*equal),
               "hash lookup distinguishes values and finds the equal key");
    test_check(hashes.size() > 1,
               "same-name same-count parameter variants do not all collide");

    auto unchanged = left->apply_parameters({});
    test_check(unchanged && *unchanged == *left,
               "empty parameter override keeps the descriptor unchanged");
    auto overridden = left->apply_parameters(JsonObject{{"settings", JsonObject{{"x", 7}}}});
    auto expected = ItemDescriptor::create("item", 3,
                                           JsonObject{{"settings", JsonObject{{"x", 7}}},
                                                      {"level", 42},
                                                      {"enabled", true}});
    test_check(overridden && expected && *overridden == *expected && *left == *equal,
               "parameter override replaces the whole nested object, preserving other "
               "fields and the original descriptor");
}

TEST(ItemTest, ItemDescriptorLegacyJsonFallbacksAndValidation) {
    Json const data = JsonObject{{"legacy", true}};
    Json const parameters = JsonObject{{"modern", true}};
    auto preferred = ItemDescriptor::create(JsonObject{{"name", "preferred"},
                                                       {"item", false},
                                                       {"data", data},
                                                       {"parameters", parameters}});
    test_check(preferred && preferred->name() == "preferred" &&
                   preferred->parameters() == parameters,
               "name takes precedence over item and parameters takes precedence over data");

    auto fallback = ItemDescriptor::create(JsonObject{{"item", "fallback"},
                                                      {"count", Json()},
                                                      {"data", data},
                                                      {"parameters", Json()}});
    test_check(fallback && fallback->name() == "fallback" && fallback->count() == 1 &&
                   fallback->parameters() == data,
               "named null count and parameters use the defaults");

    auto extraArrayEntry =
        ItemDescriptor::create(JsonArray{"array-item", 3.75, parameters, "ignored"});
    test_check(extraArrayEntry && extraArrayEntry->count() == 3 &&
                   extraArrayEntry->parameters() == parameters,
               "the array form truncates fractional counts and ignores extra entries");
    auto negativeFloat = ItemDescriptor::create(JsonArray{"array-item", -2.75});
    test_check(negativeFloat &&
                   negativeFloat->count() == std::numeric_limits<std::uint64_t>::max() - 1,
               "a negative fractional count truncates as signed before conversion to unsigned");

    struct InvalidSpec {
        Json value;
        std::string_view reason;
    };
    for (auto const& [spec, reason] : std::initializer_list<
             InvalidSpec>{{JsonArray{}, "missing array name"},
                          {JsonArray{"array-item", Json()}, "explicit array null count"},
                          {JsonArray{"array-item", 1, Json()},
                           "explicit array null parameters"},
                          {JsonObject{{"name", Json()}, {"item", "fallback"}},
                           "explicit null name takes precedence over a valid item"},
                          {JsonObject{{"name", "item"}, {"count", 0x1p63}},
                           "count float outside signed range"},
                          {JsonObject{{"name", "item"},
                                      {"data", JsonArray{}},
                                      {"parameters", parameters}},
                           "invalid shadowed legacy data"},
                          {JsonObject{{"name", "item"}, {"data", data}, {"parameters", true}},
                           "non-object parameters"}}) {
        auto result = ItemDescriptor::create(spec);
        test_check(!result && result.error().is<JsonException>(), reason);
    }
    auto malformedBoth = ItemDescriptor::create(
        JsonObject{{"name", "item"}, {"data", JsonArray{}}, {"parameters", true}});
    test_check(!malformedBoth &&
                   std::string_view(malformedBoth.error().what()).contains("from array"),
               "invalid legacy data is reported before invalid modern parameters");
}

}  // namespace
