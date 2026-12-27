module;
import std;
import star.format;
import star.type_identity;
import star.string;
import star.set;
import star.json;
import star.lua_components;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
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
import star.lua_root;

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

import star.status_effect_item;

namespace Star {

class FireableItem : public virtual ToolUserItem, public virtual StatusEffectItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<FireableItem, ToolUserItem, StatusEffectItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<FireableItem>();
    }

    FireableItem();
    ~FireableItem() override = default;

    FireableItem(FireableItem const& fireableItem);

    [[nodiscard]]
    virtual std::expected<void, StarException> fire(FireMode fireMode, bool shifting,
                                                    bool edgeTriggered);
    [[nodiscard]]
    virtual std::expected<void, StarException> end_fire(FireMode fireMode, bool shifting);
    virtual FireMode fire_mode() const;
    virtual float fire_timer() const;
    virtual void set_fire_timer(float newFireTimer);
    virtual float cooldown_time() const;
    virtual void set_cooldown_time(float newCooldownTime);
    virtual float windup_time() const;
    virtual void set_windup_time(float time);
    virtual bool ready() const;
    virtual bool firing() const;
    virtual bool in_use() const;
    virtual bool walk_while_firing() const;
    virtual bool stop_while_firing() const;
    [[nodiscard]]
    virtual std::expected<bool, StarException> windup() const;
    [[nodiscard]]
    virtual std::expected<void, StarException> trigger_cooldown();
    virtual bool cooling_down() const;
    virtual void set_cooling_down(bool coolingdown);
    virtual float time_firing() const;
    virtual void set_time_firing(float newTimeFiring);
    virtual Vec2F fire_position() const;
    virtual Vec2F hand_position() const;

    [[nodiscard]]
    std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand) override;
    [[nodiscard]]
    std::expected<void, StarException> uninit() override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;

    [[nodiscard]]
    std::expected<List<PersistentStatusEffect>, StarException> status_effects() const override;

    virtual bool valid_aim_pos(Vec2F const& aimPos);

    [[nodiscard]]
    std::expected<Json, StarException> fireable_param(String const& key) const;
    [[nodiscard]]
    std::expected<Json, StarException> fireable_param(String const& key,
                                                      Json const& defaultVal) const;
protected:
    [[nodiscard]]
    std::expected<void, StarException> initialize_fireable(Json const& params);
    [[nodiscard]]
    std::expected<void, StarException> set_params(Json const& params);
    [[nodiscard]]
    std::expected<void, StarException> set_fireable_param(String const& key, Json const& value);
    [[nodiscard]]
    virtual std::expected<void, StarException> start_triggered();
    [[nodiscard]]
    virtual std::expected<void, StarException> fire_triggered();
    void cancel_rejected_fire();

    // firePosition translated by the hand in the owner's space
    [[nodiscard]]
    std::expected<Vec2F, StarException> owner_fire_position() const;

    float fireTimer;
    float cooldownTime;
    float windupTime;
    bool fireWhenReady;
    bool startWhenReady;
    bool cooldown;
    bool alreadyInit;
    bool requireEdgeTrigger;

    bool attemptedFire;
    bool fireOnRelease;
    float timeFiring;
    bool startTimingFire;
    bool inUse;
    bool walkWhileFiring;
    bool stopWhileFiring;

    mutable std::optional<LuaWorldScript> scriptComponent;

    Json fireableParams;

    Vec2F handPosition;

    FireMode mode;
private:
    bool rejectedUntilPress_{};
};

}  // namespace Star

export module star.fireable_item;

export namespace Star {
using ::Star::FireableItem;
}
