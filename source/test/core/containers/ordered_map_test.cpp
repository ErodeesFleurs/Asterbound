import std;
import star.format;
import star.ordered_map;
import star.map;
import star.list;
import star.lru_cache;
import star.ttl_cache;
import star.random;
import star.json;
import star.unicode;

#include "gtest/gtest.h"

using namespace Star;

namespace {
template <typename Owner>
consteval bool checked_borrows_match_lifetime() {
    constexpr bool LVALUE = std::is_lvalue_reference_v<Owner>;
    return (requires(Owner&& map) { std::forward<Owner>(map).get(1); } == LVALUE) &&
           (requires(Owner&& map) { std::forward<Owner>(map).find_ref(1); } == LVALUE) &&
           (requires(Owner&& map) { std::forward<Owner>(map).key_at(0); } == LVALUE) &&
           (requires(Owner&& map) { std::forward<Owner>(map).value_at(0); } == LVALUE) &&
           (requires(Owner&& map) { std::forward<Owner>(map).first(); } == LVALUE) &&
           (requires(Owner&& map) { std::forward<Owner>(map).first_key(); } == LVALUE) &&
           (requires(Owner&& map) { std::forward<Owner>(map).first_value(); } == LVALUE);
}

using BorrowMap = OrderedMap<int, int>;
static_assert(checked_borrows_match_lifetime<BorrowMap&>());
static_assert(checked_borrows_match_lifetime<BorrowMap const&>());
static_assert(checked_borrows_match_lifetime<BorrowMap>());
static_assert(checked_borrows_match_lifetime<BorrowMap const>());

template <typename T>
struct PropagatingAllocator : std::allocator<T> {
    using is_always_equal = std::false_type;
    using propagate_on_container_move_assignment = std::true_type;
    template <typename U>
    struct rebind {
        using other = PropagatingAllocator<U>;
    };

    int owner = 0;
    PropagatingAllocator() = default;
    explicit PropagatingAllocator(int owner) : owner(owner) {}
    template <typename U>
    PropagatingAllocator(PropagatingAllocator<U> const& other) : owner(other.owner) {}

    template <typename U>
    bool operator==(PropagatingAllocator<U> const& other) const {
        return owner == other.owner;
    }
};
}  // namespace

TEST(OrderedMap, Insert) {
    OrderedMap<int, int> map;
    map.insert({3, 3});
    map.insert({2, 2});
    map.insert({1, 1});

    {
        List<int> comp = {3, 2, 1};
        EXPECT_EQ(comp, map.keys());
    }

    {
        List<int> comp = {3, 2, 1};
        List<int> keys;
        for (auto i = map.begin(); i != map.end(); ++i)
            keys.push_back(i->first);
        EXPECT_EQ(comp, keys);
    }

    {
        List<int> comp = {1, 2, 3};
        List<int> keys;
        for (auto i = map.rbegin(); i != map.rend(); ++i)
            keys.push_back(i->first);
        EXPECT_EQ(comp, keys);
    }
}

TEST(OrderedMap, PairSnapshotsPreserveKeysValuesAndOwnership) {
    auto check = []<typename Map>() {
        Map map{{3, 7}, {1, 7}, {2, 9}};
        auto pairs = map.pairs();
        auto keys = map.keys();
        auto values = map.values();
        map.clear();
        EXPECT_EQ(pairs, (List<std::pair<int, int>>{{3, 7}, {1, 7}, {2, 9}}));
        EXPECT_EQ(keys, (List<int>{3, 1, 2}));
        EXPECT_EQ(values, (List<int>{7, 7, 9}));
    };
    check.template operator()<OrderedMap<int, int>>();
    check.template operator()<OrderedHashMap<int, int>>();
}

TEST(OrderedMap, KeyOfUsesCurrentOrderAndPreservesMissingErrors) {
    auto check = []<typename Map>() {
        Map map{{3, 7}, {1, 7}, {2, 9}};
        auto first = map.key_of(7);
        ASSERT_TRUE(first);
        EXPECT_EQ(*first, 3);
        map.sort_by_key();
        auto sorted = map.key_of(7);
        ASSERT_TRUE(sorted);
        EXPECT_EQ(*sorted, 1);
        auto missing = map.key_of(8);
        ASSERT_FALSE(missing);
        EXPECT_TRUE(missing.error().template is<MapException>());
        map.clear();
        auto empty = map.key_of(7);
        ASSERT_FALSE(empty);
        EXPECT_TRUE(empty.error().template is<MapException>());
    };
    check.template operator()<OrderedMap<int, int>>();
    check.template operator()<OrderedHashMap<int, int>>();
}

TEST(OrderedMap, KeyOfOnlyRendersDiagnosticsAfterMissing) {
    Json malformed(std::string("\xff", 1));
    OrderedHashMap<int, Json> map{{4, malformed}};
    auto found = map.key_of(malformed);
    ASSERT_TRUE(found);
    EXPECT_EQ(*found, 4);
    map.clear();
    auto missing = map.key_of(malformed);
    ASSERT_FALSE(missing);
    EXPECT_TRUE(missing.error().is<UnicodeException>());
}

TEST(OrderedMap, Getters) {
    OrderedMap<int, int> map;
    map[1] = 1;
    map[2] = 2;
    map[3] = 3;

    auto first = map.get(1);
    auto second = map.get(2);
    auto third = map.get(3);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    ASSERT_TRUE(third);
    EXPECT_EQ(first->get(), 1);
    EXPECT_EQ(second->get(), 2);
    EXPECT_EQ(third->get(), 3);

    EXPECT_EQ(std::addressof(map.find_ref(3)->get()), std::addressof(third->get()));
}

