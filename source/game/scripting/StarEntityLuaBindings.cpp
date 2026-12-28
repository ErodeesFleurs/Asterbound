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

namespace Star {
std::expected<LuaCallbacks, StarException>
lua_bindings::make_entity_callbacks(Entity const& entity) {
    auto damageTeam = [&entity](LuaEngine& engine) -> std::expected<LuaTable, StarException> {
        auto table = engine.create_table();
        if (!table)
            return table;
        auto team = entity.get_team();
        auto type = enum_name<TEAM_TYPE_NAMES>(team.type);
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (auto result = table->set("type", *type); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = table->set("team", team.team); !result)
            return std::unexpected(std::move(result.error()));
        return table;
    };

    auto isValidTarget = [&entity](EntityId entityId) -> std::expected<bool, StarException> {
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
    };

    auto distanceToEntity = [&entity](EntityId entityId) -> std::expected<Vec2F, StarException> {
        auto world = entity.world();
        if (!world)
            return std::unexpected(std::move(world.error()));
        Vec2F dist;
        if (auto target = world->get().entity(entityId))
            dist = world->get().geometry().diff(target->position(), entity.position());
        return dist;
    };

    auto targetSight = [&entity](EntityId entityId, std::optional<double> range)
        -> std::expected<std::optional<bool>, StarException> {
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
    };

    LuaCallbacks callbacks;
    auto result = callbacks.register_all(

        bind_method<&Entity::entity_id>("id", entity), bind_callback("damageTeam", damageTeam),
        bind_callback("isValidTarget", isValidTarget),
        bind_callback("distanceToEntity", distanceToEntity),
        bind_callback("entityInSight",
                      [targetSight](EntityId id) {
                          return targetSight(id, {}).transform(
                              [](std::optional<bool> visible) { return visible.value_or(false); });
                      }),
        bind_callback("targetSight",
                      [targetSight](EntityId id, double range) { return targetSight(id, range); }),
        bind_callback("position", [&entity] { return RenderFrameScope::position(entity); }),
        bind_callback("entityType",
                      [&entity] { return enum_name<ENTITY_TYPE_NAMES>(entity.entity_type()); }),
        bind_method<&Entity::unique_id>("uniqueId", entity),
        bind_method<&Entity::persistent>("persistent", entity));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}
}  // namespace Star
