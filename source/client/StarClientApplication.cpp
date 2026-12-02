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

constexpr char AdditionalAssetsSettings[] = R"JSON(
    {
      "missingImage" : "/assetmissing.png",
      "missingAudio" : "/assetmissing.wav"
    }
  )JSON";

constexpr char AdditionalDefaultConfiguration[] = R"JSON(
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
    m_reload_subscription.disconnect();
}

std::expected<void, StarException> ClientApplication::startup(StringList const& cmdLineArgs) {
    auto assetsSettings = Json::parse_json(AdditionalAssetsSettings);
    if (!assetsSettings)
        return std::unexpected(std::move(assetsSettings.error()));
    auto defaults = Json::parse_json(AdditionalDefaultConfiguration);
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
    m_root = std::move(initialized->first);
    if (auto logged = m_root->logger().info("{}", loader->version_string()); !logged)
        return std::unexpected(std::move(logged.error()));
#ifdef __clang__
    if (auto logged = m_root->logger().info("Compiled with Clang {}", __clang_version__); !logged)
        return std::unexpected(std::move(logged.error()));
#endif
    return {};
}

std::expected<void, StarException> ClientApplication::shutdown() {
    m_reload_subscription.disconnect();
    std::optional<StarException> failure;
    auto remember = [&](std::expected<void, StarException> result) {
        if (!result) {
            auto logged =
                m_root->logger().error("Client shutdown: {}",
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
    if (m_rootLoader)
        remember(m_rootLoader.finish());
    if (http_session)
        remember(http_session->stop());
    if (m_player)
        m_player->set_input(std::nullopt);
    // Lua uninit may still invoke the interface and camera callbacks.
    if (m_universeClient)
        remember(m_universeClient->disconnect());
    if (m_mainInterface)
        remember(m_mainInterface->close());
    m_mainInterface.reset();
    if (m_universeServer) {
        remember(m_universeServer->close());
        m_universeServer.reset();
    }
    if (m_statistics)
        remember(m_statistics->write_statistics());
    m_universeClient.reset();
    m_statistics.reset();
    http_session.reset();
    if (m_titleScreen)
        remember(m_titleScreen->close());
    m_titleScreen.reset();
    m_player.reset();
    m_player_storage.reset();
    m_cinematicOverlay.reset();
    m_errorScreen.reset();
    if (m_guiContext)
        m_guiContext->set_tile_drawer(std::nullopt);
    if (m_mainMixer) {
        m_mainMixer->set_voice(std::nullopt);
        m_mainMixer->set_universe_client({});
        m_mainMixer->set_world_painter(std::nullopt);
    }
    m_worldPainter.reset();
    m_voice.reset();
    m_input.reset();
    m_guiContext.reset();
    m_mainMixer.reset();
    if (failure)
        return std::unexpected(std::move(*failure));
    return {};
}

std::expected<void, StarException>
ClientApplication::applicationInit(std::shared_ptr<ApplicationController> appController) {
    auto base = Application::applicationInit(appController);
    if (!base)
        return std::unexpected(std::move(base.error()));
    appController->setCursorVisible(true);
    auto config_result = m_root->configuration();
    if (!config_result)
        return std::unexpected(std::move(config_result.error()));
    auto const& configuration = *config_result;
    auto settings = configuration->current_configuration();
    auto windowed_size = settings.get("windowedResolution", {}).and_then(json_to_vec2u);
    if (!windowed_size)
        return std::unexpected(std::move(windowed_size.error()));
    auto fullscreen_size = settings.get("fullscreenResolution", {}).and_then(json_to_vec2u);
    if (!fullscreen_size)
        return std::unexpected(std::move(fullscreen_size.error()));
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
    m_controllerInput = controller->value_or(false);
#ifdef STAR_SYSTEM_WINDOWS
    auto workaround = settings.get("borderlessWorkaround", true).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!workaround)
        return std::unexpected(std::move(workaround.error()));
    appController->setBorderlessWorkaround(*workaround);
#endif
    if (*fullscreen) {
        auto changed = appController->setFullscreenWindow(*fullscreen_size);
        if (!changed)
            return std::unexpected(std::move(changed.error()));
    } else if (*borderless) {
        auto changed = appController->setBorderlessWindow();
        if (!changed)
            return std::unexpected(std::move(changed.error()));
    } else if (*maximized) {
        appController->setMaximizedWindow();
    } else {
        appController->setNormalWindow(*windowed_size);
    }
    float update_rate = 1.0f / m_root->timing().timeStep;
    auto configured_rate = settings.get("updateRate", {});
    if (!configured_rate)
        return std::unexpected(std::move(configured_rate.error()));
    if (*configured_rate) {
        auto rate = configured_rate->to_float();
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        if (!is_finite(*rate) || *rate <= 0.0f)
            return std::unexpected(StarException("updateRate must be finite and positive"));
        update_rate = *rate;
        m_root->timing().timeStep = 1.0f / update_rate;
    }
    auto server_rate = settings.get("serverUpdateRate", {});
    if (!server_rate)
        return std::unexpected(std::move(server_rate.error()));
    if (*server_rate) {
        auto rate = server_rate->to_float();
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        if (!is_finite(*rate) || *rate <= 0.0f)
            return std::unexpected(StarException("serverUpdateRate must be finite and positive"));
        m_root->timing().serverTimeStep = 1.0f / *rate;
    }
    appController->setTargetUpdateRate(update_rate);
    // Must precede anything that can load assets.
    auto mods = loadMods();
    if (!mods)
        return std::unexpected(std::move(mods.error()));
    AudioFormat audioFormat = appController->enableAudio();
    m_mainMixer =
        std::make_unique<MainMixer>(*m_root, audioFormat.sampleRate, audioFormat.channels);
    m_mainMixer->set_volume(0.5);
    auto painter = WorldPainter::create(*m_root);
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    m_worldPainter = std::move(*painter);
    auto gui = GuiContext::create(*m_root, m_mainMixer->mixer(), appController);
    if (!gui)
        return std::unexpected(std::move(gui.error()));
    m_guiContext = std::move(*gui);
    if (auto applied = apply_render_settings(settings); !applied)
        return std::unexpected(std::move(applied.error()));
    auto const& preferences = m_guiContext->render_preferences();
    appController->setCursorHardware(preferences.hardwareCursor);
    m_worldPainter->camera().set_pixel_ratio(preferences.zoomLevel);
    auto input = Input::create(*m_root);
    if (!input)
        return std::unexpected(std::move(input.error()));
    m_input = std::move(*input);
    auto voice = Voice::create(*m_root, appController);
    if (!voice)
        return std::unexpected(std::move(voice.error()));
    m_voice = std::move(*voice);
    m_guiContext->bind_input(*m_input);
    m_guiContext->bind_voice(*m_voice);
    m_mainMixer->set_voice(optional_ref(m_voice));
    auto assetsResult = m_root->assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = *assetsResult;
    {
        auto& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        auto font = assets->bytes("/hobo.ttf");
        if (!font)
            return std::unexpected(std::move(font.error()));
        m_immediateFont = **font;
        ImFontConfig config{};
        config.FontDataOwnedByAtlas = false;
        config.FontLoaderFlags = ImGuiFreeTypeLoaderFlags_ForceAutoHint;
        io.Fonts->AddFontFromMemoryTTF(m_immediateFont.span().data(), m_immediateFont.size(), 16,
                                       &config, io.Fonts->GetGlyphRangesDefault());
    }
    auto minScale = assets->json("/interface.config:minInterfaceScale").and_then([](Json j) {
        return j.to_float();
    });
    if (!minScale)
        return std::unexpected(std::move(minScale.error()));
    m_minInterfaceScale = *minScale;
    auto maxScale = assets->json("/interface.config:maxInterfaceScale").and_then([](Json j) {
        return j.to_float();
    });
    if (!maxScale)
        return std::unexpected(std::move(maxScale.error()));
    m_maxInterfaceScale = *maxScale;
    auto crossover = assets->json("/interface.config:interfaceCrossoverRes").and_then([](Json j) {
        return json_to_vec2f(j);
    });
    if (!crossover)
        return std::unexpected(std::move(crossover.error()));
    m_crossoverRes = *crossover;
    auto title =
        assets->json("/client.config:windowTitle").and_then([](Json j) { return j.to_string(); });
    if (!title)
        return std::unexpected(std::move(title.error()));
    appController->setApplicationTitle(*title);
    auto frameSkip =
        assets->json("/client.config:maxFrameSkip").and_then([](Json j) { return j.to_uint(); });
    if (!frameSkip)
        return std::unexpected(std::move(frameSkip.error()));
    appController->setMaxFrameSkip(*frameSkip);
    auto jVoice = configuration->get("voice");
    if (!jVoice)
        return std::unexpected(std::move(jVoice.error()));
    if (*jVoice) {
        auto loaded = m_voice->load_json(*jVoice, true);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    auto initialized = m_voice->init();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    m_voice->set_local_speaker(0);
    return {};
}

std::expected<void, StarException>
ClientApplication::renderInit(std::shared_ptr<Renderer> renderer) {
    auto base = Application::renderInit(renderer);
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto reloaded = renderReload();
    if (!reloaded)
        return std::unexpected(std::move(reloaded.error()));
    m_reload_subscription.disconnect();
    m_reload_subscription =
        m_root->subscribe_reload(m_reload_listener = std::make_shared<CallbackListener>(
                                     [app = std::ref(*this)] { return app.get().renderReload(); }));
    auto configResult = m_root->configuration();
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto const& config = *configResult;
    auto settings = config->current_configuration();
    m_guiContext->render_preferences().resetBackend();
    if (auto applied = apply_render_settings(settings); !applied)
        return std::unexpected(std::move(applied.error()));
    auto const& preferences = m_guiContext->render_preferences();
    renderer->setSizeLimitEnabled(preferences.limitTextureAtlasSize);
    renderer->setMultiTexturingEnabled(preferences.useMultiTexturing);
    auto gui = m_guiContext->render_init(renderer);
    if (!gui)
        return std::unexpected(std::move(gui.error()));
    auto cinematic = Cinematic::create(*m_guiContext);
    if (!cinematic)
        return std::unexpected(std::move(cinematic.error()));
    m_cinematicOverlay = std::move(*cinematic);
    auto errorScreen = ErrorScreen::create(*m_guiContext);
    if (!errorScreen)
        return std::unexpected(std::move(errorScreen.error()));
    m_errorScreen = std::move(*errorScreen);
    if (m_titleScreen) {
        auto title = m_titleScreen->render_init(renderer);
        if (!title)
            return std::unexpected(std::move(title.error()));
    }
    if (m_worldPainter) {
        auto painter = m_worldPainter->renderInit(renderer);
        if (!painter)
            return std::unexpected(std::move(painter.error()));
        m_guiContext->set_tile_drawer(m_worldPainter->tileDrawer());
    }
#ifdef STAR_ENABLE_STEAM_INTEGRATION
#ifdef STAR_SYSTEM_LINUX
    if (appController()->steamIsFlatpak()) {
        auto shown =
            config->get("steamFlatpakWarningShown").and_then([](Json j) { return j.opt_bool(); });
        if (!shown)
            return std::unexpected(std::move(shown.error()));
        if (!shown->value_or(false)) {
            auto saved = config->set("steamFlatpakWarningShown", true);
            if (!saved)
                return std::unexpected(std::move(saved.error()));
            auto message = m_root->assets()
                               .and_then([](auto assets) {
                                   return assets->json("/interface.config:steamFlatpakWarning");
                               })
                               .and_then([](Json j) { return j.to_string(); });
            if (!message)
                return std::unexpected(std::move(message.error()));
            auto displayed = m_errorScreen->set_message(*message);
            if (!displayed)
                return std::unexpected(std::move(displayed.error()));
            return changeState(MainAppState::SteamFlatpakWarning);
        }
    }
#endif
#endif
    return changeState(MainAppState::Mods);
}

std::expected<void, StarException> ClientApplication::windowChanged(WindowMode windowMode,
                                                                    Vec2U screenSize) {
    auto configResult = m_root->configuration();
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
    clear_local_input();
}

void ClientApplication::clear_local_input() {
    m_heldKeyEvents.clear();
    m_edgeKeyEvents.clear();
    m_controllerLeftStick = {};
    m_controllerRightStick = {};
    if (m_input)
        m_input->clear_input_state();
}

std::expected<void, StarException> ClientApplication::processInput(InputEvent const& event) {
    restorePresentedCamera();
    if (std::holds_alternative<KeyDownEvent>(event)) {
        auto const& keyDown = std::get<KeyDownEvent>(event);
        m_heldKeyEvents.push_back(keyDown);
        m_edgeKeyEvents.push_back(keyDown);
    } else if (std::holds_alternative<KeyUpEvent>(event)) {
        auto const& keyUp = std::get<KeyUpEvent>(event);
        m_heldKeyEvents.filter([&](auto const& keyEvent) { return keyEvent.key != keyUp.key; });

        auto keyName = enum_name<KEY_NAMES>(keyUp.key);
        if (!keyName)
            return std::unexpected(std::move(keyName.error()));
        auto modKey = maybe_enum_value<KEY_MOD_NAMES>(*keyName);
        if (!modKey)
            return std::unexpected(std::move(modKey.error()));
        if (*modKey)
            m_heldKeyEvents.transform([&](auto& keyEvent) {
                return KeyDownEvent{keyEvent.key, keyEvent.mods & ~**modKey};
            });
    } else if (std::holds_alternative<ControllerAxisEvent>(event)) {
        auto const& cAxis = std::get<ControllerAxisEvent>(event);
        if (cAxis.controllerAxis == ControllerAxis::LeftX)
            m_controllerLeftStick[0] = cAxis.controllerAxisValue;
        else if (cAxis.controllerAxis == ControllerAxis::LeftY)
            m_controllerLeftStick[1] = cAxis.controllerAxisValue;
        else if (cAxis.controllerAxis == ControllerAxis::RightX)
            m_controllerRightStick[0] = cAxis.controllerAxisValue;
        else if (cAxis.controllerAxis == ControllerAxis::RightY)
            m_controllerRightStick[1] = cAxis.controllerAxisValue;
    }

    bool processed = false;
    if (!m_errorScreen->accepted()) {
        auto handled = m_errorScreen->handle_input_event(event);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
        processed = *handled;
    }
    if (!processed && (m_state == MainAppState::Splash || m_state >= MainAppState::Title)) {
        auto handled = m_cinematicOverlay->handle_input_event(event);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
        processed = *handled;
        if (!processed && m_state == MainAppState::Title) {
            auto title = m_titleScreen->handle_input_event(event);
            if (!title)
                return std::unexpected(std::move(title.error()));
            processed = *title;
        } else if (!processed && m_state > MainAppState::Title) {
            auto interface_input = m_mainInterface->handle_input_event(event);
            if (!interface_input)
                return std::unexpected(std::move(interface_input.error()));
            processed = *interface_input;
        }
    }
    m_input->handle_input(event, processed);
    return {};
}

std::expected<void, StarException> ClientApplication::update() {
    if (http_session) {
        if (auto result = update_http(); !result)
            return result;
    }
    restorePresentedCamera();
    // Input between logic ticks must keep using the transform actually shown,
    // even when a low render cap allows several updates before the next present.
    auto displayCamera = make_scope_exit([this] {
        // A handoff may have invalidated the snapshot during this update.
        if (m_inputCamera)
            m_worldPainter->camera().restore_render_transform(m_inputCamera->camera);
    });
    auto configuration = m_root->configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    if (auto applied = apply_render_settings((*configuration)->current_configuration()); !applied)
        return std::unexpected(std::move(applied.error()));
    float dt = m_root->timing().timeStep * m_root->timing().timeScale;
    auto& app = appController();
    if (m_state >= MainAppState::Title) {
        if (auto service = app->p2pNetworkingService()) {
            auto join = service->pullPendingJoin();
            if (!std::holds_alternative<std::monostate>(join)) {
                if (std::holds_alternative<P2PNetworkingPeerId>(join))
                    m_pendingMultiPlayerConnection =
                        PendingMultiPlayerConnection{.server = std::move(
                                                         std::get<P2PNetworkingPeerId>(join)),
                                                     .account = {},
                                                     .password = {},
                                                     .forceLegacy = false};
                else
                    m_pendingMultiPlayerConnection =
                        PendingMultiPlayerConnection{.server = std::move(
                                                         std::get<HostAddressWithPort>(join)),
                                                     .account = {},
                                                     .password = {},
                                                     .forceLegacy = false};
                join.emplace<0>();
                auto changed = changeState(MainAppState::Title);
                if (!changed)
                    return std::unexpected(std::move(changed.error()));
            }
            if (auto request = service->pullJoinRequest()) {
                auto handled = m_mainInterface
                                   ? m_mainInterface->queue_join_request(std::move(*request))
                                   : request->second.fulfill(P2PJoinRequestReply::Ignore);
                if (!handled)
                    return std::unexpected(std::move(handled.error()));
            }
            auto updated = service->update();
            if (!updated)
                return std::unexpected(std::move(updated.error()));
        }
    }
    if (!m_errorScreen->accepted()) {
        auto updated = m_errorScreen->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
#ifdef STAR_ENABLE_STEAM_INTEGRATION
#ifdef STAR_SYSTEM_LINUX
    if (m_state == MainAppState::SteamFlatpakWarning) {
        auto updated = updateSteamFlatpakWarning(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    } else
#endif
#endif
        if (m_state == MainAppState::Mods) {
        auto updated = updateMods(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    } else if (m_state == MainAppState::ModsWarning) {
        auto updated = updateModsWarning(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    std::expected<void, StarException> stateUpdate;
    if (m_state == MainAppState::Splash)
        stateUpdate = updateSplash(dt);
    else if (m_state == MainAppState::Error)
        stateUpdate = updateError(dt);
    else if (m_state == MainAppState::Title)
        stateUpdate = updateTitle(dt);
    else if (m_state > MainAppState::Title) {
        stateUpdate = update_running(dt);
        if (!stateUpdate)
            stateUpdate = setError("Exception caught in client main-loop",
                                   ExceptionDiagnostic(stateUpdate.error()));
    }
    if (!stateUpdate)
        return std::unexpected(std::move(stateUpdate.error()));
    // Drain encoded voice outside gameplay so microphone settings remain live.
    if (m_state <= MainAppState::Title) {
        DataStreamBuffer data;
        auto sent = m_voice->send(data);
        if (!sent)
            return std::unexpected(std::move(sent.error()));
    }
    auto cleaned = m_guiContext->cleanup();
    if (!cleaned)
        return std::unexpected(std::move(cleaned.error()));
    m_edgeKeyEvents.clear();
    m_input->finish_tick();
    ++m_framesSkipped;
    return {};
}

std::expected<void, StarException> ClientApplication::update_http() {
    if (auto result = http_session->poll(); !result)
        return result;
    if (!m_mainInterface)
        return {};
    auto next = http_session->approval();
    if (next ? displayed_approval == next->id : !displayed_approval)
        return {};

    auto& manager = m_mainInterface->pane_manager();
    constexpr auto pane = MainInterfacePanes::HttpTrustDialog;
    if (displayed_approval) {
        // Release the old pane and its reply before reusing its widgets.
        auto removed = manager.dismiss_registered_pane(pane);
        if (!removed)
            return std::unexpected(std::move(removed.error()));
        displayed_approval.reset();
    }
    if (!next)
        return {};
    auto deny = [&](StarException const& error) -> std::expected<void, StarException> {
        // Settle this generation even when displaying or logging the prompt fails.
        auto denied = http_session->resolve_approval(next->id, false, false);
        if (!denied)
            return denied;
        return logger().warn_exception("HTTP approval unavailable; request denied",
                                       ExceptionDiagnostic(error));
    };
    auto dialog = manager.registered_pane<HttpTrustDialog>(pane);
    if (!dialog)
        return deny(dialog.error());
    auto prepared =
        (*dialog)->display_request(next->domain,
                                   [session = std::weak_ptr(http_session),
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
    auto shown = manager.display_registered_pane(pane);
    if (!shown) {
        // displayPane can have inserted the pane before its displayed() failed.
        auto removed = manager.dismiss_registered_pane(pane);
        if (!removed)
            return std::unexpected(std::move(removed.error()));
        if (!*removed) {
            if (auto cleared = (*dialog)->dismissed(); !cleared)
                return cleared;
        }
        return deny(shown.error());
    }
    displayed_approval = next->id;
    return {};
}

std::expected<void, StarException> ClientApplication::apply_render_settings(Json const& settings) {
    auto& preferences = m_guiContext->render_preferences();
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
        if (auto applied = preferences.applyOutput(*renderer, preferences.output); !applied) {
            if (!applied.error().is<OutputPreferenceRejected>())
                return std::unexpected(std::move(applied.error()));
            if (auto logged =
                    logger().warn("Keeping previous display output: {}", preferences.outputNotice);
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    if (m_appliedVSync != preferences.vsync) {
        if (auto applied = appController()->setVSyncEnabled(preferences.vsync); !applied)
            return std::unexpected(std::move(applied.error()));
        m_appliedVSync = preferences.vsync;
    }
    float rate = static_cast<float>(preferences.fpsLimit);
    if (m_appliedRenderFpsLimit != rate) {
        appController()->setTargetRenderRate(rate);
        m_appliedRenderFpsLimit = rate;
    }
    return {};
}

std::expected<void, StarException> ClientApplication::render() {
    m_preparedCamera.reset();
    m_framesSkipped = 0;
    auto const& preferences = m_guiContext->render_preferences();
    auto& renderer = Application::renderer();

    auto sampling = renderer->setMultiSampling(preferences.antiAliasing ? 4 : 0);
    if (!sampling)
        return std::unexpected(std::move(sampling.error()));
    auto mainHdr = renderer->setMainHDR(preferences.hdr);
    if (!mainHdr)
        return std::unexpected(std::move(mainHdr.error()));
    auto effect = renderer->switchEffectConfig("interface");
    if (!effect)
        return std::unexpected(std::move(effect.error()));
    if (preferences.interfaceScale != 0) {
        m_guiContext->set_interface_scale(preferences.interfaceScale);
    } else {
        auto width = m_guiContext->window_width();
        if (!width)
            return std::unexpected(std::move(width.error()));
        auto height = m_guiContext->window_height();
        if (!height)
            return std::unexpected(std::move(height.error()));
        m_guiContext->set_interface_scale(
            *width >= m_crossoverRes[0] && *height >= m_crossoverRes[1] ? m_maxInterfaceScale
                                                                        : m_minInterfaceScale);
    }

    if (m_state == MainAppState::Mods || m_state == MainAppState::Splash) {
        auto cinematic = m_cinematicOverlay->render();
        if (!cinematic)
            return std::unexpected(std::move(cinematic.error()));

    } else if (m_state == MainAppState::Title) {
        auto title = m_titleScreen->render(
            m_root->timing().timeScale == 0.0f ? 1.0f : appController()->renderInterpolation());
        if (!title)
            return std::unexpected(std::move(title.error()));
        auto cinematic = m_cinematicOverlay->render();
        if (!cinematic)
            return std::unexpected(std::move(cinematic.error()));

    } else if (m_state > MainAppState::Title) {
        std::shared_ptr<WorldClient> worldClient = m_universeClient->world_client();
        PresentationContext const presentation(m_universeClient->paused() ||
                                                       m_root->timing().timeScale == 0.0f
                                                   ? 1.0f
                                                   : appController()->renderInterpolation(),
                                               appController()->renderEpoch());
        if (worldClient) {
            auto& camera = m_worldPainter->camera();
            auto playerEpoch = m_player ? m_player->presentation_epoch() : 0;
            auto renderEpoch = presentation.epoch();
            if (m_presentedWorld.lock() != worldClient || m_presentedPlayer.lock() != m_player ||
                m_presentedPlayerEpoch != playerEpoch || m_presentedRenderEpoch != renderEpoch) {
                worldClient->reset_presentation();
                camera.reset_presentation();
                m_presentedWorld = worldClient;
                m_presentedPlayer = m_player;
                m_presentedPlayerEpoch = playerEpoch;
                m_presentedRenderEpoch = renderEpoch;
            }
            camera.set_screen_size(renderer->screenSize());
            camera.set_render_interpolation(presentation.interpolation());
            auto totalStart = std::chrono::time_point_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
            auto worldEffect = renderer->switchEffectConfig("world");
            if (!worldEffect)
                return std::unexpected(std::move(worldEffect.error()));
            auto clientStart = totalStart;
            auto rendered = worldClient->render(m_renderData, TilePainter::BorderTileSize,
                                                m_worldPainter->tileDrawer(), presentation);
            if (!rendered)
                return std::unexpected(std::move(rendered.error()));
            m_root->log_map()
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
                m_worldPainter->render(m_renderData, [&]() -> std::expected<bool, StarException> {
                    return worldClient->wait_for_lighting(std::ref(m_renderData));
                });
            if (!painted)
                return std::unexpected(std::move(painted.error()));
            m_root->log_map()
                .set("client_render_world_painter",
                     Star::format("{:05d}\u00b5s",
                                  (std::chrono::time_point_cast<std::chrono::microseconds>(
                                       std::chrono::steady_clock::now() +
                                       std::chrono::nanoseconds(500)) -
                                   paintStart)
                                      .count()));
            m_root->log_map()
                .set("client_render_world_total",
                     Star::format("{:05d}\u00b5s",
                                  (std::chrono::time_point_cast<std::chrono::microseconds>(
                                       std::chrono::steady_clock::now() +
                                       std::chrono::nanoseconds(500)) -
                                   totalStart)
                                      .count()));
            m_preparedCamera =
                PresentedCamera{camera, worldClient, m_player, playerEpoch, renderEpoch};

            auto size = Vec2F(renderer->screenSize());
            auto quad = renderFlatRect(RectF::with_size(size / -2, size), Vec4B::filled(0), 0.0f);
            for (auto& layer : m_postProcessLayers) {
                if (!layer.group || layer.group->get().enabled) {
                    for (unsigned i = 0; i < layer.passes; i++) {
                        for (auto& effect : layer.effects) {
                            auto switched = renderer->switchEffectConfig(effect);
                            if (!switched)
                                return std::unexpected(std::move(switched.error()));
                            renderer->render(quad);
                        }
                    }
                }
            }
        }
        auto interfaceEffect = renderer->switchEffectConfig("interface");
        if (!interfaceEffect)
            return std::unexpected(std::move(interfaceEffect.error()));
        auto start = std::chrono::time_point_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
        auto inWorld = m_mainInterface->render_in_world_elements(presentation);
        if (!inWorld)
            return std::unexpected(std::move(inWorld.error()));
        auto interfaceRendered = m_mainInterface->render();
        if (!interfaceRendered)
            return std::unexpected(std::move(interfaceRendered.error()));
        auto cinematic = m_cinematicOverlay->render();
        if (!cinematic)
            return std::unexpected(std::move(cinematic.error()));
        m_root->log_map().set("client_render_interface",
                              Star::format("{:05d}\u00b5s",
                                           (std::chrono::time_point_cast<std::chrono::microseconds>(
                                                std::chrono::steady_clock::now() +
                                                std::chrono::nanoseconds(500)) -
                                            start)
                                               .count()));
    }

    if (!m_errorScreen->accepted())
        return m_errorScreen->render();
    return {};
}

void ClientApplication::restorePresentedCamera() {
    if (!m_inputCamera || !m_worldPainter)
        return;
    auto world = m_universeClient ? m_universeClient->world_client() : nullptr;
    if (m_state <= MainAppState::Title || !world || m_inputCamera->world.lock() != world ||
        m_inputCamera->player.lock() != m_player ||
        m_inputCamera->playerEpoch != (m_player ? m_player->presentation_epoch() : 0) ||
        m_inputCamera->renderEpoch != appController()->renderEpoch()) {
        m_inputCamera.reset();
        m_worldPainter->camera().reset_presentation();
        return;
    }
    m_worldPainter->camera().restore_render_transform(m_inputCamera->camera);
}

std::expected<void, StarException> ClientApplication::framePresented() {
    m_inputCamera = std::move(m_preparedCamera);
    m_preparedCamera.reset();
    restorePresentedCamera();
    return {};
}

std::expected<void, StarException>
ClientApplication::getAudioData(std::span<std::int16_t> sampleData, std::size_t frameCount) {
    if (!m_mainMixer)
        return {};
    return m_mainMixer->read(sampleData, frameCount,
                             [&](std::span<std::int16_t> buffer, std::size_t frames,
                                 unsigned channels) -> std::expected<void, StarException> {
                                 if (m_voice)
                                     m_voice->mix(buffer, frames, channels);
                                 return {};
                             });
}

constexpr char postProcessGroupsRoot[] = "postProcessGroups";

std::expected<void, StarException> ClientApplication::renderReload() {
    m_presentedWorld.reset();
    auto assetsResult = m_root->assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = *assetsResult;
    auto renderer = Application::renderer();
    auto loadEffectConfig = [&](String const& name) -> std::expected<void, StarException> {
        String path = Star::format("/rendering/effects/{}.config", name);
        auto exists = assets->asset_exists(path);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (!*exists)
            return std::unexpected(
                RendererException::format("Missing Vulkan effect configuration '{}'", path));
        auto config = assets->json(path);
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto sourceFor = [&](Json const& value) -> std::expected<String, StarException> {
            auto shader = value.to_string();
            if (!shader)
                return std::unexpected(std::move(shader.error()));
            auto multiline = shader->contains('\n');
            if (!multiline)
                return std::unexpected(std::move(multiline.error()));
            if (!*multiline) {
                auto bytes = assets->bytes(AssetPath::relative_to(path, *shader));
                if (!bytes)
                    return std::unexpected(std::move(bytes.error()));
                *shader = std::string((*bytes)->begin(), (*bytes)->end());
            }
            return std::move(*shader);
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
                    fingerprint = legacyShaderSourceFingerprint(source->get().utf8());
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
                    fingerprint = legacyShaderSourceFingerprint(std::string_view((*bytes)->span()));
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
        return renderer->loadEffectConfig(name, *config, shaders);
    };
    auto renderConfig = assets->json("/rendering/vulkan.config");
    if (!renderConfig)
        return std::unexpected(std::move(renderConfig.error()));
    auto loaded = renderer->loadConfig(*renderConfig);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto world = loadEffectConfig("world");
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto configResult = m_root->configuration();
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = *configResult;
    auto groupsConfig = config->get(postProcessGroupsRoot);
    if (!groupsConfig)
        return std::unexpected(std::move(groupsConfig.error()));
    if (!groupsConfig->is_type(Json::Type::Object)) {
        auto saved = config->set(postProcessGroupsRoot, JsonObject());
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        *groupsConfig = JsonObject();
    }
    m_postProcessGroups.clear();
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
            auto saved =
                config->set_path(Star::format("{}.{}", postProcessGroupsRoot, name), JsonObject());
            if (!saved)
                return std::unexpected(std::move(saved.error()));
        }
        auto added = m_postProcessGroups.add(name, PostProcessGroup{*enabled});
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    m_postProcessLayers.clear();
    m_labelledPostProcessLayers.clear();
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
            auto found = m_postProcessGroups.get(**groupName);
            if (!found)
                return std::unexpected(std::move(found.error()));
            group = *found;
        }
        auto label = layer.opt_string("name");
        if (!label)
            return std::unexpected(std::move(label.error()));
        if (*label) {
            auto added = m_labelledPostProcessLayers.add(**label, m_postProcessLayers.size());
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        auto passes = layer.get_uint("passes", 1);
        if (!passes)
            return std::unexpected(std::move(passes.error()));
        m_postProcessLayers.push_back(PostProcessLayer{.effects = std::move(*effects),
                                                       .passes = static_cast<unsigned>(*passes),
                                                       .group = group});
    }
    return loadEffectConfig("interface");
}

std::expected<void, StarException>
ClientApplication::setPostProcessLayerPasses(String const& layer, unsigned const& passes) {
    auto index = m_labelledPostProcessLayers.get(layer);
    if (!index)
        return std::unexpected(std::move(index.error()));
    auto found = m_postProcessLayers.at(index->get());
    if (!found)
        return std::unexpected(std::move(found.error()));
    found->get().passes = passes;
    return {};
}
std::expected<void, StarException>
ClientApplication::setPostProcessGroupEnabled(String const& group, bool const& enabled,
                                              std::optional<bool> const& save) {
    auto found = m_postProcessGroups.get(group);
    if (!found)
        return std::unexpected(std::move(found.error()));
    found->get().enabled = enabled;
    if (save.value_or(false)) {
        auto config = m_root->configuration();
        if (!config)
            return std::unexpected(std::move(config.error()));
        return (*config)->set_path(Star::format("{}.{}.enabled", postProcessGroupsRoot, group),
                                   enabled);
    }
    return {};
}
std::expected<bool, StarException> ClientApplication::postProcessGroupEnabled(String const& group) {
    auto found = m_postProcessGroups.get(group);
    if (!found)
        return std::unexpected(std::move(found.error()));
    return found->get().enabled;
}

std::expected<Json, StarException> ClientApplication::postProcessGroups() {
    return m_root->assets().and_then(
        [](auto assets) { return assets->json("/client.config:postProcessGroups"); });
}

unsigned ClientApplication::framesSkipped() const {
    return m_framesSkipped;
}

std::expected<void, StarException> ClientApplication::changeState(MainAppState newState) {
    auto oldState = m_state;
    // Publish before any phase: callbacks and recovery observe the requested state.
    m_state = newState;
    if (newState == MainAppState::Quit)
        appController()->quit();
    if (auto prepared = prepareStateCinematic(newState); !prepared)
        return prepared;
    if (auto tornDown = teardownTransition(oldState, newState); !tornDown)
        return tornDown;
    if (oldState < MainAppState::Title && newState >= MainAppState::Title) {
        if (auto prepared = prepareTitleServices(); !prepared)
            return prepared;
    }
    if (newState == MainAppState::Title) {
        if (oldState > MainAppState::Title) {
            if (auto reset = m_titleScreen->reset_state(); !reset)
                return reset;
        }
        return prepareTitleForm();
    }
    if (newState > MainAppState::Title)
        return startSession(newState);
    return {};
}

std::expected<void, StarException> ClientApplication::prepareStateCinematic(MainAppState newState) {
    if (newState == MainAppState::Mods || newState == MainAppState::Splash) {
        auto assets = m_root->assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto path = newState == MainAppState::Mods ? "/cinematics/mods/modloading.cinematic"
                                                   : "/cinematics/splash.cinematic";
        if (auto loaded =
                m_cinematicOverlay->load_optional((*assets)->json(std::string_view(path)));
            !loaded)
            return loaded;
        if (newState == MainAppState::Splash) {
            auto loader = Thread::invoke("Async root loader", [root = std::ref(*m_root)] {
                return root.get().fully_load();
            });
            if (!loader)
                return std::unexpected(std::move(loader.error()));
            m_rootLoader = std::move(*loader);
        }
    }
    return {};
}

std::expected<void, StarException> ClientApplication::teardownTransition(MainAppState oldState,
                                                                         MainAppState newState) {
    auto& app = appController();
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
        if (m_universeClient)
            remember(m_universeClient->disconnect());
        if (m_universeServer) {
            remember(m_universeServer->close());
            m_universeServer.reset();
        }
        m_cinematicOverlay->stop();
        if (http_session)
            remember(http_session->set_approval_available(false));
        displayed_approval.reset();
        if (m_player)
            m_player->set_input(std::nullopt);
        if (m_mainInterface)
            remember(m_mainInterface->close());
        m_mainInterface.reset();
        if (m_player && m_player->is_temporary()) {
            m_cinematicOverlay->set_player({});
            m_player.reset();
        }
        m_voice->clear_speakers();
        if (auto service = app->p2pNetworkingService()) {
            remember(service->setJoinUnavailable());
            service->setAcceptingP2PConnections(false);
        }
    }
    if (oldState > MainAppState::Title && newState == MainAppState::Title) {
        m_currentRemoteJoin.reset();
        m_mainMixer->set_universe_client({});
    }
    if (oldState >= MainAppState::Title && newState < MainAppState::Title) {
        m_player_storage.reset();
        if (m_statistics) {
            remember(m_statistics->write_statistics());
            m_statistics.reset();
        }
        if (http_session)
            remember(http_session->stop());
        m_universeClient.reset();
        http_session.reset();
        m_mainMixer->set_universe_client({});
        if (m_titleScreen)
            remember(m_titleScreen->close());
        m_titleScreen.reset();
    }
    if (cleanupError)
        return std::unexpected(std::move(*cleanupError));
    return {};
}

std::expected<void, StarException>
ClientApplication::installLuaCallbacks(String const& name,
                                       std::expected<LuaCallbacks, StarException> callbacks) {
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    return m_universeClient->set_lua_callbacks(name, std::move(*callbacks));
}

std::expected<void, StarException> ClientApplication::prepareTitleServices() {
    auto& app = appController();
    if (m_rootLoader) {
        auto loaded = m_rootLoader.finish();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    m_cinematicOverlay->stop();
    auto storage = PlayerStorage::create(*m_root, m_root->to_storage_path("player"));
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    m_player_storage = std::move(*storage);
    auto statistics =
        Statistics::create(*m_root, m_root->to_storage_path("player"), app->statisticsService());
    if (!statistics)
        return std::unexpected(std::move(statistics.error()));
    m_statistics = std::move(*statistics);
    auto client = UniverseClient::create(*m_root, m_player_storage, m_statistics,
                                         m_root->to_storage_path("universeclient"));
    if (!client)
        return std::unexpected(std::move(client.error()));
    m_universeClient = std::move(*client);
    http_session = std::make_shared<LuaHttpSession>(*m_root);
    if (auto installed =
            installLuaCallbacks("universe",
                                lua_bindings::make_universe_client_callbacks(*m_root,
                                                                             *m_universeClient));
        !installed)
        return installed;
    if (auto installed = installLuaCallbacks("input", lua_bindings::make_input_callbacks(*m_input));
        !installed)
        return installed;
    if (auto installed = installLuaCallbacks("voice", lua_bindings::make_voice_callbacks(*m_voice));
        !installed)
        return installed;
    if (auto installed =
            installLuaCallbacks("camera",
                                lua_bindings::make_camera_callbacks(*m_root,
                                                                    m_worldPainter->camera()));
        !installed)
        return installed;
    if (auto installed =
            installLuaCallbacks("renderer", lua_bindings::makeRenderingCallbacks(*this));
        !installed)
        return installed;
    auto config = m_root->configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto always_allow = (*config)->get_path("safe.alwaysAllowClipboard");
    if (!always_allow)
        return std::unexpected(std::move(always_allow.error()));
    bool allowClipboard = false;
    if (*always_allow) {
        auto allowed = always_allow->to_bool();
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        allowClipboard = *allowed;
    }
    if (auto installed =
            installLuaCallbacks("clipboard",
                                lua_bindings::make_clipboard_callbacks(*m_input, *m_root,
                                                                       m_root->logger(), app,
                                                                       allowClipboard));
        !installed)
        return installed;
    auto http_enabled = (*config)->get_path("safe.luaHttp.enabled").and_then([](Json const& value) {
        return value.opt_bool();
    });
    if (!http_enabled)
        return std::unexpected(std::move(http_enabled.error()));
    if (auto installed =
            installLuaCallbacks("http",
                                lua_bindings::make_http_callbacks(http_session,
                                                                  http_enabled->value_or(false)));
        !installed)
        return installed;
    installPlayerReloadCallbacks();
    m_mainMixer->set_universe_client(m_universeClient);
    auto title = TitleScreen::create(*m_guiContext, m_player_storage, m_mainMixer->mixer(),
                                     m_universeClient);
    if (!title)
        return std::unexpected(std::move(title.error()));
    m_titleScreen = std::move(*title);
    if (auto renderer = Application::renderer()) {
        if (auto initialized = m_titleScreen->render_init(renderer); !initialized)
            return initialized;
    }
    return {};
}

void ClientApplication::installPlayerReloadCallbacks() {
    m_universeClient->player_reload_pre_callback() =
        [this](bool reset_interfaces) -> std::expected<void, StarException> {
        if (!reset_interfaces || !m_mainInterface)
            return {};
        if (auto prepared = m_mainInterface->prepare_player_reload(); !prepared)
            return std::unexpected(std::move(prepared.error()));
        if (auto cinematic = m_player->set_in_cinematic(false); !cinematic)
            return std::unexpected(std::move(cinematic.error()));
        m_player->clear_local_controls();
        m_player->set_wire_connector(std::nullopt);
        m_player->set_input(std::nullopt);
        clear_local_input();
        m_guiContext->set_shift_held(false);
        return {};
    };
    m_universeClient->player_reload_callback() =
        [this](bool reset_interfaces) -> std::expected<void, StarException> {
        if (!m_mainInterface)
            return {};
        bool player_replaced = false;
        if (reset_interfaces) {
            auto player = m_universeClient->main_player();
            player_replaced = player != m_player;
            if (player_replaced) {
                // This also releases the rejected target when UniverseClient restores
                // the old player after a failed post callback.
                m_player->set_input(std::nullopt);
                m_player->set_wire_connector(std::nullopt);
                m_player = std::move(player);
                m_player->clear_local_controls();
                m_cinematicOverlay->stop();
            }
            m_player->set_input(optional_ref(m_input));
            m_cinematicOverlay->set_player(m_player);
            reset_player_camera();
        }
        return m_mainInterface->finish_player_reload(reset_interfaces, player_replaced);
    };
}

void ClientApplication::reset_player_camera() {
    m_inputCamera.reset();
    m_preparedCamera.reset();
    m_presentedPlayer.reset();
    m_cameraXOffset = m_cameraYOffset = m_cameraOffsetDownTime = 0.0f;
    m_snapBackCameraOffset = false;
    m_cameraZoomDirection = 0;
    m_cameraPositionSmoother = m_player->position();
    m_cameraSmoothDelta = {};
    if (auto world = m_universeClient->world_client();
        world && world->in_world() && !m_mainInterface->fixed_camera())
        m_worldPainter->setCameraPosition(world->geometry(), m_cameraPositionSmoother);
    m_worldPainter->camera().reset_presentation();
}

std::expected<void, StarException> ClientApplication::prepareTitleForm() {
    auto config = m_root->configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (m_pendingMultiPlayerConnection &&
        std::holds_alternative<P2PNetworkingPeerId>(m_pendingMultiPlayerConnection->server))
        return m_titleScreen->go_to_multi_player_select_character(true);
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
    if (m_pendingMultiPlayerConnection) {
        auto const& pending = std::get<HostAddressWithPort>(m_pendingMultiPlayerConnection->server);
        *address = Star::to_string(pending.address());
        *port = Star::to_string(pending.port());
    }
    if (auto updated = m_titleScreen->set_multi_player_address(*address); !updated)
        return updated;
    if (auto updated = m_titleScreen->set_multi_player_port(*port); !updated)
        return updated;
    auto account = (*config)->get_path("title.multiPlayerAccount").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!account)
        return std::unexpected(std::move(account.error()));
    if (auto updated = m_titleScreen->set_multi_player_account(*account); !updated)
        return updated;
    auto legacy =
        (*config)->get_path("title.multiPlayerForceLegacy").and_then([](Json const& value) {
            return value.opt_bool();
        });
    if (!legacy)
        return std::unexpected(std::move(legacy.error()));
    if (auto updated = m_titleScreen->set_multi_player_force_legacy(legacy->value_or(false));
        !updated)
        return updated;
    if (m_pendingMultiPlayerConnection)
        return m_titleScreen->go_to_multi_player_select_character(false);
    return {};
}

std::expected<void, StarException> ClientApplication::startSession(MainAppState newState) {
    auto activated = activateSessionPlayer();
    if (!activated)
        return std::unexpected(std::move(activated.error()));
    if (!*activated)
        return {};
    // Keep this generation lease through connection and interface/Lua startup.
    auto assets = m_root->assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto loading = (*assets)
                       ->json("/client.config:loadingCinematic")
                       .and_then([](Json j) { return j.to_string(); })
                       .and_then([&](String path) { return (*assets)->json(path); });
    if (auto loaded = m_cinematicOverlay->load_optional(std::move(loading)); !loaded)
        return loaded;
    Json pendingIntro;
    if (!m_player->log().intro_complete()) {
        auto intro = (*assets)->json("/client.config:introCinematic").and_then([](Json j) {
            return j.to_string();
        });
        if (intro)
            pendingIntro =
                Json(intro->replace_tags(StringMap<String>{{"species", m_player->species()}}));
        else if (auto warned =
                     m_root->logger().warn_exception("Skipping unavailable intro cinematic",
                                                     ExceptionDiagnostic(intro.error()));
                 !warned)
            return warned;
    }
    if (auto pending = m_player->set_pending_cinematic(pendingIntro); !pending)
        return pending;
    auto connected =
        newState == MainAppState::MultiPlayer ? connectMultiPlayer() : connectSinglePlayer();
    if (!connected)
        return std::unexpected(std::move(connected.error()));
    if (!*connected)
        return {};
    return prepareSessionInterface();
}

std::expected<bool, StarException> ClientApplication::activateSessionPlayer() {
    if (m_titleScreen->currently_selected_player()) {
        m_player = m_titleScreen->currently_selected_player();
    } else {
        if (auto uuid = m_player_storage->player_uuid_at(0)) {
            auto player = m_player_storage->load_player(*uuid);
            if (!player)
                return std::unexpected(std::move(player.error()));
            m_player = std::move(*player);
        }
        if (!m_player)
            return setError("Error loading player!").transform([] { return false; });
    }
    m_player->set_input(optional_ref(m_input));
    m_mainMixer->set_universe_client(m_universeClient);
    if (auto activated = m_universeClient->set_main_player(m_player); !activated)
        return std::unexpected(std::move(activated.error()));
    auto active_player = m_universeClient->main_player();
    if (m_player != active_player)
        m_player->set_input(std::nullopt);
    m_player = std::move(active_player);
    m_player->set_input(optional_ref(m_input));
    m_cinematicOverlay->set_player(m_player);
    m_timeSinceJoin = static_cast<std::int64_t>(time::milliseconds_since_epoch()) / 1000;
    return true;
}

std::expected<bool, StarException> ClientApplication::connectMultiPlayer() {
    auto pending = take_optional(m_pendingMultiPlayerConnection);
    if (!pending)
        return std::unexpected(std::move(pending.error()));
    auto rejected = [&](String message) -> std::expected<bool, StarException> {
        // Reuse session cleanup, but do not re-enter Main or refill the user's form.
        auto oldState = std::exchange(m_state, MainAppState::Title);
        auto restored = teardownTransition(oldState, m_state);
        if (!restored)
            return std::unexpected(std::move(restored.error()));
        auto displayed = m_titleScreen->show_connection_error("address", message);
        if (!displayed)
            return std::unexpected(std::move(displayed.error()));
        return false;
    };
    std::unique_ptr<PacketSocket> packetSocket;
    auto opened = std::visit(
        [&]<typename Server>(Server const& server) -> std::expected<bool, StarException> {
            if constexpr (std::same_as<Server, HostAddressWithPort>) {
                auto socket = TcpSocket::connect_to(server).and_then([&](auto tcp) {
                    return TcpPacketSocket::open(m_root->logger(), std::move(tcp));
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
                if (auto service = appController()->p2pNetworkingService()) {
                    auto peer = service->connectToPeer(server);
                    if (!peer)
                        return rejected(Star::format("Cannot join peer: {}", peer.error().what()));
                    auto socket = P2PPacketSocket::open(m_root->logger(), std::move(*peer));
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
    auto mismatch = m_root->configuration()
                        .and_then([](auto config) { return config->get("allowAssetsMismatch"); })
                        .and_then([](Json json) { return json.to_bool(); });
    if (!mismatch)
        return std::unexpected(std::move(mismatch.error()));
    auto connected =
        m_universeClient->connect(UniverseConnection(std::move(packetSocket)), *mismatch,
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
        m_currentRemoteJoin = std::get<HostAddressWithPort>(pending->server);
    else
        m_currentRemoteJoin.reset();
    return true;
}

std::expected<bool, StarException> ClientApplication::connectSinglePlayer() {
    if (!m_universeServer) {
        auto server = UniverseServer::create(*m_root, m_root->to_storage_path("universe"), true);
        if (!server)
            return setError("Unable to start local server", ExceptionDiagnostic(server.error()))
                .transform([] { return false; });
        m_universeServer = std::move(*server);
        auto started = m_universeServer->start();
        if (!started)
            return setError("Unable to start local server", ExceptionDiagnostic(started.error()))
                .transform([] { return false; });
    }
    auto local = m_universeServer->add_local_client();
    if (!local)
        return setError("Error connecting locally", ExceptionDiagnostic(local.error()))
            .transform([] { return false; });
    auto connected = m_universeClient->connect(std::move(*local), "", "");
    if (!connected)
        return setError("Error connecting locally", ExceptionDiagnostic(connected.error()))
            .transform([] { return false; });
    if (*connected)
        return setError(Star::format("Error connecting locally: {}", **connected)).transform([] {
            return false;
        });
    return true;
}

std::expected<void, StarException> ClientApplication::prepareSessionInterface() {
    m_titleScreen->stop_music();
    if (auto restarted = m_universeClient->restart_lua(); !restarted)
        return restarted;
    auto createdInterface =
        MainInterface::create(*m_guiContext, m_universeClient, m_worldPainter, m_cinematicOverlay);
    if (!createdInterface)
        return std::unexpected(std::move(createdInterface.error()));
    m_mainInterface = std::move(*createdInterface);
    if (auto installed = installLuaCallbacks("interface", lua_bindings::make_interface_callbacks(
                                                              *m_mainInterface));
        !installed)
        return installed;
    if (auto installed =
            installLuaCallbacks("chat", lua_bindings::make_chat_callbacks(*m_mainInterface,
                                                                          *m_universeClient));
        !installed)
        return installed;
    if (auto installed =
            installLuaCallbacks("celestial",
                                lua_bindings::make_celestial_callbacks(*m_root, *m_universeClient));
        !installed)
        return installed;
    if (auto installed = installLuaCallbacks("team", lua_bindings::make_team_client_callbacks(
                                                         *m_universeClient->team_client()));
        !installed)
        return installed;
    if (auto installed =
            installLuaCallbacks("world",
                                lua_bindings::make_world_callbacks(*m_root, *m_universeClient
                                                                                 ->world_client()));
        !installed)
        return installed;
    if (auto available = http_session->set_approval_available(true); !available)
        return available;
    if (auto started = m_universeClient->start_lua_scripts(); !started)
        return started;
    m_mainMixer->set_world_painter(optional_ref(m_worldPainter));
    if (auto renderer = Application::renderer()) {
        if (auto initialized = m_worldPainter->renderInit(renderer); !initialized)
            return initialized;
        m_guiContext->set_tile_drawer(m_worldPainter->tileDrawer());
    }
    return {};
}

std::expected<void, StarException>
ClientApplication::recoverToTitle(std::expected<void, StarException> logged,
                                  std::expected<void, StarException> displayed) {
    // Always release live world/server resources, even if logging or the pane failed.
    auto reset = m_titleScreen->reset_state();
    auto changed = changeState(MainAppState::Title);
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

std::expected<void, StarException> ClientApplication::setError(String const& error) {
    auto logged = m_root->logger().error("{}", error);
    auto displayed = m_errorScreen->set_message(error);
    auto recovered = recoverToTitle(std::move(logged), std::move(displayed));
    if (!recovered)
        return std::unexpected(recovered.error().with_context(error.utf8()));
    return recovered;
}

std::expected<void, StarException>
ClientApplication::setError(String const& error, ExceptionDiagnostic const& diagnostic) {
    auto logged = m_root->logger().error("{}\n{}", error, Star::output_exception(diagnostic, true));
    auto displayed = m_errorScreen->set_message(
        Star::format("{}\n{}", error, Star::output_exception(diagnostic, false)));
    auto recovered = recoverToTitle(std::move(logged), std::move(displayed));
    if (!recovered)
        return std::unexpected(recovered.error().with_context(
            Star::format("{}\n{}", error, Star::output_exception(diagnostic, true))));
    return recovered;
}

std::expected<void, StarException> ClientApplication::loadMods() {
    auto service = appController()->userGeneratedContentService();
    auto include = m_root->configuration()
                       .and_then([&](auto config) {
                           return config->get("includeUGC", m_root->settings().includeUGC);
                       })
                       .and_then([](Json j) { return j.to_bool(); });
    if (!include)
        return std::unexpected(std::move(include.error()));
    if (!service || !*include)
        return {};
    StringList directories;
    if (auto logged = m_root->logger().info("Checking for user generated content..."); !logged)
        return std::unexpected(std::move(logged.error()));
    for (auto& id : service->subscribedContentIds()) {
        auto directory = service->contentDownloadDirectory(id);
        if (!directory) {
            if (auto logged =
                    m_root->logger()
                        .warn("User generated content with id '{}' is not available: {}", id,
                              Star::output_exception(ExceptionDiagnostic(directory.error()), true));
                !logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        if (*directory) {
            if (auto logged = m_root->logger().info("Loading mods from user generated content with "
                                                    "id '{}' from directory '{}'",
                                                    id, **directory);
                !logged)
                return std::unexpected(std::move(logged.error()));
            directories.push_back(**directory);
        } else {
            if (auto logged =
                    m_root->logger().warn("User generated content with id '{}' is not available",
                                          id);
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    if (directories.empty())
        return m_root->logger().info("No subscribed user generated content");
    if (auto loaded = m_root->load_mods(directories, false); !loaded)
        return std::unexpected(std::move(loaded.error()));
    auto assets = m_root->assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return {};
}

std::expected<void, StarException> ClientApplication::updateSteamFlatpakWarning(float) {
    if (m_errorScreen->accepted())
        return changeState(MainAppState::Mods);
    return {};
}

std::expected<void, StarException> ClientApplication::updateMods(float dt) {
    m_cinematicOverlay->update(dt);
    auto service = appController()->userGeneratedContentService();
    auto config = m_root->configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto include = (*config)->get("includeUGC", m_root->settings().includeUGC).and_then([](Json j) {
        return j.to_bool();
    });
    if (!include)
        return std::unexpected(std::move(include.error()));
    if (!service || !*include)
        return changeState(MainAppState::Splash);
    if (!m_loggedUGCCheck) {
        if (auto logged = m_root->logger().info("Checking for user generated content updates...");
            !logged)
            return std::unexpected(std::move(logged.error()));
        m_loggedUGCCheck = true;
    }
    auto download = service->triggerContentDownload();
    if (download && *download == UserGeneratedContentService::UGCState::NoDownload)
        return changeState(MainAppState::Splash);
    if (download)
        download = service->triggerContentDownload();
    if (download && *download != UserGeneratedContentService::UGCState::Finished)
        return {};
    const bool downloadFailed = !download;
    if (downloadFailed) {
        // Preserve installed/local-mod recovery without retrying or calling a failed download successful.
        if (auto logged =
                m_root->logger().warn("Could not update subscribed user generated content; loading "
                                      "available installed content: {}",
                                      Star::output_exception(ExceptionDiagnostic(download.error()),
                                                             true));
            !logged)
            return std::unexpected(std::move(logged.error()));
    }
    if (auto logged =
            m_root->logger().info("{}",
                                  downloadFailed
                                      ? "Loading available installed user generated content..."
                                      : "Loading updated user generated content...");
        !logged)
        return std::unexpected(std::move(logged.error()));
    StringList directories;
    for (auto& id : service->subscribedContentIds()) {
        auto directory = service->contentDownloadDirectory(id);
        if (!directory) {
            if (auto logged =
                    m_root->logger()
                        .warn("User generated content with id '{}' is not available: {}", id,
                              Star::output_exception(ExceptionDiagnostic(directory.error()), true));
                !logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        if (*directory) {
            if (auto logged = m_root->logger().info("Loading mods from user generated content with "
                                                    "id '{}' from directory '{}'",
                                                    id, **directory);
                !logged)
                return std::unexpected(std::move(logged.error()));
            directories.push_back(**directory);
        } else {
            if (auto logged =
                    m_root->logger().warn("User generated content with id '{}' is not available",
                                          id);
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    if (directories.empty()) {
        if (auto changed = changeState(MainAppState::Splash); !changed)
            return std::unexpected(std::move(changed.error()));
    } else {
        if (auto logged =
                m_root->logger()
                    .info("{}",
                          downloadFailed
                              ? "Reloading to include available installed user generated content"
                              : "Reloading to include updated user generated content");
            !logged)
            return std::unexpected(std::move(logged.error()));
        if (auto loaded = m_root->load_mods(directories); !loaded)
            return std::unexpected(std::move(loaded.error()));
        // Reload replaces Configuration; write the warning acknowledgement to the new owner.
        config = m_root->configuration();
        if (!config)
            return std::unexpected(std::move(config.error()));
    }
    auto assets = m_root->assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto shown = (*config)->get("modsWarningShown").and_then([](Json j) { return j.opt_bool(); });
    if (!shown)
        return std::unexpected(std::move(shown.error()));
    if (shown->value_or(false))
        return changeState(MainAppState::Splash);
    if (auto saved = (*config)->set("modsWarningShown", true); !saved)
        return std::unexpected(std::move(saved.error()));
    auto message = (*assets)->json("/interface.config:modsWarningMessage").and_then([](Json j) {
        return j.to_string();
    });
    if (!message)
        return std::unexpected(std::move(message.error()));
    if (auto displayed = m_errorScreen->set_message(*message); !displayed)
        return std::unexpected(std::move(displayed.error()));
    return changeState(MainAppState::ModsWarning);
}

std::expected<void, StarException> ClientApplication::updateModsWarning(float) {
    if (m_errorScreen->accepted())
        return changeState(MainAppState::Splash);
    return {};
}

std::expected<void, StarException> ClientApplication::updateSplash(float dt) {
    m_cinematicOverlay->update(dt);
    if (!m_rootLoader.is_running() &&
        (m_cinematicOverlay->completable() || m_cinematicOverlay->completed()))
        return changeState(MainAppState::Title);
    return {};
}

std::expected<void, StarException> ClientApplication::updateError(float) {
    if (m_errorScreen->accepted())
        return changeState(MainAppState::Title);
    return {};
}

std::expected<void, StarException> ClientApplication::updateTitle(float dt) {
    m_cinematicOverlay->update(dt);

    if (auto updated = m_titleScreen->update(dt); !updated)
        return std::unexpected(std::move(updated.error()));
    if (auto mixed = m_mainMixer->update(dt); !mixed)
        return std::unexpected(std::move(mixed.error()));
    m_mainMixer->set_speed(m_root->timing().timeScale);

    auto& app = appController();
    auto active = m_titleScreen->text_input_active();
    if (!active)
        return std::unexpected(std::move(active.error()));
    bool inputActive = *active;
    m_input->set_text_input_active(inputActive);
    if (inputActive) {
        auto widget = m_titleScreen->pane_manager().keyboard_captured_widget();
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        auto area = (*widget)->keyboard_capture_area();
        if (!area)
            return std::unexpected(std::move(area.error()));
        app->setTextArea(*area);
    } else {
        app->setTextArea();
    }
    app->setAcceptingTextInput(inputActive);

    auto p2pNetworkingService = app->p2pNetworkingService();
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
                p2pNetworkingService->setActivityData("Not In Game",
                                                      getStateString(
                                                          m_titleScreen->current_state()),
                                                      0, {});
            !activity)
            return std::unexpected(std::move(activity.error()));
    }

    if (m_titleScreen->current_state() == TitleState::StartSinglePlayer) {
        return changeState(MainAppState::SinglePlayer);

    } else if (m_titleScreen->current_state() == TitleState::StartMultiPlayer) {
        if (!m_pendingMultiPlayerConnection ||
            std::holds_alternative<HostAddressWithPort>(m_pendingMultiPlayerConnection->server)) {
            auto host_text = m_titleScreen->multi_player_address().trim();
            if (!host_text)
                return std::unexpected(std::move(host_text.error()));
            auto port_text = m_titleScreen->multi_player_port().trim();
            if (!port_text)
                return std::unexpected(std::move(port_text.error()));
            auto config = m_root->configuration();
            if (!config)
                return std::unexpected(std::move(config.error()));
            if (port_text->empty()) {
                auto configured = (*config)->get("gameServerPort");
                if (!configured)
                    return std::unexpected(std::move(configured.error()));
                auto default_port = configured->to_uint();
                if (!default_port)
                    return m_titleScreen
                        ->show_connection_error("port", "Default port is invalid. Enter a port.");
                *port_text = Star::to_string(*default_port);
            }
            auto port = HostAddressWithPort::parse_port(port_text->utf8());
            if (!port) {
                if (auto warned = m_root->logger().warn("Invalid multiplayer port: {}", *port_text);
                    !warned)
                    return warned;
                return m_titleScreen
                    ->show_connection_error("port", "Port must be a number from 0 to 65535.");
            }
            auto address = HostAddressWithPort::lookup(*host_text, *port);
            if (!address) {
                if (auto warned =
                        m_root->logger().warn_exception("Could not resolve server address",
                                                        ExceptionDiagnostic(address.error()));
                    !warned)
                    return warned;
                return m_titleScreen->show_connection_error("address",
                                                            "Could not resolve server address.");
            }
            m_pendingMultiPlayerConnection =
                PendingMultiPlayerConnection{.server = *address,
                                             .account = m_titleScreen->multi_player_account(),
                                             .password = m_titleScreen->multi_player_password(),
                                             .forceLegacy =
                                                 m_titleScreen->multi_player_force_legacy()};
            if (auto saved = (*config)->set_path("title.multiPlayerAddress",
                                                 m_titleScreen->multi_player_address());
                !saved)
                return std::unexpected(std::move(saved.error()));
            if (auto saved = (*config)->set_path("title.multiPlayerPort",
                                                 m_titleScreen->multi_player_port());
                !saved)
                return std::unexpected(std::move(saved.error()));
            if (auto saved = (*config)->set_path("title.multiPlayerAccount",
                                                 m_titleScreen->multi_player_account());
                !saved)
                return std::unexpected(std::move(saved.error()));
            if (auto saved = (*config)->set_path("title.multiPlayerForceLegacy",
                                                 m_titleScreen->multi_player_force_legacy());
                !saved)
                return std::unexpected(std::move(saved.error()));
        }
        return changeState(MainAppState::MultiPlayer);
    } else if (m_titleScreen->current_state() == TitleState::Quit) {
        return changeState(MainAppState::Quit);
    }
    return {};
}

std::expected<void, StarException> ClientApplication::update_running(float dt) {
    auto& app = appController();
    auto worldClient = m_universeClient->world_client();
    auto p2pNetworkingService = app->p2pNetworkingService();
    auto configResult = m_root->configuration();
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
        std::make_pair(m_universeClient->players(), m_universeClient->max_players());

    if (m_state == MainAppState::MultiPlayer) {
        if (p2pNetworkingService) {
            p2pNetworkingService->setAcceptingP2PConnections(false);
            auto join = clientP2PJoinable && m_currentRemoteJoin
                            ? p2pNetworkingService->setJoinRemote(*m_currentRemoteJoin)
                            : p2pNetworkingService->setJoinUnavailable();
            if (!join)
                return std::unexpected(std::move(join.error()));
        }
    } else {
        m_universeServer->set_listening_tcp(clientIPJoinable);
        if (p2pNetworkingService) {
            p2pNetworkingService->setAcceptingP2PConnections(clientP2PJoinable);
            if (clientP2PJoinable) {
                if (auto join = p2pNetworkingService->setJoinLocal(m_universeServer->max_clients());
                    !join)
                    return std::unexpected(std::move(join.error()));
            } else {
                if (auto join = p2pNetworkingService->setJoinUnavailable(); !join)
                    return std::unexpected(std::move(join.error()));
                party = {};
            }
        }
    }

    if (p2pNetworkingService) {
        auto getActivityDetail = [&](String const& tag) -> std::expected<String, StarException> {
            if (tag == "playerName")
                return m_player->name().transform(
                    [](String name) { return text::strip_escape_codes(name); });
            if (tag == "playerHealth")
                return Star::to_string(m_player->health());
            if (tag == "playerMaxHealth")
                return m_player->max_health().transform(
                    [](float value) { return Star::to_string(value); });
            if (tag == "playerEnergy")
                return m_player->energy().transform(
                    [](float value) { return Star::to_string(value); });
            if (tag == "playerMaxEnergy")
                return m_player->max_energy().transform(
                    [](float value) { return Star::to_string(value); });
            if (tag == "playerBreath")
                return Star::to_string(m_player->breath());
            if (tag == "playerMaxBreath")
                return m_player->max_breath().transform(
                    [](float value) { return Star::to_string(value); });
            if (tag == "playerXPos")
                return Star::to_string(std::round(m_player->position().x()));
            if (tag == "playerYPos")
                return Star::to_string(std::round(m_player->position().y()));
            if (tag == "worldName") {
                if (std::holds_alternative<ClientShipWorldId>(
                        m_universeClient->client_context()->player_world_id()))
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
        if (!m_observedActivityDetails || m_observedDiscord != object) {
            auto value = object ? object->value("activityDetails") : Json();
            if (!m_observedActivityDetails || value != *m_observedActivityDetails) {
                m_activityDetails = std::monostate{};
                if (value.is_type(Json::Type::String))
                    m_activityDetails = *value.string_ptr();
                else if (value.is_type(Json::Type::Array)) {
                    if (auto tags = json_to_string_list(value))
                        m_activityDetails = std::move(*tags);
                }
                if (std::holds_alternative<std::monostate>(m_activityDetails)) {
                    if (auto logged = logger().warn("Ignoring discord.activityDetails: expected a "
                                                    "string or an array of strings");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                }
                m_observedActivityDetails = std::move(value);
            }
            m_observedDiscord = std::move(object);
        }

        String finalDetails;
        if (auto tags = std::get_if<StringList>(&m_activityDetails)) {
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
        } else if (auto text = std::get_if<std::shared_ptr<String const>>(&m_activityDetails)) {
            auto details = (*text)->lookup_tags(getActivityDetail);
            if (!details)
                return std::unexpected(std::move(details.error()));
            finalDetails = std::move(*details);
        }
        if (auto activity = p2pNetworkingService->setActivityData("In Game", finalDetails.utf8(),
                                                                  m_timeSinceJoin, party);
            !activity)
            return std::unexpected(std::move(activity.error()));
    }

    auto focused = m_mainInterface->input_focus();
    if (!focused)
        return std::unexpected(std::move(focused.error()));
    if (!*focused && !m_cinematicOverlay->suppress_input()) {
        // Events and bindings are stable during this gameplay-input interval.
        // Resolve each event once, after UI focus/consumption and any rebinding,
        // and discard both snapshots before the next input/update dispatch.
        auto resolveActions = [&](List<KeyDownEvent> const& events) {
            std::bitset<std::to_underlying(InterfaceAction::Count)> actions;
            for (auto const& event : events) {
                for (auto action : m_guiContext->actions(event))
                    actions[std::to_underlying(action)] = true;
            }
            return actions;
        };
        auto heldActions = resolveActions(m_heldKeyEvents);
        auto edgeActions = resolveActions(m_edgeKeyEvents);
        auto is_action_taken = [&](InterfaceAction action) {
            return heldActions[std::to_underlying(action)];
        };
        auto is_action_taken_edge = [&](InterfaceAction action) {
            return edgeActions[std::to_underlying(action)];
        };

        m_player->set_shifting(is_action_taken(InterfaceAction::PlayerShifting));

        if (is_action_taken(InterfaceAction::PlayerRight))
            m_player->move_right();
        if (is_action_taken(InterfaceAction::PlayerLeft))
            m_player->move_left();
        if (is_action_taken(InterfaceAction::PlayerUp))
            m_player->move_up();
        if (is_action_taken(InterfaceAction::PlayerDown))
            m_player->move_down();
        if (is_action_taken(InterfaceAction::PlayerJump))
            m_player->jump();

        if (is_action_taken(InterfaceAction::PlayerTechAction1)) {
            if (auto special = m_player->special(1); !special)
                return std::unexpected(std::move(special.error()));
        }
        if (is_action_taken(InterfaceAction::PlayerTechAction2)) {
            if (auto special = m_player->special(2); !special)
                return std::unexpected(std::move(special.error()));
        }
        if (is_action_taken(InterfaceAction::PlayerTechAction3)) {
            if (auto special = m_player->special(3); !special)
                return std::unexpected(std::move(special.error()));
        }

        if (is_action_taken_edge(InterfaceAction::PlayerInteract))
            m_player->begin_trigger();
        else if (!is_action_taken(InterfaceAction::PlayerInteract))
            m_player->end_trigger();

        if (is_action_taken_edge(InterfaceAction::PlayerDropItem)) {
            if (auto dropped = m_player->drop_item(); !dropped)
                return std::unexpected(std::move(dropped.error()));
        }

        if (is_action_taken_edge(InterfaceAction::EmoteBlabbering))
            m_player->add_emote(HumanoidEmote::Blabbering);
        if (is_action_taken_edge(InterfaceAction::EmoteShouting))
            m_player->add_emote(HumanoidEmote::Shouting);
        if (is_action_taken_edge(InterfaceAction::EmoteHappy))
            m_player->add_emote(HumanoidEmote::Happy);
        if (is_action_taken_edge(InterfaceAction::EmoteSad))
            m_player->add_emote(HumanoidEmote::Sad);
        if (is_action_taken_edge(InterfaceAction::EmoteNeutral))
            m_player->add_emote(HumanoidEmote::Neutral);
        if (is_action_taken_edge(InterfaceAction::EmoteLaugh))
            m_player->add_emote(HumanoidEmote::Laugh);
        if (is_action_taken_edge(InterfaceAction::EmoteAnnoyed))
            m_player->add_emote(HumanoidEmote::Annoyed);
        if (is_action_taken_edge(InterfaceAction::EmoteOh))
            m_player->add_emote(HumanoidEmote::Oh);
        if (is_action_taken_edge(InterfaceAction::EmoteOooh))
            m_player->add_emote(HumanoidEmote::Oooh);
        if (is_action_taken_edge(InterfaceAction::EmoteBlink))
            m_player->add_emote(HumanoidEmote::Blink);
        if (is_action_taken_edge(InterfaceAction::EmoteWink))
            m_player->add_emote(HumanoidEmote::Wink);
        if (is_action_taken_edge(InterfaceAction::EmoteEat))
            m_player->add_emote(HumanoidEmote::Eat);
        if (is_action_taken_edge(InterfaceAction::EmoteSleep))
            m_player->add_emote(HumanoidEmote::Sleep);

        if (int newZoomDirection = static_cast<int>(m_input->bind_held("opensb", "zoomIn")) -
                                   static_cast<int>(m_input->bind_held("opensb", "zoomOut")))
            m_cameraZoomDirection = newZoomDirection;
    }
    if (m_cameraZoomDirection != 0) {
        const float threshold = 0.01f;
        bool goingIn = m_cameraZoomDirection == 1;
        float curZoom = m_guiContext->render_preferences().zoomLevel,
              newZoom =
                  std::max(1.f,
                           curZoom *
                               std::powf(1.f + static_cast<float>(m_cameraZoomDirection) * 0.5f,
                                         std::min(1.f, dt * 5.f))),
              intZoom = std::max(1.f, (goingIn ? std::floor(curZoom) : std::ceil(curZoom)) +
                                          m_cameraZoomDirection);
        bool pastInt = goingIn ? newZoom + threshold > intZoom : newZoom - threshold < intZoom;
        if (pastInt) {
            float intNewZoom = goingIn ? std::ceil(newZoom) : std::floor(newZoom);
            newZoom = std::lerp(intZoom, intNewZoom,
                                std::clamp(std::abs(intZoom - newZoom) - 1.f, 0.f, 1.f));
            m_cameraZoomDirection = 0;
        }
        newZoom = std::min(1000000.f, newZoom);
        if (auto saved = config->set("zoomLevel", newZoom); !saved)
            return std::unexpected(std::move(saved.error()));
        m_guiContext->render_preferences().zoomLevel = newZoom;
    }

    if (m_controllerInput && m_controllerLeftStick.magnitude_squared() > 0.01f)
        m_player->set_move_vector(m_controllerLeftStick);
    else
        m_player->set_move_vector(Vec2F());

    m_voice->set_input(m_input->bind_held("opensb", "pushToTalk"));
    DataStreamBuffer voiceData;
    voiceData.set_byte_order(ByteOrder::LittleEndian);
    auto voice = m_voice->send(voiceData, 5000);
    if (!voice)
        return std::unexpected(std::move(voice.error()));
    bool needstoSendVoice = *voice;

    auto checkDisconnection = [app = std::ref(*this)]() -> std::expected<bool, StarException> {
        if (!app.get().m_universeClient->is_connected()) {
            app.get().m_cinematicOverlay->stop();
            String errMessage;
            if (auto disconnectReason = app.get().m_universeClient->disconnect_reason())
                errMessage = Star::
                    format("You were disconnected from the server for the following reason:\n{}",
                           *disconnectReason);
            else
                errMessage = "Client-server connection no longer valid!";
            if (auto displayed = app.get().setError(errMessage); !displayed)
                return std::unexpected(std::move(displayed.error()));
            if (auto changed = app.get().changeState(MainAppState::Title); !changed)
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
    if (auto updated = m_mainInterface->pre_update(dt); !updated)
        return std::unexpected(std::move(updated.error()));
    if (auto updated = m_universeClient->update(dt); !updated)
        return std::unexpected(std::move(updated.error()));
    disconnected = checkDisconnection();
    if (!disconnected)
        return std::unexpected(std::move(disconnected.error()));
    if (*disconnected)
        return {};

    if (worldClient) {
        m_worldPainter->update(dt);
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
                    auto speaker = m_voice->speaker(*owner);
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
                        m_voice->receive(*speaker, view.substr(VOICE_BROADCAST_PREFIX.utf8_size()));
                    if (!received)
                        return std::unexpected(std::move(received.error()));
                }
                return true;
            };
        }

        if (worldClient->in_world()) {
            if (needstoSendVoice) {
                auto signature = m_root->identity().sign(voiceData.span());
                std::string broadcast("data\0voice\0", sizeof("data\0voice\0") - 1);
                broadcast.reserve((sizeof("data\0voice\0") - 1) + signature.size() +
                                  voiceData.size());
                broadcast.append(signature.begin(), signature.end());
                auto voiceBytes = voiceData.span();
                broadcast.append(voiceBytes.begin(), voiceBytes.end());
                worldClient->send_secret_broadcast(broadcast, true,
                                                   false);  // Packet queueing is nonfallible.
            }
            if (auto mainPlayer = m_universeClient->main_player()) {
                auto localSpeaker = m_voice->local_speaker();
                localSpeaker->position = mainPlayer->position();
                localSpeaker->entityId = mainPlayer->entity_id();
                auto name = mainPlayer->name();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                localSpeaker->name = std::move(*name);
            }
            m_voice->set_local_speaker(worldClient->connection());
        }
        worldClient->set_interactive_highlight_mode(isHeldActionTaken(InterfaceAction::ShowLabels));
    }
    if (auto camera = updateCamera(dt); !camera)
        return std::unexpected(std::move(camera.error()));

    m_cinematicOverlay->update(dt);
    if (auto updated = m_mainInterface->update(dt); !updated)
        return std::unexpected(std::move(updated.error()));
    if (auto mixed = m_mainMixer->update(dt, m_cinematicOverlay->mute_sfx(),
                                         m_cinematicOverlay->mute_music());
        !mixed)
        return std::unexpected(std::move(mixed.error()));
    m_mainMixer->set_speed(m_root->timing().timeScale);

    auto active = m_mainInterface->text_input_active();
    if (!active)
        return std::unexpected(std::move(active.error()));
    bool inputActive = *active;
    m_input->set_text_input_active(inputActive);
    if (inputActive) {
        auto widget = m_mainInterface->pane_manager().keyboard_captured_widget();
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        auto area = (*widget)->keyboard_capture_area();
        if (!area)
            return std::unexpected(std::move(area.error()));
        app->setTextArea(*area);
    } else {
        app->setTextArea();
    }
    app->setAcceptingTextInput(inputActive);

    auto interactions = m_player->pull_interact_actions();
    if (!interactions)
        return std::unexpected(std::move(interactions.error()));
    for (auto& interact_action : *interactions) {
        if (auto handled = m_mainInterface->handle_interact_action(std::move(interact_action));
            !handled)
            return std::unexpected(std::move(handled.error()));
    }

    if (m_universeServer) {
        if (auto p2pNetworkingService = app->p2pNetworkingService()) {
            for (auto& p2pClient : p2pNetworkingService->acceptP2PConnections()) {
                auto socket = P2PPacketSocket::open(m_root->logger(), std::move(p2pClient));
                if (!socket)
                    return std::unexpected(std::move(socket.error()));
                if (auto added =
                        m_universeServer->add_client(UniverseConnection(std::move(*socket)));
                    !added)
                    return std::unexpected(std::move(added.error()));
            }
        }

        auto paused = m_mainInterface->pause_requested();
        if (!paused)
            return std::unexpected(std::move(paused.error()));
        if (auto pause = m_universeServer->set_pause(*paused); !pause)
            return std::unexpected(std::move(pause.error()));
    }

    auto aimResult = m_player->aim_position();
    if (!aimResult)
        return std::unexpected(std::move(aimResult.error()));
    Vec2F aimPosition = *aimResult;
    float fps = app->renderFps();
    m_root->log_map().set("client_render_rate", Star::format("{:4.2f} FPS ({:4.2f}ms)", fps,
                                                             (1.0f / app->renderFps()) * 1000.0f));
    m_root->log_map().set("client_update_rate", Star::format("{:4.2f}Hz", app->updateRate()));
    if (m_mainInterface->is_debug_displayed()) {
        auto const& frame = frameTimings();
        m_root->log_map().set("client_frame_previous",
                              Star::format("{}us; events={}us; updates={}us/{}; throttle={}us",
                                           frame.total, frame.events, frame.updates,
                                           frame.updateCount, frame.throttle));
        m_root->log_map()
            .set("client_frame_submission",
                 Star::format("render={}us; finish={}us; ImGui={}us; present={}us (CPU, not GPU)",
                              frame.render, frame.finish, frame.gui, frame.present));
    }
    m_root->log_map().set("player_pos",
                          Star::format("[ ^#f45;{:4.2f}^reset;, ^#49f;{:4.2f}^reset; ]",
                                       m_player->position()[0], m_player->position()[1]));
    m_root->log_map().set("player_vel",
                          Star::format("[ ^#f45;{:4.2f}^reset;, ^#49f;{:4.2f}^reset; ]",
                                       m_player->velocity()[0], m_player->velocity()[1]));
    m_root->log_map().set("player_aim",
                          Star::format("[ ^#f45;{:4.2f}^reset;, ^#49f;{:4.2f}^reset; ]",
                                       aimPosition[0], aimPosition[1]));
    if (auto world = m_universeClient->world_client()) {
        auto aim = Vec2I::floor(aimPosition);
        m_root->log_map().set("tile_liquid_level", Star::to_string(world->liquid_level(aim).level));
        m_root->log_map().set("tile_dungeon_id",
                              world->is_tile_protected(aim)
                                  ? Star::format("^red;{}", world->dungeon_id(aim))
                                  : Star::to_string(world->dungeon_id(aim)));
    }

    if (m_mainInterface->current_state() == MainInterface::ReturnToTitle)
        return changeState(MainAppState::Title);
    return {};
}

bool ClientApplication::isHeldActionTaken(InterfaceAction action) const {
    // Labels and camera controls are queried outside the gameplay-focus interval.
    for (auto const& keyEvent : m_heldKeyEvents) {
        if (m_guiContext->actions(keyEvent).contains(action))
            return true;
    }
    return false;
}

std::expected<void, StarException> ClientApplication::updateCamera(float dt) {
    if (!m_universeClient->world_client())
        return {};

    WorldCamera& camera = m_worldPainter->camera();
    camera.begin_update();
    camera.set_screen_size(Application::renderer()->screenSize());
    camera.set_target_pixel_ratio(m_guiContext->render_preferences().zoomLevel);
    camera.update(dt);

    if (m_mainInterface->fixed_camera() || dt <= 0.0f) {
        m_universeClient->world_client()->set_client_window(camera.world_tile_rect());
        return {};
    }

    auto assetsResult = m_root->assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = *assetsResult;

    const float triggerRadius = 100.0f;
    const float deadzone = 0.1f;
    const float panFactor = 1.5f;
    float cameraSpeedFactor = 30.0f / m_guiContext->render_preferences().cameraSpeedFactor;
    cameraSpeedFactor /= (dt * 60.f);

    auto cameraPosition = m_player->camera_position();
    if (!cameraPosition)
        return std::unexpected(std::move(cameraPosition.error()));
    auto playerCameraPosition = *cameraPosition;

    if (isHeldActionTaken(InterfaceAction::CameraShift)) {
        m_snapBackCameraOffset = false;
        m_cameraOffsetDownTime += dt;
        Vec2F aim = m_universeClient->world_client()
                        ->geometry()
                        .diff(m_mainInterface->cursor_world_position(), playerCameraPosition);

        float magnitude = aim.magnitude() / (triggerRadius / camera.pixel_ratio());
        if (magnitude > deadzone) {
            float cameraXOffset = aim.x() / magnitude;
            float cameraYOffset = aim.y() / magnitude;
            magnitude = (magnitude - deadzone) / (1.0 - deadzone);
            if (magnitude > 1)
                magnitude = 1;
            cameraXOffset *= magnitude * 0.5f * camera.pixel_ratio() * panFactor;
            cameraYOffset *= magnitude * 0.5f * camera.pixel_ratio() * panFactor;
            m_cameraXOffset =
                (m_cameraXOffset * (cameraSpeedFactor - 1.0) + cameraXOffset) / cameraSpeedFactor;
            m_cameraYOffset =
                (m_cameraYOffset * (cameraSpeedFactor - 1.0) + cameraYOffset) / cameraSpeedFactor;
        }
    } else {
        if (m_cameraOffsetDownTime > 0.0f && m_cameraOffsetDownTime < 0.333333f)
            m_snapBackCameraOffset = true;
        if (m_snapBackCameraOffset) {
            m_cameraXOffset = (m_cameraXOffset * (cameraSpeedFactor - 1.0)) / cameraSpeedFactor;
            m_cameraYOffset = (m_cameraYOffset * (cameraSpeedFactor - 1.0)) / cameraSpeedFactor;
        }
        m_cameraOffsetDownTime = 0.f;
    }
    Vec2F newCameraPosition;

    newCameraPosition.set_x(playerCameraPosition.x());
    newCameraPosition.set_y(playerCameraPosition.y());

    auto baseCamera = newCameraPosition;

    auto smoothRadius = assets->json("/interface.config:cameraSmoothRadius").and_then([](Json j) {
        return j.to_float();
    });
    if (!smoothRadius)
        return std::unexpected(std::move(smoothRadius.error()));
    const float cameraSmoothRadius = *smoothRadius;
    auto smoothFactor = assets->json("/interface.config:cameraSmoothFactor").and_then([](Json j) {
        return j.to_float();
    });
    if (!smoothFactor)
        return std::unexpected(std::move(smoothFactor.error()));
    const float cameraSmoothFactor = *smoothFactor;

    auto cameraSmoothDistance = m_universeClient->world_client()
                                    ->geometry()
                                    .diff(m_cameraPositionSmoother, newCameraPosition)
                                    .magnitude();
    if (cameraSmoothDistance > cameraSmoothRadius) {
        auto cameraDelta =
            m_universeClient->world_client()->geometry().diff(m_cameraPositionSmoother,
                                                              newCameraPosition);
        m_cameraPositionSmoother =
            newCameraPosition + cameraDelta.normalized() * cameraSmoothRadius;
        m_cameraSmoothDelta = {};
    }

    auto cameraDelta = m_universeClient->world_client()->geometry().diff(m_cameraPositionSmoother,
                                                                         newCameraPosition);
    auto deadzoneValue =
        assets->json("/interface.config:cameraSmoothDeadzone").and_then([](Json j) {
            return j.to_float();
        });
    if (!deadzoneValue)
        return std::unexpected(std::move(deadzoneValue.error()));
    if (cameraDelta.magnitude() > *deadzoneValue)
        newCameraPosition =
            newCameraPosition + cameraDelta * (cameraSmoothFactor - 1.0) / cameraSmoothFactor;
    m_cameraPositionSmoother = newCameraPosition;

    newCameraPosition.set_x(newCameraPosition.x() + m_cameraXOffset / camera.pixel_ratio());
    newCameraPosition.set_y(newCameraPosition.y() + m_cameraYOffset / camera.pixel_ratio());

    auto smoothDelta = newCameraPosition - baseCamera;

    m_worldPainter->setCameraPosition(m_universeClient->world_client()->geometry(),
                                      baseCamera + (smoothDelta + m_cameraSmoothDelta) * 0.5f);
    m_cameraSmoothDelta = smoothDelta;

    m_universeClient->world_client()->set_client_window(camera.world_tile_rect());
    return {};
}

}  // namespace Star

#if defined STAR_SYSTEM_WINDOWS

int __stdcall WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    auto report_startup_failure = [](Star::String const& diagnostic) {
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
        constexpr wchar_t digits[] = L"0123456789ABCDEF";
        for (unsigned char byte : diagnostic.utf8()) {
            if ((byte >= 0x20 && byte < 0x7f) || byte == '\n' || byte == '\r' || byte == '\t') {
                escaped.push_back(static_cast<wchar_t>(byte));
            } else {
                escaped.append(L"\\x");
                escaped.push_back(digits[byte >> 4]);
                escaped.push_back(digits[byte & 0xf]);
            }
        }
        MessageBoxW(nullptr, escaped.c_str(), L"Asterbound startup error", MB_OK | MB_ICONERROR);
    };
    if (IsDebuggerPresent() && AllocConsole()) {
        if ((::_fileno(stdout) < 0 && !std::freopen("CONOUT$", "w", stdout)) ||
            (::_fileno(stderr) < 0 && !std::freopen("CONOUT$", "w", stderr))) {
            report_startup_failure("Could not attach the debugger console output");
            return 1;
        }
    }
    auto nativeRuntime =
        Star::NativeRuntime::create(Star::NativeRuntime::StandardStreams::Optional);
    if (!nativeRuntime) {
        report_startup_failure(
            Star::format("Client native initialization failed: {}",
                         Star::output_exception(Star::ExceptionDiagnostic(nativeRuntime.error()),
                                                true)));
        return 1;
    }
    int nArgs;
    LPWSTR* argsList = CommandLineToArgvW(GetCommandLineW(), &nArgs);
    if (!argsList) {
        auto error = GetLastError();
        report_startup_failure(
            Star::format("Could not read Windows command line: Windows error {}", error));
        return 1;
    }
    std::unique_ptr<void, decltype(&LocalFree)> argsOwner(argsList, &LocalFree);
    Star::StringList args;
    args.reserve(static_cast<std::size_t>(nArgs));
    for (int i = 0; i < nArgs; ++i) {
        auto arg = Star::String::from_wstring(argsList[i]);
        if (!arg) {
            report_startup_failure(
                Star::format("Invalid Windows command line: {}",
                             Star::output_exception(Star::ExceptionDiagnostic(arg.error()), true)));
            return 1;
        }
        args.push_back(std::move(*arg));
    }
    unsigned long exceptionStackSize = 131072;
    SetThreadStackGuarantee(&exceptionStackSize);
    return Star::runMainApplication(std::make_unique<Star::ClientApplication>(), std::move(args));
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
    return Star::runMainApplication(std::make_unique<Star::ClientApplication>(),
                                    Star::native_arguments(argc, argv));
}
#endif
