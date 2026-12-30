import std;
import star.format;
import star.string;
import star.string_view;
import star.unicode;

#include "gtest/gtest.h"

using namespace Star;

namespace {
struct StringRange {
    std::array<std::string, 3> values{"alpha", "水", "omega"};
    friend auto begin(StringRange const& range) {
        return range.values.begin();
    }
    friend auto end(StringRange const& range) {
        return range.values.end();
    }
};

struct CheckedTagLookup {
    std::unique_ptr<int> calls = std::make_unique<int>(0);
    std::expected<String, StarException> operator()(String const& key) & {
        ++*calls;
        if (key == "bad")
            return std::unexpected(OutOfRangeException("tag lookup rejected key", false));
        return key + std::to_string(*calls);
    }
    std::expected<String, StarException> operator()(String const&) && = delete;
};

struct CountedStringConversion {
    int* calls;
    operator String() const {
        ++*calls;
        return "next";
    }
};

struct ContextualTagMap {
    std::map<String, String> entries;
    struct Comparison {
        bool equal;
        explicit operator bool() const {
            return equal;
        }
    };
    struct Iterator {
        std::map<String, String>::const_iterator position;
        auto operator->() const {
            return std::addressof(*position);
        }
        friend Comparison operator==(Iterator left, Iterator right) {
            return {left.position == right.position};
        }
    };
    Iterator find(String const& key) const {
        return {entries.find(key)};
    }
    Iterator end() const {
        return {entries.end()};
    }
};

static_assert(string_tag_lookup<CheckedTagLookup>);
static_assert(!string_tag_lookup<decltype([](String const&) { return 42; })>);
static_assert(string_view_tag_lookup<decltype([](std::string_view key) { return String(key); })>);
}  // namespace

TEST(StringContractTest, RepetitionChecksEncodedByteCapacityAfterValidatingThePoint) {
    auto invalidPoint = static_cast<String::Char>(0x110000);
    auto empty = String::create(invalidPoint, 0);
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->empty());
    auto invalid = String::create(invalidPoint, std::numeric_limits<std::size_t>::max());
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<UnicodeException>());
    auto overflow = String::create(U'水', std::numeric_limits<std::size_t>::max() / 3 + 1);
    ASSERT_FALSE(overflow);
    EXPECT_TRUE(overflow.error().is<StringException>());
    auto zeros = String::create(U'\0', 257);
    ASSERT_TRUE(zeros);
    EXPECT_EQ(zeros->utf8(), std::string(257, '\0'));
    auto repeated = String::create(U'水', 5);
    ASSERT_TRUE(repeated);
    EXPECT_EQ(repeated->utf8(), "水水水水水");
}

TEST(StringContractTest, MultiplicationRepeatsRawBytesIncludingPartialFinalDoubling) {
    String unit(std::string_view("水\0", 4));
    EXPECT_EQ((unit * 7u).utf8(), std::string_view("水\0水\0水\0水\0水\0水\0水\0", 28));
    EXPECT_EQ((41u * String("x")).utf8(), std::string(41, 'x'));
    EXPECT_EQ(unit * 0u, String());
    EXPECT_EQ(String() * 3u, String());
}

TEST(StringContractTest, PaddingRepeatsWholeFillerAndPreservesValidationOrder) {
    String base("é");
    String filler(std::string_view("\0水", 4));
    auto left = base.pad_left(4, filler);
    auto right = base.pad_right(4, filler);
    ASSERT_TRUE(left);
    ASSERT_TRUE(right);
    EXPECT_EQ(left->utf8(), std::string_view("\0水\0水é", 10));
    EXPECT_EQ(right->utf8(), std::string_view("é\0水\0水", 10));
    String invalid(std::string_view("\xff", 1));
    for (auto pad : {&String::pad_left, &String::pad_right}) {
        auto unchanged = (invalid.*pad)(9, "");
        ASSERT_TRUE(unchanged);
        EXPECT_EQ(*unchanged, invalid);
        auto badFiller = (base.*pad)(0, invalid);
        ASSERT_FALSE(badFiller);
        EXPECT_TRUE(badFiller.error().is<UnicodeException>());
        auto badBase = (invalid.*pad)(0, filler);
        ASSERT_FALSE(badBase);
        EXPECT_TRUE(badBase.error().is<UnicodeException>());
        auto overflow = (base.*pad)(std::numeric_limits<std::size_t>::max(), filler);
        ASSERT_FALSE(overflow);
        EXPECT_TRUE(overflow.error().is<StringException>());
    }
}

