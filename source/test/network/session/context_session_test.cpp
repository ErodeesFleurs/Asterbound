import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.casting;
import star.celestial_coordinate;
import star.celestial_database;
import star.celestial_lua_bindings;
import star.chat_processor;
import star.chat_types;
import star.client_context;
import star.configuration;
import star.data_stream;
import star.data_stream_devices;
import star.damage_types;
import star.entity;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.host_address;
import star.json;
import star.json_rpc;
import star.list;
import star.lua;
import star.lua_components;
import star.lua_game_converters;
import star.lua_root;
import star.map;
import star.net_compatibility;
import star.net_packet_socket;
import star.net_packets;
import star.player;
import star.player_factory;
import star.player_storage;
import star.player_universe_map;
import star.player_types;
import star.root;
import star.content_runtime;
import star.rpc_promise;
import star.server_client_context;
import star.set;
import star.string;
import star.system_world;
import star.system_world_client;
import star.task;
import star.team_manager;
import star.test_universe;
import star.thread;
import star.time;
import star.universe_client;
import star.universe_connection;
import star.universe_server;
import star.universe_server_lua_bindings;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.warping;
import star.world_client;
import star.world_server;
import star.world_server_thread;
import star.world_storage;
#include "gtest/gtest.h"

namespace Star {
struct UniverseServerPersistenceTestAccess {
    static auto accept(UniverseServer& server, UniverseConnection connection) {
        return server.accept_connection_(server.root_.content().capture(), std::move(connection),
                                         {});
    }
    static auto context(UniverseServer& server, ConnectionId id) {
        std::shared_lock lock(server.clientsLock_);
        return server.clients_.value(id);
    }
    static auto receive_batch(UniverseServer& server, ConnectionId id,
                              std::shared_ptr<ClientSubWorldPackets> packet) {
        return server.packets_received_(*server.connectionServer_, id, {std::move(packet)});
    }
    static auto trigger_world(UniverseServer& server, WorldId const& id) {
        std::lock_guard mainLock(server.mainLock_);
        std::shared_lock clientsLock(server.clientsLock_);
        return server.trigger_world_creation_(id);
    }
    static auto create_world(UniverseServer& server, WorldId const& id) {
        std::lock_guard mainLock(server.mainLock_);
        std::shared_lock clientsLock(server.clientsLock_);
        return server.create_world_(id);
    }
    static auto get_world(UniverseServer& server, WorldId const& id) {
        std::lock_guard mainLock(server.mainLock_);
        std::shared_lock clientsLock(server.clientsLock_);
        return server.get_world_(id);
    }
    static auto retire_worlds(UniverseServer& server) {
        return server.shutdown_inactive_worlds_();
    }
    static auto periodic(UniverseServer& server) {
        return server.do_triggered_storage_();
    }
    static auto pending_save(UniverseServer& server) {
        return server.pendingStorage_;
    }
    static auto sync_candidate(UniverseServer& server,
                               std::shared_ptr<ServerClientContext> const& candidate) {
        return server.sync_connected_client_storage_(candidate);
    }
    static auto disconnect(UniverseServer& server, ConnectionId id) {
        return server.do_disconnection_(id, "context persistence test");
    }
    static auto reap(UniverseServer& server) {
        return server.reap_connections_();
    }
    static auto kick_errored_players(UniverseServer& server) {
        return server.kick_errored_players_();
    }
    static void use_two_client_ids(UniverseServer& server) {
        server.clients_ = decltype(server.clients_)::with_range<MIN_CLIENT_CONNECTION_ID,
                                                                MIN_CLIENT_CONNECTION_ID + 1>();
    }
    static auto pending_disconnect_order(UniverseServer& server) {
        std::lock_guard lock(server.mainLock_);
        return server.pendingDisconnections_.keys();
    }
    static auto sync_teams(UniverseServer& server) {
        return server.update_teams_();
    }
    static TeamManager& team_manager(UniverseServer& server) {
        return *server.teamManager_;
    }
    static ChatProcessor& chat(UniverseServer& server) {
        return server.chatProcessor_;
    }
    static auto queue_chat(UniverseServer& server, ConnectionId id, String message,
                           ChatSendMode mode, JsonObject data = {}) {
        return server.packets_received_(*server.connectionServer_, id,
                                        {std::make_shared<ChatSendPacket>(std::move(message), mode,
                                                                          std::move(data))});
    }
    static std::expected<void, StarException> send_chat(UniverseServer& server, ConnectionId id,
                                                        String message, ChatSendMode mode,
                                                        JsonObject data = {}) {
        if (auto queued = queue_chat(server, id, std::move(message), mode, std::move(data));
            !queued)
            return queued;
        return server.process_chat_();
    }
};
}  // namespace Star

using namespace Star;

namespace {
auto create_context(GameTest& fixture, Uuid const& uuid = Uuid::nil()) {
    return ServerClientContext::create(fixture.root(), 1, {}, NetCompatibilityRules(15u), uuid,
                                       "player", "human", true, {}, {}, {});
}

struct LocalContextPeer {
    UniverseConnection connection;
    ConnectionId id;
};

std::expected<LocalContextPeer, StarException>
connect_local_peer(UniverseServer& server, Uuid const& uuid, String playerName = "Persistence Test",
                   bool echoMainWorldBatch = false,
                   JsonObject info = {{"openProtocolVersion", OPEN_PROTOCOL_VERSION}}) {
    auto [serverSocket, clientSocket] = LocalPacketSocket::open_pair();
    UniverseConnection wire(std::move(clientSocket));
    auto accepted =
        std::async(std::launch::async, [&server, socket = std::move(serverSocket)]() mutable {
            return UniverseServerPersistenceTestAccess::accept(server, UniverseConnection(
                                                                           std::move(socket)));
        });
    auto closeFailedPeer = make_scope_exit([&] {
        if (accepted.valid())
            wire.close();
    });
    auto exchange = [&](std::shared_ptr<Packet> request)
        -> std::expected<std::shared_ptr<Packet>, StarException> {
        if (auto queued = wire.push_single(std::move(request)); !queued)
            return std::unexpected(std::move(queued.error()));
        auto sent = wire.send_all(5000);
        if (!sent)
            return std::unexpected(std::move(sent.error()));
        auto received = wire.receive_any(5000);
        if (!received)
            return std::unexpected(std::move(received.error()));
        if (!*sent || !*received)
            return std::unexpected(
                StarException("Timed out exchanging local context handshake packets"));
        return wire.pull_single();
    };
    auto protocol = std::make_shared<ProtocolRequestPacket>(STAR_PROTOCOL_VERSION);
    protocol->set_compression_mode(PacketCompressionMode::Enabled);
    auto response = exchange(std::move(protocol));
    if (!response)
        return std::unexpected(std::move(response.error()));
    auto allowed = as<ProtocolResponsePacket>(*response);
    if (!allowed || !allowed->allowed)
        return std::unexpected(StarException("Local context protocol rejected"));
    if (echoMainWorldBatch) {
        auto offered = allowed->info.get<bool>(MAIN_WORLD_BATCH_CAPABILITY, false);
        if (!offered)
            return std::unexpected(std::move(offered.error()));
        if (*offered)
            info.try_emplace(MAIN_WORLD_BATCH_CAPABILITY, true);
    }
    response = exchange(std::make_shared<ClientConnectPacket>(ByteArray{}, true, uuid,
                                                              std::move(playerName), "human",
                                                              WorldChunks{}, ShipUpgrades{}, true,
                                                              "", std::move(info)));
    if (!response)
        return std::unexpected(std::move(response.error()));
    if (auto registered = accepted.get(); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto failure = as<ConnectFailurePacket>(*response))
        return std::unexpected(StarException(failure->reason.utf8()));
    auto success = as<ConnectSuccessPacket>(*response);
    if (!success)
        return std::unexpected(StarException("Local context login rejected"));
    return LocalContextPeer{std::move(wire), success->clientId};
}

const GameTestRegistration OPEN_PROTOCOL_NEGOTIATION(
    "UniverseConnections", "SelectsPeerLayoutBeforeCapabilitiesAndStrictAdmission",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto& server = **universe;
        auto login = [&](JsonObject info) {
            return connect_local_peer(server, Uuid(root.random()), "Protocol peer", false,
                                      std::move(info));
        };
        for (auto offered : {18u, 19u, 20u, 21u, OPEN_PROTOCOL_VERSION + 1}) {
            SCOPED_TRACE(offered);
            auto peer = login({{"openProtocolVersion", offered}});
            ASSERT_TRUE(peer) << peer.error().what();
            auto context = UniverseServerPersistenceTestAccess::context(server, peer->id);
            ASSERT_TRUE(context);
            auto rules = context->net_rules();
            EXPECT_EQ(rules.version(), std::min(offered, OPEN_PROTOCOL_VERSION));
            EXPECT_EQ(rules.supports_effect_animator_back(), offered >= 19);
            EXPECT_EQ(rules.supports_world_permissions(), offered >= 20);
            EXPECT_FALSE(rules.supports_status_effect_names());
            EXPECT_FALSE(rules.supports_sub_world_retirement());
            ASSERT_TRUE(UniverseServerPersistenceTestAccess::disconnect(server, peer->id));
        }

        auto config = root.configuration();
        ASSERT_TRUE(config);
        auto settings = (*config)->get("connectionSettings");
        ASSERT_TRUE(settings);
        auto strict = settings->set("requireLatestVersion", true);
        ASSERT_TRUE(strict);
        ASSERT_TRUE((*config)->set("connectionSettings", *strict));
        auto restore =
            make_scope_exit([&] { EXPECT_TRUE((*config)->set("connectionSettings", *settings)); });
        // Login failures are queued until the server loop drains closing connections.
        ASSERT_TRUE(server.start());
        for (auto info :
             {JsonObject{}, JsonObject{{"openProtocolVersion", OPEN_PROTOCOL_VERSION - 1}},
              JsonObject{{"openProtocolVersion", OPEN_PROTOCOL_VERSION}, {"legacy", true}}}) {
            auto rejected = login(std::move(info));
            ASSERT_FALSE(rejected);
            EXPECT_TRUE(std::string_view(rejected.error().what()).contains("or later is required"))
                << rejected.error().what();
        }
    });