TEST(OrderedMap, ConstGetters) {
    OrderedHashMap<int, int> const map{{1, 1}, {2, 2}, {3, 3}};

    auto first = map.get(1);
    auto second = map.get(2);
    auto third = map.get(3);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    ASSERT_TRUE(third);
    EXPECT_EQ(first->get(), 1);
    EXPECT_EQ(second->get(), 2);
    EXPECT_EQ(third->get(), 3);

    EXPECT_EQ(std::addressof(map.find_ref(3)->get()), std::addressof(third->get()));

    EXPECT_EQ(map.value(4, 4), 4);
    EXPECT_EQ(map.maybe(5), std::optional<int>());
}

TEST(OrderedMap, MalformedDiagnosticPreservesFailureAndLookupState) {
    OrderedHashMap<Json, int> map;
    map.insert({Json(7), 42});
    Json malformed(std::string("\xff", 1));

    auto rejected = map.get(malformed);
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<UnicodeException>());
    EXPECT_FALSE(map.find_ref(malformed));

    auto recovered = map.get(Json(7));
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered->get(), 42);
}

TEST(OrderedMap, Sorting) {
    OrderedMap<int, int> map{{1, 5}, {3, 3}, {2, 4}, {5, 1}, {4, 2}};

    EXPECT_EQ(map.keys(), List<int>({1, 3, 2, 5, 4}));
    map.sort_by_key();
    EXPECT_EQ(map.keys(), List<int>({1, 2, 3, 4, 5}));
    map.sort_by_value();
    EXPECT_EQ(map.keys(), List<int>({5, 4, 3, 2, 1}));
}

TEST(OrderedMap, Removing) {
    OrderedHashMap<int, int> map{{5, 5}, {4, 4}, {3, 3}, {2, 2}, {1, 1}};

    map.remove(3);
    map.remove(1);
    EXPECT_EQ(map.keys(), List<int>({5, 4, 2}));
}

TEST(OrderedMap, TakeKeepsRemainingLookupsOrderAndIndicesValid) {
    auto check = []<typename Map>() {
        Map map{{5, 50}, {4, 40}, {3, 30}, {2, 20}, {1, 10}};
        auto taken = map.extract_value(3);
        ASSERT_TRUE(taken);
        EXPECT_EQ(*taken, 30);
        EXPECT_FALSE(map.contains(3));
        EXPECT_EQ(map.keys(), (List<int>{5, 4, 2, 1}));
        EXPECT_EQ(map.size(), 4u);
        auto missing = map.extract_value(3);
        ASSERT_FALSE(missing);
        EXPECT_TRUE(missing.error().template is<MapException>());

        ASSERT_TRUE(map.move_to_front(2));
        ASSERT_TRUE(map.move_to_back(5));
        map.erase(map.find(4));
        EXPECT_EQ(map.keys(), (List<int>{2, 1, 5}));
        for (std::size_t index = 0; auto key : {2, 1, 5}) {
            auto value = map.get(key);
            ASSERT_TRUE(value);
            EXPECT_EQ(value->get(), key * 10);
            EXPECT_EQ(map.index_of(key), std::optional<std::size_t>(index));
            auto indexedKey = map.key_at(index);
            auto indexedValue = map.value_at(index);
            ASSERT_TRUE(indexedKey);
            ASSERT_TRUE(indexedValue);
            EXPECT_EQ(indexedKey->get(), key);
            EXPECT_EQ(indexedValue->get(), key * 10);
            ++index;
        }
        EXPECT_FALSE(map.index_of(3));
        EXPECT_FALSE(map.index_of(4));
        EXPECT_FALSE(map.key_at(map.size()));
        EXPECT_FALSE(map.value_at(map.size()));
        map.insert(3, 300);
        EXPECT_EQ(map.keys(), (List<int>{2, 1, 5, 3}));
        auto replacement = map.get(3);
        ASSERT_TRUE(replacement);
        EXPECT_EQ(replacement->get(), 300);
    };
    check.template operator()<OrderedMap<int, int>>();
    check.template operator()<OrderedHashMap<int, int>>();
}

TEST(OrderedMap, ExtractPreservesCollidingSuccessor) {
    struct ConstantHash {
        std::size_t operator()(int) const {
            return 0;
        }
    };
    OrderedHashMap<int, int, ConstantHash> map{{1, 10}, {2, 20}};
    auto extracted = map.extract_value(1);
    ASSERT_TRUE(extracted);
    EXPECT_EQ(*extracted, 10);
    ASSERT_EQ(map.keys(), (List<int>{2}));
    EXPECT_FALSE(map.contains(1));
    auto successor = map.get(2);
    ASSERT_TRUE(successor);
    EXPECT_EQ(successor->get(), 20);
}

TEST(OrderedMap, TryEmplaceDoesNotConsumeDuplicateArguments) {
    auto check = []<typename Map>() {
        Map map;
        int const key = 7;
        auto original = std::make_unique<int>(70);
        auto inserted = map.try_emplace(key, std::move(original));
        ASSERT_TRUE(inserted.second);
        EXPECT_FALSE(original);
        EXPECT_EQ(*inserted.first->second, 70);

        auto duplicate = std::make_unique<int>(700);
        auto rejected = map.try_emplace(7, std::move(duplicate));
        EXPECT_FALSE(rejected.second);
        EXPECT_EQ(rejected.first, inserted.first);
        ASSERT_TRUE(duplicate);
        EXPECT_EQ(*duplicate, 700);
        EXPECT_EQ(*rejected.first->second, 70);
        EXPECT_EQ(map.keys(), (List<int>{7}));
    };
    check.template operator()<OrderedMap<int, std::unique_ptr<int>>>();
    check.template operator()<OrderedHashMap<int, std::unique_ptr<int>>>();
}

