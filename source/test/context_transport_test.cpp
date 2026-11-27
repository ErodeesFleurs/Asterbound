#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

import std;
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
import star.world_server;
import star.world_server_thread;
import star.world_storage;

using namespace Star;

namespace {

auto make_session(Root& root, ConnectionId id, NetCompatibilityRules rules) {
  return ServerClientContext::create(root, id, {}, rules, Uuid::nil(), "crew", "human", false, {}, {}, {});
}

std::expected<RpcPromise<Json>, StarException> invoke_ship_upgrade(ServerClientContext& server, ClientContext& client, Json const& patch) {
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
std::expected<std::optional<bool>, StarException> deliver_v14_context_update(ServerClientContext& server, ClientContext& client) {
  std::optional<bool> has_net_fields;
  auto sent = server.send_update([&](std::shared_ptr<ClientContextUpdatePacket> const& packet) -> std::expected<void, StarException> {
    DataStreamReader frame(packet->update_data.span());
    ByteArray rpc, ship, net;
    if (auto fields = frame >> rpc >> ship >> net; !fields)
      return std::unexpected(std::move(fields.error()));
    has_net_fields = !net.empty();
    return client.read_update(packet->update_data.span());
  });
  if (!sent)
    return std::unexpected(std::move(sent.error()));
  return has_net_fields;
}

const GameTestRegistration ship_upgrade_publication("ContextTransport", "ShipUpgradeRpcPublishesOnlyCommittedChanges", [](GameTest& fixture) {
  NetCompatibilityRules rules(14u);
  auto server = make_session(fixture.root(), 3, rules);
  auto client = ClientContext::create(fixture.root().logger(), Uuid::nil(), Uuid::nil(), 3, rules);
  if (!fixture.check(server && client, "create both context endpoints"))
    return;

  ShipUpgrades expected;
  expected.ship_level = 3;
  expected.max_fuel = 200;
  expected.crew_size = 4;
  expected.ship_speed = 0.5f;
  for (unsigned i = 0; i < 1024; ++i)
    expected.capabilities.add(Star::format("upgrade-rpc-capability-{}", i));
  (*server)->set_ship_upgrades(expected);
  auto initial = deliver_v14_context_update(**server, **client);
  if (!fixture.check(initial && *initial == true && (*client)->ship_upgrades() == expected, "deliver the initial upgrades"))
    return;

  auto check_patch = [&](Json const& patch, Json const& expected_reply, bool expect_delta) {
    auto call = invoke_ship_upgrade(**server, **client, patch);
    if (!fixture.check(bool(call), call ? "dispatch the RPC" : call.error().what()))
      return false;
    auto update = deliver_v14_context_update(**server, **client);
    if (!fixture.check(update && *update == expect_delta, "the RPC reply includes a net delta only for a committed change"))
      return false;
    auto reply = call->result();
    return fixture.check(reply && *reply && **reply == expected_reply, "preserve the RPC reply")
        && fixture.check((*client)->ship_upgrades() == expected, "replicate only the committed upgrade values");
  };

  if (!check_patch(JsonObject{{"shipLevel", 2}, {"crewSize", 1}, {"maxFuel", 200}, {"shipSpeed", 0.5},
        {"capabilities", JsonArray{"upgrade-rpc-capability-17", "upgrade-rpc-capability-17"}}}, Json(true), false))
    return;
  // The game fixture reports each error log as a gtest failure. Capture only
  // this thread's expected RPC diagnostic; keep all reply/delta assertions.
  testing::TestPartResultArray diagnostics;
  bool rejected;
  {
    testing::ScopedFakeTestPartResultReporter reporter(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD, &diagnostics);
    rejected = check_patch(JsonObject{{"shipLevel", 9}, {"maxFuel", 999}, {"shipSpeed", 6.5},
        {"capabilities", JsonArray{"must-not-publish", 1}}}, Json(), false);
  }
  if (!fixture.check(rejected && diagnostics.size() == 1
      && std::string_view(diagnostics.GetTestPartResult(0).message()).contains("Cannot convert from int to string"),
      "reject a malformed capability, log its type error, and leave the replicated fields unchanged"))
    return;

  expected.ship_speed = 1.5f;
  expected.capabilities.add("committed-capability");
  if (!check_patch(JsonObject{{"shipSpeed", 1.5}, {"capabilities", JsonArray{"committed-capability"}}}, Json(true), true))
    return;
  auto idle = deliver_v14_context_update(**server, **client);
  fixture.check(idle && !*idle, "do not publish an already delivered upgrade again");
});

const GameTestRegistration ship_structure_merge("ContextTransport", "ShipStructureUpgradeMergesConcurrentRpc", [](GameTest& fixture) {
  NetCompatibilityRules rules(14u);
  auto server = make_session(fixture.root(), 3, rules);
  auto client = ClientContext::create(fixture.root().logger(), Uuid::nil(), Uuid::nil(), 3, rules);
  if (!fixture.check(server && client, "create both context endpoints"))
    return;

  ShipUpgrades initial;
  initial.ship_level = 3;
  initial.max_fuel = 200;
  initial.crew_size = 2;
  initial.capabilities.add("initial-capability");
  (*server)->set_ship_upgrades(initial);
  auto first = deliver_v14_context_update(**server, **client);
  if (!fixture.check(first && *first == true, "deliver the initial context"))
    return;
  auto seed = (*server)->ship_upgrade_seed();
  auto staged = seed;
  initial.capabilities.clear();
  if (!fixture.check(seed == initial, "the ship snapshot owns all scalars and no existing capabilities"))
    return;
  auto applied = staged.apply(JsonObject{{"shipLevel", 8}, {"maxFuel", 444}, {"crewSize", 7}, {"fuelEfficiency", 1.5},
      {"shipSpeed", 9}, {"capabilities", JsonArray{"shared-capability", "structure-capability"}}});
  if (!fixture.check(applied && *applied, "stage the world upgrade without mutating the context"))
    return;

  // The world action has a snapshot, not the context lock. Interleave a real
  // RPC before publishing its staged change.
  auto call = invoke_ship_upgrade(**server, **client, JsonObject{{"shipLevel", 9}, {"maxFuel", 888}, {"crewSize", 4},
      {"shipSpeed", 1.5}, {"capabilities", JsonArray{"shared-capability", "rpc-capability"}}});
  if (!fixture.check(bool(call), call ? "dispatch the intervening RPC" : call.error().what()))
    return;
  auto rpc_update = deliver_v14_context_update(**server, **client);
  auto reply = call->result();
  if (!fixture.check(rpc_update && *rpc_update == true && reply && *reply && **reply == Json(true), "publish the RPC first"))
    return;
  (*server)->commit_ship_structure_upgrades(seed, staged);
  auto structure_update = deliver_v14_context_update(**server, **client);
  auto const& merged = (*client)->ship_upgrades();
  auto capabilities = StringSet{"initial-capability", "rpc-capability", "shared-capability", "structure-capability"};
  if (!fixture.check(structure_update && *structure_update == true && merged.ship_level == 9 && merged.crew_size == 7
        && merged.max_fuel == 888 && merged.ship_speed == 1.5f && merged.fuel_efficiency == 1.5f && merged.capabilities == capabilities,
        "merge growth and capabilities, preserve newer RPC replacements, and apply the untouched efficiency field"))
    return;

  (*server)->commit_ship_structure_upgrades(seed, staged);
  auto idle = deliver_v14_context_update(**server, **client);
  fixture.check(idle && !*idle, "a repeated merge with no net change emits no packet");
});

const GameTestRegistration stable_ship_period("ContextTransport", "PeriodicShipUpdateRetainsLargeCapabilitySet", [](GameTest& fixture) {
  auto universe = TestUniverse::create(fixture.root(), {100, 100});
  if (!fixture.check(bool(universe), universe ? "connect a local universe" : universe.error().what()))
    return;
  auto context = (*universe)->client()->client_context();
  if (!fixture.check(bool(context), "find the connected client context"))
    return;
  auto ship_world = ClientShipWorldId(context->player_uuid());
  auto warped = (*universe)->warpPlayer(ship_world);
  if (!fixture.check(warped && (*universe)->currentPlayerWorld() == WorldId(ship_world),
        warped ? "enter the player's ship" : warped.error().what()))
    return;

  JsonArray new_capabilities;
  auto capabilities = context->ship_upgrades().capabilities;
  constexpr unsigned capability_count = 1024;
  constexpr unsigned max_fuel = 65432;
  new_capabilities.reserve(capability_count);
  for (unsigned i = 0; i < capability_count; ++i) {
    auto capability = Star::format("periodic-ship-capability-{}", i);
    capabilities.add(capability);
    new_capabilities.emplace_back(std::move(capability));
  }
  auto call = context->rpc_interface()->invoke_remote("ship.applyShipUpgrades",
      JsonObject{{"maxFuel", max_fuel}, {"capabilities", std::move(new_capabilities)}});
  if (!fixture.check(bool(call), call ? "queue the ship RPC" : call.error().what()))
    return;
  auto tick_client = [&] {
    auto updated = (*universe)->update();
    return fixture.check(bool(updated), updated ? "update the connected client" : updated.error().what());
  };
  for (unsigned i = 0; i < 120 && call->status() == RpcPromiseStatus::Pending; ++i) {
    if (!tick_client())
      return;
  }
  auto reply = call->result();
  if (!fixture.check(reply && *reply && **reply == Json(true) && context->ship_upgrades().capabilities == capabilities,
        "the peer receives all initialized capabilities"))
    return;
  auto ship_level = context->ship_level();

  auto& server = *(*universe)->server();
  auto marked = server.executeForClient(context->connection_id(), [](WorldServer& world, std::shared_ptr<Player> const&) {
    return world.setProperty("ship.maxFuel", 0u);
  });
  if (!fixture.check(marked && *marked, "mark the live ship property without changing the context"))
    return;
  bool restored = false;
  for (unsigned i = 0; i < 120 && !restored; ++i) {
    if (!tick_client())
      return;
    auto checked = server.executeForClient(context->connection_id(),
        [&](WorldServer& world, std::shared_ptr<Player> const&) -> std::expected<void, StarException> {
      auto fuel = world.getProperty("ship.maxFuel");
      if (!fuel)
        return std::unexpected(std::move(fuel.error()));
      auto level = world.getProperty("ship.level");
      if (!level)
        return std::unexpected(std::move(level.error()));
      restored = *fuel == Json(max_fuel) && *level == Json(ship_level);
      return {};
    });
    if (!fixture.check(checked && *checked, "read the live ship after its update"))
      return;
  }
  fixture.check(restored && context->ship_level() == ship_level && context->ship_upgrades().capabilities == capabilities,
      "a real no-level-up period restores scalar properties without losing capabilities");
  auto closed = (*universe)->close();
  fixture.check(bool(closed), closed ? "close the universe" : closed.error().what());
});

const GameTestRegistration retry_enqueued_packets("ContextTransport", "FailedSessionRetriesOldFrameBeforeFreshChanges", [](GameTest& fixture) {
  auto& root = fixture.root();
  NetCompatibilityRules rules(15u);
  auto first = make_session(root, 1, rules);
  auto second = make_session(root, 2, rules);
  auto receiver = ClientContext::create(root.logger(), Uuid::nil(), Uuid::nil(), 2, rules);
  ASSERT_TRUE(first && second && receiver);
  auto server = UniverseConnectionServer::create(root.logger(), [](UniverseConnectionServer&, ConnectionId,
      List<std::shared_ptr<Packet>>) -> std::expected<void, StarException> {
    return std::unexpected(StarException("Unexpected inbound test packet"));
  }, 1);
  ASSERT_TRUE(server);
  auto pair = LocalPacketSocket::open_pair();
  ASSERT_TRUE((*server)->addConnection(1, UniverseConnection(std::move(pair.first))));
  UniverseConnection first_wire(std::move(pair.second));
  auto send = [&](ServerClientContext& session) {
    return session.send_update([&](std::shared_ptr<ClientContextUpdatePacket> const& packet) {
      return (*server)->enqueue_packet(session.client_id(), packet);
    });
  };

  // Actual handler fallback: no world, no entity ID, non-canonical descriptor.
  JsonObject parameters{{"paint", "red"}};
  auto call = (*receiver)->rpc_interface()->invoke_remote("world.containerPutItems", JsonObject{
      {"items", JsonArray{JsonArray{"wire", 3, parameters}, "rope"}}});
  ASSERT_TRUE(call);
  auto request = (*receiver)->write_update();
  ASSERT_TRUE(request);
  ASSERT_TRUE((*second)->read_update(*request));
  auto key = ByteArray::from_string("chunk");
  WorldChunks old_chunks{{key, ByteArray::from_string("before")}};
  (*second)->update_ship_chunks(old_chunks);
  (*second)->update_custom_world_chunks("garden", old_chunks);
  (*second)->set_admin(true);

  ASSERT_TRUE(send(**first));
  ASSERT_FALSE(send(**second)); // No registered local queue for this session yet.
  ASSERT_EQ(first_wire.receiveAny(2000), true);
  auto accepted = first_wire.pullSingle();
  ASSERT_TRUE(accepted && as<ClientContextUpdatePacket>(*accepted));
  ASSERT_TRUE(send(**first));
  EXPECT_EQ(first_wire.receiveAny(0), false);

  WorldChunks new_chunks{{key, ByteArray{}}}; // Present, zero-length chunk, not a deletion.
  (*second)->update_ship_chunks(new_chunks);
  (*second)->update_custom_world_chunks("garden", {});
  (*second)->set_admin(false);
  auto other_pair = LocalPacketSocket::open_pair();
  ASSERT_TRUE((*server)->addConnection(2, UniverseConnection(std::move(other_pair.first))));
  UniverseConnection second_wire(std::move(other_pair.second));
  ASSERT_TRUE(send(**second));
  for (bool old_frame : {true, false}) {
    ASSERT_EQ(second_wire.receiveAny(2000), true);
    auto received = second_wire.pullSingle();
    ASSERT_TRUE(received);
    auto packet = as<ClientContextUpdatePacket>(*received);
    ASSERT_TRUE(packet);
    DataStreamReader stream(packet->update_data.span());
    auto rpc = stream.read<ByteArray>();
    ASSERT_TRUE(rpc);
    EXPECT_EQ(!rpc->empty(), old_frame);
    ASSERT_TRUE((*receiver)->read_update(packet->update_data.span()));
    EXPECT_EQ((*receiver)->is_admin(), old_frame);
    EXPECT_EQ((*receiver)->pending_ship_updates(), old_frame ? old_chunks : new_chunks);
    auto world = (*receiver)->pending_custom_world_updates().find_ref("garden");
    ASSERT_TRUE(world);
    WorldChunks deletion{{key, std::nullopt}};
    EXPECT_EQ(world->get(), old_frame ? old_chunks : deletion);
    (*receiver)->acknowledge_ship_updates();
    (*receiver)->acknowledge_custom_world_updates("garden");
  }
  auto overflow = call->result();
  ASSERT_TRUE(overflow && *overflow);
  EXPECT_EQ(**overflow, (JsonArray{JsonObject{{"name", "wire"}, {"count", 3}, {"parameters", parameters}},
                                  JsonObject{{"name", "rope"}, {"count", 1}, {"parameters", JsonObject{}}}}));
  ASSERT_TRUE(send(**second));
  EXPECT_EQ(second_wire.receiveAny(0), false);
});

const GameTestRegistration legacy_custom_chunks("ContextTransport", "CustomOnlyDeltasStayOffLegacyWire", [](GameTest& fixture) {
  NetCompatibilityRules rules(14u);
  auto server = make_session(fixture.root(), 3, rules);
  ASSERT_TRUE(server);
  unsigned frames = 0;
  auto receive = [&](std::shared_ptr<ClientContextUpdatePacket> const& packet) -> std::expected<void, StarException> {
    ++frames;
    DataStreamReader stream(packet->update_data.span());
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

const GameTestRegistration world_membership("ContextTransport", "WorldHandlerNeedsCurrentClientMembership", [](GameTest& fixture) {
  auto& root = fixture.root();
  auto storage = File::ephemeral_file(root.random());
  ASSERT_TRUE(storage);
  auto world = WorldServer::create(root, Vec2U(2048, 2048), *storage);
  ASSERT_TRUE(world);
  auto settings = UniverseSettings::create(root);
  ASSERT_TRUE(settings);
  (*world)->setUniverseSettings(*settings);
  auto worker = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
  ASSERT_TRUE(worker);
  NetCompatibilityRules rules(15u);
  auto server = make_session(root, min_client_connection_id, rules);
  ASSERT_TRUE(server);
  auto added = (*worker)->addClient(min_client_connection_id, SpawnTargetPosition(1024, 1024), true, false, rules);
  ASSERT_EQ(added, true);
  (*server)->set_player_world(*worker);
  JsonRpc peer(root.logger());
  auto set_flag = [&](String const& flag) -> std::expected<void, StarException> {
    auto request = peer.invoke_remote("universe.setFlag", flag);
    if (!request) return std::unexpected(std::move(request.error()));
    auto bytes = peer.send();
    if (!bytes) return std::unexpected(std::move(bytes.error()));
    return (*server)->read_update(*bytes);
  };
  ASSERT_TRUE(set_flag("attached"));
  EXPECT_TRUE((*settings)->flags().contains("attached"));
  ASSERT_TRUE((*worker)->removeClient(min_client_connection_id));
  // The world stays alive and the session still references it. Neither is
  // proof that this client can still act on its universe settings.
  ASSERT_TRUE(set_flag("departed"));
  EXPECT_FALSE((*settings)->flags().contains("departed"));
  (*server)->clear_player_world();
  EXPECT_TRUE((*worker)->close());
});

const GameTestRegistration handler_lock_order("ContextTransport", "BlockedRpcDoesNotHoldContextOrBlockPublisher", [](GameTest& fixture) {
  auto server = make_session(fixture.root(), 4, NetCompatibilityRules(15u));
  ASSERT_TRUE(server);
  std::promise<void> entered, release;
  auto entered_future = entered.get_future();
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
  auto dispatch = std::async(std::launch::async, [&] { return (*server)->read_update(*request); });
  ASSERT_EQ(entered_future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
  auto publish = std::async(std::launch::async, [&] {
    (*server)->set_admin(true);
    return (*server)->send_update([&](std::shared_ptr<ClientContextUpdatePacket> const& packet) -> std::expected<void, StarException> {
      EXPECT_TRUE((*server)->is_admin()); // The enqueue callback also runs outside the data lock.
      DataStreamReader stream(packet->update_data.span());
      EXPECT_EQ(stream.read<ByteArray>(), ByteArray{});
      return {};
    });
  });
  EXPECT_EQ(publish.wait_for(std::chrono::seconds(2)), std::future_status::ready);
  release.set_value();
  EXPECT_TRUE(dispatch.get());
  EXPECT_TRUE(publish.get());
  ASSERT_TRUE((*server)->send_update([&](std::shared_ptr<ClientContextUpdatePacket> const& packet) -> std::expected<void, StarException> {
    DataStreamReader stream(packet->update_data.span());
    auto rpc = stream.read<ByteArray>();
    if (!rpc) return std::unexpected(std::move(rpc.error()));
    return peer.receive(rpc->span());
  }));
  EXPECT_EQ(promise->result().value_or(std::nullopt), Json(true));
});

} // namespace
