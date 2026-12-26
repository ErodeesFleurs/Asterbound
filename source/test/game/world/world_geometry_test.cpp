import std;
import star.poly;
import star.world_geometry;
import star.entity_rendering;

#include "gtest/gtest.h"

import star.vector;
import star.line;
import star.rect;
import star.math_common;
using namespace Star;

TEST(WorldGeometryTest, All) {
    WorldGeometry geom = WorldGeometry(Vec2U{8192, 3072});

    PolyF shapeA = {{19.9954f, 1603.62f},
                    {21.9954f, 1602.62f},
                    {21.9954f, 1607.62f},
                    {19.9954f, 1606.62f},
                    {19.9954f, 1605.12f}};
    Line2F lineA = {{20.9575f, 1605.13f}, {21.7853f, 1605.03f}};

    EXPECT_EQ(geom.line_intersects_poly(lineA, shapeA), true);

    PolyF shapeA2 = {{0.9954f, 1.62f},
                     {2.9954f, 0.62f},
                     {2.9954f, 5.62f},
                     {0.9954f, 4.62f},
                     {0.9954f, 3.12f}};
    Line2F lineA2 = {{1.9575f, 3.13f}, {2.7853f, 3.03f}};

    EXPECT_EQ(geom.line_intersects_poly(lineA2, shapeA2), true);

    PolyF shapeA3 = {{-10.0f, -10.0f}, {10, -10.0f}, {10.0f, 10.0f}, {-10.0f, 10.0f}};
    Line2F lineA3 = {{1.9575f, 3.13f}, {2.7853f, 3.03f}};

    EXPECT_EQ(geom.line_intersects_poly(lineA3, shapeA3), true);

    RectF shapeA3Rect = RectF::with_size({-10, -10}, {20, 20});

    EXPECT_EQ(geom.line_intersects_rect(lineA3, shapeA3Rect), true);

    PolyF shapeB = {{20.5608f, 1603.62f},
                    {22.5608f, 1602.62f},
                    {22.5608f, 1607.62f},
                    {20.5608f, 1606.62f},
                    {20.5608f, 1605.12f}};
    Line2F lineB = {{21.7893f, 1605.07f}, {22.6173f, 1604.98f}};

    EXPECT_EQ(geom.line_intersects_poly(lineB, shapeB), true);

    PolyF shapeC = {{-10.0f, -10.0f}, {10.0f, -10.0f}, {10.0f, 10.0f}, {-10.0f, 10.0f}};
    PolyF shapeC2 = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};

    EXPECT_EQ(geom.poly_intersects_poly(shapeC2, shapeC), true);
    EXPECT_EQ(geom.poly_intersects_poly(shapeC, shapeC2), true);
    EXPECT_EQ(geom.poly_contains(shapeC, Vec2F(0, 0)), true);
    auto overlapArea = geom.poly_overlap_area(shapeC, shapeC2);
    ASSERT_TRUE(overlapArea);
    EXPECT_TRUE(std::fabs(*overlapArea - 4) < 0.0001f);
}

TEST(WorldGeometryTest, PreparedAttackKeepsBothSeamPiecesBetweenBodies) {
    WorldGeometry geometry(100, 32);
    PolyF attack(RectF(98, 5, 103, 9));
    WorldGeometry::PolygonBatch wave(geometry, attack);
    EXPECT_TRUE(wave.intersects(PolyF(RectF(1, 4, 4, 8))));
    EXPECT_FALSE(wave.intersects(PolyF(RectF(4, 5, 5, 9))));
    EXPECT_TRUE(wave.intersects(PolyF(RectF(96, 6, 99, 7))));
    EXPECT_FALSE(wave.intersects(PolyF(RectF(-1, 10, 1, 11))));
    EXPECT_TRUE(wave.intersects(PolyF(RectF(-1, 6, 1, 7))));
}

