#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

import std;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.client_context;
import star.data_stream;
import star.data_stream_devices;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.host_address;
import star.json;
import star.json_rpc;
import star.list;
import star.map;
import star.logging;
import star.lua;
import star.lua_root;
import star.net_compatibility;
import star.net_packet_socket;
import star.net_packets;
import star.player;
import star.player_types;
import star.root;
import star.rpc_promise;
import star.server_client_context;
import star.set;
import star.string;
import star.test_universe;
import star.universe_client;
import star.universe_connection;
import star.universe_server;
import star.universe_settings;
import star.uuid;
import star.vector;
import star.warping;
import star.world_lua_bindings;
import star.world_server;
import star.world_server_thread;
import star.world_storage;

using namespace Star;

namespace {

auto make_session(Root& root, ConnectionId id, NetCompatibilityRules rules) {
    return ServerClientContext::create(root, id, {}, rules, Uuid::nil(), "crew", "human", false, {},
                                       {}, {});
}

std::expected<RpcPromise<Json>, StarException>
invoke_ship_upgrade(ServerClientContext& server, ClientContext& client, Json const& patch) {
    auto call = client.rpc_interface()->invoke_remote("ship.applyShipUpgrades", patch);
    if (!call)
        return std::unexpected(std::move(call.error()));
    auto request = client.write_update();
    if (!request)
        return std::unexpected(std::move(request.error()));
    if (auto received = server.read_update(*request); !received)
        return std::unexpected(std::move(received.error()));
    return call;
}

// No value means no packet; false means a packet with no net-field data.
std::expected<std::optional<bool>, StarException>
deliver_v14_context_update(ServerClientContext& server, ClientContext& client) {
    std::optional<bool> hasNetFields;
    auto sent = server.send_update([&](std::shared_ptr<ClientContextUpdatePacket> const& packet)
                                       -> std::expected<void, StarException> {
        DataStreamReader frame(packet->updateData.span());
        ByteArray rpc, ship, net;
        if (auto fields = frame >> rpc >> ship >> net; !fields)
            return std::unexpected(std::move(fields.error()));
        hasNetFields = !net.empty();
        return client.read_update(packet->updateData.span());
    });
    if (!sent)
        return std::unexpected(std::move(sent.error()));
    return hasNetFields;
}

const GameTestRegistration SHIP_UPGRADE_PUBLICATION(
    "ContextTransport", "ShipUpgradeRpcPublishesOnlyCommittedChanges", [](GameTest& fixture) {
        NetCompatibilityRules rules(14u);
        auto server = make_session(fixture.root(), 3, rules);
        auto client =
            ClientContext::create(fixture.root().logger(), Uuid::nil(), Uuid::nil(), 3, rules);
        if (!fixture.check(server && client, "create both context endpoints"))
            return;

        ShipUpgrades expected;
        expected.shipLevel = 3;
        expected.maxFuel = 200;
        expected.crewSize = 4;
        expected.shipSpeed = 0.5f;
        for (unsigned i = 0; i < 1024; ++i)
            expected.capabilities.add(Star::format("upgrade-rpc-capability-{}", i));
        (*server)->set_ship_upgrades(expected);
        auto initial = deliver_v14_context_update(**server, **client);
        if (!fixture.check(initial && *initial == true && (*client)->ship_upgrades() == expected,
                           "deliver the initial upgrades"))
            return;

        auto checkPatch = [&](Json const& patch, Json const& expectedReply, bool expectDelta) {
            auto call = invoke_ship_upgrade(**server, **client, patch);
            if (!fixture.check(bool(call), call ? "dispatch the RPC" : call.error().what()))
                return false;
            auto update = deliver_v14_context_update(**server, **client);
            if (!fixture.check(update && *update == expectDelta,
                               "the RPC reply includes a net delta only for a committed change"))
                return false;
            auto reply = call->result();
            return fixture.check(reply && *reply && **reply == expectedReply,
                                 "preserve the RPC reply") &&
                   fixture.check((*client)->ship_upgrades() == expected,
                                 "replicate only the committed upgrade values");
        };

        if (!checkPatch(JsonObject{{"shipLevel", 2},
                                   {"crewSize", 1},
                                   {"maxFuel", 200},
                                   {"shipSpeed", 0.5},
                                   {"capabilities", JsonArray{"upgrade-rpc-capability-17",
                                                              "upgrade-rpc-capability-17"}}},
                        Json(true), false))
            return;
        // The game fixture reports each error log as a gtest failure. Capture only
        // this thread's expected RPC diagnostic; keep all reply/delta assertions.
        testing::TestPartResultArray diagnostics;
        bool rejected;
        {
            testing::ScopedFakeTestPartResultReporter
                reporter(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                         &diagnostics);
            rejected = checkPatch(JsonObject{{"shipLevel", 9},
                                             {"maxFuel", 999},
                                             {"shipSpeed", 6.5},
                                             {"capabilities", JsonArray{"must-not-publish", 1}}},
                                  Json(), false);
        }
        if (!fixture.check(rejected && diagnostics.size() == 1 &&
                               std::string_view(diagnostics.GetTestPartResult(0).message())
                                   .contains("Cannot convert from int to string"),
                           "reject a malformed capability, log its type error, and leave the "
                           "replicated fields unchanged"))
            return;

        expected.shipSpeed = 1.5f;
        expected.capabilities.add("committed-capability");
        if (!checkPatch(JsonObject{{"shipSpeed", 1.5},
                                   {"capabilities", JsonArray{"committed-capability"}}},
                        Json(true), true))
            return;
        auto idle = deliver_v14_context_update(**server, **client);
        fixture.check(idle && !*idle, "do not publish an already delivered upgrade again");
    });

const GameTestRegistration SHIP_STRUCTURE_MERGE(
    "ContextTransport", "ShipStructureUpgradeMergesConcurrentRpc", [](GameTest& fixture) {
        NetCompatibilityRules rules(14u);
        auto server = make_session(fixture.root(), 3, rules);
        auto client =
            ClientContext::create(fixture.root().logger(), Uuid::nil(), Uuid::nil(), 3, rules);
        if (!fixture.check(server && client, "create both context endpoints"))
            return;

        ShipUpgrades initial;
        initial.shipLevel = 3;
        initial.maxFuel = 200;
        initial.crewSize = 2;
        initial.capabilities.add("initial-capability");
        (*server)->set_ship_upgrades(initial);
        auto first = deliver_v14_context_update(**server, **client);
        if (!fixture.check(first && *first == true, "deliver the initial context"))
            return;
        auto seed = (*server)->ship_upgrade_seed();
        auto staged = seed;
        initial.capabilities.clear();
        if (!fixture.check(seed == initial,
                           "the ship snapshot owns all scalars and no existing capabilities"))
            return;
        auto applied = staged.apply(
            JsonObject{{"shipLevel", 8},
                       {"maxFuel", 444},
                       {"crewSize", 7},
                       {"fuelEfficiency", 1.5},
                       {"shipSpeed", 9},
                       {"capabilities", JsonArray{"shared-capability", "structure-capability"}}});
        if (!fixture.check(applied && *applied,
                           "stage the world upgrade without mutating the context"))
            return;

        // The world action has a snapshot, not the context lock. Interleave a real
        // RPC before publishing its staged change.
        auto call = invoke_ship_upgrade(**server, **client,
                                        JsonObject{{"shipLevel", 9},
                                                   {"maxFuel", 888},
                                                   {"crewSize", 4},
                                                   {"shipSpeed", 1.5},
                                                   {"capabilities", JsonArray{"shared-capability",
                                                                              "rpc-capability"}}});
        if (!fixture.check(bool(call), call ? "dispatch the intervening RPC" : call.error().what()))
            return;
        auto rpcUpdate = deliver_v14_context_update(**server, **client);
        auto reply = call->result();
        if (!fixture.check(rpcUpdate && *rpcUpdate == true && reply && *reply &&
                               **reply == Json(true),
                           "publish the RPC first"))
            return;
        (*server)->commit_ship_structure_upgrades(seed, staged);
        auto structureUpdate = deliver_v14_context_update(**server, **client);
        auto const& merged = (*client)->ship_upgrades();
        auto capabilities = StringSet{"initial-capability", "rpc-capability", "shared-capability",
                                      "structure-capability"};
        if (!fixture.check(structureUpdate && *structureUpdate == true && merged.shipLevel == 9 &&
                               merged.crewSize == 7 && merged.maxFuel == 888 &&
                               merged.shipSpeed == 1.5f && merged.fuelEfficiency == 1.5f &&
                               merged.capabilities == capabilities,
                           "merge growth and capabilities, preserve newer RPC replacements, and "
                           "apply the untouched efficiency field"))
            return;

        (*server)->commit_ship_structure_upgrades(seed, staged);
        auto idle = deliver_v14_context_update(**server, **client);
        fixture.check(idle && !*idle, "a repeated merge with no net change emits no packet");
    });

const GameTestRegistration STABLE_SHIP_PERIOD(
    "ContextTransport", "PeriodicShipUpdateRetainsLargeCapabilitySet", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        if (!fixture.check(bool(universe),
                           universe ? "connect a local universe" : universe.error().what()))
            return;
        auto context = (*universe)->client()->client_context();
        if (!fixture.check(bool(context), "find the connected client context"))
            return;
        auto shipWorld = ClientShipWorldId(context->player_uuid());
        auto warped = (*universe)->warp_player(shipWorld);
        if (!fixture.check(warped && (*universe)->current_player_world() == WorldId(shipWorld),
                           warped ? "enter the player's ship" : warped.error().what()))
            return;

        JsonArray newCapabilities;
        auto capabilities = context->ship_upgrades().capabilities;
        constexpr unsigned CAPABILITY_COUNT = 1024;
        constexpr unsigned MAX_FUEL = 65432;
        newCapabilities.reserve(CAPABILITY_COUNT);
        for (unsigned i = 0; i < CAPABILITY_COUNT; ++i) {
            auto capability = Star::format("periodic-ship-capability-{}", i);
            capabilities.add(capability);
            newCapabilities.emplace_back(std::move(capability));
        }
        auto call =
            context->rpc_interface()->invoke_remote("ship.applyShipUpgrades",
                                                    JsonObject{{"maxFuel", MAX_FUEL},
                                                               {"capabilities",
                                                                std::move(newCapabilities)}});
        if (!fixture.check(bool(call), call ? "queue the ship RPC" : call.error().what()))
            return;
        auto tickClient = [&] {
            auto updated = (*universe)->update();
            return fixture.check(bool(updated),
                                 updated ? "update the connected client" : updated.error().what());
        };
        for (unsigned i = 0; i < 120 && call->status() == RpcPromiseStatus::Pending; ++i) {
            if (!tickClient())
                return;
        }
        auto reply = call->result();
        if (!fixture.check(reply && *reply && **reply == Json(true) &&
                               context->ship_upgrades().capabilities == capabilities,
                           "the peer receives all initialized capabilities"))
            return;
        auto shipLevel = context->ship_level();

        auto& server = *(*universe)->server();
        auto marked =
            server.execute_for_client(context->connection_id(),
                                      [](WorldServer& world, std::shared_ptr<Player> const&) {
                                          return world.set_property("ship.maxFuel", 0u);
                                      });
        if (!fixture.check(marked && *marked,
                           "mark the live ship property without changing the context"))
            return;
        bool restored = false;
        for (unsigned i = 0; i < 120 && !restored; ++i) {
            if (!tickClient())
                return;
            auto checked =
                server.execute_for_client(context->connection_id(),
                                          [&](WorldServer& world, std::shared_ptr<Player> const&)
                                              -> std::expected<void, StarException> {
                                              auto fuel = world.get_property("ship.maxFuel");
                                              if (!fuel)
                                                  return std::unexpected(std::move(fuel.error()));
                                              auto level = world.get_property("ship.level");
                                              if (!level)
                                                  return std::unexpected(std::move(level.error()));
                                              restored = *fuel == Json(MAX_FUEL) &&
                                                         *level == Json(shipLevel);
                                              return {};
                                          });
            if (!fixture.check(checked && *checked, "read the live ship after its update"))
                return;
        }
        fixture.check(restored && context->ship_level() == shipLevel &&
                          context->ship_upgrades().capabilities == capabilities,
                      "a real no-level-up period restores scalar properties without losing "
                      "capabilities");
        auto closed = (*universe)->close();
        fixture.check(bool(closed), closed ? "close the universe" : closed.error().what());
    });

