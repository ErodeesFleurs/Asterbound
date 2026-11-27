import std;
import star.byte_array;
import star.celestial_coordinate;
import star.context_net_state;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.game_test;
import star.hash;
import star.json;
import star.list;
import star.net_compatibility;
import star.player_types;
import star.player_universe_map;
import star.string;
import star.uuid;
import star.vector;
import star.warping;
import star.world_storage;
#include "gtest/gtest.h"

using namespace Star;

static_assert(!std::is_move_constructible_v<ContextNetState> && !std::is_copy_constructible_v<ContextNetState>);

const GameTestRegistration ship_upgrade_wire("ShipUpgrades", "ShipUpgradeKeysAndWireOrder", [](GameTest&) {
  Json document = JsonObject{{"shipLevel", 2}, {"maxFuel", 3000}, {"crewSize", 5},
      {"fuelEfficiency", 1.25}, {"shipSpeed", 1.5}, {"capabilities", JsonArray{"teleport"}}};
  ShipUpgrades upgrades;
  auto applied = upgrades.apply(document);
  if (!GameTest::check(applied && *applied, "upgrade patch changes the default ship"))
    return;
  auto saved = upgrades.to_json();
  GameTest::check(saved == document, "save retains the upgrade keys and fractional floats");
  auto round_trip = ShipUpgrades::create(saved);
  if (!GameTest::check(round_trip.has_value(), "saved ship upgrades load"))
    return;
  GameTest::check(*round_trip == upgrades, "loaded ship upgrades match the patched value");

  DataStreamBuffer legacy;
  if (!GameTest::check((legacy << 2u << 3000u << 5u << 1.25f << 1.5f << StringSet{"teleport"}).has_value(),
          "legacy fields encode"))
    return;
  auto encoded = DataStreamBuffer::serialize(*round_trip);
  if (!GameTest::check(encoded.has_value(), "ship upgrades encode"))
    return;
  GameTest::check(*encoded == legacy.data(), "upgrade wire bytes retain the legacy field order");

  ShipUpgrades previous;
  previous.ship_level = 9;
  previous.capabilities.insert("old");
  auto decoded = previous;
  for (std::size_t size = 0; size < legacy.size(); ++size) {
    DataStreamReader reader(legacy.span().first(size));
    if (!GameTest::check(!reader.read(decoded) && decoded == previous,
            "each truncated wire prefix must fail without replacing the previous value"))
      return;
  }
  if (!GameTest::check(DataStreamBuffer::deserialize(decoded, legacy.span()).has_value(), "complete legacy upgrade decodes"))
    return;
  GameTest::check(decoded == upgrades, "decoded legacy upgrade matches the patched value");
});

const GameTestRegistration ship_upgrade_unsigned("ShipUpgrades", "ShipUpgradeUnsignedJsonBounds", [](GameTest&) {
  constexpr unsigned maximum = std::numeric_limits<unsigned>::max();
  constexpr auto above_maximum = std::uint64_t{maximum} + 1;
  auto boundary = JsonObject{{"shipLevel", maximum}, {"maxFuel", static_cast<double>(maximum)}, {"crewSize", 10.0}};
  auto loaded = ShipUpgrades::create(boundary);
  if (!GameTest::check(loaded && loaded->ship_level == maximum && loaded->max_fuel == maximum && loaded->crew_size == 10,
          "integer and exact float JSON values are accepted up to the unsigned maximum"))
    return;

  ShipUpgrades upgrades;
  auto changed = upgrades.apply(boundary);
  GameTest::check(changed && *changed && upgrades == *loaded, "patch accepts the same unsigned boundaries as load");
  for (std::string_view key : {"shipLevel", "maxFuel", "crewSize"}) {
    for (auto const& invalid : std::array<Json, 7>{-1, -0.5, 1.25, above_maximum, static_cast<double>(above_maximum), false, "1"}) {
      Json patch = JsonObject{{key, invalid}, {"shipSpeed", 3.5}, {"capabilities", JsonArray{"new"}}};
      GameTest::check(!ShipUpgrades::create(patch), "load rejects an invalid unsigned field");
      GameTest::check(!upgrades.apply(patch) && upgrades == *loaded, "patch rejects an invalid unsigned field without changes");
    }
  }

  Json null_fields = JsonObject{{"shipLevel", Json()}, {"maxFuel", Json()}, {"crewSize", Json()},
      {"fuelEfficiency", Json()}, {"shipSpeed", Json()}};
  for (auto const& config : {Json(), Json(JsonObject{}), null_fields}) {
    auto defaults = ShipUpgrades::create(config);
    GameTest::check(defaults && *defaults == ShipUpgrades(), "missing or null scalar fields use load defaults");
  }
  auto unchanged = upgrades.apply(null_fields);
  GameTest::check(unchanged && !*unchanged && upgrades == *loaded, "null scalar fields leave existing upgrades alone");
});

