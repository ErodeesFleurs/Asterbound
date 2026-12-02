import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.celestial_coordinate;
import star.context_net_state;
import star.damage;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.file;
import star.force_regions;
import star.format;
import star.game_test;
import star.game_types;
import star.hash;
import star.json;
import star.list;
import star.movement_controller;
import star.net_compatibility;
import star.physics_entity;
import star.player_types;
import star.player_universe_map;
import star.poly;
import star.projectile;
import star.projectile_database;
import star.root;
import star.status_types;
import star.string;
import star.uuid;
import star.vector;
import star.warping;
import star.world_storage;
import star.world_server;
#include "gtest/gtest.h"

using namespace Star;

static_assert(!std::is_move_constructible_v<ContextNetState> &&
              !std::is_copy_constructible_v<ContextNetState>);

const GameTestRegistration
    ship_upgrade_wire("ShipUpgrades", "ShipUpgradeKeysAndWireOrder", [](GameTest&) {
        Json document = JsonObject{{"shipLevel", 2},   {"maxFuel", 3000},
                                   {"crewSize", 5},    {"fuelEfficiency", 1.25},
                                   {"shipSpeed", 1.5}, {"capabilities", JsonArray{"teleport"}}};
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
        if (!GameTest::check((legacy << 2u << 3000u << 5u << 1.25f << 1.5f << StringSet{"teleport"})
                                 .has_value(),
                             "legacy fields encode"))
            return;
        auto encoded = DataStreamBuffer::serialize(*round_trip);
        if (!GameTest::check(encoded.has_value(), "ship upgrades encode"))
            return;
        GameTest::check(*encoded == legacy.data(),
                        "upgrade wire bytes retain the legacy field order");

        ShipUpgrades previous;
        previous.ship_level = 9;
        previous.capabilities.insert("old");
        auto decoded = previous;
        for (std::size_t size = 0; size < legacy.size(); ++size) {
            DataStreamReader reader(legacy.span().first(size));
            if (!GameTest::check(!reader.read(decoded) && decoded == previous,
                                 "each truncated wire prefix must fail without replacing the "
                                 "previous value"))
                return;
        }
        if (!GameTest::check(DataStreamBuffer::deserialize(decoded, legacy.span()).has_value(),
                             "complete legacy upgrade decodes"))
            return;
        GameTest::check(decoded == upgrades, "decoded legacy upgrade matches the patched value");
    });

const GameTestRegistration
    ship_upgrade_unsigned("ShipUpgrades", "ShipUpgradeUnsignedJsonBounds", [](GameTest&) {
        constexpr unsigned maximum = std::numeric_limits<unsigned>::max();
        constexpr auto above_maximum = std::uint64_t{maximum} + 1;
        auto boundary = JsonObject{{"shipLevel", maximum},
                                   {"maxFuel", static_cast<double>(maximum)},
                                   {"crewSize", 10.0}};
        auto loaded = ShipUpgrades::create(boundary);
        if (!GameTest::check(loaded && loaded->ship_level == maximum &&
                                 loaded->max_fuel == maximum && loaded->crew_size == 10,
                             "integer and exact float JSON values are accepted up to the unsigned "
                             "maximum"))
            return;

        ShipUpgrades upgrades;
        auto changed = upgrades.apply(boundary);
        GameTest::check(changed && *changed && upgrades == *loaded,
                        "patch accepts the same unsigned boundaries as load");
        for (std::string_view key : {"shipLevel", "maxFuel", "crewSize"}) {
            for (auto const& invalid :
                 std::array<Json, 7>{-1, -0.5, 1.25, above_maximum,
                                     static_cast<double>(above_maximum), false, "1"}) {
                Json patch = JsonObject{{key, invalid},
                                        {"shipSpeed", 3.5},
                                        {"capabilities", JsonArray{"new"}}};
                GameTest::check(!ShipUpgrades::create(patch),
                                "load rejects an invalid unsigned field");
                GameTest::check(!upgrades.apply(patch) && upgrades == *loaded,
                                "patch rejects an invalid unsigned field without changes");
            }
        }

        Json null_fields = JsonObject{{"shipLevel", Json()},
                                      {"maxFuel", Json()},
                                      {"crewSize", Json()},
                                      {"fuelEfficiency", Json()},
                                      {"shipSpeed", Json()}};
        for (auto const& config : {Json(), Json(JsonObject{}), null_fields}) {
            auto defaults = ShipUpgrades::create(config);
            GameTest::check(defaults && *defaults == ShipUpgrades(),
                            "missing or null scalar fields use load defaults");
        }
        auto unchanged = upgrades.apply(null_fields);
        GameTest::check(unchanged && !*unchanged && upgrades == *loaded,
                        "null scalar fields leave existing upgrades alone");
    });

