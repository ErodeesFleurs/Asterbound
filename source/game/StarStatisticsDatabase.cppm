module;
import std;
import star.format;
import star.json;
import star.map;
import star.string;

namespace Star {

class Assets;
class Root;

struct StatEvent {
  String event_name;
  StringList scripts;
  Json config;
};

struct Achievement {
  String name;
  StringList triggers;
  StringList scripts;
  Json config;
};

class StatisticsDatabase {
  struct ConstructionKey { explicit ConstructionKey() = default; };

  template <typename Definition>
    requires (std::same_as<Definition, StatEvent> || std::same_as<Definition, Achievement>)
  struct Slot {
    explicit Slot(String const& path) : path(path) {}

    String path;
    mutable std::shared_ptr<Definition const> definition;
  };

public:
  [[nodiscard]] static std::expected<std::shared_ptr<StatisticsDatabase>, StarException> create(Root& root);
  StatisticsDatabase(ConstructionKey, Root& root) : m_root(root) {}

  [[nodiscard]] std::expected<std::shared_ptr<StatEvent const>, StarException> event(String const& name) const;

  [[nodiscard]] std::expected<std::shared_ptr<Achievement const>, StarException> achievement(String const& name) const;
  StringList all_achievements() const;
  // The index is immutable after creation; the view is valid while this database lives.
  std::span<String const> achievements_for_stat(String const& stat_name) const;

private:
  [[nodiscard]] std::expected<void, StarException> load();
  template <typename Definition>
    requires (std::same_as<Definition, StatEvent> || std::same_as<Definition, Achievement>)
  [[nodiscard]] std::expected<std::shared_ptr<Definition const>, StarException> resolve(
    String const& name, StringMap<Slot<Definition>> const& entries) const;

  Root& m_root;
  StringMap<Slot<StatEvent>> m_events;
  StringMap<Slot<Achievement>> m_achievements;
  StringMap<StringList> m_stat_achievements;
  mutable std::mutex m_cache_mutex;
};

}

export module star.statistics_database;

export namespace Star {
  using ::Star::StatEvent;
  using ::Star::Achievement;
  using ::Star::StatisticsDatabase;
}
