import std;
import star.array;
import star.format;
import star.multi_array;
import star.rect;
import star.sector_array_2d;
import star.thread;
import star.tile_sector_array;
import star.vector;
import star.worker_pool;

#include "gtest/gtest.h"

using namespace Star;

namespace {

using VisitGrid = SectorArray2D<int, 2>;

template <typename Grid, typename Function>
concept visits_columns = requires(Grid& grid, Function&& function) {
    grid.eval_columns(0, 0, 1, 1, std::forward<Function>(function));
};

using WriteColumn =
    decltype([](std::size_t, std::size_t, std::optional<std::span<int>>,
                std::size_t) -> std::expected<bool, StarException> { return true; });
static_assert(visits_columns<VisitGrid, WriteColumn> &&
              !visits_columns<VisitGrid const, WriteColumn>);
static_assert(!visits_columns<VisitGrid, decltype([](auto...) { return true; })>);

struct ReadColumns {
    ReadColumns() = default;
    ReadColumns(ReadColumns const&) = delete;
    std::vector<std::array<int, 3>> visits;

    std::expected<bool, StarException> operator()(std::size_t x, std::size_t y,
                                                  std::optional<std::span<int const>> column,
                                                  std::size_t count) & {
        visits.push_back({int(x), int(y), column ? int(count) : -int(count)});
        if (column) {
            EXPECT_EQ(column->size(), count);
            for (std::size_t i = 0; i < column->size(); ++i)
                EXPECT_EQ((*column)[i], int(x * 10 + y + i));
        }
        return true;
    }
};

TEST(TileSectorArrayTest, SectorTraversal) {
    VisitGrid grid(2, 2);
    grid.load_sector({0, 0}, std::make_unique<VisitGrid::Array>());
    grid.load_sector({1, 1}, std::make_unique<VisitGrid::Array>());
    std::vector<int> visited;
    auto filled = grid.eval(
        0, 1, 4, 3,
        [&](std::size_t x, std::size_t y, auto element) {
            int value = int(x * 10 + y);
            if (element)
                element->get() = value;
            visited.push_back(element ? value : -value);
            return std::expected<bool, StarException>(true);
        },
        true);
    ASSERT_EQ(filled, true);
    EXPECT_EQ(visited, (std::vector<int>{1, 11, -2, -3, -12, -13, -21, -31, 22, 23, 32, 33}));

    auto const& reader = grid;
    ReadColumns columns;
    ASSERT_EQ(reader.eval_columns(1, 1, 3, 3, std::move(columns), true), true);
    EXPECT_EQ(columns.visits, (std::vector<std::array<int, 3>>{{1, 1, 1},
                                                               {1, 2, -2},
                                                               {2, 1, -1},
                                                               {3, 1, -1},
                                                               {2, 2, 2},
                                                               {3, 2, 2}}));
    columns.visits.clear();
    constexpr auto LIMIT = std::numeric_limits<std::size_t>::max();
    EXPECT_EQ(reader.eval_columns(LIMIT, LIMIT, LIMIT, 0, columns, true), true);
    EXPECT_FALSE(reader.eval_columns(0, 1, 4, LIMIT, columns, true));
    EXPECT_TRUE(columns.visits.empty());

    ASSERT_EQ(grid.eval_columns(0, 1, 4, 3,
                                [](std::size_t, std::size_t, auto column, std::size_t) {
                                    for (auto& value : *column)
                                        ++value;
                                    return std::expected<bool, StarException>(true);
                                }),
              true);

    visited.clear();
    auto stopped =
        reader.eval(0, 1, 4, 3,
                    [&](std::size_t, std::size_t,
                        std::optional<std::reference_wrapper<int const>> element)
                        -> std::expected<bool, StarException> {
                        if (!element)
                            return std::unexpected(StarException("Unexpected unloaded cell"));
                        visited.push_back(element->get());
                        return element->get() != 24;
                    });
    EXPECT_EQ(stopped, false);
    EXPECT_EQ(visited, (std::vector<int>{2, 12, 23, 24}));
}

TEST(TileSectorArrayTest, SectorParallelDrain) {
    VisitGrid const grid(4, 1);
    WorkerPool workers("sector-drain");
    ASSERT_TRUE(workers.start(2));
    ASSERT_EQ(grid.eval_columns_parallel(
                  workers, 0, 0, 1, 1,
                  [&](std::size_t, std::size_t, std::optional<std::span<int const>>,
                      std::size_t) -> std::expected<bool, StarException> {
                      return workers.is_worker_thread();
                  },
                  true),
              true);

    auto nested =
        workers.add_producer<unsigned>([&]() -> std::expected<unsigned, StarException> {
            unsigned calls = 0;
            auto result = grid.eval_columns_parallel(
                workers, 0, 0, 8, 1,
                [&](std::size_t, std::size_t, std::optional<std::span<int const>>,
                    std::size_t) -> std::expected<bool, StarException> {
                    ++calls;
                    return false;
                },
                true);
            if (!result)
                return std::unexpected(std::move(result.error()));
            return *result ? 0 : calls;
        });
    auto serialStop = nested.get();
    ASSERT_TRUE(serialStop);
    EXPECT_EQ(serialStop->get(), 1u);

    std::array<unsigned, 4> visits{};
    auto stopped = grid.eval_columns_parallel(
        workers, 0, 0, 8, 1,
        [&](std::size_t x, std::size_t, std::optional<std::span<int const>>,
            std::size_t) -> std::expected<bool, StarException> {
            ++visits[x / 2];
            return x != 0;
        },
        true);
    EXPECT_EQ(stopped, false);
    EXPECT_EQ(visits, (std::array<unsigned, 4>{1, 2, 2, 2}));

    // Two workers: strip 1 waits while strip 2 fails and strip 3 enters. The
    // earlier submitted error must win, and the final borrowed strip must drain.
    std::binary_semaphore lastEntered(0);
    std::latch releaseFirst(1);
    std::latch releaseLast(1);
    StarException firstError("first submitted error");
    auto run = std::async(std::launch::async, [&] {
        return grid.eval_columns_parallel(
            workers, 0, 0, 8, 1,
            [&](std::size_t x, std::size_t, std::optional<std::span<int const>>,
                std::size_t) -> std::expected<bool, StarException> {
                if (x == 0)
                    return false;
                if (x == 2) {
                    releaseFirst.wait();
                    return std::unexpected(firstError);
                }
                if (x == 4)
                    return std::unexpected(StarException("later submitted error"));
                if (x == 6) {
                    lastEntered.release();
                    releaseLast.wait();
                }
                return true;
            },
            true);
    });
    bool entered = lastEntered.try_acquire_for(std::chrono::seconds(5));
    EXPECT_TRUE(entered);
    releaseFirst.count_down();
    if (entered) {
        // The other worker can only process this sentinel after strip 1 exits.
        auto sentinel =
            workers.add_work([]() -> std::expected<void, StarException> { return {}; });
        EXPECT_EQ(sentinel.wait(5000), true);
        EXPECT_EQ(run.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
    }
    releaseLast.count_down();
    auto failed = run.get();
    ASSERT_TRUE(workers.finish());
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().what(), firstError.what());
}

template <typename Grid>
concept can_copy_sector = requires(Grid const& grid) { grid.copy_sector({0, 0}); };

template <typename Grid>
concept can_borrow_sector = requires(Grid&& grid) { std::forward<Grid>(grid).sector({0, 0}); };

template <typename Grid>
concept can_borrow_cell = requires(Grid&& grid) { std::forward<Grid>(grid).get(0, 0); };

template <typename Block>
concept can_index_sector = requires(Block&& block) { std::forward<Block>(block)(0, 0); };

struct AssignOnlyTile {
    int value = 0;
    AssignOnlyTile() = default;
    AssignOnlyTile(AssignOnlyTile const&) = delete;
    AssignOnlyTile& operator=(AssignOnlyTile const&) = default;
};

struct CopyOnlyTile {
    int value = 0;
    CopyOnlyTile() = default;
    CopyOnlyTile(CopyOnlyTile const&) = default;
    CopyOnlyTile& operator=(CopyOnlyTile const&) = delete;
};

using IntGrid = SectorArray2D<int, 2>;
using MoveGrid = SectorArray2D<std::unique_ptr<int>, 2>;
using AssignGrid = SectorArray2D<AssignOnlyTile, 2>;
using CopyGrid = SectorArray2D<CopyOnlyTile, 2>;

static_assert(valid_sector_size<1> && !valid_sector_size<0> &&
              !valid_sector_size<std::numeric_limits<std::size_t>::max()>);
static_assert(can_copy_sector<IntGrid> && can_copy_sector<CopyGrid> && !can_copy_sector<MoveGrid> &&
              !can_copy_sector<AssignGrid>);
static_assert(std::constructible_from<AssignGrid::Array, AssignOnlyTile const&> &&
              !std::constructible_from<CopyGrid::Array, CopyOnlyTile const&>);
static_assert(can_borrow_sector<IntGrid&> && can_borrow_sector<IntGrid const&> &&
              !can_borrow_sector<IntGrid> && !can_borrow_sector<IntGrid const>);
static_assert(can_borrow_cell<IntGrid&> && can_borrow_cell<IntGrid const&> &&
              !can_borrow_cell<IntGrid> && !can_borrow_cell<IntGrid const>);
static_assert(can_index_sector<IntGrid::Array&> && can_index_sector<IntGrid::Array const&> &&
              !can_index_sector<IntGrid::Array> && !can_index_sector<IntGrid::Array const>);
static_assert(std::same_as<decltype(std::declval<IntGrid const&>().sector({})),
                           std::optional<std::reference_wrapper<IntGrid::Array const>>>);
static_assert(std::same_as<decltype(std::declval<IntGrid const&>().get(0, 0)),
                           std::optional<std::reference_wrapper<int const>>>);

TEST(TileSectorArrayTest, SectorRanges) {
    IntGrid grid(3, 2);
    EXPECT_EQ(grid.width(), 6u);
    EXPECT_EQ(grid.height(), 4u);
    auto clippedEdges = grid.sector_range(1, 1, 5, 2);
    ASSERT_TRUE(clippedEdges);
    EXPECT_EQ(clippedEdges->min, Vec2S(0, 0));
    EXPECT_EQ(clippedEdges->max, Vec2S(3, 2));
    auto exact = grid.sector_range(2, 0, 2, 2);
    ASSERT_TRUE(exact);
    EXPECT_EQ(exact->min, Vec2S(1, 0));
    EXPECT_EQ(exact->max, Vec2S(2, 1));

    constexpr auto LIMIT = std::numeric_limits<std::size_t>::max();
    for (auto empty : {grid.sector_range(1, 1, 0, 2), grid.sector_range(1, 1, 3, 0),
                       grid.sector_range(LIMIT, LIMIT, LIMIT, 0)}) {
        ASSERT_TRUE(empty);
        EXPECT_EQ(empty->min, empty->max);
    }
    for (auto invalid :
         {grid.sector_range(5, 3, 2, 1), grid.sector_range(0, 4, 1, 1),
          grid.sector_range(1, 1, LIMIT, 1), grid.sector_range(LIMIT, LIMIT, 2, 2)}) {
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<OutOfRangeException>());
    }
}

