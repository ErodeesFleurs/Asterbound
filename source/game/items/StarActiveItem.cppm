module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.json_extra;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.poly;
import star.strong_typedef;
import star.bi_map;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.rpc_promise;
import star.a_star;
import std;
import star.lua;
import star.data_stream_extra;
import star.set;
import star.string;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.audio;
import star.map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.ordered_set;

import star.lua_root;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.drawable;
import star.item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.animation;
import star.particle;
import star.interaction_types;
import star.tile_damage;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.durability_item;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.uuid;
import star.humanoid;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.radio_message_database;
import star.player;
import star.emote_entity;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_containers;
import star.net_element_group;

namespace Star {
class Root;

class ActiveItem : public Item,
                   public DurabilityItem,
                   public virtual ToolUserItem,
                   public virtual NetElementGroup {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ActiveItem, Item, DurabilityItem, ToolUserItem, NetElementGroup>(*this,
                                                                                       query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ActiveItem>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ActiveItem>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& parameters = JsonObject());

    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]] std::expected<void, StarException> init(ToolUserEntity& owner,
                                                          ToolHand hand) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    [[nodiscard]] std::expected<void, StarException>
    update(float dt, FireMode fireMode, bool shifting,
           HashSet<MoveControlType> const& moves) override;

    [[nodiscard]] std::expected<List<DamageSource>, StarException> damage_sources() const override;
    [[nodiscard]] std::expected<List<PolyF>, StarException> shield_polys() const override;

    [[nodiscard]] std::expected<List<PhysicsForceRegion>, StarException>
    force_regions() const override;

    bool holding_item() const;
    std::optional<String> back_arm_frame() const;
    std::optional<String> front_arm_frame() const;
    bool two_handed_grip() const;
    bool recoil() const;
    bool outside_of_hand() const;

    float arm_angle() const;
    bool snap_pose() const {
        return snapPose_;
    }
    std::uint64_t light_pose_epoch() const {
        return lightPoseEpoch_;
    }
    std::optional<Direction> facing_direction() const;

    // Hand drawables are in hand-space, everything else is in world space.
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    hand_drawables(float interpolation = 1.0f) const;
    [[nodiscard]] std::expected<List<std::pair<Drawable, std::optional<EntityRenderLayer>>>,
                                StarException>
    entity_drawables() const;
    [[nodiscard]] std::expected<void, StarException>
    append_light_sources(List<LightSource>& lights, float interpolation = 1.0f) const;
    [[nodiscard]] std::expected<List<std::shared_ptr<AudioInstance>>, StarException>
    pull_new_audios();
    [[nodiscard]] std::expected<List<Particle>, StarException> pull_new_particles();

    std::optional<String> cursor() const;

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args = {});

    [[nodiscard]] std::expected<float, StarException> durability_status() override;
private:
    explicit ActiveItem(Root& root) : Item(root), script_(root), scriptedAnimator_(root) {}
    [[nodiscard]]
    std::expected<Vec2F, StarException> arm_position_(Vec2F const& offset) const;
    [[nodiscard]]
    std::expected<Vec2F, StarException> hand_position_(Vec2F const& offset) const;

    [[nodiscard]]
    std::expected<LuaCallbacks, StarException> make_active_item_callbacks_();
    [[nodiscard]]
    std::expected<LuaCallbacks, StarException> make_scripted_animation_callbacks_();

    std::uint64_t projectileRevision_ = 0;
    mutable LuaActionScript script_;

    std::shared_ptr<NetworkedAnimator> itemAnimator_;
    NetworkedAnimator::DynamicTarget itemAnimatorDynamicTarget_;

    mutable LuaAnimationScript scriptedAnimator_;

    HashMap<std::shared_ptr<AudioInstance>, Vec2F> activeAudio_;

    FireMode currentFireMode_;
    struct HandPose {
        float angle;
        std::uint64_t revision;
        std::optional<Direction> facing;
        bool recoil;
        bool holding;
        bool twoHanded;
    };
    std::optional<HandPose> pose_;
    float previousAngle_ = 0;
    bool snapPose_ = true;
    std::uint64_t lightPoseEpoch_ = 0;
    std::optional<String> cursor_;

    NetElementBool holdingItem_;
    NetElementData<std::optional<String>> backArmFrame_;
    NetElementData<std::optional<String>> frontArmFrame_;
    NetElementBool twoHandedGrip_;
    NetElementBool recoil_;
    NetElementBool outsideOfHand_;
    NetElementFloat armAngle_;
    NetElementData<std::optional<Direction>> facingDirection_;
    NetElementData<List<DamageSource>> damageSources_;
    NetElementData<List<DamageSource>> itemDamageSources_;
    NetElementData<List<PolyF>> shieldPolys_;
    NetElementData<List<PolyF>> itemShieldPolys_;
    NetElementData<List<PhysicsForceRegion>> forceRegions_;
    NetElementData<List<PhysicsForceRegion>> itemForceRegions_;
    NetElementHashMap<String, Json> scriptedAnimationParameters_;
};

}  // namespace Star

export module star.active_item;

export namespace Star {
using ::Star::ActiveItem;
}
