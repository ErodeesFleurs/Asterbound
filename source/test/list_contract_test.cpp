import std;
import star.format;
import star.list;
import star.string;
import star.static_vector;

#include "gtest/gtest.h"

using namespace Star;

namespace {

template <typename S>
concept can_borrow_first = requires { std::declval<S>().first(); };
template <typename S>
concept can_borrow_last = requires { std::declval<S>().last(); };
template <typename S>
concept can_borrow_at = requires { std::declval<S>().at(0); };
template <typename S>
concept can_borrow_wrap = requires { std::declval<S>().wrap(0); };

struct NotAnElement {};
struct NotAPredicate {
    void operator()(int) const {}
};
struct CheckedComparator {
    std::expected<bool, StarException> operator()(int, int) const {
        return true;
    }
};

template <typename Sequence>
concept accepts_invalid_emplace =
    requires(Sequence& sequence) { sequence.emplace_back(NotAnElement{}); };
template <typename Sequence>
concept accepts_void_filter = requires(Sequence& sequence) { sequence.filter(NotAPredicate{}); };
template <typename Sequence>
concept accepts_checked_comparator =
    requires(Sequence& sequence) { sequence.sort(CheckedComparator{}); };
template <typename T>
struct SequenceAllocator {
    using value_type = T;
    int identity = 0;
    SequenceAllocator() = default;
    explicit SequenceAllocator(int value) : identity(value) {}
    template <typename U>
    SequenceAllocator(SequenceAllocator<U> const& other) : identity(other.identity) {}
    T* allocate(std::size_t size) {
        return std::allocator<T>{}.allocate(size);
    }
    void deallocate(T* pointer, std::size_t size) {
        std::allocator<T>{}.deallocate(pointer, size);
    }
    template <typename U>
    bool operator==(SequenceAllocator<U> const& other) const {
        return identity == other.identity;
    }
};

template <typename S>
constexpr bool end_borrow_contract =
    can_borrow_first<S&> && can_borrow_last<S&> && !can_borrow_first<S&&> && !can_borrow_last<S&&>;

template <typename S>
constexpr bool indexed_borrow_contract =
    can_borrow_at<S&> && can_borrow_wrap<S&> && !can_borrow_at<S&&> && !can_borrow_wrap<S&&>;

template <typename S>
constexpr bool list_borrow_contract =
    end_borrow_contract<S> && end_borrow_contract<S const> && indexed_borrow_contract<S> &&
    indexed_borrow_contract<S const>;

static_assert(list_borrow_contract<List<int>>);
static_assert(list_borrow_contract<SmallList<int, 4>>);
static_assert(list_borrow_contract<StaticList<int, 4>>);
static_assert(list_borrow_contract<Deque<int>>);
static_assert(end_borrow_contract<LinkedList<int>> && end_borrow_contract<LinkedList<int> const>);
static_assert(!can_borrow_first<List<bool>&> && !can_borrow_last<List<bool>&>);
static_assert(!can_borrow_at<List<bool>&> && !can_borrow_wrap<List<bool>&>);
static_assert(end_borrow_contract<Deque<bool>>);
static_assert(!accepts_invalid_emplace<List<int>>);
static_assert(!accepts_invalid_emplace<SmallList<int, 4>>);
static_assert(!accepts_invalid_emplace<StaticList<int, 4>>);
static_assert(!accepts_invalid_emplace<Deque<int>>);
static_assert(!accepts_invalid_emplace<LinkedList<int>>);
static_assert(!accepts_void_filter<List<int>>);
static_assert(!accepts_checked_comparator<List<int>>);
static_assert(!accepts_checked_comparator<LinkedList<int>>);
static_assert(std::same_as<decltype(std::declval<StaticList<int, 4>&>().emplace_back(1)),
                           std::expected<std::reference_wrapper<int>, StarException>>);
static_assert(std::same_as<decltype(std::declval<StringList const&>().filtered([](String const&) {
                               return true;
                           })),
                           StringList>);
static_assert(std::same_as<decltype(std::declval<StringList const&>().sorted()), StringList>);
static_assert([] {
    List<int> sequence;
    return sequence.empty() && sequence.size() == 0;
}());

template <typename Sequence>
void expect_set_overflow_contract() {
    Sequence sequence;
    auto added = sequence.set(2, 7);
    ASSERT_TRUE(added);
    EXPECT_EQ(sequence.size(), 3u);
    EXPECT_EQ(sequence[0], 0);
    EXPECT_EQ(sequence[1], 0);
    EXPECT_EQ(sequence[2], 7);
    auto failed = sequence.set(std::numeric_limits<std::size_t>::max(), 9);
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().template is<OutOfRangeException>());
    EXPECT_EQ(sequence.size(), 3u);
    EXPECT_EQ(sequence[2], 7);
}

