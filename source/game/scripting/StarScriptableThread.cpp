import std;
import star.json;
import star.json_fields;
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
import star.content_runtime;
import star.lua_converters;
import star.entity;
import star.lua_components;
import star.root;
import star.tick_rate_monitor;
import star.config_lua_bindings;

namespace Star {

ScriptableThread::ScriptableThread(Json parameters, String name, LuaBaseComponent& parent,
                                   StringMap<LuaCallbacks> callbacks)
    : Thread("ScriptableThread: " + name),
      creator_(capture_entity_trace()),
      creatorOperation_(OperationScope::capture()),
      parameters_(std::move(parameters)),
      name_(std::move(name)),
      logMapped_(true),
      timestep_(1.0f / 60.0f),
      pause_(false),
      errorOccurred_(false),
      shouldExpire_(false),
      parent_(parent),
      threadCallbacks_(std::move(callbacks)) {}

std::expected<std::shared_ptr<ScriptableThread>, StarException>
ScriptableThread::create(Json parameters, LuaBaseComponent& parent,
                         StringMap<LuaCallbacks> callbacks) {
    auto name = parameters.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto thread = std::shared_ptr<ScriptableThread>(new ScriptableThread(std::move(parameters),
                                                                         std::move(*name), parent,
                                                                         std::move(callbacks)));
    auto root = LuaRoot::create(parent.root());
    if (!root)
        return std::unexpected(std::move(root.error()));
    thread->luaRoot_ = std::move(*root);
    using namespace json_fields;
    float pause, step;
    auto gc = read_fields(thread->parameters_, defaulted("luaGcPause", pause, 1.2f),
                          defaulted("luaGcStepMultiplier", step, 1.2f));
    if (!gc)
        return std::unexpected(std::move(gc.error()));
    thread->luaRoot_->tune_auto_garbage_collection(pause, step);
    float tickRate;
    auto timing = read_fields(thread->parameters_, defaulted("logMapped", thread->logMapped_, true),
                              defaulted("tickRate", tickRate, 60.0f));
    if (!timing)
        return std::unexpected(std::move(timing.error()));
    if (!valid_tick_interval(tickRate))
        return std::unexpected(StarException("Invalid script tick rate"));
    thread->timestep_ = 1.0f / tickRate;
    auto limit = thread->parameters_.opt<std::uint64_t>("instructionLimit");
    if (!limit)
        return std::unexpected(std::move(limit.error()));
    if (*limit)
        thread->luaRoot_->lua_engine().set_instruction_limit(**limit);
    auto threadCallbacks = thread->make_thread_callbacks_();
    if (!threadCallbacks)
        return std::unexpected(std::move(threadCallbacks.error()));
    thread->luaRoot_->add_callbacks("thread", *threadCallbacks);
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
    startupContent_ = luaRoot_->root().content().capture();
    auto started = Thread::start();
    if (!started || !*started)
        startupContent_.reset();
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
    if (!message.trace)
        message.trace = capture_entity_trace();
    message.operation = OperationScope::capture();
    messages_.push_back(std::move(message));
    return {};
}

std::expected<void, StarException> ScriptableThread::run() {
    OperationScope operation(creatorOperation_);
    EntityTraceScope parent(creator_);
    EntityTraceScope worker("thread", name_.utf8());
    auto stopToken = stopSource_.get_token();
    auto initialize = [&]() -> std::expected<void, StarException> {
        auto binding = startupContent_->bind();
        startupContent_.reset();
        auto scripts = parameters_.get("scripts").and_then(&Json::iterate_object);
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        for (auto const& p : *scripts) {
            auto component = std::make_shared<ScriptComponent>(luaRoot_->root());
            if (auto set = component->set_lua_root(luaRoot_); !set)
                return std::unexpected(std::move(set.error()));
            auto paths = p.second.as<StringList>();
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
        return {};
    };
    auto result = [&]() -> std::expected<void, StarException> {
        if (auto initialized = initialize(); !initialized)
            return initialized;
        auto window = parameters_.get<double>("updateMeasureWindow", 0.5);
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
    auto binding = luaRoot_->root().content().pin();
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
        result.error() = with_entity_trace(std::move(result.error()));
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
    auto binding = luaRoot_->root().content().pin();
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
        OperationScope operation(message.operation);
        EntityTraceScope parent(message.trace ? message.trace : creator_);
        EntityTraceScope worker("thread", name_.utf8());
        EntityTraceScope dispatch("threadMessage", message.message.utf8());
        auto settled = settle_message_response(message.promise,
                                               receive_message_(message.message, message.args),
                                               "Message not handled by thread", error);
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
