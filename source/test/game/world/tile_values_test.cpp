import std;
import star.data_stream;
import star.data_stream_devices;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.material_types;
import star.multi_array;
import star.rect;
import star.string;
import star.tile_damage;
import star.tile_drawer;
import star.tile_modification;
import star.vector;
import star.world;
import star.world_geometry;
import star.world_render_data;
import star.world_tiles;

#include "gtest/gtest.h"

using namespace Star;

namespace {

TEST(TileDamageWire, LegacyFactorBytesKeepUnknownKeysAndFirstDuplicate) {
    // The old ordered map accepted all uint8 keys, not only the seven named types.
    auto wire = [](std::span<std::uint8_t const> keys, bool duplicate) {
        DataStreamBuffer buffer;
        EXPECT_TRUE(buffer.write_vlq_u(keys.size() + duplicate));
        for (auto key : keys) {
            EXPECT_TRUE(buffer.write(key));
            EXPECT_TRUE(buffer.write(float(key)));
        }
        if (duplicate) {
            EXPECT_TRUE(buffer.write(std::uint8_t{245}));
            EXPECT_TRUE(buffer.write(0.0f));
        }
        EXPECT_TRUE(buffer.write(1.0f));
        EXPECT_TRUE(buffer.write(3u));
        EXPECT_TRUE(buffer.write(2.0f));
        EXPECT_TRUE(buffer.write(5.0f));
        return buffer;
    };
    constexpr std::array<std::uint8_t, 8> UNORDERED{245, 6, 4, 0, 3, 5, 1, 2};
    constexpr std::array<std::uint8_t, 8> ORDERED{0, 1, 2, 3, 4, 5, 6, 245};
    auto input = wire(UNORDERED, true);
    DataStreamExternalBuffer reader(input.span());
    TileDamageParameters parameters;
    ASSERT_TRUE(reader.read(parameters));
    EXPECT_EQ(reader.remaining(), 0u);
    EXPECT_EQ(parameters.damage_fraction({static_cast<TileDamageType>(245), 1}), 49.0f);
    EXPECT_FALSE(parameters.to_json());  // No name for the unknown type.
    DataStreamBuffer output;
    ASSERT_TRUE(output.write(parameters));
    auto expected = wire(ORDERED, false);
    EXPECT_TRUE(std::ranges::equal(output.span(), expected.span()));
}

TEST(TileDrawerTraversal, ClipsRowsAndVisitsRepeatedWrappedColumnsInWorldOrder) {
    WorldRenderData renderData;
    renderData.geometry = WorldGeometry(8, 16);
    renderData.tileMinPosition = {6, 10};
    ASSERT_TRUE(renderData.tiles.set_size({3, 2}, TileDrawer::DEFAULT_RENDER_TILE));
    for (unsigned x = 0; x < 3; ++x)
        for (unsigned y = 0; y < 2; ++y)
            renderData.tiles(x, y).foreground = static_cast<MaterialId>(1 + 2 * x + y);

    List<std::pair<Vec2I, MaterialId>> samples;
    auto result = TileDrawer::for_each_render_tile(renderData, RectI{{-4, 8}, {10, 14}},
                                                   [&](Vec2I pos, RenderTile const& tile)
                                                       -> std::expected<void, StarException> {
                                                       samples.emplace_back(pos, tile.foreground);
                                                       return {};
                                                   });
    ASSERT_TRUE(result);
    List<std::pair<Vec2I, MaterialId>> const expected{{{-2, 10}, 1}, {{-2, 11}, 2}, {{-1, 10}, 3},
                                                      {{-1, 11}, 4}, {{0, 10}, 5},  {{0, 11}, 6},
                                                      {{6, 10}, 1},  {{6, 11}, 2},  {{7, 10}, 3},
                                                      {{7, 11}, 4},  {{8, 10}, 5},  {{8, 11}, 6}};
    EXPECT_EQ(samples, expected);
}

TEST(TileDrawerTraversal, ClipsEuclideanIntegerExtremesAndStopsOnCallbackError) {
    constexpr int LOW = std::numeric_limits<int>::min();
    constexpr int HIGH = std::numeric_limits<int>::max();
    WorldRenderData renderData;
    renderData.tileMinPosition = {HIGH - 1, HIGH - 2};
    ASSERT_TRUE(renderData.tiles.set_size({1, 2}, TileDrawer::DEFAULT_RENDER_TILE));

    List<Vec2I> positions;
    auto result = TileDrawer::for_each_render_tile(renderData, RectI{{LOW, LOW}, {HIGH, HIGH}},
                                                   [&](Vec2I pos, RenderTile const&)
                                                       -> std::expected<void, StarException> {
                                                       positions.push_back(pos);
                                                       return std::unexpected(
                                                           StarException("tile traversal stopped"));
                                                   });
    ASSERT_FALSE(result);
    EXPECT_EQ(positions, (List<Vec2I>{{HIGH - 1, HIGH - 2}}));
}

TEST(TileAreaBrush, SortsAcrossTheSigned32BitDistanceBoundary) {
    List<Vec2I> const expected{{46340, 0}, {46340, 1}, {46341, 0}, {46341, 1}};
    EXPECT_EQ(tile_area_brush(2.0f, {46341.0f, 1.0f}, true), expected);
}

TEST(TileAreaBrush, SortsIntegerExtremesAndBreaksDistanceTiesLexicographically) {
    constexpr int LOW = std::numeric_limits<int>::min();
    constexpr int HIGH = std::numeric_limits<int>::max();
    List<Vec2I> const low{{LOW + 1, LOW + 1}, {LOW, LOW + 1}, {LOW + 1, LOW}, {LOW, LOW}};
    List<Vec2I> const high{{HIGH - 1, HIGH - 1}, {HIGH - 1, HIGH}, {HIGH, HIGH - 1}, {HIGH, HIGH}};
    List<Vec2I> brush;
    fill_square_tile_area_brush(brush, 2.0f, {LOW, LOW});
    EXPECT_EQ(brush, low);
    fill_square_tile_area_brush(brush, 2.0f, {HIGH - 1, HIGH - 1});
    EXPECT_EQ(brush, high);
}

TEST(TileAreaBrush, PreservesFractionalCircleMaskAtNegativeCoordinates) {
    List<Vec2I> const expected{{0, 0},  {-1, 0}, {0, 1},  {-1, 1},
                               {-2, 0}, {-2, 1}, {-1, 2}, {-2, 2}};
    EXPECT_EQ(tile_area_brush(1.75f, {-0.25f, 1.0f}, false), expected);
}

}  // namespace
