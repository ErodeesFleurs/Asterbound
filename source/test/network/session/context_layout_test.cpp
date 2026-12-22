import std;
import star.algorithm;
import star.byte_array;
import star.celestial_coordinate;
import star.context_net_state;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.format;
import star.game_types;
import star.hash;
import star.json;
import star.list;
import star.net_compatibility;
import star.player_types;
import star.player_universe_map;
import star.string;
import star.test_check;
import star.uuid;
import star.vector;
import star.warping;
import star.world_storage;

#include "gtest/gtest.h"

using namespace Star;

static_assert(!std::is_move_constructible_v<ContextNetState> &&
              !std::is_copy_constructible_v<ContextNetState>);

TEST(ShipUpgrades, ShipUpgradeKeysAndWireOrder) {
    Json document = JsonObject{{"shipLevel", 2},   {"maxFuel", 3000},
                               {"crewSize", 5},    {"fuelEfficiency", 1.25},
                               {"shipSpeed", 1.5}, {"capabilities", JsonArray{"teleport"}}};
    ShipUpgrades upgrades;
    auto applied = upgrades.apply(document);
    if (!test_check(applied && *applied, "upgrade patch changes the default ship"))
        return;
    auto saved = upgrades.to_json();
    test_check(saved == document, "save retains the upgrade keys and fractional floats");
    auto roundTrip = ShipUpgrades::create(saved);
    if (!test_check(roundTrip.has_value(), "saved ship upgrades load"))
        return;
    test_check(*roundTrip == upgrades, "loaded ship upgrades match the patched value");

    DataStreamBuffer legacy;
    if (!test_check((legacy << 2u << 3000u << 5u << 1.25f << 1.5f << StringSet{"teleport"})
                             .has_value(),
                         "legacy fields encode"))
        return;
    auto encoded = DataStreamBuffer::serialize(*roundTrip);
    if (!test_check(encoded.has_value(), "ship upgrades encode"))
        return;
    test_check(*encoded == legacy.data(),
                    "upgrade wire bytes retain the legacy field order");

    ShipUpgrades previous;
    previous.shipLevel = 9;
    previous.capabilities.insert("old");
    auto decoded = previous;
    for (std::size_t size = 0; size < legacy.size(); ++size) {
        DataStreamReader reader(legacy.span().first(size));
        if (!test_check(!reader.read(decoded) && decoded == previous,
                             "each truncated wire prefix must fail without replacing the "
                             "previous value"))
            return;
    }
    if (!test_check(DataStreamBuffer::deserialize(decoded, legacy.span()).has_value(),
                         "complete legacy upgrade decodes"))
        return;
    test_check(decoded == upgrades, "decoded legacy upgrade matches the patched value");
}

TEST(ShipUpgrades, ShipUpgradeUnsignedJsonBounds) {
    constexpr unsigned MAXIMUM = std::numeric_limits<unsigned>::max();
    constexpr auto ABOVE_MAXIMUM = std::uint64_t{MAXIMUM} + 1;
    auto boundary = JsonObject{{"shipLevel", MAXIMUM},
                               {"maxFuel", static_cast<double>(MAXIMUM)},
                               {"crewSize", 10.0}};
    auto loaded = ShipUpgrades::create(boundary);
    if (!test_check(loaded && loaded->shipLevel == MAXIMUM && loaded->maxFuel == MAXIMUM &&
                             loaded->crewSize == 10,
                         "integer and exact float JSON values are accepted up to the unsigned "
                         "maximum"))
        return;

    ShipUpgrades upgrades;
    auto changed = upgrades.apply(boundary);
    test_check(changed && *changed && upgrades == *loaded,
                    "patch accepts the same unsigned boundaries as load");
    for (std::string_view key : {"shipLevel", "maxFuel", "crewSize"}) {
        for (auto const& invalid :
             std::array<Json, 7>{-1, -0.5, 1.25, ABOVE_MAXIMUM,
                                 static_cast<double>(ABOVE_MAXIMUM), false, "1"}) {
            Json patch = JsonObject{{key, invalid},
                                    {"shipSpeed", 3.5},
                                    {"capabilities", JsonArray{"new"}}};
            test_check(!ShipUpgrades::create(patch),
                            "load rejects an invalid unsigned field");
            test_check(!upgrades.apply(patch) && upgrades == *loaded,
                            "patch rejects an invalid unsigned field without changes");
        }
    }

    Json nullFields = JsonObject{{"shipLevel", Json()},
                                 {"maxFuel", Json()},
                                 {"crewSize", Json()},
                                 {"fuelEfficiency", Json()},
                                 {"shipSpeed", Json()}};
    for (auto const& config : {Json(), Json(JsonObject{}), nullFields}) {
        auto defaults = ShipUpgrades::create(config);
        test_check(defaults && *defaults == ShipUpgrades(),
                        "missing or null scalar fields use load defaults");
    }
    auto unchanged = upgrades.apply(nullFields);
    test_check(unchanged && !*unchanged && upgrades == *loaded,
                    "null scalar fields leave existing upgrades alone");
}

