import std;
import star.format;
import star.liquid_types;
import star.rect;
import star.test_check;
import star.tile_sector_array;
import star.vector;
import star.world_impl;
import star.world_tiles;

#include "gtest/gtest.h"

using namespace Star;

TEST(WorldSnapshot, RegionalLiquidSamplingAcrossSeam) {
    TileSectorArray<ClientTile, 4> tiles(Vec2U(8, 4));
    tiles.load_default_sector({0, 0});
    tiles.load_default_sector({1, 0});

    // Include fractional coverage on both sides of the seam and an empty row.
    RectF const region(7.5f, -0.25f, 8.5f, 0.5f);
    auto empty = world_impl::liquid_level(tiles, region);
    if (!test_check(bool(empty), "sample empty region"))
        return;
    test_check(empty->liquid == EMPTY_LIQUID_ID && empty->level == 0.0f,
                  "empty region has no liquid");

    auto left = tiles.modify_tile({7, 0});
    auto right = tiles.modify_tile({0, 0});
    if (!test_check(left && right, "load tiles on both sides of the seam"))
        return;

    constexpr LiquidId HIGH_ID = std::numeric_limits<LiquidId>::max();
    left->get().liquid = {HIGH_ID, 2.0f};
    right->get().liquid = {HIGH_ID, 0.5f};
    auto single = world_impl::liquid_level(tiles, region);
    if (!test_check(bool(single), "sample single-liquid region"))
        return;
    test_check(single->liquid == HIGH_ID && single->level == 0.5f,
                  "single liquid uses fractional coverage and includes the empty row");

    // Both liquids contribute, but the lower ID wins the tie despite being
    // visited second. The overfilled tile contributed at most one tile's volume.
    right->get().liquid = {1, 1.0f};
    auto mixed = world_impl::liquid_level(tiles, region);
    if (!test_check(bool(mixed), "sample mixed-liquid region"))
        return;
    test_check(mixed->liquid == LiquidId{1}, "lower liquid ID wins the volume tie");
    test_check(std::abs(mixed->level - 2.0f / 3.0f) <= std::numeric_limits<float>::epsilon(),
                  "mixed level includes both liquids");

    constexpr float TINY = std::numeric_limits<float>::min();
    for (auto const& zeroRegion : {RectF(0.5f, 0, 0.5f, 1), RectF(0, 0, TINY, TINY)}) {
        auto zero = world_impl::liquid_level(tiles, zeroRegion);
        if (!test_check(bool(zero), "sample zero-area region"))
            return;
        test_check(zero->liquid == EMPTY_LIQUID_ID && zero->level == 0.0f,
                      "zero area has no liquid");
    }
}

TEST(WorldSnapshot, RegionalLiquidSamplingRepeatsFullTurns) {
    TileSectorArray<ClientTile, 4> tiles(Vec2U(8, 1));
    tiles.load_default_sector({0, 0});
    // The right sector is missing; its default tiles are part of the sampled area.
    auto high = tiles.modify_tile({0, 0});
    auto lowHalf = tiles.modify_tile({2, 0});
    auto lowThreeQuarters = tiles.modify_tile({3, 0});
    ASSERT_TRUE(high && lowHalf && lowThreeQuarters);
    high->get().liquid = {9, 1.5f};
    lowHalf->get().liquid = {2, 0.5f};
    lowThreeQuarters->get().liquid = {2, 0.75f};

    struct Sample {
        float xMin;
        float xMax;
        LiquidLevel expected;
    };
    std::array const samples{
        Sample{0.0f, 8.0f, {2, 2.25f / 12.0f}},
        // A second visit to tile 0 makes liquid 9 dominant.
        Sample{0.0f, 9.5f, {9, 3.25f / 14.25f}},
        // This 7.5-wide region has an 8-wide integer bounding box.
        // It includes 3/4 of tile 0 at the right, not at the left.
        Sample{1.25f, 8.75f, {2, 2.0f / 11.25f}},
    };
    for (auto const& [xMin, xMax, expected] : samples) {
        for (float shift : {0.0f, -8.0f, 8.0f}) {
            SCOPED_TRACE(::testing::Message()
                         << "x=[" << xMin + shift << ", " << xMax + shift << ")");
            // Both out-of-world rows contribute to the denominator.
            auto level = world_impl::liquid_level(tiles, RectF(xMin + shift, -0.25f,
                                                               xMax + shift, 1.25f));
            ASSERT_TRUE(level) << level.error().what();
            EXPECT_EQ(level->liquid, expected.liquid);
            EXPECT_EQ(level->level, expected.level);
        }
    }
}

TEST(WorldSnapshot, RegionalLiquidSamplingRetainsOrderedSums) {
    TileSectorArray<ClientTile, 4> tiles(Vec2U(12, 4));
    tiles.load_default_sector({0, 0});
    tiles.load_default_sector({1, 0});

    constexpr float HALF_ULP = 0x1p-24f;
    std::array<LiquidLevel, 6> const row{{{3, HALF_ULP / 2},
                                          {3, HALF_ULP / 2},
                                          {2, HALF_ULP},
                                          {1, 1.0f},
                                          {1, HALF_ULP},
                                          {1, HALF_ULP}}};
    auto populated =
        tiles.tile_eval(RectI(0, 0, 6, 1),
                        [&](Vec2I const& position,
                            ClientTile& tile) -> std::expected<void, StarException> {
                            tile.liquid = row[static_cast<std::size_t>(position[0])];
                            return {};
                        });
    if (!test_check(bool(populated), "populate order-sensitive liquid tiles"))
        return;

    // The half-ULPs each round away at 1.0, both in the liquid 1 bucket
    // and when summing the three buckets by ID rather than by visit order.
    auto level = world_impl::liquid_level(tiles, RectF(0, 0, 8, 1));
    if (!test_check(bool(level), "sample order-sensitive liquid region"))
        return;
    test_check(level->liquid == LiquidId{1}, "liquid 1 has the greatest volume");
    test_check(level->level == 0.125f,
                  "tile and liquid ID summation preserve ordered rounding");
}
