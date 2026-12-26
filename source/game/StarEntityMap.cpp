import std;
import star.optional;
import star.string;
import star.logging;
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
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.ordered_map;
import star.rpc_promise;
import star.lua;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;

import star.damage_types;
import star.damage_manager;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.item;
import star.item_drop;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.root;
import star.physics_entity;
import star.mobile_entity;
import star.scripted_entity;
import star.status_effect_entity;
import star.status_controller;
import star.movement_controller;
import star.animation;
import star.particle;
import star.lua_components;
import star.effect_emitter;
import star.object;
import star.plant;
import star.projectile;

import star.entity_map;
import star.entity_registry;
import star.actor_entity;
import star.npc;
import star.monster;
import star.player;
import star.actor_movement_controller;
import star.mobile_entity;
import star.movement_controller;
import star.motion_storage;
import star.simulation_graph;
import star.performance;
import star.simulation_batches;

import star.math_common;
import star.algorithm;
namespace Star {

namespace {

// Only identical inputs may reuse a previous validation, even under fast-math.
bool same_bounds(RectF const& a, RectF const& b) {
    using Bits = std::array<std::uint32_t, 4>;
    return std::bit_cast<Bits>(a) == std::bit_cast<Bits>(b);
}

bool intersects_region(StaticList<RectF, 2> const& pieces, auto const& indexed) {
    for (auto const& piece : pieces)
        for (auto const& rect : indexed)
            if (piece.intersects(rect))
                return true;
    return false;
}

bool matches_capability(std::uint16_t mask, EntityMap::Capability required) {
    return required == EntityMap::Capability::Any || (mask & std::to_underlying(required));
}

bool valid_spatial_bounds(RectF const& rect) {
    // Fast-math can assume by-value float accessor results are finite.
    auto finite = classify_finite(rect.min()[0], rect.min()[1], rect.max()[0], rect.max()[1]);
    return std::ranges::all_of(finite, std::identity{}) && !rect.is_negative();
}

std::expected<StaticList<RectF, 2>, StarException>
split_entity_bounds(WorldGeometry const& geometry, RectF const& rect) {
    if (rect.is_null())
        return StaticList<RectF, 2>::create({rect});
    if (!valid_spatial_bounds(rect))
        return std::unexpected(EntityMapException("Invalid spatial bounds"));

    auto width = static_cast<float>(geometry.width());
    if (width != 0 && rect.width() >= width)
        return StaticList<RectF, 2>::create({RectF(0, rect.y_min(), width, rect.y_max())});
    // Interior bounds need no modulus. Preserve split_rect's subtract/add
    // rounding, including the possibility that a rounded end crosses the seam.
    if (rect.x_min() > 0 && rect.x_max() < width) {
        auto end = rect.x_min() + rect.width();
        if (end <= width)
            return StaticList<RectF, 2>::create(
                {RectF(rect.x_min(), rect.y_min(), end, rect.y_min() + rect.height())});
    }
    return geometry.split_rect(rect);
}

}  // namespace

// A closed rectangle ending at the world width also contains x=0 (and
// conversely). Mirror the edge on queries, not on every indexed entity.
std::expected<StaticList<RectF, 2>, StarException>
EntityMap::closed_query_bounds(RectF const& rect) const {
    auto pieces = split_entity_bounds(geometry_, rect);
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    auto width = static_cast<float>(geometry_.width());
    if (width != 0 && pieces->size() == 1) {
        auto const& piece = pieces->front();
        if ((piece.x_min() == 0) != (piece.x_max() == width)) {
            float otherEdge = piece.x_min() == 0 ? width : 0;
            auto appended =
                pieces->emplace_back(otherEdge, piece.y_min(), otherEdge, piece.y_max());
            if (!appended)
                return std::unexpected(std::move(appended.error()));
        }
    }
    return pieces;
}

std::expected<StaticList<Line2F, 2>, StarException>
EntityMap::split_query_line(Vec2F const& begin, Vec2F const& end) const {
    auto finite = classify_finite(begin[0], begin[1], end[0], end[1]);
    if (!std::ranges::all_of(finite, std::identity{}))
        return std::unexpected(EntityMapException("Invalid spatial line"));
    return geometry_.split_line({begin, end}, false);
}

bool EntityMap::line_hits_bounds(StaticList<Line2F, 2> const& lines,
                                 StaticList<RectF, 2> const& boxes) {
    for (auto const& box : boxes) {
        if (box.is_null())
            continue;
        for (auto const& line : lines) {
            if (box.is_empty()) {
                // A point/segment rectangle has no polygon interior. Test its actual
                // endpoints against the line rather than its coincident box edges.
                if (!box.intersects(RectF::bound_box_of(line.min(), line.max())))
                    continue;
                Vec2D origin(line.min());
                auto direction = Vec2D(line.max()) - origin;
                double a = direction ^ (Vec2D(box.min()) - origin);
                double b = direction ^ (Vec2D(box.max()) - origin);
                if ((a <= 0 && b >= 0) || (a >= 0 && b <= 0))
                    return true;
            } else if (box.intersects(line)) {
                return true;
            }
        }
    }
    return false;
}

namespace {

std::expected<bool, StarException> line_hits_entity(EntityMap const& entities,
                                                    StaticList<Line2F, 2> const& lines,
                                                    Entity const& entity) {
    // Mirror the entity instead of the line: a diagonal ending on the seam
    // only touches the opposite side at its endpoint, not along a second ray.
    auto boxes =
        entities.closed_query_bounds(entity.meta_bound_box().translated(entity.position()));
    if (!boxes)
        return std::unexpected(std::move(boxes.error()));
    return EntityMap::line_hits_bounds(lines, *boxes);
}

RectF tile_query_bounds(WorldGeometry const& geometry, Vec2I const& pos) {
    std::int64_t x = pos[0];
    std::int64_t width = geometry.width();
    if (width && (x < 0 || x >= width)) {
        x %= width;
        if (x < 0)
            x += width;
    }
    std::int64_t y = pos[1];
    return RectF(float(x), float(y), float(x + 1), float(y + 1));
}

template <typename Visit>
std::expected<bool, StarException> visit_tile_spaces(WorldGeometry const& geometry,
                                                     Vec2I const& pos, TileEntity& tile,
                                                     Visit&& visit) {
    auto spaces = tile.spaces();
    auto origin = tile.tile_position();
    std::int64_t width = geometry.width();
    for (std::size_t i = 0; i < spaces.size(); ++i) {
        auto const& space = spaces[i];
        if (std::int64_t(origin[1]) + space[1] != pos[1])
            continue;
        auto dx = std::int64_t(origin[0]) + space[0] - pos[0];
        if (dx != 0 && (!width || dx % width != 0))
            continue;
        auto stop = visit();
        if (!stop || *stop)
            return stop;
        // The callback may move this entity; only the spaces list is a snapshot.
        if (i + 1 < spaces.size())
            origin = tile.tile_position();
    }
    return false;
}

}  // namespace

int const EntityMap::MAXIMUM_ENTITY_BOUND_BOX = 10000;

EntityMap::EntityMap(Vec2U const& worldSize, EntityId beginIdSpace, EntityId endIdSpace)
    : geometry_(worldSize),
      nextId_(beginIdSpace),
      beginIdSpace_(beginIdSpace),
      endIdSpace_(endIdSpace) {}

EntityMap::~EntityMap() {
    for (auto& slot : registry_.slots_) {
        if (!slot.handle.generation)
            continue;
        detach_interaction_(slot);
        if (!damageWords_.empty())
            detach_damage_(*slot.owner);
    }
}

void EntityMap::detach_interaction_(SlotRef slot) const {
    if (!matches_capability(slot.get().capabilities, Capability::Interactive))
        return;
    auto& binding = as_ref<InteractiveEntity>(*slot.get().owner)->get().interactionSlot_;
    if (binding && std::addressof(binding->get()) == std::addressof(slot.get().interactionActive))
        binding.reset();
}

void EntityMap::detach_damage_(Entity& entity) const {
    if (entity.damageWords_ &&
        std::addressof(entity.damageWords_->get()) == std::addressof(damageWords_))
        entity.damageWords_.reset();
}

void EntityMap::bind_damage_(List<SlotRef> const& entries) const {
    if (!membership_.pending(damageRevision_))
        return;
    damageWords_.assign((entries.size() + 63) / 64, 0);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        auto& entity = *entries[i].get().owner;
        if (entity.damageWords_ &&
            std::addressof(entity.damageWords_->get()) != std::addressof(damageWords_)) {
            // A second map borrowing the same owner checks it live.
            damageWords_[i / 64] |= std::uint64_t{1} << (i % 64);
            continue;
        }
        entity.damageWords_ = std::ref(damageWords_);
        entity.damageOrdinal_ = static_cast<std::uint32_t>(i);
        entity.publish_damage_activity_();
    }
    (void)membership_.acknowledge(damageRevision_, membership_.version());
}

