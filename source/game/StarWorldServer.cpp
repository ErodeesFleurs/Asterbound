#include <stdio.h>

import star.xx_hash;
import star.json;
import star.json_extra;
import star.id_map;
import star.vector;
import star.set;
import star.map;
import star.random;
import star.game_types;
import star.message_types;
import star.material_types;
import star.poly;
import star.list;
import star.bi_map;
import star.math_common;
import star.format;
import star.data_stream;
import star.logging;
import star.data_stream_extra;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.casting;
import star.rpc_promise;
import std;
import star.optional;
import star.rect;
import star.small_vector;
import star.thread;
import star.worker_pool;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.string;
import star.image;
import star.ordered_map;
import star.net_compatibility;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.io_device;
import star.ref_ptr;
import star.listener;
import star.spatial_hash_2d;
import star.lua;
import star.periodic;
import star.periodic_function;
import star.audio;
import star.a_star;
import star.byte_array;

using ZSTD_CCtx = struct ZSTD_CCtx_s;
using ZSTD_DCtx = struct ZSTD_DCtx_s;
using ZSTD_CStream = ZSTD_CCtx;
using ZSTD_DStream = ZSTD_DCtx;
import star.zstd_compression;

import star.collision_block;
import star.liquid_types;
import star.tile_damage;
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
import star.drawable;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.lua_root;
import star.tile_modification;
import star.world;
import star.celestial_types;
import star.chat_types;
import star.inspectable_entity;
import star.plant;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.cellular_light_array;
import star.cellular_lighting;
import star.cellular_liquid;
import star.world_structure;
import star.lua_components;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_client_state;
import star.interpolation_tracker;
import star.spawner;
import star.world_server;
import star.asset_source;
import star.assets;

import star.configuration;
import star.root;
import star.plant_database;
import star.biome_placement;
import star.spawn_type_database;
import star.biome;
import star.world_geometry;
import star.wiring;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.wire_entity;
import star.blocks_along_line;
import star.world_template;
import star.liquids_database;
import star.material_database;
import star.entity_map;
import star.world_impl;
import star.dungeon_generator;
import star.movement_controller;
import star.mobile_entity;
import star.scripted_entity;
import star.game_timers;
import star.item_drop;
import star.lua_animation_component;
import star.status_effect_entity;
import star.chat_action;
import star.chatty_entity;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.entity_rendering;
import star.object;
import star.container_entity;
import star.force_regions;
import star.physics_entity;
import star.effect_emitter;
import star.projectile;
import star.humanoid;
import star.anchorable_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inventory_types;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.ai_types;
import star.lua_actor_movement_component;
import star.player;
import star.uuid;
import star.warping;
import star.warp_target_entity;
import star.universe_settings;
import star.universe;
import star.host_address;
import star.world_server_thread;
import star.system_world_server;
import star.system_world_server_thread;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.net_packet_socket;
import star.universe_connection;
import star.universe_server;
import star.universe_server_lua_bindings;
import star.celestial_lua_bindings;
import star.world_generation;
import star.radio_message_database;
import star.versioning_database;
import star.object_database;
import star.item_database;
import star.biome_database;
import star.wire_processor;
import star.entity_factory;

import star.sky;
import star.weather;

import star.falling_blocks_agent;