TEST(ShipUpgrades, ShipUpgradePatchChangesAtomically) {
    ShipUpgrades upgrades;
    upgrades.shipLevel = 3;
    upgrades.maxFuel = 3000;
    upgrades.crewSize = 4;
    upgrades.capabilities.insert("existingShipCapability");
    auto previous = upgrades;

    for (auto const& invalid : std::array<Json, 3>{JsonArray{"new", false}, Json(), "new"}) {
        Json patch = JsonObject{{"shipLevel", 99}, {"capabilities", invalid}};
        test_check(!ShipUpgrades::create(patch),
                        "load rejects malformed capability arrays and explicit null");
        test_check(!upgrades.apply(patch) && upgrades == previous,
                        "invalid late capability does not partially apply the patch");
    }

    Json noOp = JsonObject{{"shipLevel", 2},
                           {"maxFuel", 3000},
                           {"crewSize", 1},
                           {"fuelEfficiency", 1},
                           {"shipSpeed", 0},
                           {"capabilities", JsonArray{"existingShipCapability", "existingShipC"
                                                                                "apability"}}};
    for (auto const& patch :
         {Json(JsonObject{}), Json(JsonObject{{"capabilities", JsonArray{}}}), noOp}) {
        auto unchanged = upgrades.apply(patch);
        test_check(unchanged && !*unchanged && upgrades == previous,
                        "missing, empty, or duplicate capabilities are unchanged");
    }

    Json patch =
        JsonObject{{"shipLevel", 2},
                   {"maxFuel", 1000.0},
                   {"crewSize", 5.0},
                   {"fuelEfficiency", -0.5},
                   {"shipSpeed", -1.5},
                   {"capabilities", JsonArray{"existingShipCapability", "newShipCapability",
                                              "newShipCapability"}}};
    auto changed = upgrades.apply(patch);
    test_check(changed && *changed,
                    "applying new values and capabilities reports a change");
    test_check(upgrades.shipLevel == 3 && upgrades.maxFuel == 1000 &&
                        upgrades.crewSize == 5,
                    "level and crew only increase, but fuel can be replaced");
    test_check(upgrades.fuelEfficiency == -0.5f && upgrades.shipSpeed == -1.5f,
                    "signed fractional efficiency and speed are preserved");
    test_check(upgrades.capabilities ==
                        StringSet{"existingShipCapability", "newShipCapability"},
                    "capability patches union and deduplicate strings");
    auto unchanged = upgrades.apply(patch);
    test_check(unchanged && !*unchanged, "reapplying the same patch reports no change");

    auto capabilityOnly =
        upgrades.apply(JsonObject{{"capabilities", JsonArray{"capabilityOnlyChange"}}});
    test_check(capabilityOnly && *capabilityOnly &&
                        upgrades.capabilities.contains("capabilityOnlyChange"),
                    "adding only a capability reports a change");
}