TEST(TileSectorArrayTest, SectorOwnership) {
    IntGrid grid(3, 2);
    auto block = std::make_unique<IntGrid::Array>();
    EXPECT_EQ(block->elements, (std::array<int, 4>{}));
    (*block)(1, 0) = 7;
    EXPECT_EQ(block->elements, (std::array<int, 4>{0, 0, 7, 0}));
    grid.load_sector({1, 0}, std::move(block));
    auto copy = std::as_const(grid).copy_sector({1, 0});
    ASSERT_TRUE(copy);
    auto cell = grid.get(3, 0);
    ASSERT_TRUE(cell);
    cell->get() = 9;
    EXPECT_EQ((*copy)(1, 0), 7);
    EXPECT_FALSE(grid.get(6, 0));
    EXPECT_FALSE(grid.sector({3, 0}));
    EXPECT_FALSE(grid.is_sector_loaded({3, 0}));
    EXPECT_FALSE(grid.copy_sector({0, 0}));

    grid.load_sector({1, 0}, std::make_unique<IntGrid::Array>(13));
    EXPECT_EQ(grid.loaded_sector_count(), 1u);
    ASSERT_TRUE(grid.get(3, 0));
    EXPECT_EQ(grid.get(3, 0)->get(), 13);
    grid.load_sector({0, 1}, std::make_unique<IntGrid::Array>(21));
    auto snapshot = grid.loaded_sectors();
    ASSERT_EQ(snapshot.size(), 2u);
    EXPECT_EQ(std::ranges::count(snapshot, Vec2S(1, 0)), 1);
    EXPECT_EQ(std::ranges::count(snapshot, Vec2S(0, 1)), 1);
    for (auto const& id : snapshot) {
        ASSERT_TRUE(grid.is_sector_loaded(id));
        auto taken = grid.take_sector(id);
        ASSERT_TRUE(taken);
        EXPECT_EQ((*taken)(0, 0), id[0] ? 13 : 21);
        EXPECT_FALSE(grid.is_sector_loaded(id));
        EXPECT_FALSE(grid.take_sector(id));
    }
    EXPECT_EQ(grid.loaded_sector_count(), 0u);
    grid.load_sector({0, 0}, std::move(copy));
    grid.load_sector({0, 0}, {});
    EXPECT_FALSE(grid.is_sector_loaded({0, 0}));
    EXPECT_TRUE(grid.loaded_sectors().empty());
    grid.load_sector({0, 0}, std::make_unique<IntGrid::Array>());
    grid.discard_sector({0, 0});
    EXPECT_TRUE(grid.loaded_sectors().empty());
    grid.load_sector({1, 1}, std::make_unique<IntGrid::Array>());
    grid.init(2, 2);
    EXPECT_FALSE(grid.is_sector_loaded({1, 1}));
    EXPECT_TRUE(grid.loaded_sectors().empty());
}

