import std;
import star.hash;
import star.string;
import star.warping;

#include "gtest/gtest.h"

using namespace Star;

TEST(Warping, InstanceWorldLevelsHaveConsistentKeyOrder) {
    struct LevelCase {
        std::optional<std::uint32_t> bits;
        int rank;
    };
    constexpr auto LEVELS = std::to_array<LevelCase>({
        {{}, 0},
        {0xff800000u, 1},  // Negative infinity
        {0xbf800000u, 2},  // -1
        {0x80000001u, 3},  // Negative subnormal
        {0x80000000u, 4},  // -0
        {0x00000000u, 4},  // +0
        {0x00000001u, 5},  // Positive subnormal
        {0x3f800000u, 6},  // 1
        {0x40000000u, 7},  // 2
        {0x7f800000u, 8},  // Positive infinity
        {0x7fc00000u, 9},  // Quiet NaN
        {0xff800001u, 9},  // Negative signaling NaN
    });
    auto setLevel = [](InstanceWorldId& id, LevelCase const& level) {
        if (level.bits)
            std::memcpy(&id.level.emplace(), &*level.bits, sizeof(float));
        else
            id.level.reset();
    };
    InstanceWorldId lhs{"key-order"};
    InstanceWorldId rhs{"key-order"};
    ValueHash<InstanceWorldId> const hash;
    for (auto const& left : LEVELS) {
        setLevel(lhs, left);
        for (auto const& right : LEVELS) {
            SCOPED_TRACE(testing::Message() << "level bits " << left.bits.value_or(0) << " vs "
                                            << right.bits.value_or(0));
            setLevel(rhs, right);
            EXPECT_EQ(lhs < rhs, left.rank < right.rank);
            EXPECT_EQ(lhs == rhs, left.rank == right.rank);
            if (left.rank == right.rank)
                EXPECT_EQ(hash(lhs), hash(rhs));
        }
    }
}
