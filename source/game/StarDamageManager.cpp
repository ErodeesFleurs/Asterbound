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

namespace {
bool still_in_world(Entity const& entity, EntityId id, World const& world) {
    if (entity.entity_id() != id)
        return false;
    auto binding = entity.maybe_world();
    return binding && std::addressof(binding->get()) == std::addressof(world);
}
}  // namespace

DamageManager::DamageManager(World& world, ConnectionId connectionId)
    : world_(world),
      connectionId_(connectionId) {}

std::expected<void, StarException> DamageManager::update(float dt) {
    auto& world = world_.get();
    for (auto bucket = recentEntityDamages_.begin(); bucket != recentEntityDamages_.end();) {
        auto& events = bucket->second;
        auto kept = events.begin();
        for (auto it = events.begin(); it != events.end(); ++it) {
            it->timeout -= dt;
            if (it->timeout <= 0.0f || (std::holds_alternative<EntityId>(it->timeoutGroup) &&
                                        !world.entity(std::get<EntityId>(it->timeoutGroup))))
                continue;
            if (kept != it)
                *kept = std::move(*it);
            ++kept;
        }
        events.erase(kept, events.end());
        if (events.empty())
            bucket = recentEntityDamages_.erase(bucket);
        else
            ++bucket;
    }

    for (auto id : world.entity_ids()) {
        if (auto entity = world.entity(id)) {
            auto result = update_entity_(*entity);
            if (!result)
                return result;
        }
    }
    return {};
}

std::expected<void, StarException> DamageManager::update_entity_(Entity& causingEntity) {
    auto& world = world_.get();
    auto const causingId = causingEntity.entity_id();
    auto sources = causingEntity.damage_sources();
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    for (auto& source : *sources) {
        if (!still_in_world(causingEntity, causingId, world))
            return {};
        if (source.trackSourceEntity)
            source.translate(causingEntity.position());

        if (std::holds_alternative<PolyF>(source.damageArea))
            world.services().spatialLogger.log_poly("world", std::get<PolyF>(source.damageArea),
                                                    Color::PALETTE_ORANGE.to_rgba());
        else if (std::holds_alternative<Line2F>(source.damageArea))
            world.services().spatialLogger.log_line("world", std::get<Line2F>(source.damageArea),
                                                    Color::PALETTE_ORANGE.to_rgba());

        auto hits = query_hit_(source, causingId);
        if (!hits)
            return std::unexpected(std::move(hits.error()));
        // Query callbacks have finished. The source's payload can now be reused
        // for every target; only queued requests need their own copy.
        std::optional<DamageRequest> request;
        auto remaining = hits->size();
        for (auto const& [target, targetId, hitType] : *hits) {
            --remaining;
            if (!still_in_world(causingEntity, causingId, world))
                return {};
            // An earlier hit callback may have removed a later target.
            if (!still_in_world(*target, targetId, world) ||
                !is_authoritative_(causingEntity, *target))
                continue;

            auto& events = recentEntityDamages_[targetId];
            if (std::ranges::any_of(events, [&](EntityDamageEvent const& event) {
                    if (source.damageRepeatGroup)
                        return std::holds_alternative<String>(event.timeoutGroup) &&
                               std::get<String>(event.timeoutGroup) == *source.damageRepeatGroup;
                    return std::holds_alternative<EntityId>(event.timeoutGroup) &&
                           std::get<EntityId>(event.timeoutGroup) == causingId;
                }))
                continue;
            float timeout = source.damageRepeatTimeout.value_or(1.0f);
            if (source.damageRepeatGroup)
                events.push_back({*source.damageRepeatGroup, timeout});
            else
                events.push_back({causingId, timeout});

            auto momentum = source.knockback_momentum(world.geometry(), target->position());
            if (!request)
                request.emplace(hitType, source.damageType, source.damage, momentum,
                                source.sourceEntityId, std::move(source.damageSourceKind),
                                std::move(source.statusEffects));
            else {
                request->hitType = hitType;
                request->knockbackMomentum = momentum;
            }
            auto result = dispatch_hit_(causingEntity, *target, *request, remaining == 0);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }

    if (!still_in_world(causingEntity, causingId, world))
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

std::expected<SmallList<DamageManager::PendingHit, 4>, StarException>
DamageManager::query_hit_(DamageSource const& source, EntityId causingId) const {
    SmallList<PendingHit, 4> hits;
    auto& world = world_.get();
    bool const polygon = std::holds_alternative<PolyF>(source.damageArea);
    RectF const bounds = polygon ? std::get<PolyF>(source.damageArea).bounding_box() : RectF();
    auto collect =
        [&](std::shared_ptr<Entity> const& target) -> std::expected<void, StarException> {
        if (target->entity_id() != causingId)
            hits.emplace_back(target, target->entity_id(), HitType::Hit);
        return {};
    };
    if (polygon) {
        auto result = world.for_each_entity(bounds, collect);
        if (!result)
            return std::unexpected(std::move(result.error()));
    } else if (std::holds_alternative<Line2F>(source.damageArea)) {
        auto const& line = std::get<Line2F>(source.damageArea);
        auto result = world.for_each_entity_line(line.min(), line.max(), collect);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }

    // Spatial iteration borrows its index entries. Run entity callbacks only
    // after it returns: one candidate can remove a later candidate, even if
    // another entity is immediately assigned the same ID.
    auto query =
        [&](PendingHit const& candidate) -> std::expected<std::optional<HitType>, StarException> {
        auto const& target = candidate.target;
        if (!still_in_world(*target, candidate.targetId, world) ||
            !source.team.can_damage(target->get_team(),
                                    candidate.targetId == source.sourceEntityId))
            return {};
        if (source.rayCheck) {
            if (polygon) {
                if (auto origin = world.entity(source.sourceEntityId)) {
                    auto overlap =
                        world.geometry().rect_overlap(target->meta_bound_box().translated(
                                                          target->position()),
                                                      bounds);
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
                auto hitPoly = target->hit_poly();
                if (!hitPoly)
                    return std::unexpected(std::move(hitPoly.error()));
                if (!still_in_world(*target, candidate.targetId, world))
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
        return target->query_hit(source);
    };
    auto kept = hits.begin();
    for (auto it = hits.begin(); it != hits.end(); ++it) {
        auto hit = query(*it);
        if (!hit)
            return std::unexpected(std::move(hit.error()));
        if (*hit) {
            it->hitType = **hit;
            if (kept != it)
                *kept = std::move(*it);
            ++kept;
        }
    }
    hits.erase(kept, hits.end());
    return hits;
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
                                                                Entity& targetEntity,
                                                                DamageRequest& request,
                                                                bool lastHit) {
    auto causingId = causingEntity.entity_id();
    auto targetId = targetEntity.entity_id();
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
        if (!hitOnly && !still_in_world(targetEntity, targetId, world_.get()))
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
