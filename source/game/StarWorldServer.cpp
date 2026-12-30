#include <stdio.h>

import std;
import star.algorithm;
import star.bi_map;
import star.byte_array;
import star.casting;
import star.format;
import star.hash;
import star.xx_hash;
import star.io_device;
import star.json;
import star.json_codec;
import star.json_extra;
import star.line;
import star.list;
import star.logging;
import star.lua;
import star.map;
import star.math_common;
import star.net_compatibility;
import star.optional;
import star.ordered_map;
import star.random;
import star.rect;
import star.rpc_promise;
import star.set;
import star.small_vector;
import star.string;
import star.time;
import star.uuid;
import star.vector;

import star.actor_system;
import star.assets;
import star.biome;
import star.biome_database;
import star.biome_placement;
import star.blocks_along_line;
import star.cellular_lighting;
import star.cellular_liquid;
import star.celestial_lua_bindings;
import star.collision_block;
import star.collision_generator;
import star.container_object;
import star.content_runtime;
import star.damage;
import star.damage_manager;
import star.damage_types;
import star.dungeon_generator;
import star.entity;
import star.entity_factory;
import star.entity_map;
import star.entity_registry;
import star.motion_storage;
import star.entity_message_promise_queue;
import star.falling_blocks_agent;
import star.force_regions;
import star.game_timers;
import star.game_types;
import star.interaction_types;
import star.interactive_entity;
import star.interpolation_tracker;
import star.item;
import star.item_descriptor;
import star.item_drop;
import star.liquid_types;
import star.liquids_database;
import star.lua_components;
import star.lua_root;
import star.material_database;
import star.material_types;
import star.message_types;
import star.net_packets;
import star.net_packet_socket;
import star.replica_isolation;
import star.fault_isolation;
import star.object;
import star.plant;
import star.performance;
import star.object_database;
import star.player;
import star.player_factory;
import star.projectile;
import star.radio_message_database;
import star.root;
import star.simulation_boundary;
import star.sky;
import star.sky_parameters;
import star.sky_types;
import star.spawner;
import star.tile_damage;
import star.tile_entity;
import star.tile_modification;
import star.tile_sector_array;
import star.universe_server;
import star.universe_server_lua_bindings;
import star.universe_settings;
import star.warp_target_entity;
import star.warping;
import star.weather;
import star.weather_types;
import star.wire_entity;
import star.wire_processor;
import star.wiring;
import star.world;
import star.platformer_astar;
import star.world_client_state;
import star.world_generation;
import star.generation_profile;
import star.world_geometry;
import star.world_impl;
import star.world_layout;
import star.world_parameters;
import star.world_scripts;
import star.world_server;
import star.world_services;
import star.world_simulation;
import star.simulation_graph;
import star.simulation_batches;
import star.world_storage;
import star.world_structure;
import star.world_template;
import star.world_tiles;

