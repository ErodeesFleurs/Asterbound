import star.json;
import star.optional;
import star.xx_hash;
import star.json_extra;
import star.game_types;
import star.message_types;
import star.vector;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.ordered_set;
import star.byte_array;
import star.data_stream_devices;

import std;
using ZSTD_CCtx = struct ZSTD_CCtx_s;
using ZSTD_DCtx = struct ZSTD_DCtx_s;
using ZSTD_DStream = ZSTD_DCtx;
using ZSTD_CStream = ZSTD_CCtx;
import star.zstd_compression;
import star.net_compatibility;
import star.file;
import star.format;
import star.output_proxy;
import star.id_map;
import star.math_common;
import star.ordered_map;
import star.casting;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.rpc_promise;
import star.image;
import star.audio;
import star.map;
import star.lexical_cast;
import star.logging;
import star.version;
import star.ref_ptr;
import star.listener;
import star.a_star;
import star.periodic_function;
import star.io_device;
import star.string;
import star.encode;
import star.lua;

import star.universe_client;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.chat_types;
import star.uuid;
import star.warping;
import star.item_descriptor;
import star.quest_descriptor;
import star.ai_types;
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
import star.lua_converters;
import star.lua_game_converters;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.world_client;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe
import star.asset_source;
import star.assets;
import star.root_base;
import star.root;
import star.configuration;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.physics_entity;
import star.anchorable_entity;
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
import star.movement_controller;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.player_factory;
import star.player_log;
import star.host_address;
import star.socket;
import star.tcp;
import star.system_world_client;
import star.player_universe_map;
import star.world_template;
import star.scripted_entity;
import star.status_effect_entity;
import star.effect_emitter;
import star.projectile;

import star.projectile_database;
import star.universe_client_lua_bindings;
import star.celestial_database;

import star.player_storage;
import star.client_context;
import star.statistics;
import star.team_client;

import star.sky;

import star.net_element;

