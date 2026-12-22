import std;
import star.json;
import star.ordered_map;
import star.list;
import star.hash;
import star.string_view;
import star.logging;
import star.format;
import star.asset_source;
import star.assets;
import star.root_base;
import star.root;
import star.content_runtime;
import star.algorithm;
import star.file;
import star.game_test;
import star.random;
import star.string;
import star.statistics;
import star.statistics_service;
import star.statistics_database;
import star.map;
import star.set;
import star.versioning_database;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

class DeliveryTestStatisticsService final : public StatisticsService {
public:
    std::expected<bool, StarException> status() const override {
        if (failure)
            return std::unexpected(*failure);
        return ready;
    }

    bool supports_events() const override {
        return supportsEvents;
    }

    std::expected<void, StarException> refresh() override {
        return {};
    }

    std::expected<bool, StarException> set_stat(String const& name, String const& type,
                                                Json const& value) override {
        EXPECT_TRUE(ready && !failure);
        statAttempts.emplace_back(name, type, value);
        if (std::exchange(failNextStat, false))
            return std::unexpected(StarException("test stat submission failed"));
        return name != "unsupported";
    }

    Json get_stat(String const&, String const&, Json) const override {
        ADD_FAILURE() << "Platform stats must not replace local values";
        return Json(999);
    }

    bool report_event(String const& name, Json const& fields) override {
        EXPECT_TRUE(ready && !failure && supportsEvents);
        eventAttempts.emplace_back(name, fields);
        return name == "accepted";
    }

    std::expected<UnlockResult, StarException> unlock_achievement(String const& name) override {
        EXPECT_TRUE(ready && !failure);
        unlockAttempts.push_back(name);
        if (rejectUnlockPermanently == name)
            return UnlockResult::Rejected;
        if (std::exchange(rejectNextUnlock, false))
            return UnlockResult::Retry;
        if (name == failUnlock) {
            failUnlock = {};
            return std::unexpected(StarException("test achievement submission failed"));
        }
        return UnlockResult::Accepted;
    }

    StringSet achievements_unlocked() const override {
        EXPECT_TRUE(ready && !failure);
        return remoteAchievements;
    }

    std::expected<void, StarException> flush() override {
        EXPECT_TRUE(ready && !failure);
        ++flushCalls;
        if (std::exchange(failNextFlush, false))
            return std::unexpected(StarException("test flush failed"));
        return {};
    }

    bool reset() override {
        EXPECT_TRUE(ready && !failure);
        ++resetCalls;
        return acceptReset;
    }

    bool ready = false;
    bool supportsEvents = true;
    bool acceptReset = false;
    bool failNextStat = false;
    bool rejectNextUnlock = false;
    bool failNextFlush = false;
    unsigned flushCalls = 0;
    unsigned resetCalls = 0;
    String failUnlock;
    std::optional<String> rejectUnlockPermanently;
    StringSet remoteAchievements;
    std::optional<StarException> failure;
    std::vector<std::tuple<String, String, Json>> statAttempts;
    std::vector<std::pair<String, Json>> eventAttempts;
    StringList unlockAttempts;
};

