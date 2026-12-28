module;
import std;
import star.algorithm;
import star.json;
import star.json_extra;
import star.xx_hash;
import star.id_map;
import star.lua;
import star.vector;
import star.lua_converters;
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
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.strong_typedef;
import star.rpc_promise;
import star.ordered_map;
import star.byte_array;
import star.encode;
import star.bytes;
import star.format;
import star.time;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.random;
import star.weighted_pool;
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
import star.perlin;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.image;

// Match client include order for SIMD intrinsics used by xxhash.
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
import star.widget_lua_bindings;
import star.lua_game_converters;
import star.inventory_types;
import star.item_descriptor;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.container_entity;
import star.container_interactor;
import star.game_timers;
import star.inventory;
import star.animation;
import star.interface_cursor;
import star.pane_manager;
import star.registered_pane_manager;
import star.main_interface_types;
import star.uuid;
import star.warping;
import star.main_interface;

import star.pane;
import star.item;
import star.lua_components;

import star.base_script_pane;
import star.chat_types;

import star.host_address;
import star.sky_types;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.ai_types;
import star.socket;
import star.tcp;
import star.liquid_types;
import star.tile_sector_array;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.tile_modification;
import star.wiring;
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
import star.lua_root;
import star.cinematic;
import star.portrait_entity;
import star.client_command_processor;

module star.interface_lua_bindings;
import star.client_context;

