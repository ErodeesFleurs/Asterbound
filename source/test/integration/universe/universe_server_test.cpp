import star.json;
import star.json_codec;
import star.id_map;
import star.string;
import star.thread;
import star.game_types;
import star.rpc_promise;
import star.io_device;
import star.byte_array;
import std;
import star.set;
import star.ordered_map;
import star.casting;
import star.list;
import star.random;
import star.hash;
import star.map;
import star.ref_ptr;
import star.logging;
import star.universe;
import star.celestial_coordinate;
import star.uuid;
import star.world_geometry;
import star.entity;
import star.entity_map;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.world_parameters;
import star.world_tiles;
import star.item_descriptor;
import star.tile_entity;
import star.versioning_database;
import star.world_storage;
import star.world_services;
import star.world;
import star.chat_types;
import star.chat_processor;
import star.world_server;
import star.world_template;
import star.universe_settings;
import star.universe_server;
import star.host_address;
import star.net_compatibility;
import star.net_packet_socket;
import star.server_client_context;
import star.universe_connection;
import star.warping;
import star.system_world;
import star.world_server_thread;
import star.universe_client;
import star.command_processor;
import star.message_types;
import star.assets;
import star.configuration;
import star.content_runtime;
import star.root;
import star.game_test;
import star.test_universe;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.material_types;
import star.material_database;
import star.rect;
import star.object;
import star.object_database;
import star.format;
import star.game_timers;
import star.time;

#include "gtest/gtest.h"

import star.test_world_server;

namespace Star {
// Drive individual coordinator passes while using real world workers and
// local transports. No universe loop races the stop/admission boundary.
struct UniverseServerWarpTestAccess {
    static std::expected<UniverseConnection, StarException>
    connect(UniverseServer& server, std::shared_ptr<ServerClientContext> const& client) {
        auto [local, remote] = LocalPacketSocket::open_pair();
        auto id = client->client_id();
        if (auto added = server.connectionServer_->add_connection(
                id, UniverseConnection(std::move(local))); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = server.clients_.try_emplace(id, client); !added)
            return std::unexpected(std::move(added.error()));
        if (auto joined = server.chatProcessor_.connect_client(id, client->player_name(),
                                                              client->creation_time()); !joined)
            return std::unexpected(std::move(joined.error()));
        return UniverseConnection(std::move(remote));
    }

    static auto ship(UniverseServer& server, ServerClientContext const& client) {
        std::lock_guard mainLock(server.mainLock_);
        std::shared_lock clientsLock(server.clientsLock_);
        return server.create_world_(ClientShipWorldId(client.player_uuid()));
    }

    static auto retire(UniverseServer& server) {
        return server.shutdown_inactive_worlds_();
    }

    static auto fly(UniverseServer& server) {
        auto binding = server.root_.content().pin();
        return server.fly_ships_(binding.snapshot());
    }

    static auto warp(UniverseServer& server) {
        return server.warp_players_();
    }

    static bool expire_preparation(UniverseServer& server, ConnectionId client) {
        std::lock_guard lock(server.mainLock_);
        auto pending = server.pendingPlayerWarps_.find_ref(client);
        if (!pending || !pending->get().preparation)
            return false;
        pending->get().preparation->deadline = std::chrono::steady_clock::time_point::min();
        return true;
    }

    static auto reap(UniverseServer& server) {
        return server.reap_connections_();
    }
};
}  // namespace Star

using namespace Star;

const GameTestRegistration SERVER_RUN("ServerTest", "Run", [](GameTest& fixture) {
    auto server =
        UniverseServer::create(fixture.root(), fixture.root().to_storage_path("universe"));
    ASSERT_TRUE(server) << server.error().what();
    auto started = (*server)->start();
    ASSERT_TRUE(started && *started);
    auto stopped = (*server)->stop();
    EXPECT_TRUE(stopped) << (stopped ? "" : stopped.error().what());
    auto joined = (*server)->join();
    ASSERT_TRUE(joined && !*joined);
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto closed = (*server)->close();
        ASSERT_TRUE(closed) << closed.error().what();
    }
});

