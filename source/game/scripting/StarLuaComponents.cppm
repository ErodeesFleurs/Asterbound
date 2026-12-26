module;
import std;
import star.optional;
import star.string;
import star.string_view;
import star.lua;
import star.format;
import star.json;
import star.periodic;
import star.logging;
import star.output_proxy;
import star.thread;
import star.content_runtime;
import star.game_types;
import star.message_types;
import star.list;
import star.rpc_promise;
import star.lua_root;
import star.lua_converters;
import star.lua_game_converters;
import star.entity;
import star.world;
import star.algorithm;

namespace Star {

struct LuaComponentExceptionTag {
    static constexpr std::string_view name() {
        return "LuaComponentException";
    }
};
using LuaComponentException = StarError<LuaComponentExceptionTag, LuaException>;

// Only failures from executing/loading Lua are recoverable by script hosts.
// Callback setup, persistence, thread cleanup and logging keep their own category.
struct LuaScriptErrorTag {
    static constexpr std::string_view name() {
        return "LuaScriptError";
    }
};
using LuaScriptError = StarError<LuaScriptErrorTag, LuaException>;

template <typename T>
[[nodiscard]] std::expected<T, StarException>
recover_lua_script_error(std::expected<T, StarException> result) {
    if (!result && result.error().template is<LuaScriptError>())
        return {};
    return result;
}

class Entity;
class Root;
class ScriptableThread;
class LuaScriptWorld;

// Sole owner of a script session, including lifecycle, execution and reloads.
// Missing entry points succeed; invoke/message failures disable the session,
// while eval failures leave it usable. Active Lua frames are never retired.
class LuaBaseComponent {
public:
    // Borrowed for the same lifetime as the world callbacks, never by child threads.
    using EntityOwner = std::optional<std::reference_wrapper<Entity const>>;
    explicit LuaBaseComponent(Root& root);
    Root& root() const;
    ContentRuntime& content() const;
    // Native callbacks capture the issuing session, not the target widget's owner.
    static std::optional<std::reference_wrapper<LuaBaseComponent>> active_component() {
        return gActiveComponent;
    }
    // Call uninit explicitly while callbacks are still valid. Destruction does
    // not invoke script entry points.
    virtual ~LuaBaseComponent();

    LuaBaseComponent(LuaBaseComponent const&) = delete;
    LuaBaseComponent& operator=(LuaBaseComponent const&) = delete;

    StringList const& scripts() const;
    [[nodiscard]] std::expected<void, StarException> set_script(String script);
    [[nodiscard]] std::expected<void, StarException> set_scripts(StringList scripts);
    [[nodiscard]] std::expected<void, StarException> add_callbacks(String groupName,
                                                                   LuaCallbacks callbacks);
    [[nodiscard]] std::expected<bool, StarException> remove_callbacks(String const& groupName);
    // Children take a snapshot at creation. No group changes while any child is unjoined.
    [[nodiscard]] std::expected<void, StarException> add_thread_callbacks(String groupName,
                                                                          LuaCallbacks callbacks);
    [[nodiscard]] std::expected<bool, StarException>
    remove_thread_callbacks(String const& groupName);

    bool auto_reinit() const;
    void set_auto_reinit(bool enabled);
    [[nodiscard]] std::expected<void, StarException> set_lua_root(std::shared_ptr<LuaRoot> luaRoot);
    std::shared_ptr<LuaRoot> const& lua_root();

    // A missing LuaRoot is the existing successful false initialization outcome.
    [[nodiscard]] std::expected<bool, StarException> init();
    // Runs an optional owner lifecycle hook before uninit, without auto-reloading.
    [[nodiscard]] std::expected<void, StarException> uninit(String const& beforeUninit = {});
    bool initialized() const;
    [[nodiscard]] std::expected<bool, StarException> has_method(String const& name);

    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> invoke(String const& name,
                                                                          V&&... args);
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException>
    invoke_callback(LuaFunction const& function, V&&... args);
    template <typename Ret = LuaValue>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> eval(String const& code);