TEST(OrderedMap, MovesTransferNodesAndLeaveReusableSources) {
    auto check = []<typename Map>() {
        static_assert(!std::is_copy_constructible_v<Map>);
        static_assert(std::is_nothrow_move_constructible_v<Map> ==
                      (std::is_nothrow_move_constructible_v<typename Map::OrderType> &&
                       std::is_nothrow_move_constructible_v<typename Map::MapType>));
        Map source;
        auto node = source.try_emplace(8, std::make_unique<int>(80)).first;
        source.try_emplace(2, std::make_unique<int>(20));
        Map moved(std::move(source));
        EXPECT_TRUE(source.empty());
        EXPECT_EQ(source.begin(), source.end());
        ASSERT_TRUE(source.try_emplace(8, std::make_unique<int>(81)).second);
        EXPECT_EQ(moved.find(8), node);
        Map assigned;
        assigned.try_emplace(7, std::make_unique<int>(70));
        assigned = std::move(moved);
        EXPECT_TRUE(moved.empty());
        ASSERT_TRUE(moved.try_emplace(2, std::make_unique<int>(21)).second);
        EXPECT_FALSE(assigned.contains(7));
        ASSERT_EQ(assigned.find(8), node);
        EXPECT_EQ(*node->second, 80);
        EXPECT_EQ(assigned.keys(), (List<int>{8, 2}));
        ASSERT_TRUE(assigned.move_to_front(2));
        EXPECT_EQ(assigned.index_of(8), 1u);
    };
    check.template operator()<OrderedMap<int, std::unique_ptr<int>>>();
    check.template operator()<OrderedHashMap<int, std::unique_ptr<int>>>();
}

TEST(OrderedMap, NonpropagatingMovesSpliceOrRebuildWithDestinationAllocator) {
    using Value = std::unique_ptr<int>;
    using Alloc = std::pmr::polymorphic_allocator<std::pair<int const, Value>>;
    auto check = []<typename Map>() {
        std::pmr::monotonic_buffer_resource left, right;
        Map source{Alloc(&left)};
        auto node = source.try_emplace(4, std::make_unique<int>(40)).first;
        source.try_emplace(2, std::make_unique<int>(20));
        Map compatible(std::move(source), Alloc(&left));
        EXPECT_TRUE(source.empty());
        EXPECT_EQ(source.begin(), source.end());
        ASSERT_TRUE(source.try_emplace(4, std::make_unique<int>(41)).second);
        EXPECT_EQ(compatible.find(4), node);
        Map same{Alloc(&left)};
        same = std::move(compatible);
        EXPECT_EQ(same.find(4), node);
        EXPECT_TRUE(compatible.empty());
        ASSERT_TRUE(compatible.try_emplace(2, std::make_unique<int>(21)).second);

        Map rebuilt(std::move(same), Alloc(&right));
        EXPECT_TRUE(same.empty());
        EXPECT_EQ(rebuilt.get_allocator(), Alloc(&right));
        ASSERT_TRUE(same.try_emplace(4, std::make_unique<int>(41)).second);
        ASSERT_TRUE(rebuilt.move_to_back(4));
        ASSERT_EQ(rebuilt.keys(), (List<int>{2, 4}));
        Map assigned{Alloc(&left)};
        assigned.try_emplace(9, std::make_unique<int>(90));
        assigned = std::move(rebuilt);
        EXPECT_EQ(assigned.get_allocator(), Alloc(&left));
        EXPECT_TRUE(rebuilt.empty());
        ASSERT_TRUE(rebuilt.try_emplace(2, std::make_unique<int>(22)).second);
        EXPECT_FALSE(assigned.contains(9));
        EXPECT_EQ(assigned.keys(), (List<int>{2, 4}));
        EXPECT_EQ(assigned.index_of(4), 1u);
        auto value = assigned.try_extract_value(2);
        ASSERT_TRUE(value && *value);
        EXPECT_EQ(**value, 20);
        auto last = assigned.find_ref(4);
        ASSERT_TRUE(last && last->get());
        EXPECT_EQ(*last->get(), 40);
    };
    check.template operator()<OrderedMap<int, Value, std::less<int>, Alloc>>();
    check.template
    operator()<OrderedHashMap<int, Value, std::hash<int>, std::equal_to<int>, Alloc>>();
}

TEST(OrderedMap, PropagatingMoveReplacesAllocatorAndRetainsNodes) {
    using Value = std::unique_ptr<int>;
    using Alloc = PropagatingAllocator<std::pair<int const, Value>>;
    auto check = []<typename Map>() {
        Map source{Alloc(1)};
        auto node = source.try_emplace(4, std::make_unique<int>(40)).first;
        Map destination{Alloc(2)};
        destination.try_emplace(7, std::make_unique<int>(70));
        destination = std::move(source);
        EXPECT_EQ(destination.get_allocator().owner, 1);
        EXPECT_FALSE(destination.contains(7));
        EXPECT_TRUE(source.empty());
        ASSERT_TRUE(source.try_emplace(4, std::make_unique<int>(41)).second);
        ASSERT_EQ(destination.find(4), node);
        EXPECT_EQ(*node->second, 40);
    };
    check.template operator()<OrderedMap<int, Value, std::less<int>, Alloc>>();
    check.template
    operator()<OrderedHashMap<int, Value, std::hash<int>, std::equal_to<int>, Alloc>>();
}

TEST(OrderedMap, MovedSourceCanLookUpReinsertedKeysWithOwningEquality) {
    struct Equal {
        std::shared_ptr<std::equal_to<int>> compare = std::make_shared<std::equal_to<int>>();
        bool operator()(int left, int right) const {
            return compare && (*compare)(left, right);
        }
    };
    using Map = OrderedHashMap<int, int, std::hash<int>, Equal>;
    Map source{{1, 10}};
    Map moved(std::move(source));
    ASSERT_TRUE(source.try_emplace(1, 11).second);
    EXPECT_EQ(source.maybe(1), 11);
    Map destination(std::move(moved), Map::allocator_type{});
    ASSERT_TRUE(moved.try_emplace(1, 12).second);
    EXPECT_EQ(moved.maybe(1), 12);
    EXPECT_EQ(destination.maybe(1), 10);
}