namespace Star {

std::uint64_t WorldReplayAccess::publication(WorldServer const& world) {
    return world.services().content.publication();
}

bool WorldReplayAccess::spawning_enabled(WorldServer const& world) {
    return world.spawner_ && world.spawner_->active();
}

WorldServer::WorldServer(Root& root)
    : World(root),
      motionBatches_(root.simulation_batches().shared_world()) {}

std::expected<void, StarException> WorldServer::init_universe_settings_(
    std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource) {
    if (catalogSource) {
        universeSettings_ = catalogSource->get().create_isolated();
    } else {
        auto settings = UniverseSettings::create(root());
        if (!settings)
            return std::unexpected(std::move(settings.error()));
        universeSettings_ = std::move(*settings);
    }
    return {};
}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, std::shared_ptr<WorldTemplate> const& worldTemplate,
                    std::unique_ptr<IODevice> storage,
                    std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource) {
    auto binding = root.content().pin();
    auto world = std::shared_ptr<WorldServer>(new WorldServer(root));
    auto spawner = Spawner::create(root);
    if (!spawner)
        return std::unexpected(std::move(spawner.error()));
    world->spawner_ = std::move(*spawner);
    world->worldState_.worldTemplate = worldTemplate;
    auto worldStorage =
        WorldStorage::create(world->services(), worldTemplate->size(), std::move(storage),
                             std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->persistence_.storage = std::move(*worldStorage);
    world->metadata_.adjustPlayerStart = true;
    if (auto settings = world->init_universe_settings_(catalogSource); !settings)
        return std::unexpected(std::move(settings.error()));
    world->worldId_ = worldTemplate->world_name();
    world->expiryTimer_ = GameTimer(0.0f);
    if (auto result = world->init_(binding.snapshot(), true); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            world->persistence_.write_metadata(binding.snapshot(), world->metadata_,
                                               *world->worldState_.worldTemplate, *world->spawner_);
        !result)
        return std::unexpected(std::move(result.error()));
    world->persistence_.mark_ready();
    return world;
}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, Vec2U const& size, std::unique_ptr<IODevice> storage,
                    std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource) {
    auto binding = root.content().pin();
    auto worldTemplate = WorldTemplate::create(root, size);
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    return create(root, *worldTemplate, std::move(storage), catalogSource);
}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, std::unique_ptr<IODevice> storage,
                    std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource) {
    auto binding = root.content().pin();
    auto world = std::shared_ptr<WorldServer>(new WorldServer(root));
    auto spawner = Spawner::create(root);
    if (!spawner)
        return std::unexpected(std::move(spawner.error()));
    world->spawner_ = std::move(*spawner);
    auto worldStorage = WorldStorage::create(world->services(), std::move(storage),
                                             std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->persistence_.storage = std::move(*worldStorage);
    if (auto settings = world->init_universe_settings_(catalogSource); !settings)
        return std::unexpected(std::move(settings.error()));
    world->worldId_ = "Nowhere";
    if (auto result =
            world->persistence_.read_metadata(root, binding.snapshot(), world->metadata_,
                                              world->worldState_.worldTemplate, *world->spawner_);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = world->init_(binding.snapshot(), false); !result)
        return std::unexpected(std::move(result.error()));
    world->persistence_.mark_ready();
    return world;
}

std::expected<std::shared_ptr<WorldServer>, StarException>
WorldServer::create(Root& root, WorldChunks const& chunks,
                    std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource) {
    auto binding = root.content().pin();
    auto world = std::shared_ptr<WorldServer>(new WorldServer(root));
    auto spawner = Spawner::create(root);
    if (!spawner)
        return std::unexpected(std::move(spawner.error()));
    world->spawner_ = std::move(*spawner);
    auto worldStorage =
        WorldStorage::create(world->services(), chunks, std::make_shared<WorldGenerator>(*world));
    if (!worldStorage)
        return std::unexpected(std::move(worldStorage.error()));
    world->persistence_.storage = std::move(*worldStorage);
    if (auto settings = world->init_universe_settings_(catalogSource); !settings)
        return std::unexpected(std::move(settings.error()));
    world->worldId_ = "Nowhere";
    if (auto result =
            world->persistence_.read_metadata(root, binding.snapshot(), world->metadata_,
                                              world->worldState_.worldTemplate, *world->spawner_);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = world->init_(binding.snapshot(), false); !result)
        return std::unexpected(std::move(result.error()));
    world->persistence_.mark_ready();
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
    if (!persistence_.begin_close())
        return {};
    auto binding = services().content.pin();
    replication_.promises.clear();

    std::optional<StarException> error;
    auto recordError = [&](StarException next) {
        if (error)
            *error = error->with_context(
                Star::format("Additional error closing world: {}", next.what()));
        else
            error = std::move(next);
    };
    // A directly owned world has no thread to drain connections for it.
    // Replicas must leave through replication, before scripts and storage close.
    for (auto client : client_ids()) {
        if (auto removed = remove_client(client); !removed)
            recordError(std::move(removed.error()));
    }
    scripts_.uninit([&](std::expected<void, StarException> result) {
        if (!result)
            recordError(std::move(result.error()));
    });
    if (spawner_) {
        if (auto result = spawner_->uninit(); !result)
            recordError(std::move(result.error()));
    }

    return persistence_.finish_close(*this, binding.snapshot(), std::move(error));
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
    worldState_.sky->set_reference_clock(clock);
    referenceClock_ = std::move(clock);
}

std::expected<WorldServer::WeatherDomains, StarException>
WorldServer::prepare_weather_domains_(List<WorldTemplate::WeatherDomain> const& definitions,
                                      bool preserveNonSurface) const {
    WeatherDomains prepared;
    prepared.domains.reserve(definitions.size());
    auto effectsActive = [&world = *this](Vec2I const& pos) -> std::expected<bool, StarException> {
        auto const& tile = world.worldState_.tiles->tile(pos);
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
        (*weather)->setup(domain.pool, static_cast<float>(domain.effectsMinHeight),
                          worldState_.geometry(), effectsActive);
        (*weather)->set_reference_clock(referenceClock_);
        prepared.domains.set(domain.name, std::move(*weather));
    }

    auto emptyWeather = ServerWeather::create(root());
    if (!emptyWeather)
        return std::unexpected(std::move(emptyWeather.error()));
    (*emptyWeather)->setup({}, 0, worldState_.geometry(), effectsActive);
    (*emptyWeather)->set_reference_clock(referenceClock_);
    prepared.empty = std::move(*emptyWeather);
    return prepared;
}

void WorldServer::commit_weather_domains_(WeatherDomains&& weather) {
    weatherDomains_ = std::move(weather.domains);
    emptyWeather_ = std::move(weather.empty);
    for (auto const& [id, client] : replication_.clients) {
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
    auto tile = world_impl::environment_tile(position);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    auto weatherLayer = worldState_.worldTemplate->weather_layer_at(*tile);
    if (!weatherLayer)
        return std::unexpected(std::move(weatherLayer.error()));
    if (auto layer = *weatherLayer)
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
    auto binding = services().content.pin();
    auto universeCallbacks = lua_bindings::make_universe_server_callbacks(this->root(), universe);
    if (!universeCallbacks)
        return std::unexpected(std::move(universeCallbacks.error()));
    scripts_.callbacks["universe"] = std::move(*universeCallbacks);
    auto celestialCallbacks = lua_bindings::make_celestial_callbacks(this->root(), universe);
    if (!celestialCallbacks)
        return std::unexpected(std::move(celestialCallbacks.error()));
    scripts_.callbacks["celestial"] = std::move(*celestialCallbacks);
    scripts_.lua->add_callbacks("universe", scripts_.callbacks["universe"]);
    scripts_.lua->add_callbacks("celestial", scripts_.callbacks["celestial"]);
    auto assetsResult = binding.snapshot().get<Assets>();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto scriptContextsResult = (*assetsResult)->json("/worldserver.config:scriptContexts");
    if (!scriptContextsResult)
        return std::unexpected(std::move(scriptContextsResult.error()));
    auto contexts = scriptContextsResult->iterate_object();
    if (!contexts)
        return std::unexpected(std::move(contexts.error()));
    for (auto const& [name, scripts] : *contexts) {
        auto scriptComponent = std::make_shared<ScriptComponent>(this->root());
        auto paths = scripts.as<StringList>();
        if (!paths)
            return std::unexpected(std::move(paths.error()));
        if (auto set = scriptComponent->set_scripts(std::move(*paths)); !set)
            return set;

        scripts_.contexts.set(name, scriptComponent);
        if (auto invoked = recover_lua_script_error(scriptComponent->init(*this)); !invoked)
            return invoked;
    }
    return {};
}

std::expected<void, StarException>
WorldServer::set_central_structure(WorldStructure centralStructure) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    auto binding = services().content.pin();
    auto spawn = centralStructure.flagged_blocks("playerSpawn").first();
    if (!spawn)
        return std::unexpected(std::move(spawn.error()));
    centralStructure.set_anchor_position(Vec2I(worldState_.geometry().size()) / 2);
    Vec2F const playerStart = Vec2F(spawn->get()) + Vec2F(0, 1);

    if (auto removed = remove_central_structure(); !removed)
        return removed;

    metadata_.centralStructure = std::move(centralStructure);
    metadata_.playerStart = playerStart;
    metadata_.adjustPlayerStart = false;

    auto materialDatabaseResult = binding.snapshot().get<MaterialDatabase>();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto materialDatabase = std::move(*materialDatabaseResult);
    for (auto const& foregroundBlock : metadata_.centralStructure.foreground_blocks()) {
        if (auto generated = generate_region(RectI::with_size(foregroundBlock.position, {1, 1}));
            !generated)
            return generated;
        if (auto tile = worldState_.tiles->modify_tile(foregroundBlock.position)) {
            if (tile->get().foreground == EMPTY_MATERIAL_ID) {
                tile->get().foreground = foregroundBlock.materialId;
                tile->get().foregroundColorVariant = foregroundBlock.materialColor;
                tile->get().foregroundHueShift = foregroundBlock.materialHue;
                tile->get().foregroundMod = foregroundBlock.materialMod;
                auto collisionKind =
                    materialDatabase->material_collision_kind(foregroundBlock.materialId);
                if (!collisionKind)
                    return std::unexpected(std::move(collisionKind.error()));
                if (tile->get().update_collision(*collisionKind))
                    world_impl::invalidate_collision_cache(*worldState_.tiles,
                                                           RectI::with_size(foregroundBlock
                                                                                .position,
                                                                            {1, 1}));
                replication_.queue_tile(*worldState_.tiles, foregroundBlock.position);
            }
        }
    }

    for (auto const& backgroundBlock : metadata_.centralStructure.background_blocks()) {
        if (auto generated = generate_region(RectI::with_size(backgroundBlock.position, {1, 1}));
            !generated)
            return generated;
        if (auto tile = worldState_.tiles->modify_tile(backgroundBlock.position)) {
            if (tile->get().background == EMPTY_MATERIAL_ID) {
                tile->get().background = backgroundBlock.materialId;
                tile->get().backgroundColorVariant = backgroundBlock.materialColor;
                tile->get().backgroundHueShift = backgroundBlock.materialHue;
                tile->get().backgroundMod = backgroundBlock.materialMod;
                replication_.queue_tile(*worldState_.tiles, backgroundBlock.position);
            }
        }
    }

    auto objectDatabaseResult = binding.snapshot().get<ObjectDatabase>();
    if (!objectDatabaseResult)
        return std::unexpected(std::move(objectDatabaseResult.error()));
    auto objectDatabase = std::move(*objectDatabaseResult);
    // Object initialization can run Lua, but neither placement nor its callbacks
    // can replace the central structure; only the universe's ship setup does.
    for (auto const& structureObject : metadata_.centralStructure.objects()) {
        if (auto generated = generate_region(RectI::with_size(structureObject.position, {1, 1}));
            !generated)
            return generated;
        auto placedObject = objectDatabase->create_for_placement(*this, structureObject.name,
                                                                 structureObject.position,
                                                                 structureObject.direction,
                                                                 structureObject.parameters);
        if (!placedObject)
            return std::unexpected(std::move(placedObject.error()));
        if (auto object = std::move(*placedObject)) {
            if (auto added = add_entity(object); !added)
                return added;
        }
    }

    if (!replication_.clients.empty()) {
        auto structureData = metadata_.centralStructure.store();
        if (!structureData)
            return std::unexpected(std::move(structureData.error()));
        for (auto const& [_, client] : replication_.clients) {
            client->outgoingPackets.push_back(
                std::make_shared<CentralStructureUpdatePacket>(*structureData));
        }
    }

    return {};
}

WorldStructure const& WorldServer::central_structure() const {
    return metadata_.centralStructure;
}

std::expected<void, StarException> WorldServer::remove_central_structure() {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    auto binding = services().content.pin();
    for (auto const& structureObject : metadata_.centralStructure.objects()) {
        if (!structureObject.residual) {
            if (auto generated =
                    generate_region(RectI::with_size(structureObject.position, {1, 1}));
                !generated)
                return generated;
            auto objects = at_tile<Object>(structureObject.position);
            if (!objects)
                return std::unexpected(std::move(objects.error()));
            for (auto const& objectEntity : std::move(*objects)) {
                bool matchesStructure =
                    static_cast<bool>(objectEntity->tile_position() == structureObject.position);
                if (matchesStructure) {
                    auto objectName = objectEntity->name();
                    if (!objectName)
                        return std::unexpected(std::move(objectName.error()));
                    matchesStructure = static_cast<bool>(*objectName == structureObject.name);
                }
                if (matchesStructure) {
                    if (auto removed = remove_entity(objectEntity->entity_id(), false); !removed)
                        return removed;
                }
            }
        }
    }

    for (auto const& backgroundBlock : metadata_.centralStructure.background_blocks()) {
        if (!backgroundBlock.residual) {
            if (auto generated =
                    generate_region(RectI::with_size(backgroundBlock.position, {1, 1}));
                !generated)
                return generated;
            if (auto tile = worldState_.tiles->modify_tile(backgroundBlock.position)) {
                if (tile->get().background == backgroundBlock.materialId) {
                    tile->get().background = EMPTY_MATERIAL_ID;
                    tile->get().backgroundMod = NO_MOD_ID;
                    replication_.queue_tile(*worldState_.tiles, backgroundBlock.position);
                }
            }
        }
    }

    for (auto const& foregroundBlock : metadata_.centralStructure.foreground_blocks()) {
        if (!foregroundBlock.residual) {
            if (auto generated =
                    generate_region(RectI::with_size(foregroundBlock.position, {1, 1}));
                !generated)
                return generated;
            if (auto tile = worldState_.tiles->modify_tile(foregroundBlock.position)) {
                if (tile->get().foreground == foregroundBlock.materialId) {
                    tile->get().foreground = EMPTY_MATERIAL_ID;
                    tile->get().foregroundMod = NO_MOD_ID;
                    if (tile->get().update_collision(CollisionKind::None))
                        world_impl::invalidate_collision_cache(*worldState_.tiles,
                                                               RectI::with_size(foregroundBlock
                                                                                    .position,
                                                                                {1, 1}));
                    replication_.queue_tile(*worldState_.tiles, foregroundBlock.position);
                }
            }
        }
    }
    return {};
}

std::expected<std::optional<Vec2F>, StarException>
WorldServer::unique_spawn_position_(SpawnTargetUniqueEntity const& uniqueId) const {
    auto id = persistence_.storage->load_unique_entity(uniqueId);
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto target = worldState_.entities->get<WarpTargetEntity>(*id);
    if (!target)
        return {};
    auto foot = target->foot_position();
    if (!foot)
        return std::unexpected(std::move(foot.error()));
    return target->position() + *foot;
}

std::expected<bool, StarException>
WorldServer::spawn_target_valid(SpawnTarget const& spawnTarget) const {
    if (auto unique = std::get_if<SpawnTargetUniqueEntity>(&spawnTarget))
        return unique_spawn_position_(*unique).transform(
            [](auto const& pos) { return pos.has_value(); });
    // X may cross the wrap seam. Reject non-finite or non-tile coordinates
    // before the space search or a floating-to-integral region conversion.
    auto validX = [](float const& x) {
        // Beyond this range a float can no longer distinguish adjoining tiles.
        constexpr auto EXTENT = 1u << std::numeric_limits<float>::digits;
        return is_finite(x) && std::abs(x) < EXTENT;
    };
    if (auto pos = std::get_if<SpawnTargetPosition>(&spawnTarget))
        return validX((*pos)[0]) && is_finite((*pos)[1]) && (*pos)[1] >= 0 &&
               (*pos)[1] < static_cast<float>(worldState_.geometry().height());
    if (auto x = std::get_if<SpawnTargetX>(&spawnTarget))
        return validX(x->value);
    return true;
}

std::expected<std::optional<WorldServer::SpawnRegion>, StarException>
WorldServer::prepare_spawn(SpawnTarget const& spawnTarget, SpawnMode mode) {
    OperationScope preparation(*this, {});
    auto binding = services().content.pin();
    Vec2F playerStart;
    if (auto unique = std::get_if<SpawnTargetUniqueEntity>(&spawnTarget)) {
        auto position = unique_spawn_position_(*unique);
        if (!position)
            return std::unexpected(std::move(position.error()));
        if (!*position)
            return {};
        playerStart = **position;
    } else {
        auto valid = spawn_target_valid(spawnTarget);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (!*valid)
            return {};
        if (auto pos = std::get_if<SpawnTargetPosition>(&spawnTarget)) {
            playerStart = *pos;
        } else if (auto x = std::get_if<SpawnTargetX>(&spawnTarget)) {
            auto spaceStart = find_player_space_start_(x->value);
            if (!spaceStart)
                return std::unexpected(std::move(spaceStart.error()));
            playerStart = *spaceStart;
        } else {
            if (metadata_.adjustPlayerStart && mode != SpawnMode::Poll) {
                auto spawnPoint = find_player_start_(metadata_.playerStart);
                if (!spawnPoint)
                    return std::unexpected(std::move(spawnPoint.error()));
                metadata_.playerStart = *spawnPoint;
            }
            playerStart = metadata_.playerStart;
        }
    }
    auto generationRadius = serverConfig_.get<std::int64_t>("playerStartInitialGenRadius");
    if (!generationRadius)
        return std::unexpected(std::move(generationRadius.error()));
    if (!std::in_range<int>(*generationRadius))
        return std::unexpected(WorldServerException("Player start radius exceeds tile range"));
    auto region = RectF(playerStart, playerStart).padded(static_cast<float>(*generationRadius));
    constexpr float TILE_LIMIT = static_cast<float>(std::numeric_limits<int>::max());
    if (!is_finite(playerStart[0]) || !is_finite(playerStart[1]) || region.x_min() <= -TILE_LIMIT ||
        region.x_max() >= TILE_LIMIT || region.y_min() <= -TILE_LIMIT ||
        region.y_max() >= TILE_LIMIT)
        return {};
    auto tiles = RectI::integral(region);
    if (mode == SpawnMode::Immediate) {
        // Also refresh residency on already prepared sectors before admission.
        if (auto generated = generate_region(tiles); !generated)
            return std::unexpected(std::move(generated.error()));
        return SpawnRegion{playerStart, region, true};
    }
    auto ready =
        mode == SpawnMode::Queue
            ? persistence_.signal_region(tiles, generatingDungeon_, WorldStorage::Interest::Arrival)
            : region_active(tiles);
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    return SpawnRegion{playerStart, region, *ready};
}

std::expected<bool, StarException>
WorldServer::add_client(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal,
                        bool isAdmin, NetCompatibilityRules netRules, ClientSubWorldId subWorldId) {
    return add_client_(clientId, spawnTarget, isLocal, isAdmin, netRules, subWorldId, {});
}

std::expected<bool, StarException>
WorldServer::add_client_(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal,
                         bool isAdmin, NetCompatibilityRules netRules, ClientSubWorldId subWorldId,
                         WorldPermissions permissions) {
    // Template changes may re-admit every client from within one sender's packet.
    OperationScope admission(*this, {});
    auto binding = services().content.pin();
    // if on a subworld, assumes connection id is the subworld's connectionid
    if (replication_.clients.contains(clientId))
        return false;

    // Departure scripts may have removed a unique target or changed the default
    // spawn. Re-resolve it, but don't activate the already prepared sectors twice.
    auto spawn = prepare_spawn(spawnTarget, SpawnMode::Immediate);
    if (!spawn)
        return std::unexpected(std::move(spawn.error()));
    if (!*spawn)
        return false;
    if (auto result = spawner_->activate_empty_region((*spawn)->region); !result)
        return std::unexpected(std::move(result.error()));

    return replication_.admit(*this, clientId, (*spawn)->position, isLocal, isAdmin, netRules,
                              subWorldId, permissions);
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::remove_client(ConnectionId clientId) {
    OperationScope departure(*this, {});
    auto binding = services().content.pin();
    auto clientEntry = replication_.clients.get(clientId);
    if (!clientEntry)
        return std::unexpected(std::move(clientEntry.error()));
    auto info = clientEntry->get();

    for (auto&& p : scripts_.contexts) {
        auto invoked = recover_lua_script_error(p.second->invoke("removeClient", clientId));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
        if (info->detached)
            return List<std::shared_ptr<Packet>>{};
    }

    // An uninit hook can retire another registration or replace the admission.
    if (auto removed = worldState_.entities->for_each_live(
            [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                if (info->detached || connection_for_entity(handle.id) != clientId)
                    return {};
                return commit_removal_(handle, false);
            });
        !removed)
        return std::unexpected(std::move(removed.error()));
    if (info->detached)
        return List<std::shared_ptr<Packet>>{};
    return replication_.disconnect(clientId, *info);
}

List<ConnectionId> WorldServer::client_ids() const {
    return replication_.clients.keys();
}

bool WorldServer::has_client(ConnectionId clientId) const {
    return replication_.clients.contains(clientId);
}

RectF WorldServer::client_window(ConnectionId clientId) const {
    auto i = replication_.clients.find(clientId);
    if (i != replication_.clients.end())
        return RectF(i->second->clientState->window());
    else
        return RectF::null();
}

std::shared_ptr<Player> WorldServer::client_player(ConnectionId clientId) const {
    auto i = replication_.clients.find(clientId);
    if (i != replication_.clients.end())
        return get<Player>(i->second->clientState->player_id());
    else
        return {};
}

std::expected<std::optional<Json>, StarException>
WorldServer::player_sync_size(EntityId entityId) const {
    auto player = get<Player>(entityId);
    if (!player || !player->is_slave())
        return {};
    auto client = origin_client_(player->operation_origin());
    if (!client || client->get().local || client->get().detached)
        return {};

    // Measure the full inventory, not the blank inventory sent to non-admin observers.
    auto rules = client->get().clientState->net_compatibility_rules();
    auto full = NetCompatibilityRules(rules.version(), true)
                    .with_status_effect_names(rules.supports_status_effect_names());
    auto size = player->sync_size(full);
    if (!size)
        return std::unexpected(std::move(size.error()));
    return size->set("clientId", client->get().clientId);
}

ClientSubWorldId WorldServer::client_sub_world(ConnectionId clientId) const {
    auto i = replication_.clients.find(clientId);
    if (i != replication_.clients.end())
        return i->second->subWorldId;
    else
        return 0;
}

List<EntityId> WorldServer::players() const {
    List<EntityId> playerIds;
    playerIds.reserve(replication_.clients.size());
    for (auto const& pair : replication_.clients)
        playerIds.push_back(pair.second->clientState->player_id());
    return playerIds;
}

OperationOrigin WorldServer::connection_origin(ConnectionId clientId) const {
    auto client = replication_.clients.find(clientId);
    return client == replication_.clients.end() ? OperationOrigin{} : client->second->origin;
}

OperationOrigin WorldServer::client_operation_(WorldReplication::ClientInfo const& client,
                                               EntityId playerId) const {
    if (connection_for_entity(playerId) == client.clientId) {
        if (auto player = get<Player>(playerId)) {
            auto const& origin = player->operation_origin();
            if (origin.player() == playerId && origin.same_session(client.origin))
                return origin;
        }
    }
    return client.origin;
}

namespace {

// A deposit may already be in flight when access is revoked. Resolve it
// with its original items without entering an object script or forwarding it.
std::optional<std::expected<Json, String>> denied_message(WorldServer const& world,
                                                          Entity const& target,
                                                          String const& message,
                                                          JsonArray const& args) {
    bool const denied = target.is_master() && !world.can_interact_with(target);
    if (target.entity_type() == EntityType::Object && as_ref<ContainerObject>(target) &&
        (denied || !world.has_world_permission(WorldPermissionType::Containers))) {
        auto reply = ContainerObject::denied_message(message, args);
        if (!reply)
            return std::unexpected(String("Invalid container request"));
        if (*reply)
            return std::move(**reply);
    }
    if (denied)
        return std::unexpected(String("No interact permissions."));
    return {};
}

}  // namespace

std::expected<void, StarException> WorldServer::handle_incoming_packets(
    ConnectionId clientId, List<std::shared_ptr<Packet>> const& packets, PacketFailure& failure) {
    failure = PacketFailure::Unknown;
    auto fail = [&](PacketFailure kind, StarException error) -> std::expected<void, StarException> {
        failure = kind;
        return std::unexpected(std::move(error));
    };
    auto clientEntry = replication_.clients.get(clientId);
    if (!clientEntry)
        return std::unexpected(std::move(clientEntry.error()));
    std::shared_ptr<WorldReplication::ClientInfo> clientInfo = clientEntry->get();
    if (clientInfo->invalidPlayer)
        return fail(PacketFailure::Peer, WorldServerException("Player replica was retired"));
    auto& root = this->root();
    auto binding = services().content.pin();
    auto const& content = binding.snapshot();
    // Load only after the packet has passed its own admission checks.
    std::shared_ptr<EntityFactory const> entityFactory;
    std::shared_ptr<LiquidsDatabase const> liquids;
    std::shared_ptr<MaterialDatabase const> materials;
    std::shared_ptr<RadioMessageDatabase const> radioDatabase;
    auto acquire = [&content, &fail]<typename T>(
                       std::shared_ptr<T const>& owner) -> std::expected<void, StarException> {
        if (!owner) {
            auto loaded = content.get<T>();
            if (!loaded)
                return fail(PacketFailure::World, std::move(loaded.error()));
            owner = std::move(*loaded);
        }
        return {};
    };
    // read_net_state may already have written a prefix. Never serialize the
    // damaged baseline, even for a final delta or during connection teardown.
    auto discardState = [&](EntityHandle handle, Entity& entity, StarException error,
                            std::string_view stage) -> std::expected<void, StarException> {
        auto diagnostic = with_entity_context(std::move(error), entity, stage);
        bool const player = entity.entity_type() == EntityType::Player;
        auto& map = *worldState_.entities;
        if (!map.registry().contains(handle) || !entity.is_slave() || clientInfo->detached)
            return fail(PacketFailure::World, std::move(diagnostic));
        if (auto removed = discard_replica_(handle); !removed)
            return fail(PacketFailure::World,
                        std::move(removed.error()).with_related(diagnostic, "Rejected replica"));
        if (diagnostic.has_related_error())
            return fail(PacketFailure::World, std::move(diagnostic));
        if (player || !recoverable_replica_error(diagnostic))
            return fail(PacketFailure::Peer, std::move(diagnostic));
        auto logged =
            services()
                .logger
                .warn_exception(Star::format("WorldServer: discarded replica {} from client {}",
                                             handle.id, clientId),
                                diagnostic);
        if (!logged)
            return fail(PacketFailure::World,
                        std::move(logged.error()).with_related(diagnostic, "Rejected replica"));
        return {};
    };
    auto deniedPlacement = [this](EntityType type) {
        return (type == EntityType::Object || type == EntityType::Plant) &&
               !has_world_permission(WorldPermissionType::Build);
    };
    auto submitTileEdits = [&](TileModificationList const& edits, auto validId, auto apply,
                               bool logRejected) -> std::expected<void, StarException> {
        TileModificationList accepted, rejected;
        for (auto it = edits.begin(); it != edits.end(); ++it) {
            if (validId(it->second)) {
                if (!rejected.empty())
                    accepted.push_back(*it);
            } else {
                // Borrow the packet list unless we actually encounter an invalid ID.
                if (rejected.empty())
                    accepted.insert(accepted.end(), edits.begin(), it);
                rejected.push_back(*it);
                if (logRejected) {
                    if (auto logged = services().logger.warn("WorldServer: dropped tile mod with "
                                                             "invalid id from client {}",
                                                             clientId);
                        !logged)
                        return logged;
                }
            }
        }
        auto failures = apply(rejected.empty() ? edits : accepted);
        if (!failures)
            return std::unexpected(std::move(failures.error()));
        if (failures->empty())
            failures->swap(rejected);
        else
            failures->append_range(std::move(rejected));
        if (!failures->empty())
            clientInfo->outgoingPackets.push_back(
                std::make_shared<TileModificationFailurePacket>(std::move(*failures)));
        return {};
    };

    for (auto const& packet : packets) {
        if (clientInfo->detached)
            break;
        if (auto worldStartAcknowledge = as<WorldStartAcknowledgePacket>(packet)) {
            clientInfo->started = true;
            continue;
        } else if (!clientInfo->started) {
            // clients which have not sent a world start acknowledge are not sending packets intended for this world
            continue;
        } else if (auto heartbeat = as<StepUpdatePacket>(packet)) {
            clientInfo->interpolationTracker.receive_time_update(heartbeat->remoteTime);
            continue;
        } else if (auto wcsPacket = as<WorldClientStateUpdatePacket>(packet)) {
            if (auto updated =
                    replication_.update_interest(*clientInfo, wcsPacket->worldClientStateDelta,
                                                 *worldState_.entities, *worldState_.tiles,
                                                 failure);
                !updated)
                return updated;
            continue;
        }

        // Focus may change within the batch. Explicit speakers must belong to this
        // admission; projectile init resolves its own shooter, never the camera.
        auto entityInteract = as<EntityInteractPacket>(packet);
        auto entityCreate = as<EntityCreatePacket>(packet);
        auto spawn = as<SpawnEntityPacket>(packet);
        auto actor = entityInteract ? entityInteract->interactRequest.sourceId
                                    : clientInfo->clientState->player_id();
        if ((entityCreate && (entityCreate->entityType == EntityType::Projectile ||
                              entityCreate->entityType == EntityType::Player)) ||
            (spawn && spawn->entityType == EntityType::Projectile))
            actor = NULL_ENTITY_ID;
        OperationScope operation(*this, client_operation_(*clientInfo, actor));

        if (auto mtpacket = as<ModifyTileListPacket>(packet)) {
            if (auto loaded = acquire(liquids); !loaded)
                return loaded;
            if (auto loaded = acquire(materials); !loaded)
                return loaded;
            auto validId = [&](TileModification const& edit) {
                if (auto liquid = std::get_if<PlaceLiquid>(&edit))
                    return liquids->is_valid_liquid_id(liquid->liquid);
                if (auto material = std::get_if<PlaceMaterial>(&edit))
                    return materials->is_valid_material_id(material->material);
                if (auto mod = std::get_if<PlaceMod>(&edit))
                    return materials->is_valid_mod_id(mod->mod);
                return true;
            };
            if (auto applied = submitTileEdits(
                    mtpacket->modifications, validId,
                    [&](auto const& edits) {
                        return apply_tile_modifications(edits, mtpacket->allowEntityOverlap);
                    },
                    true);
                !applied)
                return applied;
        } else if (auto rtpacket = as<ReplaceTileListPacket>(packet)) {
            if (auto loaded = acquire(materials); !loaded)
                return loaded;
            auto validId = [&](TileModification const& edit) {
                auto material = std::get_if<PlaceMaterial>(&edit);
                return !material || materials->is_valid_material_id(material->material);
            };
            if (auto applied = submitTileEdits(
                    rtpacket->modifications, validId,
                    [&](auto const& edits) {
                        return replace_tiles(edits, rtpacket->tileDamage, rtpacket->applyDamage);
                    },
                    false);
                !applied)
                return applied;
        } else if (auto dtgpacket = as<DamageTileGroupPacket>(packet)) {
            auto applied =
                damage_tiles(dtgpacket->tilePositions, dtgpacket->layer, dtgpacket->sourcePosition,
                             dtgpacket->tileDamage, dtgpacket->sourceEntity);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        } else if (auto clpacket = as<CollectLiquidPacket>(packet)) {
            if (auto loaded = acquire(liquids); !loaded)
                return loaded;
            if (!liquids->is_valid_liquid_id(clpacket->liquidId)) {
                if (auto logged =
                        services().logger.warn("WorldServer: dropped CollectLiquid with invalid "
                                               "liquid id {} from client {}",
                                               clpacket->liquidId, clientId);
                    !logged)
                    return logged;
                continue;
            }
            auto collectedLiquid = collect_liquid(clpacket->tilePositions, clpacket->liquidId);
            if (!collectedLiquid)
                return std::unexpected(std::move(collectedLiquid.error()));
            if (auto item = std::move(*collectedLiquid))
                clientInfo->outgoingPackets.push_back(std::make_shared<GiveItemPacket>(item));
        } else if (spawn) {
            // A spawn carries no proof of item consumption. Never turn an
            // untrusted entity payload into a GiveItem response.
            if (deniedPlacement(spawn->entityType))
                continue;
            if (auto acquired = acquire(entityFactory); !acquired)
                return acquired;
            auto acceptEntity = [&, &world = *this]() -> std::expected<void, StarException> {
                auto const rules = clientInfo->clientState->net_compatibility_rules();
                EntityDiagnosticBinding binding{std::ref(world), NULL_ENTITY_ID,
                                                EntityMode::Master};
                auto loaded = entityFactory->net_load_entity(spawn->entityType, spawn->storeData,
                                                             rules, binding);
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                if (auto state = (*loaded)->read_net_state(spawn->firstNetState, 0.0f, rules);
                    !state)
                    return std::unexpected(with_entity_context(std::move(state.error()),
                                                               spawn->entityType, "firstNetState",
                                                               binding));
                return world.add_entity(*loaded);
            };
            if (auto accepted = acceptEntity(); !accepted) {
                if (accepted.error().has_related_error())
                    return fail(PacketFailure::World, std::move(accepted.error()));
                auto logged =
                    services()
                        .logger.warn_exception(Star::format("WorldServer: rejected SpawnEntity "
                                                            "from client {}",
                                                            clientId),
                                               ExceptionDiagnostic(accepted.error()));
                if (!logged)
                    return fail(PacketFailure::World, std::move(logged.error()));
            }
        } else if (auto requestDrop = as<RequestDropPacket>(packet)) {
            if (auto drop = worldState_.entities->get<ItemDrop>(requestDrop->dropEntityId);
                drop && drop->is_master()) {
                auto taken = drop->take_by(clientInfo->clientState->player_id());
                if (!taken)
                    return std::unexpected(std::move(taken.error()));
                if (*taken)
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<GiveItemPacket>((*taken)->descriptor()));
            }
        } else if (auto hit = as<HitRequestPacket>(packet)) {
            if (!has_world_permission(WorldPermissionType::Build) &&
                (get<TileEntity>(hit->remoteHitRequest.targetEntityId) ||
                 get<TileEntity>(hit->remoteHitRequest.causingEntityId)))
                continue;
            auto owner = hit->remoteHitRequest.destination_connection();
            if (!owner)
                return std::unexpected(
                    WorldServerException("Hit request has no owning connection"));
            if (*owner == SERVER_CONNECTION_ID) {
                if (auto submitted = damageManager_->push_remote_hit_request(hit->remoteHitRequest);
                    !submitted)
                    return submitted;
            } else {
                auto destination = replication_.clients.get(*owner);
                if (!destination)
                    return std::unexpected(std::move(destination.error()));
                destination->get()->outgoingPackets.push_back(
                    std::make_shared<HitRequestPacket>(hit->remoteHitRequest));
            }
        } else if (auto damage = as<DamageRequestPacket>(packet)) {
            if (!has_world_permission(WorldPermissionType::Build) &&
                get<TileEntity>(damage->remoteDamageRequest.targetEntityId))
                continue;
            auto owner = damage->remoteDamageRequest.destination_connection();
            if (!owner)
                return std::unexpected(
                    WorldServerException("Damage request has no owning connection"));
            if (*owner == SERVER_CONNECTION_ID) {
                if (auto submitted =
                        damageManager_->push_remote_damage_request(damage->remoteDamageRequest);
                    !submitted)
                    return submitted;
            } else {
                auto destination = replication_.clients.get(*owner);
                if (!destination)
                    return std::unexpected(std::move(destination.error()));
                destination->get()->outgoingPackets.push_back(
                    std::make_shared<DamageRequestPacket>(damage->remoteDamageRequest));
            }
        } else if (auto damage = as<DamageNotificationPacket>(packet)) {
            if (auto submitted = damageManager_->push_remote_damage_notification(
                    damage->remoteDamageNotification);
                !submitted)
                return submitted;
            for (auto const& pair : replication_.clients) {
                if (pair.first != clientId &&
                    pair.second->needs_damage_notification(damage->remoteDamageNotification))
                    pair.second->outgoingPackets.push_back(
                        std::make_shared<DamageNotificationPacket>(
                            damage->remoteDamageNotification));
            }
        } else if (entityInteract) {
            auto targetOwner = connection_for_entity(entityInteract->interactRequest.targetId);
            if (!targetOwner)
                return std::unexpected(
                    WorldServerException("Interaction target has no owning connection"));
            if (*targetOwner == SERVER_CONNECTION_ID) {
                auto interaction = interact(entityInteract->interactRequest);
                if (!interaction)
                    return std::unexpected(std::move(interaction.error()));
                auto reply = std::move(*interaction).result();
                if (!reply)
                    return std::unexpected(std::move(reply.error()));
                auto interactResult = std::move(*reply);
                auto action = take_optional(interactResult);
                if (!action)
                    return std::unexpected(std::move(action.error()));
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<EntityInteractResultPacket>(std::move(*action),
                                                                 entityInteract->requestId,
                                                                 entityInteract->interactRequest
                                                                     .sourceId));
            } else {
                if (!has_world_permission(WorldPermissionType::Containers) &&
                    get<ContainerObject>(entityInteract->interactRequest.targetId)) {
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<EntityInteractResultPacket>(InteractAction{},
                                                                     entityInteract->requestId,
                                                                     entityInteract->interactRequest
                                                                         .sourceId));
                    continue;
                }
                auto targetClient = replication_.clients.get(*targetOwner);
                if (!targetClient)
                    return std::unexpected(std::move(targetClient.error()));
                auto const& forwardClientInfo = targetClient->get();
                forwardClientInfo->outgoingPackets.push_back(entityInteract);
            }
        } else if (auto interactResult = as<EntityInteractResultPacket>(packet)) {
            auto sourceOwner = connection_for_entity(interactResult->sourceEntityId);
            if (!sourceOwner)
                return std::unexpected(
                    WorldServerException("Interaction source has no owning connection"));
            auto sourceClient = replication_.clients.get(*sourceOwner);
            if (!sourceClient)
                return std::unexpected(std::move(sourceClient.error()));
            auto const& forwardClientInfo = sourceClient->get();
            forwardClientInfo->outgoingPackets.push_back(interactResult);
        } else if (entityCreate) {
            if (deniedPlacement(entityCreate->entityType))
                continue;
            EntityDiagnosticBinding origin{std::ref(*this), entityCreate->entityId,
                                           EntityMode::Slave};
            auto legalEntityId = entity_id_in_space(entityCreate->entityId, clientInfo->clientId);
            if (!legalEntityId)
                return fail(PacketFailure::World,
                            with_entity_context(std::move(legalEntityId.error()),
                                                entityCreate->entityType, "create", origin));
            if (!*legalEntityId) {
                return fail(PacketFailure::Peer,
                            with_entity_context(WorldServerException::
                                                    format("WorldServer received entity create "
                                                           "packet with "
                                                           "illegal entity id {}.",
                                                           entityCreate->entityId),
                                                entityCreate->entityType, "create", origin));
            } else {
                // Check the original uncompressed fields before loading the
                // replica or displacing an existing entity with the same ID.
                if (!clientInfo->local &&
                    !PreparedPacketBatch::fits_entity_create(entityCreate->storeData.size(),
                                                             entityCreate->firstNetState.size()))
                    return fail(PacketFailure::Peer,
                                WorldServerException::
                                    format("EntityCreate {} from client {} exceeds the packet "
                                           "limit (store {}, state {})",
                                           entityCreate->entityId, clientId,
                                           entityCreate->storeData.size(),
                                           entityCreate->firstNetState.size()));
                if (!clientInfo->local && entityCreate->entityType == EntityType::Player) {
                    bool denied = false;
                    for (auto const& entry : scripts_.contexts) {
                        auto decision = recover_lua_script_error(
                            entry.second->invoke<Json>("allowPlayerSync", clientId,
                                                       entityCreate->entityId,
                                                       entityCreate->storeData.size(),
                                                       entityCreate->firstNetState.size()));
                        if (!decision)
                            return fail(PacketFailure::World, std::move(decision.error()));
                        if (clientInfo->detached)
                            return {};
                        if (*decision && **decision == Json(false)) {
                            denied = true;
                            break;
                        }
                    }
                    if (denied)
                        continue;
                }
                if (auto acquired = acquire(entityFactory); !acquired)
                    return acquired;
                auto previous = worldState_.entities->entity(entityCreate->entityId);
                if (previous && deniedPlacement(previous->entity_type()))
                    continue;
                auto acceptEntity = [&, &world = *this]() -> std::expected<void, StarException> {
                    auto netRules = clientInfo->clientState->net_compatibility_rules();
                    auto loaded =
                        entityFactory->net_load_entity(entityCreate->entityType,
                                                       entityCreate->storeData, netRules, origin);
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    auto entity = std::move(*loaded);
                    if (auto result =
                            read_replica_baseline(*entity, entityCreate->firstNetState, netRules);
                        !result)
                        return std::unexpected(with_entity_context(std::move(result.error()),
                                                                   entityCreate->entityType,
                                                                   "firstNetState", origin));

                    // Decode before displacing the old registration. A failed
                    // replacement must never route new deltas to the old slave.
                    if (previous) {
                        if (!previous->is_slave())
                            return fail(PacketFailure::Peer,
                                        WorldServerException("Cannot replace a master entity"));
                        auto logged =
                            world.services()
                                .logger
                                .warn("WorldServer: replacing duplicate entity {} from client {}",
                                      entityCreate->entityId, clientId);
                        if (!logged)
                            return fail(PacketFailure::World, std::move(logged.error()));
                        if (auto removed = world.remove_entity(entityCreate->entityId, false);
                            !removed)
                            return fail(PacketFailure::World, std::move(removed.error()));
                        if (clientInfo->detached)
                            return {};
                    }
                    bool published = false;
                    auto reject = [&](StarException error) -> std::expected<void, StarException> {
                        error = with_entity_context(std::move(error), *entity, "register");
                        if (published)
                            world.worldState_.entities->remove_entity(entity->entity_id());
                        if (auto result = uninit_entity_with_context(*entity); !result)
                            error = std::move(error)
                                        .with_related(result.error(),
                                                      "Error uninitializing rejected slave entity");
                        return std::unexpected(std::move(error));
                    };
                    if (auto result =
                            init_entity_with_context(*entity, world, entityCreate->entityId,
                                                     EntityMode::Slave);
                        !result)
                        return reject(std::move(result.error()));
                    if (auto result = world.worldState_.entities->add_entity(entity); !result)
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
                    if (accepted.error().has_related_error())
                        return fail(PacketFailure::World, std::move(accepted.error()));
                    if (failure != PacketFailure::Unknown)
                        return accepted;
                    if (previous || entityCreate->entityType == EntityType::Player ||
                        !PerfectEnumMap<ENTITY_TYPE_NAMES>::find_name(entityCreate->entityType))
                        return fail(PacketFailure::Peer, std::move(accepted.error()));
                    auto logged =
                        services().logger.warn_exception(Star::format("WorldServer: rejected "
                                                                      "EntityCreate from client {}",
                                                                      clientId),
                                                         accepted.error());
                    if (!logged)
                        return fail(PacketFailure::World, std::move(logged.error()));
                }
            }
        } else if (auto entityUpdateSet = as<EntityUpdateSetPacket>(packet)) {
            auto const interpolationLeadTime =
                clientInfo->interpolationTracker.interpolation_lead_time();
            auto const rules = clientInfo->clientState->net_compatibility_rules();
            auto const& deltas = entityUpdateSet->deltas;
            bool const canBuild = has_world_permission(WorldPermissionType::Build);
            ByteArray const emptyDelta;
            if (auto applied = worldState_.entities->for_each_live(
                    [&](EntityHandle handle,
                        auto const& entity) -> std::expected<void, StarException> {
                        if (clientInfo->detached || connection_for_entity(handle.id) != clientId ||
                            !entity->is_slave() || (!canBuild && as_ref<TileEntity>(*entity)))
                            return {};
                        auto const delta = deltas.find_ref(handle.id);
                        auto state = entity->read_net_state(delta ? delta->get() : emptyDelta,
                                                            interpolationLeadTime, rules);
                        if (!state)
                            return discardState(handle, *entity, std::move(state.error()),
                                                "readNetState");
                        return {};
                    });
                !applied)
                return applied;
            clientInfo->pendingForward = true;
        } else if (auto entityDestroy = as<EntityDestroyPacket>(packet)) {
            if (auto entity = worldState_.entities->entity(entityDestroy->entityId)) {
                // Only the replication owner may publish a final state. Check
                // before reading it: read_net_state itself can mutate the entity.
                if (connection_for_entity(entityDestroy->entityId) != clientId ||
                    !entity->is_slave() || deniedPlacement(entity->entity_type()))
                    continue;
                auto handle = worldState_.entities->handle(entityDestroy->entityId);
                auto finalState =
                    entity
                        ->read_net_state(entityDestroy->finalNetState,
                                         clientInfo->interpolationTracker.interpolation_lead_time(),
                                         clientInfo->clientState->net_compatibility_rules());
                if (!finalState) {
                    if (auto dropped = discardState(handle, *entity, std::move(finalState.error()),
                                                    "finalNetState");
                        !dropped)
                        return dropped;
                    continue;
                }
                // Before destroying the entity, we should make sure that the entity is
                // using the absolute latest data, so we disable interpolation.
                if (auto disabled = entity->disable_interpolation(); !disabled) {
                    if (auto dropped = discardState(handle, *entity, std::move(disabled.error()),
                                                    "disableInterpolation");
                        !dropped)
                        return dropped;
                    continue;
                }
                if (auto removed = commit_removal_(handle, entityDestroy->death); !removed)
                    return removed;
            }
        } else if (auto disconnectWires = as<DisconnectAllWiresPacket>(packet)) {
            if (!has_world_permission(WorldPermissionType::Build))
                continue;
            auto wireEntities = at_tile<WireEntity>(disconnectWires->entityPosition);
            if (!wireEntities)
                return std::unexpected(std::move(wireEntities.error()));
            for (auto const& wireEntity : std::move(*wireEntities)) {
                auto connections = wireEntity->connections_for_node(disconnectWires->wireNode);
                if (!connections)
                    return std::unexpected(std::move(connections.error()));
                for (auto connection : std::move(*connections)) {
                    if (auto removed = wireEntity->remove_node_connection(disconnectWires->wireNode,
                                                                          connection);
                        !removed)
                        return removed;
                    auto neighbors = at_tile<WireEntity>(connection.entityLocation);
                    if (!neighbors)
                        return std::unexpected(std::move(neighbors.error()));
                    for (auto const& connectedEntity : std::move(*neighbors)) {
                        if (auto removed = connectedEntity->remove_node_connection(
                                {.direction =
                                     other_wire_direction(disconnectWires->wireNode.direction),
                                 .nodeIndex = connection.nodeIndex},
                                WireConnection{.entityLocation = disconnectWires->entityPosition,
                                               .nodeIndex = disconnectWires->wireNode.nodeIndex});
                            !removed)
                            return removed;
                    }
                }
            }
        } else if (auto connectWire = as<ConnectWirePacket>(packet)) {
            auto const& output = connectWire->outputConnection;
            auto const& input = connectWire->inputConnection;
            if (auto connected = wire(output.entityLocation, output.nodeIndex, input.entityLocation,
                                      input.nodeIndex);
                !connected)
                return connected;
        } else if (auto findUniqueEntity = as<FindUniqueEntityPacket>(packet)) {
            auto location =
                persistence_.storage->find_unique_entity(findUniqueEntity->uniqueEntityId);
            if (!location)
                return std::unexpected(std::move(location.error()));
            clientInfo->outgoingPackets.push_back(
                std::make_shared<FindUniqueEntityResponsePacket>(findUniqueEntity->uniqueEntityId,
                                                                 *location));
        } else if (auto entityMessagePacket = as<EntityMessagePacket>(packet)) {
            auto rejectMessage = [&](String const& reason) -> std::expected<void, StarException> {
                auto logged =
                    services()
                        .logger.warn("WorldServer: rejecting EntityMessage '{}' from client {}: {}",
                                     entityMessagePacket->message, clientId, reason);
                if (!logged)
                    return fail(PacketFailure::World, std::move(logged.error()));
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
                    return fail(PacketFailure::World, std::move(checked.error()));
                if (*checked) {
                    if (auto rejected = rejectMessage(**checked); !rejected)
                        return rejected;
                    continue;
                }
            } else if (entityMessagePacket->message == "warp" &&
                       !entityMessagePacket->args.empty()) {
                Json const& warpArg = entityMessagePacket->args[0];
                bool valid = false;
                if (warpArg.is_type(Json::Type::String)) {
                    auto warpString = warpArg.as<String>();
                    if (!warpString)
                        return std::unexpected(std::move(warpString.error()));
                    auto warpAction = parse_warp_action(*warpString);
                    if (warpAction)
                        valid = true;
                    else {
                        if (auto result =
                                rejectMessage(Star::format("invalid warp action '{}': {}",
                                                           *warpString, warpAction.error().what()));
                            !result)
                            return result;
                    }
                } else {
                    if (auto result =
                            rejectMessage(Star::format("non-string warp argument of type {}",
                                                       static_cast<int>(warpArg.type())));
                        !result)
                        return result;
                }
                if (!valid)
                    messageRejected = true;
            } else if (entityMessagePacket->message == "queueRadioMessage" &&
                       !entityMessagePacket->args.empty()) {
                if (auto loaded = acquire(radioDatabase); !loaded)
                    return loaded;
                auto validated =
                    radioDatabase->validate_radio_message(entityMessagePacket->args[0]);
                if (!validated) {
                    if (auto rejected = rejectMessage(
                            Star::format("invalid radio message: {}", validated.error().what()));
                        !rejected)
                        return rejected;
                    continue;
                }
            }

            if (messageRejected)
                continue;

            std::shared_ptr<Entity> entity;
            if (std::holds_alternative<EntityId>(entityMessagePacket->entityId))
                entity =
                    worldState_.entities->entity(std::get<EntityId>(entityMessagePacket->entityId));
            else {
                auto loaded = load_unique_entity(std::get<String>(entityMessagePacket->entityId));
                if (!loaded)
                    return fail(PacketFailure::World, std::move(loaded.error()));
                entity = worldState_.entities->entity(*loaded);
            }

            if (!entity) {
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::unexpected(
                                                                      String("Unknown entity")),
                                                                  entityMessagePacket->uuid));
            } else if (auto denied = denied_message(*this, *entity, entityMessagePacket->message,
                                                    entityMessagePacket->args)) {
                clientInfo->outgoingPackets.push_back(
                    std::make_shared<EntityMessageResponsePacket>(std::move(*denied),
                                                                  entityMessagePacket->uuid));
            } else if (entity->is_master()) {
                auto received = entity->dispatch_message(clientId, entityMessagePacket->message,
                                                         entityMessagePacket->args);
                if (!received) {
                    if (auto recovered = recover_entity_message_error(services().logger,
                                                                      std::move(received.error()));
                        !recovered) {
                        if (recovered.error().has_related_error())
                            failure = PacketFailure::World;
                        return recovered;
                    }
                }

                // A handler can reenter the world and replace this client's session.
                if (clientInfo->detached)
                    return {};

                if (received && *received) {
                    auto& response = **received;
                    if (std::holds_alternative<Json>(response)) {
                        clientInfo->outgoingPackets.push_back(
                            std::make_shared<EntityMessageResponsePacket>(std::get<Json>(
                                                                              std::move(response)),
                                                                          entityMessagePacket
                                                                              ->uuid));
                    } else {
                        replication_.promises.insert_or_assign({clientId,
                                                                entityMessagePacket->uuid},
                                                               std::get<RpcPromise<Json>>(
                                                                   std::move(response)));
                    }
                } else {
                    std::string_view reason =
                        received ? "Message not handled by entity" : ENTITY_MESSAGE_FAILURE;
                    clientInfo->outgoingPackets.push_back(
                        std::make_shared<EntityMessageResponsePacket>(std::unexpected(
                                                                          String(reason)),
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
                } else if (auto destination = replication_.clients.value(*owner)) {
                    // Client-generated UUIDs are scoped to the requester; the owner sees a world-unique route.
                    entityMessagePacket->uuid =
                        replication_
                            .register_reply(services().random,
                                            {*owner,
                                             WorldReplication::ClientEntityReply{clientId,
                                                                                 entityMessagePacket
                                                                                     ->uuid}});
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
            auto route = replication_.replies.find(responsePacket->uuid);
            if (route == replication_.replies.end()) {
                auto logged =
                    services()
                        .logger.warn("EntityMessageResponse received for unknown context [{}]!",
                                     responsePacket->uuid.hex());
                if (!logged)
                    return fail(PacketFailure::World, std::move(logged.error()));
                continue;
            }
            if (route->second.expectedSender != clientId) {
                auto logged =
                    services().logger.warn("EntityMessageResponse received from unexpected "
                                           "connection {} for context [{}]!",
                                           clientId, responsePacket->uuid.hex());
                if (!logged)
                    return fail(PacketFailure::World, std::move(logged.error()));
                continue;
            }

            auto destination = std::move(route->second.destination);
            replication_.replies.erase(route);
            if (std::holds_alternative<WorldReplication::ClientEntityReply>(destination)) {
                auto const& target = std::get<WorldReplication::ClientEntityReply>(destination);
                if (auto requester = replication_.clients.value(target.requester)) {
                    responsePacket->uuid = target.requestUuid;
                    requester->outgoingPackets.push_back(std::move(responsePacket));
                }
            } else {
                auto& keeper = std::get<RpcPromiseKeeper<Json>>(destination);
                auto settled = responsePacket->response
                                   ? keeper.fulfill(*responsePacket->response)
                                   : keeper.fail(responsePacket->response.error());
                if (!settled)
                    return fail(PacketFailure::World, std::move(settled.error()));
            }
        } else if (auto pingPacket = as<PingPacket>(packet)) {
            clientInfo->outgoingPackets.push_back(std::make_shared<PongPacket>(pingPacket->time));
        } else if (auto updateWorldProperties = as<UpdateWorldPropertiesPacket>(packet)) {
            if (!has_world_permission(WorldPermissionType::Build))
                continue;
            // Kae: Properties set to null (nil from Lua) should be erased instead of lingering around
            for (auto&& pair : updateWorldProperties->updatedProperties) {
                if (pair.second.is_null())
                    metadata_.worldProperties.erase(pair.first);
                else {
                    metadata_.worldProperties[pair.first] = pair.second;
                }
            }
            for (auto const& pair : replication_.clients)
                pair.second->outgoingPackets.push_back(
                    std::make_shared<UpdateWorldPropertiesPacket>(
                        updateWorldProperties->updatedProperties));
        } else if (auto updateWorldTemplate = as<UpdateWorldTemplatePacket>(packet)) {
            if (!clientInfo->admin || !has_world_permission(WorldPermissionType::Build))
                continue;

            auto templateUpdate =
                WorldTemplate::create(this->root(), updateWorldTemplate->templateData);
            if (!templateUpdate)
                return std::unexpected(std::move(templateUpdate.error()));
            auto newWorldTemplate = std::move(*templateUpdate);
            if (auto configured = set_template(newWorldTemplate); !configured)
                return configured;
            // setTemplate re-adds all clients currently, update clientInfo
            auto clientEntryResult = replication_.clients.get(clientId);
            if (!clientEntryResult)
                return std::unexpected(std::move(clientEntryResult.error()));
            clientInfo = clientEntryResult->get();
        } else {
            auto typeName = packet_type_name(packet->type());
            if (!typeName)
                return std::unexpected(std::move(typeName.error()));
            if (auto logged =
                    services()
                        .logger.warn("UniverseServer: Dropping unexpected {} packet from client",
                                     *typeName);
                !logged)
                return logged;
        }
    }
    return {};
}

std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldServer::get_outgoing_packets(ConnectionId clientId) {
    return replication_.take_packets(*this, clientId);
}

bool WorldServer::send_packet(ConnectionId clientId, std::shared_ptr<Packet> const& packet) {
    if (auto clientInfo = replication_.clients.find_ref(clientId)) {
        clientInfo->get()->outgoingPackets.push_back(packet);
        return true;
    }
    return false;
}

MessageResponseResult WorldServer::receive_message(ConnectionId fromConnection,
                                                   String const& message, JsonArray const& args) {
    // Synchronous forwarding keeps the original actor, even after a disconnect.
    auto origin = operation_origin();
    if (fromConnection != SERVER_CONNECTION_ID && origin.connection() == SERVER_CONNECTION_ID) {
        auto client = replication_.clients.find(fromConnection);
        origin = client == replication_.clients.end()
                     ? OperationOrigin::client(fromConnection)
                     : client_operation_(*client->second, client->second->clientState->player_id());
    }
    OperationScope operation(*this, std::move(origin));
    auto binding = services().content.pin();
    for (auto const& entry : scripts_.contexts) {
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
    auto fidelityTable = serverConfig_.get("fidelitySettings");
    if (!fidelityTable)
        return std::unexpected(std::move(fidelityTable.error()));
    auto fidelityName = enum_name<WORLD_SERVER_FIDELITY_NAMES>(fidelity_);
    if (!fidelityName)
        return std::unexpected(std::move(fidelityName.error()));
    auto settings = std::move(*fidelityTable).get(*fidelityName);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    std::optional<std::reference_wrapper<JsonObject const>> identity;
    if (settings->type() == Json::Type::Object) {
        auto object = settings->object_ptr();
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
    fidelityConfig_ = std::move(*settings);
    return {};
}

bool WorldServer::should_expire() {
    if (!replication_.clients.empty()) {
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
    return worldState_.entities->entity_ids();
}

void WorldServer::set_liquid_rates_() {
    for (auto const& settings : physicsLiquids_->all_liquid_settings())
        liquidEngine_->set_liquid_tick_delta(settings.id, settings.tickDelta);
}

std::expected<void, StarException> WorldServer::refresh_physics_() {
    if (physicsMaterials_ && physicsPublication_ == services().content.publication())
        return {};
    auto resources = services().content.snapshot<LiquidsDatabase, MaterialDatabase>();
    if (!resources)
        return std::unexpected(std::move(resources.error()));
    physicsLiquids_ = resources->get<LiquidsDatabase>().owner();
    physicsMaterials_ = resources->get<MaterialDatabase>().owner();
    physicsPublication_ = resources->generation().publication;
    if (liquidEngine_) {
        liquidEngine_->reset_parameters(physicsLiquids_->liquid_engine_parameters());
        set_liquid_rates_();
    }
    return {};
}

std::expected<void, StarException> WorldServer::update(float dt) {
    static bool const timings = std::getenv("ASTERBOUND_WORLD_TIMINGS") != nullptr;
    auto const started = performance::Clock::now();
    auto const interval = std::chrono::duration<double>(services().timing.server_time_step());
    auto binding = services().content.pin();
    if (auto refreshed = refresh_physics_(); !refreshed)
        return refreshed;
    auto triggeredActions = simulation_.begin_tick(worldState_, dt, [&](double now) {
        for (auto const& [id, client] : replication_.clients)
            client->interpolationTracker.update(now);
    });
    TickContext tick(worldState_.current_step(), binding.snapshot().publication(), dt);
    auto& toRemove = tick.scratch.removals;
    using P = TickPhase;
    static constexpr auto GRAPH =
        world_graph({P::Timers, P::Entities, P::Scripts, P::Damage, P::Environment, P::Blocks,
                     P::Storage, P::Removal, P::Replies, P::Replication, P::Finish});
    auto updated =
        executor_.execute(GRAPH, tick, [&](P phase) -> std::expected<void, StarException> {
            switch (phase) {
                case P::Timers:
                    {
                        for (auto const& action : triggeredActions) {
                            if (!action)
                                return std::unexpected(
                                    WorldServerException("Empty world timer action"));
                            if (auto result = action(*this); !result)
                                return result;
                        }

                        return {};
                    }
                case P::Entities:
                    {
                        return update_entities_(dt, toRemove);
                    }
                case P::Scripts:
                    {
                        return scripts_.update(dt);
                    }
                case P::Damage:
                    {
                        return update_damage_and_wiring_(dt);
                    }
                case P::Environment:
                    {
                        return update_environment_(dt);
                    }
                case P::Blocks:
                    {
                        return update_blocks_(binding.snapshot(), dt);
                    }
                case P::Storage:
                    {
                        return persistence_.update(*this, started, interval);
                    }
                case P::Removal:
                    {
                        // Decisions precede damage. Keep the original traversal order
                        // and registrations through storage, including native expiries.
                        for (auto handle : toRemove)
                            if (auto removed = commit_removal_(handle, true); !removed)
                                return removed;
                        return {};
                    }
                case P::Replies:
                    {
                        if (auto drained = replication_.drain_replies(services().logger); !drained)
                            return drained;
                        if (persistence_.closing())
                            tick.interrupt();
                        return {};
                    }
                case P::Replication:
                    {
                        return replication_.flush(*this, binding.snapshot(), dt);
                    }
                case P::Finish:
                    {
                        expiryTimer_.tick(dt);

                        services()
                            .logMap.set(Star::format("server_{}_entities", worldId_),
                                        Star::format("{} in {} sectors",
                                                     worldState_.entities->size(),
                                                     worldState_.tiles->loaded_sector_count()));
                        services().logMap.set(Star::format("server_{}_time", worldId_),
                                              Star::format("age = {:4.2f}, day = {:4.2f}/{:4.2f}s",
                                                           epoch_time(), time_of_day(),
                                                           day_length()));
                        services().logMap.set(Star::format("server_{}_active_liquid", worldId_),
                                              liquidEngine_->active_cells());
                        services().logMap.set(Star::format("server_{}_lua_mem", worldId_),
                                              scripts_.lua->lua_memory_usage());
                        return {};
                    }
                default:
                    std::unreachable();
            }
        });
    if (updated && (timings || persistence_.adaptive_generation())) {
        auto elapsed = performance::Clock::now() - started;
        persistence_.observe_tick(elapsed, interval);
        if (timings)
            std::fprintf(stderr, "world_tick,%llu,%.3f,%zu\n",
                         static_cast<unsigned long long>(tick.trace.step),
                         std::chrono::duration<double, std::micro>(elapsed).count(),
                         worldState_.entities->size());
    }
    return updated;
}

std::expected<void, StarException>
WorldServer::update_entities_(float dt, std::pmr::vector<EntityHandle>& toRemove) {
    if (navigation_ && navigation_->pending()) {
        SmallList<RectF, 16> windows;
        for (auto const& client : replication_.clients)
            for (auto const& region :
                 client.second->clientState->monitoring_regions(*worldState_.entities))
                windows.emplace_back(region);
        navigation_->advance(motionBatches_, windows);
    }
    SmallList<Spawner::Window, 4> spawnWindows;
    for (auto const& [id, client] : replication_.clients) {
        auto const& state = *client->clientState;
        Vec2F velocity{};
        if (persistence_.adaptive_generation())
            if (auto player = get<Player>(state.player_id()))
                velocity = player->velocity();
        spawnWindows.emplace_back(RectF(state.window()), velocity);
    }
    if (auto updated = spawner_->update(dt, std::span<Spawner::Window const>(spawnWindows));
        !updated)
        return updated;

    bool const doBreakChecks =
        tileEntityBreakCheckTimer_.wrap_tick(dt) && std::exchange(needsGlobalBreakCheck_, false);

    // Only the read-only planning pass shares samples. Live controller reads
    // must observe any world mutation by the preceding entity.
    struct PointSample {
        std::optional<MotionStorage::Sample> value;
        Vec2I gravityTile;
        Vec2I liquidTile;
    } point;
    return worldState_.entities->update_by_type(
        [&, &world = *this](EntityHandle handle, std::shared_ptr<Entity> const& entity)
            -> std::expected<void, StarException> {
            auto& registry = world.worldState_.entities->registry();
            // Copy the owner binding, never a dense row across Lua or felling.
            using Activity = TileEntity::Activity;
            auto row = registry.get<Activity>(handle);
            auto const native = row ? row->get().native : Activity::Native{};
            auto tick = [&]() -> std::expected<void, StarException> {
                if (auto object = std::get_if<std::reference_wrapper<Object>>(&native)) {
                    if (performance::ENABLED)
                        ++performance::gEntityWork.objects;
                    return object->get().tick_master_(dt, true);
                }
                if (auto plant = std::get_if<std::reference_wrapper<Plant>>(&native)) {
                    if (performance::ENABLED)
                        ++performance::gEntityWork.plants;
                    return plant->get().tick_master_(dt);
                }
                return ActorSystem::update_registered(registry, handle, *entity, dt,
                                                      world.worldState_.current_step());
            };
            if (auto result = tick(); !result) {
                // Interpolated fields and periodic actions may first decode on
                // the next tick. Only remote content faults have this boundary.
                if (!registry.contains(handle) || !entity->is_slave() ||
                    !recoverable_content_error<MapException, PlayerException>(result.error()))
                    return result;
                auto owner = connection_for_entity(handle.id);
                if (!owner || *owner == SERVER_CONNECTION_ID)
                    return result;
                auto session = world.replication_.clients.value(*owner);
                if (!session)
                    return result;
                auto diagnostic = with_entity_context(std::move(result.error()), *entity, "update");
                if (entity->entity_type() == EntityType::Player)
                    session->invalidPlayer = true;
                if (auto removed = world.discard_replica_(handle); !removed)
                    return std::unexpected(std::move(removed.error())
                                               .with_related(diagnostic, "Failed replica update"));
                return world.services()
                    .logger.warn_exception(Star::format("WorldServer: retiring failed replica from "
                                                        "client {}",
                                                        *owner),
                                           diagnostic);
            }
            if (!registry.contains(handle))
                return {};

            if (row) {
                auto activity = registry.get<Activity>(handle);
                if (!activity)
                    return {};
                auto& tile = activity->get().owner.get();
                // Only do break checks on objects if all sectors the object touches
                // *and surrounding sectors* are active.  Objects that this object
                // rests on can be up to an entire sector large in any direction.
                if (doBreakChecks) {
                    auto active = world.region_active(
                        RectI::integral(tile.meta_bound_box().translated(tile.position()))
                            .padded(WORLD_SECTOR_SIZE));
                    if (!active)
                        return std::unexpected(std::move(active.error()));
                    if (*active) {
                        if (auto broken = tile.check_broken(); !broken)
                            return std::unexpected(std::move(broken.error()));
                    }
                    // Break checks can spawn drops and repack the dense pool.
                    activity = registry.get<TileEntity::Activity>(handle);
                    if (!activity)
                        return {};
                }
                if (activity->get().pending()) {
                    if (auto result = world.update_tile_entity_tiles(tile); !result)
                        return result;
                    if (!registry.contains(handle))
                        return {};
                }
            }

            // Check after break and footprint publication, not at tick entry.
            auto destroy = [&]() -> std::expected<bool, StarException> {
                if (auto object = std::get_if<std::reference_wrapper<Object>>(&native))
                    return object->get().Object::should_destroy();
                if (auto plant = std::get_if<std::reference_wrapper<Plant>>(&native))
                    return plant->get().Plant::should_destroy();
                return entity->should_destroy();
            };
            auto destroyed = destroy();
            if (!destroyed)
                return std::unexpected(
                    with_entity_context(std::move(destroyed.error()), *entity, "shouldDestroy"));
            if (*destroyed && entity->entity_mode() == EntityMode::Master)
                toRemove.push_back(handle);
            return {};
        },
        EntityMap::MotionUpdate{dt, motionBatches_, worldState_.geometry(),
                                [this, &point](Vec2F pos, RectF bounds)
                                    -> std::optional<MotionStorage::Sample> {
                                    auto& [lastSample, gravityTile, liquidTile] = point;
                                    // Read only resident tiles. Never activate sectors, run scripts
                                    // or publish an error before the entity's original turn.
                                    auto rounded = Vec2I::round(pos);
                                    if (bounds.is_empty()) {
                                        auto tile = Vec2I::floor(pos);
                                        if (lastSample && rounded == gravityTile &&
                                            tile == liquidTile)
                                            return lastSample;
                                        lastSample.reset();
                                        gravityTile = rounded;
                                        liquidTile = tile;
                                    }
                                    auto gravity =
                                        gravity_from_tile_(worldState_.tiles->tile(rounded));
                                    if (!gravity)
                                        return {};
                                    auto liquid =
                                        bounds.is_empty()
                                            ? std::expected<LiquidLevel, StarException>(
                                                  liquid_level(liquidTile))
                                            : world_impl::liquid_level(*worldState_.tiles, bounds);
                                    if (!liquid)
                                        return {};
                                    MotionStorage::Sample value{*gravity, std::clamp(liquid->level,
                                                                                     0.f, 1.f)};
                                    if (bounds.is_empty())
                                        lastSample = value;
                                    return value;
                                },
                                std::ref(toRemove)});
}

std::expected<void, StarException> WorldServer::update_damage_and_wiring_(float dt) {
    if (auto updated = damageManager_->update(dt); !updated)
        return updated;
    if (auto queued = replication_.queue_damage(*damageManager_); !queued)
        return queued;
    auto wiring = should_run_this_step_(UpdateTiming::Wiring);
    if (!wiring)
        return std::unexpected(std::move(wiring.error()));
    if (*wiring)
        return wireProcessor_.process(*persistence_.storage);
    return {};
}

std::expected<void, StarException> WorldServer::update_environment_(float dt) {
    if (auto updated = worldState_.sky->update(dt); !updated)
        return updated;

    // On a cache miss, preserve the pre-weather region collection and defer
    // fallible timing configuration to its original position after weather.
    auto const& liquidTiming = updateTimings_[static_cast<std::size_t>(UpdateTiming::Liquid)];
    bool const liquidTimingCached = liquidTiming.has_value();
    bool runLiquid = !liquidTimingCached || timing_matches_step_(*liquidTiming);

    StringMap<List<RectI>> weatherClientWindows;
    List<RectI> clientMonitoringRegions;
    for (auto const& pair : replication_.clients) {
        auto window = pair.second->clientState->window();
        if (!window.is_empty()) {
            auto weatherLayer = worldState_.worldTemplate->weather_layer_at(
                Vec2I::floor(pair.second->clientState->window_center()));
            if (!weatherLayer)
                return std::unexpected(std::move(weatherLayer.error()));
            if (auto layer = *weatherLayer) {
                if (layer->get().domain) {
                    auto clippedWindow =
                        RectI(window.x_min(), std::max(window.y_min(), layer->get().minHeight),
                              window.x_max(), std::min(window.y_max(), layer->get().maxHeight));
                    if (!clippedWindow.is_empty())
                        weatherClientWindows[*layer->get().domain].push_back(clippedWindow);
                }
            }
        }
        if (!runLiquid)
            continue;
        for (auto const& region :
             pair.second->clientState->monitoring_regions(*worldState_.entities)) {
            auto regions = worldState_.geometry().split_rect(region);
            if (!regions)
                return std::unexpected(std::move(regions.error()));
            clientMonitoringRegions.append_range(std::move(*regions));
        }
    }

    for (auto const& pair : weatherDomains_) {
        auto windows = weatherClientWindows.find(pair.first);
        pair.second->set_client_visible_regions(
            windows == weatherClientWindows.end() ? List<RectI>{} : std::move(windows->second));
        if (auto updated = pair.second->update(dt); !updated)
            return updated;
        if (auto added = EntityCommands::create_batch(pair.second->pull_new_projectiles(),
                                                      [&](auto const& projectile) {
                                                          return add_entity(projectile);
                                                      });
            !added)
            return added;
    }

    if (!liquidTimingCached) {
        auto runLiquidResult = should_run_this_step_(UpdateTiming::Liquid);
        if (!runLiquidResult)
            return std::unexpected(std::move(runLiquidResult.error()));
        runLiquid = runLiquidResult->has_value();
    }
    if (runLiquid) {
        auto liquidLimit = processing_limit_(ProcessingLimit::Liquid);
        if (!liquidLimit)
            return std::unexpected(std::move(liquidLimit.error()));
        liquidEngine_->set_processing_limit(*liquidLimit);
        liquidEngine_->set_no_processing_limit_regions(std::move(clientMonitoringRegions));
        // update() pins content and refreshes physics before advancing the
        // world. Read live tiles after flow callbacks, caching only material
        // properties for this scan, never tile contents or failed lookups.
        struct ActivationReader {
            WorldServer& world;
            WorldGeometry geometry;
            std::optional<MaterialId> previous{};
            bool blocked = false;

            Vec2I unique_location(Vec2I p) const {
                return unsigned(p[0]) < geometry.width() ? p : geometry.xwrap(p);
            }

            std::expected<std::optional<LiquidId>, StarException> liquid(Vec2I p) {
                auto const& tile = world.worldState_.tiles->tile(p);
                if (previous != tile.foreground) {
                    auto result = world.physicsMaterials_->blocks_liquid_flow(tile.foreground);
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                    previous = tile.foreground;
                    blocked = *result;
                }
                if (blocked || (!tile.liquid.source && tile.liquid.liquid == EMPTY_LIQUID_ID))
                    return std::nullopt;
                return tile.liquid.liquid;
            }
        };
        if (auto updated = liquidEngine_->update_with_activation(
                ActivationReader{*this, worldState_.geometry()});
            !updated)
            return updated;
    }

    return {};
}

std::expected<void, StarException> WorldServer::update_blocks_(ContentSnapshot const& content,
                                                               float dt) {
    auto runFallingBlocks = should_run_this_step_(UpdateTiming::FallingBlocks);
    if (!runFallingBlocks)
        return std::unexpected(std::move(runFallingBlocks.error()));
    if (*runFallingBlocks) {
        if (auto updated = fallingBlocksAgent_->update(); !updated)
            return updated;
    }

    auto runBlockDamage = should_run_this_step_(UpdateTiming::BlockDamage);
    if (!runBlockDamage)
        return std::unexpected(std::move(runBlockDamage.error()));
    if (auto delta = *runBlockDamage) {
        if (auto updated = update_damaged_blocks_(content, *delta * dt); !updated)
            return updated;
    }

    return {};
}

WorldGeometry WorldServer::geometry() const {
    return worldState_.geometry();
}

std::uint64_t WorldServer::current_step() const {
    return worldState_.current_step();
}

WorldSnapshot WorldServer::snapshot() const {
    return worldState_.snapshot();
}

MaterialId WorldServer::material(Vec2I const& pos, TileLayer layer) const {
    return worldState_.tiles->tile(pos).material(layer);
}

MaterialHue WorldServer::material_hue_shift(Vec2I const& position, TileLayer layer) const {
    auto const& tile = worldState_.tiles->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundHueShift : tile.backgroundHueShift;
}

ModId WorldServer::mod(Vec2I const& pos, TileLayer layer) const {
    return worldState_.tiles->tile(pos).mod(layer);
}

MaterialHue WorldServer::mod_hue_shift(Vec2I const& position, TileLayer layer) const {
    auto const& tile = worldState_.tiles->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundModHueShift : tile.backgroundModHueShift;
}

MaterialColorVariant WorldServer::color_variant(Vec2I const& position, TileLayer layer) const {
    auto const& tile = worldState_.tiles->tile(position);
    return layer == TileLayer::Foreground ? tile.foregroundColorVariant
                                          : tile.backgroundColorVariant;
}

std::shared_ptr<Entity> WorldServer::entity(EntityId entityId) const {
    return worldState_.entities->entity(entityId);
}

std::optional<EntityDamageTeam> WorldServer::entity_damage_team(EntityId id) const {
    return worldState_.entities->damage_team(id);
}

std::expected<void, StarException> WorldServer::for_each_actor(std::optional<RectF> const& bounds,
                                                               EntityCallback callback,
                                                               ActorFilter filter) const {
    return worldState_.entities->for_each_actor(bounds, callback, filter);
}

std::expected<void, StarException> WorldServer::add_entity(std::shared_ptr<Entity> const& entity,
                                                           EntityId entityId) {
    generation::DetailScope profile(generation::Detail::Register);
    if (!entity)
        return {};
    auto tileEntity = as_ref<TileEntity>(*entity);
    if (tileEntity && !has_world_permission(WorldPermissionType::Build))
        return {};
    auto binding = services().content.pin();
    if (entity->maybe_world())
        return std::unexpected(
            with_entity_context(WorldServerException(
                                    "Cannot add an entity that is already initialized"),
                                *entity, "create"));

    auto reservedId = worldState_.entities->reserve_entity_id(entityId);
    if (!reservedId)
        return std::unexpected(
            with_entity_context(std::move(reservedId.error()), entity->entity_type(), "reserveId",
                                {std::ref(*this), entityId, EntityMode::Master}));

    auto reject = [&](StarException error) -> std::expected<void, StarException> {
        error = with_entity_context(std::move(error), *entity, "register");
        if (auto result = uninit_entity_with_context(*entity); !result)
            error = std::move(error).with_related(result.error(),
                                                  "Error uninitializing rejected entity");
        return std::unexpected(std::move(error));
    };

    if (auto result = init_entity_with_context(*entity, *this, *reservedId, EntityMode::Master);
        !result)
        return reject(std::move(result.error()));
    if (auto result = worldState_.entities->add_entity(entity); !result)
        return reject(std::move(result.error()));

    if (tileEntity) {
        if (auto result = update_tile_entity_tiles(tileEntity->get()); !result) {
            worldState_.entities->remove_entity(*reservedId);
            return reject(std::move(result.error()));
        }
    }
    return {};
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::closest_entity(Vec2F const& center, float radius, EntityFilter selector) const {
    return worldState_.entities->closest_entity(center, radius, selector);
}

std::expected<void, StarException> WorldServer::for_all_entities(EntityCallback callback) const {
    return worldState_.entities->for_all_entities(callback);
}

std::expected<void, StarException> WorldServer::for_each_entity(RectF const& boundBox,
                                                                EntityCallback callback) const {
    return worldState_.entities->for_each_entity(boundBox, callback);
}

std::expected<void, StarException>
WorldServer::for_each_status_source(RectF const& bounds, EntityCallback callback) const {
    return worldState_.entities->for_each_entity(bounds, callback,
                                                 EntityMap::Capability::StatusSource);
}

std::expected<void, StarException>
WorldServer::for_each_entity_line(Vec2F const& begin, Vec2F const& end,
                                  EntityCallback callback) const {
    return worldState_.entities->for_each_entity_line(begin, end, callback);
}

std::expected<void, StarException>
WorldServer::for_each_entity_at_tile(Vec2I const& pos,
                                     EntityCallbackOf<TileEntity> callback) const {
    return worldState_.entities->for_each_entity_at_tile(pos, callback);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::find_entity(RectF const& boundBox, EntityFilter entityFilter) const {
    return worldState_.entities->find_entity(boundBox, entityFilter);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::find_entity_line(Vec2F const& begin, Vec2F const& end,
                              EntityFilter entityFilter) const {
    return worldState_.entities->find_entity_line(begin, end, entityFilter);
}

std::expected<std::shared_ptr<Entity>, StarException>
WorldServer::find_entity_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> entityFilter) const {
    return worldState_.entities->find_entity_at_tile(pos, entityFilter);
}

std::expected<bool, StarException> WorldServer::tile_is_occupied(Vec2I const& pos, TileLayer layer,
                                                                 bool includeEphemeral,
                                                                 bool checkCollision) const {
    return world_impl::tile_is_occupied(worldState_.tiles, worldState_.entities, pos, layer,
                                        includeEphemeral, checkCollision);
}

std::expected<CollisionKind, StarException>
WorldServer::tile_collision_kind(Vec2I const& pos) const {
    return worldState_.tiles->tile(pos).get_collision();
}

std::expected<bool, StarException> WorldServer::collision_blocks_satisfy(
    RectI const& region,
    std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate)
    const {
    return world_impl::collision_blocks_satisfy(
        *worldState_.tiles, region, collisionGenerator_,
        [](Vec2I const&, ServerTile const& tile) { return tile.get_collision(); }, predicate);
}

std::expected<bool, StarException>
WorldServer::is_tile_connectable(Vec2I const& pos, TileLayer layer, bool tilesOnly) const {
    return worldState_.tiles->tile(pos).is_connectable(layer, tilesOnly);
}

std::expected<bool, StarException>
WorldServer::point_tile_collision(Vec2F const& point, CollisionSet const& collisionSet) const {
    return worldState_.tiles->tile(Vec2I(point.floor())).is_colliding(collisionSet);
}

std::expected<bool, StarException>
WorldServer::line_tile_collision(Vec2F const& begin, Vec2F const& end,
                                 CollisionSet const& collisionSet) const {
    return world_impl::line_tile_collision(worldState_.geometry(), *worldState_.tiles, begin, end,
                                           collisionSet);
}

std::expected<bool, StarException> WorldServer::line_tile_collision_excluding(
    Vec2F const& begin, Vec2F const& end, Vec2I const& excludedPosition,
    Set<Vec2I> const& excludedSpaces, CollisionSet const& collisionSet) const {
    return world_impl::line_tile_collision_excluding(worldState_.geometry(), *worldState_.tiles,
                                                     begin, end, excludedPosition, excludedSpaces,
                                                     collisionSet);
}

std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
WorldServer::line_tile_collision_point(Vec2F const& begin, Vec2F const& end,
                                       CollisionSet const& collisionSet) const {
    return world_impl::line_tile_collision_point(worldState_.geometry(), *worldState_.tiles, begin,
                                                 end, collisionSet);
}

std::expected<List<Vec2I>, StarException>
WorldServer::colliding_tiles_along_line(Vec2F const& begin, Vec2F const& end,
                                        CollisionSet const& collisionSet, int maxSize,
                                        bool includeEdges) const {
    return world_impl::colliding_tiles_along_line(worldState_.geometry(), *worldState_.tiles, begin,
                                                  end, collisionSet, maxSize, includeEdges);
}

std::expected<bool, StarException>
WorldServer::rect_tile_collision(RectI const& region, CollisionSet const& collisionSet) const {
    return world_impl::rect_tile_collision(worldState_.tiles, region, collisionSet);
}

LiquidLevel WorldServer::liquid_level(Vec2I const& pos) const {
    return worldState_.tiles->tile(pos).liquid;
}

std::expected<LiquidLevel, StarException> WorldServer::liquid_level(RectF const& region) const {
    return world_impl::liquid_level(*worldState_.tiles, region);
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
    if (!has_world_permission(WorldPermissionType::Build))
        return;
    spawner_->set_active(spawningEnabled);
}

void WorldServer::set_property_listener(String const& propertyName,
                                        WorldPropertyListener listener) {
    worldPropertyListeners_[propertyName] = std::move(listener);
}

std::expected<bool, StarException>
WorldServer::can_modify_tile(Vec2I const& pos, TileModification const& modification,
                             bool allowEntityOverlap) const {
    if (!has_world_permission(WorldPermissionType::Build) || is_tile_protected(pos))
        return false;
    auto result = world_impl::validate_tile_modification(services().content.capture(),
                                                         worldState_.entities, pos, modification,
                                                         allowEntityOverlap, tileGetterFunction_);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return *result == world_impl::TileModificationValidity::Valid;
}

std::expected<TileModificationList, StarException>
WorldServer::valid_tile_modifications(TileModificationList const& modificationList,
                                      bool allowEntityOverlap) const {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    return world_impl::filter_tile_modifications(services().content.capture(), worldState_.entities,
                                                 modificationList, allowEntityOverlap,
                                                 tileGetterFunction_, [this](Vec2I const& pos) {
                                                     return is_tile_protected(pos);
                                                 });
}

std::expected<TileModificationList, StarException>
WorldServer::apply_tile_modifications(TileModificationList const& modificationList,
                                      bool allowEntityOverlap) {
    auto binding = services().content.pin();
    return do_apply_tile_modifications_(binding.snapshot(), modificationList, allowEntityOverlap);
}

std::expected<bool, StarException>
WorldServer::force_modify_tile(Vec2I const& pos, TileModification const& modification,
                               bool allowEntityOverlap) {
    auto applied = force_apply_tile_modifications({{pos, modification}}, allowEntityOverlap);
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    return std::move(*applied).empty();
}

std::expected<TileModificationList, StarException>
WorldServer::force_apply_tile_modifications(TileModificationList const& modificationList,
                                            bool allowEntityOverlap) {
    auto binding = services().content.pin();
    return do_apply_tile_modifications_(binding.snapshot(), modificationList, allowEntityOverlap,
                                        true);
}

std::expected<bool, StarException> WorldServer::replace_tile(Vec2I const& pos,
                                                             TileModification const& modification,
                                                             TileDamage const& tileDamage) {
    if (!std::holds_alternative<PlaceMaterial>(modification) ||
        !has_world_permission(WorldPermissionType::Build))
        return false;
    auto binding = services().content.pin();
    return replace_tile_(binding.snapshot(), pos, std::get<PlaceMaterial>(modification), tileDamage,
                         false)
        .transform([](auto result) { return result == TileSwapResult::Replaced; });
}

std::expected<WorldServer::TileSwapResult, StarException>
WorldServer::replace_tile_(ContentSnapshot const& content, Vec2I pos,
                           PlaceMaterial const& placement, TileDamage const& tileDamage,
                           bool applyDamage) {
    using enum TileSwapResult;
    pos = worldState_.geometry().xwrap(pos);
    if (!is_real_material(placement.material) || is_tile_protected(pos))
        return Rejected;
    auto tile = worldState_.tiles->modify_tile(pos);
    if (!tile)
        return Rejected;

    auto& target = tile->get();
    auto const layer = placement.layer;
    auto const oldMaterial = target.material(layer);
    if (!is_connectable_material(oldMaterial) || oldMaterial == placement.material)
        return Rejected;

    auto materials = content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    if (!(*materials)->is_valid_material_id(placement.material))
        return Rejected;

    auto const oldMod = target.mod(layer);
    auto damageOnly = [&]() -> std::expected<TileSwapResult, StarException> {
        if (!applyDamage)
            return Rejected;
        // Nonlethal hits and hits that only mine the mod do not buy a placement.
        return (*materials)
            ->can_place_in_layer(placement.material, layer)
            .transform([](bool allowed) { return allowed ? DamageOnly : Rejected; });
    };
    if (is_real_mod(oldMod) && !tile_damage_is_penetrating(tileDamage.type)) {
        auto breaksWithTile = (*materials)->mod_breaks_with_tile(oldMod);
        if (!breaksWithTile)
            return std::unexpected(std::move(breaksWithTile.error()));
        if (!*breaksWithTile)
            return damageOnly();
    }

    std::optional<TileDamageParameters> combined;
    auto parameters = world_impl::tile_damage_parameters(**materials, target.material(layer),
                                                         oldMod, tileDamage.type, combined);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto& status =
        layer == TileLayer::Foreground ? target.foregroundDamage : target.backgroundDamage;
    if (applyDamage &&
        !(parameters->get().damage_fraction(tileDamage) + status.damage_percentage() >= 1.0f))
        return damageOnly();

    auto const allowTileOverlap =
        placement.collisionOverride != TileCollisionOverride::None &&
        collision_kind_from_override(placement.collisionOverride) < CollisionKind::Dynamic;
    auto canPlace = world_impl::can_place_material(content, worldState_.entities, pos, layer,
                                                   placement.material, true, allowTileOverlap,
                                                   tileGetterFunction_, true);
    if (!canPlace)
        return std::unexpected(std::move(canPlace.error()));
    if (!*canPlace)
        return Rejected;
    auto prepared = prepare_material_installation_(target, placement, **materials);
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));

    std::optional<LiquidStore> oceanFill;
    auto const otherLayer =
        layer == TileLayer::Foreground ? TileLayer::Background : TileLayer::Foreground;
    if (target.material(otherLayer) == EMPTY_MATERIAL_ID) {
        auto info = worldState_.worldTemplate->block_info(pos[0], pos[1]);
        if (!info)
            return std::unexpected(std::move(info.error()));
        if (info->oceanLiquid != EMPTY_LIQUID_ID && !info->encloseLiquids &&
            pos[1] < info->oceanLiquidLevel)
            oceanFill = LiquidStore::endless(info->oceanLiquid,
                                             static_cast<float>(
                                                 std::int64_t{info->oceanLiquidLevel} - pos[1]));
    }

    SmallVector<std::shared_ptr<Entity>, 2> drops;
    if (tileDamage.amount >= 0 &&
        tileDamage.harvestLevel >= parameters->get().required_harvest_level()) {
        auto prepareDrop = [&](std::expected<ItemDescriptor, StarException> descriptor)
            -> std::expected<void, StarException> {
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            if (descriptor->is_empty())
                return {};
            auto drop = ItemDrop::create_randomized_drop(root(), *descriptor, center_of_tile(pos));
            if (!drop)
                return std::unexpected(std::move(drop.error()));
            drops.push_back(std::move(*drop));
            return {};
        };
        if (auto block = prepareDrop((*materials)->material_item_drop(oldMaterial)); !block)
            return std::unexpected(std::move(block.error()));
        if (auto mod = prepareDrop((*materials)->mod_item_drop(oldMod)); !mod)
            return std::unexpected(std::move(mod.error()));
    }

    // Install directly; no observer sees an empty tile and no placement check can
    // reject after we have removed the old block or published one of its drops.
    auto& mod = layer == TileLayer::Foreground ? target.foregroundMod : target.backgroundMod;
    mod = NO_MOD_ID;
    status.reset();
    if (!lethalOrigins_.empty())
        lethalOrigins_.remove(std::pair{worldState_.geometry().xwrap(pos), layer});
    if (oceanFill)
        target.liquid = *oceanFill;
    install_material_(target, pos, placement, *prepared);
    replication_.queue_tile(*worldState_.tiles, pos);
    replication_.queue_tile_damage(*worldState_.tiles, pos, layer);
    liquidEngine_->visit_location(pos);
    fallingBlocksAgent_->visit_location(pos);
    if (auto checked = check_entity_breaks_(RectF::with_size(Vec2F(pos), Vec2F(1, 1))); !checked)
        return std::unexpected(std::move(checked.error()));
    if (auto added = EntityCommands::create_batch(drops,
                                                  [&](auto const& drop) {
                                                      return add_entity(drop, NULL_ENTITY_ID);
                                                  });
        !added)
        return std::unexpected(std::move(added.error()));
    return Replaced;
}

std::expected<TileModificationList, StarException>
WorldServer::replace_tiles(TileModificationList const& modificationList,
                           TileDamage const& tileDamage, bool applyDamage) {
    if (!has_world_permission(WorldPermissionType::Build))
        return modificationList;
    auto binding = services().content.pin();
    TileModificationList failures;
    List<Vec2I> foregroundDamage, backgroundDamage;
    for (auto const& entry : modificationList) {
        auto const& [pos, modification] = entry;
        if (std::holds_alternative<PlaceMaterial>(modification)) {
            auto const& placement = std::get<PlaceMaterial>(modification);
            auto replaced =
                replace_tile_(binding.snapshot(), pos, placement, tileDamage, applyDamage);
            if (!replaced)
                return std::unexpected(std::move(replaced.error()));
            if (*replaced == TileSwapResult::Replaced)
                continue;
            if (*replaced == TileSwapResult::DamageOnly) {
                auto& group =
                    placement.layer == TileLayer::Foreground ? foregroundDamage : backgroundDamage;
                group.push_back(pos);
            }
        }
        // Both rejection and damage-only require the caller to retain/refund the item.
        failures.push_back(entry);
    }
    for (auto layer : {TileLayer::Foreground, TileLayer::Background}) {
        auto const& group = layer == TileLayer::Foreground ? foregroundDamage : backgroundDamage;
        if (!group.empty()) {
            // One hit per layer preserves damage_tiles' wrapped-position and entity deduplication.
            auto damaged = damage_tiles(group, layer, Vec2F{}, tileDamage);
            if (!damaged)
                return std::unexpected(std::move(damaged.error()));
        }
    }
    return failures;
}

std::expected<bool, StarException>
WorldServer::damage_would_destroy(Vec2I const& pos, TileLayer layer,
                                  TileDamage const& tileDamage) const {
    return world_impl::damage_would_destroy(services().content.capture(), *worldState_.tiles, pos,
                                            layer, tileDamage);
}

std::expected<TileDamageResult, StarException>
WorldServer::damage_tiles(List<Vec2I> const& positions, TileLayer layer,
                          Vec2F const& sourcePosition, TileDamage const& damage,
                          std::optional<EntityId> sourceEntity) {
    // Even a protected hit can invoke tile-entity scripts. A denied operation
    // must never reach those callbacks or schedule a later harvest.
    if (!has_world_permission(WorldPermissionType::Build))
        return TileDamageResult::None;
    auto binding = services().content.pin();
    Set<Vec2I> positionSet;
    for (auto const& pos : positions)
        positionSet.add(worldState_.geometry().xwrap(pos));

    Set<std::shared_ptr<Entity>> damagedEntities;
    auto res = TileDamageResult::None;

    for (auto const& pos : positionSet) {
        if (auto tile = worldState_.tiles->modify_tile(pos)) {
            auto tileDamage = damage;
            if (is_tile_protected(pos))
                tileDamage.type = TileDamageType::Protected;

            auto tileRes = TileDamageResult::None;
            if (layer == TileLayer::Foreground) {
                auto const extraRoot = tile->get().rootSource;
                auto entities = worldState_.entities->entities_at_tile(extraRoot.value_or(pos));
                if (!entities)
                    return std::unexpected(std::move(entities.error()));
                for (auto const& entity : *entities) {
                    if (!damagedEntities.contains(entity)) {
                        Set<Vec2I> entitySpacesSet;
                        for (auto const& space : entity->spaces())
                            entitySpacesSet.add(
                                worldState_.geometry().xwrap(entity->tile_position() + space));

                        List<Vec2I> entityDamagePositions;
                        auto const maxHits = positionSet.size() + extraRoot.has_value();
                        entityDamagePositions.reserve(std::min(entitySpacesSet.size(), maxHits));
                        for (auto const& space : entitySpacesSet) {
                            if (positionSet.contains(space) || extraRoot == space)
                                entityDamagePositions.push_back(space);
                        }
                        auto damage =
                            entity->damage_tiles(entityDamagePositions, sourcePosition, tileDamage);
                        if (!damage)
                            return std::unexpected(std::move(damage.error()));
                        bool broken = *damage;
                        if (sourceEntity.has_value() && broken) {
                            std::optional<String> name;
                            if (auto object = as<Object>(entity)) {
                                auto objectName = object->name();
                                if (!objectName)
                                    return std::unexpected(std::move(objectName.error()));
                                name = std::move(*objectName);
                            }
                            auto typeName = enum_name<ENTITY_TYPE_NAMES>(entity->entity_type());
                            if (!typeName)
                                return std::unexpected(std::move(typeName.error()));
                            auto sent = send_entity_message(*sourceEntity, "tileEntityBroken",
                                                            {
                                                                json_from_vec2i(pos),
                                                                *typeName,
                                                                json_from_optional(name),
                                                            });
                            if (!sent)
                                return std::unexpected(std::move(sent.error()));
                        }

                        if (tileDamage.type == TileDamageType::Protected)
                            tileRes = TileDamageResult::Protected;
                        else {
                            bool damaged = static_cast<bool>(broken);
                            if (!damaged) {
                                auto damageable = entity->can_be_damaged();
                                if (!damageable)
                                    return std::unexpected(std::move(damageable.error()));
                                damaged = static_cast<bool>(*damageable);
                            }
                            if (damaged) {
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
                auto materials = binding.snapshot().get<MaterialDatabase>();
                if (!materials)
                    return std::unexpected(std::move(materials.error()));
                std::optional<TileDamageParameters> combined;
                auto const material = tile->get().material(layer);
                auto damageParameters =
                    world_impl::tile_damage_parameters(**materials, material,
                                                       tile->get().mod(layer), tileDamage.type,
                                                       combined);
                if (!damageParameters)
                    return std::unexpected(std::move(damageParameters.error()));

                bool const foreground = layer == TileLayer::Foreground;
                if (is_real_material(material) &&
                    (foreground ? !tile->get().rootSource || damagedEntities.empty()
                                : layer == TileLayer::Background)) {
                    auto& status =
                        foreground ? tile->get().foregroundDamage : tile->get().backgroundDamage;
                    bool const alreadyDead = status.dead();
                    status.damage(damageParameters->get(), sourcePosition, tileDamage);
                    if (!alreadyDead && status.dead()) {
                        auto origin = operation_origin();
                        if (origin.connection() != SERVER_CONNECTION_ID)
                            lethalOrigins_[{pos, layer}] = std::move(origin);
                    }

                    if (sourceEntity && status.dead()) {
                        auto name = enum_name<TILE_LAYER_NAMES>(layer);
                        if (!name)
                            return std::unexpected(std::move(name.error()));
                        auto sent =
                            send_entity_message(*sourceEntity, "tileBroken",
                                                {json_from_vec2i(pos), String(*name), material,
                                                 tile->get().dungeonId, status.harvested()});
                        if (!sent)
                            return std::unexpected(std::move(sent.error()));
                    }

                    replication_.queue_tile_damage(*worldState_.tiles, pos, layer);
                    damagedBlocks_.add(pos);
                    tileRes = tileDamage.type == TileDamageType::Protected
                                  ? TileDamageResult::Protected
                                  : TileDamageResult::Normal;
                }
            }

            res = std::max<TileDamageResult>(res, tileRes);
        }
    }

    return res;
}

DungeonId WorldServer::dungeon_id(Vec2I const& pos) const {
    return worldState_.tiles->tile(pos).dungeonId;
}

std::expected<bool, StarException> WorldServer::is_player_modified(RectI const& region) const {
    return worldState_.tiles->tile_satisfies(region,
                                             [](Vec2I const&, ServerTile const& tile)
                                                 -> std::expected<bool, StarException> {
                                                 return tile.dungeonId == CONSTRUCTION_DUNGEON_ID ||
                                                        tile.dungeonId ==
                                                            DESTROYED_BLOCK_DUNGEON_ID;
                                             });
}

std::expected<ItemDescriptor, StarException>
WorldServer::collect_liquid(List<Vec2I> const& tilePositions, LiquidId liquidId) {
    if (!has_world_permission(WorldPermissionType::Build))
        return ItemDescriptor();
    auto binding = services().content.pin();
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto bucketSize = load_liquid_bucket_size(**assets);
    if (!bucketSize)
        return std::unexpected(std::move(bucketSize.error()));
    if (tilePositions.empty())
        return ItemDescriptor();

    auto liquids = binding.snapshot().get<LiquidsDatabase>();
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
            auto tile = worldState_.tiles->modify_tile(pos);
            if (!tile || tile->get().liquid.liquid != liquidId || is_tile_protected(pos))
                continue;

            std::reference_wrapper<LiquidStore> selected = tile->get().liquid;
            if constexpr (preflight) {
                // Duplicate and wrapped positions have to see earlier drains, including
                // drains of pending tiles. Map entries stay stable across rehashes.
                selected = copies.try_emplace(worldState_.geometry().xwrap(pos), selected.get())
                               .first->second;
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
                replication_.queue_liquid(*worldState_.tiles, pos);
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
    if (!has_world_permission(WorldPermissionType::Build))
        return false;
    auto binding = services().content.pin();
    auto restoreGeneration =
        make_scope_exit([&world = *this, generating = std::exchange(generatingDungeon_, true),
                         protectedTiles = std::exchange(tileProtectionEnabled_, false)] {
            world.tileProtectionEnabled_ = protectedTiles;
            world.generatingDungeon_ = generating;
        });

    auto seed = world_template()->seed_for(position[0], position[1]);
    DungeonGeneratorWorld facade(*this, true);
    auto dungeonGenerator =
        DungeonGenerator::create(root(), dungeonName, seed,
                                 worldState_.worldTemplate->threat_level(), dungeonId);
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
            if (auto replaced = worldGenerator.replace_biome_blocks((*tile)->get()); !replaced)
                return std::unexpected(std::move(replaced.error()));
        }
    }

    return true;
}

std::expected<void, StarException>
WorldServer::trigger_terraform_regions_(List<RectI> const& regions) {
    for (auto const& region : regions) {
        auto sectors = persistence_.storage->sectors_for_region(region);
        if (!sectors)
            return std::unexpected(std::move(sectors.error()));
        for (auto sector : *sectors) {
            if (auto marked = persistence_.storage->trigger_terraform_sector(sector); !marked)
                return marked;
        }
    }
    return {};
}

std::expected<bool, StarException> WorldServer::signal_biome_regions_(List<RectI> const& regions) {
    for (auto const& region : regions) {
        auto ready = signal_region(region);
        if (!ready || !*ready)
            return ready;
    }
    return true;
}

std::expected<void, StarException> WorldServer::add_biome_region(Vec2I const& position,
                                                                 String const& biomeName,
                                                                 String const& subBlockSelector,
                                                                 int width) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    auto regions = worldState_.worldTemplate->preview_add_biome_region(position, width);
    if (!regions)
        return std::unexpected(std::move(regions.error()));
    if (regions->empty())
        return services().logger.info("Aborting addBiomeRegion as it would have no result!");
    if (auto marked = trigger_terraform_regions_(*regions); !marked)
        return marked;
    return worldState_.worldTemplate->add_biome_region(position, biomeName, subBlockSelector,
                                                       width);
}

std::expected<void, StarException> WorldServer::expand_biome_region(Vec2I const& position,
                                                                    int newWidth) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    auto regions = worldState_.worldTemplate->preview_expand_biome_region(position, newWidth);
    if (!regions)
        return std::unexpected(std::move(regions.error()));
    if (regions->empty())
        return services().logger.info("Aborting expandBiomeRegion as it would have no result!");
    if (auto marked = trigger_terraform_regions_(*regions); !marked)
        return marked;
    return worldState_.worldTemplate->expand_biome_region(position, newWidth);
}

std::expected<bool, StarException> WorldServer::pregenerate_add_biome(Vec2I const& position,
                                                                      int width) {
    return worldState_.worldTemplate->preview_add_biome_region(position, width)
        .and_then([this](auto const& regions) { return signal_biome_regions_(regions); });
}

std::expected<bool, StarException> WorldServer::pregenerate_expand_biome(Vec2I const& position,
                                                                         int newWidth) {
    return worldState_.worldTemplate->preview_expand_biome_region(position, newWidth)
        .and_then([this](auto const& regions) { return signal_biome_regions_(regions); });
}

std::expected<void, StarException> WorldServer::set_layer_environment_biome(Vec2I const& position) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    if (auto changed = worldState_.worldTemplate->set_layer_environment_biome(position); !changed)
        return changed;

    auto layout = worldState_.worldTemplate->world_layout()->to_json();
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    for (auto const& [id, client] : replication_.clients)
        client->outgoingPackets.push_back(std::make_shared<WorldLayoutUpdatePacket>(*layout));
    return {};
}

std::expected<void, StarException> WorldServer::set_planet_type(String const& planetType,
                                                                String const& primaryBiomeName) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    auto oldParameters =
        as<TerrestrialWorldParameters>(worldState_.worldTemplate->world_parameters());
    if (!oldParameters || oldParameters->typeName == planetType)
        return {};

    auto parameters = std::make_shared<TerrestrialWorldParameters>(*oldParameters);
    parameters->typeName = planetType;
    parameters->primaryBiome = primaryBiomeName;
    parameters->environmentStatusEffects = {};
    parameters->terraformed = true;

    auto binding = services().content.pin();
    auto biomes = binding.snapshot().get<BiomeDatabase>();
    if (!biomes)
        return std::unexpected(std::move(biomes.error()));
    auto weatherPool =
        (*biomes)->biome_weathers(primaryBiomeName, worldState_.worldTemplate->world_seed(),
                                  parameters->threatLevel);
    if (!weatherPool)
        return std::unexpected(std::move(weatherPool.error()));
    parameters->weatherPool = std::move(*weatherPool);

    auto skyColors =
        (*biomes)->biome_sky_coloring(primaryBiomeName, worldState_.worldTemplate->world_seed());
    if (!skyColors)
        return std::unexpected(std::move(skyColors.error()));
    parameters->skyColoring = std::move(*skyColors);

    auto airless = (*biomes)->biome_is_airless(primaryBiomeName);
    if (!airless)
        return std::unexpected(std::move(airless.error()));
    parameters->airless = *airless;

    SkyParameters skyParameters(worldState_.worldTemplate->sky_parameters(), parameters);
    auto sky = Sky::create(root(), skyParameters, false);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    if (auto clock = worldState_.sky->reference_clock())
        (*sky)->set_reference_clock(clock);
    else
        (*sky)->set_epoch_time(worldState_.sky->epoch_time());

    auto templateUpdate =
        worldState_.worldTemplate->prepare_world_parameters_(std::move(parameters));
    if (!templateUpdate)
        return std::unexpected(std::move(templateUpdate.error()));
    auto weather = prepare_weather_domains_(templateUpdate->weatherDomains, true);
    if (!weather)
        return std::unexpected(std::move(weather.error()));

    std::pair newPlanetType(planetType, primaryBiomeName);
    std::shared_ptr<Packet> packet;
    if (!replication_.clients.empty()) {
        auto payload = net_store_visitable_world_parameters(templateUpdate->parameters);
        if (!payload)
            return std::unexpected(std::move(payload.error()));
        packet = std::make_shared<WorldParametersUpdatePacket>(std::move(*payload));
        for (auto const& [id, client] : replication_.clients)
            client->outgoingPackets.reserve(client->outgoingPackets.size() + 1);
    }

    worldState_.worldTemplate->commit_world_parameters_(std::move(*templateUpdate));
    worldState_.worldTemplate->skyParameters_ = std::move(skyParameters);
    worldState_.sky = std::move(*sky);
    commit_weather_domains_(std::move(*weather));
    newPlanetType_ = std::move(newPlanetType);
    for (auto const& [id, client] : replication_.clients) {
        client->skyNetVersion = 0;
        client->outgoingPackets.push_back(packet);
    }
    return {};
}

std::expected<void, StarException> WorldServer::set_weather_index(std::size_t weatherIndex,
                                                                  bool force) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    return surface_weather_()->set_weather_index(weatherIndex, force);
}

std::expected<void, StarException> WorldServer::set_weather(String const& weatherName, bool force) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    return surface_weather_()->set_weather(weatherName, force);
}

std::expected<void, StarException> WorldServer::set_weather(Vec2F const& position,
                                                            String const& weatherName, bool force) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    auto weather = weather_at_(position);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    return (*weather)->set_weather(weatherName, force);
}