    std::optional<String> const& error() const;
    std::optional<LuaContext> const& context() const;
    std::optional<LuaContext>& context();
    virtual RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                                 JsonArray const& args);
protected:
    [[nodiscard]] virtual std::expected<void, StarException> context_setup();
    [[nodiscard]] virtual std::expected<void, StarException> context_shutdown();
    [[nodiscard]] StringList take_scripts() && {
        return std::move(scripts_);
    }
    bool has_callbacks(String const& groupName) const;
    enum class ErrorPolicy { KeepContext, DisableContext };
    enum class Entry { ReadyContext, Lifecycle, Update };
    enum class Operation {
        Init,
        Uninit,
        ShutdownHook,
        Lookup,
        Invoke,
        Callback,
        Eval,
        Update,
        ThreadMessage,
        Message
    };
    template <typename Ret, typename Function>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException>
    execute(StringView name, Operation operation, ErrorPolicy policy, Function&& function,
            Entry entry = Entry::ReadyContext);
    [[nodiscard]] std::expected<void, StarException> shutdown_context(String const& beforeUninit);
    [[nodiscard]] std::expected<void, StarException> retire_context();
    [[nodiscard]] std::expected<void, StarException> finish_execution();
    [[nodiscard]] std::expected<bool, StarException> check_initialization();
    [[nodiscard]] virtual std::expected<LuaCallbacks, StarException> make_threads_callbacks();
    [[nodiscard]] std::expected<void, StarException> clean_threads();
    [[nodiscard]] std::expected<void, StarException> stop_threads();

    template <typename T>
    static std::expected<T, StarException> script_result(std::expected<T, StarException> result) {
        if (!result && result.error().template is<LuaException>() &&
            !result.error().template is<LuaScriptError>())
            return std::unexpected(LuaScriptError(ExceptionDiagnostic(result.error())));
        return result;
    }
    static StarException combine_errors(StarException primary, StarException secondary,
                                        std::string context) {
        if (primary.is<LuaScriptError>() && !secondary.is<LuaScriptError>())
            return secondary.with_related(primary, std::move(context));
        return primary.with_related(secondary, std::move(context));
    }
private:
    friend class LuaScriptStorage;
    friend class LuaScriptUpdate;
    friend class LuaScriptMessages;
    friend class LuaScriptAnimation;
    friend class LuaScriptWorld;
    static thread_local std::optional<std::reference_wrapper<LuaBaseComponent>> gActiveComponent;
    bool has_unjoined_threads_() const;
    [[nodiscard]] StarException execution_error_(StarException error, StringView name,
                                                 Operation operation) const;

    Root& root_;
    StringList scripts_;
    struct CallbackGroup {
        // Builtins keep only the session's revocation scope. Their definitions
        // are borrowed from the current LuaRoot during installation only.
        std::optional<LuaCallbacks> callbacks;
        std::stop_source scope;
    };
    [[nodiscard]] std::expected<void, StarException>
    install_callbacks_(String groupName, LuaCallbacks const& callbacks, CallbackGroup&& group);
    [[nodiscard]] std::expected<bool, StarException> init_(bool inherit);
    StringMap<CallbackGroup> callbacks_;
    StringMap<LuaCallbacks> threadCallbacks_;
    std::shared_ptr<LuaRoot> luaRoot_;
    bool autoReinit_ = true;
    std::uint64_t publication_ = 0;
    std::uint64_t rootGeneration_ = 0;
    std::optional<LuaContext> context_;
    std::stop_source callbackScope_{std::nostopstate};
    unsigned activeCalls_ = 0;
    bool initPending_ = false;
    bool shutdownPending_ = false;
    bool shuttingDown_ = false;
    std::optional<String> pendingUninit_;
    StringList pendingCallbackRemovals_;
    std::optional<std::reference_wrapper<LuaScriptWorld>> pendingWorldUninit_;
    EntityOwner entityOwner_;
    std::optional<StarException> boundaryError_;
    std::optional<String> error_;
    StringMap<std::shared_ptr<ScriptableThread>> threads_;
};

