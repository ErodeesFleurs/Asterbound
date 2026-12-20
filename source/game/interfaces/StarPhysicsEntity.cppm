module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.id_map;
import star.poly;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.ordered_map;
import star.string;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;
import star.collision_block;

import star.force_regions;

import star.rect;
namespace Star {

struct PhysicsMovingCollision {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, PhysicsMovingCollision& pmc);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, PhysicsMovingCollision const& pmc);
    [[nodiscard]] static std::expected<PhysicsMovingCollision, StarException>
    from_json(Json const& json);

    RectF bound_box() const;

    void translate(Vec2F const& pos);

    bool operator==(PhysicsMovingCollision const& rhs) const;

    Vec2F position;
    PolyF collision;
    CollisionKind collisionKind;
    PhysicsCategoryFilter categoryFilter;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, PhysicsMovingCollision& pmc);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, PhysicsMovingCollision const& pmc);

struct MovingCollisionId {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, MovingCollisionId& mci);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, MovingCollisionId const& mci);
    MovingCollisionId();
    MovingCollisionId(EntityId physicsEntityId, std::size_t collisionIndex);

    bool operator==(MovingCollisionId const&) const = default;

    // Returns true if the MovingCollisionId is not empty, i.e. default
    // constructed
    bool valid() const;
    operator bool() const;

    EntityId physicsEntityId;
    std::size_t collisionIndex;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, MovingCollisionId& mci);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, MovingCollisionId const& mci);

template <typename Config>
concept enabled_force_config = requires(Config const& config) {
    { config.enabled.get() } -> std::convertible_to<bool>;
    { config.forceRegion } -> std::same_as<PhysicsForceRegion const&>;
};

template <enabled_force_config Config>
[[nodiscard]] List<PhysicsForceRegion>
collect_force_regions(OrderedHashMap<String, Config> const& configs, Entity const& source) {
    List<PhysicsForceRegion> forces;
    Vec2F position;
    for (auto const& entry : configs) {
        if (!entry.second.enabled.get())
            continue;
        if (forces.empty())
            position = source.position();
        auto& force = forces.emplace_back(entry.second.forceRegion);
        std::visit([&](physics_force_region auto& region) { region.translate(position); }, force);
    }
    return forces;
}

class PhysicsEntity : public virtual Entity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<PhysicsEntity, Entity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<PhysicsEntity>();
    }

    [[nodiscard]] virtual std::expected<List<PhysicsForceRegion>, StarException>
    force_regions() const;

    // Registration invariant: include disabled sources that can become active.
    virtual bool can_affect_motion() const {
        return true;
    }
    virtual std::size_t moving_collision_count() const;
    [[nodiscard]] virtual std::expected<std::optional<PhysicsMovingCollision>, StarException>
    moving_collision(std::size_t positionIndex) const;
};

}  // namespace Star

export module star.physics_entity;

export namespace Star {
using ::Star::collect_force_regions;
using ::Star::PhysicsEntity;
using ::Star::PhysicsMovingCollision;
using ::Star::MovingCollisionId;
}  // namespace Star
