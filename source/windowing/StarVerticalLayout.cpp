import std;
import star.format;
import star.vector;
import star.rect;
import star.list;
import star.anchor_types;
import star.widget;
import star.layout;
import star.vertical_layout;

namespace Star {

VerticalLayout::VerticalLayout(GuiContext& context, VerticalLayoutConfig config)
    : Layout(context),
      config_(config) {
    disable_scissoring();
}

std::expected<void, StarException> VerticalLayout::update(float dt) {
    if (auto updated = Layout::update(dt); !updated)
        return updated;
    if (auto refreshed = refresh_labels_(); !refreshed)
        return refreshed;
    if (!needs_layout_())
        return {};

    placements_.resize(members.size());
    for (std::size_t i = 0; i < members.size(); ++i) {
        placements_[i].size = members[i]->size();
        placements_[i].local = members[i]->local_bound_rect();
    }
    auto const previous = bounds_;
    if (members.empty())
        bounds_ = {};
    else if (auto arranged = arrange_(); !arranged)
        return arranged;
    if (bounds_ != previous)
        geometry_changed();
    layout_complete_();
    return {};
}

std::expected<void, StarException> VerticalLayout::arrange_() {
    int width{};
    std::int64_t advance{}, low{}, high{};
    // Negative gaps can reverse the stacking direction. Anchor the occupied
    // interval, not just the distance between the first and last endpoints.
    for (auto const& slot : std::views::reverse(placements_)) {
        width = std::max(width, slot.size[0]);
        low = std::min(low, advance);
        advance += slot.size[1];
        high = std::max(high, advance);
        advance += config_.verticalSpacing;
    }
    auto const height = high - low;
    if (!std::in_range<int>(height))
        return std::unexpected(GuiException("Vertical layout height out of range"));

    auto left_edge = [&](std::int64_t w) -> std::int64_t {
        if (config_.horizontalAnchor == HorizontalAnchor::RightAnchor)
            return -w;
        if (config_.horizontalAnchor == HorizontalAnchor::HMidAnchor)
            return -w / 2;
        return 0;
    };
    std::int64_t bottom{};
    if (config_.verticalAnchor == VerticalAnchor::TopAnchor)
        bottom = -height;
    else if (config_.verticalAnchor == VerticalAnchor::VMidAnchor)
        bottom = -height / 2;
    auto cursor = config_.fillDown ? bottom + high : bottom - low;
    for (auto& slot : std::views::reverse(placements_)) {
        auto const childSize = slot.size;
        auto const left = left_edge(childSize[0]);
        auto const base = config_.fillDown ? cursor - childSize[1] : cursor;
        // The size controls stacking; text, lists and nested layouts can have
        // a different local origin and extent.
        auto const& local = slot.local;
        auto const x = left - local.x_min();
        auto const y = base - local.y_min();
        if (!std::in_range<int>(x) || !std::in_range<int>(y) || !std::in_range<int>(left) ||
            !std::in_range<int>(base) || !std::in_range<int>(x + local.x_max()) ||
            !std::in_range<int>(y + local.y_max()))
            return std::unexpected(GuiException("Vertical layout position out of range"));
        slot.position = {static_cast<int>(x), static_cast<int>(y)};
        cursor = config_.fillDown ? base - config_.verticalSpacing
                                  : base + childSize[1] + config_.verticalSpacing;
    }

    bounds_ = RectI::with_size({static_cast<int>(left_edge(width)), static_cast<int>(bottom)},
                               {width, static_cast<int>(height)});
    for (auto i = members.size(); i-- > 0;)
        members[i]->set_position_if_changed(placements_[i].position);
    return {};
}

Vec2I VerticalLayout::size() const {
    return bounds_.size();
}

RectI VerticalLayout::local_bound_rect() const {
    return bounds_;
}

}  // namespace Star