TEST(UniverseMap, DisconnectedAndNilServer) {
    PlayerUniverseMap map;
    auto const& view = std::as_const(map);
    CelestialCoordinate system(Vec3I(1, 2, 3));
    CelestialCoordinate planet(system.location(), 4);
    OrbitBookmark orbit{planet, "Planet", "Orbit", "/orbit.png"};
    TeleportBookmark teleport{{InstanceWorldId("outpost"), SpawnTargetUniqueEntity("gate")},
                              "Gate",
                              "Teleport",
                              "/gate.png"};
    auto disconnectedOrbits = view.orbit_bookmarks_json();
    test_check(disconnectedOrbits && disconnectedOrbits->empty(),
                    "the global orbit list is empty without an active server");
    test_check(view.is_mapped(CelestialCoordinate()) == false &&
                  map.add_mapped_coordinate(CelestialCoordinate()),
              "a null coordinate is unmapped and adding it is a no-op even while disconnected");
    test_check(!view.is_mapped(system) && !view.mapped_objects_json(system) &&
                        !view.system_bookmarks_json(system) &&
                        !view.has_world_bookmark(planet) &&
                        !view.has_teleport_bookmark(teleport) && !view.teleport_bookmarks() &&
                        !view.teleport_bookmarks_json(),
                    "the remaining queries require an active server");
    test_check(!map.add_orbit_bookmark(system, orbit) &&
                        !map.remove_orbit_bookmark(system, orbit) &&
                        !map.add_teleport_bookmark(teleport) &&
                        !map.remove_teleport_bookmark(teleport) &&
                        !map.add_mapped_coordinate(system) &&
                        !map.add_mapped_object(system, Uuid::nil(), "ship") &&
                        !map.remove_mapped_object(system, Uuid::nil()) &&
                        !map.filter_mapped_objects(system, [](Uuid const&) { return true; }),
                    "map mutations fail without an active server");
    WarpAction warp = WarpToWorld(teleport.target.first, teleport.target.second);
    test_check(!map.invalidate_warp_action(warp) &&
                        map.invalidate_warp_action(WarpAlias::OwnShip),
                    "only world warp invalidation requires an active server");
    test_check(view.to_json() == Json(JsonObject{}),
                    "failed disconnected operations create no entries");

    map.set_server_uuid(Uuid::nil());
    if (!test_check(map.add_orbit_bookmark(system, orbit) == true &&
                             map.add_teleport_bookmark(teleport) == true &&
                             view.has_world_bookmark(planet) == true,
                         "an engaged nil UUID is an active local universe"))
        return;
    auto saved = view.to_json();
    map.set_server_uuid(std::nullopt);
    auto disconnectedSave = view.to_json();
    test_check(!view.has_world_bookmark(planet) && saved && disconnectedSave &&
                        *saved == *disconnectedSave,
                    "disconnect unselects the map without removing saved local data");
    map.set_server_uuid(Uuid::nil());
    test_check(view.has_teleport_bookmark(teleport) == true &&
                        map.invalidate_warp_action(warp) &&
                        view.has_teleport_bookmark(teleport) == false &&
                        view.has_world_bookmark(planet) == true,
                    "reselecting the nil UUID restores bookmarks and invalidation removes only "
                    "the matching teleport");
}

TEST(UniverseMap, RemovalDoesNotDiscoverSystems) {
    PlayerUniverseMap map;
    map.set_server_uuid(Uuid::nil());
    CelestialCoordinate system(Vec3I(11, 13, 17));
    CelestialCoordinate planet(system.location(), 2);
    CelestialCoordinate moon(system.location(), 2, 1);
    CelestialCoordinate unseen(Vec3I(19, 23, 29));
    OrbitBookmark bookmark{planet, "Target", "First", "/first.png"};
    OrbitBookmark sameTarget{planet, "Other label", "Second", "/second.png"};
    auto initial = map.to_json();
    auto removedUnseen = map.remove_orbit_bookmark(unseen, bookmark);
    auto after = map.to_json();
    test_check(removedUnseen == false && map.is_mapped(unseen) == false && initial &&
                        after && *initial == *after,
                    "missing bookmark removal does not discover or persist an unseen system");
    test_check(!map.remove_orbit_bookmark(CelestialCoordinate(), bookmark) &&
                        !map.add_orbit_bookmark(CelestialCoordinate(), bookmark),
                    "null system bookmark mutations remain invalid");
    test_check(map.add_orbit_bookmark(system, bookmark) == true &&
                        map.add_orbit_bookmark(system, sameTarget) == false &&
                        map.remove_orbit_bookmark(system, sameTarget) == true &&
                        map.remove_orbit_bookmark(system, bookmark) == false,
                    "orbit insertion, deduplication and removal match by target only");
    auto objects = map.mapped_objects_json(system);
    auto bookmarks = map.system_bookmarks_json(system);
    test_check(map.is_mapped(system) == true && map.is_mapped(planet) == false &&
                        objects == Json(JsonObject{}) && bookmarks && bookmarks->empty(),
                    "removing the last bookmark does not unmap the now-empty system");
    auto saved = map.to_json();
    if (!test_check(saved.has_value(), "the empty mapped system saves"))
        return;
    auto restored = PlayerUniverseMap::create(*saved);
    if (!test_check(restored.has_value(), "the empty mapped system survives a save/load"))
        return;
    restored->set_server_uuid(Uuid::nil());
    test_check(restored->is_mapped(system) == true && restored->is_mapped(unseen) == false,
                    "after reload, an empty mapped system is distinct from an unseen system");
    test_check(restored->add_mapped_coordinate(moon) &&
                        restored->is_mapped(planet) == true &&
                        restored->is_mapped(moon) == true,
                    "mapping a moon adds its parent planet");
}

