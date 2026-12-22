import std;
import star.format;
import star.memory;
import star.json;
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
import star.file;
import star.ref_ptr;
import star.logging;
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
import star.content_runtime;
import star.configuration;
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
import star.pane;

import star.mods_menu;
import star.widget_parsing;
import star.gui_reader;
import star.label_widget;
import star.button_group;
import star.button_widget;
import star.list_widget;
import star.image_widget;

namespace Star {

ModsMenu::ModsMenu(GuiContext& guiContext) : Pane(guiContext) {}

std::expected<std::shared_ptr<ModsMenu>, StarException> ModsMenu::create(GuiContext& guiContext) {
    auto menu = std::shared_ptr<ModsMenu>(new ModsMenu(guiContext));
    if (auto result = menu->initialize_pane(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = menu->init_(); !result)
        return std::unexpected(std::move(result.error()));
    return menu;
}

std::expected<void, StarException> ModsMenu::init_() {
    auto assets = context().content().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));

    GuiReader reader(context());
    reader.register_callback("linkbutton", [this](Widget&) { return open_link_(); });
    reader.register_callback("workshopbutton", [this](Widget&) { return open_workshop_(); });
    auto layout = (*assets)->json("/interface/modsmenu/modsmenu.config:paneLayout");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    if (auto result = reader.construct(*layout, *this); !result)
        return std::unexpected(std::move(result.error()));

    assetsSources_ = (*assets)->asset_sources();
    auto modList = require_child<ListWidget>("mods.list");
    if (!modList)
        return std::unexpected(std::move(modList.error()));
    modList_ = std::move(*modList);
    std::vector<std::shared_ptr<Widget>> rows;
    rows.reserve(assetsSources_.size());
    ListWidget::RowDefaults rowDefaults;
    for (auto const& assetsSource : assetsSources_) {
        auto metadata = (*assets)->asset_source_metadata(assetsSource);
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto listItem = modList_->construct_widget(rowDefaults);
        if (!listItem)
            return std::unexpected(std::move(listItem.error()));
        auto modName = (*listItem)->require_child<LabelWidget>("name");
        if (!modName)
            return std::unexpected(std::move(modName.error()));
        auto name = best_mod_name_(*metadata, assetsSource);
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (auto result = (*modName)->set_text(*name); !result)
            return std::unexpected(std::move(result.error()));
        if (auto iconImage = metadata->find_ref("icon")) {
            auto image = iconImage->get().as<String>();
            if (!image)
                return std::unexpected(std::move(image.error()));
            auto icon = (*listItem)->require_child<ImageWidget>("icon");
            if (!icon)
                return std::unexpected(std::move(icon.error()));
            if (auto result = (*icon)->set_image(*image); !result)
                return std::unexpected(std::move(result.error()));
        }
        rows.push_back(std::move(*listItem));
    }
    if (auto added = modList_->add_items(rows); !added)
        return added;

    for (auto const& [name, member] :
         {std::pair{String("modname"), &ModsMenu::modName_},
          std::pair{String("modauthor"), &ModsMenu::modAuthor_},
          std::pair{String("modversion"), &ModsMenu::modVersion_},
          std::pair{String("modpath"), &ModsMenu::modPath_},
          std::pair{String("moddescription"), &ModsMenu::modDescription_}}) {
        auto label = find_child<LabelWidget>(name);
        if (!label)
            return std::unexpected(std::move(label.error()));
        if (!*label)
            return std::unexpected(
                GuiException::format("Required mod label '{}' was not found", name));
        this->*member = std::move(*label);
    }
    auto linkButton = require_child<ButtonWidget>("linkbutton");
    if (!linkButton)
        return std::unexpected(std::move(linkButton.error()));
    linkButton_ = std::move(*linkButton);
    auto copyLinkButton = require_child<ButtonWidget>("copylinkbutton");
    if (!copyLinkButton)
        return std::unexpected(std::move(copyLinkButton.error()));
    copyLinkButton_ = std::move(*copyLinkButton);
    auto linkLabel = require_child<LabelWidget>("linklabel");
    if (!linkLabel)
        return std::unexpected(std::move(linkLabel.error()));
    auto copyLinkLabel = require_child<LabelWidget>("copylinklabel");
    if (!copyLinkLabel)
        return std::unexpected(std::move(copyLinkLabel.error()));
    auto workshopLinkButton = require_child<ButtonWidget>("workshopbutton");
    if (!workshopLinkButton)
        return std::unexpected(std::move(workshopLinkButton.error()));
    bool hasDesktopService =
        static_cast<bool>(context().application_controller()->desktop_service());
    (*workshopLinkButton)->set_enabled(hasDesktopService);
    if (auto result = linkButton_->set_visibility(hasDesktopService); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = copyLinkButton_->set_visibility(!hasDesktopService); !result)
        return std::unexpected(std::move(result.error()));
    linkButton_->set_enabled(false);
    copyLinkButton_->set_enabled(false);
    if (auto result = (*linkLabel)->set_visibility(hasDesktopService); !result)
        return std::unexpected(std::move(result.error()));
    return (*copyLinkLabel)->set_visibility(!hasDesktopService);
}

