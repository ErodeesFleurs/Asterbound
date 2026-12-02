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

using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdCStream = ZstdCCtx;
using ZstdDStream = ZstdDCtx;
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

extern std::expected<EnumMap<WorldServerFidelity>, StarException> const
    WORLD_SERVER_FIDELITY_NAMES =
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
    world->spawner_ = std::move(*spawner);
    world->worldTemplate_ = worldTemplate;
    auto worldStorage = WorldStorage::create(root, worldTemplate->size(), std::move(storage),
                                             std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->worldStorage_ = std::move(*worldStorage);
    world->adjustPlayerStart_ = true;
    auto settings = UniverseSettings::create(root);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    world->universeSettings_ = std::move(*settings);
    world->worldId_ = worldTemplate->world_name();
    world->expiryTimer_ = GameTimer(0.0f);
    if (auto result = world->init_(true); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = world->write_metadata_(); !result)
        return std::unexpected(std::move(result.error()));
    world->initialized_ = true;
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
    world->spawner_ = std::move(*spawner);
    auto worldStorage =
        WorldStorage::create(root, storage, std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->worldStorage_ = std::move(*worldStorage);
    auto settings = UniverseSettings::create(root);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    world->universeSettings_ = std::move(*settings);
    world->worldId_ = "Nowhere";
    if (auto result = world->read_metadata_(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = world->init_(false); !result)
        return std::unexpected(std::move(result.error()));
    world->initialized_ = true;
    return world;
}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, WorldChunks const& chunks) {
    auto world = std::shared_ptr<WorldServer>(new WorldServer(root));
    auto spawner = Spawner::create(root);
    if (!spawner)
        return std::unexpected(std::move(spawner.error()));
    world->spawner_ = std::move(*spawner);
    auto worldStorage =
        WorldStorage::create(root, chunks, std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->worldStorage_ = std::move(*worldStorage);
    auto settings = UniverseSettings::create(root);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    world->universeSettings_ = std::move(*settings);
    world->worldId_ = "Nowhere";
    if (auto result = world->read_metadata_(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = world->init_(false); !result)
        return std::unexpected(std::move(result.error()));
    world->initialized_ = true;
    return world;
}

WorldServer::~WorldServer() {
    if (auto result = close(); !result) {
        if (auto written = Star::print(*stderr, "Error closing world '{}' during destruction: {}\n",
                                       worldId_.utf8().c_str(), result.error().what());
            !written)
            std::_Exit(1);
    }
}

std::expected<void, StarException> WorldServer::close() {
    if (std::exchange(closeAttempted_, true))
        return {};
    entityMessagePromises_.clear();

    std::optional<StarException> error;
    auto recordError = [&](StarException next) {
        if (error)
            *error = error->with_context(
                Star::format("Additional error closing world: {}", next.what()));
        else
            error = std::move(next);
    };
    for (auto&& p : scriptContexts_) {
        if (auto result = recover_lua_script_error(p.second->uninit()); !result)
            recordError(std::move(result.error()));
    }
    scriptContexts_.clear();
    if (spawner_) {
        if (auto result = spawner_->uninit(); !result)
            recordError(std::move(result.error()));
    }

    // Never commit partially initialized state or a save whose teardown/metadata
    // failed. Storage destruction retains its existing rollback-only semantics.
    if (initialized_ && !error) {
        if (auto result = write_metadata_(); !result)
            recordError(std::move(result.error()));
    }
    if (worldStorage_ && initialized_ && !error) {
        if (auto result = worldStorage_->close(); !result)
            recordError(std::move(result.error()));
    } else {
        worldStorage_.reset();
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void WorldServer::set_world_id(String worldId) {
    worldId_ = std::move(worldId);
}

String const& WorldServer::world_id() const {
    return worldId_;
}

void WorldServer::set_universe_settings(std::shared_ptr<UniverseSettings> universeSettings) {
    universeSettings_ = std::move(universeSettings);
}

std::shared_ptr<UniverseSettings> WorldServer::universe_settings() const {
    return universeSettings_;
}

void WorldServer::set_reference_clock(std::shared_ptr<Clock> clock) {
    for (auto const& pair : weatherDomains_)
        pair.second->set_reference_clock(clock);
    if (emptyWeather_)
        emptyWeather_->set_reference_clock(clock);
    sky_->set_reference_clock(clock);
    referenceClock_ = std::move(clock);
}

std::expected<WorldServer::WeatherDomains, StarException>
WorldServer::prepare_weather_domains_(List<WorldTemplate::WeatherDomain> const& definitions,
                                      bool preserveNonSurface) const {
    WeatherDomains prepared;
    prepared.domains.reserve(definitions.size());
    auto effectsActive = [&world = *this](Vec2I const& pos) -> std::expected<bool, StarException> {
        auto const& tile = world.tileArray_->tile(pos);
        return !is_real_material(tile.background);
    };

    for (auto const& domain : definitions) {
        if (preserveNonSurface && domain.name != "surface") {
            if (auto previous = weatherDomains_.find(domain.name);
                previous != weatherDomains_.end()) {
                prepared.domains.set(domain.name, previous->second);
                continue;
            }
        }

        auto weather = ServerWeather::create(root());
        if (!weather)
            return std::unexpected(std::move(weather.error()));
        (*weather)->setup(domain.pool, domain.effectsMinHeight, geometry_, effectsActive);
        (*weather)->set_reference_clock(referenceClock_);
        prepared.domains.set(domain.name, std::move(*weather));
    }

    auto emptyWeather = ServerWeather::create(root());
    if (!emptyWeather)
        return std::unexpected(std::move(emptyWeather.error()));
    (*emptyWeather)->setup({}, 0, geometry_, effectsActive);
    (*emptyWeather)->set_reference_clock(referenceClock_);
    prepared.empty = std::move(*emptyWeather);
    return prepared;
}

void WorldServer::commit_weather_domains_(WeatherDomains&& weather) {
    weatherDomains_ = std::move(weather.domains);
    emptyWeather_ = std::move(weather.empty);
    for (auto const& [id, client] : clientInfo_) {
        client->weatherDomain.reset();
        client->weatherNetVersion = 0;
    }
}

std::shared_ptr<ServerWeather>
WorldServer::weather_for_domain_(std::optional<String> const& domain) const {
    if (domain && weatherDomains_.contains(*domain))
        return weatherDomains_.find(*domain)->second;
    return emptyWeather_;
}

std::expected<std::shared_ptr<ServerWeather>, StarException>
WorldServer::weather_at_(Vec2F const& position) const {
    auto result4 = worldTemplate_->weather_layer_at(Vec2I::floor(position));
    if (!result4)
        return std::unexpected(std::move(result4.error()));
    if (auto layer = std::move(*result4))
        return weather_for_domain_(layer->get().domain);
    return emptyWeather_;
}

std::shared_ptr<ServerWeather> WorldServer::surface_weather_() const {
    return weather_for_domain_(String("surface"));
}

void WorldServer::set_pause(bool pause) {
    if (referenceClock_ && pause)
        referenceClock_->stop();
    else if (referenceClock_)
        referenceClock_->start();
}

std::expected<void, StarException> WorldServer::init_lua(UniverseServer& universe) {
    auto result5 = lua_bindings::make_universe_server_callbacks(this->root(), universe);
    if (!result5)
        return std::unexpected(std::move(result5.error()));
    luaThreadCallbacks_["universe"] = std::move(*result5);
    auto result6 = lua_bindings::make_celestial_callbacks(this->root(), universe);
    if (!result6)
        return std::unexpected(std::move(result6.error()));
    luaThreadCallbacks_["celestial"] = std::move(*result6);
    luaRoot_->add_callbacks("universe", luaThreadCallbacks_["universe"]);
    luaRoot_->add_callbacks("celestial", luaThreadCallbacks_["celestial"]);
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

        scriptContexts_.set(p.first, scriptComponent);
        auto result13 = recover_lua_script_error(scriptComponent->init(*this));
        if (!result13)
            return std::unexpected(std::move(result13.error()));
    }
    return {};
}

std::expected<WorldStructure, StarException>
WorldServer::set_central_structure(WorldStructure centralStructure) {
    auto result14 = remove_central_structure();
    if (!result14)
        return std::unexpected(std::move(result14.error()));

    centralStructure_ = std::move(centralStructure);
    centralStructure_.set_anchor_position(Vec2I(geometry_.size()) / 2);

    auto playerSpawnBlocks = centralStructure_.flagged_blocks("playerSpawn");
    auto result15 = playerSpawnBlocks.first();
    if (!result15)
        return std::unexpected(std::move(result15.error()));
    playerStart_ = Vec2F(result15->get()) + Vec2F(0, 1);
    adjustPlayerStart_ = false;

    auto result16 = this->root().material_database();
    if (!result16)
        return std::unexpected(std::move(result16.error()));
    auto materialDatabase = std::move(*result16);
    for (auto const& foregroundBlock : centralStructure_.foreground_blocks()) {
        auto result17 = generate_region(RectI::with_size(foregroundBlock.position, {1, 1}));
        if (!result17)
            return std::unexpected(std::move(result17.error()));
        if (auto tile = tileArray_->modify_tile(foregroundBlock.position)) {
            if (tile->get().foreground == EMPTY_MATERIAL_ID) {
                tile->get().foreground = foregroundBlock.materialId;
                tile->get().foregroundColorVariant = foregroundBlock.materialColor;
                tile->get().foregroundHueShift = foregroundBlock.materialHue;
                tile->get().foregroundMod = foregroundBlock.materialMod;
                auto result18 =
                    materialDatabase->material_collision_kind(foregroundBlock.materialId);
                if (!result18)
                    return std::unexpected(std::move(result18.error()));
                if (tile->get().update_collision(*result18))
                    world_impl::invalidate_collision_cache(*tileArray_,
                                                           RectI::with_size(foregroundBlock
                                                                                .position,
                                                                            {1, 1}));
                auto result19 = queue_tile_updates_(foregroundBlock.position);
                if (!result19)
                    return std::unexpected(std::move(result19.error()));
            }
        }
    }

    for (auto const& backgroundBlock : centralStructure_.background_blocks()) {
        auto result21 = generate_region(RectI::with_size(backgroundBlock.position, {1, 1}));
        if (!result21)
            return std::unexpected(std::move(result21.error()));
        if (auto tile = tileArray_->modify_tile(backgroundBlock.position)) {
            if (tile->get().background == EMPTY_MATERIAL_ID) {
                tile->get().background = backgroundBlock.materialId;
                tile->get().backgroundColorVariant = backgroundBlock.materialColor;
                tile->get().backgroundHueShift = backgroundBlock.materialHue;
                tile->get().backgroundMod = backgroundBlock.materialMod;
                auto result22 = queue_tile_updates_(backgroundBlock.position);
                if (!result22)
                    return std::unexpected(std::move(result22.error()));
            }
        }
    }

    auto result23 = this->root().object_database();
    if (!result23)
        return std::unexpected(std::move(result23.error()));
    auto objectDatabase = std::move(*result23);
    for (auto structureObject : centralStructure_.objects()) {
        auto result24 = generate_region(RectI::with_size(structureObject.position, {1, 1}));
        if (!result24)
            return std::unexpected(std::move(result24.error()));
        auto result25 = objectDatabase->create_for_placement(*this, structureObject.name,
                                                             structureObject.position,
                                                             structureObject.direction,
                                                             structureObject.parameters);
        if (!result25)
            return std::unexpected(std::move(result25.error()));
        if (auto object = std::move(*result25)) {
            auto result26 = add_entity(object);
            if (!result26)
                return std::unexpected(std::move(result26.error()));
        }
    }

    for (auto const& pair : clientInfo_) {
        auto result27 = centralStructure_.store();
        if (!result27)
            return std::unexpected(std::move(result27.error()));
        pair.second->outgoingPackets.push_back(
            std::make_shared<CentralStructureUpdatePacket>(std::move(*result27)));
    }

    return centralStructure_;
}

WorldStructure const& WorldServer::central_structure() const {
    return centralStructure_;
}

std::expected<void, StarException> WorldServer::remove_central_structure() {
    for (auto const& structureObject : centralStructure_.objects()) {
        if (!structureObject.residual) {
            auto result28 = generate_region(RectI::with_size(structureObject.position, {1, 1}));
            if (!result28)
                return std::unexpected(std::move(result28.error()));
            auto result29 = at_tile<Object>(structureObject.position);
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
                    auto result32 = remove_entity(objectEntity->entity_id(), false);
                    if (!result32)
                        return std::unexpected(std::move(result32.error()));
                }
            }
        }
    }

    for (auto const& backgroundBlock : centralStructure_.background_blocks()) {
        if (!backgroundBlock.residual) {
            auto result33 = generate_region(RectI::with_size(backgroundBlock.position, {1, 1}));
            if (!result33)
                return std::unexpected(std::move(result33.error()));
            if (auto tile = tileArray_->modify_tile(backgroundBlock.position)) {
                if (tile->get().background == backgroundBlock.materialId) {
                    tile->get().background = EMPTY_MATERIAL_ID;
                    tile->get().backgroundMod = NO_MOD_ID;
                    auto result34 = queue_tile_updates_(backgroundBlock.position);
                    if (!result34)
                        return std::unexpected(std::move(result34.error()));
                }
            }
        }
    }

    for (auto const& foregroundBlock : centralStructure_.foreground_blocks()) {
        if (!foregroundBlock.residual) {
            auto result35 = generate_region(RectI::with_size(foregroundBlock.position, {1, 1}));
            if (!result35)
                return std::unexpected(std::move(result35.error()));
            if (auto tile = tileArray_->modify_tile(foregroundBlock.position)) {
                if (tile->get().foreground == foregroundBlock.materialId) {
                    tile->get().foreground = EMPTY_MATERIAL_ID;
                    tile->get().foregroundMod = NO_MOD_ID;
                    if (tile->get().update_collision(CollisionKind::None))
                        world_impl::invalidate_collision_cache(*tileArray_,
                                                               RectI::with_size(foregroundBlock
                                                                                    .position,
                                                                                {1, 1}));
                    auto result37 = queue_tile_updates_(foregroundBlock.position);
                    if (!result37)
                        return std::unexpected(std::move(result37.error()));
                }
            }
        }
    }
    return {};
}

std::expected<bool, StarException>
WorldServer::spawn_target_valid(SpawnTarget const& spawnTarget) const {
    if (std::holds_alternative<SpawnTargetUniqueEntity>(spawnTarget)) {
        auto result38 =
            worldStorage_->load_unique_entity(std::get<SpawnTargetUniqueEntity>(spawnTarget));
        if (!result38)
            return std::unexpected(std::move(result38.error()));
        return static_cast<bool>(entityMap_->get<WarpTargetEntity>(std::move(*result38)));
    }
    return true;
}

std::expected<bool, StarException>
WorldServer::add_client(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal,
                        bool isAdmin, NetCompatibilityRules netRules, ClientSubWorldId subWorldId) {
    // if on a subworld, assumes connection id is the subworld's connectionid
    if (clientInfo_.contains(clientId))
        return false;

    Vec2F playerStart;
    if (std::holds_alternative<SpawnTargetPosition>(spawnTarget)) {
        playerStart = std::get<SpawnTargetPosition>(spawnTarget);
    } else if (std::holds_alternative<SpawnTargetX>(spawnTarget)) {
        auto targetX = std::get<SpawnTargetX>(spawnTarget).value;
        auto result39 = find_player_space_start_(targetX);
        if (!result39)
            return std::unexpected(std::move(result39.error()));
        playerStart = std::move(*result39);
    } else if (std::holds_alternative<SpawnTargetUniqueEntity>(spawnTarget)) {
        auto result40 =
            worldStorage_->load_unique_entity(std::get<SpawnTargetUniqueEntity>(spawnTarget));
        if (!result40)
            return std::unexpected(std::move(result40.error()));
        if (auto target = entityMap_->get<WarpTargetEntity>(std::move(*result40))) {
            auto result41 = target->foot_position();
            if (!result41)
                return std::unexpected(std::move(result41.error()));
            playerStart = target->position() + std::move(*result41);
        } else {
            return false;
        }
    } else {
        playerStart = playerStart_;
        if (adjustPlayerStart_) {
            auto result42 = find_player_start_(playerStart_);
            if (!result42)
                return std::unexpected(std::move(result42.error()));
            playerStart_ = std::move(*result42);
            playerStart = playerStart_;
        }
    }
    auto result43 = serverConfig_.get_int("playerStartInitialGenRadius");
    if (!result43)
        return std::unexpected(std::move(result43.error()));
    RectF spawnRegion = RectF(playerStart, playerStart).padded(std::move(*result43));
    auto result44 = generate_region(RectI::integral(spawnRegion));
    if (!result44)
        return std::unexpected(std::move(result44.error()));
    if (auto result = spawner_->activate_empty_region(spawnRegion); !result)
        return std::unexpected(std::move(result.error()));

    auto settings = serverConfig_.query(isLocal ? String("interpolationSettings.local")
                                                : String("interpolationSettings.normal"));
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto tracker = InterpolationTracker::create(root(), *settings);
    if (!tracker)
        return std::unexpected(std::move(tracker.error()));
    tracker->update(currentTime_);

    auto info = ClientInfo::create(root(), clientId, *tracker);
    if (!info)
        return std::unexpected(std::move(info.error()));
    auto result50 = clientInfo_.add(clientId, std::move(*info));
    if (!result50)
        return std::unexpected(std::move(result50.error()));
    auto& clientInfo = result50->get();
    clientInfo->subWorldId = subWorldId;
    clientInfo->local = isLocal;
    clientInfo->admin = isAdmin;
    clientInfo->clientState->set_net_compatibility_rules(netRules);

    auto result51 = worldTemplate_->weather_layer_at(Vec2I::floor(playerStart));
    if (!result51)
        return std::unexpected(std::move(result51.error()));
    if (auto layer = std::move(*result51))
        clientInfo->weatherDomain = layer->get().domain;

    auto worldStartPacket = std::make_shared<WorldStartPacket>();
    auto result52 = worldTemplate_->store();
    if (!result52)
        return std::unexpected(std::move(result52.error()));
    auto& templateData = worldStartPacket->templateData = std::move(*result52);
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
            worldStartPacket->templateData.set_path("worldParameters.primaryDungeon", "testarena");
        if (!result58)
            return std::unexpected(std::move(result58.error()));
        worldStartPacket->templateData = std::move(*result58);
    }

    auto result59 = sky_->write_update(0, netRules);
    if (!result59)
        return std::unexpected(std::move(result59.error()));
    std::tie(worldStartPacket->skyData, clientInfo->skyNetVersion) = std::move(*result59);
    auto result60 = weather_for_domain_(clientInfo->weatherDomain)->write_update(0, netRules);
    if (!result60)
        return std::unexpected(std::move(result60.error()));
    std::tie(worldStartPacket->weatherData, clientInfo->weatherNetVersion) = std::move(*result60);
    worldStartPacket->playerStart = playerStart;
    worldStartPacket->playerRespawn = playerStart_;
    worldStartPacket->respawnInWorld = respawnInWorld_;
    worldStartPacket->worldProperties = worldProperties_;
    worldStartPacket->dungeonIdGravity = dungeonIdGravity_;
    worldStartPacket->dungeonIdBreathable = dungeonIdBreathable_;
    worldStartPacket->protectedDungeonIds = protectedDungeonIds_;
    worldStartPacket->clientId = clientId;
    worldStartPacket->localInterpolationMode = isLocal;
    clientInfo->outgoingPackets.push_back(worldStartPacket);

    auto result61 = centralStructure_.store();
    if (!result61)
        return std::unexpected(std::move(result61.error()));
    clientInfo->outgoingPackets.push_back(
        std::make_shared<CentralStructureUpdatePacket>(std::move(*result61)));

    for (auto&& p : scriptContexts_) {
        auto result62 = recover_lua_script_error(p.second->invoke("addClient", clientId, isLocal));
        if (!result62)
            return std::unexpected(std::move(result62.error()));
    }

    return true;
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::remove_client(ConnectionId clientId) {
    auto result63 = clientInfo_.get(clientId);
    if (!result63)
        return std::unexpected(std::move(result63.error()));
    auto const& info = result63->get();

    for (auto&& p : scriptContexts_) {
        auto result64 = recover_lua_script_error(p.second->invoke("removeClient", clientId));
        if (!result64)
            return std::unexpected(std::move(result64.error()));
    }

    for (auto const& entityId : entityMap_->entity_ids()) {
        if (connection_for_entity(entityId) == clientId) {
            auto result65 = remove_entity(entityId, false);
            if (!result65)
                return std::unexpected(std::move(result65.error()));
        }
    }

    for (auto route = entityMessageResponses_.begin(); route != entityMessageResponses_.end();) {
        auto const& reply = route->second;
        if (reply.expectedSender != clientId) {
            if (std::holds_alternative<ClientEntityReply>(reply.destination) &&
                std::get<ClientEntityReply>(reply.destination).requester == clientId)
                route = entityMessageResponses_.erase(route);
            else
                ++route;
            continue;
        }

        auto destination = std::move(route->second.destination);
        route = entityMessageResponses_.erase(route);
        if (std::holds_alternative<ClientEntityReply>(destination)) {
            auto const& target = std::get<ClientEntityReply>(destination);
            if (auto requester = clientInfo_.value(target.requester))
                requester->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(String(
                                                                      "Client disconnected")),
                                                                  target.requestUuid));
        } else if (auto failed =
                       std::get<RpcPromiseKeeper<Json>>(destination).fail("Client disconnected");
                   !failed) {
            return std::unexpected(std::move(failed.error()));
        }
    }

    auto packets = std::move(info->outgoingPackets);
    auto subWorldId = info->subWorldId;
    info->detached = true;
    clientInfo_.remove(clientId);
    entityMessagePromises_.discard_if(
        [clientId](auto const& key) { return key.first == clientId; });

    packets.push_back(std::make_shared<WorldStopPacket>("Removed"));
    if (subWorldId == MAIN_CLIENT_WORLD_ID) {
        return packets;
    } else {
        return List<std::shared_ptr<Packet>>{
            std::make_shared<ClientSubWorldPackets>(subWorldId, std::move(packets))};
    }
}

