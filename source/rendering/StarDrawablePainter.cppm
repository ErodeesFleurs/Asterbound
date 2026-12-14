module;
import std;
import star.format;
import star.color;
import star.drawable;
import star.renderer;
import star.vector;
import star.rect;
import star.asset_texture_group;

namespace Star {

class DrawablePainter {
public:
    DrawablePainter(std::shared_ptr<Renderer> renderer,
                    std::shared_ptr<AssetTextureGroup> textureGroup);

    [[nodiscard]] std::expected<void, StarException> draw_drawable(Drawable const& drawable);
    // Project a borrowed drawable without copying its asset or directive payload.
    [[nodiscard]] std::expected<void, StarException>
    draw_drawable_projected(Drawable const& drawable, Vec2F position, float scale,
                            float lineWidthScale);
    [[nodiscard]] std::expected<void, StarException>
    draw_drawable_projected(Drawable const& drawable, Vec2F position, float scale,
                            float lineWidthScale, Color const& color);
    // World lines scale their endpoints in tile units but their strokes in pixels.
    void draw_projected_line(Drawable::LinePart const& part, Color const& color, bool fullbright,
                             Vec2F position, float scale, float lineWidthScale,
                             std::optional<std::reference_wrapper<RectF const>> viewport);

    void cleanup(std::int64_t textureTimeout);
private:
    [[nodiscard]] std::expected<void, StarException>
    draw_projected_image_(Drawable::ImagePart const& image, Vec2F position, float scale,
                          Vec4B color, float light);

    std::shared_ptr<Renderer> renderer_;
    std::shared_ptr<AssetTextureGroup> textureGroup_;
};

}  // namespace Star

export module star.drawable_painter;

export namespace Star {
using ::Star::DrawablePainter;
}
