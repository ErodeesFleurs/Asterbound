import std;
import star.json;
import star.json_extra;
import star.format;
import star.string;
import star.vector;
import star.bi_map;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.pane;

namespace Star {

std::expected<WidgetConstructResult, StarException>
GuiReader::dispatch(String const& type, String const& name, Json const& config) {
    std::string_view key = type.utf8();
    if (key == "button")
        return button_handler(name, config);
    if (key == "itemslot")
        return item_slot_handler(name, config);
    if (key == "itemgrid")
        return item_grid_handler(name, config);
    if (key == "list")
        return list_handler(name, config);
    if (key == "radioGroup")
        return radio_group_handler(name, config);
    if (key == "spinner")
        return spinner_handler(name, config);
    if (key == "slider")
        return slider_handler(name, config);
    if (key == "textbox")
        return textbox_handler(name, config);
    if (key == "stack")
        return stack_handler(name, config);
    if (key == "tabSet")
        return tab_set_handler(name, config);
    if (key == "scrollArea")
        return scroll_area_handler(name, config);
    if (key == "background")
        return background_handler(name, config);
    if (key == "panefeature")
        return pane_feature_handler(name, config);
    if (key == "title")
        return title_handler(name, config);
    return WidgetParser::dispatch(type, name, config);
}

std::expected<WidgetConstructResult, StarException> GuiReader::title_handler(String const&,
                                                                             Json const& config) {
    auto pane = ownerPane_.lock();
    if (!pane)
        return std::unexpected(StarException("Only Pane controls support the 'title' command"));
    auto title = config.get_string("title", "");
    if (!title)
        return std::unexpected(std::move(title.error()));
    auto subtitle = config.get_string("subtitle", "");
    if (!subtitle)
        return std::unexpected(std::move(subtitle.error()));
    auto iconConfig = config.get("icon", Json());
    if (!iconConfig)
        return std::unexpected(std::move(iconConfig.error()));
    if (iconConfig->is_null()) {
        pane->set_title_string(*title, *subtitle);
    } else {
        auto type = iconConfig->get_string("type");
        if (!type)
            return std::unexpected(std::move(type.error()));
        // Pane commands mutate the owner without producing an icon.
        if (*type == "background" || *type == "panefeature" || *type == "title")
            return std::unexpected(
                WidgetParserException("Title specified an incompatible icon type"));
        auto icon = dispatch(*type, "icon", *iconConfig);
        if (!icon)
            return std::unexpected(std::move(icon.error()));
        if (!icon->obj)
            return std::unexpected(
                WidgetParserException("Title specified an incompatible icon type"));
        auto result = pane->set_title(icon->obj, *title, *subtitle);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return WidgetConstructResult{};
}

std::expected<WidgetConstructResult, StarException>
GuiReader::pane_feature_handler(String const&, Json const& config) {
    auto pane = ownerPane_.lock();
    if (!pane)
        return std::unexpected(
            StarException("Only Pane controls support the 'panefeature' command"));
    auto anchorName = config.get_string("anchor", "None");
    if (!anchorName)
        return std::unexpected(std::move(anchorName.error()));
    if (!PANE_ANCHOR_NAMES)
        return std::unexpected(PANE_ANCHOR_NAMES.error());
    auto anchor = PANE_ANCHOR_NAMES->get_left(*anchorName);
    if (!anchor)
        return std::unexpected(std::move(anchor.error()));
    std::optional<Vec2I> anchorOffset;
    auto hasOffset = config.contains("offset");
    if (!hasOffset)
        return std::unexpected(std::move(hasOffset.error()));
    if (*hasOffset) {
        auto offsetConfig = config.get("offset");
        if (!offsetConfig)
            return std::unexpected(std::move(offsetConfig.error()));
        auto offset = json_to_vec2i(*offsetConfig);
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        anchorOffset = *offset;
    }
    auto positionLocked = config.get_bool("positionLocked", false);
    if (!positionLocked)
        return std::unexpected(std::move(positionLocked.error()));
    pane->set_anchor(anchor->get());
    if (anchorOffset)
        pane->set_anchor_offset(*anchorOffset);
    if (*positionLocked)
        pane->lock_position();
    return WidgetConstructResult{};
}

std::expected<WidgetConstructResult, StarException>
GuiReader::background_handler(String const&, Json const& config) {
    auto pane = ownerPane_.lock();
    if (!pane)
        return std::unexpected(
            StarException("Only Pane controls support the 'background' command"));
    auto header = config.get_string("fileHeader", "");
    if (!header)
        return std::unexpected(std::move(header.error()));
    auto body = config.get_string("fileBody", "");
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto footer = config.get_string("fileFooter", "");
    if (!footer)
        return std::unexpected(std::move(footer.error()));
    auto result = pane->set_bg(*header, *body, *footer);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return WidgetConstructResult{};
}

}  // namespace Star
