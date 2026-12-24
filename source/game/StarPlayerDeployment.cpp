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
    : config_(config),
      scriptComponent_(root) {}

std::expected<void, StarException> PlayerDeployment::disk_load(Json const& diskStore) {
    auto storage = diskStore.get<JsonObject>("scriptStorage", JsonObject{});
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return scriptComponent_.set_script_storage(std::move(*storage));
}

std::expected<Json, StarException> PlayerDeployment::disk_store() const {
    auto storage = scriptComponent_.get_script_storage();
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return JsonObject{{"scriptStorage", std::move(*storage)}};
}

std::expected<void, StarException> PlayerDeployment::init(Player& player, World& world) {
    // Lua init observes the destination state through player.isDeployed().
    auto const previouslyDeployed = deployed_;
    auto const previouslyDeploying = std::exchange(deploying_, false);
    deployed_ = previouslyDeploying;
    auto setup = [&]() -> std::expected<void, StarException> {
        auto const& scripts = config_.scripts();
        if (!scripts.empty() && scriptComponent_.scripts().empty()) {
            if (auto installed = scriptComponent_.set_scripts(scripts); !installed)
                return installed;
        }
        // Lua can change the runtime period; every world starts at the configured one.
        scriptComponent_.set_update_delta(config_.update_delta());
        auto add = [&](String name, std::expected<LuaCallbacks, StarException> callbacks)
            -> std::expected<void, StarException> {
            if (!callbacks)
                return std::unexpected(std::move(callbacks.error()));
            return scriptComponent_.add_callbacks(std::move(name), std::move(*callbacks));
        };
        if (auto result = add("entity", lua_bindings::make_entity_callbacks(player)); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                add("player", lua_bindings::make_player_callbacks(scriptComponent_.root(), player));
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = add("status", lua_bindings::make_status_controller_callbacks(
                                            player.status_controller()));
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = add("config", lua_bindings::make_config_callbacks(
                                            [this](String const& name, Json const& defaultValue) {
                                                return config_.raw_config().query(name,
                                                                                  defaultValue);
                                            }));
            !result)
            return std::unexpected(std::move(result.error()));
        return recover_lua_script_error(scriptComponent_.init(world, player));
    }();
    if (!setup) {
        deploying_ = previouslyDeploying;
        deployed_ = previouslyDeployed;
        if (auto cleanup = uninit(); !cleanup)
            return std::unexpected(
                std::move(setup.error())
                    .with_related(cleanup.error(), "Deployment initialization rollback failed"));
    }
    return setup;
}

std::expected<bool, StarException> PlayerDeployment::can_deploy() {
    auto result = recover_lua_script_error(scriptComponent_.invoke<bool>("canDeploy"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(false);
}

void PlayerDeployment::set_deploying(bool deploying) {
    deploying_ = deploying;
}

bool PlayerDeployment::is_deploying() const {
    return deploying_;
}

bool PlayerDeployment::is_deployed() const {
    return deployed_;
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
    remember(recover_lua_script_error(scriptComponent_.uninit()));
    scriptPosition_.reset();
    originOffset_.reset();
    for (auto const name : std::array<std::string_view, 4>{"entity", "player", "status", "config"})
        remember(scriptComponent_.remove_callbacks(name));
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> PlayerDeployment::teleport_out() {
    auto result = recover_lua_script_error(scriptComponent_.invoke("teleportOut"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

MessageResponseResult PlayerDeployment::receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args) {
    return recover_lua_script_error(scriptComponent_.handle_message(message, localMessage, args));
}

std::expected<void, StarException> PlayerDeployment::update(float dt, Vec2F const& position) {
    scriptPosition_ = position;
    auto updated = recover_lua_script_error(scriptComponent_.update(dt));
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    return {};
}

std::expected<void, StarException>
PlayerDeployment::collect_render_events(RenderCallback& renderCallback, Vec2F const& position) {
    if (scriptPosition_) {
        // The world samples post-movement positions. Shift both endpoints back
        // to the origins Lua used, without interpolating across a teleport.
        auto offset = *scriptPosition_ - position;
        if (offset.magnitude_squared() > 8.f * 8.f)
            offset = {};
        previousOriginOffset_ = originOffset_.value_or(offset);
        originOffset_ = offset;
        scriptPosition_.reset();
    }
    return scriptComponent_.collect_render_events(renderCallback, position);
}

std::expected<void, StarException> PlayerDeployment::render(RenderCallback& renderCallback,
                                                            Vec2F const& position) {
    auto const alpha = renderCallback.presentation().interpolation();
    auto origin = position;
    if (originOffset_)
        origin += *originOffset_ + (previousOriginOffset_ - *originOffset_) * (1.f - alpha);
    std::size_t index = 0;
    for (auto const& [drawable, layer] : scriptComponent_.drawables()) {
        auto translated = drawable;
        if (alpha < 1.f)
            translated.translate(scriptComponent_.drawable_offset(index) * (1.f - alpha));
        ++index;
        translated.translate(origin);
        auto added =
            renderCallback.add_drawable(std::move(translated), layer.value_or(RENDER_LAYER_PLAYER));
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return {};
}

std::expected<void, StarException>
PlayerDeployment::render_light_sources(RenderCallback& renderCallback) {
    return renderCallback.add_light_sources(scriptComponent_.light_sources());
}

}  // namespace Star
