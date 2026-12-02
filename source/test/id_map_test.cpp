import std;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.format;
import star.id_map;
import star.map;

#include "gtest/gtest.h"

using namespace Star;

namespace {

template <template <typename, typename> typename Store, typename Key>
concept accepts_id_key = requires { typename Store<Key, int>; };

enum class ScopedId : int {};

template <template <typename, typename> typename Store>
concept has_integral_id_keys =
    accepts_id_key<Store, std::int64_t> && accepts_id_key<Store, std::uint64_t> &&
    !accepts_id_key<Store, bool> && !accepts_id_key<Store, double> &&
    !accepts_id_key<Store, ScopedId>;

static_assert(has_integral_id_keys<IdMap>);
static_assert(has_integral_id_keys<IdHashMap>);

}  // namespace

TEST(IdMapTest, InclusiveNarrowRangesExhaustAndRecycleWithoutNarrowing) {
    auto check = []<std::integral Id, template <typename, typename> typename Container>()
    requires(has_integral_id_keys<Container> && sizeof(Id) == 1)
    {
        Container<Id, int> map;
        for (int value = std::numeric_limits<Id>::lowest(); value <= std::numeric_limits<Id>::max();
             ++value) {
            auto added = map.emplace(value);
            ASSERT_TRUE(added);
            EXPECT_EQ(*added, static_cast<Id>(value));
        }
        auto full = map.next_id();
        ASSERT_FALSE(full);
        EXPECT_TRUE(full.error().template is<IdMapException>());
        EXPECT_TRUE(map.remove(static_cast<Id>(0)));
        auto recycled = map.emplace(999);
        ASSERT_TRUE(recycled);
        EXPECT_EQ(*recycled, static_cast<Id>(0));
        EXPECT_FALSE(map.emplace(1000));
        map.clear();
        EXPECT_TRUE(map.empty());
        auto reset = map.next_id();
        ASSERT_TRUE(reset);
        EXPECT_EQ(*reset, std::numeric_limits<Id>::lowest());
    };
    check.template operator()<std::uint8_t, IdMap>();
    check.template operator()<std::int8_t, IdMap>();
    check.template operator()<std::uint8_t, IdHashMap>();
    check.template operator()<std::int8_t, IdHashMap>();
}

TEST(IdMapTest, ExplicitIdsOutsideRangeRemainValidAndDoNotConsumeCursor) {
    auto created = IdMap<int, int>::create(1, 2);
    ASSERT_TRUE(created);
    auto& map = *created;
    ASSERT_TRUE(map.try_emplace(-1, 10));
    ASSERT_TRUE(map.try_emplace(8, 20));
    ASSERT_TRUE(map.try_emplace(9, 30));
    auto duplicate = map.try_emplace(8, 99);
    ASSERT_FALSE(duplicate);
    EXPECT_TRUE(duplicate.error().is<IdMapException>());
    EXPECT_EQ(map.value(8), 20);
    auto first = map.emplace(40);
    auto second = map.emplace(50);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    EXPECT_EQ(*first, 1);
    EXPECT_EQ(*second, 2);
    EXPECT_FALSE(map.next_id());
    EXPECT_EQ(map.size(), 5u);
    map.clear();
    auto cursor = map.next_id();
    auto advanced = map.next_id();
    ASSERT_TRUE(cursor);
    ASSERT_TRUE(advanced);
    EXPECT_EQ(*cursor, 1);
    EXPECT_EQ(*advanced, 2);
    EXPECT_FALSE((IdMap<int, int>::create(2, 2)));
    EXPECT_FALSE((IdMap<int, int>::create(3, 2)));
}

TEST(IdMapTest, FullWidthSignedAndUnsignedEndpointsWrapSafely) {
    auto check = []<std::integral Id>() {
        constexpr auto min_id = std::numeric_limits<Id>::lowest();
        constexpr auto max_id = std::numeric_limits<Id>::max();
        IdMap<Id, std::uint8_t> map;
        auto first = map.next_id();
        ASSERT_TRUE(first);
        EXPECT_EQ(*first, min_id);
        auto advanced = map.next_id();
        ASSERT_TRUE(advanced);
        EXPECT_EQ(*advanced, min_id + 1);

        DataStreamBuffer stream;
        Map<Id, std::uint8_t> entries{{min_id, 7}};
        ASSERT_TRUE(stream.write_map_container(entries));
        ASSERT_TRUE(stream.write(min_id));
        ASSERT_TRUE(stream.write(max_id));
        ASSERT_TRUE(stream.write(max_id));
        ASSERT_TRUE(stream.write<std::uint8_t>(0xa5));
        ASSERT_TRUE(stream.seek(0));
        ASSERT_TRUE(stream >> map);
        auto sentinel = stream.read<std::uint8_t>();
        ASSERT_TRUE(sentinel);
        EXPECT_EQ(*sentinel, 0xa5);
        auto last = map.emplace(8);
        ASSERT_TRUE(last);
        EXPECT_EQ(*last, max_id);
        auto wrapped = map.emplace(9);
        ASSERT_TRUE(wrapped);
        EXPECT_EQ(*wrapped, min_id + 1);
    };
    check.template operator()<std::int64_t>();
    check.template operator()<std::uint64_t>();
}

