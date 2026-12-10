import std;
import star.format;
import star.json;
import star.string;
import star.data_stream;
import star.poly;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.drawable;
import star.image;
import star.bi_map;
import star.ref_ptr;
import star.renderer;
import star.listener;
import star.asset_texture_group;
import star.drawable_painter;

import star.vector;
import star.rect;
import star.matrix3;
namespace Star {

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
    if (drawable.is_line()) {
        draw_projected_line(drawable.line_part(), drawable.color, drawable.fullbright, position,
                            scale, lineWidthScale, std::nullopt);
    } else if (drawable.is_poly()) {
        auto const& vertices = drawable.poly_part().poly.vertices();
        auto& primitive =
            renderer_->immediate_primitives().emplace_back(std::in_place_type<RenderPoly>);
        auto& output = std::get<RenderPoly>(primitive).vertexes;
        Vec4B color = drawable.color.to_rgba();
        output.reserve(vertices.size());
        for (auto const& vertex : vertices)
            output.emplace_back(vertex * scale + position, Vec2F(), color, 0.0f);
    } else if (drawable.is_image()) {
        auto const& imagePart = drawable.image_part();
        auto loaded = textureGroup_->load_texture(imagePart.image);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        TexturePtr texture = std::move(*loaded);

        Vec2F textureSize(texture->size());
        Mat3F transformation = imagePart.transformation;
        transformation.scale(Vec2F::filled(scale));
        Vec2F lowerLeft = {transformation[0][2] += position.x(),
                           transformation[1][2] += position.y()};
        Vec2F lowerRight = transformation.transform_point(Vec2F(textureSize.x(), 0.f));
        Vec2F upperRight = transformation.transform_point(textureSize);
        Vec2F upperLeft = transformation.transform_point(Vec2F(0.f, textureSize.y()));

        float param1 = drawable.fullbright ? 0.0f : 1.0f;
        if (drawable.spriteEmission == Drawable::SpriteEmission::LightSource ||
            (drawable.fullbright &&
             drawable.spriteEmission == Drawable::SpriteEmission::FromFullbright))
            param1 = drawable.fullbright ? -RenderVertex::EMISSIVE_MAGNITUDE
                                         : RenderVertex::EMISSIVE_MAGNITUDE;

        renderer_->immediate_primitives().emplace_back(std::in_place_type<RenderQuad>,
                                                       std::move(texture), lowerLeft, Vec2F{0, 0},
                                                       lowerRight, Vec2F{textureSize[0], 0},
                                                       upperRight,
                                                       Vec2F{textureSize[0], textureSize[1]},
                                                       upperLeft, Vec2F{0, textureSize[1]},
                                                       drawable.color.to_rgba(), param1);
    }
    return {};
}

void DrawablePainter::cleanup(std::int64_t textureTimeout) {
    textureGroup_->cleanup(textureTimeout);
}

}  // namespace Star
