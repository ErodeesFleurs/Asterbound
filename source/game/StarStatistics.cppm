module;

import std;
import star.format;
import star.string;
import star.list;
import star.json;
import star.lua;

namespace Star {

class LuaBaseComponent;
class LuaRoot;
class StatisticsService;
class Root;

class Statistics {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<Statistics>, StarException>
    create(Root& root, String storageDirectory, std::shared_ptr<StatisticsService> service = {});
    Statistics(ConstructionKey, Root& root, String storageDirectory,
               std::shared_ptr<StatisticsService> service);
    Statistics(Statistics const&) = delete;
    Statistics& operator=(Statistics const&) = delete;

    [[nodiscard]] std::expected<void, StarException> write_statistics();

    Json stat(String const& name, Json def = {}) const;
    std::optional<String> stat_type(String const& name) const;
    bool achievement_unlocked(String const& name) const;

    void record_event(String name, Json fields);
    bool reset();

    [[nodiscard]] std::expected<void, StarException> update();
private:
    struct Stat {
        [[nodiscard]] static std::expected<Stat, StarException> from_json(Json const& json);
        Json to_json() const;

        String type;
        Json value;
    };

    struct Event {
        String name;
        Json fields;
    };

    struct Platform {
        explicit Platform(std::shared_ptr<StatisticsService> backend);
        std::shared_ptr<StatisticsService> service;
        std::optional<std::deque<Event>> events;
        StringSet stats;
        StringSet unlocks;
        StringSet rejectedUnlocks;
        std::optional<std::chrono::steady_clock::time_point> retryUnlocksAt;
        bool ready = false;
        bool needsFlush = false;
    };

    struct ScriptRuntime {
        std::shared_ptr<LuaRoot> root;
        LuaCallbacks callbacks;
    };

    [[nodiscard]] std::expected<void, StarException> process_local_batch_();
    [[nodiscard]] std::expected<void, StarException> process_event_(Event const& event,
                                                                    bool& enteredScript);
    [[nodiscard]] std::expected<bool, StarException> check_achievement_(String const& name,
                                                                        bool& enteredScript);
    [[nodiscard]] std::expected<void, StarException> set_stat_(String const& name, String type,
                                                               Json value);
    [[nodiscard]] std::expected<void, StarException> unlock_achievement_(String const& name);
    [[nodiscard]] std::expected<void, StarException> prepare_platform_();
    [[nodiscard]] std::expected<void, StarException> submit_platform_();
    [[nodiscard]] std::expected<void, StarException> read_statistics_();
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_statistics_callbacks_();
    [[nodiscard]] std::expected<void, StarException>
    prepare_script_(LuaBaseComponent& script, StringList const& scripts, Json const& config);

    Root& root_;
    String storageDirectory_;
    std::optional<Platform> platform_;
    std::deque<Event> events_;
    StringSet pendingChecks_;
    List<std::reference_wrapper<String const>> activeChecks_;
    StringMap<Stat> stats_;
    StringSet achievements_;

    std::optional<ScriptRuntime> scriptRuntime_;
};

}  // namespace Star

export module star.statistics;

export namespace Star {
using ::Star::Statistics;
}