TEST(SectorArrayPages, PartialPagesSurviveMovesAndLastSectorRemoval) {
    IntGrid grid(19, 17);
    Vec2S const edge{18, 16}, sibling{17, 16}, far{18, 0};
    grid.load_sector(edge, std::make_unique<IntGrid::Array>(11));
    grid.load_sector(edge, std::make_unique<IntGrid::Array>(13));
    grid.load_sector(sibling, std::make_unique<IntGrid::Array>(17));
    grid.load_sector(far, std::make_unique<IntGrid::Array>(7));
    auto borrow = grid.get(37, 33);
    ASSERT_TRUE(borrow);
    IntGrid moved(std::move(grid));
    EXPECT_FALSE(grid.sector_valid(edge));
    IntGrid destination(1, 1);
    destination.load_sector({0, 0}, std::make_unique<IntGrid::Array>(23));
    destination = std::move(moved);
    EXPECT_EQ(moved.loaded_sector_count(), 0u);
    EXPECT_FALSE(moved.get(37, 33));
    EXPECT_EQ(destination.loaded_sector_count(), 3u);
    EXPECT_FALSE(destination.is_sector_loaded({0, 0}));
    EXPECT_FALSE(destination.sector_valid({19, 16}));
    EXPECT_FALSE(destination.sector_valid({18, 17}));
    destination.discard_sector(sibling);
    auto first = destination.take_sector(far);
    ASSERT_TRUE(first);
    EXPECT_EQ((*first)(0, 0), 7);
    borrow->get() = 29;
    auto last = destination.take_sector(edge);
    ASSERT_TRUE(last);
    EXPECT_EQ((*last)(1, 1), 29);
    EXPECT_TRUE(destination.loaded_sectors().empty());
    destination.load_sector(sibling, std::move(last));
    EXPECT_FALSE(destination.sector(edge));
    auto restored = destination.get(35, 33);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored->get(), 29);
}