const GameTestRegistration
    COMMAND_DISPATCH("ServerTest", "CommandDispatchAndPatchedHelp", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"replace","path":"/basicCommands","value":{"z":"last","topic":"first","help":"footer"}},
    {"op":"replace","path":"/asterboundCommands","value":{"topic":"second","mod":"patched command"}},
    {"op":"replace","path":"/adminCommands","value":{"secret":"admin topic"}},
    {"op":"replace","path":"/basicHelpText","value":"Basic: <commands>"},
    {"op":"replace","path":"/asterboundHelpText","value":"Mod: <commands>"},
    {"op":"remove","path":"/asterboundDebugCommands"}
  ])"),
                                     File::relative_to(overlay, "help.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"replace","path":"/commandProcessorScripts","value":[
      "/command_probe.lua", "/scripts/asterbound/servercommands/servercommands.lua"
    ]}
  ])"),
                                     File::relative_to(overlay, "universe_server.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(
    function command(name, id, args)
      if name == "LuaProbe" then return name .. ":" .. table.concat(args, "|") end
      if name == "declined" then return nil end
      if name == "silent" then return "" end
      if name == "literal" then return "nil" end
      if name == "negative" then return false end
      if name == "zero" then return 0 end
    end
  )"),
                                     File::relative_to(overlay, "command_probe.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto config = (*root)->configuration();
        ASSERT_TRUE(config) << config.error().what();
        ASSERT_TRUE((*config)->set("allowAdminCommands", false));
        auto server = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(server) << server.error().what();
        auto processor = CommandProcessor::create(**root, **server);
        ASSERT_TRUE(processor) << processor.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*processor)->close()); });
        auto expectReply = [](std::expected<ServerCommandResult, StarException> result,
                              std::string_view expected) {
            ASSERT_TRUE(result) << result.error().what();
            ASSERT_TRUE(std::holds_alternative<String>(*result));
            EXPECT_EQ(std::get<String>(*result).utf8(), expected);
        };
        auto user = [&](String const& name, String const& args) {
            return (*processor)->user_command(1, name, args);
        };
        auto admin = [&](String const& name, String const& args) {
            return (*server)->admin_command(name, args);
        };

        // Point queries consult even the admin categories, but stop on the first match.
        // The absent final category is not needed for a non-admin's summary either.
        expectReply(user("HeLp", "topic"), "first");
        expectReply(user("help", "mod"), "patched command");
        expectReply(user("help", "secret"), "admin topic");
        expectReply(user("help", ""), "Basic: /help, /topic, /z\nMod: /mod, /topic\nfooter");
        EXPECT_FALSE(admin("help", ""));
        expectReply(user("SpAwNiTeM", ""), "Admin commands disabled on this server.");
        expectReply(user("eval", ""),
                    "The execute server script command can only be used locally.");
        expectReply(user("entityeval", ""),
                    "The execute server entity script command can only be used locally.");
        ASSERT_TRUE((*config)->set("allowAdminCommands", true));
        ASSERT_TRUE((*config)->set("allowAdminCommandsFromAnyone", false));
        expectReply(user("spawnitem", ""), "Insufficient privileges to spawn items.");
        expectReply(user("disablespawning", ""),
                    "Insufficient privileges to disable world spawning.");
        expectReply(user("whereami", ""), "Your current location is Nowhere");
        expectReply(user("whereis", "@nobody"), "Your current location is Nowhere");
        expectReply(admin("WHEREAMI", "@nobody"), "No user with specifier @nobody found.");
        expectReply(admin("WhereIs", "@nobody"), "No user with specifier @nobody found.");
        expectReply(admin("LuaProbe", R"('first two' '' three)"), "LuaProbe:first two||three");
        expectReply(user("declined", "private argument"),
                    "Unknown command '/declined'. Type /help for a list of available commands.");
        expectReply(admin("absent", ""),
                    "Unknown command '/absent'. Type /help for a list of available commands.");
        expectReply(user("silent", ""), "");
        expectReply(user("literal", ""), "nil");
        expectReply(user("negative", ""), "false");
        expectReply(user("zero", ""), "0");
        expectReply(user("asterhelp", ""), "Available Asterbound server commands:\n^cyan;asterhelp");
        expectReply(admin("eval", "return nil"), "nil");

        expectReply(admin("TiMeWaRp", ""), "Not enough arguments to /timewarp");
        expectReply(admin("timewarp", "later"),
                    "Could not parse the argument later as a time adjustment");
        expectReply(admin("timewarp", "-0"), "You suck at time travel.");
        expectReply(admin("timewarp", "-1"), "Great Scott! We can't go back in time!");
        expectReply(admin("timewarp", "-1 please"), "And then a step to the right...");
        expectReply(admin("timewarp", "1"), "It's just a jump to the left...");
        expectReply(admin("enablespawning", ""), "enabling monster spawning failed");
        expectReply(admin("disablespawning", ""), "disabling monster spawning failed");
        expectReply(admin("spawnitem", "probe 1 ["), "Could not parse item parameters");
        expectReply(admin("spawnitem", "probe invalid"), "Could not load item 'probe'");
        expectReply(admin("spawntreasure", "probe invalid"), "Could not load item 'probe'");
        expectReply(admin("spawnvehicle", "probe []"), "Could not spawn vehicle");
        expectReply(admin("spawnstagehand", "probe []"),
                    "Could not spawn Stagehand of type 'probe []'");
    });

const GameTestRegistration
    UNIVERSE_DIRECTORY_LOCK("ServerTest", "DirectoryLockPrecedesLuaInit", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"add","path":"/scriptContexts/lockProbe","value":["/lock_probe.lua"]}
  ])"),
                                     File::relative_to(overlay, "universe_server.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(
    function init()
      root.setConfiguration("lockProbeCount", root.getConfiguration("lockProbeCount") + 1)
    end
  )"),
                                     File::relative_to(overlay, "lock_probe.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto config = (*root)->configuration();
        ASSERT_TRUE(config) << config.error().what();
        ASSERT_TRUE((*config)->set("lockProbeCount", 0));
        ASSERT_TRUE((*config)->set("clearUniverseFiles", true));
        auto universe = (*root)->to_storage_path("universe");
        {
            auto holder = UniverseServer::create(**root, universe);
            ASSERT_TRUE(holder) << holder.error().what();
            ASSERT_EQ((*config)->get("lockProbeCount"), Json(1));
            auto contender = UniverseServer::create(**root, universe);
            ASSERT_FALSE(contender);
            EXPECT_NE(std::string_view(contender.error().what()).find("Could not acquire lock"),
                      std::string_view::npos);
            EXPECT_EQ((*config)->get("lockProbeCount"), Json(1));
        }

        // Configuration is validated under the lock, before starting any scripts.
        ASSERT_TRUE((*config)->set("clearUniverseFiles", "not a boolean"));
        auto rejected = UniverseServer::create(**root, universe);
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().is<JsonException>());
        ASSERT_EQ((*config)->get("lockProbeCount"), Json(1));
        ASSERT_TRUE((*config)->set("clearUniverseFiles", false));

        // CommandProcessor is built after universe init. Failure here must also
        // release the directory and allow another server to start.
        auto patch = File::relative_to(overlay, "universe_server.config.patch");
        auto original = File::read_file(patch);
        ASSERT_TRUE(original) << original.error().what();
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"add","path":"/scriptContexts/lockProbe","value":["/lock_probe.lua"]},
    {"op":"replace","path":"/commandProcessorScripts","value":false}
  ])"),
                                     patch));
        ASSERT_TRUE((*root)->hot_reload());
        auto failed = UniverseServer::create(**root, universe);
        ASSERT_FALSE(failed);
        ASSERT_EQ((*config)->get("lockProbeCount"), Json(2));

        ASSERT_TRUE(File::write_file(*original, patch));
        ASSERT_TRUE((*root)->hot_reload());
        auto successor = UniverseServer::create(**root, universe);
        ASSERT_TRUE(successor) << successor.error().what();
        EXPECT_EQ((*config)->get("lockProbeCount"), Json(3));
    });

