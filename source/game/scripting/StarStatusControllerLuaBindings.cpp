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

namespace Star::lua_bindings::StatusControllerCallbacks {
Json status_property(StatusController& stat_controller, String const& arg1, Json const& arg2);
void set_status_property(StatusController& stat_controller, String const& arg1, Json const& arg2);
float stat(StatusController& stat_controller, String const& arg1);
bool stat_positive(StatusController& stat_controller, String const& arg1);
StringList resource_names(StatusController& stat_controller);
bool is_resource(StatusController& stat_controller, String const& arg1);
float resource(StatusController& stat_controller, String const& arg1);
bool resource_positive(StatusController& stat_controller, String const& arg1);
[[nodiscard]] std::expected<void, StarException> set_resource(StatusController& stat_controller,
                                                              String const& arg1, float arg2);
[[nodiscard]] std::expected<void, StarException> modify_resource(StatusController& stat_controller,
                                                                 String const& arg1, float arg2);
float give_resource(StatusController& stat_controller, String const& resource_name, float amount);
[[nodiscard]] std::expected<bool, StarException> consume_resource(StatusController& stat_controller,
                                                                  String const& arg1, float arg2);
[[nodiscard]] std::expected<bool, StarException>
over_consume_resource(StatusController& stat_controller, String const& arg1, float arg2);
[[nodiscard]] std::expected<bool, StarException> resource_locked(StatusController& stat_controller,
                                                                 String const& arg1);
[[nodiscard]] std::expected<void, StarException>
set_resource_locked(StatusController& stat_controller, String const& arg1, bool arg2);
[[nodiscard]] std::expected<void, StarException> reset_resource(StatusController& stat_controller,
                                                                String const& arg1);
[[nodiscard]] std::expected<void, StarException>
reset_all_resources(StatusController& stat_controller);
[[nodiscard]] std::expected<std::optional<float>, StarException>
resource_max(StatusController& stat_controller, String const& arg1);
[[nodiscard]] std::expected<std::optional<float>, StarException>
resource_percentage(StatusController& stat_controller, String const& arg1);
[[nodiscard]] std::expected<float, StarException>
set_resource_percentage(StatusController& stat_controller, String const& arg1, float arg2);
[[nodiscard]] std::expected<float, StarException>
modify_resource_percentage(StatusController& stat_controller, String const& arg1, float arg2);
[[nodiscard]] std::expected<void, StarException>
add_persistent_effect(StatusController& stat_controller, String const& category, Json const& json);
[[nodiscard]] std::expected<void, StarException>
add_persistent_effects(StatusController& stat_controller, String const& category,
                       JsonArray const& input);
[[nodiscard]] std::expected<void, StarException>
set_persistent_effects(StatusController& stat_controller, String const& category,
                       JsonArray const& input);
[[nodiscard]] std::expected<void, StarException>
clear_persistent_effects(StatusController& stat_controller, String const& arg1);
[[nodiscard]] std::expected<void, StarException>
clear_all_persistent_effects(StatusController& stat_controller);
[[nodiscard]] std::expected<void, StarException>
add_ephemeral_effect(StatusController& stat_controller, String unique_effect,
                     std::optional<float> duration, std::optional<EntityId> source_entity_id);
[[nodiscard]] std::expected<void, StarException>
add_ephemeral_effects(StatusController& stat_controller, JsonArray const& input,
                      std::optional<EntityId> source_entity_id);
[[nodiscard]] std::expected<void, StarException>
remove_ephemeral_effect(StatusController& stat_controller, String const& arg1);
[[nodiscard]] std::expected<void, StarException>
clear_ephemeral_effects(StatusController& stat_controller);
static LuaTupleReturn<List<Json>, std::uint64_t>
history_tuple(StatusController::DamageHistory&& history) {
    return lua_tuple_return(std::move(history.first), history.second);
}
List<JsonArray> active_unique_status_effect_summary(StatusController& stat_controller);
bool unique_status_effect_active(StatusController& stat_controller, String const& effect_name);
}  // namespace Star::lua_bindings::StatusControllerCallbacks

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_status_controller_callbacks(StatusController& stat_controller) {
    LuaCallbacks callbacks;

    if (auto result = callbacks.register_callback_with_signature<
                      Json, String,
                      Json>("statusProperty",
                            [&stat_controller](String const& name, Json const& def) {
                                return StatusControllerCallbacks::status_property(stat_controller,
                                                                                  name, def);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String,
                Json>("setStatusProperty",
                      [&stat_controller](String const& name, Json const& value) {
                          return StatusControllerCallbacks::set_status_property(stat_controller,
                                                                                name, value);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String>("stat",
                                     [&stat_controller](String const& name) {
                                         return StatusControllerCallbacks::stat(stat_controller,
                                                                                name);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String>("statPositive",
                              [&stat_controller](String const& name) {
                                  return StatusControllerCallbacks::stat_positive(stat_controller,
                                                                                  name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                StringList>("resourceNames",
                            [&stat_controller]() {
                                return StatusControllerCallbacks::resource_names(stat_controller);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String>("isResource",
                              [&stat_controller](String const& name) {
                                  return StatusControllerCallbacks::is_resource(stat_controller,
                                                                                name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String>("resource",
                                     [&stat_controller](String const& name) {
                                         return StatusControllerCallbacks::resource(stat_controller,
                                                                                    name);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool,
                String>("resourcePositive",
                        [&stat_controller](String const& name) {
                            return StatusControllerCallbacks::resource_positive(stat_controller,
                                                                                name);
                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String,
                      float>("setResource",
                             [&stat_controller](String const& name, float value) {
                                 return StatusControllerCallbacks::set_resource(stat_controller,
                                                                                name, value);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String,
                      float>("modifyResource",
                             [&stat_controller](String const& name, float value) {
                                 return StatusControllerCallbacks::modify_resource(stat_controller,
                                                                                   name, value);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String,
                      float>("giveResource",
                             [&stat_controller](String const& name, float amount) {
                                 return StatusControllerCallbacks::give_resource(stat_controller,
                                                                                 name, amount);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, String,
                      float>("consumeResource",
                             [&stat_controller](String const& name, float amount) {
                                 return StatusControllerCallbacks::consume_resource(stat_controller,
                                                                                    name, amount);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String,
                float>("overConsumeResource",
                       [&stat_controller](String const& name, float amount) {
                           return StatusControllerCallbacks::over_consume_resource(stat_controller,
                                                                                   name, amount);
                       });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String>("resourceLocked",
                              [&stat_controller](String const& name) {
                                  return StatusControllerCallbacks::resource_locked(stat_controller,
                                                                                    name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String,
                bool>("setResourceLocked",
                      [&stat_controller](String const& name, bool locked) {
                          return StatusControllerCallbacks::set_resource_locked(stat_controller,
                                                                                name, locked);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String>("resetResource",
                              [&stat_controller](String const& name) {
                                  return StatusControllerCallbacks::reset_resource(stat_controller,
                                                                                   name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void>("resetAllResources",
                      [&stat_controller]() {
                          return StatusControllerCallbacks::reset_all_resources(stat_controller);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<float>,
                      String>("resourceMax",
                              [&stat_controller](String const& name) {
                                  return StatusControllerCallbacks::resource_max(stat_controller,
                                                                                 name);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<float>,
                String>("resourcePercentage",
                        [&stat_controller](String const& name) {
                            return StatusControllerCallbacks::resource_percentage(stat_controller,
                                                                                  name);
                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String, float>("setResourcePercentage",
                                            [&stat_controller](String const& name, float value) {
                                                return StatusControllerCallbacks::
                                                    set_resource_percentage(stat_controller, name,
                                                                            value);
                                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String, float>("modifyResourcePercentage",
                                            [&stat_controller](String const& name, float value) {
                                                return StatusControllerCallbacks::
                                                    modify_resource_percentage(stat_controller,
                                                                               name, value);
                                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      JsonArray, String>("getPersistentEffects",
                                         [&stat_controller](String const& group) {
                                             return stat_controller.persistent_effects_json(group);
                                         });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String,
                Json>("addPersistentEffect",
                      [&stat_controller](String const& group, Json const& effect) {
                          return StatusControllerCallbacks::add_persistent_effect(stat_controller,
                                                                                  group, effect);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, JsonArray>("addPersistentEffects",
                                               [&stat_controller](String const& group,
                                                                  JsonArray const& effects) {
                                                   return StatusControllerCallbacks::
                                                       add_persistent_effects(stat_controller,
                                                                              group, effects);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, JsonArray>("setPersistentEffects",
                                               [&stat_controller](String const& group,
                                                                  JsonArray const& effects) {
                                                   return StatusControllerCallbacks::
                                                       set_persistent_effects(stat_controller,
                                                                              group, effects);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String>("clearPersistentEffects",
                                    [&stat_controller](String const& group) {
                                        return StatusControllerCallbacks::
                                            clear_persistent_effects(stat_controller, group);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void>("clearAllPersistentEffects",
                            [&stat_controller]() {
                                return StatusControllerCallbacks::clear_all_persistent_effects(
                                    stat_controller);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, std::optional<float>,
                      std::optional<EntityId>>("addEphemeralEffect",
                                               [&stat_controller](String effect,
                                                                  std::optional<float> duration,
                                                                  std::optional<EntityId> source) {
                                                   return StatusControllerCallbacks::
                                                       add_ephemeral_effect(stat_controller,
                                                                            std::move(effect),
                                                                            duration, source);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, JsonArray,
                      std::optional<EntityId>>("addEphemeralEffects",
                                               [&stat_controller](JsonArray const& effects,
                                                                  std::optional<EntityId> source) {
                                                   return StatusControllerCallbacks::
                                                       add_ephemeral_effects(stat_controller,
                                                                             effects, source);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String>("removeEphemeralEffect",
                                    [&stat_controller](String const& effect) {
                                        return StatusControllerCallbacks::
                                            remove_ephemeral_effect(stat_controller, effect);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void>("clearEphemeralEffects",
                            [&stat_controller]() {
                                return StatusControllerCallbacks::clear_ephemeral_effects(
                                    stat_controller);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaTupleReturn<List<Json>, std::uint64_t>,
                std::optional<std::uint64_t>>("damageTakenSince",
                                              [&controller = stat_controller](
                                                  std::optional<std::uint64_t> since) {
                                                  return controller
                                                      .damage_taken_since(since.value_or(0))
                                                      .transform(
                                                          StatusControllerCallbacks::history_tuple);
                                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaTupleReturn<List<Json>, std::uint64_t>,
                std::optional<std::uint64_t>>("inflictedHitsSince",
                                              [&controller = stat_controller](
                                                  std::optional<std::uint64_t> since) {
                                                  return controller
                                                      .inflicted_hits_since(since.value_or(0))
                                                      .transform(
                                                          StatusControllerCallbacks::history_tuple);
                                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaTupleReturn<List<Json>, std::uint64_t>,
                std::optional<std::uint64_t>>("inflictedDamageSince",
                                              [&controller = stat_controller](
                                                  std::optional<std::uint64_t> since) {
                                                  return controller
                                                      .inflicted_damage_since(since.value_or(0))
                                                      .transform(
                                                          StatusControllerCallbacks::history_tuple);
                                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      List<JsonArray>>("activeUniqueStatusEffectSummary",
                                       [&stat_controller]() {
                                           return StatusControllerCallbacks::
                                               active_unique_status_effect_summary(stat_controller);
                                       });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, String>("uniqueStatusEffectActive",
                                    [&stat_controller](String const& name) {
                                        return StatusControllerCallbacks::
                                            unique_status_effect_active(stat_controller, name);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      Directives>("primaryDirectives",
                                  [&stat_controller]() -> Directives const& {
                                      return stat_controller.primary_directives();
                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setPrimaryDirectives",
                                                  [&stat_controller](
                                                      std::optional<String> const& directives) {
                                                      stat_controller.set_primary_directives(
                                                          directives.value_or(String{}));
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<
                void, DamageRequest>("applySelfDamageRequest",
                                     [&controller = stat_controller](DamageRequest const& request) {
                                         return controller.apply_self_damage_request(request);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

Json lua_bindings::StatusControllerCallbacks::status_property(StatusController& stat_controller,
                                                              String const& arg1,
                                                              Json const& arg2) {
    return stat_controller.status_property(arg1, arg2);
}

void lua_bindings::StatusControllerCallbacks::set_status_property(StatusController& stat_controller,
                                                                  String const& arg1,
                                                                  Json const& arg2) {
    stat_controller.set_status_property(arg1, arg2);
}

float lua_bindings::StatusControllerCallbacks::stat(StatusController& stat_controller,
                                                    String const& arg1) {
    return stat_controller.stat(arg1);
}

bool lua_bindings::StatusControllerCallbacks::stat_positive(StatusController& stat_controller,
                                                            String const& arg1) {
    return stat_controller.stat_positive(arg1);
}

StringList
lua_bindings::StatusControllerCallbacks::resource_names(StatusController& stat_controller) {
    return stat_controller.resource_names();
}

bool lua_bindings::StatusControllerCallbacks::is_resource(StatusController& stat_controller,
                                                          String const& arg1) {
    return stat_controller.is_resource(arg1);
}

float lua_bindings::StatusControllerCallbacks::resource(StatusController& stat_controller,
                                                        String const& arg1) {
    return stat_controller.resource(arg1);
}

bool lua_bindings::StatusControllerCallbacks::resource_positive(StatusController& stat_controller,
                                                                String const& arg1) {
    return stat_controller.resource_positive(arg1);
}

std::expected<void, StarException>
lua_bindings::StatusControllerCallbacks::set_resource(StatusController& stat_controller,
                                                      String const& arg1, float arg2) {
    return stat_controller.set_resource(arg1, arg2);
}

std::expected<void, StarException>
lua_bindings::StatusControllerCallbacks::modify_resource(StatusController& stat_controller,
                                                         String const& arg1, float arg2) {
    return stat_controller.modify_resource(arg1, arg2);
}

float lua_bindings::StatusControllerCallbacks::give_resource(StatusController& stat_controller,
                                                             String const& resource_name,
                                                             float amount) {
    return stat_controller.give_resource(resource_name, amount);
}

std::expected<bool, StarException>
lua_bindings::StatusControllerCallbacks::consume_resource(StatusController& stat_controller,
                                                          String const& arg1, float arg2) {
    return stat_controller.consume_resource(arg1, arg2);
}

std::expected<bool, StarException>
lua_bindings::StatusControllerCallbacks::over_consume_resource(StatusController& stat_controller,
                                                               String const& arg1, float arg2) {
    return stat_controller.over_consume_resource(arg1, arg2);
}

std::expected<bool, StarException>
lua_bindings::StatusControllerCallbacks::resource_locked(StatusController& stat_controller,
                                                         String const& arg1) {
    return stat_controller.resource_locked(arg1);
}

std::expected<void, StarException>
lua_bindings::StatusControllerCallbacks::set_resource_locked(StatusController& stat_controller,
                                                             String const& arg1, bool arg2) {
    return stat_controller.set_resource_locked(arg1, arg2);
}

std::expected<void, StarException>
lua_bindings::StatusControllerCallbacks::reset_resource(StatusController& stat_controller,
                                                        String const& arg1) {
    return stat_controller.reset_resource(arg1);
}

std::expected<void, StarException>
lua_bindings::StatusControllerCallbacks::reset_all_resources(StatusController& stat_controller) {
    return stat_controller.reset_all_resources();
}

std::expected<std::optional<float>, StarException>
lua_bindings::StatusControllerCallbacks::resource_max(StatusController& stat_controller,
                                                      String const& arg1) {
    return stat_controller.resource_max(arg1);
}

std::expected<std::optional<float>, StarException>
lua_bindings::StatusControllerCallbacks::resource_percentage(StatusController& stat_controller,
                                                             String const& arg1) {
    return stat_controller.resource_percentage(arg1);
}

std::expected<float, StarException>
lua_bindings::StatusControllerCallbacks::set_resource_percentage(StatusController& stat_controller,
                                                                 String const& arg1, float arg2) {
    return stat_controller.set_resource_percentage(arg1, arg2);
}

std::expected<float, StarException>
lua_bindings::StatusControllerCallbacks::modify_resource_percentage(
    StatusController& stat_controller, String const& arg1, float arg2) {
    return stat_controller.modify_resource_percentage(arg1, arg2);
}

namespace {

template <typename effect_type>
requires(std::same_as<effect_type, PersistentStatusEffect> ||
         std::same_as<effect_type, EphemeralStatusEffect>)
std::expected<List<effect_type>, StarException>
decode_status_effects(JsonArray const& input,
                      std::expected<effect_type, StarException> (&decode)(Json const&)) {
    List<effect_type> effects;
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

std::expected<void, StarException> lua_bindings::StatusControllerCallbacks::add_persistent_effect(
    StatusController& stat_controller, String const& category, Json const& json) {
    auto effect = json_to_persistent_status_effect(json);
    if (!effect)
        return std::unexpected(std::move(effect.error()));
    return stat_controller.add_persistent_effect(category, *effect);
}

std::expected<void, StarException> lua_bindings::StatusControllerCallbacks::add_persistent_effects(
    StatusController& stat_controller, String const& category, JsonArray const& input) {
    auto effects = decode_status_effects(input, json_to_persistent_status_effect);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    return stat_controller.add_persistent_effects(category, *effects);
}

std::expected<void, StarException> lua_bindings::StatusControllerCallbacks::set_persistent_effects(
    StatusController& stat_controller, String const& category, JsonArray const& input) {
    auto effects = decode_status_effects(input, json_to_persistent_status_effect);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    return stat_controller.set_persistent_effects(category, *effects);
}

std::expected<void, StarException>
lua_bindings::StatusControllerCallbacks::clear_persistent_effects(StatusController& stat_controller,
                                                                  String const& arg1) {
    return stat_controller.clear_persistent_effects(arg1);
}

std::expected<void, StarException>
lua_bindings::StatusControllerCallbacks::clear_all_persistent_effects(
    StatusController& stat_controller) {
    return stat_controller.clear_all_persistent_effects();
}

std::expected<void, StarException> lua_bindings::StatusControllerCallbacks::add_ephemeral_effect(
    StatusController& stat_controller, String unique_effect, std::optional<float> duration,
    std::optional<EntityId> source_entity_id) {
    return stat_controller.add_ephemeral_effect(EphemeralStatusEffect{.unique_effect =
                                                                          std::move(unique_effect),
                                                                      .duration = duration},
                                                source_entity_id);
}

std::expected<void, StarException> lua_bindings::StatusControllerCallbacks::add_ephemeral_effects(
    StatusController& stat_controller, JsonArray const& input,
    std::optional<EntityId> source_entity_id) {
    auto effects = decode_status_effects(input, json_to_ephemeral_status_effect);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    return stat_controller.add_ephemeral_effects(*effects, source_entity_id);
}

std::expected<void, StarException>
lua_bindings::StatusControllerCallbacks::remove_ephemeral_effect(StatusController& stat_controller,
                                                                 String const& arg1) {
    auto removed = stat_controller.remove_ephemeral_effect(UniqueStatusEffect{arg1});
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    return {};
}

std::expected<void, StarException> lua_bindings::StatusControllerCallbacks::clear_ephemeral_effects(
    StatusController& stat_controller) {
    return stat_controller.clear_ephemeral_effects();
}

List<JsonArray> lua_bindings::StatusControllerCallbacks::active_unique_status_effect_summary(
    StatusController& stat_controller) {
    auto summary = stat_controller.active_unique_status_effect_summary();
    return summary.transformed([](std::pair<UniqueStatusEffect, std::optional<float>> effect) {
        JsonArray effect_json = {effect.first};
        if (effect.second)
            effect_json.push_back(*effect.second);
        return effect_json;
    });
}

bool lua_bindings::StatusControllerCallbacks::unique_status_effect_active(
    StatusController& stat_controller, String const& effect_name) {
    return stat_controller.unique_status_effect_active(effect_name);
}

}  // namespace Star
