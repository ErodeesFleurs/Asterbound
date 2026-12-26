import std;
import star.algorithm;
import star.array;
import star.collision_block;
import star.collision_generator;
import star.execution;
import star.format;
import star.game_types;
import star.list;
import star.material_types;
import star.multi_array;
import star.poly;
import star.rect;
import star.set;
import star.simulation_batches;
import star.test_collision_blocks;
import star.tile_sector_array;
import star.vector;
import star.worker_pool;
import star.world;
import star.world_geometry;
import star.world_impl;
import star.world_tiles;

#include "gtest/gtest.h"

using namespace Star;

namespace {

TEST(CollisionGenerator, RejectsUnrepresentableHaloBeforeReadingAnyTile) {
    constexpr int LOW = std::numeric_limits<int>::min();
    constexpr int HIGH = std::numeric_limits<int>::max();
    CollisionGenerator generator;
    unsigned reads = 0;
    generator.init([&](int, int) {
        ++reads;
        return CollisionKind::None;
    });

    for (auto const& region :
         {RectI({LOW + 1, 0}, {LOW + 2, 1}), RectI({0, HIGH - 2}, {1, HIGH - 1}),
          RectI({LOW + 2, 0}, {0, 1}), RectI({0, -2}, {1, HIGH - 2})})
        EXPECT_FALSE(generator.get_blocks(region));
    EXPECT_EQ(reads, 0u);

    auto blocks = generator.get_blocks(RectI({LOW + 2, HIGH - 3}, {LOW + 3, HIGH - 2}));
    ASSERT_TRUE(blocks);
    EXPECT_TRUE(blocks->empty());
    EXPECT_EQ(reads, 25u);
}

TEST(CollisionGenerator, AllPlatformNeighborhoodsPreserveDirectedSegmentsAndCapacity) {
    // Legacy directed segment sequences. Bits name the eight neighbors in
    // row-major order from bottom left, skipping the platform at the center.
    // x = rising then falling, R/F = slope followed by its upward extension.
    static constexpr std::string_view SEQUENCES = "-r--ff------ffff-r-r-r-r--------"
                                                  "ffffffff----ffff-r-r-r-r--------"
                                                  "-r--ff------ff---r---r----------"
                                                  "-f--FF------ff---r---r----------"
                                                  "rrrrrrrr----ffff-r-r-r-r--------"
                                                  "-r-rfxfx----ffff-r-r-r-r--------"
                                                  "-R--rR------ff---r---r----------"
                                                  "-R--Fx-x----ff---r---r----------";
    static_assert(SEQUENCES.size() == 256);
    static_assert(CollisionGenerator::MAXIMUM_COLLISIONS_PER_SPACE == 3);
    // The negative x also checks that segment origins are not normalized.
    Vec2I const space(-7, 11);
    unsigned mask = 0;
    CollisionGenerator generator;
    generator.init([&](int x, int y) {
        int dx = x - space[0], dy = y - space[1];
        if (dx < -1 || dx > 1 || dy < -1 || dy > 1)
            return CollisionKind::None;
        int index = (dy + 1) * 3 + dx + 1;
        if (index == 4)
            return CollisionKind::Platform;
        return mask & (1u << (index < 4 ? index : index - 1)) ? CollisionKind::Platform
                                                              : CollisionKind::Block;
    });
    std::size_t largest = 0;
    for (; mask < SEQUENCES.size(); ++mask) {
        SCOPED_TRACE(mask);
        auto blocks = generator.get_blocks(RectI::with_size(space, {1, 1}));
        ASSERT_TRUE(blocks);
        largest = std::max(largest, blocks->size());
        ASSERT_LE(blocks->size(), CollisionGenerator::MAXIMUM_COLLISIONS_PER_SPACE);
        // A non-platform at the upper-left, upper-right or lower-right marching
        // corner contributes exactly one solid polygon, before any segments.
        constexpr unsigned SURROUNDING_CORNERS = (1u << 6) | (1u << 7) | (1u << 4);
        bool hasSolid = (mask & SURROUNDING_CORNERS) != SURROUNDING_CORNERS;
        char sequence = SEQUENCES[mask];
        bool hasSecond = sequence == 'x' || sequence == 'R' || sequence == 'F';
        ASSERT_EQ(blocks->size(), std::size_t(hasSolid + 1 + hasSecond));
        if (hasSolid)
            EXPECT_EQ((*blocks)[0].kind, CollisionKind::Block);
        for (auto const& block : *blocks) {
            EXPECT_EQ(block.space, space);
            EXPECT_EQ(block.polyBounds, block.poly.bounding_box());
        }
        auto checkSegment = [&](std::size_t index, Vec2F start, Vec2F end) {
            auto const& block = (*blocks)[index];
            EXPECT_EQ(block.kind, CollisionKind::Platform);
            ASSERT_EQ(block.poly.sides(), 2u);
            EXPECT_EQ(block.poly.vertices()[0], Vec2F(space) + start);
            EXPECT_EQ(block.poly.vertices()[1], Vec2F(space) + end);
        };
        if (sequence == '-')
            checkSegment(hasSolid, {0, 1}, {1, 1});
        else if (sequence == 'f' || sequence == 'F')
            checkSegment(hasSolid, {1, 0}, {0, 1});
        else
            checkSegment(hasSolid, {0, 0}, {1, 1});
        if (sequence == 'x')
            checkSegment(hasSolid + 1, {1, 0}, {0, 1});
        else if (sequence == 'R')
            checkSegment(hasSolid + 1, {1, 1}, {2, 2});
        else if (sequence == 'F')
            checkSegment(hasSolid + 1, {0, 1}, {-1, 2});
    }
    EXPECT_EQ(largest, CollisionGenerator::MAXIMUM_COLLISIONS_PER_SPACE);
}

TEST(CollisionGenerator, MarchingMasksAndSpecialCornersPreserveOrderedShapes) {
    // Each digit is a half-tile vertex, clockwise from the bottom-left
    // corner; 8 is the center. A space separates the two hollow-corner parts.
    static constexpr std::array<std::string_view, 20> SEQUENCES =
        {"",      "123",  "345",  "1245",   "756",       "123567",   "7346",
         "12467", "017",  "0237", "013457", "02457",     "0156",     "02356",
         "01346", "0246", "5678", "0187",   "0238 0856", "0186 6834"};
    static constexpr std::array<unsigned, 4> SPECIAL_MASKS = {4, 8, 13, 14};
    std::array<Vec2I, 4> const corners = {Vec2I(0, 1), Vec2I(1, 1), Vec2I(1, 0), Vec2I(0, 0)};
    std::array<CollisionKind, 4> const kinds = {CollisionKind::Slippery, CollisionKind::Dynamic,
                                                CollisionKind::Block, CollisionKind::Dynamic};
    std::array<Vec2F, 9> const offsets = {Vec2F(.5f, .5f),  Vec2F(.5f, 1),     Vec2F(.5f, 1.5f),
                                          Vec2F(1, 1.5f),   Vec2F(1.5f, 1.5f), Vec2F(1.5f, 1),
                                          Vec2F(1.5f, .5f), Vec2F(1, .5f),     Vec2F(1, 1)};
    Vec2I const space(5, -7);
    for (unsigned shape = 0; shape < SEQUENCES.size(); ++shape) {
        SCOPED_TRACE(shape);
        unsigned mask = shape < 16 ? shape : SPECIAL_MASKS[shape - 16];
        CollisionKind expectedKind = CollisionKind::None;
        for (unsigned i = 0; i < corners.size(); ++i)
            if (mask & (1u << i))
                expectedKind = std::max(expectedKind, kinds[i]);
        CollisionGenerator generator;
        generator.init([&](int x, int y) {
            auto delta = Vec2I(x, y) - space;
            for (unsigned i = 0; i < corners.size(); ++i)
                if (delta == corners[i])
                    return (mask & (1u << i)) ? kinds[i] : CollisionKind::None;
            if ((shape == 16 && delta == Vec2I(2, 0)) || (shape == 17 && delta == Vec2I(-1, 0)) ||
                (shape == 18 && (delta == Vec2I(0, 2) || delta == Vec2I(2, 0))) ||
                (shape == 19 && (delta == Vec2I(1, 2) || delta == Vec2I(-1, 0))))
                return CollisionKind::Block;
            return CollisionKind::None;
        });
        auto blocks = generator.get_blocks(RectI::with_size(space, {1, 1}));
        ASSERT_TRUE(blocks);
        ASSERT_EQ(blocks->size(), shape == 0 ? 0u : shape >= 18 ? 2u : 1u);
        auto sequence = SEQUENCES[shape];
        for (auto const& block : *blocks) {
            EXPECT_EQ(block.space, space);
            EXPECT_EQ(block.kind, expectedKind);
            EXPECT_EQ(block.polyBounds, block.poly.bounding_box());
            auto end = sequence.find(' ');
            auto vertices = sequence.substr(0, end);
            ASSERT_EQ(block.poly.sides(), vertices.size());
            for (std::size_t i = 0; i < vertices.size(); ++i)
                EXPECT_EQ(block.poly.vertices()[i], Vec2F(space) + offsets[vertices[i] - '0']);
            sequence.remove_prefix(vertices.size() + (end != sequence.npos));
        }
        EXPECT_TRUE(sequence.empty());
    }
}

TEST(CollisionGenerator, ParallelOutputMatchesSerialAndGathersOnlyOnOwner) {
    auto const owner = std::this_thread::get_id();
    ExecutionRuntime runtime("collision parity", 4);
    SimulationBatches batches(runtime);

    auto makeAccessor = [&](std::atomic<std::size_t>& ownerReads,
                            std::atomic<std::size_t>& offOwnerReads) {
        return [&, owner](int x, int y) -> std::expected<CollisionKind, StarException> {
            if (std::this_thread::get_id() == owner)
                ++ownerReads;
            else
                ++offOwnerReads;
            return deterministic_collision_kind(x, y);
        };
    };
    std::atomic<std::size_t> serialOwnerReads{0};
    std::atomic<std::size_t> serialOffOwnerReads{0};
    std::atomic<std::size_t> parallelOwnerReads{0};
    std::atomic<std::size_t> parallelOffOwnerReads{0};
    CollisionGenerator serial;
    serial.init(makeAccessor(serialOwnerReads, serialOffOwnerReads));
    CollisionGenerator parallel;
    parallel.init(makeAccessor(parallelOwnerReads, parallelOffOwnerReads), batches);

    std::array<RectI, 4> const regions = {
        RectI::with_size({-7, 11}, {32, 32}),
        RectI::with_size({0, 0}, {64, 32}),
        RectI::with_size({-1, -1}, {3, 3}),
        RectI::with_size({5, -3}, {33, 17}),
    };
    for (std::size_t index = 0; index < regions.size(); ++index) {
        SCOPED_TRACE(index);
        auto const& region = regions[index];
        auto const reads = static_cast<std::size_t>(region.width() + 4) *
                           static_cast<std::size_t>(region.height() + 4);
        serialOwnerReads = 0;
        serialOffOwnerReads = 0;
        parallelOwnerReads = 0;
        parallelOffOwnerReads = 0;

        auto serialBlocks = serial.get_blocks(region);
        ASSERT_TRUE(serialBlocks) << serialBlocks.error().what();
        EXPECT_EQ(serialOwnerReads.load(), reads);
        EXPECT_EQ(serialOffOwnerReads.load(), 0u);

        auto parallelBlocks = parallel.get_blocks(region);
        ASSERT_TRUE(parallelBlocks) << parallelBlocks.error().what();
        EXPECT_EQ(parallelOwnerReads.load(), reads);
        EXPECT_EQ(parallelOffOwnerReads.load(), 0u);
        expect_same_collision_blocks(*parallelBlocks, *serialBlocks);

        auto repeated = parallel.get_blocks(region);
        ASSERT_TRUE(repeated) << repeated.error().what();
        expect_same_collision_blocks(*repeated, *serialBlocks);
        EXPECT_EQ(parallelOffOwnerReads.load(), 0u);
    }
    ASSERT_TRUE(runtime.finish());
}

static_assert(world_impl::collision_tile_source<ClientTileSectorArray>);
static_assert(world_impl::collision_tile_source<ServerTileSectorArray>);
static_assert(!world_impl::collision_tile_source<TileSectorArray<int, 2>>);

TEST(TileSectorArrayTest, ActorRectangleHonorsPartialSectorsAndMissingRows) {
    ClientTile air;
    air.collision = CollisionKind::None;
    auto tiles = std::make_shared<TileSectorArray<ClientTile, 4>>(Vec2U(6, 3), air);
    tiles->load_default_sector({0, 0});
    tiles->load_default_sector({1, 0});
    CollisionSet const solids{CollisionKind::Block};
    auto hit = [&](RectI region) { return world_impl::rect_tile_collision(tiles, region, solids); };
    tiles->modify_tile({0, 1})->get().collision = CollisionKind::Block;
    tiles->modify_tile({5, 2})->get().collision = CollisionKind::Block;
    EXPECT_EQ(hit({4, 1, 6, 3}), true);
    EXPECT_EQ(hit({4, 1, 6, 2}), false);
    EXPECT_EQ(hit({5, 1, 7, 2}), true);
    EXPECT_EQ(hit({-1, 2, 1, 4}), true);
    EXPECT_EQ(hit({3, -1, 5, 1}), false);
    tiles->unload_sector({1, 0});
    EXPECT_EQ(hit({4, 1, 6, 3}), false);
}

TEST(TileSectorArrayTest, WrappedLineCollisions) {
    WorldGeometry geometry(16, 16);
    ClientTileSectorArray tiles(geometry.size());
    tiles.load_default_sector({0, 0});
    CollisionSet const solids{CollisionKind::Block};
    for (Vec2I position : {Vec2I(0, 4), Vec2I(1, 4), Vec2I(6, 6), Vec2I(5, 6), Vec2I(4, 6),
                           Vec2I(3, 6), Vec2I(5, 7)}) {
        auto tile = tiles.modify_tile(position);
        ASSERT_TRUE(tile);
        tile->get().collision = CollisionKind::Block;
    }

    // Tile lookup wraps at the seam; the returned grid coordinates stay in traversal space.
    Vec2F begin(14.5f, 4.5f), end(2.5f, 4.5f);
    auto hits =
        world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 8, true);
    ASSERT_TRUE(hits);
    EXPECT_EQ(*hits, (List<Vec2I>{{16, 4}, {17, 4}}));
    auto forward = world_impl::line_tile_collision_point(geometry, tiles, begin, end, solids);
    ASSERT_TRUE(forward && *forward);
    EXPECT_EQ((*forward)->second, Vec2I(1, 0));
    EXPECT_FLOAT_EQ((*forward)->first[0], 16.0f - 0.0001f);
    EXPECT_FLOAT_EQ((*forward)->first[1], 4.5f);
    auto reverse = world_impl::line_tile_collision_point(geometry, tiles, end, begin, solids);
    ASSERT_TRUE(reverse && *reverse);
    EXPECT_EQ((*reverse)->second, Vec2I(-1, 0));
    EXPECT_FLOAT_EQ((*reverse)->first[0], 2.0f + 0.0001f);
    EXPECT_FLOAT_EQ((*reverse)->first[1], 4.5f);

