module;
import std;
import star.format;
import star.json;
import star.string;
import star.json_extra;

// Match client include order for SIMD intrinsics used by xxhash.
import star.lua;
import star.lua_converters;
import star.client_application;
import star.image;
import star.bi_map;
import star.ref_ptr;
import star.renderer;

module star.rendering_lua_bindings;

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_rendering_callbacks(ClientApplication& app) {
    LuaCallbacks callbacks;
    auto frames = callbacks.register_callback_with_signature<unsigned>("framesSkipped", [&app] {
        return app.frames_skipped();
    });
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto setGroup =
        callbacks.register_callback("setPostProcessGroupEnabled", [&app](String const& group,
                                                                         bool enabled,
                                                                         std::optional<bool> save) {
            return app.set_post_process_group_enabled(group, enabled, save);
        });
    if (!setGroup)
        return std::unexpected(std::move(setGroup.error()));
    auto getGroup =
        callbacks.register_callback("postProcessGroupEnabled", [&app](String const& group) {
            return app.post_process_group_enabled(group);
        });
    if (!getGroup)
        return std::unexpected(std::move(getGroup.error()));
    auto groups = callbacks.register_callback("postProcessGroups",
                                              [&app] { return app.post_process_groups(); });
    if (!groups)
        return std::unexpected(std::move(groups.error()));

    auto setParameter =
        callbacks.register_callback("setEffectParameter",
                                    [&app](String const& effectName, String const& effectParameter,
                                           RenderEffectParameter const& value)
                                        -> std::expected<void, StarException> {
                                        return app.renderer()
                                            ->set_effect_scriptable_parameter(effectName,
                                                                              effectParameter,
                                                                              value);
                                    });
    if (!setParameter)
        return std::unexpected(std::move(setParameter.error()));
    auto getParameter =
        callbacks.register_callback("getEffectParameter", [&app](String const& effectName,
                                                                 String const& effectParameter) {
            return app.renderer()->get_effect_scriptable_parameter(effectName, effectParameter);
        });
    if (!getParameter)
        return std::unexpected(std::move(getParameter.error()));
    auto setPasses =
        callbacks.register_callback("setPostProcessLayerPasses",
                                    [&app](String const& layer, unsigned passes) {
                                        return app.set_post_process_layer_passes(layer, passes);
                                    });
    if (!setPasses)
        return std::unexpected(std::move(setPasses.error()));
    return callbacks;
}

}  // namespace Star