TEST(OrderedMap, OptionalValueExtractionDoesNotCopyKey) {
    OrderedMap<std::unique_ptr<int>, int> map;
    auto node = map.try_emplace(std::make_unique<int>(7), 70).first;
    EXPECT_EQ(map.try_extract_value(node->first), 70);
    EXPECT_TRUE(map.empty());
    EXPECT_FALSE(map.try_extract_value(std::make_unique<int>(7)));
}

TEST(OrderedMap, TryEmplaceConstructsImmovableMappedValuesInPlace) {
    struct Immovable {
        explicit Immovable(int initial) : value(initial) {}
        Immovable(Immovable const&) = delete;
        Immovable(Immovable&&) = delete;
        int value;
    };
    auto check = []<typename Map>() {
        Map map;
        auto inserted = map.try_emplace(3, 30);
        ASSERT_TRUE(inserted.second);
        EXPECT_EQ(inserted.first->second.value, 30);
        auto duplicate = map.try_emplace(3, 300);
        EXPECT_FALSE(duplicate.second);
        EXPECT_EQ(duplicate.first->second.value, 30);
        Map moved(std::move(map));
        EXPECT_EQ(moved.find(3), inserted.first);
        EXPECT_TRUE(map.try_emplace(3, 31).second);
    };
    check.template operator()<OrderedMap<int, Immovable>>();
    check.template operator()<OrderedHashMap<int, Immovable>>();
}

TEST(OrderedMap, MoveOnlyInsertionSetAndExtractionPreserveOrder) {
    auto check = []<typename Map>() {
        Map map;
        map.insert(2, std::make_unique<int>(20));
        map.insert(typename Map::value_type(3, std::make_unique<int>(30)));
        map.insert_front(1, std::make_unique<int>(10));
        map.insert_front(typename Map::value_type(0, std::make_unique<int>(0)));
        auto added = map.add(4, std::make_unique<int>(40));
        ASSERT_TRUE(added);
        auto stableNode = map.find(2);
        auto& updated = map.set(2, std::make_unique<int>(200));
        EXPECT_EQ(*updated, 200);
        EXPECT_EQ(map.find(2), stableNode);
        map.set(5, std::make_unique<int>(50));
        EXPECT_EQ(map.keys(), (List<int>{0, 1, 2, 3, 4, 5}));

        auto taken = map.extract_value(2);
        ASSERT_TRUE(taken);
        ASSERT_TRUE(*taken);
        EXPECT_EQ(**taken, 200);
        auto pair = map.try_extract_entry(3);
        ASSERT_TRUE(pair);
        EXPECT_EQ(pair->first, 3);
        ASSERT_TRUE(pair->second);
        EXPECT_EQ(*pair->second, 30);
        EXPECT_FALSE(map.try_extract_entry(3));
        auto first = map.extract_front();
        ASSERT_TRUE(first);
        EXPECT_EQ(first->first, 0);
        ASSERT_TRUE(first->second);
        EXPECT_EQ(*first->second, 0);
        EXPECT_EQ(map.keys(), (List<int>{1, 4, 5}));

        auto moved =
            map.insert(map.begin(), typename Map::value_type(5, std::make_unique<int>(500)));
        EXPECT_EQ(moved, map.begin());
        EXPECT_EQ(*moved->second, 500);
        EXPECT_EQ(map.keys(), (List<int>{5, 1, 4}));
        EXPECT_EQ(map.index_of(5), std::optional<std::size_t>(0));
        auto retained = map.get(4);
        ASSERT_TRUE(retained);
        EXPECT_EQ(*retained->get(), 40);
        EXPECT_EQ(map.index_of(4), std::optional<std::size_t>(2));
    };
    check.template operator()<OrderedMap<int, std::unique_ptr<int>>>();
    check.template operator()<OrderedHashMap<int, std::unique_ptr<int>>>();
}

TEST(OrderedMap, FirstExtractionHandlesEmptyAndSingleEntry) {
    auto check = []<typename Map>() {
        Map map;
        auto empty = map.extract_front();
        ASSERT_FALSE(empty);
        EXPECT_TRUE(empty.error().template is<MapException>());
        map.try_emplace(8, std::make_unique<int>(80));
        auto value = map.try_extract_value(8);
        ASSERT_TRUE(value && *value);
        EXPECT_EQ(**value, 80);
        EXPECT_FALSE(map.try_extract_value(8));
        EXPECT_TRUE(map.empty());
        EXPECT_EQ(map.find(8), map.end());
        map.try_emplace(9, std::make_unique<int>(90));
        auto first = map.extract_front();
        ASSERT_TRUE(first);
        EXPECT_EQ(first->first, 9);
        EXPECT_EQ(*first->second, 90);
        EXPECT_TRUE(map.empty());
        EXPECT_EQ(map.find(9), map.end());
    };
    check.template operator()<OrderedMap<int, std::unique_ptr<int>>>();
    check.template operator()<OrderedHashMap<int, std::unique_ptr<int>>>();
}

namespace {
struct StatefulCacheProducer {
    std::unique_ptr<int> calls = std::make_unique<int>(0);
    explicit operator bool() const {
        return false;
    }
    int operator()(int const& key) & {
        ++*calls;
        return key * 10;
    }
};

struct WrongCacheProducer {
    std::expected<long, StarException> operator()(int const&) const;
};

struct WrongCacheError {
    std::expected<int, int> operator()(int const&) const;
};

struct VoidCacheProducer {
    void operator()(int const&) const;
};

// Valid LRU storage can expose ordered snapshots without offering const iteration.
template <typename Map>
struct MutableIterationOnlyMap : Map {
    auto begin() {
        return Map::begin();
    }
    auto end() {
        return Map::end();
    }
};

static_assert(cache_producer<StatefulCacheProducer, int, int>);
static_assert(cache_producer<StatefulCacheProducer&, int, int>);
static_assert(!cache_producer<WrongCacheProducer, int, int>);
static_assert(!cache_producer<WrongCacheError, int, int>);
static_assert(!cache_producer<VoidCacheProducer, int, int>);
}  // namespace

