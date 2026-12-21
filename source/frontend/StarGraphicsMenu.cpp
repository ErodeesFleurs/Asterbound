import std;
import star.math_common;
import star.json;
import star.xx_hash;
import star.json_extra;
import star.vector;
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
import star.ordered_map;
import star.random;
import star.weighted_pool;
import star.strong_typedef;
import star.byte_array;
import star.data_stream_devices;

typedef struct ZSTD_CCtx_s ZSTD_CCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef struct ZSTD_DCtx_s ZSTD_DCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_DCtx ZSTD_DStream;        // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_CCtx ZSTD_CStream;        // NOLINT(readability-identifier-naming): zstd C API.
import star.zstd_compression;
import star.net_compatibility;
import star.format;
import star.id_map;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.rpc_promise;
import star.image;
import star.ordered_set;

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

import star.graphics_menu;
import star.configuration;
import star.widget_parsing;
import star.gui_reader;
import star.list_widget;
import star.label_widget;
import star.button_group;
import star.button_widget;
import star.image_widget;
import star.slider_bar;

import star.base_script_pane;

import star.shaders_menu;

namespace Star {

namespace {
struct SurfaceToggle {
    std::string_view checkbox;
    std::string_view key;
    bool requiresOptics;
};

constexpr SurfaceToggle SURFACE_TOGGLES[] = {{"enhancedLightingCheckbox", "enhancedLighting",
                                              false},
                                             {"waterEffectsCheckbox", "waterEffects", false},
                                             {"terrainShadowsCheckbox", "terrainShadows", true},
                                             {"terrainBounceCheckbox", "terrainBounce", true},
                                             {"materialReflectionCheckbox", "materialReflection",
                                              true}};
}  // namespace

GraphicsMenu::GraphicsMenu(GuiContext& guiContext, PaneManager& manager)
    : Pane(guiContext),
      paneManager_(std::ref(manager)) {}

std::expected<std::shared_ptr<GraphicsMenu>, StarException>
GraphicsMenu::create(GuiContext& guiContext, PaneManager& manager,
                     std::shared_ptr<UniverseClient> client) {
    auto menu = std::shared_ptr<GraphicsMenu>(new GraphicsMenu(guiContext, manager));
    if (auto result = menu->initialize_pane(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = menu->init_(std::move(client)); !result)
        return std::unexpected(std::move(result.error()));
    return menu;
}
void GraphicsMenu::detach_interface() noexcept {
    paneManager_.reset();
}

std::expected<void, StarException> GraphicsMenu::update_float_slider_(String const& name,
                                                                      String const& key,
                                                                      List<float> const& values,
                                                                      SettingUpdate update) {
    auto slider = require_child<SliderBarWidget>(name);
    if (!slider)
        return std::unexpected(std::move(slider.error()));
    auto value = values.at((*slider)->val());
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (update == SettingUpdate::Live)
        return apply_live_setting_(key, value->get());
    localChanges_.set(key, value->get());
    return sync_gui_();
}

std::expected<void, StarException> GraphicsMenu::apply_live_setting_(String const& key,
                                                                     Json const& value) {
    localChanges_.set(key, value);
    auto config = context().root().configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto result = (*config)->set(key, value); !result)
        return std::unexpected(std::move(result.error()));
    return sync_gui_();
}

std::expected<void, StarException> GraphicsMenu::update_output_slider_(String const& name,
                                                                       String const& key,
                                                                       List<double> const& values) {
    auto slider = require_child<SliderBarWidget>(name);
    if (!slider)
        return std::unexpected(std::move(slider.error()));
    auto value = values.at((*slider)->val());
    if (!value)
        return std::unexpected(std::move(value.error()));
    localChanges_.set(key, value->get());
    return sync_gui_();
}

std::expected<void, StarException> GraphicsMenu::init_(std::shared_ptr<UniverseClient> client) {
    GuiReader reader(context());
    reader.register_callback("cancel", [this](Widget&) -> std::expected<void, StarException> {
        dismiss();
        return {};
    });
    reader.register_callback("accept", [this](Widget&) -> std::expected<void, StarException> {
        auto status = require_child<LabelWidget>("renderOutputStatusLabel");
        if (!status)
            return std::unexpected(std::move(status.error()));
        if (auto result = apply_(); !result) {
            if (result.error().is<OutputPreferenceRejected>())
                return (*status)->set_text(Star::format("^red;{}^reset;", result.error().what()));
            return std::unexpected(std::move(result.error()));
        }
        if (auto result = (*status)->set_text("Output settings applied."); !result)
            return std::unexpected(std::move(result.error()));
        return apply_window_settings_();
    });
    reader.register_callback("resSlider", [this](Widget&) -> std::expected<void, StarException> {
        auto slider = require_child<SliderBarWidget>("resSlider");
        if (!slider)
            return std::unexpected(std::move(slider.error()));
        auto resolution = resList_.at((*slider)->val());
        if (!resolution)
            return std::unexpected(std::move(resolution.error()));
        localChanges_.set("fullscreenResolution", json_from_vec2u(resolution->get()));
        return sync_gui_();
    });
    // Resolution and interface scale remain staged until the menu is accepted.
    reader.register_callback("interfaceScaleSlider",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 return update_float_slider_("interfaceScaleSlider",
                                                             "interfaceScale", interfaceScaleList_,
                                                             SettingUpdate::Staged);
                             });
    reader.register_callback("renderFpsSlider",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 auto slider = require_child<SliderBarWidget>("renderFpsSlider");
                                 if (!slider)
                                     return std::unexpected(std::move(slider.error()));
                                 auto rate = renderFpsList_.at((*slider)->val());
                                 if (!rate)
                                     return std::unexpected(std::move(rate.error()));
                                 localChanges_.set("renderFpsLimit", rate->get());
                                 return sync_gui_();
                             });
    reader.register_callback("renderOutputSlider",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 auto slider = require_child<SliderBarWidget>("renderOutputSlider");
                                 if (!slider)
                                     return std::unexpected(std::move(slider.error()));
                                 constexpr std::array<std::string_view, 3> MODES{"legacy", "sdr",
                                                                                 "hdr10"};
                                 localChanges_.set("renderOutput",
                                                   String(MODES.at((*slider)->val())));
                                 return sync_gui_();
                             });
    reader.register_callback("renderExposureSlider", [this](Widget&) {
        return update_output_slider_("renderExposureSlider", "renderExposure", renderExposureList_);
    });
    reader.register_callback("hdrPaperWhiteSlider", [this](Widget&) {
        return update_output_slider_("hdrPaperWhiteSlider", "hdrPaperWhite", hdrPaperWhiteList_);
    });
    reader.register_callback("hdrPeakSlider", [this](Widget&) {
        return update_output_slider_("hdrPeakSlider", "hdrPeakLuminance", hdrPeakList_);
    });
    // Zoom and camera speed also update the running configuration immediately.
    reader.register_callback("zoomSlider", [this](Widget&) -> std::expected<void, StarException> {
        return update_float_slider_("zoomSlider", "zoomLevel", zoomList_, SettingUpdate::Live);
    });
    reader.register_callback("cameraSpeedSlider",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 return update_float_slider_("cameraSpeedSlider",
                                                             "cameraSpeedFactor", cameraSpeedList_,
                                                             SettingUpdate::Live);
                             });
    for (auto const& [callback, key] :
         {std::pair{std::string_view("speechBubbleCheckbox"), std::string_view("speechBubbles")},
          std::pair{std::string_view("interactiveHighlightCheckbox"),
                    std::string_view("interactiveHighlight")},
          std::pair{std::string_view("antiAliasingCheckbox"), std::string_view("antiAliasing")},
          std::pair{std::string_view("monochromeCheckbox"), std::string_view("monochromeLighting")},
          std::pair{std::string_view("newLightingCheckbox"), std::string_view("newLighting")},
          std::pair{std::string_view("hdrCheckbox"), std::string_view("hdr")}}) {
        reader.register_callback(callback,
                                 [this, callback,
                                  key](Widget&) -> std::expected<void, StarException> {
                                     auto button = require_child<ButtonWidget>(callback);
                                     if (!button)
                                         return std::unexpected(std::move(button.error()));
                                     return apply_live_setting_(key, (*button)->is_checked());
                                 });
    }
    reader.register_callback("fullscreenCheckbox",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 auto button = require_child<ButtonWidget>("fullscreenCheckbox");
                                 if (!button)
                                     return std::unexpected(std::move(button.error()));
                                 bool checked = (*button)->is_checked();
                                 localChanges_.set("fullscreen", checked);
                                 if (checked)
                                     localChanges_.set("borderless", !checked);
                                 return sync_gui_();
                             });
    reader.register_callback("borderlessCheckbox",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 auto button = require_child<ButtonWidget>("borderlessCheckbox");
                                 if (!button)
                                     return std::unexpected(std::move(button.error()));
                                 bool checked = (*button)->is_checked();
                                 localChanges_.set("borderless", checked);
                                 if (checked)
                                     localChanges_.set("fullscreen", !checked);
                                 return sync_gui_();
                             });
    // Texture, surface optics and presentation timing remain staged until Apply.
    auto stageCheckbox = [&](std::string_view callback, std::string_view key) {
        reader.register_callback(callback,
                                 [this, callback,
                                  key](Widget&) -> std::expected<void, StarException> {
                                     auto button = require_child<ButtonWidget>(callback);
                                     if (!button)
                                         return std::unexpected(std::move(button.error()));
                                     localChanges_.set(key, (*button)->is_checked());
                                     return sync_gui_();
                                 });
    };
    stageCheckbox("textureLimitCheckbox", "limitTextureAtlasSize");
    stageCheckbox("multiTextureCheckbox", "useMultiTexturing");
    stageCheckbox("vsyncCheckbox", "vsync");
    for (auto const& toggle : SURFACE_TOGGLES)
        stageCheckbox(toggle.checkbox, toggle.key);
    auto cycleQuality = [this](int step) {
        return [this, step](Widget&) -> std::expected<void, StarException> {
            auto quality = localChanges_.get("terrainShadowQuality");
            if (!quality)
                return std::unexpected(std::move(quality.error()));
            auto level = quality->get().to_int();
            if (!level)
                return std::unexpected(std::move(level.error()));
            localChanges_.set("terrainShadowQuality", (*level + step + 3) % 3);
            return sync_gui_();
        };
    };
    reader.register_callback("terrainShadowQuality.down", cycleQuality(-1));
    reader.register_callback("terrainShadowQuality.up", cycleQuality(1));
    reader.register_callback("hardwareCursorCheckbox",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 auto button =
                                     require_child<ButtonWidget>("hardwareCursorCheckbox");
                                 if (!button)
                                     return std::unexpected(std::move(button.error()));
                                 bool checked = (*button)->is_checked();
                                 localChanges_.set("hardwareCursor", checked);
                                 auto config = context().root().configuration();
                                 if (!config)
                                     return std::unexpected(std::move(config.error()));
                                 if (auto result = (*config)->set("hardwareCursor", checked);
                                     !result)
                                     return std::unexpected(std::move(result.error()));
                                 context().application_controller()->set_cursor_hardware(checked);
                                 return {};
                             });
    reader.register_callback("showShadersMenu", [this](Widget&) { return display_shaders_(); });
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/windowconfig/graphicsmenu.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto layout = config->get("paneLayout");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    auto interfaceScalesJson =
        (*assets)->json("/interface/windowconfig/graphicsmenu.config:interfaceScaleList");
    if (!interfaceScalesJson)
        return std::unexpected(std::move(interfaceScalesJson.error()));
    auto interfaceScales = json_to_float_list(*interfaceScalesJson);
    if (!interfaceScales)
        return std::unexpected(std::move(interfaceScales.error()));
    interfaceScaleList_ = std::move(*interfaceScales);
    auto resolutionsJson =
        (*assets)->json("/interface/windowconfig/graphicsmenu.config:resolutionList");
    if (!resolutionsJson)
        return std::unexpected(std::move(resolutionsJson.error()));
    auto resolutions = json_to_vec2u_list(*resolutionsJson);
    if (!resolutions)
        return std::unexpected(std::move(resolutions.error()));
    resList_ = std::move(*resolutions);
    auto zoomsJson = (*assets)->json("/interface/windowconfig/graphicsmenu.config:zoomList");
    if (!zoomsJson)
        return std::unexpected(std::move(zoomsJson.error()));
    auto zooms = json_to_float_list(*zoomsJson);
    if (!zooms)
        return std::unexpected(std::move(zooms.error()));
    zoomList_ = std::move(*zooms);
    auto speedsJson =
        (*assets)->json("/interface/windowconfig/graphicsmenu.config:cameraSpeedList");
    if (!speedsJson)
        return std::unexpected(std::move(speedsJson.error()));
    auto speeds = json_to_float_list(*speedsJson);
    if (!speeds)
        return std::unexpected(std::move(speeds.error()));
    cameraSpeedList_ = std::move(*speeds);
    auto renderFpsJson = config->get_array("renderFpsList");
    if (!renderFpsJson)
        return std::unexpected(std::move(renderFpsJson.error()));
    for (auto const& value : *renderFpsJson) {
        auto rate = validated_render_fps_limit(value);
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        renderFpsPresets_.push_back(*rate);
    }
    if (renderFpsPresets_.empty() || renderFpsPresets_.front() != 0 ||
        !std::is_sorted(renderFpsPresets_.begin(), renderFpsPresets_.end()))
        return std::unexpected(GuiException(
            "Graphics menu render FPS presets must be sorted and begin with unlimited (0)"));
    if (interfaceScaleList_.empty() || resList_.empty() || zoomList_.empty() ||
        cameraSpeedList_.empty())
        return std::unexpected(GuiException("Graphics menu slider value lists must not be empty"));
    if (auto result = reader.construct(*layout, *this); !result)
        return std::unexpected(std::move(result.error()));
    for (auto const& [name, count] :
         {std::pair{std::string_view("interfaceScaleSlider"), interfaceScaleList_.size()},
          std::pair{std::string_view("resSlider"), resList_.size()},
          std::pair{std::string_view("zoomSlider"), zoomList_.size()},
          std::pair{std::string_view("cameraSpeedSlider"), cameraSpeedList_.size()}}) {
        auto slider = require_child<SliderBarWidget>(name);
        if (!slider)
            return std::unexpected(std::move(slider.error()));
        if (auto result = (*slider)->set_range(0, count - 1, 1); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = init_config_(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = sync_gui_(); !result)
        return std::unexpected(std::move(result.error()));
    auto shadersPath =
        config->get_string("shadersPanePath", "/interface/asterbound/shaders/shaders.config");
    if (!shadersPath)
        return std::unexpected(std::move(shadersPath.error()));
    auto shadersConfig = (*assets)->json(*shadersPath);
    if (!shadersConfig)
        return std::unexpected(std::move(shadersConfig.error()));
    auto shaders = ShadersMenu::create(context(), *shadersConfig, std::move(client));
    if (!shaders)
        return std::unexpected(std::move(shaders.error()));
    shadersMenu_ = std::move(*shaders);
    return {};
}

std::expected<void, StarException> GraphicsMenu::show() {
    if (auto result = Pane::show(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = init_config_(); !result)
        return std::unexpected(std::move(result.error()));
    return sync_gui_();
}

std::expected<void, StarException> GraphicsMenu::dismissed() {
    return Pane::dismissed();
}

std::expected<void, StarException> GraphicsMenu::toggle_fullscreen() {
    auto fullscreenSetting = localChanges_.get("fullscreen");
    if (!fullscreenSetting)
        return std::unexpected(std::move(fullscreenSetting.error()));
    auto fullscreen = fullscreenSetting->get().to_bool();
    if (!fullscreen)
        return std::unexpected(std::move(fullscreen.error()));
    auto borderlessSetting = localChanges_.get("borderless");
    if (!borderlessSetting)
        return std::unexpected(std::move(borderlessSetting.error()));
    auto borderless = borderlessSetting->get().to_bool();
    if (!borderless)
        return std::unexpected(std::move(borderless.error()));
    auto config = context().root().configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    localChanges_.set("fullscreen", !(*fullscreen || *borderless));
    if (auto result = (*config)->set("fullscreen", !(*fullscreen || *borderless)); !result)
        return std::unexpected(std::move(result.error()));
    localChanges_.set("borderless", false);
    if (auto result = (*config)->set("borderless", false); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = apply_window_settings_(); !result)
        return std::unexpected(std::move(result.error()));
    return sync_gui_();
}

StringList const GraphicsMenu::CONFIG_KEYS = {"fullscreenResolution",
                                              "interfaceScale",
                                              "zoomLevel",
                                              "cameraSpeedFactor",
                                              "renderFpsLimit",
                                              "vsync",
                                              "speechBubbles",
                                              "interactiveHighlight",
                                              "fullscreen",
                                              "borderless",
                                              "limitTextureAtlasSize",
                                              "useMultiTexturing",
                                              "antiAliasing",
                                              "hardwareCursor",
                                              "monochromeLighting",
                                              "newLighting",
                                              "hdr",
                                              "renderOutput",
                                              "renderExposure",
                                              "hdrPaperWhite",
                                              "hdrPeakLuminance"};

std::expected<void, StarException> GraphicsMenu::init_config_() {
    auto configuration = context().root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto settings = (*configuration)->current_configuration();
    for (auto const& key : CONFIG_KEYS) {
        auto value = settings.get(key, {});
        if (!value)
            return std::unexpected(std::move(value.error()));
        localChanges_.set(key, std::move(*value));
    }
    // Use the same last-good values as the running client. Observe a copy so
    // opening a menu between ticks cannot consume a runtime change or warning.
    auto preferences = context().render_preferences();
    if (auto observed = preferences.observe(settings); !observed)
        return std::unexpected(std::move(observed.error()));
    localChanges_.set("vsync", preferences.vsync);
    localChanges_.set("hdr", preferences.hdr);
    localChanges_.set("antiAliasing", preferences.antiAliasing);
    localChanges_.set("limitTextureAtlasSize", preferences.limitTextureAtlasSize);
    localChanges_.set("useMultiTexturing", preferences.useMultiTexturing);
    localChanges_.set("hardwareCursor", preferences.hardwareCursor);
    localChanges_.set("zoomLevel", preferences.zoomLevel);
    localChanges_.set("interfaceScale", preferences.interfaceScale);
    localChanges_.set("cameraSpeedFactor", preferences.cameraSpeedFactor);
    constexpr std::array<std::string_view, 3> MODES{"legacy", "sdr", "hdr10"};
    localChanges_.set("renderOutput",
                      String(MODES.at(static_cast<unsigned>(preferences.output.mode))));
    localChanges_.set("renderExposure", preferences.output.exposure);
    localChanges_.set("hdrPaperWhite", preferences.output.paperWhiteNits);
    localChanges_.set("hdrPeakLuminance", preferences.output.peakNits);
    // Older configurations enabled every material effect with the master switch.
    for (auto const& toggle : SURFACE_TOGGLES) {
        auto value = settings.get_bool(toggle.key, toggle.requiresOptics);
        if (!value)
            return std::unexpected(std::move(value.error()));
        localChanges_.set(toggle.key, *value);
    }
    auto quality = settings.get_int("terrainShadowQuality", 1);
    if (!quality)
        return std::unexpected(std::move(quality.error()));
    localChanges_.set("terrainShadowQuality", std::clamp<std::int64_t>(*quality, 0, 2));
    auto rate = preferences.fpsLimit;
    localChanges_.set("renderFpsLimit", rate);
    // Include the exact configured value, rather than rounding custom limits to a preset.
    renderFpsList_ = renderFpsPresets_;
    auto it = std::lower_bound(renderFpsList_.begin(), renderFpsList_.end(), rate);
    if (it == renderFpsList_.end() || *it != rate)
        renderFpsList_.insert(it, rate);
    auto slider = require_child<SliderBarWidget>("renderFpsSlider");
    if (!slider)
        return std::unexpected(std::move(slider.error()));
    if (auto result = (*slider)->set_range(0, renderFpsList_.size() - 1, 1); !result)
        return std::unexpected(std::move(result.error()));
    Json localConfig(localChanges_);
    renderExposureList_.clear();
    for (int step = -20; step <= 20; ++step)
        renderExposureList_.push_back(step / 2.0);
    hdrPaperWhiteList_.clear();
    for (int nits = 80; nits <= 500; nits += 10)
        hdrPaperWhiteList_.push_back(nits);
    hdrPeakList_ = {80, 100, 203, 300, 400, 500, 600, 800, 1000, 1500, 2000, 4000, 10000};
    for (auto const& [name, key, values] :
         {std::tuple{std::string_view("renderExposureSlider"), std::string_view("renderExposure"),
                     std::ref(renderExposureList_)},
          std::tuple{std::string_view("hdrPaperWhiteSlider"), std::string_view("hdrPaperWhite"),
                     std::ref(hdrPaperWhiteList_)},
          std::tuple{std::string_view("hdrPeakSlider"), std::string_view("hdrPeakLuminance"),
                     std::ref(hdrPeakList_)}}) {
        auto value = localConfig.get_double(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto& list = values.get();
        auto position = std::lower_bound(list.begin(), list.end(), *value);
        if (position == list.end() || *position != *value)
            list.insert(position, *value);
        auto control = require_child<SliderBarWidget>(name);
        if (!control)
            return std::unexpected(std::move(control.error()));
        if (auto result = (*control)->set_range(0, list.size() - 1, 1); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto modeSlider = require_child<SliderBarWidget>("renderOutputSlider");
    if (!modeSlider)
        return std::unexpected(std::move(modeSlider.error()));
    if (auto result = (*modeSlider)->set_range(0, 2, 1); !result)
        return std::unexpected(std::move(result.error()));
    auto status = require_child<LabelWidget>("renderOutputStatusLabel");
    if (!status)
        return std::unexpected(std::move(status.error()));
    auto const& notice = preferences.outputNotice;
    if (auto result = (*status)->set_text(
            notice.empty() ? String("Legacy keeps original colors. SDR/HDR10 require Vulkan. HDR10 "
                                    "needs an HDR-enabled display.")
                           : Star::format("^red;{}^reset;", notice));
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> GraphicsMenu::sync_gui_() {
    auto setRequiredLabel = [this](String const& name,
                                   String const& text) -> std::expected<void, StarException> {
        auto label = require_child<LabelWidget>(name);
        if (!label)
            return std::unexpected(std::move(label.error()));
        return (*label)->set_text(text);
    };
    Json localConfig(localChanges_);
    auto resolutionSetting = localChanges_.get("fullscreenResolution");
    if (!resolutionSetting)
        return std::unexpected(std::move(resolutionSetting.error()));
    auto resolution = json_to_vec2u(resolutionSetting->get());
    if (!resolution)
        return std::unexpected(std::move(resolution.error()));
    auto resSlider = require_child<SliderBarWidget>("resSlider");
    if (!resSlider)
        return std::unexpected(std::move(resSlider.error()));
    auto resIt =
        std::lower_bound(resList_.begin(), resList_.end(), *resolution,
                         [](Vec2U const& a, Vec2U const& b) { return a[0] * a[1] < b[0] * b[1]; });
    if (resIt != resList_.end()) {
        std::size_t index = std::min<std::size_t>(resIt - resList_.begin(), resList_.size() - 1);
        if (auto result = (*resSlider)->set_val(index, false); !result)
            return std::unexpected(std::move(result.error()));
    } else if (auto result = (*resSlider)->set_val(resList_.size() - 1, false); !result) {
        return std::unexpected(std::move(result.error()));
    }
    if (auto result = setRequiredLabel("resValueLabel",
                                       Star::format("{}x{}", (*resolution)[0], (*resolution)[1]));
        !result)
        return std::unexpected(std::move(result.error()));

    auto scaleSetting = localChanges_.get("interfaceScale");
    if (!scaleSetting)
        return std::unexpected(std::move(scaleSetting.error()));
    auto scale = scaleSetting->get().opt_float();
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    float interfaceScale = scale->value_or(0.0f);
    auto updateFloatSlider = [this](String const& name, List<float> const& values,
                                    float value) -> std::expected<void, StarException> {
        auto slider = require_child<SliderBarWidget>(name);
        if (!slider)
            return std::unexpected(std::move(slider.error()));
        auto it = std::lower_bound(values.begin(), values.end(), value);
        if (it != values.end())
            return (*slider)->set_val(std::min<std::size_t>(it - values.begin(), values.size() - 1),
                                      false);
        return (*slider)->set_val(values.size() - 1, false);
    };
    if (auto result =
            updateFloatSlider("interfaceScaleSlider", interfaceScaleList_, interfaceScale);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            setRequiredLabel("interfaceScaleValueLabel",
                             interfaceScale != 0 ? Star::to_string(interfaceScale) : "AUTO");
        !result)
        return std::unexpected(std::move(result.error()));
    auto zoomSetting = localChanges_.get("zoomLevel");
    if (!zoomSetting)
        return std::unexpected(std::move(zoomSetting.error()));
    auto zoom = zoomSetting->get().to_float();
    if (!zoom)
        return std::unexpected(std::move(zoom.error()));
    if (auto result = updateFloatSlider("zoomSlider", zoomList_, *zoom); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = setRequiredLabel("zoomValueLabel", Star::format("{}x", *zoom)); !result)
        return std::unexpected(std::move(result.error()));
    auto speedSetting = localChanges_.get("cameraSpeedFactor");
    if (!speedSetting)
        return std::unexpected(std::move(speedSetting.error()));
    auto speed = speedSetting->get().to_float();
    if (!speed)
        return std::unexpected(std::move(speed.error()));
    if (auto result = updateFloatSlider("cameraSpeedSlider", cameraSpeedList_, *speed); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = setRequiredLabel("cameraSpeedValueLabel", Star::format("{}x", *speed));
        !result)
        return std::unexpected(std::move(result.error()));
    auto fpsSetting = localChanges_.get("renderFpsLimit");
    if (!fpsSetting)
        return std::unexpected(std::move(fpsSetting.error()));
    auto fps = validated_render_fps_limit(fpsSetting->get());
    if (!fps)
        return std::unexpected(std::move(fps.error()));
    auto fpsSlider = require_child<SliderBarWidget>("renderFpsSlider");
    if (!fpsSlider)
        return std::unexpected(std::move(fpsSlider.error()));
    auto fpsIt = std::lower_bound(renderFpsList_.begin(), renderFpsList_.end(), *fps);
    if (auto result = (*fpsSlider)->set_val(fpsIt - renderFpsList_.begin(), false); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = setRequiredLabel("renderFpsValueLabel",
                                       *fps == 0 ? "UNLIMITED" : Star::to_string(*fps));
        !result)
        return std::unexpected(std::move(result.error()));
    auto modeName = localConfig.get_string("renderOutput");
    if (!modeName)
        return std::unexpected(std::move(modeName.error()));
    auto mode = enum_value<RENDER_OUTPUT_MODE_NAMES>(*modeName);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    auto modeSlider = require_child<SliderBarWidget>("renderOutputSlider");
    if (!modeSlider)
        return std::unexpected(std::move(modeSlider.error()));
    if (auto result = (*modeSlider)->set_val(static_cast<unsigned>(*mode), false); !result)
        return std::unexpected(std::move(result.error()));
    constexpr std::array<std::string_view, 3> MODE_LABELS{"LEGACY", "SDR (LINEAR)", "HDR10"};
    if (auto result = setRequiredLabel("renderOutputValueLabel",
                                       String(MODE_LABELS.at(static_cast<unsigned>(*mode))));
        !result)
        return std::unexpected(std::move(result.error()));
    for (auto const& [name, key, values, unit] :
         {std::tuple{std::string_view("renderExposure"), std::string_view("renderExposure"),
                     std::cref(renderExposureList_), std::string_view(" EV")},
          std::tuple{std::string_view("hdrPaperWhite"), std::string_view("hdrPaperWhite"),
                     std::cref(hdrPaperWhiteList_), std::string_view(" nits")},
          std::tuple{std::string_view("hdrPeak"), std::string_view("hdrPeakLuminance"),
                     std::cref(hdrPeakList_), std::string_view(" nits")}}) {
        auto value = localConfig.get_double(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto const& list = values.get();
        auto control = require_child<SliderBarWidget>(String(name) + "Slider");
        if (!control)
            return std::unexpected(std::move(control.error()));
        auto position = std::lower_bound(list.begin(), list.end(), *value);
        if (auto result = (*control)->set_val(position - list.begin(), false); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                setRequiredLabel(String(name) + "ValueLabel", Star::format("{}{}", *value, unit));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& [name, key] :
         {std::pair{std::string_view("speechBubbleCheckbox"), std::string_view("speechBubbles")},
          std::pair{std::string_view("interactiveHighlightCheckbox"),
                    std::string_view("interactiveHighlight")},
          std::pair{std::string_view("fullscreenCheckbox"), std::string_view("fullscreen")},
          std::pair{std::string_view("borderlessCheckbox"), std::string_view("borderless")},
          std::pair{std::string_view("vsyncCheckbox"), std::string_view("vsync")},
          std::pair{std::string_view("textureLimitCheckbox"),
                    std::string_view("limitTextureAtlasSize")},
          std::pair{std::string_view("antiAliasingCheckbox"), std::string_view("antiAliasing")},
          std::pair{std::string_view("monochromeCheckbox"), std::string_view("monochromeLighting")},
          std::pair{std::string_view("hardwareCursorCheckbox"),
                    std::string_view("hardwareCursor")}}) {
        auto button = require_child<ButtonWidget>(name);
        if (!button)
            return std::unexpected(std::move(button.error()));
        auto setting = localChanges_.get(key);
        if (!setting)
            return std::unexpected(std::move(setting.error()));
        auto checked = setting->get().to_bool();
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        (*button)->set_checked(*checked);
    }
    auto optics = localConfig.get_bool("enhancedLighting");
    if (!optics)
        return std::unexpected(std::move(optics.error()));
    for (auto const& toggle : SURFACE_TOGGLES) {
        auto button = require_child<ButtonWidget>(toggle.checkbox);
        if (!button)
            return std::unexpected(std::move(button.error()));
        auto checked = localConfig.get_bool(toggle.key);
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        (*button)->set_checked(*checked);
        if (toggle.requiresOptics)
            (*button)->set_enabled(*optics);
    }
    auto shadows = localConfig.get_bool("terrainShadows");
    if (!shadows)
        return std::unexpected(std::move(shadows.error()));
    for (std::string_view name : {"terrainShadowQuality.down", "terrainShadowQuality.up"}) {
        auto button = require_child<ButtonWidget>(String(name));
        if (!button)
            return std::unexpected(std::move(button.error()));
        (*button)->set_enabled(*optics && *shadows);
    }
    auto quality = localConfig.get_int("terrainShadowQuality");
    if (!quality)
        return std::unexpected(std::move(quality.error()));
    constexpr std::array<std::string_view, 3> LABELS{"SHADOW: LOW", "SHADOW: MED", "SHADOW: HIGH"};
    if (auto result = setRequiredLabel("terrainShadowQualityLabel", String(LABELS.at(*quality)));
        !result)
        return std::unexpected(std::move(result.error()));
    for (auto const& [name, key] :
         {std::pair{std::string_view("multiTextureCheckbox"),
                    std::string_view("useMultiTexturing")},
          std::pair{std::string_view("newLightingCheckbox"), std::string_view("newLighting")},
          std::pair{std::string_view("hdrCheckbox"), std::string_view("hdr")}}) {
        auto button = require_child<ButtonWidget>(name);
        if (!button)
            return std::unexpected(std::move(button.error()));
        auto setting = localChanges_.get(key);
        if (!setting)
            return std::unexpected(std::move(setting.error()));
        auto checked = setting->get().opt_bool();
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        (*button)->set_checked(checked->value_or(true));
    }
    return {};
}

std::expected<void, StarException> GraphicsMenu::apply_() {
    auto configuration = context().root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto fpsSetting = localChanges_.get("renderFpsLimit");
    if (!fpsSetting)
        return std::unexpected(std::move(fpsSetting.error()));
    auto fps = validated_render_fps_limit(fpsSetting->get());
    if (!fps)
        return std::unexpected(std::move(fps.error()));
    auto vsyncSetting = localChanges_.get("vsync");
    if (!vsyncSetting)
        return std::unexpected(std::move(vsyncSetting.error()));
    auto vsync = vsyncSetting->get().to_bool();
    if (!vsync)
        return std::unexpected(std::move(vsync.error()));
    auto output = render_output_settings_from_json(Json(localChanges_));
    if (!output)
        return std::unexpected(OutputPreferenceRejected(output.error().what()));
    auto renderer = context().renderer();
    if (!renderer)
        return std::unexpected(std::move(renderer.error()));
    // Probe the real backend before persisting: unsupported HDR10 must leave the
    // previous working mode and configuration available for another selection.
    if (auto result = context().render_preferences().apply_output(renderer->get(), *output);
        !result)
        return std::unexpected(std::move(result.error()));
    context().render_preferences().outputNotice.clear();
    for (auto const& [key, value] : localChanges_) {
        if (auto result = (*configuration)->set(key, value); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto controller = context().application_controller();
    if (auto result = controller->set_v_sync_enabled(*vsync); !result)
        return std::unexpected(std::move(result.error()));
    controller->set_target_render_rate(static_cast<float>(*fps));
    return {};
}

std::expected<void, StarException> GraphicsMenu::display_shaders_() {
    if (!paneManager_)
        return std::unexpected(GuiException("Graphics menu is detached from its pane manager"));
    return paneManager_->get().display_pane(PaneLayer::ModalWindow, shadersMenu_);
}

std::expected<void, StarException> GraphicsMenu::apply_window_settings_() {
    auto configuration = context().root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto settings = (*configuration)->current_configuration();
    auto getBool = [&](String const& key) -> std::expected<bool, StarException> {
        auto value = settings.get(key, {});
        if (!value)
            return std::unexpected(std::move(value.error()));
        return value->to_bool();
    };
    auto appController = context().application_controller();
    auto fullscreen = getBool("fullscreen");
    if (!fullscreen)
        return std::unexpected(std::move(fullscreen.error()));
    if (*fullscreen) {
        auto value = settings.get("fullscreenResolution", {});
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto resolution = json_to_vec2u(*value);
        if (!resolution)
            return std::unexpected(std::move(resolution.error()));
        return appController->set_fullscreen_window(*resolution);
    }
    auto borderless = getBool("borderless");
    if (!borderless)
        return std::unexpected(std::move(borderless.error()));
    if (*borderless)
        return appController->set_borderless_window();
    auto maximized = getBool("maximized");
    if (!maximized)
        return std::unexpected(std::move(maximized.error()));
    if (*maximized) {
        appController->set_maximized_window();
    } else {
        auto value = settings.get("windowedResolution", {});
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto resolution = json_to_vec2u(*value);
        if (!resolution)
            return std::unexpected(std::move(resolution.error()));
        return appController->set_normal_window(*resolution);
    }
    return {};
}

}  // namespace Star