List<ConnectionId> WorldServer::client_ids() const {
    return clientInfo_.keys();
}

bool WorldServer::has_client(ConnectionId clientId) const {
    return clientInfo_.contains(clientId);
}

RectF WorldServer::client_window(ConnectionId clientId) const {
    auto i = clientInfo_.find(clientId);
    if (i != clientInfo_.end())
        return RectF(i->second->clientState->window());
    else
        return RectF::null();
}

List<RectF> WorldServer::client_windows() const {
    List<RectF> windows;
    windows.reserve(clientInfo_.size());
    for (auto const& entry : clientInfo_)
        windows.emplace_back(entry.second->clientState->window());
    return windows;
}

std::shared_ptr<Player> WorldServer::client_player(ConnectionId clientId) const {
    auto i = clientInfo_.find(clientId);
    if (i != clientInfo_.end())
        return get<Player>(i->second->clientState->player_id());
    else
        return {};
}

ClientSubWorldId WorldServer::client_sub_world(ConnectionId clientId) const {
    auto i = clientInfo_.find(clientId);
    if (i != clientInfo_.end())
        return i->second->subWorldId;
    else
        return 0;
}

List<EntityId> WorldServer::players() const {
    List<EntityId> playerIds;
    for (auto const& pair : clientInfo_)
        playerIds.push_back(pair.second->clientState->player_id());
    return playerIds;
}

