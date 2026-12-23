module;
import std;
import star.format;
import star.string;
import star.list;
import star.json;
import star.lua;
import star.thread;
import star.lua_root;
import star.content_runtime;
import star.entity;
import star.lua_components;
import star.game_types;
import star.message_types;
import star.rpc_promise;

namespace Star {

// Runs Lua on a separate thread. Worker failures are published through
// error_occurred and logged once after teardown and accepted-message settlement.
class ScriptableThread : public Thread {
public:
    struct Message {
        String message;
        JsonArray args;
        RpcPromiseKeeper<Json> promise;
        EntityTrace trace = {};
        OperationScope::Context operation = {};
    };

    using ScriptComponent = LuaMessageScript;

    // Callback groups are fixed when the worker is created, including for restarts.
    [[nodiscard]] static std::expected<std::shared_ptr<ScriptableThread>, StarException>
    create(Json parameters, LuaBaseComponent& parent, StringMap<LuaCallbacks> callbacks = {});
    ~ScriptableThread() override;

    [[nodiscard]] std::expected<bool, StarException> start();
    // Stops and joins the worker; closing cancels queued messages, failures fail them.
    [[nodiscard]] std::expected<void, StarException> stop();
    void set_pause(bool pause);

    // A script failure stopped the thread.
    bool error_occurred();
    // Published only after terminal teardown/message settlement. The parent
    // joins before releasing its ownership, including failed worker startup.
    bool should_expire();

    //
    [[nodiscard]] std::expected<void, StarException> pass_message(Message&& message);
protected:
    [[nodiscard]] std::expected<void, StarException> run() override;
private:
    ScriptableThread(Json parameters, String name, LuaBaseComponent& parent,
                     StringMap<LuaCallbacks> callbacks);
    void request_stop_();
    [[nodiscard]] std::expected<void, StarException> update_();
    [[nodiscard]] MessageResponseResult receive_message_(String const& message,
                                                         JsonArray const& args);

    std::mutex sleepMutex_;
    std::condition_variable stopped_;

    std::shared_ptr<LuaRoot> luaRoot_;
    std::optional<ContentSnapshot> startupContent_;
    EntityTrace creator_;
    OperationScope::Context creatorOperation_;
    StringMap<std::shared_ptr<ScriptableThread::ScriptComponent>> scriptContexts_;

    Json parameters_;
    String name_;
    // log mapping can be disabled on scriptable threads to reduce debug clutter
    bool logMapped_;

    float timestep_;

    mutable std::recursive_mutex messageMutex_;
    List<Message> messages_;

    std::stop_source stopSource_;
    std::atomic<bool> pause_;
    mutable std::atomic<bool> errorOccurred_;
    mutable std::atomic<bool> shouldExpire_;

    std::reference_wrapper<LuaBaseComponent> parent_;

    StringMap<LuaCallbacks> const threadCallbacks_;

    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_thread_callbacks_();
    [[nodiscard]] std::expected<Json, StarException> config_value_(String const& name,
                                                                   Json def) const;
};

}  // namespace Star

export module star.scriptable_thread;

export namespace Star {
using ::Star::ScriptableThread;
}
