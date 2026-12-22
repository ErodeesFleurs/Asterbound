import star.json;
import star.set;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.data_stream_extra;
import star.data_stream_devices;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.ordered_map;
import star.logging;
import star.listener;
import std;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.root_base;
import star.root;
import star.versioning_database;
import star.content_runtime;

#include "gtest/gtest.h"

import star.item_database;
import star.map;
import star.byte_array;
import star.format;
import star.game_test;
import star.algorithm;
import star.file;
import star.random;
import star.poly;
import star.vector;
import star.image_metadata_database;
import star.rect;
import star.test_item;

using namespace Star;
using namespace Star::item_test;

const GameTestRegistration ITEM_DISK_LOAD(
    "ItemTest", "TypedDiskLoadDistinguishesFailureUnchangedAndClear", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        if (!fixture.check(bool(database), "load catalog"))
            return;
        auto original = inventory_test_item(**database, "perfectlygenericitem", 3);
        if (!fixture.check(original && *original, "load original stack"))
            return;
        auto slot = *original;
        fixture.check(!(*database)->disk_load(JsonObject{{"invalid", true}}, slot),
                      "malformed save returns an error");
        if (!fixture.check(slot == *original && slot->count() == 3,
                           "failed load preserves item and count"))
            return;
        auto stored = (*database)->disk_store(slot);
        if (!fixture.check(bool(stored), "serialize stack"))
            return;
        fixture.check((*database)->disk_load(*stored, slot) == false && slot == *original,
                      "unchanged save retains identity");
        fixture.check((*database)->disk_load(Json(), slot) == true && !slot,
                      "null save clears occupied slot");
        fixture.check((*database)->disk_load(Json(), slot) == false,
                      "null save leaves empty slot unchanged");
    });

const GameTestRegistration ITEM_FALLBACK_DIAGNOSTICS(
    "ItemTest", "FallbackKeepsDescriptorWhileLogsSeparateSummaryAndSavedState",
    [](GameTest& fixture) {
        class DiagnosticSink final : public LogSink {
        public:
            std::vector<std::pair<LogLevel, std::string>> records;
            std::expected<void, StarException> log(std::string_view text, LogLevel level) override {
                records.emplace_back(level, text);
                return {};
            }
        };
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.logLevel = LogLevel::Error;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root);
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto sink = std::make_shared<DiagnosticSink>();
        sink->set_level(LogLevel::Error);
        (*root)->logger().add_sink(sink);
        auto descriptor =
            ItemDescriptor::create("missing-item-diagnostics-probe", 37,
                                   JsonObject{
                                       {"scriptStorage",
                                        JsonObject{{"savedState", "private-saved-state-marker"}}}});
        ASSERT_TRUE(descriptor);
        auto storedDescriptor = descriptor->to_json().erase("count");
        ASSERT_TRUE(storedDescriptor);
        for (auto level : {LogLevel::Error, LogLevel::Debug}) {
            sink->set_level(level);
            sink->records.clear();
            auto item = (*database)->item(*descriptor);
            ASSERT_TRUE(item);
            ASSERT_TRUE(*item);
            EXPECT_EQ((*item)->name(), "perfectlygenericitem");
            EXPECT_EQ((*item)->count(), 37u);
            EXPECT_EQ((*item)->descriptor().parameters().get("genericItemStorage"),
                      *storedDescriptor);
            bool sawError = false;
            bool sawSavedState = false;
            for (auto const& [recordLevel, text] : sink->records) {
                if (recordLevel == LogLevel::Error) {
                    sawError = true;
                    EXPECT_NE(text.find("missing-item-diagnostics-probe"), std::string::npos);
                    EXPECT_NE(text.find("37"), std::string::npos);
                    EXPECT_EQ(text.find("private-saved-state-marker"), std::string::npos);
                    EXPECT_EQ(text.find("Caused by:"), std::string::npos);
                    EXPECT_EQ(text.find("Details:"), std::string::npos);
                }
                if (text.find("private-saved-state-marker") != std::string::npos) {
                    sawSavedState = true;
                    EXPECT_EQ(recordLevel, LogLevel::Debug);
                }
            }
            EXPECT_TRUE(sawError);
            EXPECT_EQ(sawSavedState, level == LogLevel::Debug);
        }
    });