constexpr char SAVED_UNIVERSE_UUID[] = "0123456789abcdef0123456789abcdef";
constexpr double SAVED_UNIVERSE_TIME = 30000;

std::expected<std::unique_ptr<Root>, StarException>
universe_settings_test_root(GameTest& fixture, String const& directory,
                            String const& overlay = {}) {
    auto settings = fixture.root_settings();
    if (!overlay.empty())
        settings.assetSources.push_back(overlay);
    settings.storageDirectory = directory;
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    auto root = Root::create(std::move(settings));
    if (!root)
        return std::unexpected(std::move(root.error()));
    auto config = (*root)->configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto result = (*config)->set("clearUniverseFiles", false); !result)
        return std::unexpected(std::move(result.error()));
    return root;
}

const GameTestRegistration WORKER_ERROR_SURVIVES_CLOSE(
    "ServerTest", "WorkerErrorSurvivesCloseAndCleanupRetry", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            String(R"([{"op":"replace","path":"/mainWakeupInterval","value":"invalid interval"}])"),
            File::relative_to(overlay, "universe_server.config.patch")));
        auto root =
            universe_settings_test_root(fixture, File::relative_to(*directory, "storage"), overlay);
        ASSERT_TRUE(root) << root.error().what();

        {
            auto server = UniverseServer::create(**root, File::relative_to(*directory, "clean"));
            ASSERT_TRUE(server) << server.error().what();
            auto started = (*server)->start();
            ASSERT_TRUE(started && *started);
            auto closed = (*server)->close();
            ASSERT_FALSE(closed);
            EXPECT_TRUE(closed.error().is<JsonException>()) << closed.error().what();
            EXPECT_NE(closed.error().what().find("Improper conversion to int"), std::string::npos);
        }

        auto universe = File::relative_to(*directory, "retry");
        auto server = UniverseServer::create(**root, universe);
        ASSERT_TRUE(server) << server.error().what();
        // Exclusive staging-file creation fails without changing the save itself.
        auto settingsStage = File::relative_to(universe, "universe.dat.new");
        auto indexPath = File::relative_to(universe, "tempworlds.index");
        auto indexStage = indexPath + ".new";
        ASSERT_TRUE(File::write_file(String("occupied"), settingsStage));
        auto started = (*server)->start();
        ASSERT_TRUE(started && *started);
        auto joined = (*server)->join();
        ASSERT_TRUE(joined && *joined);
        ASSERT_TRUE(File::remove(settingsStage));
        ASSERT_TRUE(File::remove(indexPath));
        ASSERT_TRUE(File::write_file(String("occupied"), indexStage));

        auto failed = (*server)->close();
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<JsonException>()) << failed.error().what();
        auto const& report = failed.error().what();
        EXPECT_NE(report.find("Improper conversion to int"), std::string::npos);
        EXPECT_NE(report.find("universe.dat.new"), std::string::npos);
        EXPECT_NE(report.find("tempworlds.index.new"), std::string::npos);
        ASSERT_TRUE(VersionedJson::read_file(File::relative_to(universe, "universe.dat")));
        ASSERT_TRUE(File::remove(indexStage));

        auto recovered = (*server)->close();
        ASSERT_FALSE(recovered);
        EXPECT_EQ(recovered.error().what(), report);
        ASSERT_TRUE(VersionedJson::read_file(indexPath));
        auto repeated = (*server)->close();
        ASSERT_FALSE(repeated);
        EXPECT_EQ(repeated.error().what(), report);
    });

std::expected<void, StarException> write_universe_settings_test_save(Root& root, String const& path,
                                                                     Json savedTime) {
    auto database = root.content().get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto settings =
        (*database)->make_current_versioned_json("UniverseSettings",
                                                 JsonObject{{"uuid", SAVED_UNIVERSE_UUID},
                                                            {"flags", JsonArray{"settingsProbe"}},
                                                            {"time", std::move(savedTime)}});
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    return VersionedJson::write_file(*settings, path);
}

List<String> universe_settings_backups(List<std::pair<String, bool>> const& entries) {
    List<String> backups;
    for (auto const& [name, isDirectory] : entries) {
        if (!isDirectory && name.utf8().starts_with("universe.dat.") &&
            name.utf8().ends_with(".fail"))
            backups.push_back(name);
    }
    return backups;
}