std::expected<StringList, StarException> WorldServer::weather_list() const {
    return surface_weather_()->weather_list();
}

std::expected<StringList, StarException> WorldServer::weather_list(Vec2F const& position) const {
    auto weather = weather_at_(position);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    return (*weather)->weather_list();
}

std::optional<std::pair<String, String>> WorldServer::pull_new_planet_type() {
    return std::exchange(newPlanetType_, {});
}

bool WorldServer::is_tile_protected(Vec2I const& pos) const {
    if (!tileProtectionEnabled_)
        return false;

    auto const& tile = worldState_.tiles->tile(pos);
    return metadata_.protectedDungeonIds.contains(tile.dungeonId);
}

bool WorldServer::get_tile_protection(DungeonId dungeonId) const {
    return metadata_.protectedDungeonIds.contains(dungeonId);
}

std::expected<void, StarException> WorldServer::set_tile_protection(DungeonId dungeonId,
                                                                    bool isProtected) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    bool updated = false;
    if (isProtected) {
        updated = metadata_.protectedDungeonIds.add(dungeonId);
    } else {
        updated = metadata_.protectedDungeonIds.remove(dungeonId);
    }

    if (updated) {
        auto packet = std::make_shared<UpdateTileProtectionPacket>(dungeonId, isProtected);
        for (auto const& [id, client] : replication_.clients)
            if (!client->masks_protection(dungeonId))
                client->outgoingPackets.push_back(packet);

        if (auto logged = services().logger.info("Protected dungeonIds for world set to {}",
                                                 metadata_.protectedDungeonIds);
            !logged)
            return logged;
    }
    return {};
}

