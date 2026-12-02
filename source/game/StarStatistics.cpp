import star.lua_root;
import star.json;
import star.json_extra;
import std;
import star.string;
import star.lua;
import star.format;
import star.file;
import star.logging;

import star.lua_components;
import star.algorithm;
import star.root;
import star.statistics_service;

import star.statistics_database;
import star.versioning_database;
import star.config_lua_bindings;
import star.statistics;

namespace Star {

namespace {
template <class Function>
concept statistic_script_call =
    std::invocable<Function&> &&
    (std::same_as<std::invoke_result_t<Function&>,
                  std::expected<std::optional<LuaValue>, StarException>> ||
     std::same_as<std::invoke_result_t<Function&>,
                  std::expected<std::optional<bool>, StarException>>);

template <statistic_script_call Function>
auto invoke_script(LuaBaseComponent& script, Function&& call) -> std::invoke_result_t<Function&> {
    std::invoke_result_t<Function&> result;
    if (auto initialized = script.init(); !initialized)
        result = std::unexpected(std::move(initialized.error()));
    else if (*initialized)
        result = call();
    if (auto stopped = script.uninit(); !stopped && !stopped.error().is<LuaScriptError>())
        return std::unexpected(std::move(stopped.error()));
    if (!result && result.error().template is<LuaScriptError>())
        return {};
    return result;
}
}  // namespace

Statistics::Statistics(ConstructionKey, Root& root, String storage_directory,
                       std::shared_ptr<StatisticsService> service)
    : m_root(root),
      m_storage_directory(std::move(storage_directory)) {
    if (service)
        m_platform.emplace(std::move(service));
}

std::expected<std::shared_ptr<Statistics>, StarException>
Statistics::create(Root& root, String storage_directory,
                   std::shared_ptr<StatisticsService> service) {
    auto result = std::make_shared<Statistics>(ConstructionKey{}, root,
                                               std::move(storage_directory), std::move(service));
    if (auto loaded = result->read_statistics(); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return result;
}

std::expected<void, StarException> Statistics::write_statistics() {
    auto prepared = prepare_platform();
    // A check may schedule another wave. A mod that schedules itself forever
    // must not hang shutdown or prevent already completed progress being saved.
    constexpr unsigned max_shutdown_waves = 1024;
    std::expected<void, StarException> settled;
    for (unsigned wave = 0; !m_events.empty() || !m_pending_checks.empty(); ++wave) {
        if (wave == max_shutdown_waves) {
            settled =
                std::unexpected(StarException("Statistics checks did not settle before shutdown"));
            break;
        }
        settled = process_local_batch();
        if (!settled)
            break;
    }
    auto database = m_root.versioningDatabase();
    if (!database)
        return std::unexpected(std::move(database.error()));
    String filename = File::relative_to(m_storage_directory, "statistics");

    JsonObject stats;
    stats.reserve(m_stats.size());
    for (auto const& [name, stat] : m_stats)
        stats.set(name, stat.to_json());
    JsonObject storage = {{"stats", std::move(stats)},
                          {"achievements", json_from_string_set(m_achievements)}};

    auto versioned = (*database)->makeCurrentVersionedJson("Statistics", std::move(storage));
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    if (auto saved = VersionedJson::write_file(*versioned, filename); !saved)
        return saved;
    if (!settled)
        return settled;
    // The disk snapshot is committed even if final platform submission fails.
    if (!prepared)
        return prepared;
    return submit_platform();
}

Json Statistics::stat(String const& name, Json def) const {
    if (auto value = m_stats.find_ref(name))
        return value->get().value;
    return def;
}

std::optional<String> Statistics::stat_type(String const& name) const {
    if (auto value = m_stats.find_ref(name))
        return value->get().type;
    return {};
}

bool Statistics::achievement_unlocked(String const& name) const {
    return m_achievements.contains(name);
}

void Statistics::record_event(String name, Json fields) {
    m_events.emplace_back(std::move(name), std::move(fields));
}

bool Statistics::reset() {
    if (m_platform) {
        auto& platform = *m_platform;
        if (!platform.ready || platform.service->error() || !platform.service->initialized() ||
            !platform.service->reset())
            return false;
        platform.events.clear();
        platform.stats.clear();
        platform.unlocks.clear();
        platform.retry_unlocks_at.reset();
        platform.needs_flush = false;
    }
    m_events.clear();
    m_pending_checks.clear();
    m_stats.clear();
    m_achievements.clear();
    return true;
}

std::expected<void, StarException> Statistics::update() {
    if (!m_platform) {
        if (m_events.empty() && m_pending_checks.empty())
            return {};
        return process_local_batch();
    }
    if (auto prepared = prepare_platform(); !prepared)
        return prepared;
    if (auto processed = process_local_batch(); !processed)
        return processed;
    return submit_platform();
}

std::expected<void, StarException> Statistics::process_local_batch() {
    for (auto remaining = m_events.size(); remaining; --remaining) {
        auto& event = m_events.front();
        bool entered_script = false;
        auto processed = process_event(event, entered_script);
        if (processed || entered_script) {
            if (m_platform)
                m_platform->events.push_back(std::move(event));
            m_events.pop_front();
        }
        if (!processed)
            return processed;
    }

    if (m_pending_checks.empty())
        return {};
    StringSet batch;
    batch.swap(m_pending_checks);
    for (auto it = batch.begin(); it != batch.end(); ++it) {
        bool entered_script = false;
        auto result = check_achievement(*it, entered_script)
                          .and_then([&](bool met) -> std::expected<void, StarException> {
                              if (met)
                                  return unlock_achievement(*it);
                              return {};
                          });
        if (!result) {
            // Never replay a Lua init/check/uninit with possibly committed side effects.
            if (entered_script)
                ++it;
            m_pending_checks.insert(it, batch.end());
            return result;
        }
    }
    return {};
}

std::expected<Statistics::Stat, StarException> Statistics::Stat::from_json(Json const& json) {
    auto type = json.get_string("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto value = json.get("value");
    if (!value)
        return std::unexpected(std::move(value.error()));
    return Stat{std::move(*type), std::move(*value)};
}

Json Statistics::Stat::to_json() const {
    return JsonObject{{"type", type}, {"value", value}};
}

std::expected<void, StarException> Statistics::process_event(Event const& event,
                                                             bool& entered_script) {
    if (m_root.logger().loggable(LogLevel::Debug)) {
        auto text = event.fields.repr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        if (auto logged = m_root.logger().debug("Event {} {}", event.name, *text); !logged)
            return std::unexpected(std::move(logged.error()));
    }
    auto database = m_root.statistics_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto definition = (*database)->event(event.name);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    if (!*definition)
        return {};
    LuaBaseComponent script(m_root);
    if (auto prepared = prepare_script(script, (*definition)->scripts, (*definition)->config);
        !prepared)
        return prepared;
    entered_script = true;
    auto result = invoke_script(script, [&] {
        return script.invoke<LuaValue>("event", event.name, event.fields);
    });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> Statistics::set_stat(String const& name, String type,
                                                        Json value) {
    if (m_root.logger().loggable(LogLevel::Debug)) {
        auto text = value.repr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        if (auto logged = m_root.logger().debug("Stat {} ({}) : {}", name, type, *text); !logged)
            return std::unexpected(std::move(logged.error()));
    }
    auto database = m_root.statistics_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    m_stats[name] = Stat{std::move(type), std::move(value)};
    m_pending_checks.insert_range((*database)->achievements_for_stat(name));
    if (m_platform && m_platform->ready)
        m_platform->stats.add(name);
    return {};
}

std::expected<void, StarException> Statistics::unlock_achievement(String const& name) {
    if (!m_achievements.add(name))
        return {};
    if (m_platform && m_platform->ready) {
        m_platform->unlocks.add(name);
        m_platform->retry_unlocks_at.reset();
    }
    return m_root.logger().debug("Achievement get {}", name);
}

std::expected<bool, StarException> Statistics::check_achievement(String const& name,
                                                                 bool& entered_script) {
    for (String const& active : m_active_checks)
        if (active == name)
            return false;
    auto database = m_root.statistics_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto achievement = (*database)->achievement(name);
    if (!achievement)
        return std::unexpected(std::move(achievement.error()));
    if (!*achievement)
        return std::unexpected(StarException::format("Unknown achievement '{}'", name));
    if (achievement_unlocked(name))
        return true;
    LuaBaseComponent script(m_root);
    if (auto prepared = prepare_script(script, (*achievement)->scripts, (*achievement)->config);
        !prepared)
        return std::unexpected(std::move(prepared.error()));
    m_active_checks.emplace_back(std::cref(name));
    auto pop = make_scope_exit([&] { m_active_checks.pop_back(); });
    entered_script = true;
    auto result = invoke_script(script, [&] { return script.invoke<bool>("check", name); });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return *result && **result;
}

std::expected<void, StarException> Statistics::read_statistics() {
    auto database = m_root.versioningDatabase();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto loaded = [&]() -> std::expected<void, StarException> {
        String filename = File::relative_to(m_storage_directory, "statistics");
        auto exists = File::exists(filename);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (!*exists)
            return {};
        auto versioned = VersionedJson::read_file(filename);
        if (!versioned)
            return std::unexpected(std::move(versioned.error()));
        auto storage = (*database)->loadVersionedJson(*versioned, "Statistics");
        if (!storage)
            return std::unexpected(std::move(storage.error()));
        auto stats = storage->get("stats", JsonObject{});
        if (!stats)
            return std::unexpected(std::move(stats.error()));
        auto entries = stats->object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        StringMap<Stat> parsed_stats;
        parsed_stats.reserve(entries->get().size());
        for (auto const& [key, entry] : entries->get()) {
            auto stat = Stat::from_json(entry);
            if (!stat)
                return std::unexpected(std::move(stat.error()));
            parsed_stats.try_emplace(key, std::move(*stat));
        }
        auto names = storage->get("achievements", JsonArray{});
        if (!names)
            return std::unexpected(std::move(names.error()));
        auto achievements = json_to_string_set(*names);
        if (!achievements)
            return std::unexpected(std::move(achievements.error()));
        m_stats = std::move(parsed_stats);
        m_achievements = std::move(*achievements);
        return {};
    }();
    if (!loaded)
        return m_root.logger()
            .warn_exception("Error loading local player statistics file, resetting",
                            ExceptionDiagnostic(loaded.error()));
    return {};
}

std::expected<void, StarException> Statistics::prepare_platform() {
    if (!m_platform)
        return {};
    auto& platform = *m_platform;
    if (auto error = platform.service->error()) {
        m_platform.reset();
        return m_root.logger().error_exception("Statistics platform service error",
                                               ExceptionDiagnostic(*error));
    }
    // An idle initialized service only needs its asynchronous error polled.
    // The PC service marshals each query synchronously to the main thread.
    if (platform.ready && m_events.empty() && m_pending_checks.empty() && platform.events.empty() &&
        platform.stats.empty() && platform.unlocks.empty() && !platform.needs_flush)
        return {};
    if (!platform.service->initialized()) {
        platform.ready = false;
        return {};
    }
    if (!platform.ready) {
        // Achievements merge both ways. Local stats are authoritative: the
        // platform may only track a subset, so never import its counters.
        auto remote = platform.service->achievements_unlocked();
        platform.unlocks.clear();
        platform.retry_unlocks_at.reset();
        for (auto const& name : m_achievements)
            if (!remote.contains(name))
                platform.unlocks.add(name);
        m_achievements.insert_range(remote);
        for (auto const& [name, value] : m_stats)
            platform.stats.add(name);
        platform.ready = true;
    }
    return {};
}

std::expected<void, StarException> Statistics::submit_platform() {
    if (!m_platform || !m_platform->ready)
        return {};
    auto& platform = *m_platform;
    while (!platform.events.empty()) {
        auto const& event = platform.events.front();
        platform.needs_flush |= platform.service->report_event(event.name, event.fields);
        platform.events.pop_front();
    }
    for (auto it = platform.stats.begin(); it != platform.stats.end();) {
        auto const& stat = m_stats.find(*it)->second;
        auto stored = platform.service->set_stat(*it, stat.type, stat.value);
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        platform.needs_flush |= *stored;
        it = platform.stats.erase(it);  // false: stat not supported by the service
    }
    if (!platform.unlocks.empty() &&
        (!platform.retry_unlocks_at ||
         std::chrono::steady_clock::now() >= *platform.retry_unlocks_at)) {
        for (auto it = platform.unlocks.begin(); it != platform.unlocks.end();) {
            auto accepted = platform.service->unlock_achievement(*it);
            if (!accepted)
                return std::unexpected(std::move(accepted.error()));
            if (*accepted) {
                platform.needs_flush = true;
                it = platform.unlocks.erase(it);
            } else {
                ++it;
            }
        }
        // Retry once next tick, then avoid hammering the backend for a modded
        // achievement it consistently refuses. New unlocks are never delayed.
        if (platform.unlocks.empty())
            platform.retry_unlocks_at.reset();
        else if (platform.retry_unlocks_at)
            platform.retry_unlocks_at = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        else
            platform.retry_unlocks_at = std::chrono::steady_clock::time_point::min();
    }
    if (platform.needs_flush) {
        if (auto flushed = platform.service->flush(); !flushed)
            return flushed;
        platform.needs_flush = false;
    }
    return {};
}

std::expected<LuaCallbacks, StarException> Statistics::make_statistics_callbacks() {
    LuaCallbacks callbacks;

    if (auto result = callbacks.register_callback_with_signature<
                      std::expected<void, StarException>, String, String,
                      Json>("setStat",
                            [this](String const& name, String type, Json value) {
                                return set_stat(name, std::move(type), std::move(value));
                            });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<Json, String,
                                                       Json>("stat",
                                                             [this](String const& name, Json def) {
                                                                 return stat(name, std::move(def));
                                                             });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<std::optional<String>,
                                                       String>("statType",
                                                               [this](String const& name) {
                                                                   return stat_type(name);
                                                               });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks
                .register_callback_with_signature<bool, String>("achievementUnlocked",
                                                                [this](String const& name) {
                                                                    return achievement_unlocked(
                                                                        name);
                                                                });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      std::expected<bool, StarException>,
                      String>("checkAchievement",
                              [this](String const& name) {
                                  bool entered_script = false;
                                  return check_achievement(name, entered_script);
                              });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<std::expected<void, StarException>,
                                                       String>("unlockAchievement",
                                                               [this](String const& name) {
                                                                   return unlock_achievement(name);
                                                               });
        !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

std::expected<void, StarException> Statistics::prepare_script(LuaBaseComponent& script,
                                                              StringList const& scripts,
                                                              Json const& config) {
    if (!m_script_runtime) {
        auto root = LuaRoot::create(m_root);
        if (!root)
            return std::unexpected(std::move(root.error()));
        auto callbacks = make_statistics_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        m_script_runtime.emplace(std::move(*root), std::move(*callbacks));
    }
    if (auto result = script.set_lua_root(m_script_runtime->root); !result)
        return result;
    if (auto result = script.set_scripts(scripts); !result)
        return std::unexpected(std::move(result.error()));
    auto config_callbacks = lua_bindings::makeConfigCallbacks(
        [config](String const& name, Json const& def) { return config.query(name, def); });
    if (!config_callbacks)
        return std::unexpected(std::move(config_callbacks.error()));
    if (auto result = script.add_callbacks("config", std::move(*config_callbacks)); !result)
        return result;
    return script.add_callbacks("statistics", m_script_runtime->callbacks);
}

}  // namespace Star
