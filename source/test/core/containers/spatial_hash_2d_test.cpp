#include "gtest/gtest.h"

import std;
import star.format;
import star.list;
import star.rect;
import star.spatial_hash_2d;
import star.vector;

using namespace Star;

namespace {

using Grid = SpatialHash2D<int, float, int>;

struct Payload {
    explicit Payload(int id) : id(id) {}
    Payload(Payload&&) = default;
    Payload& operator=(Payload&&) = default;
    int id;
};

using PayloadGrid = SpatialHash2D<int, float, Payload>;

struct PayloadVisitor {
    PayloadVisitor() = default;
    PayloadVisitor(PayloadVisitor&&) = default;
    void operator()(Payload const& payload) & {
        sum += payload.id;
    }
    int sum = 0;
};

template <typename T>
concept copies_query_values =
    requires(T const& grid, typename T::Rect const& rect) { grid.query_values(rect); };

template <typename T>
concept borrows_temporary = requires(T&& grid) { std::move(grid).find_ref(1); };

static_assert(!std::is_copy_constructible_v<Grid> && !std::is_copy_assignable_v<Grid>);
static_assert(std::is_move_constructible_v<PayloadGrid>);
static_assert(copies_query_values<Grid> && !copies_query_values<PayloadGrid>);
static_assert(!borrows_temporary<Grid> && !borrows_temporary<Grid const>);
static_assert(spatial_predicate<decltype([](Payload const&) { return true; }), Payload>);
static_assert(!spatial_predicate<PayloadVisitor, Payload>);
static_assert(!spatial_predicate<decltype([](int) { return 1; }), int>);

TEST(SpatialHash2DTest, ClosedRectanglesMatchBruteForceAcrossSectorEdges) {
    auto grid = Grid::create(4);
    ASSERT_TRUE(grid);
    std::vector<std::vector<RectF>> const boxes{{{-8, -8, -4, -4}},
                                                {{-4, -4, 0, 0}},
                                                {{0, 0, 4, 4}},
                                                {{4, 4, 4, 4}},
                                                {{-4, -8, -4, 8}},
                                                {{-8, 0, 8, 0}},
                                                {{-8.5f, -0.5f, -8.25f, 0.5f}},
                                                {{-8, -2, -7, 2}, {7, -2, 8, 2}, {-8, -2, -7, 2}},
                                                {RectF::null()},
                                                {}};
    for (int id = 0; id < static_cast<int>(boxes.size()); ++id)
        ASSERT_TRUE(grid->set(id, boxes[id], id));
    ASSERT_EQ(grid->size(), boxes.size());

    for (float size : {4.f, 1.f, 2.5f}) {
        ASSERT_TRUE(grid->set_sector_size(size));
        for (float x : {-8.5f, -8.f, -4.25f, -4.f, -0.125f, 0.f, 3.99f, 4.f, 8.f}) {
            for (float y : {-8.f, -4.f, -0.25f, 0.f, 4.f, 8.f}) {
                SCOPED_TRACE(Star::format("size {} x {} y {}", size, x, y));
                for (RectF const& probe : {RectF(x, y, x, y), RectF(x, y, x, y + 4),
                                           RectF(x, y, x + 4, y), RectF(x, y, x + 1, y + 1)}) {
                    std::array queries{probe, RectF::null(), probe};
                    std::vector<int> expected;
                    for (int id = 0; id < static_cast<int>(boxes.size()); ++id)
                        if (std::ranges::any_of(boxes[id], [&](RectF const& stored) {
                                return !stored.is_null() && stored.intersects(probe);
                            }))
                            expected.push_back(id);
                    auto actual = grid->query_values(queries);
                    ASSERT_TRUE(actual) << actual.error().what();
                    std::ranges::sort(*actual);
                    EXPECT_TRUE(std::ranges::equal(*actual, expected));
                }
            }
        }
    }
    auto both = grid->query_values(std::array{RectF(-8, -2, -7, 2), RectF(7, -2, 8, 2)});
    ASSERT_TRUE(both);
    EXPECT_EQ(std::ranges::count(*both, 7), 1);
}

TEST(SpatialHash2DTest, RepeatedCoverageChangesMatchBruteForceAndPreserveSharedBuckets) {
    auto grid = SpatialHash2D<int, int, int>::create(1);
    ASSERT_TRUE(grid);
    RectI const fixed(-3, -3, 2, 2);
    ASSERT_TRUE(grid->set(1, fixed, 1));
    ASSERT_TRUE(grid->set(2, fixed, 2));

    auto check = [&](std::vector<RectI> const& moving) {
        for (int x = -7; x <= 6; ++x) {
            for (int y = -6; y <= 6; ++y) {
                SCOPED_TRACE(Star::format("point {}, {}", x, y));
                RectI point(x, y, x, y);
                std::vector<int> expected;
                if (fixed.intersects(point))
                    expected.push_back(1);
                if (std::ranges::any_of(moving,
                                        [&](RectI const& r) { return r.intersects(point); }))
                    expected.push_back(2);
                auto hits = grid->query_values(point);
                ASSERT_TRUE(hits) << hits.error().what();
                std::ranges::sort(*hits);
                EXPECT_TRUE(std::ranges::equal(*hits, expected));
            }
        }
    };
    std::vector<std::vector<RectI>> const steps{{{-5, -4, 1, 1}},
                                                {{-4, -3, 2, 2}},
                                                {{-3, -2, 3, 3}},
                                                {{-2, -1, 2, 2}},
                                                {{-5, -4, 4,
                                                  4}},  // Shrink then expand on all four sides.
                                                {{4, -2, 5, 2}},
                                                {{5, 2, 6, 3}},
                                                {{-7, -6, -5, -5}},  // Edge, corner, disjoint.
                                                {{-5, -3, -3, 0}, {1, 1, 4, 3}},
                                                {{2, 0, 5, 2}, {-4, -2, -2, 1}, {-4, -2, -2, 1}},
                                                {{-5, -3, -3, 0}, {-4, -2, -2, 1}},
                                                {{-3, -2, 2, 2}}};
    for (auto const& step : steps) {
        SCOPED_TRACE(
            Star::format("first bounds {}, {}", step.front().x_min(), step.front().y_min()));
        ASSERT_TRUE(grid->set(2, step));
        check(step);
    }
    EXPECT_EQ(grid->remove(2), std::optional<int>(2));
    check({});
}

TEST(SpatialHash2DTest, ClosedRangeUpdatesAtSectorCoordinateLimits) {
    auto grid = SpatialHash2D<int, int, int>::create(1);
    ASSERT_TRUE(grid);
    constexpr int LOW = std::numeric_limits<int>::min(), HIGH = std::numeric_limits<int>::max();
    for (auto const& bounds :
         {RectI(LOW, HIGH - 3, LOW + 3, HIGH), RectI(LOW, HIGH - 2, LOW + 2, HIGH),
          RectI(LOW + 2, HIGH - 3, LOW + 3, HIGH - 1), RectI(HIGH - 2, LOW, HIGH, LOW + 2),
          RectI(HIGH, LOW, HIGH, LOW), RectI(HIGH - 3, LOW, HIGH, LOW + 3)}) {
        ASSERT_TRUE(grid->set(0, bounds, 0));
        // Probe each bucket directly, never forming an end coordinate beyond HIGH.
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                for (Vec2I point : {Vec2I(LOW + i, HIGH - j), Vec2I(HIGH - i, LOW + j)}) {
                    auto hits = grid->query_values(RectI(point, point));
                    ASSERT_TRUE(hits) << hits.error().what();
                    EXPECT_EQ(hits->size(), bounds.contains(point) ? 1u : 0u);
                }
            }
        }
    }
}

