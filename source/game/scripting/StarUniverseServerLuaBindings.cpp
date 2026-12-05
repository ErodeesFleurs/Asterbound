module;
import star.json;
import star.json_extra;
import star.xx_hash;
import star.lua;
import star.game_types;
import star.rpc_promise;
import star.id_map;
import std;
import star.format;
import star.string;
import star.thread;
import star.data_stream;
import star.io_device;
import star.byte_array;
import star.data_stream_devices;

import std;
using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;
import star.set;
import star.btree;
import star.ordered_map;
import star.lru_cache;
import star.btree_database;
import star.casting;
import star.ordered_set;
import star.list;
import star.bi_map;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.worker_pool;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.image;
import star.map;
import star.ref_ptr;
import star.logging;
import star.listener;

// Match client include order for SIMD intrinsics used by xxhash.
import star.lua_game_converters;
import star.universe;
import star.celestial_coordinate;
import star.host_address;
import star.uuid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.tile_modification;
import star.world;
import star.celestial_types;
import star.chat_types;
import star.warping;
import star.wiring;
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
import star.drawable;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_client_state;
import star.interpolation_tracker;
import star.spawn_type_database;
import star.spawner;
import star.world_server;
import star.world_server_thread;
import star.world_template;
import star.system_world_server;
import star.system_world_server_thread;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.net_packet_socket;
import star.universe_connection;
import star.universe_settings;
import star.universe_server;

import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

module star.universe_server_lua_bindings;

