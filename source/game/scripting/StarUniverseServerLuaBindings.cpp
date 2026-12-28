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

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_universe_server_callbacks(Root& root, UniverseServer& universe) {
    LuaCallbacks callbacks;

    auto clientBindings = callbacks.register_all(

        bind_callback("uuidForClient",
                      [&universe](ConnectionId client)
                          -> std::expected<std::optional<String>, StarException> {
                          return universe.uuid_for_client(client).transform(
                              [](Uuid const& str) { return str.hex(); });
                      }),
        bind_method<&UniverseServer::client_ids>("clientIds", universe),
        bind_method<&UniverseServer::number_of_clients>("numberOfClients", universe),
        bind_method<&UniverseServer::is_connected_client>("isConnectedClient", universe),
        bind_method<&UniverseServer::client_nick>("clientNick", universe),
        bind_method<&UniverseServer::find_nick>("findNick", universe),
        bind_method<&UniverseServer::client_account>("clientAccount", universe));
    if (!clientBindings)
        return std::unexpected(std::move(clientBindings.error()));

    auto adminBindings = callbacks.register_all(

        bind_method<&UniverseServer::admin_broadcast>("adminBroadcast", universe),
        bind_method<&UniverseServer::admin_whisper>("adminWhisper", universe),
        bind_method<&UniverseServer::is_admin>("isAdmin", universe),
        bind_method<&UniverseServer::is_pvp>("isPvp", universe),
        bind_method<&UniverseServer::set_pvp>("setPvp", universe));
    if (!adminBindings)
        return std::unexpected(std::move(adminBindings.error()));

    auto worldBindings = callbacks.register_all(

        bind_callback("isWorldActive",
                      [&universe](String const& worldId) -> std::expected<bool, StarException> {
                          auto id = parse_world_id(worldId);
                          if (!id)
                              return std::unexpected(std::move(id.error()));
                          return universe.is_world_active(*id);
                      }),
        bind_callback("activeWorlds",
                      [&universe]() -> std::expected<StringList, StarException> {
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
                      }),
        bind_callback("sendWorldMessage",
                      [&universe](String const& worldId, String const& message,
                                  LuaVariadic<Json> args)
                          -> std::expected<RpcPromise<Json>, StarException> {
                          auto id = parse_world_id(worldId);
                          if (!id)
                              return std::unexpected(std::move(id.error()));
                          return universe.send_world_message(*id, message,
                                                             JsonArray::from(std::move(args)));
                      }),
        bind_callback("sendPacket",
                      [&universe](ConnectionId clientId, String const& packetTypeName,
                                  Json const& args) -> std::expected<bool, StarException> {
                          auto packetType = packet_type_from_name(packetTypeName);
                          if (!packetType)
                              return std::unexpected(std::move(packetType.error()));
                          auto packet = create_packet(universe.root().random(), *packetType, args);
                          if (!packet)
                              return std::unexpected(std::move(packet.error()));
                          return universe.send_packet(clientId, std::move(*packet));
                      }),
        bind_callback("clientWorld",
                      [&universe](ConnectionId clientId) -> std::expected<String, StarException> {
                          auto world = universe.client_world(clientId);
                          if (!world)
                              return std::unexpected(std::move(world.error()));
                          return Star::print_world_id(*world);
                      }));
    if (!worldBindings)
        return std::unexpected(std::move(worldBindings.error()));

    auto accessBindings = callbacks.register_all(

        bind_callback("disconnectClient",
                      [&universe](ConnectionId clientId, std::optional<String> const& reason)
                          -> std::expected<void, StarException> {
                          return universe.disconnect_client(clientId, reason.value_or(String{}));
                      }),
        bind_callback("banClient",
                      [&universe](ConnectionId clientId, std::optional<String> const& reason,
                                  bool banIp, bool banUuid, std::optional<int> timeout)
                          -> std::expected<void, StarException> {
                          return universe.ban_user(clientId, reason.value_or(String{}),
                                                   std::make_pair(banIp, banUuid), timeout);
                      }),
        bind_callback("warpClient",
                      [&universe](ConnectionId clientId, String action, std::optional<bool> deploy)
                          -> std::expected<void, StarException> {
                          auto warp = parse_warp_action(action);
                          if (!warp)
                              return std::unexpected(std::move(warp.error()));
                          return universe.client_warp_player(clientId, std::move(*warp),
                                                             deploy.value_or(false));
                      }));
    if (!accessBindings)
        return std::unexpected(std::move(accessBindings.error()));

    auto accountBindings = callbacks.register_all(

        bind_callback("setServerAccount",
                      [&root](String const& account, String const& password,
                              std::optional<bool> admin) -> std::expected<void, StarException> {
                          auto config = root.configuration();
                          if (!config)
                              return std::unexpected(std::move(config.error()));
                          auto users = (*config)->get("serverUsers");
                          if (!users)
                              return std::unexpected(std::move(users.error()));
                          auto serverUsers = users->as<JsonObject>();
                          if (!serverUsers)
                              return std::unexpected(std::move(serverUsers.error()));
                          (*serverUsers)[account] =
                              JsonObject{{"password", password}, {"admin", admin.value_or(false)}};
                          return (*config)->set("serverUsers", std::move(*serverUsers));
                      }),
        bind_callback("removeServerAccount",
                      [&root](String const& account) -> std::expected<void, StarException> {
                          auto config = root.configuration();
                          if (!config)
                              return std::unexpected(std::move(config.error()));
                          auto users = (*config)->get("serverUsers");
                          if (!users)
                              return std::unexpected(std::move(users.error()));
                          auto serverUsers = users->as<JsonObject>();
                          if (!serverUsers)
                              return std::unexpected(std::move(serverUsers.error()));
                          serverUsers->erase(account);
                          return (*config)->set("serverUsers", std::move(*serverUsers));
                      }),
        bind_callback("getServerAccounts",
                      [&root]() -> std::expected<Json, StarException> {
                          auto config = root.configuration();
                          if (!config)
                              return std::unexpected(std::move(config.error()));
                          auto users = (*config)->get("serverUsers");
                          if (!users)
                              return users;
                          auto serverUsers = users->iterate_object();
                          if (!serverUsers)
                              return std::unexpected(std::move(serverUsers.error()));
                          JsonObject result;
                          for (auto const& p : *serverUsers) {
                              auto admin = p.second.get<bool>("admin", false);
                              if (!admin)
                                  return std::unexpected(std::move(admin.error()));
                              result[p.first] = JsonObject{{"admin", *admin}};
                          }
                          return result;
                      }),
        bind_method<&UniverseServer::client_connection_version>("clientOpenProtocolVersion",
                                                                universe));
    if (!accountBindings)
        return std::unexpected(std::move(accountBindings.error()));

    auto universeBindings = callbacks.register_all(

        bind_callback("createCustomWorld",
                      [&root, &universe](String name,
                                         Json templateData) -> std::expected<void, StarException> {
                          auto worldTemplate = WorldTemplate::create(root, templateData);
                          if (!worldTemplate)
                              return std::unexpected(std::move(worldTemplate.error()));
                          return universe.create_custom_world(CustomWorldId(name),
                                                              std::move(*worldTemplate));
                      }),
        bind_callback("createCustomWorldFromConfig",
                      [&root, &universe](String name,
                                         Json worldConfig) -> std::expected<void, StarException> {
                          std::uint64_t worldSeed;
                          auto hasSeed = worldConfig.contains("seed");
                          if (!hasSeed)
                              return std::unexpected(std::move(hasSeed.error()));
                          if (*hasSeed) {
                              auto seed = worldConfig.get<std::uint64_t>("seed");
                              if (!seed)
                                  return std::unexpected(std::move(seed.error()));
                              worldSeed = *seed;
                          } else {
                              worldSeed = root.random().next_u64();
                          }
                          auto worldType = worldConfig.get<String>("type");
                          if (!worldType)
                              return std::unexpected(std::move(worldType.error()));
                          std::expected<std::shared_ptr<VisitableWorldParameters>, StarException>
                              worldParameters;
                          if (auto terrestrialMatch = worldType->equals_ignore_case("Terrestrial");
                              !terrestrialMatch) {
                              return std::unexpected(std::move(terrestrialMatch.error()));
                          } else if (*terrestrialMatch) {
                              auto planetType = worldConfig.get<String>("planetType");
                              if (!planetType)
                                  return std::unexpected(std::move(planetType.error()));
                              auto planetSize = worldConfig.get<String>("planetSize");
                              if (!planetSize)
                                  return std::unexpected(std::move(planetSize.error()));
                              worldParameters =
                                  generate_terrestrial_world_parameters(root, *planetType,
                                                                        *planetSize, worldSeed);
                          } else if (auto asteroidMatch =
                                         worldType->equals_ignore_case("Asteroids");
                                     !asteroidMatch) {
                              return std::unexpected(std::move(asteroidMatch.error()));
                          } else if (*asteroidMatch) {
                              worldParameters =
                                  generate_asteroids_world_parameters(root, worldSeed);
                          } else if (auto dungeonMatch =
                                         worldType->equals_ignore_case("FloatingDungeon");
                                     !dungeonMatch) {
                              return std::unexpected(std::move(dungeonMatch.error()));
                          } else if (*dungeonMatch) {
                              auto dungeonWorld = worldConfig.get<String>("dungeonWorld");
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
                          auto level = worldConfig.opt<float>("level");
                          if (!level)
                              return std::unexpected(std::move(level.error()));
                          if (*level)
                              (*worldParameters)->threatLevel = **level;
                          auto beamUpRule = worldConfig.opt<String>("beamUpRule");
                          if (!beamUpRule)
                              return std::unexpected(std::move(beamUpRule.error()));
                          if (*beamUpRule) {
                              auto rule = enum_value<BEAM_UP_RULE_NAMES>(**beamUpRule);
                              if (!rule)
                                  return std::unexpected(std::move(rule.error()));
                              (*worldParameters)->beamUpRule = *rule;
                          }
                          auto disableDeathDrops =
                              worldConfig.get<bool>("disableDeathDrops", false);
                          if (!disableDeathDrops)
                              return std::unexpected(std::move(disableDeathDrops.error()));
                          (*worldParameters)->disableDeathDrops = *disableDeathDrops;
                          auto skyConfig = worldConfig.get("skyParameters", Json());
                          if (!skyConfig)
                              return std::unexpected(std::move(skyConfig.error()));
                          auto skyParameters = SkyParameters::create(*skyConfig);
                          if (!skyParameters)
                              return std::unexpected(std::move(skyParameters.error()));
                          auto worldTemplate = WorldTemplate::create(root, *worldParameters,
                                                                     *skyParameters, worldSeed);
                          if (!worldTemplate)
                              return std::unexpected(std::move(worldTemplate.error()));
                          return universe.create_custom_world(CustomWorldId(name),
                                                              std::move(*worldTemplate));
                      }),
        bind_callback("sendOwnUniverseMessage",
                      [&universe](String const& message, LuaVariadic<Json> args)
                          -> std::expected<RpcPromise<Json>, StarException> {
                          return universe.send_universe_message(SERVER_CONNECTION_ID, message,
                                                                JsonArray::from(std::move(args)));
                      }),
        bind_callback("sendUniverseMessage",
                      [&universe](ConnectionId const& connection, String const& message,
                                  LuaVariadic<Json> args)
                          -> std::expected<RpcPromise<Json>, StarException> {
                          return universe.send_universe_message(connection, message,
                                                                JsonArray::from(std::move(args)));
                      }),
        bind_callback("connectionId", []() { return SERVER_CONNECTION_ID; }));
    if (!universeBindings)
        return std::unexpected(std::move(universeBindings.error()));

    return callbacks;
}

}  // namespace Star