TEST(IdMapTest, DenseOccupiedEndpointsWrapToFirstGapInNumericOrder) {
    auto check = []<typename Store>() {
        using Id = typename Store::key_type;
        constexpr auto low = std::numeric_limits<Id>::lowest();
        constexpr auto high = std::numeric_limits<Id>::max();
        Map<Id, int> entries;
        for (int offset = 0; offset < 32; ++offset) {
            entries.try_emplace(high - offset, offset);
            entries.try_emplace(low + offset, offset);
        }
        entries.try_emplace(low + 33, 0);
        DataStreamBuffer stream;
        ASSERT_TRUE(stream.write_map_container(entries));
        ASSERT_TRUE(stream.write(low));
        ASSERT_TRUE(stream.write(high));
        ASSERT_TRUE(stream.write<Id>(high - 31));
        Store map;
        ASSERT_TRUE(stream.seek(0));
        ASSERT_TRUE(stream >> map);
        auto first_gap = map.next_id();
        ASSERT_TRUE(first_gap);
        EXPECT_EQ(*first_gap, low + 32);
        EXPECT_FALSE(map.contains(*first_gap));
        ASSERT_TRUE(stream.seek(0));
        ASSERT_TRUE(stream >> map);
        auto inserted = map.emplace(41);
        ASSERT_TRUE(inserted);
        EXPECT_EQ(*inserted, low + 32);
        EXPECT_EQ(map.value(*inserted), 41);
        auto following = map.next_id();
        ASSERT_TRUE(following);
        EXPECT_EQ(*following, low + 34);
    };
    check.template operator()<IdMap<std::int64_t, int>>();
    check.template operator()<IdMap<std::uint64_t, int>>();
    check.template operator()<IdMapWrapper<Map<std::int64_t, int, std::greater<>>>>();
}

TEST(IdMapTest, MoveOnlyPayloadIsConsumedOnlyForInsertedId) {
    auto check = []<template <typename, typename> typename Store>() {
        auto map = Store<int, std::unique_ptr<int>>::template with_range<1, 4>();
        for (int id = 1; id < 4; ++id)
            ASSERT_TRUE(map.try_emplace(id, std::make_unique<int>(id)));
        auto payload = std::make_unique<int>(42);
        auto duplicate = map.try_emplace(1, std::move(payload));
        ASSERT_FALSE(duplicate);
        ASSERT_TRUE(duplicate.error().template is<IdMapException>());
        ASSERT_TRUE(payload);
        EXPECT_EQ(*payload, 42);
        auto inserted = map.emplace(std::move(payload));
        ASSERT_TRUE(inserted);
        EXPECT_EQ(*inserted, 4);
        EXPECT_FALSE(payload);
        for (int id = 1; id <= 4; ++id) {
            auto stored = map.find_ref(id);
            ASSERT_TRUE(stored);
            ASSERT_TRUE(stored->get());
            EXPECT_EQ(*stored->get(), id == 4 ? 42 : id);
        }
        auto unplaced = std::make_unique<int>(91);
        auto full = map.emplace(std::move(unplaced));
        ASSERT_FALSE(full);
        EXPECT_TRUE(full.error().template is<IdMapException>());
        ASSERT_TRUE(unplaced);
        EXPECT_EQ(*unplaced, 91);
        EXPECT_EQ(map.size(), 4u);
    };
    check.template operator()<IdMap>();
    check.template operator()<IdHashMap>();
}

