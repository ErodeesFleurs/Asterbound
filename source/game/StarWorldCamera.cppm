module;

import std;
import star.world_geometry;
import star.vector;
import star.game_types;
import star.interpolation;

import star.rect;
import star.math_common;
namespace Star {

class WorldCamera {
public:
    void set_screen_size(Vec2U screenSize);
    Vec2U screen_size() const;

    void set_target_pixel_ratio(float targetPixelRatio);
    void set_pixel_ratio(float pixelRatio);
    float pixel_ratio() const;

    void set_world_geometry(WorldGeometry geometry);
    WorldGeometry world_geometry() const;

    // Set the camera center position (in world space) to as close to the given
    // location as possible while keeping the screen within world bounds.
    void set_center_world_position(Vec2F position, bool force = false);
    // Returns the actual camera position.
    Vec2F center_world_position() const;

    // Transforms world coordinates into one set of screen coordinates.  Since
    // the world is non-euclidean, one world coordinate can transform to
    // potentially an infinite number of screen coordinates.  This will retrun
    // the closest to the center of the screen.
    Vec2F world_to_screen(Vec2F worldCoord) const;

    // Assumes top left corner of screen is (0, 0) in screen coordinates.
    Vec2F screen_to_world(Vec2F screen) const;

    // Returns screen dimensions in world space.
    RectF world_screen_rect() const;

    // Returns tile dimensions of the tiles that overlap with the screen
    RectI world_tile_rect() const;

    // Returns the position of the lower left corner of the lower left tile of
    // worldTileRect, in screen coordinates.
    Vec2F tile_min_screen() const;

    void update(float dt);

    // Logic samples stay independent of the camera used to present and hit-test.
    void begin_update();
    void set_render_interpolation(float interpolation);
    void reset_presentation();
    void restore_render_transform(WorldCamera const& displayed);
private:
    void update_render_position_(Vec2F position, bool force);

    WorldGeometry worldGeometry_;
    Vec2U screenSize_;
    float pixelRatio_ = 1.0f;
    float targetPixelRatio_ = 1.0f;
    Vec2F worldCenter_;
    Vec2F rawWorldCenter_;
    Vec2F previousWorldCenter_;
    float previousPixelRatio_ = 1.0f;
    float renderPixelRatio_ = 1.0f;
    bool presentationValid_ = false;
};

inline void WorldCamera::set_screen_size(Vec2U screenSize) {
    screenSize_ = screenSize;
}

inline Vec2U WorldCamera::screen_size() const {
    return screenSize_;
}

inline void WorldCamera::set_target_pixel_ratio(float targetPixelRatio) {
    targetPixelRatio_ = targetPixelRatio;
}

inline void WorldCamera::set_pixel_ratio(float pixelRatio) {
    pixelRatio_ = targetPixelRatio_ = renderPixelRatio_ = previousPixelRatio_ = pixelRatio;
    update_render_position_(rawWorldCenter_, true);
}

inline float WorldCamera::pixel_ratio() const {
    return renderPixelRatio_;
}

inline void WorldCamera::set_world_geometry(WorldGeometry geometry) {
    if (worldGeometry_ != geometry)
        presentationValid_ = false;
    worldGeometry_ = std::move(geometry);
}

inline WorldGeometry WorldCamera::world_geometry() const {
    return worldGeometry_;
}

inline Vec2F WorldCamera::center_world_position() const {
    return Vec2F(worldCenter_);
}

inline Vec2F WorldCamera::world_to_screen(Vec2F worldCoord) const {
    Vec2F wrappedCoord = worldGeometry_.nearest_to(Vec2F(worldCenter_), worldCoord);
    return Vec2F((wrappedCoord[0] - worldCenter_[0]) * (TILE_PIXELS * renderPixelRatio_) +
                     static_cast<float>(screenSize_[0]) / 2.0,
                 (wrappedCoord[1] - worldCenter_[1]) * (TILE_PIXELS * renderPixelRatio_) +
                     static_cast<float>(screenSize_[1]) / 2.0);
}

inline Vec2F WorldCamera::screen_to_world(Vec2F screen) const {
    return Vec2F((screen[0] - static_cast<float>(screenSize_[0]) / 2.0) /
                         (TILE_PIXELS * renderPixelRatio_) +
                     worldCenter_[0],
                 (screen[1] - static_cast<float>(screenSize_[1]) / 2.0) /
                         (TILE_PIXELS * renderPixelRatio_) +
                     worldCenter_[1]);
}

inline RectF WorldCamera::world_screen_rect() const {
    // screen dimensions in world space
    float w = static_cast<float>(screenSize_[0]) / (TILE_PIXELS * renderPixelRatio_);
    float h = static_cast<float>(screenSize_[1]) / (TILE_PIXELS * renderPixelRatio_);
    return RectF::with_size(Vec2F(worldCenter_[0] - w / 2, worldCenter_[1] - h / 2), Vec2F(w, h));
}

inline RectI WorldCamera::world_tile_rect() const {
    RectF screen = world_screen_rect();
    Vec2I min = Vec2I::floor(screen.min());
    Vec2I size = Vec2I::ceil(Vec2F(screenSize_) / (TILE_PIXELS * renderPixelRatio_) +
                             (screen.min() - Vec2F(min)));
    return RectI::with_size(min, size);
}

inline Vec2F WorldCamera::tile_min_screen() const {
    RectF screenRect = world_screen_rect();
    RectI tileRect = world_tile_rect();
    return (Vec2F(tileRect.min()) - screenRect.min()) * (TILE_PIXELS * renderPixelRatio_);
}

inline void WorldCamera::update(float dt) {
    float newPixelRatio = std::lerp(targetPixelRatio_, pixelRatio_, std::exp(-20.0f * dt));
    if (std::abs(newPixelRatio - targetPixelRatio_) < 0.0125f)
        newPixelRatio = targetPixelRatio_;
    if (pixelRatio_ != newPixelRatio) {
        pixelRatio_ = newPixelRatio;
        set_center_world_position(rawWorldCenter_, true);
    }
}

inline void WorldCamera::restore_render_transform(WorldCamera const& displayed) {
    worldCenter_ = displayed.worldCenter_;
    renderPixelRatio_ = displayed.renderPixelRatio_;
}

}  // namespace Star

export module star.world_camera;

export namespace Star {
using ::Star::WorldCamera;
}