const GameTestRegistration
    ship_upgrade_patch("ShipUpgrades", "ShipUpgradePatchChangesAtomically", [](GameTest&) {
        ShipUpgrades upgrades;
        upgrades.ship_level = 3;
        upgrades.max_fuel = 3000;
        upgrades.crew_size = 4;
        upgrades.capabilities.insert("existingShipCapability");
        auto previous = upgrades;

        for (auto const& invalid : std::array<Json, 3>{JsonArray{"new", false}, Json(), "new"}) {
            Json patch = JsonObject{{"shipLevel", 99}, {"capabilities", invalid}};
            GameTest::check(!ShipUpgrades::create(patch),
                            "load rejects malformed capability arrays and explicit null");
            GameTest::check(!upgrades.apply(patch) && upgrades == previous,
                            "invalid late capability does not partially apply the patch");
        }

        Json no_op = JsonObject{{"shipLevel", 2},
                                {"maxFuel", 3000},
                                {"crewSize", 1},
                                {"fuelEfficiency", 1},
                                {"shipSpeed", 0},
                                {"capabilities", JsonArray{"existingShipCapability", "existingShipC"
                                                                                     "apability"}}};
        for (auto const& patch :
             {Json(JsonObject{}), Json(JsonObject{{"capabilities", JsonArray{}}}), no_op}) {
            auto unchanged = upgrades.apply(patch);
            GameTest::check(unchanged && !*unchanged && upgrades == previous,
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
        GameTest::check(changed && *changed,
                        "applying new values and capabilities reports a change");
        GameTest::check(upgrades.ship_level == 3 && upgrades.max_fuel == 1000 &&
                            upgrades.crew_size == 5,
                        "level and crew only increase, but fuel can be replaced");
        GameTest::check(upgrades.fuel_efficiency == -0.5f && upgrades.ship_speed == -1.5f,
                        "signed fractional efficiency and speed are preserved");
        GameTest::check(upgrades.capabilities ==
                            StringSet{"existingShipCapability", "newShipCapability"},
                        "capability patches union and deduplicate strings");
        auto unchanged = upgrades.apply(patch);
        GameTest::check(unchanged && !*unchanged, "reapplying the same patch reports no change");

        auto capability_only =
            upgrades.apply(JsonObject{{"capabilities", JsonArray{"capabilityOnlyChange"}}});
        GameTest::check(capability_only && *capability_only &&
                            upgrades.capabilities.contains("capabilityOnlyChange"),
                        "adding only a capability reports a change");
    });

const GameTestRegistration
    universe_map_disconnected("UniverseMap", "DisconnectedAndNilServer", [](GameTest&) {
        PlayerUniverseMap map;
        auto const& view = std::as_const(map);
        CelestialCoordinate system(Vec3I(1, 2, 3));
        CelestialCoordinate planet(system.location(), 4);
        OrbitBookmark orbit{planet, "Planet", "Orbit", "/orbit.png"};
        TeleportBookmark teleport{{InstanceWorldId("outpost"), SpawnTargetUniqueEntity("gate")},
                                  "Gate",
                                  "Teleport",
                                  "/gate.png"};
        auto disconnected_orbits = view.orbit_bookmarks_json();
        GameTest::check(disconnected_orbits && disconnected_orbits->empty(),
                        "the global orbit list is empty without an active server");
        GameTest::
            check(view.is_mapped(CelestialCoordinate()) == false &&
                      map.add_mapped_coordinate(CelestialCoordinate()),
                  "a null coordinate is unmapped and adding it is a no-op even while disconnected");
        GameTest::check(!view.is_mapped(system) && !view.mapped_objects_json(system) &&
                            !view.system_bookmarks_json(system) &&
                            !view.has_world_bookmark(planet) &&
                            !view.has_teleport_bookmark(teleport) && !view.teleport_bookmarks() &&
                            !view.teleport_bookmarks_json(),
                        "the remaining queries require an active server");
        GameTest::check(!map.add_orbit_bookmark(system, orbit) &&
                            !map.remove_orbit_bookmark(system, orbit) &&
                            !map.add_teleport_bookmark(teleport) &&
                            !map.remove_teleport_bookmark(teleport) &&
                            !map.add_mapped_coordinate(system) &&
                            !map.add_mapped_object(system, Uuid::nil(), "ship") &&
                            !map.remove_mapped_object(system, Uuid::nil()) &&
                            !map.filter_mapped_objects(system, [](Uuid const&) { return true; }),
                        "map mutations fail without an active server");
        WarpAction warp = WarpToWorld(teleport.target.first, teleport.target.second);
        GameTest::check(!map.invalidate_warp_action(warp) &&
                            map.invalidate_warp_action(WarpAlias::OwnShip),
                        "only world warp invalidation requires an active server");
        GameTest::check(view.to_json() == Json(JsonObject{}),
                        "failed disconnected operations create no entries");

        map.set_server_uuid(Uuid::nil());
        if (!GameTest::check(map.add_orbit_bookmark(system, orbit) == true &&
                                 map.add_teleport_bookmark(teleport) == true &&
                                 view.has_world_bookmark(planet) == true,
                             "an engaged nil UUID is an active local universe"))
            return;
        auto saved = view.to_json();
        map.set_server_uuid(std::nullopt);
        auto disconnected_save = view.to_json();
        GameTest::check(!view.has_world_bookmark(planet) && saved && disconnected_save &&
                            *saved == *disconnected_save,
                        "disconnect unselects the map without removing saved local data");
        map.set_server_uuid(Uuid::nil());
        GameTest::check(view.has_teleport_bookmark(teleport) == true &&
                            map.invalidate_warp_action(warp) &&
                            view.has_teleport_bookmark(teleport) == false &&
                            view.has_world_bookmark(planet) == true,
                        "reselecting the nil UUID restores bookmarks and invalidation removes only "
                        "the matching teleport");
    });

const GameTestRegistration
    universe_map_remove("UniverseMap", "RemovalDoesNotDiscoverSystems", [](GameTest&) {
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
        GameTest::check(removed_unseen == false && map.is_mapped(unseen) == false && initial &&
                            after && *initial == *after,
                        "missing bookmark removal does not discover or persist an unseen system");
        GameTest::check(!map.remove_orbit_bookmark(CelestialCoordinate(), bookmark) &&
                            !map.add_orbit_bookmark(CelestialCoordinate(), bookmark),
                        "null system bookmark mutations remain invalid");
        GameTest::check(map.add_orbit_bookmark(system, bookmark) == true &&
                            map.add_orbit_bookmark(system, same_target) == false &&
                            map.remove_orbit_bookmark(system, same_target) == true &&
                            map.remove_orbit_bookmark(system, bookmark) == false,
                        "orbit insertion, deduplication and removal match by target only");
        auto objects = map.mapped_objects_json(system);
        auto bookmarks = map.system_bookmarks_json(system);
        GameTest::check(map.is_mapped(system) == true && map.is_mapped(planet) == false &&
                            objects == Json(JsonObject{}) && bookmarks && bookmarks->empty(),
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
        GameTest::check(restored->add_mapped_coordinate(moon) &&
                            restored->is_mapped(planet) == true &&
                            restored->is_mapped(moon) == true,
                        "mapping a moon adds its parent planet");
    });

const GameTestRegistration
    universe_map_legacy("UniverseMap", "LegacyJsonShapeAndDuplicates", [](GameTest&) {
        auto const server_key = Uuid::nil().hex();
        String const ship_key = "00000000000000000000000000000001";
        String const station_key = "00000000000000000000000000000002";
        String const drone_key = "00000000000000000000000000000003";
        CelestialCoordinate system(Vec3I(-5, 7, 9));
        CelestialCoordinate planet(system.location(), 2);
        Json const location = JsonArray{-5, 7, 9};
        Json const orbit_first = JsonObject{{"target", planet.to_json()},
                                            {"targetName", "Planet"},
                                            {"bookmarkName", "First orbit"},
                                            {"icon", "/planet.png"}};
        Json const orbit_second = JsonObject{{"target", planet.to_json()},
                                             {"targetName", "Changed"},
                                             {"bookmarkName", "Second orbit"},
                                             {"icon", "/other.png"}};
        Json const orbit_uuid = JsonObject{{"target", station_key},
                                           {"targetName", "Station"},
                                           {"bookmarkName", "Station orbit"},
                                           {"icon", "/station.png"}};
        Json const teleport_target = JsonArray{"InstanceWorld:outpost:-:-", "gate"};
        Json const teleport_first = JsonObject{{"target", teleport_target},
                                               {"targetName", "Gate"},
                                               {"bookmarkName", "First teleport"},
                                               {"icon", "/gate.png"}};
        Json const teleport_second = JsonObject{{"target", teleport_target},
                                                {"targetName", "Changed"},
                                                {"bookmarkName", "Second teleport"},
                                                {"icon", "/other.png"}};
        Json const station_orbit = JsonObject{{"target", planet.to_json()},
                                              {"direction", -1},
                                              {"enterTime", 2.5},
                                              {"enterPosition", JsonArray{3.5, 4.5}}};
        Json const parameters = JsonObject{{"title", "Station"},
                                           {"nested", JsonArray{false, JsonObject{{"value", 11}}}}};
        Json const ship = JsonObject{{"typeName", "ship"}, {"orbit", Json()}};
        Json const station = JsonObject{{"typeName", "station"},
                                        {"orbit", station_orbit},
                                        {"parameters", parameters}};
        Json const drone =
            JsonObject{{"typeName", "drone"}, {"orbit", Json()}, {"parameters", Json()}};
        Json const overwritten_system = JsonObject{{"mappedPlanets", JsonArray{}},
                                                   {"mappedObjects", JsonObject{}},
                                                   {"bookmarks", JsonArray{orbit_second}}};
        Json const latest_system =
            JsonObject{{"mappedPlanets", JsonArray{planet.to_json(), planet.to_json()}},
                       {"mappedObjects",
                        JsonObject{{ship_key, ship}, {station_key, station}, {drone_key, drone}}},
                       {"bookmarks", JsonArray{orbit_uuid, orbit_first, orbit_second}}};
        Json const legacy = JsonObject{
            {server_key,
             JsonObject{{"systems", JsonArray{JsonArray{location, overwritten_system},
                                              JsonArray{location, latest_system}}},
                        {"teleportBookmarks", JsonArray{teleport_first, teleport_second}}}}};
        auto loaded = PlayerUniverseMap::create(legacy);
        if (!GameTest::check(loaded.has_value(), "legacy JSON including duplicate entries decodes"))
            return;
        loaded->set_server_uuid(Uuid::nil());
        Json const expected_objects =
            JsonObject{{ship_key, JsonObject{{"typeName", "ship"},
                                             {"orbit", Json()},
                                             {"parameters", JsonObject{}}}},
                       {station_key, station},
                       {drone_key, JsonObject{{"typeName", "drone"},
                                              {"orbit", Json()},
                                              {"parameters", JsonObject{}}}}};
        Json const expected_system = JsonObject{{"mappedPlanets", JsonArray{planet.to_json()}},
                                                {"mappedObjects", expected_objects},
                                                {"bookmarks", JsonArray{orbit_first, orbit_uuid}}};
        Json const expected_save = JsonObject{
            {server_key, JsonObject{{"systems", JsonArray{JsonArray{location, expected_system}}},
                                    {"teleportBookmarks", JsonArray{teleport_first}}}}};
        GameTest::check(loaded->to_json() == expected_save,
                        "legacy save retains key and array shape, last system, first matching "
                        "bookmark and empty parameter defaults");
        GameTest::check(loaded->mapped_objects_json(system) == expected_objects &&
                            loaded->system_bookmarks_json(system) ==
                                JsonArray{orbit_first, orbit_uuid} &&
                            loaded->teleport_bookmarks_json() == JsonArray{teleport_first} &&
                            loaded->orbit_bookmarks_json() ==
                                List<std::pair<Vec3I, Json>>{{system.location(), orbit_first},
                                                             {system.location(), orbit_uuid}},
                        "owned JSON exports preserve the legacy projection and ordering");
        auto same_teleport = TeleportBookmark::from_json(teleport_second);
        auto owned = loaded->teleport_bookmarks();
        GameTest::
            check(same_teleport && loaded->has_teleport_bookmark(*same_teleport) == true &&
                      loaded->remove_teleport_bookmark(*same_teleport) == true && owned &&
                      owned->size() == 1 && owned->front().bookmark_name == "First teleport",
                  "teleport membership is target-only and the UI snapshot outlives its removal");
        GameTest::check(!PlayerUniverseMap::create(JsonArray{}) &&
                            PlayerUniverseMap::create(Json()),
                        "wrong root types fail while a null root remains an empty map");
    });

const GameTestRegistration
    universe_map_filter("UniverseMap", "ObjectFilterRetainsMappedSystem", [](GameTest&) {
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
            if (!GameTest::check(map.add_mapped_object(system, *key, "ship").has_value(),
                                 "map object fixture inserts"))
                return;
            keep[candidate] = keys.size() % 2 == 0;
            keys.push_back(*key);
        }
        if (!GameTest::check(keys.size() == 16, "fixture finds a wrapping cluster"))
            return;
        auto filtered = map.filter_mapped_objects(system, [&](Uuid const& uuid) {
            auto bytes = uuid.span();
            return keep[static_cast<std::size_t>(bytes[0]) * 128 +
                        static_cast<std::size_t>(bytes[1])];
        });
        auto objects = map.mapped_objects_json(system);
        if (!GameTest::check(filtered && objects,
                             "predicate filter and mapped object export succeed"))
            return;
        for (std::size_t index = 0; index < keys.size(); ++index)
            GameTest::
                check(objects->contains(keys[index].hex()) == (index % 2 == 0),
                      "filter neither skips a displaced object nor removes a retained object");
        GameTest::check(map.filter_mapped_objects(system, [](Uuid const&) { return false; }) &&
                            map.is_mapped(system) == true &&
                            map.mapped_objects_json(system) == Json(JsonObject{}),
                        "filtering every object out leaves an empty mapped system");
    });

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
    std::array<WorldChunks, 4> snapshots{
        {{}, {{key, std::nullopt}}, {{key, ByteArray{}}}, {{key, data}}}};
    // Rows are the old key, columns the new key: absent, tombstone, empty, data.
    constexpr bool emits[4][4] = {{false, false, true, true},
                                  {true, false, true, true},
                                  {true, true, false, true},
                                  {true, true, true, false}};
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

const GameTestRegistration projectile_template_contracts(
    "ProjectileLifecycle", "NormalizedTemplatesPreserveCatalogAndWire", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!GameTest::check(directory.has_value(), "create a private projectile asset directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            GameTest::check(File::remove_all(*directory).has_value(),
                            "remove the private projectile fixture");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!GameTest::check(File::create_directory(overlay).has_value(),
                             "create an isolated asset source") ||
            !GameTest::check(File::create_directory(File::relative_to(overlay, "projectiles"))
                                 .has_value(),
                             "create the projectile fixture directory"))
            return;

        constexpr std::pair<std::string_view, std::string_view> files[] = {
            {"projectiles/physics.config.patch",
             R"({"templateFixture":{"gravityMultiplier":0.25,"mass":2}})"},
            {"projectiles/templates.projectile", R"({
      "projectileName":"templateFixture", "image":"unused.png", "damageKindImage":"fixture-damage.png",
      "physics":"templateFixture", "damagePoly":[[0,0],[8,0],[0,8]],
      "statusEffects":["fixtureBaseEffect"], "piercing":true, "knockback":2, "power":3,
      "physicsForces":{
        "z":{"type":"DirectionalForceRegion","rectRegion":[4,0,5,1],"controlForce":1,"enabled":false},
        "a":{"type":"DirectionalForceRegion","rectRegion":[1,0,2,1],"controlForce":1}
      },
      "physicsCollisions":{
        "z":{"position":[3,0],"collision":[[0,0],[1,0],[0,1]]},
        "a":{"position":[1,0],"collision":[[0,0],[1,0],[0,1]],"enabled":false}
      }
    })"},
            {"invalid-movement.projectile",
             R"({"projectileName":"templateBadMovement","image":"unused.png",
      "physics":"templateFixture","movementSettings":{"mass":"broken"}})"},
            {"invalid-damage-type.projectile",
             R"({"projectileName":"templateBadDamageType","image":"unused.png",
      "damageType":"invalid"})"},
            {"invalid-physics.projectile",
             R"({"projectileName":"templateBadPhysics","image":"unused.png",
      "physicsForces":{"broken":{}}})"},
            {"duplicate-a.projectile",
             R"({"projectileName":"templateDuplicate","image":"unused.png","description":"a"})"},
            {"duplicate-b.projectile",
             R"({"projectileName":"templateDuplicate","image":"unused.png","description":"b"})"},
        };
        for (auto const& [name, contents] : files) {
            if (!GameTest::check(File::write_file(String(contents),
                                                  File::relative_to(overlay, String(name)))
                                     .has_value(),
                                 "write the projectile fixture asset"))
                return;
        }

        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.mix_random_entropy = false;
        auto isolated = Root::create(std::move(settings));
        if (!GameTest::check(isolated.has_value(), "create the isolated projectile Root"))
            return;
        auto& root = **isolated;
        auto database = root.projectile_database();
        auto assets = root.assets();
        if (!GameTest::check(database && assets, "load the native projectile catalog and assets"))
            return;
        auto const& catalog = **database;
        auto scanned = (*assets)->scan_extension("projectile");
        if (!GameTest::check(scanned.has_value(), "read the catalog's source scan order"))
            return;
        String first_duplicate;
        for (auto const& name : scanned->get()) {
            if (name.string() == "/duplicate-a.projectile") {
                first_duplicate = "a";
                break;
            }
            if (name.string() == "/duplicate-b.projectile") {
                first_duplicate = "b";
                break;
            }
        }
        auto duplicate = catalog.projectile_config("templateDuplicate");
        GameTest::check(!first_duplicate.empty() && duplicate &&
                            duplicate->get_string("description") == first_duplicate,
                        "a duplicate does not replace the first asset in scan order");
        auto raw = catalog.projectile_config("templateFixture");
        GameTest::
            check(raw && raw->get_string("damageKindImage") == String("fixture-damage.png") &&
                      catalog.damage_kind_image("templateFixture") ==
                          String("/projectiles/fixture-damage.png"),
                  "catalog returns unmodified asset JSON and the separately resolved damage image");
        GameTest::check(catalog.gravity_multiplier("templateFixture") == 0.25f &&
                            catalog.gravity_multiplier("templateBadMovement") == 0.25f,
                        "gravity can be queried independently of an invalid movement field");
        auto bad_physics = catalog.create_projectile("templateBadPhysics");
        GameTest::
            check(catalog.is_projectile("templateBadPhysics") && !bad_physics &&
                      bad_physics.error().diagnostic_summary()->asset ==
                          "/invalid-physics.projectile",
                  "a bad physics template stays cataloged and retains asset provenance when used");
        auto repaired =
            catalog.create_projectile("templateBadMovement",
                                      JsonObject{{"movementSettings", JsonObject{{"mass", 4}}}});
        GameTest::check(catalog.is_projectile("templateBadMovement") &&
                            !catalog.create_projectile("templateBadMovement") && repaired &&
                            (*repaired)->movement_controller().parameters().mass == 4.0f,
                        "malformed default movement is still overrideable without changing catalog "
                        "availability");
        GameTest::check(catalog.is_projectile("templateBadDamageType") &&
                            !catalog.create_projectile("templateBadDamageType") &&
                            catalog.create_projectile("templateBadDamageType",
                                                      JsonObject{{"damageType", "damage"}}),
                        "invalid default damage type fails only at spawn unless overridden");

        auto master = catalog.create_projectile("templateFixture");
        auto override =
            catalog.create_projectile("templateFixture",
                                      JsonObject{
                                          {"movementSettings",
                                           JsonObject{{"gravityMultiplier", Json()},
                                                      {"physicsEffectCategories", JsonArray{}}}}});
        auto null_override =
            catalog.create_projectile("templateFixture", JsonObject{{"movementSettings", Json()}});
        if (!GameTest::check(master && override && null_override,
                             "default and override projectiles spawn"))
            return;
        auto const& default_movement = (*master)->movement_controller().parameters();
        auto const& override_movement = (*override)->movement_controller().parameters();
        auto const& null_movement = (*null_override)->movement_controller().parameters();
        GameTest::check(default_movement.mass == 2.0f &&
                            default_movement.gravity_multiplier == 0.25f &&
                            default_movement.physics_effect_categories == StringSet{"projectile"},
                        "cached default movement includes asset values and the default projectile "
                        "category");
        GameTest::check(override_movement.mass == 2.0f &&
                            override_movement.gravity_multiplier == 0.25f &&
                            override_movement.physics_effect_categories &&
                            override_movement.physics_effect_categories->empty(),
                        "raw merge preserves nested null inheritance and an explicitly empty "
                        "category override");
        GameTest::check(null_movement.physics_effect_categories ==
                            default_movement.physics_effect_categories,
                        "null movement override takes the same settings as the default path");

        auto const& projectile = *master;
        projectile->movement_controller().set_position({10, 12});
        auto forces = projectile->force_regions();
        auto disabled = projectile->moving_collision(0);
        auto enabled = projectile->moving_collision(1);
        if (!GameTest::check(forces && forces->size() == 1 && disabled && !*disabled && enabled &&
                                 *enabled && projectile->moving_collision_count() == 2 &&
                                 !projectile->moving_collision(2),
                             "sorted physics lookups retain disabled slots and reject an "
                             "out-of-range index"))
            return;
        GameTest::check(std::get<DirectionalForceRegion>(forces->front()).bounding_box().min() ==
                                Vec2F(11, 12) &&
                            (*enabled)->position == Vec2F(13, 12),
                        "borrowed physics templates are translated only in the returned values");

        auto spawn = projectile->net_store();
        if (!GameTest::check(spawn.has_value(), "encode the projectile spawn payload"))
            return;
        auto replica = catalog.net_load_projectile(*spawn);
        auto snapshot = projectile->snapshot_net_state();
        if (!GameTest::check(replica && snapshot,
                             "spawn a replica and obtain the legacy full-state layout"))
            return;
        auto& bytes = snapshot->first;
        if (!GameTest::check(bytes.size() > 5 && bytes[0] == 1 && bytes[1] == 1 && bytes[2] == 0 &&
                                 bytes[3] == 0 && bytes[4] == 1,
                             "wire header is followed by sorted force booleans, then sorted "
                             "collision booleans"))
            return;
        bytes[1] = 0;
        bytes[2] = 1;
        bytes[3] = 1;
        bytes[4] = 0;
        if (!GameTest::check((*replica)->read_net_state(bytes).has_value(),
                             "replica accepts the legacy enabled-element sequence"))
            return;
        auto replica_forces = (*replica)->force_regions();
        auto replica_collision = (*replica)->moving_collision(0);
        auto replica_disabled = (*replica)->moving_collision(1);
        GameTest::check(replica_forces && replica_forces->size() == 1 &&
                            std::get<DirectionalForceRegion>(replica_forces->front())
                                    .bounding_box()
                                    .min() == Vec2F(14, 12) &&
                            replica_collision && *replica_collision &&
                            (*replica_collision)->position == Vec2F(11, 12) && replica_disabled &&
                            !*replica_disabled,
                        "replica changes only its own enabled flags, and preserves ordered "
                        "template identity");
        auto unchanged = projectile->moving_collision(1);
        GameTest::
            check(unchanged && *unchanged && (*unchanged)->position == Vec2F(13, 12),
                  "replica network input cannot mutate the master's physics templates or flags");

        auto directional =
            catalog.create_projectile("templateFixture",
                                      JsonObject{{"statusEffects",
                                                  JsonArray{
                                                      JsonObject{{"effect", "fixtureAddedEffect"},
                                                                 {"duration", 2}}}},
                                                 {"knockbackDirectional", true},
                                                 {"knockback", 4}});
        auto malformed = catalog.create_projectile("templateFixture",
                                                   JsonObject{{"statusEffects", JsonArray{true}},
                                                              {"knockback", "broken"},
                                                              {"piercing", "broken"}});
        auto terrain_only = catalog.create_projectile("templateFixture",
                                                      JsonObject{{"statusEffects", JsonArray{true}},
                                                                 {"onlyHitTerrain", true}});
        if (!GameTest::check(directional && malformed && terrain_only,
                             "malformed query-only overrides do not affect spawn"))
            return;
        auto suppressed = (*terrain_only)->damage_sources();
        GameTest::check(suppressed && suppressed->empty() &&
                            !(*malformed)->hit_other(null_entity_id, DamageRequest{}),
                        "terrain-only suppresses bad damage overrides, while hit still reports an "
                        "invalid piercing override");

        auto storage = File::ephemeral_file(root.random());
        if (!GameTest::check(storage.has_value(), "create an isolated damage test world file"))
            return;
        auto world = WorldServer::create(root, Vec2U(2048, 2048), *storage);
        if (!GameTest::check(world.has_value(), "create the damage test world"))
            return;
        auto close_world = make_scope_exit(
            [&] { GameTest::check((*world)->close().has_value(), "close the damage test world"); });
        if (!GameTest::check((*world)->addEntity(projectile).has_value() &&
                                 (*world)->addEntity(*directional).has_value() &&
                                 (*world)->addEntity(*malformed).has_value(),
                             "attach the live damage sources to the world"))
            return;
        GameTest::check(projectile->hit_other(null_entity_id, DamageRequest{}).has_value() &&
                            projectile->should_destroy() == false,
                        "a projectile with the type's piercing default does not expire on hit");
        auto default_sources = projectile->damage_sources();
        if (!GameTest::check(default_sources && default_sources->size() == 1,
                             "default projectile emits a polygon source"))
            return;
        auto const& baseline = default_sources->front();
        GameTest::check(std::holds_alternative<PolyF>(baseline.damage_area) &&
                            std::holds_alternative<float>(baseline.knockback) &&
                            std::get<float>(baseline.knockback) == 2.0f &&
                            baseline.status_effects.size() == 1 &&
                            baseline.status_effects.front().unique_effect == "fixtureBaseEffect",
                        "default source borrows the type's effects and retains scalar knockback");

        (*directional)->set_power_multiplier(2);
        EntityDamageTeam team(TeamType::Enemy, 7);
        (*directional)->set_damage_team(team);
        (*directional)->movement_controller().set_rotation(std::numbers::pi_v<float> / 2);
        auto sources = (*directional)->damage_sources();
        if (!GameTest::check(sources && sources->size() == 1,
                             "directional projectile emits a polygon source"))
            return;
        auto const& source = sources->front();
        GameTest::check(source.damage == 6.0f && source.team == team &&
                            std::holds_alternative<Vec2F>(source.knockback) &&
                            std::abs(std::get<Vec2F>(source.knockback)[0]) < 0.001f &&
                            std::abs(std::get<Vec2F>(source.knockback)[1] - 4.0f) < 0.001f,
                        "damage uses live team, power multiplier and heading");
        GameTest::check(source.status_effects.size() == 2 &&
                            source.status_effects[0].unique_effect == "fixtureBaseEffect" &&
                            source.status_effects[1].unique_effect == "fixtureAddedEffect" &&
                            source.status_effects[1].duration == 2.0f,
                        "instance status effects append to the unmodified type defaults");
        GameTest::
            check(!(*malformed)->damage_sources(),
                  "an active damage query still reports its malformed instance status effect");
    });