namespace Star::lua_bindings::universe_server_callbacks {
[[nodiscard]] std::expected<std::optional<String>, StarException>
uuid_for_client(UniverseServer& universe, ConnectionId arg1);
[[nodiscard]] std::expected<List<ConnectionId>, StarException> client_ids(UniverseServer& universe);
[[nodiscard]] std::expected<std::size_t, StarException> number_of_clients(UniverseServer& universe);
[[nodiscard]] std::expected<bool, StarException> is_connected_client(UniverseServer& universe,
                                                                     ConnectionId arg1);
[[nodiscard]] std::expected<String, StarException> client_nick(UniverseServer& universe,
                                                               ConnectionId arg1);
[[nodiscard]] std::expected<std::optional<ConnectionId>, StarException>
find_nick(UniverseServer& universe, String const& arg1);
[[nodiscard]] std::expected<String, StarException> client_account(UniverseServer& universe,
                                                                  ConnectionId arg1);
[[nodiscard]] std::expected<void, StarException> admin_broadcast(UniverseServer& universe,
                                                                 String const& arg1);
[[nodiscard]] std::expected<void, StarException>
admin_whisper(UniverseServer& universe, ConnectionId arg1, String const& arg2);
[[nodiscard]] std::expected<bool, StarException> is_admin(UniverseServer& universe,
                                                          ConnectionId arg1);
[[nodiscard]] std::expected<void, StarException>
set_admin(UniverseServer& universe, ConnectionId arg1, std::optional<bool> arg2);
[[nodiscard]] std::expected<bool, StarException> is_pvp(UniverseServer& universe,
                                                        ConnectionId arg1);
[[nodiscard]] std::expected<void, StarException>
set_pvp(UniverseServer& universe, ConnectionId arg1, std::optional<bool> arg2);
[[nodiscard]] std::expected<bool, StarException> is_world_active(UniverseServer& universe,
                                                                 String const& worldId);
[[nodiscard]] std::expected<StringList, StarException> active_worlds(UniverseServer& universe);
[[nodiscard]] std::expected<RpcPromise<Json>, StarException>
send_world_message(UniverseServer& universe, String const& worldId, String const& message,
                   LuaVariadic<Json> args);
[[nodiscard]] std::expected<bool, StarException> send_packet(UniverseServer& universe,
                                                             ConnectionId clientId,
                                                             String const& packetTypeName,
                                                             Json const& args);
[[nodiscard]] std::expected<String, StarException> client_world(UniverseServer& universe,
                                                                ConnectionId clientId);
[[nodiscard]] std::expected<void, StarException>
disconnect_client(UniverseServer& universe, ConnectionId clientId,
                  std::optional<String> const& reason);
[[nodiscard]] std::expected<void, StarException>
ban_client(UniverseServer& universe, ConnectionId clientId, std::optional<String> const& reason,
           bool banIp, bool banUuid, std::optional<int> timeout);
}  // namespace Star::lua_bindings::universe_server_callbacks

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_universe_server_callbacks(Root& root, UniverseServer& universe) {
    LuaCallbacks callbacks;

    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<std::optional<String>, StarException>,
                ConnectionId>("uuidForClient",
                              [&universe](ConnectionId client) {
                                  return universe_server_callbacks::uuid_for_client(universe,
                                                                                    client);
                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<List<ConnectionId>,
                              StarException>>("clientIds",
                                              [&universe]() {
                                                  return universe_server_callbacks::client_ids(
                                                      universe);
                                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<std::size_t, StarException>>("numberOfClients",
                                                           [&universe]() {
                                                               return universe_server_callbacks::
                                                                   number_of_clients(universe);
                                                           });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<bool, StarException>,
                ConnectionId>("isConnectedClient",
                              [&universe](ConnectionId client) {
                                  return universe_server_callbacks::is_connected_client(universe,
                                                                                        client);
                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<String, StarException>,
                ConnectionId>("clientNick",
                              [&universe](ConnectionId client) {
                                  return universe_server_callbacks::client_nick(universe, client);
                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            std::expected<std::optional<ConnectionId>, StarException>,
                            String>("findNick",
                                    [&universe](String const& nick) {
                                        return universe_server_callbacks::find_nick(universe, nick);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<String, StarException>,
                ConnectionId>("clientAccount",
                              [&universe](ConnectionId client) {
                                  return universe_server_callbacks::client_account(universe,
                                                                                   client);
                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            std::expected<void, StarException>,
                            String>("adminBroadcast",
                                    [&universe](String const& message) {
                                        return universe_server_callbacks::admin_broadcast(universe,
                                                                                          message);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            std::expected<void, StarException>, ConnectionId,
                            String>("adminWhisper",
                                    [&universe](ConnectionId client, String const& message) {
                                        return universe_server_callbacks::admin_whisper(universe,
                                                                                        client,
                                                                                        message);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            std::expected<bool, StarException>,
                            ConnectionId>("isAdmin",
                                          [&universe](ConnectionId client) {
                                              return universe_server_callbacks::is_admin(universe,
                                                                                         client);
                                          });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            std::expected<bool, StarException>,
                            ConnectionId>("isPvp",
                                          [&universe](ConnectionId client) {
                                              return universe_server_callbacks::is_pvp(universe,
                                                                                       client);
                                          });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            std::expected<void, StarException>, ConnectionId,
                            bool>("setPvp",
                                  [&universe](ConnectionId client, bool enabled) {
                                      return universe_server_callbacks::set_pvp(universe, client,
                                                                                enabled);
                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            std::expected<bool, StarException>,
                            String>("isWorldActive",
                                    [&universe](String const& world) {
                                        return universe_server_callbacks::is_world_active(universe,
                                                                                          world);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<std::expected<
                StringList, StarException>>("activeWorlds",
                                            [&universe]() {
                                                return universe_server_callbacks::active_worlds(
                                                    universe);
                                            });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<RpcPromise<Json>, StarException>, String, String,
                LuaVariadic<Json>>("sendWorldMessage",
                                   [&universe](String const& world, String const& message,
                                               LuaVariadic<Json>&& args) {
                                       return universe_server_callbacks::
                                           send_world_message(universe, world, message,
                                                              std::move(args));
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<bool, StarException>, ConnectionId, String,
                Json>("sendPacket",
                      [&universe](ConnectionId client, String const& type, Json const& args) {
                          return universe_server_callbacks::send_packet(universe, client, type,
                                                                        args);
                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<String, StarException>,
                ConnectionId>("clientWorld",
                              [&universe](ConnectionId client) {
                                  return universe_server_callbacks::client_world(universe, client);
                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<void, StarException>, ConnectionId,
                std::optional<String>>("disconnectClient",
                                       [&universe](ConnectionId client,
                                                   std::optional<String> const& reason) {
                                           return universe_server_callbacks::
                                               disconnect_client(universe, client, reason);
                                       });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::expected<void, StarException>, ConnectionId, std::optional<String>, bool, bool,
                std::optional<int>>("banClient",
                                    [&universe](ConnectionId client,
                                                std::optional<String> const& reason, bool banIp,
                                                bool banUuid, std::optional<int> timeout) {
                                        return universe_server_callbacks::ban_client(universe,
                                                                                     client, reason,
                                                                                     banIp, banUuid,
                                                                                     timeout);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("warpClient",
                                        [&universe](ConnectionId clientId, String action,
                                                    std::optional<bool> deploy)
                                            -> std::expected<void, StarException> {
                                            auto warp = parse_warp_action(action);
                                            if (!warp)
                                                return std::unexpected(std::move(warp.error()));
                                            return universe.client_warp_player(clientId,
                                                                               std::move(*warp),
                                                                               deploy.value_or(
                                                                                   false));
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("setServerAccount",
                                        [&root](String const& account, String const& password,
                                                std::optional<bool> admin)
                                            -> std::expected<void, StarException> {
                                            auto config = root.configuration();
                                            if (!config)
                                                return std::unexpected(std::move(config.error()));
                                            auto users = (*config)->get("serverUsers");
                                            if (!users)
                                                return std::unexpected(std::move(users.error()));
                                            auto serverUsers = users->to_object();
                                            if (!serverUsers)
                                                return std::unexpected(
                                                    std::move(serverUsers.error()));
                                            (*serverUsers)[account] =
                                                JsonObject{{"password", password},
                                                           {"admin", admin.value_or(false)}};
                                            return (*config)->set("serverUsers",
                                                                  std::move(*serverUsers));
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("removeServerAccount",
                                        [&root](String const& account)
                                            -> std::expected<void, StarException> {
                                            auto config = root.configuration();
                                            if (!config)
                                                return std::unexpected(std::move(config.error()));
                                            auto users = (*config)->get("serverUsers");
                                            if (!users)
                                                return std::unexpected(std::move(users.error()));
                                            auto serverUsers = users->to_object();
                                            if (!serverUsers)
                                                return std::unexpected(
                                                    std::move(serverUsers.error()));
                                            serverUsers->erase(account);
                                            return (*config)->set("serverUsers",
                                                                  std::move(*serverUsers));
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("getServerAccounts",
                                        [&root]() -> std::expected<Json, StarException> {
                                            auto config = root.configuration();
                                            if (!config)
                                                return std::unexpected(std::move(config.error()));
                                            auto users = (*config)->get("serverUsers");
                                            if (!users)
                                                return std::unexpected(std::move(users.error()));
                                            auto serverUsers = users->iterate_object();
                                            if (!serverUsers)
                                                return std::unexpected(
                                                    std::move(serverUsers.error()));
                                            JsonObject result;
                                            for (auto const& p : *serverUsers) {
                                                auto admin = p.second.get_bool("admin", false);
                                                if (!admin)
                                                    return std::unexpected(
                                                        std::move(admin.error()));
                                                result[p.first] = JsonObject{{"admin", *admin}};
                                            }
                                            return result;
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("clientOpenProtocolVersion",
                                        [&universe](ConnectionId clientId) {
                                            return universe.client_connection_version(clientId);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("createCustomWorld",
                                        [&root, &universe](String name, Json templateData)
                                            -> std::expected<void, StarException> {
                                            auto worldTemplate =
                                                WorldTemplate::create(root, templateData);
                                            if (!worldTemplate)
                                                return std::unexpected(
                                                    std::move(worldTemplate.error()));
                                            return universe
                                                .create_custom_world(CustomWorldId(name),
                                                                     std::move(*worldTemplate));
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback(
            "createCustomWorldFromConfig",
            [&root, &universe](String name,
                               Json worldConfig) -> std::expected<void, StarException> {
                std::uint64_t worldSeed;
                auto hasSeed = worldConfig.contains("seed");
                if (!hasSeed)
                    return std::unexpected(std::move(hasSeed.error()));
                if (*hasSeed) {
                    auto seed = worldConfig.get_uint("seed");
                    if (!seed)
                        return std::unexpected(std::move(seed.error()));
                    worldSeed = *seed;
                } else {
                    worldSeed = root.random().next_u64();
                }
                auto worldType = worldConfig.get_string("type");
                if (!worldType)
                    return std::unexpected(std::move(worldType.error()));
                std::expected<std::shared_ptr<VisitableWorldParameters>, StarException>
                    worldParameters;
                if (auto terrestrialMatch = worldType->equals_ignore_case("Terrestrial");
                    !terrestrialMatch) {
                    return std::unexpected(std::move(terrestrialMatch.error()));
                } else if (*terrestrialMatch) {
                    auto planetType = worldConfig.get_string("planetType");
                    if (!planetType)
                        return std::unexpected(std::move(planetType.error()));
                    auto planetSize = worldConfig.get_string("planetSize");
                    if (!planetSize)
                        return std::unexpected(std::move(planetSize.error()));
                    worldParameters = generate_terrestrial_world_parameters(root, *planetType,
                                                                            *planetSize, worldSeed);
                } else if (auto asteroidMatch = worldType->equals_ignore_case("Asteroids");
                           !asteroidMatch) {
                    return std::unexpected(std::move(asteroidMatch.error()));
                } else if (*asteroidMatch) {
                    worldParameters = generate_asteroids_world_parameters(root, worldSeed);
                } else if (auto dungeonMatch = worldType->equals_ignore_case("FloatingDungeon");
                           !dungeonMatch) {
                    return std::unexpected(std::move(dungeonMatch.error()));
                } else if (*dungeonMatch) {
                    auto dungeonWorld = worldConfig.get_string("dungeonWorld");
                    if (!dungeonWorld)
                        return std::unexpected(std::move(dungeonWorld.error()));
                    worldParameters =
                        generate_floating_dungeon_world_parameters(root, *dungeonWorld);
                } else {
                    return std::unexpected(
                        StarException::format("Unknown world type: '{}'\n", *worldType));
                }
                if (!worldParameters)
                    return std::unexpected(std::move(worldParameters.error()));
                auto level = worldConfig.opt_float("level");
                if (!level)
                    return std::unexpected(std::move(level.error()));
                if (*level)
                    (*worldParameters)->threatLevel = **level;
                auto beamUpRule = worldConfig.opt_string("beamUpRule");
                if (!beamUpRule)
                    return std::unexpected(std::move(beamUpRule.error()));
                if (*beamUpRule) {
                    if (!BEAM_UP_RULE_NAMES)
                        return std::unexpected(BEAM_UP_RULE_NAMES.error());
                    auto rule = BEAM_UP_RULE_NAMES->get_left(**beamUpRule);
                    if (!rule)
                        return std::unexpected(std::move(rule.error()));
                    (*worldParameters)->beamUpRule = rule->get();
                }
                auto disableDeathDrops = worldConfig.get_bool("disableDeathDrops", false);
                if (!disableDeathDrops)
                    return std::unexpected(std::move(disableDeathDrops.error()));
                (*worldParameters)->disableDeathDrops = *disableDeathDrops;
                auto skyConfig = worldConfig.get("skyParameters", Json());
                if (!skyConfig)
                    return std::unexpected(std::move(skyConfig.error()));
                auto skyParameters = SkyParameters::create(*skyConfig);
                if (!skyParameters)
                    return std::unexpected(std::move(skyParameters.error()));
                auto worldTemplate =
                    WorldTemplate::create(root, *worldParameters, *skyParameters, worldSeed);
                if (!worldTemplate)
                    return std::unexpected(std::move(worldTemplate.error()));
                return universe.create_custom_world(CustomWorldId(name), std::move(*worldTemplate));
            });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("sendOwnUniverseMessage",
                                        [&universe](String const& message, LuaVariadic<Json> args)
                                            -> std::expected<RpcPromise<Json>, StarException> {
                                            return universe
                                                .send_universe_message(SERVER_CONNECTION_ID,
                                                                       message,
                                                                       JsonArray::from(
                                                                           std::move(args)));
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("sendUniverseMessage",
                                        [&universe](ConnectionId const& connection,
                                                    String const& message, LuaVariadic<Json> args)
                                            -> std::expected<RpcPromise<Json>, StarException> {
                                            return universe.send_universe_message(connection,
                                                                                  message,
                                                                                  JsonArray::from(
                                                                                      std::move(
                                                                                          args)));
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("connectionId", []() { return SERVER_CONNECTION_ID; });
        !registration)
        return std::unexpected(std::move(registration.error()));

    return callbacks;
}

// Gets a list of client ids
//
// @return A list of numerical client IDs.
std::expected<std::optional<String>, StarException>
lua_bindings::universe_server_callbacks::uuid_for_client(UniverseServer& universe,
                                                         ConnectionId arg1) {
    return universe.uuid_for_client(arg1).transform([](Uuid const& str) { return str.hex(); });
}

// Gets a list of client ids
//
// @return A list of numerical client IDs.
std::expected<List<ConnectionId>, StarException>
lua_bindings::universe_server_callbacks::client_ids(UniverseServer& universe) {
    return universe.client_ids();
}

// Gets the number of logged in clients
//
// @return An integer containing the number of logged in clients
std::expected<std::size_t, StarException>
lua_bindings::universe_server_callbacks::number_of_clients(UniverseServer& universe) {
    return universe.number_of_clients();
}

// Returns whether or not the provided client ID is currently connected
//
// @param clientId the client ID in question
// @return A bool that is true if the client is connected and false otherwise
std::expected<bool, StarException>
lua_bindings::universe_server_callbacks::is_connected_client(UniverseServer& universe,
                                                             ConnectionId arg1) {
    return universe.is_connected_client(arg1);
}

// Returns the nickname for the given client ID
//
// @param clientId the client ID in question
// @return A string containing the nickname of the given client
std::expected<String, StarException>
lua_bindings::universe_server_callbacks::client_nick(UniverseServer& universe, ConnectionId arg1) {
    return universe.client_nick(arg1);
}

// Returns the client ID for the given nick
//
// @param nick the nickname of the client to search for
// @return An integer containing the clientID of the nick in question
std::expected<std::optional<ConnectionId>, StarException>
lua_bindings::universe_server_callbacks::find_nick(UniverseServer& universe, String const& arg1) {
    return universe.find_nick(arg1);
}

// Sends a message to all logged in clients
//
// @param message the message to broadcast
// @return nil
std::expected<void, StarException>
lua_bindings::universe_server_callbacks::admin_broadcast(UniverseServer& universe,
                                                         String const& arg1) {
    return universe.admin_broadcast(arg1);
}

std::expected<String, StarException>
lua_bindings::universe_server_callbacks::client_account(UniverseServer& universe,
                                                        ConnectionId arg1) {
    return universe.client_account(arg1);
}

// Sends a message to a specific client
//
// @param clientId the client id to whisper
// @param message the message to whisper
// @return nil
std::expected<void, StarException>
lua_bindings::universe_server_callbacks::admin_whisper(UniverseServer& universe, ConnectionId arg1,
                                                       String const& arg2) {
    ConnectionId client = arg1;
    String const& message = arg2;
    return universe.admin_whisper(client, message);
}

// Returns whether or not a specific client is flagged as an admin
//
// @param clientId the client id to check
// @return a boolean containing true if the client is an admin, false otherwise
std::expected<bool, StarException>
lua_bindings::universe_server_callbacks::is_admin(UniverseServer& universe, ConnectionId arg1) {
    return universe.is_admin(arg1);
}

// Set (or unset) the admin status of a specific user
//
// @param clientId the client id to modify
// @param setAdminTo set admin status to this bool, defaults to true
// @return nil
std::expected<void, StarException>
lua_bindings::universe_server_callbacks::set_admin(UniverseServer& universe, ConnectionId arg1,
                                                   std::optional<bool> arg2) {
    ConnectionId client = arg1;
    bool setAdminTo = arg2.value_or(true);
    return universe.set_admin(client, setAdminTo);
}

// Returns whether or not a specific client is flagged as pvp
//
// @param clientId the client id to check
// @return a boolean containing true if the client is flagged as pvp, false
// otherwise
std::expected<bool, StarException>
lua_bindings::universe_server_callbacks::is_pvp(UniverseServer& universe, ConnectionId arg1) {
    return universe.is_pvp(arg1);
}

// Set (or unset) the pvp status of a specific user
//
// @param clientId the client id to check
// @param setPvp set pvp status to this bool, defaults to true
// @return nil
std::expected<void, StarException>
lua_bindings::universe_server_callbacks::set_pvp(UniverseServer& universe, ConnectionId arg1,
                                                 std::optional<bool> arg2) {
    ConnectionId client = arg1;
    bool setPvpTo = arg2.value_or(true);
    return universe.set_pvp(client, setPvpTo);
}

std::expected<bool, StarException>
lua_bindings::universe_server_callbacks::is_world_active(UniverseServer& universe,
                                                         String const& worldId) {
    auto id = parse_world_id(worldId);
    if (!id)
        return std::unexpected(std::move(id.error()));
    return universe.is_world_active(*id);
}

std::expected<StringList, StarException>
lua_bindings::universe_server_callbacks::active_worlds(UniverseServer& universe) {
    auto worlds = universe.active_worlds();
    if (!worlds)
        return std::unexpected(std::move(worlds.error()));
    StringList result;
    for (auto const& world : *worlds) {
        auto id = Star::print_world_id(world);
        if (!id)
            return std::unexpected(std::move(id.error()));
        result.push_back(std::move(*id));
    }
    return result;
}

std::expected<RpcPromise<Json>, StarException>
lua_bindings::universe_server_callbacks::send_world_message(UniverseServer& universe,
                                                            String const& worldId,
                                                            String const& message,
                                                            LuaVariadic<Json> args) {
    auto id = parse_world_id(worldId);
    if (!id)
        return std::unexpected(std::move(id.error()));
    return universe.send_world_message(*id, message, JsonArray::from(std::move(args)));
}

std::expected<bool, StarException> lua_bindings::universe_server_callbacks::send_packet(
    UniverseServer& universe, ConnectionId clientId, String const& packetTypeName,
    Json const& args) {
    auto packetType = packet_type_from_name(packetTypeName);
    if (!packetType)
        return std::unexpected(std::move(packetType.error()));
    auto packet = create_packet(universe.root().random(), *packetType, args);
    if (!packet)
        return std::unexpected(std::move(packet.error()));
    return universe.send_packet(clientId, std::move(*packet));
}

std::expected<String, StarException>
lua_bindings::universe_server_callbacks::client_world(UniverseServer& universe,
                                                      ConnectionId clientId) {
    auto world = universe.client_world(clientId);
    if (!world)
        return std::unexpected(std::move(world.error()));
    return Star::print_world_id(*world);
}

std::expected<void, StarException> lua_bindings::universe_server_callbacks::disconnect_client(
    UniverseServer& universe, ConnectionId clientId, std::optional<String> const& reason) {
    return universe.disconnect_client(clientId, reason.value_or(String{}));
}

std::expected<void, StarException>
lua_bindings::universe_server_callbacks::ban_client(UniverseServer& universe, ConnectionId clientId,
                                                    std::optional<String> const& reason, bool banIp,
                                                    bool banUuid, std::optional<int> timeout) {
    return universe.ban_user(clientId, reason.value_or(String{}), std::make_pair(banIp, banUuid),
                             timeout);
}

}  // namespace Star