template <typename Sequence>
void expect_range_and_callback_contract() {
    Sequence sequence;
    auto source =
        std::views::iota(0, 4) | std::views::transform([](int value) { return value + 1; });
    if constexpr (std::is_void_v<decltype(sequence.append_range(source))>) {
        sequence.append_range(source);
    } else {
        ASSERT_TRUE(sequence.append_range(source));
    }
    auto predicate = [state = std::make_unique<int>(0)](int value) mutable {
        ++*state;
        return value % 2 == 0;
    };
    sequence.filter(predicate);
    EXPECT_EQ(std::vector<int>(sequence.begin(), sequence.end()), (std::vector<int>{2, 4}));
    std::vector<int> visited;
    auto status = sequence.exec([&](int& value) -> std::expected<void, StarException> {
        visited.push_back(value);
        if (value == 4)
            return std::unexpected(OutOfRangeException("stop", false));
        value *= 10;
        return {};
    });
    ASSERT_FALSE(status);
    EXPECT_EQ(visited, (std::vector<int>{2, 4}));
    EXPECT_EQ(std::vector<int>(sequence.begin(), sequence.end()), (std::vector<int>{20, 4}));
}

}  // namespace

TEST(ListContract, EndpointsBorrowTheStoredElementsOrReportEmpty) {
    auto check = []<typename Sequence>(Sequence& values) {
        Sequence empty{};
        auto missing_first = empty.first();
        auto missing_last = empty.last();
        ASSERT_FALSE(missing_first);
        ASSERT_FALSE(missing_last);
        EXPECT_TRUE(missing_first.error().template is<OutOfRangeException>());
        EXPECT_TRUE(missing_last.error().template is<OutOfRangeException>());

        auto first = values.first();
        auto last = values.last();
        ASSERT_TRUE(first);
        ASSERT_TRUE(last);
        EXPECT_EQ(&first->get(), &*values.begin());
        EXPECT_EQ(&last->get(), &*std::next(values.begin()));
    };
    auto check_both = [&](auto&& values) {
        check(values);
        check(std::as_const(values));
    };
    check_both(List<int>{1, 2});
    check_both(SmallList<int, 2>{1, 2});
    auto bounded = StaticList<int, 2>::create({1, 2});
    ASSERT_TRUE(bounded);
    check_both(*bounded);
    check_both(Deque<int>{1, 2});
    check_both(LinkedList<int>{1, 2});
}

TEST(ListContract, EndpointValuesKeepCopiesAndDistinguishFalseFromEmpty) {
    auto check = [](auto&& values) {
        auto front = values.front_value();
        auto back = values.back_value();
        *values.begin() = true;
        *std::prev(values.end()) = false;
        EXPECT_EQ(front, std::optional<bool>(false));
        EXPECT_EQ(back, std::optional<bool>(true));
        values.clear();
        EXPECT_EQ(values.front_value(), std::nullopt);
        EXPECT_EQ(values.back_value(), std::nullopt);
    };
    check(List<bool>{false, true});
    check(SmallList<bool, 2>{false, true});
    auto bounded = StaticList<bool, 2>::create({false, true});
    ASSERT_TRUE(bounded);
    check(*bounded);
    check(Deque<bool>{false, true});
    check(LinkedList<bool>{false, true});
}