import star.algorithm;
namespace Star {

UniverseClient::UniverseClient(Root& root) : m_root(root), m_storageTriggerDeadline() {}

std::expected<std::shared_ptr<UniverseClient>, StarException>
UniverseClient::create(Root& root, std::shared_ptr<PlayerStorage> player_storage,
                       std::shared_ptr<Statistics> statistics,
                       String const& customWorldStorageDir) {
    auto client = std::shared_ptr<UniverseClient>(new UniverseClient(root));
    client->m_player_storage = std::move(player_storage);
    client->m_statistics = std::move(statistics);
    client->m_customWorldStorageDirectory = customWorldStorageDir;
    client->m_pause = std::make_shared<std::atomic<bool>>(false);
    auto luaRootResult = LuaRoot::create(root);
    if (!luaRootResult)
        return std::unexpected(std::move(luaRootResult.error()));
    auto luaRoot = std::move(*luaRootResult);
    client->m_luaRoot = std::move(luaRoot);
    auto reset = client->reset();
    if (!reset)
        return std::unexpected(std::move(reset.error()));
    return client;
}

UniverseClient::~UniverseClient() {
    if (auto disconnected = disconnect(); !disconnected)
        EmergencyLog::error("Error disconnecting universe client during destruction: {}",
                            disconnected.error().what());
    if (m_luaRoot) {
        if (auto stopped = m_luaRoot->shutdown(); !stopped)
            EmergencyLog::error("Error shutting down universe Lua during destruction: {}",
                                stopped.error().what());
    }
}

Root& UniverseClient::root() const {
    return m_root;
}

std::expected<void, StarException> UniverseClient::setMainPlayer(std::shared_ptr<Player> player) {
    if (isConnected())
        return std::unexpected(
            StarException("Cannot call UniverseClient::setMainPlayer while connected"));
    if (player && player->is_temporary())
        return std::unexpected(
            StarException("A temporary character cannot log in as a new session"));
    if (!m_unsaved_characters.empty()) {
        if (player) {
            auto selected_id = player->uuid();
            if (!selected_id)
                return std::unexpected(std::move(selected_id.error()));
            for (auto const& retained : m_unsaved_characters) {
                auto retained_id = retained->uuid();
                if (!retained_id)
                    return std::unexpected(std::move(retained_id.error()));
                if (*retained_id == *selected_id) {
                    player = retained;
                    break;
                }
            }
        }
        if (auto saved = save_characters(); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    if (m_mainPlayer) {
        auto saved = m_player_storage->save_player(*m_mainPlayer);
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        m_mainPlayer->set_client_context({});
        m_mainPlayer->set_statistics({});
        m_mainPlayer->set_universe_client(std::nullopt);
    }
    m_mainPlayer = std::move(player);
    if (m_mainPlayer) {
        m_mainPlayer->set_client_context(m_client_context);
        m_mainPlayer->set_statistics(m_statistics);
        m_mainPlayer->set_universe_client(std::ref(*this));
        auto uuid_result = m_mainPlayer->uuid();
        if (!uuid_result)
            return std::unexpected(std::move(uuid_result.error()));
        auto uuid = std::move(*uuid_result);
        auto backed_up = m_player_storage->backup_cycle(uuid);
        if (!backed_up)
            return std::unexpected(std::move(backed_up.error()));
        auto saved = m_player_storage->save_player(*m_mainPlayer);
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        return m_player_storage->move_to_front(uuid);
    }
    return {};
}

std::shared_ptr<Player> UniverseClient::mainPlayer() const {
    return m_mainPlayer;
}

std::expected<std::optional<String>, StarException>
UniverseClient::connect(UniverseConnection connection, bool allowAssetsMismatch,
                        String const& account, String const& password, bool const& forceLegacy) {
    auto joined = [&]() -> std::expected<std::optional<String>, StarException> {
        auto assetsResult = m_root.assets();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto initial_input = m_mainPlayer ? m_mainPlayer->input() : std::nullopt;
        auto operation1 = reset();
        if (!operation1)
            return std::unexpected(std::move(operation1.error()));
        m_disconnectReason.reset();
        if (!m_mainPlayer)
            return std::unexpected(
                StarException("Cannot call UniverseClient::connect with no main player"));
        m_mainPlayer->set_input(initial_input);
        auto timeoutJsonResult = assets->json("/client.config:serverConnectTimeout");
        if (!timeoutJsonResult)
            return std::unexpected(std::move(timeoutJsonResult.error()));
        auto timeoutJson = std::move(*timeoutJsonResult);
        auto timeoutResult = timeoutJson.to_uint();
        if (!timeoutResult)
            return std::unexpected(std::move(timeoutResult.error()));
        auto timeout = std::move(*timeoutResult);
        auto operation2 =
            m_root.logger().info("UniverseClient: Connecting to server, packet timeout is {}ms",
                                 timeout);
        if (!operation2)
            return std::unexpected(std::move(operation2.error()));
        auto protocolRequest = std::make_shared<ProtocolRequestPacket>(star_protocol_version);
        if (!forceLegacy)
            protocolRequest->set_compression_mode(PacketCompressionMode::Enabled);
        auto operation3 = connection.pushSingle(std::move(protocolRequest));
        if (!operation3)
            return std::unexpected(std::move(operation3.error()));
        auto operation4 = connection.sendAll(timeout);
        if (!operation4)
            return std::unexpected(std::move(operation4.error()));
        auto operation5 = connection.receiveAny(timeout);
        if (!operation5)
            return std::unexpected(std::move(operation5.error()));
        auto nextPacketResult = connection.pullSingle();
        if (!nextPacketResult)
            return std::unexpected(std::move(nextPacketResult.error()));
        auto nextPacket = std::move(*nextPacketResult);
        auto protocolResponse = as<ProtocolResponsePacket>(nextPacket);
        if (!nextPacket)
            return String("Join failed! Expected ProtocolResponse, but none received");
        if (!protocolResponse) {
            auto type_name = packet_type_name(nextPacket->type());
            if (!type_name)
                return std::unexpected(std::move(type_name.error()));
            return String(
                Star::format("Join failed! Expected ProtocolResponse, got {}", *type_name));
        }
        if (!protocolResponse->allowed)
            return String(Star::format("Join failed! Server does not support connections with "
                                       "protocol version {}",
                                       star_protocol_version));
        VersionNumber peer_version = LEGACY_VERSION;
        bool status_effect_names = false;
        bool legacyServer =
            forceLegacy || protocolResponse->compression_mode() != PacketCompressionMode::Enabled;
        auto socketResult = connection.packetSocket();
        if (!socketResult)
            return std::unexpected(std::move(socketResult.error()));
        auto& socket = socketResult->get();
        if (!legacyServer) {
            auto compressed = as_ref<CompressedPacketSocket>(socket);
            if (protocolResponse->info) {
                auto version = read_open_protocol_version(protocolResponse->info, 1);
                if (!version)
                    return std::unexpected(std::move(version.error()));
                peer_version = *version;
                auto capability =
                    protocolResponse->info.get_bool(STATUS_EFFECT_NAMES_CAPABILITY, false);
                if (!capability)
                    return std::unexpected(std::move(capability.error()));
                status_effect_names = *capability;
                auto compressionNameResult =
                    protocolResponse->info.get_string("compression", "None");
                if (!compressionNameResult)
                    return std::unexpected(std::move(compressionNameResult.error()));
                auto compressionName = std::move(*compressionNameResult);
                if (compressed) {
                    if (!net_compression_mode_names)
                        return std::unexpected(net_compression_mode_names.error());
                    auto compressionResult =
                        net_compression_mode_names->maybe_left(compressionName);
                    if (!compressionResult)
                        return std::unexpected(std::move(compressionResult.error()));
                    auto compression = std::move(*compressionResult);
                    if (!compression)
                        return String(
                            Star::format("Join failed! Unknown net stream connection type '{}'",
                                         compressionName));
                    auto nameResult = net_compression_mode_names->get_right(*compression);
                    if (!nameResult)
                        return std::unexpected(std::move(nameResult.error()));
                    auto name = std::move(*nameResult);
                    auto operation6 =
                        m_root.logger()
                            .info("UniverseClient: Using '{}' network stream compression",
                                  name.get());
                    if (!operation6)
                        return std::unexpected(std::move(operation6.error()));
                    compressed->get().set_compression_stream_enabled(*compression ==
                                                                     NetCompressionMode::Zstd);
                }
            } else {
                peer_version = 1;
                if (compressed) {
                    auto operation7 =
                        m_root.logger().info("UniverseClient: Defaulting to Zstd network stream "
                                             "compression (older server version)");
                    if (!operation7)
                        return std::unexpected(std::move(operation7.error()));
                    compressed->get().set_compression_stream_enabled(true);
                }
            }
        }
        auto rules =
            NetCompatibilityRules(peer_version).with_status_effect_names(status_effect_names);
        socket.set_net_rules(rules);
        auto uuid_result = m_mainPlayer->uuid();
        if (!uuid_result)
            return std::unexpected(std::move(uuid_result.error()));
        auto uuid = std::move(*uuid_result);
        auto nameResult = m_mainPlayer->name();
        if (!nameResult)
            return std::unexpected(std::move(nameResult.error()));
        auto name = std::move(*nameResult);
        auto ship_data_result = m_player_storage->load_ship_data(uuid);
        if (!ship_data_result)
            return std::unexpected(std::move(ship_data_result.error()));
        auto ship_data = std::move(*ship_data_result);
        auto request =
            std::make_shared<ClientConnectPacket>(assets->digest(), allowAssetsMismatch, uuid, name,
                                                  m_mainPlayer->ship_species(),
                                                  std::move(ship_data),
                                                  m_mainPlayer->ship_upgrades(),
                                                  m_mainPlayer->log().intro_complete(), account);
        if (!legacyServer) {
            JsonObject info{{"brand", "Asterbound"},
                            {"openProtocolVersion", OPEN_PROTOCOL_VERSION}};
            // Echo only a capability this server offered; numeric versions are not mutual feature flags.
            if (rules.supports_status_effect_names())
                info.try_emplace(STATUS_EFFECT_NAMES_CAPABILITY, true);
            request->info = std::move(info);
        }
        auto operation8 = connection.pushSingle(std::move(request));
        if (!operation8)
            return std::unexpected(std::move(operation8.error()));
        auto operation9 = connection.sendAll(timeout);
        if (!operation9)
            return std::unexpected(std::move(operation9.error()));
        auto operation10 = connection.receiveAny(timeout);
        if (!operation10)
            return std::unexpected(std::move(operation10.error()));
        auto packetResult = connection.pullSingle();
        if (!packetResult)
            return std::unexpected(std::move(packetResult.error()));
        auto packet = std::move(*packetResult);
        if (auto challenge = as<HandshakeChallengePacket>(packet)) {
            auto operation11 = m_root.logger().info("UniverseClient: Sending Handshake Response");
            if (!operation11)
                return std::unexpected(std::move(operation11.error()));
            auto operation12 = connection.pushSingle(std::make_shared<HandshakeResponsePacket>(
                HandshakeResponsePacket::password_digest(password, account,
                                                         challenge->password_salt)));
            if (!operation12)
                return std::unexpected(std::move(operation12.error()));
            auto operation13 = connection.sendAll(timeout);
            if (!operation13)
                return std::unexpected(std::move(operation13.error()));
            auto operation14 = connection.receiveAny(timeout);
            if (!operation14)
                return std::unexpected(std::move(operation14.error()));
            auto responseResult = connection.pullSingle();
            if (!responseResult)
                return std::unexpected(std::move(responseResult.error()));
            auto response = std::move(*responseResult);
            packet = std::move(response);
        }
        if (auto success = as<ConnectSuccessPacket>(packet)) {
            m_universeClock = std::make_shared<Clock>();
            auto context = ClientContext::create(m_root.logger(), success->server_uuid, uuid,
                                                 success->client_id, rules);
            if (!context)
                return std::unexpected(std::move(context.error()));
            m_client_context = std::move(*context);
            m_teamClient = std::make_shared<TeamClient>(m_root, m_mainPlayer, m_client_context);
            m_mainPlayer->set_client_context(m_client_context);
            m_mainPlayer->set_statistics(m_statistics);
            m_mainPlayer->set_universe_client(std::ref(*this));
            auto worldResult = WorldClient::create(m_root, m_mainPlayer, m_luaRoot, *this);
            if (!worldResult)
                return std::unexpected(std::move(worldResult.error()));
            auto world = std::move(*worldResult);
            m_worldClient = std::move(world);
            m_worldClient->clientState().setNetCompatibilityRules(rules);
            m_worldClient->setAsyncLighting(true);
            m_connection = std::move(connection);
            auto celestialResult =
                CelestialSlaveDatabase::create(assets, m_root.random(),
                                               std::move(success->celestial_information));
            if (!celestialResult)
                return std::unexpected(std::move(celestialResult.error()));
            auto celestial = std::move(*celestialResult);
            m_celestial_database = std::move(celestial);
            auto systemResult =
                SystemWorldClient::create(m_root, m_universeClock, m_celestial_database,
                                          m_mainPlayer->universe_map());
            if (!systemResult)
                return std::unexpected(std::move(systemResult.error()));
            auto system = std::move(*systemResult);
            m_systemWorldClient = std::move(system);
            auto operation15 =
                m_root.logger().info("UniverseClient: Joined {} server as client {}",
                                     legacyServer ? "Starbound" : "OpenStarbound-compatible",
                                     success->client_id);
            if (!operation15)
                return std::unexpected(std::move(operation15.error()));
            return {};
        }
        if (auto failure = as<ConnectFailurePacket>(packet)) {
            auto operation16 =
                m_root.logger().error("UniverseClient: Join failed: {}", failure->reason);
            if (!operation16)
                return std::unexpected(std::move(operation16.error()));
            return failure->reason;
        }
        if (packet) {
            auto type_name = packet_type_name(packet->type());
            if (!type_name)
                return std::unexpected(std::move(type_name.error()));
            return String(
                Star::format("Join failed! Expected ConnectSuccess/Failure, got {}", *type_name));
        }
        return String("Join failed! Expected ConnectSuccess/Failure, but none received");
    }();
    if (!joined && (m_connection || m_worldClient || m_client_context)) {
        auto cleared = reset();
        if (!cleared)
            return std::unexpected(joined.error().with_context(
                Star::format("Error rolling back universe connection: {}",
                             cleared.error().what())));
    }
    return joined;
}

bool UniverseClient::isConnected() const {
    return m_connection && m_connection->isOpen();
}

std::expected<void, StarException> UniverseClient::disconnect() {
    auto drained = [&]() -> std::expected<void, StarException> {
        auto assetsResult = m_root.assets();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto timeoutJsonResult = assets->json("/client.config:serverDisconnectTimeout");
        if (!timeoutJsonResult)
            return std::unexpected(std::move(timeoutJsonResult.error()));
        auto timeoutJson = std::move(*timeoutJsonResult);
        auto timeoutResult = timeoutJson.to_int();
        if (!timeoutResult)
            return std::unexpected(std::move(timeoutResult.error()));
        auto timeout = std::move(*timeoutResult);
        if (isConnected()) {
            auto operation17 = m_root.logger().info("UniverseClient: Client disconnecting...");
            if (!operation17)
                return std::unexpected(std::move(operation17.error()));
            auto operation18 =
                m_connection->pushSingle(std::make_shared<ClientDisconnectRequestPacket>());
            if (!operation18)
                return std::unexpected(std::move(operation18.error()));
        }
        while (m_connection) {
            auto operation19 = m_connection->sendAll(timeout);
            if (!operation19)
                return std::unexpected(std::move(operation19.error()));
            auto receivedResult = m_connection->receiveAny(timeout);
            if (!receivedResult)
                return std::unexpected(std::move(receivedResult.error()));
            auto received = std::move(*receivedResult);
            if (!received)
                break;
            auto packetsResult = m_connection->pull();
            if (!packetsResult)
                return std::unexpected(std::move(packetsResult.error()));
            auto packets = std::move(*packetsResult);
            auto operation20 = handlePackets(packets);
            if (!operation20)
                return std::unexpected(std::move(operation20.error()));
        }
        return {};
    }();
    m_root.timing().time_scale = 1.0f;
    auto cleared = reset();
    if (m_mainPlayer)
        m_mainPlayer->set_universe_client(std::nullopt);
    m_mainPlayer.reset();
    if (!drained) {
        if (!cleared)
            return std::unexpected(drained.error().with_context(
                Star::format("Error resetting disconnected universe: {}", cleared.error().what())));
        return std::unexpected(std::move(drained.error()));
    }
    return cleared;
}

std::optional<String> UniverseClient::disconnectReason() const {
    return m_disconnectReason;
}

std::expected<unsigned, StarException> UniverseClient::connectionVersion() {
    if (!m_connection)
        return std::unexpected(StarException("Universe client is not connected"));
    auto socketResult = m_connection->packetSocket();
    if (!socketResult)
        return std::unexpected(std::move(socketResult.error()));
    auto socket = std::move(*socketResult);
    return socket.get().net_rules().version();
}

std::shared_ptr<WorldClient> UniverseClient::worldClient() const {
    return m_worldClient;
}

std::shared_ptr<SystemWorldClient> UniverseClient::systemWorldClient() const {
    return m_systemWorldClient;
}

std::expected<void, StarException> UniverseClient::update(float dt) {
    auto assetsResult = m_root.assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    if (!isConnected())
        return {};
    if (!m_warping && std::holds_alternative<std::monostate>(m_pendingWarp)) {
        if (auto request = m_mainPlayer->pull_pending_warp()) {
            auto actionResult = parseWarpAction(request->action);
            if (!actionResult)
                return std::unexpected(std::move(actionResult.error()));
            auto action = std::move(*actionResult);
            auto operation42 = warpPlayer(action, bool(request->animation),
                                          request->animation.value_or("default"), request->deploy);
            if (!operation42)
                return std::unexpected(std::move(operation42.error()));
        }
    }
    if (!std::holds_alternative<std::monostate>(m_pendingWarp)) {
        auto versionResult = connectionVersion();
        if (!versionResult)
            return std::unexpected(std::move(versionResult.error()));
        auto version = std::move(*versionResult);
        if (version < 15) {
            if (std::holds_alternative<WarpToWorld>(m_pendingWarp)) {
                auto const& target = std::get<WarpToWorld>(m_pendingWarp);
                if (std::holds_alternative<CustomWorldId>(target.world) ||
                    std::holds_alternative<ClientCustomWorldId>(target.world)) {
                    auto operation43 = m_root.logger().warn(
                        "Attempting to warp to a custom world on an old server, cancelling.");
                    if (!operation43)
                        return std::unexpected(std::move(operation43.error()));
                    m_pendingWarp = WarpAction();
                    m_warping.reset();
                    m_warp_delay.reset();
                }
            }
        }
    }
    if (!std::holds_alternative<std::monostate>(m_pendingWarp) &&
        ((m_warping && !m_mainPlayer->is_teleporting_out()) ||
         (!m_warping && m_warp_delay.tick(dt)))) {
        auto operation44 = m_connection->pushSingle(
            std::make_shared<PlayerWarpPacket>(std::exchange(m_pendingWarp, {}),
                                               m_mainPlayer->is_deploying()));
        if (!operation44)
            return std::unexpected(std::move(operation44.error()));
        m_warp_delay.reset();
        m_warp_request_pending = true;
        m_warp_result_received = false;
        m_warp_request_world_generation = m_character_world_generation;
        if (m_warping) {
            auto minimumJsonResult = assets->json("/client.config:playerWarpCinemaMinimumTime");
            if (!minimumJsonResult)
                return std::unexpected(std::move(minimumJsonResult.error()));
            auto minimumJson = std::move(*minimumJsonResult);
            auto minimumResult = minimumJson.to_float();
            if (!minimumResult)
                return std::unexpected(std::move(minimumResult.error()));
            auto minimum = std::move(*minimumResult);
            m_warp_cinema_cancel_timer = GameTimer(minimum);
            String path = m_mainPlayer->is_deploying()
                              ? std::string_view("/client.config:deployCinematic")
                              : std::string_view("/client.config:warpCinematic");
            auto cinematicPathJsonResult = assets->json(path);
            if (!cinematicPathJsonResult)
                return std::unexpected(std::move(cinematicPathJsonResult.error()));
            auto cinematicPathJson = std::move(*cinematicPathJsonResult);
            auto cinematicPathResult = cinematicPathJson.to_string();
            if (!cinematicPathResult)
                return std::unexpected(std::move(cinematicPathResult.error()));
            auto cinematicPath = std::move(*cinematicPathResult);
            cinematicPath =
                cinematicPath.replace_tags(StringMap<String>{{"species", m_mainPlayer->species()}});
            auto baseResult = assets->json(path + "Base");
            if (!baseResult)
                return std::unexpected(std::move(baseResult.error()));
            auto base = std::move(*baseResult);
            auto cinematicResult = assets->json(cinematicPath);
            if (!cinematicResult)
                return std::unexpected(std::move(cinematicResult.error()));
            auto cinematic = std::move(*cinematicResult);
            auto merged = json_merge(base, cinematic);
            auto operation45 = m_mainPlayer->set_pending_cinematic(merged);
            if (!operation45)
                return std::unexpected(std::move(operation45.error()));
        }
    }
    if (m_warp_cinema_cancel_timer) {
        m_warp_cinema_cancel_timer->tick(m_root.timing().time_step);
        if (m_warp_cinema_cancel_timer->ready() && !m_warping) {
            m_warp_cinema_cancel_timer.reset();
            auto operation46 = m_mainPlayer->set_pending_cinematic(Json());
            if (!operation46)
                return std::unexpected(std::move(operation46.error()));
            auto operation47 = m_mainPlayer->teleport_in();
            if (!operation47)
                return std::unexpected(std::move(operation47.error()));
        }
    }
    auto operation48 = m_connection->receive();
    if (!operation48)
        return std::unexpected(std::move(operation48.error()));
    auto handled = [&]() -> std::expected<void, StarException> {
        auto packetsResult = m_connection->pull();
        if (!packetsResult)
            return std::unexpected(std::move(packetsResult.error()));
        auto packets = std::move(*packetsResult);
        return handlePackets(packets);
    }();
    if (!handled) {
        auto logged =
            m_root.logger().error_exception("Exception caught handling incoming server packets",
                                            ExceptionDiagnostic(handled.error()));
        auto cleared = reset();
        if (!m_disconnectReason)
            m_disconnectReason = "Exception caught handling incoming server packets, check log";
        if (!logged) {
            auto error = logged.error().with_context(
                Star::format("Original server packet failure: {}", handled.error().what()));
            if (!cleared)
                error = error.with_context(
                    Star::format("Error resetting failed universe: {}", cleared.error().what()));
            return std::unexpected(std::move(error));
        }
        if (!cleared)
            return std::unexpected(cleared.error().with_context(
                Star::format("Original server packet failure: {}", handled.error().what())));
    }
    if (!isConnected())
        return {};
    m_root.logMap().set("universe_time_client", m_universeClock->time());
    auto operation49 = m_statistics->update();
    if (!operation49)
        return std::unexpected(std::move(operation49.error()));
    if (!*m_pause) {
        auto operation50 = m_worldClient->update(dt);
        if (!operation50)
            return std::unexpected(std::move(operation50.error()));
        for (auto&& p : m_scriptContexts) {
            auto operation51 = recover_lua_script_error(p.second->update());
            if (!operation51)
                return std::unexpected(std::move(operation51.error()));
        }
    }
    auto operation52 = m_connection->push(m_worldClient->getOutgoingPackets());
    if (!operation52)
        return std::unexpected(std::move(operation52.error()));
    auto versionResult = connectionVersion();
    if (!versionResult)
        return std::unexpected(std::move(versionResult.error()));
    auto version = std::move(*versionResult);
    if (version >= 16) {
        for (auto& p : m_subWorldThreads) {
            auto operation53 = m_connection->push(p.second->pullOutgoingPackets());
            if (!operation53)
                return std::unexpected(std::move(operation53.error()));
        }
    }
    for (auto const& uuid : m_universeMessagePromises.keys()) {
        auto& promise = m_universeMessagePromises[uuid];
        auto finishedResult = promise.finished();
        if (!finishedResult)
            return std::unexpected(std::move(finishedResult.error()));
        auto finished = std::move(*finishedResult);
        if (!finished)
            continue;
        auto succeededResult = promise.succeeded();
        if (!succeededResult)
            return std::unexpected(std::move(succeededResult.error()));
        auto succeeded = std::move(*succeededResult);
        if (succeeded) {
            auto resultResult = promise.result();
            if (!resultResult)
                return std::unexpected(std::move(resultResult.error()));
            auto result = std::move(*resultResult);
            if (!result)
                return std::unexpected(StarException("Completed universe message has no result"));
            auto operation54 = m_connection->pushSingle(
                std::make_shared<UniverseMessageResponse>(std::move(*result), uuid));
            if (!operation54)
                return std::unexpected(std::move(operation54.error()));
        } else {
            auto errorResult = promise.error();
            if (!errorResult)
                return std::unexpected(std::move(errorResult.error()));
            auto error = std::move(*errorResult);
            if (!error)
                return std::unexpected(StarException("Failed universe message has no error"));
            auto operation55 = m_connection->pushSingle(
                std::make_shared<UniverseMessageResponse>(std::unexpected(std::move(*error)),
                                                          uuid));
            if (!operation55)
                return std::unexpected(std::move(operation55.error()));
        }
        m_universeMessagePromises.remove(uuid);
    }
    List<Message> messages;
    {
        std::unique_lock locker(m_messageMutex, std::defer_lock);
        lock_with_diagnostics(locker);
        messages = std::move(m_universeMessages);
    }
    for (std::size_t i = 0; i != messages.size(); ++i) {
        auto& message = messages[i];
        auto keeper =
            std::holds_alternative<RpcPromiseKeeper<Json>>(message.keeper)
                ? std::optional{std::ref(std::get<RpcPromiseKeeper<Json>>(message.keeper))}
                : std::nullopt;
        auto delivered = [&]() -> std::expected<void, StarException> {
            if (!keeper)
                return std::unexpected(
                    StarException("Universe client message requires a local response keeper"));
            auto responseResult = receive_message(message.message, true, message.args);
            if (!responseResult)
                return std::unexpected(std::move(responseResult.error()));
            auto response = std::move(*responseResult);
            if (!response)
                return keeper->get().fail("Message not handled by universe");
            if (std::holds_alternative<Json>(*response))
                return keeper->get().fulfill(std::get<Json>(std::move(*response)));
            return keeper->get().chain(std::get<RpcPromise<Json>>(std::move(*response)));
        }();
        if (!delivered) {
            auto error = std::move(delivered.error());
            if (keeper) {
                auto failed = keeper->get().fail(String(std::string_view(error.what())));
                if (!failed)
                    error = error.with_context(
                        Star::format("Error rejecting failed universe message: {}",
                                     failed.error().what()));
            }
            std::unique_lock locker(m_messageMutex, std::defer_lock);
            lock_with_diagnostics(locker);
            messages.erase(messages.begin(), messages.begin() + i + 1);
            messages.append_range(std::move(m_universeMessages));
            m_universeMessages = std::move(messages);
            return std::unexpected(std::move(error));
        }
    }
    if (!*m_pause) {
        auto operation59 = m_systemWorldClient->update(dt);
        if (!operation59)
            return std::unexpected(std::move(operation59.error()));
    }
    auto operation60 = m_connection->push(m_systemWorldClient->pullOutgoingPackets());
    if (!operation60)
        return std::unexpected(std::move(operation60.error()));
    auto operation61 = m_teamClient->update();
    if (!operation61)
        return std::unexpected(std::move(operation61.error()));
    for (auto& result : m_teamClient->pullInviteResults()) {
        String printout;
        if (std::holds_alternative<std::pair<String, bool>>(result)) {
            auto const& pair = std::get<std::pair<String, bool>>(result);
            printout = pair.second
                           ? Star::format("Invited {}", pair.first)
                           : Star::format("Couldn't find anyone to invite named {}", pair.first);
        } else if (std::holds_alternative<StringList>(result)) {
            auto const& invited = std::get<StringList>(result);
            for (std::size_t i = 0; i != invited.size(); ++i) {
                if (!printout.empty())
                    printout += i == invited.size() - 1 ? std::string_view("^reset;, and ")
                                                        : std::string_view("^reset;, ");
                printout += invited[i];
            }
            printout = "Invited " + printout;
        }
        m_pending_messages.emplace_back(MessageContext{MessageContext::CommandResult}, 0, "",
                                        printout);
    }
    auto context_update_result = m_client_context->write_update();
    if (!context_update_result)
        return std::unexpected(std::move(context_update_result.error()));
    auto context_update = std::move(*context_update_result);
    if (!context_update.empty()) {
        auto operation62 = m_connection->pushSingle(
            std::make_shared<ClientContextUpdatePacket>(std::move(context_update)));
        if (!operation62)
            return std::unexpected(std::move(operation62.error()));
    }
    auto requests = m_celestial_database->pull_requests();
    if (!requests.empty()) {
        auto operation63 =
            m_connection->pushSingle(std::make_shared<CelestialRequestPacket>(std::move(requests)));
        if (!operation63)
            return std::unexpected(std::move(operation63.error()));
    }
    auto operation64 = m_connection->send();
    if (!operation64)
        return std::unexpected(std::move(operation64.error()));
    if (std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() +
                                                                std::chrono::microseconds(500)) >=
        m_storageTriggerDeadline) {
        if (auto saved = save_characters(); !saved)
            return std::unexpected(std::move(saved.error()));
        if (m_mainPlayer && !m_mainPlayer->is_temporary()) {
            auto originalResult = playerIsOriginal();
            if (!originalResult)
                return std::unexpected(std::move(originalResult.error()));
            auto original = std::move(*originalResult);
            if (original) {
                auto uuid_result = m_mainPlayer->uuid();
                if (!uuid_result)
                    return std::unexpected(std::move(uuid_result.error()));
                auto uuid = std::move(*uuid_result);
                auto operation66 = m_player_storage->move_to_front(uuid);
                if (!operation66)
                    return std::unexpected(std::move(operation66.error()));
            }
        }
        auto intervalJsonResult = assets->json("/client.config:storageTriggerInterval");
        if (!intervalJsonResult)
            return std::unexpected(std::move(intervalJsonResult.error()));
        auto intervalJson = std::move(*intervalJsonResult);
        auto intervalResult = intervalJson.to_uint();
        if (!intervalResult)
            return std::unexpected(std::move(intervalResult.error()));
        auto interval = std::move(*intervalResult);
        m_storageTriggerDeadline =
            std::chrono::time_point_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() + std::chrono::microseconds(500)) +
            std::chrono::milliseconds(interval);
        // Closing a world runs script teardown. Keep iterators out of the shutdown path.
        for (auto const& id : m_subWorldThreads.keys()) {
            auto entryResult = m_subWorldThreads.get(id);
            if (!entryResult)
                return std::unexpected(std::move(entryResult.error()));
            auto entry = std::move(*entryResult);
            auto thread = entry.get();
            if (thread->errorOccurred() || thread->shouldExpire()) {
                auto operation67 =
                    m_root.logger().info("UniverseClient: Cleaning up subworld {}.", id);
                if (!operation67)
                    return std::unexpected(std::move(operation67.error()));
                auto stopped = thread->stop();
                auto drained = thread->clearMessages();
                auto closed = thread->executeAction(
                    [](WorldClientThread&,
                       WorldClient& world) -> std::expected<void, StarException> {
                        return world.close();
                    });
                m_subWorldThreads.remove(id);
                if (!stopped)
                    return std::unexpected(std::move(stopped.error()));
                if (!drained)
                    return std::unexpected(std::move(drained.error()));
                if (!closed)
                    return std::unexpected(std::move(closed.error()));
                if (m_subWorlds.contains_left(id)) {
                    m_subWorlds.erase_left(id);
                    auto operation68 = m_connection->pushSingle(
                        std::make_shared<ClientSubWorldRequest>(id, WorldId()));
                    if (!operation68)
                        return std::unexpected(std::move(operation68.error()));
                }
            }
        }
    }
    if (!m_worldClient->mainPlayerDead() || m_mainPlayer->mode_config().permadeath) {
        m_respawnWarped = m_respawning = false;
    } else if (m_respawning) {
        if (m_respawn_timer.tick(dt)) {
            bool ownShip = playerOnOwnShip();
            if (ownShip || m_worldClient->respawnInWorld()) {
                auto operation69 = m_worldClient->reviveMainPlayer();
                if (!operation69)
                    return std::unexpected(std::move(operation69.error()));
                m_respawning = false;
            } else if (!ownShip && !m_respawnWarped) {
                if (m_respawn_timer.duration > 0.f) {
                    auto cinematic =
                        assets->json("/client.config:respawnCinematic")
                            .and_then([](Json const& value) { return value.to_string(); });
                    if (!cinematic)
                        return std::unexpected(std::move(cinematic.error()));
                    auto mode = enum_name<player_mode_names>(m_mainPlayer->mode_type());
                    if (!mode)
                        return std::unexpected(std::move(mode.error()));
                    auto path = cinematic->replace_tags(
                        StringMap<String>{{"species", m_mainPlayer->species()},
                                          {"mode", String(*mode)}});
                    if (auto result = m_mainPlayer->set_pending_cinematic(Json(std::move(path)));
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
                m_respawnWarped = true;
                m_pendingWarp = WarpAlias::OwnShip;
                m_warp_delay.reset();
                m_respawning = false;
            }
        }
    } else if (m_respawnWarped) {
        if (m_respawn_timer.tick(dt) && playerOnOwnShip()) {
            auto operation71 = m_worldClient->reviveMainPlayer();
            if (!operation71)
                return std::unexpected(std::move(operation71.error()));
            m_respawnWarped = m_respawning = false;
        }
    } else {
        m_respawning = true;
        m_respawn_timer.reset();
    }
    m_celestial_database->cleanup();
    if (auto stats = m_connection->incomingStats()) {
        m_root.logMap().set("net_total_incoming",
                            Star::format("{:4.3f} kB/s", stats->bytes_per_second / 1000.f));
        auto type_name = packet_type_name(stats->worst_packet_type);
        if (!type_name)
            return std::unexpected(std::move(type_name.error()));
        m_root.logMap().set("net_worst_incoming",
                            Star::format("^cyan;{}^reset; ({:4.3f} kB/s)", *type_name,
                                         float(stats->worst_packet_size) / 1000.f));
    }
    if (auto stats = m_connection->outgoingStats()) {
        m_root.logMap().set("net_total_outgoing",
                            Star::format("{:4.3f} kB/s", stats->bytes_per_second / 1000.f));
        auto type_name = packet_type_name(stats->worst_packet_type);
        if (!type_name)
            return std::unexpected(std::move(type_name.error()));
        m_root.logMap().set("net_worst_outgoing",
                            Star::format("^cyan;{}^reset; ({:4.3f} kB/s)", *type_name,
                                         float(stats->worst_packet_size) / 1000.f));
    }
    return process_character_requests();
}

std::optional<BeamUpRule> UniverseClient::beamUpRule() const {
    if (auto worldTemplate = currentTemplate())
        if (auto parameters = worldTemplate->worldParameters())
            return parameters->beamUpRule;

    return {};
}

std::expected<bool, StarException> UniverseClient::canBeamUp() const {
    auto world = m_client_context->player_world_id();
    if (std::holds_alternative<std::monostate>(world) ||
        std::holds_alternative<ClientShipWorldId>(world))
        return false;
    if (m_mainPlayer->is_admin())
        return true;
    if (m_mainPlayer->is_dead() || m_mainPlayer->is_teleporting())
        return false;
    auto rule = beamUpRule();
    if (rule == BeamUpRule::Anywhere || rule == BeamUpRule::AnywhereWithWarning)
        return true;
    if (rule == BeamUpRule::Surface) {
        if (m_mainPlayer->mode_config().allow_beam_up_underground)
            return true;
        return m_mainPlayer->is_outside();
    }
    return false;
}

std::expected<bool, StarException> UniverseClient::canBeamDown(bool deploy) const {
    auto orbit = m_client_context->orbit_warp_action();
    if (!orbit || flying())
        return false;
    if (!deploy && orbit->second == WarpMode::DeployOnly)
        return false;
    if (deploy) {
        if (orbit->second == WarpMode::BeamOnly)
            return false;
        auto canDeployResult = m_mainPlayer->can_deploy();
        if (!canDeployResult)
            return std::unexpected(std::move(canDeployResult.error()));
        auto canDeploy = std::move(*canDeployResult);
        if (!canDeploy)
            return false;
    }
    if (m_mainPlayer->is_admin())
        return true;
    return !m_mainPlayer->is_dead() && !m_mainPlayer->is_teleporting() &&
           m_client_context->has_ship_capability("teleport");
}

std::expected<bool, StarException> UniverseClient::canBeamToTeamShip() const {
    auto world = m_client_context->player_world_id();
    if (std::holds_alternative<std::monostate>(world))
        return false;
    if (m_mainPlayer->is_admin())
        return true;
    auto beamUpResult = canBeamUp();
    if (!beamUpResult)
        return std::unexpected(std::move(beamUpResult.error()));
    auto beamUp = std::move(*beamUpResult);
    if (beamUp)
        return true;
    return std::holds_alternative<ClientShipWorldId>(world) &&
           m_client_context->has_ship_capability("teleport");
}

std::expected<bool, StarException> UniverseClient::canTeleport() const {
    if (m_mainPlayer->is_admin())
        return true;
    if (std::holds_alternative<ClientShipWorldId>(m_client_context->player_world_id()))
        return !flying() && m_client_context->has_ship_capability("teleport");
    return m_mainPlayer->can_use_tool();
}

std::expected<void, StarException> UniverseClient::warpPlayer(WarpAction const& warpAction,
                                                              bool animate,
                                                              String const& animationType,
                                                              bool deploy) {
    if (m_warping || m_warp_request_pending || m_respawning || m_changing_character)
        return {};
    auto operation21 = m_mainPlayer->stop_lounging();
    if (!operation21)
        return std::unexpected(std::move(operation21.error()));
    if (std::holds_alternative<WarpToWorld>(warpAction)) {
        auto const& world = std::get<WarpToWorld>(warpAction);
        if (std::holds_alternative<std::monostate>(world.world) || world.world == player_world()) {
            if (std::holds_alternative<SpawnTargetPosition>(world.target))
                return m_mainPlayer->move_to(std::get<SpawnTargetPosition>(world.target));
        }
    }
    if (animate) {
        auto operation22 = m_mainPlayer->teleport_out(animationType, deploy);
        if (!operation22)
            return std::unexpected(std::move(operation22.error()));
        m_warping = warpAction;
        m_warp_delay.reset();
    }
    m_pendingWarp = warpAction;
    return {};
}

std::expected<void, StarException> UniverseClient::flyShip(Vec3I const& system,
                                                           SystemLocation const& destination,
                                                           Json const& settings) {
    if (!m_connection)
        return std::unexpected(StarException("Universe client is not connected"));
    return m_connection->pushSingle(std::make_shared<FlyShipPacket>(system, destination, settings));
}

std::shared_ptr<CelestialDatabase> UniverseClient::celestial_database() {
    return m_celestial_database;
}

CelestialCoordinate UniverseClient::ship_coordinate() const {
    return m_client_context->ship_coordinate();
}

bool UniverseClient::playerOnOwnShip() const {
    auto world = player_world();
    return std::holds_alternative<ClientShipWorldId>(world) &&
           std::get<ClientShipWorldId>(world) == m_client_context->player_uuid();
}

std::expected<bool, StarException> UniverseClient::playerIsOriginal() const {
    auto uuidResult = mainPlayer()->uuid();
    if (!uuidResult)
        return std::unexpected(std::move(uuidResult.error()));
    auto uuid = std::move(*uuidResult);
    return m_client_context->player_uuid() == uuid;
}

WorldId UniverseClient::player_world() const {
    // Before the connect handshake has been answered there is no client context
    // yet, and a caller (UI, Lua, the warp path below) can ask this question
    // anyway, so report "no world" instead of dereferencing a null context.
    if (auto client_context = m_client_context)
        return client_context->player_world_id();

    return {};
}

bool UniverseClient::isAdmin() const {
    return m_mainPlayer->is_admin();
}

Uuid UniverseClient::teamUuid() const {
    if (auto team = m_teamClient->currentTeam())
        return *team;
    return m_client_context->player_uuid();
}

std::shared_ptr<WorldTemplate const> UniverseClient::currentTemplate() const {
    return m_worldClient->currentTemplate();
}

std::shared_ptr<Sky const> UniverseClient::currentSky() const {
    return m_worldClient->currentSky();
}

bool UniverseClient::flying() const {
    if (auto sky = currentSky())
        return sky->flying();
    return false;
}

std::expected<void, StarException> UniverseClient::send_chat(String const& text,
                                                             ChatSendMode send_mode,
                                                             std::optional<bool> speak,
                                                             std::optional<JsonObject> data) {
    auto command_result = text.starts_with("/");
    if (!command_result)
        return std::unexpected(std::move(command_result.error()));
    auto command = std::move(*command_result);
    if (speak.value_or(!command)) {
        auto operation23 = m_mainPlayer->add_chat_message(text);
        if (!operation23)
            return std::unexpected(std::move(operation23.error()));
    }
    auto packet = std::make_shared<ChatSendPacket>(text, send_mode);
    if (data)
        packet->data = std::move(*data);
    if (!m_connection)
        return std::unexpected(StarException("Universe client is not connected"));
    return m_connection->pushSingle(std::move(packet));
}

List<ChatReceivedMessage> UniverseClient::pull_chat_messages() {
    return std::exchange(m_pending_messages, {});
}

std::uint16_t UniverseClient::players() {
    return m_serverInfo.transform([](auto const& info) { return info.players; }).value_or(1);
}

std::uint16_t UniverseClient::maxPlayers() {
    return m_serverInfo.transform([](auto const& info) { return info.maxPlayers; }).value_or(1);
}

std::expected<void, StarException> UniverseClient::setLuaCallbacks(String const& groupName,
                                                                   LuaCallbacks const& callbacks) {
    m_luaRoot->add_callbacks(groupName, callbacks);
    return {};
}

std::expected<void, StarException> UniverseClient::restartLua() {
    auto operation24 = m_luaRoot->restart();
    if (!operation24)
        return std::unexpected(std::move(operation24.error()));
    auto assetsResult = m_root.assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    auto configResult = assets->json("/client.config");
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = std::move(*configResult);
    auto pauseResult = config.get_float("luaGcPause");
    if (!pauseResult)
        return std::unexpected(std::move(pauseResult.error()));
    auto pause = std::move(*pauseResult);
    auto stepResult = config.get_float("luaGcStepMultiplier");
    if (!stepResult)
        return std::unexpected(std::move(stepResult.error()));
    auto step = std::move(*stepResult);
    m_luaRoot->tune_auto_garbage_collection(pause, step);
    auto configurationResult = m_root.configuration();
    if (!configurationResult)
        return std::unexpected(std::move(configurationResult.error()));
    auto configuration = std::move(*configurationResult);
    auto enable_result = configuration->get_path("safe.enableImGui");
    if (!enable_result)
        return std::unexpected(std::move(enable_result.error()));
    auto enable = std::move(*enable_result);
    if (enable) {
        auto enabledResult = enable.to_bool();
        if (!enabledResult)
            return std::unexpected(std::move(enabledResult.error()));
        auto enabled = std::move(*enabledResult);
        if (enabled)
            return m_luaRoot->lua_engine().add_imgui();
    }
    return {};
}

std::expected<void, StarException> UniverseClient::startLuaScripts() {
    auto started = [&]() -> std::expected<void, StarException> {
        auto assetsResult = m_root.assets();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto contextsJsonResult = assets->json("/client.config:universeScriptContexts");
        if (!contextsJsonResult)
            return std::unexpected(std::move(contextsJsonResult.error()));
        auto contextsJson = std::move(*contextsJsonResult);
        auto contextsResult = contextsJson.to_object();
        if (!contextsResult)
            return std::unexpected(std::move(contextsResult.error()));
        auto contexts = std::move(*contextsResult);
        for (auto&& p : contexts) {
            auto script = std::make_shared<ScriptComponent>(m_root);
            auto operation25 = script->set_lua_root(m_luaRoot);
            if (!operation25)
                return std::unexpected(std::move(operation25.error()));
            auto scriptsJsonResult = p.second.to_array();
            if (!scriptsJsonResult)
                return std::unexpected(std::move(scriptsJsonResult.error()));
            auto scriptsJson = std::move(*scriptsJsonResult);
            auto scriptsResult = json_to_string_list(scriptsJson);
            if (!scriptsResult)
                return std::unexpected(std::move(scriptsResult.error()));
            auto scripts = std::move(*scriptsResult);
            auto operation26 = script->set_scripts(std::move(scripts));
            if (!operation26)
                return std::unexpected(std::move(operation26.error()));
            auto callbacksResult = lua_bindings::makeUniverseClientThreadCallbacks(m_root, *this);
            if (!callbacksResult)
                return std::unexpected(std::move(callbacksResult.error()));
            auto callbacks = std::move(*callbacksResult);
            auto operation27 = script->add_thread_callbacks("universe", std::move(callbacks));
            if (!operation27)
                return std::unexpected(std::move(operation27.error()));
            auto character_callbacks = lua_bindings::make_client_character_callbacks(*this);
            if (!character_callbacks)
                return std::unexpected(std::move(character_callbacks.error()));
            if (auto added = script->add_callbacks("client", std::move(*character_callbacks));
                !added)
                return std::unexpected(std::move(added.error()));
            m_scriptContexts.set(p.first, script);
            auto operation28 = recover_lua_script_error(script->init());
            if (!operation28)
                return std::unexpected(std::move(operation28.error()));
        }
        return {};
    }();
    if (!started) {
        auto stopped = stopLua();
        if (!stopped)
            return std::unexpected(started.error().with_context(
                Star::format("Error rolling back universe scripts: {}", stopped.error().what())));
    }
    return started;
}

std::expected<void, StarException> UniverseClient::stopLua() {
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result) {
            if (error)
                *error = error->with_context(
                    Star::format("Additional universe cleanup failure: {}", result.error().what()));
            else
                error.emplace(std::move(result.error()));
        }
    };
    for (auto&& p : m_scriptContexts)
        remember(recover_lua_script_error(p.second->uninit()));
    m_scriptContexts.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::shared_ptr<LuaRoot> UniverseClient::luaRoot() {
    return m_luaRoot;
}

std::span<std::shared_ptr<Player> const> UniverseClient::secondary_players() const noexcept {
    return m_secondary_players;
}

std::expected<std::shared_ptr<Player>, StarException>
UniverseClient::active_character(Uuid const& uuid) const {
    if (m_mainPlayer) {
        auto id = m_mainPlayer->uuid();
        if (!id)
            return std::unexpected(std::move(id.error()));
        if (*id == uuid)
            return m_mainPlayer;
    }
    for (auto const& player : m_secondary_players) {
        auto id = player->uuid();
        if (!id)
            return std::unexpected(std::move(id.error()));
        if (*id == uuid)
            return player;
    }
    return std::shared_ptr<Player>{};
}

std::expected<Json, StarException>
UniverseClient::character_state(std::shared_ptr<Player> const& player, bool loaded,
                                bool include_identity) const {
    auto id = player->uuid();
    if (!id)
        return std::unexpected(std::move(id.error()));
    JsonObject state{{"uuid", id->hex()},
                     {"loaded", loaded},
                     {"inWorld", loaded && player->inWorld()},
                     {"controlled", loaded && player == m_mainPlayer},
                     {"dead", player->is_dead()},
                     {"temporary", player->is_temporary()}};
    if (loaded && player->inWorld())
        state["entityId"] = player->entityId();
    if (include_identity) {
        state["name"] = player->identity().name;
        state["species"] = player->identity().species;
    }
    return state;
}

std::expected<JsonArray, StarException> UniverseClient::characters() const {
    JsonArray result;
    auto const count = m_player_storage->player_count();
    bool const connected = isConnected();
    result.reserve(count + (connected ? m_secondary_players.size() + bool(m_mainPlayer) : 0));
    for (std::size_t i = 0; i != count; ++i) {
        auto id = m_player_storage->player_uuid_at(i);
        if (!id)
            continue;
        if (connected) {
            auto active = active_character(*id);
            if (!active)
                return std::unexpected(std::move(active.error()));
            if (*active) {
                auto state = character_state(*active, true, true);
                if (!state)
                    return std::unexpected(std::move(state.error()));
                result.emplace_back(std::move(*state));
                continue;
            }
        }
        auto saved = m_player_storage->get_player_data(*id);
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        auto identity = saved->get("identity");
        if (!identity)
            return std::unexpected(std::move(identity.error()));
        auto name = identity->get_string("name", "Humanoid");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto species = identity->get_string("species", "human");
        if (!species)
            return std::unexpected(std::move(species.error()));
        result.emplace_back(JsonObject{{"uuid", id->hex()},
                                       {"name", std::move(*name)},
                                       {"species", std::move(*species)},
                                       {"loaded", false},
                                       {"inWorld", false},
                                       {"controlled", false},
                                       {"temporary", false}});
    }
    if (connected) {
        auto append_temporary =
            [&](std::shared_ptr<Player> const& player) -> std::expected<void, StarException> {
            if (player && player->is_temporary()) {
                auto state = character_state(player, true, true);
                if (!state)
                    return std::unexpected(std::move(state.error()));
                result.emplace_back(std::move(*state));
            }
            return {};
        };
        if (auto appended = append_temporary(m_mainPlayer); !appended)
            return std::unexpected(std::move(appended.error()));
        for (auto const& player : m_secondary_players) {
            if (auto appended = append_temporary(player); !appended)
                return std::unexpected(std::move(appended.error()));
        }
    }
    return result;
}

RpcPromise<Json> UniverseClient::request_character(CharacterOperation operation, Uuid uuid,
                                                   std::stop_token lifetime) {
    return queue_character_request(CharacterSelection{operation, std::move(uuid)},
                                   std::move(lifetime));
}

RpcPromise<Json>
UniverseClient::request_create_character(Json identity, Json properties,
                                         std::optional<StringMap<String>> script_contexts,
                                         std::stop_token lifetime) {
    return queue_character_request(CharacterCreation{std::move(identity), std::move(properties),
                                                     std::move(script_contexts)},
                                   std::move(lifetime));
}

RpcPromise<Json> UniverseClient::queue_character_request(CharacterAction action,
                                                         std::stop_token lifetime) {
    if (m_retiring_session || !isConnected() || !m_worldClient || !m_worldClient->inWorld())
        return RpcPromise<Json>::make_failed("Character operations require an active client world");
    if (lifetime.stop_requested())
        return RpcPromise<Json>::make_failed("Character request scope has ended");
    auto [promise, keeper] = RpcPromise<Json>::make_pair();
    m_character_requests.push_back(
        {std::move(action), std::move(lifetime), m_character_world_generation, std::move(keeper)});
    return promise;
}

std::expected<std::shared_ptr<Player>, StarException>
UniverseClient::add_character(Uuid const& uuid) {
    auto active = active_character(uuid);
    if (!active)
        return std::unexpected(std::move(active.error()));
    if (*active)
        return std::unexpected(StarException("Character is already loaded"));
    auto loaded = m_player_storage->load_player(uuid);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto player = std::move(*loaded);
    if (!player)
        return std::unexpected(StarException("Character save is unavailable"));
    if (player->is_perma_dead())
        return std::unexpected(StarException("Cannot load a permanently dead character"));
    if (auto backed_up = m_player_storage->backup_cycle(uuid); !backed_up)
        return std::unexpected(std::move(backed_up.error()));
    return join_secondary_character(std::move(player));
}

std::expected<std::shared_ptr<Player>, StarException>
UniverseClient::create_character(CharacterCreation creation) {
    if (!creation.identity.is_type(Json::Type::Object))
        return std::unexpected(StarException("Expected a humanoid identity object"));
    auto appearance = HumanoidIdentity::create(std::move(creation.identity));
    if (!appearance)
        return std::unexpected(std::move(appearance.error()));
    std::shared_ptr<JsonObject const> properties;
    if (!creation.properties.is_null()) {
        auto object = creation.properties.object_ptr();
        if (!object)
            return std::unexpected(std::move(object.error()));
        properties = std::move(*object);
    }
    auto factory = m_root.player_factory();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto created = (*factory)->create(creation.script_contexts
                                          ? std::optional(std::cref(*creation.script_contexts))
                                          : std::nullopt);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto player = std::move(*created);
    player->m_temporary = true;
    auto uuid = player->uuid();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto active = active_character(*uuid);
    if (!active)
        return std::unexpected(std::move(active.error()));
    if (*active || m_player_storage->player_snapshot(*uuid))
        return std::unexpected(StarException("Generated character UUID already exists"));
    if (auto named = player->set_identity(std::move(*appearance)); !named)
        return std::unexpected(std::move(named.error()));
    player->set_ship_species(player->identity().species);
    if (auto finalized = player->finalize_creation(); !finalized)
        return std::unexpected(std::move(finalized.error()));
    if (properties) {
        for (auto const& [key, value] : *properties)
            player->set_generic_property(key, value);
    }
    return join_secondary_character(std::move(player));
}

std::expected<std::shared_ptr<Player>, StarException>
UniverseClient::join_secondary_character(std::shared_ptr<Player> player) {
    player->set_client_context(m_client_context);
    player->set_statistics(m_statistics);
    player->set_universe_client(std::ref(*this));
    player->set_admin(m_client_context->is_admin());
    player->setTeam(m_client_context->team());
    player->set_input(std::nullopt);
    if (auto added = m_worldClient->add_secondary_player(player); !added) {
        player->set_client_context({});
        player->set_statistics({});
        player->set_universe_client(std::nullopt);
        return std::unexpected(std::move(added.error()));
    }
    m_secondary_players.push_back(player);
    return player;
}

std::expected<void, StarException>
UniverseClient::remove_character(std::shared_ptr<Player> const& player, bool replacing) {
    if (player == m_mainPlayer && !replacing)
        return std::unexpected(StarException("Cannot remove the controlled character"));
    if (auto saved = m_player_storage->save_player(*player); !saved)
        return std::unexpected(std::move(saved.error()));
    player->clear_local_controls();
    if (player->inWorld()) {
        if (auto removed = m_worldClient->removeEntity(player->entityId(), false); !removed)
            return std::unexpected(std::move(removed.error()));
    }
    // Teardown scripts may change storage. Keep ownership until that final state is durable.
    if (auto saved = m_player_storage->save_player(*player); !saved)
        return std::unexpected(std::move(saved.error()));
    player->set_input(std::nullopt);
    player->set_client_context({});
    player->set_statistics({});
    player->set_universe_client(std::nullopt);
    if (auto entry = std::ranges::find(m_secondary_players, player);
        entry != m_secondary_players.end())
        m_secondary_players.erase(entry);
    return {};
}

std::expected<void, StarException>
UniverseClient::control_character(std::shared_ptr<Player> const& player, bool replace) {
    if (player == m_mainPlayer)
        return {};
    if (player->is_dead() || !player->inWorld())
        return std::unexpected(
            StarException("Character must be alive and in the current world to take control"));
    auto previous = m_mainPlayer;
    auto const previous_entity = previous->entityId();
    if (std::ranges::find(m_secondary_players, player) == m_secondary_players.end())
        return std::unexpected(StarException("Character is not loaded"));
    if (auto saved = m_player_storage->save_player(*previous); !saved)
        return std::unexpected(std::move(saved.error()));
    if (auto saved = m_player_storage->save_player(*player); !saved)
        return std::unexpected(std::move(saved.error()));
    if (m_playerReloadPreCallback) {
        if (auto prepared = m_playerReloadPreCallback(true); !prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    auto restore_previous = [&](StarException error) -> std::expected<void, StarException> {
        // Recovery cannot depend on the storage write which may just have failed.
        previous->set_client_context(m_client_context);
        previous->set_statistics(m_statistics);
        previous->set_universe_client(std::ref(*this));
        if (auto slot = std::ranges::find(m_secondary_players, previous);
            slot != m_secondary_players.end())
            *slot = player;
        else if (std::ranges::find(m_secondary_players, player) == m_secondary_players.end())
            m_secondary_players.push_back(player);
        m_mainPlayer = previous;
        m_worldClient->set_main_player(previous);
        m_teamClient->set_main_player(previous);
        if (replace && !previous->inWorld()) {
            if (auto restored = m_worldClient->addEntity(previous, previous_entity); !restored)
                error = error.with_context(Star::format("Error restoring replaced character: {}",
                                                        restored.error().what()));
            m_worldClient->set_main_player(previous);
        }
        if (auto mapped = m_systemWorldClient->set_universe_map(previous->universe_map()); !mapped)
            error = error.with_context(
                Star::format("Error restoring character map: {}", mapped.error().what()));
        if (m_playerReloadCallback) {
            if (auto restored = m_playerReloadCallback(true); !restored)
                error = error.with_context(Star::format("Error restoring character interface: {}",
                                                        restored.error().what()));
        }
        return std::unexpected(std::move(error));
    };
    // The UI settles cursor/sell items before either inventory can change owners.
    if (auto saved = m_player_storage->save_player(*previous); !saved)
        return restore_previous(std::move(saved.error()));
    if (auto mapped = m_systemWorldClient->set_universe_map(player->universe_map()); !mapped)
        return restore_previous(std::move(mapped.error()));
    if (replace) {
        // Persist teardown changes before publishing a different controlled player.
        if (auto removed = remove_character(previous, true); !removed)
            return restore_previous(std::move(removed.error()));
        m_secondary_players.erase(std::ranges::find(m_secondary_players, player));
    } else {
        *std::ranges::find(m_secondary_players, player) = previous;
    }
    previous->clear_local_controls();
    previous->set_input(std::nullopt);
    player->clear_local_controls();
    m_mainPlayer = player;
    m_worldClient->set_main_player(player);
    m_teamClient->set_main_player(player);
    if (m_playerReloadCallback) {
        if (auto rebound = m_playerReloadCallback(true); !rebound)
            return restore_previous(std::move(rebound.error()));
    }
    return {};
}

std::expected<Json, StarException>
UniverseClient::execute_character_request(CharacterAction action) {
    if (!isConnected() || !m_worldClient || !m_worldClient->inWorld() || !m_mainPlayer)
        return std::unexpected(StarException("Client world is unavailable"));
    if (m_changing_character || m_respawning || m_respawnWarped || m_warping ||
        m_warp_request_pending || !std::holds_alternative<std::monostate>(m_pendingWarp) ||
        m_mainPlayer->is_dead() || m_mainPlayer->is_teleporting())
        return std::unexpected(StarException(
            "Cannot change characters during respawn, teleport or another character change"));
    m_changing_character = true;
    auto completed = make_scope_exit([&] { m_changing_character = false; });
    if (auto creation = std::get_if<CharacterCreation>(&action)) {
        auto created = create_character(std::move(*creation));
        if (!created)
            return std::unexpected(std::move(created.error()));
        return character_state(*created, true, false);
    }
    auto const& [operation, uuid] = std::get<CharacterSelection>(action);
    auto active = active_character(uuid);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto player = std::move(*active);
    switch (operation) {
        case CharacterOperation::Add:
            {
                auto added = add_character(uuid);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                return character_state(*added, true, false);
            }
        case CharacterOperation::Control:
            if (!player)
                return std::unexpected(StarException("Character is not loaded"));
            if (auto controlled = control_character(player, false); !controlled)
                return std::unexpected(std::move(controlled.error()));
            return character_state(player, true, false);
        case CharacterOperation::Remove:
            if (!player)
                return std::unexpected(StarException("Character is not loaded"));
            if (auto removed = remove_character(player, false); !removed)
                return std::unexpected(std::move(removed.error()));
            return character_state(player, false, false);
        case CharacterOperation::Replace:
            {
                if (player == m_mainPlayer)
                    return character_state(player, true, false);
                if (player)
                    return std::unexpected(
                        StarException("Character is already loaded; use controlCharacter"));
                auto added = add_character(uuid);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                player = std::move(*added);
                if (auto controlled = control_character(player, true); !controlled) {
                    auto error = std::move(controlled.error());
                    if (player != m_mainPlayer) {
                        if (auto removed = remove_character(player, false); !removed)
                            error = error.with_context(
                                Star::format("Error removing replacement character: {}",
                                             removed.error().what()));
                    }
                    return std::unexpected(std::move(error));
                }
                return character_state(player, true, false);
            }
    }
    return std::unexpected(StarException("Unknown character operation"));
}

std::expected<void, StarException> UniverseClient::process_character_requests() {
    for (auto const& player : m_secondary_players) {
        if (player->inWorld()) {
            if (auto processed = player->process_secondary_interactions(); !processed)
                return std::unexpected(std::move(processed.error()));
        }
    }
    // Requests queued by init/uninit hooks belong to the next safe boundary.
    auto requests = std::exchange(m_character_requests, {});
    for (std::size_t i = 0; i != requests.size(); ++i) {
        auto& request = requests[i];
        auto selection = std::get_if<CharacterSelection>(&request.action);
        bool const handoff = selection && selection->operation != CharacterOperation::Add;
        if (request.lifetime.stop_requested()) {
            if (handoff && m_worldClient)
                m_worldClient->cancel_main_player_handoff();
            auto cancelled = request.keeper.cancel("Character request scope has ended");
            if (!cancelled)
                return std::unexpected(std::move(cancelled.error()));
            continue;
        }
        if (request.world_generation != m_character_world_generation) {
            if (handoff && m_worldClient)
                m_worldClient->cancel_main_player_handoff();
            if (auto failed = request.keeper.fail("Character request belongs to a retired world");
                !failed)
                return std::unexpected(std::move(failed.error()));
            continue;
        }
        if (handoff && m_worldClient && m_worldClient->inWorld() && !m_warp_request_pending &&
            !m_warping && std::holds_alternative<std::monostate>(m_pendingWarp) &&
            !m_worldClient->prepare_main_player_handoff()) {
            // Anonymous legacy replies must finish under their original recipient.
            requests.erase(requests.begin(), requests.begin() + i);
            requests.append_range(std::move(m_character_requests));
            m_character_requests = std::move(requests);
            return {};
        }
        auto result = execute_character_request(std::move(request.action));
        if (handoff && m_worldClient)
            m_worldClient->cancel_main_player_handoff();
        auto replied = result
                           ? request.keeper.fulfill(std::move(*result))
                           : request.keeper.fail(String(std::string_view(result.error().what())));
        if (!replied)
            return std::unexpected(std::move(replied.error()));
    }
    return {};
}

std::expected<void, StarException> UniverseClient::save_characters() {
    if (m_mainPlayer) {
        if (auto saved = m_player_storage->save_player(*m_mainPlayer); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    for (auto const& player : m_secondary_players) {
        if (auto saved = m_player_storage->save_player(*player); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    while (!m_unsaved_characters.empty()) {
        if (auto saved = m_player_storage->save_player(*m_unsaved_characters.back()); !saved)
            return std::unexpected(std::move(saved.error()));
        m_unsaved_characters.pop_back();
    }
    return {};
}

std::expected<bool, StarException> UniverseClient::reloadPlayer(Json const& data, Uuid const& uuid,
                                                                bool resetInterfaces,
                                                                bool showIndicator) {
    if (m_changing_character)
        return std::unexpected(StarException("Another character change is in progress"));
    if (m_warp_request_pending || m_warping ||
        !std::holds_alternative<std::monostate>(m_pendingWarp))
        return std::unexpected(StarException("Cannot reload a character during teleport"));
    auto player = mainPlayer();
    if (!player)
        return std::unexpected(StarException("No controlled character"));
    if (player->is_temporary())
        return std::unexpected(StarException("Cannot reload a temporary character in place; change "
                                             "the controlled character instead"));
    auto active = active_character(uuid);
    if (!active)
        return std::unexpected(std::move(active.error()));
    if (*active && *active != player)
        return std::unexpected(
            StarException("Cannot replace the controlled character with a loaded secondary"));
    auto saved_uuid = data.get_string("uuid").and_then(
        [](String const& value) { return Uuid::from_hex(value.utf8()); });
    if (!saved_uuid)
        return std::unexpected(std::move(saved_uuid.error()));
    if (*saved_uuid != uuid)
        return std::unexpected(StarException("Character data does not match the requested UUID"));
    m_changing_character = true;
    auto changing = make_scope_exit([&] { m_changing_character = false; });
    bool playerInWorld = player->inWorld();
    auto world = optional_ref(m_worldClient);
    if (playerInWorld) {
        auto playerWorldResult = player->world();
        if (!playerWorldResult)
            return std::unexpected(std::move(playerWorldResult.error()));
        auto& playerWorld = playerWorldResult->get();
        world = as_ref<WorldClient>(playerWorld);
    }
    if (!world)
        return std::unexpected(StarException("Cannot reload player without a client world"));
    if (world->get().inWorld() && world->get().main_player_handoff_pending())
        return std::unexpected(StarException(
            "World item transactions are pending; retry the character change after they finish"));
    EntityId const entityId = playerInWorld ? player->entityId() : null_entity_id;
    std::shared_ptr<Projectile> indicator;
    if (playerInWorld && showIndicator) {
        auto databaseResult = m_root.projectile_database();
        if (!databaseResult)
            return std::unexpected(std::move(databaseResult.error()));
        auto database = std::move(*databaseResult);
        auto configResult = database->projectile_config("opensb:playerloading");
        if (!configResult)
            return std::unexpected(std::move(configResult.error()));
        auto config = std::move(*configResult);
        auto createdResult = database->create_projectile("stationpartsound", config);
        if (!createdResult)
            return std::unexpected(std::move(createdResult.error()));
        auto created = std::move(*createdResult);
        indicator = std::move(created);
        indicator->set_initial_position(player->position());
        indicator->set_initial_direction({1.0f, 0.0f});
        auto operation40 = world->get().addEntity(indicator);
        if (!operation40)
            return std::unexpected(std::move(operation40.error()));
    }
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result) {
            if (error)
                *error = error->with_context(
                    Star::format("Additional universe cleanup failure: {}", result.error().what()));
            else
                error.emplace(std::move(result.error()));
        }
    };
    bool reload_started = false;
    auto loaded = [&]() -> std::expected<void, StarException> {
        if (m_playerReloadPreCallback) {
            if (auto prepared = m_playerReloadPreCallback(resetInterfaces); !prepared)
                return std::unexpected(std::move(prepared.error()));
        }
        reload_started = true;
        auto original_data_result = m_player_storage->save_player(*player);
        if (!original_data_result)
            return std::unexpected(std::move(original_data_result.error()));
        auto original_data = std::move(*original_data_result);
        if (playerInWorld) {
            if (auto removed = world->get().removeEntity(player->entityId(), false); !removed)
                return std::unexpected(std::move(removed.error()));
            auto teardown_data = m_player_storage->save_player(*player);
            if (!teardown_data)
                return std::unexpected(std::move(teardown_data.error()));
            original_data = std::move(*teardown_data);
        } else {
            m_respawning = false;
            m_respawn_timer.reset();
        }
        auto changed = [&]() -> std::expected<void, StarException> {
            auto movement_result = original_data.get("movementController");
            if (!movement_result)
                return std::unexpected(std::move(movement_result.error()));
            auto movement = std::move(*movement_result);
            auto new_data_result = data.set("movementController", std::move(movement));
            if (!new_data_result)
                return std::unexpected(std::move(new_data_result.error()));
            auto new_data = std::move(*new_data_result);
            return player->disk_load(new_data);
        }();
        if (!changed) {
            auto restored = player->disk_load(original_data);
            if (!restored)
                return std::unexpected(changed.error().with_context(
                    Star::format("Error restoring original player data: {}",
                                 restored.error().what())));
        }
        return changed;
    }();
    remember(std::move(loaded));
    if (world->get().inWorld() && !player->inWorld())
        remember(world->get().addEntity(player, entityId));
    if (indicator && indicator->inWorld())
        remember(world->get().removeEntity(indicator->entityId(), false));
    remember(m_systemWorldClient->synchronize_map());
    if (reload_started && m_playerReloadCallback)
        remember(m_playerReloadCallback(resetInterfaces));
    if (error)
        return std::unexpected(std::move(*error));
    return true;
}

std::expected<bool, StarException> UniverseClient::switchPlayer(Uuid const& uuid) {
    if (!m_mainPlayer)
        return std::unexpected(StarException("No controlled character"));
    auto currentResult = m_mainPlayer->uuid();
    if (!currentResult)
        return std::unexpected(std::move(currentResult.error()));
    auto current = std::move(*currentResult);
    if (uuid == current)
        return false;
    if (auto data = m_player_storage->maybe_get_player_data(uuid)) {
        auto reloadedResult = [&]() -> std::expected<bool, StarException> {
            if (!m_mainPlayer->is_temporary())
                return reloadPlayer(*data, uuid, true, true);
            if (m_worldClient && m_worldClient->inWorld() &&
                m_worldClient->main_player_handoff_pending())
                return std::unexpected(StarException("World item transactions are pending; retry "
                                                     "the character change after they finish"));
            auto active = active_character(uuid);
            if (!active)
                return std::unexpected(std::move(active.error()));
            // An in-place disk load would give a temporary instance a saved identity.
            // Use the regular handoff to a distinct saved Player instead.
            auto operation = *active ? CharacterOperation::Control : CharacterOperation::Replace;
            return execute_character_request(CharacterSelection{operation, uuid})
                .transform([](Json const&) { return true; });
        }();
        if (!reloadedResult)
            return std::unexpected(std::move(reloadedResult.error()));
        auto reloaded = std::move(*reloadedResult);
        if (reloaded) {
            auto assetsResult = m_root.assets();
            if (!assetsResult)
                return std::unexpected(std::move(assetsResult.error()));
            auto assets = std::move(*assetsResult);
            auto configResult = assets->json("/player.config");
            if (!configResult)
                return std::unexpected(std::move(configResult.error()));
            auto config = std::move(*configResult);
            auto dance_result = config.opt_string("swapDance");
            if (!dance_result)
                return std::unexpected(std::move(dance_result.error()));
            auto dance = std::move(*dance_result);
            if (dance) {
                auto operation29 = m_mainPlayer->humanoid()->set_dance(*dance);
                if (!operation29)
                    return std::unexpected(std::move(operation29.error()));
            }
            return true;
        }
    }
    return false;
}

std::expected<bool, StarException> UniverseClient::switchPlayer(std::size_t index) {
    if (auto uuid = m_player_storage->player_uuid_at(index))
        return switchPlayer(*uuid);
    return false;
}

std::expected<bool, StarException> UniverseClient::switchPlayer(String const& name) {
    if (!m_mainPlayer)
        return std::unexpected(StarException("No controlled character"));
    auto current_result = m_mainPlayer->uuid();
    if (!current_result)
        return std::unexpected(std::move(current_result.error()));
    auto current = std::move(*current_result);
    auto uuid_result = m_player_storage->player_uuid_by_name(name, current);
    if (!uuid_result)
        return std::unexpected(std::move(uuid_result.error()));
    auto uuid = std::move(*uuid_result);
    if (uuid)
        return switchPlayer(*uuid);
    if (name.utf8_size() == UUID_SIZE * 2) {
        auto parsed_result = Uuid::from_hex((name).utf8());
        if (!parsed_result)
            return std::unexpected(std::move(parsed_result.error()));
        auto parsed = std::move(*parsed_result);
        return switchPlayer(parsed);
    }
    return false;
}

UniverseClient::ReloadPlayerCallback& UniverseClient::playerReloadPreCallback() {
    return m_playerReloadPreCallback;
}

UniverseClient::ReloadPlayerCallback& UniverseClient::playerReloadCallback() {
    return m_playerReloadCallback;
}

std::shared_ptr<Clock const> UniverseClient::universeClock() const {
    return m_universeClock;
}

std::shared_ptr<JsonRpcInterface> UniverseClient::rpc_interface() const {
    return m_client_context->rpc_interface();
}

std::shared_ptr<ClientContext> UniverseClient::client_context() const {
    return m_client_context;
}

std::shared_ptr<TeamClient> UniverseClient::teamClient() const {
    return m_teamClient;
}

std::shared_ptr<QuestManager> UniverseClient::questManager() const {
    return m_mainPlayer->quest_manager();
}

std::shared_ptr<PlayerStorage> UniverseClient::player_storage() const {
    return m_player_storage;
}

std::shared_ptr<Statistics> UniverseClient::statistics() const {
    return m_statistics;
}

std::shared_ptr<UniverseClient::ScriptComponent>
UniverseClient::scriptContext(String const& contextName) {
    if (auto context = m_scriptContexts.find_ref(contextName))
        return context->get();
    else
        return nullptr;
}

std::expected<void, StarException> UniverseClient::createCustomWorld(String const& name,
                                                                     Json templateData) {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    auto directoryResult = File::is_directory(m_customWorldStorageDirectory);
    if (!directoryResult)
        return std::unexpected(std::move(directoryResult.error()));
    auto directory = std::move(*directoryResult);
    if (!directory) {
        auto operation30 =
            m_root.logger().info("UniverseClient: Creating universe client storage directory");
        if (!operation30)
            return std::unexpected(std::move(operation30.error()));
        auto operation31 = File::create_directory(m_customWorldStorageDirectory);
        if (!operation31)
            return std::unexpected(std::move(operation31.error()));
    }
    String filename =
        File::relative_to(m_customWorldStorageDirectory, Star::format("{}.world", name));
    auto existsResult = File::exists(filename);
    if (!existsResult)
        return std::unexpected(std::move(existsResult.error()));
    auto exists = std::move(*existsResult);
    if (!exists) {
        if (!m_connection)
            return std::unexpected(StarException("Universe client is not connected"));
        return m_connection->pushSingle(
            std::make_shared<ClientCustomWorldCreate>(name, std::move(templateData)));
    }
    return {};
}

std::expected<ClientSubWorldId, StarException> UniverseClient::createSubWorld() {
    auto idResult = m_subWorldThreads.next_id();
    if (!idResult)
        return std::unexpected(std::move(idResult.error()));
    auto id = std::move(*idResult);
    auto threadResult = WorldClientThread::create(m_root, id, *this);
    if (!threadResult)
        return std::unexpected(std::move(threadResult.error()));
    auto thread = std::move(*threadResult);
    thread->setPause(m_pause);
    auto operation32 = thread->start();
    if (!operation32)
        return std::unexpected(std::move(operation32.error()));
    auto added = m_subWorldThreads.try_emplace(id, std::move(thread));
    if (!added) {
        auto stopped = thread->stop();
        auto drained = thread->clearMessages();
        auto closed = thread->executeAction(
            [](WorldClientThread&, WorldClient& world) -> std::expected<void, StarException> {
                return world.close();
            });
        auto error = std::move(added.error());
        if (!stopped)
            error = error.with_context(
                Star::format("Error stopping rejected subworld: {}", stopped.error().what()));
        if (!drained)
            error = error.with_context(
                Star::format("Error draining rejected subworld: {}", drained.error().what()));
        if (!closed)
            error = error.with_context(
                Star::format("Error closing rejected subworld: {}", closed.error().what()));
        return std::unexpected(std::move(error));
    }
    return id;
}

std::expected<void, StarException> UniverseClient::setSubWorldWorld(ClientSubWorldId subWorldId,
                                                                    WorldId worldId) {
    auto versionResult = connectionVersion();
    if (!versionResult)
        return std::unexpected(std::move(versionResult.error()));
    auto version = std::move(*versionResult);
    if (version < 16)
        return m_root.logger().error(
            "UniverseClient: Not setting subworld world, server is too old.");
    if (!std::holds_alternative<std::monostate>(worldId)) {
        auto nameResult = Star::print_world_id(worldId);
        if (!nameResult)
            return std::unexpected(std::move(nameResult.error()));
        auto name = std::move(*nameResult);
        if (m_subWorlds.contains_right(worldId))
            return m_root.logger()
                .error("UniverseClient: Not setting subworld world, one is already on world {}.",
                       name);
        auto operation33 =
            m_root.logger().info("UniverseClient: Requesting subworld {} on world {}", subWorldId,
                                 name);
        if (!operation33)
            return std::unexpected(std::move(operation33.error()));
        auto operation34 = m_subWorlds.add(subWorldId, worldId);
        if (!operation34)
            return std::unexpected(std::move(operation34.error()));
    } else if (m_subWorlds.contains_left(subWorldId)) {
        auto operation35 =
            m_root.logger().info("UniverseClient: Requesting destroy of subworld {}", subWorldId);
        if (!operation35)
            return std::unexpected(std::move(operation35.error()));
        m_subWorlds.erase_left(subWorldId);
    }
    return m_connection->pushSingle(
        std::make_shared<ClientSubWorldRequest>(subWorldId, std::move(worldId)));
}

bool UniverseClient::subWorldExistsOnWorld(WorldId worldId) const {
    return m_subWorlds.contains_right(worldId);
}

std::expected<ClientSubWorldId, StarException> UniverseClient::getSubWorldOnWorld(WorldId worldId) {
    if (m_subWorlds.contains_right(worldId)) {
        auto idResult = m_subWorlds.get_left(worldId);
        if (!idResult)
            return std::unexpected(std::move(idResult.error()));
        auto id = std::move(*idResult);
        return id.get();
    }
    ClientSubWorldId id = 0;
    for (auto const& p : m_subWorldThreads) {
        if (!p.second->errorOccurred() && !m_subWorlds.contains_left(p.first)) {
            id = p.first;
            break;
        }
    }
    if (id == 0) {
        auto createdResult = createSubWorld();
        if (!createdResult)
            return std::unexpected(std::move(createdResult.error()));
        auto created = std::move(*createdResult);
        id = created;
    }
    if (!std::holds_alternative<std::monostate>(worldId)) {
        auto operation36 = setSubWorldWorld(id, std::move(worldId));
        if (!operation36)
            return std::unexpected(std::move(operation36.error()));
    }
    return id;
}

std::expected<void, StarException> UniverseClient::destroySubWorldOnWorld(WorldId worldId) {
    if (!m_subWorlds.contains_right(worldId))
        return {};
    auto idResult = m_subWorlds.get_left(worldId);
    if (!idResult)
        return std::unexpected(std::move(idResult.error()));
    auto id = std::move(*idResult);
    return setSubWorldWorld(id.get(), WorldId());
}

std::expected<RpcPromise<Json>, StarException>
UniverseClient::sendSubWorldOnWorldMessage(WorldId const& worldId, String const& message,
                                           JsonArray const& args) {
    auto versionResult = connectionVersion();
    if (!versionResult)
        return std::unexpected(std::move(versionResult.error()));
    auto version = std::move(*versionResult);
    if (version < 16)
        return RpcPromise<Json>::make_failed("Server too old");
    auto idResult = getSubWorldOnWorld(worldId);
    if (!idResult)
        return std::unexpected(std::move(idResult.error()));
    auto id = std::move(*idResult);
    auto threadResult = m_subWorldThreads.get(id);
    if (!threadResult)
        return std::unexpected(std::move(threadResult.error()));
    auto thread = std::move(*threadResult);
    auto pair = RpcPromise<Json>::make_pair();
    thread.get()->passMessage({message, args, pair.second});
    return pair.first;
}

// though it resolves instantly, still use a promise for consistency
std::expected<RpcPromise<Json>, StarException>
UniverseClient::send_main_world_message(String const& message, JsonArray const& args) {
    if (!isConnected())
        return RpcPromise<Json>::make_failed("Not connected");
    return to_message_promise(m_worldClient->receive_message(server_connection_id, message, args),
                              "Message not handled by world");
}

bool UniverseClient::paused() const {
    return *m_pause;
}

void UniverseClient::setPause(bool pause) {
    *m_pause = pause;

    if (pause)
        m_universeClock->stop();
    else
        m_universeClock->start();
}

std::expected<void, StarException>
UniverseClient::handlePackets(List<std::shared_ptr<Packet>> const& packets) {
    for (auto const& packet : packets) {
        auto type_name = packet_type_name(packet->type());
        if (!type_name)
            return std::unexpected(std::move(type_name.error()));
        auto handled = [&]() -> std::expected<bool, StarException> {
            std::optional<Json> packetJson;
            auto functionName = Star::format("on{}Packet", *type_name);
            for (auto&& context : m_scriptContexts) {
                auto& optionalContext = context.second->context();
                if (!optionalContext)
                    return std::unexpected(
                        StarException("Universe script context is not initialized"));
                auto& lua = *optionalContext;
                auto methodResult = lua.get(functionName);
                if (!methodResult)
                    return std::unexpected(std::move(methodResult.error()));
                auto method = std::move(*methodResult);
                if (!std::holds_alternative<LuaNilType>(method)) {
                    if (!packetJson) {
                        auto jsonResult = packet->write_json();
                        if (!jsonResult)
                            return std::unexpected(std::move(jsonResult.error()));
                        auto json = std::move(*jsonResult);
                        packetJson = std::move(json);
                    }
                    auto functionResult = lua.lua_to<LuaFunction>(std::move(method));
                    if (!functionResult)
                        return std::unexpected(std::move(functionResult.error()));
                    auto function = std::move(*functionResult);
                    auto resultResult = function.invoke<LuaValue>(*packetJson);
                    if (!resultResult)
                        return std::unexpected(std::move(resultResult.error()));
                    auto result = std::move(*resultResult);
                    if (std::holds_alternative<LuaBoolean>(result) && std::get<LuaBoolean>(result))
                        return false;
                }
            }
            if (auto update = as<ClientContextUpdatePacket>(packet)) {
                if (auto decoded = m_client_context->read_update(update->update_data.span());
                    !decoded)
                    return std::unexpected(std::move(decoded.error()));
                if (auto saved = persist_context_updates(*m_client_context); !saved)
                    return std::unexpected(std::move(saved.error()));
                for (auto const& player : m_secondary_players) {
                    player->set_admin(m_client_context->is_admin());
                    player->setTeam(m_client_context->team());
                    auto id = player->uuid();
                    if (!id)
                        return std::unexpected(std::move(id.error()));
                    if (*id == m_client_context->player_uuid())
                        player->set_ship_upgrades(m_client_context->ship_upgrades());
                }
                auto originalResult = playerIsOriginal();
                if (!originalResult)
                    return std::unexpected(std::move(originalResult.error()));
                auto original = std::move(*originalResult);
                if (original) {
                    m_mainPlayer->set_ship_upgrades(m_client_context->ship_upgrades());
                    if (playerOnOwnShip() && m_mainPlayer->inWorld()) {
                        auto worldResult = m_mainPlayer->world();
                        if (!worldResult)
                            return std::unexpected(std::move(worldResult.error()));
                        auto& world = worldResult->get();
                        auto speciesJsonResult = world.getProperty("ship.species");
                        if (!speciesJsonResult)
                            return std::unexpected(std::move(speciesJsonResult.error()));
                        auto speciesJson = std::move(*speciesJsonResult);
                        if (speciesJson.is_type(Json::Type::String)) {
                            auto speciesResult = speciesJson.to_string();
                            if (!speciesResult)
                                return std::unexpected(std::move(speciesResult.error()));
                            auto species = std::move(*speciesResult);
                            m_mainPlayer->set_ship_species(std::move(species));
                        }
                    }
                }
                m_mainPlayer->set_admin(m_client_context->is_admin());
                m_mainPlayer->setTeam(m_client_context->team());
            } else if (auto chat = as<ChatReceivePacket>(packet)) {
                m_pending_messages.push_back(std::move(chat->received_message));
            } else if (auto time = as<UniverseTimeUpdatePacket>(packet)) {
                m_universeClock->set_time(time->universe_time);
            } else if (auto disconnect = as<ServerDisconnectPacket>(packet)) {
                auto operation76 = reset();
                if (!operation76)
                    return std::unexpected(std::move(operation76.error()));
                m_disconnectReason = disconnect->reason;
                return true;
            } else if (auto celestial = as<CelestialResponsePacket>(packet)) {
                auto operation77 =
                    m_celestial_database->push_responses(std::move(celestial->responses));
                if (!operation77)
                    return std::unexpected(std::move(operation77.error()));
            } else if (auto warp = as<PlayerWarpResultPacket>(packet)) {
                if (m_mainPlayer->is_deploying() && m_warping &&
                    std::holds_alternative<WarpToPlayer>(*m_warping)) {
                    Uuid target = std::get<WarpToPlayer>(*m_warping);
                    for (auto const& member : m_teamClient->members()) {
                        if (member.uuid == target) {
                            if (member.warpMode != WarpMode::DeployOnly &&
                                member.warpMode != WarpMode::BeamOrDeploy)
                                m_mainPlayer->deploy_abort();
                            break;
                        }
                    }
                }
                m_warping.reset();
                m_warp_result_received = warp->success;
                m_warp_request_pending = warp->success && (!m_worldClient->inWorld() ||
                                                           m_character_world_generation ==
                                                               m_warp_request_world_generation);
                if (!warp->success) {
                    auto operation78 = m_mainPlayer->teleport_abort();
                    if (!operation78)
                        return std::unexpected(std::move(operation78.error()));
                    if (warp->warp_action_invalid) {
                        auto invalidated =
                            m_mainPlayer->universe_map()->invalidate_warp_action(warp->warp_action);
                        if (!invalidated)
                            return std::unexpected(std::move(invalidated.error()));
                    }
                }
            } else if (auto planet = as<PlanetTypeUpdatePacket>(packet)) {
                m_celestial_database->invalidate_cache_for(planet->coordinate);
            } else if (auto pause = as<PausePacket>(packet)) {
                setPause(pause->pause);
                m_root.timing().time_scale = std::clamp(pause->timescale, 0.0f, 1024.f);
            } else if (auto info = as<ServerInfoPacket>(packet)) {
                m_serverInfo = ServerInfo{info->players, info->max_players};
            } else if (auto request = as<ClientCustomWorldRequest>(packet)) {
                auto operation80 =
                    m_root.logger()
                        .info("UniverseClient: Received request for client custom world {}.",
                              request->name);
                if (!operation80)
                    return std::unexpected(std::move(operation80.error()));
                auto parentResult = request->name.contains("../");
                if (!parentResult)
                    return std::unexpected(std::move(parentResult.error()));
                auto parent = std::move(*parentResult);
                if (!parent) {
                    auto windowsParentResult = request->name.contains("..\\");
                    if (!windowsParentResult)
                        return std::unexpected(std::move(windowsParentResult.error()));
                    auto windowsParent = std::move(*windowsParentResult);
                    parent = windowsParent;
                }
                if (parent) {
                    auto operation81 =
                        m_root.logger()
                            .error("Rejecting custom world name {}, path attempts to go up.",
                                   request->name);
                    if (!operation81)
                        return std::unexpected(std::move(operation81.error()));
                    auto operation82 = m_connection->pushSingle(
                        std::make_shared<ClientCustomWorldResponse>(request->name, WorldChunks()));
                    if (!operation82)
                        return std::unexpected(std::move(operation82.error()));
                } else {
                    std::unique_lock locker(m_mutex, std::defer_lock);
                    lock_with_diagnostics(locker);
                    String filename = File::relative_to(m_customWorldStorageDirectory,
                                                        Star::format("{}.world", request->name));
                    auto existsResult = File::exists(filename);
                    if (!existsResult)
                        return std::unexpected(std::move(existsResult.error()));
                    auto exists = std::move(*existsResult);
                    if (exists) {
                        auto chunks =
                            WorldStorage::getWorldChunksFromFile(m_root.logger(), filename);
                        if (chunks) {
                            auto operation83 = m_connection->pushSingle(
                                std::make_shared<ClientCustomWorldResponse>(request->name,
                                                                            std::move(*chunks)));
                            if (!operation83)
                                return std::unexpected(std::move(operation83.error()));
                        } else {
                            auto operation84 =
                                m_root.logger().error_exception(Star::format("Failed to load "
                                                                             "custom world file {}",
                                                                             filename),
                                                                ExceptionDiagnostic(
                                                                    chunks.error()));
                            if (!operation84)
                                return std::unexpected(std::move(operation84.error()));
                            auto operation85 = m_connection->pushSingle(
                                std::make_shared<ClientCustomWorldResponse>(request->name,
                                                                            WorldChunks()));
                            if (!operation85)
                                return std::unexpected(std::move(operation85.error()));
                        }
                    } else {
                        auto operation86 =
                            m_root.logger().error("Custom world file {} does not exist", filename);
                        if (!operation86)
                            return std::unexpected(std::move(operation86.error()));
                        auto operation87 = m_connection->pushSingle(
                            std::make_shared<ClientCustomWorldResponse>(request->name,
                                                                        WorldChunks()));
                        if (!operation87)
                            return std::unexpected(std::move(operation87.error()));
                    }
                }
            } else if (auto loaded = as<NotifyWorldLoad>(packet)) {
                auto worldResult = Star::print_world_id(loaded->world_id);
                if (!worldResult)
                    return std::unexpected(std::move(worldResult.error()));
                auto world = std::move(*worldResult);
                if (std::holds_alternative<ClientCustomWorldId>(loaded->world_id)) {
                    auto const& custom = std::get<ClientCustomWorldId>(loaded->world_id);
                    if (custom.uuid == m_client_context->player_uuid()) {
                        for (auto&& p : m_scriptContexts) {
                            auto operation88 = recover_lua_script_error(
                                p.second->invoke("clientCustomWorldLoaded", custom.name, world));
                            if (!operation88)
                                return std::unexpected(std::move(operation88.error()));
                        }
                    }
                } else if (std::holds_alternative<ClientShipWorldId>(loaded->world_id)) {
                    if (std::get<ClientShipWorldId>(loaded->world_id) ==
                        m_client_context->player_uuid()) {
                        for (auto&& p : m_scriptContexts) {
                            auto operation89 = recover_lua_script_error(
                                p.second->invoke("shipWorldLoaded", world));
                            if (!operation89)
                                return std::unexpected(std::move(operation89.error()));
                        }
                    }
                }
                for (auto&& p : m_scriptContexts) {
                    auto operation90 =
                        recover_lua_script_error(p.second->invoke("serverWorldLoaded", world));
                    if (!operation90)
                        return std::unexpected(std::move(operation90.error()));
                }
            } else if (auto rejected = as<ClientSubWorldReject>(packet)) {
                auto operation91 =
                    m_root.logger().warn("UniverseClient: Subworld {} rejected by server",
                                         rejected->sub_world_id);
                if (!operation91)
                    return std::unexpected(std::move(operation91.error()));
                if (m_subWorlds.contains_left(rejected->sub_world_id))
                    m_subWorlds.erase_left(rejected->sub_world_id);
                if (auto thread = m_subWorldThreads.find_ref(rejected->sub_world_id)) {
                    auto operation92 = thread->get()->clearMessages();
                    if (!operation92)
                        return std::unexpected(std::move(operation92.error()));
                }
                for (auto&& p : m_scriptContexts) {
                    auto operation93 = recover_lua_script_error(
                        p.second->invoke("subWorldRejected", rejected->sub_world_id));
                    if (!operation93)
                        return std::unexpected(std::move(operation93.error()));
                }
            } else if (auto subworld = as<ClientSubWorldPackets>(packet)) {
                if (auto thread = m_subWorldThreads.find_ref(subworld->sub_world_id)) {
                    thread->get()->pushIncomingPackets(subworld->packets);
                } else {
                    auto operation94 =
                        m_root.logger()
                            .warn("UniverseClient: Received packets for non-existent subworld {}",
                                  subworld->sub_world_id);
                    if (!operation94)
                        return std::unexpected(std::move(operation94.error()));
                }
            } else if (auto log = as<LogMapUpdate>(packet)) {
                for (auto& p : log->map)
                    m_root.logMap().set_value(p.first, p.second);
            } else if (auto message = as<UniverseMessage>(packet)) {
                auto responseResult = receive_message(message->message, false, message->args);
                if (!responseResult)
                    return std::unexpected(std::move(responseResult.error()));
                auto response = std::move(*responseResult);
                if (!response) {
                    auto operation95 = m_connection->pushSingle(
                        std::make_shared<
                            UniverseMessageResponse>(std::unexpected(
                                                         String("Message not handled by universe")),
                                                     message->uuid));
                    if (!operation95)
                        return std::unexpected(std::move(operation95.error()));
                } else if (std::holds_alternative<Json>(*response)) {
                    auto operation96 = m_connection->pushSingle(
                        std::make_shared<UniverseMessageResponse>(std::get<Json>(
                                                                      std::move(*response)),
                                                                  message->uuid));
                    if (!operation96)
                        return std::unexpected(std::move(operation96.error()));
                } else {
                    m_universeMessagePromises[message->uuid] =
                        std::get<RpcPromise<Json>>(std::move(*response));
                }
            } else if (auto message = as<UniverseMessageResponse>(packet)) {
                std::unique_lock locker(m_messageMutex, std::defer_lock);
                lock_with_diagnostics(locker);
                if (!m_universeMessageResponses.contains(message->uuid)) {
                    auto operation97 =
                        m_root.logger().warn("UniverseClient: UniverseMessageResponse received for "
                                             "unknown context [{}]!",
                                             message->uuid.hex());
                    if (!operation97)
                        return std::unexpected(std::move(operation97.error()));
                } else {
                    auto keeperResult = m_universeMessageResponses.extract_value(message->uuid);
                    if (!keeperResult)
                        return std::unexpected(std::move(keeperResult.error()));
                    auto keeper = std::move(*keeperResult);
                    if (message->response.has_value()) {
                        auto operation98 = keeper.fulfill(*message->response);
                        if (!operation98)
                            return std::unexpected(std::move(operation98.error()));
                    } else {
                        auto operation99 = keeper.fail(message->response.error());
                        if (!operation99)
                            return std::unexpected(std::move(operation99.error()));
                    }
                }
            } else {
                auto systemHandledResult = m_systemWorldClient->handleIncomingPacket(packet);
                if (!systemHandledResult)
                    return std::unexpected(std::move(systemHandledResult.error()));
                auto systemHandled = std::move(*systemHandledResult);
                if (!systemHandled) {
                    if (packet->type() == PacketType::WorldStart ||
                        packet->type() == PacketType::WorldStop)
                        ++m_character_world_generation;
                    auto operation100 = m_worldClient->handleIncomingPackets({packet});
                    if (!operation100)
                        return std::unexpected(std::move(operation100.error()));
                    if (packet->type() == PacketType::WorldStart && m_warp_result_received)
                        m_warp_request_pending = false;
                }
            }
            return false;
        }();
        if (!handled) {
            return std::unexpected(handled.error().with_context(
                Star::format("Exception while handling {} packet", *type_name)));
        }
        if (*handled)
            break;
    }
    return {};
}

std::expected<void, StarException>
UniverseClient::persist_context_updates(ClientContext& client_context) {
    // Ship chunks belong to the persistent login identity, not the controlled entity.
    auto const& ship = client_context.pending_ship_updates();
    if (!ship.empty()) {
        if (auto saved = m_player_storage->apply_ship_updates(client_context.player_uuid(), ship);
            !saved)
            return std::unexpected(std::move(saved.error()));
        client_context.acknowledge_ship_updates();
    }
    auto const& updates = client_context.pending_custom_world_updates();
    if (!updates.empty()) {
        std::unique_lock locker(m_mutex, std::defer_lock);
        lock_with_diagnostics(locker);
        while (!updates.empty()) {
            auto const& [world, chunks] = *updates.begin();
            if (!chunks.empty()) {
                auto const& name = world.utf8();
                if (name.contains("../") || name.contains("..\\")) {
                    if (auto logged =
                            m_root.logger()
                                .error("Not saving custom world named {}, path attempts to go up.",
                                       world);
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                } else {
                    auto path = File::relative_to(m_customWorldStorageDirectory,
                                                  Star::format("{}.world", world));
                    if (auto saved = WorldStorage::applyWorldChunksUpdateToFile(m_root.logger(),
                                                                                path, chunks);
                        !saved)
                        return std::unexpected(std::move(saved.error()));
                }
            }
            client_context.acknowledge_custom_world_updates(world);
        }
    }
    return {};
}

std::expected<void, StarException> UniverseClient::reset() {
    m_retiring_session = true;
    auto retired = make_scope_exit([&] { m_retiring_session = false; });
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result) {
            if (error)
                *error = error->with_context(
                    Star::format("Additional universe cleanup failure: {}", result.error().what()));
            else
                error.emplace(std::move(result.error()));
        }
    };
    ++m_character_world_generation;
    auto pending_characters = std::exchange(m_character_requests, {});
    for (auto& request : pending_characters)
        remember(request.keeper.cancel("Client disconnected"));
    remember(stopLua());
    for (auto const& p : m_subWorldThreads) {
        remember(p.second->stop());
        remember(p.second->clearMessages());
        remember(p.second->executeAction(
            [](WorldClientThread&, WorldClient& world) -> std::expected<void, StarException> {
                return world.close();
            }));
    }
    m_subWorlds.clear();
    m_subWorldThreads.clear();
    if (m_worldClient)
        remember(m_worldClient->close());
    if (m_mainPlayer && m_mainPlayer->is_temporary()) {
        if (m_worldClient)
            m_worldClient->set_main_player({});
        if (m_teamClient)
            m_teamClient->set_main_player({});
    }
    m_worldClient.reset();
    m_systemWorldClient.reset();
    m_universeClock.reset();
    m_celestial_database.reset();
    auto retire_character = [&](std::shared_ptr<Player> const& player) {
        player->set_input(std::nullopt);
        player->clear_local_controls();
        player->set_client_context({});
        player->set_statistics({});
        player->set_universe_client(std::nullopt);
        if (player->is_temporary())
            return;
        if (auto saved = m_player_storage->save_player(*player); !saved) {
            if (std::ranges::find(m_unsaved_characters, player) == m_unsaved_characters.end())
                m_unsaved_characters.push_back(player);
            remember(std::move(saved));
        }
    };
    if (m_mainPlayer)
        retire_character(m_mainPlayer);
    if (m_mainPlayer && m_mainPlayer->is_temporary())
        m_mainPlayer.reset();
    for (auto const& player : m_secondary_players)
        retire_character(player);
    m_secondary_players.clear();
    // A failed save must not expose the retired session as the active player context.
    if (m_client_context)
        m_unsaved_context = std::move(m_client_context);
    if (m_unsaved_context) {
        if (auto saved = persist_context_updates(*m_unsaved_context); saved)
            m_unsaved_context.reset();
        else
            remember(std::move(saved));
    }
    m_teamClient.reset();
    m_pendingWarp = {};
    m_warp_cinema_cancel_timer.reset();
    m_warping.reset();
    m_warp_request_pending = false;
    m_warp_result_received = false;
    m_respawning = m_respawnWarped = false;
    auto timers = [&]() -> std::expected<void, StarException> {
        auto assetsResult = m_root.assets();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto delayJsonResult = assets->json("/client.config:playerWarpDelay");
        if (!delayJsonResult)
            return std::unexpected(std::move(delayJsonResult.error()));
        auto delayJson = std::move(*delayJsonResult);
        auto delayResult = delayJson.to_float();
        if (!delayResult)
            return std::unexpected(std::move(delayResult.error()));
        auto delay = std::move(*delayResult);
        m_warp_delay = GameTimer(delay);
        auto reviveJsonResult = assets->json("/client.config:playerReviveTime");
        if (!reviveJsonResult)
            return std::unexpected(std::move(reviveJsonResult.error()));
        auto reviveJson = std::move(*reviveJsonResult);
        auto reviveResult = reviveJson.to_float();
        if (!reviveResult)
            return std::unexpected(std::move(reviveResult.error()));
        auto revive = std::move(*reviveResult);
        m_respawn_timer = GameTimer(revive);
        return {};
    }();
    remember(std::move(timers));
    while (!m_unsaved_characters.empty()) {
        auto saved = m_player_storage->save_player(*m_unsaved_characters.back());
        if (!saved) {
            remember(std::move(saved));
            break;
        }
        m_unsaved_characters.pop_back();
    }
    if (m_connection)
        m_connection->close();
    m_connection.reset();
    std::unique_lock messageLocker(m_messageMutex, std::defer_lock);
    lock_with_diagnostics(messageLocker);
    for (auto& message : m_universeMessages) {
        if (std::holds_alternative<RpcPromiseKeeper<Json>>(message.keeper))
            remember(
                std::get<RpcPromiseKeeper<Json>>(message.keeper).fail("Universe disconnected"));
    }
    m_universeMessages.clear();
    for (auto&& p : m_universeMessageResponses)
        remember(p.second.fail("Universe disconnected"));
    m_universeMessageResponses.clear();
    m_universeMessagePromises.clear();
    messageLocker.unlock();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> UniverseClient::passMessage(Universe::Message&& message) {
    if (!std::holds_alternative<RpcPromiseKeeper<Json>>(message.keeper))
        return std::unexpected(
            StarException("Universe client message requires a local response keeper"));
    std::unique_lock locker(m_messageMutex, std::defer_lock);
    lock_with_diagnostics(locker);
    m_universeMessages.push_back(std::move(message));
    return {};
}

std::expected<RpcPromise<Json>, StarException>
UniverseClient::sendUniverseMessage(ConnectionId const& connectionId, String const& message,
                                    JsonArray const& args) {
    if (!m_client_context)
        return std::unexpected(StarException("Universe client is not connected"));
    if (connectionId == m_client_context->connection_id()) {
        auto pair = RpcPromise<Json>::make_pair();
        auto operation37 = passMessage({message, args, pair.second});
        if (!operation37)
            return std::unexpected(std::move(operation37.error()));
        return pair.first;
    }
    auto versionResult = connectionVersion();
    if (!versionResult)
        return std::unexpected(std::move(versionResult.error()));
    auto version = std::move(*versionResult);
    if (version < 18)
        return RpcPromise<Json>::make_failed("Server is not new enough");
    auto pair = RpcPromise<Json>::make_pair();
    Uuid uuid(m_root.random());
    std::unique_lock locker(m_messageMutex, std::defer_lock);
    lock_with_diagnostics(locker);
    m_universeMessageResponses[uuid] = pair.second;
    locker.unlock();
    auto operation38 = m_connection->pushSingle(
        std::make_shared<UniverseMessage>(connectionId, message, args, uuid));
    if (!operation38)
        return std::unexpected(std::move(operation38.error()));
    return pair.first;
}

MessageResponseResult UniverseClient::receive_message(String const& message, bool const& local,
                                                      JsonArray const& args) {
    for (auto&& p : m_scriptContexts) {
        auto response = recover_lua_script_error(p.second->handle_message(message, local, args));
        if (!response || *response)
            return response;
    }
    return {};
}

}  // namespace Star