const GameTestRegistration RETRY_ENQUEUED_PACKETS(
    "ContextTransport", "FailedSessionRetriesOldFrameBeforeFreshChanges", [](GameTest& fixture) {
        auto& root = fixture.root();
        NetCompatibilityRules rules(15u);
        auto first = make_session(root, 1, rules);
        auto second = make_session(root, 2, rules);
        auto receiver = ClientContext::create(root.logger(), Uuid::nil(), Uuid::nil(), 2, rules);
        ASSERT_TRUE(first && second && receiver);
        auto server = UniverseConnectionServer::create(
            root.logger(),
            [](UniverseConnectionServer&, ConnectionId,
               List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> {
                return std::unexpected(StarException("Unexpected inbound test packet"));
            },
            1);
        ASSERT_TRUE(server);
        auto pair = LocalPacketSocket::open_pair();
        ASSERT_TRUE((*server)->add_connection(1, UniverseConnection(std::move(pair.first))));
        UniverseConnection firstWire(std::move(pair.second));
        auto send = [&](ServerClientContext& session) {
            return session.send_update(
                [&](std::shared_ptr<ClientContextUpdatePacket> const& packet) {
                    return (*server)->enqueue_packet(session.client_id(), packet);
                });
        };

        // Actual handler fallback: no world, no entity ID, non-canonical descriptor.
        JsonObject parameters{{"paint", "red"}};
        auto call =
            (*receiver)
                ->rpc_interface()
                ->invoke_remote("world.containerPutItems",
                                JsonObject{{"items",
                                            JsonArray{JsonArray{"wire", 3, parameters}, "rope"}}});
        ASSERT_TRUE(call);
        auto request = (*receiver)->write_update();
        ASSERT_TRUE(request);
        ASSERT_TRUE((*second)->read_update(*request));
        auto key = ByteArray::from_string("chunk");
        WorldChunks oldChunks{{key, ByteArray::from_string("before")}};
        (*second)->update_ship_chunks(oldChunks);
        (*second)->update_custom_world_chunks("garden", oldChunks);
        (*second)->set_admin(true);

        ASSERT_TRUE(send(**first));
        ASSERT_FALSE(send(**second));  // No registered local queue for this session yet.
        ASSERT_EQ(firstWire.receive_any(2000), true);
        auto accepted = firstWire.pull_single();
        ASSERT_TRUE(accepted && as<ClientContextUpdatePacket>(*accepted));
        ASSERT_TRUE(send(**first));
        EXPECT_EQ(firstWire.receive_any(0), false);

        WorldChunks newChunks{{key, ByteArray{}}};  // Present, zero-length chunk, not a deletion.
        (*second)->update_ship_chunks(newChunks);
        (*second)->update_custom_world_chunks("garden", {});
        (*second)->set_admin(false);
        auto otherPair = LocalPacketSocket::open_pair();
        ASSERT_TRUE((*server)->add_connection(2, UniverseConnection(std::move(otherPair.first))));
        UniverseConnection secondWire(std::move(otherPair.second));
        ASSERT_TRUE(send(**second));
        for (bool oldFrame : {true, false}) {
            ASSERT_EQ(secondWire.receive_any(2000), true);
            auto received = secondWire.pull_single();
            ASSERT_TRUE(received);
            auto packet = as<ClientContextUpdatePacket>(*received);
            ASSERT_TRUE(packet);
            DataStreamReader stream(packet->updateData.span());
            auto rpc = stream.read<ByteArray>();
            ASSERT_TRUE(rpc);
            EXPECT_EQ(!rpc->empty(), oldFrame);
            ASSERT_TRUE((*receiver)->read_update(packet->updateData.span()));
            EXPECT_EQ((*receiver)->is_admin(), oldFrame);
            EXPECT_EQ((*receiver)->pending_ship_updates(), oldFrame ? oldChunks : newChunks);
            auto world = (*receiver)->pending_custom_world_updates().find_ref("garden");
            ASSERT_TRUE(world);
            WorldChunks deletion{{key, std::nullopt}};
            EXPECT_EQ(world->get(), oldFrame ? oldChunks : deletion);
            (*receiver)->acknowledge_ship_updates();
            (*receiver)->acknowledge_custom_world_updates("garden");
        }
        auto overflow = call->result();
        ASSERT_TRUE(overflow && *overflow);
        EXPECT_EQ(**overflow,
                  (JsonArray{JsonObject{{"name", "wire"}, {"count", 3}, {"parameters", parameters}},
                             JsonObject{{"name", "rope"},
                                        {"count", 1},
                                        {"parameters", JsonObject{}}}}));
        ASSERT_TRUE(send(**second));
        EXPECT_EQ(secondWire.receive_any(0), false);
    });

const GameTestRegistration LEGACY_CUSTOM_CHUNKS(
    "ContextTransport", "CustomOnlyDeltasStayOffLegacyWire", [](GameTest& fixture) {
        NetCompatibilityRules rules(14u);
        auto server = make_session(fixture.root(), 3, rules);
        ASSERT_TRUE(server);
        unsigned frames = 0;
        auto receive = [&](std::shared_ptr<ClientContextUpdatePacket> const& packet)
            -> std::expected<void, StarException> {
            ++frames;
            DataStreamReader stream(packet->updateData.span());
            auto rpc = stream.read<ByteArray>();
            auto ship = stream.read<ByteArray>();
            auto net = stream.read<ByteArray>();
            EXPECT_TRUE(rpc && rpc->empty());
            EXPECT_TRUE(ship && ship->empty());
            EXPECT_TRUE(net && !net->empty());
            EXPECT_EQ(stream.at_end(), true);
            return {};
        };
        ASSERT_TRUE((*server)->send_update(receive));
        auto key = ByteArray::from_string("sector");
        (*server)->update_custom_world_chunks("legacy", {{key, ByteArray::from_string("tiles")}});
        ASSERT_TRUE((*server)->send_update(receive));
        EXPECT_EQ(frames, 1u);
        ASSERT_TRUE((*server)->clean_inactive_custom_worlds());
        EXPECT_FALSE((*server)->custom_world_chunks("legacy"));
    });

const GameTestRegistration CUSTOM_WORLD_REQUEST_OWNERSHIP(
    "ContextTransport", "CustomWorldRollbackOwnsOnlyItsRequest", [](GameTest& fixture) {
        using Request = ServerClientContext::CustomWorldRequest;
        using Snapshot = ServerClientContext::WorldChunksSnapshot;
        auto& root = fixture.root();
        auto context = make_session(root, 3, NetCompatibilityRules(15u));
        if (!fixture.check(bool(context), "create custom world session"))
            return;
        auto transport = UniverseConnectionServer::create(
            root.logger(),
            [](UniverseConnectionServer&, ConnectionId,
               List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> { return {}; },
            1);
        if (!fixture.check(bool(transport), "create empty transport"))
            return;
        auto& session = **context;
        String name = "garden";

        auto first = session.custom_world_requested(name);
        if (!fixture.check(first && std::holds_alternative<Request>(*first),
                           "register the first world request"))
            return;
        auto const& failedTicket = std::get<Request>(*first);
        fixture.check(!session.custom_world_requested(name), "reject a duplicate pending request");
        auto enqueued = (*transport)
                            ->enqueue_packet(session.client_id(),
                                             std::make_shared<ClientCustomWorldRequest>(name));
        if (!fixture.check(!enqueued, "local queue rejects a missing connection") ||
            !fixture.check(bool(session.fail_world_request(name, failedTicket.id, "Not enqueued")),
                           "roll back the failed request"))
            return;
        auto failed = failedTicket.promise.poll_result();
        fixture.check(failed && *failed && !**failed &&
                          (**failed).error() == String("Not enqueued"),
                      "settle the failed request");

        auto second = session.custom_world_requested(name);
        if (!fixture.check(second && std::holds_alternative<Request>(*second),
                           "register a retry after rollback"))
            return;
        auto const& retry = std::get<Request>(*second);
        fixture.check(failedTicket.id != retry.id, "the retry has its own ticket");
        fixture.check(bool(session.fail_world_request(name, failedTicket.id, "Stale rollback")),
                      "ignore stale rollback");
        auto pending = retry.promise.poll_result();
        fixture.check(pending && !*pending, "stale rollback leaves the retry pending");

        WorldChunks chunks{{ByteArray::from_string("sector"), ByteArray::from_string("tiles")}};
        if (!fixture.check(bool(session.custom_world_received(name, chunks)),
                           "accept the response") ||
            !fixture.check(bool(session.fail_world_request(name, retry.id,
                                                           "Response already took ownership")),
                           "ignore rollback after response"))
            return;
        auto fulfilled = retry.promise.poll_result();
        auto snapshot = session.custom_world_chunks(name);
        fixture.check(fulfilled && *fulfilled && **fulfilled && snapshot &&
                          ***fulfilled == snapshot && *snapshot == chunks,
                      "the reply and cache share the received snapshot");
        fixture.check(!session.custom_world_received(name, {}),
                      "reject a later duplicate response");
        auto cached = session.custom_world_requested(name);
        fixture.check(cached && std::holds_alternative<Snapshot>(*cached) &&
                          std::get<Snapshot>(*cached) == snapshot,
                      "a duplicate does not overwrite the cached snapshot");

        // Even if a local update beats the inbound reply to the cache, the existing
        // snapshot wins and the duplicate rejection settles the pending keeper.
        auto local = session.custom_world_requested("local");
        if (!fixture.check(local && std::holds_alternative<Request>(*local),
                           "register a request before the local update"))
            return;
        session.update_custom_world_chunks("local", chunks);
        auto localSnapshot = session.custom_world_chunks("local");
        auto duplicate = session.custom_world_received("local", {});
        if (!fixture.check(!duplicate, "reject the response that lost the race to the cache"))
            return;
        auto localReply = std::get<Request>(*local).promise.poll_result();
        fixture.check(localReply && *localReply && !**localReply &&
                          (**localReply).error() ==
                              String(std::string_view(duplicate.error().what())),
                      "the pending keeper gets the same rejection");
        auto localRetry = session.custom_world_requested("local");
        fixture.check(localRetry && std::holds_alternative<Snapshot>(*localRetry) &&
                          localSnapshot && std::get<Snapshot>(*localRetry) == localSnapshot,
                      "the next request uses the original local snapshot");

        auto waiting = session.custom_world_requested("waiting");
        if (!fixture.check(waiting && std::holds_alternative<Request>(*waiting),
                           "register a request before disconnect") ||
            !fixture.check(session.fail_world_requests() && session.fail_world_requests(),
                           "disconnect settlement is idempotent"))
            return;
        auto disconnected = std::get<Request>(*waiting).promise.poll_result();
        fixture.check(disconnected && *disconnected && !**disconnected &&
                          (**disconnected).error() == String("Client disconnected"),
                      "disconnect fails outstanding requests");
        fixture.check(!session.custom_world_requested("waiting"),
                      "the retired session cannot enqueue requests");
        fixture.check(session.custom_world_received("waiting", {}) &&
                          !session.custom_world_chunks("waiting"),
                      "a late reply does not recreate the cache");
        fixture.check(!session.activate_custom_world("waiting", {}, snapshot),
                      "the retired session cannot activate a world");
    });

const GameTestRegistration CUSTOM_WORLD_ACTIVATION(
    "ContextTransport", "CustomWorldActivationSurvivesInactiveCacheCleanup", [](GameTest& fixture) {
        using Snapshot = ServerClientContext::WorldChunksSnapshot;
        NetCompatibilityRules rules(15u);
        auto context = make_session(fixture.root(), 3, rules);
        auto client =
            ClientContext::create(fixture.root().logger(), Uuid::nil(), Uuid::nil(), 3, rules);
        if (!fixture.check(context && client, "make both ends of the v15 context"))
            return;
        auto& session = **context;
        auto keep = ByteArray::from_string("keep");
        auto remove = ByteArray::from_string("remove");
        WorldChunks before{{keep, ByteArray::from_string("previous")},
                           {remove, ByteArray::from_string("deleted")}};

        // Unsolicited snapshots still provide a baseline for a future world load.
        if (!fixture.check(bool(session.custom_world_received("garden", before)),
                           "accept an unsolicited snapshot"))
            return;
        auto source = session.custom_world_requested("garden");
        if (!fixture.check(source && std::holds_alternative<Snapshot>(*source),
                           "use the unsolicited snapshot without requesting again"))
            return;
        auto const& snapshot = std::get<Snapshot>(*source);
        if (!fixture.check(bool(snapshot), "hold the starting snapshot across cleanup"))
            return;
        auto deliver = [&] {
            return session.send_update(
                [&](std::shared_ptr<ClientContextUpdatePacket> const& packet) {
                    return (*client)->read_update(packet->updateData.span());
                });
        };
        if (!fixture.check(deliver() && (*client)->pending_custom_world_updates().empty(),
                           "an inbound snapshot does not echo back") ||
            !fixture.check(session.clean_inactive_custom_worlds() &&
                               !session.custom_world_chunks("garden"),
                           "clean the inactive cache"))
            return;
        fixture.check(*snapshot == before, "the producer still owns the starting snapshot");

        WorldChunks current{{keep, ByteArray{}}};
        if (!fixture.check(bool(session.activate_custom_world("garden", current, snapshot)),
                           "activate with the original snapshot alone"))
            return;
        auto active = session.custom_world_chunks("garden");
        fixture.check(active && active != snapshot && *active == current && *snapshot == before,
                      "publish the new immutable snapshot");
        if (!fixture.check(bool(deliver()), "deliver the v15 activation delta"))
            return;
        auto delta = (*client)->pending_custom_world_updates().find_ref("garden");
        fixture.check(delta &&
                          delta->get() == WorldChunks{{remove, std::nullopt}, {keep, ByteArray{}}},
                      "compute deletions and empty payloads against the producer's baseline");
        fixture.check(session.clean_inactive_custom_worlds() && active &&
                          session.custom_world_chunks("garden") == active,
                      "cleanup cannot evict an active world");
        session.update_custom_world_chunks("garden", std::move(current), false);
        fixture.check(session.clean_inactive_custom_worlds() &&
                          !session.custom_world_chunks("garden"),
                      "cleanup evicts a deactivated world");
        fixture.check(active && *active == WorldChunks{{keep, ByteArray{}}},
                      "external snapshots outlive deactivation and cleanup");
    });

const GameTestRegistration WORLD_MEMBERSHIP(
    "ContextTransport", "WorldHandlerNeedsCurrentClientMembership", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto settings = UniverseSettings::create(root);
        ASSERT_TRUE(settings);
        (*world)->set_universe_settings(*settings);
        auto worker = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
        ASSERT_TRUE(worker);
        NetCompatibilityRules rules(15u);
        auto server = make_session(root, MIN_CLIENT_CONNECTION_ID, rules);
        ASSERT_TRUE(server);
        auto added = (*worker)->add_client(MIN_CLIENT_CONNECTION_ID,
                                           SpawnTargetPosition(1024, 1024), true, false, rules);
        ASSERT_EQ(added, true);
        (*server)->set_player_world(*worker);
        JsonRpc peer(root.logger());
        auto setFlag = [&](String const& flag) -> std::expected<void, StarException> {
            auto request = peer.invoke_remote("universe.setFlag", flag);
            if (!request)
                return std::unexpected(std::move(request.error()));
            auto bytes = peer.send();
            if (!bytes)
                return std::unexpected(std::move(bytes.error()));
            return (*server)->read_update(*bytes);
        };
        ASSERT_TRUE(setFlag("attached"));
        EXPECT_TRUE((*settings)->flags().contains("attached"));
        ASSERT_TRUE((*worker)->remove_client(MIN_CLIENT_CONNECTION_ID));
        // The world stays alive and the session still references it. Neither is
        // proof that this client can still act on its universe settings.
        ASSERT_TRUE(setFlag("departed"));
        EXPECT_FALSE((*settings)->flags().contains("departed"));
        (*server)->clear_player_world();
        EXPECT_TRUE((*worker)->close());
    });

std::expected<std::unique_ptr<Root>, StarException> make_flag_root(GameTest const& fixture,
                                                                   String const& directory) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto created = File::create_directory(overlay); !created)
        return std::unexpected(std::move(created.error()));
    auto written = File::write_file(String(R"([
        {"op":"add","path":"/transportFlagBranch","value":{"actions":[
            {"type":"placeDungeon","dungeonId":"transportFirst",
             "targetInstance":"transportTarget","targetPosition":[3,5]},
            {"type":"placeDungeon","dungeonId":"transportOther",
             "targetInstance":"transportOtherTarget","targetPosition":[7,11]},
            {"type":"placeDungeon","dungeonId":"transportLast",
             "targetInstance":"transportTarget","targetPosition":[13,17]}
        ]}},
        {"op":"add","path":"/transportFlagInactive","value":{"actions":[
            {"type":"placeDungeon","dungeonId":"transportInactive",
             "targetInstance":"transportTarget","targetPosition":[19,23]}
        ]}}
    ])"),
                                    File::relative_to(overlay, "universeflags.config.patch"));
    if (!written)
        return std::unexpected(std::move(written.error()));

    auto settings = fixture.root_settings();
    settings.assetSources.push_back(std::move(overlay));
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile.reset();
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(std::move(settings));
}