TEST(ListContract, TailRemovalTransfersOwnershipAndRetainsPrefix) {
    using Owner = std::unique_ptr<int>;
    auto check = []<typename Sequence>(Sequence&& sequence) {
        std::array owners{std::make_unique<int>(1), std::make_unique<int>(2),
                          std::make_unique<int>(3)};
        std::array original{owners[0].get(), owners[1].get(), owners[2].get()};
        if constexpr (std::is_void_v<decltype(sequence.append_range(std::move(owners)))>)
            sequence.append_range(std::move(owners));
        else {
            ASSERT_TRUE(sequence.append_range(std::move(owners)));
        }

        auto last = sequence.take_back();
        ASSERT_TRUE(last);
        EXPECT_EQ(last->get(), original[2]);
        EXPECT_TRUE(std::ranges::equal(sequence, std::span(original).first(2), {}, &Owner::get));
        auto next = sequence.try_take_back();
        ASSERT_TRUE(next);
        EXPECT_EQ(next->get(), original[1]);
        EXPECT_TRUE(std::ranges::equal(sequence, std::span(original).first(1), {}, &Owner::get));
        ASSERT_TRUE(sequence.pop_back_checked());
        ASSERT_TRUE(sequence.empty());

        auto pop = sequence.pop_back_checked();
        ASSERT_FALSE(pop);
        EXPECT_TRUE(pop.error().template is<OutOfRangeException>());
        auto take = sequence.take_back();
        ASSERT_FALSE(take);
        EXPECT_TRUE(take.error().template is<OutOfRangeException>());
        EXPECT_EQ(sequence.try_take_back(), std::nullopt);
    };
    check(List<Owner>{});
    check(StaticList<Owner, 3>{});
    check(SmallList<Owner, 2>{});
    check(Deque<Owner>{});
    check(LinkedList<Owner>{});
}

TEST(ListContract, OptionalTailRemovalDistinguishesFalseFromEmpty) {
    List<bool> bits{false};
    EXPECT_EQ(bits.try_take_back(), std::optional<bool>(false));
    EXPECT_EQ(bits.try_take_back(), std::nullopt);
}

TEST(ListContract, FrontRemovalTransfersOwnershipInFifoOrder) {
    using Owner = std::unique_ptr<int>;
    auto check = [](auto&& queue) {
        std::array owners{std::make_unique<int>(1), std::make_unique<int>(2),
                          std::make_unique<int>(3)};
        auto first_object = owners.front().get();
        auto third_object = owners.back().get();
        for (auto& owner : owners)
            queue.push_back(std::move(owner));

        auto first = queue.take_front();
        ASSERT_TRUE(first);
        EXPECT_EQ(first->get(), first_object);
        ASSERT_TRUE(queue.pop_front_checked());
        auto third = queue.take_front();
        ASSERT_TRUE(third);
        EXPECT_EQ(third->get(), third_object);
        ASSERT_TRUE(queue.empty());

        auto pop = queue.pop_front_checked();
        ASSERT_FALSE(pop);
        EXPECT_TRUE(pop.error().template is<OutOfRangeException>());
        auto take = queue.take_front();
        ASSERT_FALSE(take);
        EXPECT_TRUE(take.error().template is<OutOfRangeException>());
    };
    check(Deque<Owner>{});
    check(LinkedList<Owner>{});
}

TEST(ListContract, TruncationKeepsPrefixOrSuffixUpToLimit) {
    auto check = []<typename Sequence>(Sequence values, void (Sequence::*truncate)(std::size_t),
                                       int retained) {
        for (auto limit : {4u, 5u}) {
            (values.*truncate)(limit);
            EXPECT_TRUE(std::ranges::equal(values, std::array{1, 2, 3, 4}));
        }
        (values.*truncate)(1);
        EXPECT_TRUE(std::ranges::equal(values, std::array{retained}));
        (values.*truncate)(0);
        EXPECT_TRUE(values.empty());
    };
    check({1, 2, 3, 4}, &List<int>::truncate_back, 1);
    check({1, 2, 3, 4}, &SmallList<int, 2>::truncate_back, 1);
    auto bounded = StaticList<int, 4>::create({1, 2, 3, 4});
    ASSERT_TRUE(bounded);
    check(std::move(*bounded), &StaticList<int, 4>::truncate_back, 1);
    check({1, 2, 3, 4}, &Deque<int>::truncate_back, 1);
    check({1, 2, 3, 4}, &LinkedList<int>::truncate_back, 1);
    check({1, 2, 3, 4}, &Deque<int>::truncate_front, 4);
    check({1, 2, 3, 4}, &LinkedList<int>::truncate_front, 4);
}

