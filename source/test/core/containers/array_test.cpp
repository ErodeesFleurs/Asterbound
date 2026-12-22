import std;

#include "gtest/gtest.h"

import star.array;
import star.format;

using namespace Star;

namespace {

struct NonDefault {
    NonDefault() = delete;
    explicit NonDefault(int v) : value(v) {}
    int value;
};

struct Unassignable {
    Unassignable() = default;
    Unassignable(Unassignable const&) = default;
    Unassignable& operator=(Unassignable const&) = delete;
};

struct ExplicitInteger {
    ExplicitInteger() = default;
    ExplicitInteger& operator=(int) {
        return *this;
    }
    explicit ExplicitInteger(int) {}
};

struct Unrelated {};

struct NestedArrayOwner {
    struct Element {
        int value = 17;
    };
    Array<Element, 2> entries;
};
static_assert(NestedArrayOwner{}.entries[1].value == 17);

template <typename Destination, typename Source>
concept cross_assignable = requires(Destination& destination, Source const& source) {
    { destination = source } -> std::same_as<Destination&>;
};

template <typename Owner>
concept has_rvalue_span = requires(Owner&& owner) { std::move(owner).span(); };

static_assert(std::default_initializable<Array<int, 4>>);
static_assert(std::default_initializable<Array<NonDefault, 0>>);
static_assert(!std::default_initializable<Array<NonDefault, 1>>);
static_assert(std::constructible_from<Array<int, 2>, double, double>);
static_assert(!std::constructible_from<Array<int, 2>, int>);
static_assert(!std::constructible_from<Array<int, 2>, int, int, int>);
static_assert(!std::constructible_from<Array<int, 0>, int>);
static_assert(!std::constructible_from<Array<int, 2>, int, Unrelated>);
static_assert(!std::constructible_from<Array<Unassignable, 1>, Unassignable const&>);
static_assert(!std::constructible_from<Array<NonDefault, 1>, NonDefault const&>);
static_assert(!std::constructible_from<Array<ExplicitInteger, 1>, int>);
static_assert(std::constructible_from<Array<int, 2>, Array<short, 2> const&>);
static_assert(!std::constructible_from<Array<int, 2>, Array<Unrelated, 2> const&>);
static_assert(cross_assignable<Array<int, 2>, Array<short, 2>>);
static_assert(!cross_assignable<Array<int, 2>, Array<Unrelated, 2>>);
static_assert(!cross_assignable<Array<Unassignable, 2>, Array<Unassignable, 2>>);
static_assert(std::default_initializable<Array<std::unique_ptr<int>, 2>>);
static_assert(std::movable<Array<std::unique_ptr<int>, 2>>);
static_assert(!std::copy_constructible<Array<std::unique_ptr<int>, 2>>);
static_assert(!std::is_copy_assignable_v<Array<std::unique_ptr<int>, 2>>);
static_assert(std::copyable<Array<int, 2>>);
static_assert(std::same_as<decltype(std::declval<Array<int, 2>&>().get<0>()), int&>);
static_assert(std::same_as<decltype(std::declval<Array<int, 2> const&>().get<0>()), int const&>);
static_assert(std::same_as<decltype(std::declval<Array<int, 2>&>().span()), std::span<int, 2>>);
static_assert(
    std::same_as<decltype(std::declval<Array<int, 2> const&>().span()), std::span<int const, 2>>);
static_assert(!has_rvalue_span<Array<int, 2>>);
static_assert(!has_rvalue_span<Array<int, 2> const>);
static_assert(std::ranges::contiguous_range<Array<int, 4>>);
static_assert(std::ranges::contiguous_range<Array<int, 4> const>);
static_assert(std::ranges::contiguous_range<Array<int, 0>>);
static_assert(!std::is_base_of_v<std::array<int, 4>, Array<int, 4>>);
static_assert(!std::is_convertible_v<Array<int, 4>&, std::array<int, 4>&>);
static_assert(!std::is_convertible_v<Array<int, 4> const&, std::array<int, 4> const&>);

constexpr bool constexpr_default_and_access() {
    Array<int, 4> values;
    for (auto value : values)
        if (value != 0)
            return false;
    values.get<1>() = 17;
    values.span()[3] = 29;
    auto const& immutable = values;
    return immutable.get<1>() == 17 && immutable.span()[3] == 29 &&
           values.span().data() == &values.get<0>();
}

static_assert(constexpr_default_and_access());
static_assert(Array<int, 0>{}.empty());

constexpr void mutate_owned_arrays(Array<int, 4>& values, Array<int, 4>& replacement) {
    values.fill(2);
    values.front() = 5;
    values.back() = 8;
    values[1] = 6;
    values.span()[2] = 7;
    for (auto& value : values)
        ++value;
    for (auto it = values.rbegin(); it != values.rend(); ++it)
        *it *= 2;
    replacement.fill(3);
    values.swap(replacement);
}

constexpr bool constexpr_container_mutation() {
    Array<int, 4> values;
    Array<int, 4> replacement;
    mutate_owned_arrays(values, replacement);
    auto const& immutable = replacement;
    return values.front() == 3 && values.back() == 3 && immutable.front() == 12 &&
           immutable.back() == 18 && *immutable.cbegin() == 12 && *immutable.crbegin() == 18 &&
           immutable.span()[1] == 14 && immutable[2] == 16 &&
           immutable.cend() - immutable.cbegin() == 4;
}

static_assert(constexpr_container_mutation());

struct Argument {
    int value = 0;
};

struct OrderedAssignment {
    static inline std::vector<std::pair<char, int>> gEvents;
    static inline int gNextSlot = 0;