// These fixed-address feature values borrow their owning context. They do not
// own a LuaRoot and cannot be detached, copied or installed as dynamic plugins.
class LuaScriptStorage {
public:
    explicit LuaScriptStorage(LuaBaseComponent& host) : host_(host) {}
    LuaScriptStorage(LuaScriptStorage const&) = delete;
    LuaScriptStorage& operator=(LuaScriptStorage const&) = delete;
    [[nodiscard]] std::expected<JsonObject, StarException> get_script_storage() const;
    [[nodiscard]] std::expected<void, StarException> set_script_storage(JsonObject storage);
    [[nodiscard]] std::expected<void, StarException> context_setup();
    [[nodiscard]] std::expected<JsonObject, StarException> read_storage() const;
    [[nodiscard]] std::expected<void, StarException>
    finish_shutdown(std::expected<JsonObject, StarException> storage,
                    std::expected<void, StarException> shutdown);
private:
    friend class LuaStoredEntityScript;
    [[nodiscard]] JsonObject take_saved_storage_() && {
        return std::move(storage_);
    }

    LuaBaseComponent& host_;
    JsonObject storage_;
};

class LuaScriptUpdate {
public:
    // A non-due turn may still have to deliver messages, reload the session
    // or run completions. Only Sleep consumes the clock without entering Lua.
    enum class Turn { Decision, Service, Sleep };
    explicit LuaScriptUpdate(LuaBaseComponent& host);
    LuaScriptUpdate(LuaScriptUpdate const&) = delete;
    LuaScriptUpdate& operator=(LuaScriptUpdate const&) = delete;
    unsigned update_delta() const;
    float update_dt(float dt) const;
    float update_dt() const;
    void set_update_delta(unsigned delta);
    bool update_ready() const;
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update(V&&... args);
    template <std::invocable MakeArg>
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    update_with_deferred_arg(MakeArg&& makeArg);
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args);
    [[nodiscard]] std::expected<void, StarException> context_setup();
    [[nodiscard]] std::expected<void, StarException> context_shutdown();
    [[nodiscard]] static std::expected<void, StarException>
    finish_shutdown(std::expected<void, StarException> stopped,
                    std::expected<void, StarException> shutdown);
    [[nodiscard]] std::expected<void, StarException> add_threads_callbacks(LuaCallbacks& callbacks);
    // Called by the concrete host's destructor, while all callback targets live.
    void destroy();
private:
    friend class LuaActorScript;
    friend class LuaStoredEntityScript;
    [[nodiscard]] Turn begin_turn_() {
        if (updatePeriodic_.ready())
            return Turn::Decision;
        return sleep_until_due_() ? Turn::Sleep : Turn::Service;
    }
    template <typename Ret, bool deferred, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> dispatch_(V&&... args);
    template <typename Ret, bool deferred, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update_(V&&... args) {
        if (begin_turn_() == Turn::Sleep)
            return std::optional<Ret>{};
        return dispatch_<Ret, deferred>(std::forward<V>(args)...);
    }

    struct ThreadMessage {
        String originThread;
        String message;
        LuaVariadic<Json> args;
        RpcPromiseKeeper<Json> promise;
        EntityTrace trace;
        OperationScope::Context operation;
    };
    struct Completion {
        RpcPromise<Json> promise;
        LuaFunction callback;
        OperationScope::Context operation;
    };
    std::list<Completion> completions_;
    [[nodiscard]] std::expected<void, StarException> drain_completions_();
    [[nodiscard]] std::expected<void, StarException> drain_thread_messages_();
    [[nodiscard]] MessageResponseResult handle_thread_message_(ThreadMessage const& message);
    LuaBaseComponent& host_;
    Periodic updatePeriodic_;
    mutable float lastDt_;
    List<ThreadMessage> threadMessages_;
    std::atomic<bool> messagesPending_{false};
    mutable std::recursive_mutex threadMessageMutex_;
    List<ThreadMessage> take_messages_();
    bool sleep_until_due_();
    StringMap<LuaFunction> threadMessageHandlers_;
};

