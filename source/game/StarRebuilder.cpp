import star.json;
import star.thread;
import std;
import star.format;
import star.string;
import star.lua;
import star.output_proxy;

import star.assets;
import star.root;
import star.lua_root;
import star.utility_lua_bindings;

import star.root_lua_bindings;
import star.rebuilder;

namespace Star {

Rebuilder::Rebuilder(ConstructionKey) {}
Rebuilder::~Rebuilder() = default;

std::expected<std::shared_ptr<Rebuilder>, StarException>
Rebuilder::create(Root& root, String const& id,
                  std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto rebuilder = std::make_shared<Rebuilder>(ConstructionKey{});
    std::optional<LuaCallbacks> rootCallbacks;
    std::optional<LuaCallbacks> utilityCallbacks;

    for (auto const& path : (*assets)->asset_sources()) {
        auto metadata = (*assets)->asset_source_metadata(path);
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto scripts = metadata->find_ref("errorHandlers");
        if (!scripts)
            continue;
        auto paths = scripts->get().find(id);
        if (!paths)
            return std::unexpected(std::move(paths.error()));
        if (!*paths || (*paths)->get().is_null())
            continue;
        auto scriptPaths = (*paths)->get().iterate_array();
        if (!scriptPaths)
            return std::unexpected(std::move(scriptPaths.error()));
        for (auto const& scriptPath : *scriptPaths) {
            auto pathString = scriptPath.string_ptr();
            if (!pathString)
                return std::unexpected(std::move(pathString.error()));
            if (!rebuilder->luaRoot_) {
                auto luaRoot = LuaRoot::create(root);
                if (!luaRoot)
                    return std::unexpected(std::move(luaRoot.error()));
                rebuilder->luaRoot_ = std::move(*luaRoot);
            }
            auto context = rebuilder->luaRoot_->create_context(**pathString);
            if (!context)
                return std::unexpected(std::move(context.error()));
            if (!rootCallbacks) {
                auto callbacks = lua_bindings::make_root_callbacks(root, itemCatalog);
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                rootCallbacks.emplace(std::move(*callbacks));
            }
            if (auto installed = context->set_callbacks("root", *rootCallbacks); !installed)
                return std::unexpected(std::move(installed.error()));
            if (!utilityCallbacks) {
                auto callbacks = lua_bindings::make_utility_callbacks(root.random(), root.logger(),
                                                                      root.log_map());
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                utilityCallbacks.emplace(std::move(*callbacks));
            }
            if (auto installed = context->set_callbacks("sb", *utilityCallbacks); !installed)
                return std::unexpected(std::move(installed.error()));
            rebuilder->contexts_.push_back(std::move(*context));
        }
    }
    return rebuilder;
}

std::expected<bool, StarException> Rebuilder::rebuild(Json store, StarException lastError,
                                                      AttemptCallback attempt) const {
    if (!attempt)
        return std::unexpected(StarException("Cannot rebuild with an empty attempt callback"));
    if (contexts_.empty())
        return false;
    std::unique_lock locker(luaMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    for (auto const& context : contexts_) {
        auto next =
            context.invoke_path<Json>("error", store,
                                      Star::format("{}", Star::output_exception(lastError, false)));
        if (!next)
            return std::unexpected(std::move(next.error()));
        if (!*next || *next == store)
            break;
        store = std::move(*next);
        auto result = attempt(store);
        if (result)
            return true;
        lastError = std::move(result.error());
    }
    return false;
}

}  // namespace Star