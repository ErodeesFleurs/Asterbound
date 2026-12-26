module;
import std;
import star.format;
import star.string;
import star.thread;
import star.lua;
import star.content_runtime;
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
    explicit LuaExecutionScope(Root& root) : root_(root) {}
    Root& root() const {
        return root_;
    }
private:
    // Construct the nonmovable thread binding in place. A dormant engine
    // must not retain the generation that owns its catalog.
    struct Binding {
        explicit Binding(ContentRuntime& content) : lease(content.pin()) {}
        ContentBinding lease;
    };
    void begin_invocation_() override;
    void end_invocation_() override;

    Root& root_;
    std::optional<Binding> binding_;
};

[[nodiscard]] std::expected<std::reference_wrapper<Root>, StarException>
lua_execution_root(LuaEngine& engine);
[[nodiscard]] std::expected<std::reference_wrapper<ContentRuntime>, StarException>
lua_execution_content(LuaEngine& engine);

// Loads and caches Lua scripts for the publication bound to the current call.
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
        return bool(luaEngine_);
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
    create_context(StringList const& scriptPaths = {}, std::stop_token loadLifetime = {},
                   bool inherit = true);
    bool has_callbacks() const {
        return !luaCallbacks_.empty();
    }
    // Only the native definitions are reusable. Each component installs fresh
    // tables and closures carrying its own cancellation token.
    [[nodiscard]] std::expected<std::reference_wrapper<LuaCallbacks const>, StarException>
    utility_callbacks();
    [[nodiscard]] std::expected<std::reference_wrapper<LuaCallbacks const>, StarException>
    root_callbacks();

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
        return generation_;
    }
private:
    explicit LuaRoot(Root& root);
    class ScriptCache {
    public:
        ScriptCache(ContentRuntime& content, std::uint64_t publication)
            : content_(content),
              publication_(publication) {}
        [[nodiscard]] std::expected<std::shared_ptr<ByteArray const>, StarException>
        script(LuaEngine& engine, String const& path, std::uint64_t publication);
        String source_diagnostic(String const& path) const;
        bool current(std::uint64_t publication) const;
        bool available() const;
        std::uint64_t prepare();
        bool script_loaded(String const& path);
        void retire();
        std::size_t memory_usage();
    private:
        ContentRuntime& content_;
        std::uint64_t publication_;
        bool retired_ = false;
        StringMap<std::shared_ptr<ByteArray const>> scripts_;
        StringMap<String> sourceDiagnostics_;
    };

    Root& root_;
    LuaEnginePtr luaEngine_;
    std::uint64_t generation_ = 0;
    StringMap<LuaCallbacks> luaCallbacks_;
    std::optional<LuaCallbacks> utilityCallbacks_;
    std::optional<LuaCallbacks> rootCallbacks_;
    std::shared_ptr<ScriptCache> scriptCache_;

    String storageDirectory_;
};

}  // namespace Star

export module star.lua_root;

export namespace Star {
using ::Star::LuaRoot;
using ::Star::LuaExecutionScope;
using ::Star::lua_execution_root;
using ::Star::lua_execution_content;
}  // namespace Star
