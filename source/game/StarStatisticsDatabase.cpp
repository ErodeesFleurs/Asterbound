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
    if (!triggers)
        return std::unexpected(std::move(triggers.error()));
    if (triggers->is_null())
        return StringList{};
    return json_to_string_list(*triggers);
}
}  // namespace

std::expected<std::shared_ptr<StatisticsDatabase>, StarException>
StatisticsDatabase::create(Root& root) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto result = std::make_shared<StatisticsDatabase>(ConstructionKey{}, std::move(*assets));
    if (auto loaded = result->load(root.logger()); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return result;
}

std::expected<void, StarException> StatisticsDatabase::load(Logger& logger) {
    auto event_files = m_assets->scan_extension("event");
    if (!event_files)
        return std::unexpected(std::move(event_files.error()));
    if (auto queued = m_assets->queue_jsons(event_files->get()); !queued)
        return queued;
    auto achievement_files = m_assets->scan_extension("achievement");
    if (!achievement_files)
        return std::unexpected(std::move(achievement_files.error()));
    if (auto queued = m_assets->queue_jsons(achievement_files->get()); !queued)
        return queued;

    m_events.reserve(event_files->get().size());
    m_achievements.reserve(achievement_files->get().size());
    for (auto const& path : event_files->get()) {
        if (auto result = register_file(Kind::Event, path.string(), logger); !result)
            return result;
    }
    for (auto const& path : achievement_files->get()) {
        if (auto result = register_file(Kind::Achievement, path.string(), logger); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> StatisticsDatabase::register_file(Kind kind, String const& path,
                                                                     Logger& logger) {
    bool const is_event = kind == Kind::Event;
    auto report = [&](StarException error) {
        return logger
            .error_exception(Star::format("Error loading {} file {}",
                                          is_event ? "event" : "achievement", path),
                             ExceptionDiagnostic(
                                 m_assets->with_asset_context(std::move(error), path,
                                                              is_event ? "Loading statistics event"
                                                                       : "Loading achievement")));
    };
    auto config = m_assets->json(path);
    if (!config)
        return report(std::move(config.error()));
    auto name = is_event ? config->get_string("eventName") : config->get_string("name");
    if (!name)
        return report(std::move(name.error()));
    if (is_event) {
        auto [entry, inserted] = m_events.try_emplace(std::move(*name), path, std::move(*config));
        if (!inserted)
            return logger.error("Event {} defined twice, second time from {}", entry->first, path);
    } else {
        auto triggers = read_triggers(*config);
        if (!triggers)
            return report(std::move(triggers.error()));
        auto [entry, inserted] =
            m_achievements.try_emplace(std::move(*name), path, std::move(*config));
        if (!inserted)
            return logger.error("Achievement {} defined twice, second time from {}", entry->first,
                                path);
        for (auto& stat : *triggers)
            m_stat_achievements.try_emplace(std::move(stat)).first->second.push_back(entry->first);
    }
    return {};
}

std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
StatisticsDatabase::resolve(String const& name, StringMap<Slot> const& entries,
                            std::string_view operation) const {
    auto found = entries.find_ref(name);
    if (!found)
        return std::shared_ptr<StatisticsScriptDefinition const>{};
    auto const& slot = found->get();

    {
        std::lock_guard lock(m_cache_mutex);
        if (slot.definition)
            return slot.definition;
    }

    auto scripts = slot.config.get("scripts").and_then(json_to_string_list);
    if (!scripts)
        return std::unexpected(
            m_assets->with_asset_context(std::move(scripts.error()), slot.path, operation));

    // Parse outside the lock; publish a single owner even on a concurrent first lookup.
    std::lock_guard lock(m_cache_mutex);
    if (!slot.definition)
        slot.definition =
            std::make_shared<StatisticsScriptDefinition const>(std::move(*scripts), slot.config);
    return slot.definition;
}

std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
StatisticsDatabase::event(String const& name) const {
    return resolve(name, m_events, "Loading statistics event");
}

std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
StatisticsDatabase::achievement(String const& name) const {
    return resolve(name, m_achievements, "Loading achievement");
}

std::span<String const> StatisticsDatabase::achievements_for_stat(String const& stat_name) const {
    if (auto names = m_stat_achievements.find_ref(stat_name))
        return names->get();
    return {};
}

}  // namespace Star