const GameTestRegistration ship_upgrade_patch("ShipUpgrades", "ShipUpgradePatchChangesAtomically", [](GameTest&) {
  ShipUpgrades upgrades;
  upgrades.ship_level = 3;
  upgrades.max_fuel = 3000;
  upgrades.crew_size = 4;
  upgrades.capabilities.insert("existingShipCapability");
  auto previous = upgrades;

  for (auto const& invalid : std::array<Json, 3>{JsonArray{"new", false}, Json(), "new"}) {
    Json patch = JsonObject{{"shipLevel", 99}, {"capabilities", invalid}};
    GameTest::check(!ShipUpgrades::create(patch), "load rejects malformed capability arrays and explicit null");
    GameTest::check(!upgrades.apply(patch) && upgrades == previous, "invalid late capability does not partially apply the patch");
  }

  Json no_op = JsonObject{{"shipLevel", 2}, {"maxFuel", 3000}, {"crewSize", 1}, {"fuelEfficiency", 1},
      {"shipSpeed", 0}, {"capabilities", JsonArray{"existingShipCapability", "existingShipCapability"}}};
  for (auto const& patch : {Json(JsonObject{}), Json(JsonObject{{"capabilities", JsonArray{}}}), no_op}) {
    auto unchanged = upgrades.apply(patch);
    GameTest::check(unchanged && !*unchanged && upgrades == previous, "missing, empty, or duplicate capabilities are unchanged");
  }

  Json patch = JsonObject{{"shipLevel", 2}, {"maxFuel", 1000.0}, {"crewSize", 5.0}, {"fuelEfficiency", -0.5},
      {"shipSpeed", -1.5}, {"capabilities", JsonArray{"existingShipCapability", "newShipCapability", "newShipCapability"}}};
  auto changed = upgrades.apply(patch);
  GameTest::check(changed && *changed, "applying new values and capabilities reports a change");
  GameTest::check(upgrades.ship_level == 3 && upgrades.max_fuel == 1000 && upgrades.crew_size == 5,
      "level and crew only increase, but fuel can be replaced");
  GameTest::check(upgrades.fuel_efficiency == -0.5f && upgrades.ship_speed == -1.5f,
      "signed fractional efficiency and speed are preserved");
  GameTest::check(upgrades.capabilities == StringSet{"existingShipCapability", "newShipCapability"},
      "capability patches union and deduplicate strings");
  auto unchanged = upgrades.apply(patch);
  GameTest::check(unchanged && !*unchanged, "reapplying the same patch reports no change");

  auto capability_only = upgrades.apply(JsonObject{{"capabilities", JsonArray{"capabilityOnlyChange"}}});
  GameTest::check(capability_only && *capability_only && upgrades.capabilities.contains("capabilityOnlyChange"),
      "adding only a capability reports a change");
});

