import std;
import star.format;
import star.color;
import star.list;
import star.poly;
import star.line;
import star.drawable;
import star.ref_ptr;
import star.renderer;
import star.asset_texture_group;
import star.drawable_painter;
import star.vector;
import star.rect;
import star.matrix3;

namespace Star {
namespace {
float sprite_light(Drawable const& drawable) {
    using enum Drawable::SpriteEmission;
    if (drawable.spriteEmission == LightSource ||
        (drawable.fullbright && drawable.spriteEmission == FromFullbright))
        return drawable.fullbright ? -RenderVertex::EMISSIVE_MAGNITUDE
                                   : RenderVertex::EMISSIVE_MAGNITUDE;
    return drawable.fullbright ? 0.0f : 1.0f;
}
}  // namespace

DrawablePainter::DrawablePainter(std::shared_ptr<Renderer> renderer,
                                 std::shared_ptr<AssetTextureGroup> textureGroup)
    : renderer_(std::move(renderer)),
      textureGroup_(std::move(textureGroup)) {}

std::expected<void, StarException> DrawablePainter::draw_drawable(Drawable const& drawable) {
    return draw_drawable_projected(drawable, drawable.position, 1.0f, 1.0f);
}

void DrawablePainter::draw_projected_line(
    Drawable::LinePart const& part, Color const& color, bool fullbright, Vec2F position,
    float scale, float lineWidthScale,
    std::optional<std::reference_wrapper<RectF const>> viewport) {
    Vec2F start = part.line.min() * scale + position;
    Vec2F end = part.line.max() * scale + position;
    Vec2F direction = end - start;
    RectF centerBounds;
    if (viewport) {
        centerBounds = RectF(start.piecewise_min(end), start.piecewise_max(end));
        // Reject distant strokes without a square root. Leave rounding slack for
        // normalization and width scaling; only the exact bound decides at the edge.
        constexpr float HALF_WITH_SLACK = 0.5f + 4.0f * std::numeric_limits<float>::epsilon();
        float radius = std::abs(part.width * lineWidthScale) * HALF_WITH_SLACK + 1.0f;
        if (!viewport->get().intersects(centerBounds.padded(radius))) {
            // Relative error bounds on normalization don't apply to subnormal squares.
            float lengthSquared = direction.magnitude_squared();
            if (lengthSquared == 0.0f || lengthSquared >= std::numeric_limits<float>::min())
                return;
        }
    }
    Vec2F left = direction.normalized().rot90() * part.width * lineWidthScale / 2.0f;
    if (viewport && !viewport->get().intersects(centerBounds.padded(left.abs())))
        return;

    auto& primitive =
        renderer_->immediate_primitives().emplace_back(std::in_place_type<RenderQuad>, start + left,
                                                       start - left, end - left, end + left,
                                                       color.to_rgba(), fullbright ? 0.0f : 1.0f);
    if (part.endColor) {
        auto& quad = std::get<RenderQuad>(primitive);
        quad.c.color = quad.d.color = part.endColor->to_rgba();
    }
}

std::expected<void, StarException>
DrawablePainter::draw_drawable_projected(Drawable const& drawable, Vec2F position, float scale,
                                         float lineWidthScale) {
    return draw_drawable_projected(drawable, position, scale, lineWidthScale, drawable.color);
}

std::expected<void, StarException>
DrawablePainter::draw_drawable_projected(Drawable const& drawable, Vec2F position, float scale,
                                         float lineWidthScale, Color const& color) {
    if (drawable.is_line()) {
        draw_projected_line(drawable.line_part(), color, drawable.fullbright, position, scale,
                            lineWidthScale, std::nullopt);
    } else if (drawable.is_poly()) {
        auto const& vertices = drawable.poly_part().poly.vertices();
        auto& primitive =
            renderer_->immediate_primitives().emplace_back(std::in_place_type<RenderPoly>);
        auto& output = std::get<RenderPoly>(primitive).vertexes;
        auto rgba = color.to_rgba();
        output.reserve(vertices.size());
        for (auto const& vertex : vertices)
            output.emplace_back(vertex * scale + position, Vec2F(), rgba, 0.0f);
    } else if (drawable.is_image()) {
        return draw_projected_image_(drawable.image_part(), position, scale, color.to_rgba(),
                                     sprite_light(drawable));
    }
    return {};
}

std::expected<void, StarException>
DrawablePainter::draw_projected_image_(Drawable::ImagePart const& image, Vec2F position,
                                       float scale, Vec4B color, float light) {
    auto texture = textureGroup_->load_texture(image.image);
    if (!texture)
        return std::unexpected(std::move(texture.error()));

    Vec2F size((*texture)->size());
    Vec2F right(size.x(), 0);
    Vec2F top(0, size.y());
    auto transform = image.transformation;
    transform.scale(scale);
    transform[0][2] += position.x();
    transform[1][2] += position.y();
    Vec2F origin(transform[0][2], transform[1][2]);
    renderer_->immediate_primitives().emplace_back(std::in_place_type<RenderQuad>,
                                                   std::move(*texture), origin, Vec2F(),
                                                   transform.transform_point(right), right,
                                                   transform.transform_point(size), size,
                                                   transform.transform_point(top), top, color,
                                                   light);
    return {};
}

void DrawablePainter::cleanup(std::int64_t textureTimeout) {
    textureGroup_->cleanup(textureTimeout);
}

}  // namespace Star