std::expected<void, StarException> ModsMenu::update(float dt) {
    if (auto result = Pane::update(dt); !result)
        return std::unexpected(std::move(result.error()));

    return refresh_selection_();
}

std::expected<void, StarException> ModsMenu::refresh_selection_() {
    std::size_t selectedItem = modList_->selected_item();
    if (selectedItem == npos) {
        if (displayedItem_ == npos)
            return {};
        displayedItem_.reset();
        for (auto label : {std::ref(*modName_), std::ref(*modAuthor_), std::ref(*modVersion_),
                           std::ref(*modPath_), std::ref(*modDescription_)}) {
            if (auto result = label.get().set_text(""); !result)
                return std::unexpected(std::move(result.error()));
        }
        displayedLink_.clear();
        linkButton_->set_enabled(false);
        copyLinkButton_->set_enabled(false);
    } else {
        auto source = assetsSources_.at(selectedItem);
        if (!source)
            return std::unexpected(std::move(source.error()));
        auto assets = context().content().get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto epoch = (*assets)->reload_epoch();
        if (displayedItem_ == selectedItem && displayedEpoch_ == epoch &&
            displayedAssets_.lock() == *assets)
            return {};
        displayedItem_.reset();
        auto metadata = (*assets)->asset_source_metadata(source->get());
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto name = best_mod_name_(*metadata, source->get());
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto author = metadata->value("author", "No Author Set").as<String>();
        if (!author)
            return std::unexpected(std::move(author.error()));
        auto version = metadata->value("version", "No Version Set").print_string();
        if (!version)
            return std::unexpected(std::move(version.error()));
        auto description = metadata->value("description", "").as<String>();
        if (!description)
            return std::unexpected(std::move(description.error()));
        auto link = metadata->value("link", "").as<String>();
        if (!link)
            return std::unexpected(std::move(link.error()));
        if (auto result = modName_->set_text(*name); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = modAuthor_->set_text(*author); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = modVersion_->set_text(*version); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = modPath_->set_text(source->get()); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = modDescription_->set_text(*description); !result)
            return std::unexpected(std::move(result.error()));
        linkButton_->set_enabled(!link->empty());
        copyLinkButton_->set_enabled(!link->empty());
        displayedLink_ = std::move(*link);
        displayedAssets_ = *assets;
        displayedEpoch_ = epoch;
    }
    displayedItem_ = selectedItem;
    return {};
}

std::expected<String, StarException> ModsMenu::best_mod_name_(JsonObject const& metadata,
                                                              String const& sourcePath) {
    if (auto value = metadata.find_ref("friendlyName"))
        return value->get().as<String>();
    if (auto value = metadata.find_ref("name"))
        return value->get().as<String>();
    String baseName = File::base_name(sourcePath);
    auto contains = baseName.contains(".");
    if (!contains)
        return std::unexpected(std::move(contains.error()));
    if (*contains) {
        if (auto result = baseName.rextract("."); !result)
            return std::unexpected(std::move(result.error()));
    }
    return baseName;
}

std::expected<void, StarException> ModsMenu::open_link_() {
    if (auto refreshed = refresh_selection_(); !refreshed)
        return refreshed;
    if (displayedLink_.empty())
        return {};
    if (auto desktopService = context().application_controller()->desktop_service())
        desktopService->open_url(displayedLink_);
    else
        context().set_clipboard(displayedLink_);
    return {};
}

std::expected<void, StarException> ModsMenu::open_workshop_() {
    if (auto desktopService = context().application_controller()->desktop_service()) {
        auto assets = context().content().get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/interface/modsmenu/modsmenu.config:workshopLink");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto link = config->as<String>();
        if (!link)
            return std::unexpected(std::move(link.error()));
        desktopService->open_url(*link);
    }
    return {};
}

}  // namespace Star
