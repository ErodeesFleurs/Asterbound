module;

import std;
import star.format;
import star.string;
import star.vector;
import star.bi_map;
import star.game_types;

namespace Star {

struct ImageStretchSet {
    // how does inner fill up space?
    enum class ImageStretchType { Stretch, Repeat };

    String begin;
    String inner;
    String end;
    ImageStretchType type;

    bool fully_populated() const;
};

enum class GuiDirection { Horizontal, Vertical };
extern std::expected<EnumMap<GuiDirection>, StarException> const GUI_DIRECTION_NAMES;

GuiDirection other_direction(GuiDirection direction);

template <typename T>
T directional_value_from_vector(GuiDirection direction, Vector<T, 2> const& vec);

[[nodiscard]] std::expected<String, StarException> rarity_border(String border);

template <typename T>
T& directional_value_from_vector(GuiDirection direction, Vector<T, 2> const& vec) {
    switch (direction) {
        case GuiDirection::Horizontal:
            return vec[0];
        case GuiDirection::Vertical:
            return vec[1];
    }
}

}  // namespace Star

export module star.gui_types;

export namespace Star {
using ::Star::ImageStretchSet;
using ::Star::GuiDirection;
using ::Star::GUI_DIRECTION_NAMES;
using ::Star::other_direction;
using ::Star::directional_value_from_vector;
using ::Star::rarity_border;
}  // namespace Star