std::expected<std::unique_ptr<Root>, StarException>
make_statistics_test_root(GameTest& fixture, String const& directory,
                          std::initializer_list<std::pair<String, String>> extra = {}) {
    auto settings = isolation_settings(fixture.root_settings(), directory, "statistics-delivery");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto overlay = File::relative_to(directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    if (auto made = File::create_directory(File::relative_to(overlay, "versioning")); !made)
        return std::unexpected(std::move(made.error()));
    if (auto written =
            write_isolation_modules(overlay,
                                    {
                                        {"preload.config", "[]"},
                                        {"versioning.config", R"({"Statistics":1})"},
                                        {"versioning/subVersioning.config", "{}"},
                                        {"counter.event",
                                         R"({"eventName":"counter","scripts":["/counter.lua"]})"},
                                        {"counter.lua", R"LUA(
          function event(_, fields)
            local name = fields.stat or "count"
            statistics.setStat(name, "int", statistics.stat(name, 0) + fields.amount)
            if fields.fail then error("test event failed after writing a stat") end
          end
        )LUA"},
                                    });
        !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = write_isolation_modules(overlay, extra); !written)
        return std::unexpected(std::move(written.error()));
    return Root::create(std::move(*settings));
}

template <typename Result>
concept statistics_test_result =
    std::same_as<Result, std::expected<typename Result::value_type, StarException>>;

bool check_statistics_result(statistics_test_result auto const& result, std::string_view operation,
                             std::source_location at = std::source_location::current()) {
    return result ||
           GameTest::check(false, Star::format("{}: {}", operation, result.error().what()), at);
}

const GameTestRegistration STATISTICS_ACHIEVEMENT_INDEX(
    "StatisticsDatabaseTest", "AtomicIndexFirstDefinitionAndOptionalTriggers",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_statistics_result(directory, "create statistics index directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_statistics_result(File::remove_all(*directory),
                                    "remove statistics index directory");
        });
        auto root = make_statistics_test_root(
            fixture, *directory,
            {
                {"alpha.achievement",
                 R"({"name":"shared","triggers":["alpha","both"],"scripts":[]})"},
                {"beta.achievement",
                 R"({"name":"shared","triggers":["beta","both"],"scripts":[]})"},
                {"invalid.achievement",
                 R"({"name":"invalid","triggers":["leaked",3],"scripts":[]})"},
                {"missing.achievement", R"({"name":"missing","scripts":["/optional.lua"]})"},
                {"null.achievement",
                 R"({"name":"null","triggers":null,"scripts":["/optional.lua"]})"},
                {"alpha.event",
                 R"({"eventName":"shared","owner":"alpha","scripts":["/probe.lua"]})"},
                {"beta.event", R"({"eventName":"shared","owner":"beta","scripts":["/probe.lua"]})"},
                {"probe.lua", R"LUA(
      function event()
        assert(statistics.checkAchievement("missing"))
        assert(statistics.checkAchievement("null"))
        statistics.setStat("event-owner", "string", config.getParameter("owner"))
      end
    )LUA"},
                {"optional.lua", R"LUA(
      function check(name)
        assert(config.getParameter("name") == name)
        local triggers = config.getParameter("triggers", "absent")
        return (name == "missing" and triggers == "absent") or (name == "null" and triggers == nil)
      end
    )LUA"},
            });
        if (!check_statistics_result(root, "create statistics index root"))
            return;
        auto assets = (*root)->assets();
        if (!check_statistics_result(assets, "load statistics index assets"))
            return;
        auto winnerFor = [&](String const& extension) -> std::expected<String, StarException> {
            auto paths = (*assets)->scan_extension(extension);
            if (!paths)
                return std::unexpected(std::move(paths.error()));
            String alpha = "/alpha." + extension;
            String beta = "/beta." + extension;
            // Scan order, not lexical filename order, determines which definition wins.
            auto first = std::find_if(paths->get().begin(), paths->get().end(),
                                      [&](CaseInsensitiveString const& path) {
                                          return path.string() == alpha || path.string() == beta;
                                      });
            if (first == paths->get().end())
                return std::unexpected(
                    StarException("Duplicate fixture did not supply a definition"));
            return first->string() == alpha ? String("alpha") : String("beta");
        };
        auto winner = winnerFor("achievement");
        auto eventWinner = winnerFor("event");
        if (!check_statistics_result(winner, "find first achievement definition") ||
            !check_statistics_result(eventWinner, "find first event definition"))
            return;
        String loser = *winner == "alpha" ? String("beta") : String("alpha");

        auto loaded = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(loaded, "register statistics index"))
            return;
        auto const& database = **loaded;
        fixture
            .check(database.achievement_count() == 3u,
                   "register the duplicate winner and the two optional-trigger achievements only");
        auto invalid = database.achievement("invalid");
        if (!check_statistics_result(invalid, "look up rejected achievement"))
            return;
        fixture.check(!*invalid, "invalid trigger element rejects the entire achievement");
        auto unknownEvent = database.event("unknown");
        if (!check_statistics_result(unknownEvent, "look up unknown event"))
            return;
        fixture.check(!*unknownEvent, "unknown event is an empty successful lookup");
        fixture.check(database.achievements_for_stat("leaked").empty(),
                      "rejected triggers did not partially enter the index");
        auto shared = database.achievement("shared");
        if (!check_statistics_result(shared, "look up duplicate achievement") ||
            !fixture.check(bool(*shared), "duplicate achievement remains registered"))
            return;
        fixture.check((*shared)->config.get("triggers") == Json(JsonArray{*winner, "both"}),
                      "duplicate achievement keeps the first definition's JSON");
        auto names = database.achievements_for_stat(*winner);
        fixture.check(names.size() == 1u && names.front() == "shared",
                      "winner trigger indexes the shared achievement exactly once");
        fixture.check(names.data() == database.achievements_for_stat(*winner).data(),
                      "immutable trigger lookups share their backing view");
        fixture.check(database.achievements_for_stat(loser).empty(),
                      "loser trigger did not enter the index");
        fixture.check(database.achievements_for_stat("both").size() == 1u,
                      "shared trigger is not indexed twice");
        for (auto const& name : StringList{"missing", "null"}) {
            auto achievement = database.achievement(name);
            if (!check_statistics_result(achievement, "look up optional-trigger achievement") ||
                !fixture.check(bool(*achievement), name.utf8()))
                return;
            fixture.check((*achievement)->config.contains("triggers") == (name == "null"),
                          "missing trigger key remains absent and explicit null remains present");
            if (name == "null")
                fixture.check((*achievement)->config.get("triggers") == Json(),
                              "explicit trigger null is not normalized");
        }

        auto statistics = Statistics::create(**root, *directory);
        if (!check_statistics_result(statistics, "create Lua statistics consumer"))
            return;
        (*statistics)->record_event("shared", JsonObject{});
        auto updated = (*statistics)->update();
        if (!check_statistics_result(updated, "run duplicate event and optional achievements"))
            return;
        fixture
            .check((*statistics)->stat("event-owner") == Json(*eventWinner),
                   "Lua saw the first event's config and distinguished missing triggers from null");
    });

