import std;
import star.format;
import star.vector;
import star.rect;
import star.list;
import star.casting;
import star.label_widget;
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
    if (members.empty()) {
        placements_.clear();
        bounds_ = {};
        return {};
    }

    // Compare by slot, not identity: a replacement with the same geometry still
    // needs its own position checked. Failed passes must never become cache hits.
    if (placements_.size() != members.size()) {
        valid_ = false;
        placements_.resize(members.size());
    }
    for (std::size_t i = 0; i < members.size(); ++i) {
        auto& child = *members[i];
        if (auto label = as_ref<LabelWidget>(child)) {
            if (auto refreshed = label->get().refresh_layout(); !refreshed)
                return refreshed;
        }
        auto& slot = placements_[i];
        auto const size = child.size();
        auto const local = child.local_bound_rect();
        if (valid_ && slot.size == size && slot.local == local &&
            slot.position == child.relative_position())
            continue;
        valid_ = false;
        slot.size = size;
        slot.local = local;
    }
    if (valid_)
        return {};
    return arrange_();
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
    valid_ = true;
    return {};
}

Vec2I VerticalLayout::size() const {
    return bounds_.size();
}

RectI VerticalLayout::local_bound_rect() const {
    return bounds_;
}

}  // namespace Star
