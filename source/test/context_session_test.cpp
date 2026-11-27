import std;
import star.algorithm;
import star.byte_array;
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
import star.net_packets;
import star.player;
import star.player_factory;
import star.player_storage;
import star.player_universe_map;
import star.root;
import star.server_client_context;
import star.set;
import star.string;
import star.system_world;
import star.system_world_client;
import star.test_universe;
import star.universe_client;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.warping;
import star.world_server;
import star.world_server_thread;
#include "gtest/gtest.h"

using namespace Star;

namespace {
auto create_context(GameTest& fixture) {
  return ServerClientContext::create(fixture.root(), 1, {}, NetCompatibilityRules(15u), Uuid::nil(), "player", "human", true, {}, {}, {});
}

const GameTestRegistration online_map("UniverseMap", "OnlineReloadRollbackAndServerPartition", [](GameTest& fixture) {
  auto& root = fixture.root();
  auto universe = TestUniverse::create(root, {100, 100});
  if (!fixture.check(bool(universe), universe ? "connect local universe" : universe.error().what())) return;
  auto close = make_scope_exit([&] { fixture.check(bool((*universe)->close()), "close local universe"); });
  auto client = (*universe)->client();
  auto player = client->mainPlayer();
  auto session = client->client_context();
  auto system = client->systemWorldClient();
  auto storage = client->player_storage();
  auto original_id = player->uuid();
  if (!fixture.check(original_id && session && system, "player has a connected system world")) return;
  auto server_id = session->server_uuid();
  Uuid second_id(root.random());
  CelestialCoordinate const first(Vec3I(121, -45, 9)), second(Vec3I(122, -45, 9)), restored(Vec3I(123, -45, 9));
  auto visit = [&](CelestialCoordinate const& location) {
    auto started = std::make_shared<SystemWorldStartPacket>(location.location(), List<ByteArray>{}, List<ByteArray>{},
        std::pair{*original_id, SystemLocation{Vec2F{0, 0}}});
    auto handled = system->handleIncomingPacket(std::move(started));
    return fixture.check(handled && *handled, handled ? "system start handled" : handled.error().what());
  };
  auto original = player->disk_store();
  if (!fixture.check(bool(original), "save original player template") || !visit(first)) return;
  auto other = original->set("uuid", second_id.hex()).and_then([](Json const& save) {
    return save.set("universeMap", JsonObject{});
  });
  if (!fixture.check(bool(other), "prepare second character")) return;
  auto switched = client->reloadPlayer(*other, second_id);
  if (!fixture.check(switched && *switched && player->uuid() == second_id, switched ? "switch to second character" : switched.error().what())
      || !visit(second)) return;
  // Fail after the incoming map section has been decoded, forcing the real restore path.
  auto broken = original->set("codexes", false);
  if (!fixture.check(broken && !client->reloadPlayer(*broken, *original_id) && player->uuid() == second_id,
      "late failure restores the second player") || !visit(restored)) return;
  if (!fixture.check(bool(storage->save_player(*player)), "persist exploration after rollback")) return;
  auto directory = File::relative_to((*universe)->storage_directory(), "player");
  auto load_map = [&](Uuid const& id) {
    auto file = VersionedJson::read_file(File::relative_to(directory, id.hex() + ".player"));
    return std::move(file).and_then([](VersionedJson const& save) { return save.content.get("universeMap"); })
        .and_then(PlayerUniverseMap::create);
  };
  auto first_map = load_map(*original_id);
  auto second_map = load_map(second_id);
  if (!fixture.check(bool(first_map), first_map ? "decode first saved map" : first_map.error().what())
      || !fixture.check(bool(second_map), second_map ? "decode second saved map" : second_map.error().what())) return;
  first_map->set_server_uuid(server_id);
  second_map->set_server_uuid(server_id);
  if (!fixture.check(first_map->is_mapped(first) == true && first_map->is_mapped(second) == false
      && first_map->is_mapped(restored) == false && second_map->is_mapped(second) == true
      && second_map->is_mapped(restored) == true, "post-switch and post-rollback system packets persist only to their owner")) return;

  if (!fixture.check(bool(client->disconnect()) && !player->universe_map()->is_mapped(second),
      "disconnect leaves no active server for non-null coordinates")) return;
  auto other_session = ClientContext::create(root.logger(), Uuid(root.random()), second_id, 1, {});
  if (!fixture.check(bool(other_session), "create a distinct server session")) return;
  player->set_client_context(*other_session);
  if (!fixture.check(player->universe_map()->is_mapped(second) == false, "a different server starts unexplored")) return;
  player->set_client_context(session);
  fixture.check(player->universe_map()->is_mapped(second) == true, "reselecting the first server restores its saved partition");
  player->set_client_context({});
});

const GameTestRegistration persisted_state("ContextSession", "LateLoadErrorLeavesAllPersistedFieldsUnchanged", [](GameTest& fixture) {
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

const GameTestRegistration sub_world_handles("ContextSession", "NullAndClearEraseOnlyTheSelectedSubWorld", [](GameTest& fixture) {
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

const GameTestRegistration unanimated_character_warp("CharacterSession", "UnanimatedWarpRejectsStaleCharacterRequests", [](GameTest& fixture) {
  auto universe = TestUniverse::create(fixture.root(), {100, 100});
  ASSERT_TRUE(universe) << universe.error().what();
  auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
  auto client = (*universe)->client();
  auto original = client->mainPlayer();
  auto until = [&](auto ready) -> std::expected<void, StarException> {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (!ready()) {
      if (std::chrono::steady_clock::now() >= deadline)
        return std::unexpected(StarException("Timed out waiting for the character warp"));
      if (auto tick = (*universe)->update(); !tick)
        return tick;
    }
    return {};
  };
  ASSERT_TRUE(until([&] { return original->inWorld() && !original->is_teleporting(); }));
  auto uuid = Uuid(fixture.root().random());
  auto save = original->disk_store().and_then([&](Json const& data) { return data.set("uuid", uuid.hex()); });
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
  ASSERT_TRUE(client->warpPlayer(WarpToWorld(destination), false));
  auto stale = client->request_character(UniverseClient::CharacterOperation::Control, uuid);
  ASSERT_TRUE(until([&] { return stale.finished() == true; }));
  EXPECT_EQ(stale.succeeded(), false);
  EXPECT_EQ(client->mainPlayer(), original);
  ASSERT_TRUE(until([&] {
    return client->player_world() == destination && original->inWorld() && !original->is_teleporting();
  }));
  auto retry = client->request_character(UniverseClient::CharacterOperation::Control, uuid);
  ASSERT_TRUE(until([&] { return retry.finished() == true; }));
  EXPECT_EQ(retry.succeeded(), true);
  EXPECT_EQ(client->mainPlayer()->uuid(), uuid);
});
}
