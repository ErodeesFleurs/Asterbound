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

    // Reuse the measured sizes as staging space for checked positions.
    placements_.clear();
    placements_.reserve(members.size());
    int width{};
    std::int64_t height{};
    for (auto const& child : members) {
        auto const childSize = child->size();
        width = std::max(width, childSize[0]);
        if (!placements_.empty())
            height += config_.verticalSpacing;
        height += childSize[1];
        placements_.push_back(childSize);
    }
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
    if (!std::in_range<int>(bottom))
        return std::unexpected(GuiException("Vertical layout origin out of range"));

    auto cursor = config_.fillDown ? bottom + height : bottom;
    for (auto i = members.size(); i-- > 0;) {
        auto const childSize = placements_[i];
        auto const left = left_edge(childSize[0]);
        auto const base = config_.fillDown ? cursor - childSize[1] : cursor;
        // The size controls stacking; text, lists and nested layouts can have
        // a different local origin and extent.
        auto const local = members[i]->local_bound_rect();
        auto const x = left - local.x_min();
        auto const y = base - local.y_min();
        if (!std::in_range<int>(x) || !std::in_range<int>(y) || !std::in_range<int>(left)
            || !std::in_range<int>(base) || !std::in_range<int>(x + local.x_max())
            || !std::in_range<int>(y + local.y_max()))
            return std::unexpected(GuiException("Vertical layout position out of range"));
        placements_[i] = {static_cast<int>(x), static_cast<int>(y)};
        cursor = config_.fillDown ? base - config_.verticalSpacing
                                  : base + childSize[1] + config_.verticalSpacing;
    }

    bounds_ = RectI::with_size({static_cast<int>(left_edge(width)), static_cast<int>(bottom)},
                               {width, static_cast<int>(height)});
    for (auto i = members.size(); i-- > 0;)
        members[i]->set_position_if_changed(placements_[i]);
    return {};
}

Vec2I VerticalLayout::size() const {
    return bounds_.size();
}

RectI VerticalLayout::local_bound_rect() const {
    return bounds_;
}

}  // namespace Star