std::expected<std::size_t, StarException>
WorldServer::set_tile_protection(List<DungeonId> const& dungeonIds, bool isProtected) {
    if (!has_world_permission(WorldPermissionType::Build))
        return 0;
    List<std::shared_ptr<UpdateTileProtectionPacket>> updates;
    updates.reserve(dungeonIds.size());
    for (auto const& dungeonId : dungeonIds)
        if (isProtected ? metadata_.protectedDungeonIds.add(dungeonId)
                        : metadata_.protectedDungeonIds.remove(dungeonId))
            updates.push_back(std::make_shared<UpdateTileProtectionPacket>(dungeonId, isProtected));

    if (updates.empty())
        return 0;

    for (auto const& [id, client] : replication_.clients)
        for (auto const& update : updates)
            if (!client->masks_protection(update->dungeonId))
                client->outgoingPackets.push_back(update);

    auto newDungeonIds = metadata_.protectedDungeonIds.values();
    std::sort(newDungeonIds.begin(), newDungeonIds.end(), std::less<DungeonId>());
    if (auto logged =
            services().logger.info("Protected dungeonIds for world set to {}", newDungeonIds);
        !logged)
        return std::unexpected(std::move(logged.error()));
    return updates.size();
}

void WorldServer::set_tile_protection_enabled(bool enabled) {
    tileProtectionEnabled_ = enabled;
}