TEST(UniverseMap, LegacyJsonShapeAndDuplicates) {
    auto const serverKey = Uuid::nil().hex();
    String const shipKey = "00000000000000000000000000000001";
    String const stationKey = "00000000000000000000000000000002";
    String const droneKey = "00000000000000000000000000000003";
    CelestialCoordinate system(Vec3I(-5, 7, 9));
    CelestialCoordinate planet(system.location(), 2);
    Json const location = JsonArray{-5, 7, 9};
    Json const orbitFirst = JsonObject{{"target", planet.to_json()},
                                       {"targetName", "Planet"},
                                       {"bookmarkName", "First orbit"},
                                       {"icon", "/planet.png"}};
    Json const orbitSecond = JsonObject{{"target", planet.to_json()},
                                        {"targetName", "Changed"},
                                        {"bookmarkName", "Second orbit"},
                                        {"icon", "/other.png"}};
    Json const orbitUuid = JsonObject{{"target", stationKey},
                                      {"targetName", "Station"},
                                      {"bookmarkName", "Station orbit"},
                                      {"icon", "/station.png"}};
    Json const teleportTarget = JsonArray{"InstanceWorld:outpost:-:-", "gate"};
    Json const teleportFirst = JsonObject{{"target", teleportTarget},
                                          {"targetName", "Gate"},
                                          {"bookmarkName", "First teleport"},
                                          {"icon", "/gate.png"}};
    Json const teleportSecond = JsonObject{{"target", teleportTarget},
                                           {"targetName", "Changed"},
                                           {"bookmarkName", "Second teleport"},
                                           {"icon", "/other.png"}};
    Json const stationOrbit = JsonObject{{"target", planet.to_json()},
                                         {"direction", -1},
                                         {"enterTime", 2.5},
                                         {"enterPosition", JsonArray{3.5, 4.5}}};
    Json const parameters = JsonObject{{"title", "Station"},
                                       {"nested", JsonArray{false, JsonObject{{"value", 11}}}}};
    Json const ship = JsonObject{{"typeName", "ship"}, {"orbit", Json()}};
    Json const station = JsonObject{{"typeName", "station"},
                                    {"orbit", stationOrbit},
                                    {"parameters", parameters}};
    Json const drone =
        JsonObject{{"typeName", "drone"}, {"orbit", Json()}, {"parameters", Json()}};
    Json const overwrittenSystem = JsonObject{{"mappedPlanets", JsonArray{}},
                                              {"mappedObjects", JsonObject{}},
                                              {"bookmarks", JsonArray{orbitSecond}}};
    Json const latestSystem =
        JsonObject{{"mappedPlanets", JsonArray{planet.to_json(), planet.to_json()}},
                   {"mappedObjects",
                    JsonObject{{shipKey, ship}, {stationKey, station}, {droneKey, drone}}},
                   {"bookmarks", JsonArray{orbitUuid, orbitFirst, orbitSecond}}};
    Json const legacy = JsonObject{
        {serverKey,
         JsonObject{{"systems", JsonArray{JsonArray{location, overwrittenSystem},
                                          JsonArray{location, latestSystem}}},
                    {"teleportBookmarks", JsonArray{teleportFirst, teleportSecond}}}}};
    auto loaded = PlayerUniverseMap::create(legacy);
    if (!test_check(loaded.has_value(), "legacy JSON including duplicate entries decodes"))
        return;
    loaded->set_server_uuid(Uuid::nil());
    Json const expectedObjects =
        JsonObject{{shipKey, JsonObject{{"typeName", "ship"},
                                        {"orbit", Json()},
                                        {"parameters", JsonObject{}}}},
                   {stationKey, station},
                   {droneKey, JsonObject{{"typeName", "drone"},
                                         {"orbit", Json()},
                                         {"parameters", JsonObject{}}}}};
    Json const expectedSystem = JsonObject{{"mappedPlanets", JsonArray{planet.to_json()}},
                                           {"mappedObjects", expectedObjects},
                                           {"bookmarks", JsonArray{orbitFirst, orbitUuid}}};
    Json const expectedSave = JsonObject{
        {serverKey, JsonObject{{"systems", JsonArray{JsonArray{location, expectedSystem}}},
                               {"teleportBookmarks", JsonArray{teleportFirst}}}}};
    test_check(loaded->to_json() == expectedSave,
                    "legacy save retains key and array shape, last system, first matching "
                    "bookmark and empty parameter defaults");
    test_check(loaded->mapped_objects_json(system) == expectedObjects &&
                        loaded->system_bookmarks_json(system) ==
                            JsonArray{orbitFirst, orbitUuid} &&
                        loaded->teleport_bookmarks_json() == JsonArray{teleportFirst} &&
                        loaded->orbit_bookmarks_json() ==
                            List<std::pair<Vec3I, Json>>{{system.location(), orbitFirst},
                                                         {system.location(), orbitUuid}},
                    "owned JSON exports preserve the legacy projection and ordering");
    auto sameTeleport = TeleportBookmark::from_json(teleportSecond);
    auto owned = loaded->teleport_bookmarks();
    test_check(sameTeleport && loaded->has_teleport_bookmark(*sameTeleport) == true &&
                  loaded->remove_teleport_bookmark(*sameTeleport) == true && owned &&
                  owned->size() == 1 && owned->front().bookmarkName == "First teleport",
              "teleport membership is target-only and the UI snapshot outlives its removal");
    test_check(!PlayerUniverseMap::create(JsonArray{}) &&
                        PlayerUniverseMap::create(Json()),
                    "wrong root types fail while a null root remains an empty map");
}

