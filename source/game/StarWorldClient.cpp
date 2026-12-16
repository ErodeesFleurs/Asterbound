import star.memory;
import star.json;
import star.xx_hash;
import star.json_extra;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.random;
import star.ttl_cache;
import star.casting;
import star.game_types;
import star.message_types;
import star.material_types;
import star.poly;
import star.list;
import star.small_vector;
import star.rpc_promise;
import star.vector;
import star.rect;
import star.bi_map;
import star.a_star;
import star.data_stream;
import star.logging;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.math_common;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.set;
import star.string;
import star.color;
import star.asset_path;
import star.image;
import star.format;
import star.audio;
import star.map;
import star.net_compatibility;
import std;
import star.worker_pool;
import star.optional;

import star.sector_array_2d;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.io_device;
import star.ref_ptr;
import star.listener;
import star.spatial_hash_2d;
import star.periodic_function;
import star.lua;
import star.periodic;
import star.byte_array;

using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;

import star.lua_root;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.projectile;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.item_recipe;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.sky_types;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.warping;
import star.wiring;
import star.plant;
import star.plant_drop;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.chat_action;
import star.mixer;
import star.entity_rendering;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
import star.asset_source;
import star.assets;

import star.configuration;
import star.root;
import star.content_runtime;
import star.plant_database;
import star.biome_placement;
import star.spawn_type_database;
import star.biome;
import star.tile_damage;
import star.material_render_profile;
import star.liquid_types;
import star.blocks_along_line;
import star.world_template;
import star.liquids_database;
import star.material_database;
import star.entity_map;
import star.world_impl;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inventory_types;
import star.ai_types;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.player_inventory;
import star.player_log;
import star.aggressive_entity;
import star.scripted_entity;
import star.item_drop;
import star.status_effect_entity;
import star.wire_entity;
import star.object;
import star.inspectable_entity;
import star.host_address;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.net_packet_socket;
import star.universe_connection;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe
import star.universe_client;
import star.stored_functions;
import star.image_metadata_database;

import star.curve25519;
import star.universe_client_lua_bindings;
import star.celestial_lua_bindings;
import star.damage_database;
import star.effect_source_database;
import star.particle_database;
import star.object_database;

import star.client_context;
import star.particle_manager;
import star.entity_factory;

import star.sky;

