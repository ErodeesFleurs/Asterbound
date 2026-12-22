#include "gtest/gtest.h"

import std;
import star.collision_block;
import star.data_stream;
import star.data_stream_devices;
import star.game_types;
import star.list;
import star.material_types;
import star.net_packets;
import star.tile_damage;
import star.tile_modification;
import star.vector;

using namespace Star;

namespace {

TEST(TileEditWire, ReplacementKeepsPlacementTagAndVersionedDamageFlag) {
    constexpr std::array<char, 25> BYTES{
        1, 0,    0,      0,    2, 0, 0, 0, 3,  // One edit at (2, 3).
        1, 4,    0x12,   0x34, 1, 0,  // Material, foreground block override, explicit zero hue.
        3, 0x3f, '\x80', 0,    0, 0, 0, 0, 5, 1  // Beamish, amount, harvest, v7 applyDamage.
    };
    PlaceMaterial material{TileLayer::Foreground, 0x1234, MaterialHue{0},
                           TileCollisionOverride::Block};
    ReplaceTileListPacket packet({{{2, 3}, material}}, {TileDamageType::Beamish, 1.0f, 5}, true);
    ReplaceTileListPacket decoded;
    for (unsigned version : {7, 6, 4}) {
        SCOPED_TRACE(version);
        auto bytes = std::span(BYTES).first(version >= 7 ? BYTES.size() : BYTES.size() - 1);
        DataStreamBuffer out;
        out.set_stream_compatibility_version(version);
        ASSERT_TRUE(packet.write(out));
        EXPECT_TRUE(std::ranges::equal(out.span(), bytes));
        DataStreamExternalBuffer in(bytes);
        in.set_stream_compatibility_version(version);
        ASSERT_TRUE(decoded.read(in));
        ASSERT_EQ(in.remaining(), 0u);
        ASSERT_EQ(decoded.modifications.size(), 1u);
        auto placed = std::get_if<PlaceMaterial>(&decoded.modifications.front().second);
        ASSERT_TRUE(placed);
        EXPECT_EQ(placed->layer, TileLayer::Foreground);
        EXPECT_EQ(placed->collisionOverride, TileCollisionOverride::Block);
        EXPECT_EQ(placed->materialHueShift, MaterialHue{0});
        EXPECT_EQ(decoded.applyDamage, version >= 7);
    }
}

}  // namespace
