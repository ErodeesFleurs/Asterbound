import star.json_extra;
import std;
import star.team_client;
import star.optional;
import star.json;
import star.xx_hash;
import star.algorithm;
import star.id_map;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.ordered_map;
import star.vector;
import star.poly;
import star.game_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.logging;
import star.fault_isolation;
import star.output_proxy;
import star.lexical_cast;
import star.casting;
import star.input_event;
import star.font;
import star.input;
import star.string;
import star.text;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.interpolation;
import star.image;
import star.math_common;
import star.lru_cache;
import star.time;
import star.ttl_cache;
import star.perlin;
import star.random_point;
import star.rpc_promise;
import star.byte_array;
import star.encode;
import star.bytes;
import star.format;
import star.strong_typedef;
import star.ordered_set;
import star.io_device;
import star.ref_ptr;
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
import star.btree_database;
import star.a_star;
import star.periodic_function;
import star.lua;

import star.lua_root;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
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
import star.socket;
import star.tcp;
import star.tile_sector_array;
import star.world_layout;
import star.tile_modification;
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
import star.universe_client_lua_bindings;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.container_entity;
import star.inventory;
import star.interface_cursor;
import star.main_interface;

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

import star.container_interactor;
import star.widget_parsing;
import star.gui_reader;

import star.container_interface;

import star.liquid_types;
import star.collision_generator;
import star.world_tiles;
import star.entity_rendering_types;
import star.sky_parameters;
import star.sky_render_data;
import star.plant_database;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.material_render_profile;
import star.tile_drawer;
import star.tile_painter;
import star.environment_painter;
import star.world_camera;
import star.world_painter;
import star.item_descriptor;
import star.item_recipe;

import star.crafting_interface;

import star.merchant_interface;

import star.uuid;

import star.songbook;

import star.confirmation_dialog;

import star.join_request_dialog;
import star.game_timers;
import star.pane_manager;
import star.cinematic;
import star.client_command_processor;

import star.base_script_pane;
import star.chat_types;

import star.configuration;

import star.registered_pane_manager;

import star.main_interface_types;

import star.options_menu;

import star.inventory_types;

import star.world_geometry;
import star.wiring;

import star.wire_interface;

import star.progress_widget;
import star.label_widget;

import star.canvas_widget;
import star.item_slot_widget;
import star.button_group;
import star.button_widget;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.lounging_entities;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.nametag_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.player;
import star.player_log;
import star.aggressive_entity;
import star.scripted_entity;
import star.monster_database;
import star.effect_emitter;
import star.monster;
import star.item_drop;
import star.item;
import star.item_tooltip;

import star.quest_descriptor;
import star.ai_types;
import star.warping;

import star.tech_database;

import star.ai_interface;
import star.fireable_item;
import star.tool_user_entity;

import star.player_universe_map;

import star.teleport_dialog;

import star.chat_bubble_separation;

import star.nameplate_painter;

import star.quest_indicator_painter;

import star.script_pane;
import star.warp_target_entity;
import star.world_template;

import star.radio_message_database;

import star.chat_action;

import star.chat_bubble_manager;
import star.npc_database;
import star.npc;

import star.char_selection;

import star.inspection_tool;
import star.active_item;
import star.http_trust_dialog;
import star.image_metadata_database;
import star.celestial_database;

import star.player_inventory;
import star.client_context;
import star.player_storage;

import star.quest_manager;
import star.interface_lua_bindings;
import star.world_lua_bindings;
import star.player_lua_bindings;
import star.status_controller_lua_bindings;
import star.celestial_lua_bindings;
import star.team_client_lua_bindings;
import star.songbook_lua_bindings;

