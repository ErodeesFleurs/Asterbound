module;
import std;
import star.string;
import star.list;
import star.format;
import star.json;
import star.id_map;
import star.rect;
import star.line;
import star.map;
import star.set;
import star.spatial_hash_2d;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.simulation_boundary;
import star.simulation_batches;
import star.entity_registry;
import star.motion_storage;
import star.strong_typedef;
import star.bi_map;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_entity;

import star.algorithm;
namespace Star {

template <typename T>
concept entity_query_target = std::is_class_v<T> && capability_castable<T, Entity>;
class DamageManager;
class InteractiveEntity;
class ItemDrop;
class World;

struct EntityMapExceptionTag {
    static constexpr std::string_view name() {
        return "EntityMapException";
    }
};
using EntityMapException = StarError<EntityMapExceptionTag, StarException>;

// Class used by WorldServer and WorldClient to store entities organized in a
// spatial hash.  Provides convenient ways of querying entities based on
// different selection criteria.
//
// Owner-thread traversals snapshot membership. A callback may remove or add
// entities: removed registrations disappear immediately, but borrowed owners
// survive until the outermost traversal ends. New entries wait for a new pass.
class EntityMap {
public:
    static int const MAXIMUM_ENTITY_BOUND_BOX;
    enum class Capability : std::uint16_t {
        Any = 0,
        Physics = 1,
        Tile = 2,
        Interactive = 4,
        Damage = 8,
        RenderEvents = 16,
        DamageReceiver = 32,
        Lights = 64,
        Drawables = 128,
        Actor = 256,
        Master = 512,
        Drop = 1024,
        StatusSource = 2048
    };

    // begin_id_space and end_id_space is the *inclusive* range for new entity IDs.
    EntityMap(Vec2U const& worldSize, EntityId beginIdSpace, EntityId endIdSpace);
    ~EntityMap();
    EntityMap(EntityMap const&) = delete;
    EntityMap& operator=(EntityMap const&) = delete;

    using LiveCallback =
        std::function<std::expected<void, StarException>(EntityHandle,
                                                         std::shared_ptr<Entity> const&)>;
    using SortOrder =
        std::function<bool(std::shared_ptr<Entity> const&, std::shared_ptr<Entity> const&)>;

    EntityChanges const& master_births() const noexcept {
        return masterBirths_;
    }
    EntityRegistry& registry() noexcept {
        return registry_;
    }
    EntityRegistry const& registry() const noexcept {
        return registry_;
    }
    [[nodiscard]] EntityHandle handle(EntityId id) const;
    [[nodiscard]] bool contains(EntityHandle handle) const noexcept {
        return registry_.contains(handle);
    }
    [[nodiscard]] bool contains(EntityHandle handle, Capability required) const noexcept;
    [[nodiscard]] bool matches(EntityHandle handle, Entity const& entity) const noexcept;
    // Acquire ownership only when the object must escape the current borrow.
    [[nodiscard]] std::shared_ptr<Entity> resolve(EntityHandle handle) const;
    // Drawables use entity-ID order. All other views retain primary map order
    // unless explicitly sorted. Checked visits add the for_all_entities diagnostic.
    [[nodiscard]] std::expected<void, StarException>
    for_each_live(LiveCallback const& callback, SortOrder const& sortOrder = {},
                  Capability required = Capability::Any) const;
    [[nodiscard]] std::expected<void, StarException>
    for_each_active_damage(LiveCallback const& callback) const;
    [[nodiscard]] std::expected<void, StarException>
    for_each_checked(LiveCallback const& callback, Capability required,
                     SortOrder const& sortOrder = {}) const;

    // Membership only. Cached registrations must be discarded after a revision
    // change; neither this stamp nor a live handle validates current geometry.
    std::uint64_t spatial_revision() const noexcept {
        return spatialRevision_;
    }
    // For repeated queries of the same closed window. Tracking starts on
    // first use; client-only maps and unobserved worlds need no grid.
    [[nodiscard]] std::expected<std::uint64_t, StarException>
    region_revision(RectF const& bounds) const;
    [[nodiscard]] std::expected<void, StarException>
    for_each_live_in(RectF const& bounds, LiveCallback const& callback,
                     Capability required = Capability::Any) const;

