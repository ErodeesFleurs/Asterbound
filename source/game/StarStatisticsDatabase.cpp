import std;
import star.assets;
import star.format;
import star.json;
import star.json_extra;
import star.list;
import star.logging;
import star.map;
import star.root;
import star.set;
import star.statistics_database;
import star.string;

namespace Star {

namespace {
std::expected<StringList, StarException> read_triggers(Json const& config) {
  auto triggers = config.get("triggers", Json());
  if (!triggers) return std::unexpected(std::move(triggers.error()));
  if (triggers->is_null()) return StringList{};
  return json_to_string_list(*triggers);
}

std::expected<std::shared_ptr<StatEvent const>, StarException> read_event(Assets const& assets, String const& path);
std::expected<std::shared_ptr<Achievement const>, StarException> read_achievement(Assets const& assets, String const& path);
}

std::expected<std::shared_ptr<StatisticsDatabase>, StarException> StatisticsDatabase::create(Root& root) {
  auto result = std::make_shared<StatisticsDatabase>(ConstructionKey{}, root);
  if (auto loaded = result->load(); !loaded)
    return std::unexpected(std::move(loaded.error()));
  return result;
}

std::expected<void, StarException> StatisticsDatabase::load() {
  auto assets = m_root.assets();
  if (!assets) return std::unexpected(std::move(assets.error()));
  auto event_files = (*assets)->scan_extension("event");
  if (!event_files) return std::unexpected(std::move(event_files.error()));
  if (auto result = (*assets)->queue_jsons(event_files->get()); !result) return std::unexpected(std::move(result.error()));
  auto achievement_files = (*assets)->scan_extension("achievement");
  if (!achievement_files) return std::unexpected(std::move(achievement_files.error()));
  if (auto result = (*assets)->queue_jsons(achievement_files->get()); !result) return std::unexpected(std::move(result.error()));
  for (auto const& path : event_files->get()) {
    auto const& file = path.string();
    std::expected<void, StarException> logging_result;
    auto loaded = [&]() -> std::expected<void, StarException> {
      auto config = (*assets)->json(file);
      if (!config) return std::unexpected(std::move(config.error()));
      auto name = config->get_string("eventName");
      if (!name) return std::unexpected(std::move(name.error()));
      auto [entry, inserted] = m_events.try_emplace(std::move(*name), file);
      if (!inserted)
        logging_result = m_root.logger().error("Event {} defined twice, second time from {}", entry->first, file);
      return {};
    }();
    if (!logging_result) return std::unexpected(std::move(logging_result.error()));
    if (!loaded) {
      if (auto result =
            m_root.logger().error_exception(Star::format("Error loading event file {}", file),
                                            ExceptionDiagnostic((*assets)->with_asset_context(
                                              std::move(loaded.error()), file, "Loading statistics event")));
          !result)
        return std::unexpected(std::move(result.error()));
    }
  }
  for (auto const& path : achievement_files->get()) {
    auto const& file = path.string();
    std::expected<void, StarException> logging_result;
    auto loaded = [&]() -> std::expected<void, StarException> {
      auto config = (*assets)->json(file);
      if (!config) return std::unexpected(std::move(config.error()));
      auto name = config->get_string("name");
      if (!name) return std::unexpected(std::move(name.error()));
      auto triggers = read_triggers(*config);
      if (!triggers) return std::unexpected(std::move(triggers.error()));
      auto [entry, inserted] = m_achievements.try_emplace(std::move(*name), file);
      if (!inserted) {
        logging_result = m_root.logger().error("Achievement {} defined twice, second time from {}", entry->first, file);
        return {};
      }
      for (auto& stat : *triggers)
        m_stat_achievements.try_emplace(std::move(stat)).first->second.push_back(entry->first);
      return {};
    }();
    if (!logging_result) return std::unexpected(std::move(logging_result.error()));
    if (!loaded) {
      if (auto result = m_root.logger().error_exception(
            Star::format("Error loading achievement file {}", file),
            ExceptionDiagnostic((*assets)->with_asset_context(std::move(loaded.error()), file, "Loading achievement")));
          !result)
        return std::unexpected(std::move(result.error()));
    }
  }
  return {};
}

template <typename Definition>
  requires (std::same_as<Definition, StatEvent> || std::same_as<Definition, Achievement>)
std::expected<std::shared_ptr<Definition const>, StarException> StatisticsDatabase::resolve(
  String const& name, StringMap<Slot<Definition>> const& entries) const {
  auto found = entries.find_ref(name);
  if (!found)
    return std::shared_ptr<Definition const>{};
  auto const& slot = found->get();

  {
    std::lock_guard lock(m_cache_mutex);
    if (slot.definition)
      return slot.definition;
  }

  auto assets = m_root.assets();
  if (!assets)
    return std::unexpected(std::move(assets.error()));
  auto parsed = [&] {
    if constexpr (std::same_as<Definition, StatEvent>)
      return read_event(**assets, slot.path);
    else
      return read_achievement(**assets, slot.path);
  }();
  if (!parsed)
    return std::unexpected(std::move(parsed.error()));

  // Concurrent readers may parse the same file, but all successful readers
  // share the first published definition.
  std::lock_guard lock(m_cache_mutex);
  if (!slot.definition)
    slot.definition = std::move(*parsed);
  return slot.definition;
}

std::expected<std::shared_ptr<StatEvent const>, StarException> StatisticsDatabase::event(String const& name) const {
  return resolve(name, m_events);
}

std::expected<std::shared_ptr<Achievement const>, StarException> StatisticsDatabase::achievement(String const& name) const {
  return resolve(name, m_achievements);
}

StringList StatisticsDatabase::all_achievements() const {
  return m_achievements.keys();
}

std::span<String const> StatisticsDatabase::achievements_for_stat(String const& stat_name) const {
  if (auto names = m_stat_achievements.find_ref(stat_name))
    return names->get();
  return {};
}

namespace {

std::expected<std::shared_ptr<StatEvent const>, StarException> read_event(Assets const& assets, String const& path) {
  auto parsed = [&]() -> std::expected<std::shared_ptr<StatEvent const>, StarException> {
    auto config = assets.json(path);
    if (!config) return std::unexpected(std::move(config.error()));
    auto name = config->get_string("eventName");
    if (!name) return std::unexpected(std::move(name.error()));
    auto scripts = config->get("scripts").and_then(json_to_string_list);
    if (!scripts) return std::unexpected(std::move(scripts.error()));
    return std::make_shared<StatEvent const>(std::move(*name), std::move(*scripts), std::move(*config));
  }();
  if (!parsed)
    return std::unexpected(assets.with_asset_context(std::move(parsed.error()), path, "Loading statistics event"));
  return parsed;
}

std::expected<std::shared_ptr<Achievement const>, StarException> read_achievement(Assets const& assets, String const& path) {
  auto parsed = [&]() -> std::expected<std::shared_ptr<Achievement const>, StarException> {
    auto config = assets.json(path);
    if (!config) return std::unexpected(std::move(config.error()));
    auto name = config->get_string("name");
    if (!name) return std::unexpected(std::move(name.error()));
    auto triggers = read_triggers(*config);
    if (!triggers) return std::unexpected(std::move(triggers.error()));
    auto scripts = config->get("scripts").and_then(json_to_string_list);
    if (!scripts) return std::unexpected(std::move(scripts.error()));
    return std::make_shared<Achievement const>(std::move(*name), std::move(*triggers), std::move(*scripts), std::move(*config));
  }();
  if (!parsed)
    return std::unexpected(assets.with_asset_context(std::move(parsed.error()), path, "Loading achievement"));
  return parsed;
}

} // namespace

}
