module;
import std;
import star.format;
import star.type_identity;
import star.game_timers;
import star.string;
import star.json;
import star.net_compatibility;
import star.byte_array;
import star.poly;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.list;
import star.lua;
import star.rect;
import star.directives;
import star.asset_path;

import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.mobile_entity;
import star.scripted_entity;
import star.status_effect_entity;
import star.movement_controller;
import star.motion_storage;
import star.particle;
import star.lua_components;
import star.effect_emitter;

import star.net_element_basic_fields;
import star.net_element_group;
import star.net_element_top;

import star.line;
namespace Star {
class Root;

class World;
class RenderCallback;
struct ProjectileConfig;
class Assets;
class MaterialDatabase;
struct AssetOrigin;
class AudioInstance;

class Projectile : public virtual MobileEntity,
                   public virtual ScriptedEntity,
                   public virtual PhysicsEntity,
                   public virtual StatusEffectEntity {
    friend class EntityMap;
    friend class DamageManager;
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Projectile, MobileEntity, ScriptedEntity, PhysicsEntity,
                      StatusEffectEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Projectile>();
    }

    Projectile(ConstructionKey, Root& root, std::shared_ptr<ProjectileConfig const> config);
    [[nodiscard]] static std::expected<std::shared_ptr<Projectile>, StarException>
    create(Root& root, std::shared_ptr<ProjectileConfig const> const& config,
           Json const& parameters);
    [[nodiscard]] static std::expected<std::shared_ptr<Projectile>, StarException>
    create(Root& root, std::shared_ptr<ProjectileConfig const> const& config, DataStream& data,
           NetCompatibilityRules rules = {});

    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(NetCompatibilityRules rules = {}) const;

    EntityType entity_type() const override;
    void describe_entity(ExceptionSummary::EntityDetail& detail) const override;
    std::string_view trace_name() const noexcept override;

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entityId,
                                                          EntityMode mode) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    [[nodiscard]] std::expected<String, StarException> name() const override;
    [[nodiscard]] std::expected<String, StarException> description() const override;

    Vec2F position() const override;
    RectF meta_bound_box() const override;
    std::uint64_t spatial_version() const noexcept override {
        return movementController_->position_version();
    }

    Vec2F velocity() const;

    bool ephemeral() const override;
    ClientEntityMode client_entity_mode() const override;
    bool master_only() const override;
    TickActivity tick_activity() const noexcept override {
        return {.damage = !onlyHitTerrain_, .hitTarget = false};
    }

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    snapshot_net_state(NetCompatibilityRules rules = {}) const;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_interpolation() override;

    // If the bullet time to live has run out, or if it has collided, etc this
    // will return true.
    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;
    [[nodiscard]] std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) override;

    [[nodiscard]] std::expected<List<DamageSource>, StarException> damage_sources() const override;
    [[nodiscard]] std::expected<void, StarException> hit_other(EntityId targetEntityId,
                                                               DamageRequest const& dr) override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t currentStep) override;
    std::uint64_t presentation_epoch() const override;
    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback) override;
    void set_startup_hidden(bool hidden);
    [[nodiscard]] std::expected<void, StarException>
    render(RenderCallback& renderCallback) override;
    [[nodiscard]] std::expected<void, StarException>
    render_light_sources(RenderCallback& renderCallback) override;

    [[nodiscard]] MessageResponseResult receive_message(ConnectionId sendingConnection,
                                                        String const& message,
                                                        JsonArray const& args) override;

    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    call_script(String const& func, LuaVariadic<LuaValue> const& args) override;
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    eval_script(String const& code) override;

    [[nodiscard]] std::expected<Json, StarException> config_value(String const& name,
                                                                  Json const& def = Json()) const;

    // InitialPosition, InitialDirection, InitialVelocity, PowerMultiplier, and
    // additional status effects must be set before the projectile is added to
    // the world

    float initial_speed() const;
    void set_initial_speed(float speed);

    void set_initial_position(Vec2F const& position);
    void set_initial_direction(Vec2F const& direction);
    // Overrides internal "speed" parameter
    void set_initial_velocity(Vec2F const& velocity);

    void set_reference_velocity(std::optional<Vec2F> const& velocity);

    float power_multiplier() const;
    void set_power_multiplier(float multiplier);
    void set_damage_team(EntityDamageTeam team);

    // If trackSource is true, then the projectile will (while the entity exists)
    // attempt to track the change in position of the parent entity and move
    // relative to it.
    void set_source_entity(EntityId source, bool trackSource);
    EntityId source_entity() const;

    bool can_apply_status_effects() const override;
    [[nodiscard]] std::expected<List<PersistentStatusEffect>, StarException>
    status_effects() const override;
    PolyF status_effect_area() const override;

    [[nodiscard]] std::expected<List<PhysicsForceRegion>, StarException>
    force_regions() const override;
    bool can_affect_motion() const override;
    std::size_t moving_collision_count() const override;
    [[nodiscard]] std::expected<std::optional<PhysicsMovingCollision>, StarException>
    moving_collision(std::size_t positionIndex) const override;

    MovementController& movement_controller() override;