TEST(SpatialHash2DTest, InvalidGeometryAndReindexLeaveBothIndexesAndValueIntact) {
    using NarrowGrid = SpatialHash2D<int, float, int, std::int8_t>;
    auto runtimeFloat = [](std::uint32_t bits) {
        volatile std::uint32_t input = bits;
        return std::bit_cast<float>(static_cast<std::uint32_t>(input));
    };
    for (auto bits : {0u, 0x80000000u, 0xbf800000u, 0x7fc00001u, 0x7f800000u, 0xff800000u}) {
        SCOPED_TRACE(Star::format("create sector size bits {:08x}", bits));
        EXPECT_FALSE(NarrowGrid::create(runtimeFloat(bits)));
    }
    auto grid = NarrowGrid::create(2);
    ASSERT_TRUE(grid);
    RectF const original(200, 2, 202, 4);
    ASSERT_TRUE(grid->set(1, original, 11));
    auto unchanged = [&] {
        ASSERT_EQ(grid->size(), 1u);
        auto hits = grid->query_values(original);
        ASSERT_TRUE(hits) << hits.error().what();
        ASSERT_EQ(hits->size(), 1u);
        EXPECT_EQ((*hits)[0], 11);
        auto miss = grid->query_values(RectF(0, 0, 0, 0));
        ASSERT_TRUE(miss);
        EXPECT_TRUE(miss->empty());
        auto const& stored = grid->entries().begin()->second.rects;
        ASSERT_EQ(stored.size(), 1u);
        EXPECT_EQ(stored[0], original);
    };
    auto const nan = runtimeFloat(0x7fc00001u);
    auto const inf = runtimeFloat(0x7f800000u);
    auto const negInf = runtimeFloat(0xff800000u);
    for (auto bad : {RectF(1, 0, 0, 0), RectF(0, 1, 1, 0), RectF(nan, 0, 1, 1), RectF(0, 0, inf, 1),
                     RectF(0, negInf, 1, 1), RectF(0, 0, 1, nan), RectF(256, 0, 256, 0),
                     RectF(-257, 0, -257, 0)}) {
        SCOPED_TRACE(Star::format("rect endpoint bits {:08x} {:08x} {:08x} {:08x}",
                                  std::bit_cast<std::uint32_t>(bad.x_min()),
                                  std::bit_cast<std::uint32_t>(bad.y_min()),
                                  std::bit_cast<std::uint32_t>(bad.x_max()),
                                  std::bit_cast<std::uint32_t>(bad.y_max())));
        std::array rects{RectF(0, 0, 0, 0), bad};
        EXPECT_FALSE(grid->set(1, rects));
        EXPECT_FALSE(grid->set(1, rects, 99));
        EXPECT_FALSE(grid->set(2, rects, 22));
        int calls = 0;
        EXPECT_FALSE(grid->for_each(std::array{original, bad}, [&](int) { ++calls; }));
        EXPECT_FALSE(grid->any_of(std::array{original, bad}, [&](int) {
            ++calls;
            return true;
        }));
        EXPECT_EQ(calls, 0);
        unchanged();
    }
    for (auto bits : {0u, 0xc0000000u, 0x7fc00001u, 0x7f800000u, 0xff800000u, 0x3f800000u}) {
        SCOPED_TRACE(Star::format("reindex sector size bits {:08x}", bits));
        EXPECT_FALSE(grid->set_sector_size(runtimeFloat(bits)));
        unchanged();
    }
    EXPECT_FALSE(grid->set(9, Vec2F(0, 0)));
    ASSERT_TRUE(grid->set(1, grid->entries().begin()->second.rects));
    unchanged();
    std::array moved{RectF(-8, -4, -4, 0), RectF(4, 0, 8, 4)};
    ASSERT_TRUE(grid->set(1, moved));
    // Force a real change from a subrange of the very storage being replaced.
    auto const& rects = grid->entries().begin()->second.rects;
    ASSERT_TRUE(grid->set(1, std::ranges::subrange(rects.begin() + 1, rects.end()), 22));
    auto hit = grid->query_values(moved[1]);
    ASSERT_TRUE(hit);
    ASSERT_EQ(hit->size(), 1u);
    EXPECT_EQ((*hit)[0], 22);
    auto miss = grid->query_values(moved[0]);
    ASSERT_TRUE(miss);
    EXPECT_TRUE(miss->empty());
}