const GameTestRegistration MAIN_WORLD_BATCH(
    "UniverseConnections", "MainWorldBatchRequiresEchoAndOwnedFlatUpdates", [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto& server = **universe;
        auto native = connect_local_peer(server, Uuid(root.random()), "Batch echo", true);
        ASSERT_TRUE(native) << native.error().what();
        auto id = native->id;
        auto space = connection_entity_space(id);
        ASSERT_TRUE(space);
        auto update = std::make_shared<EntityUpdateSetPacket>(id);
        update->deltas[space->first] = ByteArray::from_string("delta");
        auto destroy = std::make_shared<EntityDestroyPacket>(space->first, ByteArray{}, false);
        auto batch = std::make_shared<
            ClientSubWorldPackets>(MAIN_CLIENT_WORLD_ID,
                                   List<std::shared_ptr<Packet>>{std::make_shared<StepUpdatePacket>(
                                                                     1.0),
                                                                 update, destroy});
        ASSERT_TRUE(can_batch_main_world_updates(id, batch->packets));
        DataStreamBuffer wire;
        ASSERT_TRUE(batch->write(wire));
        DataStreamReader reader(wire.data().span());
        ClientSubWorldPackets decoded;
        ASSERT_TRUE(decoded.read(reader));
        ASSERT_EQ(reader.at_end(), true);
        ASSERT_TRUE(can_batch_main_world_updates(id, decoded.packets));
        ASSERT_EQ(decoded.packets.size(), 3u);
        EXPECT_EQ(decoded.packets.front()->type(), PacketType::StepUpdate);
        EXPECT_EQ(decoded.packets[1]->type(), PacketType::EntityUpdateSet);
        EXPECT_EQ(decoded.packets.back()->type(), PacketType::EntityDestroy);
        ASSERT_TRUE(
            Access::receive_batch(server, id,
                                  std::make_shared<ClientSubWorldPackets>(decoded.subWorldId,
                                                                          std::move(
                                                                              decoded.packets))));

        // Attempt each violation on the real negotiated session. Rejection must
        // precede any transfer of the otherwise valid prefix to the world.
        auto reject = [&] {
            auto received = Access::receive_batch(server, id, batch);
            EXPECT_FALSE(received);
            EXPECT_EQ(batch->packets.size(), 3u);
        };
        destroy->entityId = 1;
        reject();
        destroy->entityId = space->first;
        update->forConnection = SERVER_CONNECTION_ID;
        reject();
        update->forConnection = id;
        update->deltas[1] = ByteArray{};
        reject();
        update->deltas.erase(1);
        batch->packets.back() =
            std::make_shared<WorldClientStateUpdatePacket>(ByteArray(65536, 'a'));
        reject();
        batch->packets.back() = std::make_shared<ClientSubWorldPackets>();
        reject();
        batch->packets.back() = std::make_shared<ClientDisconnectRequestPacket>();
        reject();

        // The same numeric version without an echo must retain the old
        // behavior: world ID zero is not an attached subworld.
        auto peer = connect_local_peer(server, Uuid(root.random()), "No batch echo");
        ASSERT_TRUE(peer) << peer.error().what();
        EXPECT_TRUE(Access::receive_batch(server, peer->id, batch));
        EXPECT_EQ(batch->packets.size(), 3u);
    });

const GameTestRegistration
    ONLINE_MAP("UniverseMap", "OnlineReloadRollbackAndServerPartition", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        if (!fixture.check(bool(universe),
                           universe ? "connect local universe" : universe.error().what()))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*universe)->close()), "close local universe"); });
        auto client = (*universe)->client();
        auto player = client->main_player();
        auto session = client->client_context();
        auto system = client->system_world_client();
        auto storage = client->player_storage();
        auto originalId = player->uuid();
        if (!fixture.check(originalId && session && system, "player has a connected system world"))
            return;
        auto serverId = session->server_uuid();
        Uuid secondId(root.random());
        CelestialCoordinate const first(Vec3I(121, -45, 9)), second(Vec3I(122, -45, 9)),
            restored(Vec3I(123, -45, 9));
        auto visit = [&](CelestialCoordinate const& location) {
            auto started =
                std::make_shared<SystemWorldStartPacket>(location.location(), List<ByteArray>{},
                                                         List<ByteArray>{},
                                                         std::pair{*originalId,
                                                                   SystemLocation{Vec2F{0, 0}}});
            auto handled = system->handle_incoming_packet(std::move(started));
            return fixture.check(handled && *handled,
                                 handled ? "system start handled" : handled.error().what());
        };
        auto original = player->disk_store();
        if (!fixture.check(bool(original), "save original player template") || !visit(first))
            return;
        auto other = original->set("uuid", secondId.hex()).and_then([](Json const& save) {
            return save.set("universeMap", JsonObject{});
        });
        if (!fixture.check(bool(other), "prepare second character"))
            return;
        auto switched = client->reload_player(*other, secondId);
        if (!fixture.check(switched && *switched && player->uuid() == secondId,
                           switched ? "switch to second character" : switched.error().what()) ||
            !visit(second))
            return;
        // Fail after the incoming map section has been decoded, forcing the real restore path.
        auto broken = original->set("codexes", false);
        if (!fixture.check(broken && !client->reload_player(*broken, *originalId) &&
                               player->uuid() == secondId,
                           "late failure restores the second player") ||
            !visit(restored))
            return;
        if (!fixture.check(bool(storage->save_player(*player)),
                           "persist exploration after rollback"))
            return;
        auto directory = File::relative_to((*universe)->storage_directory(), "player");
        auto loadMap = [&](Uuid const& id) {
            auto file =
                VersionedJson::read_file(File::relative_to(directory, id.hex() + ".player"));
            return std::move(file)
                .and_then([](VersionedJson const& save) { return save.content.get("universeMap"); })
                .and_then(PlayerUniverseMap::create);
        };
        auto firstMap = loadMap(*originalId);
        auto secondMap = loadMap(secondId);
        if (!fixture.check(bool(firstMap),
                           firstMap ? "decode first saved map" : firstMap.error().what()) ||
            !fixture.check(bool(secondMap),
                           secondMap ? "decode second saved map" : secondMap.error().what()))
            return;
        firstMap->set_server_uuid(serverId);
        secondMap->set_server_uuid(serverId);
        if (!fixture
                 .check(firstMap->is_mapped(first) == true &&
                            firstMap->is_mapped(second) == false &&
                            firstMap->is_mapped(restored) == false &&
                            secondMap->is_mapped(second) == true &&
                            secondMap->is_mapped(restored) == true,
                        "post-switch and post-rollback system packets persist only to their owner"))
            return;

        if (!fixture.check(bool(client->disconnect()) && !player->universe_map()->is_mapped(second),
                           "disconnect leaves no active server for non-null coordinates"))
            return;
        auto otherSession =
            ClientContext::create(root.logger(), Uuid(root.random()), secondId, 1, {});
        if (!fixture.check(bool(otherSession), "create a distinct server session"))
            return;
        player->set_client_context(*otherSession);
        if (!fixture.check(player->universe_map()->is_mapped(second) == false,
                           "a different server starts unexplored"))
            return;
        player->set_client_context(session);
        fixture.check(player->universe_map()->is_mapped(second) == true,
                      "reselecting the first server restores its saved partition");
        player->set_client_context({});
    });

const GameTestRegistration RELOAD_PREFLIGHT(
    "CharacterSession", "LegacyReloadVetoAndPreparationFailureDoNotReviveDetachedPlayer",
    [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] {
            auto closed = (*universe)->close();
            EXPECT_TRUE(closed) << closed.error().what();
        });
        auto client = (*universe)->client();
        auto player = client->main_player();
        auto system = client->system_world_client();
        ASSERT_TRUE(system);
        auto const deadline = std::chrono::steady_clock::now() + TestUniverse::WORLD_ENTRY_TIMEOUT;
        while (!player->in_world() || player->is_teleporting() ||
               system->current_system().is_null()) {
            ASSERT_LT(std::chrono::steady_clock::now(), deadline);
            auto tick = (*universe)->update();
            ASSERT_TRUE(tick) << tick.error().what();
        }
        auto world = client->world_client();
        auto context = client->client_context();
        auto const originalId = context->player_uuid();
        auto const targetId = Uuid(fixture.root().random());
        auto const originalEntity = player->entity_id();
        auto original = player->disk_store();
        ASSERT_TRUE(original) << original.error().what();
        auto incoming = original->set("uuid", targetId.hex());
        ASSERT_TRUE(incoming) << incoming.error().what();

        // Use the live system rather than replacing its object baseline while
        // the server can still send deltas for that baseline during disconnect.
        auto const location = system->current_system();
        auto map = player->universe_map();
        ASSERT_EQ(map->is_mapped(location), true);
        auto unmapped = PlayerUniverseMap::create(JsonObject{});
        ASSERT_TRUE(unmapped) << unmapped.error().what();
        unmapped->set_server_uuid(context->server_uuid());
        *map = std::move(*unmapped);

        auto cleanCallbacks = make_scope_exit([&] {
            client->player_reload_pre_callback() = {};
            client->player_reload_callback() = {};
        });
        unsigned preCalls = 0, postCalls = 0;
        auto const veto = StarException("UI vetoed character reload");
        client->player_reload_pre_callback() =
            [&](bool reset) -> std::expected<void, StarException> {
            EXPECT_TRUE(reset);
            ++preCalls;
            return std::unexpected(veto);
        };
        client->player_reload_callback() = [&](bool reset) -> std::expected<void, StarException> {
            EXPECT_TRUE(reset);
            ++postCalls;
            return {};
        };
        // Observe queueing rather than the remaining entity set: the legacy
        // transient indicator could already have been removed on return.
        auto vetoed = client->reload_player(*incoming, targetId, true, true);
        ASSERT_FALSE(vetoed);
        EXPECT_EQ(vetoed.error().what(), veto.what());
        EXPECT_EQ(preCalls, 1u);
        EXPECT_EQ(postCalls, 0u);
        EXPECT_EQ(world->entity(originalEntity), player);
        EXPECT_TRUE(world->get_outgoing_packets().empty());
        EXPECT_EQ(map->is_mapped(location), false);

        auto detached = world->remove_entity(originalEntity, false);
        ASSERT_TRUE(detached) << detached.error().what();
        ASSERT_FALSE(player->in_world());
        auto detachedVeto = client->reload_player(*incoming, targetId, true, true);
        ASSERT_FALSE(detachedVeto);
        EXPECT_EQ(detachedVeto.error().what(), veto.what());
        EXPECT_EQ(preCalls, 2u);
        EXPECT_EQ(postCalls, 0u);
        EXPECT_FALSE(player->in_world());
        EXPECT_EQ(map->is_mapped(location), false);

        // Reject the movement splice after validation, before Player::disk_load
        // can replace any state. No snapshot restore or re-entry is needed.
        auto changedInput = *incoming;
        auto humanoid = player->humanoid();
        client->player_reload_pre_callback() = [&](bool) -> std::expected<void, StarException> {
            changedInput = Json(false);
            return {};
        };
        auto failedPreparation = client->reload_player(changedInput, targetId, true, true);
        EXPECT_FALSE(failedPreparation);
        EXPECT_EQ(player->uuid(), originalId);
        EXPECT_EQ(player->humanoid(), humanoid);
        EXPECT_FALSE(player->in_world());
        EXPECT_EQ(map->is_mapped(location), false);
        EXPECT_EQ(postCalls, 1u);

        // A valid splice followed by a partial disk_load must restore, attach
        // the same instance with an allocated ID, then synchronize and bind UI.
        auto broken = incoming->set("codexes", false);
        ASSERT_TRUE(broken) << broken.error().what();
        client->player_reload_pre_callback() = {};
        client->player_reload_callback() = [&](bool reset) -> std::expected<void, StarException> {
            EXPECT_TRUE(reset);
            EXPECT_EQ(client->main_player(), player);
            EXPECT_EQ(player->uuid(), originalId);
            EXPECT_TRUE(player->in_world());
            EXPECT_EQ(world->entity(player->entity_id()), player);
            EXPECT_EQ(map->is_mapped(location), true);
            ++postCalls;
            return {};
        };
        EXPECT_FALSE(client->reload_player(*broken, targetId, true));
        EXPECT_EQ(postCalls, 2u);

        auto const allocatedEntity = player->entity_id();
        client->player_reload_callback() = [&](bool reset) -> std::expected<void, StarException> {
            EXPECT_TRUE(reset);
            EXPECT_EQ(client->main_player(), player);
            EXPECT_EQ(player->uuid(), targetId);
            EXPECT_EQ(player->entity_id(), allocatedEntity);
            EXPECT_EQ(world->entity(allocatedEntity), player);
            ++postCalls;
            return {};
        };
        auto reloaded = client->reload_player(*incoming, targetId, true);
        EXPECT_EQ(reloaded, true);
        EXPECT_EQ(postCalls, 3u);

        // Return to the login identity while the live world and save owner are
        // still available. Leave all detach and recreate packets queued in order.
        client->player_reload_callback() = {};
        auto restored = client->reload_player(*original, originalId, true);
        ASSERT_TRUE(restored) << restored.error().what();
        ASSERT_TRUE(*restored);
        EXPECT_EQ(player->uuid(), originalId);
    });