RectI EntityMap::stamp_cells_(RectF const& bounds) const {
    // Out-of-world coordinates share the edge cells. Clamp before converting
    // to integers; the spatial index can reject a proposed move afterwards.
    auto cell = [&](float value, int last) {
        return int(std::clamp(value * cellScale_, 0.f, float(last)));
    };
    return {cell(bounds.x_min(), lastCell_.x()), cell(bounds.y_min(), lastCell_.y()),
            cell(bounds.x_max(), lastCell_.x()), cell(bounds.y_max(), lastCell_.y())};
}

void EntityMap::stamp_bounds_(RectI const& cells, bool motionOnly) {
    for (int y = cells.y_min(); y <= cells.y_max(); ++y) {
        auto row = y * (lastCell_.x() + 1);
        for (int x = cells.x_min(); x <= cells.x_max(); ++x) {
            auto& stamp = regionStamps_[row + x];
            (motionOnly ? stamp.motion : stamp.membership) = spatialRevision_;
        }
    }
}

void EntityMap::spatial_change_(std::uint16_t capabilities, std::span<RectF const> previous,
                                std::span<RectF const> current) {
    ++spatialRevision_;
    if (!actors_.ready && !receivers_.ready && regionStamps_.empty())
        return;
    auto invalidate = [&](DenseWindow& window, Capability required) {
        if (window.ready && matches_capability(capabilities, required) &&
            intersects_region(window.pieces, previous) != intersects_region(window.pieces, current))
            window.ready = false;
    };
    invalidate(actors_, Capability::Actor);
    invalidate(receivers_, Capability::DamageReceiver);
    if (regionStamps_.empty())
        return;
    if (previous.size() == 1 && current.size() == 1) {
        auto from = stamp_cells_(previous.front());
        auto to = stamp_cells_(current.front());
        if (from == to) {
            stamp_bounds_(to, true);
            return;
        }
        stamp_bounds_(from, false);
        stamp_bounds_(to, false);
        return;
    }
    for (auto const& piece : previous)
        stamp_bounds_(stamp_cells_(piece), false);
    for (auto const& piece : current)
        stamp_bounds_(stamp_cells_(piece), false);
}

std::expected<std::uint64_t, StarException> EntityMap::region_revision(RectF const& bounds) const {
    auto pieces = closed_query_bounds(bounds);
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    if (regionStamps_.empty()) {
        // 32 tiles normally, at most 256 cells per axis even on oversized worlds.
        auto size = geometry_.size();
        auto shift = std::max(13, std::bit_width(std::max(size.x(), size.y()))) - 8;
        cellScale_ = 1.f / float(1u << shift);
        lastCell_ = Vec2I(size.x() >> shift, size.y() >> shift);
        regionStamps_.resize((lastCell_.x() + 1) * (lastCell_.y() + 1));
        trackingSince_ = spatialRevision_;
    }
    std::uint64_t revision = 0;
    for (auto const& piece : *pieces) {
        auto cells = stamp_cells_(piece);
        for (int y = cells.y_min(); y <= cells.y_max(); ++y) {
            auto row = y * (lastCell_.x() + 1);
            for (int x = cells.x_min(); x <= cells.x_max(); ++x) {
                auto const& stamp = regionStamps_[row + x];
                revision = std::max(revision, stamp.membership);
                // A rectangle retaining the same cell coverage cannot enter
                // or leave a query through one of its fully enclosed cells.
                if (x == cells.x_min() || x == cells.x_max() || y == cells.y_min() ||
                    y == cells.y_max())
                    revision = std::max(revision, stamp.motion);
            }
        }
    }
    return revision;
}

std::expected<EntityId, StarException> EntityMap::reserve_entity_id() {
    for (auto id = nextId_; id <= endIdSpace_;) {
        auto nextId = cycle_increment(id, beginIdSpace_, endIdSpace_);
        if (id != NULL_ENTITY_ID && !spatialMap_.contains(id)) {
            nextId_ = nextId;
            return id;
        }
        id = nextId;
        if (id == nextId_)
            break;
    }
    return std::unexpected(
        EntityMapException("No more entity id space in EntityMap::reserve_entity_id"));
}

std::expected<std::optional<EntityId>, StarException>
EntityMap::maybe_reserve_entity_id(EntityId entityId) {
    if (entityId == NULL_ENTITY_ID || spatialMap_.contains(entityId))
        return std::optional<EntityId>{};
    else
        return entityId;
}

std::expected<EntityId, StarException> EntityMap::reserve_entity_id(EntityId entityId) {
    if (entityId == NULL_ENTITY_ID)
        return reserve_entity_id();
    auto reserved = maybe_reserve_entity_id(entityId);
    if (!reserved)
        return std::unexpected(std::move(reserved.error()));
    if (*reserved)
        return **reserved;

    nextId_ = cycle_increment(entityId, beginIdSpace_, endIdSpace_);
    return reserve_entity_id();
}

unsigned EntityMap::neighborhood_mask_(std::uint16_t capabilities, auto const& indexed) const {
    static_assert(NEIGHBORHOOD_COUNT < std::numeric_limits<unsigned>::digits);
    unsigned mask = 0;
    for (std::size_t i = 0; i < neighborhoods_.size(); ++i) {
        auto const& region = neighborhoods_[i];
        if (matches_capability(capabilities, region.required) &&
            intersects_region(region.pieces, indexed))
            mask |= 1u << i;
    }
    return mask;
}