const PlaceDungeonFlagAction FIRST_FLAG_ACTION{"transportFirst", "transportTarget", {3, 5}};
const PlaceDungeonFlagAction OTHER_FLAG_ACTION{"transportOther", "transportOtherTarget", {7, 11}};
const PlaceDungeonFlagAction LAST_FLAG_ACTION{"transportLast", "transportTarget", {13, 17}};

void expect_flag_actions(List<PlaceDungeonFlagAction> const& actions,
                         std::initializer_list<PlaceDungeonFlagAction> expected) {
    ASSERT_EQ(actions.size(), expected.size());
    for (std::size_t i = 0; auto const& action : expected) {
        SCOPED_TRACE(i);
        EXPECT_EQ(actions[i].dungeonId, action.dungeonId);
        EXPECT_EQ(actions[i].targetInstance, action.targetInstance);
        EXPECT_EQ(actions[i].targetPosition, action.targetPosition);
        ++i;
    }
}

const GameTestRegistration
    LUA_FLAG_REPLAY("ContextTransport", "LuaFlagSnapshotsAndActionReplay", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_flag_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto settings = UniverseSettings::create(**root);
        ASSERT_TRUE(settings) << settings.error().what();
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(**root, Vec2U{128, 128}, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] {
            auto closed = (*world)->close();
            EXPECT_TRUE(closed) << closed.error().what();
        });
        (*world)->set_universe_settings(*settings);
        auto lua = LuaRoot::create(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_world_callbacks((**root).spatial_logger(), **world);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("world", *callbacks));

        auto activated = context->eval<void>(R"LUA(
            local before = world.universeFlags()
            assert(next(before) == nil and world.universeFlagSet("transportFlagBranch") == false)
            world.setUniverseFlag("transportFlagBranch")
            world.setUniverseFlag("transportFlagBranch")
            world.setUniverseFlag("transportFlagUnconfigured")

            assert(next(before) == nil)
            flagSnapshot = world.universeFlags()
            local listed = {}
            for _, flag in ipairs(flagSnapshot) do listed[flag] = true end
            assert(#flagSnapshot == 2 and listed.transportFlagBranch and listed.transportFlagUnconfigured)
            assert(world.universeFlagSet("transportFlagBranch") == true)
            assert(world.universeFlagSet("transportFlagUnconfigured") == true)
            assert(world.universeFlagSet("transportFlagInactive") == false)
        )LUA");
        ASSERT_TRUE(activated) << activated.error().what();

        expect_flag_actions((*settings)->current_flag_actions_for_instance_world("transportTarget"),
                            {FIRST_FLAG_ACTION, LAST_FLAG_ACTION});
        expect_flag_actions((*settings)->current_flag_actions_for_instance_world(
                                "transportOtherTarget"),
                            {OTHER_FLAG_ACTION});
        EXPECT_TRUE((*settings)->current_flag_actions_for_instance_world("missingTarget").empty());

        (*settings)->reset_flags();
        auto reset = context->eval<void>(R"LUA(
            assert(next(world.universeFlags()) == nil and #flagSnapshot == 2)
            assert(world.universeFlagSet("transportFlagBranch") == false)
            assert(world.universeFlagSet("transportFlagUnconfigured") == false)
        )LUA");
        ASSERT_TRUE(reset) << reset.error().what();
        EXPECT_TRUE(
            (*settings)->current_flag_actions_for_instance_world("transportTarget").empty());
        EXPECT_TRUE(
            (*settings)->current_flag_actions_for_instance_world("transportOtherTarget").empty());
        expect_flag_actions((*settings)->pull_pending_flag_actions(),
                            {FIRST_FLAG_ACTION, OTHER_FLAG_ACTION, LAST_FLAG_ACTION});
        EXPECT_TRUE((*settings)->pull_pending_flag_actions().empty());
    });

