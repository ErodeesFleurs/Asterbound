#include "gtest/gtest.h"
import std;
import star.game_types;
import star.json;
import star.liquid_types;
import star.material_types;
import star.math_common;
import star.rect;
import star.string;
import star.tile_painter;
import star.vector;
import star.world_tiles;
import star.world_geometry;
import star.world_render_data;

using namespace Star;

namespace {

constexpr LiquidId WATER = 3;
constexpr Vec2F DRAW_LEVELS{0.0f, 1.0f};

RenderTile liquid_tile(std::uint8_t level, LiquidId id = WATER,
                       MaterialId foreground = EMPTY_MATERIAL_ID) {
    RenderTile tile{};
    tile.foreground = foreground;
    tile.background = EMPTY_MATERIAL_ID;
    tile.liquidId = id;
    tile.liquidLevel = level;
    return tile;
}

struct TileGrid {
    std::map<std::pair<int, int>, RenderTile> tiles;

    RenderTileReference at(Vec2I const& position) const {
        auto found = tiles.find({position[0], position[1]});
        if (found == tiles.end())
            return std::nullopt;
        return std::cref(found->second);
    }
};

}  // namespace

TEST(SurfaceRenderDataTest, DrawLevelMatchesLegacyClamp) {
    EXPECT_FLOAT_EQ(surface_liquid_draw_level(0.0f, DRAW_LEVELS), 0.0f);
    EXPECT_FLOAT_EQ(surface_liquid_draw_level(0.5f, DRAW_LEVELS), 0.5f);
    EXPECT_FLOAT_EQ(surface_liquid_draw_level(1.0f, DRAW_LEVELS), 1.0f);
    EXPECT_FLOAT_EQ(surface_liquid_draw_level(2.0f, DRAW_LEVELS), 1.0f);
    EXPECT_FLOAT_EQ(surface_liquid_draw_level(-1.0f, DRAW_LEVELS), 0.0f);
}

TEST(SurfaceRenderDataTest, GeometryUsesBottomExpandedCenteredSquare) {
    auto tile = liquid_tile(128);
    EXPECT_FLOAT_EQ(surface_liquid_draw_level(byte_to_float(tile.liquidLevel), DRAW_LEVELS),
                    128.0f / 255.0f);
    RenderTile bottom = liquid_tile(0);
    auto geometry = surface_liquid_geometry(tile, bottom, {2, 3}, DRAW_LEVELS);
    ASSERT_TRUE(geometry.bottomExpanded);
    float const side = 128.0f / 255.0f;
    EXPECT_FLOAT_EQ(geometry.rect.center()[0], 2.5f);
    EXPECT_FLOAT_EQ(geometry.rect.center()[1], 3.5f);
    EXPECT_FLOAT_EQ(geometry.rect.size()[0], side);
    EXPECT_FLOAT_EQ(geometry.rect.size()[1], side);
}

TEST(SurfaceRenderDataTest, GeometryIsBottomAnchoredWithoutEmptyBottom) {
    auto tile = liquid_tile(128);
    RenderTile solidBottom = liquid_tile(0, WATER, 42);
    auto solid = surface_liquid_geometry(tile, solidBottom, {2, 3}, DRAW_LEVELS);
    EXPECT_FALSE(solid.bottomExpanded);
    EXPECT_FLOAT_EQ(solid.rect.min()[0], 2.0f);
    EXPECT_FLOAT_EQ(solid.rect.min()[1], 3.0f);
    EXPECT_FLOAT_EQ(solid.rect.size()[0], 1.0f);
    EXPECT_FLOAT_EQ(solid.rect.size()[1], byte_to_float(tile.liquidLevel));

    // An unavailable bottom tile is the legacy default (NULL foreground),
    // which is not EMPTY and therefore never expands.
    RenderTile defaultBottom{};
    auto missing = surface_liquid_geometry(tile, defaultBottom, {2, 3}, DRAW_LEVELS);
    EXPECT_FALSE(missing.bottomExpanded);
    EXPECT_FLOAT_EQ(missing.rect.size()[1], byte_to_float(tile.liquidLevel));

    auto full = liquid_tile(255);
    auto fullGeometry = surface_liquid_geometry(full, solidBottom, {0, 0}, DRAW_LEVELS);
    EXPECT_FLOAT_EQ(fullGeometry.rect.size()[0], 1.0f);
    EXPECT_FLOAT_EQ(fullGeometry.rect.size()[1], 1.0f);
}