const GameTestRegistration FLAG_CATALOG_PRESERVES_SAVED_SETTINGS(
    "ServerTest", "FlagCatalogFailurePreservesSavedSettings", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto validOverlay = File::relative_to(*directory, "valid-assets");
        ASSERT_TRUE(File::create_directory(validOverlay));
        ASSERT_TRUE(
            File::write_file(String(R"([
                {"op":"add","path":"/settingsProbe","value":{"actions":[
                    {"type":"placeDungeon","targetInstance":"settingsProbeWorld",
                     "dungeonId":"settingsProbeDungeon","targetPosition":[7,11]}
                ]}}
            ])"),
                             File::relative_to(validOverlay, "universeflags.config.patch")));
        auto root = universe_settings_test_root(fixture, File::relative_to(*directory, "storage"),
                                                validOverlay);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = File::relative_to(*directory, "universe");
        ASSERT_TRUE(File::create_directory(universe));
        auto path = File::relative_to(universe, "universe.dat");
        auto written = write_universe_settings_test_save(**root, path, SAVED_UNIVERSE_TIME);
        ASSERT_TRUE(written) << written.error().what();
        auto original = File::read_file(path);
        ASSERT_TRUE(original) << original.error().what();

        auto invalidOverlay = File::relative_to(*directory, "invalid-assets");
        ASSERT_TRUE(File::create_directory(invalidOverlay));
        ASSERT_TRUE(
            File::write_file(String(R"([
                {"op":"add","path":"/invalidSettingsProbe","value":{"actions":[
                    {"type":"invalidSettingsAction"}
                ]}}
            ])"),
                             File::relative_to(invalidOverlay, "universeflags.config.patch")));
        auto badRoot = universe_settings_test_root(fixture, File::relative_to(*directory, "bad"),
                                                   invalidOverlay);
        ASSERT_TRUE(badRoot) << badRoot.error().what();
        auto failed = UniverseServer::create(**badRoot, universe);
        ASSERT_FALSE(failed);
        auto const& failure = failed.error().diagnostic_summary();
        EXPECT_EQ(failure->asset, "/universeflags.config");
        EXPECT_NE(failure->reason.find("invalidSettingsAction"), std::string::npos);
        auto retained = File::read_file(path);
        ASSERT_TRUE(retained) << retained.error().what();
        EXPECT_EQ(*retained, *original);
        auto entries = File::directory_entries(universe);
        ASSERT_TRUE(entries) << entries.error().what();
        EXPECT_TRUE(universe_settings_backups(*entries).empty());

        auto restored = UniverseServer::create(**root, universe);
        ASSERT_TRUE(restored) << restored.error().what();
        auto settings = (*restored)->universe_settings();
        EXPECT_EQ(settings->uuid().hex(), SAVED_UNIVERSE_UUID);
        EXPECT_EQ(settings->flags(), StringSet{"settingsProbe"});
        EXPECT_TRUE(settings->has_flag("settingsProbe"));
        EXPECT_TRUE(settings->pull_pending_flag_actions().empty());
        auto actions = settings->current_flag_actions_for_instance_world("settingsProbeWorld");
        ASSERT_EQ(actions.size(), 1u);
        EXPECT_EQ(actions.front().dungeonId, "settingsProbeDungeon");
        auto clock = (*restored)->universe_clock();
        EXPECT_TRUE(clock->running());
        EXPECT_GE(clock->time(), SAVED_UNIVERSE_TIME);
        EXPECT_LT(clock->time(), SAVED_UNIVERSE_TIME + 60);
        auto closed = (*restored)->close();
        EXPECT_TRUE(closed) << (closed ? "" : closed.error().what());
    });

const GameTestRegistration MALFORMED_UNIVERSE_SETTINGS_RECOVER(
    "ServerTest", "MalformedSavedSettingsRecoverToDefaults", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = universe_settings_test_root(fixture, File::relative_to(*directory, "storage"));
        ASSERT_TRUE(root) << root.error().what();
        auto universe = File::relative_to(*directory, "universe");
        ASSERT_TRUE(File::create_directory(universe));
        auto path = File::relative_to(universe, "universe.dat");
        auto written = write_universe_settings_test_save(**root, path, "invalid time");
        ASSERT_TRUE(written) << written.error().what();
        auto malformed = File::read_file(path);
        ASSERT_TRUE(malformed) << malformed.error().what();

        auto server = UniverseServer::create(**root, universe);
        ASSERT_TRUE(server) << server.error().what();
        auto settings = (*server)->universe_settings();
        EXPECT_NE(settings->uuid().hex(), SAVED_UNIVERSE_UUID);
        EXPECT_TRUE(settings->flags().empty());
        auto clock = (*server)->universe_clock();
        EXPECT_TRUE(clock->running());
        EXPECT_GE(clock->time(), 0.0);
        EXPECT_LT(clock->time(), 60.0);
        auto exists = File::exists(path);
        ASSERT_TRUE(exists) << exists.error().what();
        EXPECT_FALSE(*exists);
        auto entries = File::directory_entries(universe);
        ASSERT_TRUE(entries) << entries.error().what();
        auto backups = universe_settings_backups(*entries);
        ASSERT_EQ(backups.size(), 1u);
        auto backup = File::read_file(File::relative_to(universe, backups.front()));
        ASSERT_TRUE(backup) << backup.error().what();
        EXPECT_EQ(*backup, *malformed);

        auto closed = (*server)->close();
        ASSERT_TRUE(closed) << closed.error().what();
        auto saved = VersionedJson::read_file(path);
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(saved->content.get<String>("uuid"), settings->uuid().hex());
        EXPECT_EQ(saved->content.get<JsonArray>("flags"), JsonArray{});
        auto savedTime = saved->content.get<double>("time");
        ASSERT_TRUE(savedTime) << savedTime.error().what();
        EXPECT_GE(*savedTime, 0.0);
        EXPECT_LT(*savedTime, 60.0);
    });