TEST(SpatialHash2DTest, IntegerLimitsHugeSparseQueriesAndOversizedEntryTransitions) {
    using IntegerGrid = SpatialHash2D<int, int, int>;
    auto grid = IntegerGrid::create(1);
    ASSERT_TRUE(grid);
    constexpr int LOW = std::numeric_limits<int>::min(), HIGH = std::numeric_limits<int>::max();
    RectI const all(LOW, LOW, HIGH, HIGH);
    ASSERT_TRUE(grid->set(1, Vec2I(LOW, HIGH), 1));
    ASSERT_TRUE(grid->set(2, Vec2I(HIGH, LOW), 2));
    ASSERT_TRUE(grid->set(3, all, 3));
    auto check = [&](RectI query, std::initializer_list<int> expected) {
        auto hits = grid->query_values(query);
        ASSERT_TRUE(hits) << hits.error().what();
        std::ranges::sort(*hits);
        EXPECT_TRUE(std::ranges::equal(*hits, expected));
    };
    check(all, {1, 2, 3});
    check(RectI(LOW, HIGH, LOW, HIGH), {1, 3});
    check(RectI(HIGH, LOW, HIGH, LOW), {2, 3});
    check(RectI(-1, -1, 1, 1), {3});
    ASSERT_TRUE(grid->set_sector_size(HIGH));
    check(RectI(HIGH, LOW, HIGH, LOW), {2, 3});
    ASSERT_TRUE(grid->set_sector_size(1));
    ASSERT_TRUE(grid->set(3, Vec2I(0, 0)));
    check(RectI(LOW, HIGH, LOW, HIGH), {1});
    check(RectI(0, 0, 0, 0), {3});
    ASSERT_TRUE(grid->set(3, all));
    EXPECT_EQ(grid->remove(3), std::optional<int>(3));
    check(all, {1, 2});
}