    // Prepare the same closed, wrapped pieces used by entity_line_query before
    // submitting independent intersection tests. Only the last step is pure.
    [[nodiscard]] std::expected<StaticList<Line2F, 2>, StarException>
    split_query_line(Vec2F const& begin, Vec2F const& end) const;
    [[nodiscard]] std::expected<StaticList<RectF, 2>, StarException>
    closed_query_bounds(RectF const& bounds) const;
    static bool line_hits_bounds(StaticList<Line2F, 2> const& lines,
                                 StaticList<RectF, 2> const& boxes);

    // Get the next free id in the entity id space.
    [[nodiscard]] std::expected<EntityId, StarException> reserve_entity_id();
    // Or a specific one, can fail.
    [[nodiscard]] std::expected<std::optional<EntityId>, StarException>
    maybe_reserve_entity_id(EntityId entityId);
    // If it doesn't matter that we don't get the one want
    [[nodiscard]] std::expected<EntityId, StarException> reserve_entity_id(EntityId entityId);

    // Add an entity to this EntityMap.  The entity must already be initialized
    // and have a unique EntityId returned by reserve_entity_id.
    [[nodiscard]] std::expected<void, StarException> add_entity(std::shared_ptr<Entity> entity);
    std::shared_ptr<Entity> remove_entity(EntityId entityId);
    [[nodiscard]] std::shared_ptr<Entity> remove_entity(EntityHandle handle);

    std::size_t size() const;
    List<EntityId> entity_ids() const;

    // Iterates through the entity map optionally in the given order, updating
    // the spatial information for each entity along the way.
    [[nodiscard]] std::expected<void, StarException>
    update_all_entities(LiveCallback const& callback = {}, SortOrder const& sortOrder = {});
    // Entity types are fixed for a registration. Reuse the exact sorted
    // traversal (including equal-key order) until membership changes.
    struct MotionUpdate {
        float dt;
        SimulationBatches batches;
        WorldGeometry geometry;
        MotionStorage::Sampler sample{};
        // Server only: native projectiles and drops update and enqueue
        // destruction in traversal order. Other callers retain every callback.
        std::optional<std::reference_wrapper<std::pmr::vector<EntityHandle>>> removals{};
    };
    [[nodiscard]] std::expected<void, StarException>
    update_by_type(LiveCallback const& callback, std::optional<MotionUpdate> motion = {});

    // If the given unique entity is in this map, then return its entity id
    EntityId unique_entity_id(String const& uniqueId) const;

    std::shared_ptr<Entity> entity(EntityId entityId) const;
    [[nodiscard]] std::optional<EntityDamageTeam> damage_team(EntityId id) const;
    [[nodiscard]] std::expected<void, StarException>
    for_each_actor(std::optional<RectF> const& bounds, EntityCallback const& callback,
                   ActorFilter filter = {}) const;
    std::shared_ptr<Entity> unique_entity(String const& uniqueId) const;

    // Queries entities based on meta_bound_box
    [[nodiscard]] std::expected<List<std::shared_ptr<Entity>>, StarException>
    entity_query(RectF const& boundBox, EntityFilter const& filter = {}) const;

    // A fuzzy query of the entities at this position, sorted by closeness.
    [[nodiscard]] std::expected<List<std::shared_ptr<Entity>>, StarException>
    entities_at(Vec2F const& pos, EntityFilter const& filter = {}) const;

    [[nodiscard]] std::expected<List<std::shared_ptr<TileEntity>>, StarException>
    entities_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> const& filter = {}) const;

    // Sort of a fuzzy line intersection test.  Tests if a given line intersects
    // the bounding box of any entities, and returns them.
    [[nodiscard]] std::expected<List<std::shared_ptr<Entity>>, StarException>
    entity_line_query(Vec2F const& begin, Vec2F const& end, EntityFilter const& filter = {}) const;