private:
    struct DamageParameters {
        // Empty when the instance uses the type's list without additions.
        List<EphemeralStatusEffect> combinedStatusEffects;
        float knockback = 0.0f;
        bool knockbackDirectional = false;
    };

    [[nodiscard]] static std::expected<List<Particle>, StarException>
    spark_block_(Root& rootContext, World& world, Assets const& assets,
                 MaterialDatabase const& materials, Vec2I const& position,
                 Vec2F const& damageSource);

    void refresh_damage_window_();
    void set_lifetime_(float value);
    void impact_();
    int frame_at_(float animationTime, float timeToLive) const;
    AssetPath const& drawable_frame_path_(int frame);

    // Only EntityMap's ordered, scriptless server runs use this entry.
    [[nodiscard]] std::expected<bool, StarException> tick_native_(float dt);
    template <bool native>
    [[nodiscard]] std::expected<void, StarException> tick_master_(float dt);
    template <bool native, bool trace = false>
    [[nodiscard]] std::expected<void, StarException> tick_shared_(float dt);
    [[nodiscard]] std::expected<void, StarException> tick_effects_(float dt);
    [[nodiscard]] std::expected<void, StarException> tick_contacts_();
    [[nodiscard]] std::expected<void, StarException> tick_periodic_(float dt);
    [[nodiscard]] std::expected<void, StarException>
    append_damage_sources_(List<DamageSource>& sources) const;

    [[nodiscard]] std::expected<void, StarException> setup_();
    void resolve_source_(bool initializing);

    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_projectile_callbacks_();

    [[nodiscard]] std::expected<void, StarException>
    collect_pending_render_events_(RenderCallback& renderCallback);

    std::shared_ptr<ProjectileConfig const> config_;
    Json parameters_;

    // Owner-side flight turn. Keep the common no-contact path together,
    // separate from damage payloads, presentation and action retry state.
    std::shared_ptr<MovementController> movementController_;
    ProjectileRow flight_;
    bool const hasEmitters_;
    bool const orientationLocked_;
    bool singleFrame_;
    bool trackSourceEntity_;
    bool falldown_;
    bool hydrophobic_;
    bool onlyHitTerrain_;
    bool phasedDamage_ = false;
    std::optional<Vec2F> referenceVelocity_;
    int frame_ = 0;
    std::uint64_t pendingCollisions_ = 0;
    List<std::tuple<GameTimer, bool, Json>> periodicActions_;
    NetElementEvent collisionEvent_;

    float initialSpeed_;
    DamageType damageType_;
    bool rayCheckToSource_;
    bool periodicActionsFromConfig_ = false;
    Json damageTeam_;
    String damageKind_;
    std::optional<String> damageRepeatGroup_;
    std::optional<float> damageRepeatTimeout_;
    // Invalid instance overrides are reported only by their original consumers.
    std::expected<DamageParameters, StarException> damageParameters_;
    std::expected<bool, StarException> piercing_ = false;

    std::optional<String> persistentAudioFile_;

    NetElementTop<NetElementGroup> netGroup_;
    std::shared_ptr<EffectEmitter> effectEmitter_;

    EntityId sourceEntity_;
    bool inheritedSource_ = false;
    std::weak_ptr<Entity> trackedSource_;
    EntityTrace spawnerTrace_;
    Vec2F lastEntityPosition_;

    PresentationRotation presentationRotation_;
    int previousFrame_ = 0;
    float animationCycle_;
    float timePerFrame_;
    float windupDuration_;
    float winddownDuration_;
    float previousAnimationTime_ = 0.0f;
    float previousTimeToLive_ = 0.0f;

    Directives imageDirectives_;
    String imageSuffix_;

    Vec2I collisionTile_;
    Vec2I lastNonCollidingTile_;

    std::unique_ptr<LuaEntityScript> scriptComponent_;

    // Native elements stay at fixed addresses after registration: sorted forces, then sorted collisions.
    std::vector<NetElementBool> physicsEnabled_;

    using Renderables = List<std::variant<std::shared_ptr<AudioInstance>, Particle, LightSource>>;
    // Presentation events can survive hiding and retries, so their buffers
    // belong to the client projectile rather than a tick arena.
    struct RejectedMedia {
        std::uint64_t generation;
        std::vector<std::pair<Json, std::optional<Json>>> entries;
    };
    struct Presentation {
        std::shared_ptr<AudioInstance> audio;
        std::unique_ptr<RejectedMedia> rejectedMedia;
        Renderables pending;
        std::optional<Renderables> hidden;
        List<LightSource> lights;
        bool retry = false;
        int frame = -1;
        AssetPath framePath;
    };
    std::unique_ptr<Presentation> presentation_;
    Presentation& presentation_state_();

    struct ActionProgress {
        std::size_t index = 0;
        std::size_t iteration = 0;
        std::optional<Json> selected;
        std::unique_ptr<ActionProgress> child;
        WorldAction worldAction;
        std::shared_ptr<Entity> pendingSpawn;
    };

    struct ActionReference {
        String const& file;
        AssetPath const& path;
        std::shared_ptr<JsonObject const> const& object;
        Assets const& assets;
        std::shared_ptr<AssetOrigin const> origin;
    };

    struct ActionStack {
        bool fromConfig = false;
        SmallList<ActionReference, 4> files;
    };

    struct PeriodicActionRetry {
        std::size_t index;
        ActionProgress progress;
    };

    using DestroyPhase = ProjectileRow::Phase;

    [[nodiscard]] std::expected<void, StarException> process_action_(Json const& action);
    [[nodiscard]] std::expected<void, StarException>
    process_action_(Json const& action, ActionProgress& progress, ActionStack& active);
    template <std::invocable<World&> Operation>
    [[nodiscard]] std::expected<void, StarException>
    run_world_action_(ActionProgress& progress, std::uint64_t delaySteps, Operation operation);
    [[nodiscard]] std::shared_ptr<AssetOrigin const> action_origin_(ActionStack& active);
    [[nodiscard]] bool media_rejected_(Json const& action, ActionProgress const& progress);
    [[nodiscard]] std::expected<void, StarException> reject_media_(Json const& action,
                                                                   ActionProgress const& progress,
                                                                   String const& command,
                                                                   StarException error);
    [[nodiscard]] std::expected<void, StarException>
    inherit_projectile_parameters_(Json const& parameters, Json& projectileParameters);
    [[nodiscard]] std::expected<void, StarException> aim_child_projectile_(Json const& parameters,
                                                                           Projectile& child);
    [[nodiscard]] std::expected<void, StarException>
    action_tile_(Json const& parameters, String const& command, ActionProgress& progress);
    [[nodiscard]] std::expected<void, StarException>
    action_apply_surface_mod_(Json const& parameters, String const& command,
                              ActionProgress& progress);
    [[nodiscard]] std::expected<void, StarException>
    action_liquid_(Json const& parameters, String const& command, ActionProgress& progress);
    [[nodiscard]] std::expected<void, StarException>
    action_spawn_projectile_(Json const& parameters, ActionProgress& progress);
    [[nodiscard]] std::expected<void, StarException>
    action_spark_(Json const& action, String const& command, ActionProgress& progress);
    [[nodiscard]] std::expected<void, StarException>
    action_particle_(Json const& action, Json const& parameters, String const& command,
                     ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException>
    action_explosion_(Json const& parameters, String const& command, ActionProgress& progress);
    [[nodiscard]] std::expected<void, StarException>
    action_spawn_monster_(Json const& action, Json const& parameters, String const& command,
                          ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException> action_item_(Json const& parameters,
                                                                  ActionProgress& progress);
    [[nodiscard]] std::expected<void, StarException>
    action_sound_(Json const& action, Json const& parameters, String const& command,
                  ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException> action_light_(Json const& action,
                                                                   Json const& parameters,
                                                                   String const& command,
                                                                   ActionProgress& progress);
    [[nodiscard]] std::expected<void, StarException>
    action_option_(Json const& parameters, ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException>
    action_sequence_(Json const& parameters, ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException>
    action_loop_(Json const& parameters, ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException>
    action_config_(Json const& parameters, ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException>
    process_child_action_(Json const& action, ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException>
    process_action_list_(JsonArray const& actions, ActionProgress& progress, ActionStack& active);
    [[nodiscard]] std::expected<void, StarException>
    process_action_parameter_(String const& name, JsonArray const& defaults,
                              std::unique_ptr<ActionProgress>& pending);
    [[nodiscard]] std::expected<void, StarException> process_pending_collisions_();

    std::unique_ptr<ActionProgress> collisionProgress_;
    std::unique_ptr<ActionProgress> destroyProgress_;
    std::unique_ptr<PeriodicActionRetry> periodicRetry_;
};

}  // namespace Star

export module star.projectile;

export namespace Star {
using ::Star::World;
using ::Star::RenderCallback;
using ::Star::ProjectileConfig;
using ::Star::Projectile;
}  // namespace Star