namespace Star {

namespace {

template <typename T>
std::expected<void, StarException>
install_pane(MainInterfacePaneManager& paneManager, MainInterfacePanes id, PaneLayer layer,
             std::expected<std::shared_ptr<T>, StarException> pane, std::shared_ptr<T>& destination,
             PaneManager::DismissCallback dismissed = {}) {
    if (!pane)
        return std::unexpected(std::move(pane.error()));
    if (auto registered = paneManager.register_pane(id, layer, *pane, std::move(dismissed));
        !registered)
        return std::unexpected(std::move(registered.error()));
    destination = std::move(*pane);
    return {};
}

// Only for rejected configuration or an unpublished pane. Dismissal, script hooks and
// inventory changes have their own commit points and must not be classified here.
std::expected<void, StarException> reject_pane(MainInterface& ui, std::string_view kind,
                                                EntityId source, StarException error) {
    if (!recoverable_content_error<WidgetParserException, GUIBuilderException, GuiException,
                                   MapException, ColorException, ItemException>(error))
        return std::unexpected(std::move(error));
    return ui.context().root().logger().warn_exception(
        Star::format("Ignoring malformed {} from entity {}", kind, source), error);
}

std::expected<float, StarException> adjacent_gap(GuiContext& context) {
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return (*assets)->json("/interface.config:bringAdjacentWindowGap").and_then(&Json::as<float>);
}

template <typename ScriptHost>
std::expected<void, StarException>
bind_ui_capabilities(ScriptHost& host, std::shared_ptr<LuaRoot> const& root,
                     Map<String, LuaCallbacks> const& capabilities) {
    for (auto const& entry : capabilities) {
        if (auto removed = host.remove_callbacks(entry.first); !removed)
            return std::unexpected(std::move(removed.error()));
        if (auto added = host.add_callbacks(entry.first, entry.second); !added)
            return std::unexpected(std::move(added.error()));
    }
    return host.set_lua_root(root);
}

}  // namespace

MainInterface::MainInterface(GuiContext& guiContext, std::shared_ptr<UniverseClient> client,
                             std::shared_ptr<WorldPainter> painter,
                             std::shared_ptr<Cinematic> cinematicOverlay)
    : guiContext_(guiContext),
      client_(std::move(client)),
      worldPainter_(std::move(painter)),
      cinematicOverlay_(std::move(cinematicOverlay)),
      paneManager_(guiContext),
      faultNotifications_(guiContext.root().logger()),
      containerInteractor_(std::make_shared<ContainerInteractor>()) {}

std::expected<std::unique_ptr<MainInterface>, StarException>
MainInterface::create(GuiContext& guiContext, std::shared_ptr<UniverseClient> client,
                      std::shared_ptr<WorldPainter> painter,
                      std::shared_ptr<Cinematic> cinematicOverlay) {
    auto interface = std::unique_ptr<MainInterface>(new MainInterface(guiContext, std::move(client),
                                                                      std::move(painter),
                                                                      std::move(cinematicOverlay)));
    auto initialized = interface->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return interface;
}

std::expected<void, StarException> MainInterface::initialize_() {
    auto config = MainInterfaceConfig::load_from_assets(context());
    if (!config)
        return std::unexpected(std::move(config.error()));
    clientCommandProcessor_ =
        std::make_shared<ClientCommandProcessor>(context(), client_, cinematicOverlay_,
                                                 paneManager_, std::move((*config)->macroCommands));
    config_ = std::move(*config);
    auto cursor = InterfaceCursor::create(context());
    if (!cursor)
        return std::unexpected(std::move(cursor.error()));
    cursor_ = std::move(*cursor);
    if (auto initialized = paneManager_.initialize(); !initialized)
        return std::unexpected(std::move(initialized.error()));

    GuiReader itemSlotReader(context());
    auto slot = itemSlotReader.make_single("cursorItemSlot", config_->cursorItemSlot);
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    auto cursorItem = convert<ItemSlotWidget>(*slot);
    if (!cursorItem)
        return std::unexpected(std::move(cursorItem.error()));
    cursorItem_ = std::move(*cursorItem);

    debugSpatialClearTimer_ = GameTimer(config_->debugSpatialClearTime);
    debugMapClearTimer_ = GameTimer(config_->debugMapClearTime);

    if (auto initialized = bind_player_panes_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto initialized = init_main_bar_panes_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto initialized = init_ui_controller_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto initialized = init_character_swap_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return init_world_overlays_();
}

std::expected<void, StarException> MainInterface::handle_inventory_dismissed_() {
    if (!preparingPlayerReload_) {
        if (auto player = client_->main_player()) {
            if (auto cleared = player->clear_swap(); !cleared)
                return std::unexpected(std::move(cleared.error()));
        }
    }
    if (containerPane_) {
        containerPane_->dismiss();
        containerPane_.reset();
        if (auto closed = containerInteractor_->close_container(); !closed)
            return std::unexpected(std::move(closed.error()));
    }
    for (EntityId id : interactionScriptPanes_.key_view()) {
        auto pane = as<ScriptPane>(interactionScriptPanes_[id]);
        if (paneManager_.is_displayed(pane)) {
            auto withInventory = pane->open_with_inventory();
            if (!withInventory)
                return std::unexpected(std::move(withInventory.error()));
            if (*withInventory)
                pane->dismiss();
        }
    }
    return {};
}

std::expected<void, StarException> MainInterface::init_main_bar_panes_() {
    auto ai = AiInterface::create(context(), client_);
    if (!ai)
        return std::unexpected(std::move(ai.error()));
    if (auto result = paneManager_.register_pane(MainInterfacePanes::Ai, PaneLayer::Window, *ai);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            install_pane(paneManager_, MainInterfacePanes::Options, PaneLayer::ModalWindow,
                         OptionsMenu::create(context(), paneManager_, client_), optionsMenu_);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            install_pane(paneManager_, MainInterfacePanes::Confirmation, PaneLayer::ModalWindow,
                         ConfirmationDialog::create(context()), confirmationDialog_);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = init_http_trust_dialog_(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            install_pane(paneManager_, MainInterfacePanes::JoinRequest, PaneLayer::ModalWindow,
                         JoinRequestDialog::create(context()), joinRequestDialog_);
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> MainInterface::bind_player_panes_() {
    auto const player = client_->main_player();
    auto const world = client_->world_client();
    auto inventory = InventoryPane::create(context(), *this, player, containerInteractor_);
    if (!inventory)
        return std::unexpected(std::move(inventory.error()));
    if (auto cleared = (*inventory)->clear_changed_slots(); !cleared)
        return std::unexpected(std::move(cleared.error()));
    auto crafting =
        CraftingPane::create(context(), world, player, JsonObject{{"filter", JsonArray{"plain"}}},
                             player->entity_id());
    if (!crafting)
        return std::unexpected(std::move(crafting.error()));
    auto wire = WirePane::create(context(), world, player, worldPainter_);
    if (!wire)
        return std::unexpected(std::move(wire.error()));
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto mmUpgrade = (*assets)->json("/interface.config:mainBar.mmUpgrade");
    if (!mmUpgrade)
        return std::unexpected(std::move(mmUpgrade.error()));
    auto mmUpgradeConfig =
        mmUpgrade->get<String>("scriptPane", "/interface/scripted/mmupgrade/mmupgradegui.config");
    if (!mmUpgradeConfig)
        return std::unexpected(std::move(mmUpgradeConfig.error()));
    auto upgradePane = ScriptPane::create(context(), client_, *mmUpgradeConfig);
    if (!upgradePane)
        return std::unexpected(std::move(upgradePane.error()));
    auto collections = (*assets)->json("/interface.config:mainBar.collections");
    if (!collections)
        return std::unexpected(std::move(collections.error()));
    auto collectionConfig =
        collections->get<String>("scriptPane",
                                 "/interface/scripted/collections/collectionsgui.config");
    if (!collectionConfig)
        return std::unexpected(std::move(collectionConfig.error()));
    auto collectionsPane = ScriptPane::create(context(), client_, *collectionConfig);
    if (!collectionsPane)
        return std::unexpected(std::move(collectionsPane.error()));

    auto replace =
        [&](MainInterfacePanes id, PaneLayer layer, auto& destination, auto pane,
            PaneManager::DismissCallback dismissed = {}) -> std::expected<void, StarException> {
        if (!pane)
            return std::unexpected(std::move(pane.error()));
        auto installed = destination
                             ? paneManager_.replace_pane(id, layer, *pane, std::move(dismissed))
                             : paneManager_.register_pane(id, layer, *pane, std::move(dismissed));
        if (!installed)
            return installed;
        destination = std::move(*pane);
        return {};
    };
    auto oldInventory = inventoryWindow_;
    auto inventoryDismissed = [this](std::shared_ptr<Pane> const&) {
        return handle_inventory_dismissed_();
    };
    if (auto installed = replace(MainInterfacePanes::Inventory, PaneLayer::Window, inventoryWindow_,
                                 std::move(inventory), inventoryDismissed);
        !installed)
        return std::unexpected(std::move(installed.error()));
    if (oldInventory)
        oldInventory->detach_interface();
    if (auto installed = replace(MainInterfacePanes::CraftingPlain, PaneLayer::Window,
                                 plainCraftingWindow_, std::move(crafting));
        !installed)
        return std::unexpected(std::move(installed.error()));
    if (auto installed = replace(MainInterfacePanes::MmUpgrade, PaneLayer::Window, mmUpgrade_,
                                 std::move(upgradePane));
        !installed)
        return std::unexpected(std::move(installed.error()));
    if (auto installed = replace(MainInterfacePanes::Collections, PaneLayer::Window, collections_,
                                 std::move(collectionsPane));
        !installed)
        return std::unexpected(std::move(installed.error()));
    if (auto installed = replace(MainInterfacePanes::WireInterface, PaneLayer::World,
                                 wireInterface_, std::move(wire));
        !installed)
        return std::unexpected(std::move(installed.error()));
    player->set_wire_connector(std::ref(*wireInterface_));

    return {};
}

std::expected<void, StarException> MainInterface::init_character_swap_() {
    auto selection = CharSelectionPane::create(
        context(), client_->player_storage(),
        []() -> std::expected<void, StarException> { return {}; },
        [this, lifetime = callback_stop_token()](
            std::shared_ptr<Player> mainPlayer) -> std::expected<void, StarException> {
            if (lifetime.stop_requested())
                return std::unexpected(GuiException("Main interface is detached"));
            auto playerUuid = mainPlayer->uuid();
            if (!playerUuid)
                return std::unexpected(std::move(playerUuid.error()));
            if (auto result = client_->switch_player(*playerUuid); !result)
                return std::unexpected(std::move(result.error()));
            auto configuration = context().root().configuration();
            if (!configuration)
                return std::unexpected(std::move(configuration.error()));
            auto moveToFrontConfig = (*configuration)->get("characterSwapMovesToFront", false);
            if (!moveToFrontConfig)
                return std::unexpected(std::move(moveToFrontConfig.error()));
            auto moveToFront = moveToFrontConfig->as<bool>();
            if (!moveToFront)
                return std::unexpected(std::move(moveToFront.error()));
            if (*moveToFront) {
                if (auto result = client_->player_storage()->move_to_front(*playerUuid); !result)
                    return std::unexpected(std::move(result.error()));
            }
            auto dismissAfterSwapConfig = (*configuration)->get("characterSwapDismisses", false);
            if (!dismissAfterSwapConfig)
                return std::unexpected(std::move(dismissAfterSwapConfig.error()));
            auto dismissAfterSwap = dismissAfterSwapConfig->as<bool>();
            if (!dismissAfterSwap)
                return std::unexpected(std::move(dismissAfterSwap.error()));
            if (*dismissAfterSwap)
                return paneManager_.dismiss_registered_pane(MainInterfacePanes::CharacterSwap)
                    .transform([](bool) {});
            return {};
        },
        [](Uuid, PlayerStorage::StoredPlayerSnapshot) -> std::expected<void, StarException> {
            return {};
        });
    if (!selection)
        return std::unexpected(std::move(selection.error()));
    auto charSelectionMenu = std::move(*selection);
    if (auto result = charSelectionMenu->set_read_only(true); !result)
        return std::unexpected(std::move(result.error()));
    charSelectionMenu->set_anchor(PaneAnchor::Center);
    charSelectionMenu->unlock_position();
    auto backgrounds = charSelectionMenu->get_bg();
    backgrounds.header = std::move(backgrounds.body);
    if (auto result = charSelectionMenu->set_bg(backgrounds); !result)
        return std::unexpected(std::move(result.error()));
    auto dismissLabel = charSelectionMenu->require_child("toggleDismissLabel");
    if (!dismissLabel)
        return std::unexpected(std::move(dismissLabel.error()));
    if (auto result = (*dismissLabel)->set_visibility(true); !result)
        return std::unexpected(std::move(result.error()));
    auto toggleDismiss = charSelectionMenu->require_child<ButtonWidget>("toggleDismissCheckbox");
    if (!toggleDismiss)
        return std::unexpected(std::move(toggleDismiss.error()));
    auto configuration = context().root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto dismissAfterSwapConfig = (*configuration)->get("characterSwapDismisses", false);
    if (!dismissAfterSwapConfig)
        return std::unexpected(std::move(dismissAfterSwapConfig.error()));
    auto dismissAfterSwap = dismissAfterSwapConfig->as<bool>();
    if (!dismissAfterSwap)
        return std::unexpected(std::move(dismissAfterSwap.error()));
    (*toggleDismiss)->set_checked(*dismissAfterSwap);
    if (auto result = (*toggleDismiss)->set_visibility(true); !result)
        return std::unexpected(std::move(result.error()));
    return paneManager_.register_pane(MainInterfacePanes::CharacterSwap, PaneLayer::Window,
                                      charSelectionMenu);
}

std::expected<void, StarException> MainInterface::init_world_overlays_() {
    auto nameplates = NameplatePainter::create(context());
    if (!nameplates)
        return std::unexpected(std::move(nameplates.error()));
    nameplatePainter_ = std::move(*nameplates);
    questIndicatorPainter_ = std::make_unique<QuestIndicatorPainter>(context(), client_);
    auto bubbles = ChatBubbleManager::create(context());
    if (!bubbles)
        return std::unexpected(std::move(bubbles.error()));
    chatBubbleManager_ = std::move(*bubbles);
    return {};
}

std::expected<LuaCallbacks, StarException> MainInterface::make_client_callbacks() {
    auto lifetime = callback_stop_token();
    auto characterCallbacks = lua_bindings::make_client_character_callbacks(*client_, lifetime);
    if (!characterCallbacks)
        return std::unexpected(std::move(characterCallbacks.error()));
    auto callbacks = std::move(*characterCallbacks);
    auto storage = client_->player_storage();
    if (auto added = callbacks.register_callback(
            "storage",
            [storage, lifetime](String const& key) -> std::expected<LuaCallbacks, StarException> {
                if (lifetime.stop_requested())
                    return std::unexpected(GuiException("Interface is detached"));
                if (key.empty() || key == "order")
                    return std::unexpected(
                        GuiException("Storage must name a non-reserved metadata namespace"));
                LuaCallbacks scoped;
                if (auto added =
                        scoped.register_callback("get",
                                                 [storage, key,
                                                  lifetime](std::optional<Json> fallback)
                                                     -> std::expected<Json, StarException> {
                                                     if (lifetime.stop_requested())
                                                         return std::unexpected(
                                                             GuiException("Interface is detached"));
                                                     auto value = storage->get_metadata(key);
                                                     if (value.is_null() && fallback)
                                                         return std::move(*fallback);
                                                     return value;
                                                 });
                    !added)
                    return std::unexpected(std::move(added.error()));
                if (auto added =
                        scoped.register_callback("set",
                                                 [storage, key, lifetime](Json value)
                                                     -> std::expected<void, StarException> {
                                                     if (lifetime.stop_requested())
                                                         return std::unexpected(
                                                             GuiException("Interface is detached"));
                                                     return storage->set_metadata(key,
                                                                                  std::move(value));
                                                 });
                    !added)
                    return std::unexpected(std::move(added.error()));
                return scoped;
            });
        !added)
        return std::unexpected(std::move(added.error()));
    return callbacks;
}

Json MainInterface::ui_session() const {
    return JsonObject{{"hasPlayer", static_cast<bool>(uiPlayer_)},
                      {"inWorld", uiInWorld_},
                      {"playerGeneration", uiPlayerGeneration_},
                      {"worldGeneration", uiWorldGeneration_}};
}

std::expected<std::shared_ptr<Pane>, StarException>
MainInterface::item_tooltip(std::shared_ptr<Item> const& item) {
    return item_tooltip_builder::build_item_tooltip(context(), item, uiPlayer_);
}

std::expected<void, StarException> MainInterface::play_cinematic(Json const& config) {
    return cinematicOverlay_->load(config);
}

bool MainInterface::cinematic_active() const {
    return !cinematicOverlay_->completed();
}

std::expected<void, StarException> MainInterface::init_ui_controller_() {
    uiController_ = std::make_unique<LuaUpdateScript>(context().root());
    // Session capability replacement is an integration boundary, not a policy
    // installed independently on every pane. LuaBaseComponent owns script reload.
    if (auto scripts = uiController_->set_script("/interface/asterbound/ui/controller.lua");
        !scripts)
        return std::unexpected(std::move(scripts.error()));
    return synchronize_ui_session_();
}

std::expected<void, StarException> MainInterface::synchronize_ui_session_() {
    if (!uiController_)
        return {};
    auto player = client_->main_player();
    auto songbook = player ? player->songbook() : std::shared_ptr<Songbook>{};
    auto world = client_->world_client();
    auto team = client_->team_client();
    auto luaRoot = client_->lua_root();
    auto worldId =
        client_->client_context() ? client_->client_context()->player_world_id() : WorldId{};
    bool inWorld = world && world->in_world();
    auto generation = luaRoot->generation();
    // /swap disk-loads another character into the existing Player allocation.
    // Keep identity separately from the borrowed object, whose UUID can mutate.
    std::optional<Uuid> playerUuid;
    if (player) {
        auto uuid = player->uuid();
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        playerUuid = *uuid;
    }
    bool playerChanged = player != uiPlayer_ || playerUuid != uiPlayerUuid_;
    if (!playerChanged && songbook == uiSongbook_ && world == uiWorld_ && team == uiTeam_ &&
        luaRoot == uiRoot_ && generation == uiRootGeneration_ && worldId == uiWorldId_ &&
        inWorld == uiInWorld_)
        return {};

    bool worldChanged = world != uiWorld_ || worldId != uiWorldId_ || inWorld != uiInWorld_;
    Json next = JsonObject{{"hasPlayer", static_cast<bool>(player)},
                           {"inWorld", inWorld},
                           {"playerGeneration", uiPlayerGeneration_ + (playerChanged ? 1 : 0)},
                           {"worldGeneration", uiWorldGeneration_ + (worldChanged ? 1 : 0)}};
    if (uiController_->initialized()) {
        auto suspended = recover_lua_script_error(uiController_->invoke<Json>("suspend", next));
        if (!suspended)
            return std::unexpected(std::move(suspended.error()));
    }
    // Uninit every borrowing context while the old targets are still retained.
    // Script hooks may change the registry; retain snapshot ownership.
    for (auto const& instance : paneInstances_.values()) {
        if (auto stopped = instance.first->stop_scripts(); !stopped)
            return std::unexpected(std::move(stopped.error()));
    }
    if (auto stopped = recover_lua_script_error(uiController_->uninit()); !stopped)
        return std::unexpected(std::move(stopped.error()));
    uiCapabilities_.clear();
    uiPlayer_ = std::move(player);
    uiPlayerUuid_ = std::move(playerUuid);
    // Player::diskLoad can replace this object in-place. Keep the old service
    // alive until every borrowing context above has retired its callback scope.
    uiSongbook_ = std::move(songbook);
    uiWorld_ = std::move(world);
    uiTeam_ = std::move(team);
    uiRoot_ = std::move(luaRoot);
    uiWorldId_ = std::move(worldId);
    uiRootGeneration_ = generation;
    uiInWorld_ = inWorld;
    if (worldChanged)
        ++uiWorldGeneration_;
    if (playerChanged)
        ++uiPlayerGeneration_;

    // Root common services remain inherited, but borrowed session services are
    // always explicit. An unavailable target must shadow any previous session's
    // root table, not accidentally inherit callbacks into a released target.
    uiCapabilities_.set("player", LuaCallbacks{});
    uiCapabilities_.set("status", LuaCallbacks{});
    uiCapabilities_.set("world", LuaCallbacks{});
    uiCapabilities_.set("team", LuaCallbacks{});
    uiCapabilities_.set("songbook", LuaCallbacks{});
    if (uiPlayer_) {
        auto callbacks = lua_bindings::make_player_callbacks(context().root(), *uiPlayer_);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        uiCapabilities_.set("player", std::move(*callbacks));
        auto status =
            lua_bindings::make_status_controller_callbacks(uiPlayer_->status_controller());
        if (!status)
            return std::unexpected(std::move(status.error()));
        uiCapabilities_.set("status", std::move(*status));
    }
    if (uiSongbook_) {
        auto callbacks = lua_bindings::make_songbook_callbacks(*uiSongbook_);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        uiCapabilities_.set("songbook", std::move(*callbacks));
    }
    if (uiInWorld_) {
        auto callbacks =
            lua_bindings::make_world_callbacks(context().root().spatial_logger(), *uiWorld_);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        uiCapabilities_.set("world", std::move(*callbacks));
    }
    if (uiTeam_) {
        auto callbacks = lua_bindings::make_team_client_callbacks(*uiTeam_);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        uiCapabilities_.set("team", std::move(*callbacks));
    }
    auto celestial = lua_bindings::make_celestial_callbacks(context().root(), *client_);
    if (!celestial)
        return std::unexpected(std::move(celestial.error()));
    uiCapabilities_.set("celestial", std::move(*celestial));
    auto chat = lua_bindings::make_chat_callbacks(*this, *client_);
    if (!chat)
        return std::unexpected(std::move(chat.error()));
    uiCapabilities_.set("chat", std::move(*chat));
    auto interfaceCallbacks = lua_bindings::make_interface_callbacks(*this);
    if (!interfaceCallbacks)
        return std::unexpected(std::move(interfaceCallbacks.error()));
    uiCapabilities_.set("interface", std::move(*interfaceCallbacks));
    auto client = make_client_callbacks();
    if (!client)
        return std::unexpected(std::move(client.error()));
    uiCapabilities_.set("client", std::move(*client));
    for (auto const& entry : paneInstances_) {
        if (auto bound = bind_ui_capabilities(*entry.second.first, uiRoot_, uiCapabilities_);
            !bound)
            return std::unexpected(std::move(bound.error()));
    }
    if (auto bound = bind_ui_capabilities(*uiController_, uiRoot_, uiCapabilities_); !bound)
        return std::unexpected(std::move(bound.error()));
    auto initialized = recover_lua_script_error(uiController_->init());
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    for (auto const& instance : paneInstances_.values()) {
        if (paneManager_.is_displayed(instance.first)) {
            if (auto resumed = instance.first->resume_scripts(); !resumed)
                return std::unexpected(std::move(resumed.error()));
        }
    }
    return {};
}

std::expected<bool, StarException> MainInterface::pane_id_available(String const& id) {
    if (id.empty() || id == "$ui")
        return false;
    return maybe_enum_value<MAIN_INTERFACE_PANES_NAMES>(id).transform(
        [](auto type) { return !type; });
}

std::expected<JsonArray, StarException> MainInterface::pane_input_targets() const {
    auto targets = paneManager_.input_target_panes();
    if (!targets)
        return std::unexpected(std::move(targets.error()));
    JsonArray ids;
    for (auto const& pane : *targets) {
        if (auto id = paneIds_.maybe(pane))
            ids.emplace_back(id->get());
    }
    return ids;
}

std::expected<bool, StarException> MainInterface::pane_layer_occupied(String const& layer) const {
    auto parsed = enum_value<PANE_LAYER_NAMES>(layer);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    return paneManager_.has_pane({*parsed});
}

std::expected<void, StarException> MainInterface::create_pane(String const& id, Json config,
                                                              String const& layer) {
    auto available = pane_id_available(id);
    if (!available)
        return std::unexpected(std::move(available.error()));
    if (!*available || paneInstances_.contains(id))
        return std::unexpected(
            GuiException(Star::format("Pane id '{}' is already registered", id)));
    auto parsed = enum_value<PANE_LAYER_NAMES>(layer);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto pane = BaseScriptPane::create(context(), std::move(config));
    if (!pane)
        return std::unexpected(std::move(pane.error()));
    if (auto bound = bind_ui_capabilities(**pane, uiRoot_, uiCapabilities_); !bound)
        return std::unexpected(std::move(bound.error()));
    auto entry = paneInstances_.try_emplace(id, std::move(*pane), *parsed).first;
    paneIds_.emplace(entry->second.first, std::cref(entry->first));
    return {};
}

std::expected<void, StarException> MainInterface::destroy_pane(String const& id) {
    auto instance = paneInstances_.find(id);
    if (instance == paneInstances_.end())
        return {};
    // Dismissal hooks can destroy this id again or register its replacement.
    std::shared_ptr<Pane> pane = std::move(instance->second.first);
    paneIds_.remove(pane);
    paneInstances_.erase(instance);
    auto dismissed = paneManager_.dismiss_if_displayed(pane);
    if (!dismissed)
        return std::unexpected(std::move(dismissed.error()));
    if (!*dismissed)
        return pane->dismissed();
    return {};
}

std::expected<std::shared_ptr<Pane>, StarException>
MainInterface::find_registered_pane(String const& id) {
    if (auto instance = paneInstances_.find_ref(id))
        return std::shared_ptr<Pane>(instance->get().first);
    auto type = maybe_enum_value<MAIN_INTERFACE_PANES_NAMES>(id);
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (!*type)
        return std::shared_ptr<Pane>{};
    return paneManager_.maybe_registered_pane(**type);
}

std::expected<void, StarException> MainInterface::display_registered_pane(String const& id) {
    if (auto instance = paneInstances_.find_ref(id)) {
        auto [pane, layer] = instance->get();
        if (paneManager_.is_displayed(pane)) {
            if (auto shown = pane->show(); !shown)
                return std::unexpected(std::move(shown.error()));
            return pane->resume_scripts();
        }
        return paneManager_.display_pane(layer, pane);
    }
    auto type = maybe_enum_value<MAIN_INTERFACE_PANES_NAMES>(id);
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (!*type) {
        if (!uiController_)
            return std::unexpected(GuiException("UI controller is not initialized"));
        auto opened = recover_lua_script_error(uiController_->invoke<Json>("open", id));
        if (!opened)
            return std::unexpected(std::move(opened.error()));
        return {};
    }
    return paneManager_.display_registered_pane(**type).transform([](bool) {});
}

std::expected<void, StarException> MainInterface::toggle_pane(String const& id) {
    auto type = maybe_enum_value<MAIN_INTERFACE_PANES_NAMES>(id);
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (*type) {
        if (**type == MainInterfacePanes::CraftingPlain)
            return toggle_plain_crafting_window();
        return paneManager_.toggle_registered_pane(**type).transform([](bool) {});
    }
    if (!uiController_)
        return std::unexpected(GuiException("UI controller is not initialized"));
    auto toggled = recover_lua_script_error(uiController_->invoke<Json>("toggle", id));
    if (!toggled)
        return std::unexpected(std::move(toggled.error()));
    return {};
}

std::expected<std::optional<Json>, StarException>
MainInterface::call_pane(String const& id, String const& method, JsonArray const& arguments) {
    auto pane = find_registered_pane(id);
    if (!pane)
        return std::unexpected(std::move(pane.error()));
    auto scripted = as<BaseScriptPane>(*pane);
    if (!scripted)
        return std::unexpected(
            GuiException(Star::format("Pane '{}' does not expose Lua methods", id)));
    return scripted->call(method, arguments);
}

std::expected<std::optional<Json>, StarException>
MainInterface::call_ui(String const& id, String const& method, JsonArray const& arguments) {
    if (!uiController_)
        return std::unexpected(GuiException("UI controller is not initialized"));
    return recover_lua_script_error(uiController_->invoke<Json>("dispatch", id, method, arguments));
}

std::expected<void, StarException>
MainInterface::send_pane_event(String const& id, String const& event, Json payload) {
    if (!uiController_)
        return std::unexpected(GuiException("UI controller is not initialized"));
    auto queued = recover_lua_script_error(
        uiController_->invoke<Json>("enqueue", id, event, std::move(payload)));
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    return {};
}

std::expected<void, StarException>
MainInterface::add_chat_messages(List<ChatReceivedMessage> const& messages, bool showPane) {
    if (messages.empty())
        return {};
    JsonArray payload;
    payload.reserve(messages.size());
    for (auto const& message : messages) {
        auto logged =
            message.fromNick.empty()
                ? context().root().logger().info("Chat: {}", message.text)
                : context().root().logger().info("Chat: <{}> {}", message.fromNick, message.text);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        auto json = message.to_json();
        if (!json)
            return std::unexpected(std::move(json.error()));
        payload.push_back(std::move(*json));
    }
    return send_pane_event("chat", "messages",
                           JsonObject{{"messages", std::move(payload)}, {"showPane", showPane}});
}

MainInterface::~MainInterface() {
    auto dismissed = close();
    if (!dismissed)
        EmergencyLog::error("MainInterface: failed to dismiss panes during teardown: {}",
                            dismissed.error().what());
}

std::expected<void, StarException> MainInterface::close() {
    auto stopped = uiController_ ? recover_lua_script_error(uiController_->uninit("shutdown"))
                                 : std::expected<void, StarException>{};
    auto dismissed = paneManager_.dismiss_all_panes();
    (void)callbackStopSource_.request_stop();
    if (auto player = client_->main_player())
        player->set_wire_connector(std::nullopt);
    if (inventoryWindow_)
        inventoryWindow_->detach_interface();
    if (optionsMenu_)
        optionsMenu_->detach_interface();
    for (auto const& weakDialog : teleportDialogs_)
        if (auto dialog = weakDialog.lock())
            dialog->detach_interface();
    if (clientCommandProcessor_)
        clientCommandProcessor_->detach_interface();
    if (!stopped)
        return std::unexpected(std::move(stopped.error()));
    return dismissed;
}

MainInterface::RunningState MainInterface::current_state() const {
    return state_;
}

void MainInterface::return_to_title() {
    state_ = ReturnToTitle;
}

MainInterfacePaneManager& MainInterface::pane_manager() {
    return paneManager_;
}

GuiContext& MainInterface::context() const {
    return guiContext_.get();
}

std::stop_token MainInterface::callback_stop_token() const {
    return callbackStopSource_.get_token();
}

std::expected<bool, StarException> MainInterface::pause_requested() const {
    auto paused = recover_lua_script_error(uiController_->invoke<bool>("pauseRequested"));
    if (!paused)
        return std::unexpected(std::move(paused.error()));
    return paused->value_or(false);
}

std::expected<Json, StarException> MainInterface::travel_state() const {
    auto up = client_->can_beam_up();
    if (!up)
        return std::unexpected(std::move(up.error()));
    auto down = client_->can_beam_down();
    if (!down)
        return std::unexpected(std::move(down.error()));
    auto deploy = client_->can_beam_down(true);
    if (!deploy)
        return std::unexpected(std::move(deploy.error()));
    auto teamShip = client_->can_beam_to_team_ship();
    if (!teamShip)
        return std::unexpected(std::move(teamShip.error()));
    return JsonObject{{"beamUp", *up},
                      {"beamDown", *down},
                      {"deploy", *deploy},
                      {"teamShip", *teamShip}};
}

std::expected<bool, StarException> MainInterface::travel(String const& operation,
                                                         std::optional<Uuid> const& member) {
    if (operation == "teamShip") {
        if (!member)
            return false;
        auto allowed = client_->can_beam_to_team_ship();
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (!*allowed)
            return false;
        bool reachable = false;
        for (auto const& entry : client_->team_client()->members())
            if (entry.uuid == *member && entry.warpMode != WarpMode::None) {
                reachable = true;
                break;
            }
        if (!reachable)
            return false;
        auto warped = warp_to(WarpToWorld{ClientShipWorldId(*member), {}});
        if (!warped)
            return std::unexpected(std::move(warped.error()));
        return true;
    }
    if (operation != "beamUp" && operation != "beamDown" && operation != "deploy")
        return std::unexpected(
            GuiException(Star::format("Unknown travel operation '{}'", operation)));
    auto allowed = operation == "beamUp" ? client_->can_beam_up()
                                         : client_->can_beam_down(operation == "deploy");
    if (!allowed)
        return std::unexpected(std::move(allowed.error()));
    if (!*allowed)
        return false;
    auto warped =
        operation == "beamUp" ? warp_to_own_ship() : warp_to_orbited_world(operation == "deploy");
    if (!warped)
        return std::unexpected(std::move(warped.error()));
    return true;
}

std::shared_ptr<PortraitEntity> MainInterface::portrait_entity(std::optional<EntityId> id) const {
    std::shared_ptr<Entity> entity;
    if (id)
        entity = client_->world_client()->entity(*id);
    else
        entity = client_->main_player();
    return as<PortraitEntity>(entity);
}

Json MainInterface::cursor_view() const {
    return JsonObject{{"position", json_from_vec2f(cursorScreenPos_)},
                      {"roundedPosition", json_from_vec2i(cursorScreenIPos_)},
                      {"size", json_from_vec2i(cursor_->size())},
                      {"scale", cursor_->scale(interface_scale_())}};
}

bool MainInterface::inventory_changed() const {
    return inventoryWindow_->contains_new_items();
}

std::expected<void, StarException> MainInterface::open_crafting_window(Json const& config,
                                                                       EntityId sourceEntityId) {
    auto window = CraftingPane::create(context(), client_->world_client(), client_->main_player(),
                                       config, sourceEntityId);
    if (!window)
        return reject_pane(*this, "OpenCraftingInterface", sourceEntityId, std::move(window.error()));
    if (craftingWindow_) {
        auto dismissed = paneManager_.dismiss_if_displayed(craftingWindow_);
        if (!dismissed)
            return std::unexpected(std::move(dismissed.error()));
        if (*dismissed && sourceEntityId != NULL_ENTITY_ID &&
            craftingWindow_->source_entity_id() == sourceEntityId) {
            craftingWindow_.reset();
            return {};
        }
    }
    craftingWindow_ = std::move(*window);
    auto displayed = paneManager_.display_pane(PaneLayer::Window, craftingWindow_,
                                               [this](std::shared_ptr<Pane> const&)
                                                   -> std::expected<void, StarException> {
                                                   if (!preparingPlayerReload_) {
                                                       if (auto player = client_->main_player())
                                                           return player->clear_swap();
                                                   }
                                                   return {};
                                               });
    if (!displayed)
        return std::unexpected(std::move(displayed.error()));
    return {};
}

std::expected<void, StarException> MainInterface::open_merchant_window(Json const& config,
                                                                       EntityId sourceEntityId) {
    auto reject = [&](StarException error) {
        return reject_pane(*this, "OpenMerchantInterface", sourceEntityId, std::move(error));
    };
    auto openWithInventory = config.get<bool>("openWithInventory", true);
    if (!openWithInventory)
        return reject(std::move(openWithInventory.error()));
    auto closeWithInventory = config.opt<bool>("closeWithInventory");
    if (!closeWithInventory)
        return reject(std::move(closeWithInventory.error()));
    auto window = MerchantPane::create(context(), client_->world_client(), client_->main_player(),
                                       config, sourceEntityId);
    if (!window)
        return reject(std::move(window.error()));
    if (merchantWindow_) {
        auto dismissed = paneManager_.dismiss_if_displayed(merchantWindow_);
        if (!dismissed)
            return std::unexpected(std::move(dismissed.error()));
        if (*dismissed && sourceEntityId != NULL_ENTITY_ID &&
            merchantWindow_->source_entity_id() == sourceEntityId) {
            merchantWindow_.reset();
            return {};
        }
    }
    bool const close = closeWithInventory->value_or(!paneManager_.is_displayed(inventoryWindow_));
    merchantWindow_ = std::move(*window);
    auto displayed =
        paneManager_.display_pane(PaneLayer::Window, merchantWindow_,
                                  [this, close](std::shared_ptr<Pane> const&)
                                      -> std::expected<void, StarException> {
                                      if (close) {
                                          auto dismissed = paneManager_.dismiss_registered_pane(
                                              MainInterfacePanes::Inventory);
                                          if (!dismissed)
                                              return std::unexpected(std::move(dismissed.error()));
                                      }
                                      return {};
                                  });
    if (!displayed)
        return std::unexpected(std::move(displayed.error()));
    if (*openWithInventory) {
        auto opened = paneManager_.display_registered_pane(MainInterfacePanes::Inventory);
        if (!opened)
            return std::unexpected(std::move(opened.error()));
    }
    auto gap = adjacent_gap(context());
    if (!gap)
        return std::unexpected(std::move(gap.error()));
    return paneManager_.bring_pane_adjacent(inventoryWindow_, merchantWindow_, *gap);
}

std::expected<void, StarException> MainInterface::toggle_plain_crafting_window() {
    auto toggled = paneManager_.toggle_registered_pane(MainInterfacePanes::CraftingPlain);
    if (!toggled)
        return std::unexpected(std::move(toggled.error()));
    if (craftingWindow_ && craftingWindow_->is_displayed() &&
        craftingWindow_ != plainCraftingWindow_) {
        auto dismissed = paneManager_.dismiss_pane(craftingWindow_);
        if (!dismissed)
            return std::unexpected(std::move(dismissed.error()));
    }
    craftingWindow_ = plainCraftingWindow_;
    return {};
}

bool MainInterface::windows_open() const {
    return paneManager_.has_pane({PaneLayer::Window});
}

std::shared_ptr<MerchantPane> MainInterface::active_merchant_pane() const {
    if (paneManager_.is_displayed(merchantWindow_))
        return merchantWindow_;
    else
        return {};
}

std::expected<bool, StarException> MainInterface::handle_input_event(InputEvent const& event) {
    auto player = client_->main_player();
    auto& root = context().root();
    if (std::holds_alternative<MouseMoveEvent>(event)) {
        auto const& mouseMove = std::get<MouseMoveEvent>(event);
        cursorScreenIPos_ = Vec2I::round(cursorScreenPos_ = mouseMove.mousePosition);
    }
    if (auto synchronized = synchronize_ui_session_(); !synchronized)
        return std::unexpected(std::move(synchronized.error()));
    auto dispatchUiInput =
        [&](Json const& data,
            std::shared_ptr<Pane> const& submitTarget) -> std::expected<bool, StarException> {
        auto before = recover_lua_script_error(uiController_->invoke<Json>("flush"));
        if (!before)
            return std::unexpected(std::move(before.error()));
        bool userSubmit = false;
        if (submitTarget) {
            // The flush can change focus. Recheck the actual capture before granting clipboard access.
            auto capture = paneManager_.keyboard_capture();
            if (!capture)
                return std::unexpected(std::move(capture.error()));
            userSubmit =
                capture->pane == submitTarget && capture->mode == KeyboardCaptureMode::TextInput;
        }
        std::expected<std::optional<bool>, StarException> consumed;
        {
            struct CommandInputScope {
                bool& enabled;
                bool previous;
                ~CommandInputScope() {
                    enabled = previous;
                }
            } commandScope{.enabled = commandInput_,
                           .previous = std::exchange(commandInput_, userSubmit)};
            std::optional<Input::ClipboardUnlock> clipboardUnlock;
            if (userSubmit) {
                auto input = context().input();
                if (!input)
                    return std::unexpected(std::move(input.error()));
                clipboardUnlock.emplace(input->get().unlock_clipboard());
            }
            consumed = recover_lua_script_error(uiController_->invoke<bool>("input", data));
        }
        if (!consumed)
            return std::unexpected(std::move(consumed.error()));
        auto after = recover_lua_script_error(uiController_->invoke<Json>("flush"));
        if (!after)
            return std::unexpected(std::move(after.error()));
        return consumed->value_or(false);
    };
    std::optional<Json> pendingUiInput;
    if (std::holds_alternative<KeyDownEvent>(event) || std::holds_alternative<KeyUpEvent>(event)) {
        bool down = std::holds_alternative<KeyDownEvent>(event);
        auto key = down ? std::get<KeyDownEvent>(event).key : std::get<KeyUpEvent>(event).key;
        auto const matchedActions = context().actions(event);
        auto actions = matchedActions.names();
        auto capture = paneManager_.keyboard_capture();
        if (!capture)
            return std::unexpected(std::move(capture.error()));
        auto const& captured = capture->pane;
        auto capturedId = captured ? paneIds_.maybe(captured) : std::nullopt;
        Json input = JsonObject{{"type", down ? Json("keyDown") : Json("keyUp")},
                                {"key", static_cast<int>(key)},
                                {"keyboardCaptured", static_cast<bool>(captured)},
                                {"capturedPane", capturedId ? Json(capturedId->get()) : Json("")},
                                {"actions", std::move(actions)}};
        // Keep PaneManager's native close/layer/focus priority. Focused Lua panes
        // receive semantic actions before their editor; uncaptured actions run only
        // after higher native panes have declined the event.
        bool closingWindow = down && matchedActions.contains(InterfaceAction::GuiClose) &&
                             paneManager_.has_pane({PaneLayer::Window, PaneLayer::ModalWindow});
        if (down && (!captured || closingWindow)) {
            pendingUiInput = std::move(input);
        } else {
            bool const userSubmit = down && capturedId &&
                                    capture->mode == KeyboardCaptureMode::TextInput &&
                                    matchedActions.contains(InterfaceAction::ChatSendLine);
            auto consumed = dispatchUiInput(input, userSubmit ? captured : std::shared_ptr<Pane>{});
            if (!consumed)
                return std::unexpected(std::move(consumed.error()));
            if (*consumed)
                return true;
        }
    }

    auto paneConsumed = paneManager_.send_input_event(event);
    if (!paneConsumed)
        return std::unexpected(std::move(paneConsumed.error()));
    if (*paneConsumed && !std::holds_alternative<MouseButtonUpEvent>(event) &&
        !std::holds_alternative<KeyUpEvent>(event))
        return true;
    if (pendingUiInput) {
        auto consumed = dispatchUiInput(*pendingUiInput, {});
        if (!consumed)
            return std::unexpected(std::move(consumed.error()));
        if (*consumed)
            return true;
    }

    if (std::holds_alternative<KeyDownEvent>(event)) {
        auto capturedWidget = paneManager_.keyboard_captured_widget();
        if (!capturedWidget)
            return std::unexpected(std::move(capturedWidget.error()));
        if (!*capturedWidget) {
            // Pane and Lua input callbacks can change bindings during dispatch.
            auto const current = context().actions(event);
            for (auto action : current.ordered()) {
                auto handled = [&, action]() -> std::expected<void, StarException> {
                    switch (action) {
                        case InterfaceAction::GuiShifting:
                            context().set_shift_source(std::get<KeyDownEvent>(event).key, true);
                            return {};
                        case InterfaceAction::InterfaceHideHud:
                            disableHud_ = !disableHud_;
                            return {};
                        case InterfaceAction::InterfaceRepeatCommand:
                            {
                                if (lastCommand_.empty())
                                    return {};
                                auto input = context().input();
                                if (!input)
                                    return std::unexpected(std::move(input.error()));
                                auto clipboardUnlock = input->get().unlock_clipboard();
                                auto results = execute_client_command(lastCommand_);
                                if (!results)
                                    return std::unexpected(std::move(results.error()));
                                for (auto const& result : *results) {
                                    if (auto added =
                                            add_chat_messages({{{MessageContext::CommandResult},
                                                                SERVER_CONNECTION_ID,
                                                                "",
                                                                result}},
                                                              true);
                                        !added)
                                        return std::unexpected(std::move(added.error()));
                                }
                                return {};
                            }
                        case InterfaceAction::InterfaceToggleFullscreen: {
                            auto changed = optionsMenu_->toggle_fullscreen();
                            if (!changed && changed.error().is<WindowModeRejected>())
                                return queue_message("Fullscreen switch failed. Check Graphics settings.");
                            return changed;
                        }
                        case InterfaceAction::InterfaceReload:
                            if (auto reloaded = root.reload(); !reloaded)
                                return std::unexpected(std::move(reloaded.error()));
                            return root.fully_load();
                        case InterfaceAction::InterfaceCrafting:
                            return toggle_plain_crafting_window();
                        case InterfaceAction::InterfaceInventory:
                            {
                                auto toggled = paneManager_.toggle_registered_pane(
                                    MainInterfacePanes::Inventory);
                                if (!toggled)
                                    return std::unexpected(std::move(toggled.error()));
                                return {};
                            }
                        default:
                            return {};
                    }
                }();
                if (!handled)
                    return std::unexpected(std::move(handled.error()));
            }
        }
        return false;
    } else if (std::holds_alternative<KeyUpEvent>(event)) {
        // ClientApplication releases physical sources before dispatch, even for consumed events.
        return false;
    } else if (std::holds_alternative<MouseButtonDownEvent>(event)) {
        auto const& mouseDown = std::get<MouseButtonDownEvent>(event);
        auto button = mouseDown.mouseButton;
        if (button == MouseButton::Left)
            player->begin_primary_fire();
        if (button == MouseButton::Right)
            player->begin_alt_fire();
        if (button == MouseButton::Middle)
            player->begin_trigger();
    } else if (std::holds_alternative<MouseButtonUpEvent>(event)) {
        auto const& mouseUp = std::get<MouseButtonUpEvent>(event);
        if (mouseUp.mouseButton == MouseButton::Left)
            player->end_primary_fire();
        if (mouseUp.mouseButton == MouseButton::Right)
            player->end_alt_fire();
        if (mouseUp.mouseButton == MouseButton::Middle)
            player->end_trigger();
    }
    bool captured = false;
    for (auto&& pair : canvases_) {
        auto consumed = pair.second->send_event(event);
        if (!consumed)
            return std::unexpected(std::move(consumed.error()));
        captured |= *consumed;
    }
    return captured;
}

std::expected<void, StarException> MainInterface::cancel_pointer_input() {
    for (auto const& entry : canvases_)
        if (auto reset = entry.second->cancel_pointer_input(); !reset)
            return reset;
    return paneManager_.cancel_pointer_input();
}

std::expected<bool, StarException> MainInterface::input_focus() const {
    auto widget = paneManager_.keyboard_captured_widget();
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    return static_cast<bool>(*widget);
}

std::expected<bool, StarException> MainInterface::text_input_active() const {
    return paneManager_.keyboard_captured_for_text_input();
}

std::expected<void, StarException>
MainInterface::handle_interact_action(InteractAction interactAction) {

    if (interactAction.type == InteractActionType::OpenContainer) {
        if (containerPane_ && containerInteractor_->open_container_id() == interactAction.entityId)
            return paneManager_.dismiss_pane(containerPane_);
        if (containerPane_) {
            if (auto dismissed = paneManager_.dismiss_pane(containerPane_); !dismissed)
                return std::unexpected(std::move(dismissed.error()));
        }
        auto world = client_->world_client();
        auto entity = world->get<ContainerEntity>(interactAction.entityId);
        if (!entity)
            return {};
        bool const inventoryDisplayed = paneManager_.is_displayed(inventoryWindow_);
        auto opened = containerInteractor_->open_container(entity);
        if (!opened)
            return std::unexpected(std::move(opened.error()));
        if (!containerInteractor_->container_open())
            return {};
        auto containerPane =
            ContainerPane::create(context(), world, client_->main_player(), containerInteractor_);
        if (!containerPane) {
            auto closed = containerInteractor_->close_container();
            if (!closed)
                return std::unexpected(
                    containerPane.error().with_related(closed.error(),
                                                       "Closing container after pane construction "
                                                       "failure also failed"));
            return reject_pane(*this, "OpenContainer", interactAction.entityId,
                               std::move(containerPane.error()));
        }
        auto inventory = paneManager_.display_registered_pane(MainInterfacePanes::Inventory);
        if (!inventory) {
            auto closed = containerInteractor_->close_container();
            if (!closed)
                return std::unexpected(
                    inventory.error().with_related(closed.error(),
                                                   "Closing container after inventory display "
                                                   "failure also failed"));
            return std::unexpected(std::move(inventory.error()));
        }
        containerPane_ = std::move(*containerPane);
        auto displayed =
            paneManager_.display_pane(PaneLayer::Window, containerPane_,
                                      [this, closeWithInventory =
                                                 !inventoryDisplayed](std::shared_ptr<Pane> const&)
                                          -> std::expected<void, StarException> {
                                          if (closeWithInventory) {
                                              auto dismissed = paneManager_.dismiss_registered_pane(
                                                  MainInterfacePanes::Inventory);
                                              if (!dismissed)
                                                  return std::unexpected(
                                                      std::move(dismissed.error()));
                                          } else {
                                              auto closed = containerInteractor_->close_container();
                                              containerPane_.reset();
                                              if (!closed)
                                                  return std::unexpected(std::move(closed.error()));
                                          }
                                          return {};
                                      });
        if (!displayed) {
            auto closed = containerInteractor_->close_container();
            containerPane_.reset();
            if (!closed)
                return std::unexpected(
                    displayed.error()
                        .with_related(closed.error(),
                                      "Closing container after pane display failure also failed"));
            return std::unexpected(std::move(displayed.error()));
        }
        auto gap = adjacent_gap(context());
        if (!gap)
            return std::unexpected(std::move(gap.error()));
        return paneManager_.bring_pane_adjacent(inventoryWindow_, containerPane_, *gap);
    } else if (interactAction.type == InteractActionType::SitDown) {
        auto index = interactAction.data.as<std::uint64_t>();
        if (!index)
            return context().root().logger().warn_exception("Ignoring malformed SitDown", index.error());
        auto lounged = client_->main_player()->lounge(interactAction.entityId, *index);
        if (!lounged)
            return std::unexpected(std::move(lounged.error()));
    } else if (interactAction.type == InteractActionType::OpenCraftingInterface ||
               interactAction.type == InteractActionType::OpenNpcCraftingInterface) {
        if (interactAction.entityId != NULL_ENTITY_ID &&
            !client_->world_client()->entity(interactAction.entityId))
            return {};
        return open_crafting_window(interactAction.data, interactAction.entityId);
    } else if (interactAction.type == InteractActionType::OpenSongbookInterface) {
        return send_pane_event("$ui", "open", JsonObject{{"id", "songbook"}});
    } else if (interactAction.type == InteractActionType::OpenMerchantInterface) {
        if (interactAction.entityId != NULL_ENTITY_ID &&
            !client_->world_client()->entity(interactAction.entityId))
            return {};
        return open_merchant_window(interactAction.data, interactAction.entityId);
    } else if (interactAction.type == InteractActionType::OpenAiInterface) {
        auto displayed = paneManager_.display_registered_pane(MainInterfacePanes::Ai);
        if (!displayed)
            return std::unexpected(std::move(displayed.error()));
    } else if (interactAction.type == InteractActionType::OpenTeleportDialog) {
        auto teleportAllowed = client_->can_teleport();
        if (!teleportAllowed)
            return std::unexpected(std::move(teleportAllowed.error()));
        if (!*teleportAllowed)
            return {};
        TeleportBookmark currentLocation;
        auto reject = [&](StarException const& error) {
            return context().root().logger().warn_exception("Ignoring malformed OpenTeleportDialog",
                                                            error);
        };
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->fetch_json(interactAction.data);
        if (!config)
            return reject_pane(*this, "OpenTeleportDialog", interactAction.entityId,
                               std::move(config.error()));
        auto request = TeleportDialog::Request::parse(*config);
        if (!request)
            return reject(request.error());
        if (request->canBookmark) {
            auto world = client_->world_client();
            if (auto entity = world->entity(interactAction.entityId)) {
                if (auto uniqueEntityId = entity->unique_id()) {
                    auto worldTemplate = world->current_template();
                    String icon, planetName;
                    auto playerWorld = client_->player_world();
                    if (std::holds_alternative<ClientShipWorldId>(playerWorld)) {
                        icon = "ship";
                        planetName = "Player Ship";
                    } else if (std::holds_alternative<CelestialWorldId>(playerWorld) ||
                               std::holds_alternative<InstanceWorldId>(playerWorld) ||
                               std::holds_alternative<CustomWorldId>(playerWorld) ||
                               std::holds_alternative<ClientCustomWorldId>(playerWorld)) {
                        icon = worldTemplate->world_parameters()->typeName;
                        planetName = worldTemplate->world_name();
                    } else {
                        icon = "default";
                        planetName = "???";
                    }
                    currentLocation =
                        TeleportBookmark{.target = {std::move(playerWorld),
                                                    SpawnTargetUniqueEntity(*uniqueEntityId)},
                                         .targetName = std::move(planetName),
                                         .bookmarkName = std::move(request->bookmarkName),
                                         .icon = std::move(icon)};
                    auto hasBookmark =
                        client_->main_player()->universe_map()->has_teleport_bookmark(
                            currentLocation);
                    if (!hasBookmark)
                        return std::unexpected(std::move(hasBookmark.error()));
                    if (!*hasBookmark || !request->canTeleport) {
                        auto bookmark = currentLocation.to_json();
                        if (!bookmark)
                            return std::unexpected(std::move(bookmark.error()));
                        auto sent =
                            send_pane_event("bookmarkEditor", "edit",
                                            JsonObject{{"bookmark", std::move(*bookmark)},
                                                       {"sourceEntityId", interactAction.entityId},
                                                       {"sourceUniqueId", *uniqueEntityId}});
                        if (!sent)
                            return std::unexpected(std::move(sent.error()));
                        if (auto previous = teleportDialog_;
                            previous && !previous->is_dismissed()) {
                            // enqueue() alone does not establish the replacement editor.
                            auto flushed =
                                recover_lua_script_error(uiController_->invoke<Json>("flush"));
                            if (!flushed)
                                return std::unexpected(std::move(flushed.error()));
                            auto editor = find_registered_pane("bookmarkEditor");
                            if (!editor)
                                return std::unexpected(std::move(editor.error()));
                            if (*editor && (*editor)->is_displayed() &&
                                paneManager_.is_displayed(*editor))
                                previous->dismiss();
                        }
                        return {};
                    }
                }
            }
        }
        if (request->canTeleport) {
            auto sendEvent =
                [this, lifetime = callbackStopSource_.get_token(),
                 session = ui_session()](String const& id, String const& event,
                                         Json payload) -> std::expected<void, StarException> {
                if (lifetime.stop_requested())
                    return std::unexpected(GuiException("Interface is detached"));
                if (session != ui_session())
                    return {};
                return send_pane_event(id, event, std::move(payload));
            };
            auto dialog = TeleportDialog::create(context(), client_, std::move(sendEvent),
                                                 std::move(*request), interactAction.entityId,
                                                 std::move(currentLocation));
            if (!dialog)
                return std::unexpected(std::move(dialog.error()));
            auto displayed = paneManager_.display_pane(PaneLayer::ModalWindow, *dialog);
            if (!displayed)
                return std::unexpected(std::move(displayed.error()));
            if (teleportDialog_)
                teleportDialog_->dismiss();
            teleportDialog_ = std::move(*dialog);
            std::erase_if(teleportDialogs_, [](std::weak_ptr<TeleportDialog> const& dialog) {
                return dialog.expired();
            });
            teleportDialogs_.emplace_back(teleportDialog_);
        }
    } else if (interactAction.type == InteractActionType::ShowPopup) {
        auto reject = [&](StarException const& error) {
            return context().root().logger().warn_exception("Ignoring malformed ShowPopup", error);
        };
        auto message = interactAction.data.get<String>("message");
        if (!message)
            return reject(message.error());
        auto title = interactAction.data.get<String>("title", "");
        if (!title)
            return reject(title.error());
        auto subtitle = interactAction.data.get<String>("subtitle", "");
        if (!subtitle)
            return reject(subtitle.error());
        auto sound = interactAction.data.opt<String>("sound");
        if (!sound)
            return reject(sound.error());
        JsonObject payload{{"message", std::move(*message)},
                           {"title", std::move(*title)},
                           {"subtitle", std::move(*subtitle)}};
        if (*sound)
            payload.set("sound", std::move(**sound));
        return send_pane_event("popup", "show", std::move(payload));
    } else if (interactAction.type == InteractActionType::ScriptPane) {
        auto sourceEntity = interactAction.entityId;
        auto pane = ScriptPane::create(context(), client_, interactAction.data, sourceEntity);
        if (!pane)
            return reject_pane(*this, "ScriptPane", sourceEntity, std::move(pane.error()));
        return display_script_pane_(*pane, sourceEntity);
    } else if (interactAction.type == InteractActionType::Message) {
        auto type = interactAction.data.get<String>("messageType");
        if (!type)
            return context().root().logger().warn_exception("Ignoring malformed Message", type.error());
        auto arguments = interactAction.data.get<JsonArray>("messageArgs");
        if (!arguments)
            return context().root().logger().warn_exception("Ignoring malformed Message",
                                                            arguments.error());
        auto owner = connection_for_entity(interactAction.entityId);
        if (!owner)
            return context()
                .root()
                .logger()
                .warn("Ignoring interaction message from unowned entity {}",
                      interactAction.entityId);
        auto received = client_->main_player()->dispatch_message(*owner, *type, *arguments);
        if (!received)
            return std::unexpected(std::move(received.error()));
    }
    return {};
}

std::expected<void, StarException> MainInterface::pre_update(float) {
    auto player = client_->main_player();
    if (!client_->paused())
        player->aim(cursor_world_position());
    auto capture = paneManager_.keyboard_capture();
    if (!capture)
        return std::unexpected(std::move(capture.error()));
    bool chatting = false;
    if (capture->mode == KeyboardCaptureMode::TextInput) {
        auto id = paneIds_.maybe(capture->pane);
        chatting = id && id->get() == "chat";
    }
    return player->set_busy_states(paneManager_.has_pane(
                                       {PaneLayer::Window, PaneLayer::ModalWindow}),
                                   chatting);
}

namespace {

template <typename Visit>
std::expected<void, StarException>
visit_interface_canvases(GuiContext& context,
                         StringMap<std::shared_ptr<CanvasWidget>> const& canvases, Visit visit) {
    if (canvases.empty())
        return {};
    auto size = context.window_size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    Vec2I const pixels(*size);
    auto const screenRect = RectI::with_size(Vec2I(), pixels);
    std::optional<Vec2I> scaled;
    for (auto const& entry : canvases) {
        auto& canvas = *entry.second;
        canvas.set_position(Vec2I());
        if (canvas.ignore_interface_scale()) {
            canvas.set_size(pixels);
        } else {
            if (!scaled)
                scaled = Vec2I::ceil(Vec2F(*size) / context.interface_scale());
            canvas.set_size(*scaled);
        }
        if (auto result = visit(canvas, screenRect); !result)
            return result;
    }
    return {};
}

}  // namespace

std::expected<void, StarException> MainInterface::update(float dt) {
    debugSpatialClearDue_ |= debugSpatialClearTimer_.wrap_tick(dt);
    debugMapClearDue_ |= debugMapClearTimer_.wrap_tick(dt);
    if (auto synchronized = synchronize_ui_session_(); !synchronized)
        return std::unexpected(std::move(synchronized.error()));

    // Retire stale input and scripts before ticking panes, but still drain transfers below.
    if (containerPane_ && !containerInteractor_->container_open()) {
        if (auto dismissed = paneManager_.dismiss_pane(containerPane_); !dismissed)
            return std::unexpected(std::move(dismissed.error()));
    }

    if (uiInWorld_ && hud_visible() && (!cinematicOverlay_ || !cinematic_active())) {
        if (auto count = faultNotifications_.poll(context().root().logger(), dt)) {
            auto queued = queue_message(Star::format("{} alert{} - /faults", count,
                                                     count == 1 ? "" : "s"), 5.0f, 0.0f);
            if (!queued)
                return queued;
        }
    }

    for (auto const& message : client_->main_player()->pull_queued_messages()) {
        auto queued = queue_message(message);
        if (!queued)
            return std::unexpected(std::move(queued.error()));
    }
    for (auto const& drop : client_->main_player()->pull_queued_item_drops()) {
        auto queued = queue_item_pickup_text(drop);
        if (!queued)
            return std::unexpected(std::move(queued.error()));
    }
    auto controlled = recover_lua_script_error(uiController_->update<Json>(dt));
    if (!controlled)
        return std::unexpected(std::move(controlled.error()));
    auto panesUpdated = paneManager_.update(dt);
    if (!panesUpdated)
        return std::unexpected(std::move(panesUpdated.error()));
    auto cursorUpdated = cursor_->update(dt);
    if (!cursorUpdated)
        return std::unexpected(std::move(cursorUpdated.error()));

    auto player = client_->main_player();
    if (player->wire_tool_in_use()) {
        auto displayed = paneManager_.display_registered_pane(MainInterfacePanes::WireInterface);
        if (!displayed)
            return std::unexpected(std::move(displayed.error()));
        player->set_wire_connector(std::ref(*wireInterface_));
    } else {
        auto dismissed = paneManager_.dismiss_if_displayed(wireInterface_);
        if (!dismissed)
            return std::unexpected(std::move(dismissed.error()));
    }

    // update inventory pane items, to know if item slots changed
    auto inventoryUpdated = inventoryWindow_->update_items();
    if (!inventoryUpdated)
        return std::unexpected(std::move(inventoryUpdated.error()));

    if (!cinematicOverlay_ || cinematicOverlay_->completed()) {
        auto cinematicState = client_->main_player()->set_in_cinematic(false);
        if (!cinematicState)
            return std::unexpected(std::move(cinematicState.error()));
    } else {
        auto cinematicState = client_->main_player()->set_in_cinematic(true);
        if (!cinematicState)
            return std::unexpected(std::move(cinematicState.error()));
    }

    auto chatAdded = add_chat_messages(client_->pull_chat_messages(), true);
    if (!chatAdded)
        return std::unexpected(std::move(chatAdded.error()));
    StringList commandReplies;
    auto polled = clientCommandProcessor_->poll_replies(commandReplies);
    for (auto const& result : commandReplies) {
        auto added =
            add_chat_messages({{{MessageContext::CommandResult}, SERVER_CONNECTION_ID, "", result}},
                              true);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    if (!polled)
        return std::unexpected(std::move(polled.error()));

    if (auto worldClient = client_->world_client()) {
        if (worldClient->in_world()) {
            auto pendingCinematic = client_->main_player()->pull_pending_cinematic();
            if (!pendingCinematic)
                return std::unexpected(std::move(pendingCinematic.error()));
            if (auto& cinematic = *pendingCinematic) {
                if (*cinematic) {
                    auto assets = context().root().assets();
                    if (!assets)
                        return std::unexpected(std::move(assets.error()));
                    auto loaded = cinematicOverlay_->load_optional(
                        (*assets)->fetch_json(std::move(*cinematic)));
                    if (!loaded)
                        return loaded;
                } else {
                    cinematicOverlay_->stop();
                }
            }
        }
    }

    if (!confirmationDialog_->is_displayed()) {
        auto pendingConfirmation = client_->main_player()->pull_pending_confirmation();
        if (!pendingConfirmation)
            return std::unexpected(std::move(pendingConfirmation.error()));
        if (auto& confirmation = *pendingConfirmation) {
            auto displayed = paneManager_.display_registered_pane(MainInterfacePanes::Confirmation);
            if (!displayed)
                return std::unexpected(std::move(displayed.error()));
            auto confirmed =
                confirmationDialog_->display_confirmation(confirmation->first,
                                                          std::move(confirmation->second));
            if (!confirmed)
                return std::unexpected(std::move(confirmed.error()));
        }
    } else {
        auto confirmationSource = confirmationDialog_->source_entity_id();
        if (confirmationSource) {
            auto reachable = client_->world_client()->player_can_reach_entity(*confirmationSource);
            if (!reachable)
                return std::unexpected(std::move(reachable.error()));
            if (!*reachable)
                confirmationDialog_->dismiss();
        }
    }

    if (!joinRequestDialog_->is_displayed()) {
        if (auto req = queuedJoinRequests_.try_take_back()) {
            auto displayed = paneManager_.display_registered_pane(MainInterfacePanes::JoinRequest);
            if (!displayed)
                return std::unexpected(std::move(displayed.error()));
            auto userName = std::move(req->first);
            auto requested =
                joinRequestDialog_->display_request(userName,
                                                    [req = std::move(*req)](
                                                        P2PJoinRequestReply reply) mutable
                                                        -> std::expected<void, StarException> {
                                                        return req.second.fulfill(reply);
                                                    });
            if (!requested)
                return std::unexpected(std::move(requested.error()));
        }
    }

    for (EntityId id : interactionScriptPanes_.keys()) {
        if (!paneManager_.is_displayed(interactionScriptPanes_[id]))
            interactionScriptPanes_.remove(id);
    }

    auto containerResults = containerInteractor_->pull_container_results();
    if (!containerResults)
        return std::unexpected(std::move(containerResults.error()));
    for (auto& containerResult : *containerResults) {
        bool handled = false;
        if (containerPane_) {
            auto given = containerPane_->give_container_result(containerResult);
            if (!given)
                return std::unexpected(std::move(given.error()));
            handled = *given;
        }
        if (!handled) {
            auto given = inventoryWindow_->give_container_result(containerResult);
            if (!given)
                return std::unexpected(std::move(given.error()));
            if (!*given) {
                for (auto const& item : containerResult) {
                    if (containerInteractor_->container_open()) {
                        auto remaining = client_->main_player()->pickup_items(item);
                        if (!remaining)
                            return std::unexpected(std::move(remaining.error()));
                        auto returned = containerInteractor_->add_to_container(*remaining);
                        if (!returned)
                            return std::unexpected(std::move(returned.error()));
                    } else {
                        auto givenToPlayer = client_->main_player()->give_item(item);
                        if (!givenToPlayer)
                            return std::unexpected(std::move(givenToPlayer.error()));
                    }
                }
            }
        }
    }

    auto cursorState = update_cursor_();
    if (!cursorState)
        return std::unexpected(std::move(cursorState.error()));

    auto nameplatesUpdated =
        nameplatePainter_->update(dt, client_->world_client(), worldPainter_->camera(),
                                  client_->world_client()->interactive_highlight_mode());
    if (!nameplatesUpdated)
        return std::unexpected(std::move(nameplatesUpdated.error()));
    auto indicatorsUpdated =
        questIndicatorPainter_->update(dt, client_->world_client(), worldPainter_->camera());
    if (!indicatorsUpdated)
        return std::unexpected(std::move(indicatorsUpdated.error()));

    auto cameraSet = chatBubbleManager_->set_camera(worldPainter_->camera());
    if (!cameraSet)
        return std::unexpected(std::move(cameraSet.error()));
    if (auto worldClient = client_->world_client()) {
        auto chatActions = worldClient->pull_pending_chat_actions();
        if (!chatActions)
            return std::unexpected(std::move(chatActions.error()));

        for (auto& action : *chatActions) {
            if (std::holds_alternative<PortraitChatAction>(action)) {
                PortraitChatAction& portraitAction = std::get<PortraitChatAction>(action);

                String name;
                if (auto npc = as<Npc>(worldClient->entity(portraitAction.entity))) {
                    auto npcName = npc->name();
                    if (!npcName)
                        return std::unexpected(std::move(npcName.error()));
                    name = std::move(*npcName);
                }
                auto portrait = portraitAction.portrait.replace("<frame>", "0");
                if (!portrait)
                    return std::unexpected(std::move(portrait.error()));

                ChatReceivedMessage message = {{MessageContext::World},
                                               SERVER_CONNECTION_ID,
                                               text::strip_escape_codes(name),
                                               text::strip_escape_codes(portraitAction.text),
                                               text::strip_escape_codes(*portrait)};
                auto added = add_chat_messages({message}, false);
                if (!added)
                    return std::unexpected(std::move(added.error()));
            } else if (std::holds_alternative<SayChatAction>(action)) {
                SayChatAction& sayAction = std::get<SayChatAction>(action);

                if (sayAction.config) {
                    auto message = sayAction.config.opt("message");
                    if (!message)
                        return std::unexpected(std::move(message.error()));
                    if (*message) {
                        auto received = ChatReceivedMessage::create(**message);
                        if (!received)
                            return std::unexpected(std::move(received.error()));
                        auto showPane = sayAction.config.get<bool>("showPane", false);
                        if (!showPane)
                            return std::unexpected(std::move(showPane.error()));
                        auto added = add_chat_messages({std::move(*received)}, *showPane);
                        if (!added)
                            return std::unexpected(std::move(added.error()));
                    }
                }
            }
        }

        auto actionsAdded = chatBubbleManager_->add_chat_actions(std::move(*chatActions));
        if (!actionsAdded)
            return std::unexpected(std::move(actionsAdded.error()));
        auto bubblesUpdated = chatBubbleManager_->update(dt, worldClient);
        if (!bubblesUpdated)
            return std::unexpected(std::move(bubblesUpdated.error()));
    }

    if (auto container = client_->world_client()->get<ContainerEntity>(
            containerInteractor_->open_container_id())) {
        auto reachable = client_->world_client()->player_can_reach_entity(container->entity_id());
        if (!reachable)
            return std::unexpected(std::move(reachable.error()));
        if (!*reachable || !container->is_interactive()) {
            auto closed = containerInteractor_->close_container();
            if (!closed)
                return std::unexpected(std::move(closed.error()));
        }
    }

    return visit_interface_canvases(context(), canvases_, [dt](CanvasWidget& canvas, RectI const&) {
        return canvas.update(dt);
    });
}

std::expected<void, StarException>
MainInterface::render_in_world_elements(PresentationContext presentation) {
    if (disableHud_)
        return {};
    if (auto cleared = context().clear_text_style(); !cleared)
        return std::unexpected(std::move(cleared.error()));
    auto world = client_->world_client();
    if (!world)
        return {};
    auto const& camera = worldPainter_->camera();
    if (auto rendered = questIndicatorPainter_->render(*world, camera, presentation); !rendered)
        return std::unexpected(std::move(rendered.error()));
    if (auto rendered = nameplatePainter_->render(*world, camera, presentation); !rendered)
        return std::unexpected(std::move(rendered.error()));
    return chatBubbleManager_->render(*world, camera, presentation);
}

std::expected<void, StarException> MainInterface::render() {
    if (disableHud_)
        return {};
    if (auto cleared = context().clear_text_style(); !cleared)
        return std::unexpected(std::move(cleared.error()));
    if (auto result = paneManager_.render_layers(PaneLayer::Background, PaneLayer::Background);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = render_debug_(); !result)
        return std::unexpected(std::move(result.error()));
    auto canvases = visit_interface_canvases(context(), canvases_,
                                             [](CanvasWidget& canvas, RectI const& screenRect) {
                                                 return canvas.render(screenRect);
                                             });
    if (!canvases)
        return canvases;
    if (auto rendered = render_windows_(); !rendered)
        return std::unexpected(std::move(rendered.error()));
    return render_cursor_();
}

Vec2F MainInterface::cursor_world_position() const {
    return worldPainter_->camera().screen_to_world(cursorScreenPos_);
}

bool MainInterface::is_debug_displayed() {
    return clientCommandProcessor_->debug_display_enabled();
}

std::expected<StringList, StarException>
MainInterface::execute_client_command(String const& command) {
    struct CommandInputScope {
        bool& enabled;
        bool previous;
        ~CommandInputScope() {
            enabled = previous;
        }
    } commandScope{.enabled = commandInput_, .previous = std::exchange(commandInput_, false)};
    if (commandScope.previous)
        lastCommand_ = command;
    return clientCommandProcessor_->handle_command(command);
}

std::expected<void, StarException>
MainInterface::queue_message(String const& message, std::optional<float> cooldown, float spring) {
    JsonObject payload{{"text", message}, {"spring", spring}};
    if (cooldown)
        payload["cooldown"] = *cooldown;
    return send_pane_event("Notifications", "message", std::move(payload));
}

std::expected<void, StarException> MainInterface::queue_message(String const& message) {
    return queue_message(message, {}, 0.0f);
}

std::expected<void, StarException> MainInterface::queue_join_request(
    std::pair<String, RpcPromiseKeeper<P2PJoinRequestReply>> request) {
    queuedJoinRequests_.push_back(std::move(request));
    return {};
}

std::expected<void, StarException>
MainInterface::queue_item_pickup_text(std::shared_ptr<Item> const& item) {
    return send_pane_event("Notifications", "pickup",
                           JsonObject{{"descriptor", item->descriptor().singular().to_json()},
                                      {"name", item->friendly_name()},
                                      {"count", item->count()}});
}

bool MainInterface::fixed_camera() const {
    return clientCommandProcessor_->fixed_camera_enabled();
}

bool MainInterface::hud_visible() const {
    return !disableHud_;
}

void MainInterface::set_hud_visible(bool visible) {
    disableHud_ = !visible;
}

std::expected<void, StarException> MainInterface::warp_to_orbited_world(bool deploy) {
    auto allowed = client_->can_beam_down(deploy);
    if (!allowed)
        return std::unexpected(std::move(allowed.error()));
    if (*allowed)
        return deploy ? client_->warp_player(WarpAlias::OrbitedWorld, true, "deploy", true)
                      : client_->warp_player(WarpAlias::OrbitedWorld, true, "beam");
    auto played = context().play_audio("/sfx/interface/clickon_error.ogg");
    if (!played)
        return std::unexpected(std::move(played.error()));
    return {};
}

std::expected<void, StarException> MainInterface::warp_to_own_ship() {
    auto allowed = client_->can_beam_up();
    if (!allowed)
        return std::unexpected(std::move(allowed.error()));
    if (*allowed)
        return warp_to(WarpAlias::OwnShip);
    auto played = context().play_audio("/sfx/interface/clickon_error.ogg");
    if (!played)
        return std::unexpected(std::move(played.error()));
    return {};
}

std::expected<void, StarException> MainInterface::warp_to(WarpAction const& warpAction) {
    if (client_->beam_up_rule() == BeamUpRule::AnywhereWithWarning) {
        if (confirmationDialog_->is_displayed())
            confirmationDialog_->dismiss();
        auto displayed = paneManager_.display_registered_pane(MainInterfacePanes::Confirmation);
        if (!displayed)
            return std::unexpected(std::move(displayed.error()));
        return confirmationDialog_->display_confirmation(
            "/interface/windowconfig/beamupconfirmation.config",
            [this, warpAction,
             lifetime = callback_stop_token()](Widget&) -> std::expected<void, StarException> {
                if (lifetime.stop_requested())
                    return std::unexpected(GuiException("Main interface is detached"));
                return client_->warp_player(warpAction, true, "beam");
            },
            [](Widget&) -> std::expected<void, StarException> { return {}; });
    }
    return client_->warp_player(warpAction, true, "beam");
}

std::expected<std::shared_ptr<CanvasWidget>, StarException>
MainInterface::fetch_canvas(String const& canvasName, bool ignoreInterfaceScale) {
    auto size = ignoreInterfaceScale ? context().window_size() : context().window_interface_size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    std::shared_ptr<CanvasWidget> canvas;
    if (auto existing = canvases_.find_ref(canvasName)) {
        canvas = existing->get();
    } else {
        auto created = CanvasWidget::create(context());
        if (!created)
            return std::unexpected(std::move(created.error()));
        canvas = std::move(*created);
        canvas->set_position(Vec2I());
        canvases_.emplace(canvasName, canvas);
    }
    canvas->set_size(Vec2I(*size));
    canvas->set_ignore_interface_scale(ignoreInterfaceScale);
    return canvas;
}

std::shared_ptr<ClientCommandProcessor> MainInterface::command_processor() const {
    return clientCommandProcessor_;
}

std::expected<void, StarException> MainInterface::prepare_player_reload() {
    // Never let the new inventory consume replies to an old player's container actions.
    if (containerInteractor_->has_pending_results())
        return std::unexpected(
            GuiException("Cannot switch characters while a container transaction is pending"));

    auto const player = client_->main_player();
    auto returnCursorItem = [&]() -> std::expected<void, StarException> {
        auto cleared = player->inventory()->clear_swap();
        if (!cleared)
            return std::unexpected(std::move(cleared.error()));
        if (!*cleared)
            return std::unexpected(GuiException(
                "Cannot return the item held by the cursor to the outgoing player's inventory"));
        return {};
    };
    if (auto returned = returnCursorItem(); !returned)
        return returned;

    // Normal inventory and crafting dismissal may drop a cursor item. During
    // handoff only the non-dropping inventory operation owns cursor settlement.
    preparingPlayerReload_ = true;
    auto restoreDismissPolicy = make_scope_exit([this] { preparingPlayerReload_ = false; });
    reloadInventoryPosition_.reset();
    if (paneManager_.is_displayed(inventoryWindow_) && !inventoryWindow_->is_dismissed())
        reloadInventoryPosition_ = inventoryWindow_->relative_position();

    // Inventory dismissal may already have marked the container dismissed and
    // cleared containerPane_. Remove its scripts even if that happened this tick.
    for (auto const& pane : paneManager_.get_all_panes()) {
        if (as<ContainerPane>(pane)) {
            if (auto dismissed = paneManager_.dismiss_if_displayed(pane); !dismissed)
                return std::unexpected(std::move(dismissed.error()));
        }
    }
    if (auto closed = containerInteractor_->close_container(); !closed)
        return std::unexpected(std::move(closed.error()));
    containerPane_.reset();

    if (auto taken = take_script_panes_(); !taken)
        return std::unexpected(std::move(taken.error()));
    for (auto const& pane :
         std::array<std::shared_ptr<Pane>, 2>{merchantWindow_, craftingWindow_}) {
        if (pane) {
            if (auto dismissed = paneManager_.dismiss_if_displayed(pane); !dismissed)
                return std::unexpected(std::move(dismissed.error()));
        }
    }
    merchantWindow_.reset();
    craftingWindow_.reset();

    for (auto const& weakDialog : teleportDialogs_) {
        if (auto dialog = weakDialog.lock()) {
            if (auto dismissed = paneManager_.dismiss_if_displayed(dialog); !dismissed)
                return std::unexpected(std::move(dismissed.error()));
            dialog->detach_interface();
        }
    }
    teleportDialog_.reset();
    teleportDialogs_.clear();

    for (auto id : {MainInterfacePanes::Ai, MainInterfacePanes::Confirmation,
                    MainInterfacePanes::CraftingPlain, MainInterfacePanes::WireInterface,
                    MainInterfacePanes::Inventory}) {
        if (auto dismissed = paneManager_.dismiss_registered_pane(id); !dismissed)
            return std::unexpected(std::move(dismissed.error()));
    }
    // Dismissal scripts above can issue container operations of their own.
    if (containerInteractor_->has_pending_results())
        return std::unexpected(
            GuiException("Cannot switch characters while a container transaction is pending"));
    if (auto returned = returnCursorItem(); !returned)
        return returned;
    cursorItem_->set_item({});
    return {};
}

std::expected<void, StarException> MainInterface::finish_player_reload(bool resetInterfaces,
                                                                       bool playerReplaced) {
    if (!resetInterfaces)
        return inventoryWindow_->clear_changed_slots();
    if (auto bound = bind_player_panes_(); !bound)
        return std::unexpected(std::move(bound.error()));
    if (playerReplaced) {
        // Multi-character focus changes are delivered at the logical update
        // boundary. Keep session panes, but invalidate their old player capabilities.
        if (auto synchronized = synchronize_ui_session_(); !synchronized)
            return std::unexpected(std::move(synchronized.error()));
    } else {
        // Legacy /swap can run inside the managed UI's Lua callback. Its next
        // synchronization detects the UUID change without uninitializing live Lua.
        if (auto revived = revive_script_panes_(); !revived)
            return std::unexpected(std::move(revived.error()));
        if (reloadInventoryPosition_ && !paneManager_.is_displayed(inventoryWindow_)) {
            if (auto displayed =
                    paneManager_.display_registered_pane(MainInterfacePanes::Inventory);
                !displayed)
                return std::unexpected(std::move(displayed.error()));
            inventoryWindow_->set_position(*reloadInventoryPosition_);
        }
    }
    reloadScriptPanes_.clear();
    reloadInventoryPosition_.reset();
    return {};
}

std::expected<void, StarException> MainInterface::take_script_panes_() {
    reloadScriptPanes_.clear();
    // Dismissal may close Inventory (and thereby other panes); walk a snapshot.
    for (auto const& pane : paneManager_.get_all_panes()) {
        auto script = as<ScriptPane>(pane);
        if (!script || !paneManager_.is_displayed(script))
            continue;
        if (!script->is_dismissed()) {
            std::optional<MainInterfacePanes> id;
            if (script == mmUpgrade_)
                id = MainInterfacePanes::MmUpgrade;
            else if (script == collections_)
                id = MainInterfacePanes::Collections;
            reloadScriptPanes_.push_back({id, id ? Json{} : script->raw_config(),
                                          script->source_entity_id(), script->visibility(),
                                          script->relative_position()});
        }
        interactionScriptPanes_.remove(script->source_entity_id());
        if (auto dismissed = paneManager_.dismiss_pane(script); !dismissed)
            return std::unexpected(std::move(dismissed.error()));
    }
    interactionScriptPanes_.clear();
    return {};
}

std::expected<void, StarException> MainInterface::revive_script_panes_() {
    for (auto const& info : reloadScriptPanes_) {
        std::shared_ptr<ScriptPane> pane;
        if (info.registeredId) {
            pane = *info.registeredId == MainInterfacePanes::MmUpgrade ? mmUpgrade_ : collections_;
        } else {
            auto created = ScriptPane::create(context(), client_, info.config, info.sourceEntityId);
            if (!created)
                return std::unexpected(std::move(created.error()));
            pane = std::move(*created);
        }
        if (auto displayed = display_script_pane_(pane, info.sourceEntityId); !displayed)
            return std::unexpected(std::move(displayed.error()));
        // displayed() shows the pane before running its script hooks.
        if (!info.visible && pane->visibility()) {
            if (auto hidden = pane->hide(); !hidden)
                return std::unexpected(std::move(hidden.error()));
        }
        pane->set_position(info.position);
    }
    return {};
}

float MainInterface::interface_scale_() const {
    return context().interface_scale();
}

std::expected<unsigned, StarException> MainInterface::window_height_() const {
    return context().window_height();
}

std::expected<void, StarException> MainInterface::render_windows_() {
    return paneManager_.render_layers(PaneLayer::Tooltip, PaneLayer::World);
}

std::expected<void, StarException> MainInterface::render_debug_() {
    if (!is_debug_displayed()) {
        context().root().spatial_logger().clear();
        debugTextRect_ = RectF::null();
        context().root().log_map().clear();
        context().root().spatial_logger().set_observed(false);
        return {};
    }
    context().root().spatial_logger().set_observed(true);
    auto drawDebug = [&]() -> std::expected<void, StarException> {
        if (clientCommandProcessor_->debug_hud_enabled()) {
            if (auto r = context().set_text_style(config_->debugTextStyle); !r)
                return std::unexpected(std::move(r.error()));
            if (auto r = context().set_line_spacing(0.5f); !r)
                return std::unexpected(std::move(r.error()));
            auto& logMap = context().root().log_map();
            auto logMapValues =
                std::exchange(debugMapClearDue_, false) ? logMap.drain() : logMap.snapshot();
            auto height = window_height_();
            if (!height)
                return std::unexpected(std::move(height.error()));
            List<String> formatted;
            formatted.reserve(logMapValues.size());
            int counter = 0;
            for (auto const& pair : logMapValues) {
                TextPositioning positioning = {
                    Vec2F(config_->debugOffset[0],
                          *height - config_->debugOffset[1] -
                              config_->textStyle.fontSize * interface_scale_() * counter++)};
                String& text = formatted.emplace_back(
                    Star::format("{}^lightgray;:^green,set; {}", pair.first, pair.second));
                auto size = context().determine_text_size(text, positioning);
                if (!size)
                    return std::unexpected(std::move(size.error()));
                debugTextRect_.combine(size->padded(config_->debugBackgroundPad));
            }
            if (!debugTextRect_.is_null()) {
                auto renderer = context().renderer();
                if (!renderer)
                    return std::unexpected(std::move(renderer.error()));
                RenderQuad& quad = std::get<RenderQuad>(
                    renderer->get()
                        .immediate_primitives()
                        .emplace_back(std::in_place_type_t<RenderQuad>(), debugTextRect_,
                                      config_->debugBackgroundColor.to_rgba(), 0.0f));
                quad.b.color[3] = quad.c.color[3] = 0;
            }
            debugTextRect_ = RectF::null();
            for (std::size_t index = 0; index != formatted.size(); ++index) {
                TextPositioning positioning = {
                    Vec2F(config_->debugOffset[0],
                          *height - config_->debugOffset[1] -
                              config_->textStyle.fontSize * interface_scale_() * index)};
                if (auto r = context().render_text(formatted[index], positioning); !r)
                    return std::unexpected(std::move(r.error()));
            }
        }
        auto const& camera = worldPainter_->camera();
        bool clearSpatial = std::exchange(debugSpatialClearDue_, false);
        for (auto const& line :
             context().root().spatial_logger().get_lines("world", clearSpatial)) {
            Vec2F begin = camera.world_to_screen(line.begin);
            Vec2F end = camera.world_geometry().diff(line.end, line.begin) * camera.pixel_ratio() *
                            TILE_PIXELS +
                        begin;
            if (auto r = context().draw_line(begin, end, line.color, 1); !r)
                return std::unexpected(std::move(r.error()));
        }
        for (auto const& line :
             context().root().spatial_logger().get_lines("screen", clearSpatial)) {
            if (auto r = context().draw_line(Vec2F(line.begin), Vec2F(line.end), line.color, 1); !r)
                return std::unexpected(std::move(r.error()));
        }
        auto drawPoint = [&](Vec2F position,
                             Vec4B const& color) -> std::expected<void, StarException> {
            if (auto r = context().draw_line(position + Vec2F(-2, -2), position + Vec2F(-2, 2),
                                             color, 1);
                !r)
                return std::unexpected(std::move(r.error()));
            if (auto r =
                    context().draw_line(position + Vec2F(-2, 2), position + Vec2F(2, 2), color, 1);
                !r)
                return std::unexpected(std::move(r.error()));
            if (auto r =
                    context().draw_line(position + Vec2F(2, 2), position + Vec2F(2, -2), color, 1);
                !r)
                return std::unexpected(std::move(r.error()));
            return context().draw_line(position + Vec2F(2, -2), position + Vec2F(-2, -2), color, 1);
        };
        for (auto const& point :
             context().root().spatial_logger().get_points("world", clearSpatial)) {
            if (auto r = drawPoint(camera.world_to_screen(point.position), point.color); !r)
                return std::unexpected(std::move(r.error()));
        }
        for (auto const& point :
             context().root().spatial_logger().get_points("screen", clearSpatial)) {
            if (auto r = drawPoint(point.position, point.color); !r)
                return std::unexpected(std::move(r.error()));
        }
        if (auto r = context().set_text_style(config_->debugTextStyle); !r)
            return std::unexpected(std::move(r.error()));
        for (auto const& logText :
             context().root().spatial_logger().get_text("world", clearSpatial)) {
            if (auto r = context().set_font_color(logText.color); !r)
                return std::unexpected(std::move(r.error()));
            if (auto r =
                    context().render_text(logText.text, camera.world_to_screen(logText.position));
                !r)
                return std::unexpected(std::move(r.error()));
        }
        for (auto const& logText :
             context().root().spatial_logger().get_text("screen", clearSpatial)) {
            if (auto r = context().set_font_color(logText.color); !r)
                return std::unexpected(std::move(r.error()));
            if (auto r = context().render_text(logText.text, logText.position); !r)
                return std::unexpected(std::move(r.error()));
        }
        return {};
    };
    auto drawn = drawDebug();
    auto cleared = context().clear_text_style();
    if (!drawn && !cleared)
        return std::unexpected(
            drawn.error().with_related(cleared.error(), "Debug text cleanup failed"));
    if (!drawn)
        return std::unexpected(std::move(drawn.error()));
    return cleared;
}

std::expected<void, StarException> MainInterface::update_cursor_() {
    auto actionOverride = recover_lua_script_error(
        uiController_->invoke<std::optional<String>>("cursorOverride",
                                                     cursorScreenIPos_ / interface_scale_()));
    if (!actionOverride)
        return std::unexpected(std::move(actionOverride.error()));
    std::optional<String> cursorOverride = actionOverride->value_or(std::optional<String>{});

    if (!cursorOverride) {
        if (auto pane = paneManager_.get_pane_at(cursorScreenIPos_ / interface_scale_())) {
            auto override = pane->cursor_override(cursorScreenIPos_ / interface_scale_());
            if (!override)
                return std::unexpected(std::move(override.error()));
            cursorOverride = std::move(*override);
        } else {
            auto player = client_->main_player();
            if (auto anchorState = client_->main_player()->lounging_in()) {
                if (auto loungeable =
                        client_->world_client()->get<LoungeableEntity>(anchorState->entityId)) {
                    auto loungeAnchor = loungeable->lounge_anchor(anchorState->positionIndex);
                    if (!loungeAnchor)
                        return std::unexpected(std::move(loungeAnchor.error()));
                    if (*loungeAnchor)
                        cursorOverride = (*loungeAnchor)->cursorOverride;
                }
            }
            if (!cursorOverride) {
                for (auto const& item : {player->primary_hand_item(), player->alt_hand_item()}) {
                    if (auto activeItem = as<ActiveItem>(item)) {
                        if (auto cursor = activeItem->cursor()) {
                            cursorOverride = cursor;
                            break;
                        }
                    } else if (auto inspectionTool = as<InspectionTool>(item)) {
                        cursorOverride = String("/cursors/inspect.cursor");
                        break;
                    }
                }
            }
        }
    }

    if (cursorOverride)
        return cursor_->set_cursor(*cursorOverride);
    return cursor_->reset_cursor();
}

std::expected<void, StarException> MainInterface::render_cursor_() {
    // A cinematic hides both hardware and drawn cursors.
    if (cinematicOverlay_ && !cinematicOverlay_->completed()) {
        context().application_controller()->set_cursor_visible(false);
        return {};
    }
    Vec2F cursorPos(cursorScreenIPos_);
    Vec2I cursorSize = cursor_->size();
    Vec2I cursorOffset = cursor_->offset();
    float cursorScale = cursor_->scale(interface_scale_());
    auto cursorDrawable = cursor_->drawable();
    if (!cursorDrawable)
        return std::unexpected(std::move(cursorDrawable.error()));
    cursorPos[0] -= cursorOffset[0] * cursorScale;
    cursorPos[1] -= (cursorSize[1] - cursorOffset[1]) * cursorScale;
    auto hardwareCursor = context().try_set_cursor(*cursorDrawable, cursorOffset, cursorScale);
    if (!hardwareCursor)
        return std::unexpected(std::move(hardwareCursor.error()));
    if (!*hardwareCursor) {
        if (auto r = context().draw_drawable(*cursorDrawable, cursorPos, cursorScale); !r)
            return std::unexpected(std::move(r.error()));
    }
    cursorItem_->set_position(Vec2I::round(cursorScreenPos_ / interface_scale_() +
                                           Vec2F(config_->inventoryItemMouseOffset)));
    cursorItem_->set_item(client_->main_player()->inventory()->swap_slot_item());
    auto drawItem = [&]() -> std::expected<void, StarException> {
        auto size = context().window_size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        return cursorItem_->render(RectI::with_size({}, Vec2I(*size)));
    };
    auto drawn = drawItem();
    auto reset = context().reset_interface_scissor_rect();
    if (!drawn && !reset)
        return std::unexpected(
            drawn.error().with_related(reset.error(), "Cursor item scissor cleanup failed"));
    if (!drawn)
        return std::unexpected(std::move(drawn.error()));
    return reset;
}

std::expected<void, StarException> MainInterface::init_http_trust_dialog_() {
    auto dialog = HttpTrustDialog::create(context());
    if (!dialog)
        return std::unexpected(std::move(dialog.error()));
    return paneManager_.register_pane(MainInterfacePanes::HttpTrustDialog, PaneLayer::ModalWindow,
                                      *dialog);
}

std::expected<void, StarException>
MainInterface::display_script_pane_(std::shared_ptr<ScriptPane>& scriptPane,
                                    EntityId sourceEntity) {
    auto reject = [&](StarException error) {
        return reject_pane(*this, "ScriptPane", sourceEntity, std::move(error));
    };
    PaneLayer layer = PaneLayer::Window;
    auto layerName = scriptPane->config().opt<String>("paneLayer");
    if (!layerName)
        return reject(std::move(layerName.error()));
    if (*layerName) {
        auto parsed = enum_value<PANE_LAYER_NAMES>(**layerName);
        if (!parsed)
            return reject(std::move(parsed.error()));
        layer = *parsed;
    }
    auto withInventory = scriptPane->open_with_inventory();
    if (!withInventory)
        return reject(std::move(withInventory.error()));
    auto close = scriptPane->close_with_inventory();
    if (!close)
        return reject(std::move(close.error()));
    if (sourceEntity != NULL_ENTITY_ID) {
        if (auto previous = interactionScriptPanes_.find_ref(sourceEntity)) {
            if (auto dismissed = paneManager_.dismiss_if_displayed(previous->get()); !dismissed)
                return std::unexpected(std::move(dismissed.error()));
        }
        interactionScriptPanes_[sourceEntity] = scriptPane;
    }
    if (*withInventory) {
        auto gap = adjacent_gap(context());
        if (!gap)
            return std::unexpected(std::move(gap.error()));
        auto displayed =
            paneManager_.display_pane(layer, scriptPane,
                                      [this, close = *close](std::shared_ptr<Pane> const&)
                                          -> std::expected<void, StarException> {
                                          if (close) {
                                              auto dismissed = paneManager_.dismiss_registered_pane(
                                                  MainInterfacePanes::Inventory);
                                              if (!dismissed)
                                                  return std::unexpected(
                                                      std::move(dismissed.error()));
                                          }
                                          return {};
                                      });
        if (!displayed)
            return std::unexpected(std::move(displayed.error()));
        auto inventoryDisplayed =
            paneManager_.display_registered_pane(MainInterfacePanes::Inventory);
        if (!inventoryDisplayed)
            return std::unexpected(std::move(inventoryDisplayed.error()));
        if (auto positioned = paneManager_.bring_pane_adjacent(inventoryWindow_, scriptPane, *gap);
            !positioned)
            return std::unexpected(std::move(positioned.error()));
    } else {
        auto displayed = paneManager_.display_pane(layer, scriptPane);
        if (!displayed)
            return std::unexpected(std::move(displayed.error()));
    }
    return {};
}

}  // namespace Star