const GameTestRegistration ITEM_COMPARISON("ItemTest", "ItemComparison", [](GameTest& fixture) {
    auto database = fixture.root().content().get<ItemDatabase>();
    ASSERT_TRUE(database);
    auto& itemDatabase = **database;
    auto plainItem = inventory_test_item(itemDatabase, "perfectlygenericitem");
    ASSERT_TRUE(plainItem);
    auto testItem = std::move(*plainItem);
    ASSERT_TRUE(testItem);
    auto parameterizedItem = inventory_test_item(itemDatabase, "perfectlygenericitem", 1,
                                                 JsonObject{{"testParameter", "testValue"}});
    ASSERT_TRUE(parameterizedItem);
    auto testItemParams = std::move(*parameterizedItem);
    ASSERT_TRUE(testItemParams);

    auto plainDescriptor = ItemDescriptor::create("perfectlygenericitem", 1);
    ASSERT_TRUE(plainDescriptor);
    auto parameterizedDescriptor =
        ItemDescriptor::create("perfectlygenericitem", 1,
                               JsonObject{{"testParameter", "testValue"}});
    ASSERT_TRUE(parameterizedDescriptor);

    // Creating an item can add parameters to it: the perfectly generic item is an
    // object item, and objects that retain their placement parameters start with
    // an empty 'scriptStorage' entry so that they stack correctly.  Exact
    // comparisons therefore work on the parameters the created items carry.
    ItemDescriptor testItemExact = testItem->descriptor().singular();
    ItemDescriptor testItemParamsExact = testItemParams->descriptor().singular();
    EXPECT_EQ(testItemExact.parameters(), JsonObject({{"scriptStorage", JsonObject()}}));
    EXPECT_EQ(testItemParamsExact.parameters(),
              JsonObject({{"testParameter", "testValue"}, {"scriptStorage", JsonObject()}}));

    // Parsing formats are checked independently above; matching needs only one
    // representative of each distinct parameter set.
    enum class ParameterClass { Empty, Custom, Storage, CustomStorage };
    struct DescriptorCase {
        char const* label;
        ItemDescriptor descriptor;
        ParameterClass parameters;
    };
    struct ItemCase {
        char const* label;
        Item const* item;
        ParameterClass parameters;
    };
    DescriptorCase const descriptors[]{{"empty parameters", std::move(*plainDescriptor),
                                        ParameterClass::Empty},
                                       {"custom parameters", std::move(*parameterizedDescriptor),
                                        ParameterClass::Custom},
                                       {"scriptStorage", std::move(testItemExact),
                                        ParameterClass::Storage},
                                       {"custom parameters and scriptStorage",
                                        std::move(testItemParamsExact),
                                        ParameterClass::CustomStorage}};
    ItemCase const items[]{{"plain item with scriptStorage", testItem.get(),
                            ParameterClass::Storage},
                           {"custom item with scriptStorage", testItemParams.get(),
                            ParameterClass::CustomStorage}};

    for (bool exactMatch : {false, true}) {
        SCOPED_TRACE(exactMatch ? "exact matching" : "non-exact matching");
        for (auto const& left : descriptors) {
            SCOPED_TRACE(left.label);
            for (auto const& right : descriptors) {
                SCOPED_TRACE(right.label);
                EXPECT_EQ(left.descriptor.matches(right.descriptor, exactMatch),
                          !exactMatch || left.parameters == right.parameters);
            }
            for (auto const& item : items) {
                SCOPED_TRACE(item.label);
                bool expectedMatch = !exactMatch || left.parameters == item.parameters;
                EXPECT_EQ(left.descriptor.matches(*item.item, exactMatch), expectedMatch);
                EXPECT_EQ(item.item->matches(left.descriptor, exactMatch), expectedMatch);
            }
        }
        for (auto const& left : items) {
            SCOPED_TRACE(left.label);
            for (auto const& right : items) {
                SCOPED_TRACE(right.label);
                EXPECT_EQ(left.item->matches(*right.item, exactMatch),
                          !exactMatch || left.parameters == right.parameters);
            }
        }
    }
});