    OrderedAssignment() : slot(gNextSlot++) {
        gEvents.emplace_back('D', slot);
    }
    OrderedAssignment(Argument const& source) : value(source.value) {
        gEvents.emplace_back('C', value);
    }
    OrderedAssignment(OrderedAssignment const&) = default;
    OrderedAssignment& operator=(OrderedAssignment const& source) {
        value = source.value;
        gEvents.emplace_back('E', slot * 100 + value);
        return *this;
    }
    OrderedAssignment& operator=(Argument const& source) {
        value = source.value;
        gEvents.emplace_back('A', slot * 100 + value);
        return *this;
    }

    static void reset() {
        gEvents.clear();
        gNextSlot = 0;
    }

    int value = 0;
    int slot = -1;
};

}  // namespace

TEST(ArrayConstruction, DefaultValueInitializesEveryScalarSlot) {
    Array<int, 64> integers;
    Array<double, 16> floating;
    Array<int*, 4> pointers;
    for (auto value : integers)
        EXPECT_EQ(value, 0);
    for (auto value : floating)
        EXPECT_EQ(value, 0.0);
    for (auto value : pointers)
        EXPECT_EQ(value, nullptr);
}

TEST(ArrayConstruction, ConvertsFirstArgumentThenDefaultsAndAssignsInOrder) {
    OrderedAssignment::reset();
    Array<OrderedAssignment, 3> values{Argument{7}, Argument{8}, Argument{9}};
    EXPECT_EQ(OrderedAssignment::gEvents, (std::vector<std::pair<char, int>>{{'C', 7},
                                                                             {'D', 0},
                                                                             {'D', 1},
                                                                             {'D', 2},
                                                                             {'E', 7},
                                                                             {'A', 108},
                                                                             {'A', 209}}));
    EXPECT_EQ(values[0].value, 7);
    EXPECT_EQ(values[1].value, 8);
    EXPECT_EQ(values[2].value, 9);
}

TEST(ArrayConstruction, FilledDefaultsThenAssignsEverySlot) {
    OrderedAssignment source(Argument{13});
    OrderedAssignment::reset();
    auto values = Array<OrderedAssignment, 3>::filled(source);
    EXPECT_EQ(OrderedAssignment::gEvents, (std::vector<std::pair<char, int>>{{'D', 0},
                                                                             {'D', 1},
                                                                             {'D', 2},
                                                                             {'E', 13},
                                                                             {'E', 113},
                                                                             {'E', 213}}));
    for (auto const& value : values)
        EXPECT_EQ(value.value, 13);
}

