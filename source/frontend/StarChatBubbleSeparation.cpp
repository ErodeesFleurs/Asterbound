import std;
import star.chat_bubble_separation;
import star.rect;
import star.vector;

namespace Star::bubble_detail {
namespace {
float left_edge(RectF const& box) {
    return box.x_min();
}
float right_edge(RectF const& box) {
    return box.x_max();
}
}  // namespace

RectF EdgeIndex::separate(RectF box,
                          std::optional<std::reference_wrapper<RectF const>> previous) const {
    // Every strict X overlap is in BOTH prefixes. Scan only the smaller one;
    // stopping at an intervening non-overlap could hide a containing rectangle.
    auto leftCount =
        std::ranges::lower_bound(left_, box.x_max(), std::less{}, left_edge) - left_.begin();
    auto rightCount =
        std::ranges::lower_bound(right_, box.x_min(), std::greater{}, right_edge) - right_.begin();
    auto candidates = leftCount <= rightCount ? std::span(left_).first(leftCount)
                                              : std::span(right_).first(rightCount);
    auto width = box.width();
    while (true) {
        auto height = box.height();
        auto centerY = box.center()[1];
        auto nextBottom = box.y_min();
        bool skippedSelf = false;
        for (auto const& other : candidates) {
            if (!other.intersects(box, false))
                continue;
            if (!skippedSelf && previous && other == previous->get()) {
                skippedSelf = true;
                continue;
            }
            auto otherWidth = other.width();
            if (otherWidth < width)
                continue;
            if (otherWidth == width) {
                auto otherHeight = other.height();
                if (otherHeight < height || (otherHeight == height && other.center()[1] > centerY))
                    continue;
            }
            nextBottom = std::max(nextBottom, other.y_max());
        }
        if (nextBottom == box.y_min())
            return box;
        // Move above the union of this iteration's box and its blockers.
        nextBottom = std::max(nextBottom, box.y_max());
        box.set_y_min(nextBottom);
        box.set_y_max(nextBottom + height);
    }
}

void EdgeIndex::insert(RectF const& box) {
    left_.insert(std::ranges::upper_bound(left_, box.x_min(), std::less{}, left_edge), box);
    right_.insert(std::ranges::upper_bound(right_, box.x_max(), std::greater{}, right_edge), box);
}

void EdgeIndex::clear() {
    left_.clear();
    right_.clear();
}

void EdgeIndex::append(RectF const& box) {
    left_.push_back(box);
    right_.push_back(box);
}

void EdgeIndex::sort() {
    std::ranges::sort(left_, std::less{}, left_edge);
    std::ranges::sort(right_, std::greater{}, right_edge);
}

}  // namespace Star::bubble_detail
