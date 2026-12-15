import std;
import star.casting;
import star.format;
import star.vector;
import star.list;
import star.gui_context;
import star.widget;
import star.label_widget;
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
    if (members.empty()) {
        occupiedHeight_ = 0;
        return {};
    }

    // Finish fallible measurements before moving any children.
    for (auto const& child : members) {
        if (auto label = as_ref<LabelWidget>(*child)) {
            if (auto refreshed = label->get().refresh_layout(); !refreshed)
                return refreshed;
        }
    }

    auto const layoutSize = size();
    std::int64_t x{};
    std::int64_t rowTop{layoutSize[1]};
    int rowHeight{};
    std::int64_t bottom{rowTop};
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
        Vec2I const target{static_cast<int>(x), static_cast<int>(y)};
        if (child->relative_position() != target)
            child->set_position(target);
        bottom = std::min(bottom, y);
        rowHeight = std::max(rowHeight, childSize[1]);
        x += std::int64_t{childSize[0]} + spacing_[0];
        occupied = true;
    }
    occupiedHeight_ = static_cast<int>(
        std::min<std::int64_t>(layoutSize[1] - bottom, std::numeric_limits<int>::max()));
    return {};
}

void FlowLayout::set_spacing(Vec2I const& spacing) {
    spacing_ = spacing;
}

void FlowLayout::set_wrapping(bool wrap) {
    wrap_ = wrap;
}

}  // namespace Star
