import std;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.force_regions;
import star.format;
import star.json;
import star.line;
import star.list;
import star.poly;
import star.rect;
import star.set;
import star.string;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

namespace {

static_assert(physics_force_region<DirectionalForceRegion const&> &&
              physics_force_region<RadialForceRegion> &&
              physics_force_region<GradientForceRegion> &&
              !physics_force_region<PhysicsForceRegion>);

TEST(ForceRegions, JsonPrecedenceAndFilters) {
    JsonObject config{{"type", "dIrEcTiOnAlFoRcErEgIoN"},
                      {"rectRegion", JsonArray{1, 2, 5, 6}},
                      {"xTargetVelocity", 0},
                      {"yTargetVelocity", Json()},
                      {"controlForce", -4},
                      {"categoryBlacklist", Json()}};
    auto parsed = json_to_physics_force_region(config);
    ASSERT_TRUE(parsed) << parsed.error().what();
    auto const& directional = std::get<DirectionalForceRegion>(*parsed);
    EXPECT_EQ(directional.bounding_box(), RectF(1, 2, 5, 6));
    EXPECT_EQ(directional.xTargetVelocity, 0);
    EXPECT_FALSE(directional.yTargetVelocity);
    EXPECT_EQ(directional.controlForce, -4);
    EXPECT_TRUE(directional.categoryFilter.check({}));
    EXPECT_TRUE(directional.categoryFilter.check({"actor"}));

    config["type"] = "GradientForceRegion";
    config["gradient"] = JsonArray{JsonArray{0, 0}, JsonArray{0, 1}};
    config["baseTargetVelocity"] = -5;
    config["baseControlForce"] = 6;
    config["polyRegion"] = JsonArray{JsonArray{-4, -3}, JsonArray{0, -3}, JsonArray{-4, 0}};
    config["categoryWhitelist"] = JsonArray{"actor"};
    parsed = json_to_physics_force_region(config);
    ASSERT_TRUE(parsed) << parsed.error().what();
    auto const& gradient = std::get<GradientForceRegion>(*parsed);
    EXPECT_EQ(gradient.bounding_box(), RectF(-4, -3, 0, 0));
    EXPECT_TRUE(gradient.categoryFilter.check({"other", "actor"}));
    EXPECT_FALSE(gradient.categoryFilter.check({}));
    config["categoryBlacklist"] = JsonArray{"actor"};
    auto conflict = json_to_physics_force_region(config);
    ASSERT_FALSE(conflict);
    EXPECT_NE(std::string_view(conflict.error().what()).find("Cannot specify both"),
              std::string_view::npos);
    config["categoryWhitelist"] = Json();
    auto blacklist = json_to_physics_category_filter(config);
    ASSERT_TRUE(blacklist);
    EXPECT_FALSE(blacklist->check({"actor"}));
    EXPECT_TRUE(blacklist->check({"other"}));

    // Explicit null is an invalid polygon, not a request to fall back to the valid rectangle.
    config["polyRegion"] = Json();
    EXPECT_FALSE(json_to_physics_force_region(config));
    config["type"] = "other";
    auto unknown = json_to_physics_force_region(config);
    ASSERT_FALSE(unknown);
    EXPECT_NE(std::string_view(unknown.error().what())
                  .find("No such physics force region type 'other'"),
              std::string_view::npos);
}

TEST(ForceRegions, JsonGeometryDomain) {
    JsonObject radial{{"outerRadius", 4},
                      {"innerRadius", 0},
                      {"targetRadialVelocity", -3},
                      {"controlForce", 2}};
    auto parsed = RadialForceRegion::from_json(radial);
    ASSERT_TRUE(parsed);
    EXPECT_EQ(parsed->bounding_box(), RectF(-4, -4, 4, 4));
    radial["innerRadius"] = 4;
    EXPECT_TRUE(RadialForceRegion::from_json(radial));
    radial["innerRadius"] = -1;
    EXPECT_FALSE(RadialForceRegion::from_json(radial));
    radial["innerRadius"] = 5;
    EXPECT_FALSE(RadialForceRegion::from_json(radial));
    radial["innerRadius"] = radial["outerRadius"] = 0;
    EXPECT_TRUE(RadialForceRegion::from_json(radial));
    radial["outerRadius"] = 1e100;
    EXPECT_FALSE(RadialForceRegion::from_json(radial));
    radial["outerRadius"] = 2;
    radial["center"] = JsonArray{1e100, 0};
    EXPECT_FALSE(RadialForceRegion::from_json(radial));

    JsonObject gradient{{"rectRegion", JsonArray{0, 0, 2, 3}},
                        {"gradient", JsonArray{JsonArray{1, 2}, JsonArray{1, 2}}},
                        {"baseTargetVelocity", -1},
                        {"baseControlForce", 3}};
    EXPECT_FALSE(GradientForceRegion::from_json(gradient));
    gradient["gradient"] = JsonArray{JsonArray{0, 0}, JsonArray{1e30, 0}};
    EXPECT_FALSE(GradientForceRegion::from_json(gradient));  // squared length overflows float
    gradient["gradient"] = JsonArray{JsonArray{0, 0}, JsonArray{1, 0}};
    gradient["baseControlForce"] = 1e100;
    EXPECT_FALSE(GradientForceRegion::from_json(gradient));
}

TEST(ForceRegions, LegacyWireLayout) {
    PolyF polygon(RectF(-1, -2, 3, 4));
    auto filter = PhysicsCategoryFilter::whitelist({"actor"});
    auto check = [](PhysicsForceRegion const& region, DataStreamBuffer const& legacy) {
        auto bytes = DataStreamBuffer::serialize(region);
        ASSERT_TRUE(bytes);
        EXPECT_EQ(*bytes, legacy.data());
        auto decoded = DataStreamBuffer::deserialize<PhysicsForceRegion>(legacy.span());
        ASSERT_TRUE(decoded) << decoded.error().what();
        EXPECT_EQ(*decoded, region);
    };
    DataStreamBuffer directional;
    ASSERT_TRUE(directional << std::uint8_t{0} << polygon << false << true << -3.f << 2.f
                            << std::uint32_t{0} << StringSet{"actor"});
    check(DirectionalForceRegion{polygon, {}, -3.f, 2.f, filter}, directional);
    DataStreamBuffer radial;
    ASSERT_TRUE(radial << std::uint8_t{1} << Vec2F(2, 4) << 5.f << 5.f << -1.f << 2.f
                       << std::uint32_t{1} << StringSet{});
    check(RadialForceRegion{{2, 4}, 5, 5, -1, 2, {}}, radial);
    DataStreamBuffer gradient;
    ASSERT_TRUE(gradient << std::uint8_t{2} << polygon << Vec2F(1, 2) << Vec2F(-3, 4) << -6.f << 7.f
                         << std::uint32_t{0} << StringSet{"actor"});
    check(GradientForceRegion{polygon, Line2F({1, 2}, {-3, 4}), -6, 7, filter}, gradient);
}

TEST(ForceRegions, InvalidWireDoesNotReplaceValues) {
    RadialForceRegion original{{2, 3}, 4, 1, -6, 5, PhysicsCategoryFilter::whitelist({"actor"})};
    auto radial = original;
    auto checkRadii = [&](std::uint32_t outer, float inner) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire << Vec2F() << outer << inner << 1.f << 2.f << std::uint32_t{1}
                         << StringSet{});
        auto result = DataStreamBuffer::deserialize(radial, wire.span());
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().is<DataStreamException>());
        EXPECT_EQ(radial, original);
    };
    checkRadii(0x7fc00001u,
               0.f);  // NaN payload, independent of compiler floating-point assumptions
    checkRadii(0x7f800000u, 0.f);
    checkRadii(std::bit_cast<std::uint32_t>(2.f), 3.f);
    checkRadii(std::bit_cast<std::uint32_t>(2.f), -1.f);
    DataStreamBuffer badGradient;
    PolyF polygon(RectF(0, 0, 2, 3));
    ASSERT_TRUE(badGradient << polygon << Vec2F(1, 2) << Vec2F(1, 2) << 3.f << 4.f
                            << std::uint32_t{1} << StringSet{});
    GradientForceRegion gradient{polygon, Line2F({3, 0}, {0, 4}), 3, 4, {}};
    auto previous = gradient;
    EXPECT_FALSE(DataStreamBuffer::deserialize(gradient, badGradient.span()));
    EXPECT_EQ(gradient, previous);
    DataStreamBuffer badFilter;
    ASSERT_TRUE(badFilter << std::uint32_t{2} << StringSet{});
    auto filter = original.categoryFilter;
    EXPECT_FALSE(DataStreamBuffer::deserialize(filter, badFilter.span()));
    EXPECT_EQ(filter, original.categoryFilter);
}

}  // namespace
