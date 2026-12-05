import std;
import star.json;
import star.json_extra;
import star.list;
import star.rpc_promise;
import star.string;
import star.thread;
import star.lua;
import star.logging;
import star.output_proxy;
import star.game_types;
import star.message_types;
import star.format;
import star.scriptable_thread;
import star.lua_root;
import star.lua_converters;
import star.lua_components;
import star.root;
import star.tick_rate_monitor;
import star.config_lua_bindings;

namespace Star {

ScriptableThread::ScriptableThread(Json parameters, String name, LuaBaseComponent& parent)
    : Thread("ScriptableThread: " + name),
      parameters_(std::move(parameters)),
      name_(std::move(name)),
      logMapped_(true),
      timestep_(1.0f / 60.0f),
      pause_(false),
      errorOccurred_(false),
      shouldExpire_(false),
      parent_(parent) {}

std::expected<std::shared_ptr<ScriptableThread>, StarException>
ScriptableThread::create(Json parameters, LuaBaseComponent& parent) {
    auto name = parameters.get_string("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto thread = std::shared_ptr<ScriptableThread>(
        new ScriptableThread(std::move(parameters), std::move(*name), parent));
    auto root = LuaRoot::create(parent.root());
    if (!root)
        return std::unexpected(std::move(root.error()));
    thread->luaRoot_ = std::move(*root);
    auto pause = thread->parameters_.get_float("luaGcPause", 1.2f);
    if (!pause)
        return std::unexpected(std::move(pause.error()));
    auto step = thread->parameters_.get_float("luaGcStepMultiplier", 1.2f);
    if (!step)
        return std::unexpected(std::move(step.error()));
    thread->luaRoot_->tune_auto_garbage_collection(*pause, *step);
    auto logMapped = thread->parameters_.get_bool("logMapped", true);
    if (!logMapped)
        return std::unexpected(std::move(logMapped.error()));
    thread->logMapped_ = *logMapped;
    auto tickRate = thread->parameters_.get_float("tickRate", 60.0f);
    if (!tickRate)
        return std::unexpected(std::move(tickRate.error()));
    if (!valid_tick_interval(*tickRate))
        return std::unexpected(StarException("Invalid script tick rate"));
    thread->timestep_ = 1.0f / *tickRate;
    auto limit = thread->parameters_.opt_uint("instructionLimit");
    if (!limit)
        return std::unexpected(std::move(limit.error()));
    if (*limit)
        thread->luaRoot_->lua_engine().set_instruction_limit(**limit);
    auto callbacks = thread->make_thread_callbacks_();
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    thread->luaRoot_->add_callbacks("thread", *callbacks);
    auto configCallbacks = lua_bindings::make_config_callbacks(
        [owner = std::ref(*thread)](String const& name, Json const& def) {
            return owner.get().config_value_(name, def);
        });
    if (!configCallbacks)
        return std::unexpected(std::move(configCallbacks.error()));
    thread->luaRoot_->add_callbacks("config", *configCallbacks);
    return thread;
}

ScriptableThread::~ScriptableThread() {
    if (auto result = stop(); !result)
        EmergencyLog::error("Error stopping ScriptableThread: {}",
                            Star::output_exception(result.error(), true));
    scriptContexts_.clear();
}

std::expected<void, StarException> ScriptableThread::add_callbacks(String const& group,
                                                                   LuaCallbacks const& callbacks) {
    if (threadCallbacks_.contains(group))
        return {};
    List<std::shared_ptr<ScriptComponent>> changed;
    for (auto const& p : scriptContexts_) {
        auto result = p.second->add_callbacks(group, callbacks);
        if (result) {
            result = p.second->add_thread_callbacks(group, callbacks);
            if (!result) {
                if (auto rollback = p.second->remove_callbacks(group); !rollback)
                    EmergencyLog::error("Error rolling back script thread callbacks: {}",
                                        Star::output_exception(rollback.error(), true));
            }
        }
        if (!result) {
            for (auto const& component : changed) {
                if (auto rollback = component->remove_callbacks(group); !rollback)
                    EmergencyLog::error("Error rolling back script thread callbacks: {}",
                                        Star::output_exception(rollback.error(), true));
                if (auto rollback = component->remove_thread_callbacks(group); !rollback)
                    EmergencyLog::error("Error rolling back nested thread callbacks: {}",
                                        Star::output_exception(rollback.error(), true));
            }
            return std::unexpected(std::move(result.error()));
        }
        changed.push_back(p.second);
    }
    threadCallbacks_.insert(group, callbacks);
    return {};
}

std::expected<void, StarException> ScriptableThread::remove_callbacks(String const& group) {
    auto callbacks = threadCallbacks_.find_ref(group);
    if (!callbacks)
        return {};
    struct RemovedCallbacks {
        std::shared_ptr<ScriptComponent> component;
        bool callbacks;
        bool threadCallbacks;
    };
    List<RemovedCallbacks> changed;
    auto rollback = [&](StarException error) -> std::expected<void, StarException> {
        for (auto const& removed : changed) {
            if (removed.callbacks) {
                if (auto restored = removed.component->add_callbacks(group, callbacks->get());
                    !restored)
                    error =
                        restored.error().with_related(error,
                                                      "Original script callback removal failure");
            }
            if (removed.threadCallbacks) {
                if (auto restored =
                        removed.component->add_thread_callbacks(group, callbacks->get());
                    !restored)
                    error =
                        restored.error().with_related(error,
                                                      "Original script callback removal failure");
            }
        }
        return std::unexpected(std::move(error));
    };
    for (auto const& p : scriptContexts_) {
        auto removed = p.second->remove_callbacks(group);
        if (!removed)
            return rollback(std::move(removed.error()));
        changed.push_back({.component = p.second, .callbacks = *removed, .threadCallbacks = false});
        auto removedThread = p.second->remove_thread_callbacks(group);
        if (!removedThread)
            return rollback(std::move(removedThread.error()));
        changed.back().threadCallbacks = *removedThread;
    }
    threadCallbacks_.remove(group);
    return {};
}

std::expected<bool, StarException> ScriptableThread::start() {
    if (!is_joined())
        return false;
    {
        std::scoped_lock locks(messageMutex_, sleepMutex_);
        if (stopSource_.stop_requested())
            stopSource_ = std::stop_source{};
        errorOccurred_ = false;
        shouldExpire_ = false;
    }
    auto started = Thread::start();
    if (!started) {
        request_stop_();
        errorOccurred_ = true;
        if (auto stopped = stop(); !stopped)
            started.error() = started.error().with_related(stopped.error(),
                                                           "Error settling failed worker startup");
        shouldExpire_.store(true, std::memory_order_release);
    }
    return started;
}

void ScriptableThread::request_stop_() {
    {
        std::lock_guard lock(sleepMutex_);
        stopSource_.request_stop();
    }
    stopped_.notify_one();
}

std::expected<void, StarException> ScriptableThread::stop() {
    request_stop_();
    auto joined = Thread::join();
    List<Message> messages;
    {
        std::unique_lock locker(messageMutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        messages = std::move(messages_);
    }
    std::optional<StarException> error;
    if (!joined)
        error = std::move(joined.error());
    for (auto& message : messages) {
        auto settled = errorOccurred_
                           ? message.promise.fail("Thread failed")
                           : message.promise.cancel("Thread is stopped").transform([](bool) {});
        if (auto failed = std::move(settled); !failed) {
            if (!error)
                error = std::move(failed.error());
            else
                EmergencyLog::error("Error failing stopped thread message: {}",
                                    Star::output_exception(failed.error(), true));
        }
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void ScriptableThread::set_pause(bool pause) {
    pause_ = pause;
}
bool ScriptableThread::error_occurred() {
    return errorOccurred_;
}
bool ScriptableThread::should_expire() {
    return shouldExpire_.load(std::memory_order_acquire);
}

std::expected<void, StarException> ScriptableThread::pass_message(Message&& message) {
    std::unique_lock locker(messageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (errorOccurred_)
        return message.promise.fail("Thread failed");
    if (stopSource_.stop_requested() || shouldExpire_)
        return message.promise.cancel("Thread is stopped").transform([](bool) {});
    messages_.push_back(std::move(message));
    return {};
}

std::expected<void, StarException> ScriptableThread::run() {
    auto stopToken = stopSource_.get_token();
    auto result = [&]() -> std::expected<void, StarException> {
        auto scripts = parameters_.get_object("scripts");
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        for (auto const& p : *scripts) {
            auto component = std::make_shared<ScriptComponent>(luaRoot_->root());
            if (auto set = component->set_lua_root(luaRoot_); !set)
                return std::unexpected(std::move(set.error()));
            auto array = p.second.to_array();
            if (!array)
                return std::unexpected(std::move(array.error()));
            auto paths = json_to_string_list(*array);
            if (!paths)
                return std::unexpected(std::move(paths.error()));
            if (auto set = component->set_scripts(std::move(*paths)); !set)
                return std::unexpected(std::move(set.error()));
            for (auto const& callbacks : threadCallbacks_) {
                if (auto added = component->add_callbacks(callbacks.first, callbacks.second);
                    !added)
                    return std::unexpected(std::move(added.error()));
                if (auto added = component->add_thread_callbacks(callbacks.first, callbacks.second);
                    !added)
                    return std::unexpected(std::move(added.error()));
            }
            scriptContexts_.set(p.first, component);
            if (auto initialized = component->init(); !initialized) {
                // The component already logged and disabled a failed script. Preserve
                // the old per-context isolation; infrastructure failures stop the thread.
                if (!initialized.error().is<LuaScriptError>())
                    return std::unexpected(std::move(initialized.error()));
            }
        }
        auto window = parameters_.get_double("updateMeasureWindow", 0.5);
        if (!window)
            return std::unexpected(std::move(window.error()));
        double initialStep = timestep_;
        if (!valid_tick_interval(initialStep) || !valid_tick_interval(*window))
            return std::unexpected(StarException("Invalid tick interval or measurement window"));
        TickRateApproacher approacher(1.0 / initialStep, *window);
        while (!stopToken.stop_requested() && !errorOccurred_) {
            if (logMapped_)
                luaRoot_->root().log_map().set(Star::format("lua_{}_update", name_),
                                               Star::format("{:4.2f}Hz", approacher.rate()));
            if (auto updated = update_(); !updated)
                return std::unexpected(std::move(updated.error()));
            double currentStep = timestep_;
            if (!valid_tick_interval(currentStep))
                return std::unexpected(
                    StarException("Invalid tick interval or measurement window"));
            approacher.set_target_rate(1.0 / currentStep);
            auto sampledRate = approacher.tick();
            std::int64_t spare = std::floor(approacher.spare_time(sampledRate) * 1000);
            if (spare > 0) {
                std::unique_lock lock(sleepMutex_);
                stopped_.wait_for(lock, std::chrono::milliseconds(spare),
                                  [&] { return stopToken.stop_requested(); });
            }
        }
        return {};
    }();
    if (!result)
        errorOccurred_ = true;
    // Always tear down all contexts and settle messages, including failed startup.
    for (auto const& p : scriptContexts_) {
        if (auto uninitialized = recover_lua_script_error(p.second->uninit()); !uninitialized) {
            if (result)
                result = std::unexpected(std::move(uninitialized.error()));
            else
                result.error() =
                    result.error().with_related(uninitialized.error(),
                                                "Error uninitializing ScriptableThread");
        }
    }
    scriptContexts_.clear();
    List<Message> messages;
    {
        std::unique_lock locker(messageMutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        request_stop_();
        messages = std::move(messages_);
    }
    for (auto& message : messages) {
        auto settled = errorOccurred_
                           ? message.promise.fail("Thread failed")
                           : message.promise.cancel("Thread is stopped").transform([](bool) {});
        if (auto failed = std::move(settled); !failed) {
            if (result)
                result = std::unexpected(std::move(failed.error()));
            else
                result.error() =
                    result.error().with_related(failed.error(),
                                                "Error settling ScriptableThread message");
        }
    }
    if (!result) {
        errorOccurred_ = true;
        if (auto logged =
                luaRoot_->root().logger().error_exception("ScriptableThread exception caught",
                                                          ExceptionDiagnostic(result.error()));
            !logged)
            result.error() = result.error().with_related(logged.error(),
                                                         "Could not log ScriptableThread failure");
        else
            // This boundary handled the failure; Thread must not log it a second time.
            result = {};
    }
    // Release-publish only after all borrowed contexts and accepted messages
    // have been retired. The parent must still join before reclaiming us.
    shouldExpire_.store(true, std::memory_order_release);
    return result;
}

MessageResponseResult ScriptableThread::receive_message_(String const& message,
                                                         JsonArray const& args) {
    for (auto const& p : scriptContexts_) {
        auto result = p.second->handle_message(message, true, args);
        if (!result) {
            if (result.error().is<LuaScriptError>())
                continue;  // The failed component logged/reset itself; try the next one.
            return std::unexpected(std::move(result.error()));
        }
        if (*result)
            return result;
    }
    return std::optional<ChainableJsonMessageResponse>{};
}

std::expected<void, StarException> ScriptableThread::update_() {
    std::optional<StarException> error;
    if (timestep_ > 0.0f && !pause_) {
        for (auto const& p : scriptContexts_) {
            if (auto updated = p.second->update(p.second->update_dt(timestep_)); !updated) {
                if (updated.error().is<LuaScriptError>())
                    continue;  // Retain the existing logged per-context recovery boundary.
                if (!error)
                    error = std::move(updated.error());
                else
                    EmergencyLog::error("Error updating ScriptableThread context: {}",
                                        Star::output_exception(updated.error(), true));
            }
        }
    }
    List<Message> messages;
    {
        std::unique_lock locker(messageMutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        messages = std::move(messages_);
    }
    for (auto& message : messages) {
        auto response = receive_message_(message.message, message.args);
        std::expected<void, StarException> settled;
        if (!response) {
            settled = message.promise.fail(Star::print_exception(response.error(), false));
            if (!error)
                error = std::move(response.error());
        } else if (!*response) {
            settled = message.promise.fail("Message not handled by thread");
        } else if (std::holds_alternative<RpcPromise<Json>>(**response)) {
            settled = message.promise.chain(std::get<RpcPromise<Json>>(**response));
        } else {
            settled = message.promise.fulfill(std::get<Json>(**response));
        }
        if (!settled) {
            if (!error)
                error = std::move(settled.error());
            else
                EmergencyLog::error("Error settling ScriptableThread message: {}",
                                    Star::output_exception(settled.error(), true));
        }
    }
    if (logMapped_)
        luaRoot_->root().log_map().set(Star::format("lua_{}_lua_mem", name_),
                                       luaRoot_->lua_memory_usage());
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<LuaCallbacks, StarException> ScriptableThread::make_thread_callbacks_() {
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("stop", [&self = *this]() { self.request_stop_(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("sendParentMessage",
                                        [&self = *this](String const& message,
                                                        LuaVariadic<Json> args) {
                                            return self.parent_.get()
                                                .thread_pass_message(self.name_, message,
                                                                     JsonArray::from(
                                                                         std::move(args)));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

std::expected<Json, StarException> ScriptableThread::config_value_(String const& name,
                                                                   Json def) const {
    return parameters_.get(name, std::move(def));
}

}  // namespace Star
