import std;
import star.performance;
import star.format;
import star.logging;
import star.json;
import star.string;
import star.list;
import star.vector;
import star.rect;
import star.bi_map;
import star.map;
import star.set;
import star.hash;
import star.casting;
import star.math_common;
import star.random;
import star.algorithm;
import star.string_view;
import star.byte_array;
import star.rpc_promise;
import star.uuid;
import star.net_compatibility;
import star.curve25519;

import star.root;
import star.content_runtime;
import star.game_types;
import star.world_geometry;
import star.world_tiles;
import star.tile_sector_array;
import star.material_types;
import star.material_database;
import star.liquid_types;
import star.collision_block;
import star.tile_damage;
import star.game_timers;
import star.entity;
import star.entity_map;
import star.simulation_boundary;
import star.entity_registry;
import star.world_parameters;
import star.world_template;
import star.world_structure;
import star.damage_manager;
import star.player;
import star.sky;
import star.weather;
import star.world;
import star.world_client_state;
import star.world_services;
import star.world_simulation;
import star.world_impl;
import star.damage_types;
import star.damage;
import star.net_packets;
import star.message_types;
import star.entity_message_promise_queue;
import star.interpolation_tracker;
import star.interaction_types;
import star.interactive_entity;
import star.tile_entity;
import star.container_entity;
import star.entity_factory;
import star.replica_isolation;
import star.projectile;
import star.networked_animator;
import star.world_layout;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.item_drop;
import star.tile_modification;
import star.wiring;
import star.world_client;