TEST(LruCache, HitsAndMutableLookupsTouchButConstObservationDoesNot) {
    auto check = []<typename Cache>() {
        Cache cache(3);
        unsigned calls = 0;
        auto produce = [&](int const& key) {
            ++calls;
            return key * 10;
        };
        for (int key : {1, 2, 3})
            ASSERT_TRUE(cache.get(key, produce));
        auto hit = cache.get(1, produce);
        ASSERT_TRUE(hit);
        EXPECT_EQ(hit->get(), 10);
        EXPECT_EQ(calls, 3u);
        EXPECT_EQ(cache.keys(), (List<int>{2, 3, 1}));
        auto observed = std::as_const(cache).find_ref(2);
        ASSERT_TRUE(observed);
        EXPECT_EQ(observed->get(), 20);
        EXPECT_EQ(cache.keys(), (List<int>{2, 3, 1}));
        ASSERT_TRUE(cache.find_ref(3));
        EXPECT_EQ(cache.keys(), (List<int>{2, 1, 3}));
        ASSERT_TRUE(cache.get(4, produce));
        EXPECT_EQ(cache.keys(), (List<int>{1, 3, 4}));
        EXPECT_FALSE(std::as_const(cache).find_ref(2));
    };
    check.template operator()<LruCache<int, int>>();
    check.template operator()<HashLruCache<int, int>>();
}

TEST(LruCache, ProducerFailureAndEmptyProducerEvictBeforeReturningFailure) {
    auto check = []<typename Cache>() {
        Cache cache(2);
        cache.insert_or_assign(1, 10);
        cache.insert_or_assign(2, 20);
        bool called = false;
        auto failure = cache.get(3, [&](int const&) -> std::expected<int, StarException> {
            called = true;
            EXPECT_EQ(cache.keys(), (List<int>{2}));
            return std::unexpected(StarException("producer"));
        });
        ASSERT_FALSE(failure);
        EXPECT_TRUE(failure.error().template is<StarException>());
        EXPECT_TRUE(called);
        EXPECT_EQ(cache.keys(), (List<int>{2}));
        cache.insert_or_assign(4, 40);
        std::function<int(int const&)> empty;
        EXPECT_FALSE(cache.get(5, empty));
        EXPECT_EQ(cache.keys(), (List<int>{4}));
        cache.set_capacity(0);
        EXPECT_EQ(cache.capacity(), 1u);
        EXPECT_EQ(cache.size(), 1u);
    };
    check.template operator()<LruCache<int, int>>();
    check.template operator()<HashLruCache<int, int>>();
}

TEST(LruCache, ReentrantProducerKeepsExistingSameKeyAndDoesNotRetrimOtherKeys) {
    auto check = []<typename Cache>() {
        Cache cache(1);
        cache.insert_or_assign(1, 10);
        auto same = cache.get(2, [&](int const& key) {
            EXPECT_EQ(cache.size(), 0u);
            cache.insert_or_assign(key, 200);
            return 20;
        });
        ASSERT_TRUE(same);
        EXPECT_EQ(same->get(), 200);
        EXPECT_EQ(cache.keys(), (List<int>{2}));
        auto different = cache.get(3, [&](int const&) {
            EXPECT_EQ(cache.size(), 0u);
            cache.insert_or_assign(4, 40);
            return 30;
        });
        ASSERT_TRUE(different);
        EXPECT_EQ(different->get(), 30);
        EXPECT_EQ(cache.size(), 2u);
        EXPECT_EQ(cache.keys(), (List<int>{4, 3}));
        ASSERT_TRUE(cache.get(4, [](int const&) { return -1; }));
        EXPECT_EQ(cache.size(), 2u);
        EXPECT_EQ(cache.keys(), (List<int>{3, 4}));
    };
    check.template operator()<LruCache<int, int>>();
    check.template operator()<HashLruCache<int, int>>();
}

TEST(LruCache, InsertOrAssignPreservesBorrowsAndIsNotAHardCapacityLimit) {
    auto check = []<typename Cache>() {
        Cache cache(2);
        cache.insert_or_assign(1, 10);
        auto borrowed = cache.find_ref(1);
        ASSERT_TRUE(borrowed);
        auto& value = borrowed->get();
        for (int key = 2; key <= 1100; ++key)
            cache.insert_or_assign(key, key * 10);
        EXPECT_EQ(value, 10);
        EXPECT_EQ(cache.size(), 1100u);
        cache.insert_or_assign(1, 100);
        EXPECT_EQ(value, 100);
        EXPECT_EQ(std::addressof(value), std::addressof(cache.find_ref(1)->get()));
        cache.set_capacity(2);
        EXPECT_EQ(cache.keys(), (List<int>{1100, 1}));
        EXPECT_EQ(value, 100);
        EXPECT_TRUE(cache.erase(1100));
        EXPECT_FALSE(cache.erase(1100));
        EXPECT_EQ(cache.values(), (List<int>{100}));
    };
    check.template operator()<LruCache<int, int>>();
    check.template operator()<HashLruCache<int, int>>();
}

TEST(LruCache, BorrowsStatefulFalseLikeNoncopyableCallbacks) {
    auto check = []<typename Cache>() {
        StatefulCacheProducer producer;
        Cache cache(2);
        auto first = cache.get(1, producer);
        ASSERT_TRUE(first);
        EXPECT_EQ(first->get(), 10);
        ASSERT_TRUE(cache.get(1, producer));
        EXPECT_EQ(*producer.calls, 1);
        cache.insert_or_assign(2, 20);
        auto filter = [state = std::make_unique<int>(0)](int const& key, int& value) mutable {
            ++*state;
            value += 1;
            return key == 1;
        };
        static_assert(cache_filter<decltype(filter), int, int>);
        cache.erase_if(filter);
        ASSERT_TRUE(cache.find_ref(2));
        EXPECT_EQ(cache.find_ref(2)->get(), 21);
        EXPECT_EQ(cache.keys(), (List<int>{2}));
    };
    check.template operator()<LruCache<int, int>>();
    check.template operator()<HashLruCache<int, int>>();
}