const GameTestRegistration RESTORED_UNIVERSE_SETTINGS_PRESERVE_RNG(
    "ServerTest", "RestoredSettingsDoNotGenerateUuid", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = universe_settings_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto uuid = Uuid::from_hex(SAVED_UNIVERSE_UUID);
        ASSERT_TRUE(uuid) << uuid.error().what();
        constexpr std::uint64_t SEED = 0x48e2af0b;
        (*root)->random().seed(SEED);
        RandomSource control(SEED);
        auto restored =
            UniverseSettings::create(**root, UniverseSettings::Stored{*uuid, {"settingsProbe"}});
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ((*restored)->uuid(), *uuid);
        EXPECT_EQ((*restored)->flags(), StringSet{"settingsProbe"});
        EXPECT_EQ((*root)->random().next_u64(), control.next_u64());
    });

const GameTestRegistration COMMAND_LIST(
    "ServerTest", "ListUsesCurrentSessionIdentity", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        auto uuid = Uuid(root.random());
        auto client = ServerClientContext::create(root, 1, {}, NetCompatibilityRules(15u), uuid,
                                                  "Owner", "human", true, {}, {"human"}, {});
        ASSERT_TRUE(client);
        ASSERT_FALSE(server.client_identity(1));
        auto wire = UniverseServerWarpTestAccess::connect(server, *client);
        ASSERT_TRUE(wire);
        auto listing = server.admin_command("list", "");
        ASSERT_TRUE(listing) << listing.error().what();
        ASSERT_TRUE(std::holds_alternative<String>(*listing));
        EXPECT_EQ(std::get<String>(*listing), Star::format("$1 : Owner : ${}", uuid.hex()));
    });

const GameTestRegistration FLIGHT_SESSION_RETIREMENT(
    "ServerTest", "ReusedConnectionDoesNotLaunchPreviousPlayersShip", [](GameTest& fixture) {
        using Access = UniverseServerWarpTestAccess;
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        auto makeClient = [&] {
            return ServerClientContext::create(root, 1, {}, NetCompatibilityRules(15u),
                                               Uuid(root.random()), "Pilot", "human", true,
                                               {}, {"human"}, {});
        };
        auto first = makeClient();
        ASSERT_TRUE(first);
        auto firstWire = Access::connect(server, *first);
        ASSERT_TRUE(firstWire);
        ASSERT_TRUE(server.client_fly_ship(1, {}, {}));
        ASSERT_TRUE(server.disconnect_client(1, "Leaving"));
        ASSERT_TRUE(Access::reap(server));
        ASSERT_FALSE(server.is_connected_client(1));

        auto next = makeClient();
        ASSERT_TRUE(next);
        auto nextWire = Access::connect(server, *next);
        ASSERT_TRUE(nextWire);
        auto ship = ClientShipWorldId((*next)->player_uuid());
        ASSERT_TRUE(Access::fly(server));
        EXPECT_FALSE(server.is_world_active(ship));
        ASSERT_TRUE(server.client_fly_ship(1, {}, {}));
        ASSERT_TRUE(Access::fly(server));
        EXPECT_TRUE(server.is_world_active(ship));
    });

const GameTestRegistration WARP_PREPARATION(
    "ServerTest", "ColdWarpKeepsSourceUntilDestinationReady", [](GameTest& fixture) {
        using Access = UniverseServerWarpTestAccess;
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto owner = ServerClientContext::create(root, 1, {}, NetCompatibilityRules(15u),
                                                 Uuid(root.random()), "Owner", "human", true,
                                                 {}, {"human"}, {});
        auto guest = ServerClientContext::create(root, 2, {}, NetCompatibilityRules(15u),
                                                 Uuid(root.random()), "Guest", "human", true,
                                                 {}, {"human"}, {});
        ASSERT_TRUE(owner && guest);
        auto ownerWire = Access::connect(server, *owner);
        auto guestWire = Access::connect(server, *guest);
        ASSERT_TRUE(ownerWire && guestWire);
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        auto source = Access::ship(server, **owner);
        auto home = Access::ship(server, **guest);
        ASSERT_TRUE(source && *source && home && *home);
        auto id = (*guest)->client_id();
        ASSERT_EQ((*source)->add_client(id, SpawnTargetPosition(1024, 1024), true), true);
        (*guest)->set_player_world(*source);
        // Only the explicit storage drain below may advance the destination.
        (*home)->set_pause(std::make_shared<std::atomic<bool>>(true));
        auto request = [&](SpawnTarget target) {
            return server.client_warp_player(id,
                                             WarpToWorld((*home)->world_id(), std::move(target)));
        };
        auto stillAtSource = [&] {
            EXPECT_EQ((*guest)->player_world(), *source);
            EXPECT_TRUE((*source)->has_client(id));
            EXPECT_FALSE((*home)->has_client(id));
            EXPECT_FALSE((*home)->server_error_occurred());
        };

        for (auto target : std::array<SpawnTarget, 2>{SpawnTargetUniqueEntity("missing-teleporter"),
                                                       SpawnTargetPosition(256, -1)}) {
            ASSERT_TRUE(request(std::move(target)));
            ASSERT_TRUE(Access::warp(server));
            stillAtSource();
            EXPECT_FALSE(Access::expire_preparation(server, id));
        }

        Vec2F const destination{256.5f, 256.5f};
        ASSERT_TRUE(request(SpawnTargetPosition(destination)));
        ASSERT_TRUE(Access::warp(server));
        stillAtSource();
        auto drained = (*home)->execute_action(
            [&](WorldServerThread&, WorldServer& world) -> std::expected<void, StarException> {
                auto landing = RectI::with_center(Vec2I::floor(destination), {2, 2});
                EXPECT_EQ(world.region_active(landing), false);
                if (auto result = WorldServerTestAccess::generate_queued_sectors(world); !result)
                    return result;
                EXPECT_EQ(world.region_active(landing), true);
                return {};
            });
        ASSERT_TRUE(drained) << drained.error().what();
        stillAtSource();
        ASSERT_TRUE(Access::warp(server));
        EXPECT_EQ((*guest)->player_world(), *home);
        EXPECT_FALSE((*source)->has_client(id));
        EXPECT_TRUE((*home)->has_client(id));

        // A second cold warp must also complete if the destination cannot tick.
        // Move the real deadline, without sleeping or driving a simulation step.
        ASSERT_TRUE(request(SpawnTargetPosition(1700, 1600)));
        ASSERT_TRUE(Access::warp(server));
        ASSERT_TRUE(Access::expire_preparation(server, id));
        ASSERT_TRUE(Access::warp(server));
        EXPECT_FALSE(Access::expire_preparation(server, id));
        EXPECT_TRUE((*home)->has_client(id));
        ASSERT_TRUE((*home)->execute_action(
            [](WorldServerThread&, WorldServer& world) -> std::expected<void, StarException> {
                EXPECT_EQ(world.region_active(RectI::with_center(Vec2I(1700, 1600), {2, 2})), true);
                return {};
            }));
    });