namespace Star {

namespace {
const String SECRET_BROADCAST_PUBLIC_KEY = "SecretBroadcastPublicKey";
constexpr std::string_view SECRET_BROADCAST_PREFIX("\0Broadcast\0", sizeof("\0Broadcast\0") - 1);
const String LEGACY_VOICE_PUBLIC_KEY(std::string("\0SE_VOICE_SIGNING_KEY",
                                                 sizeof("\0SE_VOICE_SIGNING_KEY") - 1));
constexpr std::string_view LEGACY_VOICE_PREFIX("data\0voice\0", sizeof("data\0voice\0") - 1);

}  // namespace

WorldClient::ClientReplication::ClientReplication(Root& root)
    : broadcastPublicKey(
          std::string(root.identity().public_key().begin(), root.identity().public_key().end())) {}

std::expected<void, StarException>
WorldClient::ClientReplication::configure(Root& root, Json const& config, bool localInterpolation) {
    auto settings = config.query(localInterpolation ? String("interpolationSettings.local")
                                                    : String("interpolationSettings.normal"));
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto tracker = InterpolationTracker::create(root, *settings);
    if (!tracker)
        return std::unexpected(std::move(tracker.error()));
    interpolation = std::move(*tracker);
    entityUpdateTimer_ = GameTimer(interpolation.entity_update_delta());
    return {};
}

void WorldClient::ClientReplication::reset_stream() {
    entityMessagePromises_.clear();

    interpolation = InterpolationTracker();

    masterVersions_.clear();
    publishedBirths_.invalidate();
    packets.clear();

    pingTime_.reset();
    itemRequestFence_.reset();
    requestSequence = acknowledgedItemRequests_ = 0;
    drainingItemRequests = false;
    pendingTileEdits.clear();
}

void WorldClient::ClientReplication::reset_focus() {
    if (clientState)
        clientState->reset_for_world_change();
    mainPlayerStatePending_ = false;
    requestedDrops.clear();
}

void WorldClient::ClientReplication::sync_player(EntityId id) {
    if (clientState->player_id() != id) {
        clientState->set_player(id);
        mainPlayerStatePending_ = true;
    }
}

bool WorldClient::ClientReplication::handoff_pending() const {
    return drainingItemRequests || acknowledgedItemRequests_ != requestSequence;
}

bool WorldClient::ClientReplication::prepare_handoff() {
    drainingItemRequests = true;
    if (acknowledgedItemRequests_ == requestSequence)
        return true;
    queue_ping_(std::nullopt);
    return false;
}

void WorldClient::ClientReplication::queue_ping_(std::optional<std::uint64_t> probeStep) {
    bool const legacy = clientState->net_compatibility_rules().is_legacy();
    bool const probe = probeStep && ((!legacy && *probeStep % 3 == 0) || !pingTime_);
    bool const fence = !itemRequestFence_ && acknowledgedItemRequests_ != requestSequence;
    // Legacy Pong has no token, so never have two legacy pings in flight.
    if ((!probe && !fence) || (legacy && pingTime_))
        return;
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto token = fence && !legacy ? nextItemFenceToken_-- : now.time_since_epoch().count();
    if (probe || legacy)
        pingTime_ = now;
    if (fence)
        itemRequestFence_ = ItemRequestFence{token, requestSequence, now, probe || legacy};
    packets.push_back(std::make_shared<PingPacket>(token));
}

void WorldClient::ClientReplication::receive_pong(std::int64_t timestamp) {
    bool const legacy = clientState->net_compatibility_rules().is_legacy();
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    bool confirmed = false;
    if (legacy) {
        if (!pingTime_ || (timestamp != 0 && timestamp != pingTime_->time_since_epoch().count()))
            return;
        latency = now - *pingTime_;
        pingTime_.reset();
        confirmed = itemRequestFence_.has_value();
    } else if (itemRequestFence_ && timestamp == itemRequestFence_->token) {
        if (itemRequestFence_->latencyProbe)
            latency = now - itemRequestFence_->sentAt;
        confirmed = true;
    } else if (timestamp > 0) {
        latency = now.time_since_epoch() - std::chrono::milliseconds(timestamp);
    }

    if (confirmed) {
        // The server enqueues item grants and tile failures before replying to
        // the following Ping on this same ordered world packet stream.
        acknowledgedItemRequests_ = itemRequestFence_->sequence;
        itemRequestFence_.reset();
        Star::erase_if(pendingTileEdits, [&](auto const& edit) {
            return edit.second->sequence <= acknowledgedItemRequests_;
        });
    }
}

std::expected<void, StarException>
WorldClient::ClientReplication::publish_broadcast_key(std::shared_ptr<Player> const& player) const {
    // Compare actual tags, not a published-once flag: scripts may replace or
    // remove either tag, and the main player may be rebound on world entry.
    auto publicKey = player->get_secret_property_view(SECRET_BROADCAST_PUBLIC_KEY);
    if (!publicKey || publicKey->utf8() != broadcastPublicKey.utf8()) {
        auto published =
            player->set_secret_property(SECRET_BROADCAST_PUBLIC_KEY, broadcastPublicKey);
        if (!published)
            return std::unexpected(std::move(published.error()));
    }
    auto legacyKey = player->effects_animator()->global_tag(LEGACY_VOICE_PUBLIC_KEY);
    if (!legacyKey || legacyKey->get() != broadcastPublicKey)
        player->effects_animator()->set_global_tag(LEGACY_VOICE_PUBLIC_KEY, broadcastPublicKey);
    return {};
}

std::expected<void, StarException>
WorldClient::ClientReplication::request_drops(ClientScene const& scene, Json const& config,
                                              std::shared_ptr<Player> const& player) {
    constexpr float DROP_DIST = 6.0f;
    // Drop requests and item grants are connection-scoped; the server picks
    // up on behalf of its current main player. Publish a focus change first.
    if (!player->is_dead() && !mainPlayerStatePending_ && !drainingItemRequests) {
        // Clear requestedDrops every so often in case of entity id reuse or
        // desyncs etc
        {
            auto result168 = config.get<std::int64_t>("itemRequestReset");
            if (!result168)
                return std::unexpected(std::move(result168.error()));
            if (scene.current_step() % (std::move(*result168)) == 0) {
                requestedDrops.clear();
            }
        }

        auto const playerPosition = player->position();
        auto drops = scene.entities->query<ItemDrop>(
            RectF::with_center(playerPosition, Vec2F::filled(2.0f * DROP_DIST)));
        if (!drops)
            return std::unexpected(std::move(drops.error()));
        for (auto const& drop : *drops) {
            auto const id = drop->entity_id();
            if (requestedDrops.contains(id) || !drop->pickup_available() ||
                !(scene.geometry().diff(drop->position(), playerPosition).magnitude_squared() <
                  square(DROP_DIST)))
                continue;

            auto capacity = player->items_can_hold(drop->item());
            if (!capacity)
                return std::unexpected(std::move(capacity.error()));
            if (*capacity == 0) {
                requestedDrops.add(id);
                continue;
            }

            auto taken =
                drop->take_by(player->entity_id(), static_cast<float>(latency.count()) / 1000);
            if (!taken)
                return std::unexpected(std::move(taken.error()));
            if (!*taken)
                continue;
            requestedDrops.add(id);
            if (auto state =
                    scene.entities->registry().get<EntityPresentation>(scene.entities->handle(id)))
                state->get().hidden = false;
            packets.push_back(std::make_shared<RequestDropPacket>(id));
            ++requestSequence;
        }
    } else {
        requestedDrops.clear();
    }
    return {};
}

std::expected<void, StarException> WorldClient::resend_entity(EntityId entityId) {
    auto binding = services().content.pin();
    auto entity = worldState_.entities->entity(entityId);
    if (!has_world_permission(WorldPermissionType::Build) && is<TileEntity>(entity))
        return {};
    if (!entity)
        return {};
    return replication_.resend(binding.snapshot(), worldState_.entities->handle(entityId), entity);
}

std::expected<void, StarException>
WorldClient::ClientReplication::resend(ContentSnapshot const& content, EntityHandle handle,
                                       std::shared_ptr<Entity> const& entity) {
    if (!entity->is_master() || !masterVersions_.contains(handle.generation))
        return {};
    // Extraction can leave a live registration without a baseline on failure.
    publishedBirths_.invalidate();
    auto fromVersion = masterVersions_.extract_value(handle.generation);
    if (!fromVersion)
        return std::unexpected(std::move(fromVersion.error()));
    auto netRules = clientState->net_compatibility_rules();
    auto state = entity->write_net_state(*fromVersion, netRules);
    if (!state)
        return std::unexpected(
            with_entity_context(std::move(state.error()), *entity, "finalNetState"));
    packets.push_back(
        std::make_shared<EntityDestroyPacket>(entity->entity_id(), std::move(state->first), false));
    Births births{content, {}};
    return notify_create(handle, entity, births);
}

std::expected<void, StarException>
WorldClient::ClientReplication::notify_create(EntityHandle handle,
                                              std::shared_ptr<Entity> const& entity, Births& births) {
    if (!entity->is_master())
        return {};
    auto const entityId = handle.id;
    if (masterVersions_.contains(handle.generation))
        return {};

    auto const rules = clientState->net_compatibility_rules();
    auto firstState = entity->write_net_state(0, rules);
    if (!firstState)
        return std::unexpected(
            with_entity_context(std::move(firstState.error()), *entity, "firstNetState"));
    if (!births.factory) {
        auto loaded = births.content.get<EntityFactory>();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        births.factory = std::move(*loaded);
    }
    auto store = births.factory->net_store_entity(entity, rules);
    if (!store)
        return std::unexpected(with_entity_context(std::move(store.error()), *entity, "netStore"));
    packets.push_back(std::make_shared<EntityCreatePacket>(entity->entity_type(), std::move(*store),
                                                           std::move(firstState->first), entityId));
    masterVersions_[handle.generation] = firstState->second;
    return {};
}

std::expected<void, StarException>
WorldClient::ClientReplication::notify_destroy(Entity& entity, EntityHandle handle, bool andDie) {
    if (auto version = masterVersions_.find_ref(handle.generation)) {
        auto netRules = clientState->net_compatibility_rules();
        auto state = entity.write_net_state(version->get(), netRules);
        if (!state)
            return std::unexpected(
                with_entity_context(std::move(state.error()), entity, "finalNetState"));
        packets.push_back(std::make_shared<EntityDestroyPacket>(entity.entity_id(),
                                                                std::move(state->first), andDie));
        masterVersions_.erase(handle.generation);
    }
    return {};
}

std::expected<void, StarException> WorldClient::ClientReplication::queue_updates(
    ContentSnapshot const& content, ClientScene const& scene, Json const& config,
    std::shared_ptr<DamageManager> const& damageManager, float dt) {
    bool const sendEntityUpdates = entityUpdateTimer_.wrap_tick(dt);
    packets.push_back(std::make_shared<StepUpdatePacket>(scene.elapsed()));

    if (!clientStateUpdatePeriod_) {
        auto period = config.get<std::int64_t>("worldClientStateUpdateDelta");
        if (!period)
            return std::unexpected(std::move(period.error()));
        if (*period <= 0)
            return std::unexpected(
                WorldClientException("worldClientStateUpdateDelta must be positive"));
        clientStateUpdatePeriod_ = static_cast<std::uint64_t>(*period);
    }
    if (mainPlayerStatePending_ || scene.current_step() % clientStateUpdatePeriod_ == 0) {
        auto delta = clientState->write_delta();
        if (!delta)
            return std::unexpected(std::move(delta.error()));
        packets.push_back(std::make_shared<WorldClientStateUpdatePacket>(std::move(*delta)));
        mainPlayerStatePending_ = false;
    }

    // Player births are deferred, while ordinary additions can already have a
    // baseline. Keep primary map order and retry an incomplete pass next tick.
    auto const& changes = scene.entities->master_births();
    if (changes.pending(publishedBirths_)) {
        auto observed = changes.version();
        Births births{content, {}};
        auto created = scene.entities->for_each_checked(
            [&](EntityHandle handle, auto const& entity) {
                if (performance::ENABLED)
                    ++performance::gEntityWork.candidates;
                return notify_create(handle, entity, births);
            },
            EntityMap::Capability::Master);
        if (!created)
            return created;
        (void)changes.acknowledge(publishedBirths_, observed);
    }

    if (sendEntityUpdates) {
        auto entityUpdateSet = std::make_shared<EntityUpdateSetPacket>();
        entityUpdateSet->forConnection = scene.connection();
        auto netRules = clientState->net_compatibility_rules();
        auto result210 = scene.entities->for_each_checked(
            [&](EntityHandle handle, auto const& entity) -> std::expected<void, StarException> {
                if (performance::ENABLED)
                    ++performance::gEntityWork.candidates;
                if (auto version = masterVersions_.find_ref(handle.generation)) {
                    auto result209 = entity->write_net_state(version->get(), netRules);
                    if (!result209)
                        return std::unexpected(with_entity_context(std::move(result209.error()),
                                                                   *entity, "writeNetState"));
                    auto updateAndVersion = (std::move(*result209));
                    if (!updateAndVersion.first.empty()) {
                        entityUpdateSet->deltas[handle.id] = std::move(updateAndVersion.first);
                    }
                    version->get() = updateAndVersion.second;
                }
                return {};
            },
            EntityMap::Capability::Master);
        if (!result210)
            return std::unexpected(std::move(result210.error()));
        packets.push_back(std::move(entityUpdateSet));
    }

    for (auto& remoteHitRequest : damageManager->pull_remote_hit_requests()) {
        packets.push_back(std::make_shared<HitRequestPacket>(std::move(remoteHitRequest)));
    }
    for (auto& remoteDamageRequest : damageManager->pull_remote_damage_requests()) {
        packets.push_back(std::make_shared<DamageRequestPacket>(std::move(remoteDamageRequest)));
    }
    for (auto& remoteDamageNotification : damageManager->pull_remote_damage_notifications()) {
        packets.push_back(
            std::make_shared<DamageNotificationPacket>(std::move(remoteDamageNotification)));
    }
    queue_ping_(scene.current_step());
    return {};
}

RpcPromise<InteractAction>
WorldClient::ClientReplication::interact(RandomService& random, InteractRequest const& request) {
    auto [promise, keeper] = RpcPromise<InteractAction>::make_pair();
    Uuid requestId(random);
    entityInteractionResponses_[requestId] = std::move(keeper);
    packets.push_back(std::make_shared<EntityInteractPacket>(request, requestId));
    return promise;
}

RpcPromise<Vec2F> WorldClient::ClientReplication::find_unique(String const& uniqueId) {
    auto pair = RpcPromise<Vec2F>::make_pair();
    auto& rpcPromises = findUniqueEntityResponses_[uniqueId];
    if (rpcPromises.empty()) {
        packets.push_back(std::make_shared<FindUniqueEntityPacket>(uniqueId));
    }
    rpcPromises.push_back(std::move(pair.second));

    return std::move(pair.first);
}

RpcPromise<Json>
WorldClient::ClientReplication::send_message(RandomService& random,
                                             std::variant<EntityId, String> const& targetId,
                                             String const& message, JsonArray const& args) {
    auto pair = RpcPromise<Json>::make_pair();
    Uuid uuid(random);
    entityMessageResponses_[uuid] = std::move(pair.second);
    packets.push_back(std::make_shared<EntityMessagePacket>(targetId, message, args, uuid));
    return std::move(pair.first);
}

std::expected<void, StarException>
WorldClient::ClientReplication::deliver(EntityMessagePacket const& request,
                                        ClientScene const& scene, Logger& logger) {
    auto entity = std::holds_alternative<EntityId>(request.entityId)
                      ? scene.entities->entity(std::get<EntityId>(request.entityId))
                      : scene.entities->unique_entity(std::get<String>(request.entityId));

    if (!entity) {
        packets.push_back(
            std::make_shared<EntityMessageResponsePacket>(std::unexpected(String("Unknown entity")),
                                                          request.uuid));
    } else if (!entity->is_master()) {
        auto logged = logger.error("Server has sent a scripted entity response for a slave entity");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        packets.push_back(
            std::make_shared<EntityMessageResponsePacket>(std::unexpected(
                                                              String("Entity delivery error")),
                                                          request.uuid));
    } else {
        std::weak_ptr const requestWorld = scene.entities;
        auto received =
            entity->dispatch_message(request.fromConnection, request.message, request.args);
        if (!received) {
            if (auto recovered = recover_entity_message_error(logger, std::move(received.error()));
                !recovered)
                return recovered;
        }
        // A handler can reenter and change worlds. Never answer an old world's request in the new one.
        if (requestWorld.owner_before(scene.entities) || scene.entities.owner_before(requestWorld))
            return {};
        if (!received || !*received) {
            std::string_view reason = received ? "Message not handled by entity"
                                               : ENTITY_MESSAGE_FAILURE;
            packets.push_back(std::make_shared<EntityMessageResponsePacket>(
                std::unexpected(String(reason)), request.uuid));
        } else if (auto result = std::get_if<Json>(&**received)) {
            packets.push_back(
                std::make_shared<EntityMessageResponsePacket>(std::move(*result), request.uuid));
        } else {
            entityMessagePromises_.insert_or_assign(request.uuid, std::get<RpcPromise<Json>>(
                                                                      std::move(**received)));
        }
    }
    return {};
}

std::expected<void, StarException>
WorldClient::ClientReplication::deliver(EntityMessageResponsePacket const& reply, Logger& logger) {
    if (auto response = entityMessageResponses_.try_extract_value(reply.uuid)) {
        auto delivered = reply.response ? response->fulfill(*reply.response)
                                        : response->fail(reply.response.error());
        if (!delivered)
            return std::unexpected(std::move(delivered.error()));
        return {};
    }
    return logger.warn("EntityMessageResponse received for unknown context [{}]!",
                       reply.uuid.hex());
}

std::expected<void, StarException>
WorldClient::ClientReplication::deliver(EntityInteractResultPacket const& reply) {
    if (auto response = entityInteractionResponses_.try_extract_value(reply.requestId)) {
        auto delivered = reply.action ? response->fulfill(reply.action)
                                      : response->fail("no interaction result");
        if (!delivered)
            return std::unexpected(std::move(delivered.error()));
    }
    return {};
}

std::expected<void, StarException>
WorldClient::ClientReplication::deliver(FindUniqueEntityResponsePacket const& reply) {
    for (auto& promise : std::exchange(findUniqueEntityResponses_[reply.uniqueEntityId], {})) {
        auto delivered = reply.entityPosition ? promise.fulfill(*reply.entityPosition)
                                              : promise.fail("Unknown entity");
        if (!delivered)
            return std::unexpected(std::move(delivered.error()));
    }
    return {};
}

std::expected<void, StarException> WorldClient::ClientReplication::drain_replies(Logger& logger) {
    return entityMessagePromises_.drain(
        logger, [this](Uuid const& uuid, std::expected<Json, String> reply) {
            packets.push_back(std::make_shared<EntityMessageResponsePacket>(std::move(reply), uuid));
        });
}

std::expected<RpcPromise<InteractAction>, StarException>
WorldClient::interact(InteractRequest const& request) {
    if (!in_world()) {
        return RpcPromise<InteractAction>::make_failed("not initialized in world");
    }

    auto target = worldState_.entities->entity(request.targetId);
    if (!has_world_permission(WorldPermissionType::Containers) && is<ContainerEntity>(target))
        return RpcPromise<InteractAction>::make_failed("Container access denied");
    // Only the server knows which other clients' entities are also restricted.
    if (target && target->is_master()) {
        if (auto interactive = as<InteractiveEntity>(target)) {
            auto action = interactive->interact(request);
            if (!action)
                return std::unexpected(std::move(action.error()));
            return RpcPromise<InteractAction>::make_fulfilled(std::move(*action));
        }
        return RpcPromise<InteractAction>::make_fulfilled(InteractAction{});
    }

    return replication_.interact(services().random, request);
}

std::expected<RpcPromise<Vec2F>, StarException>
WorldClient::find_unique_entity(String const& uniqueId) {
    if (!in_world()) {
        return RpcPromise<Vec2F>::make_failed("Not currently in a world");
    }

    if (auto entity = worldState_.entities->unique_entity(uniqueId)) {
        return RpcPromise<Vec2F>::make_fulfilled(entity->position());
    }

    return replication_.find_unique(uniqueId);
}

std::expected<RpcPromise<Json>, StarException>
WorldClient::send_entity_message(std::variant<EntityId, String> const& targetId,
                                 String const& message, JsonArray const& args) {
    if (!in_world()) {
        return RpcPromise<Json>::make_failed("Not currently in a world");
    }

    std::shared_ptr<Entity> entity;
    if (std::holds_alternative<EntityId>(targetId)) {
        auto id = std::get<EntityId>(targetId);
        auto owner = connection_for_entity(id);
        if (!owner)
            return RpcPromise<Json>::make_failed("Entity has no owning connection");
        entity = worldState_.entities->entity(id);
        if (!entity && *owner == worldState_.connection())
            return RpcPromise<Json>::make_failed("Unknown entity");
    } else {
        entity = worldState_.entities->unique_entity(std::get<String>(targetId));
    }

    if (entity && entity->is_master()) {
        return to_entity_message_promise(
            services().logger, entity->dispatch_message(worldState_.connection(), message, args));
    }
    return replication_.send_message(services().random, targetId, message, args);
}

WorldClient::BroadcastCallback& WorldClient::broadcast_callback() {
    return replication_.broadcastCallback;
}

void WorldClient::disconnect_all_wires(Vec2I wireEntityPosition, WireNode const& node) {
    if (!has_world_permission(WorldPermissionType::Build))
        return;
    replication_.packets.push_back(
        std::make_shared<DisconnectAllWiresPacket>(wireEntityPosition, node));
}

void WorldClient::wire(Vec2I const& outputPosition, std::size_t outputIndex,
                       Vec2I const& inputPosition, std::size_t inputIndex) {
    WireConnection output = {.entityLocation = outputPosition, .nodeIndex = outputIndex};
    WireConnection input = {.entityLocation = inputPosition, .nodeIndex = inputIndex};
    connect_wire(output, input);
}

void WorldClient::connect_wire(WireConnection const& output, WireConnection const& input) {
    if (!has_world_permission(WorldPermissionType::Build))
        return;
    replication_.packets.push_back(std::make_shared<ConnectWirePacket>(output, input));
}

bool WorldClient::send_secret_broadcast(StringView broadcast, bool raw, bool compress) {
    if (!in_world() || !mainPlayer_ ||
        !mainPlayer_->get_secret_property_view(SECRET_BROADCAST_PUBLIC_KEY))
        return false;

    auto damageNotification = std::make_shared<DamageNotificationPacket>();
    auto& remDmg = damageNotification->remoteDamageNotification;
    auto& dmg = remDmg.damageNotification;

    dmg.targetEntityId = dmg.sourceEntityId = remDmg.sourceEntityId = mainPlayer_->entity_id();
    dmg.damageDealt = dmg.healthLost = 0.0f;
    dmg.hitType = HitType::Hit;
    dmg.damageSourceKind = "nodamage";
    if (raw) {
        dmg.targetMaterialKind = String(broadcast);
    } else {
        auto message = broadcast.utf8();
        auto signature = this->root().identity().sign(std::span<char const>(message));
        std::string wire(SECRET_BROADCAST_PREFIX);
        wire.reserve(SECRET_BROADCAST_PREFIX.size() + signature.size() + message.size());
        wire.append(signature.begin(), signature.end());
        wire.append(message);
        dmg.targetMaterialKind = String(std::move(wire));
    }
    dmg.position = mainPlayer_->position();

    if (!compress)
        damageNotification->set_compression_mode(PacketCompressionMode::Disabled);

    replication_.packets.emplace_back(std::move(damageNotification));
    return true;
}

bool WorldClient::ClientReplication::verify_signature(std::shared_ptr<Player> const& player,
                                                      bool legacy, std::span<char const> publicKey,
                                                      std::span<char const> signature,
                                                      std::span<char const> message) {
    auto& state = broadcastVerifiers[player->entity_id()];
    if (state.player.lock() != player) {
        state = {};
        state.player = player;
    }
    auto& verifier = legacy ? state.legacy : state.modern;
    auto& cachedKey = legacy ? state.legacyKey : state.modernKey;
    if (publicKey.size() != curve25519::PUBLIC_KEY_SIZE) {
        verifier.reset();
        return false;
    }

    if (!verifier || !std::ranges::equal(publicKey, cachedKey, {}, [](char byte) {
            return static_cast<std::uint8_t>(byte);
        })) {
        // Invalidate first, including when a replacement is malformed.
        verifier.reset();
        curve25519::PublicKey key;
        std::ranges::copy(publicKey, key.begin());
        auto replacement = curve25519::Verifier::create(key);
        if (!replacement)
            return false;
        cachedKey = key;
        verifier.emplace(std::move(*replacement));
    }
    return verifier->verify(signature, message);
}

std::expected<bool, StarException>
WorldClient::handle_secret_broadcast(std::shared_ptr<Player> player, StringView broadcast) {
    if (replication_.broadcastCallback) {
        return replication_.broadcastCallback(std::move(player), broadcast);
    } else {
        return false;
    }
}

namespace {
template <typename T>
std::expected<void, StarException> load_packet_database(ContentSnapshot const& content,
                                                        std::shared_ptr<T const>& database) {
    if (!database) {
        auto loaded = content.get<T>();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        database = std::move(*loaded);
    }
    return {};
}

std::expected<void, StarException> apply_net_tile(ClientTileSectorArray& tiles, ClientTile& tile,
                                                  Vec2I const& position, NetTile const& netTile,
                                                  MaterialDatabase const& materials,
                                                  HashMap<Vec2I, PredictedTile>& predictions,
                                                  bool invalidate) {
    bool collisionChanged = invalidate && tile.collision != netTile.collision;
    if (!predictions.empty()) {
        auto prediction = predictions.find(position);
        if (prediction != predictions.end()) {
            auto& p = prediction->second;
            auto reconcilePaint = [](std::optional<PredictedTile::Paint>& paint,
                                     std::optional<MaterialId> const& placedMaterial,
                                     MaterialId material, MaterialHue hue,
                                     MaterialColorVariant color) {
                if (!paint)
                    return;
                if (paint->material != material) {
                    // An update to the old material is not a reply to a paint
                    // applied over a still-predicted placement.
                    if (placedMaterial != paint->material)
                        paint.reset();
                } else if (hue == 0 && (!paint->multiColor || paint->color == color)) {
                    paint.reset();
                }
            };
            reconcilePaint(p.foregroundPaint, p.foreground, netTile.foreground,
                           netTile.foregroundHueShift, netTile.foregroundColorVariant);
            reconcilePaint(p.backgroundPaint, p.background, netTile.background,
                           netTile.backgroundHueShift, netTile.backgroundColorVariant);

            // Whether confirmed or retained, an override keeps the same effective kind.
            collisionChanged &= !p.collision;
            if (p.collision && *p.collision == netTile.collision)
                p.collision.reset();
            if (p.foreground &&
                (*p.foreground == STRUCTURE_MATERIAL_ID || *p.foreground == netTile.foreground)) {
                p.foreground.reset();
                p.foregroundHueShift.reset();
            }
            if (p.foregroundMod && *p.foregroundMod == netTile.foregroundMod)
                p.foregroundMod.reset();
            if (p.foregroundModHueShift &&
                *p.foregroundModHueShift == netTile.foregroundModHueShift)
                p.foregroundModHueShift.reset();
            if (p.background && *p.background == netTile.background) {
                p.background.reset();
                p.backgroundHueShift.reset();
            }
            if (p.backgroundMod && *p.backgroundMod == netTile.backgroundMod)
                p.backgroundMod.reset();
            if (p.backgroundModHueShift &&
                *p.backgroundModHueShift == netTile.backgroundModHueShift)
                p.backgroundModHueShift.reset();

            p.liquidRemainder.reset();
            p.liquidDelta.reset();
            if (!p)
                predictions.erase(prediction);
        }
    }

    tile.background = netTile.background;
    tile.backgroundHueShift = netTile.backgroundHueShift;
    tile.backgroundColorVariant = netTile.backgroundColorVariant;
    tile.backgroundMod = netTile.backgroundMod;
    tile.backgroundModHueShift = netTile.backgroundModHueShift;
    tile.foreground = netTile.foreground;
    tile.foregroundHueShift = netTile.foregroundHueShift;
    tile.foregroundColorVariant = netTile.foregroundColorVariant;
    tile.foregroundMod = netTile.foregroundMod;
    tile.foregroundModHueShift = netTile.foregroundModHueShift;
    tile.collision = netTile.collision;
    tile.blockBiomeIndex = netTile.blockBiomeIndex;
    tile.environmentBiomeIndex = netTile.environmentBiomeIndex;
    tile.liquid = netTile.liquid.liquid_level();
    tile.dungeonId = netTile.dungeonId;
    if (collisionChanged)
        world_impl::invalidate_collision_cache(tiles, RectI::with_size(position, {1, 1}));

    auto background = materials.background_light_transparent(tile.background);
    if (!background)
        return std::unexpected(std::move(background.error()));
    tile.backgroundLightTransparent = *background;
    auto foreground = materials.foreground_light_transparent(tile.foreground);
    if (!foreground)
        return std::unexpected(std::move(foreground.error()));
    tile.foregroundLightTransparent = *foreground && tile.collision != CollisionKind::Dynamic;
    return {};
}

std::expected<void, StarException>
apply_net_tile_array(ClientTileSectorArray& tiles, TileArrayUpdatePacket const& packet,
                     ContentSnapshot const& content,
                     std::shared_ptr<MaterialDatabase const>& materials,
                     HashMap<Vec2I, PredictedTile>& predictions) {
    auto const width = packet.array.extent(0);
    auto const height = packet.array.extent(1);
    int const worldWidth = static_cast<int>(tiles.size()[0]);
    auto const worldHeight = static_cast<std::int64_t>(tiles.size()[1]);
    if (!width || !height || !worldWidth)
        return {};

    auto const inputY = std::int64_t(packet.min[1]);
    int const yMin = std::max(0, packet.min[1]);
    int const yMax = static_cast<int>(std::min(worldHeight, inputY + std::int64_t(height)));
    if (yMin >= yMax)
        return {};
    if (auto loaded = load_packet_database(content, materials); !loaded)
        return loaded;

    int x = positive_mod(packet.min[0], worldWidth);
    auto prepare = [&](RectI const& coverage) {
        auto const first = tiles.sector_for(coverage.min());
        auto const last = tiles.sector_for(coverage.max() - Vec2I(1, 1));
        for (auto sx = first[0]; sx <= last[0]; ++sx) {
            for (auto sy = first[1]; sy <= last[1]; ++sy) {
                ClientTileSectorArray::Sector const id{sx, sy};
                auto const region = tiles.sector_region(id);
                bool const fullSnapshot = coverage.contains(region);
                if (auto block = tiles.sector_array(id)) {
                    if (fullSnapshot) {
                        // A resend resets non-wire fields (notably damage) without reallocating.
                        auto const defaultTile = tiles.default_tile();
                        for (auto& tile : block->get().elements) {
                            tile = defaultTile;
                            tile.biomeTransition = false;
                            tile.collisionCache.clear();
                        }
                    }
                } else {
                    // Array packets are the only source of new client sectors.
                    tiles.load_default_sector(id);
                    // Loading can expose outstanding predictions even outside the patch.
                    if (!fullSnapshot)
                        world_impl::invalidate_collision_cache(tiles, region);
                }
            }
        }
        world_impl::invalidate_collision_cache(tiles, coverage);
    };
    if (width >= static_cast<std::size_t>(worldWidth)) {
        prepare(RectI(0, yMin, worldWidth, yMax));
    } else {
        int const count = static_cast<int>(width);
        int const firstCount = std::min(count, worldWidth - x);
        prepare(RectI(x, yMin, x + firstCount, yMax));
        if (firstCount != count)
            prepare(RectI(0, yMin, count - firstCount, yMax));
    }

    constexpr int SECTOR_SIZE = ClientTileSectorArray::SECTOR_SIZE;
    int const firstSectorY = yMin / SECTOR_SIZE;
    int const lastSectorY = (yMax - 1) / SECTOR_SIZE;
    for (std::size_t inputX = 0; inputX < width;) {
        int const localX = x % SECTOR_SIZE;
        // Preserve x-then-y input order for failures and later wrapped images.
        // A packet within one sector row can process a whole strip per borrow.
        int const columns =
            firstSectorY == lastSectorY
                ? static_cast<int>(
                      std::min(width - inputX,
                               std::size_t(std::min(worldWidth - x, SECTOR_SIZE - localX))))
                : 1;
        auto const sectorX = static_cast<std::size_t>(x / SECTOR_SIZE);
        for (int sectorY = firstSectorY; sectorY <= lastSectorY; ++sectorY) {
            auto& block = tiles.sector_array({sectorX, static_cast<std::size_t>(sectorY)})->get();
            int const baseY = sectorY * SECTOR_SIZE;
            int const firstY = std::max(yMin, baseY);
            int const endY = sectorY == lastSectorY ? yMax : baseY + SECTOR_SIZE;
            for (int dx = 0; dx < columns; ++dx) {
                for (int y = firstY; y < endY; ++y) {
                    auto& tile = block(localX + dx, y - baseY);
                    auto const& netTile = packet.array(inputX + dx, y - inputY);
                    auto result = apply_net_tile(tiles, tile, {x + dx, y}, netTile, *materials,
                                                 predictions, false);
                    if (!result)
                        return result;
                }
            }
        }
        inputX += columns;
        x += columns;
        if (x == worldWidth)
            x = 0;
    }
    return {};
}
}  // namespace

std::expected<void, StarException>
WorldClient::handle_incoming_packets(std::span<std::shared_ptr<Packet> const> packets) {
    auto binding = services().content.pin();
    auto const& content = binding.snapshot();
    std::shared_ptr<MaterialDatabase const> materialDatabase;
    std::shared_ptr<ItemDatabase const> itemDatabase;
    std::shared_ptr<EntityFactory const> entityFactory;

    auto rejectReplica = [this](StarException error, EntityHandle active = {})
        -> std::expected<void, StarException> {
        if (!recoverable_replica_error(error))
            return std::unexpected(std::move(error));

        // A read can already have applied a prefix. Retire that registration
        // without death effects before logging or accepting another delta.
        if (active.generation && worldState_.entities->contains(active)) {
            if (auto removed = retire_entity_(active.id, false); !removed)
                return std::unexpected(
                    removed.error().with_related(error, "Rejected replica state"));
        }
        if (auto logged = services().logger.warn_exception("WorldClient: rejected replica", error);
            !logged)
            return std::unexpected(logged.error().with_related(error, "Rejected replica state"));
        return {};
    };

    for (auto const& packet : packets) {
        if (!in_world() && !is<WorldStartPacket>(packet)) {
            auto typeName = packet_type_name(packet->type());
            if (!typeName)
                return std::unexpected(std::move(typeName.error()));
            auto result94 =
                services().logger.error("WorldClient received packet type {} while not in world",
                                        *typeName);
            if (!result94)
                return std::unexpected(std::move(result94.error()));
        }

        if (auto worldStartPacket = as<WorldStartPacket>(packet)) {
            auto result95 = init_world_(content, *worldStartPacket);
            if (!result95)
                return std::unexpected(std::move(result95.error()));
        } else if (auto worldStopPacket = as<WorldStopPacket>(packet)) {
            auto result96 = services().logger.info("Client received world stop packet, leaving: {}",
                                                   worldStopPacket->reason);
            if (!result96)
                return std::unexpected(std::move(result96.error()));
            auto result97 = clear_world_();
            if (!result97)
                return std::unexpected(std::move(result97.error()));
        } else if (auto entityCreate = as<EntityCreatePacket>(packet)) {
            if (auto acquired = load_packet_database(content, entityFactory); !acquired)
                return acquired;

            auto const rules = replication_.clientState->net_compatibility_rules();
            auto const entityId = entityCreate->entityId;
            EntityDiagnosticBinding origin{std::ref(*this), entityId, EntityMode::Slave};
            if (!connection_for_entity(entityId))
                return std::unexpected(WorldClientException::format(
                    "Invalid entity id {} in EntityCreate", entityId));
            auto loaded = entityFactory->net_load_entity(entityCreate->entityType,
                                                         entityCreate->storeData, rules, origin);
            if (loaded) {
                if (auto state = read_replica_baseline(**loaded, entityCreate->firstNetState, rules);
                    !state)
                    loaded = std::unexpected(with_entity_context(std::move(state.error()),
                                                                  entityCreate->entityType,
                                                                  "firstNetState", origin));
            }
            auto previous = worldState_.entities->entity(entityId);
            if (!loaded) {
                // Continuing after a bad replacement would apply the new
                // generation's deltas to an unrelated, still-live baseline.
                // Unknown wire types are protocol errors, not a failed
                // lookup of an asset named in the store.
                if (previous || !PerfectEnumMap<ENTITY_TYPE_NAMES>::find_name(entityCreate->entityType))
                    return std::unexpected(std::move(loaded.error()));
                if (auto rejected = rejectReplica(std::move(loaded.error())); !rejected)
                    return rejected;
                continue;
            }
            auto entity = std::move(*loaded);
            if (previous) {
                if (!previous->is_slave())
                    return std::unexpected(with_entity_context(
                        WorldClientException("Cannot replace a local master"), *previous, "create"));
                auto logged =
                    services().logger.error("WorldClient received entity create packet with "
                                            "duplicate entity id {}, deleting old entity.",
                                            entityId);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto removed = retire_entity_(entityId, false); !removed)
                    return std::unexpected(std::move(removed.error()));
            }

            auto rollback = [&](StarException error) {
                if (entity->in_world()) {
                    if (auto cleared = uninit_entity_with_context(*entity); !cleared)
                        error = std::move(error).with_related(cleared.error(),
                                                              "Error uninitializing rejected entity");
                }
                return std::unexpected(std::move(error));
            };
            if (auto initialized =
                    init_entity_with_context(*entity, *this, entityId, EntityMode::Slave);
                !initialized)
                return rollback(std::move(initialized.error()));
            if (auto added = worldState_.entities->add_entity(entity); !added)
                return rollback(with_entity_context(std::move(added.error()), *entity, "register"));

            if (replication_.interpolation.interpolation_enabled()) {
                auto result104 =
                    entity->enable_interpolation(replication_.interpolation.extrapolation_hint());
                if (!result104)
                    return std::unexpected(with_entity_context(std::move(result104.error()),
                                                               *entity, "enableInterpolation"));

                // Reveal the same replica whose interpolation delay started here.
                auto handle = worldState_.entities->handle(entityId);
                auto state = worldState_.entities->registry().ensure<EntityPresentation>(handle);
                if (!state)
                    return std::unexpected(std::move(state.error()));
                state->get().hidden = true;
                if (auto projectile = as<Projectile>(entity))
                    projectile->set_startup_hidden(true);
                timer(replication_.interpolation.interpolation_lead_time(),
                      [&self = *this, handle](World&) -> std::expected<void, StarException> {
                          auto& entities = *self.worldState_.entities;
                          auto current = entities.registry().get<EntityPresentation>(handle);
                          if (!current)
                              return {};
                          current->get().hidden = false;
                          if (auto projectile = as<Projectile>(entities.resolve(handle)))
                              projectile->set_startup_hidden(false);
                          return {};
                      });
            }
        } else if (auto entityUpdateSet = as<EntityUpdateSetPacket>(packet)) {
            auto const interpolationLeadTime = replication_.interpolation.interpolation_lead_time();
            auto const rules = replication_.clientState->net_compatibility_rules();
            auto const& deltas = entityUpdateSet->deltas;
            ByteArray const emptyDelta;
            // Traverse live baselines, not packet IDs. A rejected replica is
            // absent until a fresh create; surviving peers still get heartbeats.
            auto applied = worldState_.entities->for_each_live(
                [&](EntityHandle handle, std::shared_ptr<Entity> const& entity)
                    -> std::expected<void, StarException> {
                    if (connection_for_entity(handle.id) != entityUpdateSet->forConnection)
                        return {};
                    if (!entity->is_slave())
                        return std::unexpected(with_entity_context(
                            WorldClientException("Cannot update a local master"), *entity,
                            "readNetState"));
                    auto const delta = deltas.find_ref(handle.id);
                    auto state = entity->read_net_state(delta ? delta->get() : emptyDelta,
                                                        interpolationLeadTime, rules);
                    if (!state)
                        return rejectReplica(with_entity_context(std::move(state.error()), *entity,
                                                                  "readNetState"),
                                             handle);
                    return {};
                });
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        } else if (auto entityDestroy = as<EntityDestroyPacket>(packet)) {
            auto handle = worldState_.entities->handle(entityDestroy->entityId);
            if (auto entity = worldState_.entities->resolve(handle)) {
                if (!entity->is_slave())
                    return std::unexpected(with_entity_context(
                        WorldClientException("Cannot destroy a local master"), *entity,
                        "finalNetState"));
                auto state =
                    entity->read_net_state(entityDestroy->finalNetState,
                                           replication_.interpolation.interpolation_lead_time(),
                                           replication_.clientState->net_compatibility_rules());
                if (!state) {
                    auto rejected = rejectReplica(with_entity_context(std::move(state.error()),
                                                                       *entity, "finalNetState"),
                                                  handle);
                    if (!rejected)
                        return rejected;
                    continue;
                }

                // Before destroying the entity, we should make sure that the entity is
                // using the absolute latest data, so we disable interpolation.

                if (replication_.interpolation.interpolation_enabled() && entityDestroy->death) {
                    // Delay death packets by the interpolation step to give time for
                    // interpolation to catch up.
                    timer(replication_.interpolation.interpolation_lead_time(),
                          [&self = *this, handle](World&) -> std::expected<void, StarException> {
                              auto dying = self.worldState_.entities->resolve(handle);
                              if (!dying)
                                  return {};
                              if (auto disabled = dying->disable_interpolation(); !disabled)
                                  return std::unexpected(
                                      with_entity_context(std::move(disabled.error()), *dying,
                                                          "disableInterpolation"));
                              return self.retire_entity_(handle.id, true);
                          });
                } else {
                    auto result110 = entity->disable_interpolation();
                    if (!result110)
                        return std::unexpected(with_entity_context(std::move(result110.error()),
                                                                   *entity,
                                                                   "disableInterpolation"));
                    auto result111 = retire_entity_(entityDestroy->entityId, entityDestroy->death);
                    if (!result111)
                        return std::unexpected(std::move(result111.error()));
                }
            }
        } else if (auto structurePacket = as<CentralStructureUpdatePacket>(packet)) {
            auto result112 = WorldStructure::create(structurePacket->structureData);
            if (!result112)
                return std::unexpected(std::move(result112.error()));
            centralStructure_ = (std::move(*result112));
        } else if (auto tileArrayUpdate = as<TileArrayUpdatePacket>(packet)) {
            auto result = apply_net_tile_array(*worldState_.tiles, *tileArrayUpdate, content,
                                               materialDatabase, predictedTiles_);
            if (!result)
                return result;
        } else if (auto tileUpdate = as<TileUpdatePacket>(packet)) {
            auto const position = worldState_.geometry().xwrap(tileUpdate->position);
            if (auto tile = worldState_.tiles->modify_tile(position)) {
                if (auto loaded = load_packet_database(content, materialDatabase); !loaded)
                    return loaded;
                auto result =
                    apply_net_tile(*worldState_.tiles, tile->get(), position, tileUpdate->tile,
                                   *materialDatabase, predictedTiles_, true);
                if (!result)
                    return result;
            }
        } else if (auto tileDamageUpdate = as<TileDamageUpdatePacket>(packet)) {
            if (auto tile = worldState_.tiles->modify_tile(tileDamageUpdate->position)) {
                if (tileDamageUpdate->layer == TileLayer::Foreground) {
                    tile->get().foregroundDamage = tileDamageUpdate->tileDamage;
                } else {
                    tile->get().backgroundDamage = tileDamageUpdate->tileDamage;
                }

                presentation_.damagedBlocks.add(tileDamageUpdate->position);
            }
        } else if (auto tileModificationFailure = as<TileModificationFailurePacket>(packet)) {
            // The corresponding request owns the refund even if the local player
            // is dead or another character is due to take control.
            for (auto& modification : tileModificationFailure->modifications) {
                auto request = replication_.pendingTileEdits.try_extract_value(
                    tile_edit_key_(modification.first, modification.second));
                auto prediction =
                    predictedTiles_.find(worldState_.geometry().xwrap(modification.first));
                if (prediction != predictedTiles_.end()) {
                    auto& p = prediction->second;
                    if (std::holds_alternative<PlaceMaterial>(modification.second)) {
                        auto const& placeMaterial = std::get<PlaceMaterial>(modification.second);
                        if (placeMaterial.layer == TileLayer::Foreground) {
                            p.foreground.reset();
                            p.foregroundHueShift.reset();
                            if (p.collision) {
                                invalidate_prediction_change_(prediction->first, p.collision, {});
                                p.collision.reset();
                            }
                        } else {
                            p.background.reset();
                            p.backgroundHueShift.reset();
                        }
                    } else if (std::holds_alternative<PlaceMod>(modification.second)) {
                        auto const& placeMod = std::get<PlaceMod>(modification.second);
                        if (placeMod.layer == TileLayer::Foreground) {
                            p.foregroundMod.reset();
                            p.foregroundModHueShift.reset();
                        } else {
                            p.backgroundMod.reset();
                            p.backgroundModHueShift.reset();
                        }
                    } else if (std::holds_alternative<PlaceMaterialColor>(modification.second)) {
                        auto const& placeColor = std::get<PlaceMaterialColor>(modification.second);
                        auto& paint = placeColor.layer == TileLayer::Foreground ? p.foregroundPaint
                                                                                : p.backgroundPaint;
                        if (paint && paint->color == placeColor.color)
                            paint.reset();
                    } else if (std::holds_alternative<PlaceLiquid>(modification.second)) {
                        p.liquidDelta.reset();
                    }

                    if (!p) {
                        predictedTiles_.erase(prediction);
                    }
                }

                if (request && (*request)->owner) {
                    auto const& batch = **request;
                    ItemDescriptor inferredRefund;
                    if (!batch.refund) {
                        auto const material = std::get_if<PlaceMaterial>(&modification.second);
                        auto const mod = std::get_if<PlaceMod>(&modification.second);
                        if (material || mod) {
                            if (auto loaded = load_packet_database(content, materialDatabase);
                                !loaded)
                                return loaded;
                            auto drop =
                                material ? materialDatabase->material_item_drop(material->material)
                                         : materialDatabase->mod_item_drop(mod->mod);
                            if (!drop)
                                return std::unexpected(std::move(drop.error()));
                            inferredRefund = std::move(*drop);
                        }
                    }
                    auto const& refund = batch.refund ? batch.refund : inferredRefund;
                    if (refund) {
                        if (auto loaded = load_packet_database(content, itemDatabase); !loaded)
                            return loaded;
                        auto item = itemDatabase->item(refund);
                        if (!item)
                            return std::unexpected(std::move(item.error()));
                        if (auto given = give_player_item_(*batch.owner, std::move(*item), true);
                            !given)
                            return given;
                    }
                }
            }
        } else if (auto liquidUpdate = as<TileLiquidUpdatePacket>(packet)) {
            auto prediction =
                predictedTiles_.find(worldState_.geometry().xwrap(liquidUpdate->position));
            if (prediction != predictedTiles_.end()) {
                prediction->second.liquidRemainder.reset();
                prediction->second.liquidDelta.reset();
                if (!prediction->second)
                    predictedTiles_.erase(prediction);
            }
            if (auto tile = worldState_.tiles->modify_tile(liquidUpdate->position)) {
                tile->get().liquid = liquidUpdate->liquidUpdate.liquid_level();
            }
        } else if (auto giveItem = as<GiveItemPacket>(packet)) {
            if (!headless_) {
                if (auto loaded = load_packet_database(content, itemDatabase); !loaded)
                    return loaded;
                auto result122 = itemDatabase->item(giveItem->item);
                if (!result122)
                    return std::unexpected(std::move(result122.error()));
                auto result123 = give_player_item_(*mainPlayer_, std::move(*result122));
                if (!result123)
                    return std::unexpected(std::move(result123.error()));
            }
        } else if (auto stepUpdate = as<StepUpdatePacket>(packet)) {
            replication_.interpolation.receive_time_update(stepUpdate->remoteTime);
        } else if (auto environmentUpdatePacket = as<EnvironmentUpdatePacket>(packet)) {
            auto result124 =
                worldState_.sky->read_update(environmentUpdatePacket->skyDelta,
                                             replication_.clientState->net_compatibility_rules());
            if (!result124)
                return std::unexpected(std::move(result124.error()));
            auto domain = current_weather_domain_();
            if (!domain)
                return std::unexpected(std::move(domain.error()));
            if (auto const& weatherDomain = domain->get(); weatherDomain != weatherDomain_) {
                if (auto cleared = weather_->clear(); !cleared)
                    return std::unexpected(std::move(cleared.error()));
                weatherDomain_ = weatherDomain;
            }
            auto result127 =
                weather_->read_update(environmentUpdatePacket->weatherDelta,
                                      replication_.clientState->net_compatibility_rules());
            if (!result127)
                return std::unexpected(std::move(result127.error()));
        } else if (auto hit = as<HitRequestPacket>(packet)) {
            auto result128 = damageManager_->push_remote_hit_request(hit->remoteHitRequest);
            if (!result128)
                return std::unexpected(std::move(result128.error()));
        } else if (auto damage = as<DamageRequestPacket>(packet)) {
            auto result129 =
                damageManager_->push_remote_damage_request(damage->remoteDamageRequest);
            if (!result129)
                return std::unexpected(std::move(result129.error()));
        } else if (auto damage = as<DamageNotificationPacket>(packet)) {
            std::string_view view =
                damage->remoteDamageNotification.damageNotification.targetMaterialKind.utf8();
            constexpr auto FULL_SIZE = SECRET_BROADCAST_PREFIX.size() + curve25519::SIGNATURE_SIZE;
            constexpr auto LEGACY_FULL_SIZE =
                LEGACY_VOICE_PREFIX.size() + curve25519::SIGNATURE_SIZE;

            if (view.size() >= FULL_SIZE && view.starts_with(SECRET_BROADCAST_PREFIX)) {
                if (auto player = worldState_.entities->get<Player>(
                        damage->remoteDamageNotification.sourceEntityId)) {
                    auto publicKey = player->get_secret_property_view(SECRET_BROADCAST_PUBLIC_KEY);
                    auto signature =
                        view.substr(SECRET_BROADCAST_PREFIX.size(), curve25519::SIGNATURE_SIZE);
                    auto rawBroadcast = view.substr(FULL_SIZE);
                    if (replication_.verify_signature(player, false,
                                                      publicKey
                                                          ? std::span<char const>(publicKey->utf8())
                                                          : std::span<char const>{},
                                                      std::span<char const>(signature),
                                                      std::span<char const>(rawBroadcast))) {
                        auto handled = handle_secret_broadcast(player, rawBroadcast);
                        if (!handled)
                            return std::unexpected(std::move(handled.error()));
                    }
                }
            } else if (view.size() > LEGACY_FULL_SIZE && view.starts_with(LEGACY_VOICE_PREFIX)) {
                // Preserve StarExtensions' signed voice framing on vanilla servers.
                if (auto player = worldState_.entities->get<Player>(
                        damage->remoteDamageNotification.sourceEntityId)) {
                    auto publicKey =
                        player->effects_animator()->global_tag(LEGACY_VOICE_PUBLIC_KEY);
                    auto signature =
                        view.substr(LEGACY_VOICE_PREFIX.size(), curve25519::SIGNATURE_SIZE);
                    auto raw = view.substr(LEGACY_FULL_SIZE);
                    if (replication_.verify_signature(player, true,
                                                      publicKey ? std::span<char const>(
                                                                      publicKey->get().utf8())
                                                                : std::span<char const>{},
                                                      std::span<char const>(signature),
                                                      std::span<char const>(raw)) &&
                        replication_.broadcastCallback) {
                        auto broadcastData = std::string("Voice\0", sizeof("Voice\0") - 1);
                        broadcastData.append(raw);
                        auto handled = replication_.broadcastCallback(player, broadcastData);
                        if (!handled)
                            return std::unexpected(std::move(handled.error()));
                    }
                }
            } else {
                auto result132 = damageManager_->push_remote_damage_notification(
                    damage->remoteDamageNotification);
                if (!result132)
                    return std::unexpected(std::move(result132.error()));
            }
        } else if (auto incoming = packet ? as_ref<EntityMessagePacket>(std::as_const(*packet))
                                          : std::nullopt) {
            if (auto delivered =
                    replication_.deliver(incoming->get(), worldState_, services().logger);
                !delivered)
                return delivered;
        } else if (auto incoming = packet
                                       ? as_ref<EntityMessageResponsePacket>(std::as_const(*packet))
                                       : std::nullopt) {
            if (auto delivered = replication_.deliver(incoming->get(), services().logger);
                !delivered)
                return delivered;
        } else if (auto updateWorldProperties = as<UpdateWorldPropertiesPacket>(packet)) {
            // Kae: Properties set to null (nil from Lua) should be erased instead of lingering around
            for (auto&& pair : updateWorldProperties->updatedProperties) {
                if (pair.second.is_null()) {
                    worldProperties_.erase(pair.first);
                } else {
                    worldProperties_[pair.first] = pair.second;
                }
            }
        } else if (auto updateTileProtection = as<UpdateTileProtectionPacket>(packet)) {
            set_tile_protection_(updateTileProtection->dungeonId,
                                 updateTileProtection->isProtected);
        } else if (auto update = as<WorldPermissionsUpdate>(packet)) {
            if (!net_compatibility_rules().supports_world_permissions())
                return std::unexpected(
                    WorldClientException("WorldPermissionsUpdate requires protocol 20"));
            switch (update->permission) {
                case WorldPermissionType::Build:
                    permissions_.build = update->hasPermission;
                    break;
                case WorldPermissionType::Containers:
                    permissions_.containers = update->hasPermission;
                    break;
                case WorldPermissionType::Interact:
                    permissions_.interact = update->hasPermission;
                    break;
                default:
                    return std::unexpected(WorldClientException("Invalid world permission"));
            }
        } else if (auto setDungeonGravity = as<SetDungeonGravityPacket>(packet)) {
            if (setDungeonGravity->gravity) {
                dungeonIdGravity_[setDungeonGravity->dungeonId] = *setDungeonGravity->gravity;
            } else {
                dungeonIdGravity_.remove(setDungeonGravity->dungeonId);
            }
        } else if (auto setDungeonBreathable = as<SetDungeonBreathablePacket>(packet)) {
            if (setDungeonBreathable->breathable.has_value()) {
                dungeonIdBreathable_[setDungeonBreathable->dungeonId] =
                    *setDungeonBreathable->breathable;
            } else {
                dungeonIdBreathable_.remove(setDungeonBreathable->dungeonId);
            }
        } else if (auto incoming = as<EntityInteractPacket>(packet)) {
            auto promise = interact(incoming->interactRequest);
            if (!promise)
                return std::unexpected(std::move(promise.error()));
            auto result = promise->result();
            if (!result)
                return std::unexpected(std::move(result.error()));
            replication_.packets.push_back(
                std::make_shared<EntityInteractResultPacket>(std::move(*result).value_or(
                                                                 InteractAction{}),
                                                             incoming->requestId,
                                                             incoming->interactRequest.sourceId));
        } else if (auto incoming = as<EntityInteractResultPacket>(packet)) {
            if (auto delivered = replication_.deliver(*incoming); !delivered)
                return delivered;
        } else if (auto setPlayerStart = as<SetPlayerStartPacket>(packet)) {
            playerStart_ = setPlayerStart->playerStart;
            respawnInWorld_ = setPlayerStart->respawnInWorld;
        } else if (auto findUniqueEntityResponse = as<FindUniqueEntityResponsePacket>(packet)) {
            if (auto delivered = replication_.deliver(*findUniqueEntityResponse); !delivered)
                return delivered;
        } else if (auto worldLayoutUpdate = as<WorldLayoutUpdatePacket>(packet)) {
            auto result147 = WorldLayout::create(this->root(), worldLayoutUpdate->layoutData);
            if (!result147)
                return std::unexpected(std::move(result147.error()));
            worldState_.worldTemplate->set_world_layout((std::move(*result147)));
        } else if (auto worldParametersUpdate = as<WorldParametersUpdatePacket>(packet)) {
            auto parameters =
                net_load_visitable_world_parameters(worldParametersUpdate->parametersData.span());
            if (!parameters)
                return std::unexpected(std::move(parameters.error()));
            if (auto applied =
                    worldState_.worldTemplate->set_world_parameters(std::move(*parameters));
                !applied)
                return applied;
        } else if (auto pongPacket = as<PongPacket>(packet)) {
            replication_.receive_pong(pongPacket->time);
        } else {
            auto result151 = services().logger.error("Improper packet type {} received by client",
                                                     static_cast<int>(packet->type()));
            if (!result151)
                return std::unexpected(std::move(result151.error()));
        }
    }
    return {};
}

List<std::shared_ptr<Packet>> WorldClient::get_outgoing_packets() {
    return std::move(replication_.packets);
}

}  // namespace Star