std::expected<void, StarException> WorldServer::set_dungeon_id(RectI const& tileArea,
                                                               DungeonId dungeonId) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    for (int x = tileArea.x_min(); x < tileArea.x_max(); ++x) {
        for (int y = tileArea.y_min(); y < tileArea.y_max(); ++y) {
            auto pos = Vec2I{x, y};
            if (auto tile = worldState_.tiles->modify_tile(pos)) {
                tile->get().dungeonId = dungeonId;
                replication_.queue_tile(*worldState_.tiles, pos);
            }
        }
    }
    return {};
}

std::expected<void, StarException> WorldServer::set_dungeon_gravity(DungeonId dungeonId,
                                                                    std::optional<float> gravity) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    std::optional<float> current = metadata_.dungeonIdGravity.maybe(dungeonId);
    if (gravity != current) {
        if (gravity)
            metadata_.dungeonIdGravity[dungeonId] = *gravity;
        else {
            metadata_.dungeonIdGravity.remove(dungeonId);
        }

        for (auto const& p : replication_.clients)
            p.second->outgoingPackets.push_back(
                std::make_shared<SetDungeonGravityPacket>(dungeonId, gravity));
    }
    return {};
}

std::expected<float, StarException> WorldServer::gravity(Vec2F const& pos) const {
    return gravity_from_tile_(worldState_.tiles->tile(Vec2I::round(pos)));
}