std::expected<void, StarException>
WorldServer::handle_incoming_packets(ConnectionId clientId,
                                     List<std::shared_ptr<Packet>> const& packets) {
    auto result66 = clientInfo_.get(clientId);
    if (!result66)
        return std::unexpected(std::move(result66.error()));
    std::shared_ptr<ClientInfo> clientInfo = result66->get();
    auto& root = this->root();
    std::shared_ptr<EntityFactory const> entityFactory;
    auto acquireEntityFactory = [&]() -> std::expected<void, StarException> {
        if (!entityFactory) {
            auto loaded = root.entity_factory();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            entityFactory = std::move(*loaded);
        }
        return {};
    };
    auto result68 = root.item_database();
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
            clientInfo->interpolationTracker.receive_time_update(heartbeat->remoteTime);
        } else if (auto wcsPacket = as<WorldClientStateUpdatePacket>(packet)) {
            auto result69 = clientInfo->clientState->read_delta(wcsPacket->worldClientStateDelta);
            if (!result69)
                return std::unexpected(std::move(result69.error()));

            // Need to send all sectors that are now in the client window but were not
            // in the old
            HashSet<ServerTileSectorArray::Sector> oldSectors =
                std::exchange(clientInfo->activeSectors, {});

            auto result70 = clientInfo->monitoring_regions(entityMap_);
            if (!result70)
                return std::unexpected(std::move(result70.error()));
            for (auto const& monitoredRegion : std::move(*result70)) {
                auto result71 = tileArray_->valid_sectors_for(monitoredRegion);
                if (!result71)
                    return std::unexpected(std::move(result71.error()));
                clientInfo->activeSectors.insert_range(std::move(*result71));
            }

            clientInfo->pendingSectors.insert_range(
                clientInfo->activeSectors.difference(oldSectors));
        } else if (auto mtpacket = as<ModifyTileListPacket>(packet)) {
            auto liquidsDatabase = this->root().liquids_database();
            if (!liquidsDatabase)
                return std::unexpected(std::move(liquidsDatabase.error()));
            auto result73 = this->root().material_database();
            if (!result73)
                return std::unexpected(std::move(result73.error()));
            auto materialDb = std::move(*result73);
            TileModificationList sanitized;
            TileModificationList rejected;
            sanitized.reserve(mtpacket->modifications.size());
            for (auto const& pair : mtpacket->modifications) {
                bool ok = true;
                if (std::holds_alternative<PlaceLiquid>(pair.second))
                    ok = (*liquidsDatabase)
                             ->is_valid_liquid_id(std::get<PlaceLiquid>(pair.second).liquid);
                else if (std::holds_alternative<PlaceMaterial>(pair.second))
                    ok = materialDb->is_valid_material_id(
                        std::get<PlaceMaterial>(pair.second).material);
                else if (std::holds_alternative<PlaceMod>(pair.second))
                    ok = materialDb->is_valid_mod_id(std::get<PlaceMod>(pair.second).mod);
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
            auto result75 = apply_tile_modifications(sanitized, mtpacket->allowEntityOverlap);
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
            auto materialDb = std::move(*result76);
            TileModificationList sanitized;
            TileModificationList rejected;
            for (auto const& pair : rtpacket->modifications) {
                bool ok = true;
                if (std::holds_alternative<PlaceMaterial>(pair.second))
                    ok = materialDb->is_valid_material_id(
                        std::get<PlaceMaterial>(pair.second).material);
                if (ok)
                    sanitized.push_back(pair);
                else {
                    rejected.push_back(pair);
                }
            }
            auto result77 = replace_tiles(sanitized, rtpacket->tileDamage, rtpacket->applyDamage);
            if (!result77)
                return std::unexpected(std::move(result77.error()));
            auto unappliedModifications = std::move(*result77);
            unappliedModifications.append_range(rejected);
            if (!unappliedModifications.empty())
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<TileModificationFailurePacket>(unappliedModifications));
        } else if (auto dtgpacket = as<DamageTileGroupPacket>(packet)) {
            auto result78 =
                damage_tiles(dtgpacket->tilePositions, dtgpacket->layer, dtgpacket->sourcePosition,
                             dtgpacket->tileDamage, dtgpacket->sourceEntity);
            if (!result78)
                return std::unexpected(std::move(result78.error()));
        } else if (auto clpacket = as<CollectLiquidPacket>(packet)) {
            auto liquidsDatabase = this->root().liquids_database();
            if (!liquidsDatabase)
                return std::unexpected(std::move(liquidsDatabase.error()));
            if (!(*liquidsDatabase)->is_valid_liquid_id(clpacket->liquidId)) {
                auto result80 =
                    this->root().logger().warn("WorldServer: dropped CollectLiquid with invalid "
                                               "liquid id {} from client {}",
                                               clpacket->liquidId, clientId);
                if (!result80)
                    return std::unexpected(std::move(result80.error()));
                continue;
            }
            auto result81 = collect_liquid(clpacket->tilePositions, clpacket->liquidId);
            if (!result81)
                return std::unexpected(std::move(result81.error()));
            if (auto item = std::move(*result81))
                clientInfo->outgoingPackets.push_back(std::make_shared<GiveItemPacket>(item));
        } else if (auto spawn = as<SpawnEntityPacket>(packet)) {
            if (auto acquired = acquireEntityFactory(); !acquired)
                return std::unexpected(std::move(acquired.error()));
            auto acceptEntity = [&, &world = *this]() -> std::expected<void, StarException> {
                auto const rules = clientInfo->clientState->net_compatibility_rules();
                auto loaded =
                    entityFactory->net_load_entity(spawn->entityType, spawn->storeData, rules);
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                if (auto state = (*loaded)->read_net_state(spawn->firstNetState, 0.0f, rules);
                    !state)
                    return std::unexpected(std::move(state.error()));
                return world.add_entity(*loaded);
            };
            if (auto accepted = acceptEntity(); !accepted) {
                auto logged =
                    root.logger().warn_exception(Star::format("WorldServer: rejected SpawnEntity "
                                                              "from client {}",
                                                              clientId),
                                                 ExceptionDiagnostic(accepted.error()));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
            }
        } else if (auto requestDrop = as<RequestDropPacket>(packet)) {
            if (auto drop = entityMap_->get<ItemDrop>(requestDrop->dropEntityId);
                drop && drop->is_master()) {
                auto taken = drop->take_by(clientInfo->clientState->player_id());
                if (!taken)
                    return std::unexpected(std::move(taken.error()));
                if (*taken)
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<GiveItemPacket>((*taken)->descriptor()));
            }
        } else if (auto hit = as<HitRequestPacket>(packet)) {
            auto owner = hit->remoteHitRequest.destination_connection();
            if (!owner)
                return std::unexpected(
                    WorldServerException("Hit request has no owning connection"));
            if (*owner == SERVER_CONNECTION_ID) {
                auto result86 = damageManager_->push_remote_hit_request(hit->remoteHitRequest);
                if (!result86)
                    return std::unexpected(std::move(result86.error()));
            } else {
                auto destination = clientInfo_.get(*owner);
                if (!destination)
                    return std::unexpected(std::move(destination.error()));
                destination->get()->outgoingPackets.push_back(
                    std::make_shared<HitRequestPacket>(hit->remoteHitRequest));
            }
        } else if (auto damage = as<DamageRequestPacket>(packet)) {
            auto owner = damage->remoteDamageRequest.destination_connection();
            if (!owner)
                return std::unexpected(
                    WorldServerException("Damage request has no owning connection"));
            if (*owner == SERVER_CONNECTION_ID) {
                auto result87 =
                    damageManager_->push_remote_damage_request(damage->remoteDamageRequest);
                if (!result87)
                    return std::unexpected(std::move(result87.error()));
            } else {
                auto destination = clientInfo_.get(*owner);
                if (!destination)
                    return std::unexpected(std::move(destination.error()));
                destination->get()->outgoingPackets.push_back(
                    std::make_shared<DamageRequestPacket>(damage->remoteDamageRequest));
            }
        } else if (auto damage = as<DamageNotificationPacket>(packet)) {
            auto result88 =
                damageManager_->push_remote_damage_notification(damage->remoteDamageNotification);
            if (!result88)
                return std::unexpected(std::move(result88.error()));
            for (auto const& pair : clientInfo_) {
                if (pair.first != clientId &&
                    pair.second->needs_damage_notification(damage->remoteDamageNotification))
                    pair.second->outgoingPackets.push_back(
                        std::make_shared<DamageNotificationPacket>(
                            damage->remoteDamageNotification));
            }
        } else if (auto entityInteract = as<EntityInteractPacket>(packet)) {
            auto targetOwner = connection_for_entity(entityInteract->interactRequest.targetId);
            if (!targetOwner)
                return std::unexpected(
                    WorldServerException("Interaction target has no owning connection"));
            if (*targetOwner == SERVER_CONNECTION_ID) {
                auto result89 = interact(entityInteract->interactRequest);
                if (!result89)
                    return std::unexpected(std::move(result89.error()));
                auto result90 = std::move(*result89).result();
                if (!result90)
                    return std::unexpected(std::move(result90.error()));
                auto interactResult = std::move(*result90);
                auto result91 = take_optional(interactResult);
                if (!result91)
                    return std::unexpected(std::move(result91.error()));
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<EntityInteractResultPacket>(std::move(*result91),
                                                                 entityInteract->requestId,
                                                                 entityInteract->interactRequest
                                                                     .sourceId));
            } else {
                auto result92 = clientInfo_.get(*targetOwner);
                if (!result92)
                    return std::unexpected(std::move(result92.error()));
                auto const& forwardClientInfo = result92->get();
                forwardClientInfo->outgoingPackets.push_back(entityInteract);
            }
        } else if (auto interactResult = as<EntityInteractResultPacket>(packet)) {
            auto sourceOwner = connection_for_entity(interactResult->sourceEntityId);
            if (!sourceOwner)
                return std::unexpected(
                    WorldServerException("Interaction source has no owning connection"));
            auto result93 = clientInfo_.get(*sourceOwner);
            if (!result93)
                return std::unexpected(std::move(result93.error()));
            auto const& forwardClientInfo = result93->get();
            forwardClientInfo->outgoingPackets.push_back(interactResult);
        } else if (auto entityCreate = as<EntityCreatePacket>(packet)) {
            auto legalEntityId = entity_id_in_space(entityCreate->entityId, clientInfo->clientId);
            if (!legalEntityId)
                return std::unexpected(std::move(legalEntityId.error()));
            if (!*legalEntityId) {
                return std::unexpected(
                    WorldServerException::format("WorldServer received entity create packet with "
                                                 "illegal entity id {}.",
                                                 entityCreate->entityId));
            } else {
                if (auto acquired = acquireEntityFactory(); !acquired)
                    return std::unexpected(std::move(acquired.error()));
                auto acceptEntity = [&, &world = *this]() -> std::expected<void, StarException> {
                    if (world.entityMap_->entity(entityCreate->entityId)) {
                        auto logged = world.root()
                                          .logger()
                                          .error("WorldServer received duplicate entity create "
                                                 "packet from client, deleting old entity {}",
                                                 entityCreate->entityId);
                        if (!logged)
                            return std::unexpected(std::move(logged.error()));
                        if (auto result = world.remove_entity(entityCreate->entityId, false);
                            !result)
                            return std::unexpected(std::move(result.error()));
                    }
                    auto netRules = clientInfo->clientState->net_compatibility_rules();
                    auto loaded = entityFactory->net_load_entity(entityCreate->entityType,
                                                                 entityCreate->storeData, netRules);
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    auto entity = std::move(*loaded);
                    if (auto result =
                            entity->read_net_state(entityCreate->firstNetState, 0.0f, netRules);
                        !result)
                        return std::unexpected(std::move(result.error()));

                    bool published = false;
                    auto reject = [&](StarException error) -> std::expected<void, StarException> {
                        if (published)
                            world.entityMap_->remove_entity(entity->entity_id());
                        if (auto result = entity->uninit(); !result)
                            error = error.with_context(
                                Star::format("Error uninitializing rejected slave entity: {}",
                                             result.error().what()));
                        return std::unexpected(std::move(error));
                    };
                    if (auto result =
                            entity->init(world, entityCreate->entityId, EntityMode::Slave);
                        !result)
                        return reject(std::move(result.error()));
                    if (auto result = world.entityMap_->add_entity(entity); !result)
                        return reject(std::move(result.error()));
                    published = true;
                    if (clientInfo->interpolationTracker.interpolation_enabled()) {
                        if (auto result = entity->enable_interpolation(
                                clientInfo->interpolationTracker.extrapolation_hint());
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
        } else if (auto entityUpdateSet = as<EntityUpdateSetPacket>(packet)) {
            auto const interpolationLeadTime =
                clientInfo->interpolationTracker.interpolation_lead_time();
            auto const rules = clientInfo->clientState->net_compatibility_rules();
            auto const& deltas = entityUpdateSet->deltas;
            ByteArray const emptyDelta;
            auto applied = entityMap_->for_all_entities(
                [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                    auto const entityId = entity->entity_id();
                    if (connection_for_entity(entityId) != clientId)
                        return {};
                    if constexpr (Star::DEBUG_ENABLED)
                        Star::star_assert_failed((entity->is_slave()));
                    auto const delta = deltas.find_ref(entityId);
                    return entity->read_net_state(delta ? delta->get() : emptyDelta,
                                                  interpolationLeadTime, rules);
                });
            if (!applied)
                return std::unexpected(std::move(applied.error()));
            clientInfo->pendingForward = true;
        } else if (auto entityDestroy = as<EntityDestroyPacket>(packet)) {
            if (auto entity = entityMap_->entity(entityDestroy->entityId)) {
                auto result103 =
                    entity
                        ->read_net_state(entityDestroy->finalNetState,
                                         clientInfo->interpolationTracker.interpolation_lead_time(),
                                         clientInfo->clientState->net_compatibility_rules());
                if (!result103)
                    return std::unexpected(std::move(result103.error()));
                // Before destroying the entity, we should make sure that the entity is
                // using the absolute latest data, so we disable interpolation.
                auto result104 = entity->disable_interpolation();
                if (!result104)
                    return std::unexpected(std::move(result104.error()));
                auto result105 = remove_entity(entityDestroy->entityId, entityDestroy->death);
                if (!result105)
                    return std::unexpected(std::move(result105.error()));
            }
        } else if (auto disconnectWires = as<DisconnectAllWiresPacket>(packet)) {
            auto result106 = at_tile<WireEntity>(disconnectWires->entityPosition);
            if (!result106)
                return std::unexpected(std::move(result106.error()));
            for (auto const& wireEntity : std::move(*result106)) {
                auto result107 = wireEntity->connections_for_node(disconnectWires->wireNode);
                if (!result107)
                    return std::unexpected(std::move(result107.error()));
                for (auto connection : std::move(*result107)) {
                    auto result108 =
                        wireEntity->remove_node_connection(disconnectWires->wireNode, connection);
                    if (!result108)
                        return std::unexpected(std::move(result108.error()));
                    auto result109 = at_tile<WireEntity>(connection.entityLocation);
                    if (!result109)
                        return std::unexpected(std::move(result109.error()));
                    for (auto const& connectedEntity : std::move(*result109)) {
                        auto result110 =
                            connectedEntity
                                ->remove_node_connection({.direction = other_wire_direction(
                                                              disconnectWires->wireNode.direction),
                                                          .nodeIndex = connection.nodeIndex},
                                                         WireConnection{.entityLocation =
                                                                            disconnectWires
                                                                                ->entityPosition,
                                                                        .nodeIndex =
                                                                            disconnectWires
                                                                                ->wireNode
                                                                                .nodeIndex});
                        if (!result110)
                            return std::unexpected(std::move(result110.error()));
                    }
                }
            }
        } else if (auto connectWire = as<ConnectWirePacket>(packet)) {
            auto result111 = at_tile<WireEntity>(connectWire->inputConnection.entityLocation);
            if (!result111)
                return std::unexpected(std::move(result111.error()));
            for (auto const& source : std::move(*result111)) {
                auto result112 = at_tile<WireEntity>(connectWire->outputConnection.entityLocation);
                if (!result112)
                    return std::unexpected(std::move(result112.error()));
                for (auto const& target : std::move(*result112)) {
                    auto result113 =
                        source->add_node_connection(WireNode{.direction = WireDirection::Input,
                                                             .nodeIndex =
                                                                 connectWire->inputConnection
                                                                     .nodeIndex},
                                                    connectWire->outputConnection);
                    if (!result113)
                        return std::unexpected(std::move(result113.error()));
                    auto result114 =
                        target->add_node_connection(WireNode{.direction = WireDirection::Output,
                                                             .nodeIndex =
                                                                 connectWire->outputConnection
                                                                     .nodeIndex},
                                                    connectWire->inputConnection);
                    if (!result114)
                        return std::unexpected(std::move(result114.error()));
                }
            }
        } else if (auto findUniqueEntity = as<FindUniqueEntityPacket>(packet)) {
            auto result115 = worldStorage_->find_unique_entity(findUniqueEntity->uniqueEntityId);
            if (!result115)
                return std::unexpected(std::move(result115.error()));
            clientInfo->outgoingPackets.push_back(
                std::make_shared<FindUniqueEntityResponsePacket>(findUniqueEntity->uniqueEntityId,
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
                    auto warpAction = parse_warp_action(*warpString);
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
                auto radioDatabase = this->root().radio_message_database();
                if (!radioDatabase)
                    return std::unexpected(std::move(radioDatabase.error()));
                auto validated =
                    (*radioDatabase)->validate_radio_message(entityMessagePacket->args[0]);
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
            if (std::holds_alternative<EntityId>(entityMessagePacket->entityId))
                entity = entityMap_->entity(std::get<EntityId>(entityMessagePacket->entityId));
            else {
                auto result137 =
                    load_unique_entity(std::get<String>(entityMessagePacket->entityId));
                if (!result137)
                    return std::unexpected(std::move(result137.error()));
                entity = entityMap_->entity(std::move(*result137));
            }

            if (!entity) {
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(
                                                                      String("Unknown entity")),
                                                                  entityMessagePacket->uuid));
            } else if (entity->is_master()) {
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
                        entityMessagePromises_.insert_or_assign({clientId,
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
                auto owner = connection_for_entity(entity->entity_id());
                if (!owner) {
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<
                            EntityMessageResponsePacket>(std::unexpected(String(
                                                             "Entity has no owning connection")),
                                                         entityMessagePacket->uuid));
                } else if (auto destination = clientInfo_.value(*owner)) {
                    // Client-generated UUIDs are scoped to the requester; the owner sees a world-unique route.
                    entityMessagePacket->uuid = register_entity_reply_(
                        {*owner, ClientEntityReply{clientId, entityMessagePacket->uuid}});
                    entityMessagePacket->fromConnection = clientId;
                    destination->outgoingPackets.push_back(std::move(entityMessagePacket));
                } else {
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<EntityMessageResponsePacket>(std::unexpected(String(
                                                                          "Client disconnected")),
                                                                      entityMessagePacket->uuid));
                }
            }
        } else if (auto responsePacket = as<EntityMessageResponsePacket>(packet)) {
            auto route = entityMessageResponses_.find(responsePacket->uuid);
            if (route == entityMessageResponses_.end()) {
                auto logged =
                    root.logger().warn("EntityMessageResponse received for unknown context [{}]!",
                                       responsePacket->uuid.hex());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                continue;
            }
            if (route->second.expectedSender != clientId) {
                auto logged = root.logger().warn("EntityMessageResponse received from unexpected "
                                                 "connection {} for context [{}]!",
                                                 clientId, responsePacket->uuid.hex());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                continue;
            }

            auto destination = std::move(route->second.destination);
            entityMessageResponses_.erase(route);
            if (std::holds_alternative<ClientEntityReply>(destination)) {
                auto const& target = std::get<ClientEntityReply>(destination);
                if (auto requester = clientInfo_.value(target.requester)) {
                    responsePacket->uuid = target.requestUuid;
                    requester->outgoingPackets.push_back(std::move(responsePacket));
                }
            } else {
                auto& keeper = std::get<RpcPromiseKeeper<Json>>(destination);
                auto settled = responsePacket->response
                                   ? keeper.fulfill(*responsePacket->response)
                                   : keeper.fail(responsePacket->response.error());
                if (!settled)
                    return std::unexpected(std::move(settled.error()));
            }
        } else if (auto pingPacket = as<PingPacket>(packet)) {
            clientInfo->outgoingPackets.push_back(std::make_shared<PongPacket>(pingPacket->time));
        } else if (auto updateWorldProperties = as<UpdateWorldPropertiesPacket>(packet)) {
            // Kae: Properties set to null (nil from Lua) should be erased instead of lingering around
            for (auto&& pair : updateWorldProperties->updatedProperties) {
                if (pair.second.is_null())
                    worldProperties_.erase(pair.first);
                else {
                    worldProperties_[pair.first] = pair.second;
                }
            }
            for (auto const& pair : clientInfo_)
                pair.second->outgoingPackets.push_back(
                    std::make_shared<UpdateWorldPropertiesPacket>(
                        updateWorldProperties->updatedProperties));
        } else if (auto updateWorldTemplate = as<UpdateWorldTemplatePacket>(packet)) {
            if (!clientInfo->admin)
                continue;
            // nuh-uh!

            auto result143 = WorldTemplate::create(this->root(), updateWorldTemplate->templateData);
            if (!result143)
                return std::unexpected(std::move(result143.error()));
            auto newWorldTemplate = std::move(*result143);
            auto result144 = set_template(newWorldTemplate);
            if (!result144)
                return std::unexpected(std::move(result144.error()));
            // setTemplate re-adds all clients currently, update clientInfo
            auto result145 = clientInfo_.get(clientId);
            if (!result145)
                return std::unexpected(std::move(result145.error()));
            clientInfo = result145->get();
        } else {
            auto typeName = packet_type_name(packet->type());
            if (!typeName)
                return std::unexpected(std::move(typeName.error()));
            auto result147 =
                this->root()
                    .logger()
                    .warn("UniverseServer: Dropping unexpected {} packet from client", *typeName);
            if (!result147)
                return std::unexpected(std::move(result147.error()));
        }
    }
    return {};
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::get_outgoing_packets(ConnectionId clientId) {
    auto result148 = clientInfo_.get(clientId);
    if (!result148)
        return std::unexpected(std::move(result148.error()));
    auto const& clientInfo = result148->get();
    if (clientInfo->subWorldId == MAIN_CLIENT_WORLD_ID) {
        return std::move(clientInfo->outgoingPackets);
    } else {
        return List<std::shared_ptr<Packet>>{
            std::make_shared<ClientSubWorldPackets>(clientInfo->subWorldId,
                                                    std::move(clientInfo->outgoingPackets))};
    }
}

bool WorldServer::send_packet(ConnectionId clientId, std::shared_ptr<Packet> const& packet) {
    if (auto clientInfo = clientInfo_.find_ref(clientId)) {
        clientInfo->get()->outgoingPackets.push_back(packet);
        return true;
    }
    return false;
}

MessageResponseResult WorldServer::receive_message(ConnectionId fromConnection,
                                                   String const& message, JsonArray const& args) {
    for (auto const& entry : scriptContexts_) {
        auto response = recover_lua_script_error(
            entry.second->handle_message(message, fromConnection == SERVER_CONNECTION_ID, args));
        if (!response || *response)
            return response;
    }
    return std::nullopt;
}

WorldServerFidelity WorldServer::fidelity() const {
    return fidelity_;
}

std::expected<void, StarException> WorldServer::set_fidelity(WorldServerFidelity fidelity) {
    if (fidelity_ != fidelity) {
        updateTimings_ = {};
        processingLimits_ = {};
    }
    fidelity_ = fidelity;
    auto result150 = serverConfig_.get("fidelitySettings");
    if (!result150)
        return std::unexpected(std::move(result150.error()));
    if (!WORLD_SERVER_FIDELITY_NAMES)
        return std::unexpected(WORLD_SERVER_FIDELITY_NAMES.error());
    auto result151 = (*WORLD_SERVER_FIDELITY_NAMES).get_right(fidelity_);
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
    if (!identity || !fidelityConfigIdentity_ ||
        std::addressof(identity->get()) != std::addressof(fidelityConfigIdentity_->get())) {
        updateTimings_ = {};
        processingLimits_ = {};
    }
    fidelityConfigIdentity_ = identity;
    fidelityConfig_ = std::move(*result152);
    return {};
}

bool WorldServer::should_expire() {
    if (!clientInfo_.empty()) {
        expiryTimer_.reset();
        return false;
    }

    return expiryTimer_.ready();
}

void WorldServer::set_expiry_time(float expiryTime) {
    expiryTimer_ = GameTimer(expiryTime);
}

float WorldServer::expiry_time() {
    return expiryTimer_.remaining;
}

List<EntityId> WorldServer::entity_ids() const {
    return entityMap_->entity_ids();
}

std::expected<void, StarException> WorldServer::update(float dt) {
    currentTime_ += dt;
    ++currentStep_;
    for (auto const& pair : clientInfo_)
        pair.second->interpolationTracker.update(currentTime_);

    List<WorldAction> triggeredActions;
    timers_.filter([&triggeredActions, dt](std::pair<float, WorldAction>& timer) {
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

    auto result154 = spawner_->update(dt);
    if (!result154)
        return std::unexpected(std::move(result154.error()));

    bool const doBreakChecks =
        tileEntityBreakCheckTimer_.wrap_tick(dt) && std::exchange(needsGlobalBreakCheck_, false);

    List<EntityId> toRemove;
    auto result162 = entityMap_->update_all_entities(
        [&, &world = *this](
            std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            auto result155 = entity->update(dt, world.currentStep_);
            if (!result155)
                return std::unexpected(std::move(result155.error()));

            if (auto tileEntity = as<TileEntity>(entity)) {
                // Only do break checks on objects if all sectors the object touches
                // *and surrounding sectors* are active.  Objects that this object
                // rests on can be up to an entire sector large in any direction.
                if (doBreakChecks) {
                    auto active =
                        world.region_active(RectI::integral(tileEntity->meta_bound_box().translated(
                                                                tileEntity->position()))
                                                .padded(WORLD_SECTOR_SIZE));
                    if (!active)
                        return std::unexpected(std::move(active.error()));
                    if (*active) {
                        auto broken = tileEntity->check_broken();
                        if (!broken)
                            return std::unexpected(std::move(broken.error()));
                    }
                }
                auto result159 = world.update_tile_entity_tiles(tileEntity);
                if (!result159)
                    return std::unexpected(std::move(result159.error()));
            }

            auto result161 = entity->should_destroy();
            if (!result161)
                return std::unexpected(std::move(result161.error()));
            if (std::move(*result161) && entity->entity_mode() == EntityMode::Master)
                toRemove.push_back(entity->entity_id());
            return {};
        },
        [](std::shared_ptr<Entity> const& a, std::shared_ptr<Entity> const& b) {
            return a->entity_type() < b->entity_type();
        });
    if (!result162)
        return std::unexpected(std::move(result162.error()));

    for (auto&& pair : scriptContexts_) {
        auto result163 = recover_lua_script_error(pair.second->update(pair.second->update_dt(dt)));
        if (!result163)
            return std::unexpected(std::move(result163.error()));
    }

    auto result164 = update_damage_(dt);
    if (!result164)
        return std::unexpected(std::move(result164.error()));
    auto result165 = should_run_this_step_(UpdateTiming::Wiring);
    if (!result165)
        return std::unexpected(std::move(result165.error()));
    if (std::move(*result165)) {
        auto result166 = wireProcessor_->process();
        if (!result166)
            return std::unexpected(std::move(result166.error()));
    }

    auto result167 = sky_->update(dt);
    if (!result167)
        return std::unexpected(std::move(result167.error()));

    StringMap<List<RectI>> weatherClientWindows;
    List<RectI> clientMonitoringRegions;
    for (auto const& pair : clientInfo_) {
        auto window = pair.second->clientState->window();
        if (!window.is_empty()) {
            auto result168 = worldTemplate_->weather_layer_at(
                Vec2I::floor(pair.second->clientState->window_center()));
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
        auto result169 = pair.second->monitoring_regions(entityMap_);
        if (!result169)
            return std::unexpected(std::move(result169.error()));
        for (auto const& region : std::move(*result169)) {
            auto result170 = geometry_.split_rect(region);
            if (!result170)
                return std::unexpected(std::move(result170.error()));
            clientMonitoringRegions.append_range(std::move(*result170));
        }
    }

    for (auto const& pair : weatherDomains_) {
        pair.second->set_client_visible_regions(weatherClientWindows.value(pair.first, {}));
        auto result171 = pair.second->update(dt);
        if (!result171)
            return std::unexpected(std::move(result171.error()));
        for (auto projectile : pair.second->pull_new_projectiles()) {
            auto result172 = add_entity(std::move(projectile));
            if (!result172)
                return std::unexpected(std::move(result172.error()));
        }
    }

    auto result173 = should_run_this_step_(UpdateTiming::Liquid);
    if (!result173)
        return std::unexpected(std::move(result173.error()));
    if (std::move(*result173)) {
        auto result174 = processing_limit_(ProcessingLimit::Liquid);
        if (!result174)
            return std::unexpected(std::move(result174.error()));
        liquidEngine_->set_processing_limit(std::move(*result174));
        liquidEngine_->set_no_processing_limit_regions(std::move(clientMonitoringRegions));
        auto result175 = liquidEngine_->update();
        if (!result175)
            return std::unexpected(std::move(result175.error()));
    }

    auto result176 = should_run_this_step_(UpdateTiming::FallingBlocks);
    if (!result176)
        return std::unexpected(std::move(result176.error()));
    if (std::move(*result176)) {
        auto updated = fallingBlocksAgent_->update();
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    auto result178 = should_run_this_step_(UpdateTiming::BlockDamage);
    if (!result178)
        return std::unexpected(std::move(result178.error()));
    if (auto delta = std::move(*result178)) {
        auto result179 = update_damaged_blocks_(*delta * dt);
        if (!result179)
            return std::unexpected(std::move(result179.error()));
    }

    auto result180 = should_run_this_step_(UpdateTiming::StorageTick);
    if (!result180)
        return std::unexpected(std::move(result180.error()));
    if (auto delta = std::move(*result180)) {
        auto result181 =
            worldStorage_->tick(*delta * this->root().timing().timeStep, std::cref(worldId_));
        if (!result181)
            return std::unexpected(std::move(result181.error()));
    }

    auto result182 = should_run_this_step_(UpdateTiming::StorageGenerate);
    if (!result182)
        return std::unexpected(std::move(result182.error()));
    if (auto delta = std::move(*result182)) {
        auto result183 = processing_limit_(ProcessingLimit::StorageGenerate);
        if (!result183)
            return std::unexpected(std::move(result183.error()));
        auto result184 =
            worldStorage_
                ->generate_queue(std::move(*result183), [&world = *this](WorldStorage::Sector a,
                                                                         WorldStorage::Sector b) {
                    auto distanceToClosestPlayer = [&world](WorldStorage::Sector sector) {
                        Vec2F sectorCenter =
                            RectF(*world.worldStorage_->region_for_sector(sector)).center();
                        float distance = std::numeric_limits<float>::max();
                        for (auto const& pair : world.clientInfo_) {
                            if (auto player =
                                    world.get<Player>(pair.second->clientState->player_id()))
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
        auto result185 = remove_entity(entityId, true);
        if (!result185)
            return std::unexpected(std::move(result185.error()));
    }

    if (auto drained =
            entityMessagePromises_.drain([&self = *this](std::pair<ConnectionId, Uuid> const& key,
                                                         std::expected<Json, String> reply) {
                // Disconnect invalidates registrations before the id can be reused.
                if (auto client = self.clientInfo_.find(key.first);
                    client != self.clientInfo_.end())
                    client->second->outgoingPackets.push_back(
                        std::make_shared<EntityMessageResponsePacket>(std::move(reply),
                                                                      key.second));
            });
        !drained)
        return std::unexpected(std::move(drained.error()));
    if (closeAttempted_)
        return {};

    bool const sendRemoteUpdates = entityUpdateTimer_.wrap_tick(dt);
    std::optional<Vec2I> activeRegionPad;
    // These protocol-neutral packets are read-only after construction. Retain
    // them only through this final snapshot phase, never across simulation ticks.
    SectorSnapshotCache sectorSnapshots;
    std::shared_ptr<EntityFactory const> entityFactory;
    for (auto const& pair : clientInfo_) {
        auto result190 = pair.second->monitoring_regions(entityMap_);
        if (!result190)
            return std::unexpected(std::move(result190.error()));
        // Simulation, sector generation and entity removal have finished. Keep
        // this client's regions through the final activation/snapshot phase only.
        for (auto const& monitoredRegion : *result190) {
            if (!activeRegionPad) {
                auto result191 = serverConfig_.get("playerActiveRegionPad");
                if (!result191)
                    return std::unexpected(std::move(result191.error()));
                auto result192 = json_to_vec2i(std::move(*result191));
                if (!result192)
                    return std::unexpected(std::move(result192.error()));
                activeRegionPad = std::move(*result192);
            }
            auto result193 = signal_region(monitoredRegion.padded(*activeRegionPad));
            if (!result193)
                return std::unexpected(std::move(result193.error()));
        }
        // Dungeon activation can synchronously load tiles; ordinary activation
        // only queues future generation and refreshes sector TTLs.
        if (generatingDungeon_)
            sectorSnapshots.clear();
        auto result194 = queue_update_packets_(pair.first, sendRemoteUpdates, *result190,
                                               sectorSnapshots, entityFactory);
        if (!result194)
            return std::unexpected(std::move(result194.error()));
    }
    netStateCache_.clear();

    for (auto& pair : clientInfo_)
        pair.second->pendingForward = false;

    expiryTimer_.tick(dt);

    this->root().log_map().set(Star::format("server_{}_entities", worldId_),
                               Star::format("{} in {} sectors", entityMap_->size(),
                                            tileArray_->loaded_sector_count()));
    this->root().log_map().set(Star::format("server_{}_time", worldId_),
                               Star::format("age = {:4.2f}, day = {:4.2f}/{:4.2f}s", epoch_time(),
                                            time_of_day(), day_length()));
    this->root().log_map().set(Star::format("server_{}_active_liquid", worldId_),
                               liquidEngine_->active_cells());
    this->root().log_map().set(Star::format("server_{}_lua_mem", worldId_),
                               luaRoot_->lua_memory_usage());
    return {};
}

WorldGeometry WorldServer::geometry() const {
    return geometry_;
}

std::uint64_t WorldServer::current_step() const {
    return currentStep_;
}

MaterialId WorldServer::material(Vec2I const& pos, TileLayer layer) const {
    return tileArray_->tile(pos).material(layer);
}

MaterialHue WorldServer::material_hue_shift(Vec2I const& position, TileLayer layer) const {
    auto const& tile = tileArray_->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundHueShift : tile.backgroundHueShift;
}

ModId WorldServer::mod(Vec2I const& pos, TileLayer layer) const {
    return tileArray_->tile(pos).mod(layer);
}

MaterialHue WorldServer::mod_hue_shift(Vec2I const& position, TileLayer layer) const {
    auto const& tile = tileArray_->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundModHueShift : tile.backgroundModHueShift;
}

MaterialColorVariant WorldServer::color_variant(Vec2I const& position, TileLayer layer) const {
    auto const& tile = tileArray_->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundColorVariant
                                          : tile.backgroundColorVariant;
}

std::shared_ptr<Entity> WorldServer::entity(EntityId entityId) const {
    return entityMap_->entity(entityId);
}

std::expected<void, StarException> WorldServer::add_entity(std::shared_ptr<Entity> const& entity,
                                                           EntityId entityId) {
    if (!entity)
        return {};
    if (entity->maybe_world())
        return std::unexpected(
            WorldServerException("Cannot add an entity that is already initialized"));

    auto reservedId = entityMap_->reserve_entity_id(entityId);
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
    if (auto result = entityMap_->add_entity(entity); !result)
        return reject(std::move(result.error()));

    if (auto tileEntity = as<TileEntity>(entity)) {
        if (auto result = update_tile_entity_tiles(tileEntity); !result) {
            entityMap_->remove_entity(*reservedId);
            return reject(std::move(result.error()));
        }
    }
    return {};
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::closest_entity(Vec2F const& center, float radius, EntityFilter selector) const {
    auto result200 = entityMap_->closest_entity(center, radius, selector);
    if (!result200)
        return std::unexpected(std::move(result200.error()));
    return std::move(*result200);
}

std::expected<void, StarException> WorldServer::for_all_entities(EntityCallback callback) const {
    auto result201 = entityMap_->for_all_entities(callback);
    if (!result201)
        return std::unexpected(std::move(result201.error()));
    return {};
}

std::expected<void, StarException> WorldServer::for_each_entity(RectF const& boundBox,
                                                                EntityCallback callback) const {
    auto result202 = entityMap_->for_each_entity(boundBox, callback);
    if (!result202)
        return std::unexpected(std::move(result202.error()));
    return {};
}

std::expected<void, StarException>
WorldServer::for_each_entity_line(Vec2F const& begin, Vec2F const& end,
                                  EntityCallback callback) const {
    auto result203 = entityMap_->for_each_entity_line(begin, end, callback);
    if (!result203)
        return std::unexpected(std::move(result203.error()));
    return {};
}

std::expected<void, StarException>
WorldServer::for_each_entity_at_tile(Vec2I const& pos,
                                     EntityCallbackOf<TileEntity> callback) const {
    auto result204 = entityMap_->for_each_entity_at_tile(pos, callback);
    if (!result204)
        return std::unexpected(std::move(result204.error()));
    return {};
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::find_entity(RectF const& boundBox, EntityFilter entityFilter) const {
    auto result205 = entityMap_->find_entity(boundBox, entityFilter);
    if (!result205)
        return std::unexpected(std::move(result205.error()));
    return std::move(*result205);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::find_entity_line(Vec2F const& begin, Vec2F const& end,
                              EntityFilter entityFilter) const {
    auto result206 = entityMap_->find_entity_line(begin, end, entityFilter);
    if (!result206)
        return std::unexpected(std::move(result206.error()));
    return std::move(*result206);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::find_entity_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> entityFilter) const {
    auto result207 = entityMap_->find_entity_at_tile(pos, entityFilter);
    if (!result207)
        return std::unexpected(std::move(result207.error()));
    return std::move(*result207);
}

std::expected<bool, StarException> WorldServer::tile_is_occupied(Vec2I const& pos, TileLayer layer,
                                                                 bool includeEphemeral,
                                                                 bool checkCollision) const {
    auto result208 = world_impl::tile_is_occupied(tileArray_, entityMap_, pos, layer,
                                                  includeEphemeral, checkCollision);
    if (!result208)
        return std::unexpected(std::move(result208.error()));
    return std::move(*result208);
}

std::expected<CollisionKind, StarException>
WorldServer::tile_collision_kind(Vec2I const& pos) const {
    return world_impl::tile_collision_kind(tileArray_, entityMap_, pos);
}

std::expected<bool, StarException> WorldServer::collision_blocks_satisfy(
    RectI const& region,
    std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate)
    const {
    return world_impl::collision_blocks_satisfy(
        *tileArray_, region, collisionGenerator_,
        [](Vec2I const&, ServerTile const& tile) { return tile.get_collision(); }, predicate);
}

std::expected<bool, StarException>
WorldServer::is_tile_connectable(Vec2I const& pos, TileLayer layer, bool tilesOnly) const {
    return tileArray_->tile(pos).is_connectable(layer, tilesOnly);
}

std::expected<bool, StarException>
WorldServer::point_tile_collision(Vec2F const& point, CollisionSet const& collisionSet) const {
    return tileArray_->tile(Vec2I(point.floor())).is_colliding(collisionSet);
}

std::expected<bool, StarException>
WorldServer::line_tile_collision(Vec2F const& begin, Vec2F const& end,
                                 CollisionSet const& collisionSet) const {
    return world_impl::line_tile_collision(geometry_, *tileArray_, begin, end, collisionSet);
}

std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
WorldServer::line_tile_collision_point(Vec2F const& begin, Vec2F const& end,
                                       CollisionSet const& collisionSet) const {
    return world_impl::line_tile_collision_point(geometry_, *tileArray_, begin, end, collisionSet);
}

std::expected<List<Vec2I>, StarException>
WorldServer::colliding_tiles_along_line(Vec2F const& begin, Vec2F const& end,
                                        CollisionSet const& collisionSet, int maxSize,
                                        bool includeEdges) const {
    return world_impl::colliding_tiles_along_line(geometry_, *tileArray_, begin, end, collisionSet,
                                                  maxSize, includeEdges);
}

std::expected<bool, StarException>
WorldServer::rect_tile_collision(RectI const& region, CollisionSet const& collisionSet) const {
    auto result215 = world_impl::rect_tile_collision(tileArray_, region, collisionSet);
    if (!result215)
        return std::unexpected(std::move(result215.error()));
    return std::move(*result215);
}

LiquidLevel WorldServer::liquid_level(Vec2I const& pos) const {
    return tileArray_->tile(pos).liquid;
}

std::expected<LiquidLevel, StarException> WorldServer::liquid_level(RectF const& region) const {
    return world_impl::liquid_level(*tileArray_, region);
}

std::expected<void, StarException> WorldServer::activate_liquid_region(RectI const& region) {
    liquidEngine_->visit_region(region);
    return {};
}

std::expected<void, StarException> WorldServer::activate_liquid_location(Vec2I const& location) {
    liquidEngine_->visit_location(location);
    return {};
}

void WorldServer::request_global_break_check() {
    needsGlobalBreakCheck_ = true;
}

void WorldServer::set_spawning_enabled(bool spawningEnabled) {
    spawner_->set_active(spawningEnabled);
}

void WorldServer::set_property_listener(String const& propertyName,
                                        WorldPropertyListener listener) {
    worldPropertyListeners_[propertyName] = std::move(listener);
}

std::expected<TileModificationList, StarException>
WorldServer::valid_tile_modifications(TileModificationList const& modificationList,
                                      bool allowEntityOverlap) const {
    auto result218 =
        world_impl::split_tile_modifications(this->root(), entityMap_, modificationList,
                                             allowEntityOverlap, tileGetterFunction_,
                                             [&world = *this](Vec2I pos, TileModification)
                                                 -> std::expected<bool, StarException> {
                                                 return !world.is_tile_protected(pos);
                                             });
    if (!result218)
        return std::unexpected(std::move(result218.error()));
    return std::move(*result218).first;
}

std::expected<TileModificationList, StarException>
WorldServer::apply_tile_modifications(TileModificationList const& modificationList,
                                      bool allowEntityOverlap) {
    auto result219 = do_apply_tile_modifications_(modificationList, allowEntityOverlap);
    if (!result219)
        return std::unexpected(std::move(result219.error()));
    return std::move(*result219);
}

std::expected<bool, StarException>
WorldServer::force_modify_tile(Vec2I const& pos, TileModification const& modification,
                               bool allowEntityOverlap) {
    auto result220 = force_apply_tile_modifications({{pos, modification}}, allowEntityOverlap);
    if (!result220)
        return std::unexpected(std::move(result220.error()));
    return std::move(*result220).empty();
}

std::expected<TileModificationList, StarException>
WorldServer::force_apply_tile_modifications(TileModificationList const& modificationList,
                                            bool allowEntityOverlap) {
    auto result221 = do_apply_tile_modifications_(modificationList, allowEntityOverlap, true);
    if (!result221)
        return std::unexpected(std::move(result221.error()));
    return std::move(*result221);
}

std::expected<bool, StarException> WorldServer::replace_tile(Vec2I const& pos,
                                                             TileModification const& modification,
                                                             TileDamage const& tileDamage) {
    if (is_tile_protected(pos))
        return false;

    auto result223 = world_impl::validate_tile_replacement(this->root(), modification);
    if (!result223)
        return std::unexpected(std::move(result223.error()));
    if (!std::move(*result223))
        return false;

    if (std::holds_alternative<PlaceMaterial>(modification)) {
        auto const& placeMaterial = std::get<PlaceMaterial>(modification);
        auto result224 = is_tile_connectable(pos, placeMaterial.layer, true);
        if (!result224)
            return std::unexpected(std::move(result224.error()));
        if (!std::move(*result224))
            return false;

        if (auto tile = tileArray_->modify_tile(pos)) {
            auto materials = root().material_database();
            if (!materials)
                return std::unexpected(std::move(materials.error()));
            std::optional<TileDamageParameters> combined;
            auto damageParameters =
                world_impl::tile_damage_parameters(**materials, tile->get(), placeMaterial.layer,
                                                   tileDamage.type, combined);
            if (!damageParameters)
                return std::unexpected(std::move(damageParameters.error()));
            bool harvested =
                tileDamage.amount >= 0 &&
                tileDamage.harvestLevel >= damageParameters->get().required_harvest_level();
            auto damage = placeMaterial.layer == TileLayer::Foreground
                              ? tile->get().foregroundDamage
                              : tile->get().backgroundDamage;
            Vec2F dropPosition = center_of_tile(pos);

            auto result226 =
                destroy_block(placeMaterial.layer, pos, harvested,
                              !tile_damage_is_penetrating(damage.damage_type()), false);
            if (!result226)
                return std::unexpected(std::move(result226.error()));
            for (auto const& drop : std::move(*result226)) {
                auto result227 = ItemDrop::create_randomized_drop(this->root(), drop, dropPosition);
                if (!result227)
                    return std::unexpected(std::move(result227.error()));
                auto result228 = add_entity(std::move(*result227), NULL_ENTITY_ID);
                if (!result228)
                    return std::unexpected(std::move(result228.error()));
            }

            return true;
        }
    }

    return false;
}

std::expected<TileModificationList, StarException>
WorldServer::replace_tiles(TileModificationList const& modificationList,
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

                auto result229 = damage_would_destroy(pair.first, layer, tileDamage);
                if (!result229)
                    return std::unexpected(std::move(result229.error()));
                if (std::move(*result229)) {
                    auto result230 = replace_tile(pair.first, pair.second, tileDamage);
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
                damage_tiles(toDamage, layer, Vec2F(), tileDamage, std::optional<EntityId>());
            if (!result231)
                return std::unexpected(std::move(result231.error()));
        }
    } else {
        for (auto pair : modificationList) {
            auto result232 = replace_tile(pair.first, pair.second, tileDamage);
            if (!result232)
                return std::unexpected(std::move(result232.error()));
            if (std::move(*result232))
                success.push_back(pair);
            else {
                failures.push_back(pair);
            }
        }
    }

    auto result233 = do_apply_tile_modifications_(success, true, false, false);
    if (!result233)
        return std::unexpected(std::move(result233.error()));
    failures.append_range(std::move(*result233));

    for (auto pair : success) {
        auto result234 = check_entity_breaks_(RectF::with_size(Vec2F(pair.first), Vec2F(1, 1)));
        if (!result234)
            return std::unexpected(std::move(result234.error()));
        liquidEngine_->visit_location(pair.first);
        fallingBlocksAgent_->visit_location(pair.first);
    }

    return failures;
}

std::expected<bool, StarException>
WorldServer::damage_would_destroy(Vec2I const& pos, TileLayer layer,
                                  TileDamage const& tileDamage) const {
    auto result235 =
        world_impl::damage_would_destroy(this->root(), *tileArray_, pos, layer, tileDamage);
    if (!result235)
        return std::unexpected(std::move(result235.error()));
    return std::move(*result235);
}

std::expected<TileDamageResult, StarException>
WorldServer::damage_tiles(List<Vec2I> const& positions, TileLayer layer,
                          Vec2F const& sourcePosition, TileDamage const& damage,
                          std::optional<EntityId> sourceEntity) {
    Set<Vec2I> positionSet;
    for (auto const& pos : positions)
        positionSet.add(geometry_.xwrap(pos));

    Set<std::shared_ptr<Entity>> damagedEntities;
    auto res = TileDamageResult::None;

    for (auto const& pos : positionSet) {
        if (auto tile = tileArray_->modify_tile(pos)) {
            auto tileDamage = damage;
            if (is_tile_protected(pos))
                tileDamage.type = TileDamageType::Protected;

            auto tileRes = TileDamageResult::None;
            if (layer == TileLayer::Foreground) {
                Vec2I entityDamagePos = pos;
                Set<Vec2I> damagePositionSet = Set<Vec2I>(positionSet);
                if (tile->get().rootSource) {
                    entityDamagePos = *tile->get().rootSource;
                    damagePositionSet.add(entityDamagePos);
                }

                auto result237 = entityMap_->entities_at_tile(entityDamagePos);
                if (!result237)
                    return std::unexpected(std::move(result237.error()));
                for (auto const& entity : *result237) {
                    if (!damagedEntities.contains(entity)) {
                        Set<Vec2I> entitySpacesSet;
                        for (auto const& space : entity->spaces())
                            entitySpacesSet.add(geometry_.xwrap(entity->tile_position() + space));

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
                            if (!ENTITY_TYPE_NAMES)
                                return std::unexpected(ENTITY_TYPE_NAMES.error());
                            auto result240 = (*ENTITY_TYPE_NAMES).get_right(entity->entity_type());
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
                auto damageParameters =
                    world_impl::tile_damage_parameters(**materials, tile->get(), layer,
                                                       tileDamage.type, combined);
                if (!damageParameters)
                    return std::unexpected(std::move(damageParameters.error()));

                if (layer == TileLayer::Foreground && is_real_material(tile->get().foreground)) {
                    if (!tile->get().rootSource || damagedEntities.empty()) {
                        tile->get().foregroundDamage.damage(damageParameters->get(), sourcePosition,
                                                            tileDamage);

                        // if the tile is broken, send a message back to the source entity with position, layer, dungeonId, and whether the tile was harvested
                        if (sourceEntity.has_value() && tile->get().foregroundDamage.dead()) {
                            auto result246 = enum_name<TILE_LAYER_NAMES>(TileLayer::Foreground);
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

                        auto result248 = queue_tile_damage_updates_(pos, TileLayer::Foreground);
                        if (!result248)
                            return std::unexpected(std::move(result248.error()));
                        damagedBlocks_.add(pos);

                        if (tileDamage.type == TileDamageType::Protected)
                            tileRes = TileDamageResult::Protected;
                        else {
                            tileRes = TileDamageResult::Normal;
                        }
                    }
                } else if (layer == TileLayer::Background &&
                           is_real_material(tile->get().background)) {
                    tile->get().backgroundDamage.damage(damageParameters->get(), sourcePosition,
                                                        tileDamage);

                    // if the tile is broken, send a message back to the source entity with position and whether the tile was harvested
                    if (sourceEntity.has_value() && tile->get().backgroundDamage.dead()) {
                        auto result250 = enum_name<TILE_LAYER_NAMES>(TileLayer::Background);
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

                    auto result252 = queue_tile_damage_updates_(pos, TileLayer::Background);
                    if (!result252)
                        return std::unexpected(std::move(result252.error()));
                    damagedBlocks_.add(pos);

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
    return tileArray_->tile(pos).dungeonId;
}

std::expected<bool, StarException> WorldServer::is_player_modified(RectI const& region) const {
    auto result253 =
        tileArray_->tile_satisfies(region,
                                   [](Vec2I const&, ServerTile const& tile)
                                       -> std::expected<bool, StarException> {
                                       return tile.dungeonId == CONSTRUCTION_DUNGEON_ID ||
                                              tile.dungeonId == DESTROYED_BLOCK_DUNGEON_ID;
                                   });
    if (!result253)
        return std::unexpected(std::move(result253.error()));
    return std::move(*result253);
}

std::expected<ItemDescriptor, StarException>
WorldServer::collect_liquid(List<Vec2I> const& tilePositions, LiquidId liquidId) {
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto bucketSize = load_liquid_bucket_size(**assets);
    if (!bucketSize)
        return std::unexpected(std::move(bucketSize.error()));
    if (tilePositions.empty())
        return ItemDescriptor();

    auto liquids = root().liquids_database();
    auto settings = liquids ? (*liquids)->liquid_settings(liquidId) : std::nullopt;
    auto dropCount = settings && settings->get().itemDrop ? settings->get().itemDrop.count() : 0;
    auto maxUnits = std::numeric_limits<std::uint64_t>::max();
    if (!liquids)
        maxUnits = 0;
    else if (dropCount > 1)
        maxUnits /= dropCount;

    auto drainTiles = [&]<bool preflight>() {
        using LiquidCopies = std::unordered_map<Vec2I, LiquidStore, ValueHash<Vec2I>>;
        std::conditional_t<preflight, LiquidCopies, std::monostate> copies;
        SmallVector<std::reference_wrapper<LiquidStore>, 8> pendingTiles;
        std::uint64_t drainedUnits = 0;
        float nextUnit = *bucketSize;

        for (auto const& pos : tilePositions) {
            auto tile = tileArray_->modify_tile(pos);
            if (!tile || tile->get().liquid.liquid != liquidId || is_tile_protected(pos))
                continue;

            std::reference_wrapper<LiquidStore> selected = tile->get().liquid;
            if constexpr (preflight) {
                // Duplicate and wrapped positions have to see earlier drains, including
                // drains of pending tiles. Map entries stay stable across rehashes.
                selected = copies.try_emplace(geometry_.xwrap(pos), selected.get()).first->second;
                if (selected.get().liquid != liquidId)
                    continue;
            }
            auto& liquid = selected.get();
            if (liquid.level >= nextUnit) {
                ++drainedUnits;
                if constexpr (preflight) {
                    if (drainedUnits > maxUnits)
                        return drainedUnits;
                }
                liquid.drain(nextUnit);
                nextUnit = *bucketSize;
                for (auto pending : pendingTiles) {
                    auto& pendingLiquid = pending.get();
                    pendingLiquid.drain(pendingLiquid.level);
                }
                pendingTiles.clear();
            }

            if (liquid.level > 0) {
                nextUnit -= liquid.level;
                pendingTiles.push_back(selected);
            }

            if constexpr (!preflight) {
                if (!clientInfo_.empty()) {
                    auto const sector = tileArray_->sector_for(pos);
                    for (auto const& [_, client] : clientInfo_) {
                        if (client->activeSectors.contains(sector))
                            client->pendingLiquidUpdates.add(pos);
                    }
                }
                liquidEngine_->visit_location(pos);
            }
        }
        return drainedUnits;
    };

    // At most one bucket is counted per input position. Only an unavailable
    // payout or a drop large enough to overflow that bound needs a dry run.
    if (tilePositions.size() > maxUnits && drainTiles.operator()<true>() > maxUnits) {
        if (!liquids)
            return std::unexpected(std::move(liquids.error()));
        return std::unexpected(WorldServerException("Liquid collection item count overflow"));
    }

    auto drainedUnits = drainTiles.operator()<false>();
    if (drainedUnits && settings && settings->get().itemDrop)
        return settings->get().itemDrop.with_count(dropCount * drainedUnits);
    return ItemDescriptor();
}

std::expected<bool, StarException> WorldServer::place_dungeon(String const& dungeonName,
                                                              Vec2I const& position,
                                                              std::optional<DungeonId> dungeonId,
                                                              bool forcePlacement) {
    auto restoreGeneration =
        make_scope_exit([&world = *this, generating = std::exchange(generatingDungeon_, true),
                         protectedTiles = std::exchange(tileProtectionEnabled_, false)] {
            world.tileProtectionEnabled_ = protectedTiles;
            world.generatingDungeon_ = generating;
        });

    auto seed = world_template()->seed_for(position[0], position[1]);
    DungeonGeneratorWorld facade(*this, true);
    auto dungeonGenerator = DungeonGenerator::create(root(), dungeonName, seed,
                                                     worldTemplate_->threat_level(), dungeonId);
    if (!dungeonGenerator)
        return std::unexpected(std::move(dungeonGenerator.error()));
    auto generated = dungeonGenerator->generate(facade, position, false, forcePlacement);
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    if (!*generated)
        return false;
    WorldGenerator worldGenerator(*this);
    for (auto tilePosition : (*generated)->modifiedTiles) {
        auto tile = modify_server_tile(tilePosition);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (*tile) {
            auto replaced = worldGenerator.replace_biome_blocks((*tile)->get());
            if (!replaced)
                return std::unexpected(std::move(replaced.error()));
        }
    }

    return true;
}

std::expected<void, StarException> WorldServer::add_biome_region(Vec2I const& position,
                                                                 String const& biomeName,
                                                                 String const& subBlockSelector,
                                                                 int width) {
    width = std::min(width, static_cast<int>(worldTemplate_->size()[0]));

    auto result265 = worldTemplate_->preview_add_biome_region(position, width);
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
        auto result267 = worldStorage_->sectors_for_region(region);
        if (!result267)
            return std::unexpected(std::move(result267.error()));
        for (auto sector : std::move(*result267)) {
            auto result268 = worldStorage_->trigger_terraform_sector(sector);
            if (!result268)
                return std::unexpected(std::move(result268.error()));
        }
    }

    auto result269 = worldTemplate_->add_biome_region(position, biomeName, subBlockSelector, width);
    if (!result269)
        return std::unexpected(std::move(result269.error()));
    return {};
}

std::expected<void, StarException> WorldServer::expand_biome_region(Vec2I const& position,
                                                                    int newWidth) {
    newWidth = std::min(newWidth, static_cast<int>(worldTemplate_->size()[0]));

    auto result270 = worldTemplate_->preview_expand_biome_region(position, newWidth);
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
        auto result272 = worldStorage_->sectors_for_region(region);
        if (!result272)
            return std::unexpected(std::move(result272.error()));
        for (auto sector : std::move(*result272)) {
            auto result273 = worldStorage_->trigger_terraform_sector(sector);
            if (!result273)
                return std::unexpected(std::move(result273.error()));
        }
    }

    auto result274 = worldTemplate_->expand_biome_region(position, newWidth);
    if (!result274)
        return std::unexpected(std::move(result274.error()));
    return {};
}

std::expected<bool, StarException> WorldServer::pregenerate_add_biome(Vec2I const& position,
                                                                      int width) {
    auto result275 = worldTemplate_->preview_add_biome_region(position, width);
    if (!result275)
        return std::unexpected(std::move(result275.error()));
    auto regions = std::move(*result275);

    bool generationComplete = true;
    for (auto const& region : regions) {
        bool condition277 = static_cast<bool>(generationComplete);
        if (condition277) {
            auto result276 = signal_region(region);
            if (!result276)
                return std::unexpected(std::move(result276.error()));
            condition277 = static_cast<bool>(std::move(*result276));
        }
        generationComplete = condition277;
    }

    return generationComplete;
}

std::expected<bool, StarException> WorldServer::pregenerate_expand_biome(Vec2I const& position,
                                                                         int newWidth) {
    auto result278 = worldTemplate_->preview_expand_biome_region(position, newWidth);
    if (!result278)
        return std::unexpected(std::move(result278.error()));
    auto regions = std::move(*result278);

    bool generationComplete = true;
    for (auto const& region : regions) {
        bool condition280 = static_cast<bool>(generationComplete);
        if (condition280) {
            auto result279 = signal_region(region);
            if (!result279)
                return std::unexpected(std::move(result279.error()));
            condition280 = static_cast<bool>(std::move(*result279));
        }
        generationComplete = condition280;
    }

    return generationComplete;
}

std::expected<void, StarException> WorldServer::set_layer_environment_biome(Vec2I const& position) {
    auto result281 = worldTemplate_->world_layout()->set_layer_environment_biome(position);
    if (!result281)
        return std::unexpected(std::move(result281.error()));
    auto biomeName = std::move(*result281);

    auto result282 = worldTemplate_->world_layout()->to_json();
    if (!result282)
        return std::unexpected(std::move(result282.error()));
    auto layoutJson = std::move(*result282);
    for (auto const& pair : clientInfo_)
        pair.second->outgoingPackets.push_back(
            std::make_shared<WorldLayoutUpdatePacket>(layoutJson));
    return {};
}

std::expected<void, StarException> WorldServer::set_planet_type(String const& planetType,
                                                                String const& primaryBiomeName) {
    auto oldParameters = as<TerrestrialWorldParameters>(worldTemplate_->world_parameters());
    if (!oldParameters || oldParameters->typeName == planetType)
        return {};

    auto parameters = std::make_shared<TerrestrialWorldParameters>(*oldParameters);
    parameters->typeName = planetType;
    parameters->primaryBiome = primaryBiomeName;
    parameters->environmentStatusEffects = {};
    parameters->terraformed = true;

    auto biomes = root().biome_database();
    if (!biomes)
        return std::unexpected(std::move(biomes.error()));
    auto weatherPool = (*biomes)->biome_weathers(primaryBiomeName, worldTemplate_->world_seed(),
                                                 parameters->threatLevel);
    if (!weatherPool)
        return std::unexpected(std::move(weatherPool.error()));
    parameters->weatherPool = std::move(*weatherPool);

    auto skyColors = (*biomes)->biome_sky_coloring(primaryBiomeName, worldTemplate_->world_seed());
    if (!skyColors)
        return std::unexpected(std::move(skyColors.error()));
    parameters->skyColoring = std::move(*skyColors);

    auto airless = (*biomes)->biome_is_airless(primaryBiomeName);
    if (!airless)
        return std::unexpected(std::move(airless.error()));
    parameters->airless = *airless;

    SkyParameters skyParameters(worldTemplate_->sky_parameters(), parameters);
    auto sky = Sky::create(root(), skyParameters, false);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    if (auto clock = sky_->reference_clock())
        (*sky)->set_reference_clock(clock);
    else
        (*sky)->set_epoch_time(sky_->epoch_time());

    auto templateUpdate = worldTemplate_->prepare_world_parameters_(std::move(parameters));
    if (!templateUpdate)
        return std::unexpected(std::move(templateUpdate.error()));
    auto weather = prepare_weather_domains_(templateUpdate->weatherDomains, true);
    if (!weather)
        return std::unexpected(std::move(weather.error()));

    std::pair newPlanetType(planetType, primaryBiomeName);
    std::shared_ptr<Packet> packet;
    if (!clientInfo_.empty()) {
        auto payload = net_store_visitable_world_parameters(templateUpdate->parameters);
        if (!payload)
            return std::unexpected(std::move(payload.error()));
        packet = std::make_shared<WorldParametersUpdatePacket>(std::move(*payload));
        for (auto const& [id, client] : clientInfo_)
            client->outgoingPackets.reserve(client->outgoingPackets.size() + 1);
    }

    worldTemplate_->commit_world_parameters_(std::move(*templateUpdate));
    worldTemplate_->skyParameters_ = std::move(skyParameters);
    sky_ = std::move(*sky);
    commit_weather_domains_(std::move(*weather));
    newPlanetType_ = std::move(newPlanetType);
    for (auto const& [id, client] : clientInfo_) {
        client->skyNetVersion = 0;
        client->outgoingPackets.push_back(packet);
    }
    return {};
}

std::expected<void, StarException> WorldServer::set_weather_index(std::size_t weatherIndex,
                                                                  bool force) {
    auto result292 = surface_weather_()->set_weather_index(weatherIndex, force);
    if (!result292)
        return std::unexpected(std::move(result292.error()));
    return {};
}

std::expected<void, StarException> WorldServer::set_weather(String const& weatherName, bool force) {
    auto result293 = surface_weather_()->set_weather(weatherName, force);
    if (!result293)
        return std::unexpected(std::move(result293.error()));
    return {};
}

std::expected<void, StarException> WorldServer::set_weather(Vec2F const& position,
                                                            String const& weatherName, bool force) {
    auto result294 = weather_at_(position);
    if (!result294)
        return std::unexpected(std::move(result294.error()));
    auto result295 = std::move(*result294)->set_weather(weatherName, force);
    if (!result295)
        return std::unexpected(std::move(result295.error()));
    return {};
}

std::expected<StringList, StarException> WorldServer::weather_list() const {
    return surface_weather_()->weather_list();
}

std::expected<StringList, StarException> WorldServer::weather_list(Vec2F const& position) const {
    auto result296 = weather_at_(position);
    if (!result296)
        return std::unexpected(std::move(result296.error()));
    return std::move(*result296)->weather_list();
}

std::optional<std::pair<String, String>> WorldServer::pull_new_planet_type() {
    return std::exchange(newPlanetType_, {});
}

bool WorldServer::is_tile_protected(Vec2I const& pos) const {
    if (!tileProtectionEnabled_)
        return false;

    auto const& tile = tileArray_->tile(pos);
    return protectedDungeonIds_.contains(tile.dungeonId);
}

bool WorldServer::get_tile_protection(DungeonId dungeonId) const {
    return protectedDungeonIds_.contains(dungeonId);
}

std::expected<void, StarException> WorldServer::set_tile_protection(DungeonId dungeonId,
                                                                    bool isProtected) {
    bool updated = false;
    if (isProtected) {
        updated = protectedDungeonIds_.add(dungeonId);
    } else {
        updated = protectedDungeonIds_.remove(dungeonId);
    }

    if (updated) {
        for (auto const& pair : clientInfo_)
            pair.second->outgoingPackets.push_back(
                std::make_shared<UpdateTileProtectionPacket>(dungeonId, isProtected));

        auto result297 = this->root().logger().info("Protected dungeonIds for world set to {}",
                                                    protectedDungeonIds_);
        if (!result297)
            return std::unexpected(std::move(result297.error()));
    }
    return {};
}

std::expected<std::size_t, StarException>
WorldServer::set_tile_protection(List<DungeonId> const& dungeonIds, bool isProtected) {
    List<std::shared_ptr<Packet>> updates;
    updates.reserve(dungeonIds.size());
    for (auto const& dungeonId : dungeonIds)
        if (isProtected ? protectedDungeonIds_.add(dungeonId)
                        : protectedDungeonIds_.remove(dungeonId))
            updates.push_back(std::make_shared<UpdateTileProtectionPacket>(dungeonId, isProtected));

    if (updates.empty())
        return 0;

    for (auto const& pair : clientInfo_)
        pair.second->outgoingPackets.append_range(updates);

    auto newDungeonIds = protectedDungeonIds_.values();
    std::sort(newDungeonIds.begin(), newDungeonIds.end(), std::less<DungeonId>());
    auto result298 =
        this->root().logger().info("Protected dungeonIds for world set to {}", newDungeonIds);
    if (!result298)
        return std::unexpected(std::move(result298.error()));
    return updates.size();
}

void WorldServer::set_tile_protection_enabled(bool enabled) {
    tileProtectionEnabled_ = enabled;
}

std::expected<void, StarException> WorldServer::set_dungeon_id(RectI const& tileArea,
                                                               DungeonId dungeonId) {
    for (int x = tileArea.x_min(); x < tileArea.x_max(); ++x) {
        for (int y = tileArea.y_min(); y < tileArea.y_max(); ++y) {
            auto pos = Vec2I{x, y};
            if (auto tile = tileArray_->modify_tile(pos)) {
                tile->get().dungeonId = dungeonId;
                auto result299 = queue_tile_updates_(pos);
                if (!result299)
                    return std::unexpected(std::move(result299.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> WorldServer::set_dungeon_gravity(DungeonId dungeonId,
                                                                    std::optional<float> gravity) {
    std::optional<float> current = dungeonIdGravity_.maybe(dungeonId);
    if (gravity != current) {
        if (gravity)
            dungeonIdGravity_[dungeonId] = *gravity;
        else {
            dungeonIdGravity_.remove(dungeonId);
        }

        for (auto const& p : clientInfo_)
            p.second->outgoingPackets.push_back(
                std::make_shared<SetDungeonGravityPacket>(dungeonId, gravity));
    }
    return {};
}

std::expected<float, StarException> WorldServer::gravity(Vec2F const& pos) const {
    auto result300 = gravity_from_tile_(tileArray_->tile(Vec2I::round(pos)));
    if (!result300)
        return std::unexpected(std::move(result300.error()));
    return std::move(*result300);
}

std::expected<float, StarException> WorldServer::gravity_from_tile_(ServerTile const& tile) const {
    auto result301 = worldTemplate_->gravity();
    if (!result301)
        return std::unexpected(std::move(result301.error()));
    return dungeonIdGravity_.maybe(tile.dungeonId).value_or(std::move(*result301));
}

bool WorldServer::is_floating_dungeon_world_() const {
    return worldTemplate_ && worldTemplate_->world_parameters() &&
           worldTemplate_->world_parameters()->type() ==
               WorldParametersType::FloatingDungeonWorldParameters;
}

std::expected<void, StarException> WorldServer::init_(bool firstTime) {
    auto& root = this->root();
    auto result302 = root.assets();
    if (!result302)
        return std::unexpected(std::move(result302.error()));
    auto assets = std::move(*result302);
    auto liquidsDatabase = root.liquids_database();
    if (!liquidsDatabase)
        return std::unexpected(std::move(liquidsDatabase.error()));

    auto result304 = assets->json("/worldserver.config");
    if (!result304)
        return std::unexpected(std::move(result304.error()));
    serverConfig_ = std::move(*result304);
    auto result305 = set_fidelity(WorldServerFidelity::Medium);
    if (!result305)
        return std::unexpected(std::move(result305.error()));

    worldStorage_->set_floating_dungeon_world(is_floating_dungeon_world_());

    currentTime_ = 0;
    currentStep_ = 0;
    generatingDungeon_ = false;
    geometry_ = WorldGeometry(worldTemplate_->size());
    entityMap_ = worldStorage_->entity_map();
    tileArray_ = worldStorage_->tile_array();
    tileGetterFunction_ =
        [&world = *this](
            Vec2I pos) -> std::expected<std::reference_wrapper<ServerTile const>, StarException> {
        return std::cref(world.tileArray_->tile(pos));
    };
    damageManager_ = std::make_shared<DamageManager>(*this, SERVER_CONNECTION_ID);
    wireProcessor_ = std::make_shared<WireProcessor>(worldStorage_);
    auto result306 = LuaRoot::create(this->root());
    if (!result306)
        return std::unexpected(std::move(result306.error()));
    luaRoot_ = std::move(*result306);
    auto result307 = serverConfig_.get_float("luaGcPause");
    if (!result307)
        return std::unexpected(std::move(result307.error()));
    auto result308 = serverConfig_.get_float("luaGcStepMultiplier");
    if (!result308)
        return std::unexpected(std::move(result308.error()));
    luaRoot_->tune_auto_garbage_collection(std::move(*result307), std::move(*result308));

    auto result309 = Sky::create(this->root(), worldTemplate_->sky_parameters(), false);
    if (!result309)
        return std::unexpected(std::move(result309.error()));
    sky_ = std::move(*result309);

    auto result310 = assets->json("/lighting.config:intensity");
    if (!result310)
        return std::unexpected(std::move(result310.error()));
    auto result311 = lightIntensityCalculator_.set_parameters(std::move(*result310));
    if (!result311)
        return std::unexpected(std::move(result311.error()));

    entityMessageResponses_.clear();
    entityMessagePromises_.clear();

    collisionGenerator_.init(
        [&world = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return world.tileArray_->tile({x, y}).get_collision();
        });

    auto settings = serverConfig_.query("interpolationSettings.normal");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto normalTracker = InterpolationTracker::create(root, *settings);
    if (!normalTracker)
        return std::unexpected(std::move(normalTracker.error()));
    entityUpdateTimer_ = GameTimer(normalTracker->entity_update_delta());
    auto checkInterval = serverConfig_.get_float("tileEntityBreakCheckInterval");
    if (!checkInterval)
        return std::unexpected(std::move(checkInterval.error()));
    tileEntityBreakCheckTimer_ = GameTimer(*checkInterval);

    auto liquidSeed = root.random().next_u64();
    auto liquidWorld = LiquidWorld::create(*this);
    if (!liquidWorld)
        return std::unexpected(std::move(liquidWorld.error()));
    liquidEngine_ =
        std::make_shared<LiquidCellEngine<LiquidId>>(liquidSeed,
                                                     (*liquidsDatabase)->liquid_engine_parameters(),
                                                     std::move(*liquidWorld));
    for (auto const& liquidSettings : (*liquidsDatabase)->all_liquid_settings())
        liquidEngine_->set_liquid_tick_delta(liquidSettings.id, liquidSettings.tickDelta);

    auto fallingWorld = FallingBlocksWorld::create(*this);
    if (!fallingWorld)
        return std::unexpected(std::move(fallingWorld.error()));
    auto fallingAgent = FallingBlocksAgent::create(root, std::move(*fallingWorld));
    if (!fallingAgent)
        return std::unexpected(std::move(fallingAgent.error()));
    fallingBlocksAgent_ = std::move(*fallingAgent);

    // Dungeon and spawned entity scripts may query wind or weather while the
    // initial world regions are being generated, so domains must exist first.
    auto weather = prepare_weather_domains_(worldTemplate_->weather_domains(), false);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    commit_weather_domains_(std::move(*weather));

    if (auto result = setup_force_regions_(); !result)
        return std::unexpected(std::move(result.error()));

    auto result318 = set_tile_protection(PROTECTED_ZERO_G_DUNGEON_ID, true);
    if (!result318)
        return std::unexpected(std::move(result318.error()));

    auto initialize = [&, &world = *this]() -> std::expected<void, StarException> {
        world.spawner_->init(std::make_shared<SpawnerWorld>(world));

        auto rnd = RandomSource(world.worldTemplate_->world_seed());

        if (firstTime) {
            world.generatingDungeon_ = true;
            DungeonId currentDungeonId = 0;

            auto result320 = world.worldTemplate_->dungeons();
            if (!result320)
                return std::unexpected(std::move(result320.error()));
            for (auto const& dungeon : std::move(*result320)) {
                auto result321 = world.root().logger().info("Placing dungeon {}", dungeon.dungeon);
                if (!result321)
                    return std::unexpected(std::move(result321.error()));
                auto result322 = world.serverConfig_.get_int("spawnDungeonRetries");
                if (!result322)
                    return std::unexpected(std::move(result322.error()));
                int retryCounter = std::move(*result322);
                while (retryCounter > 0) {
                    --retryCounter;
                    DungeonGeneratorWorld facade(world, true);
                    auto result323 = rnd.uniform_int(0, dungeon.xVariance);
                    if (!result323)
                        return std::unexpected(std::move(result323.error()));
                    Vec2I position =
                        Vec2I((dungeon.baseX + std::move(*result323)) % world.geometry_.width(),
                              dungeon.baseHeight);
                    auto dungeonGenerator =
                        DungeonGenerator::create(world.root(), dungeon.dungeon,
                                                 world.worldTemplate_->world_seed(),
                                                 world.worldTemplate_->threat_level(),
                                                 currentDungeonId);
                    if (!dungeonGenerator)
                        return std::unexpected(std::move(dungeonGenerator.error()));
                    auto generated =
                        dungeonGenerator->generate(facade, position, dungeon.blendWithTerrain,
                                                   dungeon.force);
                    if (!generated)
                        return std::unexpected(std::move(generated.error()));
                    if (auto const& result = *generated) {
                        auto const& definition = dungeonGenerator->definition();
                        if (definition.is_protected()) {
                            auto result326 = world.set_tile_protection(currentDungeonId, true);
                            if (!result326)
                                return std::unexpected(std::move(result326.error()));
                        }

                        if (auto gravity = definition.gravity())
                            world.dungeonIdGravity_[currentDungeonId] = *gravity;

                        if (auto breathable = definition.breathable())
                            world.dungeonIdBreathable_[currentDungeonId] = *breathable;

                        currentDungeonId++;

                        // floating dungeon worlds should force immediate generation (since there won't be terrain) to avoid
                        // bottlenecking "generation" of empty generation levels during loading
                        if (world.is_floating_dungeon_world_()) {
                            for (auto const& region : result->bounds) {
                                auto result327 = world.generate_region(region);
                                if (!result327)
                                    return std::unexpected(std::move(result327.error()));
                            }
                        }

                        break;
                    }
                }
            }

            world.dungeonIdGravity_[ZERO_G_DUNGEON_ID] = 0.0;
            world.dungeonIdGravity_[PROTECTED_ZERO_G_DUNGEON_ID] = 0.0;

            world.generatingDungeon_ = false;
        }

        if (world.adjustPlayerStart_) {
            auto result328 =
                world.find_player_start_(firstTime ? std::optional<Vec2F>() : world.playerStart_);
            if (!result328)
                return std::unexpected(std::move(result328.error()));
            world.playerStart_ = std::move(*result328);
        }

        auto result329 = world.serverConfig_.get_int("playerStartInitialGenRadius");
        if (!result329)
            return std::unexpected(std::move(result329.error()));
        auto result330 =
            world.generate_region(RectI::integral(RectF(world.playerStart_, world.playerStart_))
                                      .padded(std::move(*result329)));
        if (!result330)
            return std::unexpected(std::move(result330.error()));
        return {};
    };
    auto initialized = initialize();
    if (!initialized) {
        auto unloaded = worldStorage_->unload_all(true);
        if (!unloaded)
            return std::unexpected(std::move(unloaded.error()));
        return std::unexpected(
            WorldServerException("Exception encountered initializing world", initialized.error()));
    }
    return {};
}

std::expected<std::optional<unsigned>, StarException>
WorldServer::should_run_this_step_(UpdateTiming timingConfiguration) {
    auto index = static_cast<std::size_t>(timingConfiguration);
    auto& cached = updateTimings_[index];
    if (!cached) {
        static constexpr std::array<std::string_view, static_cast<std::size_t>(UpdateTiming::Count)>
            NAMES{"wiringUpdate",      "liquidUpdate",     "fallingBlocksUpdate",
                  "blockDamageUpdate", "worldStorageTick", "worldStorageGenerate",
                  "environmentUpdate"};
        auto configured = fidelityConfig_.get(NAMES[index]);
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        auto timing = json_to_vec2u(*configured);
        if (!timing)
            return std::unexpected(std::move(timing.error()));
        cached = std::move(*timing);
    }
    if ((currentStep_ + (*cached)[1]) % (*cached)[0] == 0)
        return (*cached)[0];
    return {};
}

std::expected<std::optional<std::uint64_t>, StarException>
WorldServer::processing_limit_(ProcessingLimit limitConfiguration) {
    auto index = static_cast<std::size_t>(limitConfiguration);
    auto& cached = processingLimits_[index];
    if (!cached) {
        static constexpr std::array<std::string_view,
                                    static_cast<std::size_t>(ProcessingLimit::Count)>
            NAMES{"liquidEngineBackgroundProcessingLimit", "worldStorageGenerationLevelLimit"};
        auto configured = fidelityConfig_.opt_uint(NAMES[index]);
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        cached.emplace(std::move(*configured));
    }
    return *cached;
}

std::expected<TileModificationList, StarException>
WorldServer::do_apply_tile_modifications_(TileModificationList const& modificationList,
                                          bool allowEntityOverlap, bool ignoreTileProtection,
                                          bool updateNeighbors) {
    auto result333 = this->root().material_database();
    if (!result333)
        return std::unexpected(std::move(result333.error()));
    auto materialDatabase = std::move(*result333);

    TileModificationList unapplied = modificationList;
    std::size_t unappliedSize = unapplied.size();
    auto it = unapplied.begin();
    while (it != unapplied.end()) {
        auto current = it++;
        Vec2I pos;
        TileModification modification;
        std::tie(pos, modification) = *current;

        if (!ignoreTileProtection && is_tile_protected(pos))
            continue;

        if (std::holds_alternative<PlaceMaterial>(modification)) {
            auto const& placeMaterial = std::get<PlaceMaterial>(modification);
            bool allowTileOverlap =
                placeMaterial.collisionOverride != TileCollisionOverride::None &&
                collision_kind_from_override(placeMaterial.collisionOverride) <
                    CollisionKind::Dynamic;
            auto result336 =
                world_impl::can_place_material(this->root(), entityMap_, pos, placeMaterial.layer,
                                               placeMaterial.material, allowEntityOverlap,
                                               allowTileOverlap, tileGetterFunction_);
            if (!result336)
                return std::unexpected(std::move(result336.error()));
            if (!std::move(*result336))
                continue;

            auto tile = tileArray_->modify_tile(pos);
            if (!tile)
                continue;

            if (placeMaterial.layer == TileLayer::Background) {
                tile->get().background = placeMaterial.material;
                if (placeMaterial.materialHueShift)
                    tile->get().backgroundHueShift = *placeMaterial.materialHueShift;
                else {
                    auto result337 =
                        worldTemplate_->biome_material_hue_shift(tile->get().blockBiomeIndex,
                                                                 placeMaterial.material);
                    if (!result337)
                        return std::unexpected(std::move(result337.error()));
                    tile->get().backgroundHueShift = std::move(*result337);
                }

                tile->get().backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
                if (tile->get().background == EMPTY_MATERIAL_ID) {
                    // Remove the background mod if removing the background.
                    tile->get().backgroundMod = NO_MOD_ID;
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
                        worldTemplate_->biome_material_hue_shift(tile->get().blockBiomeIndex,
                                                                 placeMaterial.material);
                    if (!result338)
                        return std::unexpected(std::move(result338.error()));
                    tile->get().foregroundHueShift = std::move(*result338);
                }

                tile->get().foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
                CollisionKind kind;
                if (placeMaterial.collisionOverride != TileCollisionOverride::None) {
                    kind = collision_kind_from_override(placeMaterial.collisionOverride);
                } else {
                    auto materialKind =
                        materialDatabase->material_collision_kind(tile->get().foreground);
                    if (!materialKind)
                        return std::unexpected(std::move(materialKind.error()));
                    kind = *materialKind;
                }
                if (tile->get().update_collision(kind))
                    world_impl::invalidate_collision_cache(*tileArray_,
                                                           RectI::with_size(pos, {1, 1}));
                if (tile->get().foreground == EMPTY_MATERIAL_ID) {
                    // Remove the foreground mod if removing the foreground.
                    tile->get().foregroundMod = NO_MOD_ID;
                }
                auto result340 = materialDatabase->blocks_liquid_flow(tile->get().foreground);
                if (!result340)
                    return std::unexpected(std::move(result340.error()));
                if (std::move(*result340))
                    tile->get().liquid = LiquidStore();
            }

            tile->get().dungeonId = CONSTRUCTION_DUNGEON_ID;

            if (updateNeighbors) {
                auto result341 = check_entity_breaks_(RectF::with_size(Vec2F(pos), Vec2F(1, 1)));
                if (!result341)
                    return std::unexpected(std::move(result341.error()));
                liquidEngine_->visit_location(pos);
                fallingBlocksAgent_->visit_location(pos);
            }

            auto result343 = queue_tile_updates_(pos);
            if (!result343)
                return std::unexpected(std::move(result343.error()));
        } else if (std::holds_alternative<PlaceMod>(modification)) {
            auto const& placeMod = std::get<PlaceMod>(modification);
            auto result344 = world_impl::can_place_mod(this->root(), pos, placeMod.layer,
                                                       placeMod.mod, tileGetterFunction_);
            if (!result344)
                return std::unexpected(std::move(result344.error()));
            if (!std::move(*result344))
                continue;

            auto tile = tileArray_->modify_tile(pos);
            if (!tile)
                continue;

            if (placeMod.layer == TileLayer::Background) {
                tile->get().backgroundMod = placeMod.mod;
                if (placeMod.modHueShift)
                    tile->get().backgroundModHueShift = *placeMod.modHueShift;
                else {
                    auto result345 =
                        worldTemplate_->biome_mod_hue_shift(tile->get().blockBiomeIndex,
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
                    auto result346 =
                        worldTemplate_->biome_mod_hue_shift(tile->get().blockBiomeIndex,
                                                            placeMod.mod);
                    if (!result346)
                        return std::unexpected(std::move(result346.error()));
                    tile->get().foregroundModHueShift = std::move(*result346);
                }
            }

            liquidEngine_->visit_location(pos);
            auto result347 = queue_tile_updates_(pos);
            if (!result347)
                return std::unexpected(std::move(result347.error()));
        } else if (std::holds_alternative<PlaceMaterialColor>(modification)) {
            auto const& placeMaterialColor = std::get<PlaceMaterialColor>(modification);
            auto result348 = world_impl::can_place_material_color_variant(this->root(), pos,
                                                                          placeMaterialColor.layer,
                                                                          placeMaterialColor.color,
                                                                          tileGetterFunction_);
            if (!result348)
                return std::unexpected(std::move(result348.error()));
            if (!std::move(*result348))
                continue;

            auto tile = tileArray_->modify_tile(pos);
            if (!tile)
                continue;

            if (placeMaterialColor.layer == TileLayer::Background) {
                tile->get().backgroundHueShift = 0;
                auto result349 = materialDatabase->is_multi_color(tile->get().background);
                if (!result349)
                    return std::unexpected(std::move(result349.error()));
                if (!std::move(*result349))
                    continue;
                tile->get().backgroundColorVariant = placeMaterialColor.color;
            } else {
                tile->get().foregroundHueShift = 0;
                auto result350 = materialDatabase->is_multi_color(tile->get().foreground);
                if (!result350)
                    return std::unexpected(std::move(result350.error()));
                if (!std::move(*result350))
                    continue;
                tile->get().foregroundColorVariant = placeMaterialColor.color;
            }

            auto result351 = queue_tile_updates_(pos);
            if (!result351)
                return std::unexpected(std::move(result351.error()));
        } else if (std::holds_alternative<PlaceLiquid>(modification)) {
            auto const& plpacket = std::get<PlaceLiquid>(modification);
            auto liquidsDatabase = this->root().liquids_database();
            if (!liquidsDatabase)
                return std::unexpected(std::move(liquidsDatabase.error()));
            if (!(*liquidsDatabase)->is_valid_liquid_id(plpacket.liquid)) {
                auto result353 =
                    this->root().logger().warn("WorldServer: rejected PlaceLiquid with invalid "
                                               "liquid id {} at ({}, {})",
                                               static_cast<int>(plpacket.liquid), pos[0], pos[1]);
                if (!result353)
                    return std::unexpected(std::move(result353.error()));
                continue;
                // leave in `unapplied` so caller sees a failure
            }
            auto result354 = modify_liquid(pos, plpacket.liquid, plpacket.liquidLevel, true);
            if (!result354)
                return std::unexpected(std::move(result354.error()));
            liquidEngine_->visit_location(pos);
            fallingBlocksAgent_->visit_location(pos);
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
WorldServer::update_tile_entity_tiles(std::shared_ptr<TileEntity> const& entity, bool removing,
                                      bool checkBreaks) {
    // This method of updating tile entity collision only works if each tile
    // entity's collision spaces are a subset of their normal spaces, and thus no
    // two tile entities can have collision spaces that overlap.
    // NOTE: Some entities may violate this; it's an odd thing to rely on policy
    // for and maybe we shouldn't allow tile entity configurations to specify
    // material spaces outside of their spaces

    auto const id = entity->entity_id();
    auto [entry, inserted] = tileEntitySpaces_.try_emplace(id);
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
        std::optional<Vec2I> rootSource;
        CollisionKind objectCollision;
    };
    bool const adding = inserted && !removing;
    SmallVector<PreviousTile, 4> previousTiles;
    auto rememberTile = [&](Vec2I const& position, ServerTile const& tile) {
        if (adding)
            previousTiles.emplace_back(position, tile.foreground, tile.foregroundMod,
                                       tile.rootSource, tile.objectCollision);
    };
    auto rollback = make_scope_exit([&] {
        if (!adding)
            return;
        for (auto const& previous : std::views::reverse(previousTiles)) {
            if (auto tile = tileArray_->modify_tile(previous.position)) {
                tile->get().foreground = previous.foreground;
                tile->get().foregroundMod = previous.mod;
                tile->get().rootSource = previous.rootSource;
                if (tile->get().update_object_collision(previous.objectCollision)) {
                    liquidEngine_->visit_location(previous.position);
                    fallingBlocksAgent_->visit_location(previous.position);
                    world_impl::invalidate_collision_cache(*tileArray_,
                                                           RectI::with_size(previous.position,
                                                                            {1, 1}));
                }
            }
        }
        tileEntitySpaces_.remove(id);
    });

    auto result355 = this->root().material_database();
    if (!result355)
        return std::unexpected(std::move(result355.error()));
    auto materialDatabase = std::move(*result355);

    // remove all old roots
    for (auto const& rootPos : spaces.roots) {
        if (auto tile = tileArray_->modify_tile(rootPos + entity->tile_position()))
            tile->get().rootSource = {};
    }

    // remove all old material spaces
    for (auto const& materialSpace : spaces.materials) {
        Vec2I pos = materialSpace.space + entity->tile_position();

        auto tile = tileArray_->modify_tile(pos);
        if (tile) {
            tile->get().rootSource = {};
            bool updatedTile = false;
            bool collisionChanged = false;
            if (is_biome_material(materialSpace.material) ||
                tile->get().foreground == materialSpace.material) {
                // if the world is old, the materialSpace's collision may still be in the tile
                tile->get().foreground = EMPTY_MATERIAL_ID;
                tile->get().foregroundMod = NO_MOD_ID;
                updatedTile = true;
                collisionChanged = tile->get().update_collision(CollisionKind::None);
            }
            if (tile->get().update_object_collision(CollisionKind::None))
                updatedTile = collisionChanged = true;
            if (collisionChanged) {
                liquidEngine_->visit_location(pos);
                fallingBlocksAgent_->visit_location(pos);
                world_impl::invalidate_collision_cache(*tileArray_, RectI::with_size(pos, {1, 1}));
            }
            if (updatedTile) {
                auto result357 = queue_tile_updates_(pos);
                if (!result357)
                    return std::unexpected(std::move(result357.error()));
            }
        }
    }

    if (removing) {
        tileEntitySpaces_.remove(entity->entity_id());
    } else {
        // add new material spaces and update the known material spaces entry
        List<MaterialSpace> passedSpaces;
        for (auto const& materialSpace : newMaterialSpaces) {
            Vec2I pos = materialSpace.space + entity->tile_position();

            bool updatedTile = false;
            bool collisionChanged = false;
            auto tile = tileArray_->modify_tile(pos);
            if (tile) {
                auto kind = materialDatabase->material_collision_kind(materialSpace.material);
                if (!kind)
                    return std::unexpected(std::move(kind.error()));
                rememberTile(pos, tile->get());
                if (tile->get().foreground == EMPTY_MATERIAL_ID) {
                    tile->get().foreground = materialSpace.material;
                    tile->get().foregroundMod = NO_MOD_ID;
                    updatedTile = true;
                }
                if (is_real_material(materialSpace.material))
                    tile->get().rootSource = entity->tile_position();
                passedSpaces.emplace_back(materialSpace);
                collisionChanged = tile->get().update_object_collision(*kind);
                updatedTile |= collisionChanged;
            }
            if (collisionChanged) {
                liquidEngine_->visit_location(pos);
                fallingBlocksAgent_->visit_location(pos);
                world_impl::invalidate_collision_cache(*tileArray_, RectI::with_size(pos, {1, 1}));
            }
            if (updatedTile) {
                auto result360 = queue_tile_updates_(pos);
                if (!result360)
                    return std::unexpected(std::move(result360.error()));
            }
        }
        spaces.materials = std::move(passedSpaces);

        // add new roots and update known roots entry
        for (auto const& rootPos : newRoots) {
            Vec2I const pos = rootPos + entity->tile_position();
            if (auto tile = tileArray_->modify_tile(pos)) {
                rememberTile(pos, tile->get());
                tile->get().rootSource = entity->tile_position();
            }
        }
        spaces.roots = std::move(newRoots);
    }

    // check whether we've broken any other nearby entities
    if (checkBreaks) {
        auto result361 =
            check_entity_breaks_(entity->meta_bound_box().translated(entity->position()));
        if (!result361)
            return std::unexpected(std::move(result361.error()));
    }
    rollback.release();
    return {};
}

ConnectionId WorldServer::connection() const {
    return SERVER_CONNECTION_ID;
}

std::expected<bool, StarException> WorldServer::signal_region(RectI const& region) {
    auto result362 = worldStorage_->sectors_for_region(region);
    if (!result362)
        return std::unexpected(std::move(result362.error()));
    auto sectors = std::move(*result362);
    if (generatingDungeon_) {
        // When generating a dungeon, all sector activations should immediately
        // load whatever is available and make the sector active for writing, but
        // should trigger no generation (for world generation speed).
        for (auto const& sector : sectors) {
            auto result363 = worldStorage_->load_sector(sector);
            if (!result363)
                return std::unexpected(std::move(result363.error()));
        }
    } else {
        for (auto const& sector : sectors) {
            auto result364 = worldStorage_->queue_sector_activation(sector);
            if (!result364)
                return std::unexpected(std::move(result364.error()));
        }
    }
    for (auto const& sector : sectors) {
        if (!worldStorage_->sector_active(sector))
            return false;
    }
    return true;
}

std::expected<void, StarException> WorldServer::generate_region(RectI const& region) {
    auto result365 = worldStorage_->sectors_for_region(region);
    if (!result365)
        return std::unexpected(std::move(result365.error()));
    for (auto sector : std::move(*result365)) {
        auto result366 = worldStorage_->activate_sector(sector);
        if (!result366)
            return std::unexpected(std::move(result366.error()));
    }
    return {};
}

std::expected<bool, StarException> WorldServer::region_active(RectI const& region) {
    auto result367 = worldStorage_->sectors_for_region(region);
    if (!result367)
        return std::unexpected(std::move(result367.error()));
    for (auto const& sector : std::move(*result367)) {
        if (!worldStorage_->sector_active(sector))
            return false;
    }
    return true;
}

std::shared_ptr<WorldServer::ScriptComponent>
WorldServer::script_context(String const& contextName) {
    if (auto context = scriptContexts_.find_ref(contextName))
        return context->get();
    else
        return {};
}

std::expected<RpcPromise<Vec2I>, StarException>
WorldServer::enqueue_placement(List<BiomeItemDistribution> distributions,
                               std::optional<DungeonId> id) {
    return worldStorage_->enqueue_placement(std::move(distributions), id);
}

std::expected<std::reference_wrapper<ServerTile const>, StarException>
WorldServer::get_server_tile(Vec2I const& position, bool withSignal) {
    if (withSignal) {
        auto result368 = signal_region(RectI::with_size(position, {1, 1}));
        if (!result368)
            return std::unexpected(std::move(result368.error()));
    }

    return std::cref(tileArray_->tile(position));
}

std::expected<std::optional<std::reference_wrapper<ServerTile>>, StarException>
WorldServer::modify_server_tile(Vec2I const& position, bool withSignal) {
    if (withSignal) {
        auto result369 = signal_region(RectI::with_size(position, {1, 1}));
        if (!result369)
            return std::unexpected(std::move(result369.error()));
    }

    auto tile = tileArray_->modify_tile(position);
    if (tile) {
        // A mutable borrow escapes here, so invalidate before the unknown edit.
        world_impl::invalidate_collision_cache(*tileArray_, RectI::with_size(position, {1, 1}));
        liquidEngine_->visit_location(position);
        auto result371 = queue_tile_updates_(position);
        if (!result371)
            return std::unexpected(std::move(result371.error()));
    }
    return tile;
}

std::expected<EntityId, StarException> WorldServer::load_unique_entity(String const& uniqueId) {
    auto result372 = worldStorage_->load_unique_entity(uniqueId);
    if (!result372)
        return std::unexpected(std::move(result372.error()));
    return std::move(*result372);
}

std::shared_ptr<WorldTemplate> WorldServer::world_template() const {
    return worldTemplate_;
}

std::shared_ptr<Sky> WorldServer::sky() const {
    return sky_;
}

std::expected<void, StarException> WorldServer::modify_liquid(Vec2I const& pos, LiquidId liquid,
                                                              float quantity, bool additive) {
    if (liquid == EMPTY_LIQUID_ID)
        quantity = 0;

    if (auto tile = tileArray_->modify_tile(pos)) {
        auto result373 = this->root().material_database();
        if (!result373)
            return std::unexpected(std::move(result373.error()));
        auto materialDatabase = std::move(*result373);
        bool condition375 = static_cast<bool>(tile->get().foreground == EMPTY_MATERIAL_ID);
        if (!condition375) {
            auto result374 = materialDatabase->material_collision_kind(tile->get().foreground);
            if (!result374)
                return std::unexpected(std::move(result374.error()));
            condition375 = static_cast<bool>(!is_solid_colliding(std::move(*result374)));
        }
        if (condition375) {
            if (additive && liquid == tile->get().liquid.liquid)
                quantity += tile->get().liquid.level;

            auto result376 = set_liquid(pos, liquid, quantity, tile->get().liquid.pressure);
            if (!result376)
                return std::unexpected(std::move(result376.error()));
            liquidEngine_->visit_location(pos);
        }
    }
    return {};
}

std::expected<void, StarException> WorldServer::set_liquid(Vec2I const& pos, LiquidId liquid,
                                                           float level, float pressure) {
    if (auto tile = tileArray_->modify_tile(pos)) {
        if (liquid == EMPTY_LIQUID_ID)
            level = 0;

        if (tile->get().liquid.update(liquid, level, pressure) && !clientInfo_.empty()) {
            auto const sector = tileArray_->sector_for(pos);
            for (auto const& [_, client] : clientInfo_) {
                if (client->activeSectors.contains(sector))
                    client->pendingLiquidUpdates.add(pos);
            }
        }
    }
    return {};
}

std::expected<List<ItemDescriptor>, StarException>
WorldServer::destroy_block(TileLayer layer, Vec2I const& pos, bool genItems, bool destroyModFirst,
                           bool updateNeighbors) {
    auto result378 = this->root().material_database();
    if (!result378)
        return std::unexpected(std::move(result378.error()));
    auto materialDatabase = std::move(*result378);

    auto tile = tileArray_->modify_tile(pos);
    if (!tile)
        return {};

    List<ItemDescriptor> drops;

    if (layer == TileLayer::Background) {
        bool condition380 =
            static_cast<bool>(is_real_mod(tile->get().backgroundMod) && destroyModFirst);
        if (condition380) {
            auto result379 = materialDatabase->mod_breaks_with_tile(tile->get().backgroundMod);
            if (!result379)
                return std::unexpected(std::move(result379.error()));
            condition380 = static_cast<bool>(!std::move(*result379));
        }
        if (condition380) {
            if (genItems) {
                auto result381 = materialDatabase->mod_item_drop(tile->get().backgroundMod);
                if (!result381)
                    return std::unexpected(std::move(result381.error()));
                if (auto drop = std::move(*result381))
                    drops.push_back(drop);
            }
            tile->get().backgroundMod = NO_MOD_ID;
        } else {
            if (genItems) {
                auto result382 = materialDatabase->material_item_drop(tile->get().background);
                if (!result382)
                    return std::unexpected(std::move(result382.error()));
                if (auto drop = std::move(*result382))
                    drops.push_back(drop);
                auto result383 = materialDatabase->mod_item_drop(tile->get().backgroundMod);
                if (!result383)
                    return std::unexpected(std::move(result383.error()));
                if (auto drop = std::move(*result383))
                    drops.push_back(drop);
            }
            tile->get().background = EMPTY_MATERIAL_ID;
            tile->get().backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            tile->get().backgroundHueShift = 0;
            tile->get().backgroundMod = NO_MOD_ID;
        }

        tile->get().backgroundDamage.reset();
    } else {
        bool condition385 =
            static_cast<bool>(is_real_mod(tile->get().foregroundMod) && destroyModFirst);
        if (condition385) {
            auto result384 = materialDatabase->mod_breaks_with_tile(tile->get().foregroundMod);
            if (!result384)
                return std::unexpected(std::move(result384.error()));
            condition385 = static_cast<bool>(!std::move(*result384));
        }
        if (condition385) {
            if (genItems) {
                auto result386 = materialDatabase->mod_item_drop(tile->get().foregroundMod);
                if (!result386)
                    return std::unexpected(std::move(result386.error()));
                if (auto drop = std::move(*result386))
                    drops.push_back(drop);
            }
            tile->get().foregroundMod = NO_MOD_ID;
        } else {
            if (genItems) {
                auto result387 = materialDatabase->material_item_drop(tile->get().foreground);
                if (!result387)
                    return std::unexpected(std::move(result387.error()));
                if (auto drop = std::move(*result387))
                    drops.push_back(drop);
                auto result388 = materialDatabase->mod_item_drop(tile->get().foregroundMod);
                if (!result388)
                    return std::unexpected(std::move(result388.error()));
                if (auto drop = std::move(*result388))
                    drops.push_back(drop);
            }
            tile->get().foreground = EMPTY_MATERIAL_ID;
            tile->get().foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            tile->get().foregroundHueShift = 0;
            tile->get().foregroundMod = NO_MOD_ID;
            if (tile->get().update_collision(CollisionKind::None))
                world_impl::invalidate_collision_cache(*tileArray_, RectI::with_size(pos, {1, 1}));
        }

        tile->get().foregroundDamage.reset();
    }

    if (tile->get().background == EMPTY_MATERIAL_ID &&
        tile->get().foreground == EMPTY_MATERIAL_ID) {
        auto result390 = worldTemplate_->block_info(pos[0], pos[1]);
        if (!result390)
            return std::unexpected(std::move(result390.error()));
        auto blockInfo = std::move(*result390);
        if (blockInfo.oceanLiquid != EMPTY_LIQUID_ID && !blockInfo.encloseLiquids &&
            pos[1] < blockInfo.oceanLiquidLevel)
            tile->get().liquid =
                LiquidStore::endless(blockInfo.oceanLiquid, blockInfo.oceanLiquidLevel - pos[1]);
    }

    tile->get().dungeonId = DESTROYED_BLOCK_DUNGEON_ID;

    if (updateNeighbors) {
        auto result391 = check_entity_breaks_(RectF::with_size(Vec2F(pos), Vec2F(1, 1)));
        if (!result391)
            return std::unexpected(std::move(result391.error()));
        liquidEngine_->visit_location(pos);
        fallingBlocksAgent_->visit_location(pos);
    }
    auto result392 = queue_tile_updates_(pos);
    if (!result392)
        return std::unexpected(std::move(result392.error()));
    auto result393 = queue_tile_damage_updates_(pos, layer);
    if (!result393)
        return std::unexpected(std::move(result393.error()));

    return drops;
}

std::expected<void, StarException> WorldServer::queue_update_packets_(
    ConnectionId clientId, bool sendRemoteUpdates, List<RectI> const& monitoringRegions,
    SectorSnapshotCache& sectorSnapshots, std::shared_ptr<EntityFactory const>& entityFactory) {
    auto result394 = clientInfo_.get(clientId);
    if (!result394)
        return std::unexpected(std::move(result394.error()));
    auto const& clientInfo = result394->get();
    clientInfo->outgoingPackets.push_back(std::make_shared<StepUpdatePacket>(currentTime_));

    std::optional<String> weatherDomain;
    auto clientWindow = clientInfo->clientState->window();
    if (clientWindow.is_empty()) {
        weatherDomain = clientInfo->weatherDomain;
    } else {
        auto result395 = worldTemplate_->weather_layer_at(
            Vec2I::floor(clientInfo->clientState->window_center()));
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

    auto result397 = should_run_this_step_(UpdateTiming::Environment);
    if (!result397)
        return std::unexpected(std::move(result397.error()));
    if (std::move(*result397) || weatherDomainChanged) {
        ByteArray skyDelta;
        auto result398 = sky_->write_update(clientInfo->skyNetVersion,
                                            clientInfo->clientState->net_compatibility_rules());
        if (!result398)
            return std::unexpected(std::move(result398.error()));
        std::tie(skyDelta, clientInfo->skyNetVersion) = std::move(*result398);

        ByteArray weatherDelta;
        auto result399 = weather_for_domain_(clientInfo->weatherDomain)
                             ->write_update(clientInfo->weatherNetVersion,
                                            clientInfo->clientState->net_compatibility_rules());
        if (!result399)
            return std::unexpected(std::move(result399.error()));
        std::tie(weatherDelta, clientInfo->weatherNetVersion) = std::move(*result399);

        if (!skyDelta.empty() || !weatherDelta.empty())
            clientInfo->outgoingPackets.push_back(
                std::make_shared<EnvironmentUpdatePacket>(std::move(skyDelta),
                                                          std::move(weatherDelta)));
    }

    for (auto sector : clientInfo->pendingSectors.values()) {
        if (!worldStorage_->sector_active(sector))
            continue;

        auto snapshot = sectorSnapshots.find(sector);
        if (snapshot == sectorSnapshots.end()) {
            auto tileArrayUpdate = std::make_shared<TileArrayUpdatePacket>();
            auto sectorTiles = tileArray_->sector_region(sector);
            tileArrayUpdate->min = sectorTiles.min();
            auto resized =
                tileArrayUpdate->array.set_size(Vec2S(sectorTiles.width(), sectorTiles.height()));
            if (!resized)
                return std::unexpected(std::move(resized.error()));
            for (int x = sectorTiles.x_min(); x < sectorTiles.x_max(); ++x) {
                for (int y = sectorTiles.y_min(); y < sectorTiles.y_max(); ++y) {
                    auto result400 =
                        write_net_tile_({x, y}, tileArrayUpdate->array(x - sectorTiles.x_min(),
                                                                       y - sectorTiles.y_min()));
                    if (!result400)
                        return std::unexpected(std::move(result400.error()));
                }
            }
            snapshot = sectorSnapshots.insert(sector, std::move(tileArrayUpdate)).first;
        }

        clientInfo->outgoingPackets.push_back(snapshot->second);
        clientInfo->pendingSectors.remove(sector);
    }

    for (auto pos : clientInfo->pendingTileUpdates) {
        auto tileUpdate = std::make_shared<TileUpdatePacket>();
        tileUpdate->position = pos;
        auto result401 = write_net_tile_(pos, tileUpdate->tile);
        if (!result401)
            return std::unexpected(std::move(result401.error()));

        clientInfo->outgoingPackets.push_back(tileUpdate);
    }
    clientInfo->pendingTileUpdates.clear();

    for (auto pair : clientInfo->pendingTileDamageUpdates) {
        auto tile = tileArray_->tile(pair.first);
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
        auto const& tile = tileArray_->tile(pos);
        clientInfo->outgoingPackets.push_back(
            std::make_shared<TileLiquidUpdatePacket>(pos, tile.liquid.net_update()));
    }
    clientInfo->pendingLiquidUpdates.clear();

    HashSet<std::shared_ptr<Entity>> monitoredEntities;
    for (auto const& monitoredRegion : monitoringRegions) {
        auto collected = entityMap_->for_each_entity(RectF(monitoredRegion),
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
        outOfMonitoredRegionsEntities.remove(monitoredEntity->entity_id());
    for (auto entityId : outOfMonitoredRegionsEntities) {
        clientInfo->outgoingPackets.push_back(
            std::make_shared<EntityDestroyPacket>(entityId, ByteArray(), false));
        clientInfo->clientSlavesNetVersion.remove(entityId);
    }

    HashMap<ConnectionId, std::shared_ptr<EntityUpdateSetPacket>> updateSetPackets;
    if (sendRemoteUpdates || clientInfo->local) {
        auto result405 =
            updateSetPackets.add(SERVER_CONNECTION_ID,
                                 std::make_shared<EntityUpdateSetPacket>(SERVER_CONNECTION_ID));
        if (!result405)
            return std::unexpected(std::move(result405.error()));
    }
    for (auto const& p : clientInfo_) {
        if (p.first != clientId && p.second->pendingForward) {
            auto result406 =
                updateSetPackets.add(p.first, std::make_shared<EntityUpdateSetPacket>(p.first));
            if (!result406)
                return std::unexpected(std::move(result406.error()));
        }
    }

    auto netRules = clientInfo->clientState->net_compatibility_rules();
    for (auto const& monitoredEntity : monitoredEntities) {
        EntityId entityId = monitoredEntity->entity_id();
        auto owner = connection_for_entity(entityId);
        if (owner && *owner != clientId) {
            if (auto version = clientInfo->clientSlavesNetVersion.find_ref(entityId)) {
                if (auto updateSetPacket = updateSetPackets.value(*owner)) {
                    auto pair = std::make_pair(entityId, version->get());
                    auto& cache = netStateCache_[netRules];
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
                if (!entityFactory) {
                    auto loaded = root().entity_factory();
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    entityFactory = std::move(*loaded);
                }

                // Keep the historical full-state write before the create-store write.
                // Neither may mark the entity known until its create packet is ready.
                auto firstState = monitoredEntity->write_net_state(0, netRules);
                if (!firstState)
                    return std::unexpected(std::move(firstState.error()));
                auto store = entityFactory->net_store_entity(monitoredEntity, netRules);
                if (!store)
                    return std::unexpected(std::move(store.error()));
                auto create =
                    std::make_shared<EntityCreatePacket>(monitoredEntity->entity_type(),
                                                         std::move(*store),
                                                         std::move(firstState->first), entityId);
                auto registered =
                    clientInfo->clientSlavesNetVersion.add(entityId, firstState->second);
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

std::expected<void, StarException> WorldServer::update_damage_(float dt) {
    auto result411 = damageManager_->update(dt);
    if (!result411)
        return std::unexpected(std::move(result411.error()));

    // Do nothing with damage notifications at the moment.
    damageManager_->pull_pending_notifications();

    for (auto& remoteHitRequest : damageManager_->pull_remote_hit_requests()) {
        auto owner = remoteHitRequest.destination_connection();
        if (!owner)
            return std::unexpected(WorldServerException("Hit request has no owning connection"));
        auto destination = clientInfo_.get(*owner);
        if (!destination)
            return std::unexpected(std::move(destination.error()));
        destination->get()->outgoingPackets.push_back(
            std::make_shared<HitRequestPacket>(std::move(remoteHitRequest)));
    }

    for (auto& remoteDamageRequest : damageManager_->pull_remote_damage_requests()) {
        auto owner = remoteDamageRequest.destination_connection();
        if (!owner)
            return std::unexpected(WorldServerException("Damage request has no owning connection"));
        auto destination = clientInfo_.get(*owner);
        if (!destination)
            return std::unexpected(std::move(destination.error()));
        destination->get()->outgoingPackets.push_back(
            std::make_shared<DamageRequestPacket>(std::move(remoteDamageRequest)));
    }

    for (auto const& remoteDamageNotification :
         damageManager_->pull_remote_damage_notifications()) {
        for (auto const& pair : clientInfo_) {
            if (pair.second->needs_damage_notification(remoteDamageNotification))
                pair.second->outgoingPackets.push_back(
                    std::make_shared<DamageNotificationPacket>(remoteDamageNotification));
        }
    }
    return {};
}

std::expected<void, StarException> WorldServer::sync() {
    auto result412 = write_metadata_();
    if (!result412)
        return std::unexpected(std::move(result412.error()));
    auto result413 = worldStorage_->sync();
    if (!result413)
        return std::unexpected(std::move(result413.error()));
    return {};
}

std::expected<void, StarException> WorldServer::unload_all(bool force) {
    auto result414 = worldStorage_->unload_all(force);
    if (!result414)
        return std::unexpected(std::move(result414.error()));
    return {};
}

std::expected<WorldChunks, StarException> WorldServer::read_chunks() {
    auto result415 = write_metadata_();
    if (!result415)
        return std::unexpected(std::move(result415.error()));
    return worldStorage_->read_chunks();
}

std::expected<void, StarException> WorldServer::update_damaged_blocks_(float dt) {
    auto materials = root().material_database();
    if (!materials)
        return std::unexpected(std::move(materials.error()));

    auto recoverDamage = [&materials,
                          dt](WorldTile const& tile, TileLayer layer,
                              TileDamageStatus& damage) -> std::expected<void, StarException> {
        if (!is_real_material(tile.material(layer))) {
            damage.reset();
            return {};
        }
        std::optional<TileDamageParameters> combined;
        auto parameters = world_impl::tile_damage_parameters(**materials, tile, layer,
                                                             damage.damage_type(), combined);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        damage.recover(parameters->get(), dt);
        return {};
    };

    for (auto pos : damagedBlocks_.values()) {
        auto tile = tileArray_->modify_tile(pos);
        if (!tile) {
            damagedBlocks_.remove(pos);
            continue;
        }

        Vec2F dropPosition = center_of_tile(pos);
        if (tile->get().foregroundDamage.dead()) {
            bool harvested = tile->get().foregroundDamage.harvested();
            auto result417 = destroy_block(TileLayer::Foreground, pos, harvested,
                                           !tile_damage_is_penetrating(
                                               tile->get().foregroundDamage.damage_type()),
                                           true);
            if (!result417)
                return std::unexpected(std::move(result417.error()));
            for (auto const& drop : std::move(*result417)) {
                auto result418 = ItemDrop::create_randomized_drop(this->root(), drop, dropPosition);
                if (!result418)
                    return std::unexpected(std::move(result418.error()));
                auto result419 = add_entity(std::move(*result418), NULL_ENTITY_ID);
                if (!result419)
                    return std::unexpected(std::move(result419.error()));
            }
        } else if (tile->get().foregroundDamage.damaged()) {
            auto recovered =
                recoverDamage(tile->get(), TileLayer::Foreground, tile->get().foregroundDamage);
            if (!recovered)
                return std::unexpected(std::move(recovered.error()));

            auto result426 = queue_tile_damage_updates_(pos, TileLayer::Foreground);
            if (!result426)
                return std::unexpected(std::move(result426.error()));
        }

        if (tile->get().backgroundDamage.dead()) {
            bool harvested = tile->get().backgroundDamage.harvested();
            auto result427 = destroy_block(TileLayer::Background, pos, harvested,
                                           !tile_damage_is_penetrating(
                                               tile->get().backgroundDamage.damage_type()),
                                           true);
            if (!result427)
                return std::unexpected(std::move(result427.error()));
            for (auto const& drop : std::move(*result427)) {
                auto result428 = ItemDrop::create_randomized_drop(this->root(), drop, dropPosition);
                if (!result428)
                    return std::unexpected(std::move(result428.error()));
                auto result429 = add_entity(std::move(*result428), NULL_ENTITY_ID);
                if (!result429)
                    return std::unexpected(std::move(result429.error()));
            }
        } else if (tile->get().backgroundDamage.damaged()) {
            auto recovered =
                recoverDamage(tile->get(), TileLayer::Background, tile->get().backgroundDamage);
            if (!recovered)
                return std::unexpected(std::move(recovered.error()));

            auto result436 = queue_tile_damage_updates_(pos, TileLayer::Background);
            if (!result436)
                return std::unexpected(std::move(result436.error()));
        }

        if (tile->get().backgroundDamage.healthy() && tile->get().foregroundDamage.healthy())
            damagedBlocks_.remove(pos);
    }
    return {};
}

std::expected<void, StarException> WorldServer::check_entity_breaks_(RectF const& rect) {
    auto result437 = entityMap_->query<TileEntity>(rect);
    if (!result437)
        return std::unexpected(std::move(result437.error()));
    for (auto const& tileEntity : std::move(*result437)) {
        auto result438 = tileEntity->check_broken();
        if (!result438)
            return std::unexpected(std::move(result438.error()));
    }
    return {};
}

std::expected<void, StarException> WorldServer::queue_tile_updates_(Vec2I const& pos) {
    for (auto const& pair : clientInfo_) {
        if (pair.second->activeSectors.contains(tileArray_->sector_for(pos)))
            pair.second->pendingTileUpdates.add(pos);
    }
    return {};
}

std::expected<void, StarException> WorldServer::queue_tile_damage_updates_(Vec2I const& pos,
                                                                           TileLayer layer) {
    for (auto const& pair : clientInfo_) {
        if (pair.second->activeSectors.contains(tileArray_->sector_for(pos)))
            pair.second->pendingTileDamageUpdates.add({pos, layer});
    }
    return {};
}

std::expected<void, StarException> WorldServer::write_net_tile_(Vec2I const& pos,
                                                                NetTile& netTile) const {
    auto const& tile = tileArray_->tile(pos);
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
    netTile.collision = tile.get_collision();
    netTile.blockBiomeIndex = tile.blockBiomeIndex;
    netTile.environmentBiomeIndex = tile.environmentBiomeIndex;
    netTile.dungeonId = tile.dungeonId;
    return {};
}

std::expected<void, StarException> WorldServer::remove_entity(EntityId entityId, bool andDie) {
    auto entity = entityMap_->entity(entityId);
    if (!entity) {
        return {};
    }

    if (auto tileEntity = as<TileEntity>(entity)) {
        auto result440 = update_tile_entity_tiles(tileEntity, true, true);
        if (!result440)
            return std::unexpected(std::move(result440.error()));
    }

    if (andDie) {
        auto result441 = entity->destroy(std::nullopt);
        if (!result441)
            return std::unexpected(std::move(result441.error()));
    }

    for (auto const& pair : clientInfo_) {
        auto& clientInfo = pair.second;
        if (auto version =
                clientInfo->clientSlavesNetVersion.try_extract_value(entity->entity_id())) {
            auto netRules = clientInfo->clientState->net_compatibility_rules();
            auto result442 = entity->write_net_state(*version, netRules);
            if (!result442)
                return std::unexpected(std::move(result442.error()));
            ByteArray finalDelta = std::move(*result442).first;
            clientInfo->outgoingPackets.push_back(
                std::make_shared<EntityDestroyPacket>(entity->entity_id(), std::move(finalDelta),
                                                      andDie));
        }
    }

    entityMap_->remove_entity(entityId);
    auto result443 = entity->uninit();
    if (!result443)
        return std::unexpected(std::move(result443.error()));
    return {};
}

std::expected<float, StarException> WorldServer::wind_level(Vec2F const& pos) const {
    auto result444 = weather_at_(pos);
    if (!result444)
        return std::unexpected(std::move(result444.error()));
    return world_impl::wind_level(tileArray_, pos, std::move(*result444)->wind());
}

std::expected<float, StarException> WorldServer::light_level(Vec2F const& pos) const {
    auto result445 = world_impl::light_level(this->root(), tileArray_, entityMap_, geometry_,
                                             worldTemplate_, sky_, lightIntensityCalculator_, pos);
    if (!result445)
        return std::unexpected(std::move(result445.error()));
    return std::move(*result445);
}

std::expected<void, StarException>
WorldServer::set_dungeon_breathable(DungeonId dungeonId, std::optional<bool> breathable) {
    std::optional<bool> current = dungeonIdBreathable_.maybe(dungeonId);
    if (breathable != current) {
        if (breathable)
            dungeonIdBreathable_[dungeonId] = *breathable;
        else {
            dungeonIdBreathable_.remove(dungeonId);
        }

        for (auto const& p : clientInfo_)
            p.second->outgoingPackets.push_back(
                std::make_shared<SetDungeonBreathablePacket>(dungeonId, breathable));
    }
    return {};
}

std::expected<bool, StarException> WorldServer::breathable(Vec2F const& pos) const {
    auto result446 = world_impl::breathable(this->root(), *this, tileArray_, dungeonIdBreathable_,
                                            worldTemplate_, pos);
    if (!result446)
        return std::unexpected(std::move(result446.error()));
    return std::move(*result446);
}

std::expected<float, StarException> WorldServer::threat_level() const {
    return worldTemplate_->threat_level();
}

std::expected<StringList, StarException>
WorldServer::environment_status_effects(Vec2F const& pos) const {
    return worldTemplate_->environment_status_effects(std::floor(pos[0]), std::floor(pos[1]));
}

std::expected<StringList, StarException>
WorldServer::weather_status_effects(Vec2F const& pos) const {
    auto result447 = weather_at_(pos);
    if (!result447)
        return std::unexpected(std::move(result447.error()));
    auto weather = std::move(*result447);
    if (!weather->status_effects().empty()) {
        auto result448 = exposed_to_weather(pos);
        if (!result448)
            return std::unexpected(std::move(result448.error()));
        if (std::move(*result448))
            return weather->status_effects();
    }

    return {};
}

std::expected<bool, StarException> WorldServer::exposed_to_weather(Vec2F const& pos) const {
    auto result449 = worldTemplate_->weather_layer_at(Vec2I::floor(pos));
    if (!result449)
        return std::unexpected(std::move(result449.error()));
    auto layer = std::move(*result449);
    std::optional<std::reference_wrapper<WorldTemplate::WeatherDomain const>> domain;
    if (layer && layer->get().domain) {
        auto result450 = worldTemplate_->weather_domain(*layer->get().domain);
        if (!result450)
            return std::unexpected(std::move(result450.error()));
        domain = std::move(*result450);
    }
    if (domain && pos[1] > domain->get().effectsMinHeight &&
        liquid_level(Vec2I::floor(pos)).liquid == EMPTY_LIQUID_ID) {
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

        auto result456 = weather_at_(pos);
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
WorldServer::active_weather(Vec2F const& pos) const {
    auto result457 = weather_at_(pos);
    if (!result457)
        return std::unexpected(std::move(result457.error()));
    auto weather = std::move(*result457);
    return weather->active_weather();
}

std::expected<bool, StarException> WorldServer::is_underground(Vec2F const& pos) const {
    return worldTemplate_->underground_level() >= pos[1];
}

std::expected<bool, StarException> WorldServer::disable_death_drops() const {
    if (worldTemplate_->world_parameters())
        return worldTemplate_->world_parameters()->disableDeathDrops;
    return false;
}

std::span<PhysicsForceRegion const> WorldServer::force_regions() const {
    return forceRegions_;
}

std::expected<Json, StarException> WorldServer::get_property(String const& propertyName,
                                                             Json const& def) const {
    return worldProperties_.value(propertyName, def);
}

std::expected<void, StarException> WorldServer::set_property(String const& propertyName,
                                                             Json const& property) {
    // Kae: Properties set to null (nil from Lua) should be erased instead of lingering around
    auto entry = worldProperties_.find(propertyName);
    bool missing = entry == worldProperties_.end();
    if (missing ? !property.is_null() : property != entry->second) {
        if (missing)
            worldProperties_.emplace(propertyName, property);
        else if (property.is_null())
            worldProperties_.erase(entry);
        else {
            entry->second = property;
        }
        for (auto const& pair : clientInfo_)
            pair.second->outgoingPackets.push_back(std::make_shared<UpdateWorldPropertiesPacket>(
                JsonObject{{propertyName, property}}));
    }
    auto listener = worldPropertyListeners_.find(propertyName);
    if (listener != worldPropertyListeners_.end()) {
        if (!listener->second)
            return std::unexpected(WorldServerException("Empty world property listener"));
        auto result458 = listener->second(property);
        if (!result458)
            return std::unexpected(std::move(result458.error()));
    }
    return {};
}

void WorldServer::timer(float delay, WorldAction worldAction) {
    timers_.push_back({delay, worldAction});
}

std::expected<void, StarException> WorldServer::start_flying_sky(bool enterHyperspace,
                                                                 bool startInWarp, Json settings) {
    auto result459 = sky_->start_flying(enterHyperspace, startInWarp, std::move(settings));
    if (!result459)
        return std::unexpected(std::move(result459.error()));
    return {};
}

std::expected<void, StarException>
WorldServer::stop_flying_sky_at(SkyParameters const& destination) {
    auto result460 = sky_->stop_flying_at(destination);
    if (!result460)
        return std::unexpected(std::move(result460.error()));
    sky_->set_type(SkyType::Orbital);
    return {};
}

std::expected<void, StarException> WorldServer::set_orbital_sky(SkyParameters const& destination) {
    auto result461 = sky_->jump_to(destination);
    if (!result461)
        return std::unexpected(std::move(result461.error()));
    sky_->set_type(SkyType::Orbital);
    return {};
}

double WorldServer::epoch_time() const {
    return sky_->epoch_time();
}

std::uint32_t WorldServer::day() const {
    return sky_->day();
}

float WorldServer::day_length() const {
    return sky_->day_length();
}

float WorldServer::time_of_day() const {
    return sky_->time_of_day();
}

std::shared_ptr<LuaRoot> WorldServer::lua_root() {
    return luaRoot_;
}

std::expected<StringMap<LuaCallbacks>, StarException> WorldServer::lua_thread_callbacks() const {
    return luaThreadCallbacks_;
}

std::expected<RpcPromise<Vec2F>, StarException>
WorldServer::find_unique_entity(String const& uniqueId) {
    auto result462 = worldStorage_->find_unique_entity(uniqueId);
    if (!result462)
        return std::unexpected(std::move(result462.error()));
    if (auto pos = std::move(*result462))
        return RpcPromise<Vec2F>::make_fulfilled(*pos);
    else {
        return RpcPromise<Vec2F>::make_failed("Unknown entity");
    }
}

Uuid WorldServer::register_entity_reply_(PendingEntityReply reply) {
    while (true) {
        Uuid uuid(root().random());
        if (entityMessageResponses_.try_emplace(uuid, std::move(reply)).second)
            return uuid;
    }
}

std::expected<RpcPromise<Json>, StarException>
WorldServer::send_entity_message(std::variant<EntityId, String> const& targetId,
                                 String const& message, JsonArray const& args) {
    std::shared_ptr<Entity> entity;
    if (std::holds_alternative<EntityId>(targetId))
        entity = entityMap_->entity(std::get<EntityId>(targetId));
    else {
        auto loadedId = load_unique_entity(std::get<String>(targetId));
        if (!loadedId)
            return std::unexpected(std::move(loadedId.error()));
        entity = entityMap_->entity(std::move(*loadedId));
    }

    if (!entity) {
        return RpcPromise<Json>::make_failed("Unknown entity");
    } else if (entity->is_master()) {
        return to_message_promise(entity->receive_message(SERVER_CONNECTION_ID, message, args),
                                  "Message not handled by entity");
    } else {
        auto owner = connection_for_entity(entity->entity_id());
        if (!owner)
            return RpcPromise<Json>::make_failed("Entity has no owning connection");
        auto destination = clientInfo_.value(*owner);
        if (!destination)
            return RpcPromise<Json>::make_failed("Client disconnected");
        auto [promise, keeper] = RpcPromise<Json>::make_pair();
        auto uuid = register_entity_reply_({*owner, std::move(keeper)});
        destination->outgoingPackets.push_back(
            std::make_shared<EntityMessagePacket>(entity->entity_id(), message, args, uuid));
        return promise;
    }
}

void WorldServer::set_player_start(Vec2F const& startPosition, bool respawnInWorld) {
    playerStart_ = startPosition;
    respawnInWorld_ = respawnInWorld;
    adjustPlayerStart_ = false;
    for (auto const& pair : clientInfo_)
        pair.second->outgoingPackets.push_back(
            std::make_shared<SetPlayerStartPacket>(playerStart_, respawnInWorld_));
}

std::expected<Vec2F, StarException> WorldServer::find_player_start_(std::optional<Vec2F> firstTry) {
    auto result465 = serverConfig_.get("playerStartRegionSize");
    if (!result465)
        return std::unexpected(std::move(result465.error()));
    auto result466 = json_to_vec2f(std::move(*result465));
    if (!result466)
        return std::unexpected(std::move(result466.error()));
    Vec2F spawnRectSize = std::move(*result466);
    auto result467 = serverConfig_.get_int("playerStartRegionMaximumVerticalSearch");
    if (!result467)
        return std::unexpected(std::move(result467.error()));
    auto maximumVerticalSearch = std::move(*result467);
    auto result468 = serverConfig_.get_int("playerStartRegionMaximumTries");
    if (!result468)
        return std::unexpected(std::move(result468.error()));
    auto maximumTries = std::move(*result468);

    static const Set<DungeonId> allowedSpawnDungeonIds = {NO_DUNGEON_ID, SPAWN_DUNGEON_ID,
                                                          CONSTRUCTION_DUNGEON_ID,
                                                          DESTROYED_BLOCK_DUNGEON_ID};

    Vec2F pos;
    if (firstTry)
        pos = *firstTry;
    else {
        auto result469 = worldTemplate_->find_sensible_player_start();
        if (!result469)
            return std::unexpected(std::move(result469.error()));
        pos = Vec2F(std::move(*result469).value_or(Vec2I(0, worldTemplate_->surface_level())));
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
            auto result470 = generate_region(RectI::integral(spawnRect));
            if (!result470)
                return std::unexpected(std::move(result470.error()));
            auto result471 = rect_tile_collision(RectI::integral(spawnRect), collideWithAnything);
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
                if (tileArray_->tile(Vec2I::floor(pos)).liquid.liquid != EMPTY_LIQUID_ID)
                    break;

                RectF spawnRect = RectF(pos[0] - spawnRectSize[0] / 2, pos[1],
                                        pos[0] + spawnRectSize[0] / 2, pos[1] + spawnRectSize[1]);

                auto result472 = generate_region(RectI::integral(spawnRect));
                if (!result472)
                    return std::unexpected(std::move(result472.error()));

                auto result473 = get_server_tile(Vec2I::floor(pos), false);
                if (!result473)
                    return std::unexpected(std::move(result473.error()));
                auto tileDungeonId = result473->get().dungeonId;

                if (!allowedSpawnDungeonIds.contains(tileDungeonId))
                    break;

                auto result475 =
                    rect_tile_collision(RectI::integral(spawnRect), collideWithAnything);
                if (!result475)
                    return std::unexpected(std::move(result475.error()));
                if (!std::move(*result475) && spawnRect.y_max() < geometry_.height())
                    return pos;

                ++pos[1];
            }
        }

        auto result476 = worldTemplate_->find_sensible_player_start();
        if (!result476)
            return std::unexpected(std::move(result476.error()));
        pos = Vec2F(std::move(*result476).value_or(Vec2I(0, worldTemplate_->surface_level())));
    }

    return pos;
}

std::expected<Vec2F, StarException> WorldServer::find_player_space_start_(float targetX) {
    auto result477 = serverConfig_.get("playerSpaceStartRegionSize");
    if (!result477)
        return std::unexpected(std::move(result477.error()));
    auto result478 = json_to_vec2f(std::move(*result477));
    if (!result478)
        return std::unexpected(std::move(result478.error()));
    Vec2F testRectSize = std::move(*result478);
    auto result479 = serverConfig_.get_float("playerSpaceStartDistanceIncrement");
    if (!result479)
        return std::unexpected(std::move(result479.error()));
    auto distanceIncrement = std::move(*result479);
    auto result480 = serverConfig_.get_int("playerSpaceStartMaximumTries");
    if (!result480)
        return std::unexpected(std::move(result480.error()));
    auto maximumTries = std::move(*result480);

    Vec2F basePos = Vec2F(targetX, geometry_.height() * 0.5);

    CollisionSet collideWithAnything{CollisionKind::Null, CollisionKind::Block,
                                     CollisionKind::Dynamic, CollisionKind::Platform,
                                     CollisionKind::Slippery};
    for (int t = 0; t < maximumTries; ++t) {
        Vec2F testPos =
            geometry_.limit(basePos + Vec2F::with_angle(this->root().random().uniform_float() * 2 *
                                                            std::numbers::pi,
                                                        t * distanceIncrement));
        RectF testRect = RectF::with_center(testPos, testRectSize);
        auto result481 = generate_region(RectI::integral(testRect));
        if (!result481)
            return std::unexpected(std::move(result481.error()));
        auto result482 = rect_tile_collision(RectI::integral(testRect), collideWithAnything);
        if (!result482)
            return std::unexpected(std::move(result482.error()));
        if (!std::move(*result482))
            return testPos;
    }

    return basePos;
}

std::expected<void, StarException> WorldServer::read_metadata_() {
    auto result483 = this->root().dungeon_definitions();
    if (!result483)
        return std::unexpected(std::move(result483.error()));
    auto dungeonDefinitions = std::move(*result483);
    auto result484 = this->root().versioning_database();
    if (!result484)
        return std::unexpected(std::move(result484.error()));
    auto versioningDatabase = std::move(*result484);

    auto result485 = worldStorage_->world_metadata();
    if (!result485)
        return std::unexpected(std::move(result485.error()));
    auto result486 =
        versioningDatabase->load_versioned_json(std::move(*result485), "WorldMetadata");
    if (!result486)
        return std::unexpected(std::move(result486.error()));
    auto metadata = std::move(*result486);

    auto result487 = metadata.get("playerStart");
    if (!result487)
        return std::unexpected(std::move(result487.error()));
    auto result488 = json_to_vec2f(std::move(*result487));
    if (!result488)
        return std::unexpected(std::move(result488.error()));
    playerStart_ = std::move(*result488);
    auto result489 = metadata.get_bool("respawnInWorld");
    if (!result489)
        return std::unexpected(std::move(result489.error()));
    respawnInWorld_ = std::move(*result489);
    auto result490 = metadata.get_bool("adjustPlayerStart");
    if (!result490)
        return std::unexpected(std::move(result490.error()));
    adjustPlayerStart_ = std::move(*result490);
    auto result491 = metadata.get("worldTemplate");
    if (!result491)
        return std::unexpected(std::move(result491.error()));
    auto worldTemplate = WorldTemplate::create(this->root(), std::move(*result491));
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    worldTemplate_ = std::move(*worldTemplate);
    auto result492 = metadata.get("centralStructure");
    if (!result492)
        return std::unexpected(std::move(result492.error()));
    auto result493 = WorldStructure::create(std::move(*result492));
    if (!result493)
        return std::unexpected(std::move(result493.error()));
    centralStructure_ = std::move(*result493);
    auto result494 = metadata.get("protectedDungeonIds");
    if (!result494)
        return std::unexpected(std::move(result494.error()));
    auto result495 =
        json_to_set<StableHashSet<DungeonId>>(std::move(*result494), std::mem_fn(&Json::to_uint));
    if (!result495)
        return std::unexpected(std::move(result495.error()));
    protectedDungeonIds_ = std::move(*result495);
    auto result496 = metadata.get_object("worldProperties");
    if (!result496)
        return std::unexpected(std::move(result496.error()));
    worldProperties_ = std::move(*result496);
    auto result497 = metadata.get_bool("spawningEnabled");
    if (!result497)
        return std::unexpected(std::move(result497.error()));
    spawner_->set_active(*result497);

    dungeonIdGravity_.clear();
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
        dungeonIdGravity_.set(std::move(*result499), std::move(*result500));
    }

    dungeonIdBreathable_.clear();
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
        dungeonIdBreathable_.set(std::move(*result502), std::move(*result503));
    }
    return {};
}

std::expected<void, StarException> WorldServer::write_metadata_() {
    auto result504 = this->root().versioning_database();
    if (!result504)
        return std::unexpected(std::move(result504.error()));
    auto versioningDatabase = std::move(*result504);

    auto result505 = worldTemplate_->store();
    if (!result505)
        return std::unexpected(std::move(result505.error()));
    auto result506 = centralStructure_.store();
    if (!result506)
        return std::unexpected(std::move(result506.error()));
    auto result507 = json_from_set(protectedDungeonIds_);
    if (!result507)
        return std::unexpected(std::move(result507.error()));
    Json metadata =
        JsonObject{{"playerStart", json_from_vec2f(playerStart_)},
                   {"respawnInWorld", respawnInWorld_},
                   {"adjustPlayerStart", adjustPlayerStart_},
                   {"worldTemplate", std::move(*result505)},
                   {"centralStructure", std::move(*result506)},
                   {"protectedDungeonIds", std::move(*result507)},
                   {"worldProperties", worldProperties_},
                   {"spawningEnabled", spawner_->active()},
                   {"dungeonIdGravity",
                    [&gravityByDungeon = dungeonIdGravity_]() {
                        JsonArray gravity;
                        gravity.reserve(gravityByDungeon.size());
                        for (auto const& p : gravityByDungeon)
                            gravity.push_back(JsonArray{p.first, p.second});
                        return gravity;
                    }()},
                   {"dungeonIdBreathable", [&breathableByDungeon = dungeonIdBreathable_]() {
                        JsonArray breathable;
                        breathable.reserve(breathableByDungeon.size());
                        for (auto const& p : breathableByDungeon)
                            breathable.push_back(JsonArray{p.first, p.second});
                        return breathable;
                    }()}};

    auto result508 = versioningDatabase->make_current_versioned_json("WorldMetadata", metadata);
    if (!result508)
        return std::unexpected(std::move(result508.error()));
    auto result509 = worldStorage_->set_world_metadata(std::move(*result508));
    if (!result509)
        return std::unexpected(std::move(result509.error()));
    return {};
}

std::expected<bool, StarException> WorldServer::is_visible_to_player(RectF const& region) const {
    for (auto const& p : clientInfo_) {
        auto result510 = p.second->monitoring_regions(entityMap_);
        if (!result510)
            return std::unexpected(std::move(result510.error()));
        for (auto const& playerRegion : std::move(*result510)) {
            auto result511 = geometry_.rect_intersects_rect(RectF(playerRegion), region);
            if (!result511)
                return std::unexpected(std::move(result511.error()));
            if (std::move(*result511))
                return true;
        }
    }
    return false;
}

WorldServer::ClientInfo::ClientInfo(ConnectionId clientId, InterpolationTracker const& tracker)
    : clientId(clientId),
      subWorldId(MAIN_CLIENT_WORLD_ID),
      skyNetVersion(0),
      weatherNetVersion(0),
      pendingForward(false),
      started(false),
      local(false),
      admin(false),
      interpolationTracker(tracker) {}

std::expected<std::shared_ptr<WorldServer::ClientInfo>, StarException>
WorldServer::ClientInfo::create(Root& root, ConnectionId clientId,
                                InterpolationTracker const& tracker) {
    auto state = WorldClientState::create(root);
    if (!state)
        return std::unexpected(std::move(state.error()));
    auto info = std::make_shared<ClientInfo>(clientId, tracker);
    info->clientState = std::move(*state);
    return info;
}

std::expected<List<RectI>, StarException>
WorldServer::ClientInfo::monitoring_regions(std::shared_ptr<EntityMap> const& entityMap) const {
    return clientState->monitoring_regions([entityMap](EntityId entityId) -> std::optional<RectI> {
        if (auto entity = entityMap->entity(entityId))
            return RectI::integral(entity->meta_bound_box().translated(entity->position()));
        return {};
    });
}

bool WorldServer::ClientInfo::needs_damage_notification(RemoteDamageNotification const& rdn) const {
    if (clientId == connection_for_entity(rdn.sourceEntityId) ||
        clientId == connection_for_entity(rdn.damageNotification.targetEntityId))
        return true;

    if (clientSlavesNetVersion.contains(rdn.damageNotification.targetEntityId))
        return true;

    if (clientState->window().contains(Vec2I::floor(rdn.damageNotification.position)))
        return true;

    return false;
}

std::expected<std::shared_ptr<InteractiveEntity>, StarException>
WorldServer::get_interactive_in_range(Vec2F const& targetPosition, Vec2F const& sourcePosition,
                                      float maxRange) const {
    auto result512 = world_impl::get_interactive_in_range(geometry_, entityMap_, targetPosition,
                                                          sourcePosition, maxRange);
    if (!result512)
        return std::unexpected(std::move(result512.error()));
    return std::move(*result512);
}

std::expected<bool, StarException> WorldServer::can_reach_entity(Vec2F const& position,
                                                                 float radius,
                                                                 EntityId targetEntity,
                                                                 bool preferInteractive) const {
    return world_impl::can_reach_entity(geometry_, *tileArray_, *entityMap_, position, radius,
                                        targetEntity, preferInteractive);
}

std::expected<RpcPromise<InteractAction>, StarException>
WorldServer::interact(InteractRequest const& request) {
    if (auto entity = as<InteractiveEntity>(entityMap_->entity(request.targetId))) {
        auto action = entity->interact(request);
        if (!action)
            return std::unexpected(std::move(action.error()));
        return RpcPromise<InteractAction>::make_fulfilled(std::move(*action));
    }
    return RpcPromise<InteractAction>::make_fulfilled(InteractAction());
}

std::expected<void, StarException> WorldServer::setup_force_regions_() {
    forceRegions_.clear();
    if (!worldTemplate_)
        return {};
    auto parameters = worldTemplate_->world_parameters();
    if (!parameters || parameters->worldEdgeForceRegions == WorldEdgeForceRegionType::None)
        return {};
    return parameters->append_edge_force_regions(forceRegions_, serverConfig_,
                                                 Vec2F(worldTemplate_->size()),
                                                 PhysicsCategoryFilter::whitelist(
                                                     {"player", "monster", "npc", "vehicle",
                                                      "itemdrop"}));
}

std::expected<void, StarException>
WorldServer::set_template(std::shared_ptr<WorldTemplate> newTemplate) {
    worldTemplate_ = std::move(newTemplate);
    for (auto& client : client_ids()) {
        auto result517 = clientInfo_.get(client);
        if (!result517)
            return std::unexpected(std::move(result517.error()));
        auto& info = result517->get();
        bool local = info->local;
        bool isAdmin = info->admin;
        auto netRules = info->clientState->net_compatibility_rules();
        auto subWorldId = info->subWorldId;
        SpawnTarget spawnTarget;
        if (auto player = client_player(client)) {
            auto feetOffset = player->feet_offset();
            if (!feetOffset)
                return std::unexpected(std::move(feetOffset.error()));
            spawnTarget = SpawnTargetPosition(player->position() + *feetOffset);
        }
        auto result518 = remove_client(client);
        if (!result518)
            return std::unexpected(std::move(result518.error()));
        auto result519 = add_client(client, spawnTarget, local, isAdmin, netRules, subWorldId);
        if (!result519)
            return std::unexpected(std::move(result519.error()));
    }
    return {};
}

std::expected<void, StarException> WorldServer::wire(Vec2I const& outputPosition,
                                                     std::size_t outputIndex,
                                                     Vec2I const& inputPosition,
                                                     std::size_t inputIndex) {
    WireConnection output = {.entityLocation = outputPosition, .nodeIndex = outputIndex};
    WireConnection input = {.entityLocation = inputPosition, .nodeIndex = inputIndex};
    auto result520 = at_tile<WireEntity>(input.entityLocation);
    if (!result520)
        return std::unexpected(std::move(result520.error()));
    for (auto const& source : std::move(*result520)) {
        auto result521 = at_tile<WireEntity>(output.entityLocation);
        if (!result521)
            return std::unexpected(std::move(result521.error()));
        for (auto const& target : std::move(*result521)) {
            auto result522 = source->add_node_connection(WireNode{.direction = WireDirection::Input,
                                                                  .nodeIndex = input.nodeIndex},
                                                         output);
            if (!result522)
                return std::unexpected(std::move(result522.error()));
            auto result523 =
                target->add_node_connection(WireNode{.direction = WireDirection::Output,
                                                     .nodeIndex = output.nodeIndex},
                                            input);
            if (!result523)
                return std::unexpected(std::move(result523.error()));
        }
    }
    return {};
}

}  // namespace Star