const GameTestRegistration ITEM_STACKING_PRESERVES_COUNTS_AND_NULL_SEMANTICS(
    "ItemTest", "ItemStackingPreservesCountsAndNullSemantics", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto targetResult =
            inventory_test_item(**database, "perfectlygenericitem", 4, JsonObject{{"maxStack", 5}});
        auto sourceResult =
            inventory_test_item(**database, "perfectlygenericitem", 3, JsonObject{{"maxStack", 5}});
        auto differentResult =
            inventory_test_item(**database, "perfectlygenericitem", 3,
                                JsonObject{{"maxStack", 5}, {"testParameter", "different"}});
        ASSERT_TRUE(targetResult);
        ASSERT_TRUE(sourceResult);
        ASSERT_TRUE(differentResult);
        auto target = std::move(*targetResult);
        auto source = std::move(*sourceResult);
        auto different = std::move(*differentResult);
        ASSERT_TRUE(target);
        ASSERT_TRUE(source);
        ASSERT_TRUE(different);
        ASSERT_EQ(target->max_stack(), 5u);

        EXPECT_FALSE(target->stackable_with(std::nullopt));
        EXPECT_EQ(target->could_stack(std::nullopt), 0u);
        EXPECT_FALSE(target->stack_with(std::nullopt));
        EXPECT_TRUE(Item::items_equal(std::nullopt, std::nullopt));
        EXPECT_FALSE(Item::items_equal(std::cref(*target), std::nullopt));
        EXPECT_FALSE(Item::items_equal(std::nullopt, std::cref(*target)));
        EXPECT_TRUE(Item::items_equal(std::cref(*target), std::cref(*source)));
        EXPECT_TRUE(target->matches(*different));
        EXPECT_FALSE(target->matches(*different, true));
        EXPECT_FALSE(target->stackable_with(std::cref(*different)));
        EXPECT_EQ(target->could_stack(std::cref(*different)), 0u);
        EXPECT_FALSE(target->stack_with(std::ref(*different)));
        EXPECT_EQ(different->count(), 3u);
        EXPECT_EQ(target->count(), 4u);

        EXPECT_EQ(target->could_stack(std::cref(*source)), 1u);
        EXPECT_TRUE(target->stack_with(std::ref(*source)));
        EXPECT_EQ(target->count(), 5u);
        EXPECT_EQ(source->count(), 2u);
        EXPECT_EQ(target->could_stack(std::cref(*source)), 0u);
        EXPECT_FALSE(target->stack_with(std::ref(*source)));
        EXPECT_EQ(source->count(), 2u);

        ASSERT_TRUE(target->consume(3));
        EXPECT_EQ(target->could_stack(std::cref(*source)), 2u);
        EXPECT_TRUE(target->stack_with(std::ref(*source)));
        EXPECT_EQ(target->count(), 4u);
        EXPECT_TRUE(source->empty());
        EXPECT_FALSE(target->stack_with(std::ref(*source)));
        EXPECT_EQ(target->count(), 4u);

        // The source may alias the destination: consuming and adding must balance.
        target->set_count(2);
        EXPECT_TRUE(target->stack_with(std::ref(*target)));
        EXPECT_EQ(target->count(), 2u);
    });

const GameTestRegistration
    ITEM_TAKE_OVERFILL("ItemTest", "TakingOverfilledItemConservesCount", [](GameTest& fixture) {
        auto source = GenericItem::create(fixture.root(),
                                          JsonObject{{"itemName", "takeprobe"},
                                                     {"rarity", "common"},
                                                     {"maxStack", 5}},
                                          "/", JsonObject{{"marker", 17}});
        ASSERT_TRUE(source) << source.error().what();
        ASSERT_EQ((*source)->set_count(12, true), 0u);
        auto const original = (*source)->descriptor();

        auto zero = (*source)->take(0);
        ASSERT_TRUE(zero) << zero.error().what();
        EXPECT_FALSE(*zero);
        EXPECT_EQ((*source)->descriptor(), original);

        auto first = (*source)->take(8);
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(*first);
        EXPECT_EQ((*first)->count(), 5u);
        EXPECT_EQ((*source)->count(), 7u);
        EXPECT_TRUE((*first)->matches(original, true));
        EXPECT_TRUE((*source)->matches(original, true));

        auto second = (*source)->take();
        ASSERT_TRUE(second) << second.error().what();
        ASSERT_TRUE(*second);
        EXPECT_EQ((*second)->count(), 5u);
        EXPECT_EQ((*source)->count(), 2u);

        auto last = (*source)->take();
        ASSERT_TRUE(last) << last.error().what();
        ASSERT_TRUE(*last);
        EXPECT_EQ((*last)->count(), 2u);
        EXPECT_TRUE((*source)->empty());
        EXPECT_EQ((*first)->count() + (*second)->count() + (*last)->count(), original.count());
    });

