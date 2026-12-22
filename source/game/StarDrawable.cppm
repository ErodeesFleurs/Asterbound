module;
import star.format;
import std;
import star.json;

import star.string;
import star.data_stream;
import star.poly;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;

import star.vector;
import star.matrix3;
import star.line;
namespace Star {

class ImageMetadataDatabase;

struct Drawable {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, Drawable& drawable);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, Drawable const& drawable);

    struct LinePart {
        Line2F line;
        float width;
        // Local/JSON gradient; legacy network packets carry only the start color.
        std::optional<Color> endColor;
        bool operator==(LinePart const&) const = default;
    };

    struct PolyPart {
        PolyF poly;
        bool operator==(PolyPart const&) const = default;
    };

    struct ImagePart {
        AssetPath image;
        // Transformation of the image in pixel space (0, 0) - (width, height) to
        // the final drawn space
        Mat3F transformation;
        bool operator==(ImagePart const&) const = default;
        RectF transformed_bounds(RectF const& region) const;

        // Add directives to this ImagePart, while optionally keeping the
        // transformed center of the image the same if the directives change the
        // image size.
        [[nodiscard]] std::expected<std::reference_wrapper<ImagePart>, StarException>
        add_directives(ImageMetadataDatabase const& imageMetadata, Directives const& directives,
                       bool keepCenter = false);
        [[nodiscard]] std::expected<std::reference_wrapper<ImagePart>, StarException>
        add_directives_group(ImageMetadataDatabase const& imageMetadata,
                             DirectivesGroup const& directives, bool keepCenter = false);

        // Remove directives from this ImagePart, while optionally keeping the
        // transformed center of the image the same if the directives change the
        // image size.
        [[nodiscard]] std::expected<std::reference_wrapper<ImagePart>, StarException>
        remove_directives(ImageMetadataDatabase const& imageMetadata, bool keepCenter = false);
    };

    static Drawable make_line(Line2F const& line, float lineWidth, Color const& color,
                              Vec2F const& position = Vec2F());
    static Drawable make_poly(PolyF poly, Color const& color, Vec2F const& position = Vec2F());
    [[nodiscard]] static std::expected<Drawable, StarException>
    make_image(ImageMetadataDatabase const& imageMetadata, AssetPath image, float pixelSize,
               bool centered, Vec2F const& position, Color const& color = Color::PALETTE_WHITE);
    [[nodiscard]] static std::expected<Drawable, StarException>
    make_animation_image(ImageMetadataDatabase const& imageMetadata, AssetPath image,
                         float pixelSize, bool centered, Vec2F const& position,
                         DirectivesGroup const& processing, Color const& color);

    static void translate_all(std::span<Drawable> drawables, Vec2F const& translation);
    static void rotate_all(std::span<Drawable> drawables, float rotation,
                           Vec2F const& rotationCenter = Vec2F());
    static void scale_all(std::span<Drawable> drawables, float scaling,
                          Vec2F const& scaleCenter = Vec2F());
    static void scale_all(std::span<Drawable> drawables, Vec2F const& scaling,
                          Vec2F const& scaleCenter = Vec2F());
    static void transform_all(std::span<Drawable> drawables, Mat3F const& transformation);
    static void rebase_all(std::span<Drawable> drawables, Vec2F const& newBase = Vec2F());
    [[nodiscard]] static std::expected<RectF, StarException>
    bound_box_all(ImageMetadataDatabase const& imageMetadata, std::span<Drawable const> drawables,
                  bool cropImages);

    Drawable();
    [[nodiscard]] static std::expected<Drawable, StarException>
    create(ImageMetadataDatabase const& imageMetadata, Json const& json);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    void translate(Vec2F const& translation);
    void rotate(float rotation, Vec2F const& rotationCenter = Vec2F());
    void scale(float scaling, Vec2F const& scaleCenter = Vec2F());
    void scale(Vec2F const& scaling, Vec2F const& scaleCenter = Vec2F());
    void transform(Mat3F const& transformation);

    // Change the base position of a drawable without changing the position that
    // the drawable appears, useful to re-base a set of drawables at the same
    // position so that they will be transformed together with minimal drift
    // between them.
    void rebase(Vec2F const& newBase = Vec2F());

    // Includes the part's transformation, but not the drawable's position.
    [[nodiscard]] std::expected<RectF, StarException>
    local_bound_box(ImageMetadataDatabase const& imageMetadata, bool cropImages) const;
    [[nodiscard]] std::expected<RectF, StarException>
    bound_box(ImageMetadataDatabase const& imageMetadata, bool cropImages) const;

    // Requires an image. The copy keeps the original transformed image center.
    [[nodiscard]] std::expected<Drawable, StarException>
    with_directives(ImageMetadataDatabase const& imageMetadata, Directives const& directives) const;

    bool is_line() const;
    LinePart& line_part();
    LinePart const& line_part() const;

    bool is_poly() const;
    PolyPart& poly_part();
    PolyPart const& poly_part() const;

    bool is_image() const;
    ImagePart& image_part();
    ImagePart const& image_part() const;

    std::variant<std::monostate, LinePart, PolyPart, ImagePart> part;

    Vec2F position;
    Color color;
    bool fullbright;
    // Presentation-only metadata: configured lights can identify a legacy
    // single-sprite lamp; a generated highlight is unlit but not a light.
    enum class SpriteEmission : std::uint8_t { FromFullbright, LightSource, IgnoreFullbright };
    SpriteEmission spriteEmission = SpriteEmission::FromFullbright;
    bool operator==(Drawable const&) const = default;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, Drawable& drawable);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, Drawable const& drawable);

inline bool Drawable::is_line() const {
    return std::holds_alternative<LinePart>(part);
}

inline Drawable::LinePart& Drawable::line_part() {
    return std::get<LinePart>(part);
}

inline Drawable::LinePart const& Drawable::line_part() const {
    return std::get<LinePart>(part);
}

inline bool Drawable::is_poly() const {
    return std::holds_alternative<PolyPart>(part);
}

inline Drawable::PolyPart& Drawable::poly_part() {
    return std::get<PolyPart>(part);
}

inline Drawable::PolyPart const& Drawable::poly_part() const {
    return std::get<PolyPart>(part);
}

inline bool Drawable::is_image() const {
    return std::holds_alternative<ImagePart>(part);
}

inline Drawable::ImagePart& Drawable::image_part() {
    return std::get<ImagePart>(part);
}

inline Drawable::ImagePart const& Drawable::image_part() const {
    return std::get<ImagePart>(part);
}

}  // namespace Star

export module star.drawable;

export namespace Star {
using ::Star::Drawable;
}