std::expected<float, StarException> WorldServer::gravity_from_tile_(ServerTile const& tile) const {
    auto gravity = worldState_.worldTemplate->gravity();
    if (!gravity)
        return gravity;
    return metadata_.dungeonIdGravity.maybe(tile.dungeonId).value_or(*gravity);
}

bool WorldServer::is_floating_dungeon_world_() const {
    return worldState_.worldTemplate && worldState_.worldTemplate->world_parameters() &&
           worldState_.worldTemplate->world_parameters()->type() ==
               WorldParametersType::FloatingDungeonWorldParameters;
}

std::expected<void, StarException> WorldServer::init_(ContentSnapshot const& content,
                                                      bool firstTime) {
    auto& root = this->root();
    auto assetsResult = content.get<Assets>();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    if (auto refreshed = refresh_physics_(); !refreshed)
        return refreshed;

    auto serverConfig = assets->json("/worldserver.config");
    if (!serverConfig)
        return std::unexpected(std::move(serverConfig.error()));
    serverConfig_ = std::move(*serverConfig);
    auto actorBudget = serverConfig_.get<std::int64_t>("dungeonActorBudgetUs", 2000);
    if (!actorBudget)
        return std::unexpected(std::move(actorBudget.error()));
    if (!std::in_range<unsigned>(*actorBudget))
        return std::unexpected(WorldServerException("Invalid dungeonActorBudgetUs"));
    persistence_.actorBudget = std::chrono::microseconds(*actorBudget);
    auto generationBudget = serverConfig_.get<std::int64_t>("worldGenerationBudgetUs", 6000);
    if (!generationBudget)
        return std::unexpected(std::move(generationBudget.error()));
    if (!std::in_range<unsigned>(*generationBudget))
        return std::unexpected(WorldServerException("Invalid worldGenerationBudgetUs"));
    persistence_.generationBudget = std::chrono::microseconds(*generationBudget);
    auto asyncGeneration = serverConfig_.get<bool>("asyncSectorGeneration", true);
    if (!asyncGeneration)
        return std::unexpected(std::move(asyncGeneration.error()));
    persistence_.asyncGeneration = *asyncGeneration;
    auto navigationBudget = serverConfig_.get<std::int64_t>("navigationNodesPerTick", 0);
    if (!navigationBudget)
        return std::unexpected(std::move(navigationBudget.error()));
    if (!std::in_range<unsigned>(*navigationBudget))
        return std::unexpected(WorldServerException("Invalid navigationNodesPerTick"));
    if (*navigationBudget)
        navigation_.emplace(static_cast<unsigned>(*navigationBudget));
    else
        navigation_.reset();
    if (auto configured = set_fidelity(WorldServerFidelity::Medium); !configured)
        return configured;

    persistence_.storage->set_floating_dungeon_world(is_floating_dungeon_world_());

    worldState_.reset_clock();
    generatingDungeon_ = false;
    worldState_.set_geometry(WorldGeometry(worldState_.worldTemplate->size()));
    worldState_.entities = persistence_.storage->entity_map();
    worldState_.tiles = persistence_.storage->tile_array();
    tileGetterFunction_ =
        [&world = *this](
            Vec2I pos) -> std::expected<std::reference_wrapper<ServerTile const>, StarException> {
        return std::cref(world.worldState_.tiles->tile(pos));
    };
    damageManager_ =
        std::make_shared<DamageManager>(*this, *worldState_.entities, SERVER_CONNECTION_ID,
                                        DamageManager::Presentation::None);
    auto luaRoot = LuaRoot::create(this->root());
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    scripts_.lua = std::move(*luaRoot);
    auto gcPause = serverConfig_.get<float>("luaGcPause");
    if (!gcPause)
        return std::unexpected(std::move(gcPause.error()));
    auto gcMultiplier = serverConfig_.get<float>("luaGcStepMultiplier");
    if (!gcMultiplier)
        return std::unexpected(std::move(gcMultiplier.error()));
    scripts_.lua->tune_auto_garbage_collection(*gcPause, *gcMultiplier);

    auto sky = Sky::create(this->root(), worldState_.worldTemplate->sky_parameters(), false);
    if (!sky)
        return std::unexpected(std::move(sky.error()));
    worldState_.sky = std::move(*sky);

    auto intensityResult = assets->json("/lighting.config:intensity");
    if (!intensityResult)
        return std::unexpected(std::move(intensityResult.error()));
    if (auto configured = lightIntensityCalculator_.set_parameters(*intensityResult); !configured)
        return configured;

    replication_.replies.clear();
    replication_.promises.clear();

    collisionGenerator_.init(
        [&world = *this](int x, int y) -> std::expected<CollisionKind, StarException> {
            return world.worldState_.tiles->tile({x, y}).get_collision();
        },
        root.simulation_batches().shared_world());

    auto settings = serverConfig_.query("interpolationSettings.normal");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto normalTracker = InterpolationTracker::create(root, *settings);
    if (!normalTracker)
        return std::unexpected(std::move(normalTracker.error()));
    replication_.entityUpdateTimer = GameTimer(normalTracker->entity_update_delta());
    auto checkInterval = serverConfig_.get<float>("tileEntityBreakCheckInterval");
    if (!checkInterval)
        return std::unexpected(std::move(checkInterval.error()));
    tileEntityBreakCheckTimer_ = GameTimer(*checkInterval);

    auto liquidSeed = services().random.next_u64();
    auto liquidWorld = LiquidWorld::create(*this);
    if (!liquidWorld)
        return std::unexpected(std::move(liquidWorld.error()));
    liquidEngine_ =
        std::make_shared<LiquidCellEngine<LiquidId>>(liquidSeed,
                                                     physicsLiquids_->liquid_engine_parameters(),
                                                     std::move(*liquidWorld),
                                                     root.simulation_batches().shared_world());
    set_liquid_rates_();

    auto fallingWorld = FallingBlocksWorld::create(*this);
    if (!fallingWorld)
        return std::unexpected(std::move(fallingWorld.error()));
    auto fallingAgent = FallingBlocksAgent::create(root, std::move(*fallingWorld));
    if (!fallingAgent)
        return std::unexpected(std::move(fallingAgent.error()));
    fallingBlocksAgent_ = std::move(*fallingAgent);

    // Dungeon and spawned entity scripts may query wind or weather while the
    // initial world regions are being generated, so domains must exist first.
    auto weather = prepare_weather_domains_(worldState_.worldTemplate->weather_domains(), false);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    commit_weather_domains_(std::move(*weather));

    if (auto result = setup_force_regions_(); !result)
        return result;

    if (auto updated = set_tile_protection(PROTECTED_ZERO_G_DUNGEON_ID, true); !updated)
        return updated;

    auto initialize = [&, &world = *this]() -> std::expected<void, StarException> {
        world.spawner_->init(std::make_shared<SpawnerWorld>(world));

        auto rnd = RandomSource(world.worldState_.worldTemplate->world_seed());

        if (firstTime) {
            generation::Scope profile(generation::Stage::Dungeons);
            world.generatingDungeon_ = true;
            DungeonId currentDungeonId = 0;
            auto parameters = world.worldState_.worldTemplate->world_parameters();
            bool terrestrial =
                parameters && parameters->type() == WorldParametersType::TerrestrialWorldParameters;

            auto dungeons = [&] {
                generation::DetailScope layout(generation::Detail::Layout);
                return world.worldState_.worldTemplate->dungeons();
            }();
            if (!dungeons)
                return std::unexpected(std::move(dungeons.error()));
            for (auto const& dungeon : std::move(*dungeons)) {
                if (auto logged =
                        world.services().logger.info("Placing dungeon {}", dungeon.dungeon);
                    !logged)
                    return logged;
                auto retries = world.serverConfig_.get<std::int64_t>("spawnDungeonRetries");
                if (!retries)
                    return std::unexpected(std::move(retries.error()));
                if (!std::in_range<int>(*retries))
                    return std::unexpected(
                        WorldServerException("Dungeon retry count out of range"));
                int retryCounter = static_cast<int>(*retries);
                while (retryCounter > 0) {
                    --retryCounter;
                    if (generation::gProfile)
                        ++generation::gProfile->attempts;
                    auto variance = rnd.uniform_int(0, dungeon.xVariance);
                    if (!variance)
                        return std::unexpected(std::move(variance.error()));
                    // Keep the signed remainder for dungeons straddling the left seam.
                    auto const width = world.worldState_.geometry().width();
                    if (!width)
                        return std::unexpected(
                            WorldServerException("Cannot place dungeon in an empty world"));
                    auto const x = (dungeon.baseX + *variance) % width;
                    if (!std::in_range<int>(x))
                        return std::unexpected(
                            WorldServerException("Dungeon position exceeds tile range"));
                    Vec2I position(static_cast<int>(x), dungeon.baseHeight);
                    auto dungeonGenerator =
                        DungeonGenerator::create(world.root(), dungeon.dungeon,
                                                 world.worldState_.worldTemplate->world_seed(),
                                                 world.worldState_.worldTemplate->threat_level(),
                                                 currentDungeonId);
                    if (!dungeonGenerator)
                        return std::unexpected(std::move(dungeonGenerator.error()));
                    auto loaded = dungeonGenerator->definition();
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    auto const& definition = loaded->get();
                    using Actors = DungeonGeneratorWorld::Actors;
                    auto actors = Actors::Immediate;
                    if (terrestrial) {
                        auto defer =
                            definition.metadata().value("deferDungeonActors", true).as<bool>();
                        if (!defer)
                            return std::unexpected(std::move(defer.error()));
                        if (*defer)
                            actors = Actors::OnActivation;
                    }
                    DungeonGeneratorWorld facade(world, true, actors);
                    facade.enable_tile_batches();
                    auto generated =
                        dungeonGenerator->generate(facade, position, dungeon.blendWithTerrain,
                                                   dungeon.force);
                    if (!generated)
                        return std::unexpected(std::move(generated.error()));
                    if (auto const& result = *generated) {
                        if (generation::gProfile)
                            ++generation::gProfile->placed;
                        if (generation::gDetails) {
                            generation::DetailScope audit(generation::Detail::Audit);
                            static thread_local std::vector<generation::Details::Building> records;
                            auto& buildings = generation::gDetails->buildings;
                            if (buildings.empty())
                                records.clear();
                            auto& row = records.emplace_back(dungeon.dungeon.utf8(), position[0],
                                                             position[1], result->bounds.size(),
                                                             result->modifiedTiles.size());
                            buildings = records;
                            for (auto pos : result->modifiedTiles) {
                                pos = world.worldState_.geometry().xwrap(pos);
                                auto const& tile = world.worldState_.tiles->tile(pos);
                                row.marked += tile.dungeonId == currentDungeonId;
                                row.front += is_real_material(tile.foreground);
                                row.back += is_real_material(tile.background);
                                XXHash64 hash;
                                hash_append(hash, pos[0]);
                                hash_append(hash, pos[1]);
                                hash_append(hash, tile.dungeonId);
                                hash_append(hash, tile.foreground);
                                hash_append(hash, tile.background);
                                hash_append(hash, tile.foregroundMod);
                                hash_append(hash, tile.backgroundMod);
                                hash_append(hash, tile.foregroundModHueShift);
                                hash_append(hash, tile.backgroundModHueShift);
                                hash_append(hash, std::to_underlying(tile.get_collision()));
                                row.digest += hash.digest();
                            }
                        }
                        if (definition.is_protected()) {
                            if (auto updated = world.set_tile_protection(currentDungeonId, true);
                                !updated)
                                return updated;
                        }

                        if (auto gravity = definition.gravity())
                            world.metadata_.dungeonIdGravity[currentDungeonId] = *gravity;

                        if (auto breathable = definition.breathable())
                            world.metadata_.dungeonIdBreathable[currentDungeonId] = *breathable;

                        currentDungeonId++;

                        // floating dungeon worlds should force immediate generation (since there won't be terrain) to avoid
                        // bottlenecking "generation" of empty generation levels during loading
                        if (world.is_floating_dungeon_world_()) {
                            for (auto const& region : result->bounds) {
                                if (auto generated = world.generate_region(region); !generated)
                                    return generated;
                            }
                        }

                        break;
                    }
                }
            }

            world.metadata_.dungeonIdGravity[ZERO_G_DUNGEON_ID] = 0.0;
            world.metadata_.dungeonIdGravity[PROTECTED_ZERO_G_DUNGEON_ID] = 0.0;

            world.generatingDungeon_ = false;
        }

        if (world.metadata_.adjustPlayerStart) {
            generation::Scope profile(generation::Stage::SpawnSearch);
            auto spawnPoint = world.find_player_start_(firstTime ? std::optional<Vec2F>()
                                                                 : world.metadata_.playerStart);
            if (!spawnPoint)
                return std::unexpected(std::move(spawnPoint.error()));
            world.metadata_.playerStart = *spawnPoint;
        }

        auto initialRadius = world.serverConfig_.get<std::int64_t>("playerStartInitialGenRadius");
        if (!initialRadius)
            return std::unexpected(std::move(initialRadius.error()));
        generation::Scope profile(generation::Stage::SpawnRegion);
        auto const& start = world.metadata_.playerStart;
        auto tile = world_impl::environment_tile(start);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        auto region =
            world_impl::padded_tile_region(RectI(*tile, Vec2I::ceil(start)), *initialRadius);
        if (!region)
            return std::unexpected(std::move(region.error()));
        return world.generate_region(*region);
    };
    auto initialized = initialize();
    if (!initialized) {
        if (auto unloaded = persistence_.storage->unload_all(true); !unloaded)
            return unloaded;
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
        auto timing = fidelityConfig_.get<Vec2U>(NAMES[index]);
        if (!timing)
            return std::unexpected(std::move(timing.error()));
        cached = *timing;
    }
    if (timing_matches_step_(*cached))
        return (*cached)[0];
    return {};
}

bool WorldServer::timing_matches_step_(Vec2U const& timing) const {
    return (worldState_.current_step() + timing[1]) % timing[0] == 0;
}

std::expected<std::optional<std::uint64_t>, StarException>
WorldServer::processing_limit_(ProcessingLimit limitConfiguration) {
    auto index = static_cast<std::size_t>(limitConfiguration);
    auto& cached = processingLimits_[index];
    if (!cached) {
        static constexpr std::array<std::string_view,
                                    static_cast<std::size_t>(ProcessingLimit::Count)>
            NAMES{"liquidEngineBackgroundProcessingLimit", "worldStorageGenerationLevelLimit"};
        auto configured = fidelityConfig_.opt<std::uint64_t>(NAMES[index]);
        if (!configured)
            return configured;
        cached.emplace(*configured);
    }
    return *cached;
}

std::expected<WorldServer::PreparedMaterialInstallation, StarException>
WorldServer::prepare_material_installation_(ServerTile const& tile, PlaceMaterial const& placement,
                                            MaterialDatabase const& materials) const {
    PreparedMaterialInstallation prepared;
    if (placement.materialHueShift) {
        prepared.hue = *placement.materialHueShift;
    } else {
        auto hue = worldState_.worldTemplate->biome_material_hue_shift(tile.blockBiomeIndex,
                                                                       placement.material);
        if (!hue)
            return std::unexpected(std::move(hue.error()));
        prepared.hue = *hue;
    }

    if (placement.layer == TileLayer::Foreground) {
        if (placement.collisionOverride != TileCollisionOverride::None) {
            prepared.collision = collision_kind_from_override(placement.collisionOverride);
        } else {
            auto collision = materials.material_collision_kind(placement.material);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            prepared.collision = *collision;
        }
        auto blocksLiquid = materials.blocks_liquid_flow(placement.material);
        if (!blocksLiquid)
            return std::unexpected(std::move(blocksLiquid.error()));
        prepared.blocksLiquid = *blocksLiquid;
    }
    return prepared;
}

void WorldServer::install_material_(ServerTile& tile, Vec2I const& pos,
                                    PlaceMaterial const& placement,
                                    PreparedMaterialInstallation const& prepared) {
    if (placement.layer == TileLayer::Background) {
        tile.background = placement.material;
        tile.backgroundHueShift = prepared.hue;
        tile.backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
        if (tile.background == EMPTY_MATERIAL_ID) {
            tile.backgroundMod = NO_MOD_ID;
        } else if (tile.liquid.source) {
            tile.liquid.pressure = 1.0f;
            tile.liquid.source = false;
        }
    } else {
        tile.foreground = placement.material;
        tile.foregroundHueShift = prepared.hue;
        tile.foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
        if (tile.update_collision(prepared.collision))
            world_impl::invalidate_collision_cache(*worldState_.tiles,
                                                   RectI::with_size(pos, {1, 1}));
        if (tile.foreground == EMPTY_MATERIAL_ID)
            tile.foregroundMod = NO_MOD_ID;
        if (prepared.blocksLiquid)
            tile.liquid = {};
    }
    tile.dungeonId = CONSTRUCTION_DUNGEON_ID;
}

std::expected<TileModificationList, StarException> WorldServer::do_apply_tile_modifications_(
    ContentSnapshot const& content, TileModificationList const& modificationList,
    bool allowEntityOverlap, bool ignoreTileProtection, bool updateNeighbors) {
    // Forced placement bypasses dungeon protection, not the actor's authority.
    if (!has_world_permission(WorldPermissionType::Build))
        return modificationList;
    auto materials = content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));

    auto apply = [&](Vec2I const& pos,
                     TileModification const& modification) -> std::expected<bool, StarException> {
        if (!ignoreTileProtection && is_tile_protected(pos))
            return false;

        if (std::holds_alternative<PlaceMaterial>(modification)) {
            auto const& placement = std::get<PlaceMaterial>(modification);
            bool allowTileOverlap =
                placement.collisionOverride != TileCollisionOverride::None &&
                collision_kind_from_override(placement.collisionOverride) < CollisionKind::Dynamic;
            auto allowed =
                world_impl::can_place_material(content, worldState_.entities, pos, placement.layer,
                                               placement.material, allowEntityOverlap,
                                               allowTileOverlap, tileGetterFunction_);
            if (!allowed)
                return allowed;
            if (!*allowed)
                return false;

            auto tile = worldState_.tiles->modify_tile(pos);
            if (!tile)
                return false;
            auto prepared = prepare_material_installation_(tile->get(), placement, **materials);
            if (!prepared)
                return std::unexpected(std::move(prepared.error()));
            install_material_(tile->get(), pos, placement, *prepared);

            if (updateNeighbors) {
                if (auto checked = check_entity_breaks_(RectF::with_size(Vec2F(pos), Vec2F(1, 1)));
                    !checked)
                    return std::unexpected(std::move(checked.error()));
                liquidEngine_->visit_location(pos);
                fallingBlocksAgent_->visit_location(pos);
            }
        } else if (std::holds_alternative<PlaceMod>(modification)) {
            auto const& placement = std::get<PlaceMod>(modification);
            auto allowed = world_impl::can_place_mod(content, pos, placement.layer, placement.mod,
                                                     tileGetterFunction_);
            if (!allowed)
                return allowed;
            if (!*allowed)
                return false;

            auto tile = worldState_.tiles->modify_tile(pos);
            if (!tile)
                return false;
            auto& target = tile->get();
            MaterialHue hue;
            if (placement.modHueShift) {
                hue = *placement.modHueShift;
            } else {
                auto naturalHue =
                    worldState_.worldTemplate->biome_mod_hue_shift(target.blockBiomeIndex,
                                                                   placement.mod);
                if (!naturalHue)
                    return std::unexpected(std::move(naturalHue.error()));
                hue = *naturalHue;
            }
            if (placement.layer == TileLayer::Background) {
                target.backgroundMod = placement.mod;
                target.backgroundModHueShift = hue;
            } else {
                target.foregroundMod = placement.mod;
                target.foregroundModHueShift = hue;
            }
            liquidEngine_->visit_location(pos);
        } else if (std::holds_alternative<PlaceMaterialColor>(modification)) {
            auto const& placement = std::get<PlaceMaterialColor>(modification);
            auto tile = worldState_.tiles->modify_tile(pos);
            if (!tile)
                return false;
            auto& target = tile->get();
            bool foreground = placement.layer == TileLayer::Foreground;
            auto& hue = foreground ? target.foregroundHueShift : target.backgroundHueShift;
            auto& color =
                foreground ? target.foregroundColorVariant : target.backgroundColorVariant;
            if (hue == 0 && color == placement.color)
                return false;
            auto multiColor = (*materials)->is_multi_color(target.material(placement.layer));
            if (!multiColor)
                return multiColor;
            if (hue == 0 && !*multiColor)
                return false;
            hue = 0;
            if (*multiColor)
                color = placement.color;
        } else if (std::holds_alternative<PlaceLiquid>(modification)) {
            auto const& placement = std::get<PlaceLiquid>(modification);
            auto liquids = content.get<LiquidsDatabase>();
            if (!liquids)
                return std::unexpected(std::move(liquids.error()));
            if (!(*liquids)->is_valid_liquid_id(placement.liquid)) {
                if (auto warned =
                        services().logger.warn("WorldServer: rejected PlaceLiquid with invalid "
                                               "liquid id {} at ({}, {})",
                                               static_cast<int>(placement.liquid), pos[0], pos[1]);
                    !warned)
                    return std::unexpected(std::move(warned.error()));
                return false;
            }
            auto tile = worldState_.tiles->modify_tile(pos);
            if (!tile)
                return false;
            auto modified = modify_liquid_(tile->get(), pos, placement.liquid,
                                           placement.liquidLevel, true, **materials);
            if (!modified)
                return std::unexpected(std::move(modified.error()));
            if (*modified != LiquidModificationResult::Applied)
                return false;
            liquidEngine_->visit_location(pos);
            fallingBlocksAgent_->visit_location(pos);
            return true;
        } else {
            return false;
        }

        replication_.queue_tile(*worldState_.tiles, pos);
        return true;
    };

    // Leading refusals are already contiguous in the input. Copy that range
    // once instead of growing a retry buffer for every unsupported tile.
    auto current = modificationList.begin();
    auto const end = modificationList.end();
    for (; current != end; ++current) {
        auto applied = apply(current->first, current->second);
        if (!applied)
            return std::unexpected(std::move(applied.error()));
        if (*applied)
            break;
    }
    if (current == end)
        return modificationList;

    TileModificationList unapplied(modificationList.begin(), current);
    for (++current; current != end; ++current) {
        auto applied = apply(current->first, current->second);
        if (!applied)
            return std::unexpected(std::move(applied.error()));
        if (!*applied)
            unapplied.push_back(*current);
    }

    // A successful write can provide support for subsequent attempts. Compact
    // each complete pass in place, preserving the order of the remaining work.
    while (!unapplied.empty()) {
        auto next = unapplied.begin();
        for (auto current = unapplied.begin(); current != unapplied.end(); ++current) {
            auto applied = apply(current->first, current->second);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
            if (!*applied) {
                if (next != current)
                    *next = std::move(*current);
                ++next;
            }
        }
        if (next == unapplied.end())
            break;
        unapplied.erase(next, unapplied.end());
    }
    return unapplied;
}