const GameTestRegistration ITEM_BASE_TAGS(
    "ItemTest", "TagsReadBaseConfigAndValidateTheEntireArray", [](GameTest& fixture) {
        Json const config = JsonObject{{"itemName", "tagprobe"}, {"rarity", "common"}};
        Json const parameters = JsonObject{{"itemTags", JsonArray{"instance"}}};
        auto validConfig = config.set("itemTags", JsonArray{"base", "base", "other"});
        ASSERT_TRUE(validConfig) << validConfig.error().what();
        auto valid = GenericItem::create(fixture.root(), *validConfig, "/", parameters);
        ASSERT_TRUE(valid) << valid.error().what();
        EXPECT_EQ((*valid)->has_item_tag("base"), true);
        EXPECT_EQ((*valid)->has_item_tag("other"), true);
        EXPECT_EQ((*valid)->has_item_tag("instance"), false);
        auto tags = (*valid)->item_tags();
        ASSERT_TRUE(tags) << tags.error().what();
        EXPECT_EQ(tags->size(), 2u);
        EXPECT_TRUE(tags->contains("base"));
        EXPECT_TRUE(tags->contains("other"));

        auto absent = GenericItem::create(fixture.root(), config, "/", parameters);
        ASSERT_TRUE(absent) << absent.error().what();
        EXPECT_EQ((*absent)->has_item_tag("instance"), false);

        auto malformedConfig = config.set("itemTags", JsonArray{"base", Json(17)});
        ASSERT_TRUE(malformedConfig) << malformedConfig.error().what();
        auto malformed = GenericItem::create(fixture.root(), *malformedConfig, "/", parameters);
        ASSERT_TRUE(malformed) << malformed.error().what();
        auto hasTag = (*malformed)->has_item_tag("base");
        auto malformedTags = (*malformed)->item_tags();
        ASSERT_FALSE(hasTag);
        ASSERT_FALSE(malformedTags);
        EXPECT_TRUE(hasTag.error().is<JsonException>());
        EXPECT_TRUE(malformedTags.error().is<JsonException>());
    });

const GameTestRegistration ITEM_PARAMETER_UPDATES(
    "ItemTest", "InstanceValueUpdatesPreserveMissingNullAndObjectMerge", [](GameTest& fixture) {
        MutableItem item(fixture.root());
        Json const base = JsonObject{{"baseOnly", 1}, {"shared", 2}};
        Json const instance = JsonObject{{"shared", 3}, {"instanceOnly", 4}};
        Json const merged = JsonObject{{"baseOnly", 1}, {"shared", 3}, {"instanceOnly", 4}};
        Json const config =
            JsonObject{{"itemName", "parameterprobe"}, {"rarity", "common"}, {"probe", base}};
        ASSERT_TRUE(item.initialize(config, "/"));

        auto const initialStorage = item.parameters().object_ptr();
        ASSERT_TRUE(initialStorage);
        ASSERT_TRUE(item.set_instance_value("probe", Json()));
        EXPECT_EQ(item.parameters().object_ptr(), *initialStorage);
        EXPECT_EQ(item.parameters().contains("probe"), false);
        EXPECT_EQ(item.instance_value("probe"), base);

        ASSERT_TRUE(item.set_instance_value("probe", instance));
        auto const saved = item.descriptor();
        EXPECT_EQ(saved.parameters().get("probe"), instance);
        EXPECT_EQ(item.instance_value("probe"), merged);
        auto const savedStorage = saved.parameters().object_ptr();
        ASSERT_TRUE(savedStorage);
        ASSERT_TRUE(item.set_instance_value("probe", instance));
        EXPECT_EQ(item.parameters().object_ptr(), *savedStorage);
        EXPECT_EQ(item.descriptor(), saved);

        ASSERT_TRUE(item.set_instance_value("probe", Json()));
        EXPECT_EQ(item.parameters().contains("probe"), true);
        EXPECT_EQ(item.parameters().get("probe"), Json());
        EXPECT_EQ(item.instance_value("probe"), base);
        EXPECT_EQ(item.config(), config);
    });

