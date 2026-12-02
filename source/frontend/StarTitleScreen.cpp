import std;
import star.memory;
import star.format;
import star.output_proxy;
import star.json;
import star.xx_hash;
import star.json_extra;
import star.id_map;
import star.ordered_map;
import star.rect;
import star.vector;
import star.game_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.string;
import star.byte_array;
import star.encode;
import star.casting;
import star.input_event;
import star.font;
import star.text;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.lua;
import star.image;
import star.strong_typedef;
import star.interpolation;
import star.perlin;
import star.random_point;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.ordered_set;
import star.data_stream_devices;

typedef struct ZSTD_CCtx_s ZSTD_CCtx;
typedef struct ZSTD_DCtx_s ZSTD_DCtx;
typedef ZSTD_DCtx ZSTD_DStream;
typedef ZSTD_CCtx ZSTD_CStream;
import star.zstd_compression;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.rpc_promise;
import star.a_star;
import star.periodic_function;

import star.lua_root;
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
import star.host_address;
import star.chat_types;
import star.warping;
import star.item_descriptor;
import star.quest_descriptor;
import star.ai_types;
import star.socket;
import star.tcp;
import star.tile_sector_array;
import star.world_layout;
import star.tile_modification;
import star.interaction_types;
import star.wiring;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.net_packet_socket;
import star.universe_connection;
import star.world_structure;
import star.chat_action;
import star.entity_rendering;
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.weather;
import star.world_client;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe
import star.universe_client;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.interface_cursor;
import star.ambient;
import star.title_screen;
import star.release_check;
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
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.pane;
import star.game_timers;
import star.pane_manager;
import star.button_group;
import star.button_widget;
import star.list_widget;
import star.label_widget;

import star.uuid;

import star.char_selection;

import star.char_creation;
import star.text_box_widget;
import star.canvas_widget;
import star.widget_lua_bindings;

import star.configuration;

import star.registered_pane_manager;

import star.main_interface_types;

import star.options_menu;

import star.mods_menu;
import star.tile_damage;
import star.plant_database;
import star.parallax;
import star.collision_block;
import star.liquid_types;
import star.collision_generator;
import star.world_tiles;
import star.entity_rendering_types;
import star.sky_render_data;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.environment_painter;
import star.sky_parameters;

import star.celestial_database;

import star.player_storage;
import star.sky;