const GameTestRegistration FLAG_LOG_REENTRY(
    "ContextTransport", "FlagLogFailureKeepsCommittedActionsAndAllowsReentry",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_flag_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto settings = UniverseSettings::create(**root);
        ASSERT_TRUE(settings) << settings.error().what();

        class FailingFlagSink final : public LogSink {
        public:
            explicit FailingFlagSink(std::function<void()> entered) : entered_(std::move(entered)) {
                set_level(LogLevel::Info);
            }

            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (level != LogLevel::Info || message != "Universe flag set: transportFlagBranch")
                    return {};
                if (++calls == 1)
                    entered_();
                return std::unexpected(StarException("injected flag log failure"));
            }

            unsigned calls = 0;
        private:
            std::function<void()> entered_;
        };
        struct Observation {
            StringSet flags;
            bool contains;
            List<PlaceDungeonFlagAction> pending;
        };

        std::promise<void> entered;
        auto duringLog = entered.get_future();
        auto reader = std::async(std::launch::async, [&]() -> std::optional<Observation> {
            if (duringLog.wait_for(std::chrono::seconds(2)) != std::future_status::ready)
                return {};
            return Observation{(*settings)->flags(), (*settings)->has_flag("transportFlagBranch"),
                               (*settings)->pull_pending_flag_actions()};
        });
        bool completedDuringLog = false;
        bool reentered = false;
        auto sink = std::make_shared<FailingFlagSink>([&] {
            entered.set_value();
            // First prove another thread can acquire the state lock. If that
            // regresses, release the sink on timeout rather than deadlocking
            // the test by attempting same-thread reentry.
            completedDuringLog =
                reader.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
            if (completedDuringLog)
                reentered = (*settings)->has_flag("transportFlagBranch") &&
                            (*settings)->set_flag("transportFlagBranch").has_value();
        });
        (*root)->logger().add_sink(sink);
        auto removeSink = make_scope_exit([&] { (*root)->logger().remove_sink(sink); });

        auto failed = (*settings)->set_flag("transportFlagBranch");
        auto observed = reader.get();
        EXPECT_TRUE(completedDuringLog);
        EXPECT_TRUE(reentered);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(std::string_view(failed.error().what()).contains("injected flag log failure"));
        ASSERT_TRUE(observed);
        EXPECT_EQ(observed->flags, (StringSet{"transportFlagBranch"}));
        EXPECT_TRUE(observed->contains);
        expect_flag_actions(observed->pending,
                            {FIRST_FLAG_ACTION, OTHER_FLAG_ACTION, LAST_FLAG_ACTION});

        EXPECT_TRUE((*settings)->has_flag("transportFlagBranch"));
        EXPECT_TRUE((*settings)->set_flag("transportFlagBranch"));
        EXPECT_EQ(sink->calls, 1u);
        EXPECT_TRUE((*settings)->pull_pending_flag_actions().empty());
    });