class LuaScriptWorld {
public:
    explicit LuaScriptWorld(LuaBaseComponent& host) : host_(host) {}
    LuaScriptWorld(LuaScriptWorld const&) = delete;
    LuaScriptWorld& operator=(LuaScriptWorld const&) = delete;
    [[nodiscard]] std::expected<void, StarException>
    init(World& world, LuaBaseComponent::EntityOwner owner,
         std::optional<std::reference_wrapper<std::uint64_t>> projectileRevision = {});
    [[nodiscard]] std::expected<void, StarException> uninit();
private:
    friend class LuaBaseComponent;
    friend class LuaStoredEntityScript;
    [[nodiscard]] std::expected<bool, StarException> defer_empty_(World& world);
    [[nodiscard]] std::expected<void, StarException> finish_shutdown_();
    LuaBaseComponent& host_;
    StringSet worldThreadCallbacks_;
    bool deferred_ = false;
};

class LuaScriptMessages {
public:
    explicit LuaScriptMessages(LuaBaseComponent& host) : host_(host) {}
    LuaScriptMessages(LuaScriptMessages const&) = delete;
    LuaScriptMessages& operator=(LuaScriptMessages const&) = delete;
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool localMessage,
                                                       JsonArray const& args = {});
    [[nodiscard]] std::expected<void, StarException> context_setup();
    void context_shutdown();
private:
    struct MessageHandler {
        LuaFunction function;
        bool passName;
        bool localOnly;
    };
    LuaBaseComponent& host_;
    StringMap<MessageHandler> messageHandlers_;
};

template <typename Ret, typename Function>
[[nodiscard]] std::expected<std::optional<Ret>, StarException>
LuaBaseComponent::execute(StringView name, Operation operation, ErrorPolicy policy,
                          Function&& function, Entry entry) {
    // The periodic dispatcher itself does not call Lua; the selected invocation,
    // callback or message inside it records the actual executing owner.
    std::optional<EntityTraceScope> owner;
    if (entityOwner_ && operation != Operation::Update && operation != Operation::Lookup)
        owner.emplace(entityOwner_->get(), operation == Operation::Message ? "message" : "lua",
                      operation == Operation::Eval ? "eval" : name.utf8());
    // Pin before checking the session: replacement, dispatch and deferred
    // teardown must agree even when a nested native callback publishes content.
    auto& runtime = content();
    auto binding = runtime.pin();
    if (context_ && publication_ != binding.snapshot().publication() && runtime.validating())
        return std::unexpected(
            execution_error_(LuaComponentException(
                                 "Cannot enter a live Lua session during content validation"),
                             name, operation));
    if (entry != Entry::Lifecycle) {
        auto ready = check_initialization();
        if (!ready)
            return std::unexpected(std::move(ready.error()));
        if (!*ready && entry == Entry::ReadyContext)
            return std::optional<Ret>{};
    }
    // Keep the original engine alive even if a lifecycle call replaces it.
    LuaEnginePtr engine = context_ ? LuaEnginePtr(context_->engine()) : LuaEnginePtr{};
    auto previousLifetime =
        engine ? engine->set_promise_lifetime(callbackScope_.get_token()) : std::stop_token{};
    auto restoreLifetime = make_scope_exit([&] {
        if (engine)
            engine->set_promise_lifetime(previousLifetime);
    });
    ++activeCalls_;
    auto previousComponent = std::exchange(gActiveComponent, std::ref(*this));
    auto restoreComponent = make_scope_exit([&] { gActiveComponent = previousComponent; });
    auto propagateFailure = [&](StarException error) {
        // Nested host failures can cross a native callback before reaching the
        // caller. Preserve their non-recoverable identity through that Lua hop.
        if (previousComponent && !error.is<LuaScriptError>() && !error.is<LuaHostError>())
            error = LuaHostError(ExceptionDiagnostic(error));
        return std::unexpected(std::move(error));
    };
    auto result = std::forward<Function>(function)();
    if (!result) {
        result.error() = execution_error_(std::move(result.error()), name, operation);
        if (!boundaryError_)
            boundaryError_ = result.error();
        if (policy == ErrorPolicy::DisableContext) {
            error_ = Star::print_exception(result.error(), false);
            shutdownPending_ = true;
        }
    }
    if (--activeCalls_ == 0) {
        if (auto finished = finish_execution(); !finished) {
            auto error = std::move(finished.error());
            if (!result) {
                error = combine_errors(std::move(error), std::move(result.error()),
                                       "Original Lua failure");
            }
            return propagateFailure(std::move(error));
        }
    }
    if (!result)
        return propagateFailure(std::move(result.error()));
    return result;
}