TEST(IdMapTest, EqualityComparesEntriesAndRangeButNotCursor) {
    auto check = []<typename Store>() {
        auto left = Store::template with_range<1, 3>();
        auto right = Store::template with_range<1, 3>();
        ASSERT_TRUE(left.try_emplace(9, 17));
        ASSERT_TRUE(right.try_emplace(9, 17));
        ASSERT_TRUE(left.next_id());
        EXPECT_EQ(left, right);
        auto different_min = Store::template with_range<0, 3>();
        auto different_max = Store::template with_range<1, 4>();
        ASSERT_TRUE(different_min.try_emplace(9, 17));
        ASSERT_TRUE(different_max.try_emplace(9, 17));
        EXPECT_NE(left, different_min);
        EXPECT_NE(left, different_max);
        ASSERT_TRUE(right.try_emplace(1, 17));
        EXPECT_NE(left, right);
    };
    check.template operator()<IdMap<int, int>>();
    check.template operator()<IdHashMap<int, int>>();
}

TEST(IdMapTest, WireOrderAndLegacyEntriesPreserveFollowingSentinel) {
    auto created = IdMap<std::uint8_t, std::uint8_t>::create(1, 3);
    ASSERT_TRUE(created);
    ASSERT_TRUE(created->try_emplace(9, 0x99));
    ASSERT_TRUE(created->emplace(0x11));
    DataStreamBuffer stream;
    ASSERT_TRUE(stream << *created);
    ASSERT_TRUE(stream.write<std::uint8_t>(0xa5));
    EXPECT_EQ(stream.data(), ByteArray({"\x02\x01\x11\x09\x99\x01\x03\x02\xa5", 9}));
    ASSERT_TRUE(stream.seek(0));
    IdMap<std::uint8_t, std::uint8_t> decoded;
    ASSERT_TRUE(stream >> decoded);
    EXPECT_EQ(decoded, *created);
    auto next = decoded.emplace(0x22);
    ASSERT_TRUE(next);
    EXPECT_EQ(*next, 2);
    auto sentinel = stream.read<std::uint8_t>();
    ASSERT_TRUE(sentinel);
    EXPECT_EQ(*sentinel, 0xa5);

    DataStreamBuffer duplicates(ByteArray({"\x02\x09\x11\x09\x22\x01\x03\x03\xa5", 9}));
    ASSERT_TRUE(duplicates >> decoded);
    EXPECT_EQ(decoded.size(), 1u);
    EXPECT_EQ(decoded.value(9), 0x11);
    auto legacy_cursor = decoded.next_id();
    ASSERT_TRUE(legacy_cursor);
    EXPECT_EQ(*legacy_cursor, 3);
    auto duplicate_sentinel = duplicates.read<std::uint8_t>();
    ASSERT_TRUE(duplicate_sentinel);
    EXPECT_EQ(*duplicate_sentinel, 0xa5);
}

TEST(IdMapTest, MalformedDecodeRetainsExistingEntriesRangeAndCursor) {
    auto created = IdMap<std::uint8_t, std::uint8_t>::create(4, 6);
    ASSERT_TRUE(created);
    ASSERT_TRUE(created->emplace(0x44));
    auto original = DataStreamBuffer::serialize(*created);
    ASSERT_TRUE(original);
    for (auto const& bytes :
         {ByteArray({"\x01\x01", 2}), ByteArray({"\x01\x01\x11", 3}),
          ByteArray({"\x01\x01\x11\x01", 4}), ByteArray({"\x01\x01\x11\x01\x03", 5}),
          ByteArray({"\x01\x01\x11\x03\x03\x03", 6}), ByteArray({"\x01\x01\x11\x03\x01\x03", 6}),
          ByteArray({"\x01\x01\x11\x01\x03\x00", 6}), ByteArray({"\x01\x01\x11\x01\x03\x04", 6})}) {
        auto read = DataStreamBuffer::deserialize(*created, bytes.span());
        EXPECT_FALSE(read);
        auto retained = DataStreamBuffer::serialize(*created);
        ASSERT_TRUE(retained);
        EXPECT_EQ(*retained, *original);
    }
    auto next = created->next_id();
    ASSERT_TRUE(next);
    EXPECT_EQ(*next, 5);
}

TEST(IdMapTest, HashDecodeAcceptsAnOccupiedCursorAndKeepsFraming) {
    DataStreamBuffer stream(ByteArray({"\x01\x01\x11\x01\x03\x01\xa5", 7}));
    IdHashMap<std::uint8_t, std::uint8_t> decoded;
    ASSERT_TRUE(decoded.try_emplace(9, 0x99));
    ASSERT_TRUE(stream >> decoded);
    EXPECT_FALSE(decoded.contains(9));
    EXPECT_EQ(decoded.value(1), 0x11);
    auto next = decoded.emplace(0x22);
    ASSERT_TRUE(next);
    EXPECT_EQ(*next, 2);
    auto sentinel = stream.read<std::uint8_t>();
    ASSERT_TRUE(sentinel);
    EXPECT_EQ(*sentinel, 0xa5);
}
