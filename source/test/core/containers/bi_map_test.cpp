import std;
import star.bi_map;
import star.format;
import star.list;
import star.map;

#include "gtest/gtest.h"

using namespace Star;

namespace {

// Check each borrow independently: blocking one overload must not mask an
// unqualified overload on another lookup, on the iterator pair, or on insert.
template <typename MapType>
concept safe_temporary_bimap =
    requires(MapType owner, typename MapType::Left left, typename MapType::Right right,
             typename MapType::value_type pair) {
        requires(!requires { std::move(owner).get_left(right); });
        requires(!requires { std::move(owner).get_right(left); });
        requires(!requires { std::move(owner).find_left_ref(right); });
        requires(!requires { std::move(owner).find_right_ref(left); });
        requires(!requires { std::move(owner).begin(); });
        requires(!requires { std::move(owner).end(); });
        requires(!requires { std::move(owner).insert(pair); });
        requires(!requires { std::move(owner).insert(std::move(pair)); });
        std::move(owner).maybe_left(right);
        std::move(owner).maybe_right(left);
        std::move(owner).value_left(right);
        std::move(owner).value_right(left);
    };

static_assert(safe_temporary_bimap<BiMap<int, int>> && safe_temporary_bimap<BiMap<int, int> const>);
static_assert(safe_temporary_bimap<EnumMap<int>> && safe_temporary_bimap<EnumMap<int> const>);

template <typename Object>
requires std::is_object_v<Object>
std::uintptr_t object_address(Object const& object) {
    return reinterpret_cast<std::uintptr_t>(std::addressof(object));
}

}  // namespace

TEST(BiMapTest, DuplicateEitherSideLeavesBothIndexesConsistent) {
    auto check = []<typename MapType>() {
        MapType map;
        ASSERT_TRUE(map.add(1, 11));
        ASSERT_TRUE(map.add(2, 22));
        auto duplicateRight = map.insert(typename MapType::value_type{3, 22});
        EXPECT_FALSE(duplicateRight.second);
        EXPECT_EQ((*duplicateRight.first).first, 2);
        EXPECT_EQ((*duplicateRight.first).second, 22);
        auto both = map.insert(typename MapType::value_type{1, 22});
        ASSERT_FALSE(both.second);
        EXPECT_EQ((*both.first).first, 1);
        EXPECT_EQ((*both.first).second, 11);
        auto rejected = map.add(1, 22);
        ASSERT_FALSE(rejected);
        EXPECT_NE(std::string_view(rejected.error().what()).find("left side value '1'"),
                  std::string_view::npos);
        EXPECT_FALSE(map.insert(1, 33));
        EXPECT_FALSE(map.add(4, 22));
        EXPECT_EQ(map.size(), 2u);
        EXPECT_FALSE(map.contains_left(3));
        EXPECT_FALSE(map.contains_left(4));
        EXPECT_FALSE(map.contains_right(33));
        EXPECT_EQ(map.maybe_right(1), 11);
        EXPECT_EQ(map.maybe_right(2), 22);
        EXPECT_EQ(map.maybe_left(11), 1);
        EXPECT_EQ(map.maybe_left(22), 2);
        std::array<typename MapType::value_type, 4> entries{{{1, 11}, {1, 33}, {3, 11}, {2, 22}}};
        EXPECT_EQ(MapType::from(entries), map);
        EXPECT_FALSE(MapType::create({{1, 11}, {1, 33}}));
        EXPECT_FALSE(MapType::create({{1, 11}, {3, 11}}));
    };
    check.template operator()<BiMap<int, int>>();
    check.template operator()<BiHashMap<int, int>>();
}