const GameTestRegistration universe_map_disconnected("UniverseMap", "DisconnectedAndNilServer", [](GameTest&) {
  PlayerUniverseMap map;
  auto const& view = std::as_const(map);
  CelestialCoordinate system(Vec3I(1, 2, 3));
  CelestialCoordinate planet(system.location(), 4);
  OrbitBookmark orbit{planet, "Planet", "Orbit", "/orbit.png"};
  TeleportBookmark teleport{{InstanceWorldId("outpost"), SpawnTargetUniqueEntity("gate")}, "Gate", "Teleport", "/gate.png"};
  auto disconnected_orbits = view.orbit_bookmarks_json();
  GameTest::check(disconnected_orbits && disconnected_orbits->empty(),
      "the global orbit list is empty without an active server");
  GameTest::check(view.is_mapped(CelestialCoordinate()) == false && map.add_mapped_coordinate(CelestialCoordinate()),
      "a null coordinate is unmapped and adding it is a no-op even while disconnected");
  GameTest::check(!view.is_mapped(system) && !view.mapped_objects_json(system) && !view.system_bookmarks_json(system)
          && !view.has_world_bookmark(planet) && !view.has_teleport_bookmark(teleport)
          && !view.teleport_bookmarks() && !view.teleport_bookmarks_json(),
      "the remaining queries require an active server");
  GameTest::check(!map.add_orbit_bookmark(system, orbit) && !map.remove_orbit_bookmark(system, orbit)
          && !map.add_teleport_bookmark(teleport) && !map.remove_teleport_bookmark(teleport)
          && !map.add_mapped_coordinate(system) && !map.add_mapped_object(system, Uuid::nil(), "ship")
          && !map.remove_mapped_object(system, Uuid::nil())
          && !map.filter_mapped_objects(system, [](Uuid const&) { return true; }),
      "map mutations fail without an active server");
  WarpAction warp = WarpToWorld(teleport.target.first, teleport.target.second);
  GameTest::check(!map.invalidate_warp_action(warp) && map.invalidate_warp_action(WarpAlias::OwnShip),
      "only world warp invalidation requires an active server");
  GameTest::check(view.to_json() == Json(JsonObject{}), "failed disconnected operations create no entries");

  map.set_server_uuid(Uuid::nil());
  if (!GameTest::check(map.add_orbit_bookmark(system, orbit) == true
          && map.add_teleport_bookmark(teleport) == true && view.has_world_bookmark(planet) == true,
          "an engaged nil UUID is an active local universe"))
    return;
  auto saved = view.to_json();
  map.set_server_uuid(std::nullopt);
  auto disconnected_save = view.to_json();
  GameTest::check(!view.has_world_bookmark(planet) && saved && disconnected_save && *saved == *disconnected_save,
      "disconnect unselects the map without removing saved local data");
  map.set_server_uuid(Uuid::nil());
  GameTest::check(view.has_teleport_bookmark(teleport) == true && map.invalidate_warp_action(warp)
          && view.has_teleport_bookmark(teleport) == false && view.has_world_bookmark(planet) == true,
      "reselecting the nil UUID restores bookmarks and invalidation removes only the matching teleport");
});

const GameTestRegistration universe_map_remove("UniverseMap", "RemovalDoesNotDiscoverSystems", [](GameTest&) {
  PlayerUniverseMap map;
  map.set_server_uuid(Uuid::nil());
  CelestialCoordinate system(Vec3I(11, 13, 17));
  CelestialCoordinate planet(system.location(), 2);
  CelestialCoordinate moon(system.location(), 2, 1);
  CelestialCoordinate unseen(Vec3I(19, 23, 29));
  OrbitBookmark bookmark{planet, "Target", "First", "/first.png"};
  OrbitBookmark same_target{planet, "Other label", "Second", "/second.png"};
  auto initial = map.to_json();
  auto removed_unseen = map.remove_orbit_bookmark(unseen, bookmark);
  auto after = map.to_json();
  GameTest::check(removed_unseen == false && map.is_mapped(unseen) == false && initial && after && *initial == *after,
      "missing bookmark removal does not discover or persist an unseen system");
  GameTest::check(!map.remove_orbit_bookmark(CelestialCoordinate(), bookmark)
          && !map.add_orbit_bookmark(CelestialCoordinate(), bookmark),
      "null system bookmark mutations remain invalid");
  GameTest::check(map.add_orbit_bookmark(system, bookmark) == true
          && map.add_orbit_bookmark(system, same_target) == false
          && map.remove_orbit_bookmark(system, same_target) == true
          && map.remove_orbit_bookmark(system, bookmark) == false,
      "orbit insertion, deduplication and removal match by target only");
  auto objects = map.mapped_objects_json(system);
  auto bookmarks = map.system_bookmarks_json(system);
  GameTest::check(map.is_mapped(system) == true && map.is_mapped(planet) == false
          && objects == Json(JsonObject{}) && bookmarks && bookmarks->empty(),
      "removing the last bookmark does not unmap the now-empty system");
  auto saved = map.to_json();
  if (!GameTest::check(saved.has_value(), "the empty mapped system saves"))
    return;
  auto restored = PlayerUniverseMap::create(*saved);
  if (!GameTest::check(restored.has_value(), "the empty mapped system survives a save/load"))
    return;
  restored->set_server_uuid(Uuid::nil());
  GameTest::check(restored->is_mapped(system) == true && restored->is_mapped(unseen) == false,
      "after reload, an empty mapped system is distinct from an unseen system");
  GameTest::check(restored->add_mapped_coordinate(moon) && restored->is_mapped(planet) == true
          && restored->is_mapped(moon) == true,
      "mapping a moon adds its parent planet");
});

