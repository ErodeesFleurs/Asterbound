module;
import std;
import star.format;
import star.json;
import star.lua;
import star.list;
import star.strong_typedef;
import star.data_stream;
import star.id_map;
import star.game_types;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.string;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.audio;
import star.map;
import star.set;

// Match client include order for SIMD intrinsics used by xxhash.
import star.status_types;
import star.damage_types;
import star.world_geometry;
import star.damage;
import star.lua_components;
import star.lua_actor_movement_component;
import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.entity_rendering_types;
import star.stat_collection;
import star.status_effect_database;
import star.status_controller;
import star.lua_game_converters;

module star.status_controller_lua_bindings;

namespace Star {
namespace {

LuaTupleReturn<List<Json>, std::uint64_t> history_tuple(StatusController::DamageHistory&& history) {
    return lua_tuple_return(std::move(history.first), history.second);
}

template <typename EffectType>
requires(std::same_as<EffectType, PersistentStatusEffect> ||
         std::same_as<EffectType, EphemeralStatusEffect>)
std::expected<List<EffectType>, StarException>
decode_status_effects(JsonArray const& input,
                      std::expected<EffectType, StarException> (&decode)(Json const&)) {
    List<EffectType> effects;
    effects.reserve(input.size());
    for (auto const& json : input) {
        auto effect = decode(json);
        if (!effect)
            return std::unexpected(std::move(effect.error()));
        effects.push_back(std::move(*effect));
    }
    return effects;
}

}  // namespace

std::expected<LuaCallbacks, StarException>
lua_bindings::make_status_controller_callbacks(StatusController& status) {
    LuaCallbacks callbacks;
    auto resources =
        callbacks
            .register_all(bind_method<&StatusController::status_property>("statusProperty", status),
                          bind_method<&StatusController::set_status_property>("setStatusProperty",
                                                                              status),
                          bind_method<&StatusController::stat>("stat", status),
                          bind_method<&StatusController::stat_positive>("statPositive", status),
                          bind_method<&StatusController::resource_names>("resourceNames", status),
                          bind_method<&StatusController::is_resource>("isResource", status),
                          bind_method<&StatusController::resource>("resource", status),
                          bind_method<&StatusController::resource_positive>("resourcePositive",
                                                                            status),
                          bind_method<&StatusController::set_resource>("setResource", status),
                          bind_method<&StatusController::modify_resource>("modifyResource", status),
                          bind_method<&StatusController::give_resource>("giveResource", status),
                          bind_method<&StatusController::consume_resource>("consumeResource",
                                                                           status),
                          bind_method<
                              &StatusController::over_consume_resource>("overConsumeResource",
                                                                        status),
                          bind_method<&StatusController::resource_locked>("resourceLocked", status),
                          bind_method<&StatusController::set_resource_locked>("setResourceLocked",
                                                                              status),
                          bind_method<&StatusController::reset_resource>("resetResource", status),
                          bind_method<&StatusController::reset_all_resources>("resetAllResources",
                                                                              status),
                          bind_method<&StatusController::resource_max>("resourceMax", status),
                          bind_method<&StatusController::resource_percentage>("resourcePercentage",
                                                                              status),
                          bind_method<
                              &StatusController::set_resource_percentage>("setResourcePercentage",
                                                                          status),
                          bind_method<&StatusController::
                                          modify_resource_percentage>("modifyResourcePercentage",
                                                                      status));
    if (!resources)
        return std::unexpected(std::move(resources.error()));

    auto effects = callbacks.register_all(
        bind_method<&StatusController::persistent_effects_json>("getPersistentEffects", status),
        bind_callback("addPersistentEffect",
                      [&status](String const& group, Json const& json) {
                          return json_to_persistent_status_effect(json).and_then(
                              [&](auto const& effect) {
                                  return status.add_persistent_effect(group, effect);
                              });
                      }),
        bind_callback("addPersistentEffects",
                      [&status](String const& group, JsonArray const& input) {
                          return decode_status_effects(input, json_to_persistent_status_effect)
                              .and_then([&](auto const& decoded) {
                                  return status.add_persistent_effects(group, decoded);
                              });
                      }),
        bind_callback("setPersistentEffects",
                      [&status](String const& group, JsonArray const& input) {
                          return decode_status_effects(input, json_to_persistent_status_effect)
                              .and_then([&](auto const& decoded) {
                                  return status.set_persistent_effects(group, decoded);
                              });
                      }),
        bind_method<&StatusController::clear_persistent_effects>("clearPersistentEffects", status),
        bind_method<&StatusController::clear_all_persistent_effects>("clearAllPersistentEffects",
                                                                     status),
        bind_callback("addEphemeralEffect",
                      [&status](String effect, std::optional<float> duration,
                                std::optional<EntityId> source) {
                          return status
                              .add_ephemeral_effect(EphemeralStatusEffect{.uniqueEffect =
                                                                              std::move(effect),
                                                                          .duration = duration},
                                                    source);
                      }),
        bind_callback("addEphemeralEffects",
                      [&status](JsonArray const& input, std::optional<EntityId> source) {
                          return decode_status_effects(input, json_to_ephemeral_status_effect)
                              .and_then([&](auto const& decoded) {
                                  return status.add_ephemeral_effects(decoded, source);
                              });
                      }),
        bind_callback("removeEphemeralEffect",
                      [&status](String const& name) {
                          // Lua returns nil whether or not the effect was present.
                          return status.remove_ephemeral_effect(name).transform([](bool) {});
                      }),
        bind_method<&StatusController::clear_ephemeral_effects>("clearEphemeralEffects", status));
    if (!effects)
        return std::unexpected(std::move(effects.error()));

    auto result =
        callbacks
            .register_all(bind_callback("damageTakenSince",
                                        [&status](std::optional<std::uint64_t> since) {
                                            return status.damage_taken_since(since.value_or(0))
                                                .transform(history_tuple);
                                        }),
                          bind_callback("inflictedHitsSince",
                                        [&status](std::optional<std::uint64_t> since) {
                                            return status.inflicted_hits_since(since.value_or(0))
                                                .transform(history_tuple);
                                        }),
                          bind_callback("inflictedDamageSince",
                                        [&status](std::optional<std::uint64_t> since) {
                                            return status.inflicted_damage_since(since.value_or(0))
                                                .transform(history_tuple);
                                        }),
                          bind_callback("activeUniqueStatusEffectSummary",
                                        [&status] {
                                            return status.active_unique_status_effect_summary()
                                                .transformed([](auto const& effect) {
                                                    JsonArray entry = {effect.first};
                                                    if (effect.second)
                                                        entry.push_back(*effect.second);
                                                    return entry;
                                                });
                                        }),
                          bind_method<&StatusController::
                                          unique_status_effect_active>("uniqueStatusEffectActive",
                                                                       status),
                          bind_method<&StatusController::primary_directives>("primaryDirectives",
                                                                             status),
                          bind_image_callback("setPrimaryDirectives",
                                              [&status](std::optional<String> directives) {
                                                  status.set_primary_directives(
                                                      std::move(directives).value_or(String{}));
                                              }),
                          bind_method<&StatusController::
                                          apply_self_damage_request>("applySelfDamageRequest",
                                                                     status));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star
