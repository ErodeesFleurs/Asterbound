import std;
import star.format;
import star.json;
import star.string;
import star.id_map;
import star.map;
import star.set;
import star.spatial_hash_2d;
import star.casting;
import star.bi_map;
import star.data_stream;
import star.game_types;
import star.poly;
import star.rect;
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
import star.simulation_batches;

import star.line;
import star.algorithm;
namespace Star {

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

DamageManager::DamageManager(World& world, EntityMap const& entities, ConnectionId connectionId)
    : world_(world),
      entities_(entities),
      connectionId_(connectionId) {}

std::expected<void, StarException> DamageManager::update(float dt) {
    auto const& entities = entities_.get();
    for (auto it = recentEntityDamages_.begin(); it != recentEntityDamages_.end();) {
        it->second -= dt;
        if (it->second <= 0.0f || !entities.contains(it->first.target) ||
            !entities.contains(it->first.causing))
            it = recentEntityDamages_.erase(it);
        else
            ++it;
    }
    for (auto bucket = recentGroupDamages_.begin(); bucket != recentGroupDamages_.end();) {
        if (!entities.contains(bucket->second.target)) {
            bucket = recentGroupDamages_.erase(bucket);
            continue;
        }
        auto& events = bucket->second.events;
        auto kept = events.begin();
        for (auto it = events.begin(); it != events.end(); ++it) {
            it->timeout -= dt;
            if (it->timeout <= 0.0f)
                continue;
            if (kept != it)
                *kept = std::move(*it);
            ++kept;
        }
        events.erase(kept, events.end());
        if (events.empty())
            bucket = recentGroupDamages_.erase(bucket);
        else
            ++bucket;
    }

    // Detach even the spill buffers: a nested damage pass must not invalidate
    // the outer query or its ordered hit list. Retain capacity, never borrows.
    auto buffer = std::move(queryBuffer_);
    auto recycle = make_scope_exit([&] {
        buffer.bounds.reset();
        buffer.candidates.clear();
        buffer.hits.clear();
        buffer.intersections.clear();
        buffer.tests.clear();
        queryBuffer_ = std::move(buffer);
    });
    return entities.for_each_live([&](EntityHandle handle, auto const& entity) {
        return update_entity_(handle, *entity, buffer);
    });
}

bool DamageManager::begin_cooldown_(EntityHandle target, EntityHandle causing,
                                    DamageSource const& source) {
    auto timeout = source.damageRepeatTimeout.value_or(1.0f);
    if (!source.damageRepeatGroup)
        return recentEntityDamages_.try_emplace(DamagePair{target, causing}, timeout).second;

    auto& history = recentGroupDamages_[target.id];
    if (history.target != target) {
        history.target = target;
        history.events.clear();
    }
    auto const& group = *source.damageRepeatGroup;
    if (std::ranges::find(history.events, group, &GroupCooldown::name) != history.events.end())
        return false;
    history.events.emplace_back(group, timeout);
    return true;
}

std::expected<void, StarException>
DamageManager::update_entity_(EntityHandle causing, Entity& causingEntity, QueryBuffer& buffer) {
    auto& world = world_.get();
    auto const causingId = causing.id;
    auto sources = causingEntity.damage_sources();
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    for (auto& source : *sources) {
        if (!entities_.get().contains(causing))
            return {};
        if (source.trackSourceEntity)
            source.translate(causingEntity.position());

        if (std::holds_alternative<PolyF>(source.damageArea))
            world.services().spatialLogger.log_poly("world", std::get<PolyF>(source.damageArea),
                                                    Color::PALETTE_ORANGE.to_rgba());
        else if (std::holds_alternative<Line2F>(source.damageArea))
            world.services().spatialLogger.log_line("world", std::get<Line2F>(source.damageArea),
                                                    Color::PALETTE_ORANGE.to_rgba());

        if (auto queried = query_hit_(source, causingId, buffer); !queried)
            return queried;
        // Query callbacks have finished. The source's payload can now be reused
        // for every target; only queued requests need their own copy.
        std::optional<DamageRequest> request;
        auto remaining = buffer.hits.size();
        for (auto const& hit : buffer.hits) {
            --remaining;
            if (!entities_.get().contains(causing))
                return {};
            auto const& candidate = buffer.candidates[hit.index];
            if (!entities_.get().contains(candidate.handle) ||
                !is_authoritative_(causingEntity, candidate.target.get()) ||
                !begin_cooldown_(candidate.handle, causing, source))
                continue;

            auto momentum =
                source.knockback_momentum(world.geometry(), candidate.target.get().position());
            if (!request)
                request.emplace(hit.hitType, source.damageType, source.damage, momentum,
                                source.sourceEntityId, std::move(source.damageSourceKind),
                                std::move(source.statusEffects));
            else {
                request->hitType = hit.hitType;
                request->knockbackMomentum = momentum;
            }
            auto result = dispatch_hit_(causingEntity, candidate, *request, remaining == 0);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }

    if (!entities_.get().contains(causing))
        return {};
    auto notifications = causingEntity.self_damage_notifications();
    if (!notifications)
        return std::unexpected(std::move(notifications.error()));
    for (auto& notification : *notifications) {
        auto result = add_damage_notification_(causingId, std::move(notification));
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException>
DamageManager::push_remote_hit_request(RemoteHitRequest const& request) {
    if (request.destination_connection() != connectionId_)
        return std::unexpected(StarException("RemoteHitRequest routed to wrong DamageManager"));
    if (auto entity = world_.get().entity(request.causingEntityId)) {
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed(entity->is_master());
        return entity->hit_other(request.targetEntityId, request.damageRequest);
    }
    return {};
}

std::expected<void, StarException>
DamageManager::push_remote_damage_request(RemoteDamageRequest const& request) {
    if (request.destination_connection() != connectionId_)
        return std::unexpected(StarException("RemoteDamageRequest routed to wrong DamageManager"));
    if (auto entity = world_.get().entity(request.targetEntityId))
        return apply_damage_(*entity, request.damageRequest);
    return {};
}

std::expected<void, StarException> DamageManager::apply_damage_(Entity& targetEntity,
                                                                DamageRequest const& request) {
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed(targetEntity.is_master());
    auto notifications = targetEntity.apply_damage(request);
    if (!notifications)
        return std::unexpected(std::move(notifications.error()));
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
        if (auto source = world_.get().entity(sourceId); source && source->is_master())
            return source->damaged_other(notification);
    }
    return {};
}

std::expected<void, StarException>
DamageManager::push_remote_damage_notification(RemoteDamageNotification const& notification) {
    auto result = notify_source_(notification.sourceEntityId, notification.damageNotification);
    if (!result)
        return result;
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
    auto const count = buffer.candidates.size();
    auto& intersections = buffer.intersections;
    intersections.clear();

    // Read and validate every live box, including the causing entity's, in
    // traversal order before any query_hit callback. Only stage work for a join.
    auto visit = [&](auto&& accept) -> std::expected<void, StarException> {
        for (std::uint32_t index = 0; index < count; ++index) {
            auto const& candidate = buffer.candidates[index];
            if (!entities.contains(candidate.handle))
                continue;
            auto& target = candidate.target.get();
            auto boxes =
                entities.closed_query_bounds(target.meta_bound_box().translated(target.position()));
            if (!boxes)
                return std::unexpected(std::move(boxes.error()));
            accept(index, std::move(*boxes));
        }
        return {};
    };
    if (!batches.parallel(count, grain)) {
        return visit([&](std::uint32_t index, auto const& boxes) {
            if (EntityMap::line_hits_bounds(lines, boxes))
                intersections.emplace_back(index);
        });
    }

    auto& tests = buffer.tests;
    tests.reserve(count);
    auto staged = visit([&](std::uint32_t index, auto&& boxes) {
        tests.emplace_back(std::move(boxes), index, false);
    });
    if (!staged)
        return staged;
    auto ran = batches.run(tests.size(), grain,
                           [&](std::size_t first, std::size_t last,
                               std::size_t) -> std::expected<void, StarException> {
                               for (auto i = first; i < last; ++i)
                                   tests[i].intersects =
                                       EntityMap::line_hits_bounds(lines, tests[i].boxes);
                               return {};
                           });
    if (!ran)
        return ran;
    for (auto const& test : tests)
        if (test.intersects)
            intersections.emplace_back(test.index);
    tests.clear();
    return {};
}

std::expected<void, StarException> DamageManager::query_hit_(DamageSource const& source,
                                                             EntityId causingId,
                                                             QueryBuffer& buffer) const {
    auto& world = world_.get();
    auto const& entities = entities_.get();
    buffer.hits.clear();
    auto collect = [&](RectF const& bounds) -> std::expected<void, StarException> {
        if (buffer.bounds == bounds && buffer.revision == entities.spatial_revision())
            return {};
        buffer.candidates.clear();
        auto result =
            entities.for_each_live_in(bounds,
                                      [&](EntityHandle handle, auto const& target)
                                          -> std::expected<void, StarException> {
                                          buffer.candidates.emplace_back(std::ref(*target), handle);
                                          return {};
                                      });
        if (!result)
            return result;
        buffer.bounds = bounds;
        buffer.revision = entities.spatial_revision();
        return {};
    };
    bool const polygon = std::holds_alternative<PolyF>(source.damageArea);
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
        auto batches = buffer.candidates.size() >= 4 * LINE_GRAIN
                           ? SimulationBatches(world.services().execution)
                           : SimulationBatches{};
        if (auto result = select_line_(*lines, buffer, batches, LINE_GRAIN); !result)
            return result;
    } else {
        return {};
    }

    // The outer traversal pins storage, not membership. Even re-registering the
    // same object with the same ID invalidates an earlier candidate.
    auto query =
        [&](Candidate const& candidate) -> std::expected<std::optional<HitType>, StarException> {
        auto& target = candidate.target.get();
        if (!entities_.get().contains(candidate.handle) ||
            !source.team.can_damage(target.get_team(),
                                    candidate.handle.id == source.sourceEntityId))
            return {};
        if (source.rayCheck) {
            if (polygon) {
                if (auto origin = world.entity(source.sourceEntityId)) {
                    auto overlap = world.geometry().rect_overlap(target.meta_bound_box().translated(
                                                                     target.position()),
                                                                 *buffer.bounds);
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
                auto hitPoly = target.hit_poly();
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
    auto const count = polygon ? buffer.candidates.size() : buffer.intersections.size();
    for (std::uint32_t i = 0; i < count; ++i) {
        auto index = polygon ? i : buffer.intersections[i];
        auto const& candidate = buffer.candidates[index];
        if (candidate.handle.id == causingId)
            continue;
        auto hit = query(candidate);
        if (!hit)
            return std::unexpected(std::move(hit.error()));
        if (*hit)
            buffer.hits.emplace_back(index, **hit);
    }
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
    auto hitOwner = connection_for_entity(causingId);
    if (!hitOwner)
        return std::unexpected(StarException("Cannot route hit from an unowned entity"));

    bool const hitOnly = request.damageType == NoDamage;
    if (*hitOwner == connectionId_) {
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed(causingEntity.is_master());
        auto result = causingEntity.hit_other(targetId, request);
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
    if (!damageOwner)
        return std::unexpected(StarException("Cannot route damage to an unowned entity"));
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
    pendingNotifications_.push_back(notification);
    pendingRemoteNotifications_.emplace_back(sourceId, std::move(notification));
    return {};
}

}  // namespace Star
