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

namespace Star::lua_bindings::fireable_item_callbacks {
[[nodiscard]] std::expected<void, StarException> fire(FireableItem& fireableItem,
                                                      std::optional<String> const& mode);
[[nodiscard]] std::expected<void, StarException> trigger_cooldown(FireableItem& fireableItem);
void set_cooldown(FireableItem& fireableItem, float cooldownTime);
void end_cooldown(FireableItem& fireableItem);
float cooldown_time(FireableItem& fireableItem);
[[nodiscard]] std::expected<Json, StarException>
fireable_param(FireableItem& fireableItem, String const& name, Json const& def);
String fire_mode(FireableItem& fireableItem);
bool ready(FireableItem& fireableItem);
bool firing(FireableItem& fireableItem);
[[nodiscard]] std::expected<bool, StarException> winding_up(FireableItem& fireableItem);
bool cooling_down(FireableItem& fireableItem);
[[nodiscard]] std::expected<bool, StarException> owner_full_energy(FireableItem& fireableItem);
[[nodiscard]] std::expected<bool, StarException> owner_energy(FireableItem& fireableItem);
[[nodiscard]] std::expected<bool, StarException> owner_energy_locked(FireableItem& fireableItem);
[[nodiscard]] std::expected<bool, StarException> owner_consume_energy(FireableItem& fireableItem,
                                                                      float energy);
}  // namespace Star::lua_bindings::fireable_item_callbacks

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_fireable_item_callbacks(FireableItem& fireableItem) {
    LuaCallbacks callbacks;

    if (auto registration =
            callbacks.register_callback_with_signature<
                void, std::optional<String>>("fire",
                                             [&fireableItem](std::optional<String> const& mode) {
                                                 return fireable_item_callbacks::fire(fireableItem,
                                                                                      mode);
                                             });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                void>("triggerCooldown",
                      [&fireableItem]() {
                          return fireable_item_callbacks::trigger_cooldown(fireableItem);
                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                void, float>("setCooldown",
                             [&fireableItem](float time) {
                                 return fireable_item_callbacks::set_cooldown(fireableItem, time);
                             });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            void>("endCooldown",
                                  [&fireableItem]() {
                                      return fireable_item_callbacks::end_cooldown(fireableItem);
                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            float>("cooldownTime",
                                   [&fireableItem]() {
                                       return fireable_item_callbacks::cooldown_time(fireableItem);
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                Json, String, Json>("fireableParam",
                                    [&fireableItem](String const& name, Json const& def) {
                                        return fireable_item_callbacks::fireable_param(fireableItem,
                                                                                       name, def);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            String>("fireMode",
                                    [&fireableItem]() {
                                        return fireable_item_callbacks::fire_mode(fireableItem);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<bool>("ready",
                                                        [&fireableItem]() {
                                                            return fireable_item_callbacks::ready(
                                                                fireableItem);
                                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<bool>("firing",
                                                        [&fireableItem]() {
                                                            return fireable_item_callbacks::firing(
                                                                fireableItem);
                                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            bool>("windingUp",
                                  [&fireableItem]() {
                                      return fireable_item_callbacks::winding_up(fireableItem);
                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            bool>("coolingDown",
                                  [&fireableItem]() {
                                      return fireable_item_callbacks::cooling_down(fireableItem);
                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                bool>("ownerFullEnergy",
                      [&fireableItem]() {
                          return fireable_item_callbacks::owner_full_energy(fireableItem);
                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            bool>("ownerEnergy",
                                  [&fireableItem]() {
                                      return fireable_item_callbacks::owner_energy(fireableItem);
                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                bool>("ownerEnergyLocked",
                      [&fireableItem]() {
                          return fireable_item_callbacks::owner_energy_locked(fireableItem);
                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                bool, float>("ownerConsumeEnergy",
                             [&fireableItem](float energy) {
                                 return fireable_item_callbacks::owner_consume_energy(fireableItem,
                                                                                      energy);
                             });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            Vec2F>("ownerAimPosition",
                                   [&fireableItem]() -> std::expected<Vec2F, StarException> {
                                       auto owner = fireableItem.owner();
                                       if (!owner)
                                           return std::unexpected(std::move(owner.error()));
                                       return owner->get().aim_position();
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));

    return callbacks;
}

// Triggers the item to fire
//
// @param[opt] fireMode fireMode to trigger; should be 'Primary' or 'Alt'
// (defaults to Primary)
// @return nil
std::expected<void, StarException>
lua_bindings::fireable_item_callbacks::fire(FireableItem& fireableItem,
                                            std::optional<String> const& mode) {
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
    if (fireableItem.ready())
        return fireableItem.fire(fireMode, false, true);
    return {};
}

// Triggers the item's cooldown
//
// @return nil
std::expected<void, StarException>
lua_bindings::fireable_item_callbacks::trigger_cooldown(FireableItem& fireableItem) {
    return fireableItem.trigger_cooldown();
}

// Sets the item's current cooldown to the specified time (will not change the
// default cooldown)
//
// @param cooldownTime time in seconds for this cooldown period
// @return nil
void lua_bindings::fireable_item_callbacks::set_cooldown(FireableItem& fireableItem,
                                                         float cooldownTime) {
    fireableItem.set_cooling_down(cooldownTime > 0);
    fireableItem.set_fire_timer(cooldownTime);
}

// Ends the item's cooldown, readying it to fire
//
// @return nil
void lua_bindings::fireable_item_callbacks::end_cooldown(FireableItem& fireableItem) {
    fireableItem.set_cooling_down(false);
    fireableItem.set_fire_timer(0);
}

// Returns the item's default cooldown time
//
// @return the default cooldown time in seconds
float lua_bindings::fireable_item_callbacks::cooldown_time(FireableItem& fireableItem) {
    return fireableItem.cooldown_time();
}

// Gets the value of a configuration option for this item.
//
// @string name the name of the configuration parameter to get, as specified in
// the
// item's configuration
// @param[opt] default a default value that will be returned if the given
// configuration key does not exist in the item's configuration.
// @return[1] nil if the item has no configuration option with the given name,
// and no default value is given.
// @return[2] the value of the configuration option, or the given default value.
std::expected<Json, StarException>
lua_bindings::fireable_item_callbacks::fireable_param(FireableItem& fireableItem,
                                                      String const& name, Json const& def) {
    return fireableItem.fireable_param(name, def);
}

// Gets the current fire mode of the item
//
// @return string representation of the fire mode: 'Primary', 'Alt' or 'None'
String lua_bindings::fireable_item_callbacks::fire_mode(FireableItem& fireableItem) {
    if (fireableItem.fire_mode() == FireMode::Primary)
        return "Primary";
    else if (fireableItem.fire_mode() == FireMode::Alt)
        return "Alt";
    else
        return "None";
}

// Determine whether the item is currently ready to be fired
//
// @return true if the item is ready
bool lua_bindings::fireable_item_callbacks::ready(FireableItem& fireableItem) {
    return fireableItem.ready();
}

// Determine whether the item is currently firing
//
// @return true if the item is firing
bool lua_bindings::fireable_item_callbacks::firing(FireableItem& fireableItem) {
    return fireableItem.firing();
}

// Determine whether the item is currently winding up to fire
//
// @return true if the item is winding up
std::expected<bool, StarException>
lua_bindings::fireable_item_callbacks::winding_up(FireableItem& fireableItem) {
    return fireableItem.windup();
}

// Determine whether the item is currently cooling down from firing
//
// @return true if the item is cooling down
bool lua_bindings::fireable_item_callbacks::cooling_down(FireableItem& fireableItem) {
    return fireableItem.cooling_down();
}

// Determine whether the item's owner has full energy
//
// @return true if the owner's energy is full
std::expected<bool, StarException>
lua_bindings::fireable_item_callbacks::owner_full_energy(FireableItem& fireableItem) {
    auto owner = fireableItem.owner();
    if (!owner)
        return std::unexpected(std::move(owner.error()));
    return owner->get().full_energy();
}

// Determine the amount of energy that the item's owner currently has
//
// @return the owner's current energy
std::expected<bool, StarException>
lua_bindings::fireable_item_callbacks::owner_energy(FireableItem& fireableItem) {
    auto owner = fireableItem.owner();
    if (!owner)
        return std::unexpected(std::move(owner.error()));
    auto energy = owner->get().energy();
    if (!energy)
        return std::unexpected(std::move(energy.error()));
    return static_cast<bool>(*energy);
}

// Determine whether the item's owner's energy pool is currently locked
//
// @return true if the owner's energy pool is currently locked
std::expected<bool, StarException>
lua_bindings::fireable_item_callbacks::owner_energy_locked(FireableItem& fireableItem) {
    auto owner = fireableItem.owner();
    if (!owner)
        return std::unexpected(std::move(owner.error()));
    return owner->get().energy_locked();
}

// Attempt to consume the specified amount of the owner's energy
//
// @param amount the amount of energy to consume
// @return true if the energy was consumed successfully
std::expected<bool, StarException>
lua_bindings::fireable_item_callbacks::owner_consume_energy(FireableItem& fireableItem,
                                                            float energy) {
    auto owner = fireableItem.owner();
    if (!owner)
        return std::unexpected(std::move(owner.error()));
    return owner->get().consume_energy(energy);
}

}  // namespace Star
