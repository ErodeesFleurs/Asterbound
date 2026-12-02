import star.format;
import star.game_timers;
import star.actor_movement_controller;
import star.json;
import star.json_extra;
import star.id_map;
import star.data_stream_extra;
import star.poly;
import star.casting;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.rpc_promise;
import star.observer_stream;
import star.interpolation;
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
import star.audio;
import star.map;
import star.set;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.output_proxy;
import star.listener;
import std;
import star.optional;
import star.lua;

import star.lua_components;
import star.lua_actor_movement_component;
import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.networked_animator;
import star.entity_rendering_types;
import star.stat_collection;
import star.status_effect_database;
import star.status_controller;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.lua_game_converters;
import star.damage_types;
import star.world_geometry;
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
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.status_effect_entity;

import star.liquids_database;
import star.networked_animator_lua_bindings;
import star.entity_lua_bindings;
import star.config_lua_bindings;
import star.status_controller_lua_bindings;

import star.net_element;
import star.net_element_containers;

import star.net_compatibility;
import star.algorithm;
namespace Star {

std::expected<void, StarException> StatusPropertyMap::net_store(DataStream& ds,
                                                                NetCompatibilityRules rules) const {
    if (rules.version() > 1)
        return NetElementHashMap<String, Json>::net_store(ds, rules);
    auto result = ds << base_map();
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> StatusPropertyMap::net_load(DataStream& ds,
                                                               NetCompatibilityRules rules) {
    if (rules.version() > 1)
        return NetElementHashMap<String, Json>::net_load(ds, rules);
    auto properties = ds.read<JsonObject>();
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    reset(std::move(*properties));
    return {};
}

std::expected<bool, StarException>
StatusPropertyMap::write_net_delta(DataStream& ds, std::uint64_t from_version,
                                   NetCompatibilityRules rules) const {
    if (rules.version() > 1)
        return NetElementHashMap<String, Json>::write_net_delta(ds, from_version, rules);
    if (!should_write_delta(from_version, rules))
        return false;
    auto result = net_store(ds, rules);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return true;
}

std::expected<void, StarException> StatusPropertyMap::read_net_delta(DataStream& ds,
                                                                     float interpolation_time,
                                                                     NetCompatibilityRules rules) {
    if (rules.version() > 1)
        return NetElementHashMap<String, Json>::read_net_delta(ds, interpolation_time, rules);
    return net_load(ds, rules);
}

StatusController::StatusController(ConstructionKey, Root& root)
    : m_root(root),
      m_unique_effect_metadata([] { return UniqueEffectMetadata::create(); }),
      m_effect_animators([&root] { return EffectAnimator::create(root); }),
      m_primary_script(root),
      m_primary_animator_id(EffectAnimatorGroup::NULL_ELEMENT_ID) {}

std::expected<std::shared_ptr<StatusController>, StarException>
StatusController::create(Root& root, Json const& config) {
    auto controller = std::make_shared<StatusController>(ConstructionKey{}, root);
    if (auto result = controller->configure(config); !result)
        return std::unexpected(std::move(result.error()));
    return controller;
}

std::expected<void, StarException> StatusController::configure(Json const& config) {
    auto stats = StatCollection::create(config);
    if (!stats)
        return std::unexpected(std::move(stats.error()));
    m_stat_collection = std::move(*stats);
    auto properties = config.get_object("statusProperties", {});
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    m_status_properties.reset(std::move(*properties));
    auto minimum_liquid_status_effect_percentage =
        config.get_float("minimumLiquidStatusEffectPercentage");
    if (!minimum_liquid_status_effect_percentage)
        return std::unexpected(std::move(minimum_liquid_status_effect_percentage.error()));
    m_minimum_liquid_status_effect_percentage = *minimum_liquid_status_effect_percentage;
    auto applies_environment_status_effects = config.get_bool("appliesEnvironmentStatusEffects");
    if (!applies_environment_status_effects)
        return std::unexpected(std::move(applies_environment_status_effects.error()));
    m_applies_environment_status_effects = *applies_environment_status_effects;
    auto applies_weather_status_effects = config.get_bool("appliesWeatherStatusEffects");
    if (!applies_weather_status_effects)
        return std::unexpected(std::move(applies_weather_status_effects.error()));
    m_applies_weather_status_effects = *applies_weather_status_effects;
    auto timer = config.get_float("environmentStatusEffectUpdateTimer", 0.15f);
    if (!timer)
        return std::unexpected(std::move(timer.error()));
    m_environment_status_effect_update_timer = GameTimer(*timer);
    auto animation = config.opt_string("primaryAnimationConfig");
    if (!animation)
        return std::unexpected(std::move(animation.error()));
    m_primary_animation_config = std::move(*animation);
    auto scripts_json = config.get("primaryScriptSources", JsonArray());
    if (!scripts_json)
        return std::unexpected(std::move(scripts_json.error()));
    auto scripts = json_to_string_list(*scripts_json);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    if (auto result = m_primary_script.set_scripts(std::move(*scripts)); !result)
        return std::unexpected(std::move(result.error()));
    auto delta = config.get_uint("primaryScriptDelta", 1);
    if (!delta)
        return std::unexpected(std::move(delta.error()));
    m_primary_script.set_update_delta(*delta);
    auto keep_steps = config.get_uint("keepDamageNotificationSteps", 120);
    if (!keep_steps)
        return std::unexpected(std::move(keep_steps.error()));
    m_recent_hits_given.set_history_limit(*keep_steps);
    m_recent_damage_given.set_history_limit(*keep_steps);
    m_recent_damage_taken.set_history_limit(*keep_steps);
    if (auto result = m_net_group.add_net_element(*m_stat_collection); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = m_net_group.add_net_element(m_status_properties); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = m_net_group.add_net_element(m_parent_directives); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = m_net_group.add_net_element(m_unique_effect_metadata); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = m_net_group.add_net_element(m_effect_animators); !result)
        return std::unexpected(std::move(result.error()));
    m_tool_usage_suppressed.set_compatibility_version(12);
    if (auto result = m_net_group.add_net_element(m_tool_usage_suppressed); !result)
        return std::unexpected(std::move(result.error()));
    if (m_primary_animation_config) {
        auto animator = EffectAnimator::create(m_root, m_primary_animation_config);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        auto id = m_effect_animators.add_net_element(std::move(*animator));
        if (!id)
            return std::unexpected(std::move(id.error()));
        m_primary_animator_id = *id;
    }
    return {};
}

std::expected<Json, StarException> StatusController::disk_store() const {
    JsonObject resource_values;
    JsonObject resources_locked;
    m_stat_collection->for_each_resource([&](String const& name, float value, bool locked) {
        resource_values[name] = value;
        resources_locked[name] = locked;
    });

    JsonObject persistent_effect_categories;
    for (auto const& [name, category] : m_persistent_effects) {
        auto effects = encode_persistent_effects(category);
        if (!effects)
            return std::unexpected(std::move(effects.error()));
        persistent_effect_categories[name] = std::move(*effects);
    }

    JsonArray ephemeral_effects;
    for (auto const& [name, instance] : m_unique_effects) {
        // Only remaining duration is saved; the effect appears full on reload.
        if (auto duration = instance->metadata->duration)
            ephemeral_effects.emplace_back(JsonObject{{"effect", name}, {"duration", *duration}});
    }

    return JsonObject{
        {"statusProperties", m_status_properties.base_map()},
        {"persistentEffectCategories", std::move(persistent_effect_categories)},
        {"ephemeralEffects", std::move(ephemeral_effects)},
        {"resourceValues", std::move(resource_values)},
        {"resourcesLocked", std::move(resources_locked)},
    };
}

std::expected<void, StarException> StatusController::disk_load(Json const& store) {
    auto properties = store.get_object("statusProperties");
    if (!properties)
        return std::unexpected(std::move(properties.error()));

    // Keep the source objects alive through application so their keys need not be copied.
    auto categories = store.opt("persistentEffectCategories");
    if (!categories)
        return std::unexpected(std::move(categories.error()));
    List<std::pair<std::reference_wrapper<String const>, List<PersistentStatusEffect>>>
        persistent_effects;
    if (*categories) {
        auto entries = (*categories)->object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        persistent_effects.reserve(entries->get().size());
        for (auto const& [name, values] : entries->get()) {
            auto effects =
                json_to_list<PersistentStatusEffect>(values, json_to_persistent_status_effect);
            if (!effects)
                return std::unexpected(std::move(effects.error()));
            persistent_effects.emplace_back(std::cref(name), std::move(*effects));
        }
    }

    auto ephemeral = store.get("ephemeralEffects");
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    auto ephemeral_effects =
        json_to_list<EphemeralStatusEffect>(*ephemeral, json_to_ephemeral_status_effect);
    if (!ephemeral_effects)
        return std::unexpected(std::move(ephemeral_effects.error()));

    auto values = store.opt("resourceValues");
    if (!values)
        return std::unexpected(std::move(values.error()));
    List<std::pair<std::reference_wrapper<String const>, float>> resource_values;
    if (*values) {
        auto entries = (*values)->object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, value] : entries->get()) {
            if (!is_resource(name))
                continue;
            auto amount = value.to_float();
            if (!amount)
                return std::unexpected(std::move(amount.error()));
            resource_values.emplace_back(std::cref(name), *amount);
        }
    }

