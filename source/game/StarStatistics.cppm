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
    create(Root& root, String storage_directory, std::shared_ptr<StatisticsService> service = {});
    Statistics(ConstructionKey, Root& root, String storage_directory,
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
        explicit Platform(std::shared_ptr<StatisticsService> backend)
            : service(std::move(backend)) {}
        std::shared_ptr<StatisticsService> service;
        std::deque<Event> events;
        StringSet stats;
        StringSet unlocks;
        std::optional<std::chrono::steady_clock::time_point> retry_unlocks_at;
        bool ready = false;
        bool needs_flush = false;
    };

    struct ScriptRuntime {
        std::shared_ptr<LuaRoot> root;
        LuaCallbacks callbacks;
    };

    [[nodiscard]] std::expected<void, StarException> process_local_batch();
    [[nodiscard]] std::expected<void, StarException> process_event(Event const& event,
                                                                   bool& entered_script);
    [[nodiscard]] std::expected<bool, StarException> check_achievement(String const& name,
                                                                       bool& entered_script);
    [[nodiscard]] std::expected<void, StarException> set_stat(String const& name, String type,
                                                              Json value);
    [[nodiscard]] std::expected<void, StarException> unlock_achievement(String const& name);
    [[nodiscard]] std::expected<void, StarException> prepare_platform();
    [[nodiscard]] std::expected<void, StarException> submit_platform();
    [[nodiscard]] std::expected<void, StarException> read_statistics();
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_statistics_callbacks();
    [[nodiscard]] std::expected<void, StarException>
    prepare_script(LuaBaseComponent& script, StringList const& scripts, Json const& config);

    Root& m_root;
    String m_storage_directory;
    std::optional<Platform> m_platform;
    std::deque<Event> m_events;
    StringSet m_pending_checks;
    List<std::reference_wrapper<String const>> m_active_checks;
    StringMap<Stat> m_stats;
    StringSet m_achievements;

    std::optional<ScriptRuntime> m_script_runtime;
};

}  // namespace Star

export module star.statistics;

export namespace Star {
using ::Star::Statistics;
}