const GameTestRegistration STATISTICS_CATALOG_SNAPSHOT(
    "StatisticsDatabaseTest", "HotAndColdDefinitionsSurviveBothReloads", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_statistics_result(directory, "create statistics snapshot directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_statistics_result(File::remove_all(*directory),
                                    "remove statistics snapshot directory");
        });
        auto root = make_statistics_test_root(fixture, *directory);
        if (!check_statistics_result(root, "create statistics snapshot root"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        auto trigger = [](String const& name, int revision) {
            return String(Star::format("snapshot-{}-{}", revision, name));
        };
        auto script = [](int revision) {
            return revision == 1 ? String("snapshot-old.lua") : String("snapshot-new.lua");
        };
        auto config = [&](String const& name, bool achievement, int revision) -> Json {
            JsonObject value{
                {achievement ? String("name") : String("eventName"), name},
                {"scripts", JsonArray{"/" + script(revision)}},
                {"payload", JsonObject{{"revision", revision}}},
            };
            if (achievement)
                value.set("triggers", JsonArray{trigger(name, revision)});
            return Json(std::move(value));
        };
        auto writeGeneration = [&](int revision) -> std::expected<void, StarException> {
            for (String const& name : StringList{"warm", "cold-hot", "cold-full"}) {
                for (bool achievement : {false, true}) {
                    auto text = config(name, achievement, revision).repr();
                    if (!text)
                        return std::unexpected(std::move(text.error()));
                    auto path = File::relative_to(overlay, achievement ? name + ".achievement"
                                                                       : name + ".event");
                    if (auto saved = File::write_file(*text, path); !saved)
                        return saved;
                }
            }
            String body(Star::format("local script_revision = {}\n", revision));
            body += R"LUA(
      local function revision()
        local configured = config.getParameter("payload.revision")
        assert(configured == script_revision)
        return configured
      end
      function event(name, triggers)
        assert(config.getParameter("eventName") == name)
        statistics.setStat("event-revision", "int", revision())
        for _, stat in ipairs(triggers) do statistics.setStat(stat, "int", 1) end
      end
      function check(name)
        assert(config.getParameter("name") == name)
        statistics.setStat("achievement-revision", "int", revision())
        statistics.setStat("achievement-trigger", "string", config.getParameter("triggers")[1])
        statistics.setStat("achievement-checks", "int", statistics.stat("achievement-checks", 0) + 1)
        return false
      end
    )LUA";
            return File::write_file(body, File::relative_to(overlay, script(revision)));
        };
        auto expectEntry = [&](StatisticsDatabase const& database, String const& name,
                               int revision) {
            auto event = database.event(name);
            auto achievement = database.achievement(name);
            if (!check_statistics_result(event, "look up snapshot event") ||
                !check_statistics_result(achievement, "look up snapshot achievement"))
                return;
            if (!*event || !*achievement) {
                fixture.check(false,
                              Star::format("missing event or achievement '{}' at revision {}", name,
                                           revision));
                return;
            }
            StringList scripts{"/" + script(revision)};
            if ((*event)->scripts != scripts || (*event)->config != config(name, false, revision))
                fixture.check(false,
                              Star::format("event '{}' has mixed scripts or JSON at revision {}",
                                           name, revision));
            if ((*achievement)->scripts != scripts ||
                (*achievement)->config != config(name, true, revision))
                fixture
                    .check(false,
                           Star::format("achievement '{}' has mixed scripts or JSON at revision {}",
                                        name, revision));
            auto names = database.achievements_for_stat(trigger(name, revision));
            if (names.size() != 1u || names.front() != name ||
                !database.achievements_for_stat(trigger(name, 3 - revision)).empty())
                fixture.check(false,
                              Star::format("trigger index for '{}' does not match revision {}",
                                           name, revision));
        };

        if (!check_statistics_result(writeGeneration(1), "write original statistics generation"))
            return;
        auto original = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(original, "register original statistics generation"))
            return;
        expectEntry(**original, "warm", 1);
        auto statistics = Statistics::create(**root, *directory);
        if (!check_statistics_result(statistics, "create Lua snapshot consumer"))
            return;
        auto expectLua = [&](int revision, int checks) {
            // Submit both generations' triggers: only the currently indexed one may run.
            (*statistics)->record_event("warm", JsonArray{trigger("warm", 1), trigger("warm", 2)});
            auto updated = (*statistics)->update();
            if (!check_statistics_result(updated, "run Lua snapshot event and achievement"))
                return;
            fixture.check((*statistics)->stat("event-revision") == Json(revision),
                          "event Lua saw the current catalog revision");
            fixture.check((*statistics)->stat("achievement-revision") == Json(revision),
                          "achievement Lua saw the current catalog revision");
            fixture.check((*statistics)->stat("achievement-trigger") ==
                              Json(trigger("warm", revision)),
                          "achievement Lua saw the trigger used by the index");
            fixture.check((*statistics)->stat("achievement-checks") == Json(checks),
                          "only one achievement check ran per event");
        };
        expectLua(1, 1);

        if (!check_statistics_result(writeGeneration(2),
                                     "write replacement statistics generation") ||
            !check_statistics_result((*root)->hot_reload(), "hot reload statistics assets"))
            return;
        auto hotCatalog = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(hotCatalog, "retrieve catalog after hot reload"))
            return;
        fixture.check(*hotCatalog != *original, "hot reload replaces the active catalog");
        auto assets = (*root)->assets();
        if (!check_statistics_result(assets, "retrieve assets after hot reload"))
            return;
        fixture.check((*assets)->json("/cold-hot.event") == config("cold-hot", false, 2),
                      "live event asset has replacement JSON");
        fixture.check((*assets)->json("/cold-hot.achievement") == config("cold-hot", true, 2),
                      "live achievement asset has replacement JSON");
        expectEntry(**original, "warm", 1);
        expectEntry(**original, "cold-hot", 1);
        expectEntry(**hotCatalog, "cold-hot", 2);
        expectLua(2, 2);

        if (!check_statistics_result((*root)->reload(), "fully reload statistics resources"))
            return;
        auto replacement = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(replacement, "register replacement statistics generation"))
            return;
        fixture.check(*replacement != *original, "full reload publishes a different catalog");
        for (String const& name : StringList{"warm", "cold-hot", "cold-full"}) {
            expectEntry(**original, name, 1);
            expectEntry(**replacement, name, 2);
        }
        expectLua(2, 3);
    });

