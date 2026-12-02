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
    if (auto loaded = result->load_(root.logger()); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return result;
}

std::expected<void, StarException> StatisticsDatabase::load_(Logger& logger) {
    auto eventFiles = assets_->scan_extension("event");
    if (!eventFiles)
        return std::unexpected(std::move(eventFiles.error()));
    if (auto queued = assets_->queue_jsons(eventFiles->get()); !queued)
        return queued;
    auto achievementFiles = assets_->scan_extension("achievement");
    if (!achievementFiles)
        return std::unexpected(std::move(achievementFiles.error()));
    if (auto queued = assets_->queue_jsons(achievementFiles->get()); !queued)
        return queued;

    events_.reserve(eventFiles->get().size());
    achievements_.reserve(achievementFiles->get().size());
    for (auto const& path : eventFiles->get()) {
        if (auto result = register_file_(Kind::Event, path.string(), logger); !result)
            return result;
    }
    for (auto const& path : achievementFiles->get()) {
        if (auto result = register_file_(Kind::Achievement, path.string(), logger); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> StatisticsDatabase::register_file_(Kind kind, String const& path,
                                                                      Logger& logger) {
    bool const isEvent = kind == Kind::Event;
    auto report = [&](StarException error) {
        return logger
            .error_exception(Star::format("Error loading {} file {}",
                                          isEvent ? "event" : "achievement", path),
                             ExceptionDiagnostic(
                                 assets_->with_asset_context(std::move(error), path,
                                                             isEvent ? "Loading statistics event"
                                                                     : "Loading achievement")));
    };
    auto config = assets_->json(path);
    if (!config)
        return report(std::move(config.error()));
    auto name = isEvent ? config->get_string("eventName") : config->get_string("name");
    if (!name)
        return report(std::move(name.error()));
    if (isEvent) {
        auto [entry, inserted] = events_.try_emplace(std::move(*name), path, std::move(*config));
        if (!inserted)
            return logger.error("Event {} defined twice, second time from {}", entry->first, path);
    } else {
        auto triggers = read_triggers(*config);
        if (!triggers)
            return report(std::move(triggers.error()));
        auto [entry, inserted] =
            achievements_.try_emplace(std::move(*name), path, std::move(*config));
        if (!inserted)
            return logger.error("Achievement {} defined twice, second time from {}", entry->first,
                                path);
        for (auto& stat : *triggers)
            statAchievements_.try_emplace(std::move(stat)).first->second.push_back(entry->first);
    }
    return {};
}

std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
StatisticsDatabase::resolve_(String const& name, StringMap<Slot> const& entries,
                             std::string_view operation) const {
    auto found = entries.find_ref(name);
    if (!found)
        return std::shared_ptr<StatisticsScriptDefinition const>{};
    auto const& slot = found->get();

    {
        std::lock_guard lock(cacheMutex_);
        if (slot.definition)
            return slot.definition;
    }

    auto scripts = slot.config.get("scripts").and_then(json_to_string_list);
    if (!scripts)
        return std::unexpected(
            assets_->with_asset_context(std::move(scripts.error()), slot.path, operation));

    // Parse outside the lock; publish a single owner even on a concurrent first lookup.
    std::lock_guard lock(cacheMutex_);
    if (!slot.definition)
        slot.definition =
            std::make_shared<StatisticsScriptDefinition const>(std::move(*scripts), slot.config);
    return slot.definition;
}

std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
StatisticsDatabase::event(String const& name) const {
    return resolve_(name, events_, "Loading statistics event");
}

std::expected<std::shared_ptr<StatisticsScriptDefinition const>, StarException>
StatisticsDatabase::achievement(String const& name) const {
    return resolve_(name, achievements_, "Loading achievement");
}

std::span<String const> StatisticsDatabase::achievements_for_stat(String const& statName) const {
    if (auto names = statAchievements_.find_ref(statName))
        return names->get();
    return {};
}

}  // namespace Star