    // Only the floored endpoint collides, even though the segment approaches its corner from above.
    EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, {4.5f, 7.5f}, {5, 7}, solids), true);
    EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, {4.5f, 7.5f}, {4.75f, 7.25f},
                                              solids),
              false);

    // Travelling left from x=6 only touches tile 6 at the starting boundary.
    // Filtering before limiting would incorrectly admit tile 3 as a replacement.
    begin = {6, 6.5f};
    end = {2.5f, 6.5f};
    auto candidates =
        world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 3, true);
    ASSERT_TRUE(candidates);
    EXPECT_EQ(*candidates, (List<Vec2I>{{6, 6}, {5, 6}, {4, 6}}));
    auto retained =
        world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 3, false);
    ASSERT_TRUE(retained);
    EXPECT_EQ(*retained, (List<Vec2I>{{5, 6}, {4, 6}}));
    auto glancingOnly =
        world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 1, false);
    ASSERT_TRUE(glancingOnly);
    EXPECT_TRUE(glancingOnly->empty());
    auto noCandidates =
        world_impl::colliding_tiles_along_line(geometry, tiles, begin, end, solids, 0, false);
    ASSERT_TRUE(noCandidates);
    EXPECT_TRUE(noCandidates->empty());
}

TEST(TileSectorArrayTest, RaysRespectSectorEditsAndPartialEdges) {
    constexpr int side = ClientTileSectorArray::SECTOR_SIZE;
    WorldGeometry geometry(3 * side + 2, side + 2);
    ClientTile missing;
    missing.collision = CollisionKind::Block;
    ClientTileSectorArray tiles(geometry.size(), missing);
    CollisionSet const solids{CollisionKind::Block};
    Vec2F const begin(side - 2.5f, 1.5f), end(side + 2.5f, 1.5f);
    auto blocked = [&] {
        return world_impl::line_tile_collision(geometry, tiles, begin, end, solids);
    };
    tiles.load_default_sector({0, 0});
    for (int x = side - 3; x < side; ++x)
        tiles.modify_tile({x, 1})->get().collision = CollisionKind::None;
    EXPECT_EQ(blocked(), true);
    tiles.load_default_sector({1, 0});
    for (int x = side; x <= side + 2; ++x)
        tiles.modify_tile({x, 1})->get().collision = CollisionKind::None;
    EXPECT_EQ(blocked(), false);
    tiles.modify_tile({side, 1})->get().collision = CollisionKind::Block;
    EXPECT_EQ(blocked(), true);
    EXPECT_EQ(world_impl::line_tile_collision_excluding(geometry, tiles, begin, end, {side, 1}, {},
                                                        solids),
              false);
    tiles.modify_tile({side, 1})->get().collision = CollisionKind::None;
    EXPECT_EQ(blocked(), false);
    auto removed = tiles.unload_sector({1, 0});
    ASSERT_TRUE(removed);
    EXPECT_EQ(blocked(), true);

    tiles.load_default_sector({3, 1});
    tiles.load_default_sector({0, 1});
    Vec2F const last(3 * side + 1.5f, side + 1.5f);
    tiles.modify_tile({3 * side + 1, side + 1})->get().collision = CollisionKind::None;
    tiles.modify_tile({0, side + 1})->get().collision = CollisionKind::None;
    EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, last, {0.5f, last[1]}, solids),
              false);
    EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, last, last + Vec2F(0, 1), solids),
              true);
}