TEST(ListContract, EraseAtUsesHalfOpenRanges) {
    auto check = [](auto values) {
        values.erase_at(values.size(), values.size());
        ASSERT_TRUE(std::ranges::equal(values, std::array{1, 2, 3, 4}));
        values.erase_at(1, 3);
        ASSERT_TRUE(std::ranges::equal(values, std::array{1, 4}));
        values.erase_at(0);
        ASSERT_TRUE(std::ranges::equal(values, std::array{4}));
        values.erase_at(0, values.size());
        values.erase_at(0, 0);
        EXPECT_TRUE(values.empty());
    };
    check(List<int>{1, 2, 3, 4});
    auto bounded = StaticList<int, 4>::create({1, 2, 3, 4});
    ASSERT_TRUE(bounded);
    check(std::move(*bounded));
    check(SmallList<int, 2>{1, 2, 3, 4});
    check(Deque<int>{1, 2, 3, 4});
}

#if GTEST_HAS_DEATH_TEST && !defined(NDEBUG)
TEST(ListContractDeathTest, EraseAtRejectsInvalidIndicesBeforeErasing) {
    List<int> values{1, 2, 3};
    EXPECT_DEATH(values.erase_at(2, 1), "assert failure");
    EXPECT_DEATH(values.erase_at(0, values.size() + 1), "assert failure");
    EXPECT_DEATH(values.erase_at(values.size()), "assert failure");
}

TEST(ListContractDeathTest, IndexedInsertRejectsPositionsPastEnd) {
    List<int> values{1, 2};
    EXPECT_DEATH(values.insert_at(values.size() + 1, 3), "assert failure");
    EXPECT_DEATH(values.insert_range_at(values.size() + 1, values), "assert failure");
}
#endif

namespace {
using Owner = std::unique_ptr<int>;

template <typename Check>
void with_owned_sequences(Check check) {
    auto run = [&](auto values) {
        std::array owners{std::make_unique<int>(1), std::make_unique<int>(2),
                          std::make_unique<int>(3)};
        std::array original{owners[0].get(), owners[1].get(), owners[2].get()};
        if constexpr (std::is_void_v<decltype(values.append_range(std::move(owners)))>)
            values.append_range(std::move(owners));
        else {
            ASSERT_TRUE(values.append_range(std::move(owners)));
        }
        check(values, original);
    };
    run(List<Owner>{});
    run(StaticList<Owner, 5>{});
    run(SmallList<Owner, 2>{});
    run(Deque<Owner>{});
}
}  // namespace

TEST(ListContract, InsertAtTransfersOwnershipAtMiddleAndEnd) {
    with_owned_sequences([](auto& values, auto const& original) {
        auto middle = std::make_unique<int>(4);
        auto tail = std::make_unique<int>(5);
        std::array expected{original[0], middle.get(), original[1], original[2], tail.get()};
        if constexpr (std::is_void_v<decltype(values.insert_at(1, std::move(middle)))>) {
            values.insert_at(1, std::move(middle));
            values.insert_at(values.size(), std::move(tail));
        } else {
            ASSERT_TRUE(values.insert_at(1, std::move(middle)));
            ASSERT_TRUE(values.insert_at(values.size(), std::move(tail)));
            auto full = values.insert_at(values.size(), std::make_unique<int>(6));
            ASSERT_FALSE(full);
            EXPECT_TRUE(full.error().template is<StaticVectorSizeException>());
        }
        EXPECT_TRUE(std::ranges::equal(values, expected, {}, &Owner::get));
    });
}

