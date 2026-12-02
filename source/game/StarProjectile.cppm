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
import star.particle;
import star.lua_components;
import star.effect_emitter;

import star.net_element_basic_fields;
import star.net_element_system;

import star.line;
namespace Star {
class Root;

class World;
class RenderCallback;
struct ProjectileConfig;
class AudioInstance;

class Projectile : public virtual MobileEntity,
                   public virtual ScriptedEntity,
                   public virtual PhysicsEntity,
                   public virtual StatusEffectEntity {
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

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entity_id,
                                                          EntityMode mode) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    [[nodiscard]] std::expected<String, StarException> name() const override;
    [[nodiscard]] std::expected<String, StarException> description() const override;

    Vec2F position() const override;
    RectF meta_bound_box() const override;

    Vec2F velocity() const;

    bool ephemeral() const override;
    ClientEntityMode client_entity_mode() const override;
    bool master_only() const override;

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t from_version = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    snapshot_net_state(NetCompatibilityRules rules = {}) const;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolation_time = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_interpolation(float extrapolation_hint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_interpolation() override;

    // If the bullet time to live has run out, or if it has collided, etc this
    // will return true.
    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;
    [[nodiscard]] std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>> render_callback) override;

    [[nodiscard]] std::expected<List<DamageSource>, StarException> damage_sources() const override;
    [[nodiscard]] std::expected<void, StarException> hit_other(EntityId target_entity_id,
                                                               DamageRequest const& dr) override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t current_step) override;
    std::uint64_t presentation_epoch() const override;
    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& render_callback) override;
    void set_startup_hidden(bool hidden);
    [[nodiscard]] std::expected<void, StarException>
    render(RenderCallback& render_callback) override;
    [[nodiscard]] std::expected<void, StarException>
    render_light_sources(RenderCallback& render_callback) override;

    [[nodiscard]] MessageResponseResult receive_message(ConnectionId sending_connection,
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
    void set_source_entity(EntityId source, bool track_source);
    EntityId source_entity() const;

    [[nodiscard]] std::expected<List<PersistentStatusEffect>, StarException>
    status_effects() const override;
    PolyF status_effect_area() const override;

    [[nodiscard]] std::expected<List<PhysicsForceRegion>, StarException>
    force_regions() const override;
    std::size_t moving_collision_count() const override;
    [[nodiscard]] std::expected<std::optional<PhysicsMovingCollision>, StarException>
    moving_collision(std::size_t position_index) const override;

    MovementController& movement_controller() override;
private:
    struct DamageParameters {
        // Empty when the instance uses the type's list without additions.
        List<EphemeralStatusEffect> combined_status_effects;
        float knockback = 0.0f;
        bool knockback_directional = false;
    };

    [[nodiscard]] static std::expected<List<Particle>, StarException>
    spark_block(Root& root_context, World& world, Vec2I const& position,
                Vec2F const& damage_source);

    int frame_at(float animation_time, float time_to_live) const;
    AssetPath const& drawable_frame_path(int frame);

    [[nodiscard]] std::expected<void, StarException> tick_shared(float dt);

    [[nodiscard]] std::expected<void, StarException> setup();

    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_projectile_callbacks();

    [[nodiscard]] std::expected<void, StarException>
    collect_pending_render_events(RenderCallback& render_callback);

    std::shared_ptr<ProjectileConfig const> m_config;
    Json m_parameters;

    // used when projectiles are fired from a moving entity and should include its velocity
    std::optional<Vec2F> m_reference_velocity;

    // Individual projectile parameters.  Defaults come from m_config, but can be
    // overridden by parameters.
    float m_acceleration;
    float m_initial_speed;
    float m_power;
    float m_power_multiplier;
    Json m_damage_team;
    String m_damage_kind;
    DamageType m_damage_type;
    std::optional<String> m_damage_repeat_group;
    std::optional<float> m_damage_repeat_timeout;
    // Invalid instance overrides are reported only by their original consumers.
    std::expected<DamageParameters, StarException> m_damage_parameters;
    std::expected<bool, StarException> m_piercing = false;

    bool m_ray_check_to_source;
    bool m_falldown;
    bool m_hydrophobic;
    bool m_only_hit_terrain;

    String m_persistent_audio_file;
    std::shared_ptr<AudioInstance> m_persistent_audio;

    List<std::tuple<GameTimer, bool, Json>> m_periodic_actions;

    NetElementTopGroup m_net_group;
    std::shared_ptr<MovementController> m_movement_controller;
    std::shared_ptr<EffectEmitter> m_effect_emitter;
    float m_time_to_live = 0.0f;

    Line2F m_travel_line;
    EntityId m_source_entity;
    bool m_track_source_entity;
    std::weak_ptr<Entity> m_tracked_source;
    Vec2F m_last_entity_position;

    int m_bounces;

    int m_frame = 0;
    float m_animation_time = 0.0f;
    float m_animation_cycle;
    float m_time_per_frame;
    float m_windup_duration;
    float m_winddown_duration;
    float m_previous_animation_time = 0.0f;
    float m_previous_time_to_live = 0.0f;

    Directives m_image_directives;
    String m_image_suffix;
    // Asset spelling is immutable after setup; its geometry is Root-local.
    int m_drawable_frame = -1;
    AssetPath m_drawable_frame_path;

    // not quite the same thing as m_collision, used for triggering actionOnCollide
    bool m_was_colliding = false;
    NetElementEvent m_collision_event;

    bool m_collision;
    Vec2I m_collision_tile;
    Vec2I m_last_non_colliding_tile;

    mutable LuaEntityScript m_script_component;

    // Native elements stay at fixed addresses after registration: sorted forces, then sorted collisions.
    std::vector<NetElementBool> m_physics_enabled;

    using Renderables = List<std::variant<std::shared_ptr<AudioInstance>, Particle, LightSource>>;
    Renderables m_pending_renderables;
    std::optional<Renderables> m_hidden_one_shots;
    List<LightSource> m_render_lights;

    struct ActionProgress {
        std::size_t index = 0;
        std::size_t iteration = 0;
        std::optional<Json> selected;
        std::unique_ptr<ActionProgress> child;
        WorldAction world_action;
        std::shared_ptr<Entity> pending_spawn;
    };

    struct ActionReference {
        String const& file;
        AssetPath const& path;
        std::shared_ptr<JsonObject const> const& object;
    };

    struct PeriodicActionRetry {
        std::size_t index;
        ActionProgress progress;
    };

    enum class DestroyPhase { Live, Collisions, Reap, Impact, Render, Script, Complete };

    [[nodiscard]] std::expected<void, StarException> process_action(Json const& action);
    [[nodiscard]] std::expected<void, StarException>
    process_action(Json const& action, ActionProgress& progress,
                   std::vector<ActionReference>& active);
    [[nodiscard]] std::expected<void, StarException>
    process_child_action(Json const& action, ActionProgress& progress,
                         std::vector<ActionReference>& active);
    [[nodiscard]] std::expected<void, StarException>
    process_action_list(JsonArray const& actions, ActionProgress& progress,
                        std::vector<ActionReference>& active);
    [[nodiscard]] std::expected<void, StarException>
    process_action_parameter(String const& name, JsonArray const& defaults,
                             std::unique_ptr<ActionProgress>& pending);
    [[nodiscard]] std::expected<void, StarException> process_pending_collisions();

    std::uint64_t m_pending_collisions = 0;
    std::unique_ptr<ActionProgress> m_collision_progress;
    std::unique_ptr<ActionProgress> m_destroy_progress;
    std::unique_ptr<PeriodicActionRetry> m_periodic_retry;
    DestroyPhase m_destroy_phase = DestroyPhase::Live;
    bool m_destroy_on_hit = false;
    bool m_render_retry = false;
};

}  // namespace Star

export module star.projectile;

export namespace Star {
using ::Star::World;
using ::Star::RenderCallback;
using ::Star::ProjectileConfig;
using ::Star::Projectile;
}  // namespace Star
