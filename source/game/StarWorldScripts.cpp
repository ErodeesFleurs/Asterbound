import std;
import star.format;
import star.string;
import star.lua;
import star.lua_components;
import star.world_scripts;

namespace Star {
std::shared_ptr<LuaEntityScript> WorldScripts::find(String const& name) const {
    if (auto context = contexts.find_ref(name))
        return context->get();
    return {};
}

std::expected<void, StarException> WorldScripts::update(float dt) {
    for (auto const& [name, script] : contexts) {
        auto updated = recover_lua_script_error(script->update(script->update_dt(dt)));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    return {};
}

std::expected<void, StarException> WorldScripts::stop_(LuaEntityScript& script) {
    return recover_lua_script_error(script.uninit());
}
}  // namespace Star