const GameTestRegistration universe_map_legacy("UniverseMap", "LegacyJsonShapeAndDuplicates", [](GameTest&) {
  auto const server_key = Uuid::nil().hex();
  String const ship_key = "00000000000000000000000000000001";
  String const station_key = "00000000000000000000000000000002";
  String const drone_key = "00000000000000000000000000000003";
  CelestialCoordinate system(Vec3I(-5, 7, 9));
  CelestialCoordinate planet(system.location(), 2);
  Json const location = JsonArray{-5, 7, 9};
  Json const orbit_first = JsonObject{{"target", planet.to_json()}, {"targetName", "Planet"},
      {"bookmarkName", "First orbit"}, {"icon", "/planet.png"}};
  Json const orbit_second = JsonObject{{"target", planet.to_json()}, {"targetName", "Changed"},
      {"bookmarkName", "Second orbit"}, {"icon", "/other.png"}};
  Json const orbit_uuid = JsonObject{{"target", station_key}, {"targetName", "Station"},
      {"bookmarkName", "Station orbit"}, {"icon", "/station.png"}};
  Json const teleport_target = JsonArray{"InstanceWorld:outpost:-:-", "gate"};
  Json const teleport_first = JsonObject{{"target", teleport_target}, {"targetName", "Gate"},
      {"bookmarkName", "First teleport"}, {"icon", "/gate.png"}};
  Json const teleport_second = JsonObject{{"target", teleport_target}, {"targetName", "Changed"},
      {"bookmarkName", "Second teleport"}, {"icon", "/other.png"}};
  Json const station_orbit = JsonObject{{"target", planet.to_json()}, {"direction", -1},
      {"enterTime", 2.5}, {"enterPosition", JsonArray{3.5, 4.5}}};
  Json const parameters = JsonObject{{"title", "Station"}, {"nested", JsonArray{false, JsonObject{{"value", 11}}}}};
  Json const ship = JsonObject{{"typeName", "ship"}, {"orbit", Json()}};
  Json const station = JsonObject{{"typeName", "station"}, {"orbit", station_orbit}, {"parameters", parameters}};
  Json const drone = JsonObject{{"typeName", "drone"}, {"orbit", Json()}, {"parameters", Json()}};
  Json const overwritten_system = JsonObject{{"mappedPlanets", JsonArray{}}, {"mappedObjects", JsonObject{}},
      {"bookmarks", JsonArray{orbit_second}}};
  Json const latest_system = JsonObject{{"mappedPlanets", JsonArray{planet.to_json(), planet.to_json()}},
      {"mappedObjects", JsonObject{{ship_key, ship}, {station_key, station}, {drone_key, drone}}},
      {"bookmarks", JsonArray{orbit_uuid, orbit_first, orbit_second}}};
  Json const legacy = JsonObject{{server_key,
      JsonObject{{"systems", JsonArray{JsonArray{location, overwritten_system}, JsonArray{location, latest_system}}},
          {"teleportBookmarks", JsonArray{teleport_first, teleport_second}}}}};
  auto loaded = PlayerUniverseMap::create(legacy);
  if (!GameTest::check(loaded.has_value(), "legacy JSON including duplicate entries decodes"))
    return;
  loaded->set_server_uuid(Uuid::nil());
  Json const expected_objects = JsonObject{
      {ship_key, JsonObject{{"typeName", "ship"}, {"orbit", Json()}, {"parameters", JsonObject{}}}},
      {station_key, station},
      {drone_key, JsonObject{{"typeName", "drone"}, {"orbit", Json()}, {"parameters", JsonObject{}}}}};
  Json const expected_system = JsonObject{{"mappedPlanets", JsonArray{planet.to_json()}},
      {"mappedObjects", expected_objects}, {"bookmarks", JsonArray{orbit_first, orbit_uuid}}};
  Json const expected_save = JsonObject{{server_key, JsonObject{
      {"systems", JsonArray{JsonArray{location, expected_system}}}, {"teleportBookmarks", JsonArray{teleport_first}}}}};
  GameTest::check(loaded->to_json() == expected_save,
      "legacy save retains key and array shape, last system, first matching bookmark and empty parameter defaults");
  GameTest::check(loaded->mapped_objects_json(system) == expected_objects
          && loaded->system_bookmarks_json(system) == JsonArray{orbit_first, orbit_uuid}
          && loaded->teleport_bookmarks_json() == JsonArray{teleport_first}
          && loaded->orbit_bookmarks_json() == List<std::pair<Vec3I, Json>>{{system.location(), orbit_first}, {system.location(), orbit_uuid}},
      "owned JSON exports preserve the legacy projection and ordering");
  auto same_teleport = TeleportBookmark::from_json(teleport_second);
  auto owned = loaded->teleport_bookmarks();
  GameTest::check(same_teleport && loaded->has_teleport_bookmark(*same_teleport) == true
          && loaded->remove_teleport_bookmark(*same_teleport) == true
          && owned && owned->size() == 1 && owned->front().bookmark_name == "First teleport",
      "teleport membership is target-only and the UI snapshot outlives its removal");
  GameTest::check(!PlayerUniverseMap::create(JsonArray{}) && PlayerUniverseMap::create(Json()),
      "wrong root types fail while a null root remains an empty map");
});