std::expected<void, StarException> EntityMap::add_entity(std::shared_ptr<Entity> entity) {
    auto spatial = entity->spatial_version();
    auto position = entity->position();
    auto boundBox = entity->meta_bound_box();
    auto entityId = entity->entity_id();
    auto identity = entity->unique_id_version();
    auto uniqueId = entity->unique_id();

    if (spatialMap_.contains(entityId))
        return std::unexpected(
            EntityMapException::format("Duplicate entity id '{}' in EntityMap::add_entity",
                                       entityId));

    if (boundBox.is_negative() || boundBox.width() > MAXIMUM_ENTITY_BOUND_BOX ||
        boundBox.height() > MAXIMUM_ENTITY_BOUND_BOX) {
        return std::unexpected(
            EntityMapException::format("Entity id: {} type: {} bound box is negative or beyond the "
                                       "maximum entity bound box size in EntityMap::add_entity",
                                       entity->entity_id(),
                                       static_cast<int>(entity->entity_type())));
    }

    if (entityId == NULL_ENTITY_ID)
        return std::unexpected(
            EntityMapException::format("Null entity id in EntityMap::add_entity"));

    if (uniqueId && uniqueMap_.contains_left(*uniqueId))
        return std::unexpected(
            EntityMapException::
                format("Duplicate entity unique id ({}) on entity id ({}) in EntityMap::add_entity",
                       *uniqueId, entityId));

    auto raw = boundBox.translated(position);
    auto rects = split_entity_bounds(geometry_, raw);
    if (!rects)
        return std::unexpected(std::move(rects.error()));
    auto mobile = as_ref<MobileEntity>(*entity);
    std::optional<std::reference_wrapper<MotionRow>> motion;
    if (mobile) {
        motion = mobile->get().movement_controller().motion_;
        if (motion->get().bound())
            return std::unexpected(EntityMapException("Movement controller already registered"));
    }
    auto physics = as_ref<PhysicsEntity>(*entity);
    bool source = physics && physics->get().can_affect_motion();
    std::uint16_t mask = source ? std::to_underlying(Capability::Physics) : 0;
    auto const type = entity->entity_type();
    if (auto provider = as_ref<StatusEffectEntity>(*entity);
        provider && provider->get().can_apply_status_effects())
        mask |= std::to_underlying(Capability::StatusSource);
    if (type == EntityType::ItemDrop && entity->is_master() && as_ref<ItemDrop>(*entity))
        mask |= std::to_underlying(Capability::Drop);
    if (is_actor_type(type))
        mask |= std::to_underlying(Capability::Actor);
    if (entity->is_master())
        mask |= std::to_underlying(Capability::Master);
    auto tile = as_ref<TileEntity>(*entity);
    if (tile)
        mask |= std::to_underlying(Capability::Tile);
    auto interactive = as_ref<InteractiveEntity>(*entity);
    if (interactive)
        mask |= std::to_underlying(Capability::Interactive);
    auto activity = entity->tick_activity();
    if (activity.damage)
        mask |= std::to_underlying(Capability::Damage);
    if (activity.renderEvents)
        mask |= std::to_underlying(Capability::RenderEvents);
    if (activity.hitTarget)
        mask |= std::to_underlying(Capability::DamageReceiver);
    if (activity.lights)
        mask |= std::to_underlying(Capability::Lights);
    if (activity.drawables)
        mask |= std::to_underlying(Capability::Drawables);
    auto slot = registry_.insert_(entityId, std::move(entity));
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    auto& host = *slot->get().owner;
    if (activity.damage) {
        auto emitter = registry_.ensure<DamageManager::Emitter>(slot->get().handle,
                                                                std::cref(host.damage_state()),
                                                                as_ref<Projectile>(host));
        if (!emitter) {
            registry_.retire_(slot->get());
            return std::unexpected(std::move(emitter.error()));
        }
    }
    if (activity.hitTarget) {
        auto receiver =
            registry_.ensure<DamageManager::Receiver>(slot->get().handle, as_ref<Monster>(host),
                                                      bool(tile));
        if (!receiver) {
            registry_.retire_(slot->get());
            return std::unexpected(std::move(receiver.error()));
        }
    }
    if (is_actor_type(type)) {
        // A type tag alone is not a native binding (script and test hosts).
        if (auto actor = as_ref<ActorEntity>(*slot->get().owner)) {
            using Activity = ActorEntity::Activity;
            Activity binding{*actor, actor->get().movement_controller(),
                             actor->get().status_controller().component()};
            // Only these concrete owners have invariant local meta bounds
            // (not their mutable collision bodies) and delegate position to
            // this controller. Actor-tagged hosts still need both live getters.
            if (auto npc = as_ref<Npc>(actor->get())) {
                slot->get().native = binding.movement;
                if (actor->get().is_master())
                    binding.master = *npc;
            } else if (auto monster = as_ref<Monster>(actor->get())) {
                slot->get().native = binding.movement;
                if (actor->get().is_master())
                    binding.master = *monster;
            } else if (as_ref<Player>(actor->get())) {
                slot->get().native = binding.movement;
            }
            auto attached = registry_.ensure<Activity>(slot->get().handle, binding);
            if (!attached) {
                registry_.retire_(slot->get());
                return std::unexpected(std::move(attached.error()));
            }
        }
    }
    if (tile) {
        auto world = tile->get().maybe_world();
        if (world && world->get().is_server()) {
            auto attached = registry_.ensure<TileEntity::Activity>(slot->get().handle,
                                                                   TileEntity::Activity{*tile, {}});
            if (!attached) {
                registry_.retire_(slot->get());
                return std::unexpected(std::move(attached.error()));
            }
            if (slot->get().owner->is_master()) {
                if (auto plant = as_ref<Plant>(*slot->get().owner))
                    attached->get().native = *plant;
                else if (auto object = as_ref<Object>(*slot->get().owner);
                         object && object->get().native_tile_ready_())
                    attached->get().native = *object;
            }
        }
    }
    auto indexed = spatialMap_.set(entityId, *rects, *slot);
    if (!indexed) {
        registry_.retire_(slot->get());
        return std::unexpected(std::move(indexed.error()));
    }
    if (source) {
        auto added = physicsMap_.set(entityId, *rects, std::cref(indexed_entry_(*slot)));
        if (!added) {
            spatialMap_.remove(entityId);
            registry_.retire_(slot->get());
            return std::unexpected(std::move(added.error()));
        }
    }
    membership_.mark();
    if (matches_capability(mask, Capability::StatusSource))
        ++statusSources_;
    if (matches_capability(mask, Capability::Master))
        masterBirths_.mark();
    spatial_change_(mask, {}, *rects);
    auto index = slot->get().handle.slot;
    if (index >= publications_.size())
        publications_.resize(std::size_t(index) + 1);
    if (std::holds_alternative<std::reference_wrapper<ActorMovementController>>(slot->get().native))
        publications_[index] = {boundBox, std::bit_cast<std::uint64_t>(position), identity};
    else
        publications_[index] = {raw, spatial, identity};
    slot->get().capabilities = mask;
    slot->get().type = type;
    if (interactive) {
        auto& owner = interactive->get();
        auto& active = slot->get().interactionActive;
        // A second registration must not steal another map's publication.
        active = owner.interactionSlot_ || owner.interactionEnabled_;
        if (!owner.interactionSlot_)
            owner.interactionSlot_ = std::ref(active);
    }
    if (matches_capability(mask, Capability::Drop)) {
        auto drop = as_ref<ItemDrop>(*slot->get().owner);
        if (drop->get().scriptComponent_.scripts().empty())
            slot->get().native = *drop;
        else
            ++scriptedDrops_;
    }
    change_neighborhoods_(*slot, 0, neighborhood_mask_(mask, *rects));
    if (motion) {
        std::optional<MotionStorage::FlightBinding> flight;
        auto role = MotionStorage::Role::Controller;
        if (auto shot = as_ref<Projectile>(*slot->get().owner)) {
            if (!shot->get().is_master())
                role = MotionStorage::Role::Replica;
            else if (shot->get().scriptComponent_)
                role = MotionStorage::Role::Script;
            else {
                role = MotionStorage::Role::Flight;
                slot->get().native = *shot;
                publications_[index].bounds = boundBox;
                flight.emplace(shot->get().flight_, *shot->get().movementController_);
            }
        }
        registry_.motion_.bind_(slot->get().handle, motion->get(), flight, role);
    }
    // Both identities were checked above. No callbacks or fallible operations
    // intervene between the two publications.
    if (uniqueId)
        uniqueMap_.overwrite(std::move(*uniqueId), entityId);
    return {};
}

EntityHandle EntityMap::handle(EntityId id) const {
    auto entry = spatialMap_.find_ref(id);
    return entry ? entry->get().get().handle : EntityHandle{};
}

bool EntityMap::contains(EntityHandle handle, Capability required) const noexcept {
    if (required == Capability::Any)
        return contains(handle);
    return matches_capability(live_capabilities_(handle), required);
}

bool EntityMap::matches(EntityHandle handle, Entity const& entity) const noexcept {
    return contains(handle) && registry_.slots_[handle.slot].owner.get() == std::addressof(entity);
}

std::shared_ptr<Entity> EntityMap::resolve(EntityHandle handle) const {
    return contains(handle) ? registry_.slots_[handle.slot].owner : std::shared_ptr<Entity>{};
}

std::shared_ptr<Entity> EntityMap::remove_entity(EntityId entityId) {
    auto removed = spatialMap_.remove(entityId, [&](SpatialMap::Entry const& entry) {
        auto mask = entry.value.get().capabilities;
        if (matches_capability(mask, Capability::Physics))
            physicsMap_.remove(entityId);
        spatial_change_(mask, entry.rects, {});
        if (!neighborhoods_.empty())
            change_neighborhoods_(entry.value, neighborhood_mask_(mask, entry.rects), 0);
    });
    if (!removed)
        return {};
    uniqueMap_.erase_right(entityId);
    membership_.mark();
    if (matches_capability(removed->get().capabilities, Capability::StatusSource))
        --statusSources_;
    if (matches_capability(removed->get().capabilities, Capability::Drop) &&
        !removed->get().native.index())
        --scriptedDrops_;
    detach_interaction_(*removed);
    detach_damage_(*removed->get().owner);
    return registry_.retire_(removed->get());
}

std::shared_ptr<Entity> EntityMap::remove_entity(EntityHandle handle) {
    if (!contains(handle))
        return {};
    return remove_entity(handle.id);
}

std::size_t EntityMap::size() const {
    return spatialMap_.size();
}

List<EntityId> EntityMap::entity_ids() const {
    return spatialMap_.keys();
}

std::expected<void, StarException> EntityMap::update_all_entities(LiveCallback const& callback,
                                                                  SortOrder const& sortOrder) {
    return update_entries_(callback, sortOrder, false);
}

std::expected<void, StarException> EntityMap::update_by_type(LiveCallback const& callback,
                                                             std::optional<MotionUpdate> motion) {
    return update_entries_(callback, {}, true, motion);
}

