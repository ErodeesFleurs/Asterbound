module;

import std;
import star.format;
import star.bi_map;
import star.json;
import star.string;
import star.string_view;

namespace Star {

enum class HorizontalAnchor { LeftAnchor, HMidAnchor, RightAnchor };
inline constexpr auto HORIZONTAL_ANCHOR_NAMES =
    sorted_enum_names(std::to_array<std::pair<HorizontalAnchor, std::string_view>>({
        {HorizontalAnchor::LeftAnchor, "left"},
        {HorizontalAnchor::HMidAnchor, "mid"},
        {HorizontalAnchor::RightAnchor, "right"},
    }));
static_assert(valid_enum_names<HORIZONTAL_ANCHOR_NAMES>());

enum class VerticalAnchor { BottomAnchor, VMidAnchor, TopAnchor };
inline constexpr auto VERTICAL_ANCHOR_NAMES =
    sorted_enum_names(std::to_array<std::pair<VerticalAnchor, std::string_view>>({
        {VerticalAnchor::BottomAnchor, "bottom"},
        {VerticalAnchor::VMidAnchor, "mid"},
        {VerticalAnchor::TopAnchor, "top"},
    }));
static_assert(valid_enum_names<VERTICAL_ANCHOR_NAMES>());

namespace anchor_detail {
inline std::expected<std::optional<StringView>, StarException> field(Json const& config,
                                                                     String const& key) {
    auto value = config.find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value || (*value)->get().is_null())
        return std::nullopt;
    auto text = (*value)->get().string_ref();
    if (!text)
        return std::unexpected(std::move(text.error()));
    return StringView(text->get());
}

template <auto const& names, typename Anchor>
std::expected<Anchor, StarException> parse(std::optional<StringView> name, Anchor fallback) {
    if (name)
        return enum_value<names>(*name);
    return fallback;
}
}  // namespace anchor_detail

inline std::expected<std::pair<HorizontalAnchor, VerticalAnchor>, StarException>
text_anchors(Json const& config, String const& hKey, HorizontalAnchor horizontal,
             String const& vKey, VerticalAnchor vertical) {
    auto h = anchor_detail::field(config, hKey);
    if (!h)
        return std::unexpected(std::move(h.error()));
    auto x = anchor_detail::parse<HORIZONTAL_ANCHOR_NAMES>(*h, horizontal);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto v = anchor_detail::field(config, vKey);
    if (!v)
        return std::unexpected(std::move(v.error()));
    auto y = anchor_detail::parse<VERTICAL_ANCHOR_NAMES>(*v, vertical);
    if (!y)
        return std::unexpected(std::move(y.error()));
    return std::pair{*x, *y};
}

inline std::expected<std::pair<HorizontalAnchor, VerticalAnchor>, StarException>
widget_anchors(Json const& config, VerticalAnchor vertical) {
    // Widget configs validate both field types before resolving either name.
    auto h = anchor_detail::field(config, "hAnchor");
    if (!h)
        return std::unexpected(std::move(h.error()));
    auto v = anchor_detail::field(config, "vAnchor");
    if (!v)
        return std::unexpected(std::move(v.error()));
    auto x = anchor_detail::parse<HORIZONTAL_ANCHOR_NAMES>(*h, HorizontalAnchor::LeftAnchor);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = anchor_detail::parse<VERTICAL_ANCHOR_NAMES>(*v, vertical);
    if (!y)
        return std::unexpected(std::move(y.error()));
    return std::pair{*x, *y};
}

}  // namespace Star

export module star.anchor_types;

export namespace Star {
using ::Star::HorizontalAnchor;
using ::Star::HORIZONTAL_ANCHOR_NAMES;
using ::Star::VerticalAnchor;
using ::Star::VERTICAL_ANCHOR_NAMES;
using ::Star::text_anchors;
using ::Star::widget_anchors;
}  // namespace Star
