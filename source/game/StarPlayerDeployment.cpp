import std;
import star.format;
import star.json;
import star.lua;
import star.message_types;
import star.string;
import star.vector;

import star.drawable;
import star.entity_rendering;
import star.entity_rendering_types;
import star.light_source;
import star.lua_components;
import star.player;
import star.player_deployment;
import star.player_factory;
import star.root;
import star.world;

import star.config_lua_bindings;
import star.entity_lua_bindings;
import star.player_lua_bindings;
import star.status_controller_lua_bindings;

namespace Star {

PlayerDeployment::PlayerDeployment(Root& root, DeploymentConfig const& config)
    : m_config(config),
      m_script_component(root) {}

std::expected<void, StarException> PlayerDeployment::disk_load(Json const& disk_store) {
    auto storage = disk_store.get_object("scriptStorage", JsonObject{});
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return m_script_component.set_script_storage(std::move(*storage));
}

std::expected<Json, StarException> PlayerDeployment::disk_store() const {
    auto storage = m_script_component.get_script_storage();
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return JsonObject{{"scriptStorage", std::move(*storage)}};
}

std::expected<void, StarException> PlayerDeployment::init(Player& player, World& world) {
    // Lua init observes the destination state through player.isDeployed().
    auto const previously_deployed = m_deployed;
    auto const previously_deploying = std::exchange(m_deploying, false);
    m_deployed = previously_deploying;
    auto setup = [&]() -> std::expected<void, StarException> {
        auto const& scripts = m_config.scripts();
        if (!scripts.empty() && m_script_component.scripts().empty()) {
            if (auto installed = m_script_component.set_scripts(scripts); !installed)
                return installed;
        }
        // Lua can change the runtime period; every world starts at the configured one.
        m_script_component.set_update_delta(m_config.update_delta());
        auto add = [&](String name, std::expected<LuaCallbacks, StarException> callbacks)
            -> std::expected<void, StarException> {
            if (!callbacks)
                return std::unexpected(std::move(callbacks.error()));
            return m_script_component.add_callbacks(std::move(name), std::move(*callbacks));
        };
        if (auto result = add("entity", lua_bindings::makeEntityCallbacks(player)); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                add("player",
                    lua_bindings::make_player_callbacks(m_script_component.root(), player));
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = add("status", lua_bindings::make_status_controller_callbacks(
                                            player.status_controller()));
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = add("config", lua_bindings::makeConfigCallbacks(
                                            [this](String const& name, Json const& default_value) {
                                                return m_config.raw_config().query(name,
                                                                                   default_value);
                                            }));
            !result)
            return std::unexpected(std::move(result.error()));
        return recover_lua_script_error(m_script_component.init(world));
    }();
    if (!setup) {
        m_deploying = previously_deploying;
        m_deployed = previously_deployed;
        if (auto cleanup = uninit(); !cleanup)
            return std::unexpected(
                std::move(setup.error())
                    .with_related(cleanup.error(), "Deployment initialization rollback failed"));
    }
    return setup;
}

std::expected<bool, StarException> PlayerDeployment::can_deploy() {
    auto result = recover_lua_script_error(m_script_component.invoke<bool>("canDeploy"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(false);
}

void PlayerDeployment::set_deploying(bool deploying) {
    m_deploying = deploying;
}

bool PlayerDeployment::is_deploying() const {
    return m_deploying;
}

bool PlayerDeployment::is_deployed() const {
    return m_deployed;
}

std::expected<void, StarException> PlayerDeployment::uninit() {
    std::optional<StarException> error;
    auto remember = [&error](auto result) {
        if (!result) {
            if (error)
                *error = std::move(*error)
                             .with_related(result.error(),
                                           "Additional deployment uninitialization failure");
            else
                error = std::move(result.error());
        }
    };
    remember(recover_lua_script_error(m_script_component.uninit()));
    for (auto const name : std::array<std::string_view, 4>{"entity", "player", "status", "config"})
        remember(m_script_component.remove_callbacks(name));
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> PlayerDeployment::teleport_out() {
    auto result = recover_lua_script_error(m_script_component.invoke("teleportOut"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

MessageResponseResult PlayerDeployment::receive_message(String const& message, bool local_message,
                                                        JsonArray const& args) {
    return recover_lua_script_error(
        m_script_component.handle_message(message, local_message, args));
}

std::expected<void, StarException> PlayerDeployment::update(float dt) {
    auto updated = recover_lua_script_error(m_script_component.update(dt));
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    return {};
}

std::expected<void, StarException>
PlayerDeployment::collect_render_events(RenderCallback& render_callback, Vec2F const& position) {
    return m_script_component.collect_render_events(render_callback, position);
}

std::expected<void, StarException> PlayerDeployment::render(RenderCallback& render_callback,
                                                            Vec2F const& position) {
    for (auto const& [drawable, layer] : m_script_component.drawables()) {
        auto translated = drawable;
        translated.translate(position);
        auto added = render_callback.add_drawable(std::move(translated),
                                                  layer.value_or(render_layer_player));
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return {};
}

std::expected<void, StarException>
PlayerDeployment::render_light_sources(RenderCallback& render_callback) {
    return render_callback.add_light_sources(m_script_component.light_sources());
}

}  // namespace Star
