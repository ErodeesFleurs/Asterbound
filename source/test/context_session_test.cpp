import std;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.celestial_coordinate;
import star.client_context;
import star.damage_types;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.host_address;
import star.json;
import star.list;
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
import star.server_client_context;
import star.set;
import star.string;
import star.system_world;
import star.system_world_client;
import star.test_universe;
import star.thread;
import star.universe_client;
import star.universe_connection;
import star.universe_server;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.warping;
import star.world_server;
import star.world_server_thread;
import star.world_storage;
#include "gtest/gtest.h"

namespace Star {
struct UniverseServerPersistenceTestAccess {
    static auto accept(UniverseServer& server, UniverseConnection connection) {
        return server.accept_connection_(std::move(connection), {});
    }
    static auto context(UniverseServer& server, ConnectionId id) {
        std::shared_lock lock(server.clientsLock_);
        return server.clients_.value(id);
    }
    static auto create_ship(UniverseServer& server, WorldId const& id) {
        std::lock_guard main_lock(server.mainLock_);
        std::shared_lock clients_lock(server.clientsLock_);
        return server.create_world_(id);
    }
    static auto get_world(UniverseServer& server, WorldId const& id) {
        std::lock_guard main_lock(server.mainLock_);
        std::shared_lock clients_lock(server.clientsLock_);
        return server.get_world_(id);
    }
    static auto retire_worlds(UniverseServer& server) {
        return server.shutdown_inactive_worlds_();
    }
    static auto periodic(UniverseServer& server) {
        return server.do_triggered_storage_();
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
};
}  // namespace Star

using namespace Star;

namespace {
auto create_context(GameTest& fixture) {
    return ServerClientContext::create(fixture.root(), 1, {}, NetCompatibilityRules(15u),
                                       Uuid::nil(), "player", "human", true, {}, {}, {});
}

struct LocalContextPeer {
    UniverseConnection connection;
    ConnectionId id;
};

std::expected<LocalContextPeer, StarException> connect_local_peer(UniverseServer& server,
                                                                  Uuid const& uuid) {
    auto [server_socket, client_socket] = LocalPacketSocket::open_pair();
    UniverseConnection wire(std::move(client_socket));
    auto accepted =
        std::async(std::launch::async, [&server, socket = std::move(server_socket)]() mutable {
            return UniverseServerPersistenceTestAccess::accept(server, UniverseConnection(
                                                                           std::move(socket)));
        });
    auto close_failed_peer = make_scope_exit([&] {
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
    response = exchange(
        std::make_shared<ClientConnectPacket>(ByteArray{}, true, uuid, "Persistence Test", "human",
                                              WorldChunks{}, ShipUpgrades{}, true, "",
                                              JsonObject{
                                                  {"openProtocolVersion", OPEN_PROTOCOL_VERSION}}));
    if (!response)
        return std::unexpected(std::move(response.error()));
    if (auto registered = accepted.get(); !registered)
        return std::unexpected(std::move(registered.error()));
    auto success = as<ConnectSuccessPacket>(*response);
    if (!success)
        return std::unexpected(StarException("Local context login rejected"));
    return LocalContextPeer{std::move(wire), success->clientId};
}

const GameTestRegistration
    online_map("UniverseMap", "OnlineReloadRollbackAndServerPartition", [](GameTest& fixture) {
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
        auto original_id = player->uuid();
        if (!fixture.check(original_id && session && system, "player has a connected system world"))
            return;
        auto server_id = session->server_uuid();
        Uuid second_id(root.random());
        CelestialCoordinate const first(Vec3I(121, -45, 9)), second(Vec3I(122, -45, 9)),
            restored(Vec3I(123, -45, 9));
        auto visit = [&](CelestialCoordinate const& location) {
            auto started =
                std::make_shared<SystemWorldStartPacket>(location.location(), List<ByteArray>{},
                                                         List<ByteArray>{},
                                                         std::pair{*original_id,
                                                                   SystemLocation{Vec2F{0, 0}}});
            auto handled = system->handle_incoming_packet(std::move(started));
            return fixture.check(handled && *handled,
                                 handled ? "system start handled" : handled.error().what());
        };
        auto original = player->disk_store();
        if (!fixture.check(bool(original), "save original player template") || !visit(first))
            return;
        auto other = original->set("uuid", second_id.hex()).and_then([](Json const& save) {
            return save.set("universeMap", JsonObject{});
        });
        if (!fixture.check(bool(other), "prepare second character"))
            return;
        auto switched = client->reload_player(*other, second_id);
        if (!fixture.check(switched && *switched && player->uuid() == second_id,
                           switched ? "switch to second character" : switched.error().what()) ||
            !visit(second))
            return;
        // Fail after the incoming map section has been decoded, forcing the real restore path.
        auto broken = original->set("codexes", false);
        if (!fixture.check(broken && !client->reload_player(*broken, *original_id) &&
                               player->uuid() == second_id,
                           "late failure restores the second player") ||
            !visit(restored))
            return;
        if (!fixture.check(bool(storage->save_player(*player)),
                           "persist exploration after rollback"))
            return;
        auto directory = File::relative_to((*universe)->storage_directory(), "player");
        auto load_map = [&](Uuid const& id) {
            auto file =
                VersionedJson::read_file(File::relative_to(directory, id.hex() + ".player"));
            return std::move(file)
                .and_then([](VersionedJson const& save) { return save.content.get("universeMap"); })
                .and_then(PlayerUniverseMap::create);
        };
        auto first_map = load_map(*original_id);
        auto second_map = load_map(second_id);
        if (!fixture.check(bool(first_map),
                           first_map ? "decode first saved map" : first_map.error().what()) ||
            !fixture.check(bool(second_map),
                           second_map ? "decode second saved map" : second_map.error().what()))
            return;
        first_map->set_server_uuid(server_id);
        second_map->set_server_uuid(server_id);
        if (!fixture
                 .check(first_map->is_mapped(first) == true &&
                            first_map->is_mapped(second) == false &&
                            first_map->is_mapped(restored) == false &&
                            second_map->is_mapped(second) == true &&
                            second_map->is_mapped(restored) == true,
                        "post-switch and post-rollback system packets persist only to their owner"))
            return;

        if (!fixture.check(bool(client->disconnect()) && !player->universe_map()->is_mapped(second),
                           "disconnect leaves no active server for non-null coordinates"))
            return;
        auto other_session =
            ClientContext::create(root.logger(), Uuid(root.random()), second_id, 1, {});
        if (!fixture.check(bool(other_session), "create a distinct server session"))
            return;
        player->set_client_context(*other_session);
        if (!fixture.check(player->universe_map()->is_mapped(second) == false,
                           "a different server starts unexplored"))
            return;
        player->set_client_context(session);
        fixture.check(player->universe_map()->is_mapped(second) == true,
                      "reselecting the first server restores its saved partition");
        player->set_client_context({});
    });

const GameTestRegistration
    persisted_state("ContextSession", "LateLoadErrorLeavesAllPersistedFieldsUnchanged",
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

const GameTestRegistration stale_context_storage(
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
        auto old_peer = connect_local_peer(server, uuid);
        if (!fixture.check(bool(old_peer),
                           old_peer ? "connect old session" : old_peer.error().what()))
            return;
        // Local login grants administrator permission but leaves the active flag off.
        auto granted = server.set_admin(old_peer->id, true);
        if (!fixture.check(bool(granted),
                           granted ? "enable admin on the old session" : granted.error().what()))
            return;
        auto candidate = Access::context(server, old_peer->id);
        if (!fixture.check(candidate && candidate->is_admin(),
                           "capture the old administrator session"))
            return;
        WorldId ship_id = ClientShipWorldId(uuid);
        auto old_ship = Access::create_ship(server, ship_id);
        if (!fixture.check(old_ship && *old_ship, old_ship
                                                      ? "create the old session's real ship world"
                                                      : old_ship.error().what()) ||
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
        fixture.check(!Access::context(server, old_peer->id), "the old registration is removed");
        auto routed_world = Access::get_world(server, ship_id);
        fixture.check(routed_world && !*routed_world, routed_world
                                                          ? "the stopped world is no longer routed"
                                                          : routed_world.error().what());
        auto retired_worlds = Access::retire_worlds(server);
        if (!fixture.check(bool(retired_worlds), retired_worlds ? "retire the stopped world"
                                                                : retired_worlds.error().what()))
            return;
        fixture.check(current->ship_chunks().empty(),
                      "idle retirement does not publish old chunks to the replacement");

        auto filename = File::relative_to(*directory, uuid.hex() + ".clientcontext");
        auto old_final = VersionedJson::read_file(filename);
        if (!fixture.check(bool(old_final),
                           old_final ? "read the old final save" : old_final.error().what()))
            return;
        auto old_admin = old_final->content.get_bool("isAdmin");
        fixture.check(old_admin && *old_admin, "the old final save records administrator state");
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
        auto current_admin = saved->content.get_bool("isAdmin");
        fixture.check(current_admin && !*current_admin,
                      "the stale candidate does not overwrite the replacement save");
        auto old_revive = old_final->content.get("reviveWarp");
        auto current_revive = saved->content.get("reviveWarp");
        fixture.check(old_revive && current_revive && *old_revive == *current_revive,
                      "the replacement loaded the previous session's final revive position");
    });

const GameTestRegistration retired_context_retry(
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

const GameTestRegistration sub_world_handles(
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
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), *storage);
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

const GameTestRegistration unanimated_character_warp(
    "CharacterSession", "UnanimatedWarpRejectsStaleCharacterRequests", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto client = (*universe)->client();
        auto original = client->main_player();
        auto until = [&](auto ready) -> std::expected<void, StarException> {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            while (!ready()) {
                if (std::chrono::steady_clock::now() >= deadline)
                    return std::unexpected(
                        StarException("Timed out waiting for the character warp"));
                if (auto tick = (*universe)->update(); !tick)
                    return tick;
            }
            return {};
        };
        ASSERT_TRUE(until([&] { return original->in_world() && !original->is_teleporting(); }));
        auto uuid = Uuid(fixture.root().random());
        auto save = original->disk_store().and_then(
            [&](Json const& data) { return data.set("uuid", uuid.hex()); });
        ASSERT_TRUE(save) << save.error().what();
        auto factory = fixture.root().player_factory();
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
        ASSERT_TRUE(until([&] {
            return client->player_world() == destination && original->in_world() &&
                   !original->is_teleporting();
        }));
        auto retry = client->request_character(UniverseClient::CharacterOperation::Control, uuid);
        ASSERT_TRUE(until([&] { return retry.finished() == true; }));
        EXPECT_EQ(retry.succeeded(), true);
        EXPECT_EQ(client->main_player()->uuid(), uuid);
    });
}  // namespace