TEST(ListContract, MoveKeepsOwnershipAndRelativeOrder) {
    with_owned_sequences([](auto& values, auto const& original) {
        ASSERT_TRUE(values.move(0, 2));
        ASSERT_TRUE(std::ranges::equal(values, std::array{original[1], original[2], original[0]},
                                       {}, &Owner::get));
        ASSERT_TRUE(values.move(2, 0));
        ASSERT_TRUE(std::ranges::equal(values, original, {}, &Owner::get));
        ASSERT_TRUE(values.move(1, 1));
        ASSERT_TRUE(std::ranges::equal(values, original, {}, &Owner::get));

        auto end = values.size();
        for (auto [from, to] : {std::pair{end, std::size_t{0}}, std::pair{std::size_t{0}, end},
                                std::pair{end, end}}) {
            auto result = values.move(from, to);
            ASSERT_FALSE(result);
            EXPECT_TRUE(result.error().template is<OutOfRangeException>());
            ASSERT_TRUE(std::ranges::equal(values, original, {}, &Owner::get));
        }
    });
}

TEST(ListContract, TakeAtChecksBoundsBeforeTransferringOwnership) {
    with_owned_sequences([](auto& values, auto const& original) {
        auto rejected = values.take_at(values.size());
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().template is<OutOfRangeException>());
        ASSERT_TRUE(std::ranges::equal(values, original, {}, &Owner::get));

        auto middle = values.take_at(1);
        ASSERT_TRUE(middle);
        EXPECT_EQ(middle->get(), original[1]);
        EXPECT_TRUE(
            std::ranges::equal(values, std::array{original[0], original[2]}, {}, &Owner::get));
    });
}

TEST(ListContract, IndexedBorrowsDistinguishBoundsFromWrapping) {
    auto check = []<typename Sequence>(Sequence& values) {
        Sequence empty{};
        auto empty_at = empty.at(0);
        auto empty_wrap = empty.wrap(0);
        ASSERT_FALSE(empty_at);
        ASSERT_FALSE(empty_wrap);
        EXPECT_TRUE(empty_at.error().template is<OutOfRangeException>());
        EXPECT_TRUE(empty_wrap.error().template is<OutOfRangeException>());

        for (auto n : {3u, 4u}) {
            auto outside = values.at(n);
            ASSERT_FALSE(outside);
            EXPECT_TRUE(outside.error().template is<OutOfRangeException>());
        }
        auto indexed = values.at(2);
        auto wrapped = values.wrap(4);
        ASSERT_TRUE(indexed);
        ASSERT_TRUE(wrapped);
        EXPECT_EQ(&indexed->get(), &values[2]);
        EXPECT_EQ(&wrapped->get(), &values[1]);
    };
    auto check_both = [&](auto&& values) {
        check(values);
        check(std::as_const(values));
    };
    check_both(List<int>{10, 20, 30});
    check_both(SmallList<int, 3>{10, 20, 30});
    auto bounded = StaticList<int, 3>::create({10, 20, 30});
    ASSERT_TRUE(bounded);
    check_both(*bounded);
    check_both(Deque<int>{10, 20, 30});
}

TEST(ListContract, LinkedSortedCopyPreservesEquivalentKeyOrderAndSource) {
    using Entry = std::pair<int, char>;
    std::initializer_list<Entry> original{{2, 'C'}, {1, 'B'}, {2, 'A'}, {1, 'D'}};
    LinkedList<Entry> const input(original);
    auto sorted = input.sorted([](Entry const& a, Entry const& b) { return a.first < b.first; });
    std::array<Entry, 4> expected{{{1, 'B'}, {1, 'D'}, {2, 'C'}, {2, 'A'}}};
    EXPECT_TRUE(std::ranges::equal(sorted, expected));
    EXPECT_TRUE(std::ranges::equal(input, original));
}

