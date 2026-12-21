import std;
import star.format;
import star.vector;
import star.list;
import star.gui_context;
import star.widget;
import star.layout;
import star.flow_layout;

namespace Star {

FlowLayout::FlowLayout(GuiContext& context) : Layout(context) {}

std::expected<void, StarException> FlowLayout::update(float dt) {
    if (auto updated = Layout::update(dt); !updated)
        return updated;
    return update_layout();
}

std::expected<void, StarException> FlowLayout::update_layout() {
    if (auto refreshed = refresh_labels_(); !refreshed)
        return refreshed;

    auto const layoutSize = size();
    if (!needs_layout_() && arrangedSize_ == layoutSize)
        return {};
    if (members.empty()) {
        occupiedHeight_ = 0;
        arrangedSize_ = layoutSize;
        layout_complete_();
        return {};
    }
    std::int64_t x{};
    std::int64_t rowTop{layoutSize[1]};
    int rowHeight{};
    std::int64_t bottom{rowTop};
    // Stage the whole pass: a late coordinate error must not move earlier children.
    positions_.resize(members.size());
    auto position = positions_.begin();
    // Zero-width children and negative spacing can leave an occupied row at x == 0.
    bool occupied{};
    for (auto const& child : members) {
        auto const childSize = child->size();
        if (wrap_ && occupied && x + childSize[0] > layoutSize[0]) {
            x = 0;
            rowTop -= std::int64_t{rowHeight} + spacing_[1];
            rowHeight = 0;
        }

        auto const y = rowTop - childSize[1];
        if (!std::in_range<int>(x) || !std::in_range<int>(y))
            return std::unexpected(GuiException("Flow layout position out of range"));
        *position++ = {static_cast<int>(x), static_cast<int>(y)};
        bottom = std::min(bottom, y);
        rowHeight = std::max(rowHeight, childSize[1]);
        x += std::int64_t{childSize[0]} + spacing_[0];
        occupied = true;
    }
    auto const height = static_cast<int>(
        std::min<std::int64_t>(layoutSize[1] - bottom, std::numeric_limits<int>::max()));
    if (fitHeight_ && height != layoutSize[1]) {
        // Wrapping only depends on width. Move the row origin once instead of
        // measuring and placing every child again at the new height.
        auto const shift = std::int64_t{height} - layoutSize[1];
        for (auto& target : positions_) {
            auto const y = target[1] + shift;
            if (!std::in_range<int>(y))
                return std::unexpected(GuiException("Flow layout position out of range"));
            target[1] = static_cast<int>(y);
        }
        set_size({layoutSize[0], height});
    }
    for (std::size_t i = 0; i < members.size(); ++i)
        members[i]->set_position_if_changed(positions_[i]);
    occupiedHeight_ = height;
    arrangedSize_ = size();
    layout_complete_();
    return {};
}

void FlowLayout::set_spacing(Vec2I const& spacing) {
    childPositionChanged |= spacing_ != spacing;
    spacing_ = spacing;
}

void FlowLayout::set_wrapping(bool wrap) {
    childPositionChanged |= wrap_ != wrap;
    wrap_ = wrap;
}

void FlowLayout::set_fit_height(bool fit) {
    childPositionChanged |= fitHeight_ != fit;
    fitHeight_ = fit;
}

}  // namespace Star