std::expected<void, StarException>
EntityMap::update_entries_(LiveCallback const& callback, SortOrder const& sortOrder, bool byType,
                           std::optional<MotionUpdate> const& motion) {
    auto updateEntityInfo = [&](UpdateEntry const& entry,
                                auto const& object) -> std::expected<void, StarException> {
        auto const& slot = entry.slot.get();
        auto const entityId = slot.handle.id;
        auto const index = slot.handle.slot;
        auto const& entity = slot.owner;

        // Sample only after the whole owner callback. A live anchor can move
        // without changing the packed position or its revision. Never retain
        // a dense row across that callback or consume another reader's bits.
        using ActorMotion = std::reference_wrapper<ActorMovementController>;
        bool const actor = std::holds_alternative<ActorMotion>(slot.native);
        auto spatial =
            actor
                ? std::bit_cast<std::uint64_t>(std::get<ActorMotion>(slot.native).get().position())
                : object.spatial_version();
        bool refresh = (!actor && !spatial) || publications_[index].spatial != spatial;
        if (entity->entity_id() != entityId)
            return std::unexpected(
                EntityMapException::format("Entity id {} changed to {} while indexed", entityId,
                                           entity->entity_id()));
        if (!refresh && publications_[index].identity == entity->unique_id_version())
            return {};

        RectF raw;
        StaticList<RectF, 2> rects;
        // Generic traversals also visit native registrations. Select the
        // cache interpretation by slot, never by the traversal's static type.
        bool const fixed =
            actor || std::holds_alternative<std::reference_wrapper<Projectile>>(slot.native);
        if (refresh) {
            if (performance::ENABLED)
                ++performance::gEntityWork.checked;
            if (actor) {
                raw = publications_[index].bounds.translated(std::bit_cast<Vec2F>(spatial));
            } else if (fixed) {
                auto& shot = std::get<std::reference_wrapper<Projectile>>(slot.native).get();
                raw = publications_[index].bounds.translated(shot.Projectile::position());
            } else {
                auto position = object.position();
                auto boundBox = object.meta_bound_box();
                if (boundBox.is_negative() || boundBox.width() > MAXIMUM_ENTITY_BOUND_BOX ||
                    boundBox.height() > MAXIMUM_ENTITY_BOUND_BOX) {
                    return std::unexpected(
                        EntityMapException::
                            format("Entity id: {} type: {} bound box is negative or beyond the "
                                   "maximum entity bound box size during refresh",
                                   entity->entity_id(), static_cast<int>(entity->entity_type())));
                }
                raw = boundBox.translated(position);
            }
            if (!slot.handle.generation)
                return {};
            if (fixed || !same_bounds(publications_[index].bounds, raw)) {
                auto pieces = split_entity_bounds(geometry_, raw);
                if (!pieces)
                    return std::unexpected(std::move(pieces.error()));
                rects = std::move(*pieces);
            }
        }
        auto identity = entity->unique_id_version();
        bool rename = publications_[index].identity != identity;
        auto uniqueId = rename ? entity->unique_id() : std::nullopt;
        auto existing = uniqueId ? uniqueMap_.maybe_right(*uniqueId) : std::nullopt;
        if (existing && *existing != entityId)
            return std::unexpected(
                EntityMapException::format("Duplicate entity unique id on entity ids ({}) and ({})",
                                           *existing, entityId));

        if (!rects.empty()) {
            auto const& previous = entry.indexed.get().rects;
            if (!std::ranges::equal(rects, previous)) {
                spatial_change_(slot.capabilities, previous, rects);
                // set() replaces previous. Capture only membership transitions
                // now, and publish them after both spatial indices succeed.
                unsigned entered = 0, left = 0;
                for (std::size_t i = 0; i < neighborhoods_.size(); ++i) {
                    auto const& region = neighborhoods_[i];
                    if (!matches_capability(slot.capabilities, region.required))
                        continue;
                    bool was = intersects_region(region.pieces, previous);
                    if (was != intersects_region(region.pieces, rects))
                        (was ? left : entered) |= 1u << i;
                }
                auto refreshed = entry.indexed.set(rects);
                if (!refreshed)
                    return std::unexpected(std::move(refreshed.error()));
                if (performance::ENABLED)
                    ++performance::gEntityWork.changed;
                // Both indices use the same sector scale. Publish the same
                // validated pieces before the next entity can query them.
                if (matches_capability(slot.capabilities, Capability::Physics)) {
                    if (auto moved = physicsMap_.set(entityId, rects); !moved)
                        return std::unexpected(std::move(moved.error()));
                }
                if (entered || left)
                    change_neighborhoods_(entry.slot, left, entered);
            }
            if (!fixed)
                publications_[index].bounds = raw;
        }
        if (rename) {
            if (!uniqueId)
                uniqueMap_.erase_right(entityId);
            else if (!existing)
                uniqueMap_.overwrite(std::move(*uniqueId), entityId);
            publications_[index].identity = identity;
        }
        publications_[index].spatial = spatial;
        return {};
    };

    // Detach the reusable snapshot while callbacks run: even a nested update
    // must not reorder or reallocate the outer traversal's borrowed entries.
    auto borrow = registry_.borrow_();
    auto entries = std::move(entrySortBuffer_);
    auto const revision = membership_.version();
    bool sorted = byType && !membership_.pending(sortedRevision_);
    sortedRevision_.invalidate();
    if (byType)
        performance::counter(performance::Metric::SnapshotHit, sorted);
    auto recycle = make_scope_exit([&] {
        // Nested calls may have published their own snapshot. Never pair
        // its stamp with our older entries after a removal or slot reuse.
        sortedRevision_.invalidate();
        if (!sorted || !membership_.acknowledge(sortedRevision_, revision))
            entries.clear();
        entrySortBuffer_ = std::move(entries);
    });
    auto collect = [&] {
        performance::Span build(performance::Metric::SnapshotBuild);
        entries.clear();
        entries.reserve(spatialMap_.size());
        spatialMap_.for_each_bounds_edit([&](SpatialMap::BoundsEdit indexed) {
            auto slot = indexed.get().value;
            entries.push_back({slot, indexed, slot.get().native});
        });
    };
    auto order = [&] {
        if (sorted)
            return;
        performance::Span timing(performance::Metric::EntityOrder);
        if (byType) {
            entries.sort([](UpdateEntry const& a, UpdateEntry const& b) {
                return a.slot.get().type < b.slot.get().type;
            });
            sorted = true;
        } else if (sortOrder) {
            entries.sort([&sortOrder](UpdateEntry const& a, UpdateEntry const& b) {
                return sortOrder(a.slot.get().owner, b.slot.get().owner);
            });
        }
    };
    auto commit = [&]() -> std::expected<void, StarException> {
        using performance::Clock;
        using performance::Metric;
        using performance::ENABLED;
        performance::Span timing(Metric::EntityCommit);
        // Accumulate per traversal, not one ring event per entity. Keep the
        // clock completely out of non-traced updates.
        auto start = ENABLED ? Clock::now() : Clock::time_point{};
        Clock::duration native{}, callbacks{}, refresh{};
        auto mark = [&](Clock::duration& total) {
            if (ENABLED) {
                auto now = Clock::now();
                total += now - std::exchange(start, now);
            }
        };
        auto report = make_scope_exit([&] {
            if (ENABLED) {
                auto end = Clock::now();
                performance::duration(Metric::EntityNative, end - native, end);
                performance::duration(Metric::EntityCallback, end - callbacks, end);
                performance::duration(Metric::EntityRefresh, end - refresh, end);
            }
        });
        auto remaining = std::span(entries.data(), entries.size());
        while (!remaining.empty()) {
            // Actor bindings accelerate publication, never replace the update.
            if (motion && motion->removals &&
                (std::holds_alternative<std::reference_wrapper<Projectile>>(
                     remaining.front().native) ||
                 std::holds_alternative<std::reference_wrapper<ItemDrop>>(
                     remaining.front().native))) {
                // Keep the original order within each native run. A permission
                // callback or force query may observe the preceding publication.
                auto run = [&]<typename T>() -> std::expected<void, StarException> {
                    do {
                        auto const& entry = remaining.front();
                        remaining = remaining.subspan(1);
                        auto const& slot = entry.slot.get();
                        if (!slot.handle.generation)
                            continue;
                        auto& owner = std::get<std::reference_wrapper<T>>(entry.native).get();
                        if (ENABLED) {
                            ++performance::gEntityWork.visited;
                            if constexpr (std::same_as<T, ItemDrop>)
                                ++performance::gEntityWork.drops;
                            else
                                ++performance::gEntityWork.native;
                        }
                        auto expired = [&]() -> std::expected<bool, StarException> {
                            if constexpr (std::same_as<T, ItemDrop>) {
                                EntityTraceScope trace(owner, "update");
                                if (auto result = owner.tick_(motion->dt, std::cref(*this));
                                    !result)
                                    return std::unexpected(std::move(result.error()));
                                return slot.handle.generation && owner.expired_();
                            } else {
                                return owner.tick_native_(motion->dt);
                            }
                        }();
                        if (!expired)
                            return std::unexpected(
                                with_entity_context(std::move(expired.error()), owner, "update"));
                        if (!slot.handle.generation)
                            continue;
                        if (*expired)
                            motion->removals->get().push_back(slot.handle);
                        mark(native);
                        if (auto result = updateEntityInfo(entry, owner); !result)
                            return std::unexpected(
                                with_entity_context(std::move(result.error()), owner, "refresh"));
                        mark(refresh);
                    } while (!remaining.empty() &&
                             std::holds_alternative<std::reference_wrapper<T>>(
                                 remaining.front().native));
                    return {};
                };
                auto result = std::holds_alternative<std::reference_wrapper<ItemDrop>>(
                                  remaining.front().native)
                                  ? run.template operator()<ItemDrop>()
                                  : run.template operator()<Projectile>();
                if (!result)
                    return result;
                continue;
            }
            auto const& entry = remaining.front();
            remaining = remaining.subspan(1);
            auto const& slot = entry.slot.get();
            if (!slot.handle.generation)
                continue;
            if (ENABLED)
                ++performance::gEntityWork.visited;
            if (callback) {
                if (ENABLED) {
                    ++performance::gEntityWork.updated;
                    if (motion && motion->removals && slot.type == EntityType::Projectile)
                        ++performance::gEntityWork.fallback;
                }
                EntityTraceScope trace(*slot.owner, "update");
                auto result = callback(slot.handle, slot.owner);
                mark(callbacks);
                if (!result)
                    return std::unexpected(
                        with_entity_context(std::move(result.error()), *slot.owner, "update"));
                if (!slot.handle.generation)
                    continue;
            }
            if (auto result = updateEntityInfo(entry, *slot.owner); !result)
                return std::unexpected(
                    with_entity_context(std::move(result.error()), *slot.owner, "refresh"));
            mark(refresh);
        }
        return {};
    };
    if (!motion) {
        if (!sorted)
            collect();
        order();
        return commit();
    }

    // Workers read the same stable spatial nodes, never the owner-only LRU,
    // virtual getters or selectors. Publish cursors only after the whole join.
    enum class Job { Collect, Integrate, Actors, Damage, Sample, Order, Commit, Count };
    using R = TickResource;
    using G = SystemGraph<Job>;
    static constexpr G PIPELINE{{Job::Collect, 0, RESOURCES<R::Spatial>, RESOURCES<R::Entries>,
                                 SystemThread::Worker},
                                {Job::Integrate, 0,
                                 RESOURCES<R::Motion, R::FlightState, R::Classification>,
                                 RESOURCES<R::Plans, R::LocalBounds>, SystemThread::Worker},
                                {Job::Actors, 0, RESOURCES<R::Spatial>, RESOURCES<R::ActorView>,
                                 SystemThread::Worker},
                                {Job::Damage, 0, RESOURCES<R::Spatial>, RESOURCES<R::DamageView>,
                                 SystemThread::Worker},
                                {Job::Sample, 0, RESOURCES<R::Plans, R::Tiles, R::LocalBounds>,
                                 RESOURCES<R::EnvironmentSamples>},
                                {Job::Order, 0, RESOURCES<R::Entities>, RESOURCES<R::Entries>,
                                 SystemThread::Owner, true},
                                {Job::Commit, G::bit(Job::Order) | G::bit(Job::Sample),
                                 RESOURCES<R::Entries, R::EnvironmentSamples, R::Plans>,
                                 (1u << unsigned(R::Count)) - 1, SystemThread::Owner, true}};
    auto& storage = registry_.motion();
    struct Preparation {
        LiveView& view;
        DenseWindow& window;
        bool rebuild;
        bool query;
    };
    auto select = [&](Capability capability, DenseWindow& window) {
        auto& view = liveViews_[std::bit_width(std::to_underlying(capability))];
        // A cold view or one detached by an enclosing traversal stays lazy.
        bool rebuild =
            size() >= 2048 && view.entries.capacity() && membership_.pending(view.revision);
        bool query = std::exchange(window.requested, false) && !window.ready;
        return Preparation{view, window, rebuild, query};
    };
    auto actors = select(Capability::Actor, actors_);
    auto damage = select(Capability::Damage, receivers_);
    auto prepare = [&](Preparation& work, Capability live,
                       Capability spatial) -> std::expected<void, StarException> {
        if (work.rebuild)
            collect_live_(work.view.entries, live);
        if (!work.query)
            return {};
        auto& window = work.window;
        // A nested turn may replace a snapshot still visited by its caller.
        // The world owner is joined here; only enclosing borrows can exist.
        if (window.hits.use_count() != 1)
            window.hits = std::make_shared<List<SlotRef>>();
        else
            window.hits->clear();
        return spatialMap_.for_each(window.pieces, [&](SlotRef slot) {
            if (matches_capability(slot.get().capabilities, spatial))
                window.hits->emplace_back(slot);
        });
    };
    auto publish = [&](Preparation& work) {
        if (work.rebuild)
            (void)membership_.acknowledge(work.view.revision, revision);
        if (performance::ENABLED && work.rebuild)
            ++performance::gEntityWork.rebuilds;
        if (work.query)
            work.window.ready = true;
    };
    auto active = sorted ? 0u : G::bit(Job::Collect);
    if (actors.rebuild || actors.query)
        active |= G::bit(Job::Actors);
    if (damage.rebuild || damage.query)
        active |= G::bit(Job::Damage);
    // With no competing work, leave the range fork to MotionStorage. Even
    // scalar turns must discard the previous plans.
    if (!active ||
        (motion->batches.parallel(storage.handles().size(), 512) && storage.worth_staging_()))
        active |= G::bit(Job::Integrate);
    // A view-only fork needs substantially more registrations to amortize
    // helper wakeup than a wave that also computes flight trajectories.
    constexpr std::size_t VIEW_FORK_SIZE = 8192;
    bool const share = (active & G::bit(Job::Integrate)) || size() >= VIEW_FORK_SIZE;
    return PIPELINE.run(
        share ? motion->batches.shared_world() : SimulationBatches{},
        [&](Job job) -> std::expected<void, StarException> {
            switch (job) {
                case Job::Collect:
                    collect();
                    break;
                case Job::Integrate:
                    return storage.prepare(motion->dt, motion->batches, motion->geometry);
                case Job::Actors:
                    return prepare(actors, Capability::Actor, Capability::Actor);
                case Job::Damage:
                    return prepare(damage, Capability::Damage, Capability::DamageReceiver);
                case Job::Sample:
                    {
                        if (!(active & G::bit(Job::Integrate))) {
                            auto result =
                                storage.prepare(motion->dt, motion->batches, motion->geometry);
                            if (!result)
                                return result;
                        }
                        publish(actors);
                        publish(damage);
                        storage.sample_(motion->sample);
                        // Pack only previous singleton contacts. Partition by
                        // candidate count even when all contacts share a few
                        // words. Commit rechecks the body and live terrain.
                        constexpr std::size_t GRAIN = 64;
                        if (!motion->removals || storage.predictions_.empty() ||
                            !motion->batches.parallel(storage.rows_.size(), GRAIN))
                            break;
                        auto& rows = storage.islandRows_;
                        rows.clear();
                        for (std::size_t w = 0; w < storage.islandCandidates_.size(); ++w) {
                            auto bits =
                                storage.islandCandidates_[w] & storage.activity_[w].collision;
                            for (; bits; bits &= bits - 1) {
                                auto i = w * 64 + std::countr_zero(bits);
                                if (i >= storage.predictions_.size())
                                    break;
                                auto const& prediction = storage.predictions_[i];
                                auto const& plan = prediction.integration;
                                if (prediction.handle == storage.handles_[i] && plan.steps &&
                                    std::holds_alternative<RectF>(plan.path))
                                    rows.push_back(static_cast<std::uint32_t>(i));
                            }
                        }
                        if (!motion->batches.parallel(rows.size(), GRAIN))
                            break;
                        return motion->batches
                            .run(rows.size(), GRAIN,
                                 [&](std::size_t first, std::size_t end,
                                     std::size_t) -> std::expected<void, StarException> {
                                     for (auto j = first; j < end; ++j) {
                                         auto i = rows[j];
                                         auto const& plan = storage.predictions_[i].integration;
                                         auto flight = storage.rows_[i].flight;
                                         auto& body = storage.flights_[flight].controller.get();
                                         body.solve_island_(plan.movement, motion->dt / plan.steps);
                                     }
                                     return {};
                                 });
                    }
                case Job::Order:
                    order();
                    break;
                case Job::Commit:
                    return commit();
                case Job::Count:
                    std::abort();
            }
            return {};
        },
        {}, active);
}

