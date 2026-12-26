module;
import star.game_timers;
import std;
import star.type_identity;
import star.format;
import star.json;
import star.net_compatibility;
import star.byte_array;
import star.id_map;
import star.poly;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.rpc_promise;
import star.string;
import star.color;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.lua;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.audio;
import star.map;
import star.set;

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
import star.physics_entity;
import star.mobile_entity;
import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.networked_animator;
import star.movement_controller;
import star.lua_components;
import star.anchorable_entity;
import star.entity_rendering_types;
import star.lounging_entities;
import star.scripted_entity;
import star.lua_animation_component;

import star.net_element_basic_fields;
import star.net_element_containers;
import star.net_element_system;

namespace Star {
class Root;
struct AssetOrigin;

struct VehicleExceptionTag {
    static constexpr std::string_view name() {
        return "VehicleException";
    }
};
using VehicleException = StarError<VehicleExceptionTag, StarException>;

class Vehicle : public virtual MobileEntity,
                public virtual LoungeableEntity,
                public virtual InteractiveEntity,
                public virtual PhysicsEntity,
                public virtual ScriptedEntity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Vehicle, MobileEntity, LoungeableEntity, InteractiveEntity, PhysicsEntity,
                      ScriptedEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Vehicle>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<Vehicle>, StarException>
    create(Root& rootContext, Json baseConfig, String path, Json dynamicConfig);

    [[nodiscard]] std::expected<String, StarException> name() const override;

    Json const& base_config() const&;
    Json const& base_config() const&& = delete;
    Json const& dynamic_config() const&;
    Json const& dynamic_config() const&& = delete;

    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(NetCompatibilityRules rules) const;
    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& diskStore);

    EntityType entity_type() const override;
    void describe_entity(ExceptionSummary::EntityDetail& detail) const override;
    std::string_view trace_name() const noexcept override {
        return typeName_.utf8();
    }
    ClientEntityMode client_entity_mode() const override;

    [[nodiscard]] std::expected<List<DamageSource>, StarException> damage_sources() const override;
    [[nodiscard]] std::expected<std::optional<HitType>, StarException>
    query_hit(DamageSource const& source) const override;
    [[nodiscard]] std::expected<std::optional<PolyF>, StarException> hit_poly() const override;

    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    apply_damage(DamageRequest const& damage) override;
    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    self_damage_notifications() override;

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entityId,
                                                          EntityMode mode) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    Vec2F position() const override;
    RectF meta_bound_box() const override;
    RectF collision_area() const override;
    Vec2F velocity() const;

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_interpolation(float extrapolationHint) override;
    [[nodiscard]] std::expected<void, StarException> disable_interpolation() override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t currentStep) override;

    std::uint64_t presentation_epoch() const override;

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderer) override;

    [[nodiscard]] std::expected<void, StarException> render(RenderCallback& renderer) override;

    [[nodiscard]] std::expected<void, StarException>
    render_light_sources(RenderCallback& renderer) override;

    [[nodiscard]] std::expected<List<LightSource>, StarException> light_sources() const override;

    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;
    [[nodiscard]] std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) override;

    [[nodiscard]] MessageResponseResult receive_message(ConnectionId sendingConnection,
                                                        String const& message,
                                                        JsonArray const& args) override;

    RectF interactive_bound_box() const override;
    bool is_interactive() const override;
    [[nodiscard]] std::expected<InteractAction, StarException>
    interact(InteractRequest const& request) override;

    std::size_t anchor_count() const override;
    [[nodiscard]] std::expected<std::shared_ptr<LoungeAnchor const>, StarException>
    lounge_anchor(std::size_t positionIndex) const override;
    [[nodiscard]] std::expected<void, StarException>
    lounge_control(std::size_t positionIndex, LoungeControl loungeControl) override;
    [[nodiscard]] std::expected<void, StarException> lounge_aim(std::size_t positionIndex,
                                                                Vec2F const& aimPosition) override;

    [[nodiscard]] std::expected<List<PhysicsForceRegion>, StarException>
    force_regions() const override;
    std::size_t moving_collision_count() const override;
    [[nodiscard]] std::expected<std::optional<PhysicsMovingCollision>, StarException>
    moving_collision(std::size_t positionIndex) const override;

    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    call_script(String const& func, LuaVariadic<LuaValue> const& args) override;
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    eval_script(String const& code) override;

    MovementController& movement_controller() override;

    void set_position(Vec2F const& position);
