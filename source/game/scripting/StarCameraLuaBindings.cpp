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
    LuaCallbacks callbacks;
    if (auto result = callbacks.register_callback("renderTime", [] { return RenderFrameScope::time(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("renderDelta", [] { return RenderFrameScope::delta(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("renderInterpolation",
                                                  [] { return RenderFrameScope::interpolation(); });
        !result)
        return std::unexpected(std::move(result.error()));

    auto displayed = [&camera]() -> WorldCamera const& { return RenderFrameScope::camera(camera); };
    if (auto result = callbacks.register_callback("position", [displayed] {
            return displayed().center_world_position();
        }); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("pixelRatio", [displayed] {
            return displayed().pixel_ratio();
        }); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setPixelRatio",
                                        [&root, &camera](float pixelRatio,
                                                         std::optional<bool> smooth)
                                            -> std::expected<void, StarException> {
                                            // Write to the live camera, never the active frame snapshot.
                                            if (!is_finite(pixelRatio) || pixelRatio < 0.25f ||
                                                pixelRatio > 1000000.f)
                                                return std::unexpected(StarException(
                                                    "camera pixel ratio must be finite and between "
                                                    "0.25 and 1000000"));
                                            if (smooth.value_or(false))
                                                camera.set_target_pixel_ratio(pixelRatio);
                                            else
                                                camera.set_pixel_ratio(pixelRatio);
                                            auto configuration = root.configuration();
                                            if (!configuration)
                                                return std::unexpected(
                                                    std::move(configuration.error()));
                                            return (*configuration)->set("zoomLevel", pixelRatio);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback("screenSize", [displayed] {
            return displayed().screen_size();
        }); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("worldScreenRect", [displayed] {
            return displayed().world_screen_rect();
        }); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("worldTileRect", [displayed] {
            return displayed().world_tile_rect();
        }); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("tileMinScreen", [displayed] {
            return displayed().tile_min_screen();
        }); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("screenToWorld", [displayed](Vec2F position) {
            return displayed().screen_to_world(position);
        }); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("worldToScreen", [displayed](Vec2F position) {
            return displayed().world_to_screen(position);
        }); !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

}  // namespace Star