const GameTestRegistration STATISTICS_CATALOG_LAZY_ERRORS(
    "StatisticsDatabaseTest", "LazyScriptErrorsKeepRegistrationProviderAfterReload",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_statistics_result(directory, "create statistics provider directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_statistics_result(File::remove_all(*directory),
                                    "remove statistics provider directory");
        });
        auto root = make_statistics_test_root(fixture, *directory);
        if (!check_statistics_result(root, "create statistics provider root"))
            return;
        auto oldMods = File::relative_to(*directory, "old-mods");
        auto newMods = File::relative_to(*directory, "new-mods");
        auto oldSource = File::relative_to(oldMods, "provider");
        auto newSource = File::relative_to(newMods, "provider");
        for (auto const& path : {oldMods, newMods, oldSource, newSource})
            if (!check_statistics_result(File::create_directory(path), "create source directory"))
                return;
        if (!check_statistics_result(
                write_isolation_modules(
                    oldSource,
                    {
                        {"_metadata", R"({"name":"CatalogOriginalProvider"})"},
                        {"repair.event", R"({"eventName":"repair","scripts":false})"},
                        {"repair.achievement",
                         R"({"name":"repair","triggers":["original-trigger"],"scripts":[42]})"},
                    }),
                "write original definitions with invalid scripts"))
            return;
        if (!check_statistics_result(
                write_isolation_modules(
                    newSource,
                    {
                        {"_metadata", R"({"name":"CatalogReplacementProvider"})"},
                        {"repair.event", R"({"eventName":"repair","scripts":["/counter.lua"]})"},
                        {"repair.achievement",
                         R"({"name":"repair","triggers":["replacement-trigger"],"scripts":[]})"},
                    }),
                "write repaired definitions in replacement provider"))
            return;

        if (!check_statistics_result((*root)->load_mods({oldMods}), "load original provider"))
            return;
        auto original = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(original, "register catalog lazily despite invalid scripts"))
            return;
        fixture.check((*original)->achievement_count() == 1u,
                      "bad scripts do not prevent achievement registration");
        auto oldNames = (*original)->achievements_for_stat("original-trigger");
        if (!fixture
                 .check(oldNames.size() == 1u && oldNames.front() == "repair",
                        "valid achievement triggers are indexed before decoding invalid scripts"))
            return;
        auto expectOriginalError = [&](std::expected<
                                           std::shared_ptr<StatisticsScriptDefinition const>,
                                           StarException> const& result,
                                       std::string_view path) {
            if (result) {
                fixture.check(false, Star::format("'{}' should fail lazy script decoding", path));
                return;
            }
            auto summary = result.error().diagnostic_summary();
            if (summary->asset != path || !summary->assetProvider.contains(oldSource.utf8()) ||
                !summary->assetProvider.contains("CatalogOriginalProvider") ||
                summary->assetProvider.contains("CatalogReplacementProvider"))
                fixture.check(false,
                              Star::format("'{}' should report the original asset and provider: {}",
                                           path, result.error().what()));
        };
        auto firstError = (*original)->event("repair");
        expectOriginalError(firstError, "/repair.event");

        if (!check_statistics_result((*root)->load_mods({newMods}),
                                     "replace the asset provider through full reload"))
            return;
        auto replacement = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(replacement, "register replacement provider catalog"))
            return;
        fixture.check(*original != *replacement, "provider reload publishes a different catalog");
        auto event = (*replacement)->event("repair");
        auto achievement = (*replacement)->achievement("repair");
        if (!check_statistics_result(event, "look up repaired event") ||
            !check_statistics_result(achievement, "look up repaired achievement") ||
            !fixture.check(*event && *achievement,
                           "both repaired definitions resolve in the replacement catalog"))
            return;
        fixture.check((*event)->scripts == StringList{"/counter.lua"},
                      "repaired event decodes new scripts");
        fixture.check((*achievement)->config.get("triggers") ==
                          Json(JsonArray{"replacement-trigger"}),
                      "repaired achievement resolves new JSON");
        fixture.check((*replacement)->achievements_for_stat("original-trigger").empty(),
                      "new catalog drops the original trigger");
        auto newNames = (*replacement)->achievements_for_stat("replacement-trigger");
        fixture.check(newNames.size() == 1u && newNames.front() == "repair",
                      "new catalog indexes only the repaired achievement");
        fixture.check(oldNames.front() == "repair",
                      "retained index view still points into its original catalog");
        fixture.check((*original)->achievements_for_stat("replacement-trigger").empty(),
                      "replacement trigger cannot leak to the old index");

        auto repeatedError = (*original)->event("repair");
        expectOriginalError(repeatedError, "/repair.event");
        if (!firstError && !repeatedError)
            fixture.check(repeatedError.error().what() == firstError.error().what(),
                          "repeat event lookup keeps the original error");
        // This definition was never looked up before the provider changed.
        expectOriginalError((*original)->achievement("repair"), "/repair.achievement");
    });

