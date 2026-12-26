import std;
import star.format;
import star.json;
import star.string;
import star.id_map;
import star.map;
import star.set;
import star.spatial_hash_2d;
import star.bi_map;
import star.data_stream;
import star.game_types;
import star.poly;
import star.rect;
import star.vector;
import star.strong_typedef;
import star.data_stream_extra;
import star.logging;
import star.color;
import star.list;
import star.rpc_promise;
import star.light_source;
import star.entity;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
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
import star.world;
import star.world_services;

import star.damage_manager;

import star.entity_map;
import star.entity_registry;
import star.monster;
import star.performance;
import star.projectile;
import star.simulation_batches;
import star.simulation_graph;

import star.line;
import star.algorithm;
namespace Star {

namespace {
using CombatWork = performance::MetricTotals::CombatWork;
inline void account(std::uint64_t CombatWork::* field, std::uint64_t count = 1) {
    if (performance::ENABLED && performance::gMetricTotals)
        performance::gMetricTotals->combat.*field += count;
}

// Both broad-phase lines and exact body tests write complete words. The owner
// alone compacts them into candidate indices, in traversal order, after success.
template <typename Scratch, typename Row>
std::expected<void, StarException>
select_batch(SimulationBatches batches, std::size_t grain, std::vector<Row> const& rows,
             std::vector<std::uint64_t>& words, auto test, auto accept) {
    enum class Job { Intersect, Compact, Count };
    using R = TickResource;
    using G = SystemGraph<Job>;
    static constexpr G PIPELINE{{Job::Intersect, 0, RESOURCES<R::CombatInputs>,
                                 RESOURCES<R::CombatResults>, SystemThread::Worker},
                                {Job::Compact, G::bit(Job::Intersect), RESOURCES<R::CombatResults>,
                                 RESOURCES<R::Damage>}};
    constexpr std::size_t WIDTH = 64;
    words.resize((rows.size() + WIDTH - 1) / WIDTH);
    auto intersect = [&](std::size_t first, std::size_t last,
                         std::size_t) -> std::expected<void, StarException> {
        Scratch scratch;
        for (auto w = first; w < last; ++w) {
            auto begin = w * WIDTH;
            auto end = std::min(begin + WIDTH, rows.size());
            std::uint64_t hits = 0;
            for (auto i = begin; i < end; ++i)
                if (test(scratch, rows[i]))
                    hits |= std::uint64_t{1} << (i - begin);
            words[w] = hits;
        }
        return {};
    };
    auto shared = batches.shared_world();
    return PIPELINE.run(shared, [&](Job job) -> std::expected<void, StarException> {
        if (job == Job::Intersect)
            return shared.run_balanced(words.size(), std::max<std::size_t>(grain / WIDTH, 1),
                                       intersect);
        for (std::size_t w = 0; w < words.size(); ++w)
            for (auto bits = words[w]; bits; bits &= bits - 1)
                accept(rows[w * WIDTH + std::countr_zero(bits)].index);
        return {};
    });
}

std::string_view damage_type_name(DamageType type) {
    return PerfectEnumMap<DAMAGE_TYPE_NAMES>::find_name(type).value_or("unknown");
}

std::string_view hit_type_name(HitType type) {
    return PerfectEnumMap<HIT_TYPE_NAMES>::find_name(type).value_or("unknown");
}

// The causing entity's spawn history carries the original shooter. A bare source
// ID (including one received over the wire) may already belong to someone else.
std::optional<EntityTraceScope> attacker_trace(EntityId causingId, EntityId sourceId) {
    if (sourceId == NULL_ENTITY_ID || sourceId == causingId)
        return {};
    return std::optional<EntityTraceScope>(std::in_place, sourceId, "attacker");
}

template <typename Callback>
auto damage_callback(Entity& entity, std::string_view stage, Callback&& callback,
                     std::string_view detail = {}) {
    EntityTraceScope scope(entity, stage, detail);
    auto result = callback();
    if (!result)
        result.error() = with_entity_context(std::move(result.error()), entity, stage);
    return result;
}
}  // namespace

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, RemoteHitRequest const& request) {
    auto result = ds << request.causingEntityId << request.targetEntityId << request.damageRequest;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, RemoteHitRequest& request) {
    auto result = ds >> request.causingEntityId >> request.targetEntityId >> request.damageRequest;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, RemoteDamageRequest const& request) {
    auto result = ds << request.causingEntityId << request.targetEntityId << request.damageRequest;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, RemoteDamageRequest& request) {
    auto result = ds >> request.causingEntityId >> request.targetEntityId >> request.damageRequest;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, RemoteDamageNotification const& notification) {
    auto result = ds << notification.sourceEntityId << notification.damageNotification;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, RemoteDamageNotification& notification) {
    auto result = ds >> notification.sourceEntityId >> notification.damageNotification;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

DamageManager::DamageManager(World& world, EntityMap const& entities, ConnectionId connectionId,
                             Presentation presentation)
    : world_(world),
      entities_(entities),
      connectionId_(connectionId),
      presentation_(presentation) {}

std::size_t DamageManager::DamageCooldowns::schedule(float timeout) {
    // Consecutive equal countdowns have identical future float subtractions.
    // Do not convert to absolute time: rounding can shift the first legal hit.
    if (clocks.empty() || clocks.back().remaining != timeout)
        clocks.push_back({timeout, {}});
    return clocks.size() - 1;
}

void DamageManager::DamageCooldowns::advance(EntityMap const& entities, float dt) {
    auto revision = entities.membership_.version();
    bool changed = std::exchange(membership, revision) != revision;
    if (clocks.empty())
        return;
    bool expired = false;
    for (auto& clock : clocks) {
        clock.remaining -= dt;
        expired |= clock.remaining <= 0.f;
    }
    if (!expired && !changed)
        return;
    // Contact waves often share one clock across thousands of registrations.
    // No handles or survivor indices need remapping when that wave is over.
    if (expired && clocks.size() == 1) {
        pairs.clear();
        for (auto const& row : groups)
            bySlot[row.target.slot] = 0;
        groups.clear();
        clocks.clear();
        return;
    }

    // Rebuild only on expiry or structural edits. Copy a shared countdown
    // once, dropping clocks whose last owner disappeared or was replaced.
    auto keep = [&](std::size_t& index) {
        auto& clock = clocks[index];
        if (clock.remaining <= 0.f)
            return false;
        if (!clock.survivor) {
            clock.survivor = survivors.size();
            survivors.push_back({clock.remaining, {}});
        }
        index = *clock.survivor;
        return true;
    };
    for (auto it = pairs.begin(); it != pairs.end();) {
        if ((changed &&
             (!entities.contains(it->first.target) || !entities.contains(it->first.causing))) ||
            !keep(it->second))
            it = pairs.erase(it);
        else
            ++it;
    }
    // A swapped-in tail row has already aged this tick. Walking backwards
    // also lets simultaneous expirations pop without moving dead histories.
    for (auto remaining = groups.size(); remaining != 0;) {
        auto i = --remaining;
        auto& row = groups[i];
        if (!changed || entities.contains(row.target)) {
            auto& events = row.events;
            auto kept = events.begin();
            for (auto it = events.begin(); it != events.end(); ++it) {
                if (!keep(it->clock))
                    continue;
                if (kept != it)
                    *kept = std::move(*it);
                ++kept;
            }
            events.erase(kept, events.end());
            if (!events.empty())
                continue;
        }
        bySlot[row.target.slot] = 0;
        if (i + 1 != groups.size()) {
            row = std::move(groups.back());
            bySlot[row.target.slot] = static_cast<std::uint32_t>(i + 1);
        }
        groups.pop_back();
    }
    clocks.swap(survivors);
    survivors.clear();
}

std::expected<void, StarException> DamageManager::update(float dt) {
    auto const& entities = entities_.get();
    auto const before = performance::ENABLED ? performance::gAllocations : 0;
    auto const lookups = performance::ENABLED ? performance::gEntityWork.lookups : 0;
    auto record = make_scope_exit([&] {
        if (performance::ENABLED) {
            account(&CombatWork::allocations, performance::gAllocations - before);
            account(&CombatWork::lookups, performance::gEntityWork.lookups - lookups);
        }
    });
    cooldowns_.advance(entities, dt);

    // Detach even the spill buffers: a nested damage pass must not invalidate
    // the outer query or its ordered hit list. Retain capacity, never borrows.
    auto buffer = std::move(queryBuffer_);
    // Moving an optional rectangle does not disengage it. A reentrant pass
    // must never see a matching key with a moved-out candidate list.
    queryBuffer_.lines.reset();
    queryBuffer_.polygons.reset();
    auto recycle = make_scope_exit([&] {
        buffer.lines.reset();
        buffer.polygons.reset();
        buffer.inbox.hits.clear();
        buffer.intersections.clear();
        buffer.tests.clear();
        queryBuffer_ = std::move(buffer);
    });
    auto visit = [&](EntityHandle handle,
                     std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
        auto emitter = entities.registry().get<Emitter>(handle);
        if (!emitter)
            return {};
        return update_entity_(handle, *entity, emitter->get(), buffer);
    };
    return entities.for_each_active_damage(std::ref(visit));
}

bool DamageManager::DamageCooldowns::begin(EntityHandle target, EntityHandle causing,
                                           DamageSource const& source) {
    auto timeout = source.damageRepeatTimeout.value_or(1.0f);
    if (!source.damageRepeatGroup) {
        auto [it, inserted] = pairs.try_emplace(DamagePair{target, causing});
        if (inserted)
            it->second = schedule(timeout);
        return inserted;
    }

    // Zero is absent; a recycled slot need not have seen an expiry pass yet.
    if (target.slot >= bySlot.size())
        bySlot.resize(std::size_t(target.slot) + 1);
    auto& index = bySlot[target.slot];
    if (!index) {
        groups.emplace_back();
        index = static_cast<std::uint32_t>(groups.size());
    }
    auto& history = groups[index - 1];
    if (history.target != target) {
        history.target = target;
        history.events.clear();
    }
    auto const& group = *source.damageRepeatGroup;
    if (std::ranges::find(history.events, group, &GroupCooldown::name) != history.events.end())
        return false;
    history.events.emplace_back(group, schedule(timeout));
    return true;
}

std::expected<void, StarException> DamageManager::update_entity_(EntityHandle causing,
                                                                 Entity& causingEntity,
                                                                 Emitter emitter,
                                                                 QueryBuffer& buffer) {
    auto& world = world_.get();
    auto const causingId = causing.id;
    // Server-master projectiles can outlive the launching character. Use the
    // emitter's admission through both the query and the hit callbacks, never
    // the untrusted or recycled sourceEntityId from a damage source.
    std::optional<OperationScope> operation;
    if (connectionId_ == SERVER_CONNECTION_ID &&
        causingEntity.operation_origin().connection() != SERVER_CONNECTION_ID)
        operation.emplace(causingEntity);
    // Keep the entire source snapshot alive through hit callbacks. A nested
    // damage pass owns a separate QueryBuffer, including its projectile list.
    List<DamageSource> owned;
    auto collect = [&]() -> std::expected<std::span<DamageSource>, StarException> {
        account(&CombatWork::emitters);
        if (emitter.projectile) {
            if (auto emitted =
                    emitter.projectile->get().append_damage_sources_(buffer.projectileSources);
                !emitted)
                return std::unexpected(std::move(emitted.error()));
            return buffer.projectileSources;
        }
        auto emitted = causingEntity.damage_sources();
        if (!emitted)
            return std::unexpected(std::move(emitted.error()));
        owned = std::move(*emitted);
        return owned;
    };
    auto sources = emitter.state.get().emitter
                       ? damage_callback(causingEntity, "damageSources", collect)
                       : std::expected<std::span<DamageSource>, StarException>{};
    auto release = make_scope_exit([&] { buffer.projectileSources.clear(); });
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    for (auto& source : *sources) {
        if (!entities_.get().contains(causing))
            return {};
        account(&CombatWork::sources);
        if (source.trackSourceEntity)
            source.translate(causingEntity.position());

        if (auto& logger = world.services().spatialLogger; logger.observed()) {
            if (auto poly = std::get_if<PolyF>(&source.damageArea))
                logger.log_poly("world", *poly, Color::PALETTE_ORANGE.to_rgba());
            else if (auto line = std::get_if<Line2F>(&source.damageArea))
                logger.log_line("world", *line, Color::PALETTE_ORANGE.to_rgba());
        }

        EntityTraceScope cause(causingEntity, "damageSource", damage_type_name(source.damageType));
        auto attacker = attacker_trace(causingId, source.sourceEntityId);
        {
            // End this borrow before moving the kind into the first request.
            EntityTraceScope kind("damageSourceKind", source.damageSourceKind.utf8());
            if (auto queried = query_hit_(source, causingId, buffer); !queried)
                return std::unexpected(
                    with_entity_context(std::move(queried.error()), causingEntity, "queryHit"));
        }
        if (auto result = buffer.inbox.dispatch(*this, causing, causingEntity, source,
                                                buffer.active().candidates);
            !result)
            return result;
    }

    if (!emitter.state.get().selfNotifications || !entities_.get().contains(causing))
        return {};
    auto notifications = damage_callback(causingEntity, "selfDamageNotifications",
                                         [&] { return causingEntity.self_damage_notifications(); });
    if (!notifications)
        return std::unexpected(std::move(notifications.error()));
    for (auto& notification : *notifications) {
        auto result = add_damage_notification_(causingId, std::move(notification));
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

DamageManager::Impact::Impact(DamageSource& source)
    : knockback(source.prepare_knockback()),
      request{HitType::Hit,
              source.damageType,
              source.damage,
              {},
              source.sourceEntityId,
              std::move(source.damageSourceKind),
              std::move(source.statusEffects)} {
    if (auto fixed = std::get_if<Vec2F>(&knockback))
        request.knockbackMomentum = *fixed;
}

void DamageManager::Impact::aim(HitType type, WorldGeometry const& geometry, Entity const& target) {
    request.hitType = type;
    if (auto radial = std::get_if<DamageSource::RadialKnockback>(&knockback))
        request.knockbackMomentum = radial->momentum(geometry, target.position());
}

std::expected<void, StarException>
DamageManager::DamageInbox::dispatch(DamageManager& manager, EntityHandle causing, Entity& owner,
                                     DamageSource& source,
                                     std::span<Candidate const> candidates) const {
    auto const& entities = manager.entities_.get();
    if (hits.empty())
        return {};
    std::optional<Impact> impact;
    auto remaining = hits.size();
    for (auto const& hit : hits) {
        --remaining;
        if (!entities.contains(causing))
            return {};
        auto const& candidate = candidates[hit.index];
        auto& target = candidate.target.get();
        if (!entities.contains(candidate.handle) || !manager.is_authoritative_(owner, target))
            continue;
        if (!manager.cooldowns_.begin(candidate.handle, causing, source)) {
            account(&CombatWork::cooldowns);
            continue;
        }
        account(&CombatWork::admitted);
        if (!impact)
            impact.emplace(source);
        impact->aim(hit.hitType, manager.world_.get().geometry(), target);
        if (auto result = manager.dispatch_hit_(owner, candidate, impact->request, remaining == 0);
            !result)
            return result;
    }
    return {};
}

std::expected<void, StarException>
DamageManager::push_remote_hit_request(RemoteHitRequest const& request) {
    auto const& damage = request.damageRequest;
    EntityTraceScope cause(request.causingEntityId, "remoteHit",
                           damage_type_name(damage.damageType));
    auto attacker = attacker_trace(request.causingEntityId, damage.sourceEntityId);
    EntityTraceScope target(request.targetEntityId, "target", hit_type_name(damage.hitType));
    if (request.destination_connection() != connectionId_) {
        EntityTraceScope kind("damageSourceKind", damage.damageSourceKind.utf8());
        return std::unexpected(
            with_entity_trace(StarException("RemoteHitRequest routed to wrong DamageManager")));
    }
    if (auto entity = world_.get().entity(request.causingEntityId)) {
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed(entity->is_master());
        return damage_callback(
            *entity, "hitOther", [&] { return entity->hit_other(request.targetEntityId, damage); },
            damage.damageSourceKind.utf8());
    }
    return {};
}

std::expected<void, StarException>
DamageManager::push_remote_damage_request(RemoteDamageRequest const& request) {
    auto const& damage = request.damageRequest;
    EntityTraceScope cause(request.causingEntityId, "remoteDamage",
                           damage_type_name(damage.damageType));
    auto attacker = attacker_trace(request.causingEntityId, damage.sourceEntityId);
    EntityTraceScope target(request.targetEntityId, "target", hit_type_name(damage.hitType));
    if (request.destination_connection() != connectionId_) {
        EntityTraceScope kind("damageSourceKind", damage.damageSourceKind.utf8());
        return std::unexpected(
            with_entity_trace(StarException("RemoteDamageRequest routed to wrong DamageManager")));
    }
    if (auto entity = world_.get().entity(request.targetEntityId))
        return apply_damage_(*entity, damage);
    return {};
}

std::expected<void, StarException> DamageManager::apply_damage_(Entity& targetEntity,
                                                                DamageRequest const& request) {
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed(targetEntity.is_master());
    EntityTraceScope apply(targetEntity, "applyDamage", request.damageSourceKind.utf8());
    account(&CombatWork::applied);
    auto notifications = targetEntity.apply_damage(request);
    if (!notifications)
        return std::unexpected(
            with_entity_context(std::move(notifications.error()), targetEntity, "applyDamage"));
    for (auto& notification : *notifications) {
        auto result = add_damage_notification_(request.sourceEntityId, std::move(notification));
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException>
DamageManager::notify_source_(EntityId sourceId, DamageNotification const& notification) {
    if (sourceId != notification.targetEntityId) {
        if (auto source = world_.get().entity(sourceId); source && source->is_master()) {
            auto attacker = attacker_trace(sourceId, notification.sourceEntityId);
            EntityTraceScope target(notification.targetEntityId, "damageNotification",
                                    notification.damageSourceKind.utf8());
            return damage_callback(
                *source, "damagedOther", [&] { return source->damaged_other(notification); },
                hit_type_name(notification.hitType));
        }
    }
    return {};
}

std::expected<void, StarException>
DamageManager::push_remote_damage_notification(RemoteDamageNotification const& notification) {
    auto result = notify_source_(notification.sourceEntityId, notification.damageNotification);
    if (!result)
        return result;
    if (presentation_ == Presentation::Local)
        pendingNotifications_.push_back(notification.damageNotification);
    return {};
}

List<RemoteHitRequest> DamageManager::pull_remote_hit_requests() {
    return std::exchange(pendingRemoteHitRequests_, {});
}

List<RemoteDamageRequest> DamageManager::pull_remote_damage_requests() {
    return std::exchange(pendingRemoteDamageRequests_, {});
}

List<RemoteDamageNotification> DamageManager::pull_remote_damage_notifications() {
    return std::exchange(pendingRemoteNotifications_, {});
}

bool DamageManager::has_pending_notifications() const {
    return !pendingNotifications_.empty();
}

List<DamageNotification> DamageManager::pull_pending_notifications() {
    return std::exchange(pendingNotifications_, {});
}

std::expected<void, StarException> DamageManager::select_line_(StaticList<Line2F, 2> const& lines,
                                                               QueryBuffer& buffer,
                                                               SimulationBatches const& batches,
                                                               std::size_t grain) const {
    auto const& entities = entities_.get();
    auto const& candidates = buffer.lines.candidates;
    auto const count = candidates.size();
    auto& intersections = buffer.intersections;
    intersections.clear();

    // Read and validate every live box, including the causing entity's, in
    // traversal order before any query_hit callback. Only stage work for a join.
    auto visit = [&](auto&& accept) -> std::expected<void, StarException> {
        for (std::uint32_t index = 0; index < count; ++index) {
            auto const& candidate = candidates[index];
            if (!entities.contains(candidate.handle))
                continue;
            auto& target = candidate.target.get();
            auto boxes =
                entities.closed_query_bounds(target.meta_bound_box().translated(target.position()));
            if (!boxes)
                return std::unexpected(
                    with_entity_context(std::move(boxes.error()), target, "queryHitBounds"));
            accept(index, std::move(*boxes));
        }
        return {};
    };
    // Co-located entities often share the exact same broad-phase box.
    // Reuse only the pure intersection, never a getter or query callback.
    // Keep the scalar edge rules for degenerate and seam-split geometry.
    struct LineBatch {
        using Bits = std::array<std::uint32_t, 4>;
        std::optional<Bits> previous;
        bool hit = false;

        bool test(StaticList<Line2F, 2> const& segments, StaticList<RectF, 2> const& boxes) {
            if (boxes.size() != 1)
                return EntityMap::line_hits_bounds(segments, boxes);
            auto key = std::bit_cast<Bits>(boxes.front());
            if (previous != key) {
                previous = key;
                hit = EntityMap::line_hits_bounds(segments, boxes);
            }
            return hit;
        }
    };
    if (!batches.parallel(count, grain)) {
        LineBatch batch;
        return visit([&](std::uint32_t index, auto const& boxes) {
            if (batch.test(lines, boxes))
                intersections.emplace_back(index);
        });
    }

    auto& tests = buffer.tests;
    tests.reserve(count);
    auto staged = visit(
        [&](std::uint32_t index, auto&& boxes) { tests.emplace_back(std::move(boxes), index); });
    if (!staged)
        return staged;
    auto result = select_batch<LineBatch>(
        batches, grain, tests, buffer.hitWords,
        [&](LineBatch& batch, HitShape const& row) { return batch.test(lines, row.boxes); },
        [&](std::uint32_t index) { intersections.emplace_back(index); });
    tests.clear();
    return result;
}

std::expected<void, StarException> DamageManager::prepare_shapes_(DamageSource const& source,
                                                                  QueryBuffer& buffer) const {
    auto& world = world_.get();
    auto const& entities = entities_.get();
    // Line validation must see even non-receivers. Never reuse a filtered
    // polygon snapshot for a line with the same enclosing rectangle.
    bool const polygon = std::holds_alternative<PolyF>(source.damageArea);
    buffer.receiversOnly = polygon;
    auto& batch = buffer.active();
    auto collect = [&](RectF const& bounds) -> std::expected<void, StarException> {
        if (batch.bounds == bounds) {
            auto current = entities.spatial_revision();
            if (batch.revision == current)
                return {};
            // Only repeated windows pay for tracking. Stamps use the same
            // clock as the global revision, but cannot certify older edits.
            // Reuse membership only: line bounds and hit callbacks stay live.
            if (!bounds.is_null()) {
                auto local = entities.region_revision(bounds);
                if (!local)
                    return std::unexpected(std::move(local.error()));
                if (batch.revision >= entities.trackingSince_ && *local <= batch.revision) {
                    batch.revision = current;
                    return {};
                }
            }
        }
        batch.reset();
        auto result = entities.for_each_live_in(
            bounds,
            [&](EntityHandle handle, auto const& target) -> std::expected<void, StarException> {
                batch.candidates.emplace_back(std::ref(*target), handle);
                return {};
            },
            polygon ? EntityMap::Capability::DamageReceiver : EntityMap::Capability::Any);
        if (!result)
            return result;
        batch.bounds = bounds;
        batch.revision = entities.spatial_revision();
        return {};
    };
    if (polygon) {
        if (auto result = collect(std::get<PolyF>(source.damageArea).bounding_box()); !result)
            return result;
    } else if (std::holds_alternative<Line2F>(source.damageArea)) {
        auto const& line = std::get<Line2F>(source.damageArea);
        auto lines = entities.split_query_line(line.min(), line.max());
        if (!lines)
            return std::unexpected(std::move(lines.error()));
        if (auto result = collect(RectF::bound_box_of(line.min(), line.max())); !result)
            return result;
        // Staging live boxes costs more than the join alone. Require four
        // grains before staging, but keep each lane small on dense queries.
        constexpr std::size_t LINE_GRAIN = 1024;
        auto batches = batch.candidates.size() >= 4 * LINE_GRAIN
                           ? SimulationBatches(world.services().execution)
                           : SimulationBatches{};
        return select_line_(*lines, buffer, batches, LINE_GRAIN);
    }
    return {};
}

std::expected<void, StarException> DamageManager::query_hit_(DamageSource const& source,
                                                             EntityId causingId,
                                                             QueryBuffer& buffer) const {
    buffer.inbox.hits.clear();
    if (std::holds_alternative<std::monostate>(source.damageArea))
        return {};
    if (auto result = prepare_shapes_(source, buffer); !result)
        return result;
    auto& world = world_.get();
    auto const& entities = entities_.get();
    // Keep the immutable filter inputs local. Only callbacks need the full
    // source with repeat group, kind and status payload.
    bool const polygon = buffer.receiversOnly;
    auto const team = source.team;
    auto const sourceId = source.sourceEntityId;
    bool const rayCheck = source.rayCheck;
    std::optional<WorldGeometry::PolygonBatch> shapes;
    constexpr std::size_t BODY_GRAIN = 64;
    SimulationBatches batches;
    auto& bodies = buffer.bodies;
    auto intersects = [&](PolyF& scratch, BodyTest const& row) {
        row.pose.transform(scratch);
        return shapes->intersects(scratch);
    };
    auto accept = [&](std::uint32_t index) { buffer.inbox.hits.emplace_back(index, HitType::Hit); };
    auto flush = [&]() -> std::expected<void, StarException> {
        // Ineligible targets and callback barriers can leave a short run even
        // inside a dense window. Keep it local and reuse the scalar polygon.
        std::expected<void, StarException> result;
        if (batches.parallel(bodies.size(), BODY_GRAIN)) {
            result = select_batch<PolyF>(batches, BODY_GRAIN, bodies, buffer.hitWords, intersects,
                                         accept);
        } else {
            for (auto const& row : bodies)
                if (intersects(buffer.bodyScratch, row))
                    accept(row.index);
        }
        bodies.clear();
        return result;
    };

    // The outer traversal pins storage, not membership. Even re-registering the
    // same object with the same ID invalidates an earlier candidate.
    auto query =
        [&](Candidate const& candidate) -> std::expected<std::optional<HitType>, StarException> {
        auto& target = candidate.target.get();
        if (rayCheck) {
            if (polygon) {
                if (auto origin = world.entity(sourceId)) {
                    auto overlap = world.geometry().rect_overlap(target.meta_bound_box().translated(
                                                                     target.position()),
                                                                 *buffer.polygons.bounds);
                    if (!overlap.is_empty()) {
                        auto collision =
                            world.line_tile_collision(overlap.center(), origin->position());
                        if (!collision)
                            return std::unexpected(std::move(collision.error()));
                        if (*collision)
                            return {};
                    }
                }
            } else {
                auto const& line = std::get<Line2F>(source.damageArea);
                auto hitPoly =
                    damage_callback(target, "hitPoly", [&] { return target.hit_poly(); });
                if (!hitPoly)
                    return std::unexpected(std::move(hitPoly.error()));
                if (!entities_.get().contains(candidate.handle))
                    return {};
                if (*hitPoly) {
                    auto intersection = world.geometry().line_intersects_poly_at(line, **hitPoly);
                    if (!intersection)
                        return std::unexpected(std::move(intersection.error()));
                    if (*intersection) {
                        auto collision = world.line_tile_collision(line.min(), **intersection);
                        if (!collision)
                            return std::unexpected(std::move(collision.error()));
                        if (*collision)
                            return {};
                    }
                }
            }
        }
        return target.query_hit(source);
    };
    // A prior query can change the next target's team, hit shape or registration.
    // Do not precompute any of these or dispatch a hit until all queries succeed.
    auto const& candidates = buffer.active().candidates;
    auto const count = polygon ? candidates.size() : buffer.intersections.size();
    account(&CombatWork::candidates, count);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto index = polygon ? i : buffer.intersections[i];
        auto const& candidate = candidates[index];
        auto& target = candidate.target.get();
        if (candidate.handle.id == causingId)
            continue;
        // The traversal pins the owner, including its live team. Reject allies
        // before probing the sparse pool; get still validates the generation.
        if (!team.can_damage(target.damage_state().team, candidate.handle.id == sourceId))
            continue;
        auto binding = entities.registry().get<Receiver>(candidate.handle);
        if (!binding)
            continue;
        auto receiver = binding->get();
        bool const nativeBody = polygon && !rayCheck && receiver.monster;
        // Finish the current borrow before a permission check or virtual query
        // can re-enter, move a later body, change teams or replace a receiver.
        if ((!nativeBody || receiver.tile) && !bodies.empty())
            if (auto result = flush(); !result)
                return result;
        if (connectionId_ == SERVER_CONNECTION_ID && receiver.tile &&
            !world.has_world_permission(WorldPermissionType::Build))
            continue;
        account(&CombatWork::eligible);
        if (nativeBody) {
            auto& monster = receiver.monster->get();
            if (!monster.can_receive_hit())
                continue;
            if (!shapes) {
                shapes.emplace(world.geometry(), std::get<PolyF>(source.damageArea));
                account(&CombatWork::batches);
                if (count - i >= 2 * BODY_GRAIN)
                    batches = SimulationBatches(world.services().execution);
            }
            account(&CombatWork::bodies);
            if (batches.parallel(count, BODY_GRAIN)) {
                bodies.emplace_back(monster.prepare_damage_body(), index);
            } else if (intersects(buffer.bodyScratch, {monster.prepare_damage_body(), index})) {
                accept(index);
            }
        } else {
            account(&CombatWork::queries);
            auto hit = damage_callback(target, "queryHit", [&] { return query(candidate); });
            if (!hit)
                return std::unexpected(std::move(hit.error()));
            if (*hit)
                buffer.inbox.hits.emplace_back(index, **hit);
        }
    }
    if (!bodies.empty())
        if (auto result = flush(); !result)
            return result;
    account(&CombatWork::hits, buffer.inbox.hits.size());
    return {};
}

bool DamageManager::is_authoritative_(Entity const& causingEntity,
                                      Entity const& targetEntity) const {
    // Damage manager is authoritative if either one of the entities is
    // masterOnly, OR the manager is server-side and both entities are
    // server-side master entities, OR the damage manager is server-side and both
    // entities are different clients, OR if the manager is client-side and the
    // source is client-side master and the target is server-side master, OR if
    // the manager is client-side and the target is client-side master.
    //
    // This means that PvE and EvP are both decided on the player doing the
    // hitting or getting hit, and PvP is decided on the server, except for
    // master-only entities whose interactions are always decided on the machine
    // they are residing on.

    if (causingEntity.master_only() || targetEntity.master_only())
        return true;
    auto causingOwner = connection_for_entity(causingEntity.entity_id());
    auto targetOwner = connection_for_entity(targetEntity.entity_id());
    if (!causingOwner || !targetOwner)
        return false;
    if (*causingOwner == SERVER_CONNECTION_ID && *targetOwner == SERVER_CONNECTION_ID)
        return connectionId_ == SERVER_CONNECTION_ID;
    else if (*causingOwner != SERVER_CONNECTION_ID && *targetOwner != SERVER_CONNECTION_ID &&
             *causingOwner != *targetOwner)
        return connectionId_ == SERVER_CONNECTION_ID;
    else if (*targetOwner == SERVER_CONNECTION_ID)
        return *causingOwner == connectionId_;
    else
        return *targetOwner == connectionId_;
}

std::expected<void, StarException> DamageManager::dispatch_hit_(Entity& causingEntity,
                                                                Candidate const& hit,
                                                                DamageRequest& request,
                                                                bool lastHit) {
    auto& targetEntity = hit.target.get();
    auto causingId = causingEntity.entity_id();
    auto targetId = hit.handle.id;
    EntityTraceScope target(targetId, "target", hit_type_name(request.hitType));
    auto hitOwner = connection_for_entity(causingId);
    if (!hitOwner) {
        EntityTraceScope kind("damageSourceKind", request.damageSourceKind.utf8());
        return std::unexpected(
            with_entity_context(StarException("Cannot route hit from an unowned entity"),
                                causingEntity, "hitOther"));
    }

    bool const hitOnly = request.damageType == NoDamage;
    if (*hitOwner == connectionId_) {
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed(causingEntity.is_master());
        auto result = damage_callback(
            causingEntity, "hitOther", [&] { return causingEntity.hit_other(targetId, request); },
            request.damageSourceKind.utf8());
        if (!result)
            return result;
        if (!hitOnly && !entities_.get().contains(hit.handle))
            return {};
    } else if (hitOnly && lastHit) {
        pendingRemoteHitRequests_.emplace_back(causingId, targetId, std::move(request));
    } else {
        pendingRemoteHitRequests_.emplace_back(causingId, targetId, request);
    }

    if (hitOnly)
        return {};
    auto damageOwner = connection_for_entity(targetId);
    if (!damageOwner) {
        EntityTraceScope kind("damageSourceKind", request.damageSourceKind.utf8());
        return std::unexpected(
            with_entity_context(StarException("Cannot route damage to an unowned entity"),
                                targetEntity, "applyDamage"));
    }
    if (*damageOwner == connectionId_)
        return apply_damage_(targetEntity, request);
    if (lastHit)
        pendingRemoteDamageRequests_.emplace_back(causingId, targetId, std::move(request));
    else
        pendingRemoteDamageRequests_.emplace_back(causingId, targetId, request);
    return {};
}

std::expected<void, StarException>
DamageManager::add_damage_notification_(EntityId sourceId, DamageNotification notification) {
    auto result = notify_source_(sourceId, notification);
    if (!result)
        return result;
    if (presentation_ == Presentation::Local)
        pendingNotifications_.push_back(notification);
    account(&CombatWork::notifications);
    pendingRemoteNotifications_.emplace_back(sourceId, std::move(notification));
    return {};
}

}  // namespace Star
