import std;
import star.json;
import star.json_schema;
import star.json_codec;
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
    auto pane = ownerPane.lock();
    if (!pane)
        return std::unexpected(WidgetParserException("Only Pane controls support the 'title' command"));
    struct Title {
        String title, subtitle;
        Json icon;
    } text;
    static constexpr auto TITLE = json_read_schema(
        json_fields::read_defaulted("title", &Title::title),
        json_fields::read_defaulted("subtitle", &Title::subtitle),
        json_fields::read_if_present("icon", &Title::icon));
    if (auto read = TITLE.read_into(config, text); !read)
        return std::unexpected(std::move(read.error()));
    if (text.icon.is_null()) {
        pane->set_title_string(text.title, text.subtitle);
    } else {
        auto type = text.icon.get<String>("type");
        if (!type)
            return std::unexpected(std::move(type.error()));
        // Pane commands mutate the owner without producing an icon.
        if (*type == "background" || *type == "panefeature" || *type == "title")
            return std::unexpected(
                WidgetParserException("Title specified an incompatible icon type"));
        auto icon = dispatch(*type, "icon", text.icon);
        if (!icon)
            return icon;
        if (!icon->obj)
            return std::unexpected(
                WidgetParserException("Title specified an incompatible icon type"));
        if (auto result = pane->set_title(icon->obj, text.title, text.subtitle); !result)
            return std::unexpected(std::move(result.error()));
    }
    return WidgetConstructResult{};
}

std::expected<WidgetConstructResult, StarException>
GuiReader::pane_feature_handler(String const&, Json const& config) {
    auto pane = ownerPane.lock();
    if (!pane)
        return std::unexpected(
            WidgetParserException("Only Pane controls support the 'panefeature' command"));
    auto anchorName = config.get<String>("anchor", "None");
    if (!anchorName)
        return std::unexpected(std::move(anchorName.error()));
    auto anchor = enum_value<PANE_ANCHOR_NAMES>(*anchorName);
    if (!anchor)
        return std::unexpected(std::move(anchor.error()));
    std::optional<Vec2I> anchorOffset;
    auto hasOffset = config.contains("offset");
    if (!hasOffset)
        return std::unexpected(std::move(hasOffset.error()));
    if (*hasOffset) {
        auto offset = config.get<Vec2I>("offset");
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        anchorOffset = *offset;
    }
    auto positionLocked = config.get<bool>("positionLocked", false);
    if (!positionLocked)
        return std::unexpected(std::move(positionLocked.error()));
    pane->set_anchor(*anchor);
    if (anchorOffset)
        pane->set_anchor_offset(*anchorOffset);
    if (*positionLocked)
        pane->lock_position();
    return WidgetConstructResult{};
}

std::expected<WidgetConstructResult, StarException>
GuiReader::background_handler(String const&, Json const& config) {
    auto pane = ownerPane.lock();
    if (!pane)
        return std::unexpected(
            WidgetParserException("Only Pane controls support the 'background' command"));
    struct Background {
        String header, body, footer;
    } background;
    using json_fields::read_defaulted;
    static constexpr auto BACKGROUND = json_read_schema(
        read_defaulted("fileHeader", &Background::header),
        read_defaulted("fileBody", &Background::body),
        read_defaulted("fileFooter", &Background::footer));
    if (auto read = BACKGROUND.read_into(config, background); !read)
        return std::unexpected(std::move(read.error()));
    if (auto result = pane->set_bg(background.header, background.body, background.footer); !result)
        return std::unexpected(std::move(result.error()));
    return WidgetConstructResult{};
}

}  // namespace Star
