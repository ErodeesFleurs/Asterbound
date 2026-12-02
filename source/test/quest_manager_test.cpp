import std;
import star.algorithm;
import star.client_context;
import star.entity;
import star.file;
import star.format;
import star.game_test;
import star.json;
import star.list;
import star.player;
import star.player_factory;
import star.quest_descriptor;
import star.quest_manager;
import star.quests;
import star.random;
import star.root;
import star.string;
import star.test_universe;
import star.universe_client;
import star.uuid;
import star.versioning_database;
import star.warping;
import star.world;
import star.world_server;

using namespace Star;

namespace {

template <typename Result>
concept quest_test_result = requires(Result const& result) {
    { result.has_value() } -> std::same_as<bool>;
    { result.error() } -> std::same_as<StarException const&>;
};

bool check_result(quest_test_result auto const& result, std::string_view operation,
                  std::source_location at = std::source_location::current()) {
    return result.has_value() ||
           GameTest::check(false, std::format("{}: {}", operation, result.error().what()), at);
}

const GameTestRegistration world_tracking_order(
    "QuestManagerTest", "WorldTrackingMatchesOrderedLogOnTiedSortKeys", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_result(directory, "create private quest tracking directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { check_result(File::remove_all(*directory), "remove quest tracking directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        auto quest_assets = File::relative_to(overlay, "quests");
        if (!check_result(File::create_directory(overlay), "create quest tracking asset overlay") ||
            !check_result(File::create_directory(quest_assets), "create quest asset directory") ||
            !check_result(File::write_file(String(R"({"id":"world-tracking", "showInLog":true})"),
                                           File::relative_to(quest_assets,
                                                             "world-tracking.questtemplate")),
                          "write visible quest tracking template") ||
            !check_result(File::write_file(String(R"([
        {"op":"replace", "path":"/initialquests/human", "value":[
          {"questId":"world-tracking-0", "templateId":"world-tracking", "parameters":{}, "seed":73}
        ]}
      ])"),
                                           File::relative_to(quest_assets, "quests.config.patch")),
                          "write explicit-seed initial quest config"))
            return;
        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.logDirectory = {};
        settings.logFile = {};
        settings.runtimeConfigFile = {};
        settings.includeUGC = false;
        settings.mixRandomEntropy = false;
        auto isolated_root = Root::create(std::move(settings));
        if (!check_result(isolated_root,
                          "open isolated quest assets without random entropy mixing"))
            return;
        auto& root = **isolated_root;

        // Keep the live universe's background random draws separate from the Root
        // used for the synchronous manager updates below.
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        if (!check_result(universe, "create live universe for client world tracking"))
            return;
        auto close_universe =
            make_scope_exit([&] { check_result((*universe)->close(), "close live universe"); });
        auto const& client = (*universe)->client();
        auto uuid = client->main_player()->uuid();
        if (!check_result(uuid, "look up live client's ship owner"))
            return;
        WorldId const here = ClientShipWorldId(*uuid);
        WorldId const away = InstanceWorldId("world-tracking-away");
        if (!check_result((*universe)->warpPlayer(here), "enter the live client's ship"))
            return;
        auto context = client->client_context();
        if (!GameTest::check(context && context->player_world_id() == here,
                             "client context publishes the ship world"))
            return;
        auto const here_text = print_world_id(here);
        auto const away_text = print_world_id(away);
        if (!check_result(here_text, "serialize the monitored ship world") ||
            !check_result(away_text, "serialize the nonmatching world"))
            return;

        auto factory = root.player_factory();
        if (!check_result(factory, "load isolated player factory"))
            return;
        auto player = (*factory)->create();
        if (!check_result(player, "create player for tracking") ||
            !check_result((*player)->set_species("human"),
                          "set the tracked player's initial quest species") ||
            !check_result((*player)->finalize_creation(), "finalize the tracked player"))
            return;
        (*player)->set_client_context(context);
        (*player)->set_universe_client(std::ref(*client));
        auto manager = (*player)->quest_manager();

        auto versions = root.versioning_database();
        if (!check_result(versions, "load isolated quest versioning database"))
            return;
        JsonObject quests;
        String const manual = "world-tracking-0";
        for (int i = 0; i != 36; ++i) {
            auto const id = Star::format("world-tracking-{}", i);
            QuestArcDescriptor const arc{{QuestDescriptor{id, "world-tracking", {}, 71}}, {}};
            auto stored_arc = arc.disk_store(root);
            if (!check_result(stored_arc, "serialize the tracking quest arc"))
                return;
            // The visible log includes nonmatching entries with the same keys, and
            // the newer manual quest should not win world tracking from another world.
            auto record =
                (*versions)->make_current_versioned_json("Quest",
                                                         JsonObject{{"state", "Active"},
                                                                    {"arc", std::move(*stored_arc)},
                                                                    {"arcPos", 0},
                                                                    {"parameters", JsonObject{}},
                                                                    {"money", 0},
                                                                    {"rewards", JsonArray{}},
                                                                    {"worldId", i % 3 == 0
                                                                                    ? *away_text
                                                                                    : *here_text},
                                                                    {"lastUpdatedOn", i == 0 ? 90
                                                                                      : i == 1
                                                                                          ? 41
                                                                                          : 42}});
            if (!check_result(record, "make the current-version tracking quest record"))
                return;
            quests.set(id, record->to_json());
        }
        if (!check_result(manager->disk_load(
                              JsonObject{{"quests", std::move(quests)}, {"currentQuest", manual}}),
                          "load ordered quest records and the manually selected ID"))
            return;
        auto file = File::ephemeral_file(root.random());
        if (!check_result(file, "open private world backing file"))
            return;
        auto world = WorldServer::create(root, {128, 128}, *file);
        if (!check_result(world, "create a world for isolated quest updates"))
            return;
        auto close_world = make_scope_exit(
            [&] { check_result((*world)->close(), "close the isolated quest world"); });
        if (!check_result(manager->init(**player, **world),
                          "attach quests to the player and world"))
            return;
        auto uninit = make_scope_exit(
            [&] { check_result(manager->uninit(), "detach quests from the player and world"); });

        auto const ids = manager->quest_ids();
        if (!GameTest::check(ids.size() == 36, "load every quest ID into the manager"))
            return;
        StringMap<bool> legacy_server_quests;
        for (auto const& id : ids)
            legacy_server_quests.insert(id, true);
        GameTest::check(manager->server_quest_ids() == legacy_server_quests.keys(),
                        "server quest IDs retain the exact legacy filtered-map order");

        auto log = manager->list_active_quests();
        if (!GameTest::check(log.size() == 36, "all 36 active quests appear in the ordered log"))
            return;
        auto ordered = std::views::reverse(log);
        auto last_match = std::ranges::find_if(ordered, [&](auto const& quest) {
            return quest->world_id() == here;
        });
        if (!GameTest::check(last_match != ordered.end(),
                             "an ordered log quest matches the monitored world"))
            return;
        auto const& expected = *last_match;
        auto const retained_manual = manager->current_quest();
        if (!GameTest::check(retained_manual && retained_manual->quest_id() == manual,
                             "the loaded manual quest is current before automatic tracking"))
            return;

        // Even with an explicit seed, parsing initial config draws the default
        // seed on every tick before checking whether the quest is already active.
        constexpr std::uint64_t random_seed = 0x706c61796572;
        root.random().seed(random_seed);
        RandomSource control(random_seed);
        if (!check_result(manager->update(0), "update world tracking with tied sort keys"))
            return;
        std::ignore = control.next_u64();
        GameTest::check(root.random().next_u64() == control.next_u64(),
                        "the initial config consumes one default seed draw");
        GameTest::check(manager->current_quest() == expected,
                        "automatic tracking picks the last matching quest in the log");
        GameTest::check(manager->tracked_quest_id() == std::optional{manual},
                        "automatic tracking leaves the manual ID intact");
        GameTest::check(manager->tracked_quest() == retained_manual,
                        "automatic tracking preserves the manual quest");
        GameTest::check(manager->is_current(expected->quest_id()),
                        "the world quest reports itself current");

        std::shared_ptr<Quest> unique_match;
        for (auto const& quest : log) {
            if (quest->world_id() != here)
                continue;
            if (quest != expected && !unique_match)
                unique_match = quest;
            else
                quest->set_world_id(away);
        }
        if (!GameTest::check(bool(unique_match),
                             "the world still has one different matching quest") ||
            !check_result(manager->update(0),
                          "update after the current quest leaves the monitored world"))
            return;
        std::ignore = control.next_u64();
        GameTest::check(root.random().next_u64() == control.next_u64(),
                        "already owned initial config still draws on the next tick");
        GameTest::check(manager->current_quest() == retained_manual,
                        "leaving the world quest restores the manual quest this tick");
        if (!check_result(manager->update(0),
                          "update with exactly one quest on the monitored world"))
            return;
        GameTest::check(manager->current_quest() == unique_match,
                        "the next tick tracks the unique matching quest");
    });

}  // namespace
