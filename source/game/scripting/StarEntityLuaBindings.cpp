module;
import std;
import star.format;
import star.json;
import star.json_extra;
import star.id_map;
import star.lua;
import star.performance;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.rpc_promise;
import star.a_star;
import star.ordered_set;
import star.audio;
import star.thread;
import star.map;
import star.set;
import star.color;
import star.string;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.lru_cache;
import star.time;
import star.ttl_cache;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.lua_game_converters;
import star.uuid;
import star.drawable;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.humanoid;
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
import star.game_timers;
import star.actor_movement_controller;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.aggressive_entity;
import star.scripted_entity;
import star.monster_database;
import star.effect_emitter;
import star.monster;
import star.npc_database;
import star.npc;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;

module star.entity_lua_bindings;
import star.world_lua_bindings;

namespace Star::lua_bindings::entity_callbacks {
EntityId id(Entity const& entity);
[[nodiscard]] std::expected<LuaTable, StarException> damage_team(Entity const& entity,
                                                                 LuaEngine& engine);
[[nodiscard]] std::expected<bool, StarException> is_valid_target(Entity const& entity,
                                                                 EntityId entityId);
[[nodiscard]] std::expected<Vec2F, StarException> distance_to_entity(Entity const& entity,
                                                                     EntityId entityId);
[[nodiscard]] std::expected<std::optional<bool>, StarException>
target_sight(Entity const& entity, EntityId entityId, std::optional<double> range);
}  // namespace Star::lua_bindings::entity_callbacks

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_entity_callbacks(Entity const& entity) {
    LuaCallbacks callbacks;

    if (auto registration =
            callbacks.register_callback_with_signature<EntityId>("id",
                                                                 [&entity]() {
                                                                     return entity_callbacks::id(
                                                                         entity);
                                                                 });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            LuaTable, LuaEngine&>("damageTeam",
                                                  [&entity](LuaEngine& engine) {
                                                      return entity_callbacks::damage_team(entity,
                                                                                           engine);
                                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            bool, EntityId>("isValidTarget",
                                            [&entity](EntityId entityId) {
                                                return entity_callbacks::is_valid_target(entity,
                                                                                         entityId);
                                            });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                Vec2F, EntityId>("distanceToEntity",
                                 [&entity](EntityId entityId) {
                                     return entity_callbacks::distance_to_entity(entity, entityId);
                                 });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback("entityInSight", [&entity](EntityId id) {
            return entity_callbacks::target_sight(entity, id, {}).transform(
                [](std::optional<bool> visible) { return visible.value_or(false); });
        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("targetSight", [&entity](EntityId id, double range) {
                return entity_callbacks::target_sight(entity, id, range);
            });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("position", [&entity]() {
                return lua_bindings::RenderPositionScope::position(entity);
            });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback("entityType",
                                                        [&entity]() {
                                                            return enum_name<ENTITY_TYPE_NAMES>(
                                                                entity.entity_type());
                                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("uniqueId", [&entity]() { return entity.unique_id(); });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("persistent", [&entity]() { return entity.persistent(); });
        !registration)
        return std::unexpected(std::move(registration.error()));

    return callbacks;
}

EntityId lua_bindings::entity_callbacks::id(Entity const& entity) {
    return entity.entity_id();
}

std::expected<LuaTable, StarException>
lua_bindings::entity_callbacks::damage_team(Entity const& entity, LuaEngine& engine) {
    auto table = engine.create_table();
    if (!table)
        return std::unexpected(std::move(table.error()));
    auto team = entity.get_team();
    auto type = enum_name<TEAM_TYPE_NAMES>(team.type);
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (auto result = table->set("type", *type); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = table->set("team", team.team); !result)
        return std::unexpected(std::move(result.error()));
    return table;
}

std::expected<bool, StarException>
lua_bindings::entity_callbacks::is_valid_target(Entity const& entity, EntityId entityId) {
    performance::Span timing(performance::Metric::TargetValidation);
    auto world = entity.world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto target = world->get().entity(entityId);

    if (!target || !entity.get_team().can_damage(target->get_team(), false))
        return false;

    if (auto monster = as_ref<Monster>(*target))
        return monster->get().aggressive();

    if (auto npc = as_ref<Npc>(*target)) {
        if (auto attackerNpc = as_ref<Npc>(entity))
            return npc->get().aggressive() || attackerNpc->get().aggressive();
        return true;
    }

    return is<Player>(target);
}

std::expected<Vec2F, StarException>
lua_bindings::entity_callbacks::distance_to_entity(Entity const& entity, EntityId entityId) {
    auto world = entity.world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    Vec2F dist;
    if (auto target = world->get().entity(entityId))
        dist = world->get().geometry().diff(target->position(), entity.position());
    return dist;
}

std::expected<std::optional<bool>, StarException>
lua_bindings::entity_callbacks::target_sight(Entity const& entity, EntityId entityId,
                                              std::optional<double> range) {
    performance::Span timing(performance::Metric::TargetValidation);
    auto world = entity.world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto target = world->get().entity(entityId);
    if (!target)
        return {};

    auto origin = entity.position();
    auto position = target->position();
    // Match world.magnitude(origin, position) compared to a Lua number. The
    // visibility ray runs in the opposite direction, including at the seam.
    if (range && world->get().geometry().diff(origin, position).magnitude() > *range)
        return {};
    auto collision = world->get().line_tile_collision(position, origin);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    return !*collision;
}

}  // namespace Star
