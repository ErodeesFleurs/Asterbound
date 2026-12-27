import std;
import star.format;
import star.string;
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
import star.rpc_promise;
import star.lua;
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
import star.root;
import star.world_services;
import star.simulation_boundary;
import star.world;
import star.scripted_entity;

import star.line;
import star.rect;
import star.math_common;
namespace Star {

namespace {
std::atomic<std::uint64_t> gNextOperationDomain{1};
}

World::World(Root& root)
    : root_(root),
      services_(root),
      operationDomain_(gNextOperationDomain.fetch_add(1, std::memory_order_relaxed)) {}

OperationOrigin World::operation_origin() const {
    return OperationScope::current_(operationDomain_).origin;
}

bool World::origin_active(OperationOrigin const& origin) const {
    return origin.connection() == SERVER_CONNECTION_ID ||
           origin.same_session(connection_origin(origin.connection()));
}

EntityId World::origin_player(OperationOrigin const& origin) const {
    if (origin.player() != NULL_ENTITY_ID && origin_active(origin)) {
        if (auto actor = entity(origin.player()); actor &&
                                                  actor->entity_type() == EntityType::Player &&
                                                  actor->operation_origin() == origin)
            return origin.player();
    }
    return NULL_ENTITY_ID;
}

WorldAction World::trace_timer(WorldAction action) const {
    if (!action)
        return action;
    auto origin = operation_origin();
    auto trace = capture_entity_trace();
    if (!trace && origin.connection() == SERVER_CONNECTION_ID)
        return action;
    return [origin = std::move(origin), trace = std::move(trace),
            action = std::move(action)](World& world) {
        OperationScope operation(world, origin);
        EntityTraceScope parent(trace);
        EntityTraceScope timer("timer");
        return action(world).transform_error(with_entity_trace);
    };
}

std::expected<RpcPromise<Json>, StarException>
World::send_script_message(std::variant<EntityId, String> const& target, String const& message,
                           JsonArray const& args) {
    // Unique target strings can be private player UUIDs.
    EntityTraceScope send(std::holds_alternative<EntityId>(target) ? std::get<EntityId>(target)
                                                                   : NULL_ENTITY_ID,
                          "sendEntityMessage", message.utf8());
    auto result = send_entity_message(target, message, args);
    if (!result)
        return std::unexpected(with_entity_trace(std::move(result.error())));
    result->set_trigger_trace(EntityTraceScope::capture(result->trigger_trace()));
    return result;
}

bool World::is_server() const {
    return connection() == SERVER_CONNECTION_ID;
}

bool World::is_client() const {
    return !is_server();
}

std::expected<List<std::shared_ptr<Entity>>, StarException>
World::entity_query(RectF const& boundBox, EntityFilter selector) const {
    List<std::shared_ptr<Entity>> list;
    if (auto scanned =
            for_each_entity(boundBox,
                            [&](std::shared_ptr<Entity> const& entity)
                                -> std::expected<void, StarException> {
                                if (selector) {
                                    auto accepted = selector(entity);
                                    if (!accepted)
                                        return std::unexpected(std::move(accepted.error()));
                                    if (!*accepted)
                                        return {};
                                }
                                list.push_back(entity);
                                return {};
                            });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    return list;
}

std::expected<List<std::shared_ptr<Entity>>, StarException>
World::entity_line_query(Vec2F const& begin, Vec2F const& end, EntityFilter selector) const {
    List<std::shared_ptr<Entity>> list;
    if (auto scanned =
            for_each_entity_line(begin, end,
                                 [&](std::shared_ptr<Entity> const& entity)
                                     -> std::expected<void, StarException> {
                                     if (selector) {
                                         auto accepted = selector(entity);
                                         if (!accepted)
                                             return std::unexpected(std::move(accepted.error()));
                                         if (!*accepted)
                                             return {};
                                     }
                                     list.push_back(entity);
                                     return {};
                                 });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    return list;
}

std::expected<List<std::shared_ptr<TileEntity>>, StarException>
World::entities_at_tile(Vec2I const& pos, EntityFilter selector) const {
    List<std::shared_ptr<TileEntity>> list;
    if (auto scanned =
            for_each_entity_at_tile(pos,
                                    [&](std::shared_ptr<TileEntity> const& entity)
                                        -> std::expected<void, StarException> {
                                        if (selector) {
                                            auto accepted = selector(entity);
                                            if (!accepted)
                                                return std::unexpected(std::move(accepted.error()));
                                            if (!*accepted)
                                                return {};
                                        }
                                        list.push_back(entity);
                                        return {};
                                    });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    return list;
}

std::expected<List<Vec2I>, StarException> World::find_empty_tiles(Vec2I pos, unsigned maxDist,
                                                                  std::size_t maxAmount,
                                                                  bool excludeEphemeral) const {
    List<Vec2I> res;
    auto occupied = tile_is_occupied(pos, TileLayer::Foreground, excludeEphemeral);
    if (!occupied)
        return std::unexpected(std::move(occupied.error()));
    if (!*occupied)
        res.push_back(pos);

    if (res.size() >= maxAmount)
        return res;

    // searches manhattan distance counterclockwise from right
    for (int distance = 1; distance <= static_cast<int>(maxDist); distance++) {
        const int totalSpots = 4 * distance;
        int xDiff = distance;
        int yDiff = 0;
        int dx = -1;
        int dy = 1;
        for (int i = 0; i < totalSpots; i++) {
            auto nextOccupied = tile_is_occupied(pos + Vec2I(xDiff, yDiff), TileLayer::Foreground);
            if (!nextOccupied)
                return std::unexpected(std::move(nextOccupied.error()));
            if (!*nextOccupied) {
                res.push_back(pos + Vec2I(xDiff, yDiff));
                if (res.size() >= maxAmount) {
                    return res;
                }
            }
            xDiff += dx;
            yDiff += dy;
            if (std::abs(xDiff) == distance)
                dx *= -1;
            if (std::abs(yDiff) == distance)
                dy *= -1;
        }
    }

    return res;
}

std::expected<bool, StarException> World::modify_tile(Vec2I const& pos,
                                                      TileModification const& modification,
                                                      bool allowEntityOverlap) {
    auto remaining = apply_tile_modifications({{pos, modification}}, allowEntityOverlap);
    if (!remaining)
        return std::unexpected(std::move(remaining.error()));
    return remaining->empty();
}

std::expected<TileDamageResult, StarException>
World::damage_tile(Vec2I const& tilePosition, TileLayer layer, Vec2F const& sourcePosition,
                   TileDamage const& tileDamage, std::optional<EntityId> sourceEntity) {
    return damage_tiles({tilePosition}, layer, sourcePosition, tileDamage, sourceEntity);
}

std::expected<std::shared_ptr<Entity>, StarException>
World::closest_entity_in_sight(Vec2F const& center, float radius, CollisionSet const& collisionSet,
                               EntityFilter selector) const {
    return closest_entity(center, radius,
                          [this, center, collisionSet,
                           selector = std::move(selector)](std::shared_ptr<Entity> const& entity)
                              -> std::expected<bool, StarException> {
                              if (selector) {
                                  auto accepted = selector(entity);
                                  if (!accepted)
                                      return accepted;
                                  if (!*accepted)
                                      return false;
                              }
                              auto collision =
                                  line_tile_collision(center, entity->position(), collisionSet);
                              if (!collision)
                                  return collision;
                              return !*collision;
                          });
}

std::expected<bool, StarException> World::point_collision(Vec2F const& point,
                                                          CollisionSet const& collisionSet) const {
    return collision_blocks_satisfy(RectI::with_center(Vec2I(point), {3, 3}),
                                    [&](CollisionBlock const& block)
                                        -> std::expected<bool, StarException> {
                                        return collisionSet.contains(block.kind) &&
                                               block.poly.contains(point);
                                    });
}

std::expected<std::optional<std::pair<Vec2F, std::optional<Vec2F>>>, StarException>
World::line_collision(Line2F const& line, CollisionSet const& collisionSet) const {
    auto const& geometry = this->geometry();
    auto delta = line.diff();
    std::optional<float> closest;
    std::optional<Vec2F> normal;
    auto region = RectI::integral(RectF::bound_box_of(line.min(), line.max()).padded(1));
    if (auto scanned =
            for_each_collision_block(region,
                                     [&](CollisionBlock const& block)
                                         -> std::expected<void, StarException> {
                                         if (!block.poly.empty() &&
                                             collisionSet.contains(block.kind)) {
                                             auto start = geometry.nearest_to(block.poly.center(),
                                                                              line.min());
                                             auto hit = block.poly.line_intersection(
                                                 Line2F(start, start + delta));
                                             if (hit && (!closest || hit->along < *closest)) {
                                                 closest = hit->along;
                                                 normal = hit->intersectedSide.transform(
                                                     [&](std::size_t side) {
                                                         return block.poly.normal(side);
                                                     });
                                             }
                                         }
                                         return {};
                                     });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    if (closest)
        return std::make_pair(line.eval(*closest), normal);
    return {};
}

std::expected<bool, StarException> World::poly_collision(PolyF const& poly,
                                                         CollisionSet const& collisionSet) const {
    auto const& geometry = this->geometry();
    auto polyCenter = poly.center();
    PolyF translated;
    return collision_blocks_satisfy(RectI::integral(poly.bounding_box()).padded(1),
                                    [&](CollisionBlock const& block)
                                        -> std::expected<bool, StarException> {
                                        if (!collisionSet.contains(block.kind))
                                            return false;
                                        auto center = block.poly.center();
                                        auto offset =
                                            geometry.nearest_to(polyCenter, center) - center;
                                        if (offset == Vec2F())
                                            return poly.intersects(block.poly);
                                        translated = block.poly;
                                        translated.translate(offset);
                                        return poly.intersects(translated);
                                    });
}

}  // namespace Star
