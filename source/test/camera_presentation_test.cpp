import std;
import star.world_camera;
import star.world_geometry;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

TEST(CameraPresentationTest, RenderSamplingDoesNotBecomeTheNextLogicEndpoint) {
    WorldCamera camera;
    camera.set_screen_size({800, 600});
    camera.set_world_geometry(WorldGeometry(Vec2U{1000, 1000}));
    camera.set_center_world_position({100, 100});
    camera.begin_update({800, 600});
    camera.set_center_world_position({102, 100});
    camera.set_render_interpolation(0.25f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(100.5f, 100));
    camera.set_render_interpolation(0.75f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(101.5f, 100));
    camera.set_render_interpolation(0.25f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(100.5f, 100));
    camera.begin_update({800, 600});
    camera.set_center_world_position({104, 100});
    camera.set_render_interpolation(0.0f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(102, 100));
    camera.set_render_interpolation(0.5f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(103, 100));
}

TEST(CameraPresentationTest, WrapAndDiscontinuityDoNotCrossTheWorld) {
    WorldCamera camera;
    camera.set_screen_size({8, 8});
    camera.set_world_geometry(WorldGeometry(Vec2U{100, 100}));
    camera.set_center_world_position({99, 5});
    camera.begin_update({8, 8});
    camera.set_center_world_position({1, 5});
    camera.set_render_interpolation(0.5f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(0, 5));
    camera.set_center_world_position({60, 40});
    camera.reset_presentation();
    camera.set_render_interpolation(0.0f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(60, 40));
    camera.set_render_interpolation(0.5f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(60, 40));
}

TEST(CameraPresentationTest, WrappedEndpointKeepsTheSameAlignedPixelOnTheNextTick) {
    WorldCamera camera;
    camera.set_world_geometry(WorldGeometry(Vec2U{8192, 100}));
    camera.begin_update({80, 80});
    camera.set_center_world_position({8191, 50});
    camera.begin_update({80, 80});
    // Just below half a pixel at the new origin, but indistinguishable from
    // half a pixel when added to 8192 in single precision.
    camera.set_center_world_position({0.0624f, 50});
    for (float alpha : {1.0f, 2.0f}) {
        camera.set_render_interpolation(alpha);
        EXPECT_EQ(camera.world_to_screen({0, 50}), Vec2F(40, 40));
    }
    camera.begin_update({80, 80});
    camera.set_render_interpolation(0.0f);
    EXPECT_EQ(camera.world_to_screen({0, 50}), Vec2F(40, 40));
}

TEST(CameraPresentationTest, ZoomSamplingAndOddSizeHitTestingShareOneTransform) {
    WorldCamera camera;
    camera.set_screen_size({801, 601});
    camera.set_world_geometry(WorldGeometry(Vec2U{1000, 1000}));
    camera.set_center_world_position({100, 100});
    camera.begin_update({801, 601});
    camera.set_target_pixel_ratio(2.0f);
    camera.update(1.0f / 60.0f);
    camera.set_render_interpolation(1.0f);
    float currentRatio = camera.pixel_ratio();
    camera.set_render_interpolation(0.5f);
    EXPECT_FLOAT_EQ(camera.pixel_ratio(), std::lerp(1.0f, currentRatio, 0.5f));
    auto point = Vec2F(104.125f, 103.75f);
    auto restored = camera.screen_to_world(camera.world_to_screen(point));
    EXPECT_NEAR(restored[0], point[0], 0.0001f);
    EXPECT_NEAR(restored[1], point[1], 0.0001f);
    camera.set_render_interpolation(0.0f);
    camera.begin_update({801, 601});
    EXPECT_FLOAT_EQ(camera.pixel_ratio(), currentRatio);
}

TEST(CameraPresentationTest, InputBetweenPresentsUsesTheLastShownTransform) {
    WorldCamera camera;
    camera.set_screen_size({800, 600});
    camera.set_world_geometry(WorldGeometry(Vec2U{1000, 1000}));
    camera.set_center_world_position({100, 100});
    auto displayed = camera.render_transform();
    camera.begin_update({641, 481});
    camera.set_center_world_position({102, 100});
    camera.restore_render_transform(displayed);
    EXPECT_EQ(camera.screen_to_world({400, 300}), Vec2F(100, 100));
    camera.begin_update({641, 481});
    camera.set_center_world_position({104, 100});
    camera.restore_render_transform(displayed);
    EXPECT_EQ(camera.screen_to_world({400, 300}), Vec2F(100, 100));
    camera.set_render_interpolation(0.5f);
    EXPECT_EQ(camera.screen_to_world({320, 240}), Vec2F(103, 100));
}

TEST(CameraPresentationTest, FixedCameraResizeRealignsBeforePublishingTheLogicWindow) {
    WorldCamera camera;
    camera.set_screen_size({800, 600});
    camera.set_world_geometry(WorldGeometry(Vec2U{1000, 1000}));
    camera.set_center_world_position({100, 1});
    auto displayed = camera.render_transform();

    // No follow movement and no zoom transition, just like the fixed-camera branch.
    camera.begin_update({641, 481});
    camera.update(1.0f / 60.0f);
    EXPECT_EQ(camera.center_world_position(), Vec2F(100.0625f, 30.0625f));
    EXPECT_EQ(camera.world_tile_rect().min(), Vec2I(60, 0));
    EXPECT_EQ(camera.world_tile_rect().max(), Vec2I(141, 61));
    camera.restore_render_transform(displayed);
    EXPECT_EQ(camera.screen_to_world({400, 300}), Vec2F(100, 37.5f));
}

TEST(CameraPresentationTest, InputKeepsDisplayedWrapWithoutReplacingTheNewLogicGeometry) {
    WorldCamera camera;
    camera.set_screen_size({80, 80});
    camera.set_world_geometry(WorldGeometry(Vec2U{100, 200}));
    camera.set_center_world_position({1, 50});
    auto displayed = camera.render_transform();
    camera.set_world_geometry(WorldGeometry(Vec2U{400, 200}));
    camera.set_center_world_position({1, 50}, true);
    camera.restore_render_transform(displayed);
    EXPECT_EQ(camera.world_to_screen({99, 50}), Vec2F(24, 40));
    camera.set_render_interpolation(1.0f);
    EXPECT_EQ(camera.world_to_screen({99, 50}), Vec2F(824, 40));
}

TEST(CameraPresentationTest, ViewportTallerThanWorldKeepsUpperBoundaryAndTileOrigin) {
    WorldCamera camera;
    camera.set_world_geometry(WorldGeometry(Vec2U{100, 4}));
    camera.begin_update({80, 81});
    camera.set_center_world_position({1, 2}, true);
    EXPECT_EQ(camera.center_world_position(), Vec2F(1, -1.0625f));
    EXPECT_EQ(camera.tile_min_screen(), Vec2F(0, -7));
}