std::expected<std::unique_ptr<Root>, StarException>
make_statistics_wave_root(GameTest& fixture, String const& directory) {
    return make_statistics_test_root(
        fixture, directory,
        {
            {"first.achievement",
             R"({"name":"first","triggers":["start_wave"],"scripts":["/wave.lua"]})"},
            {"second.achievement",
             R"({"name":"second","triggers":["next_wave"],"scripts":["/wave.lua"]})"},
            {"wave.lua", R"LUA(
      local function increment(name)
        local n = statistics.stat(name, 0) + 1
        statistics.setStat(name, "int", n)
        return n
      end

      function check(name)
        if name == "first" then
          -- A missing native cycle guard would reach this branch a second time.
          if increment("first_checks") ~= 1 then return true end
          increment("next_wave")
          return statistics.checkAchievement("second")
        end

        increment("second_checks")
        if not statistics.achievementUnlocked("first") then
          if statistics.checkAchievement("first") ~= false then return false end
          increment("cycle_returned_false")
        end
        return true
      end
    )LUA"},
        });
}

const GameTestRegistration STATISTICS_PLATFORM_DELIVERY(
    "StatisticsTest", "LateServiceAndNativeFailuresDoNotReplayLocalOrAcceptedWork",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->remoteAchievements = {"remote"};
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;

        Json offlineFields = JsonObject{{"amount", 2}};
        statistics.record_event("counter", offlineFields);
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(2));
        EXPECT_EQ(statistics.stat_type("count"), std::optional<String>("int"));
        EXPECT_FALSE(statistics.achievement_unlocked("remote"));
        EXPECT_FALSE(statistics.reset());
        EXPECT_EQ(service->resetCalls, 0u);
        EXPECT_TRUE(service->statAttempts.empty());
        EXPECT_TRUE(service->eventAttempts.empty());
        EXPECT_EQ(service->flushCalls, 0u);

        service->ready = true;
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(2));
        EXPECT_TRUE(statistics.achievement_unlocked("remote"));
        ASSERT_EQ(service->statAttempts.size(), 1u);
        EXPECT_EQ(service->statAttempts.back(),
                  (std::tuple{String("count"), String("int"), Json(2)}));
        ASSERT_EQ(service->eventAttempts.size(), 1u);
        EXPECT_EQ(service->eventAttempts.back(), (std::pair{String("counter"), offlineFields}));

        service->failNextStat = true;
        Json acceptedFields = JsonObject{{"tag", 42}};
        statistics.record_event("accepted", acceptedFields);
        statistics.record_event("counter", JsonObject{{"amount", 3}});
        ASSERT_FALSE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(5));

        auto flushes = service->flushCalls;
        service->failNextFlush = true;
        ASSERT_FALSE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(5));
        EXPECT_EQ(service->flushCalls, flushes + 1);
        ASSERT_EQ(service->statAttempts.size(), 3u);
        EXPECT_EQ(service->statAttempts[1], (std::tuple{String("count"), String("int"), Json(5)}));
        EXPECT_EQ(service->statAttempts[2], service->statAttempts[1]);
        ASSERT_EQ(service->eventAttempts.size(), 3u);
        EXPECT_EQ(std::ranges::count(service->eventAttempts,
                                     std::pair{String("accepted"), acceptedFields}),
                  1);

        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(5));
        EXPECT_EQ(service->statAttempts.size(), 3u);
        EXPECT_EQ(service->eventAttempts.size(), 3u);
        EXPECT_EQ(service->flushCalls, flushes + 2);

        flushes = service->flushCalls;
        statistics.record_event("counter", JsonObject{{"amount", 7}, {"stat", "unsupported"}});
        ASSERT_TRUE(statistics.update());
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("unsupported"), Json(7));
        EXPECT_EQ(service->statAttempts.size(), 4u);
        EXPECT_EQ(service->eventAttempts.size(), 4u);
        EXPECT_EQ(service->flushCalls, flushes);

        service->failure.emplace("test platform service detached");
        statistics.record_event("counter", JsonObject{{"amount", 1}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(6));
        EXPECT_EQ(service->eventAttempts.size(), 4u);
        EXPECT_EQ(service->statAttempts.size(), 4u);
        EXPECT_EQ(service->flushCalls, flushes);
    });

