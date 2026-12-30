module;

import std;
import star.world_geometry;
import star.vector;
import star.game_types;

import star.rect;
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
    // potentially an infinite number of screen coordinates. Return the one
    // closest to the center of the screen.
    Vec2F world_to_screen(Vec2F worldCoord) const;

    // Screen coordinates use the same upward-positive Y axis as world coordinates.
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
    void begin_update(Vec2U screenSize);
    void set_render_interpolation(float interpolation);
    void reset_presentation();

    struct RenderTransform {
        WorldGeometry geometry;
        Vec2U screenSize;
        Vec2F center;
        float pixelRatio = 1.0f;
    };
    RenderTransform render_transform() const;
    void restore_render_transform(RenderTransform const& displayed);
private:
    void update_render_position_(Vec2F position, bool force);

    WorldGeometry worldGeometry_;
    Vec2U screenSize_;
    float pixelRatio_ = 1.0f;
    float targetPixelRatio_ = 1.0f;
    RenderTransform render_;
    Vec2F rawWorldCenter_;
    Vec2F previousWorldCenter_;
    float previousPixelRatio_ = 1.0f;
    bool presentationValid_ = false;
};

inline void WorldCamera::set_screen_size(Vec2U screenSize) {
    render_.screenSize = screenSize_ = screenSize;
}

inline Vec2U WorldCamera::screen_size() const {
    return render_.screenSize;
}

inline void WorldCamera::set_target_pixel_ratio(float targetPixelRatio) {
    targetPixelRatio_ = targetPixelRatio;
}

inline void WorldCamera::set_pixel_ratio(float pixelRatio) {
    pixelRatio_ = targetPixelRatio_ = render_.pixelRatio = previousPixelRatio_ = pixelRatio;
    update_render_position_(rawWorldCenter_, true);
}

inline float WorldCamera::pixel_ratio() const {
    return render_.pixelRatio;
}

inline void WorldCamera::set_world_geometry(WorldGeometry geometry) {
    if (worldGeometry_ != geometry)
        presentationValid_ = false;
    render_.geometry = worldGeometry_ = geometry;
}

inline WorldGeometry WorldCamera::world_geometry() const {
    return render_.geometry;
}

inline Vec2F WorldCamera::center_world_position() const {
    return render_.center;
}

inline Vec2F WorldCamera::world_to_screen(Vec2F worldCoord) const {
    auto wrapped = render_.geometry.nearest_to(render_.center, worldCoord);
    float scale = TILE_PIXELS * render_.pixelRatio;
    auto project = [&](unsigned axis) {
        double const midpoint = static_cast<float>(render_.screenSize[axis]) / 2.0;
        return static_cast<float>((wrapped[axis] - render_.center[axis]) * scale + midpoint);
    };
    return Vec2F(project(0), project(1));
}

inline Vec2F WorldCamera::screen_to_world(Vec2F screen) const {
    float scale = TILE_PIXELS * render_.pixelRatio;
    auto unproject = [&](unsigned axis) {
        double const midpoint = static_cast<float>(render_.screenSize[axis]) / 2.0;
        return static_cast<float>((screen[axis] - midpoint) / scale + render_.center[axis]);
    };
    return Vec2F(unproject(0), unproject(1));
}

inline RectF WorldCamera::world_screen_rect() const {
    Vec2F size = Vec2F(render_.screenSize) / (TILE_PIXELS * render_.pixelRatio);
    return RectF::with_size(render_.center - size / 2.0f, size);
}

inline RectI WorldCamera::world_tile_rect() const {
    RectF screen = world_screen_rect();
    Vec2I min = Vec2I::floor(screen.min());
    Vec2I size = Vec2I::ceil(Vec2F(render_.screenSize) / (TILE_PIXELS * render_.pixelRatio) +
                             (screen.min() - Vec2F(min)));
    return RectI::with_size(min, size);
}

inline Vec2F WorldCamera::tile_min_screen() const {
    auto screenMin = world_screen_rect().min();
    return (Vec2F(Vec2I::floor(screenMin)) - screenMin) * (TILE_PIXELS * render_.pixelRatio);
}

inline void WorldCamera::update(float dt) {
    if (pixelRatio_ == targetPixelRatio_)
        return;
    float newPixelRatio = std::lerp(targetPixelRatio_, pixelRatio_, std::exp(-20.0f * dt));
    if (std::abs(newPixelRatio - targetPixelRatio_) < 0.0125f)
        newPixelRatio = targetPixelRatio_;
    if (pixelRatio_ != newPixelRatio) {
        pixelRatio_ = newPixelRatio;
        set_center_world_position(rawWorldCenter_, true);
    }
}

inline WorldCamera::RenderTransform WorldCamera::render_transform() const {
    return render_;
}

inline void WorldCamera::restore_render_transform(RenderTransform const& displayed) {
    render_ = displayed;
}

}  // namespace Star

export module star.world_camera;

export namespace Star {
using ::Star::WorldCamera;
}