const GameTestRegistration UNIVERSE_MESSAGE_RELAY(
    "UniverseMessages", "ClientRelayPreservesSenderAndReplyUuid", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto server = UniverseServer::create(root, *directory);
        ASSERT_TRUE(server) << server.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto sender = connect_local_peer(**server, Uuid(root.random()), "Sender");
        ASSERT_TRUE(sender) << sender.error().what();
        auto target = connect_local_peer(**server, Uuid(root.random()), "Target");
        ASSERT_TRUE(target) << target.error().what();

        auto receive = []<typename Message>(UniverseConnection& wire) -> std::shared_ptr<Message> {
            using namespace std::chrono;
            auto deadline = steady_clock::now() + seconds(5);
            while (true) {
                auto remaining = ceil<milliseconds>(deadline - steady_clock::now()).count();
                if (remaining <= 0 || wire.receive_any(static_cast<unsigned>(remaining)) != true)
                    return {};
                auto packets = wire.pull();
                if (!packets)
                    return {};
                for (auto const& packet : *packets)
                    if (auto message = as<Message>(packet))
                        return message;
            }
        };

        Uuid const uuid(root.random());
        ASSERT_TRUE(sender->connection.push_single(
            std::make_shared<UniverseMessage>(target->id, "relay", JsonArray{42}, uuid)));
        ASSERT_EQ(sender->connection.send_all(5000), true);
        auto request = receive.operator()<UniverseMessage>(target->connection);
        ASSERT_TRUE(request);
        EXPECT_EQ(request->fromConnection, sender->id);
        EXPECT_EQ(request->connection, target->id);
        EXPECT_EQ(request->uuid, uuid);
        EXPECT_EQ(request->message, "relay");
        EXPECT_EQ(request->args, JsonArray{42});

        ASSERT_TRUE(target->connection.push_single(
            std::make_shared<UniverseMessageResponse>(Json("reply"), request->uuid)));
        ASSERT_EQ(target->connection.send_all(5000), true);
        auto reply = receive.operator()<UniverseMessageResponse>(sender->connection);
        ASSERT_TRUE(reply);
        EXPECT_EQ(reply->uuid, uuid);
        ASSERT_TRUE(reply->response);
        EXPECT_EQ(*reply->response, Json("reply"));
    });

const GameTestRegistration REMOTE_DEFERRED_REPLIES(
    "UniverseMessages", "RemoteDeferredRepliesPreserveNullAndFailure", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            String(
                R"([{"op":"add","path":"/universeScriptContexts","value":{"probe":["/reply.lua"]}}])"),
            File::relative_to(overlay, "client.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(function init()
                message.setHandler("deferred", function(_, _, index) return probe.reply(index) end)
            end)"),
                                     File::relative_to(overlay, "reply.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        std::array replies{RpcPromise<Json>::make_pair(), RpcPromise<Json>::make_pair()};
        std::array<bool, 2> received{};
        auto universe = TestUniverse::create(**root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto const& client = (*universe)->client();
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("reply", [&](unsigned index) {
            received.at(index) = true;
            return replies.at(index).first;
        }));
        ASSERT_TRUE(client->set_lua_callbacks("probe", host));
        ASSERT_TRUE(client->start_lua_scripts());
        auto request = [&](int index) {
            return (*universe)->server()->send_universe_message(client->client_context()
                                                                    ->connection_id(),
                                                                "deferred", {Json(index)});
        };
        auto first = request(0);
        auto second = request(1);
        ASSERT_TRUE(first && second);
        auto until = [&](auto ready) {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!ready() && std::chrono::steady_clock::now() < deadline) {
                if (auto updated = (*universe)->update(); !updated)
                    return fixture.check(false, updated.error().what());
            }
            return ready();
        };
        ASSERT_TRUE(until([&] { return received[0] && received[1]; }));
        ASSERT_EQ(first->finished(), false);
        ASSERT_EQ(second->finished(), false);
        ASSERT_TRUE(replies[1].second.fail("declined"));
        ASSERT_TRUE(until([&] { return second->finished() == true; }));
        EXPECT_EQ(first->finished(), false);
        auto failure = second->error();
        ASSERT_TRUE(failure);
        EXPECT_EQ(*failure, std::optional<String>("declined"));
        ASSERT_TRUE(replies[0].second.fulfill(Json()));
        ASSERT_TRUE(until([&] { return first->finished() == true; }));
        auto success = first->result();
        ASSERT_TRUE(success);
        EXPECT_EQ(*success, std::optional<Json>(Json()));
    });

const GameTestRegistration CLIENT_WORKER_QUERIES(
    "UniverseQueries", "WorkerReadsLoginAndLiveClockAndJoinsOnDisconnect", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
            {"op":"add","path":"/universeScriptContexts","value":{"probe":["/parent.lua"]}}
        ])"),
                                     File::relative_to(overlay, "client.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"lua(
            function init()
              threads.create{ name = "session", logMapped = false,
                              scripts = { probe = {"/worker.lua"} } }
            end
            function sample()
              return threads.sendMessage("session", "read")
            end
        )lua"),
                                     File::relative_to(overlay, "parent.lua")));
        ASSERT_TRUE(File::write_file(String(R"lua(
            function init()
              message.setHandler("read", function()
                return {time = universe.time(), server = universe.serverUuid(),
                        login = universe.originalPlayerUuid(), client = universe.clientUuid(),
                        connection = universe.connectionId(), version = universe.serverOpenProtocolVersion(),
                        counts = universe.playerCount()}
              end)
            end
            function uninit()
              root.setConfiguration("sessionWorkerStopped", true)
            end
        )lua"),
                                     File::relative_to(overlay, "worker.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = TestUniverse::create(**root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto client = (*universe)->client();
        ASSERT_TRUE(client->start_lua_scripts());
        auto script = client->script_context("probe");
        ASSERT_TRUE(script);
        auto context = client->client_context();
        auto clock = client->universe_clock();
        // Do not pump network time corrections between the two bounds.
        auto before = clock->time();
        auto response = script->invoke<RpcPromise<Json>>("sample");
        ASSERT_TRUE(response && *response);
        auto& promise = **response;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (promise.finished() == false && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        auto after = clock->time();
        auto value = promise.result();
        ASSERT_TRUE(value && *value);
        auto const& sample = **value;
        auto time = sample.get<double>("time");
        ASSERT_TRUE(time);
        EXPECT_GE(*time, before);
        EXPECT_LE(*time, after);
        EXPECT_EQ(sample.get<String>("server"), context->server_uuid().hex());
        EXPECT_EQ(sample.get<String>("login"), context->player_uuid().hex());
        EXPECT_EQ(sample.get<String>("client"), context->player_uuid().hex());
        EXPECT_EQ(sample.get<unsigned>("connection"), context->connection_id());
        EXPECT_EQ(sample.get<unsigned>("version"), context->net_compatibility_rules().version());
        EXPECT_EQ(sample.get("counts"), Json(JsonArray{client->players(), client->max_players()}));
        ASSERT_TRUE(client->disconnect());
        auto config = (*root)->configuration();
        ASSERT_TRUE(config);
        EXPECT_EQ((*config)->get("sessionWorkerStopped"), Json(true));
    });

const GameTestRegistration MAIN_WORLD_CELESTIAL_CALLBACKS(
    "CelestialLua", "MainWorldWorkerUsesConnectedStarMap", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto callbacks = (*universe)->world_client()->lua_thread_callbacks();
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        auto celestial = callbacks->get("celestial");
        ASSERT_TRUE(celestial);
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        ASSERT_TRUE(context->set_callbacks("celestial", celestial->get()));

        auto loaded = [&] {
            return context->eval<bool>(
                "return celestial.scanRegionFullyLoaded({321001,-123001,321002,-123000})");
        };
        ASSERT_EQ(loaded(), false);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*universe)->update());
            auto ready = loaded();
            ASSERT_TRUE(ready) << ready.error().what();
            if (*ready)
                return;
        }
        FAIL() << "The connected session did not fulfill its main world's celestial request";
    });