TEST(WorldGeometryTest, WrappedCircleInteriorAndTangency) {
    WorldGeometry geometry(100, 32);
    RectF right(98, 0, 104, 10);
    RectF left(-4, 0, 2, 10);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {1, 5}, 1), true);
    EXPECT_EQ(geometry.rect_intersects_circle(left, {99, 5}, 0), true);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {5, 5}, 1), true);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {6, 5}, 1), false);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {1, 12}, 1), false);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {1, 11}, 1), true);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {1, -1}, 1), true);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {1, -2}, 1), false);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {1, 5}, -1), true);
    EXPECT_EQ(geometry.rect_intersects_circle(right, {5, 5}, -1), false);
    EXPECT_EQ(geometry.rect_intersects_circle(RectF(-40, 0, 170, 10), {305, 5}, 0), true);
}

TEST(WorldGeometryTest, FirstPolygonHitFollowsLineDirectionAcrossSeam) {
    WorldGeometry geometry(100, 32);
    PolyF poly{{-3, 1}, {3, 1}, {3, 9}, {-3, 9}};
    auto forward = geometry.line_intersects_poly_at({{92, 5}, {108, 5}}, poly);
    auto backward = geometry.line_intersects_poly_at({{108, 5}, {92, 5}}, poly);
    ASSERT_TRUE(forward && *forward);
    ASSERT_TRUE(backward && *backward);
    EXPECT_EQ(**forward, Vec2F(97, 5));
    EXPECT_EQ(**backward, Vec2F(3, 5));
}

TEST(WorldGeometryTest, FirstHitWithinOneSegmentIgnoresPolygonStartVertex) {
    WorldGeometry geometry(100, 32);
    PolyF poly{{-3, 1}, {3, 1}, {3, 9}, {-3, 9}};
    auto check = [&](float from, float to, float expectedX) {
        auto hit = geometry.line_intersects_poly_at({{from, 5}, {to, 5}}, poly);
        ASSERT_TRUE(hit && *hit);
        EXPECT_FLOAT_EQ((**hit)[0], expectedX);
        EXPECT_FLOAT_EQ((**hit)[1], 5);
    };
    for (int i = 0; i < 4; ++i) {
        check(5, 99, 97);
        check(95, 1, 3);
        check(1, 99, 1);
        check(99, 1, 99);
        check(0, 100, 0);
        check(100, 0, 100);
        auto& vertices = poly.vertices();
        std::ranges::rotate(vertices, vertices.begin() + 1);
    }
}

TEST(WorldGeometryTest, UnwrappedNearestPointPreservesFloatTarget) {
    WorldGeometry flat(0, 32);
    EXPECT_EQ(flat.nearest_to(33554432.0f, 1.0f), 1.0f);
    EXPECT_EQ(flat.nearest_to(Vec2F(-33554432, 8), Vec2F(-1, 5)), Vec2F(-1, 5));
}

TEST(WorldGeometryTest, InterpolatorRetainsWrapAndThresholdAfterGeometryExpires) {
    auto smooth = WorldGeometry(100, 32).x_lerp_function(4.0f);
    auto jump = WorldGeometry(100, 32).x_lerp_function(3.0f);
    EXPECT_FLOAT_EQ(smooth(0.5f, 98, 2), 100);
    EXPECT_FLOAT_EQ(jump(0.5f, 98, 2), 102);
    auto hold = WorldGeometry().lerp_function();
    EXPECT_EQ(hold(1, {7, 8}, {11, 12}), Vec2F(7, 8));
}