const GameTestRegistration universe_map_filter("UniverseMap", "ObjectFilterRetainsMappedSystem", [](GameTest&) {
  PlayerUniverseMap map;
  map.set_server_uuid(Uuid::nil());
  CelestialCoordinate system(Vec3I(31, 37, 41));
  List<Uuid> keys;
  keys.reserve(16);
  std::array<bool, 4096> keep{};
  for (std::size_t candidate = 0; candidate < keep.size() && keys.size() < 16; ++candidate) {
    std::array<char, uuid_size> bytes{};
    bytes[0] = static_cast<char>(candidate / 128);
    bytes[1] = static_cast<char>(candidate % 128);
    auto key = Uuid::from_bytes(bytes);
    if (!GameTest::check(key.has_value(), "map object fixture UUID decodes"))
      return;
    // Force a cluster crossing bucket zero at the tested table sizes.
    if ((ValueHash<Uuid>{}(*key) & 63) != 63)
      continue;
    if (!GameTest::check(map.add_mapped_object(system, *key, "ship").has_value(), "map object fixture inserts"))
      return;
    keep[candidate] = keys.size() % 2 == 0;
    keys.push_back(*key);
  }
  if (!GameTest::check(keys.size() == 16, "fixture finds a wrapping cluster"))
    return;
  auto filtered = map.filter_mapped_objects(system, [&](Uuid const& uuid) {
    auto bytes = uuid.span();
    return keep[static_cast<std::size_t>(bytes[0]) * 128 + static_cast<std::size_t>(bytes[1])];
  });
  auto objects = map.mapped_objects_json(system);
  if (!GameTest::check(filtered && objects, "predicate filter and mapped object export succeed"))
    return;
  for (std::size_t index = 0; index < keys.size(); ++index)
    GameTest::check(objects->contains(keys[index].hex()) == (index % 2 == 0),
        "filter neither skips a displaced object nor removes a retained object");
  GameTest::check(map.filter_mapped_objects(system, [](Uuid const&) { return false; })
          && map.is_mapped(system) == true && map.mapped_objects_json(system) == Json(JsonObject{}),
      "filtering every object out leaves an empty mapped system");
});

TEST(ContextLayout, FullRecordMatchesLegacySixFieldOrder) {
  for (auto version : {14u, 15u}) {
    NetCompatibilityRules rules(version);
    ContextNetState sender, scratch, receiver;
    ASSERT_TRUE(sender.initialize());
    ASSERT_TRUE(scratch.initialize());
    std::optional<std::pair<WarpAction, WarpMode>> orbit(std::in_place, WarpAlias::OwnShip, WarpMode::DeployOnly);
    WorldId world = InstanceWorldId("mission");
    EntityDamageTeam team(TeamType::PVP, 23);
    ShipUpgrades upgrades;
    upgrades.max_fuel = 112;
    upgrades.capabilities.insert("teleport");
    CelestialCoordinate coordinate(Vec3I(1, 2, 3), 4, 5);
    sender.orbit_warp_action.set(orbit);
    sender.player_world_id.set(world);
    sender.is_admin.set(true);
    sender.team.set(team);
    sender.ship_upgrades.set(upgrades);
    sender.ship_coordinate.set(coordinate);

    DataStreamBuffer legacy;
    legacy.set_stream_compatibility_version(rules);
    ASSERT_TRUE(legacy << true << orbit << world << true << team << upgrades << coordinate);
    auto record = sender.group.write_net_state(0, rules);
    ASSERT_TRUE(record);
    EXPECT_EQ(record->first, legacy.data());
    ASSERT_TRUE(scratch.stage_update(legacy.span(), rules));
    EXPECT_FALSE(receiver.is_admin.get());
    scratch.publish_to(receiver);
    EXPECT_EQ(receiver.orbit_warp_action.get(), orbit);
    EXPECT_EQ(receiver.player_world_id.get(), world);
    EXPECT_TRUE(receiver.is_admin.get());
    EXPECT_EQ(receiver.team.get(), team);
    EXPECT_EQ(receiver.ship_upgrades.get(), upgrades);
    EXPECT_EQ(receiver.ship_coordinate.get(), coordinate);
  }
}