TEST(SurfaceRenderDataTest, GeometryIgnoresEmptyBottomAtFullLevel) {
    auto full = liquid_tile(255);
    RenderTile fullBottom = liquid_tile(255);
    auto geometry = surface_liquid_geometry(full, fullBottom, {0, 0}, DRAW_LEVELS);
    EXPECT_FALSE(geometry.bottomExpanded);
    EXPECT_FLOAT_EQ(geometry.rect.size()[1], 1.0f);

    // Full tile above an empty tile is still a full rectangle; expose it as
    // bottom-anchored so the shape channel only marks partial droplets.
    RenderTile emptyBottom = liquid_tile(0);
    auto aboveEmpty = surface_liquid_geometry(full, emptyBottom, {0, 0}, DRAW_LEVELS);
    EXPECT_FALSE(aboveEmpty.bottomExpanded);
    EXPECT_FLOAT_EQ(aboveEmpty.rect.size()[0], 1.0f);
    EXPECT_FLOAT_EQ(aboveEmpty.rect.size()[1], 1.0f);
}

TEST(SurfaceRenderDataTest, GeometryExpandsForPartialOrNonOptedBottom) {
    auto tile = liquid_tile(128);
    auto partialBelow = surface_liquid_geometry(tile, liquid_tile(64), {0, 0}, DRAW_LEVELS);
    EXPECT_TRUE(partialBelow.bottomExpanded);

    // Opt-in is not part of the legacy draw test: any liquid type with a
    // sub-full level below and empty foreground expands the tile above.
    auto otherLiquidBelow =
        surface_liquid_geometry(tile, liquid_tile(64, WATER + 1), {0, 0}, DRAW_LEVELS);
    EXPECT_TRUE(otherLiquidBelow.bottomExpanded);

    auto fullBelow = surface_liquid_geometry(tile, liquid_tile(255), {0, 0}, DRAW_LEVELS);
    EXPECT_FALSE(fullBelow.bottomExpanded);
}

TEST(SurfaceRenderDataTest, MapTexelHonoursWrappingAndMissingSnapshot) {
    WorldRenderData snapshot;
    snapshot.geometry = WorldGeometry(100, 100);
    snapshot.tileMinPosition = {90, 5};
    ASSERT_TRUE(snapshot.tiles.set_size({16, 20}));
    snapshot.tiles(9, 0) = liquid_tile(128);
    snapshot.tiles(11, 0) = liquid_tile(255);
    auto west = snapshot_tile(snapshot, {-1, 5});
    auto east = snapshot_tile(snapshot, {1, 5});
    ASSERT_TRUE(west && east);
    EXPECT_EQ(west->get().liquidLevel, 128);
    EXPECT_EQ(east->get().liquidLevel, 255);
    EXPECT_FALSE(snapshot_tile(snapshot, {6, 5}));
    EXPECT_FALSE(snapshot_tile(snapshot, {1, 25}));
    EXPECT_FALSE(snapshot_tile(snapshot, {99, 4}));
    ASSERT_TRUE(snapshot.tiles.set_size({80, 2}));
    snapshot.tiles(70, 0) = liquid_tile(64);
    auto far = snapshot_tile(snapshot, {-40, 5});
    ASSERT_TRUE(far);
    EXPECT_EQ(far->get().liquidLevel, 64);
}

TEST(SurfaceRenderDataTest, RepeatedSnapshotColumnsUseTheFirstPeriod) {
    WorldRenderData snapshot;
    snapshot.geometry = WorldGeometry(64, 128);
    snapshot.tileMinPosition = {-9, 12};
    ASSERT_TRUE(snapshot.tiles.set_size({84, 2}));
    // Predictions and previews update only the first copy, even when the
    // requested world coordinate lies inside the repeated part of the snapshot.
    snapshot.tiles(3, 1) = liquid_tile(192);
    snapshot.tiles(67, 1) = liquid_tile(0, WATER, 42);
    for (int x : {-70, -6, 58, 122}) {
        SCOPED_TRACE(x);
        auto tile = snapshot_tile(snapshot, {x, 13});
        ASSERT_TRUE(tile);
        EXPECT_EQ(tile->get().liquidLevel, 192);
        EXPECT_EQ(tile->get().foreground, EMPTY_MATERIAL_ID);
    }
}

TEST(SurfaceRenderDataTest, OpenSurfaceDetectsAirAndRejectsSealedOrUnknown) {
    TileGrid open;
    open.tiles.emplace(std::pair<int, int>{0, 0}, liquid_tile(255));
    open.tiles.emplace(std::pair<int, int>{0, 1}, liquid_tile(0));
    auto lookup = [&](Vec2I const& position) { return open.at(position); };

    auto surface = surface_liquid_column_surface({0, 0}, WATER, DRAW_LEVELS, lookup);
    EXPECT_EQ(surface.exposure, SurfaceLiquidExposure::Open);
    EXPECT_FLOAT_EQ(surface.surfaceY, 1.0f);

    TileGrid sealed = open;
    sealed.tiles[std::pair<int, int>{0, 1}].foreground = 42;
    auto capped =
        surface_liquid_column_surface({0, 0}, WATER, DRAW_LEVELS,
                                      [&](Vec2I const& position) { return sealed.at(position); });
    EXPECT_EQ(capped.exposure, SurfaceLiquidExposure::Sealed);

    TileGrid otherLiquid = open;
    otherLiquid.tiles[std::pair<int, int>{0, 1}] = liquid_tile(255, WATER + 1);
    auto interface =
        surface_liquid_column_surface({0, 0}, WATER, DRAW_LEVELS, [&](Vec2I const& position) {
            return otherLiquid.at(position);
        });
    EXPECT_EQ(interface.exposure, SurfaceLiquidExposure::Sealed);

    TileGrid unknown;
    unknown.tiles.emplace(std::pair<int, int>{0, 0}, liquid_tile(255));
    auto offSnapshot =
        surface_liquid_column_surface({0, 0}, WATER, DRAW_LEVELS,
                                      [&](Vec2I const& position) { return unknown.at(position); });
    EXPECT_EQ(offSnapshot.exposure, SurfaceLiquidExposure::Unknown);
    EXPECT_FLOAT_EQ(offSnapshot.surfaceY, -1.0f);
}