TEST(TileSectorArrayTest, NearCornerLineCollisions) {
    WorldGeometry geometry(16, 16);
    ClientTile air;
    air.collision = CollisionKind::None;
    ClientTileSectorArray tiles(geometry.size(), air);
    tiles.load_default_sector({0, 0});
    CollisionSet const solids{CollisionKind::Block};
    for (Vec2I position : {Vec2I(1, 0), Vec2I(14, 0)}) {
        auto tile = tiles.modify_tile(position);
        ASSERT_TRUE(tile);
        tile->get().collision = CollisionKind::Block;
    }

    // The exact diagonal misses both blocks. Shifting the start along X
    // visits the side cell first, even when float endpoint arithmetic
    // rounds away that shift. The leftward ray wraps the tile lookup.
    for (float direction : {1.0f, -1.0f}) {
        Vec2F const end(2 * direction, 2);
        EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, {0, 0}, end, solids), false);
        EXPECT_EQ(world_impl::line_tile_collision(geometry, tiles, {0x1p-60f * direction, 0}, end,
                                                  solids),
                  true);
    }
}

TEST(InspectionSight, StopsAtFirstNonTargetTile) {
    struct CountedTiles {
        ClientTileSectorArray const& source;
        mutable std::size_t reads = 0;

        ClientTile const& tile(Vec2I const& position) const {
            ++reads;
            return source.tile(position);
        }
    };

    WorldGeometry const geometry(128, 16);
    auto compare = [&](std::string_view name, int from, int to,
                       std::initializer_list<int> collidingXs, Set<Vec2I> const& targetSpaces,
                       bool blocked, std::size_t listReads, std::size_t earlyReads) {
        SCOPED_TRACE(name);
        ClientTile empty;
        empty.collision = CollisionKind::None;
        ClientTileSectorArray source(geometry.size(), empty);
        for (auto x : collidingXs) {
            Vec2I const position(x, 4);
            auto sector = source.sector_for(position);
            if (!source.is_sector_loaded(sector))
                source.load_default_sector(sector);
            auto tile = source.modify_tile(position);
            ASSERT_TRUE(tile);
            tile->get().collision = CollisionKind::Block;
        }
        CountedTiles tiles{source};
        Vec2I const position(to, 4);
        auto begin = center_of_tile(Vec2I(from, 4));
        auto end = center_of_tile(position);
        auto collisions =
            world_impl::colliding_tiles_along_line(geometry, tiles, begin, end,
                                                   DEFAULT_COLLISION_SET,
                                                   std::numeric_limits<std::size_t>::max(), true);
        ASSERT_TRUE(collisions) << collisions.error().what();
        auto legacyBlocked = std::ranges::any_of(*collisions, [&](Vec2I const& collision) {
            return collision != position && !targetSpaces.contains(collision);
        });
        EXPECT_EQ(legacyBlocked, blocked);
        EXPECT_EQ(tiles.reads, listReads);

        tiles.reads = 0;
        auto hit = world_impl::line_tile_collision_excluding(geometry, tiles, begin, end, position,
                                                             targetSpaces, DEFAULT_COLLISION_SET);
        EXPECT_EQ(hit, blocked);
        EXPECT_EQ(tiles.reads, earlyReads);
    };

    compare("near wall", 4, 44, {6, 40}, {}, true, 41, 3);
    compare("far wall", 4, 44, {40}, {}, true, 41, 37);
    compare("wall past target spaces", 4, 44, {6, 7, 9, 44}, {{6, 4}, {7, 4}}, true, 41, 6);
    compare("own spaces and endpoint only", 4, 44, {6, 7, 44}, {{6, 4}, {7, 4}}, false, 41, 41);
    compare("coincident endpoint", 4, 4, {4}, {}, false, 1, 1);
    // Lookup wraps, but the identity of an excluded cell is its traversal coordinate.
    compare("seam with canonical exclusion", 126, 5, {0, 2}, {{0, 4}}, true, 8, 3);
    compare("seam with unwrapped exclusion", 126, 5, {0, 2}, {{128, 4}}, true, 8, 5);
    compare("seam with unwrapped endpoint", 126, 133, {0, 5}, {{128, 4}}, false, 8, 8);
}