TEST(BiMapTest, CopiesOwnTheirCrossIndexesAndSelfAssignmentRetainsBorrows) {
    auto check = []<typename MapType>() {
        MapType assigned;
        std::optional<MapType> copied;
        {
            MapType original;
            ASSERT_TRUE(original.add(1, 11));
            ASSERT_TRUE(original.add(2, 22));
            copied.emplace(original);
            ASSERT_TRUE(assigned.add(9, 99));
            assigned = original;
            original.clear();
            ASSERT_TRUE(original.add(3, 33));
        }
        for (MapType& map : {std::ref(assigned), std::ref(*copied)}) {
            EXPECT_EQ(map.maybe_right(1), 11);
            EXPECT_EQ(map.maybe_left(22), 2);
            EXPECT_FALSE(map.contains_left(9));
            auto left = map.find_left_ref(11);
            auto right = map.find_right_ref(1);
            ASSERT_TRUE(left);
            ASSERT_TRUE(right);
            auto leftAddress = object_address(left->get());
            auto rightAddress = object_address(right->get());
            map = std::as_const(map);
            EXPECT_EQ(object_address(map.find_left_ref(11)->get()), leftAddress);
            EXPECT_EQ(object_address(map.find_right_ref(1)->get()), rightAddress);
            for (int value = 4; value != 256; ++value)
                ASSERT_TRUE(map.add(value, value + 1000));
            EXPECT_EQ(object_address(map.find_left_ref(11)->get()), leftAddress);
            EXPECT_EQ(object_address(map.find_right_ref(1)->get()), rightAddress);
            EXPECT_TRUE(map.erase_right(22));
            EXPECT_FALSE(map.contains_left(2));
            auto taken = map.extract_right(1);
            ASSERT_TRUE(taken);
            EXPECT_EQ(*taken, 11);
            EXPECT_FALSE(map.contains_right(11));
        }
    };
    check.template operator()<BiMap<int, int>>();
    check.template operator()<BiHashMap<int, int>>();
}

TEST(BiMapTest, AliasedOverwriteAndErasePreserveSurvivingNodeAddresses) {
    auto check = []<typename MapType>() {
        MapType map;
        ASSERT_TRUE(map.add(1, 11));
        ASSERT_TRUE(map.add(2, 22));
        ASSERT_TRUE(map.add(3, 33));
        auto left = map.find_left_ref(11);
        auto right = map.find_right_ref(2);
        ASSERT_TRUE(left);
        ASSERT_TRUE(right);
        auto leftAddress = object_address(left->get());
        auto rightAddress = object_address(right->get());
        map.overwrite(left->get(), right->get());
        EXPECT_EQ(map.size(), 2u);
        EXPECT_EQ(map.maybe_right(1), 22);
        EXPECT_EQ(map.maybe_left(22), 1);
        EXPECT_FALSE(map.contains_left(2));
        EXPECT_FALSE(map.contains_right(11));
        ASSERT_EQ(object_address(map.find_left_ref(22)->get()), leftAddress);
        ASSERT_EQ(object_address(map.find_right_ref(1)->get()), rightAddress);
        map.overwrite(left->get(), right->get());
        ASSERT_EQ(object_address(map.find_left_ref(22)->get()), leftAddress);
        ASSERT_EQ(object_address(map.find_right_ref(1)->get()), rightAddress);
        map.overwrite(left->get(), 44);
        EXPECT_EQ(object_address(map.find_left_ref(44)->get()), leftAddress);
        EXPECT_FALSE(map.contains_right(22));
        auto survivingRight = map.find_right_ref(1);
        ASSERT_TRUE(survivingRight);
        auto survivingAddress = object_address(survivingRight->get());
        map.overwrite(5, survivingRight->get());
        EXPECT_EQ(object_address(map.find_right_ref(5)->get()), survivingAddress);
        EXPECT_FALSE(map.contains_left(1));
        // Arguments may borrow the opposite index, which is erased first.
        ASSERT_TRUE(map.add(6, 6));
        auto aliasedLeft = map.find_right_ref(6);
        ASSERT_TRUE(aliasedLeft);
        EXPECT_TRUE(map.erase_left(aliasedLeft->get()));
        EXPECT_FALSE(map.contains_left(6));
        EXPECT_FALSE(map.contains_right(6));
        ASSERT_TRUE(map.add(7, 7));
        auto aliasedRight = map.find_left_ref(7);
        ASSERT_TRUE(aliasedRight);
        EXPECT_TRUE(map.erase_right(aliasedRight->get()));
        EXPECT_FALSE(map.contains_left(7));
        EXPECT_FALSE(map.contains_right(7));
        EXPECT_EQ(map.maybe_right(3), 33);
        EXPECT_EQ(map.maybe_left(33), 3);
    };
    check.template operator()<BiMap<int, int>>();
    check.template operator()<BiHashMap<int, int>>();
}