TEST(SpatialHash2DTest, FloatingSectorConversionChecksExclusiveUpperLimit) {
    auto grid = Grid::create(1);
    ASSERT_TRUE(grid);
    // INT_MAX rounds up to 2^31 as a float. Comparing with float(INT_MAX)
    // would accept that invalid sector and then cast it to a signed int.
    constexpr float LIMIT = 0x1p31f;
    constexpr float LAST = 0x1.fffffep30f;
    ASSERT_TRUE(grid->set(1, Vec2F(LAST, -LIMIT), 1));
    EXPECT_FALSE(grid->set(2, Vec2F(LIMIT, 0), 2));
    EXPECT_FALSE(grid->set(2, Vec2F(0, -0x1.000002p31f), 2));
    EXPECT_FALSE(grid->set_sector_size(std::numeric_limits<float>::min()));
    auto lastHit = grid->query_values(RectF(LAST, -LIMIT, LAST, -LIMIT));
    ASSERT_TRUE(lastHit);
    ASSERT_EQ(lastHit->size(), 1u);
    EXPECT_EQ((*lastHit)[0], 1);
}

TEST(SpatialHash2DTest, MoveOnlyPayloadAndLvalueVisitorSurviveOwnerTransfer) {
    auto created = PayloadGrid::create(2);
    ASSERT_TRUE(created);
    RectF box(0, 0, 2, 2);
    ASSERT_TRUE(created->set(1, box, Payload(3)));
    ASSERT_TRUE(created->set(2, box, Payload(5)));
    PayloadGrid grid(std::move(*created));
    PayloadVisitor visitor;
    ASSERT_TRUE(grid.for_each(box, visitor));
    EXPECT_EQ(visitor.sum, 8);
    auto removed = grid.remove(2);
    ASSERT_TRUE(removed);
    EXPECT_EQ(removed->id, 5);
    ASSERT_TRUE(grid.for_each(box, visitor));
    EXPECT_EQ(visitor.sum, 11);
}

