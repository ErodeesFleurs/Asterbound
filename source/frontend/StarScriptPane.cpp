import star.world_lua_bindings;
import std;
import star.format;
import star.xx_hash;
import star.json;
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
import star.ordered_map;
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
import star.id_map;
import star.image;
import star.random;
import star.weighted_pool;
import star.strong_typedef;
import star.rpc_promise;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.a_star;
import star.periodic_function;
import star.byte_array;

typedef struct ZSTD_CCtx_s ZSTD_CCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef struct ZSTD_DCtx_s ZSTD_DCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_DCtx ZSTD_DStream;        // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_CCtx ZSTD_CStream;        // NOLINT(readability-identifier-naming): zstd C API.
import star.zstd_compression;
import star.lua;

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
import star.pane;
import star.lua_components;
import star.widget_parsing;
import star.gui_reader;

import star.base_script_pane;

import star.script_pane;
import star.lua_game_converters;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.item_descriptor;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.warping;
import star.world_geometry;
import star.wiring;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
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
import star.game_timers;
import star.world_client;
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
import star.ai_types;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.host_address;
import star.socket;
import star.tcp;
import star.net_packet_socket;
import star.universe_connection;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe
import star.universe_client;
import star.widget_lua_bindings;
import star.canvas_widget;
import star.item;
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.item_grid_widget;
import star.image_widget;

import star.player_lua_bindings;
import star.item_tooltip;
import star.config_lua_bindings;
import star.celestial_lua_bindings;
import star.status_controller_lua_bindings;

namespace Star {

ScriptPane::ScriptPane(GuiContext& guiContext, std::shared_ptr<UniverseClient> client,
                       EntityId sourceEntityId)
    : BaseScriptPane(guiContext),
      client_(std::move(client)),
      sourceEntityId_(sourceEntityId) {}

std::expected<std::shared_ptr<ScriptPane>, StarException>
ScriptPane::create(GuiContext& guiContext, std::shared_ptr<UniverseClient> client, Json config,
                   EntityId sourceEntityId) {
    auto pane =
        std::shared_ptr<ScriptPane>(new ScriptPane(guiContext, std::move(client), sourceEntityId));
    auto initialized = pane->init(std::move(config));
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto player =
        lua_bindings::make_player_callbacks(guiContext.root(), *pane->client_->main_player());
    if (!player)
        return std::unexpected(std::move(player.error()));
    auto playerAdded = pane->script.add_callbacks("player", std::move(*player));
    if (!playerAdded)
        return std::unexpected(std::move(playerAdded.error()));
    auto status = lua_bindings::make_status_controller_callbacks(
        pane->client_->main_player()->status_controller());
    if (!status)
        return std::unexpected(std::move(status.error()));
    auto statusAdded = pane->script.add_callbacks("status", std::move(*status));
    if (!statusAdded)
        return std::unexpected(std::move(statusAdded.error()));
    auto celestial = lua_bindings::make_celestial_callbacks(guiContext.root(), *pane->client_);
    if (!celestial)
        return std::unexpected(std::move(celestial.error()));
    auto celestialAdded = pane->script.add_callbacks("celestial", std::move(*celestial));
    if (!celestialAdded)
        return std::unexpected(std::move(celestialAdded.error()));
    return pane;
}

std::expected<void, StarException> ScriptPane::displayed() {
    auto world = client_->world_client();
    if (world && world->in_world()) {
        auto configured = script.set_lua_root(world->lua_root());
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        auto callbacks =
            lua_bindings::make_world_callbacks(context().root().spatial_logger(), *world);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        auto added = script.add_callbacks("world", std::move(*callbacks));
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return BaseScriptPane::displayed();
}

std::expected<void, StarException> ScriptPane::dismissed() {
    auto dismissed = BaseScriptPane::dismissed();
    auto removed = script.remove_callbacks("world");
    if (!dismissed)
        return std::unexpected(std::move(dismissed.error()));
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    return {};
}

std::expected<void, StarException> ScriptPane::tick(float dt) {
    if (sourceEntityId_ != NULL_ENTITY_ID) {
        auto reachable = client_->world_client()->player_can_reach_entity(sourceEntityId_);
        if (!reachable)
            return std::unexpected(std::move(reachable.error()));
        if (!*reachable)
            dismiss();
    }
    return BaseScriptPane::tick(dt);
}

std::expected<std::shared_ptr<Pane>, StarException>
ScriptPane::create_tooltip(Vec2I const& screenPosition) {
    auto result = recover_lua_script_error(script.invoke<Json>("createTooltip", screenPosition));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result && !(**result).is_null())
        return build_script_tooltip(**result);
    std::shared_ptr<Item> item;
    if (auto child = get_child_at(screenPosition)) {
        if (auto itemSlot = as<ItemSlotWidget>(child))
            item = itemSlot->item();
        if (auto itemGrid = as<ItemGridWidget>(child)) {
            auto selected = itemGrid->item_at(screenPosition);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            item = std::move(*selected);
        }
    }
    if (item)
        return item_tooltip_builder::build_item_tooltip(context(), item, client_->main_player());
    return std::shared_ptr<Pane>{};
}

std::expected<LuaCallbacks, StarException> ScriptPane::make_pane_callbacks() {
    auto callbacks = BaseScriptPane::make_pane_callbacks();
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    auto registered =
        callbacks->register_callback("sourceEntity", [this]() { return sourceEntityId_; });
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    return std::move(*callbacks);
}

std::expected<bool, StarException> ScriptPane::open_with_inventory() const {
    return resolvedConfig.get<bool>("openWithInventory", false);
}

std::expected<bool, StarException> ScriptPane::close_with_inventory() const {
    auto open = open_with_inventory();
    if (!open)
        return std::unexpected(std::move(open.error()));
    return resolvedConfig.get<bool>("closeWithInventory", *open);
}

EntityId ScriptPane::source_entity_id() const {
    return sourceEntityId_;
}

}  // namespace Star