const GameTestRegistration STOPPED_WORLD_EVACUATION(
    "ServerTest", "StoppedWorldEvacuatesGuestToOwnShip", [](GameTest& fixture) {
        using Access = UniverseServerWarpTestAccess;
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseServer::create(root, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto owner = ServerClientContext::create(root, 1, {}, NetCompatibilityRules(15u),
                                                 Uuid(root.random()), "Owner", "human", true,
                                                 {}, {"human"}, {});
        auto guest = ServerClientContext::create(root, 2, {}, NetCompatibilityRules(15u),
                                                 Uuid(root.random()), "Guest", "human", true,
                                                 {}, {"human"}, {});
        ASSERT_TRUE(owner && guest);
        auto ownerWire = Access::connect(server, *owner);
        auto guestWire = Access::connect(server, *guest);
        ASSERT_TRUE(ownerWire && guestWire);
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        auto source = Access::ship(server, **owner);
        auto home = Access::ship(server, **guest);
        ASSERT_TRUE(source && *source && home && *home);
        auto id = (*guest)->client_id();
        ASSERT_EQ((*source)->add_client(id, SpawnTargetPosition(Vec2F(1024, 1024)), true), true);
        (*guest)->set_player_world(*source);
        (*guest)->set_player_return_warp(WarpToWorld((*source)->world_id()));
        // Keep the empty ship resident regardless of the world's sweep order.
        ASSERT_TRUE(server.client_warp_player(id, WarpAlias::OwnShip));
        ASSERT_TRUE((*source)->stop());
        ASSERT_TRUE(Access::retire(server));
        EXPECT_TRUE((*source)->has_client(id));
        // A stale return request must not send the guest back to the retired ship.
        ASSERT_TRUE(server.client_warp_player(id, WarpAlias::Return));
        auto moved = Access::warp(server);
        ASSERT_TRUE(moved) << moved.error().what();
        EXPECT_FALSE((*source)->has_client(id));
        EXPECT_TRUE((*home)->has_client(id));
        EXPECT_EQ((*guest)->player_world(), *home);
        EXPECT_FALSE((*guest)->player_return_warp());
        EXPECT_EQ((*guest)->player_revive_warp().world, (*home)->world_id());
        EXPECT_TRUE(Access::retire(server));
        EXPECT_TRUE(Access::reap(server));
        EXPECT_EQ(server.number_of_clients(), 2u);
    });

const GameTestRegistration FAILED_SHIP_ADMISSION(
    "ServerTest", "FailedShipAdmissionDisconnectsOnlyStrandedPlayer", [](GameTest& fixture) {
        using Access = UniverseServerWarpTestAccess;
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            // The world itself uses normal interpolation; only admission of
            // the local connection reads this invalid tracker configuration.
            String(R"([{"op":"add","path":"/interpolationSettings/local","value":{"entityUpdateDelta":false}}])"),
            File::relative_to(overlay, "worldserver.config.patch")));
        auto root = universe_settings_test_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        auto stranded = ServerClientContext::create(**root, 1, {}, NetCompatibilityRules(15u),
                                                    Uuid((*root)->random()), "Stranded", "human",
                                                    true, {}, {"human"}, {});
        auto other = ServerClientContext::create(**root, 2, {}, NetCompatibilityRules(15u),
                                                 Uuid((*root)->random()), "Other", "human", true,
                                                 {}, {"human"}, {});
        ASSERT_TRUE(stranded && other);
        auto wire = Access::connect(server, *stranded);
        auto otherWire = Access::connect(server, *other);
        ASSERT_TRUE(wire && otherWire);
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        auto ship = Access::ship(server, **stranded);
        ASSERT_TRUE(ship) << ship.error().what();
        ASSERT_TRUE(*ship);
        ASSERT_TRUE(server.client_warp_player(1, WarpAlias::OwnShip));
        auto rejected = Access::warp(server);
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_TRUE((*ship)->server_error_occurred());
        EXPECT_FALSE((*ship)->has_client(1));
        // The admission failure and worker retirement both request disconnection.
        auto retired = Access::retire(server);
        ASSERT_TRUE(retired) << retired.error().what();
        ASSERT_TRUE(Access::reap(server));
        EXPECT_FALSE(server.is_connected_client(1));
        EXPECT_TRUE(server.is_connected_client(2));
        EXPECT_TRUE(Access::warp(server));
    });

