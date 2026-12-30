import std;
import star.xx_hash;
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
import star.io_device;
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
import star.format;
import star.ordered_map;
import star.random;
import star.weighted_pool;
import star.strong_typedef;
import star.ordered_set;
import star.byte_array;
import star.data_stream_devices;

typedef struct ZSTD_CCtx_s ZSTD_CCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef struct ZSTD_DCtx_s ZSTD_DCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_DCtx ZSTD_DStream;        // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_CCtx ZSTD_CStream;        // NOLINT(readability-identifier-naming): zstd C API.
import star.zstd_compression;
import star.net_compatibility;
import star.id_map;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.rpc_promise;
import star.image;
import star.lexical_cast;
import star.periodic_function;

import star.lua_root;
import star.lua_components;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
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
import star.configuration;

import star.game_timers;
import star.pane_manager;
import star.registered_pane_manager;

import star.main_interface_types;
import star.host_address;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.chat_types;
import star.uuid;
import star.warping;
import star.item_descriptor;
import star.quest_descriptor;
import star.ai_types;
import star.socket;
import star.tcp;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.world_geometry;
import star.wiring;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.net_packet_socket;
import star.universe_connection;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.chat_action;
import star.entity_rendering;
import star.world;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe
import star.universe_client;

import star.options_menu;
import star.widget_parsing;
import star.gui_reader;
import star.button_group;
import star.button_widget;
import star.image_widget;
import star.slider_bar;
import star.label_widget;

import star.base_script_pane;

import star.voice_settings_menu;

import star.bindings_menu;

import star.graphics_menu;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;

