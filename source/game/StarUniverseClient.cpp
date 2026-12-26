import star.json;
import star.json_codec;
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
using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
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
import star.world_actor;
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
import star.content_runtime;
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
import star.server_client_context;
import star.statistics;
import star.team_client;

import star.sky;

import star.net_element;

import star.algorithm;
namespace Star {

UniverseClient::UniverseClient(Root& root) : root_(root), storageTriggerDeadline_() {}

std::expected<std::shared_ptr<UniverseClient>, StarException>
UniverseClient::create(Root& root, std::shared_ptr<PlayerStorage> playerStorage,
                       std::shared_ptr<Statistics> statistics,
                       String const& customWorldStorageDir) {
    auto binding = root.content().pin();
    auto client = std::shared_ptr<UniverseClient>(new UniverseClient(root));
    client->playerStorage_ = std::move(playerStorage);
    client->statistics_ = std::move(statistics);
    client->customWorldStorageDirectory_ = customWorldStorageDir;
    client->pause_ = std::make_shared<std::atomic<bool>>(false);
    auto luaRootResult = LuaRoot::create(root);
    if (!luaRootResult)
        return std::unexpected(std::move(luaRootResult.error()));
    auto luaRoot = std::move(*luaRootResult);
    client->luaRoot_ = std::move(luaRoot);
    auto reset = client->reset_(binding.snapshot());
    if (!reset)
        return std::unexpected(std::move(reset.error()));
    return client;
}

UniverseClient::~UniverseClient() {
    if (auto disconnected = disconnect(); !disconnected)
        EmergencyLog::error("Error disconnecting universe client during destruction: {}",
                            disconnected.error().what());
    if (luaRoot_) {
        if (auto stopped = luaRoot_->shutdown(); !stopped)
            EmergencyLog::error("Error shutting down universe Lua during destruction: {}",
                                stopped.error().what());
    }
}

Root& UniverseClient::root() const {
    return root_;
}

std::expected<void, StarException> UniverseClient::set_main_player(std::shared_ptr<Player> player) {
    if (is_connected())
        return std::unexpected(
            StarException("Cannot call UniverseClient::setMainPlayer while connected"));
    if (player && player->is_temporary())
        return std::unexpected(
            StarException("A temporary character cannot log in as a new session"));
    if (!unsavedCharacters_.empty()) {
        if (player) {
            auto selectedId = player->uuid();
            if (!selectedId)
                return std::unexpected(std::move(selectedId.error()));
            for (auto const& retained : unsavedCharacters_) {
                auto retainedId = retained->uuid();
                if (!retainedId)
                    return std::unexpected(std::move(retainedId.error()));
                if (*retainedId == *selectedId) {
                    player = retained;
                    break;
                }
            }
        }
        if (auto saved = save_characters_(); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    if (mainPlayer_) {
        auto saved = playerStorage_->save_player(*mainPlayer_);
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        mainPlayer_->set_client_context({});
        mainPlayer_->set_statistics({});
        mainPlayer_->set_universe_client(std::nullopt);
    }
    mainPlayer_ = std::move(player);
    if (mainPlayer_) {
        mainPlayer_->set_client_context(clientContext_);
        mainPlayer_->set_statistics(statistics_);
        mainPlayer_->set_universe_client(std::ref(*this));
        auto uuidResult = mainPlayer_->uuid();
        if (!uuidResult)
            return std::unexpected(std::move(uuidResult.error()));
        auto uuid = std::move(*uuidResult);
        auto backedUp = playerStorage_->backup_cycle(uuid);
        if (!backedUp)
            return std::unexpected(std::move(backedUp.error()));
        auto saved = playerStorage_->save_player(*mainPlayer_);
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        return playerStorage_->move_to_front(uuid);
    }
    return {};
}

std::shared_ptr<Player> UniverseClient::main_player() const {
    return mainPlayer_;
}

std::expected<std::optional<String>, StarException>
UniverseClient::connect(UniverseConnection connection, bool allowAssetsMismatch,
                        String const& account, String const& password, bool const& forceLegacy) {
    auto binding = root_.content().pin();
    auto joined = [&]() -> std::expected<std::optional<String>, StarException> {
        auto assetsResult = binding.snapshot().get<Assets>();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto initialInput = mainPlayer_ ? mainPlayer_->input() : std::nullopt;
        auto operation1 = reset_(binding.snapshot());
        if (!operation1)
            return std::unexpected(std::move(operation1.error()));
        disconnectReason_.reset();
        if (!mainPlayer_)
            return std::unexpected(
                StarException("Cannot call UniverseClient::connect with no main player"));
        mainPlayer_->set_input(initialInput);
        auto timeoutJsonResult = assets->json("/client.config:serverConnectTimeout");
        if (!timeoutJsonResult)
            return std::unexpected(std::move(timeoutJsonResult.error()));
        auto timeoutJson = std::move(*timeoutJsonResult);
        auto timeoutResult = timeoutJson.as<std::uint64_t>();
        if (!timeoutResult)
            return std::unexpected(std::move(timeoutResult.error()));
        auto timeout = std::move(*timeoutResult);
        auto operation2 =
            root_.logger().info("UniverseClient: Connecting to server, packet timeout is {}ms",
                                timeout);
        if (!operation2)
            return std::unexpected(std::move(operation2.error()));
        auto protocolRequest = std::make_shared<ProtocolRequestPacket>(STAR_PROTOCOL_VERSION);
        if (!forceLegacy)
            protocolRequest->set_compression_mode(PacketCompressionMode::Enabled);
        auto operation3 = connection.push_single(std::move(protocolRequest));
        if (!operation3)
            return std::unexpected(std::move(operation3.error()));
        auto operation4 = connection.send_all(timeout);
        if (!operation4)
            return std::unexpected(std::move(operation4.error()));
        auto operation5 = connection.receive_any(timeout);
        if (!operation5)
            return std::unexpected(std::move(operation5.error()));
        auto nextPacketResult = connection.pull_single();
        if (!nextPacketResult)
            return std::unexpected(std::move(nextPacketResult.error()));
        auto nextPacket = std::move(*nextPacketResult);
        auto protocolResponse = as<ProtocolResponsePacket>(nextPacket);
        if (!nextPacket)
            return String("Join failed! Expected ProtocolResponse, but none received");
        if (!protocolResponse) {
            auto typeName = packet_type_name(nextPacket->type());
            if (!typeName)
                return std::unexpected(std::move(typeName.error()));
            return String(
                Star::format("Join failed! Expected ProtocolResponse, got {}", *typeName));
        }
        if (!protocolResponse->allowed)
            return String(Star::format("Join failed! Server does not support connections with "
                                       "protocol version {}",
                                       STAR_PROTOCOL_VERSION));
        VersionNumber peerVersion = LEGACY_VERSION;
        bool statusEffectNames = false;
        bool subWorldRetirement = false;
        bool mainWorldBatch = false;
        bool legacyServer =
            forceLegacy || protocolResponse->compression_mode() != PacketCompressionMode::Enabled;
        auto socketResult = connection.packet_socket();
        if (!socketResult)
            return std::unexpected(std::move(socketResult.error()));
        auto& socket = socketResult->get();
        if (!legacyServer) {
            auto compressed = as_ref<CompressedPacketSocket>(socket);
            if (protocolResponse->info) {
                auto version = read_open_protocol_version(protocolResponse->info, 1);
                if (!version)
                    return std::unexpected(std::move(version.error()));
                peerVersion = NetCompatibilityRules::select_version(*version);
                auto capability =
                    protocolResponse->info.get<bool>(STATUS_EFFECT_NAMES_CAPABILITY, false);
                if (!capability)
                    return std::unexpected(std::move(capability.error()));
                statusEffectNames = *capability;
                auto retirement =
                    protocolResponse->info.get<bool>(SUB_WORLD_RETIREMENT_CAPABILITY, false);
                if (!retirement)
                    return std::unexpected(std::move(retirement.error()));
                subWorldRetirement = *retirement;
                auto batch = protocolResponse->info.get<bool>(MAIN_WORLD_BATCH_CAPABILITY, false);
                if (!batch)
                    return std::unexpected(std::move(batch.error()));
                mainWorldBatch = *batch && peerVersion >= 16;
                auto compressionNameResult =
                    protocolResponse->info.get<String>("compression", "None");
                if (!compressionNameResult)
                    return std::unexpected(std::move(compressionNameResult.error()));
                auto compressionName = std::move(*compressionNameResult);
                if (compressed) {
                    auto compressionResult =
                        maybe_enum_value<NET_COMPRESSION_MODE_NAMES>(compressionName);
                    if (!compressionResult)
                        return std::unexpected(std::move(compressionResult.error()));
                    auto compression = std::move(*compressionResult);
                    if (!compression)
                        return String(
                            Star::format("Join failed! Unknown net stream connection type '{}'",
                                         compressionName));
                    auto nameResult = enum_name<NET_COMPRESSION_MODE_NAMES>(*compression);
                    if (!nameResult)
                        return std::unexpected(std::move(nameResult.error()));
                    auto operation6 =
                        root_.logger().info("UniverseClient: Using '{}' network stream compression",
                                            *nameResult);
                    if (!operation6)
                        return std::unexpected(std::move(operation6.error()));
                    compressed->get().set_compression_stream_enabled(*compression ==
                                                                     NetCompressionMode::Zstd);
                }
            } else {
                peerVersion = 1;
                if (compressed) {
                    auto operation7 =
                        root_.logger().info("UniverseClient: Defaulting to Zstd network stream "
                                            "compression (older server version)");
                    if (!operation7)
                        return std::unexpected(std::move(operation7.error()));
                    compressed->get().set_compression_stream_enabled(true);
                }
            }
        }
        auto rules = NetCompatibilityRules(peerVersion)
                         .with_status_effect_names(statusEffectNames)
                         .with_sub_world_retirement(subWorldRetirement);
        socket.set_net_rules(rules);
        auto uuidResult = mainPlayer_->uuid();
        if (!uuidResult)
            return std::unexpected(std::move(uuidResult.error()));
        auto uuid = std::move(*uuidResult);
        auto nameResult = mainPlayer_->name();
        if (!nameResult)
            return std::unexpected(std::move(nameResult.error()));
        auto name = std::move(*nameResult);
        auto shipDataResult = playerStorage_->load_ship_data(uuid);
        if (!shipDataResult)
            return std::unexpected(std::move(shipDataResult.error()));
        auto shipData = std::move(*shipDataResult);
        auto request =
            std::make_shared<ClientConnectPacket>(assets->digest(), allowAssetsMismatch, uuid, name,
                                                  mainPlayer_->ship_species(), std::move(shipData),
                                                  mainPlayer_->ship_upgrades(),
                                                  mainPlayer_->log().intro_complete(), account);
        if (!legacyServer) {
            // Older servers use this value directly as their outbound layout.
            JsonObject info{{"brand", "Asterbound"}, {"openProtocolVersion", rules.version()}};
            // Echo only a capability this server offered; numeric versions are not mutual feature flags.
            if (rules.supports_status_effect_names())
                info.try_emplace(STATUS_EFFECT_NAMES_CAPABILITY, true);
            if (rules.supports_sub_world_retirement())
                info.try_emplace(SUB_WORLD_RETIREMENT_CAPABILITY, true);
            // Only streaming TCP frames each envelope separately. Other wire
            // modes can coalesce it with an adjacent (possibly large) subworld.
            auto tcp = as_ref<TcpPacketSocket>(socket);
            mainWorldBatch = mainWorldBatch && (as_ref<LocalPacketSocket>(socket) ||
                                                (tcp && tcp->get().compression_stream_enabled()));
            if (mainWorldBatch)
                info.try_emplace(MAIN_WORLD_BATCH_CAPABILITY, true);
            if (auto transport = as_ref<CompressedPacketSocket>(socket);
                transport && !rules.is_legacy() && protocolResponse->info) {
                auto offered = protocolResponse->info.get<bool>(
                    CompressedPacketSocket::WORLD_START_FRAGMENTS_CAPABILITY, false);
                if (!offered)
                    return std::unexpected(std::move(offered.error()));
                if (*offered) {
                    info.try_emplace(CompressedPacketSocket::WORLD_START_FRAGMENTS_CAPABILITY, true);
                    transport->get().enable_world_start_receive();
                    auto delta = protocolResponse->info.get<bool>(
                        CompressedPacketSocket::WORLD_PROPERTY_DELTA_CAPABILITY, false);
                    if (!delta)
                        return std::unexpected(std::move(delta.error()));
                    if (*delta) {
                        info.try_emplace(CompressedPacketSocket::WORLD_PROPERTY_DELTA_CAPABILITY, true);
                        transport->get().enable_property_deltas();
                    }
                }
            }
            request->info = std::move(info);
        }
        auto operation8 = connection.push_single(std::move(request));
        if (!operation8)
            return std::unexpected(std::move(operation8.error()));
        auto operation9 = connection.send_all(timeout);
        if (!operation9)
            return std::unexpected(std::move(operation9.error()));
        auto operation10 = connection.receive_any(timeout);
        if (!operation10)
            return std::unexpected(std::move(operation10.error()));
        auto packetResult = connection.pull_single();
        if (!packetResult)
            return std::unexpected(std::move(packetResult.error()));
        auto packet = std::move(*packetResult);
        if (auto challenge = as<HandshakeChallengePacket>(packet)) {
            auto operation11 = root_.logger().info("UniverseClient: Sending Handshake Response");
            if (!operation11)
                return std::unexpected(std::move(operation11.error()));
            auto operation12 = connection.push_single(std::make_shared<HandshakeResponsePacket>(
                HandshakeResponsePacket::password_digest(password, account,
                                                         challenge->passwordSalt)));
            if (!operation12)
                return std::unexpected(std::move(operation12.error()));
            auto operation13 = connection.send_all(timeout);
            if (!operation13)
                return std::unexpected(std::move(operation13.error()));
            auto operation14 = connection.receive_any(timeout);
            if (!operation14)
                return std::unexpected(std::move(operation14.error()));
            auto responseResult = connection.pull_single();
            if (!responseResult)
                return std::unexpected(std::move(responseResult.error()));
            auto response = std::move(*responseResult);
            packet = std::move(response);
        }
        if (auto success = as<ConnectSuccessPacket>(packet)) {
            universeClock_ = std::make_shared<Clock>();
            auto context = ClientContext::create(root_.logger(), success->serverUuid, uuid,
                                                 success->clientId, rules);
            if (!context)
                return std::unexpected(std::move(context.error()));
            clientContext_ = std::move(*context);
            teamClient_ = std::make_shared<TeamClient>(root_, mainPlayer_, clientContext_);
            mainPlayer_->set_client_context(clientContext_);
            mainPlayer_->set_statistics(statistics_);
            mainPlayer_->set_universe_client(std::ref(*this));
            // The main world's worker callbacks capture this session's database by value.
            auto celestial =
                CelestialSlaveDatabase::create(assets, root_.random(),
                                               std::move(success->celestialInformation));
            if (!celestial)
                return std::unexpected(std::move(celestial.error()));
            celestialDatabase_ = std::move(*celestial);
            auto worldResult = WorldClient::create(root_, mainPlayer_, luaRoot_, *this);
            if (!worldResult)
                return std::unexpected(std::move(worldResult.error()));
            auto world = std::move(*worldResult);
            worldClient_ = std::move(world);
            worldClient_->client_state().set_net_compatibility_rules(rules);
            worldClient_->set_async_lighting(true);
            auto systemResult = SystemWorldClient::create(root_, universeClock_, celestialDatabase_,
                                                          mainPlayer_->universe_map());
            if (!systemResult)
                return std::unexpected(std::move(systemResult.error()));
            auto system = std::move(*systemResult);
            systemWorldClient_ = std::move(system);
            connection_ = std::move(connection);
            mainWorldBatch_ = mainWorldBatch;
            auto operation15 =
                root_.logger()
                    .info("UniverseClient: Joined {} server as client {} (Open protocol {})",
                          legacyServer ? "Starbound" : "OpenStarbound-compatible",
                          success->clientId, rules.version());
            if (!operation15)
                return std::unexpected(std::move(operation15.error()));
            return {};
        }
        if (auto failure = as<ConnectFailurePacket>(packet)) {
            auto operation16 =
                root_.logger().error("UniverseClient: Join failed: {}", failure->reason);
            if (!operation16)
                return std::unexpected(std::move(operation16.error()));
            return failure->reason;
        }
        if (packet) {
            auto typeName = packet_type_name(packet->type());
            if (!typeName)
                return std::unexpected(std::move(typeName.error()));
            return String(
                Star::format("Join failed! Expected ConnectSuccess/Failure, got {}", *typeName));
        }
        return String("Join failed! Expected ConnectSuccess/Failure, but none received");
    }();
    if (!joined && (connection_ || worldClient_ || clientContext_)) {
        auto cleared = reset_(binding.snapshot());
        if (!cleared)
            return std::unexpected(joined.error().with_context(
                Star::format("Error rolling back universe connection: {}",
                             cleared.error().what())));
    }
    return joined;
}

bool UniverseClient::is_connected() const {
    return connection_ && connection_->is_open();
}

std::expected<void, StarException> UniverseClient::disconnect() {
    if (retiringSession_)
        return {};
    auto binding = root_.content().pin();
    retiringSession_ = true;
    auto retired = make_scope_exit([&] { retiringSession_ = false; });
    stop_sub_world_admission_();
    auto drained = [&]() -> std::expected<void, StarException> {
        auto assetsResult = binding.snapshot().get<Assets>();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto timeoutJsonResult = assets->json("/client.config:serverDisconnectTimeout");
        if (!timeoutJsonResult)
            return std::unexpected(std::move(timeoutJsonResult.error()));
        auto timeoutJson = std::move(*timeoutJsonResult);
        auto timeoutResult = timeoutJson.as<std::int64_t>();
        if (!timeoutResult)
            return std::unexpected(std::move(timeoutResult.error()));
        auto timeout = std::move(*timeoutResult);
        if (is_connected()) {
            auto operation17 = root_.logger().info("UniverseClient: Client disconnecting...");
            if (!operation17)
                return std::unexpected(std::move(operation17.error()));
            auto operation18 =
                connection_->push_single(std::make_shared<ClientDisconnectRequestPacket>());
            if (!operation18)
                return std::unexpected(std::move(operation18.error()));
        }
        while (connection_) {
            auto operation19 = connection_->send_all(timeout);
            if (!operation19)
                return std::unexpected(std::move(operation19.error()));
            auto receivedResult = connection_->receive_any(timeout);
            if (!receivedResult)
                return std::unexpected(std::move(receivedResult.error()));
            auto received = std::move(*receivedResult);
            if (!received)
                break;
            auto packetsResult = connection_->pull();
            if (!packetsResult)
                return std::unexpected(std::move(packetsResult.error()));
            auto packets = std::move(*packetsResult);
            auto operation20 = handle_packets_(binding.snapshot(), packets);
            if (!operation20)
                return std::unexpected(std::move(operation20.error()));
        }
        return {};
    }();
    root_.timing().set_time_scale(1.0f);
    auto cleared = reset_(binding.snapshot());
    if (mainPlayer_)
        mainPlayer_->set_universe_client(std::nullopt);
    mainPlayer_.reset();
    if (!drained) {
        if (!cleared)
            return std::unexpected(drained.error().with_context(
                Star::format("Error resetting disconnected universe: {}", cleared.error().what())));
        return std::unexpected(std::move(drained.error()));
    }
    return cleared;
}

std::optional<String> UniverseClient::disconnect_reason() const {
    return disconnectReason_;
}

std::expected<unsigned, StarException> UniverseClient::connection_version() {
    if (!connection_)
        return std::unexpected(StarException("Universe client is not connected"));
    auto socketResult = connection_->packet_socket();
    if (!socketResult)
        return std::unexpected(std::move(socketResult.error()));
    auto socket = std::move(*socketResult);
    return socket.get().net_rules().version();
}

std::shared_ptr<WorldClient> UniverseClient::world_client() const {
    return worldClient_;
}

std::shared_ptr<SystemWorldClient> UniverseClient::system_world_client() const {
    return systemWorldClient_;
}

std::expected<void, StarException> UniverseClient::update(float dt) {
    auto binding = root_.content().pin();
    auto assetsResult = binding.snapshot().get<Assets>();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    if (!is_connected())
        return {};
    if (!warping_ && std::holds_alternative<std::monostate>(pendingWarp_)) {
        if (auto request = mainPlayer_->pull_pending_warp()) {
            auto actionResult = parse_warp_action(request->action);
            if (!actionResult)
                return std::unexpected(std::move(actionResult.error()));
            auto action = std::move(*actionResult);
            auto operation42 = warp_player(action, bool(request->animation),
                                           request->animation.value_or("default"), request->deploy);
            if (!operation42)
                return std::unexpected(std::move(operation42.error()));
        }
    }
    if (!std::holds_alternative<std::monostate>(pendingWarp_)) {
        auto versionResult = connection_version();
        if (!versionResult)
            return std::unexpected(std::move(versionResult.error()));
        auto version = std::move(*versionResult);
        if (version < 15) {
            if (std::holds_alternative<WarpToWorld>(pendingWarp_)) {
                auto const& target = std::get<WarpToWorld>(pendingWarp_);
                if (std::holds_alternative<CustomWorldId>(target.world) ||
                    std::holds_alternative<ClientCustomWorldId>(target.world)) {
                    auto operation43 = root_.logger().warn(
                        "Attempting to warp to a custom world on an old server, cancelling.");
                    if (!operation43)
                        return std::unexpected(std::move(operation43.error()));
                    pendingWarp_ = WarpAction();
                    warping_.reset();
                    warpDelay_.reset();
                }
            }
        }
    }
    if (!std::holds_alternative<std::monostate>(pendingWarp_) &&
        ((warping_ && !mainPlayer_->is_teleporting_out()) || (!warping_ && warpDelay_.tick(dt)))) {
        auto operation44 = connection_->push_single(
            std::make_shared<PlayerWarpPacket>(std::exchange(pendingWarp_, {}),
                                               mainPlayer_->is_deploying()));
        if (!operation44)
            return std::unexpected(std::move(operation44.error()));
        warpDelay_.reset();
        warpRequestPending_ = true;
        warpResultReceived_ = false;
        warpRequestWorldGeneration_ = characterWorldGeneration_;
        if (warping_) {
            auto minimumJsonResult = assets->json("/client.config:playerWarpCinemaMinimumTime");
            if (!minimumJsonResult)
                return std::unexpected(std::move(minimumJsonResult.error()));
            auto minimumJson = std::move(*minimumJsonResult);
            auto minimumResult = minimumJson.as<float>();
            if (!minimumResult)
                return std::unexpected(std::move(minimumResult.error()));
            auto minimum = std::move(*minimumResult);
            warpCinemaCancelTimer_ = GameTimer(minimum);
            String path = mainPlayer_->is_deploying()
                              ? std::string_view("/client.config:deployCinematic")
                              : std::string_view("/client.config:warpCinematic");
            auto cinematicPathJsonResult = assets->json(path);
            if (!cinematicPathJsonResult)
                return std::unexpected(std::move(cinematicPathJsonResult.error()));
            auto cinematicPathJson = std::move(*cinematicPathJsonResult);
            auto cinematicPathResult = cinematicPathJson.as<String>();
            if (!cinematicPathResult)
                return std::unexpected(std::move(cinematicPathResult.error()));
            auto cinematicPath = std::move(*cinematicPathResult);
            cinematicPath =
                cinematicPath.replace_tags(StringMap<String>{{"species", mainPlayer_->species()}});
            auto baseResult = assets->json(path + "Base");
            if (!baseResult)
                return std::unexpected(std::move(baseResult.error()));
            auto base = std::move(*baseResult);
            auto cinematicResult = assets->json(cinematicPath);
            if (!cinematicResult)
                return std::unexpected(std::move(cinematicResult.error()));
            auto cinematic = std::move(*cinematicResult);
            auto merged = json_merge(base, cinematic);
            auto operation45 = mainPlayer_->set_pending_cinematic(merged);
            if (!operation45)
                return std::unexpected(std::move(operation45.error()));
        }
    }
    if (warpCinemaCancelTimer_) {
        warpCinemaCancelTimer_->tick(root_.timing().time_step());
        if (warpCinemaCancelTimer_->ready() && !warping_) {
            warpCinemaCancelTimer_.reset();
            auto operation46 = mainPlayer_->set_pending_cinematic(Json());
            if (!operation46)
                return std::unexpected(std::move(operation46.error()));
            auto operation47 = mainPlayer_->teleport_in();
            if (!operation47)
                return std::unexpected(std::move(operation47.error()));
        }
    }
    auto operation48 = connection_->receive();
    if (!operation48)
        return std::unexpected(std::move(operation48.error()));
    auto handled = [&]() -> std::expected<void, StarException> {
        auto packetsResult = connection_->pull();
        if (!packetsResult)
            return std::unexpected(std::move(packetsResult.error()));
        auto packets = std::move(*packetsResult);
        return handle_packets_(binding.snapshot(), packets);
    }();
    if (!handled) {
        auto logged =
            root_.logger().error_exception("Exception caught handling incoming server packets",
                                           ExceptionDiagnostic(handled.error()));
        auto cleared = reset_(binding.snapshot());
        if (!disconnectReason_)
            disconnectReason_ = "Exception caught handling incoming server packets, check log";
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
    if (!is_connected())
        return {};
    root_.log_map().set("universe_time_client", universeClock_->time());
    auto operation49 = statistics_->update();
    if (!operation49)
        return std::unexpected(std::move(operation49.error()));
    if (!*pause_) {
        auto operation50 = worldClient_->update(dt);
        if (!operation50)
            return std::unexpected(std::move(operation50.error()));
        for (auto&& p : scriptContexts_) {
            auto operation51 = recover_lua_script_error(p.second->update());
            if (!operation51)
                return std::unexpected(std::move(operation51.error()));
        }
    }
    auto worldPackets = worldClient_->get_outgoing_packets();
    if (mainWorldBatch_ &&
        can_batch_main_world_updates(clientContext_->connection_id(), worldPackets)) {
        auto batch =
            std::make_shared<ClientSubWorldPackets>(MAIN_CLIENT_WORLD_ID, std::move(worldPackets));
        if (auto sent = connection_->push_single(std::move(batch)); !sent)
            return std::unexpected(std::move(sent.error()));
    } else if (auto sent = connection_->push(std::move(worldPackets)); !sent) {
        return std::unexpected(std::move(sent.error()));
    }
    List<ClientSubWorldId> retiringSubWorlds;
    for (auto const& [id, slot] : subWorldSlots_) {
        if (slot.phase != SubWorldPhase::Started)
            continue;
        auto output = slot.thread->pull_output();
        if (!output.packets.empty()) {
            if (auto sent = connection_->push(std::move(output.packets)); !sent)
                return std::unexpected(std::move(sent.error()));
        }
        if (output.finished)
            retiringSubWorlds.push_back(id);
    }
    for (auto id : retiringSubWorlds)
        if (auto retired = retire_sub_world_(id); !retired)
            return std::unexpected(std::move(retired.error()));
    for (auto const& uuid : universeMessagePromises_.keys()) {
        auto reply = universeMessagePromises_[uuid].poll_result();
        if (!reply)
            return std::unexpected(std::move(reply.error()));
        if (!*reply)
            continue;
        auto sent = connection_->push_single(
            std::make_shared<UniverseMessageResponse>(std::move(**reply), uuid));
        if (!sent)
            return std::unexpected(std::move(sent.error()));
        universeMessagePromises_.remove(uuid);
    }
    List<Message> messages;
    {
        std::unique_lock locker(messageMutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        messages = std::move(universeMessages_);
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
            std::unique_lock locker(messageMutex_, std::defer_lock);
            lock_with_diagnostics(locker);
            messages.erase(messages.begin(), messages.begin() + i + 1);
            messages.append_range(std::move(universeMessages_));
            universeMessages_ = std::move(messages);
            return std::unexpected(std::move(error));
        }
    }
    if (!*pause_) {
        auto operation59 = systemWorldClient_->update(dt);
        if (!operation59)
            return std::unexpected(std::move(operation59.error()));
    }
    auto operation60 = connection_->push(systemWorldClient_->pull_outgoing_packets());
    if (!operation60)
        return std::unexpected(std::move(operation60.error()));
    auto operation61 = teamClient_->update();
    if (!operation61)
        return std::unexpected(std::move(operation61.error()));
    for (auto& result : teamClient_->pull_invite_results()) {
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
        pendingMessages_.emplace_back(MessageContext{MessageContext::CommandResult}, 0, "",
                                      printout);
    }
    auto contextUpdateResult = clientContext_->write_update();
    if (!contextUpdateResult)
        return std::unexpected(std::move(contextUpdateResult.error()));
    auto contextUpdate = std::move(*contextUpdateResult);
    if (!contextUpdate.empty()) {
        auto operation62 = connection_->push_single(
            std::make_shared<ClientContextUpdatePacket>(std::move(contextUpdate)));
        if (!operation62)
            return std::unexpected(std::move(operation62.error()));
    }
    auto requests = celestialDatabase_->pull_requests();
    if (!requests.empty()) {
        auto operation63 =
            connection_->push_single(std::make_shared<CelestialRequestPacket>(std::move(requests)));
        if (!operation63)
            return std::unexpected(std::move(operation63.error()));
    }
    auto operation64 = connection_->send();
    if (!operation64)
        return std::unexpected(std::move(operation64.error()));
    if (std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() +
                                                                std::chrono::microseconds(500)) >=
        storageTriggerDeadline_) {
        if (auto saved = save_characters_(); !saved)
            return std::unexpected(std::move(saved.error()));
        if (mainPlayer_ && !mainPlayer_->is_temporary()) {
            auto originalResult = player_is_original();
            if (!originalResult)
                return std::unexpected(std::move(originalResult.error()));
            auto original = std::move(*originalResult);
            if (original) {
                auto uuidResult = mainPlayer_->uuid();
                if (!uuidResult)
                    return std::unexpected(std::move(uuidResult.error()));
                auto uuid = std::move(*uuidResult);
                auto operation66 = playerStorage_->move_to_front(uuid);
                if (!operation66)
                    return std::unexpected(std::move(operation66.error()));
            }
        }
        auto intervalJsonResult = assets->json("/client.config:storageTriggerInterval");
        if (!intervalJsonResult)
            return std::unexpected(std::move(intervalJsonResult.error()));
        auto intervalJson = std::move(*intervalJsonResult);
        auto intervalResult = intervalJson.as<std::uint64_t>();
        if (!intervalResult)
            return std::unexpected(std::move(intervalResult.error()));
        auto interval = std::move(*intervalResult);
        storageTriggerDeadline_ =
            std::chrono::time_point_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() + std::chrono::microseconds(500)) +
            std::chrono::milliseconds(interval);
    }
    if (!worldClient_->main_player_dead() || mainPlayer_->mode_config().permadeath) {
        respawnWarped_ = respawning_ = false;
    } else if (respawning_) {
        if (respawnTimer_.tick(dt)) {
            bool ownShip = player_on_own_ship();
            if (ownShip || worldClient_->respawn_in_world()) {
                auto operation69 = worldClient_->revive_main_player();
                if (!operation69)
                    return std::unexpected(std::move(operation69.error()));
                respawning_ = false;
            } else if (!ownShip && !respawnWarped_) {
                if (respawnTimer_.duration > 0.f) {
                    auto cinematic =
                        assets->json("/client.config:respawnCinematic").and_then(&Json::as<String>);
                    if (!cinematic)
                        return std::unexpected(std::move(cinematic.error()));
                    auto mode = enum_name<PLAYER_MODE_NAMES>(mainPlayer_->mode_type());
                    if (!mode)
                        return std::unexpected(std::move(mode.error()));
                    auto path = cinematic->replace_tags(
                        StringMap<String>{{"species", mainPlayer_->species()},
                                          {"mode", String(*mode)}});
                    if (auto result = mainPlayer_->set_pending_cinematic(Json(std::move(path)));
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
                respawnWarped_ = true;
                pendingWarp_ = WarpAlias::OwnShip;
                warpDelay_.reset();
                respawning_ = false;
            }
        }
    } else if (respawnWarped_) {
        if (respawnTimer_.tick(dt) && player_on_own_ship()) {
            auto operation71 = worldClient_->revive_main_player();
            if (!operation71)
                return std::unexpected(std::move(operation71.error()));
            respawnWarped_ = respawning_ = false;
        }
    } else {
        respawning_ = true;
        respawnTimer_.reset();
    }
    celestialDatabase_->cleanup();
    if (auto stats = connection_->incoming_stats()) {
        root_.log_map().set("net_total_incoming",
                            Star::format("{:4.3f} kB/s", stats->bytesPerSecond / 1000.f));
        auto typeName = packet_type_name(stats->worstPacketType);
        if (!typeName)
            return std::unexpected(std::move(typeName.error()));
        root_.log_map().set("net_worst_incoming",
                            Star::format("^cyan;{}^reset; ({:4.3f} kB/s)", *typeName,
                                         float(stats->worstPacketSize) / 1000.f));
    }
    if (auto stats = connection_->outgoing_stats()) {
        root_.log_map().set("net_total_outgoing",
                            Star::format("{:4.3f} kB/s", stats->bytesPerSecond / 1000.f));
        auto typeName = packet_type_name(stats->worstPacketType);
        if (!typeName)
            return std::unexpected(std::move(typeName.error()));
        root_.log_map().set("net_worst_outgoing",
                            Star::format("^cyan;{}^reset; ({:4.3f} kB/s)", *typeName,
                                         float(stats->worstPacketSize) / 1000.f));
    }
    return process_character_requests_(binding.snapshot());
}

std::optional<BeamUpRule> UniverseClient::beam_up_rule() const {
    if (auto worldTemplate = current_template())
        if (auto parameters = worldTemplate->world_parameters())
            return parameters->beamUpRule;

    return {};
}

std::expected<bool, StarException> UniverseClient::can_beam_up() const {
    auto world = clientContext_->player_world_id();
    if (std::holds_alternative<std::monostate>(world) ||
        std::holds_alternative<ClientShipWorldId>(world))
        return false;
    if (mainPlayer_->is_admin())
        return true;
    if (mainPlayer_->is_dead() || mainPlayer_->is_teleporting())
        return false;
    auto rule = beam_up_rule();
    if (rule == BeamUpRule::Anywhere || rule == BeamUpRule::AnywhereWithWarning)
        return true;
    if (rule == BeamUpRule::Surface) {
        if (mainPlayer_->mode_config().allowBeamUpUnderground)
            return true;
        return mainPlayer_->is_outside();
    }
    return false;
}

std::expected<bool, StarException> UniverseClient::can_beam_down(bool deploy) const {
    auto orbit = clientContext_->orbit_warp_action();
    if (!orbit || flying())
        return false;
    if (!deploy && orbit->second == WarpMode::DeployOnly)
        return false;
    if (deploy) {
        if (orbit->second == WarpMode::BeamOnly)
            return false;
        auto canDeployResult = mainPlayer_->can_deploy();
        if (!canDeployResult)
            return std::unexpected(std::move(canDeployResult.error()));
        auto canDeploy = std::move(*canDeployResult);
        if (!canDeploy)
            return false;
    }
    if (mainPlayer_->is_admin())
        return true;
    return !mainPlayer_->is_dead() && !mainPlayer_->is_teleporting() &&
           clientContext_->has_ship_capability("teleport");
}

std::expected<bool, StarException> UniverseClient::can_beam_to_team_ship() const {
    auto world = clientContext_->player_world_id();
    if (std::holds_alternative<std::monostate>(world))
        return false;
    if (mainPlayer_->is_admin())
        return true;
    auto beamUpResult = can_beam_up();
    if (!beamUpResult)
        return std::unexpected(std::move(beamUpResult.error()));
    auto beamUp = std::move(*beamUpResult);
    if (beamUp)
        return true;
    return std::holds_alternative<ClientShipWorldId>(world) &&
           clientContext_->has_ship_capability("teleport");
}

std::expected<bool, StarException> UniverseClient::can_teleport() const {
    if (mainPlayer_->is_admin())
        return true;
    if (std::holds_alternative<ClientShipWorldId>(clientContext_->player_world_id()))
        return !flying() && clientContext_->has_ship_capability("teleport");
    return mainPlayer_->can_use_tool();
}

std::expected<void, StarException> UniverseClient::warp_player(WarpAction const& warpAction,
                                                               bool animate,
                                                               String const& animationType,
                                                               bool deploy) {
    if (warping_ || warpRequestPending_ || respawning_ || changingCharacter_)
        return {};
    auto operation21 = mainPlayer_->stop_lounging();
    if (!operation21)
        return std::unexpected(std::move(operation21.error()));
    if (std::holds_alternative<WarpToWorld>(warpAction)) {
        auto const& world = std::get<WarpToWorld>(warpAction);
        if (std::holds_alternative<std::monostate>(world.world) || world.world == player_world()) {
            if (std::holds_alternative<SpawnTargetPosition>(world.target))
                return mainPlayer_->move_to(std::get<SpawnTargetPosition>(world.target));
        }
    }
    if (animate) {
        auto operation22 = mainPlayer_->teleport_out(animationType, deploy);
        if (!operation22)
            return std::unexpected(std::move(operation22.error()));
        warping_ = warpAction;
        warpDelay_.reset();
    }
    pendingWarp_ = warpAction;
    return {};
}

std::expected<void, StarException> UniverseClient::fly_ship(Vec3I const& system,
                                                            SystemLocation const& destination,
                                                            Json const& settings) {
    if (!connection_)
        return std::unexpected(StarException("Universe client is not connected"));
    return connection_->push_single(std::make_shared<FlyShipPacket>(system, destination, settings));
}

std::shared_ptr<CelestialDatabase> UniverseClient::celestial_database() {
    return celestialDatabase_;
}

CelestialCoordinate UniverseClient::ship_coordinate() const {
    return clientContext_->ship_coordinate();
}

bool UniverseClient::player_on_own_ship() const {
    auto world = player_world();
    return std::holds_alternative<ClientShipWorldId>(world) &&
           std::get<ClientShipWorldId>(world) == clientContext_->player_uuid();
}

std::expected<bool, StarException> UniverseClient::player_is_original() const {
    auto uuidResult = main_player()->uuid();
    if (!uuidResult)
        return std::unexpected(std::move(uuidResult.error()));
    auto uuid = std::move(*uuidResult);
    return clientContext_->player_uuid() == uuid;
}

WorldId UniverseClient::player_world() const {
    // Before the connect handshake has been answered there is no client context
    // yet, and a caller (UI, Lua, the warp path below) can ask this question
    // anyway, so report "no world" instead of dereferencing a null context.
    if (auto clientContext = clientContext_)
        return clientContext->player_world_id();

    return {};
}

bool UniverseClient::is_admin() const {
    return mainPlayer_->is_admin();
}

Uuid UniverseClient::team_uuid() const {
    if (auto team = teamClient_->current_team())
        return *team;
    return clientContext_->player_uuid();
}

std::shared_ptr<WorldTemplate const> UniverseClient::current_template() const {
    return worldClient_->current_template();
}

std::shared_ptr<Sky const> UniverseClient::current_sky() const {
    return worldClient_->current_sky();
}

bool UniverseClient::flying() const {
    if (auto sky = current_sky())
        return sky->flying();
    return false;
}

std::expected<void, StarException> UniverseClient::send_chat(String const& text,
                                                             ChatSendMode sendMode,
                                                             std::optional<bool> speak,
                                                             std::optional<JsonObject> data) {
    auto commandResult = text.starts_with("/");
    if (!commandResult)
        return std::unexpected(std::move(commandResult.error()));
    auto command = std::move(*commandResult);
    if (speak.value_or(!command)) {
        auto operation23 = mainPlayer_->add_chat_message(text);
        if (!operation23)
            return std::unexpected(std::move(operation23.error()));
    }
    auto packet = std::make_shared<ChatSendPacket>(text, sendMode);
    if (data)
        packet->data = std::move(*data);
    if (!connection_)
        return std::unexpected(StarException("Universe client is not connected"));
    return connection_->push_single(std::move(packet));
}

List<ChatReceivedMessage> UniverseClient::pull_chat_messages() {
    return std::exchange(pendingMessages_, {});
}

std::uint16_t UniverseClient::players() {
    return clientContext_ ? clientContext_->player_count().players : 1;
}

std::uint16_t UniverseClient::max_players() {
    return clientContext_ ? clientContext_->player_count().maxPlayers : 1;
}

std::expected<void, StarException>
UniverseClient::set_lua_callbacks(String const& groupName, LuaCallbacks const& callbacks) {
    luaRoot_->add_callbacks(groupName, callbacks);
    return {};
}

std::expected<void, StarException> UniverseClient::restart_lua() {
    auto binding = root_.content().pin();
    auto operation24 = luaRoot_->restart();
    if (!operation24)
        return std::unexpected(std::move(operation24.error()));
    auto assetsResult = binding.snapshot().get<Assets>();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    auto configResult = assets->json("/client.config");
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = std::move(*configResult);
    auto pauseResult = config.get<float>("luaGcPause");
    if (!pauseResult)
        return std::unexpected(std::move(pauseResult.error()));
    auto pause = std::move(*pauseResult);
    auto stepResult = config.get<float>("luaGcStepMultiplier");
    if (!stepResult)
        return std::unexpected(std::move(stepResult.error()));
    auto step = std::move(*stepResult);
    luaRoot_->tune_auto_garbage_collection(pause, step);
    return {};
}

std::expected<void, StarException> UniverseClient::start_lua_scripts() {
    auto binding = root_.content().pin();
    auto started = [&]() -> std::expected<void, StarException> {
        auto assetsResult = binding.snapshot().get<Assets>();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto contextsJsonResult = assets->json("/client.config:universeScriptContexts");
        if (!contextsJsonResult)
            return std::unexpected(std::move(contextsJsonResult.error()));
        auto contexts = contextsJsonResult->iterate_object();
        if (!contexts)
            return std::unexpected(std::move(contexts.error()));
        for (auto const& p : *contexts) {
            auto script = std::make_shared<ScriptComponent>(root_);
            auto operation25 = script->set_lua_root(luaRoot_);
            if (!operation25)
                return std::unexpected(std::move(operation25.error()));
            auto scriptsResult = p.second.as<StringList>();
            if (!scriptsResult)
                return std::unexpected(std::move(scriptsResult.error()));
            auto scripts = std::move(*scriptsResult);
            auto operation26 = script->set_scripts(std::move(scripts));
            if (!operation26)
                return std::unexpected(std::move(operation26.error()));
            auto callbacksResult =
                lua_bindings::make_universe_client_thread_callbacks(root_, *this);
            if (!callbacksResult)
                return std::unexpected(std::move(callbacksResult.error()));
            auto callbacks = std::move(*callbacksResult);
            auto operation27 = script->add_thread_callbacks("universe", std::move(callbacks));
            if (!operation27)
                return std::unexpected(std::move(operation27.error()));
            auto characterCallbacks = lua_bindings::make_client_character_callbacks(*this);
            if (!characterCallbacks)
                return std::unexpected(std::move(characterCallbacks.error()));
            if (auto added = script->add_callbacks("client", std::move(*characterCallbacks));
                !added)
                return std::unexpected(std::move(added.error()));
            scriptContexts_.set(p.first, script);
            auto operation28 = recover_lua_script_error(script->init());
            if (!operation28)
                return std::unexpected(std::move(operation28.error()));
        }
        return {};
    }();
    if (!started) {
        auto stopped = stop_lua();
        if (!stopped)
            return std::unexpected(started.error().with_context(
                Star::format("Error rolling back universe scripts: {}", stopped.error().what())));
    }
    return started;
}

std::expected<void, StarException> UniverseClient::stop_lua() {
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
    for (auto&& p : scriptContexts_)
        remember(recover_lua_script_error(p.second->uninit()));
    scriptContexts_.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::shared_ptr<LuaRoot> UniverseClient::lua_root() {
    return luaRoot_;
}

std::span<std::shared_ptr<Player> const> UniverseClient::secondary_players() const noexcept {
    return secondaryPlayers_;
}

std::expected<std::shared_ptr<Player>, StarException>
UniverseClient::active_character_(Uuid const& uuid) const {
    if (mainPlayer_) {
        auto id = mainPlayer_->uuid();
        if (!id)
            return std::unexpected(std::move(id.error()));
        if (*id == uuid)
            return mainPlayer_;
    }
    for (auto const& player : secondaryPlayers_) {
        auto id = player->uuid();
        if (!id)
            return std::unexpected(std::move(id.error()));
        if (*id == uuid)
            return player;
    }
    return std::shared_ptr<Player>{};
}

std::expected<Json, StarException>
UniverseClient::character_state_(std::shared_ptr<Player> const& player, bool loaded,
                                 bool includeIdentity) const {
    auto id = player->uuid();
    if (!id)
        return std::unexpected(std::move(id.error()));
    return character_state_(player, *id, loaded, includeIdentity);
}

Json UniverseClient::character_state_(std::shared_ptr<Player> const& player, Uuid const& id,
                                      bool loaded, bool includeIdentity) const {
    JsonObject state{{"uuid", id.hex()},
                     {"loaded", loaded},
                     {"inWorld", loaded && player->in_world()},
                     {"controlled", loaded && player == mainPlayer_},
                     {"dead", player->is_dead()},
                     {"temporary", player->is_temporary()}};
    if (loaded && player->in_world())
        state["entityId"] = player->entity_id();
    if (includeIdentity) {
        state["name"] = player->identity().name;
        state["species"] = player->identity().species;
    }
    return state;
}

std::expected<JsonArray, StarException> UniverseClient::characters() const {
    JsonArray result;
    auto savedPlayers = playerStorage_->ordered_player_data();
    bool const connected = is_connected();
    auto const activeCount = connected ? secondaryPlayers_.size() + bool(mainPlayer_) : 0;
    result.reserve(savedPlayers.size() + activeCount);
    std::optional<Uuid> mainId;
    if (connected && !savedPlayers.empty() && mainPlayer_) {
        auto id = mainPlayer_->uuid();
        if (!id)
            return std::unexpected(std::move(id.error()));
        mainId = *id;
    }
    HashMap<Uuid, std::reference_wrapper<std::shared_ptr<Player> const>> activeById;
    auto nextSecondary = secondaryPlayers_.begin();
    for (auto const& [id, saved] : savedPlayers) {
        if (connected) {
            if (mainId == id) {
                result.emplace_back(character_state_(mainPlayer_, id, true, true));
                continue;
            }
            // Extend the main-first lookup only as far as needed by each save row.
            // A fallible UUID after a matching player must not mask that match.
            auto found = activeById.find(id);
            while (found == activeById.end() && nextSecondary != secondaryPlayers_.end()) {
                auto const& candidate = *nextSecondary++;
                auto candidateId = candidate->uuid();
                if (!candidateId)
                    return std::unexpected(std::move(candidateId.error()));
                auto entry = activeById.try_emplace(*candidateId, std::cref(candidate)).first;
                found = *candidateId == id ? entry : activeById.end();
            }
            if (found != activeById.end()) {
                result.emplace_back(character_state_(found->second.get(), id, true, true));
                continue;
            }
        }
        auto identity = saved.get("identity");
        if (!identity)
            return std::unexpected(std::move(identity.error()));
        auto name = identity->get<String>("name", "Humanoid");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto species = identity->get<String>("species", "human");
        if (!species)
            return std::unexpected(std::move(species.error()));
        result.emplace_back(JsonObject{{"uuid", id.hex()},
                                       {"name", std::move(*name)},
                                       {"species", std::move(*species)},
                                       {"loaded", false},
                                       {"inWorld", false},
                                       {"controlled", false},
                                       {"temporary", false}});
    }
    if (connected) {
        auto appendTemporary =
            [&](std::shared_ptr<Player> const& player) -> std::expected<void, StarException> {
            if (player && player->is_temporary()) {
                auto state = character_state_(player, true, true);
                if (!state)
                    return std::unexpected(std::move(state.error()));
                result.emplace_back(std::move(*state));
            }
            return {};
        };
        if (auto appended = appendTemporary(mainPlayer_); !appended)
            return std::unexpected(std::move(appended.error()));
        for (auto const& player : secondaryPlayers_) {
            if (auto appended = appendTemporary(player); !appended)
                return std::unexpected(std::move(appended.error()));
        }
    }
    return result;
}

RpcPromise<Json> UniverseClient::request_character(CharacterOperation operation, Uuid uuid,
                                                   std::stop_token lifetime) {
    return queue_character_request_(CharacterSelection{operation, std::move(uuid)},
                                    std::move(lifetime));
}

RpcPromise<Json>
UniverseClient::request_create_character(Json identity, Json properties,
                                         std::optional<StringMap<String>> scriptContexts,
                                         std::stop_token lifetime) {
    return queue_character_request_(CharacterCreation{std::move(identity), std::move(properties),
                                                      std::move(scriptContexts)},
                                    std::move(lifetime));
}

RpcPromise<Json> UniverseClient::queue_character_request_(CharacterAction action,
                                                          std::stop_token lifetime) {
    if (retiringSession_ || !is_connected() || !worldClient_ || !worldClient_->in_world())
        return RpcPromise<Json>::make_failed("Character operations require an active client world");
    if (lifetime.stop_requested())
        return RpcPromise<Json>::make_failed("Character request scope has ended");
    auto [promise, keeper] = RpcPromise<Json>::make_pair();
    characterRequests_.push_back(
        {std::move(action), std::move(lifetime), characterWorldGeneration_, std::move(keeper)});
    return promise;
}

std::expected<std::shared_ptr<Player>, StarException>
UniverseClient::add_character_(Uuid const& uuid) {
    auto active = active_character_(uuid);
    if (!active)
        return std::unexpected(std::move(active.error()));
    if (*active)
        return std::unexpected(StarException("Character is already loaded"));
    auto loaded = playerStorage_->load_player(uuid);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto player = std::move(*loaded);
    if (!player)
        return std::unexpected(StarException("Character save is unavailable"));
    if (player->is_perma_dead())
        return std::unexpected(StarException("Cannot load a permanently dead character"));
    if (auto backedUp = playerStorage_->backup_cycle(uuid); !backedUp)
        return std::unexpected(std::move(backedUp.error()));
    return join_secondary_character_(std::move(player));
}

std::expected<std::shared_ptr<Player>, StarException>
UniverseClient::create_character_(ContentSnapshot const& content, CharacterCreation creation) {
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
    auto factory = content.get<PlayerFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto created = (*factory)->create(creation.scriptContexts
                                          ? std::optional(std::cref(*creation.scriptContexts))
                                          : std::nullopt);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto player = std::move(*created);
    player->temporary_ = true;
    auto uuid = player->uuid();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto active = active_character_(*uuid);
    if (!active)
        return std::unexpected(std::move(active.error()));
    if (*active || playerStorage_->player_snapshot(*uuid))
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
    return join_secondary_character_(std::move(player));
}

std::expected<std::shared_ptr<Player>, StarException>
UniverseClient::join_secondary_character_(std::shared_ptr<Player> player) {
    player->set_client_context(clientContext_);
    player->set_statistics(statistics_);
    player->set_universe_client(std::ref(*this));
    player->set_admin(clientContext_->is_admin());
    player->set_team(clientContext_->team());
    player->set_input(std::nullopt);
    if (auto added = worldClient_->add_secondary_player(player); !added) {
        player->set_client_context({});
        player->set_statistics({});
        player->set_universe_client(std::nullopt);
        return std::unexpected(std::move(added.error()));
    }
    secondaryPlayers_.push_back(player);
    return player;
}

std::expected<void, StarException>
UniverseClient::remove_character_(std::shared_ptr<Player> const& player, bool replacing) {
    if (player == mainPlayer_ && !replacing)
        return std::unexpected(StarException("Cannot remove the controlled character"));
    // Replace already saved the outgoing player after the UI settled its inventory.
    if (!replacing) {
        if (auto saved = playerStorage_->save_player(*player); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    player->clear_local_controls();
    if (player->in_world()) {
        if (auto removed = worldClient_->remove_entity(player->entity_id(), false); !removed)
            return std::unexpected(std::move(removed.error()));
    }
    // Teardown scripts may change storage. Keep ownership until that final state is durable.
    if (auto saved = playerStorage_->save_player(*player); !saved)
        return std::unexpected(std::move(saved.error()));
    player->set_input(std::nullopt);
    player->set_client_context({});
    player->set_statistics({});
    player->set_universe_client(std::nullopt);
    if (auto entry = std::ranges::find(secondaryPlayers_, player); entry != secondaryPlayers_.end())
        secondaryPlayers_.erase(entry);
    return {};
}

std::expected<void, StarException>
UniverseClient::control_character_(std::shared_ptr<Player> const& player, bool replace) {
    if (player == mainPlayer_)
        return {};
    if (player->is_dead() || !player->in_world())
        return std::unexpected(
            StarException("Character must be alive and in the current world to take control"));
    auto previous = mainPlayer_;
    auto const previousEntity = previous->entity_id();
    if (std::ranges::find(secondaryPlayers_, player) == secondaryPlayers_.end())
        return std::unexpected(StarException("Character is not loaded"));
    if (auto saved = playerStorage_->save_player(*previous); !saved)
        return std::unexpected(std::move(saved.error()));
    if (auto saved = playerStorage_->save_player(*player); !saved)
        return std::unexpected(std::move(saved.error()));
    if (playerReloadPreCallback_) {
        if (auto prepared = playerReloadPreCallback_(true); !prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    auto restorePrevious = [&](StarException error) -> std::expected<void, StarException> {
        // Recovery cannot depend on the storage write which may just have failed.
        previous->set_client_context(clientContext_);
        previous->set_statistics(statistics_);
        previous->set_universe_client(std::ref(*this));
        if (auto slot = std::ranges::find(secondaryPlayers_, previous);
            slot != secondaryPlayers_.end())
            *slot = player;
        else if (std::ranges::find(secondaryPlayers_, player) == secondaryPlayers_.end())
            secondaryPlayers_.push_back(player);
        mainPlayer_ = previous;
        worldClient_->set_main_player(previous);
        teamClient_->set_main_player(previous);
        if (replace && !previous->in_world()) {
            if (auto restored = worldClient_->add_entity(previous, previousEntity); !restored)
                error = error.with_context(Star::format("Error restoring replaced character: {}",
                                                        restored.error().what()));
            worldClient_->set_main_player(previous);
        }
        if (auto mapped = systemWorldClient_->set_universe_map(previous->universe_map()); !mapped)
            error = error.with_context(
                Star::format("Error restoring character map: {}", mapped.error().what()));
        if (playerReloadCallback_) {
            if (auto restored = playerReloadCallback_(true); !restored)
                error = error.with_context(Star::format("Error restoring character interface: {}",
                                                        restored.error().what()));
        }
        return std::unexpected(std::move(error));
    };
    // The UI settles cursor/sell items before either inventory can change owners.
    if (auto saved = playerStorage_->save_player(*previous); !saved)
        return restorePrevious(std::move(saved.error()));
    if (auto mapped = systemWorldClient_->set_universe_map(player->universe_map()); !mapped)
        return restorePrevious(std::move(mapped.error()));
    if (auto cleared = previous->set_busy_states(false, false); !cleared)
        return restorePrevious(std::move(cleared.error()));
    if (replace) {
        // Persist teardown changes before publishing a different controlled player.
        if (auto removed = remove_character_(previous, true); !removed)
            return restorePrevious(std::move(removed.error()));
        secondaryPlayers_.erase(std::ranges::find(secondaryPlayers_, player));
    } else {
        *std::ranges::find(secondaryPlayers_, player) = previous;
    }
    previous->clear_local_controls();
    previous->set_input(std::nullopt);
    player->clear_local_controls();
    mainPlayer_ = player;
    worldClient_->set_main_player(player);
    teamClient_->set_main_player(player);
    if (playerReloadCallback_) {
        if (auto rebound = playerReloadCallback_(true); !rebound)
            return restorePrevious(std::move(rebound.error()));
    }
    return {};
}

std::expected<Json, StarException>
UniverseClient::execute_character_request_(ContentSnapshot const& content, CharacterAction action) {
    if (!is_connected() || !worldClient_ || !worldClient_->in_world() || !mainPlayer_)
        return std::unexpected(StarException("Client world is unavailable"));
    if (changingCharacter_ || respawning_ || respawnWarped_ || warping_ || warpRequestPending_ ||
        !std::holds_alternative<std::monostate>(pendingWarp_) || mainPlayer_->is_dead() ||
        mainPlayer_->is_teleporting())
        return std::unexpected(StarException(
            "Cannot change characters during respawn, teleport or another character change"));
    changingCharacter_ = true;
    auto completed = make_scope_exit([&] { changingCharacter_ = false; });
    if (auto creation = std::get_if<CharacterCreation>(&action)) {
        auto created = create_character_(content, std::move(*creation));
        if (!created)
            return std::unexpected(std::move(created.error()));
        return character_state_(*created, true, false);
    }
    auto const& [operation, uuid] = std::get<CharacterSelection>(action);
    auto active = active_character_(uuid);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto player = std::move(*active);
    switch (operation) {
        case CharacterOperation::Add:
            {
                auto added = add_character_(uuid);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                return character_state_(*added, true, false);
            }
        case CharacterOperation::Control:
            if (!player)
                return std::unexpected(StarException("Character is not loaded"));
            if (auto controlled = control_character_(player, false); !controlled)
                return std::unexpected(std::move(controlled.error()));
            return character_state_(player, true, false);
        case CharacterOperation::Remove:
            if (!player)
                return std::unexpected(StarException("Character is not loaded"));
            if (auto removed = remove_character_(player, false); !removed)
                return std::unexpected(std::move(removed.error()));
            return character_state_(player, false, false);
        case CharacterOperation::Replace:
            {
                if (player == mainPlayer_)
                    return character_state_(player, true, false);
                if (player)
                    return std::unexpected(
                        StarException("Character is already loaded; use controlCharacter"));
                auto added = add_character_(uuid);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                player = std::move(*added);
                if (auto controlled = control_character_(player, true); !controlled) {
                    auto error = std::move(controlled.error());
                    if (player != mainPlayer_) {
                        if (auto removed = remove_character_(player, false); !removed)
                            error = error.with_context(
                                Star::format("Error removing replacement character: {}",
                                             removed.error().what()));
                    }
                    return std::unexpected(std::move(error));
                }
                return character_state_(player, true, false);
            }
    }
    return std::unexpected(StarException("Unknown character operation"));
}

std::expected<void, StarException>
UniverseClient::process_character_requests_(ContentSnapshot const& content) {
    for (auto const& player : secondaryPlayers_) {
        if (player->in_world()) {
            if (auto processed = player->process_secondary_interactions(); !processed)
                return std::unexpected(std::move(processed.error()));
        }
    }
    // Requests queued by init/uninit hooks belong to the next safe boundary.
    auto requests = std::exchange(characterRequests_, {});
    for (std::size_t i = 0; i != requests.size(); ++i) {
        auto& request = requests[i];
        auto selection = std::get_if<CharacterSelection>(&request.action);
        bool const handoff = selection && selection->operation != CharacterOperation::Add;
        if (request.lifetime.stop_requested()) {
            if (handoff && worldClient_)
                worldClient_->cancel_main_player_handoff();
            auto cancelled = request.keeper.cancel("Character request scope has ended");
            if (!cancelled)
                return std::unexpected(std::move(cancelled.error()));
            continue;
        }
        if (request.worldGeneration != characterWorldGeneration_) {
            if (handoff && worldClient_)
                worldClient_->cancel_main_player_handoff();
            if (auto failed = request.keeper.fail("Character request belongs to a retired world");
                !failed)
                return std::unexpected(std::move(failed.error()));
            continue;
        }
        if (handoff && worldClient_ && worldClient_->in_world() && !warpRequestPending_ &&
            !warping_ && std::holds_alternative<std::monostate>(pendingWarp_) &&
            !worldClient_->prepare_main_player_handoff()) {
            // Anonymous legacy replies must finish under their original recipient.
            requests.erase(requests.begin(), requests.begin() + i);
            requests.append_range(std::move(characterRequests_));
            characterRequests_ = std::move(requests);
            return {};
        }
        auto result = execute_character_request_(content, std::move(request.action));
        if (handoff && worldClient_)
            worldClient_->cancel_main_player_handoff();
        auto replied = result
                           ? request.keeper.fulfill(std::move(*result))
                           : request.keeper.fail(String(std::string_view(result.error().what())));
        if (!replied)
            return std::unexpected(std::move(replied.error()));
    }
    return {};
}

std::expected<void, StarException> UniverseClient::save_characters_() {
    if (mainPlayer_) {
        if (auto saved = playerStorage_->save_player(*mainPlayer_); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    for (auto const& player : secondaryPlayers_) {
        if (auto saved = playerStorage_->save_player(*player); !saved)
            return std::unexpected(std::move(saved.error()));
    }
    while (!unsavedCharacters_.empty()) {
        if (auto saved = playerStorage_->save_player(*unsavedCharacters_.back()); !saved)
            return std::unexpected(std::move(saved.error()));
        unsavedCharacters_.pop_back();
    }
    return {};
}

std::expected<bool, StarException> UniverseClient::reload_player(Json const& data, Uuid const& uuid,
                                                                 bool resetInterfaces,
                                                                 bool showIndicator) {
    if (changingCharacter_)
        return std::unexpected(StarException("Another character change is in progress"));
    if (warpRequestPending_ || warping_ || !std::holds_alternative<std::monostate>(pendingWarp_))
        return std::unexpected(StarException("Cannot reload a character during teleport"));
    auto player = main_player();
    if (!player)
        return std::unexpected(StarException("No controlled character"));
    if (player->is_temporary())
        return std::unexpected(StarException("Cannot reload a temporary character in place; change "
                                             "the controlled character instead"));
    auto active = active_character_(uuid);
    if (!active)
        return std::unexpected(std::move(active.error()));
    if (*active && *active != player)
        return std::unexpected(
            StarException("Cannot replace the controlled character with a loaded secondary"));
    auto savedUuid = data.get<String>("uuid").and_then(
        [](String const& value) { return Uuid::from_hex(value.utf8()); });
    if (!savedUuid)
        return std::unexpected(std::move(savedUuid.error()));
    if (*savedUuid != uuid)
        return std::unexpected(StarException("Character data does not match the requested UUID"));
    changingCharacter_ = true;
    auto changing = make_scope_exit([&] { changingCharacter_ = false; });
    bool playerInWorld = player->in_world();
    auto world = optional_ref(worldClient_);
    if (playerInWorld) {
        auto playerWorldResult = player->world();
        if (!playerWorldResult)
            return std::unexpected(std::move(playerWorldResult.error()));
        auto& playerWorld = playerWorldResult->get();
        world = as_ref<WorldClient>(playerWorld);
    }
    if (!world)
        return std::unexpected(StarException("Cannot reload player without a client world"));
    if (world->get().in_world() && world->get().main_player_handoff_pending())
        return std::unexpected(StarException(
            "World item transactions are pending; retry the character change after they finish"));
    auto binding = root_.content().pin();
    if (playerReloadPreCallback_) {
        if (auto prepared = playerReloadPreCallback_(resetInterfaces); !prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    EntityId const entityId = playerInWorld ? player->entity_id() : NULL_ENTITY_ID;
    std::shared_ptr<Projectile> indicator;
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
    bool reinsertPlayer = false;
    bool loadAttempted = false;
    auto loaded = [&]() -> std::expected<void, StarException> {
        if (playerInWorld && showIndicator) {
            auto database = binding.snapshot().get<ProjectileDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto config = (*database)->projectile_config("opensb:playerloading");
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto created = (*database)->create_projectile("stationpartsound", *config);
            if (!created)
                return std::unexpected(std::move(created.error()));
            indicator = std::move(*created);
            indicator->set_initial_position(player->position());
            indicator->set_initial_direction({1.0f, 0.0f});
            if (auto added = world->get().add_entity(indicator); !added)
                return std::unexpected(std::move(added.error()));
        }
        auto originalDataResult = playerStorage_->save_player(*player);
        if (!originalDataResult)
            return std::unexpected(std::move(originalDataResult.error()));
        auto originalData = std::move(*originalDataResult);
        if (playerInWorld) {
            reinsertPlayer = true;
            if (auto removed = world->get().remove_entity(player->entity_id(), false); !removed)
                return std::unexpected(std::move(removed.error()));
            auto teardownData = playerStorage_->save_player(*player);
            if (!teardownData)
                return std::unexpected(std::move(teardownData.error()));
            originalData = std::move(*teardownData);
        }
        auto movement = originalData.get("movementController");
        if (!movement)
            return std::unexpected(std::move(movement.error()));
        auto newData = data.set("movementController", std::move(*movement));
        if (!newData)
            return std::unexpected(std::move(newData.error()));
        if (!playerInWorld) {
            respawning_ = false;
            respawnTimer_.reset();
            reinsertPlayer = true;
        }
        // Only disk_load can partially replace the player and its map. Failed
        // input preparation leaves the current data intact, even after teardown.
        loadAttempted = true;
        auto changed = player->disk_load(*newData);
        if (!changed) {
            auto restored = player->disk_load(originalData);
            if (!restored)
                return std::unexpected(changed.error().with_context(
                    Star::format("Error restoring original player data: {}",
                                 restored.error().what())));
        }
        return changed;
    }();
    remember(std::move(loaded));
    if (reinsertPlayer && world->get().in_world() && !player->in_world())
        remember(world->get().add_entity(player, entityId));
    if (indicator && indicator->in_world())
        remember(world->get().remove_entity(indicator->entity_id(), false));
    if (loadAttempted)
        remember(systemWorldClient_->synchronize_map());
    if (playerReloadCallback_)
        remember(playerReloadCallback_(resetInterfaces));
    if (error)
        return std::unexpected(std::move(*error));
    return true;
}

std::expected<bool, StarException> UniverseClient::switch_player(Uuid const& uuid) {
    if (!mainPlayer_)
        return std::unexpected(StarException("No controlled character"));
    auto currentResult = mainPlayer_->uuid();
    if (!currentResult)
        return std::unexpected(std::move(currentResult.error()));
    auto current = std::move(*currentResult);
    if (uuid == current)
        return false;
    if (auto data = playerStorage_->maybe_get_player_data(uuid)) {
        auto binding = root_.content().pin();
        auto reloadedResult = [&]() -> std::expected<bool, StarException> {
            if (!mainPlayer_->is_temporary())
                return reload_player(*data, uuid, true, true);
            if (worldClient_ && worldClient_->in_world() &&
                worldClient_->main_player_handoff_pending())
                return std::unexpected(StarException("World item transactions are pending; retry "
                                                     "the character change after they finish"));
            auto active = active_character_(uuid);
            if (!active)
                return std::unexpected(std::move(active.error()));
            // An in-place disk load would give a temporary instance a saved identity.
            // Use the regular handoff to a distinct saved Player instead.
            auto operation = *active ? CharacterOperation::Control : CharacterOperation::Replace;
            return execute_character_request_(binding.snapshot(),
                                              CharacterSelection{operation, uuid})
                .transform([](Json const&) { return true; });
        }();
        if (!reloadedResult)
            return std::unexpected(std::move(reloadedResult.error()));
        auto reloaded = std::move(*reloadedResult);
        if (reloaded) {
            auto assetsResult = binding.snapshot().get<Assets>();
            if (!assetsResult)
                return std::unexpected(std::move(assetsResult.error()));
            auto assets = std::move(*assetsResult);
            auto configResult = assets->json("/player.config");
            if (!configResult)
                return std::unexpected(std::move(configResult.error()));
            auto config = std::move(*configResult);
            auto danceResult = config.opt<String>("swapDance");
            if (!danceResult)
                return std::unexpected(std::move(danceResult.error()));
            auto dance = std::move(*danceResult);
            if (dance) {
                auto operation29 = mainPlayer_->humanoid()->set_dance(*dance);
                if (!operation29)
                    return std::unexpected(std::move(operation29.error()));
            }
            return true;
        }
    }
    return false;
}

std::expected<bool, StarException> UniverseClient::switch_player(std::size_t index) {
    if (auto uuid = playerStorage_->player_uuid_at(index))
        return switch_player(*uuid);
    return false;
}

std::expected<bool, StarException> UniverseClient::switch_player(String const& name) {
    if (!mainPlayer_)
        return std::unexpected(StarException("No controlled character"));
    auto currentResult = mainPlayer_->uuid();
    if (!currentResult)
        return std::unexpected(std::move(currentResult.error()));
    auto current = std::move(*currentResult);
    auto uuidResult = playerStorage_->player_uuid_by_name(name, current);
    if (!uuidResult)
        return std::unexpected(std::move(uuidResult.error()));
    auto uuid = std::move(*uuidResult);
    if (uuid)
        return switch_player(*uuid);
    if (name.utf8_size() == UUID_SIZE * 2) {
        auto parsedResult = Uuid::from_hex((name).utf8());
        if (!parsedResult)
            return std::unexpected(std::move(parsedResult.error()));
        auto parsed = std::move(*parsedResult);
        return switch_player(parsed);
    }
    return false;
}

UniverseClient::ReloadPlayerCallback& UniverseClient::player_reload_pre_callback() {
    return playerReloadPreCallback_;
}

UniverseClient::ReloadPlayerCallback& UniverseClient::player_reload_callback() {
    return playerReloadCallback_;
}

std::shared_ptr<Clock const> UniverseClient::universe_clock() const {
    return universeClock_;
}

std::shared_ptr<JsonRpcInterface> UniverseClient::rpc_interface() const {
    return clientContext_->rpc_interface();
}

std::shared_ptr<ClientContext> UniverseClient::client_context() const {
    return clientContext_;
}

std::shared_ptr<TeamClient> UniverseClient::team_client() const {
    return teamClient_;
}

std::shared_ptr<QuestManager> UniverseClient::quest_manager() const {
    return mainPlayer_->quest_manager();
}

std::shared_ptr<PlayerStorage> UniverseClient::player_storage() const {
    return playerStorage_;
}

std::shared_ptr<Statistics> UniverseClient::statistics() const {
    return statistics_;
}

std::shared_ptr<UniverseClient::ScriptComponent>
UniverseClient::script_context(String const& contextName) {
    if (auto context = scriptContexts_.find_ref(contextName))
        return context->get();
    else
        return nullptr;
}

std::expected<void, StarException> UniverseClient::create_custom_world(String const& name,
                                                                       Json templateData) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto directoryResult = File::is_directory(customWorldStorageDirectory_);
    if (!directoryResult)
        return std::unexpected(std::move(directoryResult.error()));
    auto directory = std::move(*directoryResult);
    if (!directory) {
        auto operation30 =
            root_.logger().info("UniverseClient: Creating universe client storage directory");
        if (!operation30)
            return std::unexpected(std::move(operation30.error()));
        auto operation31 = File::create_directory(customWorldStorageDirectory_);
        if (!operation31)
            return std::unexpected(std::move(operation31.error()));
    }
    String filename =
        File::relative_to(customWorldStorageDirectory_, Star::format("{}.world", name));
    auto existsResult = File::exists(filename);
    if (!existsResult)
        return std::unexpected(std::move(existsResult.error()));
    auto exists = std::move(*existsResult);
    if (!exists) {
        if (!connection_)
            return std::unexpected(StarException("Universe client is not connected"));
        return connection_->push_single(
            std::make_shared<ClientCustomWorldCreate>(name, std::move(templateData)));
    }
    return {};
}

std::expected<ClientSubWorldId, StarException> UniverseClient::create_sub_world() {
    if (retiringSession_ || !is_connected())
        return std::unexpected(StarException("Subworld session is not active"));
    if (clientContext_->net_compatibility_rules().version() < 16)
        return std::unexpected(StarException("Server does not support client subworlds"));
    return subWorldSlots_.emplace();
}

std::expected<void, StarException> UniverseClient::set_sub_world_world(ClientSubWorldId subWorldId,
                                                                       WorldId worldId) {
    if (retiringSession_ || !is_connected())
        return std::unexpected(StarException("Subworld session is not active"));
    auto slot = subWorldSlots_.get(subWorldId);
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    if (std::holds_alternative<std::monostate>(worldId))
        return retire_sub_world_(subWorldId);
    if (slot->get().phase != SubWorldPhase::Reserved)
        return std::unexpected(StarException("Subworld slot has not been released"));

    auto name = Star::print_world_id(worldId);
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (subWorlds_.contains_right(worldId))
        return std::unexpected(StarException("A subworld is already assigned to this world"));
    if (auto logged = root_.logger().info("UniverseClient: Requesting subworld {} on world {}",
                                          subWorldId, *name);
        !logged)
        return std::unexpected(std::move(logged.error()));

    auto thread = WorldClientThread::create(root_, subWorldId, *this, pause_);
    if (!thread)
        return std::unexpected(std::move(thread.error()));
    if (auto added = subWorlds_.add(subWorldId, worldId); !added)
        return std::unexpected(std::move(added.error()));
    if (auto sent = connection_->push_single(
            std::make_shared<ClientSubWorldRequest>(subWorldId, std::move(worldId)));
        !sent) {
        subWorlds_.erase_left(subWorldId);
        return std::unexpected(std::move(sent.error()));
    }
    slot->get() = {SubWorldPhase::Pending, std::move(*thread)};
    return {};
}

bool UniverseClient::sub_world_exists_on_world(WorldId worldId) const {
    return !retiringSession_ && subWorlds_.contains_right(worldId);
}

std::expected<ClientSubWorldId, StarException>
UniverseClient::get_sub_world_on_world(WorldId worldId) {
    if (retiringSession_ || !is_connected())
        return std::unexpected(StarException("Subworld session is not active"));
    if (subWorlds_.contains_right(worldId))
        return subWorlds_.get_left(worldId).transform([](auto id) { return id.get(); });

    ClientSubWorldId id = MAIN_CLIENT_WORLD_ID;
    for (auto const& [candidate, slot] : subWorldSlots_) {
        if (slot.phase == SubWorldPhase::Reserved) {
            id = candidate;
            break;
        }
    }
    if (id == MAIN_CLIENT_WORLD_ID) {
        auto created = create_sub_world();
        if (!created)
            return std::unexpected(std::move(created.error()));
        id = *created;
    }
    if (!std::holds_alternative<std::monostate>(worldId)) {
        if (auto assigned = set_sub_world_world(id, std::move(worldId)); !assigned)
            return std::unexpected(std::move(assigned.error()));
    }
    return id;
}

std::expected<void, StarException> UniverseClient::destroy_sub_world_on_world(WorldId worldId) {
    if (!subWorlds_.contains_right(worldId))
        return {};
    auto idResult = subWorlds_.get_left(worldId);
    if (!idResult)
        return std::unexpected(std::move(idResult.error()));
    auto id = std::move(*idResult);
    return set_sub_world_world(id.get(), WorldId());
}

std::expected<RpcPromise<Json>, StarException>
UniverseClient::send_sub_world_on_world_message(WorldId const& worldId, String const& message,
                                                JsonArray const& args) {
    if (retiringSession_ || !is_connected())
        return RpcPromise<Json>::make_failed("Subworld session is not active");
    if (clientContext_->net_compatibility_rules().version() < 16)
        return RpcPromise<Json>::make_failed("Server too old");
    if (std::holds_alternative<std::monostate>(worldId))
        return RpcPromise<Json>::make_failed("Subworld message needs a world");
    auto id = get_sub_world_on_world(worldId);
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto slot = subWorldSlots_.get(*id);
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    auto [promise, keeper] = RpcPromise<Json>::make_pair();
    if (auto passed = slot->get().thread->pass_message({message, args, std::move(keeper)}); !passed)
        return std::unexpected(std::move(passed.error()));
    return promise;
}

void UniverseClient::stop_sub_world_admission_() {
    for (auto const& [id, slot] : subWorldSlots_)
        if (slot.thread)
            slot.thread->request_stop();
}

std::expected<void, StarException> UniverseClient::retire_sub_world_(ClientSubWorldId id,
                                                                     bool serverFinished) {
    auto entry = subWorldSlots_.find_ref(id);
    if (!entry || !entry->get().thread)
        return {};
    auto& slot = entry->get();
    auto phase = std::exchange(slot.phase, SubWorldPhase::Closing);
    auto thread = std::move(slot.thread);
    subWorlds_.erase_left(id);
    thread->request_stop();

    auto nextPhase = SubWorldPhase::Reserved;
    std::expected<void, StarException> sent;
    if (!serverFinished) {
        if (clientContext_->net_compatibility_rules().supports_sub_world_retirement())
            nextPhase = SubWorldPhase::AwaitingRetirementAck;
        else if (phase == SubWorldPhase::Pending)
            nextPhase = SubWorldPhase::LegacyAwaitingStart;
        else
            nextPhase = SubWorldPhase::LegacyAwaitingStop;
        if (nextPhase != SubWorldPhase::LegacyAwaitingStart)
            sent = connection_->push_single(std::make_shared<ClientSubWorldRequest>(id, WorldId{}));
    }
    auto closed = thread->close();
    thread.reset();
    // A script can reenter while the old world closes, but the slot is neither
    // active nor reusable until this teardown and the server fence are complete.
    if (auto current = subWorldSlots_.find_ref(id);
        current && current->get().phase == SubWorldPhase::Closing)
        current->get().phase = nextPhase;
    if (!closed && !sent)
        return std::unexpected(closed.error().with_related(sent.error(), "Subworld detach failed"));
    if (!closed)
        return closed;
    return sent;
}

std::expected<void, StarException> UniverseClient::handle_sub_world_reject_(ClientSubWorldId id) {
    if (retiringSession_)
        return {};
    auto slot = subWorldSlots_.find_ref(id);
    if (!slot)
        return {};
    if (slot->get().phase == SubWorldPhase::LegacyAwaitingStart) {
        slot->get().phase = SubWorldPhase::Reserved;
        return {};
    }
    if (slot->get().phase != SubWorldPhase::Pending)
        return {};
    if (auto retired = retire_sub_world_(id, true); !retired)
        return retired;
    if (auto logged = root_.logger().warn("UniverseClient: Subworld {} rejected by server", id);
        !logged)
        return logged;
    for (auto const& [name, context] : scriptContexts_)
        if (auto invoked = recover_lua_script_error(context->invoke("subWorldRejected", id));
            !invoked)
            return std::unexpected(std::move(invoked.error()));
    return {};
}

std::expected<void, StarException>
UniverseClient::route_sub_world_packets_(ClientSubWorldId id,
                                         std::span<std::shared_ptr<Packet> const> packets) {
    if (retiringSession_ || packets.empty())
        return {};
    auto entry = subWorldSlots_.find_ref(id);
    if (!entry)
        return {};
    auto& slot = entry->get();
    if (slot.phase == SubWorldPhase::Reserved || slot.phase == SubWorldPhase::Closing ||
        slot.phase == SubWorldPhase::AwaitingRetirementAck)
        return {};

    auto stopped = std::ranges::any_of(packets, [](auto const& packet) {
        return packet->type() == PacketType::WorldStop;
    });
    if (stopped) {
        if (!slot.thread) {
            slot.phase = SubWorldPhase::Reserved;
            return {};
        }
        auto needsAck = clientContext_->net_compatibility_rules().supports_sub_world_retirement();
        return retire_sub_world_(id, !needsAck);
    }
    if (slot.phase == SubWorldPhase::LegacyAwaitingStop)
        return {};
    if (slot.phase == SubWorldPhase::Started) {
        slot.thread->push_incoming_packets(packets);
        return {};
    }
    auto start = std::ranges::find_if(packets, [](auto const& packet) {
        return packet->type() == PacketType::WorldStart;
    });
    if (start == packets.end())
        return {};
    if (slot.phase == SubWorldPhase::LegacyAwaitingStart) {
        // Old peers cannot fence cancellation of a pending add. Never send a
        // detach until its terminal reject or its WorldStart has been received.
        auto sent =
            connection_->push_single(std::make_shared<ClientSubWorldRequest>(id, WorldId{}));
        if (sent)
            slot.phase = SubWorldPhase::LegacyAwaitingStop;
        return sent;
    }
    slot.thread->push_incoming_packets(packets.subspan(start - packets.begin()));
    if (auto started = slot.thread->start(); !started)
        return started;
    slot.phase = SubWorldPhase::Started;
    return {};
}

// though it resolves instantly, still use a promise for consistency
std::expected<RpcPromise<Json>, StarException>
UniverseClient::send_main_world_message(String const& message, JsonArray const& args) {
    if (!is_connected())
        return RpcPromise<Json>::make_failed("Not connected");
    return to_message_promise(worldClient_->receive_message(SERVER_CONNECTION_ID, message, args),
                              "Message not handled by world");
}

bool UniverseClient::paused() const {
    return *pause_;
}

void UniverseClient::set_pause_(bool pause) {
    *pause_ = pause;

    if (pause)
        universeClock_->stop();
    else
        universeClock_->start();
}

std::expected<void, StarException>
UniverseClient::handle_packets_(ContentSnapshot const& content,
                                List<std::shared_ptr<Packet>> const& packets) {
    for (auto const& packet : packets) {
        if (auto group = as_ref<ClientSubWorldPackets>(*packet);
            group && group->get().packets.size() == 1 && clientContext_ &&
            clientContext_->net_compatibility_rules().supports_sub_world_retirement()) {
            if (auto stop = as_ref<WorldStopPacket>(*group->get().packets.front());
                stop && stop->get().reason.utf8() == SUB_WORLD_RETIREMENT_ACK) {
                if (auto slot = subWorldSlots_.find_ref(group->get().subWorldId);
                    slot && slot->get().phase == SubWorldPhase::AwaitingRetirementAck)
                    slot->get().phase = SubWorldPhase::Reserved;
                continue;
            }
        }
        auto typeName = packet_type_name(packet->type());
        if (!typeName)
            return std::unexpected(std::move(typeName.error()));
        auto handled = [&]() -> std::expected<bool, StarException> {
            std::optional<Json> packetJson;
            auto functionName = Star::format("on{}Packet", *typeName);
            for (auto&& context : scriptContexts_) {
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
                if (auto decoded = clientContext_->read_update(update->updateData.span()); !decoded)
                    return std::unexpected(std::move(decoded.error()));
                if (auto saved = persist_context_updates_(*clientContext_); !saved)
                    return std::unexpected(std::move(saved.error()));
                for (auto const& player : secondaryPlayers_) {
                    player->set_admin(clientContext_->is_admin());
                    player->set_team(clientContext_->team());
                    auto id = player->uuid();
                    if (!id)
                        return std::unexpected(std::move(id.error()));
                    if (*id == clientContext_->player_uuid())
                        player->set_ship_upgrades(clientContext_->ship_upgrades());
                }
                auto originalResult = player_is_original();
                if (!originalResult)
                    return std::unexpected(std::move(originalResult.error()));
                auto original = std::move(*originalResult);
                if (original) {
                    mainPlayer_->set_ship_upgrades(clientContext_->ship_upgrades());
                    if (player_on_own_ship() && mainPlayer_->in_world()) {
                        auto worldResult = mainPlayer_->world();
                        if (!worldResult)
                            return std::unexpected(std::move(worldResult.error()));
                        auto& world = worldResult->get();
                        auto speciesJsonResult = world.get_property("ship.species");
                        if (!speciesJsonResult)
                            return std::unexpected(std::move(speciesJsonResult.error()));
                        auto speciesJson = std::move(*speciesJsonResult);
                        if (speciesJson.is_type(Json::Type::String)) {
                            auto speciesResult = speciesJson.as<String>();
                            if (!speciesResult)
                                return std::unexpected(std::move(speciesResult.error()));
                            auto species = std::move(*speciesResult);
                            mainPlayer_->set_ship_species(std::move(species));
                        }
                    }
                }
                mainPlayer_->set_admin(clientContext_->is_admin());
                mainPlayer_->set_team(clientContext_->team());
            } else if (auto chat = as<ChatReceivePacket>(packet)) {
                pendingMessages_.push_back(std::move(chat->receivedMessage));
            } else if (auto time = as<UniverseTimeUpdatePacket>(packet)) {
                universeClock_->set_time(time->universeTime);
            } else if (auto disconnect = as<ServerDisconnectPacket>(packet)) {
                auto operation76 = reset_(content);
                if (!operation76)
                    return std::unexpected(std::move(operation76.error()));
                disconnectReason_ = disconnect->reason;
                return true;
            } else if (auto celestial = as<CelestialResponsePacket>(packet)) {
                auto operation77 =
                    celestialDatabase_->push_responses(std::move(celestial->responses));
                if (!operation77)
                    return std::unexpected(std::move(operation77.error()));
            } else if (auto warp = as<PlayerWarpResultPacket>(packet)) {
                if (mainPlayer_->is_deploying() && warping_ &&
                    std::holds_alternative<WarpToPlayer>(*warping_)) {
                    Uuid target = std::get<WarpToPlayer>(*warping_);
                    for (auto const& member : teamClient_->members()) {
                        if (member.uuid == target) {
                            if (member.warpMode != WarpMode::DeployOnly &&
                                member.warpMode != WarpMode::BeamOrDeploy)
                                mainPlayer_->deploy_abort();
                            break;
                        }
                    }
                }
                warping_.reset();
                warpResultReceived_ = warp->success;
                warpRequestPending_ =
                    warp->success && (!worldClient_->in_world() ||
                                      characterWorldGeneration_ == warpRequestWorldGeneration_);
                if (!warp->success) {
                    auto operation78 = mainPlayer_->teleport_abort();
                    if (!operation78)
                        return std::unexpected(std::move(operation78.error()));
                    if (warp->warpActionInvalid) {
                        auto invalidated =
                            mainPlayer_->universe_map()->invalidate_warp_action(warp->warpAction);
                        if (!invalidated)
                            return std::unexpected(std::move(invalidated.error()));
                    }
                }
            } else if (auto planet = as<PlanetTypeUpdatePacket>(packet)) {
                celestialDatabase_->invalidate_cache_for(planet->coordinate);
            } else if (auto pause = as<PausePacket>(packet)) {
                set_pause_(pause->pause);
                root_.timing().set_time_scale(std::clamp(pause->timescale, 0.0f, 1024.f));
            } else if (auto info = as<ServerInfoPacket>(packet)) {
                clientContext_->set_player_count({info->players, info->maxPlayers});
            } else if (auto request = as<ClientCustomWorldRequest>(packet)) {
                auto operation80 =
                    root_.logger()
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
                        root_.logger()
                            .error("Rejecting custom world name {}, path attempts to go up.",
                                   request->name);
                    if (!operation81)
                        return std::unexpected(std::move(operation81.error()));
                    auto operation82 = connection_->push_single(
                        std::make_shared<ClientCustomWorldResponse>(request->name, WorldChunks()));
                    if (!operation82)
                        return std::unexpected(std::move(operation82.error()));
                } else {
                    std::unique_lock locker(mutex_, std::defer_lock);
                    lock_with_diagnostics(locker);
                    String filename = File::relative_to(customWorldStorageDirectory_,
                                                        Star::format("{}.world", request->name));
                    auto existsResult = File::exists(filename);
                    if (!existsResult)
                        return std::unexpected(std::move(existsResult.error()));
                    auto exists = std::move(*existsResult);
                    if (exists) {
                        auto chunks =
                            WorldStorage::get_world_chunks_from_file(root_.logger(), filename);
                        if (chunks) {
                            auto operation83 = connection_->push_single(
                                std::make_shared<ClientCustomWorldResponse>(request->name,
                                                                            std::move(*chunks)));
                            if (!operation83)
                                return std::unexpected(std::move(operation83.error()));
                        } else {
                            auto operation84 =
                                root_.logger().error_exception(Star::format("Failed to load "
                                                                            "custom world file {}",
                                                                            filename),
                                                               ExceptionDiagnostic(chunks.error()));
                            if (!operation84)
                                return std::unexpected(std::move(operation84.error()));
                            auto operation85 = connection_->push_single(
                                std::make_shared<ClientCustomWorldResponse>(request->name,
                                                                            WorldChunks()));
                            if (!operation85)
                                return std::unexpected(std::move(operation85.error()));
                        }
                    } else {
                        auto operation86 =
                            root_.logger().error("Custom world file {} does not exist", filename);
                        if (!operation86)
                            return std::unexpected(std::move(operation86.error()));
                        auto operation87 = connection_->push_single(
                            std::make_shared<ClientCustomWorldResponse>(request->name,
                                                                        WorldChunks()));
                        if (!operation87)
                            return std::unexpected(std::move(operation87.error()));
                    }
                }
            } else if (auto loaded = as<NotifyWorldLoad>(packet)) {
                auto worldResult = Star::print_world_id(loaded->worldId);
                if (!worldResult)
                    return std::unexpected(std::move(worldResult.error()));
                auto world = std::move(*worldResult);
                if (std::holds_alternative<ClientCustomWorldId>(loaded->worldId)) {
                    auto const& custom = std::get<ClientCustomWorldId>(loaded->worldId);
                    if (custom.uuid == clientContext_->player_uuid()) {
                        for (auto&& p : scriptContexts_) {
                            auto operation88 = recover_lua_script_error(
                                p.second->invoke("clientCustomWorldLoaded", custom.name, world));
                            if (!operation88)
                                return std::unexpected(std::move(operation88.error()));
                        }
                    }
                } else if (std::holds_alternative<ClientShipWorldId>(loaded->worldId)) {
                    if (std::get<ClientShipWorldId>(loaded->worldId) ==
                        clientContext_->player_uuid()) {
                        for (auto&& p : scriptContexts_) {
                            auto operation89 = recover_lua_script_error(
                                p.second->invoke("shipWorldLoaded", world));
                            if (!operation89)
                                return std::unexpected(std::move(operation89.error()));
                        }
                    }
                }
                for (auto&& p : scriptContexts_) {
                    auto operation90 =
                        recover_lua_script_error(p.second->invoke("serverWorldLoaded", world));
                    if (!operation90)
                        return std::unexpected(std::move(operation90.error()));
                }
            } else if (auto rejected = as<ClientSubWorldReject>(packet)) {
                if (auto handled = handle_sub_world_reject_(rejected->subWorldId); !handled)
                    return std::unexpected(std::move(handled.error()));
            } else if (auto subworld = as_ref<ClientSubWorldPackets>(*packet)) {
                auto const& group = subworld->get();
                if (auto routed = route_sub_world_packets_(group.subWorldId, group.packets);
                    !routed)
                    return std::unexpected(std::move(routed.error()));
            } else if (auto log = as<LogMapUpdate>(packet)) {
                for (auto& p : log->map)
                    root_.log_map().set_value(p.first, p.second);
            } else if (auto message = as<UniverseMessage>(packet)) {
                auto responseResult = receive_message(message->message, false, message->args);
                if (!responseResult)
                    return std::unexpected(std::move(responseResult.error()));
                auto response = std::move(*responseResult);
                if (!response) {
                    auto operation95 = connection_->push_single(
                        std::make_shared<
                            UniverseMessageResponse>(std::unexpected(
                                                         String("Message not handled by universe")),
                                                     message->uuid));
                    if (!operation95)
                        return std::unexpected(std::move(operation95.error()));
                } else if (std::holds_alternative<Json>(*response)) {
                    auto operation96 = connection_->push_single(
                        std::make_shared<UniverseMessageResponse>(std::get<Json>(
                                                                      std::move(*response)),
                                                                  message->uuid));
                    if (!operation96)
                        return std::unexpected(std::move(operation96.error()));
                } else {
                    universeMessagePromises_[message->uuid] =
                        std::get<RpcPromise<Json>>(std::move(*response));
                }
            } else if (auto message = as<UniverseMessageResponse>(packet)) {
                std::unique_lock locker(messageMutex_, std::defer_lock);
                lock_with_diagnostics(locker);
                if (!universeMessageResponses_.contains(message->uuid)) {
                    auto operation97 =
                        root_.logger().warn("UniverseClient: UniverseMessageResponse received for "
                                            "unknown context [{}]!",
                                            message->uuid.hex());
                    if (!operation97)
                        return std::unexpected(std::move(operation97.error()));
                } else {
                    auto keeperResult = universeMessageResponses_.extract_value(message->uuid);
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
                auto systemHandledResult = systemWorldClient_->handle_incoming_packet(packet);
                if (!systemHandledResult)
                    return std::unexpected(std::move(systemHandledResult.error()));
                auto systemHandled = std::move(*systemHandledResult);
                if (!systemHandled) {
                    if (packet->type() == PacketType::WorldStart ||
                        packet->type() == PacketType::WorldStop)
                        ++characterWorldGeneration_;
                    auto operation100 =
                        worldClient_->handle_incoming_packets(std::span{std::addressof(packet), 1});
                    if (!operation100)
                        return std::unexpected(std::move(operation100.error()));
                    if (packet->type() == PacketType::WorldStart && warpResultReceived_)
                        warpRequestPending_ = false;
                }
            }
            return false;
        }();
        if (!handled) {
            return std::unexpected(handled.error().with_context(
                Star::format("Exception while handling {} packet", *typeName)));
        }
        if (*handled)
            break;
    }
    return {};
}

std::expected<void, StarException>
UniverseClient::persist_context_updates_(ClientContext& clientContext) {
    // Ship chunks belong to the persistent login identity, not the controlled entity.
    auto const& ship = clientContext.pending_ship_updates();
    if (!ship.empty()) {
        if (auto saved = playerStorage_->apply_ship_updates(clientContext.player_uuid(), ship);
            !saved)
            return std::unexpected(std::move(saved.error()));
        clientContext.acknowledge_ship_updates();
    }
    auto const& updates = clientContext.pending_custom_world_updates();
    if (!updates.empty()) {
        std::unique_lock locker(mutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        while (!updates.empty()) {
            auto const& [world, chunks] = *updates.begin();
            if (!chunks.empty()) {
                auto const& name = world.utf8();
                if (name.contains("../") || name.contains("..\\")) {
                    if (auto logged =
                            root_.logger()
                                .error("Not saving custom world named {}, path attempts to go up.",
                                       world);
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                } else {
                    auto path = File::relative_to(customWorldStorageDirectory_,
                                                  Star::format("{}.world", world));
                    if (auto saved = WorldStorage::apply_world_chunks_update_to_file(root_.logger(),
                                                                                     path, chunks);
                        !saved)
                        return std::unexpected(std::move(saved.error()));
                }
            }
            clientContext.acknowledge_custom_world_updates(world);
        }
    }
    return {};
}

std::expected<void, StarException> UniverseClient::reset_(ContentSnapshot const& content) {
    auto wasRetiring = std::exchange(retiringSession_, true);
    auto retired = make_scope_exit([&] { retiringSession_ = wasRetiring; });
    stop_sub_world_admission_();
    subWorlds_.clear();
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
    ++characterWorldGeneration_;
    auto pendingCharacters = std::exchange(characterRequests_, {});
    for (auto& request : pendingCharacters)
        remember(request.keeper.cancel("Client disconnected"));
    remember(stop_lua());
    for (auto const& [id, slot] : subWorldSlots_)
        if (slot.thread)
            remember(slot.thread->close());
    subWorldSlots_.clear();
    if (worldClient_)
        remember(worldClient_->close());
    if (mainPlayer_ && mainPlayer_->is_temporary()) {
        if (worldClient_)
            worldClient_->set_main_player({});
        if (teamClient_)
            teamClient_->set_main_player({});
    }
    worldClient_.reset();
    systemWorldClient_.reset();
    universeClock_.reset();
    celestialDatabase_.reset();
    auto retireCharacter = [&](std::shared_ptr<Player> const& player) {
        remember(player->set_busy_states(false, false));
        player->set_input(std::nullopt);
        player->clear_local_controls();
        player->set_client_context({});
        player->set_statistics({});
        player->set_universe_client(std::nullopt);
        if (player->is_temporary())
            return;
        if (auto saved = playerStorage_->save_player(*player); !saved) {
            if (std::ranges::find(unsavedCharacters_, player) == unsavedCharacters_.end())
                unsavedCharacters_.push_back(player);
            remember(std::move(saved));
        }
    };
    if (mainPlayer_)
        retireCharacter(mainPlayer_);
    if (mainPlayer_ && mainPlayer_->is_temporary())
        mainPlayer_.reset();
    for (auto const& player : secondaryPlayers_)
        retireCharacter(player);
    secondaryPlayers_.clear();
    // A failed save must not expose the retired session as the active player context.
    if (clientContext_)
        unsavedContext_ = std::move(clientContext_);
    if (unsavedContext_) {
        if (auto saved = persist_context_updates_(*unsavedContext_); saved)
            unsavedContext_.reset();
        else
            remember(std::move(saved));
    }
    teamClient_.reset();
    pendingWarp_ = {};
    warpCinemaCancelTimer_.reset();
    warping_.reset();
    warpRequestPending_ = false;
    warpResultReceived_ = false;
    respawning_ = respawnWarped_ = false;
    auto timers = [&]() -> std::expected<void, StarException> {
        auto assetsResult = content.get<Assets>();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto delayJsonResult = assets->json("/client.config:playerWarpDelay");
        if (!delayJsonResult)
            return std::unexpected(std::move(delayJsonResult.error()));
        auto delayJson = std::move(*delayJsonResult);
        auto delayResult = delayJson.as<float>();
        if (!delayResult)
            return std::unexpected(std::move(delayResult.error()));
        auto delay = std::move(*delayResult);
        warpDelay_ = GameTimer(delay);
        auto reviveJsonResult = assets->json("/client.config:playerReviveTime");
        if (!reviveJsonResult)
            return std::unexpected(std::move(reviveJsonResult.error()));
        auto reviveJson = std::move(*reviveJsonResult);
        auto reviveResult = reviveJson.as<float>();
        if (!reviveResult)
            return std::unexpected(std::move(reviveResult.error()));
        auto revive = std::move(*reviveResult);
        respawnTimer_ = GameTimer(revive);
        return {};
    }();
    remember(std::move(timers));
    while (!unsavedCharacters_.empty()) {
        auto saved = playerStorage_->save_player(*unsavedCharacters_.back());
        if (!saved) {
            remember(std::move(saved));
            break;
        }
        unsavedCharacters_.pop_back();
    }
    if (connection_)
        connection_->close();
    connection_.reset();
    mainWorldBatch_ = false;
    std::unique_lock messageLocker(messageMutex_, std::defer_lock);
    lock_with_diagnostics(messageLocker);
    for (auto& message : universeMessages_) {
        if (std::holds_alternative<RpcPromiseKeeper<Json>>(message.keeper))
            remember(
                std::get<RpcPromiseKeeper<Json>>(message.keeper).fail("Universe disconnected"));
    }
    universeMessages_.clear();
    for (auto&& p : universeMessageResponses_)
        remember(p.second.fail("Universe disconnected"));
    universeMessageResponses_.clear();
    universeMessagePromises_.clear();
    messageLocker.unlock();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> UniverseClient::pass_message(Universe::Message&& message) {
    if (!std::holds_alternative<RpcPromiseKeeper<Json>>(message.keeper))
        return std::unexpected(
            StarException("Universe client message requires a local response keeper"));
    std::unique_lock locker(messageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    universeMessages_.push_back(std::move(message));
    return {};
}

std::expected<RpcPromise<Json>, StarException>
UniverseClient::send_universe_message(ConnectionId const& connectionId, String const& message,
                                      JsonArray const& args) {
    if (!clientContext_)
        return std::unexpected(StarException("Universe client is not connected"));
    if (connectionId == clientContext_->connection_id()) {
        auto pair = RpcPromise<Json>::make_pair();
        auto operation37 = pass_message({message, args, pair.second});
        if (!operation37)
            return std::unexpected(std::move(operation37.error()));
        return pair.first;
    }
    auto versionResult = connection_version();
    if (!versionResult)
        return std::unexpected(std::move(versionResult.error()));
    auto version = std::move(*versionResult);
    if (version < 18)
        return RpcPromise<Json>::make_failed("Server is not new enough");
    auto pair = RpcPromise<Json>::make_pair();
    Uuid uuid(root_.random());
    std::unique_lock locker(messageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    universeMessageResponses_[uuid] = pair.second;
    locker.unlock();
    auto operation38 = connection_->push_single(
        std::make_shared<UniverseMessage>(connectionId, message, args, uuid));
    if (!operation38)
        return std::unexpected(std::move(operation38.error()));
    return pair.first;
}

MessageResponseResult UniverseClient::receive_message(String const& message, bool const& local,
                                                      JsonArray const& args) {
    auto binding = root_.content().pin();
    for (auto&& p : scriptContexts_) {
        auto response = recover_lua_script_error(p.second->handle_message(message, local, args));
        if (!response || *response)
            return response;
    }
    return {};
}

}  // namespace Star