const GameTestRegistration SYSTEM_ENUMERATION(
    "CelestialLua", "EnumeratesSystemObjectsAndRemoteShips", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto client = (*universe)->client();
        auto world = client->system_world_client();
        ASSERT_TRUE(world);
        auto localShip = client->main_player()->uuid();
        ASSERT_TRUE(localShip) << localShip.error().what();
        std::array const objectIds{Uuid(root.random()), Uuid(root.random())};
        std::array const remoteShipIds{Uuid(root.random()), Uuid(root.random())};
        auto apply = [&](std::shared_ptr<Packet> packet) {
            auto handled = world->handle_incoming_packet(std::move(packet));
            return fixture.check(handled && *handled,
                                 handled ? "handle system packet" : handled.error().what());
        };

        List<ByteArray> objectStores;
        for (auto const& id : objectIds) {
            auto config = world->system_object_config("playerstation", id);
            ASSERT_TRUE(config) << config.error().what();
            auto object = SystemObject::create(root, std::move(*config), id, Vec2F{});
            ASSERT_TRUE(object) << object.error().what();
            auto store = (*object)->net_store();
            ASSERT_TRUE(store) << store.error().what();
            objectStores.push_back(std::move(*store));
        }
        SystemLocation const position{Vec2F{}};
        List<ByteArray> shipStores;
        for (auto const& id : remoteShipIds) {
            auto ship = SystemClientShip::create(*world, id, position);
            ASSERT_TRUE(ship) << ship.error().what();
            auto store = (*ship)->net_store();
            ASSERT_TRUE(store) << store.error().what();
            shipStores.push_back(std::move(*store));
        }
        auto duplicateObject = std::make_shared<SystemObjectCreatePacket>(objectStores.front());
        auto duplicateShip = std::make_shared<SystemShipCreatePacket>(shipStores.front());
        ASSERT_TRUE(apply(
            std::make_shared<SystemWorldStartPacket>(Vec3I{121, -45, 9}, std::move(objectStores),
                                                     std::move(shipStores),
                                                     std::pair{*localShip, position})));

        auto lua = LuaRoot::create(root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_celestial_callbacks(root, *client);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("celestial", *callbacks));
        JsonArray objectOrder;
        for (auto const& id : world->object_keys())
            objectOrder.emplace_back(id.hex());
        ASSERT_TRUE(context->set_path("expectedObjects", Json(std::move(objectOrder))));
        ASSERT_TRUE(context->set_path("firstShip", remoteShipIds[0].hex()));
        ASSERT_TRUE(context->set_path("secondShip", remoteShipIds[1].hex()));
        auto initial = context->eval<bool>(R"lua(
            function assertIds(actual, expected)
                assert(#actual == #expected, "unexpected UUID count")
                for i = 1, #expected do
                    assert(actual[i] == expected[i], "unexpected UUID or order")
                end
            end
            savedObjects = celestial.systemObjects()
            savedShips = celestial.playerShips()
            assertIds(savedObjects, expectedObjects)
            assert(#savedShips == 2)
            assert((savedShips[1] == firstShip and savedShips[2] == secondShip)
                or (savedShips[1] == secondShip and savedShips[2] == firstShip))
            return true
        )lua");
        ASSERT_TRUE(initial) << initial.error().what();

        ASSERT_TRUE(apply(std::move(duplicateObject)));
        ASSERT_TRUE(apply(std::move(duplicateShip)));
        auto replaced = context->eval<bool>(R"lua(
            assertIds(celestial.systemObjects(), expectedObjects)
            assertIds(celestial.playerShips(), savedShips)
            return true
        )lua");
        ASSERT_TRUE(replaced) << replaced.error().what();

        for (auto const& id : objectIds)
            ASSERT_TRUE(apply(std::make_shared<SystemObjectDestroyPacket>(id)));
        for (auto const& id : remoteShipIds)
            ASSERT_TRUE(apply(std::make_shared<SystemShipDestroyPacket>(id)));
        auto removed = context->eval<bool>(R"lua(
            assertIds(celestial.systemObjects(), {})
            assertIds(celestial.playerShips(), {})
            assertIds(savedObjects, expectedObjects)
            assert(#savedShips == 2 and savedShips[1] ~= savedShips[2])
            return true
        )lua");
        EXPECT_TRUE(removed) << removed.error().what();
        auto closed = (*universe)->close();
        EXPECT_TRUE(closed) << closed.error().what();
    });

const GameTestRegistration PAUSED_SYSTEM_PACKETS(
    "UniverseServerTest", "PausedSystemPublishesPacketsWithoutSimulating", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });

        auto master = as<CelestialMasterDatabase>(server.celestial_database());
        ASSERT_TRUE(master);
        auto planet = master->find_random_world(10, 50, {}, 1);
        ASSERT_TRUE(planet) << planet.error().what();
        ASSERT_TRUE(*planet);
        CelestialCoordinate const system{(**planet).location()};
        Uuid const player{root.random()};
        auto context = create_context(fixture, player);
        ASSERT_TRUE(context) << context.error().what();
        (*context)->set_ship_coordinate(system);
        SystemLocation const position{Vec2F{0, 0}};
        (*context)->set_ship_location(position);
        auto data = (*context)->store_server_data();
        ASSERT_TRUE(data) << data.error().what();
        auto versioning = root.content().get<VersioningDatabase>();
        ASSERT_TRUE(versioning) << versioning.error().what();
        auto save = (*versioning)->make_current_versioned_json("ClientContext", *data);
        ASSERT_TRUE(save) << save.error().what();
        auto written =
            VersionedJson::write_file(*save, File::relative_to(*directory,
                                                               player.hex() + ".clientcontext"));
        ASSERT_TRUE(written) << written.error().what();

        // Login loads a new system thread through the real connection accept path.
        auto paused = server.set_pause(true);
        ASSERT_TRUE(paused) << paused.error().what();
        auto peer = connect_local_peer(server, player);
        ASSERT_TRUE(peer) << peer.error().what();
        auto receiveUntil = [&](auto match,
                                bool expectPaused) -> std::expected<void, StarException> {
            using namespace std::chrono;
            auto deadline = steady_clock::now() + seconds(2);
            while (true) {
                auto remaining = ceil<milliseconds>(deadline - steady_clock::now()).count();
                if (remaining <= 0)
                    break;
                auto received = peer->connection.receive_any(static_cast<unsigned>(remaining));
                if (!received)
                    return std::unexpected(std::move(received.error()));
                if (!*received)
                    break;
                auto packets = peer->connection.pull();
                if (!packets)
                    return std::unexpected(std::move(packets.error()));
                bool matched = false;
                for (auto const& packet : *packets) {
                    if (expectPaused && is<SystemWorldUpdatePacket>(packet))
                        return std::unexpected(StarException("System simulated while paused"));
                    matched |= match(packet);
                }
                if (matched)
                    return {};
            }
            return std::unexpected(StarException("Timed out waiting for the system packet"));
        };
        auto started = receiveUntil(
            [&](auto const& packet) {
                auto start = as<SystemWorldStartPacket>(packet);
                if (!start)
                    return false;
                EXPECT_EQ(start->location, system.location());
                EXPECT_EQ(start->clientShip.first, player);
                EXPECT_EQ(start->clientShip.second, position);
                return true;
            },
            true);
        ASSERT_TRUE(started) << started.error().what();

        // An incoming spawn and its outgoing create packet still cross the queues paused.
        Uuid const station{root.random()};
        auto queued = peer->connection.push_single(
            std::make_shared<SystemObjectSpawnPacket>("playerstation", station, std::nullopt,
                                                      JsonObject{}));
        ASSERT_TRUE(queued) << queued.error().what();
        auto sent = peer->connection.send_all(2000);
        ASSERT_TRUE(sent) << sent.error().what();
        ASSERT_TRUE(*sent);
        auto created = receiveUntil(
            [&](auto const& packet) {
                auto object = as<SystemObjectCreatePacket>(packet);
                if (!object)
                    return false;
                DataStreamReader reader(object->objectStore.span());
                return reader.read<Uuid>() == station;
            },
            true);
        ASSERT_TRUE(created) << created.error().what();

        auto resumed = server.set_pause(false);
        ASSERT_TRUE(resumed) << resumed.error().what();
        auto updated =
            receiveUntil([](auto const& packet) { return is<SystemWorldUpdatePacket>(packet); },
                         false);
        EXPECT_TRUE(updated) << updated.error().what();
    });

const GameTestRegistration
    PERSISTED_STATE("ContextSession", "LateLoadErrorLeavesAllPersistedFieldsUnchanged",
                    [](GameTest& fixture) {
                        auto created = create_context(fixture);
                        ASSERT_TRUE(created) << created.error().what();
                        auto& context = **created;
                        auto original = context.store_server_data();
                        ASSERT_TRUE(original) << original.error().what();

                        CelestialCoordinate planet(Vec3I(11, -7, 3), 2);
                        context.set_ship_coordinate(planet);
                        context.set_ship_location(SystemLocation(planet));
                        context.set_admin(true);
                        context.set_team(EntityDamageTeam(TeamType::PVP, 12));
                        context.set_player_revive_warp(WarpToWorld(CelestialWorldId(planet)));
                        context.set_player_return_warp(WarpToWorld(ClientShipWorldId(Uuid::nil())));
                        auto updated = context.store_server_data();
                        ASSERT_TRUE(updated) << updated.error().what();
                        ASSERT_NE(*original, *updated);

                        ASSERT_TRUE(context.load_server_data(*original));
                        auto malformed = updated->set("returnWarp", JsonObject{{"world", 7}});
                        ASSERT_TRUE(malformed);
                        EXPECT_FALSE(context.load_server_data(*malformed));
                        auto retained = context.store_server_data();
                        ASSERT_TRUE(retained);
                        EXPECT_EQ(*retained, *original);

                        ASSERT_TRUE(context.load_server_data(*updated));
                        auto restored = context.store_server_data();
                        ASSERT_TRUE(restored);
                        EXPECT_EQ(*restored, *updated);
                    });