TEST(ContextLayout, RejectedAndAbandonedFieldsDoNotLeakIntoSparseDelta) {
  ContextNetState scratch, receiver;
  ASSERT_TRUE(scratch.initialize());
  receiver.ship_coordinate.set(CelestialCoordinate(Vec3I(-1, -2, -3)));
  DataStreamBuffer admin;
  ASSERT_TRUE(admin << false);
  ASSERT_TRUE(admin.write_vlq_u(3));
  ASSERT_TRUE(admin << true);
  ASSERT_TRUE(admin.write_vlq_u(0));

  DataStreamBuffer upgrade;
  ShipUpgrades upgrades;
  upgrades.capabilities.insert("teleport");
  ASSERT_TRUE(upgrade << false);
  ASSERT_TRUE(upgrade.write_vlq_u(5));
  ASSERT_TRUE(upgrade << upgrades);
  ASSERT_TRUE(upgrade.write_vlq_u(0));

  // A valid but unpublished delta, a late failure and trailing bytes must
  // each leave the live receiver untouched on the next successful delta.
  for (auto extra : {0, -1, 1}) {
    auto bytes = admin.data();
    if (extra < 0)
      bytes.remove_suffix(1);
    if (extra > 0)
      bytes.push_back('x');
    auto staged = scratch.stage_update(bytes.span(), {});
    ASSERT_EQ(staged.has_value(), extra == 0);
    if (!staged)
      scratch.publish_to(receiver);
    ASSERT_TRUE(scratch.stage_update(upgrade.span(), {}));
    scratch.publish_to(receiver);
    EXPECT_FALSE(receiver.is_admin.get());
    EXPECT_EQ(receiver.ship_upgrades.get(), upgrades);
    EXPECT_EQ(receiver.ship_coordinate.get(), CelestialCoordinate(Vec3I(-1, -2, -3)));
  }
}

TEST(ContextLayout, ChunkDifferenceDistinguishesMissingDeletedAndEmpty) {
  auto key = ByteArray::from_string("sector");
  auto data = ByteArray::from_string("contents");
  std::array<WorldChunks, 4> snapshots{{{}, {{key, std::nullopt}}, {{key, ByteArray{}}}, {{key, data}}}};
  // Rows are the old key, columns the new key: absent, tombstone, empty, data.
  constexpr bool emits[4][4] = {
      {false, false, true, true}, {true, false, true, true},
      {true, true, false, true}, {true, true, true, false}};
  for (std::size_t before = 0; before < snapshots.size(); ++before) {
    for (std::size_t after = 0; after < snapshots.size(); ++after) {
      auto delta = WorldStorage::get_world_chunks_update(snapshots[before], snapshots[after]);
      ASSERT_EQ(delta.contains(key), emits[before][after]) << before << " -> " << after;
      if (emits[before][after]) {
        auto it = delta.find(key);
        if (after < 2)
          EXPECT_FALSE(it->second);
        else
          EXPECT_EQ(it->second, snapshots[after].find(key)->second);
      }
    }
  }
  WorldChunks pending{{ByteArray::from_string("unchanged"), data}};
  ASSERT_TRUE(WorldStorage::accumulate_world_chunks_update(pending, snapshots[0], snapshots[3]));
  ASSERT_TRUE(WorldStorage::accumulate_world_chunks_update(pending, snapshots[3], snapshots[0]));
  EXPECT_FALSE(WorldStorage::accumulate_world_chunks_update(pending, snapshots[0], snapshots[1]));
  WorldChunks expected{{ByteArray::from_string("unchanged"), data}, {key, std::nullopt}};
  EXPECT_EQ(pending, expected);
}
