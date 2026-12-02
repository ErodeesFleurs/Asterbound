module;

import std;
import star.format;
import star.bi_map;

namespace Star {

enum class HorizontalAnchor { LeftAnchor, HMidAnchor, RightAnchor };
extern std::expected<EnumMap<HorizontalAnchor>, StarException> const HORIZONTAL_ANCHOR_NAMES;

enum class VerticalAnchor { BottomAnchor, VMidAnchor, TopAnchor };
extern std::expected<EnumMap<VerticalAnchor>, StarException> const VERTICAL_ANCHOR_NAMES;

}  // namespace Star

export module star.anchor_types;

export namespace Star {
using ::Star::HorizontalAnchor;
using ::Star::HORIZONTAL_ANCHOR_NAMES;
using ::Star::VerticalAnchor;
using ::Star::VERTICAL_ANCHOR_NAMES;
}  // namespace Star