const GameTestRegistration UNREADABLE_SHIP_CHUNKS(
    "ServerTest", "FailedShipLoadPreservesOriginalChunks", [](GameTest& fixture) {
        using Access = UniverseServerWarpTestAccess;
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = universe_settings_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto& server = **universe;
        WorldChunks original{{ByteArray::from_string("12345"), ByteArray::from_string("broken")}};
        auto owner = ServerClientContext::create(**root, 1, {}, NetCompatibilityRules(15u),
                                                 Uuid((*root)->random()), "Owner", "human", true,
                                                 original, {"human"}, {});
        ASSERT_TRUE(owner) << owner.error().what();
        auto wire = Access::connect(server, *owner);
        ASSERT_TRUE(wire) << wire.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        auto failed = Access::ship(server, **owner);
        ASSERT_TRUE(failed) << failed.error().what();
        EXPECT_FALSE(*failed);
        ASSERT_TRUE(Access::reap(server));
        EXPECT_FALSE(server.is_connected_client(1));
        EXPECT_EQ((*owner)->ship_chunks(), original);
    });

const GameTestRegistration FIDELITY_SCHEDULE_INTERVALS_AND_OFFSETS(
    "ServerTest", "FidelityScheduleIntervalsAndOffsets", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        using Timing = WorldServerTestAccess::Timing;
        constexpr std::array<std::string_view, 7> NAMES{"wiringUpdate",
                                                        "liquidUpdate",
                                                        "fallingBlocksUpdate",
                                                        "blockDamageUpdate",
                                                        "worldStorageTick",
                                                        "worldStorageGenerate",
                                                        "environmentUpdate"};
        JsonObject medium;
        for (std::size_t i = 0; i < NAMES.size(); ++i)
            medium[NAMES[i]] = JsonArray{Json(i + 2), Json(i + 1)};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", std::move(medium)}});

        // The production thread selects fidelity each tick, even while paused.
        // Each configured interval is returned unchanged for elapsed-time consumers.
        for (std::uint64_t step = 0; step < 32; ++step) {
            ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
            for (std::size_t i = 0; i < NAMES.size(); ++i) {
                auto scheduled =
                    WorldServerTestAccess::schedule(*world, static_cast<Timing>(i), step);
                ASSERT_TRUE(scheduled) << scheduled.error().what();
                std::optional<unsigned> expected;
                if ((step + i + 1) % (i + 2) == 0)
                    expected = static_cast<unsigned>(i + 2);
                EXPECT_EQ(*scheduled, expected) << NAMES[i] << " step " << step;
            }
        }

        // Keep the original unsigned step/offset wraparound arithmetic.
        auto step = std::numeric_limits<std::uint64_t>::max();
        auto scheduled = WorldServerTestAccess::schedule(*world, Timing::Wiring, step);
        ASSERT_TRUE(scheduled) << scheduled.error().what();
        EXPECT_EQ(*scheduled, std::optional<unsigned>(2));
    });

const GameTestRegistration FIDELITY_SCHEDULE_CONFIGURATION_CHANGES(
    "ServerTest", "FidelityScheduleConfigurationChanges", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        using Timing = WorldServerTestAccess::Timing;
        using Limit = WorldServerTestAccess::Limit;
        auto settings = Json::parse(R"({
    "medium": {"blockDamageUpdate":[3,1], "worldStorageTick":[5,2],
      "liquidEngineBackgroundProcessingLimit":7},
    "high": {"blockDamageUpdate":[2,0], "worldStorageTick":[4,0],
      "liquidEngineBackgroundProcessingLimit":11, "worldStorageGenerationLevelLimit":13}
  })");
        ASSERT_TRUE(settings) << settings.error().what();
        WorldServerTestAccess::set_configuration(*world, *settings);
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto damage = WorldServerTestAccess::schedule(*world, Timing::BlockDamage, 2);
        auto storageTick = WorldServerTestAccess::schedule(*world, Timing::StorageTick, 3);
        ASSERT_TRUE(damage);
        ASSERT_TRUE(storageTick);
        EXPECT_EQ(*damage, std::optional<unsigned>(3));
        EXPECT_EQ(*storageTick, std::optional<unsigned>(5));
        auto liquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
        auto generation = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
        ASSERT_TRUE(liquid);
        ASSERT_TRUE(generation);
        EXPECT_EQ(*liquid, std::optional<std::uint64_t>(7));
        EXPECT_FALSE(*generation);  // Missing optional limits are successful cached values.

        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::High));
        damage = WorldServerTestAccess::schedule(*world, Timing::BlockDamage, 2);
        storageTick = WorldServerTestAccess::schedule(*world, Timing::StorageTick, 3);
        liquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
        generation = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
        ASSERT_TRUE(damage);
        ASSERT_TRUE(storageTick);
        ASSERT_TRUE(liquid);
        ASSERT_TRUE(generation);
        EXPECT_EQ(*damage, std::optional<unsigned>(2));
        EXPECT_FALSE(*storageTick);
        EXPECT_EQ(*liquid, std::optional<std::uint64_t>(11));
        EXPECT_EQ(*generation, std::optional<std::uint64_t>(13));

        // Replacing configuration without changing fidelity must invalidate both
        // schedule and optional-limit values, including cached absence.
        WorldServerTestAccess::
            set_configuration(*world,
                              JsonObject{
                                  {"high", JsonObject{{"blockDamageUpdate", JsonArray{5, 1}},
                                                      {"worldStorageTick", JsonArray{3, 0}},
                                                      {"worldStorageGenerationLevelLimit", 17}}}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::High));
        damage = WorldServerTestAccess::schedule(*world, Timing::BlockDamage, 4);
        storageTick = WorldServerTestAccess::schedule(*world, Timing::StorageTick, 3);
        liquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
        generation = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
        ASSERT_TRUE(damage);
        ASSERT_TRUE(storageTick);
        ASSERT_TRUE(liquid);
        ASSERT_TRUE(generation);
        EXPECT_EQ(*damage, std::optional<unsigned>(5));
        EXPECT_EQ(*storageTick, std::optional<unsigned>(3));
        EXPECT_FALSE(*liquid);
        EXPECT_EQ(*generation, std::optional<std::uint64_t>(17));
    });

