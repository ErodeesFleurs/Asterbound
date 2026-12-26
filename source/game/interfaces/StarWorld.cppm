module;
import std;
import star.format;
import star.type_identity;
import star.string;
import star.lua;
import star.json;
import star.id_map;
import star.poly;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.simulation_boundary;
import star.platformer_astar_types;
import star.world_services;
import star.liquid_types;
import star.material_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.set;
import star.rpc_promise;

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

import star.line;
import star.rect;
namespace Star {

class World;
class Root;
class TileEntity;
class ScriptedEntity;

class World {
public:
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<World>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<World>();
    }

    explicit World(Root& root);
    WorldServices const& services() const& noexcept {
        return services_;
    }
    WorldServices const& services() const&& = delete;
    Root& root() const {
        return root_;
    }
    virtual ~World() = default;

    // Will remain constant throughout the life of the world.
    virtual ConnectionId connection() const = 0;

    // The origin is historical. Resolve it against this world's current
    // admissions before acting on a connection or addressing a live player.
    virtual OperationOrigin connection_origin(ConnectionId) const {
        return {};
    }
    OperationOrigin operation_origin() const;
    bool origin_active(OperationOrigin const& origin) const;
    EntityId origin_player(OperationOrigin const& origin) const;
    virtual bool has_world_permission(WorldPermissionType) const {
        return true;
    }
    // Clients cannot resolve the server-side origin of a replicated target.
    // The authoritative world checks the sender and the target together.
    virtual bool can_interact_with(Entity const&) const {
        return true;
    }
    virtual WorldGeometry geometry() const = 0;

    // Update frame counter.  Returns the frame that is *currently* being
    // updated, not the *last* frame, so during the first call to update(), this
    // would return 1
    virtual std::uint64_t current_step() const = 0;
    virtual std::optional<std::reference_wrapper<platformer_a_star::NavigationQueue>>
    navigation_queue() {
        return {};
    }

    [[nodiscard]] virtual WorldSnapshot snapshot() const {
        return {connection(), geometry(), current_step()};
    }

    // All methods that take int parameters wrap around or clamp so that all int
    // values are valid world indexes.

    virtual MaterialId material(Vec2I const& position, TileLayer layer) const = 0;
    virtual MaterialHue material_hue_shift(Vec2I const& position, TileLayer layer) const = 0;
    virtual ModId mod(Vec2I const& position, TileLayer layer) const = 0;
    virtual MaterialHue mod_hue_shift(Vec2I const& position, TileLayer layer) const = 0;
    virtual MaterialColorVariant color_variant(Vec2I const& position, TileLayer layer) const = 0;
    virtual LiquidLevel liquid_level(Vec2I const& pos) const = 0;
    [[nodiscard]] virtual std::expected<LiquidLevel, StarException>
    liquid_level(RectF const& region) const = 0;

    // Tests a single modification without building a batch.
    [[nodiscard]] virtual std::expected<bool, StarException>
    can_modify_tile(Vec2I const& pos, TileModification const& modification,
                    bool allowEntityOverlap) const = 0;
    // Tests a tile modification list and returns the ones that are valid.
    [[nodiscard]] virtual std::expected<TileModificationList, StarException>
    valid_tile_modifications(TileModificationList const& modificationList,
                             bool allowEntityOverlap) const = 0;
    // Apply a list of tile modifications in the best order to apply as many
    // possible, and returns the modifications that could not be applied.
    [[nodiscard]] virtual std::expected<TileModificationList, StarException>
    apply_tile_modifications(TileModificationList const& modificationList,
                             bool allowEntityOverlap) = 0;
    // Swap existing tiles for ones defined in the modification list,
    // and returns the modifications that could not be applied.
    [[nodiscard]] virtual std::expected<TileModificationList, StarException>
    replace_tiles(TileModificationList const& modificationList, TileDamage const& tileDamage,
                  bool applyDamage = false) = 0;
    // If an applied damage would destroy a tile
    [[nodiscard]] virtual std::expected<bool, StarException>
    damage_would_destroy(Vec2I const& pos, TileLayer layer, TileDamage const& tileDamage) const = 0;

    virtual bool is_tile_protected(Vec2I const& pos) const = 0;

