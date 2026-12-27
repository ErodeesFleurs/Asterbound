import star.format;
import star.performance;
import star.game_timers;
import star.actor_movement_controller;
import star.json;
import star.json_codec;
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
import star.fault_isolation;
import star.entity_rendering_types;
import star.stat_collection;
import star.stat_set;
import star.simulation_batches;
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
StatusPropertyMap::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                   NetCompatibilityRules rules) const {
    if (rules.version() > 1)
        return NetElementHashMap<String, Json>::write_net_delta(ds, fromVersion, rules);
    if (!should_write_delta(fromVersion, rules))
        return false;
    auto result = net_store(ds, rules);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return true;
}

std::expected<void, StarException> StatusPropertyMap::read_net_delta(DataStream& ds,
                                                                     float interpolationTime,
                                                                     NetCompatibilityRules rules) {
    if (rules.version() > 1)
        return NetElementHashMap<String, Json>::read_net_delta(ds, interpolationTime, rules);
    return net_load(ds, rules);
}

StatusController::StatusController(ConstructionKey, Root& root)
    : root_(root),
      uniqueEffectMetadata_([] { return UniqueEffectMetadata::create(); }),
      effectAnimators_([&root] { return std::make_shared<EffectAnimator>(root); }),
      primaryScript_(root),
      primaryAnimatorId_(EffectAnimatorGroup::NULL_ELEMENT_ID) {}

std::expected<std::shared_ptr<StatusController>, StarException>
StatusController::create(Root& root, Json const& config) {
    auto controller = std::make_shared<StatusController>(ConstructionKey{}, root);
    if (auto result = controller->configure_(config); !result)
        return std::unexpected(std::move(result.error()));
    return controller;
}