TEST(ListContract, SortedInsertionFollowsEquivalentKeysInComparatorOrder) {
    using Entry = std::pair<int, char>;
    auto check = [](auto&& sequence) {
        auto descending = [](Entry const& left, Entry const& right) {
            return left.first > right.first;
        };
        if constexpr (std::is_void_v<decltype(sequence.insert_sorted(Entry{2, 'C'}, descending))>) {
            sequence.insert_sorted(Entry{2, 'C'}, descending);
        } else {
            ASSERT_TRUE(sequence.insert_sorted(Entry{2, 'C'}, descending));
        }
        std::array<Entry, 5> expected{{{3, 'H'}, {2, 'A'}, {2, 'B'}, {2, 'C'}, {1, 'L'}}};
        EXPECT_TRUE(std::ranges::equal(sequence, expected));
    };
    std::initializer_list<Entry> initial{{3, 'H'}, {2, 'A'}, {2, 'B'}, {1, 'L'}};
    check(List<Entry>(initial));
    check(SmallList<Entry, 4>(initial));
    auto bounded = StaticList<Entry, 5>::create(initial);
    ASSERT_TRUE(bounded);
    check(*bounded);
    check(Deque<Entry>(initial));
    check(LinkedList<Entry>(initial));
}

TEST(ListContract, FullSortedInsertionLeavesBoundedSequenceUnchanged) {
    auto sequence = StaticList<int, 3>::create({1, 3, 5});
    ASSERT_TRUE(sequence);
    auto rejected = sequence->insert_sorted(2);
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<StaticVectorSizeException>());
    EXPECT_TRUE(std::ranges::equal(*sequence, std::array{1, 3, 5}));
}

TEST(ListContract, SetRejectsOverflowWithoutMutation) {
    expect_set_overflow_contract<List<int>>();
    expect_set_overflow_contract<SmallList<int, 4>>();
    expect_set_overflow_contract<StaticList<int, 4>>();
    expect_set_overflow_contract<Deque<int>>();
}

TEST(ListContract, BoundedSetRetainsCapacityErrorWithoutMutation) {
    auto values = StaticList<int, 2>::create({1, 2});
    ASSERT_TRUE(values);
    auto rejected = values->set(2, 9);
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<StaticVectorSizeException>());
    EXPECT_EQ(values->size(), 2u);
    EXPECT_EQ((*values)[0], 1);
    EXPECT_EQ((*values)[1], 2);
}

TEST(ListContract, AllFamiliesSupportPrvaluesAndBorrowMoveOnlyCallbacks) {
    expect_range_and_callback_contract<List<int>>();
    expect_range_and_callback_contract<SmallList<int, 4>>();
    expect_range_and_callback_contract<StaticList<int, 4>>();
    expect_range_and_callback_contract<Deque<int>>();
    expect_range_and_callback_contract<LinkedList<int>>();
}

TEST(ListContract, SizedRangeAndSmallBatchesPreserveOrderWithoutReevaluation) {
    int dereferences = 0;
    auto source = std::views::iota(0, 12) | std::views::transform([&](int value) {
                      ++dereferences;
                      return value;
                  });
    List<int> sequence(std::from_range, source);
    EXPECT_EQ(dereferences, 12);
    EXPECT_EQ(sequence.size(), 12u);
    for (int value = 12; value != 112; ++value) {
        std::array<int, 1> batch{value};
        sequence.append_range(batch);
    }
    EXPECT_TRUE(std::ranges::equal(sequence, std::views::iota(0, 112)));
}

TEST(ListContract, SinglePassRangesAndDistinctSentinelsAreConsumedOnce) {
    std::istringstream input("1 2 3 4");
    auto source = std::ranges::istream_view<int>(input);
    List<int> sequence(source.begin(), std::default_sentinel);
    EXPECT_EQ(sequence, (List<int>{1, 2, 3, 4}));
    std::istringstream more("5 6");
    sequence.append_range(std::ranges::istream_view<int>(more));
    EXPECT_EQ(sequence, (List<int>{1, 2, 3, 4, 5, 6}));
    std::istringstream front("-1 0");
    Deque<int> deque{1, 2};
    deque.prepend_range(std::ranges::istream_view<int>(front));
    EXPECT_EQ(deque, (Deque<int>{-1, 0, 1, 2}));
}

