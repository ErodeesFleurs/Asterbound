module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.data_stream_extra;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.strong_typedef;
import star.audio;
import star.list;
import star.map;
import star.set;
import star.vector;
import star.bi_map;
import star.color;
import star.string;
import star.data_stream;
import star.poly;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.game_types;
import star.message_types;
import star.rpc_promise;
import star.a_star;
import star.lua;
import star.periodic_function;

import star.net_element_basic_fields;
import star.net_element_containers;
import star.net_element_system;

import star.net_compatibility;
import star.byte_array;
namespace Star {
class Root;
class Monster;
}  // namespace Star

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;
import star.light_source;
import star.entity_rendering;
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
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.animated_part_set;
import star.networked_animator;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.aggressive_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.lua_components;
import star.lua_animation_component;
import star.lua_actor_movement_component;
import star.mobile_entity;
import star.actor_entity;
import star.monster_database;
import star.effect_emitter;

namespace Star {

class StatusController;
class BehaviorState;
class FunctionDatabase;

class Monster : public virtual DamageBarEntity,
                public virtual AggressiveEntity,
                public virtual ScriptedEntity,
                public virtual PhysicsEntity,
                public virtual NametagEntity,
                public virtual ChattyEntity,
                public virtual InteractiveEntity,
                public virtual ActorEntity {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Monster, DamageBarEntity, AggressiveEntity, ScriptedEntity, PhysicsEntity,
                      NametagEntity, ChattyEntity, InteractiveEntity, ActorEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Monster>();
    }

    struct SkillInfo {
        String label;
        String image;
    };

    Monster(ConstructionKey, Root& rootContext, MonsterVariant&& variant);

    [[nodiscard]] static std::expected<std::shared_ptr<Monster>, StarException>
    create(Root& rootContext, MonsterVariant&& variant, std::optional<float> level = {});
    [[nodiscard]] static std::expected<std::shared_ptr<Monster>, StarException>
    create(Root& rootContext, Json const& diskStore);

    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(NetCompatibilityRules rules = {});

