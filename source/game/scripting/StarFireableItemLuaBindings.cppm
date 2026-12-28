module;
import std;
import star.string;
import star.format;
import star.json;
import star.json_extra;
import star.id_map;
import star.lua;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.rpc_promise;
import star.a_star;

import star.lua_game_converters;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.animation;
import star.particle;
import star.interaction_types;
import star.tile_damage;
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
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.status_effect_item;
import star.lua_components;
import star.fireable_item;

export module star.fireable_item_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_fireable_item_callbacks(FireableItem& fireableItem);
}

namespace Star::lua_bindings {
namespace fireable_item_callbacks {

std::expected<void, StarException> fire(FireableItem& item, std::optional<String> const& mode) {
    auto fireMode = FireMode::Primary;
    if (mode) {
        auto alt = mode->equals_ignore_case("Alt");
        if (!alt)
            return std::unexpected(std::move(alt.error()));
        if (*alt) {
            fireMode = FireMode::Alt;
        } else {
            auto primary = mode->equals_ignore_case("Primary");
            if (!primary)
                return std::unexpected(std::move(primary.error()));
            if (!*primary)
                return std::unexpected(
                    StarException("Invalid fire mode specified! Must be 'Primary' or 'Alt'"));
        }
    }
    if (item.ready())
        return item.fire(fireMode, false, true);
    return {};
}

}  // namespace fireable_item_callbacks

std::expected<LuaCallbacks, StarException> make_fireable_item_callbacks(FireableItem& item) {
    auto setCooldown = [&item](float time) {
        item.set_cooling_down(time > 0);
        item.set_fire_timer(time);
    };
    LuaCallbacks callbacks;
    auto result =
        callbacks.register_all(bind_callback("fire",
                                             [&item](std::optional<String> const& mode) {
                                                 return fireable_item_callbacks::fire(item, mode);
                                             }),
                               bind_method<&FireableItem::trigger_cooldown>("triggerCooldown",
                                                                            item),
                               bind_callback("setCooldown", setCooldown),
                               bind_callback("endCooldown", [setCooldown] { setCooldown(0); }),
                               bind_method<&FireableItem::cooldown_time>("cooldownTime", item),
                               bind_callback("fireableParam",
                                             [&item](String const& name, Json const& fallback) {
                                                 return item.fireable_param(name, fallback);
                                             }),
                               bind_callback("fireMode",
                                             [&item]() -> String {
                                                 switch (item.fire_mode()) {
                                                     case FireMode::Primary:
                                                         return "Primary";
                                                     case FireMode::Alt:
                                                         return "Alt";
                                                     default:
                                                         return "None";
                                                 }
                                             }),
                               bind_method<&FireableItem::ready>("ready", item),
                               bind_method<&FireableItem::firing>("firing", item),
                               bind_method<&FireableItem::windup>("windingUp", item),
                               bind_method<&FireableItem::cooling_down>("coolingDown", item),
                               bind_callback("ownerFullEnergy",
                                             [&item] {
                                                 return item.owner().and_then([](auto owner) {
                                                     return owner.get().full_energy();
                                                 });
                                             }),
                               bind_callback("ownerEnergy",
                                             [&item] {
                                                 // The Lua API exposes a boolean, not the native energy amount.
                                                 return item.owner()
                                                     .and_then([](auto owner) {
                                                         return owner.get().energy();
                                                     })
                                                     .transform([](float energy) {
                                                         return static_cast<bool>(energy);
                                                     });
                                             }),
                               bind_callback("ownerEnergyLocked",
                                             [&item] {
                                                 return item.owner().and_then([](auto owner) {
                                                     return owner.get().energy_locked();
                                                 });
                                             }),
                               bind_callback("ownerConsumeEnergy",
                                             [&item](float energy) {
                                                 return item.owner().and_then([energy](auto owner) {
                                                     return owner.get().consume_energy(energy);
                                                 });
                                             }),
                               bind_callback("ownerAimPosition", [&item] {
                                   return item.owner().and_then(
                                       [](auto owner) { return owner.get().aim_position(); });
                               }));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star::lua_bindings