    auto locks = store.opt("resourcesLocked");
    if (!locks)
        return std::unexpected(std::move(locks.error()));
    List<std::pair<std::reference_wrapper<String const>, bool>> resource_locks;
    if (*locks) {
        auto entries = (*locks)->object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, value] : entries->get()) {
            if (!is_resource(name))
                continue;
            auto locked = value.to_bool();
            if (!locked)
                return std::unexpected(std::move(locked.error()));
            resource_locks.emplace_back(std::cref(name), *locked);
        }
    }

    // The JSON structure is valid. Applying it can invoke Lua or otherwise fail;
    // application and script side effects are not rolled back.
    if (auto result = clear_all_persistent_effects(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = clear_ephemeral_effects(); !result)
        return std::unexpected(std::move(result.error()));
    m_status_properties.reset(std::move(*properties));
    for (auto const& [name, effects] : persistent_effects) {
        if (auto result = add_persistent_effects(name.get(), effects); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = add_ephemeral_effects(*ephemeral_effects); !result)
        return std::unexpected(std::move(result.error()));
    for (auto const& [name, amount] : resource_values) {
        if (auto result = set_resource(name.get(), amount); !result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& [name, locked] : resource_locks) {
        if (auto result = set_resource_locked(name.get(), locked); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

Json StatusController::status_property(String const& name, Json const& def) const {
    return m_status_properties.value(name, def);
}

void StatusController::set_status_property(String const& name, Json value) {
    if (value.is_null())
        m_status_properties.remove(name);
    else
        m_status_properties.set(name, value);
}

StringList StatusController::stat_names() const {
    return m_stat_collection->stat_names();
}

float StatusController::stat(String const& stat_name) const {
    return m_stat_collection->stat(stat_name);
}

bool StatusController::stat_positive(String const& stat_name) const {
    return m_stat_collection->stat_positive(stat_name);
}

StringList StatusController::resource_names() const {
    return m_stat_collection->resource_names();
}

bool StatusController::is_resource(String const& resource_name) const {
    return m_stat_collection->is_resource(resource_name);
}

float StatusController::resource(String const& resource_name) const {
    return m_stat_collection->resource(resource_name);
}

bool StatusController::resource_positive(String const& resource_name) const {
    return m_stat_collection->resource_positive(resource_name);
}

std::expected<void, StarException> StatusController::set_resource(String const& resource_name,
                                                                  float value) {
    return m_stat_collection->set_resource(resource_name, value);
}

std::expected<void, StarException> StatusController::modify_resource(String const& resource_name,
                                                                     float amount) {
    return m_stat_collection->modify_resource(resource_name, amount);
}

float StatusController::give_resource(String const& resource_name, float amount) {
    return m_stat_collection->give_resource(resource_name, amount);
}

std::expected<bool, StarException> StatusController::consume_resource(String const& resource_name,
                                                                      float amount) {
    auto consumed = m_stat_collection->consume_resource(resource_name, amount);
    if (!consumed)
        return std::unexpected(std::move(consumed.error()));
    if (*consumed) {
        auto notified = m_primary_script.invoke("notifyResourceConsumed", resource_name, amount);
        if (!notified && !notified.error().is<LuaScriptError>())
            return std::unexpected(std::move(notified.error()));
    }
    return *consumed;
}

std::expected<bool, StarException>
StatusController::over_consume_resource(String const& resource_name, float amount) {
    auto consumed = m_stat_collection->over_consume_resource(resource_name, amount);
    if (!consumed)
        return std::unexpected(std::move(consumed.error()));
    if (*consumed) {
        auto notified = m_primary_script.invoke("notifyResourceConsumed", resource_name, amount);
        if (!notified && !notified.error().is<LuaScriptError>())
            return std::unexpected(std::move(notified.error()));
    }
    return *consumed;
}

std::expected<bool, StarException>
StatusController::resource_locked(String const& resource_name) const {
    return m_stat_collection->resource_locked(resource_name);
}

std::expected<void, StarException>
StatusController::set_resource_locked(String const& resource_name, bool locked) {
    return m_stat_collection->set_resource_locked(resource_name, locked);
}

std::expected<void, StarException> StatusController::reset_resource(String const& resource_name) {
    return m_stat_collection->reset_resource(resource_name);
}

std::expected<void, StarException> StatusController::reset_all_resources() {
    return m_stat_collection->reset_all_resources();
}

std::expected<std::optional<float>, StarException>
StatusController::resource_max(String const& resource_name) const {
    return m_stat_collection->resource_max(resource_name);
}

std::expected<std::optional<float>, StarException>
StatusController::resource_percentage(String const& resource_name) const {
    return m_stat_collection->resource_percentage(resource_name);
}

std::expected<float, StarException>
StatusController::set_resource_percentage(String const& resource_name, float resource_percentage) {
    return m_stat_collection->set_resource_percentage(resource_name, resource_percentage);
}

std::expected<float, StarException>
StatusController::modify_resource_percentage(String const& resource_name,
                                             float resource_percentage) {
    return m_stat_collection->modify_resource_percentage(resource_name, resource_percentage);
}

std::expected<JsonArray, StarException>
StatusController::persistent_effects_json(String const& stat_effect_category) const {
    if (auto category = m_persistent_effects.find_ref(stat_effect_category))
        return encode_persistent_effects(category->get());
    return JsonArray{};
}

std::expected<JsonArray, StarException>
StatusController::encode_persistent_effects(PersistentEffectCategory const& category) {
    JsonArray effects;
    effects.reserve(category.stat_modifiers.size() + category.unique_effects.size());
    for (auto const& modifier : category.stat_modifiers) {
        auto json = json_from_stat_modifier(modifier);
        if (!json)
            return std::unexpected(std::move(json.error()));
        effects.push_back(std::move(*json));
    }
    // FlatHashMap copies bucket positions verbatim, so borrowing the keys
    // preserves the order of the old Lua category snapshot and of disk saves.
    for (auto const& name : category.unique_effects.key_view())
        effects.emplace_back(name);
    return effects;
}

std::expected<void, StarException>
StatusController::add_persistent_effect(String const& status_effect_category,
                                        PersistentStatusEffect const& persistent_effect) {
    return apply_persistent_effects(status_effect_category,
                                    std::views::single(std::cref(persistent_effect)), false);
}

std::expected<void, StarException>
StatusController::add_persistent_effects(String const& status_effect_category,
                                         List<PersistentStatusEffect> const& effect_list) {
    return apply_persistent_effects(status_effect_category, effect_list, false);
}

std::expected<void, StarException>
StatusController::set_persistent_effects(String const& status_effect_category,
                                         List<PersistentStatusEffect> const& effect_list) {
    return apply_persistent_effects(status_effect_category, effect_list, true);
}

template <typename Callback, typename Component>
concept status_component_callback = requires(Callback& callback, Component const& component) {
    { callback(component) } -> std::same_as<bool>;
};

template <typename effects_type>
std::expected<void, StarException>
StatusController::apply_persistent_effects(String const& category_name, effects_type const& effects,
                                           bool replace)
requires(std::same_as<effects_type, StringList> ||
         std::same_as<effects_type, List<PersistentStatusEffect>> ||
         std::same_as<effects_type, SinglePersistentEffect>)
{
    if (replace && effects.empty()) {
        if (auto removed = m_persistent_effects.try_extract_value(category_name)) {
            if (removed->modifier_effects_group_id)
                m_stat_collection->remove_stat_modifier_group(*removed->modifier_effects_group_id);
        } else if (m_persistent_effects_current) {
            return {};
        }
        return update_persistent_unique_effects();
    }

    auto visit = [&]<status_component_callback<StatModifier> Modifier,
                     status_component_callback<String> Name>(Modifier&& modifier, Name&& name) {
        for (auto const& entry : effects) {
            if constexpr (std::same_as<effects_type, StringList>) {
                if (!name(entry))
                    return false;
            } else {
                PersistentStatusEffect const& effect = entry;
                if (std::holds_alternative<StatModifier>(effect)) {
                    if (!modifier(std::get<StatModifier>(effect)))
                        return false;
                } else if (std::holds_alternative<String>(effect) &&
                           !name(std::get<String>(effect))) {
                    return false;
                }
            }
        }
        return true;
    };

    auto& category = m_persistent_effects[category_name];
    if (replace && category.modifier_effects_group_id && m_persistent_effects_current) {
        for (bool& seen : category.unique_effects.value_view())
            seen = false;
        std::size_t modifiers = 0, names = 0;
        bool equal = visit(
            [&](StatModifier const& modifier) {
                return modifiers < category.stat_modifiers.size() &&
                       category.stat_modifiers[modifiers++] == modifier;
            },
            [&](String const& name) {
                auto seen = category.unique_effects.find_ref(name);
                if (!seen)
                    return false;
                if (!std::exchange(seen->get(), true))
                    ++names;
                return true;
            });
        if (equal && modifiers == category.stat_modifiers.size() &&
            names == category.unique_effects.size())
            return {};
    }

    m_persistent_effects_current = false;
    if (!category.modifier_effects_group_id) {
        auto id = m_stat_collection->add_stat_modifier_group();
        if (!id)
            return std::unexpected(std::move(id.error()));
        category.modifier_effects_group_id = *id;
    }
    if (replace) {
        category.stat_modifiers.clear();
        category.unique_effects.clear();
    }
    visit(
        [&](StatModifier const& modifier) {
            category.stat_modifiers.push_back(modifier);
            return true;
        },
        [&](String const& name) {
            category.unique_effects.try_emplace(name, false);
            return true;
        });
    if (auto set = m_stat_collection->set_stat_modifier_group(*category.modifier_effects_group_id,
                                                              category.stat_modifiers);
        !set)
        return std::unexpected(std::move(set.error()));
    return update_persistent_unique_effects();
}

std::expected<void, StarException>
StatusController::clear_persistent_effects(String const& status_effect_category) {
    return set_persistent_effects(status_effect_category, {});
}

std::expected<void, StarException> StatusController::clear_all_persistent_effects() {
    for (auto const& category : m_persistent_effects.keys()) {
        if (auto result = clear_persistent_effects(category); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException>
StatusController::add_ephemeral_effect(EphemeralStatusEffect const& effect,
                                       std::optional<EntityId> source_entity_id) {
    if (auto existing = m_unique_effects.find_ref(effect.unique_effect)) {
        auto const& instance = *existing->get();
        auto& metadata = *instance.metadata;
        if (metadata.duration) {
            float duration = effect.duration.value_or(instance.definition.default_duration);
            if (duration > *metadata.duration) {
                metadata.source_entity_id.set(source_entity_id);
                metadata.duration = duration;
            }
            metadata.max_duration.set(std::max(metadata.max_duration.get(), duration));
        }
        return {};
    }
    auto added = add_unique_effect(effect.unique_effect, true, effect.duration, source_entity_id);
    if (!added)
        return std::unexpected(std::move(added.error()));
    return {};
}

std::expected<void, StarException>
StatusController::add_ephemeral_effects(List<EphemeralStatusEffect> const& effect_list,
                                        std::optional<EntityId> source_entity_id) {
    for (auto const& effect : effect_list) {
        if (auto result = add_ephemeral_effect(effect, source_entity_id); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<bool, StarException>
StatusController::remove_ephemeral_effect(UniqueStatusEffect const& effect) {
    if (auto instance = m_unique_effects.find_ref(effect);
        instance && instance->get()->metadata->duration) {
        if (auto result = remove_unique_effect(instance->get()); !result)
            return std::unexpected(std::move(result.error()));
        return true;
    }
    return false;
}

std::expected<void, StarException> StatusController::clear_ephemeral_effects() {
    for (auto effects = effect_snapshot(); auto const& instance : *effects) {
        if (instance->active && instance->metadata->duration)
            if (auto result = remove_unique_effect(instance); !result)
                return std::unexpected(std::move(result.error()));
    }
    return {};
}

bool StatusController::applies_environment_status_effects() const {
    return m_applies_environment_status_effects;
}

void StatusController::set_applies_environment_status_effects(
    bool applies_environment_status_effects) {
    m_applies_environment_status_effects = applies_environment_status_effects;
}

ActiveUniqueStatusEffectSummary StatusController::active_unique_status_effect_summary() const {
    ActiveUniqueStatusEffectSummary summary;
    summary.reserve(m_unique_effect_metadata.net_element_count());
    m_unique_effect_metadata.for_each_net_element([&](UniqueEffectMetadata const& metadata) {
        float progress = 1.0f;
        if (metadata.duration) {
            float max_duration = metadata.max_duration.get();
            progress = max_duration > 0.0f ? *metadata.duration / max_duration : 0.0f;
        }
        if (metadata.name)
            summary.emplace_back(*metadata.name, progress);
        else
            summary.emplace_back(UniqueStatusEffect{}, progress);
    });
    return summary;
}

bool StatusController::unique_status_effect_active(String const& name) const {
    return m_unique_effect_metadata.any_net_element(
        [&](UniqueEffectMetadata const& metadata) { return metadata.name == name; });
}

bool StatusController::any_unique_status_effect_active(StringSet const& names) const {
    return !names.empty() &&
           m_unique_effect_metadata.any_net_element([&](UniqueEffectMetadata const& metadata) {
               return metadata.name && names.contains(*metadata.name);
           });
}

const Directives& StatusController::primary_directives() const {
    return m_primary_directives;
}

void StatusController::set_primary_directives(Directives const& directives) {
    if (m_primary_directives != directives)
        m_parent_directives_dirty = true;
    m_primary_directives = directives;
}

std::expected<List<DamageNotification>, StarException>
StatusController::apply_damage_request(DamageRequest const& request) {
    auto notifications =
        m_primary_script.invoke<List<DamageNotification>>("applyDamageRequest", request);
    if (!notifications) {
        if (notifications.error().is<LuaScriptError>())
            return List<DamageNotification>{};
        return std::unexpected(std::move(notifications.error()));
    }
    if (*notifications) {
        for (auto const& notification : **notifications)
            m_recent_damage_taken.push_back(notification);
        return std::move(**notifications);
    }
    return List<DamageNotification>{};
}

void StatusController::hit_other(EntityId target_id, DamageRequest const& request) {
    if (m_recent_hits_given.history_limit() == 0)
        m_recent_hits_given.tick();
    else
        m_recent_hits_given.push_back({target_id, request});
}

void StatusController::damaged_other(DamageNotification const& notification) {
    m_recent_damage_given.push_back(notification);
}

List<DamageNotification> StatusController::pull_self_damage_notifications() {
    return std::exchange(m_pending_self_damage_notifications, {});
}

std::expected<void, StarException>
StatusController::apply_self_damage_request(DamageRequest const& request) {
    auto notifications = apply_damage_request(request);
    if (!notifications)
        return std::unexpected(std::move(notifications.error()));
    if (m_pending_self_damage_notifications.empty())
        m_pending_self_damage_notifications = std::move(*notifications);
    else
        m_pending_self_damage_notifications.append_range(std::move(*notifications));
    return {};
}

std::expected<StatusController::DamageHistory, StarException>
StatusController::damage_taken_since(std::uint64_t since) const {
    return m_recent_damage_taken.transform_since<Json>(since,
                                                       [](DamageNotification const& notification) {
                                                           return notification.to_json();
                                                       });
}

std::expected<StatusController::DamageHistory, StarException>
StatusController::inflicted_hits_since(std::uint64_t since) const {
    return m_recent_hits_given
        .transform_since<Json>(since,
                               [](std::pair<EntityId, DamageRequest> const& hit)
                                   -> std::expected<Json, StarException> {
                                   auto json = hit.second.to_json();
                                   if (!json)
                                       return std::unexpected(std::move(json.error()));
                                   return json->set("targetEntityId", hit.first);
                               });
}

std::expected<StatusController::DamageHistory, StarException>
StatusController::inflicted_damage_since(std::uint64_t since) const {
    return m_recent_damage_given.transform_since<Json>(since,
                                                       [](DamageNotification const& notification) {
                                                           return notification.to_json();
                                                       });
}

std::expected<void, StarException>
StatusController::init(Entity& parent_entity, ActorMovementController& movement_controller) {
    if (auto result = uninit(); !result)
        return std::unexpected(std::move(result.error()));

    m_parent_entity = std::ref(parent_entity);
    m_movement_controller = std::ref(movement_controller);

    if (m_parent_entity->get().isMaster()) {
        // A reused controller may still hold a replica's published directives.
        m_parent_directives_dirty = true;
        auto effects = effect_snapshot();
        m_run_effect_scripts = true;
        if (auto result = init_primary_script(); !result)
            return std::unexpected(std::move(result.error()));
        for (auto const& instance : *effects) {
            if (!instance->active)
                continue;
            auto result =
                dispatch_effect(*instance, [&] { return init_unique_effect_script(*instance); });
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }

    m_environment_status_effect_update_timer.reset();
    return {};
}

std::expected<void, StarException> StatusController::uninit() {
    std::optional<StarException> error;
    m_run_effect_scripts = false;
    for (auto effects = effect_snapshot(); auto const& instance : *effects) {
        if (instance->active) {
            auto result = uninit_unique_effect_script(*instance);
            if (!result && !error)
                error = std::move(result.error());
        }
    }
    auto primary = uninit_primary_script();
    if (!primary && !error)
        error = std::move(primary.error());
    m_recent_hits_given.reset();
    m_recent_damage_given.reset();
    m_recent_damage_taken.reset();
    m_parent_entity.reset();
    m_movement_controller.reset();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void StatusController::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    m_net_group.init_net_version(version);
}

std::expected<void, StarException> StatusController::net_store(DataStream& ds,
                                                               NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    return m_net_group.net_store(ds, rules);
}

std::expected<void, StarException> StatusController::net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    if (auto result = clear_all_persistent_effects(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = clear_ephemeral_effects(); !result)
        return std::unexpected(std::move(result.error()));
    m_parent_directives_dirty = true;
    return m_net_group.net_load(ds, rules);
}

std::expected<void, StarException>
StatusController::enable_net_interpolation(float extrapolation_hint) {
    return m_net_group.enable_net_interpolation(extrapolation_hint);
}

std::expected<void, StarException> StatusController::disable_net_interpolation() {
    return m_net_group.disable_net_interpolation();
}

std::expected<void, StarException> StatusController::tick_net_interpolation(float dt) {
    return m_net_group.tick_net_interpolation(dt);
}

std::expected<bool, StarException>
StatusController::write_net_delta(DataStream& ds, std::uint64_t from_version,
                                  NetCompatibilityRules rules) const {
    return m_net_group.write_net_delta(ds, from_version, rules);
}

std::expected<void, StarException> StatusController::read_net_delta(DataStream& ds,
                                                                    float interpolation_time,
                                                                    NetCompatibilityRules rules) {
    return m_net_group.read_net_delta(ds, interpolation_time, rules);
}

std::expected<void, StarException> StatusController::blank_net_delta(float interpolation_time) {
    return m_net_group.blank_net_delta(interpolation_time);
}

std::expected<void, StarException> StatusController::tick_master(float dt) {
    m_stat_collection->tick_master(dt);
    m_recent_hits_given.tick();
    m_recent_damage_given.tick();
    m_recent_damage_taken.tick();
    bool status_immune = stat_positive("statusImmunity");
    if (!status_immune && m_movement_controller->get().liquid_percentage() >
                              m_minimum_liquid_status_effect_percentage) {
        auto database = m_root.liquids_database();
        if (!database)
            return std::unexpected(std::move(database.error()));
        if (auto settings =
                (*database)->liquid_settings(m_movement_controller->get().liquid_id())) {
            for (auto const& value : settings->get().status_effects) {
                auto effect = json_to_ephemeral_status_effect(value);
                if (!effect)
                    return std::unexpected(std::move(effect.error()));
                if (auto result = add_ephemeral_effect(*effect, {}); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    if (m_environment_status_effect_update_timer.wrap_tick(m_root.timing().time_step)) {
        auto world = m_parent_entity->get().world();
        if (!world)
            return std::unexpected(std::move(world.error()));
        List<PersistentStatusEffect> entity_effects;
        if (!status_immune) {
            auto collision_body = m_movement_controller->get().collision_body();
            auto visited =
                world->get()
                    .forEachEntity(collision_body.bounding_box(),
                                   [world = *world, &collision_body,
                                    &entity_effects](std::shared_ptr<Entity> const& entity)
                                       -> std::expected<void, StarException> {
                                       if (auto effect_entity = as<StatusEffectEntity>(entity)) {
                                           auto area = effect_entity->status_effect_area();
                                           area.translate(effect_entity->position());
                                           auto intersects =
                                               world.get()
                                                   .geometry()
                                                   .poly_intersects_poly(area, collision_body);
                                           if (!intersects)
                                               return std::unexpected(
                                                   std::move(intersects.error()));
                                           if (*intersects) {
                                               auto effects = effect_entity->status_effects();
                                               if (!effects)
                                                   return std::unexpected(
                                                       std::move(effects.error()));
                                               entity_effects.append_range(std::move(*effects));
                                           }
                                       }
                                       return {};
                                   });
            if (!visited)
                return std::unexpected(std::move(visited.error()));
        }
        if (auto result = set_persistent_effects("entities", entity_effects); !result)
            return std::unexpected(std::move(result.error()));
        if (!status_immune && m_applies_environment_status_effects) {
            auto values = world->get().environmentStatusEffects(m_parent_entity->get().position());
            if (!values)
                return std::unexpected(std::move(values.error()));
            if (auto applied = apply_persistent_effects("environment", *values, true); !applied)
                return std::unexpected(std::move(applied.error()));
        } else if (auto cleared = clear_persistent_effects("environment"); !cleared) {
            return std::unexpected(std::move(cleared.error()));
        }
        if (!status_immune && m_applies_weather_status_effects) {
            auto values = world->get().weatherStatusEffects(m_parent_entity->get().position());
            if (!values)
                return std::unexpected(std::move(values.error()));
            for (auto& name : *values) {
                if (auto added = add_ephemeral_effect({std::move(name), {}}, {}); !added)
                    return std::unexpected(std::move(added.error()));
            }
        }
    }
    auto primary = m_primary_script.update(m_primary_script.update_dt(dt));
    if (!primary && !primary.error().is<LuaScriptError>())
        return std::unexpected(std::move(primary.error()));
    auto effects = effect_snapshot();
    for (auto const& instance : *effects) {
        if (!instance->active)
            continue;
        auto updated = dispatch_effect(*instance, [&] {
            return instance->script.update(instance->script.update_dt(dt));
        });
        // Each failing effect has already been logged and disabled by its script component.
        if (!updated && !updated.error().is<LuaScriptError>())
            return std::unexpected(std::move(updated.error()));
        if (instance->active && instance->metadata->duration)
            *instance->metadata->duration -= dt;
    }
    for (auto const& instance : *effects) {
        if (!instance->active)
            continue;
        auto duration = instance->metadata->duration;
        auto const& blocking_stat = instance->definition.blocking_stat;
        if ((duration && (*duration <= 0.0f || stat_positive("statusImmunity"))) ||
            (blocking_stat && stat_positive(*blocking_stat))) {
            if (auto result = remove_unique_effect(instance); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    if (m_parent_directives_dirty) {
        DirectivesGroup directives;
        directives.append(m_primary_directives);
        for (auto const& entry : m_unique_effects)
            directives.append(entry.second->parent_directives);
        m_parent_directives.set(std::move(directives));
        m_parent_directives_dirty = false;
    }
    return update_animators(dt);
}

std::expected<void, StarException> StatusController::tick_slave(float dt) {
    return update_animators(dt);
}

const DirectivesGroup& StatusController::parent_directives() const {
    return m_parent_directives.get();
}

std::expected<List<Drawable>, StarException>
StatusController::drawables(float interpolation) const {
    List<Drawable> output;
    auto visited = m_effect_animators.try_for_each_net_element(
        [&](EffectAnimator const& animator) -> std::expected<void, StarException> {
            auto sample = animator.animator->sample(interpolation);
            auto values = sample.drawables(m_movement_controller->get().position());
            if (!values)
                return std::unexpected(std::move(values.error()));
            output.append_range(std::move(*values));
            return {};
        });
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    return output;
}

std::expected<void, StarException>
StatusController::append_light_sources(List<LightSource>& lights, float interpolation) const {
    auto first_light = lights.size();
    auto rollback = make_scope_exit([&] { lights.resize(first_light); });
    auto visited = m_effect_animators.try_for_each_net_element([&](EffectAnimator const& animator) {
        auto sample = animator.animator->sample(interpolation);
        return sample.append_light_sources(lights, m_movement_controller->get().position());
    });
    if (!visited)
        return visited;
    rollback.release();
    return {};
}

std::expected<List<OverheadBar>, StarException> StatusController::overhead_bars() {
    auto json = m_primary_script.invoke<JsonArray>("overheadBars");
    if (!json) {
        if (json.error().is<LuaScriptError>())
            return List<OverheadBar>{};
        return std::unexpected(std::move(json.error()));
    }
    List<OverheadBar> bars;
    if (*json) {
        for (auto const& value : **json) {
            auto bar = OverheadBar::create(value);
            if (!bar)
                return std::unexpected(std::move(bar.error()));
            bars.push_back(std::move(*bar));
        }
    }
    return bars;
}

bool StatusController::tool_usage_suppressed() const {
    return m_tool_usage_suppressed.get();
}

List<std::shared_ptr<AudioInstance>> StatusController::pull_new_audios() {
    List<std::shared_ptr<AudioInstance>> new_audios;
    m_effect_animators.for_each_net_element([&](EffectAnimator& animator) {
        new_audios.append_range(animator.dynamic_target.pull_new_audios());
    });
    return new_audios;
}

List<Particle> StatusController::pull_new_particles() {
    List<Particle> new_particles;
    m_effect_animators.for_each_net_element([&](EffectAnimator& animator) {
        new_particles.append_range(animator.dynamic_target.pull_new_particles());
    });
    return new_particles;
}

MessageResponseResult StatusController::receive_message(String const& message, bool local_message,
                                                        JsonArray const& args) {
    auto result = m_primary_script.handle_message(message, local_message, args);
    if (!result) {
        if (!result.error().is<LuaScriptError>())
            return std::unexpected(std::move(result.error()));
        result = std::optional<ChainableJsonMessageResponse>{};
    }
    for (auto effects = effect_snapshot(); auto const& instance : *effects) {
        if (!instance->active)
            continue;
        auto response = dispatch_effect(*instance, [&] {
            return instance->script.handle_message(message, local_message, args);
        });
        if (!response) {
            if (!response.error().is<LuaScriptError>())
                return std::unexpected(std::move(response.error()));
            continue;
        }
        if (!*result)
            *result = std::move(*response);
    }
    return result;
}

StatusController::EffectAnimator::EffectAnimator(Root& root) : root(root) {}

std::expected<std::shared_ptr<StatusController::EffectAnimator>, StarException>
StatusController::EffectAnimator::create(Root& root, std::optional<String> config) {
    auto result = std::make_shared<EffectAnimator>(root);
    result->animation_config = std::move(config);
    if (result->animation_config) {
        auto animator = NetworkedAnimator::create(root, *result->animation_config);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        result->animator = std::move(*animator);
    } else {
        auto animator = NetworkedAnimator::create(root);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        result->animator = std::move(*animator);
    }
    return result;
}

void StatusController::EffectAnimator::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    animator->init_net_version(version);
}

std::expected<void, StarException>
StatusController::EffectAnimator::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    if (auto result = ds.write(animation_config); !result)
        return std::unexpected(std::move(result.error()));
    return animator->net_store(ds, rules);
}

std::expected<void, StarException>
StatusController::EffectAnimator::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    if (auto result = ds.read(animation_config); !result)
        return std::unexpected(std::move(result.error()));
    if (animation_config) {
        auto created = NetworkedAnimator::create(root, *animation_config);
        if (!created)
            return std::unexpected(std::move(created.error()));
        animator = std::move(*created);
    } else {
        auto created = NetworkedAnimator::create(root);
        if (!created)
            return std::unexpected(std::move(created.error()));
        animator = std::move(*created);
    }
    return animator->net_load(ds, rules);
}

std::expected<void, StarException>
StatusController::EffectAnimator::enable_net_interpolation(float extrapolation_hint) {
    return animator->enable_net_interpolation(extrapolation_hint);
}

std::expected<void, StarException> StatusController::EffectAnimator::disable_net_interpolation() {
    return animator->disable_net_interpolation();
}

std::expected<void, StarException>
StatusController::EffectAnimator::tick_net_interpolation(float dt) {
    return animator->tick_net_interpolation(dt);
}

std::expected<bool, StarException>
StatusController::EffectAnimator::write_net_delta(DataStream& ds, std::uint64_t from_version,
                                                  NetCompatibilityRules rules) const {
    return animator->write_net_delta(ds, from_version, rules);
}

std::expected<void, StarException>
StatusController::EffectAnimator::read_net_delta(DataStream& ds, float interpolation_time,
                                                 NetCompatibilityRules rules) {
    return animator->read_net_delta(ds, interpolation_time, rules);
}

std::expected<void, StarException>
StatusController::EffectAnimator::blank_net_delta(float interpolation_time) {
    return animator->blank_net_delta(interpolation_time);
}

StatusController::UniqueEffectMetadata::UniqueEffectMetadata() {
    duration_net_state.set_fixed_point_base(0.01f);
    duration_net_state.set_interpolator(lerp<float, float>);
}

std::expected<std::shared_ptr<StatusController::UniqueEffectMetadata>, StarException>
StatusController::UniqueEffectMetadata::create(std::optional<UniqueStatusEffect> name,
                                               std::optional<float> duration,
                                               std::optional<EntityId> source_id) {
    auto result = std::make_shared<UniqueEffectMetadata>();
    if (auto registered = result->add_net_element(result->duration_net_state); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = result->add_net_element(result->max_duration); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = result->add_net_element(result->source_entity_id); !registered)
        return std::unexpected(std::move(registered.error()));
    result->name = std::move(name);
    result->duration = duration;
    result->max_duration.set(duration.value_or(0.0f));
    result->source_entity_id.set(source_id);
    return result;
}

std::expected<void, StarException>
StatusController::UniqueEffectMetadata::net_store(DataStream& ds,
                                                  NetCompatibilityRules rules) const {
    if (auto stored = NetElementSyncGroup::net_store(ds, rules); !stored)
        return std::unexpected(std::move(stored.error()));
    // Dynamic Add deltas also use this full record. An existing ID never changes its name.
    if (rules.supports_status_effect_names())
        return ds.write(name);
    return {};
}

std::expected<void, StarException>
StatusController::UniqueEffectMetadata::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (auto loaded = NetElementSyncGroup::net_load(ds, rules); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (rules.supports_status_effect_names()) {
        auto loaded_name = ds.read<std::optional<UniqueStatusEffect>>();
        if (!loaded_name)
            return std::unexpected(std::move(loaded_name.error()));
        name = std::move(*loaded_name);
    } else {
        name.reset();
    }
    return {};
}

std::expected<void, StarException>
StatusController::UniqueEffectMetadata::net_elements_need_load(bool) {
    duration = duration_net_state.get() >= 0.0f ? std::optional<float>(duration_net_state.get())
                                                : std::optional<float>();
    return {};
}

std::expected<void, StarException>
StatusController::UniqueEffectMetadata::net_elements_need_store() {
    duration_net_state.set(duration ? *duration : -1.0f);
    return {};
}

std::expected<void, StarException> StatusController::update_animators(float dt) {
    auto world = m_parent_entity->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    if (m_effect_animators.net_element_count() == 0)
        return {};
    auto const server = world->get().isServer();
    return m_effect_animators.try_for_each_net_element(
        [&](EffectAnimator& animator) -> std::expected<void, StarException> {
            if (server)
                return animator.animator->update(dt, std::nullopt);
            auto updated = animator.animator->update(dt, std::ref(animator.dynamic_target));
            if (!updated)
                return updated;
            animator.dynamic_target.update_position(m_movement_controller->get().position());
            return {};
        });
}

std::expected<void, StarException> StatusController::update_persistent_unique_effects() {
    auto revision = ++m_persistent_revision;
    m_persistent_effects_current = false;
    Set<UniqueStatusEffect> active;
    List<UniqueStatusEffect> missing;
    for (auto const& category : m_persistent_effects) {
        for (auto const& name : category.second.unique_effects.key_view()) {
            if (!active.add(name))
                continue;
            if (auto existing = m_unique_effects.find_ref(name))
                existing->get()->metadata->duration.reset();
            else
                missing.push_back(name);
        }
    }
    // init and onExpire can synchronously reconcile a newer set of categories.
    for (auto const& name : missing) {
        if (auto existing = m_unique_effects.find_ref(name)) {
            existing->get()->metadata->duration.reset();
            continue;
        }
        auto added = add_unique_effect(name, false, {}, {});
        if (!added)
            return std::unexpected(std::move(added.error()));
        if (revision != m_persistent_revision)
            return {};
        if (!*added) {
            active.remove(name);
            for (auto&& category : m_persistent_effects)
                category.second.unique_effects.remove(name);
        }
    }
    for (auto effects = effect_snapshot(); auto const& instance : *effects) {
        if (instance->active && !instance->metadata->duration &&
            !active.contains(instance->definition.name)) {
            if (auto result = remove_unique_effect(instance); !result)
                return std::unexpected(std::move(result.error()));
            if (revision != m_persistent_revision)
                return {};
        }
    }
    // A callback can retire a different required instance without changing a category.
    m_persistent_effects_current = std::ranges::all_of(active, [&](String const& name) {
        auto live = m_unique_effects.find_ref(name);
        return live && !live->get()->metadata->duration;
    });
    return {};
}

std::shared_ptr<StatusController::EffectSnapshot const> StatusController::effect_snapshot() {
    if (m_unique_effects.empty()) {
        static auto const empty = std::make_shared<EffectSnapshot const>();
        return empty;
    }
    if (!m_effect_snapshot)
        m_effect_snapshot = std::make_shared<EffectSnapshot>(m_unique_effects.values());
    return m_effect_snapshot;
}

template <status_effect_call call_type>
std::invoke_result_t<call_type&> StatusController::dispatch_effect(UniqueEffectInstance& instance,
                                                                   call_type&& call) {
    bool nested = std::exchange(instance.executing, true);
    auto result = call();
    instance.executing = nested;
    // A self-removing script finishes its current native/Lua frame with its
    // original callbacks intact. Only the outermost caller performs teardown.
    if (!nested && !instance.active) {
        if (auto stopped = uninit_unique_effect_script(instance); !stopped) {
            if (!result)
                return std::unexpected(
                    stopped.error().with_related(result.error(), "Effect callback failed"));
            return std::unexpected(std::move(stopped.error()));
        }
    }
    return result;
}

std::expected<bool, StarException>
StatusController::add_unique_effect(UniqueStatusEffect const& effect, bool ephemeral,
                                    std::optional<float> duration,
                                    std::optional<EntityId> source_id) {
    auto database = m_root.status_effect_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    std::optional<std::reference_wrapper<UniqueStatusEffectConfig const>> config;
    if (ephemeral) {
        auto required = (*database)->unique_effect_config(effect);
        if (!required)
            return std::unexpected(std::move(required.error()));
        config = *required;
    } else {
        config = (*database)->find_unique_effect(effect);
        if (!config) {
            if (auto logged =
                    m_root.logger()
                        .warn("Unique status effect '{}' not found in status effect database",
                              effect);
                !logged)
                return std::unexpected(std::move(logged.error()));
            return false;
        }
    }
    auto const& definition = config->get();
    if ((ephemeral && stat_positive("statusImmunity")) ||
        (definition.blocking_stat && stat_positive(*definition.blocking_stat)))
        return false;
    if (ephemeral && !duration)
        duration = definition.default_duration;
    auto metadata = UniqueEffectMetadata::create(effect, duration, source_id);
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto instance = std::make_shared<UniqueEffectInstance>(m_root, std::move(*database), definition,
                                                           std::move(*metadata));
    if (auto result = instance->script.set_scripts(definition.scripts); !result)
        return std::unexpected(std::move(result.error()));
    instance->script.set_update_delta(definition.script_delta);
    if (definition.animation_config) {
        auto animator = EffectAnimator::create(m_root, definition.animation_config);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        instance->animator = std::move(*animator);
    }
    auto metadata_id = m_unique_effect_metadata.add_net_element(instance->metadata);
    if (!metadata_id)
        return std::unexpected(std::move(metadata_id.error()));
    instance->metadata_id = *metadata_id;
    if (instance->animator) {
        auto animator_id = m_effect_animators.add_net_element(instance->animator);
        if (!animator_id) {
            m_unique_effect_metadata.remove_net_element(*metadata_id);
            return std::unexpected(std::move(animator_id.error()));
        }
        instance->animator_id = *animator_id;
    }
    m_unique_effects.try_emplace(effect, instance);
    m_effect_snapshot.reset();
    m_parent_directives_dirty = true;
    if (m_run_effect_scripts) {
        if (auto result =
                dispatch_effect(*instance, [&] { return init_unique_effect_script(*instance); });
            !result) {
            if (instance->active) {
                if (auto cleanup = remove_unique_effect(instance, false); !cleanup)
                    return std::unexpected(
                        cleanup.error().with_related(result.error(),
                                                     "Effect initialization failed"));
            }
            return std::unexpected(std::move(result.error()));
        }
    }
    return true;
}

std::expected<void, StarException>
StatusController::remove_unique_effect(std::shared_ptr<UniqueEffectInstance> instance,
                                       bool expire) {
    // Unpublish identity and wire entries before running arbitrary Lua. The
    // detached instance still owns the metadata and animator its callbacks use.
    if (!instance->metadata->duration)
        m_persistent_effects_current = false;
    instance->active = false;
    m_unique_effects.remove(instance->definition.name);
    m_effect_snapshot.reset();
    m_parent_directives_dirty = true;
    m_unique_effect_metadata.remove_net_element(instance->metadata_id);
    if (instance->animator)
        m_effect_animators.remove_net_element(instance->animator_id);
    if (instance->tool_usage_suppressed)
        update_tool_suppression();
    std::optional<StarException> error;
    if (expire) {
        auto expired = instance->script.invoke("onExpire");
        if (!expired && !expired.error().is<LuaScriptError>())
            error = std::move(expired.error());
    }
    if (!instance->executing) {
        auto stopped = uninit_unique_effect_script(*instance);
        if (!stopped && !error)
            error = std::move(stopped.error());
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void StatusController::update_tool_suppression() {
    m_tool_usage_suppressed.set(
        std::ranges::any_of(m_unique_effects.value_view(),
                            [](std::shared_ptr<UniqueEffectInstance> const& instance) {
                                return instance->tool_usage_suppressed;
                            }));
}

std::expected<void, StarException> StatusController::init_primary_script() {
    auto status_callbacks = lua_bindings::make_status_controller_callbacks(*this);
    if (!status_callbacks)
        return std::unexpected(std::move(status_callbacks.error()));
    if (auto result = m_primary_script.add_callbacks("status", std::move(*status_callbacks));
        !result)
        return std::unexpected(std::move(result.error()));
    auto entity_callbacks = lua_bindings::makeEntityCallbacks(m_parent_entity->get());
    if (!entity_callbacks)
        return std::unexpected(std::move(entity_callbacks.error()));
    if (auto result = m_primary_script.add_callbacks("entity", std::move(*entity_callbacks));
        !result)
        return std::unexpected(std::move(result.error()));
    if (m_primary_animator_id != EffectAnimatorGroup::NULL_ELEMENT_ID) {
        auto animator = m_effect_animators.get_net_element(m_primary_animator_id);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        auto callbacks = lua_bindings::make_networked_animator_callbacks(*(*animator)->animator);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = m_primary_script.add_callbacks("animator", std::move(*callbacks));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = m_primary_script.add_actor_movement_callbacks(m_movement_controller->get());
        !result)
        return std::unexpected(std::move(result.error()));
    auto world = m_parent_entity->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto initialized = m_primary_script.init(world->get());
    if (!initialized && !initialized.error().is<LuaScriptError>())
        return std::unexpected(std::move(initialized.error()));
    return {};
}

std::expected<void, StarException> StatusController::uninit_primary_script() {
    auto uninitialized = m_primary_script.uninit();
    std::optional<StarException> error;
    if (!uninitialized && !uninitialized.error().is<LuaScriptError>())
        error = std::move(uninitialized.error());
    if (auto result = m_primary_script.remove_callbacks("status"); !result && !error)
        error = std::move(result.error());
    if (auto result = m_primary_script.remove_callbacks("entity"); !result && !error)
        error = std::move(result.error());
    if (auto result = m_primary_script.remove_callbacks("animator"); !result && !error)
        error = std::move(result.error());
    if (auto result = m_primary_script.remove_actor_movement_callbacks(); !result && !error)
        error = std::move(result.error());
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException>
StatusController::init_unique_effect_script(UniqueEffectInstance& unique_effect) {
    auto effect_callbacks = make_unique_effect_callbacks(unique_effect);
    if (!effect_callbacks)
        return std::unexpected(std::move(effect_callbacks.error()));
    if (auto result = unique_effect.script.add_callbacks("effect", std::move(*effect_callbacks));
        !result)
        return std::unexpected(std::move(result.error()));
    auto status_callbacks = lua_bindings::make_status_controller_callbacks(*this);
    if (!status_callbacks)
        return std::unexpected(std::move(status_callbacks.error()));
    if (auto result = unique_effect.script.add_callbacks("status", std::move(*status_callbacks));
        !result)
        return std::unexpected(std::move(result.error()));
    auto config_callbacks =
        lua_bindings::makeConfigCallbacks([&unique_effect](String const& name, Json const& def) {
            return unique_effect.definition.effect_config.query(name, def);
        });
    if (!config_callbacks)
        return std::unexpected(std::move(config_callbacks.error()));
    if (auto result = unique_effect.script.add_callbacks("config", std::move(*config_callbacks));
        !result)
        return std::unexpected(std::move(result.error()));
    auto entity_callbacks = lua_bindings::makeEntityCallbacks(m_parent_entity->get());
    if (!entity_callbacks)
        return std::unexpected(std::move(entity_callbacks.error()));
    if (auto result = unique_effect.script.add_callbacks("entity", std::move(*entity_callbacks));
        !result)
        return std::unexpected(std::move(result.error()));
    if (unique_effect.animator) {
        auto callbacks =
            lua_bindings::make_networked_animator_callbacks(*unique_effect.animator->animator);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = unique_effect.script.add_callbacks("animator", std::move(*callbacks));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result =
            unique_effect.script.add_actor_movement_callbacks(m_movement_controller->get());
        !result)
        return std::unexpected(std::move(result.error()));
    auto world = m_parent_entity->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto initialized = unique_effect.script.init(world->get());
    if (!initialized && !initialized.error().is<LuaScriptError>())
        return std::unexpected(std::move(initialized.error()));
    return {};
}

std::expected<void, StarException>
StatusController::uninit_unique_effect_script(UniqueEffectInstance& unique_effect) {
    bool nested = std::exchange(unique_effect.executing, true);
    auto reset = make_scope_exit([&] { unique_effect.executing = nested; });
    auto uninitialized = unique_effect.script.uninit();
    std::optional<StarException> error;
    if (!uninitialized && !uninitialized.error().is<LuaScriptError>())
        error = std::move(uninitialized.error());
    if (auto result = unique_effect.script.remove_callbacks("effect"); !result && !error)
        error = std::move(result.error());
    if (auto result = unique_effect.script.remove_callbacks("status"); !result && !error)
        error = std::move(result.error());
    if (auto result = unique_effect.script.remove_callbacks("config"); !result && !error)
        error = std::move(result.error());
    if (auto result = unique_effect.script.remove_callbacks("entity"); !result && !error)
        error = std::move(result.error());
    if (auto result = unique_effect.script.remove_callbacks("animator"); !result && !error)
        error = std::move(result.error());
    if (auto result = unique_effect.script.remove_actor_movement_callbacks(); !result && !error)
        error = std::move(result.error());
    for (auto group : unique_effect.modifier_groups)
        m_stat_collection->remove_stat_modifier_group(group);
    unique_effect.modifier_groups.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<LuaCallbacks, StarException>
StatusController::make_unique_effect_callbacks(UniqueEffectInstance& unique_effect) {
    LuaCallbacks callbacks;
    if (auto result = callbacks.register_callback("name",
                                                  [&unique_effect]() {
                                                      return unique_effect.definition.name;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("duration",
                                                  [&unique_effect]() {
                                                      return unique_effect.metadata->duration;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("modifyDuration",
                                                  [&unique_effect](float duration) -> void {
                                                      if (unique_effect.metadata->duration)
                                                          *unique_effect.metadata->duration +=
                                                              duration;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setDuration",
                                                  [&unique_effect](float duration) -> void {
                                                      if (unique_effect.metadata->duration)
                                                          unique_effect.metadata->duration =
                                                              duration;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("expire",
                                                  [&unique_effect]() -> void {
                                                      if (unique_effect.metadata->duration)
                                                          unique_effect.metadata->duration = 0.0f;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("sourceEntity",
                                   [&controller = *this, &unique_effect]()
                                       -> std::expected<std::optional<EntityId>, StarException> {
                                       auto source = unique_effect.metadata->source_entity_id.get();
                                       if (!source)
                                           return std::optional<EntityId>(
                                               controller.m_parent_entity->get().entityId());
                                       if (source == null_entity_id)
                                           return std::optional<EntityId>{};
                                       return source;
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setParentDirectives",
                                        [&controller = *this,
                                         &unique_effect](std::optional<String> directives) {
                                            if (directives
                                                    ? unique_effect.parent_directives.equals(
                                                          *directives)
                                                    : unique_effect.parent_directives.empty())
                                                return;
                                            unique_effect.parent_directives =
                                                directives ? std::move(*directives) : String{};
                                            if (unique_effect.active)
                                                controller.m_parent_directives_dirty = true;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("getParameter",
                                        [&unique_effect](String const& name, Json const& def)
                                            -> std::expected<Json, StarException> {
                                            return unique_effect.definition.effect_config
                                                .query(name, def);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("addStatModifierGroup",
                                        [&controller = *this,
                                         &unique_effect](List<StatModifier> const& modifiers)
                                            -> std::expected<StatModifierGroupId, StarException> {
                                            auto id = controller.m_stat_collection
                                                          ->add_stat_modifier_group(modifiers);
                                            if (!id)
                                                return std::unexpected(std::move(id.error()));
                                            unique_effect.modifier_groups.add(*id);
                                            return *id;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setStatModifierGroup",
                                        [&controller = *this,
                                         &unique_effect](StatModifierGroupId group_id,
                                                         List<StatModifier> const& modifiers)
                                            -> std::expected<void, StarException> {
                                            if (!unique_effect.modifier_groups.contains(group_id))
                                                return std::unexpected(StatusException(
                                                    "Cannot set stat modifier group that was not "
                                                    "added from this effect"));
                                            return controller.m_stat_collection
                                                ->set_stat_modifier_group(group_id, modifiers);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("removeStatModifierGroup",
                                        [&controller = *this,
                                         &unique_effect](StatModifierGroupId group_id)
                                            -> std::expected<void, StarException> {
                                            if (!unique_effect.modifier_groups.contains(group_id))
                                                return std::unexpected(StatusException(
                                                    "Cannot remove stat modifier group that was "
                                                    "not added from this effect"));
                                            controller.m_stat_collection
                                                ->remove_stat_modifier_group(group_id);
                                            unique_effect.modifier_groups.remove(group_id);
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setToolUsageSuppressed",
                                        [&controller = *this,
                                         &unique_effect](bool suppressed) -> void {
                                            if (unique_effect.tool_usage_suppressed == suppressed)
                                                return;
                                            unique_effect.tool_usage_suppressed = suppressed;
                                            if (unique_effect.active)
                                                controller.update_tool_suppression();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star
