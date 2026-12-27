#include "gtest/gtest.h"

import std;
import star.item_descriptor;
import star.json;
import star.player_blueprints;
import star.player_log;
import star.string;
import star.test_check;

using namespace Star;

namespace {

TEST(PlayerLog, ExactLegacyDeathCountsRoundTripAndSaturate) {
    Json base = PlayerLog{}.to_json();
    auto decode = [&](Json count) {
        return base.set("deathCount", std::move(count)).and_then(PlayerLog::create);
    };
    constexpr auto MAXIMUM = std::numeric_limits<std::int64_t>::max();
    for (auto count : {std::int64_t{0}, std::int64_t{2147483648}, std::int64_t{9007199254740993},
                       MAXIMUM - 1, MAXIMUM}) {
        auto log = decode(count);
        if (!test_check(log && log->death_count() == count,
                        "preserve exact integer without passing through double"))
            return;
        log->record_death();
        auto saved = log->to_json().get<std::int64_t>("deathCount");
        if (!test_check(saved && *saved == (count == MAXIMUM ? MAXIMUM : count + 1),
                        "increment and saturate on disk"))
            return;
    }
    auto integral = decode(4294967296.0);
    test_check(integral && integral->death_count() == 4294967296LL,
               "retain whole-valued legacy floats");
    test_check(!decode(-1), "reject negative integer");
    test_check(!decode(-0.5), "reject negative fraction");
    test_check(!decode(1.5), "reject positive fraction");
    test_check(!decode(0x1p63), "reject the first double above INT64_MAX");
    test_check(!decode("1"), "reject string counts");
    // Construct nonfinite wire values from runtime bits under Release fast-math.
    for (std::uint64_t bits : {0x7ff0000000000000ULL, 0x7ff8000000000000ULL}) {
        volatile std::uint64_t runtimeBits = bits;
        Json nonfinite(std::bit_cast<double>(std::uint64_t(runtimeBits)));
        auto stored = nonfinite.as<double>();
        if (!test_check(stored && std::bit_cast<std::uint64_t>(*stored) == bits,
                        "retain nonfinite test input bits"))
            return;
        test_check(!decode(std::move(nonfinite)), "reject nonfinite death count");
    }
}

TEST(PlayerLog, LegacySetsStayIndependentAndKeepEmptyCollections) {
    Json save = JsonObject{{"deathCount", 0}, {"playTime", 1.5}, {"introComplete", false},
                           {"scannedObjects", JsonArray{}}, {"radioMessages", JsonArray{"id", "id"}},
                           {"cinematics", JsonArray{"other"}},
                           {"collections", JsonObject{{"empty", JsonArray{}},
                                                      {"museum", JsonArray{"id", "id"}}}}};
    auto log = PlayerLog::create(save);
    ASSERT_TRUE(log);
    auto stored = log->to_json();
    auto entries = stored.get("collections");
    ASSERT_TRUE(entries);
    EXPECT_EQ(*entries, Json(JsonObject{{"empty", JsonArray{}}, {"museum", JsonArray{"id"}}}));
    auto restored = PlayerLog::create(stored);
    ASSERT_TRUE(restored);
    EXPECT_TRUE(restored->has_radio_message("id"));
    EXPECT_FALSE(restored->has_cinematic("id"));
    EXPECT_TRUE(restored->has_cinematic("other"));
    EXPECT_TRUE(restored->has_collectable("museum", "id"));
    EXPECT_FALSE(save.set("collections", JsonObject{{"museum", Json()}}).and_then(PlayerLog::create));
}

TEST(PlayerBlueprintsTest, LegacyEntriesRoundTripWithoutChangingLookupIdentity) {
    auto legacy = ItemDescriptor::create("part", 3, JsonObject{{"tier", 1}});
    auto known = ItemDescriptor::create("part", 1, JsonObject{{"tier", 2}});
    auto orphan = ItemDescriptor::create("part", 1, JsonObject{{"tier", 3}});
    ASSERT_TRUE(legacy && known && orphan);
    auto const legacyJson = legacy->to_json();
    auto const knownJson = known->to_json();
    auto const orphanJson = orphan->to_json();
    auto const save = JsonObject{{"knownBlueprints", JsonArray{legacyJson, knownJson, legacyJson}},
                                 {"newBlueprints", JsonArray{legacyJson, knownJson, orphanJson}}};
    auto book = PlayerBlueprints::create(save);
    ASSERT_TRUE(book) << book.error().what();

    auto expectSave = [&](JsonArray const& expectedKnown, JsonArray const& expectedNew) {
        auto const state = book->to_json();
        auto knownEntries = state.get<JsonArray>("knownBlueprints");
        auto newEntries = state.get<JsonArray>("newBlueprints");
        ASSERT_TRUE(knownEntries && newEntries);
        EXPECT_TRUE(std::ranges::is_permutation(*knownEntries, expectedKnown));
        EXPECT_TRUE(std::ranges::is_permutation(*newEntries, expectedNew));
    };
    expectSave({legacyJson, knownJson}, {legacyJson, knownJson, orphanJson});

    auto const knownStack = known->with_count(7);
    EXPECT_TRUE(book->is_known(knownStack));
    EXPECT_TRUE(book->is_new(knownStack));
    EXPECT_FALSE(book->is_known(*legacy));
    EXPECT_FALSE(book->is_new(*legacy));
    EXPECT_FALSE(book->is_known(*orphan));
    EXPECT_TRUE(book->is_new(*orphan));

    book->mark_as_read(*legacy);
    book->mark_as_read(knownStack);
    book->add(knownStack);
    EXPECT_FALSE(book->is_new(*known));
    expectSave({legacyJson, knownJson}, {legacyJson, orphanJson});

    book->add(*legacy);
    EXPECT_TRUE(book->is_known(*legacy));
    EXPECT_TRUE(book->is_new(*legacy));
    EXPECT_FALSE(book->is_known(*orphan));
    EXPECT_TRUE(book->is_new(*orphan));
    auto const learnedJson = legacy->singular().to_json();
    expectSave({legacyJson, knownJson, learnedJson}, {legacyJson, orphanJson, learnedJson});
}

TEST(PlayerBlueprintsTest, BorrowedLoadPreservesRequiredArrayAndDescriptorErrors) {
    for (auto const& [key, state] : std::initializer_list<
             std::pair<std::string_view, Json>>{{"knownBlueprints", Json()},
                                                {"knownBlueprints", JsonObject{}},
                                                {"knownBlueprints",
                                                 JsonObject{{"knownBlueprints", Json()}}},
                                                {"newBlueprints",
                                                 JsonObject{{"knownBlueprints", JsonArray{}}}},
                                                {"newBlueprints",
                                                 JsonObject{{"knownBlueprints", JsonArray{}},
                                                            {"newBlueprints", "wrong"}}}}) {
        auto expectedError = state.get<JsonArray>(key);
        auto book = PlayerBlueprints::create(state);
        ASSERT_FALSE(expectedError);
        ASSERT_FALSE(book);
        EXPECT_EQ(book.error().what(), expectedError.error().what());
    }

    auto const malformed = Json(42);
    auto badDescriptor = ItemDescriptor::create(malformed);
    auto book = PlayerBlueprints::create(JsonObject{{"knownBlueprints", JsonArray{"valid"}},
                                                    {"newBlueprints", JsonArray{malformed}}});
    ASSERT_FALSE(badDescriptor);
    ASSERT_FALSE(book);
    EXPECT_EQ(book.error().what(), badDescriptor.error().what());
}

}  // namespace