TEST(ListContract, AppendDoesNotEvaluateBorrowedProjectionForAliasDetection) {
    List<int> input{1, 2, 3};
    List<int> destination{99};
    std::vector<int> visited;
    auto source = input | std::views::transform([&](int& value) -> int& {
                      visited.push_back(value);
                      return value;
                  });
    destination.append_range(source);
    EXPECT_EQ(destination, (List<int>{99, 1, 2, 3}));
    EXPECT_EQ(visited, (std::vector<int>{1, 2, 3}));

    visited.clear();
    auto overlap = input | std::views::transform([&](int& value) -> int& {
                       visited.push_back(value);
                       return value;
                   });
    input.append_range(overlap);
    EXPECT_EQ(input, (List<int>{1, 2, 3, 1, 2, 3}));
    EXPECT_EQ(visited, (std::vector<int>{1, 2, 3}));
}

TEST(ListContract, AppendAndInsertSnapshotSelfAndBorrowedOverlap) {
    List<int> sequence{1, 2, 3};
    sequence.shrink_to_fit();
    sequence.append_range(sequence);
    EXPECT_EQ(sequence, (List<int>{1, 2, 3, 1, 2, 3}));
    sequence.shrink_to_fit();
    auto overlap = std::span(sequence.data() + 1, 3);
    sequence.append_range(overlap);
    EXPECT_EQ(sequence, (List<int>{1, 2, 3, 1, 2, 3, 2, 3, 1}));
    List<int> inserted{1, 2, 3};
    inserted.insert_range_at(1, inserted);
    EXPECT_EQ(inserted, (List<int>{1, 1, 2, 3, 2, 3}));
    Deque<int> deque{1, 2};
    deque.append_range(deque);
    EXPECT_EQ(deque, (Deque<int>{1, 2, 1, 2}));
    deque.prepend_range(deque);
    EXPECT_EQ(deque, (Deque<int>{1, 2, 1, 2, 1, 2, 1, 2}));
    LinkedList<int> linked{1, 2};
    auto borrowed = std::ranges::subrange(linked.begin(), linked.end());
    linked.append_range(borrowed);
    EXPECT_EQ(std::vector<int>(linked.begin(), linked.end()), (std::vector<int>{1, 2, 1, 2}));
}

TEST(ListContract, BoolProxyValuesRemainUsableWithoutReferenceBorrowing) {
    bool seed = false;
    List<bool> copied(2, seed);
    copied.push_back(seed);
    copied.insert(copied.cbegin(), true);
    EXPECT_EQ(copied, (List<bool>{true, false, false, false}));
    EXPECT_EQ(copied.index_of(seed), 1u);
    EXPECT_EQ(copied.remove(seed), 3u);
    EXPECT_EQ(copied, (List<bool>{true}));

    List<bool> bits{true, false};
    bits.append_range(bits);
    EXPECT_EQ(bits, (List<bool>{true, false, true, false}));
    auto source = bits | std::views::drop(1) | std::views::take(2);
    bits.append_range(source);
    EXPECT_EQ(bits, (List<bool>{true, false, true, false, false, true}));
    bits.transform([](bool value) { return !value; });
    EXPECT_EQ(bits.front_value(), std::optional<bool>(false));
    ASSERT_TRUE(bits.set(0, true));
    auto taken = bits.take_at(0);
    ASSERT_TRUE(taken);
    EXPECT_TRUE(*taken);
    EXPECT_TRUE(bits.contains(false));
}

TEST(ListContract, BoundedAppendRetainsPrefixAndDoesNotConsumeRejectedElement) {
    StaticList<std::unique_ptr<int>, 2> sequence;
    List<std::unique_ptr<int>> source;
    source.emplace_back(std::make_unique<int>(1));
    source.emplace_back(std::make_unique<int>(2));
    source.emplace_back(std::make_unique<int>(3));
    auto appended = sequence.append_range(std::move(source));
    ASSERT_FALSE(appended);
    EXPECT_TRUE(appended.error().is<StaticVectorSizeException>());
    ASSERT_EQ(sequence.size(), 2u);
    EXPECT_EQ(*sequence[0], 1);
    EXPECT_EQ(*sequence[1], 2);
    EXPECT_FALSE(source[0]);
    EXPECT_FALSE(source[1]);
    ASSERT_TRUE(source[2]);
    EXPECT_EQ(*source[2], 3);
    auto rejected = std::make_unique<int>(4);
    auto emplaced = sequence.emplace_back(std::move(rejected));
    ASSERT_FALSE(emplaced);
    EXPECT_TRUE(emplaced.error().is<StaticVectorSizeException>());
    ASSERT_TRUE(rejected);
    EXPECT_EQ(*rejected, 4);
    ASSERT_EQ(sequence.size(), 2u);
    EXPECT_EQ(*sequence[0], 1);
    EXPECT_EQ(*sequence[1], 2);
}