    virtual std::shared_ptr<Entity> entity(EntityId entityId) const = 0;
    virtual std::optional<EntityDamageTeam> entity_damage_team(EntityId id) const {
        if (auto owner = entity(id))
            return owner->damage_state().team;
        return {};
    }
    // Snapshot in iteration order for callbacks that may remove entities.
    virtual List<EntityId> entity_ids() const = 0;
    // *If* the entity is initialized immediately and locally, then will use the
    // passed in pointer directly and initialize it, and entity will have a valid
    // id in this world and be ready for use.  This is always the case on the
    // server, but not *always* the case on the client.
    [[nodiscard]] virtual std::expected<void, StarException>
    add_entity(std::shared_ptr<Entity> const& entity, EntityId entityId = NULL_ENTITY_ID) = 0;

    [[nodiscard]] virtual std::expected<std::shared_ptr<Entity>, StarException>
    closest_entity(Vec2F const& center, float radius, EntityFilter selector = {}) const = 0;

    [[nodiscard]] virtual std::expected<void, StarException>
    for_all_entities(EntityCallback entityCallback) const = 0;

    // Query here is a fuzzy query based on meta_bound_box
    [[nodiscard]] virtual std::expected<void, StarException>
    for_each_entity(RectF const& boundBox, EntityCallback entityCallback) const = 0;
    // Same encounter order and callback lifetime as the exhaustive query.
    [[nodiscard]] virtual std::expected<void, StarException>
    for_each_actor(std::optional<RectF> const& bounds, EntityCallback callback,
                   ActorFilter filter = {}) const {
        auto visit = [&](auto const& owner) -> std::expected<void, StarException> {
            auto type = owner->entity_type();
            if (is_actor_type(type) && filter.accepts(type, owner->entity_id()))
                return callback(owner);
            return {};
        };
        return bounds ? for_each_entity(*bounds, visit) : for_all_entities(visit);
    }
    // Conservative broad phase. Callers still check capability and active state.
    [[nodiscard]] virtual std::expected<void, StarException>
    for_each_physics_candidate(RectF const& bounds, EntityCallback callback) const {
        return for_each_entity(bounds, std::move(callback));
    }
    // Same traversal and failure order as for_each_entity; no live effect
    // list or area is cached across environmental samples.
    [[nodiscard]] virtual std::expected<void, StarException>
    for_each_status_source(RectF const& bounds, EntityCallback callback) const {
        return for_each_entity(bounds, std::move(callback));
    }
    // Fuzzy meta_bound_box query for intersecting the given line.
    [[nodiscard]] virtual std::expected<void, StarException>
    for_each_entity_line(Vec2F const& begin, Vec2F const& end,
                         EntityCallback entityCallback) const = 0;
    // Performs action for all entities that occupies the given tile position
    // (only entity types laid out in the tile grid).
    [[nodiscard]] virtual std::expected<void, StarException>
    for_each_entity_at_tile(Vec2I const& pos,
                            EntityCallbackOf<TileEntity> entityCallback) const = 0;

