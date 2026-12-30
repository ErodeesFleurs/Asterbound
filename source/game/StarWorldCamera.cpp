import std;
import star.world_geometry;
import star.vector;
import star.game_types;

import star.world_camera;

import star.math_common;
namespace Star {

void WorldCamera::set_center_world_position(Vec2F position, bool force) {
    rawWorldCenter_ = position;
    render_.pixelRatio = pixelRatio_;
    if (!presentationValid_) {
        previousWorldCenter_ = position;
        previousPixelRatio_ = pixelRatio_;
        presentationValid_ = true;
    }
    update_render_position_(position, force);
}

void WorldCamera::begin_update(Vec2U screenSize) {
    screenSize_ = screenSize;
    reset_presentation();
}

void WorldCamera::set_render_interpolation(float interpolation) {
    if (!presentationValid_) {
        reset_presentation();
        return;
    }
    // Reconstructing the endpoint relative to the far side of a wrap can lose
    // enough precision to round the next tick's first pixel differently.
    if (interpolation >= 1.0f) {
        render_.pixelRatio = pixelRatio_;
        update_render_position_(rawWorldCenter_, true);
        return;
    }
    float alpha = std::max(interpolation, 0.0f);
    render_.pixelRatio = std::lerp(previousPixelRatio_, pixelRatio_, alpha);
    auto position =
        previousWorldCenter_ + worldGeometry_.diff(rawWorldCenter_, previousWorldCenter_) * alpha;
    update_render_position_(position, true);
}

void WorldCamera::reset_presentation() {
    previousWorldCenter_ = rawWorldCenter_;
    previousPixelRatio_ = render_.pixelRatio = pixelRatio_;
    presentationValid_ = true;
    update_render_position_(rawWorldCenter_, true);
}

void WorldCamera::update_render_position_(Vec2F position, bool force) {
    render_.screenSize = screenSize_;
    render_.geometry = worldGeometry_;
    float scale = TILE_PIXELS * render_.pixelRatio;
    if (!force) {
        // Ignore sub-half-pixel jitter around a rounding boundary.
        float halfPixel = 1.0f / (scale * 2);
        if (std::fabs(position[0] - render_.center[0]) < halfPixel &&
            std::fabs(position[1] - render_.center[1]) < halfPixel)
            return;
    }

    auto center = worldGeometry_.xwrap(position);
    if (!worldGeometry_.is_null()) {
        float halfHeight = static_cast<float>(screenSize_[1]) / (scale * 2);
        float const worldHeight = static_cast<float>(worldGeometry_.height());
        center[1] = clamp(center[1], halfHeight, worldHeight - halfHeight);
    }

    // With an odd viewport, the screen midpoint lies halfway between pixels.
    auto align = [scale](float value, unsigned extent) {
        if (extent % 2 == 0)
            return std::round(value * scale) / scale;
        return (std::round(value * scale + 0.5f) - 0.5f) / scale;
    };
    render_.center = {align(center[0], screenSize_[0]), align(center[1], screenSize_[1])};
}

}  // namespace Star