TEST(SpatialHash2DTest, NegativeCellMotionPublishesExactBoundsAndCrossesClosedEdge) {
    PayloadGrid grid(std::integral_constant<int, 16>{});
    auto probe = [&](float x) {
        PayloadVisitor hits;
        EXPECT_TRUE(grid.for_each(RectF(x, 1, x, 1), hits));
        return hits.sum;
    };
    ASSERT_TRUE(grid.set(7, RectF(-15, 0, -12, 2), Payload(1)));
    ASSERT_TRUE(grid.set(7, RectF(-8, 0, -1, 2)));
    EXPECT_EQ(probe(-14), 0);
    EXPECT_EQ(probe(-1), 1);
    EXPECT_FALSE(grid.set(7, RectF(-1, 0, -8, 2)));
    EXPECT_EQ(probe(-8), 1);
    ASSERT_TRUE(grid.set(7, RectF(-8, 0, 0, 2)));
    EXPECT_EQ(probe(0), 1);
    ASSERT_TRUE(grid.set(7, RectF(15, 0, 16, 2)));
    EXPECT_EQ(probe(0), 0);
    EXPECT_EQ(probe(16), 1);
}

TEST(SpatialHash2DTest, BoundsEditsRetainTheirOwnerAndReindexAfterGrowth) {
    PayloadGrid first(std::integral_constant<int, 2>{});
    PayloadGrid second(std::integral_constant<int, 4>{});
    RectF const original(0, 0, 1, 1);
    ASSERT_TRUE(first.set(7, original, Payload(1)));
    ASSERT_TRUE(second.set(7, original, Payload(2)));
    std::vector<PayloadGrid::BoundsEdit> edits;
    for (auto grid : {std::ref(first), std::ref(second)})
        grid.get().for_each_bounds_edit([&](auto edit) { edits.push_back(edit); });
    ASSERT_EQ(edits.size(), 2u);
    std::swap(edits[0], edits[1]);
    for (int i = 8; i < 128; ++i)
        ASSERT_TRUE(first.set(i, Vec2F(i, 100), Payload(i)));
    ASSERT_TRUE(first.set_sector_size(3));

    RectF const left(-12, -1, -9, 1), right(9, -1, 12, 1);
    ASSERT_TRUE(edits[1].set(std::array{left, right}));
    EXPECT_FALSE(edits[1].set(std::array{original, RectF(1, 0, 0, 0)}));
    ASSERT_TRUE(edits[0].set(Vec2F(12, 0)));
    auto probe = [](PayloadGrid const& grid, float x) {
        PayloadVisitor hits;
        EXPECT_TRUE(grid.for_each(RectF(x, 0, x, 0), hits));
        return hits.sum;
    };
    EXPECT_EQ(probe(first, 0), 0);
    EXPECT_EQ(probe(first, -9), 1);
    EXPECT_EQ(probe(first, 12), 1);
    EXPECT_EQ(probe(second, 0), 0);
    EXPECT_EQ(probe(second, -9), 0);
    EXPECT_EQ(probe(second, 12), 2);
}