TEST(ArrayConstruction, IteratorCopyClampsCountAndValueInitializesTail) {
    std::array<int, 5> source{7, 8, 9, 10, 11};
    auto partial = Array<int, 4>::copy_from(source.begin(), 2);
    auto clamped = Array<int, 3>::copy_from(source.begin(), source.size());
    auto none = Array<int, 2>::copy_from(source.begin(), 0);
    EXPECT_EQ(partial, (Array<int, 4>{7, 8, 0, 0}));
    EXPECT_EQ(clamped, (Array<int, 3>{7, 8, 9}));
    EXPECT_EQ(none, (Array<int, 2>{0, 0}));
    partial[0] = 99;
    EXPECT_EQ(source[0], 7);
}

TEST(ArrayConstruction, RetainsAssignmentCompatibleNarrowing) {
    std::array<double, 3> fractional{3.75, -2.75, 9.125};
    Array<int, 3> integers(fractional[0], fractional[1], fractional[2]);
    EXPECT_EQ(integers[0], 3);
    EXPECT_EQ(integers[1], -2);
    EXPECT_EQ(integers[2], 9);
    Array<float, 2> floating{1.25, 2.5};
    EXPECT_EQ(floating[0], 1.25f);
    EXPECT_EQ(floating[1], 2.5f);
}

TEST(ArrayConstruction, CrossTypeDefaultsThenAssignsRatherThanConverts) {
    Array<Argument, 3> source{Argument{4}, Argument{5}, Argument{6}};
    OrderedAssignment::reset();
    Array<OrderedAssignment, 3> values(source);
    EXPECT_EQ(OrderedAssignment::gEvents, (std::vector<std::pair<char, int>>{{'D', 0},
                                                                             {'D', 1},
                                                                             {'D', 2},
                                                                             {'A', 4},
                                                                             {'A', 105},
                                                                             {'A', 206}}));
    EXPECT_EQ(values[0].value, 4);
    EXPECT_EQ(values[1].value, 5);
    EXPECT_EQ(values[2].value, 6);
}

TEST(ArrayAssignment, CrossTypeMutatesExistingSlotsInOrderAndReturnsSelf) {
    Array<OrderedAssignment, 3> destination;
    Array<Argument, 3> source{Argument{1}, Argument{2}, Argument{3}};
    OrderedAssignment::gEvents.clear();
    auto* identity = &(destination = source);
    EXPECT_EQ(identity, &destination);
    ASSERT_EQ(OrderedAssignment::gEvents.size(), 3u);
    for (std::size_t i = 0; i < source.size(); ++i) {
        EXPECT_EQ(destination[i].value, source[i].value);
        EXPECT_EQ(OrderedAssignment::gEvents[i],
                  (std::pair<char, int>{'A', destination[i].slot * 100 + source[i].value}));
    }
    Array<int, 3> integers;
    Array<double, 3> fractional{8.75, -4.5, 6.125};
    integers = fractional;
    EXPECT_EQ(integers, (Array<int, 3>{8, -4, 6}));
}

TEST(ArrayResize, TruncatesPrefixAndValueInitializesExpandedTail) {
    Array<int, 4> original{11, 22, 33, 44};
    auto shorter = original.to_size<2>();
    auto longer = original.to_size<7>();
    auto same = original.to_size<4>();
    EXPECT_EQ(shorter, (Array<int, 2>{11, 22}));
    EXPECT_EQ(longer, (Array<int, 7>{11, 22, 33, 44, 0, 0, 0}));
    EXPECT_EQ(same, original);
    shorter[0] = 99;
    longer[1] = 88;
    EXPECT_EQ(original, (Array<int, 4>{11, 22, 33, 44}));
}

TEST(ArrayAccess, CheckedBoundaryPreservesMutableAndConstReferences) {
    Array<int, 3> values{10, 20, 30};
    auto last = values.at(2);
    ASSERT_TRUE(last);
    EXPECT_EQ(&last->get(), &values[2]);
    last->get() = 47;
    EXPECT_EQ(values.get<2>(), 47);
    auto const& immutable = values;
    auto first = immutable.at(0);
    ASSERT_TRUE(first);
    static_assert(std::same_as<decltype(first),
                               std::expected<std::reference_wrapper<int const>, StarException>>);
    EXPECT_EQ(&first->get(), values.span().data());
    auto boundary = values.at(values.size());
    auto farBoundary = immutable.at(std::numeric_limits<std::size_t>::max());
    ASSERT_FALSE(boundary);
    ASSERT_FALSE(farBoundary);
    EXPECT_TRUE(boundary.error().is<OutOfRangeException>());
    EXPECT_TRUE(farBoundary.error().is<OutOfRangeException>());
    EXPECT_EQ(values, (Array<int, 3>{10, 20, 47}));
}

