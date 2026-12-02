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

using ZSTD_CCtx = struct ZSTD_CCtx_s;
using ZSTD_DCtx = struct ZSTD_DCtx_s;
using ZSTD_DStream = ZSTD_DCtx;
using ZSTD_CStream = ZSTD_CCtx;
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
const String secret_broadcast_public_key = "SecretBroadcastPublicKey";
constexpr std::string_view secret_broadcast_prefix("\0Broadcast\0", sizeof("\0Broadcast\0") - 1);
const String legacy_voice_public_key(std::string("\0SE_VOICE_SIGNING_KEY",
                                                 sizeof("\0SE_VOICE_SIGNING_KEY") - 1));
constexpr std::string_view legacy_voice_prefix("data\0voice\0", sizeof("data\0voice\0") - 1);

std::optional<std::reference_wrapper<Directives const>>
select_directive(std::shared_ptr<VisitableWorldParameters const> const& parameters,
                 EntityId entity_id) {
    if (!parameters || !parameters->globalDirectives || parameters->globalDirectives->empty())
        return {};
    auto const& options = *parameters->globalDirectives;
    auto const& selected = options[static_cast<unsigned>(entity_id) % options.size()];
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

const float WorldClient::DropDist = 6.0f;
WorldClient::WorldClient(Root& root, UniverseClient& universe)
    : World(root),
      m_currentStep(0),
      m_current_time(0),
      m_pending_light_ready(false),
      m_subWorldId(main_client_world_id),
      m_worldDimLevel(0),
      m_latency(0),
      m_ambient_sounds(root),
      m_music_track(root),
      m_alt_music_track(root),
      m_broadcast_public_key(
          std::string(root.identity().public_key().begin(), root.identity().public_key().end())),
      m_universe(universe) {}

std::expected<std::shared_ptr<WorldClient>, StarException>
WorldClient::create(Root& root, std::shared_ptr<Player> mainPlayer,
                    std::shared_ptr<LuaRoot> luaRoot, UniverseClient& universe) {
    auto client = std::shared_ptr<WorldClient>(new WorldClient(root, universe));
    auto state = WorldClientState::create(root);
    if (!state)
        return std::unexpected(std::move(state.error()));
    client->m_clientState = std::move(*state);
    auto weather = ClientWeather::create(root);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    client->m_weather = std::move(*weather);
    auto initialized = client->initialize(std::move(mainPlayer), std::move(luaRoot), universe);
    if (!initialized) {
        auto cleared = client->close();
        if (!cleared)
            return std::unexpected(initialized.error().with_context(
                Star::format("Error rolling back client creation: {}", cleared.error().what())));
        return std::unexpected(std::move(initialized.error()));
    }
    return client;
}

std::expected<void, StarException> WorldClient::initialize(std::shared_ptr<Player> mainPlayer,
                                                           std::shared_ptr<LuaRoot> luaRoot,
                                                           UniverseClient& universe) {
    auto& root = this->root();
    // main client world, set up to render

    auto result1 = root.assets();
    if (!result1)
        return std::unexpected(std::move(result1.error()));
    auto assets = (std::move(*result1));
    m_universe = universe;

    auto result2 = assets->json("/client.config");
    if (!result2)
        return std::unexpected(std::move(result2.error()));
    m_clientConfig = (std::move(*result2));
    m_expiry_timer = GameTimer(0);
    m_headless = false;
    m_subWorldId = main_client_world_id;

    m_currentStep = 0;
    m_current_time = 0;
    m_fullBright = false;
    m_asyncLighting = false;
    auto result3 = m_clientConfig.get_float("worldDimTime");
    if (!result3)
        return std::unexpected(std::move(result3.error()));
    m_world_dim_timer = GameTimer((std::move(*result3)));
    m_world_dim_timer.set_done();
    m_worldDimLevel = 0.0f;

    auto result4 = m_clientConfig.get_float("parallaxFadeTime");
    if (!result4)
        return std::unexpected(std::move(result4.error()));
    m_parallax_fade_timer = GameTimer((std::move(*result4)));
    m_parallax_fade_timer.set_done();

    m_collisionDebug = false;
    m_inWorld = false;

    m_luaRoot = std::move(luaRoot);
    auto result5 = lua_bindings::makeUniverseClientThreadCallbacks(this->root(), universe);
    if (!result5)
        return std::unexpected(std::move(result5.error()));
    m_luaThreadCallbacks["universe"] = (std::move(*result5));
    auto result6 =
        lua_bindings::make_celestial_callbacks(this->root(), universe.celestial_database());
    if (!result6)
        return std::unexpected(std::move(result6.error()));
    m_luaThreadCallbacks["celestial"] = (std::move(*result6));

    m_mainPlayer = std::move(mainPlayer);

    centerClientWindowOnPlayer(Vec2U(100, 100));

    m_collision_generator.init(
        [&self = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return self.effective_collision({x, y}, self.m_tileArray->tile({x, y}));
        });

    auto result7 = m_clientConfig.get_float("modifiedTilePredictionTimeout");
    if (!result7)
        return std::unexpected(std::move(result7.error()));
    m_modifiedTilePredictionTimeout =
        static_cast<int>(std::round((std::move(*result7)) / this->root().timing().time_step));

    m_latency = std::chrono::milliseconds::zero();

    auto result8 = m_clientConfig.get_object("blockDamageParticle");
    if (!result8)
        return std::unexpected(std::move(result8.error()));
    auto result9 = Particle::create(this->root(), (std::move(*result8)));
    if (!result9)
        return std::unexpected(std::move(result9.error()));
    m_blockDamageParticle = (std::move(*result9));
    auto result10 = m_clientConfig.get_object("blockDamageParticleVariance");
    if (!result10)
        return std::unexpected(std::move(result10.error()));
    auto result11 = Particle::create(this->root(), (std::move(*result10)));
    if (!result11)
        return std::unexpected(std::move(result11.error()));
    m_blockDamageParticleVariance = (std::move(*result11));
    auto result12 = m_clientConfig.get_float("blockDamageParticleProbability");
    if (!result12)
        return std::unexpected(std::move(result12.error()));
    m_blockDamageParticleProbability = (std::move(*result12));

    auto result13 = m_clientConfig.get_object("blockDingParticle");
    if (!result13)
        return std::unexpected(std::move(result13.error()));
    auto result14 = Particle::create(this->root(), (std::move(*result13)));
    if (!result14)
        return std::unexpected(std::move(result14.error()));
    m_blockDingParticle = (std::move(*result14));
    auto result15 = m_clientConfig.get_object("blockDingParticleVariance");
    if (!result15)
        return std::unexpected(std::move(result15.error()));
    auto result16 = Particle::create(this->root(), (std::move(*result15)));
    if (!result16)
        return std::unexpected(std::move(result16.error()));
    m_blockDingParticleVariance = (std::move(*result16));
    auto result17 = m_clientConfig.get_float("blockDingParticleProbability");
    if (!result17)
        return std::unexpected(std::move(result17.error()));
    m_blockDingParticleProbability = (std::move(*result17));

    auto batch_duration = m_clientConfig.get_float("damageNotificationBatchDuration");
    if (!batch_duration)
        return std::unexpected(std::move(batch_duration.error()));
    m_damage_notification_batch_duration = std::chrono::duration<float>(*batch_duration);

    auto result19 = assets->json("/interface.config:ambientTrackFadeInTime");
    if (!result19)
        return std::unexpected(std::move(result19.error()));
    auto result20 = (std::move(*result19)).to_float();
    if (!result20)
        return std::unexpected(std::move(result20.error()));
    m_ambient_sounds.set_track_fade_in_time(*result20);
    auto result21 = assets->json("/interface.config:ambientTrackSwitchGrace");
    if (!result21)
        return std::unexpected(std::move(result21.error()));
    auto result22 = (std::move(*result21)).to_float();
    if (!result22)
        return std::unexpected(std::move(result22.error()));
    m_ambient_sounds.set_track_switch_grace(*result22);

    auto result23 = assets->json("/interface.config:musicTrackSwitchGrace");
    if (!result23)
        return std::unexpected(std::move(result23.error()));
    auto result24 = (std::move(*result23)).to_float();
    if (!result24)
        return std::unexpected(std::move(result24.error()));
    m_music_track.set_track_switch_grace(*result24);
    auto result25 = assets->json("/interface.config:musicTrackFadeInTime");
    if (!result25)
        return std::unexpected(std::move(result25.error()));
    auto result26 = (std::move(*result25)).to_float();
    if (!result26)
        return std::unexpected(std::move(result26.error()));
    m_music_track.set_track_fade_in_time(*result26);
    m_alt_music_track.set_track_fade_in_time(*result26);
    // Alternate tracks historically use the fade-in interval as their switch grace.
    m_alt_music_track.set_track_switch_grace(*result26);

    m_pending_light_ready = false;

    auto result31 = clearWorld();
    if (!result31)
        return std::unexpected(std::move(result31.error()));
    return {};
}

std::expected<std::shared_ptr<WorldClient>, StarException>
WorldClient::create(Root& root, ClientSubWorldId subWorldId, UniverseClient& universe) {
    auto client = std::shared_ptr<WorldClient>(new WorldClient(root, universe));
    auto state = WorldClientState::create(root);
    if (!state)
        return std::unexpected(std::move(state.error()));
    client->m_clientState = std::move(*state);
    if (auto context = universe.client_context())
        client->m_clientState->setNetCompatibilityRules(context->net_compatibility_rules());
    auto weather = ClientWeather::create(root);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    client->m_weather = std::move(*weather);
    auto initialized = client->initialize(subWorldId, universe);
    if (!initialized) {
        auto cleared = client->close();
        if (!cleared)
            return std::unexpected(initialized.error().with_context(
                Star::format("Error rolling back client creation: {}", cleared.error().what())));
        return std::unexpected(std::move(initialized.error()));
    }
    return client;
}

std::expected<void, StarException> WorldClient::initialize(ClientSubWorldId subWorldId,
                                                           UniverseClient& universe) {
    auto& root = this->root();
    // client subworld, doesn't render

    auto result32 = root.assets();
    if (!result32)
        return std::unexpected(std::move(result32.error()));
    auto assets = (std::move(*result32));
    m_universe = universe;

    auto result33 = assets->json("/client.config");
    if (!result33)
        return std::unexpected(std::move(result33.error()));
    m_clientConfig = (std::move(*result33));
    auto result34 = m_clientConfig.get_float("idleSubWorldExpireTime");
    if (!result34)
        return std::unexpected(std::move(result34.error()));
    m_expiry_timer = GameTimer((std::move(*result34)));
    m_headless = true;

    m_currentStep = 0;
    m_current_time = 0;

    m_inWorld = false;
    m_subWorldId = subWorldId;

    auto result35 = LuaRoot::create(this->root());
    if (!result35)
        return std::unexpected(std::move(result35.error()));
    m_luaRoot = (std::move(*result35));
    auto result36 = m_clientConfig.get_float("luaGcPause");
    if (!result36)
        return std::unexpected(std::move(result36.error()));
    auto result37 = m_clientConfig.get_float("luaGcStepMultiplier");
    if (!result37)
        return std::unexpected(std::move(result37.error()));
    m_luaRoot->tune_auto_garbage_collection((std::move(*result36)), (std::move(*result37)));
    auto result38 = lua_bindings::makeUniverseClientThreadCallbacks(this->root(), universe);
    if (!result38)
        return std::unexpected(std::move(result38.error()));
    m_luaThreadCallbacks["universe"] = (std::move(*result38));
    auto result39 =
        lua_bindings::make_celestial_callbacks(this->root(), universe.celestial_database());
    if (!result39)
        return std::unexpected(std::move(result39.error()));
    m_luaThreadCallbacks["celestial"] = (std::move(*result39));
    m_luaRoot->add_callbacks("universe", m_luaThreadCallbacks["universe"]);
    m_luaRoot->add_callbacks("celestial", m_luaThreadCallbacks["celestial"]);

    m_collision_generator.init(
        [&self = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return self.effective_collision({x, y}, self.m_tileArray->tile({x, y}));
        });

    auto result42 = m_clientConfig.get_float("modifiedTilePredictionTimeout");
    if (!result42)
        return std::unexpected(std::move(result42.error()));
    m_modifiedTilePredictionTimeout =
        static_cast<int>(std::round((std::move(*result42)) / this->root().timing().time_step));

    m_latency = std::chrono::milliseconds::zero();

    auto batch_duration = m_clientConfig.get_float("damageNotificationBatchDuration");
    if (!batch_duration)
        return std::unexpected(std::move(batch_duration.error()));
    m_damage_notification_batch_duration = std::chrono::duration<float>(*batch_duration);

    auto result44 = clearWorld();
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
    std::optional<StarException> error;
    if (m_lightingThreadStarted) {
        {
            std::lock_guard locker(m_lightingMutex);
            m_lightingStopSource.request_stop();
            m_lightingCond.notify_all();
        }
        auto stopped = m_lightingThread.finish();
        if (!stopped)
            error.emplace(std::move(stopped.error()));
        m_lightingThread = {};
        m_lightingThreadStarted = false;
    }
    auto cleared = clearWorld();
    if (!cleared && !error)
        error.emplace(std::move(cleared.error()));
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

bool WorldClient::inWorld() const {
    return m_inWorld;
}

bool WorldClient::isHeadless() const {
    return m_headless;
}

ClientSubWorldId WorldClient::subWorldId() const {
    return m_subWorldId;
}

bool WorldClient::inSpace() const {
    if (!m_sky)
        return false;
    return m_sky->in_space();
}

bool WorldClient::flying() const {
    if (!m_sky)
        return false;
    return m_sky->flying();
}

void WorldClient::set_main_player(std::shared_ptr<Player> player) {
    if (m_mainPlayer != player) {
        m_mainPlayer = std::move(player);
        m_requestedDrops.clear();
        stop_alt_music(0.0f);
        if (inWorld() && m_mainPlayer)
            centerClientWindowOnPlayer();
    }
    sync_main_player_id();
}

bool WorldClient::main_player_handoff_pending() const {
    return m_draining_item_requests || m_acknowledged_item_requests != m_item_request_sequence;
}

bool WorldClient::prepare_main_player_handoff() {
    m_draining_item_requests = true;
    if (m_acknowledged_item_requests == m_item_request_sequence)
        return true;
    queue_ping(false);
    return false;
}

void WorldClient::cancel_main_player_handoff() {
    m_draining_item_requests = false;
}

void WorldClient::sync_main_player_id() {
    auto id = m_mainPlayer && m_mainPlayer->inWorld() ? m_mainPlayer->entityId() : null_entity_id;
    if (m_clientState->playerId() != id) {
        m_clientState->setPlayer(id);
        m_main_player_state_pending = true;
    }
}

bool WorldClient::mainPlayerDead() const {
    return inWorld() && !m_headless && m_mainPlayer &&
           entity(m_mainPlayer->entityId()) != m_mainPlayer;
}

std::expected<void, StarException> WorldClient::reviveMainPlayer() {
    if (!inWorld() || m_headless)
        return {};
    if (mainPlayerDead() && !m_mainPlayer->is_perma_dead()) {
        if (auto spawned = spawn_player(m_mainPlayer, m_playerStart); !spawned)
            return spawned;
        sync_main_player_id();
    }
    return revive_secondary_players();
}

bool WorldClient::secondary_respawn_allowed() const {
    // Own ship is a connection identity, not the currently focused player's UUID.
    return m_respawnInWorld || m_universe.get().playerOnOwnShip();
}

std::expected<void, StarException> WorldClient::apply_world_tech(Player& player) const {
    if (auto parameters = m_worldTemplate->worldParameters())
        return player.override_tech(parameters->overrideTech);
    return player.override_tech({});
}

std::expected<void, StarException> WorldClient::spawn_player(std::shared_ptr<Player> const& player,
                                                             Vec2F const& foot_position) {
    if (player->inWorld())
        return std::unexpected(
            WorldClientException("Cannot spawn a player that is already initialized"));
    auto id = m_entityMap->reserve_entity_id();
    if (!id)
        return std::unexpected(std::move(id.error()));

    bool const was_dead = player->is_dead();
    std::uint64_t revive_cost = 0;
    auto reject = [&](StarException error) -> std::expected<void, StarException> {
        if (player->inWorld()) {
            if (auto cleared = player->uninit(); !cleared)
                error = error.with_related(cleared.error(), "Uninitializing rejected player");
        }
        // Revival may already have restored health before a later step failed.
        if (was_dead && !player->is_dead()) {
            if (auto restored = player->kill(); !restored)
                error =
                    error.with_related(restored.error(), "Restoring rejected player's dead state");
        }
        if (revive_cost != 0) {
            if (auto refunded = player->inventory()->add_currency("money", revive_cost); !refunded)
                error = error.with_related(refunded.error(),
                                           "Refunding rejected player's revival cost");
        }
        return std::unexpected(std::move(error));
    };

    if (was_dead) {
        auto const previous_balance = player->currency("money");
        if (auto revived = player->revive(foot_position); !revived)
            return reject(std::move(revived.error()));
        revive_cost = previous_balance - std::min(previous_balance, player->currency("money"));
    } else if (auto moved = player->move_to(foot_position); !moved) {
        return std::unexpected(std::move(moved.error()));
    }
    if (auto initialized = player->init(*this, *id, EntityMode::Master); !initialized)
        return reject(std::move(initialized.error()));
    if (auto added = m_entityMap->add_entity(player); !added)
        return reject(std::move(added.error()));

    // The normal master sync publishes the create packet and subsequent deltas.
    return {};
}

std::expected<void, StarException>
WorldClient::add_secondary_player(std::shared_ptr<Player> const& player) {
    if (!inWorld() || m_headless || !player || player == m_mainPlayer || player->inWorld())
        return std::unexpected(WorldClientException("Cannot add a secondary player to this world"));
    if (player->is_perma_dead())
        return {};
    if (auto configured = apply_world_tech(*player); !configured)
        return configured;
    if (player->is_dead()) {
        if (!secondary_respawn_allowed())
            return {};
        return spawn_player(player, m_playerStart);
    }
    if (!m_mainPlayer || !m_mainPlayer->inWorld())
        return spawn_player(player, m_playerStart);
    auto offset = m_mainPlayer->feet_offset();
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    return spawn_player(player, m_mainPlayer->position() + *offset);
}

std::expected<void, StarException> WorldClient::revive_secondary_players() {
    bool allowed = false;
    for (auto const& player : m_universe.get().secondary_players()) {
        if (player->inWorld() || !player->is_dead() || player->mode_config().permadeath)
            continue;
        if (!allowed) {
            // The context identifying the new ship can arrive after WorldStart.
            if (!secondary_respawn_allowed())
                return {};
            allowed = true;
        }
        if (auto spawned = spawn_player(player, m_playerStart); !spawned)
            return spawned;
    }
    return {};
}

bool WorldClient::respawnInWorld() const {
    return m_respawnInWorld;
}

void WorldClient::setRespawnInWorld(bool respawnInWorld) {
    m_respawnInWorld = respawnInWorld;
}

std::int64_t WorldClient::latency() const {
    return m_latency.count();
}

std::expected<void, StarException> WorldClient::resendEntity(EntityId entityId) {
    auto entity = m_entityMap->entity(entityId);
    if (!entity || !entity->isMaster() || !m_masterEntitiesNetVersion.contains(entity->entityId()))
        return {};
    auto fromVersion = m_masterEntitiesNetVersion.extract_value(entity->entityId());
    if (!fromVersion)
        return std::unexpected(std::move(fromVersion.error()));
    auto netRules = m_clientState->netCompatibilityRules();
    auto state = entity->write_net_state(*fromVersion, netRules);
    if (!state)
        return std::unexpected(std::move(state.error()));
    m_outgoingPackets.push_back(
        std::make_shared<EntityDestroyPacket>(entity->entityId(), std::move(state->first), false));
    std::shared_ptr<EntityFactory const> entity_factory;
    return notify_entity_create(entity, entity_factory);
}

std::expected<void, StarException> WorldClient::removeEntity(EntityId entityId, bool andDie) {
    m_broadcast_verifiers.erase(entityId);
    auto entity = m_entityMap->entity(entityId);
    if (!entity)
        return {};

    std::optional<DetachedPlantEffects> detached_effects;
    std::optional<DetachedProjectileEffects> detached_projectile;
    std::optional<StarException> projectile_failure;
    if (andDie) {
        ClientRenderCallback render_callback(std::nullopt);
        NullRenderCallback hidden_events;
        bool hidden = m_startupHiddenEntities.contains(entityId);
        RenderCallback& events = hidden ? static_cast<RenderCallback&>(hidden_events)
                                        : static_cast<RenderCallback&>(render_callback);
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
            auto directive = select_directive(directive_parameters(), entityId);
            publish_entity_events(render_callback, directive);
            if (!collected || !destroyed) {
                auto error =
                    collected ? std::move(destroyed.error()) : std::move(collected.error());
                if (entity->isMaster())
                    return std::unexpected(std::move(error));
                detached_projectile.emplace(
                    DetachedProjectileEffects{entity, entityId, m_currentStep, hidden, !collected,
                                              directive ? directive->get() : Directives{}});
                projectile_failure.emplace(std::move(error));
            }
        } else {
            if (!collected) {
                if (entity->isMaster())
                    return std::unexpected(std::move(collected.error()));
                auto issue = Star::print_exception(collected.error(), true);
                if (!m_entityExceptionsLogged.insert(hash_of(issue)).second)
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

            auto directive = select_directive(directive_parameters(), entityId);
            if (!m_headless && has_pending_plant_effects(entity))
                detached_effects.emplace(
                    DetachedPlantEffects{entity, entityId, m_currentStep, hidden,
                                         directive ? directive->get() : Directives{}});
            publish_entity_events(render_callback, directive);
        }
    }

    if (auto version = m_masterEntitiesNetVersion.find_ref(entityId)) {
        auto netRules = m_clientState->netCompatibilityRules();
        auto state = entity->write_net_state(version->get(), netRules);
        if (!state)
            return std::unexpected(std::move(state.error()));
        ByteArray finalNetState = std::move(state->first);
        m_outgoingPackets.push_back(std::make_shared<EntityDestroyPacket>(entity->entityId(),
                                                                          std::move(finalNetState),
                                                                          andDie));
        m_masterEntitiesNetVersion.erase(entityId);
    }

    m_entityMap->remove_entity(entityId);
    m_entityPresentation.remove(entityId);
    m_hiddenEntityAudio.remove(entityId);
    m_startupHiddenEntities.remove(entityId);
    if (detached_projectile) {
        m_detached_projectile_effects.push_back(std::move(*detached_projectile));
        return report_projectile_effect_failure(entityId, *projectile_failure);
    }
    if (auto uninitialized = entity->uninit(); !uninitialized)
        return uninitialized;
    if (detached_effects)
        m_detached_plant_effects.push_back(std::move(*detached_effects));
    return {};
}

void WorldClient::publish_entity_events(
    ClientRenderCallback& events,
    std::optional<std::reference_wrapper<Directives const>> directive) {
    if (directive)
        for (auto& particle : events.particles)
            particle.directives.append(directive->get());
    m_particles->add_particles(std::move(events.particles));
    m_samples.append_range(std::move(events.audios));
}

std::expected<void, StarException>
WorldClient::report_projectile_effect_failure(EntityId id, StarException const& error) {
    auto issue = Star::print_exception(error, true);
    if (!m_entityExceptionsLogged.insert(hash_of(issue)).second)
        return {};
    return root()
        .logger()
        .error("WorldClient: Exception caught dispatching projectile {} events: {}", id, issue);
}

std::expected<void, StarException> WorldClient::collect_detached_projectile_effects() {
    std::expected<void, StarException> result;
    NullRenderCallback hidden;
    std::erase_if(m_detached_projectile_effects, [&](DetachedProjectileEffects& pending) {
        if (!result || pending.detached_step == m_currentStep)
            return false;
        m_event_render_callback.clear();
        RenderCallback& sink = pending.hidden
                                   ? static_cast<RenderCallback&>(hidden)
                                   : static_cast<RenderCallback&>(m_event_render_callback);
        std::expected<void, StarException> drained;
        if (pending.collect_live) {
            drained = pending.source->collect_render_events(sink);
            if (drained)
                pending.collect_live = false;
        }
        if (drained)
            drained = pending.source->destroy(std::ref(sink));
        if (!pending.hidden)
            publish_entity_events(m_event_render_callback,
                                  pending.directive.empty()
                                      ? std::nullopt
                                      : std::optional{std::cref(pending.directive)});
        if (!drained) {
            result = report_projectile_effect_failure(pending.id, drained.error());
            return false;
        }
        result = pending.source->uninit();
        return true;
    });
    return result;
}

std::expected<void, StarException> WorldClient::collect_detached_plant_effects() {
    std::expected<void, StarException> result;
    NullRenderCallback hidden;
    std::erase_if(m_detached_plant_effects, [&](DetachedPlantEffects& events) {
        if (!result || events.detached_step == m_currentStep)
            return false;
        m_event_render_callback.clear();
        auto collected = events.source->collect_render_events(
            events.hidden ? static_cast<RenderCallback&>(hidden)
                          : static_cast<RenderCallback&>(m_event_render_callback));
        if (!events.hidden) {
            if (!events.directive.empty())
                for (auto& particle : m_event_render_callback.particles)
                    particle.directives.append(events.directive);
            m_particles->add_particles(std::move(m_event_render_callback.particles));
            m_samples.append_range(std::move(m_event_render_callback.audios));
        }
        if (!collected) {
            auto issue = Star::print_exception(collected.error(), true);
            if (m_entityExceptionsLogged.insert(hash_of(issue)).second)
                result = this->root().logger().error("WorldClient: Exception caught collecting "
                                                     "detached plant {} presentation events: {}",
                                                     events.id, issue);
        }
        return !has_pending_plant_effects(events.source);
    });
    return result;
}

std::shared_ptr<WorldTemplate const> WorldClient::currentTemplate() const {
    return m_worldTemplate;
}

void WorldClient::setTemplate(Json newTemplate) {
    m_outgoingPackets.push_back(
        std::make_shared<UpdateWorldTemplatePacket>(std::move(newTemplate)));
}

std::shared_ptr<Sky const> WorldClient::currentSky() const {
    return m_sky;
}

void WorldClient::timer(float delay, WorldAction worldAction) {
    if (!inWorld())
        return;

    m_timers.push_back({delay, worldAction});
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::closestEntity(Vec2F const& center, float radius, EntityFilter selector) const {
    if (!inWorld()) {
        return {};
    }

    return m_entityMap->closest_entity(center, radius, selector);
}

std::expected<void, StarException> WorldClient::forAllEntities(EntityCallback callback) const {
    return m_entityMap->for_all_entities(callback);
}

std::expected<void, StarException> WorldClient::forEachEntity(RectF const& boundBox,
                                                              EntityCallback callback) const {
    if (!inWorld()) {
        return {};
    }
    return m_entityMap->for_each_entity(boundBox, callback);
}

std::expected<void, StarException> WorldClient::forEachEntityLine(Vec2F const& begin,
                                                                  Vec2F const& end,
                                                                  EntityCallback callback) const {
    if (!inWorld()) {
        return {};
    }
    return m_entityMap->for_each_entity_line(begin, end, callback);
}

std::expected<void, StarException>
WorldClient::forEachEntityAtTile(Vec2I const& pos, EntityCallbackOf<TileEntity> callback) const {
    if (!inWorld()) {
        return {};
    }
    return m_entityMap->for_each_entity_at_tile(pos, callback);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::findEntity(RectF const& boundBox, EntityFilter entityFilter) const {
    if (!inWorld()) {
        return {};
    }
    return m_entityMap->find_entity(boundBox, entityFilter);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::findEntityLine(Vec2F const& begin, Vec2F const& end, EntityFilter entityFilter) const {
    if (!inWorld()) {
        return {};
    }
    return m_entityMap->find_entity_line(begin, end, entityFilter);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldClient::findEntityAtTile(Vec2I const& pos, EntityFilterOf<TileEntity> entityFilter) const {
    if (!inWorld()) {
        return {};
    }
    return m_entityMap->find_entity_at_tile(pos, entityFilter);
}

std::expected<bool, StarException> WorldClient::tileIsOccupied(Vec2I const& pos, TileLayer layer,
                                                               bool includeEphemeral,
                                                               bool checkCollision) const {
    if (!inWorld()) {
        return false;
    }
    return WorldImpl::tileIsOccupied(m_tileArray, m_entityMap, pos, layer, includeEphemeral,
                                     checkCollision);
}

std::expected<CollisionKind, StarException> WorldClient::tileCollisionKind(Vec2I const& pos) const {
    if (!inWorld()) {
        return CollisionKind::Null;
    }
    return WorldImpl::tileCollisionKind(m_tileArray, m_entityMap, pos);
}

CollisionKind WorldClient::effective_collision(Vec2I const& pos, ClientTile const& tile) const {
    if (!m_predicted_tiles.empty()) {
        auto prediction = m_predicted_tiles.find_ref(m_geometry.xwrap(pos));
        if (prediction && prediction->get().collision &&
            (tile.collision != CollisionKind::Null || m_tileArray->tile_loaded(pos)))
            return *prediction->get().collision;
    }
    return tile.collision;
}

void WorldClient::invalidate_prediction_change(Vec2I const& pos,
                                               std::optional<CollisionKind> before,
                                               std::optional<CollisionKind> after) {
    if (before == after)
        return;
    if (auto tile = m_tileArray->modify_tile(pos)) {
        auto authoritative = tile->get().collision;
        if (before.value_or(authoritative) != after.value_or(authoritative))
            WorldImpl::invalidate_collision_cache(*m_tileArray, RectI::with_size(pos, {1, 1}));
    }
}

std::expected<bool, StarException> WorldClient::collision_blocks_satisfy(
    RectI const& region,
    std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate)
    const {
    if (!inWorld())
        return false;
    return WorldImpl::collision_blocks_satisfy(
        *m_tileArray, region, m_collision_generator,
        [&self = *this](Vec2I const& pos, ClientTile const& tile) {
            return self.effective_collision(pos, tile);
        },
        predicate);
}

std::expected<bool, StarException> WorldClient::isTileConnectable(Vec2I const& pos, TileLayer layer,
                                                                  bool tilesOnly) const {
    if (!inWorld()) {
        return false;
    }

    return m_tileArray->tile(pos).isConnectable(layer, tilesOnly);
}

std::expected<bool, StarException>
WorldClient::pointTileCollision(Vec2F const& point, CollisionSet const& collisionSet) const {
    if (!inWorld()) {
        return false;
    }

    return m_tileArray->tile(Vec2I(point.floor())).isColliding(collisionSet);
}

std::expected<bool, StarException>
WorldClient::lineTileCollision(Vec2F const& begin, Vec2F const& end,
                               CollisionSet const& collisionSet) const {
    if (!inWorld()) {
        return false;
    }

    return WorldImpl::line_tile_collision(m_geometry, *m_tileArray, begin, end, collisionSet);
}

std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
WorldClient::lineTileCollisionPoint(Vec2F const& begin, Vec2F const& end,
                                    CollisionSet const& collisionSet) const {
    if (!inWorld()) {
        return {};
    }

    return WorldImpl::line_tile_collision_point(m_geometry, *m_tileArray, begin, end, collisionSet);
}

std::expected<List<Vec2I>, StarException>
WorldClient::collidingTilesAlongLine(Vec2F const& begin, Vec2F const& end,
                                     CollisionSet const& collisionSet, int maxSize,
                                     bool includeEdges) const {
    if (!inWorld()) {
        return {};
    }

    return WorldImpl::colliding_tiles_along_line(m_geometry, *m_tileArray, begin, end, collisionSet,
                                                 maxSize, includeEdges);
}

std::expected<bool, StarException>
WorldClient::rectTileCollision(RectI const& region, CollisionSet const& collisionSet) const {
    if (!inWorld()) {
        return false;
    }

    return WorldImpl::rectTileCollision(m_tileArray, region, collisionSet);
}

LiquidLevel WorldClient::liquidLevel(Vec2I const& pos) const {
    if (!inWorld())
        return {};
    return m_tileArray->tile(pos).liquid;
}

std::expected<LiquidLevel, StarException> WorldClient::liquidLevel(RectF const& region) const {
    if (!inWorld()) {
        return {};
    }
    return WorldImpl::liquid_level(*m_tileArray, region);
}

std::expected<TileModificationList, StarException>
WorldClient::validTileModifications(TileModificationList const& modificationList,
                                    bool allowEntityOverlap) const {
    if (!inWorld())
        return TileModificationList{};
    auto split = WorldImpl::splitTileModifications(this->root(), m_entityMap, modificationList,
                                                   allowEntityOverlap, m_tileGetterFunction,
                                                   [&self = *this](Vec2I pos, TileModification)
                                                       -> std::expected<bool, StarException> {
                                                       return !self.isTileProtected(pos);
                                                   });
    if (!split)
        return std::unexpected(std::move(split.error()));
    return std::move(split->first);
}

WorldClient::TileEditKey WorldClient::tile_edit_key(Vec2I const& position,
                                                    TileModification const& modification) const {
    auto layer = std::visit(
        [](auto const& edit) -> std::size_t {
            if constexpr (requires { edit.layer; })
                return edit.layer == TileLayer::Foreground ? 0 : 1;
            else
                return 0;
        },
        modification);
    return {m_geometry.xwrap(position), 2 * modification.index() + layer};
}

std::expected<TileModificationList, StarException>
WorldClient::applyTileModifications(TileModificationList const& modificationList,
                                    bool allowEntityOverlap) {
    return apply_tile_edits(modificationList, allowEntityOverlap, m_mainPlayer, {});
}

std::expected<TileModificationList, StarException>
WorldClient::apply_tile_modifications(TileModificationList const& modifications, bool allow_overlap,
                                      EntityId owner, Item const& consumed) {
    auto player = as<Player>(entity(owner));
    if (!player || !player->isMaster())
        return modifications;
    return apply_tile_edits(modifications, allow_overlap, player, std::cref(consumed));
}

std::expected<TileModificationList, StarException>
WorldClient::apply_tile_edits(TileModificationList const& modificationList, bool allowEntityOverlap,
                              std::shared_ptr<Player> const& owner,
                              std::optional<std::reference_wrapper<Item const>> consumed) {
    if (!inWorld() || m_draining_item_requests)
        return modificationList;
    // thanks to new prediction: do each one by one so that previous modifications affect placeability
    TileModificationList success, failures, temp;
    std::reference_wrapper<TileModificationList const> list = modificationList;
    std::shared_ptr<TileEditBatch const> batch;
    auto reject = [&](StarException error) -> std::expected<TileModificationList, StarException> {
        if (batch)
            for (auto const& [position, modification] : success)
                m_pending_tile_edits.erase(tile_edit_key(position, modification));
        return std::unexpected(std::move(error));
    };

    while (true) {
        bool yay = false;
        for (std::size_t i = 0; i != list.get().size(); ++i) {
            auto const& pair = list.get()[i];
            auto key = tile_edit_key(pair.first, pair.second);
            // A wire rejection has no request ID. Keep at most one outstanding
            // edit per field so it always refers to a single request.
            if (!m_pending_tile_edits.contains(key) && !isTileProtected(pair.first)) {
                auto result =
                    WorldImpl::validateTileModification(this->root(), m_entityMap, pair.first,
                                                        pair.second, allowEntityOverlap,
                                                        m_tileGetterFunction);

                if (!result)
                    return reject(std::move(result.error()));
                if (result->first) {
                    auto predicted = inform_tile_prediction(key.first, pair.second);
                    if (!predicted)
                        return reject(std::move(predicted.error()));
                    if (!m_headless) {
                        if (!batch)
                            batch = std::make_shared<TileEditBatch>(
                                TileEditBatch{m_item_request_sequence + 1, owner,
                                              consumed ? consumed->get().descriptor().with_count(1)
                                                       : ItemDescriptor{}});
                        m_pending_tile_edits.emplace(key, batch);
                    }
                    success.push_back(pair);
                    yay = true;
                    continue;
                }
            }
            failures.push_back(pair);
        }
        if (yay) {
            list = std::cref(temp = std::move(failures));
            failures = {};
            continue;
        } else {
            break;
        }
    }

    if (!success.empty()) {
        m_outgoingPackets.push_back(
            std::make_shared<ModifyTileListPacket>(std::move(success), true));
        if (batch)
            m_item_request_sequence = batch->sequence;
    }

    return failures;
}

std::expected<TileModificationList, StarException>
WorldClient::replaceTiles(TileModificationList const& modificationList,
                          TileDamage const& tileDamage, bool applyDamage) {
    return replace_tile_edits(modificationList, tileDamage, applyDamage, m_mainPlayer, {});
}

std::expected<TileModificationList, StarException>
WorldClient::replace_tiles(TileModificationList const& modifications, TileDamage const& damage,
                           bool apply_damage, EntityId owner, Item const& consumed) {
    auto player = as<Player>(entity(owner));
    if (!player || !player->isMaster())
        return modifications;
    return replace_tile_edits(modifications, damage, apply_damage, player, std::cref(consumed));
}

std::expected<TileModificationList, StarException>
WorldClient::replace_tile_edits(TileModificationList const& modificationList,
                                TileDamage const& tileDamage, bool applyDamage,
                                std::shared_ptr<Player> const& owner,
                                std::optional<std::reference_wrapper<Item const>> consumed) {
    if (!inWorld() || m_draining_item_requests)
        return modificationList;
    // Tell client it can't send a replace packet
    auto netRules = m_clientState->netCompatibilityRules();
    if (netRules.version() <= 3)
        return modificationList;

    TileModificationList success, failures;
    std::shared_ptr<TileEditBatch const> batch;
    for (auto pair : modificationList) {
        bool valid = false;
        auto key = tile_edit_key(pair.first, pair.second);
        if (!m_pending_tile_edits.contains(key) && !isTileProtected(pair.first)) {
            auto replacement = WorldImpl::validateTileReplacement(this->root(), pair.second);
            if (!replacement) {
                if (batch)
                    for (auto const& [position, modification] : success)
                        m_pending_tile_edits.erase(tile_edit_key(position, modification));
                return std::unexpected(std::move(replacement.error()));
            }
            valid = *replacement;
        }
        if (valid) {
            if (!m_headless) {
                if (!batch)
                    batch = std::make_shared<TileEditBatch>(
                        TileEditBatch{m_item_request_sequence + 1, owner,
                                      consumed ? consumed->get().descriptor().with_count(1)
                                               : ItemDescriptor{}});
                m_pending_tile_edits.emplace(key, batch);
            }
            success.push_back(std::move(pair));
        } else {
            failures.push_back(std::move(pair));
        }
    }

    if (!success.empty()) {
        m_outgoingPackets.push_back(
            std::make_shared<ReplaceTileListPacket>(std::move(success), tileDamage, applyDamage));
        if (batch)
            m_item_request_sequence = batch->sequence;
    }

    return failures;
}

std::expected<bool, StarException>
WorldClient::damageWouldDestroy(Vec2I const& pos, TileLayer layer,
                                TileDamage const& tileDamage) const {
    if (!inWorld()) {
        return false;
    }
    return WorldImpl::damage_would_destroy(this->root(), *m_tileArray, pos, layer, tileDamage);
}

std::expected<float, StarException> WorldClient::gravity(Vec2F const& pos) const {
    if (!inWorld()) {
        return 0.0f;
    }

    if (m_overrideGravity) {
        return *m_overrideGravity;
    }

    auto dungeonId = m_tileArray->tile(Vec2I::round(pos)).dungeonId;
    if (auto gravity = m_dungeonIdGravity.maybe(dungeonId)) {
        return *gravity;
    }
    return currentTemplate()->gravity();
}

std::expected<float, StarException> WorldClient::windLevel(Vec2F const& pos) const {
    if (!inWorld()) {
        return 0.0f;
    }

    auto layer = m_worldTemplate->weatherLayerAt(Vec2I::floor(pos));
    if (!layer) {
        return std::unexpected(std::move(layer.error()));
    }
    if (!*layer || (*layer)->get().domain != m_weather_domain) {
        return WorldImpl::windLevel(m_tileArray, pos, 0.0f);
    }

    return WorldImpl::windLevel(m_tileArray, pos, m_weather->wind());
}

void WorldClient::setClientWindow(RectI window) {
    m_clientState->setWindow(window);
}

void WorldClient::centerClientWindowOnPlayer(Vec2U const& windowSize) {
    setClientWindow(RectI::with_center(Vec2I::floor(m_mainPlayer->position()), Vec2I(windowSize)));
}

void WorldClient::centerClientWindowOnPlayer() {
    centerClientWindowOnPlayer(Vec2U(clientWindow().size()));
}

RectI WorldClient::clientWindow() const {
    return m_clientState->window();
}

WorldClientState& WorldClient::clientState() {
    return *m_clientState;
}

std::shared_ptr<VisitableWorldParameters const> WorldClient::directive_parameters() const {
    return m_worldTemplate ? m_worldTemplate->worldParameters() : nullptr;
}

WorldClient::EntityRenderSample WorldClient::sample_entity(Entity const& entity,
                                                           PresentationContext presentation) const {
    if (auto entry = m_entityPresentation.find_ref(entity.entityId())) {
        auto const& state = entry->get();
        if (state.continuous && state.instance.lock().get() == &entity &&
            state.epoch == entity.presentation_epoch())
            return {presentation,
                    m_geometry.diff(state.position.sample(m_geometry, presentation.interpolation()),
                                    entity.position())};
    }
    // A replacement, teleport, or explicit reset has no previous display pose.
    return {presentation.current(), {}};
}

void WorldClient::resetPresentation() {
    m_entityPresentation.clear();
    m_parallax_wind_time.reset_presentation();
    if (m_particles)
        m_particles->reset_presentation();
    if (m_sky)
        m_sky->reset_presentation();
}

std::expected<void, StarException>
WorldClient::render(WorldRenderData& render_data, unsigned buffer_tiles,
                    std::optional<std::reference_wrapper<TileDrawer>> tile_drawer,
                    PresentationContext presentation) {
    if (m_headless) {
        return {};
    }
    if (m_lightingThreadStarted && m_lightingThread.is_finished()) {
        auto completed = m_lightingThread.finish();
        m_lightingThread = {};
        m_lightingThreadStarted = false;
        if (!completed) {
            return std::unexpected(std::move(completed.error()));
        }
    }
    if (!m_lightingThreadStarted && m_asyncLighting) {
        m_lightingStopSource = std::stop_source{};
        auto result45 =
            Thread::invoke("WorldClient::lightingMain", std::mem_fn(&WorldClient::lightingMain),
                           std::ref(*this), m_lightingStopSource.get_token());
        if (!result45)
            return std::unexpected(std::move(result45.error()));
        m_lightingThread = (std::move(*result45));
        m_lightingThreadStarted = true;
    }

    render_data.prepare_frame();
    float const interpolation = presentation.interpolation();
    if (!inWorld()) {
        render_data.parallax_layers.clear();
        render_data.entity_drawables.clear();
        render_data.particles.clear();
        return {};
    }

    // If we're dimming the world, then that takes priority
    float dim_ratio = m_world_dim_timer.remaining_fraction();

    // Spends 80% of the time at pitch black with 10% ramp up and down

    m_worldDimColor = {};
    // always reset this to prevent persistent dimming from other sources
    if (dim_ratio) {
        if (dim_ratio <= 0.1f) {
            m_worldDimLevel = dim_ratio / 0.1f;
        } else if (dim_ratio >= 0.9f) {
            m_worldDimLevel = (1 - dim_ratio) / (1 - 0.9f);
        } else {
            m_worldDimLevel = 1.0f;
        }
    }

    m_preview_tiles.clear();

    render_data.geometry = m_geometry;
    m_particles->sample_particles(interpolation, render_data.particles);

    RectI window = m_clientState->window();
    RectI tileRange = window.padded(buffer_tiles);
    render_data.tile_min_position = tileRange.min();

    if (!m_fullBright) {
        ClientRenderCallback lighting_callback(tile_drawer, presentation, m_presentationTimestep);
        lighting_callback.light_sources = std::move(m_gather_lights);
        lighting_callback.light_sources.clear();
        auto lights = m_entityMap->for_all_entities(
            [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                if (m_startupHiddenEntities.contains(entity->entityId()))
                    return {};
                auto sample = sample_entity(*entity, presentation);
                lighting_callback.position_offset = sample.offset;
                lighting_callback.sample_context = sample.context;
                return entity->render_light_sources(lighting_callback);
            });
        if (!lights)
            return std::unexpected(std::move(lights.error()));
        // Particle lights are spread lights in sampled order, after all entity lights.
        for (auto const& particle : render_data.particles)
            if (particle.light != Color::PALETTE_CLEAR)
                lighting_callback.light_sources.push_back(
                    {.position = particle.position, .color = particle.light.to_rgb_f()});
        // Pad by one tile so lights spread correctly across the frame's edges.
        auto light_range = window.padded(1);
        {
            std::lock_guard prep_lock(m_light_map_prep_mutex);
            m_gather_lights =
                std::exchange(m_pending_lights, std::move(lighting_callback.light_sources));
            m_pending_light_range = light_range;
            m_pending_light_ready = true;
        }

        if (m_asyncLighting) {
            m_lightingCond.notify_one();
        } else {
            std::lock_guard lighting_locker(m_lightingMutex);
            auto result48 = calculate_lighting();
            if (!result48)
                return std::unexpected(std::move(result48.error()));
        }
    }

    auto result49 = this->root().assets();
    if (!result49)
        return std::unexpected(std::move(result49.error()));
    auto result50 = (std::move(*result49))->json("/highlights.config:interactivePulseAmount");
    if (!result50)
        return std::unexpected(std::move(result50.error()));
    auto result51 = (std::move(*result50)).to_float();
    if (!result51)
        return std::unexpected(std::move(result51.error()));
    float pulse_amount = (std::move(*result51));
    auto result52 = this->root().assets();
    if (!result52)
        return std::unexpected(std::move(result52.error()));
    auto result53 = (std::move(*result52))->json("/highlights.config:interactivePulseRate");
    if (!result53)
        return std::unexpected(std::move(result53.error()));
    auto result54 = (std::move(*result53)).to_float();
    if (!result54)
        return std::unexpected(std::move(result54.error()));
    float pulse_rate = (std::move(*result54));
    float pulse_level =
        1 - pulse_amount * 0.5 *
                (std::sin(2 * std::numbers::pi * pulse_rate *
                          std::chrono::time_point_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() + std::chrono::microseconds(500))
                              .time_since_epoch()
                              .count() /
                          1000.0) +
                 1);

    bool inspecting = m_mainPlayer->inspecting();

    EntityId player_aim_interactive = null_entity_id;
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
                auto result62 = m_mainPlayer->best_interaction_entity(false);
                if (!result62)
                    return std::unexpected(std::move(result62.error()));
                if (auto entity = (std::move(*result62))) {
                    player_aim_interactive = entity->entityId();
                }
            }
        }
    }

    auto directives = directive_parameters();
    std::shared_ptr<ImageMetadataDatabase const> image_metadata;
    std::size_t drawable_index = 0;
    auto result72 = m_entityMap->for_all_entities(
        [&, &self = *this](
            std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            if (self.m_startupHiddenEntities.contains(entity->entityId())) {
                return {};
            }

            if (drawable_index == render_data.entity_drawables.size())
                render_data.entity_drawables.push_back({});
            auto& ed = render_data.entity_drawables[drawable_index++];
            auto sample = self.sample_entity(*entity, presentation);
            ClientRenderCallback render_callback(tile_drawer, sample.context,
                                                 self.m_presentationTimestep, sample.offset);
            render_callback.drawable_target = ed.layers;

            auto rendered = entity->render(render_callback);
            if (!rendered) {
                auto const& e = rendered.error();
                if (entity->isMaster()) {
                    return std::unexpected(std::move(rendered.error()));
                } else {
                    // this is THEIR problem!!
                    auto issue = Star::print_exception(e, true);
                    auto hash = hash_of(issue);
                    if (!self.m_entityExceptionsLogged.contains(hash)) {
                        self.m_entityExceptionsLogged.insert(hash);
                    } else {
                        issue = e.what();
                    }

                    if (!EntityTypeNames)
                        return std::unexpected(EntityTypeNames.error());
                    auto result63 = EntityTypeNames->get_right(entity->entity_type());
                    if (!result63)
                        return std::unexpected(std::move(result63.error()));
                    auto result64 =
                        self.root()
                            .logger()
                            .error("WorldClient: Exception caught in {}::render ({}): {}",
                                   result63->get(), entity->entityId(), issue);
                    if (!result64)
                        return std::unexpected(std::move(result64.error()));
                    auto tool_user = as<ToolUserEntity>(entity);
                    String image = "/rendering/sprites/error.png";
                    if (tool_user) {
                        auto result65 = enum_name<direction_names>(tool_user->facing_direction());
                        if (!result65)
                            return std::unexpected(std::move(result65.error()));
                        image = Star::format("/rendering/sprites/error_{}.png", *result65);
                    }
                    Color color =
                        Color::rgb_f(0.8f + static_cast<float>(std::sin(self.m_current_time *
                                                                        std::numbers::pi * 2.0)) *
                                                0.2f,
                                     0.0f, 0.0f);
                    auto result66 = self.root().image_metadata_database();
                    if (!result66)
                        return std::unexpected(std::move(result66.error()));
                    auto result67 =
                        Drawable::make_image(*(std::move(*result66)), image, 1.0f / tile_pixels,
                                             true, entity->position(), color);
                    if (!result67)
                        return std::unexpected(std::move(result67.error()));
                    auto drawable = (std::move(*result67));
                    drawable.fullbright = true;
                    auto result68 = render_callback.add_drawable(std::move(drawable),
                                                                 render_layer_middle_particle);
                    if (!result68)
                        return std::unexpected(std::move(result68.error()));
                }
            }

            if (auto selected = select_directive(directives, entity->entityId())) {
                for (auto& layer : ed.layers) {
                    for (auto& d : layer.second) {
                        if (d.is_image()) {
                            if (!image_metadata) {
                                auto metadata = self.root().image_metadata_database();
                                if (!metadata)
                                    return std::unexpected(std::move(metadata.error()));
                                image_metadata = std::move(*metadata);
                            }
                            auto result70 = d.image_part().add_directives(*image_metadata,
                                                                          selected->get(), true);
                            if (!result70)
                                return std::unexpected(std::move(result70.error()));
                        }
                    }
                }
            }

            if (self.m_interactiveHighlightMode ||
                (!inspecting && entity->entityId() == player_aim_interactive)) {
                if (auto interactive = as<InteractiveEntity>(entity)) {
                    if (interactive->is_interactive()) {
                        ed.highlight_effect.type = EntityHighlightEffectType::Interactive;
                        ed.highlight_effect.level = pulse_level;
                    }
                }
            } else if (inspecting) {
                if (auto inspectable = as<InspectableEntity>(entity)) {
                    auto result71 = self.m_mainPlayer->inspection_highlight(inspectable);
                    if (!result71)
                        return std::unexpected(std::move(result71.error()));
                    ed.highlight_effect = (std::move(*result71));
                    ed.highlight_effect.level *= self.m_inspectionFlickerMultiplier;
                }
            }

            self.m_preview_tiles.append_range(std::move(render_callback.preview_tiles));
            render_data.overhead_bars.append_range(std::move(render_callback.overhead_bars));
            return {};
        },
        [](std::shared_ptr<Entity> const& a, std::shared_ptr<Entity> const& b) {
            return a->entityId() < b->entityId();
        });
    if (!result72)
        return std::unexpected(std::move(result72.error()));
    render_data.entity_drawables.resize(drawable_index);

    auto result73 = this->root().workers();
    if (!result73)
        return std::unexpected(std::move(result73.error()));
    auto result74 =
        m_tileArray
            ->tile_each_to(result73->get(), render_data.tiles, tileRange,
                           [](RenderTile& render_tile, Vec2I const&,
                              ClientTile const& client_tile) -> std::expected<void, StarException> {
                               render_tile.foreground = client_tile.foreground;
                               render_tile.foregroundMod = client_tile.foregroundMod;

                               render_tile.background = client_tile.background;
                               render_tile.backgroundMod = client_tile.backgroundMod;

                               render_tile.foregroundHueShift = client_tile.foregroundHueShift;
                               render_tile.foregroundModHueShift =
                                   client_tile.foregroundModHueShift;
                               render_tile.foregroundColorVariant =
                                   client_tile.foregroundColorVariant;
                               render_tile.foregroundDamageType =
                                   client_tile.foregroundDamage.damage_type();
                               render_tile.foregroundDamageLevel = float_to_byte(
                                   client_tile.foregroundDamage.damage_effect_percentage());

                               render_tile.backgroundHueShift = client_tile.backgroundHueShift;
                               render_tile.backgroundModHueShift =
                                   client_tile.backgroundModHueShift;
                               render_tile.backgroundColorVariant =
                                   client_tile.backgroundColorVariant;
                               render_tile.backgroundDamageType =
                                   client_tile.backgroundDamage.damage_type();
                               render_tile.backgroundDamageLevel = float_to_byte(
                                   client_tile.backgroundDamage.damage_effect_percentage());

                               render_tile.liquidId = client_tile.liquid.liquid;
                               render_tile.liquidLevel = float_to_byte(client_tile.liquid.level);
                               return {};
                           });
    if (!result74)
        return std::unexpected(std::move(result74.error()));

    for (auto&& pair : m_predicted_tiles) {
        Vec2I tile_array_pos(m_geometry.pdiff(pair.first[0], render_data.tile_min_position[0]),
                             pair.first[1] - render_data.tile_min_position[1]);
        if (tile_array_pos[0] >= 0 &&
            tile_array_pos[0] < static_cast<int>(render_data.tiles.extent(0)) &&
            tile_array_pos[1] >= 0 &&
            tile_array_pos[1] < static_cast<int>(render_data.tiles.extent(1))) {
            RenderTile& render_tile = render_data.tiles(tile_array_pos[0], tile_array_pos[1]);
            auto& prediction = pair.second;
            if (prediction.liquid_remainder || prediction.liquid_delta) {
                auto liquid = prediction.effective_liquid(
                    {render_tile.liquidId, byte_to_float(render_tile.liquidLevel)});
                render_tile.liquidId = liquid.liquid;
                render_tile.liquidLevel = float_to_byte(liquid.level, true);
            }

            prediction.apply(render_tile);
        }
    }

    for (auto const& preview_tile : m_preview_tiles) {
        Vec2I tile_array_pos(m_geometry.pdiff(preview_tile.position[0],
                                              render_data.tile_min_position[0]),
                             preview_tile.position[1] - render_data.tile_min_position[1]);
        if (tile_array_pos[0] >= 0 &&
            tile_array_pos[0] < static_cast<int>(render_data.tiles.extent(0)) &&
            tile_array_pos[1] >= 0 &&
            tile_array_pos[1] < static_cast<int>(render_data.tiles.extent(1))) {
            RenderTile& render_tile = render_data.tiles(tile_array_pos[0], tile_array_pos[1]);

            auto material = preview_tile.mat_id;
            auto hue_shift = preview_tile.hue_shift;
            auto color_variant = preview_tile.color_variant;
            if (preview_tile.update_mat_id) {
                if (preview_tile.foreground) {
                    render_tile.foreground = material;
                    render_tile.foregroundHueShift = hue_shift;
                    render_tile.foregroundColorVariant = color_variant;
                } else {
                    render_tile.background = material;
                    render_tile.backgroundHueShift = hue_shift;
                    render_tile.backgroundColorVariant = color_variant;
                }
            }

            if (preview_tile.liq_id != empty_liquid_id) {
                render_tile.liquidId = preview_tile.liq_id;
                render_tile.liquidLevel = 255;
            }
        }
    }

    this->root().logMap().set("client_render_particle_count", render_data.particles.size());

    render_data.sky_render_data = m_sky->render_data(interpolation);

    auto biome_result = main_environment_biome();
    if (!biome_result)
        return std::unexpected(std::move(biome_result.error()));
    auto const& environment_biome = *biome_result;

    if (environment_biome)
        set_parallax(environment_biome->parallax);

    auto weather_domain = current_weather_domain();
    if (!weather_domain)
        return std::unexpected(std::move(weather_domain.error()));
    auto weather_asset =
        weather_domain->get() == m_weather_domain ? m_weather->weather_parallax() : std::nullopt;
    if (auto updated = update_weather_parallax(weather_asset, environment_biome); !updated)
        return std::unexpected(std::move(updated.error()));

    auto layers = render_data.parallax_layers.sample_sources(m_current_parallax, m_next_parallax,
                                                             m_weather_parallax.overlay);
    if (!layers.empty()) {
        float const remaining = m_parallax_fade_timer.remaining_fraction();
        float const current_alpha = std::min(1.0f, remaining * 2);
        float const next_alpha = std::min(1.0f, (1.0f - remaining) * 2);
        float const weather_intensity = m_weather->weather_intensity();
        bool const fading = !m_parallax_fade_timer.ready();
        float const wind_interpolation =
            render_data.sky_render_data.epoch_time == m_sky->epoch_time() ? 1.0f : interpolation;
        auto const wind_time_sample = m_parallax_wind_time.sample(wind_interpolation);
        std::shared_ptr<FunctionDatabase const> functions;
        for (auto& sample : layers) {
            auto const& layer = sample.layer.get();
            if (sample.source_index == 0)
                sample.alpha = fading ? current_alpha : layer.alpha;
            else if (sample.source_index == 1)
                sample.alpha = next_alpha;
            else
                sample.alpha = layer.alpha * weather_intensity;
            sample.parallax_offset = layer.parallax_offset;
            sample.speed = layer.speed;

            if (layer.follows_wind || layer.wind_speed_multiplier) {
                double wind_time;
                float horizontal_speed = layer.speed[0];
                if (layer.follows_wind) {
                    // Texture offsets move imagery in the opposite direction.
                    horizontal_speed = -std::abs(horizontal_speed);
                    wind_time = layer.wind_speed_multiplier
                                    ? wind_time_sample[2] * *layer.wind_speed_multiplier
                                    : wind_time_sample[0];
                } else {
                    wind_time = wind_time_sample[1] * *layer.wind_speed_multiplier;
                }

                sample.parallax_offset[0] += horizontal_speed * wind_time / m_sky->day_length();
                sample.speed[0] = 0.0f;
            }

            if (!layer.time_of_day_correlation.empty()) {
                if (!functions) {
                    auto database = this->root().function_database();
                    if (!database)
                        return std::unexpected(std::move(database.error()));
                    functions = std::move(*database);
                }
                auto correlation = functions->named_function(layer.time_of_day_correlation);
                if (!correlation)
                    return std::unexpected(std::move(correlation.error()));
                auto factor = (*correlation)->evaluate(m_sky->time_of_day() / m_sky->day_length());
                if (!factor)
                    return std::unexpected(std::move(factor.error()));
                sample.alpha *= std::clamp(static_cast<float>(*factor), 0.0f, 1.0f);
            }
        }
    }

    auto overlay_to_drawable =
        [&self = *this](
            WorldStructure::Overlay const& overlay) -> std::expected<Drawable, StarException> {
        auto result88 = self.root().image_metadata_database();
        if (!result88)
            return std::unexpected(std::move(result88.error()));
        auto result89 = Drawable::make_image(*(std::move(*result88)), overlay.image,
                                             1.0f / tile_pixels, false, overlay.min);
        if (!result89)
            return std::unexpected(std::move(result89.error()));
        Drawable drawable = (std::move(*result89));
        drawable.fullbright = overlay.fullbright;
        return drawable;
    };

    for (auto const& overlay : m_centralStructure.backgroundOverlays()) {
        auto drawable = overlay_to_drawable(overlay);
        if (!drawable) {
            return std::unexpected(std::move(drawable.error()));
        }
        render_data.background_overlays.push_back(std::move(*drawable));
    }
    for (auto const& overlay : m_centralStructure.foregroundOverlays()) {
        auto drawable = overlay_to_drawable(overlay);
        if (!drawable) {
            return std::unexpected(std::move(drawable.error()));
        }
        render_data.foreground_overlays.push_back(std::move(*drawable));
    }

    render_data.is_fullbright = m_fullBright;
    render_data.dim_level = m_worldDimLevel;
    render_data.dim_color = m_worldDimColor;
    return {};
}

List<std::shared_ptr<AudioInstance>> WorldClient::pullPendingAudio() {
    return std::exchange(m_samples, {});
}

List<std::shared_ptr<AudioInstance>> WorldClient::pull_pending_music() {
    return std::exchange(m_music, {});
}

void WorldClient::dimWorld() {
    m_world_dim_timer.reset();
}

bool WorldClient::interactiveHighlightMode() const {
    return m_interactiveHighlightMode;
}

void WorldClient::setInteractiveHighlightMode(bool enabled) {
    m_interactiveHighlightMode = enabled;
}

void WorldClient::set_parallax(std::shared_ptr<Parallax> const& new_parallax) {
    if (!new_parallax)
        return;
    if (!m_current_parallax) {
        m_current_parallax = new_parallax;
    } else if (m_parallax_fade_timer.ready() && new_parallax != m_current_parallax) {
        m_next_parallax = new_parallax;
        m_parallax_fade_timer.reset();
    } else if (m_next_parallax && new_parallax == m_current_parallax) {
        m_current_parallax.swap(m_next_parallax);
        m_parallax_fade_timer.invert();
    }
}

std::expected<void, StarException>
WorldClient::update_weather_parallax(std::optional<std::reference_wrapper<String const>> asset,
                                     std::shared_ptr<Biome const> const& biome) {
    auto const& cached = m_weather_parallax;
    if (biome == cached.biome &&
        (asset ? cached.asset && asset->get() == *cached.asset : !cached.asset))
        return {};

    WeatherParallax pending{.asset = {}, .biome = biome, .overlay = {}};
    if (asset) {
        auto const& path = asset->get();
        auto assets = this->root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto exists = (*assets)->asset_exists(path);
        if (!exists)
            return std::unexpected(std::move(exists.error()));

        if (*exists) {
            auto create_overlay = [&]() -> std::expected<std::shared_ptr<Parallax>, StarException> {
                if (biome && biome->parallax)
                    return biome->parallax->create_overlay(path);

                std::optional<TreeVariant> tree_variant;
                if (biome) {
                    if (auto tree = biome->surface_placeables.first_tree())
                        tree_variant.emplace(tree->get());
                }
                return Parallax::create(this->root(), path, m_worldTemplate->worldSeed(),
                                        m_worldTemplate->surfaceLevel(),
                                        biome ? biome->hue_shift : 0.0f, std::move(tree_variant));
            };
            auto overlay = create_overlay();
            if (!overlay)
                return std::unexpected(std::move(overlay.error()));
            auto faded = (*overlay)->fade_to_sky_color(m_sky->main_sky_color());
            if (!faded)
                return std::unexpected(std::move(faded.error()));
            pending.overlay = std::move(*overlay);
        }
        pending.asset.emplace(path);
    }
    m_weather_parallax = std::move(pending);
    return {};
}

void WorldClient::overrideGravity(float gravity) {
    m_overrideGravity = gravity;
}

void WorldClient::resetGravity() {
    m_overrideGravity = {};
}

bool WorldClient::fullBright() const {
    return m_fullBright;
}

void WorldClient::setFullBright(bool fullBright) {
    m_fullBright = fullBright;
}

bool WorldClient::asyncLighting() const {
    return m_asyncLighting;
}

void WorldClient::setAsyncLighting(bool asyncLighting) {
    m_asyncLighting = asyncLighting;
}

bool WorldClient::collisionDebug() const {
    return m_collisionDebug;
}

void WorldClient::setCollisionDebug(bool collisionDebug) {
    m_collisionDebug = collisionDebug;
}

std::expected<void, StarException>
WorldClient::handleIncomingPackets(List<std::shared_ptr<Packet>> const& packets) {
    auto& root = this->root();
    auto result90 = root.material_database();
    if (!result90)
        return std::unexpected(std::move(result90.error()));
    auto material_database = (std::move(*result90));
    auto result91 = root.itemDatabase();
    if (!result91)
        return std::unexpected(std::move(result91.error()));
    auto itemDatabase = (std::move(*result91));
    std::shared_ptr<EntityFactory const> entity_factory;

    for (auto const& packet : packets) {
        if (!inWorld() && !is<WorldStartPacket>(packet)) {
            auto type_name = packet_type_name(packet->type());
            if (!type_name)
                return std::unexpected(std::move(type_name.error()));
            auto result94 =
                this->root()
                    .logger()
                    .error("WorldClient received packet type {} while not in world", *type_name);
            if (!result94)
                return std::unexpected(std::move(result94.error()));
        }

        if (auto worldStartPacket = as<WorldStartPacket>(packet)) {
            auto result95 = initWorld(*worldStartPacket);
            if (!result95)
                return std::unexpected(std::move(result95.error()));
        } else if (auto worldStopPacket = as<WorldStopPacket>(packet)) {
            auto result96 =
                this->root().logger().info("Client received world stop packet, leaving: {}",
                                           worldStopPacket->reason);
            if (!result96)
                return std::unexpected(std::move(result96.error()));
            auto result97 = clearWorld();
            if (!result97)
                return std::unexpected(std::move(result97.error()));
        } else if (auto entity_create = as<EntityCreatePacket>(packet)) {
            if (!entity_factory) {
                auto loaded = root.entity_factory();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                entity_factory = std::move(*loaded);
            }

            auto const rules = m_clientState->netCompatibilityRules();
            auto loaded = entity_factory->net_load_entity(entity_create->entity_type,
                                                          entity_create->store_data, rules);
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            auto entity = std::move(*loaded);
            if (auto state = entity->read_net_state(entity_create->first_net_state, 0.0f, rules);
                !state)
                return std::unexpected(std::move(state.error()));

            // The previous replica survives malformed create data. Free its identity
            // before initializing or registering the successfully decoded replacement.
            auto const entity_id = entity_create->entity_id;
            if (m_entityMap->entity(entity_id)) {
                auto logged = root.logger().error("WorldClient received entity create packet with "
                                                  "duplicate entity id {}, deleting old entity.",
                                                  entity_id);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                if (auto removed = removeEntity(entity_id, false); !removed)
                    return std::unexpected(std::move(removed.error()));
            }

            if (auto initialized = entity->init(*this, entity_id, EntityMode::Slave); !initialized)
                return std::unexpected(std::move(initialized.error()));
            if (auto added = m_entityMap->add_entity(entity); !added) {
                auto cleared = entity->uninit();
                if (!cleared)
                    return std::unexpected(added.error().with_context(
                        Star::format("Error uninitializing rejected entity: {}",
                                     cleared.error().what())));
                return std::unexpected(std::move(added.error()));
            }

            if (m_interpolation_tracker.interpolation_enabled()) {
                auto result104 =
                    entity->enable_interpolation(m_interpolation_tracker.extrapolation_hint());
                if (!result104)
                    return std::unexpected(std::move(result104.error()));

                // Reveal the same replica whose interpolation delay started here.
                m_startupHiddenEntities.add(entity_id);
                if (auto projectile = as<Projectile>(entity))
                    projectile->set_startup_hidden(true);
                timer(m_interpolation_tracker.interpolation_lead_time(),
                      [&self = *this, id = entity_id,
                       weak = std::weak_ptr(entity)](World&) -> std::expected<void, StarException> {
                          auto spawning = weak.lock();
                          if (!spawning || self.entity(id) != spawning)
                              return {};
                          self.m_startupHiddenEntities.remove(id);
                          if (auto projectile = as<Projectile>(spawning))
                              projectile->set_startup_hidden(false);
                          return {};
                      });
            }
        } else if (auto entity_update_set = as<EntityUpdateSetPacket>(packet)) {
            auto const interpolation_lead_time = m_interpolation_tracker.interpolation_lead_time();
            auto const rules = m_clientState->netCompatibilityRules();
            auto const& deltas = entity_update_set->deltas;
            ByteArray const empty_delta;
            auto applied = m_entityMap->for_all_entities(
                [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                    auto const entity_id = entity->entityId();
                    if (connection_for_entity(entity_id) != entity_update_set->for_connection)
                        return {};
                    if constexpr (Star::DEBUG_ENABLED)
                        Star::star_assert_failed((entity->isSlave()));
                    auto const delta = deltas.find_ref(entity_id);
                    return entity->read_net_state(delta ? delta->get() : empty_delta,
                                                  interpolation_lead_time, rules);
                });
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        } else if (auto entityDestroy = as<EntityDestroyPacket>(packet)) {
            if (auto entity = m_entityMap->entity(entityDestroy->entity_id)) {
                auto result107 =
                    entity->read_net_state(entityDestroy->final_net_state,
                                           m_interpolation_tracker.interpolation_lead_time(),
                                           m_clientState->netCompatibilityRules());
                if (!result107)
                    return std::unexpected(std::move(result107.error()));

                // Before destroying the entity, we should make sure that the entity is
                // using the absolute latest data, so we disable interpolation.

                if (m_interpolation_tracker.interpolation_enabled() && entityDestroy->death) {
                    // Delay death packets by the interpolation step to give time for
                    // interpolation to catch up.
                    timer(m_interpolation_tracker.interpolation_lead_time(),
                          [&self = *this, entity, entity_id = entityDestroy->entity_id](
                              World&) -> std::expected<void, StarException> {
                              if (entity->entity_type() == EntityType::Projectile &&
                                  (!self.m_entityMap ||
                                   self.m_entityMap->entity(entity_id) != entity))
                                  return {};
                              auto result108 = entity->disable_interpolation();
                              if (!result108)
                                  return std::unexpected(std::move(result108.error()));
                              auto result109 = self.removeEntity(entity_id, true);
                              if (!result109)
                                  return std::unexpected(std::move(result109.error()));
                              return {};
                          });
                } else {
                    auto result110 = entity->disable_interpolation();
                    if (!result110)
                        return std::unexpected(std::move(result110.error()));
                    auto result111 = removeEntity(entityDestroy->entity_id, entityDestroy->death);
                    if (!result111)
                        return std::unexpected(std::move(result111.error()));
                }
            }
        } else if (auto structurePacket = as<CentralStructureUpdatePacket>(packet)) {
            auto result112 = WorldStructure::create(structurePacket->structure_data);
            if (!result112)
                return std::unexpected(std::move(result112.error()));
            m_centralStructure = (std::move(*result112));
        } else if (auto tileArrayUpdate = as<TileArrayUpdatePacket>(packet)) {
            RectI tileRegion =
                RectI::with_size(tileArrayUpdate->min, Vec2I(tileArrayUpdate->array.extents()));

            // NOTE: We're creating client side sectors on tileArrayUpdate here, and
            // at no other time, and this is sort of a big assumption that
            // tileArrayUpdate happens for all valid client side sectors first before
            // any other tile updates.
            {
                auto result113 = m_tileArray->valid_sectors_for(tileRegion);
                if (!result113)
                    return std::unexpected(std::move(result113.error()));
                for (auto const& sector : (std::move(*result113))) {
                    m_tileArray->load_default_sector(sector);
                    WorldImpl::invalidate_collision_cache(*m_tileArray,
                                                          m_tileArray->sector_region(sector));
                }
            }

            for (int x = tileRegion.x_min(); x < tileRegion.x_max(); ++x) {
                for (int y = tileRegion.y_min(); y < tileRegion.y_max(); ++y) {
                    auto result114 = read_net_tile({x, y},
                                                   tileArrayUpdate->array(x - tileRegion.x_min(),
                                                                          y - tileRegion.y_min()),
                                                   false);
                    if (!result114)
                        return std::unexpected(std::move(result114.error()));
                }
            }
        } else if (auto tileUpdate = as<TileUpdatePacket>(packet)) {
            auto result115 = read_net_tile(tileUpdate->position, tileUpdate->tile);
            if (!result115)
                return std::unexpected(std::move(result115.error()));
        } else if (auto tileDamageUpdate = as<TileDamageUpdatePacket>(packet)) {
            if (auto tile = m_tileArray->modify_tile(tileDamageUpdate->position)) {
                if (tileDamageUpdate->layer == TileLayer::Foreground) {
                    tile->get().foregroundDamage = tileDamageUpdate->tile_damage;
                } else {
                    tile->get().backgroundDamage = tileDamageUpdate->tile_damage;
                }

                m_damagedBlocks.add(tileDamageUpdate->position);
            }
        } else if (auto tileModificationFailure = as<TileModificationFailurePacket>(packet)) {
            // The corresponding request owns the refund even if the local player
            // is dead or another character is due to take control.
            for (auto& modification : tileModificationFailure->modifications) {
                auto request = m_pending_tile_edits.try_extract_value(
                    tile_edit_key(modification.first, modification.second));
                auto prediction = m_predicted_tiles.find(m_geometry.xwrap(modification.first));
                if (prediction != m_predicted_tiles.end()) {
                    auto& p = prediction->second;
                    if (std::holds_alternative<PlaceMaterial>(modification.second)) {
                        auto const& placeMaterial = std::get<PlaceMaterial>(modification.second);
                        if (placeMaterial.layer == TileLayer::Foreground) {
                            p.foreground.reset();
                            p.foregroundHueShift.reset();
                            if (p.collision) {
                                invalidate_prediction_change(prediction->first, p.collision, {});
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
                        if (placeColor.layer == TileLayer::Foreground) {
                            p.foregroundColorVariant.reset();
                        } else {
                            p.backgroundColorVariant.reset();
                        }
                    } else if (std::holds_alternative<PlaceLiquid>(modification.second)) {
                        p.liquid_delta.reset();
                    }

                    if (!p) {
                        m_predicted_tiles.erase(prediction);
                    }
                }

                if (request && (*request)->owner) {
                    auto const& batch = **request;
                    auto refund = batch.refund;
                    if (!refund) {
                        if (auto material = std::get_if<PlaceMaterial>(&modification.second)) {
                            auto drop = material_database->material_item_drop(material->material);
                            if (!drop)
                                return std::unexpected(std::move(drop.error()));
                            refund = std::move(*drop);
                        } else if (auto mod = std::get_if<PlaceMod>(&modification.second)) {
                            auto drop = material_database->mod_item_drop(mod->mod);
                            if (!drop)
                                return std::unexpected(std::move(drop.error()));
                            refund = std::move(*drop);
                        }
                    }
                    if (refund) {
                        auto item = itemDatabase->item(refund);
                        if (!item)
                            return std::unexpected(std::move(item.error()));
                        if (auto given = give_player_item(*batch.owner, std::move(*item), true);
                            !given)
                            return given;
                    }
                }
            }
        } else if (auto liquid_update = as<TileLiquidUpdatePacket>(packet)) {
            auto prediction = m_predicted_tiles.find(m_geometry.xwrap(liquid_update->position));
            if (prediction != m_predicted_tiles.end()) {
                prediction->second.liquid_remainder.reset();
                prediction->second.liquid_delta.reset();
                if (!prediction->second)
                    m_predicted_tiles.erase(prediction);
            }
            if (auto tile = m_tileArray->modify_tile(liquid_update->position)) {
                tile->get().liquid = liquid_update->liquid_update.liquid_level();
            }
        } else if (auto giveItem = as<GiveItemPacket>(packet)) {
            if (m_headless) {
                // TODO: call something on world script
            } else {
                auto result122 = itemDatabase->item(giveItem->item);
                if (!result122)
                    return std::unexpected(std::move(result122.error()));
                auto result123 = give_player_item(*m_mainPlayer, std::move(*result122));
                if (!result123)
                    return std::unexpected(std::move(result123.error()));
            }
        } else if (auto step_update = as<StepUpdatePacket>(packet)) {
            m_interpolation_tracker.receive_time_update(step_update->remote_time);
        } else if (auto environmentUpdatePacket = as<EnvironmentUpdatePacket>(packet)) {
            auto result124 = m_sky->read_update(environmentUpdatePacket->sky_delta,
                                                m_clientState->netCompatibilityRules());
            if (!result124)
                return std::unexpected(std::move(result124.error()));
            auto domain = current_weather_domain();
            if (!domain)
                return std::unexpected(std::move(domain.error()));
            if (auto const& weather_domain = domain->get(); weather_domain != m_weather_domain) {
                if (auto cleared = m_weather->clear(); !cleared)
                    return std::unexpected(std::move(cleared.error()));
                m_weather_domain = weather_domain;
            }
            auto result127 = m_weather->readUpdate(environmentUpdatePacket->weather_delta,
                                                   m_clientState->netCompatibilityRules());
            if (!result127)
                return std::unexpected(std::move(result127.error()));
        } else if (auto hit = as<HitRequestPacket>(packet)) {
            auto result128 = m_damageManager->push_remote_hit_request(hit->remote_hit_request);
            if (!result128)
                return std::unexpected(std::move(result128.error()));
        } else if (auto damage = as<DamageRequestPacket>(packet)) {
            auto result129 =
                m_damageManager->push_remote_damage_request(damage->remote_damage_request);
            if (!result129)
                return std::unexpected(std::move(result129.error()));
        } else if (auto damage = as<DamageNotificationPacket>(packet)) {
            std::string_view view =
                damage->remote_damage_notification.damage_notification.target_material_kind.utf8();
            constexpr auto full_size = secret_broadcast_prefix.size() + curve25519::SIGNATURE_SIZE;
            constexpr auto legacy_full_size =
                legacy_voice_prefix.size() + curve25519::SIGNATURE_SIZE;

            if (view.size() >= full_size && view.starts_with(secret_broadcast_prefix)) {
                if (auto player = m_entityMap->get<Player>(
                        damage->remote_damage_notification.source_entity_id)) {
                    auto public_key = player->get_secret_property_view(secret_broadcast_public_key);
                    auto signature =
                        view.substr(secret_broadcast_prefix.size(), curve25519::SIGNATURE_SIZE);
                    auto raw_broadcast = view.substr(full_size);
                    if (verify_broadcast_signature(player, false,
                                                   public_key
                                                       ? std::span<char const>(public_key->utf8())
                                                       : std::span<char const>{},
                                                   std::span<char const>(signature),
                                                   std::span<char const>(raw_broadcast))) {
                        auto handled = handleSecretBroadcast(player, raw_broadcast);
                        if (!handled)
                            return std::unexpected(std::move(handled.error()));
                    }
                }
            } else if (view.size() > legacy_full_size && view.starts_with(legacy_voice_prefix)) {
                // Preserve StarExtensions' signed voice framing on vanilla servers.
                if (auto player = m_entityMap->get<Player>(
                        damage->remote_damage_notification.source_entity_id)) {
                    auto public_key =
                        player->effects_animator()->global_tag(legacy_voice_public_key);
                    auto signature =
                        view.substr(legacy_voice_prefix.size(), curve25519::SIGNATURE_SIZE);
                    auto raw = view.substr(legacy_full_size);
                    if (verify_broadcast_signature(player, true,
                                                   public_key ? std::span<char const>(
                                                                    public_key->get().utf8())
                                                              : std::span<char const>{},
                                                   std::span<char const>(signature),
                                                   std::span<char const>(raw)) &&
                        m_broadcastCallback) {
                        auto broadcast_data = std::string("Voice\0", sizeof("Voice\0") - 1);
                        broadcast_data.append(raw);
                        auto handled = m_broadcastCallback(player, broadcast_data);
                        if (!handled)
                            return std::unexpected(std::move(handled.error()));
                    }
                }
            } else {
                auto result132 = m_damageManager->push_remote_damage_notification(
                    damage->remote_damage_notification);
                if (!result132)
                    return std::unexpected(std::move(result132.error()));
            }
        } else if (auto incoming = packet ? as_ref<EntityMessagePacket>(std::as_const(*packet))
                                          : std::nullopt) {
            auto const& request = incoming->get();
            auto entity = std::holds_alternative<EntityId>(request.entity_id)
                              ? m_entityMap->entity(std::get<EntityId>(request.entity_id))
                              : m_entityMap->unique_entity(std::get<String>(request.entity_id));

            if (!entity) {
                m_outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(
                                                                      String("Unknown entity")),
                                                                  request.uuid));
            } else if (!entity->isMaster()) {
                auto logged = root.logger().error(
                    "Server has sent a scripted entity response for a slave entity");
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                m_outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(String(
                                                                      "Entity delivery error")),
                                                                  request.uuid));
            } else {
                std::weak_ptr const request_world = m_entityMap;
                auto received =
                    entity->receive_message(request.from_connection, request.message, request.args);
                if (!received)
                    return std::unexpected(std::move(received.error()));
                // A handler can reenter and change worlds. Never answer an old world's request in the new one.
                if (request_world.owner_before(m_entityMap) ||
                    m_entityMap.owner_before(request_world))
                    continue;
                if (!*received) {
                    m_outgoingPackets.push_back(
                        std::make_shared<
                            EntityMessageResponsePacket>(std::unexpected(String(
                                                             "Message not handled by entity")),
                                                         request.uuid));
                } else if (auto result = std::get_if<Json>(&**received)) {
                    m_outgoingPackets.push_back(
                        std::make_shared<EntityMessageResponsePacket>(std::move(*result),
                                                                      request.uuid));
                } else {
                    m_entity_message_promises.insert_or_assign(request.uuid,
                                                               std::get<RpcPromise<Json>>(
                                                                   std::move(**received)));
                }
            }
        } else if (auto incoming = packet
                                       ? as_ref<EntityMessageResponsePacket>(std::as_const(*packet))
                                       : std::nullopt) {
            auto const& reply = incoming->get();
            if (auto response = m_entityMessageResponses.try_extract_value(reply.uuid)) {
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
            for (auto&& pair : updateWorldProperties->updated_properties) {
                if (pair.second.is_null()) {
                    m_worldProperties.erase(pair.first);
                } else {
                    m_worldProperties[pair.first] = pair.second;
                }
            }
        } else if (auto updateTileProtection = as<UpdateTileProtectionPacket>(packet)) {
            setTileProtection(updateTileProtection->dungeon_id, updateTileProtection->is_protected);
        } else if (auto setDungeonGravity = as<SetDungeonGravityPacket>(packet)) {
            if (setDungeonGravity->gravity) {
                m_dungeonIdGravity[setDungeonGravity->dungeon_id] = *setDungeonGravity->gravity;
            } else {
                m_dungeonIdGravity.remove(setDungeonGravity->dungeon_id);
            }
        } else if (auto setDungeonBreathable = as<SetDungeonBreathablePacket>(packet)) {
            if (setDungeonBreathable->breathable.has_value()) {
                m_dungeonIdBreathable[setDungeonBreathable->dungeon_id] =
                    *setDungeonBreathable->breathable;
            } else {
                m_dungeonIdBreathable.remove(setDungeonBreathable->dungeon_id);
            }
        } else if (auto incoming = as<EntityInteractPacket>(packet)) {
            auto promise = interact(incoming->interact_request);
            if (!promise)
                return std::unexpected(std::move(promise.error()));
            auto result = promise->result();
            if (!result)
                return std::unexpected(std::move(result.error()));
            m_outgoingPackets.push_back(
                std::make_shared<EntityInteractResultPacket>(std::move(*result).value_or(
                                                                 InteractAction{}),
                                                             incoming->request_id,
                                                             incoming->interact_request.source_id));
        } else if (auto incoming = as<EntityInteractResultPacket>(packet)) {
            if (auto response =
                    m_entity_interaction_responses.try_extract_value(incoming->request_id)) {
                auto delivered = incoming->action ? response->fulfill(incoming->action)
                                                  : response->fail("no interaction result");
                if (!delivered)
                    return std::unexpected(std::move(delivered.error()));
            }
        } else if (auto setPlayerStart = as<SetPlayerStartPacket>(packet)) {
            m_playerStart = setPlayerStart->player_start;
            m_respawnInWorld = setPlayerStart->respawn_in_world;
        } else if (auto findUniqueEntityResponse = as<FindUniqueEntityResponsePacket>(packet)) {
            for (auto& promise : std::exchange(m_findUniqueEntityResponses[findUniqueEntityResponse
                                                                               ->unique_entity_id],
                                               {})) {
                if (findUniqueEntityResponse->entity_position) {
                    auto result145 = promise.fulfill(*findUniqueEntityResponse->entity_position);
                    if (!result145)
                        return std::unexpected(std::move(result145.error()));
                } else {
                    auto result146 = promise.fail("Unknown entity");
                    if (!result146)
                        return std::unexpected(std::move(result146.error()));
                }
            }
        } else if (auto worldLayoutUpdate = as<WorldLayoutUpdatePacket>(packet)) {
            auto result147 = WorldLayout::create(this->root(), worldLayoutUpdate->layout_data);
            if (!result147)
                return std::unexpected(std::move(result147.error()));
            m_worldTemplate->setWorldLayout((std::move(*result147)));
        } else if (auto worldParametersUpdate = as<WorldParametersUpdatePacket>(packet)) {
            auto result148 =
                net_load_visitable_world_parameters(worldParametersUpdate->parameters_data);
            if (!result148)
                return std::unexpected(std::move(result148.error()));
            auto result149 = m_worldTemplate->set_world_parameters(std::move(*result148));
            if (!result149)
                return std::unexpected(std::move(result149.error()));
        } else if (auto pongPacket = as<PongPacket>(packet)) {
            receive_pong(pongPacket->time);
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

List<std::shared_ptr<Packet>> WorldClient::getOutgoingPackets() {
    return std::move(m_outgoingPackets);
}

MessageResponseResult WorldClient::receive_message(ConnectionId from_connection,
                                                   String const& message, JsonArray const& args) {
    m_expiry_timer.reset();
    if (!inWorld()) {
        // script contexts aren't active to handle this message
        return {};
    }
    for (auto const& entry : m_scriptContexts) {
        auto response = recover_lua_script_error(
            entry.second->handle_message(message, from_connection == server_connection_id, args));
        if (!response || *response)
            return response;
    }
    return std::nullopt;
}

std::shared_ptr<WorldClient::ScriptComponent>
WorldClient::scriptContext(String const& contextName) {
    if (auto context = m_scriptContexts.find_ref(contextName))
        return context->get();
    else
        return nullptr;
}

std::expected<void, StarException> WorldClient::update(float dt) {
    m_expiry_timer.tick(dt);
    if (!inWorld()) {
        return {};
    }
    if (!m_headless) {
        if (auto revived = revive_secondary_players(); !revived)
            return revived;
    }
    m_presentationTimestep = dt;
    m_world_dim_timer.tick(dt);
    m_parallax_fade_timer.tick(dt);
    if (m_parallax_fade_timer.ready() && m_next_parallax)
        m_current_parallax = std::move(m_next_parallax);
    auto beginPresentation = m_entityMap->for_all_entities(
        [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            auto& state = m_entityPresentation[entity->entityId()];
            if (state.instance.lock() != entity || state.epoch != entity->presentation_epoch()) {
                state.instance = entity;
                state.epoch = entity->presentation_epoch();
                state.position.reset(entity->position());
                state.continuous = false;
            } else {
                state.position.advance(entity->position());
                state.continuous = true;
            }
            return {};
        });
    if (!beginPresentation)
        return std::unexpected(std::move(beginPresentation.error()));

    auto result153 = this->root().assets();
    if (!result153)
        return std::unexpected(std::move(result153.error()));
    auto assets = (std::move(*result153));

    auto expireTime = std::min(std::chrono::duration<float, std::milli>(static_cast<float>(
                                   (m_latency + std::chrono::milliseconds(800)).count())),
                               std::chrono::duration<float, std::milli>(2000.f));
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    Star::erase_if(m_predicted_tiles, [&, &self = *this](auto&& pair) {
        float expiry =
            std::chrono::duration<float, std::milli>(float((now - pair.second.time).count())) /
            expireTime;
        auto center = Vec2F(pair.first) + Vec2F::filled(0.5f);
        auto size = Vec2F::filled(0.875f - expiry * 0.875f);
        auto poly = PolyF(RectF::with_center(center, size));
        self.root()
            .spatialLogger()
            .log_poly("world", poly, Color::PALETTE_CYAN.mix(Color::PALETTE_RED, expiry).to_rgba());
        if (expiry >= 1.0f) {
            self.invalidate_prediction_change(pair.first, pair.second.collision, {});
            return true;
        } else {
            return false;
        }
    });

    if (!m_headless) {
        // Compare actual tags, not a published-once flag: scripts may replace or
        // remove either tag, and the main player may be rebound on world entry.
        auto public_key = m_mainPlayer->get_secret_property_view(secret_broadcast_public_key);
        if (!public_key || public_key->utf8() != m_broadcast_public_key.utf8()) {
            auto published = m_mainPlayer->set_secret_property(secret_broadcast_public_key,
                                                               m_broadcast_public_key);
            if (!published)
                return std::unexpected(std::move(published.error()));
        }
        auto legacy_key = m_mainPlayer->effects_animator()->global_tag(legacy_voice_public_key);
        if (!legacy_key || legacy_key->get() != m_broadcast_public_key)
            m_mainPlayer->effects_animator()->set_global_tag(legacy_voice_public_key,
                                                             m_broadcast_public_key);
    }

    ++m_currentStep;
    m_current_time += dt;
    m_interpolation_tracker.update(m_current_time);

    List<WorldAction> triggeredActions;
    m_timers.filter([&triggeredActions, dt](std::pair<float, WorldAction>& timer) {
        if ((timer.first -= dt) <= 0) {
            triggeredActions.push_back(timer.second);
            return false;
        }
        return true;
    });

    for (auto const& action : triggeredActions) {
        auto result155 = action(*this);
        if (!result155)
            return std::unexpected(std::move(result155.error()));
    }

    List<EntityId> toRemove;
    List<EntityId> clientPresenceEntities;
    auto result160 = m_entityMap->update_all_entities(
        [&, &self = *this](
            std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            auto updated = entity->update(dt, self.m_currentStep);
            if (!updated) {
                auto const& e = updated.error();
                if (entity->isMaster()) {
                    return std::unexpected(std::move(updated.error()));
                } else {
                    // this is THEIR problem!!
                    auto issue = Star::print_exception(e, true);
                    auto hash = hash_of(issue);
                    if (!self.m_entityExceptionsLogged.contains(hash)) {
                        self.m_entityExceptionsLogged.insert(hash);
                    } else {
                        issue = e.what();
                    }

                    if (!EntityTypeNames)
                        return std::unexpected(EntityTypeNames.error());
                    auto result156 = EntityTypeNames->get_right(entity->entity_type());
                    if (!result156)
                        return std::unexpected(std::move(result156.error()));
                    auto result157 =
                        self.root()
                            .logger()
                            .error("WorldClient: Exception caught in {}::update ({}): {}",
                                   result156->get(), entity->entityId(), issue);
                    if (!result157)
                        return std::unexpected(std::move(result157.error()));
                }
            }

            {
                auto result159 = entity->should_destroy();
                if (!result159)
                    return std::unexpected(std::move(result159.error()));
                if ((std::move(*result159)) && entity->entityMode() == EntityMode::Master) {
                    toRemove.push_back(entity->entityId());
                }
            }
            if (entity->isMaster() &&
                entity->client_entity_mode() == ClientEntityMode::ClientPresenceMaster) {
                clientPresenceEntities.push_back(entity->entityId());
            }
            return {};
        },
        [](std::shared_ptr<Entity> const& a, std::shared_ptr<Entity> const& b) {
            return a->entity_type() < b->entity_type();
        });
    if (!result160)
        return std::unexpected(std::move(result160.error()));
    if (m_headless) {
        if (m_entityMap->size() > 0) {
            m_expiry_timer.reset();
        } else if (m_expiry_timer.ready()) {
            // world has had no entities and isn't being used, destroy it
            requestDestroy();
        }
    }

    RectI particleRegion;
    if (!m_headless) {
        m_sky->set_altitude(m_clientState->windowCenter()[1]);
        auto clientWindow = m_clientState->window();
        auto result161 = m_clientConfig.get_int("particleRegionPadding");
        if (!result161)
            return std::unexpected(std::move(result161.error()));
        particleRegion = clientWindow.padded((std::move(*result161)));
        // Weather generation is layer-scoped, but the particle manager also owns
        // particles from entities, materials, and effects and must retain the full
        // client region.
        RectI weather_particle_region;
        if (!clientWindow.is_empty()) {
            auto layer =
                m_worldTemplate->weatherLayerAt(Vec2I::floor(m_clientState->windowCenter()));
            if (!layer)
                return std::unexpected(std::move(layer.error()));
            if (*layer && (*layer)->get().domain == m_weather_domain) {
                auto const& weather_layer = (*layer)->get();
                weather_particle_region =
                    RectI(particleRegion.x_min(),
                          std::max(particleRegion.y_min(), weather_layer.minHeight),
                          particleRegion.x_max(),
                          std::min(particleRegion.y_max(), weather_layer.maxHeight));
            }
        }
        m_weather->setVisibleRegion(weather_particle_region);
    }
    m_clientState->setClientPresenceEntities(std::move(clientPresenceEntities));

    for (auto&& pair : m_scriptContexts) {
        auto result163 = recover_lua_script_error(pair.second->update(pair.second->update_dt(dt)));
        if (!result163)
            return std::unexpected(std::move(result163.error()));
    }

    if (auto updated = m_damageManager->update(dt); !updated)
        return updated;
    if (auto presented = handle_damage_notifications(); !presented)
        return presented;

    if (!m_headless) {
        m_parallax_wind_time.begin_update(m_sky->epoch_time());
        m_sky->begin_update();
    }
    auto result166 = m_sky->update(dt);
    if (!result166)
        return std::unexpected(std::move(result166.error()));

    auto result167 = m_weather->update(dt);
    if (!result167)
        return std::unexpected(std::move(result167.error()));

    if (!m_headless) {
        auto flickerAmount = assets->json("/highlights.config:inspectionFlickerAmount");
        if (!flickerAmount)
            return std::unexpected(std::move(flickerAmount.error()));
        auto flicker = flickerAmount->to_float();
        if (!flicker)
            return std::unexpected(std::move(flicker.error()));
        auto flickerSample = this->root().random().uniform_float(1 - *flicker, 1);
        if (!flickerSample)
            return std::unexpected(std::move(flickerSample.error()));
        m_inspectionFlickerMultiplier = *flickerSample;
        double parallax_epoch = m_sky->epoch_time();
        auto weather_domain = current_weather_domain();
        if (!weather_domain)
            return std::unexpected(std::move(weather_domain.error()));
        bool const weather_in_domain = weather_domain->get() == m_weather_domain;
        m_parallax_wind_time.update(parallax_epoch, weather_in_domain ? m_weather->wind() : 0.0f);
        // Drop requests and item grants are connection-scoped; the server picks
        // up on behalf of its current main player. Publish a focus change first.
        if (!m_mainPlayer->is_dead() && !m_main_player_state_pending && !m_draining_item_requests) {
            // Clear m_requestedDrops every so often in case of entity id reuse or
            // desyncs etc
            {
                auto result168 = m_clientConfig.get_int("itemRequestReset");
                if (!result168)
                    return std::unexpected(std::move(result168.error()));
                if (m_currentStep % (std::move(*result168)) == 0) {
                    m_requestedDrops.clear();
                }
            }

            auto const player_position = m_mainPlayer->position();
            auto drops = m_entityMap->query<ItemDrop>(
                RectF::with_center(player_position, Vec2F::filled(2.0f * DropDist)));
            if (!drops)
                return std::unexpected(std::move(drops.error()));
            for (auto const& drop : *drops) {
                auto const id = drop->entityId();
                if (m_requestedDrops.contains(id) || !drop->pickup_available() ||
                    !(m_geometry.diff(drop->position(), player_position).magnitude_squared() <
                      square(DropDist)))
                    continue;

                auto capacity = m_mainPlayer->items_can_hold(drop->item());
                if (!capacity)
                    return std::unexpected(std::move(capacity.error()));
                if (*capacity == 0) {
                    m_requestedDrops.add(id);
                    continue;
                }

                auto taken = drop->take_by(m_mainPlayer->entityId(),
                                           static_cast<float>(m_latency.count()) / 1000);
                if (!taken)
                    return std::unexpected(std::move(taken.error()));
                if (!*taken)
                    continue;
                m_requestedDrops.add(id);
                m_startupHiddenEntities.erase(id);
                m_outgoingPackets.push_back(std::make_shared<RequestDropPacket>(id));
                ++m_item_request_sequence;
            }
        } else {
            m_requestedDrops.clear();
        }

        auto result176 = sparkDamagedBlocks();
        if (!result176)
            return std::unexpected(std::move(result176.error()));

        m_particles->add_particles(m_weather->pullNewParticles());
        auto result177 = m_particles->update(dt, RectF(particleRegion), m_weather->wind());
        if (!result177)
            return std::unexpected(std::move(result177.error()));
        // Entity events are born at this completed tick's state. Unlike weather,
        // they must not integrate/age for the timestep that produced their birth.
        auto directives = directive_parameters();
        auto events = m_entityMap->for_all_entities(
            [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                // The removal path performs the final live-event drain before destroy().
                // Collectors may synthesize effects, so a queued death must not run both.
                if (toRemove.contains(entity->entityId()))
                    return {};
                // Offscreen entities still emit once per tick. Startup-hidden entities
                // consume their queues without exposing effects before their spawn.
                bool hidden = m_startupHiddenEntities.contains(entity->entityId());
                std::optional<std::reference_wrapper<List<std::shared_ptr<AudioInstance>>>>
                    deferred_loops;
                if (hidden) {
                    auto& pending = m_hiddenEntityAudio[entity->entityId()];
                    if (pending.instance.lock() != entity) {
                        pending.instance = entity;
                        pending.loops.clear();
                    }
                    deferred_loops = pending.loops;
                }
                NullRenderCallback hidden_events(deferred_loops);
                m_event_render_callback.clear();
                auto collected = entity->collect_render_events(
                    hidden ? static_cast<RenderCallback&>(hidden_events)
                           : static_cast<RenderCallback&>(m_event_render_callback));
                auto publish = [&] {
                    if (hidden)
                        return;
                    if (auto pending = m_hiddenEntityAudio.try_extract_value(entity->entityId())) {
                        if (pending->instance.lock() == entity)
                            for (auto& audio : pending->loops)
                                if (!audio->finished())
                                    m_samples.push_back(std::move(audio));
                    }
                    publish_entity_events(m_event_render_callback,
                                          select_directive(directives, entity->entityId()));
                };
                if (!collected && entity->entity_type() == EntityType::Projectile) {
                    publish();
                    if (entity->isMaster())
                        return std::unexpected(std::move(collected.error()));
                    return report_projectile_effect_failure(entity->entityId(), collected.error());
                }
                if (!collected) {
                    if (entity->isMaster())
                        return std::unexpected(std::move(collected.error()));
                    auto issue = Star::print_exception(collected.error(), true);
                    if (!m_entityExceptionsLogged.insert(hash_of(issue)).second)
                        issue = collected.error().what();
                    auto logged =
                        this->root().logger().error("WorldClient: Exception caught collecting "
                                                    "entity {} presentation events: {}",
                                                    entity->entityId(), issue);
                    if (!logged)
                        return std::unexpected(std::move(logged.error()));
                }
                publish();
                return {};
            });
        if (!events)
            return std::unexpected(std::move(events.error()));
        if (!m_detached_plant_effects.empty()) {
            if (auto detached = collect_detached_plant_effects(); !detached)
                return detached;
        }

        auto const track_position = environment_biome_track_position();
        bool const day_time = m_sky->is_day_time();
        {
            auto ambient = m_worldTemplate->ambient_noises(track_position[0], track_position[1]);
            if (!ambient)
                return std::unexpected(std::move(ambient.error()));
            auto sample = m_ambient_sounds.update_ambient(*ambient, day_time);
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (*sample)
                m_samples.push_back(std::move(*sample));
        }
        {
            auto tracks =
                weather_in_domain ? m_weather->weather_track_options() : std::span<String const>{};
            auto sample = m_ambient_sounds.update_weather(tracks);
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (*sample)
                m_samples.push_back(std::move(*sample));
        }

        if (inSpace()) {
            auto result182 = m_sky->pull_sounds();
            if (!result182)
                return std::unexpected(std::move(result182.error()));
            m_samples.append_range((std::move(*result182)));

            if (m_space_sound && m_space_sound->finished()) {
                m_space_sound.reset();
                m_active_space_sound = "";
            }

            auto sky_ambient_noise = m_sky->ambient_noise();
            if (!sky_ambient_noise)
                return std::unexpected(std::move(sky_ambient_noise.error()));
            if (*sky_ambient_noise != m_active_space_sound) {
                if (m_space_sound) {
                    m_space_sound->stop(sky_ambient_noise->empty() ? 3.0f : 0.0f);
                } else {
                    m_active_space_sound = std::move(*sky_ambient_noise);
                    if (!m_active_space_sound.empty()) {
                        auto audio = assets->audio(m_active_space_sound);
                        if (!audio)
                            return std::unexpected(std::move(audio.error()));
                        auto instance = AudioInstance::create(**audio);
                        if (!instance)
                            return std::unexpected(std::move(instance.error()));
                        m_space_sound = std::move(*instance);
                        m_samples.push_back(m_space_sound);
                    }
                }
            }
        }

        if (auto request = m_mainPlayer->pull_pending_alt_music()) {
            if (request->tracks)
                play_alt_music(std::move(*request->tracks), request->fade_time, request->loops);
            else
                stop_alt_music(request->fade_time);
        }

        if (m_alt_music_description) {
            auto sample = m_alt_music_track.update_ambient(m_alt_music_description, true);
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (*sample)
                m_music.push_back(std::move(*sample));
        }

        {
            auto music = m_worldTemplate->music_track(track_position[0], track_position[1]);
            if (!music)
                return std::unexpected(std::move(music.error()));
            auto sample = m_music_track.update_ambient(*music, day_time);
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (*sample)
                m_music.push_back(std::move(*sample));
        }
    }

    for (EntityId entityId : toRemove) {
        auto result189 = removeEntity(entityId, true);
        if (!result189)
            return std::unexpected(std::move(result189.error()));
    }
    if (!m_detached_projectile_effects.empty()) {
        if (auto detached = collect_detached_projectile_effects(); !detached)
            return detached;
    }
    if (!m_headless)
        sync_main_player_id();
    if (!m_entity_message_promises.empty()) {
        auto world = m_entityMap;
        auto drained = m_entity_message_promises.drain(
            [&self = *this](Uuid const& uuid, std::expected<Json, String> reply) {
                self.m_outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::move(reply), uuid));
            });
        if (!drained)
            return std::unexpected(std::move(drained.error()));
        // Progress may have stopped the world or replaced it before returning.
        if (!m_inWorld || m_entityMap != world)
            return {};
    }

    auto result194 = queue_update_packets(m_entity_update_timer.wrap_tick(dt));
    if (!result194)
        return std::unexpected(std::move(result194.error()));

    queue_ping(true);

    this->root().logMap().set(Star::format("client_{}_ping", m_subWorldId), m_latency.count());

    // Remove active sectors that are outside of the current monitoring region
    Set<ClientTileSectorArray::Sector> neededSectors;
    auto monitoredRegions = m_clientState->monitoringRegions(
        [&self = *this](EntityId entityId) -> std::optional<RectI> {
            if (auto entity = self.entity(entityId)) {
                return RectI::integral(entity->meta_bound_box().translated(entity->position()));
            }
            return {};
        });
    for (auto const& monitoredRegion : monitoredRegions) {
        auto result195 = m_tileArray->valid_sectors_for(monitoredRegion.padded(world_sector_size));
        if (!result195)
            return std::unexpected(std::move(result195.error()));
        neededSectors.insert_range((std::move(*result195)));
    }

    auto loadedSectors = m_tileArray->loaded_sectors();
    for (auto sector : loadedSectors) {
        if (!neededSectors.contains(sector)) {
            m_tileArray->unload_sector(sector);
            WorldImpl::invalidate_collision_cache(*m_tileArray, m_tileArray->sector_region(sector));
        }
    }

    if (m_collisionDebug) {
        auto result196 = renderCollisionDebug();
        if (!result196)
            return std::unexpected(std::move(result196.error()));
    }

    this->root().logMap().set(Star::format("client_{}_entities", m_subWorldId),
                              m_entityMap->size());
    this->root().logMap().set(Star::format("client_{}_sectors", m_subWorldId),
                              Star::to_string(loadedSectors.size()));
    this->root().logMap().set(Star::format("client_{}_lua_mem", m_subWorldId),
                              m_luaRoot->lua_memory_usage());
    auto endPresentation = m_entityMap->for_all_entities(
        [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            auto& state = m_entityPresentation[entity->entityId()];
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
                if (!state.position.finish(entity->position(), m_geometry, continuityDistance)) {
                    entity->resetPresentation();
                    state.epoch = entity->presentation_epoch();
                    state.continuous = false;
                }
            }
            return {};
        });
    if (!endPresentation)
        return std::unexpected(std::move(endPresentation.error()));
    return {};
}

ConnectionId WorldClient::connection() const {
    // World methods requiring a connection are only used after world start.
    return *m_clientId;
}

WorldGeometry WorldClient::geometry() const {
    return m_geometry;
}

std::uint64_t WorldClient::currentStep() const {
    return m_currentStep;
}

MaterialId WorldClient::material(Vec2I const& pos, TileLayer layer) const {
    if (!inWorld())
        return null_material_id;
    return m_tileArray->tile(pos).material(layer);
}

MaterialHue WorldClient::materialHueShift(Vec2I const& position, TileLayer layer) const {
    if (!inWorld())
        return MaterialHue();
    auto const& tile = m_tileArray->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundHueShift : tile.backgroundHueShift;
}

ModId WorldClient::mod(Vec2I const& pos, TileLayer layer) const {
    if (!inWorld())
        return no_mod_id;
    return m_tileArray->tile(pos).mod(layer);
}

MaterialHue WorldClient::modHueShift(Vec2I const& position, TileLayer layer) const {
    if (!inWorld())
        return MaterialHue();
    auto const& tile = m_tileArray->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundModHueShift : tile.backgroundModHueShift;
}

MaterialColorVariant WorldClient::colorVariant(Vec2I const& position, TileLayer layer) const {
    if (!inWorld())
        return MaterialColorVariant();
    auto const& tile = m_tileArray->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundColorVariant
                                          : tile.backgroundColorVariant;
}

std::shared_ptr<Entity> WorldClient::entity(EntityId entityId) const {
    if (!inWorld())
        return {};

    return m_entityMap->entity(entityId);
}

std::expected<void, StarException> WorldClient::addEntity(std::shared_ptr<Entity> const& entity,
                                                          EntityId entityId) {
    if (!entity)
        return {};
    if (!inWorld())
        return std::unexpected(
            WorldClientException("Cannot add an entity outside an active world"));
    if (entity->client_entity_mode() != ClientEntityMode::ClientSlaveOnly) {
        if (entity->maybeWorld())
            return std::unexpected(
                WorldClientException("Cannot add an entity that is already initialized"));
        auto reserved = m_entityMap->reserve_entity_id(entityId);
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
        if (auto added = m_entityMap->add_entity(entity); !added)
            return reject(std::move(added.error()));
        std::shared_ptr<EntityFactory const> entity_factory;
        if (auto notified = notify_entity_create(entity, entity_factory); !notified) {
            m_entityMap->remove_entity(*reserved);
            return reject(std::move(notified.error()));
        }
        return {};
    }
    auto factory = root().entity_factory();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto rules = m_clientState->netCompatibilityRules();
    auto store = (*factory)->net_store_entity(entity, rules);
    if (!store)
        return std::unexpected(std::move(store.error()));
    auto state = entity->write_net_state(0, rules);
    if (!state)
        return std::unexpected(std::move(state.error()));
    // Without a spawn acknowledgement, queueing is the commit point for this client.
    m_outgoingPackets.push_back(std::make_shared<SpawnEntityPacket>(entity->entity_type(),
                                                                    std::move(*store),
                                                                    std::move(state->first)));
    return {};
}

std::expected<TileDamageResult, StarException>
WorldClient::damageTiles(List<Vec2I> const& pos, TileLayer layer, Vec2F const& sourcePosition,
                         TileDamage const& tileDamage, std::optional<EntityId> sourceEntity) {
    if (!inWorld())
        return TileDamageResult::None;

    // Collect occupied tiles before separating protected tiles.
    List<Vec2I> occupied;
    for (auto const& position : pos) {
        auto isOccupied = tileIsOccupied(position, layer, true, false);
        if (!isOccupied)
            return std::unexpected(std::move(isOccupied.error()));
        if (*isOccupied)
            occupied.push_back(position);
    }
    List<Vec2I> toDing;
    List<Vec2I> toDamage;
    std::ranges::partition_copy(occupied, std::back_inserter(toDing), std::back_inserter(toDamage),
                                [&self = *this](Vec2I position) {
                                    return self.isTileProtected(position);
                                });

    if (toDamage.size() + toDing.size() == 0)
        return TileDamageResult::None;

    auto res = TileDamageResult::None;

    if (toDing.size()) {
        auto dingDamage = tileDamage;
        dingDamage.type = TileDamageType::Protected;
        m_outgoingPackets.push_back(
            std::make_shared<DamageTileGroupPacket>(std::move(toDing), layer, sourcePosition,
                                                    dingDamage, std::optional<EntityId>()));
        res = TileDamageResult::Protected;
    }

    if (toDamage.size()) {
        m_outgoingPackets.push_back(
            std::make_shared<DamageTileGroupPacket>(std::move(toDamage), layer, sourcePosition,
                                                    tileDamage, sourceEntity));
        res = TileDamageResult::Normal;
    }

    return res;
}

DungeonId WorldClient::dungeonId(Vec2I const& pos) const {
    if (!inWorld())
        return no_dungeon_id;

    return m_tileArray->tile(pos).dungeonId;
}

std::expected<bool, StarException> WorldClient::collectLiquid(List<Vec2I> const& tile_positions,
                                                              LiquidId liquid_id,
                                                              std::optional<EntityId> collector) {
    // The protocol sends an anonymous GiveItem result to the connection.
    if (!inWorld() || m_draining_item_requests ||
        (collector && *collector != m_clientState->playerId()))
        return false;

    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto bucket_size = load_liquid_bucket_size(**assets);
    if (!bucket_size)
        return std::unexpected(std::move(bucket_size.error()));

    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto set_remainder = [this, now](Vec2I const& pos, LiquidLevel level) {
        auto& prediction = m_predicted_tiles[pos];
        prediction.time = now;
        prediction.liquid_remainder = level;
        prediction.liquid_delta.reset();
    };
    float next_unit = *bucket_size;
    SmallVector<Vec2I, 8> pending_tiles;
    for (auto const& pos : tile_positions) {
        auto wrapped_pos = m_geometry.xwrap(pos);
        if (isTileProtected(wrapped_pos))
            continue;
        auto liquid = m_tileArray->tile(wrapped_pos).liquid;
        if (auto prediction = m_predicted_tiles.find_ref(wrapped_pos))
            liquid = prediction->get().effective_liquid(liquid);
        if (liquid.liquid != liquid_id)
            continue;

        if (liquid.level >= next_unit) {
            liquid.drain(next_unit);
            next_unit = *bucket_size;
            // A partial bucket does not drain any tile. Once full, clear the
            // contributors in input order, including the current tile if repeated.
            for (auto const& pending_pos : pending_tiles) {
                if (pending_pos == wrapped_pos)
                    liquid = {};
                else
                    set_remainder(pending_pos, {});
            }
            set_remainder(wrapped_pos, liquid);
            pending_tiles.clear();
        }

        if (liquid.level > 0) {
            next_unit -= liquid.level;
            pending_tiles.push_back(wrapped_pos);
        }
    }

    m_outgoingPackets.push_back(std::make_shared<CollectLiquidPacket>(tile_positions, liquid_id));
    if (!m_headless)
        ++m_item_request_sequence;
    return true;
}

std::expected<bool, StarException>
WorldClient::waitForLighting(std::optional<std::reference_wrapper<WorldRenderData>> renderData) {
    std::lock_guard prep_lock(m_light_map_prep_mutex);
    std::lock_guard lightMapLocker(m_lightMapMutex);
    if (renderData && m_lightMap.ready) {
        for (auto& preview_tile : m_preview_tiles) {
            if (preview_tile.update_light) {
                Vec2I lightArrayPos(m_geometry.pdiff(preview_tile.position[0],
                                                     m_lightMap.minPosition[0]),
                                    preview_tile.position[1] - m_lightMap.minPosition[1]);
                if (lightArrayPos[0] >= 0 &&
                    lightArrayPos[0] < static_cast<int>(m_lightMap.lightMap.width()) &&
                    lightArrayPos[1] >= 0 &&
                    lightArrayPos[1] < static_cast<int>(m_lightMap.lightMap.height())) {
                    auto result202 =
                        m_lightMap.lightMap.set(lightArrayPos[0], lightArrayPos[1],
                                                Color::rgb_bytes_to_float(preview_tile.light));
                    if (!result202)
                        return std::unexpected(std::move(result202.error()));
                }
            }
        }
        return m_lightMap.take(renderData->get().light_map, renderData->get().light_min_position);
    }
    return false;
}

WorldClient::BroadcastCallback& WorldClient::broadcastCallback() {
    return m_broadcastCallback;
}

bool WorldClient::isTileProtected(Vec2I const& pos) const {
    if (!inWorld()) {
        return true;
    }

    auto const& tile = m_tileArray->tile(pos);
    return m_protectedDungeonIds.contains(tile.dungeonId);
}

void WorldClient::setTileProtection(DungeonId dungeonId, bool isProtected) {
    if (isProtected) {
        m_protectedDungeonIds.add(dungeonId);
    } else {
        m_protectedDungeonIds.remove(dungeonId);
    }
}

std::expected<void, StarException> WorldClient::queue_update_packets(bool send_entity_updates) {
    m_outgoingPackets.push_back(std::make_shared<StepUpdatePacket>(m_current_time));

    {
        auto result205 = m_clientConfig.get_int("worldClientStateUpdateDelta");
        if (!result205)
            return std::unexpected(std::move(result205.error()));
        if (m_main_player_state_pending || m_currentStep % *result205 == 0) {
            auto result206 = m_clientState->writeDelta();
            if (!result206)
                return std::unexpected(std::move(result206.error()));
            m_outgoingPackets.push_back(
                std::make_shared<WorldClientStateUpdatePacket>((std::move(*result206))));
            m_main_player_state_pending = false;
        }
    }

    std::shared_ptr<EntityFactory const> entity_factory;
    auto births = m_entityMap->for_all_entities(
        [&self = *this, &entity_factory](std::shared_ptr<Entity> const& entity) {
            return self.notify_entity_create(entity, entity_factory);
        });
    if (!births)
        return std::unexpected(std::move(births.error()));

    if (send_entity_updates) {
        auto entityUpdateSet = std::make_shared<EntityUpdateSetPacket>();
        entityUpdateSet->for_connection = *m_clientId;
        auto netRules = m_clientState->netCompatibilityRules();
        auto result210 = m_entityMap->for_all_entities(
            [&, &self = *this](
                std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                if (auto version = self.m_masterEntitiesNetVersion.find_ref(entity->entityId())) {
                    auto result209 = entity->write_net_state(version->get(), netRules);
                    if (!result209)
                        return std::unexpected(std::move(result209.error()));
                    auto updateAndVersion = (std::move(*result209));
                    if (!updateAndVersion.first.empty()) {
                        entityUpdateSet->deltas[entity->entityId()] =
                            std::move(updateAndVersion.first);
                    }
                    version->get() = updateAndVersion.second;
                }
                return {};
            });
        if (!result210)
            return std::unexpected(std::move(result210.error()));
        m_outgoingPackets.push_back(std::move(entityUpdateSet));
    }

    for (auto& remoteHitRequest : m_damageManager->pull_remote_hit_requests()) {
        m_outgoingPackets.push_back(
            std::make_shared<HitRequestPacket>(std::move(remoteHitRequest)));
    }
    for (auto& remoteDamageRequest : m_damageManager->pull_remote_damage_requests()) {
        m_outgoingPackets.push_back(
            std::make_shared<DamageRequestPacket>(std::move(remoteDamageRequest)));
    }
    for (auto& remoteDamageNotification : m_damageManager->pull_remote_damage_notifications()) {
        m_outgoingPackets.push_back(
            std::make_shared<DamageNotificationPacket>(std::move(remoteDamageNotification)));
    }
    return {};
}

std::expected<void, StarException> WorldClient::handle_damage_notifications() {
    if (!inWorld())
        return {};

    if (m_headless) {
        m_damageManager->pull_pending_notifications();
        return {};
    }

    // Only validated amounts enter m_damage_numbers or reach this emitter.
    auto emit_number = [&](Vec2F const& position, float amount,
                           String const& particle_kind) -> std::expected<void, StarException> {
        float const rounded = std::ceil(amount - 0.1f);
        if (rounded <= 0)
            return {};

        auto particles = root().particle_database();
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        auto particle = (*particles)->particle(particle_kind);
        if (!particle)
            return std::unexpected(std::move(particle.error()));
        particle->position += position;
        auto text = particle->string.replace("$dmg$", Star::to_string(static_cast<int>(rounded)));
        if (!text)
            return std::unexpected(std::move(text.error()));
        particle->string = std::move(*text);
        m_particles->add(std::move(*particle));
        return {};
    };

    std::expected<void, StarException> logging_status;
    auto record_logging_failure = [&](std::expected<void, StarException> logged) {
        if (!logged && logging_status)
            logging_status = std::move(logged);
    };
    for (auto entry = m_damage_numbers.begin(); entry != m_damage_numbers.end();) {
        if (!(std::chrono::steady_clock::now() - entry->second.timestamp >
              m_damage_notification_batch_duration)) {
            ++entry;
            continue;
        }
        // Expiry is one-shot, even if the configured particle cannot be made.
        auto expired = m_damage_numbers.extract(entry++);
        auto const& number = expired.mapped();
        auto const& key = expired.key();
        if (auto emitted = emit_number(number.position, number.amount, key.particle_kind); !emitted)
            record_logging_failure(
                root()
                    .logger()
                    .error("WorldClient: Error expiring damage number '{}' ({} -> {}): {}",
                           key.particle_kind, key.source_entity_id, key.target_entity_id,
                           Star::print_exception(emitted.error(), true)));
    }

    if (!m_damageManager->has_pending_notifications())
        return logging_status;
    // A catalog failure is global. Do not take any records off the queue yet.
    auto catalog = root().damage_database();
    if (!catalog)
        return std::unexpected(std::move(catalog.error()));

    auto present =
        [&](DamageNotification const& notification) -> std::expected<void, StarException> {
        auto kind = (*catalog)->damage_kind(notification.damage_source_kind);
        if (!kind)
            return std::unexpected(std::move(kind.error()));

        float amount = notification.damage_dealt;
        if (is_finite(amount) && damage_number_in_display_range(amount)) {
            auto particle =
                kind->get().elemental_type.get().damage_number_particles.get(notification.hit_type);
            if (!particle)
                return std::unexpected(std::move(particle.error()));
            auto const& particle_kind = particle->get();
            DamageNumberKeyView const key{notification.source_entity_id,
                                          notification.target_entity_id, particle_kind.utf8()};
            auto entry = m_damage_numbers.lower_bound(key);
            bool const matched = entry != m_damage_numbers.end() && entry->first.view() == key;
            bool const killing_hit = notification.hit_type == HitType::Kill;
            if (matched) {
                amount += entry->second.amount;
                if (killing_hit)
                    m_damage_numbers.erase(entry);
            }
            // Both terms are finite and bounded. Don't add an out-of-range sum
            // to a live cohort or let an overflowing kill reach the integer cast.
            if (!matched || damage_number_in_display_range(amount)) {
                if (killing_hit) {
                    if (auto emitted = emit_number(notification.position, amount, particle_kind);
                        !emitted)
                        return emitted;
                } else if (matched) {
                    entry->second.amount = amount;
                    entry->second.position = notification.position;
                } else {
                    m_damage_numbers.emplace_hint(entry,
                                                  DamageNumberKey{particle_kind,
                                                                  notification.source_entity_id,
                                                                  notification.target_entity_id},
                                                  DamageNumber{amount, notification.position,
                                                               std::chrono::steady_clock::now()});
                }
            }
        }

        if (notification.target_material_kind.empty())
            return {};
        auto material = kind->get().effects.find_ref(notification.target_material_kind);
        if (!material)
            return {};
        auto const& hits = material->get();
        auto effect =
            [&]() -> std::expected<std::reference_wrapper<DamageEffect const>, StarException> {
            if (notification.hit_type != HitType::Hit) {
                if (auto exact = hits.find_ref(notification.hit_type))
                    return *exact;
            }
            return hits.get(HitType::Hit);
        }();
        if (!effect)
            return std::unexpected(std::move(effect.error()));

        auto sounds = sounds_from_definition(root(), effect->get().sounds, notification.position);
        if (!sounds)
            return std::unexpected(std::move(sounds.error()));
        m_samples.append_range(std::move(*sounds));

        auto particles =
            particles_from_definition(root(), effect->get().particles, notification.position);
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        if (auto directive =
                select_directive(directive_parameters(), notification.target_entity_id))
            for (auto& particle : *particles)
                particle.directives.append(directive->get());
        m_particles->add_particles(std::move(*particles));
        return {};
    };

    for (auto const& notification : m_damageManager->pull_pending_notifications()) {
        if (auto presented = present(notification); !presented)
            record_logging_failure(
                root().logger().error("WorldClient: Error presenting damage notification '{}' on "
                                      "'{}' ({} -> {}): {}",
                                      notification.damage_source_kind,
                                      notification.target_material_kind,
                                      notification.source_entity_id, notification.target_entity_id,
                                      Star::print_exception(presented.error(), true)));
    }
    return logging_status;
}

std::expected<void, StarException> WorldClient::sparkDamagedBlocks() {
    if (!inWorld()) {
        return {};
    }

    auto result229 = this->root().material_database();
    if (!result229)
        return std::unexpected(std::move(result229.error()));
    auto material_database = (std::move(*result229));

    for (auto pos : m_damagedBlocks.values()) {
        if (auto tile = m_tileArray->modify_tile(pos)) {
            if (tile->get().backgroundDamage.healthy() && tile->get().foregroundDamage.healthy()) {
                m_damagedBlocks.remove(pos);
            }

            if (is_real_material(tile->get().foreground) &&
                tile->get().foregroundDamage.damage_effect_percentage() -
                        this->root().random().uniform_float() >
                    0.0f &&
                (this->root().random().uniform_float() < m_blockDamageParticleProbability)) {
                auto particle = m_blockDamageParticle;
                auto result230 =
                    material_database->material_particle_color(tile->get().foreground,
                                                               tile->get().foregroundHueShift);
                if (!result230)
                    return std::unexpected(std::move(result230.error()));
                particle.color = (std::move(*result230));

                if (isTileProtected(pos))
                    particle = m_blockDingParticle;

                particle.position += center_of_tile(pos);
                particle.velocity =
                    particle.velocity.magnitude() *
                    vnorm(m_geometry.diff(tile->get().foregroundDamage.source_position(),
                                          particle.position));
                particle.apply_variance(this->root(), m_blockDamageParticleVariance);
                m_particles->add(std::move(particle));
            }

            if (is_real_material(tile->get().background) &&
                tile->get().backgroundDamage.damage_effect_percentage() -
                        this->root().random().uniform_float() >
                    0.0f &&
                (this->root().random().uniform_float() < m_blockDamageParticleProbability)) {
                auto particle = m_blockDamageParticle;
                auto result232 =
                    material_database->material_particle_color(tile->get().background,
                                                               tile->get().backgroundHueShift);
                if (!result232)
                    return std::unexpected(std::move(result232.error()));
                particle.color = (std::move(*result232));

                if (isTileProtected(pos))
                    particle = m_blockDingParticle;

                particle.position += center_of_tile(pos);
                particle.velocity =
                    particle.velocity.magnitude() *
                    vnorm(m_geometry.diff(tile->get().backgroundDamage.source_position(),
                                          particle.position));
                particle.apply_variance(this->root(), m_blockDamageParticleVariance);
                m_particles->add(std::move(particle));
            }
        }
    }
    return {};
}

std::expected<std::shared_ptr<InteractiveEntity>, StarException>
WorldClient::getInteractiveInRange(Vec2F const& targetPosition, Vec2F const& sourcePosition,
                                   float maxRange) const {
    if (!inWorld()) {
        return {};
    }
    return WorldImpl::getInteractiveInRange(m_geometry, m_entityMap, targetPosition, sourcePosition,
                                            maxRange);
}

std::expected<bool, StarException> WorldClient::canReachEntity(Vec2F const& position, float radius,
                                                               EntityId targetEntity,
                                                               bool preferInteractive) const {
    if (!inWorld()) {
        return false;
    }
    return WorldImpl::can_reach_entity(m_geometry, *m_tileArray, *m_entityMap, position, radius,
                                       targetEntity, preferInteractive);
}

std::expected<RpcPromise<InteractAction>, StarException>
WorldClient::interact(InteractRequest const& request) {
    if (!inWorld()) {
        return RpcPromise<InteractAction>::make_failed("not initialized in world");
    }

    if (auto target = m_entityMap->entity(request.target_id); target && target->isMaster()) {
        if (auto interactive = as<InteractiveEntity>(target)) {
            auto action = interactive->interact(request);
            if (!action)
                return std::unexpected(std::move(action.error()));
            return RpcPromise<InteractAction>::make_fulfilled(std::move(*action));
        }
        return RpcPromise<InteractAction>::make_fulfilled(InteractAction{});
    }

    auto [promise, keeper] = RpcPromise<InteractAction>::make_pair();
    Uuid request_id(root().random());
    m_entity_interaction_responses[request_id] = std::move(keeper);
    m_outgoingPackets.push_back(std::make_shared<EntityInteractPacket>(request, request_id));
    return promise;
}

std::expected<void, StarException>
gatherClientLightingTiles(CellularLightingCalculator& calculator, ClientTileSectorArray& tiles,
                          WorkerPool& workers, MaterialDatabase const& materials,
                          LiquidsDatabase const& liquids, Vec3F const& environmentLight,
                          float undergroundLevel) {
    // Each column is guaranteed to be no larger than the sector size.
    auto gatherColumn =
        [&](Vec2I const& pos,
            std::span<ClientTile const> column) -> std::expected<void, StarException> {
        std::size_t baseIndex = calculator.base_index_for(pos);
        for (std::size_t y = 0; y < column.size(); ++y) {
            auto& tile = column[y];
            Vec3F light;
            if (tile.foreground != empty_material_id || tile.foregroundMod != no_mod_id)
                light += materials.radiant_light(tile.foreground, tile.foregroundMod);
            if (tile.liquid.liquid != empty_liquid_id && tile.liquid.level != 0.0f)
                light += liquids.radiant_light(tile.liquid);
            if (tile.foregroundLightTransparent) {
                if (tile.background != empty_material_id || tile.backgroundMod != no_mod_id)
                    light += materials.radiant_light(tile.background, tile.backgroundMod);
                if (tile.backgroundLightTransparent && pos[1] + y > undergroundLevel)
                    light += environmentLight;
            }
            calculator.set_cell_index(baseIndex + y, light, !tile.foregroundLightTransparent);
        }
        return {};
    };

    RectI region = calculator.calculation_region();
    int worldWidth = static_cast<int>(tiles.size()[0]);
    int worldHeight = static_cast<int>(tiles.size()[1]);
    int gatheredRows =
        std::clamp(region.y_max(), 0, worldHeight) - std::clamp(region.y_min(), 0, worldHeight);
    // Real-asset gather measurements put small clipped regions below the useful
    // parallel grain. Keep the larger/interior cases on their existing workers.
    constexpr std::int64_t CallerGatherCellLimit = 12 * 1024;
    bool useCaller =
        static_cast<std::int64_t>(region.width()) * gatheredRows <= CallerGatherCellLimit;
    if (region.width() < worldWidth && region.x_min() >= -worldWidth &&
        static_cast<std::int64_t>(region.x_max()) <= 2 * static_cast<std::int64_t>(worldWidth)) {
        if (useCaller)
            return tiles.tile_eval_columns(region, gatherColumn);
        return tiles.tile_eval_columns_parallel(workers, region, gatherColumn);
    }

    // Whole-world tile traversal deduplicates wrapped x coordinates. Lighting
    // instead needs every image in its unwrapped calculation region, including
    // the configured border around large viewports and small worlds.
    for (int destinationX = region.x_min(); destinationX < region.x_max();) {
        int sourceX = positive_mod<int>(destinationX, worldWidth);
        int stripWidth = std::min(region.x_max() - destinationX, worldWidth - sourceX);
        RectI strip(sourceX, region.y_min(), sourceX + stripWidth, region.y_max());
        auto gatherStrip =
            [&](Vec2I const& pos,
                std::span<ClientTile const> column) -> std::expected<void, StarException> {
            return gatherColumn({destinationX + (pos[0] - sourceX), pos[1]}, column);
        };
        auto gathered = useCaller ? tiles.tile_eval_columns(strip, gatherStrip)
                                  : tiles.tile_eval_columns_parallel(workers, strip, gatherStrip);
        // The column API drains all borrowed jobs even on failure before either
        // the translation captures or the world snapshot can be released.
        if (!gathered)
            return std::unexpected(std::move(gathered.error()));
        destinationX += stripWidth;
    }
    return {};
}

std::expected<void, StarException> WorldClient::lightingTileGather() {
    auto start = std::chrono::time_point_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
    Vec3F environmentLight = m_sky->environment_light().to_rgb_f();
    float undergroundLevel = m_worldTemplate->undergroundLevel();
    auto liquids_database = this->root().liquids_database();
    if (!liquids_database)
        return std::unexpected(std::move(liquids_database.error()));
    auto result235 = this->root().material_database();
    if (!result235)
        return std::unexpected(std::move(result235.error()));
    auto material_database = (std::move(*result235));

    auto result236 = this->root().workers();
    if (!result236)
        return std::unexpected(std::move(result236.error()));
    auto result237 =
        gatherClientLightingTiles(m_lighting_calculator, *m_tileArray, result236->get(),
                                  *material_database, **liquids_database, environmentLight,
                                  undergroundLevel);
    if (!result237)
        return std::unexpected(std::move(result237.error()));
    this->root().logMap().set("client_render_world_async_light_gather",
                              Star::format("{:05d}\u00b5s",
                                           (std::chrono::time_point_cast<std::chrono::microseconds>(
                                                std::chrono::steady_clock::now() +
                                                std::chrono::nanoseconds(500)) -
                                            start)
                                               .count()));
    return {};
}

std::expected<void, StarException> WorldClient::calculate_lighting() {
    auto prep_wait_start = std::chrono::time_point_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
    std::unique_lock prep_lock(m_light_map_prep_mutex);
    auto prep_start = std::chrono::time_point_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
    if (!m_pending_light_ready.load()) {
        return {};
    }
    m_pending_light_ready = false;
    RectI light_range = m_pending_light_range;
    m_calculation_lights.swap(m_pending_lights);
    auto& root = this->root();
    auto configuration = root.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto mode = (*configuration)->get("newLighting").and_then([](Json const& value) {
        return value.opt_bool();
    });
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    bool new_lighting = mode->value_or(true);
    auto monochrome = (*configuration)->get("monochromeLighting").and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!monochrome)
        return std::unexpected(std::move(monochrome.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto parameters =
        (*assets)->json("/lighting.config:lighting").and_then([new_lighting](Json const& value) {
            return value.set("pointAdditive", new_lighting);
        });
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (auto configured = m_lighting_calculator.set_parameters(*parameters); !configured)
        return std::unexpected(std::move(configured.error()));
    if (auto configured = m_lighting_calculator.set_monochrome(*monochrome); !configured)
        return std::unexpected(std::move(configured.error()));
    auto begun = m_lighting_calculator.begin(light_range);
    if (!begun)
        return std::unexpected(std::move(begun.error()));
    auto result248 = lightingTileGather();
    if (!result248)
        return std::unexpected(std::move(result248.error()));

    auto prep_end = std::chrono::time_point_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
    prep_lock.unlock();

    int region_min_x = m_lighting_calculator.calculation_region().min()[0];
    auto resolve_position = [this, region_min_x](Vec2F pos) {
        float x_floor = std::floor(pos[0]);
        float offset =
            static_cast<float>(m_geometry.pdiff(static_cast<int>(x_floor), region_min_x)) +
            (pos[0] - x_floor);
        return Vec2F(region_min_x + offset, pos[1]);
    };

    for (auto const& light : m_calculation_lights) {
        auto position = resolve_position(light.position);
        bool hybrid = light.type == LightType::PointAsSpread;
        if (light.type == LightType::Spread || (hybrid && !new_lighting)) {
            m_lighting_calculator.add_spread_light(position, light.color);
            continue;
        }
        // The calculator applies the hybrid point component's 15% weight.
        if (hybrid)
            m_lighting_calculator.add_spread_light(position, light.color * 0.85f);
        m_lighting_calculator.add_point_light(position, light.color, light.point_beam,
                                              light.beam_angle, light.beam_ambience, hybrid);
    }

    auto result249 = m_lighting_calculator.calculate(m_pending_light_map);
    if (!result249)
        return std::unexpected(std::move(result249.error()));
    auto propagation_end = std::chrono::time_point_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::microseconds> publication_start;
    {
        std::lock_guard map_lock(m_lightMapMutex);
        publication_start = std::chrono::time_point_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
        m_lightMap.publish(m_pending_light_map, light_range.min());
    }
    auto publication_end = std::chrono::time_point_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
    root.logMap().set("client_render_world_async_light_prep_wait",
                      Star::format("{:05d}\u00b5s", (prep_start - prep_wait_start).count()));
    root.logMap().set("client_render_world_async_light_prep",
                      Star::format("{:05d}\u00b5s", (prep_end - prep_start).count()));
    root.logMap().set("client_render_world_async_light_propagation",
                      Star::format("{:05d}\u00b5s", (propagation_end - prep_end).count()));
    root.logMap().set("client_render_world_async_light_publication_wait",
                      Star::format("{:05d}\u00b5s", (publication_start - propagation_end).count()));
    root.logMap().set("client_render_world_async_light_publication",
                      Star::format("{:05d}\u00b5s", (publication_end - publication_start).count()));
    return {};
}

std::expected<void, StarException> WorldClient::lightingMain(std::stop_token stopToken) {
    std::unique_lock condLocker(m_lightingMutex);
    while (true) {
        if (stopToken.stop_requested())
            return {};
        m_lightingCond.wait(condLocker);
        if (stopToken.stop_requested()) {
            return {};
        }

        auto start = std::chrono::time_point_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
        auto result250 = calculate_lighting();
        if (!result250)
            return std::unexpected(std::move(result250.error()));
        this->root()
            .logMap()
            .set("client_render_world_async_light_calc",
                 Star::format("{:05d}\u00b5s",
                              (std::chrono::time_point_cast<std::chrono::microseconds>(
                                   std::chrono::steady_clock::now() +
                                   std::chrono::nanoseconds(500)) -
                               start)
                                  .count()));
    }
    return {};
}

std::expected<void, StarException>
WorldClient::initializeWorld(WorldStartPacket const& startPacket) {
    auto result251 = clearWorld();
    if (!result251)
        return std::unexpected(std::move(result251.error()));
    m_outgoingPackets.push_back(std::make_shared<WorldStartAcknowledgePacket>());

    auto result252 = this->root().assets();
    if (!result252)
        return std::unexpected(std::move(result252.error()));
    auto assets = (std::move(*result252));
    auto settings = m_clientConfig.query(startPacket.local_interpolation_mode
                                             ? String("interpolationSettings.local")
                                             : String("interpolationSettings.normal"));
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto tracker = InterpolationTracker::create(root(), *settings);
    if (!tracker)
        return std::unexpected(std::move(tracker.error()));
    m_interpolation_tracker = std::move(*tracker);
    m_entity_update_timer = GameTimer(m_interpolation_tracker.entity_update_delta());

    m_clientId = startPacket.client_id;
    auto result257 = connection_entity_space(startPacket.client_id);
    if (!result257)
        return std::unexpected(std::move(result257.error()));
    auto entitySpace = (std::move(*result257));
    auto result258 = WorldTemplate::create(this->root(), startPacket.template_data);
    if (!result258)
        return std::unexpected(std::move(result258.error()));
    m_worldTemplate = (std::move(*result258));
    m_entityMap =
        std::make_shared<EntityMap>(m_worldTemplate->size(), entitySpace.first, entitySpace.second);
    m_tileArray = std::make_shared<ClientTileSectorArray>(m_worldTemplate->size());
    m_tileGetterFunction = [&self = *this, tile = ClientTile()](Vec2I pos) mutable
        -> std::expected<std::reference_wrapper<ClientTile const>, StarException> {
        if (!self.m_predicted_tiles.empty()) {
            if (auto p = self.m_predicted_tiles.find_ref(self.m_geometry.xwrap(pos))) {
                p->get().apply(tile = self.m_tileArray->tile(pos));
                tile.liquid = p->get().effective_liquid(tile.liquid);
                return std::cref(tile);
            }
        }
        return std::cref(self.m_tileArray->tile(pos));
    };
    m_damageManager = std::make_shared<DamageManager>(*this, startPacket.client_id);
    m_playerStart = startPacket.player_respawn;
    m_respawnInWorld = startPacket.respawn_in_world;
    auto result259 = startPacket.world_properties.opt_object();
    if (!result259)
        return std::unexpected(std::move(result259.error()));
    m_worldProperties = (std::move(*result259)).value_or(JsonObject{});
    m_dungeonIdGravity = startPacket.dungeon_id_gravity;
    m_dungeonIdBreathable = startPacket.dungeon_id_breathable;
    m_protectedDungeonIds = startPacket.protected_dungeon_ids;

    m_geometry = WorldGeometry(m_worldTemplate->size());

    m_particles = std::make_shared<ParticleManager>(this->root(), m_geometry, m_tileArray);

    if (auto result = setup_force_regions(); !result)
        return std::unexpected(std::move(result.error()));

    auto result261 = Sky::create(this->root());
    if (!result261)
        return std::unexpected(std::move(result261.error()));
    m_sky = (std::move(*result261));
    auto result262 =
        m_sky->read_update(startPacket.sky_data, m_clientState->netCompatibilityRules());
    if (!result262)
        return std::unexpected(std::move(result262.error()));

    m_weather->setup(m_geometry,
                     [&self = *this](Vec2I const& pos) -> std::expected<bool, StarException> {
                         auto const& tile = self.m_tileArray->tile(pos);
                         return !is_real_material(tile.background) &&
                                !is_solid_colliding(tile.getCollision());
                     });
    {
        auto result263 = m_worldTemplate->weatherLayerAt(Vec2I::floor(startPacket.player_start));
        if (!result263)
            return std::unexpected(std::move(result263.error()));
        if (auto layer = (std::move(*result263))) {
            m_weather_domain = layer->get().domain;
        }
    }
    auto result264 =
        m_weather->readUpdate(startPacket.weather_data, m_clientState->netCompatibilityRules());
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
    auto result268 = m_lighting_calculator.set_monochrome((std::move(*result267)));
    if (!result268)
        return std::unexpected(std::move(result268.error()));
    auto result269 = assets->json("/lighting.config:lighting");
    if (!result269)
        return std::unexpected(std::move(result269.error()));
    auto result270 = m_lighting_calculator.set_parameters((std::move(*result269)));
    if (!result270)
        return std::unexpected(std::move(result270.error()));
    auto result271 = assets->json("/lighting.config:intensity");
    if (!result271)
        return std::unexpected(std::move(result271.error()));
    auto result272 = m_lightIntensityCalculator.set_parameters((std::move(*result271)));
    if (!result272)
        return std::unexpected(std::move(result272.error()));

    m_inWorld = true;
    if (!m_headless) {
        if (auto configured = apply_world_tech(*m_mainPlayer); !configured)
            return configured;
        if (!m_mainPlayer->is_dead()) {
            if (auto spawned = spawn_player(m_mainPlayer, startPacket.player_start); !spawned)
                return spawned;
        } else if (auto moved = m_mainPlayer->move_to(startPacket.player_start); !moved) {
            return moved;
        }
        sync_main_player_id();

        for (auto const& player : m_universe.get().secondary_players()) {
            if (player->is_perma_dead())
                continue;
            if (auto configured = apply_world_tech(*player); !configured)
                return configured;
            if (!player->is_dead()) {
                if (auto spawned = spawn_player(player, startPacket.player_start); !spawned)
                    return spawned;
            }
        }
        if (auto revived = revive_secondary_players(); !revived)
            return revived;

        // Auto reposition the client window on the player when the main player
        // changes position.
        centerClientWindowOnPlayer();
    }
    // script contexts for both kinds of worlds
    {
        auto result279 = m_clientConfig.get_object("worldScriptContexts");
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

            m_scriptContexts.set(p.first, scriptComponent);
            auto result283 = recover_lua_script_error(scriptComponent->init(*this));
            if (!result283)
                return std::unexpected(std::move(result283.error()));
        }
    }
    {
        auto result284 =
            m_clientConfig.get_object(m_headless ? std::string_view("subWorldScriptContexts")
                                                 : std::string_view("mainWorldScriptContexts"));
        if (!result284)
            return std::unexpected(std::move(result284.error()));
        for (auto&& p : (std::move(*result284))) {
            if (m_scriptContexts.contains(p.first)) {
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

            m_scriptContexts.set(p.first, scriptComponent);
            auto result289 = recover_lua_script_error(scriptComponent->init(*this));
            if (!result289)
                return std::unexpected(std::move(result289.error()));
        }
    }
    return {};
}

std::expected<void, StarException> WorldClient::initWorld(WorldStartPacket const& startPacket) {
    if (!m_headless) {
        auto const context = m_mainPlayer->client_context();
        if (!context || context->connection_id() != startPacket.client_id)
            return std::unexpected(
                WorldClientException("WorldStart client ID does not match ConnectSuccess"));
    }
    auto initialized = initializeWorld(startPacket);
    if (!initialized) {
        auto cleared = clearWorld();
        if (!cleared)
            return std::unexpected(initialized.error().with_context(
                Star::format("Error rolling back world initialization: {}",
                             cleared.error().what())));
    }
    return initialized;
}

std::expected<void, StarException> WorldClient::clearWorld() {
    {
        // Drain propagation too: it runs after releasing the prep mutex and must
        // not publish an old world's map after this reset.
        std::lock_guard lightingLocker(m_lightingMutex);
        std::lock_guard prep_lock(m_light_map_prep_mutex);
        std::lock_guard map_lock(m_lightMapMutex);
        m_pending_light_ready = false;
        m_gather_lights = List<LightSource>{};
        m_pending_lights = List<LightSource>{};
        m_calculation_lights = List<LightSource>{};
        m_lightMap.reset();
    }
    resetPresentation();
    m_hiddenEntityAudio.clear();
    m_startupHiddenEntities.clear();
    m_detached_plant_effects.clear();
    m_broadcast_verifiers.clear();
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
    for (auto const& effects : m_detached_projectile_effects)
        remember(effects.source->uninit());
    m_detached_projectile_effects.clear();
    for (auto&& p : m_scriptContexts)
        remember(recover_lua_script_error(p.second->invoke("preUninit")));
    if (m_entityMap) {
        for (auto entityId : m_entityMap->entity_ids()) {
            auto entity = m_entityMap->entity(entityId);
            remember(removeEntity(entityId, false));
            // A failed final net snapshot must not leave an initialized entity attached.
            if (m_entityMap->entity(entityId)) {
                m_entityMap->remove_entity(entityId);
                remember(entity->uninit());
            }
        }
    }
    for (auto&& p : m_scriptContexts)
        remember(recover_lua_script_error(p.second->uninit()));
    m_scriptContexts.clear();

    m_currentStep = 0;
    m_current_time = 0;
    m_inWorld = false;
    m_clientId.reset();
    m_entity_message_promises.clear();

    m_interpolation_tracker = InterpolationTracker();

    m_masterEntitiesNetVersion.clear();
    m_outgoingPackets.clear();

    m_pingTime.reset();
    m_item_request_fence.reset();
    m_item_request_sequence = m_acknowledged_item_requests = 0;
    m_draining_item_requests = false;
    m_pending_tile_edits.clear();

    m_entityMap.reset();
    m_worldTemplate.reset();
    m_worldProperties.clear();

    m_tileArray.reset();
    m_predicted_tiles.clear();

    m_damageManager.reset();
    m_damage_numbers.clear();

    m_particles.reset();

    m_sky.reset();

    m_current_parallax.reset();
    m_next_parallax.reset();
    m_weather_parallax = {};
    m_weather_domain.reset();
    m_parallax_wind_time = {};
    if (m_weather)
        remember(m_weather->clear());
    m_parallax_fade_timer.set_done();

    if (m_clientState) {
        m_clientState->setPlayer(null_entity_id);
        m_clientState->setClientPresenceEntities({});
        m_clientState->reset();
    }
    m_main_player_state_pending = false;
    m_requestedDrops.clear();
    m_ambient_sounds.cancel_all();
    m_music_track.cancel_all();
    m_music_track.set_volume(1, 0, 0);
    m_alt_music_track.cancel_all();
    m_alt_music_description.reset();
    m_music.clear();

    if (m_space_sound) {
        m_space_sound->stop();
        m_space_sound.reset();
    }
    m_active_space_sound = "";

    for (auto&& response : std::exchange(m_entityMessageResponses, {}))
        remember(response.second.cancel("Client world closed"));
    for (auto&& responses : std::exchange(m_findUniqueEntityResponses, {})) {
        for (auto& response : responses.second)
            remember(response.cancel("Client world closed"));
    }
    for (auto&& response : std::exchange(m_entity_interaction_responses, {}))
        remember(response.second.cancel("Client world closed"));

    m_force_regions.clear();

    m_expiry_timer.reset();
    m_requestedDestroy = false;
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void WorldClient::queue_ping(bool measure_latency) {
    bool const legacy = m_clientState->netCompatibilityRules().is_legacy();
    bool const probe = measure_latency && ((!legacy && m_currentStep % 3 == 0) || !m_pingTime);
    bool const fence =
        !m_item_request_fence && m_acknowledged_item_requests != m_item_request_sequence;
    // Legacy Pong has no token, so never have two legacy pings in flight.
    if ((!probe && !fence) || (legacy && m_pingTime))
        return;
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto token = fence && !legacy ? m_next_item_fence_token-- : now.time_since_epoch().count();
    if (probe || legacy)
        m_pingTime = now;
    if (fence)
        m_item_request_fence =
            ItemRequestFence{token, m_item_request_sequence, now, probe || legacy};
    m_outgoingPackets.push_back(std::make_shared<PingPacket>(token));
}

void WorldClient::receive_pong(std::int64_t timestamp) {
    bool const legacy = m_clientState->netCompatibilityRules().is_legacy();
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    bool confirmed = false;
    if (legacy) {
        if (!m_pingTime || (timestamp != 0 && timestamp != m_pingTime->time_since_epoch().count()))
            return;
        m_latency = now - *m_pingTime;
        m_pingTime.reset();
        confirmed = m_item_request_fence.has_value();
    } else if (m_item_request_fence && timestamp == m_item_request_fence->token) {
        if (m_item_request_fence->latency_probe)
            m_latency = now - m_item_request_fence->sent_at;
        confirmed = true;
    } else if (timestamp > 0) {
        m_latency = now.time_since_epoch() - std::chrono::milliseconds(timestamp);
    }

    if (confirmed) {
        // The server enqueues item grants and tile failures before replying to
        // the following Ping on this same ordered world packet stream.
        m_acknowledged_item_requests = m_item_request_fence->sequence;
        m_item_request_fence.reset();
        Star::erase_if(m_pending_tile_edits, [&](auto const& edit) {
            return edit.second->sequence <= m_acknowledged_item_requests;
        });
    }
}

std::expected<void, StarException>
WorldClient::give_player_item(Player& player, std::shared_ptr<Item> item, bool silent) {
    auto remainder = player.pickup_items(item, silent);
    if (!remainder)
        return std::unexpected(std::move(remainder.error()));
    if (!*remainder)
        return {};
    auto drop =
        ItemDrop::create_randomized_drop(root(), (*remainder)->descriptor(), player.position());
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    return addEntity(*drop, null_entity_id);
}

std::expected<void, StarException>
WorldClient::notify_entity_create(std::shared_ptr<Entity> const& entity,
                                  std::shared_ptr<EntityFactory const>& entity_factory) {
    if (!entity->isMaster())
        return {};
    auto const entity_id = entity->entityId();
    if (m_masterEntitiesNetVersion.contains(entity_id))
        return {};

    auto const rules = m_clientState->netCompatibilityRules();
    auto first_state = entity->write_net_state(0, rules);
    if (!first_state)
        return std::unexpected(std::move(first_state.error()));
    if (!entity_factory) {
        auto loaded = root().entity_factory();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        entity_factory = std::move(*loaded);
    }
    auto store = entity_factory->net_store_entity(entity, rules);
    if (!store)
        return std::unexpected(std::move(store.error()));
    m_outgoingPackets.push_back(
        std::make_shared<EntityCreatePacket>(entity->entity_type(), std::move(*store),
                                             std::move(first_state->first), entity_id));
    m_masterEntitiesNetVersion[entity_id] = first_state->second;
    return {};
}

List<EntityId> WorldClient::entity_ids() const {
    return m_entityMap->entity_ids();
}

Vec2I WorldClient::environment_biome_track_position() const {
    if (!inWorld())
        return {};

    auto pos = Vec2I::floor(m_clientState->windowCenter());
    return {m_geometry.xwrap(pos[0]), pos[1]};
}

std::expected<std::reference_wrapper<std::optional<String> const>, StarException>
WorldClient::current_weather_domain() const {
    static constexpr std::optional<String> no_domain;
    if (!m_worldTemplate)
        return std::cref(no_domain);

    if (m_clientState->window().is_empty())
        return std::cref(m_weather_domain);

    auto layer = m_worldTemplate->weatherLayerAt(Vec2I::floor(m_clientState->windowCenter()));
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    return std::cref(*layer ? (*layer)->get().domain : no_domain);
}

void WorldClient::play_alt_music(StringList tracks, float fade_time, int loops) {
    if (!m_alt_music_description)
        m_music_track.set_volume(0.0f, 0.0f, fade_time);
    m_alt_music_description =
        std::make_shared<AmbientNoisesDescription const>(AmbientTrackGroup(std::move(tracks)),
                                                         AmbientTrackGroup{}, loops);
}

void WorldClient::stop_alt_music(float fade_time) {
    if (!m_alt_music_description)
        return;
    m_alt_music_description.reset();
    m_alt_music_track.stop_ambient(fade_time);
    m_music_track.set_volume(1.0f, 0.0f, fade_time);
}

std::expected<std::shared_ptr<Biome const>, StarException>
WorldClient::main_environment_biome() const {
    if (!inWorld()) {
        return {};
    }

    Vec2I pos = environment_biome_track_position();
    return m_worldTemplate->environmentBiome(pos[0], pos[1]);
}

std::expected<bool, StarException>
WorldClient::read_net_tile(Vec2I const& pos, NetTile const& net_tile, bool invalidate) {
    auto tile = m_tileArray->modify_tile(pos);
    if (!tile) {
        return false;
    }

    bool collision_changed = invalidate && tile->get().collision != net_tile.collision;
    if (!m_predicted_tiles.empty()) {
        auto prediction = m_predicted_tiles.find(m_geometry.xwrap(pos));
        if (prediction != m_predicted_tiles.end()) {
            auto& p = prediction->second;

            // Whether confirmed or retained, an override keeps the same effective kind.
            collision_changed &= !p.collision;
            if (p.collision && *p.collision == net_tile.collision) {
                p.collision.reset();
            }
            if (p.foreground &&
                (*p.foreground == structure_material_id || *p.foreground == net_tile.foreground)) {
                p.foreground.reset();
            }
            if (p.foregroundMod && *p.foregroundMod == net_tile.foregroundMod) {
                p.foregroundMod.reset();
            }
            if (p.foregroundHueShift && *p.foregroundHueShift == net_tile.foregroundHueShift) {
                p.foregroundHueShift.reset();
            }
            if (p.foregroundModHueShift &&
                *p.foregroundModHueShift == net_tile.foregroundModHueShift) {
                p.foregroundModHueShift.reset();
            }

            if (p.background && *p.background == net_tile.background) {
                p.background.reset();
            }
            if (p.backgroundMod && *p.backgroundMod == net_tile.backgroundMod) {
                p.backgroundMod.reset();
            }
            if (p.backgroundHueShift && *p.backgroundHueShift == net_tile.backgroundHueShift) {
                p.backgroundHueShift.reset();
            }
            if (p.backgroundModHueShift &&
                *p.backgroundModHueShift == net_tile.backgroundModHueShift) {
                p.backgroundModHueShift.reset();
            }
            p.liquid_remainder.reset();
            p.liquid_delta.reset();

            if (!p) {
                m_predicted_tiles.erase(prediction);
            }
        }
    }

    tile->get().background = net_tile.background;
    tile->get().backgroundHueShift = net_tile.backgroundHueShift;
    tile->get().backgroundColorVariant = net_tile.backgroundColorVariant;
    tile->get().backgroundMod = net_tile.backgroundMod;
    tile->get().backgroundModHueShift = net_tile.backgroundModHueShift;
    tile->get().foreground = net_tile.foreground;
    tile->get().foregroundHueShift = net_tile.foregroundHueShift;
    tile->get().foregroundColorVariant = net_tile.foregroundColorVariant;
    tile->get().foregroundMod = net_tile.foregroundMod;
    tile->get().foregroundModHueShift = net_tile.foregroundModHueShift;
    tile->get().collision = net_tile.collision;
    tile->get().blockBiomeIndex = net_tile.blockBiomeIndex;
    tile->get().environmentBiomeIndex = net_tile.environmentBiomeIndex;
    tile->get().liquid = net_tile.liquid.liquid_level();
    tile->get().dungeonId = net_tile.dungeonId;
    if (collision_changed)
        WorldImpl::invalidate_collision_cache(*m_tileArray,
                                              RectI::with_size(m_geometry.xwrap(pos), {1, 1}));

    auto result298 = this->root().material_database();
    if (!result298)
        return std::unexpected(std::move(result298.error()));
    auto material_database = (std::move(*result298));
    auto result299 = material_database->background_light_transparent(tile->get().background);
    if (!result299)
        return std::unexpected(std::move(result299.error()));
    tile->get().backgroundLightTransparent = (std::move(*result299));
    auto result301 = material_database->foreground_light_transparent(tile->get().foreground);
    if (!result301)
        return std::unexpected(std::move(result301.error()));
    tile->get().foregroundLightTransparent =
        (std::move(*result301)) && tile->get().collision != CollisionKind::Dynamic;

    return true;
}

std::expected<float, StarException> WorldClient::lightLevel(Vec2F const& pos) const {
    if (!inWorld()) {
        return 0.0f;
    }
    return WorldImpl::light_level(this->root(), m_tileArray, m_entityMap, m_geometry,
                                  m_worldTemplate, m_sky, m_lightIntensityCalculator, pos);
}

std::expected<bool, StarException> WorldClient::breathable(Vec2F const& pos) const {
    if (!inWorld()) {
        return true;
    }

    return WorldImpl::breathable(this->root(), *this, m_tileArray, m_dungeonIdBreathable,
                                 m_worldTemplate, pos);
}

std::expected<float, StarException> WorldClient::threatLevel() const {
    if (!inWorld()) {
        return 0.0f;
    }
    return m_worldTemplate->threatLevel();
}

std::expected<StringList, StarException>
WorldClient::environmentStatusEffects(Vec2F const& pos) const {
    if (!inWorld()) {
        return {};
    }

    return m_worldTemplate->environmentStatusEffects(std::floor(pos[0]), std::floor(pos[1]));
}

std::expected<StringList, StarException> WorldClient::weatherStatusEffects(Vec2F const& pos) const {
    if (!inWorld()) {
        return {};
    }

    if (!m_weather->statusEffects().empty()) {
        {
            auto result302 = exposedToWeather(pos);
            if (!result302)
                return std::unexpected(std::move(result302.error()));
            if ((std::move(*result302))) {
                return m_weather->statusEffects();
            }
        }
    }

    return {};
}

std::expected<bool, StarException> WorldClient::exposedToWeather(Vec2F const& pos) const {
    if (!inWorld()) {
        return false;
    }
    auto layer = m_worldTemplate->weatherLayerAt(Vec2I::floor(pos));
    if (!layer) {
        return std::unexpected(std::move(layer.error()));
    }
    if (!*layer || !(*layer)->get().domain) {
        return false;
    }
    auto domain = m_worldTemplate->weatherDomain(*(*layer)->get().domain);
    if (!domain) {
        return std::unexpected(std::move(domain.error()));
    }
    if (*domain && (*layer)->get().domain == m_weather_domain &&
        pos[1] > (*domain)->get().effectsMinHeight &&
        liquidLevel(Vec2I::floor(pos)).liquid == empty_liquid_id) {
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
            Vec2F(-m_weather->wind() * weatherRayCheckWindInfluence, weatherRayCheckDistance)
                .normalized() *
            weatherRayCheckDistance;
        auto result308 = line_collision({pos, pos + offset});
        if (!result308)
            return std::unexpected(std::move(result308.error()));
        return !(std::move(*result308));
    }
    return false;
}

std::expected<std::optional<String>, StarException> WorldClient::activeWeather(Vec2F const&) const {
    if (!inWorld()) {
        return {};
    }
    return m_weather->activeWeather();
}

std::expected<bool, StarException> WorldClient::isUnderground(Vec2F const& pos) const {
    if (!inWorld()) {
        return true;
    }
    return m_worldTemplate->undergroundLevel() >= pos[1];
}

std::expected<bool, StarException> WorldClient::disableDeathDrops() const {
    if (const auto& parameters = m_worldTemplate->worldParameters()) {
        return parameters->disableDeathDrops;
    }
    return false;
}

std::span<PhysicsForceRegion const> WorldClient::force_regions() const {
    return m_force_regions;
}

std::expected<Json, StarException> WorldClient::getProperty(String const& propertyName,
                                                            Json const& def) const {
    if (!inWorld()) {
        return {};
    }

    return m_worldProperties.value(propertyName, def);
}

std::expected<void, StarException> WorldClient::setProperty(String const& propertyName,
                                                            Json const& property) {
    if (!inWorld()) {
        return {};
    }

    if (m_worldProperties[propertyName] == property) {
        return {};
    }

    m_outgoingPackets.push_back(
        std::make_shared<UpdateWorldPropertiesPacket>(JsonObject{{propertyName, property}}));
    return {};
}

std::expected<bool, StarException> WorldClient::playerCanReachEntity(EntityId entityId,
                                                                     bool preferInteractive) const {
    if (entityId == m_mainPlayer->entityId() || m_mainPlayer->is_admin())
        return true;
    auto radius = m_mainPlayer->interact_radius();
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    return canReachEntity(m_mainPlayer->position(), *radius, entityId, preferInteractive);
}

void WorldClient::disconnectAllWires(Vec2I wireEntityPosition, WireNode const& node) {
    m_outgoingPackets.push_back(
        std::make_shared<DisconnectAllWiresPacket>(wireEntityPosition, node));
}

void WorldClient::wire(Vec2I const& outputPosition, std::size_t outputIndex,
                       Vec2I const& inputPosition, std::size_t inputIndex) {
    WireConnection output = {.entity_location = outputPosition, .node_index = outputIndex};
    WireConnection input = {.entity_location = inputPosition, .node_index = inputIndex};
    connectWire(output, input);
}

void WorldClient::connectWire(WireConnection const& output, WireConnection const& input) {
    m_outgoingPackets.push_back(std::make_shared<ConnectWirePacket>(output, input));
}

bool WorldClient::sendSecretBroadcast(StringView broadcast, bool raw, bool compress) {
    if (!inWorld() || !m_mainPlayer ||
        !m_mainPlayer->get_secret_property_view(secret_broadcast_public_key))
        return false;

    auto damageNotification = std::make_shared<DamageNotificationPacket>();
    auto& remDmg = damageNotification->remote_damage_notification;
    auto& dmg = remDmg.damage_notification;

    dmg.target_entity_id = dmg.source_entity_id = remDmg.source_entity_id =
        m_mainPlayer->entityId();
    dmg.damage_dealt = dmg.health_lost = 0.0f;
    dmg.hit_type = HitType::Hit;
    dmg.damage_source_kind = "nodamage";
    if (raw) {
        dmg.target_material_kind = String(broadcast);
    } else {
        auto message = broadcast.utf8();
        auto signature = this->root().identity().sign(std::span<char const>(message));
        std::string wire(secret_broadcast_prefix);
        wire.reserve(secret_broadcast_prefix.size() + signature.size() + message.size());
        wire.append(signature.begin(), signature.end());
        wire.append(message);
        dmg.target_material_kind = String(std::move(wire));
    }
    dmg.position = m_mainPlayer->position();

    if (!compress)
        damageNotification->set_compression_mode(PacketCompressionMode::Disabled);

    m_outgoingPackets.emplace_back(std::move(damageNotification));
    return true;
}

bool WorldClient::verify_broadcast_signature(std::shared_ptr<Player> const& player, bool legacy,
                                             std::span<char const> public_key,
                                             std::span<char const> signature,
                                             std::span<char const> message) {
    auto& state = m_broadcast_verifiers[player->entityId()];
    if (state.player.lock() != player) {
        state = {};
        state.player = player;
    }
    auto& verifier = legacy ? state.legacy : state.modern;
    auto& cached_key = legacy ? state.legacy_key : state.modern_key;
    if (public_key.size() != curve25519::PUBLIC_KEY_SIZE) {
        verifier.reset();
        return false;
    }

    if (!verifier || !std::ranges::equal(public_key, cached_key, {}, [](char byte) {
            return static_cast<std::uint8_t>(byte);
        })) {
        // Invalidate first, including when a replacement is malformed.
        verifier.reset();
        curve25519::PublicKey key;
        std::ranges::copy(public_key, key.begin());
        auto replacement = curve25519::Verifier::create(key);
        if (!replacement)
            return false;
        cached_key = key;
        verifier.emplace(std::move(*replacement));
    }
    return verifier->verify(signature, message);
}

std::expected<bool, StarException>
WorldClient::handleSecretBroadcast(std::shared_ptr<Player> player, StringView broadcast) {
    if (m_broadcastCallback) {
        return m_broadcastCallback(std::move(player), broadcast);
    } else {
        return false;
    }
}

void WorldClient::ClientRenderCallback::clear() {
    light_sources.clear();
    particles.clear();
    audios.clear();
    preview_tiles.clear();
    overhead_bars.clear();
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_drawable(Drawable drawable, EntityRenderLayer render_layer) {
    if (!drawable_target)
        return {};
    if (position_offset != Vec2F())
        drawable.translate(position_offset);
    drawable_target->get().append(render_layer, std::move(drawable));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_light_source(LightSource light_source) {
    if (position_offset != Vec2F())
        light_source.translate(position_offset);
    light_sources.push_back(std::move(light_source));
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
    preview_tiles.push_back(std::move(preview));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_overhead_bar(OverheadBar bar) {
    if (position_offset != Vec2F())
        bar.entity_position += position_offset;
    overhead_bars.push_back(std::move(bar));
    return {};
}

double WorldClient::epochTime() const {
    if (!inWorld())
        return 0;
    return m_sky->epoch_time();
}

std::uint32_t WorldClient::day() const {
    if (!inWorld())
        return 0;
    return m_sky->day();
}

float WorldClient::dayLength() const {
    if (!inWorld())
        return 0;
    return m_sky->day_length();
}

float WorldClient::timeOfDay() const {
    if (!inWorld())
        return 0;
    return m_sky->time_of_day();
}

std::shared_ptr<LuaRoot> WorldClient::luaRoot() {
    return m_luaRoot;
}

std::expected<StringMap<LuaCallbacks>, StarException> WorldClient::luaThreadCallbacks() const {
    return m_luaThreadCallbacks;
}

bool WorldClient::pullRequestedDestroy() {
    auto out = m_requestedDestroy;
    m_requestedDestroy = false;
    return out;
}

void WorldClient::requestDestroy() {
    m_expiry_timer.reset();
    m_requestedDestroy = true;
}

std::expected<RpcPromise<Vec2F>, StarException>
WorldClient::findUniqueEntity(String const& uniqueId) {
    if (!inWorld()) {
        return RpcPromise<Vec2F>::make_failed("Not currently in a world");
    }

    if (auto entity = m_entityMap->unique_entity(uniqueId)) {
        return RpcPromise<Vec2F>::make_fulfilled(entity->position());
    }

    auto pair = RpcPromise<Vec2F>::make_pair();
    auto& rpcPromises = m_findUniqueEntityResponses[uniqueId];
    if (rpcPromises.empty()) {
        m_outgoingPackets.push_back(std::make_shared<FindUniqueEntityPacket>(uniqueId));
    }
    rpcPromises.push_back(pair.second);

    return pair.first;
}

std::expected<RpcPromise<Json>, StarException>
WorldClient::send_entity_message(std::variant<EntityId, String> const& target_id,
                                 String const& message, JsonArray const& args) {
    if (!inWorld()) {
        return RpcPromise<Json>::make_failed("Not currently in a world");
    }

    std::shared_ptr<Entity> entity;
    if (std::holds_alternative<EntityId>(target_id)) {
        auto id = std::get<EntityId>(target_id);
        auto owner = connection_for_entity(id);
        if (!owner)
            return RpcPromise<Json>::make_failed("Entity has no owning connection");
        entity = m_entityMap->entity(id);
        if (!entity && *owner == m_clientId)
            return RpcPromise<Json>::make_failed("Unknown entity");
    } else {
        entity = m_entityMap->unique_entity(std::get<String>(target_id));
    }

    if (entity && entity->isMaster()) {
        return to_message_promise(entity->receive_message(*m_clientId, message, args),
                                  "Message not handled by entity");
    } else {
        auto pair = RpcPromise<Json>::make_pair();
        Uuid uuid(this->root().random());
        m_entityMessageResponses[uuid] = pair.second;
        m_outgoingPackets.push_back(
            std::make_shared<EntityMessagePacket>(target_id, message, args, uuid));
        return pair.first;
    }
}

std::expected<List<ChatAction>, StarException> WorldClient::pull_pending_chat_actions() {
    List<ChatAction> result;
    if (m_entityMap) {
        {
            auto result310 = m_entityMap->all<ChattyEntity>();
            if (!result310)
                return std::unexpected(std::move(result310.error()));
            for (auto const& entity : (std::move(*result310))) {
                result.append_range(entity->pull_pending_chat_actions());
            }
        }
    }
    return result;
}

WorldStructure const& WorldClient::centralStructure() const {
    return m_centralStructure;
}

std::expected<void, StarException> WorldClient::renderCollisionDebug() {
    RectI clientWindow = m_clientState->window();
    if (clientWindow.is_empty()) {
        return {};
    }

    auto log_poly = [&self = *this](PolyF poly, Vec2F position, float r, float g, float b) {
        poly.translate(position);
        self.root().spatialLogger().log_poly("world", poly,
                                             {float_to_byte(r, true), float_to_byte(g, true),
                                              float_to_byte(b, true), 255});
    };

    auto result311 =
        for_each_collision_block(clientWindow,
                                 [&](auto const& block) -> std::expected<void, StarException> {
                                     log_poly(block.poly, Vec2F{}, 1.0f, 0.0f, 0.0f);
                                     return {};
                                 });
    if (!result311)
        return std::unexpected(std::move(result311.error()));

    auto objects = query<TileEntity>(RectF(clientWindow));
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    for (auto const& object : *objects) {
        for (auto const& space : object->spaces()) {
            log_poly(PolyF(RectF(Vec2F(space), Vec2F(space) + Vec2F(1, 1))),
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
            auto& logger = root().spatialLogger();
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
                    log_poly(pmc->collision, pmc->position, 1.0f, 1.0f, 1.0f);
                }
            }
        }
    }
    return {};
}

std::expected<void, StarException>
WorldClient::inform_tile_prediction(Vec2I const& pos, TileModification const& modification) {
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (std::holds_alternative<PlaceMaterial>(modification) &&
        std::get<PlaceMaterial>(modification).layer == TileLayer::Foreground) {
        auto const& placement = std::get<PlaceMaterial>(modification);
        auto materials = root().material_database();
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        auto behavior = (*materials)->falling_behavior(placement.material);
        if (!behavior)
            return std::unexpected(std::move(behavior.error()));
        CollisionKind collision;
        if (placement.collisionOverride == TileCollisionOverride::None) {
            auto kind = (*materials)->material_collision_kind(placement.material);
            if (!kind)
                return std::unexpected(std::move(kind.error()));
            collision = *kind;
        } else {
            collision = collisionKindFromOverride(placement.collisionOverride);
        }

        auto& prediction = m_predicted_tiles[pos];
        auto previous = prediction.collision;
        bool stationary = *behavior == FallingBehavior::Stationary;
        prediction.foreground = stationary ? placement.material : structure_material_id;
        prediction.foregroundHueShift = stationary ? placement.materialHueShift : std::nullopt;
        prediction.collision = collision;
        prediction.time = now;
        invalidate_prediction_change(pos, previous, collision);
        return {};
    }

    auto& p = m_predicted_tiles[pos];
    p.time = now;
    if (std::holds_alternative<PlaceMaterial>(modification)) {
        auto const& placement = std::get<PlaceMaterial>(modification);
        p.background = placement.material;
        p.backgroundHueShift = placement.materialHueShift;
    } else if (std::holds_alternative<PlaceMod>(modification)) {
        auto const& place_mod = std::get<PlaceMod>(modification);
        if (place_mod.layer == TileLayer::Foreground) {
            p.foregroundMod = place_mod.mod;
        } else {
            p.backgroundMod = place_mod.mod;
        }
    } else if (std::holds_alternative<PlaceMaterialColor>(modification)) {
        auto const& place_color = std::get<PlaceMaterialColor>(modification);
        if (place_color.layer == TileLayer::Foreground) {
            p.foregroundColorVariant = place_color.color;
        } else {
            p.backgroundColorVariant = place_color.color;
        }
    } else if (std::holds_alternative<PlaceLiquid>(modification)) {
        auto const& place_liquid = std::get<PlaceLiquid>(modification);
        if (!p.liquid_delta || p.liquid_delta->liquid != place_liquid.liquid) {
            p.liquid_delta = LiquidLevel(place_liquid.liquid, place_liquid.liquidLevel);
        } else {
            p.liquid_delta->level += place_liquid.liquidLevel;
        }
    }
    return {};
}

std::expected<void, StarException> WorldClient::setup_force_regions() {
    m_force_regions.clear();
    if (!m_worldTemplate)
        return {};
    auto parameters = m_worldTemplate->worldParameters();
    if (!parameters || parameters->world_edge_force_regions == WorldEdgeForceRegionType::None)
        return {};
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/worldserver.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    return parameters->append_edge_force_regions(m_force_regions, *config,
                                                 Vec2F(m_worldTemplate->size()),
                                                 PhysicsCategoryFilter::whitelist(
                                                     {"player", "monster", "npc", "vehicle"}));
}

bool WorldClient::shouldExpire() {
    if (inWorld()) {
        return false;
    }

    return m_expiry_timer.ready();
}

}  // namespace Star