EntityId EntityMap::unique_entity_id(String const& uniqueId) const {
    return uniqueMap_.maybe_right(uniqueId).value_or(NULL_ENTITY_ID);
}

std::shared_ptr<Entity> EntityMap::entity(EntityId entityId) const {
    auto entry = spatialMap_.find_ref(entityId);
    if (!entry)
        return {};
    auto const& entity = entry->get().get().owner;
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((!entity || entity->entity_id() == entityId));
    }
    return entity;
}

std::shared_ptr<Entity> EntityMap::unique_entity(String const& uniqueId) const {
    return entity(unique_entity_id(uniqueId));
}

std::expected<List<std::shared_ptr<Entity>>, StarException>
EntityMap::entity_query(RectF const& boundBox, EntityFilter const& filter) const {
    List<std::shared_ptr<Entity>> values;
    auto result = for_each_entity(boundBox,
                                  [&](std::shared_ptr<Entity> const& entity)
                                      -> std::expected<void, StarException> {
                                      if (filter) {
                                          auto accepted = filter(entity);
                                          if (!accepted)
                                              return std::unexpected(std::move(accepted.error()));
                                          if (!*accepted)
                                              return {};
                                      }
                                      values.push_back(entity);
                                      return {};
                                  });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return values;
}

std::expected<List<std::shared_ptr<Entity>>, StarException>
EntityMap::entities_at(Vec2F const& pos, EntityFilter const& filter) const {
    auto entityList = entity_query(RectF::with_center(pos, {0, 0}), filter);
    if (!entityList)
        return std::unexpected(std::move(entityList.error()));
    sort_by_key(*entityList, [&](std::shared_ptr<Entity> const& entity) -> float {
        return geometry_.diff(entity->position(), pos).magnitude_squared();
    });
    return std::move(*entityList);
}