TEST(ListContract, SmallAndBoundedStorageSnapshotBorrowedSources) {
    SmallList<int, 2> small{1, 2};
    small.append_range(std::span(small.data(), small.size()));
    EXPECT_EQ(std::vector<int>(small.begin(), small.end()), (std::vector<int>{1, 2, 1, 2}));
    auto bounded = StaticList<int, 5>::create({1, 2, 3});
    ASSERT_TRUE(bounded);
    auto appended = bounded->append_range(*bounded);
    ASSERT_FALSE(appended);
    EXPECT_EQ(std::vector<int>(bounded->begin(), bounded->end()),
              (std::vector<int>{1, 2, 3, 1, 2}));

    List<std::unique_ptr<int>> source;
    source.emplace_back(std::make_unique<int>(1));
    source.emplace_back(std::make_unique<int>(2));
    source.emplace_back(std::make_unique<int>(3));
    auto rejected = StaticList<std::unique_ptr<int>, 2>::create(std::from_range, std::move(source));
    ASSERT_FALSE(rejected);
    ASSERT_TRUE(source[0]);
    ASSERT_TRUE(source[1]);
    ASSERT_TRUE(source[2]);
}

TEST(ListContract, RangeOperationsRetainStatefulAllocatorOwnership) {
    using Allocator = SequenceAllocator<int>;
    using Vector = std::vector<int, Allocator>;
    List<int, Allocator> sequence(Vector({1, 2}, Allocator(7)));
    sequence.append_range(sequence);
    EXPECT_EQ(sequence.get_allocator().identity, 7);
    EXPECT_EQ(std::vector<int>(sequence.begin(), sequence.end()), (std::vector<int>{1, 2, 1, 2}));

    using Nodes = std::list<int, Allocator>;
    LinkedList<int, Allocator> destination(Nodes({1, 2}, Allocator(7)));
    LinkedList<int, Allocator> incoming(Nodes({3, 4}, Allocator(9)));
    destination.append_range(std::move(incoming));
    EXPECT_EQ(destination.get_allocator().identity, 7);
    EXPECT_EQ(std::vector<int>(destination.begin(), destination.end()),
              (std::vector<int>{1, 2, 3, 4}));
    LinkedList<int, Allocator> prefix(Nodes({-1, 0}, Allocator(11)));
    destination.prepend_range(std::move(prefix));
    EXPECT_EQ(destination.get_allocator().identity, 7);
    EXPECT_EQ(std::vector<int>(destination.begin(), destination.end()),
              (std::vector<int>{-1, 0, 1, 2, 3, 4}));
}

TEST(ListContract, NontrivialAppendConstructorsObserveOrderedDestinationGrowth) {
    struct observed_value {
        observed_value(int value, std::function<std::size_t()> const& size)
            : value(value),
              size(&size) {}
        observed_value(observed_value const& other)
            : value(other.value + static_cast<int>((*other.size)())),
              size(other.size) {}
        observed_value(observed_value&&) noexcept = default;
        observed_value& operator=(observed_value const&) = default;
        observed_value& operator=(observed_value&&) = default;
        int value;
        std::function<std::size_t()> const* size;
    };

    List<observed_value> destination;
    std::function<std::size_t()> size = [&] { return destination.size(); };
    std::array<observed_value, 3> source{observed_value(10, size), observed_value(20, size),
                                         observed_value(30, size)};
    destination.append_range(source);
    ASSERT_EQ(destination.size(), 3u);
    EXPECT_EQ(destination[0].value, 10);
    EXPECT_EQ(destination[1].value, 21);
    EXPECT_EQ(destination[2].value, 32);
    EXPECT_EQ(source[0].value, 10);
    EXPECT_EQ(source[1].value, 20);
    EXPECT_EQ(source[2].value, 30);
}
