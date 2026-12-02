import star.json;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.output_proxy;
import star.listener;
import std;
import star.string;
import star.lua;
import star.format;
import star.rpc_promise;

import star.lua_components;
import star.lua_root;
import star.lua_converters;
import star.lua_game_converters;
import star.world;
import star.world_lua_bindings;
import star.periodic;
import star.game_types;
import star.message_types;
import star.uuid;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.utility_lua_bindings;
import star.scriptable_thread;
import star.root_lua_bindings;
import star.algorithm;

namespace Star {

thread_local std::optional<std::reference_wrapper<LuaBaseComponent>>
    LuaBaseComponent::s_activeComponent;

LuaBaseComponent::LuaBaseComponent(Root& root) : m_root(root) {
    set_auto_reinit(true);
}

LuaBaseComponent::~LuaBaseComponent() {
    for (auto&& group : m_callbacks)
        group.second.scope.request_stop();
    (void)m_callbackScope.request_stop();
    if (auto stopped = stop_threads(); !stopped)
        EmergencyLog::error("Error stopping Lua component threads: {}",
                            Star::output_exception(stopped.error(), true));
    m_threads.clear();
}

Root& LuaBaseComponent::root() const {
    return m_root;
}
StringList const& LuaBaseComponent::scripts() const {
    return m_scripts;
}

std::expected<void, StarException> LuaBaseComponent::set_script(String script) {
    return set_scripts({std::move(script)});
}

std::expected<void, StarException> LuaBaseComponent::set_scripts(StringList scripts) {
    if (initialized())
        return std::unexpected(
            LuaComponentException("Cannot call LuaBaseComponent::setScripts when initialized"));
    m_scripts = std::move(scripts);
    return {};
}

std::expected<void, StarException> LuaBaseComponent::add_callbacks(String groupName,
                                                                   LuaCallbacks callbacks) {
    if (m_callbacks.contains(groupName))
        return std::unexpected(
            LuaComponentException::format("Duplicate callbacks named '{}' in LuaBaseComponent",
                                          groupName));
    CallbackGroup group{.callbacks = std::move(callbacks), .scope = {}};
    // Installation can run Lua metamethods; revoke escaped values on rollback or session retirement.
    auto retire = [scope = group.scope]() mutable { scope.request_stop(); };
    auto rollback = make_scope_exit([&] { retire(); });
    std::stop_callback duringInstallation(m_context ? m_callbackScope.get_token()
                                                    : std::stop_token{},
                                          retire);
    if (m_context) {
        // Component-owned groups override inherited root/script tables.
        if (auto result = m_context->remove(groupName); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = m_context->set_callbacks(groupName, group.callbacks.with_lifetime(
                                                                  group.scope.get_token()));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (group.scope.stop_requested())
        return std::unexpected(
            LuaComponentException("Lua session retired during callback installation"));
    if (!m_callbacks.insert(std::move(groupName), std::move(group)).second)
        return std::unexpected(LuaComponentException("Callback group changed during installation"));
    rollback.release();
    return {};
}

std::expected<bool, StarException> LuaBaseComponent::remove_callbacks(String const& groupName) {
    auto group = m_callbacks.find_ref(groupName);
    if (!group)
        return false;
    if (m_pendingUninit) {
        // A host may unregister its services immediately after requesting uninit
        // from inside Lua. Keep them alive for the deferred shutdown hook.
        if (std::ranges::find(m_pendingCallbackRemovals, groupName) ==
            m_pendingCallbackRemovals.end())
            m_pendingCallbackRemovals.push_back(groupName);
        return true;
    }
    auto scope = group->get().scope;
    if (m_context) {
        if (auto result = m_context->remove(groupName); !result)
            return std::unexpected(std::move(result.error()));
    }
    scope.request_stop();
    auto current = m_callbacks.find_ref(groupName);
    if (current && current->get().scope.get_token() == scope.get_token())
        m_callbacks.remove(groupName);
    return true;
}

bool LuaBaseComponent::has_callbacks(String const& groupName) const {
    return m_callbacks.contains(groupName);
}

std::expected<void, StarException> LuaBaseComponent::add_thread_callbacks(String groupName,
                                                                          LuaCallbacks callbacks) {
    if (m_threadCallbacks.contains(groupName))
        return std::unexpected(
            LuaComponentException::
                format("Duplicate thread callbacks named '{}' in LuaBaseComponent", groupName));
    List<std::shared_ptr<ScriptableThread>> changed;
    for (auto const& p : m_threads) {
        if (auto result = p.second->add_callbacks(groupName, callbacks); !result) {
            for (auto const& thread : changed) {
                if (auto rollback = thread->remove_callbacks(groupName); !rollback)
                    result.error() =
                        result.error().with_related(rollback.error(),
                                                    "Error rolling back thread callbacks");
            }
            return std::unexpected(std::move(result.error()));
        }
        changed.push_back(p.second);
    }
    m_threadCallbacks.insert(std::move(groupName), std::move(callbacks));
    return {};
}

std::expected<bool, StarException>
LuaBaseComponent::remove_thread_callbacks(String const& groupName) {
    auto callbacks = m_threadCallbacks.find_ref(groupName);
    if (!callbacks)
        return false;
    List<std::shared_ptr<ScriptableThread>> changed;
    for (auto const& p : m_threads) {
        if (auto removed = p.second->remove_callbacks(groupName); !removed) {
            for (auto const& thread : changed) {
                if (auto restored = thread->add_callbacks(groupName, callbacks->get()); !restored)
                    removed.error() =
                        restored.error().with_related(removed.error(),
                                                      "Original thread callback removal failure");
            }
            return std::unexpected(std::move(removed.error()));
        }
        changed.push_back(p.second);
    }
    m_threadCallbacks.remove(groupName);
    return true;
}

bool LuaBaseComponent::auto_reinit() const {
    return static_cast<bool>(m_reload_tracker);
}

void LuaBaseComponent::set_auto_reinit(bool enabled) {
    m_reload_subscription.disconnect();
    if (enabled) {
        m_reload_tracker = std::make_shared<TrackerListener>();
        m_reload_subscription = m_root.subscribe_reload(m_reload_tracker);
    } else {
        m_reload_tracker.reset();
    }
}

std::expected<void, StarException>
LuaBaseComponent::set_lua_root(std::shared_ptr<LuaRoot> luaRoot) {
    if (luaRoot && &luaRoot->root() != &m_root)
        return std::unexpected(
            LuaComponentException("Lua component and LuaRoot must belong to the same Root"));
    if (m_luaRoot != luaRoot)
        m_rootGeneration = 0;
    m_luaRoot = std::move(luaRoot);
    return {};
}

std::shared_ptr<LuaRoot> const& LuaBaseComponent::lua_root() {
    return m_luaRoot;
}

std::expected<bool, StarException> LuaBaseComponent::init() {
    if (m_activeCalls != 0) {
        m_initPending = true;
        m_pendingUninit.reset();
        m_pendingWorldUninit.reset();
        return initialized();
    }
    auto result = execute<bool>(
        "init", "Exception while initializing Lua session", ErrorPolicy::DisableContext,
        [&]() -> std::expected<std::optional<bool>, StarException> {
            m_initPending = false;
            if (m_reload_tracker)
                (void)m_reload_tracker->consume();
            m_rootGeneration = m_luaRoot ? m_luaRoot->generation() : 0;
            if (auto stopped = shutdown_context({}); !stopped)
                return std::unexpected(std::move(stopped.error()));
            // An old uninit hook can detach the world while an automatic reload is
            // retiring its context. Do not start a replacement with that world.
            if (m_pendingWorldUninit || !m_luaRoot)
                return std::optional<bool>(false);
            if (!m_luaRoot->available())
                return std::unexpected(
                    LuaException("Cannot create a context from a shut down Lua root"));
            m_callbackScope = std::stop_source{};
            auto context =
                script_result(m_luaRoot->create_context(m_scripts, m_callbackScope.get_token()));
            if (!context)
                return std::unexpected(context.error().with_context(
                    Star::format("Creating Lua context for scripts '{}'", m_scripts)));
            m_context = std::move(*context);
            LuaEnginePtr engine(m_context->engine());
            auto previousLifetime = engine->set_promise_lifetime(m_callbackScope.get_token());
            auto restoreLifetime =
                make_scope_exit([&] { engine->set_promise_lifetime(previousLifetime); });
            if (auto setup = context_setup(); !setup)
                return std::unexpected(std::move(setup.error()));
            if (auto invoked = invoke<LuaValue>("init"); !invoked)
                return std::unexpected(std::move(invoked.error()));
            return std::optional<bool>(true);
        },
        Entry::Lifecycle);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(false) && initialized();
}

std::expected<void, StarException> LuaBaseComponent::uninit(String const& beforeUninit) {
    if (m_activeCalls != 0) {
        if (!m_shuttingDown) {
            m_initPending = false;
            m_pendingUninit = beforeUninit;
        }
        return {};
    }
    auto result = execute<bool>(
        "uninit", "Exception while uninitializing Lua session", ErrorPolicy::KeepContext,
        [&]() -> std::expected<std::optional<bool>, StarException> {
            m_initPending = false;
            if (m_reload_tracker)
                (void)m_reload_tracker->consume();
            m_rootGeneration = m_luaRoot ? m_luaRoot->generation() : 0;
            if (auto stopped = shutdown_context(beforeUninit); !stopped)
                return std::unexpected(std::move(stopped.error()));
            return std::optional<bool>(true);
        },
        Entry::Lifecycle);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> LuaBaseComponent::shutdown_context(String const& beforeUninit) {
    m_shuttingDown = true;
    auto finished = make_scope_exit([this] { m_shuttingDown = false; });
    std::optional<StarException> error;
    auto remember = [&](std::expected<void, StarException> result) {
        if (!result) {
            if (!error)
                error = std::move(result.error());
            else
                error = combine_errors(std::move(*error), std::move(result.error()),
                                       "Additional Lua shutdown failure");
        }
    };
    auto invokeHook = [&](String const& name) {
        auto result = execute<LuaValue>(
            name, "Exception while calling Lua shutdown hook", ErrorPolicy::KeepContext,
            [&] { return script_result(m_context->invoke_path_if_present<LuaValue>(name.utf8())); },
            Entry::Lifecycle);
        if (!result)
            remember(std::unexpected(std::move(result.error())));
    };
    if (m_context) {
        if (!beforeUninit.empty())
            invokeHook(beforeUninit);
        if (!m_shutdownPending)
            invokeHook("uninit");
    }
    remember(retire_context());
    m_error.reset();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<bool, StarException> LuaBaseComponent::has_method(String const& name) {
    auto result =
        execute<bool>(name, "Exception while finding Lua method", ErrorPolicy::KeepContext,
                      [&]() -> std::expected<std::optional<bool>, StarException> {
                          auto value = script_result(m_context->get_path(name.utf8()));
                          if (!value)
                              return std::unexpected(std::move(value.error()));
                          return std::optional<bool>(std::holds_alternative<LuaFunction>(*value));
                      });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(false);
}

bool LuaBaseComponent::initialized() const {
    return m_context.has_value();
}
std::optional<String> const& LuaBaseComponent::error() const {
    return m_error;
}
std::optional<LuaContext> const& LuaBaseComponent::context() const {
    return m_context;
}
std::optional<LuaContext>& LuaBaseComponent::context() {
    return m_context;
}

std::expected<void, StarException> LuaBaseComponent::context_setup() {
    auto self = m_context->create_table();
    if (!self)
        return std::unexpected(std::move(self.error()));
    if (auto result = m_context->set_path("self", std::move(*self)); !result)
        return std::unexpected(std::move(result.error()));
    // Install explicit groups before adding missing builtins, so each callback
    // table is constructed once and inherited groups cannot mask fresh targets.
    for (auto&& p : m_callbacks) {
        p.second.scope = std::stop_source{};
        if (auto result = m_context->remove(p.first); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = m_context->set_callbacks(p.first, p.second.callbacks.with_lifetime(
                                                                p.second.scope.get_token()));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (!has_callbacks("sb")) {
        auto callbacks =
            lua_bindings::make_utility_callbacks(m_root.random(), m_root.logger(), m_root.logMap());
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = add_callbacks("sb", std::move(*callbacks)); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (!has_callbacks("root")) {
        auto callbacks = lua_bindings::makeRootCallbacks(m_root);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = add_callbacks("root", std::move(*callbacks)); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (!has_callbacks("threads")) {
        auto callbacks = make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = add_callbacks("threads", std::move(*callbacks)); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException> LuaBaseComponent::context_shutdown() {
    return {};
}

std::expected<void, StarException> LuaBaseComponent::retire_context() {
    std::expected<void, StarException> shutdown;
    if (m_context)
        shutdown = context_shutdown();
    for (auto&& group : m_callbacks)
        group.second.scope.request_stop();
    (void)m_callbackScope.request_stop();
    m_context.reset();
    m_shutdownPending = false;
    auto stopped = stop_threads();
    m_threads.clear();
    if (!shutdown) {
        if (!stopped)
            shutdown.error() =
                shutdown.error().with_related(stopped.error(), "Error stopping Lua threads");
        return shutdown;
    }
    return stopped;
}

std::expected<void, StarException> LuaBaseComponent::finish_execution() {
    // Teardown callbacks may reenter, but cannot recursively finish the boundary.
    ++m_activeCalls;
    auto finished = make_scope_exit([this] { --m_activeCalls; });
    std::expected<void, StarException> cleanup;
    if (m_pendingUninit) {
        auto hook = std::move(*m_pendingUninit);
        m_pendingUninit.reset();
        cleanup = shutdown_context(hook);
    } else if (m_shutdownPending) {
        m_shuttingDown = true;
        cleanup = retire_context();
        m_shuttingDown = false;
    }
    if (m_pendingWorldUninit) {
        auto& world = m_pendingWorldUninit->get();
        m_pendingWorldUninit.reset();
        auto detached = world.finish_shutdown();
        if (!detached)
            cleanup = cleanup ? std::move(detached)
                              : std::unexpected(combine_errors(std::move(detached.error()),
                                                               std::move(cleanup.error()),
                                                               "Earlier Lua shutdown failure"));
    }
    for (auto const& group : m_pendingCallbackRemovals) {
        auto removed = remove_callbacks(group);
        if (!removed) {
            if (cleanup)
                cleanup = std::unexpected(std::move(removed.error()));
            else
                cleanup = std::unexpected(
                    combine_errors(std::move(cleanup.error()), std::move(removed.error()),
                                   "Additional Lua callback cleanup failure"));
        }
    }
    m_pendingCallbackRemovals.clear();
    if (!cleanup && !m_boundaryError)
        m_boundaryError = cleanup.error();
    auto error = std::move(m_boundaryError);
    m_boundaryError.reset();
    if (error) {
        if (auto logged =
                m_root.logger().error_exception("Lua session failure", ExceptionDiagnostic(*error));
            !logged) {
            auto failure = logged.error().with_related(*error, "Original Lua session failure");
            if (!cleanup)
                failure = failure.with_related(cleanup.error(), "Lua session cleanup failure");
            return std::unexpected(std::move(failure));
        }
    }
    return cleanup;
}

std::expected<bool, StarException> LuaBaseComponent::check_initialization() {
    if (m_activeCalls != 0)
        return initialized() && !m_shutdownPending;
    bool reloaded = m_reload_tracker && m_reload_tracker->consume();
    bool replaced = m_luaRoot && m_rootGeneration != m_luaRoot->generation();
    if (m_initPending || ((initialized() || error()) && (reloaded || replaced)))
        return init();
    return initialized();
}

std::expected<void, StarException> LuaBaseComponent::clean_threads() {
    StringList expired;
    for (auto const& p : m_threads) {
        if (p.second->should_expire())
            expired.push_back(p.first);
    }
    std::optional<StarException> error;
    for (auto const& name : expired) {
        // Recyclable is published by the worker only after teardown; still join
        // before releasing the parent's last owning reference.
        auto thread = m_threads.try_extract_value(name);
        if (auto stopped = (*thread)->stop(); !stopped) {
            if (!error)
                error = std::move(stopped.error());
            else
                error = combine_errors(std::move(*error), std::move(stopped.error()),
                                       "Additional Lua thread reclamation failure");
        }
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> LuaBaseComponent::stop_threads() {
    std::optional<StarException> error;
    for (auto const& p : m_threads) {
        if (auto stopped = p.second->stop(); !stopped) {
            if (!error)
                error = std::move(stopped.error());
            else
                error = combine_errors(std::move(stopped.error()), std::move(*error),
                                       "Earlier Lua thread shutdown failure");
        }
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<LuaCallbacks, StarException> LuaBaseComponent::make_threads_callbacks() {
    LuaCallbacks callbacks;
    if (auto result =
            callbacks
                .register_callback("create",
                                   [&self = *this](
                                       Json parameters) -> std::expected<String, StarException> {
                                       if (auto cleaned = self.clean_threads(); !cleaned)
                                           return std::unexpected(std::move(cleaned.error()));
                                       auto name =
                                           parameters.get_string("name",
                                                                 Uuid(self.m_root.random()).hex());
                                       if (!name)
                                           return std::unexpected(std::move(name.error()));
                                       if (auto old = self.m_threads.find_ref(*name)) {
                                           if (auto stopped = old->get()->stop(); !stopped)
                                               return std::unexpected(std::move(stopped.error()));
                                           self.m_threads.remove(*name);
                                       }
                                       auto named = parameters.set("name", *name);
                                       if (!named)
                                           return std::unexpected(std::move(named.error()));
                                       auto thread =
                                           ScriptableThread::create(std::move(*named), self);
                                       if (!thread)
                                           return std::unexpected(std::move(thread.error()));
                                       for (auto const& p : self.m_threadCallbacks) {
                                           if (auto added =
                                                   (*thread)->add_callbacks(p.first, p.second);
                                               !added)
                                               return std::unexpected(std::move(added.error()));
                                       }
                                       (*thread)->set_pause(false);
                                       if (auto started = (*thread)->start(); !started)
                                           return std::unexpected(std::move(started.error()));
                                       self.m_threads.set(*name, std::move(*thread));
                                       return std::move(*name);
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setPause",
                                                  [&self = *this](String const& name, bool paused) {
                                                      if (auto thread =
                                                              self.m_threads.find_ref(name))
                                                          thread->get()->set_pause(paused);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("stop",
                                        [&self = *this](String const& name)
                                            -> std::expected<void, StarException> {
                                            if (auto thread = self.m_threads.find_ref(name)) {
                                                if (auto stopped = thread->get()->stop(); !stopped)
                                                    return std::unexpected(
                                                        std::move(stopped.error()));
                                                self.m_threads.remove(name);
                                            }
                                            if (auto cleaned = self.clean_threads(); !cleaned)
                                                return std::unexpected(std::move(cleaned.error()));
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("sendMessage",
                                        [&self = *this](String const& name, String const& message,
                                                        LuaVariadic<Json> args)
                                            -> std::expected<RpcPromise<Json>, StarException> {
                                            auto thread = self.m_threads.find_ref(name);
                                            if (!thread)
                                                return RpcPromise<Json>::make_failed(
                                                    "Thread does not exist");
                                            if (thread->get()->should_expire())
                                                return RpcPromise<Json>::make_failed(
                                                    "Thread is stopped");
                                            auto pair = RpcPromise<Json>::make_pair();
                                            if (auto passed = thread->get()->pass_message(
                                                    {.message = message,
                                                     .args = JsonArray::from(std::move(args)),
                                                     .promise = pair.second});
                                                !passed)
                                                return std::unexpected(std::move(passed.error()));
                                            return pair.first;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

RpcPromise<Json> LuaBaseComponent::thread_pass_message(String const&, String const&,
                                                       JsonArray const&) {
    return RpcPromise<Json>::make_failed("Lua component cannot handle messages");
}

[[nodiscard]] std::expected<JsonObject, StarException>
LuaScriptStorage::get_script_storage() const {
    if (m_host.initialized())
        return m_host.context()->template get_path<JsonObject>("storage");
    return m_storage;
}

[[nodiscard]] std::expected<void, StarException>
LuaScriptStorage::set_script_storage(JsonObject storage) {
    if (m_host.initialized())
        return m_host.context()->set_path("storage", std::move(storage));
    m_storage = std::move(storage);
    return {};
}

[[nodiscard]] std::expected<void, StarException> LuaScriptStorage::context_setup() {
    return m_host.context()->set_path("storage", m_storage);
}

std::expected<JsonObject, StarException> LuaScriptStorage::read_storage() const {
    return m_host.context()->get_path<JsonObject>("storage");
}

std::expected<void, StarException>
LuaScriptStorage::finish_shutdown(std::expected<JsonObject, StarException> storage,
                                  std::expected<void, StarException> shutdown) {
    if (storage)
        m_storage = std::move(*storage);
    else {
        if (!shutdown)
            return std::unexpected(
                storage.error().with_related(shutdown.error(),
                                             "Error shutting down Lua storage context"));
        return std::unexpected(std::move(storage.error()));
    }
    return shutdown;
}

LuaScriptUpdate::LuaScriptUpdate(LuaBaseComponent& host)
    : m_host(host),
      m_last_dt(host.root().timing().time_step * host.root().timing().time_scale) {}

void LuaScriptUpdate::destroy() {
    // Child threads must stop before the parent-message queue is destroyed.
    if (auto stopped = m_host.stop_threads(); !stopped)
        EmergencyLog::error("Error stopping Lua component threads: {}",
                            Star::output_exception(stopped.error(), true));
    List<ThreadMessage> messages;
    {
        std::unique_lock locker(m_threadMessageMutex, std::defer_lock);
        lock_with_diagnostics(locker);
        messages = std::move(m_threadMessages);
    }
    for (auto& message : messages) {
        if (auto failed = message.promise.cancel("Lua component destroyed"); !failed)
            EmergencyLog::error("Error settling destroyed Lua component message: {}",
                                Star::output_exception(failed.error(), true));
    }
}

[[nodiscard]] std::expected<void, StarException> LuaScriptUpdate::context_setup() {
    if (!m_host.has_callbacks("script")) {
        LuaCallbacks callbacks;
        if (auto result =
                callbacks.register_callback("updateDt",
                                            [&self = *this]() { return self.update_dt(); });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("setUpdateDelta",
                                                      [&self = *this](unsigned delta) {
                                                          self.set_update_delta(delta);
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        return m_host.add_callbacks("script", std::move(callbacks));
    }
    return {};
}

unsigned LuaScriptUpdate::update_delta() const {
    return m_update_periodic.step_count();
}

float LuaScriptUpdate::update_dt(float dt) const {
    m_last_dt = dt;
    return m_update_periodic.step_count() * dt;
}

float LuaScriptUpdate::update_dt() const {
    return m_update_periodic.step_count() * m_last_dt;
}

void LuaScriptUpdate::set_update_delta(unsigned delta) {
    m_update_periodic.set_step_count(delta);
}

bool LuaScriptUpdate::update_ready() const {
    return m_update_periodic.ready();
}

RpcPromise<Json> LuaScriptUpdate::thread_pass_message(String const& thread, String const& message,
                                                      JsonArray const& args) {
    auto pair = RpcPromise<Json>::make_pair();
    std::unique_lock locker(m_threadMessageMutex, std::defer_lock);
    lock_with_diagnostics(locker);
    m_threadMessages.push_back(
        {.originThread = thread, .message = message, .args = args, .promise = pair.second});
    return pair.first;
}

[[nodiscard]] MessageResponseResult
LuaScriptUpdate::handle_thread_message(ThreadMessage const& message) {
    return m_host.execute<
        ChainableJsonMessageResponse>(message.message,
                                      "Exception while invoking Lua thread message handler",
                                      LuaBaseComponent::ErrorPolicy::DisableContext,
                                      [&]() -> MessageResponseResult {
                                          auto handler =
                                              m_threadMessageHandlers.find_ref(message.message);
                                          if (!handler || !handler->get().function)
                                              return std::optional<ChainableJsonMessageResponse>{};
                                          auto function = *handler->get().function;
                                          auto result = m_host.script_result(
                                              function.invoke<
                                                  ChainableJsonMessageResponse>(message
                                                                                    .originThread,
                                                                                message.message,
                                                                                lua_unpack(
                                                                                    message.args)));
                                          if (!result)
                                              return std::unexpected(std::move(result.error()));
                                          return std::optional<ChainableJsonMessageResponse>(
                                              std::move(*result));
                                      });
}

[[nodiscard]] std::expected<void, StarException>
LuaScriptUpdate::add_threads_callbacks(LuaCallbacks& callbacks) {
    if (auto result =
            callbacks.register_callback("setMessageHandler",
                                        [&self = *this](String message,
                                                        std::optional<LuaFunction> handler) {
                                            if (handler) {
                                                ThreadMessageHandler info;
                                                info.name = message;
                                                info.function = std::move(handler);
                                                self.m_threadMessageHandlers.set(message,
                                                                                 std::move(info));
                                            } else {
                                                self.m_threadMessageHandlers.remove(message);
                                            }
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

[[nodiscard]] std::expected<void, StarException> LuaScriptUpdate::context_shutdown() {
    // Stop producers before draining, so child uninit cannot enqueue a late,
    // permanently pending parent message.
    auto stopped = m_host.stop_threads();
    List<ThreadMessage> messages;
    {
        std::unique_lock locker(m_threadMessageMutex, std::defer_lock);
        lock_with_diagnostics(locker);
        messages = std::move(m_threadMessages);
    }
    std::optional<StarException> error;
    if (!stopped)
        error = std::move(stopped.error());
    for (auto& message : messages) {
        if (auto result = message.promise.cancel("Lua component uninitialized"); !result) {
            if (!error)
                error = std::move(result.error());
            else
                error =
                    LuaBaseComponent::combine_errors(std::move(result.error()), std::move(*error),
                                                     "Earlier Lua shutdown failure");
        }
    }
    m_threadMessageHandlers.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException>
LuaScriptUpdate::finish_shutdown(std::expected<void, StarException> stopped,
                                 std::expected<void, StarException> shutdown) {
    if (!stopped) {
        if (!shutdown)
            return std::unexpected(
                LuaBaseComponent::combine_errors(std::move(stopped.error()),
                                                 std::move(shutdown.error()),
                                                 "Error shutting down Lua component"));
        return std::unexpected(std::move(stopped.error()));
    }
    return shutdown;
}

[[nodiscard]] std::expected<void, StarException> LuaScriptWorld::init(World& world) {
    if (m_host.initialized()) {
        if (auto result = uninit(); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = m_host.set_lua_root(world.luaRoot()); !result)
        return std::unexpected(std::move(result.error()));
    auto worldCallbacks = lua_bindings::makeWorldCallbacks(m_host.root(), world);
    if (!worldCallbacks)
        return std::unexpected(std::move(worldCallbacks.error()));
    if (auto result = m_host.add_callbacks("world", std::move(*worldCallbacks)); !result)
        return std::unexpected(std::move(result.error()));
    auto result = [&]() -> std::expected<void, StarException> {
        auto callbacks = lua_bindings::makeWorldThreadCallbacks(m_host.root(), world);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto added = m_host.add_thread_callbacks("world", std::move(*callbacks)); !added)
            return std::unexpected(std::move(added.error()));
        auto threadCallbacks = world.luaThreadCallbacks();
        if (!threadCallbacks)
            return std::unexpected(std::move(threadCallbacks.error()));
        for (auto const& p : *threadCallbacks) {
            if (auto added = m_host.add_thread_callbacks(p.first, p.second); !added)
                return std::unexpected(std::move(added.error()));
            m_worldThreadCallbacks.add(p.first);
        }
        auto initialized = m_host.init();
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
        return {};
    }();
    if (!result) {
        if (auto rollback = uninit(); !rollback)
            return std::unexpected(
                LuaBaseComponent::combine_errors(std::move(result.error()),
                                                 std::move(rollback.error()),
                                                 "Error rolling back Lua world component"));
    }
    return result;
}

[[nodiscard]] std::expected<void, StarException> LuaScriptWorld::uninit() {
    m_host.m_pendingWorldUninit = std::ref(*this);
    return m_host.uninit({});
}

[[nodiscard]] std::expected<void, StarException> LuaScriptWorld::finish_shutdown() {
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result) {
            if (!error)
                error = std::move(result.error());
            else
                error =
                    LuaBaseComponent::combine_errors(std::move(result.error()), std::move(*error),
                                                     "Earlier Lua world shutdown failure");
        }
    };
    remember(m_host.remove_callbacks("world"));
    remember(m_host.remove_thread_callbacks("world"));
    for (auto const& name : m_worldThreadCallbacks)
        remember(m_host.remove_thread_callbacks(name));
    m_worldThreadCallbacks.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

[[nodiscard]] std::expected<void, StarException> LuaScriptMessages::context_setup() {
    if (m_host.has_callbacks("message"))
        return {};
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("setHandler",
                                        [&self = *this](std::variant<String, Json> message,
                                                        std::optional<LuaFunction> handler)
                                            -> std::expected<void, StarException> {
                                            MessageHandler info;
                                            if (std::holds_alternative<Json>(message)) {
                                                auto const& config = std::get<Json>(message);
                                                auto passName = config.get_bool("passName", false);
                                                if (!passName)
                                                    return std::unexpected(
                                                        std::move(passName.error()));
                                                auto localOnly =
                                                    config.get_bool("localOnly", false);
                                                if (!localOnly)
                                                    return std::unexpected(
                                                        std::move(localOnly.error()));
                                                auto name = config.get_string("name");
                                                if (!name)
                                                    return std::unexpected(std::move(name.error()));
                                                info.passName = *passName;
                                                info.localOnly = *localOnly;
                                                info.name = std::move(*name);
                                            } else {
                                                info.name = std::move(std::get<String>(message));
                                            }
                                            if (handler) {
                                                info.function = std::move(handler);
                                                auto name = info.name;
                                                self.m_messageHandlers.set(name, std::move(info));
                                            } else {
                                                self.m_messageHandlers.remove(info.name);
                                            }
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return m_host.add_callbacks("message", std::move(callbacks));
}

[[nodiscard]] MessageResponseResult
LuaScriptMessages::handle_message(String const& message, bool local, JsonArray const& args) {
    return m_host.execute<ChainableJsonMessageResponse>(
        message, "Exception while invoking Lua message handler",
        LuaBaseComponent::ErrorPolicy::DisableContext, [&]() -> MessageResponseResult {
            auto handler = m_messageHandlers.find_ref(message);
            if (!handler || !handler->get().function || (handler->get().localOnly && !local))
                return std::optional<ChainableJsonMessageResponse>{};
            // Lua can replace/remove this handler or request a reload while it runs.
            auto function = *handler->get().function;
            bool localOnly = handler->get().localOnly;
            bool passName = handler->get().passName;
            auto result = m_host.script_result(
                [&]() -> std::expected<ChainableJsonMessageResponse, StarException> {
                    if (localOnly) {
                        if (passName)
                            return function.invoke<ChainableJsonMessageResponse>(message,
                                                                                 lua_unpack(args));
                        return function.invoke<ChainableJsonMessageResponse>(lua_unpack(args));
                    }
                    if (passName)
                        return function.invoke<ChainableJsonMessageResponse>(message, local,
                                                                             lua_unpack(args));
                    return function.invoke<ChainableJsonMessageResponse>(local, lua_unpack(args));
                }());
            if (!result)
                return std::unexpected(std::move(result.error()));
            return std::optional<ChainableJsonMessageResponse>(std::move(*result));
        });
}

void LuaScriptMessages::context_shutdown() {
    m_messageHandlers.clear();
}

}  // namespace Star
