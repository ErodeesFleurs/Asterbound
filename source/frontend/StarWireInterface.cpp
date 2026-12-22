import std;
import star.format;
import star.xx_hash;
import star.json;
import star.id_map;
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
import star.image;
import star.math_common;
import star.random;
import star.weighted_pool;
import star.ordered_map;
import star.lru_cache;
import star.time;
import star.ttl_cache;
import star.perlin;
import star.random_point;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.rpc_promise;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.a_star;
import star.periodic_function;
import star.spline;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.application_controller;
import star.renderer;
import star.lua_root;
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
import star.world_geometry;
import star.wiring;

import star.wire_interface;
import star.widget_parsing;
import star.gui_reader;
import star.tile_sector_array;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.tile_modification;
import star.warping;
import star.inspectable_entity;
import star.plant;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.world_structure;
import star.chat_action;
import star.entity_rendering;
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.world_client;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.wire_entity;
import star.liquid_types;
import star.collision_generator;
import star.world_tiles;
import star.entity_rendering_types;
import star.sky_types;
import star.sky_parameters;
import star.sky_render_data;
import star.plant_database;
import star.parallax;
import star.animation;
import star.particle;
import star.weather_types;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.material_render_profile;
import star.tile_drawer;
import star.tile_painter;
import star.environment_painter;
import star.world_camera;
import star.world_painter;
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
import star.item;
import star.non_rotated_drawables_item;
import star.tool_user_item;
import star.beam_item;
import star.status_effect_item;
import star.fireable_item;
import star.swingable_item;
import star.durability_item;
import star.pointable_item;
struct PreviewTile;
import star.preview_tile_tool;
import star.tools;