TEST(LruCache, MoveOnlyValuesAndProducersRetainOwnershipOnHits) {
    auto check = []<typename Cache>() {
        Cache cache(2);
        auto producer = [value = std::make_unique<int>(42)](int const&) mutable {
            return std::move(value);
        };
        auto first = cache.get(1, producer);
        ASSERT_TRUE(first);
        ASSERT_TRUE(first->get());
        EXPECT_EQ(*first->get(), 42);
        auto hit = cache.get(1, producer);
        ASSERT_TRUE(hit);
        ASSERT_TRUE(hit->get());
        EXPECT_EQ(*hit->get(), 42);
        cache.insert_or_assign(2, std::make_unique<int>(20));
        cache.insert_or_assign(1, std::make_unique<int>(100));
        EXPECT_EQ(*first->get(), 100);
        auto expectedProducer = [value = std::make_unique<int>(30)](int const&) mutable
            -> std::expected<std::unique_ptr<int>, StarException> { return std::move(value); };
        auto third = cache.get(3, expectedProducer);
        ASSERT_TRUE(third);
        ASSERT_TRUE(third->get());
        EXPECT_EQ(*third->get(), 30);
        EXPECT_EQ(cache.keys(), (List<int>{1, 3}));
        auto snapshot = std::as_const(cache).project_values(
            [](std::unique_ptr<int> const& owner) -> int const& { return *owner; });
        cache.clear();
        EXPECT_EQ(snapshot, (List<int>{100, 30}));
    };
    check.template operator()<LruCache<int, std::unique_ptr<int>>>();
    check.template operator()<HashLruCache<int, std::unique_ptr<int>>>();
}

TEST(TtlCache, ValuesSnapshotOwnsPayloadsInCurrentRecencyOrder) {
    auto check = []<typename Cache>() {
        RandomService random(123);
        Cache cache(random, std::chrono::hours(1), std::chrono::milliseconds(0), 3, false);
        ASSERT_TRUE(cache.insert_or_assign(5, "five"));
        ASSERT_TRUE(cache.insert_or_assign(2, "two"));
        ASSERT_TRUE(cache.insert_or_assign(7, "two"));
        ASSERT_TRUE(cache.get(5, [](int const&) { return std::string{"miss"}; }));
        auto snapshot = std::as_const(cache).values();
        ASSERT_TRUE(cache.get(8, [](int const&) { return std::string{"eight"}; }));
        EXPECT_FALSE(std::as_const(cache).find_ref(2));
        EXPECT_EQ(cache.keys(), (List<int>{7, 5, 8}));
        cache.clear();
        EXPECT_EQ(snapshot, (List<std::string>{"two", "two", "five"}));
    };
    check.template operator()<TtlCache<int, std::string>>();
    check.template operator()<HashTtlCache<int, std::string>>();
    using Stamp = std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>;
    using Map = MutableIterationOnlyMap<OrderedMap<int, std::pair<Stamp, std::string>>>;
    check.template operator()<TtlCacheBase<LruCacheBase<Map>>>();
}

TEST(TtlCache, MoveOnlyProducerAndOptionalRefreshFilters) {
    RandomService random(123);
    HashTtlCache<int, int> cache(random, std::chrono::milliseconds(-1),
                                 std::chrono::milliseconds(0), 4, false);
    auto produced =
        cache.get(1, [value = std::make_unique<int>(42)](int const&) mutable { return *value; });
    ASSERT_TRUE(produced);
    EXPECT_EQ(produced->get(), 42);
    struct Refresh {
        explicit operator bool() const {
            return false;
        }
        bool operator()(int const&, int const&) {
            return true;
        }
    } refresh;
    static_assert(cache_filter<Refresh, int, int const>);
    cache.cleanup(refresh);
    auto retained = cache.find_ref(1);
    ASSERT_TRUE(retained);
    ASSERT_TRUE(*retained);
    EXPECT_EQ((*retained)->get(), 42);
    std::function<bool(int const&, int const&)> empty;
    cache.cleanup(empty);
    EXPECT_TRUE(cache.keys().empty());
    ASSERT_TRUE(cache.insert_or_assign(2, 20));
    bool (*nullFilter)(int const&, int const&) = nullptr;
    cache.cleanup(nullFilter);
    EXPECT_TRUE(cache.keys().empty());
    ASSERT_TRUE(cache.insert_or_assign(3, 30));
    cache.cleanup();
    EXPECT_TRUE(cache.keys().empty());
}

TEST(TtlCache, FailedSmearRetainsProducedEntryAndRetriesZeroTimestamp) {
    RandomService random(123);
    HashTtlCache<int, int> cache(random, std::chrono::milliseconds(10000),
                                 std::chrono::milliseconds(-1), 4, false);
    unsigned calls = 0;
    auto produce = [&](int const&) {
        ++calls;
        return 42;
    };

    EXPECT_FALSE(cache.get(1, produce));
    EXPECT_EQ(cache.size(), 1u);
    auto retained = std::as_const(cache).find_ref(1);
    ASSERT_TRUE(retained);
    EXPECT_EQ(retained->get(), 42);
    EXPECT_FALSE(cache.get(1, produce));
    EXPECT_EQ(calls, 1u);

    cache.set_time_smear(std::chrono::milliseconds(0));
    auto initialized = cache.get(1, produce);
    ASSERT_TRUE(initialized);
    EXPECT_EQ(initialized->get(), 42);
    cache.set_time_smear(std::chrono::milliseconds(-1));
    auto hit = cache.get(1, produce);
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->get(), 42);
    EXPECT_EQ(calls, 1u);

    cache.set_ttl_update_enabled(true);
    EXPECT_FALSE(cache.find_ref(1));
    EXPECT_FALSE(cache.insert_or_assign(1, 99));
    EXPECT_FALSE(cache.insert_or_assign(2, 20));
    retained = std::as_const(cache).find_ref(1);
    ASSERT_TRUE(retained);
    EXPECT_EQ(retained->get(), 42);
    EXPECT_FALSE(std::as_const(cache).find_ref(2));
}

