import std;
import star.pane;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

TEST(PaneAnchorMath, OddDimensionsAndOversizedPanesKeepIntegerOrigins) {
    struct AnchorCase {
        PaneAnchor anchor;
        Vec2I normal;
        Vec2I oversized;
    };
    for (auto const& test : std::to_array<AnchorCase>({
             {PaneAnchor::None, {0, 0}, {0, 0}},
             {PaneAnchor::BottomLeft, {0, 0}, {0, 0}},
             {PaneAnchor::BottomRight, {699, 0}, {-3, 0}},
             {PaneAnchor::TopLeft, {0, 399}, {0, -5}},
             {PaneAnchor::TopRight, {699, 399}, {-3, -5}},
             {PaneAnchor::CenterBottom, {349, 0}, {-1, 0}},
             {PaneAnchor::CenterTop, {349, 399}, {-1, -5}},
             {PaneAnchor::CenterLeft, {0, 199}, {0, -2}},
             {PaneAnchor::CenterRight, {699, 199}, {-3, -2}},
             {PaneAnchor::Center, {349, 199}, {-1, -2}},
         })) {
        SCOPED_TRACE(std::to_underlying(test.anchor));
        EXPECT_EQ(pane_anchor_base(test.anchor, {801, 603}, {102, 204}), test.normal);
        EXPECT_EQ(pane_anchor_base(test.anchor, {801, 603}, {804, 608}), test.oversized);
    }
}
