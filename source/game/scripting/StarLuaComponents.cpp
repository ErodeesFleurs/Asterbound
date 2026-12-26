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
import star.content_runtime;
import star.generation_profile;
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
import star.entity;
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
import star.scriptable_thread;
import star.algorithm;

namespace Star {

thread_local std::optional<std::reference_wrapper<LuaBaseComponent>>
    LuaBaseComponent::gActiveComponent;

LuaBaseComponent::LuaBaseComponent(Root& root) : root_(root) {}

LuaBaseComponent::~LuaBaseComponent() {
    for (auto&& group : callbacks_)
        group.second.scope.request_stop();
    (void)callbackScope_.request_stop();
    if (auto stopped = stop_threads(); !stopped)
        EmergencyLog::error("Error stopping Lua component threads: {}",
                            Star::output_exception(stopped.error(), true));
    threads_.clear();
}

Root& LuaBaseComponent::root() const {
    return root_;
}

ContentRuntime& LuaBaseComponent::content() const {
    return root_.content();
}

StringList const& LuaBaseComponent::scripts() const {
    return scripts_;
}

std::expected<void, StarException> LuaBaseComponent::set_script(String script) {
    return set_scripts({std::move(script)});
}

std::expected<void, StarException> LuaBaseComponent::set_scripts(StringList scripts) {
    if (initialized())
        return std::unexpected(
            LuaComponentException("Cannot call LuaBaseComponent::setScripts when initialized"));
    scripts_ = std::move(scripts);
    return {};
}

std::expected<void, StarException> LuaBaseComponent::add_callbacks(String groupName,
                                                                   LuaCallbacks callbacks) {
    if (callbacks_.contains(groupName))
        return std::unexpected(
            LuaComponentException::format("Duplicate callbacks named '{}' in LuaBaseComponent",
                                          groupName));
    CallbackGroup group{.callbacks = std::move(callbacks), .scope = {}};
    return install_callbacks_(std::move(groupName), *group.callbacks, std::move(group));
}

std::expected<void, StarException>
LuaBaseComponent::install_callbacks_(String groupName, LuaCallbacks const& callbacks,
                                     CallbackGroup&& group) {
    // Installation can run Lua metamethods; revoke escaped values on rollback or session retirement.
    auto retire = [scope = group.scope]() mutable { scope.request_stop(); };
    auto rollback = make_scope_exit([&] { retire(); });
    std::stop_callback duringInstallation(context_ ? callbackScope_.get_token() : std::stop_token{},
                                          retire);
    if (context_) {
        // Component-owned groups override inherited root/script tables.
        if (auto result = context_->remove(groupName); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = context_->set_callbacks(groupName, callbacks, group.scope.get_token());
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (group.scope.stop_requested())
        return std::unexpected(
            LuaComponentException("Lua session retired during callback installation"));
    if (!callbacks_.insert(std::move(groupName), std::move(group)).second)
        return std::unexpected(LuaComponentException("Callback group changed during installation"));
    rollback.release();
    return {};
}

std::expected<bool, StarException> LuaBaseComponent::remove_callbacks(String const& groupName) {
    auto group = callbacks_.find_ref(groupName);
    if (!group)
        return false;
    if (pendingUninit_) {
        // A host may unregister its services immediately after requesting uninit
        // from inside Lua. Keep them alive for the deferred shutdown hook.
        if (std::ranges::find(pendingCallbackRemovals_, groupName) ==
            pendingCallbackRemovals_.end())
            pendingCallbackRemovals_.push_back(groupName);
        return true;
    }
    auto scope = group->get().scope;
    if (context_) {
        if (auto result = context_->remove(groupName); !result)
            return std::unexpected(std::move(result.error()));
    }
    scope.request_stop();
    auto current = callbacks_.find_ref(groupName);
    if (current && current->get().scope.get_token() == scope.get_token())
        callbacks_.remove(groupName);
    return true;
}

bool LuaBaseComponent::has_callbacks(String const& groupName) const {
    return callbacks_.contains(groupName);
}

std::expected<void, StarException> LuaBaseComponent::add_thread_callbacks(String groupName,
                                                                          LuaCallbacks callbacks) {
    if (threadCallbacks_.contains(groupName))
        return std::unexpected(
            LuaComponentException::
                format("Duplicate thread callbacks named '{}' in LuaBaseComponent", groupName));
    if (has_unjoined_threads_())
        return std::unexpected(
            LuaComponentException("Cannot add Lua thread callbacks before all child threads join"));
    threadCallbacks_.insert(std::move(groupName), std::move(callbacks));
    return {};
}

std::expected<bool, StarException>
LuaBaseComponent::remove_thread_callbacks(String const& groupName) {
    if (!threadCallbacks_.contains(groupName))
        return false;
    if (has_unjoined_threads_())
        return std::unexpected(LuaComponentException(
            "Cannot remove Lua thread callbacks before all child threads join"));
    threadCallbacks_.remove(groupName);
    return true;
}

bool LuaBaseComponent::has_unjoined_threads_() const {
    return std::ranges::any_of(threads_,
                               [](auto const& entry) { return !entry.second->is_joined(); });
}

bool LuaBaseComponent::auto_reinit() const {
    return autoReinit_;
}

void LuaBaseComponent::set_auto_reinit(bool enabled) {
    autoReinit_ = enabled;
}

std::expected<void, StarException>
LuaBaseComponent::set_lua_root(std::shared_ptr<LuaRoot> luaRoot) {
    if (luaRoot && &luaRoot->root() != &root_)
        return std::unexpected(
            LuaComponentException("Lua component and LuaRoot must belong to the same Root"));
    if (luaRoot_ != luaRoot)
        rootGeneration_ = 0;
    luaRoot_ = std::move(luaRoot);
    return {};
}

std::shared_ptr<LuaRoot> const& LuaBaseComponent::lua_root() {
    return luaRoot_;
}

std::expected<bool, StarException> LuaBaseComponent::init() {
    return init_(true);
}

std::expected<bool, StarException> LuaBaseComponent::init_(bool inherit) {
    generation::DetailScope profile(generation::Detail::Lua);
    if (activeCalls_ != 0) {
        initPending_ = true;
        pendingUninit_.reset();
        pendingWorldUninit_.reset();
        return initialized();
    }
    auto result = execute<bool>(
        "init", Operation::Init, ErrorPolicy::DisableContext,
        [&]() -> std::expected<std::optional<bool>, StarException> {
            initPending_ = false;
            publication_ = content().publication();
            rootGeneration_ = luaRoot_ ? luaRoot_->generation() : 0;
            if (auto stopped = shutdown_context({}); !stopped)
                return std::unexpected(std::move(stopped.error()));
            // An old uninit hook can detach the world while an automatic reload is
            // retiring its context. Do not start a replacement with that world.
            if (pendingWorldUninit_ || !luaRoot_)
                return std::optional<bool>(false);
            if (!luaRoot_->available())
                return std::unexpected(
                    LuaException("Cannot create a context from a shut down Lua root"));
            callbackScope_ = std::stop_source{};
            generation::DetailScope setupProfile(generation::Detail::LuaContext);
            auto context = script_result(
                luaRoot_->create_context(scripts_, callbackScope_.get_token(), inherit));
            if (!context)
                return std::unexpected(context.error().with_context(
                    Star::format("Creating Lua context for scripts '{}'", scripts_)));
            context_ = std::move(*context);
            LuaEnginePtr engine(context_->engine());
            auto previousLifetime = engine->set_promise_lifetime(callbackScope_.get_token());
            auto restoreLifetime =
                make_scope_exit([&] { engine->set_promise_lifetime(previousLifetime); });
            setupProfile.next(generation::Detail::LuaSetup);
            if (auto setup = context_setup(); !setup)
                return std::unexpected(std::move(setup.error()));
            setupProfile.next(generation::Detail::LuaInit);
            auto invoked = invoke<LuaValue>("init");
            if (!invoked)
                return std::unexpected(std::move(invoked.error()));
            if (!*invoked)
                setupProfile.classify(generation::Detail::LuaAbsent);
            return std::optional<bool>(true);
        },
        Entry::Lifecycle);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(false) && initialized();
}

std::expected<void, StarException> LuaBaseComponent::uninit(String const& beforeUninit) {
    if (activeCalls_ != 0) {
        if (!shuttingDown_) {
            initPending_ = false;
            pendingUninit_ = beforeUninit;
        }
        return {};
    }
    auto result = execute<bool>(
        "uninit", Operation::Uninit, ErrorPolicy::KeepContext,
        [&]() -> std::expected<std::optional<bool>, StarException> {
            initPending_ = false;
            publication_ = content().publication();
            rootGeneration_ = luaRoot_ ? luaRoot_->generation() : 0;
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
    shuttingDown_ = true;
    auto finished = make_scope_exit([this] { shuttingDown_ = false; });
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
            name, Operation::ShutdownHook, ErrorPolicy::KeepContext,
            [&] { return script_result(context_->invoke_path_if_present<LuaValue>(name.utf8())); },
            Entry::Lifecycle);
        if (!result)
            remember(std::unexpected(std::move(result.error())));
    };
    if (context_) {
        if (!beforeUninit.empty())
            invokeHook(beforeUninit);
        if (!shutdownPending_)
            invokeHook("uninit");
    }
    remember(retire_context());
    error_.reset();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<bool, StarException> LuaBaseComponent::has_method(String const& name) {
    auto result =
        execute<bool>(name, Operation::Lookup, ErrorPolicy::KeepContext,
                      [&]() -> std::expected<std::optional<bool>, StarException> {
                          auto value = script_result(context_->get_path(name.utf8()));
                          if (!value)
                              return std::unexpected(std::move(value.error()));
                          return std::optional<bool>(std::holds_alternative<LuaFunction>(*value));
                      });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(false);
}

bool LuaBaseComponent::initialized() const {
    return context_.has_value();
}
std::optional<String> const& LuaBaseComponent::error() const {
    return error_;
}
std::optional<LuaContext> const& LuaBaseComponent::context() const {
    return context_;
}
std::optional<LuaContext>& LuaBaseComponent::context() {
    return context_;
}

std::expected<void, StarException> LuaBaseComponent::context_setup() {
    auto self = context_->create_table();
    if (!self)
        return std::unexpected(std::move(self.error()));
    if (auto result = context_->set_path("self", std::move(*self)); !result)
        return std::unexpected(std::move(result.error()));
    // Install explicit groups before adding missing builtins, so each callback
    // table is constructed once and inherited groups cannot mask fresh targets.
    for (auto&& p : callbacks_) {
        if (!p.second.callbacks)
            continue;
        using enum generation::Detail;
        generation::DetailScope group(generation::gDetails && p.first == "world" ? LuaWorld
                                                                                 : LuaExplicit,
                                      LuaSetup);
        p.second.scope = std::stop_source{};
        if (auto result = context_->remove(p.first); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                context_->set_callbacks(p.first, *p.second.callbacks, p.second.scope.get_token());
            !result)
            return std::unexpected(std::move(result.error()));
    }
    auto builtin = [&](String name, generation::Detail detail,
                       auto factory) -> std::expected<void, StarException> {
        if (auto previous = callbacks_.find_ref(name)) {
            if (previous->get().callbacks)
                return {};
            callbacks_.remove(name);
        }
        generation::DetailScope profile(detail, generation::Detail::LuaSetup);
        auto source = luaRoot_;
        auto callbacks = std::invoke(factory, *source);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        return install_callbacks_(std::move(name), callbacks->get(), CallbackGroup{});
    };
    if (auto result = builtin("sb", generation::Detail::LuaUtility, &LuaRoot::utility_callbacks);
        !result)
        return result;
    if (auto result = builtin("root", generation::Detail::LuaRoot, &LuaRoot::root_callbacks);
        !result)
        return result;
    if (!has_callbacks("threads")) {
        generation::DetailScope group(generation::Detail::LuaThreads, generation::Detail::LuaSetup);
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
    if (context_)
        shutdown = context_shutdown();
    for (auto&& group : callbacks_)
        group.second.scope.request_stop();
    (void)callbackScope_.request_stop();
    context_.reset();
    shutdownPending_ = false;
    auto stopped = stop_threads();
    threads_.clear();
    if (!shutdown) {
        if (!stopped)
            shutdown.error() =
                shutdown.error().with_related(stopped.error(), "Error stopping Lua threads");
        return shutdown;
    }
    return stopped;
}

StarException LuaBaseComponent::execution_error_(StarException error, StringView name,
                                                 Operation operation) const {
    auto describe = [&](std::string_view stage, std::string_view description) {
        auto context = Star::format("{} '{}'", description, name);
        if (error.diagnostic_summary()->operation.empty()) {
            auto summary = *error.diagnostic_summary();
            summary.operation = name.empty() ? std::string(description) : context;
            error = std::move(error).with_summary(std::move(summary));
        }
        if (entityOwner_ && !error.diagnostic_summary()->entity)
            error = with_entity_context(std::move(error), entityOwner_->get(), stage);
        else if (!entityOwner_)
            error = with_entity_trace(std::move(error));
        return std::move(error).with_context(std::move(context));
    };
    switch (operation) {
        case Operation::Init:
            return describe("lua.init", "Exception while initializing Lua session");
        case Operation::Uninit:
            return describe("lua.uninit", "Exception while uninitializing Lua session");
        case Operation::ShutdownHook:
            return describe("lua.uninit", "Exception while calling Lua shutdown hook");
        case Operation::Lookup:
            return describe("lua.lookup", "Exception while finding Lua method");
        case Operation::Invoke:
            return describe(name == "update" ? "lua.update"
                            : name == "init" ? "lua.init"
                                             : "lua.invoke",
                            "Exception while invoking Lua function");
        case Operation::Callback:
            return describe("lua.callback", "Exception while invoking Lua callback");
        case Operation::Eval:
            return describe("lua.eval", "Exception while evaluating Lua");
        case Operation::Update:
            return describe("lua.update", "Exception while updating Lua session");
        case Operation::ThreadMessage:
            return describe("lua.threadMessage",
                            "Exception while invoking Lua thread message handler");
        case Operation::Message:
            return describe("lua.message", "Exception while invoking Lua message handler");
    }
    std::unreachable();
}

std::expected<void, StarException> LuaBaseComponent::finish_execution() {
    // Teardown callbacks may reenter, but cannot recursively finish the boundary.
    ++activeCalls_;
    auto finished = make_scope_exit([this] { --activeCalls_; });
    std::expected<void, StarException> cleanup;
    if (pendingUninit_) {
        auto hook = std::move(*pendingUninit_);
        pendingUninit_.reset();
        cleanup = shutdown_context(hook);
    } else if (shutdownPending_) {
        shuttingDown_ = true;
        cleanup = retire_context();
        shuttingDown_ = false;
    }
    bool const detach = pendingWorldUninit_.has_value();
    if (detach) {
        auto& world = pendingWorldUninit_->get();
        pendingWorldUninit_.reset();
        auto detached = world.finish_shutdown_();
        if (!detached)
            cleanup = cleanup ? std::move(detached)
                              : std::unexpected(combine_errors(std::move(detached.error()),
                                                               std::move(cleanup.error()),
                                                               "Earlier Lua shutdown failure"));
    }
    for (auto const& group : pendingCallbackRemovals_) {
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
    pendingCallbackRemovals_.clear();
    if (!cleanup) {
        if (entityOwner_ && !cleanup.error().diagnostic_summary()->entity)
            cleanup.error() =
                with_entity_context(std::move(cleanup.error()), entityOwner_->get(), "lua.cleanup");
        if (!boundaryError_)
            boundaryError_ = cleanup.error();
    }
    // Automatic context replacement keeps its owner. Only a completed world
    // detach ends the borrow, after any deferred hooks have reported failures.
    if (detach)
        entityOwner_.reset();
    auto error = std::move(boundaryError_);
    boundaryError_.reset();
    if (error) {
        if (auto logged =
                root_.logger().error_exception("Lua session failure", ExceptionDiagnostic(*error));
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
    if (activeCalls_ != 0)
        return initialized() && !shutdownPending_;
    bool reloaded = autoReinit_ && publication_ != content().publication();
    bool replaced = luaRoot_ && rootGeneration_ != luaRoot_->generation();
    if (initPending_ || ((initialized() || error()) && (reloaded || replaced)))
        return init();
    return initialized();
}

std::expected<void, StarException> LuaBaseComponent::clean_threads() {
    StringList expired;
    for (auto const& p : threads_) {
        if (p.second->should_expire())
            expired.push_back(p.first);
    }
    std::optional<StarException> error;
    for (auto const& name : expired) {
        // Recyclable is published by the worker only after teardown; still join
        // before releasing the parent's last owning reference.
        auto thread = threads_.try_extract_value(name);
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
    for (auto const& p : threads_) {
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
                                       if (self.content().validating())
                                           return std::unexpected(
                                               LuaComponentException("Cannot create a Lua thread "
                                                                     "during content validation"));
                                       if (auto cleaned = self.clean_threads(); !cleaned)
                                           return std::unexpected(std::move(cleaned.error()));
                                       auto name =
                                           parameters.get<String>("name",
                                                                  Uuid(self.root_.random()).hex());
                                       if (!name)
                                           return std::unexpected(std::move(name.error()));
                                       if (auto old = self.threads_.find_ref(*name)) {
                                           if (auto stopped = old->get()->stop(); !stopped)
                                               return std::unexpected(std::move(stopped.error()));
                                           self.threads_.remove(*name);
                                       }
                                       auto named = parameters.set("name", *name);
                                       if (!named)
                                           return std::unexpected(std::move(named.error()));
                                       auto thread =
                                           ScriptableThread::create(std::move(*named), self,
                                                                    self.threadCallbacks_);
                                       if (!thread)
                                           return std::unexpected(std::move(thread.error()));
                                       (*thread)->set_pause(false);
                                       if (auto started = (*thread)->start(); !started)
                                           return std::unexpected(std::move(started.error()));
                                       self.threads_.set(*name, std::move(*thread));
                                       return std::move(*name);
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setPause",
                                                  [&self = *this](String const& name, bool paused) {
                                                      if (auto thread =
                                                              self.threads_.find_ref(name))
                                                          thread->get()->set_pause(paused);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("stop",
                                        [&self = *this](String const& name)
                                            -> std::expected<void, StarException> {
                                            if (auto thread = self.threads_.find_ref(name)) {
                                                if (auto stopped = thread->get()->stop(); !stopped)
                                                    return std::unexpected(
                                                        std::move(stopped.error()));
                                                self.threads_.remove(name);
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
                                            auto thread = self.threads_.find_ref(name);
                                            if (!thread)
                                                return RpcPromise<Json>::make_failed(
                                                    "Thread does not exist");
                                            if (thread->get()->should_expire())
                                                return RpcPromise<Json>::make_failed(
                                                    "Thread is stopped");
                                            EntityTraceScope worker("thread", name.utf8());
                                            EntityTraceScope request("sendMessage", message.utf8());
                                            auto pair = RpcPromise<Json>::make_pair();
                                            pair.first.set_trigger_trace(capture_entity_trace());
                                            if (auto passed = thread->get()->pass_message(
                                                    {.message = message,
                                                     .args = JsonArray::from(std::move(args)),
                                                     .promise = pair.second,
                                                     .trace = pair.first.trigger_trace()});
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
    if (host_.initialized())
        return host_.context()->template get_path<JsonObject>("storage");
    return storage_;
}

[[nodiscard]] std::expected<void, StarException>
LuaScriptStorage::set_script_storage(JsonObject storage) {
    if (host_.initialized())
        return host_.context()->set_path("storage", std::move(storage));
    storage_ = std::move(storage);
    return {};
}

[[nodiscard]] std::expected<void, StarException> LuaScriptStorage::context_setup() {
    return host_.context()->set_path("storage", storage_);
}

std::expected<JsonObject, StarException> LuaScriptStorage::read_storage() const {
    return host_.context()->get_path<JsonObject>("storage");
}

std::expected<void, StarException>
LuaScriptStorage::finish_shutdown(std::expected<JsonObject, StarException> storage,
                                  std::expected<void, StarException> shutdown) {
    if (storage)
        storage_ = std::move(*storage);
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
    : host_(host),
      lastDt_(host.root().timing().client_snapshot().scaled_time_step()) {}

void LuaScriptUpdate::destroy() {
    // Child threads must stop before the parent-message queue is destroyed.
    if (auto stopped = host_.stop_threads(); !stopped)
        EmergencyLog::error("Error stopping Lua component threads: {}",
                            Star::output_exception(stopped.error(), true));
    auto messages = take_messages_();
    for (auto& message : messages) {
        if (auto failed = message.promise.cancel("Lua component destroyed"); !failed)
            EmergencyLog::error("Error settling destroyed Lua component message: {}",
                                Star::output_exception(failed.error(), true));
    }
}

[[nodiscard]] std::expected<void, StarException> LuaScriptUpdate::context_setup() {
    if (!host_.has_callbacks("script")) {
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
        if (auto result = callbacks.register_callback("setUpdatePhase",
                                                      [&self = *this](unsigned phase) {
                                                          self.updatePeriodic_.set_phase(phase);
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("onCompletion",
                                            [&self = *this](RpcPromise<Json> promise,
                                                            LuaFunction callback) {
                                                EntityTraceScope registration("onCompletion");
                                                promise.set_trigger_trace(EntityTraceScope::capture(
                                                    promise.trigger_trace()));
                                                self.completions_.push_back(
                                                    {std::move(promise), std::move(callback),
                                                     OperationScope::capture()});
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        return host_.add_callbacks("script", std::move(callbacks));
    }
    return {};
}

unsigned LuaScriptUpdate::update_delta() const {
    return updatePeriodic_.step_count();
}

float LuaScriptUpdate::update_dt(float dt) const {
    lastDt_ = dt;
    return updatePeriodic_.step_count() * dt;
}

float LuaScriptUpdate::update_dt() const {
    return updatePeriodic_.step_count() * lastDt_;
}

void LuaScriptUpdate::set_update_delta(unsigned delta) {
    updatePeriodic_.set_step_count(delta);
}

bool LuaScriptUpdate::update_ready() const {
    return updatePeriodic_.ready();
}

RpcPromise<Json> LuaScriptUpdate::thread_pass_message(String const& thread, String const& message,
                                                      JsonArray const& args) {
    EntityTraceScope origin("thread", thread.utf8());
    EntityTraceScope send("sendParentMessage", message.utf8());
    auto pair = RpcPromise<Json>::make_pair();
    pair.first.set_trigger_trace(capture_entity_trace());
    std::unique_lock locker(threadMessageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    threadMessages_.push_back({.originThread = thread,
                               .message = message,
                               .args = args,
                               .promise = pair.second,
                               .trace = pair.first.trigger_trace(),
                               .operation = OperationScope::capture()});
    messagesPending_.store(true, std::memory_order_release);
    return pair.first;
}

List<LuaScriptUpdate::ThreadMessage> LuaScriptUpdate::take_messages_() {
    std::unique_lock locker(threadMessageMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    messagesPending_.store(false, std::memory_order_release);
    return std::exchange(threadMessages_, {});
}

bool LuaScriptUpdate::sleep_until_due_() {
    // Only skip a quiet, current outer session. A reload, promise or worker
    // message can change the period before this very tick consumes its phase.
    if (host_.activeCalls_ || host_.initPending_ || !host_.context_ || !completions_.empty() ||
        messagesPending_.load(std::memory_order_acquire) ||
        (host_.luaRoot_ && host_.rootGeneration_ != host_.luaRoot_->generation()) ||
        host_.publication_ != host_.content().publication())
        return false;
    (void)updatePeriodic_.tick();
    return true;
}

std::expected<void, StarException> LuaScriptUpdate::drain_completions_() {
    // Poll only the original registrations. Both lazy RPC evaluation and Lua callbacks
    // can reenter the owner and append more work or request session retirement.
    auto retiring = [&] {
        return host_.pendingUninit_ || host_.initPending_ || host_.shutdownPending_;
    };
    auto entry = completions_.begin();
    for (auto remaining = completions_.size(); remaining && !retiring(); --remaining) {
        OperationScope operation(entry->operation);
        EntityTraceScope parent(entry->promise.trigger_trace());
        auto finished = entry->promise.finished();
        if (!finished)
            return std::unexpected(with_entity_trace(std::move(finished.error())));
        if (!*finished || retiring()) {
            ++entry;
            continue;
        }
        auto ready = std::move(*entry);
        entry = completions_.erase(entry);
        if (auto invoked = host_.invoke_callback(ready.callback, ready.promise); !invoked)
            return std::unexpected(std::move(invoked.error()));
    }
    return {};
}

std::expected<void, StarException> LuaScriptUpdate::drain_thread_messages_() {
    auto messages = take_messages_();
    std::optional<StarException> error;
    for (auto& message : messages) {
        OperationScope operation(message.operation);
        EntityTraceScope parent(message.trace);
        auto settled = settle_message_response(message.promise, handle_thread_message_(message),
                                               "Message not handled", error);
        if (!settled) {
            if (error)
                error =
                    LuaBaseComponent::combine_errors(std::move(*error), std::move(settled.error()),
                                                     "Error settling Lua thread message");
            else
                error = std::move(settled.error());
        }
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

[[nodiscard]] MessageResponseResult
LuaScriptUpdate::handle_thread_message_(ThreadMessage const& message) {
    return host_.execute<
        ChainableJsonMessageResponse>(message.message, LuaBaseComponent::Operation::ThreadMessage,
                                      LuaBaseComponent::ErrorPolicy::DisableContext,
                                      [&]() -> MessageResponseResult {
                                          auto handler =
                                              threadMessageHandlers_.find_ref(message.message);
                                          if (!handler)
                                              return std::optional<ChainableJsonMessageResponse>{};
                                          // Keep the function alive if Lua removes or replaces its map entry.
                                          auto function = handler->get();
                                          auto result = host_.script_result(
                                              function.invoke<
                                                  ChainableJsonMessageResponse>(message
                                                                                    .originThread,
                                                                                message.message,
                                                                                message.args));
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
                                            if (handler)
                                                self.threadMessageHandlers_.set(std::move(message),
                                                                                std::move(
                                                                                    *handler));
                                            else
                                                self.threadMessageHandlers_.remove(message);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

[[nodiscard]] std::expected<void, StarException> LuaScriptUpdate::context_shutdown() {
    // Stop producers before draining, so child uninit cannot enqueue a late,
    // permanently pending parent message.
    auto stopped = host_.stop_threads();
    auto messages = take_messages_();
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
    completions_.clear();
    threadMessageHandlers_.clear();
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

std::expected<bool, StarException> LuaScriptWorld::defer_empty_(World& world) {
    if (!host_.scripts_.empty() || host_.initialized() || host_.content().validating())
        return false;
    auto root = world.lua_root();
    // Already populated worlds may have custom inherited capabilities. Bind
    // those eagerly rather than letting their targets change before first use.
    if (!root || &root->root() != &host_.root() || !root->available() || root->has_callbacks())
        return false;
    auto threads = world.lua_thread_callbacks();
    if (!threads)
        return std::unexpected(std::move(threads.error()));
    if (!threads->empty())
        return false;
    host_.rootGeneration_ = root->generation();
    host_.publication_ = host_.content().publication();
    host_.luaRoot_ = std::move(root);
    deferred_ = true;
    return true;
}

[[nodiscard]] std::expected<void, StarException>
LuaScriptWorld::init(World& world, LuaBaseComponent::EntityOwner owner,
                     std::optional<std::reference_wrapper<std::uint64_t>> projectileRevision) {
    auto binding = host_.content().pin();
    if (host_.initialized()) {
        if (auto result = uninit(); !result)
            return std::unexpected(std::move(result.error()));
    }
    bool const deferred = std::exchange(deferred_, false);
    if (!deferred) {
        if (auto result = host_.set_lua_root(world.lua_root()); !result)
            return std::unexpected(std::move(result.error()));
    }
    // Universe/celestial may be registered after generation. An empty session
    // must not acquire later capabilities until a real context replacement.
    bool const inherit = !deferred || host_.rootGeneration_ != host_.luaRoot_->generation() ||
                         (host_.autoReinit_ && host_.publication_ != host_.content().publication());
    // World callback factories run before the component starts creating its context.
    generation::DetailScope bindings(generation::Detail::WorldBindings);
    auto threadWorldCallbacks =
        lua_bindings::make_world_thread_callbacks(host_.root().spatial_logger(), world);
    if (!threadWorldCallbacks)
        return std::unexpected(std::move(threadWorldCallbacks.error()));
    auto worldCallbacks =
        lua_bindings::make_world_callbacks(world, *threadWorldCallbacks, projectileRevision);
    if (!worldCallbacks)
        return std::unexpected(std::move(worldCallbacks.error()));
    if (auto result = host_.add_callbacks("world", std::move(*worldCallbacks)); !result)
        return std::unexpected(std::move(result.error()));
    host_.entityOwner_ = owner;
    auto result = [&]() -> std::expected<void, StarException> {
        if (auto added = host_.add_thread_callbacks("world", std::move(*threadWorldCallbacks));
            !added)
            return std::unexpected(std::move(added.error()));
        // Child services are a snapshot from world attachment, even on reload.
        if (!deferred) {
            auto threadCallbacks = world.lua_thread_callbacks();
            if (!threadCallbacks)
                return std::unexpected(std::move(threadCallbacks.error()));
            for (auto&& p : *threadCallbacks) {
                if (auto added = host_.add_thread_callbacks(p.first, std::move(p.second)); !added)
                    return std::unexpected(std::move(added.error()));
                worldThreadCallbacks_.add(p.first);
            }
        }
        auto initialized = host_.init_(inherit);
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
    if (std::exchange(deferred_, false)) {
        host_.luaRoot_.reset();
        return {};
    }
    host_.pendingWorldUninit_ = std::ref(*this);
    return host_.uninit({});
}

[[nodiscard]] std::expected<void, StarException> LuaScriptWorld::finish_shutdown_() {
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
    remember(host_.remove_callbacks("world"));
    remember(host_.remove_thread_callbacks("world"));
    for (auto const& name : worldThreadCallbacks_)
        remember(host_.remove_thread_callbacks(name));
    worldThreadCallbacks_.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

[[nodiscard]] std::expected<void, StarException> LuaScriptMessages::context_setup() {
    if (host_.has_callbacks("message"))
        return {};
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("setHandler",
                                        [&self = *this](std::variant<String, Json> message,
                                                        std::optional<LuaFunction> handler)
                                            -> std::expected<void, StarException> {
                                            bool passName = true;
                                            bool localOnly = false;
                                            String name;
                                            if (auto config = std::get_if<Json>(&message)) {
                                                auto pass = config->get<bool>("passName", false);
                                                if (!pass)
                                                    return std::unexpected(std::move(pass.error()));
                                                auto local = config->get<bool>("localOnly", false);
                                                if (!local)
                                                    return std::unexpected(
                                                        std::move(local.error()));
                                                auto configuredName = config->get<String>("name");
                                                if (!configuredName)
                                                    return std::unexpected(
                                                        std::move(configuredName.error()));
                                                passName = *pass;
                                                localOnly = *local;
                                                name = std::move(*configuredName);
                                            } else {
                                                name = std::get<String>(std::move(message));
                                            }
                                            if (handler)
                                                self.messageHandlers_
                                                    .set(std::move(name),
                                                         MessageHandler{std::move(*handler),
                                                                        passName, localOnly});
                                            else
                                                self.messageHandlers_.remove(name);
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return host_.add_callbacks("message", std::move(callbacks));
}

[[nodiscard]] MessageResponseResult
LuaScriptMessages::handle_message(String const& message, bool local, JsonArray const& args) {
    return host_.execute<ChainableJsonMessageResponse>(
        message, LuaBaseComponent::Operation::Message,
        LuaBaseComponent::ErrorPolicy::DisableContext, [&]() -> MessageResponseResult {
            auto handler = messageHandlers_.find_ref(message);
            if (!handler || (handler->get().localOnly && !local))
                return std::optional<ChainableJsonMessageResponse>{};
            // Lua can replace/remove this handler or request a reload while it runs.
            auto [function, passName, localOnly] = handler->get();
            auto result = host_.script_result(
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
    messageHandlers_.clear();
}

}  // namespace Star
