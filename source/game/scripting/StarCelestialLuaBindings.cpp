module;
import star.xx_hash;
import star.json;
import star.json_extra;
import star.lua;
import star.format;
import star.string;
import star.data_stream;
import star.strong_typedef;
import star.ordered_set;
import star.io_device;
import star.thread;
import star.byte_array;
import star.data_stream_devices;

import std;
using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;
import std;
import star.id_map;
import star.list;
import star.ordered_map;
import star.rect;
import star.casting;
import star.set;
import star.vector;
import star.worker_pool;

import star.sector_array_2d;
import star.bi_map;
import star.random;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.rpc_promise;
import star.image;
import star.audio;
import star.map;
import star.game_types;
import star.color;
import star.weighted_pool;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;

// Match client include order for SIMD intrinsics used by xxhash.
import star.lua_game_converters;
import star.host_address;
import star.chat_types;
import star.uuid;
import star.warping;
import star.item_descriptor;
import star.quest_descriptor;
import star.ai_types;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.world_geometry;
import star.wiring;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.net_packet_socket;
import star.universe_connection;
import star.drawable;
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
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.world_client;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe
import star.universe_client;
import star.system_world_client;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_graphics;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

module star.celestial_lua_bindings;
import star.biome_database;
import star.celestial_database;
import star.sky;