TEST(TileSectorArrayTest, WrappedCollisionCacheRebuild) {
    TileSectorArray<ServerTile, 4> tiles({12, 4});
    tiles.load_default_sector({0, 0});
    tiles.load_default_sector({2, 0});
    ASSERT_TRUE(
        tiles.tile_eval({0, 0, 12, 4},
                        [](Vec2I const&, ServerTile& tile) -> std::expected<void, StarException> {
                            tile.update_collision(CollisionKind::Platform);
                            return {};
                        }));
    bool fail = false;
    int samples = 0;
    CollisionGenerator generator;
    generator.init([&](int x, int y) -> std::expected<CollisionKind, StarException> {
        ++samples;
        if (fail)
            return std::unexpected(StarException("collision sample failed"));
        return tiles.tile({x, y}).get_collision();
    });

    auto expectBlock = [&](CollisionBlock const& block, int x) {
        EXPECT_EQ(block.kind, CollisionKind::Platform);
        EXPECT_EQ(block.space, Vec2I(x, 1));
        ASSERT_EQ(block.poly.sides(), 2u);
        EXPECT_EQ(block.poly.vertices()[0], Vec2F(x, 2));
        EXPECT_EQ(block.poly.vertices()[1], Vec2F(x + 1, 2));
        EXPECT_EQ(block.polyBounds, block.poly.bounding_box());
    };
    auto expectFlat = [&](int x) {
        auto const& cache = tiles.tile({x, 1}).collisionCache;
        ASSERT_EQ(cache.size(), 1u);
        expectBlock(cache.front(), x);
    };
    ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, {-1, 1, 1, 2}, generator));
    expectFlat(-1);
    expectFlat(0);

    world_impl::invalidate_collision_cache(tiles, {-1, 1, 1, 2});
    fail = true;
    EXPECT_FALSE(world_impl::refresh_collision_cache(tiles, {-1, 1, 1, 2}, generator));
    EXPECT_TRUE(tiles.tile({-1, 1}).collisionCacheDirty);
    expectFlat(-1);  // Failure cannot publish empty or partially generated geometry.
    fail = false;
    RectI const multiWrap(-20, 1, 28, 2);
    ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, multiWrap, generator));
    for (int x : {0, 1, 2, 3, 8, 9, 10, 11})
        expectFlat(x);

    samples = 0;
    ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, multiWrap, generator));
    EXPECT_EQ(samples, 0);
    for (int start : {-1, 11}) {
        int x = start;
        auto scanned = world_impl::collision_blocks_satisfy(
            tiles, {start, 1, start + 2, 2}, generator,
            [](Vec2I const&, ServerTile const& tile) { return tile.get_collision(); },
            [&](CollisionBlock const& block) -> std::expected<bool, StarException> {
                expectBlock(block, x++);
                return false;
            });
        ASSERT_TRUE(scanned);
        EXPECT_EQ(x, start + 2);
    }
    EXPECT_EQ(samples, 0);
    tiles.modify_tile({0, 1})->get().collisionCacheDirty = true;
    tiles.modify_tile({11, 1})->get().collisionCacheDirty = true;
    ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, multiWrap, generator));
    EXPECT_EQ(samples, 2 * 5 * 5);  // Two one-tile rebuilds with their full halos.

    int visits = 0;
    auto any = world_impl::collision_blocks_satisfy(
        tiles, {4, 1, 8, 2}, generator,
        [](Vec2I const&, ServerTile const& tile) { return tile.get_collision(); },
        [&](CollisionBlock const& block) -> std::expected<bool, StarException> {
            ++visits;
            EXPECT_EQ(block.kind, CollisionKind::Null);
            EXPECT_EQ(block.space, Vec2I(4, 1));
            return true;
        });
    ASSERT_TRUE(any);
    EXPECT_TRUE(*any);
    EXPECT_EQ(visits, 1);

    tiles.unload_sector({0, 0});
    world_impl::invalidate_collision_cache(tiles, tiles.sector_region({0, 0}));
    EXPECT_TRUE(tiles.tile({11, 1}).collisionCacheDirty);
    EXPECT_TRUE(tiles.tile({10, 1}).collisionCacheDirty);
    EXPECT_FALSE(tiles.tile({9, 1}).collisionCacheDirty);

    world_impl::invalidate_collision_cache(tiles, {std::numeric_limits<int>::min(),
                                                   std::numeric_limits<int>::min(),
                                                   std::numeric_limits<int>::max(),
                                                   std::numeric_limits<int>::max()});
    EXPECT_TRUE(tiles.tile({9, 1}).collisionCacheDirty);
}