    // Like forEachEntity, but stops scanning when entityFilter returns true, and
    // returns the shared entity pointer found, otherwise returns a null pointer.
    [[nodiscard]] virtual std::expected<std::shared_ptr<Entity>, StarException>
    find_entity(RectF const& boundBox, EntityFilter entityFilter) const = 0;
    [[nodiscard]] virtual std::expected<std::shared_ptr<Entity>, StarException>
    find_entity_line(Vec2F const& begin, Vec2F const& end, EntityFilter entityFilter) const = 0;
    [[nodiscard]] virtual std::expected<std::shared_ptr<Entity>, StarException>
    find_entity_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> entityFilter) const = 0;

    // Is the given tile layer and position occupied by an entity or block?
    [[nodiscard]] virtual std::expected<bool, StarException>
    tile_is_occupied(Vec2I const& pos, TileLayer layer, bool includeEphemeral = false,
                     bool checkCollision = false) const = 0;

    // Returns the collision kind of a tile.
    [[nodiscard]] virtual std::expected<CollisionKind, StarException>
    tile_collision_kind(Vec2I const& pos) const = 0;

    // Iterate over the collision block for each tile in the region.  Collision
    // polys for tiles can extend to a maximum of 1 tile outside of the natural
    // tile bounds.
    [[nodiscard]] virtual std::expected<bool, StarException> collision_blocks_satisfy(
        RectI const& region,
        std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate)
        const = 0;
    template <typename Visitor>
    requires std::invocable<Visitor&, CollisionBlock const&> &&
             std::same_as<std::invoke_result_t<Visitor&, CollisionBlock const&>,
                          std::expected<void, StarException>>
    [[nodiscard]] std::expected<void, StarException>
    for_each_collision_block(RectI const& region, Visitor&& visitor) const {
        auto scanned =
            collision_blocks_satisfy(region,
                                     [&](CollisionBlock const& block)
                                         -> std::expected<bool, StarException> {
                                         if (auto result = std::invoke(visitor, block); !result)
                                             return std::unexpected(std::move(result.error()));
                                         return false;
                                     });
        if (!scanned)
            return std::unexpected(std::move(scanned.error()));
        return {};
    }

    // Is there some connectable tile / tile based entity in this position?  If
    // tilesOnly is true, only checks to see whether that tile is a connectable
    // material.
    [[nodiscard]] virtual std::expected<bool, StarException>
    is_tile_connectable(Vec2I const& pos, TileLayer layer, bool tilesOnly = false) const = 0;

    // Returns whether or not a given point is inside any colliding tile.  If
    // collisionSet is Dynamic or Static, then does not intersect with platforms.
    [[nodiscard]] virtual std::expected<bool, StarException>
    point_tile_collision(Vec2F const& point,
                         CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const = 0;

    // Returns whether line intersects with any colliding tiles.
    [[nodiscard]] virtual std::expected<bool, StarException>
    line_tile_collision(Vec2F const& begin, Vec2F const& end,
                        CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const = 0;
    // Excluded positions use the unwrapped coordinates of the line traversal.
    [[nodiscard]] virtual std::expected<bool, StarException> line_tile_collision_excluding(
        Vec2F const& begin, Vec2F const& end, Vec2I const& excludedPosition,
        Set<Vec2I> const& excludedSpaces,
        CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const = 0;
    [[nodiscard]] virtual std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
    line_tile_collision_point(Vec2F const& begin, Vec2F const& end,
                              CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const = 0;

    // Returns a list of all the collidable tiles along the given line.
    [[nodiscard]] virtual std::expected<List<Vec2I>, StarException>
    colliding_tiles_along_line(Vec2F const& begin, Vec2F const& end,
                               CollisionSet const& collisionSet = DEFAULT_COLLISION_SET,
                               int maxSize = -1, bool includeEdges = true) const = 0;

    // Returns whether the given rect contains any colliding tiles.
    [[nodiscard]] virtual std::expected<bool, StarException>
    rect_tile_collision(RectI const& region,
                        CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const = 0;

    // Damage multiple tiles, avoiding duplication (objects or plants that occupy
    // more than one tile
    // position are only damaged once)
    [[nodiscard]] virtual std::expected<TileDamageResult, StarException>
    damage_tiles(List<Vec2I> const& tilePositions, TileLayer layer, Vec2F const& sourcePosition,
                 TileDamage const& tileDamage, std::optional<EntityId> sourceEntity = {}) = 0;

    [[nodiscard]] virtual std::expected<std::shared_ptr<InteractiveEntity>, StarException>
    get_interactive_in_range(Vec2F const& targetPosition, Vec2F const& sourcePosition,
                             float maxRange) const = 0;
    // Can the target entity be reached from the given position within the given radius?
    [[nodiscard]] virtual std::expected<bool, StarException>
    can_reach_entity(Vec2F const& position, float radius, EntityId targetEntity,
                     bool preferInteractive = true) const = 0;
    [[nodiscard]] virtual std::expected<RpcPromise<InteractAction>, StarException>
    interact(InteractRequest const& request) = 0;

    [[nodiscard]] virtual std::expected<float, StarException> gravity(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<float, StarException>
    wind_level(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<float, StarException>
    light_level(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<bool, StarException> breathable(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<float, StarException> threat_level() const = 0;
    [[nodiscard]] virtual std::expected<StringList, StarException>
    environment_status_effects(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<StringList, StarException>
    weather_status_effects(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<bool, StarException>
    exposed_to_weather(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<std::optional<String>, StarException>
    active_weather(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<bool, StarException>
    is_underground(Vec2F const& pos) const = 0;
    [[nodiscard]] virtual std::expected<bool, StarException> disable_death_drops() const = 0;
    // Borrow only during the current world-thread operation, never across a template change or teardown.
    [[nodiscard]] virtual std::span<PhysicsForceRegion const> force_regions() const = 0;

    // Gets / sets world-wide properties
    [[nodiscard]] virtual std::expected<Json, StarException>
    get_property(String const& propertyName, Json const& def = {}) const = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_property(String const& propertyName, Json const& property) = 0;

    virtual void timer(float delay, WorldAction worldAction) = 0;
    [[nodiscard]] WorldAction trace_timer(WorldAction action) const;
    virtual double epoch_time() const = 0;
    virtual std::uint32_t day() const = 0;
    virtual float day_length() const = 0;
    virtual float time_of_day() const = 0;

    virtual std::shared_ptr<LuaRoot> lua_root() = 0;
    [[nodiscard]] virtual std::expected<StringMap<LuaCallbacks>, StarException>
    lua_thread_callbacks() const = 0;

    // Locate a unique entity, if the target is local, the promise will be
    // finished before being returned.  If the unique entity is not found, the
    // promise will fail.
    [[nodiscard]] virtual std::expected<RpcPromise<Vec2F>, StarException>
    find_unique_entity(String const& uniqueEntityId) = 0;

    // Send a message to a local or remote scripted entity.  If the target is
    // local, the promise will be finished before being returned.  Entity id can
    // either be EntityId or a uniqueId.
    [[nodiscard]] virtual std::expected<RpcPromise<Json>, StarException>
    send_entity_message(std::variant<EntityId, String> const& entity, String const& message,
                        JsonArray const& args = {}) = 0;

    // Helper non-virtual methods.
    [[nodiscard]] std::expected<RpcPromise<Json>, StarException>
    send_script_message(std::variant<EntityId, String> const& target, String const& message,
                        JsonArray const& args);

    bool is_server() const;
    bool is_client() const;

    [[nodiscard]] std::expected<List<std::shared_ptr<Entity>>, StarException>
    entity_query(RectF const& boundBox, EntityFilter selector = {}) const;
    [[nodiscard]] std::expected<List<std::shared_ptr<Entity>>, StarException>
    entity_line_query(Vec2F const& begin, Vec2F const& end, EntityFilter selector = {}) const;

    [[nodiscard]] std::expected<List<std::shared_ptr<TileEntity>>, StarException>
    entities_at_tile(Vec2I const& pos, EntityFilter filter = EntityFilter()) const;

    // Find tiles near the given point that are not occupied (according to
    // tileIsOccupied)
    [[nodiscard]] std::expected<List<Vec2I>, StarException>
    find_empty_tiles(Vec2I pos, unsigned maxDist = 5, std::size_t maxAmount = 1,
                     bool excludeEphemeral = false) const;

    // Do tile modification that only uses a single tile.
    [[nodiscard]] std::expected<bool, StarException>
    modify_tile(Vec2I const& pos, TileModification const& modification, bool allowEntityOverlap);

    [[nodiscard]] std::expected<TileDamageResult, StarException>
    damage_tile(Vec2I const& tilePosition, TileLayer layer, Vec2F const& sourcePosition,
                TileDamage const& tileDamage, std::optional<EntityId> sourceEntity = {});

    // Returns closest entity for which line_collision between the given center
    // position and the entity position returns false.
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    closest_entity_in_sight(Vec2F const& center, float radius,
                            CollisionSet const& collisionSet = DEFAULT_COLLISION_SET,
                            EntityFilter selector = {}) const;

    // Returns whether point collides with any collision geometry.
    [[nodiscard]] std::expected<bool, StarException>
    point_collision(Vec2F const& point,
                    CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const;

    // Returns first point along line that collides with any collision geometry, along
    // with the normal of the intersected line, if any.
    [[nodiscard]] std::expected<std::optional<std::pair<Vec2F, std::optional<Vec2F>>>,
                                StarException>
    line_collision(Line2F const& line,
                   CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const;

    // Returns whether poly collides with any collision geometry.
    [[nodiscard]] std::expected<bool, StarException>
    poly_collision(PolyF const& poly,
                   CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const;

    // Helper template methods.  Only queries entities of the given template
    // type, and casts them to the appropriate pointer type.

    template <typename EntityT>
    std::shared_ptr<EntityT> get(EntityId entityId) const;

    template <typename EntityT>
    [[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
    query(RectF const& boundBox, EntityFilterOf<EntityT> selector = {}) const;

    template <typename EntityT>
    [[nodiscard]] std::expected<std::shared_ptr<EntityT>, StarException>
    closest(Vec2F const& center, float radius, EntityFilterOf<EntityT> selector = {}) const;

    template <typename EntityT>
    [[nodiscard]] std::expected<std::shared_ptr<EntityT>, StarException>
    closest_in_sight(Vec2F const& center, float radius, CollisionSet const& collisionSet,
                     EntityFilterOf<EntityT> selector = {}) const;

    template <typename EntityT>
    [[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
    line_query(Vec2F const& begin, Vec2F const& end, EntityFilterOf<EntityT> selector = {}) const;

    template <typename EntityT>
    [[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
    at_tile(Vec2I const& pos) const;
private:
    friend class OperationScope;
    Root& root_;
    WorldServices services_;
    std::uint64_t const operationDomain_;
};

template <typename EntityT>
std::shared_ptr<EntityT> World::get(EntityId entityId) const {
    return as<EntityT>(entity(entityId));
}

template <typename EntityT>
[[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
World::query(RectF const& boundBox, EntityFilterOf<EntityT> selector) const {
    List<std::shared_ptr<EntityT>> list;
    auto scanned =
        for_each_entity(boundBox,
                        [&](std::shared_ptr<Entity> const& entity)
                            -> std::expected<void, StarException> {
                            if (auto e = as<EntityT>(entity)) {
                                if (selector) {
                                    auto accepted = selector(e);
                                    if (!accepted)
                                        return std::unexpected(std::move(accepted.error()));
                                    if (!*accepted)
                                        return {};
                                }
                                list.push_back(std::move(e));
                            }
                            return {};
                        });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    return list;
}

template <typename EntityT>
[[nodiscard]] std::expected<std::shared_ptr<EntityT>, StarException>
World::closest(Vec2F const& center, float radius, EntityFilterOf<EntityT> selector) const {
    auto found = closest_entity(center, radius, entity_type_filter<EntityT>(std::move(selector)));
    if (!found)
        return std::unexpected(std::move(found.error()));
    return as<EntityT>(*found);
}

template <typename EntityT>
[[nodiscard]] std::expected<std::shared_ptr<EntityT>, StarException>
World::closest_in_sight(Vec2F const& center, float radius, CollisionSet const& collisionSet,
                        EntityFilterOf<EntityT> selector) const {
    auto found = closest_entity_in_sight(center, radius, collisionSet,
                                         entity_type_filter<EntityT>(std::move(selector)));
    if (!found)
        return std::unexpected(std::move(found.error()));
    return as<EntityT>(*found);
}

template <typename EntityT>
[[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
World::line_query(Vec2F const& begin, Vec2F const& end, EntityFilterOf<EntityT> selector) const {
    List<std::shared_ptr<EntityT>> list;
    auto scanned =
        for_each_entity_line(begin, end,
                             [&](std::shared_ptr<Entity> const& entity)
                                 -> std::expected<void, StarException> {
                                 if (auto e = as<EntityT>(entity)) {
                                     if (selector) {
                                         auto accepted = selector(e);
                                         if (!accepted)
                                             return std::unexpected(std::move(accepted.error()));
                                         if (!*accepted)
                                             return {};
                                     }
                                     list.push_back(std::move(e));
                                 }
                                 return {};
                             });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    return list;
}

template <typename EntityT>
[[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
World::at_tile(Vec2I const& pos) const {
    List<std::shared_ptr<EntityT>> list;
    auto scanned = for_each_entity_at_tile(pos,
                                           [&](std::shared_ptr<TileEntity> const& entity)
                                               -> std::expected<void, StarException> {
                                               if (auto e = as<EntityT>(entity))
                                                   list.push_back(std::move(e));
                                               return {};
                                           });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    return list;
}

// The caller owns queue extraction and the world lock. A native failure stops
// dispatch, but every keeper in this extracted batch must still be settled.
template <typename Message, typename Receiver>
[[nodiscard]] std::expected<void, StarException>
settle_world_message_batch(List<Message>& messages, Receiver&& receiveMessage) {
    std::optional<StarException> error;
    for (auto& message : messages) {
        if (error) {
            if (auto failed = message.promise.fail("World message handling stopped"); !failed)
                *error = error->with_related(failed.error(), "World message drain also failed");
            continue;
        }
        auto response = receiveMessage(message.message, message.args);
        std::expected<void, StarException> completion;
        if (!response) {
            error = std::move(response.error());
            completion = message.promise.fail("World message handling failed");
        } else if (!*response) {
            completion = message.promise.fail("Message not handled by world");
        } else if (std::holds_alternative<RpcPromise<Json>>(**response)) {
            completion = message.promise.chain(std::get<RpcPromise<Json>>(**response));
        } else {
            completion = message.promise.fulfill(std::get<Json>(**response));
        }
        if (!completion) {
            if (error)
                *error =
                    error->with_related(completion.error(), "World message settlement also failed");
            else
                error = std::move(completion.error());
        }
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}
}  // namespace Star

export module star.world;

export namespace Star {
using ::Star::World;
using ::Star::WorldSnapshot;
using ::Star::TileEntity;
using ::Star::ScriptedEntity;
using ::Star::WorldAction;
using ::Star::settle_world_message_batch;
}  // namespace Star