import star.line;
import star.algorithm;
namespace Star {

extern std::expected<EnumMap<WorldServerFidelity>, StarException> const WorldServerFidelityNames =
    EnumMap<WorldServerFidelity>::create({{WorldServerFidelity::Minimum, "minimum"},
                                          {WorldServerFidelity::Low, "low"},
                                          {WorldServerFidelity::Medium, "medium"},
                                          {WorldServerFidelity::High, "high"}});

WorldServer::WorldServer(Root& root) : World(root) {}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, std::shared_ptr<WorldTemplate> const& worldTemplate,
                    std::shared_ptr<IODevice> storage) {
    auto world = std::shared_ptr<WorldServer>(new WorldServer(root));
    auto spawner = Spawner::create(root);
    if (!spawner)
        return std::unexpected(std::move(spawner.error()));
    world->m_spawner = std::move(*spawner);
    world->m_worldTemplate = worldTemplate;
    auto worldStorage = WorldStorage::create(root, worldTemplate->size(), std::move(storage),
                                             std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->m_worldStorage = std::move(*worldStorage);
    world->m_adjustPlayerStart = true;
    auto settings = UniverseSettings::create(root);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    world->m_universeSettings = std::move(*settings);
    world->m_worldId = worldTemplate->worldName();
    world->m_expiry_timer = GameTimer(0.0f);
    if (auto result = world->init(true); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = world->writeMetadata(); !result)
        return std::unexpected(std::move(result.error()));
    world->m_initialized = true;
    return world;
}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, Vec2U const& size, std::shared_ptr<IODevice> storage) {
    auto worldTemplate = WorldTemplate::create(root, size);
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    return create(root, *worldTemplate, std::move(storage));
}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, std::shared_ptr<IODevice> const& storage) {
    auto world = std::shared_ptr<WorldServer>(new WorldServer(root));
    auto spawner = Spawner::create(root);
    if (!spawner)
        return std::unexpected(std::move(spawner.error()));
    world->m_spawner = std::move(*spawner);
    auto worldStorage =
        WorldStorage::create(root, storage, std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->m_worldStorage = std::move(*worldStorage);
    auto settings = UniverseSettings::create(root);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    world->m_universeSettings = std::move(*settings);
    world->m_worldId = "Nowhere";
    if (auto result = world->readMetadata(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = world->init(false); !result)
        return std::unexpected(std::move(result.error()));
    world->m_initialized = true;
    return world;
}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, WorldChunks const& chunks) {
    auto world = std::shared_ptr<WorldServer>(new WorldServer(root));
    auto spawner = Spawner::create(root);
    if (!spawner)
        return std::unexpected(std::move(spawner.error()));
    world->m_spawner = std::move(*spawner);
    auto worldStorage =
        WorldStorage::create(root, chunks, std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->m_worldStorage = std::move(*worldStorage);
    auto settings = UniverseSettings::create(root);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    world->m_universeSettings = std::move(*settings);
    world->m_worldId = "Nowhere";
    if (auto result = world->readMetadata(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = world->init(false); !result)
        return std::unexpected(std::move(result.error()));
    world->m_initialized = true;
    return world;
}

WorldServer::~WorldServer() {
    if (auto result = close(); !result) {
        if (auto written = Star::print(*stderr, "Error closing world '{}' during destruction: {}\n",
                                       m_worldId.utf8().c_str(), result.error().what());
            !written)
            std::_Exit(1);
    }
}

std::expected<void, StarException> WorldServer::close() {
    if (std::exchange(m_closeAttempted, true))
        return {};
    m_entity_message_promises.clear();

    std::optional<StarException> error;
    auto recordError = [&](StarException next) {
        if (error)
            *error = error->with_context(
                Star::format("Additional error closing world: {}", next.what()));
        else
            error = std::move(next);
    };
    for (auto&& p : m_scriptContexts) {
        if (auto result = recover_lua_script_error(p.second->uninit()); !result)
            recordError(std::move(result.error()));
    }
    m_scriptContexts.clear();
    if (m_spawner) {
        if (auto result = m_spawner->uninit(); !result)
            recordError(std::move(result.error()));
    }

    // Never commit partially initialized state or a save whose teardown/metadata
    // failed. Storage destruction retains its existing rollback-only semantics.
    if (m_initialized && !error) {
        if (auto result = writeMetadata(); !result)
            recordError(std::move(result.error()));
    }
    if (m_worldStorage && m_initialized && !error) {
        if (auto result = m_worldStorage->close(); !result)
            recordError(std::move(result.error()));
    } else {
        m_worldStorage.reset();
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void WorldServer::setWorldId(String worldId) {
    m_worldId = std::move(worldId);
}

String const& WorldServer::worldId() const {
    return m_worldId;
}

void WorldServer::setUniverseSettings(std::shared_ptr<UniverseSettings> universeSettings) {
    m_universeSettings = std::move(universeSettings);
}

std::shared_ptr<UniverseSettings> WorldServer::universeSettings() const {
    return m_universeSettings;
}

void WorldServer::setReferenceClock(std::shared_ptr<Clock> clock) {
    for (auto const& pair : m_weatherDomains)
        pair.second->setReferenceClock(clock);
    if (m_emptyWeather)
        m_emptyWeather->setReferenceClock(clock);
    m_sky->set_reference_clock(clock);
    m_referenceClock = std::move(clock);
}

std::expected<WorldServer::WeatherDomains, StarException>
WorldServer::prepare_weather_domains(List<WorldTemplate::WeatherDomain> const& definitions,
                                     bool preserve_non_surface) const {
    WeatherDomains prepared;
    prepared.domains.reserve(definitions.size());
    auto effects_active = [&world = *this](Vec2I const& pos) -> std::expected<bool, StarException> {
        auto const& tile = world.m_tileArray->tile(pos);
        return !is_real_material(tile.background);
    };

    for (auto const& domain : definitions) {
        if (preserve_non_surface && domain.name != "surface") {
            if (auto previous = m_weatherDomains.find(domain.name);
                previous != m_weatherDomains.end()) {
                prepared.domains.set(domain.name, previous->second);
                continue;
            }
        }

        auto weather = ServerWeather::create(root());
        if (!weather)
            return std::unexpected(std::move(weather.error()));
        (*weather)->setup(domain.pool, domain.effectsMinHeight, m_geometry, effects_active);
        (*weather)->setReferenceClock(m_referenceClock);
        prepared.domains.set(domain.name, std::move(*weather));
    }

    auto empty_weather = ServerWeather::create(root());
    if (!empty_weather)
        return std::unexpected(std::move(empty_weather.error()));
    (*empty_weather)->setup({}, 0, m_geometry, effects_active);
    (*empty_weather)->setReferenceClock(m_referenceClock);
    prepared.empty = std::move(*empty_weather);
    return prepared;
}

void WorldServer::commit_weather_domains(WeatherDomains&& weather) {
    m_weatherDomains = std::move(weather.domains);
    m_emptyWeather = std::move(weather.empty);
    for (auto const& [id, client] : m_clientInfo) {
        client->weatherDomain.reset();
        client->weatherNetVersion = 0;
    }
}

std::shared_ptr<ServerWeather>
WorldServer::weatherForDomain(std::optional<String> const& domain) const {
    if (domain && m_weatherDomains.contains(*domain))
        return m_weatherDomains.find(*domain)->second;
    return m_emptyWeather;
}

std::expected<std::shared_ptr<ServerWeather>, StarException>
WorldServer::weatherAt(Vec2F const& position) const {
    auto result4 = m_worldTemplate->weatherLayerAt(Vec2I::floor(position));
    if (!result4)
        return std::unexpected(std::move(result4.error()));
    if (auto layer = std::move(*result4))
        return weatherForDomain(layer->get().domain);
    return m_emptyWeather;
}

std::shared_ptr<ServerWeather> WorldServer::surfaceWeather() const {
    return weatherForDomain(String("surface"));
}

void WorldServer::setPause(bool pause) {
    if (m_referenceClock && pause)
        m_referenceClock->stop();
    else if (m_referenceClock)
        m_referenceClock->start();
}

std::expected<void, StarException> WorldServer::initLua(UniverseServer& universe) {
    auto result5 = lua_bindings::makeUniverseServerCallbacks(this->root(), universe);
    if (!result5)
        return std::unexpected(std::move(result5.error()));
    m_luaThreadCallbacks["universe"] = std::move(*result5);
    auto result6 = lua_bindings::make_celestial_callbacks(this->root(), universe);
    if (!result6)
        return std::unexpected(std::move(result6.error()));
    m_luaThreadCallbacks["celestial"] = std::move(*result6);
    m_luaRoot->add_callbacks("universe", m_luaThreadCallbacks["universe"]);
    m_luaRoot->add_callbacks("celestial", m_luaThreadCallbacks["celestial"]);
    auto result7 = this->root().assets();
    if (!result7)
        return std::unexpected(std::move(result7.error()));
    auto assets = std::move(*result7);
    auto result8 = assets->json("/worldserver.config:scriptContexts");
    if (!result8)
        return std::unexpected(std::move(result8.error()));
    auto result9 = std::move(*result8).to_object();
    if (!result9)
        return std::unexpected(std::move(result9.error()));
    for (auto&& p : std::move(*result9)) {
        auto scriptComponent = std::make_shared<ScriptComponent>(this->root());
        auto result10 = p.second.to_array();
        if (!result10)
            return std::unexpected(std::move(result10.error()));
        auto result11 = json_to_string_list(std::move(*result10));
        if (!result11)
            return std::unexpected(std::move(result11.error()));
        auto result12 = scriptComponent->set_scripts(std::move(*result11));
        if (!result12)
            return std::unexpected(std::move(result12.error()));

        m_scriptContexts.set(p.first, scriptComponent);
        auto result13 = recover_lua_script_error(scriptComponent->init(*this));
        if (!result13)
            return std::unexpected(std::move(result13.error()));
    }
    return {};
}

std::expected<WorldStructure, StarException>
WorldServer::setCentralStructure(WorldStructure centralStructure) {
    auto result14 = removeCentralStructure();
    if (!result14)
        return std::unexpected(std::move(result14.error()));

    m_centralStructure = std::move(centralStructure);
    m_centralStructure.setAnchorPosition(Vec2I(m_geometry.size()) / 2);

    auto playerSpawnBlocks = m_centralStructure.flaggedBlocks("playerSpawn");
    auto result15 = playerSpawnBlocks.first();
    if (!result15)
        return std::unexpected(std::move(result15.error()));
    m_playerStart = Vec2F(result15->get()) + Vec2F(0, 1);
    m_adjustPlayerStart = false;

    auto result16 = this->root().material_database();
    if (!result16)
        return std::unexpected(std::move(result16.error()));
    auto material_database = std::move(*result16);
    for (auto const& foregroundBlock : m_centralStructure.foregroundBlocks()) {
        auto result17 = generateRegion(RectI::with_size(foregroundBlock.position, {1, 1}));
        if (!result17)
            return std::unexpected(std::move(result17.error()));
        if (auto tile = m_tileArray->modify_tile(foregroundBlock.position)) {
            if (tile->get().foreground == empty_material_id) {
                tile->get().foreground = foregroundBlock.materialId;
                tile->get().foregroundColorVariant = foregroundBlock.materialColor;
                tile->get().foregroundHueShift = foregroundBlock.materialHue;
                tile->get().foregroundMod = foregroundBlock.materialMod;
                auto result18 =
                    material_database->material_collision_kind(foregroundBlock.materialId);
                if (!result18)
                    return std::unexpected(std::move(result18.error()));
                if (tile->get().update_collision(*result18))
                    WorldImpl::invalidate_collision_cache(*m_tileArray,
                                                          RectI::with_size(foregroundBlock.position,
                                                                           {1, 1}));
                auto result19 = queueTileUpdates(foregroundBlock.position);
                if (!result19)
                    return std::unexpected(std::move(result19.error()));
            }
        }
    }

    for (auto const& backgroundBlock : m_centralStructure.backgroundBlocks()) {
        auto result21 = generateRegion(RectI::with_size(backgroundBlock.position, {1, 1}));
        if (!result21)
            return std::unexpected(std::move(result21.error()));
        if (auto tile = m_tileArray->modify_tile(backgroundBlock.position)) {
            if (tile->get().background == empty_material_id) {
                tile->get().background = backgroundBlock.materialId;
                tile->get().backgroundColorVariant = backgroundBlock.materialColor;
                tile->get().backgroundHueShift = backgroundBlock.materialHue;
                tile->get().backgroundMod = backgroundBlock.materialMod;
                auto result22 = queueTileUpdates(backgroundBlock.position);
                if (!result22)
                    return std::unexpected(std::move(result22.error()));
            }
        }
    }

    auto result23 = this->root().object_database();
    if (!result23)
        return std::unexpected(std::move(result23.error()));
    auto objectDatabase = std::move(*result23);
    for (auto structureObject : m_centralStructure.objects()) {
        auto result24 = generateRegion(RectI::with_size(structureObject.position, {1, 1}));
        if (!result24)
            return std::unexpected(std::move(result24.error()));
        auto result25 = objectDatabase->create_for_placement(*this, structureObject.name,
                                                             structureObject.position,
                                                             structureObject.direction,
                                                             structureObject.parameters);
        if (!result25)
            return std::unexpected(std::move(result25.error()));
        if (auto object = std::move(*result25)) {
            auto result26 = addEntity(object);
            if (!result26)
                return std::unexpected(std::move(result26.error()));
        }
    }

    for (auto const& pair : m_clientInfo) {
        auto result27 = m_centralStructure.store();
        if (!result27)
            return std::unexpected(std::move(result27.error()));
        pair.second->outgoingPackets.push_back(
            std::make_shared<CentralStructureUpdatePacket>(std::move(*result27)));
    }

    return m_centralStructure;
}

WorldStructure const& WorldServer::centralStructure() const {
    return m_centralStructure;
}

std::expected<void, StarException> WorldServer::removeCentralStructure() {
    for (auto const& structureObject : m_centralStructure.objects()) {
        if (!structureObject.residual) {
            auto result28 = generateRegion(RectI::with_size(structureObject.position, {1, 1}));
            if (!result28)
                return std::unexpected(std::move(result28.error()));
            auto result29 = atTile<Object>(structureObject.position);
            if (!result29)
                return std::unexpected(std::move(result29.error()));
            for (auto const& objectEntity : std::move(*result29)) {
                bool condition31 =
                    static_cast<bool>(objectEntity->tile_position() == structureObject.position);
                if (condition31) {
                    auto result30 = objectEntity->name();
                    if (!result30)
                        return std::unexpected(std::move(result30.error()));
                    condition31 = static_cast<bool>(std::move(*result30) == structureObject.name);
                }
                if (condition31) {
                    auto result32 = removeEntity(objectEntity->entityId(), false);
                    if (!result32)
                        return std::unexpected(std::move(result32.error()));
                }
            }
        }
    }

    for (auto const& backgroundBlock : m_centralStructure.backgroundBlocks()) {
        if (!backgroundBlock.residual) {
            auto result33 = generateRegion(RectI::with_size(backgroundBlock.position, {1, 1}));
            if (!result33)
                return std::unexpected(std::move(result33.error()));
            if (auto tile = m_tileArray->modify_tile(backgroundBlock.position)) {
                if (tile->get().background == backgroundBlock.materialId) {
                    tile->get().background = empty_material_id;
                    tile->get().backgroundMod = no_mod_id;
                    auto result34 = queueTileUpdates(backgroundBlock.position);
                    if (!result34)
                        return std::unexpected(std::move(result34.error()));
                }
            }
        }
    }

    for (auto const& foregroundBlock : m_centralStructure.foregroundBlocks()) {
        if (!foregroundBlock.residual) {
            auto result35 = generateRegion(RectI::with_size(foregroundBlock.position, {1, 1}));
            if (!result35)
                return std::unexpected(std::move(result35.error()));
            if (auto tile = m_tileArray->modify_tile(foregroundBlock.position)) {
                if (tile->get().foreground == foregroundBlock.materialId) {
                    tile->get().foreground = empty_material_id;
                    tile->get().foregroundMod = no_mod_id;
                    if (tile->get().update_collision(CollisionKind::None))
                        WorldImpl::invalidate_collision_cache(*m_tileArray,
                                                              RectI::with_size(foregroundBlock
                                                                                   .position,
                                                                               {1, 1}));
                    auto result37 = queueTileUpdates(foregroundBlock.position);
                    if (!result37)
                        return std::unexpected(std::move(result37.error()));
                }
            }
        }
    }
    return {};
}

std::expected<bool, StarException>
WorldServer::spawnTargetValid(SpawnTarget const& spawnTarget) const {
    if (std::holds_alternative<SpawnTargetUniqueEntity>(spawnTarget)) {
        auto result38 =
            m_worldStorage->loadUniqueEntity(std::get<SpawnTargetUniqueEntity>(spawnTarget));
        if (!result38)
            return std::unexpected(std::move(result38.error()));
        return static_cast<bool>(m_entityMap->get<WarpTargetEntity>(std::move(*result38)));
    }
    return true;
}

std::expected<bool, StarException>
WorldServer::addClient(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal,
                       bool isAdmin, NetCompatibilityRules netRules, ClientSubWorldId subWorldId) {
    // if on a subworld, assumes connection id is the subworld's connectionid
    if (m_clientInfo.contains(clientId))
        return false;

    Vec2F playerStart;
    if (std::holds_alternative<SpawnTargetPosition>(spawnTarget)) {
        playerStart = std::get<SpawnTargetPosition>(spawnTarget);
    } else if (std::holds_alternative<SpawnTargetX>(spawnTarget)) {
        auto target_x = std::get<SpawnTargetX>(spawnTarget).value;
        auto result39 = findPlayerSpaceStart(target_x);
        if (!result39)
            return std::unexpected(std::move(result39.error()));
        playerStart = std::move(*result39);
    } else if (std::holds_alternative<SpawnTargetUniqueEntity>(spawnTarget)) {
        auto result40 =
            m_worldStorage->loadUniqueEntity(std::get<SpawnTargetUniqueEntity>(spawnTarget));
        if (!result40)
            return std::unexpected(std::move(result40.error()));
        if (auto target = m_entityMap->get<WarpTargetEntity>(std::move(*result40))) {
            auto result41 = target->footPosition();
            if (!result41)
                return std::unexpected(std::move(result41.error()));
            playerStart = target->position() + std::move(*result41);
        } else {
            return false;
        }
    } else {
        playerStart = m_playerStart;
        if (m_adjustPlayerStart) {
            auto result42 = findPlayerStart(m_playerStart);
            if (!result42)
                return std::unexpected(std::move(result42.error()));
            m_playerStart = std::move(*result42);
            playerStart = m_playerStart;
        }
    }
    auto result43 = m_serverConfig.get_int("playerStartInitialGenRadius");
    if (!result43)
        return std::unexpected(std::move(result43.error()));
    RectF spawn_region = RectF(playerStart, playerStart).padded(std::move(*result43));
    auto result44 = generateRegion(RectI::integral(spawn_region));
    if (!result44)
        return std::unexpected(std::move(result44.error()));
    if (auto result = m_spawner->activate_empty_region(spawn_region); !result)
        return std::unexpected(std::move(result.error()));

    auto settings = m_serverConfig.query(isLocal ? String("interpolationSettings.local")
                                                 : String("interpolationSettings.normal"));
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto tracker = InterpolationTracker::create(root(), *settings);
    if (!tracker)
        return std::unexpected(std::move(tracker.error()));
    tracker->update(m_current_time);

    auto info = ClientInfo::create(root(), clientId, *tracker);
    if (!info)
        return std::unexpected(std::move(info.error()));
    auto result50 = m_clientInfo.add(clientId, std::move(*info));
    if (!result50)
        return std::unexpected(std::move(result50.error()));
    auto& clientInfo = result50->get();
    clientInfo->subWorldId = subWorldId;
    clientInfo->local = isLocal;
    clientInfo->admin = isAdmin;
    clientInfo->clientState->setNetCompatibilityRules(netRules);

    auto result51 = m_worldTemplate->weatherLayerAt(Vec2I::floor(playerStart));
    if (!result51)
        return std::unexpected(std::move(result51.error()));
    if (auto layer = std::move(*result51))
        clientInfo->weatherDomain = layer->get().domain;

    auto worldStartPacket = std::make_shared<WorldStartPacket>();
    auto result52 = m_worldTemplate->store();
    if (!result52)
        return std::unexpected(std::move(result52.error()));
    auto& templateData = worldStartPacket->template_data = std::move(*result52);
    // this makes it possible to use custom InstanceWorlds without clients having the mod that adds their dungeon:
    auto result53 = templateData.opt_query_string("worldParameters.primaryDungeon");
    if (!result53)
        return std::unexpected(std::move(result53.error()));
    bool condition57 = static_cast<bool>(std::move(*result53));
    if (condition57) {
        auto result54 = this->root().configuration();
        if (!result54)
            return std::unexpected(std::move(result54.error()));
        auto result55 = std::move(*result54)->get_path("compatibility.customDungeonWorld");
        if (!result55)
            return std::unexpected(std::move(result55.error()));
        auto result56 = std::move(*result55).opt_bool();
        if (!result56)
            return std::unexpected(std::move(result56.error()));
        condition57 = static_cast<bool>(std::move(*result56).value_or(false));
    }
    if (condition57) {
        auto result58 =
            worldStartPacket->template_data.set_path("worldParameters.primaryDungeon", "testarena");
        if (!result58)
            return std::unexpected(std::move(result58.error()));
        worldStartPacket->template_data = std::move(*result58);
    }

    auto result59 = m_sky->write_update(0, netRules);
    if (!result59)
        return std::unexpected(std::move(result59.error()));
    std::tie(worldStartPacket->sky_data, clientInfo->skyNetVersion) = std::move(*result59);
    auto result60 = weatherForDomain(clientInfo->weatherDomain)->writeUpdate(0, netRules);
    if (!result60)
        return std::unexpected(std::move(result60.error()));
    std::tie(worldStartPacket->weather_data, clientInfo->weatherNetVersion) = std::move(*result60);
    worldStartPacket->player_start = playerStart;
    worldStartPacket->player_respawn = m_playerStart;
    worldStartPacket->respawn_in_world = m_respawnInWorld;
    worldStartPacket->world_properties = m_worldProperties;
    worldStartPacket->dungeon_id_gravity = dungeon_id_gravity_;
    worldStartPacket->dungeon_id_breathable = dungeon_id_breathable_;
    worldStartPacket->protected_dungeon_ids = protected_dungeon_ids_;
    worldStartPacket->client_id = clientId;
    worldStartPacket->local_interpolation_mode = isLocal;
    clientInfo->outgoingPackets.push_back(worldStartPacket);

    auto result61 = m_centralStructure.store();
    if (!result61)
        return std::unexpected(std::move(result61.error()));
    clientInfo->outgoingPackets.push_back(
        std::make_shared<CentralStructureUpdatePacket>(std::move(*result61)));

    for (auto&& p : m_scriptContexts) {
        auto result62 = recover_lua_script_error(p.second->invoke("addClient", clientId, isLocal));
        if (!result62)
            return std::unexpected(std::move(result62.error()));
    }

    return true;
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::removeClient(ConnectionId clientId) {
    auto result63 = m_clientInfo.get(clientId);
    if (!result63)
        return std::unexpected(std::move(result63.error()));
    auto const& info = result63->get();

    for (auto&& p : m_scriptContexts) {
        auto result64 = recover_lua_script_error(p.second->invoke("removeClient", clientId));
        if (!result64)
            return std::unexpected(std::move(result64.error()));
    }

    for (auto const& entityId : m_entityMap->entity_ids()) {
        if (connection_for_entity(entityId) == clientId) {
            auto result65 = removeEntity(entityId, false);
            if (!result65)
                return std::unexpected(std::move(result65.error()));
        }
    }

    for (auto route = m_entity_message_responses.begin();
         route != m_entity_message_responses.end();) {
        auto const& reply = route->second;
        if (reply.expected_sender != clientId) {
            if (std::holds_alternative<ClientEntityReply>(reply.destination) &&
                std::get<ClientEntityReply>(reply.destination).requester == clientId)
                route = m_entity_message_responses.erase(route);
            else
                ++route;
            continue;
        }

        auto destination = std::move(route->second.destination);
        route = m_entity_message_responses.erase(route);
        if (std::holds_alternative<ClientEntityReply>(destination)) {
            auto const& target = std::get<ClientEntityReply>(destination);
            if (auto requester = m_clientInfo.value(target.requester))
                requester->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(String(
                                                                      "Client disconnected")),
                                                                  target.request_uuid));
        } else if (auto failed =
                       std::get<RpcPromiseKeeper<Json>>(destination).fail("Client disconnected");
                   !failed) {
            return std::unexpected(std::move(failed.error()));
        }
    }

    auto packets = std::move(info->outgoingPackets);
    auto subWorldId = info->subWorldId;
    info->detached = true;
    m_clientInfo.remove(clientId);
    m_entity_message_promises.discard_if(
        [clientId](auto const& key) { return key.first == clientId; });

    packets.push_back(std::make_shared<WorldStopPacket>("Removed"));
    if (subWorldId == main_client_world_id) {
        return packets;
    } else {
        return List<std::shared_ptr<Packet>>{
            std::make_shared<ClientSubWorldPackets>(subWorldId, std::move(packets))};
    }
}

List<ConnectionId> WorldServer::clientIds() const {
    return m_clientInfo.keys();
}

bool WorldServer::hasClient(ConnectionId clientId) const {
    return m_clientInfo.contains(clientId);
}

RectF WorldServer::clientWindow(ConnectionId clientId) const {
    auto i = m_clientInfo.find(clientId);
    if (i != m_clientInfo.end())
        return RectF(i->second->clientState->window());
    else
        return RectF::null();
}

List<RectF> WorldServer::client_windows() const {
    List<RectF> windows;
    windows.reserve(m_clientInfo.size());
    for (auto const& entry : m_clientInfo)
        windows.emplace_back(entry.second->clientState->window());
    return windows;
}

std::shared_ptr<Player> WorldServer::clientPlayer(ConnectionId clientId) const {
    auto i = m_clientInfo.find(clientId);
    if (i != m_clientInfo.end())
        return get<Player>(i->second->clientState->playerId());
    else
        return {};
}

ClientSubWorldId WorldServer::clientSubWorld(ConnectionId clientId) const {
    auto i = m_clientInfo.find(clientId);
    if (i != m_clientInfo.end())
        return i->second->subWorldId;
    else
        return 0;
}

List<EntityId> WorldServer::players() const {
    List<EntityId> playerIds;
    for (auto const& pair : m_clientInfo)
        playerIds.push_back(pair.second->clientState->playerId());
    return playerIds;
}

std::expected<void, StarException>
WorldServer::handleIncomingPackets(ConnectionId clientId,
                                   List<std::shared_ptr<Packet>> const& packets) {
    auto result66 = m_clientInfo.get(clientId);
    if (!result66)
        return std::unexpected(std::move(result66.error()));
    std::shared_ptr<ClientInfo> clientInfo = result66->get();
    auto& root = this->root();
    std::shared_ptr<EntityFactory const> entity_factory;
    auto acquire_entity_factory = [&]() -> std::expected<void, StarException> {
        if (!entity_factory) {
            auto loaded = root.entity_factory();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            entity_factory = std::move(*loaded);
        }
        return {};
    };
    auto result68 = root.itemDatabase();
    if (!result68)
        return std::unexpected(std::move(result68.error()));
    auto itemDatabase = std::move(*result68);

    for (auto const& packet : packets) {
        if (auto worldStartAcknowledge = as<WorldStartAcknowledgePacket>(packet)) {
            clientInfo->started = true;
        } else if (!clientInfo->started) {
            // clients which have not sent a world start acknowledge are not sending packets intended for this world
            continue;
        } else if (auto heartbeat = as<StepUpdatePacket>(packet)) {
            clientInfo->interpolation_tracker.receive_time_update(heartbeat->remote_time);
        } else if (auto wcsPacket = as<WorldClientStateUpdatePacket>(packet)) {
            auto result69 = clientInfo->clientState->readDelta(wcsPacket->world_client_state_delta);
            if (!result69)
                return std::unexpected(std::move(result69.error()));

            // Need to send all sectors that are now in the client window but were not
            // in the old
            HashSet<ServerTileSectorArray::Sector> oldSectors =
                std::exchange(clientInfo->activeSectors, {});

            auto result70 = clientInfo->monitoringRegions(m_entityMap);
            if (!result70)
                return std::unexpected(std::move(result70.error()));
            for (auto const& monitoredRegion : std::move(*result70)) {
                auto result71 = m_tileArray->valid_sectors_for(monitoredRegion);
                if (!result71)
                    return std::unexpected(std::move(result71.error()));
                clientInfo->activeSectors.insert_range(std::move(*result71));
            }

            clientInfo->pendingSectors.insert_range(
                clientInfo->activeSectors.difference(oldSectors));
        } else if (auto mtpacket = as<ModifyTileListPacket>(packet)) {
            auto liquids_database = this->root().liquids_database();
            if (!liquids_database)
                return std::unexpected(std::move(liquids_database.error()));
            auto result73 = this->root().material_database();
            if (!result73)
                return std::unexpected(std::move(result73.error()));
            auto material_db = std::move(*result73);
            TileModificationList sanitized;
            TileModificationList rejected;
            sanitized.reserve(mtpacket->modifications.size());
            for (auto const& pair : mtpacket->modifications) {
                bool ok = true;
                if (std::holds_alternative<PlaceLiquid>(pair.second))
                    ok = (*liquids_database)
                             ->is_valid_liquid_id(std::get<PlaceLiquid>(pair.second).liquid);
                else if (std::holds_alternative<PlaceMaterial>(pair.second))
                    ok = material_db->is_valid_material_id(
                        std::get<PlaceMaterial>(pair.second).material);
                else if (std::holds_alternative<PlaceMod>(pair.second))
                    ok = material_db->is_valid_mod_id(std::get<PlaceMod>(pair.second).mod);
                if (ok)
                    sanitized.push_back(pair);
                else {
                    rejected.push_back(pair);
                    auto result74 =
                        this->root()
                            .logger()
                            .warn("WorldServer: dropped tile mod with invalid id from client {}",
                                  clientId);
                    if (!result74)
                        return std::unexpected(std::move(result74.error()));
                }
            }
            auto result75 = applyTileModifications(sanitized, mtpacket->allow_entity_overlap);
            if (!result75)
                return std::unexpected(std::move(result75.error()));
            auto unappliedModifications = std::move(*result75);
            unappliedModifications.append_range(rejected);
            if (!unappliedModifications.empty())
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<TileModificationFailurePacket>(unappliedModifications));
        } else if (auto rtpacket = as<ReplaceTileListPacket>(packet)) {
            auto result76 = this->root().material_database();
            if (!result76)
                return std::unexpected(std::move(result76.error()));
            auto material_db = std::move(*result76);
            TileModificationList sanitized;
            TileModificationList rejected;
            for (auto const& pair : rtpacket->modifications) {
                bool ok = true;
                if (std::holds_alternative<PlaceMaterial>(pair.second))
                    ok = material_db->is_valid_material_id(
                        std::get<PlaceMaterial>(pair.second).material);
                if (ok)
                    sanitized.push_back(pair);
                else {
                    rejected.push_back(pair);
                }
            }
            auto result77 = replaceTiles(sanitized, rtpacket->tile_damage, rtpacket->apply_damage);
            if (!result77)
                return std::unexpected(std::move(result77.error()));
            auto unappliedModifications = std::move(*result77);
            unappliedModifications.append_range(rejected);
            if (!unappliedModifications.empty())
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<TileModificationFailurePacket>(unappliedModifications));
        } else if (auto dtgpacket = as<DamageTileGroupPacket>(packet)) {
            auto result78 =
                damageTiles(dtgpacket->tile_positions, dtgpacket->layer, dtgpacket->source_position,
                            dtgpacket->tile_damage, dtgpacket->source_entity);
            if (!result78)
                return std::unexpected(std::move(result78.error()));
        } else if (auto clpacket = as<CollectLiquidPacket>(packet)) {
            auto liquids_database = this->root().liquids_database();
            if (!liquids_database)
                return std::unexpected(std::move(liquids_database.error()));
            if (!(*liquids_database)->is_valid_liquid_id(clpacket->liquid_id)) {
                auto result80 =
                    this->root().logger().warn("WorldServer: dropped CollectLiquid with invalid "
                                               "liquid id {} from client {}",
                                               clpacket->liquid_id, clientId);
                if (!result80)
                    return std::unexpected(std::move(result80.error()));
                continue;
            }
            auto result81 = collect_liquid(clpacket->tile_positions, clpacket->liquid_id);
            if (!result81)
                return std::unexpected(std::move(result81.error()));
            if (auto item = std::move(*result81))
                clientInfo->outgoingPackets.push_back(std::make_shared<GiveItemPacket>(item));
        } else if (auto spawn = as<SpawnEntityPacket>(packet)) {
            if (auto acquired = acquire_entity_factory(); !acquired)
                return std::unexpected(std::move(acquired.error()));
            auto accept_entity = [&, &world = *this]() -> std::expected<void, StarException> {
                auto const rules = clientInfo->clientState->netCompatibilityRules();
                auto loaded =
                    entity_factory->net_load_entity(spawn->entity_type, spawn->store_data, rules);
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                if (auto state = (*loaded)->read_net_state(spawn->first_net_state, 0.0f, rules);
                    !state)
                    return std::unexpected(std::move(state.error()));
                return world.addEntity(*loaded);
            };
            if (auto accepted = accept_entity(); !accepted) {
                auto logged =
                    root.logger().warn_exception(Star::format("WorldServer: rejected SpawnEntity "
                                                              "from client {}",
                                                              clientId),
                                                 ExceptionDiagnostic(accepted.error()));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
            }
        } else if (auto request_drop = as<RequestDropPacket>(packet)) {
            if (auto drop = m_entityMap->get<ItemDrop>(request_drop->drop_entity_id);
                drop && drop->isMaster()) {
                auto taken = drop->take_by(clientInfo->clientState->playerId());
                if (!taken)
                    return std::unexpected(std::move(taken.error()));
                if (*taken)
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<GiveItemPacket>((*taken)->descriptor()));
            }
        } else if (auto hit = as<HitRequestPacket>(packet)) {
            auto owner = hit->remote_hit_request.destination_connection();
            if (!owner)
                return std::unexpected(
                    WorldServerException("Hit request has no owning connection"));
            if (*owner == server_connection_id) {
                auto result86 = m_damageManager->push_remote_hit_request(hit->remote_hit_request);
                if (!result86)
                    return std::unexpected(std::move(result86.error()));
            } else {
                auto destination = m_clientInfo.get(*owner);
                if (!destination)
                    return std::unexpected(std::move(destination.error()));
                destination->get()->outgoingPackets.push_back(
                    std::make_shared<HitRequestPacket>(hit->remote_hit_request));
            }
        } else if (auto damage = as<DamageRequestPacket>(packet)) {
            auto owner = damage->remote_damage_request.destination_connection();
            if (!owner)
                return std::unexpected(
                    WorldServerException("Damage request has no owning connection"));
            if (*owner == server_connection_id) {
                auto result87 =
                    m_damageManager->push_remote_damage_request(damage->remote_damage_request);
                if (!result87)
                    return std::unexpected(std::move(result87.error()));
            } else {
                auto destination = m_clientInfo.get(*owner);
                if (!destination)
                    return std::unexpected(std::move(destination.error()));
                destination->get()->outgoingPackets.push_back(
                    std::make_shared<DamageRequestPacket>(damage->remote_damage_request));
            }
        } else if (auto damage = as<DamageNotificationPacket>(packet)) {
            auto result88 = m_damageManager->push_remote_damage_notification(
                damage->remote_damage_notification);
            if (!result88)
                return std::unexpected(std::move(result88.error()));
            for (auto const& pair : m_clientInfo) {
                if (pair.first != clientId &&
                    pair.second->needsDamageNotification(damage->remote_damage_notification))
                    pair.second->outgoingPackets.push_back(
                        std::make_shared<DamageNotificationPacket>(
                            damage->remote_damage_notification));
            }
        } else if (auto entity_interact = as<EntityInteractPacket>(packet)) {
            auto target_owner = connection_for_entity(entity_interact->interact_request.target_id);
            if (!target_owner)
                return std::unexpected(
                    WorldServerException("Interaction target has no owning connection"));
            if (*target_owner == server_connection_id) {
                auto result89 = interact(entity_interact->interact_request);
                if (!result89)
                    return std::unexpected(std::move(result89.error()));
                auto result90 = std::move(*result89).result();
                if (!result90)
                    return std::unexpected(std::move(result90.error()));
                auto interact_result = std::move(*result90);
                auto result91 = take_optional(interact_result);
                if (!result91)
                    return std::unexpected(std::move(result91.error()));
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<EntityInteractResultPacket>(std::move(*result91),
                                                                 entity_interact->request_id,
                                                                 entity_interact->interact_request
                                                                     .source_id));
            } else {
                auto result92 = m_clientInfo.get(*target_owner);
                if (!result92)
                    return std::unexpected(std::move(result92.error()));
                auto const& forward_client_info = result92->get();
                forward_client_info->outgoingPackets.push_back(entity_interact);
            }
        } else if (auto interact_result = as<EntityInteractResultPacket>(packet)) {
            auto source_owner = connection_for_entity(interact_result->source_entity_id);
            if (!source_owner)
                return std::unexpected(
                    WorldServerException("Interaction source has no owning connection"));
            auto result93 = m_clientInfo.get(*source_owner);
            if (!result93)
                return std::unexpected(std::move(result93.error()));
            auto const& forward_client_info = result93->get();
            forward_client_info->outgoingPackets.push_back(interact_result);
        } else if (auto entityCreate = as<EntityCreatePacket>(packet)) {
            auto legalEntityId = entity_id_in_space(entityCreate->entity_id, clientInfo->clientId);
            if (!legalEntityId)
                return std::unexpected(std::move(legalEntityId.error()));
            if (!*legalEntityId) {
                return std::unexpected(
                    WorldServerException::format("WorldServer received entity create packet with "
                                                 "illegal entity id {}.",
                                                 entityCreate->entity_id));
            } else {
                if (auto acquired = acquire_entity_factory(); !acquired)
                    return std::unexpected(std::move(acquired.error()));
                auto acceptEntity = [&, &world = *this]() -> std::expected<void, StarException> {
                    if (world.m_entityMap->entity(entityCreate->entity_id)) {
                        auto logged = world.root()
                                          .logger()
                                          .error("WorldServer received duplicate entity create "
                                                 "packet from client, deleting old entity {}",
                                                 entityCreate->entity_id);
                        if (!logged)
                            return std::unexpected(std::move(logged.error()));
                        if (auto result = world.removeEntity(entityCreate->entity_id, false);
                            !result)
                            return std::unexpected(std::move(result.error()));
                    }
                    auto netRules = clientInfo->clientState->netCompatibilityRules();
                    auto loaded =
                        entity_factory->net_load_entity(entityCreate->entity_type,
                                                        entityCreate->store_data, netRules);
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    auto entity = std::move(*loaded);
                    if (auto result =
                            entity->read_net_state(entityCreate->first_net_state, 0.0f, netRules);
                        !result)
                        return std::unexpected(std::move(result.error()));

                    bool published = false;
                    auto reject = [&](StarException error) -> std::expected<void, StarException> {
                        if (published)
                            world.m_entityMap->remove_entity(entity->entityId());
                        if (auto result = entity->uninit(); !result)
                            error = error.with_context(
                                Star::format("Error uninitializing rejected slave entity: {}",
                                             result.error().what()));
                        return std::unexpected(std::move(error));
                    };
                    if (auto result =
                            entity->init(world, entityCreate->entity_id, EntityMode::Slave);
                        !result)
                        return reject(std::move(result.error()));
                    if (auto result = world.m_entityMap->add_entity(entity); !result)
                        return reject(std::move(result.error()));
                    published = true;
                    if (clientInfo->interpolation_tracker.interpolation_enabled()) {
                        if (auto result = entity->enable_interpolation(
                                clientInfo->interpolation_tracker.extrapolation_hint());
                            !result)
                            return reject(std::move(result.error()));
                    }
                    return {};
                };
                if (auto accepted = acceptEntity(); !accepted) {
                    auto logged = this->root()
                                      .logger()
                                      .warn_exception(Star::format("WorldServer: rejected "
                                                                   "EntityCreate from client {}",
                                                                   clientId),
                                                      ExceptionDiagnostic(accepted.error()));
                    if (!logged)
                        return std::unexpected(std::move(logged.error()));
                }
            }
        } else if (auto entity_update_set = as<EntityUpdateSetPacket>(packet)) {
            auto const interpolation_lead_time =
                clientInfo->interpolation_tracker.interpolation_lead_time();
            auto const rules = clientInfo->clientState->netCompatibilityRules();
            auto const& deltas = entity_update_set->deltas;
            ByteArray const empty_delta;
            auto applied = m_entityMap->for_all_entities(
                [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                    auto const entity_id = entity->entityId();
                    if (connection_for_entity(entity_id) != clientId)
                        return {};
                    if constexpr (Star::DEBUG_ENABLED)
                        Star::star_assert_failed((entity->isSlave()));
                    auto const delta = deltas.find_ref(entity_id);
                    return entity->read_net_state(delta ? delta->get() : empty_delta,
                                                  interpolation_lead_time, rules);
                });
            if (!applied)
                return std::unexpected(std::move(applied.error()));
            clientInfo->pendingForward = true;
        } else if (auto entityDestroy = as<EntityDestroyPacket>(packet)) {
            if (auto entity = m_entityMap->entity(entityDestroy->entity_id)) {
                auto result103 =
                    entity->read_net_state(entityDestroy->final_net_state,
                                           clientInfo->interpolation_tracker
                                               .interpolation_lead_time(),
                                           clientInfo->clientState->netCompatibilityRules());
                if (!result103)
                    return std::unexpected(std::move(result103.error()));
                // Before destroying the entity, we should make sure that the entity is
                // using the absolute latest data, so we disable interpolation.
                auto result104 = entity->disable_interpolation();
                if (!result104)
                    return std::unexpected(std::move(result104.error()));
                auto result105 = removeEntity(entityDestroy->entity_id, entityDestroy->death);
                if (!result105)
                    return std::unexpected(std::move(result105.error()));
            }
        } else if (auto disconnectWires = as<DisconnectAllWiresPacket>(packet)) {
            auto result106 = atTile<WireEntity>(disconnectWires->entity_position);
            if (!result106)
                return std::unexpected(std::move(result106.error()));
            for (auto const& wireEntity : std::move(*result106)) {
                auto result107 = wireEntity->connections_for_node(disconnectWires->wire_node);
                if (!result107)
                    return std::unexpected(std::move(result107.error()));
                for (auto connection : std::move(*result107)) {
                    auto result108 =
                        wireEntity->remove_node_connection(disconnectWires->wire_node, connection);
                    if (!result108)
                        return std::unexpected(std::move(result108.error()));
                    auto result109 = atTile<WireEntity>(connection.entity_location);
                    if (!result109)
                        return std::unexpected(std::move(result109.error()));
                    for (auto const& connectedEntity : std::move(*result109)) {
                        auto result110 =
                            connectedEntity
                                ->remove_node_connection({.direction = other_wire_direction(
                                                              disconnectWires->wire_node.direction),
                                                          .node_index = connection.node_index},
                                                         WireConnection{.entity_location =
                                                                            disconnectWires
                                                                                ->entity_position,
                                                                        .node_index =
                                                                            disconnectWires
                                                                                ->wire_node
                                                                                .node_index});
                        if (!result110)
                            return std::unexpected(std::move(result110.error()));
                    }
                }
            }
        } else if (auto connectWire = as<ConnectWirePacket>(packet)) {
            auto result111 = atTile<WireEntity>(connectWire->input_connection.entity_location);
            if (!result111)
                return std::unexpected(std::move(result111.error()));
            for (auto const& source : std::move(*result111)) {
                auto result112 = atTile<WireEntity>(connectWire->output_connection.entity_location);
                if (!result112)
                    return std::unexpected(std::move(result112.error()));
                for (auto const& target : std::move(*result112)) {
                    auto result113 =
                        source->add_node_connection(WireNode{.direction = WireDirection::Input,
                                                             .node_index =
                                                                 connectWire->input_connection
                                                                     .node_index},
                                                    connectWire->output_connection);
                    if (!result113)
                        return std::unexpected(std::move(result113.error()));
                    auto result114 =
                        target->add_node_connection(WireNode{.direction = WireDirection::Output,
                                                             .node_index =
                                                                 connectWire->output_connection
                                                                     .node_index},
                                                    connectWire->input_connection);
                    if (!result114)
                        return std::unexpected(std::move(result114.error()));
                }
            }
        } else if (auto findUniqueEntity = as<FindUniqueEntityPacket>(packet)) {
            auto result115 = m_worldStorage->findUniqueEntity(findUniqueEntity->unique_entity_id);
            if (!result115)
                return std::unexpected(std::move(result115.error()));
            clientInfo->outgoingPackets.push_back(
                std::make_shared<FindUniqueEntityResponsePacket>(findUniqueEntity->unique_entity_id,
                                                                 std::move(*result115)));
        } else if (auto entityMessagePacket = as<EntityMessagePacket>(packet)) {
            auto rejectMessage = [&](String const& reason) -> std::expected<void, StarException> {
                auto logged =
                    root.logger()
                        .warn("WorldServer: rejecting EntityMessage '{}' from client {}: {}",
                              entityMessagePacket->message, clientId, reason);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(reason),
                                                                  entityMessagePacket->uuid));
                return {};
            };

            bool messageRejected = false;

            if (auto presentation = Player::presentation_message(entityMessagePacket->message)) {
                auto checked = Player::process_presentation_message(root, *presentation,
                                                                    entityMessagePacket->args);
                if (!checked)
                    return std::unexpected(std::move(checked.error()));
                if (*checked) {
                    auto rejected = rejectMessage(**checked);
                    if (!rejected)
                        return std::unexpected(std::move(rejected.error()));
                    continue;
                }
            } else if (entityMessagePacket->message == "warp" &&
                       !entityMessagePacket->args.empty()) {
                Json const& warpArg = entityMessagePacket->args[0];
                bool valid = false;
                if (warpArg.is_type(Json::Type::String)) {
                    auto warpString = warpArg.to_string();
                    if (!warpString)
                        return std::unexpected(std::move(warpString.error()));
                    auto warpAction = parseWarpAction(*warpString);
                    if (warpAction)
                        valid = true;
                    else {
                        auto result133 =
                            rejectMessage(Star::format("invalid warp action '{}': {}", *warpString,
                                                       warpAction.error().what()));
                        if (!result133)
                            return std::unexpected(std::move(result133.error()));
                    }
                } else {
                    auto result134 =
                        rejectMessage(Star::format("non-string warp argument of type {}",
                                                   static_cast<int>(warpArg.type())));
                    if (!result134)
                        return std::unexpected(std::move(result134.error()));
                }
                if (!valid)
                    messageRejected = true;
            } else if (entityMessagePacket->message == "queueRadioMessage" &&
                       !entityMessagePacket->args.empty()) {
                auto radio_database = this->root().radio_message_database();
                if (!radio_database)
                    return std::unexpected(std::move(radio_database.error()));
                auto validated =
                    (*radio_database)->validate_radio_message(entityMessagePacket->args[0]);
                if (!validated) {
                    auto rejected = rejectMessage(
                        Star::format("invalid radio message: {}", validated.error().what()));
                    if (!rejected)
                        return std::unexpected(std::move(rejected.error()));
                    continue;
                }
            }

            if (messageRejected)
                continue;

            std::shared_ptr<Entity> entity;
            if (std::holds_alternative<EntityId>(entityMessagePacket->entity_id))
                entity = m_entityMap->entity(std::get<EntityId>(entityMessagePacket->entity_id));
            else {
                auto result137 = loadUniqueEntity(std::get<String>(entityMessagePacket->entity_id));
                if (!result137)
                    return std::unexpected(std::move(result137.error()));
                entity = m_entityMap->entity(std::move(*result137));
            }

            if (!entity) {
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(
                                                                      String("Unknown entity")),
                                                                  entityMessagePacket->uuid));
            } else if (entity->isMaster()) {
                auto received = entity->receive_message(clientId, entityMessagePacket->message,
                                                        entityMessagePacket->args);
                if (!received)
                    return std::unexpected(std::move(received.error()));

                // A handler can reenter the world and replace this client's session.
                if (clientInfo->detached)
                    return {};

                if (*received) {
                    auto& response = **received;
                    if (std::holds_alternative<Json>(response)) {
                        clientInfo->outgoingPackets.push_back(
                            std::make_shared<EntityMessageResponsePacket>(std::get<Json>(
                                                                              std::move(response)),
                                                                          entityMessagePacket
                                                                              ->uuid));
                    } else {
                        m_entity_message_promises.insert_or_assign({clientId,
                                                                    entityMessagePacket->uuid},
                                                                   std::get<RpcPromise<Json>>(
                                                                       std::move(response)));
                    }
                } else {
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<
                            EntityMessageResponsePacket>(std::unexpected(String(
                                                             "Message not handled by entity")),
                                                         entityMessagePacket->uuid));
                }
            } else {
                auto owner = connection_for_entity(entity->entityId());
                if (!owner) {
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<
                            EntityMessageResponsePacket>(std::unexpected(String(
                                                             "Entity has no owning connection")),
                                                         entityMessagePacket->uuid));
                } else if (auto destination = m_clientInfo.value(*owner)) {
                    // Client-generated UUIDs are scoped to the requester; the owner sees a world-unique route.
                    entityMessagePacket->uuid = register_entity_reply(
                        {*owner, ClientEntityReply{clientId, entityMessagePacket->uuid}});
                    entityMessagePacket->from_connection = clientId;
                    destination->outgoingPackets.push_back(std::move(entityMessagePacket));
                } else {
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<EntityMessageResponsePacket>(std::unexpected(String(
                                                                          "Client disconnected")),
                                                                      entityMessagePacket->uuid));
                }
            }
        } else if (auto response_packet = as<EntityMessageResponsePacket>(packet)) {
            auto route = m_entity_message_responses.find(response_packet->uuid);
            if (route == m_entity_message_responses.end()) {
                auto logged =
                    root.logger().warn("EntityMessageResponse received for unknown context [{}]!",
                                       response_packet->uuid.hex());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                continue;
            }
            if (route->second.expected_sender != clientId) {
                auto logged = root.logger().warn("EntityMessageResponse received from unexpected "
                                                 "connection {} for context [{}]!",
                                                 clientId, response_packet->uuid.hex());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                continue;
            }

            auto destination = std::move(route->second.destination);
            m_entity_message_responses.erase(route);
            if (std::holds_alternative<ClientEntityReply>(destination)) {
                auto const& target = std::get<ClientEntityReply>(destination);
                if (auto requester = m_clientInfo.value(target.requester)) {
                    response_packet->uuid = target.request_uuid;
                    requester->outgoingPackets.push_back(std::move(response_packet));
                }
            } else {
                auto& keeper = std::get<RpcPromiseKeeper<Json>>(destination);
                auto settled = response_packet->response
                                   ? keeper.fulfill(*response_packet->response)
                                   : keeper.fail(response_packet->response.error());
                if (!settled)
                    return std::unexpected(std::move(settled.error()));
            }
        } else if (auto pingPacket = as<PingPacket>(packet)) {
            clientInfo->outgoingPackets.push_back(std::make_shared<PongPacket>(pingPacket->time));
        } else if (auto updateWorldProperties = as<UpdateWorldPropertiesPacket>(packet)) {
            // Kae: Properties set to null (nil from Lua) should be erased instead of lingering around
            for (auto&& pair : updateWorldProperties->updated_properties) {
                if (pair.second.is_null())
                    m_worldProperties.erase(pair.first);
                else {
                    m_worldProperties[pair.first] = pair.second;
                }
            }
            for (auto const& pair : m_clientInfo)
                pair.second->outgoingPackets.push_back(
                    std::make_shared<UpdateWorldPropertiesPacket>(
                        updateWorldProperties->updated_properties));
        } else if (auto updateWorldTemplate = as<UpdateWorldTemplatePacket>(packet)) {
            if (!clientInfo->admin)
                continue;
            // nuh-uh!

            auto result143 =
                WorldTemplate::create(this->root(), updateWorldTemplate->template_data);
            if (!result143)
                return std::unexpected(std::move(result143.error()));
            auto newWorldTemplate = std::move(*result143);
            auto result144 = setTemplate(newWorldTemplate);
            if (!result144)
                return std::unexpected(std::move(result144.error()));
            // setTemplate re-adds all clients currently, update clientInfo
            auto result145 = m_clientInfo.get(clientId);
            if (!result145)
                return std::unexpected(std::move(result145.error()));
            clientInfo = result145->get();
        } else {
            auto type_name = packet_type_name(packet->type());
            if (!type_name)
                return std::unexpected(std::move(type_name.error()));
            auto result147 =
                this->root()
                    .logger()
                    .warn("UniverseServer: Dropping unexpected {} packet from client", *type_name);
            if (!result147)
                return std::unexpected(std::move(result147.error()));
        }
    }
    return {};
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::getOutgoingPackets(ConnectionId clientId) {
    auto result148 = m_clientInfo.get(clientId);
    if (!result148)
        return std::unexpected(std::move(result148.error()));
    auto const& clientInfo = result148->get();
    if (clientInfo->subWorldId == main_client_world_id) {
        return std::move(clientInfo->outgoingPackets);
    } else {
        return List<std::shared_ptr<Packet>>{
            std::make_shared<ClientSubWorldPackets>(clientInfo->subWorldId,
                                                    std::move(clientInfo->outgoingPackets))};
    }
}

