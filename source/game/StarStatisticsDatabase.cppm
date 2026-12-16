module;
import std;
import star.format;
import star.json;
import star.map;
import star.resource_graph;
import star.string;

namespace Star {

class Assets;
class Logger;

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
    create(ResourceInputs<StatisticsDatabase> const& inputs, Logger& logger);
    StatisticsDatabase(ConstructionKey, std::shared_ptr<Assets const> assets)
        : assets_(std::move(assets)) {}

    [[nodiscard]] std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
    event(String const& name) const;
    [[nodiscard]] std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
    achievement(String const& name) const;
    std::size_t achievement_count() const noexcept {
        return achievements_.size();
    }
    // The index is immutable after creation; the view is valid while this database lives.
    std::span<String const> achievements_for_stat(String const& statName) const;
private:
    [[nodiscard]] std::expected<void, StarException> load_(Logger& logger);
    [[nodiscard]] std::expected<void, StarException> register_file_(Kind kind, String const& path,
                                                                    Logger& logger);
    [[nodiscard]] std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
    resolve_(String const& name, StringMap<Slot> const& entries, std::string_view operation) const;

    // Also retain this generation's provider index for errors in deferred scripts.
    std::shared_ptr<Assets const> assets_;
    StringMap<Slot> events_;
    StringMap<Slot> achievements_;
    StringMap<StringList> statAchievements_;
    mutable std::mutex cacheMutex_;
};

}  // namespace Star

export module star.statistics_database;

export namespace Star {
using ::Star::StatisticsScriptDefinition;
using ::Star::StatisticsDatabase;
}  // namespace Star