namespace {

bool gBimapReverseOrder = false;

struct BiMapStatefulOrder {
    bool reverse = gBimapReverseOrder;

    bool operator()(int left, int right) const {
        return reverse ? left > right : left < right;
    }
};

struct BiMapKey {
    int value;
    static inline int gCopies = 0;
    static inline int gMoves = 0;

    explicit BiMapKey(int value) : value(value) {}
    BiMapKey(BiMapKey const& other) : value(other.value) {
        ++gCopies;
    }
    BiMapKey(BiMapKey&& other) noexcept : value(std::exchange(other.value, -1)) {
        ++gMoves;
    }
    BiMapKey& operator=(BiMapKey const& other) {
        value = other.value;
        ++gCopies;
        return *this;
    }
    BiMapKey& operator=(BiMapKey&& other) noexcept {
        value = std::exchange(other.value, -1);
        ++gMoves;
        return *this;
    }
    auto operator<=>(BiMapKey const&) const = default;
};

struct BiMapKeyHash {
    std::size_t operator()(BiMapKey const& key) const noexcept {
        return std::hash<int>{}(key.value);
    }
};

// Independent indices get unequal, non-propagating allocators. A plain map
// move assignment cannot steal nodes here; move construction still can.
template <typename T>
struct BiMapAllocator : std::allocator<T> {
    using propagate_on_container_move_assignment = std::false_type;
    using is_always_equal = std::false_type;
    static inline std::size_t gNextIdentity = 0;
    std::size_t identity;

    BiMapAllocator() : identity(++gNextIdentity) {}
    template <typename U>
    BiMapAllocator(BiMapAllocator<U> const& other) noexcept : identity(other.identity) {}
    template <typename U>
    bool operator==(BiMapAllocator<U> const& other) const noexcept {
        return identity == other.identity;
    }
};

template <typename MapType>
concept counted_key_bimap =
    std::same_as<typename MapType::value_type, std::pair<BiMapKey, BiMapKey>>;

void check_bimap_move(counted_key_bimap auto& source) {
    using MapType = std::remove_reference_t<decltype(source)>;
    BiMapKey const left(1), right(11), otherLeft(2), otherRight(22);
    BiMapKey::gCopies = BiMapKey::gMoves = 0;
    ASSERT_TRUE(source.insert(left, right));
    EXPECT_EQ(BiMapKey::gCopies, 2);
    EXPECT_EQ(BiMapKey::gMoves, 0);
    auto leftNode = source.find_left_ref(right);
    auto rightNode = source.find_right_ref(left);
    ASSERT_TRUE(leftNode);
    ASSERT_TRUE(rightNode);
    auto leftAddress = object_address(leftNode->get());
    auto rightAddress = object_address(rightNode->get());
    auto checkTransfer = [&](MapType const& destination) {
        auto foundLeft = destination.find_left_ref(right);
        auto foundRight = destination.find_right_ref(left);
        ASSERT_TRUE(foundLeft);
        ASSERT_TRUE(foundRight);
        EXPECT_EQ(object_address(foundLeft->get()), leftAddress);
        EXPECT_EQ(object_address(foundRight->get()), rightAddress);
        EXPECT_EQ(BiMapKey::gCopies, 0);
        EXPECT_EQ(BiMapKey::gMoves, 0);
    };
    BiMapKey::gCopies = BiMapKey::gMoves = 0;
    MapType moved(std::move(source));
    ASSERT_NO_FATAL_FAILURE(checkTransfer(moved));
    ASSERT_TRUE(source.insert(otherLeft, otherRight));
    ASSERT_TRUE(source.find_right_ref(otherLeft));
    MapType assigned;
    ASSERT_TRUE(assigned.insert(otherLeft, otherRight));
    BiMapKey::gCopies = BiMapKey::gMoves = 0;
    assigned = std::move(moved);
    ASSERT_NO_FATAL_FAILURE(checkTransfer(assigned));
    EXPECT_FALSE(assigned.contains_left(otherLeft));
    ASSERT_TRUE(moved.insert(BiMapKey(3), BiMapKey(33)));
    EXPECT_TRUE(moved.contains_right(BiMapKey(33)));

    // The counterpart key may only be moved after its node leaves the index.
    BiMapKey::gCopies = 0;
    auto taken = assigned.try_extract_right(left);
    ASSERT_TRUE(taken);
    EXPECT_EQ(*taken, right);
    EXPECT_TRUE(assigned.empty());
    auto reverse = source.try_extract_left(otherRight);
    ASSERT_TRUE(reverse);
    EXPECT_EQ(*reverse, otherLeft);
    EXPECT_EQ(BiMapKey::gCopies, 0);
}

}  // namespace