    // Callback versions of query functions.
    [[nodiscard]] std::expected<void, StarException>
    for_each_entity(RectF const& boundBox, EntityCallback const& callback,
                    Capability required = Capability::Any) const;
    [[nodiscard]] std::expected<void, StarException>
    for_each_entity_line(Vec2F const& begin, Vec2F const& end,
                         EntityCallback const& callback) const;
    // Returns tile-based entities that occupy the given tile position.
    [[nodiscard]] std::expected<void, StarException>
    for_each_entity_at_tile(Vec2I const& pos, EntityCallbackOf<TileEntity> const& callback) const;

    // Iterate through all the entities, optionally in the given sort order.
    [[nodiscard]] std::expected<void, StarException> for_all_entities(
        EntityCallback const& callback,
        std::function<bool(std::shared_ptr<Entity> const&, std::shared_ptr<Entity> const&)>
            sortOrder = {}) const;

    // Stops searching when filter returns true, and returns the entity which
    // caused it.
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    find_entity(RectF const& boundBox, EntityFilter const& filter) const;
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    find_entity_line(Vec2F const& begin, Vec2F const& end, EntityFilter const& filter) const;
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    find_entity_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> const& filter) const;

    // Closest entity that satisfies the given selector, if given.
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    closest_entity(Vec2F const& center, float radius, EntityFilter const& filter = {}) const;

    // Returns interactive entity that is near the given world position
    [[nodiscard]] std::expected<std::shared_ptr<InteractiveEntity>, StarException>
    interactive_entity_near(Vec2F const& pos, float maxRadius = 1.5f) const;

    // Whether or not any tile entity occupies this tile
    [[nodiscard]] std::expected<bool, StarException>
    tile_is_occupied(Vec2I const& pos, bool includeEphemeral = false) const;

    // Intersects any entity's collision area
    [[nodiscard]] std::expected<bool, StarException>
    space_is_occupied(RectF const& rect, bool includeEphemeral = false) const;

    // Convenience template methods that filter based on dynamic cast and deal
    // with pointers to a derived entity type.

    template <entity_query_target EntityT>
    std::shared_ptr<EntityT> get(EntityId entityId) const;

    template <entity_query_target EntityT>
    std::shared_ptr<EntityT> get_unique(String const& uniqueId) const;

    template <entity_query_target EntityT>
    [[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
    query(RectF const& boundBox, EntityFilterOf<EntityT> const& filter = {}) const;

    template <entity_query_target EntityT>
    [[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
    all(EntityFilterOf<EntityT> const& filter = {}) const;

    template <entity_query_target EntityT>
    [[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
    line_query(Vec2F const& begin, Vec2F const& end,
               EntityFilterOf<EntityT> const& filter = {}) const;

    template <entity_query_target EntityT>
    [[nodiscard]] std::expected<std::shared_ptr<EntityT>, StarException>
    closest(Vec2F const& center, float radius, EntityFilterOf<EntityT> const& filter = {}) const;

    template <typename EntityT>
    requires(std::is_class_v<EntityT> && capability_castable<EntityT, TileEntity>)
    [[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
    at_tile(Vec2I const& pos) const;
private:
    friend class DamageManager;
    std::uint16_t live_capabilities_(EntityHandle handle) const noexcept {
        return contains(handle) ? registry_.slots_[handle.slot].capabilities : 0;
    }
    using SlotRef = std::reference_wrapper<EntityRegistry::Slot>;
    using SpatialMap = SpatialHash2D<EntityId, float, SlotRef>;
    using EntryRef = std::reference_wrapper<SpatialMap::Entry const>;
    // The borrow pins the slot, not the spatial node. Read the native binding
    // from the live slot and never touch indexed after retirement.
    struct UpdateEntry {
        SlotRef slot;
        SpatialMap::BoundsEdit indexed;
    };

    template <typename Filter>
    [[nodiscard]] std::expected<bool, StarException>
    visit_region_(RectF const& bounds, Filter const& filter, Capability required) const;
    // Owner only. Cache ordered registrations, never selector results or live geometry.
    static constexpr std::size_t NEIGHBORHOOD_LIMIT = 32;
    static constexpr std::size_t NEIGHBORHOOD_COUNT = 8;
    using RegionHits = SmallList<SlotRef, NEIGHBORHOOD_LIMIT>;
    struct Neighborhood {
        RectF bounds;
        StaticList<RectF, 2> pieces;
        Capability required;
        std::uint64_t lastUse;
        RegionHits hits;
    };
    mutable SmallList<Neighborhood, NEIGHBORHOOD_COUNT> neighborhoods_;
    mutable std::uint64_t neighborhoodClock_ = 0;
    // A repeated dense actor or polygon-damage window is too large for the
    // incremental LRU. Keep one per consumer; never cache a selector result.
    struct DenseWindow {
        RectF bounds;
        StaticList<RectF, 2> pieces;
        std::shared_ptr<List<SlotRef>> hits;
        bool requested = false;
        bool ready = false;
    };
    mutable DenseWindow actors_;
    mutable DenseWindow receivers_;
    SpatialMap::Entry const& indexed_entry_(SlotRef slot) const;
    unsigned neighborhood_mask_(std::uint16_t capabilities, auto const& indexed) const;
    void change_neighborhoods_(SlotRef slot, unsigned previous, unsigned current);
    [[nodiscard]] std::expected<void, StarException>
    collect_region_(RectF const& bounds, Capability required, RegionHits& hits) const;
    // Per-registration acknowledgements, independent of presentation and tiles.
    struct Publication {
        // Native actors and shots keep validated local bounds. Their spatial
        // key is the effective position bits or the shot revision respectively.
        // Other registrations cache translated bounds and a spatial revision.
        RectF bounds;
        std::uint64_t spatial;
        std::uint64_t identity;
    };
    std::vector<Publication> publications_;
    std::uint64_t spatialRevision_ = 0;
    struct RegionStamp {
        std::uint64_t membership = 0;
        std::uint64_t motion = 0;
    };
    // Owner-thread query cache. No stamp describes edits before activation.
    mutable std::vector<RegionStamp> regionStamps_;
    mutable std::uint64_t trackingSince_ = 0;
    mutable Vec2I lastCell_;
    mutable float cellScale_;
    RectI stamp_cells_(RectF const& bounds) const;
    void stamp_bounds_(RectI const& cells, bool motionOnly);
    void spatial_change_(std::uint16_t capabilities, std::span<RectF const> previous,
                         std::span<RectF const> current);

    EntityRegistry registry_;

    WorldGeometry geometry_;

    static constexpr std::integral_constant<int, 16> SECTOR_SIZE{};
    SpatialMap spatialMap_{SECTOR_SIZE};
    // Dynamic force and moving-collision sources only. Borrow the primary
    // nodes for ordering; terrain belongs to the world's collision cache.
    SpatialHash2D<EntityId, float, EntryRef> physicsMap_{SECTOR_SIZE};
    BiHashMap<String, EntityId> uniqueMap_;

    EntityId nextId_;
    EntityId beginIdSpace_;
    EntityId endIdSpace_;

    [[nodiscard]] std::expected<void, StarException>
    update_entries_(LiveCallback const& callback, SortOrder const& sortOrder, bool byType,
                    std::optional<MotionUpdate> const& motion = {});
    EntityChanges membership_;
    EntityChanges masterBirths_;
    EntityChanges::Cursor sortedRevision_;
    List<UpdateEntry> entrySortBuffer_;
    struct LiveView {
        EntityChanges::Cursor revision;
        List<SlotRef> entries;
    };
    friend class ItemDrop;
    std::size_t scriptedDrops_ = 0;
    [[nodiscard]] std::expected<void, StarException> combine_drop_(ItemDrop& receiver, World& world,
                                                                   RectF const& bounds) const;
    // Index zero is the exhaustive view. Only queried capabilities allocate rows.
    static constexpr auto VIEW_COUNT =
        1 + std::bit_width(std::to_underlying(Capability::StatusSource));
    std::size_t statusSources_ = 0;
    mutable std::array<LiveView, VIEW_COUNT> liveViews_;
    mutable EntityChanges::Cursor damageRevision_;
    mutable Entity::ActivityWords damageWords_;
    void detach_interaction_(SlotRef slot) const;
    void detach_damage_(Entity& entity) const;
    void bind_damage_(List<SlotRef> const& entries) const;
    [[nodiscard]] std::expected<void, StarException> visit_live_(LiveCallback const& callback,
                                                                 SortOrder const& sortOrder,
                                                                 Capability required,
                                                                 bool activeDamage) const;
    void collect_live_(List<SlotRef>& entries, Capability required) const;
};

template <entity_query_target EntityT>
std::shared_ptr<EntityT> EntityMap::get(EntityId entityId) const {
    return as<EntityT>(entity(entityId));
}

template <entity_query_target EntityT>
std::shared_ptr<EntityT> EntityMap::get_unique(String const& uniqueId) const {
    return as<EntityT>(unique_entity(uniqueId));
}

template <entity_query_target EntityT>
struct TypedEntityCollector {
    List<std::shared_ptr<EntityT>>& entities;
    EntityFilterOf<EntityT> const& filter;

    std::expected<void, StarException> operator()(std::shared_ptr<Entity> const& entity) const {
        if (auto typed = as<EntityT>(entity)) {
            if (filter) {
                auto accepted = filter(typed);
                if (!accepted)
                    return std::unexpected(std::move(accepted.error()));
                if (!*accepted)
                    return {};
            }
            entities.push_back(std::move(typed));
        }
        return {};
    }
};

template <entity_query_target EntityT>
std::expected<List<std::shared_ptr<EntityT>>, StarException>
EntityMap::query(RectF const& boundBox, EntityFilterOf<EntityT> const& filter) const {
    List<std::shared_ptr<EntityT>> entities;
    auto result = for_each_entity(boundBox, TypedEntityCollector<EntityT>{entities, filter});
    if (!result)
        return std::unexpected(std::move(result.error()));
    return entities;
}

template <entity_query_target EntityT>
[[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
EntityMap::all(EntityFilterOf<EntityT> const& filter) const {
    List<std::shared_ptr<EntityT>> entities;
    auto result = for_all_entities(TypedEntityCollector<EntityT>{entities, filter});
    if (!result)
        return std::unexpected(std::move(result.error()));
    return entities;
}

template <entity_query_target EntityT>
[[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
EntityMap::line_query(Vec2F const& begin, Vec2F const& end,
                      EntityFilterOf<EntityT> const& filter) const {
    List<std::shared_ptr<EntityT>> entities;
    auto result = for_each_entity_line(begin, end, TypedEntityCollector<EntityT>{entities, filter});
    if (!result)
        return std::unexpected(std::move(result.error()));
    return entities;
}

template <entity_query_target EntityT>
[[nodiscard]] std::expected<std::shared_ptr<EntityT>, StarException>
EntityMap::closest(Vec2F const& center, float radius, EntityFilterOf<EntityT> const& filter) const {
    auto result = closest_entity(center, radius, entity_type_filter(filter));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return as<EntityT>(*result);
}

template <typename EntityT>
requires(std::is_class_v<EntityT> && capability_castable<EntityT, TileEntity>)
[[nodiscard]] std::expected<List<std::shared_ptr<EntityT>>, StarException>
EntityMap::at_tile(Vec2I const& pos) const {
    List<std::shared_ptr<EntityT>> list;
    auto result = for_each_entity_at_tile(pos,
                                          [&](std::shared_ptr<TileEntity> const& entity)
                                              -> std::expected<void, StarException> {
                                              if (auto e = as<EntityT>(entity))
                                                  list.push_back(std::move(e));
                                              return {};
                                          });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return list;
}

}  // namespace Star

export module star.entity_map;

export namespace Star {
using ::Star::EntityMapExceptionTag;
using ::Star::EntityMapException;
using ::Star::EntityHandle;
using ::Star::EntityMap;
using ::Star::TileEntity;
using ::Star::InteractiveEntity;
}  // namespace Star
