import std;
import star.world_geometry;
import star.vector;
import star.game_types;

import star.world_camera;

import star.math_common;
namespace Star {

void WorldCamera::set_center_world_position(Vec2F position, bool force) {
    rawWorldCenter_ = position;
    renderPixelRatio_ = pixelRatio_;
    if (!presentationValid_) {
        previousWorldCenter_ = position;
        previousPixelRatio_ = pixelRatio_;
        presentationValid_ = true;
    }
    update_render_position_(position, force);
}

void WorldCamera::begin_update() {
    previousWorldCenter_ = rawWorldCenter_;
    previousPixelRatio_ = pixelRatio_;
    presentationValid_ = true;
    renderPixelRatio_ = pixelRatio_;
    update_render_position_(rawWorldCenter_, true);
}

void WorldCamera::set_render_interpolation(float interpolation) {
    if (!presentationValid_) {
        reset_presentation();
        return;
    }
    float alpha = std::clamp(interpolation, 0.0f, 1.0f);
    renderPixelRatio_ = std::lerp(previousPixelRatio_, pixelRatio_, alpha);
    auto position =
        previousWorldCenter_ + worldGeometry_.diff(rawWorldCenter_, previousWorldCenter_) * alpha;
    update_render_position_(position, true);
}

void WorldCamera::reset_presentation() {
    previousWorldCenter_ = rawWorldCenter_;
    previousPixelRatio_ = renderPixelRatio_ = pixelRatio_;
    presentationValid_ = true;
    update_render_position_(rawWorldCenter_, true);
}

void WorldCamera::update_render_position_(Vec2F position, bool force) {
    // Only actually move the world center if a half pixel distance has been
    // moved in any direction.  This is sort of arbitrary, but helps prevent
    // judder if the camera is at a boundary and floating point inaccuracy is
    // causing the focus to jitter back and forth across the boundary.
    if (std::fabs(position[0] - worldCenter_[0]) < 1.0f / (TILE_PIXELS * renderPixelRatio_ * 2) &&
        std::fabs(position[1] - worldCenter_[1]) < 1.0f / (TILE_PIXELS * renderPixelRatio_ * 2) &&
        !force)
        return;

    // First, make sure the camera center position is inside the main x
    // coordinate bounds, and that the top and bototm of the screen are not
    // outside of the y coordinate bounds.
    worldCenter_ = worldGeometry_.xwrap(position);
    if (!worldGeometry_.is_null())
        worldCenter_[1] =
            clamp(worldCenter_[1],
                  static_cast<float>(screenSize_[1]) / (TILE_PIXELS * renderPixelRatio_ * 2),
                  worldGeometry_.height() -
                      static_cast<float>(screenSize_[1]) / (TILE_PIXELS * renderPixelRatio_ * 2));

    // Then, position the camera center position so that the tile grid is as
    // close as possible aligned to whole pixel boundaries.  This is incredibly
    // important, because this means that even without any complicated rounding,
    // elements drawn in world space that are aligned with tile_pixels will
    // eventually also be aligned to real screen pixels.

    float ratio = TILE_PIXELS * renderPixelRatio_;

    if (screenSize_[0] % 2 == 0)
        worldCenter_[0] = std::round(worldCenter_[0] * ratio) / ratio;
    else
        worldCenter_[0] = (std::round(worldCenter_[0] * ratio + 0.5f) - 0.5f) / ratio;

    if (screenSize_[1] % 2 == 0)
        worldCenter_[1] = std::round(worldCenter_[1] * ratio) / ratio;
    else
        worldCenter_[1] = (std::round(worldCenter_[1] * ratio + 0.5f) - 0.5f) / ratio;
}

}  // namespace Star