namespace Star {

// Keep the host borrowed. Check the session before any access, including chat callbacks.
template <typename Action>
static auto bind_interface(std::stop_token const& lifetime, String name, Action action) {
    return [&]<typename... Args>(std::type_identity<std::tuple<Args...>>) {
        return bind_callback(std::move(name),
                             [lifetime, action = std::move(action)](
                                 Args&&... args) -> std::invoke_result_t<Action const&, Args...> {
                                 if (lifetime.stop_requested())
                                     return std::unexpected(GuiException("Interface is detached"));
                                 return action(std::forward<Args>(args)...);
                             });
    }(std::type_identity<typename FunctionTraits<Action>::ArgumentTypes>{});
}

std::expected<LuaCallbacks, StarException>
lua_bindings::make_interface_callbacks(MainInterface& mainInterface) {
    LuaCallbacks callbacks;
    auto lifetime = mainInterface.callback_stop_token();
    auto hudBindings = callbacks.register_all(

        bind_interface(lifetime, "hudVisible",
                       [&mainInterface]() -> std::expected<bool, StarException> {
                           return mainInterface.hud_visible();
                       }),
        bind_interface(lifetime, "setHudVisible",
                       [&mainInterface](bool visible) -> std::expected<void, StarException> {
                           mainInterface.set_hud_visible(visible);
                           return {};
                       }),
        bind_interface(lifetime, "returnToTitle",
                       [&mainInterface]() -> std::expected<void, StarException> {
                           mainInterface.return_to_title();
                           return {};
                       }),
        bind_interface(lifetime, "itemTooltip",
                       [&mainInterface](
                           LuaUserData const& handle) -> std::expected<LuaUserData, StarException> {
                           auto item = handle.get<std::shared_ptr<Item>>();
                           if (!item)
                               return std::unexpected(std::move(item.error()));
                           auto tooltip = mainInterface.item_tooltip(item->get());
                           if (!tooltip)
                               return std::unexpected(std::move(tooltip.error()));
                           return handle.engine().create_userdata(std::move(*tooltip));
                       }),
        bind_interface(lifetime, "playCinematic",
                       [&mainInterface](Json const& config) -> std::expected<void, StarException> {
                           return mainInterface.play_cinematic(config);
                       }),
        bind_callback("bindCanvas",
                      [&mainInterface, lifetime](LuaEngine& engine, String const& name,
                                                 std::optional<bool> ignoreScale)
                          -> std::expected<std::optional<LuaCanvas>, StarException> {
                          if (lifetime.stop_requested())
                              return std::unexpected(GuiException("Interface is detached"));
                          auto canvas =
                              mainInterface.fetch_canvas(name, ignoreScale.value_or(false));
                          if (!canvas)
                              return std::unexpected(std::move(canvas.error()));
                          if (*canvas)
                              return std::optional<LuaCanvas>(
                                  LuaCanvas{.canvas = std::move(*canvas),
                                            .lifetime = engine.promise_lifetime(),
                                            .hostLifetime = lifetime,
                                            .owner = {}});
                          return std::optional<LuaCanvas>{};
                      }));
    if (!hudBindings)
        return std::unexpected(std::move(hudBindings.error()));

    auto paneBindings = callbacks.register_all(

        bind_interface(lifetime, "callPane",
                       [&mainInterface](String const& id, String const& method,
                                        std::optional<JsonArray> arguments)
                           -> std::expected<std::optional<Json>, StarException> {
                           return mainInterface.call_pane(id, method,
                                                          arguments.value_or(JsonArray{}));
                       }),
        bind_interface(lifetime, "sendPaneEvent",
                       [&mainInterface](String const& id, String const& event,
                                        Json payload) -> std::expected<void, StarException> {
                           return mainInterface.send_pane_event(id, event, std::move(payload));
                       }),
        bind_interface(lifetime, "createPane",
                       [&mainInterface](String const& id, Json config,
                                        String const& layer) -> std::expected<void, StarException> {
                           return mainInterface.create_pane(id, std::move(config), layer);
                       }),
        bind_interface(lifetime, "destroyPane",
                       [&mainInterface](String const& id) -> std::expected<void, StarException> {
                           return mainInterface.destroy_pane(id);
                       }),
        bind_interface(lifetime, "session",
                       [&mainInterface]() -> std::expected<Json, StarException> {
                           return mainInterface.ui_session();
                       }),
        bind_interface(lifetime, "paneIdAvailable",
                       [](String const& id) -> std::expected<bool, StarException> {
                           return MainInterface::pane_id_available(id);
                       }),
        bind_interface(lifetime, "paneInputTargets",
                       [&mainInterface]() -> std::expected<JsonArray, StarException> {
                           return mainInterface.pane_input_targets();
                       }),
        bind_interface(lifetime, "paneLayerOccupied",
                       [&mainInterface](String const& layer) -> std::expected<bool, StarException> {
                           return mainInterface.pane_layer_occupied(layer);
                       }));
    if (!paneBindings)
        return std::unexpected(std::move(paneBindings.error()));

    auto visibilityBindings = callbacks.register_all(

        bind_interface(lifetime, "paneDisplayed",
                       [&mainInterface](String const& name) -> std::expected<bool, StarException> {
                           auto pane = mainInterface.find_registered_pane(name);
                           if (!pane)
                               return std::unexpected(std::move(pane.error()));
                           return *pane && (*pane)->is_displayed();
                       }),
        bind_interface(lifetime, "paneVisible",
                       [&mainInterface](String const& name) -> std::expected<bool, StarException> {
                           auto pane = mainInterface.find_registered_pane(name);
                           if (!pane)
                               return std::unexpected(std::move(pane.error()));
                           return *pane && (*pane)->is_displayed() && (*pane)->visibility();
                       }),
        bind_interface(lifetime, "cinematicActive",
                       [&mainInterface]() -> std::expected<bool, StarException> {
                           return mainInterface.cinematic_active();
                       }),
        bind_interface(lifetime, "cursorWorldPosition",
                       [&mainInterface]() -> std::expected<Vec2F, StarException> {
                           return mainInterface.cursor_world_position();
                       }));
    if (!visibilityBindings)
        return std::unexpected(std::move(visibilityBindings.error()));

    auto travelBindings = callbacks.register_all(

        bind_interface(lifetime, "travelState",
                       [&mainInterface]() -> std::expected<Json, StarException> {
                           return mainInterface.travel_state();
                       }),
        bind_interface(lifetime, "travel",
                       [&mainInterface](String const& operation, std::optional<String> member)
                           -> std::expected<bool, StarException> {
                           std::optional<Uuid> target;
                           if (member) {
                               auto parsed = Uuid::from_hex((*member).utf8());
                               if (!parsed)
                                   return std::unexpected(std::move(parsed.error()));
                               target = *parsed;
                           }
                           return mainInterface.travel(operation, target);
                       }),
        bind_interface(lifetime, "portraitEntity",
                       [&mainInterface](LuaEngine& engine, std::optional<EntityId> id)
                           -> std::expected<std::optional<LuaUserData>, StarException> {
                           auto entity = mainInterface.portrait_entity(id);
                           if (!entity)
                               return std::optional<LuaUserData>{};
                           auto handle = engine.create_userdata(std::move(entity));
                           if (!handle)
                               return std::unexpected(std::move(handle.error()));
                           return std::optional<LuaUserData>(std::move(*handle));
                       }),
        bind_interface(lifetime, "cursorView",
                       [&mainInterface]() -> std::expected<Json, StarException> {
                           return mainInterface.cursor_view();
                       }),
        bind_interface(lifetime, "inventoryChanged",
                       [&mainInterface]() -> std::expected<bool, StarException> {
                           return mainInterface.inventory_changed();
                       }));
    if (!travelBindings)
        return std::unexpected(std::move(travelBindings.error()));

    auto displayBindings = callbacks.register_all(

        bind_interface(lifetime, "togglePane",
                       [&mainInterface](String const& id) -> std::expected<void, StarException> {
                           return mainInterface.toggle_pane(id);
                       }),
        bind_interface(lifetime, "bindRegisteredPane",
                       [&mainInterface](String const& name)
                           -> std::expected<std::optional<LuaCallbacks>, StarException> {
                           auto pane = mainInterface.find_registered_pane(name);
                           if (!pane)
                               return std::unexpected(std::move(pane.error()));
                           if (!*pane)
                               return std::optional<LuaCallbacks>{};
                           auto bound = (*pane)->make_pane_callbacks();
                           if (!bound)
                               return std::unexpected(std::move(bound.error()));
                           return std::optional<LuaCallbacks>(std::move(*bound));
                       }),
        bind_interface(lifetime, "displayRegisteredPane",
                       [&mainInterface](String const& name) -> std::expected<void, StarException> {
                           return mainInterface.display_registered_pane(name);
                       }),
        bind_interface(lifetime, "scale",
                       [&mainInterface]() -> std::expected<float, StarException> {
                           return mainInterface.context().interface_scale();
                       }),
        bind_interface(lifetime, "queueMessage",
                       [&mainInterface](String const& message, std::optional<float> cooldown,
                                        std::optional<float> spring)
                           -> std::expected<void, StarException> {
                           return mainInterface.queue_message(message, cooldown,
                                                              spring.value_or(0));
                       }));
    if (!displayBindings)
        return std::unexpected(std::move(displayBindings.error()));
    return callbacks;
}

std::expected<LuaCallbacks, StarException>
lua_bindings::make_chat_callbacks(MainInterface& mainInterface, UniverseClient& client) {
    LuaCallbacks callbacks;
    auto lifetime = mainInterface.callback_stop_token();
    auto chatBindings = callbacks.register_all(

        bind_interface(lifetime, "send",
                       [&client](String const& message, std::optional<String> modeName,
                                 std::optional<bool> speak, std::optional<JsonObject> data)
                           -> std::expected<void, StarException> {
                           ChatSendMode mode = ChatSendMode::Broadcast;
                           if (modeName) {
                               auto parsed = enum_value<CHAT_SEND_MODE_NAMES>(*modeName);
                               if (!parsed)
                                   return std::unexpected(std::move(parsed.error()));
                               mode = *parsed;
                           }
                           return client.send_chat(message, mode, speak, std::move(data));
                       }),
        bind_callback("parseArguments",
                      [](String const& args) -> std::expected<LuaVariadic<Json>, StarException> {
                          auto values = Json::parse_sequence(args).and_then(&Json::as<JsonArray>);
                          if (!values)
                              return std::unexpected(std::move(values.error()));
                          return LuaVariadic<Json>(std::move(*values));
                      }),
        bind_interface(lifetime, "command",
                       [&mainInterface](
                           String const& command) -> std::expected<StringList, StarException> {
                           return mainInterface.execute_client_command(command);
                       }),
        bind_interface(lifetime, "addMessage",
                       [&client, &mainInterface](String const& text, std::optional<Json> config)
                           -> std::expected<void, StarException> {
                           ChatReceivedMessage message{{MessageContext::Mode::CommandResult},
                                                       client.client_context()->connection_id(),
                                                       "",
                                                       text};
                           bool showPane = true;
                           if (config) {
                               auto mode = config->opt<String>("mode");
                               if (!mode)
                                   return std::unexpected(std::move(mode.error()));
                               if (*mode) {
                                   auto parsed = enum_value<MESSAGE_CONTEXT_MODE_NAMES>(**mode);
                                   if (!parsed)
                                       return std::unexpected(std::move(parsed.error()));
                                   message.context.mode = *parsed;
                               }
                               auto channel = config->opt<String>("channelName");
                               if (!channel)
                                   return std::unexpected(std::move(channel.error()));
                               if (*channel)
                                   message.context.channelName = std::move(**channel);
                               auto portrait = config->opt<String>("portrait");
                               if (!portrait)
                                   return std::unexpected(std::move(portrait.error()));
                               if (*portrait)
                                   message.portrait = std::move(**portrait);
                               auto nickname = config->opt<String>("fromNick");
                               if (!nickname)
                                   return std::unexpected(std::move(nickname.error()));
                               if (*nickname)
                                   message.fromNick = std::move(**nickname);
                               auto fromConnection =
                                   chat_connection_id(*config, message.fromConnection);
                               if (!fromConnection)
                                   return std::unexpected(std::move(fromConnection.error()));
                               message.fromConnection = *fromConnection;
                               auto show = config->get<bool>("showPane", true);
                               if (!show)
                                   return std::unexpected(std::move(show.error()));
                               showPane = *show;
                           }
                           return mainInterface.add_chat_messages({std::move(message)}, showPane);
                       }),
        bind_interface(lifetime, "input",
                       [&mainInterface]() -> std::expected<String, StarException> {
                           auto value = mainInterface.call_ui("chat", "currentChat", {});
                           if (!value)
                               return std::unexpected(std::move(value.error()));
                           if (!*value)
                               return std::unexpected(
                                   GuiException("Chat pane does not export currentChat"));
                           return (**value).as<String>();
                       }),
        bind_interface(lifetime, "setInput",
                       [&mainInterface](String const& text, std::optional<bool> moveCursor)
                           -> std::expected<bool, StarException> {
                           auto value = mainInterface.call_ui("chat", "setCurrentChat",
                                                              {text, moveCursor.value_or(false)});
                           if (!value)
                               return std::unexpected(std::move(value.error()));
                           if (!*value)
                               return std::unexpected(
                                   GuiException("Chat pane does not export setCurrentChat"));
                           return (**value).as<bool>();
                       }),
        bind_interface(lifetime, "clear",
                       [&mainInterface](
                           std::optional<std::size_t> count) -> std::expected<void, StarException> {
                           auto value = mainInterface.call_ui("chat", "clear",
                                                              {count ? Json(*count) : Json()});
                           if (!value)
                               return std::unexpected(std::move(value.error()));
                           return {};
                       }));
    if (!chatBindings)
        return std::unexpected(std::move(chatBindings.error()));
    return callbacks;
}

}  // namespace Star
