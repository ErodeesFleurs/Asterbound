import std;
import star.format;
import star.logging;
import star.json;
import star.json_codec;
import star.string;
import star.list;
import star.vector;
import star.rect;
import star.map;
import star.set;
import star.hash;
import star.casting;
import star.math_common;
import star.random;
import star.algorithm;
import star.json_extra;
import star.small_vector;
import star.string_view;
import star.poly;
import star.line;
import star.color;
import star.bi_map;
import star.net_compatibility;
import star.lua;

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
import star.damage_types;
import star.entity_map;
import star.entity_registry;
import star.actor_system;
import star.motion_storage;
import star.simulation_batches;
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
import star.simulation_graph;
import star.assets;
import star.configuration;
import star.world_impl;
import star.world_scripts;
import star.simulation_boundary;
import star.message_types;
import star.lua_root;
import star.lua_components;
import star.universe_client_lua_bindings;
import star.celestial_lua_bindings;
import star.universe_client;
import star.client_context;
import star.player_inventory;
import star.player_types;
import star.chat_action;
import star.chatty_entity;
import star.force_regions;
import star.physics_entity;
import star.tile_entity;
import star.tile_modification;
import star.interactive_entity;
import star.collision_generator;
import star.liquids_database;
import star.world_layout;
import star.biome;
import star.item;
import star.item_descriptor;
import star.item_drop;
import star.net_packets;
import star.entity_factory;
import star.particle_manager;
import star.cellular_lighting;
import star.world_client;