import star.line;
import star.algorithm;
namespace Star {

namespace {
const String SECRET_BROADCAST_PUBLIC_KEY = "SecretBroadcastPublicKey";
constexpr std::string_view SECRET_BROADCAST_PREFIX("\0Broadcast\0", sizeof("\0Broadcast\0") - 1);
const String LEGACY_VOICE_PUBLIC_KEY(std::string("\0SE_VOICE_SIGNING_KEY",
                                                 sizeof("\0SE_VOICE_SIGNING_KEY") - 1));
constexpr std::string_view LEGACY_VOICE_PREFIX("data\0voice\0", sizeof("data\0voice\0") - 1);

std::optional<std::reference_wrapper<Directives const>>
select_directive(std::shared_ptr<VisitableWorldParameters const> const& parameters,
                 EntityId entityId) {
    if (!parameters || !parameters->globalDirectives || parameters->globalDirectives->empty())
        return {};
    auto const& options = *parameters->globalDirectives;
    auto const& selected = options[static_cast<unsigned>(entityId) % options.size()];
    if (selected.empty())
        return {};
    return std::cref(selected);
}

bool has_pending_plant_effects(std::shared_ptr<Entity> const& entity) {
    if (auto plant = as<Plant>(entity))
        return plant->has_pending_render_events();
    if (auto drop = as<PlantDrop>(entity))
        return drop->has_pending_render_events();
    return false;
}

// ceil(x) is in the int range iff min - 1 < x <= max. Widen after
// subtracting the legacy float bias so INT_MAX is not rounded up to 2^31.
bool damage_number_in_display_range(float amount) {
    double const adjusted = amount - 0.1f;
    return adjusted > static_cast<double>(std::numeric_limits<int>::min()) - 1.0 &&
           adjusted <= static_cast<double>(std::numeric_limits<int>::max());
}
}  // namespace

const float WorldClient::DROP_DIST = 6.0f;
WorldClient::WorldClient(Root& root, UniverseClient& universe)
    : World(root),
      currentTime_(0),
      subWorldId_(MAIN_CLIENT_WORLD_ID),
      worldDimLevel_(0),
      latency_(0),
      ambientSounds_(root),
      musicTrack_(root),
      altMusicTrack_(root),
      broadcastPublicKey_(
          std::string(root.identity().public_key().begin(), root.identity().public_key().end())),
      universe_(universe) {}

std::expected<void, StarException> WorldClient::initialize_config_() {
    auto config = WorldClientState::load_client_config_(root());
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto state = WorldClientState::create_from_config_(*config);
    if (!state)
        return std::unexpected(std::move(state.error()));
    clientConfig_ = std::move(*config);
    clientState_ = std::move(*state);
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
    auto initialized = client->initialize_(std::move(mainPlayer), std::move(luaRoot), universe);
    if (!initialized) {
        auto cleared = client->close();
        if (!cleared)
            return std::unexpected(initialized.error().with_context(
                Star::format("Error rolling back client creation: {}", cleared.error().what())));
        return std::unexpected(std::move(initialized.error()));
    }
    return client;
}

std::expected<void, StarException> WorldClient::initialize_(std::shared_ptr<Player> mainPlayer,
                                                            std::shared_ptr<LuaRoot> luaRoot,
                                                            UniverseClient& universe) {
    auto& root = this->root();
    // main client world, set up to render

    auto result1 = root.assets();
    if (!result1)
        return std::unexpected(std::move(result1.error()));
    auto assets = (std::move(*result1));
    universe_ = universe;

    expiryTimer_ = GameTimer(0);
    headless_ = false;
    subWorldId_ = MAIN_CLIENT_WORLD_ID;

    worldState_.set_current_step(0);
    currentTime_ = 0;
    fullBright_ = false;
    asyncLighting_ = false;
    auto result3 = clientConfig_.get_float("worldDimTime");
    if (!result3)
        return std::unexpected(std::move(result3.error()));
    worldDimTimer_ = GameTimer((std::move(*result3)));
    worldDimTimer_.set_done();
    worldDimLevel_ = 0.0f;

    auto result4 = clientConfig_.get_float("parallaxFadeTime");
    if (!result4)
        return std::unexpected(std::move(result4.error()));
    parallaxFadeTimer_ = GameTimer((std::move(*result4)));
    parallaxFadeTimer_.set_done();

    collisionDebug_ = false;
    inWorld_ = false;

    luaRoot_ = std::move(luaRoot);
    auto result5 = lua_bindings::make_universe_client_thread_callbacks(this->root(), universe);
    if (!result5)
        return std::unexpected(std::move(result5.error()));
    luaThreadCallbacks_["universe"] = (std::move(*result5));
    auto result6 =
        lua_bindings::make_celestial_callbacks(this->root(), universe.celestial_database());
    if (!result6)
        return std::unexpected(std::move(result6.error()));
    luaThreadCallbacks_["celestial"] = (std::move(*result6));

    mainPlayer_ = std::move(mainPlayer);

    center_client_window_on_player(Vec2U(100, 100));

    collisionGenerator_.init(
        [&self = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return self.effective_collision_({x, y}, self.tileArray_->tile({x, y}));
        });

    latency_ = std::chrono::milliseconds::zero();

    auto result8 = clientConfig_.get_object("blockDamageParticle");
    if (!result8)
        return std::unexpected(std::move(result8.error()));
    auto result9 = Particle::create(this->root(), (std::move(*result8)));
    if (!result9)
        return std::unexpected(std::move(result9.error()));
    blockDamageParticle_ = (std::move(*result9));
    auto result10 = clientConfig_.get_object("blockDamageParticleVariance");
    if (!result10)
        return std::unexpected(std::move(result10.error()));
    auto result11 = Particle::create(this->root(), (std::move(*result10)));
    if (!result11)
        return std::unexpected(std::move(result11.error()));
    blockDamageParticleVariance_ = (std::move(*result11));
    auto result12 = clientConfig_.get_float("blockDamageParticleProbability");
    if (!result12)
        return std::unexpected(std::move(result12.error()));
    blockDamageParticleProbability_ = (std::move(*result12));

    auto result13 = clientConfig_.get_object("blockDingParticle");
    if (!result13)
        return std::unexpected(std::move(result13.error()));
    auto result14 = Particle::create(this->root(), (std::move(*result13)));
    if (!result14)
        return std::unexpected(std::move(result14.error()));
    blockDingParticle_ = (std::move(*result14));
    auto result15 = clientConfig_.get_object("blockDingParticleVariance");
    if (!result15)
        return std::unexpected(std::move(result15.error()));
    auto result16 = Particle::create(this->root(), (std::move(*result15)));
    if (!result16)
        return std::unexpected(std::move(result16.error()));
    blockDingParticleVariance_ = (std::move(*result16));
    auto result17 = clientConfig_.get_float("blockDingParticleProbability");
    if (!result17)
        return std::unexpected(std::move(result17.error()));
    blockDingParticleProbability_ = (std::move(*result17));

    auto batchDuration = clientConfig_.get_float("damageNotificationBatchDuration");
    if (!batchDuration)
        return std::unexpected(std::move(batchDuration.error()));
    damageNotificationBatchDuration_ = std::chrono::duration<float>(*batchDuration);

    auto result19 = assets->json("/interface.config:ambientTrackFadeInTime");
    if (!result19)
        return std::unexpected(std::move(result19.error()));
    auto result20 = (std::move(*result19)).to_float();
    if (!result20)
        return std::unexpected(std::move(result20.error()));
    ambientSounds_.set_track_fade_in_time(*result20);
    auto result21 = assets->json("/interface.config:ambientTrackSwitchGrace");
    if (!result21)
        return std::unexpected(std::move(result21.error()));
    auto result22 = (std::move(*result21)).to_float();
    if (!result22)
        return std::unexpected(std::move(result22.error()));
    ambientSounds_.set_track_switch_grace(*result22);

    auto result23 = assets->json("/interface.config:musicTrackSwitchGrace");
    if (!result23)
        return std::unexpected(std::move(result23.error()));
    auto result24 = (std::move(*result23)).to_float();
    if (!result24)
        return std::unexpected(std::move(result24.error()));
    musicTrack_.set_track_switch_grace(*result24);
    auto result25 = assets->json("/interface.config:musicTrackFadeInTime");
    if (!result25)
        return std::unexpected(std::move(result25.error()));
    auto result26 = (std::move(*result25)).to_float();
    if (!result26)
        return std::unexpected(std::move(result26.error()));
    musicTrack_.set_track_fade_in_time(*result26);
    altMusicTrack_.set_track_fade_in_time(*result26);
    // Alternate tracks historically use the fade-in interval as their switch grace.
    altMusicTrack_.set_track_switch_grace(*result26);

    auto result31 = clear_world_();
    if (!result31)
        return std::unexpected(std::move(result31.error()));
    return {};
}

std::expected<std::shared_ptr<WorldClient>, StarException>
WorldClient::create(Root& root, ClientSubWorldId subWorldId, UniverseClient& universe) {
    auto binding = root.content().pin();
    auto client = std::shared_ptr<WorldClient>(new WorldClient(root, universe));
    if (auto config = client->initialize_config_(); !config)
        return std::unexpected(std::move(config.error()));
    if (auto context = universe.client_context())
        client->clientState_->set_net_compatibility_rules(context->net_compatibility_rules());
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

    auto result34 = clientConfig_.get_float("idleSubWorldExpireTime");
    if (!result34)
        return std::unexpected(std::move(result34.error()));
    expiryTimer_ = GameTimer((std::move(*result34)));
    headless_ = true;

    worldState_.set_current_step(0);
    currentTime_ = 0;

    inWorld_ = false;
    subWorldId_ = subWorldId;

    auto result35 = LuaRoot::create(this->root());
    if (!result35)
        return std::unexpected(std::move(result35.error()));
    luaRoot_ = (std::move(*result35));
    auto result36 = clientConfig_.get_float("luaGcPause");
    if (!result36)
        return std::unexpected(std::move(result36.error()));
    auto result37 = clientConfig_.get_float("luaGcStepMultiplier");
    if (!result37)
        return std::unexpected(std::move(result37.error()));
    luaRoot_->tune_auto_garbage_collection((std::move(*result36)), (std::move(*result37)));
    auto result38 = lua_bindings::make_universe_client_thread_callbacks(this->root(), universe);
    if (!result38)
        return std::unexpected(std::move(result38.error()));
    luaThreadCallbacks_["universe"] = (std::move(*result38));
    auto result39 =
        lua_bindings::make_celestial_callbacks(this->root(), universe.celestial_database());
    if (!result39)
        return std::unexpected(std::move(result39.error()));
    luaThreadCallbacks_["celestial"] = (std::move(*result39));
    luaRoot_->add_callbacks("universe", luaThreadCallbacks_["universe"]);
    luaRoot_->add_callbacks("celestial", luaThreadCallbacks_["celestial"]);

    collisionGenerator_.init(
        [&self = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return self.effective_collision_({x, y}, self.tileArray_->tile({x, y}));
        });

    latency_ = std::chrono::milliseconds::zero();

    auto batchDuration = clientConfig_.get_float("damageNotificationBatchDuration");
    if (!batchDuration)
        return std::unexpected(std::move(batchDuration.error()));
    damageNotificationBatchDuration_ = std::chrono::duration<float>(*batchDuration);

    auto result44 = clear_world_();
    if (!result44)
        return std::unexpected(std::move(result44.error()));
    return {};
}

WorldClient::~WorldClient() {
    if (auto closed = close(); !closed)
        EmergencyLog::error("Error closing client world during destruction: {}",
                            closed.error().what());
}

std::expected<void, StarException> WorldClient::close() {
    auto binding = root().content().pin();
    std::optional<StarException> error;
    if (auto stopped = lighting_.stop(); !stopped)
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
    if (!sky_)
        return false;
    return sky_->in_space();
}

bool WorldClient::flying() const {
    if (!sky_)
        return false;
    return sky_->flying();
}

void WorldClient::set_main_player(std::shared_ptr<Player> player) {
    if (mainPlayer_ != player) {
        mainPlayer_ = std::move(player);
        requestedDrops_.clear();
        stop_alt_music_(0.0f);
        if (in_world() && mainPlayer_)
            center_client_window_on_player();
    }
    sync_main_player_id_();
}

bool WorldClient::main_player_handoff_pending() const {
    return drainingItemRequests_ || acknowledgedItemRequests_ != itemRequestSequence_;
}

bool WorldClient::prepare_main_player_handoff() {
    drainingItemRequests_ = true;
    if (acknowledgedItemRequests_ == itemRequestSequence_)
        return true;
    queue_ping_(false);
    return false;
}

void WorldClient::cancel_main_player_handoff() {
    drainingItemRequests_ = false;
}

void WorldClient::sync_main_player_id_() {
    auto id = mainPlayer_ && mainPlayer_->in_world() ? mainPlayer_->entity_id() : NULL_ENTITY_ID;
    if (clientState_->player_id() != id) {
        clientState_->set_player(id);
        mainPlayerStatePending_ = true;
    }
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
    if (auto parameters = worldTemplate_->world_parameters())
        return player.override_tech(parameters->overrideTech);
    return player.override_tech({});
}

std::expected<void, StarException> WorldClient::spawn_player_(std::shared_ptr<Player> const& player,
                                                              Vec2F const& footPosition) {
    if (player->in_world())
        return std::unexpected(
            WorldClientException("Cannot spawn a player that is already initialized"));
    auto id = entityMap_->reserve_entity_id();
    if (!id)
        return std::unexpected(std::move(id.error()));

    bool const wasDead = player->is_dead();
    std::uint64_t reviveCost = 0;
    auto reject = [&](StarException error) -> std::expected<void, StarException> {
        if (player->in_world()) {
            if (auto cleared = player->uninit(); !cleared)
                error = error.with_related(cleared.error(), "Uninitializing rejected player");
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
        return std::unexpected(std::move(moved.error()));
    }
    if (auto initialized = player->init(*this, *id, EntityMode::Master); !initialized)
        return reject(std::move(initialized.error()));
    if (auto added = entityMap_->add_entity(player); !added)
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
    return latency_.count();
}

std::expected<void, StarException> WorldClient::resend_entity(EntityId entityId) {
    auto entity = entityMap_->entity(entityId);
    if (!entity || !entity->is_master() || !masterEntitiesNetVersion_.contains(entity->entity_id()))
        return {};
    auto fromVersion = masterEntitiesNetVersion_.extract_value(entity->entity_id());
    if (!fromVersion)
        return std::unexpected(std::move(fromVersion.error()));
    auto netRules = clientState_->net_compatibility_rules();
    auto state = entity->write_net_state(*fromVersion, netRules);
    if (!state)
        return std::unexpected(std::move(state.error()));
    outgoingPackets_.push_back(
        std::make_shared<EntityDestroyPacket>(entity->entity_id(), std::move(state->first), false));
    std::shared_ptr<EntityFactory const> entityFactory;
    return notify_entity_create_(entity, entityFactory);
}

std::expected<void, StarException> WorldClient::remove_entity(EntityId entityId, bool andDie) {
    auto binding = root().content().pin();
    broadcastVerifiers_.erase(entityId);
    auto entity = entityMap_->entity(entityId);
    if (!entity)
        return {};

    std::optional<DetachedPlantEffects> detachedEffects;
    std::optional<DetachedProjectileEffects> detachedProjectile;
    std::optional<StarException> projectileFailure;
    if (andDie) {
        ClientRenderCallback renderCallback(std::nullopt);
        NullRenderCallback hiddenEvents;
        bool hidden = startupHiddenEntities_.contains(entityId);
        RenderCallback& events = hidden ? static_cast<RenderCallback&>(hiddenEvents)
                                        : static_cast<RenderCallback&>(renderCallback);
        bool projectile = entity->entity_type() == EntityType::Projectile;
        // Removal packets can arrive before the next tick's event pass. Drain
        // pending live events before destroy() contributes its final death effects.
        auto collected = entity->collect_render_events(events);
        if (projectile) {
            std::expected<void, StarException> destroyed;
            if (collected)
                destroyed = entity->destroy(std::ref(events));
            // Successful sink submissions were acknowledged individually. Publish
            // them even if a later action/collector failed, before returning/logging.
            auto directive = select_directive(directive_parameters_(), entityId);
            publish_entity_events_(renderCallback, directive);
            if (!collected || !destroyed) {
                auto error =
                    collected ? std::move(destroyed.error()) : std::move(collected.error());
                if (entity->is_master())
                    return std::unexpected(std::move(error));
                detachedProjectile.emplace(
                    DetachedProjectileEffects{entity, entityId, worldState_.current_step(), hidden,
                                              !collected,
                                              directive ? directive->get() : Directives{}});
                projectileFailure.emplace(std::move(error));
            }
        } else {
            if (!collected) {
                if (entity->is_master())
                    return std::unexpected(std::move(collected.error()));
                auto issue = Star::print_exception(collected.error(), true);
                if (!entityExceptionsLogged_.insert(hash_of(issue)).second)
                    issue = collected.error().what();
                auto logged =
                    this->root().logger().error("WorldClient: Exception caught collecting entity "
                                                "{} presentation events during removal: {}",
                                                entityId, issue);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
            }
            if (auto destroyed = entity->destroy(std::ref(events)); !destroyed)
                return destroyed;

            auto directive = select_directive(directive_parameters_(), entityId);
            if (!headless_ && has_pending_plant_effects(entity))
                detachedEffects.emplace(
                    DetachedPlantEffects{entity, entityId, worldState_.current_step(), hidden,
                                         directive ? directive->get() : Directives{}});
            publish_entity_events_(renderCallback, directive);
        }
    }

    if (auto version = masterEntitiesNetVersion_.find_ref(entityId)) {
        auto netRules = clientState_->net_compatibility_rules();
        auto state = entity->write_net_state(version->get(), netRules);
        if (!state)
            return std::unexpected(std::move(state.error()));
        ByteArray finalNetState = std::move(state->first);
        outgoingPackets_.push_back(std::make_shared<EntityDestroyPacket>(entity->entity_id(),
                                                                         std::move(finalNetState),
                                                                         andDie));
        masterEntitiesNetVersion_.erase(entityId);
    }

    entityMap_->remove_entity(entityId);
    entityPresentation_.remove(entityId);
    hiddenEntityAudio_.remove(entityId);
    startupHiddenEntities_.remove(entityId);
    if (detachedProjectile) {
        detachedProjectileEffects_.push_back(std::move(*detachedProjectile));
        return report_projectile_effect_failure_(entityId, *projectileFailure);
    }
    if (auto uninitialized = entity->uninit(); !uninitialized)
        return uninitialized;
    if (detachedEffects)
        detachedPlantEffects_.push_back(std::move(*detachedEffects));
    return {};
}

void WorldClient::publish_entity_events_(
    ClientRenderCallback& events,
    std::optional<std::reference_wrapper<Directives const>> directive) {
    if (directive)
        for (auto& particle : events.particles)
            particle.directives.append(directive->get());
    particles_->add_particles(std::move(events.particles));
    samples_.append_range(std::move(events.audios));
}

std::expected<void, StarException>
WorldClient::report_projectile_effect_failure_(EntityId id, StarException const& error) {
    auto issue = Star::print_exception(error, true);
    if (!entityExceptionsLogged_.insert(hash_of(issue)).second)
        return {};
    return root()
        .logger()
        .error("WorldClient: Exception caught dispatching projectile {} events: {}", id, issue);
}

std::expected<void, StarException> WorldClient::collect_detached_projectile_effects_() {
    std::expected<void, StarException> result;
    NullRenderCallback hidden;
    std::erase_if(detachedProjectileEffects_, [&](DetachedProjectileEffects& pending) {
        if (!result || pending.detachedStep == worldState_.current_step())
            return false;
        eventRenderCallback_.clear();
        RenderCallback& sink = pending.hidden ? static_cast<RenderCallback&>(hidden)
                                              : static_cast<RenderCallback&>(eventRenderCallback_);
        std::expected<void, StarException> drained;
        if (pending.collectLive) {
            drained = pending.source->collect_render_events(sink);
            if (drained)
                pending.collectLive = false;
        }
        if (drained)
            drained = pending.source->destroy(std::ref(sink));
        if (!pending.hidden)
            publish_entity_events_(eventRenderCallback_,
                                   pending.directive.empty()
                                       ? std::nullopt
                                       : std::optional{std::cref(pending.directive)});
        if (!drained) {
            result = report_projectile_effect_failure_(pending.id, drained.error());
            return false;
        }
        result = pending.source->uninit();
        return true;
    });
    return result;
}

std::expected<void, StarException> WorldClient::collect_detached_plant_effects_() {
    std::expected<void, StarException> result;
    NullRenderCallback hidden;
    std::erase_if(detachedPlantEffects_, [&](DetachedPlantEffects& events) {
        if (!result || events.detachedStep == worldState_.current_step())
            return false;
        eventRenderCallback_.clear();
        auto collected = events.source->collect_render_events(
            events.hidden ? static_cast<RenderCallback&>(hidden)
                          : static_cast<RenderCallback&>(eventRenderCallback_));
        if (!events.hidden) {
            if (!events.directive.empty())
                for (auto& particle : eventRenderCallback_.particles)
                    particle.directives.append(events.directive);
            particles_->add_particles(std::move(eventRenderCallback_.particles));
            samples_.append_range(std::move(eventRenderCallback_.audios));
        }
        if (!collected) {
            auto issue = Star::print_exception(collected.error(), true);
            if (entityExceptionsLogged_.insert(hash_of(issue)).second)
                result = this->root().logger().error("WorldClient: Exception caught collecting "
                                                     "detached plant {} presentation events: {}",
                                                     events.id, issue);
        }
        return !has_pending_plant_effects(events.source);
    });
    return result;
}

std::shared_ptr<WorldTemplate const> WorldClient::current_template() const {
    return worldTemplate_;
}

void WorldClient::set_template(Json newTemplate) {
    outgoingPackets_.push_back(std::make_shared<UpdateWorldTemplatePacket>(std::move(newTemplate)));
}

std::shared_ptr<Sky const> WorldClient::current_sky() const {
    return sky_;
}

void WorldClient::timer(float delay, WorldAction worldAction) {
    if (!in_world())
        return;

    timers_.emplace_back(delay, std::move(worldAction));
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::closest_entity(Vec2F const& center, float radius, EntityFilter selector) const {
    if (!in_world()) {
        return {};
    }

    return entityMap_->closest_entity(center, radius, selector);
}

std::expected<void, StarException> WorldClient::for_all_entities(EntityCallback callback) const {
    return entityMap_->for_all_entities(callback);
}

std::expected<void, StarException> WorldClient::for_each_entity(RectF const& boundBox,
                                                                EntityCallback callback) const {
    if (!in_world()) {
        return {};
    }
    return entityMap_->for_each_entity(boundBox, callback);
}

std::expected<void, StarException>
WorldClient::for_each_entity_line(Vec2F const& begin, Vec2F const& end,
                                  EntityCallback callback) const {
    if (!in_world()) {
        return {};
    }
    return entityMap_->for_each_entity_line(begin, end, callback);
}

std::expected<void, StarException>
WorldClient::for_each_entity_at_tile(Vec2I const& pos,
                                     EntityCallbackOf<TileEntity> callback) const {
    if (!in_world()) {
        return {};
    }
    return entityMap_->for_each_entity_at_tile(pos, callback);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::find_entity(RectF const& boundBox, EntityFilter entityFilter) const {
    if (!in_world()) {
        return {};
    }
    return entityMap_->find_entity(boundBox, entityFilter);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::find_entity_line(Vec2F const& begin, Vec2F const& end,
                              EntityFilter entityFilter) const {
    if (!in_world()) {
        return {};
    }
    return entityMap_->find_entity_line(begin, end, entityFilter);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::find_entity_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> entityFilter) const {
    if (!in_world()) {
        return {};
    }
    return entityMap_->find_entity_at_tile(pos, entityFilter);
}

std::expected<bool, StarException> WorldClient::tile_is_occupied(Vec2I const& pos, TileLayer layer,
                                                                 bool includeEphemeral,
                                                                 bool checkCollision) const {
    if (!in_world()) {
        return false;
    }
    return world_impl::tile_is_occupied(tileArray_, entityMap_, pos, layer, includeEphemeral,
                                        checkCollision);
}

std::expected<CollisionKind, StarException>
WorldClient::tile_collision_kind(Vec2I const& pos) const {
    if (!in_world()) {
        return CollisionKind::Null;
    }
    return tileArray_->tile(pos).get_collision();
}

CollisionKind WorldClient::effective_collision_(Vec2I const& pos, ClientTile const& tile) const {
    if (!predictedTiles_.empty()) {
        auto prediction = predictedTiles_.find_ref(worldState_.geometry().xwrap(pos));
        if (prediction && prediction->get().collision &&
            (tile.collision != CollisionKind::Null || tileArray_->tile_loaded(pos)))
            return *prediction->get().collision;
    }
    return tile.collision;
}

void WorldClient::invalidate_prediction_change_(Vec2I const& pos,
                                                std::optional<CollisionKind> before,
                                                std::optional<CollisionKind> after) {
    if (before == after)
        return;
    if (auto tile = tileArray_->modify_tile(pos)) {
        auto authoritative = tile->get().collision;
        if (before.value_or(authoritative) != after.value_or(authoritative))
            world_impl::invalidate_collision_cache(*tileArray_, RectI::with_size(pos, {1, 1}));
    }
}

std::expected<bool, StarException> WorldClient::collision_blocks_satisfy(
    RectI const& region,
    std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate)
    const {
    if (!in_world())
        return false;
    return world_impl::collision_blocks_satisfy(
        *tileArray_, region, collisionGenerator_,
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

    return tileArray_->tile(pos).is_connectable(layer, tilesOnly);
}

std::expected<bool, StarException>
WorldClient::point_tile_collision(Vec2F const& point, CollisionSet const& collisionSet) const {
    if (!in_world()) {
        return false;
    }

    return tileArray_->tile(Vec2I(point.floor())).is_colliding(collisionSet);
}

std::expected<bool, StarException>
WorldClient::line_tile_collision(Vec2F const& begin, Vec2F const& end,
                                 CollisionSet const& collisionSet) const {
    if (!in_world()) {
        return false;
    }

    return world_impl::line_tile_collision(worldState_.geometry(), *tileArray_, begin, end,
                                           collisionSet);
}

std::expected<bool, StarException> WorldClient::line_tile_collision_excluding(
    Vec2F const& begin, Vec2F const& end, Vec2I const& excludedPosition,
    Set<Vec2I> const& excludedSpaces, CollisionSet const& collisionSet) const {
    if (!in_world())
        return false;

    return world_impl::line_tile_collision_excluding(worldState_.geometry(), *tileArray_, begin,
                                                     end, excludedPosition, excludedSpaces,
                                                     collisionSet);
}

std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
WorldClient::line_tile_collision_point(Vec2F const& begin, Vec2F const& end,
                                       CollisionSet const& collisionSet) const {
    if (!in_world()) {
        return {};
    }

    return world_impl::line_tile_collision_point(worldState_.geometry(), *tileArray_, begin, end,
                                                 collisionSet);
}

std::expected<List<Vec2I>, StarException>
WorldClient::colliding_tiles_along_line(Vec2F const& begin, Vec2F const& end,
                                        CollisionSet const& collisionSet, int maxSize,
                                        bool includeEdges) const {
    if (!in_world()) {
        return {};
    }

    return world_impl::colliding_tiles_along_line(worldState_.geometry(), *tileArray_, begin, end,
                                                  collisionSet, maxSize, includeEdges);
}

std::expected<bool, StarException>
WorldClient::rect_tile_collision(RectI const& region, CollisionSet const& collisionSet) const {
    if (!in_world()) {
        return false;
    }

    return world_impl::rect_tile_collision(tileArray_, region, collisionSet);
}

LiquidLevel WorldClient::liquid_level(Vec2I const& pos) const {
    if (!in_world())
        return {};
    return tileArray_->tile(pos).liquid;
}

std::expected<LiquidLevel, StarException> WorldClient::liquid_level(RectF const& region) const {
    if (!in_world()) {
        return {};
    }
    return world_impl::liquid_level(*tileArray_, region);
}

std::expected<bool, StarException>
WorldClient::can_modify_tile(Vec2I const& pos, TileModification const& modification,
                             bool allowEntityOverlap) const {
    if (!in_world() || is_tile_protected(pos))
        return false;
    auto result = world_impl::validate_tile_modification(root().content().capture(), entityMap_,
                                                         pos, modification, allowEntityOverlap,
                                                         tileGetterFunction_);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return *result == world_impl::TileModificationValidity::Valid;
}

std::expected<TileModificationList, StarException>
WorldClient::valid_tile_modifications(TileModificationList const& modificationList,
                                      bool allowEntityOverlap) const {
    if (!in_world())
        return TileModificationList{};
    return world_impl::filter_tile_modifications(root().content().capture(), entityMap_,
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
    if (!in_world() || drainingItemRequests_)
        return modificationList;
    auto binding = root().content().pin();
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
                pendingTileEdits_.erase(key);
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
        if (pendingTileEdits_.contains(key) || is_tile_protected(position))
            return false;

        auto valid =
            world_impl::validate_tile_modification(binding.snapshot(), entityMap_, position,
                                                   modification, allowEntityOverlap,
                                                   tileGetterFunction_);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (*valid != world_impl::TileModificationValidity::Valid)
            return false;

        previousEdits.emplace_back(key, std::nullopt);
        auto predicted =
            inform_tile_prediction_(key.first, modification,
                                    previousEdits[previousEdits.size() - 1].prediction);
        if (!predicted) {
            previousEdits.erase(previousEdits.end() - 1);
            return std::unexpected(std::move(predicted.error()));
        }
        if (!headless_) {
            if (!batch)
                batch = std::make_shared<TileEditBatch>(
                    TileEditBatch{itemRequestSequence_ + 1, owner,
                                  consumed ? consumed->get().descriptor().with_count(1)
                                           : ItemDescriptor{}});
            pendingTileEdits_.emplace(key, batch);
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
        outgoingPackets_.push_back(
            std::make_shared<ModifyTileListPacket>(std::move(success), true));
        if (batch)
            itemRequestSequence_ = batch->sequence;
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
    if (!in_world() || drainingItemRequests_)
        return modificationList;
    auto binding = root().content().pin();
    if (!net_compatibility_rules().supports_tile_replacement())
        return modificationList;

    TileModificationList success, failures;
    std::shared_ptr<TileEditBatch const> batch;
    for (auto const& pair : modificationList) {
        bool valid = false;
        auto key = tile_edit_key_(pair.first, pair.second);
        if (!pendingTileEdits_.contains(key) && !is_tile_protected(pair.first)) {
            auto replacement =
                world_impl::validate_tile_replacement(binding.snapshot(), pair.second);
            if (!replacement) {
                if (batch)
                    for (auto const& [position, modification] : success)
                        pendingTileEdits_.erase(tile_edit_key_(position, modification));
                return std::unexpected(std::move(replacement.error()));
            }
            valid = *replacement;
        }
        if (valid) {
            if (!headless_) {
                if (!batch)
                    batch = std::make_shared<TileEditBatch>(
                        TileEditBatch{itemRequestSequence_ + 1, owner,
                                      consumed ? consumed->get().descriptor().with_count(1)
                                               : ItemDescriptor{}});
                pendingTileEdits_.emplace(key, batch);
            }
            success.push_back(pair);
        } else {
            failures.push_back(pair);
        }
    }

    if (!success.empty()) {
        outgoingPackets_.push_back(
            std::make_shared<ReplaceTileListPacket>(std::move(success), tileDamage, applyDamage));
        if (batch)
            itemRequestSequence_ = batch->sequence;
    }

    return failures;
}

std::expected<bool, StarException>
WorldClient::damage_would_destroy(Vec2I const& pos, TileLayer layer,
                                  TileDamage const& tileDamage) const {
    if (!in_world()) {
        return false;
    }
    return world_impl::damage_would_destroy(root().content().capture(), *tileArray_, pos, layer,
                                            tileDamage);
}

std::expected<float, StarException> WorldClient::gravity(Vec2F const& pos) const {
    if (!in_world()) {
        return 0.0f;
    }

    if (overrideGravity_) {
        return *overrideGravity_;
    }

    auto dungeonId = tileArray_->tile(Vec2I::round(pos)).dungeonId;
    if (auto gravity = dungeonIdGravity_.maybe(dungeonId)) {
        return *gravity;
    }
    return current_template()->gravity();
}

std::expected<float, StarException> WorldClient::wind_level(Vec2F const& pos) const {
    if (!in_world()) {
        return 0.0f;
    }

    auto layer = worldTemplate_->weather_layer_at(Vec2I::floor(pos));
    if (!layer) {
        return std::unexpected(std::move(layer.error()));
    }
    if (!*layer || (*layer)->get().domain != weatherDomain_) {
        return world_impl::wind_level(tileArray_, pos, 0.0f);
    }

    return world_impl::wind_level(tileArray_, pos, weather_->wind());
}

void WorldClient::set_client_window(RectI window) {
    clientState_->set_window(window);
}

void WorldClient::center_client_window_on_player(Vec2U const& windowSize) {
    set_client_window(RectI::with_center(Vec2I::floor(mainPlayer_->position()), Vec2I(windowSize)));
}

void WorldClient::center_client_window_on_player() {
    center_client_window_on_player(Vec2U(client_window().size()));
}

RectI WorldClient::client_window() const {
    return clientState_->window();
}

WorldClientState& WorldClient::client_state() {
    return *clientState_;
}

NetCompatibilityRules WorldClient::net_compatibility_rules() const {
    return clientState_->net_compatibility_rules();
}

std::shared_ptr<VisitableWorldParameters const> WorldClient::directive_parameters_() const {
    return worldTemplate_ ? worldTemplate_->world_parameters() : nullptr;
}

WorldClient::EntityRenderSample WorldClient::sample_entity(Entity const& entity,
                                                           PresentationContext presentation) const {
    if (auto entry = entityPresentation_.find_ref(entity.entity_id())) {
        auto const& state = entry->get();
        if (state.continuous && state.instance.lock().get() == &entity &&
            state.epoch == entity.presentation_epoch())
            return {presentation,
                    worldState_.geometry().diff(state.position.sample(worldState_.geometry(),
                                                                      presentation.interpolation()),
                                                entity.position())};
    }
    // A replacement, teleport, or explicit reset has no previous display pose.
    return {presentation.current(), {}};
}

void WorldClient::reset_presentation() {
    entityPresentation_.clear();
    parallaxWindTime_.reset_presentation();
    if (particles_)
        particles_->reset_presentation();
    if (sky_)
        sky_->reset_presentation();
}

template <std::size_t count>
std::expected<std::array<float, count>, StarException>
WorldClient::highlight_settings_(std::shared_ptr<Assets const> const& assets,
                                 HighlightSettings<count>& cached,
                                 std::array<String, count> const& keys) {
    auto const epoch = assets->reload_epoch();
    // Asset identity covers Root reload, and a weak document also lets normal
    // eviction or explicit cache clearing invalidate the parsed values.
    if (cached.epoch == epoch && !cached.assets.owner_before(assets) &&
        !assets.owner_before(cached.assets) && !cached.document.expired())
        return cached.values;

    static String const path = "/highlights.config";
    auto config = assets->json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    std::array<float, count> values;
    for (std::size_t i = 0; i < count; ++i) {
        auto field = config->query(keys[i]);
        if (!field) {
            // Match the former asset subpath lookup's error for missing fields.
            auto error =
                AssetException(Star::format("Could not read JSON value {}:{}", path, keys[i]),
                               field.error());
            auto summary = *error.diagnostic_summary();
            summary.kind = ExceptionSummaryKind::Resource;
            summary.asset = path.utf8();
            return std::unexpected(std::move(error).with_summary(std::move(summary)));
        }
        auto value = field->to_float();
        if (!value)
            return std::unexpected(std::move(value.error()));
        values[i] = *value;
    }
    auto document = config->object_ptr();
    if (!document)
        return std::unexpected(std::move(document.error()));
    cached = {.assets = assets, .document = *document, .epoch = epoch, .values = values};
    return values;
}

std::expected<void, StarException>
WorldClient::render(WorldRenderData& renderData, unsigned bufferTiles,
                    std::optional<std::reference_wrapper<TileDrawer>> tileDrawer,
                    PresentationContext presentation) {
    if (headless_) {
        return {};
    }
    auto binding = root().content().pin();
    auto const& content = binding.snapshot();
    refresh_lighting_generation_();
    if (!asyncLighting_) {
        if (auto stopped = lighting_.stop(); !stopped)
            return stopped;
    }

    renderData.prepare_frame();
    renderData.isFullbright = fullBright_;
    renderData.lightPreviews.clear();
    lighting_.validate_display(renderData);
    float const interpolation = presentation.interpolation();
    if (!in_world()) {
        renderData.tiles.clear();
        renderData.parallaxLayers.clear();
        renderData.entityDrawables.clear();
        renderData.particles.clear();
        return {};
    }

    // If we're dimming the world, then that takes priority
    float dimRatio = worldDimTimer_.remaining_fraction();

    // Spends 80% of the time at pitch black with 10% ramp up and down

    worldDimColor_ = {};
    // always reset this to prevent persistent dimming from other sources
    if (dimRatio) {
        if (dimRatio <= 0.1f) {
            worldDimLevel_ = dimRatio / 0.1f;
        } else if (dimRatio >= 0.9f) {
            worldDimLevel_ = (1 - dimRatio) / (1 - 0.9f);
        } else {
            worldDimLevel_ = 1.0f;
        }
    }

    previewTiles_.clear();

    renderData.geometry = worldState_.geometry();
    particles_->sample_particles(interpolation, renderData.particles);

    RectI window = clientState_->window();
    RectI tileRange = window.padded(bufferTiles);
    renderData.tileMinPosition = tileRange.min();

    if (!fullBright_) {
        ClientRenderCallback lightingCallback(tileDrawer, presentation, presentationTimestep_);
        lightingCallback.lightSources = std::move(gatherLights_);
        lightingCallback.lightSources.clear();
        auto lights = entityMap_->for_all_entities(
            [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                if (startupHiddenEntities_.contains(entity->entity_id()))
                    return {};
                auto sample = sample_entity(*entity, presentation);
                lightingCallback.positionOffset = sample.offset;
                lightingCallback.sampleContext = sample.context;
                return entity->render_light_sources(lightingCallback);
            });
        if (lights) {
            // Particle lights are spread lights in sampled order, after all entity lights.
            for (auto const& particle : renderData.particles)
                if (particle.light != Color::PALETTE_CLEAR)
                    lightingCallback.lightSources.push_back(
                        {.position = particle.position, .color = particle.light.to_rgb_f()});
        }
        gatherLights_.swap(lightingCallback.lightSources);
        if (!lights)
            return lights;

        // Pad by one tile so lights spread correctly across the frame's edges.
        if (auto prepared = prepare_lighting_(content, window.padded(1), gatherLights_, renderData);
            !prepared)
            return prepared;
    }

    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    static std::array<String, 2> const pulseKeys{"interactivePulseAmount", "interactivePulseRate"};
    auto pulse = highlight_settings_(*assets, interactivePulseSettings_, pulseKeys);
    if (!pulse)
        return std::unexpected(std::move(pulse.error()));
    auto const& [pulseAmount, pulseRate] = *pulse;
    float pulseLevel =
        1 - pulseAmount * 0.5 *
                (std::sin(2 * std::numbers::pi * pulseRate *
                          std::chrono::time_point_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() + std::chrono::microseconds(500))
                              .time_since_epoch()
                              .count() /
                          1000.0) +
                 1);

    bool inspecting = mainPlayer_->inspecting();

    EntityId playerAimInteractive = NULL_ENTITY_ID;
    {
        auto result59 = this->root().configuration();
        if (!result59)
            return std::unexpected(std::move(result59.error()));
        auto result60 = (std::move(*result59))->get("interactiveHighlight");
        if (!result60)
            return std::unexpected(std::move(result60.error()));
        auto result61 = (std::move(*result60)).to_bool();
        if (!result61)
            return std::unexpected(std::move(result61.error()));
        if ((std::move(*result61))) {
            {
                auto result62 = mainPlayer_->best_interaction_entity(false);
                if (!result62)
                    return std::unexpected(std::move(result62.error()));
                if (auto entity = (std::move(*result62))) {
                    playerAimInteractive = entity->entity_id();
                }
            }
        }
    }

    auto directives = directive_parameters_();
    std::shared_ptr<ImageMetadataDatabase const> imageMetadata;
    auto acquireMetadata = [&]() -> std::expected<void, StarException> {
        if (!imageMetadata) {
            auto loaded = content.get<ImageMetadataDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            imageMetadata = std::move(*loaded);
        }
        return {};
    };
    std::size_t drawableIndex = 0;
    auto result72 = entityMap_->for_all_entities(
        [&, &self = *this](
            std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            if (self.startupHiddenEntities_.contains(entity->entity_id())) {
                return {};
            }

            if (drawableIndex == renderData.entityDrawables.size())
                renderData.entityDrawables.push_back({});
            auto& ed = renderData.entityDrawables[drawableIndex++];
            auto const type = entity->entity_type();
            ed.castsWaterSpriteShadow = type == EntityType::Player || type == EntityType::Npc ||
                                        type == EntityType::Monster || type == EntityType::Plant ||
                                        type == EntityType::PlantDrop;
            auto sample = self.sample_entity(*entity, presentation);
            ClientRenderCallback renderCallback(tileDrawer, sample.context,
                                                self.presentationTimestep_, sample.offset);
            renderCallback.drawableTarget = ed.layers;

            auto rendered = entity->render(renderCallback);
            if (!rendered) {
                auto const& e = rendered.error();
                if (entity->is_master()) {
                    return std::unexpected(std::move(rendered.error()));
                } else {
                    // this is THEIR problem!!
                    auto issue = Star::print_exception(e, true);
                    auto hash = hash_of(issue);
                    if (!self.entityExceptionsLogged_.contains(hash)) {
                        self.entityExceptionsLogged_.insert(hash);
                    } else {
                        issue = e.what();
                    }

                    if (!ENTITY_TYPE_NAMES)
                        return std::unexpected(ENTITY_TYPE_NAMES.error());
                    auto result63 = ENTITY_TYPE_NAMES->get_right(entity->entity_type());
                    if (!result63)
                        return std::unexpected(std::move(result63.error()));
                    auto result64 =
                        self.root()
                            .logger()
                            .error("WorldClient: Exception caught in {}::render ({}): {}",
                                   result63->get(), entity->entity_id(), issue);
                    if (!result64)
                        return std::unexpected(std::move(result64.error()));
                    auto toolUser = as<ToolUserEntity>(entity);
                    String image = "/rendering/sprites/error.png";
                    if (toolUser) {
                        auto result65 = enum_name<DIRECTION_NAMES>(toolUser->facing_direction());
                        if (!result65)
                            return std::unexpected(std::move(result65.error()));
                        image = Star::format("/rendering/sprites/error_{}.png", *result65);
                    }
                    Color color =
                        Color::rgb_f(0.8f + static_cast<float>(std::sin(self.currentTime_ *
                                                                        std::numbers::pi * 2.0)) *
                                                0.2f,
                                     0.0f, 0.0f);
                    if (auto loaded = acquireMetadata(); !loaded)
                        return loaded;
                    auto result67 = Drawable::make_image(*imageMetadata, image, 1.0f / TILE_PIXELS,
                                                         true, entity->position(), color);
                    if (!result67)
                        return std::unexpected(std::move(result67.error()));
                    auto drawable = (std::move(*result67));
                    drawable.fullbright = true;
                    auto result68 = renderCallback.add_drawable(std::move(drawable),
                                                                RENDER_LAYER_MIDDLE_PARTICLE);
                    if (!result68)
                        return std::unexpected(std::move(result68.error()));
                }
            }

            if (auto selected = select_directive(directives, entity->entity_id())) {
                for (auto& layer : ed.layers) {
                    for (auto& d : layer.second) {
                        if (d.is_image()) {
                            if (auto loaded = acquireMetadata(); !loaded)
                                return loaded;
                            auto result70 = d.image_part().add_directives(*imageMetadata,
                                                                          selected->get(), true);
                            if (!result70)
                                return std::unexpected(std::move(result70.error()));
                        }
                    }
                }
            }

            if (self.interactiveHighlightMode_ ||
                (!inspecting && entity->entity_id() == playerAimInteractive)) {
                if (auto interactive = as<InteractiveEntity>(entity)) {
                    if (interactive->is_interactive()) {
                        ed.highlightEffect.type = EntityHighlightEffectType::Interactive;
                        ed.highlightEffect.level = pulseLevel;
                    }
                }
            } else if (inspecting) {
                if (auto inspectable = as<InspectableEntity>(entity)) {
                    auto result71 = self.mainPlayer_->inspection_highlight(inspectable);
                    if (!result71)
                        return std::unexpected(std::move(result71.error()));
                    ed.highlightEffect = (std::move(*result71));
                    ed.highlightEffect.level *= self.inspectionFlickerMultiplier_;
                }
            }

            self.previewTiles_.append_range(std::move(renderCallback.previewTiles));
            renderData.overheadBars.append_range(std::move(renderCallback.overheadBars));
            return {};
        },
        [](std::shared_ptr<Entity> const& a, std::shared_ptr<Entity> const& b) {
            return a->entity_id() < b->entity_id();
        });
    if (!result72)
        return std::unexpected(std::move(result72.error()));
    renderData.entityDrawables.resize(drawableIndex);

    auto result73 = this->root().workers();
    if (!result73)
        return std::unexpected(std::move(result73.error()));
    auto result74 =
        tileArray_
            ->tile_each_to(result73->get(), renderData.tiles, tileRange,
                           [](RenderTile& renderTile, Vec2I const&,
                              ClientTile const& clientTile) -> std::expected<void, StarException> {
                               renderTile.foreground = clientTile.foreground;
                               renderTile.foregroundMod = clientTile.foregroundMod;

                               renderTile.background = clientTile.background;
                               renderTile.backgroundMod = clientTile.backgroundMod;

                               renderTile.foregroundHueShift = clientTile.foregroundHueShift;
                               renderTile.foregroundModHueShift = clientTile.foregroundModHueShift;
                               renderTile.foregroundColorVariant =
                                   clientTile.foregroundColorVariant;
                               renderTile.foregroundDamageType =
                                   clientTile.foregroundDamage.damage_type();
                               renderTile.foregroundDamageLevel = float_to_byte(
                                   clientTile.foregroundDamage.damage_effect_percentage());

                               renderTile.backgroundHueShift = clientTile.backgroundHueShift;
                               renderTile.backgroundModHueShift = clientTile.backgroundModHueShift;
                               renderTile.backgroundColorVariant =
                                   clientTile.backgroundColorVariant;
                               renderTile.backgroundDamageType =
                                   clientTile.backgroundDamage.damage_type();
                               renderTile.backgroundDamageLevel = float_to_byte(
                                   clientTile.backgroundDamage.damage_effect_percentage());

                               renderTile.liquidId = clientTile.liquid.liquid;
                               renderTile.liquidLevel = float_to_byte(clientTile.liquid.level);
                               return {};
                           });
    if (!result74)
        return std::unexpected(std::move(result74.error()));

    for (auto&& pair : predictedTiles_) {
        Vec2I tileArrayPos(worldState_.geometry().pdiff(pair.first[0],
                                                        renderData.tileMinPosition[0]),
                           pair.first[1] - renderData.tileMinPosition[1]);
        if (tileArrayPos[0] >= 0 &&
            tileArrayPos[0] < static_cast<int>(renderData.tiles.extent(0)) &&
            tileArrayPos[1] >= 0 &&
            tileArrayPos[1] < static_cast<int>(renderData.tiles.extent(1))) {
            RenderTile& renderTile = renderData.tiles(tileArrayPos[0], tileArrayPos[1]);
            auto& prediction = pair.second;
            if (prediction.liquidRemainder || prediction.liquidDelta) {
                auto liquid = prediction.effective_liquid(
                    {renderTile.liquidId, byte_to_float(renderTile.liquidLevel)});
                renderTile.liquidId = liquid.liquid;
                renderTile.liquidLevel = float_to_byte(liquid.level, true);
            }

            prediction.apply(renderTile);
        }
    }

    for (auto const& previewTile : previewTiles_) {
        if (!fullBright_ && (previewTile.updateLight || previewTile.liqId != EMPTY_LIQUID_ID)) {
            renderData.lightPreviews.push_back(
                {previewTile.position,
                 previewTile.updateLight ? std::optional(previewTile.light) : std::nullopt,
                 previewTile.liqId});
        }
        Vec2I tileArrayPos(worldState_.geometry().pdiff(previewTile.position[0],
                                                        renderData.tileMinPosition[0]),
                           previewTile.position[1] - renderData.tileMinPosition[1]);
        if (tileArrayPos[0] >= 0 &&
            tileArrayPos[0] < static_cast<int>(renderData.tiles.extent(0)) &&
            tileArrayPos[1] >= 0 &&
            tileArrayPos[1] < static_cast<int>(renderData.tiles.extent(1))) {
            RenderTile& renderTile = renderData.tiles(tileArrayPos[0], tileArrayPos[1]);

            auto material = previewTile.matId;
            auto hueShift = previewTile.hueShift;
            auto colorVariant = previewTile.colorVariant;
            if (previewTile.updateMatId) {
                if (previewTile.foreground) {
                    renderTile.foreground = material;
                    renderTile.foregroundHueShift = hueShift;
                    renderTile.foregroundColorVariant = colorVariant;
                } else {
                    renderTile.background = material;
                    renderTile.backgroundHueShift = hueShift;
                    renderTile.backgroundColorVariant = colorVariant;
                }
            }

            if (previewTile.liqId != EMPTY_LIQUID_ID) {
                renderTile.liquidId = previewTile.liqId;
                renderTile.liquidLevel = 255;
            }
        }
    }

    this->root().log_map().set("client_render_particle_count", renderData.particles.size());

    renderData.skyRenderData = sky_->render_data(interpolation);

    auto biomeResult = main_environment_biome_();
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    auto const& environmentBiome = *biomeResult;

    if (environmentBiome)
        set_parallax(environmentBiome->parallax);

    auto weatherDomain = current_weather_domain_();
    if (!weatherDomain)
        return std::unexpected(std::move(weatherDomain.error()));
    auto weatherAsset =
        weatherDomain->get() == weatherDomain_ ? weather_->weather_parallax() : std::nullopt;
    if (auto updated = update_weather_parallax_(**assets, weatherAsset, environmentBiome); !updated)
        return std::unexpected(std::move(updated.error()));

    auto layers = renderData.parallaxLayers.sample_sources(currentParallax_, nextParallax_,
                                                           weatherParallax_.overlay);
    if (!layers.empty()) {
        float const remaining = parallaxFadeTimer_.remaining_fraction();
        float const currentAlpha = std::min(1.0f, remaining * 2);
        float const nextAlpha = std::min(1.0f, (1.0f - remaining) * 2);
        float const weatherIntensity = weather_->weather_intensity();
        bool const fading = !parallaxFadeTimer_.ready();
        float const windInterpolation =
            renderData.skyRenderData.epochTime == sky_->epoch_time() ? 1.0f : interpolation;
        auto const windTimeSample = parallaxWindTime_.sample(windInterpolation);
        std::shared_ptr<FunctionDatabase const> functions;
        for (auto& sample : layers) {
            auto const& layer = sample.layer.get();
            if (sample.sourceIndex == 0)
                sample.alpha = fading ? currentAlpha : layer.alpha;
            else if (sample.sourceIndex == 1)
                sample.alpha = nextAlpha;
            else
                sample.alpha = layer.alpha * weatherIntensity;
            sample.parallaxOffset = layer.parallaxOffset;
            sample.speed = layer.speed;

            if (layer.followsWind || layer.windSpeedMultiplier) {
                double windTime;
                float horizontalSpeed = layer.speed[0];
                if (layer.followsWind) {
                    // Texture offsets move imagery in the opposite direction.
                    horizontalSpeed = -std::abs(horizontalSpeed);
                    windTime = layer.windSpeedMultiplier
                                   ? windTimeSample[2] * *layer.windSpeedMultiplier
                                   : windTimeSample[0];
                } else {
                    windTime = windTimeSample[1] * *layer.windSpeedMultiplier;
                }

                sample.parallaxOffset[0] += horizontalSpeed * windTime / sky_->day_length();
                sample.speed[0] = 0.0f;
            }

            if (!layer.timeOfDayCorrelation.empty()) {
                if (!functions) {
                    auto database = content.get<FunctionDatabase>();
                    if (!database)
                        return std::unexpected(std::move(database.error()));
                    functions = std::move(*database);
                }
                auto correlation = functions->named_function(layer.timeOfDayCorrelation);
                if (!correlation)
                    return std::unexpected(std::move(correlation.error()));
                auto factor = (*correlation)->evaluate(sky_->time_of_day() / sky_->day_length());
                if (!factor)
                    return std::unexpected(std::move(factor.error()));
                sample.alpha *= std::clamp(static_cast<float>(*factor), 0.0f, 1.0f);
            }
        }
    }

    auto overlayToDrawable =
        [&acquireMetadata, &imageMetadata](
            WorldStructure::Overlay const& overlay) -> std::expected<Drawable, StarException> {
        if (auto loaded = acquireMetadata(); !loaded)
            return std::unexpected(std::move(loaded.error()));
        auto result89 = Drawable::make_image(*imageMetadata, overlay.image, 1.0f / TILE_PIXELS,
                                             false, overlay.min);
        if (!result89)
            return std::unexpected(std::move(result89.error()));
        Drawable drawable = (std::move(*result89));
        drawable.fullbright = overlay.fullbright;
        return drawable;
    };

    for (auto const& overlay : centralStructure_.background_overlays()) {
        auto drawable = overlayToDrawable(overlay);
        if (!drawable) {
            return std::unexpected(std::move(drawable.error()));
        }
        renderData.backgroundOverlays.push_back(std::move(*drawable));
    }
    for (auto const& overlay : centralStructure_.foreground_overlays()) {
        auto drawable = overlayToDrawable(overlay);
        if (!drawable) {
            return std::unexpected(std::move(drawable.error()));
        }
        renderData.foregroundOverlays.push_back(std::move(*drawable));
    }

    renderData.dimLevel = worldDimLevel_;
    renderData.dimColor = worldDimColor_;
    return {};
}

List<std::shared_ptr<AudioInstance>> WorldClient::pull_pending_audio() {
    return std::exchange(samples_, {});
}

List<std::shared_ptr<AudioInstance>> WorldClient::pull_pending_music() {
    return std::exchange(music_, {});
}

void WorldClient::dim_world() {
    worldDimTimer_.reset();
}

bool WorldClient::interactive_highlight_mode() const {
    return interactiveHighlightMode_;
}

void WorldClient::set_interactive_highlight_mode(bool enabled) {
    interactiveHighlightMode_ = enabled;
}

void WorldClient::set_parallax(std::shared_ptr<Parallax> const& newParallax) {
    if (!newParallax)
        return;
    if (!currentParallax_) {
        currentParallax_ = newParallax;
    } else if (parallaxFadeTimer_.ready() && newParallax != currentParallax_) {
        nextParallax_ = newParallax;
        parallaxFadeTimer_.reset();
    } else if (nextParallax_ && newParallax == currentParallax_) {
        currentParallax_.swap(nextParallax_);
        parallaxFadeTimer_.invert();
    }
}

std::expected<void, StarException>
WorldClient::update_weather_parallax_(Assets const& assets,
                                      std::optional<std::reference_wrapper<String const>> asset,
                                      std::shared_ptr<Biome const> const& biome) {
    auto const& cached = weatherParallax_;
    // A live overlay survives reload until its weather or biome changes.
    if (biome == cached.biome &&
        (asset ? cached.asset && asset->get() == *cached.asset : !cached.asset))
        return {};

    WeatherParallax pending{.asset = {}, .biome = biome, .overlay = {}};
    if (asset) {
        auto const& path = asset->get();
        auto exists = assets.asset_exists(path);
        if (!exists)
            return std::unexpected(std::move(exists.error()));

        if (*exists) {
            auto createOverlay = [&]() -> std::expected<std::shared_ptr<Parallax>, StarException> {
                if (biome && biome->parallax)
                    return biome->parallax->create_overlay(path);

                std::optional<TreeVariant> treeVariant;
                if (biome) {
                    if (auto tree = biome->surfacePlaceables.first_tree())
                        treeVariant.emplace(tree->get());
                }
                return Parallax::create(this->root(), path, worldTemplate_->world_seed(),
                                        worldTemplate_->surface_level(),
                                        biome ? biome->hueShift : 0.0f, std::move(treeVariant));
            };
            auto overlay = createOverlay();
            if (!overlay)
                return std::unexpected(std::move(overlay.error()));
            auto faded = (*overlay)->fade_to_sky_color(sky_->main_sky_color());
            if (!faded)
                return std::unexpected(std::move(faded.error()));
            pending.overlay = std::move(*overlay);
        }
        pending.asset.emplace(path);
    }
    weatherParallax_ = std::move(pending);
    return {};
}

void WorldClient::override_gravity(float gravity) {
    overrideGravity_ = gravity;
}

void WorldClient::reset_gravity() {
    overrideGravity_ = {};
}

bool WorldClient::full_bright() const {
    return fullBright_;
}

void WorldClient::set_full_bright(bool fullBright) {
    if (fullBright_ != fullBright) {
        fullBright_ = fullBright;
        lighting_.reset();
    }
}

bool WorldClient::async_lighting() const {
    return asyncLighting_;
}

void WorldClient::set_async_lighting(bool asyncLighting) {
    if (asyncLighting_ != asyncLighting) {
        asyncLighting_ = asyncLighting;
        lighting_.reset();
    }
}

bool WorldClient::collision_debug() const {
    return collisionDebug_;
}

void WorldClient::set_collision_debug(bool collisionDebug) {
    collisionDebug_ = collisionDebug;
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
    auto& root = this->root();
    auto binding = root.content().pin();
    auto const& content = binding.snapshot();
    std::shared_ptr<MaterialDatabase const> materialDatabase;
    std::shared_ptr<ItemDatabase const> itemDatabase;
    std::shared_ptr<EntityFactory const> entityFactory;

    for (auto const& packet : packets) {
        if (!in_world() && !is<WorldStartPacket>(packet)) {
            auto typeName = packet_type_name(packet->type());
            if (!typeName)
                return std::unexpected(std::move(typeName.error()));
            auto result94 =
                this->root()
                    .logger()
                    .error("WorldClient received packet type {} while not in world", *typeName);
            if (!result94)
                return std::unexpected(std::move(result94.error()));
        }

        if (auto worldStartPacket = as<WorldStartPacket>(packet)) {
            auto result95 = init_world_(*worldStartPacket);
            if (!result95)
                return std::unexpected(std::move(result95.error()));
        } else if (auto worldStopPacket = as<WorldStopPacket>(packet)) {
            auto result96 =
                this->root().logger().info("Client received world stop packet, leaving: {}",
                                           worldStopPacket->reason);
            if (!result96)
                return std::unexpected(std::move(result96.error()));
            auto result97 = clear_world_();
            if (!result97)
                return std::unexpected(std::move(result97.error()));
        } else if (auto entityCreate = as<EntityCreatePacket>(packet)) {
            if (auto acquired = load_packet_database(content, entityFactory); !acquired)
                return acquired;

            auto const rules = clientState_->net_compatibility_rules();
            auto loaded = entityFactory->net_load_entity(entityCreate->entityType,
                                                         entityCreate->storeData, rules);
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            auto entity = std::move(*loaded);
            if (auto state = entity->read_net_state(entityCreate->firstNetState, 0.0f, rules);
                !state)
                return std::unexpected(std::move(state.error()));

            // The previous replica survives malformed create data. Free its identity
            // before initializing or registering the successfully decoded replacement.
            auto const entityId = entityCreate->entityId;
            if (entityMap_->entity(entityId)) {
                auto logged = root.logger().error("WorldClient received entity create packet with "
                                                  "duplicate entity id {}, deleting old entity.",
                                                  entityId);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto removed = remove_entity(entityId, false); !removed)
                    return std::unexpected(std::move(removed.error()));
            }

            if (auto initialized = entity->init(*this, entityId, EntityMode::Slave); !initialized)
                return std::unexpected(std::move(initialized.error()));
            if (auto added = entityMap_->add_entity(entity); !added) {
                auto cleared = entity->uninit();
                if (!cleared)
                    return std::unexpected(added.error().with_context(
                        Star::format("Error uninitializing rejected entity: {}",
                                     cleared.error().what())));
                return std::unexpected(std::move(added.error()));
            }

            if (interpolationTracker_.interpolation_enabled()) {
                auto result104 =
                    entity->enable_interpolation(interpolationTracker_.extrapolation_hint());
                if (!result104)
                    return std::unexpected(std::move(result104.error()));

                // Reveal the same replica whose interpolation delay started here.
                startupHiddenEntities_.add(entityId);
                if (auto projectile = as<Projectile>(entity))
                    projectile->set_startup_hidden(true);
                timer(interpolationTracker_.interpolation_lead_time(),
                      [&self = *this, id = entityId,
                       weak = std::weak_ptr(entity)](World&) -> std::expected<void, StarException> {
                          auto spawning = weak.lock();
                          if (!spawning || self.entity(id) != spawning)
                              return {};
                          self.startupHiddenEntities_.remove(id);
                          if (auto projectile = as<Projectile>(spawning))
                              projectile->set_startup_hidden(false);
                          return {};
                      });
            }
        } else if (auto entityUpdateSet = as<EntityUpdateSetPacket>(packet)) {
            auto const interpolationLeadTime = interpolationTracker_.interpolation_lead_time();
            auto const rules = clientState_->net_compatibility_rules();
            auto const& deltas = entityUpdateSet->deltas;
            ByteArray const emptyDelta;
            auto applied = entityMap_->for_all_entities(
                [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                    auto const entityId = entity->entity_id();
                    if (connection_for_entity(entityId) != entityUpdateSet->forConnection)
                        return {};
                    if constexpr (Star::DEBUG_ENABLED)
                        Star::star_assert_failed((entity->is_slave()));
                    auto const delta = deltas.find_ref(entityId);
                    return entity->read_net_state(delta ? delta->get() : emptyDelta,
                                                  interpolationLeadTime, rules);
                });
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        } else if (auto entityDestroy = as<EntityDestroyPacket>(packet)) {
            if (auto entity = entityMap_->entity(entityDestroy->entityId)) {
                auto result107 =
                    entity->read_net_state(entityDestroy->finalNetState,
                                           interpolationTracker_.interpolation_lead_time(),
                                           clientState_->net_compatibility_rules());
                if (!result107)
                    return std::unexpected(std::move(result107.error()));

                // Before destroying the entity, we should make sure that the entity is
                // using the absolute latest data, so we disable interpolation.

                if (interpolationTracker_.interpolation_enabled() && entityDestroy->death) {
                    // Delay death packets by the interpolation step to give time for
                    // interpolation to catch up.
                    timer(interpolationTracker_.interpolation_lead_time(),
                          [&self = *this, id = entityDestroy->entityId,
                           weak = std::weak_ptr(entity)](
                              World&) -> std::expected<void, StarException> {
                              auto dying = weak.lock();
                              if (!dying || self.entity(id) != dying)
                                  return {};
                              if (auto disabled = dying->disable_interpolation(); !disabled)
                                  return disabled;
                              return self.remove_entity(id, true);
                          });
                } else {
                    auto result110 = entity->disable_interpolation();
                    if (!result110)
                        return std::unexpected(std::move(result110.error()));
                    auto result111 = remove_entity(entityDestroy->entityId, entityDestroy->death);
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
            auto result = apply_net_tile_array(*tileArray_, *tileArrayUpdate, content,
                                               materialDatabase, predictedTiles_);
            if (!result)
                return result;
        } else if (auto tileUpdate = as<TileUpdatePacket>(packet)) {
            auto const position = worldState_.geometry().xwrap(tileUpdate->position);
            if (auto tile = tileArray_->modify_tile(position)) {
                if (auto loaded = load_packet_database(content, materialDatabase); !loaded)
                    return loaded;
                auto result = apply_net_tile(*tileArray_, tile->get(), position, tileUpdate->tile,
                                             *materialDatabase, predictedTiles_, true);
                if (!result)
                    return result;
            }
        } else if (auto tileDamageUpdate = as<TileDamageUpdatePacket>(packet)) {
            if (auto tile = tileArray_->modify_tile(tileDamageUpdate->position)) {
                if (tileDamageUpdate->layer == TileLayer::Foreground) {
                    tile->get().foregroundDamage = tileDamageUpdate->tileDamage;
                } else {
                    tile->get().backgroundDamage = tileDamageUpdate->tileDamage;
                }

                damagedBlocks_.add(tileDamageUpdate->position);
            }
        } else if (auto tileModificationFailure = as<TileModificationFailurePacket>(packet)) {
            // The corresponding request owns the refund even if the local player
            // is dead or another character is due to take control.
            for (auto& modification : tileModificationFailure->modifications) {
                auto request = pendingTileEdits_.try_extract_value(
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
            if (auto tile = tileArray_->modify_tile(liquidUpdate->position)) {
                tile->get().liquid = liquidUpdate->liquidUpdate.liquid_level();
            }
        } else if (auto giveItem = as<GiveItemPacket>(packet)) {
            if (headless_) {
                // TODO: call something on world script
            } else {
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
            interpolationTracker_.receive_time_update(stepUpdate->remoteTime);
        } else if (auto environmentUpdatePacket = as<EnvironmentUpdatePacket>(packet)) {
            auto result124 = sky_->read_update(environmentUpdatePacket->skyDelta,
                                               clientState_->net_compatibility_rules());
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
            auto result127 = weather_->read_update(environmentUpdatePacket->weatherDelta,
                                                   clientState_->net_compatibility_rules());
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
                if (auto player =
                        entityMap_->get<Player>(damage->remoteDamageNotification.sourceEntityId)) {
                    auto publicKey = player->get_secret_property_view(SECRET_BROADCAST_PUBLIC_KEY);
                    auto signature =
                        view.substr(SECRET_BROADCAST_PREFIX.size(), curve25519::SIGNATURE_SIZE);
                    auto rawBroadcast = view.substr(FULL_SIZE);
                    if (verify_broadcast_signature_(player, false,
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
                if (auto player =
                        entityMap_->get<Player>(damage->remoteDamageNotification.sourceEntityId)) {
                    auto publicKey =
                        player->effects_animator()->global_tag(LEGACY_VOICE_PUBLIC_KEY);
                    auto signature =
                        view.substr(LEGACY_VOICE_PREFIX.size(), curve25519::SIGNATURE_SIZE);
                    auto raw = view.substr(LEGACY_FULL_SIZE);
                    if (verify_broadcast_signature_(player, true,
                                                    publicKey ? std::span<char const>(
                                                                    publicKey->get().utf8())
                                                              : std::span<char const>{},
                                                    std::span<char const>(signature),
                                                    std::span<char const>(raw)) &&
                        broadcastCallback_) {
                        auto broadcastData = std::string("Voice\0", sizeof("Voice\0") - 1);
                        broadcastData.append(raw);
                        auto handled = broadcastCallback_(player, broadcastData);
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
            auto const& request = incoming->get();
            auto entity = std::holds_alternative<EntityId>(request.entityId)
                              ? entityMap_->entity(std::get<EntityId>(request.entityId))
                              : entityMap_->unique_entity(std::get<String>(request.entityId));

            if (!entity) {
                outgoingPackets_.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(
                                                                      String("Unknown entity")),
                                                                  request.uuid));
            } else if (!entity->is_master()) {
                auto logged = root.logger().error(
                    "Server has sent a scripted entity response for a slave entity");
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                outgoingPackets_.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(String(
                                                                      "Entity delivery error")),
                                                                  request.uuid));
            } else {
                std::weak_ptr const requestWorld = entityMap_;
                auto received =
                    entity->receive_message(request.fromConnection, request.message, request.args);
                if (!received)
                    return std::unexpected(std::move(received.error()));
                // A handler can reenter and change worlds. Never answer an old world's request in the new one.
                if (requestWorld.owner_before(entityMap_) || entityMap_.owner_before(requestWorld))
                    continue;
                if (!*received) {
                    outgoingPackets_.push_back(
                        std::make_shared<
                            EntityMessageResponsePacket>(std::unexpected(String(
                                                             "Message not handled by entity")),
                                                         request.uuid));
                } else if (auto result = std::get_if<Json>(&**received)) {
                    outgoingPackets_.push_back(
                        std::make_shared<EntityMessageResponsePacket>(std::move(*result),
                                                                      request.uuid));
                } else {
                    entityMessagePromises_.insert_or_assign(request.uuid,
                                                            std::get<RpcPromise<Json>>(
                                                                std::move(**received)));
                }
            }
        } else if (auto incoming = packet
                                       ? as_ref<EntityMessageResponsePacket>(std::as_const(*packet))
                                       : std::nullopt) {
            auto const& reply = incoming->get();
            if (auto response = entityMessageResponses_.try_extract_value(reply.uuid)) {
                auto delivered = reply.response ? response->fulfill(*reply.response)
                                                : response->fail(reply.response.error());
                if (!delivered)
                    return std::unexpected(std::move(delivered.error()));
            } else {
                auto logged =
                    root.logger().warn("EntityMessageResponse received for unknown context [{}]!",
                                       reply.uuid.hex());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
            }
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
            outgoingPackets_.push_back(
                std::make_shared<EntityInteractResultPacket>(std::move(*result).value_or(
                                                                 InteractAction{}),
                                                             incoming->requestId,
                                                             incoming->interactRequest.sourceId));
        } else if (auto incoming = as<EntityInteractResultPacket>(packet)) {
            if (auto response =
                    entityInteractionResponses_.try_extract_value(incoming->requestId)) {
                auto delivered = incoming->action ? response->fulfill(incoming->action)
                                                  : response->fail("no interaction result");
                if (!delivered)
                    return std::unexpected(std::move(delivered.error()));
            }
        } else if (auto setPlayerStart = as<SetPlayerStartPacket>(packet)) {
            playerStart_ = setPlayerStart->playerStart;
            respawnInWorld_ = setPlayerStart->respawnInWorld;
        } else if (auto findUniqueEntityResponse = as<FindUniqueEntityResponsePacket>(packet)) {
            for (auto& promise :
                 std::exchange(findUniqueEntityResponses_[findUniqueEntityResponse->uniqueEntityId],
                               {})) {
                if (findUniqueEntityResponse->entityPosition) {
                    auto result145 = promise.fulfill(*findUniqueEntityResponse->entityPosition);
                    if (!result145)
                        return std::unexpected(std::move(result145.error()));
                } else {
                    auto result146 = promise.fail("Unknown entity");
                    if (!result146)
                        return std::unexpected(std::move(result146.error()));
                }
            }
        } else if (auto worldLayoutUpdate = as<WorldLayoutUpdatePacket>(packet)) {
            auto result147 = WorldLayout::create(this->root(), worldLayoutUpdate->layoutData);
            if (!result147)
                return std::unexpected(std::move(result147.error()));
            worldTemplate_->set_world_layout((std::move(*result147)));
        } else if (auto worldParametersUpdate = as<WorldParametersUpdatePacket>(packet)) {
            auto parameters =
                net_load_visitable_world_parameters(worldParametersUpdate->parametersData.span());
            if (!parameters)
                return std::unexpected(std::move(parameters.error()));
            if (auto applied = worldTemplate_->set_world_parameters(std::move(*parameters));
                !applied)
                return applied;
        } else if (auto pongPacket = as<PongPacket>(packet)) {
            receive_pong_(pongPacket->time);
        } else {
            auto result151 =
                this->root().logger().error("Improper packet type {} received by client",
                                            static_cast<int>(packet->type()));
            if (!result151)
                return std::unexpected(std::move(result151.error()));
        }
    }
    return {};
}

List<std::shared_ptr<Packet>> WorldClient::get_outgoing_packets() {
    return std::move(outgoingPackets_);
}

MessageResponseResult WorldClient::receive_message(ConnectionId fromConnection,
                                                   String const& message, JsonArray const& args) {
    auto binding = root().content().pin();
    expiryTimer_.reset();
    if (!in_world()) {
        // script contexts aren't active to handle this message
        return {};
    }
    for (auto const& entry : scriptContexts_) {
        auto response = recover_lua_script_error(
            entry.second->handle_message(message, fromConnection == SERVER_CONNECTION_ID, args));
        if (!response || *response)
            return response;
    }
    return std::nullopt;
}

std::shared_ptr<WorldClient::ScriptComponent>
WorldClient::script_context(String const& contextName) {
    if (auto context = scriptContexts_.find_ref(contextName))
        return context->get();
    else
        return nullptr;
}

std::expected<void, StarException> WorldClient::update(float dt) {
    auto binding = root().content().pin();
    expiryTimer_.tick(dt);
    if (!in_world()) {
        return {};
    }
    if (!headless_) {
        if (auto revived = revive_secondary_players_(); !revived)
            return revived;
        presentationTimestep_ = dt;
        worldDimTimer_.tick(dt);
        parallaxFadeTimer_.tick(dt);
        if (parallaxFadeTimer_.ready() && nextParallax_)
            currentParallax_ = std::move(nextParallax_);
        auto begun = entityMap_->for_all_entities(
            [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                auto& state = entityPresentation_[entity->entity_id()];
                auto epoch = entity->presentation_epoch();
                if (state.instance.lock() != entity || state.epoch != epoch) {
                    state.instance = entity;
                    state.epoch = epoch;
                    state.position.reset(entity->position());
                    state.continuous = false;
                } else {
                    state.position.advance(entity->position());
                    state.continuous = true;
                }
                return {};
            });
        if (!begun)
            return begun;
    }

    auto result153 = binding.snapshot().get<Assets>();
    if (!result153)
        return std::unexpected(std::move(result153.error()));
    auto assets = (std::move(*result153));

    auto const expireTime =
        std::min(latency_ + std::chrono::milliseconds(800), std::chrono::milliseconds(2000));
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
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

    if (!headless_) {
        // Compare actual tags, not a published-once flag: scripts may replace or
        // remove either tag, and the main player may be rebound on world entry.
        auto publicKey = mainPlayer_->get_secret_property_view(SECRET_BROADCAST_PUBLIC_KEY);
        if (!publicKey || publicKey->utf8() != broadcastPublicKey_.utf8()) {
            auto published =
                mainPlayer_->set_secret_property(SECRET_BROADCAST_PUBLIC_KEY, broadcastPublicKey_);
            if (!published)
                return std::unexpected(std::move(published.error()));
        }
        auto legacyKey = mainPlayer_->effects_animator()->global_tag(LEGACY_VOICE_PUBLIC_KEY);
        if (!legacyKey || legacyKey->get() != broadcastPublicKey_)
            mainPlayer_->effects_animator()->set_global_tag(LEGACY_VOICE_PUBLIC_KEY,
                                                            broadcastPublicKey_);
    }

    worldState_.advance_step();
    currentTime_ += dt;
    interpolationTracker_.update(currentTime_);

    List<WorldAction> triggeredActions;
    timers_.filter([&triggeredActions, dt](std::pair<float, WorldAction>& timer) {
        if ((timer.first -= dt) <= 0) {
            triggeredActions.push_back(std::move(timer.second));
            return false;
        }
        return true;
    });

    if (!triggeredActions.empty()) {
        auto const world = entityMap_;
        for (auto const& action : triggeredActions) {
            if (auto triggered = action(*this); !triggered)
                return triggered;
            // A callback may close or replace the world, including the rest of this batch.
            if (entityMap_ != world)
                return {};
        }
    }

    List<EntityId> toRemove;
    List<EntityId> clientPresenceEntities;
    auto result160 = entityMap_->update_all_entities(
        [&, &self = *this](
            std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            auto updated = entity->update(dt, self.worldState_.current_step());
            if (!updated) {
                auto const& e = updated.error();
                if (entity->is_master()) {
                    return std::unexpected(std::move(updated.error()));
                } else {
                    // this is THEIR problem!!
                    auto issue = Star::print_exception(e, true);
                    auto hash = hash_of(issue);
                    if (!self.entityExceptionsLogged_.contains(hash)) {
                        self.entityExceptionsLogged_.insert(hash);
                    } else {
                        issue = e.what();
                    }

                    if (!ENTITY_TYPE_NAMES)
                        return std::unexpected(ENTITY_TYPE_NAMES.error());
                    auto result156 = ENTITY_TYPE_NAMES->get_right(entity->entity_type());
                    if (!result156)
                        return std::unexpected(std::move(result156.error()));
                    auto result157 =
                        self.root()
                            .logger()
                            .error("WorldClient: Exception caught in {}::update ({}): {}",
                                   result156->get(), entity->entity_id(), issue);
                    if (!result157)
                        return std::unexpected(std::move(result157.error()));
                }
            }

            {
                auto result159 = entity->should_destroy();
                if (!result159)
                    return std::unexpected(std::move(result159.error()));
                if ((std::move(*result159)) && entity->entity_mode() == EntityMode::Master) {
                    toRemove.push_back(entity->entity_id());
                }
            }
            if (entity->is_master() &&
                entity->client_entity_mode() == ClientEntityMode::ClientPresenceMaster) {
                clientPresenceEntities.push_back(entity->entity_id());
            }
            return {};
        },
        [](std::shared_ptr<Entity> const& a, std::shared_ptr<Entity> const& b) {
            return a->entity_type() < b->entity_type();
        });
    if (!result160)
        return std::unexpected(std::move(result160.error()));
    if (headless_) {
        if (entityMap_->size() > 0) {
            expiryTimer_.reset();
        } else if (expiryTimer_.ready()) {
            // world has had no entities and isn't being used, destroy it
            request_destroy();
        }
    }

    RectI particleRegion;
    if (!headless_) {
        auto const clientWindow = clientState_->window();
        auto const center = RectF(clientWindow).center();
        sky_->set_altitude(center[1]);
        auto result161 = clientConfig_.get_int("particleRegionPadding");
        if (!result161)
            return std::unexpected(std::move(result161.error()));
        particleRegion = clientWindow.padded((std::move(*result161)));
        // Weather generation is layer-scoped, but the particle manager also owns
        // particles from entities, materials, and effects and must retain the full
        // client region.
        RectI weatherParticleRegion;
        if (!clientWindow.is_empty()) {
            auto layer = worldTemplate_->weather_layer_at(Vec2I::floor(center));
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
    clientState_->set_client_presence_entities(std::move(clientPresenceEntities));

    for (auto&& pair : scriptContexts_) {
        auto result163 = recover_lua_script_error(pair.second->update(pair.second->update_dt(dt)));
        if (!result163)
            return std::unexpected(std::move(result163.error()));
    }

    if (auto updated = damageManager_->update(dt); !updated)
        return updated;
    if (auto presented = handle_damage_notifications_(binding.snapshot()); !presented)
        return presented;

    if (!headless_) {
        parallaxWindTime_.begin_update(sky_->epoch_time());
        sky_->begin_update();
    }
    auto result166 = sky_->update(dt);
    if (!result166)
        return std::unexpected(std::move(result166.error()));

    auto result167 = weather_->update(dt);
    if (!result167)
        return std::unexpected(std::move(result167.error()));

    if (!headless_) {
        static std::array<String, 1> const flickerKeys{"inspectionFlickerAmount"};
        auto flicker = highlight_settings_(assets, inspectionFlickerSettings_, flickerKeys);
        if (!flicker)
            return std::unexpected(std::move(flicker.error()));
        auto flickerSample = this->root().random().uniform_float(1 - (*flicker)[0], 1);
        if (!flickerSample)
            return std::unexpected(std::move(flickerSample.error()));
        inspectionFlickerMultiplier_ = *flickerSample;
        double parallaxEpoch = sky_->epoch_time();
        auto weatherDomain = current_weather_domain_();
        if (!weatherDomain)
            return std::unexpected(std::move(weatherDomain.error()));
        bool const weatherInDomain = weatherDomain->get() == weatherDomain_;
        parallaxWindTime_.update(parallaxEpoch, weatherInDomain ? weather_->wind() : 0.0f);
        // Drop requests and item grants are connection-scoped; the server picks
        // up on behalf of its current main player. Publish a focus change first.
        if (!mainPlayer_->is_dead() && !mainPlayerStatePending_ && !drainingItemRequests_) {
            // Clear requestedDrops_ every so often in case of entity id reuse or
            // desyncs etc
            {
                auto result168 = clientConfig_.get_int("itemRequestReset");
                if (!result168)
                    return std::unexpected(std::move(result168.error()));
                if (worldState_.current_step() % (std::move(*result168)) == 0) {
                    requestedDrops_.clear();
                }
            }

            auto const playerPosition = mainPlayer_->position();
            auto drops = entityMap_->query<ItemDrop>(
                RectF::with_center(playerPosition, Vec2F::filled(2.0f * DROP_DIST)));
            if (!drops)
                return std::unexpected(std::move(drops.error()));
            for (auto const& drop : *drops) {
                auto const id = drop->entity_id();
                if (requestedDrops_.contains(id) || !drop->pickup_available() ||
                    !(worldState_.geometry()
                          .diff(drop->position(), playerPosition)
                          .magnitude_squared() < square(DROP_DIST)))
                    continue;

                auto capacity = mainPlayer_->items_can_hold(drop->item());
                if (!capacity)
                    return std::unexpected(std::move(capacity.error()));
                if (*capacity == 0) {
                    requestedDrops_.add(id);
                    continue;
                }

                auto taken = drop->take_by(mainPlayer_->entity_id(),
                                           static_cast<float>(latency_.count()) / 1000);
                if (!taken)
                    return std::unexpected(std::move(taken.error()));
                if (!*taken)
                    continue;
                requestedDrops_.add(id);
                startupHiddenEntities_.erase(id);
                outgoingPackets_.push_back(std::make_shared<RequestDropPacket>(id));
                ++itemRequestSequence_;
            }
        } else {
            requestedDrops_.clear();
        }

        auto result176 = spark_damaged_blocks_(binding.snapshot());
        if (!result176)
            return std::unexpected(std::move(result176.error()));

        particles_->add_particles(weather_->pull_new_particles());
        auto result177 = particles_->update(dt, RectF(particleRegion), weather_->wind());
        if (!result177)
            return std::unexpected(std::move(result177.error()));
        // Entity events are born at this completed tick's state. Unlike weather,
        // they must not integrate/age for the timestep that produced their birth.
        auto directives = directive_parameters_();
        auto events = entityMap_->for_all_entities(
            [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                // The removal path performs the final live-event drain before destroy().
                // Collectors may synthesize effects, so a queued death must not run both.
                if (toRemove.contains(entity->entity_id()))
                    return {};
                // Offscreen entities still emit once per tick. Startup-hidden entities
                // consume their queues without exposing effects before their spawn.
                bool hidden = startupHiddenEntities_.contains(entity->entity_id());
                std::optional<std::reference_wrapper<List<std::shared_ptr<AudioInstance>>>>
                    deferredLoops;
                if (hidden) {
                    auto& pending = hiddenEntityAudio_[entity->entity_id()];
                    if (pending.instance.lock() != entity) {
                        pending.instance = entity;
                        pending.loops.clear();
                    }
                    deferredLoops = pending.loops;
                }
                NullRenderCallback hiddenEvents(deferredLoops);
                eventRenderCallback_.clear();
                auto collected = entity->collect_render_events(
                    hidden ? static_cast<RenderCallback&>(hiddenEvents)
                           : static_cast<RenderCallback&>(eventRenderCallback_));
                auto publish = [&] {
                    if (hidden)
                        return;
                    if (auto pending = hiddenEntityAudio_.try_extract_value(entity->entity_id())) {
                        if (pending->instance.lock() == entity)
                            for (auto& audio : pending->loops)
                                if (!audio->finished())
                                    samples_.push_back(std::move(audio));
                    }
                    publish_entity_events_(eventRenderCallback_,
                                           select_directive(directives, entity->entity_id()));
                };
                if (!collected && entity->entity_type() == EntityType::Projectile) {
                    publish();
                    if (entity->is_master())
                        return std::unexpected(std::move(collected.error()));
                    return report_projectile_effect_failure_(entity->entity_id(),
                                                             collected.error());
                }
                if (!collected) {
                    if (entity->is_master())
                        return std::unexpected(std::move(collected.error()));
                    auto issue = Star::print_exception(collected.error(), true);
                    if (!entityExceptionsLogged_.insert(hash_of(issue)).second)
                        issue = collected.error().what();
                    auto logged =
                        this->root().logger().error("WorldClient: Exception caught collecting "
                                                    "entity {} presentation events: {}",
                                                    entity->entity_id(), issue);
                    if (!logged)
                        return std::unexpected(std::move(logged.error()));
                }
                publish();
                return {};
            });
        if (!events)
            return std::unexpected(std::move(events.error()));
        if (!detachedPlantEffects_.empty()) {
            if (auto detached = collect_detached_plant_effects_(); !detached)
                return detached;
        }

        auto const trackPosition = environment_biome_track_position_();
        bool const dayTime = sky_->is_day_time();
        {
            auto ambient = worldTemplate_->ambient_noises(trackPosition[0], trackPosition[1]);
            if (!ambient)
                return std::unexpected(std::move(ambient.error()));
            auto sample = ambientSounds_.update_ambient(*ambient, dayTime);
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (*sample)
                samples_.push_back(std::move(*sample));
        }
        {
            auto tracks =
                weatherInDomain ? weather_->weather_track_options() : std::span<String const>{};
            auto sample = ambientSounds_.update_weather(tracks);
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (*sample)
                samples_.push_back(std::move(*sample));
        }

        if (in_space()) {
            auto result182 = sky_->pull_sounds();
            if (!result182)
                return std::unexpected(std::move(result182.error()));
            samples_.append_range((std::move(*result182)));

            if (spaceSound_ && spaceSound_->finished()) {
                spaceSound_.reset();
                activeSpaceSound_ = "";
            }

            auto skyAmbientNoise = sky_->ambient_noise();
            if (!skyAmbientNoise)
                return std::unexpected(std::move(skyAmbientNoise.error()));
            if (*skyAmbientNoise != activeSpaceSound_) {
                if (spaceSound_) {
                    spaceSound_->stop(skyAmbientNoise->empty() ? 3.0f : 0.0f);
                } else {
                    activeSpaceSound_ = std::move(*skyAmbientNoise);
                    if (!activeSpaceSound_.empty()) {
                        auto audio = assets->audio(activeSpaceSound_);
                        if (!audio)
                            return std::unexpected(std::move(audio.error()));
                        auto instance = AudioInstance::create(**audio);
                        if (!instance)
                            return std::unexpected(std::move(instance.error()));
                        spaceSound_ = std::move(*instance);
                        samples_.push_back(spaceSound_);
                    }
                }
            }
        }

        if (auto request = mainPlayer_->pull_pending_alt_music()) {
            if (request->tracks)
                play_alt_music_(std::move(*request->tracks), request->fadeTime, request->loops);
            else
                stop_alt_music_(request->fadeTime);
        }

        if (altMusicDescription_) {
            auto sample = altMusicTrack_.update_ambient(altMusicDescription_, true);
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (*sample)
                music_.push_back(std::move(*sample));
        }

        {
            auto music = worldTemplate_->music_track(trackPosition[0], trackPosition[1]);
            if (!music)
                return std::unexpected(std::move(music.error()));
            auto sample = musicTrack_.update_ambient(*music, dayTime);
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (*sample)
                music_.push_back(std::move(*sample));
        }
    }

    for (EntityId entityId : toRemove) {
        auto result189 = remove_entity(entityId, true);
        if (!result189)
            return std::unexpected(std::move(result189.error()));
    }
    if (!detachedProjectileEffects_.empty()) {
        if (auto detached = collect_detached_projectile_effects_(); !detached)
            return detached;
    }
    if (!headless_)
        sync_main_player_id_();
    if (!entityMessagePromises_.empty()) {
        auto world = entityMap_;
        auto drained = entityMessagePromises_.drain(
            [&self = *this](Uuid const& uuid, std::expected<Json, String> reply) {
                self.outgoingPackets_.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::move(reply), uuid));
            });
        if (!drained)
            return std::unexpected(std::move(drained.error()));
        // Progress may have stopped the world or replaced it before returning.
        if (!inWorld_ || entityMap_ != world)
            return {};
    }

    auto result194 = queue_update_packets_(entityUpdateTimer_.wrap_tick(dt));
    if (!result194)
        return std::unexpected(std::move(result194.error()));

    queue_ping_(true);

    this->root().log_map().set(Star::format("client_{}_ping", subWorldId_), latency_.count());

    // Remove active sectors that are outside of the current monitoring region
    Set<ClientTileSectorArray::Sector> neededSectors;
    for (auto const& monitoredRegion : clientState_->monitoring_regions(*entityMap_)) {
        if (auto result =
                tileArray_->append_valid_sectors(monitoredRegion.padded(WORLD_SECTOR_SIZE),
                                                 neededSectors);
            !result)
            return result;
    }

    auto loadedCount = tileArray_->loaded_sector_count();
    auto obsolete = tileArray_->loaded_sectors_if(
        [&](auto const& sector) { return !neededSectors.contains(sector); });
    for (auto const& sector : obsolete) {
        tileArray_->unload_sector(sector);
        world_impl::invalidate_collision_cache(*tileArray_, tileArray_->sector_region(sector));
    }

    if (collisionDebug_) {
        auto result196 = render_collision_debug_();
        if (!result196)
            return std::unexpected(std::move(result196.error()));
    }

    this->root().log_map().set(Star::format("client_{}_entities", subWorldId_), entityMap_->size());
    this->root().log_map().set(Star::format("client_{}_sectors", subWorldId_),
                               Star::to_string(loadedCount));
    this->root().log_map().set(Star::format("client_{}_lua_mem", subWorldId_),
                               luaRoot_->lua_memory_usage());
    if (headless_)
        return {};
    return entityMap_->for_all_entities(
        [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            auto& state = entityPresentation_[entity->entity_id()];
            if (state.instance.lock() != entity || state.epoch != entity->presentation_epoch()) {
                state.instance = entity;
                state.epoch = entity->presentation_epoch();
                state.position.reset(entity->position());
                state.continuous = false;
            } else {
                // Script-authored setPosition/translate may be continuous movement.
                // Only unusually large unmarked corrections snap; high-speed entities
                // retain an allowance derived from their actual velocity.
                float continuityDistance = 8.0f;
                if (auto mobile = as<MobileEntity>(entity))
                    continuityDistance =
                        std::max(continuityDistance,
                                 4.0f * dt * mobile->movement_controller().velocity().magnitude());
                if (!state.position.finish(entity->position(), worldState_.geometry(),
                                           continuityDistance)) {
                    entity->reset_presentation();
                    state.epoch = entity->presentation_epoch();
                    state.continuous = false;
                }
            }
            return {};
        });
}

ConnectionId WorldClient::connection() const {
    // World methods requiring a connection are only used after world start.
    return worldState_.connection();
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
    return tileArray_->tile(pos).material(layer);
}

MaterialHue WorldClient::material_hue_shift(Vec2I const& position, TileLayer layer) const {
    if (!in_world())
        return MaterialHue();
    auto const& tile = tileArray_->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundHueShift : tile.backgroundHueShift;
}

ModId WorldClient::mod(Vec2I const& pos, TileLayer layer) const {
    if (!in_world())
        return NO_MOD_ID;
    return tileArray_->tile(pos).mod(layer);
}

MaterialHue WorldClient::mod_hue_shift(Vec2I const& position, TileLayer layer) const {
    if (!in_world())
        return MaterialHue();
    auto const& tile = tileArray_->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundModHueShift : tile.backgroundModHueShift;
}

MaterialColorVariant WorldClient::color_variant(Vec2I const& position, TileLayer layer) const {
    if (!in_world())
        return MaterialColorVariant();
    auto const& tile = tileArray_->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundColorVariant
                                          : tile.backgroundColorVariant;
}

std::shared_ptr<Entity> WorldClient::entity(EntityId entityId) const {
    if (!in_world())
        return {};

    return entityMap_->entity(entityId);
}

std::expected<void, StarException> WorldClient::add_entity(std::shared_ptr<Entity> const& entity,
                                                           EntityId entityId) {
    auto binding = root().content().pin();
    if (!entity)
        return {};
    if (!in_world())
        return std::unexpected(
            WorldClientException("Cannot add an entity outside an active world"));
    if (entity->client_entity_mode() != ClientEntityMode::ClientSlaveOnly) {
        if (entity->maybe_world())
            return std::unexpected(
                WorldClientException("Cannot add an entity that is already initialized"));
        auto reserved = entityMap_->reserve_entity_id(entityId);
        if (!reserved)
            return std::unexpected(std::move(reserved.error()));
        auto reject = [&](StarException error) -> std::expected<void, StarException> {
            if (auto cleared = entity->uninit(); !cleared)
                error = error.with_context(Star::format("Error uninitializing rejected entity: {}",
                                                        cleared.error().what()));
            return std::unexpected(std::move(error));
        };
        if (auto initialized = entity->init(*this, *reserved, EntityMode::Master); !initialized)
            return reject(std::move(initialized.error()));
        if (auto added = entityMap_->add_entity(entity); !added)
            return reject(std::move(added.error()));
        std::shared_ptr<EntityFactory const> entityFactory;
        if (auto notified = notify_entity_create_(entity, entityFactory); !notified) {
            entityMap_->remove_entity(*reserved);
            return reject(std::move(notified.error()));
        }
        return {};
    }
    auto factory = binding.snapshot().get<EntityFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto rules = clientState_->net_compatibility_rules();
    auto store = (*factory)->net_store_entity(entity, rules);
    if (!store)
        return std::unexpected(std::move(store.error()));
    auto state = entity->write_net_state(0, rules);
    if (!state)
        return std::unexpected(std::move(state.error()));
    // Without a spawn acknowledgement, queueing is the commit point for this client.
    outgoingPackets_.push_back(std::make_shared<SpawnEntityPacket>(entity->entity_type(),
                                                                   std::move(*store),
                                                                   std::move(state->first)));
    return {};
}

std::expected<TileDamageResult, StarException>
WorldClient::damage_tiles(List<Vec2I> const& pos, TileLayer layer, Vec2F const& sourcePosition,
                          TileDamage const& tileDamage, std::optional<EntityId> sourceEntity) {
    if (!in_world())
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
        outgoingPackets_.push_back(
            std::make_shared<DamageTileGroupPacket>(std::move(toDing), layer, sourcePosition,
                                                    dingDamage, std::optional<EntityId>()));
        res = TileDamageResult::Protected;
    }

    if (toDamage.size()) {
        outgoingPackets_.push_back(
            std::make_shared<DamageTileGroupPacket>(std::move(toDamage), layer, sourcePosition,
                                                    tileDamage, sourceEntity));
        res = TileDamageResult::Normal;
    }

    return res;
}

DungeonId WorldClient::dungeon_id(Vec2I const& pos) const {
    if (!in_world())
        return NO_DUNGEON_ID;

    return tileArray_->tile(pos).dungeonId;
}

std::expected<bool, StarException> WorldClient::collect_liquid(List<Vec2I> const& tilePositions,
                                                               LiquidId liquidId,
                                                               std::optional<EntityId> collector) {
    auto binding = root().content().pin();
    // The protocol sends an anonymous GiveItem result to the connection.
    if (!in_world() || drainingItemRequests_ ||
        (collector && *collector != clientState_->player_id()))
        return false;

    auto assets = root().assets();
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
        auto liquid = tileArray_->tile(wrappedPos).liquid;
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

    outgoingPackets_.push_back(std::make_shared<CollectLiquidPacket>(tilePositions, liquidId));
    if (!headless_)
        ++itemRequestSequence_;
    return true;
}

void WorldClient::refresh_lighting_generation_() {
    // Propagation uses only gathered values. Retire both completed work and
    // any in-flight publication before accepting a map for different content.
    auto const publication = root().assets_generation();
    if (publication != lightingContentPublication_) {
        lighting_.reset();
        lightingContentPublication_ = publication;
    }
}

std::expected<bool, StarException>
WorldClient::wait_for_lighting(std::optional<std::reference_wrapper<WorldRenderData>> renderData) {
    refresh_lighting_generation_();
    return lighting_.take(renderData);
}

WorldClient::BroadcastCallback& WorldClient::broadcast_callback() {
    return broadcastCallback_;
}

bool WorldClient::is_tile_protected(Vec2I const& pos) const {
    if (!in_world()) {
        return true;
    }

    auto const& tile = tileArray_->tile(pos);
    return protectedDungeonIds_.contains(tile.dungeonId);
}

void WorldClient::set_tile_protection_(DungeonId dungeonId, bool isProtected) {
    if (isProtected) {
        protectedDungeonIds_.add(dungeonId);
    } else {
        protectedDungeonIds_.remove(dungeonId);
    }
}

std::expected<void, StarException> WorldClient::queue_update_packets_(bool sendEntityUpdates) {
    outgoingPackets_.push_back(std::make_shared<StepUpdatePacket>(currentTime_));

    if (!clientStateUpdatePeriod_) {
        auto period = clientConfig_.get_int("worldClientStateUpdateDelta");
        if (!period)
            return std::unexpected(std::move(period.error()));
        if (*period <= 0)
            return std::unexpected(
                WorldClientException("worldClientStateUpdateDelta must be positive"));
        clientStateUpdatePeriod_ = static_cast<std::uint64_t>(*period);
    }
    if (mainPlayerStatePending_ || worldState_.current_step() % clientStateUpdatePeriod_ == 0) {
        auto delta = clientState_->write_delta();
        if (!delta)
            return std::unexpected(std::move(delta.error()));
        outgoingPackets_.push_back(
            std::make_shared<WorldClientStateUpdatePacket>(std::move(*delta)));
        mainPlayerStatePending_ = false;
    }

    std::shared_ptr<EntityFactory const> entityFactory;
    auto births = entityMap_->for_all_entities(
        [&self = *this, &entityFactory](std::shared_ptr<Entity> const& entity) {
            return self.notify_entity_create_(entity, entityFactory);
        });
    if (!births)
        return std::unexpected(std::move(births.error()));

    if (sendEntityUpdates) {
        auto entityUpdateSet = std::make_shared<EntityUpdateSetPacket>();
        entityUpdateSet->forConnection = *clientId_;
        auto netRules = clientState_->net_compatibility_rules();
        auto result210 = entityMap_->for_all_entities(
            [&, &self = *this](
                std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                if (auto version = self.masterEntitiesNetVersion_.find_ref(entity->entity_id())) {
                    auto result209 = entity->write_net_state(version->get(), netRules);
                    if (!result209)
                        return std::unexpected(std::move(result209.error()));
                    auto updateAndVersion = (std::move(*result209));
                    if (!updateAndVersion.first.empty()) {
                        entityUpdateSet->deltas[entity->entity_id()] =
                            std::move(updateAndVersion.first);
                    }
                    version->get() = updateAndVersion.second;
                }
                return {};
            });
        if (!result210)
            return std::unexpected(std::move(result210.error()));
        outgoingPackets_.push_back(std::move(entityUpdateSet));
    }

    for (auto& remoteHitRequest : damageManager_->pull_remote_hit_requests()) {
        outgoingPackets_.push_back(std::make_shared<HitRequestPacket>(std::move(remoteHitRequest)));
    }
    for (auto& remoteDamageRequest : damageManager_->pull_remote_damage_requests()) {
        outgoingPackets_.push_back(
            std::make_shared<DamageRequestPacket>(std::move(remoteDamageRequest)));
    }
    for (auto& remoteDamageNotification : damageManager_->pull_remote_damage_notifications()) {
        outgoingPackets_.push_back(
            std::make_shared<DamageNotificationPacket>(std::move(remoteDamageNotification)));
    }
    return {};
}

std::expected<void, StarException>
WorldClient::handle_damage_notifications_(ContentSnapshot const& content) {
    if (!in_world())
        return {};

    if (headless_) {
        damageManager_->pull_pending_notifications();
        return {};
    }

    // Only validated amounts enter damageNumbers_ or reach this emitter.
    auto emitNumber = [&](Vec2F const& position, float amount,
                          String const& particleKind) -> std::expected<void, StarException> {
        float const rounded = std::ceil(amount - 0.1f);
        if (rounded <= 0)
            return {};

        auto particles = content.get<ParticleDatabase>();
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        auto particle = (*particles)->particle(particleKind);
        if (!particle)
            return std::unexpected(std::move(particle.error()));
        particle->position += position;
        auto text = particle->string.replace("$dmg$", Star::to_string(static_cast<int>(rounded)));
        if (!text)
            return std::unexpected(std::move(text.error()));
        particle->string = std::move(*text);
        particles_->add(std::move(*particle));
        return {};
    };

    std::expected<void, StarException> loggingStatus;
    auto recordLoggingFailure = [&](std::expected<void, StarException> logged) {
        if (!logged && loggingStatus)
            loggingStatus = std::move(logged);
    };
    for (auto entry = damageNumbers_.begin(); entry != damageNumbers_.end();) {
        if (!(std::chrono::steady_clock::now() - entry->second.timestamp >
              damageNotificationBatchDuration_)) {
            ++entry;
            continue;
        }
        // Expiry is one-shot, even if the configured particle cannot be made.
        auto expired = damageNumbers_.extract(entry++);
        auto const& number = expired.mapped();
        auto const& key = expired.key();
        if (auto emitted = emitNumber(number.position, number.amount, key.particleKind); !emitted)
            recordLoggingFailure(
                root()
                    .logger()
                    .error("WorldClient: Error expiring damage number '{}' ({} -> {}): {}",
                           key.particleKind, key.sourceEntityId, key.targetEntityId,
                           Star::print_exception(emitted.error(), true)));
    }

    if (!damageManager_->has_pending_notifications())
        return loggingStatus;
    // A catalog failure is global. Do not take any records off the queue yet.
    auto catalog = content.get<DamageDatabase>();
    if (!catalog)
        return std::unexpected(std::move(catalog.error()));

    auto present =
        [&](DamageNotification const& notification) -> std::expected<void, StarException> {
        auto kind = (*catalog)->damage_kind(notification.damageSourceKind);
        if (!kind)
            return std::unexpected(std::move(kind.error()));

        float amount = notification.damageDealt;
        if (is_finite(amount) && damage_number_in_display_range(amount)) {
            auto particle =
                kind->get().elementalType.get().damageNumberParticles.get(notification.hitType);
            if (!particle)
                return std::unexpected(std::move(particle.error()));
            auto const& particleKind = particle->get();
            DamageNumberKeyView const key{notification.sourceEntityId, notification.targetEntityId,
                                          particleKind.utf8()};
            auto entry = damageNumbers_.lower_bound(key);
            bool const matched = entry != damageNumbers_.end() && entry->first.view() == key;
            bool const killingHit = notification.hitType == HitType::Kill;
            if (matched) {
                amount += entry->second.amount;
                if (killingHit)
                    damageNumbers_.erase(entry);
            }
            // Both terms are finite and bounded. Don't add an out-of-range sum
            // to a live cohort or let an overflowing kill reach the integer cast.
            if (!matched || damage_number_in_display_range(amount)) {
                if (killingHit) {
                    if (auto emitted = emitNumber(notification.position, amount, particleKind);
                        !emitted)
                        return emitted;
                } else if (matched) {
                    entry->second.amount = amount;
                    entry->second.position = notification.position;
                } else {
                    damageNumbers_.emplace_hint(entry,
                                                DamageNumberKey{particleKind,
                                                                notification.sourceEntityId,
                                                                notification.targetEntityId},
                                                DamageNumber{amount, notification.position,
                                                             std::chrono::steady_clock::now()});
                }
            }
        }

        if (notification.targetMaterialKind.empty())
            return {};
        auto material = kind->get().effects.find_ref(notification.targetMaterialKind);
        if (!material)
            return {};
        auto const& hits = material->get();
        auto effect =
            [&]() -> std::expected<std::reference_wrapper<DamageEffect const>, StarException> {
            if (notification.hitType != HitType::Hit) {
                if (auto exact = hits.find_ref(notification.hitType))
                    return *exact;
            }
            return hits.get(HitType::Hit);
        }();
        if (!effect)
            return std::unexpected(std::move(effect.error()));

        auto sounds = sounds_from_definition(root(), effect->get().sounds, notification.position);
        if (!sounds)
            return std::unexpected(std::move(sounds.error()));
        samples_.append_range(std::move(*sounds));

        auto particles =
            particles_from_definition(root(), effect->get().particles, notification.position);
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        if (auto directive = select_directive(directive_parameters_(), notification.targetEntityId))
            for (auto& particle : *particles)
                particle.directives.append(directive->get());
        particles_->add_particles(std::move(*particles));
        return {};
    };

    for (auto const& notification : damageManager_->pull_pending_notifications()) {
        if (auto presented = present(notification); !presented)
            recordLoggingFailure(
                root().logger().error("WorldClient: Error presenting damage notification '{}' on "
                                      "'{}' ({} -> {}): {}",
                                      notification.damageSourceKind,
                                      notification.targetMaterialKind, notification.sourceEntityId,
                                      notification.targetEntityId,
                                      Star::print_exception(presented.error(), true)));
    }
    return loggingStatus;
}

std::expected<void, StarException>
WorldClient::spark_damaged_blocks_(ContentSnapshot const& content) {
    if (!in_world() || damagedBlocks_.empty())
        return {};

    auto materialDatabase = content.get<MaterialDatabase>();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));
    auto& random = root().random();

    auto sparkLayer = [&](Vec2I const& pos, MaterialId material, MaterialHue hue,
                          TileDamageStatus const& damage) -> std::expected<void, StarException> {
        if (is_real_material(material) &&
            damage.damage_effect_percentage() - random.uniform_float() > 0.0f &&
            random.uniform_float() < blockDamageParticleProbability_) {
            auto particle = blockDamageParticle_;
            auto color = (*materialDatabase)->material_particle_color(material, hue);
            if (!color)
                return std::unexpected(std::move(color.error()));
            particle.color = *color;

            if (is_tile_protected(pos))
                particle = blockDingParticle_;

            particle.position += center_of_tile(pos);
            particle.velocity =
                particle.velocity.magnitude() *
                vnorm(worldState_.geometry().diff(damage.source_position(), particle.position));
            particle.apply_variance(root(), blockDamageParticleVariance_);
            particles_->add(std::move(particle));
        }
        return {};
    };

    auto it = damagedBlocks_.begin();
    // Backshift erasure can move an already-visited wrapped prefix to the end.
    // Visit exactly the original entries, without revisiting that prefix.
    for (auto remaining = damagedBlocks_.size(); remaining != 0; --remaining) {
        auto const pos = *it;
        auto loaded = tileArray_->modify_tile(pos);
        if (!loaded) {
            ++it;
            continue;
        }
        auto const& tile = loaded->get();
        if (tile.backgroundDamage.healthy() && tile.foregroundDamage.healthy())
            it = damagedBlocks_.erase(it);
        else
            ++it;

        if (auto spark =
                sparkLayer(pos, tile.foreground, tile.foregroundHueShift, tile.foregroundDamage);
            !spark)
            return spark;
        if (auto spark =
                sparkLayer(pos, tile.background, tile.backgroundHueShift, tile.backgroundDamage);
            !spark)
            return spark;
    }
    return {};
}

std::expected<std::shared_ptr<InteractiveEntity>, StarException>
WorldClient::get_interactive_in_range(Vec2F const& targetPosition, Vec2F const& sourcePosition,
                                      float maxRange) const {
    if (!in_world()) {
        return {};
    }
    return world_impl::get_interactive_in_range(worldState_.geometry(), entityMap_, targetPosition,
                                                sourcePosition, maxRange);
}

std::expected<bool, StarException> WorldClient::can_reach_entity(Vec2F const& position,
                                                                 float radius,
                                                                 EntityId targetEntity,
                                                                 bool preferInteractive) const {
    if (!in_world()) {
        return false;
    }
    return world_impl::can_reach_entity(worldState_.geometry(), *tileArray_, *entityMap_, position,
                                        radius, targetEntity, preferInteractive);
}

std::expected<RpcPromise<InteractAction>, StarException>
WorldClient::interact(InteractRequest const& request) {
    if (!in_world()) {
        return RpcPromise<InteractAction>::make_failed("not initialized in world");
    }

    if (auto target = entityMap_->entity(request.targetId); target && target->is_master()) {
        if (auto interactive = as<InteractiveEntity>(target)) {
            auto action = interactive->interact(request);
            if (!action)
                return std::unexpected(std::move(action.error()));
            return RpcPromise<InteractAction>::make_fulfilled(std::move(*action));
        }
        return RpcPromise<InteractAction>::make_fulfilled(InteractAction{});
    }

    auto [promise, keeper] = RpcPromise<InteractAction>::make_pair();
    Uuid requestId(root().random());
    entityInteractionResponses_[requestId] = std::move(keeper);
    outgoingPackets_.push_back(std::make_shared<EntityInteractPacket>(request, requestId));
    return promise;
}

void submit_client_lighting_sources(CellularLightingCalculator& calculator,
                                    WorldGeometry const& geometry,
                                    std::span<LightSource const> lights, bool newLighting) {
    RectI calcRegion = calculator.calculation_region();
    int regionMinX = calcRegion.x_min();
    int regionMinY = calcRegion.y_min();

    for (auto const& light : lights) {
        auto finite = classify_finite(light.position[0], light.position[1]);
        if (!finite[0] || !finite[1])
            continue;  // Skip non-finite coordinates

        double floorX = std::floor(light.position[0]);
        if (floorX < std::numeric_limits<int>::min() || floorX > std::numeric_limits<int>::max())
            continue;  // Skip out-of-range coordinates

        double localX =
            geometry.pdiff(static_cast<int>(floorX), regionMinX) + (light.position[0] - floorX);
        double localY = light.position[1] - static_cast<double>(regionMinY);
        Vec2F localPosition{static_cast<float>(localX), static_cast<float>(localY)};

        bool hybrid = light.type == LightType::PointAsSpread;
        if (light.type == LightType::Spread || (hybrid && !newLighting)) {
            calculator.add_spread_light_local(localPosition, light.color);
            continue;
        }
        if (hybrid)
            calculator.add_spread_light_local(localPosition, light.color * 0.85f);
        calculator.add_point_light_local(localPosition, light.color, light.pointBeam,
                                         light.beamAngle, light.beamAmbience, hybrid);
    }
}

std::expected<void, StarException>
gather_client_lighting_tiles(CellularLightingCalculator& calculator,
                             ClientTileSectorArray const& tiles, WorkerPool& workers,
                             MaterialDatabase const& materials, LiquidsDatabase const& liquids,
                             Vec3F const& environmentLight, float undergroundLevel) {
    // Each column is guaranteed to be no larger than the sector size.
    auto gatherColumn =
        [&](Vec2I const& pos,
            std::span<ClientTile const> column) -> std::expected<void, StarException> {
        std::size_t baseIndex = calculator.base_index_for(pos);
        for (std::size_t y = 0; y < column.size(); ++y) {
            auto& tile = column[y];
            Vec3F light;
            if (tile.foreground != EMPTY_MATERIAL_ID || tile.foregroundMod != NO_MOD_ID)
                light += materials.radiant_light(tile.foreground, tile.foregroundMod);
            if (tile.liquid.liquid != EMPTY_LIQUID_ID && tile.liquid.level != 0.0f)
                light += liquids.radiant_light(tile.liquid);
            if (tile.foregroundLightTransparent) {
                if (tile.background != EMPTY_MATERIAL_ID || tile.backgroundMod != NO_MOD_ID)
                    light += materials.radiant_light(tile.background, tile.backgroundMod);
                if (tile.backgroundLightTransparent && pos[1] + y > undergroundLevel)
                    light += environmentLight;
            }
            calculator.set_cell_index(baseIndex + y, light, !tile.foregroundLightTransparent);
        }
        return {};
    };

    RectI region = calculator.calculation_region();
    int worldHeight = static_cast<int>(tiles.size()[1]);
    int gatheredRows =
        std::clamp(region.y_max(), 0, worldHeight) - std::clamp(region.y_min(), 0, worldHeight);
    // Real-asset gather measurements put small clipped regions below the useful
    // parallel grain. Keep the larger/interior cases on their existing workers.
    constexpr std::int64_t CALLER_GATHER_CELL_LIMIT = 12 * 1024;
    bool useCaller =
        static_cast<std::int64_t>(region.width()) * gatheredRows <= CALLER_GATHER_CELL_LIMIT;
    constexpr auto MODE = ClientTileSectorArray::WrapMode::Repeat;
    if (useCaller)
        return tiles.tile_each_columns(region, gatherColumn, MODE);
    return tiles.tile_each_columns_parallel(workers, region, gatherColumn, MODE);
}

namespace {
using LightingClock = std::chrono::steady_clock;

void log_lighting_time(LogMap& log, String const& key, LightingClock::duration elapsed) {
    log.set_value(key, String(Star::format("{:05d}\u00b5s",
                                           std::chrono::round<std::chrono::microseconds>(elapsed)
                                               .count())));
}

void collect_surface_lights(WorldRenderData& frame, RectI const& visible,
                            std::span<LightSource const> lights, bool monochrome, bool newLighting,
                            float spreadReach, float pointReach) {
    // Bound both the ray length and number of sources independently of the
    // number of lamps, held items and emissive particles in the world.
    constexpr float MAX_REACH = 12.0f;
    Vec2F const halfSize = Vec2F(visible.size()) / 2.0f;
    Vec2F const center = Vec2F(visible.min()) + halfSize;
    std::array<float, std::tuple_size_v<decltype(frame.surfaceLightEmitters)>> scores;
    auto& count = frame.surfaceLightEmitterCount;
    for (auto const& light : lights) {
        if (!std::ranges::all_of(classify_finite(light.position.x(), light.position.y(),
                                                 light.color[0], light.color[1], light.color[2],
                                                 light.pointBeam),
                                 std::identity{}))
            continue;
        float const peak = light.color.max();
        if (peak <= 0.0f)
            continue;

        bool const spread = light.type != LightType::Point;
        float const range =
            std::min(MAX_REACH, (spread ? spreadReach : pointReach) * std::min(peak, 1.0f));
        if (range <= 0.0f)
            continue;
        // Distance to the view, not its center: a light near the outer edge
        // may be visible and a source across the wrap seam is a nearby light.
        auto const delta = frame.geometry.diff(light.position, center);
        Vec2F const separation(std::max(0.0f, std::abs(delta.x()) - halfSize.x()),
                               std::max(0.0f, std::abs(delta.y()) - halfSize.y()));
        float const distanceSquared = separation * separation;
        if (distanceSquared >= range * range)
            continue;
        float const score = peak * (1.0f - distanceSquared / (range * range));
        std::size_t slot = count;
        if (count == scores.size()) {
            slot = static_cast<std::size_t>(std::ranges::min_element(scores) - scores.begin());
            if (score <= scores[slot])
                continue;
        }

        bool const beamed =
            light.pointBeam > 0.0f && (light.type == LightType::Point ||
                                       (light.type == LightType::PointAsSpread && newLighting));
        if (beamed && (!is_finite(light.beamAngle) || !is_finite(light.beamAmbience)))
            continue;
        // LightSource has no authored emitter area. Model a small core for
        // point lights and a wider source for spread lights, not a tile box.
        float const radius = spread ? std::clamp(range * 0.10f, 0.35f, 0.85f)
                                    : std::clamp(range * 0.06f, 0.18f, 0.45f);
        frame.surfaceLightEmitters[slot] =
            {.position = light.position,
             .color = monochrome
                          ? Vec3F::filled(peak)
                          : Vec3F(std::max(light.color[0], 0.0f), std::max(light.color[1], 0.0f),
                                  std::max(light.color[2], 0.0f)),
             .range = range,
             .radius = radius,
             .beamDirection = beamed ? Vec2F(1.0f, 0.0f).rotate(light.beamAngle) : Vec2F{},
             .pointBeam = beamed ? light.pointBeam : 0.0f,
             .beamAmbience = beamed ? std::clamp(light.beamAmbience, 0.0f, 1.0f) : 0.0f};
        scores[slot] = score;
        if (slot == count)
            ++count;
    }
}
}  // namespace

std::expected<void, StarException>
WorldClient::lighting_tile_gather_(ContentSnapshot const& content) {
    auto const start = LightingClock::now();
    Vec3F environmentLight = sky_->environment_light().to_rgb_f();
    float undergroundLevel = worldTemplate_->underground_level();
    auto resources = content.snapshot<LiquidsDatabase, MaterialDatabase>();
    if (!resources)
        return std::unexpected(std::move(resources.error()));
    auto workers = this->root().workers();
    if (!workers)
        return std::unexpected(std::move(workers.error()));
    auto gathered =
        gather_client_lighting_tiles(gatherLighting_.calculator, *tileArray_, workers->get(),
                                     resources->get<MaterialDatabase>().get(),
                                     resources->get<LiquidsDatabase>().get(), environmentLight,
                                     undergroundLevel);
    if (!gathered)
        return gathered;
    log_lighting_time(this->root().log_map(), "client_render_world_async_light_gather",
                      LightingClock::now() - start);
    return {};
}

std::expected<void, StarException> WorldClient::prepare_lighting_(ContentSnapshot const& content,
                                                                  RectI const& lightRange,
                                                                  List<LightSource> const& lights,
                                                                  WorldRenderData& renderData) {
    auto const prepStart = LightingClock::now();
    auto& root = this->root();
    auto configuration = root.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto settings = (*configuration)->current_configuration();
    auto mode = settings.get("newLighting", Json{}).and_then([](Json const& value) {
        return value.opt_bool();
    });
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    bool newLighting = mode->value_or(true);
    auto monochrome = settings.get("monochromeLighting", Json{}).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!monochrome)
        return std::unexpected(std::move(monochrome.error()));
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto rawConfig = (*assets)->json("/lighting.config:lighting");
    if (!rawConfig)
        return std::unexpected(std::move(rawConfig.error()));

    auto& calculator = gatherLighting_.calculator;
    if (auto begun = calculator.begin(lightRange, *monochrome, *rawConfig, newLighting); !begun)
        return begun;
    if (!lights.empty()) {
        auto water = settings.get_bool("waterEffects", false);
        if (!water)
            return std::unexpected(std::move(water.error()));
        auto enhanced = settings.get_bool("enhancedLighting", false);
        if (!enhanced)
            return std::unexpected(std::move(enhanced.error()));
        if (*water || *enhanced) {
            auto spreadReach = rawConfig->get_float("spreadMaxAir");
            if (!spreadReach)
                return std::unexpected(std::move(spreadReach.error()));
            auto pointReach = rawConfig->get_float("pointMaxAir");
            if (!pointReach)
                return std::unexpected(std::move(pointReach.error()));
            collect_surface_lights(renderData, lightRange, lights, *monochrome, newLighting,
                                   *spreadReach, *pointReach);
        }
    }
    if (auto gathered = lighting_tile_gather_(content); !gathered)
        return gathered;

    submit_client_lighting_sources(calculator, worldState_.geometry(), lights, newLighting);

    gatherLighting_.minPosition = lightRange.min();
    auto& log = root.log_map();
    log_lighting_time(log, "client_render_world_async_light_prep",
                      LightingClock::now() - prepStart);
    return lighting_.submit(gatherLighting_, asyncLighting_, log);
}

std::expected<void, StarException>
WorldClient::LightingPipeline::submit(LightingFrame& frame, bool asynchronous, LogMap& log) {
    if (!asynchronous)
        return calculate_(frame, log, {});

    if (!worker_) {
        // An unstarted or joined worker cannot be reading the stop predicate.
        stopping_ = false;
        auto started = Thread::invoke("WorldClient::lightingMain",
                                      [&pipeline = *this, &log] { return pipeline.run_(log); });
        if (!started)
            return std::unexpected(std::move(started.error()));
        worker_ = std::move(*started);
    }

    auto const waitStart = LightingClock::now();
    std::unique_lock lock(mutex_);
    auto const waitEnd = LightingClock::now();
    if (auto error = std::exchange(error_, {}))
        return std::unexpected(std::move(*error));
    // Replace unclaimed work with the latest frame and reclaim its storage.
    std::swap(frame, pending_);
    pendingReady_ = true;
    lock.unlock();
    ready_.notify_one();
    log_lighting_time(log, "client_render_world_async_light_prep_wait", waitEnd - waitStart);
    return {};
}

void WorldClient::LightingPipeline::validate_display(WorldRenderData& renderData) const {
    // Generation changes and display consumption are both owner operations.
    if (renderData.lightMapRevision && renderData.lightMapRevision->generation != generation_) {
        renderData.lightMapRevision.reset();
        renderData.lightPreviews.clear();
    }
}

std::expected<bool, StarException> WorldClient::LightingPipeline::take(
    std::optional<std::reference_wrapper<WorldRenderData>> renderData) {
    std::lock_guard lock(mutex_);
    if (auto error = std::exchange(error_, {}))
        return std::unexpected(std::move(*error));
    if (!renderData)
        return false;
    auto& display = renderData->get();
    validate_display(display);
    if (!completed_.take(display.lightMap, display.lightMinPosition))
        return false;
    display.lightMapRevision = LightmapRevision{generation_, ++publication_};
    return true;
}

void WorldClient::LightingPipeline::reset() {
    // An identity shared across clients as well as across worlds of one client.
    static std::atomic<std::uint64_t> nextGeneration{1};
    std::lock_guard lock(mutex_);
    generation_ = nextGeneration.fetch_add(1, std::memory_order_relaxed);
    publication_ = 0;
    pendingReady_ = false;
    completed_.reset();
    error_.reset();
}

std::expected<void, StarException> WorldClient::LightingPipeline::stop() {
    if (!worker_)
        return {};
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        pendingReady_ = false;
    }
    ready_.notify_one();
    if (auto stopped = worker_.finish(); !stopped)
        return stopped;
    worker_ = {};
    if (auto error = std::exchange(error_, {}))
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException>
WorldClient::LightingPipeline::calculate_(LightingFrame& frame, LogMap& log,
                                          std::optional<std::uint64_t> generation) {
    auto const start = LightingClock::now();
    if (auto calculated = frame.calculator.calculate(output_); !calculated)
        return calculated;
    auto const propagationEnd = LightingClock::now();

    std::unique_lock lock(mutex_);
    auto const publicationStart = LightingClock::now();
    if (generation && (*generation != generation_ || stopping_))
        return {};
    completed_.publish(output_, frame.minPosition);
    lock.unlock();
    auto const publicationEnd = LightingClock::now();
    log_lighting_time(log, "client_render_world_async_light_propagation", propagationEnd - start);
    log_lighting_time(log, "client_render_world_async_light_publication_wait",
                      publicationStart - propagationEnd);
    log_lighting_time(log, "client_render_world_async_light_publication",
                      publicationEnd - publicationStart);
    return {};
}

std::expected<void, StarException> WorldClient::LightingPipeline::run_(LogMap& log) {
    LightingFrame frame;
    std::unique_lock lock(mutex_);
    while (true) {
        ready_.wait(lock, [&] { return pendingReady_ || stopping_; });
        if (stopping_)
            return {};

        auto const generation = generation_;
        std::swap(frame, pending_);
        pendingReady_ = false;
        lock.unlock();

        auto const start = LightingClock::now();
        auto calculated = calculate_(frame, log, generation);
        if (calculated)
            log_lighting_time(log, "client_render_world_async_light_calc",
                              LightingClock::now() - start);
        lock.lock();
        if (!calculated && generation == generation_ && !error_)
            error_.emplace(std::move(calculated.error()));
    }
}

std::expected<void, StarException>
WorldClient::initialize_world_(WorldStartPacket const& startPacket) {
    auto result251 = clear_world_();
    if (!result251)
        return std::unexpected(std::move(result251.error()));
    outgoingPackets_.push_back(std::make_shared<WorldStartAcknowledgePacket>());

    auto result252 = this->root().assets();
    if (!result252)
        return std::unexpected(std::move(result252.error()));
    auto assets = (std::move(*result252));
    auto settings = clientConfig_.query(startPacket.localInterpolationMode
                                            ? String("interpolationSettings.local")
                                            : String("interpolationSettings.normal"));
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto tracker = InterpolationTracker::create(root(), *settings);
    if (!tracker)
        return std::unexpected(std::move(tracker.error()));
    interpolationTracker_ = std::move(*tracker);
    entityUpdateTimer_ = GameTimer(interpolationTracker_.entity_update_delta());

    clientId_ = startPacket.clientId;
    worldState_.set_connection(*clientId_);
    auto result257 = connection_entity_space(startPacket.clientId);
    if (!result257)
        return std::unexpected(std::move(result257.error()));
    auto entitySpace = (std::move(*result257));
    auto result258 = WorldTemplate::create(this->root(), startPacket.templateData);
    if (!result258)
        return std::unexpected(std::move(result258.error()));
    worldTemplate_ = (std::move(*result258));
    entityMap_ =
        std::make_shared<EntityMap>(worldTemplate_->size(), entitySpace.first, entitySpace.second);
    tileArray_ = std::make_shared<ClientTileSectorArray>(worldTemplate_->size());
    tileGetterFunction_ = [&self = *this, tile = ClientTile()](Vec2I pos) mutable
        -> std::expected<std::reference_wrapper<ClientTile const>, StarException> {
        if (!self.predictedTiles_.empty()) {
            if (auto p = self.predictedTiles_.find_ref(self.worldState_.geometry().xwrap(pos))) {
                p->get().apply(tile = self.tileArray_->tile(pos));
                tile.liquid = p->get().effective_liquid(tile.liquid);
                return std::cref(tile);
            }
        }
        return std::cref(self.tileArray_->tile(pos));
    };
    damageManager_ = std::make_shared<DamageManager>(*this, startPacket.clientId);
    playerStart_ = startPacket.playerRespawn;
    respawnInWorld_ = startPacket.respawnInWorld;
    auto result259 = startPacket.worldProperties.opt_object();
    if (!result259)
        return std::unexpected(std::move(result259.error()));
    worldProperties_ = (std::move(*result259)).value_or(JsonObject{});
    dungeonIdGravity_ = startPacket.dungeonIdGravity;
    dungeonIdBreathable_ = startPacket.dungeonIdBreathable;
    protectedDungeonIds_ = startPacket.protectedDungeonIds;

    worldState_.set_geometry(WorldGeometry(worldTemplate_->size()));

    particles_ =
        std::make_shared<ParticleManager>(this->root(), worldState_.geometry(), tileArray_);

    if (auto result = setup_force_regions_(); !result)
        return std::unexpected(std::move(result.error()));

    auto result261 = Sky::create(this->root());
    if (!result261)
        return std::unexpected(std::move(result261.error()));
    sky_ = (std::move(*result261));
    auto result262 =
        sky_->read_update(startPacket.skyData, clientState_->net_compatibility_rules());
    if (!result262)
        return std::unexpected(std::move(result262.error()));

    weather_->setup(worldState_.geometry(),
                    [&self = *this](Vec2I const& pos) -> std::expected<bool, StarException> {
                        auto const& tile = self.tileArray_->tile(pos);
                        return !is_real_material(tile.background) &&
                               !is_solid_colliding(tile.get_collision());
                    });
    {
        auto result263 = worldTemplate_->weather_layer_at(Vec2I::floor(startPacket.playerStart));
        if (!result263)
            return std::unexpected(std::move(result263.error()));
        if (auto layer = (std::move(*result263))) {
            weatherDomain_ = layer->get().domain;
        }
    }
    auto result264 =
        weather_->read_update(startPacket.weatherData, clientState_->net_compatibility_rules());
    if (!result264)
        return std::unexpected(std::move(result264.error()));

    auto result265 = this->root().configuration();
    if (!result265)
        return std::unexpected(std::move(result265.error()));
    auto result266 = (std::move(*result265))->get("monochromeLighting");
    if (!result266)
        return std::unexpected(std::move(result266.error()));
    auto result267 = (std::move(*result266)).to_bool();
    if (!result267)
        return std::unexpected(std::move(result267.error()));
    auto result269 = assets->json("/lighting.config:lighting");
    if (!result269)
        return std::unexpected(std::move(result269.error()));
    // Validate configuration by applying through calculator (includes brightnessLimit)
    auto result270 = gatherLighting_.calculator.set_parameters(*result269);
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
        auto result279 = clientConfig_.get_object("worldScriptContexts");
        if (!result279)
            return std::unexpected(std::move(result279.error()));
        for (auto&& p : (std::move(*result279))) {
            auto scriptComponent = std::make_shared<ScriptComponent>(this->root());
            auto result280 = p.second.to_array();
            if (!result280)
                return std::unexpected(std::move(result280.error()));
            auto result281 = json_to_string_list((std::move(*result280)));
            if (!result281)
                return std::unexpected(std::move(result281.error()));
            auto result282 = scriptComponent->set_scripts((std::move(*result281)));
            if (!result282)
                return std::unexpected(std::move(result282.error()));

            scriptContexts_.set(p.first, scriptComponent);
            auto result283 = recover_lua_script_error(scriptComponent->init(*this));
            if (!result283)
                return std::unexpected(std::move(result283.error()));
        }
    }
    {
        auto result284 =
            clientConfig_.get_object(headless_ ? std::string_view("subWorldScriptContexts")
                                               : std::string_view("mainWorldScriptContexts"));
        if (!result284)
            return std::unexpected(std::move(result284.error()));
        for (auto&& p : (std::move(*result284))) {
            if (scriptContexts_.contains(p.first)) {
                auto result285 =
                    this->root().logger().error("World script context {} is already defined!",
                                                p.first);
                if (!result285)
                    return std::unexpected(std::move(result285.error()));
                continue;
            }
            auto scriptComponent = std::make_shared<ScriptComponent>(this->root());
            auto result286 = p.second.to_array();
            if (!result286)
                return std::unexpected(std::move(result286.error()));
            auto result287 = json_to_string_list((std::move(*result286)));
            if (!result287)
                return std::unexpected(std::move(result287.error()));
            auto result288 = scriptComponent->set_scripts((std::move(*result287)));
            if (!result288)
                return std::unexpected(std::move(result288.error()));

            scriptContexts_.set(p.first, scriptComponent);
            auto result289 = recover_lua_script_error(scriptComponent->init(*this));
            if (!result289)
                return std::unexpected(std::move(result289.error()));
        }
    }
    return {};
}

std::expected<void, StarException> WorldClient::init_world_(WorldStartPacket const& startPacket) {
    if (!headless_) {
        auto const context = mainPlayer_->client_context();
        if (!context || context->connection_id() != startPacket.clientId)
            return std::unexpected(
                WorldClientException("WorldStart client ID does not match ConnectSuccess"));
    }
    auto initialized = initialize_world_(startPacket);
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
    lighting_.reset();
    reset_presentation();
    hiddenEntityAudio_.clear();
    startupHiddenEntities_.clear();
    detachedPlantEffects_.clear();
    broadcastVerifiers_.clear();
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
    for (auto const& effects : detachedProjectileEffects_)
        remember(effects.source->uninit());
    detachedProjectileEffects_.clear();
    for (auto&& p : scriptContexts_)
        remember(recover_lua_script_error(p.second->invoke("preUninit")));
    if (entityMap_) {
        for (auto entityId : entityMap_->entity_ids()) {
            auto entity = entityMap_->entity(entityId);
            remember(remove_entity(entityId, false));
            // A failed final net snapshot must not leave an initialized entity attached.
            if (entityMap_->entity(entityId)) {
                entityMap_->remove_entity(entityId);
                remember(entity->uninit());
            }
        }
    }
    for (auto&& p : scriptContexts_)
        remember(recover_lua_script_error(p.second->uninit()));
    scriptContexts_.clear();

    worldState_.set_current_step(0);
    worldState_.set_connection(SERVER_CONNECTION_ID);
    currentTime_ = 0;
    inWorld_ = false;
    timers_.clear();
    clientId_.reset();
    entityMessagePromises_.clear();

    interpolationTracker_ = InterpolationTracker();

    masterEntitiesNetVersion_.clear();
    outgoingPackets_.clear();

    pingTime_.reset();
    itemRequestFence_.reset();
    itemRequestSequence_ = acknowledgedItemRequests_ = 0;
    drainingItemRequests_ = false;
    pendingTileEdits_.clear();

    entityMap_.reset();
    worldTemplate_.reset();
    centralStructure_ = {};
    worldProperties_.clear();

    tileArray_.reset();
    predictedTiles_.clear();
    damagedBlocks_.clear();

    damageManager_.reset();
    damageNumbers_.clear();

    particles_.reset();

    sky_.reset();

    currentParallax_.reset();
    nextParallax_.reset();
    weatherParallax_ = {};
    weatherDomain_.reset();
    parallaxWindTime_ = {};
    if (weather_)
        remember(weather_->clear());
    parallaxFadeTimer_.set_done();

    if (clientState_)
        clientState_->reset_for_world_change();
    mainPlayerStatePending_ = false;
    requestedDrops_.clear();
    ambientSounds_.cancel_all();
    musicTrack_.cancel_all();
    musicTrack_.set_volume(1, 0, 0);
    altMusicTrack_.cancel_all();
    altMusicDescription_.reset();
    music_.clear();

    if (spaceSound_) {
        spaceSound_->stop();
        spaceSound_.reset();
    }
    activeSpaceSound_ = "";

    for (auto&& response : std::exchange(entityMessageResponses_, {}))
        remember(response.second.cancel("Client world closed"));
    for (auto&& responses : std::exchange(findUniqueEntityResponses_, {})) {
        for (auto& response : responses.second)
            remember(response.cancel("Client world closed"));
    }
    for (auto&& response : std::exchange(entityInteractionResponses_, {}))
        remember(response.second.cancel("Client world closed"));

    forceRegions_.clear();

    expiryTimer_.reset();
    requestedDestroy_ = false;
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void WorldClient::queue_ping_(bool measureLatency) {
    bool const legacy = clientState_->net_compatibility_rules().is_legacy();
    bool const probe =
        measureLatency && ((!legacy && worldState_.current_step() % 3 == 0) || !pingTime_);
    bool const fence = !itemRequestFence_ && acknowledgedItemRequests_ != itemRequestSequence_;
    // Legacy Pong has no token, so never have two legacy pings in flight.
    if ((!probe && !fence) || (legacy && pingTime_))
        return;
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto token = fence && !legacy ? nextItemFenceToken_-- : now.time_since_epoch().count();
    if (probe || legacy)
        pingTime_ = now;
    if (fence)
        itemRequestFence_ = ItemRequestFence{token, itemRequestSequence_, now, probe || legacy};
    outgoingPackets_.push_back(std::make_shared<PingPacket>(token));
}

void WorldClient::receive_pong_(std::int64_t timestamp) {
    bool const legacy = clientState_->net_compatibility_rules().is_legacy();
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    bool confirmed = false;
    if (legacy) {
        if (!pingTime_ || (timestamp != 0 && timestamp != pingTime_->time_since_epoch().count()))
            return;
        latency_ = now - *pingTime_;
        pingTime_.reset();
        confirmed = itemRequestFence_.has_value();
    } else if (itemRequestFence_ && timestamp == itemRequestFence_->token) {
        if (itemRequestFence_->latencyProbe)
            latency_ = now - itemRequestFence_->sentAt;
        confirmed = true;
    } else if (timestamp > 0) {
        latency_ = now.time_since_epoch() - std::chrono::milliseconds(timestamp);
    }

    if (confirmed) {
        // The server enqueues item grants and tile failures before replying to
        // the following Ping on this same ordered world packet stream.
        acknowledgedItemRequests_ = itemRequestFence_->sequence;
        itemRequestFence_.reset();
        Star::erase_if(pendingTileEdits_, [&](auto const& edit) {
            return edit.second->sequence <= acknowledgedItemRequests_;
        });
    }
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

std::expected<void, StarException>
WorldClient::notify_entity_create_(std::shared_ptr<Entity> const& entity,
                                   std::shared_ptr<EntityFactory const>& entityFactory) {
    if (!entity->is_master())
        return {};
    auto const entityId = entity->entity_id();
    if (masterEntitiesNetVersion_.contains(entityId))
        return {};

    auto const rules = clientState_->net_compatibility_rules();
    auto firstState = entity->write_net_state(0, rules);
    if (!firstState)
        return std::unexpected(std::move(firstState.error()));
    if (!entityFactory) {
        auto loaded = root().content().get<EntityFactory>();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        entityFactory = std::move(*loaded);
    }
    auto store = entityFactory->net_store_entity(entity, rules);
    if (!store)
        return std::unexpected(std::move(store.error()));
    outgoingPackets_.push_back(
        std::make_shared<EntityCreatePacket>(entity->entity_type(), std::move(*store),
                                             std::move(firstState->first), entityId));
    masterEntitiesNetVersion_[entityId] = firstState->second;
    return {};
}

List<EntityId> WorldClient::entity_ids() const {
    return entityMap_->entity_ids();
}

Vec2I WorldClient::environment_biome_track_position_() const {
    if (!in_world())
        return {};

    auto pos = Vec2I::floor(clientState_->window_center());
    return {worldState_.geometry().xwrap(pos[0]), pos[1]};
}

std::expected<std::reference_wrapper<std::optional<String> const>, StarException>
WorldClient::current_weather_domain_() const {
    static constexpr std::optional<String> NO_DOMAIN;
    if (!worldTemplate_)
        return std::cref(NO_DOMAIN);

    if (clientState_->window().is_empty())
        return std::cref(weatherDomain_);

    auto layer = worldTemplate_->weather_layer_at(Vec2I::floor(clientState_->window_center()));
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    return std::cref(*layer ? (*layer)->get().domain : NO_DOMAIN);
}

void WorldClient::play_alt_music_(StringList tracks, float fadeTime, int loops) {
    if (!altMusicDescription_)
        musicTrack_.set_volume(0.0f, 0.0f, fadeTime);
    altMusicDescription_ =
        std::make_shared<AmbientNoisesDescription const>(AmbientTrackGroup(std::move(tracks)),
                                                         AmbientTrackGroup{}, loops);
}

void WorldClient::stop_alt_music_(float fadeTime) {
    if (!altMusicDescription_)
        return;
    altMusicDescription_.reset();
    altMusicTrack_.stop_ambient(fadeTime);
    musicTrack_.set_volume(1.0f, 0.0f, fadeTime);
}

std::expected<std::shared_ptr<Biome const>, StarException>
WorldClient::main_environment_biome_() const {
    if (!in_world()) {
        return {};
    }

    Vec2I pos = environment_biome_track_position_();
    return worldTemplate_->environment_biome(pos[0], pos[1]);
}

std::expected<float, StarException> WorldClient::light_level(Vec2F const& pos) const {
    if (!in_world()) {
        return 0.0f;
    }
    return world_impl::light_level(root().content().capture(), tileArray_, entityMap_,
                                   worldState_.geometry(), worldTemplate_, sky_,
                                   lightIntensityCalculator_, pos);
}

std::expected<bool, StarException> WorldClient::breathable(Vec2F const& pos) const {
    if (!in_world()) {
        return true;
    }

    return world_impl::breathable(*this, tileArray_, dungeonIdBreathable_, worldTemplate_, pos);
}

std::expected<float, StarException> WorldClient::threat_level() const {
    if (!in_world()) {
        return 0.0f;
    }
    return worldTemplate_->threat_level();
}

std::expected<StringList, StarException>
WorldClient::environment_status_effects(Vec2F const& pos) const {
    if (!in_world()) {
        return {};
    }

    return worldTemplate_->environment_status_effects(std::floor(pos[0]), std::floor(pos[1]));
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
    auto layer = worldTemplate_->weather_layer_at(Vec2I::floor(pos));
    if (!layer) {
        return std::unexpected(std::move(layer.error()));
    }
    if (!*layer || !(*layer)->get().domain) {
        return false;
    }
    auto domain = worldTemplate_->weather_domain(*(*layer)->get().domain);
    if (!domain) {
        return std::unexpected(std::move(domain.error()));
    }
    if (*domain && (*layer)->get().domain == weatherDomain_ &&
        pos[1] > (*domain)->get().effectsMinHeight &&
        liquid_level(Vec2I::floor(pos)).liquid == EMPTY_LIQUID_ID) {
        auto result303 = this->root().assets();
        if (!result303)
            return std::unexpected(std::move(result303.error()));
        auto assets = (std::move(*result303));
        auto result304 = assets->json("/weather.config:weatherRayCheckDistance");
        if (!result304)
            return std::unexpected(std::move(result304.error()));
        auto result305 = (std::move(*result304)).to_float();
        if (!result305)
            return std::unexpected(std::move(result305.error()));
        float weatherRayCheckDistance = (std::move(*result305));
        auto result306 = assets->json("/weather.config:weatherRayCheckWindInfluence");
        if (!result306)
            return std::unexpected(std::move(result306.error()));
        auto result307 = (std::move(*result306)).to_float();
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
    return worldTemplate_->underground_level() >= pos[1];
}

std::expected<bool, StarException> WorldClient::disable_death_drops() const {
    if (const auto& parameters = worldTemplate_->world_parameters()) {
        return parameters->disableDeathDrops;
    }
    return false;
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
    if (!in_world()) {
        return {};
    }

    if (worldProperties_[propertyName] == property) {
        return {};
    }

    outgoingPackets_.push_back(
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

void WorldClient::disconnect_all_wires(Vec2I wireEntityPosition, WireNode const& node) {
    outgoingPackets_.push_back(
        std::make_shared<DisconnectAllWiresPacket>(wireEntityPosition, node));
}

void WorldClient::wire(Vec2I const& outputPosition, std::size_t outputIndex,
                       Vec2I const& inputPosition, std::size_t inputIndex) {
    WireConnection output = {.entityLocation = outputPosition, .nodeIndex = outputIndex};
    WireConnection input = {.entityLocation = inputPosition, .nodeIndex = inputIndex};
    connect_wire(output, input);
}

void WorldClient::connect_wire(WireConnection const& output, WireConnection const& input) {
    outgoingPackets_.push_back(std::make_shared<ConnectWirePacket>(output, input));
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

    outgoingPackets_.emplace_back(std::move(damageNotification));
    return true;
}

bool WorldClient::verify_broadcast_signature_(std::shared_ptr<Player> const& player, bool legacy,
                                              std::span<char const> publicKey,
                                              std::span<char const> signature,
                                              std::span<char const> message) {
    auto& state = broadcastVerifiers_[player->entity_id()];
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
    if (broadcastCallback_) {
        return broadcastCallback_(std::move(player), broadcast);
    } else {
        return false;
    }
}

void WorldClient::ClientRenderCallback::clear() {
    lightSources.clear();
    particles.clear();
    audios.clear();
    previewTiles.clear();
    overheadBars.clear();
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_drawable(Drawable drawable, EntityRenderLayer renderLayer) {
    if (!drawableTarget)
        return {};
    if (positionOffset != Vec2F())
        drawable.translate(positionOffset);
    drawableTarget->get().append(renderLayer, std::move(drawable));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_drawables(List<Drawable> drawables,
                                                 EntityRenderLayer renderLayer, Vec2F translate) {
    if (!drawableTarget || drawables.empty())
        return {};

    bool const hasTranslation = translate != Vec2F();
    bool const hasPositionOffset = positionOffset != Vec2F();
    if (hasTranslation || hasPositionOffset) {
        for (auto& drawable : drawables) {
            if (hasTranslation)
                drawable.translate(translate);
            if (hasPositionOffset)
                drawable.translate(positionOffset);
        }
    }
    drawableTarget->get().append_range(renderLayer, std::move(drawables));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_light_source(LightSource lightSource) {
    if (positionOffset != Vec2F())
        lightSource.translate(positionOffset);
    lightSources.push_back(std::move(lightSource));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_particle(Particle&& particle) {
    particles.push_back(std::move(particle));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_audio(std::shared_ptr<AudioInstance> audio) {
    audios.push_back(std::move(audio));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_tile_preview(PreviewTile preview) {
    previewTiles.push_back(std::move(preview));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_overhead_bar(OverheadBar bar) {
    if (positionOffset != Vec2F())
        bar.entityPosition += positionOffset;
    overheadBars.push_back(std::move(bar));
    return {};
}

double WorldClient::epoch_time() const {
    if (!in_world())
        return 0;
    return sky_->epoch_time();
}

std::uint32_t WorldClient::day() const {
    if (!in_world())
        return 0;
    return sky_->day();
}

float WorldClient::day_length() const {
    if (!in_world())
        return 0;
    return sky_->day_length();
}

float WorldClient::time_of_day() const {
    if (!in_world())
        return 0;
    return sky_->time_of_day();
}

std::shared_ptr<LuaRoot> WorldClient::lua_root() {
    return luaRoot_;
}

std::expected<StringMap<LuaCallbacks>, StarException> WorldClient::lua_thread_callbacks() const {
    return luaThreadCallbacks_;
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

std::expected<RpcPromise<Vec2F>, StarException>
WorldClient::find_unique_entity(String const& uniqueId) {
    if (!in_world()) {
        return RpcPromise<Vec2F>::make_failed("Not currently in a world");
    }

    if (auto entity = entityMap_->unique_entity(uniqueId)) {
        return RpcPromise<Vec2F>::make_fulfilled(entity->position());
    }

    auto pair = RpcPromise<Vec2F>::make_pair();
    auto& rpcPromises = findUniqueEntityResponses_[uniqueId];
    if (rpcPromises.empty()) {
        outgoingPackets_.push_back(std::make_shared<FindUniqueEntityPacket>(uniqueId));
    }
    rpcPromises.push_back(pair.second);

    return pair.first;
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
        entity = entityMap_->entity(id);
        if (!entity && *owner == clientId_)
            return RpcPromise<Json>::make_failed("Unknown entity");
    } else {
        entity = entityMap_->unique_entity(std::get<String>(targetId));
    }

    if (entity && entity->is_master()) {
        return to_message_promise(entity->receive_message(*clientId_, message, args),
                                  "Message not handled by entity");
    } else {
        auto pair = RpcPromise<Json>::make_pair();
        Uuid uuid(this->root().random());
        entityMessageResponses_[uuid] = pair.second;
        outgoingPackets_.push_back(
            std::make_shared<EntityMessagePacket>(targetId, message, args, uuid));
        return pair.first;
    }
}

std::expected<List<ChatAction>, StarException> WorldClient::pull_pending_chat_actions() {
    List<ChatAction> result;
    if (entityMap_) {
        {
            auto result310 = entityMap_->all<ChattyEntity>();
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
    RectI clientWindow = clientState_->window();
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
WorldClient::inform_tile_prediction_(Vec2I const& pos, TileModification const& modification,
                                     std::optional<PredictedTile>& previous) {
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto placement = std::get_if<PlaceMaterial>(&modification);
    auto color = std::get_if<PlaceMaterialColor>(&modification);
    PredictedTile::Paint paint;
    std::optional<CollisionKind> collision;
    bool stationary = false;
    if (placement && placement->layer == TileLayer::Foreground) {
        auto materials = root().content().get<MaterialDatabase>();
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
        auto materials = root().content().get<MaterialDatabase>();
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

std::expected<void, StarException> WorldClient::setup_force_regions_() {
    forceRegions_.clear();
    if (!worldTemplate_)
        return {};
    auto parameters = worldTemplate_->world_parameters();
    if (!parameters || parameters->worldEdgeForceRegions == WorldEdgeForceRegionType::None)
        return {};
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/worldserver.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    return parameters->append_edge_force_regions(forceRegions_, *config,
                                                 Vec2F(worldTemplate_->size()),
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