TEST(UniverseMap, ObjectFilterRetainsMappedSystem) {
    PlayerUniverseMap map;
    map.set_server_uuid(Uuid::nil());
    CelestialCoordinate system(Vec3I(31, 37, 41));
    List<Uuid> keys;
    keys.reserve(16);
    std::array<bool, 4096> keep{};
    for (std::size_t candidate = 0; candidate < keep.size() && keys.size() < 16; ++candidate) {
        std::array<char, UUID_SIZE> bytes{};
        bytes[0] = static_cast<char>(candidate / 128);
        bytes[1] = static_cast<char>(candidate % 128);
        auto key = Uuid::from_bytes(bytes);
        if (!test_check(key.has_value(), "map object fixture UUID decodes"))
            return;
        // Force a cluster crossing bucket zero at the tested table sizes.
        if ((ValueHash<Uuid>{}(*key) & 63) != 63)
            continue;
        if (!test_check(map.add_mapped_object(system, *key, "ship").has_value(),
                             "map object fixture inserts"))
            return;
        keep[candidate] = keys.size() % 2 == 0;
        keys.push_back(*key);
    }
    if (!test_check(keys.size() == 16, "fixture finds a wrapping cluster"))
        return;
    auto filtered = map.filter_mapped_objects(system, [&](Uuid const& uuid) {
        auto bytes = uuid.span();
        return keep[static_cast<std::size_t>(bytes[0]) * 128 +
                    static_cast<std::size_t>(bytes[1])];
    });
    auto objects = map.mapped_objects_json(system);
    if (!test_check(filtered && objects,
                         "predicate filter and mapped object export succeed"))
        return;
    for (std::size_t index = 0; index < keys.size(); ++index)
        test_check(objects->contains(keys[index].hex()) == (index % 2 == 0),
                  "filter neither skips a displaced object nor removes a retained object");
    test_check(map.filter_mapped_objects(system, [](Uuid const&) { return false; }) &&
                        map.is_mapped(system) == true &&
                        map.mapped_objects_json(system) == Json(JsonObject{}),
                    "filtering every object out leaves an empty mapped system");
}

