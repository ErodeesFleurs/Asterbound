import star.lua_root;
import star.json;
import star.json_codec;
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

Statistics::Platform::Platform(std::shared_ptr<StatisticsService> backend)
    : service(std::move(backend)) {
    if (service->supports_events())
        events.emplace();
}

Statistics::Statistics(ConstructionKey, Root& root, String storageDirectory,
                       std::shared_ptr<StatisticsService> service)
    : root_(root),
      storageDirectory_(std::move(storageDirectory)) {
    if (service)
        platform_.emplace(std::move(service));
}

std::expected<std::shared_ptr<Statistics>, StarException>
Statistics::create(Root& root, String storageDirectory,
                   std::shared_ptr<StatisticsService> service) {
    auto result = std::make_shared<Statistics>(ConstructionKey{}, root, std::move(storageDirectory),
                                               std::move(service));
    if (auto loaded = result->read_statistics_(); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return result;
}

std::expected<void, StarException> Statistics::write_statistics() {
    auto prepared = prepare_platform_();
    // A check may schedule another wave. A mod that schedules itself forever
    // must not hang shutdown or prevent already completed progress being saved.
    constexpr unsigned MAX_SHUTDOWN_WAVES = 1024;
    std::expected<void, StarException> settled;
    for (unsigned wave = 0; !events_.empty() || !pendingChecks_.empty(); ++wave) {
        if (wave == MAX_SHUTDOWN_WAVES) {
            settled =
                std::unexpected(StarException("Statistics checks did not settle before shutdown"));
            break;
        }
        settled = process_local_batch_();
        if (!settled)
            break;
    }
    auto database = root_.content().get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    String filename = File::relative_to(storageDirectory_, "statistics");

    JsonObject stats;
    stats.reserve(stats_.size());
    for (auto const& [name, stat] : stats_)
        stats.set(name, stat.to_json());
    JsonObject storage = {{"stats", std::move(stats)},
                          {"achievements", json_from_string_set(achievements_)}};

    auto versioned = (*database)->make_current_versioned_json("Statistics", std::move(storage));
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    if (auto saved = VersionedJson::write_file(*versioned, filename); !saved)
        return saved;
    if (!settled)
        return settled;
    // The disk snapshot is committed even if final platform submission fails.
    if (!prepared)
        return prepared;
    return submit_platform_();
}

Json Statistics::stat(String const& name, Json def) const {
    if (auto value = stats_.find_ref(name))
        return value->get().value;
    return def;
}

std::optional<String> Statistics::stat_type(String const& name) const {
    if (auto value = stats_.find_ref(name))
        return value->get().type;
    return {};
}

bool Statistics::achievement_unlocked(String const& name) const {
    return achievements_.contains(name);
}

void Statistics::record_event(String name, Json fields) {
    events_.emplace_back(std::move(name), std::move(fields));
}

bool Statistics::reset() {
    if (platform_) {
        auto& platform = *platform_;
        if (!platform.ready || !platform.service->status().value_or(false) ||
            !platform.service->reset())
            return false;
        if (platform.events)
            platform.events->clear();
        platform.stats.clear();
        platform.unlocks.clear();
        platform.retryUnlocksAt.reset();
        platform.needsFlush = false;
    }
    events_.clear();
    pendingChecks_.clear();
    stats_.clear();
    achievements_.clear();
    return true;
}

std::expected<void, StarException> Statistics::update() {
    if (!platform_) {
        if (events_.empty() && pendingChecks_.empty())
            return {};
        return process_local_batch_();
    }
    if (auto prepared = prepare_platform_(); !prepared)
        return prepared;
    if (auto processed = process_local_batch_(); !processed)
        return processed;
    return submit_platform_();
}

std::expected<void, StarException> Statistics::process_local_batch_() {
    for (auto remaining = events_.size(); remaining; --remaining) {
        auto& event = events_.front();
        bool enteredScript = false;
        auto processed = process_event_(event, enteredScript);
        if (processed || enteredScript) {
            if (platform_ && platform_->events)
                platform_->events->push_back(std::move(event));
            events_.pop_front();
        }
        if (!processed)
            return processed;
    }

    if (pendingChecks_.empty())
        return {};
    StringSet batch;
    batch.swap(pendingChecks_);
    for (auto it = batch.begin(); it != batch.end(); ++it) {
        bool enteredScript = false;
        auto result = check_achievement_(*it, enteredScript)
                          .and_then([&](bool met) -> std::expected<void, StarException> {
                              if (met)
                                  return unlock_achievement_(*it);
                              return {};
                          });
        if (!result) {
            // Never replay a Lua init/check/uninit with possibly committed side effects.
            if (enteredScript)
                ++it;
            pendingChecks_.insert(it, batch.end());
            return result;
        }
    }
    return {};
}

std::expected<Statistics::Stat, StarException> Statistics::Stat::from_json(Json const& json) {
    auto type = json.get<String>("type");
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

std::expected<void, StarException> Statistics::process_event_(Event const& event,
                                                              bool& enteredScript) {
    if (root_.logger().loggable(LogLevel::Debug)) {
        auto text = event.fields.repr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        if (auto logged = root_.logger().debug("Event {} {}", event.name, *text); !logged)
            return std::unexpected(std::move(logged.error()));
    }
    auto database = root_.content().get<StatisticsDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto definition = (*database)->event(event.name);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    if (!*definition)
        return {};
    LuaBaseComponent script(root_);
    if (auto prepared = prepare_script_(script, (*definition)->scripts, (*definition)->config);
        !prepared)
        return prepared;
    enteredScript = true;
    auto result = invoke_script(script, [&] {
        return script.invoke<LuaValue>("event", event.name, event.fields);
    });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> Statistics::set_stat_(String const& name, String type,
                                                         Json value) {
    if (root_.logger().loggable(LogLevel::Debug)) {
        auto text = value.repr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        if (auto logged = root_.logger().debug("Stat {} ({}) : {}", name, type, *text); !logged)
            return std::unexpected(std::move(logged.error()));
    }
    auto database = root_.content().get<StatisticsDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    stats_[name] = Stat{std::move(type), std::move(value)};
    pendingChecks_.insert_range((*database)->achievements_for_stat(name));
    if (platform_ && platform_->ready)
        platform_->stats.add(name);
    return {};
}

std::expected<void, StarException> Statistics::unlock_achievement_(String const& name) {
    if (!achievements_.add(name))
        return {};
    if (platform_ && platform_->ready && !platform_->rejectedUnlocks.contains(name)) {
        platform_->unlocks.add(name);
        platform_->retryUnlocksAt.reset();
    }
    return root_.logger().debug("Achievement get {}", name);
}

std::expected<bool, StarException> Statistics::check_achievement_(String const& name,
                                                                  bool& enteredScript) {
    for (String const& active : activeChecks_)
        if (active == name)
            return false;
    auto database = root_.content().get<StatisticsDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto achievement = (*database)->achievement(name);
    if (!achievement)
        return std::unexpected(std::move(achievement.error()));
    if (!*achievement)
        return std::unexpected(StarException::format("Unknown achievement '{}'", name));
    if (achievement_unlocked(name))
        return true;
    LuaBaseComponent script(root_);
    if (auto prepared = prepare_script_(script, (*achievement)->scripts, (*achievement)->config);
        !prepared)
        return std::unexpected(std::move(prepared.error()));
    activeChecks_.emplace_back(std::cref(name));
    auto pop = make_scope_exit([&] { activeChecks_.pop_back(); });
    enteredScript = true;
    auto result = invoke_script(script, [&] { return script.invoke<bool>("check", name); });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return *result && **result;
}

std::expected<void, StarException> Statistics::read_statistics_() {
    auto database = root_.content().get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto loaded = [&]() -> std::expected<void, StarException> {
        String filename = File::relative_to(storageDirectory_, "statistics");
        auto exists = File::exists(filename);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (!*exists)
            return {};
        auto versioned = VersionedJson::read_file(filename);
        if (!versioned)
            return std::unexpected(std::move(versioned.error()));
        auto storage = (*database)->load_versioned_json(*versioned, "Statistics");
        if (!storage)
            return std::unexpected(std::move(storage.error()));
        auto stats = storage->get("stats", JsonObject{});
        if (!stats)
            return std::unexpected(std::move(stats.error()));
        auto entries = stats->object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        StringMap<Stat> parsedStats;
        parsedStats.reserve(entries->get().size());
        for (auto const& [key, entry] : entries->get()) {
            auto stat = Stat::from_json(entry);
            if (!stat)
                return std::unexpected(std::move(stat.error()));
            parsedStats.try_emplace(key, std::move(*stat));
        }
        auto names = storage->get("achievements", JsonArray{});
        if (!names)
            return std::unexpected(std::move(names.error()));
        auto achievements = names->as<StringSet>();
        if (!achievements)
            return std::unexpected(std::move(achievements.error()));
        stats_ = std::move(parsedStats);
        achievements_ = std::move(*achievements);
        return {};
    }();
    if (!loaded)
        return root_.logger()
            .warn_exception("Error loading local player statistics file, resetting",
                            ExceptionDiagnostic(loaded.error()));
    return {};
}

std::expected<void, StarException> Statistics::prepare_platform_() {
    if (!platform_)
        return {};
    auto& platform = *platform_;
    auto status = platform.service->status();
    if (!status) {
        platform_.reset();
        return root_.logger().error_exception("Statistics platform service error",
                                              ExceptionDiagnostic(status.error()));
    }
    // On an idle tick observe asynchronous errors, but don't change readiness.
    if (platform.ready && events_.empty() && pendingChecks_.empty() &&
        (!platform.events || platform.events->empty()) && platform.stats.empty() &&
        platform.unlocks.empty() && !platform.needsFlush)
        return {};
    if (!*status) {
        platform.ready = false;
        return {};
    }
    if (!platform.ready) {
        // Achievements merge both ways. Local stats are authoritative: the
        // platform may only track a subset, so never import its counters.
        auto remote = platform.service->achievements_unlocked();
        platform.unlocks.clear();
        platform.retryUnlocksAt.reset();
        for (auto const& name : achievements_)
            if (!remote.contains(name) && !platform.rejectedUnlocks.contains(name))
                platform.unlocks.add(name);
        achievements_.insert_range(remote);
        for (auto const& [name, value] : stats_)
            platform.stats.add(name);
        platform.ready = true;
    }
    return {};
}

std::expected<void, StarException> Statistics::submit_platform_() {
    if (!platform_ || !platform_->ready)
        return {};
    auto& platform = *platform_;
    while (platform.events && !platform.events->empty()) {
        auto const& event = platform.events->front();
        platform.needsFlush |= platform.service->report_event(event.name, event.fields);
        platform.events->pop_front();
    }
    for (auto it = platform.stats.begin(); it != platform.stats.end();) {
        auto const& stat = stats_.find(*it)->second;
        auto stored = platform.service->set_stat(*it, stat.type, stat.value);
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        platform.needsFlush |= *stored;
        it = platform.stats.erase(it);  // false: stat not supported by the service
    }
    if (!platform.unlocks.empty() &&
        (!platform.retryUnlocksAt ||
         std::chrono::steady_clock::now() >= *platform.retryUnlocksAt)) {
        for (auto it = platform.unlocks.begin(); it != platform.unlocks.end();) {
            auto result = platform.service->unlock_achievement(*it);
            if (!result)
                return std::unexpected(std::move(result.error()));
            switch (*result) {
                case StatisticsService::UnlockResult::Accepted:
                    platform.needsFlush = true;
                    it = platform.unlocks.erase(it);
                    break;
                case StatisticsService::UnlockResult::Retry:
                    ++it;
                    break;
                case StatisticsService::UnlockResult::Rejected:
                    platform.rejectedUnlocks.add(*it);
                    it = platform.unlocks.erase(it);
                    break;
            }
        }
        // Retry transient failures once next tick, then back off.
        // New unlocks are never delayed.
        if (platform.unlocks.empty())
            platform.retryUnlocksAt.reset();
        else if (platform.retryUnlocksAt)
            platform.retryUnlocksAt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        else
            platform.retryUnlocksAt = std::chrono::steady_clock::time_point::min();
    }
    if (platform.needsFlush) {
        if (auto flushed = platform.service->flush(); !flushed)
            return flushed;
        platform.needsFlush = false;
    }
    return {};
}

std::expected<LuaCallbacks, StarException> Statistics::make_statistics_callbacks_() {
    LuaCallbacks callbacks;

    if (auto result = callbacks.register_callback_with_signature<
                      std::expected<void, StarException>, String, String,
                      Json>("setStat",
                            [this](String const& name, String type, Json value) {
                                return set_stat_(name, std::move(type), std::move(value));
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
                                  bool enteredScript = false;
                                  return check_achievement_(name, enteredScript);
                              });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<std::expected<void, StarException>,
                                                       String>("unlockAchievement",
                                                               [this](String const& name) {
                                                                   return unlock_achievement_(name);
                                                               });
        !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

std::expected<void, StarException> Statistics::prepare_script_(LuaBaseComponent& script,
                                                               StringList const& scripts,
                                                               Json const& config) {
    if (!scriptRuntime_) {
        auto root = LuaRoot::create(root_);
        if (!root)
            return std::unexpected(std::move(root.error()));
        auto callbacks = make_statistics_callbacks_();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        scriptRuntime_.emplace(std::move(*root), std::move(*callbacks));
    }
    if (auto result = script.set_lua_root(scriptRuntime_->root); !result)
        return result;
    if (auto result = script.set_scripts(scripts); !result)
        return std::unexpected(std::move(result.error()));
    auto configCallbacks = lua_bindings::make_config_callbacks(
        [config](String const& name, Json const& def) { return config.query(name, def); });
    if (!configCallbacks)
        return std::unexpected(std::move(configCallbacks.error()));
    if (auto result = script.add_callbacks("config", std::move(*configCallbacks)); !result)
        return result;
    return script.add_callbacks("statistics", scriptRuntime_->callbacks);
}

}  // namespace Star