const GameTestRegistration STATISTICS_LOCAL_EVENTS_WITHOUT_PLATFORM_SUPPORT(
    "StatisticsTest", "UnsupportedPlatformEventsStillRunLocalScriptsAndSubmitProgress",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->supportsEvents = false;
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;

        statistics.record_event("counter", JsonObject{{"amount", 1}, {"stat", "start_wave"}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("start_wave"), Json(1));
        EXPECT_TRUE(statistics.achievement_unlocked("first"));
        EXPECT_TRUE(service->statAttempts.empty());
        EXPECT_TRUE(service->unlockAttempts.empty());

        service->ready = true;
        statistics.record_event("counter", JsonObject{{"amount", 3}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(3));
        EXPECT_TRUE(statistics.achievement_unlocked("second"));
        EXPECT_TRUE(service->eventAttempts.empty());
        EXPECT_NE(std::ranges::find(service->statAttempts,
                                    std::tuple{String("count"), String("int"), Json(3)}),
                  service->statAttempts.end());
        EXPECT_NE(std::ranges::find(service->statAttempts,
                                    std::tuple{String("start_wave"), String("int"), Json(1)}),
                  service->statAttempts.end());
        EXPECT_EQ(std::ranges::count(service->unlockAttempts, String("first")), 1);
        EXPECT_EQ(std::ranges::count(service->unlockAttempts, String("second")), 1);
        EXPECT_EQ(service->flushCalls, 1u);
    });

const GameTestRegistration STATISTICS_IDLE_PLATFORM_STATUS(
    "StatisticsTest", "OnlyActiveNotReadyInvalidatesTheMergeAndIdleErrorsDetach",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->ready = true;
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;
        statistics.record_event("counter", JsonObject{{"amount", 1}});
        ASSERT_TRUE(statistics.update());
        ASSERT_EQ(service->statAttempts.size(), 1u);

        service->ready = false;
        ASSERT_TRUE(statistics.update());
        service->remoteAchievements = {"reconnected"};
        service->ready = true;
        ASSERT_TRUE(statistics.update());
        EXPECT_FALSE(statistics.achievement_unlocked("reconnected"));
        EXPECT_EQ(service->statAttempts.size(), 1u);

        statistics.record_event("counter", JsonObject{{"amount", 1}});
        ASSERT_TRUE(statistics.update());
        EXPECT_FALSE(statistics.achievement_unlocked("reconnected"));
        EXPECT_EQ(service->statAttempts.size(), 2u);

        service->ready = false;
        statistics.record_event("counter", JsonObject{{"amount", 2}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(4));
        EXPECT_EQ(service->eventAttempts.size(), 2u);
        EXPECT_EQ(service->statAttempts.size(), 2u);

        service->ready = true;
        ASSERT_TRUE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("reconnected"));
        EXPECT_EQ(service->eventAttempts.size(), 3u);
        ASSERT_EQ(service->statAttempts.size(), 3u);
        EXPECT_EQ(service->statAttempts.back(),
                  (std::tuple{String("count"), String("int"), Json(4)}));

        service->failure.emplace("test idle platform service detached");
        ASSERT_TRUE(statistics.update());
        service->failure.reset();
        statistics.record_event("counter", JsonObject{{"amount", 4}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(8));
        EXPECT_EQ(service->eventAttempts.size(), 3u);
        EXPECT_EQ(service->statAttempts.size(), 3u);
    });

const GameTestRegistration STATISTICS_ACHIEVEMENT_WAVES(
    "StatisticsTest", "NestedChecksBreakCyclesAndPreserveTheNextWave", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->ready = true;
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;
        ASSERT_TRUE(statistics.update());

        service->rejectNextUnlock = true;
        statistics.record_event("counter", JsonObject{{"amount", 1}, {"stat", "start_wave"}});
        ASSERT_TRUE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("first"));
        EXPECT_FALSE(statistics.achievement_unlocked("second"));
        EXPECT_EQ(statistics.stat("first_checks"), Json(1));
        EXPECT_EQ(statistics.stat("second_checks"), Json(1));
        EXPECT_EQ(statistics.stat("cycle_returned_false"), Json(1));
        EXPECT_EQ(service->unlockAttempts, (StringList{"first"}));

        service->failUnlock = "second";
        ASSERT_FALSE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("second"));
        EXPECT_EQ(statistics.stat("first_checks"), Json(1));
        EXPECT_EQ(statistics.stat("second_checks"), Json(2));
        ASSERT_TRUE(statistics.update());
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("second_checks"), Json(2));
        EXPECT_EQ(std::ranges::count(service->unlockAttempts, String("first")), 2);
        EXPECT_EQ(std::ranges::count(service->unlockAttempts, String("second")), 2);
    });