TEST(SpatialHash2DTest, SnapshotMembershipSurvivesNestedMutationsAndFirstVisitorError) {
    auto grid = Grid::create(2);
    ASSERT_TRUE(grid);
    RectF const here(0, 0, 4, 4), away(20, 20, 22, 22);
    for (int id : {1, 2, 3})
        ASSERT_TRUE(grid->set(id, here, id));
    std::vector<std::reference_wrapper<Grid::Entry const>> identities;
    for (auto const& item : grid->entries())
        identities.emplace_back(item.second);
    std::ranges::sort(identities, std::less{},
                      [](auto entry) { return std::addressof(entry.get()); });
    std::vector<int> expectedOrder;
    for (auto entry : identities)
        expectedOrder.push_back(entry.get().value);
    std::vector<int> singleCellOrder;
    ASSERT_TRUE(grid->for_each(RectF(0, 0, 0, 0), [&](int id) { singleCellOrder.push_back(id); }));
    EXPECT_EQ(singleCellOrder, expectedOrder);
    std::vector<int> outer;
    auto walked =
        grid->for_each(std::array{here, here}, [&](int id) -> std::expected<void, StarException> {
            outer.push_back(id);
            if (outer.size() == 1) {
                for (int key : {1, 2, 3}) {
                    auto moved = grid->set(key, away);
                    if (!moved)
                        return moved;
                }
                auto added = grid->set(4, here, 4);
                if (!added)
                    return added;
                auto resized = grid->set_sector_size(1);
                if (!resized)
                    return resized;
                std::vector<int> inner;
                auto nested = grid->for_each(here, [&](int value) { inner.push_back(value); });
                if (!nested)
                    return nested;
                EXPECT_EQ(inner, std::vector<int>{4});
            }
            return {};
        });
    ASSERT_TRUE(walked) << walked.error().what();
    EXPECT_EQ(outer, expectedOrder);
    int calls = 0;
    auto failed = grid->for_each(away, [&](int) -> std::expected<void, StarException> {
        if (++calls == 2)
            return std::unexpected(OutOfRangeException("visitor stopped"));
        return {};
    });
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<OutOfRangeException>());
    EXPECT_EQ(calls, 2);
}

TEST(SpatialHash2DTest, AnyOfStopsInOrderOnTheFirstMatchOrError) {
    auto grid = PayloadGrid::create(2);
    ASSERT_TRUE(grid);
    RectF const here(0, 0, 4, 4), away(20, 20, 22, 22);
    for (int id : {1, 2, 3})
        ASSERT_TRUE(grid->set(id, here, Payload(id)));
    std::vector<int> order;
    ASSERT_TRUE(grid->for_each(here, [&](Payload const& value) { order.push_back(value.id); }));
    ASSERT_EQ(order.size(), 3u);

    // Duplicate query bounds must not duplicate predicate calls.
    std::array probes{here, here};
    std::vector<int> visited;
    auto failed =
        grid->any_of(probes, [&](Payload const& value) -> std::expected<bool, StarException> {
            visited.push_back(value.id);
            if (value.id == order[1])
                return std::unexpected(OutOfRangeException("bad candidate"));
            return value.id == order[2];
        });
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<OutOfRangeException>());
    EXPECT_EQ(visited, (std::vector<int>{order[0], order[1]}));

    // A pending candidate can move and change value without leaving the
    // snapshot. A newly inserted member is visible only to the nested query.
    visited.clear();
    auto matched =
        grid->any_of(probes, [&](Payload const& value) -> std::expected<bool, StarException> {
            visited.push_back(value.id);
            if (value.id == order[0]) {
                auto moved = grid->set(order[1], away, Payload(42));
                if (!moved)
                    return std::unexpected(std::move(moved.error()));
                auto added = grid->set(4, here, Payload(4));
                if (!added)
                    return std::unexpected(std::move(added.error()));
                auto nested =
                    grid->any_of(here, [](Payload const& candidate) { return candidate.id == 4; });
                if (!nested)
                    return std::unexpected(std::move(nested.error()));
                EXPECT_TRUE(*nested);
                return false;
            }
            if (value.id == 42)
                return true;
            return std::unexpected(OutOfRangeException("past first match"));
        });
    ASSERT_TRUE(matched) << matched.error().what();
    EXPECT_TRUE(*matched);
    EXPECT_EQ(visited, (std::vector<int>{order[0], 42}));

    visited.clear();
    auto miss = grid->any_of(away, [&](Payload const& value) {
        visited.push_back(value.id);
        return false;
    });
    ASSERT_TRUE(miss);
    EXPECT_FALSE(*miss);
    EXPECT_EQ(visited, std::vector<int>{42});
}

}  // namespace
