module;
import std;
import star.string;
import star.list;
import star.json;
import star.format;

import star.vector;
import star.data_stream;
import star.game_types;
import star.damage_types;
import star.poly;
import star.world_geometry;
import star.strong_typedef;
import star.id_map;
import star.status_types;

import star.line;
namespace Star {

// The local shape belongs to a pinned receiver. Sample its pose on the owner
// and finish using the borrow before calling out to any other system.
struct DamageBodyPose {
    std::reference_wrapper<PolyF const> local;
    float rotation;
    Vec2F position;

    void transform(PolyF& body) const {
        body = local.get();
        body.rotate(rotation);
        body.translate(position);
    }
};

struct DamageSource {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, DamageSource const& source);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, DamageSource& source);

    using DamageArea = std::variant<std::monostate, PolyF, Line2F>;
    using Knockback = std::variant<std::monostate, float, Vec2F>;

    [[nodiscard]] static std::expected<DamageSource, StarException> create(Json const& v);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    DamageSource& translate(Vec2F const& position);

    [[nodiscard]] std::expected<bool, StarException>
    intersects_with_poly(WorldGeometry const& geometry, PolyF const& poly) const;
    struct RadialKnockback {
        Vec2F center;
        float strength;
        Vec2F momentum(WorldGeometry const& geometry, Vec2F target) const;
    };
    using KnockbackPlan = std::variant<Vec2F, RadialKnockback>;
    [[nodiscard]] KnockbackPlan prepare_knockback() const;

    bool operator==(DamageSource const&) const = default;

    DamageType damageType = DamageType::NoDamage;
    DamageArea damageArea;
    float damage = 0;

    bool trackSourceEntity = true;
    // The originating entity for the damage, which can be different than the
    // actual causing entity.  Optional, defaults to null_entity_id.
    EntityId sourceEntityId = NULL_ENTITY_ID;
    EntityDamageTeam team;

    // Applying damage will block other DamageSources with the same
    // damage_repeat_group from applying damage until the timeout expires, to
    // prevent damages being applied every tick.  This is optional, and if it is
    // omitted then the repeat group will instead be based on the causing entity
    // id.
    std::optional<String> damageRepeatGroup;
    // Can override the default repeat damage timeout with a custom timeout.
    std::optional<float> damageRepeatTimeout;

    String damageSourceKind;
    List<EphemeralStatusEffect> statusEffects;
    // Either directionless knockback momentum or directional knockback momentum
    Knockback knockback;
    // Should a collision check from the source entity to the impact center be
    // performed before applying the damage?
    bool rayCheck = false;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DamageSource const& source);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, DamageSource& source);

struct DamageRequest {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, DamageRequest const& request);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, DamageRequest& request);

    [[nodiscard]] static std::expected<DamageRequest, StarException> create(Json const& v);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;
    bool operator==(DamageRequest const&) const = default;

    HitType hitType = HitType::Hit;
    DamageType damageType = DamageType::Damage;
    float damage = 0;
    Vec2F knockbackMomentum;
    // May be different than the entity that actually caused damage, for example,
    // a player firing a projectile.
    EntityId sourceEntityId = NULL_ENTITY_ID;
    String damageSourceKind;
    List<EphemeralStatusEffect> statusEffects;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DamageRequest const& request);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, DamageRequest& request);

struct DamageNotification {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, DamageNotification const& notification);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, DamageNotification& notification);

    [[nodiscard]] static std::expected<DamageNotification, StarException> create(Json const& v);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;
    bool operator==(DamageNotification const&) const = default;

    EntityId sourceEntityId = NULL_ENTITY_ID;
    EntityId targetEntityId = NULL_ENTITY_ID;
    Vec2F position;
    float damageDealt = 0;
    float healthLost = 0;
    HitType hitType = HitType::Hit;
    String damageSourceKind;
    String targetMaterialKind;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DamageNotification const& notification);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, DamageNotification& notification);
}  // namespace Star

export module star.damage;

export namespace Star {
using ::Star::DamageBodyPose;
using ::Star::DamageSource;
using ::Star::DamageRequest;
using ::Star::DamageNotification;
}  // namespace Star