const GameTestRegistration STATISTICS_PERMANENT_UNLOCK_REJECTION(
    "StatisticsTest", "PermanentlyRejectedUnlockStaysLocalWithoutBlockingLaterUnlocks",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        String malformed(std::string_view("first\0mod", 9));
        VersionedJson saved{"Statistics",
                            1,
                            JsonObject{{"stats", JsonObject{}},
                                       {"achievements", JsonArray{malformed}}},
                            {}};
        ASSERT_TRUE(VersionedJson::write_file(saved, File::relative_to(*directory, "statistics")));

        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->ready = true;
        service->rejectUnlockPermanently = malformed;
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;
        ASSERT_TRUE(statistics.achievement_unlocked(malformed));
        ASSERT_TRUE(statistics.update());
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(service->unlockAttempts, (StringList{malformed}));
        EXPECT_EQ(service->flushCalls, 0u);
        EXPECT_FALSE(statistics.achievement_unlocked("first"));

        statistics.record_event("counter", JsonObject{{"amount", 1}, {"stat", "start_wave"}});
        ASSERT_TRUE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("first"));
        EXPECT_EQ(service->unlockAttempts, (StringList{malformed, "first"}));
        EXPECT_EQ(service->flushCalls, 1u);

        service->ready = false;
        statistics.record_event("counter", JsonObject{{"amount", 3}});
        ASSERT_TRUE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("second"));
        service->remoteAchievements = {"first"};
        service->ready = true;
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(service->unlockAttempts, (StringList{malformed, "first", "second"}));
        EXPECT_TRUE(statistics.achievement_unlocked(malformed));
    });