const GameTestRegistration ITEM_ICON_NORMALIZATION(
    "ItemTest", "AuthoredAndUpdatedIconsShareNormalization", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();
        Json const layer =
            JsonObject{{"poly", JsonArray{JsonArray{0, 0}, JsonArray{32, 0}, JsonArray{0, 24}}},
                       {"position", JsonArray{9, -13}}};
        Json const config = JsonObject{{"itemName", "iconprobe"},
                                       {"rarity", "common"},
                                       {"inventoryIcon", JsonArray{layer}},
                                       {"secondaryIcon", JsonArray{layer}}};
        MutableItem item(fixture.root());
        ASSERT_TRUE(item.initialize(config, "/"));
        auto authored = item.icon_drawables();
        ASSERT_TRUE(authored);
        ASSERT_EQ(authored->size(), 1u);
        auto secondary = item.secondary_drawables();
        ASSERT_TRUE(secondary);
        ASSERT_TRUE(*secondary);
        EXPECT_EQ(**secondary, *authored);
        auto bounds = Drawable::bound_box_all(**metadata, *authored, true);
        ASSERT_TRUE(bounds) << bounds.error().what();
        EXPECT_NEAR(bounds->center()[0], 0.0f, 0.0001f);
        EXPECT_NEAR(bounds->center()[1], 0.0f, 0.0001f);
        EXPECT_NEAR(std::max(bounds->width(), bounds->height()), 16.0f, 0.0001f);

        auto raw = Drawable::create(**metadata, layer);
        ASSERT_TRUE(raw) << raw.error().what();
        ASSERT_TRUE(item.set_icon_drawables({*raw}));
        EXPECT_EQ(item.icon_drawables(), *authored);
        ASSERT_TRUE(item.set_secondary_icon_drawables(List<Drawable>{*raw}));
        auto updatedSecondary = item.secondary_drawables();
        ASSERT_TRUE(updatedSecondary);
        ASSERT_TRUE(*updatedSecondary);
        EXPECT_EQ(**updatedSecondary, *authored);
        ASSERT_TRUE(item.set_secondary_icon_drawables(List<Drawable>{}));
        EXPECT_TRUE(item.has_secondary_drawables());
        secondary = item.secondary_drawables();
        ASSERT_TRUE(secondary);
        ASSERT_TRUE(*secondary);
        EXPECT_TRUE((*secondary)->empty());
        EXPECT_TRUE(item.display_icon(true).layers.empty());
        ASSERT_TRUE(item.set_secondary_icon_drawables(std::nullopt));
        EXPECT_FALSE(item.has_secondary_drawables());
        EXPECT_TRUE(std::ranges::equal(item.display_icon(true).layers, *authored));
    });

const GameTestRegistration CONSTRUCT_ITEMS("ItemTest", "ConstructItems", [](GameTest& fixture) {
    auto itemDatabase = fixture.root().content().get<ItemDatabase>();
    ASSERT_TRUE(itemDatabase);
    for (auto const& itemName : (*itemDatabase)->all_items()) {
        auto item = inventory_test_item(**itemDatabase, itemName);
        ASSERT_TRUE(item);
    }
});