namespace Star {

OptionsMenu::OptionsMenu(GuiContext& guiContext, PaneManager& manager)
    : Pane(guiContext),
      sfxRange_(0, 100),
      musicRange_(0, 100),
      paneManager_(std::ref(manager)) {}

std::expected<std::shared_ptr<OptionsMenu>, StarException>
OptionsMenu::create(GuiContext& guiContext, PaneManager& manager,
                    std::shared_ptr<UniverseClient> client) {
    auto menu = std::shared_ptr<OptionsMenu>(new OptionsMenu(guiContext, manager));
    if (auto result = menu->initialize_pane(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = menu->init_(std::move(client)); !result)
        return std::unexpected(std::move(result.error()));
    return menu;
}
void OptionsMenu::detach_interface() noexcept {
    paneManager_.reset();
    if (graphicsMenu_)
        graphicsMenu_->detach_interface();
}

std::expected<void, StarException> OptionsMenu::init_(std::shared_ptr<UniverseClient> client) {
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    GuiReader reader(context());
    for (auto const& [callback, key, slider, label] :
         {std::tuple{std::string_view("instrumentSlider"), std::string_view("instrumentVol"),
                     &OptionsMenu::instrumentSlider_, &OptionsMenu::instrumentLabel_},
          std::tuple{std::string_view("sfxSlider"), std::string_view("sfxVol"),
                     &OptionsMenu::sfxSlider_, &OptionsMenu::sfxLabel_},
          std::tuple{std::string_view("musicSlider"), std::string_view("musicVol"),
                     &OptionsMenu::musicSlider_, &OptionsMenu::musicLabel_}}) {
        reader.register_callback(callback, [this, key = String(key), slider, label](Widget&) {
            return update_volume_(key, *(this->*slider), *(this->*label));
        });
    }
    reader.register_callback("acceptButton", [this](Widget&) -> std::expected<void, StarException> {
        auto configuration = context().root().configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        for (auto const& key : CONFIG_KEYS) {
            auto value = localChanges_.get(key);
            if (!value)
                return std::unexpected(std::move(value.error()));
            if (auto result = (*configuration)->set(key, value->get()); !result)
                return result;
        }
        dismiss();
        return {};
    });
    for (auto const& [callback, key, button] :
         {std::tuple{std::string_view("muteWhenUnfocusedCheckbox"),
                     std::string_view("muteWhenUnfocused"), &OptionsMenu::muteWhenUnfocusedButton_},
          std::tuple{std::string_view("tutorialMessagesCheckbox"),
                     std::string_view("tutorialMessages"), &OptionsMenu::tutorialMessagesButton_},
          std::tuple{std::string_view("clientIPJoinableCheckbox"),
                     std::string_view("clientIPJoinable"), &OptionsMenu::clientIpJoinableButton_},
          std::tuple{std::string_view("clientP2PJoinableCheckbox"),
                     std::string_view("clientP2PJoinable"), &OptionsMenu::clientP2PJoinableButton_},
          std::tuple{std::string_view("allowAssetsMismatchCheckbox"),
                     std::string_view("allowAssetsMismatch"),
                     &OptionsMenu::allowAssetsMismatchButton_}}) {
        reader.register_callback(callback, [this, key = String(key), button](Widget&) {
            return update_bool_(key, *(this->*button));
        });
    }
    reader.register_callback("headRotationCheckbox",
                             [this](Widget&) { return update_head_rotation_(); });
    reader.register_callback("backButton", [this](Widget&) -> std::expected<void, StarException> {
        dismiss();
        return {};
    });
    reader.register_callback("showKeybindings", [this](Widget&) { return display_controls_(); });
    reader.register_callback("showVoiceSettings",
                             [this](Widget&) { return display_voice_settings_(); });
    reader.register_callback("showVoicePlayers",
                             [](Widget&) -> std::expected<void, StarException> { return {}; });
    reader.register_callback("showGraphics", [this](Widget&) { return display_graphics_(); });
    auto config = (*assets)->json("/interface/optionsmenu/optionsmenu.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto layout = config->get("paneLayout");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    if (auto result = reader.construct(*layout, *this); !result)
        return result;
    for (auto const& [name, member] :
         {std::pair{std::string_view("instrumentSlider"), &OptionsMenu::instrumentSlider_},
          std::pair{std::string_view("sfxSlider"), &OptionsMenu::sfxSlider_},
          std::pair{std::string_view("musicSlider"), &OptionsMenu::musicSlider_}}) {
        auto child = require_child<SliderBarWidget>(name);
        if (!child)
            return std::unexpected(std::move(child.error()));
        this->*member = std::move(*child);
    }
    // Older replacement layouts may not have the focus mute control.
    auto focusMute = find_child<ButtonWidget>("muteWhenUnfocusedCheckbox");
    if (!focusMute)
        return std::unexpected(std::move(focusMute.error()));
    muteWhenUnfocusedButton_ = std::move(*focusMute);
    for (auto const& [name, member] :
         {std::pair{std::string_view("tutorialMessagesCheckbox"),
                    &OptionsMenu::tutorialMessagesButton_},
          std::pair{std::string_view("clientIPJoinableCheckbox"),
                    &OptionsMenu::clientIpJoinableButton_},
          std::pair{std::string_view("clientP2PJoinableCheckbox"),
                    &OptionsMenu::clientP2PJoinableButton_},
          std::pair{std::string_view("allowAssetsMismatchCheckbox"),
                    &OptionsMenu::allowAssetsMismatchButton_},
          std::pair{std::string_view("headRotationCheckbox"), &OptionsMenu::headRotationButton_}}) {
        auto child = require_child<ButtonWidget>(name);
        if (!child)
            return std::unexpected(std::move(child.error()));
        this->*member = std::move(*child);
    }
    for (auto const& [name, member] :
         {std::pair{std::string_view("instrumentValueLabel"), &OptionsMenu::instrumentLabel_},
          std::pair{std::string_view("sfxValueLabel"), &OptionsMenu::sfxLabel_},
          std::pair{std::string_view("musicValueLabel"), &OptionsMenu::musicLabel_},
          std::pair{std::string_view("clientP2PJoinableLabel"), &OptionsMenu::p2pJoinableLabel_}}) {
        auto child = require_child<LabelWidget>(name);
        if (!child)
            return std::unexpected(std::move(child.error()));
        this->*member = std::move(*child);
    }
    auto sfxDelta =
        (*assets)->json_as<std::int64_t>("/interface/optionsmenu/optionsmenu.config:sfxDelta");
    if (!sfxDelta)
        return std::unexpected(std::move(sfxDelta.error()));
    if (!std::in_range<int>(*sfxDelta))
        return std::unexpected(GuiException("Sound effect slider step out of range"));
    auto sfxStep = static_cast<int>(*sfxDelta);
    if (auto result = instrumentSlider_->set_range(sfxRange_, sfxStep); !result)
        return result;
    if (auto result = sfxSlider_->set_range(sfxRange_, sfxStep); !result)
        return result;
    auto musicDelta =
        (*assets)->json_as<std::int64_t>("/interface/optionsmenu/optionsmenu.config:musicDelta");
    if (!musicDelta)
        return std::unexpected(std::move(musicDelta.error()));
    if (!std::in_range<int>(*musicDelta))
        return std::unexpected(GuiException("Music slider step out of range"));
    if (auto result = musicSlider_->set_range(musicRange_, static_cast<int>(*musicDelta)); !result)
        return result;
    auto voicePath = config->get<String>("voiceSettingsPanePath",
                                         "/interface/asterbound/voicechat/voicechat.config");
    if (!voicePath)
        return std::unexpected(std::move(voicePath.error()));
    auto voiceConfig = (*assets)->json(*voicePath);
    if (!voiceConfig)
        return std::unexpected(std::move(voiceConfig.error()));
    auto voiceMenu = VoiceSettingsMenu::create(context(), *voiceConfig);
    if (!voiceMenu)
        return std::unexpected(std::move(voiceMenu.error()));
    voiceSettingsMenu_ = std::move(*voiceMenu);
    auto bindingsPath =
        config->get<String>("bindingsPanePath", "/interface/asterbound/bindings/bindings.config");
    if (!bindingsPath)
        return std::unexpected(std::move(bindingsPath.error()));
    auto bindingsConfig = (*assets)->json(*bindingsPath);
    if (!bindingsConfig)
        return std::unexpected(std::move(bindingsConfig.error()));
    auto bindingsMenu = BindingsMenu::create(context(), *bindingsConfig);
    if (!bindingsMenu)
        return std::unexpected(std::move(bindingsMenu.error()));
    bindingsMenu_ = std::move(*bindingsMenu);
    auto graphicsMenu = GraphicsMenu::create(context(), paneManager_->get(), std::move(client));
    if (!graphicsMenu)
        return std::unexpected(std::move(graphicsMenu.error()));
    graphicsMenu_ = std::move(*graphicsMenu);
    return init_config_();
}

std::expected<void, StarException> OptionsMenu::show() {
    if (auto result = init_config_(); !result)
        return result;
    if (auto result = sync_gui_to_conf_(); !result)
        return result;
    return Pane::show();
}

std::expected<void, StarException> OptionsMenu::toggle_fullscreen() {
    if (auto result = graphicsMenu_->toggle_fullscreen(); !result)
        return result;
    return sync_gui_to_conf_();
}

StringList const OptionsMenu::CONFIG_KEYS = {"instrumentVol",      "sfxVol",
                                             "musicVol",           "tutorialMessages",
                                             "clientIPJoinable",   "clientP2PJoinable",
                                             "allowAssetsMismatch", "muteWhenUnfocused"};

std::expected<void, StarException> OptionsMenu::init_config_() {
    auto configuration = context().root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto settings = (*configuration)->current_configuration();
    for (auto const& key : CONFIG_KEYS) {
        auto value = settings.get(key, {});
        if (!value)
            return std::unexpected(std::move(value.error()));
        origConfig_[key] = *value;
        localChanges_[key] = std::move(*value);
    }
    return {};
}

std::expected<void, StarException>
OptionsMenu::update_volume_(String const& key, SliderBarWidget& slider, LabelWidget& label) {
    localChanges_.set(key, slider.val());
    auto configuration = context().root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    if (auto result = (*configuration)->set(key, slider.val()); !result)
        return result;
    return label.set_text(Star::to_string(slider.val()));
}

std::expected<void, StarException> OptionsMenu::update_bool_(String const& key,
                                                             ButtonWidget& button) {
    localChanges_.set(key, button.is_checked());
    auto configuration = context().root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    return (*configuration)->set(key, button.is_checked());
}

std::expected<void, StarException> OptionsMenu::update_head_rotation_() {
    bool const enabled = headRotationButton_->is_checked();
    auto result = context().root().configuration().and_then(
        [enabled](std::shared_ptr<Configuration> const& configuration) {
            return configuration->set("humanoidHeadRotation", enabled);
        });
    if (!result)
        headRotationButton_->set_checked(!enabled);
    return result;
}

std::expected<void, StarException> OptionsMenu::sync_gui_to_conf_() {
    for (auto const& [key, slider, label] :
         {std::tuple{std::string_view("instrumentVol"), std::ref(*instrumentSlider_),
                     std::ref(*instrumentLabel_)},
          std::tuple{std::string_view("sfxVol"), std::ref(*sfxSlider_), std::ref(*sfxLabel_)},
          std::tuple{std::string_view("musicVol"), std::ref(*musicSlider_),
                     std::ref(*musicLabel_)}}) {
        auto setting = localChanges_.get(key);
        if (!setting)
            return std::unexpected(std::move(setting.error()));
        auto value = setting->get().as<std::int64_t>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!std::in_range<int>(*value))
            return std::unexpected(GuiException("Volume slider value out of range"));
        if (auto result = slider.get().set_val(static_cast<int>(*value), false); !result)
            return result;
        if (auto result = label.get().set_text(Star::to_string(slider.get().val())); !result)
            return result;
    }
    for (auto const& [key, button] :
         {std::pair{std::string_view("tutorialMessages"), std::ref(*tutorialMessagesButton_)},
          std::pair{std::string_view("allowAssetsMismatch"),
                    std::ref(*allowAssetsMismatchButton_)}}) {
        auto setting = localChanges_.get(key);
        if (!setting)
            return std::unexpected(std::move(setting.error()));
        auto value = setting->get().as<bool>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        button.get().set_checked(*value);
    }
    if (muteWhenUnfocusedButton_) {
        auto setting = localChanges_.get("muteWhenUnfocused");
        if (!setting)
            return std::unexpected(std::move(setting.error()));
        muteWhenUnfocusedButton_->set_checked(setting->get() == Json(true));
    }
    // Only explicit permission enables an incoming connection.
    for (auto const& [key, button] :
         {std::pair{std::string_view("clientIPJoinable"), std::ref(*clientIpJoinableButton_)},
          std::pair{std::string_view("clientP2PJoinable"), std::ref(*clientP2PJoinableButton_)}}) {
        auto setting = localChanges_.get(key);
        if (!setting)
            return std::unexpected(std::move(setting.error()));
        button.get().set_checked(setting->get() == Json(true));
    }
    auto headRotation = context().root().humanoid_head_rotation_enabled();
    if (!headRotation)
        return std::unexpected(std::move(headRotation.error()));
    headRotationButton_->set_checked(*headRotation);
    if (!context().application_controller()->p2p_networking_service()) {
        p2pJoinableLabel_->set_color(Color::PALETTE_DARK_GRAY);
        clientP2PJoinableButton_->set_enabled(false);
        clientP2PJoinableButton_->set_checked(false);
    }
    return {};
}

std::expected<void, StarException> OptionsMenu::display_controls_() {
    if (!paneManager_)
        return std::unexpected(GuiException("Options menu is detached from its pane manager"));
    return paneManager_->get().display_pane(PaneLayer::ModalWindow, bindingsMenu_);
}

std::expected<void, StarException> OptionsMenu::display_voice_settings_() {
    if (!paneManager_)
        return std::unexpected(GuiException("Options menu is detached from its pane manager"));
    return paneManager_->get().display_pane(PaneLayer::ModalWindow, voiceSettingsMenu_);
}

std::expected<void, StarException> OptionsMenu::display_graphics_() {
    if (!paneManager_)
        return std::unexpected(GuiException("Options menu is detached from its pane manager"));
    return paneManager_->get().display_pane(PaneLayer::ModalWindow, graphicsMenu_);
}

}  // namespace Star