std::expected<void, StarException>
WorldServer::update_tile_entity_tiles(TileEntity& entity, bool removing, bool checkBreaks) {
    // This method of updating tile entity collision only works if each tile
    // entity's collision spaces are a subset of their normal spaces, and thus no
    // two tile entities can have collision spaces that overlap.
    // NOTE: Some entities may violate this; it's an odd thing to rely on policy
    // for and maybe we shouldn't allow tile entity configurations to specify
    // material spaces outside of their spaces

    auto& map = *worldState_.entities;
    auto handle = map.handle(entity.entity_id());
    auto activity = map.registry().get<TileEntity::Activity>(handle);
    if (activity && !map.matches(handle, entity))
        activity.reset();
    if (!removing && activity && !activity->get().pending())
        return {};

    auto const version = entity.geometry_.version();
    auto const origin = entity.tile_position();
    auto& applied = entity.footprint_;
    bool const adding = !applied && !removing;
    if (removing && !applied)
        return {};
    auto newMaterials = removing ? List<MaterialSpace>{} : entity.material_spaces();
    auto newRoots = removing || entity.ephemeral() ? List<Vec2I>{} : entity.roots();
    if (!applied)
        applied.emplace(origin, List<MaterialSpace>{}, List<Vec2I>{});
    auto& spaces = *applied;
    if (!removing && spaces.origin == origin && spaces.materials == newMaterials &&
        spaces.roots == newRoots) {
        if (activity)
            (void)entity.geometry_.acknowledge(activity->get().published, version);
        return {};
    }
    if (activity)
        activity->get().published.invalidate();

    // Adding an entity has no old footprint to remove. On rejection, restore
    // only the fields this operation wrote, including preexisting terrain.
    struct PreviousTile {
        Vec2I position;
        MaterialId foreground;
        ModId mod;
        std::optional<Vec2I> rootSource;
        CollisionKind objectCollision;
    };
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
            if (auto tile = worldState_.tiles->modify_tile(previous.position)) {
                tile->get().foreground = previous.foreground;
                tile->get().foregroundMod = previous.mod;
                tile->get().rootSource = previous.rootSource;
                if (tile->get().update_object_collision(previous.objectCollision)) {
                    liquidEngine_->visit_location(previous.position);
                    fallingBlocksAgent_->visit_location(previous.position);
                    world_impl::invalidate_collision_cache(*worldState_.tiles,
                                                           RectI::with_size(previous.position,
                                                                            {1, 1}));
                }
            }
        }
        applied.reset();
    });

    auto materialDatabaseResult = services().content.get<MaterialDatabase>();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto materialDatabase = std::move(*materialDatabaseResult);

    // remove all old roots
    for (auto const& rootPos : spaces.roots) {
        if (auto tile = worldState_.tiles->modify_tile(rootPos + spaces.origin))
            tile->get().rootSource = {};
    }

    // remove all old material spaces
    for (auto const& materialSpace : spaces.materials) {
        Vec2I pos = materialSpace.space + spaces.origin;

        auto tile = worldState_.tiles->modify_tile(pos);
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
                world_impl::invalidate_collision_cache(*worldState_.tiles,
                                                       RectI::with_size(pos, {1, 1}));
            }
            if (updatedTile)
                replication_.queue_tile(*worldState_.tiles, pos);
        }
    }

    bool complete = true;
    if (removing) {
        applied.reset();
    } else {
        // Compact the owned input in place. Only installed cells can be removed
        // later; missing sectors leave the registration pending for another turn.
        spaces.origin = origin;
        std::size_t installed = 0;
        for (auto const& materialSpace : newMaterials) {
            Vec2I pos = materialSpace.space + origin;

            bool updatedTile = false;
            bool collisionChanged = false;
            auto tile = worldState_.tiles->modify_tile(pos);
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
                    tile->get().rootSource = origin;
                newMaterials[installed++] = materialSpace;
                collisionChanged = tile->get().update_object_collision(*kind);
                updatedTile |= collisionChanged;
            }
            if (collisionChanged) {
                liquidEngine_->visit_location(pos);
                fallingBlocksAgent_->visit_location(pos);
                world_impl::invalidate_collision_cache(*worldState_.tiles,
                                                       RectI::with_size(pos, {1, 1}));
            }
            if (updatedTile)
                replication_.queue_tile(*worldState_.tiles, pos);
        }
        complete = installed == newMaterials.size();
        newMaterials.resize(installed);
        spaces.materials = std::move(newMaterials);

        installed = 0;
        for (auto const& rootPos : newRoots) {
            Vec2I const pos = rootPos + origin;
            if (auto tile = worldState_.tiles->modify_tile(pos)) {
                rememberTile(pos, tile->get());
                tile->get().rootSource = origin;
                newRoots[installed++] = rootPos;
            }
        }
        complete &= installed == newRoots.size();
        newRoots.resize(installed);
        spaces.roots = std::move(newRoots);
    }

    // check whether we've broken any other nearby entities
    if (checkBreaks) {
        if (auto result =
                check_entity_breaks_(entity.meta_bound_box().translated(entity.position()));
            !result)
            return result;
    }
    if (!removing && complete && activity)
        if (auto current = map.registry().get<TileEntity::Activity>(handle))
            (void)entity.geometry_.acknowledge(current->get().published, version);
    rollback.release();
    return {};
}

ConnectionId WorldServer::connection() const {
    return worldState_.connection();
}

std::expected<bool, StarException> WorldServer::signal_region(RectI const& region) {
    return persistence_.signal_region(region, generatingDungeon_);
}

std::expected<void, StarException> WorldServer::generate_region(RectI const& region) {
    auto binding = services().content.pin();
    return persistence_.generate_region(region);
}

std::expected<bool, StarException> WorldServer::region_active(RectI const& region) {
    return persistence_.region_active(region);
}

std::shared_ptr<WorldServer::ScriptComponent>
WorldServer::script_context(String const& contextName) {
    return scripts_.find(contextName);
}

std::expected<RpcPromise<Vec2I>, StarException>
WorldServer::enqueue_placement(List<BiomeItemDistribution> distributions,
                               std::optional<DungeonId> id) {
    if (!has_world_permission(WorldPermissionType::Build))
        return RpcPromise<Vec2I>::make_failed("Build permission denied");
    return persistence_.storage->enqueue_placement(std::move(distributions), id);
}

std::expected<std::reference_wrapper<ServerTile const>, StarException>
WorldServer::get_server_tile(Vec2I const& position, bool withSignal) {
    if (withSignal) {
        if (auto checked = signal_region(RectI::with_size(position, {1, 1})); !checked)
            return std::unexpected(std::move(checked.error()));
    }

    return std::cref(worldState_.tiles->tile(position));
}

std::expected<std::optional<std::reference_wrapper<ServerTile>>, StarException>
WorldServer::modify_server_tile(Vec2I const& position, bool withSignal) {
    if (!has_world_permission(WorldPermissionType::Build))
        return std::nullopt;
    if (withSignal) {
        if (auto checked = signal_region(RectI::with_size(position, {1, 1})); !checked)
            return std::unexpected(std::move(checked.error()));
    }

    auto tile = worldState_.tiles->modify_tile(position);
    if (tile) {
        // A mutable borrow escapes here, so invalidate before the unknown edit.
        world_impl::invalidate_collision_cache(*worldState_.tiles,
                                               RectI::with_size(position, {1, 1}));
        liquidEngine_->visit_location(position);
        replication_.queue_tile(*worldState_.tiles, position);
    }
    return tile;
}

std::expected<EntityId, StarException> WorldServer::load_unique_entity(String const& uniqueId) {
    return persistence_.storage->load_unique_entity(uniqueId);
}

std::shared_ptr<WorldTemplate> WorldServer::world_template() const {
    return worldState_.worldTemplate;
}

std::shared_ptr<Sky> WorldServer::sky() const {
    return worldState_.sky;
}

std::expected<WorldServer::LiquidModificationResult, StarException>
WorldServer::modify_liquid_(ServerTile& tile, Vec2I const& pos, LiquidId liquid, float quantity,
                            bool additive, MaterialDatabase const& materials) {
    if (tile.foreground != EMPTY_MATERIAL_ID) {
        auto collision = materials.material_collision_kind(tile.foreground);
        if (!collision)
            return std::unexpected(std::move(collision.error()));
        if (is_solid_colliding(*collision))
            return LiquidModificationResult::Blocked;
    }
    if (tile.liquid.source && tile.liquid.liquid != liquid)
        return LiquidModificationResult::ProtectedSource;
    if (additive && liquid == tile.liquid.liquid)
        quantity += tile.liquid.level;

    update_liquid_(tile, pos, liquid, quantity, tile.liquid.pressure);
    return LiquidModificationResult::Applied;
}

void WorldServer::update_liquid_(ServerTile& tile, Vec2I const& pos, LiquidId liquid, float level,
                                 float pressure) {
    if (liquid == EMPTY_LIQUID_ID)
        level = 0;
    if (tile.liquid.update(liquid, level, pressure))
        replication_.queue_liquid(*worldState_.tiles, pos);
}

std::expected<void, StarException> WorldServer::modify_liquid(Vec2I const& pos, LiquidId liquid,
                                                              float quantity, bool additive) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    if (auto tile = worldState_.tiles->modify_tile(pos)) {
        auto materials = services().content.get<MaterialDatabase>();
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        auto modified = modify_liquid_(tile->get(), pos, liquid, quantity, additive, **materials);
        if (!modified)
            return std::unexpected(std::move(modified.error()));
        if (*modified != LiquidModificationResult::Blocked)
            liquidEngine_->visit_location(pos);
    }
    return {};
}

std::expected<void, StarException> WorldServer::set_liquid(Vec2I const& pos, LiquidId liquid,
                                                           float level, float pressure) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    if (auto tile = worldState_.tiles->modify_tile(pos))
        update_liquid_(tile->get(), pos, liquid, level, pressure);
    return {};
}

std::expected<List<ItemDescriptor>, StarException>
WorldServer::destroy_block(TileLayer layer, Vec2I const& pos, bool genItems, bool destroyModFirst,
                           bool updateNeighbors) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    auto materialDatabaseResult = services().content.get<MaterialDatabase>();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto materialDatabase = std::move(*materialDatabaseResult);

    auto tile = worldState_.tiles->modify_tile(pos);
    if (!tile)
        return {};

    List<ItemDescriptor> drops;

    if (layer == TileLayer::Background) {
        bool removeModOnly =
            static_cast<bool>(is_real_mod(tile->get().backgroundMod) && destroyModFirst);
        if (removeModOnly) {
            auto breaksWithTile = materialDatabase->mod_breaks_with_tile(tile->get().backgroundMod);
            if (!breaksWithTile)
                return std::unexpected(std::move(breaksWithTile.error()));
            removeModOnly = static_cast<bool>(!*breaksWithTile);
        }
        if (removeModOnly) {
            if (genItems) {
                auto modDrop = materialDatabase->mod_item_drop(tile->get().backgroundMod);
                if (!modDrop)
                    return std::unexpected(std::move(modDrop.error()));
                if (auto drop = std::move(*modDrop))
                    drops.push_back(drop);
            }
            tile->get().backgroundMod = NO_MOD_ID;
        } else {
            if (genItems) {
                auto materialDrop = materialDatabase->material_item_drop(tile->get().background);
                if (!materialDrop)
                    return std::unexpected(std::move(materialDrop.error()));
                if (auto drop = std::move(*materialDrop))
                    drops.push_back(drop);
                auto modDrop = materialDatabase->mod_item_drop(tile->get().backgroundMod);
                if (!modDrop)
                    return std::unexpected(std::move(modDrop.error()));
                if (auto drop = std::move(*modDrop))
                    drops.push_back(drop);
            }
            tile->get().background = EMPTY_MATERIAL_ID;
            tile->get().backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            tile->get().backgroundHueShift = 0;
            tile->get().backgroundMod = NO_MOD_ID;
        }

        tile->get().backgroundDamage.reset();
    } else {
        bool removeModOnly =
            static_cast<bool>(is_real_mod(tile->get().foregroundMod) && destroyModFirst);
        if (removeModOnly) {
            auto breaksWithTile = materialDatabase->mod_breaks_with_tile(tile->get().foregroundMod);
            if (!breaksWithTile)
                return std::unexpected(std::move(breaksWithTile.error()));
            removeModOnly = static_cast<bool>(!*breaksWithTile);
        }
        if (removeModOnly) {
            if (genItems) {
                auto modDrop = materialDatabase->mod_item_drop(tile->get().foregroundMod);
                if (!modDrop)
                    return std::unexpected(std::move(modDrop.error()));
                if (auto drop = std::move(*modDrop))
                    drops.push_back(drop);
            }
            tile->get().foregroundMod = NO_MOD_ID;
        } else {
            if (genItems) {
                auto materialDrop = materialDatabase->material_item_drop(tile->get().foreground);
                if (!materialDrop)
                    return std::unexpected(std::move(materialDrop.error()));
                if (auto drop = std::move(*materialDrop))
                    drops.push_back(drop);
                auto modDrop = materialDatabase->mod_item_drop(tile->get().foregroundMod);
                if (!modDrop)
                    return std::unexpected(std::move(modDrop.error()));
                if (auto drop = std::move(*modDrop))
                    drops.push_back(drop);
            }
            tile->get().foreground = EMPTY_MATERIAL_ID;
            tile->get().foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            tile->get().foregroundHueShift = 0;
            tile->get().foregroundMod = NO_MOD_ID;
            if (tile->get().update_collision(CollisionKind::None))
                world_impl::invalidate_collision_cache(*worldState_.tiles,
                                                       RectI::with_size(pos, {1, 1}));
        }

        tile->get().foregroundDamage.reset();
    }
    if (!lethalOrigins_.empty())
        lethalOrigins_.remove(std::pair{worldState_.geometry().xwrap(pos), layer});

    if (tile->get().background == EMPTY_MATERIAL_ID &&
        tile->get().foreground == EMPTY_MATERIAL_ID) {
        auto blockInfoResult = worldState_.worldTemplate->block_info(pos[0], pos[1]);
        if (!blockInfoResult)
            return std::unexpected(std::move(blockInfoResult.error()));
        auto blockInfo = *blockInfoResult;
        if (blockInfo.oceanLiquid != EMPTY_LIQUID_ID && !blockInfo.encloseLiquids &&
            pos[1] < blockInfo.oceanLiquidLevel)
            tile->get().liquid =
                LiquidStore::endless(blockInfo.oceanLiquid,
                                     static_cast<float>(std::int64_t{blockInfo.oceanLiquidLevel} -
                                                        pos[1]));
    }

    tile->get().dungeonId = DESTROYED_BLOCK_DUNGEON_ID;

    if (updateNeighbors) {
        if (auto result = check_entity_breaks_(RectF::with_size(Vec2F(pos), Vec2F(1, 1))); !result)
            return std::unexpected(std::move(result.error()));
        liquidEngine_->visit_location(pos);
        fallingBlocksAgent_->visit_location(pos);
    }
    replication_.queue_tile(*worldState_.tiles, pos);
    replication_.queue_tile_damage(*worldState_.tiles, pos, layer);

    return drops;
}

std::expected<void, StarException> WorldServer::sync() {
    auto binding = services().content.pin();
    return persistence_.sync(*this, binding.snapshot());
}

std::expected<void, StarException> WorldServer::unload_all(bool force) {
    return persistence_.storage->unload_all(force);
}

std::expected<WorldChunks, StarException> WorldServer::read_chunks() {
    auto binding = services().content.pin();
    return persistence_.read_chunks(*this, binding.snapshot());
}

std::expected<void, StarException>
WorldServer::update_damaged_blocks_(ContentSnapshot const& content, float dt) {
    auto materials = content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));

    auto recoverDamage = [&catalog = **materials,
                          dt](MaterialId material, ModId mod,
                              TileDamageStatus& damage) -> std::expected<void, StarException> {
        if (!is_real_material(material)) {
            damage.reset();
            return {};
        }
        std::optional<TileDamageParameters> combined;
        auto parameters = world_impl::tile_damage_parameters(catalog, material, mod,
                                                             damage.damage_type(), combined);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        damage.recover(parameters->get(), dt);
        return {};
    };

    // Each wrapped position occurs once. Destruction can run scripts, change other
    // tiles and spawn drops, so it is a barrier, never part of a recovery batch.
    auto positions = damagedBlocks_.values();
    auto batches = root().simulation_batches().shared_world();
    constexpr std::size_t GRAIN = 128;
    // Nested destruction callbacks can start another tick. Lease the capacity,
    // never the live scratch contents, across owner commits.
    auto repairs = std::exchange(repairScratch_, {});
    auto recycle = make_scope_exit([&] {
        repairs.clear();
        if (repairs.capacity() > repairScratch_.capacity())
            repairScratch_.swap(repairs);
    });
    std::size_t cursor = 0;
    std::size_t nextBatch = 0;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        if (i == nextBatch && batches.parallel(positions.size() - i, GRAIN)) {
            cursor = 0;
            repairs.clear();
            for (; nextBatch < positions.size(); ++nextBatch) {
                auto loaded = worldState_.tiles->modify_tile(positions[nextBatch]);
                if (!loaded)
                    continue;
                auto const& source = loaded->get();
                if (source.foregroundDamage.dead() || source.backgroundDamage.dead()) {
                    ++nextBatch;  // Both layers of this tile must use live state.
                    break;
                }
                if (repairs.empty())
                    repairs.reserve(std::min<std::size_t>(positions.size() - i, 1024));
                if (source.foregroundDamage.damaged())
                    repairs.push_back(
                        {source.foreground, source.foregroundMod, source.foregroundDamage});
                if (source.backgroundDamage.damaged())
                    repairs.push_back(
                        {source.background, source.backgroundMod, source.backgroundDamage});
            }
            auto compute = [&](std::size_t begin, std::size_t end,
                               std::size_t) -> std::expected<void, StarException> {
                for (auto j = begin; j < end; ++j) {
                    auto& repair = repairs[j];
                    auto result = recoverDamage(repair.material, repair.mod, *repair.status);
                    if (!result) {
                        // Commit the valid prefix, including a successful foreground
                        // when only the background failed, in the owner loop below.
                        repair.status = std::unexpected(std::move(result.error()));
                        break;
                    }
                }
                return {};
            };
            if (auto computed = batches.run(repairs.size(), GRAIN, compute); !computed)
                return computed;
        }

        auto pos = positions[i];
        auto tile = worldState_.tiles->modify_tile(pos);
        if (!tile) {
            damagedBlocks_.remove(pos);
            if (!lethalOrigins_.empty()) {
                lethalOrigins_.remove(std::pair{pos, TileLayer::Foreground});
                lethalOrigins_.remove(std::pair{pos, TileLayer::Background});
            }
            continue;
        }

        for (auto layer : {TileLayer::Foreground, TileLayer::Background}) {
            auto& damage = layer == TileLayer::Foreground ? tile->get().foregroundDamage
                                                          : tile->get().backgroundDamage;
            if (damage.dead()) {
                // destroy_block clears the pending hit before invoking scripts.
                // Hold a copy through re-entry and publication of all item drops.
                auto origin = lethalOrigins_.find_ref(std::pair{pos, layer});
                OperationScope operation(*this, origin ? origin->get() : OperationOrigin{});
                if (origin && !has_world_permission(WorldPermissionType::Build)) {
                    // The connection may have left or lost Build between the
                    // lethal hit and this tick. Don't leave a retryable dead tile.
                    lethalOrigins_.remove(std::pair{pos, layer});
                    damage.reset();
                    replication_.queue_tile_damage(*worldState_.tiles, pos, layer);
                    continue;
                }
                auto drops = destroy_block(layer, pos, damage.harvested(),
                                           !tile_damage_is_penetrating(damage.damage_type()), true);
                if (!drops)
                    return std::unexpected(std::move(drops.error()));
                auto const dropPosition = center_of_tile(pos);
                for (auto const& drop : *drops) {
                    auto item = ItemDrop::create_randomized_drop(root(), drop, dropPosition);
                    if (!item)
                        return std::unexpected(std::move(item.error()));
                    if (auto added = add_entity(std::move(*item), NULL_ENTITY_ID); !added)
                        return added;
                }
            } else if (damage.damaged()) {
                if (cursor < repairs.size()) {
                    auto& status = repairs[cursor++].status;
                    if (!status)
                        return std::unexpected(std::move(status.error()));
                    damage = *status;
                } else if (auto result = recoverDamage(tile->get().material(layer),
                                                       tile->get().mod(layer), damage);
                           !result) {
                    return result;
                }
                replication_.queue_tile_damage(*worldState_.tiles, pos, layer);
            }
        }

        if (tile->get().backgroundDamage.healthy() && tile->get().foregroundDamage.healthy())
            damagedBlocks_.remove(pos);
    }
    return {};
}

std::expected<void, StarException> WorldServer::check_entity_breaks_(RectF const& rect) {
    auto tileEntities = worldState_.entities->query<TileEntity>(rect);
    if (!tileEntities)
        return std::unexpected(std::move(tileEntities.error()));
    for (auto const& tileEntity : std::move(*tileEntities)) {
        auto broken = tileEntity->check_broken();
        if (!broken)
            return std::unexpected(
                with_entity_context(std::move(broken.error()), *tileEntity, "checkBroken"));
    }
    return {};
}

std::expected<void, StarException> WorldServer::remove_entity(EntityId entityId, bool andDie) {
    auto binding = services().content.pin();
    return commit_removal_(worldState_.entities->handle(entityId), andDie);
}

std::expected<void, StarException> WorldServer::discard_replica_(EntityHandle handle) {
    for (auto const& entry : replication_.clients)
        entry.second->forget_replica(handle.id);
    return commit_removal_(handle, false);
}