namespace Star {
namespace {

// Use occupied tile spaces (including wraparound), not just object anchors.
std::expected<std::shared_ptr<WireEntity>, StarException>
first_wire_at(WorldClient const& world, Vec2I const& position,
              std::optional<WireNode> required = {}) {
    std::shared_ptr<WireEntity> found;
    auto consider = [&](auto const& entity) -> std::expected<void, StarException> {
        if (!found) {
            auto wire = as<WireEntity>(entity);
            if (wire && (!required || required->nodeIndex < wire->node_count(required->direction)))
                found = std::move(wire);
        }
        return {};
    };
    auto scanned = world.for_each_entity_at_tile(position, consider);
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    return found;
}

}  // namespace

WirePane::WirePane(GuiContext& guiContext, std::shared_ptr<WorldClient> worldClient,
                   std::shared_ptr<Player> player, std::shared_ptr<WorldPainter> worldPainter)
    : Pane(guiContext),
      worldClient_(std::move(worldClient)),
      player_(std::move(player)),
      worldPainter_(std::move(worldPainter)) {}

std::expected<std::shared_ptr<WirePane>, StarException>
WirePane::create(GuiContext& guiContext, std::shared_ptr<WorldClient> worldClient,
                 std::shared_ptr<Player> player, std::shared_ptr<WorldPainter> worldPainter) {
    auto pane = std::shared_ptr<WirePane>(new WirePane(guiContext, std::move(worldClient),
                                                       std::move(player), std::move(worldPainter)));
    auto initialized = pane->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException> WirePane::initialize_() {
    auto base = initialize_pane();
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto gui = (*assets)->json("/interface/wires/wires.config:gui");
    if (!gui)
        return std::unexpected(std::move(gui.error()));
    GuiReader reader(context());
    auto constructed = reader.construct(*gui, *this);
    if (!constructed)
        return std::unexpected(std::move(constructed.error()));
    nodeSize_ = Vec2F(1.8f, 1.8f);
    auto config = (*assets)->json("/player.config:wireConfig");
    if (!config)
        return std::unexpected(std::move(config.error()));
    {
        auto value = config->get<float>("minWireWidth");
        if (!value)
            return std::unexpected(std::move(value.error()));
        minBeamWidth_ = *value;
    }
    {
        auto value = config->get<float>("maxWireWidth");
        if (!value)
            return std::unexpected(std::move(value.error()));
        maxBeamWidth_ = *value;
    }
    {
        auto value = config->get<float>("wireWidthDev", (maxBeamWidth_ - minBeamWidth_) / 3);
        if (!value)
            return std::unexpected(std::move(value.error()));
        beamWidthDev_ = *value;
    }
    {
        auto value = config->get<float>("minWireTrans");
        if (!value)
            return std::unexpected(std::move(value.error()));
        minBeamTrans_ = *value;
    }
    {
        auto value = config->get<float>("maxWireTrans");
        if (!value)
            return std::unexpected(std::move(value.error()));
        maxBeamTrans_ = *value;
    }
    {
        auto value = config->get<float>("wireTransDev", (maxBeamTrans_ - minBeamTrans_) / 3);
        if (!value)
            return std::unexpected(std::move(value.error()));
        beamTransDev_ = *value;
    }
    {
        auto value = config->get<float>("innerBrightnessScale");
        if (!value)
            return std::unexpected(std::move(value.error()));
        innerBrightnessScale_ = *value;
    }
    {
        auto value = config->get<float>("firstStripeThickness");
        if (!value)
            return std::unexpected(std::move(value.error()));
        firstStripeThickness_ = *value;
    }
    {
        auto value = config->get<float>("secondStripeThickness");
        if (!value)
            return std::unexpected(std::move(value.error()));
        secondStripeThickness_ = *value;
    }
    auto titled = set_title({}, "", "Wire you looking at me like that?");
    if (!titled)
        return std::unexpected(std::move(titled.error()));
    disable_scissoring();
    mark_as_container();
    return {};
}

void WirePane::reset() {
    pending_.reset();
}

std::expected<std::shared_ptr<WireEntity>, StarException> WirePane::resolve_pending_source_() {
    auto source = first_wire_at(*worldClient_, pending_->endpoint.entityLocation,
                                WireNode{pending_->direction, pending_->endpoint.nodeIndex});
    if (source && !*source)
        reset();
    return source;
}

std::expected<void, StarException> WirePane::update(float) {
    if (!active())
        return {};
    if (!worldClient_->in_world()) {
        reset();
        dismiss();
        return {};
    }
    if (pending_) {
        if (auto source = resolve_pending_source_(); !source)
            return std::unexpected(std::move(source.error()));
    }
    return {};
}

std::expected<void, StarException> WirePane::render_wire_(Vec2F from, Vec2F to, Color baseColor) {
    if (worldClient_->is_tile_protected(Vec2I::floor(from)) ||
        worldClient_->is_tile_protected(Vec2I::floor(to)))
        return {};

    from = worldPainter_->camera().world_to_screen(from);
    to = worldPainter_->camera().world_to_screen(to);

    auto rangeRand = [&](float dev, float min, float max) -> std::expected<float, StarException> {
        auto value = context().root().presentation_random().normal_float(dev, max);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return clamp<float>(*value, min, max);
    };

    auto width = rangeRand(beamWidthDev_, minBeamWidth_, maxBeamWidth_);
    if (!width)
        return std::unexpected(std::move(width.error()));
    float lineThickness = worldPainter_->camera().pixel_ratio() * *width;
    auto transparency = rangeRand(beamTransDev_, minBeamTrans_, maxBeamTrans_);
    if (!transparency)
        return std::unexpected(std::move(transparency.error()));
    float beamTransparency = *transparency;
    baseColor.set_alpha_f(baseColor.alpha_f() * beamTransparency);
    Color innerStripe = baseColor;
    innerStripe.set_value(1 - (1 - innerStripe.value()) / innerBrightnessScale_);
    innerStripe.set_saturation(innerStripe.saturation() / innerBrightnessScale_);
    Color firstStripe = innerStripe;
    innerStripe.set_value(1 - (1 - innerStripe.value()) / innerBrightnessScale_);
    innerStripe.set_saturation(innerStripe.saturation() / innerBrightnessScale_);
    Color secondStripe = innerStripe;

    {
        auto drawn = context().draw_line(from, to, baseColor.to_rgba(), lineThickness);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    {
        auto drawn = context().draw_line(from, to, firstStripe.to_rgba(),
                                         lineThickness * firstStripeThickness_);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    {
        auto drawn = context().draw_line(from, to, secondStripe.to_rgba(),
                                         lineThickness * secondStripeThickness_);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    return {};
}

std::expected<void, StarException> WirePane::render_impl() {
    if (!worldClient_->in_world())
        return {};
    auto const& camera = worldPainter_->camera();
    auto entities = worldClient_->query<WireEntity>(RectF(worldClient_->client_window()));
    if (!entities)
        return std::unexpected(std::move(entities.error()));
    auto badWire = Color::rgb_f(0.6f + static_cast<float>(std::sin(time::monotonic_time() *
                                                                   std::numbers::pi * 2.0)) *
                                           0.4f,
                                0.0f, 0.0f);
    for (auto const& entity : *entities) {
        for (auto direction : {WireDirection::Input, WireDirection::Output}) {
            for (std::size_t i = 0; i < entity->node_count(direction); ++i) {
                WireNode node{.direction = direction, .nodeIndex = i};
                auto offset = entity->node_position(node);
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                Vec2I position = entity->tile_position() + *offset;
                if (worldClient_->is_tile_protected(position))
                    continue;
                auto icon = entity->node_icon(node);
                if (!icon)
                    return std::unexpected(std::move(icon.error()));
                auto size = context().texture_size(*icon);
                if (!size)
                    return std::unexpected(std::move(size.error()));
                auto drawn =
                    context().draw_quad(*icon,
                                        camera.world_to_screen(
                                            center_of_tile(position) -
                                            ((Vec2F(*size) / TILE_PIXELS) / 2.0f)),
                                        camera.pixel_ratio(), Color::PALETTE_WHITE.to_rgba());
                if (!drawn)
                    return std::unexpected(std::move(drawn.error()));
            }
        }
    }
    HashSet<std::pair<WireConnection, WireConnection>> visitedConnections;
    HashMap<Vec2I, std::shared_ptr<WireEntity>> remoteEntities;
    for (auto const& entity : *entities) {
        for (auto direction : {WireDirection::Input, WireDirection::Output}) {
            for (std::size_t i = 0; i < entity->node_count(direction); ++i) {
                WireNode node{.direction = direction, .nodeIndex = i};
                auto offset = entity->node_position(node);
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                auto connections = entity->connections_for_node(node);
                if (!connections)
                    return std::unexpected(std::move(connections.error()));
                auto color = entity->node_color(node);
                if (!color)
                    return std::unexpected(std::move(color.error()));
                Vec2I tile = entity->tile_position();
                Vec2I position = tile + *offset;
                Color baseColor = *color;
                if (direction == WireDirection::Input)
                    baseColor = baseColor.mix(Color::PALETTE_BLACK, 0.8f);
                else {
                    auto state = entity->node_state(node);
                    if (!state)
                        return std::unexpected(std::move(state.error()));
                    if (!*state)
                        baseColor = baseColor.mix(Color::PALETTE_BLACK, 0.8f);
                }
                WireConnection local{tile, i};
                auto otherDirection = other_wire_direction(direction);
                for (auto const& connection : *connections) {
                    auto key = direction == WireDirection::Input ? std::pair{local, connection}
                                                                 : std::pair{connection, local};
                    if (!visitedConnections.add(std::move(key)))
                        continue;
                    Vec2I otherPosition = connection.entityLocation;
                    auto [remote, inserted] = remoteEntities.try_emplace(otherPosition);
                    if (inserted) {
                        auto source = first_wire_at(*worldClient_, otherPosition);
                        if (!source)
                            return std::unexpected(std::move(source.error()));
                        remote->second = std::move(*source);
                    }
                    Color wire = baseColor;
                    if (auto const& source = remote->second) {
                        if (connection.nodeIndex < source->node_count(otherDirection)) {
                            WireNode otherNode{.direction = otherDirection,
                                               .nodeIndex = connection.nodeIndex};
                            auto otherOffset = source->node_position(otherNode);
                            if (!otherOffset)
                                return std::unexpected(std::move(otherOffset.error()));
                            otherPosition += *otherOffset;
                            if (direction == WireDirection::Input) {
                                auto otherColor = source->node_color(otherNode);
                                if (!otherColor)
                                    return std::unexpected(std::move(otherColor.error()));
                                auto state = source->node_state(otherNode);
                                if (!state)
                                    return std::unexpected(std::move(state.error()));
                                wire = *otherColor;
                                if (!*state)
                                    wire = wire.mix(Color::PALETTE_BLACK, 0.8f);
                            }
                        } else
                            wire = badWire;
                    }
                    auto drawn =
                        render_wire_(center_of_tile(position), center_of_tile(otherPosition), wire);
                    if (!drawn)
                        return std::unexpected(std::move(drawn.error()));
                }
            }
        }
    }
    if (pending_) {
        auto source = resolve_pending_source_();
        if (!source)
            return std::unexpected(std::move(source.error()));
        if (*source) {
            WireNode node{pending_->direction, pending_->endpoint.nodeIndex};
            auto offset = (*source)->node_position(node);
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            auto color = (*source)->node_color(node);
            if (!color)
                return std::unexpected(std::move(color.error()));
            float phase =
                0.5f + 0.5f * std::sin(static_cast<double>(time::monotonic_milliseconds()) / 100.0);
            auto aim = camera.screen_to_world(Vec2F(mousePos_) * context().interface_scale());
            return render_wire_(center_of_tile((*source)->tile_position() + *offset), aim,
                                color->mix(Color::PALETTE_WHITE, phase));
        }
    }
    return {};
}

std::expected<bool, StarException> WirePane::send_event(InputEvent const& event) {
    if (std::holds_alternative<MouseMoveEvent>(event) ||
        std::holds_alternative<MouseButtonDownEvent>(event))
        mousePos_ = *context().mouse_position(event);
    return false;
}

std::expected<WireConnector::SwingResult, StarException>
WirePane::swing(WorldGeometry const& geometry, Vec2F pos, FireMode mode) {
    pos = geometry.xwrap(pos);
    if (worldClient_->is_tile_protected(Vec2I(pos))) {
        reset();
        return Protected;
    }
    RectF bounds = {pos - Vec2F(16, 16), pos + Vec2F(16, 16)};
    auto entities = worldClient_->query<WireEntity>(bounds);
    if (!entities)
        return std::unexpected(std::move(entities.error()));
    std::optional<Connector> match;
    float bestDist{};
    if (mode != FireMode::Primary)
        reset();
    for (auto const& entity : *entities) {
        for (auto direction : {WireDirection::Input, WireDirection::Output}) {
            for (std::size_t i = 0; i < entity->node_count(direction); ++i) {
                WireNode node{.direction = direction, .nodeIndex = i};
                auto offset = entity->node_position(node);
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                Vec2F center = center_of_tile(entity->tile_position() + *offset);
                auto nodeBounds = RectF::with_size(center - nodeSize_ / 2.0f, nodeSize_);
                auto contains = geometry.rect_contains(nodeBounds, pos);
                if (!contains)
                    return std::unexpected(std::move(contains.error()));
                if (!*contains)
                    continue;
                if (mode != FireMode::Primary) {
                    auto connected = entity->node_connected(node);
                    if (!connected)
                        return std::unexpected(std::move(connected.error()));
                    if (!*connected)
                        continue;
                }
                float distance = geometry.diff(center, pos).magnitude_squared();
                if (!match || distance < bestDist) {
                    match = Connector{{entity->tile_position(), i}, direction};
                    bestDist = distance;
                }
            }
        }
    }
    if (!match)
        return Nothing;
    if (mode != FireMode::Primary) {
        worldClient_->disconnect_all_wires(match->endpoint.entityLocation,
                                           {match->direction, match->endpoint.nodeIndex});
        return Connect;
    }
    if (pending_) {
        if (pending_->direction == match->direction ||
            pending_->endpoint.entityLocation == match->endpoint.entityLocation)
            return Mismatch;
        if (match->direction == WireDirection::Output) {
            worldClient_->connect_wire(match->endpoint, pending_->endpoint);
        } else {
            worldClient_->connect_wire(pending_->endpoint, match->endpoint);
        }
    } else {
        pending_ = *match;
    }
    return Connect;
}

bool WirePane::connecting() {
    return pending_.has_value();
}

}  // namespace Star