template <typename Ret, typename... V>
[[nodiscard]] std::expected<std::optional<Ret>, StarException>
LuaBaseComponent::invoke(String const& name, V&&... args) {
    return execute<Ret>(name, Operation::Invoke, ErrorPolicy::DisableContext, [&] {
        return script_result(
            context_->template invoke_path_if_present<Ret>(name.utf8(), std::forward<V>(args)...));
    });
}

template <typename Ret, typename... V>
[[nodiscard]] std::expected<std::optional<Ret>, StarException>
LuaBaseComponent::invoke_callback(LuaFunction const& function, V&&... args) {
    auto lifetime = callbackScope_.get_token();
    return execute<Ret>("callback", Operation::Callback, ErrorPolicy::DisableContext,
                        [&]() -> std::expected<std::optional<Ret>, StarException> {
                            // Automatic reload can retire the callback's session during entry.
                            if (lifetime.stop_requested())
                                return std::optional<Ret>{};
                            auto result = script_result(
                                function.template invoke<Ret>(std::forward<V>(args)...));
                            if (!result)
                                return std::unexpected(std::move(result.error()));
                            return std::optional<Ret>(std::move(*result));
                        });
}

template <typename Ret>
[[nodiscard]] std::expected<std::optional<Ret>, StarException>
LuaBaseComponent::eval(String const& code) {
    return execute<Ret>({}, Operation::Eval, ErrorPolicy::KeepContext,
                        [&]() -> std::expected<std::optional<Ret>, StarException> {
                            auto result = script_result(context_->template eval<Ret>(code));
                            if (!result)
                                return std::unexpected(std::move(result.error()));
                            return std::optional<Ret>(std::move(*result));
                        });
}

template <typename Ret, typename... V>
[[nodiscard]] std::expected<std::optional<Ret>, StarException>
LuaScriptUpdate::update(V&&... args) {
    return update_<Ret, false>(std::forward<V>(args)...);
}