TEST(ArrayContainer, RangesAccessAndSwapMutateTheSameOwnedElements) {
    Array<int, 4> values;
    auto originalStorage = values.span();
    Array<int, 4> replacement;
    mutate_owned_arrays(values, replacement);
    EXPECT_EQ(replacement, (Array<int, 4>{12, 14, 16, 18}));
    EXPECT_EQ(values.span().data(), originalStorage.data());
    EXPECT_EQ(values, (Array<int, 4>{3, 3, 3, 3}));
    auto const& immutable = replacement;
    EXPECT_EQ(std::vector<int>(immutable.cbegin(), immutable.cend()),
              (std::vector<int>{12, 14, 16, 18}));
    EXPECT_EQ(std::vector<int>(immutable.crbegin(), immutable.crend()),
              (std::vector<int>{18, 16, 14, 12}));
    EXPECT_EQ(std::ranges::data(immutable), &immutable.front());
    EXPECT_EQ(immutable.max_size(), 4u);
}

TEST(ArrayZeroSize, HasNoElementsAndResizesWithoutReadingEmptyStorage) {
    Array<int, 0> empty;
    EXPECT_TRUE(empty.empty());
    EXPECT_EQ(empty.begin(), empty.end());
    EXPECT_EQ(empty.size(), 0u);
    EXPECT_TRUE(empty.span().empty());
    EXPECT_EQ(empty.cbegin(), empty.cend());
    EXPECT_EQ(empty.rbegin(), empty.rend());
    EXPECT_EQ(empty.crbegin(), empty.crend());
    EXPECT_TRUE(std::ranges::empty(empty));
    empty.fill(9);
    Array<int, 0> other;
    empty.swap(other);
    EXPECT_TRUE(other.empty());
    auto checked = empty.at(0);
    ASSERT_FALSE(checked);
    EXPECT_TRUE(checked.error().is<OutOfRangeException>());
    EXPECT_EQ(empty.to_size<3>(), (Array<int, 3>{0, 0, 0}));
    EXPECT_TRUE((Array<int, 2>{4, 5}.to_size<0>().empty()));
    Array<NonDefault, 0> nonDefaultEmpty;
    auto copied = nonDefaultEmpty;
    auto moved = std::move(copied);
    EXPECT_TRUE(moved.empty());
}

TEST(ArrayValueSemantics, ScalarCopiesAreIndependentAndMovesTransferOwners) {
    Array<int, 2> source{12, 34};
    auto copied = source;
    copied[0] = 56;
    EXPECT_EQ(source[0], 12);
    Array<int, 2> assigned;
    assigned = source;
    assigned[1] = 78;
    EXPECT_EQ(source[1], 34);

    Array<std::unique_ptr<int>, 2> owners;
    EXPECT_FALSE(owners[0]);
    EXPECT_FALSE(owners[1]);
    owners[0] = std::make_unique<int>(41);
    owners[1] = std::make_unique<int>(42);
    auto* firstIdentity = owners[0].get();
    auto* secondIdentity = owners[1].get();
    auto moved = std::move(owners);
    EXPECT_FALSE(owners[0]);
    EXPECT_FALSE(owners[1]);
    EXPECT_EQ(moved[0].get(), firstIdentity);
    EXPECT_EQ(moved[1].get(), secondIdentity);
    Array<std::unique_ptr<int>, 2> destination;
    destination[0] = std::make_unique<int>(99);
    destination = std::move(moved);
    EXPECT_FALSE(moved[0]);
    EXPECT_FALSE(moved[1]);
    ASSERT_TRUE(destination[0]);
    ASSERT_TRUE(destination[1]);
    EXPECT_EQ(destination[0].get(), firstIdentity);
    EXPECT_EQ(destination[1].get(), secondIdentity);
    EXPECT_EQ(*destination[0], 41);
    EXPECT_EQ(*destination[1], 42);
}
