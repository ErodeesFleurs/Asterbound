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

import star.entity;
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
class ActorMovementController;
struct AssetOrigin;

template <typename CallType>
concept status_effect_call =
    std::invocable<CallType&> &&
    std::same_as<
        std::invoke_result_t<CallType&>,
        std::expected<typename std::invoke_result_t<CallType&>::value_type, StarException>>;

class StatusPropertyMap final : public NetElementHashMap<String, Json> {
public:
    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules) const override;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;
    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                    NetCompatibilityRules rules) const override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolationTime, NetCompatibilityRules rules) override;
};

// Derived only from the notifications already committed by applyDamageRequest.
// The host owns the callback budget and decides death after the callback returns.
struct ActorDamageResponse {
    static std::optional<ActorDamageResponse> prepare(List<DamageNotification> const& notifications);
    [[nodiscard]] std::expected<void, StarException>
    notify(LuaActorScript& script, DamageRequest const& request) const;

    float healthLost;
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
    float stat(String const& statName) const;
    // Returns true if the stat is strictly greater than zero
    bool stat_positive(String const& statName) const;
    bool invulnerable() const {
        return statCollection_->invulnerable();
    }

    StringList resource_names() const;
    bool is_resource(String const& resourceName) const;
    float resource(String const& resourceName) const;
    using ActorResource = StatCollection::ActorResource;
    float actor_resource(ActorResource resource) const {
        return statCollection_->actor_resource(resource);
    }
    // Returns true if the resource is strictly greater than zero
    bool resource_positive(String const& resourceName) const;

    [[nodiscard]] std::expected<void, StarException> set_resource(String const& resourceName,
                                                                  float value);
    [[nodiscard]] std::expected<void, StarException> modify_resource(String const& resourceName,
                                                                     float amount);

    float give_resource(String const& resourceName, float amount);

    [[nodiscard]] std::expected<bool, StarException> consume_resource(String const& resourceName,
                                                                      float amount);
    [[nodiscard]] std::expected<bool, StarException>
    over_consume_resource(String const& resourceName, float amount);

    [[nodiscard]] std::expected<bool, StarException>
    resource_locked(String const& resourceName) const;
    [[nodiscard]] std::expected<void, StarException> set_resource_locked(String const& resourceName,
                                                                         bool locked);

    // Resetting a resource also clears any locked states
    [[nodiscard]] std::expected<void, StarException> reset_resource(String const& resourceName);
    [[nodiscard]] std::expected<void, StarException> reset_all_resources();

    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_max(String const& resourceName) const;
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_percentage(String const& resourceName) const;
    [[nodiscard]] std::expected<float, StarException>
    set_resource_percentage(String const& resourceName, float resourcePercentage);
    [[nodiscard]] std::expected<float, StarException>
    modify_resource_percentage(String const& resourceName, float resourcePercentage);

    [[nodiscard]] std::expected<JsonArray, StarException>
    persistent_effects_json(String const& statEffectCategory) const;
    [[nodiscard]] std::expected<void, StarException>
    add_persistent_effect(String const& statEffectCategory,
                          PersistentStatusEffect const& persistentEffect);
    [[nodiscard]] std::expected<void, StarException>
    add_persistent_effects(String const& statEffectCategory,
                           List<PersistentStatusEffect> const& persistentEffects);
    [[nodiscard]] std::expected<void, StarException>
    set_persistent_effects(String const& statEffectCategory,
                           List<PersistentStatusEffect> const& persistentEffects);
    [[nodiscard]] std::expected<void, StarException>
    clear_persistent_effects(String const& statEffectCategory);
    [[nodiscard]] std::expected<void, StarException> clear_all_persistent_effects();

    [[nodiscard]] std::expected<void, StarException>
    add_ephemeral_effect(EphemeralStatusEffect const& effect,
                         std::optional<EntityId> sourceEntityId = {});
    [[nodiscard]] std::expected<void, StarException>
    add_ephemeral_effects(List<EphemeralStatusEffect> const& effectList,
                          std::optional<EntityId> sourceEntityId = {});
    // Will have no effect if the unique effect is not applied ephemerally
    [[nodiscard]] std::expected<bool, StarException>
    remove_ephemeral_effect(UniqueStatusEffect const& uniqueEffect);
    [[nodiscard]] std::expected<void, StarException> clear_ephemeral_effects();