TEST(StringContractTest, JoiningDoesNotConvertLaterArgumentsAfterFirstError) {
    int conversions = 0;
    String invalid(std::string("a\xff", 2));
    auto failed = String::join_with("/", invalid, "b", "c", CountedStringConversion{&conversions},
                                    CountedStringConversion{&conversions});
    ASSERT_FALSE(failed);
    EXPECT_EQ(conversions, 0);

    auto joined = String::join_with("/", "a", "b", "c", CountedStringConversion{&conversions},
                                    CountedStringConversion{&conversions});
    ASSERT_TRUE(joined);
    EXPECT_EQ(*joined, "a/b/c/next/next");
    EXPECT_EQ(conversions, 2);
}

TEST(StringContractTest, TagMapAcceptsContextualEqualityAndPreservesMissingTags) {
    ContextualTagMap tags{{{"known", "value"}}};
    String source("<known>/<missing>");
    EXPECT_EQ(source.replace_tags(tags), "value/<missing>");
    EXPECT_EQ(source.replace_tags(tags, true, "_"), "value/_");
}

TEST(StringContractTest, RangeConstructionSupportsAdlAndDistinctSentinels) {
    StringRange range;
    EXPECT_EQ(StringList::from(range), (StringList{"alpha", "水", "omega"}));
    auto first = std::counted_iterator(range.values.begin(), 2);
    StringList prefix(first, std::default_sentinel);
    EXPECT_EQ(prefix, (StringList{"alpha", "水"}));
    EXPECT_EQ(range.values[0], "alpha");
}

TEST(StringContractTest, InputRangeIsConsumedOnceWithoutPrecounting) {
    std::istringstream input("alpha 水 omega");
    auto words = std::ranges::istream_view<std::string>(input);
    StringList result(std::from_range, words);
    EXPECT_EQ(result, (StringList{"alpha", "水", "omega"}));
}

TEST(StringContractTest, DefaultIteratorEndpointRetainsSinglePassConstruction) {
    std::istringstream input("alpha 水 omega");
    StringList result(std::istream_iterator<std::string>(input), {});
    EXPECT_EQ(result, (StringList{"alpha", "水", "omega"}));
}

TEST(StringContractTest, ExplicitMoveRangeTransfersLongStringStorage) {
    std::vector<String> source;
    source.emplace_back(std::string(4096, 'a'));
    source.emplace_back(std::string(4096, 'b'));
    auto firstStorage = source[0].utf8().data();
    auto secondStorage = source[1].utf8().data();
    auto moving = std::ranges::subrange(std::make_move_iterator(source.begin()),
                                        std::make_move_iterator(source.end()));
    StringList result(std::from_range, moving);
    ASSERT_EQ(result.size(), 2u);
    EXPECT_EQ(result[0], String(std::string(4096, 'a')));
    EXPECT_EQ(result[1], String(std::string(4096, 'b')));
    EXPECT_EQ(result[0].utf8().data(), firstStorage);
    EXPECT_EQ(result[1].utf8().data(), secondStorage);
}

TEST(StringContractTest, MoveOnlyTagCallbackUsesStoredLvalueAndStopsAtFirstError) {
    CheckedTagLookup lookup;
    auto result = String("<a><b>").lookup_tags(lookup);
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, "a1b2");
    EXPECT_EQ(*lookup.calls, 2);

    CheckedTagLookup failing;
    auto failed = String("<a><bad><later>").lookup_tags(failing);
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<OutOfRangeException>());
    EXPECT_EQ(*failing.calls, 2);

    auto temporary = String("<a><b>").lookup_tags(CheckedTagLookup{});
    ASSERT_TRUE(temporary);
    EXPECT_EQ(*temporary, "a1b2");
}

TEST(StringContractTest, ViewTagCallbackRetainsOwningResultsUntilBytesAreCopied) {
    auto replacement = std::make_unique<String>(std::string(4096, 'x') + std::string("\0水", 4));
    String expected = String("before") + *replacement + "after";
    auto result = String("before<key>after")
                      .maybe_lookup_tags_view([value = std::move(replacement)](
                                                  std::string_view) mutable { return *value; });
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, expected);
}

TEST(StringContractTest, ViewTagLookupAcceptsExistingUtf8BearingBorrowedKeys) {
    String owner("MiXeD 水");
    auto key = CaseInsensitiveStringView::create(owner);
    ASSERT_TRUE(key);
    auto result =
        String("before<x>after").maybe_lookup_tags_view([&key](std::string_view) { return *key; });
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, "beforeMiXeD 水after");
}
