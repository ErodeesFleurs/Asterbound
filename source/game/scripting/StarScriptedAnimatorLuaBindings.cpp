module;
import std;
import star.format;
import star.json;
import star.lua;
import star.string;
import star.networked_animator;
import star.lua_game_converters;

module star.scripted_animator_lua_bindings;

import star.networked_animator_lua_bindings;

namespace Star {

std::expected<LuaCallbacks, StarException> lua_bindings::make_scripted_animator_callbacks(
    NetworkedAnimator& networkedAnimator,
    std::function<std::expected<Json, StarException>(String const&, Json const&)> getParameter) {
    LuaCallbacks callbacks;

    if (auto result = callbacks.register_callback("animationParameter", std::move(getParameter));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = detail::register_animator_part_query_callbacks(callbacks, networkedAnimator);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            detail::register_animator_state_callbacks(callbacks, networkedAnimator,
                                                      detail::AnimatorStateCallbackOrder::Scripted);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_all(
            bind_method<&NetworkedAnimator::has_transformation_group>("hasTransformationGroup",
                                                                      networkedAnimator));
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            detail::register_animator_local_transformation_callbacks(callbacks, networkedAnimator);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = detail::register_animator_drawable_callbacks(callbacks, networkedAnimator);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            detail::register_animator_playback_query_callbacks(callbacks, networkedAnimator);
        !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

}  // namespace Star