TEST(BiMapTest, SharedInputIsCopiedBeforeItsOnlyMove) {
    auto check = []<typename MapType>() {
        MapType map;
        BiMapKey first(1), second(2), third(3);
        BiMapKey::gCopies = BiMapKey::gMoves = 0;
        ASSERT_TRUE(map.insert(first, std::move(first)));
        ASSERT_TRUE(map.add(std::move(second), std::move(second)));
        ASSERT_TRUE(map.insert(std::move(third), third));
        EXPECT_EQ(BiMapKey::gCopies, 3);
        EXPECT_EQ(BiMapKey::gMoves, 3);
        for (int i = 1; i <= 3; ++i) {
            EXPECT_EQ(map.maybe_left(BiMapKey(i)), BiMapKey(i));
            EXPECT_EQ(map.maybe_right(BiMapKey(i)), BiMapKey(i));
        }
        EXPECT_FALSE(map.contains_left(BiMapKey(-1)));
        EXPECT_FALSE(map.contains_right(BiMapKey(-1)));
    };
    check.template operator()<BiMap<BiMapKey, BiMapKey>>();
    check.template operator()<BiHashMap<BiMapKey, BiMapKey, BiMapKeyHash, BiMapKeyHash>>();
}

TEST(BiMapTest, SharedInputIsReadBeforeDestructiveKeyConversion) {
    struct Source {
        int value;
        auto operator<=>(Source const&) const = default;
        explicit operator int() const& {
            return value;
        }
        explicit operator int() && {
            return std::exchange(value, -1);
        }
    };
    BiMap<Source, int> map;
    Source key{42};
    ASSERT_TRUE(map.add(key, std::move(key)));
    EXPECT_EQ(map.maybe_left(42), Source{42});

    BiMap<int, int> numbers;
    Source source{9};
    ASSERT_TRUE(numbers.insert(std::move(source), std::move(source)));
    EXPECT_EQ(numbers.maybe_left(9), 9);
    EXPECT_EQ(numbers.maybe_right(9), 9);
}

TEST(BiMapTest, AliasedConflictsReportTheOriginalSideAndPreserveTheSource) {
    auto check = []<typename MapType>() {
        MapType map;
        ASSERT_TRUE(map.add("left", "right"));
        std::string left = "left", right = "right";
        auto duplicateLeft = map.add(left, std::move(left));
        ASSERT_FALSE(duplicateLeft);
        EXPECT_NE(std::string_view(duplicateLeft.error().what()).find("left side value 'left'"),
                  std::string_view::npos);
        EXPECT_EQ(left, "left");
        EXPECT_FALSE(map.insert(std::move(left), std::move(left)));
        auto duplicateRight = map.add(std::move(right), std::move(right));
        ASSERT_FALSE(duplicateRight);
        EXPECT_NE(std::string_view(duplicateRight.error().what()).find("right side value 'right'"),
                  std::string_view::npos);
        EXPECT_EQ(right, "right");
        EXPECT_EQ(map.size(), 1u);
        EXPECT_FALSE(map.contains_right("left"));
        EXPECT_FALSE(map.contains_left("right"));
        EXPECT_EQ(map.maybe_right("left"), "right");
        EXPECT_EQ(map.maybe_left("right"), "left");
    };
    check.template operator()<BiMap<std::string, std::string>>();
    using Hash = std::hash<std::string>;
    check.template operator()<BiHashMap<std::string, std::string, Hash, Hash>>();
}