TEST(SectorArrayPages, VisitsClippedColumnsAcrossAbsentPages) {
    IntGrid grid(19, 17);
    grid.load_sector({18, 0}, std::make_unique<IntGrid::Array>(7));
    grid.load_sector({18, 16}, std::make_unique<IntGrid::Array>(13));
    using Sample = std::array<int, 3>;  // Starting row, clipped length, value (0 if absent).
    std::vector<Sample> visits;
    auto visit = [&](std::size_t x, std::size_t y, std::optional<std::span<int const>> column,
                     std::size_t count) -> std::expected<bool, StarException> {
        EXPECT_EQ(x, 37u);
        if (column)
            EXPECT_EQ(column->size(), count);
        visits.push_back({int(y), int(count), column ? column->front() : 0});
        return true;
    };
    auto const& reader = grid;
    ASSERT_EQ(reader.eval_columns(37, 1, 1, 32, visit), true);
    EXPECT_EQ(visits, (std::vector<Sample>{{1, 1, 7}, {32, 1, 13}}));
    visits.clear();
    ASSERT_EQ(reader.eval_columns(37, 1, 1, 32, visit, true), true);
    std::vector<Sample> expected{{1, 1, 7}};
    for (int y = 2; y < 32; y += 2)
        expected.push_back({y, 2, 0});
    expected.push_back({32, 1, 13});
    EXPECT_EQ(visits, expected);
}

TEST(TileSectorArrayTest, SectorElementContracts) {
    AssignOnlyTile fill;
    fill.value = 17;
    AssignGrid::Array filled(fill);
    for (auto const& tile : filled.elements)
        EXPECT_EQ(tile.value, 17);

    CopyGrid copyGrid(1, 1);
    auto copyable = std::make_unique<CopyGrid::Array>();
    (*copyable)(1, 1).value = 31;
    copyGrid.load_sector({0, 0}, std::move(copyable));
    auto copy = std::as_const(copyGrid).copy_sector({0, 0});
    ASSERT_TRUE(copy);
    EXPECT_EQ((*copy)(1, 1).value, 31);

    MoveGrid moveGrid(1, 1);
    auto movable = std::make_unique<MoveGrid::Array>();
    (*movable)(1, 0) = std::make_unique<int>(47);
    moveGrid.load_sector({0, 0}, std::move(movable));
    auto taken = moveGrid.take_sector({0, 0});
    ASSERT_TRUE(taken);
    ASSERT_TRUE((*taken)(1, 0));
    EXPECT_EQ(*(*taken)(1, 0), 47);
}

}  // namespace