std::expected<void, StarException> StatusController::configure_(Json const& config) {
    auto stats = StatCollection::create(config);
    if (!stats)
        return std::unexpected(std::move(stats.error()));
    statCollection_ = std::move(*stats);
    auto properties = config.get<JsonObject>("statusProperties", {});
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    statusProperties_.reset(std::move(*properties));
    auto minimumLiquidStatusEffectPercentage =
        config.get<float>("minimumLiquidStatusEffectPercentage");
    if (!minimumLiquidStatusEffectPercentage)
        return std::unexpected(std::move(minimumLiquidStatusEffectPercentage.error()));
    minimumLiquidStatusEffectPercentage_ = *minimumLiquidStatusEffectPercentage;
    auto appliesEnvironmentStatusEffects = config.get<bool>("appliesEnvironmentStatusEffects");
    if (!appliesEnvironmentStatusEffects)
        return std::unexpected(std::move(appliesEnvironmentStatusEffects.error()));
    appliesEnvironmentStatusEffects_ = *appliesEnvironmentStatusEffects;
    auto appliesWeatherStatusEffects = config.get<bool>("appliesWeatherStatusEffects");
    if (!appliesWeatherStatusEffects)
        return std::unexpected(std::move(appliesWeatherStatusEffects.error()));
    appliesWeatherStatusEffects_ = *appliesWeatherStatusEffects;
    auto timer = config.get<float>("environmentStatusEffectUpdateTimer", 0.15f);
    if (!timer)
        return std::unexpected(std::move(timer.error()));
    environmentStatusEffectUpdateTimer_ = GameTimer(*timer);
    auto animation = config.opt<String>("primaryAnimationConfig");
    if (!animation)
        return std::unexpected(std::move(animation.error()));
    auto scriptsJson = config.get("primaryScriptSources", JsonArray());
    if (!scriptsJson)
        return std::unexpected(std::move(scriptsJson.error()));
    auto scripts = scriptsJson->as<StringList>();
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    if (auto result = primaryScript_.set_scripts(std::move(*scripts)); !result)
        return std::unexpected(std::move(result.error()));
    auto delta = config.get<std::uint64_t>("primaryScriptDelta", 1);
    if (!delta)
        return std::unexpected(std::move(delta.error()));
    primaryScript_.set_update_delta(*delta);
    auto keepSteps = config.get<std::uint64_t>("keepDamageNotificationSteps", 120);
    if (!keepSteps)
        return std::unexpected(std::move(keepSteps.error()));
    recentHitsGiven_.set_history_limit(*keepSteps);
    recentDamageGiven_.set_history_limit(*keepSteps);
    recentDamageTaken_.set_history_limit(*keepSteps);
    if (auto result = netGroup_.add_net_element(*statCollection_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = netGroup_.add_net_element(statusProperties_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = netGroup_.add_net_element(parentDirectives_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = netGroup_.add_net_element(uniqueEffectMetadata_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = netGroup_.add_net_element(effectAnimators_); !result)
        return std::unexpected(std::move(result.error()));
    toolUsageSuppressed_.set_compatibility_version(12);
    if (auto result = netGroup_.add_net_element(toolUsageSuppressed_); !result)
        return std::unexpected(std::move(result.error()));
    if (*animation) {
        auto includeBack = config.get<bool>("primaryAnimationIncludeBack", false);
        if (!includeBack)
            return std::unexpected(std::move(includeBack.error()));
        auto animator = EffectAnimator::create(root_, std::move(**animation), *includeBack);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        auto id = effectAnimators_.add_net_element(std::move(*animator));
        if (!id)
            return std::unexpected(std::move(id.error()));
        primaryAnimatorId_ = *id;
    }
    return {};
}

std::expected<Json, StarException> StatusController::disk_store() const {
    JsonObject resourceValues;
    JsonObject resourcesLocked;
    statCollection_->for_each_resource([&](String const& name, float value, bool locked) {
        resourceValues[name] = value;
        resourcesLocked[name] = locked;
    });

    JsonObject persistentEffectCategories;
    for (auto const& [name, category] : persistentEffects_) {
        auto effects = encode_persistent_effects_(category);
        if (!effects)
            return std::unexpected(std::move(effects.error()));
        persistentEffectCategories[name] = std::move(*effects);
    }

    JsonArray ephemeralEffects;
    for (auto const& [name, instance] : uniqueEffects_) {
        // Only remaining duration is saved; the effect appears full on reload.
        if (auto duration = instance->metadata->duration)
            ephemeralEffects.emplace_back(JsonObject{{"effect", name}, {"duration", *duration}});
    }

    return JsonObject{
        {"statusProperties", statusProperties_.base_map()},
        {"persistentEffectCategories", std::move(persistentEffectCategories)},
        {"ephemeralEffects", std::move(ephemeralEffects)},
        {"resourceValues", std::move(resourceValues)},
        {"resourcesLocked", std::move(resourcesLocked)},
    };
}

std::expected<void, StarException> StatusController::disk_load(Json const& store) {
    auto properties = store.get<JsonObject>("statusProperties");
    if (!properties)
        return std::unexpected(std::move(properties.error()));

    // Keep the source objects alive through application so their keys need not be copied.
    auto categories = store.opt("persistentEffectCategories");
    if (!categories)
        return std::unexpected(std::move(categories.error()));
    List<std::pair<std::reference_wrapper<String const>, List<PersistentStatusEffect>>>
        persistentEffects;
    if (*categories) {
        auto entries = (*categories)->object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        persistentEffects.reserve(entries->get().size());
        for (auto const& [name, values] : entries->get()) {
            auto effects =
                json_to_list<PersistentStatusEffect>(values, json_to_persistent_status_effect);
            if (!effects)
                return std::unexpected(std::move(effects.error()));
            persistentEffects.emplace_back(std::cref(name), std::move(*effects));
        }
    }

    auto ephemeral = store.get("ephemeralEffects");
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    auto ephemeralEffects =
        json_to_list<EphemeralStatusEffect>(*ephemeral, json_to_ephemeral_status_effect);
    if (!ephemeralEffects)
        return std::unexpected(std::move(ephemeralEffects.error()));

    auto values = store.opt("resourceValues");
    if (!values)
        return std::unexpected(std::move(values.error()));
    List<std::pair<std::reference_wrapper<String const>, float>> resourceValues;
    if (*values) {
        auto entries = (*values)->object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, value] : entries->get()) {
            if (!is_resource(name))
                continue;
            auto amount = value.as<float>();
            if (!amount)
                return std::unexpected(std::move(amount.error()));
            resourceValues.emplace_back(std::cref(name), *amount);
        }
    }

    auto locks = store.opt("resourcesLocked");
    if (!locks)
        return std::unexpected(std::move(locks.error()));
    List<std::pair<std::reference_wrapper<String const>, bool>> resourceLocks;
    if (*locks) {
        auto entries = (*locks)->object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, value] : entries->get()) {
            if (!is_resource(name))
                continue;
            auto locked = value.as<bool>();
            if (!locked)
                return std::unexpected(std::move(locked.error()));
            resourceLocks.emplace_back(std::cref(name), *locked);
        }
    }

    // The JSON structure is valid. Applying it can invoke Lua or otherwise fail;
    // application and script side effects are not rolled back.
    if (auto result = clear_all_persistent_effects(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = clear_ephemeral_effects(); !result)
        return std::unexpected(std::move(result.error()));
    statusProperties_.reset(std::move(*properties));
    for (auto const& [name, effects] : persistentEffects) {
        if (auto result = add_persistent_effects(name.get(), effects); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (!ephemeralEffects->empty()) {
        EntityTraceScope loading("diskLoad", "ephemeralEffects");
        if (auto result = add_ephemeral_effects(*ephemeralEffects); !result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& [name, amount] : resourceValues) {
        if (auto result = set_resource(name.get(), amount); !result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& [name, locked] : resourceLocks) {
        if (auto result = set_resource_locked(name.get(), locked); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

Json StatusController::status_property(String const& name, Json const& def) const {
    return statusProperties_.value(name, def);
}

void StatusController::set_status_property(String const& name, Json value) {
    if (value.is_null())
        statusProperties_.remove(name);
    else
        statusProperties_.set(name, value);
}

StringList StatusController::stat_names() const {
    return statCollection_->stat_names();
}

float StatusController::stat(String const& statName) const {
    return statCollection_->stat(statName);
}

bool StatusController::stat_positive(String const& statName) const {
    return statCollection_->stat_positive(statName);
}

StringList StatusController::resource_names() const {
    return statCollection_->resource_names();
}

bool StatusController::is_resource(String const& resourceName) const {
    return statCollection_->is_resource(resourceName);
}

float StatusController::resource(String const& resourceName) const {
    return statCollection_->resource(resourceName);
}

bool StatusController::resource_positive(String const& resourceName) const {
    return statCollection_->resource_positive(resourceName);
}

std::expected<void, StarException> StatusController::set_resource(String const& resourceName,
                                                                  float value) {
    return statCollection_->set_resource(resourceName, value);
}

std::expected<void, StarException> StatusController::modify_resource(String const& resourceName,
                                                                     float amount) {
    return statCollection_->modify_resource(resourceName, amount);
}

float StatusController::give_resource(String const& resourceName, float amount) {
    return statCollection_->give_resource(resourceName, amount);
}

std::expected<bool, StarException> StatusController::consume_resource(String const& resourceName,
                                                                      float amount) {
    auto consumed = statCollection_->consume_resource(resourceName, amount);
    if (!consumed)
        return std::unexpected(std::move(consumed.error()));
    if (*consumed) {
        auto notified = primaryScript_.invoke("notifyResourceConsumed", resourceName, amount);
        if (!notified && !notified.error().is<LuaScriptError>())
            return std::unexpected(std::move(notified.error()));
    }
    return *consumed;
}

std::expected<bool, StarException>
StatusController::over_consume_resource(String const& resourceName, float amount) {
    auto consumed = statCollection_->over_consume_resource(resourceName, amount);
    if (!consumed)
        return std::unexpected(std::move(consumed.error()));
    if (*consumed) {
        auto notified = primaryScript_.invoke("notifyResourceConsumed", resourceName, amount);
        if (!notified && !notified.error().is<LuaScriptError>())
            return std::unexpected(std::move(notified.error()));
    }
    return *consumed;
}

std::expected<bool, StarException>
StatusController::resource_locked(String const& resourceName) const {
    return statCollection_->resource_locked(resourceName);
}

std::expected<void, StarException> StatusController::set_resource_locked(String const& resourceName,
                                                                         bool locked) {
    return statCollection_->set_resource_locked(resourceName, locked);
}

std::expected<void, StarException> StatusController::reset_resource(String const& resourceName) {
    return statCollection_->reset_resource(resourceName);
}

std::expected<void, StarException> StatusController::reset_all_resources() {
    return statCollection_->reset_all_resources();
}

std::expected<std::optional<float>, StarException>
StatusController::resource_max(String const& resourceName) const {
    return statCollection_->resource_max(resourceName);
}

std::expected<std::optional<float>, StarException>
StatusController::resource_percentage(String const& resourceName) const {
    return statCollection_->resource_percentage(resourceName);
}

std::expected<float, StarException>
StatusController::set_resource_percentage(String const& resourceName, float resourcePercentage) {
    return statCollection_->set_resource_percentage(resourceName, resourcePercentage);
}

std::expected<float, StarException>
StatusController::modify_resource_percentage(String const& resourceName, float resourcePercentage) {
    return statCollection_->modify_resource_percentage(resourceName, resourcePercentage);
}

std::expected<JsonArray, StarException>
StatusController::persistent_effects_json(String const& statEffectCategory) const {
    if (auto category = persistentEffects_.find_ref(statEffectCategory))
        return encode_persistent_effects_(category->get());
    return JsonArray{};
}

std::expected<JsonArray, StarException>
StatusController::encode_persistent_effects_(PersistentEffectCategory const& category) {
    JsonArray effects;
    effects.reserve(category.statModifiers.size() + category.uniqueEffects.size());
    for (auto const& modifier : category.statModifiers) {
        auto json = json_from_stat_modifier(modifier);
        if (!json)
            return std::unexpected(std::move(json.error()));
        effects.push_back(std::move(*json));
    }
    // FlatHashMap copies bucket positions verbatim, so borrowing the keys
    // preserves the order of the old Lua category snapshot and of disk saves.
    for (auto const& name : category.uniqueEffects.key_view())
        effects.emplace_back(name);
    return effects;
}

std::expected<void, StarException>
StatusController::add_persistent_effect(String const& statusEffectCategory,
                                        PersistentStatusEffect const& persistentEffect) {
    return apply_persistent_effects_(statusEffectCategory,
                                     std::views::single(std::cref(persistentEffect)), false);
}

std::expected<void, StarException>
StatusController::add_persistent_effects(String const& statusEffectCategory,
                                         List<PersistentStatusEffect> const& effectList) {
    return apply_persistent_effects_(statusEffectCategory, effectList, false);
}

std::expected<void, StarException>
StatusController::set_persistent_effects(String const& statusEffectCategory,
                                         List<PersistentStatusEffect> const& effectList) {
    return apply_persistent_effects_(statusEffectCategory, effectList, true);
}

template <typename Callback, typename Component>
concept status_component_callback = requires(Callback& callback, Component const& component) {
    { callback(component) } -> std::same_as<bool>;
};

template <typename EffectsType>
std::expected<void, StarException>
StatusController::apply_persistent_effects_(String const& categoryName, EffectsType const& effects,
                                            bool replace)
requires(std::same_as<EffectsType, StringList> ||
         std::same_as<EffectsType, List<PersistentStatusEffect>> ||
         std::same_as<EffectsType, SinglePersistentEffect>)
{
    if (replace && effects.empty()) {
        if (auto removed = persistentEffects_.try_extract_value(categoryName)) {
            if (removed->modifierEffectsGroupId)
                statCollection_->remove_stat_modifier_group(*removed->modifierEffectsGroupId);
        } else if (persistentEffectsCurrent_) {
            return {};
        }
        return update_persistent_unique_effects_();
    }

    auto visit = [&]<status_component_callback<StatModifier> Modifier,
                     status_component_callback<String> Name>(Modifier&& modifier, Name&& name) {
        for (auto const& entry : effects) {
            if constexpr (std::same_as<EffectsType, StringList>) {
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

    auto& category = persistentEffects_[categoryName];
    if (replace && category.modifierEffectsGroupId && persistentEffectsCurrent_) {
        for (bool& seen : category.uniqueEffects.value_view())
            seen = false;
        std::size_t modifiers = 0, names = 0;
        bool equal = visit(
            [&](StatModifier const& modifier) {
                return modifiers < category.statModifiers.size() &&
                       category.statModifiers[modifiers++] == modifier;
            },
            [&](String const& name) {
                auto seen = category.uniqueEffects.find_ref(name);
                if (!seen)
                    return false;
                if (!std::exchange(seen->get(), true))
                    ++names;
                return true;
            });
        if (equal && modifiers == category.statModifiers.size() &&
            names == category.uniqueEffects.size())
            return {};
    }

    // A wide native fold may fail to acquire its execution domain. Build
    // the list that the group will own first; leave the Lua/disk category
    // and its unique-effect order untouched until the join succeeds.
    auto upper = (replace ? 0 : category.statModifiers.size()) + std::ranges::size(effects);
    bool staged = !std::same_as<EffectsType, StringList> && StatSet::large_group(upper);
    if (staged) {
        List<StatModifier> pending;
        pending.reserve(upper);
        if (!replace)
            pending.append_range(category.statModifiers);
        visit(
            [&](StatModifier const& modifier) {
                pending.push_back(modifier);
                return true;
            },
            [](String const&) { return true; });
        auto batches = root_.simulation_batches();
        if (category.modifierEffectsGroupId) {
            auto result = statCollection_->set_stat_modifier_group(*category.modifierEffectsGroupId,
                                                                    std::move(pending), batches);
            if (!result)
                return result;
        } else {
            auto id = statCollection_->add_stat_modifier_group(std::move(pending), batches);
            if (!id) {
                persistentEffects_.remove(categoryName);
                return std::unexpected(std::move(id.error()));
            }
            category.modifierEffectsGroupId = *id;
        }
    } else if (!category.modifierEffectsGroupId) {
        auto id = statCollection_->add_stat_modifier_group();
        if (!id)
            return std::unexpected(std::move(id.error()));
        category.modifierEffectsGroupId = *id;
    }
    persistentEffectsCurrent_ = false;
    if (replace) {
        category.statModifiers.clear();
        category.uniqueEffects.clear();
    }
    visit(
        [&](StatModifier const& modifier) {
            category.statModifiers.push_back(modifier);
            return true;
        },
        [&](String const& name) {
            category.uniqueEffects.try_emplace(name, false);
            return true;
        });
    if (!staged) {
        if (auto set = statCollection_->set_stat_modifier_group(*category.modifierEffectsGroupId,
                                                                category.statModifiers);
            !set)
            return std::unexpected(std::move(set.error()));
    }
    return update_persistent_unique_effects_();
}

std::expected<void, StarException>
StatusController::clear_persistent_effects(String const& statusEffectCategory) {
    return set_persistent_effects(statusEffectCategory, {});
}

std::expected<void, StarException> StatusController::clear_all_persistent_effects() {
    for (auto const& category : persistentEffects_.keys()) {
        if (auto result = clear_persistent_effects(category); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

namespace {

constexpr float DURATION_STEP = 0.01f;
// The float conversion of INT64_MAX rounds up to 2^63. Exclude that endpoint
// before dividing by the step, including when forwarding a decoded peer value.
constexpr float DURATION_LIMIT = 0x1p63f * DURATION_STEP;

// As in is_finite, keep the bit test behind a reference boundary: optimized
// builds assume floating-point arguments are never NaN or infinite.
[[gnu::noinline]] std::partial_ordering duration_range(float const& value) {
    static_assert(std::numeric_limits<float>::is_iec559);
    constexpr auto LIMIT = std::bit_cast<std::uint32_t>(DURATION_LIMIT);
    auto bits = std::bit_cast<std::uint32_t>(value);
    auto magnitude = bits & 0x7fffffffu;
    if (magnitude > 0x7f800000u)
        return std::partial_ordering::unordered;
    // The negative endpoint is representable, the positive one is not.
    if (bits & 0x80000000u)
        return magnitude > LIMIT ? std::partial_ordering::less : std::partial_ordering::equivalent;
    return magnitude >= LIMIT ? std::partial_ordering::greater : std::partial_ordering::equivalent;
}

float capped_duration() {
    return std::nextafter(DURATION_LIMIT, 0.0f);
}

std::string effect_detail(std::string_view operation, std::string_view name, float duration,
                          float maximum, std::optional<EntityId> source) {
    return Star::format("{} '{}' (duration={}, maxDuration={}, sourceEntityId={})", operation, name,
                        duration, maximum, source ? std::to_string(*source) : "owner");
}

StarException with_effect_detail(StarException error, std::string detail,
                                 std::shared_ptr<AssetOrigin const> const& origin,
                                 EntityTrace const& trace = {}) {
    auto summary = *error.diagnostic_summary();
    if (!summary.triggers)
        summary.triggers = trace;
    if (summary.operation.empty())
        summary.operation = detail;
    if (origin) {
        auto provider = origin->provider_diagnostic();
        detail += Star::format("\n  Status effect: {} from {}", origin->path, provider);
        if (summary.asset.empty()) {
            summary.asset = origin->path.utf8();
            summary.assetProvider = std::move(provider);
        }
    }
    return std::move(error).with_context(std::move(detail)).with_summary(std::move(summary));
}

// Only an omitted source guarantees the owner. Explicit IDs may be stale by
// the time damage arrives; retain any live shooter identity from the caller.
EntityTraceScope effect_source(std::optional<std::reference_wrapper<Entity>> const& owner,
                               std::optional<EntityId> sourceId, UniqueStatusEffect const& name) {
    if (owner && !sourceId)
        return EntityTraceScope(owner->get(), "statusEffect", name.utf8());
    return EntityTraceScope(sourceId.value_or(NULL_ENTITY_ID), "statusEffect", name.utf8());
}

}  // namespace

std::expected<std::optional<float>, StarException>
StatusController::checked_duration_(float value, float maximum,
                                    UniqueStatusEffectConfig const& definition,
                                    std::optional<EntityId> source, std::string_view operation) {
    auto const sign = duration_range(value);
    if (sign == std::partial_ordering::equivalent)
        return value;

    // NaN is not a request to expire or to grant a permanent effect. A negative
    // overflow expires normally; positive overflow remains a removable lease.
    bool const ignored = sign == std::partial_ordering::unordered;
    std::optional<float> result;
    if (!ignored)
        result = sign > 0 ? capped_duration() : 0.0f;

    // A held item may renew every tick. Retain only a bounded set of failures,
    // never a reference to the applying script, entity or catalog definition.
    if (durationWarnings_.size() < 32 &&
        !std::ranges::any_of(durationWarnings_, [&](DurationWarning const& warning) {
            return warning.operation == operation && warning.sign == sign &&
                   warning.source == source && warning.name == definition.name;
        })) {
        auto frame = effect_source(parentEntity_, source, definition.name);
        auto diagnostic =
            with_effect_detail(StarException(ignored ? "Ignored NaN status effect duration"
                                                     : Star::format("Clamped status effect "
                                                                    "duration to {}",
                                                                    *result),
                                             false),
                               effect_detail(operation, definition.name.utf8(), value, maximum,
                                             source),
                               definition.origin);
        if (parentEntity_)
            diagnostic =
                with_entity_context(std::move(diagnostic), parentEntity_->get(), operation);
        else
            diagnostic = with_entity_trace(std::move(diagnostic));
        if (auto logged = root_.logger().warn_exception("Status effect duration", diagnostic);
            !logged)
            return std::unexpected(std::move(logged.error()));
        durationWarnings_.push_back({definition.name, source, operation, sign});
    }
    return result;
}

std::expected<void, StarException>
StatusController::add_ephemeral_effect(EphemeralStatusEffect const& effect,
                                       std::optional<EntityId> sourceEntityId) {
    if (auto existing = uniqueEffects_.find_ref(effect.uniqueEffect)) {
        auto& instance = *existing->get();
        auto& metadata = *instance.metadata;
        if (metadata.duration) {
            auto value = effect.duration.value_or(instance.definition.defaultDuration);
            auto checked = checked_duration_(value, metadata.maxDuration.get(), instance.definition,
                                             sourceEntityId, "refreshEphemeralEffect");
            if (!checked)
                return std::unexpected(std::move(checked.error()));
            if (!*checked)
                return {};
            float duration = **checked;
            if (duration > *metadata.duration) {
                if (metadata.sourceEntityId.get() != sourceEntityId) {
                    auto source =
                        effect_source(parentEntity_, sourceEntityId, instance.definition.name);
                    metadata.trace = capture_entity_trace();
                }
                // A later application may reuse the same numeric source ID.
                instance.operation = OperationScope::capture();
                metadata.sourceEntityId.set(sourceEntityId);
                metadata.duration = duration;
            }
            metadata.maxDuration.set(std::max(metadata.maxDuration.get(), duration));
        }
        return {};
    }
    auto added = add_unique_effect_(effect.uniqueEffect, true, effect.duration, sourceEntityId);
    if (!added)
        return std::unexpected(std::move(added.error()));
    return {};
}

std::expected<void, StarException>
StatusController::add_ephemeral_effects(List<EphemeralStatusEffect> const& effectList,
                                        std::optional<EntityId> sourceEntityId) {
    for (auto const& effect : effectList) {
        if (auto result = add_ephemeral_effect(effect, sourceEntityId); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<bool, StarException>
StatusController::remove_ephemeral_effect(UniqueStatusEffect const& effect) {
    if (auto instance = uniqueEffects_.find_ref(effect);
        instance && instance->get()->metadata->duration) {
        if (auto result = remove_unique_effect_(instance->get()); !result)
            return std::unexpected(std::move(result.error()));
        return true;
    }
    return false;
}

std::expected<void, StarException> StatusController::clear_ephemeral_effects() {
    for (auto effects = effect_snapshot_(); auto const& instance : effects->members) {
        if (instance->active && instance->metadata->duration)
            if (auto result = remove_unique_effect_(instance); !result)
                return std::unexpected(std::move(result.error()));
    }
    return {};
}

bool StatusController::applies_environment_status_effects() const {
    return appliesEnvironmentStatusEffects_;
}

void StatusController::set_applies_environment_status_effects(
    bool appliesEnvironmentStatusEffects) {
    appliesEnvironmentStatusEffects_ = appliesEnvironmentStatusEffects;
}

ActiveUniqueStatusEffectSummary StatusController::active_unique_status_effect_summary() const {
    ActiveUniqueStatusEffectSummary summary;
    summary.reserve(uniqueEffectMetadata_.net_element_count());
    uniqueEffectMetadata_.for_each_net_element([&](UniqueEffectMetadata const& metadata) {
        float progress = 1.0f;
        if (metadata.duration) {
            float maxDuration = metadata.maxDuration.get();
            progress = maxDuration > 0.0f ? *metadata.duration / maxDuration : 0.0f;
        }
        if (metadata.name)
            summary.emplace_back(*metadata.name, progress);
        else
            summary.emplace_back(UniqueStatusEffect{}, progress);
    });
    return summary;
}

bool StatusController::unique_status_effect_active(String const& name) const {
    return uniqueEffectMetadata_.any_net_element(
        [&](UniqueEffectMetadata const& metadata) { return metadata.name == name; });
}

bool StatusController::any_unique_status_effect_active(StringSet const& names) const {
    return !names.empty() &&
           uniqueEffectMetadata_.any_net_element([&](UniqueEffectMetadata const& metadata) {
               return metadata.name && names.contains(*metadata.name);
           });
}

const Directives& StatusController::primary_directives() const {
    return primaryDirectives_;
}

void StatusController::set_primary_directives(Directives const& directives) {
    if (primaryDirectives_ != directives ||
        primaryDirectives_.script_source() != directives.script_source())
        parentDirectivesDirty_ = true;
    primaryDirectives_ = directives;
}

std::expected<List<DamageNotification>, StarException>
StatusController::apply_damage_request(DamageRequest const& request) {
    performance::Span timing(performance::Metric::DamageRequestStatus);
    auto const allocations = performance::ENABLED ? performance::gAllocations : 0;
    auto const stats = performance::ENABLED && performance::gMetricTotals
                           ? performance::gMetricTotals->combat.statRecomputes
                           : 0;
    auto record = make_scope_exit([&] {
        if (performance::ENABLED && performance::gMetricTotals) {
            auto& work = performance::gMetricTotals->combat;
            work.requestAllocations += performance::gAllocations - allocations;
            work.requestRecomputes += work.statRecomputes - stats;
        }
    });
    EntityTraceScope source(request.sourceEntityId, "applyDamageRequest",
                            request.damageSourceKind.utf8());
    auto notifications =
        primaryScript_.invoke<List<DamageNotification>>("applyDamageRequest", request);
    if (!notifications) {
        if (notifications.error().is<LuaScriptError>())
            return List<DamageNotification>{};
        return std::unexpected(with_entity_trace(std::move(notifications.error())));
    }
    if (*notifications) {
        for (auto const& notification : **notifications)
            recentDamageTaken_.push_back(notification);
        return std::move(**notifications);
    }
    return List<DamageNotification>{};
}

std::optional<ActorDamageResponse>
ActorDamageResponse::prepare(List<DamageNotification> const& notifications) {
    float lost = 0.0f;
    for (auto const& notification : notifications)
        lost += notification.healthLost;
    if (lost > 0.0f)
        return ActorDamageResponse{lost};
    return std::nullopt;
}

std::expected<void, StarException> ActorDamageResponse::notify(LuaActorScript& script,
                                                               DamageRequest const& request) const {
    performance::Span timing(performance::Metric::DamageActorHook);
    auto result = recover_lua_script_error(
        script.invoke("damage", JsonObject{{"sourceId", request.sourceEntityId},
                                           {"damage", healthLost},
                                           {"sourceDamage", request.damage},
                                           {"sourceKind", request.damageSourceKind}}));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

void StatusController::hit_other(EntityId targetId, DamageRequest const& request) {
    if (recentHitsGiven_.history_limit() == 0)
        recentHitsGiven_.tick();
    else
        recentHitsGiven_.push_back({targetId, request});
}

void StatusController::damaged_other(DamageNotification const& notification) {
    recentDamageGiven_.push_back(notification);
}

List<DamageNotification> StatusController::pull_self_damage_notifications() {
    return std::exchange(pendingSelfDamageNotifications_, {});
}

std::expected<void, StarException>
StatusController::apply_self_damage_request(DamageRequest const& request) {
    EntityTraceScope selfDamage("selfDamage");
    auto notifications = apply_damage_request(request);
    if (!notifications)
        return std::unexpected(std::move(notifications.error()));
    if (pendingSelfDamageNotifications_.empty())
        pendingSelfDamageNotifications_ = std::move(*notifications);
    else
        pendingSelfDamageNotifications_.append_range(std::move(*notifications));
    return {};
}

std::expected<StatusController::DamageHistory, StarException>
StatusController::damage_taken_since(std::uint64_t since) const {
    return recentDamageTaken_.transform_since<Json>(since,
                                                    [](DamageNotification const& notification) {
                                                        return notification.to_json();
                                                    });
}

std::expected<StatusController::DamageHistory, StarException>
StatusController::inflicted_hits_since(std::uint64_t since) const {
    return recentHitsGiven_.transform_since<Json>(since,
                                                  [](std::pair<EntityId, DamageRequest> const& hit)
                                                      -> std::expected<Json, StarException> {
                                                      auto json = hit.second.to_json();
                                                      if (!json)
                                                          return std::unexpected(
                                                              std::move(json.error()));
                                                      return json->set("targetEntityId", hit.first);
                                                  });
}

std::expected<StatusController::DamageHistory, StarException>
StatusController::inflicted_damage_since(std::uint64_t since) const {
    return recentDamageGiven_.transform_since<Json>(since,
                                                    [](DamageNotification const& notification) {
                                                        return notification.to_json();
                                                    });
}

std::expected<void, StarException>
StatusController::init(Entity& parentEntity, ActorMovementController& movementController) {
    if (auto result = uninit(); !result)
        return std::unexpected(std::move(result.error()));

    parentEntity_ = std::ref(parentEntity);
    movementController_ = std::ref(movementController);

    if (parentEntity_->get().is_master()) {
        // A reused controller may still hold a replica's published directives.
        parentDirectivesDirty_ = true;
        auto effects = effect_snapshot_();
        runEffectScripts_ = true;
        if (auto result = init_primary_script_(); !result)
            return std::unexpected(std::move(result.error()));
        for (auto const& instance : effects->members) {
            if (!instance->active || !instance->script)
                continue;
            auto result =
                dispatch_effect_(*instance, [&] { return init_unique_effect_script_(*instance); });
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }

    environmentStatusEffectUpdateTimer_.reset();
    return {};
}

std::expected<void, StarException> StatusController::uninit() {
    std::optional<StarException> error;
    runEffectScripts_ = false;
    for (auto effects = effect_snapshot_(); auto const& instance : effects->members) {
        if (instance->active && instance->script) {
            auto result = uninit_unique_effect_script_(*instance);
            if (!result && !error)
                error = std::move(result.error());
        }
    }
    auto primary = uninit_primary_script_();
    if (!primary && !error)
        error = std::move(primary.error());
    recentHitsGiven_.reset();
    recentDamageGiven_.reset();
    recentDamageTaken_.reset();
    parentEntity_.reset();
    movementController_.reset();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void StatusController::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    netGroup_.init_net_version(version);
}

std::expected<void, StarException> StatusController::net_store(DataStream& ds,
                                                               NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    return netGroup_.net_store(ds, rules);
}

std::expected<void, StarException> StatusController::net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    if (auto result = clear_all_persistent_effects(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = clear_ephemeral_effects(); !result)
        return std::unexpected(std::move(result.error()));
    parentDirectivesDirty_ = true;
    return netGroup_.net_load(ds, rules);
}

std::expected<void, StarException>
StatusController::enable_net_interpolation(float extrapolationHint) {
    return netGroup_.enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> StatusController::disable_net_interpolation() {
    return netGroup_.disable_net_interpolation();
}

std::expected<void, StarException> StatusController::tick_net_interpolation(float dt) {
    return netGroup_.tick_net_interpolation(dt);
}

std::expected<bool, StarException>
StatusController::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                  NetCompatibilityRules rules) const {
    return netGroup_.write_net_delta(ds, fromVersion, rules);
}

std::expected<void, StarException> StatusController::read_net_delta(DataStream& ds,
                                                                    float interpolationTime,
                                                                    NetCompatibilityRules rules) {
    return netGroup_.read_net_delta(ds, interpolationTime, rules);
}

std::expected<void, StarException> StatusController::blank_net_delta(float interpolationTime) {
    return netGroup_.blank_net_delta(interpolationTime);
}

std::expected<void, StarException> StatusController::Component::tick_master(float dt) const {
    performance::Span statusTiming(performance::Metric::StatusUpdate);
    auto before = performance::ENABLED ? performance::gAllocations : 0;
    resources().tick_master(dt);
    auto result = owner_.get().tick_effects_(dt);
    if (performance::ENABLED && performance::gMetricTotals)
        performance::gMetricTotals->status.allocations += performance::gAllocations - before;
    return result;
}

std::expected<void, StarException> StatusController::tick_effects_(float dt) {
    recentHitsGiven_.tick();
    recentDamageGiven_.tick();
    recentDamageTaken_.tick();
    auto checkpoint = performance::ENABLED ? performance::gAllocations : 0;
    auto account = [&](auto field) {
        if (performance::ENABLED && performance::gMetricTotals)
            performance::gMetricTotals->status.*field +=
                performance::gAllocations - std::exchange(checkpoint, performance::gAllocations);
    };
    bool immersed =
        movementController_->get().liquid_percentage() > minimumLiquidStatusEffectPercentage_;
    bool statusImmune = immersed && stat_positive("statusImmunity");
    if (immersed && !statusImmune) {
        auto database = root_.content().get<LiquidsDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        if (auto settings = (*database)->liquid_settings(movementController_->get().liquid_id())) {
            for (auto const& value : settings->get().statusEffects) {
                auto effect = json_to_ephemeral_status_effect(value);
                if (!effect)
                    return std::unexpected(std::move(effect.error()));
                if (auto result = add_ephemeral_effect(*effect, {}); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    if (environmentStatusEffectUpdateTimer_.wrap_tick(root_.timing().time_step())) {
        if (performance::ENABLED && performance::gMetricTotals)
            ++performance::gMetricTotals->status.environmentPolls;
        // Liquid application may have changed immunity. On a wet tick retain
        // the pre-application decision shared by all environmental sources.
        if (!immersed)
            statusImmune = stat_positive("statusImmunity");
        auto world = parentEntity_->get().world();
        if (!world)
            return std::unexpected(std::move(world.error()));
        List<PersistentStatusEffect> entityEffects;
        if (!statusImmune) {
            auto collisionBody = movementController_->get().collision_body();
            auto collect =
                [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                auto source = as_ref<StatusEffectEntity>(*entity);
                if (!source)
                    return {};
                if (performance::ENABLED && performance::gMetricTotals)
                    ++performance::gMetricTotals->status.sources;
                auto area = source->get().status_effect_area();
                area.translate(source->get().position());
                auto intersects = world->get().geometry().poly_intersects_poly(area, collisionBody);
                if (!intersects)
                    return std::unexpected(std::move(intersects.error()));
                if (*intersects) {
                    auto effects = source->get().status_effects();
                    if (!effects)
                        return std::unexpected(std::move(effects.error()));
                    entityEffects.append_range(std::move(*effects));
                }
                return {};
            };
            auto visited = world->get().for_each_status_source(collisionBody.bounding_box(),
                                                               std::ref(collect));
            if (!visited)
                return std::unexpected(std::move(visited.error()));
        }
        if (auto result = set_persistent_effects("entities", entityEffects); !result)
            return std::unexpected(std::move(result.error()));
        if (!statusImmune && appliesEnvironmentStatusEffects_) {
            auto values = world->get().environment_status_effects(parentEntity_->get().position());
            if (!values)
                return std::unexpected(std::move(values.error()));
            if (auto applied = apply_persistent_effects_("environment", *values, true); !applied)
                return std::unexpected(std::move(applied.error()));
        } else if (auto cleared = clear_persistent_effects("environment"); !cleared) {
            return std::unexpected(std::move(cleared.error()));
        }
        if (!statusImmune && appliesWeatherStatusEffects_) {
            auto values = world->get().weather_status_effects(parentEntity_->get().position());
            if (!values)
                return std::unexpected(std::move(values.error()));
            for (auto& name : *values) {
                if (auto added = add_ephemeral_effect({std::move(name), {}}, {}); !added)
                    return std::unexpected(std::move(added.error()));
            }
        }
    }
    using Work = performance::MetricTotals::StatusWork;
    account(&Work::environmentAllocations);
    if (!primaryScript_.scripts().empty()) {
        auto primary = primaryScript_.update(primaryScript_.update_dt(dt));
        if (!primary && !primary.error().is<LuaScriptError>())
            return std::unexpected(std::move(primary.error()));
    }
    account(&Work::primaryAllocations);
    if (!uniqueEffects_.empty()) {
        auto const& schedule = effect_snapshot_();
        bool sleeping = schedule->sleeping(statCollection_->modifier_revision());
        if (performance::ENABLED && performance::gMetricTotals) {
            auto& work = performance::gMetricTotals->status;
            work.effects += schedule->members.size();
            work.timers += schedule->timerCount;
            work.scripts += schedule->scriptCount;
            if (sleeping)
                work.sleepingEffects += schedule->members.size();
        }
        if (!sleeping) {
            auto effects = schedule;
            if (auto updated = effects->tick(*this, dt); !updated)
                return updated;
        }
    }
    account(&Work::effectAllocations);
    if (parentDirectivesDirty_) {
        DirectivesGroup directives;
        directives.append(primaryDirectives_);
        for (auto const& entry : uniqueEffects_)
            directives.append(entry.second->parentDirectives);
        // An identical value can now come from a different local effect. Keep
        // the new sources without publishing a network change for them.
        parentDirectives_.update([&](DirectivesGroup& current) {
            bool changed = current != directives;
            current = std::move(directives);
            return changed;
        });
        parentDirectivesDirty_ = false;
    }
    return update_animators_(dt);
}

std::expected<void, StarException> StatusController::EffectSnapshot::tick(StatusController& owner,
                                                                          float dt) const {
    // Keep the actual float subtraction at its original point. An absolute
    // deadline would change both rounding and what the next script observes.
    auto firstDue = members.size();
    auto advance = [&](Update const& update) {
        auto& remaining = *update.timer.get();
        remaining -= dt;
        if (remaining <= 0.0f)
            firstDue = std::min(firstDue, update.member);
    };
    if (!scriptCount) {
        // Every update is an armed timer. No callback can change membership
        // or disarm one before the expiry pass.
        for (auto const& update : updates)
            advance(update);
    } else {
        for (auto const& update : updates) {
            auto const& instance = members[update.member];
            if (!instance->active)
                continue;
            if (instance->script) {
                auto updated = owner.dispatch_effect_(*instance, [&] {
                    auto& script = *instance->script;
                    return script.update(script.update_dt(dt));
                });
                // The component has already logged and disabled a failing script.
                if (!updated && !updated.error().is<LuaScriptError>())
                    return std::unexpected(std::move(updated.error()));
            }
            if (instance->active && update.timer.get())
                advance(update);
        }
    }

    if (expiry.empty())
        return {};
    auto revision = owner.statCollection_->modifier_revision();
    bool checkStats = checkedModifiers != revision;
    if (std::exchange(owner.expiryRequested_, false) || checkStats)
        firstDue = 0;
    if (firstDue == members.size())
        return {};

    // The first expiry can change every later decision. Start at the first
    // candidate, then re-read live timers and blockers in snapshot order.
    bool immune = checkStats && timerCount && owner.stat_positive("statusImmunity");
    auto next = firstDue ? std::ranges::lower_bound(expiry, firstDue) : expiry.begin();
    for (; next != expiry.end(); ++next) {
        auto const& instance = members[*next];
        if (!instance->active)
            continue;
        auto duration = instance->metadata->duration;
        auto const& blocker = instance->definition.blockingStat;
        if ((duration && (*duration <= 0.0f || immune)) ||
            (checkStats && blocker && owner.stat_positive(*blocker))) {
            if (auto result = owner.remove_unique_effect_(instance); !result)
                return result;
            if (instance->script) {
                auto current = owner.statCollection_->modifier_revision();
                if (current != revision) {
                    revision = current;
                    checkStats = true;
                    immune = timerCount && owner.stat_positive("statusImmunity");
                }
            }
        }
    }
    // Any removal invalidated the owner's snapshot; only an unchanged
    // membership can reuse this negative immunity/blocker check.
    checkedModifiers = revision;
    return {};
}

std::expected<void, StarException> StatusController::tick_slave(float dt) {
    return update_animators_(dt);
}

const DirectivesGroup& StatusController::parent_directives() const {
    return parentDirectives_.get();
}

std::expected<NetworkedAnimator::LayeredDrawables, StarException>
StatusController::layered_drawables(float interpolation) const {
    NetworkedAnimator::LayeredDrawables output;
    auto visited = effectAnimators_.try_for_each_net_element([&](EffectAnimator const& animator) {
        auto sample = animator.animator->sample(interpolation);
        return sample.append_layered_drawables(output, movementController_->get().position(),
                                               animator.includeBack);
    });
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    return output;
}

std::expected<void, StarException>
StatusController::append_light_sources(List<LightSource>& lights, float interpolation) const {
    auto firstLight = lights.size();
    auto rollback = make_scope_exit([&] { lights.resize(firstLight); });
    auto visited = effectAnimators_.try_for_each_net_element([&](EffectAnimator const& animator) {
        auto sample = animator.animator->sample(interpolation);
        return sample.append_light_sources(lights, movementController_->get().position());
    });
    if (!visited)
        return visited;
    rollback.release();
    return {};
}

std::expected<List<OverheadBar>, StarException> StatusController::overhead_bars() {
    auto json = primaryScript_.invoke<JsonArray>("overheadBars");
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
    return toolUsageSuppressed_.get();
}

List<std::shared_ptr<AudioInstance>> StatusController::pull_new_audios() {
    List<std::shared_ptr<AudioInstance>> newAudios;
    effectAnimators_.for_each_net_element([&](EffectAnimator& animator) {
        newAudios.append_range(animator.dynamicTarget.pull_new_audios());
    });
    return newAudios;
}

List<Particle> StatusController::pull_new_particles() {
    List<Particle> newParticles;
    effectAnimators_.for_each_net_element([&](EffectAnimator& animator) {
        newParticles.append_range(animator.dynamicTarget.pull_new_particles());
    });
    return newParticles;
}

MessageResponseResult StatusController::receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args) {
    auto result = primaryScript_.handle_message(message, localMessage, args);
    if (!result) {
        if (!result.error().is<LuaScriptError>())
            return std::unexpected(std::move(result.error()));
        result = std::optional<ChainableJsonMessageResponse>{};
    }
    for (auto effects = effect_snapshot_(); auto const& instance : effects->members) {
        if (!instance->active || !instance->script)
            continue;
        // A new message is an operation by its sender, not by the applier.
        auto sender = OperationScope::capture();
        auto response = dispatch_effect_(*instance, [&] {
            OperationScope operation(sender);
            return instance->script->handle_message(message, localMessage, args);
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
StatusController::EffectAnimator::create(Root& root, String config, bool includeBack) {
    auto animator = NetworkedAnimator::create(root, config);
    auto result = std::make_shared<EffectAnimator>(root);
    if (animator) {
        result->animationConfig = std::move(config);
        result->includeBack = includeBack;
    } else {
        if (!recoverable_content_error<NetworkedAnimatorException, MapException>(animator.error()))
            return std::unexpected(std::move(animator.error()));
        if (auto logged = root.logger().warn_exception(
                "Skipping status animation",
                animator.error().with_context(Star::format("Status animation '{}'", config)));
            !logged)
            return std::unexpected(std::move(logged.error()));
        // Keep the script binding. A null config tells peers to construct the
        // same empty animator; a received animator must still decode strictly.
        animator = NetworkedAnimator::create(root);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
    }
    result->animator = std::move(*animator);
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
    if (auto result = ds.write(animationConfig); !result)
        return std::unexpected(std::move(result.error()));
    if (rules.supports_effect_animator_back()) {
        if (auto result = ds.write(includeBack); !result)
            return std::unexpected(std::move(result.error()));
    }
    return animator->net_store(ds, rules);
}

std::expected<void, StarException>
StatusController::EffectAnimator::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    if (auto result = ds.read(animationConfig); !result)
        return std::unexpected(std::move(result.error()));
    if (rules.supports_effect_animator_back()) {
        if (auto result = ds.read(includeBack); !result)
            return std::unexpected(std::move(result.error()));
    } else {
        includeBack = false;
    }
    auto created = animationConfig ? NetworkedAnimator::create(root, *animationConfig)
                                   : NetworkedAnimator::create(root);
    if (!created)
        return std::unexpected(std::move(created.error()));
    animator = std::move(*created);
    return animator->net_load(ds, rules);
}

std::expected<void, StarException>
StatusController::EffectAnimator::enable_net_interpolation(float extrapolationHint) {
    return animator->enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> StatusController::EffectAnimator::disable_net_interpolation() {
    return animator->disable_net_interpolation();
}

std::expected<void, StarException>
StatusController::EffectAnimator::tick_net_interpolation(float dt) {
    return animator->tick_net_interpolation(dt);
}

std::expected<bool, StarException>
StatusController::EffectAnimator::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                                  NetCompatibilityRules rules) const {
    return animator->write_net_delta(ds, fromVersion, rules);
}

std::expected<void, StarException>
StatusController::EffectAnimator::read_net_delta(DataStream& ds, float interpolationTime,
                                                 NetCompatibilityRules rules) {
    return animator->read_net_delta(ds, interpolationTime, rules);
}

std::expected<void, StarException>
StatusController::EffectAnimator::blank_net_delta(float interpolationTime) {
    return animator->blank_net_delta(interpolationTime);
}

StatusController::UniqueEffectMetadata::UniqueEffectMetadata() {
    durationNetState.set_fixed_point_base(DURATION_STEP);
    durationNetState.set_interpolator(lerp<float, float>);
}

std::expected<std::shared_ptr<StatusController::UniqueEffectMetadata>, StarException>
StatusController::UniqueEffectMetadata::create(std::optional<UniqueStatusEffect> name,
                                               std::optional<float> duration,
                                               std::optional<EntityId> sourceId) {
    auto result = std::make_shared<UniqueEffectMetadata>();
    if (auto registered = result->add_net_element(result->durationNetState); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = result->add_net_element(result->maxDuration); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = result->add_net_element(result->sourceEntityId); !registered)
        return std::unexpected(std::move(registered.error()));
    result->name = std::move(name);
    result->duration = duration;
    result->maxDuration.set(duration.value_or(0.0f));
    result->sourceEntityId.set(sourceId);
    return result;
}

std::expected<void, StarException>
StatusController::UniqueEffectMetadata::net_store(DataStream& ds,
                                                  NetCompatibilityRules rules) const {
    if (auto stored = NetElementSyncGroup::net_store(ds, rules); !stored)
        return std::unexpected(write_error(std::move(stored.error()), "storeStatusEffect"));
    // Dynamic Add deltas also use this full record. An existing ID never changes its name.
    if (rules.supports_status_effect_names()) {
        if (auto stored = ds.write(name); !stored)
            return std::unexpected(write_error(std::move(stored.error()), "storeStatusEffect"));
    }
    return {};
}

std::expected<bool, StarException>
StatusController::UniqueEffectMetadata::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                                        NetCompatibilityRules rules) const {
    auto written = NetElementSyncGroup::write_net_delta(ds, fromVersion, rules);
    if (!written)
        return std::unexpected(write_error(std::move(written.error()), "writeStatusEffectDelta"));
    return *written;
}

StarException StatusController::UniqueEffectMetadata::write_error(StarException error,
                                                                  std::string_view stage) const {
    auto detail = effect_detail(stage, name ? std::string_view(name->utf8()) : "<unnamed>",
                                duration.value_or(-1.0f), maxDuration.get(), sourceEntityId.get());
    return with_effect_detail(std::move(error), std::move(detail), origin, trace);
}

std::expected<void, StarException>
StatusController::UniqueEffectMetadata::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (auto loaded = NetElementSyncGroup::net_load(ds, rules); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (rules.supports_status_effect_names()) {
        auto loadedName = ds.read<std::optional<UniqueStatusEffect>>();
        if (!loadedName)
            return std::unexpected(std::move(loadedName.error()));
        name = std::move(*loadedName);
    } else {
        name.reset();
    }
    return {};
}

std::expected<void, StarException>
StatusController::UniqueEffectMetadata::net_elements_need_load(bool) {
    auto remaining = durationNetState.get();
    if (remaining >= DURATION_LIMIT) {
        remaining = capped_duration();
        durationNetState.set(remaining);
    }
    duration = remaining >= 0.0f ? std::optional<float>(remaining) : std::nullopt;
    return {};
}

std::expected<void, StarException>
StatusController::UniqueEffectMetadata::net_elements_need_store() {
    durationNetState.set(duration ? *duration : -1.0f);
    return {};
}

std::expected<void, StarException> StatusController::update_animators_(float dt) {
    auto world = parentEntity_->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    if (effectAnimators_.net_element_count() == 0)
        return {};
    auto const server = world->get().is_server();
    return effectAnimators_.try_for_each_net_element(
        [&](EffectAnimator& animator) -> std::expected<void, StarException> {
            if (server)
                return animator.animator->update(dt, std::nullopt);
            auto updated = animator.animator->update(dt, std::ref(animator.dynamicTarget));
            if (!updated)
                return updated;
            animator.dynamicTarget.update_position(movementController_->get().position());
            return {};
        });
}

std::expected<void, StarException> StatusController::update_persistent_unique_effects_() {
    auto revision = ++persistentRevision_;
    persistentEffectsCurrent_ = false;
    Set<UniqueStatusEffect> active;
    List<UniqueStatusEffect> missing;
    auto promote = [&](UniqueEffectInstance& instance) {
        if (instance.metadata->duration) {
            instance.metadata->duration.reset();
            effectSnapshot_.reset();
        }
    };
    for (auto const& category : persistentEffects_) {
        for (auto const& name : category.second.uniqueEffects.key_view()) {
            if (!active.add(name))
                continue;
            if (auto existing = uniqueEffects_.find_ref(name))
                promote(*existing->get());
            else
                missing.push_back(name);
        }
    }
    // init and onExpire can synchronously reconcile a newer set of categories.
    for (auto const& name : missing) {
        if (auto existing = uniqueEffects_.find_ref(name)) {
            promote(*existing->get());
            continue;
        }
        auto added = add_unique_effect_(name, false, {}, {});
        if (!added)
            return std::unexpected(std::move(added.error()));
        if (revision != persistentRevision_)
            return {};
        if (!*added) {
            active.remove(name);
            for (auto&& category : persistentEffects_)
                category.second.uniqueEffects.remove(name);
        }
    }
    for (auto effects = effect_snapshot_(); auto const& instance : effects->members) {
        if (instance->active && !instance->metadata->duration &&
            !active.contains(instance->definition.name)) {
            if (auto result = remove_unique_effect_(instance); !result)
                return std::unexpected(std::move(result.error()));
            if (revision != persistentRevision_)
                return {};
        }
    }
    // A callback can retire a different required instance without changing a category.
    persistentEffectsCurrent_ = std::ranges::all_of(active, [&](String const& name) {
        auto live = uniqueEffects_.find_ref(name);
        return live && !live->get()->metadata->duration;
    });
    return {};
}

std::shared_ptr<StatusController::EffectSnapshot const> const&
StatusController::effect_snapshot_() {
    if (uniqueEffects_.empty()) {
        static auto const empty = std::make_shared<EffectSnapshot const>();
        return empty;
    }
    if (!effectSnapshot_) {
        auto snapshot = std::make_shared<EffectSnapshot>();
        snapshot->members.reserve(uniqueEffects_.size());
        for (auto const& instance : uniqueEffects_.value_view()) {
            auto index = snapshot->members.size();
            snapshot->members.push_back(instance);
            bool timed = instance->metadata->duration.has_value();
            bool blocked = instance->definition.blockingStat.has_value();
            if (timed || instance->script)
                snapshot->updates.push_back({std::ref(instance->metadata->duration), index});
            if (timed || blocked)
                snapshot->expiry.push_back(index);
            snapshot->scriptCount += instance->script.has_value();
            snapshot->timerCount += timed;
        }
        effectSnapshot_ = std::move(snapshot);
    }
    return effectSnapshot_;
}

template <status_effect_call CallType>
std::invoke_result_t<CallType&> StatusController::dispatch_effect_(UniqueEffectInstance& instance,
                                                                   CallType&& call) {
    OperationScope operation(instance.operation);
    EntityTraceScope trace(instance.metadata->trace);
    bool nested = std::exchange(instance.executing, true);
    auto result = call();
    instance.executing = nested;
    if (!result)
        result.error() = with_entity_trace(std::move(result.error()));
    // A self-removing script finishes its current native/Lua frame with its
    // original callbacks intact. Only the outermost caller performs teardown.
    if (!nested && !instance.active) {
        if (auto stopped = uninit_unique_effect_script_(instance); !stopped) {
            if (!result)
                return std::unexpected(
                    stopped.error().with_related(result.error(), "Effect callback failed"));
            return std::unexpected(std::move(stopped.error()));
        }
    }
    return result;
}

std::expected<bool, StarException>
StatusController::add_unique_effect_(UniqueStatusEffect const& effect, bool ephemeral,
                                     std::optional<float> duration,
                                     std::optional<EntityId> sourceId) {
    auto failed = [&](StarException error) {
        auto source = effect_source(parentEntity_, sourceId, effect);
        return std::unexpected(with_entity_trace(std::move(error)));
    };
    auto database = root_.content().get<StatusEffectDatabase>();
    if (!database)
        return failed(std::move(database.error()));
    std::optional<std::reference_wrapper<UniqueStatusEffectConfig const>> config;
    if (ephemeral) {
        auto required = (*database)->unique_effect_config(effect);
        if (!required)
            return failed(std::move(required.error()));
        config = *required;
    } else {
        config = (*database)->find_unique_effect(effect);
        if (!config) {
            if (auto logged =
                    root_.logger()
                        .warn("Unique status effect '{}' not found in status effect database",
                              effect);
                !logged)
                return failed(std::move(logged.error()));
            return false;
        }
    }
    auto const& definition = config->get();
    if ((ephemeral && stat_positive("statusImmunity")) ||
        (definition.blockingStat && stat_positive(*definition.blockingStat)))
        return false;
    if (ephemeral) {
        auto value = duration.value_or(definition.defaultDuration);
        auto checked = checked_duration_(value, value, definition, sourceId,
                                         duration ? "addEphemeralEffect" : "defaultDuration");
        if (!checked)
            return failed(std::move(checked.error()));
        if (!*checked)
            return false;
        duration = *checked;
    }
    auto metadata = UniqueEffectMetadata::create(effect, duration, sourceId);
    if (!metadata)
        return failed(std::move(metadata.error()));
    auto instance = std::make_shared<UniqueEffectInstance>(std::move(*database), definition,
                                                           std::move(*metadata));
    if (!definition.scripts.empty()) {
        auto& script = instance->script.emplace(root_);
        if (auto result = script.set_scripts(definition.scripts); !result)
            return failed(std::move(result.error()));
        script.set_update_delta(definition.scriptDelta);
    }
    if (definition.animationConfig) {
        auto animator =
            EffectAnimator::create(root_, *definition.animationConfig, definition.includeBack);
        if (!animator)
            return failed(std::move(animator.error()));
        instance->animator = std::move(*animator);
    }
    auto metadataId = uniqueEffectMetadata_.add_net_element(instance->metadata);
    if (!metadataId)
        return failed(std::move(metadataId.error()));
    instance->metadataId = *metadataId;
    if (instance->animator) {
        auto animatorId = effectAnimators_.add_net_element(instance->animator);
        if (!animatorId) {
            uniqueEffectMetadata_.remove_net_element(*metadataId);
            return failed(std::move(animatorId.error()));
        }
        instance->animatorId = *animatorId;
    }
    {
        auto source = effect_source(parentEntity_, sourceId, definition.name);
        instance->operation = OperationScope::capture();
        instance->metadata->trace = capture_entity_trace();
        instance->metadata->origin = definition.origin;
    }
    uniqueEffects_.try_emplace(effect, instance);
    effectSnapshot_.reset();
    parentDirectivesDirty_ = true;
    if (runEffectScripts_ && instance->script) {
        if (auto result =
                dispatch_effect_(*instance, [&] { return init_unique_effect_script_(*instance); });
            !result) {
            if (instance->active) {
                if (auto cleanup = remove_unique_effect_(instance, false); !cleanup)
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
StatusController::remove_unique_effect_(std::shared_ptr<UniqueEffectInstance> instance,
                                        bool expire) {
    // Unpublish identity and wire entries before running arbitrary Lua. The
    // detached instance still owns the metadata and animator its callbacks use.
    if (!instance->metadata->duration)
        persistentEffectsCurrent_ = false;
    instance->active = false;
    uniqueEffects_.remove(instance->definition.name);
    effectSnapshot_.reset();
    parentDirectivesDirty_ = true;
    uniqueEffectMetadata_.remove_net_element(instance->metadataId);
    if (instance->animator)
        effectAnimators_.remove_net_element(instance->animatorId);
    if (instance->toolUsageSuppressed)
        update_tool_suppression_();
    std::optional<StarException> error;
    if (expire && instance->script) {
        OperationScope operation(instance->operation);
        EntityTraceScope trace(instance->metadata->trace);
        auto expired = instance->script->invoke("onExpire");
        if (!expired && !expired.error().is<LuaScriptError>())
            error = with_entity_trace(std::move(expired.error()));
    }
    if (instance->script && !instance->executing) {
        auto stopped = uninit_unique_effect_script_(*instance);
        if (!stopped && !error)
            error = std::move(stopped.error());
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void StatusController::update_tool_suppression_() {
    toolUsageSuppressed_.set(
        std::ranges::any_of(uniqueEffects_.value_view(),
                            [](std::shared_ptr<UniqueEffectInstance> const& instance) {
                                return instance->toolUsageSuppressed;
                            }));
}

std::expected<void, StarException> StatusController::init_primary_script_() {
    auto statusCallbacks = lua_bindings::make_status_controller_callbacks(*this);
    if (!statusCallbacks)
        return std::unexpected(std::move(statusCallbacks.error()));
    if (auto result = primaryScript_.add_callbacks("status", std::move(*statusCallbacks)); !result)
        return std::unexpected(std::move(result.error()));
    auto entityCallbacks = lua_bindings::make_entity_callbacks(parentEntity_->get());
    if (!entityCallbacks)
        return std::unexpected(std::move(entityCallbacks.error()));
    if (auto result = primaryScript_.add_callbacks("entity", std::move(*entityCallbacks)); !result)
        return std::unexpected(std::move(result.error()));
    if (primaryAnimatorId_ != EffectAnimatorGroup::NULL_ELEMENT_ID) {
        auto animator = effectAnimators_.get_net_element(primaryAnimatorId_);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        auto callbacks = lua_bindings::make_networked_animator_callbacks(*(*animator)->animator);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = primaryScript_.add_callbacks("animator", std::move(*callbacks)); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = primaryScript_.add_actor_movement_callbacks(movementController_->get());
        !result)
        return std::unexpected(std::move(result.error()));
    auto world = parentEntity_->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto initialized = primaryScript_.init(world->get(), parentEntity_->get());
    if (!initialized && !initialized.error().is<LuaScriptError>())
        return std::unexpected(std::move(initialized.error()));
    return {};
}

std::expected<void, StarException> StatusController::uninit_primary_script_() {
    auto uninitialized = primaryScript_.uninit();
    std::optional<StarException> error;
    if (!uninitialized && !uninitialized.error().is<LuaScriptError>())
        error = std::move(uninitialized.error());
    if (auto result = primaryScript_.remove_callbacks("status"); !result && !error)
        error = std::move(result.error());
    if (auto result = primaryScript_.remove_callbacks("entity"); !result && !error)
        error = std::move(result.error());
    if (auto result = primaryScript_.remove_callbacks("animator"); !result && !error)
        error = std::move(result.error());
    if (auto result = primaryScript_.remove_actor_movement_callbacks(); !result && !error)
        error = std::move(result.error());
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException>
StatusController::init_unique_effect_script_(UniqueEffectInstance& uniqueEffect) {
    auto effectCallbacks = make_unique_effect_callbacks_(uniqueEffect);
    if (!effectCallbacks)
        return std::unexpected(std::move(effectCallbacks.error()));
    auto& script = *uniqueEffect.script;
    if (auto result = script.add_callbacks("effect", std::move(*effectCallbacks)); !result)
        return std::unexpected(std::move(result.error()));
    auto statusCallbacks = lua_bindings::make_status_controller_callbacks(*this);
    if (!statusCallbacks)
        return std::unexpected(std::move(statusCallbacks.error()));
    if (auto result = script.add_callbacks("status", std::move(*statusCallbacks)); !result)
        return std::unexpected(std::move(result.error()));
    auto configCallbacks =
        lua_bindings::make_config_callbacks([&uniqueEffect](String const& name, Json const& def) {
            return uniqueEffect.definition.effectConfig.query(name, def);
        });
    if (!configCallbacks)
        return std::unexpected(std::move(configCallbacks.error()));
    if (auto result = script.add_callbacks("config", std::move(*configCallbacks)); !result)
        return std::unexpected(std::move(result.error()));
    auto entityCallbacks = lua_bindings::make_entity_callbacks(parentEntity_->get());
    if (!entityCallbacks)
        return std::unexpected(std::move(entityCallbacks.error()));
    if (auto result = script.add_callbacks("entity", std::move(*entityCallbacks)); !result)
        return std::unexpected(std::move(result.error()));
    if (uniqueEffect.animator) {
        auto callbacks =
            lua_bindings::make_networked_animator_callbacks(*uniqueEffect.animator->animator);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = script.add_callbacks("animator", std::move(*callbacks)); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = script.add_actor_movement_callbacks(movementController_->get()); !result)
        return std::unexpected(std::move(result.error()));
    auto world = parentEntity_->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto initialized = script.init(world->get(), parentEntity_->get());
    if (!initialized && !initialized.error().is<LuaScriptError>())
        return std::unexpected(std::move(initialized.error()));
    return {};
}

std::expected<void, StarException>
StatusController::uninit_unique_effect_script_(UniqueEffectInstance& uniqueEffect) {
    OperationScope operation(uniqueEffect.operation);
    EntityTraceScope trace(uniqueEffect.metadata->trace);
    bool nested = std::exchange(uniqueEffect.executing, true);
    auto reset = make_scope_exit([&] { uniqueEffect.executing = nested; });
    auto& script = *uniqueEffect.script;
    auto uninitialized = script.uninit();
    std::optional<StarException> error;
    if (!uninitialized && !uninitialized.error().is<LuaScriptError>())
        error = std::move(uninitialized.error());
    if (auto result = script.remove_callbacks("effect"); !result && !error)
        error = std::move(result.error());
    if (auto result = script.remove_callbacks("status"); !result && !error)
        error = std::move(result.error());
    if (auto result = script.remove_callbacks("config"); !result && !error)
        error = std::move(result.error());
    if (auto result = script.remove_callbacks("entity"); !result && !error)
        error = std::move(result.error());
    if (auto result = script.remove_callbacks("animator"); !result && !error)
        error = std::move(result.error());
    if (auto result = script.remove_actor_movement_callbacks(); !result && !error)
        error = std::move(result.error());
    for (auto group : uniqueEffect.modifierGroups)
        statCollection_->remove_stat_modifier_group(group);
    uniqueEffect.modifierGroups.clear();
    if (error)
        return std::unexpected(with_entity_trace(std::move(*error)));
    return {};
}

std::expected<LuaCallbacks, StarException>
StatusController::make_unique_effect_callbacks_(UniqueEffectInstance& uniqueEffect) {
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("name",
                                        [&uniqueEffect]() { return uniqueEffect.definition.name; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("duration",
                                                  [&uniqueEffect]() {
                                                      return uniqueEffect.metadata->duration;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    auto changeDuration =
        [this, &uniqueEffect](float amount, bool relative) -> std::expected<void, StarException> {
        auto& metadata = *uniqueEffect.metadata;
        if (!metadata.duration)
            return {};
        float value = relative ? *metadata.duration + amount : amount;
        auto checked = checked_duration_(value, metadata.maxDuration.get(), uniqueEffect.definition,
                                         metadata.sourceEntityId.get(),
                                         relative ? "effect.modifyDuration" : "effect.setDuration");
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        if (*checked) {
            metadata.duration = *checked;
            if (**checked <= 0.0f && uniqueEffect.active)
                expiryRequested_ = true;
            if (duration_range(value) > 0)
                metadata.maxDuration.set(**checked);
        }
        return {};
    };
    if (auto result = callbacks.register_callback("modifyDuration",
                                                  [changeDuration](float delta) {
                                                      return changeDuration(delta, true);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setDuration",
                                                  [changeDuration](float duration) {
                                                      return changeDuration(duration, false);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("expire",
                                                  [this, &uniqueEffect]() {
                                                      if (uniqueEffect.metadata->duration) {
                                                          uniqueEffect.metadata->duration = 0.0f;
                                                          if (uniqueEffect.active)
                                                              expiryRequested_ = true;
                                                      }
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("sourceEntity",
                                   [&controller = *this, &uniqueEffect]()
                                       -> std::expected<std::optional<EntityId>, StarException> {
                                       auto source = uniqueEffect.metadata->sourceEntityId.get();
                                       if (!source)
                                           return std::optional<EntityId>(
                                               controller.parentEntity_->get().entity_id());
                                       if (source == NULL_ENTITY_ID)
                                           return std::optional<EntityId>{};
                                       return source;
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_image_callback("setParentDirectives",
                                              [this,
                                               &uniqueEffect](std::optional<String> directives) {
                                                  auto& current = uniqueEffect.parentDirectives;
                                                  if (directives
                                                          ? current.equals(*directives) &&
                                                                current.script_source() ==
                                                                    ImageScriptScope::current()
                                                          : current.empty())
                                                      return;
                                                  current =
                                                      std::move(directives).value_or(String{});
                                                  if (uniqueEffect.active)
                                                      parentDirectivesDirty_ = true;
                                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("getParameter",
                                        [&uniqueEffect](String const& name, Json const& def)
                                            -> std::expected<Json, StarException> {
                                            return uniqueEffect.definition.effectConfig.query(name,
                                                                                              def);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("addStatModifierGroup",
                                        [&controller = *this,
                                         &uniqueEffect](List<StatModifier> const& modifiers)
                                            -> std::expected<StatModifierGroupId, StarException> {
                                            auto id =
                                                controller.statCollection_->add_stat_modifier_group(
                                                    modifiers, controller.root_.simulation_batches());
                                            if (!id)
                                                return std::unexpected(std::move(id.error()));
                                            uniqueEffect.modifierGroups.add(*id);
                                            return *id;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setStatModifierGroup",
                                        [&controller = *this,
                                         &uniqueEffect](StatModifierGroupId groupId,
                                                        List<StatModifier> const& modifiers)
                                            -> std::expected<void, StarException> {
                                            if (!uniqueEffect.modifierGroups.contains(groupId))
                                                return std::unexpected(StatusException(
                                                    "Cannot set stat modifier group that was not "
                                                    "added from this effect"));
                                            auto batches = controller.root_.simulation_batches();
                                            return controller.statCollection_
                                                ->set_stat_modifier_group(groupId, modifiers, batches);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("removeStatModifierGroup",
                                        [&controller = *this,
                                         &uniqueEffect](StatModifierGroupId groupId)
                                            -> std::expected<void, StarException> {
                                            if (!uniqueEffect.modifierGroups.contains(groupId))
                                                return std::unexpected(StatusException(
                                                    "Cannot remove stat modifier group that was "
                                                    "not added from this effect"));
                                            controller.statCollection_->remove_stat_modifier_group(
                                                groupId);
                                            uniqueEffect.modifierGroups.remove(groupId);
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setToolUsageSuppressed",
                                        [&controller = *this,
                                         &uniqueEffect](bool suppressed) -> void {
                                            if (uniqueEffect.toolUsageSuppressed == suppressed)
                                                return;
                                            uniqueEffect.toolUsageSuppressed = suppressed;
                                            if (uniqueEffect.active)
                                                controller.update_tool_suppression_();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star
