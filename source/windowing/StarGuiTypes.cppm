module;

import std;
import star.asset_path;
import star.directives;
import star.format;
import star.json;
import star.string;
import star.bi_map;

namespace Star {

struct ImageStretchSet {
    enum class ImageStretchType { Stretch, Repeat };

    AssetPath begin;
    AssetPath inner;
    AssetPath end;
    ImageStretchType type{ImageStretchType::Stretch};

    // A frame or directive without a base is invalid, not an omitted cap.
    [[nodiscard]] static bool has_image(AssetPath const& path) {
        return !path.basePath.empty() || path.subPath || !path.directives.empty();
    }

    [[nodiscard]] bool fully_populated() const {
        return has_image(inner) && has_image(begin) && has_image(end);
    }

    enum class NullImage { Reject, Clear };

    [[nodiscard]] std::expected<void, StarException> set_images(Json const& images,
                                                                NullImage nulls) {
        auto read = [&](String const& key) -> std::expected<std::string_view, StarException> {
            auto field = images.find(key);
            if (!field)
                return std::unexpected(std::move(field.error()));
            if (!*field || (nulls == NullImage::Clear && (*field)->get().is_null()))
                return std::string_view{};
            auto value = (*field)->get().string_ref();
            if (!value)
                return std::unexpected(std::move(value.error()));
            return value->get().utf8();
        };

        // Validate the whole Lua update before changing any of the three paths.
        auto first = read("begin");
        if (!first)
            return std::unexpected(std::move(first.error()));
        auto middle = read("inner");
        if (!middle)
            return std::unexpected(std::move(middle.error()));
        auto last = read("end");
        if (!last)
            return std::unexpected(std::move(last.error()));

        auto assign = [](AssetPath& path, std::string_view value) {
            if (path.basePath != value || path.subPath || !path.directives.empty())
                path = AssetPath(value);
            else
                path.script = ImageScriptScope::current();
        };
        assign(begin, *first);
        assign(inner, *middle);
        assign(end, *last);
        return {};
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