const GameTestRegistration FIDELITY_SCHEDULE_LAZY_ERRORS(
    "ServerTest", "FidelityScheduleLazyErrors", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        using Timing = WorldServerTestAccess::Timing;
        using Limit = WorldServerTestAccess::Limit;
        auto settings = Json::parse(R"({
    "medium": {"wiringUpdate":[3,1], "liquidUpdate":[2,0],
      "environmentUpdate":"bad timing", "liquidEngineBackgroundProcessingLimit":false,
      "worldStorageGenerationLevelLimit":"bad limit"}
  })");
        ASSERT_TRUE(settings) << settings.error().what();
        WorldServerTestAccess::set_configuration(*world, *settings);
        for (unsigned tick = 0; tick < 3; ++tick)
            ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto wiring = WorldServerTestAccess::schedule(*world, Timing::Wiring, 2);
        ASSERT_TRUE(wiring);
        EXPECT_EQ(*wiring, std::optional<unsigned>(3));
        auto liquidSkipped = WorldServerTestAccess::schedule(*world, Timing::Liquid, 1);
        ASSERT_TRUE(liquidSkipped);
        EXPECT_FALSE(*liquidSkipped);

        // Selecting fidelity and using valid fields must not validate unused ones.
        // Each invalid field fails on first actual use, and failures remain retryable.
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            auto environment =
                WorldServerTestAccess::schedule(*world, Timing::Environment, attempt);
            auto liquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
            auto generation = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
            ASSERT_FALSE(environment);
            ASSERT_FALSE(liquid);
            ASSERT_FALSE(generation);
            EXPECT_TRUE(environment.error().is<JsonException>());
            EXPECT_TRUE(liquid.error().is<JsonException>());
            EXPECT_TRUE(generation.error().is<JsonException>());
        }

        // A malformed selected configuration retains the old setter error timing:
        // selecting it succeeds; accessing its first field fails.
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", false}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto firstUse = WorldServerTestAccess::schedule(*world, Timing::Wiring, 0);
        ASSERT_FALSE(firstUse);
        EXPECT_TRUE(firstUse.error().is<JsonException>());

        WorldServerTestAccess::
            set_configuration(*world,
                              JsonObject{
                                  {"medium",
                                   JsonObject{{"environmentUpdate", JsonArray{4, 1}},
                                              {"liquidEngineBackgroundProcessingLimit", 19},
                                              {"worldStorageGenerationLevelLimit", Json()}}}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto repaired = WorldServerTestAccess::schedule(*world, Timing::Environment, 3);
        auto repairedLiquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
        auto repairedGeneration = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
        ASSERT_TRUE(repaired);
        ASSERT_TRUE(repairedLiquid);
        ASSERT_TRUE(repairedGeneration);
        EXPECT_EQ(*repaired, std::optional<unsigned>(4));
        EXPECT_EQ(*repairedLiquid, std::optional<std::uint64_t>(19));
        EXPECT_FALSE(*repairedGeneration);
    });

const GameTestRegistration FIDELITY_SCHEDULE_FIRST_ERROR_ORDER(
    "ServerTest", "FidelityScheduleFirstErrorOrder", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        world->set_spawning_enabled(false);
        unsigned triggered = 0;
        world->timer(0, [&](World&) -> std::expected<void, StarException> {
            ++triggered;
            return {};
        });

        JsonObject medium{{"liquidUpdate", "bad timing"},
                          {"liquidEngineBackgroundProcessingLimit", false}};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto missingWiring = world->update(0.025f);
        auto expectedWiring = Json(medium).get<Vec2U>("wiringUpdate");
        ASSERT_FALSE(missingWiring);
        ASSERT_FALSE(expectedWiring);
        EXPECT_EQ(missingWiring.error().what(), expectedWiring.error().what());
        EXPECT_EQ(world->current_step(), 1u);
        EXPECT_EQ(triggered, 1u);  // Earlier timer effects survive the scheduling failure.

        medium["wiringUpdate"] = JsonArray{1, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto malformedLiquid = world->update(0.025f);
        auto expectedLiquid = Json(medium).get<Vec2U>("liquidUpdate");
        ASSERT_FALSE(malformedLiquid);
        ASSERT_FALSE(expectedLiquid);
        EXPECT_EQ(malformedLiquid.error().what(), expectedLiquid.error().what());
        EXPECT_EQ(world->current_step(), 2u);
        EXPECT_EQ(triggered, 1u);

        medium["liquidUpdate"] = JsonArray{1, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto malformedLimit = world->update(0.025f);
        ASSERT_FALSE(malformedLimit);
        auto detail = malformedLimit.error().diagnostic_summary()->json;
        ASSERT_TRUE(detail);
        EXPECT_EQ(detail->path(), "liquidEngineBackgroundProcessingLimit");
        EXPECT_EQ(detail->expected, "unsigned int");
        EXPECT_EQ(detail->actual, "bool");
        EXPECT_EQ(world->current_step(), 3u);

        // On step 4 this liquid interval does not run: its invalid limit must not
        // mask the missing falling-block timing that is actually used next.
        medium["liquidUpdate"] = JsonArray{3, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto missingFalling = world->update(0.025f);
        auto expectedFalling = Json(medium).get<Vec2U>("fallingBlocksUpdate");
        ASSERT_FALSE(missingFalling);
        ASSERT_FALSE(expectedFalling);
        EXPECT_EQ(missingFalling.error().what(), expectedFalling.error().what());
        EXPECT_EQ(world->current_step(), 4u);
        EXPECT_EQ(triggered, 1u);
    });