bool WorldServer::sendPacket(ConnectionId clientId, std::shared_ptr<Packet> const& packet) {
    if (auto clientInfo = m_clientInfo.find_ref(clientId)) {
        clientInfo->get()->outgoingPackets.push_back(packet);
        return true;
    }
    return false;
}

MessageResponseResult WorldServer::receive_message(ConnectionId from_connection,
                                                   String const& message, JsonArray const& args) {
    for (auto const& entry : m_scriptContexts) {
        auto response = recover_lua_script_error(
            entry.second->handle_message(message, from_connection == server_connection_id, args));
        if (!response || *response)
            return response;
    }
    return std::nullopt;
}

WorldServerFidelity WorldServer::fidelity() const {
    return m_fidelity;
}

std::expected<void, StarException> WorldServer::setFidelity(WorldServerFidelity fidelity) {
    if (m_fidelity != fidelity) {
        m_updateTimings = {};
        m_processingLimits = {};
    }
    m_fidelity = fidelity;
    auto result150 = m_serverConfig.get("fidelitySettings");
    if (!result150)
        return std::unexpected(std::move(result150.error()));
    if (!WorldServerFidelityNames)
        return std::unexpected(WorldServerFidelityNames.error());
    auto result151 = (*WorldServerFidelityNames).get_right(m_fidelity);
    if (!result151)
        return std::unexpected(std::move(result151.error()));
    auto result152 = std::move(*result150).get(result151->get());
    if (!result152)
        return std::unexpected(std::move(result152.error()));
    std::optional<std::reference_wrapper<JsonObject const>> identity;
    if (result152->type() == Json::Type::Object) {
        auto object = result152->object_ptr();
        if (!object)
            return std::unexpected(std::move(object.error()));
        identity = std::cref(**object);
    }
    if (!identity || !m_fidelityConfigIdentity ||
        std::addressof(identity->get()) != std::addressof(m_fidelityConfigIdentity->get())) {
        m_updateTimings = {};
        m_processingLimits = {};
    }
    m_fidelityConfigIdentity = identity;
    m_fidelityConfig = std::move(*result152);
    return {};
}

bool WorldServer::shouldExpire() {
    if (!m_clientInfo.empty()) {
        m_expiry_timer.reset();
        return false;
    }

    return m_expiry_timer.ready();
}

void WorldServer::set_expiry_time(float expiry_time) {
    m_expiry_timer = GameTimer(expiry_time);
}

float WorldServer::expiry_time() {
    return m_expiry_timer.remaining;
}

List<EntityId> WorldServer::entity_ids() const {
    return m_entityMap->entity_ids();
}

