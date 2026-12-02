module;
import std;
import star.type_identity;
import star.set;
import star.format;
import star.json;
import star.json_extra;
import star.id_map;
import star.casting;
import star.data_stream;
import star.game_types;
import star.poly;
import star.vector;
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
import star.item;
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

namespace Star {

struct ToolUserItemExceptionTag {
    static constexpr std::string_view name() {
        return "ToolUserItemException";
    }
};
using ToolUserItemException = StarError<ToolUserItemExceptionTag, StarException>;

// FIXME: You know what another name for an item that a tool user uses is?  A
// Tool.  Three words when one will do, rename.
class ToolUserItem {
public:
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<ToolUserItem>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<ToolUserItem>();
    }

    ToolUserItem();
    virtual ~ToolUserItem() = default;

    // Owner must be initialized when a ToolUserItem is initialized, and the item
    // must be uninitialized before its owner is uninitialized.
    [[nodiscard]]
    virtual std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand);
    [[nodiscard]]
    virtual std::expected<void, StarException> uninit();

    // Default implementation does nothing
    [[nodiscard]]
    virtual std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                                      HashSet<MoveControlType> const& moves);

    // Default implementations return empty list
    [[nodiscard]]
    virtual std::expected<List<DamageSource>, StarException> damage_sources() const;
    [[nodiscard]]
    virtual std::expected<List<PolyF>, StarException> shield_polys() const;
    [[nodiscard]]
    virtual std::expected<List<PhysicsForceRegion>, StarException> force_regions() const;

    bool initialized() const;

    // Accessors report an error when initialized() is false.
    [[nodiscard]]
    std::expected<std::reference_wrapper<ToolUserEntity>, StarException> owner() const;
    [[nodiscard]]
    std::expected<EntityMode, StarException> entity_mode() const;
    [[nodiscard]]
    std::expected<ToolHand, StarException> hand() const;
    [[nodiscard]]
    std::expected<std::reference_wrapper<World>, StarException> world() const;
protected:
    struct HandheldLight {
        Vec2F drawableOffset;
        Vec2F lightOffset;
        Vec3F color;
        float pointBeam;
        float beamAmbience;
    };

    struct AimedHand {
        Vec2F aimPosition;
        Vec2F position;
        float angle;
    };

    // The two offsets in the returned configuration are in tiles.
    [[nodiscard]]
    static std::expected<HandheldLight, StarException> parse_handheld_light(Item const& item,
                                                                            float unitsPerTile) {
        auto handPosition = item.instance_value("handPosition").and_then(json_to_vec2f);
        if (!handPosition)
            return std::unexpected(std::move(handPosition.error()));
        auto lightPosition = item.instance_value("lightPosition").and_then(json_to_vec2f);
        if (!lightPosition)
            return std::unexpected(std::move(lightPosition.error()));
        auto color = item.instance_value("lightColor").and_then(json_to_color);
        if (!color)
            return std::unexpected(std::move(color.error()));
        auto pointBeam = item.instance_value("beamLevel").and_then([](Json const& value) {
            return value.to_float();
        });
        if (!pointBeam)
            return std::unexpected(std::move(pointBeam.error()));
        auto beamAmbience = item.instance_value("beamAmbience").and_then([](Json const& value) {
            return value.to_float();
        });
        if (!beamAmbience)
            return std::unexpected(std::move(beamAmbience.error()));
        return HandheldLight{-*handPosition / unitsPerTile,
                             (*lightPosition - *handPosition) / unitsPerTile, color->to_rgb_f(),
                             *pointBeam, *beamAmbience};
    }

    [[nodiscard]]
    std::expected<AimedHand, StarException> aimed_hand(Vec2F const& offset) const {
        auto worldResult = world();
        if (!worldResult)
            return std::unexpected(std::move(worldResult.error()));
        auto ownerResult = owner();
        if (!ownerResult)
            return std::unexpected(std::move(ownerResult.error()));
        auto handResult = hand();
        if (!handResult)
            return std::unexpected(std::move(handResult.error()));

        auto const& toolOwner = ownerResult->get();
        auto aimPosition = toolOwner.aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        auto position = toolOwner.hand_position(*handResult, offset);
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto ownerPosition = toolOwner.position();
        return AimedHand{*aimPosition, ownerPosition + *position,
                         worldResult->get().geometry().diff(*aimPosition, ownerPosition).angle()};
    }

    [[nodiscard]]
    std::expected<void, StarException> append_handheld_light(List<LightSource>& lights,
                                                             HandheldLight const& light) const {
        if (!initialized())
            return {};
        auto pose = aimed_hand(light.lightOffset);
        if (!pose)
            return std::unexpected(std::move(pose.error()));
        lights.emplace_back(pose->position, light.color, LightType::Point, light.pointBeam,
                            pose->angle, light.beamAmbience);
        return {};
    }
private:
    std::optional<std::reference_wrapper<ToolUserEntity>> owner_;
    std::optional<ToolHand> hand_;
};

}  // namespace Star

export module star.tool_user_item;

export namespace Star {
using ::Star::ToolUserItemExceptionTag;
using ::Star::ToolUserItemException;
using ::Star::ToolUserItem;
}  // namespace Star
