import std;
import star.chat_bubble_separation;
import star.format;
import star.list;
import star.rect;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

namespace {
std::optional<RectF> separate_against(List<RectF> const& obstacles, RectF box) {
    BubbleSeparator<int> separator(1.0f);
    int id = 0;
    for (auto const& obstacle : obstacles)
        separator.add_bubble(obstacle.center(), obstacle, id++);
    auto prepared = separator.update_destinations(
        [](BubbleState<int>&, int&) -> std::expected<void, StarException> { return {}; });
    EXPECT_TRUE(prepared);
    separator.add_bubble(box.center(), box, -1);
    auto matches = separator.filtered([](BubbleState<int> const&, int id) { return id == -1; });
    EXPECT_EQ(matches.size(), 1u);
    std::optional<RectF> result;
    for (auto const& match : matches)
        result = match.separatedBox;
    return result;
}
}  // namespace

TEST(ChatBubbleSeparation, ContainingProjectionsNeedBothEdgeQueries) {
    RectF box{0, 2, 10, 8};
    RectF containing{-100, 0, 100, 10};
    // A nonoverlapping neighbor hides the containing rectangle in one ordering.
    EXPECT_EQ(separate_against({containing, {-20, 20, -10, 30}}, box), (RectF{0, 10, 10, 16}));
    EXPECT_EQ(separate_against({containing, {20, 20, 30, 30}}, box), (RectF{0, 10, 10, 16}));
}

TEST(ChatBubbleSeparation, EqualSizesRespectVerticalPriorityAndTouchingEdges) {
    RectF box{0, 0, 10, 10};
    EXPECT_EQ(separate_against({{0, 5, 10, 15}}, box), box);
    EXPECT_EQ(separate_against({{0, -5, 10, 5}}, box), (RectF{0, 10, 10, 20}));
    EXPECT_EQ(separate_against({box}, box), (RectF{0, 10, 10, 20}));
    EXPECT_EQ(separate_against({{10, 0, 20, 10}, {0, 10, 10, 20}}, box), box);
}

TEST(ChatBubbleSeparation, MixedSizesChainWithoutChangingDimensions) {
    RectF box{0, 0, 10, 10};
    auto result =
        separate_against({{-5, 0, 15, 10}, {-2, 12, 13, 22}, {0, 24, 10, 44}}, RectF{0, 4, 10, 14});
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (RectF{0, 44, 10, 54}));
    EXPECT_EQ(result->size(), box.size());
    EXPECT_EQ(separate_against({{1, -5, 9, 50}}, box), box);
}