std::expected<void, StarException> WorldServer::update(float dt) {
    m_current_time += dt;
    ++m_currentStep;
    for (auto const& pair : m_clientInfo)
        pair.second->interpolation_tracker.update(m_current_time);

    List<WorldAction> triggeredActions;
    m_timers.filter([&triggeredActions, dt](std::pair<float, WorldAction>& timer) {
        if ((timer.first -= dt) <= 0) {
            triggeredActions.push_back(timer.second);
            return false;
        }
        return true;
    });
    for (auto const& action : triggeredActions) {
        if (!action)
            return std::unexpected(WorldServerException("Empty world timer action"));
        auto result153 = action(*this);
        if (!result153)
            return std::unexpected(std::move(result153.error()));
    }

    auto result154 = m_spawner->update(dt);
    if (!result154)
        return std::unexpected(std::move(result154.error()));

    bool const do_break_checks = m_tile_entity_break_check_timer.wrap_tick(dt) &&
                                 std::exchange(m_needs_global_break_check, false);

    List<EntityId> toRemove;
    auto result162 = m_entityMap->update_all_entities(
        [&, &world = *this](
            std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            auto result155 = entity->update(dt, world.m_currentStep);
            if (!result155)
                return std::unexpected(std::move(result155.error()));

            if (auto tileEntity = as<TileEntity>(entity)) {
                // Only do break checks on objects if all sectors the object touches
                // *and surrounding sectors* are active.  Objects that this object
                // rests on can be up to an entire sector large in any direction.
                if (do_break_checks) {
                    auto active =
                        world.regionActive(RectI::integral(tileEntity->meta_bound_box().translated(
                                                               tileEntity->position()))
                                               .padded(world_sector_size));
                    if (!active)
                        return std::unexpected(std::move(active.error()));
                    if (*active) {
                        auto broken = tileEntity->check_broken();
                        if (!broken)
                            return std::unexpected(std::move(broken.error()));
                    }
                }
                auto result159 = world.updateTileEntityTiles(tileEntity);
                if (!result159)
                    return std::unexpected(std::move(result159.error()));
            }

            auto result161 = entity->should_destroy();
            if (!result161)
                return std::unexpected(std::move(result161.error()));
            if (std::move(*result161) && entity->entityMode() == EntityMode::Master)
                toRemove.push_back(entity->entityId());
            return {};
        },
        [](std::shared_ptr<Entity> const& a, std::shared_ptr<Entity> const& b) {
            return a->entity_type() < b->entity_type();
        });
    if (!result162)
        return std::unexpected(std::move(result162.error()));

    for (auto&& pair : m_scriptContexts) {
        auto result163 = recover_lua_script_error(pair.second->update(pair.second->update_dt(dt)));
        if (!result163)
            return std::unexpected(std::move(result163.error()));
    }

    auto result164 = updateDamage(dt);
    if (!result164)
        return std::unexpected(std::move(result164.error()));
    auto result165 = shouldRunThisStep(UpdateTiming::Wiring);
    if (!result165)
        return std::unexpected(std::move(result165.error()));
    if (std::move(*result165)) {
        auto result166 = m_wireProcessor->process();
        if (!result166)
            return std::unexpected(std::move(result166.error()));
    }

    auto result167 = m_sky->update(dt);
    if (!result167)
        return std::unexpected(std::move(result167.error()));

    StringMap<List<RectI>> weatherClientWindows;
    List<RectI> client_monitoring_regions;
    for (auto const& pair : m_clientInfo) {
        auto window = pair.second->clientState->window();
        if (!window.is_empty()) {
            auto result168 = m_worldTemplate->weatherLayerAt(
                Vec2I::floor(pair.second->clientState->windowCenter()));
            if (!result168)
                return std::unexpected(std::move(result168.error()));
            if (auto layer = std::move(*result168)) {
                if (layer->get().domain) {
                    auto clippedWindow =
                        RectI(window.x_min(), std::max(window.y_min(), layer->get().minHeight),
                              window.x_max(), std::min(window.y_max(), layer->get().maxHeight));
                    if (!clippedWindow.is_empty())
                        weatherClientWindows[*layer->get().domain].push_back(clippedWindow);
                }
            }
        }
        auto result169 = pair.second->monitoringRegions(m_entityMap);
        if (!result169)
            return std::unexpected(std::move(result169.error()));
        for (auto const& region : std::move(*result169)) {
            auto result170 = m_geometry.split_rect(region);
            if (!result170)
                return std::unexpected(std::move(result170.error()));
            client_monitoring_regions.append_range(std::move(*result170));
        }
    }

    for (auto const& pair : m_weatherDomains) {
        pair.second->setClientVisibleRegions(weatherClientWindows.value(pair.first, {}));
        auto result171 = pair.second->update(dt);
        if (!result171)
            return std::unexpected(std::move(result171.error()));
        for (auto projectile : pair.second->pullNewProjectiles()) {
            auto result172 = addEntity(std::move(projectile));
            if (!result172)
                return std::unexpected(std::move(result172.error()));
        }
    }

    auto result173 = shouldRunThisStep(UpdateTiming::Liquid);
    if (!result173)
        return std::unexpected(std::move(result173.error()));
    if (std::move(*result173)) {
        auto result174 = processingLimit(ProcessingLimit::Liquid);
        if (!result174)
            return std::unexpected(std::move(result174.error()));
        m_liquid_engine->set_processing_limit(std::move(*result174));
        m_liquid_engine->set_no_processing_limit_regions(std::move(client_monitoring_regions));
        auto result175 = m_liquid_engine->update();
        if (!result175)
            return std::unexpected(std::move(result175.error()));
    }

    auto result176 = shouldRunThisStep(UpdateTiming::FallingBlocks);
    if (!result176)
        return std::unexpected(std::move(result176.error()));
    if (std::move(*result176)) {
        auto updated = m_falling_blocks_agent->update();
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    auto result178 = shouldRunThisStep(UpdateTiming::BlockDamage);
    if (!result178)
        return std::unexpected(std::move(result178.error()));
    if (auto delta = std::move(*result178)) {
        auto result179 = updateDamagedBlocks(*delta * dt);
        if (!result179)
            return std::unexpected(std::move(result179.error()));
    }

    auto result180 = shouldRunThisStep(UpdateTiming::StorageTick);
    if (!result180)
        return std::unexpected(std::move(result180.error()));
    if (auto delta = std::move(*result180)) {
        auto result181 =
            m_worldStorage->tick(*delta * this->root().timing().time_step, std::cref(m_worldId));
        if (!result181)
            return std::unexpected(std::move(result181.error()));
    }

    auto result182 = shouldRunThisStep(UpdateTiming::StorageGenerate);
    if (!result182)
        return std::unexpected(std::move(result182.error()));
    if (auto delta = std::move(*result182)) {
        auto result183 = processingLimit(ProcessingLimit::StorageGenerate);
        if (!result183)
            return std::unexpected(std::move(result183.error()));
        auto result184 =
            m_worldStorage
                ->generateQueue(std::move(*result183), [&world = *this](WorldStorage::Sector a,
                                                                        WorldStorage::Sector b) {
                    auto distanceToClosestPlayer = [&world](WorldStorage::Sector sector) {
                        Vec2F sectorCenter =
                            RectF(*world.m_worldStorage->regionForSector(sector)).center();
                        float distance = std::numeric_limits<float>::max();
                        for (auto const& pair : world.m_clientInfo) {
                            if (auto player =
                                    world.get<Player>(pair.second->clientState->playerId()))
                                distance =
                                    std::min(vmag(sectorCenter - player->position()), distance);
                        }
                        return distance;
                    };

                    return distanceToClosestPlayer(a) < distanceToClosestPlayer(b);
                });
        if (!result184)
            return std::unexpected(std::move(result184.error()));
    }

    for (EntityId entityId : toRemove) {
        auto result185 = removeEntity(entityId, true);
        if (!result185)
            return std::unexpected(std::move(result185.error()));
    }

    if (auto drained = m_entity_message_promises.drain(
            [&self = *this](std::pair<ConnectionId, Uuid> const& key,
                            std::expected<Json, String> reply) {
                // Disconnect invalidates registrations before the id can be reused.
                if (auto client = self.m_clientInfo.find(key.first);
                    client != self.m_clientInfo.end())
                    client->second->outgoingPackets.push_back(
                        std::make_shared<EntityMessageResponsePacket>(std::move(reply),
                                                                      key.second));
            });
        !drained)
        return std::unexpected(std::move(drained.error()));
    if (m_closeAttempted)
        return {};

    bool const send_remote_updates = m_entity_update_timer.wrap_tick(dt);
    std::optional<Vec2I> activeRegionPad;
    // These protocol-neutral packets are read-only after construction. Retain
    // them only through this final snapshot phase, never across simulation ticks.
    SectorSnapshotCache sectorSnapshots;
    std::shared_ptr<EntityFactory const> entity_factory;
    for (auto const& pair : m_clientInfo) {
        auto result190 = pair.second->monitoringRegions(m_entityMap);
        if (!result190)
            return std::unexpected(std::move(result190.error()));
        // Simulation, sector generation and entity removal have finished. Keep
        // this client's regions through the final activation/snapshot phase only.
        for (auto const& monitoredRegion : *result190) {
            if (!activeRegionPad) {
                auto result191 = m_serverConfig.get("playerActiveRegionPad");
                if (!result191)
                    return std::unexpected(std::move(result191.error()));
                auto result192 = json_to_vec2i(std::move(*result191));
                if (!result192)
                    return std::unexpected(std::move(result192.error()));
                activeRegionPad = std::move(*result192);
            }
            auto result193 = signalRegion(monitoredRegion.padded(*activeRegionPad));
            if (!result193)
                return std::unexpected(std::move(result193.error()));
        }
        // Dungeon activation can synchronously load tiles; ordinary activation
        // only queues future generation and refreshes sector TTLs.
        if (generating_dungeon_)
            sectorSnapshots.clear();
        auto result194 = queue_update_packets(pair.first, send_remote_updates, *result190,
                                              sectorSnapshots, entity_factory);
        if (!result194)
            return std::unexpected(std::move(result194.error()));
    }
    m_netStateCache.clear();

    for (auto& pair : m_clientInfo)
        pair.second->pendingForward = false;

    m_expiry_timer.tick(dt);

    this->root().logMap().set(Star::format("server_{}_entities", m_worldId),
                              Star::format("{} in {} sectors", m_entityMap->size(),
                                           m_tileArray->loaded_sector_count()));
    this->root().logMap().set(Star::format("server_{}_time", m_worldId),
                              Star::format("age = {:4.2f}, day = {:4.2f}/{:4.2f}s", epochTime(),
                                           timeOfDay(), dayLength()));
    this->root().logMap().set(Star::format("server_{}_active_liquid", m_worldId),
                              m_liquid_engine->active_cells());
    this->root().logMap().set(Star::format("server_{}_lua_mem", m_worldId),
                              m_luaRoot->lua_memory_usage());
    return {};
}

WorldGeometry WorldServer::geometry() const {
    return m_geometry;
}

std::uint64_t WorldServer::currentStep() const {
    return m_currentStep;
}

MaterialId WorldServer::material(Vec2I const& pos, TileLayer layer) const {
    return m_tileArray->tile(pos).material(layer);
}

MaterialHue WorldServer::materialHueShift(Vec2I const& position, TileLayer layer) const {
    auto const& tile = m_tileArray->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundHueShift : tile.backgroundHueShift;
}

ModId WorldServer::mod(Vec2I const& pos, TileLayer layer) const {
    return m_tileArray->tile(pos).mod(layer);
}

MaterialHue WorldServer::modHueShift(Vec2I const& position, TileLayer layer) const {
    auto const& tile = m_tileArray->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundModHueShift : tile.backgroundModHueShift;
}

MaterialColorVariant WorldServer::colorVariant(Vec2I const& position, TileLayer layer) const {
    auto const& tile = m_tileArray->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundColorVariant
                                          : tile.backgroundColorVariant;
}

std::shared_ptr<Entity> WorldServer::entity(EntityId entityId) const {
    return m_entityMap->entity(entityId);
}

std::expected<void, StarException> WorldServer::addEntity(std::shared_ptr<Entity> const& entity,
                                                          EntityId entityId) {
    if (!entity)
        return {};
    if (entity->maybeWorld())
        return std::unexpected(
            WorldServerException("Cannot add an entity that is already initialized"));

    auto reservedId = m_entityMap->reserve_entity_id(entityId);
    if (!reservedId)
        return std::unexpected(std::move(reservedId.error()));

    auto reject = [&](StarException error) -> std::expected<void, StarException> {
        if (auto result = entity->uninit(); !result)
            error = error.with_context(
                Star::format("Error uninitializing rejected entity: {}", result.error().what()));
        return std::unexpected(std::move(error));
    };

    if (auto result = entity->init(*this, *reservedId, EntityMode::Master); !result)
        return reject(std::move(result.error()));
    if (auto result = m_entityMap->add_entity(entity); !result)
        return reject(std::move(result.error()));

    if (auto tileEntity = as<TileEntity>(entity)) {
        if (auto result = updateTileEntityTiles(tileEntity); !result) {
            m_entityMap->remove_entity(*reservedId);
            return reject(std::move(result.error()));
        }
    }
    return {};
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::closestEntity(Vec2F const& center, float radius, EntityFilter selector) const {
    auto result200 = m_entityMap->closest_entity(center, radius, selector);
    if (!result200)
        return std::unexpected(std::move(result200.error()));
    return std::move(*result200);
}

std::expected<void, StarException> WorldServer::forAllEntities(EntityCallback callback) const {
    auto result201 = m_entityMap->for_all_entities(callback);
    if (!result201)
        return std::unexpected(std::move(result201.error()));
    return {};
}

std::expected<void, StarException> WorldServer::forEachEntity(RectF const& boundBox,
                                                              EntityCallback callback) const {
    auto result202 = m_entityMap->for_each_entity(boundBox, callback);
    if (!result202)
        return std::unexpected(std::move(result202.error()));
    return {};
}

std::expected<void, StarException> WorldServer::forEachEntityLine(Vec2F const& begin,
                                                                  Vec2F const& end,
                                                                  EntityCallback callback) const {
    auto result203 = m_entityMap->for_each_entity_line(begin, end, callback);
    if (!result203)
        return std::unexpected(std::move(result203.error()));
    return {};
}

std::expected<void, StarException>
WorldServer::forEachEntityAtTile(Vec2I const& pos, EntityCallbackOf<TileEntity> callback) const {
    auto result204 = m_entityMap->for_each_entity_at_tile(pos, callback);
    if (!result204)
        return std::unexpected(std::move(result204.error()));
    return {};
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::findEntity(RectF const& boundBox, EntityFilter entityFilter) const {
    auto result205 = m_entityMap->find_entity(boundBox, entityFilter);
    if (!result205)
        return std::unexpected(std::move(result205.error()));
    return std::move(*result205);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::findEntityLine(Vec2F const& begin, Vec2F const& end, EntityFilter entityFilter) const {
    auto result206 = m_entityMap->find_entity_line(begin, end, entityFilter);
    if (!result206)
        return std::unexpected(std::move(result206.error()));
    return std::move(*result206);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::findEntityAtTile(Vec2I const& pos, EntityFilterOf<TileEntity> entityFilter) const {
    auto result207 = m_entityMap->find_entity_at_tile(pos, entityFilter);
    if (!result207)
        return std::unexpected(std::move(result207.error()));
    return std::move(*result207);
}

std::expected<bool, StarException> WorldServer::tileIsOccupied(Vec2I const& pos, TileLayer layer,
                                                               bool includeEphemeral,
                                                               bool checkCollision) const {
    auto result208 = WorldImpl::tileIsOccupied(m_tileArray, m_entityMap, pos, layer,
                                               includeEphemeral, checkCollision);
    if (!result208)
        return std::unexpected(std::move(result208.error()));
    return std::move(*result208);
}

std::expected<CollisionKind, StarException> WorldServer::tileCollisionKind(Vec2I const& pos) const {
    return WorldImpl::tileCollisionKind(m_tileArray, m_entityMap, pos);
}

std::expected<bool, StarException> WorldServer::collision_blocks_satisfy(
    RectI const& region,
    std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate)
    const {
    return WorldImpl::collision_blocks_satisfy(
        *m_tileArray, region, m_collision_generator,
        [](Vec2I const&, ServerTile const& tile) { return tile.getCollision(); }, predicate);
}

std::expected<bool, StarException> WorldServer::isTileConnectable(Vec2I const& pos, TileLayer layer,
                                                                  bool tilesOnly) const {
    return m_tileArray->tile(pos).isConnectable(layer, tilesOnly);
}

std::expected<bool, StarException>
WorldServer::pointTileCollision(Vec2F const& point, CollisionSet const& collisionSet) const {
    return m_tileArray->tile(Vec2I(point.floor())).isColliding(collisionSet);
}

std::expected<bool, StarException>
WorldServer::lineTileCollision(Vec2F const& begin, Vec2F const& end,
                               CollisionSet const& collisionSet) const {
    return WorldImpl::line_tile_collision(m_geometry, *m_tileArray, begin, end, collisionSet);
}

std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
WorldServer::lineTileCollisionPoint(Vec2F const& begin, Vec2F const& end,
                                    CollisionSet const& collisionSet) const {
    return WorldImpl::line_tile_collision_point(m_geometry, *m_tileArray, begin, end, collisionSet);
}

std::expected<List<Vec2I>, StarException>
WorldServer::collidingTilesAlongLine(Vec2F const& begin, Vec2F const& end,
                                     CollisionSet const& collisionSet, int maxSize,
                                     bool includeEdges) const {
    return WorldImpl::colliding_tiles_along_line(m_geometry, *m_tileArray, begin, end, collisionSet,
                                                 maxSize, includeEdges);
}

std::expected<bool, StarException>
WorldServer::rectTileCollision(RectI const& region, CollisionSet const& collisionSet) const {
    auto result215 = WorldImpl::rectTileCollision(m_tileArray, region, collisionSet);
    if (!result215)
        return std::unexpected(std::move(result215.error()));
    return std::move(*result215);
}

LiquidLevel WorldServer::liquidLevel(Vec2I const& pos) const {
    return m_tileArray->tile(pos).liquid;
}

std::expected<LiquidLevel, StarException> WorldServer::liquidLevel(RectF const& region) const {
    return WorldImpl::liquid_level(*m_tileArray, region);
}

std::expected<void, StarException> WorldServer::activateLiquidRegion(RectI const& region) {
    m_liquid_engine->visit_region(region);
    return {};
}

std::expected<void, StarException> WorldServer::activateLiquidLocation(Vec2I const& location) {
    m_liquid_engine->visit_location(location);
    return {};
}

void WorldServer::request_global_break_check() {
    m_needs_global_break_check = true;
}

void WorldServer::setSpawningEnabled(bool spawning_enabled) {
    m_spawner->set_active(spawning_enabled);
}

void WorldServer::setPropertyListener(String const& propertyName, WorldPropertyListener listener) {
    m_worldPropertyListeners[propertyName] = std::move(listener);
}

std::expected<TileModificationList, StarException>
WorldServer::validTileModifications(TileModificationList const& modificationList,
                                    bool allowEntityOverlap) const {
    auto result218 = WorldImpl::splitTileModifications(this->root(), m_entityMap, modificationList,
                                                       allowEntityOverlap, m_tileGetterFunction,
                                                       [&world = *this](Vec2I pos, TileModification)
                                                           -> std::expected<bool, StarException> {
                                                           return !world.isTileProtected(pos);
                                                       });
    if (!result218)
        return std::unexpected(std::move(result218.error()));
    return std::move(*result218).first;
}

std::expected<TileModificationList, StarException>
WorldServer::applyTileModifications(TileModificationList const& modificationList,
                                    bool allowEntityOverlap) {
    auto result219 = doApplyTileModifications(modificationList, allowEntityOverlap);
    if (!result219)
        return std::unexpected(std::move(result219.error()));
    return std::move(*result219);
}

std::expected<bool, StarException>
WorldServer::forceModifyTile(Vec2I const& pos, TileModification const& modification,
                             bool allowEntityOverlap) {
    auto result220 = forceApplyTileModifications({{pos, modification}}, allowEntityOverlap);
    if (!result220)
        return std::unexpected(std::move(result220.error()));
    return std::move(*result220).empty();
}

std::expected<TileModificationList, StarException>
WorldServer::forceApplyTileModifications(TileModificationList const& modificationList,
                                         bool allowEntityOverlap) {
    auto result221 = doApplyTileModifications(modificationList, allowEntityOverlap, true);
    if (!result221)
        return std::unexpected(std::move(result221.error()));
    return std::move(*result221);
}

std::expected<bool, StarException> WorldServer::replaceTile(Vec2I const& pos,
                                                            TileModification const& modification,
                                                            TileDamage const& tileDamage) {
    if (isTileProtected(pos))
        return false;

    auto result223 = WorldImpl::validateTileReplacement(this->root(), modification);
    if (!result223)
        return std::unexpected(std::move(result223.error()));
    if (!std::move(*result223))
        return false;

    if (std::holds_alternative<PlaceMaterial>(modification)) {
        auto const& placeMaterial = std::get<PlaceMaterial>(modification);
        auto result224 = isTileConnectable(pos, placeMaterial.layer, true);
        if (!result224)
            return std::unexpected(std::move(result224.error()));
        if (!std::move(*result224))
            return false;

        if (auto tile = m_tileArray->modify_tile(pos)) {
            auto materials = root().material_database();
            if (!materials)
                return std::unexpected(std::move(materials.error()));
            std::optional<TileDamageParameters> combined;
            auto damage_parameters =
                WorldImpl::tile_damage_parameters(**materials, tile->get(), placeMaterial.layer,
                                                  tileDamage.type, combined);
            if (!damage_parameters)
                return std::unexpected(std::move(damage_parameters.error()));
            bool harvested =
                tileDamage.amount >= 0 &&
                tileDamage.harvest_level >= damage_parameters->get().required_harvest_level();
            auto damage = placeMaterial.layer == TileLayer::Foreground
                              ? tile->get().foregroundDamage
                              : tile->get().backgroundDamage;
            Vec2F drop_position = center_of_tile(pos);

            auto result226 = destroyBlock(placeMaterial.layer, pos, harvested,
                                          !tile_damage_is_penetrating(damage.damage_type()), false);
            if (!result226)
                return std::unexpected(std::move(result226.error()));
            for (auto const& drop : std::move(*result226)) {
                auto result227 =
                    ItemDrop::create_randomized_drop(this->root(), drop, drop_position);
                if (!result227)
                    return std::unexpected(std::move(result227.error()));
                auto result228 = addEntity(std::move(*result227), null_entity_id);
                if (!result228)
                    return std::unexpected(std::move(result228.error()));
            }

            return true;
        }
    }

    return false;
}

std::expected<TileModificationList, StarException>
WorldServer::replaceTiles(TileModificationList const& modificationList,
                          TileDamage const& tileDamage, bool applyDamage) {
    TileModificationList success, failures;

    if (applyDamage) {
        List<Vec2I> toDamage;
        TileLayer layer;

        for (auto pair : modificationList) {
            if (std::holds_alternative<PlaceMaterial>(pair.second)) {
                auto const& placeMaterial = std::get<PlaceMaterial>(pair.second);
                layer = placeMaterial.layer;

                if (placeMaterial.material == material(pair.first, layer)) {
                    failures.push_back(pair);
                    continue;
                }

                auto result229 = damageWouldDestroy(pair.first, layer, tileDamage);
                if (!result229)
                    return std::unexpected(std::move(result229.error()));
                if (std::move(*result229)) {
                    auto result230 = replaceTile(pair.first, pair.second, tileDamage);
                    if (!result230)
                        return std::unexpected(std::move(result230.error()));
                    if (std::move(*result230))
                        success.push_back(pair);
                    else {
                        failures.push_back(pair);
                    }
                    continue;
                }

                toDamage.push_back(pair.first);
                success.push_back(pair);
                continue;
            }

            failures.push_back(pair);
        }

        if (!toDamage.empty()) {
            auto result231 =
                damageTiles(toDamage, layer, Vec2F(), tileDamage, std::optional<EntityId>());
            if (!result231)
                return std::unexpected(std::move(result231.error()));
        }
    } else {
        for (auto pair : modificationList) {
            auto result232 = replaceTile(pair.first, pair.second, tileDamage);
            if (!result232)
                return std::unexpected(std::move(result232.error()));
            if (std::move(*result232))
                success.push_back(pair);
            else {
                failures.push_back(pair);
            }
        }
    }

    auto result233 = doApplyTileModifications(success, true, false, false);
    if (!result233)
        return std::unexpected(std::move(result233.error()));
    failures.append_range(std::move(*result233));

    for (auto pair : success) {
        auto result234 = checkEntityBreaks(RectF::with_size(Vec2F(pair.first), Vec2F(1, 1)));
        if (!result234)
            return std::unexpected(std::move(result234.error()));
        m_liquid_engine->visit_location(pair.first);
        m_falling_blocks_agent->visit_location(pair.first);
    }

    return failures;
}

std::expected<bool, StarException>
WorldServer::damageWouldDestroy(Vec2I const& pos, TileLayer layer,
                                TileDamage const& tileDamage) const {
    auto result235 =
        WorldImpl::damage_would_destroy(this->root(), *m_tileArray, pos, layer, tileDamage);
    if (!result235)
        return std::unexpected(std::move(result235.error()));
    return std::move(*result235);
}

std::expected<TileDamageResult, StarException>
WorldServer::damageTiles(List<Vec2I> const& positions, TileLayer layer, Vec2F const& sourcePosition,
                         TileDamage const& damage, std::optional<EntityId> sourceEntity) {
    Set<Vec2I> positionSet;
    for (auto const& pos : positions)
        positionSet.add(m_geometry.xwrap(pos));

    Set<std::shared_ptr<Entity>> damagedEntities;
    auto res = TileDamageResult::None;

    for (auto const& pos : positionSet) {
        if (auto tile = m_tileArray->modify_tile(pos)) {
            auto tileDamage = damage;
            if (isTileProtected(pos))
                tileDamage.type = TileDamageType::Protected;

            auto tileRes = TileDamageResult::None;
            if (layer == TileLayer::Foreground) {
                Vec2I entityDamagePos = pos;
                Set<Vec2I> damagePositionSet = Set<Vec2I>(positionSet);
                if (tile->get().rootSource) {
                    entityDamagePos = *tile->get().rootSource;
                    damagePositionSet.add(entityDamagePos);
                }

                auto result237 = m_entityMap->entities_at_tile(entityDamagePos);
                if (!result237)
                    return std::unexpected(std::move(result237.error()));
                for (auto const& entity : *result237) {
                    if (!damagedEntities.contains(entity)) {
                        Set<Vec2I> entitySpacesSet;
                        for (auto const& space : entity->spaces())
                            entitySpacesSet.add(m_geometry.xwrap(entity->tile_position() + space));

                        List<Vec2I> entityDamagePositions;
                        entityDamagePositions.reserve(
                            std::min(entitySpacesSet.size(), damagePositionSet.size()));
                        for (auto const& space : entitySpacesSet) {
                            if (damagePositionSet.contains(space))
                                entityDamagePositions.push_back(space);
                        }
                        auto result238 =
                            entity->damage_tiles(entityDamagePositions, sourcePosition, tileDamage);
                        if (!result238)
                            return std::unexpected(std::move(result238.error()));
                        bool broken = std::move(*result238);
                        if (sourceEntity.has_value() && broken) {
                            std::optional<String> name;
                            if (auto object = as<Object>(entity)) {
                                auto result239 = object->name();
                                if (!result239)
                                    return std::unexpected(std::move(result239.error()));
                                name = std::move(*result239);
                            }
                            if (!EntityTypeNames)
                                return std::unexpected(EntityTypeNames.error());
                            auto result240 = (*EntityTypeNames).get_right(entity->entity_type());
                            if (!result240)
                                return std::unexpected(std::move(result240.error()));
                            auto result241 = send_entity_message(*sourceEntity, "tileEntityBroken",
                                                                 {
                                                                     json_from_vec2i(pos),
                                                                     result240->get(),
                                                                     json_from_optional(name),
                                                                 });
                            if (!result241)
                                return std::unexpected(std::move(result241.error()));
                        }

                        if (tileDamage.type == TileDamageType::Protected)
                            tileRes = TileDamageResult::Protected;
                        else {
                            bool condition243 = static_cast<bool>(broken);
                            if (!condition243) {
                                auto result242 = entity->can_be_damaged();
                                if (!result242)
                                    return std::unexpected(std::move(result242.error()));
                                condition243 = static_cast<bool>(std::move(*result242));
                            }
                            if (condition243) {
                                tileRes = TileDamageResult::Normal;
                                damagedEntities.add(entity);
                            }
                        }
                    }
                }
            }

            // Penetrating damage should carry through to the blocks behind this
            // entity.
            if (tileRes == TileDamageResult::None || tile_damage_is_penetrating(tileDamage.type)) {
                auto materials = root().material_database();
                if (!materials)
                    return std::unexpected(std::move(materials.error()));
                std::optional<TileDamageParameters> combined;
                auto damage_parameters =
                    WorldImpl::tile_damage_parameters(**materials, tile->get(), layer,
                                                      tileDamage.type, combined);
                if (!damage_parameters)
                    return std::unexpected(std::move(damage_parameters.error()));

                if (layer == TileLayer::Foreground && is_real_material(tile->get().foreground)) {
                    if (!tile->get().rootSource || damagedEntities.empty()) {
                        tile->get().foregroundDamage.damage(damage_parameters->get(),
                                                            sourcePosition, tileDamage);

                        // if the tile is broken, send a message back to the source entity with position, layer, dungeonId, and whether the tile was harvested
                        if (sourceEntity.has_value() && tile->get().foregroundDamage.dead()) {
                            auto result246 = enum_name<tile_layer_names>(TileLayer::Foreground);
                            if (!result246)
                                return std::unexpected(std::move(result246.error()));
                            auto result247 =
                                send_entity_message(*sourceEntity, "tileBroken",
                                                    {
                                                        json_from_vec2i(pos),
                                                        String(*result246),
                                                        tile->get().foreground,
                                                        tile->get().dungeonId,
                                                        tile->get().foregroundDamage.harvested(),
                                                    });
                            if (!result247)
                                return std::unexpected(std::move(result247.error()));
                        }

                        auto result248 = queueTileDamageUpdates(pos, TileLayer::Foreground);
                        if (!result248)
                            return std::unexpected(std::move(result248.error()));
                        m_damagedBlocks.add(pos);

                        if (tileDamage.type == TileDamageType::Protected)
                            tileRes = TileDamageResult::Protected;
                        else {
                            tileRes = TileDamageResult::Normal;
                        }
                    }
                } else if (layer == TileLayer::Background &&
                           is_real_material(tile->get().background)) {
                    tile->get().backgroundDamage.damage(damage_parameters->get(), sourcePosition,
                                                        tileDamage);

                    // if the tile is broken, send a message back to the source entity with position and whether the tile was harvested
                    if (sourceEntity.has_value() && tile->get().backgroundDamage.dead()) {
                        auto result250 = enum_name<tile_layer_names>(TileLayer::Background);
                        if (!result250)
                            return std::unexpected(std::move(result250.error()));
                        auto result251 =
                            send_entity_message(*sourceEntity, "tileBroken",
                                                {
                                                    json_from_vec2i(pos),
                                                    String(*result250),
                                                    tile->get().background,
                                                    tile->get().dungeonId,
                                                    tile->get().backgroundDamage.harvested(),
                                                });
                        if (!result251)
                            return std::unexpected(std::move(result251.error()));
                    }

                    auto result252 = queueTileDamageUpdates(pos, TileLayer::Background);
                    if (!result252)
                        return std::unexpected(std::move(result252.error()));
                    m_damagedBlocks.add(pos);

                    if (tileDamage.type == TileDamageType::Protected)
                        tileRes = TileDamageResult::Protected;
                    else {
                        tileRes = TileDamageResult::Normal;
                    }
                }
            }

            res = std::max<TileDamageResult>(res, tileRes);
        }
    }

    return res;
}

DungeonId WorldServer::dungeon_id(Vec2I const& pos) const {
    return m_tileArray->tile(pos).dungeonId;
}

std::expected<bool, StarException> WorldServer::isPlayerModified(RectI const& region) const {
    auto result253 =
        m_tileArray->tile_satisfies(region,
                                    [](Vec2I const&, ServerTile const& tile)
                                        -> std::expected<bool, StarException> {
                                        return tile.dungeonId == construction_dungeon_id ||
                                               tile.dungeonId == destroyed_block_dungeon_id;
                                    });
    if (!result253)
        return std::unexpected(std::move(result253.error()));
    return std::move(*result253);
}

std::expected<ItemDescriptor, StarException>
WorldServer::collect_liquid(List<Vec2I> const& tile_positions, LiquidId liquid_id) {
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto bucket_size = load_liquid_bucket_size(**assets);
    if (!bucket_size)
        return std::unexpected(std::move(bucket_size.error()));
    if (tile_positions.empty())
        return ItemDescriptor();

    auto liquids = root().liquids_database();
    auto settings = liquids ? (*liquids)->liquid_settings(liquid_id) : std::nullopt;
    auto drop_count = settings && settings->get().item_drop ? settings->get().item_drop.count() : 0;
    auto max_units = std::numeric_limits<std::uint64_t>::max();
    if (!liquids)
        max_units = 0;
    else if (drop_count > 1)
        max_units /= drop_count;

    auto drain_tiles = [&]<bool preflight>() {
        using LiquidCopies = std::unordered_map<Vec2I, LiquidStore, ValueHash<Vec2I>>;
        std::conditional_t<preflight, LiquidCopies, std::monostate> copies;
        SmallVector<std::reference_wrapper<LiquidStore>, 8> pending_tiles;
        std::uint64_t drained_units = 0;
        float next_unit = *bucket_size;

        for (auto const& pos : tile_positions) {
            auto tile = m_tileArray->modify_tile(pos);
            if (!tile || tile->get().liquid.liquid != liquid_id || isTileProtected(pos))
                continue;

            std::reference_wrapper<LiquidStore> selected = tile->get().liquid;
            if constexpr (preflight) {
                // Duplicate and wrapped positions have to see earlier drains, including
                // drains of pending tiles. Map entries stay stable across rehashes.
                selected = copies.try_emplace(m_geometry.xwrap(pos), selected.get()).first->second;
                if (selected.get().liquid != liquid_id)
                    continue;
            }
            auto& liquid = selected.get();
            if (liquid.level >= next_unit) {
                ++drained_units;
                if constexpr (preflight) {
                    if (drained_units > max_units)
                        return drained_units;
                }
                liquid.drain(next_unit);
                next_unit = *bucket_size;
                for (auto pending : pending_tiles) {
                    auto& pending_liquid = pending.get();
                    pending_liquid.drain(pending_liquid.level);
                }
                pending_tiles.clear();
            }

            if (liquid.level > 0) {
                next_unit -= liquid.level;
                pending_tiles.push_back(selected);
            }

            if constexpr (!preflight) {
                if (!m_clientInfo.empty()) {
                    auto const sector = m_tileArray->sector_for(pos);
                    for (auto const& [_, client] : m_clientInfo) {
                        if (client->activeSectors.contains(sector))
                            client->pendingLiquidUpdates.add(pos);
                    }
                }
                m_liquid_engine->visit_location(pos);
            }
        }
        return drained_units;
    };

    // At most one bucket is counted per input position. Only an unavailable
    // payout or a drop large enough to overflow that bound needs a dry run.
    if (tile_positions.size() > max_units && drain_tiles.operator()<true>() > max_units) {
        if (!liquids)
            return std::unexpected(std::move(liquids.error()));
        return std::unexpected(WorldServerException("Liquid collection item count overflow"));
    }

    auto drained_units = drain_tiles.operator()<false>();
    if (drained_units && settings && settings->get().item_drop)
        return settings->get().item_drop.with_count(drop_count * drained_units);
    return ItemDescriptor();
}

std::expected<bool, StarException> WorldServer::place_dungeon(String const& dungeon_name,
                                                              Vec2I const& position,
                                                              std::optional<DungeonId> dungeon_id,
                                                              bool force_placement) {
    auto restore_generation =
        make_scope_exit([&world = *this, generating = std::exchange(generating_dungeon_, true),
                         protected_tiles = std::exchange(tile_protection_enabled_, false)] {
            world.tile_protection_enabled_ = protected_tiles;
            world.generating_dungeon_ = generating;
        });

    auto seed = worldTemplate()->seedFor(position[0], position[1]);
    DungeonGeneratorWorld facade(*this, true);
    auto dungeon_generator = DungeonGenerator::create(root(), dungeon_name, seed,
                                                      m_worldTemplate->threatLevel(), dungeon_id);
    if (!dungeon_generator)
        return std::unexpected(std::move(dungeon_generator.error()));
    auto generated = dungeon_generator->generate(facade, position, false, force_placement);
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    if (!*generated)
        return false;
    WorldGenerator world_generator(*this);
    for (auto tile_position : (*generated)->modified_tiles) {
        auto tile = modifyServerTile(tile_position);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (*tile) {
            auto replaced = world_generator.replace_biome_blocks((*tile)->get());
            if (!replaced)
                return std::unexpected(std::move(replaced.error()));
        }
    }

    return true;
}

std::expected<void, StarException> WorldServer::addBiomeRegion(Vec2I const& position,
                                                               String const& biomeName,
                                                               String const& subBlockSelector,
                                                               int width) {
    width = std::min(width, static_cast<int>(m_worldTemplate->size()[0]));

    auto result265 = m_worldTemplate->previewAddBiomeRegion(position, width);
    if (!result265)
        return std::unexpected(std::move(result265.error()));
    auto regions = std::move(*result265);

    if (regions.empty()) {
        auto result266 =
            this->root().logger().info("Aborting addBiomeRegion as it would have no result!");
        if (!result266)
            return std::unexpected(std::move(result266.error()));
        return {};
    }

    for (auto const& region : regions) {
        auto result267 = m_worldStorage->sectorsForRegion(region);
        if (!result267)
            return std::unexpected(std::move(result267.error()));
        for (auto sector : std::move(*result267)) {
            auto result268 = m_worldStorage->triggerTerraformSector(sector);
            if (!result268)
                return std::unexpected(std::move(result268.error()));
        }
    }

    auto result269 = m_worldTemplate->addBiomeRegion(position, biomeName, subBlockSelector, width);
    if (!result269)
        return std::unexpected(std::move(result269.error()));
    return {};
}

std::expected<void, StarException> WorldServer::expandBiomeRegion(Vec2I const& position,
                                                                  int newWidth) {
    newWidth = std::min(newWidth, static_cast<int>(m_worldTemplate->size()[0]));

    auto result270 = m_worldTemplate->previewExpandBiomeRegion(position, newWidth);
    if (!result270)
        return std::unexpected(std::move(result270.error()));
    auto regions = std::move(*result270);

    if (regions.empty()) {
        auto result271 =
            this->root().logger().info("Aborting expandBiomeRegion as it would have no result!");
        if (!result271)
            return std::unexpected(std::move(result271.error()));
        return {};
    }

    for (auto const& region : regions) {
        auto result272 = m_worldStorage->sectorsForRegion(region);
        if (!result272)
            return std::unexpected(std::move(result272.error()));
        for (auto sector : std::move(*result272)) {
            auto result273 = m_worldStorage->triggerTerraformSector(sector);
            if (!result273)
                return std::unexpected(std::move(result273.error()));
        }
    }

    auto result274 = m_worldTemplate->expandBiomeRegion(position, newWidth);
    if (!result274)
        return std::unexpected(std::move(result274.error()));
    return {};
}

std::expected<bool, StarException> WorldServer::pregenerateAddBiome(Vec2I const& position,
                                                                    int width) {
    auto result275 = m_worldTemplate->previewAddBiomeRegion(position, width);
    if (!result275)
        return std::unexpected(std::move(result275.error()));
    auto regions = std::move(*result275);

    bool generationComplete = true;
    for (auto const& region : regions) {
        bool condition277 = static_cast<bool>(generationComplete);
        if (condition277) {
            auto result276 = signalRegion(region);
            if (!result276)
                return std::unexpected(std::move(result276.error()));
            condition277 = static_cast<bool>(std::move(*result276));
        }
        generationComplete = condition277;
    }

    return generationComplete;
}

std::expected<bool, StarException> WorldServer::pregenerateExpandBiome(Vec2I const& position,
                                                                       int newWidth) {
    auto result278 = m_worldTemplate->previewExpandBiomeRegion(position, newWidth);
    if (!result278)
        return std::unexpected(std::move(result278.error()));
    auto regions = std::move(*result278);

    bool generationComplete = true;
    for (auto const& region : regions) {
        bool condition280 = static_cast<bool>(generationComplete);
        if (condition280) {
            auto result279 = signalRegion(region);
            if (!result279)
                return std::unexpected(std::move(result279.error()));
            condition280 = static_cast<bool>(std::move(*result279));
        }
        generationComplete = condition280;
    }

    return generationComplete;
}

std::expected<void, StarException> WorldServer::setLayerEnvironmentBiome(Vec2I const& position) {
    auto result281 = m_worldTemplate->worldLayout()->setLayerEnvironmentBiome(position);
    if (!result281)
        return std::unexpected(std::move(result281.error()));
    auto biomeName = std::move(*result281);

    auto result282 = m_worldTemplate->worldLayout()->toJson();
    if (!result282)
        return std::unexpected(std::move(result282.error()));
    auto layoutJson = std::move(*result282);
    for (auto const& pair : m_clientInfo)
        pair.second->outgoingPackets.push_back(
            std::make_shared<WorldLayoutUpdatePacket>(layoutJson));
    return {};
}

std::expected<void, StarException> WorldServer::set_planet_type(String const& planet_type,
                                                                String const& primary_biome_name) {
    auto old_parameters = as<TerrestrialWorldParameters>(m_worldTemplate->worldParameters());
    if (!old_parameters || old_parameters->typeName == planet_type)
        return {};

    auto parameters = std::make_shared<TerrestrialWorldParameters>(*old_parameters);
    parameters->typeName = planet_type;
    parameters->primaryBiome = primary_biome_name;
    parameters->environmentStatusEffects = {};
    parameters->terraformed = true;

    auto biomes = root().biome_database();
    if (!biomes)
        return std::unexpected(std::move(biomes.error()));
    auto weather_pool = (*biomes)->biome_weathers(primary_biome_name, m_worldTemplate->worldSeed(),
                                                  parameters->threatLevel);
    if (!weather_pool)
        return std::unexpected(std::move(weather_pool.error()));
    parameters->weatherPool = std::move(*weather_pool);

    auto sky_colors =
        (*biomes)->biome_sky_coloring(primary_biome_name, m_worldTemplate->worldSeed());
    if (!sky_colors)
        return std::unexpected(std::move(sky_colors.error()));
    parameters->skyColoring = std::move(*sky_colors);

    auto airless = (*biomes)->biome_is_airless(primary_biome_name);
    if (!airless)
        return std::unexpected(std::move(airless.error()));
    parameters->airless = *airless;

    SkyParameters sky_parameters(m_worldTemplate->sky_parameters(), parameters);
    auto sky = Sky::create(root(), sky_parameters, false);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    if (auto clock = m_sky->reference_clock())
        (*sky)->set_reference_clock(clock);
    else
        (*sky)->set_epoch_time(m_sky->epoch_time());

    auto template_update = m_worldTemplate->prepare_world_parameters(std::move(parameters));
    if (!template_update)
        return std::unexpected(std::move(template_update.error()));
    auto weather = prepare_weather_domains(template_update->weather_domains, true);
    if (!weather)
        return std::unexpected(std::move(weather.error()));

    std::pair new_planet_type(planet_type, primary_biome_name);
    std::shared_ptr<Packet> packet;
    if (!m_clientInfo.empty()) {
        auto payload = net_store_visitable_world_parameters(template_update->parameters);
        if (!payload)
            return std::unexpected(std::move(payload.error()));
        packet = std::make_shared<WorldParametersUpdatePacket>(std::move(*payload));
        for (auto const& [id, client] : m_clientInfo)
            client->outgoingPackets.reserve(client->outgoingPackets.size() + 1);
    }

    m_worldTemplate->commit_world_parameters(std::move(*template_update));
    m_worldTemplate->m_skyParameters = std::move(sky_parameters);
    m_sky = std::move(*sky);
    commit_weather_domains(std::move(*weather));
    m_newPlanetType = std::move(new_planet_type);
    for (auto const& [id, client] : m_clientInfo) {
        client->skyNetVersion = 0;
        client->outgoingPackets.push_back(packet);
    }
    return {};
}

std::expected<void, StarException> WorldServer::setWeatherIndex(std::size_t weatherIndex,
                                                                bool force) {
    auto result292 = surfaceWeather()->setWeatherIndex(weatherIndex, force);
    if (!result292)
        return std::unexpected(std::move(result292.error()));
    return {};
}

std::expected<void, StarException> WorldServer::setWeather(String const& weatherName, bool force) {
    auto result293 = surfaceWeather()->setWeather(weatherName, force);
    if (!result293)
        return std::unexpected(std::move(result293.error()));
    return {};
}

std::expected<void, StarException> WorldServer::setWeather(Vec2F const& position,
                                                           String const& weatherName, bool force) {
    auto result294 = weatherAt(position);
    if (!result294)
        return std::unexpected(std::move(result294.error()));
    auto result295 = std::move(*result294)->setWeather(weatherName, force);
    if (!result295)
        return std::unexpected(std::move(result295.error()));
    return {};
}

std::expected<StringList, StarException> WorldServer::weatherList() const {
    return surfaceWeather()->weatherList();
}

std::expected<StringList, StarException> WorldServer::weatherList(Vec2F const& position) const {
    auto result296 = weatherAt(position);
    if (!result296)
        return std::unexpected(std::move(result296.error()));
    return std::move(*result296)->weatherList();
}

std::optional<std::pair<String, String>> WorldServer::pullNewPlanetType() {
    return std::exchange(m_newPlanetType, {});
}

bool WorldServer::isTileProtected(Vec2I const& pos) const {
    if (!tile_protection_enabled_)
        return false;

    auto const& tile = m_tileArray->tile(pos);
    return protected_dungeon_ids_.contains(tile.dungeonId);
}

bool WorldServer::get_tile_protection(DungeonId dungeon_id) const {
    return protected_dungeon_ids_.contains(dungeon_id);
}

std::expected<void, StarException> WorldServer::set_tile_protection(DungeonId dungeon_id,
                                                                    bool is_protected) {
    bool updated = false;
    if (is_protected) {
        updated = protected_dungeon_ids_.add(dungeon_id);
    } else {
        updated = protected_dungeon_ids_.remove(dungeon_id);
    }

    if (updated) {
        for (auto const& pair : m_clientInfo)
            pair.second->outgoingPackets.push_back(
                std::make_shared<UpdateTileProtectionPacket>(dungeon_id, is_protected));

        auto result297 = this->root().logger().info("Protected dungeonIds for world set to {}",
                                                    protected_dungeon_ids_);
        if (!result297)
            return std::unexpected(std::move(result297.error()));
    }
    return {};
}

std::expected<std::size_t, StarException>
WorldServer::set_tile_protection(List<DungeonId> const& dungeon_ids, bool is_protected) {
    List<std::shared_ptr<Packet>> updates;
    updates.reserve(dungeon_ids.size());
    for (auto const& dungeon_id : dungeon_ids)
        if (is_protected ? protected_dungeon_ids_.add(dungeon_id)
                         : protected_dungeon_ids_.remove(dungeon_id))
            updates.push_back(
                std::make_shared<UpdateTileProtectionPacket>(dungeon_id, is_protected));

    if (updates.empty())
        return 0;

    for (auto const& pair : m_clientInfo)
        pair.second->outgoingPackets.append_range(updates);

    auto new_dungeon_ids = protected_dungeon_ids_.values();
    std::sort(new_dungeon_ids.begin(), new_dungeon_ids.end(), std::less<DungeonId>());
    auto result298 =
        this->root().logger().info("Protected dungeonIds for world set to {}", new_dungeon_ids);
    if (!result298)
        return std::unexpected(std::move(result298.error()));
    return updates.size();
}

void WorldServer::set_tile_protection_enabled(bool enabled) {
    tile_protection_enabled_ = enabled;
}

std::expected<void, StarException> WorldServer::set_dungeon_id(RectI const& tile_area,
                                                               DungeonId dungeon_id) {
    for (int x = tile_area.x_min(); x < tile_area.x_max(); ++x) {
        for (int y = tile_area.y_min(); y < tile_area.y_max(); ++y) {
            auto pos = Vec2I{x, y};
            if (auto tile = m_tileArray->modify_tile(pos)) {
                tile->get().dungeonId = dungeon_id;
                auto result299 = queueTileUpdates(pos);
                if (!result299)
                    return std::unexpected(std::move(result299.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> WorldServer::set_dungeon_gravity(DungeonId dungeon_id,
                                                                    std::optional<float> gravity) {
    std::optional<float> current = dungeon_id_gravity_.maybe(dungeon_id);
    if (gravity != current) {
        if (gravity)
            dungeon_id_gravity_[dungeon_id] = *gravity;
        else {
            dungeon_id_gravity_.remove(dungeon_id);
        }

        for (auto const& p : m_clientInfo)
            p.second->outgoingPackets.push_back(
                std::make_shared<SetDungeonGravityPacket>(dungeon_id, gravity));
    }
    return {};
}

std::expected<float, StarException> WorldServer::gravity(Vec2F const& pos) const {
    auto result300 = gravityFromTile(m_tileArray->tile(Vec2I::round(pos)));
    if (!result300)
        return std::unexpected(std::move(result300.error()));
    return std::move(*result300);
}

std::expected<float, StarException> WorldServer::gravityFromTile(ServerTile const& tile) const {
    auto result301 = m_worldTemplate->gravity();
    if (!result301)
        return std::unexpected(std::move(result301.error()));
    return dungeon_id_gravity_.maybe(tile.dungeonId).value_or(std::move(*result301));
}

bool WorldServer::is_floating_dungeon_world() const {
    return m_worldTemplate && m_worldTemplate->worldParameters() &&
           m_worldTemplate->worldParameters()->type() ==
               WorldParametersType::FloatingDungeonWorldParameters;
}

std::expected<void, StarException> WorldServer::init(bool first_time) {
    auto& root = this->root();
    auto result302 = root.assets();
    if (!result302)
        return std::unexpected(std::move(result302.error()));
    auto assets = std::move(*result302);
    auto liquids_database = root.liquids_database();
    if (!liquids_database)
        return std::unexpected(std::move(liquids_database.error()));

    auto result304 = assets->json("/worldserver.config");
    if (!result304)
        return std::unexpected(std::move(result304.error()));
    m_serverConfig = std::move(*result304);
    auto result305 = setFidelity(WorldServerFidelity::Medium);
    if (!result305)
        return std::unexpected(std::move(result305.error()));

    m_worldStorage->set_floating_dungeon_world(is_floating_dungeon_world());

    m_current_time = 0;
    m_currentStep = 0;
    generating_dungeon_ = false;
    m_geometry = WorldGeometry(m_worldTemplate->size());
    m_entityMap = m_worldStorage->entityMap();
    m_tileArray = m_worldStorage->tileArray();
    m_tileGetterFunction =
        [&world = *this](
            Vec2I pos) -> std::expected<std::reference_wrapper<ServerTile const>, StarException> {
        return std::cref(world.m_tileArray->tile(pos));
    };
    m_damageManager = std::make_shared<DamageManager>(*this, server_connection_id);
    m_wireProcessor = std::make_shared<WireProcessor>(m_worldStorage);
    auto result306 = LuaRoot::create(this->root());
    if (!result306)
        return std::unexpected(std::move(result306.error()));
    m_luaRoot = std::move(*result306);
    auto result307 = m_serverConfig.get_float("luaGcPause");
    if (!result307)
        return std::unexpected(std::move(result307.error()));
    auto result308 = m_serverConfig.get_float("luaGcStepMultiplier");
    if (!result308)
        return std::unexpected(std::move(result308.error()));
    m_luaRoot->tune_auto_garbage_collection(std::move(*result307), std::move(*result308));

    auto result309 = Sky::create(this->root(), m_worldTemplate->sky_parameters(), false);
    if (!result309)
        return std::unexpected(std::move(result309.error()));
    m_sky = std::move(*result309);

    auto result310 = assets->json("/lighting.config:intensity");
    if (!result310)
        return std::unexpected(std::move(result310.error()));
    auto result311 = m_lightIntensityCalculator.set_parameters(std::move(*result310));
    if (!result311)
        return std::unexpected(std::move(result311.error()));

    m_entity_message_responses.clear();
    m_entity_message_promises.clear();

    m_collision_generator.init(
        [&world = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return world.m_tileArray->tile({x, y}).getCollision();
        });

    auto settings = m_serverConfig.query("interpolationSettings.normal");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto normal_tracker = InterpolationTracker::create(root, *settings);
    if (!normal_tracker)
        return std::unexpected(std::move(normal_tracker.error()));
    m_entity_update_timer = GameTimer(normal_tracker->entity_update_delta());
    auto check_interval = m_serverConfig.get_float("tileEntityBreakCheckInterval");
    if (!check_interval)
        return std::unexpected(std::move(check_interval.error()));
    m_tile_entity_break_check_timer = GameTimer(*check_interval);

    auto liquid_seed = root.random().next_u64();
    auto liquid_world = LiquidWorld::create(*this);
    if (!liquid_world)
        return std::unexpected(std::move(liquid_world.error()));
    m_liquid_engine = std::make_shared<LiquidCellEngine<LiquidId>>(liquid_seed,
                                                                   (*liquids_database)
                                                                       ->liquid_engine_parameters(),
                                                                   std::move(*liquid_world));
    for (auto const& liquid_settings : (*liquids_database)->all_liquid_settings())
        m_liquid_engine->set_liquid_tick_delta(liquid_settings.id, liquid_settings.tick_delta);

    auto falling_world = FallingBlocksWorld::create(*this);
    if (!falling_world)
        return std::unexpected(std::move(falling_world.error()));
    auto falling_agent = FallingBlocksAgent::create(root, std::move(*falling_world));
    if (!falling_agent)
        return std::unexpected(std::move(falling_agent.error()));
    m_falling_blocks_agent = std::move(*falling_agent);

    // Dungeon and spawned entity scripts may query wind or weather while the
    // initial world regions are being generated, so domains must exist first.
    auto weather = prepare_weather_domains(m_worldTemplate->weatherDomains(), false);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    commit_weather_domains(std::move(*weather));

    if (auto result = setup_force_regions(); !result)
        return std::unexpected(std::move(result.error()));

    auto result318 = set_tile_protection(protected_zero_g_dungeon_id, true);
    if (!result318)
        return std::unexpected(std::move(result318.error()));

    auto initialize = [&, &world = *this]() -> std::expected<void, StarException> {
        world.m_spawner->init(std::make_shared<SpawnerWorld>(world));

        auto rnd = RandomSource(world.m_worldTemplate->worldSeed());

        if (first_time) {
            world.generating_dungeon_ = true;
            DungeonId current_dungeon_id = 0;

            auto result320 = world.m_worldTemplate->dungeons();
            if (!result320)
                return std::unexpected(std::move(result320.error()));
            for (auto const& dungeon : std::move(*result320)) {
                auto result321 = world.root().logger().info("Placing dungeon {}", dungeon.dungeon);
                if (!result321)
                    return std::unexpected(std::move(result321.error()));
                auto result322 = world.m_serverConfig.get_int("spawnDungeonRetries");
                if (!result322)
                    return std::unexpected(std::move(result322.error()));
                int retry_counter = std::move(*result322);
                while (retry_counter > 0) {
                    --retry_counter;
                    DungeonGeneratorWorld facade(world, true);
                    auto result323 = rnd.uniform_int(0, dungeon.x_variance);
                    if (!result323)
                        return std::unexpected(std::move(result323.error()));
                    Vec2I position =
                        Vec2I((dungeon.base_x + std::move(*result323)) % world.m_geometry.width(),
                              dungeon.base_height);
                    auto dungeon_generator =
                        DungeonGenerator::create(world.root(), dungeon.dungeon,
                                                 world.m_worldTemplate->worldSeed(),
                                                 world.m_worldTemplate->threatLevel(),
                                                 current_dungeon_id);
                    if (!dungeon_generator)
                        return std::unexpected(std::move(dungeon_generator.error()));
                    auto generated =
                        dungeon_generator->generate(facade, position, dungeon.blend_with_terrain,
                                                    dungeon.force);
                    if (!generated)
                        return std::unexpected(std::move(generated.error()));
                    if (auto const& result = *generated) {
                        auto const& definition = dungeon_generator->definition();
                        if (definition.is_protected()) {
                            auto result326 = world.set_tile_protection(current_dungeon_id, true);
                            if (!result326)
                                return std::unexpected(std::move(result326.error()));
                        }

                        if (auto gravity = definition.gravity())
                            world.dungeon_id_gravity_[current_dungeon_id] = *gravity;

                        if (auto breathable = definition.breathable())
                            world.dungeon_id_breathable_[current_dungeon_id] = *breathable;

                        current_dungeon_id++;

                        // floating dungeon worlds should force immediate generation (since there won't be terrain) to avoid
                        // bottlenecking "generation" of empty generation levels during loading
                        if (world.is_floating_dungeon_world()) {
                            for (auto const& region : result->bounds) {
                                auto result327 = world.generateRegion(region);
                                if (!result327)
                                    return std::unexpected(std::move(result327.error()));
                            }
                        }

                        break;
                    }
                }
            }

            world.dungeon_id_gravity_[zero_g_dungeon_id] = 0.0;
            world.dungeon_id_gravity_[protected_zero_g_dungeon_id] = 0.0;

            world.generating_dungeon_ = false;
        }

        if (world.m_adjustPlayerStart) {
            auto result328 =
                world.findPlayerStart(first_time ? std::optional<Vec2F>() : world.m_playerStart);
            if (!result328)
                return std::unexpected(std::move(result328.error()));
            world.m_playerStart = std::move(*result328);
        }

        auto result329 = world.m_serverConfig.get_int("playerStartInitialGenRadius");
        if (!result329)
            return std::unexpected(std::move(result329.error()));
        auto result330 =
            world.generateRegion(RectI::integral(RectF(world.m_playerStart, world.m_playerStart))
                                     .padded(std::move(*result329)));
        if (!result330)
            return std::unexpected(std::move(result330.error()));
        return {};
    };
    auto initialized = initialize();
    if (!initialized) {
        auto unloaded = m_worldStorage->unloadAll(true);
        if (!unloaded)
            return std::unexpected(std::move(unloaded.error()));
        return std::unexpected(
            WorldServerException("Exception encountered initializing world", initialized.error()));
    }
    return {};
}

std::expected<std::optional<unsigned>, StarException>
WorldServer::shouldRunThisStep(UpdateTiming timingConfiguration) {
    auto index = static_cast<std::size_t>(timingConfiguration);
    auto& cached = m_updateTimings[index];
    if (!cached) {
        static constexpr std::array<std::string_view, static_cast<std::size_t>(UpdateTiming::Count)>
            names{"wiringUpdate",      "liquidUpdate",     "fallingBlocksUpdate",
                  "blockDamageUpdate", "worldStorageTick", "worldStorageGenerate",
                  "environmentUpdate"};
        auto configured = m_fidelityConfig.get(names[index]);
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        auto timing = json_to_vec2u(*configured);
        if (!timing)
            return std::unexpected(std::move(timing.error()));
        cached = std::move(*timing);
    }
    if ((m_currentStep + (*cached)[1]) % (*cached)[0] == 0)
        return (*cached)[0];
    return {};
}

std::expected<std::optional<std::uint64_t>, StarException>
WorldServer::processingLimit(ProcessingLimit limitConfiguration) {
    auto index = static_cast<std::size_t>(limitConfiguration);
    auto& cached = m_processingLimits[index];
    if (!cached) {
        static constexpr std::array<std::string_view,
                                    static_cast<std::size_t>(ProcessingLimit::Count)>
            names{"liquidEngineBackgroundProcessingLimit", "worldStorageGenerationLevelLimit"};
        auto configured = m_fidelityConfig.opt_uint(names[index]);
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        cached.emplace(std::move(*configured));
    }
    return *cached;
}

std::expected<TileModificationList, StarException>
WorldServer::doApplyTileModifications(TileModificationList const& modificationList,
                                      bool allowEntityOverlap, bool ignoreTileProtection,
                                      bool updateNeighbors) {
    auto result333 = this->root().material_database();
    if (!result333)
        return std::unexpected(std::move(result333.error()));
    auto material_database = std::move(*result333);

    TileModificationList unapplied = modificationList;
    std::size_t unappliedSize = unapplied.size();
    auto it = unapplied.begin();
    while (it != unapplied.end()) {
        auto current = it++;
        Vec2I pos;
        TileModification modification;
        std::tie(pos, modification) = *current;

        if (!ignoreTileProtection && isTileProtected(pos))
            continue;

        if (std::holds_alternative<PlaceMaterial>(modification)) {
            auto const& placeMaterial = std::get<PlaceMaterial>(modification);
            bool allowTileOverlap =
                placeMaterial.collisionOverride != TileCollisionOverride::None &&
                collisionKindFromOverride(placeMaterial.collisionOverride) < CollisionKind::Dynamic;
            auto result336 =
                WorldImpl::canPlaceMaterial(this->root(), m_entityMap, pos, placeMaterial.layer,
                                            placeMaterial.material, allowEntityOverlap,
                                            allowTileOverlap, m_tileGetterFunction);
            if (!result336)
                return std::unexpected(std::move(result336.error()));
            if (!std::move(*result336))
                continue;

            auto tile = m_tileArray->modify_tile(pos);
            if (!tile)
                continue;

            if (placeMaterial.layer == TileLayer::Background) {
                tile->get().background = placeMaterial.material;
                if (placeMaterial.materialHueShift)
                    tile->get().backgroundHueShift = *placeMaterial.materialHueShift;
                else {
                    auto result337 =
                        m_worldTemplate->biome_material_hue_shift(tile->get().blockBiomeIndex,
                                                                  placeMaterial.material);
                    if (!result337)
                        return std::unexpected(std::move(result337.error()));
                    tile->get().backgroundHueShift = std::move(*result337);
                }

                tile->get().backgroundColorVariant = default_material_color_variant;
                if (tile->get().background == empty_material_id) {
                    // Remove the background mod if removing the background.
                    tile->get().backgroundMod = no_mod_id;
                } else if (tile->get().liquid.source) {
                    tile->get().liquid.pressure = 1.0f;
                    tile->get().liquid.source = false;
                }
            } else {
                tile->get().foreground = placeMaterial.material;
                if (placeMaterial.materialHueShift)
                    tile->get().foregroundHueShift = *placeMaterial.materialHueShift;
                else {
                    auto result338 =
                        m_worldTemplate->biome_material_hue_shift(tile->get().blockBiomeIndex,
                                                                  placeMaterial.material);
                    if (!result338)
                        return std::unexpected(std::move(result338.error()));
                    tile->get().foregroundHueShift = std::move(*result338);
                }

                tile->get().foregroundColorVariant = default_material_color_variant;
                CollisionKind kind;
                if (placeMaterial.collisionOverride != TileCollisionOverride::None) {
                    kind = collisionKindFromOverride(placeMaterial.collisionOverride);
                } else {
                    auto material_kind =
                        material_database->material_collision_kind(tile->get().foreground);
                    if (!material_kind)
                        return std::unexpected(std::move(material_kind.error()));
                    kind = *material_kind;
                }
                if (tile->get().update_collision(kind))
                    WorldImpl::invalidate_collision_cache(*m_tileArray,
                                                          RectI::with_size(pos, {1, 1}));
                if (tile->get().foreground == empty_material_id) {
                    // Remove the foreground mod if removing the foreground.
                    tile->get().foregroundMod = no_mod_id;
                }
                auto result340 = material_database->blocks_liquid_flow(tile->get().foreground);
                if (!result340)
                    return std::unexpected(std::move(result340.error()));
                if (std::move(*result340))
                    tile->get().liquid = LiquidStore();
            }

            tile->get().dungeonId = construction_dungeon_id;

            if (updateNeighbors) {
                auto result341 = checkEntityBreaks(RectF::with_size(Vec2F(pos), Vec2F(1, 1)));
                if (!result341)
                    return std::unexpected(std::move(result341.error()));
                m_liquid_engine->visit_location(pos);
                m_falling_blocks_agent->visit_location(pos);
            }

            auto result343 = queueTileUpdates(pos);
            if (!result343)
                return std::unexpected(std::move(result343.error()));
        } else if (std::holds_alternative<PlaceMod>(modification)) {
            auto const& placeMod = std::get<PlaceMod>(modification);
            auto result344 = WorldImpl::canPlaceMod(this->root(), pos, placeMod.layer, placeMod.mod,
                                                    m_tileGetterFunction);
            if (!result344)
                return std::unexpected(std::move(result344.error()));
            if (!std::move(*result344))
                continue;

            auto tile = m_tileArray->modify_tile(pos);
            if (!tile)
                continue;

            if (placeMod.layer == TileLayer::Background) {
                tile->get().backgroundMod = placeMod.mod;
                if (placeMod.modHueShift)
                    tile->get().backgroundModHueShift = *placeMod.modHueShift;
                else {
                    auto result345 = m_worldTemplate->biomeModHueShift(tile->get().blockBiomeIndex,
                                                                       placeMod.mod);
                    if (!result345)
                        return std::unexpected(std::move(result345.error()));
                    tile->get().backgroundModHueShift = std::move(*result345);
                }
            } else {
                tile->get().foregroundMod = placeMod.mod;
                if (placeMod.modHueShift)
                    tile->get().foregroundModHueShift = *placeMod.modHueShift;
                else {
                    auto result346 = m_worldTemplate->biomeModHueShift(tile->get().blockBiomeIndex,
                                                                       placeMod.mod);
                    if (!result346)
                        return std::unexpected(std::move(result346.error()));
                    tile->get().foregroundModHueShift = std::move(*result346);
                }
            }

            m_liquid_engine->visit_location(pos);
            auto result347 = queueTileUpdates(pos);
            if (!result347)
                return std::unexpected(std::move(result347.error()));
        } else if (std::holds_alternative<PlaceMaterialColor>(modification)) {
            auto const& placeMaterialColor = std::get<PlaceMaterialColor>(modification);
            auto result348 =
                WorldImpl::canPlaceMaterialColorVariant(this->root(), pos, placeMaterialColor.layer,
                                                        placeMaterialColor.color,
                                                        m_tileGetterFunction);
            if (!result348)
                return std::unexpected(std::move(result348.error()));
            if (!std::move(*result348))
                continue;

            auto tile = m_tileArray->modify_tile(pos);
            if (!tile)
                continue;

            if (placeMaterialColor.layer == TileLayer::Background) {
                tile->get().backgroundHueShift = 0;
                auto result349 = material_database->is_multi_color(tile->get().background);
                if (!result349)
                    return std::unexpected(std::move(result349.error()));
                if (!std::move(*result349))
                    continue;
                tile->get().backgroundColorVariant = placeMaterialColor.color;
            } else {
                tile->get().foregroundHueShift = 0;
                auto result350 = material_database->is_multi_color(tile->get().foreground);
                if (!result350)
                    return std::unexpected(std::move(result350.error()));
                if (!std::move(*result350))
                    continue;
                tile->get().foregroundColorVariant = placeMaterialColor.color;
            }

            auto result351 = queueTileUpdates(pos);
            if (!result351)
                return std::unexpected(std::move(result351.error()));
        } else if (std::holds_alternative<PlaceLiquid>(modification)) {
            auto const& plpacket = std::get<PlaceLiquid>(modification);
            auto liquids_database = this->root().liquids_database();
            if (!liquids_database)
                return std::unexpected(std::move(liquids_database.error()));
            if (!(*liquids_database)->is_valid_liquid_id(plpacket.liquid)) {
                auto result353 =
                    this->root().logger().warn("WorldServer: rejected PlaceLiquid with invalid "
                                               "liquid id {} at ({}, {})",
                                               static_cast<int>(plpacket.liquid), pos[0], pos[1]);
                if (!result353)
                    return std::unexpected(std::move(result353.error()));
                continue;
                // leave in `unapplied` so caller sees a failure
            }
            auto result354 = modifyLiquid(pos, plpacket.liquid, plpacket.liquidLevel, true);
            if (!result354)
                return std::unexpected(std::move(result354.error()));
            m_liquid_engine->visit_location(pos);
            m_falling_blocks_agent->visit_location(pos);
        }

        it = unapplied.erase(current);

        if (it == unapplied.end()) {
            // If we are at the end, but have made progress by applying at least one
            // modification, then start over at the beginning and keep trying more
            // modifications until we can't make any more progress.
            if (unapplied.size() != unappliedSize) {
                unappliedSize = unapplied.size();
                it = unapplied.begin();
            }
        }
    }

    return unapplied;
}

std::expected<void, StarException>
WorldServer::updateTileEntityTiles(std::shared_ptr<TileEntity> const& entity, bool removing,
                                   bool checkBreaks) {
    // This method of updating tile entity collision only works if each tile
    // entity's collision spaces are a subset of their normal spaces, and thus no
    // two tile entities can have collision spaces that overlap.
    // NOTE: Some entities may violate this; it's an odd thing to rely on policy
    // for and maybe we shouldn't allow tile entity configurations to specify
    // material spaces outside of their spaces

    auto const id = entity->entityId();
    auto [entry, inserted] = m_tileEntitySpaces.try_emplace(id);
    auto& spaces = entry->second;

    List<MaterialSpace> newMaterialSpaces =
        removing ? List<MaterialSpace>() : entity->material_spaces();
    List<Vec2I> newRoots = removing || entity->ephemeral() ? List<Vec2I>() : entity->roots();

    if (!removing && spaces.materials == newMaterialSpaces && spaces.roots == newRoots) {
        return {};
    }

    // Adding an entity has no old footprint to remove. On rejection, restore
    // only the fields this operation wrote, including preexisting terrain.
    struct PreviousTile {
        Vec2I position;
        MaterialId foreground;
        ModId mod;
        std::optional<Vec2I> root_source;
        CollisionKind object_collision;
    };
    bool const adding = inserted && !removing;
    SmallVector<PreviousTile, 4> previous_tiles;
    auto remember_tile = [&](Vec2I const& position, ServerTile const& tile) {
        if (adding)
            previous_tiles.emplace_back(position, tile.foreground, tile.foregroundMod,
                                        tile.rootSource, tile.objectCollision);
    };
    auto rollback = make_scope_exit([&] {
        if (!adding)
            return;
        for (auto const& previous : std::views::reverse(previous_tiles)) {
            if (auto tile = m_tileArray->modify_tile(previous.position)) {
                tile->get().foreground = previous.foreground;
                tile->get().foregroundMod = previous.mod;
                tile->get().rootSource = previous.root_source;
                if (tile->get().update_object_collision(previous.object_collision)) {
                    m_liquid_engine->visit_location(previous.position);
                    m_falling_blocks_agent->visit_location(previous.position);
                    WorldImpl::invalidate_collision_cache(*m_tileArray,
                                                          RectI::with_size(previous.position,
                                                                           {1, 1}));
                }
            }
        }
        m_tileEntitySpaces.remove(id);
    });

    auto result355 = this->root().material_database();
    if (!result355)
        return std::unexpected(std::move(result355.error()));
    auto material_database = std::move(*result355);

    // remove all old roots
    for (auto const& rootPos : spaces.roots) {
        if (auto tile = m_tileArray->modify_tile(rootPos + entity->tile_position()))
            tile->get().rootSource = {};
    }

    // remove all old material spaces
    for (auto const& materialSpace : spaces.materials) {
        Vec2I pos = materialSpace.space + entity->tile_position();

        auto tile = m_tileArray->modify_tile(pos);
        if (tile) {
            tile->get().rootSource = {};
            bool updatedTile = false;
            bool collision_changed = false;
            if (is_biome_material(materialSpace.material) ||
                tile->get().foreground == materialSpace.material) {
                // if the world is old, the materialSpace's collision may still be in the tile
                tile->get().foreground = empty_material_id;
                tile->get().foregroundMod = no_mod_id;
                updatedTile = true;
                collision_changed = tile->get().update_collision(CollisionKind::None);
            }
            if (tile->get().update_object_collision(CollisionKind::None))
                updatedTile = collision_changed = true;
            if (collision_changed) {
                m_liquid_engine->visit_location(pos);
                m_falling_blocks_agent->visit_location(pos);
                WorldImpl::invalidate_collision_cache(*m_tileArray, RectI::with_size(pos, {1, 1}));
            }
            if (updatedTile) {
                auto result357 = queueTileUpdates(pos);
                if (!result357)
                    return std::unexpected(std::move(result357.error()));
            }
        }
    }

    if (removing) {
        m_tileEntitySpaces.remove(entity->entityId());
    } else {
        // add new material spaces and update the known material spaces entry
        List<MaterialSpace> passedSpaces;
        for (auto const& materialSpace : newMaterialSpaces) {
            Vec2I pos = materialSpace.space + entity->tile_position();

            bool updatedTile = false;
            bool collision_changed = false;
            auto tile = m_tileArray->modify_tile(pos);
            if (tile) {
                auto kind = material_database->material_collision_kind(materialSpace.material);
                if (!kind)
                    return std::unexpected(std::move(kind.error()));
                remember_tile(pos, tile->get());
                if (tile->get().foreground == empty_material_id) {
                    tile->get().foreground = materialSpace.material;
                    tile->get().foregroundMod = no_mod_id;
                    updatedTile = true;
                }
                if (is_real_material(materialSpace.material))
                    tile->get().rootSource = entity->tile_position();
                passedSpaces.emplace_back(materialSpace);
                collision_changed = tile->get().update_object_collision(*kind);
                updatedTile |= collision_changed;
            }
            if (collision_changed) {
                m_liquid_engine->visit_location(pos);
                m_falling_blocks_agent->visit_location(pos);
                WorldImpl::invalidate_collision_cache(*m_tileArray, RectI::with_size(pos, {1, 1}));
            }
            if (updatedTile) {
                auto result360 = queueTileUpdates(pos);
                if (!result360)
                    return std::unexpected(std::move(result360.error()));
            }
        }
        spaces.materials = std::move(passedSpaces);

        // add new roots and update known roots entry
        for (auto const& rootPos : newRoots) {
            Vec2I const pos = rootPos + entity->tile_position();
            if (auto tile = m_tileArray->modify_tile(pos)) {
                remember_tile(pos, tile->get());
                tile->get().rootSource = entity->tile_position();
            }
        }
        spaces.roots = std::move(newRoots);
    }

    // check whether we've broken any other nearby entities
    if (checkBreaks) {
        auto result361 = checkEntityBreaks(entity->meta_bound_box().translated(entity->position()));
        if (!result361)
            return std::unexpected(std::move(result361.error()));
    }
    rollback.release();
    return {};
}

ConnectionId WorldServer::connection() const {
    return server_connection_id;
}

std::expected<bool, StarException> WorldServer::signalRegion(RectI const& region) {
    auto result362 = m_worldStorage->sectorsForRegion(region);
    if (!result362)
        return std::unexpected(std::move(result362.error()));
    auto sectors = std::move(*result362);
    if (generating_dungeon_) {
        // When generating a dungeon, all sector activations should immediately
        // load whatever is available and make the sector active for writing, but
        // should trigger no generation (for world generation speed).
        for (auto const& sector : sectors) {
            auto result363 = m_worldStorage->loadSector(sector);
            if (!result363)
                return std::unexpected(std::move(result363.error()));
        }
    } else {
        for (auto const& sector : sectors) {
            auto result364 = m_worldStorage->queueSectorActivation(sector);
            if (!result364)
                return std::unexpected(std::move(result364.error()));
        }
    }
    for (auto const& sector : sectors) {
        if (!m_worldStorage->sectorActive(sector))
            return false;
    }
    return true;
}

std::expected<void, StarException> WorldServer::generateRegion(RectI const& region) {
    auto result365 = m_worldStorage->sectorsForRegion(region);
    if (!result365)
        return std::unexpected(std::move(result365.error()));
    for (auto sector : std::move(*result365)) {
        auto result366 = m_worldStorage->activateSector(sector);
        if (!result366)
            return std::unexpected(std::move(result366.error()));
    }
    return {};
}

std::expected<bool, StarException> WorldServer::regionActive(RectI const& region) {
    auto result367 = m_worldStorage->sectorsForRegion(region);
    if (!result367)
        return std::unexpected(std::move(result367.error()));
    for (auto const& sector : std::move(*result367)) {
        if (!m_worldStorage->sectorActive(sector))
            return false;
    }
    return true;
}

std::shared_ptr<WorldServer::ScriptComponent>
WorldServer::scriptContext(String const& contextName) {
    if (auto context = m_scriptContexts.find_ref(contextName))
        return context->get();
    else
        return {};
}

std::expected<RpcPromise<Vec2I>, StarException>
WorldServer::enqueue_placement(List<BiomeItemDistribution> distributions,
                               std::optional<DungeonId> id) {
    return m_worldStorage->enqueue_placement(std::move(distributions), id);
}

std::expected<std::reference_wrapper<ServerTile const>, StarException>
WorldServer::getServerTile(Vec2I const& position, bool withSignal) {
    if (withSignal) {
        auto result368 = signalRegion(RectI::with_size(position, {1, 1}));
        if (!result368)
            return std::unexpected(std::move(result368.error()));
    }

    return std::cref(m_tileArray->tile(position));
}

std::expected<std::optional<std::reference_wrapper<ServerTile>>, StarException>
WorldServer::modifyServerTile(Vec2I const& position, bool withSignal) {
    if (withSignal) {
        auto result369 = signalRegion(RectI::with_size(position, {1, 1}));
        if (!result369)
            return std::unexpected(std::move(result369.error()));
    }

    auto tile = m_tileArray->modify_tile(position);
    if (tile) {
        // A mutable borrow escapes here, so invalidate before the unknown edit.
        WorldImpl::invalidate_collision_cache(*m_tileArray, RectI::with_size(position, {1, 1}));
        m_liquid_engine->visit_location(position);
        auto result371 = queueTileUpdates(position);
        if (!result371)
            return std::unexpected(std::move(result371.error()));
    }
    return tile;
}

std::expected<EntityId, StarException> WorldServer::loadUniqueEntity(String const& uniqueId) {
    auto result372 = m_worldStorage->loadUniqueEntity(uniqueId);
    if (!result372)
        return std::unexpected(std::move(result372.error()));
    return std::move(*result372);
}

std::shared_ptr<WorldTemplate> WorldServer::worldTemplate() const {
    return m_worldTemplate;
}

std::shared_ptr<Sky> WorldServer::sky() const {
    return m_sky;
}

std::expected<void, StarException> WorldServer::modifyLiquid(Vec2I const& pos, LiquidId liquid,
                                                             float quantity, bool additive) {
    if (liquid == empty_liquid_id)
        quantity = 0;

    if (auto tile = m_tileArray->modify_tile(pos)) {
        auto result373 = this->root().material_database();
        if (!result373)
            return std::unexpected(std::move(result373.error()));
        auto material_database = std::move(*result373);
        bool condition375 = static_cast<bool>(tile->get().foreground == empty_material_id);
        if (!condition375) {
            auto result374 = material_database->material_collision_kind(tile->get().foreground);
            if (!result374)
                return std::unexpected(std::move(result374.error()));
            condition375 = static_cast<bool>(!is_solid_colliding(std::move(*result374)));
        }
        if (condition375) {
            if (additive && liquid == tile->get().liquid.liquid)
                quantity += tile->get().liquid.level;

            auto result376 = setLiquid(pos, liquid, quantity, tile->get().liquid.pressure);
            if (!result376)
                return std::unexpected(std::move(result376.error()));
            m_liquid_engine->visit_location(pos);
        }
    }
    return {};
}

std::expected<void, StarException> WorldServer::setLiquid(Vec2I const& pos, LiquidId liquid,
                                                          float level, float pressure) {
    if (auto tile = m_tileArray->modify_tile(pos)) {
        if (liquid == empty_liquid_id)
            level = 0;

        if (tile->get().liquid.update(liquid, level, pressure) && !m_clientInfo.empty()) {
            auto const sector = m_tileArray->sector_for(pos);
            for (auto const& [_, client] : m_clientInfo) {
                if (client->activeSectors.contains(sector))
                    client->pendingLiquidUpdates.add(pos);
            }
        }
    }
    return {};
}

std::expected<List<ItemDescriptor>, StarException>
WorldServer::destroyBlock(TileLayer layer, Vec2I const& pos, bool genItems, bool destroyModFirst,
                          bool updateNeighbors) {
    auto result378 = this->root().material_database();
    if (!result378)
        return std::unexpected(std::move(result378.error()));
    auto material_database = std::move(*result378);

    auto tile = m_tileArray->modify_tile(pos);
    if (!tile)
        return {};

    List<ItemDescriptor> drops;

    if (layer == TileLayer::Background) {
        bool condition380 =
            static_cast<bool>(is_real_mod(tile->get().backgroundMod) && destroyModFirst);
        if (condition380) {
            auto result379 = material_database->mod_breaks_with_tile(tile->get().backgroundMod);
            if (!result379)
                return std::unexpected(std::move(result379.error()));
            condition380 = static_cast<bool>(!std::move(*result379));
        }
        if (condition380) {
            if (genItems) {
                auto result381 = material_database->mod_item_drop(tile->get().backgroundMod);
                if (!result381)
                    return std::unexpected(std::move(result381.error()));
                if (auto drop = std::move(*result381))
                    drops.push_back(drop);
            }
            tile->get().backgroundMod = no_mod_id;
        } else {
            if (genItems) {
                auto result382 = material_database->material_item_drop(tile->get().background);
                if (!result382)
                    return std::unexpected(std::move(result382.error()));
                if (auto drop = std::move(*result382))
                    drops.push_back(drop);
                auto result383 = material_database->mod_item_drop(tile->get().backgroundMod);
                if (!result383)
                    return std::unexpected(std::move(result383.error()));
                if (auto drop = std::move(*result383))
                    drops.push_back(drop);
            }
            tile->get().background = empty_material_id;
            tile->get().backgroundColorVariant = default_material_color_variant;
            tile->get().backgroundHueShift = 0;
            tile->get().backgroundMod = no_mod_id;
        }

        tile->get().backgroundDamage.reset();
    } else {
        bool condition385 =
            static_cast<bool>(is_real_mod(tile->get().foregroundMod) && destroyModFirst);
        if (condition385) {
            auto result384 = material_database->mod_breaks_with_tile(tile->get().foregroundMod);
            if (!result384)
                return std::unexpected(std::move(result384.error()));
            condition385 = static_cast<bool>(!std::move(*result384));
        }
        if (condition385) {
            if (genItems) {
                auto result386 = material_database->mod_item_drop(tile->get().foregroundMod);
                if (!result386)
                    return std::unexpected(std::move(result386.error()));
                if (auto drop = std::move(*result386))
                    drops.push_back(drop);
            }
            tile->get().foregroundMod = no_mod_id;
        } else {
            if (genItems) {
                auto result387 = material_database->material_item_drop(tile->get().foreground);
                if (!result387)
                    return std::unexpected(std::move(result387.error()));
                if (auto drop = std::move(*result387))
                    drops.push_back(drop);
                auto result388 = material_database->mod_item_drop(tile->get().foregroundMod);
                if (!result388)
                    return std::unexpected(std::move(result388.error()));
                if (auto drop = std::move(*result388))
                    drops.push_back(drop);
            }
            tile->get().foreground = empty_material_id;
            tile->get().foregroundColorVariant = default_material_color_variant;
            tile->get().foregroundHueShift = 0;
            tile->get().foregroundMod = no_mod_id;
            if (tile->get().update_collision(CollisionKind::None))
                WorldImpl::invalidate_collision_cache(*m_tileArray, RectI::with_size(pos, {1, 1}));
        }

        tile->get().foregroundDamage.reset();
    }

    if (tile->get().background == empty_material_id &&
        tile->get().foreground == empty_material_id) {
        auto result390 = m_worldTemplate->blockInfo(pos[0], pos[1]);
        if (!result390)
            return std::unexpected(std::move(result390.error()));
        auto blockInfo = std::move(*result390);
        if (blockInfo.oceanLiquid != empty_liquid_id && !blockInfo.encloseLiquids &&
            pos[1] < blockInfo.oceanLiquidLevel)
            tile->get().liquid =
                LiquidStore::endless(blockInfo.oceanLiquid, blockInfo.oceanLiquidLevel - pos[1]);
    }

    tile->get().dungeonId = destroyed_block_dungeon_id;

    if (updateNeighbors) {
        auto result391 = checkEntityBreaks(RectF::with_size(Vec2F(pos), Vec2F(1, 1)));
        if (!result391)
            return std::unexpected(std::move(result391.error()));
        m_liquid_engine->visit_location(pos);
        m_falling_blocks_agent->visit_location(pos);
    }
    auto result392 = queueTileUpdates(pos);
    if (!result392)
        return std::unexpected(std::move(result392.error()));
    auto result393 = queueTileDamageUpdates(pos, layer);
    if (!result393)
        return std::unexpected(std::move(result393.error()));

    return drops;
}

std::expected<void, StarException> WorldServer::queue_update_packets(
    ConnectionId client_id, bool send_remote_updates, List<RectI> const& monitoring_regions,
    SectorSnapshotCache& sector_snapshots, std::shared_ptr<EntityFactory const>& entity_factory) {
    auto result394 = m_clientInfo.get(client_id);
    if (!result394)
        return std::unexpected(std::move(result394.error()));
    auto const& clientInfo = result394->get();
    clientInfo->outgoingPackets.push_back(std::make_shared<StepUpdatePacket>(m_current_time));

    std::optional<String> weatherDomain;
    auto clientWindow = clientInfo->clientState->window();
    if (clientWindow.is_empty()) {
        weatherDomain = clientInfo->weatherDomain;
    } else {
        auto result395 =
            m_worldTemplate->weatherLayerAt(Vec2I::floor(clientInfo->clientState->windowCenter()));
        if (!result395)
            return std::unexpected(std::move(result395.error()));
        if (auto layer = std::move(*result395)) {
            weatherDomain = layer->get().domain;
        }
    }
    bool weatherDomainChanged = weatherDomain != clientInfo->weatherDomain;
    if (weatherDomainChanged) {
        clientInfo->weatherDomain = weatherDomain;
        clientInfo->weatherNetVersion = 0;
    }

    auto result397 = shouldRunThisStep(UpdateTiming::Environment);
    if (!result397)
        return std::unexpected(std::move(result397.error()));
    if (std::move(*result397) || weatherDomainChanged) {
        ByteArray skyDelta;
        auto result398 = m_sky->write_update(clientInfo->skyNetVersion,
                                             clientInfo->clientState->netCompatibilityRules());
        if (!result398)
            return std::unexpected(std::move(result398.error()));
        std::tie(skyDelta, clientInfo->skyNetVersion) = std::move(*result398);

        ByteArray weatherDelta;
        auto result399 = weatherForDomain(clientInfo->weatherDomain)
                             ->writeUpdate(clientInfo->weatherNetVersion,
                                           clientInfo->clientState->netCompatibilityRules());
        if (!result399)
            return std::unexpected(std::move(result399.error()));
        std::tie(weatherDelta, clientInfo->weatherNetVersion) = std::move(*result399);

        if (!skyDelta.empty() || !weatherDelta.empty())
            clientInfo->outgoingPackets.push_back(
                std::make_shared<EnvironmentUpdatePacket>(std::move(skyDelta),
                                                          std::move(weatherDelta)));
    }

    for (auto sector : clientInfo->pendingSectors.values()) {
        if (!m_worldStorage->sectorActive(sector))
            continue;

        auto snapshot = sector_snapshots.find(sector);
        if (snapshot == sector_snapshots.end()) {
            auto tileArrayUpdate = std::make_shared<TileArrayUpdatePacket>();
            auto sectorTiles = m_tileArray->sector_region(sector);
            tileArrayUpdate->min = sectorTiles.min();
            auto resized =
                tileArrayUpdate->array.set_size(Vec2S(sectorTiles.width(), sectorTiles.height()));
            if (!resized)
                return std::unexpected(std::move(resized.error()));
            for (int x = sectorTiles.x_min(); x < sectorTiles.x_max(); ++x) {
                for (int y = sectorTiles.y_min(); y < sectorTiles.y_max(); ++y) {
                    auto result400 =
                        writeNetTile({x, y}, tileArrayUpdate->array(x - sectorTiles.x_min(),
                                                                    y - sectorTiles.y_min()));
                    if (!result400)
                        return std::unexpected(std::move(result400.error()));
                }
            }
            snapshot = sector_snapshots.insert(sector, std::move(tileArrayUpdate)).first;
        }

        clientInfo->outgoingPackets.push_back(snapshot->second);
        clientInfo->pendingSectors.remove(sector);
    }

    for (auto pos : clientInfo->pendingTileUpdates) {
        auto tileUpdate = std::make_shared<TileUpdatePacket>();
        tileUpdate->position = pos;
        auto result401 = writeNetTile(pos, tileUpdate->tile);
        if (!result401)
            return std::unexpected(std::move(result401.error()));

        clientInfo->outgoingPackets.push_back(tileUpdate);
    }
    clientInfo->pendingTileUpdates.clear();

    for (auto pair : clientInfo->pendingTileDamageUpdates) {
        auto tile = m_tileArray->tile(pair.first);
        if (pair.second == TileLayer::Foreground)
            clientInfo->outgoingPackets.push_back(
                std::make_shared<TileDamageUpdatePacket>(pair.first, TileLayer::Foreground,
                                                         tile.foregroundDamage));
        else {
            clientInfo->outgoingPackets.push_back(
                std::make_shared<TileDamageUpdatePacket>(pair.first, TileLayer::Background,
                                                         tile.backgroundDamage));
        }
    }
    clientInfo->pendingTileDamageUpdates.clear();

    for (auto pos : clientInfo->pendingLiquidUpdates) {
        auto const& tile = m_tileArray->tile(pos);
        clientInfo->outgoingPackets.push_back(
            std::make_shared<TileLiquidUpdatePacket>(pos, tile.liquid.net_update()));
    }
    clientInfo->pendingLiquidUpdates.clear();

    HashSet<std::shared_ptr<Entity>> monitoredEntities;
    for (auto const& monitoredRegion : monitoring_regions) {
        auto collected = m_entityMap->for_each_entity(RectF(monitoredRegion),
                                                      [&](std::shared_ptr<Entity> const& entity)
                                                          -> std::expected<void, StarException> {
                                                          monitoredEntities.add(entity);
                                                          return {};
                                                      });
        if (!collected)
            return std::unexpected(std::move(collected.error()));
    }

    auto outOfMonitoredRegionsEntities =
        HashSet<EntityId>::from(clientInfo->clientSlavesNetVersion.keys());
    for (auto const& monitoredEntity : monitoredEntities)
        outOfMonitoredRegionsEntities.remove(monitoredEntity->entityId());
    for (auto entityId : outOfMonitoredRegionsEntities) {
        clientInfo->outgoingPackets.push_back(
            std::make_shared<EntityDestroyPacket>(entityId, ByteArray(), false));
        clientInfo->clientSlavesNetVersion.remove(entityId);
    }

    HashMap<ConnectionId, std::shared_ptr<EntityUpdateSetPacket>> updateSetPackets;
    if (send_remote_updates || clientInfo->local) {
        auto result405 =
            updateSetPackets.add(server_connection_id,
                                 std::make_shared<EntityUpdateSetPacket>(server_connection_id));
        if (!result405)
            return std::unexpected(std::move(result405.error()));
    }
    for (auto const& p : m_clientInfo) {
        if (p.first != client_id && p.second->pendingForward) {
            auto result406 =
                updateSetPackets.add(p.first, std::make_shared<EntityUpdateSetPacket>(p.first));
            if (!result406)
                return std::unexpected(std::move(result406.error()));
        }
    }

    auto netRules = clientInfo->clientState->netCompatibilityRules();
    for (auto const& monitoredEntity : monitoredEntities) {
        EntityId entityId = monitoredEntity->entityId();
        auto owner = connection_for_entity(entityId);
        if (owner && *owner != client_id) {
            if (auto version = clientInfo->clientSlavesNetVersion.find_ref(entityId)) {
                if (auto updateSetPacket = updateSetPackets.value(*owner)) {
                    auto pair = std::make_pair(entityId, version->get());
                    auto& cache = m_netStateCache[netRules];
                    auto i = cache.find(pair);
                    if (i == cache.end()) {
                        auto result407 = monitoredEntity->write_net_state(version->get(), netRules);
                        if (!result407)
                            return std::unexpected(std::move(result407.error()));
                        i = cache.insert(pair, std::move(*result407)).first;
                    }
                    const auto& netState = i->second;
                    if (!netState.first.empty())
                        updateSetPacket->deltas[entityId] = netState.first;
                    version->get() = netState.second;
                }
            } else if (!monitoredEntity->master_only()) {
                if (!entity_factory) {
                    auto loaded = root().entity_factory();
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    entity_factory = std::move(*loaded);
                }

                // Keep the historical full-state write before the create-store write.
                // Neither may mark the entity known until its create packet is ready.
                auto first_state = monitoredEntity->write_net_state(0, netRules);
                if (!first_state)
                    return std::unexpected(std::move(first_state.error()));
                auto store = entity_factory->net_store_entity(monitoredEntity, netRules);
                if (!store)
                    return std::unexpected(std::move(store.error()));
                auto create =
                    std::make_shared<EntityCreatePacket>(monitoredEntity->entity_type(),
                                                         std::move(*store),
                                                         std::move(first_state->first), entityId);
                auto registered =
                    clientInfo->clientSlavesNetVersion.add(entityId, first_state->second);
                if (!registered)
                    return std::unexpected(std::move(registered.error()));
                auto rollback =
                    make_scope_exit([&] { clientInfo->clientSlavesNetVersion.remove(entityId); });
                clientInfo->outgoingPackets.push_back(std::move(create));
                rollback.release();
            }
        }
    }

    for (auto&& p : updateSetPackets)
        clientInfo->outgoingPackets.push_back(std::move(p.second));
    return {};
}

std::expected<void, StarException> WorldServer::updateDamage(float dt) {
    auto result411 = m_damageManager->update(dt);
    if (!result411)
        return std::unexpected(std::move(result411.error()));

    // Do nothing with damage notifications at the moment.
    m_damageManager->pull_pending_notifications();

    for (auto& remoteHitRequest : m_damageManager->pull_remote_hit_requests()) {
        auto owner = remoteHitRequest.destination_connection();
        if (!owner)
            return std::unexpected(WorldServerException("Hit request has no owning connection"));
        auto destination = m_clientInfo.get(*owner);
        if (!destination)
            return std::unexpected(std::move(destination.error()));
        destination->get()->outgoingPackets.push_back(
            std::make_shared<HitRequestPacket>(std::move(remoteHitRequest)));
    }

    for (auto& remoteDamageRequest : m_damageManager->pull_remote_damage_requests()) {
        auto owner = remoteDamageRequest.destination_connection();
        if (!owner)
            return std::unexpected(WorldServerException("Damage request has no owning connection"));
        auto destination = m_clientInfo.get(*owner);
        if (!destination)
            return std::unexpected(std::move(destination.error()));
        destination->get()->outgoingPackets.push_back(
            std::make_shared<DamageRequestPacket>(std::move(remoteDamageRequest)));
    }

    for (auto const& remoteDamageNotification :
         m_damageManager->pull_remote_damage_notifications()) {
        for (auto const& pair : m_clientInfo) {
            if (pair.second->needsDamageNotification(remoteDamageNotification))
                pair.second->outgoingPackets.push_back(
                    std::make_shared<DamageNotificationPacket>(remoteDamageNotification));
        }
    }
    return {};
}

std::expected<void, StarException> WorldServer::sync() {
    auto result412 = writeMetadata();
    if (!result412)
        return std::unexpected(std::move(result412.error()));
    auto result413 = m_worldStorage->sync();
    if (!result413)
        return std::unexpected(std::move(result413.error()));
    return {};
}

std::expected<void, StarException> WorldServer::unloadAll(bool force) {
    auto result414 = m_worldStorage->unloadAll(force);
    if (!result414)
        return std::unexpected(std::move(result414.error()));
    return {};
}

std::expected<WorldChunks, StarException> WorldServer::readChunks() {
    auto result415 = writeMetadata();
    if (!result415)
        return std::unexpected(std::move(result415.error()));
    return m_worldStorage->readChunks();
}

std::expected<void, StarException> WorldServer::updateDamagedBlocks(float dt) {
    auto materials = root().material_database();
    if (!materials)
        return std::unexpected(std::move(materials.error()));

    auto recover_damage = [&materials,
                           dt](WorldTile const& tile, TileLayer layer,
                               TileDamageStatus& damage) -> std::expected<void, StarException> {
        if (!is_real_material(tile.material(layer))) {
            damage.reset();
            return {};
        }
        std::optional<TileDamageParameters> combined;
        auto parameters = WorldImpl::tile_damage_parameters(**materials, tile, layer,
                                                            damage.damage_type(), combined);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        damage.recover(parameters->get(), dt);
        return {};
    };

    for (auto pos : m_damagedBlocks.values()) {
        auto tile = m_tileArray->modify_tile(pos);
        if (!tile) {
            m_damagedBlocks.remove(pos);
            continue;
        }

        Vec2F drop_position = center_of_tile(pos);
        if (tile->get().foregroundDamage.dead()) {
            bool harvested = tile->get().foregroundDamage.harvested();
            auto result417 = destroyBlock(TileLayer::Foreground, pos, harvested,
                                          !tile_damage_is_penetrating(
                                              tile->get().foregroundDamage.damage_type()),
                                          true);
            if (!result417)
                return std::unexpected(std::move(result417.error()));
            for (auto const& drop : std::move(*result417)) {
                auto result418 =
                    ItemDrop::create_randomized_drop(this->root(), drop, drop_position);
                if (!result418)
                    return std::unexpected(std::move(result418.error()));
                auto result419 = addEntity(std::move(*result418), null_entity_id);
                if (!result419)
                    return std::unexpected(std::move(result419.error()));
            }
        } else if (tile->get().foregroundDamage.damaged()) {
            auto recovered =
                recover_damage(tile->get(), TileLayer::Foreground, tile->get().foregroundDamage);
            if (!recovered)
                return std::unexpected(std::move(recovered.error()));

            auto result426 = queueTileDamageUpdates(pos, TileLayer::Foreground);
            if (!result426)
                return std::unexpected(std::move(result426.error()));
        }

        if (tile->get().backgroundDamage.dead()) {
            bool harvested = tile->get().backgroundDamage.harvested();
            auto result427 = destroyBlock(TileLayer::Background, pos, harvested,
                                          !tile_damage_is_penetrating(
                                              tile->get().backgroundDamage.damage_type()),
                                          true);
            if (!result427)
                return std::unexpected(std::move(result427.error()));
            for (auto const& drop : std::move(*result427)) {
                auto result428 =
                    ItemDrop::create_randomized_drop(this->root(), drop, drop_position);
                if (!result428)
                    return std::unexpected(std::move(result428.error()));
                auto result429 = addEntity(std::move(*result428), null_entity_id);
                if (!result429)
                    return std::unexpected(std::move(result429.error()));
            }
        } else if (tile->get().backgroundDamage.damaged()) {
            auto recovered =
                recover_damage(tile->get(), TileLayer::Background, tile->get().backgroundDamage);
            if (!recovered)
                return std::unexpected(std::move(recovered.error()));

            auto result436 = queueTileDamageUpdates(pos, TileLayer::Background);
            if (!result436)
                return std::unexpected(std::move(result436.error()));
        }

        if (tile->get().backgroundDamage.healthy() && tile->get().foregroundDamage.healthy())
            m_damagedBlocks.remove(pos);
    }
    return {};
}

std::expected<void, StarException> WorldServer::checkEntityBreaks(RectF const& rect) {
    auto result437 = m_entityMap->query<TileEntity>(rect);
    if (!result437)
        return std::unexpected(std::move(result437.error()));
    for (auto const& tileEntity : std::move(*result437)) {
        auto result438 = tileEntity->check_broken();
        if (!result438)
            return std::unexpected(std::move(result438.error()));
    }
    return {};
}

std::expected<void, StarException> WorldServer::queueTileUpdates(Vec2I const& pos) {
    for (auto const& pair : m_clientInfo) {
        if (pair.second->activeSectors.contains(m_tileArray->sector_for(pos)))
            pair.second->pendingTileUpdates.add(pos);
    }
    return {};
}

std::expected<void, StarException> WorldServer::queueTileDamageUpdates(Vec2I const& pos,
                                                                       TileLayer layer) {
    for (auto const& pair : m_clientInfo) {
        if (pair.second->activeSectors.contains(m_tileArray->sector_for(pos)))
            pair.second->pendingTileDamageUpdates.add({pos, layer});
    }
    return {};
}

std::expected<void, StarException> WorldServer::writeNetTile(Vec2I const& pos,
                                                             NetTile& netTile) const {
    auto const& tile = m_tileArray->tile(pos);
    netTile.foreground = tile.foreground;
    netTile.foregroundHueShift = tile.foregroundHueShift;
    netTile.foregroundColorVariant = tile.foregroundColorVariant;
    netTile.foregroundMod = tile.foregroundMod;
    netTile.foregroundModHueShift = tile.foregroundModHueShift;
    netTile.background = tile.background;
    netTile.backgroundHueShift = tile.backgroundHueShift;
    netTile.backgroundColorVariant = tile.backgroundColorVariant;
    netTile.backgroundMod = tile.backgroundMod;
    netTile.backgroundModHueShift = tile.backgroundModHueShift;
    netTile.liquid = tile.liquid.net_update();
    netTile.collision = tile.getCollision();
    netTile.blockBiomeIndex = tile.blockBiomeIndex;
    netTile.environmentBiomeIndex = tile.environmentBiomeIndex;
    netTile.dungeonId = tile.dungeonId;
    return {};
}

std::expected<void, StarException> WorldServer::removeEntity(EntityId entityId, bool andDie) {
    auto entity = m_entityMap->entity(entityId);
    if (!entity) {
        return {};
    }

    if (auto tileEntity = as<TileEntity>(entity)) {
        auto result440 = updateTileEntityTiles(tileEntity, true, true);
        if (!result440)
            return std::unexpected(std::move(result440.error()));
    }

    if (andDie) {
        auto result441 = entity->destroy(std::nullopt);
        if (!result441)
            return std::unexpected(std::move(result441.error()));
    }

    for (auto const& pair : m_clientInfo) {
        auto& clientInfo = pair.second;
        if (auto version =
                clientInfo->clientSlavesNetVersion.try_extract_value(entity->entityId())) {
            auto netRules = clientInfo->clientState->netCompatibilityRules();
            auto result442 = entity->write_net_state(*version, netRules);
            if (!result442)
                return std::unexpected(std::move(result442.error()));
            ByteArray finalDelta = std::move(*result442).first;
            clientInfo->outgoingPackets.push_back(
                std::make_shared<EntityDestroyPacket>(entity->entityId(), std::move(finalDelta),
                                                      andDie));
        }
    }

    m_entityMap->remove_entity(entityId);
    auto result443 = entity->uninit();
    if (!result443)
        return std::unexpected(std::move(result443.error()));
    return {};
}

std::expected<float, StarException> WorldServer::windLevel(Vec2F const& pos) const {
    auto result444 = weatherAt(pos);
    if (!result444)
        return std::unexpected(std::move(result444.error()));
    return WorldImpl::windLevel(m_tileArray, pos, std::move(*result444)->wind());
}

std::expected<float, StarException> WorldServer::lightLevel(Vec2F const& pos) const {
    auto result445 =
        WorldImpl::light_level(this->root(), m_tileArray, m_entityMap, m_geometry, m_worldTemplate,
                               m_sky, m_lightIntensityCalculator, pos);
    if (!result445)
        return std::unexpected(std::move(result445.error()));
    return std::move(*result445);
}

std::expected<void, StarException>
WorldServer::set_dungeon_breathable(DungeonId dungeon_id, std::optional<bool> breathable) {
    std::optional<bool> current = dungeon_id_breathable_.maybe(dungeon_id);
    if (breathable != current) {
        if (breathable)
            dungeon_id_breathable_[dungeon_id] = *breathable;
        else {
            dungeon_id_breathable_.remove(dungeon_id);
        }

        for (auto const& p : m_clientInfo)
            p.second->outgoingPackets.push_back(
                std::make_shared<SetDungeonBreathablePacket>(dungeon_id, breathable));
    }
    return {};
}

std::expected<bool, StarException> WorldServer::breathable(Vec2F const& pos) const {
    auto result446 = WorldImpl::breathable(this->root(), *this, m_tileArray, dungeon_id_breathable_,
                                           m_worldTemplate, pos);
    if (!result446)
        return std::unexpected(std::move(result446.error()));
    return std::move(*result446);
}

std::expected<float, StarException> WorldServer::threatLevel() const {
    return m_worldTemplate->threatLevel();
}

std::expected<StringList, StarException>
WorldServer::environmentStatusEffects(Vec2F const& pos) const {
    return m_worldTemplate->environmentStatusEffects(std::floor(pos[0]), std::floor(pos[1]));
}

std::expected<StringList, StarException> WorldServer::weatherStatusEffects(Vec2F const& pos) const {
    auto result447 = weatherAt(pos);
    if (!result447)
        return std::unexpected(std::move(result447.error()));
    auto weather = std::move(*result447);
    if (!weather->statusEffects().empty()) {
        auto result448 = exposedToWeather(pos);
        if (!result448)
            return std::unexpected(std::move(result448.error()));
        if (std::move(*result448))
            return weather->statusEffects();
    }

    return {};
}

std::expected<bool, StarException> WorldServer::exposedToWeather(Vec2F const& pos) const {
    auto result449 = m_worldTemplate->weatherLayerAt(Vec2I::floor(pos));
    if (!result449)
        return std::unexpected(std::move(result449.error()));
    auto layer = std::move(*result449);
    std::optional<std::reference_wrapper<WorldTemplate::WeatherDomain const>> domain;
    if (layer && layer->get().domain) {
        auto result450 = m_worldTemplate->weatherDomain(*layer->get().domain);
        if (!result450)
            return std::unexpected(std::move(result450.error()));
        domain = std::move(*result450);
    }
    if (domain && pos[1] > domain->get().effectsMinHeight &&
        liquidLevel(Vec2I::floor(pos)).liquid == empty_liquid_id) {
        auto result451 = this->root().assets();
        if (!result451)
            return std::unexpected(std::move(result451.error()));
        auto assets = std::move(*result451);
        auto result452 = assets->json("/weather.config:weatherRayCheckDistance");
        if (!result452)
            return std::unexpected(std::move(result452.error()));
        auto result453 = std::move(*result452).to_float();
        if (!result453)
            return std::unexpected(std::move(result453.error()));
        float weatherRayCheckDistance = std::move(*result453);
        auto result454 = assets->json("/weather.config:weatherRayCheckWindInfluence");
        if (!result454)
            return std::unexpected(std::move(result454.error()));
        auto result455 = std::move(*result454).to_float();
        if (!result455)
            return std::unexpected(std::move(result455.error()));
        float weatherRayCheckWindInfluence = std::move(*result455);

        auto result456 = weatherAt(pos);
        if (!result456)
            return std::unexpected(std::move(result456.error()));
        auto offset = Vec2F(-std::move(*result456)->wind() * weatherRayCheckWindInfluence,
                            weatherRayCheckDistance)
                          .normalized() *
                      weatherRayCheckDistance;

        return !line_collision({pos, pos + offset});
    }

    return false;
}

std::expected<std::optional<String>, StarException>
WorldServer::activeWeather(Vec2F const& pos) const {
    auto result457 = weatherAt(pos);
    if (!result457)
        return std::unexpected(std::move(result457.error()));
    auto weather = std::move(*result457);
    return weather->activeWeather();
}

std::expected<bool, StarException> WorldServer::isUnderground(Vec2F const& pos) const {
    return m_worldTemplate->undergroundLevel() >= pos[1];
}

std::expected<bool, StarException> WorldServer::disableDeathDrops() const {
    if (m_worldTemplate->worldParameters())
        return m_worldTemplate->worldParameters()->disableDeathDrops;
    return false;
}

std::span<PhysicsForceRegion const> WorldServer::force_regions() const {
    return m_force_regions;
}

std::expected<Json, StarException> WorldServer::getProperty(String const& propertyName,
                                                            Json const& def) const {
    return m_worldProperties.value(propertyName, def);
}

std::expected<void, StarException> WorldServer::setProperty(String const& propertyName,
                                                            Json const& property) {
    // Kae: Properties set to null (nil from Lua) should be erased instead of lingering around
    auto entry = m_worldProperties.find(propertyName);
    bool missing = entry == m_worldProperties.end();
    if (missing ? !property.is_null() : property != entry->second) {
        if (missing)
            m_worldProperties.emplace(propertyName, property);
        else if (property.is_null())
            m_worldProperties.erase(entry);
        else {
            entry->second = property;
        }
        for (auto const& pair : m_clientInfo)
            pair.second->outgoingPackets.push_back(std::make_shared<UpdateWorldPropertiesPacket>(
                JsonObject{{propertyName, property}}));
    }
    auto listener = m_worldPropertyListeners.find(propertyName);
    if (listener != m_worldPropertyListeners.end()) {
        if (!listener->second)
            return std::unexpected(WorldServerException("Empty world property listener"));
        auto result458 = listener->second(property);
        if (!result458)
            return std::unexpected(std::move(result458.error()));
    }
    return {};
}

void WorldServer::timer(float delay, WorldAction worldAction) {
    m_timers.push_back({delay, worldAction});
}

std::expected<void, StarException> WorldServer::startFlyingSky(bool enterHyperspace,
                                                               bool startInWarp, Json settings) {
    auto result459 = m_sky->start_flying(enterHyperspace, startInWarp, std::move(settings));
    if (!result459)
        return std::unexpected(std::move(result459.error()));
    return {};
}

std::expected<void, StarException> WorldServer::stopFlyingSkyAt(SkyParameters const& destination) {
    auto result460 = m_sky->stop_flying_at(destination);
    if (!result460)
        return std::unexpected(std::move(result460.error()));
    m_sky->set_type(SkyType::Orbital);
    return {};
}

std::expected<void, StarException> WorldServer::setOrbitalSky(SkyParameters const& destination) {
    auto result461 = m_sky->jump_to(destination);
    if (!result461)
        return std::unexpected(std::move(result461.error()));
    m_sky->set_type(SkyType::Orbital);
    return {};
}

double WorldServer::epochTime() const {
    return m_sky->epoch_time();
}

std::uint32_t WorldServer::day() const {
    return m_sky->day();
}

float WorldServer::dayLength() const {
    return m_sky->day_length();
}

float WorldServer::timeOfDay() const {
    return m_sky->time_of_day();
}

std::shared_ptr<LuaRoot> WorldServer::luaRoot() {
    return m_luaRoot;
}

std::expected<StringMap<LuaCallbacks>, StarException> WorldServer::luaThreadCallbacks() const {
    return m_luaThreadCallbacks;
}

std::expected<RpcPromise<Vec2F>, StarException>
WorldServer::findUniqueEntity(String const& uniqueId) {
    auto result462 = m_worldStorage->findUniqueEntity(uniqueId);
    if (!result462)
        return std::unexpected(std::move(result462.error()));
    if (auto pos = std::move(*result462))
        return RpcPromise<Vec2F>::make_fulfilled(*pos);
    else {
        return RpcPromise<Vec2F>::make_failed("Unknown entity");
    }
}

Uuid WorldServer::register_entity_reply(PendingEntityReply reply) {
    while (true) {
        Uuid uuid(root().random());
        if (m_entity_message_responses.try_emplace(uuid, std::move(reply)).second)
            return uuid;
    }
}

std::expected<RpcPromise<Json>, StarException>
WorldServer::send_entity_message(std::variant<EntityId, String> const& target_id,
                                 String const& message, JsonArray const& args) {
    std::shared_ptr<Entity> entity;
    if (std::holds_alternative<EntityId>(target_id))
        entity = m_entityMap->entity(std::get<EntityId>(target_id));
    else {
        auto loaded_id = loadUniqueEntity(std::get<String>(target_id));
        if (!loaded_id)
            return std::unexpected(std::move(loaded_id.error()));
        entity = m_entityMap->entity(std::move(*loaded_id));
    }

    if (!entity) {
        return RpcPromise<Json>::make_failed("Unknown entity");
    } else if (entity->isMaster()) {
        return to_message_promise(entity->receive_message(server_connection_id, message, args),
                                  "Message not handled by entity");
    } else {
        auto owner = connection_for_entity(entity->entityId());
        if (!owner)
            return RpcPromise<Json>::make_failed("Entity has no owning connection");
        auto destination = m_clientInfo.value(*owner);
        if (!destination)
            return RpcPromise<Json>::make_failed("Client disconnected");
        auto [promise, keeper] = RpcPromise<Json>::make_pair();
        auto uuid = register_entity_reply({*owner, std::move(keeper)});
        destination->outgoingPackets.push_back(
            std::make_shared<EntityMessagePacket>(entity->entityId(), message, args, uuid));
        return promise;
    }
}

void WorldServer::setPlayerStart(Vec2F const& startPosition, bool respawnInWorld) {
    m_playerStart = startPosition;
    m_respawnInWorld = respawnInWorld;
    m_adjustPlayerStart = false;
    for (auto const& pair : m_clientInfo)
        pair.second->outgoingPackets.push_back(
            std::make_shared<SetPlayerStartPacket>(m_playerStart, m_respawnInWorld));
}

std::expected<Vec2F, StarException> WorldServer::findPlayerStart(std::optional<Vec2F> firstTry) {
    auto result465 = m_serverConfig.get("playerStartRegionSize");
    if (!result465)
        return std::unexpected(std::move(result465.error()));
    auto result466 = json_to_vec2f(std::move(*result465));
    if (!result466)
        return std::unexpected(std::move(result466.error()));
    Vec2F spawnRectSize = std::move(*result466);
    auto result467 = m_serverConfig.get_int("playerStartRegionMaximumVerticalSearch");
    if (!result467)
        return std::unexpected(std::move(result467.error()));
    auto maximumVerticalSearch = std::move(*result467);
    auto result468 = m_serverConfig.get_int("playerStartRegionMaximumTries");
    if (!result468)
        return std::unexpected(std::move(result468.error()));
    auto maximumTries = std::move(*result468);

    static const Set<DungeonId> allowed_spawn_dungeon_ids = {no_dungeon_id, spawn_dungeon_id,
                                                             construction_dungeon_id,
                                                             destroyed_block_dungeon_id};

    Vec2F pos;
    if (firstTry)
        pos = *firstTry;
    else {
        auto result469 = m_worldTemplate->findSensiblePlayerStart();
        if (!result469)
            return std::unexpected(std::move(result469.error()));
        pos = Vec2F(std::move(*result469).value_or(Vec2I(0, m_worldTemplate->surfaceLevel())));
    }

    CollisionSet collideWithAnything{CollisionKind::Null, CollisionKind::Block,
                                     CollisionKind::Dynamic, CollisionKind::Platform,
                                     CollisionKind::Slippery};
    for (int t = 0; t < maximumTries; ++t) {
        bool foundGround = false;
        // First go downward until we collide with terrain
        for (int i = 0; i < maximumVerticalSearch; ++i) {
            RectF spawnRect = RectF(pos[0] - spawnRectSize[0] / 2, pos[1],
                                    pos[0] + spawnRectSize[0] / 2, pos[1] + spawnRectSize[1]);
            auto result470 = generateRegion(RectI::integral(spawnRect));
            if (!result470)
                return std::unexpected(std::move(result470.error()));
            auto result471 = rectTileCollision(RectI::integral(spawnRect), collideWithAnything);
            if (!result471)
                return std::unexpected(std::move(result471.error()));
            if (std::move(*result471)) {
                foundGround = true;
                break;
            }
            --pos[1];
        }

        if (foundGround) {
            // Then go up until our spawn region is no longer in the terrain, but bail
            // out and try again if we can't signal the region or we are stuck in a
            // dungeon.
            for (int i = 0; i < maximumVerticalSearch; ++i) {
                if (m_tileArray->tile(Vec2I::floor(pos)).liquid.liquid != empty_liquid_id)
                    break;

                RectF spawnRect = RectF(pos[0] - spawnRectSize[0] / 2, pos[1],
                                        pos[0] + spawnRectSize[0] / 2, pos[1] + spawnRectSize[1]);

                auto result472 = generateRegion(RectI::integral(spawnRect));
                if (!result472)
                    return std::unexpected(std::move(result472.error()));

                auto result473 = getServerTile(Vec2I::floor(pos), false);
                if (!result473)
                    return std::unexpected(std::move(result473.error()));
                auto tile_dungeon_id = result473->get().dungeonId;

                if (!allowed_spawn_dungeon_ids.contains(tile_dungeon_id))
                    break;

                auto result475 = rectTileCollision(RectI::integral(spawnRect), collideWithAnything);
                if (!result475)
                    return std::unexpected(std::move(result475.error()));
                if (!std::move(*result475) && spawnRect.y_max() < m_geometry.height())
                    return pos;

                ++pos[1];
            }
        }

        auto result476 = m_worldTemplate->findSensiblePlayerStart();
        if (!result476)
            return std::unexpected(std::move(result476.error()));
        pos = Vec2F(std::move(*result476).value_or(Vec2I(0, m_worldTemplate->surfaceLevel())));
    }

    return pos;
}

std::expected<Vec2F, StarException> WorldServer::findPlayerSpaceStart(float targetX) {
    auto result477 = m_serverConfig.get("playerSpaceStartRegionSize");
    if (!result477)
        return std::unexpected(std::move(result477.error()));
    auto result478 = json_to_vec2f(std::move(*result477));
    if (!result478)
        return std::unexpected(std::move(result478.error()));
    Vec2F testRectSize = std::move(*result478);
    auto result479 = m_serverConfig.get_float("playerSpaceStartDistanceIncrement");
    if (!result479)
        return std::unexpected(std::move(result479.error()));
    auto distanceIncrement = std::move(*result479);
    auto result480 = m_serverConfig.get_int("playerSpaceStartMaximumTries");
    if (!result480)
        return std::unexpected(std::move(result480.error()));
    auto maximumTries = std::move(*result480);

    Vec2F basePos = Vec2F(targetX, m_geometry.height() * 0.5);

    CollisionSet collideWithAnything{CollisionKind::Null, CollisionKind::Block,
                                     CollisionKind::Dynamic, CollisionKind::Platform,
                                     CollisionKind::Slippery};
    for (int t = 0; t < maximumTries; ++t) {
        Vec2F testPos =
            m_geometry.limit(basePos + Vec2F::with_angle(this->root().random().uniform_float() * 2 *
                                                             std::numbers::pi,
                                                         t * distanceIncrement));
        RectF testRect = RectF::with_center(testPos, testRectSize);
        auto result481 = generateRegion(RectI::integral(testRect));
        if (!result481)
            return std::unexpected(std::move(result481.error()));
        auto result482 = rectTileCollision(RectI::integral(testRect), collideWithAnything);
        if (!result482)
            return std::unexpected(std::move(result482.error()));
        if (!std::move(*result482))
            return testPos;
    }

    return basePos;
}

std::expected<void, StarException> WorldServer::readMetadata() {
    auto result483 = this->root().dungeon_definitions();
    if (!result483)
        return std::unexpected(std::move(result483.error()));
    auto dungeon_definitions = std::move(*result483);
    auto result484 = this->root().versioningDatabase();
    if (!result484)
        return std::unexpected(std::move(result484.error()));
    auto versioningDatabase = std::move(*result484);

    auto result485 = m_worldStorage->worldMetadata();
    if (!result485)
        return std::unexpected(std::move(result485.error()));
    auto result486 = versioningDatabase->loadVersionedJson(std::move(*result485), "WorldMetadata");
    if (!result486)
        return std::unexpected(std::move(result486.error()));
    auto metadata = std::move(*result486);

    auto result487 = metadata.get("playerStart");
    if (!result487)
        return std::unexpected(std::move(result487.error()));
    auto result488 = json_to_vec2f(std::move(*result487));
    if (!result488)
        return std::unexpected(std::move(result488.error()));
    m_playerStart = std::move(*result488);
    auto result489 = metadata.get_bool("respawnInWorld");
    if (!result489)
        return std::unexpected(std::move(result489.error()));
    m_respawnInWorld = std::move(*result489);
    auto result490 = metadata.get_bool("adjustPlayerStart");
    if (!result490)
        return std::unexpected(std::move(result490.error()));
    m_adjustPlayerStart = std::move(*result490);
    auto result491 = metadata.get("worldTemplate");
    if (!result491)
        return std::unexpected(std::move(result491.error()));
    auto worldTemplate = WorldTemplate::create(this->root(), std::move(*result491));
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    m_worldTemplate = std::move(*worldTemplate);
    auto result492 = metadata.get("centralStructure");
    if (!result492)
        return std::unexpected(std::move(result492.error()));
    auto result493 = WorldStructure::create(std::move(*result492));
    if (!result493)
        return std::unexpected(std::move(result493.error()));
    m_centralStructure = std::move(*result493);
    auto result494 = metadata.get("protectedDungeonIds");
    if (!result494)
        return std::unexpected(std::move(result494.error()));
    auto result495 =
        json_to_set<StableHashSet<DungeonId>>(std::move(*result494), std::mem_fn(&Json::to_uint));
    if (!result495)
        return std::unexpected(std::move(result495.error()));
    protected_dungeon_ids_ = std::move(*result495);
    auto result496 = metadata.get_object("worldProperties");
    if (!result496)
        return std::unexpected(std::move(result496.error()));
    m_worldProperties = std::move(*result496);
    auto result497 = metadata.get_bool("spawningEnabled");
    if (!result497)
        return std::unexpected(std::move(result497.error()));
    m_spawner->set_active(*result497);

    dungeon_id_gravity_.clear();
    auto result498 = metadata.get_array("dungeonIdGravity");
    if (!result498)
        return std::unexpected(std::move(result498.error()));
    for (auto const& p : std::move(*result498)) {
        auto result499 = p.get_int(0);
        if (!result499)
            return std::unexpected(std::move(result499.error()));
        auto result500 = p.get_float(1);
        if (!result500)
            return std::unexpected(std::move(result500.error()));
        dungeon_id_gravity_.set(std::move(*result499), std::move(*result500));
    }

    dungeon_id_breathable_.clear();
    auto result501 = metadata.get_array("dungeonIdBreathable");
    if (!result501)
        return std::unexpected(std::move(result501.error()));
    for (auto const& p : std::move(*result501)) {
        auto result502 = p.get_int(0);
        if (!result502)
            return std::unexpected(std::move(result502.error()));
        auto result503 = p.get_bool(1);
        if (!result503)
            return std::unexpected(std::move(result503.error()));
        dungeon_id_breathable_.set(std::move(*result502), std::move(*result503));
    }
    return {};
}

std::expected<void, StarException> WorldServer::writeMetadata() {
    auto result504 = this->root().versioningDatabase();
    if (!result504)
        return std::unexpected(std::move(result504.error()));
    auto versioningDatabase = std::move(*result504);

    auto result505 = m_worldTemplate->store();
    if (!result505)
        return std::unexpected(std::move(result505.error()));
    auto result506 = m_centralStructure.store();
    if (!result506)
        return std::unexpected(std::move(result506.error()));
    auto result507 = json_from_set(protected_dungeon_ids_);
    if (!result507)
        return std::unexpected(std::move(result507.error()));
    Json metadata =
        JsonObject{{"playerStart", json_from_vec2f(m_playerStart)},
                   {"respawnInWorld", m_respawnInWorld},
                   {"adjustPlayerStart", m_adjustPlayerStart},
                   {"worldTemplate", std::move(*result505)},
                   {"centralStructure", std::move(*result506)},
                   {"protectedDungeonIds", std::move(*result507)},
                   {"worldProperties", m_worldProperties},
                   {"spawningEnabled", m_spawner->active()},
                   {"dungeonIdGravity",
                    [&gravity_by_dungeon = dungeon_id_gravity_]() {
                        JsonArray gravity;
                        gravity.reserve(gravity_by_dungeon.size());
                        for (auto const& p : gravity_by_dungeon)
                            gravity.push_back(JsonArray{p.first, p.second});
                        return gravity;
                    }()},
                   {"dungeonIdBreathable", [&breathable_by_dungeon = dungeon_id_breathable_]() {
                        JsonArray breathable;
                        breathable.reserve(breathable_by_dungeon.size());
                        for (auto const& p : breathable_by_dungeon)
                            breathable.push_back(JsonArray{p.first, p.second});
                        return breathable;
                    }()}};

    auto result508 = versioningDatabase->makeCurrentVersionedJson("WorldMetadata", metadata);
    if (!result508)
        return std::unexpected(std::move(result508.error()));
    auto result509 = m_worldStorage->setWorldMetadata(std::move(*result508));
    if (!result509)
        return std::unexpected(std::move(result509.error()));
    return {};
}

std::expected<bool, StarException> WorldServer::isVisibleToPlayer(RectF const& region) const {
    for (auto const& p : m_clientInfo) {
        auto result510 = p.second->monitoringRegions(m_entityMap);
        if (!result510)
            return std::unexpected(std::move(result510.error()));
        for (auto const& playerRegion : std::move(*result510)) {
            auto result511 = m_geometry.rect_intersects_rect(RectF(playerRegion), region);
            if (!result511)
                return std::unexpected(std::move(result511.error()));
            if (std::move(*result511))
                return true;
        }
    }
    return false;
}

WorldServer::ClientInfo::ClientInfo(ConnectionId client_id, InterpolationTracker const& tracker)
    : clientId(client_id),
      subWorldId(main_client_world_id),
      skyNetVersion(0),
      weatherNetVersion(0),
      pendingForward(false),
      started(false),
      local(false),
      admin(false),
      interpolation_tracker(tracker) {}

std::expected<std::shared_ptr<WorldServer::ClientInfo>, StarException>
WorldServer::ClientInfo::create(Root& root, ConnectionId client_id,
                                InterpolationTracker const& tracker) {
    auto state = WorldClientState::create(root);
    if (!state)
        return std::unexpected(std::move(state.error()));
    auto info = std::make_shared<ClientInfo>(client_id, tracker);
    info->clientState = std::move(*state);
    return info;
}

std::expected<List<RectI>, StarException>
WorldServer::ClientInfo::monitoringRegions(std::shared_ptr<EntityMap> const& entityMap) const {
    return clientState->monitoringRegions([entityMap](EntityId entityId) -> std::optional<RectI> {
        if (auto entity = entityMap->entity(entityId))
            return RectI::integral(entity->meta_bound_box().translated(entity->position()));
        return {};
    });
}

bool WorldServer::ClientInfo::needsDamageNotification(RemoteDamageNotification const& rdn) const {
    if (clientId == connection_for_entity(rdn.source_entity_id) ||
        clientId == connection_for_entity(rdn.damage_notification.target_entity_id))
        return true;

    if (clientSlavesNetVersion.contains(rdn.damage_notification.target_entity_id))
        return true;

    if (clientState->window().contains(Vec2I::floor(rdn.damage_notification.position)))
        return true;

    return false;
}

std::expected<std::shared_ptr<InteractiveEntity>, StarException>
WorldServer::getInteractiveInRange(Vec2F const& targetPosition, Vec2F const& sourcePosition,
                                   float maxRange) const {
    auto result512 = WorldImpl::getInteractiveInRange(m_geometry, m_entityMap, targetPosition,
                                                      sourcePosition, maxRange);
    if (!result512)
        return std::unexpected(std::move(result512.error()));
    return std::move(*result512);
}

std::expected<bool, StarException> WorldServer::canReachEntity(Vec2F const& position, float radius,
                                                               EntityId targetEntity,
                                                               bool preferInteractive) const {
    return WorldImpl::can_reach_entity(m_geometry, *m_tileArray, *m_entityMap, position, radius,
                                       targetEntity, preferInteractive);
}

std::expected<RpcPromise<InteractAction>, StarException>
WorldServer::interact(InteractRequest const& request) {
    if (auto entity = as<InteractiveEntity>(m_entityMap->entity(request.target_id))) {
        auto action = entity->interact(request);
        if (!action)
            return std::unexpected(std::move(action.error()));
        return RpcPromise<InteractAction>::make_fulfilled(std::move(*action));
    }
    return RpcPromise<InteractAction>::make_fulfilled(InteractAction());
}

std::expected<void, StarException> WorldServer::setup_force_regions() {
    m_force_regions.clear();
    if (!m_worldTemplate)
        return {};
    auto parameters = m_worldTemplate->worldParameters();
    if (!parameters || parameters->world_edge_force_regions == WorldEdgeForceRegionType::None)
        return {};
    return parameters->append_edge_force_regions(m_force_regions, m_serverConfig,
                                                 Vec2F(m_worldTemplate->size()),
                                                 PhysicsCategoryFilter::whitelist(
                                                     {"player", "monster", "npc", "vehicle",
                                                      "itemdrop"}));
}

std::expected<void, StarException>
WorldServer::setTemplate(std::shared_ptr<WorldTemplate> newTemplate) {
    m_worldTemplate = std::move(newTemplate);
    for (auto& client : clientIds()) {
        auto result517 = m_clientInfo.get(client);
        if (!result517)
            return std::unexpected(std::move(result517.error()));
        auto& info = result517->get();
        bool local = info->local;
        bool isAdmin = info->admin;
        auto netRules = info->clientState->netCompatibilityRules();
        auto subWorldId = info->subWorldId;
        SpawnTarget spawnTarget;
        if (auto player = clientPlayer(client)) {
            auto feetOffset = player->feet_offset();
            if (!feetOffset)
                return std::unexpected(std::move(feetOffset.error()));
            spawnTarget = SpawnTargetPosition(player->position() + *feetOffset);
        }
        auto result518 = removeClient(client);
        if (!result518)
            return std::unexpected(std::move(result518.error()));
        auto result519 = addClient(client, spawnTarget, local, isAdmin, netRules, subWorldId);
        if (!result519)
            return std::unexpected(std::move(result519.error()));
    }
    return {};
}

std::expected<void, StarException> WorldServer::wire(Vec2I const& outputPosition,
                                                     std::size_t outputIndex,
                                                     Vec2I const& inputPosition,
                                                     std::size_t inputIndex) {
    WireConnection output = {.entity_location = outputPosition, .node_index = outputIndex};
    WireConnection input = {.entity_location = inputPosition, .node_index = inputIndex};
    auto result520 = atTile<WireEntity>(input.entity_location);
    if (!result520)
        return std::unexpected(std::move(result520.error()));
    for (auto const& source : std::move(*result520)) {
        auto result521 = atTile<WireEntity>(output.entity_location);
        if (!result521)
            return std::unexpected(std::move(result521.error()));
        for (auto const& target : std::move(*result521)) {
            auto result522 = source->add_node_connection(WireNode{.direction = WireDirection::Input,
                                                                  .node_index = input.node_index},
                                                         output);
            if (!result522)
                return std::unexpected(std::move(result522.error()));
            auto result523 =
                target->add_node_connection(WireNode{.direction = WireDirection::Output,
                                                     .node_index = output.node_index},
                                            input);
            if (!result523)
                return std::unexpected(std::move(result523.error()));
        }
    }
    return {};
}

}  // namespace Star
