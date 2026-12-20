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

typedef struct ZSTD_CCtx_s ZSTD_CCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef struct ZSTD_DCtx_s ZSTD_DCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_DCtx ZSTD_DStream;        // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_CCtx ZSTD_CStream;        // NOLINT(readability-identifier-naming): zstd C API.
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
import star.algorithm;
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

StringList title_tracks(Json const& music, String const& phase) {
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

TitleScreen::TitleScreen(GuiContext& context, std::shared_ptr<PlayerStorage> playerStorage,
                         std::shared_ptr<Mixer> mixer)
    : guiContext_(context),
      titleState_(TitleState::Quit),
      playerStorage_(std::move(playerStorage)),
      skipMultiPlayerConnection_(false),
      forceLegacy_(false),
      mixer_(std::move(mixer)),
      musicTrackManager_(context.root()) {}

TitleScreen::~TitleScreen() {
    if (auto r = close(); !r)
        EmergencyLog::error("Error closing title screen: {}",
                            Star::output_exception(ExceptionDiagnostic(r.error()), true));
}

std::expected<void, StarException> TitleScreen::close() {
    if (updateState_ == StandaloneUpdateState::Preparing) {
        if (auto const& controller = guiContext_.application_controller())
            controller->cancel_standalone_update();
        updateState_ = StandaloneUpdateState::Unsupported;
    }
    if (auto menu = optionsMenu_.lock())
        menu->detach_interface();
    optionsMenu_.reset();
    std::optional<StarException> error;
    if (scriptComponent_) {
        if (auto r = recover_lua_script_error(scriptComponent_->uninit()); !r)
            error = std::move(r.error());
        scriptComponent_.reset();
    }
    paneManager_.reset();
    if (celestialDatabase_) {
        if (auto r = celestialDatabase_->close(); !r) {
            if (error)
                error =
                    StarException(Star::format("Title celestial cleanup failed: {}",
                                               Star::print_exception(ExceptionDiagnostic(r.error()),
                                                                     true)),
                                  ExceptionDiagnostic(*error));
            else
                error = std::move(r.error());
        }
        celestialDatabase_.reset();
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<std::shared_ptr<TitleScreen>, StarException>
TitleScreen::create(GuiContext& context, std::shared_ptr<PlayerStorage> playerStorage,
                    std::shared_ptr<Mixer> mixer, std::shared_ptr<UniverseClient> client) {
    auto screen = std::shared_ptr<TitleScreen>(
        new TitleScreen(context, std::move(playerStorage), std::move(mixer)));
    auto initialized = screen->initialize_(std::move(client));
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

std::expected<void, StarException>
TitleScreen::initialize_(std::shared_ptr<UniverseClient> client) {
    auto manager = TitlePaneManager::create(guiContext_);
    if (!manager)
        return std::unexpected(std::move(manager.error()));
    paneManager_ = std::move(*manager);
    auto cursor = InterfaceCursor::create(guiContext_);
    if (!cursor)
        return std::unexpected(std::move(cursor.error()));
    cursor_ = std::move(*cursor);
    auto database = CelestialMasterDatabase::create(guiContext_.root());
    if (!database)
        return std::unexpected(std::move(database.error()));
    celestialDatabase_ = std::move(*database);
    auto randomWorld =
        celestialDatabase_
            ->find_random_world(10, 50,
                                [this](CelestialCoordinate const& coordinate)
                                    -> std::expected<bool, StarException> {
                                    auto parameters = celestialDatabase_->parameters(coordinate);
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
    auto name = celestialDatabase_->name(**randomWorld);
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (*name) {
        if (auto r =
                guiContext_.root().logger().info("Title world is {} @ CelestialWorld:{}",
                                                 text::strip_escape_codes(**name), **randomWorld);
            !r)
            return std::unexpected(std::move(r.error()));
    }
    auto skyParameters =
        SkyParameters::create(guiContext_.root(), **randomWorld, celestialDatabase_);
    if (!skyParameters)
        return std::unexpected(std::move(skyParameters.error()));
    auto sky = Sky::create(guiContext_.root(), *skyParameters, true);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    skyBackdrop_ = std::move(*sky);
    if (auto r = init_main_menu_(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = init_char_selection_menu_(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = init_char_creation_menu_(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = init_multi_player_menu_(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = init_options_menu_(std::move(client)); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = init_mods_menu_(); !r)
        return std::unexpected(std::move(r.error()));
    auto configuration = guiContext_.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto automatic = (*configuration)->get("checkForUpdates", true).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!automatic)
        EmergencyLog::warn("Not checking for updates automatically: invalid checkForUpdates: {}",
                           automatic.error().what());
    else if (*automatic && updateButton_)
        releaseCheck_.start();
    refresh_update_button_();
    return reset_state();
}

std::expected<void, StarException> TitleScreen::render_init(std::shared_ptr<Renderer> renderer) {
    auto painter = EnvironmentPainter::create(guiContext_.root(), renderer);
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    environmentPainter_ = std::move(*painter);
    renderer_ = std::move(renderer);
    return {};
}

std::expected<void, StarException> TitleScreen::render(float interpolation, bool shaderFallback) {
    float pixelRatio = guiContext_.interface_scale();
    auto windowSize = guiContext_.window_size();
    if (!windowSize)
        return std::unexpected(std::move(windowSize.error()));
    Vec2F screenSize(*windowSize);
    if (auto timeout = environmentPainter_->begin_frame(); !timeout)
        return std::unexpected(std::move(timeout.error()));
    auto skyRenderData = skyBackdrop_->render_data(interpolation);
    float pixelRatioBasis = screenSize[1] / 1080.0f;
    float starAndDebrisRatio = std::lerp(pixelRatioBasis * 2.0f, pixelRatio, 0.0625f);
    float orbiterAndPlanetRatio = std::lerp(pixelRatioBasis * 3.0f, pixelRatio, 0.125f);
    if (auto result = environmentPainter_
                          ->render_environment(screenSize, starAndDebrisRatio,
                                               orbiterAndPlanetRatio, skyRenderData,
                                               EnvironmentPainter::BackOrbiters::BehindHorizon);
        !result)
        return result;
    renderer_->render(
        render_flat_rect(RectF(0, 0, screenSize[0], screenSize[1]), skyBackdropDarken_, 0.0f));
    if (auto r = renderer_->flush(); !r)
        return std::unexpected(std::move(r.error()));
    auto interfaceSize = guiContext_.window_interface_size();
    if (!interfaceSize)
        return std::unexpected(std::move(interfaceSize.error()));
    auto canvas = backgroundMenu_->find_child("canvas");
    if (!canvas)
        return std::unexpected(std::move(canvas.error()));
    if (*canvas) {
        (*canvas)->set_position(Vec2I());
        (*canvas)->set_size(Vec2I(*interfaceSize));
    }
    if (auto r = recover_lua_script_error(
            scriptComponent_->invoke("render", JsonObject{{"interfaceScale", interface_scale_()},
                                                          {"shaderFallback",
                                                           shaderFallback &&
                                                               titleState_ == TitleState::Main}}));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = renderer_->flush(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = backgroundMenu_->render(RectI(Vec2I(), Vec2I(*interfaceSize))); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = paneManager_->render(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = render_cursor_(); !r)
        return std::unexpected(std::move(r.error()));
    return renderer_->flush();
}

std::expected<bool, StarException> TitleScreen::handle_input_event(InputEvent const& event) {
    if (std::holds_alternative<MouseMoveEvent>(event))
        cursorScreenPos_ = Vec2I(std::get<MouseMoveEvent>(event).mousePosition);
    if (guiContext_.has_action(event, InterfaceAction::TitleBack)) {
        if (paneManager_->has_pane({PaneLayer::ModalWindow}))
            return paneManager_->send_input_event(event);
        if (auto r = back_(); !r)
            return std::unexpected(std::move(r.error()));
        return true;
    }
    return paneManager_->send_input_event(event);
}

std::expected<void, StarException> TitleScreen::update(float dt) {
    if (auto r = cursor_->update(dt); !r)
        return std::unexpected(std::move(r.error()));
    auto const& controller = guiContext_.application_controller();
    if (releaseCheck_.poll() ||
        (updateButton_ && releaseCheck_.state() == ReleaseCheck::State::Available && controller &&
         updateState_ != controller->standalone_update_state()))
        refresh_update_button_();
    auto size = guiContext_.window_size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    Vec2I viewport(Vec2F(*size) / guiContext_.interface_scale());
    for (auto const& p : rightAnchoredButtons_)
        p.first->set_position(Vec2I(viewport[0], 0) + p.second);
    if (titleState_ == TitleState::Main && updateButton_) {
        if (auto r = position_update_button_(viewport); !r)
            discard_update_button_(r.error());
    }
    mainMenu_->determine_size_from_children();
    backgroundMenu_->determine_size_from_children();
    skyBackdrop_->begin_update();
    if (auto r = skyBackdrop_->update(dt); !r)
        return std::unexpected(std::move(r.error()));
    environmentPainter_->update(dt);
    if (auto r = backgroundMenu_->update(dt); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = paneManager_->update(dt); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = recover_lua_script_error(scriptComponent_->update(dt)); !r)
        return std::unexpected(std::move(r.error()));
    if (!finished_state() && (!dayMusic_.empty() || !nightMusic_.empty())) {
        auto& tracks = skyBackdrop_->is_day_time() ? dayMusic_ : nightMusic_;
        std::size_t failed = npos;
        auto sample = musicTrackManager_.update_tracks(tracks, 0, std::ref(failed));
        if (!sample && failed != npos) {
            // Copy before erasing: the same path may be weighted or used in both playlists.
            auto path = tracks[failed];
            EmergencyLog::warn("Skipping title music '{}': {}", path, sample.error().what());
            for (auto* playlist : {&dayMusic_, &nightMusic_})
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
            return mixer_->play(*sample);
        }();
        if (played) {
            currentMusicTrack_ = std::move(*sample);
        } else {
            EmergencyLog::warn("Disabling title music: {}", played.error().what());
            musicTrackManager_.cancel_all();
            currentMusicTrack_.reset();
            dayMusic_.clear();
            nightMusic_.clear();
        }
    }
    return {};
}

std::expected<bool, StarException> TitleScreen::text_input_active() const {
    return paneManager_->keyboard_captured_for_text_input();
}

TitleScreen::TitlePaneManager& TitleScreen::pane_manager() {
    return *paneManager_;
}

TitleState TitleScreen::current_state() const {
    return titleState_;
}

bool TitleScreen::finished_state() const {
    switch (titleState_) {
        case TitleState::StartSinglePlayer:
        case TitleState::StartMultiPlayer:
        case TitleState::Quit:
            return true;
        default:
            return false;
    }
}

std::expected<void, StarException> TitleScreen::reset_state() {
    if (auto r = switch_state_(TitleState::Main); !r)
        return std::unexpected(std::move(r.error()));
    if (currentMusicTrack_)
        currentMusicTrack_->set_volume(1.0f, 4.0f);
    return {};
}

std::expected<void, StarException>
TitleScreen::go_to_multi_player_select_character(bool skipConnection) {
    skipMultiPlayerConnection_ = skipConnection;
    return switch_state_(TitleState::MultiPlayerSelectCharacter);
}

std::expected<void, StarException> TitleScreen::show_connection_error(String const& field,
                                                                      String const& message) {
    if (auto shown = switch_state_(TitleState::MultiPlayerConnect); !shown)
        return shown;
    auto labelled = multiPlayerMenu_->set_label("connectionError", message);
    if (!labelled)
        return std::unexpected(std::move(labelled.error()));
    auto widget = multiPlayerMenu_->fetch_child<TextBoxWidget>(field);
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    if (!*widget)
        return {};
    return (*widget)->focus();
}

void TitleScreen::stop_music() {
    if (currentMusicTrack_)
        currentMusicTrack_->stop(8.0f);
}

std::shared_ptr<Player> TitleScreen::currently_selected_player() const {
    return mainAppPlayer_;
}

String TitleScreen::multi_player_address() const {
    return connectionAddress_;
}

std::expected<void, StarException> TitleScreen::set_multi_player_address(String address) {
    auto widget = multiPlayerMenu_->fetch_child<TextBoxWidget>("address");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto r = (*widget)->set_text(address);
    if (!r)
        return std::unexpected(std::move(r.error()));
    connectionAddress_ = std::move(address);
    return {};
}

String TitleScreen::multi_player_port() const {
    return connectionPort_;
}

std::expected<void, StarException> TitleScreen::set_multi_player_port(String port) {
    auto widget = multiPlayerMenu_->fetch_child<TextBoxWidget>("port");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto r = (*widget)->set_text(port);
    if (!r)
        return std::unexpected(std::move(r.error()));
    connectionPort_ = std::move(port);
    return {};
}

String TitleScreen::multi_player_account() const {
    return account_;
}

std::expected<void, StarException> TitleScreen::set_multi_player_account(String account) {
    auto widget = multiPlayerMenu_->fetch_child<TextBoxWidget>("account");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto r = (*widget)->set_text(account);
    if (!r)
        return std::unexpected(std::move(r.error()));
    account_ = std::move(account);
    return {};
}

String TitleScreen::multi_player_password() const {
    return password_;
}

std::expected<void, StarException> TitleScreen::set_multi_player_password(String password) {
    auto widget = multiPlayerMenu_->fetch_child<TextBoxWidget>("password");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto r = (*widget)->set_text(password);
    if (!r)
        return std::unexpected(std::move(r.error()));
    password_ = std::move(password);
    return {};
}

bool TitleScreen::multi_player_force_legacy() const {
    return forceLegacy_;
}

std::expected<void, StarException>
TitleScreen::set_multi_player_force_legacy(bool const& forceLegacy) {
    auto widget = multiPlayerMenu_->fetch_child<ButtonWidget>("legacyCheckbox");
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    (*widget)->set_checked(forceLegacy);
    forceLegacy_ = forceLegacy;
    return {};
}

std::expected<void, StarException> TitleScreen::init_main_menu_() {
    auto mainMenu = Pane::create(guiContext_);
    if (!mainMenu)
        return std::unexpected(std::move(mainMenu.error()));
    mainMenu_ = std::move(*mainMenu);
    auto backMenu = Pane::create(guiContext_);
    if (!backMenu)
        return std::unexpected(std::move(backMenu.error()));
    auto assets = guiContext_.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/windowconfig/title.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto darken = config->get("skyBackdropDarken").and_then([](Json const& value) {
        return json_to_color(value);
    });
    if (darken)
        skyBackdropDarken_ = darken->to_rgba();
    else
        EmergencyLog::warn("Ignoring title skyBackdropDarken: {}", darken.error().what());
    auto music = config->get("music");
    if (music && music->is_type(Json::Type::Object)) {
        dayMusic_ = title_tracks(*music, "day");
        nightMusic_ = title_tracks(*music, "night");
    } else {
        EmergencyLog::warn("Ignoring title music: expected a playlist object");
    }
    StringMap<WidgetCallbackFunc> buttonCallbacks;
    buttonCallbacks["singleplayer"] = [this](Widget&) {
        return switch_state_(TitleState::SinglePlayerSelectCharacter);
    };
    buttonCallbacks["multiplayer"] = [this](Widget&) {
        return switch_state_(TitleState::MultiPlayerSelectCharacter);
    };
    buttonCallbacks["options"] = [this](Widget&) { return switch_state_(TitleState::Options); };
    buttonCallbacks["quit"] = [this](Widget&) { return switch_state_(TitleState::Quit); };
    buttonCallbacks["back"] = [this](Widget&) { return back_(); };
    buttonCallbacks["mods"] = [this](Widget&) { return switch_state_(TitleState::Mods); };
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
        auto button = ButtonWidget::create(guiContext_, callback->get(), *image, *hover, "", "");
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (*key == "mods")
            modsButton_ = *button;
        (*button)->set_position(*offset);
        if (*rightAnchored)
            rightAnchoredButtons_.push_back({*button, *offset});
        if (auto r = (*key == "back" ? *backMenu : mainMenu_)->add_child(*key, *button); !r)
            return std::unexpected(std::move(r.error()));
    }
    GuiReader reader(guiContext_);
    reader.register_callback("updates", [this](Widget&) -> std::expected<void, StarException> {
        if (releaseCheck_.state() == ReleaseCheck::State::Available) {
            auto const& controller = guiContext_.application_controller();
            if (controller &&
                controller->standalone_update_state() != StandaloneUpdateState::Unsupported) {
                controller->start_standalone_update(releaseCheck_.latest_version());
                refresh_update_button_();
                return {};
            }
            refresh_update_button_(!controller || !controller->open_release_page());
            return {};
        }
        if (releaseCheck_.state() != ReleaseCheck::State::Checking)
            releaseCheck_.start();
        refresh_update_button_();
        return {};
    });
    auto updateLayout = (*assets)->json("/interface/title/updatebutton.config");
    auto update = [&]() -> std::expected<void, StarException> {
        if (!updateLayout)
            return std::unexpected(std::move(updateLayout.error()));
        // Build off-menu so that even a partially constructed optional layout cannot
        // cover the main menu's input targets on failure.
        auto staging = Pane::create(guiContext_);
        if (!staging)
            return std::unexpected(std::move(staging.error()));
        if (auto r = reader.construct(*updateLayout, **staging); !r)
            return r;
        auto button = (*staging)->require_child<ButtonWidget>("updates");
        if (!button)
            return std::unexpected(std::move(button.error()));
        while ((*staging)->num_children()) {
            auto child = (*staging)->get_child_num(0);
            if (!child)
                return std::unexpected(std::move(child.error()));
            if (auto r = mainMenu_->add_child((*child)->name(), *child); !r)
                return r;
        }
        updateButton_ = std::move(*button);
        return {};
    }();
    if (!update)
        discard_update_button_(update.error());
    mainMenu_->set_anchor(PaneAnchor::BottomLeft);
    mainMenu_->lock_position();
    (*backMenu)->determine_size_from_children();
    (*backMenu)->set_anchor(PaneAnchor::BottomLeft);
    (*backMenu)->lock_position();
    auto background = Pane::create(guiContext_);
    if (!background)
        return std::unexpected(std::move(background.error()));
    backgroundMenu_ = std::move(*background);
    backgroundMenu_->set_anchor(PaneAnchor::BottomLeft);
    backgroundMenu_->lock_position();
    auto canvas = CanvasWidget::create(guiContext_);
    if (!canvas)
        return std::unexpected(std::move(canvas.error()));
    if (auto r = backgroundMenu_->add_child("canvas", *canvas); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = backgroundMenu_->show(); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = paneManager_->register_pane("mainMenu", PaneLayer::Hud, mainMenu_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = paneManager_->register_pane("backMenu", PaneLayer::Hud, *backMenu); !r)
        return std::unexpected(std::move(r.error()));
    scriptComponent_ = std::make_shared<ScriptComponent>(guiContext_.root());
    auto luaRoot = LuaRoot::create(guiContext_.root());
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    if (auto r = scriptComponent_->set_lua_root(*luaRoot); !r)
        return std::unexpected(std::move(r.error()));
    auto backgroundCallbacks = lua_bindings::make_widget_callbacks(guiContext_, *backgroundMenu_);
    if (!backgroundCallbacks)
        return std::unexpected(std::move(backgroundCallbacks.error()));
    if (auto r = scriptComponent_->add_callbacks("background", std::move(*backgroundCallbacks)); !r)
        return std::unexpected(std::move(r.error()));
    auto widgetCallbacks = lua_bindings::make_widget_callbacks(guiContext_, *mainMenu_);
    if (!widgetCallbacks)
        return std::unexpected(std::move(widgetCallbacks.error()));
    if (auto r = scriptComponent_->add_callbacks("widget", std::move(*widgetCallbacks)); !r)
        return std::unexpected(std::move(r.error()));
    auto scriptConfig = config->get_array("scripts", JsonArray());
    if (!scriptConfig)
        return std::unexpected(std::move(scriptConfig.error()));
    auto scripts = json_to_string_list(*scriptConfig);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    if (auto r = scriptComponent_->set_scripts(std::move(*scripts)); !r)
        return std::unexpected(std::move(r.error()));
    auto initialized = recover_lua_script_error(scriptComponent_->init());
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return {};
}

void TitleScreen::discard_update_button_(StarException const& error) {
    EmergencyLog::warn("Ignoring update button: {}", error.what());
    if (updateButton_) {
        // A caption can fail inside this button's own input callback.
        updateButton_->set_enabled(false);
        if (auto hidden = updateButton_->hide(); !hidden)
            EmergencyLog::warn("Could not hide update button: {}", hidden.error().what());
        updateButton_.reset();
    }
}

void TitleScreen::refresh_update_button_(bool openFailed) {
    if (!updateButton_)
        return;
    String key;
    auto state = releaseCheck_.state();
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
                auto const& controller = guiContext_.application_controller();
                updateState_ = controller ? controller->standalone_update_state()
                                          : StandaloneUpdateState::Unsupported;
                switch (updateState_) {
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
    auto caption = updateButton_->data().get_string(key);
    if (!caption)
        return discard_update_button_(caption.error());
    if (state == ReleaseCheck::State::Available && !openFailed) {
        caption = caption->replace("<version>", releaseCheck_.latest_version());
        if (!caption)
            return discard_update_button_(caption.error());
    }
    updateButton_->set_text(*caption);
    updateButton_->set_enabled(enabled);
}

std::expected<void, StarException> TitleScreen::position_update_button_(Vec2I const& viewport) {
    constexpr int GAP = 2;
    auto size = updateButton_->size();
    // A layout without Mods gets the same bottom-right margin as a standalone button.
    Vec2I anchor(viewport[0], GAP);
    Vec2I anchorSize(0, size[1]);
    if (modsButton_ && modsButton_->visibility() && modsButton_->parent()) {
        anchor = modsButton_->position();
        anchorSize = modsButton_->size();
    }
    int middle = anchor[1] + (anchorSize[1] - size[1]) / 2;
    int right = viewport[0] - size[0] - GAP;
    int top = viewport[1] - size[1] - GAP;
    auto screen = RectI::with_size(Vec2I(), viewport);
    for (Vec2I pos :
         {Vec2I(anchor[0] - size[0] - GAP, middle), Vec2I(anchor[0] + anchorSize[0] + GAP, middle),
          Vec2I(std::clamp(anchor[0], 0, std::max(0, right)), anchor[1] + anchorSize[1] + GAP),
          Vec2I(std::clamp(anchor[0], 0, std::max(0, right)), anchor[1] - size[1] - GAP),
          Vec2I(right, GAP), Vec2I(right, top), Vec2I(GAP, top)}) {
        auto bounds = RectI::with_size(pos, size);
        if (!screen.contains(bounds))
            continue;
        bool occupied = false;
        for (std::size_t i = 0, n = mainMenu_->num_children(); i < n; ++i) {
            auto child = mainMenu_->get_child_num(i);
            if (!child)
                return std::unexpected(std::move(child.error()));
            if (*child != updateButton_ && (*child)->visibility() &&
                bounds.intersects(RectI::with_size((*child)->position(), (*child)->size()),
                                  false)) {
                occupied = true;
                break;
            }
        }
        if (!occupied) {
            updateButton_->set_position(pos);
            if (!updateButton_->visibility())
                return updateButton_->show();
            return {};
        }
    }
    if (updateButton_->visibility())
        return updateButton_->hide();
    return {};
}

std::expected<void, StarException> TitleScreen::init_char_selection_menu_() {
    auto deleteDialog = Pane::create(guiContext_);
    if (!deleteDialog)
        return std::unexpected(std::move(deleteDialog.error()));
    // Only the registered pane's dismissal handler owns the pending request. Retained
    // buttons cannot keep the dialog alive or confirm a deletion after title shutdown.
    auto pending = std::make_shared<std::optional<PlayerStorage::StoredPlayerSnapshot>>();
    std::weak_ptr request{pending};
    std::weak_ptr dialog{*deleteDialog};
    std::weak_ptr manager{paneManager_};
    GuiReader reader(guiContext_);
    reader.register_callback("delete",
                             [dialog, request, storage = std::weak_ptr{playerStorage_}](
                                 Widget&) -> std::expected<void, StarException> {
                                 auto pane = dialog.lock();
                                 auto target = request.lock();
                                 auto players = storage.lock();
                                 if (!pane || pane->is_dismissed() || !target || !*target ||
                                     !players)
                                     return {};
                                 if (auto deleted = players->delete_player(**target); !deleted)
                                     return std::unexpected(std::move(deleted.error()));
                                 // Both a deletion and a stale snapshot require refreshing the list.
                                 target->reset();
                                 pane->dismiss();
                                 return {};
                             });
    reader.register_callback("cancel", [dialog](Widget&) -> std::expected<void, StarException> {
        if (auto pane = dialog.lock())
            pane->dismiss();
        return {};
    });
    auto assets = guiContext_.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/windowconfig/deletedialog.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto r = reader.construct(*config, **deleteDialog); !r)
        return std::unexpected(std::move(r.error()));
    auto charSelectionMenu = CharSelectionPane::create(
        guiContext_, playerStorage_,
        [this, manager]() -> std::expected<void, StarException> {
            if (manager.expired())
                return {};
            if (titleState_ == TitleState::SinglePlayerSelectCharacter)
                return switch_state_(TitleState::SinglePlayerCreateCharacter);
            if (titleState_ == TitleState::MultiPlayerSelectCharacter)
                return switch_state_(TitleState::MultiPlayerCreateCharacter);
            return {};
        },
        [this, manager](std::shared_ptr<Player> mainPlayer) -> std::expected<void, StarException> {
            if (manager.expired())
                return {};
            mainAppPlayer_ = std::move(mainPlayer);
            auto uuid = mainAppPlayer_->uuid();
            if (!uuid)
                return std::unexpected(std::move(uuid.error()));
            if (auto r = playerStorage_->move_to_front(*uuid); !r)
                return std::unexpected(std::move(r.error()));
            if (titleState_ == TitleState::SinglePlayerSelectCharacter)
                return switch_state_(TitleState::StartSinglePlayer);
            if (titleState_ == TitleState::MultiPlayerSelectCharacter)
                return switch_state_(skipMultiPlayerConnection_ ? TitleState::StartMultiPlayer
                                                                : TitleState::MultiPlayerConnect);
            return {};
        },
        [manager, request](Uuid, PlayerStorage::StoredPlayerSnapshot snapshot)
            -> std::expected<void, StarException> {
            auto panes = manager.lock();
            auto target = request.lock();
            if (!panes || !target)
                return {};
            auto shown = panes->display_registered_pane("deleteDialog");
            if (!shown)
                return std::unexpected(std::move(shown.error()));
            if (*shown)
                target->emplace(std::move(snapshot));
            return {};
        });
    if (!charSelectionMenu)
        return std::unexpected(std::move(charSelectionMenu.error()));
    (*charSelectionMenu)->set_anchor(PaneAnchor::Center);
    (*charSelectionMenu)->lock_position();
    if (auto r =
            paneManager_->register_pane("deleteDialog", PaneLayer::ModalWindow, *deleteDialog,
                                        [menu = *charSelectionMenu, pending = std::move(pending)](
                                            std::shared_ptr<Pane> const&) {
                                            pending->reset();
                                            return menu->update_character_plates();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    return paneManager_->register_pane("charSelectionMenu", PaneLayer::Hud, *charSelectionMenu);
}

std::expected<void, StarException> TitleScreen::init_char_creation_menu_() {
    auto menu =
        CharCreationPane::create(guiContext_,
                                 [this](std::shared_ptr<Player> newPlayer)
                                     -> std::expected<void, StarException> {
                                     if (newPlayer) {
                                         mainAppPlayer_ = std::move(newPlayer);
                                         if (auto r = playerStorage_->save_player(*mainAppPlayer_);
                                             !r)
                                             return std::unexpected(std::move(r.error()));
                                         auto uuid = mainAppPlayer_->uuid();
                                         if (!uuid)
                                             return std::unexpected(std::move(uuid.error()));
                                         if (auto r = playerStorage_->move_to_front(*uuid); !r)
                                             return std::unexpected(std::move(r.error()));
                                     }
                                     return back_();
                                 });
    if (!menu)
        return std::unexpected(std::move(menu.error()));
    (*menu)->set_anchor(PaneAnchor::Center);
    (*menu)->lock_position();
    return paneManager_->register_pane("charCreationMenu", PaneLayer::Hud, *menu);
}

std::expected<void, StarException> TitleScreen::populate_server_list_(ListWidget& list,
                                                                      Json const& servers) {
    auto entries = servers.array_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    std::vector<std::shared_ptr<Widget>> rows;
    rows.reserve(entries->get().size());
    ListWidget::RowDefaults rowDefaults;
    for (auto const& server : entries->get()) {
        auto item = list.construct_widget(rowDefaults);
        if (!item)
            return std::unexpected(std::move(item.error()));
        auto addressLabel = (*item)->require_child<LabelWidget>("address");
        if (!addressLabel)
            return std::unexpected(std::move(addressLabel.error()));
        auto address = server.get_string("address");
        if (!address)
            return std::unexpected(std::move(address.error()));
        if (auto r = (*addressLabel)->set_text(*address); !r)
            return std::unexpected(std::move(r.error()));
        auto accountLabel = (*item)->require_child<LabelWidget>("account");
        if (!accountLabel)
            return std::unexpected(std::move(accountLabel.error()));
        auto accountConfig = server.get("account", "");
        if (!accountConfig)
            return std::unexpected(std::move(accountConfig.error()));
        auto account = accountConfig->to_string();
        if (!account)
            return std::unexpected(std::move(account.error()));
        if (auto r = (*accountLabel)->set_text(*account); !r)
            return std::unexpected(std::move(r.error()));
        (*item)->set_data(server);
        rows.push_back(std::move(*item));
    }
    if (auto r = list.clear(); !r)
        return std::unexpected(std::move(r.error()));
    return list.add_items(rows);
}

std::expected<void, StarException> TitleScreen::save_server_list_(ListWidget& list, Json servers) {
    auto configuration = guiContext_.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    if (auto r = populate_server_list_(list, servers); !r)
        return std::unexpected(std::move(r.error()));
    serverList_ = std::move(servers);
    return (*configuration)->set("serverList", serverList_);
}

std::expected<void, StarException> TitleScreen::select_server_(ListWidget& list) {
    auto selected = list.selected_widget();
    if (!selected)
        return {};
    auto deleteButton = selected->find_child<ButtonWidget>("delete");
    if (!deleteButton)
        return std::unexpected(std::move(deleteButton.error()));
    if (*deleteButton && (*deleteButton)->is_hovered())
        return {};
    auto const& data = selected->data();
    auto address = data.get_string("address", "");
    if (!address)
        return std::unexpected(std::move(address.error()));
    if (auto r = set_multi_player_address(std::move(*address)); !r)
        return std::unexpected(std::move(r.error()));
    auto port = data.get_string("port", "");
    if (!port)
        return std::unexpected(std::move(port.error()));
    if (auto r = set_multi_player_port(std::move(*port)); !r)
        return std::unexpected(std::move(r.error()));
    auto account = data.get_string("account", "");
    if (!account)
        return std::unexpected(std::move(account.error()));
    if (auto r = set_multi_player_account(std::move(*account)); !r)
        return std::unexpected(std::move(r.error()));
    auto password = data.get_string("password", "");
    if (!password)
        return std::unexpected(std::move(password.error()));
    if (auto r = set_multi_player_password(std::move(*password)); !r)
        return std::unexpected(std::move(r.error()));
    auto legacy = data.get_bool("forceLegacy", false);
    if (!legacy)
        return std::unexpected(std::move(legacy.error()));
    if (auto r = set_multi_player_force_legacy(*legacy); !r)
        return std::unexpected(std::move(r.error()));
    auto passwordWidget = multiPlayerMenu_->fetch_child("password");
    if (!passwordWidget)
        return std::unexpected(std::move(passwordWidget.error()));
    if (*passwordWidget)
        return (*passwordWidget)->focus();
    return {};
}

std::expected<void, StarException> TitleScreen::init_multi_player_menu_() {
    auto multiplayer = Pane::create(guiContext_);
    if (!multiplayer)
        return std::unexpected(std::move(multiplayer.error()));
    multiPlayerMenu_ = std::move(*multiplayer);
    auto serverSelect = Pane::create(guiContext_);
    if (!serverSelect)
        return std::unexpected(std::move(serverSelect.error()));
    serverSelectPane_ = std::move(*serverSelect);
    GuiReader readerConnect(guiContext_);
    GuiReader readerServer(guiContext_);
    auto configuration = guiContext_.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto servers = (*configuration)->get("serverList");
    if (!servers)
        return std::unexpected(std::move(servers.error()));
    serverList_ = std::move(*servers);
    if (!serverList_.is_type(Json::Type::Array))
        serverList_ = JsonArray();
    auto assets = guiContext_.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    // A pane or even an individual button can outlive close() and the title screen.
    auto bind = [owner = weak_from_this()](auto callback) {
        return [owner, callback](Widget& source) -> std::expected<void, StarException> {
            if (auto screen = owner.lock(); screen && screen->paneManager_)
                return callback(*screen, source);
            return {};
        };
    };
    auto bindList = [&bind](auto callback) {
        return bind([callback](TitleScreen& screen,
                               Widget& source) -> std::expected<void, StarException> {
            auto list =
                screen.serverSelectPane_->require_child<ListWidget>("serverSelectArea.serverList");
            if (!list)
                return std::unexpected(std::move(list.error()));
            return callback(screen, **list, source);
        });
    };
    readerServer.register_callback("saveServer",
                                   bindList([](TitleScreen& screen, ListWidget& list,
                                               Widget&) -> std::expected<void, StarException> {
                                       Json serverData =
                                           JsonObject{{"address", screen.multi_player_address()},
                                                      {"account", screen.multi_player_account()},
                                                      {"port", screen.multi_player_port()},
                                                      {"forceLegacy",
                                                       screen.multi_player_force_legacy()}};
                                       auto pos = list.selected_item();
                                       auto updated =
                                           pos != npos ? screen.serverList_.set(pos, serverData)
                                                       : screen.serverList_.insert(0, serverData);
                                       if (!updated)
                                           return std::unexpected(std::move(updated.error()));
                                       return screen.save_server_list_(list, std::move(*updated));
                                   }));
    auto serverConfig = (*assets)->json("/interface/windowconfig/serverselect.config");
    if (!serverConfig)
        return std::unexpected(std::move(serverConfig.error()));
    if (auto r = readerServer.construct(*serverConfig, *serverSelectPane_); !r)
        return std::unexpected(std::move(r.error()));
    auto serverList = serverSelectPane_->require_child<ListWidget>("serverSelectArea.serverList");
    if (!serverList)
        return std::unexpected(std::move(serverList.error()));
    (*serverList)
        ->register_member_callback("delete", bindList([](TitleScreen& screen, ListWidget& list,
                                                         Widget& button)
                                                          -> std::expected<void, StarException> {
                                       // A retained button must never delete a new row at the same index or the selection.
                                       auto row = button.parent();
                                       if (!row)
                                           return {};
                                       auto pos =
                                           list.item_position(row->get().weak_from_this().lock());
                                       if (pos == npos)
                                           return {};
                                       auto target = screen.serverList_.find(pos);
                                       if (!target)
                                           return std::unexpected(std::move(target.error()));
                                       if (!*target || (*target)->get() != row->get().data())
                                           return {};
                                       auto updated = screen.serverList_.erase(pos);
                                       if (!updated)
                                           return std::unexpected(std::move(updated.error()));
                                       return screen.save_server_list_(list, std::move(*updated));
                                   }));
    (*serverList)
        ->set_callback(
            bind([](TitleScreen& screen, Widget& source) -> std::expected<void, StarException> {
                auto list = convert_ref<ListWidget>(source);
                if (!list)
                    return std::unexpected(std::move(list.error()));
                return screen.select_server_(list->get());
            }));

    auto bindText = [&bind](auto store) {
        return bind(
            [store](TitleScreen& screen, Widget& source) -> std::expected<void, StarException> {
                auto widget = convert_ref<TextBoxWidget>(source);
                if (!widget)
                    return std::unexpected(std::move(widget.error()));
                auto text = widget->get().get_text().trim();
                if (!text)
                    return std::unexpected(std::move(text.error()));
                return store(screen, std::move(*text));
            });
    };
    readerConnect.register_callback("address",
                                    bindText([](TitleScreen& screen,
                                                String text) -> std::expected<void, StarException> {
                                        screen.connectionAddress_ = std::move(text);
                                        auto save =
                                            screen.serverSelectPane_->require_child<ButtonWidget>(
                                                "save");
                                        if (!save)
                                            return std::unexpected(std::move(save.error()));
                                        return (*save)->set_visibility(
                                            !screen.connectionAddress_.empty());
                                    }));
    readerConnect.register_callback("port",
                                    bindText([](TitleScreen& screen,
                                                String text) -> std::expected<void, StarException> {
                                        screen.connectionPort_ = std::move(text);
                                        return {};
                                    }));
    readerConnect.register_callback("account",
                                    bindText([](TitleScreen& screen,
                                                String text) -> std::expected<void, StarException> {
                                        screen.account_ = std::move(text);
                                        return {};
                                    }));
    readerConnect.register_callback("password",
                                    bindText([](TitleScreen& screen,
                                                String text) -> std::expected<void, StarException> {
                                        screen.password_ = std::move(text);
                                        return {};
                                    }));
    readerConnect.register_callback("legacyCheckbox",
                                    bind([](TitleScreen& screen,
                                            Widget& source) -> std::expected<void, StarException> {
                                        auto widget = convert_ref<ButtonWidget>(source);
                                        if (!widget)
                                            return std::unexpected(std::move(widget.error()));
                                        screen.forceLegacy_ = widget->get().is_checked();
                                        return {};
                                    }));
    readerConnect.register_callback("connect", bind([](TitleScreen& screen, Widget&) {
                                        return screen.switch_state_(TitleState::StartMultiPlayer);
                                    }));
    auto connectConfig = (*assets)->json("/interface/windowconfig/multiplayer.config");
    if (!connectConfig)
        return std::unexpected(std::move(connectConfig.error()));
    if (auto r = readerConnect.construct(*connectConfig, *multiPlayerMenu_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = populate_server_list_(**serverList, serverList_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = paneManager_->register_pane("multiplayerMenu", PaneLayer::Hud, multiPlayerMenu_);
        !r)
        return std::unexpected(std::move(r.error()));
    return paneManager_->register_pane("serverSelect", PaneLayer::Hud, serverSelectPane_,
                                       [list = std::weak_ptr(*serverList)](
                                           std::shared_ptr<Pane> const&)
                                           -> std::expected<void, StarException> {
                                           if (auto current = list.lock())
                                               return current->clear_selected();
                                           return {};
                                       });
}

std::expected<void, StarException>
TitleScreen::init_options_menu_(std::shared_ptr<UniverseClient> client) {
    auto menu = OptionsMenu::create(guiContext_, *paneManager_, std::move(client));
    if (!menu)
        return std::unexpected(std::move(menu.error()));
    optionsMenu_ = *menu;
    (*menu)->set_anchor(PaneAnchor::Center);
    (*menu)->lock_position();
    return paneManager_->register_pane("optionsMenu", PaneLayer::Hud, *menu,
                                       [this](std::shared_ptr<Pane> const&) { return back_(); });
}

std::expected<void, StarException> TitleScreen::init_mods_menu_() {
    auto menu = ModsMenu::create(guiContext_);
    if (!menu)
        return std::unexpected(std::move(menu.error()));
    (*menu)->set_anchor(PaneAnchor::Center);
    (*menu)->lock_position();
    return paneManager_->register_pane("modsMenu", PaneLayer::Hud, *menu,
                                       [this](std::shared_ptr<Pane> const&) { return back_(); });
}

std::expected<void, StarException> TitleScreen::switch_state_(TitleState titleState) {
    if (stateReady_ && titleState_ == titleState)
        return {};
    if (switchingState_)
        return std::unexpected(GuiException("Nested title screen transition"));
    switchingState_ = true;
    auto finish = make_scope_exit([this] { switchingState_ = false; });
    stateReady_ = false;
    if (auto r = paneManager_->dismiss_all_panes(); !r)
        return std::unexpected(std::move(r.error()));
    titleState_ = titleState;
    // Entering another menu or quitting withdraws consent to restart. The
    // helper receives EOF, not COMMIT, while the client stays interactive.
    if (titleState != TitleState::Main && updateState_ == StandaloneUpdateState::Preparing)
        if (auto const& controller = guiContext_.application_controller())
            controller->cancel_standalone_update();
    // Leaving the multiplayer menus forgets the skipped connection screen.
    if (titleState_ < TitleState::MultiPlayerSelectCharacter ||
        titleState_ > TitleState::MultiPlayerConnect)
        skipMultiPlayerConnection_ = false;
    if (titleState == TitleState::Main) {
        if (auto r = paneManager_->display_registered_pane("mainMenu"); !r)
            return std::unexpected(std::move(r.error()));
    } else {
        if (auto r = paneManager_->display_registered_pane("backMenu"); !r)
            return std::unexpected(std::move(r.error()));
        if (titleState == TitleState::Options) {
            if (auto r = paneManager_->display_registered_pane("optionsMenu"); !r)
                return std::unexpected(std::move(r.error()));
        } else if (titleState == TitleState::Mods) {
            if (auto r = paneManager_->display_registered_pane("modsMenu"); !r)
                return std::unexpected(std::move(r.error()));
        } else if (titleState == TitleState::SinglePlayerSelectCharacter ||
                   titleState == TitleState::MultiPlayerSelectCharacter) {
            if (auto r = paneManager_->display_registered_pane("charSelectionMenu"); !r)
                return std::unexpected(std::move(r.error()));
        } else if (titleState == TitleState::SinglePlayerCreateCharacter ||
                   titleState == TitleState::MultiPlayerCreateCharacter) {
            if (auto r = paneManager_->display_registered_pane("charCreationMenu"); !r)
                return std::unexpected(std::move(r.error()));
        } else if (titleState == TitleState::MultiPlayerConnect) {
            if (auto cleared = multiPlayerMenu_->set_label("connectionError", ""); !cleared)
                return std::unexpected(std::move(cleared.error()));
            if (auto r = paneManager_->display_registered_pane("multiplayerMenu"); !r)
                return std::unexpected(std::move(r.error()));
            if (auto r = paneManager_->display_registered_pane("serverSelect"); !r)
                return std::unexpected(std::move(r.error()));
            auto addressWidget = multiPlayerMenu_->fetch_child("address");
            if (!addressWidget)
                return std::unexpected(std::move(addressWidget.error()));
            if (*addressWidget) {
                if (auto r = (*addressWidget)->focus(); !r)
                    return std::unexpected(std::move(r.error()));
            }
        }
    }
    if (titleState == TitleState::Quit)
        musicTrackManager_.cancel_all();
    stateReady_ = true;
    return {};
}

std::expected<void, StarException> TitleScreen::back_() {
    // Closing Options or Mods as part of navigation must not start another transition.
    if (switchingState_)
        return {};
    if (titleState_ == TitleState::Options || titleState_ == TitleState::Mods ||
        titleState_ == TitleState::SinglePlayerSelectCharacter ||
        titleState_ == TitleState::MultiPlayerSelectCharacter)
        return switch_state_(TitleState::Main);
    if (titleState_ == TitleState::SinglePlayerCreateCharacter)
        return switch_state_(TitleState::SinglePlayerSelectCharacter);
    if (titleState_ == TitleState::MultiPlayerCreateCharacter ||
        titleState_ == TitleState::MultiPlayerConnect)
        return switch_state_(TitleState::MultiPlayerSelectCharacter);
    return {};
}

std::expected<void, StarException> TitleScreen::render_cursor_() {
    Vec2F cursorPos(cursorScreenPos_);
    Vec2I cursorSize = cursor_->size();
    Vec2I cursorOffset = cursor_->offset();
    float cursorScale = cursor_->scale(interface_scale_());
    auto drawable = cursor_->drawable();
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    cursorPos[0] -= cursorOffset[0] * cursorScale;
    cursorPos[1] -= (cursorSize[1] - cursorOffset[1]) * cursorScale;
    auto hardwareCursor = guiContext_.try_set_cursor(*drawable, cursorOffset, cursorScale);
    if (!hardwareCursor)
        return std::unexpected(std::move(hardwareCursor.error()));
    if (!*hardwareCursor)
        return guiContext_.draw_drawable(*drawable, cursorPos, cursorScale);
    return {};
}

float TitleScreen::interface_scale_() const {
    return guiContext_.interface_scale();
}

}  // namespace Star
