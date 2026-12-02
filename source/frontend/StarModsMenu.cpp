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
    if (auto result = menu->initializePane(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = menu->init_(); !result)
        return std::unexpected(std::move(result.error()));
    return menu;
}

std::expected<void, StarException> ModsMenu::init_() {
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));

    GuiReader reader(context());
    reader.registerCallback("linkbutton", [this](Widget&) { return open_link_(); });
    reader.registerCallback("workshopbutton", [this](Widget&) { return open_workshop_(); });
    auto layout = (*assets)->json("/interface/modsmenu/modsmenu.config:paneLayout");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    if (auto result = reader.construct(*layout, *this); !result)
        return std::unexpected(std::move(result.error()));

    assetsSources_ = (*assets)->asset_sources();
    auto modList = requireChild<ListWidget>("mods.list");
    if (!modList)
        return std::unexpected(std::move(modList.error()));
    modList_ = std::move(*modList);
    for (auto const& assetsSource : assetsSources_) {
        auto metadata = (*assets)->asset_source_metadata(assetsSource);
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto listItem = modList_->addItem();
        if (!listItem)
            return std::unexpected(std::move(listItem.error()));
        auto modName = (*listItem)->requireChild<LabelWidget>("name");
        if (!modName)
            return std::unexpected(std::move(modName.error()));
        auto name = best_mod_name_(*metadata, assetsSource);
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (auto result = (*modName)->setText(*name); !result)
            return std::unexpected(std::move(result.error()));
        if (auto iconImage = metadata->find_ref("icon")) {
            auto image = iconImage->get().to_string();
            if (!image)
                return std::unexpected(std::move(image.error()));
            auto icon = (*listItem)->requireChild<ImageWidget>("icon");
            if (!icon)
                return std::unexpected(std::move(icon.error()));
            if (auto result = (*icon)->setImage(*image); !result)
                return std::unexpected(std::move(result.error()));
        }
    }

    for (auto const& [name, member] :
         {std::pair{String("modname"), &ModsMenu::modName_},
          std::pair{String("modauthor"), &ModsMenu::modAuthor_},
          std::pair{String("modversion"), &ModsMenu::modVersion_},
          std::pair{String("modpath"), &ModsMenu::modPath_},
          std::pair{String("moddescription"), &ModsMenu::modDescription_}}) {
        auto label = findChild<LabelWidget>(name);
        if (!label)
            return std::unexpected(std::move(label.error()));
        if (!*label)
            return std::unexpected(
                GuiException::format("Required mod label '{}' was not found", name));
        this->*member = std::move(*label);
    }
    auto linkButton = requireChild<ButtonWidget>("linkbutton");
    if (!linkButton)
        return std::unexpected(std::move(linkButton.error()));
    linkButton_ = std::move(*linkButton);
    auto copyLinkButton = requireChild<ButtonWidget>("copylinkbutton");
    if (!copyLinkButton)
        return std::unexpected(std::move(copyLinkButton.error()));
    copyLinkButton_ = std::move(*copyLinkButton);
    auto linkLabel = requireChild<LabelWidget>("linklabel");
    if (!linkLabel)
        return std::unexpected(std::move(linkLabel.error()));
    auto copyLinkLabel = requireChild<LabelWidget>("copylinklabel");
    if (!copyLinkLabel)
        return std::unexpected(std::move(copyLinkLabel.error()));
    auto workshopLinkButton = requireChild<ButtonWidget>("workshopbutton");
    if (!workshopLinkButton)
        return std::unexpected(std::move(workshopLinkButton.error()));
    bool hasDesktopService = static_cast<bool>(context().applicationController()->desktopService());
    (*workshopLinkButton)->setEnabled(hasDesktopService);
    if (auto result = linkButton_->setVisibility(hasDesktopService); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = copyLinkButton_->setVisibility(!hasDesktopService); !result)
        return std::unexpected(std::move(result.error()));
    linkButton_->setEnabled(false);
    copyLinkButton_->setEnabled(false);
    if (auto result = (*linkLabel)->setVisibility(hasDesktopService); !result)
        return std::unexpected(std::move(result.error()));
    return (*copyLinkLabel)->setVisibility(!hasDesktopService);
}

std::expected<void, StarException> ModsMenu::update(float dt) {
    if (auto result = Pane::update(dt); !result)
        return std::unexpected(std::move(result.error()));

    std::size_t selectedItem = modList_->selectedItem();
    if (selectedItem == npos) {
        for (auto label : {std::ref(*modName_), std::ref(*modAuthor_), std::ref(*modVersion_),
                           std::ref(*modPath_), std::ref(*modDescription_)}) {
            if (auto result = label.get().setText(""); !result)
                return std::unexpected(std::move(result.error()));
        }
    } else {
        auto source = assetsSources_.at(selectedItem);
        if (!source)
            return std::unexpected(std::move(source.error()));
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto metadata = (*assets)->asset_source_metadata(source->get());
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto name = best_mod_name_(*metadata, source->get());
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto author = metadata->value("author", "No Author Set").to_string();
        if (!author)
            return std::unexpected(std::move(author.error()));
        auto version = metadata->value("version", "No Version Set").print_string();
        if (!version)
            return std::unexpected(std::move(version.error()));
        auto description = metadata->value("description", "").to_string();
        if (!description)
            return std::unexpected(std::move(description.error()));
        auto link = metadata->value("link", "").to_string();
        if (!link)
            return std::unexpected(std::move(link.error()));
        if (auto result = modName_->setText(*name); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = modAuthor_->setText(*author); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = modVersion_->setText(*version); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = modPath_->setText(source->get()); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = modDescription_->setText(*description); !result)
            return std::unexpected(std::move(result.error()));
        linkButton_->setEnabled(!link->empty());
        copyLinkButton_->setEnabled(!link->empty());
    }
    return {};
}

std::expected<String, StarException> ModsMenu::best_mod_name_(JsonObject const& metadata,
                                                              String const& sourcePath) {
    if (auto value = metadata.find_ref("friendlyName"))
        return value->get().to_string();
    if (auto value = metadata.find_ref("name"))
        return value->get().to_string();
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
    std::size_t selectedItem = modList_->selectedItem();
    if (selectedItem == npos)
        return {};
    auto source = assetsSources_.at(selectedItem);
    if (!source)
        return std::unexpected(std::move(source.error()));
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto metadata = (*assets)->asset_source_metadata(source->get());
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto link = metadata->value("link", "").to_string();
    if (!link)
        return std::unexpected(std::move(link.error()));
    if (link->empty())
        return {};
    if (auto desktopService = context().applicationController()->desktopService())
        desktopService->openUrl(*link);
    else
        context().setClipboard(*link);
    return {};
}

std::expected<void, StarException> ModsMenu::open_workshop_() {
    if (auto desktopService = context().applicationController()->desktopService()) {
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/interface/modsmenu/modsmenu.config:workshopLink");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto link = config->to_string();
        if (!link)
            return std::unexpected(std::move(link.error()));
        desktopService->openUrl(*link);
    }
    return {};
}

}  // namespace Star