std::expected<void, StarException> WorldServer::commit_removal_(EntityHandle handle, bool andDie) {
    auto& map = *worldState_.entities;
    auto entity = map.resolve(handle);
    if (!entity)
        return {};
    auto tile = as_ref<TileEntity>(*entity);
    if (tile && !has_world_permission(WorldPermissionType::Build))
        return {};

    // Claim only this registration. A die hook may synchronously retire other
    // entities, but the owner must stay live until its own drops are published.
    enum class Retirement { Pending, Committing, Destroyed };
    auto& registry = map.registry();
    auto component = registry.ensure<Retirement>(handle, Retirement::Pending);
    if (!component)
        return std::unexpected(std::move(component.error()));
    auto stage = std::exchange(component->get(), Retirement::Committing);
    if (stage == Retirement::Committing)
        return {};
    auto release = make_scope_exit([&] {
        // A nested removal can relocate the pool. Only failures leave a live
        // registration; resume a failed destroy, never replay it for a net retry.
        if (registry.contains(handle))
            registry.get<Retirement>(handle)->get() = stage;
    });

    if (tile) {
        if (auto removed = update_tile_entity_tiles(tile->get(), true, true); !removed)
            return std::unexpected(
                with_entity_context(std::move(removed.error()), *entity, "remove"));
        if (!registry.contains(handle))
            return {};
    }

    if (andDie && stage != Retirement::Destroyed) {
        EntityTraceScope trace(*entity, "destroy");
        if (auto destroyed = entity->destroy(std::nullopt); !destroyed)
            return std::unexpected(
                with_entity_context(std::move(destroyed.error()), *entity, "destroy"));
        stage = Retirement::Destroyed;
        if (!registry.contains(handle))
            return {};
    }

    if (auto retired = replication_.retire_entity(*entity, stage == Retirement::Destroyed);
        !retired)
        return std::unexpected(
            with_entity_context(std::move(retired.error()), *entity, "finalNetState"));

    if (!map.remove_entity(handle))
        return {};
    return uninit_entity_with_context(*entity);
}

std::expected<float, StarException> WorldServer::wind_level(Vec2F const& pos) const {
    auto weather = weather_at_(pos);
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    return world_impl::wind_level(worldState_.tiles, pos, (*weather)->wind());
}

std::expected<float, StarException> WorldServer::light_level(Vec2F const& pos) const {
    return world_impl::light_level(services().content.capture(), worldState_.tiles,
                                   worldState_.entities, worldState_.geometry(),
                                   worldState_.worldTemplate, worldState_.sky,
                                   lightIntensityCalculator_, pos);
}

std::expected<void, StarException>
WorldServer::set_dungeon_breathable(DungeonId dungeonId, std::optional<bool> breathable) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    std::optional<bool> current = metadata_.dungeonIdBreathable.maybe(dungeonId);
    if (breathable != current) {
        if (breathable)
            metadata_.dungeonIdBreathable[dungeonId] = *breathable;
        else {
            metadata_.dungeonIdBreathable.remove(dungeonId);
        }

        for (auto const& p : replication_.clients)
            p.second->outgoingPackets.push_back(
                std::make_shared<SetDungeonBreathablePacket>(dungeonId, breathable));
    }
    return {};
}

std::expected<bool, StarException> WorldServer::breathable(Vec2F const& pos) const {
    return world_impl::breathable(*this, worldState_.tiles, metadata_.dungeonIdBreathable,
                                  worldState_.worldTemplate, pos);
}

std::expected<float, StarException> WorldServer::threat_level() const {
    return worldState_.worldTemplate->threat_level();
}

std::expected<StringList, StarException>
WorldServer::environment_status_effects(Vec2F const& pos) const {
    auto tile = world_impl::environment_tile(pos);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    return worldState_.worldTemplate->environment_status_effects(tile->x(), tile->y());
}

std::expected<StringList, StarException>
WorldServer::weather_status_effects(Vec2F const& pos) const {
    auto weatherResult = weather_at_(pos);
    if (!weatherResult)
        return std::unexpected(std::move(weatherResult.error()));
    auto weather = std::move(*weatherResult);
    if (!weather->status_effects().empty()) {
        auto exposed = exposed_to_weather(pos);
        if (!exposed)
            return std::unexpected(std::move(exposed.error()));
        if (*exposed)
            return weather->status_effects();
    }

    return {};
}

std::expected<bool, StarException> WorldServer::exposed_to_weather(Vec2F const& pos) const {
    auto tile = world_impl::environment_tile(pos);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    auto weatherLayer = worldState_.worldTemplate->weather_layer_at(*tile);
    if (!weatherLayer)
        return std::unexpected(std::move(weatherLayer.error()));
    auto layer = *weatherLayer;
    std::optional<std::reference_wrapper<WorldTemplate::WeatherDomain const>> domain;
    if (layer && layer->get().domain) {
        auto domainResult = worldState_.worldTemplate->weather_domain(*layer->get().domain);
        if (!domainResult)
            return std::unexpected(std::move(domainResult.error()));
        domain = *domainResult;
    }
    if (domain && pos[1] > static_cast<float>(domain->get().effectsMinHeight) &&
        liquid_level(*tile).liquid == EMPTY_LIQUID_ID) {
        auto assetsResult = services().content.get<Assets>();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto rayDistance = assets->json_as<float>("/weather.config:weatherRayCheckDistance");
        if (!rayDistance)
            return std::unexpected(std::move(rayDistance.error()));
        float weatherRayCheckDistance = *rayDistance;
        auto rayWindInfluence =
            assets->json_as<float>("/weather.config:weatherRayCheckWindInfluence");
        if (!rayWindInfluence)
            return std::unexpected(std::move(rayWindInfluence.error()));
        float weatherRayCheckWindInfluence = *rayWindInfluence;

        auto weatherResult = weather_at_(pos);
        if (!weatherResult)
            return std::unexpected(std::move(weatherResult.error()));
        auto offset =
            Vec2F(-(*weatherResult)->wind() * weatherRayCheckWindInfluence, weatherRayCheckDistance)
                .normalized() *
            weatherRayCheckDistance;

        return !line_collision({pos, pos + offset});
    }

    return false;
}

std::expected<std::optional<String>, StarException>
WorldServer::active_weather(Vec2F const& pos) const {
    auto weatherResult = weather_at_(pos);
    if (!weatherResult)
        return std::unexpected(std::move(weatherResult.error()));
    return (*weatherResult)->active_weather();
}

std::expected<bool, StarException> WorldServer::is_underground(Vec2F const& pos) const {
    return worldState_.worldTemplate->underground_level() >= pos[1];
}

std::expected<bool, StarException> WorldServer::disable_death_drops() const {
    if (worldState_.worldTemplate->world_parameters())
        return worldState_.worldTemplate->world_parameters()->disableDeathDrops;
    return false;
}

std::expected<void, StarException>
WorldServer::for_each_physics_candidate(RectF const& bounds, EntityCallback callback) const {
    return worldState_.entities->for_each_entity(bounds, callback, EntityMap::Capability::Physics);
}

std::span<PhysicsForceRegion const> WorldServer::force_regions() const {
    return forceRegions_;
}

std::expected<Json, StarException> WorldServer::get_property(String const& propertyName,
                                                             Json const& def) const {
    return metadata_.worldProperties.value(propertyName, def);
}

std::expected<void, StarException> WorldServer::set_property(String const& propertyName,
                                                             Json const& property) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    // Kae: Properties set to null (nil from Lua) should be erased instead of lingering around
    auto entry = metadata_.worldProperties.find(propertyName);
    bool missing = entry == metadata_.worldProperties.end();
    if (missing ? !property.is_null() : property != entry->second) {
        if (missing)
            metadata_.worldProperties.emplace(propertyName, property);
        else if (property.is_null())
            metadata_.worldProperties.erase(entry);
        else {
            entry->second = property;
        }
        for (auto const& pair : replication_.clients)
            pair.second->outgoingPackets.push_back(std::make_shared<UpdateWorldPropertiesPacket>(
                JsonObject{{propertyName, property}}));
    }
    auto listener = worldPropertyListeners_.find(propertyName);
    if (listener != worldPropertyListeners_.end()) {
        if (!listener->second)
            return std::unexpected(WorldServerException("Empty world property listener"));
        if (auto result = listener->second(property); !result)
            return result;
    }
    return {};
}

std::expected<Json, StarException> WorldServer::mod_data(String const& key, Json const& def) {
    return persistence_.storage->mod_data(key, def);
}

std::expected<bool, StarException> WorldServer::set_mod_data(String const& key, Json const& value) {
    if (!has_world_permission(WorldPermissionType::Build))
        return false;
    if (auto stored = persistence_.storage->set_mod_data(key, value); !stored)
        return std::unexpected(std::move(stored.error()));
    return true;
}

void WorldServer::timer(float delay, WorldAction worldAction) {
    simulation_.schedule(delay, trace_timer(std::move(worldAction)));
}

std::expected<void, StarException> WorldServer::start_flying_sky(bool enterHyperspace,
                                                                 bool startInWarp, Json settings) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    return worldState_.sky->start_flying(enterHyperspace, startInWarp, std::move(settings));
}

std::expected<void, StarException>
WorldServer::stop_flying_sky_at(SkyParameters const& destination) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    if (auto result = worldState_.sky->stop_flying_at(destination); !result)
        return result;
    worldState_.sky->set_type(SkyType::Orbital);
    return {};
}

std::expected<void, StarException> WorldServer::set_orbital_sky(SkyParameters const& destination) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    if (auto result = worldState_.sky->jump_to(destination); !result)
        return result;
    worldState_.sky->set_type(SkyType::Orbital);
    return {};
}

double WorldServer::epoch_time() const {
    return worldState_.sky->epoch_time();
}

std::uint32_t WorldServer::day() const {
    return worldState_.sky->day();
}

float WorldServer::day_length() const {
    return worldState_.sky->day_length();
}

float WorldServer::time_of_day() const {
    return worldState_.sky->time_of_day();
}

std::shared_ptr<LuaRoot> WorldServer::lua_root() {
    return scripts_.lua;
}

std::expected<StringMap<LuaCallbacks>, StarException> WorldServer::lua_thread_callbacks() const {
    return scripts_.callbacks;
}

std::expected<RpcPromise<Vec2F>, StarException>
WorldServer::find_unique_entity(String const& uniqueId) {
    auto location = persistence_.storage->find_unique_entity(uniqueId);
    if (!location)
        return std::unexpected(std::move(location.error()));
    if (auto pos = *location)
        return RpcPromise<Vec2F>::make_fulfilled(*pos);
    else {
        return RpcPromise<Vec2F>::make_failed("Unknown entity");
    }
}

std::expected<RpcPromise<Json>, StarException>
WorldServer::send_entity_message(std::variant<EntityId, String> const& targetId,
                                 String const& message, JsonArray const& args) {
    std::shared_ptr<Entity> entity;
    if (std::holds_alternative<EntityId>(targetId))
        entity = worldState_.entities->entity(std::get<EntityId>(targetId));
    else {
        auto loadedId = load_unique_entity(std::get<String>(targetId));
        if (!loadedId)
            return std::unexpected(std::move(loadedId.error()));
        entity = worldState_.entities->entity(*loadedId);
    }

    if (!entity) {
        return RpcPromise<Json>::make_failed("Unknown entity");
    } else if (auto denied = denied_message(*this, *entity, message, args)) {
        if (!*denied)
            return RpcPromise<Json>::make_failed(std::move(denied->error()));
        return RpcPromise<Json>::make_fulfilled(std::move(**denied));
    } else if (entity->is_master()) {
        // A native server call has no initiating entity. Do not let the target's
        // diagnostic frame supply an actor in its place.
        OperationScope operation(*this, operation_origin());
        return to_entity_message_promise(services().logger,
                                         entity->dispatch_message(SERVER_CONNECTION_ID, message,
                                                                  args));
    } else {
        auto owner = connection_for_entity(entity->entity_id());
        if (!owner)
            return RpcPromise<Json>::make_failed("Entity has no owning connection");
        auto destination = replication_.clients.value(*owner);
        if (!destination)
            return RpcPromise<Json>::make_failed("Client disconnected");
        auto [promise, keeper] = RpcPromise<Json>::make_pair();
        auto uuid = replication_.register_reply(services().random, {*owner, std::move(keeper)});
        destination->outgoingPackets.push_back(
            std::make_shared<EntityMessagePacket>(entity->entity_id(), message, args, uuid));
        return promise;
    }
}

void WorldServer::set_player_start(Vec2F const& startPosition, bool respawnInWorld) {
    if (!has_world_permission(WorldPermissionType::Build))
        return;
    metadata_.playerStart = startPosition;
    metadata_.respawnInWorld = respawnInWorld;
    metadata_.adjustPlayerStart = false;
    for (auto const& pair : replication_.clients)
        pair.second->outgoingPackets.push_back(
            std::make_shared<SetPlayerStartPacket>(metadata_.playerStart,
                                                   metadata_.respawnInWorld));
}

std::expected<Vec2F, StarException> WorldServer::find_player_start_(std::optional<Vec2F> firstTry) {
    auto regionSize = serverConfig_.get<Vec2F>("playerStartRegionSize");
    if (!regionSize)
        return regionSize;
    Vec2F spawnRectSize = *regionSize;
    auto maxVertical = serverConfig_.get<std::int64_t>("playerStartRegionMaximumVerticalSearch");
    if (!maxVertical)
        return std::unexpected(std::move(maxVertical.error()));
    auto maximumVerticalSearch = *maxVertical;
    auto maxTries = serverConfig_.get<std::int64_t>("playerStartRegionMaximumTries");
    if (!maxTries)
        return std::unexpected(std::move(maxTries.error()));
    auto maximumTries = *maxTries;

    static const Set<DungeonId> allowedSpawnDungeonIds = {NO_DUNGEON_ID, SPAWN_DUNGEON_ID,
                                                          CONSTRUCTION_DUNGEON_ID,
                                                          DESTROYED_BLOCK_DUNGEON_ID};

    Vec2F pos;
    if (firstTry)
        pos = *firstTry;
    else {
        auto sensibleStart = worldState_.worldTemplate->find_sensible_player_start();
        if (!sensibleStart)
            return std::unexpected(std::move(sensibleStart.error()));
        pos = Vec2F(std::move(*sensibleStart)
                        .value_or(Vec2I(0, worldState_.worldTemplate->surface_level())));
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
            if (auto generated = generate_region(RectI::integral(spawnRect)); !generated)
                return std::unexpected(std::move(generated.error()));
            auto collision = rect_tile_collision(RectI::integral(spawnRect), collideWithAnything);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (*collision) {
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
                if (worldState_.tiles->tile(Vec2I::floor(pos)).liquid.liquid != EMPTY_LIQUID_ID)
                    break;

                RectF spawnRect = RectF(pos[0] - spawnRectSize[0] / 2, pos[1],
                                        pos[0] + spawnRectSize[0] / 2, pos[1] + spawnRectSize[1]);

                if (auto generated = generate_region(RectI::integral(spawnRect)); !generated)
                    return std::unexpected(std::move(generated.error()));

                auto tile = get_server_tile(Vec2I::floor(pos), false);
                if (!tile)
                    return std::unexpected(std::move(tile.error()));
                auto tileDungeonId = tile->get().dungeonId;

                if (!allowedSpawnDungeonIds.contains(tileDungeonId))
                    break;

                auto collision =
                    rect_tile_collision(RectI::integral(spawnRect), collideWithAnything);
                if (!collision)
                    return std::unexpected(std::move(collision.error()));
                if (!*collision &&
                    spawnRect.y_max() < static_cast<float>(worldState_.geometry().height()))
                    return pos;

                ++pos[1];
            }
        }

        auto sensibleStart = worldState_.worldTemplate->find_sensible_player_start();
        if (!sensibleStart)
            return std::unexpected(std::move(sensibleStart.error()));
        pos = Vec2F(std::move(*sensibleStart)
                        .value_or(Vec2I(0, worldState_.worldTemplate->surface_level())));
    }

    return pos;
}

std::expected<Vec2F, StarException> WorldServer::find_player_space_start_(float targetX) {
    auto regionSize = serverConfig_.get<Vec2F>("playerSpaceStartRegionSize");
    if (!regionSize)
        return regionSize;
    Vec2F testRectSize = *regionSize;
    auto increment = serverConfig_.get<float>("playerSpaceStartDistanceIncrement");
    if (!increment)
        return std::unexpected(std::move(increment.error()));
    auto distanceIncrement = *increment;
    auto maxTries = serverConfig_.get<std::int64_t>("playerSpaceStartMaximumTries");
    if (!maxTries)
        return std::unexpected(std::move(maxTries.error()));
    auto maximumTries = *maxTries;

    Vec2F basePos = Vec2F(targetX, worldState_.geometry().height() * 0.5);

    CollisionSet collideWithAnything{CollisionKind::Null, CollisionKind::Block,
                                     CollisionKind::Dynamic, CollisionKind::Platform,
                                     CollisionKind::Slippery};
    for (int t = 0; t < maximumTries; ++t) {
        // Preserve the double-precision pi product before rounding the angle to float.
        auto const angle =
            static_cast<float>(services().random.uniform_float() * 2 * std::numbers::pi);
        Vec2F testPos = worldState_.geometry().limit(
            basePos + Vec2F::with_angle(angle, static_cast<float>(t) * distanceIncrement));
        RectF testRect = RectF::with_center(testPos, testRectSize);
        if (auto generated = generate_region(RectI::integral(testRect)); !generated)
            return std::unexpected(std::move(generated.error()));
        auto collision = rect_tile_collision(RectI::integral(testRect), collideWithAnything);
        if (!collision)
            return std::unexpected(std::move(collision.error()));
        if (!*collision)
            return testPos;
    }

    return basePos;
}

std::expected<bool, StarException> WorldServer::is_visible_to_player(RectF const& region) const {
    for (auto const& p : replication_.clients) {
        for (auto const& playerRegion :
             p.second->clientState->monitoring_regions(*worldState_.entities)) {
            auto intersects =
                worldState_.geometry().rect_intersects_rect(RectF(playerRegion), region);
            if (!intersects)
                return intersects;
            if (*intersects)
                return true;
        }
    }
    return false;
}

std::expected<std::vector<std::uint8_t>, StarException>
WorldServer::visible_to_players(std::span<RectF const> regions) const {
    std::vector<std::uint8_t> visible(regions.size());
    if (regions.empty())
        return visible;
    SmallList<RectF, 16> windows;
    for (auto const& client : replication_.clients)
        for (auto const& window :
             client.second->clientState->monitoring_regions(*worldState_.entities))
            windows.emplace_back(window);
    if (windows.empty())
        return visible;
    auto const geometry = worldState_.geometry();
    auto compute = [&](std::size_t first, std::size_t last,
                       std::size_t) -> std::expected<void, StarException> {
        for (auto i = first; i < last; ++i) {
            for (auto const& window : std::as_const(windows)) {
                auto hit = geometry.rect_intersects_rect(window, regions[i]);
                if (!hit)
                    return std::unexpected(std::move(hit.error()));
                if (*hit) {
                    visible[i] = 1;
                    break;
                }
            }
        }
        return {};
    };
    if (auto result = root().simulation_batches().shared_world().run(regions.size(), 64, compute);
        !result)
        return std::unexpected(std::move(result.error()));
    return visible;
}

std::expected<std::shared_ptr<InteractiveEntity>, StarException>
WorldServer::get_interactive_in_range(Vec2F const& targetPosition, Vec2F const& sourcePosition,
                                      float maxRange) const {
    return world_impl::get_interactive_in_range(worldState_.geometry(), worldState_.entities,
                                                targetPosition, sourcePosition, maxRange);
}

std::expected<bool, StarException> WorldServer::can_reach_entity(Vec2F const& position,
                                                                 float radius,
                                                                 EntityId targetEntity,
                                                                 bool preferInteractive) const {
    return world_impl::can_reach_entity(worldState_.geometry(), *worldState_.tiles,
                                        *worldState_.entities, position, radius, targetEntity,
                                        preferInteractive);
}

std::expected<RpcPromise<InteractAction>, StarException>
WorldServer::interact(InteractRequest const& request) {
    if (auto entity = as<InteractiveEntity>(worldState_.entities->entity(request.targetId))) {
        if (!can_interact_with(*entity) || (as_ref<ContainerObject>(*entity) &&
                                            !has_world_permission(WorldPermissionType::Containers)))
            return RpcPromise<InteractAction>::make_fulfilled(InteractAction{});
        OperationScope operation(*this, operation_origin());
        auto action = entity->interact(request);
        if (!action)
            return std::unexpected(std::move(action.error()));
        return RpcPromise<InteractAction>::make_fulfilled(std::move(*action));
    }
    return RpcPromise<InteractAction>::make_fulfilled(InteractAction());
}

std::expected<void, StarException> WorldServer::setup_force_regions_() {
    forceRegions_.clear();
    if (!worldState_.worldTemplate)
        return {};
    auto parameters = worldState_.worldTemplate->world_parameters();
    if (!parameters || parameters->worldEdgeForceRegions == WorldEdgeForceRegionType::None)
        return {};
    return parameters->append_edge_force_regions(forceRegions_, serverConfig_,
                                                 Vec2F(worldState_.worldTemplate->size()),
                                                 PhysicsCategoryFilter::whitelist(
                                                     {"player", "monster", "npc", "vehicle",
                                                      "itemdrop"}));
}

std::expected<void, StarException>
WorldServer::set_template(std::shared_ptr<WorldTemplate> newTemplate) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    worldState_.worldTemplate = std::move(newTemplate);
    for (auto& client : client_ids()) {
        auto clientEntry = replication_.clients.get(client);
        if (!clientEntry)
            return std::unexpected(std::move(clientEntry.error()));
        auto& info = clientEntry->get();
        bool local = info->local;
        bool isAdmin = info->admin;
        auto permissions = info->permissions;
        auto netRules = info->clientState->net_compatibility_rules();
        auto subWorldId = info->subWorldId;
        SpawnTarget spawnTarget;
        if (auto player = client_player(client)) {
            auto feetOffset = player->feet_offset();
            if (!feetOffset)
                return std::unexpected(std::move(feetOffset.error()));
            spawnTarget = SpawnTargetPosition(player->position() + *feetOffset);
        }
        auto removed = remove_client(client);
        if (!removed)
            return std::unexpected(std::move(removed.error()));
        if (auto checked =
                add_client_(client, spawnTarget, local, isAdmin, netRules, subWorldId, permissions);
            !checked)
            return std::unexpected(std::move(checked.error()));
    }
    return {};
}

std::expected<void, StarException> WorldServer::wire(Vec2I const& outputPosition,
                                                     std::size_t outputIndex,
                                                     Vec2I const& inputPosition,
                                                     std::size_t inputIndex) {
    if (!has_world_permission(WorldPermissionType::Build))
        return {};
    WireConnection const output{outputPosition, outputIndex};
    WireConnection const input{inputPosition, inputIndex};
    auto inputs = at_tile<WireEntity>(inputPosition);
    if (!inputs)
        return std::unexpected(std::move(inputs.error()));
    for (auto const& inputEntity : *inputs) {
        // Callbacks from one input can change which entities the next input finds.
        auto outputs = at_tile<WireEntity>(outputPosition);
        if (!outputs)
            return std::unexpected(std::move(outputs.error()));
        for (auto const& outputEntity : *outputs) {
            if (auto added =
                    inputEntity->add_node_connection({WireDirection::Input, inputIndex}, output);
                !added)
                return added;
            if (auto added =
                    outputEntity->add_node_connection({WireDirection::Output, outputIndex}, input);
                !added)
                return added;
        }
    }
    return {};
}

}  // namespace Star
