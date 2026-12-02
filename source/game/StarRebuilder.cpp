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
                  std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto rebuilder = std::make_shared<Rebuilder>(ConstructionKey{});
    std::optional<LuaCallbacks> root_callbacks;
    std::optional<LuaCallbacks> utility_callbacks;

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
        auto script_paths = (*paths)->get().iterate_array();
        if (!script_paths)
            return std::unexpected(std::move(script_paths.error()));
        for (auto const& script_path : *script_paths) {
            auto path_string = script_path.string_ptr();
            if (!path_string)
                return std::unexpected(std::move(path_string.error()));
            if (!rebuilder->m_lua_root) {
                auto lua_root = LuaRoot::create(root);
                if (!lua_root)
                    return std::unexpected(std::move(lua_root.error()));
                rebuilder->m_lua_root = std::move(*lua_root);
            }
            auto context = rebuilder->m_lua_root->create_context(**path_string);
            if (!context)
                return std::unexpected(std::move(context.error()));
            if (!root_callbacks) {
                auto callbacks = lua_bindings::makeRootCallbacks(root, item_catalog);
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                root_callbacks.emplace(std::move(*callbacks));
            }
            if (auto installed = context->set_callbacks("root", *root_callbacks); !installed)
                return std::unexpected(std::move(installed.error()));
            if (!utility_callbacks) {
                auto callbacks = lua_bindings::make_utility_callbacks(root.random(), root.logger(),
                                                                      root.logMap());
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                utility_callbacks.emplace(std::move(*callbacks));
            }
            if (auto installed = context->set_callbacks("sb", *utility_callbacks); !installed)
                return std::unexpected(std::move(installed.error()));
            rebuilder->m_contexts.push_back(std::move(*context));
        }
    }
    return rebuilder;
}

std::expected<bool, StarException> Rebuilder::rebuild(Json store, StarException last_error,
                                                      AttemptCallback attempt) const {
    if (!attempt)
        return std::unexpected(StarException("Cannot rebuild with an empty attempt callback"));
    if (m_contexts.empty())
        return false;
    std::unique_lock locker(m_lua_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    for (auto const& context : m_contexts) {
        auto next = context.invoke_path<Json>("error", store,
                                              Star::format("{}", Star::output_exception(last_error,
                                                                                        false)));
        if (!next)
            return std::unexpected(std::move(next.error()));
        if (!*next || *next == store)
            break;
        store = std::move(*next);
        auto result = attempt(store);
        if (result)
            return true;
        last_error = std::move(result.error());
    }
    return false;
}

}  // namespace Star