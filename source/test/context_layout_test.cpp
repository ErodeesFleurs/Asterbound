import std;
import star.byte_array;
import star.celestial_coordinate;
import star.context_net_state;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.game_test;
import star.json;
import star.net_compatibility;
import star.player_types;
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