TEST(TileSectorArrayTest, SparseCollisionEditsRetryWithoutSamplingCleanGaps) {
    TileSectorArray<ServerTile, 32> tiles({32, 32});
    tiles.load_default_sector({0, 0});
    RectI const region(0, 0, 32, 32);
    ASSERT_TRUE(tiles.tile_eval(region,
                                [](Vec2I const& pos,
                                   ServerTile& tile) -> std::expected<void, StarException> {
                                    tile.update_collision(
                                        deterministic_collision_kind(pos[0], pos[1]));
                                    return {};
                                }));
    auto kind = [&](int x, int y) { return tiles.tile({x, y}).get_collision(); };
    CollisionGenerator generator;
    generator.init(kind);
    ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, region, generator));
    for (Vec2I pos : {Vec2I(4, 4), Vec2I(4, 26), Vec2I(26, 4)}) {
        auto& tile = tiles.modify_tile(pos)->get();
        tile.update_collision(tile.get_collision() == CollisionKind::Block ? CollisionKind::None
                                                                           : CollisionKind::Block);
        world_impl::invalidate_collision_cache(tiles, RectI::with_size(pos, {1, 1}));
    }
    auto expected = generator.get_blocks(region);
    ASSERT_TRUE(expected);
    bool fail = true;
    generator.init([&](int x, int y) -> std::expected<CollisionKind, StarException> {
        if (x == 16 || y == 16)
            return std::unexpected(StarException("Unrelated terrain was sampled"));
        if (fail && x == 4 && y == 26)
            return std::unexpected(StarException("Interrupted terrain read"));
        return kind(x, y);
    });
    EXPECT_FALSE(world_impl::refresh_collision_cache(tiles, region, generator));
    EXPECT_TRUE(tiles.tile({4, 26}).collisionCacheDirty);
    fail = false;
    List<CollisionBlock> observed;
    auto scanned = world_impl::collision_blocks_satisfy(
        tiles, region, generator,
        [](Vec2I const&, ServerTile const& tile) { return tile.get_collision(); },
        [&](CollisionBlock const& block) -> std::expected<bool, StarException> {
            observed.push_back(block);
            return false;
        });
    ASSERT_TRUE(scanned) << scanned.error().what();
    expect_same_collision_blocks_by_space(observed, *expected);
}

