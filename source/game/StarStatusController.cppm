module;
import std;
import star.format;
import star.game_timers;
import star.lua;
import star.json;
import star.net_compatibility;
import star.list;
import star.observer_stream;
import star.strong_typedef;
import star.data_stream;
import star.id_map;
import star.game_types;
import star.message_types;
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

import star.net_element;
import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_containers;
import star.net_element_dynamic_group;
import star.net_element_group;
import star.net_element_sync_group;

namespace Star {

class Root;
class Entity;
class ActorMovementController;

template <typename call_type>
concept status_effect_call =
    std::invocable<call_type&> &&
    std::same_as<
        std::invoke_result_t<call_type&>,
        std::expected<typename std::invoke_result_t<call_type&>::value_type, StarException>>;

class StatusPropertyMap final : public NetElementHashMap<String, Json> {
public:
    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules) const override;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;
    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t from_version,
                    NetCompatibilityRules rules) const override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolation_time, NetCompatibilityRules rules) override;
};

class StatusController : public NetElement {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    StatusController(ConstructionKey, Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<StatusController>, StarException>
    create(Root& root, Json const& config);

    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& store);

    Json status_property(String const& name, Json const& def = Json()) const;
    void set_status_property(String const& name, Json value);

    StringList stat_names() const;
    float stat(String const& stat_name) const;
    // Returns true if the stat is strictly greater than zero
    bool stat_positive(String const& stat_name) const;

    StringList resource_names() const;
    bool is_resource(String const& resource_name) const;
    float resource(String const& resource_name) const;
    // Returns true if the resource is strictly greater than zero
    bool resource_positive(String const& resource_name) const;

    [[nodiscard]] std::expected<void, StarException> set_resource(String const& resource_name,
                                                                  float value);
    [[nodiscard]] std::expected<void, StarException> modify_resource(String const& resource_name,
                                                                     float amount);

    float give_resource(String const& resource_name, float amount);

    [[nodiscard]] std::expected<bool, StarException> consume_resource(String const& resource_name,
                                                                      float amount);
    [[nodiscard]] std::expected<bool, StarException>
    over_consume_resource(String const& resource_name, float amount);

    [[nodiscard]] std::expected<bool, StarException>
    resource_locked(String const& resource_name) const;
    [[nodiscard]] std::expected<void, StarException>
    set_resource_locked(String const& resource_name, bool locked);

    // Resetting a resource also clears any locked states
    [[nodiscard]] std::expected<void, StarException> reset_resource(String const& resource_name);
    [[nodiscard]] std::expected<void, StarException> reset_all_resources();

    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_max(String const& resource_name) const;
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_percentage(String const& resource_name) const;
    [[nodiscard]] std::expected<float, StarException>
    set_resource_percentage(String const& resource_name, float resource_percentage);
    [[nodiscard]] std::expected<float, StarException>
    modify_resource_percentage(String const& resource_name, float resource_percentage);

    [[nodiscard]] std::expected<JsonArray, StarException>
    persistent_effects_json(String const& stat_effect_category) const;
    [[nodiscard]] std::expected<void, StarException>
    add_persistent_effect(String const& stat_effect_category,
                          PersistentStatusEffect const& persistent_effect);
    [[nodiscard]] std::expected<void, StarException>
    add_persistent_effects(String const& stat_effect_category,
                           List<PersistentStatusEffect> const& persistent_effects);
    [[nodiscard]] std::expected<void, StarException>
    set_persistent_effects(String const& stat_effect_category,
                           List<PersistentStatusEffect> const& persistent_effects);
    [[nodiscard]] std::expected<void, StarException>
    clear_persistent_effects(String const& stat_effect_category);
    [[nodiscard]] std::expected<void, StarException> clear_all_persistent_effects();

    [[nodiscard]] std::expected<void, StarException>
    add_ephemeral_effect(EphemeralStatusEffect const& effect,
                         std::optional<EntityId> source_entity_id = {});
    [[nodiscard]] std::expected<void, StarException>
    add_ephemeral_effects(List<EphemeralStatusEffect> const& effect_list,
                          std::optional<EntityId> source_entity_id = {});
    // Will have no effect if the unique effect is not applied ephemerally
    [[nodiscard]] std::expected<bool, StarException>
    remove_ephemeral_effect(UniqueStatusEffect const& unique_effect);
    [[nodiscard]] std::expected<void, StarException> clear_ephemeral_effects();

    bool applies_environment_status_effects() const;
    void set_applies_environment_status_effects(bool applies_environment_status_effects);

    // All unique stat effects, whether applied ephemerally or persistently, and
    // their remaining durations.
    ActiveUniqueStatusEffectSummary active_unique_status_effect_summary() const;

    bool unique_status_effect_active(String const& effect_name) const;
    bool any_unique_status_effect_active(StringSet const& names) const;

    const Directives& primary_directives() const;
    void set_primary_directives(Directives const& directives);