const GameTestRegistration
    STARTUP_WORLD_LOAD("ContextSession", "LuaInitCanPreloadCustomWorld", [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            String(R"([{"op":"add","path":"/scriptContexts/preload","value":["/preload.lua"]}])"),
            File::relative_to(overlay, "universe_server.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(function init()
                universe.createCustomWorldFromConfig("startup", {type = "Asteroids", seed = 42})
            end)"),
                                     File::relative_to(overlay, "preload.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(universe) << universe.error().what();
        WorldId const id = CustomWorldId("startup");
        auto world = Access::create_world(**universe, id);
        ASSERT_TRUE(world && *world);
        auto polled = Access::trigger_world(**universe, id);
        ASSERT_TRUE(polled && *polled);
        EXPECT_EQ(**polled, *world);
        auto closed = (*universe)->close();
        EXPECT_TRUE(closed) << closed.error().what();
    });

const GameTestRegistration STOPPED_WORLD_LOAD(
    "ContextSession", "StoppedWorldLoadDoesNotFailShutdown", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(fixture.root(), *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        // Force cancellation before admission instead of racing the scheduler.
        ASSERT_TRUE(server.stop());
        auto started = UniverseServerPersistenceTestAccess::trigger_world(
            server, CustomWorldId("cancelled-world"));
        ASSERT_TRUE(started && !*started);
        auto closed = server.close();
        EXPECT_TRUE(closed) << closed.error().what();
    });

const GameTestRegistration FAILED_WORLD_LOAD(
    "ContextSession", "RetiredWorldLoadFailureDoesNotFailShutdown", [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        // The missing catalog entry intentionally emits a world-creation error.
        // Use a private Root rather than the suite's error-failing log sink.
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto universe = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        WorldId const id = CustomWorldId("absent-world");
        auto started = Access::trigger_world(server, id);
        ASSERT_TRUE(started && !*started);
        auto loaded = Access::create_world(server, id);
        ASSERT_TRUE(loaded && !*loaded);
        auto retired = Access::trigger_world(server, id);
        ASSERT_TRUE(retired && *retired && !**retired);
        auto closed = server.close();
        EXPECT_TRUE(closed) << closed.error().what();
    });

const GameTestRegistration
    PERIODIC_STORAGE_FAILURE("ContextSession", "PeriodicIndexFailureSurvivesSuccessfulFinalSave",
                             [](GameTest& fixture) {
                                 using Access = UniverseServerPersistenceTestAccess;
                                 TestDirectory directory(fixture.root().random());
                                 ASSERT_TRUE(directory);
                                 auto universe = UniverseServer::create(fixture.root(), *directory);
                                 ASSERT_TRUE(universe) << universe.error().what();
                                 auto& server = **universe;
                                 auto settings = File::relative_to(*directory, "universe.dat");
                                 auto index = File::relative_to(*directory, "tempworlds.index");
                                 // The next tick reports a failed batch even before the normal deadline,
                                 // and a fresh snapshot may be scheduled on the following tick.
                                 ASSERT_TRUE(File::create_directory(settings));
                                 ASSERT_TRUE(Access::periodic(server));
                                 auto first = Access::pending_save(server);
                                 ASSERT_TRUE(first);
                                 auto blocked = first->get();
                                 ASSERT_FALSE(blocked);
                                 ASSERT_TRUE(File::remove_all(settings));
                                 auto reported = Access::periodic(server);
                                 ASSERT_FALSE(reported);
                                 EXPECT_EQ(reported.error().what(), blocked.error().what());

                                 ASSERT_TRUE(File::create_directory(index));
                                 auto clock = server.universe_clock();
                                 clock->stop();
                                 clock->set_time(10);
                                 auto started = Access::periodic(server);
                                 ASSERT_TRUE(started) << started.error().what();
                                 clock->set_time(20);
                                 // Wait without consuming the universe loop's outstanding diagnostic.
                                 auto write = Access::pending_save(server);
                                 ASSERT_TRUE(write);
                                 auto failure = write->get();
                                 ASSERT_FALSE(failure);
                                 auto periodic = VersionedJson::read_file(settings);
                                 ASSERT_TRUE(periodic) << periodic.error().what();
                                 EXPECT_EQ(periodic->content.get<double>("time"), 10.0);

                                 ASSERT_TRUE(File::remove_all(index));
                                 auto closed = server.close();
                                 ASSERT_FALSE(closed);
                                 EXPECT_EQ(closed.error().what(), failure.error().what());
                                 auto finalSettings = VersionedJson::read_file(settings);
                                 ASSERT_TRUE(finalSettings) << finalSettings.error().what();
                                 EXPECT_EQ(finalSettings->content.get<double>("time"), 20.0);
                                 auto finalIndex = VersionedJson::read_file(index);
                                 ASSERT_TRUE(finalIndex) << finalIndex.error().what();
                                 EXPECT_EQ(finalIndex->content, Json(JsonObject{}));
                             });

void attach_guest_replica(Root& root, WorldServerThread& thread, ConnectionId guest, Vec2F position,
                          EntityId id, std::shared_ptr<Entity>& replica) {
    auto factory = root.content().get<PlayerFactory>();
    ASSERT_TRUE(factory) << factory.error().what();
    auto player = (*factory)->create();
    ASSERT_TRUE(player) << player.error().what();
    ASSERT_TRUE((*player)->finalize_creation());
    ASSERT_TRUE((*player)->move_to(position));
    auto store = (*player)->net_store({});
    ASSERT_TRUE(store) << store.error().what();
    auto state = (*player)->write_net_state(0, {});
    ASSERT_TRUE(state) << state.error().what();
    auto create = std::make_shared<EntityCreatePacket>(EntityType::Player, std::move(*store),
                                                       std::move(state->first), id);
    auto attached = thread.execute_action(
        [&](WorldServerThread&, WorldServer& world) -> std::expected<void, StarException> {
            if (auto received =
                    world.handle_incoming_packets(guest,
                                                  {std::make_shared<WorldStartAcknowledgePacket>(),
                                                   create});
                !received)
                return received;
            replica = world.entity(id);
            return world.set_property("shipDeparture", Json(42));
        });
    ASSERT_TRUE(attached) << attached.error().what();
}

const GameTestRegistration SHIP_OWNER_DEPARTURE(
    "ContextSession", "ShipOwnerExportsLiveWorldBeforeGuestDetaches", [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        Uuid ownerId(root.random());
        auto owner = connect_local_peer(server, ownerId, "Owner");
        auto guest = connect_local_peer(server, Uuid(root.random()), "Guest");
        ASSERT_TRUE(owner) << owner.error().what();
        ASSERT_TRUE(guest) << guest.error().what();
        auto context = Access::context(server, owner->id);
        auto ship = Access::create_world(server, ClientShipWorldId(ownerId));
        ASSERT_TRUE(ship && *ship);
        auto& thread = **ship;
        Vec2F const position{1024, 1024};
        ASSERT_EQ(thread.add_client(guest->id, SpawnTargetPosition(position), true), true);
        Access::context(server, guest->id)->set_player_world(*ship);
        auto id = connection_entity_space(guest->id).value().first;
        std::shared_ptr<Entity> replica;
        ASSERT_NO_FATAL_FAILURE(
            attach_guest_replica(root, thread, guest->id, position, id, replica));
        ASSERT_TRUE(replica);
        auto disconnected = Access::disconnect(server, owner->id);
        ASSERT_TRUE(disconnected) << disconnected.error().what();
        ASSERT_TRUE(thread.is_joined());
        ASSERT_FALSE(thread.server_error_occurred());
        EXPECT_FALSE(Access::context(server, owner->id));
        ASSERT_TRUE(Access::retire_worlds(server));
        EXPECT_TRUE(thread.has_client(guest->id));
        EXPECT_TRUE(replica->in_world());
        EXPECT_TRUE(replica->is_slave());

        auto restored = WorldServer::create(root, context->ship_chunks());
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ((*restored)->get_property("shipDeparture"), Json(42));
        EXPECT_FALSE((*restored)->entity(id));
        ASSERT_TRUE((*restored)->close());

        auto final = thread.remove_client(guest->id);
        ASSERT_TRUE(final) << final.error().what();
        ASSERT_FALSE(final->empty());
        EXPECT_TRUE(as<WorldStopPacket>(final->back()));
        EXPECT_FALSE(replica->in_world());
        Access::context(server, guest->id)->clear_player_world();
        ASSERT_TRUE(Access::retire_worlds(server));
        EXPECT_TRUE(thread.snapshot().roster->registered.empty());
        EXPECT_FALSE(thread.server_error_occurred());
    });

const GameTestRegistration STALE_CONTEXT_STORAGE(
    "ContextSession", "SameUuidReplacementFencesOldSavesAndStoppedShip", [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create temporary universe storage"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            auto removed = File::remove_all(*directory);
            fixture.check(bool(removed),
                          removed ? "remove temporary universe storage" : removed.error().what());
        });
        auto universe = UniverseServer::create(fixture.root(), *directory);
        if (!fixture.check(bool(universe),
                           universe ? "create local universe" : universe.error().what()))
            return;
        auto close = make_scope_exit([&] {
            auto closed = (*universe)->close();
            fixture.check(bool(closed), closed ? "close local universe" : closed.error().what());
        });
        auto& server = **universe;
        Uuid uuid(fixture.root().random());
        auto oldPeer = connect_local_peer(server, uuid);
        if (!fixture.check(bool(oldPeer), oldPeer ? "connect old session" : oldPeer.error().what()))
            return;
        // Local login grants administrator permission but leaves the active flag off.
        auto granted = server.set_admin(oldPeer->id, true);
        if (!fixture.check(bool(granted),
                           granted ? "enable admin on the old session" : granted.error().what()))
            return;
        auto candidate = Access::context(server, oldPeer->id);
        if (!fixture.check(candidate && candidate->is_admin(),
                           "capture the old administrator session"))
            return;
        WorldId shipId = ClientShipWorldId(uuid);
        auto oldShip = Access::create_world(server, shipId);
        if (!fixture.check(oldShip && *oldShip, oldShip ? "create the old session's real ship world"
                                                        : oldShip.error().what()) ||
            !fixture.check(!candidate->ship_chunks().empty(),
                           "capture the old session's ship chunks"))
            return;

        // The real administrator takeover retires the old connection while this
        // storage pass still owns a candidate captured from the previous session.
        auto replacement = connect_local_peer(server, uuid);
        if (!fixture.check(bool(replacement),
                           replacement ? "replace the old session" : replacement.error().what()))
            return;
        auto current = Access::context(server, replacement->id);
        if (!fixture.check(current && current != candidate && current->can_become_admin(),
                           "the same UUID has a new context with local takeover permission"))
            return;
        fixture.check(!Access::context(server, oldPeer->id), "the old registration is removed");
        auto routedWorld = Access::get_world(server, shipId);
        fixture.check(routedWorld && !*routedWorld, routedWorld
                                                        ? "the stopped world is no longer routed"
                                                        : routedWorld.error().what());
        auto retiredWorlds = Access::retire_worlds(server);
        if (!fixture.check(bool(retiredWorlds), retiredWorlds ? "retire the stopped world"
                                                              : retiredWorlds.error().what()))
            return;
        fixture.check(current->ship_chunks().empty(),
                      "idle retirement does not publish old chunks to the replacement");

        auto filename = File::relative_to(*directory, uuid.hex() + ".clientcontext");
        auto oldFinal = VersionedJson::read_file(filename);
        if (!fixture.check(bool(oldFinal),
                           oldFinal ? "read the old final save" : oldFinal.error().what()))
            return;
        auto oldAdmin = oldFinal->content.get<bool>("isAdmin");
        fixture.check(oldAdmin && *oldAdmin, "the old final save records administrator state");
        auto changed = server.set_admin(replacement->id, false);
        if (!fixture.check(bool(changed), changed ? "change the replacement's admin state"
                                                  : changed.error().what()))
            return;
        auto synced = Access::periodic(server);
        if (!fixture.check(bool(synced), synced ? "save the replacement in the periodic pass"
                                                : synced.error().what()))
            return;
        auto stale = Access::sync_candidate(server, candidate);
        if (!fixture.check(bool(stale),
                           stale ? "resume the stale storage candidate" : stale.error().what()))
            return;
        auto saved = VersionedJson::read_file(filename);
        if (!fixture.check(bool(saved), saved ? "read the replacement save" : saved.error().what()))
            return;
        auto currentAdmin = saved->content.get<bool>("isAdmin");
        fixture.check(currentAdmin && !*currentAdmin,
                      "the stale candidate does not overwrite the replacement save");
        auto oldRevive = oldFinal->content.get("reviveWarp");
        auto currentRevive = saved->content.get("reviveWarp");
        fixture.check(oldRevive && currentRevive && *oldRevive == *currentRevive,
                      "the replacement loaded the previous session's final revive position");
    });

std::expected<Json, StarException> team_request(JsonRpcHandlers const& handlers,
                                                String const& method, JsonObject args) {
    auto handler = handlers.get(method);
    if (!handler)
        return std::unexpected(std::move(handler.error()));
    return handler->get()(Json(std::move(args)));
}

void form_party(TeamManager& manager, ServerClientContext& leader, ServerClientContext& wing) {
    auto leaderUuid = leader.player_uuid();
    auto wingUuid = wing.player_uuid();
    auto leaderHandlers = manager.authenticated_rpc_handlers(leaderUuid);
    auto wingHandlers = manager.authenticated_rpc_handlers(wingUuid);
    auto invited = team_request(leaderHandlers, "team.invite",
                                {{"inviterUuid", leaderUuid.hex()},
                                 {"inviterName", leader.player_name()},
                                 {"inviteeName", wing.player_name()}});
    ASSERT_TRUE(invited) << invited.error().what();
    ASSERT_TRUE(invited->is_type(Json::Type::Array));
    auto polled =
        team_request(wingHandlers, "team.pollInvitation", {{"playerUuid", wingUuid.hex()}});
    ASSERT_TRUE(polled) << polled.error().what();
    EXPECT_EQ(polled->get<String>("inviterUuid"), leaderUuid.hex());
    auto accepted =
        team_request(wingHandlers, "team.acceptInvitation",
                     {{"inviterUuid", leaderUuid.hex()}, {"inviteeUuid", wingUuid.hex()}});
    ASSERT_TRUE(accepted) << accepted.error().what();
    ASSERT_TRUE(accepted->is_null());
}

