#ifdef STAR_SYSTEM_WINDOWS
#include <io.h>
#include <stdio.h>
#include <windows.h>
#endif
#include "SDL3/SDL_messagebox.h"

#include "imgui.h"
#include "imgui_freetype.h"
import std;
import star.optional;
import star.world_lua_bindings;
import star.memory;
import star.xx_hash;
import star.json;
import star.json_extra;
import star.thread;
import star.time;
import star.file;
import star.string;
import star.byte_array;
import star.encode;
import star.logging;
import star.ordered_map;
import star.ordered_set;
import star.format;
import star.output_proxy;
import star.native_runtime;
import star.data_stream_devices;
import star.interpolation;
import star.bi_map;
import star.game_types;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.io_device;
import star.ref_ptr;
import star.id_map;
import star.rpc_promise;
import star.strong_typedef;
import star.a_star;
import star.random;
import star.periodic_function;
import star.lru_cache;
import star.perlin;
import star.weighted_pool;
import star.image;
import star.math_common;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.btree;
import star.btree_database;

import star.client_application;
import star.ttl_cache;
import star.random_point;
import star.zstd_compression;
import star.universe;
import star.host_address;
import star.cellular_liquid;
import star.spawn_type_database;
import star.spawner;
import star.world_server;
import star.world_server_thread;
import star.system_world_server;
import star.system_world_server_thread;
import star.socket;
import star.tcp;
import star.net_packet_socket;
import star.universe_connection;
import star.universe_settings;
import star.universe_server;
import star.world_client_thread;
import star.universe_client;
import star.material_render_profile;
import star.tile_drawer;
import star.tile_painter;
import star.environment_painter;
import star.world_camera;
import star.world_painter;
import star.container_entity;
import star.container_interactor;
import star.main_interface;
import star.main_mixer;
import star.widget_parsing;
import star.gui_reader;
import star.list_widget;
import star.title_screen;
import star.interface_cursor;
import star.error_screen;
import star.cinematic;
import star.main_application;
import star.lua_root;
import star.configuration;
import star.asset_source;
import star.assets;
import star.root_base;
import star.root;
import star.option_parser;
import star.version_option_parser;
import star.uuid;
import star.item_descriptor;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.player_log;
import star.weather_types;
import star.sky_types;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.celestial_types;
import star.sky_parameters;
import star.world_template;
import star.liquid_types;
import star.tile_sector_array;
import star.collision_generator;
import star.world_tiles;
import star.chat_types;
import star.warping;
import star.wiring;
import star.versioning_database;
import star.world_storage;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
import star.root_loader;
import star.input;
import star.bytes;
struct OpusDecoder;
struct OpusEncoder;
import star.voice;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.application_controller;
import star.renderer;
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

import star.curve25519;
import star.camera_lua_bindings;
import star.http_trust_dialog;
import star.lua_http_bindings;
import star.clipboard_lua_bindings;
import star.input_lua_bindings;
import star.team_client_lua_bindings;
import star.voice_lua_bindings;
import star.interface_lua_bindings;
import star.rendering_lua_bindings;
import star.universe_client_lua_bindings;
import star.celestial_lua_bindings;

#if defined STAR_SYSTEM_WINDOWS
#include <windows.h>
// graphics driver is told by these exports to default to the dedicated GPU
extern "C" __declspec(dllexport) DWORD NvOptimusEnablement = 1;
extern "C" __declspec(dllexport) DWORD AmdPowerXpressRequestHighPerformance = 1;

// https://docs.kicad.org/doxygen/windows_2app_8cpp_source.html L45
extern "C" __declspec(dllexport) void NoHotPatch() {
    return;
}
#endif

import star.player_storage;
import star.statistics;
import star.client_context;

import star.algorithm;
namespace Star {

constexpr char ADDITIONAL_ASSETS_SETTINGS[] = R"JSON(
    {
      "missingImage" : "/assetmissing.png",
      "missingAudio" : "/assetmissing.wav"
    }
  )JSON";

constexpr char ADDITIONAL_DEFAULT_CONFIGURATION[] = R"JSON(
    {
      "configurationVersion" : {
        "client" : 8
      },

      "allowAssetsMismatch" : false,
      "vsync" : true,
      "renderFpsLimit" : 0,
      "limitTextureAtlasSize" : false,
      "useMultiTexturing" : true,
      "audioChannelSeparation" : [-25, 25],

      "sfxVol" : 100,
      "instrumentVol" : 100,
      "musicVol" : 70,
      "hardwareCursor" : true,
      "windowedResolution" : [1000, 600],
      "fullscreenResolution" : [1920, 1080],
      "fullscreen" : false,
      "borderless" : false,
      "maximized" : true,
      "antiAliasing" : false,
      "hdr": true,
      "renderOutput" : "legacy",
      "renderExposure" : 0,
      "hdrPaperWhite" : 203,
      "hdrPeakLuminance" : 1000,
      "enhancedLighting" : false,
      "waterEffects" : false,
      "waterReflectionStrength" : 1.0,
      "waterRefractionStrength" : 1.0,
      "waterShadowStrength" : 0.45,
      "waterSpecularStrength" : 0.6,
      "waterShadowDirection" : [-0.6, 0.8],
      "zoomLevel" : 3.0,
      "cameraSpeedFactor" : 1.0,
      "interfaceScale" : 0,
      "speechBubbles" : true,
      "checkForUpdates" : true,

      "title" : {
        "multiPlayerAddress" : "",
        "multiPlayerPort" : "",
        "multiPlayerAccount" : "",
        "multiPlayerForceLegacy" : false
      },

      "bindings" : {
        "PlayerUp" :  [ { "type" : "key", "value" : "W", "mods" : [] } ],
        "PlayerDown" :  [ { "type" : "key", "value" : "S", "mods" : [] } ],
        "PlayerLeft" :  [ { "type" : "key", "value" : "A", "mods" : [] } ],
        "PlayerRight" :  [ { "type" : "key", "value" : "D", "mods" : [] } ],
        "PlayerJump" :  [ { "type" : "key", "value" : "Space", "mods" : [] } ],
        "PlayerDropItem" :  [ { "type" : "key", "value" : "Q", "mods" : [] } ],
        "PlayerInteract" :  [ { "type" : "key", "value" : "E", "mods" : [] } ],
        "PlayerShifting" :  [ { "type" : "key", "value" : "RShift", "mods" : [] }, { "type" : "key", "value" : "LShift", "mods" : [] } ],
        "PlayerTechAction1" :  [ { "type" : "key", "value" : "F", "mods" : [] } ],
        "PlayerTechAction2" :  [],
        "PlayerTechAction3" :  [],
        "EmoteBlabbering" :  [ { "type" : "key", "value" : "Right", "mods" : ["LCtrl", "LShift"] } ],
        "EmoteShouting" :  [ { "type" : "key", "value" : "Up", "mods" : ["LCtrl", "LAlt"] } ],
        "EmoteHappy" :  [ { "type" : "key", "value" : "Up", "mods" : [] } ],
        "EmoteSad" :  [ { "type" : "key", "value" : "Down", "mods" : [] } ],
        "EmoteNeutral" :  [ { "type" : "key", "value" : "Left", "mods" : [] } ],
        "EmoteLaugh" :  [ { "type" : "key", "value" : "Left", "mods" : [ "LCtrl" ] } ],
        "EmoteAnnoyed" :  [ { "type" : "key", "value" : "Right", "mods" : [] } ],
        "EmoteOh" :  [ { "type" : "key", "value" : "Right", "mods" : [ "LCtrl" ] } ],
        "EmoteOooh" :  [ { "type" : "key", "value" : "Down", "mods" : [ "LCtrl" ] } ],
        "EmoteBlink" :  [ { "type" : "key", "value" : "Up", "mods" : [ "LCtrl" ] } ],
        "EmoteWink" :  [ { "type" : "key", "value" : "Up", "mods" : ["LCtrl", "LShift"] } ],
        "EmoteEat" :  [ { "type" : "key", "value" : "Down", "mods" : ["LCtrl", "LShift"] } ],
        "EmoteSleep" :  [ { "type" : "key", "value" : "Left", "mods" : ["LCtrl", "LShift"] } ],
        "ShowLabels" :  [ { "type" : "key", "value" : "RAlt", "mods" : [] }, { "type" : "key", "value" : "LAlt", "mods" : [] } ],
        "CameraShift" :  [ { "type" : "key", "value" : "RCtrl", "mods" : [] }, { "type" : "key", "value" : "LCtrl", "mods" : [] } ],
        "TitleBack" :  [ { "type" : "key", "value" : "Esc", "mods" : [] } ],
        "CinematicSkip" :  [ { "type" : "key", "value" : "Esc", "mods" : [] } ],
        "CinematicNext" :  [ { "type" : "key", "value" : "Right", "mods" : [] }, { "type" : "key", "value" : "Return", "mods" : [] } ],
        "GuiClose" :  [ { "type" : "key", "value" : "Esc", "mods" : [] } ],
        "GuiShifting" :  [ { "type" : "key", "value" : "RShift", "mods" : [] }, { "type" : "key", "value" : "LShift", "mods" : [] } ],
        "KeybindingCancel" :  [ { "type" : "key", "value" : "Esc", "mods" : [] } ],
        "KeybindingClear" :  [ { "type" : "key", "value" : "Del", "mods" : [] }, { "type" : "key", "value" : "Backspace", "mods" : [] } ],
        "ChatPageUp" :  [ { "type" : "key", "value" : "PageUp", "mods" : [] } ],
        "ChatPageDown" :  [ { "type" : "key", "value" : "PageDown", "mods" : [] } ],
        "ChatPreviousLine" :  [ { "type" : "key", "value" : "Up", "mods" : [] } ],
        "ChatNextLine" :  [ { "type" : "key", "value" : "Down", "mods" : [] } ],
        "ChatSendLine" :  [ { "type" : "key", "value" : "Return", "mods" : [] } ],
        "ChatBegin" :  [ { "type" : "key", "value" : "Return", "mods" : [] } ],
        "ChatBeginCommand" :  [ { "type" : "key", "value" : "/", "mods" : [] } ],
        "ChatStop" :  [ { "type" : "key", "value" : "Esc", "mods" : [] } ],
        "InterfaceHideHud" :  [ { "type" : "key", "value" : "F1", "mods" : [] } ],
        "InterfaceChangeBarGroup" :  [ { "type" : "key", "value" : "X", "mods" : [] } ],
        "InterfaceDeselectHands" :  [ { "type" : "key", "value" : "Z", "mods" : [] } ],
        "InterfaceBar1" :  [ { "type" : "key", "value" : "1", "mods" : [] } ],
        "InterfaceBar2" :  [ { "type" : "key", "value" : "2", "mods" : [] } ],
        "InterfaceBar3" :  [ { "type" : "key", "value" : "3", "mods" : [] } ],
        "InterfaceBar4" :  [ { "type" : "key", "value" : "4", "mods" : [] } ],
        "InterfaceBar5" :  [ { "type" : "key", "value" : "5", "mods" : [] } ],
        "InterfaceBar6" :  [ { "type" : "key", "value" : "6", "mods" : [] } ],
        "InterfaceBar7" :  [],
        "InterfaceBar8" :  [],
        "InterfaceBar9" :  [],
        "InterfaceBar10" :  [],
        "EssentialBar1" :  [ { "type" : "key", "value" : "R", "mods" : [] } ],
        "EssentialBar2" :  [ { "type" : "key", "value" : "T", "mods" : [] } ],
        "EssentialBar3" :  [ { "type" : "key", "value" : "Y", "mods" : [] } ],
        "EssentialBar4" :  [ { "type" : "key", "value" : "N", "mods" : [] } ],
        "InterfaceRepeatCommand" :  [ { "type" : "key", "value" : "P", "mods" : [] } ],
        "InterfaceToggleFullscreen" :  [ { "type" : "key", "value" : "F11", "mods" : [] } ],
        "InterfaceReload" :  [],
        "InterfaceEscapeMenu" :  [ { "type" : "key", "value" : "Esc", "mods" : [] } ],
        "InterfaceInventory" :  [ { "type" : "key", "value" : "I", "mods" : [] } ],
        "InterfaceCodex" :  [ { "type" : "key", "value" : "L", "mods" : [] } ],
        "InterfaceQuest" :  [ { "type" : "key", "value" : "J", "mods" : [] } ],
        "InterfaceCrafting" :  [ { "type" : "key", "value" : "C", "mods" : [] } ]
      }
    }
  )JSON";

ClientApplication::~ClientApplication() {
    reloadSubscription_.disconnect();
}

std::expected<void, StarException> ClientApplication::startup(StringList const& cmdLineArgs) {
    auto assetsSettings = Json::parse_json(ADDITIONAL_ASSETS_SETTINGS);
    if (!assetsSettings)
        return std::unexpected(std::move(assetsSettings.error()));
    auto defaults = Json::parse_json(ADDITIONAL_DEFAULT_CONFIGURATION);
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    auto loader = RootLoader::create({std::move(*assetsSettings), std::move(*defaults),
                                      String("starbound.log"), LogLevel::Info, false,
                                      String("starbound.config")});
    if (!loader)
        return std::unexpected(std::move(loader.error()));
    loader->set_version_name("Client");
    auto initialized = loader->init_or_die(cmdLineArgs);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    root_ = std::move(initialized->first);
    if (auto logged = root_->logger().info("{}", loader->version_string()); !logged)
        return std::unexpected(std::move(logged.error()));
#ifdef __clang__
    if (auto logged = root_->logger().info("Compiled with Clang {}", __clang_version__); !logged)
        return std::unexpected(std::move(logged.error()));
#endif
    return {};
}

std::expected<void, StarException> ClientApplication::shutdown() {
    reloadSubscription_.disconnect();
    std::optional<StarException> failure;
    auto remember = [&](std::expected<void, StarException> result) {
        if (!result) {
            auto logged =
                root_->logger().error("Client shutdown: {}",
                                      Star::output_exception(ExceptionDiagnostic(result.error()),
                                                             true));
            if (!logged)
                EmergencyLog::error("Client shutdown logging failed: {}",
                                    Star::output_exception(ExceptionDiagnostic(logged.error()),
                                                           true));
            if (!failure)
                failure = std::move(result.error());
        }
    };
    if (rootLoader_)
        remember(rootLoader_.finish());
    if (httpSession_)
        remember(httpSession_->stop());
    if (player_)
        player_->set_input(std::nullopt);
    // Lua uninit may still invoke the interface and camera callbacks.
    if (universeClient_)
        remember(universeClient_->disconnect());
    if (mainInterface_)
        remember(mainInterface_->close());
    mainInterface_.reset();
    if (universeServer_) {
        remember(universeServer_->close());
        universeServer_.reset();
    }
    if (statistics_)
        remember(statistics_->write_statistics());
    universeClient_.reset();
    statistics_.reset();
    httpSession_.reset();
    if (titleScreen_)
        remember(titleScreen_->close());
    titleScreen_.reset();
    player_.reset();
    playerStorage_.reset();
    cinematicOverlay_.reset();
    errorScreen_.reset();
    if (guiContext_)
        guiContext_->set_tile_drawer(std::nullopt);
    if (mainMixer_) {
        mainMixer_->set_voice(std::nullopt);
        mainMixer_->set_universe_client({});
        mainMixer_->set_world_painter(std::nullopt);
    }
    worldPainter_.reset();
    voice_.reset();
    input_.reset();
    guiContext_.reset();
    mainMixer_.reset();
    if (failure)
        return std::unexpected(std::move(*failure));
    return {};
}