    EntityType entity_type() const override;
    void describe_entity(ExceptionSummary::EntityDetail& detail) const override;
    std::string_view trace_name() const noexcept override {
        return monsterVariant_.type.utf8();
    }
    ClientEntityMode client_entity_mode() const override;

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entityId,
                                                          EntityMode mode) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    Vec2F position() const override;
    RectF meta_bound_box() const override;

    Vec2F velocity() const;

    [[nodiscard]] Vec2F mouth_offset() const;
    [[nodiscard]] Vec2F feet_offset() const;

    RectF collision_area() const override;

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_interpolation(float extrapolationHint) override;
    [[nodiscard]] std::expected<void, StarException> disable_interpolation() override;

    [[nodiscard]] std::expected<String, StarException> name() const override;
    [[nodiscard]] std::expected<String, StarException> description() const override;

    [[nodiscard]] std::expected<List<LightSource>, StarException> light_sources() const override;

    [[nodiscard]] bool can_receive_hit() const;
    [[nodiscard]] PolyF damage_body() const;
    [[nodiscard]] std::expected<std::optional<HitType>, StarException>
    query_hit(DamageSource const& source) const override;
    [[nodiscard]] std::expected<std::optional<PolyF>, StarException> hit_poly() const override;

    [[nodiscard]] std::expected<void, StarException>
    hit_other(EntityId targetEntityId, DamageRequest const& damageRequest) override;
    [[nodiscard]] std::expected<void, StarException>
    damaged_other(DamageNotification const& damage) override;

    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    apply_damage(DamageRequest const& damage) override;
    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    self_damage_notifications() override;

    [[nodiscard]] std::expected<List<DamageSource>, StarException> damage_sources() const override;

    [[nodiscard]] std::expected<bool, StarException> should_die();
    [[nodiscard]] std::expected<void, StarException> knockout();

    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;
    [[nodiscard]] std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t currentStep) override;

    std::uint64_t presentation_epoch() const override;

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<void, StarException>
    render(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<void, StarException>
    render_light_sources(RenderCallback& renderCallback) override;

    void set_position(Vec2F const& pos);

    [[nodiscard]] MessageResponseResult receive_message(ConnectionId sendingConnection,
                                                        String const& message,
                                                        JsonArray const& args) override;

    [[nodiscard]] std::expected<float, StarException> max_health() const override;
    float health() const override;
    DamageBarType damage_bar() const override;
    [[nodiscard]] std::optional<String> animation_global_tag(String const& tagName) const override;

    [[nodiscard]] std::expected<float, StarException> monster_level() const;
    [[nodiscard]] std::expected<SkillInfo, StarException> active_skill_info() const;

    [[nodiscard]] std::expected<List<Drawable>, StarException>
    portrait(PortraitMode mode) const override;
    String type_name() const;
    MonsterVariant monster_variant() const;

    std::optional<String> status_text() const override;
    bool display_nametag() const override;
    [[nodiscard]] std::expected<Vec3B, StarException> nametag_color() const override;
    [[nodiscard]] std::expected<Vec2F, StarException> nametag_origin() const override;
    [[nodiscard]] std::expected<String, StarException> nametag() const override;

    bool aggressive() const override;

    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    call_script(String const& func, LuaVariadic<LuaValue> const& args) override;
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    eval_script(String const& code) override;

    [[nodiscard]] std::expected<Vec2F, StarException> mouth_position() const override;
    [[nodiscard]] std::expected<Vec2F, StarException>
    mouth_position(bool ignoreAdjustments) const override;
    List<ChatAction> pull_pending_chat_actions() override;

    [[nodiscard]] std::expected<List<PhysicsForceRegion>, StarException>
    force_regions() const override;

    [[nodiscard]] std::expected<InteractAction, StarException>
    interact(InteractRequest const& request) override;
    bool is_interactive() const override;

    [[nodiscard]] std::expected<Vec2F, StarException> quest_indicator_position() const override;

    ActorMovementController& movement_controller() override;
    StatusController& status_controller() override;

    using Entity::set_keep_alive;
    using Entity::set_unique_id;
private:
    friend class ActorSystem;
    [[nodiscard]] std::expected<void, StarException> decide_(float dt);
    [[nodiscard]] std::expected<void, StarException> finish_master_(float dt);
    [[nodiscard]] std::expected<void, StarException> animate_(float dt);
    [[nodiscard]] std::expected<void, StarException> initialize_(std::optional<float> level);
    [[nodiscard]] std::expected<void, StarException> load_state_(Json const& diskStore);

    [[nodiscard]] Vec2F absolute_position_(Vec2F relativePosition) const;

    [[nodiscard]] std::expected<void, StarException> update_status_(float dt);
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_monster_callbacks_();

    [[nodiscard]] std::expected<void, StarException> add_chat_message_(String const& message,
                                                                       String const& portrait = "");

    [[nodiscard]] std::expected<void, StarException> setup_net_states_();
    [[nodiscard]] std::expected<void, StarException> get_net_states_(bool initial);
    [[nodiscard]] std::expected<void, StarException> set_net_states_();

    struct AnimationDamageSourceTemplate {
        struct LineCollision {
            bool enabled;
            std::int64_t bounces;
        };

        String anchorPart;
        DamageSource source;
        std::optional<LineCollision> lineCollision;
    };

    struct DamageLevelPower {
        std::weak_ptr<FunctionDatabase const> functions;
        std::uint32_t levelBits = 0;
        float multiplier = 0.0f;
    };

    [[nodiscard]] std::expected<float, StarException> damage_level_power_() const;

    mutable DamageLevelPower damageLevelPower_;
    mutable std::optional<DamageSource> touchDamageSourceTemplate_;
    // Allocated on first use and indexed in immutable variant iteration order.
    mutable List<std::optional<AnimationDamageSourceTemplate>> animationDamageSourceTemplates_;

    NetElementTopGroup netGroup_;

    NetElementData<std::optional<String>> uniqueIdNetState_;
    NetElementData<EntityDamageTeam> teamNetState_;
    MonsterVariant monsterVariant_;
    std::optional<float> monsterLevel_;

    std::shared_ptr<NetworkedAnimator> networkedAnimator_;
    NetworkedAnimator::DynamicTarget networkedAnimatorDynamicTarget_;

    std::shared_ptr<ActorMovementController> movementController_;
    std::shared_ptr<StatusController> statusController_;

    std::shared_ptr<EffectEmitter> effectEmitter_;

    // The set of damage source kinds that were used to kill this entity.
    StringSet deathDamageSourceKinds_;

    bool damageOnTouch_;
    bool aggressive_;

    bool knockedOut_;
    double knockoutTimer_;
    String deathParticleBurst_;
    String deathSound_;

    String activeSkillName_;
    Json dropPool_;

    Vec2F questIndicatorOffset_;

    List<std::shared_ptr<BehaviorState>> behaviors_;
    mutable LuaActorScript scriptComponent_;
    LuaAnimationScript scriptedAnimator_;

    NetElementData<List<PhysicsForceRegion>> physicsForces_;

    NetElementData<std::optional<float>> monsterLevelNetState_;
    NetElementBool damageOnTouchNetState_;
    NetElementData<StringSet> animationDamageParts_;
    NetElementData<List<DamageSource>> damageSources_;
    NetElementData<Json> dropPoolNetState_;
    NetElementBool aggressiveNetState_;
    NetElementBool knockedOutNetState_;
    NetElementString deathParticleBurstNetState_;
    NetElementString deathSoundNetState_;
    NetElementString activeSkillNameNetState_;
    NetElementData<std::optional<String>> name_;
    NetElementBool displayNametag_;
    InteractionField interactive_{InteractionFlag{*this}};

    List<ChatAction> pendingChatActions_;
    NetElementEvent newChatMessageEvent_;
    NetElementString chatMessage_;
    NetElementString chatPortrait_;

    NetElementData<DamageBarType> damageBar_;

    NetElementHashMap<String, Json> scriptedAnimationParameters_;
};

}  // namespace Star

export module star.monster;

export namespace Star {
using ::Star::Monster;
using ::Star::StatusController;
using ::Star::BehaviorState;
}  // namespace Star