const GameTestRegistration
    TEAM_SYNC("UniverseServerTest", "SynchronizesPartyChatAndPvpTeams", [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });

        Uuid leaderUuid(root.random()), wingUuid(root.random()), soloUuid(root.random());
        auto wing = connect_local_peer(server, wingUuid, "Team Sync Wing");
        ASSERT_TRUE(wing) << wing.error().what();
        auto leader = connect_local_peer(server, leaderUuid, "Team Sync Leader");
        ASSERT_TRUE(leader) << leader.error().what();
        auto solo = connect_local_peer(server, soloUuid, "Team Sync Solo");
        ASSERT_TRUE(solo) << solo.error().what();
        auto leaderContext = Access::context(server, leader->id);
        auto wingContext = Access::context(server, wing->id);
        auto soloContext = Access::context(server, solo->id);
        ASSERT_TRUE(leaderContext && wingContext && soloContext);

        auto worldChannel = print_world_id(leaderContext->player_world_id());
        ASSERT_TRUE(worldChannel) << worldChannel.error().what();
        auto& chat = Access::chat(server);
        auto const clients = std::array{leader->id, wing->id, solo->id};
        for (auto id : clients) {
            ASSERT_TRUE(server.set_pvp(id, true));
            ASSERT_TRUE(chat.join_channel(id, *worldChannel));
            ASSERT_TRUE(chat.join_channel(id, "stale channel"));
            ASSERT_TRUE(chat.pull_pending_messages(id));  // Drain connection notices.
        }
        ASSERT_TRUE(Access::sync_teams(server));
        EXPECT_EQ(leaderContext->team(),
                  EntityDamageTeam(TeamType::PVP, solo_pvp_team(leader->id)));

        // The invitation uses the name directory published by the server update.
        auto& manager = Access::team_manager(server);
        ASSERT_NO_FATAL_FAILURE(form_party(manager, *leaderContext, *wingContext));
        auto team = manager.get_team(leaderUuid);
        ASSERT_TRUE(team);
        auto teamChannel = team->hex();
        ASSERT_TRUE(chat.join_channel(solo->id, teamChannel));  // Stale party subscription.

        ASSERT_TRUE(Access::sync_teams(server));
        auto teamNumber = manager.get_pvp_team(leaderUuid);
        EXPECT_NE(teamNumber, 0);
        EXPECT_EQ(leaderContext->team(), EntityDamageTeam(TeamType::PVP, teamNumber));
        EXPECT_EQ(wingContext->team(), EntityDamageTeam(TeamType::PVP, teamNumber));
        EXPECT_EQ(soloContext->team(), EntityDamageTeam(TeamType::PVP, solo_pvp_team(solo->id)));

        // Lua uses truthiness, not the old native helper's optional default of true.
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua) << lua.error().what();
        auto callbacks = lua_bindings::make_universe_server_callbacks(root, server);
        ASSERT_TRUE(callbacks && lua->set_callbacks("universe", *callbacks));
        ASSERT_TRUE(lua->invoke_path<void>("universe.setPvp", wing->id));
        EXPECT_EQ(wingContext->team(), EntityDamageTeam(TeamType::Friendly));
        ASSERT_TRUE(lua->invoke_path<void>("universe.setPvp", wing->id, 0));
        EXPECT_EQ(wingContext->team(), EntityDamageTeam(TeamType::PVP, teamNumber));
        ASSERT_TRUE(lua->invoke_path<void>("universe.setPvp", wing->id, LUA_NIL));
        for (int tick = 0; tick != 4; ++tick)
            ASSERT_TRUE(Access::sync_teams(server));
        EXPECT_EQ(wingContext->team(), EntityDamageTeam(TeamType::Friendly));
        for (auto id : {leader->id, wing->id})
            EXPECT_TRUE(std::ranges::is_permutation(chat.client_channels(id),
                                                    StringList{*worldChannel, teamChannel}));
        EXPECT_EQ(chat.client_channels(solo->id), StringList{*worldChannel});
        ASSERT_TRUE(Access::send_chat(server, leader->id, "party only", ChatSendMode::Party));
        for (auto id : {leader->id, wing->id}) {
            auto messages = chat.pull_pending_messages(id);
            ASSERT_TRUE(messages) << messages.error().what();
            ASSERT_EQ(messages->size(), 1u);
            EXPECT_EQ(messages->front().text, "party only");
            EXPECT_EQ(messages->front().context.mode, MessageContext::Party);
            EXPECT_EQ(messages->front().context.channelName, teamChannel);
        }
        auto soloMessages = chat.pull_pending_messages(solo->id);
        ASSERT_TRUE(soloMessages) << soloMessages.error().what();
        EXPECT_TRUE(soloMessages->empty());

        auto removed =
            team_request(manager.authenticated_rpc_handlers(wingUuid), "team.removeFromTeam",
                         {{"playerUuid", wingUuid.hex()}, {"teamUuid", teamChannel}});
        ASSERT_TRUE(removed) << removed.error().what();
        ASSERT_TRUE(removed->is_null());
        ASSERT_TRUE(Access::sync_teams(server));
        EXPECT_EQ(leaderContext->team(),
                  EntityDamageTeam(TeamType::PVP, solo_pvp_team(leader->id)));
        EXPECT_EQ(wingContext->team(), EntityDamageTeam(TeamType::Friendly));
        for (auto id : clients)
            EXPECT_EQ(chat.client_channels(id), StringList{*worldChannel});
        ASSERT_TRUE(Access::send_chat(server, leader->id, "local fallback", ChatSendMode::Party));
        soloMessages = chat.pull_pending_messages(solo->id);
        ASSERT_TRUE(soloMessages) << soloMessages.error().what();
        ASSERT_EQ(soloMessages->size(), 1u);
        EXPECT_EQ(soloMessages->front().text, "local fallback");
        EXPECT_EQ(soloMessages->front().context.mode, MessageContext::Local);
        EXPECT_EQ(soloMessages->front().context.channelName, *worldChannel);
    });