namespace Star {

WorldClient::WorldClient(Root& root, UniverseClient& universe)
    : World(root),
      presentation_(root),
      replication_(root),
      universe_(universe) {}

std::expected<void, StarException> WorldClient::initialize_config_() {
    auto config = WorldClientState::load_client_config_(root());
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto state = WorldClientState::create_from_config_(*config);
    if (!state)
        return std::unexpected(std::move(state.error()));
    clientConfig_ = std::move(*config);
    replication_.clientState = std::move(*state);
    return {};
}

std::expected<std::shared_ptr<WorldClient>, StarException>
WorldClient::create(Root& root, std::shared_ptr<Player> mainPlayer,
                    std::shared_ptr<LuaRoot> luaRoot, UniverseClient& universe) {
    auto binding = root.content().pin();
    auto client = std::shared_ptr<WorldClient>(new WorldClient(root, universe));
    if (auto config = client->initialize_config_(); !config)
        return std::unexpected(std::move(config.error()));
    auto weather = ClientWeather::create(root);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    client->weather_ = std::move(*weather);
    auto initialized = client->initialize_(binding.snapshot(), std::move(mainPlayer),
                                           std::move(luaRoot), universe);
    if (!initialized) {
        auto cleared = client->close();
        if (!cleared)
            return std::unexpected(initialized.error().with_context(
                Star::format("Error rolling back client creation: {}", cleared.error().what())));
        return std::unexpected(std::move(initialized.error()));
    }
    return client;
}

std::expected<void, StarException> WorldClient::initialize_(ContentSnapshot const& content,
                                                            std::shared_ptr<Player> mainPlayer,
                                                            std::shared_ptr<LuaRoot> luaRoot,
                                                            UniverseClient& universe) {
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    universe_ = universe;
    expiryTimer_ = GameTimer(0);
    worldState_.reset_clock();
    if (auto configured = presentation_.configure_timers(clientConfig_); !configured)
        return configured;

    scripts_.lua = std::move(luaRoot);
    auto result5 = lua_bindings::make_universe_client_thread_callbacks(this->root(), universe);
    if (!result5)
        return std::unexpected(std::move(result5.error()));
    scripts_.callbacks["universe"] = (std::move(*result5));
    auto result6 =
        lua_bindings::make_celestial_callbacks(this->root(), universe.celestial_database());
    if (!result6)
        return std::unexpected(std::move(result6.error()));
    scripts_.callbacks["celestial"] = (std::move(*result6));

    mainPlayer_ = std::move(mainPlayer);

    center_client_window_on_player(Vec2U(100, 100));

    collisionGenerator_.init(
        [&self = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return self.effective_collision_({x, y}, self.worldState_.tiles->tile({x, y}));
        },
        this->root().simulation_batches());

    if (auto configured = presentation_.configure_effects(root(), **assets, clientConfig_);
        !configured)
        return configured;
    return clear_world_();
}

std::expected<std::shared_ptr<WorldClient>, StarException>
WorldClient::create(Root& root, ClientSubWorldId subWorldId, UniverseClient& universe) {
    auto binding = root.content().pin();
    auto client = std::shared_ptr<WorldClient>(new WorldClient(root, universe));
    if (auto config = client->initialize_config_(); !config)
        return std::unexpected(std::move(config.error()));
    if (auto context = universe.client_context())
        client->replication_.clientState->set_net_compatibility_rules(
            context->net_compatibility_rules());
    auto weather = ClientWeather::create(root);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    client->weather_ = std::move(*weather);
    auto initialized = client->initialize_(subWorldId, universe);
    if (!initialized) {
        auto cleared = client->close();
        if (!cleared)
            return std::unexpected(initialized.error().with_context(
                Star::format("Error rolling back client creation: {}", cleared.error().what())));
        return std::unexpected(std::move(initialized.error()));
    }
    return client;
}

std::expected<void, StarException> WorldClient::initialize_(ClientSubWorldId subWorldId,
                                                            UniverseClient& universe) {
    // client subworld, doesn't render

    universe_ = universe;

    auto result34 = clientConfig_.get<float>("idleSubWorldExpireTime");
    if (!result34)
        return std::unexpected(std::move(result34.error()));
    expiryTimer_ = GameTimer((std::move(*result34)));
    headless_ = true;

    worldState_.reset_clock();

    inWorld_ = false;
    subWorldId_ = subWorldId;

    auto result35 = LuaRoot::create(this->root());
    if (!result35)
        return std::unexpected(std::move(result35.error()));
    scripts_.lua = (std::move(*result35));
    auto result36 = clientConfig_.get<float>("luaGcPause");
    if (!result36)
        return std::unexpected(std::move(result36.error()));
    auto result37 = clientConfig_.get<float>("luaGcStepMultiplier");
    if (!result37)
        return std::unexpected(std::move(result37.error()));
    scripts_.lua->tune_auto_garbage_collection((std::move(*result36)), (std::move(*result37)));
    auto result38 = lua_bindings::make_universe_client_thread_callbacks(this->root(), universe);
    if (!result38)
        return std::unexpected(std::move(result38.error()));
    scripts_.callbacks["universe"] = (std::move(*result38));
    auto result39 =
        lua_bindings::make_celestial_callbacks(this->root(), universe.celestial_database());
    if (!result39)
        return std::unexpected(std::move(result39.error()));
    scripts_.callbacks["celestial"] = (std::move(*result39));
    scripts_.lua->add_callbacks("universe", scripts_.callbacks["universe"]);
    scripts_.lua->add_callbacks("celestial", scripts_.callbacks["celestial"]);

    collisionGenerator_.init(
        [&self = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return self.effective_collision_({x, y}, self.worldState_.tiles->tile({x, y}));
        },
        this->root().simulation_batches());

    auto batchDuration = clientConfig_.get<float>("damageNotificationBatchDuration");
    if (!batchDuration)
        return std::unexpected(std::move(batchDuration.error()));
    presentation_.damageNotificationBatchDuration = std::chrono::duration<float>(*batchDuration);

    return clear_world_();
}

WorldClient::~WorldClient() {
    if (auto closed = close(); !closed)
        EmergencyLog::error("Error closing client world during destruction: {}",
                            closed.error().what());
}

std::expected<void, StarException> WorldClient::close() {
    auto binding = services().content.pin();
    std::optional<StarException> error;
    if (auto stopped = presentation_.lighting.stop(); !stopped)
        error.emplace(std::move(stopped.error()));
    auto cleared = clear_world_();
    if (!cleared && !error)
        error.emplace(std::move(cleared.error()));
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

bool WorldClient::in_world() const {
    return inWorld_;
}

bool WorldClient::is_headless() const {
    return headless_;
}

ClientSubWorldId WorldClient::sub_world_id() const {
    return subWorldId_;
}

bool WorldClient::in_space() const {
    if (!worldState_.sky)
        return false;
    return worldState_.sky->in_space();
}

bool WorldClient::flying() const {
    if (!worldState_.sky)
        return false;
    return worldState_.sky->flying();
}

void WorldClient::set_main_player(std::shared_ptr<Player> player) {
    if (mainPlayer_ != player) {
        mainPlayer_ = std::move(player);
        replication_.requestedDrops.clear();
        presentation_.stop_alt_music(0.0f);
        if (in_world() && mainPlayer_)
            center_client_window_on_player();
    }
    sync_main_player_id_();
}

bool WorldClient::main_player_handoff_pending() const {
    return replication_.handoff_pending();
}

bool WorldClient::prepare_main_player_handoff() {
    return replication_.prepare_handoff();
}

void WorldClient::cancel_main_player_handoff() {
    replication_.drainingItemRequests = false;
}

void WorldClient::sync_main_player_id_() {
    auto id = mainPlayer_ && mainPlayer_->in_world() ? mainPlayer_->entity_id() : NULL_ENTITY_ID;
    replication_.sync_player(id);
}

bool WorldClient::main_player_dead() const {
    return in_world() && !headless_ && mainPlayer_ &&
           entity(mainPlayer_->entity_id()) != mainPlayer_;
}

std::expected<void, StarException> WorldClient::revive_main_player() {
    if (!in_world() || headless_)
        return {};
    if (main_player_dead() && !mainPlayer_->is_perma_dead()) {
        if (auto spawned = spawn_player_(mainPlayer_, playerStart_); !spawned)
            return spawned;
        sync_main_player_id_();
    }
    return revive_secondary_players_();
}

bool WorldClient::secondary_respawn_allowed_() const {
    // Own ship is a connection identity, not the currently focused player's UUID.
    return respawnInWorld_ || universe_.get().player_on_own_ship();
}

std::expected<void, StarException> WorldClient::apply_world_tech_(Player& player) const {
    if (auto parameters = worldState_.worldTemplate->world_parameters())
        return player.override_tech(parameters->overrideTech);
    return player.override_tech({});
}

std::expected<void, StarException> WorldClient::spawn_player_(std::shared_ptr<Player> const& player,
                                                              Vec2F const& footPosition) {
    if (player->in_world())
        return std::unexpected(
            with_entity_context(WorldClientException(
                                    "Cannot spawn a player that is already initialized"),
                                *player, "create"));
    auto id = worldState_.entities->reserve_entity_id();
    if (!id)
        return std::unexpected(with_entity_context(std::move(id.error()), *player, "reserveId"));

    bool const wasDead = player->is_dead();
    std::uint64_t reviveCost = 0;
    auto reject = [&](StarException error) -> std::expected<void, StarException> {
        if (player->in_world()) {
            error = with_entity_context(std::move(error), *player, "register");
            if (auto cleared = uninit_entity_with_context(*player); !cleared)
                error = error.with_related(cleared.error(), "Uninitializing rejected player");
        } else {
            error = with_entity_context(std::move(error), EntityType::Player, "spawn",
                                        {std::ref(*this), *id, EntityMode::Master});
        }
        // Revival may already have restored health before a later step failed.
        if (wasDead && !player->is_dead()) {
            if (auto restored = player->kill(); !restored)
                error =
                    error.with_related(restored.error(), "Restoring rejected player's dead state");
        }
        if (reviveCost != 0) {
            if (auto refunded = player->inventory()->add_currency("money", reviveCost); !refunded)
                error = error.with_related(refunded.error(),
                                           "Refunding rejected player's revival cost");
        }
        return std::unexpected(std::move(error));
    };

    if (wasDead) {
        auto const previousBalance = player->currency("money");
        if (auto revived = player->revive(footPosition); !revived)
            return reject(std::move(revived.error()));
        reviveCost = previousBalance - std::min(previousBalance, player->currency("money"));
    } else if (auto moved = player->move_to(footPosition); !moved) {
        return std::unexpected(with_entity_context(std::move(moved.error()), EntityType::Player,
                                                   "spawn",
                                                   {std::ref(*this), *id, EntityMode::Master}));
    }
    if (auto initialized = init_entity_with_context(*player, *this, *id, EntityMode::Master);
        !initialized)
        return reject(std::move(initialized.error()));
    if (auto added = worldState_.entities->add_entity(player); !added)
        return reject(std::move(added.error()));

    // The normal master sync publishes the create packet and subsequent deltas.
    return {};
}

std::expected<void, StarException>
WorldClient::add_secondary_player(std::shared_ptr<Player> const& player) {
    if (!in_world() || headless_ || !player || player == mainPlayer_ || player->in_world())
        return std::unexpected(WorldClientException("Cannot add a secondary player to this world"));
    if (player->is_perma_dead())
        return {};
    if (auto configured = apply_world_tech_(*player); !configured)
        return configured;
    if (player->is_dead()) {
        if (!secondary_respawn_allowed_())
            return {};
        return spawn_player_(player, playerStart_);
    }
    if (!mainPlayer_ || !mainPlayer_->in_world())
        return spawn_player_(player, playerStart_);
    auto offset = mainPlayer_->feet_offset();
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    return spawn_player_(player, mainPlayer_->position() + *offset);
}

std::expected<void, StarException> WorldClient::revive_secondary_players_() {
    bool allowed = false;
    for (auto const& player : universe_.get().secondary_players()) {
        if (player->in_world() || !player->is_dead() || player->mode_config().permadeath)
            continue;
        if (!allowed) {
            // The context identifying the new ship can arrive after WorldStart.
            if (!secondary_respawn_allowed_())
                return {};
            allowed = true;
        }
        if (auto spawned = spawn_player_(player, playerStart_); !spawned)
            return spawned;
    }
    return {};
}

bool WorldClient::respawn_in_world() const {
    return respawnInWorld_;
}

void WorldClient::set_respawn_in_world(bool respawnInWorld) {
    respawnInWorld_ = respawnInWorld;
}

std::int64_t WorldClient::latency() const {
    return replication_.latency.count();
}

std::shared_ptr<WorldTemplate const> WorldClient::current_template() const {
    return worldState_.worldTemplate;
}

void WorldClient::set_template(Json newTemplate) {
    if (!has_world_permission(WorldPermissionType::Build))
        return;
    replication_.packets.push_back(
        std::make_shared<UpdateWorldTemplatePacket>(std::move(newTemplate)));
}

std::shared_ptr<Sky const> WorldClient::current_sky() const {
    return worldState_.sky;
}

void WorldClient::timer(float delay, WorldAction worldAction) {
    if (!in_world())
        return;

    simulation_.schedule(delay, trace_timer(std::move(worldAction)));
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::closest_entity(Vec2F const& center, float radius, EntityFilter selector) const {
    if (!in_world()) {
        return {};
    }

    return worldState_.entities->closest_entity(center, radius, selector);
}

std::expected<void, StarException> WorldClient::for_all_entities(EntityCallback callback) const {
    return worldState_.entities->for_all_entities(callback);
}

std::expected<void, StarException> WorldClient::for_each_entity(RectF const& boundBox,
                                                                EntityCallback callback) const {
    if (!in_world()) {
        return {};
    }
    return worldState_.entities->for_each_entity(boundBox, callback);
}

std::expected<void, StarException>
WorldClient::for_each_status_source(RectF const& bounds, EntityCallback callback) const {
    if (!in_world())
        return {};
    return worldState_.entities->for_each_entity(bounds, callback,
                                                 EntityMap::Capability::StatusSource);
}

std::expected<void, StarException>
WorldClient::for_each_entity_line(Vec2F const& begin, Vec2F const& end,
                                  EntityCallback callback) const {
    if (!in_world()) {
        return {};
    }
    return worldState_.entities->for_each_entity_line(begin, end, callback);
}

std::expected<void, StarException>
WorldClient::for_each_entity_at_tile(Vec2I const& pos,
                                     EntityCallbackOf<TileEntity> callback) const {
    if (!in_world()) {
        return {};
    }
    return worldState_.entities->for_each_entity_at_tile(pos, callback);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::find_entity(RectF const& boundBox, EntityFilter entityFilter) const {
    if (!in_world()) {
        return {};
    }
    return worldState_.entities->find_entity(boundBox, entityFilter);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::find_entity_line(Vec2F const& begin, Vec2F const& end,
                              EntityFilter entityFilter) const {
    if (!in_world()) {
        return {};
    }
    return worldState_.entities->find_entity_line(begin, end, entityFilter);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::find_entity_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> entityFilter) const {
    if (!in_world()) {
        return {};
    }
    return worldState_.entities->find_entity_at_tile(pos, entityFilter);
}

std::expected<bool, StarException> WorldClient::tile_is_occupied(Vec2I const& pos, TileLayer layer,
                                                                 bool includeEphemeral,
                                                                 bool checkCollision) const {
    if (!in_world()) {
        return false;
    }
    return world_impl::tile_is_occupied(worldState_.tiles, worldState_.entities, pos, layer,
                                        includeEphemeral, checkCollision);
}

std::expected<CollisionKind, StarException>
WorldClient::tile_collision_kind(Vec2I const& pos) const {
    if (!in_world()) {
        return CollisionKind::Null;
    }
    return worldState_.tiles->tile(pos).get_collision();
}

CollisionKind WorldClient::effective_collision_(Vec2I const& pos, ClientTile const& tile) const {
    if (!predictedTiles_.empty()) {
        auto prediction = predictedTiles_.find_ref(worldState_.geometry().xwrap(pos));
        if (prediction && prediction->get().collision &&
            (tile.collision != CollisionKind::Null || worldState_.tiles->tile_loaded(pos)))
            return *prediction->get().collision;
    }
    return tile.collision;
}

void WorldClient::invalidate_prediction_change_(Vec2I const& pos,
                                                std::optional<CollisionKind> before,
                                                std::optional<CollisionKind> after) {
    if (before == after)
        return;
    if (auto tile = worldState_.tiles->modify_tile(pos)) {
        auto authoritative = tile->get().collision;
        if (before.value_or(authoritative) != after.value_or(authoritative))
            world_impl::invalidate_collision_cache(*worldState_.tiles,
                                                   RectI::with_size(pos, {1, 1}));
    }
}

std::expected<bool, StarException> WorldClient::collision_blocks_satisfy(
    RectI const& region,
    std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate)
    const {
    if (!in_world())
        return false;
    return world_impl::collision_blocks_satisfy(
        *worldState_.tiles, region, collisionGenerator_,
        [&self = *this](Vec2I const& pos, ClientTile const& tile) {
            return self.effective_collision_(pos, tile);
        },
        predicate);
}

std::expected<bool, StarException>
WorldClient::is_tile_connectable(Vec2I const& pos, TileLayer layer, bool tilesOnly) const {
    if (!in_world()) {
        return false;
    }

    return worldState_.tiles->tile(pos).is_connectable(layer, tilesOnly);
}

std::expected<bool, StarException>
WorldClient::point_tile_collision(Vec2F const& point, CollisionSet const& collisionSet) const {
    if (!in_world()) {
        return false;
    }

    return worldState_.tiles->tile(Vec2I(point.floor())).is_colliding(collisionSet);
}

std::expected<bool, StarException>
WorldClient::line_tile_collision(Vec2F const& begin, Vec2F const& end,
                                 CollisionSet const& collisionSet) const {
    if (!in_world()) {
        return false;
    }

    return world_impl::line_tile_collision(worldState_.geometry(), *worldState_.tiles, begin, end,
                                           collisionSet);
}

std::expected<bool, StarException> WorldClient::line_tile_collision_excluding(
    Vec2F const& begin, Vec2F const& end, Vec2I const& excludedPosition,
    Set<Vec2I> const& excludedSpaces, CollisionSet const& collisionSet) const {
    if (!in_world())
        return false;

    return world_impl::line_tile_collision_excluding(worldState_.geometry(), *worldState_.tiles,
                                                     begin, end, excludedPosition, excludedSpaces,
                                                     collisionSet);
}

std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
WorldClient::line_tile_collision_point(Vec2F const& begin, Vec2F const& end,
                                       CollisionSet const& collisionSet) const {
    if (!in_world()) {
        return {};
    }

    return world_impl::line_tile_collision_point(worldState_.geometry(), *worldState_.tiles, begin,
                                                 end, collisionSet);
}

std::expected<List<Vec2I>, StarException>
WorldClient::colliding_tiles_along_line(Vec2F const& begin, Vec2F const& end,
                                        CollisionSet const& collisionSet, int maxSize,
                                        bool includeEdges) const {
    if (!in_world()) {
        return {};
    }

    return world_impl::colliding_tiles_along_line(worldState_.geometry(), *worldState_.tiles, begin,
                                                  end, collisionSet, maxSize, includeEdges);
}

std::expected<bool, StarException>
WorldClient::rect_tile_collision(RectI const& region, CollisionSet const& collisionSet) const {
    if (!in_world()) {
        return false;
    }

    return world_impl::rect_tile_collision(worldState_.tiles, region, collisionSet);
}

LiquidLevel WorldClient::liquid_level(Vec2I const& pos) const {
    if (!in_world())
        return {};
    return worldState_.tiles->tile(pos).liquid;
}

std::expected<LiquidLevel, StarException> WorldClient::liquid_level(RectF const& region) const {
    if (!in_world()) {
        return {};
    }
    return world_impl::liquid_level(*worldState_.tiles, region);
}

std::expected<bool, StarException>
WorldClient::can_modify_tile(Vec2I const& pos, TileModification const& modification,
                             bool allowEntityOverlap) const {
    if (!in_world() || is_tile_protected(pos))
        return false;
    auto result = world_impl::validate_tile_modification(services().content.capture(),
                                                         worldState_.entities, pos, modification,
                                                         allowEntityOverlap, tileGetterFunction_);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return *result == world_impl::TileModificationValidity::Valid;
}

std::expected<TileModificationList, StarException>
WorldClient::valid_tile_modifications(TileModificationList const& modificationList,
                                      bool allowEntityOverlap) const {
    if (!has_world_permission(WorldPermissionType::Build))
        return TileModificationList{};
    return world_impl::filter_tile_modifications(services().content.capture(), worldState_.entities,
                                                 modificationList, allowEntityOverlap,
                                                 tileGetterFunction_, [this](Vec2I const& pos) {
                                                     return is_tile_protected(pos);
                                                 });
}

WorldClient::TileEditKey WorldClient::tile_edit_key_(Vec2I const& position,
                                                     TileModification const& modification) const {
    auto layer = std::visit(
        [](auto const& edit) -> std::size_t {
            if constexpr (requires { edit.layer; })
                return edit.layer == TileLayer::Foreground ? 0 : 1;
            else
                return 0;
        },
        modification);
    return {worldState_.geometry().xwrap(position), 2 * modification.index() + layer};
}

std::expected<TileModificationList, StarException>
WorldClient::apply_tile_modifications(TileModificationList const& modificationList,
                                      bool allowEntityOverlap) {
    return apply_tile_edits_(modificationList, allowEntityOverlap, mainPlayer_, {});
}

std::expected<TileModificationList, StarException>
WorldClient::apply_tile_modifications(TileModificationList const& modifications, bool allowOverlap,
                                      EntityId owner, Item const& consumed) {
    auto player = as<Player>(entity(owner));
    if (!player || !player->is_master())
        return modifications;
    return apply_tile_edits_(modifications, allowOverlap, player, std::cref(consumed));
}

std::expected<TileModificationList, StarException>
WorldClient::apply_tile_edits_(TileModificationList const& modificationList,
                               bool allowEntityOverlap, std::shared_ptr<Player> const& owner,
                               std::optional<std::reference_wrapper<Item const>> consumed) {
    if (replication_.drainingItemRequests || !has_world_permission(WorldPermissionType::Build))
        return modificationList;
    auto binding = services().content.pin();
    TileModificationList success, failures;
    std::shared_ptr<TileEditBatch const> batch;
    struct PreviousEdit {
        TileEditKey key;
        std::optional<PredictedTile> prediction;
    };
    SmallVector<PreviousEdit, 8> previousEdits;
    // Edits can touch the same wrapped tile more than once. Unwind in reverse
    // to recover its original prediction, including the expiry and liquid state.
    auto rollback = make_scope_exit([&] {
        for (auto const& [key, previous] : std::views::reverse(previousEdits)) {
            if (batch)
                replication_.pendingTileEdits.erase(key);
            auto prediction = predictedTiles_.find(key.first);
            if (prediction == predictedTiles_.end())
                continue;
            invalidate_prediction_change_(key.first, prediction->second.collision,
                                          previous ? previous->collision : std::nullopt);
            if (previous)
                prediction->second = *previous;
            else
                predictedTiles_.erase(prediction);
        }
    });

    auto tryEdit =
        [&](TileModificationList::value_type const& edit) -> std::expected<bool, StarException> {
        auto const& [position, modification] = edit;
        auto key = tile_edit_key_(position, modification);
        // A wire rejection has no request ID. Keep at most one outstanding
        // edit per field so it always refers to a single request.
        if (replication_.pendingTileEdits.contains(key) || is_tile_protected(position))
            return false;

        auto valid =
            world_impl::validate_tile_modification(binding.snapshot(), worldState_.entities,
                                                   position, modification, allowEntityOverlap,
                                                   tileGetterFunction_);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (*valid != world_impl::TileModificationValidity::Valid)
            return false;

        previousEdits.emplace_back(key, std::nullopt);
        auto predicted =
            inform_tile_prediction_(binding.snapshot(), key.first, modification,
                                    previousEdits[previousEdits.size() - 1].prediction);
        if (!predicted) {
            previousEdits.erase(previousEdits.end() - 1);
            return std::unexpected(std::move(predicted.error()));
        }
        if (!headless_) {
            if (!batch)
                batch = std::make_shared<TileEditBatch>(
                    TileEditBatch{replication_.requestSequence + 1, owner,
                                  consumed ? consumed->get().descriptor().with_count(1)
                                           : ItemDescriptor{}});
            replication_.pendingTileEdits.emplace(key, batch);
        }
        return true;
    };

    // Apply immediately so later edits see the current prediction. Compact
    // retries in place, keeping their order and reusing the same capacity.
    for (auto const& edit : modificationList) {
        auto applied = tryEdit(edit);
        if (!applied)
            return std::unexpected(std::move(applied.error()));
        (*applied ? success : failures).push_back(edit);
    }
    while (!success.empty() && !failures.empty()) {
        std::size_t retained = 0;
        for (std::size_t i = 0; i != failures.size(); ++i) {
            auto& edit = failures[i];
            auto applied = tryEdit(edit);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
            if (*applied) {
                success.push_back(std::move(edit));
            } else {
                if (retained != i)
                    failures[retained] = std::move(edit);
                ++retained;
            }
        }
        if (retained == failures.size())
            break;
        failures.resize(retained);
    }

    if (!success.empty()) {
        replication_.packets.push_back(
            std::make_shared<ModifyTileListPacket>(std::move(success), true));
        if (batch)
            replication_.requestSequence = batch->sequence;
    }
    rollback.release();

    return failures;
}

std::expected<TileModificationList, StarException>
WorldClient::replace_tiles(TileModificationList const& modificationList,
                           TileDamage const& tileDamage, bool applyDamage) {
    return replace_tile_edits_(modificationList, tileDamage, applyDamage, mainPlayer_, {});
}

std::expected<TileModificationList, StarException>
WorldClient::replace_tiles(TileModificationList const& modifications, TileDamage const& damage,
                           bool applyDamage, EntityId owner, Item const& consumed) {
    auto player = as<Player>(entity(owner));
    if (!player || !player->is_master())
        return modifications;
    return replace_tile_edits_(modifications, damage, applyDamage, player, std::cref(consumed));
}

std::expected<TileModificationList, StarException>
WorldClient::replace_tile_edits_(TileModificationList const& modificationList,
                                 TileDamage const& tileDamage, bool applyDamage,
                                 std::shared_ptr<Player> const& owner,
                                 std::optional<std::reference_wrapper<Item const>> consumed) {
    if (replication_.drainingItemRequests || !has_world_permission(WorldPermissionType::Build))
        return modificationList;
    auto binding = services().content.pin();
    if (!net_compatibility_rules().supports_tile_replacement())
        return modificationList;

    TileModificationList success, failures;
    std::shared_ptr<TileEditBatch const> batch;
    for (auto const& pair : modificationList) {
        bool valid = false;
        auto key = tile_edit_key_(pair.first, pair.second);
        if (!replication_.pendingTileEdits.contains(key) && !is_tile_protected(pair.first)) {
            auto replacement =
                world_impl::validate_tile_replacement(binding.snapshot(), pair.second);
            if (!replacement) {
                if (batch)
                    for (auto const& [position, modification] : success)
                        replication_.pendingTileEdits.erase(tile_edit_key_(position, modification));
                return std::unexpected(std::move(replacement.error()));
            }
            valid = *replacement;
        }
        if (valid) {
            if (!headless_) {
                if (!batch)
                    batch = std::make_shared<TileEditBatch>(
                        TileEditBatch{replication_.requestSequence + 1, owner,
                                      consumed ? consumed->get().descriptor().with_count(1)
                                               : ItemDescriptor{}});
                replication_.pendingTileEdits.emplace(key, batch);
            }
            success.push_back(pair);
        } else {
            failures.push_back(pair);
        }
    }

    if (!success.empty()) {
        replication_.packets.push_back(
            std::make_shared<ReplaceTileListPacket>(std::move(success), tileDamage, applyDamage));
        if (batch)
            replication_.requestSequence = batch->sequence;
    }

    return failures;
}

std::expected<bool, StarException>
WorldClient::damage_would_destroy(Vec2I const& pos, TileLayer layer,
                                  TileDamage const& tileDamage) const {
    if (!in_world()) {
        return false;
    }
    return world_impl::damage_would_destroy(services().content.capture(), *worldState_.tiles, pos,
                                            layer, tileDamage);
}

std::expected<float, StarException> WorldClient::gravity(Vec2F const& pos) const {
    if (!in_world()) {
        return 0.0f;
    }

    if (overrideGravity_) {
        return *overrideGravity_;
    }

    auto dungeonId = worldState_.tiles->tile(Vec2I::round(pos)).dungeonId;
    if (auto gravity = dungeonIdGravity_.maybe(dungeonId)) {
        return *gravity;
    }
    return current_template()->gravity();
}

std::expected<float, StarException> WorldClient::wind_level(Vec2F const& pos) const {
    if (!in_world()) {
        return 0.0f;
    }

    auto layer = worldState_.worldTemplate->weather_layer_at(Vec2I::floor(pos));
    if (!layer) {
        return std::unexpected(std::move(layer.error()));
    }
    if (!*layer || (*layer)->get().domain != weatherDomain_) {
        return world_impl::wind_level(worldState_.tiles, pos, 0.0f);
    }

    return world_impl::wind_level(worldState_.tiles, pos, weather_->wind());
}

void WorldClient::set_client_window(RectI window) {
    replication_.clientState->set_window(window);
}

void WorldClient::center_client_window_on_player(Vec2U const& windowSize) {
    set_client_window(RectI::with_center(Vec2I::floor(mainPlayer_->position()), Vec2I(windowSize)));
}

void WorldClient::center_client_window_on_player() {
    center_client_window_on_player(Vec2U(client_window().size()));
}

RectI WorldClient::client_window() const {
    return replication_.clientState->window();
}

WorldClientState& WorldClient::client_state() {
    return *replication_.clientState;
}

NetCompatibilityRules WorldClient::net_compatibility_rules() const {
    return replication_.clientState->net_compatibility_rules();
}

std::shared_ptr<VisitableWorldParameters const> WorldClient::directive_parameters_() const {
    return worldState_.worldTemplate ? worldState_.worldTemplate->world_parameters() : nullptr;
}

void WorldClient::override_gravity(float gravity) {
    overrideGravity_ = gravity;
}

void WorldClient::reset_gravity() {
    overrideGravity_ = {};
}

bool WorldClient::collision_debug() const {
    return collisionDebug_;
}

void WorldClient::set_collision_debug(bool collisionDebug) {
    collisionDebug_ = collisionDebug;
}

MessageResponseResult WorldClient::receive_message(ConnectionId fromConnection,
                                                   String const& message, JsonArray const& args) {
    auto binding = services().content.pin();
    expiryTimer_.reset();
    if (!in_world()) {
        // script contexts aren't active to handle this message
        return {};
    }
    for (auto const& entry : scripts_.contexts) {
        auto response = recover_lua_script_error(
            entry.second->handle_message(message, fromConnection == SERVER_CONNECTION_ID, args));
        if (!response || *response)
            return response;
    }
    return std::nullopt;
}

std::shared_ptr<WorldClient::ScriptComponent>
WorldClient::script_context(String const& contextName) {
    return scripts_.find(contextName);
}

std::expected<void, StarException> WorldClient::update(float dt) {
    auto binding = services().content.pin();
    auto const& content = binding.snapshot();
    expiryTimer_.tick(dt);
    if (!in_world())
        return {};

    if (!headless_) {
        if (auto revived = revive_secondary_players_(); !revived)
            return revived;
        if (auto begun = presentation_.begin_update(*worldState_.entities, dt); !begun)
            return begun;
    }

    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    expire_predictions_(std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500)));
    if (!headless_) {
        if (auto published = replication_.publish_broadcast_key(mainPlayer_); !published)
            return published;
    }

    auto triggeredActions = simulation_.begin_tick(worldState_, dt, [&](double now) {
        replication_.interpolation.update(now);
    });
    TickContext tick(worldState_.current_step(), content.publication(), dt);
    auto& toRemove = tick.scratch.removals;
    RectI particleRegion;
    using P = TickPhase;
    static constexpr auto GRAPH =
        world_graph({P::Timers, P::Entities, P::Scripts, P::Damage, P::Environment, P::Effects,
                     P::Removal, P::Replies, P::Replication, P::Finish});
    return executor_.execute(GRAPH, tick, [&](P phase) -> std::expected<void, StarException> {
        switch (phase) {
            case P::Timers:
                {
                    if (!triggeredActions.empty()) {
                        auto const world = worldState_.entities;
                        for (auto const& action : triggeredActions) {
                            if (auto triggered = action(*this); !triggered)
                                return triggered;
                            // A callback may close or replace the world, including the rest of this batch.
                            if (worldState_.entities != world) {
                                tick.interrupt();
                                return {};
                            }
                        }
                    }

                    return {};
                }
            case P::Entities:
                {
                    return update_entities_(dt, toRemove, particleRegion);
                }
            case P::Scripts:
                {
                    return scripts_.update(dt);
                }
            case P::Damage:
                {
                    if (auto updated = damageManager_->update(dt); !updated)
                        return updated;
                    return handle_damage_notifications_(content);
                }
            case P::Environment:
                {
                    if (!headless_) {
                        presentation_.windTime.begin_update(worldState_.sky->epoch_time());
                        worldState_.sky->begin_update();
                    }
                    if (auto updated = worldState_.sky->update(dt); !updated)
                        return updated;
                    return weather_->update(dt);
                }
            case P::Effects:
                {
                    if (headless_)
                        return {};
                    return update_effects_(content, *assets, dt, particleRegion, toRemove);
                }
            case P::Removal:
                {
                    if (auto removed =
                            EntityCommands::destroy_batch(worldState_.entities->registry(),
                                                          toRemove,
                                                          [&](EntityId id) {
                                                              return retire_entity_(id, true);
                                                          });
                        !removed)
                        return removed;
                    if (!presentation_.detachedProjectileEffects.empty()) {
                        if (auto detached = collect_detached_projectile_effects_(); !detached)
                            return detached;
                    }
                    if (!headless_)
                        sync_main_player_id_();
                    return {};
                }
            case P::Replies:
                {
                    if (replication_.pending_replies()) {
                        auto const world = worldState_.entities;
                        if (auto drained = replication_.drain_replies(services().logger); !drained)
                            return drained;
                        // Progress may have stopped the world or replaced it before returning.
                        if (!inWorld_ || worldState_.entities != world)
                            tick.interrupt();
                    }

                    return {};
                }
            case P::Replication:
                {
                    return replication_.queue_updates(content, worldState_, clientConfig_,
                                                      damageManager_, dt);
                }
            case P::Finish:
                {
                    services().logMap.set(Star::format("client_{}_ping", subWorldId_),
                                          replication_.latency.count());
                    if (auto finished = finish_sectors_(); !finished)
                        return finished;
                    if (headless_)
                        return {};
                    return presentation_.finish_update(*worldState_.entities,
                                                       worldState_.geometry(), dt,
                                                       root().simulation_batches());
                }
            default:
                std::unreachable();
        }
    });
}

void WorldClient::expire_predictions_(PredictedTile::Time now) {
    auto const expireTime = std::min(replication_.latency + std::chrono::milliseconds(800),
                                     std::chrono::milliseconds(2000));
    auto& spatialLog = root().spatial_logger();
    Star::erase_if(predictedTiles_, [&](auto&& pair) {
        auto& [position, p] = pair;
        if (spatialLog.observed()) {
            auto latest = p.time;
            if (p.foregroundPaint)
                latest = std::max(latest, p.foregroundPaint->time);
            if (p.backgroundPaint)
                latest = std::max(latest, p.backgroundPaint->time);
            float expiry = std::chrono::duration<float, std::milli>(now - latest) / expireTime;
            auto center = Vec2F(position) + Vec2F::filled(0.5f);
            auto size = Vec2F::filled(0.875f - expiry * 0.875f);
            spatialLog.log_poly("world", PolyF(RectF::with_center(center, size)),
                                Color::PALETTE_CYAN.mix(Color::PALETTE_RED, expiry).to_rgba());
        }
        if (p.foregroundPaint && now - p.foregroundPaint->time >= expireTime)
            p.foregroundPaint.reset();
        if (p.backgroundPaint && now - p.backgroundPaint->time >= expireTime)
            p.backgroundPaint.reset();
        if (p.time != PredictedTile::Time{} && now - p.time >= expireTime) {
            invalidate_prediction_change_(position, p.collision, {});
            if (!p.foregroundPaint && !p.backgroundPaint)
                return true;
            PredictedTile preserved{};
            preserved.backgroundPaint = p.backgroundPaint;
            preserved.foregroundPaint = p.foregroundPaint;
            p = std::move(preserved);
        }
        return !p;
    });
}

std::expected<void, StarException>
WorldClient::update_entities_(float dt, std::pmr::vector<EntityHandle>& toRemove,
                              RectI& particleRegion) {
    List<EntityId> clientPresenceEntities;
    auto result160 = worldState_.entities->update_by_type(
        [&, &self = *this](EntityHandle handle, std::shared_ptr<Entity> const& entity)
            -> std::expected<void, StarException> {
            auto updated =
                ActorSystem::update_registered(self.worldState_.entities->registry(), handle,
                                               *entity, dt, self.worldState_.current_step());
            if (!updated) {
                if (entity->is_master())
                    return updated;  // EntityMap attaches the failing update's origin.
                auto logged =
                    self.report_entity_failure_(with_entity_context(std::move(updated.error()),
                                                                    *entity, "update"),
                                                false);
                if (!logged)
                    return logged;
            }

            if (!self.worldState_.entities->contains(handle))
                return {};
            {
                auto result159 = entity->should_destroy();
                if (!result159)
                    return std::unexpected(with_entity_context(std::move(result159.error()),
                                                               *entity, "shouldDestroy"));
                if ((std::move(*result159)) && entity->entity_mode() == EntityMode::Master) {
                    toRemove.push_back(handle);
                }
            }
            if (entity->is_master() &&
                entity->client_entity_mode() == ClientEntityMode::ClientPresenceMaster) {
                clientPresenceEntities.push_back(entity->entity_id());
            }
            return {};
        },
        EntityMap::MotionUpdate{dt, root().simulation_batches().shared_world(),
                                worldState_.geometry()});
    if (!result160)
        return std::unexpected(std::move(result160.error()));
    if (headless_) {
        if (worldState_.entities->size() > 0) {
            expiryTimer_.reset();
        } else if (expiryTimer_.ready()) {
            // world has had no entities and isn't being used, destroy it
            request_destroy();
        }
    }

    if (!headless_) {
        auto const clientWindow = replication_.clientState->window();
        auto const center = RectF(clientWindow).center();
        worldState_.sky->set_altitude(center[1]);
        auto result161 = clientConfig_.get<std::int64_t>("particleRegionPadding");
        if (!result161)
            return std::unexpected(std::move(result161.error()));
        particleRegion = clientWindow.padded((std::move(*result161)));
        // Weather generation is layer-scoped, but the particle manager also owns
        // particles from entities, materials, and effects and must retain the full
        // client region.
        RectI weatherParticleRegion;
        if (!clientWindow.is_empty()) {
            auto layer = worldState_.worldTemplate->weather_layer_at(Vec2I::floor(center));
            if (!layer)
                return std::unexpected(std::move(layer.error()));
            if (*layer && (*layer)->get().domain == weatherDomain_) {
                auto const& weatherLayer = (*layer)->get();
                weatherParticleRegion =
                    RectI(particleRegion.x_min(),
                          std::max(particleRegion.y_min(), weatherLayer.minHeight),
                          particleRegion.x_max(),
                          std::min(particleRegion.y_max(), weatherLayer.maxHeight));
            }
        }
        weather_->set_visible_region(weatherParticleRegion);
    }
    replication_.clientState->set_client_presence_entities(std::move(clientPresenceEntities));
    return {};
}

std::expected<void, StarException> WorldClient::update_effects_(
    ContentSnapshot const& content, std::shared_ptr<Assets const> const& assets, float dt,
    RectI const& particleRegion, std::pmr::vector<EntityHandle> const& toRemove) {
    if (auto updated = presentation_.update_flicker(assets, services().random); !updated)
        return updated;
    double parallaxEpoch = worldState_.sky->epoch_time();
    auto weatherDomain = current_weather_domain_();
    if (!weatherDomain)
        return std::unexpected(std::move(weatherDomain.error()));
    bool const weatherInDomain = weatherDomain->get() == weatherDomain_;
    presentation_.windTime.update(parallaxEpoch, weatherInDomain ? weather_->wind() : 0.0f);

    if (auto requested = replication_.request_drops(worldState_, clientConfig_, mainPlayer_);
        !requested)
        return requested;
    if (auto sparked = spark_damaged_blocks_(content); !sparked)
        return sparked;
    presentation_.particles->add_particles(weather_->pull_new_particles());
    if (auto updated = presentation_.particles->update(dt, RectF(particleRegion), weather_->wind());
        !updated)
        return updated;
    auto directives = directive_parameters_();
    if (auto collected = collect_entity_events_(toRemove, directives); !collected)
        return collected;
    if (!presentation_.detachedPlantEffects.empty()) {
        if (auto detached = collect_detached_plant_effects_(); !detached)
            return detached;
    }
    return presentation_.update_audio(*assets, worldState_, *weather_, mainPlayer_,
                                      environment_biome_track_position_(), weatherInDomain);
}

std::expected<void, StarException> WorldClient::finish_sectors_() {
    // Remove active sectors that are outside of the current monitoring region
    Set<ClientTileSectorArray::Sector> neededSectors;
    for (auto const& monitoredRegion :
         replication_.clientState->monitoring_regions(*worldState_.entities)) {
        if (auto result =
                worldState_.tiles->append_valid_sectors(monitoredRegion.padded(WORLD_SECTOR_SIZE),
                                                        neededSectors);
            !result)
            return result;
    }

    auto loadedCount = worldState_.tiles->loaded_sector_count();
    auto obsolete = worldState_.tiles->loaded_sectors_if(
        [&](auto const& sector) { return !neededSectors.contains(sector); });
    for (auto const& sector : obsolete) {
        worldState_.tiles->unload_sector(sector);
        world_impl::invalidate_collision_cache(*worldState_.tiles,
                                               worldState_.tiles->sector_region(sector));
    }

    if (collisionDebug_) {
        auto result196 = render_collision_debug_();
        if (!result196)
            return std::unexpected(std::move(result196.error()));
    }

    services().logMap.set(Star::format("client_{}_entities", subWorldId_),
                          worldState_.entities->size());
    services().logMap.set(Star::format("client_{}_sectors", subWorldId_),
                          Star::to_string(loadedCount));
    services().logMap.set(Star::format("client_{}_lua_mem", subWorldId_),
                          scripts_.lua->lua_memory_usage());
    return {};
}

ConnectionId WorldClient::connection() const {
    // World methods requiring a connection are only used after world start.
    return worldState_.connection();
}

OperationOrigin WorldClient::connection_origin(ConnectionId clientId) const {
    return replication_.origin.connection() == clientId ? replication_.origin : OperationOrigin{};
}

WorldGeometry WorldClient::geometry() const {
    return worldState_.geometry();
}

std::uint64_t WorldClient::current_step() const {
    return worldState_.current_step();
}

WorldSnapshot WorldClient::snapshot() const {
    return worldState_.snapshot();
}

MaterialId WorldClient::material(Vec2I const& pos, TileLayer layer) const {
    if (!in_world())
        return NULL_MATERIAL_ID;
    return worldState_.tiles->tile(pos).material(layer);
}

MaterialHue WorldClient::material_hue_shift(Vec2I const& position, TileLayer layer) const {
    if (!in_world())
        return MaterialHue();
    auto const& tile = worldState_.tiles->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundHueShift : tile.backgroundHueShift;
}

ModId WorldClient::mod(Vec2I const& pos, TileLayer layer) const {
    if (!in_world())
        return NO_MOD_ID;
    return worldState_.tiles->tile(pos).mod(layer);
}

MaterialHue WorldClient::mod_hue_shift(Vec2I const& position, TileLayer layer) const {
    if (!in_world())
        return MaterialHue();
    auto const& tile = worldState_.tiles->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundModHueShift : tile.backgroundModHueShift;
}

MaterialColorVariant WorldClient::color_variant(Vec2I const& position, TileLayer layer) const {
    if (!in_world())
        return MaterialColorVariant();
    auto const& tile = worldState_.tiles->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundColorVariant
                                          : tile.backgroundColorVariant;
}

std::shared_ptr<Entity> WorldClient::entity(EntityId entityId) const {
    if (!in_world())
        return {};

    return worldState_.entities->entity(entityId);
}

std::optional<EntityDamageTeam> WorldClient::entity_damage_team(EntityId id) const {
    if (!in_world())
        return {};
    return worldState_.entities->damage_team(id);
}

std::expected<void, StarException> WorldClient::for_each_actor(std::optional<RectF> const& bounds,
                                                               EntityCallback callback,
                                                               ActorFilter filter) const {
    if (!in_world())
        return {};
    return worldState_.entities->for_each_actor(bounds, callback, filter);
}

std::expected<void, StarException> WorldClient::add_entity(std::shared_ptr<Entity> const& entity,
                                                           EntityId entityId) {
    auto binding = services().content.pin();
    if (!entity)
        return {};
    if (!in_world())
        return std::unexpected(
            with_entity_context(WorldClientException(
                                    "Cannot add an entity outside an active world"),
                                *entity, "create"));
    if (!has_world_permission(WorldPermissionType::Build) && is<TileEntity>(entity))
        return std::unexpected(
            with_entity_context(WorldClientException("Building is not permitted in this world"),
                                *entity, "create"));
    if (entity->client_entity_mode() != ClientEntityMode::ClientSlaveOnly) {
        if (entity->maybe_world())
            return std::unexpected(
                with_entity_context(WorldClientException(
                                        "Cannot add an entity that is already initialized"),
                                    *entity, "create"));
        auto reserved = worldState_.entities->reserve_entity_id(entityId);
        if (!reserved)
            return std::unexpected(
                with_entity_context(std::move(reserved.error()), entity->entity_type(), "reserveId",
                                    {std::ref(*this), entityId, EntityMode::Master}));
        auto reject = [&](StarException error) -> std::expected<void, StarException> {
            error = with_entity_context(std::move(error), *entity, "register");
            if (auto cleared = uninit_entity_with_context(*entity); !cleared)
                error = std::move(error).with_related(cleared.error(),
                                                      "Error uninitializing rejected entity");
            return std::unexpected(std::move(error));
        };
        if (auto initialized =
                init_entity_with_context(*entity, *this, *reserved, EntityMode::Master);
            !initialized)
            return reject(std::move(initialized.error()));
        if (auto added = worldState_.entities->add_entity(entity); !added)
            return reject(std::move(added.error()));
        ClientReplication::Births births{binding.snapshot(), {}};
        auto handle = worldState_.entities->handle(*reserved);
        if (auto notified = replication_.notify_create(handle, entity, births); !notified) {
            if (!worldState_.entities->remove_entity(handle))
                return notified;
            return reject(std::move(notified.error()));
        }
        return {};
    }
    auto factory = binding.snapshot().get<EntityFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto rules = replication_.clientState->net_compatibility_rules();
    auto store = (*factory)->net_store_entity(entity, rules);
    if (!store)
        return std::unexpected(with_entity_context(std::move(store.error()), *entity, "netStore"));
    auto state = entity->write_net_state(0, rules);
    if (!state)
        return std::unexpected(
            with_entity_context(std::move(state.error()), *entity, "firstNetState"));
    // Without a spawn acknowledgement, queueing is the commit point for this client.
    replication_.packets.push_back(std::make_shared<SpawnEntityPacket>(entity->entity_type(),
                                                                       std::move(*store),
                                                                       std::move(state->first)));
    return {};
}

std::expected<TileDamageResult, StarException>
WorldClient::damage_tiles(List<Vec2I> const& pos, TileLayer layer, Vec2F const& sourcePosition,
                          TileDamage const& tileDamage, std::optional<EntityId> sourceEntity) {
    if (!has_world_permission(WorldPermissionType::Build))
        return TileDamageResult::None;

    // Collect occupied tiles before separating protected tiles.
    List<Vec2I> occupied;
    for (auto const& position : pos) {
        auto isOccupied = tile_is_occupied(position, layer, true, false);
        if (!isOccupied)
            return std::unexpected(std::move(isOccupied.error()));
        if (*isOccupied)
            occupied.push_back(position);
    }
    List<Vec2I> toDing;
    List<Vec2I> toDamage;
    std::ranges::partition_copy(occupied, std::back_inserter(toDing), std::back_inserter(toDamage),
                                [&self = *this](Vec2I position) {
                                    return self.is_tile_protected(position);
                                });

    if (toDamage.size() + toDing.size() == 0)
        return TileDamageResult::None;

    auto res = TileDamageResult::None;

    if (toDing.size()) {
        auto dingDamage = tileDamage;
        dingDamage.type = TileDamageType::Protected;
        replication_.packets.push_back(
            std::make_shared<DamageTileGroupPacket>(std::move(toDing), layer, sourcePosition,
                                                    dingDamage, std::optional<EntityId>()));
        res = TileDamageResult::Protected;
    }

    if (toDamage.size()) {
        replication_.packets.push_back(
            std::make_shared<DamageTileGroupPacket>(std::move(toDamage), layer, sourcePosition,
                                                    tileDamage, sourceEntity));
        res = TileDamageResult::Normal;
    }

    return res;
}

DungeonId WorldClient::dungeon_id(Vec2I const& pos) const {
    if (!in_world())
        return NO_DUNGEON_ID;

    return worldState_.tiles->tile(pos).dungeonId;
}

std::expected<bool, StarException> WorldClient::collect_liquid(List<Vec2I> const& tilePositions,
                                                               LiquidId liquidId,
                                                               std::optional<EntityId> collector) {
    // The protocol sends an anonymous GiveItem result to the connection.
    if (replication_.drainingItemRequests || !has_world_permission(WorldPermissionType::Build) ||
        (collector && *collector != replication_.clientState->player_id()))
        return false;

    auto binding = services().content.pin();
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto bucketSize = load_liquid_bucket_size(**assets);
    if (!bucketSize)
        return std::unexpected(std::move(bucketSize.error()));

    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto setRemainder = [this, now](Vec2I const& pos, LiquidLevel level) {
        auto& prediction = predictedTiles_[pos];
        prediction.time = now;
        prediction.liquidRemainder = level;
        prediction.liquidDelta.reset();
    };
    float nextUnit = *bucketSize;
    SmallVector<Vec2I, 8> pendingTiles;
    for (auto const& pos : tilePositions) {
        auto wrappedPos = worldState_.geometry().xwrap(pos);
        if (is_tile_protected(wrappedPos))
            continue;
        auto liquid = worldState_.tiles->tile(wrappedPos).liquid;
        if (auto prediction = predictedTiles_.find_ref(wrappedPos))
            liquid = prediction->get().effective_liquid(liquid);
        if (liquid.liquid != liquidId)
            continue;

        if (liquid.level >= nextUnit) {
            liquid.drain(nextUnit);
            nextUnit = *bucketSize;
            // A partial bucket does not drain any tile. Once full, clear the
            // contributors in input order, including the current tile if repeated.
            for (auto const& pendingPos : pendingTiles) {
                if (pendingPos == wrappedPos)
                    liquid = {};
                else
                    setRemainder(pendingPos, {});
            }
            setRemainder(wrappedPos, liquid);
            pendingTiles.clear();
        }

        if (liquid.level > 0) {
            nextUnit -= liquid.level;
            pendingTiles.push_back(wrappedPos);
        }
    }

    replication_.packets.push_back(std::make_shared<CollectLiquidPacket>(tilePositions, liquidId));
    if (!headless_)
        ++replication_.requestSequence;
    return true;
}

bool WorldClient::has_world_permission(WorldPermissionType permission) const {
    if (!in_world())
        return false;
    return permissions_.allows(permission) || (!headless_ && mainPlayer_->is_admin());
}

bool WorldClient::is_tile_protected(Vec2I const& pos) const {
    if (!has_world_permission(WorldPermissionType::Build))
        return true;

    auto const& tile = worldState_.tiles->tile(pos);
    return protectedDungeonIds_.contains(tile.dungeonId);
}

void WorldClient::set_tile_protection_(DungeonId dungeonId, bool isProtected) {
    if (isProtected) {
        protectedDungeonIds_.add(dungeonId);
    } else {
        protectedDungeonIds_.remove(dungeonId);
    }
}

std::expected<std::shared_ptr<InteractiveEntity>, StarException>
WorldClient::get_interactive_in_range(Vec2F const& targetPosition, Vec2F const& sourcePosition,
                                      float maxRange) const {
    if (!in_world()) {
        return {};
    }
    return world_impl::get_interactive_in_range(worldState_.geometry(), worldState_.entities,
                                                targetPosition, sourcePosition, maxRange);
}

std::expected<bool, StarException> WorldClient::can_reach_entity(Vec2F const& position,
                                                                 float radius,
                                                                 EntityId targetEntity,
                                                                 bool preferInteractive) const {
    if (!in_world()) {
        return false;
    }
    return world_impl::can_reach_entity(worldState_.geometry(), *worldState_.tiles,
                                        *worldState_.entities, position, radius, targetEntity,
                                        preferInteractive);
}

std::expected<void, StarException>
WorldClient::initialize_world_(ContentSnapshot const& content,
                               WorldStartPacket const& startPacket) {
    auto result251 = clear_world_();
    if (!result251)
        return std::unexpected(std::move(result251.error()));
    replication_.packets.push_back(std::make_shared<WorldStartAcknowledgePacket>());

    auto result252 = content.get<Assets>();
    if (!result252)
        return std::unexpected(std::move(result252.error()));
    auto assets = (std::move(*result252));
    if (auto configured =
            replication_.configure(root(), clientConfig_, startPacket.localInterpolationMode);
        !configured)
        return configured;
    worldState_.set_connection(startPacket.clientId);
    auto result257 = connection_entity_space(startPacket.clientId);
    if (!result257)
        return std::unexpected(std::move(result257.error()));
    auto entitySpace = (std::move(*result257));
    replication_.origin = OperationOrigin::client(startPacket.clientId);
    auto result258 = WorldTemplate::create(this->root(), startPacket.templateData);
    if (!result258)
        return std::unexpected(std::move(result258.error()));
    worldState_.worldTemplate = (std::move(*result258));
    worldState_.entities = std::make_shared<EntityMap>(worldState_.worldTemplate->size(),
                                                       entitySpace.first, entitySpace.second);
    worldState_.tiles = std::make_shared<ClientTileSectorArray>(worldState_.worldTemplate->size());
    tileGetterFunction_ = [&self = *this, tile = ClientTile()](Vec2I pos) mutable
        -> std::expected<std::reference_wrapper<ClientTile const>, StarException> {
        if (!self.predictedTiles_.empty()) {
            if (auto p = self.predictedTiles_.find_ref(self.worldState_.geometry().xwrap(pos))) {
                p->get().apply(tile = self.worldState_.tiles->tile(pos));
                tile.liquid = p->get().effective_liquid(tile.liquid);
                return std::cref(tile);
            }
        }
        return std::cref(self.worldState_.tiles->tile(pos));
    };
    damageManager_ =
        std::make_shared<DamageManager>(*this, *worldState_.entities, startPacket.clientId);
    playerStart_ = startPacket.playerRespawn;
    respawnInWorld_ = startPacket.respawnInWorld;
    auto result259 = startPacket.worldProperties.opt<JsonObject>();
    if (!result259)
        return std::unexpected(std::move(result259.error()));
    worldProperties_ = (std::move(*result259)).value_or(JsonObject{});
    dungeonIdGravity_ = startPacket.dungeonIdGravity;
    dungeonIdBreathable_ = startPacket.dungeonIdBreathable;
    protectedDungeonIds_ = startPacket.protectedDungeonIds;
    permissions_ = net_compatibility_rules().supports_world_permissions() ? startPacket.permissions
                                                                          : WorldPermissions{};

    worldState_.set_geometry(WorldGeometry(worldState_.worldTemplate->size()));

    presentation_.particles =
        std::make_shared<ParticleManager>(this->root(), worldState_.geometry(), worldState_.tiles);

    if (auto result = setup_force_regions_(*assets); !result)
        return std::unexpected(std::move(result.error()));

    auto result261 = Sky::create(this->root());
    if (!result261)
        return std::unexpected(std::move(result261.error()));
    worldState_.sky = (std::move(*result261));
    auto result262 =
        worldState_.sky->read_update(startPacket.skyData,
                                     replication_.clientState->net_compatibility_rules());
    if (!result262)
        return std::unexpected(std::move(result262.error()));

    weather_->setup(worldState_.geometry(),
                    [&self = *this](Vec2I const& pos) -> std::expected<bool, StarException> {
                        auto const& tile = self.worldState_.tiles->tile(pos);
                        return !is_real_material(tile.background) &&
                               !is_solid_colliding(tile.get_collision());
                    });
    {
        auto result263 =
            worldState_.worldTemplate->weather_layer_at(Vec2I::floor(startPacket.playerStart));
        if (!result263)
            return std::unexpected(std::move(result263.error()));
        if (auto layer = (std::move(*result263))) {
            weatherDomain_ = layer->get().domain;
        }
    }
    auto result264 = weather_->read_update(startPacket.weatherData,
                                           replication_.clientState->net_compatibility_rules());
    if (!result264)
        return std::unexpected(std::move(result264.error()));

    auto result265 = this->root().configuration();
    if (!result265)
        return std::unexpected(std::move(result265.error()));
    auto result266 = (std::move(*result265))->get("monochromeLighting");
    if (!result266)
        return std::unexpected(std::move(result266.error()));
    auto result267 = (std::move(*result266)).as<bool>();
    if (!result267)
        return std::unexpected(std::move(result267.error()));
    auto result269 = assets->json("/lighting.config:lighting");
    if (!result269)
        return std::unexpected(std::move(result269.error()));
    // Validate configuration by applying through calculator (includes brightnessLimit)
    auto result270 = presentation_.gatherLighting.calculator.set_parameters(*result269);
    if (!result270)
        return std::unexpected(std::move(result270.error()));
    auto result271 = assets->json("/lighting.config:intensity");
    if (!result271)
        return std::unexpected(std::move(result271.error()));
    auto result272 = lightIntensityCalculator_.set_parameters((std::move(*result271)));
    if (!result272)
        return std::unexpected(std::move(result272.error()));

    inWorld_ = true;
    if (!headless_) {
        if (auto configured = apply_world_tech_(*mainPlayer_); !configured)
            return configured;
        if (!mainPlayer_->is_dead()) {
            if (auto spawned = spawn_player_(mainPlayer_, startPacket.playerStart); !spawned)
                return spawned;
        } else if (auto moved = mainPlayer_->move_to(startPacket.playerStart); !moved) {
            return moved;
        }
        sync_main_player_id_();

        for (auto const& player : universe_.get().secondary_players()) {
            if (player->is_perma_dead())
                continue;
            if (auto configured = apply_world_tech_(*player); !configured)
                return configured;
            if (!player->is_dead()) {
                if (auto spawned = spawn_player_(player, startPacket.playerStart); !spawned)
                    return spawned;
            }
        }
        if (auto revived = revive_secondary_players_(); !revived)
            return revived;

        // Auto reposition the client window on the player when the main player
        // changes position.
        center_client_window_on_player();
    }
    // script contexts for both kinds of worlds
    {
        auto result279 = clientConfig_.get<JsonObject>("worldScriptContexts");
        if (!result279)
            return std::unexpected(std::move(result279.error()));
        for (auto&& p : (std::move(*result279))) {
            auto scriptComponent = std::make_shared<ScriptComponent>(this->root());
            auto result280 = p.second.as<JsonArray>();
            if (!result280)
                return std::unexpected(std::move(result280.error()));
            auto result281 = json_decode<StringList>((std::move(*result280)));
            if (!result281)
                return std::unexpected(std::move(result281.error()));
            auto result282 = scriptComponent->set_scripts((std::move(*result281)));
            if (!result282)
                return std::unexpected(std::move(result282.error()));

            scripts_.contexts.set(p.first, scriptComponent);
            auto result283 = recover_lua_script_error(scriptComponent->init(*this));
            if (!result283)
                return std::unexpected(std::move(result283.error()));
        }
    }
    {
        auto result284 =
            clientConfig_.get<JsonObject>(headless_ ? std::string_view("subWorldScriptContexts")
                                                    : std::string_view("mainWorldScriptContexts"));
        if (!result284)
            return std::unexpected(std::move(result284.error()));
        for (auto&& p : (std::move(*result284))) {
            if (scripts_.contexts.contains(p.first)) {
                auto result285 =
                    services().logger.error("World script context {} is already defined!", p.first);
                if (!result285)
                    return std::unexpected(std::move(result285.error()));
                continue;
            }
            auto scriptComponent = std::make_shared<ScriptComponent>(this->root());
            auto result286 = p.second.as<JsonArray>();
            if (!result286)
                return std::unexpected(std::move(result286.error()));
            auto result287 = json_decode<StringList>((std::move(*result286)));
            if (!result287)
                return std::unexpected(std::move(result287.error()));
            auto result288 = scriptComponent->set_scripts((std::move(*result287)));
            if (!result288)
                return std::unexpected(std::move(result288.error()));

            scripts_.contexts.set(p.first, scriptComponent);
            auto result289 = recover_lua_script_error(scriptComponent->init(*this));
            if (!result289)
                return std::unexpected(std::move(result289.error()));
        }
    }
    return {};
}

std::expected<void, StarException> WorldClient::init_world_(ContentSnapshot const& content,
                                                            WorldStartPacket const& startPacket) {
    if (!headless_) {
        auto const context = mainPlayer_->client_context();
        if (!context || context->connection_id() != startPacket.clientId)
            return std::unexpected(
                WorldClientException("WorldStart client ID does not match ConnectSuccess"));
    }
    auto initialized = initialize_world_(content, startPacket);
    if (!initialized) {
        auto cleared = clear_world_();
        if (!cleared)
            return std::unexpected(initialized.error().with_context(
                Star::format("Error rolling back world initialization: {}",
                             cleared.error().what())));
    }
    return initialized;
}

std::expected<void, StarException> WorldClient::clear_world_() {
    presentation_.lighting.reset();
    reset_presentation();
    presentation_.detachedPlantEffects.clear();
    entityExceptionsLogged_.clear();
    replication_.broadcastVerifiers.clear();
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result) {
            if (error)
                *error =
                    error->with_context(Star::format("Additional client world cleanup failure: {}",
                                                     result.error().what()));
            else
                error.emplace(std::move(result.error()));
        }
    };
    for (auto const& effects : presentation_.detachedProjectileEffects)
        remember(uninit_entity_with_context(*effects.source));
    presentation_.detachedProjectileEffects.clear();
    for (auto&& p : scripts_.contexts)
        remember(recover_lua_script_error(p.second->invoke("preUninit")));
    if (worldState_.entities) {
        for (auto entityId : worldState_.entities->entity_ids()) {
            auto handle = worldState_.entities->handle(entityId);
            remember(retire_entity_(entityId, false));
            // A failed final net snapshot must not leave an initialized entity attached.
            if (auto entity = worldState_.entities->remove_entity(handle))
                remember(uninit_entity_with_context(*entity));
        }
    }
    scripts_.uninit(remember);

    worldState_.reset_clock();
    worldState_.set_connection(SERVER_CONNECTION_ID);
    replication_.origin = {};
    inWorld_ = false;
    simulation_.clear();
    replication_.reset_stream();

    damageManager_.reset();
    worldState_.entities.reset();
    worldState_.worldTemplate.reset();
    centralStructure_ = {};
    worldProperties_.clear();

    worldState_.tiles.reset();
    predictedTiles_.clear();
    presentation_.damagedBlocks.clear();

    presentation_.damageNumbers.clear();

    presentation_.particles.reset();

    worldState_.sky.reset();

    presentation_.clear_parallax();
    weatherDomain_.reset();
    if (weather_)
        remember(weather_->clear());
    presentation_.parallaxFadeTimer.set_done();

    replication_.reset_focus();
    presentation_.clear_audio();
    replication_.cancel_pending(remember);

    forceRegions_.clear();

    expiryTimer_.reset();
    requestedDestroy_ = false;
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException>
WorldClient::give_player_item_(Player& player, std::shared_ptr<Item> item, bool silent) {
    auto remainder = player.pickup_items(item, silent);
    if (!remainder)
        return std::unexpected(std::move(remainder.error()));
    if (!*remainder)
        return {};
    auto drop =
        ItemDrop::create_randomized_drop(root(), (*remainder)->descriptor(), player.position());
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    return add_entity(*drop, NULL_ENTITY_ID);
}

List<EntityId> WorldClient::entity_ids() const {
    return worldState_.entities->entity_ids();
}

Vec2I WorldClient::environment_biome_track_position_() const {
    if (!in_world())
        return {};

    auto pos = Vec2I::floor(replication_.clientState->window_center());
    return {worldState_.geometry().xwrap(pos[0]), pos[1]};
}

std::expected<std::reference_wrapper<std::optional<String> const>, StarException>
WorldClient::current_weather_domain_() const {
    static constexpr std::optional<String> NO_DOMAIN;
    if (!worldState_.worldTemplate)
        return std::cref(NO_DOMAIN);

    if (replication_.clientState->window().is_empty())
        return std::cref(weatherDomain_);

    auto layer = worldState_.worldTemplate->weather_layer_at(
        Vec2I::floor(replication_.clientState->window_center()));
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    return std::cref(*layer ? (*layer)->get().domain : NO_DOMAIN);
}

std::expected<std::shared_ptr<Biome const>, StarException>
WorldClient::main_environment_biome_() const {
    if (!in_world()) {
        return {};
    }

    Vec2I pos = environment_biome_track_position_();
    return worldState_.worldTemplate->environment_biome(pos[0], pos[1]);
}

std::expected<float, StarException> WorldClient::light_level(Vec2F const& pos) const {
    if (!in_world()) {
        return 0.0f;
    }
    return world_impl::light_level(services().content.capture(), worldState_.tiles,
                                   worldState_.entities, worldState_.geometry(),
                                   worldState_.worldTemplate, worldState_.sky,
                                   lightIntensityCalculator_, pos);
}

std::expected<bool, StarException> WorldClient::breathable(Vec2F const& pos) const {
    if (!in_world()) {
        return true;
    }

    return world_impl::breathable(*this, worldState_.tiles, dungeonIdBreathable_,
                                  worldState_.worldTemplate, pos);
}

std::expected<float, StarException> WorldClient::threat_level() const {
    if (!in_world()) {
        return 0.0f;
    }
    return worldState_.worldTemplate->threat_level();
}

std::expected<StringList, StarException>
WorldClient::environment_status_effects(Vec2F const& pos) const {
    if (!in_world()) {
        return {};
    }

    return worldState_.worldTemplate->environment_status_effects(std::floor(pos[0]),
                                                                 std::floor(pos[1]));
}

std::expected<StringList, StarException>
WorldClient::weather_status_effects(Vec2F const& pos) const {
    if (!in_world()) {
        return {};
    }

    if (!weather_->status_effects().empty()) {
        {
            auto result302 = exposed_to_weather(pos);
            if (!result302)
                return std::unexpected(std::move(result302.error()));
            if ((std::move(*result302))) {
                return weather_->status_effects();
            }
        }
    }

    return {};
}

std::expected<bool, StarException> WorldClient::exposed_to_weather(Vec2F const& pos) const {
    if (!in_world()) {
        return false;
    }
    auto layer = worldState_.worldTemplate->weather_layer_at(Vec2I::floor(pos));
    if (!layer) {
        return std::unexpected(std::move(layer.error()));
    }
    if (!*layer || !(*layer)->get().domain) {
        return false;
    }
    auto domain = worldState_.worldTemplate->weather_domain(*(*layer)->get().domain);
    if (!domain) {
        return std::unexpected(std::move(domain.error()));
    }
    if (*domain && (*layer)->get().domain == weatherDomain_ &&
        pos[1] > (*domain)->get().effectsMinHeight &&
        liquid_level(Vec2I::floor(pos)).liquid == EMPTY_LIQUID_ID) {
        auto result303 = services().content.get<Assets>();
        if (!result303)
            return std::unexpected(std::move(result303.error()));
        auto assets = (std::move(*result303));
        auto result304 = assets->json("/weather.config:weatherRayCheckDistance");
        if (!result304)
            return std::unexpected(std::move(result304.error()));
        auto result305 = (std::move(*result304)).as<float>();
        if (!result305)
            return std::unexpected(std::move(result305.error()));
        float weatherRayCheckDistance = (std::move(*result305));
        auto result306 = assets->json("/weather.config:weatherRayCheckWindInfluence");
        if (!result306)
            return std::unexpected(std::move(result306.error()));
        auto result307 = (std::move(*result306)).as<float>();
        if (!result307)
            return std::unexpected(std::move(result307.error()));
        float weatherRayCheckWindInfluence = (std::move(*result307));
        auto offset =
            Vec2F(-weather_->wind() * weatherRayCheckWindInfluence, weatherRayCheckDistance)
                .normalized() *
            weatherRayCheckDistance;
        auto result308 = line_collision({pos, pos + offset});
        if (!result308)
            return std::unexpected(std::move(result308.error()));
        return !(std::move(*result308));
    }
    return false;
}

std::expected<std::optional<String>, StarException>
WorldClient::active_weather(Vec2F const&) const {
    if (!in_world()) {
        return {};
    }
    return weather_->active_weather();
}

std::expected<bool, StarException> WorldClient::is_underground(Vec2F const& pos) const {
    if (!in_world()) {
        return true;
    }
    return worldState_.worldTemplate->underground_level() >= pos[1];
}

std::expected<bool, StarException> WorldClient::disable_death_drops() const {
    if (const auto& parameters = worldState_.worldTemplate->world_parameters()) {
        return parameters->disableDeathDrops;
    }
    return false;
}

std::expected<void, StarException>
WorldClient::for_each_physics_candidate(RectF const& bounds, EntityCallback callback) const {
    if (!in_world())
        return {};
    return worldState_.entities->for_each_entity(bounds, callback, EntityMap::Capability::Physics);
}

std::span<PhysicsForceRegion const> WorldClient::force_regions() const {
    return forceRegions_;
}

std::expected<Json, StarException> WorldClient::get_property(String const& propertyName,
                                                             Json const& def) const {
    if (!in_world()) {
        return {};
    }

    return worldProperties_.value(propertyName, def);
}

std::expected<void, StarException> WorldClient::set_property(String const& propertyName,
                                                             Json const& property) {
    if (!has_world_permission(WorldPermissionType::Build)) {
        return {};
    }

    if (worldProperties_[propertyName] == property) {
        return {};
    }

    replication_.packets.push_back(
        std::make_shared<UpdateWorldPropertiesPacket>(JsonObject{{propertyName, property}}));
    return {};
}

std::expected<bool, StarException>
WorldClient::player_can_reach_entity(EntityId entityId, bool preferInteractive) const {
    if (entityId == mainPlayer_->entity_id() || mainPlayer_->is_admin())
        return true;
    auto radius = mainPlayer_->interact_radius();
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    return can_reach_entity(mainPlayer_->position(), *radius, entityId, preferInteractive);
}

double WorldClient::epoch_time() const {
    if (!in_world())
        return 0;
    return worldState_.sky->epoch_time();
}

std::uint32_t WorldClient::day() const {
    if (!in_world())
        return 0;
    return worldState_.sky->day();
}

float WorldClient::day_length() const {
    if (!in_world())
        return 0;
    return worldState_.sky->day_length();
}

float WorldClient::time_of_day() const {
    if (!in_world())
        return 0;
    return worldState_.sky->time_of_day();
}

std::shared_ptr<LuaRoot> WorldClient::lua_root() {
    return scripts_.lua;
}

std::expected<StringMap<LuaCallbacks>, StarException> WorldClient::lua_thread_callbacks() const {
    return scripts_.callbacks;
}

bool WorldClient::pull_requested_destroy() {
    auto out = requestedDestroy_;
    requestedDestroy_ = false;
    return out;
}

void WorldClient::request_destroy() {
    expiryTimer_.reset();
    requestedDestroy_ = true;
}

std::expected<List<ChatAction>, StarException> WorldClient::pull_pending_chat_actions() {
    List<ChatAction> result;
    if (worldState_.entities) {
        {
            auto result310 = worldState_.entities->all<ChattyEntity>();
            if (!result310)
                return std::unexpected(std::move(result310.error()));
            for (auto const& entity : (std::move(*result310))) {
                result.append_range(entity->pull_pending_chat_actions());
            }
        }
    }
    return result;
}

WorldStructure const& WorldClient::central_structure() const {
    return centralStructure_;
}

std::expected<void, StarException> WorldClient::render_collision_debug_() {
    RectI clientWindow = replication_.clientState->window();
    if (clientWindow.is_empty()) {
        return {};
    }

    auto logPoly = [&self = *this](PolyF poly, Vec2F position, float r, float g, float b) {
        poly.translate(position);
        self.root().spatial_logger().log_poly("world", poly,
                                              {float_to_byte(r, true), float_to_byte(g, true),
                                               float_to_byte(b, true), 255});
    };

    auto result311 =
        for_each_collision_block(clientWindow,
                                 [&](auto const& block) -> std::expected<void, StarException> {
                                     logPoly(block.poly, Vec2F{}, 1.0f, 0.0f, 0.0f);
                                     return {};
                                 });
    if (!result311)
        return std::unexpected(std::move(result311.error()));

    auto objects = query<TileEntity>(RectF(clientWindow));
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    for (auto const& object : *objects) {
        for (auto const& space : object->spaces()) {
            logPoly(PolyF(RectF(Vec2F(space), Vec2F(space) + Vec2F(1, 1))),
                    Vec2F(object->tile_position()), 0., 1., 0.);
        }
    }

    auto physicsEntities = query<PhysicsEntity>(RectF(clientWindow));
    if (!physicsEntities)
        return std::unexpected(std::move(physicsEntities.error()));
    for (auto const& physics : *physicsEntities) {
        {
            auto forces = physics->force_regions();
            if (!forces)
                return std::unexpected(std::move(forces.error()));
            auto& logger = root().spatial_logger();
            for (auto const& force : *forces) {
                std::visit(
                    [&]<physics_force_region Region>(Region const& region) {
                        if constexpr (std::same_as<Region, RadialForceRegion>) {
                            logger.log_poly("world", PolyF(region.bounding_box()),
                                            {0, 255, 255, 255});
                        } else {
                            logger.log_poly("world", region.region, {255, 255, 0, 255});
                            if constexpr (std::same_as<Region, GradientForceRegion>)
                                logger.log_line("world", region.gradient, {255, 255, 0, 255});
                        }
                    },
                    force);
            }
        }

        for (std::size_t i = 0; i < physics->moving_collision_count(); ++i) {
            {
                auto result313 = physics->moving_collision(i);
                if (!result313)
                    return std::unexpected(std::move(result313.error()));
                if (auto pmc = (std::move(*result313))) {
                    logPoly(pmc->collision, pmc->position, 1.0f, 1.0f, 1.0f);
                }
            }
        }
    }
    return {};
}

std::expected<void, StarException>
WorldClient::inform_tile_prediction_(ContentSnapshot const& content, Vec2I const& pos,
                                     TileModification const& modification,
                                     std::optional<PredictedTile>& previous) {
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto placement = std::get_if<PlaceMaterial>(&modification);
    auto color = std::get_if<PlaceMaterialColor>(&modification);
    PredictedTile::Paint paint;
    std::optional<CollisionKind> collision;
    bool stationary = false;
    if (placement && placement->layer == TileLayer::Foreground) {
        auto materials = content.get<MaterialDatabase>();
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        auto behavior = (*materials)->falling_behavior(placement->material);
        if (!behavior)
            return std::unexpected(std::move(behavior.error()));
        stationary = *behavior == FallingBehavior::Stationary;
        if (placement->collisionOverride == TileCollisionOverride::None) {
            auto kind = (*materials)->material_collision_kind(placement->material);
            if (!kind)
                return std::unexpected(std::move(kind.error()));
            collision = *kind;
        } else {
            collision = collision_kind_from_override(placement->collisionOverride);
        }
    } else if (color) {
        auto materials = content.get<MaterialDatabase>();
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        auto tile = tileGetterFunction_(pos);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        auto material = tile->get().material(color->layer);
        auto multiColor = (*materials)->is_multi_color(material);
        if (!multiColor)
            return std::unexpected(std::move(multiColor.error()));
        paint = {now, material, color->color, *multiColor};
    }

    auto [entry, inserted] = predictedTiles_.try_emplace(pos);
    auto& p = entry->second;
    if (!inserted)
        previous.emplace(p);
    if (color) {
        auto& layerPaint =
            color->layer == TileLayer::Foreground ? p.foregroundPaint : p.backgroundPaint;
        layerPaint.emplace(paint);
        return {};
    }
    p.time = now;
    if (collision) {
        p.foreground = stationary ? placement->material : STRUCTURE_MATERIAL_ID;
        p.foregroundHueShift = stationary ? placement->materialHueShift : std::nullopt;
        p.collision = collision;
        invalidate_prediction_change_(pos, previous ? previous->collision : std::nullopt,
                                      collision);
    } else if (placement) {
        p.background = placement->material;
        p.backgroundHueShift = placement->materialHueShift;
    } else if (std::holds_alternative<PlaceMod>(modification)) {
        auto const& placeMod = std::get<PlaceMod>(modification);
        if (placeMod.layer == TileLayer::Foreground) {
            p.foregroundMod = placeMod.mod;
        } else {
            p.backgroundMod = placeMod.mod;
        }
    } else if (std::holds_alternative<PlaceLiquid>(modification)) {
        auto const& placeLiquid = std::get<PlaceLiquid>(modification);
        if (!p.liquidDelta || p.liquidDelta->liquid != placeLiquid.liquid) {
            p.liquidDelta = LiquidLevel(placeLiquid.liquid, placeLiquid.liquidLevel);
        } else {
            p.liquidDelta->level += placeLiquid.liquidLevel;
        }
    }
    return {};
}

std::expected<void, StarException> WorldClient::setup_force_regions_(Assets const& assets) {
    forceRegions_.clear();
    if (!worldState_.worldTemplate)
        return {};
    auto parameters = worldState_.worldTemplate->world_parameters();
    if (!parameters || parameters->worldEdgeForceRegions == WorldEdgeForceRegionType::None)
        return {};
    auto config = assets.json("/worldserver.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    return parameters->append_edge_force_regions(forceRegions_, *config,
                                                 Vec2F(worldState_.worldTemplate->size()),
                                                 PhysicsCategoryFilter::whitelist(
                                                     {"player", "monster", "npc", "vehicle"}));
}

bool WorldClient::should_expire() {
    if (in_world()) {
        return false;
    }

    return expiryTimer_.ready();
}

}  // namespace Star