TEST(BiMapTest, SharedMoveOnlyInputIsRejectedWithoutConsumption) {
    using Key = std::unique_ptr<int>;
    BiMap<Key, Key> map;
    auto key = std::make_unique<int>(7);
    EXPECT_FALSE(map.insert(std::move(key), std::move(key)));
    ASSERT_TRUE(key);
    auto rejected = map.add(std::move(key), std::move(key));
    ASSERT_FALSE(rejected);
    EXPECT_NE(std::string_view(rejected.error().what()).find("same input twice"),
              std::string_view::npos);
    ASSERT_TRUE(key);
    EXPECT_EQ(*key, 7);
    EXPECT_TRUE(map.empty());
    ASSERT_TRUE(map.add(std::move(key), std::make_unique<int>(8)));
    auto [left, right] = *map.begin();
    ASSERT_TRUE(left);
    ASSERT_TRUE(right);
    EXPECT_EQ(*left, 7);
    EXPECT_EQ(*right, 8);
}

TEST(BiMapTest, RollbackRemovesOnlyTheTentativeNodeNotTheMoveIntoIt) {
    auto check = []<typename MapType>() {
        MapType map;
        ASSERT_TRUE(map.add(BiMapKey(1), BiMapKey(11)));
        BiMapKey left(1), newRight(22);
        EXPECT_FALSE(map.add(std::move(left), std::move(newRight)));
        EXPECT_EQ(left.value, 1);
        EXPECT_EQ(newRight.value, -1);
        EXPECT_FALSE(map.contains_right(BiMapKey(22)));

        BiMapKey newLeft(2), right(11);
        EXPECT_FALSE(map.insert(std::move(newLeft), std::move(right)));
        EXPECT_EQ(newLeft.value, 2);
        EXPECT_EQ(right.value, 11);
        EXPECT_FALSE(map.contains_left(BiMapKey(2)));

        typename MapType::value_type pair{BiMapKey(1), BiMapKey(22)};
        auto [position, inserted] = map.insert(std::move(pair));
        EXPECT_FALSE(inserted);
        EXPECT_EQ(pair.first.value, 1);
        EXPECT_EQ(pair.second.value, 22);
        EXPECT_EQ((*position).second.value, 11);
        EXPECT_EQ(map.maybe_left(BiMapKey(11)), BiMapKey(1));
        EXPECT_EQ(map.maybe_right(BiMapKey(1)), BiMapKey(11));
        EXPECT_TRUE(map.insert(BiMapKey(2), BiMapKey(22)));
    };
    check.template operator()<BiMap<BiMapKey, BiMapKey>>();
    check.template operator()<BiHashMap<BiMapKey, BiMapKey, BiMapKeyHash, BiMapKeyHash>>();
}

TEST(BiMapTest, MovesTransferNodesEvenWithUnequalNonPropagatingAllocators) {
    using Link = BiMapLink<BiMapKey>;
    using Index = Map<BiMapKey, Link, std::less<>, BiMapAllocator<std::pair<BiMapKey const, Link>>>;
    BiMap<BiMapKey, BiMapKey> ordered;
    BiHashMap<BiMapKey, BiMapKey, BiMapKeyHash, BiMapKeyHash> hashed;
    BiMap<BiMapKey, BiMapKey, Index, Index> unequal;
    ASSERT_NO_FATAL_FAILURE(check_bimap_move(ordered));
    ASSERT_NO_FATAL_FAILURE(check_bimap_move(hashed));
    ASSERT_NO_FATAL_FAILURE(check_bimap_move(unequal));
}

TEST(BiMapTest, CopyPreservesSourceIndexComparisonPolicies) {
    using Index = Map<int, BiMapLink<int>, BiMapStatefulOrder>;
    using MapType = BiMap<int, int, Index, Index>;
    MapType original;
    ASSERT_TRUE(original.add(1, 11));
    ASSERT_TRUE(original.add(2, 22));
    gBimapReverseOrder = true;
    MapType copied(original);
    MapType assigned;
    assigned = original;
    gBimapReverseOrder = false;
    EXPECT_EQ(copied.left_values(), (List<int>{1, 2}));
    EXPECT_EQ(copied.right_values(), (List<int>{11, 22}));
    EXPECT_EQ(assigned.left_values(), (List<int>{1, 2}));
    EXPECT_EQ(assigned.right_values(), (List<int>{11, 22}));
    original.clear();
    EXPECT_EQ(copied.maybe_left(22), 2);
    EXPECT_EQ(assigned.maybe_right(1), 11);
}
