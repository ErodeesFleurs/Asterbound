import std;
import star.format;
import star.json;
import star.json_extra;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.data_stream_extra;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.collision_block;
import star.force_regions;
import star.physics_entity;

import star.rect;
namespace Star {

std::expected<PhysicsMovingCollision, StarException>
PhysicsMovingCollision::fromJson(Json const& json) {
    PhysicsMovingCollision pmc;
    auto positionJson = json.opt("position");
    if (!positionJson)
        return std::unexpected(std::move(positionJson.error()));
    if (*positionJson) {
        auto position = json_to_vec2f(**positionJson);
        if (!position)
            return std::unexpected(std::move(position.error()));
        pmc.position = *position;
    }
    auto collisionJson = json.get("collision");
    if (!collisionJson)
        return std::unexpected(std::move(collisionJson.error()));
    auto collision = json_to_polyf(*collisionJson);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    pmc.collision = std::move(*collision);
    auto kindName = json.get_string("collisionKind", "block");
    if (!kindName)
        return std::unexpected(std::move(kindName.error()));
    auto kind = enum_value<CollisionKindNames>(*kindName);
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    pmc.collisionKind = *kind;
    auto filter = json_to_physics_category_filter(json);
    if (!filter)
        return std::unexpected(std::move(filter.error()));
    pmc.categoryFilter = std::move(*filter);
    return pmc;
}

RectF PhysicsMovingCollision::boundBox() const {
    return collision.bounding_box().translated(position);
}

void PhysicsMovingCollision::translate(Vec2F const& pos) {
    position += pos;
}

bool PhysicsMovingCollision::operator==(PhysicsMovingCollision const& rhs) const {
    return std::tie(position, collision, collisionKind, categoryFilter) ==
           std::tie(rhs.position, rhs.collision, rhs.collisionKind, rhs.categoryFilter);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, PhysicsMovingCollision& pmc) {
    PhysicsMovingCollision decoded;
    auto read = ds >> decoded.position >> decoded.collision >> decoded.collisionKind >>
                decoded.categoryFilter;
    if (!read)
        return std::unexpected(std::move(read.error()));
    pmc = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, PhysicsMovingCollision const& pmc) {
    return ds << pmc.position << pmc.collision << pmc.collisionKind << pmc.categoryFilter;
}

MovingCollisionId::MovingCollisionId() : physics_entity_id(null_entity_id), collision_index(0) {}

MovingCollisionId::MovingCollisionId(EntityId physics_entity_id, std::size_t collision_index)
    : physics_entity_id(physics_entity_id),
      collision_index(collision_index) {}

bool MovingCollisionId::valid() const {
    return physics_entity_id != null_entity_id;
}

MovingCollisionId::operator bool() const {
    return valid();
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, MovingCollisionId& mci) {
    MovingCollisionId decoded;
    auto id = ds.read(decoded.physics_entity_id);
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto index = ds.read_vlq_s(decoded.collision_index);
    if (!index)
        return std::unexpected(std::move(index.error()));
    mci = decoded;
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, MovingCollisionId const& mci) {
    auto id = ds.write(mci.physics_entity_id);
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto index = ds.write_vlq_s(mci.collision_index);
    if (!index)
        return std::unexpected(std::move(index.error()));
    return std::ref(ds);
}

std::expected<List<PhysicsForceRegion>, StarException> PhysicsEntity::force_regions() const {
    return List<PhysicsForceRegion>{};
}

std::size_t PhysicsEntity::moving_collision_count() const {
    return 0;
}

std::expected<std::optional<PhysicsMovingCollision>, StarException>
PhysicsEntity::moving_collision(std::size_t) const {
    return {};
}

}  // namespace Star
