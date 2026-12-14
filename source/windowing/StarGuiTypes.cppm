module;

import std;
import star.asset_path;
import star.string;
import star.bi_map;

namespace Star {

struct ImageStretchSet {
    enum class ImageStretchType { Stretch, Repeat };

    AssetPath begin;
    AssetPath inner;
    AssetPath end;
    ImageStretchType type{ImageStretchType::Stretch};

    [[nodiscard]] bool fully_populated() const {
        return !inner.basePath.empty() && !begin.basePath.empty() && !end.basePath.empty();
    }
};

enum class GuiDirection { Horizontal, Vertical };
inline constexpr auto GUI_DIRECTION_NAMES =
    sorted_enum_names(std::to_array<std::pair<GuiDirection, std::string_view>>({
        {GuiDirection::Horizontal, "horizontal"},
        {GuiDirection::Vertical, "vertical"},
    }));

[[nodiscard]] constexpr std::size_t direction_axis(GuiDirection direction) noexcept {
    return direction == GuiDirection::Horizontal ? 0u : 1u;
}

}  // namespace Star

export module star.gui_types;

export namespace Star {
using ::Star::ImageStretchSet;
using ::Star::GuiDirection;
using ::Star::GUI_DIRECTION_NAMES;
using ::Star::direction_axis;
}  // namespace Star
