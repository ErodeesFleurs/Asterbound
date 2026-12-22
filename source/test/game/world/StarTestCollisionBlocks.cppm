module;
#include "gtest/gtest.h"

export module star.test_collision_blocks;

import std;
import star.collision_block;
import star.list;
import star.map;
import star.poly;
import star.rect;
import star.vector;

export namespace Star {

CollisionKind deterministic_collision_kind(int x, int y) {
    std::uint32_t hash = static_cast<std::uint32_t>(x) * 0x9e3779b1u +
                         static_cast<std::uint32_t>(y) * 0x85ebca6bu + 0x27d4eb2fu;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;
    auto const roll = hash % 16;
    if (roll < 7)
        return CollisionKind::None;
    if (roll < 10)
        return CollisionKind::Platform;
    if (roll < 13)
        return CollisionKind::Dynamic;
    if (roll < 14)
        return CollisionKind::Slippery;
    return CollisionKind::Block;
}

void expect_same_collision_blocks(List<CollisionBlock> const& actual,
                                  List<CollisionBlock> const& expected) {
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        SCOPED_TRACE(i);
        EXPECT_EQ(actual[i].kind, expected[i].kind);
        EXPECT_EQ(actual[i].space, expected[i].space);
        EXPECT_EQ(actual[i].polyBounds, expected[i].polyBounds);
        EXPECT_EQ(actual[i].poly, expected[i].poly);
    }
}

void expect_same_collision_blocks_by_space(List<CollisionBlock> const& observed,
                                           List<CollisionBlock> const& expected) {
    Map<Vec2I, List<CollisionBlock>> observedBySpace;
    for (auto const& block : observed)
        observedBySpace[block.space].push_back(block);
    Map<Vec2I, List<CollisionBlock>> expectedBySpace;
    for (auto const& block : expected)
        expectedBySpace[block.space].push_back(block);
    EXPECT_EQ(observedBySpace.size(), expectedBySpace.size());
    for (auto const& [space, blocks] : expectedBySpace) {
        SCOPED_TRACE(space[0]);
        SCOPED_TRACE(space[1]);
        auto const found = observedBySpace.find(space);
        ASSERT_NE(found, observedBySpace.end());
        expect_same_collision_blocks(found->second, blocks);
    }
}

}  // namespace Star