namespace Star {
namespace {

StringList titleTracks(Json const& music, String const& phase) {
    StringList result;
    auto group = music.find(phase);
    if (!group || !*group)
        return result;
    auto config = (*group)->get().find("tracks");
    if (!config || !*config) {
        if (!config)
            EmergencyLog::warn("Ignoring invalid {} title playlist: {}", phase,
                               config.error().what());
        return result;
    }
    auto tracks = (*config)->get().array_ptr();
    if (!tracks) {
        EmergencyLog::warn("Ignoring invalid {} title playlist: {}", phase, tracks.error().what());
        return result;
    }
    result.reserve((*tracks)->size());
    for (auto const& value : **tracks) {
        if (auto path = value.string_ptr())
            result.push_back(AssetPath::relative_to("/", **path));
        else
            EmergencyLog::warn("Skipping invalid track in {} title playlist: {}", phase,
                               path.error().what());
    }
    return result;
}

}  // namespace

TitleScreen::TitleScreen(GuiContext& context, std::shared_ptr<PlayerStorage> player_storage,
                         std::shared_ptr<Mixer> mixer)
    : m_guiContext(context),
      m_titleState(TitleState::Quit),
      m_player_storage(std::move(player_storage)),
      m_skipMultiPlayerConnection(false),
      m_forceLegacy(false),
      m_mixer(std::move(mixer)),
      m_music_track_manager(context.root()) {}

TitleScreen::~TitleScreen() {
    if (auto r = close(); !r)
        EmergencyLog::error("Error closing title screen: {}",
                            Star::output_exception(ExceptionDiagnostic(r.error()), true));
}

std::expected<void, StarException> TitleScreen::close() {
    if (m_updateState == StandaloneUpdateState::Preparing) {
        if (auto const& controller = m_guiContext.applicationController())
            controller->cancelStandaloneUpdate();
        m_updateState = StandaloneUpdateState::Unsupported;
    }
    if (auto menu = m_optionsMenu.lock())
        menu->detachInterface();
    m_optionsMenu.reset();
    std::optional<StarException> error;
    if (m_scriptComponent) {
        if (auto r = recover_lua_script_error(m_scriptComponent->uninit()); !r)
            error = std::move(r.error());
        m_scriptComponent.reset();
    }
    if (m_celestial_database) {
        if (auto r = m_celestial_database->close(); !r) {
            if (error)
                error =
                    StarException(Star::format("Title celestial cleanup failed: {}",
                                               Star::print_exception(ExceptionDiagnostic(r.error()),
                                                                     true)),
                                  ExceptionDiagnostic(*error));
            else
                error = std::move(r.error());
        }
        m_celestial_database.reset();
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<std::shared_ptr<TitleScreen>, StarException>
TitleScreen::create(GuiContext& context, std::shared_ptr<PlayerStorage> player_storage,
                    std::shared_ptr<Mixer> mixer, std::shared_ptr<UniverseClient> client) {
    auto screen = std::shared_ptr<TitleScreen>(
        new TitleScreen(context, std::move(player_storage), std::move(mixer)));
    auto initialized = screen->initialize(std::move(client));
    if (!initialized) {
        auto closed = screen->close();
        if (!closed)
            return std::unexpected(
                StarException(Star::format("Title initialization cleanup failed: {}",
                                           Star::print_exception(ExceptionDiagnostic(
                                                                     closed.error()),
                                                                 true)),
                              ExceptionDiagnostic(initialized.error())));
        return std::unexpected(std::move(initialized.error()));
    }
    return screen;
}

std::expected<void, StarException> TitleScreen::initialize(std::shared_ptr<UniverseClient> client) {
    auto manager = TitlePaneManager::create(m_guiContext);
    if (!manager)
        return std::unexpected(std::move(manager.error()));
    m_paneManager = std::move(*manager);
    auto cursor = InterfaceCursor::create(m_guiContext);
    if (!cursor)
        return std::unexpected(std::move(cursor.error()));
    m_cursor = std::move(*cursor);
    auto database = CelestialMasterDatabase::create(m_guiContext.root());
    if (!database)
        return std::unexpected(std::move(database.error()));
    m_celestial_database = std::move(*database);
    auto randomWorld =
        m_celestial_database
            ->find_random_world(10, 50,
                                [this](CelestialCoordinate const& coordinate)
                                    -> std::expected<bool, StarException> {
                                    auto parameters = m_celestial_database->parameters(coordinate);
                                    if (!parameters)
                                        return std::unexpected(std::move(parameters.error()));
                                    if (!*parameters)
                                        return std::unexpected(StarException(
                                            "Title world has no celestial parameters"));
                                    return is<TerrestrialWorldParameters>(
                                        (**parameters).visitable_parameters());
                                });
    if (!randomWorld)
        return std::unexpected(std::move(randomWorld.error()));
    if (!*randomWorld)
        return std::unexpected(
            StarException("Could not find a terrestrial world for the title screen"));
    auto name = m_celestial_database->name(**randomWorld);
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (*name) {
        if (auto r =
                m_guiContext.root().logger().info("Title world is {} @ CelestialWorld:{}",
                                                  text::strip_escape_codes(**name), **randomWorld);
            !r)
            return std::unexpected(std::move(r.error()));
    }
    auto skyParameters =
        SkyParameters::create(m_guiContext.root(), **randomWorld, m_celestial_database);
    if (!skyParameters)
        return std::unexpected(std::move(skyParameters.error()));
    auto sky = Sky::create(m_guiContext.root(), *skyParameters, true);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    m_skyBackdrop = std::move(*sky);
    if (auto r = initMainMenu(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = initCharSelectionMenu(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = initCharCreationMenu(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = initMultiPlayerMenu(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = initOptionsMenu(std::move(client)); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = initModsMenu(); !r)
        return std::unexpected(std::move(r.error()));
    auto configuration = m_guiContext.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto automatic = (*configuration)->get("checkForUpdates", true).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!automatic)
        EmergencyLog::warn("Not checking for updates automatically: invalid checkForUpdates: {}",
                           automatic.error().what());
    else if (*automatic && m_updateButton)
        m_releaseCheck.start();
    refreshUpdateButton();
    return resetState();
}

std::expected<void, StarException> TitleScreen::renderInit(std::shared_ptr<Renderer> renderer) {
    auto painter = EnvironmentPainter::create(m_guiContext.root(), renderer);
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    m_environmentPainter = std::move(*painter);
    m_renderer = std::move(renderer);
    return {};
}

std::expected<void, StarException> TitleScreen::render(float interpolation) {
    float pixel_ratio = m_guiContext.interfaceScale();
    auto window_size = m_guiContext.windowSize();
    if (!window_size)
        return std::unexpected(std::move(window_size.error()));
    Vec2F screen_size(*window_size);
    auto sky_render_data = m_skyBackdrop->render_data(interpolation);
    float pixel_ratio_basis = screen_size[1] / 1080.0f;
    float star_and_debris_ratio = std::lerp(pixel_ratio_basis * 2.0f, pixel_ratio, 0.0625f);
    float orbiter_and_planet_ratio = std::lerp(pixel_ratio_basis * 3.0f, pixel_ratio, 0.125f);
    if (auto r =
            m_environmentPainter->render_stars(star_and_debris_ratio, screen_size, sky_render_data);
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_environmentPainter->render_debris_fields(star_and_debris_ratio, screen_size,
                                                            sky_render_data);
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_environmentPainter->render_back_orbiters(orbiter_and_planet_ratio, screen_size,
                                                            sky_render_data);
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_environmentPainter->render_planet_horizon(orbiter_and_planet_ratio, screen_size,
                                                             sky_render_data);
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_environmentPainter->render_sky(screen_size, sky_render_data); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_environmentPainter->render_front_orbiters(orbiter_and_planet_ratio, screen_size,
                                                             sky_render_data);
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_renderer->flush(); !r)
        return std::unexpected(std::move(r.error()));
    m_renderer->render(
        renderFlatRect(RectF(0, 0, screen_size[0], screen_size[1]), m_skyBackdropDarken, 0.0f));
    if (auto r = m_renderer->flush(); !r)
        return std::unexpected(std::move(r.error()));
    auto interface_size = m_guiContext.windowInterfaceSize();
    if (!interface_size)
        return std::unexpected(std::move(interface_size.error()));
    auto canvas = m_backgroundMenu->findChild("canvas");
    if (!canvas)
        return std::unexpected(std::move(canvas.error()));
    if (*canvas) {
        (*canvas)->setPosition(Vec2I());
        (*canvas)->setSize(Vec2I(*interface_size));
    }
    if (auto r = recover_lua_script_error(
            m_scriptComponent->invoke("render", JsonObject{{"interfaceScale", interfaceScale()}}));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_renderer->flush(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_backgroundMenu->render(RectI(Vec2I(), Vec2I(*interface_size))); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_paneManager->render(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderCursor(); !r)
        return std::unexpected(std::move(r.error()));
    return m_renderer->flush();
}

std::expected<bool, StarException> TitleScreen::handleInputEvent(InputEvent const& event) {
    if (std::holds_alternative<MouseMoveEvent>(event))
        m_cursorScreenPos = Vec2I(std::get<MouseMoveEvent>(event).mousePosition);
    if (std::holds_alternative<KeyDownEvent>(event) &&
        m_guiContext.actions(event).contains(InterfaceAction::TitleBack)) {
        if (m_paneManager->topPane({PaneLayer::ModalWindow}))
            return m_paneManager->sendInputEvent(event);
        if (auto r = back(); !r)
            return std::unexpected(std::move(r.error()));
        return true;
    }
    return m_paneManager->sendInputEvent(event);
}

std::expected<void, StarException> TitleScreen::update(float dt) {
    if (auto r = m_cursor->update(dt); !r)
        return std::unexpected(std::move(r.error()));
    auto const& controller = m_guiContext.applicationController();
    if (m_releaseCheck.poll() ||
        (m_updateButton && m_releaseCheck.state() == ReleaseCheck::State::Available && controller &&
         m_updateState != controller->standaloneUpdateState()))
        refreshUpdateButton();
    auto size = m_guiContext.windowSize();
    if (!size)
        return std::unexpected(std::move(size.error()));
    Vec2I viewport(Vec2F(*size) / m_guiContext.interfaceScale());
    for (auto const& p : m_rightAnchoredButtons)
        p.first->setPosition(Vec2I(viewport[0], 0) + p.second);
    if (m_titleState == TitleState::Main && m_updateButton) {
        if (auto r = positionUpdateButton(viewport); !r)
            discardUpdateButton(r.error());
    }
    m_mainMenu->determineSizeFromChildren();
    m_backgroundMenu->determineSizeFromChildren();
    m_skyBackdrop->begin_update();
    if (auto r = m_skyBackdrop->update(dt); !r)
        return std::unexpected(std::move(r.error()));
    m_environmentPainter->update(dt);
    if (auto r = m_backgroundMenu->update(dt); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_paneManager->update(dt); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = recover_lua_script_error(m_scriptComponent->update(dt)); !r)
        return std::unexpected(std::move(r.error()));
    if (!finishedState() && (!m_dayMusic.empty() || !m_nightMusic.empty())) {
        auto& tracks = m_skyBackdrop->is_day_time() ? m_dayMusic : m_nightMusic;
        std::size_t failed = npos;
        auto sample = m_music_track_manager.update_tracks(tracks, 0, std::ref(failed));
        if (!sample && failed != npos) {
            // Copy before erasing: the same path may be weighted or used in both playlists.
            auto path = tracks[failed];
            EmergencyLog::warn("Skipping title music '{}': {}", path, sample.error().what());
            for (auto* playlist : {&m_dayMusic, &m_nightMusic})
                playlist->erase(std::remove(playlist->begin(), playlist->end(), path),
                                playlist->end());
            return {};
        }
        if (sample && !*sample)
            return {};
        auto played = [&]() -> std::expected<void, StarException> {
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            (*sample)->set_mixer_group(MixerGroup::Music);
            return m_mixer->play(*sample);
        }();
        if (played) {
            m_current_music_track = std::move(*sample);
        } else {
            EmergencyLog::warn("Disabling title music: {}", played.error().what());
            m_music_track_manager.cancel_all();
            m_current_music_track.reset();
            m_dayMusic.clear();
            m_nightMusic.clear();
        }
    }
    return {};
}

std::expected<bool, StarException> TitleScreen::textInputActive() const {
    return m_paneManager->keyboardCapturedForTextInput();
}

TitleScreen::TitlePaneManager& TitleScreen::paneManager() {
    return *m_paneManager;
}

TitleState TitleScreen::currentState() const {
    return m_titleState;
}

bool TitleScreen::finishedState() const {
    switch (m_titleState) {
        case TitleState::StartSinglePlayer:
        case TitleState::StartMultiPlayer:
        case TitleState::Quit:
            return true;
        default:
            return false;
    }
}

std::expected<void, StarException> TitleScreen::resetState() {
    if (auto r = switchState(TitleState::Main); !r)
        return std::unexpected(std::move(r.error()));
    if (m_current_music_track)
        m_current_music_track->set_volume(1.0f, 4.0f);
    return {};
}

std::expected<void, StarException>
TitleScreen::goToMultiPlayerSelectCharacter(bool skipConnection) {
    m_skipMultiPlayerConnection = skipConnection;
    return switchState(TitleState::MultiPlayerSelectCharacter);
}

std::expected<void, StarException> TitleScreen::showConnectionError(String const& field,
                                                                    String const& message) {
    if (auto shown = switchState(TitleState::MultiPlayerConnect); !shown)
        return shown;
    auto labelled = m_multiPlayerMenu->setLabel("connectionError", message);
    if (!labelled)
        return std::unexpected(std::move(labelled.error()));
    auto widget = m_multiPlayerMenu->fetchChild<TextBoxWidget>(field);
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    if (!*widget)
        return {};
    return (*widget)->focus();
}

void TitleScreen::stop_music() {
    if (m_current_music_track)
        m_current_music_track->stop(8.0f);
}

std::shared_ptr<Player> TitleScreen::currentlySelectedPlayer() const {
    return m_mainAppPlayer;
}

String TitleScreen::multiPlayerAddress() const {
    return m_connectionAddress;
}

std::expected<void, StarException> TitleScreen::setMultiPlayerAddress(String address) {
    auto widget = m_multiPlayerMenu->fetchChild<TextBoxWidget>("address");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto r = (*widget)->setText(address);
    if (!r)
        return std::unexpected(std::move(r.error()));
    m_connectionAddress = std::move(address);
    return {};
}

String TitleScreen::multiPlayerPort() const {
    return m_connectionPort;
}

std::expected<void, StarException> TitleScreen::setMultiPlayerPort(String port) {
    auto widget = m_multiPlayerMenu->fetchChild<TextBoxWidget>("port");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto r = (*widget)->setText(port);
    if (!r)
        return std::unexpected(std::move(r.error()));
    m_connectionPort = std::move(port);
    return {};
}

String TitleScreen::multiPlayerAccount() const {
    return m_account;
}

std::expected<void, StarException> TitleScreen::setMultiPlayerAccount(String account) {
    auto widget = m_multiPlayerMenu->fetchChild<TextBoxWidget>("account");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto r = (*widget)->setText(account);
    if (!r)
        return std::unexpected(std::move(r.error()));
    m_account = std::move(account);
    return {};
}

String TitleScreen::multiPlayerPassword() const {
    return m_password;
}

std::expected<void, StarException> TitleScreen::setMultiPlayerPassword(String password) {
    auto widget = m_multiPlayerMenu->fetchChild<TextBoxWidget>("password");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto r = (*widget)->setText(password);
    if (!r)
        return std::unexpected(std::move(r.error()));
    m_password = std::move(password);
    return {};
}

bool TitleScreen::multiPlayerForceLegacy() const {
    return m_forceLegacy;
}

std::expected<void, StarException> TitleScreen::setMultiPlayerForceLegacy(bool const& forceLegacy) {
    auto widget = m_multiPlayerMenu->fetchChild<ButtonWidget>("legacyCheckbox");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    (*widget)->setChecked(forceLegacy);
    m_forceLegacy = forceLegacy;
    return {};
}

std::expected<void, StarException> TitleScreen::initMainMenu() {
    auto mainMenu = Pane::create(m_guiContext);
    if (!mainMenu)
        return std::unexpected(std::move(mainMenu.error()));
    m_mainMenu = std::move(*mainMenu);
    auto backMenu = Pane::create(m_guiContext);
    if (!backMenu)
        return std::unexpected(std::move(backMenu.error()));
    auto assets = m_guiContext.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/windowconfig/title.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto darken = config->get("skyBackdropDarken").and_then([](Json const& value) {
        return json_to_color(value);
    });
    if (darken)
        m_skyBackdropDarken = darken->to_rgba();
    else
        EmergencyLog::warn("Ignoring title skyBackdropDarken: {}", darken.error().what());
    auto music = config->get("music");
    if (music && music->is_type(Json::Type::Object)) {
        m_dayMusic = titleTracks(*music, "day");
        m_nightMusic = titleTracks(*music, "night");
    } else {
        EmergencyLog::warn("Ignoring title music: expected a playlist object");
    }
    StringMap<WidgetCallbackFunc> buttonCallbacks;
    buttonCallbacks["singleplayer"] = [this](Widget&) {
        return switchState(TitleState::SinglePlayerSelectCharacter);
    };
    buttonCallbacks["multiplayer"] = [this](Widget&) {
        return switchState(TitleState::MultiPlayerSelectCharacter);
    };
    buttonCallbacks["options"] = [this](Widget&) { return switchState(TitleState::Options); };
    buttonCallbacks["quit"] = [this](Widget&) { return switchState(TitleState::Quit); };
    buttonCallbacks["back"] = [this](Widget&) { return back(); };
    buttonCallbacks["mods"] = [this](Widget&) { return switchState(TitleState::Mods); };
    auto buttons = config->get_array("mainMenuButtons");
    if (!buttons)
        return std::unexpected(std::move(buttons.error()));
    for (auto const& buttonConfig : *buttons) {
        auto key = buttonConfig.get_string("key");
        if (!key)
            return std::unexpected(std::move(key.error()));
        auto image = buttonConfig.get_string("button");
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto hover = buttonConfig.get_string("hover");
        if (!hover)
            return std::unexpected(std::move(hover.error()));
        auto offsetConfig = buttonConfig.get("offset");
        if (!offsetConfig)
            return std::unexpected(std::move(offsetConfig.error()));
        auto offset = json_to_vec2i(*offsetConfig);
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        auto callback = buttonCallbacks.get(*key);
        if (!callback)
            return std::unexpected(std::move(callback.error()));
        auto rightAnchored = buttonConfig.get_bool("rightAnchored", false);
        if (!rightAnchored)
            return std::unexpected(std::move(rightAnchored.error()));
        auto button = ButtonWidget::create(m_guiContext, callback->get(), *image, *hover, "", "");
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (*key == "mods")
            m_modsButton = *button;
        (*button)->setPosition(*offset);
        if (*rightAnchored)
            m_rightAnchoredButtons.push_back({*button, *offset});
        if (auto r = (*key == "back" ? *backMenu : m_mainMenu)->addChild(*key, *button); !r)
            return std::unexpected(std::move(r.error()));
    }
    GuiReader reader(m_guiContext);
    reader.registerCallback("updates", [this](Widget&) -> std::expected<void, StarException> {
        if (m_releaseCheck.state() == ReleaseCheck::State::Available) {
            auto const& controller = m_guiContext.applicationController();
            if (controller &&
                controller->standaloneUpdateState() != StandaloneUpdateState::Unsupported) {
                controller->startStandaloneUpdate(m_releaseCheck.latest_version());
                refreshUpdateButton();
                return {};
            }
            refreshUpdateButton(!controller || !controller->openReleasePage());
            return {};
        }
        if (m_releaseCheck.state() != ReleaseCheck::State::Checking)
            m_releaseCheck.start();
        refreshUpdateButton();
        return {};
    });
    auto updateLayout = (*assets)->json("/interface/title/updatebutton.config");
    auto update = [&]() -> std::expected<void, StarException> {
        if (!updateLayout)
            return std::unexpected(std::move(updateLayout.error()));
        // Build off-menu so that even a partially constructed optional layout cannot
        // cover the main menu's input targets on failure.
        auto staging = Pane::create(m_guiContext);
        if (!staging)
            return std::unexpected(std::move(staging.error()));
        if (auto r = reader.construct(*updateLayout, **staging); !r)
            return r;
        auto button = (*staging)->requireChild<ButtonWidget>("updates");
        if (!button)
            return std::unexpected(std::move(button.error()));
        while ((*staging)->numChildren()) {
            auto child = (*staging)->getChildNum(0);
            if (!child)
                return std::unexpected(std::move(child.error()));
            if (auto r = m_mainMenu->addChild((*child)->name(), *child); !r)
                return r;
        }
        m_updateButton = std::move(*button);
        return {};
    }();
    if (!update)
        discardUpdateButton(update.error());
    m_mainMenu->setAnchor(PaneAnchor::BottomLeft);
    m_mainMenu->lockPosition();
    (*backMenu)->determineSizeFromChildren();
    (*backMenu)->setAnchor(PaneAnchor::BottomLeft);
    (*backMenu)->lockPosition();
    auto background = Pane::create(m_guiContext);
    if (!background)
        return std::unexpected(std::move(background.error()));
    m_backgroundMenu = std::move(*background);
    m_backgroundMenu->setAnchor(PaneAnchor::BottomLeft);
    m_backgroundMenu->lockPosition();
    auto canvas = CanvasWidget::create(m_guiContext);
    if (!canvas)
        return std::unexpected(std::move(canvas.error()));
    if (auto r = m_backgroundMenu->addChild("canvas", *canvas); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_backgroundMenu->show(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_paneManager->registerPane("mainMenu", PaneLayer::Hud, m_mainMenu); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_paneManager->registerPane("backMenu", PaneLayer::Hud, *backMenu); !r)
        return std::unexpected(std::move(r.error()));
    m_scriptComponent = std::make_shared<ScriptComponent>(m_guiContext.root());
    auto luaRoot = LuaRoot::create(m_guiContext.root());
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    if (auto r = m_scriptComponent->set_lua_root(*luaRoot); !r)
        return std::unexpected(std::move(r.error()));
    auto backgroundCallbacks = lua_bindings::makeWidgetCallbacks(m_guiContext, *m_backgroundMenu);
    if (!backgroundCallbacks)
        return std::unexpected(std::move(backgroundCallbacks.error()));
    if (auto r = m_scriptComponent->add_callbacks("background", std::move(*backgroundCallbacks));
        !r)
        return std::unexpected(std::move(r.error()));
    auto widgetCallbacks = lua_bindings::makeWidgetCallbacks(m_guiContext, *m_mainMenu);
    if (!widgetCallbacks)
        return std::unexpected(std::move(widgetCallbacks.error()));
    if (auto r = m_scriptComponent->add_callbacks("widget", std::move(*widgetCallbacks)); !r)
        return std::unexpected(std::move(r.error()));
    auto scriptConfig = config->get_array("scripts", JsonArray());
    if (!scriptConfig)
        return std::unexpected(std::move(scriptConfig.error()));
    auto scripts = json_to_string_list(*scriptConfig);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    if (auto r = m_scriptComponent->set_scripts(std::move(*scripts)); !r)
        return std::unexpected(std::move(r.error()));
    auto initialized = recover_lua_script_error(m_scriptComponent->init());
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return {};
}

void TitleScreen::discardUpdateButton(StarException const& error) {
    EmergencyLog::warn("Ignoring update button: {}", error.what());
    if (m_updateButton) {
        // A caption can fail inside this button's own input callback.
        m_updateButton->setEnabled(false);
        if (auto hidden = m_updateButton->hide(); !hidden)
            EmergencyLog::warn("Could not hide update button: {}", hidden.error().what());
        m_updateButton.reset();
    }
}

void TitleScreen::refreshUpdateButton(bool openFailed) {
    if (!m_updateButton)
        return;
    String key;
    auto state = m_releaseCheck.state();
    bool enabled = true;
    switch (state) {
        case ReleaseCheck::State::Idle:
            key = "idle";
            break;
        case ReleaseCheck::State::Checking:
            key = "checking";
            enabled = false;
            break;
        case ReleaseCheck::State::Current:
            key = "current";
            break;
        case ReleaseCheck::State::Available:
            {
                auto const& controller = m_guiContext.applicationController();
                m_updateState = controller ? controller->standaloneUpdateState()
                                           : StandaloneUpdateState::Unsupported;
                switch (m_updateState) {
                    case StandaloneUpdateState::Unsupported:
                        key = openFailed ? String("openFailed") : String("releasePage");
                        break;
                    case StandaloneUpdateState::Ready:
                        key = "available";
                        break;
                    case StandaloneUpdateState::Preparing:
                        key = "preparing";
                        enabled = false;
                        break;
                    case StandaloneUpdateState::Cancelling:
                        key = "cancelling";
                        enabled = false;
                        break;
                    case StandaloneUpdateState::Failed:
                        key = "installFailed";
                        break;
                    case StandaloneUpdateState::Restarting:
                        key = "restarting";
                        enabled = false;
                        break;
                }
                break;
            }
        case ReleaseCheck::State::Failed:
            key = "failed";
            break;
    }
    auto caption = m_updateButton->data().get_string(key);
    if (!caption)
        return discardUpdateButton(caption.error());
    if (state == ReleaseCheck::State::Available && !openFailed) {
        caption = caption->replace("<version>", m_releaseCheck.latest_version());
        if (!caption)
            return discardUpdateButton(caption.error());
    }
    m_updateButton->setText(*caption);
    m_updateButton->setEnabled(enabled);
}

std::expected<void, StarException> TitleScreen::positionUpdateButton(Vec2I const& viewport) {
    constexpr int gap = 2;
    auto size = m_updateButton->size();
    // A layout without Mods gets the same bottom-right margin as a standalone button.
    Vec2I anchor(viewport[0], gap);
    Vec2I anchorSize(0, size[1]);
    if (m_modsButton && m_modsButton->visibility() && m_modsButton->parent()) {
        anchor = m_modsButton->position();
        anchorSize = m_modsButton->size();
    }
    int middle = anchor[1] + (anchorSize[1] - size[1]) / 2;
    int right = viewport[0] - size[0] - gap;
    int top = viewport[1] - size[1] - gap;
    auto screen = RectI::with_size(Vec2I(), viewport);
    for (Vec2I pos :
         {Vec2I(anchor[0] - size[0] - gap, middle), Vec2I(anchor[0] + anchorSize[0] + gap, middle),
          Vec2I(std::clamp(anchor[0], 0, std::max(0, right)), anchor[1] + anchorSize[1] + gap),
          Vec2I(std::clamp(anchor[0], 0, std::max(0, right)), anchor[1] - size[1] - gap),
          Vec2I(right, gap), Vec2I(right, top), Vec2I(gap, top)}) {
        auto bounds = RectI::with_size(pos, size);
        if (!screen.contains(bounds))
            continue;
        bool occupied = false;
        for (std::size_t i = 0, n = m_mainMenu->numChildren(); i < n; ++i) {
            auto child = m_mainMenu->getChildNum(i);
            if (!child)
                return std::unexpected(std::move(child.error()));
            if (*child != m_updateButton && (*child)->visibility() &&
                bounds.intersects(RectI::with_size((*child)->position(), (*child)->size()),
                                  false)) {
                occupied = true;
                break;
            }
        }
        if (!occupied) {
            m_updateButton->setPosition(pos);
            if (!m_updateButton->visibility())
                return m_updateButton->show();
            return {};
        }
    }
    if (m_updateButton->visibility())
        return m_updateButton->hide();
    return {};
}

std::expected<void, StarException> TitleScreen::initCharSelectionMenu() {
    auto deleteDialog = Pane::create(m_guiContext);
    if (!deleteDialog)
        return std::unexpected(std::move(deleteDialog.error()));
    GuiReader reader(m_guiContext);
    reader.registerCallback("delete",
                            [dialog =
                                 *deleteDialog](Widget&) -> std::expected<void, StarException> {
                                dialog->dismiss();
                                return {};
                            });
    reader.registerCallback("cancel",
                            [dialog =
                                 *deleteDialog](Widget&) -> std::expected<void, StarException> {
                                dialog->dismiss();
                                return {};
                            });
    auto assets = m_guiContext.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/windowconfig/deletedialog.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto r = reader.construct(*config, **deleteDialog); !r)
        return std::unexpected(std::move(r.error()));
    auto charSelectionMenu = CharSelectionPane::create(
        m_guiContext, m_player_storage,
        [this]() -> std::expected<void, StarException> {
            if (m_titleState == TitleState::SinglePlayerSelectCharacter)
                return switchState(TitleState::SinglePlayerCreateCharacter);
            if (m_titleState == TitleState::MultiPlayerSelectCharacter)
                return switchState(TitleState::MultiPlayerCreateCharacter);
            return {};
        },
        [this](std::shared_ptr<Player> mainPlayer) -> std::expected<void, StarException> {
            m_mainAppPlayer = std::move(mainPlayer);
            auto uuid = m_mainAppPlayer->uuid();
            if (!uuid)
                return std::unexpected(std::move(uuid.error()));
            if (auto r = m_player_storage->move_to_front(*uuid); !r)
                return std::unexpected(std::move(r.error()));
            if (m_titleState == TitleState::SinglePlayerSelectCharacter)
                return switchState(TitleState::StartSinglePlayer);
            if (m_titleState == TitleState::MultiPlayerSelectCharacter)
                return switchState(m_skipMultiPlayerConnection ? TitleState::StartMultiPlayer
                                                               : TitleState::MultiPlayerConnect);
            return {};
        },
        [this](Uuid player_uuid) -> std::expected<void, StarException> {
            auto dialog = m_paneManager->registeredPane("deleteDialog");
            if (!dialog)
                return std::unexpected(std::move(dialog.error()));
            auto button = (*dialog)->fetchChild<ButtonWidget>("delete");
            if (!button)
                return std::unexpected(std::move(button.error()));
            (*button)->setCallback([this, player_uuid, dialog = *dialog](
                                       Widget&) -> std::expected<void, StarException> {
                if (auto r = m_player_storage->delete_player(player_uuid); !r)
                    return std::unexpected(std::move(r.error()));
                dialog->dismiss();
                return {};
            });
            auto r = m_paneManager->displayRegisteredPane("deleteDialog");
            if (!r)
                return std::unexpected(std::move(r.error()));
            return {};
        });
    if (!charSelectionMenu)
        return std::unexpected(std::move(charSelectionMenu.error()));
    (*charSelectionMenu)->setAnchor(PaneAnchor::Center);
    (*charSelectionMenu)->lockPosition();
    if (auto r =
            m_paneManager->registerPane("deleteDialog", PaneLayer::ModalWindow, *deleteDialog,
                                        [menu = *charSelectionMenu](std::shared_ptr<Pane> const&) {
                                            return menu->update_character_plates();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    return m_paneManager->registerPane("charSelectionMenu", PaneLayer::Hud, *charSelectionMenu);
}

std::expected<void, StarException> TitleScreen::initCharCreationMenu() {
    auto menu =
        CharCreationPane::create(m_guiContext,
                                 [this](std::shared_ptr<Player> newPlayer)
                                     -> std::expected<void, StarException> {
                                     if (newPlayer) {
                                         m_mainAppPlayer = std::move(newPlayer);
                                         if (auto r =
                                                 m_player_storage->save_player(*m_mainAppPlayer);
                                             !r)
                                             return std::unexpected(std::move(r.error()));
                                         auto uuid = m_mainAppPlayer->uuid();
                                         if (!uuid)
                                             return std::unexpected(std::move(uuid.error()));
                                         if (auto r = m_player_storage->move_to_front(*uuid); !r)
                                             return std::unexpected(std::move(r.error()));
                                     }
                                     return back();
                                 });
    if (!menu)
        return std::unexpected(std::move(menu.error()));
    (*menu)->setAnchor(PaneAnchor::Center);
    (*menu)->lockPosition();
    return m_paneManager->registerPane("charCreationMenu", PaneLayer::Hud, *menu);
}

std::expected<void, StarException> TitleScreen::populateServerList(ListWidget& list) {
    if (!m_serverList.is_null()) {
        if (auto r = list.clear(); !r)
            return std::unexpected(std::move(r.error()));
        auto servers = m_serverList.iterate_array();
        if (!servers)
            return std::unexpected(std::move(servers.error()));
        for (auto const& server : *servers) {
            auto item = list.addItem();
            if (!item)
                return std::unexpected(std::move(item.error()));
            auto addressLabel = (*item)->fetchChild<LabelWidget>("address");
            if (!addressLabel)
                return std::unexpected(std::move(addressLabel.error()));
            auto address = server.get_string("address");
            if (!address)
                return std::unexpected(std::move(address.error()));
            if (auto r = (*addressLabel)->setText(*address); !r)
                return std::unexpected(std::move(r.error()));
            auto accountLabel = (*item)->fetchChild<LabelWidget>("account");
            if (!accountLabel)
                return std::unexpected(std::move(accountLabel.error()));
            auto accountConfig = server.get("account", "");
            if (!accountConfig)
                return std::unexpected(std::move(accountConfig.error()));
            auto account = accountConfig->to_string();
            if (!account)
                return std::unexpected(std::move(account.error()));
            if (auto r = (*accountLabel)->setText(*account); !r)
                return std::unexpected(std::move(r.error()));
            (*item)->setData(server);
        }
    }
    return {};
}

std::expected<void, StarException> TitleScreen::initMultiPlayerMenu() {
    auto multiplayer = Pane::create(m_guiContext);
    if (!multiplayer)
        return std::unexpected(std::move(multiplayer.error()));
    m_multiPlayerMenu = std::move(*multiplayer);
    auto serverSelect = Pane::create(m_guiContext);
    if (!serverSelect)
        return std::unexpected(std::move(serverSelect.error()));
    m_serverSelectPane = std::move(*serverSelect);
    GuiReader readerConnect(m_guiContext);
    GuiReader readerServer(m_guiContext);
    auto configuration = m_guiContext.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto servers = (*configuration)->get("serverList");
    if (!servers)
        return std::unexpected(std::move(servers.error()));
    m_serverList = std::move(*servers);
    if (!m_serverList.is_type(Json::Type::Array))
        m_serverList = JsonArray();
    auto assets = m_guiContext.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    readerServer
        .registerCallback("saveServer", [this](Widget&) -> std::expected<void, StarException> {
            Json serverData = JsonObject{{"address", multiPlayerAddress()},
                                         {"account", multiPlayerAccount()},
                                         {"port", multiPlayerPort()},
                                         {"forceLegacy", multiPlayerForceLegacy()}};
            auto list = m_serverSelectPane->fetchChild<ListWidget>("serverSelectArea.serverList");
            if (!list)
                return std::unexpected(std::move(list.error()));
            auto pos = (*list)->selectedItem();
            auto updated = pos != npos ? m_serverList.set(pos, serverData)
                                       : m_serverList.insert(0, serverData);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            m_serverList = std::move(*updated);
            if (auto r = populateServerList(**list); !r)
                return std::unexpected(std::move(r.error()));
            auto configuration = m_guiContext.root().configuration();
            if (!configuration)
                return std::unexpected(std::move(configuration.error()));
            return (*configuration)->set("serverList", m_serverList);
        });
    auto serverConfig = (*assets)->json("/interface/windowconfig/serverselect.config");
    if (!serverConfig)
        return std::unexpected(std::move(serverConfig.error()));
    if (auto r = readerServer.construct(*serverConfig, *m_serverSelectPane); !r)
        return std::unexpected(std::move(r.error()));
    auto serverList = m_serverSelectPane->fetchChild<ListWidget>("serverSelectArea.serverList");
    if (!serverList)
        return std::unexpected(std::move(serverList.error()));
    (*serverList)
        ->registerMemberCallback("delete",
                                 [this, list = *serverList](
                                     Widget&) -> std::expected<void, StarException> {
                                     if (auto pos = list->selectedItem(); pos != npos) {
                                         auto updated = m_serverList.erase(pos);
                                         if (!updated)
                                             return std::unexpected(std::move(updated.error()));
                                         m_serverList = std::move(*updated);
                                     }
                                     if (auto r = populateServerList(*list); !r)
                                         return std::unexpected(std::move(r.error()));
                                     auto configuration = m_guiContext.root().configuration();
                                     if (!configuration)
                                         return std::unexpected(std::move(configuration.error()));
                                     return (*configuration)->set("serverList", m_serverList);
                                 });
    (*serverList)
        ->setCallback([this, list = *serverList](Widget&) -> std::expected<void, StarException> {
            if (auto selected = list->selectedWidget()) {
                auto deleteButton = selected->findChild<ButtonWidget>("delete");
                if (!deleteButton)
                    return std::unexpected(std::move(deleteButton.error()));
                if (*deleteButton && (*deleteButton)->isHovered())
                    return {};
                auto const& data = selected->data();
                auto address = data.get_string("address", "");
                if (!address)
                    return std::unexpected(std::move(address.error()));
                if (auto r = setMultiPlayerAddress(std::move(*address)); !r)
                    return std::unexpected(std::move(r.error()));
                auto port = data.get_string("port", "");
                if (!port)
                    return std::unexpected(std::move(port.error()));
                if (auto r = setMultiPlayerPort(std::move(*port)); !r)
                    return std::unexpected(std::move(r.error()));
                auto account = data.get_string("account", "");
                if (!account)
                    return std::unexpected(std::move(account.error()));
                if (auto r = setMultiPlayerAccount(std::move(*account)); !r)
                    return std::unexpected(std::move(r.error()));
                auto password = data.get_string("password", "");
                if (!password)
                    return std::unexpected(std::move(password.error()));
                if (auto r = setMultiPlayerPassword(std::move(*password)); !r)
                    return std::unexpected(std::move(r.error()));
                auto legacy = data.get_bool("forceLegacy", false);
                if (!legacy)
                    return std::unexpected(std::move(legacy.error()));
                if (auto r = setMultiPlayerForceLegacy(*legacy); !r)
                    return std::unexpected(std::move(r.error()));
                auto passwordWidget = m_multiPlayerMenu->fetchChild("password");
                if (!passwordWidget)
                    return std::unexpected(std::move(passwordWidget.error()));
                if (*passwordWidget)
                    return (*passwordWidget)->focus();
            }
            return {};
        });
    readerConnect.registerCallback("address",
                                   [this](Widget& obj) -> std::expected<void, StarException> {
                                       auto widget = convert_ref<TextBoxWidget>(obj);
                                       if (!widget)
                                           return std::unexpected(std::move(widget.error()));
                                       auto text = widget->get().getText().trim();
                                       if (!text)
                                           return std::unexpected(std::move(text.error()));
                                       m_connectionAddress = std::move(*text);
                                       auto save =
                                           m_serverSelectPane->fetchChild<ButtonWidget>("save");
                                       if (!save)
                                           return std::unexpected(std::move(save.error()));
                                       auto length = m_connectionAddress.length();
                                       if (!length)
                                           return std::unexpected(std::move(length.error()));
                                       return (*save)->setVisibility(*length > 0);
                                   });
    readerConnect.registerCallback("port",
                                   [this](Widget& obj) -> std::expected<void, StarException> {
                                       auto widget = convert_ref<TextBoxWidget>(obj);
                                       if (!widget)
                                           return std::unexpected(std::move(widget.error()));
                                       auto text = widget->get().getText().trim();
                                       if (!text)
                                           return std::unexpected(std::move(text.error()));
                                       m_connectionPort = std::move(*text);
                                       return {};
                                   });
    readerConnect.registerCallback("account",
                                   [this](Widget& obj) -> std::expected<void, StarException> {
                                       auto widget = convert_ref<TextBoxWidget>(obj);
                                       if (!widget)
                                           return std::unexpected(std::move(widget.error()));
                                       auto text = widget->get().getText().trim();
                                       if (!text)
                                           return std::unexpected(std::move(text.error()));
                                       m_account = std::move(*text);
                                       return {};
                                   });
    readerConnect.registerCallback("password",
                                   [this](Widget& obj) -> std::expected<void, StarException> {
                                       auto widget = convert_ref<TextBoxWidget>(obj);
                                       if (!widget)
                                           return std::unexpected(std::move(widget.error()));
                                       auto text = widget->get().getText().trim();
                                       if (!text)
                                           return std::unexpected(std::move(text.error()));
                                       m_password = std::move(*text);
                                       return {};
                                   });
    readerConnect.registerCallback("legacyCheckbox",
                                   [this](Widget& obj) -> std::expected<void, StarException> {
                                       auto widget = convert_ref<ButtonWidget>(obj);
                                       if (!widget)
                                           return std::unexpected(std::move(widget.error()));
                                       m_forceLegacy = widget->get().isChecked();
                                       return {};
                                   });
    readerConnect.registerCallback("connect", [this](Widget&) {
        return switchState(TitleState::StartMultiPlayer);
    });
    auto connectConfig = (*assets)->json("/interface/windowconfig/multiplayer.config");
    if (!connectConfig)
        return std::unexpected(std::move(connectConfig.error()));
    if (auto r = readerConnect.construct(*connectConfig, *m_multiPlayerMenu); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = populateServerList(**serverList); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = m_paneManager->registerPane("multiplayerMenu", PaneLayer::Hud, m_multiPlayerMenu);
        !r)
        return std::unexpected(std::move(r.error()));
    return m_paneManager->registerPane("serverSelect", PaneLayer::Hud, m_serverSelectPane,
                                       [list = *serverList](std::shared_ptr<Pane> const&) {
                                           return list->clearSelected();
                                       });
}

std::expected<void, StarException>
TitleScreen::initOptionsMenu(std::shared_ptr<UniverseClient> client) {
    auto menu = OptionsMenu::create(m_guiContext, *m_paneManager, std::move(client));
    if (!menu)
        return std::unexpected(std::move(menu.error()));
    m_optionsMenu = *menu;
    (*menu)->setAnchor(PaneAnchor::Center);
    (*menu)->lockPosition();
    return m_paneManager->registerPane("optionsMenu", PaneLayer::Hud, *menu,
                                       [this](std::shared_ptr<Pane> const&) { return back(); });
}

std::expected<void, StarException> TitleScreen::initModsMenu() {
    auto menu = ModsMenu::create(m_guiContext);
    if (!menu)
        return std::unexpected(std::move(menu.error()));
    (*menu)->setAnchor(PaneAnchor::Center);
    (*menu)->lockPosition();
    return m_paneManager->registerPane("modsMenu", PaneLayer::Hud, *menu,
                                       [this](std::shared_ptr<Pane> const&) { return back(); });
}

std::expected<void, StarException> TitleScreen::switchState(TitleState titleState) {
    if (m_titleState == titleState)
        return {};
    if (auto r = m_paneManager->dismissAllPanes(); !r)
        return std::unexpected(std::move(r.error()));
    m_titleState = titleState;
    // Entering another menu or quitting withdraws consent to restart. The
    // helper receives EOF, not COMMIT, while the client stays interactive.
    if (titleState != TitleState::Main && m_updateState == StandaloneUpdateState::Preparing)
        if (auto const& controller = m_guiContext.applicationController())
            controller->cancelStandaloneUpdate();
    // Leaving the multiplayer menus forgets the skipped connection screen.
    if (m_titleState < TitleState::MultiPlayerSelectCharacter ||
        m_titleState > TitleState::MultiPlayerConnect)
        m_skipMultiPlayerConnection = false;
    if (titleState == TitleState::Main) {
        if (auto r = m_paneManager->displayRegisteredPane("mainMenu"); !r)
            return std::unexpected(std::move(r.error()));
    } else {
        if (auto r = m_paneManager->displayRegisteredPane("backMenu"); !r)
            return std::unexpected(std::move(r.error()));
        if (titleState == TitleState::Options) {
            if (auto r = m_paneManager->displayRegisteredPane("optionsMenu"); !r)
                return std::unexpected(std::move(r.error()));
        } else if (titleState == TitleState::Mods) {
            if (auto r = m_paneManager->displayRegisteredPane("modsMenu"); !r)
                return std::unexpected(std::move(r.error()));
        } else if (titleState == TitleState::SinglePlayerSelectCharacter ||
                   titleState == TitleState::MultiPlayerSelectCharacter) {
            if (auto r = m_paneManager->displayRegisteredPane("charSelectionMenu"); !r)
                return std::unexpected(std::move(r.error()));
        } else if (titleState == TitleState::SinglePlayerCreateCharacter ||
                   titleState == TitleState::MultiPlayerCreateCharacter) {
            if (auto r = m_paneManager->displayRegisteredPane("charCreationMenu"); !r)
                return std::unexpected(std::move(r.error()));
        } else if (titleState == TitleState::MultiPlayerConnect) {
            if (auto cleared = m_multiPlayerMenu->setLabel("connectionError", ""); !cleared)
                return std::unexpected(std::move(cleared.error()));
            if (auto r = m_paneManager->displayRegisteredPane("multiplayerMenu"); !r)
                return std::unexpected(std::move(r.error()));
            if (auto r = m_paneManager->displayRegisteredPane("serverSelect"); !r)
                return std::unexpected(std::move(r.error()));
            auto addressWidget = m_multiPlayerMenu->fetchChild("address");
            if (!addressWidget)
                return std::unexpected(std::move(addressWidget.error()));
            if (*addressWidget) {
                if (auto r = (*addressWidget)->focus(); !r)
                    return std::unexpected(std::move(r.error()));
            }
        }
    }
    if (titleState == TitleState::Quit)
        m_music_track_manager.cancel_all();
    return {};
}

std::expected<void, StarException> TitleScreen::back() {
    if (m_titleState == TitleState::Options || m_titleState == TitleState::Mods ||
        m_titleState == TitleState::SinglePlayerSelectCharacter ||
        m_titleState == TitleState::MultiPlayerSelectCharacter)
        return switchState(TitleState::Main);
    if (m_titleState == TitleState::SinglePlayerCreateCharacter)
        return switchState(TitleState::SinglePlayerSelectCharacter);
    if (m_titleState == TitleState::MultiPlayerCreateCharacter ||
        m_titleState == TitleState::MultiPlayerConnect)
        return switchState(TitleState::MultiPlayerSelectCharacter);
    return {};
}

std::expected<void, StarException> TitleScreen::renderCursor() {
    Vec2F cursorPos(m_cursorScreenPos);
    Vec2I cursorSize = m_cursor->size();
    Vec2I cursorOffset = m_cursor->offset();
    float cursorScale = m_cursor->scale(interfaceScale());
    auto drawable = m_cursor->drawable();
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    cursorPos[0] -= cursorOffset[0] * cursorScale;
    cursorPos[1] -= (cursorSize[1] - cursorOffset[1]) * cursorScale;
    auto hardwareCursor = m_guiContext.trySetCursor(*drawable, cursorOffset, cursorScale);
    if (!hardwareCursor)
        return std::unexpected(std::move(hardwareCursor.error()));
    if (!*hardwareCursor)
        return m_guiContext.drawDrawable(*drawable, cursorPos, cursorScale);
    return {};
}

float TitleScreen::interfaceScale() const {
    return m_guiContext.interfaceScale();
}

}  // namespace Star