const GameTestRegistration SERVER_CHAT_HOOKS(
    "UniverseServerTest", "ChatHooksChainLiteralEditsAndFenceReusedConnections",
    [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto assets = write_test_assets(overlay, {{"universe_server.config.patch", R"([
                {"op":"add","path":"/scriptContexts","value":{
                    "zLast":["/last.lua"],"mMiddle":["/middle.lua"],"aFirst":["/first.lua"]
                }}
            ])"},
                                                  {"first.lua", R"lua(
                function chatMessage(id, text, mode, data)
                  assert(universe.isConnectedClient(id))
                  if text == "edit" then
                    assert(mode == "Local" and data.input == 7)
                    return {message = universe.clientNick(id), sendMode = "Broadcast",
                            data = {first = true}}
                  elseif text == "cancel" then
                    return {discard = true}
                  elseif text == "stale" then
                    universe.adminBroadcast("stale hook fired")
                  elseif text == "literal" then
                    return {message = "/nick not-a-command"}
                  elseif text == "narrow" then
                    return {sendMode = "Local"}
                  elseif text == "team" then
                    return {sendMode = "Party"}
                  elseif text == "observe" then
                    data.input = 100
                    universe.adminWhisper(id, "observed")
                  elseif text == "bad mode" then
                    return {message = "partial", sendMode = "Whisper"}
                  elseif text == "bad data" then
                    return {message = "partial", sendMode = "Local", data = {1, 2}}
                  elseif text == "bad text" then
                    return {message = string.char(255)}
                  elseif text == "bad result" then
                    return false
                  end
                end
            )lua"},
                                                  {"middle.lua", R"lua(
                function chatMessage(id, text)
                  if text == "fault" then
                    universe.adminWhisper(id, "before fault")
                    error("isolated chat failure")
                  end
                  if text == "after" then return {discard = true} end
                  if text == "cancel" then universe.adminBroadcast("missed cancellation") end
                end
            )lua"},
                                                  {"last.lua", R"lua(
                function chatMessage(id, text, mode, data)
                  if text == "Alpha" and mode == "Broadcast" and data.first and not data.input then
                    data.last = id
                    return {message = "complete", data = data}
                  elseif text == "fault" or text == "after" then
                    return {message = text .. "!"}
                  elseif text:sub(1, 1) == "/" and text ~= "/nick not-a-command" then
                    return {message = "literal: " .. text}
                  end
                end
            )lua"}});
        ASSERT_TRUE(assets) << assets.error().what();
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        Access::use_two_client_ids(server);
        auto uuid = Uuid((*root)->random());
        auto sender = connect_local_peer(server, uuid, "Alpha");
        auto other = connect_local_peer(server, Uuid((*root)->random()), "Beta");
        ASSERT_TRUE(sender && other);
        auto& chat = Access::chat(server);
        auto id = sender->id;
        ASSERT_TRUE(Access::sync_teams(server));
        auto world = print_world_id(Access::context(server, id)->player_world_id());
        ASSERT_TRUE(world);
        // These peers have completed login but not warp; only the sender joins this world.
        ASSERT_TRUE(chat.join_channel(id, *world));
        ASSERT_TRUE(chat.pull_pending_messages(id));
        ASSERT_TRUE(chat.pull_pending_messages(other->id));
        auto send = [&](String text, ChatSendMode mode = ChatSendMode::Broadcast,
                        JsonObject data = {}) {
            return Access::send_chat(server, id, std::move(text), mode, std::move(data));
        };
        auto expect = [&](ConnectionId recipient, String const& text, MessageContext::Mode mode,
                          JsonObject const& data = {}) {
            SCOPED_TRACE(text.utf8());
            auto messages = chat.pull_pending_messages(recipient);
            ASSERT_TRUE(messages);
            ASSERT_EQ(messages->size(), 1u);
            auto const& message = messages->front();
            EXPECT_EQ(message.text, text);
            EXPECT_EQ(message.context.mode, mode);
            EXPECT_EQ(message.data, data);
            if (mode != MessageContext::CommandResult)
                EXPECT_EQ(message.fromConnection, id);
        };
        auto empty = [&](ConnectionId recipient) {
            auto messages = chat.pull_pending_messages(recipient);
            ASSERT_TRUE(messages);
            EXPECT_TRUE(messages->empty());
        };

        ASSERT_TRUE(send("edit", ChatSendMode::Local, {{"input", 7}}));
        for (auto target : {id, other->id})
            expect(target, "complete", MessageContext::Broadcast, {{"first", true}, {"last", id}});
        ASSERT_TRUE(send("cancel"));
        empty(id);
        empty(other->id);
        for (auto const& text : StringList{"narrow", "team"}) {
            ASSERT_TRUE(send(text));
            expect(id, text, MessageContext::Local);
            empty(other->id);
        }
        ASSERT_TRUE(send("observe", ChatSendMode::Broadcast, {{"input", 1}}));
        auto observed = chat.pull_pending_messages(id);
        ASSERT_TRUE(observed);
        ASSERT_EQ(observed->size(), 2u);
        EXPECT_EQ(observed->front().text, "observed");
        expect(other->id, "observe", MessageContext::Broadcast, {{"input", 1}});
        for (auto const& text : StringList{"bad mode", "bad data", "bad text", "bad result"}) {
            ASSERT_TRUE(send(text));
            expect(id, text, MessageContext::Broadcast);
            expect(other->id, text, MessageContext::Broadcast);
        }
        ASSERT_TRUE(send("literal"));
        for (auto target : {id, other->id})
            expect(target, "/nick not-a-command", MessageContext::Broadcast);
        EXPECT_EQ(chat.connection_nick(id), String("Alpha"));
        ASSERT_TRUE(send("//nick escaped"));
        for (auto target : {id, other->id})
            expect(target, "literal: /nick escaped", MessageContext::Broadcast);
        ASSERT_TRUE(send("/nick renamed"));
        expect(id, "Nick changed to renamed", MessageContext::CommandResult);
        empty(other->id);
        EXPECT_EQ(chat.connection_nick(id), String("renamed"));
        ASSERT_NO_FATAL_FAILURE(form_party(Access::team_manager(server),
                                           *Access::context(server, id),
                                           *Access::context(server, other->id)));
        ASSERT_TRUE(Access::sync_teams(server));
        ASSERT_TRUE(send("team"));
        for (auto target : {id, other->id})
            expect(target, "team", MessageContext::Party);
        ASSERT_TRUE(send("fault"));
        auto fault = chat.pull_pending_messages(id);
        ASSERT_TRUE(fault);
        ASSERT_EQ(fault->size(), 2u);
        EXPECT_EQ(fault->front().text, "before fault");
        EXPECT_EQ(fault->back().text, "fault!");
        expect(other->id, "fault!", MessageContext::Broadcast);

        ASSERT_TRUE(Access::queue_chat(server, id, "stale", ChatSendMode::Broadcast));
        auto retired = Access::context(server, id);
        ASSERT_TRUE(Access::disconnect(server, id));
        auto replacement = connect_local_peer(server, uuid, "New");
        ASSERT_TRUE(replacement) << replacement.error().what();
        ASSERT_EQ(replacement->id, id);
        ASSERT_NE(Access::context(server, id), retired);
        ASSERT_TRUE(chat.pull_pending_messages(other->id));
        ASSERT_TRUE(send("after"));
        for (auto target : {id, other->id})
            expect(target, "after!", MessageContext::Broadcast);

        ASSERT_TRUE(File::write_file(String("function init() end"),
                                     File::relative_to(overlay, "last.lua")));
        ASSERT_TRUE((*root)->hot_reload());
        ASSERT_TRUE(send("after"));
        empty(id);
        empty(other->id);
        ASSERT_TRUE(send("fault"));
        ASSERT_TRUE(chat.pull_pending_messages(id));
        expect(other->id, "fault", MessageContext::Broadcast);
    });

const GameTestRegistration RETIRED_CONTEXT_RETRY(
    "ContextSession", "FailedContextWriteKeepsRetiredSessionForRetry", [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create temporary universe storage"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            auto removed = File::remove_all(*directory);
            fixture.check(bool(removed),
                          removed ? "remove temporary universe storage" : removed.error().what());
        });
        auto universe = UniverseServer::create(fixture.root(), *directory);
        if (!fixture.check(bool(universe),
                           universe ? "create local universe" : universe.error().what()))
            return;
        auto close = make_scope_exit([&] {
            auto closed = (*universe)->close();
            fixture.check(bool(closed), closed ? "close local universe" : closed.error().what());
        });
        auto& server = **universe;
        Uuid uuid(fixture.root().random());
        auto peer = connect_local_peer(server, uuid);
        if (!fixture.check(bool(peer), peer ? "connect context session" : peer.error().what()))
            return;
        auto filename = File::relative_to(*directory, uuid.hex() + ".clientcontext");
        auto blocked = File::create_directory(
            filename);  // Fail the real atomic replacement deterministically.
        if (!fixture.check(bool(blocked),
                           blocked ? "obstruct the final save path" : blocked.error().what()))
            return;
        auto unblock = make_scope_exit([&] {
            auto removed = File::remove_all(filename);
            fixture.check(bool(removed),
                          removed ? "remove the save obstruction" : removed.error().what());
        });
        if (!fixture.check(!Access::disconnect(server, peer->id),
                           "the final save reports the obstruction"))
            return;
        auto retired = Access::context(server, peer->id);
        if (!fixture.check(bool(retired), "keep the retired context registered for retry"))
            return;
        auto periodic = Access::periodic(server);
        if (!fixture.check(bool(periodic), periodic ? "the active pass skips retired candidates"
                                                    : periodic.error().what()))
            return;
        fixture.check(!VersionedJson::read_file(filename),
                      "there is still no published context file");
        auto removed = File::remove_all(filename);
        if (!fixture.check(bool(removed),
                           removed ? "unblock the final save path" : removed.error().what()))
            return;
        unblock.release();

        auto retried = Access::reap(server);
        if (!fixture.check(bool(retried),
                           retried ? "retry the retired context save" : retried.error().what()))
            return;
        fixture.check(!Access::context(server, peer->id),
                      "the successful retry removes the old registration");
        auto saved = VersionedJson::read_file(filename);
        if (!fixture.check(bool(saved),
                           saved ? "read the retried final save" : saved.error().what()))
            return;
        auto expected = retired->store_server_data();
        fixture.check(expected && saved->content == *expected,
                      expected ? "the retry writes the retained context data unchanged"
                               : expected.error().what());
    });

const GameTestRegistration PENDING_DISCONNECTION_RETRY(
    "ContextSession", "FailedDisconnectPreservesUnvisitedSessionAndReason", [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] {
            auto closed = server.close();
            EXPECT_TRUE(closed) << closed.error().what();
        });
        Access::use_two_client_ids(server);

        auto left = connect_local_peer(server, Uuid(root.random()), "Pending Left");
        ASSERT_TRUE(left) << left.error().what();
        auto right = connect_local_peer(server, Uuid(root.random()), "Pending Right");
        ASSERT_TRUE(right) << right.error().what();
        auto before = server.query_players(255);
        ASSERT_TRUE(before) << before.error().what();
        ASSERT_EQ(before->size(), 2u);
        ASSERT_TRUE(Access::chat(server).broadcast(left->id, "/nick Pending Right"));
        auto renamed = server.query_players(1);
        ASSERT_TRUE(renamed) << renamed.error().what();
        ASSERT_EQ(renamed->size(), 1u);
        EXPECT_EQ(renamed->front().first, "Pending Right_");
        EXPECT_EQ(renamed->front().second, before->front().second);

        String const leftReason = "Left requested disconnect";
        String const rightReason = "Right requested disconnect";
        ASSERT_TRUE(server.disconnect_client(left->id, leftReason));
        ASSERT_TRUE(server.disconnect_client(right->id, rightReason));
        // Fail the first attempted session independently of the hash-table order.
        auto order = Access::pending_disconnect_order(server);
        ASSERT_EQ(order.size(), 2u);
        bool const leftFirst = order.front() == left->id;
        auto& first = leftFirst ? *left : *right;
        auto& second = leftFirst ? *right : *left;
        auto firstContext = Access::context(server, first.id);
        auto secondContext = Access::context(server, second.id);
        ASSERT_TRUE(firstContext && secondContext);
        auto filename =
            File::relative_to(*directory, firstContext->player_uuid().hex() + ".clientcontext");
        auto blocked = File::create_directory(filename);
        ASSERT_TRUE(blocked) << blocked.error().what();
        auto unblock = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(filename)); });

        auto failed = Access::reap(server);
        ASSERT_FALSE(failed);
        EXPECT_EQ(Access::context(server, first.id), firstContext);
        EXPECT_EQ(Access::context(server, second.id), secondContext);
        EXPECT_TRUE(second.connection.is_open());
        // The failed save retains the retired context, not an online player.
        auto online = server.query_players(255);
        ASSERT_TRUE(online) << online.error().what();
        ASSERT_EQ(online->size(), 1u);
        EXPECT_EQ(online->front().first, leftFirst ? before->back().first : renamed->front().first);
        EXPECT_EQ(online->front().second, secondContext->creation_time());

        auto removed = File::remove_all(filename);
        ASSERT_TRUE(removed) << removed.error().what();
        unblock.release();
        auto retried = Access::reap(server);
        ASSERT_TRUE(retried) << retried.error().what();
        EXPECT_FALSE(Access::context(server, first.id));
        EXPECT_FALSE(Access::context(server, second.id));
        EXPECT_TRUE(VersionedJson::read_file(filename));
        auto offline = server.query_players(255);
        ASSERT_TRUE(offline) << offline.error().what();
        EXPECT_TRUE(offline->empty());

        // The synchronous send has populated the local pipe. receive_any() could
        // return on an older decoded handshake packet without draining that pipe.
        auto received = second.connection.receive();
        ASSERT_TRUE(received) << received.error().what();
        auto packets = second.connection.pull();
        ASSERT_TRUE(packets) << packets.error().what();
        StringList reasons;
        for (auto const& packet : *packets) {
            if (auto disconnected = as<ServerDisconnectPacket>(packet))
                reasons.push_back(disconnected->reason);
        }
        EXPECT_EQ(reasons, StringList{leftFirst ? rightReason : leftReason});

        auto replacement = connect_local_peer(server, Uuid(root.random()), "Pending Replacement");
        ASSERT_TRUE(replacement) << replacement.error().what();
        EXPECT_EQ(replacement->id, left->id);  // The two-slot ID space has wrapped.
        auto replacementContext = Access::context(server, replacement->id);
        ASSERT_TRUE(replacementContext);
        EXPECT_NE(replacementContext, replacement->id == first.id ? firstContext : secondContext);
        ASSERT_TRUE(Access::reap(server));
        EXPECT_EQ(Access::context(server, replacement->id), replacementContext);
        auto current = server.query_players(255);
        ASSERT_TRUE(current) << current.error().what();
        ASSERT_EQ(current->size(), 1u);
        EXPECT_EQ(current->front().first, "Pending Replacement");
        EXPECT_EQ(current->front().second, replacementContext->creation_time());
        EXPECT_EQ(before->front().first, "Pending Left");
        EXPECT_EQ(before->front().second,
                  (leftFirst ? firstContext : secondContext)->creation_time());
        EXPECT_EQ(before->back().first, "Pending Right");
        EXPECT_EQ(before->back().second,
                  (leftFirst ? secondContext : firstContext)->creation_time());
    });

