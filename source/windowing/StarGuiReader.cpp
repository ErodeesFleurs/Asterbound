import std;
import star.json;
import star.json_extra;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.pane;

namespace Star {

GuiReader::GuiReader(GuiContext& context) : WidgetParser(context) {
    constructors["background"] = [&reader = *this](String const& name, Json const& config) {
        return reader.background_handler(name, config);
    };
    constructors["button"] = [&reader = *this](String const& name, Json const& config) {
        return reader.button_handler(name, config);
    };
    constructors["itemslot"] = [&reader = *this](String const& name, Json const& config) {
        return reader.item_slot_handler(name, config);
    };
    constructors["itemgrid"] = [&reader = *this](String const& name, Json const& config) {
        return reader.item_grid_handler(name, config);
    };
    constructors["list"] = [&reader = *this](String const& name, Json const& config) {
        return reader.list_handler(name, config);
    };
    constructors["panefeature"] = [&reader = *this](String const& name, Json const& config) {
        return reader.pane_feature_handler(name, config);
    };
    constructors["radioGroup"] = [&reader = *this](String const& name, Json const& config) {
        return reader.radio_group_handler(name, config);
    };
    constructors["spinner"] = [&reader = *this](String const& name, Json const& config) {
        return reader.spinner_handler(name, config);
    };
    constructors["slider"] = [&reader = *this](String const& name, Json const& config) {
        return reader.slider_handler(name, config);
    };
    constructors["textbox"] = [&reader = *this](String const& name, Json const& config) {
        return reader.textbox_handler(name, config);
    };
    constructors["title"] = [&reader = *this](String const& name, Json const& config) {
        return reader.title_handler(name, config);
    };
    constructors["stack"] = [&reader = *this](String const& name, Json const& config) {
        return reader.stack_handler(name, config);
    };
    constructors["tabSet"] = [&reader = *this](String const& name, Json const& config) {
        return reader.tab_set_handler(name, config);
    };
    constructors["scrollArea"] = [&reader = *this](String const& name, Json const& config) {
        return reader.scroll_area_handler(name, config);
    };
}

std::expected<WidgetConstructResult, StarException> GuiReader::title_handler(String const&,
                                                                             Json const& config) {
    auto pane = ownerPane.lock();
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
        auto icon = make_single("icon", *iconConfig);
        if (!icon)
            return std::unexpected(std::move(icon.error()));
        if (!*icon)
            return std::unexpected(
                WidgetParserException("Title specified an incompatible icon type"));
        auto result = pane->set_title(*icon, *title, *subtitle);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return WidgetConstructResult{};
}

std::expected<WidgetConstructResult, StarException>
GuiReader::pane_feature_handler(String const&, Json const& config) {
    auto pane = ownerPane.lock();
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
    pane->set_anchor(anchor->get());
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
        pane->set_anchor_offset(*offset);
    }
    auto positionLocked = config.get_bool("positionLocked", false);
    if (!positionLocked)
        return std::unexpected(std::move(positionLocked.error()));
    if (*positionLocked)
        pane->lock_position();
    return WidgetConstructResult{};
}

std::expected<WidgetConstructResult, StarException>
GuiReader::background_handler(String const&, Json const& config) {
    auto pane = ownerPane.lock();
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