TEST(WorldGeometryTest, IntegerExtremesAndExactSeam) {
    constexpr int LOW = std::numeric_limits<int>::min();
    constexpr int HIGH = std::numeric_limits<int>::max();
    WorldGeometry geometry(100, 32);
    EXPECT_EQ(geometry.pdiff(HIGH, LOW), 95);
    EXPECT_EQ(geometry.diff(HIGH, LOW), -5);
    EXPECT_EQ(geometry.diff(50, 0), 50);
    EXPECT_EQ(geometry.diff(0, 50), -50);
    EXPECT_EQ(WorldGeometry().nearest_to(HIGH, LOW), LOW);
    EXPECT_EQ(geometry.nearest_to(HIGH, LOW), HIGH);
    EXPECT_EQ(geometry.diff(10, -40), -50);
    EXPECT_EQ(geometry.diff(Vec2I(10, HIGH), Vec2I(9, LOW)), Vec2I(1, HIGH));
    WorldGeometry wide(std::numeric_limits<unsigned>::max(), 32);
    EXPECT_EQ(wide.index(-1), std::numeric_limits<unsigned>::max() - 1);
    EXPECT_FALSE(wide.equal({-1, 0}, {-2, 0}));
    EXPECT_FALSE(wide.split_x_region(Vec2I(-2, -1)).has_value());
    auto nearLimit = geometry.split_x_region(Vec2I(HIGH - 1, HIGH));
    ASSERT_TRUE(nearLimit);
    ASSERT_EQ(nearLimit->size(), 1u);
    EXPECT_EQ((*nearLimit)[0], Vec2I(46, 47));
    auto exact = geometry.split_rect(RectI(-3, LOW, 0, HIGH));
    ASSERT_TRUE(exact);
    ASSERT_EQ(exact->size(), 1u);
    EXPECT_EQ((*exact)[0], RectI(97, LOW, 100, HIGH));
}

TEST(WorldGeometryTest, PresentationUsesShortestGeometryWithoutAdvancingState) {
    WorldGeometry geometry(Vec2U{100, 100});
    PresentationPosition position;
    position.reset({99, 5});
    position.advance({1, 9});
    EXPECT_EQ(position.sample(geometry, 0.0f), Vec2F(-1, 5));
    EXPECT_EQ(position.sample(geometry, 0.5f), Vec2F(0, 7));
    EXPECT_EQ(position.sample(geometry, 1.0f), Vec2F(1, 9));
    // Display count and ordering cannot advance either simulation endpoint.
    EXPECT_EQ(position.sample(geometry, 0.25f), Vec2F(-0.5f, 6));
    EXPECT_EQ(position.sample(geometry, 0.5f), Vec2F(0, 7));
    EXPECT_EQ(position.current, Vec2F(1, 9));
    EXPECT_EQ(position.previous, Vec2F(99, 5));
}

TEST(WorldGeometryTest, PresentationDiscontinuitiesCollapseBothEndpoints) {
    WorldGeometry geometry(Vec2U{100, 100});
    PresentationPosition position;
    position.reset({10, 5});
    position.advance({11, 6});
    position.reset({60, 40});
    EXPECT_EQ(position.sample(geometry, 0.0f), Vec2F(60, 40));
    EXPECT_EQ(position.sample(geometry, 0.5f), Vec2F(60, 40));
    EXPECT_EQ(position.sample(geometry, 1.0f), Vec2F(60, 40));
    position.advance({62, 42});
    EXPECT_EQ(position.sample(geometry, -1.0f), Vec2F(60, 40));
    EXPECT_EQ(position.sample(geometry, 2.0f), Vec2F(62, 42));
}

TEST(WorldGeometryTest, PresentationCorrectionPolicyPreservesContinuousMovement) {
    WorldGeometry geometry(Vec2U{1000, 100});
    PresentationPosition position;
    position.reset({99, 5});
    position.advance({99, 5});
    EXPECT_TRUE(position.finish({101, 5}, geometry, 8.0f));
    EXPECT_EQ(position.sample(geometry, 0.5f), Vec2F(100, 5));
    position.advance({101, 5});
    EXPECT_FALSE(position.finish({301, 5}, geometry, 8.0f));
    EXPECT_EQ(position.sample(geometry, 0.0f), Vec2F(301, 5));
    EXPECT_EQ(position.sample(geometry, 0.5f), Vec2F(301, 5));
    // The world supplies a larger speed-derived allowance to fast projectiles.
    position.advance({301, 5});
    EXPECT_TRUE(position.finish({321, 5}, geometry, 80.0f));
    EXPECT_EQ(position.sample(geometry, 0.5f), Vec2F(311, 5));
    position.reset({999, 5});
    position.advance({999, 5});
    EXPECT_TRUE(position.finish({1, 5}, geometry, 8.0f));
    EXPECT_EQ(position.sample(geometry, 0.5f), Vec2F(0, 5));
}