std::expected<void, StarException>
ClientApplication::application_init(std::shared_ptr<ApplicationController> appController) {
    auto base = Application::application_init(appController);
    if (!base)
        return std::unexpected(std::move(base.error()));
    appController->set_cursor_visible(true);
    auto configResult = root_->configuration();
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto const& configuration = *configResult;
    auto settings = configuration->current_configuration();
    auto windowedSize = settings.get("windowedResolution", {}).and_then(json_to_vec2u);
    if (!windowedSize)
        return std::unexpected(std::move(windowedSize.error()));
    auto fullscreenSize = settings.get("fullscreenResolution", {}).and_then(json_to_vec2u);
    if (!fullscreenSize)
        return std::unexpected(std::move(fullscreenSize.error()));
    auto fullscreen =
        settings.get("fullscreen", {}).and_then([](Json const& value) { return value.to_bool(); });
    if (!fullscreen)
        return std::unexpected(std::move(fullscreen.error()));
    auto borderless =
        settings.get("borderless", {}).and_then([](Json const& value) { return value.to_bool(); });
    if (!borderless)
        return std::unexpected(std::move(borderless.error()));
    auto maximized =
        settings.get("maximized", {}).and_then([](Json const& value) { return value.to_bool(); });
    if (!maximized)
        return std::unexpected(std::move(maximized.error()));
    auto controller = settings.get("controllerInput", {}).and_then([](Json const& value) {
        return value.opt_bool();
    });
    if (!controller)
        return std::unexpected(std::move(controller.error()));
    controllerInput_ = controller->value_or(false);
#ifdef STAR_SYSTEM_WINDOWS
    auto workaround = settings.get("borderlessWorkaround", true).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!workaround)
        return std::unexpected(std::move(workaround.error()));
    appController->set_borderless_workaround(*workaround);
#endif
    if (*fullscreen) {
        auto changed = appController->set_fullscreen_window(*fullscreenSize);
        if (!changed)
            return std::unexpected(std::move(changed.error()));
    } else if (*borderless) {
        auto changed = appController->set_borderless_window();
        if (!changed)
            return std::unexpected(std::move(changed.error()));
    } else if (*maximized) {
        appController->set_maximized_window();
    } else {
        appController->set_normal_window(*windowedSize);
    }
    float updateRate = 1.0f / root_->timing().time_step();
    auto configuredRate = settings.get("updateRate", {});
    if (!configuredRate)
        return std::unexpected(std::move(configuredRate.error()));
    if (*configuredRate) {
        auto rate = configuredRate->to_float();
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        if (!is_finite(*rate) || *rate <= 0.0f)
            return std::unexpected(StarException("updateRate must be finite and positive"));
        updateRate = *rate;
        root_->timing().set_time_step(1.0f / updateRate);
    }
    auto serverRate = settings.get("serverUpdateRate", {});
    if (!serverRate)
        return std::unexpected(std::move(serverRate.error()));
    if (*serverRate) {
        auto rate = serverRate->to_float();
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        if (!is_finite(*rate) || *rate <= 0.0f)
            return std::unexpected(StarException("serverUpdateRate must be finite and positive"));
        root_->timing().set_server_time_step(1.0f / *rate);
    }
    appController->set_target_update_rate(updateRate);
    // Must precede anything that can load assets.
    auto mods = load_mods_();
    if (!mods)
        return std::unexpected(std::move(mods.error()));
    AudioFormat audioFormat = appController->enable_audio();
    mainMixer_ = std::make_unique<MainMixer>(*root_, audioFormat.sampleRate, audioFormat.channels);
    mainMixer_->set_volume(0.5);
    auto painter = WorldPainter::create(*root_);
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    worldPainter_ = std::move(*painter);
    auto gui = GuiContext::create(*root_, mainMixer_->mixer(), appController);
    if (!gui)
        return std::unexpected(std::move(gui.error()));
    guiContext_ = std::move(*gui);
    if (auto applied = apply_render_settings_(settings); !applied)
        return std::unexpected(std::move(applied.error()));
    auto const& preferences = guiContext_->render_preferences();
    appController->set_cursor_hardware(preferences.hardwareCursor);
    worldPainter_->camera().set_pixel_ratio(preferences.zoomLevel);
    auto input = Input::create(*root_);
    if (!input)
        return std::unexpected(std::move(input.error()));
    input_ = std::move(*input);
    auto voice = Voice::create(*root_, appController);
    if (!voice)
        return std::unexpected(std::move(voice.error()));
    voice_ = std::move(*voice);
    guiContext_->bind_input(*input_);
    guiContext_->bind_voice(*voice_);
    mainMixer_->set_voice(optional_ref(voice_));
    auto assetsResult = root_->assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = *assetsResult;
    {
        auto& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        auto font = assets->bytes("/hobo.ttf");
        if (!font)
            return std::unexpected(std::move(font.error()));
        immediateFont_ = **font;
        ImFontConfig config{};
        config.FontDataOwnedByAtlas = false;
        config.FontLoaderFlags = ImGuiFreeTypeLoaderFlags_ForceAutoHint;
        io.Fonts->AddFontFromMemoryTTF(immediateFont_.span().data(), immediateFont_.size(), 16,
                                       &config, io.Fonts->GetGlyphRangesDefault());
    }
    auto minScale = assets->json("/interface.config:minInterfaceScale").and_then([](Json j) {
        return j.to_float();
    });
    if (!minScale)
        return std::unexpected(std::move(minScale.error()));
    minInterfaceScale_ = *minScale;
    auto maxScale = assets->json("/interface.config:maxInterfaceScale").and_then([](Json j) {
        return j.to_float();
    });
    if (!maxScale)
        return std::unexpected(std::move(maxScale.error()));
    maxInterfaceScale_ = *maxScale;
    auto crossover = assets->json("/interface.config:interfaceCrossoverRes").and_then([](Json j) {
        return json_to_vec2f(j);
    });
    if (!crossover)
        return std::unexpected(std::move(crossover.error()));
    crossoverRes_ = *crossover;
    auto title =
        assets->json("/client.config:windowTitle").and_then([](Json j) { return j.to_string(); });
    if (!title)
        return std::unexpected(std::move(title.error()));
    appController->set_application_title(*title);
    auto frameSkip =
        assets->json("/client.config:maxFrameSkip").and_then([](Json j) { return j.to_uint(); });
    if (!frameSkip)
        return std::unexpected(std::move(frameSkip.error()));
    appController->set_max_frame_skip(*frameSkip);
    auto jVoice = configuration->get("voice");
    if (!jVoice)
        return std::unexpected(std::move(jVoice.error()));
    if (*jVoice) {
        auto loaded = voice_->load_json(*jVoice, true);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    auto initialized = voice_->init();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    voice_->set_local_speaker(0);
    return {};
}

std::expected<void, StarException>
ClientApplication::render_init(std::shared_ptr<Renderer> renderer) {
    auto base = Application::render_init(renderer);
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto reloaded = render_reload_();
    if (!reloaded)
        return std::unexpected(std::move(reloaded.error()));
    reloadSubscription_.disconnect();
    reloadSubscription_ = root_->subscribe_reload(
        reloadListener_ = std::make_shared<CallbackListener>(
            [app = std::ref(*this)] { return app.get().render_reload_(); }));
    auto configResult = root_->configuration();
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto const& config = *configResult;
    auto settings = config->current_configuration();
    guiContext_->render_preferences().reset_backend();
    if (auto applied = apply_render_settings_(settings); !applied)
        return std::unexpected(std::move(applied.error()));
    auto const& preferences = guiContext_->render_preferences();
    renderer->set_size_limit_enabled(preferences.limitTextureAtlasSize);
    renderer->set_multi_texturing_enabled(preferences.useMultiTexturing);
    auto gui = guiContext_->render_init(renderer);
    if (!gui)
        return std::unexpected(std::move(gui.error()));
    auto cinematic = Cinematic::create(*guiContext_);
    if (!cinematic)
        return std::unexpected(std::move(cinematic.error()));
    cinematicOverlay_ = std::move(*cinematic);
    auto errorScreen = ErrorScreen::create(*guiContext_);
    if (!errorScreen)
        return std::unexpected(std::move(errorScreen.error()));
    errorScreen_ = std::move(*errorScreen);
    if (titleScreen_) {
        auto title = titleScreen_->render_init(renderer);
        if (!title)
            return std::unexpected(std::move(title.error()));
    }
    if (worldPainter_) {
        auto painter = worldPainter_->render_init(renderer);
        if (!painter)
            return std::unexpected(std::move(painter.error()));
        guiContext_->set_tile_drawer(worldPainter_->tile_drawer());
    }
#ifdef STAR_ENABLE_STEAM_INTEGRATION
#ifdef STAR_SYSTEM_LINUX
    if (app_controller()->steam_is_flatpak()) {
        auto shown =
            config->get("steamFlatpakWarningShown").and_then([](Json j) { return j.opt_bool(); });
        if (!shown)
            return std::unexpected(std::move(shown.error()));
        if (!shown->value_or(false)) {
            auto saved = config->set("steamFlatpakWarningShown", true);
            if (!saved)
                return std::unexpected(std::move(saved.error()));
            auto message = root_->assets()
                               .and_then([](auto assets) {
                                   return assets->json("/interface.config:steamFlatpakWarning");
                               })
                               .and_then([](Json j) { return j.to_string(); });
            if (!message)
                return std::unexpected(std::move(message.error()));
            auto displayed = errorScreen_->set_message(*message);
            if (!displayed)
                return std::unexpected(std::move(displayed.error()));
            return change_state_(MainAppState::SteamFlatpakWarning);
        }
    }
#endif
#endif
    return change_state_(MainAppState::Mods);
}

