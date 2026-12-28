module;
import star.json;
import star.vector;
import star.game_types;
import star.lua;
import star.lua_converters;
import star.ordered_map;
import star.rect;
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
import star.listener;
import std;
import star.format;

import star.math_common;
import star.world_geometry;

import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

import star.world_camera;
import star.world_lua_bindings;

module star.camera_lua_bindings;

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_camera_callbacks(Root& root, WorldCamera& camera) {
    // Resolve the snapshot on each read. Writes always target the live camera.
    auto displayed = [&camera]() -> WorldCamera const& { return RenderFrameScope::camera(camera); };
    auto setPixelRatio =
        [&root, &camera](float pixelRatio,
                         std::optional<bool> smooth) -> std::expected<void, StarException> {
        if (!is_finite(pixelRatio) || pixelRatio < 0.25f || pixelRatio > 1000000.f)
            return std::unexpected(
                StarException("camera pixel ratio must be finite and between 0.25 and 1000000"));
        if (smooth.value_or(false))
            camera.set_target_pixel_ratio(pixelRatio);
        else
            camera.set_pixel_ratio(pixelRatio);
        auto configuration = root.configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        return (*configuration)->set("zoomLevel", pixelRatio);
    };

    LuaCallbacks callbacks;
    auto result =
        callbacks.register_all(bind_callback("renderTime", [] { return RenderFrameScope::time(); }),
                               bind_callback("renderDelta",
                                             [] { return RenderFrameScope::delta(); }),
                               bind_callback("renderInterpolation",
                                             [] { return RenderFrameScope::interpolation(); }),
                               bind_callback("position",
                                             [displayed] {
                                                 return displayed().center_world_position();
                                             }),
                               bind_callback("pixelRatio",
                                             [displayed] { return displayed().pixel_ratio(); }),
                               bind_callback("setPixelRatio", setPixelRatio),
                               bind_callback("screenSize",
                                             [displayed] { return displayed().screen_size(); }),
                               bind_callback("worldScreenRect",
                                             [displayed] {
                                                 return displayed().world_screen_rect();
                                             }),
                               bind_callback("worldTileRect",
                                             [displayed] { return displayed().world_tile_rect(); }),
                               bind_callback("tileMinScreen",
                                             [displayed] { return displayed().tile_min_screen(); }),
                               bind_callback("screenToWorld",
                                             [displayed](Vec2F position) {
                                                 return displayed().screen_to_world(position);
                                             }),
                               bind_callback("worldToScreen", [displayed](Vec2F position) {
                                   return displayed().world_to_screen(position);
                               }));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star