std::expected<List<std::shared_ptr<TileEntity>>, StarException>
EntityMap::entities_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> const& filter) const {
    List<std::shared_ptr<TileEntity>> values;
    auto result =
        for_each_entity_at_tile(pos,
                                [&](std::shared_ptr<TileEntity> const& entity)
                                    -> std::expected<void, StarException> {
                                    if (filter) {
                                        auto accepted = filter(entity);
                                        if (!accepted)
                                            return std::unexpected(std::move(accepted.error()));
                                        if (!*accepted)
                                            return {};
                                    }
                                    values.push_back(entity);
                                    return {};
                                });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return values;
}

std::optional<EntityDamageTeam> EntityMap::damage_team(EntityId id) const {
    // Unlike type, team can change inside a selector without a spatial edit.
    if (auto entry = spatialMap_.find_ref(id))
        return entry->get().get().owner->damage_state().team;
    return {};
}

std::expected<void, StarException> EntityMap::for_each_actor(std::optional<RectF> const& bounds,
                                                             EntityCallback const& callback,
                                                             ActorFilter filter) const {
    if (!callback)
        return std::unexpected(EntityMapException("Missing EntityMap::for_each_actor callback"));
    if (!bounds)
        return for_each_checked(
            [&](EntityHandle handle, auto const& owner) -> std::expected<void, StarException> {
                if (filter.accepts(owner->entity_type(), handle.id))
                    return callback(owner);
                return {};
            },
            Capability::Actor);
    auto result = visit_region_(
        *bounds,
        [&](auto const& slot) -> std::expected<bool, StarException> {
            if (filter.accepts(slot.type, slot.handle.id)) {
                if (auto visited = callback(slot.owner); !visited)
                    return std::unexpected(std::move(visited.error()));
            }
            return false;
        },
        Capability::Actor);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> EntityMap::for_each_entity(RectF const& boundBox,
                                                              EntityCallback const& callback,
                                                              Capability required) const {
    if (!callback)
        return std::unexpected(EntityMapException("Missing EntityMap::for_each_entity callback"));
    auto result = visit_region_(
        boundBox,
        [&](auto const& slot) -> std::expected<bool, StarException> {
            if (auto visited = callback(slot.owner); !visited)
                return std::unexpected(std::move(visited.error()));
            return false;
        },
        required);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> EntityMap::for_each_live_in(RectF const& bounds,
                                                               LiveCallback const& callback,
                                                               Capability required) const {
    if (!callback)
        return std::unexpected(EntityMapException("Missing EntityMap::for_each_live_in callback"));
    auto result = visit_region_(
        bounds,
        [&](auto const& slot) -> std::expected<bool, StarException> {
            if (auto visited = callback(slot.handle, slot.owner); !visited)
                return std::unexpected(std::move(visited.error()));
            return false;
        },
        required);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

EntityMap::SpatialMap::Entry const& EntityMap::indexed_entry_(SlotRef slot) const {
    return spatialMap_.entries().find(slot.get().handle.id)->second;
}

void EntityMap::change_neighborhoods_(SlotRef slot, unsigned previous, unsigned current) {
    // Descend so dropping a now-dense window never shifts a pending mask bit.
    for (auto changes = previous ^ current; changes;) {
        auto i = std::bit_width(changes) - 1;
        auto bit = 1u << i;
        changes ^= bit;
        auto& hits = neighborhoods_[i].hits;
        if (!(current & bit)) {
            auto found = std::ranges::find_if(hits, [&](SlotRef other) {
                return std::addressof(other.get()) == std::addressof(slot.get());
            });
            if (found != hits.end())
                hits.erase(found);
        } else if (hits.size() == NEIGHBORHOOD_LIMIT) {
            neighborhoods_.erase(neighborhoods_.begin() + i);
        } else {
            // SpatialHash2D orders by stable entry address, not entity ID or slot.
            auto where =
                std::lower_bound(hits.begin(), hits.end(), indexed_entry_(slot),
                                 [&](SlotRef other, SpatialMap::Entry const& node) {
                                     return std::less<>{}(std::addressof(indexed_entry_(other)),
                                                          std::addressof(node));
                                 });
            hits.insert(where, slot);
        }
    }
}

std::expected<void, StarException>
EntityMap::collect_region_(RectF const& bounds, Capability required, RegionHits& hits) const {
    for (auto& region : neighborhoods_) {
        if (region.required == required && same_bounds(region.bounds, bounds)) {
            region.lastUse = ++neighborhoodClock_;
            hits = region.hits;
            return {};
        }
    }

    auto rects = closed_query_bounds(bounds);
    if (!rects)
        return std::unexpected(std::move(rects.error()));

    // Moving perception windows: retain the overlap, querying only exposed strips.
    // Work in closed canonical pieces so crossing the seam never loses an endpoint.
    SmallList<RectF, 8> exposed;
    auto source = neighborhoods_.end();
    bool covered = false;
    if (required == Capability::Any || required == Capability::Actor) {
        // Prefer a covering window (no hash query), then the last overlapping one.
        for (auto it = neighborhoods_.begin(); it != neighborhoods_.end(); ++it) {
            if (it->required != required)
                continue;
            bool overlap = false;
            bool contains = true;
            for (auto const& piece : *rects) {
                bool inside = false;
                for (auto const& old : it->pieces) {
                    if (old.contains(piece)) {
                        inside = true;
                        break;
                    }
                    overlap = overlap || old.intersects(piece, false);
                }
                contains = contains && inside;
                overlap = overlap || inside;
            }
            if (contains) {
                source = it;
                covered = true;
                break;
            }
            if (overlap && (source == neighborhoods_.end() || it->lastUse > source->lastUse))
                source = it;
        }
    }
    bool reuse = source != neighborhoods_.end();
    if (reuse && !covered) {
        for (auto const& piece : *rects) {
            auto old = std::ranges::find_if(source->pieces, [&](auto const& previous) {
                return previous.contains(piece) || previous.intersects(piece, false);
            });
            if (old == source->pieces.end())
                exposed.emplace_back(piece);
            else if (!old->contains(piece))
                for (auto const& strip : piece.subtract(*old))
                    exposed.emplace_back(strip);
        }
    }

    SmallList<EntryRef, NEIGHBORHOOD_LIMIT> retained;
    if (required == Capability::Physics) {
        auto result =
            physicsMap_.for_each(*rects, [&](EntryRef node) { retained.push_back(node); });
        if (!result)
            return std::unexpected(std::move(result.error()));
        // The secondary hash deduplicates closed pieces in its own node order.
        // Restore primary order before snapshotting slots for reentrant callbacks.
        std::ranges::sort(retained, std::less<>{},
                          [](EntryRef node) { return std::addressof(node.get()); });
    } else if (reuse) {
        for (auto slot : source->hits) {
            auto const& indexed = indexed_entry_(slot);
            if (!intersects_region(*rects, indexed.rects))
                continue;
            if (exposed.empty())
                hits.emplace_back(slot);
            else
                retained.emplace_back(indexed);
        }
    }

    // Merge the two address-ordered streams before any user callback. Closed strip
    // edges and entities spanning multiple pieces can appear in both streams.
    auto next = retained.begin();
    auto append = [&](SlotRef slot) {
        if (!matches_capability(slot.get().capabilities, required))
            return;
        if (next != retained.end()) {
            auto const& indexed = indexed_entry_(slot);
            while (next != retained.end() &&
                   std::less<>{}(std::addressof(next->get()), std::addressof(indexed)))
                hits.emplace_back((next++)->get().value);
            if (next != retained.end() && std::addressof(next->get()) == std::addressof(indexed))
                ++next;
        }
        hits.emplace_back(slot);
    };
    if (required != Capability::Physics && (!reuse || !exposed.empty())) {
        auto result =
            reuse ? spatialMap_.for_each(exposed, append) : spatialMap_.for_each(*rects, append);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    for (; next != retained.end(); ++next)
        hits.emplace_back(next->get().value);
    // Learn only repeated, expensive queries. A moving or one-off window
    // must not create speculative work on every subsequent tick.
    if (hits.size() >= 256 &&
        (required == Capability::Actor || required == Capability::DamageReceiver)) {
        auto& window = required == Capability::Actor ? actors_ : receivers_;
        if (!window.pieces.empty() && same_bounds(window.bounds, bounds))
            window.requested = true;
        else if (!window.requested) {
            window.bounds = bounds;
            window.pieces = *rects;
            window.ready = false;
        }
    }
    if (hits.size() <= NEIGHBORHOOD_LIMIT) {
        // Recycle only after collecting both streams: the victim may be the source.
        auto& region = neighborhoods_.size() < NEIGHBORHOOD_COUNT
                           ? neighborhoods_.emplace_back()
                           : *std::ranges::min_element(neighborhoods_, {}, &Neighborhood::lastUse);
        region.bounds = bounds;
        region.pieces = std::move(*rects);
        region.required = required;
        region.lastUse = ++neighborhoodClock_;
        region.hits = hits;
    }
    return {};
}

template <typename Filter>
std::expected<bool, StarException>
EntityMap::visit_region_(RectF const& bounds, Filter const& filter, Capability required) const {
    if (bounds.is_null())
        return false;
    if ((required == Capability::Physics && !physicsMap_.size()) ||
        (required == Capability::StatusSource && !statusSources_)) {
        // Preserve query errors even when no spatial scan is necessary.
        if (!valid_spatial_bounds(bounds))
            return std::unexpected(EntityMapException("Invalid spatial bounds"));
        return false;
    }
    auto visit = [&](std::span<SlotRef const> hits) -> std::expected<bool, StarException> {
        auto borrow = registry_.borrow_();
        for (auto hit : hits) {
            auto const& slot = hit.get();
            if (!slot.handle.generation)
                continue;
            auto matched = filter(slot);
            if (!matched || (*matched && slot.handle.generation))
                return matched;
        }
        return false;
    };
    if (required == Capability::Actor || required == Capability::DamageReceiver) {
        auto& window = required == Capability::Actor ? actors_ : receivers_;
        if (window.ready && same_bounds(window.bounds, bounds)) {
            window.requested = true;
            auto snapshot = window.hits;
            return visit(*snapshot);
        }
    }
    RegionHits hits;
    if (auto collected = collect_region_(bounds, required, hits); !collected)
        return std::unexpected(std::move(collected.error()));
    return visit({hits.data(), hits.size()});
}

std::expected<void, StarException>
EntityMap::for_each_entity_line(Vec2F const& begin, Vec2F const& end,
                                EntityCallback const& callback) const {
    if (!callback)
        return std::unexpected(
            EntityMapException("Missing EntityMap::for_each_entity_line callback"));
    auto lines = split_query_line(begin, end);
    if (!lines)
        return std::unexpected(std::move(lines.error()));
    return for_each_entity(
        RectF::bound_box_of(begin, end),
        [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            auto intersects = line_hits_entity(*this, *lines, *entity);
            if (!intersects)
                return std::unexpected(std::move(intersects.error()));
            if (*intersects)
                return callback(entity);
            return {};
        },
        Capability::Any);
}

std::expected<void, StarException>
EntityMap::for_each_entity_at_tile(Vec2I const& pos,
                                   EntityCallbackOf<TileEntity> const& callback) const {
    if (!callback)
        return std::unexpected(
            EntityMapException("Missing EntityMap::for_each_entity_at_tile callback"));
    return for_each_entity(
        tile_query_bounds(geometry_, pos),
        [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            if (auto tile = as_ref<TileEntity>(*entity)) {
                std::shared_ptr<TileEntity> owner;
                auto visited =
                    visit_tile_spaces(geometry_, pos, tile->get(),
                                      [&]() -> std::expected<bool, StarException> {
                                          if (!owner)
                                              owner = std::shared_ptr<TileEntity>(entity,
                                                                                  std::addressof(
                                                                                      tile->get()));
                                          auto result = callback(owner);
                                          if (!result)
                                              return std::unexpected(std::move(result.error()));
                                          return false;
                                      });
                if (!visited)
                    return std::unexpected(std::move(visited.error()));
            }
            return {};
        },
        Capability::Tile);
}

std::expected<void, StarException> EntityMap::for_all_entities(
    EntityCallback const& callback,
    std::function<bool(std::shared_ptr<Entity> const&, std::shared_ptr<Entity> const&)> sortOrder)
    const {
    if (!callback)
        return std::unexpected(EntityMapException("Missing EntityMap::for_all_entities callback"));
    return for_each_checked([&](EntityHandle, auto const& entity) { return callback(entity); },
                            Capability::Any, sortOrder);
}

std::expected<void, StarException> EntityMap::for_each_checked(LiveCallback const& callback,
                                                               Capability required,
                                                               SortOrder const& sortOrder) const {
    if (!callback)
        return std::unexpected(EntityMapException("Missing EntityMap::for_each_checked callback"));
    return for_each_live(
        [&](EntityHandle handle, auto const& entity) -> std::expected<void, StarException> {
            auto result = callback(handle, entity);
            if (!result) {
                auto type = enum_name<ENTITY_TYPE_NAMES>(entity->entity_type());
                if (!type)
                    return std::unexpected(
                        result.error().with_related(type.error(),
                                                    "Naming the failing entity type"));
                auto name = entity->name();
                if (!name)
                    return std::unexpected(
                        result.error().with_related(name.error(), "Naming the failing entity"));
                auto logged = entity->root()
                                  .logger()
                                  .error("[EntityMap] Exception caught running for_all_entities "
                                         "callback for {} entity {} (named \"{}\")",
                                         *type, entity->entity_id(), *name);
                if (!logged)
                    return std::unexpected(
                        result.error().with_related(logged.error(),
                                                    "Logging the entity callback failure"));
                return std::unexpected(std::move(result.error()));
            }
            return {};
        },
        sortOrder, required);
}

void EntityMap::collect_live_(List<SlotRef>& entries, Capability required) const {
    entries.clear();
    entries.reserve(spatialMap_.size());
    for (auto const& [id, entry] : spatialMap_.entries())
        if (matches_capability(entry.value.get().capabilities, required))
            entries.push_back(entry.value);
}

std::expected<void, StarException> EntityMap::for_each_live(LiveCallback const& callback,
                                                            SortOrder const& sortOrder,
                                                            Capability required) const {
    return visit_live_(callback, sortOrder, required, false);
}

std::expected<void, StarException>
EntityMap::for_each_active_damage(LiveCallback const& callback) const {
    return visit_live_(callback, {}, Capability::Damage, true);
}

std::expected<void, StarException> EntityMap::visit_live_(LiveCallback const& callback,
                                                          SortOrder const& sortOrder,
                                                          Capability required,
                                                          bool activeDamage) const {
    if (!callback)
        return std::unexpected(EntityMapException("Missing EntityMap::for_each_live callback"));
    auto mask = std::to_underlying(required);
    auto index = std::bit_width(mask);
    if (index >= VIEW_COUNT || (mask && !std::has_single_bit(mask)))
        return std::unexpected(EntityMapException("Expected one live entity capability"));
    auto borrow = registry_.borrow_();
    auto& view = liveViews_[index];
    // Rehash can reorder even unrelated capabilities. Filter in primary map
    // order on a membership change, never on movement or a callback result.
    auto entries = std::move(view.entries);
    auto const revision = membership_.version();
    bool const rebuild = membership_.pending(view.revision);
    view.revision.invalidate();
    auto release = make_scope_exit([&] {
        // A nested traversal may have acknowledged a newer buffer.
        view.revision.invalidate();
        if (sortOrder || !membership_.acknowledge(view.revision, revision))
            entries.clear();
        view.entries = std::move(entries);
    });
    if (rebuild) {
        collect_live_(entries, required);
        if (performance::ENABLED)
            ++performance::gEntityWork.rebuilds;
        if (required == Capability::Drawables && !sortOrder)
            entries.sort(
                [](SlotRef a, SlotRef b) { return a.get().handle.id < b.get().handle.id; });
    }
    if (performance::ENABLED &&
        (required == Capability::Damage || required == Capability::RenderEvents)) {
        using enum performance::Metric;
        bool damage = required == Capability::Damage;
        performance::counter(damage ? DamageCandidates : EventCandidates, entries.size());
        performance::counter(damage ? DamageSkipped : EventSkipped,
                             spatialMap_.size() - entries.size());
    }
    if (activeDamage) {
        std::size_t dispatched = 0;
        auto report = make_scope_exit(
            [&] { performance::counter(performance::Metric::DamageActive, dispatched); });
        auto dispatch = [&](SlotRef entry) -> std::expected<void, StarException> {
            auto const& slot = entry.get();
            if (!slot.handle.generation || !slot.owner->damage_state().active())
                return {};
            ++dispatched;
            return callback(slot.handle, slot.owner);
        };
        // An enclosing pass may still be using the old ordinals. Never rebind
        // its words after a nested insertion or removal.
        if (registry_.borrowDepth_ > 1) {
            for (auto entry : entries)
                if (auto result = dispatch(entry); !result)
                    return result;
            return {};
        }
        bind_damage_(entries);
        for (std::size_t w = 0; w < damageWords_.size(); ++w) {
            auto const& word = damageWords_[w];
            if (!word)
                continue;
            auto const base = w * 64;
            auto const count = std::min<std::size_t>(64, entries.size() - base);
            // Density selects only the traversal. Read eligibility live even in
            // a full word: callbacks can disable or replace the next owner.
            if (4u * std::popcount(word) >= count) {
                for (std::size_t lane = 0; lane < count; ++lane) {
                    if (!(word & (std::uint64_t{1} << lane)))
                        continue;
                    if (auto result = dispatch(entries[base + lane]); !result)
                        return result;
                }
                continue;
            }
            auto remaining = ~std::uint64_t{};
            while (auto bits = word & remaining) {
                auto lane = std::countr_zero(bits);
                // Reload after every callback. A later lane can wake or sleep
                // immediately; a lane already passed must wait for next tick.
                remaining = (~std::uint64_t{} << lane) << 1;
                if (auto result = dispatch(entries[base + lane]); !result)
                    return result;
            }
        }
        return {};
    }
    if (sortOrder)
        entries.sort([&](SlotRef a, SlotRef b) { return sortOrder(a.get().owner, b.get().owner); });
    for (auto entry : entries) {
        auto const& slot = entry.get();
        if (slot.handle.generation) {
            if (auto result = callback(slot.handle, slot.owner); !result)
                return result;
        }
    }
    return {};
}

std::expected<void, StarException> EntityMap::combine_drop_(ItemDrop& receiver, World& world,
                                                            RectF const& bounds) const {
    // The random draw has already happened. A full stack cannot accept a
    // nonempty source, but even a failed scripted canTake is observable.
    if (!scriptedDrops_ && receiver.item_->count() >= receiver.item_->max_stack() &&
        valid_spatial_bounds(bounds)) {
        if (performance::ENABLED)
            ++performance::gEntityWork.fullStacks;
        return {};
    }
    auto merged = visit_region_(
        bounds,
        [&](auto const& slot) {
            return receiver.try_merge_(world, as_ref<ItemDrop>(*slot.owner)->get());
        },
        Capability::Drop);
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    return {};
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityMap::find_entity(RectF const& boundBox, EntityFilter const& filter) const {
    if (!filter)
        return std::unexpected(EntityMapException("Missing EntityMap::find_entity filter"));
    std::shared_ptr<Entity> found;
    auto result = visit_region_(
        boundBox,
        [&](auto const& slot) {
            auto accepted = filter(slot.owner);
            if (accepted && *accepted)
                found = slot.owner;
            return accepted;
        },
        Capability::Any);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!*result)
        return {};
    return found;
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityMap::find_entity_line(Vec2F const& begin, Vec2F const& end,
                            EntityFilter const& filter) const {
    if (!filter)
        return std::unexpected(EntityMapException("Missing EntityMap::find_entity_line filter"));
    auto lines = split_query_line(begin, end);
    if (!lines)
        return std::unexpected(std::move(lines.error()));
    return find_entity(RectF::bound_box_of(begin, end),
                       [&](std::shared_ptr<Entity> const& entity)
                           -> std::expected<bool, StarException> {
                           auto intersects = line_hits_entity(*this, *lines, *entity);
                           if (!intersects)
                               return std::unexpected(std::move(intersects.error()));
                           if (*intersects)
                               return filter(entity);
                           return false;
                       });
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityMap::find_entity_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> const& filter) const {
    if (!filter)
        return std::unexpected(EntityMapException("Missing EntityMap::find_entity_at_tile filter"));
    return find_entity(tile_query_bounds(geometry_, pos),
                       [&](std::shared_ptr<Entity> const& entity)
                           -> std::expected<bool, StarException> {
                           if (auto tile = as_ref<TileEntity>(*entity)) {
                               std::shared_ptr<TileEntity> owner;
                               return visit_tile_spaces(geometry_, pos, tile->get(), [&] {
                                   if (!owner)
                                       owner =
                                           std::shared_ptr<TileEntity>(entity,
                                                                       std::addressof(tile->get()));
                                   return filter(owner);
                               });
                           }
                           return false;
                       });
}

std::expected<List<std::shared_ptr<Entity>>, StarException>
EntityMap::entity_line_query(Vec2F const& begin, Vec2F const& end,
                             EntityFilter const& filter) const {
    List<std::shared_ptr<Entity>> values;
    auto result =
        for_each_entity_line(begin, end,
                             [&](std::shared_ptr<Entity> const& entity)
                                 -> std::expected<void, StarException> {
                                 if (filter) {
                                     auto accepted = filter(entity);
                                     if (!accepted)
                                         return std::unexpected(std::move(accepted.error()));
                                     if (!*accepted)
                                         return {};
                                 }
                                 values.push_back(entity);
                                 return {};
                             });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return values;
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityMap::closest_entity(Vec2F const& center, float radius, EntityFilter const& filter) const {
    std::shared_ptr<Entity> closest;
    float distSquared = square(radius);
    RectF boundBox(center[0] - radius, center[1] - radius, center[0] + radius, center[1] + radius);
    auto result = for_each_entity(
        boundBox,
        [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            Vec2F pos = entity->position();
            float thisDistSquared = geometry_.diff(center, pos).magnitude_squared();
            if (distSquared > thisDistSquared) {
                if (filter) {
                    auto accepted = filter(entity);
                    if (!accepted)
                        return std::unexpected(std::move(accepted.error()));
                    if (!*accepted)
                        return {};
                }
                distSquared = thisDistSquared;
                closest = entity;
            }
            return {};
        },
        Capability::Any);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return closest;
}
std::expected<std::shared_ptr<InteractiveEntity>, StarException>
EntityMap::interactive_entity_near(Vec2F const& pos, float maxRadius) const {
    auto radius = Vec2F::filled(maxRadius);
    RectF rect(pos - radius, pos + radius);
    std::shared_ptr<InteractiveEntity> interactiveEntity;
    double bestDistance = maxRadius + 100;
    double bestCenterDistance = maxRadius + 100;
    auto result = visit_region_(
        rect,
        [&](auto const& slot) -> std::expected<bool, StarException> {
            if (!slot.interactionActive)
                return false;
            auto const& entity = slot.owner;
            auto& ie = as_ref<InteractiveEntity>(*entity)->get();
            if (!ie.is_interactive())
                return false;
            auto consider = [&](float distance, float centerDistance) {
                if (distance < bestDistance ||
                    (distance == bestDistance && centerDistance < bestCenterDistance)) {
                    interactiveEntity =
                        std::shared_ptr<InteractiveEntity>(entity, std::addressof(ie));
                    bestDistance = distance;
                    bestCenterDistance = centerDistance;
                }
            };
            if (matches_capability(slot.capabilities, Capability::Tile)) {
                auto& tile = as_ref<TileEntity>(*entity)->get();
                auto spaces = tile.interactive_spaces();
                if (spaces.empty())
                    return false;
                auto origin = tile.tile_position();
                auto center = geometry_.diff(tile.meta_bound_box().center() + tile.position(), pos)
                                  .magnitude();
                for (auto const& space : spaces)
                    consider(geometry_.diff(pos, center_of_tile(space + origin)).magnitude(),
                             center);
            } else {
                auto box = ie.interactive_bound_box().translated(entity->position());
                consider(geometry_.diff_to_nearest_coord_in_box(box, pos).magnitude(),
                         geometry_.diff(box.center(), pos).magnitude());
            }
            return false;
        },
        Capability::Interactive);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (bestDistance <= maxRadius)
        return interactiveEntity;
    return {};
}

std::expected<bool, StarException> EntityMap::tile_is_occupied(Vec2I const& pos,
                                                               bool includeEphemeral) const {
    auto result =
        find_entity(tile_query_bounds(geometry_, pos),
                    [&](std::shared_ptr<Entity> const& entity)
                        -> std::expected<bool, StarException> {
                        if (auto tile = as_ref<TileEntity>(*entity);
                            tile && (includeEphemeral || !tile->get().ephemeral()))
                            return visit_tile_spaces(geometry_, pos, tile->get(),
                                                     []() -> std::expected<bool, StarException> {
                                                         return true;
                                                     });
                        return false;
                    });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return static_cast<bool>(*result);
}

std::expected<bool, StarException> EntityMap::space_is_occupied(RectF const& rect,
                                                                bool includeEphemeral) const {
    auto bounds = closed_query_bounds(rect);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    return spatialMap_.any_of(*bounds, [&](SlotRef slot) -> std::expected<bool, StarException> {
        auto const& entity = slot.get().owner;
        if (!includeEphemeral && entity->ephemeral())
            return false;
        auto boxes =
            split_entity_bounds(geometry_, entity->collision_area().translated(entity->position()));
        if (!boxes)
            return std::unexpected(std::move(boxes.error()));
        for (auto const& box : *boxes)
            for (auto const& query : *bounds)
                if (!box.is_null() && query.intersects(box))
                    return true;
        return false;
    });
}

}  // namespace Star