// Use real fixed-capacity storage with a smaller limit to force publication
// failure. Production tiles can hold every legal single-coordinate result.
struct SingleBlockTile : ServerTile {
    StaticList<CollisionBlock, 1> collisionCache;
};

TEST(TileSectorArrayTest, CollisionRefillFailureRetriesWholeWindow) {
    TileSectorArray<SingleBlockTile, 4> tiles({4, 4});
    tiles.load_default_sector({0, 0});
    CollisionGenerator generator;
    generator.init([&](int x, int y) -> std::expected<CollisionKind, StarException> {
        return tiles.tile({x, y}).get_collision();
    });
    tiles.modify_tile({1, 1})->get().update_collision(CollisionKind::Platform);
    RectI const row(0, 1, 3, 2);
    ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, row, generator));
    ASSERT_FALSE(tiles.tile({1, 1}).collisionCacheDirty);
    for (Vec2I pos : {Vec2I(0, 0), Vec2I(0, 2), Vec2I(2, 0), Vec2I(2, 2)})
        tiles.modify_tile(pos)->get().update_collision(CollisionKind::Platform);
    tiles.modify_tile({0, 1})->get().collisionCacheDirty = true;
    tiles.modify_tile({2, 1})->get().collisionCacheDirty = true;
    ASSERT_FALSE(world_impl::refresh_collision_cache(tiles, row, generator));
    for (int x = 0; x < 3; ++x)
        EXPECT_TRUE(tiles.tile({x, 1}).collisionCacheDirty);
    tiles.modify_tile({0, 2})->get().update_collision(CollisionKind::None);
    ASSERT_TRUE(world_impl::refresh_collision_cache(tiles, row, generator));
    for (int x = 0; x < 3; ++x)
        EXPECT_FALSE(tiles.tile({x, 1}).collisionCacheDirty);
    ASSERT_EQ(tiles.tile({1, 1}).collisionCache.size(), 1u);
    EXPECT_EQ(tiles.tile({1, 1}).collisionCache.front().poly.vertices()[0], Vec2F(1, 1));
}

TEST(TileSectorArrayTest, ObjectCollisionInvalidation) {
    ServerTile tile;
    ASSERT_TRUE(tile.update_collision(CollisionKind::Block));
    tile.collisionCacheDirty = false;
    EXPECT_FALSE(tile.update_object_collision(CollisionKind::Platform));
    EXPECT_FALSE(tile.collisionCacheDirty);
    EXPECT_TRUE(tile.update_collision(CollisionKind::None));
    EXPECT_EQ(tile.get_collision(), CollisionKind::Platform);
    EXPECT_TRUE(tile.collisionCacheDirty);
    ASSERT_TRUE(tile.update_object_collision(CollisionKind::Dynamic));
    tile.collisionCacheDirty = false;
    EXPECT_FALSE(tile.update_collision(CollisionKind::Block));
    EXPECT_FALSE(tile.collisionCacheDirty);
    EXPECT_TRUE(tile.update_object_collision(CollisionKind::None));
    EXPECT_EQ(tile.get_collision(), CollisionKind::Block);
}

}  // namespace
