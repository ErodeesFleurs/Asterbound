#include "gtest/gtest.h"

import std;
import star.color;
import star.entity_rendering_types;
import star.game_types;
import star.json;
import star.liquid_types;
import star.material_types;
import star.string;
import star.vector;

using namespace Star;

namespace {

TEST(EntityRenderingTypes, LayerSpellingsAndUnsignedPacking) {
    EXPECT_EQ(parse_render_layer("pReViEwObJeCt"), RENDER_LAYER_PREVIEW_OBJECT);
    EXPECT_EQ(parse_render_layer("Player+3"), RENDER_LAYER_PLAYER + 3u);
    EXPECT_EQ(parse_render_layer("Player-3"), RENDER_LAYER_PLAYER - 3u);
    EXPECT_EQ(parse_render_layer("Player+-3"), RENDER_LAYER_PLAYER - 3u);
    EXPECT_EQ(parse_render_layer("Player--3"), RENDER_LAYER_PLAYER + 3u);
    EXPECT_EQ(parse_render_layer("Player--2147483648"), RENDER_LAYER_PLAYER + 0x80000000u);
    EXPECT_EQ(parse_render_layer("Player+-2147483648"), RENDER_LAYER_PLAYER - 0x80000000u);
    EXPECT_FALSE(parse_render_layer("Player-3+2"));
    EXPECT_FALSE(parse_render_layer("Player++3"));
    EXPECT_FALSE(parse_render_layer("Player-"));
    EXPECT_FALSE(parse_render_layer("unknown"));
    EXPECT_EQ(vehicle_layer_offset(std::numeric_limits<EntityId>::min(), 1), 1u);
    EXPECT_EQ(vehicle_layer_offset(std::numeric_limits<EntityId>::max(), 2),
              RENDER_LAYER_LOWER_MASK - 1u);
    EXPECT_EQ(vehicle_layer_offset(-1, 0), RENDER_LAYER_LOWER_MASK - 3u);
}

TEST(EntityRenderingTypes, PreviewDefaultsAndBarSchema) {
    PreviewTile blank;
    EXPECT_FALSE(blank.foreground);
    EXPECT_FALSE(blank.updateMatId);
    EXPECT_FALSE(blank.updateLight);
    EXPECT_EQ(blank.matId, NULL_MATERIAL_ID);
    EXPECT_EQ(blank.liqId, EMPTY_LIQUID_ID);
    EXPECT_EQ(blank.hueShift, 0);
    EXPECT_EQ(blank.colorVariant, DEFAULT_MATERIAL_COLOR_VARIANT);
    PreviewTile liquid(Vec2I(2, 3), LiquidId{5});
    EXPECT_TRUE(liquid.foreground);
    EXPECT_EQ(liquid.liqId, 5);
    EXPECT_EQ(liquid.matId, NULL_MATERIAL_ID);

    auto bar = OverheadBar::create(JsonObject{{"percentage", .25f},
                                              {"color", JsonArray{12, 34, 56}},
                                              {"position", JsonArray{4, 5}},
                                              {"detailOnly", true}});
    ASSERT_TRUE(bar) << bar.error().what();
    EXPECT_EQ(bar->entityPosition, Vec2F(4, 5));
    EXPECT_EQ(bar->percentage, .25f);
    EXPECT_TRUE(bar->detailOnly);
    EXPECT_FALSE(bar->icon);
}

}  // namespace
