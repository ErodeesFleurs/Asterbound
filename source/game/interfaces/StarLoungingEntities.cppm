module;
import std;
import star.format;
import star.type_identity;
import star.set;
import star.json;
import star.id_map;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.vector;
import star.game_types;
import star.strong_typedef;
import star.bi_map;

import star.drawable;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;

import star.anchorable_entity;
import star.entity_rendering_types;

namespace Star {

class World;

enum class LoungeOrientation { None, Sit, Lay, Stand };
inline constexpr auto LOUNGE_ORIENTATION_NAMES =
    sorted_enum_names(std::to_array<std::pair<LoungeOrientation, std::string_view>>({
        {LoungeOrientation::None, "none"},
        {LoungeOrientation::Sit, "sit"},
        {LoungeOrientation::Lay, "lay"},
        {LoungeOrientation::Stand, "stand"},
    }));

enum class LoungeControl {
    Left,
    Right,
    Down,
    Up,
    Jump,
    PrimaryFire,
    AltFire,
    Special1,
    Special2,
    Special3,
    Walk
};
inline constexpr auto LOUNGE_CONTROL_NAMES =
    sorted_enum_names(std::to_array<std::pair<LoungeControl, std::string_view>>({
        {LoungeControl::Left, "Left"},
        {LoungeControl::Right, "Right"},
        {LoungeControl::Down, "Down"},
        {LoungeControl::Up, "Up"},
        {LoungeControl::Jump, "Jump"},
        {LoungeControl::PrimaryFire, "PrimaryFire"},
        {LoungeControl::AltFire, "AltFire"},
        {LoungeControl::Special1, "Special1"},
        {LoungeControl::Special2, "Special2"},
        {LoungeControl::Special3, "Special3"},
        {LoungeControl::Walk, "Walk"},
    }));

struct LoungeAnchor : EntityAnchor {
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LoungeAnchor, EntityAnchor>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<LoungeAnchor>();
    }

    LoungeOrientation orientation;
    EntityRenderLayer loungeRenderLayer;
    bool controllable;
    List<PersistentStatusEffect> statusEffects;
    StringSet effectEmitters;
    std::optional<String> emote;
    std::optional<String> dance;
    std::optional<Directives> directives;
    JsonObject armorCosmeticOverrides;
    std::optional<String> cursorOverride;
    std::optional<bool> suppressTools;
    bool cameraFocus;
};

// Extends an AnchorableEntity to have more specific effects when anchoring,
// such as status effects and lounge controls.  All LoungeableEntity methods
// may be called on both the master and slave.
class LoungeableEntity : public AnchorableEntity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LoungeableEntity, AnchorableEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<LoungeableEntity>();
    }

    std::size_t anchor_count() const override = 0;
    [[nodiscard]] std::expected<std::shared_ptr<EntityAnchor const>, StarException>
    anchor(std::size_t anchorPositionIndex) const override;
    [[nodiscard]] virtual std::expected<std::shared_ptr<LoungeAnchor const>, StarException>
    lounge_anchor(std::size_t anchorPositionIndex) const = 0;

    // Default does nothing.
    [[nodiscard]] virtual std::expected<void, StarException>
    lounge_control(std::size_t anchorPositionIndex, LoungeControl loungeControl);
    [[nodiscard]] virtual std::expected<void, StarException>
    lounge_aim(std::size_t anchorPositionIndex, Vec2F const& aimPosition);

    // Queries around this entity's meta_bound_box for any LoungingEntities
    // reporting that they are lounging in this entity, and returns ones that are
    // lounging in the given position.
    [[nodiscard]] std::expected<Set<EntityId>, StarException>
    entities_lounging_in(std::size_t anchorPositionIndex) const;
    // Returns pairs of entity ids, and the position they are lounging in.
    [[nodiscard]] std::expected<Set<std::pair<EntityId, std::size_t>>, StarException>
    entities_lounging() const;
};

// Any lounging entity should report the entity it is lounging in on both
// master and slave, so that lounging entities can cooperate and avoid lounging
// in the same spot.
class LoungingEntity : public virtual Entity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LoungingEntity, Entity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<LoungingEntity>();
    }

    virtual std::optional<EntityAnchorState> lounging_in() const = 0;
    // Returns true if the entity is in a lounge achor, but other entities are
    // also reporting being in that lounge anchor.
    [[nodiscard]] std::expected<bool, StarException> in_conflicting_lounge_anchor() const;
};

}  // namespace Star

export module star.lounging_entities;

export namespace Star {
using ::Star::World;
using ::Star::LoungeAnchor;
using ::Star::LoungeableEntity;
using ::Star::LoungingEntity;
using ::Star::LoungeOrientation;
using ::Star::LOUNGE_ORIENTATION_NAMES;
using ::Star::LoungeControl;
using ::Star::LOUNGE_CONTROL_NAMES;
}  // namespace Star