TEST(ContextLayout, FullRecordMatchesLegacySixFieldOrder) {
    for (auto version : {14u, 15u}) {
        NetCompatibilityRules rules(version);
        ContextNetState sender, scratch, receiver;
        ASSERT_TRUE(sender.initialize());
        ASSERT_TRUE(scratch.initialize());
        std::optional<std::pair<WarpAction, WarpMode>> orbit(std::in_place, WarpAlias::OwnShip,
                                                             WarpMode::DeployOnly);
        WorldId world = InstanceWorldId("mission");
        EntityDamageTeam team(TeamType::PVP, 23);
        ShipUpgrades upgrades;
        upgrades.maxFuel = 112;
        upgrades.capabilities.insert("teleport");
        CelestialCoordinate coordinate(Vec3I(1, 2, 3), 4, 5);
        sender.orbitWarpAction.set(orbit);
        sender.playerWorldId.set(world);
        sender.isAdmin.set(true);
        sender.team.set(team);
        sender.shipUpgrades.set(upgrades);
        sender.shipCoordinate.set(coordinate);

        DataStreamBuffer legacy;
        legacy.set_stream_compatibility_version(rules);
        ASSERT_TRUE(legacy << true << orbit << world << true << team << upgrades << coordinate);
        auto record = sender.group.write_net_state(0, rules);
        ASSERT_TRUE(record);
        EXPECT_EQ(record->first, legacy.data());
        ASSERT_TRUE(scratch.stage_update(legacy.span(), rules));
        EXPECT_FALSE(receiver.isAdmin.get());
        scratch.publish_to(receiver);
        EXPECT_EQ(receiver.orbitWarpAction.get(), orbit);
        EXPECT_EQ(receiver.playerWorldId.get(), world);
        EXPECT_TRUE(receiver.isAdmin.get());
        EXPECT_EQ(receiver.team.get(), team);
        EXPECT_EQ(receiver.shipUpgrades.get(), upgrades);
        EXPECT_EQ(receiver.shipCoordinate.get(), coordinate);
    }
}

TEST(ContextLayout, RejectedAndAbandonedFieldsDoNotLeakIntoSparseDelta) {
    ContextNetState scratch, receiver;
    ASSERT_TRUE(scratch.initialize());
    receiver.shipCoordinate.set(CelestialCoordinate(Vec3I(-1, -2, -3)));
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
        EXPECT_FALSE(receiver.isAdmin.get());
        EXPECT_EQ(receiver.shipUpgrades.get(), upgrades);
        EXPECT_EQ(receiver.shipCoordinate.get(), CelestialCoordinate(Vec3I(-1, -2, -3)));
    }
}

TEST(ContextLayout, ChunkDifferenceDistinguishesMissingDeletedAndEmpty) {
    auto key = ByteArray::from_string("sector");
    auto data = ByteArray::from_string("contents");
    std::array<WorldChunks, 4> snapshots{
        {{}, {{key, std::nullopt}}, {{key, ByteArray{}}}, {{key, data}}}};
    // Rows are the old key, columns the new key: absent, tombstone, empty, data.
    constexpr bool EMITS[4][4] = {{false, false, true, true},
                                  {true, false, true, true},
                                  {true, true, false, true},
                                  {true, true, true, false}};
    for (std::size_t before = 0; before < snapshots.size(); ++before) {
        for (std::size_t after = 0; after < snapshots.size(); ++after) {
            auto delta = WorldStorage::get_world_chunks_update(snapshots[before], snapshots[after]);
            ASSERT_EQ(delta.contains(key), EMITS[before][after]) << before << " -> " << after;
            if (EMITS[before][after]) {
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
