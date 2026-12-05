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

namespace Star::lua_bindings::status_controller_callbacks {
Json status_property(StatusController& statController, String const& arg1, Json const& arg2);
void set_status_property(StatusController& statController, String const& arg1, Json const& arg2);
float stat(StatusController& statController, String const& arg1);
bool stat_positive(StatusController& statController, String const& arg1);
StringList resource_names(StatusController& statController);
bool is_resource(StatusController& statController, String const& arg1);
float resource(StatusController& statController, String const& arg1);
bool resource_positive(StatusController& statController, String const& arg1);
[[nodiscard]] std::expected<void, StarException> set_resource(StatusController& statController,
                                                              String const& arg1, float arg2);
[[nodiscard]] std::expected<void, StarException> modify_resource(StatusController& statController,
                                                                 String const& arg1, float arg2);
float give_resource(StatusController& statController, String const& resourceName, float amount);
[[nodiscard]] std::expected<bool, StarException> consume_resource(StatusController& statController,
                                                                  String const& arg1, float arg2);
[[nodiscard]] std::expected<bool, StarException>
over_consume_resource(StatusController& statController, String const& arg1, float arg2);
[[nodiscard]] std::expected<bool, StarException> resource_locked(StatusController& statController,
                                                                 String const& arg1);
[[nodiscard]] std::expected<void, StarException>
set_resource_locked(StatusController& statController, String const& arg1, bool arg2);
[[nodiscard]] std::expected<void, StarException> reset_resource(StatusController& statController,
                                                                String const& arg1);
[[nodiscard]] std::expected<void, StarException>
reset_all_resources(StatusController& statController);
[[nodiscard]] std::expected<std::optional<float>, StarException>
resource_max(StatusController& statController, String const& arg1);
[[nodiscard]] std::expected<std::optional<float>, StarException>
resource_percentage(StatusController& statController, String const& arg1);
[[nodiscard]] std::expected<float, StarException>
set_resource_percentage(StatusController& statController, String const& arg1, float arg2);
[[nodiscard]] std::expected<float, StarException>
modify_resource_percentage(StatusController& statController, String const& arg1, float arg2);
[[nodiscard]] std::expected<void, StarException>
add_persistent_effect(StatusController& statController, String const& category, Json const& json);
[[nodiscard]] std::expected<void, StarException>
add_persistent_effects(StatusController& statController, String const& category,
                       JsonArray const& input);
[[nodiscard]] std::expected<void, StarException>
set_persistent_effects(StatusController& statController, String const& category,
                       JsonArray const& input);
[[nodiscard]] std::expected<void, StarException>
clear_persistent_effects(StatusController& statController, String const& arg1);
[[nodiscard]] std::expected<void, StarException>
clear_all_persistent_effects(StatusController& statController);
[[nodiscard]] std::expected<void, StarException>
add_ephemeral_effect(StatusController& statController, String uniqueEffect,
                     std::optional<float> duration, std::optional<EntityId> sourceEntityId);
[[nodiscard]] std::expected<void, StarException>
add_ephemeral_effects(StatusController& statController, JsonArray const& input,
                      std::optional<EntityId> sourceEntityId);
[[nodiscard]] std::expected<void, StarException>
remove_ephemeral_effect(StatusController& statController, String const& arg1);
[[nodiscard]] std::expected<void, StarException>
clear_ephemeral_effects(StatusController& statController);
static LuaTupleReturn<List<Json>, std::uint64_t>
history_tuple(StatusController::DamageHistory&& history) {
    return lua_tuple_return(std::move(history.first), history.second);
}
List<JsonArray> active_unique_status_effect_summary(StatusController& statController);
bool unique_status_effect_active(StatusController& statController, String const& effectName);
}  // namespace Star::lua_bindings::status_controller_callbacks

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_status_controller_callbacks(StatusController& statController) {
    LuaCallbacks callbacks;

    if (auto result = callbacks.register_callback_with_signature<
                      Json, String,
                      Json>("statusProperty",
                            [&statController](String const& name, Json const& def) {
                                return status_controller_callbacks::status_property(statController,
                                                                                    name, def);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String,
                Json>("setStatusProperty",
                      [&statController](String const& name, Json const& value) {
                          return status_controller_callbacks::set_status_property(statController,
                                                                                  name, value);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String>("stat",
                                     [&statController](String const& name) {
                                         return status_controller_callbacks::stat(statController,
                                                                                  name);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String>("statPositive",
                              [&statController](String const& name) {
                                  return status_controller_callbacks::stat_positive(statController,
                                                                                    name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                StringList>("resourceNames",
                            [&statController]() {
                                return status_controller_callbacks::resource_names(statController);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String>("isResource",
                              [&statController](String const& name) {
                                  return status_controller_callbacks::is_resource(statController,
                                                                                  name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                float, String>("resource",
                               [&statController](String const& name) {
                                   return status_controller_callbacks::resource(statController,
                                                                                name);
                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool,
                String>("resourcePositive",
                        [&statController](String const& name) {
                            return status_controller_callbacks::resource_positive(statController,
                                                                                  name);
                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String,
                      float>("setResource",
                             [&statController](String const& name, float value) {
                                 return status_controller_callbacks::set_resource(statController,
                                                                                  name, value);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String,
                      float>("modifyResource",
                             [&statController](String const& name, float value) {
                                 return status_controller_callbacks::modify_resource(statController,
                                                                                     name, value);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String,
                      float>("giveResource",
                             [&statController](String const& name, float amount) {
                                 return status_controller_callbacks::give_resource(statController,
                                                                                   name, amount);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String,
                float>("consumeResource",
                       [&statController](String const& name, float amount) {
                           return status_controller_callbacks::consume_resource(statController,
                                                                                name, amount);
                       });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String,
                float>("overConsumeResource",
                       [&statController](String const& name, float amount) {
                           return status_controller_callbacks::over_consume_resource(statController,
                                                                                     name, amount);
                       });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool,
                String>("resourceLocked",
                        [&statController](String const& name) {
                            return status_controller_callbacks::resource_locked(statController,
                                                                                name);
                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String,
                bool>("setResourceLocked",
                      [&statController](String const& name, bool locked) {
                          return status_controller_callbacks::set_resource_locked(statController,
                                                                                  name, locked);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String>("resetResource",
                              [&statController](String const& name) {
                                  return status_controller_callbacks::reset_resource(statController,
                                                                                     name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void>("resetAllResources",
                      [&statController]() {
                          return status_controller_callbacks::reset_all_resources(statController);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<float>,
                      String>("resourceMax",
                              [&statController](String const& name) {
                                  return status_controller_callbacks::resource_max(statController,
                                                                                   name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<float>,
                String>("resourcePercentage",
                        [&statController](String const& name) {
                            return status_controller_callbacks::resource_percentage(statController,
                                                                                    name);
                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String, float>("setResourcePercentage",
                                            [&statController](String const& name, float value) {
                                                return status_controller_callbacks::
                                                    set_resource_percentage(statController, name,
                                                                            value);
                                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String, float>("modifyResourcePercentage",
                                            [&statController](String const& name, float value) {
                                                return status_controller_callbacks::
                                                    modify_resource_percentage(statController, name,
                                                                               value);
                                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      JsonArray, String>("getPersistentEffects",
                                         [&statController](String const& group) {
                                             return statController.persistent_effects_json(group);
                                         });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String,
                Json>("addPersistentEffect",
                      [&statController](String const& group, Json const& effect) {
                          return status_controller_callbacks::add_persistent_effect(statController,
                                                                                    group, effect);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, JsonArray>("addPersistentEffects",
                                               [&statController](String const& group,
                                                                 JsonArray const& effects) {
                                                   return status_controller_callbacks::
                                                       add_persistent_effects(statController, group,
                                                                              effects);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, JsonArray>("setPersistentEffects",
                                               [&statController](String const& group,
                                                                 JsonArray const& effects) {
                                                   return status_controller_callbacks::
                                                       set_persistent_effects(statController, group,
                                                                              effects);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String>("clearPersistentEffects",
                                    [&statController](String const& group) {
                                        return status_controller_callbacks::
                                            clear_persistent_effects(statController, group);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void>("clearAllPersistentEffects",
                            [&statController]() {
                                return status_controller_callbacks::clear_all_persistent_effects(
                                    statController);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, std::optional<float>,
                      std::optional<EntityId>>("addEphemeralEffect",
                                               [&statController](String effect,
                                                                 std::optional<float> duration,
                                                                 std::optional<EntityId> source) {
                                                   return status_controller_callbacks::
                                                       add_ephemeral_effect(statController,
                                                                            std::move(effect),
                                                                            duration, source);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, JsonArray,
                      std::optional<EntityId>>("addEphemeralEffects",
                                               [&statController](JsonArray const& effects,
                                                                 std::optional<EntityId> source) {
                                                   return status_controller_callbacks::
                                                       add_ephemeral_effects(statController,
                                                                             effects, source);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String>("removeEphemeralEffect",
                                    [&statController](String const& effect) {
                                        return status_controller_callbacks::
                                            remove_ephemeral_effect(statController, effect);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void>("clearEphemeralEffects",
                            [&statController]() {
                                return status_controller_callbacks::clear_ephemeral_effects(
                                    statController);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTupleReturn<List<Json>, std::uint64_t>,
                      std::optional<std::uint64_t>>("damageTakenSince",
                                                    [&controller = statController](
                                                        std::optional<std::uint64_t> since) {
                                                        return controller
                                                            .damage_taken_since(since.value_or(0))
                                                            .transform(status_controller_callbacks::
                                                                           history_tuple);
                                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTupleReturn<List<Json>, std::uint64_t>,
                      std::optional<std::uint64_t>>("inflictedHitsSince",
                                                    [&controller = statController](
                                                        std::optional<std::uint64_t> since) {
                                                        return controller
                                                            .inflicted_hits_since(since.value_or(0))
                                                            .transform(status_controller_callbacks::
                                                                           history_tuple);
                                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaTupleReturn<List<Json>, std::uint64_t>,
                std::optional<std::uint64_t>>("inflictedDamageSince",
                                              [&controller = statController](
                                                  std::optional<std::uint64_t> since) {
                                                  return controller
                                                      .inflicted_damage_since(since.value_or(0))
                                                      .transform(status_controller_callbacks::
                                                                     history_tuple);
                                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      List<JsonArray>>("activeUniqueStatusEffectSummary",
                                       [&statController]() {
                                           return status_controller_callbacks::
                                               active_unique_status_effect_summary(statController);
                                       });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, String>("uniqueStatusEffectActive",
                                    [&statController](String const& name) {
                                        return status_controller_callbacks::
                                            unique_status_effect_active(statController, name);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      Directives>("primaryDirectives",
                                  [&statController]() -> Directives const& {
                                      return statController.primary_directives();
                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setPrimaryDirectives",
                                        [&statController](std::optional<String> const& directives) {
                                            statController.set_primary_directives(
                                                directives.value_or(String{}));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<
                void, DamageRequest>("applySelfDamageRequest",
                                     [&controller = statController](DamageRequest const& request) {
                                         return controller.apply_self_damage_request(request);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

Json lua_bindings::status_controller_callbacks::status_property(StatusController& statController,
                                                                String const& arg1,
                                                                Json const& arg2) {
    return statController.status_property(arg1, arg2);
}

void lua_bindings::status_controller_callbacks::set_status_property(
    StatusController& statController, String const& arg1, Json const& arg2) {
    statController.set_status_property(arg1, arg2);
}

float lua_bindings::status_controller_callbacks::stat(StatusController& statController,
                                                      String const& arg1) {
    return statController.stat(arg1);
}

bool lua_bindings::status_controller_callbacks::stat_positive(StatusController& statController,
                                                              String const& arg1) {
    return statController.stat_positive(arg1);
}

StringList
lua_bindings::status_controller_callbacks::resource_names(StatusController& statController) {
    return statController.resource_names();
}

bool lua_bindings::status_controller_callbacks::is_resource(StatusController& statController,
                                                            String const& arg1) {
    return statController.is_resource(arg1);
}

float lua_bindings::status_controller_callbacks::resource(StatusController& statController,
                                                          String const& arg1) {
    return statController.resource(arg1);
}

bool lua_bindings::status_controller_callbacks::resource_positive(StatusController& statController,
                                                                  String const& arg1) {
    return statController.resource_positive(arg1);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::set_resource(StatusController& statController,
                                                        String const& arg1, float arg2) {
    return statController.set_resource(arg1, arg2);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::modify_resource(StatusController& statController,
                                                           String const& arg1, float arg2) {
    return statController.modify_resource(arg1, arg2);
}

float lua_bindings::status_controller_callbacks::give_resource(StatusController& statController,
                                                               String const& resourceName,
                                                               float amount) {
    return statController.give_resource(resourceName, amount);
}

std::expected<bool, StarException>
lua_bindings::status_controller_callbacks::consume_resource(StatusController& statController,
                                                            String const& arg1, float arg2) {
    return statController.consume_resource(arg1, arg2);
}

std::expected<bool, StarException>
lua_bindings::status_controller_callbacks::over_consume_resource(StatusController& statController,
                                                                 String const& arg1, float arg2) {
    return statController.over_consume_resource(arg1, arg2);
}

std::expected<bool, StarException>
lua_bindings::status_controller_callbacks::resource_locked(StatusController& statController,
                                                           String const& arg1) {
    return statController.resource_locked(arg1);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::set_resource_locked(StatusController& statController,
                                                               String const& arg1, bool arg2) {
    return statController.set_resource_locked(arg1, arg2);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::reset_resource(StatusController& statController,
                                                          String const& arg1) {
    return statController.reset_resource(arg1);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::reset_all_resources(StatusController& statController) {
    return statController.reset_all_resources();
}

std::expected<std::optional<float>, StarException>
lua_bindings::status_controller_callbacks::resource_max(StatusController& statController,
                                                        String const& arg1) {
    return statController.resource_max(arg1);
}

std::expected<std::optional<float>, StarException>
lua_bindings::status_controller_callbacks::resource_percentage(StatusController& statController,
                                                               String const& arg1) {
    return statController.resource_percentage(arg1);
}

std::expected<float, StarException>
lua_bindings::status_controller_callbacks::set_resource_percentage(StatusController& statController,
                                                                   String const& arg1, float arg2) {
    return statController.set_resource_percentage(arg1, arg2);
}

std::expected<float, StarException>
lua_bindings::status_controller_callbacks::modify_resource_percentage(
    StatusController& statController, String const& arg1, float arg2) {
    return statController.modify_resource_percentage(arg1, arg2);
}

namespace {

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

std::expected<void, StarException> lua_bindings::status_controller_callbacks::add_persistent_effect(
    StatusController& statController, String const& category, Json const& json) {
    auto effect = json_to_persistent_status_effect(json);
    if (!effect)
        return std::unexpected(std::move(effect.error()));
    return statController.add_persistent_effect(category, *effect);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::add_persistent_effects(StatusController& statController,
                                                                  String const& category,
                                                                  JsonArray const& input) {
    auto effects = decode_status_effects(input, json_to_persistent_status_effect);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    return statController.add_persistent_effects(category, *effects);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::set_persistent_effects(StatusController& statController,
                                                                  String const& category,
                                                                  JsonArray const& input) {
    auto effects = decode_status_effects(input, json_to_persistent_status_effect);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    return statController.set_persistent_effects(category, *effects);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::clear_persistent_effects(
    StatusController& statController, String const& arg1) {
    return statController.clear_persistent_effects(arg1);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::clear_all_persistent_effects(
    StatusController& statController) {
    return statController.clear_all_persistent_effects();
}

std::expected<void, StarException> lua_bindings::status_controller_callbacks::add_ephemeral_effect(
    StatusController& statController, String uniqueEffect, std::optional<float> duration,
    std::optional<EntityId> sourceEntityId) {
    return statController.add_ephemeral_effect(EphemeralStatusEffect{.uniqueEffect =
                                                                         std::move(uniqueEffect),
                                                                     .duration = duration},
                                               sourceEntityId);
}

std::expected<void, StarException> lua_bindings::status_controller_callbacks::add_ephemeral_effects(
    StatusController& statController, JsonArray const& input,
    std::optional<EntityId> sourceEntityId) {
    auto effects = decode_status_effects(input, json_to_ephemeral_status_effect);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    return statController.add_ephemeral_effects(*effects, sourceEntityId);
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::remove_ephemeral_effect(StatusController& statController,
                                                                   String const& arg1) {
    auto removed = statController.remove_ephemeral_effect(UniqueStatusEffect{arg1});
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    return {};
}

std::expected<void, StarException>
lua_bindings::status_controller_callbacks::clear_ephemeral_effects(
    StatusController& statController) {
    return statController.clear_ephemeral_effects();
}

List<JsonArray> lua_bindings::status_controller_callbacks::active_unique_status_effect_summary(
    StatusController& statController) {
    auto summary = statController.active_unique_status_effect_summary();
    return summary.transformed([](std::pair<UniqueStatusEffect, std::optional<float>> effect) {
        JsonArray effectJson = {effect.first};
        if (effect.second)
            effectJson.push_back(*effect.second);
        return effectJson;
    });
}

bool lua_bindings::status_controller_callbacks::unique_status_effect_active(
    StatusController& statController, String const& effectName) {
    return statController.unique_status_effect_active(effectName);
}

}  // namespace Star