    bool applies_environment_status_effects() const;
    void set_applies_environment_status_effects(bool appliesEnvironmentStatusEffects);

    // All unique stat effects, whether applied ephemerally or persistently, and
    // their remaining durations.
    ActiveUniqueStatusEffectSummary active_unique_status_effect_summary() const;

    bool unique_status_effect_active(String const& effectName) const;
    bool any_unique_status_effect_active(StringSet const& names) const;

    const Directives& primary_directives() const;
    void set_primary_directives(Directives const& directives);

    // damage request and notification methods should only be called on the master controller.
    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    apply_damage_request(DamageRequest const& request);
    void hit_other(EntityId targetId, DamageRequest const& request);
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
    init(Entity& parentEntity, ActorMovementController& movementController);
    [[nodiscard]] std::expected<void, StarException> uninit();

    void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>> version =
                              std::nullopt) override;

    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_net_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
    [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                    NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    blank_net_delta(float interpolationTime) override;

    // Copy the registration binding before entering Lua. Both references
    // belong to the pinned owner; neither is a reference into a dense pool.
    class Component {
        friend class StatusController;
        Component(StatCollection& resources, StatusController& owner)
            : resources_(resources),
              owner_(owner) {}
        std::reference_wrapper<StatCollection> resources_;
        std::reference_wrapper<StatusController> owner_;
    public:
        StatCollection& resources() const {
            return resources_.get();
        }
        [[nodiscard]] std::expected<void, StarException> tick_master(float dt) const;
    };
    Component component() {
        return {*statCollection_, *this};
    }
    [[nodiscard]] std::expected<void, StarException> tick_master(float dt) {
        return component().tick_master(dt);
    }
    [[nodiscard]] std::expected<void, StarException> tick_slave(float dt);

    const DirectivesGroup& parent_directives() const;
    [[nodiscard]] std::expected<NetworkedAnimator::LayeredDrawables, StarException>
    layered_drawables(float interpolation = 1.0f) const;
    [[nodiscard]] std::expected<void, StarException>
    append_light_sources(List<LightSource>& lights, float interpolation = 1.0f) const;
    [[nodiscard]] std::expected<List<OverheadBar>, StarException> overhead_bars();
    bool tool_usage_suppressed() const;

    // new audios and particles will only be generated on the client
    List<std::shared_ptr<AudioInstance>> pull_new_audios();
    List<Particle> pull_new_particles();

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args = {});
private:
    [[nodiscard]] std::expected<void, StarException> configure_(Json const& config);
    [[nodiscard]] std::expected<void, StarException> tick_effects_(float dt);
    Root& root_;
    using StatScript = LuaStatusScript;

    struct EffectAnimator : public NetElement {
        explicit EffectAnimator(Root& root);
        [[nodiscard]] static std::expected<std::shared_ptr<EffectAnimator>, StarException>
        create(Root& root, String animationConfig, bool includeBack);

        void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>>
                                  version = std::nullopt) override;

        [[nodiscard]] std::expected<void, StarException>
        net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
        [[nodiscard]] std::expected<void, StarException>
        net_load(DataStream& ds, NetCompatibilityRules rules) override;

        [[nodiscard]] std::expected<void, StarException>
        enable_net_interpolation(float extrapolationHint = 0.0f) override;
        [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
        [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

        [[nodiscard]] std::expected<bool, StarException>
        write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                        NetCompatibilityRules rules = {}) const override;
        [[nodiscard]] std::expected<void, StarException>
        read_net_delta(DataStream& ds, float interpolationTime = 0.0f,
                       NetCompatibilityRules rules = {}) override;
        [[nodiscard]] std::expected<void, StarException>
        blank_net_delta(float interpolationTime) override;

        Root& root;
        std::optional<String> animationConfig;
        bool includeBack = false;
        std::shared_ptr<NetworkedAnimator> animator;
        NetworkedAnimator::DynamicTarget dynamicTarget;
    };
    using EffectAnimatorGroup = NetElementDynamicGroup<EffectAnimator>;

    struct UniqueEffectMetadata : public NetElementSyncGroup {
        UniqueEffectMetadata();
        [[nodiscard]] static std::expected<std::shared_ptr<UniqueEffectMetadata>, StarException>
        create(std::optional<UniqueStatusEffect> name = {}, std::optional<float> duration = {},
               std::optional<EntityId> sourceId = {});

        [[nodiscard]] std::expected<void, StarException>
        net_store(DataStream& ds, NetCompatibilityRules rules) const override;
        [[nodiscard]] std::expected<void, StarException>
        net_load(DataStream& ds, NetCompatibilityRules rules) override;
        [[nodiscard]] std::expected<bool, StarException>
        write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                        NetCompatibilityRules rules) const override;
        [[nodiscard]] StarException write_error(StarException error, std::string_view stage) const;

        [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
        [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

        // Unnamed records from old peers retain their timing but cannot answer name queries.
        std::optional<UniqueStatusEffect> name;
        std::optional<float> duration;
        NetElementFloat durationNetState;
        NetElementFloat maxDuration;

        // Local only: a write can fail long after the source and its asset generation retired.
        EntityTrace trace;
        std::shared_ptr<AssetOrigin const> origin;

        // If the source_entity_id is not set here, this implies that the cause of
        // the unique effect was the owning entity.
        NetElementData<std::optional<EntityId>> sourceEntityId;
    };
    using UniqueEffectMetadataGroup = NetElementDynamicGroup<UniqueEffectMetadata>;

    struct PersistentEffectCategory {
        std::optional<StatModifierGroupId> modifierEffectsGroupId;
        List<StatModifier> statModifiers;
        // Membership bits count distinct input names during an allocation-free comparison.
        StringMap<bool> uniqueEffects;
    };

    using SinglePersistentEffect =
        std::ranges::single_view<std::reference_wrapper<PersistentStatusEffect const>>;
    [[nodiscard]] static std::expected<JsonArray, StarException>
    encode_persistent_effects_(PersistentEffectCategory const& category);

    struct UniqueEffectInstance {
        UniqueEffectInstance(std::shared_ptr<StatusEffectDatabase const> database,
                             UniqueStatusEffectConfig const& definition,
                             std::shared_ptr<UniqueEffectMetadata> metadata)
            : database(std::move(database)),
              definition(definition),
              metadata(std::move(metadata)) {}

        // Keep this generation's definition, including its default duration, until removal.
        std::shared_ptr<StatusEffectDatabase const> database;
        UniqueStatusEffectConfig const& definition;
        std::shared_ptr<UniqueEffectMetadata> metadata;
        std::shared_ptr<EffectAnimator> animator;
        Directives parentDirectives;
        HashSet<StatModifierGroupId> modifierGroups;
        std::optional<StatScript> script;
        UniqueEffectMetadataGroup::ElementId metadataId;
        EffectAnimatorGroup::ElementId animatorId = EffectAnimatorGroup::NULL_ELEMENT_ID;
        bool toolUsageSuppressed = false;
        bool active = true;
        bool executing = false;
        OperationScope::Context operation;
    };

    // Membership and order are pinned across both passes. Lua can retire a
    // member or promote its timer to a persistent effect during either pass.
    struct EffectSnapshot {
        List<std::shared_ptr<UniqueEffectInstance>> members;
        // Borrow the optional, not its value: promotion can disarm it in Lua.
        // The metadata stays alive through both passes via members.
        struct Update {
            std::reference_wrapper<std::optional<float>> timer;
            std::size_t member;
        };
        SmallList<Update, 4> updates;
        SmallList<std::size_t, 4> expiry;
        std::size_t scriptCount = 0;
        std::size_t timerCount = 0;
        mutable std::uint64_t checkedModifiers = 0;

        bool sleeping(std::uint64_t revision) const {
            return updates.empty() && (expiry.empty() || checkedModifiers == revision);
        }
        [[nodiscard]] std::expected<void, StarException> tick(StatusController& owner,
                                                              float dt) const;
    };

    struct DurationWarning {
        String name;
        std::optional<EntityId> source;
        std::string_view operation;
        std::partial_ordering sign;
    };
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    checked_duration_(float value, float maximum, UniqueStatusEffectConfig const& definition,
                      std::optional<EntityId> source, std::string_view operation);

    [[nodiscard]] std::expected<void, StarException> update_animators_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_persistent_unique_effects_();
    template <typename EffectsType>
    [[nodiscard]] std::expected<void, StarException>
    apply_persistent_effects_(String const& categoryName, EffectsType const& effects, bool replace)
    requires(std::same_as<EffectsType, StringList> ||
             std::same_as<EffectsType, List<PersistentStatusEffect>> ||
             std::same_as<EffectsType, SinglePersistentEffect>);

    // Borrow for scheduling only. Pin by value before any callback or removal.
    [[nodiscard]] std::shared_ptr<EffectSnapshot const> const& effect_snapshot_();
    template <status_effect_call CallType>
    [[nodiscard]] std::invoke_result_t<CallType&> dispatch_effect_(UniqueEffectInstance& instance,
                                                                   CallType&& call);
    [[nodiscard]] std::expected<bool, StarException>
    add_unique_effect_(UniqueStatusEffect const& effect, bool ephemeral,
                       std::optional<float> duration, std::optional<EntityId> sourceId);
    [[nodiscard]] std::expected<void, StarException>
    remove_unique_effect_(std::shared_ptr<UniqueEffectInstance> instance, bool expire = true);
    void update_tool_suppression_();

    [[nodiscard]] std::expected<void, StarException> init_primary_script_();
    [[nodiscard]] std::expected<void, StarException> uninit_primary_script_();

    [[nodiscard]] std::expected<void, StarException>
    init_unique_effect_script_(UniqueEffectInstance& uniqueEffect);
    [[nodiscard]] std::expected<void, StarException>
    uninit_unique_effect_script_(UniqueEffectInstance& uniqueEffect);

    [[nodiscard]] std::expected<LuaCallbacks, StarException>
    make_unique_effect_callbacks_(UniqueEffectInstance& uniqueEffect);

    NetElementGroup netGroup_;
    std::shared_ptr<StatCollection> statCollection_;
    StatusPropertyMap statusProperties_;
    NetElementData<DirectivesGroup> parentDirectives_;
    bool parentDirectivesDirty_ = false;
    NetElementBool toolUsageSuppressed_;

    UniqueEffectMetadataGroup uniqueEffectMetadata_;
    EffectAnimatorGroup effectAnimators_;

    std::optional<std::reference_wrapper<Entity>> parentEntity_;
    std::optional<std::reference_wrapper<ActorMovementController>> movementController_;

    // Members below are only valid on the master entity

    // there are two magic keys used for this map: 'entities' and 'environment' for StatusEffectEntity
    // and environmentally applied persistent status effects, respectively
    StringMap<PersistentEffectCategory> persistentEffects_;
    StableHashMap<UniqueStatusEffect, std::shared_ptr<UniqueEffectInstance>> uniqueEffects_;
    std::shared_ptr<EffectSnapshot const> effectSnapshot_;
    // A message can shorten a timer whose update slot has already passed.
    bool expiryRequested_ = false;
    std::vector<DurationWarning> durationWarnings_;
    std::uint64_t persistentRevision_ = 0;
    bool persistentEffectsCurrent_ = true;
    bool runEffectScripts_ = false;
    float minimumLiquidStatusEffectPercentage_;
    bool appliesEnvironmentStatusEffects_;
    bool appliesWeatherStatusEffects_;
    GameTimer environmentStatusEffectUpdateTimer_;

    StatScript primaryScript_;
    Directives primaryDirectives_;
    EffectAnimatorGroup::ElementId primaryAnimatorId_;

    List<DamageNotification> pendingSelfDamageNotifications_;

    ObserverStream<std::pair<EntityId, DamageRequest>> recentHitsGiven_;
    ObserverStream<DamageNotification> recentDamageGiven_;
    ObserverStream<DamageNotification> recentDamageTaken_;
};

}  // namespace Star

export module star.status_controller;

export namespace Star {
using ::Star::status_effect_call;
using ::Star::ActorDamageResponse;
using ::Star::StatusController;
using ::Star::StatusPropertyMap;
}  // namespace Star