std::expected<void, StarException> ClientApplication::window_changed(WindowMode windowMode,
                                                                     Vec2U screenSize) {
    auto configResult = root_->configuration();
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = *configResult;
    if (windowMode == WindowMode::Fullscreen) {
        if (auto saved = config->set("fullscreenResolution", json_from_vec2u(screenSize)); !saved)
            return std::unexpected(std::move(saved.error()));
        if (auto saved = config->set("fullscreen", true); !saved)
            return std::unexpected(std::move(saved.error()));
        if (auto saved = config->set("borderless", false); !saved)
            return std::unexpected(std::move(saved.error()));
    } else if (windowMode == WindowMode::Borderless) {
        if (auto saved = config->set("borderless", true); !saved)
            return std::unexpected(std::move(saved.error()));
        if (auto saved = config->set("fullscreen", false); !saved)
            return std::unexpected(std::move(saved.error()));
    } else if (windowMode == WindowMode::Maximized) {
        if (auto saved = config->set("maximized", true); !saved)
            return std::unexpected(std::move(saved.error()));
        if (auto saved = config->set("fullscreen", false); !saved)
            return std::unexpected(std::move(saved.error()));
        if (auto saved = config->set("borderless", false); !saved)
            return std::unexpected(std::move(saved.error()));
    } else {
        if (auto saved = config->set("maximized", false); !saved)
            return std::unexpected(std::move(saved.error()));
        if (auto saved = config->set("fullscreen", false); !saved)
            return std::unexpected(std::move(saved.error()));
        if (auto saved = config->set("borderless", false); !saved)
            return std::unexpected(std::move(saved.error()));
        if (auto saved = config->set("windowedResolution", json_from_vec2u(screenSize)); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    return {};
}

void ClientApplication::window_focus_lost() {
    clear_local_input_();
}

void ClientApplication::clear_local_input_() {
    heldKeyEvents_.clear();
    edgeKeyEvents_.clear();
    controllerLeftStick_ = {};
    controllerRightStick_ = {};
    if (input_)
        input_->clear_input_state();
}

std::expected<void, StarException> ClientApplication::process_input(InputEvent const& event) {
    restore_presented_camera_();
    if (std::holds_alternative<KeyDownEvent>(event)) {
        auto const& keyDown = std::get<KeyDownEvent>(event);
        heldKeyEvents_.push_back(keyDown);
        edgeKeyEvents_.push_back(keyDown);
    } else if (std::holds_alternative<KeyUpEvent>(event)) {
        auto const& keyUp = std::get<KeyUpEvent>(event);
        heldKeyEvents_.filter([&](auto const& keyEvent) { return keyEvent.key != keyUp.key; });

        auto keyName = enum_name<KEY_NAMES>(keyUp.key);
        if (!keyName)
            return std::unexpected(std::move(keyName.error()));
        auto modKey = maybe_enum_value<KEY_MOD_NAMES>(*keyName);
        if (!modKey)
            return std::unexpected(std::move(modKey.error()));
        if (*modKey)
            heldKeyEvents_.transform([&](auto& keyEvent) {
                return KeyDownEvent{keyEvent.key, keyEvent.mods & ~**modKey};
            });
    } else if (std::holds_alternative<ControllerAxisEvent>(event)) {
        auto const& cAxis = std::get<ControllerAxisEvent>(event);
        if (cAxis.controllerAxis == ControllerAxis::LeftX)
            controllerLeftStick_[0] = cAxis.controllerAxisValue;
        else if (cAxis.controllerAxis == ControllerAxis::LeftY)
            controllerLeftStick_[1] = cAxis.controllerAxisValue;
        else if (cAxis.controllerAxis == ControllerAxis::RightX)
            controllerRightStick_[0] = cAxis.controllerAxisValue;
        else if (cAxis.controllerAxis == ControllerAxis::RightY)
            controllerRightStick_[1] = cAxis.controllerAxisValue;
    }

    bool processed = false;
    if (!errorScreen_->accepted()) {
        auto handled = errorScreen_->handle_input_event(event);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
        processed = *handled;
    }
    if (!processed && (state_ == MainAppState::Splash || state_ >= MainAppState::Title)) {
        auto handled = cinematicOverlay_->handle_input_event(event);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
        processed = *handled;
        if (!processed && state_ == MainAppState::Title) {
            auto title = titleScreen_->handle_input_event(event);
            if (!title)
                return std::unexpected(std::move(title.error()));
            processed = *title;
        } else if (!processed && state_ > MainAppState::Title) {
            auto interfaceInput = mainInterface_->handle_input_event(event);
            if (!interfaceInput)
                return std::unexpected(std::move(interfaceInput.error()));
            processed = *interfaceInput;
        }
    }
    input_->handle_input(event, processed);
    return {};
}

std::expected<void, StarException> ClientApplication::update() {
    if (httpSession_) {
        if (auto result = update_http_(); !result)
            return result;
    }
    restore_presented_camera_();
    // Input between logic ticks must keep using the transform actually shown,
    // even when a low render cap allows several updates before the next present.
    auto displayCamera = make_scope_exit([this] {
        // A handoff may have invalidated the snapshot during this update.
        if (inputCamera_)
            worldPainter_->camera().restore_render_transform(inputCamera_->transform);
    });
    auto configuration = root_->configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    if (auto applied = apply_render_settings_((*configuration)->current_configuration()); !applied)
        return std::unexpected(std::move(applied.error()));
    float dt = root_->timing().client_snapshot().scaled_time_step();
    auto& app = app_controller();
    if (state_ >= MainAppState::Title) {
        if (auto service = app->p2p_networking_service()) {
            auto join = service->pull_pending_join();
            if (!std::holds_alternative<std::monostate>(join)) {
                if (std::holds_alternative<P2PNetworkingPeerId>(join))
                    pendingMultiPlayerConnection_ =
                        PendingMultiPlayerConnection{.server = std::move(
                                                         std::get<P2PNetworkingPeerId>(join)),
                                                     .account = {},
                                                     .password = {},
                                                     .forceLegacy = false};
                else
                    pendingMultiPlayerConnection_ =
                        PendingMultiPlayerConnection{.server = std::move(
                                                         std::get<HostAddressWithPort>(join)),
                                                     .account = {},
                                                     .password = {},
                                                     .forceLegacy = false};
                join.emplace<0>();
                auto changed = change_state_(MainAppState::Title);
                if (!changed)
                    return std::unexpected(std::move(changed.error()));
            }
            if (auto request = service->pull_join_request()) {
                auto handled = mainInterface_
                                   ? mainInterface_->queue_join_request(std::move(*request))
                                   : request->second.fulfill(P2PJoinRequestReply::Ignore);
                if (!handled)
                    return std::unexpected(std::move(handled.error()));
            }
            auto updated = service->update();
            if (!updated)
                return std::unexpected(std::move(updated.error()));
        }
    }
    if (!errorScreen_->accepted()) {
        auto updated = errorScreen_->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
#ifdef STAR_ENABLE_STEAM_INTEGRATION
#ifdef STAR_SYSTEM_LINUX
    if (state_ == MainAppState::SteamFlatpakWarning) {
        auto updated = update_steam_flatpak_warning_(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    } else
#endif
#endif
        if (state_ == MainAppState::Mods) {
        auto updated = update_mods_(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    } else if (state_ == MainAppState::ModsWarning) {
        auto updated = update_mods_warning_(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    std::expected<void, StarException> stateUpdate;
    if (state_ == MainAppState::Splash)
        stateUpdate = update_splash_(dt);
    else if (state_ == MainAppState::Error)
        stateUpdate = update_error_(dt);
    else if (state_ == MainAppState::Title)
        stateUpdate = update_title_(dt);
    else if (state_ > MainAppState::Title) {
        stateUpdate = update_running_(dt);
        if (!stateUpdate)
            stateUpdate = set_error_("Exception caught in client main-loop",
                                     ExceptionDiagnostic(stateUpdate.error()));
    }
    if (!stateUpdate)
        return std::unexpected(std::move(stateUpdate.error()));
    // Drain encoded voice outside gameplay so microphone settings remain live.
    if (state_ <= MainAppState::Title) {
        DataStreamBuffer data;
        auto sent = voice_->send(data);
        if (!sent)
            return std::unexpected(std::move(sent.error()));
    }
    auto cleaned = guiContext_->cleanup();
    if (!cleaned)
        return std::unexpected(std::move(cleaned.error()));
    edgeKeyEvents_.clear();
    input_->finish_tick();
    ++framesSkipped_;
    return {};
}

std::expected<void, StarException> ClientApplication::update_http_() {
    if (auto result = httpSession_->poll(); !result)
        return result;
    if (!mainInterface_)
        return {};
    auto next = httpSession_->approval();
    if (next ? displayedApproval_ == next->id : !displayedApproval_)
        return {};

    auto& manager = mainInterface_->pane_manager();
    constexpr auto PANE = MainInterfacePanes::HttpTrustDialog;
    if (displayedApproval_) {
        // Release the old pane and its reply before reusing its widgets.
        auto removed = manager.dismiss_registered_pane(PANE);
        if (!removed)
            return std::unexpected(std::move(removed.error()));
        displayedApproval_.reset();
    }
    if (!next)
        return {};
    auto deny = [&](StarException const& error) -> std::expected<void, StarException> {
        // Settle this generation even when displaying or logging the prompt fails.
        auto denied = httpSession_->resolve_approval(next->id, false, false);
        if (!denied)
            return denied;
        return logger().warn_exception("HTTP approval unavailable; request denied",
                                       ExceptionDiagnostic(error));
    };
    auto dialog = manager.registered_pane<HttpTrustDialog>(PANE);
    if (!dialog)
        return deny(dialog.error());
    auto prepared =
        (*dialog)->display_request(next->domain,
                                   [session = std::weak_ptr(httpSession_),
                                    id = next->id](bool allow, bool remember)
                                       -> std::expected<void, StarException> {
                                       if (auto owner = session.lock())
                                           return owner->resolve_approval(id, allow, remember);
                                       return {};
                                   });
    if (!prepared) {
        (*dialog)->remove_all_children();
        return deny(prepared.error());
    }
    auto shown = manager.display_registered_pane(PANE);
    if (!shown) {
        // displayPane can have inserted the pane before its displayed() failed.
        auto removed = manager.dismiss_registered_pane(PANE);
        if (!removed)
            return std::unexpected(std::move(removed.error()));
        if (!*removed) {
            if (auto cleared = (*dialog)->dismissed(); !cleared)
                return cleared;
        }
        return deny(shown.error());
    }
    displayedApproval_ = next->id;
    return {};
}

std::expected<void, StarException> ClientApplication::apply_render_settings_(Json const& settings) {
    auto& preferences = guiContext_->render_preferences();
    auto rejected = preferences.observe(settings);
    if (!rejected)
        return std::unexpected(std::move(rejected.error()));
    for (auto key : *rejected) {
        if (auto logged =
                logger().warn("Ignoring invalid {} preference; keeping previous display setting",
                              key);
            !logged)
            return std::unexpected(std::move(logged.error()));
    }
    if (auto renderer = Application::renderer()) {
        if (auto applied = preferences.apply_output(*renderer, preferences.output); !applied) {
            if (!applied.error().is<OutputPreferenceRejected>())
                return std::unexpected(std::move(applied.error()));
            if (auto logged =
                    logger().warn("Keeping previous display output: {}", preferences.outputNotice);
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
        auto surfaceEffects = surface_effects_(settings);
        if (!surfaceEffects)
            return std::unexpected(std::move(surfaceEffects.error()));
        if (loadedSurfaceEffects_ && *loadedSurfaceEffects_ != *surfaceEffects) {
            if (auto reloaded = render_reload_(); !reloaded)
                return reloaded;
        }
    }
    if (appliedVSync_ != preferences.vsync) {
        if (auto applied = app_controller()->set_v_sync_enabled(preferences.vsync); !applied)
            return std::unexpected(std::move(applied.error()));
        appliedVSync_ = preferences.vsync;
    }
    float rate = static_cast<float>(preferences.fpsLimit);
    if (appliedRenderFpsLimit_ != rate) {
        app_controller()->set_target_render_rate(rate);
        appliedRenderFpsLimit_ = rate;
    }
    return {};
}

std::expected<void, StarException> ClientApplication::render() {
    preparedCamera_.reset();
    framesSkipped_ = 0;
    auto const& preferences = guiContext_->render_preferences();
    auto& renderer = Application::renderer();

    auto sampling = renderer->set_multi_sampling(preferences.antiAliasing ? 4 : 0);
    if (!sampling)
        return std::unexpected(std::move(sampling.error()));
    auto mainHdr = renderer->set_main_hdr(preferences.hdr);
    if (!mainHdr)
        return std::unexpected(std::move(mainHdr.error()));
    auto effect = renderer->switch_effect_config("interface");
    if (!effect)
        return std::unexpected(std::move(effect.error()));
    if (preferences.interfaceScale != 0) {
        guiContext_->set_interface_scale(preferences.interfaceScale);
    } else {
        auto width = guiContext_->window_width();
        if (!width)
            return std::unexpected(std::move(width.error()));
        auto height = guiContext_->window_height();
        if (!height)
            return std::unexpected(std::move(height.error()));
        guiContext_->set_interface_scale(*width >= crossoverRes_[0] && *height >= crossoverRes_[1]
                                             ? maxInterfaceScale_
                                             : minInterfaceScale_);
    }

    if (state_ == MainAppState::Mods || state_ == MainAppState::Splash) {
        auto cinematic = cinematicOverlay_->render();
        if (!cinematic)
            return std::unexpected(std::move(cinematic.error()));

    } else if (state_ == MainAppState::Title) {
        auto title = titleScreen_->render(
            root_->timing().time_scale() == 0.0f ? 1.0f : app_controller()->render_interpolation());
        if (!title)
            return std::unexpected(std::move(title.error()));
        auto cinematic = cinematicOverlay_->render();
        if (!cinematic)
            return std::unexpected(std::move(cinematic.error()));

    } else if (state_ > MainAppState::Title) {
        std::shared_ptr<WorldClient> worldClient = universeClient_->world_client();
        PresentationContext const presentation(universeClient_->paused() ||
                                                       root_->timing().time_scale() == 0.0f
                                                   ? 1.0f
                                                   : app_controller()->render_interpolation(),
                                               app_controller()->render_epoch());
        if (worldClient) {
            auto& camera = worldPainter_->camera();
            auto playerEpoch = player_ ? player_->presentation_epoch() : 0;
            auto renderEpoch = presentation.epoch();
            if (presentedWorld_.lock() != worldClient || presentedPlayer_.lock() != player_ ||
                presentedPlayerEpoch_ != playerEpoch || presentedRenderEpoch_ != renderEpoch) {
                worldClient->reset_presentation();
                camera.reset_presentation();
                presentedWorld_ = worldClient;
                presentedPlayer_ = player_;
                presentedPlayerEpoch_ = playerEpoch;
                presentedRenderEpoch_ = renderEpoch;
            }
            camera.set_screen_size(renderer->screen_size());
            camera.set_render_interpolation(presentation.interpolation());
            auto totalStart = std::chrono::time_point_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
            auto worldEffect = renderer->switch_effect_config("world");
            if (!worldEffect)
                return std::unexpected(std::move(worldEffect.error()));
            bool worldEmission = std::ranges::any_of(postProcessLayers_, [](auto const& layer) {
                return layer.worldEmission && layer.passes > 0 &&
                       (!layer.group || layer.group->get().enabled);
            });
            if (worldEmission != worldEmissionRequested_) {
                auto result = renderer->set_effect_parameter("worldEmissionEnabled", worldEmission);
                if (!result)
                    return std::unexpected(std::move(result.error()));
                worldEmissionRequested_ = worldEmission;
            }
            auto clientStart = totalStart;
            auto rendered = worldClient->render(renderData_, TilePainter::BORDER_TILE_SIZE,
                                                worldPainter_->tile_drawer(), presentation);
            if (!rendered)
                return std::unexpected(std::move(rendered.error()));
            root_->log_map()
                .set("client_render_world_client",
                     Star::format("{:05d}\u00b5s",
                                  (std::chrono::time_point_cast<std::chrono::microseconds>(
                                       std::chrono::steady_clock::now() +
                                       std::chrono::nanoseconds(500)) -
                                   clientStart)
                                      .count()));

            auto paintStart = std::chrono::time_point_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
            auto painted =
                worldPainter_->render(renderData_, [&]() -> std::expected<bool, StarException> {
                    return worldClient->wait_for_lighting(std::ref(renderData_));
                });
            if (!painted)
                return std::unexpected(std::move(painted.error()));
            root_->log_map()
                .set("client_render_world_painter",
                     Star::format("{:05d}\u00b5s",
                                  (std::chrono::time_point_cast<std::chrono::microseconds>(
                                       std::chrono::steady_clock::now() +
                                       std::chrono::nanoseconds(500)) -
                                   paintStart)
                                      .count()));
            root_->log_map()
                .set("client_render_world_total",
                     Star::format("{:05d}\u00b5s",
                                  (std::chrono::time_point_cast<std::chrono::microseconds>(
                                       std::chrono::steady_clock::now() +
                                       std::chrono::nanoseconds(500)) -
                                   totalStart)
                                      .count()));
            preparedCamera_ = PresentedCamera{camera.render_transform(), worldClient, player_,
                                              playerEpoch, renderEpoch};

            auto size = Vec2F(renderer->screen_size());
            auto quad = render_flat_rect(RectF::with_size(size / -2, size), Vec4B::filled(0), 0.0f);
            for (auto& layer : postProcessLayers_) {
                if (!layer.group || layer.group->get().enabled) {
                    for (unsigned i = 0; i < layer.passes; i++) {
                        for (auto& effect : layer.effects) {
                            auto switched = renderer->switch_effect_config(effect);
                            if (!switched)
                                return std::unexpected(std::move(switched.error()));
                            renderer->render(quad);
                        }
                    }
                }
            }
        }
        auto interfaceEffect = renderer->switch_effect_config("interface");
        if (!interfaceEffect)
            return std::unexpected(std::move(interfaceEffect.error()));
        auto start = std::chrono::time_point_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
        auto inWorld = mainInterface_->render_in_world_elements(presentation);
        if (!inWorld)
            return std::unexpected(std::move(inWorld.error()));
        auto interfaceRendered = mainInterface_->render();
        if (!interfaceRendered)
            return std::unexpected(std::move(interfaceRendered.error()));
        auto cinematic = cinematicOverlay_->render();
        if (!cinematic)
            return std::unexpected(std::move(cinematic.error()));
        root_->log_map().set("client_render_interface",
                             Star::format("{:05d}\u00b5s",
                                          (std::chrono::time_point_cast<std::chrono::microseconds>(
                                               std::chrono::steady_clock::now() +
                                               std::chrono::nanoseconds(500)) -
                                           start)
                                              .count()));
    }

    if (!errorScreen_->accepted())
        return errorScreen_->render();
    return {};
}

void ClientApplication::restore_presented_camera_() {
    if (!inputCamera_ || !worldPainter_)
        return;
    auto world = universeClient_ ? universeClient_->world_client() : nullptr;
    if (state_ <= MainAppState::Title || !world || inputCamera_->world.lock() != world ||
        inputCamera_->player.lock() != player_ ||
        inputCamera_->playerEpoch != (player_ ? player_->presentation_epoch() : 0) ||
        inputCamera_->renderEpoch != app_controller()->render_epoch()) {
        inputCamera_.reset();
        worldPainter_->camera().reset_presentation();
        return;
    }
    worldPainter_->camera().restore_render_transform(inputCamera_->transform);
}

std::expected<void, StarException> ClientApplication::frame_presented() {
    inputCamera_ = std::move(preparedCamera_);
    preparedCamera_.reset();
    restore_presented_camera_();
    return {};
}

std::expected<void, StarException>
ClientApplication::get_audio_data(std::span<std::int16_t> sampleData, std::size_t frameCount) {
    if (!mainMixer_)
        return {};
    return mainMixer_->read(sampleData, frameCount,
                            [&](std::span<std::int16_t> buffer, std::size_t frames,
                                unsigned channels) -> std::expected<void, StarException> {
                                if (voice_)
                                    voice_->mix(buffer, frames, channels);
                                return {};
                            });
}

constexpr char POST_PROCESS_GROUPS_ROOT[] = "postProcessGroups";

std::expected<ClientApplication::SurfaceEffects, StarException>
ClientApplication::surface_effects_(Json const& settings) {
    auto water = settings.get_bool("waterEffects", false);
    if (!water)
        return std::unexpected(std::move(water.error()));
    auto enhanced = settings.get_bool("enhancedLighting", false);
    if (!enhanced)
        return std::unexpected(std::move(enhanced.error()));
    return SurfaceEffects{.water = *water, .spriteMask = *water || *enhanced};
}

std::expected<void, StarException> ClientApplication::render_reload_() {
    presentedWorld_.reset();
    auto assetsResult = root_->assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = *assetsResult;
    auto renderer = Application::renderer();
    auto loadEffectConfig = [&](String const& name, String const& sourceName = "",
                                String const& target = "",
                                bool bindSpriteMask = false) -> std::expected<void, StarException> {
        String path =
            Star::format("/rendering/effects/{}.config", sourceName.empty() ? name : sourceName);
        auto exists = assets->asset_exists(path);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (!*exists)
            return std::unexpected(
                RendererException::format("Missing Vulkan effect configuration '{}'", path));
        auto config = assets->json(path);
        if (!config)
            return std::unexpected(std::move(config.error()));
        if (!target.empty()) {
            config = config->set("frameBuffer", target);
            if (!config)
                return std::unexpected(std::move(config.error()));
        }
        if (bindSpriteMask) {
            auto textures = config->get_object("effectTextures", {});
            if (!textures)
                return std::unexpected(std::move(textures.error()));
            // Existing independent world shaders may not use this input.
            if (textures->find_ref("spriteOcclusionMap")) {
                auto inputs = config->get_array("frameBufferTextures", {});
                if (!inputs)
                    return std::unexpected(std::move(inputs.error()));
                bool present = false;
                for (auto const& input : *inputs) {
                    auto texture = input.opt_string("texture");
                    if (!texture)
                        return std::unexpected(std::move(texture.error()));
                    if (*texture && **texture == "spriteOcclusionMap") {
                        present = true;
                        break;
                    }
                }
                if (!present) {
                    inputs->push_back(JsonObject{{"framebuffer", "waterSpriteOcclusion"},
                                                  {"texture", "spriteOcclusionMap"}});
                    config = config->set("frameBufferTextures", std::move(*inputs));
                    if (!config)
                        return std::unexpected(std::move(config.error()));
                }
            }
        }
        auto sourceFor = [&](Json const& value) -> std::expected<String, StarException> {
            auto shader = value.to_string();
            if (!shader)
                return std::unexpected(std::move(shader.error()));
            auto multiline = shader->contains('\n');
            if (!multiline)
                return std::unexpected(std::move(multiline.error()));
            if (*multiline)
                return std::move(*shader);
            auto shaderPath = AssetPath::relative_to(path, *shader);
            auto bytes = assets->bytes(shaderPath);
            if (!bytes)
                return std::unexpected(std::move(bytes.error()));
            std::string source{std::string_view((*bytes)->span())};
            // Asset-backed GLSL stages may splice quoted, relative source libraries.
            // Do not scan included text again; shader libraries are not stages.
            constexpr std::string_view INCLUDE = "\n#include \"";
            for (std::size_t cursor = 0;;) {
                auto const include = source.find(INCLUDE, cursor);
                if (include == std::string::npos)
                    break;
                auto const start = include + INCLUDE.size();
                auto const end = source.find_first_of("\"\n", start);
                if (end == std::string::npos || source[end] != '"')
                    break; // Let the shader compiler diagnose a malformed directive.
                auto const name = std::string_view(source).substr(start, end - start);
                auto library = assets->bytes(AssetPath::relative_to(shaderPath, String(name)));
                if (!library)
                    return std::unexpected(std::move(library.error()));
                auto const code = std::string_view((*library)->span());
                source.replace(include + 1, end - include, code);
                cursor = include + 1 + code.size();
            }
            return String(std::move(source));
        };
        auto shaderConfig = config->get_object("effectShadersVulkan");
        if (!shaderConfig)
            return std::unexpected(
                RendererException::format("Effect '{}' requires effectShadersVulkan with explicit "
                                          "Vulkan vertex and fragment shaders",
                                          name));

        // Older mods can override just a bundled stage path. Diagnose a stale
        // Vulkan variant without shipping or compiling the retired shaders.
        auto guards = config->get_object("vulkanLegacySourceGuard", {});
        if (!guards)
            return std::unexpected(std::move(guards.error()));
        if (!guards->empty()) {
            auto legacy = config->get_object("effectShaders");
            if (!legacy)
                return std::unexpected(std::move(legacy.error()));
            for (auto const& [stage, expectedValue] : *guards) {
                auto entry = legacy->find_ref(stage);
                if (!entry)
                    return std::unexpected(
                        RendererException::
                            format("Effect '{}' is missing its guarded legacy stage '{}'", name,
                                   stage));
                auto source = entry->get().string_ref();
                if (!source)
                    return std::unexpected(std::move(source.error()));
                auto multiline = source->get().contains('\n');
                if (!multiline)
                    return std::unexpected(std::move(multiline.error()));
                std::uint64_t fingerprint;
                if (*multiline) {
                    fingerprint = legacy_shader_source_fingerprint(source->get().utf8());
                } else {
                    auto legacyPath = AssetPath::relative_to(path, source->get());
                    auto supplied = assets->asset_exists(legacyPath);
                    if (!supplied)
                        return std::unexpected(std::move(supplied.error()));
                    if (!*supplied)
                        continue;
                    auto bytes = assets->bytes(legacyPath);
                    if (!bytes)
                        return std::unexpected(std::move(bytes.error()));
                    fingerprint =
                        legacy_shader_source_fingerprint(std::string_view((*bytes)->span()));
                }
                auto expected = expectedValue.string_ref();
                if (!expected)
                    return std::unexpected(std::move(expected.error()));
                if (expected->get() != Star::format("{:016x}", fingerprint))
                    return std::unexpected(
                        RendererException::
                            format("Effect '{}' overrides legacy stage '{}'; port it to "
                                   "effectShadersVulkan and update vulkanLegacySourceGuard",
                                   name, stage));
            }
        }
        StringMap<String> shaders;
        for (auto const& [stage, value] : *shaderConfig) {
            if (!value.is_type(Json::Type::String))
                continue;
            auto shader = sourceFor(value);
            if (!shader)
                return std::unexpected(std::move(shader.error()));
            shaders[stage] = std::move(*shader);
        }
        return renderer->load_effect_config(name, *config, shaders);
    };
    auto renderConfig = assets->json("/rendering/vulkan.config");
    if (!renderConfig)
        return std::unexpected(std::move(renderConfig.error()));
    auto configResult = root_->configuration();
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = *configResult;
    auto surfaceEffects = surface_effects_(config->current_configuration());
    if (!surfaceEffects)
        return std::unexpected(std::move(surfaceEffects.error()));
    if (surfaceEffects->spriteMask) {
        auto waterTargets = assets->json("/rendering/water.config:frameBuffers");
        if (!waterTargets)
            return std::unexpected(std::move(waterTargets.error()));
        auto targets = renderConfig->get("frameBuffers").and_then([&](Json value) {
            if (surfaceEffects->water) {
                return waterTargets->to_object().and_then([&](JsonObject buffers) {
                    return value.set_all(std::move(buffers));
                });
            }
            return waterTargets->get("waterSpriteOcclusion").and_then([&](Json mask) {
                return value.set("waterSpriteOcclusion", std::move(mask));
            });
        });
        if (!targets)
            return std::unexpected(std::move(targets.error()));
        renderConfig = renderConfig->set("frameBuffers", std::move(*targets));
        if (!renderConfig)
            return std::unexpected(std::move(renderConfig.error()));
    }
    if (worldPainter_)
        worldPainter_->invalidate_lighting_texture();
    auto loaded = renderer->load_config(*renderConfig);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto world = loadEffectConfig("world", "", "", surfaceEffects->spriteMask); !world)
        return world;
    if (surfaceEffects->spriteMask) {
        if (auto mask = loadEffectConfig("waterSpriteMask"); !mask)
            return mask;
    }
    if (surfaceEffects->water) {
        if (auto reflection = loadEffectConfig("worldReflection", "world", "waterReflection", true);
            !reflection)
            return reflection;
        for (auto const& target :
             std::array<String, 3>{"waterScene", "waterSurface", "waterReflection"}) {
            if (auto copy = loadEffectConfig(target + "Copy", "surface_copy", target); !copy)
                return copy;
        }
        if (auto surface = loadEffectConfig("water"); !surface)
            return surface;
    }
    loadedSurfaceEffects_ = *surfaceEffects;
    auto groupsConfig = config->get(POST_PROCESS_GROUPS_ROOT);
    if (!groupsConfig)
        return std::unexpected(std::move(groupsConfig.error()));
    if (!groupsConfig->is_type(Json::Type::Object)) {
        auto saved = config->set(POST_PROCESS_GROUPS_ROOT, JsonObject());
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        *groupsConfig = JsonObject();
    }
    postProcessGroups_.clear();
    auto groups = assets->json("/client.config:postProcessGroups").and_then([](Json j) {
        return j.to_object();
    });
    if (!groups)
        return std::unexpected(std::move(groups.error()));
    for (auto&& [name, definition] : *groups) {
        auto groupConfig = groupsConfig->opt(name);
        if (!groupConfig)
            return std::unexpected(std::move(groupConfig.error()));
        auto enabled = definition.get_bool("enabledDefault", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        if (*groupConfig) {
            enabled = (**groupConfig).get_bool("enabled", *enabled);
            if (!enabled)
                return std::unexpected(std::move(enabled.error()));
        } else {
            auto saved = config->set_path(Star::format("{}.{}", POST_PROCESS_GROUPS_ROOT, name),
                                          JsonObject());
            if (!saved)
                return std::unexpected(std::move(saved.error()));
        }
        auto added = postProcessGroups_.add(name, PostProcessGroup{*enabled});
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    postProcessLayers_.clear();
    worldEmissionRequested_ = false;
    labelledPostProcessLayers_.clear();
    auto layers = assets->json("/client.config:postProcessLayers").and_then([](Json j) {
        return j.iterate_array();
    });
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    for (auto const& layer : *layers) {
        auto effects = layer.get("effects").and_then(json_to_string_list);
        if (!effects)
            return std::unexpected(std::move(effects.error()));
        for (auto& effect : *effects) {
            auto loadedEffect = loadEffectConfig(effect);
            if (!loadedEffect)
                return std::unexpected(std::move(loadedEffect.error()));
        }
        std::optional<std::reference_wrapper<PostProcessGroup>> group;
        auto groupName = layer.opt_string("group");
        if (!groupName)
            return std::unexpected(std::move(groupName.error()));
        if (*groupName) {
            auto found = postProcessGroups_.get(**groupName);
            if (!found)
                return std::unexpected(std::move(found.error()));
            group = *found;
        }
        auto label = layer.opt_string("name");
        if (!label)
            return std::unexpected(std::move(label.error()));
        if (*label) {
            auto added = labelledPostProcessLayers_.add(**label, postProcessLayers_.size());
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        auto passes = layer.get_uint("passes", 1);
        if (!passes)
            return std::unexpected(std::move(passes.error()));
        auto worldEmission = layer.get_bool("worldEmission", false);
        if (!worldEmission)
            return std::unexpected(std::move(worldEmission.error()));
        postProcessLayers_.push_back(PostProcessLayer{.effects = std::move(*effects),
                                                      .passes = static_cast<unsigned>(*passes),
                                                      .group = group,
                                                      .worldEmission = *worldEmission});
    }
    return loadEffectConfig("interface");
}

std::expected<void, StarException>
ClientApplication::set_post_process_layer_passes(String const& layer, unsigned const& passes) {
    auto index = labelledPostProcessLayers_.get(layer);
    if (!index)
        return std::unexpected(std::move(index.error()));
    auto found = postProcessLayers_.at(index->get());
    if (!found)
        return std::unexpected(std::move(found.error()));
    found->get().passes = passes;
    return {};
}
std::expected<void, StarException>
ClientApplication::set_post_process_group_enabled(String const& group, bool const& enabled,
                                                  std::optional<bool> const& save) {
    auto found = postProcessGroups_.get(group);
    if (!found)
        return std::unexpected(std::move(found.error()));
    found->get().enabled = enabled;
    if (save.value_or(false)) {
        auto config = root_->configuration();
        if (!config)
            return std::unexpected(std::move(config.error()));
        return (*config)->set_path(Star::format("{}.{}.enabled", POST_PROCESS_GROUPS_ROOT, group),
                                   enabled);
    }
    return {};
}
std::expected<bool, StarException>
ClientApplication::post_process_group_enabled(String const& group) {
    auto found = postProcessGroups_.get(group);
    if (!found)
        return std::unexpected(std::move(found.error()));
    return found->get().enabled;
}

std::expected<Json, StarException> ClientApplication::post_process_groups() {
    return root_->assets().and_then(
        [](auto assets) { return assets->json("/client.config:postProcessGroups"); });
}

unsigned ClientApplication::frames_skipped() const {
    return framesSkipped_;
}

std::expected<void, StarException> ClientApplication::change_state_(MainAppState newState) {
    auto oldState = state_;
    // Publish before any phase: callbacks and recovery observe the requested state.
    state_ = newState;
    if (newState == MainAppState::Quit)
        app_controller()->quit();
    if (auto prepared = prepare_state_cinematic_(newState); !prepared)
        return prepared;
    if (auto tornDown = teardown_transition_(oldState, newState); !tornDown)
        return tornDown;
    if (oldState < MainAppState::Title && newState >= MainAppState::Title) {
        if (auto prepared = prepare_title_services_(); !prepared)
            return prepared;
    }
    if (newState == MainAppState::Title) {
        if (oldState > MainAppState::Title) {
            if (auto reset = titleScreen_->reset_state(); !reset)
                return reset;
        }
        return prepare_title_form_();
    }
    if (newState > MainAppState::Title)
        return start_session_(newState);
    return {};
}

std::expected<void, StarException>
ClientApplication::prepare_state_cinematic_(MainAppState newState) {
    if (newState == MainAppState::Mods || newState == MainAppState::Splash) {
        auto assets = root_->assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto path = newState == MainAppState::Mods ? "/cinematics/mods/modloading.cinematic"
                                                   : "/cinematics/splash.cinematic";
        if (auto loaded = cinematicOverlay_->load_optional((*assets)->json(std::string_view(path)));
            !loaded)
            return loaded;
        if (newState == MainAppState::Splash) {
            auto loader = Thread::invoke("Async root loader", [root = std::ref(*root_)] {
                return root.get().fully_load();
            });
            if (!loader)
                return std::unexpected(std::move(loader.error()));
            rootLoader_ = std::move(*loader);
        }
    }
    return {};
}

std::expected<void, StarException> ClientApplication::teardown_transition_(MainAppState oldState,
                                                                           MainAppState newState) {
    auto& app = app_controller();
    // Teardown must finish even when disconnect, persistence or server shutdown fails.
    std::optional<StarException> cleanupError;
    auto remember = [&](auto result) {
        if (!result) {
            if (cleanupError)
                cleanupError = cleanupError->with_context(
                    Star::format("Additional client cleanup failure: {}",
                                 Star::output_exception(ExceptionDiagnostic(result.error()),
                                                        true)));
            else
                cleanupError = std::move(result.error());
        }
    };
    if (oldState > MainAppState::Title && newState <= MainAppState::Title) {
        if (universeClient_)
            remember(universeClient_->disconnect());
        if (universeServer_) {
            remember(universeServer_->close());
            universeServer_.reset();
        }
        cinematicOverlay_->stop();
        if (httpSession_)
            remember(httpSession_->set_approval_available(false));
        displayedApproval_.reset();
        if (player_)
            player_->set_input(std::nullopt);
        if (mainInterface_)
            remember(mainInterface_->close());
        mainInterface_.reset();
        if (player_ && player_->is_temporary()) {
            cinematicOverlay_->set_player({});
            player_.reset();
        }
        voice_->clear_speakers();
        if (auto service = app->p2p_networking_service()) {
            remember(service->set_join_unavailable());
            service->set_accepting_p2_p_connections(false);
        }
    }
    if (oldState > MainAppState::Title && newState == MainAppState::Title) {
        currentRemoteJoin_.reset();
        mainMixer_->set_universe_client({});
    }
    if (oldState >= MainAppState::Title && newState < MainAppState::Title) {
        playerStorage_.reset();
        if (statistics_) {
            remember(statistics_->write_statistics());
            statistics_.reset();
        }
        if (httpSession_)
            remember(httpSession_->stop());
        universeClient_.reset();
        httpSession_.reset();
        mainMixer_->set_universe_client({});
        if (titleScreen_)
            remember(titleScreen_->close());
        titleScreen_.reset();
    }
    if (cleanupError)
        return std::unexpected(std::move(*cleanupError));
    return {};
}

std::expected<void, StarException>
ClientApplication::install_lua_callbacks_(String const& name,
                                          std::expected<LuaCallbacks, StarException> callbacks) {
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    return universeClient_->set_lua_callbacks(name, std::move(*callbacks));
}

std::expected<void, StarException> ClientApplication::prepare_title_services_() {
    auto& app = app_controller();
    if (rootLoader_) {
        auto loaded = rootLoader_.finish();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    cinematicOverlay_->stop();
    auto storage = PlayerStorage::create(*root_, root_->to_storage_path("player"));
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    playerStorage_ = std::move(*storage);
    auto statistics =
        Statistics::create(*root_, root_->to_storage_path("player"), app->statistics_service());
    if (!statistics)
        return std::unexpected(std::move(statistics.error()));
    statistics_ = std::move(*statistics);
    auto client = UniverseClient::create(*root_, playerStorage_, statistics_,
                                         root_->to_storage_path("universeclient"));
    if (!client)
        return std::unexpected(std::move(client.error()));
    universeClient_ = std::move(*client);
    httpSession_ = std::make_shared<LuaHttpSession>(*root_);
    if (auto installed =
            install_lua_callbacks_("universe",
                                   lua_bindings::make_universe_client_callbacks(*root_,
                                                                                *universeClient_));
        !installed)
        return installed;
    if (auto installed =
            install_lua_callbacks_("input", lua_bindings::make_input_callbacks(*input_));
        !installed)
        return installed;
    if (auto installed =
            install_lua_callbacks_("voice", lua_bindings::make_voice_callbacks(*voice_));
        !installed)
        return installed;
    if (auto installed =
            install_lua_callbacks_("camera",
                                   lua_bindings::make_camera_callbacks(*root_,
                                                                       worldPainter_->camera()));
        !installed)
        return installed;
    if (auto installed =
            install_lua_callbacks_("renderer", lua_bindings::make_rendering_callbacks(*this));
        !installed)
        return installed;
    auto config = root_->configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto alwaysAllow = (*config)->get_path("safe.alwaysAllowClipboard");
    if (!alwaysAllow)
        return std::unexpected(std::move(alwaysAllow.error()));
    bool allowClipboard = false;
    if (*alwaysAllow) {
        auto allowed = alwaysAllow->to_bool();
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        allowClipboard = *allowed;
    }
    if (auto installed =
            install_lua_callbacks_("clipboard",
                                   lua_bindings::make_clipboard_callbacks(*input_, *root_,
                                                                          root_->logger(), app,
                                                                          allowClipboard));
        !installed)
        return installed;
    auto httpEnabled = (*config)->get_path("safe.luaHttp.enabled").and_then([](Json const& value) {
        return value.opt_bool();
    });
    if (!httpEnabled)
        return std::unexpected(std::move(httpEnabled.error()));
    if (auto installed =
            install_lua_callbacks_("http",
                                   lua_bindings::make_http_callbacks(httpSession_,
                                                                     httpEnabled->value_or(false)));
        !installed)
        return installed;
    install_player_reload_callbacks_();
    mainMixer_->set_universe_client(universeClient_);
    auto title =
        TitleScreen::create(*guiContext_, playerStorage_, mainMixer_->mixer(), universeClient_);
    if (!title)
        return std::unexpected(std::move(title.error()));
    titleScreen_ = std::move(*title);
    if (auto renderer = Application::renderer()) {
        if (auto initialized = titleScreen_->render_init(renderer); !initialized)
            return initialized;
    }
    return {};
}

void ClientApplication::install_player_reload_callbacks_() {
    universeClient_->player_reload_pre_callback() =
        [this](bool resetInterfaces) -> std::expected<void, StarException> {
        if (!resetInterfaces || !mainInterface_)
            return {};
        if (auto prepared = mainInterface_->prepare_player_reload(); !prepared)
            return std::unexpected(std::move(prepared.error()));
        if (auto cinematic = player_->set_in_cinematic(false); !cinematic)
            return std::unexpected(std::move(cinematic.error()));
        player_->clear_local_controls();
        player_->set_wire_connector(std::nullopt);
        player_->set_input(std::nullopt);
        clear_local_input_();
        guiContext_->set_shift_held(false);
        return {};
    };
    universeClient_->player_reload_callback() =
        [this](bool resetInterfaces) -> std::expected<void, StarException> {
        if (!mainInterface_)
            return {};
        bool playerReplaced = false;
        if (resetInterfaces) {
            auto player = universeClient_->main_player();
            playerReplaced = player != player_;
            if (playerReplaced) {
                // This also releases the rejected target when UniverseClient restores
                // the old player after a failed post callback.
                player_->set_input(std::nullopt);
                player_->set_wire_connector(std::nullopt);
                player_ = std::move(player);
                player_->clear_local_controls();
                cinematicOverlay_->stop();
            }
            player_->set_input(optional_ref(input_));
            cinematicOverlay_->set_player(player_);
            reset_player_camera_();
        }
        return mainInterface_->finish_player_reload(resetInterfaces, playerReplaced);
    };
}

void ClientApplication::reset_player_camera_() {
    inputCamera_.reset();
    preparedCamera_.reset();
    presentedPlayer_.reset();
    cameraXOffset_ = cameraYOffset_ = cameraOffsetDownTime_ = 0.0f;
    snapBackCameraOffset_ = false;
    cameraZoomDirection_ = 0;
    cameraPositionSmoother_ = player_->position();
    cameraSmoothDelta_ = {};
    if (auto world = universeClient_->world_client();
        world && world->in_world() && !mainInterface_->fixed_camera())
        worldPainter_->set_camera_position(world->geometry(), cameraPositionSmoother_);
    worldPainter_->camera().reset_presentation();
}

std::expected<void, StarException> ClientApplication::prepare_title_form_() {
    auto config = root_->configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (pendingMultiPlayerConnection_ &&
        std::holds_alternative<P2PNetworkingPeerId>(pendingMultiPlayerConnection_->server))
        return titleScreen_->go_to_multi_player_select_character(true);
    auto address = (*config)->get_path("title.multiPlayerAddress").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!address)
        return std::unexpected(std::move(address.error()));
    auto port = (*config)->get_path("title.multiPlayerPort").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!port)
        return std::unexpected(std::move(port.error()));
    if (pendingMultiPlayerConnection_) {
        auto const& pending = std::get<HostAddressWithPort>(pendingMultiPlayerConnection_->server);
        *address = Star::to_string(pending.address());
        *port = Star::to_string(pending.port());
    }
    if (auto updated = titleScreen_->set_multi_player_address(*address); !updated)
        return updated;
    if (auto updated = titleScreen_->set_multi_player_port(*port); !updated)
        return updated;
    auto account = (*config)->get_path("title.multiPlayerAccount").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!account)
        return std::unexpected(std::move(account.error()));
    if (auto updated = titleScreen_->set_multi_player_account(*account); !updated)
        return updated;
    auto legacy =
        (*config)->get_path("title.multiPlayerForceLegacy").and_then([](Json const& value) {
            return value.opt_bool();
        });
    if (!legacy)
        return std::unexpected(std::move(legacy.error()));
    if (auto updated = titleScreen_->set_multi_player_force_legacy(legacy->value_or(false));
        !updated)
        return updated;
    if (pendingMultiPlayerConnection_)
        return titleScreen_->go_to_multi_player_select_character(false);
    return {};
}

std::expected<void, StarException> ClientApplication::start_session_(MainAppState newState) {
    auto activated = activate_session_player_();
    if (!activated)
        return std::unexpected(std::move(activated.error()));
    if (!*activated)
        return {};
    // Keep this generation lease through connection and interface/Lua startup.
    auto assets = root_->assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto loading = (*assets)
                       ->json("/client.config:loadingCinematic")
                       .and_then([](Json j) { return j.to_string(); })
                       .and_then([&](String path) { return (*assets)->json(path); });
    if (auto loaded = cinematicOverlay_->load_optional(std::move(loading)); !loaded)
        return loaded;
    Json pendingIntro;
    if (!player_->log().intro_complete()) {
        auto intro = (*assets)->json("/client.config:introCinematic").and_then([](Json j) {
            return j.to_string();
        });
        if (intro)
            pendingIntro =
                Json(intro->replace_tags(StringMap<String>{{"species", player_->species()}}));
        else if (auto warned =
                     root_->logger().warn_exception("Skipping unavailable intro cinematic",
                                                    ExceptionDiagnostic(intro.error()));
                 !warned)
            return warned;
    }
    if (auto pending = player_->set_pending_cinematic(pendingIntro); !pending)
        return pending;
    auto connected =
        newState == MainAppState::MultiPlayer ? connect_multi_player_() : connect_single_player_();
    if (!connected)
        return std::unexpected(std::move(connected.error()));
    if (!*connected)
        return {};
    return prepare_session_interface_();
}

std::expected<bool, StarException> ClientApplication::activate_session_player_() {
    if (titleScreen_->currently_selected_player()) {
        player_ = titleScreen_->currently_selected_player();
    } else {
        if (auto uuid = playerStorage_->player_uuid_at(0)) {
            auto player = playerStorage_->load_player(*uuid);
            if (!player)
                return std::unexpected(std::move(player.error()));
            player_ = std::move(*player);
        }
        if (!player_)
            return set_error_("Error loading player!").transform([] { return false; });
    }
    player_->set_input(optional_ref(input_));
    mainMixer_->set_universe_client(universeClient_);
    if (auto activated = universeClient_->set_main_player(player_); !activated)
        return std::unexpected(std::move(activated.error()));
    auto activePlayer = universeClient_->main_player();
    if (player_ != activePlayer)
        player_->set_input(std::nullopt);
    player_ = std::move(activePlayer);
    player_->set_input(optional_ref(input_));
    cinematicOverlay_->set_player(player_);
    timeSinceJoin_ = static_cast<std::int64_t>(time::milliseconds_since_epoch()) / 1000;
    return true;
}

std::expected<bool, StarException> ClientApplication::connect_multi_player_() {
    auto pending = take_optional(pendingMultiPlayerConnection_);
    if (!pending)
        return std::unexpected(std::move(pending.error()));
    auto rejected = [&](String message) -> std::expected<bool, StarException> {
        // Reuse session cleanup, but do not re-enter Main or refill the user's form.
        auto oldState = std::exchange(state_, MainAppState::Title);
        auto restored = teardown_transition_(oldState, state_);
        if (!restored)
            return std::unexpected(std::move(restored.error()));
        auto displayed = titleScreen_->show_connection_error("address", message);
        if (!displayed)
            return std::unexpected(std::move(displayed.error()));
        return false;
    };
    std::unique_ptr<PacketSocket> packetSocket;
    auto opened = std::visit(
        [&]<typename Server>(Server const& server) -> std::expected<bool, StarException> {
            if constexpr (std::same_as<Server, HostAddressWithPort>) {
                auto socket = TcpSocket::connect_to(server).and_then([&](auto tcp) {
                    return TcpPacketSocket::open(root_->logger(), std::move(tcp));
                });
                if (!socket) {
                    if (auto logged =
                            logger().warn_exception(Star::format("Could not connect to {}", server),
                                                    ExceptionDiagnostic(socket.error()));
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    return rejected("Could not connect to server.");
                }
                packetSocket = std::move(*socket);
            } else if constexpr (std::same_as<Server, P2PNetworkingPeerId>) {
                if (auto service = app_controller()->p2p_networking_service()) {
                    auto peer = service->connect_to_peer(server);
                    if (!peer)
                        return rejected(Star::format("Cannot join peer: {}", peer.error().what()));
                    auto socket = P2PPacketSocket::open(root_->logger(), std::move(*peer));
                    if (!socket)
                        return rejected(
                            Star::format("Cannot open peer connection: {}", socket.error().what()));
                    packetSocket = std::move(*socket);
                } else {
                    return rejected("Peer networking service is unavailable.");
                }
            } else {
                static_assert(std::same_as<Server, void>, "Unhandled multiplayer transport");
            }
            return true;
        },
        pending->server);
    if (!opened)
        return opened;
    if (!*opened)
        return false;
    auto mismatch = root_->configuration()
                        .and_then([](auto config) { return config->get("allowAssetsMismatch"); })
                        .and_then([](Json json) { return json.to_bool(); });
    if (!mismatch)
        return std::unexpected(std::move(mismatch.error()));
    auto connected =
        universeClient_->connect(UniverseConnection(std::move(packetSocket)), *mismatch,
                                 pending->account, pending->password, pending->forceLegacy);
    if (!connected) {
        if (auto logged = logger().warn_exception("Multiplayer connection failed",
                                                  ExceptionDiagnostic(connected.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
        return rejected(Star::format("Join failed: {}", connected.error().what()));
    }
    if (*connected)
        return rejected(**connected);
    if (std::holds_alternative<HostAddressWithPort>(pending->server))
        currentRemoteJoin_ = std::get<HostAddressWithPort>(pending->server);
    else
        currentRemoteJoin_.reset();
    return true;
}

std::expected<bool, StarException> ClientApplication::connect_single_player_() {
    if (!universeServer_) {
        auto server = UniverseServer::create(*root_, root_->to_storage_path("universe"), true);
        if (!server)
            return set_error_("Unable to start local server", ExceptionDiagnostic(server.error()))
                .transform([] { return false; });
        universeServer_ = std::move(*server);
        auto started = universeServer_->start();
        if (!started)
            return set_error_("Unable to start local server", ExceptionDiagnostic(started.error()))
                .transform([] { return false; });
    }
    auto local = universeServer_->add_local_client();
    if (!local)
        return set_error_("Error connecting locally", ExceptionDiagnostic(local.error()))
            .transform([] { return false; });
    auto connected = universeClient_->connect(std::move(*local), "", "");
    if (!connected)
        return set_error_("Error connecting locally", ExceptionDiagnostic(connected.error()))
            .transform([] { return false; });
    if (*connected)
        return set_error_(Star::format("Error connecting locally: {}", **connected)).transform([] {
            return false;
        });
    return true;
}

std::expected<void, StarException> ClientApplication::prepare_session_interface_() {
    titleScreen_->stop_music();
    if (auto restarted = universeClient_->restart_lua(); !restarted)
        return restarted;
    auto createdInterface =
        MainInterface::create(*guiContext_, universeClient_, worldPainter_, cinematicOverlay_);
    if (!createdInterface)
        return std::unexpected(std::move(createdInterface.error()));
    mainInterface_ = std::move(*createdInterface);
    if (auto installed = install_lua_callbacks_("interface", lua_bindings::make_interface_callbacks(
                                                                 *mainInterface_));
        !installed)
        return installed;
    if (auto installed =
            install_lua_callbacks_("chat", lua_bindings::make_chat_callbacks(*mainInterface_,
                                                                             *universeClient_));
        !installed)
        return installed;
    if (auto installed =
            install_lua_callbacks_("celestial",
                                   lua_bindings::make_celestial_callbacks(*root_,
                                                                          *universeClient_));
        !installed)
        return installed;
    if (auto installed = install_lua_callbacks_("team", lua_bindings::make_team_client_callbacks(
                                                            *universeClient_->team_client()));
        !installed)
        return installed;
    if (auto installed =
            install_lua_callbacks_("world",
                                   lua_bindings::make_world_callbacks(*root_,
                                                                      *universeClient_
                                                                           ->world_client()));
        !installed)
        return installed;
    if (auto available = httpSession_->set_approval_available(true); !available)
        return available;
    if (auto started = universeClient_->start_lua_scripts(); !started)
        return started;
    mainMixer_->set_world_painter(optional_ref(worldPainter_));
    if (auto renderer = Application::renderer()) {
        if (auto initialized = worldPainter_->render_init(renderer); !initialized)
            return initialized;
        guiContext_->set_tile_drawer(worldPainter_->tile_drawer());
    }
    return {};
}

std::expected<void, StarException>
ClientApplication::recover_to_title_(std::expected<void, StarException> logged,
                                     std::expected<void, StarException> displayed) {
    // Always release live world/server resources, even if logging or the pane failed.
    auto reset = titleScreen_->reset_state();
    auto changed = change_state_(MainAppState::Title);
    std::optional<StarException> failure;
    for (auto const& reference :
         std::array{std::ref(logged), std::ref(displayed), std::ref(reset), std::ref(changed)}) {
        auto& result = reference.get();
        if (!result) {
            if (failure)
                failure = failure->with_context(
                    Star::format("Additional client recovery failure: {}",
                                 Star::output_exception(ExceptionDiagnostic(result.error()),
                                                        true)));
            else
                failure = std::move(result.error());
        }
    }
    if (failure)
        return std::unexpected(std::move(*failure));
    return {};
}

std::expected<void, StarException> ClientApplication::set_error_(String const& error) {
    auto logged = root_->logger().error("{}", error);
    auto displayed = errorScreen_->set_message(error);
    auto recovered = recover_to_title_(std::move(logged), std::move(displayed));
    if (!recovered)
        return std::unexpected(recovered.error().with_context(error.utf8()));
    return recovered;
}

std::expected<void, StarException>
ClientApplication::set_error_(String const& error, ExceptionDiagnostic const& diagnostic) {
    auto logged = root_->logger().error("{}\n{}", error, Star::output_exception(diagnostic, true));
    auto displayed = errorScreen_->set_message(
        Star::format("{}\n{}", error, Star::output_exception(diagnostic, false)));
    auto recovered = recover_to_title_(std::move(logged), std::move(displayed));
    if (!recovered)
        return std::unexpected(recovered.error().with_context(
            Star::format("{}\n{}", error, Star::output_exception(diagnostic, true))));
    return recovered;
}

std::expected<void, StarException> ClientApplication::load_mods_() {
    auto service = app_controller()->user_generated_content_service();
    auto include = root_->configuration()
                       .and_then([&](auto config) {
                           return config->get("includeUGC", root_->settings().includeUGC);
                       })
                       .and_then([](Json j) { return j.to_bool(); });
    if (!include)
        return std::unexpected(std::move(include.error()));
    if (!service || !*include)
        return {};
    StringList directories;
    if (auto logged = root_->logger().info("Checking for user generated content..."); !logged)
        return std::unexpected(std::move(logged.error()));
    for (auto& id : service->subscribed_content_ids()) {
        auto directory = service->content_download_directory(id);
        if (!directory) {
            if (auto logged =
                    root_->logger()
                        .warn("User generated content with id '{}' is not available: {}", id,
                              Star::output_exception(ExceptionDiagnostic(directory.error()), true));
                !logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        if (*directory) {
            if (auto logged = root_->logger().info("Loading mods from user generated content with "
                                                   "id '{}' from directory '{}'",
                                                   id, **directory);
                !logged)
                return std::unexpected(std::move(logged.error()));
            directories.push_back(**directory);
        } else {
            if (auto logged =
                    root_->logger().warn("User generated content with id '{}' is not available",
                                         id);
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    if (directories.empty())
        return root_->logger().info("No subscribed user generated content");
    if (auto loaded = root_->load_mods(directories, false); !loaded)
        return std::unexpected(std::move(loaded.error()));
    auto assets = root_->assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return {};
}

std::expected<void, StarException> ClientApplication::update_steam_flatpak_warning_(float) {
    if (errorScreen_->accepted())
        return change_state_(MainAppState::Mods);
    return {};
}

std::expected<void, StarException> ClientApplication::update_mods_(float dt) {
    cinematicOverlay_->update(dt);
    auto service = app_controller()->user_generated_content_service();
    auto config = root_->configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto include = (*config)->get("includeUGC", root_->settings().includeUGC).and_then([](Json j) {
        return j.to_bool();
    });
    if (!include)
        return std::unexpected(std::move(include.error()));
    if (!service || !*include)
        return change_state_(MainAppState::Splash);
    if (!loggedUgcCheck_) {
        if (auto logged = root_->logger().info("Checking for user generated content updates...");
            !logged)
            return std::unexpected(std::move(logged.error()));
        loggedUgcCheck_ = true;
    }
    auto download = service->trigger_content_download();
    if (download && *download == UserGeneratedContentService::UGCState::NoDownload)
        return change_state_(MainAppState::Splash);
    if (download)
        download = service->trigger_content_download();
    if (download && *download != UserGeneratedContentService::UGCState::Finished)
        return {};
    const bool downloadFailed = !download;
    if (downloadFailed) {
        // Preserve installed/local-mod recovery without retrying or calling a failed download successful.
        if (auto logged =
                root_->logger().warn("Could not update subscribed user generated content; loading "
                                     "available installed content: {}",
                                     Star::output_exception(ExceptionDiagnostic(download.error()),
                                                            true));
            !logged)
            return std::unexpected(std::move(logged.error()));
    }
    if (auto logged =
            root_->logger().info("{}", downloadFailed
                                           ? "Loading available installed user generated content..."
                                           : "Loading updated user generated content...");
        !logged)
        return std::unexpected(std::move(logged.error()));
    StringList directories;
    for (auto& id : service->subscribed_content_ids()) {
        auto directory = service->content_download_directory(id);
        if (!directory) {
            if (auto logged =
                    root_->logger()
                        .warn("User generated content with id '{}' is not available: {}", id,
                              Star::output_exception(ExceptionDiagnostic(directory.error()), true));
                !logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        if (*directory) {
            if (auto logged = root_->logger().info("Loading mods from user generated content with "
                                                   "id '{}' from directory '{}'",
                                                   id, **directory);
                !logged)
                return std::unexpected(std::move(logged.error()));
            directories.push_back(**directory);
        } else {
            if (auto logged =
                    root_->logger().warn("User generated content with id '{}' is not available",
                                         id);
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    if (directories.empty()) {
        if (auto changed = change_state_(MainAppState::Splash); !changed)
            return std::unexpected(std::move(changed.error()));
    } else {
        if (auto logged =
                root_->logger()
                    .info("{}",
                          downloadFailed
                              ? "Reloading to include available installed user generated content"
                              : "Reloading to include updated user generated content");
            !logged)
            return std::unexpected(std::move(logged.error()));
        if (auto loaded = root_->load_mods(directories); !loaded)
            return std::unexpected(std::move(loaded.error()));
        // Reload replaces Configuration; write the warning acknowledgement to the new owner.
        config = root_->configuration();
        if (!config)
            return std::unexpected(std::move(config.error()));
    }
    auto assets = root_->assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto shown = (*config)->get("modsWarningShown").and_then([](Json j) { return j.opt_bool(); });
    if (!shown)
        return std::unexpected(std::move(shown.error()));
    if (shown->value_or(false))
        return change_state_(MainAppState::Splash);
    if (auto saved = (*config)->set("modsWarningShown", true); !saved)
        return std::unexpected(std::move(saved.error()));
    auto message = (*assets)->json("/interface.config:modsWarningMessage").and_then([](Json j) {
        return j.to_string();
    });
    if (!message)
        return std::unexpected(std::move(message.error()));
    if (auto displayed = errorScreen_->set_message(*message); !displayed)
        return std::unexpected(std::move(displayed.error()));
    return change_state_(MainAppState::ModsWarning);
}

std::expected<void, StarException> ClientApplication::update_mods_warning_(float) {
    if (errorScreen_->accepted())
        return change_state_(MainAppState::Splash);
    return {};
}

std::expected<void, StarException> ClientApplication::update_splash_(float dt) {
    cinematicOverlay_->update(dt);
    if (!rootLoader_.is_running() &&
        (cinematicOverlay_->completable() || cinematicOverlay_->completed()))
        return change_state_(MainAppState::Title);
    return {};
}

std::expected<void, StarException> ClientApplication::update_error_(float) {
    if (errorScreen_->accepted())
        return change_state_(MainAppState::Title);
    return {};
}

std::expected<void, StarException> ClientApplication::update_title_(float dt) {
    cinematicOverlay_->update(dt);

    if (auto updated = titleScreen_->update(dt); !updated)
        return std::unexpected(std::move(updated.error()));
    if (auto mixed = mainMixer_->update(dt); !mixed)
        return std::unexpected(std::move(mixed.error()));
    mainMixer_->set_speed(root_->timing().time_scale());

    auto& app = app_controller();
    auto active = titleScreen_->text_input_active();
    if (!active)
        return std::unexpected(std::move(active.error()));
    bool inputActive = *active;
    input_->set_text_input_active(inputActive);
    if (inputActive) {
        auto widget = titleScreen_->pane_manager().keyboard_captured_widget();
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        auto area = (*widget)->keyboard_capture_area();
        if (!area)
            return std::unexpected(std::move(area.error()));
        app->set_text_area(*area);
    } else {
        app->set_text_area();
    }
    app->set_accepting_text_input(inputActive);

    auto p2pNetworkingService = app->p2p_networking_service();
    if (p2pNetworkingService) {
        auto getStateString = [](TitleState state) -> std::string_view {
            switch (state) {
                case TitleState::Main:
                    return "In Main Menu";
                case TitleState::Options:
                    return "In Options";
                case TitleState::Mods:
                    return "In Mods";
                case TitleState::SinglePlayerSelectCharacter:
                    return "Selecting a character for singleplayer";
                case TitleState::SinglePlayerCreateCharacter:
                    return "Creating a character for singleplayer";
                case TitleState::MultiPlayerSelectCharacter:
                    return "Selecting a character for multiplayer";
                case TitleState::MultiPlayerCreateCharacter:
                    return "Creating a character for multiplayer";
                case TitleState::MultiPlayerConnect:
                    return "Awaiting multiplayer connection info";
                case TitleState::StartSinglePlayer:
                    return "Loading Singleplayer";
                case TitleState::StartMultiPlayer:
                    return "Connecting to Multiplayer";
                default:
                    return "";
            }
        };

        if (auto activity =
                p2pNetworkingService->set_activity_data("Not In Game",
                                                        getStateString(
                                                            titleScreen_->current_state()),
                                                        0, {});
            !activity)
            return std::unexpected(std::move(activity.error()));
    }

    if (titleScreen_->current_state() == TitleState::StartSinglePlayer) {
        return change_state_(MainAppState::SinglePlayer);

    } else if (titleScreen_->current_state() == TitleState::StartMultiPlayer) {
        if (!pendingMultiPlayerConnection_ ||
            std::holds_alternative<HostAddressWithPort>(pendingMultiPlayerConnection_->server)) {
            auto hostText = titleScreen_->multi_player_address().trim();
            if (!hostText)
                return std::unexpected(std::move(hostText.error()));
            auto portText = titleScreen_->multi_player_port().trim();
            if (!portText)
                return std::unexpected(std::move(portText.error()));
            auto config = root_->configuration();
            if (!config)
                return std::unexpected(std::move(config.error()));
            if (portText->empty()) {
                auto configured = (*config)->get("gameServerPort");
                if (!configured)
                    return std::unexpected(std::move(configured.error()));
                auto defaultPort = configured->to_uint();
                if (!defaultPort)
                    return titleScreen_
                        ->show_connection_error("port", "Default port is invalid. Enter a port.");
                *portText = Star::to_string(*defaultPort);
            }
            auto port = HostAddressWithPort::parse_port(portText->utf8());
            if (!port) {
                if (auto warned = root_->logger().warn("Invalid multiplayer port: {}", *portText);
                    !warned)
                    return warned;
                return titleScreen_
                    ->show_connection_error("port", "Port must be a number from 0 to 65535.");
            }
            auto address = HostAddressWithPort::lookup(*hostText, *port);
            if (!address) {
                if (auto warned =
                        root_->logger().warn_exception("Could not resolve server address",
                                                       ExceptionDiagnostic(address.error()));
                    !warned)
                    return warned;
                return titleScreen_->show_connection_error("address",
                                                           "Could not resolve server address.");
            }
            pendingMultiPlayerConnection_ =
                PendingMultiPlayerConnection{.server = *address,
                                             .account = titleScreen_->multi_player_account(),
                                             .password = titleScreen_->multi_player_password(),
                                             .forceLegacy =
                                                 titleScreen_->multi_player_force_legacy()};
            if (auto saved = (*config)->set_path("title.multiPlayerAddress",
                                                 titleScreen_->multi_player_address());
                !saved)
                return std::unexpected(std::move(saved.error()));
            if (auto saved =
                    (*config)->set_path("title.multiPlayerPort", titleScreen_->multi_player_port());
                !saved)
                return std::unexpected(std::move(saved.error()));
            if (auto saved = (*config)->set_path("title.multiPlayerAccount",
                                                 titleScreen_->multi_player_account());
                !saved)
                return std::unexpected(std::move(saved.error()));
            if (auto saved = (*config)->set_path("title.multiPlayerForceLegacy",
                                                 titleScreen_->multi_player_force_legacy());
                !saved)
                return std::unexpected(std::move(saved.error()));
        }
        return change_state_(MainAppState::MultiPlayer);
    } else if (titleScreen_->current_state() == TitleState::Quit) {
        return change_state_(MainAppState::Quit);
    }
    return {};
}

std::expected<void, StarException> ClientApplication::update_running_(float dt) {
    auto& app = app_controller();
    auto worldClient = universeClient_->world_client();
    auto p2pNetworkingService = app->p2p_networking_service();
    auto configResult = root_->configuration();
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = *configResult;
    // Join permissions are opt-in: only the literal boolean true grants access.
    auto settings = config->current_configuration().object_ptr();
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    bool clientIPJoinable = (*settings)->value("clientIPJoinable") == Json(true);
    bool clientP2PJoinable = (*settings)->value("clientP2PJoinable") == Json(true);
    std::optional<std::pair<std::uint16_t, std::uint16_t>> party =
        std::make_pair(universeClient_->players(), universeClient_->max_players());

    if (state_ == MainAppState::MultiPlayer) {
        if (p2pNetworkingService) {
            p2pNetworkingService->set_accepting_p2_p_connections(false);
            auto join = clientP2PJoinable && currentRemoteJoin_
                            ? p2pNetworkingService->set_join_remote(*currentRemoteJoin_)
                            : p2pNetworkingService->set_join_unavailable();
            if (!join)
                return std::unexpected(std::move(join.error()));
        }
    } else {
        universeServer_->set_listening_tcp(clientIPJoinable);
        if (p2pNetworkingService) {
            p2pNetworkingService->set_accepting_p2_p_connections(clientP2PJoinable);
            if (clientP2PJoinable) {
                if (auto join =
                        p2pNetworkingService->set_join_local(universeServer_->max_clients());
                    !join)
                    return std::unexpected(std::move(join.error()));
            } else {
                if (auto join = p2pNetworkingService->set_join_unavailable(); !join)
                    return std::unexpected(std::move(join.error()));
                party = {};
            }
        }
    }

    if (p2pNetworkingService) {
        auto getActivityDetail = [&](String const& tag) -> std::expected<String, StarException> {
            if (tag == "playerName")
                return player_->name().transform(
                    [](String name) { return text::strip_escape_codes(name); });
            if (tag == "playerHealth")
                return Star::to_string(player_->health());
            if (tag == "playerMaxHealth")
                return player_->max_health().transform(
                    [](float value) { return Star::to_string(value); });
            if (tag == "playerEnergy")
                return player_->energy().transform(
                    [](float value) { return Star::to_string(value); });
            if (tag == "playerMaxEnergy")
                return player_->max_energy().transform(
                    [](float value) { return Star::to_string(value); });
            if (tag == "playerBreath")
                return Star::to_string(player_->breath());
            if (tag == "playerMaxBreath")
                return player_->max_breath().transform(
                    [](float value) { return Star::to_string(value); });
            if (tag == "playerXPos")
                return Star::to_string(std::round(player_->position().x()));
            if (tag == "playerYPos")
                return Star::to_string(std::round(player_->position().y()));
            if (tag == "worldName") {
                if (std::holds_alternative<ClientShipWorldId>(
                        universeClient_->client_context()->player_world_id()))
                    return "Player Ship";
                auto worldTemplate = worldClient ? worldClient->current_template() : nullptr;
                if (!worldTemplate)
                    return "Nowhere";
                auto worldName = worldTemplate->world_name();
                if (worldName.empty())
                    return "In World";
                return text::strip_escape_codes(worldName);
            }
            return "";
        };

        // The immutable Discord object changes independently of the rest of the
        // configuration. Validate all tags before invoking any player queries.
        auto discord = config->get("discord");
        if (!discord)
            return std::unexpected(std::move(discord.error()));
        auto object = discord->is_type(Json::Type::Object) ? *discord->object_ptr() : nullptr;
        if (!observedActivityDetails_ || observedDiscord_ != object) {
            auto value = object ? object->value("activityDetails") : Json();
            if (!observedActivityDetails_ || value != *observedActivityDetails_) {
                activityDetails_ = std::monostate{};
                if (value.is_type(Json::Type::String))
                    activityDetails_ = *value.string_ptr();
                else if (value.is_type(Json::Type::Array)) {
                    if (auto tags = json_to_string_list(value))
                        activityDetails_ = std::move(*tags);
                }
                if (std::holds_alternative<std::monostate>(activityDetails_)) {
                    if (auto logged = logger().warn("Ignoring discord.activityDetails: expected a "
                                                    "string or an array of strings");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                }
                observedActivityDetails_ = std::move(value);
            }
            observedDiscord_ = std::move(object);
        }

        String finalDetails;
        if (auto tags = std::get_if<StringList>(&activityDetails_)) {
            bool first = true;
            for (auto const& tag : *tags) {
                auto text = getActivityDetail(tag);
                if (!text)
                    return std::unexpected(std::move(text.error()));
                if (!first)
                    finalDetails.append("\n");
                first = false;
                finalDetails.append(*text);
            }
        } else if (auto text = std::get_if<std::shared_ptr<String const>>(&activityDetails_)) {
            auto details = (*text)->lookup_tags(getActivityDetail);
            if (!details)
                return std::unexpected(std::move(details.error()));
            finalDetails = std::move(*details);
        }
        if (auto activity = p2pNetworkingService->set_activity_data("In Game", finalDetails.utf8(),
                                                                    timeSinceJoin_, party);
            !activity)
            return std::unexpected(std::move(activity.error()));
    }

    auto focused = mainInterface_->input_focus();
    if (!focused)
        return std::unexpected(std::move(focused.error()));
    if (!*focused && !cinematicOverlay_->suppress_input()) {
        // Events and bindings are stable during this gameplay-input interval.
        // Resolve each event once, after UI focus/consumption and any rebinding,
        // and discard both snapshots before the next input/update dispatch.
        auto resolveActions = [&](List<KeyDownEvent> const& events) {
            std::bitset<std::to_underlying(InterfaceAction::Count)> actions;
            for (auto const& event : events) {
                for (auto action : guiContext_->actions(event))
                    actions[std::to_underlying(action)] = true;
            }
            return actions;
        };
        auto heldActions = resolveActions(heldKeyEvents_);
        auto edgeActions = resolveActions(edgeKeyEvents_);
        auto isActionTaken = [&](InterfaceAction action) {
            return heldActions[std::to_underlying(action)];
        };
        auto isActionTakenEdge = [&](InterfaceAction action) {
            return edgeActions[std::to_underlying(action)];
        };

        player_->set_shifting(isActionTaken(InterfaceAction::PlayerShifting));

        if (isActionTaken(InterfaceAction::PlayerRight))
            player_->move_right();
        if (isActionTaken(InterfaceAction::PlayerLeft))
            player_->move_left();
        if (isActionTaken(InterfaceAction::PlayerUp))
            player_->move_up();
        if (isActionTaken(InterfaceAction::PlayerDown))
            player_->move_down();
        if (isActionTaken(InterfaceAction::PlayerJump))
            player_->jump();

        if (isActionTaken(InterfaceAction::PlayerTechAction1)) {
            if (auto special = player_->special(1); !special)
                return std::unexpected(std::move(special.error()));
        }
        if (isActionTaken(InterfaceAction::PlayerTechAction2)) {
            if (auto special = player_->special(2); !special)
                return std::unexpected(std::move(special.error()));
        }
        if (isActionTaken(InterfaceAction::PlayerTechAction3)) {
            if (auto special = player_->special(3); !special)
                return std::unexpected(std::move(special.error()));
        }

        if (isActionTakenEdge(InterfaceAction::PlayerInteract))
            player_->begin_trigger();
        else if (!isActionTaken(InterfaceAction::PlayerInteract))
            player_->end_trigger();

        if (isActionTakenEdge(InterfaceAction::PlayerDropItem)) {
            if (auto dropped = player_->drop_item(); !dropped)
                return std::unexpected(std::move(dropped.error()));
        }

        if (isActionTakenEdge(InterfaceAction::EmoteBlabbering))
            player_->add_emote(HumanoidEmote::Blabbering);
        if (isActionTakenEdge(InterfaceAction::EmoteShouting))
            player_->add_emote(HumanoidEmote::Shouting);
        if (isActionTakenEdge(InterfaceAction::EmoteHappy))
            player_->add_emote(HumanoidEmote::Happy);
        if (isActionTakenEdge(InterfaceAction::EmoteSad))
            player_->add_emote(HumanoidEmote::Sad);
        if (isActionTakenEdge(InterfaceAction::EmoteNeutral))
            player_->add_emote(HumanoidEmote::Neutral);
        if (isActionTakenEdge(InterfaceAction::EmoteLaugh))
            player_->add_emote(HumanoidEmote::Laugh);
        if (isActionTakenEdge(InterfaceAction::EmoteAnnoyed))
            player_->add_emote(HumanoidEmote::Annoyed);
        if (isActionTakenEdge(InterfaceAction::EmoteOh))
            player_->add_emote(HumanoidEmote::Oh);
        if (isActionTakenEdge(InterfaceAction::EmoteOooh))
            player_->add_emote(HumanoidEmote::Oooh);
        if (isActionTakenEdge(InterfaceAction::EmoteBlink))
            player_->add_emote(HumanoidEmote::Blink);
        if (isActionTakenEdge(InterfaceAction::EmoteWink))
            player_->add_emote(HumanoidEmote::Wink);
        if (isActionTakenEdge(InterfaceAction::EmoteEat))
            player_->add_emote(HumanoidEmote::Eat);
        if (isActionTakenEdge(InterfaceAction::EmoteSleep))
            player_->add_emote(HumanoidEmote::Sleep);

        if (int newZoomDirection = static_cast<int>(input_->bind_held("opensb", "zoomIn")) -
                                   static_cast<int>(input_->bind_held("opensb", "zoomOut")))
            cameraZoomDirection_ = newZoomDirection;
    }
    if (cameraZoomDirection_ != 0) {
        const float threshold = 0.01f;
        bool goingIn = cameraZoomDirection_ == 1;
        float curZoom = guiContext_->render_preferences().zoomLevel,
              newZoom =
                  std::max(1.f, curZoom *
                                    std::powf(1.f + static_cast<float>(cameraZoomDirection_) * 0.5f,
                                              std::min(1.f, dt * 5.f))),
              intZoom = std::max(1.f, (goingIn ? std::floor(curZoom) : std::ceil(curZoom)) +
                                          cameraZoomDirection_);
        bool pastInt = goingIn ? newZoom + threshold > intZoom : newZoom - threshold < intZoom;
        if (pastInt) {
            float intNewZoom = goingIn ? std::ceil(newZoom) : std::floor(newZoom);
            newZoom = std::lerp(intZoom, intNewZoom,
                                std::clamp(std::abs(intZoom - newZoom) - 1.f, 0.f, 1.f));
            cameraZoomDirection_ = 0;
        }
        newZoom = std::min(1000000.f, newZoom);
        if (auto saved = config->set("zoomLevel", newZoom); !saved)
            return std::unexpected(std::move(saved.error()));
        guiContext_->render_preferences().zoomLevel = newZoom;
    }

    if (controllerInput_ && controllerLeftStick_.magnitude_squared() > 0.01f)
        player_->set_move_vector(controllerLeftStick_);
    else
        player_->set_move_vector(Vec2F());

    voice_->set_input(input_->bind_held("opensb", "pushToTalk"));
    DataStreamBuffer voiceData;
    voiceData.set_byte_order(ByteOrder::LittleEndian);
    auto voice = voice_->send(voiceData, 5000);
    if (!voice)
        return std::unexpected(std::move(voice.error()));
    bool needstoSendVoice = *voice;

    auto checkDisconnection = [app = std::ref(*this)]() -> std::expected<bool, StarException> {
        if (!app.get().universeClient_->is_connected()) {
            app.get().cinematicOverlay_->stop();
            String errMessage;
            if (auto disconnectReason = app.get().universeClient_->disconnect_reason())
                errMessage = Star::
                    format("You were disconnected from the server for the following reason:\n{}",
                           *disconnectReason);
            else
                errMessage = "Client-server connection no longer valid!";
            if (auto displayed = app.get().set_error_(errMessage); !displayed)
                return std::unexpected(std::move(displayed.error()));
            if (auto changed = app.get().change_state_(MainAppState::Title); !changed)
                return std::unexpected(std::move(changed.error()));
            return true;
        }

        return false;
    };

    auto disconnected = checkDisconnection();
    if (!disconnected)
        return std::unexpected(std::move(disconnected.error()));
    if (*disconnected)
        return {};
    if (auto updated = mainInterface_->pre_update(dt); !updated)
        return std::unexpected(std::move(updated.error()));
    if (auto updated = universeClient_->update(dt); !updated)
        return std::unexpected(std::move(updated.error()));
    disconnected = checkDisconnection();
    if (!disconnected)
        return std::unexpected(std::move(disconnected.error()));
    if (*disconnected)
        return {};

    if (worldClient) {
        worldPainter_->update(dt);
        auto& broadcastCallback = worldClient->broadcast_callback();
        if (!broadcastCallback) {
            broadcastCallback = [&](std::shared_ptr<Player> player,
                                    StringView broadcast) -> std::expected<bool, StarException> {
                auto view = broadcast.utf8();
                if (view.rfind(VOICE_BROADCAST_PREFIX.utf8(), 0) != npos) {
                    auto entityId = player->entity_id();
                    auto owner = connection_for_entity(entityId);
                    if (!owner)
                        return false;
                    auto speaker = voice_->speaker(*owner);
                    if (!speaker)
                        return std::unexpected(std::move(speaker.error()));
                    (*speaker)->entityId = entityId;
                    auto name = player->name();
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    (*speaker)->name = std::move(*name);
                    auto mouth = player->mouth_position();
                    if (!mouth)
                        return std::unexpected(std::move(mouth.error()));
                    (*speaker)->position = *mouth;
                    auto received =
                        voice_->receive(*speaker, view.substr(VOICE_BROADCAST_PREFIX.utf8_size()));
                    if (!received)
                        return std::unexpected(std::move(received.error()));
                }
                return true;
            };
        }

        if (worldClient->in_world()) {
            if (needstoSendVoice) {
                auto signature = root_->identity().sign(voiceData.span());
                std::string broadcast("data\0voice\0", sizeof("data\0voice\0") - 1);
                broadcast.reserve((sizeof("data\0voice\0") - 1) + signature.size() +
                                  voiceData.size());
                broadcast.append(signature.begin(), signature.end());
                auto voiceBytes = voiceData.span();
                broadcast.append(voiceBytes.begin(), voiceBytes.end());
                worldClient->send_secret_broadcast(broadcast, true,
                                                   false);  // Packet queueing is nonfallible.
            }
            if (auto mainPlayer = universeClient_->main_player()) {
                auto localSpeaker = voice_->local_speaker();
                localSpeaker->position = mainPlayer->position();
                localSpeaker->entityId = mainPlayer->entity_id();
                auto name = mainPlayer->name();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                localSpeaker->name = std::move(*name);
            }
            voice_->set_local_speaker(worldClient->connection());
        }
        worldClient->set_interactive_highlight_mode(
            is_held_action_taken_(InterfaceAction::ShowLabels));
    }
    if (auto camera = update_camera_(dt); !camera)
        return std::unexpected(std::move(camera.error()));

    cinematicOverlay_->update(dt);
    if (auto updated = mainInterface_->update(dt); !updated)
        return std::unexpected(std::move(updated.error()));
    if (auto mixed =
            mainMixer_->update(dt, cinematicOverlay_->mute_sfx(), cinematicOverlay_->mute_music());
        !mixed)
        return std::unexpected(std::move(mixed.error()));
    mainMixer_->set_speed(root_->timing().time_scale());

    auto active = mainInterface_->text_input_active();
    if (!active)
        return std::unexpected(std::move(active.error()));
    bool inputActive = *active;
    input_->set_text_input_active(inputActive);
    if (inputActive) {
        auto widget = mainInterface_->pane_manager().keyboard_captured_widget();
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        auto area = (*widget)->keyboard_capture_area();
        if (!area)
            return std::unexpected(std::move(area.error()));
        app->set_text_area(*area);
    } else {
        app->set_text_area();
    }
    app->set_accepting_text_input(inputActive);

    auto interactions = player_->pull_interact_actions();
    if (!interactions)
        return std::unexpected(std::move(interactions.error()));
    for (auto& interactAction : *interactions) {
        if (auto handled = mainInterface_->handle_interact_action(std::move(interactAction));
            !handled)
            return std::unexpected(std::move(handled.error()));
    }

    if (universeServer_) {
        if (auto p2pNetworkingService = app->p2p_networking_service()) {
            for (auto& p2pClient : p2pNetworkingService->accept_p2_p_connections()) {
                auto socket = P2PPacketSocket::open(root_->logger(), std::move(p2pClient));
                if (!socket)
                    return std::unexpected(std::move(socket.error()));
                if (auto added =
                        universeServer_->add_client(UniverseConnection(std::move(*socket)));
                    !added)
                    return std::unexpected(std::move(added.error()));
            }
        }

        auto paused = mainInterface_->pause_requested();
        if (!paused)
            return std::unexpected(std::move(paused.error()));
        if (auto pause = universeServer_->set_pause(*paused); !pause)
            return std::unexpected(std::move(pause.error()));
    }

    auto aimResult = player_->aim_position();
    if (!aimResult)
        return std::unexpected(std::move(aimResult.error()));
    Vec2F aimPosition = *aimResult;
    float fps = app->render_fps();
    root_->log_map().set("client_render_rate", Star::format("{:4.2f} FPS ({:4.2f}ms)", fps,
                                                            (1.0f / app->render_fps()) * 1000.0f));
    root_->log_map().set("client_update_rate", Star::format("{:4.2f}Hz", app->update_rate()));
    if (mainInterface_->is_debug_displayed()) {
        auto const& frame = frame_timings();
        root_->log_map().set("client_frame_previous",
                             Star::format("{}us; events={}us; updates={}us/{}; throttle={}us",
                                          frame.total, frame.events, frame.updates,
                                          frame.updateCount, frame.throttle));
        root_->log_map()
            .set("client_frame_submission",
                 Star::format("render={}us; finish={}us; ImGui={}us; present={}us (CPU, not GPU)",
                              frame.render, frame.finish, frame.gui, frame.present));
    }
    root_->log_map().set("player_pos",
                         Star::format("[ ^#f45;{:4.2f}^reset;, ^#49f;{:4.2f}^reset; ]",
                                      player_->position()[0], player_->position()[1]));
    root_->log_map().set("player_vel",
                         Star::format("[ ^#f45;{:4.2f}^reset;, ^#49f;{:4.2f}^reset; ]",
                                      player_->velocity()[0], player_->velocity()[1]));
    root_->log_map().set("player_aim",
                         Star::format("[ ^#f45;{:4.2f}^reset;, ^#49f;{:4.2f}^reset; ]",
                                      aimPosition[0], aimPosition[1]));
    if (auto world = universeClient_->world_client()) {
        auto aim = Vec2I::floor(aimPosition);
        root_->log_map().set("tile_liquid_level", Star::to_string(world->liquid_level(aim).level));
        root_->log_map().set("tile_dungeon_id",
                             world->is_tile_protected(aim)
                                 ? Star::format("^red;{}", world->dungeon_id(aim))
                                 : Star::to_string(world->dungeon_id(aim)));
    }

    if (mainInterface_->current_state() == MainInterface::ReturnToTitle)
        return change_state_(MainAppState::Title);
    return {};
}

bool ClientApplication::is_held_action_taken_(InterfaceAction action) const {
    // Labels and camera controls are queried outside the gameplay-focus interval.
    for (auto const& keyEvent : heldKeyEvents_) {
        if (guiContext_->actions(keyEvent).contains(action))
            return true;
    }
    return false;
}

std::expected<void, StarException> ClientApplication::update_camera_(float dt) {
    if (!universeClient_->world_client())
        return {};

    WorldCamera& camera = worldPainter_->camera();
    camera.begin_update(Application::renderer()->screen_size());
    camera.set_target_pixel_ratio(guiContext_->render_preferences().zoomLevel);
    camera.update(dt);

    if (mainInterface_->fixed_camera() || dt <= 0.0f) {
        universeClient_->world_client()->set_client_window(camera.world_tile_rect());
        return {};
    }

    const float triggerRadius = 100.0f;
    const float deadzone = 0.1f;
    const float panFactor = 1.5f;
    float cameraSpeedFactor = 30.0f / guiContext_->render_preferences().cameraSpeedFactor;
    cameraSpeedFactor /= (dt * 60.f);

    auto cameraPosition = player_->camera_position();
    if (!cameraPosition)
        return std::unexpected(std::move(cameraPosition.error()));
    auto const baseCamera = *cameraPosition;

    // Camera focus can ask an entity for its position. Read the current world
    // only after that call, so its reentrant work cannot stale this snapshot.
    auto world = universeClient_->world_client();
    if (!world)
        return {};
    auto const geometry = world->geometry();

    if (is_held_action_taken_(InterfaceAction::CameraShift)) {
        snapBackCameraOffset_ = false;
        cameraOffsetDownTime_ += dt;
        Vec2F aim = geometry.diff(mainInterface_->cursor_world_position(), baseCamera);

        float magnitude = aim.magnitude() / (triggerRadius / camera.pixel_ratio());
        if (magnitude > deadzone) {
            float cameraXOffset = aim.x() / magnitude;
            float cameraYOffset = aim.y() / magnitude;
            magnitude = (magnitude - deadzone) / (1.0 - deadzone);
            if (magnitude > 1)
                magnitude = 1;
            cameraXOffset *= magnitude * 0.5f * camera.pixel_ratio() * panFactor;
            cameraYOffset *= magnitude * 0.5f * camera.pixel_ratio() * panFactor;
            cameraXOffset_ =
                (cameraXOffset_ * (cameraSpeedFactor - 1.0) + cameraXOffset) / cameraSpeedFactor;
            cameraYOffset_ =
                (cameraYOffset_ * (cameraSpeedFactor - 1.0) + cameraYOffset) / cameraSpeedFactor;
        }
    } else {
        if (cameraOffsetDownTime_ > 0.0f && cameraOffsetDownTime_ < 0.333333f)
            snapBackCameraOffset_ = true;
        if (snapBackCameraOffset_) {
            cameraXOffset_ = (cameraXOffset_ * (cameraSpeedFactor - 1.0)) / cameraSpeedFactor;
            cameraYOffset_ = (cameraYOffset_ * (cameraSpeedFactor - 1.0)) / cameraSpeedFactor;
        }
        cameraOffsetDownTime_ = 0.f;
    }

    auto smoothing = camera_smoothing_settings_();
    if (!smoothing)
        return std::unexpected(std::move(smoothing.error()));

    auto newCameraPosition = baseCamera;
    auto cameraDelta = geometry.diff(cameraPositionSmoother_, baseCamera);
    auto distance = cameraDelta.magnitude();
    if (distance > smoothing->radius) {
        if (distance != 0.0f)
            cameraDelta = cameraDelta / distance;
        cameraPositionSmoother_ = baseCamera + cameraDelta * smoothing->radius;
        cameraSmoothDelta_ = {};
        // The clamped position has been rounded to world coordinates. Reapply
        // the wrapped difference rather than using the nominal radius.
        cameraDelta = geometry.diff(cameraPositionSmoother_, baseCamera);
        distance = cameraDelta.magnitude();
    }
    if (distance > smoothing->deadzone)
        newCameraPosition =
            baseCamera + cameraDelta * (smoothing->factor - 1.0) / smoothing->factor;
    cameraPositionSmoother_ = newCameraPosition;

    newCameraPosition.set_x(newCameraPosition.x() + cameraXOffset_ / camera.pixel_ratio());
    newCameraPosition.set_y(newCameraPosition.y() + cameraYOffset_ / camera.pixel_ratio());

    auto smoothDelta = newCameraPosition - baseCamera;

    worldPainter_->set_camera_position(geometry,
                                       baseCamera + (smoothDelta + cameraSmoothDelta_) * 0.5f);
    cameraSmoothDelta_ = smoothDelta;

    world->set_client_window(camera.world_tile_rect());
    return {};
}

std::expected<ClientApplication::CameraSmoothingSettings, StarException>
ClientApplication::camera_smoothing_settings_() {
    auto loaded = root_->assets();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto const& assets = *loaded;
    auto epoch = assets->reload_epoch();
    // Asset identity and epoch cover replacement and hot reload. Do not pin the
    // document: explicit cache clearing and normal expiry can evict it when
    // otherwise unowned, which must also invalidate the parsed settings.
    if (cameraSmoothingCache_ && cameraSmoothingCache_->epoch == epoch &&
        !cameraSmoothingCache_->assets.owner_before(assets) &&
        !assets.owner_before(cameraSmoothingCache_->assets) &&
        !cameraSmoothingCache_->document.expired())
        return cameraSmoothingCache_->settings;

    static String const path = "/interface.config";
    auto config = assets->json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto readSetting = [&](String const& key) -> std::expected<float, StarException> {
        auto value = config->get_float(key);
        if (!value)
            return std::unexpected(assets->with_asset_context(std::move(value.error()), path,
                                                              Star::format("Reading '{}'", key)));
        return value;
    };
    auto radius = readSetting("cameraSmoothRadius");
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    auto factor = readSetting("cameraSmoothFactor");
    if (!factor)
        return std::unexpected(std::move(factor.error()));
    auto deadzone = readSetting("cameraSmoothDeadzone");
    if (!deadzone)
        return std::unexpected(std::move(deadzone.error()));
    auto document = config->object_ptr();
    if (!document)
        return std::unexpected(std::move(document.error()));

    CameraSmoothingSettings settings{*radius, *factor, *deadzone};
    cameraSmoothingCache_.emplace(assets, *document, epoch, settings);
    return settings;
}

}  // namespace Star

#if defined STAR_SYSTEM_WINDOWS

int __stdcall WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    auto reportStartupFailure = [](Star::String const& diagnostic) {
        Star::EmergencyLog::log(Star::LogLevel::Error, diagnostic.utf8());
        auto text = diagnostic.to_wstring();
        if (text) {
            MessageBoxW(nullptr, text->c_str(), L"Asterbound startup error", MB_OK | MB_ICONERROR);
            return;
        }
        Star::EmergencyLog::error("Could not convert startup diagnostic to UTF-16: {}",
                                  Star::output_exception(Star::ExceptionDiagnostic(text.error()),
                                                         true));
        // Preserve the actual diagnostic even when its bytes are not valid UTF-8.
        std::wstring escaped = L"Startup failed. Diagnostic bytes (non-ASCII bytes escaped):\n";
        constexpr wchar_t DIGITS[] = L"0123456789ABCDEF";
        for (unsigned char byte : diagnostic.utf8()) {
            if ((byte >= 0x20 && byte < 0x7f) || byte == '\n' || byte == '\r' || byte == '\t') {
                escaped.push_back(static_cast<wchar_t>(byte));
            } else {
                escaped.append(L"\\x");
                escaped.push_back(DIGITS[byte >> 4]);
                escaped.push_back(DIGITS[byte & 0xf]);
            }
        }
        MessageBoxW(nullptr, escaped.c_str(), L"Asterbound startup error", MB_OK | MB_ICONERROR);
    };
    if (IsDebuggerPresent() && AllocConsole()) {
        if ((::_fileno(stdout) < 0 && !std::freopen("CONOUT$", "w", stdout)) ||
            (::_fileno(stderr) < 0 && !std::freopen("CONOUT$", "w", stderr))) {
            reportStartupFailure("Could not attach the debugger console output");
            return 1;
        }
    }
    auto nativeRuntime =
        Star::NativeRuntime::create(Star::NativeRuntime::StandardStreams::Optional);
    if (!nativeRuntime) {
        reportStartupFailure(
            Star::format("Client native initialization failed: {}",
                         Star::output_exception(Star::ExceptionDiagnostic(nativeRuntime.error()),
                                                true)));
        return 1;
    }
    int nArgs;
    LPWSTR* argsList = CommandLineToArgvW(GetCommandLineW(), &nArgs);
    if (!argsList) {
        auto error = GetLastError();
        reportStartupFailure(
            Star::format("Could not read Windows command line: Windows error {}", error));
        return 1;
    }
    std::unique_ptr<void, decltype(&LocalFree)> argsOwner(argsList, &LocalFree);
    Star::StringList args;
    args.reserve(static_cast<std::size_t>(nArgs));
    for (int i = 0; i < nArgs; ++i) {
        auto arg = Star::String::from_wstring(argsList[i]);
        if (!arg) {
            reportStartupFailure(
                Star::format("Invalid Windows command line: {}",
                             Star::output_exception(Star::ExceptionDiagnostic(arg.error()), true)));
            return 1;
        }
        args.push_back(std::move(*arg));
    }
    unsigned long exceptionStackSize = 131072;
    SetThreadStackGuarantee(&exceptionStackSize);
    return Star::run_main_application(std::make_unique<Star::ClientApplication>(), std::move(args));
}
#else
int main(int argc, char** argv) {
    auto nativeRuntime =
        Star::NativeRuntime::create(Star::NativeRuntime::StandardStreams::Optional);
    if (!nativeRuntime) {
        auto diagnostic =
            Star::format("Client native initialization failed: {}",
                         Star::output_exception(Star::ExceptionDiagnostic(nativeRuntime.error()),
                                                true));
        Star::EmergencyLog::error("{}", diagnostic);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Asterbound startup error",
                                 diagnostic.c_str(), nullptr);
        return 1;
    }
    return Star::run_main_application(std::make_unique<Star::ClientApplication>(),
                                      Star::native_arguments(argc, argv));
}
#endif