    // damage request and notification methods should only be called on the master controller.
    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    apply_damage_request(DamageRequest const& request);
    void hit_other(EntityId target_id, DamageRequest const& request);
    void damaged_other(DamageNotification const& notification);
    List<DamageNotification> pull_self_damage_notifications();
    [[nodiscard]] std::expected<void, StarException>
    apply_self_damage_request(DamageRequest const& request);

    // Each history has its own cursor. Readers receive owned JSON values and
    // pass the returned cursor to the same history to read subsequent events.
    using DamageHistory = std::pair<List<Json>, std::uint64_t>;
    [[nodiscard]] std::expected<DamageHistory, StarException>
    damage_taken_since(std::uint64_t since = 0) const;
    [[nodiscard]] std::expected<DamageHistory, StarException>
    inflicted_hits_since(std::uint64_t since = 0) const;
    [[nodiscard]] std::expected<DamageHistory, StarException>
    inflicted_damage_since(std::uint64_t since = 0) const;

    [[nodiscard]] std::expected<void, StarException>
    init(Entity& parent_entity, ActorMovementController& movement_controller);
    [[nodiscard]] std::expected<void, StarException> uninit();

    void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>> version =
                              std::nullopt) override;

    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_net_interpolation(float extrapolation_hint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
    [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t from_version,
                    NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolation_time = 0.0f,
                   NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    blank_net_delta(float interpolation_time) override;

    [[nodiscard]] std::expected<void, StarException> tick_master(float dt);
    [[nodiscard]] std::expected<void, StarException> tick_slave(float dt);

    const DirectivesGroup& parent_directives() const;
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    drawables(float interpolation = 1.0f) const;
    [[nodiscard]] std::expected<void, StarException>
    append_light_sources(List<LightSource>& lights, float interpolation = 1.0f) const;
    [[nodiscard]] std::expected<List<OverheadBar>, StarException> overhead_bars();
    bool tool_usage_suppressed() const;

    // new audios and particles will only be generated on the client
    List<std::shared_ptr<AudioInstance>> pull_new_audios();
    List<Particle> pull_new_particles();

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool local_message,
                                                        JsonArray const& args = {});
private:
    [[nodiscard]] std::expected<void, StarException> configure(Json const& config);
    Root& m_root;
    using StatScript = LuaStatusScript;

    struct EffectAnimator : public NetElement {
        explicit EffectAnimator(Root& root);
        [[nodiscard]] static std::expected<std::shared_ptr<EffectAnimator>, StarException>
        create(Root& root, std::optional<String> animation_config = {});

        void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>>
                                  version = std::nullopt) override;

        [[nodiscard]] std::expected<void, StarException>
        net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
        [[nodiscard]] std::expected<void, StarException>
        net_load(DataStream& ds, NetCompatibilityRules rules) override;

        [[nodiscard]] std::expected<void, StarException>
        enable_net_interpolation(float extrapolation_hint = 0.0f) override;
        [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
        [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

        [[nodiscard]] std::expected<bool, StarException>
        write_net_delta(DataStream& ds, std::uint64_t from_version,
                        NetCompatibilityRules rules = {}) const override;
        [[nodiscard]] std::expected<void, StarException>
        read_net_delta(DataStream& ds, float interpolation_time = 0.0f,
                       NetCompatibilityRules rules = {}) override;
        [[nodiscard]] std::expected<void, StarException>
        blank_net_delta(float interpolation_time) override;

        Root& root;
        std::optional<String> animation_config;
        std::shared_ptr<NetworkedAnimator> animator;
        NetworkedAnimator::DynamicTarget dynamic_target;
    };
    using EffectAnimatorGroup = NetElementDynamicGroup<EffectAnimator>;

    struct UniqueEffectMetadata : public NetElementSyncGroup {
        UniqueEffectMetadata();
        [[nodiscard]] static std::expected<std::shared_ptr<UniqueEffectMetadata>, StarException>
        create(std::optional<UniqueStatusEffect> name = {}, std::optional<float> duration = {},
               std::optional<EntityId> source_id = {});

        [[nodiscard]] std::expected<void, StarException>
        net_store(DataStream& ds, NetCompatibilityRules rules) const override;
        [[nodiscard]] std::expected<void, StarException>
        net_load(DataStream& ds, NetCompatibilityRules rules) override;

        [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
        [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

        // Unnamed records from old peers retain their timing but cannot answer name queries.
        std::optional<UniqueStatusEffect> name;
        std::optional<float> duration;
        NetElementFloat duration_net_state;
        NetElementFloat max_duration;

        // If the source_entity_id is not set here, this implies that the cause of
        // the unique effect was the owning entity.
        NetElementData<std::optional<EntityId>> source_entity_id;
    };
    using UniqueEffectMetadataGroup = NetElementDynamicGroup<UniqueEffectMetadata>;

    struct PersistentEffectCategory {
        std::optional<StatModifierGroupId> modifier_effects_group_id;
        List<StatModifier> stat_modifiers;
        // Membership bits count distinct input names during an allocation-free comparison.
        StringMap<bool> unique_effects;
    };

    using SinglePersistentEffect =
        std::ranges::single_view<std::reference_wrapper<PersistentStatusEffect const>>;
    [[nodiscard]] static std::expected<JsonArray, StarException>
    encode_persistent_effects(PersistentEffectCategory const& category);

    struct UniqueEffectInstance {
        UniqueEffectInstance(Root& root, std::shared_ptr<StatusEffectDatabase const> database,
                             UniqueStatusEffectConfig const& definition,
                             std::shared_ptr<UniqueEffectMetadata> metadata)
            : database(std::move(database)),
              definition(definition),
              metadata(std::move(metadata)),
              script(root) {}

        // Keep this generation's definition, including its default duration, until removal.
        std::shared_ptr<StatusEffectDatabase const> database;
        UniqueStatusEffectConfig const& definition;
        std::shared_ptr<UniqueEffectMetadata> metadata;
        std::shared_ptr<EffectAnimator> animator;
        Directives parent_directives;
        HashSet<StatModifierGroupId> modifier_groups;
        StatScript script;
        UniqueEffectMetadataGroup::ElementId metadata_id;
        EffectAnimatorGroup::ElementId animator_id = EffectAnimatorGroup::NULL_ELEMENT_ID;
        bool tool_usage_suppressed = false;
        bool active = true;
        bool executing = false;
    };
    using EffectSnapshot = List<std::shared_ptr<UniqueEffectInstance>>;

    [[nodiscard]] std::expected<void, StarException> update_animators(float dt);
    [[nodiscard]] std::expected<void, StarException> update_persistent_unique_effects();
    template <typename effects_type>
    [[nodiscard]] std::expected<void, StarException>
    apply_persistent_effects(String const& category_name, effects_type const& effects, bool replace)
    requires(std::same_as<effects_type, StringList> ||
             std::same_as<effects_type, List<PersistentStatusEffect>> ||
             std::same_as<effects_type, SinglePersistentEffect>);

    [[nodiscard]] std::shared_ptr<EffectSnapshot const> effect_snapshot();
    template <status_effect_call call_type>
    [[nodiscard]] std::invoke_result_t<call_type&> dispatch_effect(UniqueEffectInstance& instance,
                                                                   call_type&& call);
    [[nodiscard]] std::expected<bool, StarException>
    add_unique_effect(UniqueStatusEffect const& effect, bool ephemeral,
                      std::optional<float> duration, std::optional<EntityId> source_id);
    [[nodiscard]] std::expected<void, StarException>
    remove_unique_effect(std::shared_ptr<UniqueEffectInstance> instance, bool expire = true);
    void update_tool_suppression();

    [[nodiscard]] std::expected<void, StarException> init_primary_script();
    [[nodiscard]] std::expected<void, StarException> uninit_primary_script();

    [[nodiscard]] std::expected<void, StarException>
    init_unique_effect_script(UniqueEffectInstance& unique_effect);
    [[nodiscard]] std::expected<void, StarException>
    uninit_unique_effect_script(UniqueEffectInstance& unique_effect);

    [[nodiscard]] std::expected<LuaCallbacks, StarException>
    make_unique_effect_callbacks(UniqueEffectInstance& unique_effect);

    NetElementGroup m_net_group;
    std::shared_ptr<StatCollection> m_stat_collection;
    StatusPropertyMap m_status_properties;
    NetElementData<DirectivesGroup> m_parent_directives;
    bool m_parent_directives_dirty = false;
    NetElementBool m_tool_usage_suppressed;

    UniqueEffectMetadataGroup m_unique_effect_metadata;
    EffectAnimatorGroup m_effect_animators;

    std::optional<std::reference_wrapper<Entity>> m_parent_entity;
    std::optional<std::reference_wrapper<ActorMovementController>> m_movement_controller;

    // Members below are only valid on the master entity

    // there are two magic keys used for this map: 'entities' and 'environment' for StatusEffectEntity
    // and environmentally applied persistent status effects, respectively
    StringMap<PersistentEffectCategory> m_persistent_effects;
    StableHashMap<UniqueStatusEffect, std::shared_ptr<UniqueEffectInstance>> m_unique_effects;
    std::shared_ptr<EffectSnapshot const> m_effect_snapshot;
    std::uint64_t m_persistent_revision = 0;
    bool m_persistent_effects_current = true;
    bool m_run_effect_scripts = false;
    float m_minimum_liquid_status_effect_percentage;
    bool m_applies_environment_status_effects;
    bool m_applies_weather_status_effects;
    GameTimer m_environment_status_effect_update_timer;

    std::optional<String> m_primary_animation_config;
    StatScript m_primary_script;
    Directives m_primary_directives;
    EffectAnimatorGroup::ElementId m_primary_animator_id;

    List<DamageNotification> m_pending_self_damage_notifications;

    ObserverStream<std::pair<EntityId, DamageRequest>> m_recent_hits_given;
    ObserverStream<DamageNotification> m_recent_damage_given;
    ObserverStream<DamageNotification> m_recent_damage_taken;
};

}  // namespace Star

export module star.status_controller;

export namespace Star {
using ::Star::status_effect_call;
using ::Star::StatusController;
using ::Star::StatusPropertyMap;
}  // namespace Star