TEST(TtlCache, CleanupRefreshInitializesTimestampWithoutSamplingSmear) {
    RandomService random(123);
    HashTtlCache<int, int> cache(random, std::chrono::milliseconds(-1),
                                 std::chrono::milliseconds(-1), 4, false);
    unsigned calls = 0;
    auto produce = [&](int const&) {
        ++calls;
        return 42;
    };
    EXPECT_FALSE(cache.get(1, produce));

    cache.cleanup([](int const&, int const&) { return true; });
    auto hit = cache.get(1, produce);
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->get(), 42);
    EXPECT_EQ(calls, 1u);
    cache.cleanup();
    EXPECT_EQ(cache.size(), 0u);
}

TEST(TtlCache, ConstObservationAndDisabledRefreshDoNotConsumeSmearRandomness) {
    RandomService random(123), expected(123);
    HashTtlCache<int, int> cache(random, std::chrono::hours(1), std::chrono::milliseconds(17), 2,
                                 false);
    ASSERT_TRUE(cache.insert_or_assign(1, 10));
    ASSERT_TRUE(expected.uniform_int(-17, 17));
    ASSERT_TRUE(std::as_const(cache).find_ref(1));
    ASSERT_TRUE(cache.find_ref(1));
    ASSERT_TRUE(cache.get(1, [](int const&) { return -1; }));
    cache.cleanup([](int const&, int const&) { return true; });
    EXPECT_EQ(random.next_u64(), expected.next_u64());
    cache.set_ttl_update_enabled(true);
    ASSERT_TRUE(cache.find_ref(1));
    ASSERT_TRUE(expected.uniform_int(-17, 17));
    ASSERT_TRUE(cache.get(1, [](int const&) { return -1; }));
    ASSERT_TRUE(expected.uniform_int(-17, 17));
    EXPECT_EQ(random.next_u64(), expected.next_u64());
}

TEST(TtlCache, CleanupTracksTtlChangesAndClearReinsert) {
    RandomService random(123);
    HashTtlCache<int, int> cache(random, std::chrono::hours(1), std::chrono::milliseconds(0), 4,
                                 false);
    ASSERT_TRUE(cache.insert_or_assign(1, 10));
    cache.cleanup();
    EXPECT_EQ(cache.values(), (List<int>{10}));

    cache.set_time_to_live(std::chrono::milliseconds(-1));
    cache.cleanup();
    EXPECT_EQ(cache.size(), 0u);

    cache.set_time_to_live(std::chrono::hours(1));
    ASSERT_TRUE(cache.insert_or_assign(1, 10));
    cache.cleanup();
    cache.clear();
    EXPECT_EQ(cache.size(), 0u);
    ASSERT_TRUE(cache.insert_or_assign(2, 20));
    cache.cleanup();
    EXPECT_EQ(cache.values(), (List<int>{20}));
    cache.set_time_to_live(std::chrono::milliseconds(-1));
    cache.cleanup();
    EXPECT_EQ(cache.size(), 0u);
}

TEST(TtlCache, NegativeSmearMovesEveryWritePathBeforeWarmCleanupBound) {
    enum class Update { Find, Get, Assign, Insert };
    for (auto update : {Update::Find, Update::Get, Update::Assign, Update::Insert}) {
        SCOPED_TRACE(static_cast<int>(update));
        RandomService random(123);
        HashTtlCache<int, int> cache(random, std::chrono::hours(1), std::chrono::milliseconds(0), 4,
                                     true);
        ASSERT_TRUE(cache.insert_or_assign(1, 10));
        ASSERT_TRUE(cache.insert_or_assign(2, 20));
        cache.cleanup();
        ASSERT_EQ(cache.size(), 2u);

        // This genuine MWC seed starts below the midpoint, giving a timestamp
        // several days earlier without a sleep or a test clock.
        constexpr std::uint64_t SEED = 52339836760827ull;
        constexpr int SMEAR_WIDTH = 1000000000;
        RandomService expected(SEED);
        auto smear = expected.uniform_int(-SMEAR_WIDTH, SMEAR_WIDTH);
        ASSERT_TRUE(smear);
        ASSERT_LT(*smear,
                  -std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::hours(1))
                       .count());
        random.seed(SEED);
        cache.set_time_smear(std::chrono::milliseconds(SMEAR_WIDTH));

        switch (update) {
            case Update::Find:
                {
                    auto found = cache.find_ref(1);
                    ASSERT_TRUE(found);
                    ASSERT_TRUE(*found);
                    EXPECT_EQ((*found)->get(), 10);
                    break;
                }
            case Update::Get:
                {
                    auto found = cache.get(1, [](int const&) { return -1; });
                    ASSERT_TRUE(found);
                    EXPECT_EQ(found->get(), 10);
                    break;
                }
            case Update::Assign:
                ASSERT_TRUE(cache.insert_or_assign(1, 99));
                break;
            case Update::Insert:
                ASSERT_TRUE(cache.insert_or_assign(3, 30));
                break;
        }

        cache.cleanup();
        EXPECT_FALSE(std::as_const(cache).find_ref(update == Update::Insert ? 3 : 1));
        auto retained = std::as_const(cache).find_ref(2);
        ASSERT_TRUE(retained);
        EXPECT_EQ(retained->get(), 20);
        EXPECT_EQ(cache.size(), update == Update::Insert ? 2u : 1u);
        EXPECT_EQ(random.next_u64(), expected.next_u64());
    }
}