const GameTestRegistration STATISTICS_PENDING_RESET(
    "StatisticsTest", "ResetAcceptanceControlsRetirementOfPendingWork", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();

        for (bool accepted : {false, true}) {
            SCOPED_TRACE(accepted);
            auto service = std::make_shared<DeliveryTestStatisticsService>();
            service->ready = true;
            service->acceptReset = accepted;
            auto created = Statistics::create(**root, *directory, service);
            ASSERT_TRUE(created) << created.error().what();
            auto& statistics = **created;
            ASSERT_TRUE(statistics.update());

            service->failNextFlush = true;
            statistics.record_event("counter", JsonObject{{"amount", 1}, {"stat", "start_wave"}});
            ASSERT_FALSE(statistics.update());
            ASSERT_TRUE(statistics.achievement_unlocked("first"));
            ASSERT_FALSE(statistics.achievement_unlocked("second"));
            statistics.record_event("counter", JsonObject{{"amount", 3}});
            auto flushes = service->flushCalls;
            auto statAttempts = service->statAttempts.size();
            auto eventAttempts = service->eventAttempts.size();

            EXPECT_EQ(statistics.reset(), accepted);
            EXPECT_EQ(service->resetCalls, 1u);
            EXPECT_EQ(statistics.achievement_unlocked("first"), !accepted);
            EXPECT_EQ(statistics.stat("start_wave", 0), Json(accepted ? 0 : 1));
            ASSERT_TRUE(statistics.update());
            if (accepted) {
                EXPECT_FALSE(statistics.achievement_unlocked("second"));
                EXPECT_FALSE(statistics.stat_type("count"));
                EXPECT_FALSE(statistics.stat_type("second_checks"));
                EXPECT_EQ(service->flushCalls, flushes);
                EXPECT_EQ(service->statAttempts.size(), statAttempts);
                EXPECT_EQ(service->eventAttempts.size(), eventAttempts);
            } else {
                EXPECT_TRUE(statistics.achievement_unlocked("second"));
                EXPECT_EQ(statistics.stat("count"), Json(3));
                EXPECT_EQ(statistics.stat("start_wave"), Json(1));
                EXPECT_EQ(statistics.stat("second_checks"), Json(2));
                EXPECT_EQ(service->flushCalls, flushes + 1);
                EXPECT_EQ(service->eventAttempts.size(), eventAttempts + 1);
            }
        }
    });

const GameTestRegistration STATISTICS_FINAL_SAVE(
    "StatisticsTest", "RejectsPartialSaveAndSettlesFinalEventBeforeWriting", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        VersionedJson malformed{"Statistics",
                                1,
                                JsonObject{
                                    {"stats", JsonObject{{"count", JsonObject{{"type", "int"},
                                                                              {"value", 8}}}}},
                                    {"achievements", JsonArray{"valid-prefix", 17}},
                                },
                                {}};
        ASSERT_TRUE(
            VersionedJson::write_file(malformed, File::relative_to(*directory, "statistics")));

        auto service = std::make_shared<DeliveryTestStatisticsService>();
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;
        EXPECT_FALSE(statistics.stat_type("count"));
        EXPECT_FALSE(statistics.achievement_unlocked("valid-prefix"));

        statistics.record_event("counter", JsonObject{{"amount", 6}, {"stat", "start_wave"}});
        auto written =
            statistics.write_statistics();  // No update between the event and shutdown save.
        ASSERT_TRUE(written) << written.error().what();
        EXPECT_TRUE(service->statAttempts.empty());
        EXPECT_TRUE(service->eventAttempts.empty());
        EXPECT_EQ(service->flushCalls, 0u);

        auto reloaded = Statistics::create(**root, *directory);
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        EXPECT_EQ((*reloaded)->stat("start_wave"), Json(6));
        EXPECT_EQ((*reloaded)->stat_type("start_wave"), std::optional<String>("int"));
        EXPECT_EQ((*reloaded)->stat("first_checks"), Json(1));
        EXPECT_EQ((*reloaded)->stat("second_checks"), Json(2));
        EXPECT_TRUE((*reloaded)->achievement_unlocked("first"));
        EXPECT_TRUE((*reloaded)->achievement_unlocked("second"));
        EXPECT_FALSE((*reloaded)->stat_type("count"));
        EXPECT_FALSE((*reloaded)->achievement_unlocked("valid-prefix"));
    });

const GameTestRegistration STATISTICS_CATALOG_RETRY(
    "StatisticsTest", "RetriesUnstartedEventWithoutReplayingScriptedSideEffects",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_test_root(fixture, *directory,
                                              {
                                                  {"repair.event",
                                                   R"({"eventName":"repair","scripts":false})"},
                                              });
        ASSERT_TRUE(root) << root.error().what();
        auto created = Statistics::create(**root, *directory);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;

        statistics.record_event("counter", JsonObject{{"amount", 1}, {"fail", true}});
        statistics.record_event("repair", JsonObject{{"amount", 10}});
        statistics.record_event("counter", JsonObject{{"amount", 100}});
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            SCOPED_TRACE(attempt);
            ASSERT_FALSE(statistics.update());
            EXPECT_EQ(statistics.stat("count"), Json(1));
        }

        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(
            write_isolation_modules(overlay,
                                    {
                                        {"repair.event",
                                         R"({"eventName":"repair","scripts":["/counter.lua"]})"},
                                    }));
        ASSERT_TRUE((*root)->reload());
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(111));
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(111));
    });

}  // namespace