const GameTestRegistration ITEM_DESCRIPTOR_LARGE_COUNT(
    "ItemTest", "ItemDescriptorLargeCountRoundTripsThroughJsonDiskAndWire", [](GameTest& fixture) {
        auto versions = fixture.root().content().get<VersioningDatabase>();
        if (!fixture.check(bool(versions), "load item versioning database"))
            return;
        for (auto count :
             {(std::uint64_t{1} << 63) + 42, std::numeric_limits<std::uint64_t>::max()}) {
            auto original = ItemDescriptor::create("large-stack", count);
            if (!fixture.check(bool(original),
                               "create descriptor with count greater than INT64_MAX"))
                return;
            auto json = original->to_json();
            // JSON uses a signed integer carrying the count bits, not a rounded double.
            fixture.check(json.get<std::int64_t>("count") == std::bit_cast<std::int64_t>(count),
                          "JSON retains the signed count bits");
            auto jsonRoundTrip = json.repr().and_then(Json::parse).and_then([](Json const& parsed) {
                return ItemDescriptor::create(parsed);
            });
            fixture.check(jsonRoundTrip && *jsonRoundTrip == *original,
                          "large count survives JSON text round trip");

            auto diskRoundTrip = original->disk_store(**versions).and_then([&](Json const& stored) {
                return ItemDescriptor::load_store(**versions, stored);
            });
            fixture.check(diskRoundTrip && *diskRoundTrip == *original,
                          "large count survives disk round trip");

            DataStreamBuffer legacy;
            DataStreamBuffer encoded;
            if (!fixture.check(legacy.write(original->name()) && legacy.write_vlq_u(count) &&
                                   legacy.write(original->parameters()) && encoded.write(*original),
                               "write legacy fields and descriptor at large count"))
                return;
            fixture.check(std::ranges::equal(encoded.span(), legacy.span()),
                          "wire retains the unsigned VLQ count layout");
            ItemDescriptor wireRoundTrip;
            fixture.check(DataStreamBuffer::deserialize(wireRoundTrip, legacy.span()) &&
                              wireRoundTrip == *original,
                          "large count survives wire round trip");
        }
    });

const GameTestRegistration ITEM_DESCRIPTOR_DISK_ENVELOPE(
    "ItemTest", "ItemDescriptorDiskEnvelopePreservesEmptyStates", [](GameTest& fixture) {
        auto versions = fixture.root().content().get<VersioningDatabase>();
        if (!fixture.check(bool(versions), "load item versioning database"))
            return;
        Json const parameters = JsonObject{{"keep", 17}};
        auto namedZero = ItemDescriptor::create("named-zero", 0, parameters);
        auto nameless = ItemDescriptor::create("", 5, parameters);
        if (!fixture.check(namedZero && nameless,
                           "create named zero-count and nameless nonzero-count descriptors"))
            return;
        ItemDescriptor null;
        fixture.check(null.is_null() && !null && null.to_json().is_null(),
                      "default descriptor is null");
        fixture.check(!namedZero->is_null() && bool(*namedZero) && !namedZero->to_json().is_null(),
                      "named descriptor with zero count is not null");
        fixture.check(nameless->is_null() && !*nameless && nameless->to_json().is_null(),
                      "nameless descriptor is null even with a nonzero count");
        fixture.check(!ItemDescriptor::load_store(**versions, Json()),
                      "raw JSON null is not a descriptor disk envelope");

        for (auto const& descriptor : {null, *namedZero, *nameless}) {
            fixture.check(descriptor.is_empty(), "all three descriptor states are empty");
            auto stored = descriptor.disk_store(**versions);
            if (!fixture.check(bool(stored), "store an empty descriptor in an Item envelope"))
                return;
            auto version = stored->get("version");
            auto subVersions = stored->get("subVersions");
            auto content = stored->get("content");
            if (!fixture.check(stored->get<String>("id") == "Item" && version &&
                                   version->is_type(Json::Type::Int) && subVersions &&
                                   subVersions->is_type(Json::Type::Object) && content,
                               "disk envelope retains Item metadata and content"))
                return;
            Json expected = JsonObject{{"name", descriptor.name()},
                                       {"count", descriptor.count()},
                                       {"parameters", descriptor.parameters()}};
            fixture
                .check(*content == expected,
                       "disk content retains all descriptor fields even when plain JSON is null");
            auto loaded = ItemDescriptor::load_store(**versions, *stored);
            fixture.check(loaded && *loaded == descriptor,
                          "current disk envelope restores the exact empty state");

            Json legacy = JsonObject{{"__id", "Item"},
                                     {"__version", *version},
                                     {"__content", *content},
                                     {"subVersions", *subVersions}};
            auto legacyLoaded = ItemDescriptor::load_store(**versions, legacy);
            fixture.check(legacyLoaded && *legacyLoaded == descriptor,
                          "legacy disk envelope restores the exact empty state");
            auto wrongId = stored->set("id", "Player");
            fixture.check(wrongId && !ItemDescriptor::load_store(**versions, *wrongId),
                          "reject another disk envelope type");
        }
    });