TEST(TtlCache, FailedSmearMissExpiresBesideWarmFutureEntry) {
    constexpr std::uint64_t SEED = 31415926;
    constexpr int SMEAR_WIDTH = 1000000000;
    RandomService random(SEED), expected(SEED);
    auto smear = expected.uniform_int(-SMEAR_WIDTH, SMEAR_WIDTH);
    ASSERT_TRUE(smear);
    ASSERT_GT(*smear,
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::hours(1)).count());
    HashTtlCache<int, int> cache(random, std::chrono::milliseconds(0),
                                 std::chrono::milliseconds(SMEAR_WIDTH), 4, false);
    ASSERT_TRUE(cache.insert_or_assign(1, 10));
    cache.cleanup();
    ASSERT_EQ(cache.size(), 1u);

    cache.set_time_smear(std::chrono::milliseconds(-1));
    EXPECT_FALSE(cache.get(2, [](int const&) { return 20; }));
    ASSERT_EQ(cache.size(), 2u);
    auto failedEntry = std::as_const(cache).find_ref(2);
    ASSERT_TRUE(failedEntry);
    EXPECT_EQ(failedEntry->get(), 20);
    cache.cleanup();
    EXPECT_FALSE(std::as_const(cache).find_ref(2));
    auto retained = std::as_const(cache).find_ref(1);
    ASSERT_TRUE(retained);
    EXPECT_EQ(retained->get(), 10);
    EXPECT_EQ(cache.size(), 1u);
    EXPECT_EQ(random.next_u64(), expected.next_u64());
}

TEST(TtlCache, FilteredCleanupVisitsWarmEntriesAndTracksEarlierRefresh) {
    constexpr std::uint64_t SEED = 31415926;
    constexpr int SMEAR_WIDTH = 1000000000;
    RandomService random(SEED), expected(SEED);
    auto smear = expected.uniform_int(-SMEAR_WIDTH, SMEAR_WIDTH);
    ASSERT_TRUE(smear);
    ASSERT_GT(*smear,
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::hours(1)).count());
    HashTtlCache<int, int> cache(random, std::chrono::milliseconds(-1),
                                 std::chrono::milliseconds(SMEAR_WIDTH), 4, false);
    ASSERT_TRUE(cache.insert_or_assign(1, 10));
    random.seed(SEED);
    ASSERT_TRUE(cache.insert_or_assign(2, 20));
    cache.cleanup();
    ASSERT_EQ(cache.size(), 2u);

    unsigned calls = 0;
    int valueSum = 0;
    cache.cleanup([&](int const& key, int const& value) {
        ++calls;
        valueSum += value;
        return key == 1;
    });
    EXPECT_EQ(calls, 2u);
    EXPECT_EQ(valueSum, 30);
    EXPECT_EQ(cache.size(), 2u);
    cache.cleanup();
    EXPECT_FALSE(std::as_const(cache).find_ref(1));
    auto retained = std::as_const(cache).find_ref(2);
    ASSERT_TRUE(retained);
    EXPECT_EQ(retained->get(), 20);
    EXPECT_EQ(cache.size(), 1u);
    EXPECT_EQ(random.next_u64(), expected.next_u64());
}

TEST(LruCache, MutableHashAndContextualEqualityKeepLookupAndEvictionValid) {
    struct Hash {
        std::size_t operator()(int const& value) {
            return std::hash<int>{}(value);
        }
    };
    struct Decision {
        bool value;
        explicit operator bool() const {
            return value;
        }
    };
    struct Equal {
        Decision operator()(int const& left, int const& right) {
            return {left == right};
        }
    };
    HashLruCache<int, int, Hash, Equal> cache(2);
    cache.insert_or_assign(1, 10);
    cache.insert_or_assign(2, 20);
    ASSERT_TRUE(std::as_const(cache).find_ref(1));
    auto hit = cache.get(1, [](int const&) { return -1; });
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->get(), 10);
    ASSERT_TRUE(cache.get(3, [](int const&) { return 30; }));
    EXPECT_FALSE(cache.find_ref(2));
    ASSERT_TRUE(cache.find_ref(3));
    EXPECT_EQ(cache.find_ref(3)->get(), 30);
}

TEST(TtlCache, NullableProducerFailsWithoutCallingAndCanBeReusedAfterRebinding) {
    struct Producer {
        bool empty = true;
        unsigned calls = 0;
        bool operator==(std::nullptr_t) const {
            return empty;
        }
        int operator()(int const& key) {
            ++calls;
            return key * 10;
        }
    } producer;
    RandomService random(123);
    HashTtlCache<int, int> cache(random, std::chrono::hours(1), std::chrono::milliseconds(0), 1,
                                 false);
    ASSERT_TRUE(cache.insert_or_assign(1, 10));
    EXPECT_FALSE(cache.get(2, producer));
    EXPECT_EQ(producer.calls, 0u);
    EXPECT_FALSE(cache.find_ref(1).value());
    producer.empty = false;
    auto produced = cache.get(2, producer);
    ASSERT_TRUE(produced);
    EXPECT_EQ(produced->get(), 20);
    EXPECT_EQ(producer.calls, 1u);
}

TEST(LruCache, GetOnlyValuesDoNotRequireAssignment) {
    struct Value {
        explicit Value(int input) : number(input) {}
        Value(Value&&) = default;
        Value& operator=(Value&&) = delete;
        int number;
    };
    HashLruCache<int, Value> lru(1);
    auto first = lru.get(1, [](int const& key) { return Value(key * 10); });
    ASSERT_TRUE(first);
    EXPECT_EQ(first->get().number, 10);
    auto next = lru.get(2, [](int const& key) { return Value(key * 10); });
    ASSERT_TRUE(next);
    EXPECT_FALSE(lru.find_ref(1));
    EXPECT_EQ(next->get().number, 20);
    RandomService random(123);
    HashTtlCache<int, Value> ttl(random, std::chrono::hours(1), std::chrono::milliseconds(0), 1,
                                 false);
    auto produced = ttl.get(3, [](int const& key) { return Value(key * 10); });
    ASSERT_TRUE(produced);
    EXPECT_EQ(produced->get().number, 30);
}
