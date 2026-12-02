module;
import std;
import star.format;
import star.string;
import star.thread;
import star.lua;
import star.listener;
import star.byte_array;
import star.type_identity;

namespace Star {

class Root;

class LuaExecutionScope final : public LuaExecutionHost {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LuaExecutionScope, LuaExecutionHost>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return type_name<LuaExecutionScope>();
    }
    explicit LuaExecutionScope(Root& root) : m_root(root) {}
    Root& root() const {
        return m_root;
    }
private:
    Root& m_root;
};

[[nodiscard]] std::expected<std::reference_wrapper<Root>, StarException>
lua_execution_root(LuaEngine& engine);

// Loads and caches Lua scripts from assets, clearing the cache on root reload.
// The internal engine and all contexts require single-threaded access.
// Root is borrowed and must outlive the engine and every returned context.
class LuaRoot {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<LuaRoot>, StarException> create(Root& root);
    ~LuaRoot();
    Root& root() const;

    bool script_loaded(String const& assetPath) const;

    [[nodiscard]] std::expected<void, StarException> restart();
    [[nodiscard]] std::expected<void, StarException> shutdown();
    bool available() const {
        return bool(m_luaEngine);
    }

    // A script context can be created from the combination of several scripts,
    // the functions / data in each script will be loaded in order, so that later
    // specified scripts will overwrite previous ones.
    //
    // Top-level scripts and require share per-context load-once state. Modules
    // execute for side effects; cycles fail rather than expose partial modules.
    // Cache invalidation requires a fresh context to load any new module.
    // loadLifetime scopes entry-script async work and inherited callbacks; the host owns later execution.
    [[nodiscard]] std::expected<LuaContext, StarException>
    create_context(String const& script, std::stop_token loadLifetime = {});
    [[nodiscard]] std::expected<LuaContext, StarException>
    create_context(StringList const& scriptPaths = {}, std::stop_token loadLifetime = {});

    [[nodiscard]] std::expected<void, StarException>
    collect_garbage(std::optional<unsigned> steps = {});
    void set_auto_garbage_collection(bool autoGarbageColleciton);
    void tune_auto_garbage_collection(float pause, float stepMultiplier);
    std::size_t lua_memory_usage() const;

    std::size_t script_cache_memory_usage() const;

    void add_callbacks(String const& groupName, LuaCallbacks const& callbacks);

    LuaEngine& lua_engine() const;
    // Changes only after a replacement engine has been successfully published.
    std::uint64_t generation() const {
        return m_generation;
    }
private:
    explicit LuaRoot(Root& root);
    class ScriptCache {
    public:
        explicit ScriptCache(Root& root) : m_root(root) {}
        [[nodiscard]] std::expected<std::shared_ptr<ByteArray const>, StarException>
        script(LuaEngine& engine, String const& path, std::uint64_t revision,
               StringMap<String>& sourceDiagnostics);
        bool script_loaded(String const& path) const;
        void clear();
        std::uint64_t revision() const;
        std::size_t memory_usage() const;
    private:
        Root& m_root;
        mutable std::mutex mutex;
        std::uint64_t m_revision = 0;
        StringMap<std::shared_ptr<ByteArray const>> scripts;
    };

    Root& m_root;
    LuaEnginePtr m_luaEngine;
    std::uint64_t m_generation = 0;
    StringMap<LuaCallbacks> m_luaCallbacks;
    std::shared_ptr<ScriptCache> m_scriptCache;
    std::shared_ptr<StringMap<String>> m_sourceDiagnostics;

    std::shared_ptr<Listener> m_root_reload_listener;
    ListenerSubscription m_root_reload_subscription;

    String m_storageDirectory;
};

}  // namespace Star

export module star.lua_root;

export namespace Star {
using ::Star::LuaRoot;
using ::Star::LuaExecutionScope;
using ::Star::lua_execution_root;
}  // namespace Star