private:
    [[nodiscard]] std::expected<std::size_t, StarException> lounge_index_(String const& name) const;
    Vehicle(Root& rootContext);
    [[nodiscard]] std::expected<void, StarException> initialize_(Root& rootContext, Json baseConfig,
                                                                 String path, Json dynamicConfig);
    [[nodiscard]] std::expected<void, StarException> parse_lounge_positions_();
    [[nodiscard]] std::expected<void, StarException> parse_moving_collisions_();
    [[nodiscard]] std::expected<void, StarException> parse_force_regions_();
    [[nodiscard]] std::expected<void, StarException> parse_damage_sources_();

    struct MasterControlState {
        Set<ConnectionId> slavesHeld;
        bool masterHeld = false;
    };

    struct LoungePositionConfig {
        // The NetworkedAnimator part and part property which should control the
        // lounge position.
        String part;
        String partAnchor;
        std::optional<Vec2F> exitBottomOffset;
        JsonObject armorCosmeticOverrides;
        std::optional<String> cursorOverride;
        std::optional<bool> suppressTools;
        bool cameraFocus;

        NetElementBool enabled;
        NetElementEnum<LoungeOrientation> orientation;
        NetElementData<std::optional<String>> emote;
        NetElementData<std::optional<String>> dance;
        NetElementData<std::optional<String>> directives;
        ImageScriptSource directiveSource;
        NetElementData<List<PersistentStatusEffect>> statusEffects;

        Map<LoungeControl, MasterControlState> masterControlState;
        Vec2F masterAimPosition;

        Set<LoungeControl> slaveOldControls;
        Vec2F slaveOldAimPosition;
        Set<LoungeControl> slaveNewControls;
        Vec2F slaveNewAimPosition;
    };

    struct MovingCollisionConfig {
        PhysicsMovingCollision movingCollision;
        std::optional<String> attachToPart;
        NetElementBool enabled;
    };

    struct ForceRegionConfig {
        PhysicsForceRegion forceRegion;
        std::optional<String> attachToPart;
        NetElementBool enabled;
    };

    struct DamageSourceConfig {
        DamageSource damageSource;
        std::optional<String> attachToPart;
        NetElementBool enabled;
    };

    enum class VehicleLayer { Back, Passenger, Front };

    EntityRenderLayer render_layer_(VehicleLayer vehicleLayer) const;

    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_vehicle_callbacks_();
    [[nodiscard]] std::expected<Json, StarException> config_value_(String const& key,
                                                                   Json defaultValue = {}) const;

    friend class VehicleDatabase;
    std::shared_ptr<AssetOrigin const> origin_;
    String typeName_;
    Json baseConfig_;
    Json dynamicConfig_;
    RectF boundBox_;
    float slaveControlTimeout_ = 0.0f;
    bool receiveExtraControls_;
    OrderedHashMap<String, LoungePositionConfig> loungePositions_;
    OrderedHashMap<String, MovingCollisionConfig> movingCollisions_;
    OrderedHashMap<String, ForceRegionConfig> forceRegions_;

    ClientEntityMode clientEntityMode_;

    NetElementTopGroup netGroup_;
    InteractionField interactive_{InteractionFlag{*this}};
    std::shared_ptr<MovementController> movementController_;
    std::shared_ptr<NetworkedAnimator> networkedAnimator_;
    NetworkedAnimator::DynamicTarget networkedAnimatorDynamicTarget_;
    LuaStoredEntityScript scriptComponent_;

    LuaAnimationScript scriptedAnimator_;
    NetElementHashMap<String, Json> scriptedAnimationParameters_;

    Map<ConnectionId, GameTimer> aliveMasterConnections_;
    bool shouldDestroy_ = false;
    NetElementData<EntityDamageTeam> damageTeam_;
    OrderedHashMap<String, DamageSourceConfig> damageSources_;

    EntityRenderLayer baseRenderLayer_;
    std::optional<EntityRenderLayer> overrideRenderLayer_;

    GameTimer slaveHeartbeatTimer_;
};

}  // namespace Star

export module star.vehicle;

export namespace Star {
using ::Star::VehicleExceptionTag;
using ::Star::VehicleException;
using ::Star::Vehicle;
}  // namespace Star