template <std::invocable MakeArg>
[[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
LuaScriptUpdate::update_with_deferred_arg(MakeArg&& makeArg) {
    return update_<LuaValue, true>(std::forward<MakeArg>(makeArg));
}

template <typename Ret, bool deferred, typename... V>
[[nodiscard]] std::expected<std::optional<Ret>, StarException>
LuaScriptUpdate::dispatch_(V&&... args) {
    return host_.execute<Ret>(
        "update", LuaBaseComponent::Operation::Update, LuaBaseComponent::ErrorPolicy::KeepContext,
        [&]() -> std::expected<std::optional<Ret>, StarException> {
            if (messagesPending_.load(std::memory_order_acquire)) {
                if (auto drained = drain_thread_messages_(); !drained)
                    return std::unexpected(std::move(drained.error()));
            }
            if (!completions_.empty() && host_.activeCalls_ == 1) {
                if (auto drained = drain_completions_(); !drained)
                    return std::unexpected(std::move(drained.error()));
                if (host_.pendingUninit_ || host_.initPending_ || host_.shutdownPending_)
                    return std::optional<Ret>{};
            }
            if (!updatePeriodic_.tick())
                return std::optional<Ret>{};
            if (!host_.threads_.empty()) {
                if (auto cleaned = host_.clean_threads(); !cleaned)
                    return std::unexpected(std::move(cleaned.error()));
            }
            if constexpr (deferred)
                return host_.template invoke<Ret>("update", std::invoke(std::forward<V>(args)...));
            else
                return host_.template invoke<Ret>("update", std::forward<V>(args)...);
        },
        LuaBaseComponent::Entry::Update);
}

// Fireable-item contexts need world callbacks, but no periodic update queue.
class LuaWorldScript final : public LuaBaseComponent {
public:
    explicit LuaWorldScript(Root& root) : LuaBaseComponent(root), world_(*this) {}
    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityOwner owner = {}) {
        return world_.init(world, owner);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return world_.uninit();
    }
protected:
    using LuaBaseComponent::set_lua_root;
private:
    LuaScriptWorld world_;
};

// GUI scripts update without binding a world or exposing entity messages.
class LuaUpdateScript final : public LuaBaseComponent {
public:
    explicit LuaUpdateScript(Root& root)
        : LuaBaseComponent(root),
          storage_(*this),
          update_(*this) {}
    ~LuaUpdateScript() override {
        update_.destroy();
    }
    [[nodiscard]] std::expected<JsonObject, StarException> get_script_storage() const {
        return storage_.get_script_storage();
    }
    [[nodiscard]] std::expected<void, StarException> set_script_storage(JsonObject storage) {
        return storage_.set_script_storage(std::move(storage));
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update(V&&... args) {
        return update_.template update<Ret>(std::forward<V>(args)...);
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
protected:
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = storage_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = update_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        auto storage = storage_.read_storage();
        auto stopped = update_.context_shutdown();
        return storage_.finish_shutdown(std::move(storage),
                                        LuaScriptUpdate::
                                            finish_shutdown(std::move(stopped),
                                                            LuaBaseComponent::context_shutdown()));
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptStorage storage_;
    LuaScriptUpdate update_;
};

// Universe and worker-thread scripts update and handle messages without a world.
class LuaMessageScript final : public LuaBaseComponent {
public:
    explicit LuaMessageScript(Root& root)
        : LuaBaseComponent(root),
          update_(*this),
          messages_(*this) {}
    ~LuaMessageScript() override {
        update_.destroy();
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update(V&&... args) {
        return update_.template update<Ret>(std::forward<V>(args)...);
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool localMessage,
                                                       JsonArray const& args = {}) {
        return messages_.handle_message(message, localMessage, args);
    }
protected:
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = update_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = messages_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        messages_.context_shutdown();
        auto stopped = update_.context_shutdown();
        return LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                LuaBaseComponent::context_shutdown());
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptUpdate update_;
    LuaScriptMessages messages_;
};

// Container interfaces bind a world and update, without entity-message state.
class LuaWorldUpdateScript final : public LuaBaseComponent {
public:
    explicit LuaWorldUpdateScript(Root& root)
        : LuaBaseComponent(root),
          world_(*this),
          update_(*this) {}
    ~LuaWorldUpdateScript() override {
        update_.destroy();
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityOwner owner = {}) {
        return world_.init(world, owner);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return world_.uninit();
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update(V&&... args) {
        return update_.template update<Ret>(std::forward<V>(args)...);
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = update_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        auto stopped = update_.context_shutdown();
        return LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                LuaBaseComponent::context_shutdown());
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptWorld world_;
    LuaScriptUpdate update_;
};

// Transient entities handle messages without allocating persistent storage.
class LuaEntityScript final : public LuaBaseComponent {
public:
    explicit LuaEntityScript(Root& root)
        : LuaBaseComponent(root),
          world_(*this),
          update_(*this),
          messages_(*this) {}
    ~LuaEntityScript() override {
        update_.destroy();
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityOwner owner = {}) {
        return world_.init(world, owner);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return world_.uninit();
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update(V&&... args) {
        return update_.template update<Ret>(std::forward<V>(args)...);
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool localMessage,
                                                       JsonArray const& args = {}) {
        return messages_.handle_message(message, localMessage, args);
    }
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = update_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = messages_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        messages_.context_shutdown();
        auto stopped = update_.context_shutdown();
        return LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                LuaBaseComponent::context_shutdown());
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptWorld world_;
    LuaScriptUpdate update_;
    LuaScriptMessages messages_;
};

// Persistent entities snapshot storage before child-thread shutdown, then commit
// that snapshot after the producer queue has stopped and every promise is settled.
class LuaStoredEntityScript : public LuaBaseComponent {
public:
    explicit LuaStoredEntityScript(Root& root)
        : LuaBaseComponent(root),
          world_(*this),
          update_(*this),
          storage_(*this),
          messages_(*this) {}
    ~LuaStoredEntityScript() override {
        update_.destroy();
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityOwner owner = {}) {
        return world_.init(world, owner);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return world_.uninit();
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update(V&&... args) {
        if (deferred()) {
            // No producer or handler exists yet, but the first injected update
            // must observe the phase it would have had since world attachment.
            (void)update_.updatePeriodic_.tick();
            return std::optional<Ret>{};
        }
        return update_.template update<Ret>(std::forward<V>(args)...);
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
    [[nodiscard]] std::expected<JsonObject, StarException> get_script_storage() const {
        return storage_.get_script_storage();
    }
    [[nodiscard]] std::expected<void, StarException> set_script_storage(JsonObject storage) {
        return storage_.set_script_storage(std::move(storage));
    }
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool localMessage,
                                                       JsonArray const& args = {}) {
        return messages_.handle_message(message, localMessage, args);
    }
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] JsonObject take_saved_storage() && {
        return std::move(storage_).take_saved_storage_();
    }
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = update_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = storage_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = messages_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        messages_.context_shutdown();
        auto storage = storage_.read_storage();
        auto stopped = update_.context_shutdown();
        auto shutdown = LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                         LuaBaseComponent::context_shutdown());
        return storage_.finish_shutdown(std::move(storage), std::move(shutdown));
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    // Object mediates every external script call. Other users of init() need
    // immediate access to context(), including before their first eval.
    friend class Object;
    [[nodiscard]] std::expected<bool, StarException> defer_empty(World& world) {
        return world_.defer_empty_(world);
    }
    bool deferred() const {
        return world_.deferred_;
    }

    LuaScriptWorld world_;
    LuaScriptUpdate update_;
    LuaScriptStorage storage_;
    LuaScriptMessages messages_;
};

}  // namespace Star

export module star.lua_components;

export namespace Star {
using ::Star::LuaComponentExceptionTag;
using ::Star::LuaComponentException;
using ::Star::LuaScriptErrorTag;
using ::Star::LuaScriptError;
using ::Star::recover_lua_script_error;
using ::Star::LuaBaseComponent;
using ::Star::LuaScriptStorage;
using ::Star::LuaScriptUpdate;
using ::Star::LuaScriptWorld;
using ::Star::LuaScriptMessages;
using ::Star::LuaWorldScript;
using ::Star::LuaUpdateScript;
using ::Star::LuaMessageScript;
using ::Star::LuaWorldUpdateScript;
using ::Star::LuaEntityScript;
using ::Star::LuaStoredEntityScript;
}  // namespace Star