namespace Star {
std::expected<LuaCallbacks, StarException>
lua_bindings::make_celestial_callbacks(Root& root,
                                       std::shared_ptr<CelestialDatabase> celestialDatabase) {
    LuaCallbacks callbacks;

    if (auto registration =
            callbacks
                .register_callback("planetParameters",
                                   [celestialDatabase](
                                       Json const& coords) -> std::expected<Json, StarException> {
                                       auto coordinate = CelestialCoordinate::create(coords);
                                       if (!coordinate)
                                           return std::unexpected(std::move(coordinate.error()));
                                       auto parameters = celestialDatabase->parameters(*coordinate);
                                       if (!parameters)
                                           return std::unexpected(std::move(parameters.error()));
                                       if (*parameters)
                                           return (*parameters)->parameters();
                                       return {};
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback("visitableParameters",
                                   [celestialDatabase](
                                       Json const& coords) -> std::expected<Json, StarException> {
                                       auto coordinate = CelestialCoordinate::create(coords);
                                       if (!coordinate)
                                           return std::unexpected(std::move(coordinate.error()));
                                       auto parameters = celestialDatabase->parameters(*coordinate);
                                       if (!parameters)
                                           return std::unexpected(std::move(parameters.error()));
                                       if (*parameters)
                                           if (auto visitable =
                                                   (*parameters)->visitable_parameters())
                                               return visitable->store();
                                       return Json();
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("planetName",
                                        [celestialDatabase](Json const& coords)
                                            -> std::expected<std::optional<String>, StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return celestialDatabase->name(*coordinate);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("planetSeed",
                                        [celestialDatabase](Json const& coords)
                                            -> std::expected<std::optional<std::uint64_t>,
                                                             StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            auto parameters =
                                                celestialDatabase->parameters(*coordinate);
                                            if (!parameters)
                                                return std::unexpected(
                                                    std::move(parameters.error()));
                                            if (*parameters)
                                                return (*parameters)->seed();
                                            return {};
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback("planetOres",
                                   [&root, celestialDatabase](Json const& coords, float threatLevel)
                                       -> std::expected<List<String>, StarException> {
                                       auto coordinate = CelestialCoordinate::create(coords);
                                       if (!coordinate)
                                           return std::unexpected(std::move(coordinate.error()));
                                       auto parameters = celestialDatabase->parameters(*coordinate);
                                       if (!parameters)
                                           return std::unexpected(std::move(parameters.error()));
                                       if (!*parameters)
                                           return {};
                                       auto visitableParameters =
                                           (*parameters)->visitable_parameters();
                                       if (!visitableParameters)
                                           return {};
                                       auto biomeDatabase = root.biome_database();
                                       if (!biomeDatabase)
                                           return std::unexpected(std::move(biomeDatabase.error()));
                                       StringSet planetOres;
                                       auto addOres = [&](String const& biomeName)
                                           -> std::expected<void, StarException> {
                                           auto ores =
                                               (*biomeDatabase)->biome_ores(biomeName, threatLevel);
                                           if (!ores)
                                               return std::unexpected(std::move(ores.error()));
                                           planetOres.insert_range(*ores);
                                           return {};
                                       };
                                       if (auto terrestrial = as<TerrestrialWorldParameters>(
                                               visitableParameters)) {
                                           auto primaryOres = addOres(terrestrial->primaryBiome);
                                           if (!primaryOres)
                                               return std::unexpected(
                                                   std::move(primaryOres.error()));
                                           auto surfaceOres = addOres(
                                               terrestrial->surfaceLayer.primaryRegion.biome);
                                           if (!surfaceOres)
                                               return std::unexpected(
                                                   std::move(surfaceOres.error()));
                                           auto subsurfaceOres = addOres(
                                               terrestrial->subsurfaceLayer.primaryRegion.biome);
                                           if (!subsurfaceOres)
                                               return std::unexpected(
                                                   std::move(subsurfaceOres.error()));
                                           for (auto const& layer :
                                                terrestrial->undergroundLayers) {
                                               auto layerOres = addOres(layer.primaryRegion.biome);
                                               if (!layerOres)
                                                   return std::unexpected(
                                                       std::move(layerOres.error()));
                                           }
                                           auto coreOres =
                                               addOres(terrestrial->coreLayer.primaryRegion.biome);
                                           if (!coreOres)
                                               return std::unexpected(std::move(coreOres.error()));
                                       } else if (auto asteroid = as<AsteroidsWorldParameters>(
                                                      visitableParameters)) {
                                           auto asteroidOres = addOres(asteroid->asteroidBiome);
                                           if (!asteroidOres)
                                               return std::unexpected(
                                                   std::move(asteroidOres.error()));
                                       }
                                       return planetOres.values();
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("hasChildren",
                                        [celestialDatabase](Json const& coords)
                                            -> std::expected<std::optional<bool>, StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return celestialDatabase->has_children(*coordinate);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("children",
                                        [celestialDatabase](Json const& coords)
                                            -> std::expected<List<Json>, StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            auto children =
                                                celestialDatabase->children(*coordinate);
                                            if (!children)
                                                return std::unexpected(std::move(children.error()));
                                            return children->transformed(
                                                [](CelestialCoordinate const& c) {
                                                    return c.to_json();
                                                });
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("childOrbits",
                                        [celestialDatabase](Json const& coords)
                                            -> std::expected<List<int>, StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return celestialDatabase->child_orbits(*coordinate);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("scanSystems",
                                        [celestialDatabase](RectI const& region,
                                                            std::optional<StringSet> const
                                                                & includedTypes)
                                            -> std::expected<List<Json>, StarException> {
                                            auto systems =
                                                celestialDatabase->scan_systems(region,
                                                                                includedTypes);
                                            if (!systems)
                                                return std::unexpected(std::move(systems.error()));
                                            return systems->transformed(
                                                [](CelestialCoordinate const& c) {
                                                    return c.to_json();
                                                });
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("scanConstellationLines",
                                        [celestialDatabase](RectI const& region)
                                            -> std::expected<List<std::pair<Vec2I, Vec2I>>,
                                                             StarException> {
                                            return celestialDatabase->scan_constellation_lines(
                                                region);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("scanRegionFullyLoaded",
                                        [celestialDatabase](RectI const& region)
                                            -> std::expected<bool, StarException> {
                                            return celestialDatabase->scan_region_fully_loaded(
                                                region);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("centralBodyImages",
                                        [celestialDatabase](Json const& coords)
                                            -> std::expected<List<std::pair<String, float>>,
                                                             StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return CelestialGraphics::
                                                draw_system_central_body(*celestialDatabase,
                                                                         *coordinate);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("planetaryObjectImages",
                                        [celestialDatabase](Json const& coords)
                                            -> std::expected<List<std::pair<String, float>>,
                                                             StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return CelestialGraphics::
                                                draw_system_planetary_object(*celestialDatabase,
                                                                             *coordinate);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("worldImages",
                                        [&root, celestialDatabase](Json const& coords)
                                            -> std::expected<List<std::pair<String, float>>,
                                                             StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return CelestialGraphics::draw_world(root,
                                                                                 *celestialDatabase,
                                                                                 *coordinate);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("starImages",
                                        [&root, celestialDatabase](Json const& coords,
                                                                   float twinkleTime)
                                            -> std::expected<List<std::pair<String, float>>,
                                                             StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return CelestialGraphics::
                                                draw_system_twinkle(root, *celestialDatabase,
                                                                    *coordinate, twinkleTime);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    return callbacks;
}

std::expected<LuaCallbacks, StarException>
lua_bindings::make_celestial_callbacks(Root& root, Universe& universe) {
    auto createdCallbacks = make_celestial_callbacks(root, universe.celestial_database());
    if (!createdCallbacks)
        return std::unexpected(std::move(createdCallbacks.error()));
    LuaCallbacks callbacks = std::move(*createdCallbacks);

    if (auto client = as_ref<UniverseClient>(universe)) {
        auto systemWorld = client->get().system_world_client();

        if (auto registration =
                callbacks.register_callback("skyFlying",
                                            [client]() {
                                                return client->get().current_sky()->flying();
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("skyFlyingType",
                                            [client]() -> std::expected<String, StarException> {
                                                if (!FLYING_TYPE_NAMES)
                                                    return std::unexpected(
                                                        FLYING_TYPE_NAMES.error());
                                                auto name = FLYING_TYPE_NAMES->get_right(
                                                    client->get().current_sky()->flying_type());
                                                if (!name)
                                                    return std::unexpected(std::move(name.error()));
                                                return name->get();
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("skyWarpPhase",
                                            [client]() -> std::expected<String, StarException> {
                                                if (!WARP_PHASE_NAMES)
                                                    return std::unexpected(
                                                        WARP_PHASE_NAMES.error());
                                                auto name = WARP_PHASE_NAMES->get_right(
                                                    client->get().current_sky()->warp_phase());
                                                if (!name)
                                                    return std::unexpected(std::move(name.error()));
                                                return name->get();
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("skyWarpProgress",
                                            [client]() -> float {
                                                return client->get().current_sky()->warp_progress();
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("skyInHyperspace",
                                            [client]() -> bool {
                                                return client->get().current_sky()->in_hyperspace();
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));

        if (auto registration =
                callbacks.register_callback("flyShip",
                                            [client](Vec3I const& system, Json const& destination,
                                                     Json const& settings)
                                                -> std::expected<void, StarException> {
                                                auto location =
                                                    json_to_system_location(destination);
                                                if (!location)
                                                    return std::unexpected(
                                                        std::move(location.error()));
                                                return client->get().fly_ship(system, *location,
                                                                              settings);
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("flying",
                                            [systemWorld]() { return systemWorld->flying(); });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("shipSystemPosition",
                                            [systemWorld]() -> std::optional<Vec2F> {
                                                return systemWorld->ship_position();
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("shipDestination",
                                            [systemWorld]() -> std::expected<Json, StarException> {
                                                return json_from_system_location(
                                                    systemWorld->ship_destination());
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("shipLocation",
                                            [systemWorld]() -> std::expected<Json, StarException> {
                                                return json_from_system_location(
                                                    systemWorld->ship_location());
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("currentSystem",
                                            [systemWorld]() -> Json {
                                                return systemWorld->current_system().to_json();
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));

        if (auto registration =
                callbacks.register_callback("planetSize",
                                            [systemWorld](Json const& coords)
                                                -> std::expected<float, StarException> {
                                                auto coordinate =
                                                    CelestialCoordinate::create(coords);
                                                if (!coordinate)
                                                    return std::unexpected(
                                                        std::move(coordinate.error()));
                                                return systemWorld->planet_size(*coordinate);
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("planetPosition",
                                            [systemWorld](Json const& coords)
                                                -> std::expected<Vec2F, StarException> {
                                                auto coordinate =
                                                    CelestialCoordinate::create(coords);
                                                if (!coordinate)
                                                    return std::unexpected(
                                                        std::move(coordinate.error()));
                                                return systemWorld->planet_position(*coordinate);
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("clusterSize",
                                            [systemWorld](Json const& coords)
                                                -> std::expected<float, StarException> {
                                                auto coordinate =
                                                    CelestialCoordinate::create(coords);
                                                if (!coordinate)
                                                    return std::unexpected(
                                                        std::move(coordinate.error()));
                                                return systemWorld->cluster_size(*coordinate);
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));

        if (auto registration =
                callbacks
                    .register_callback("systemPosition",
                                       [systemWorld](Json const& l)
                                           -> std::expected<std::optional<Vec2F>, StarException> {
                                           auto location = json_to_system_location(l);
                                           if (!location)
                                               return std::unexpected(std::move(location.error()));
                                           return systemWorld->system_location_position(*location);
                                       });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("orbitPosition",
                                            [systemWorld](Json const& orbit)
                                                -> std::expected<Vec2F, StarException> {
                                                auto parsedOrbit = CelestialOrbit::from_json(orbit);
                                                if (!parsedOrbit)
                                                    return std::unexpected(
                                                        std::move(parsedOrbit.error()));
                                                return systemWorld->orbit_position(*parsedOrbit);
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));

        if (auto registration =
                callbacks
                    .register_callback("systemObjects",
                                       [systemWorld]() -> List<String> {
                                           return systemWorld->objects().transformed(
                                               [](std::shared_ptr<SystemObject> const& object) {
                                                   return object->uuid().hex();
                                               });
                                       });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks
                    .register_callback("objectType",
                                       [systemWorld](String const& uuid)
                                           -> std::expected<std::optional<String>, StarException> {
                                           auto id = Uuid::from_hex((uuid).utf8());
                                           if (!id)
                                               return std::unexpected(std::move(id.error()));
                                           if (auto object = systemWorld->get_object(*id))
                                               return object->name();
                                           return {};
                                       });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("objectParameters",
                                            [systemWorld](String const& uuid)
                                                -> std::expected<Json, StarException> {
                                                auto id = Uuid::from_hex((uuid).utf8());
                                                if (!id)
                                                    return std::unexpected(std::move(id.error()));
                                                if (auto object = systemWorld->get_object(*id))
                                                    return object->parameters();
                                                return {};
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks
                    .register_callback("objectWarpActionWorld",
                                       [systemWorld](String const& uuid)
                                           -> std::expected<std::optional<String>, StarException> {
                                           auto id = Uuid::from_hex((uuid).utf8());
                                           if (!id)
                                               return std::unexpected(std::move(id.error()));
                                           auto action = systemWorld->object_warp_action(*id);
                                           if (!action)
                                               return std::unexpected(std::move(action.error()));
                                           if (*action)
                                               if (std::holds_alternative<WarpToWorld>(**action))
                                                   return Star::print_world_id(
                                                       std::get<WarpToWorld>(**action).world);
                                           return {};
                                       });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks
                    .register_callback("objectOrbit",
                                       [systemWorld](String const& uuid)
                                           -> std::expected<Json, StarException> {
                                           auto id = Uuid::from_hex((uuid).utf8());
                                           if (!id)
                                               return std::unexpected(std::move(id.error()));
                                           if (auto object = systemWorld->get_object(*id))
                                               return json_from_optional<
                                                   CelestialOrbit>(object->orbit(),
                                                                   [](CelestialOrbit const& orbit) {
                                                                       return orbit.to_json();
                                                                   });
                                           return Json();
                                       });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks
                    .register_callback("objectPosition",
                                       [systemWorld](String const& uuid)
                                           -> std::expected<std::optional<Vec2F>, StarException> {
                                           auto id = Uuid::from_hex((uuid).utf8());
                                           if (!id)
                                               return std::unexpected(std::move(id.error()));
                                           if (auto object = systemWorld->get_object(*id))
                                               return object->position();
                                           return {};
                                       });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks
                    .register_callback("objectTypeConfig",
                                       [&root](String const& typeName)
                                           -> std::expected<Json, StarException> {
                                           return SystemWorld::system_object_type_config(root,
                                                                                         typeName);
                                       });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks.register_callback("systemSpawnObject",
                                            [systemWorld](String const& typeName,
                                                          std::optional<Vec2F> const& position,
                                                          std::optional<String> uuidHex,
                                                          std::optional<JsonObject> parameters)
                                                -> std::expected<String, StarException> {
                                                std::optional<Uuid> uuid;
                                                if (uuidHex) {
                                                    auto parsed = Uuid::from_hex((*uuidHex).utf8());
                                                    if (!parsed)
                                                        return std::unexpected(
                                                            std::move(parsed.error()));
                                                    uuid = *parsed;
                                                }
                                                return systemWorld
                                                    ->spawn_object(typeName, position, uuid,
                                                                   parameters.value_or(
                                                                       JsonObject{}))
                                                    .hex();
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));

        if (auto registration =
                callbacks.register_callback("playerShips",
                                            [systemWorld]() -> List<String> {
                                                return systemWorld->ships().transformed(
                                                    [](std::shared_ptr<SystemClientShip> const&
                                                           ship) { return ship->uuid().hex(); });
                                            });
            !registration)
            return std::unexpected(std::move(registration.error()));
        if (auto registration =
                callbacks
                    .register_callback("playerShipPosition",
                                       [systemWorld](String const& uuid)
                                           -> std::expected<std::optional<Vec2F>, StarException> {
                                           auto id = Uuid::from_hex((uuid).utf8());
                                           if (!id)
                                               return std::unexpected(std::move(id.error()));
                                           if (auto ship = systemWorld->get_ship(*id))
                                               return ship->position();
                                           return {};
                                       });
            !registration)
            return std::unexpected(std::move(registration.error()));
    }

    return callbacks;
}

}  // namespace Star
