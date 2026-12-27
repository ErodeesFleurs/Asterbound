module;
import std;
import star.format;
import star.json;
import star.string;
import star.json_extra;

// Match client include order for SIMD intrinsics used by xxhash.
import star.lua;
import star.lua_converters;
import star.application;
import star.client_application;
import star.image;
import star.asset_path;
import star.assets;
import star.root_base;
import star.bi_map;
import star.ref_ptr;
import star.renderer;

module star.rendering_lua_bindings;

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_rendering_callbacks(ClientApplication& app, RootBase& root) {
    LuaCallbacks callbacks;
    if (auto frames =
            callbacks.register_callback_with_signature<unsigned>("framesSkipped",
                                                                 [&app] {
                                                                     return app.frames_skipped();
                                                                 });
        !frames)
        return std::unexpected(std::move(frames.error()));
    // Each installed renderer table gets its own cursor; one mod cannot drain another's sample.
    if (auto timings =
            callbacks
                .register_callback("gpuTimings",
                                   [&app, cursor = ClientApplication::GpuTimingCursor{}](
                                       LuaEngine& engine) mutable
                                       -> std::expected<std::optional<LuaTable>, StarException> {
                                       auto sample = app.poll_gpu_timings(cursor);
                                       if (!sample)
                                           return std::nullopt;
                                       auto const& gpu = sample->get();
                                       using Field = std::pair<std::string_view, double>;
                                       return engine.create_table(
                                           std::array{Field{"total", gpu.total},
                                                      Field{"world", gpu.world},
                                                      Field{"postProcess", gpu.postProcess},
                                                      Field{"terrainShadow", gpu.terrainShadow},
                                                      Field{"terrainBounce", gpu.terrainBounce},
                                                      Field{"worldReflection", gpu.worldReflection},
                                                      Field{"waterSpriteMask", gpu.waterSpriteMask},
                                                      Field{"water", gpu.water},
                                                      Field{"other", gpu.other}});
                                   });
        !timings)
        return std::unexpected(std::move(timings.error()));
    if (auto setGroup =
            callbacks.register_callback("setPostProcessGroupEnabled",
                                        [&app](String const& group, bool enabled,
                                               std::optional<bool> save) {
                                            return app.set_post_process_group_enabled(group,
                                                                                      enabled,
                                                                                      save);
                                        });
        !setGroup)
        return std::unexpected(std::move(setGroup.error()));
    if (auto getGroup =
            callbacks.register_callback("postProcessGroupEnabled",
                                        [&app](String const& group) {
                                            return app.post_process_group_enabled(group);
                                        });
        !getGroup)
        return std::unexpected(std::move(getGroup.error()));
    if (auto groups = callbacks.register_callback("postProcessGroups",
                                                  [&app] { return app.post_process_groups(); });
        !groups)
        return std::unexpected(std::move(groups.error()));

    if (auto setParameter =
            callbacks.register_callback("setEffectParameter",
                                        [&app](String const& effectName,
                                               String const& effectParameter,
                                               RenderEffectParameter const& value)
                                            -> std::expected<void, StarException> {
                                            return app.renderer()
                                                ->set_effect_scriptable_parameter(effectName,
                                                                                  effectParameter,
                                                                                  value);
                                        });
        !setParameter)
        return std::unexpected(std::move(setParameter.error()));
    if (auto getParameter =
            callbacks.register_callback("getEffectParameter",
                                        [&app](String const& effectName,
                                               String const& effectParameter) {
                                            return app.renderer()
                                                ->get_effect_scriptable_parameter(effectName,
                                                                                  effectParameter);
                                        });
        !getParameter)
        return std::unexpected(std::move(getParameter.error()));
    if (auto setTexture =
            callbacks
                .register_callback("setTexture",
                                   [&app, &root](String const& name, LuaValue const& source)
                                       -> std::expected<void, StarException> {
                                       auto const& renderer = app.renderer();
                                       if (!renderer->shared_texture_scriptable(name))
                                           return std::unexpected(
                                               LuaException::
                                                   format("Shared texture '{}' is not scriptable",
                                                          name));

                                       // Borrow until the renderer snapshots the pixels. Converting to Image by
                                       // value would copy the entire userdata or asset before the upload.
                                       if (auto userdata = std::get_if<LuaUserData>(&source)) {
                                           auto image = userdata->get<Image>();
                                           if (!image)
                                               return std::unexpected(std::move(image.error()));
                                           return renderer->set_shared_texture(name, image->get());
                                       }
                                       auto path = std::get_if<LuaString>(&source);
                                       if (!path)
                                           return std::unexpected(LuaException(
                                               "Expected an Image or image asset path"));
                                       auto assets = root.assets();
                                       if (!assets)
                                           return std::unexpected(std::move(assets.error()));
                                       auto image = (*assets)->image(path->to_string());
                                       if (!image)
                                           return std::unexpected(std::move(image.error()));
                                       return renderer->set_shared_texture(name, **image);
                                   });
        !setTexture)
        return std::unexpected(std::move(setTexture.error()));
    if (auto setPasses =
            callbacks.register_callback("setPostProcessLayerPasses",
                                        [&app](String const& layer, unsigned passes) {
                                            return app.set_post_process_layer_passes(layer, passes);
                                        });
        !setPasses)
        return std::unexpected(std::move(setPasses.error()));
    return callbacks;
}

}  // namespace Star
