module;
import std;
import star.format;
import star.json;
import star.map;
import star.string;

namespace Star {

class Assets;
class Logger;
class Root;

struct StatisticsScriptDefinition {
    StringList scripts;
    Json config;
};

class StatisticsDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

    enum class Kind { Event, Achievement };

    struct Slot {
        String path;
        Json config;
        mutable std::shared_ptr<StatisticsScriptDefinition const> definition;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<StatisticsDatabase>, StarException>
    create(Root& root);
    StatisticsDatabase(ConstructionKey, std::shared_ptr<Assets const> assets)
        : m_assets(std::move(assets)) {}

    [[nodiscard]] std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
    event(String const& name) const;
    [[nodiscard]] std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
    achievement(String const& name) const;
    std::size_t achievement_count() const noexcept {
        return m_achievements.size();
    }
    // The index is immutable after creation; the view is valid while this database lives.
    std::span<String const> achievements_for_stat(String const& stat_name) const;
private:
    [[nodiscard]] std::expected<void, StarException> load(Logger& logger);
    [[nodiscard]] std::expected<void, StarException> register_file(Kind kind, String const& path,
                                                                   Logger& logger);
    [[nodiscard]] std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
    resolve(String const& name, StringMap<Slot> const& entries, std::string_view operation) const;

    // Also retain this generation's provider index for errors in deferred scripts.
    std::shared_ptr<Assets const> m_assets;
    StringMap<Slot> m_events;
    StringMap<Slot> m_achievements;
    StringMap<StringList> m_stat_achievements;
    mutable std::mutex m_cache_mutex;
};

}  // namespace Star

export module star.statistics_database;

export namespace Star {
using ::Star::StatisticsScriptDefinition;
using ::Star::StatisticsDatabase;
}  // namespace Star