const GameTestRegistration HANDLER_LOCK_ORDER(
    "ContextTransport", "BlockedRpcDoesNotHoldContextOrBlockPublisher", [](GameTest& fixture) {
        auto server = make_session(fixture.root(), 4, NetCompatibilityRules(15u));
        ASSERT_TRUE(server);
        std::promise<void> entered, release;
        auto enteredFuture = entered.get_future();
        auto gate = release.get_future();
        JsonRpcHandlers handlers;
        handlers["test.gate"] = [&](Json const&) -> std::expected<Json, StarException> {
            entered.set_value();
            if (gate.wait_for(std::chrono::seconds(5)) != std::future_status::ready)
                return std::unexpected(StarException("Publisher waited on a blocked RPC handler"));
            return Json(true);
        };
        ASSERT_TRUE((*server)->register_rpc_handlers(handlers));
        JsonRpc peer(fixture.root().logger());
        auto promise = peer.invoke_remote("test.gate", {});
        ASSERT_TRUE(promise);
        auto request = peer.send();
        ASSERT_TRUE(request);
        auto dispatch =
            std::async(std::launch::async, [&] { return (*server)->read_update(*request); });
        ASSERT_EQ(enteredFuture.wait_for(std::chrono::seconds(2)), std::future_status::ready);
        auto publish = std::async(std::launch::async, [&] {
            (*server)->set_admin(true);
            return (*server)->send_update(
                [&](std::shared_ptr<ClientContextUpdatePacket> const& packet)
                    -> std::expected<void, StarException> {
                    EXPECT_TRUE(
                        (*server)
                            ->is_admin());  // The enqueue callback also runs outside the data lock.
                    DataStreamReader stream(packet->updateData.span());
                    EXPECT_EQ(stream.read<ByteArray>(), ByteArray{});
                    return {};
                });
        });
        EXPECT_EQ(publish.wait_for(std::chrono::seconds(2)), std::future_status::ready);
        release.set_value();
        EXPECT_TRUE(dispatch.get());
        EXPECT_TRUE(publish.get());
        ASSERT_TRUE(
            (*server)->send_update([&](std::shared_ptr<ClientContextUpdatePacket> const& packet)
                                       -> std::expected<void, StarException> {
                DataStreamReader stream(packet->updateData.span());
                auto rpc = stream.read<ByteArray>();
                if (!rpc)
                    return std::unexpected(std::move(rpc.error()));
                return peer.receive(rpc->span());
            }));
        EXPECT_EQ(promise->result().value_or(std::nullopt), Json(true));
    });

}  // namespace
