import star.json_extra;
import star.algorithm;
import star.byte_array;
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
import star.time;
import star.string;
import star.set;
import star.file;
import star.lua;
import star.format;
import star.casting;

import star.lua_root;
import star.asset_source;
import star.assets;
import star.asset_dependencies;
import star.root_base;
import star.configuration;
import star.root;
import star.root_lua_bindings;
import star.utility_lua_bindings;

namespace Star {

void LuaExecutionScope::begin_invocation_() {
    binding_.emplace(root_.content());
}

void LuaExecutionScope::end_invocation_() {
    binding_.reset();
}

std::expected<std::reference_wrapper<Root>, StarException> lua_execution_root(LuaEngine& engine) {
    if (auto host = engine.execution_host()) {
        if (auto scope = as_ref<LuaExecutionScope>(host->get()))
            return std::ref(scope->get().root());
    }
    return std::unexpected(
        LuaException("Game Lua conversion requires an explicit game execution scope"));
}

std::expected<std::reference_wrapper<ContentRuntime>, StarException>
lua_execution_content(LuaEngine& engine) {
    auto root = lua_execution_root(engine);
    if (!root)
        return std::unexpected(std::move(root.error()));
    return std::ref(root->get().content());
}

LuaRoot::LuaRoot(Root& root) : root_(root), storageDirectory_(root.to_storage_path("lua")) {}

std::expected<std::shared_ptr<LuaRoot>, StarException> LuaRoot::create(Root& root) {
    auto luaRoot = std::shared_ptr<LuaRoot>(new LuaRoot(root));
    if (auto result = luaRoot->restart(); !result)
        return std::unexpected(std::move(result.error()));
    return luaRoot;
}

LuaRoot::~LuaRoot() {
    if (auto result = shutdown(); !result) {
        if (auto logged = root_.logger().error_exception("Error while shutting down Lua root",
                                                         ExceptionDiagnostic(result.error()));
            !logged)
            EmergencyLog::error("Could not log Lua root shutdown failure: {}; original failure: {}",
                                Star::output_exception(logged.error(), true),
                                Star::output_exception(result.error(), true));
    }
}

Root& LuaRoot::root() const {
    return root_;
}

bool LuaRoot::script_loaded(String const& assetPath) const {
    return scriptCache_ && scriptCache_->script_loaded(assetPath);
}

std::expected<void, StarException> LuaRoot::restart() {
    auto binding = root_.content().pin();
    if (auto result = shutdown(); !result)
        return std::unexpected(std::move(result.error()));

    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto safeScripts = (*configuration)->get("safeScripts");
    if (!safeScripts)
        return std::unexpected(std::move(safeScripts.error()));
    auto safe = safeScripts->as<bool>();
    if (!safe)
        return std::unexpected(std::move(safe.error()));
    auto engine = LuaEngine::create(*safe);
    if (!engine)
        return std::unexpected(std::move(engine.error()));
    (*engine)->set_execution_host(std::make_unique<LuaExecutionScope>(root_));
    auto cache = std::make_shared<ScriptCache>(root_.content(), binding.snapshot().publication());
    (*engine)->set_source_resolver(
        [cache](String const& source) -> std::expected<String, StarException> {
            return cache->source_diagnostic(source);
        });
    (*engine)->set_image_resolver(
        [&content = root_.content()](
            String const& path) -> std::expected<std::shared_ptr<Image const>, StarException> {
            auto assets = content.get<Assets>();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            return (*assets)->image(path);
        });

    auto recursion = (*configuration)->get("scriptRecursionLimit");
    if (!recursion)
        return std::unexpected(std::move(recursion.error()));
    auto recursionLimit = recursion->as<std::uint64_t>();
    if (!recursionLimit)
        return std::unexpected(std::move(recursionLimit.error()));
    auto instruction = (*configuration)->get("scriptInstructionLimit");
    if (!instruction)
        return std::unexpected(std::move(instruction.error()));
    auto instructionLimit = instruction->as<std::uint64_t>();
    if (!instructionLimit)
        return std::unexpected(std::move(instructionLimit.error()));
    auto profiling = (*configuration)->get("scriptProfilingEnabled");
    if (!profiling)
        return std::unexpected(std::move(profiling.error()));
    auto profilingEnabled = profiling->as<bool>();
    if (!profilingEnabled)
        return std::unexpected(std::move(profilingEnabled.error()));
    auto interval = (*configuration)->get("scriptInstructionMeasureInterval");
    if (!interval)
        return std::unexpected(std::move(interval.error()));
    auto measureInterval = interval->as<std::uint64_t>();
    if (!measureInterval)
        return std::unexpected(std::move(measureInterval.error()));
    (*engine)->set_recursion_limit(*recursionLimit);
    (*engine)->set_instruction_limit(*instructionLimit);
    (*engine)->set_profiling_enabled(*profilingEnabled);
    (*engine)->set_instruction_measure_interval(*measureInterval);
    luaEngine_ = std::move(*engine);
    scriptCache_ = std::move(cache);
    if (generation_ != 0 && !root_.content().validating())
        root_.logger().reset_exception_repeats();
    ++generation_;
    return {};
}

std::expected<void, StarException> LuaRoot::shutdown() {
    if (!luaEngine_)
        return {};

    // Detach even when writing the profile fails; no half-shutdown engine remains.
    auto engine = std::move(luaEngine_);
    scriptCache_->retire();
    scriptCache_.reset();
    if (root_.content().validating())
        return {};
    auto profile = engine->get_profile();
    if (profile.empty())
        return {};
    profile.sort([](auto const& a, auto const& b) { return a.totalTime > b.totalTime; });
    std::function<Json(LuaProfileEntry const&)> jsonFromProfileEntry =
        [&](LuaProfileEntry const& entry) -> Json {
        JsonObject value;
        value.set("function", entry.name.value_or("<function>"));
        value.set("scope", entry.nameScope.value_or("?"));
        value.set("source", Star::format("{}:{}", entry.source, entry.sourceLine));
        value.set("self", entry.selfTime);
        value.set("total", entry.totalTime);
        // The detached engine and profile retain the entire call tree during export.
        std::vector<std::reference_wrapper<LuaProfileEntry const>> calls;
        calls.reserve(entry.calls.size());
        for (auto const& p : entry.calls)
            calls.push_back(std::cref(*p.second));
        std::sort(calls.begin(), calls.end(),
                  [](auto a, auto b) { return a.get().totalTime > b.get().totalTime; });
        JsonArray storedCalls;
        storedCalls.reserve(calls.size());
        std::ranges::transform(calls, std::back_inserter(storedCalls),
                               [&](auto call) { return jsonFromProfileEntry(call.get()); });
        value.set("calls", std::move(storedCalls));
        return value;
    };
    auto summary = Json(profile.transformed(jsonFromProfileEntry)).repr(1);
    if (!summary)
        return std::unexpected(std::move(summary.error()));
    auto directory = File::is_directory(storageDirectory_);
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    if (!*directory) {
        if (auto logged = root_.logger().info("Creating lua storage directory"); !logged)
            return std::unexpected(std::move(logged.error()));
        if (auto result = File::create_directory(storageDirectory_); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto timestamp = time::local_time(std::chrono::system_clock::now());
    if (!timestamp)
        return std::unexpected(std::move(timestamp.error()));
    auto wholeSeconds = std::chrono::floor<std::chrono::seconds>(*timestamp);
    auto millis = *timestamp - wholeSeconds;
    String filename =
        Star::format("{:%Y-%m-%d-%H-%M-%S}-{:03d}.luaprofile", wholeSeconds, millis.count());
    String path = File::relative_to(storageDirectory_, filename);
    if (auto logged = root_.logger().info("Writing lua profile {}", filename); !logged)
        return std::unexpected(std::move(logged.error()));
    return File::write_file(*summary, path);
}

std::expected<std::reference_wrapper<LuaCallbacks const>, StarException>
LuaRoot::utility_callbacks() {
    if (!utilityCallbacks_) {
        auto callbacks =
            lua_bindings::make_utility_callbacks(root_.random(), root_.logger(), root_.log_map());
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        utilityCallbacks_.emplace(std::move(*callbacks));
    }
    return std::cref(*utilityCallbacks_);
}

std::expected<std::reference_wrapper<LuaCallbacks const>, StarException> LuaRoot::root_callbacks() {
    if (!rootCallbacks_) {
        auto callbacks = lua_bindings::make_root_callbacks(root_);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        rootCallbacks_.emplace(std::move(*callbacks));
    }
    return std::cref(*rootCallbacks_);
}

std::expected<LuaContext, StarException> LuaRoot::create_context(String const& script,
                                                                 std::stop_token loadLifetime) {
    return create_context(StringList{script}, std::move(loadLifetime));
}

std::expected<LuaContext, StarException>
LuaRoot::create_context(StringList const& scriptPaths, std::stop_token loadLifetime, bool inherit) {
    if (!luaEngine_)
        return std::unexpected(LuaException("Cannot create a context from a shut down Lua root"));
    auto binding = root_.content().pin();
    auto cache = scriptCache_;
    if (!cache->available())
        return std::unexpected(
            LuaException("Cannot enter a live Lua root during content validation"));
    auto publication = cache->prepare();
    LuaEnginePtr engine = luaEngine_;
    auto previousLifetime = engine->set_promise_lifetime(loadLifetime);
    auto restored =
        make_scope_exit([&] { engine->set_promise_lifetime(std::move(previousLifetime)); });
    auto created = engine->create_context();
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto context = std::move(*created);
    // The proxy may outlive the global require function. Share execution marks
    // only, never the cache, environment or borrowed paths on the loading stack.
    using LoadedModules = HashSet<String, ValueHash<String>, std::equal_to<>>;
    auto loaded = std::make_shared<LoadedModules>();
    auto proxy = context.create_table();
    if (!proxy)
        return std::unexpected(std::move(proxy.error()));
    auto meta = context.create_table();
    if (!meta)
        return std::unexpected(std::move(meta.error()));
    auto read = context.create_function([loaded](LuaTable const&, String const& path)
                                            -> std::optional<bool> {
        if (loaded->contains(path))
            return true;
        return {};
    });
    if (!read)
        return std::unexpected(std::move(read.error()));
    auto write = context.create_function(
        [loaded](LuaTable const&, String path, std::optional<bool> mark) {
            if (mark.value_or(false))
                loaded->insert(std::move(path));
            else
                loaded->erase(path);
        });
    if (!write)
        return std::unexpected(std::move(write.error()));
    if (auto result = meta->raw_set("__index", *read); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = meta->raw_set("__newindex", *write); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = meta->raw_set("__metatable", false); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = proxy->set_metatable(*meta); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = context.set("_SBLOADED", *proxy); !result)
        return std::unexpected(std::move(result.error()));
    if (auto required = context.set_require_function(
            [cache, publication, loaded, loading = std::vector<StringView>{}](
                LuaStackValue environment, StringView module) mutable
                -> std::expected<void, StarException> {
                auto active = std::ranges::find(loading, module);
                if (active == loading.end() && loaded->contains(module))
                    return {};
                if (active != loading.end()) {
                    String chain;
                    for (auto const& entry : loading) {
                        if (!chain.empty())
                            chain += " -> ";
                        chain += entry.utf8();
                    }
                    auto error =
                        LuaException::format("Cyclic Lua require: {} -> {}", chain, module);
                    auto summary = *error.diagnostic_summary();
                    summary.kind = ExceptionSummaryKind::ScriptRuntime;
                    return std::unexpected(std::move(error).with_summary(std::move(summary)));
                }
                String path(module.utf8());
                auto script = cache->script(environment.stack().engine(), path, publication);
                if (!script)
                    return std::unexpected(std::move(script.error()));
                // The local path lives across recursive require calls. Only the
                // per-environment set needs to own it after the chunk succeeds.
                loading.emplace_back(path);
                bool succeeded = false;
                auto popped = make_scope_exit([&] {
                    loading.pop_back();
                    // A failed chunk cannot mark itself successfully loaded.
                    if (!succeeded)
                        loaded->erase(path);
                });
                if (auto result = environment.stack().load(environment, (*script)->span(), path);
                    !result)
                    return std::unexpected(std::move(result.error()));
                if (!cache->current(publication))
                    return std::unexpected(
                        LuaException::format("Lua script cache changed while loading '{}'; "
                                             "recreate the context",
                                             path));
                (void)loaded->insert(std::move(path));
                succeeded = true;
                return {};
            });
        !required)
        return std::unexpected(std::move(required.error()));
    // Even an empty context can require its first module later. Establish its
    // asset snapshot now, before a caller can change files and reload in Lua.
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (!scriptPaths.empty()) {
        generation::DetailScope scripts(generation::Detail::LuaScripts,
                                        generation::Detail::LuaContext);
        // Retain the loader while entry scripts can replace their global require.
        auto require = context.get<LuaFunction>("require");
        if (!require)
            return std::unexpected(std::move(require.error()));
        for (auto const& path : scriptPaths) {
            if (AssetPath::is_remote(path))
                return std::unexpected(LuaException("Embedded assets cannot be loaded as scripts"));
            // A compiled entry in this publication already passed asset lookup.
            // Dependencies still count even when require is a per-context hit.
            if (cache->script_loaded(path)) {
                AssetReadScope::record(path);
            } else {
                auto exists = (*assets)->asset_exists(path);
                if (!exists)
                    return std::unexpected(std::move(exists.error()));
                if (!*exists) {
                    if (auto logged = root_.logger().error("Script '{}' does not exist", path);
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
            }
            if (auto result = require->invoke<void>(path); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    if (!inherit)
        return context;
    for (auto const& callbacks : luaCallbacks_) {
        generation::DetailScope inherited(generation::Detail::LuaInherited,
                                          generation::Detail::LuaContext);
        auto result = context.set_callbacks(callbacks.first, callbacks.second, loadLifetime);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return context;
}

std::expected<void, StarException> LuaRoot::collect_garbage(std::optional<unsigned> steps) {
    if (luaEngine_)
        return luaEngine_->collect_garbage(steps);
    return {};
}

void LuaRoot::set_auto_garbage_collection(bool enabled) {
    if (luaEngine_)
        luaEngine_->set_auto_garbage_collection(enabled);
}

void LuaRoot::tune_auto_garbage_collection(float pause, float multiplier) {
    if (luaEngine_)
        luaEngine_->tune_auto_garbage_collection(pause, multiplier);
}

std::size_t LuaRoot::lua_memory_usage() const {
    return luaEngine_ ? luaEngine_->memory_usage() : 0;
}

std::size_t LuaRoot::script_cache_memory_usage() const {
    return luaEngine_ ? scriptCache_->memory_usage() : 0;
}

void LuaRoot::add_callbacks(String const& groupName, LuaCallbacks const& callbacks) {
    luaCallbacks_[groupName] = callbacks;
}

LuaEngine& LuaRoot::lua_engine() const {
    return *luaEngine_;
}

std::expected<std::shared_ptr<ByteArray const>, StarException>
LuaRoot::ScriptCache::script(LuaEngine& engine, String const& path, std::uint64_t publication) {
    generation::DetailScope lookup(generation::Detail::LuaCache, generation::Detail::LuaScripts);
    auto stale = [&] {
        return LuaException::
            format("Lua script cache changed before loading '{}'; recreate the context", path);
    };
    auto binding = content_.pin();
    auto const& content = binding.snapshot();
    if (retired_ || publication != content.publication())
        return std::unexpected(stale());
    prepare();
    if (auto cached = scripts_.find_ref(path)) {
        AssetReadScope::record(path);
        return cached->get();
    }
    generation::DetailScope miss(generation::Detail::LuaMiss, generation::Detail::LuaCache);
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    // Capture the indexed provider before reading or compiling can fail.
    if (!sourceDiagnostics_.contains(path)) {
        auto descriptor = (*assets)->asset_descriptor(path);
        if (descriptor && *descriptor) {
            auto sourcePath = (*assets)->asset_source_path((*descriptor)->source);
            auto pathRef =
                sourcePath
                    ? std::optional<std::reference_wrapper<String const>>(std::cref(*sourcePath))
                    : std::nullopt;
            sourceDiagnostics_.set(path, String(Assets::source_diagnostic(*(*descriptor)->source,
                                                                          pathRef)));
        }
    }
    auto bytes = (*assets)->bytes(path);
    if (!bytes) {
        if (auto diagnostic = sourceDiagnostics_.find_ref(path)) {
            auto summary = *bytes.error().diagnostic_summary();
            bool found = false;
            for (auto& location : summary.locations) {
                if (location.source == path.utf8()) {
                    found = true;
                    if (location.provider.empty())
                        location.provider = diagnostic->get().utf8();
                }
            }
            if (!found)
                summary.locations.push_back(
                    {.source = path.utf8(), .line = -1, .provider = diagnostic->get().utf8()});
            return std::unexpected(
                std::move(bytes.error())
                    .with_summary(std::move(summary))
                    .with_context(Star::format("Lua source '{}': {}", path, diagnostic->get())));
        }
        return std::unexpected(std::move(bytes.error()));
    }
    auto compiled = engine.compile((*bytes)->span(), path);
    if (!compiled)
        return std::unexpected(std::move(compiled.error()));
    if (!current(publication))
        return std::unexpected(stale());
    auto script = std::make_shared<ByteArray const>(std::move(*compiled));
    // A nested call may have populated the cache for a different binding.
    if (publication_ == publication)
        scripts_.set(path, script);
    return script;
}

String LuaRoot::ScriptCache::source_diagnostic(String const& path) const {
    if (auto diagnostic = sourceDiagnostics_.find_ref(path))
        return diagnostic->get();
    return {};
}

bool LuaRoot::ScriptCache::current(std::uint64_t publication) const {
    return !retired_ && publication == content_.publication();
}

bool LuaRoot::ScriptCache::available() const {
    return !content_.validating() || current(publication_);
}

std::uint64_t LuaRoot::ScriptCache::prepare() {
    // Single-threaded like the VM. A reload thread never touches these maps;
    // only the next reader of another publication replaces their contents.
    auto publication = content_.publication();
    if (publication_ != publication) {
        scripts_.clear();
        sourceDiagnostics_.clear();
        publication_ = publication;
    }
    return publication;
}

bool LuaRoot::ScriptCache::script_loaded(String const& path) {
    if (!available())
        return false;
    prepare();
    return scripts_.contains(path);
}

void LuaRoot::ScriptCache::retire() {
    retired_ = true;
    scripts_.clear();
    // Retained functions still use this engine's source diagnostics.
}

std::size_t LuaRoot::ScriptCache::memory_usage() {
    if (!available())
        return 0;
    prepare();
    std::size_t total = 0;
    for (auto const& p : scripts_)
        total += p.second->size();
    return total;
}

}  // namespace Star
