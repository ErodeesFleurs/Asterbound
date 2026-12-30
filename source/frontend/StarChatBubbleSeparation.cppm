module;

import std;
import star.rect;
import star.list;
import star.format;

import star.vector;
namespace Star {

template <std::movable T>
struct BubbleState {
    T contents;
    Vec2F idealDestination;
    Vec2F currentDestination;
    RectF boundBox;
    Vec2F separatedOffset;
    RectF separatedBox;
    Vec2F currentOffset;
    Vec2F previousOffset;
    bool presentationContinuous = false;

    Vec2F sample_offset(float alpha) const {
        if (!presentationContinuous)
            return currentOffset;
        return previousOffset + std::clamp(alpha, 0.0f, 1.0f) * (currentOffset - previousOffset);
    }

    void reset_presentation() {
        previousOffset = currentOffset;
        presentationContinuous = false;
    }
};

namespace bubble_detail {

class EdgeIndex {
public:
    RectF separate(RectF box,
                   std::optional<std::reference_wrapper<RectF const>> previous = {}) const;
    void insert(RectF const& box);
    void clear();
    void append(RectF const& box);
    void sort();
private:
    std::vector<RectF> left_;
    std::vector<RectF> right_;
};

template <typename Function, typename State, typename Value>
concept bubble_visitor = requires(Function& visit, State& state, Value& value) {
    { std::invoke(visit, state, value) } -> std::same_as<std::expected<void, StarException>>;
};

}  // namespace bubble_detail

template <std::movable T>
class BubbleSeparator {
public:
    using Bubble = BubbleState<T>;

    explicit BubbleSeparator(float tweenFactor = 0.5f, float movementThreshold = 2.0f)
        : tweenFactor_(tweenFactor),
          movementThreshold_(movementThreshold) {}

    float tween_factor() const {
        return tweenFactor_;
    }
    void set_tween_factor(float factor) {
        tweenFactor_ = factor;
    }

    float movement_threshold() const {
        return movementThreshold_;
    }
    void set_movement_threshold(float threshold) {
        movementThreshold_ = threshold;
    }

    void add_bubble(Vec2F position, RectF boundBox, T contents, unsigned margin = 0) {
        boundBox.set_y_max(boundBox.y_max() + static_cast<float>(margin));
        RectF separated = edges_.separate(boundBox);
        edges_.insert(separated);
        Vec2F offset = separated.min() - boundBox.min();
        bubbles_.insert_sorted(Bubble{.contents = std::move(contents),
                                      .idealDestination = position,
                                      .currentDestination = position,
                                      .boundBox = boundBox,
                                      .separatedOffset = offset,
                                      .separatedBox = separated,
                                      .currentOffset = offset,
                                      .previousOffset = offset},
                               compare_bubble_y_);
    }

    template <typename Predicate>
    requires std::predicate<Predicate&, Bubble const&, T&>
    void filter(Predicate&& keep) {
        auto size = bubbles_.size();
        bubbles_.filter([&](Bubble& bubble) {
            return std::invoke(keep, std::as_const(bubble), bubble.contents);
        });
        if (size != bubbles_.size())
            rebuild_edges_();
    }

    template <typename Predicate>
    requires std::copy_constructible<T> && std::predicate<Predicate&, Bubble const&, T const&>
    List<Bubble> filtered(Predicate&& keep) const {
        List<Bubble> result;
        for (auto const& bubble : bubbles_)
            if (std::invoke(keep, bubble, bubble.contents))
                result.push_back(bubble);
        return result;
    }

    template <typename Function>
    requires bubble_detail::bubble_visitor<Function, Bubble, T>
    [[nodiscard]] std::expected<void, StarException> update_destinations(Function&& visit) {
        for (auto& bubble : bubbles_) {
            auto result = std::invoke(visit, bubble, bubble.contents);
            if (!result)
                return result;
        }

        // All bubbles solve against the same previous tick, excluding exactly
        // their own old rectangle. Publish the new geometry only after the pass.
        bool edgesChanged = false;
        for (auto& bubble : bubbles_) {
            auto bounds = RectF::with_center(bubble.idealDestination, bubble.boundBox.size());
            auto separated = edges_.separate(bounds, std::cref(bubble.separatedBox));
            edgesChanged |= separated != bubble.separatedBox;
            bubble.currentDestination = bubble.idealDestination;
            bubble.boundBox = bounds;
            bubble.separatedOffset = separated.min() - bounds.min();
            bubble.separatedBox = separated;
        }
        if (edgesChanged)
            rebuild_edges_();
        if (!std::ranges::is_sorted(bubbles_, compare_bubble_y_))
            bubbles_.sort(compare_bubble_y_);
        return {};
    }

    template <typename Function>
    requires bubble_detail::bubble_visitor<Function, Bubble const, T const>
    [[nodiscard]] std::expected<void, StarException> for_each(Function&& visit) const {
        for (auto const& bubble : bubbles_) {
            auto result = std::invoke(visit, bubble, bubble.contents);
            if (!result)
                return result;
        }
        return {};
    }

    void update(float) {
        for (auto& bubble : bubbles_) {
            bubble.previousOffset = bubble.currentOffset;
            bubble.currentOffset += tweenFactor_ * (bubble.separatedOffset - bubble.currentOffset);
            if (!bubble.presentationContinuous)
                bubble.previousOffset = bubble.currentOffset;
            bubble.presentationContinuous = true;
        }
    }

    void reset_presentation() {
        for (auto& bubble : bubbles_)
            bubble.reset_presentation();
    }

    void clear() {
        bubbles_.clear();
        edges_.clear();
    }

    bool empty() const {
        return bubbles_.empty();
    }
private:
    void rebuild_edges_() {
        edges_.clear();
        for (auto const& bubble : bubbles_)
            edges_.append(bubble.separatedBox);
        edges_.sort();
    }

    static bool compare_bubble_y_(Bubble const& a, Bubble const& b) {
        return a.currentDestination[1] < b.currentDestination[1];
    }

    float tweenFactor_;
    float movementThreshold_;
    List<Bubble> bubbles_;
    bubble_detail::EdgeIndex edges_;
};
}  // namespace Star

export module star.chat_bubble_separation;

export namespace Star {
using ::Star::BubbleState;
using ::Star::BubbleSeparator;
}  // namespace Star

export namespace Star::bubble_detail {
using ::Star::bubble_detail::EdgeIndex;
}