TEST(SurfaceRenderDataTest, OpenSurfaceWalksTheWholeLiquidRun) {
    TileGrid grid;
    grid.tiles.emplace(std::pair<int, int>{4, -2}, liquid_tile(255));
    grid.tiles.emplace(std::pair<int, int>{4, -1}, liquid_tile(255));
    grid.tiles.emplace(std::pair<int, int>{4, 0}, liquid_tile(255));
    grid.tiles.emplace(std::pair<int, int>{4, 1}, liquid_tile(0));
    auto surface =
        surface_liquid_column_surface({4, -2}, WATER, DRAW_LEVELS,
                                      [&](Vec2I const& position) { return grid.at(position); });
    EXPECT_EQ(surface.exposure, SurfaceLiquidExposure::Open);
    EXPECT_FLOAT_EQ(surface.surfaceY, 1.0f);
}

TEST(SurfaceRenderDataTest, OpenSurfaceUsesCenteredTopForExpandedTile) {
    TileGrid grid;
    grid.tiles.emplace(std::pair<int, int>{0, -1}, liquid_tile(0));
    grid.tiles.emplace(std::pair<int, int>{0, 0}, liquid_tile(128));
    grid.tiles.emplace(std::pair<int, int>{0, 1}, liquid_tile(0));
    auto surface =
        surface_liquid_column_surface({0, 0}, WATER, DRAW_LEVELS,
                                      [&](Vec2I const& position) { return grid.at(position); });
    ASSERT_EQ(surface.exposure, SurfaceLiquidExposure::Open);
    float const top = 0.5f + (128.0f / 255.0f) / 2.0f;
    EXPECT_FLOAT_EQ(surface.surfaceY, top);
}

TEST(SurfaceRenderDataTest, LiquidOpticsAreOptInAndValidated) {
    auto absent = Json::parse(R"({"color": [0, 0, 1, 1]})");
    ASSERT_TRUE(absent) << absent.error().what();
    auto missing = parse_surface_liquid_optics(*absent);
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing->has_value());

    auto explicitNull = Json::parse(R"({"opticalProperties": null})");
    ASSERT_TRUE(explicitNull) << explicitNull.error().what();
    auto nullOptics = parse_surface_liquid_optics(*explicitNull);
    ASSERT_TRUE(nullOptics);
    EXPECT_FALSE(nullOptics->has_value());

    auto valid = Json::parse(R"({
        "opticalProperties": {
            "absorption": [0.2, 0.1, 0.05],
            "reflectivity": 0.6,
            "refractionStrength": 0.4,
            "roughness": 0.2
        }
    })");
    ASSERT_TRUE(valid) << valid.error().what();
    auto optics = parse_surface_liquid_optics(*valid);
    ASSERT_TRUE(optics) << optics.error().what();
    ASSERT_TRUE(optics->has_value());
    EXPECT_FLOAT_EQ((*optics)->absorption[0], 0.2f);
    EXPECT_FLOAT_EQ((*optics)->absorption[1], 0.1f);
    EXPECT_FLOAT_EQ((*optics)->absorption[2], 0.05f);
    EXPECT_FLOAT_EQ((*optics)->reflectivity, 0.6f);
    EXPECT_FLOAT_EQ((*optics)->refractionStrength, 0.4f);
    EXPECT_FLOAT_EQ((*optics)->roughness, 0.2f);

    for (std::string_view text : std::array<
             std::string_view,
             7>{R"({"opticalProperties": {"absorption": [-0.1, 0, 0]}})",
                R"({"opticalProperties": {"reflectivity": 1.00000001}})",
                R"({"opticalProperties": {"refractionStrength": -1e-80}})",
                R"({"opticalProperties": {"absorption": [1e100, 0, 0]}})",
                R"({"opticalProperties": {"absorption": [0, 0, 0], "reflectivity": 2}})",
                R"({"opticalProperties": {"absorption": [0, 0, 0], "refractionStrength": -1}})",
                R"({"opticalProperties": {"absorption": [0, 0, 0], "roughness": 1.5}})"}) {
        auto rejected = Json::parse(String(text));
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_FALSE(parse_surface_liquid_optics(*rejected).has_value()) << text;
    }
}