const GameTestRegistration SUB_WORLD_FAILURE_DISCONNECT(
    "ContextSession", "BadSubWorldDisconnectsOnlyItsTransportWhileOtherRoutesProgress",
    [](GameTest& fixture) {
        using Access = UniverseServerPersistenceTestAccess;
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        Access::use_two_client_ids(server);
        Uuid ownerUuid(root.random());
        auto owner = connect_local_peer(server, ownerUuid, "Ship owner");
        auto guest = connect_local_peer(server, Uuid(root.random()), "Subworld guest");
        ASSERT_TRUE(owner) << owner.error().what();
        ASSERT_TRUE(guest) << guest.error().what();
        auto ship = Access::create_world(server, ClientShipWorldId(ownerUuid));
        ASSERT_TRUE(ship && *ship);
        auto& thread = **ship;
        ASSERT_TRUE(thread.stop());
        thread.set_pause(std::make_shared<std::atomic<bool>>(true));
        auto spawn = SpawnTargetPosition(Vec2F{1024, 1024});
        auto route = main_to_sub_world_connection_id(guest->id);
        constexpr auto SUB = MIN_CLIENT_SUB_WORLD_ID;
        ASSERT_EQ(thread.add_client(owner->id, spawn, true), true);
        Access::context(server, owner->id)->set_player_world(*ship);
        ASSERT_EQ(thread.add_client(route, spawn, true, false, {}, SUB), true);
        Access::context(server, guest->id)->set_sub_world(SUB, *ship);
        // A third, already retired transport must not abort the live send pass.
        ASSERT_EQ(thread.add_client(MAX_CLIENT_CONNECTION_ID, spawn, true), true);
        auto retired =
            make_scope_exit([&] { EXPECT_TRUE(thread.remove_client(MAX_CLIENT_CONNECTION_ID)); });
        auto ack = std::make_shared<WorldStartAcknowledgePacket>();
        auto otherId = connection_entity_space(owner->id).value().first;
        auto bad = std::make_shared<EntityCreatePacket>(EntityType::Player, ByteArray{},
                                                        ByteArray{}, otherId);
        ASSERT_TRUE(
            Access::
                receive_batch(server, guest->id,
                              std::make_shared<
                                  ClientSubWorldPackets>(SUB,
                                                         List<std::shared_ptr<
                                                             Packet>>{ack,
                                                                      std::make_shared<PingPacket>(
                                                                          11),
                                                                      bad,
                                                                      std::make_shared<PingPacket>(
                                                                          12)})));
        thread.push_incoming_packets(owner->id, {ack, std::make_shared<PingPacket>(21)});
        ASSERT_TRUE(owner->connection.receive());
        ASSERT_TRUE(owner->connection.pull());
        ASSERT_TRUE(thread.start());
        ASSERT_EQ(owner->connection.receive_any(5000), true);
        ASSERT_TRUE(thread.stop());
        ASSERT_FALSE(thread.server_error_occurred());
        EXPECT_EQ(thread.snapshot().roster->detached, List<ConnectionId>{route});
        auto packets = owner->connection.pull();
        ASSERT_TRUE(packets);
        EXPECT_TRUE(std::ranges::any_of(*packets, [](auto const& packet) {
            auto pong = as<PongPacket>(packet);
            return pong && pong->time == 21;
        }));
        ASSERT_TRUE(Access::kick_errored_players(server));
        EXPECT_EQ(Access::pending_disconnect_order(server), List<ConnectionId>{guest->id});
        ASSERT_TRUE(Access::reap(server));
        EXPECT_FALSE(Access::context(server, guest->id));
        EXPECT_TRUE(Access::context(server, owner->id));
        EXPECT_TRUE(owner->connection.is_open());
        EXPECT_TRUE(thread.has_client(owner->id));
        EXPECT_FALSE(thread.has_client(route));
        ASSERT_TRUE(guest->connection.receive());
        auto final = guest->connection.pull();
        ASSERT_TRUE(final);
        List<std::int64_t> replies;
        bool stopped = false;
        bool disconnected = false;
        for (auto const& packet : *final) {
            if (auto group = as<ClientSubWorldPackets>(packet); group && group->subWorldId == SUB) {
                EXPECT_FALSE(disconnected);
                for (auto const& message : group->packets) {
                    if (auto pong = as<PongPacket>(message))
                        replies.push_back(pong->time);
                    if (as<WorldStopPacket>(message)) {
                        EXPECT_FALSE(stopped);
                        stopped = true;
                    }
                }
            } else if (as<ServerDisconnectPacket>(packet)) {
                EXPECT_TRUE(stopped);
                disconnected = true;
            }
        }
        EXPECT_EQ(replies, List<std::int64_t>{11});
        EXPECT_TRUE(disconnected);
    });

const GameTestRegistration SUB_WORLD_HANDLES(
    "ContextSession", "NullAndClearEraseOnlyTheSelectedSubWorld", [](GameTest& fixture) {
        auto created = create_context(fixture);
        ASSERT_TRUE(created) << created.error().what();
        auto& context = **created;
        context.set_sub_world(17, {});
        EXPECT_FALSE(context.has_sub_world(17));
        EXPECT_FALSE(context.sub_world(17));
        EXPECT_TRUE(context.sub_worlds().empty());

        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto thread = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
        ASSERT_TRUE(thread) << thread.error().what();
        context.set_sub_world(17, *thread);
        context.set_sub_world(18, *thread);
        EXPECT_EQ(context.sub_world(17), *thread);
        context.set_sub_world(17, {});
        EXPECT_FALSE(context.has_sub_world(17));
        EXPECT_EQ(context.sub_worlds(), List<ClientSubWorldId>{18});
        context.clear_sub_world(18);
        context.clear_sub_world(18);
        EXPECT_FALSE(context.sub_world(18));
        EXPECT_TRUE(context.sub_worlds().empty());
        EXPECT_TRUE((*thread)->close());
    });

const GameTestRegistration WORLD_THREAD_STOP_WAIT(
    "ContextSession", "WorldThreadStopInterruptsCadenceAndRetainsClient", [](GameTest& fixture) {
        using namespace std::chrono;
        using namespace std::chrono_literals;
        auto& root = fixture.root();
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto measureConfig = (*assets)->json("/universe_server.config:updateMeasureWindow");
        ASSERT_TRUE(measureConfig) << measureConfig.error().what();
        auto window = measureConfig->as<double>();
        ASSERT_TRUE(window) << window.error().what();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto& timing = root.timing();
        auto const previousStep = timing.server_time_step();
        auto restoreTiming = make_scope_exit([&] { timing.set_server_time_step(previousStep); });
        // One sample in the measurement window yields about 1.5 s of spare time.
        timing.set_server_time_step(static_cast<float>(*window + 1.5));
        std::atomic<unsigned> ticks{0};
        std::promise<void> firstTick;
        std::promise<void> secondTick;
        auto first = firstTick.get_future();
        auto second = secondTick.get_future();

        auto worker = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
        ASSERT_TRUE(worker) << worker.error().what();
        auto& thread = **worker;
        auto close = make_scope_exit([&] { EXPECT_TRUE(thread.close()); });
        thread.set_pause(std::make_shared<std::atomic<bool>>(true));
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        ASSERT_EQ(thread.add_client(CLIENT, SpawnTargetPosition(1024, 1024), true), true);
        thread.set_update_action(
            [&](WorldServerThread&, WorldServer&) -> std::expected<void, StarException> {
                auto tick = ++ticks;
                if (tick == 1)
                    firstTick.set_value();
                else if (tick == 2)
                    secondTick.set_value();
                return {};
            });

        ASSERT_TRUE(thread.start());
        ASSERT_EQ(first.wait_for(2s), std::future_status::ready);
        // Queue ordinary traffic without advancing the next scheduled update.
        constexpr std::int64_t PING_TIME = 42;
        thread.push_incoming_packets(CLIENT, {std::make_shared<WorldStartAcknowledgePacket>(),
                                              std::make_shared<PingPacket>(PING_TIME)});
        auto [promise, keeper] = RpcPromise<Json>::make_pair();
        ASSERT_TRUE(thread.pass_messages({{"cadenceWait", {}, std::move(keeper)}}));
        EXPECT_EQ(second.wait_for(100ms), std::future_status::timeout);
        EXPECT_EQ(promise.finished(), false);
        ASSERT_TRUE(thread.is_running());
        auto const beforeStop = steady_clock::now();
        ASSERT_TRUE(thread.stop());
        EXPECT_LT(steady_clock::now() - beforeStop, 500ms);
        EXPECT_EQ(ticks.load(), 1u);
        ASSERT_TRUE(thread.has_client(CLIENT));

        ASSERT_TRUE(thread.start());
        ASSERT_EQ(second.wait_for(2s), std::future_status::ready);
        ASSERT_TRUE(thread.stop());
        auto packets = thread.pull_outgoing_packets(CLIENT);
        EXPECT_TRUE(std::ranges::any_of(packets, [](auto const& packet) {
            auto pong = as<PongPacket>(packet);
            return pong && pong->time == PING_TIME;
        }));
    });

const GameTestRegistration UNANIMATED_CHARACTER_WARP(
    "CharacterSession", "UnanimatedWarpRejectsStaleCharacterRequests", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto client = (*universe)->client();
        auto original = client->main_player();
        auto until = [&](auto ready, std::chrono::seconds timeout = std::chrono::seconds(
                                         15)) -> std::expected<void, StarException> {
            auto const deadline = std::chrono::steady_clock::now() + timeout;
            while (!ready()) {
                if (std::chrono::steady_clock::now() >= deadline)
                    return std::unexpected(
                        StarException("Timed out waiting for the character warp"));
                if (auto tick = (*universe)->update(); !tick)
                    return tick;
            }
            return {};
        };
        ASSERT_TRUE(until([&] { return original->in_world() && !original->is_teleporting(); },
                          TestUniverse::WORLD_ENTRY_TIMEOUT));
        auto uuid = Uuid(fixture.root().random());
        auto save = original->disk_store().and_then(
            [&](Json const& data) { return data.set("uuid", uuid.hex()); });
        ASSERT_TRUE(save) << save.error().what();
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto other = (*factory)->disk_load_player(*save);
        ASSERT_TRUE(other) << other.error().what();
        ASSERT_TRUE(client->player_storage()->save_player(**other));
        auto add = client->request_character(UniverseClient::CharacterOperation::Add, uuid);
        ASSERT_TRUE(until([&] { return add.finished() == true; }));
        ASSERT_EQ(add.succeeded(), true);

        auto destination = WorldId(InstanceWorldId("outpost"));
        ASSERT_TRUE(client->warp_player(WarpToWorld(destination), false));
        auto stale = client->request_character(UniverseClient::CharacterOperation::Control, uuid);
        ASSERT_TRUE(until([&] { return stale.finished() == true; }));
        EXPECT_EQ(stale.succeeded(), false);
        EXPECT_EQ(client->main_player(), original);
        ASSERT_TRUE(until(
            [&] {
                return client->player_world() == destination && original->in_world() &&
                       !original->is_teleporting();
            },
            TestUniverse::WORLD_ENTRY_TIMEOUT));
        auto retry = client->request_character(UniverseClient::CharacterOperation::Control, uuid);
        ASSERT_TRUE(until([&] { return retry.finished() == true; }));
        EXPECT_EQ(retry.succeeded(), true);
        EXPECT_EQ(client->main_player()->uuid(), uuid);
    });
}  // namespace
