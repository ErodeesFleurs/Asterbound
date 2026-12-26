import star.format;
import star.json;
import star.json_codec;
import star.json_extra;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.string;
import star.poly;
import star.color;
import star.data_stream_extra;
import star.ordered_map;
import star.bi_map;
import star.io_device;
import star.ref_ptr;
import star.vector;
import star.game_types;
import star.logging;
import star.listener;
import std;

import star.drawable;
import star.assets;

import star.image_metadata_database;

import star.matrix3;
import star.line;
namespace Star {

static std::expected<void, StarException>
preserve_image_center(ImageMetadataDatabase const& imageMetadata, AssetPath const& original,
                      AssetPath const& candidate, Mat3F& transformation) {
    auto oldSize = imageMetadata.image_size(original);
    if (!oldSize)
        return std::unexpected(std::move(oldSize.error()));
    auto newSize = imageMetadata.image_size(candidate);
    if (!newSize)
        return std::unexpected(std::move(newSize.error()));
    if (*oldSize != *newSize)
        transformation *= Mat3F::translation((Vec2F(*oldSize) - Vec2F(*newSize)) / 2);
    return {};
}

std::expected<Drawable, StarException>
Drawable::with_directives(ImageMetadataDatabase const& imageMetadata,
                          Directives const& directives) const {
    std::expected<Drawable, StarException> result(std::in_place, *this);
    if (!directives.empty()) {
        auto& image = result->image_part();
        image.image.directives += directives;
        if (auto centered = preserve_image_center(imageMetadata, image_part().image, image.image,
                                                  image.transformation);
            !centered)
            return std::unexpected(std::move(centered.error()));
    }
    return result;
}

static std::expected<std::reference_wrapper<Drawable::ImagePart>, StarException>
commit_centered_directives(Drawable::ImagePart& part, ImageMetadataDatabase const& imageMetadata,
                           AssetPath&& candidate) {
    if (auto centered =
            preserve_image_center(imageMetadata, part.image, candidate, part.transformation);
        !centered)
        return std::unexpected(std::move(centered.error()));
    part.image.directives = std::move(candidate.directives);
    return std::ref(part);
}

template <std::invocable<DirectivesGroup&> Append>
static std::expected<std::reference_wrapper<Drawable::ImagePart>, StarException>
append_image_directives(Drawable::ImagePart& part, ImageMetadataDatabase const& imageMetadata,
                        bool keepCenter, Append append) {
    if (!keepCenter) {
        append(part.image.directives);
        return std::ref(part);
    }
    auto candidate = part.image;
    append(candidate.directives);
    return commit_centered_directives(part, imageMetadata, std::move(candidate));
}

std::expected<std::reference_wrapper<Drawable::ImagePart>, StarException>
Drawable::ImagePart::add_directives(ImageMetadataDatabase const& imageMetadata,
                                    Directives const& directives, bool keepCenter) {
    if (directives.empty())
        return std::ref(*this);
    return append_image_directives(*this, imageMetadata, keepCenter,
                                   [&](DirectivesGroup& target) { target += directives; });
}

std::expected<std::reference_wrapper<Drawable::ImagePart>, StarException>
Drawable::ImagePart::add_directives_group(ImageMetadataDatabase const& imageMetadata,
                                          DirectivesGroup const& directives, bool keepCenter) {
    if (directives.empty())
        return std::ref(*this);
    return append_image_directives(*this, imageMetadata, keepCenter, [&](DirectivesGroup& target) {
        // An uncentered self-append may reallocate the source list.
        auto const& source = directives.list();
        for (std::size_t i = 0, count = source.size(); i < count; ++i)
            target += source[i];
    });
}

std::expected<std::reference_wrapper<Drawable::ImagePart>, StarException>
Drawable::ImagePart::remove_directives(ImageMetadataDatabase const& imageMetadata,
                                       bool keepCenter) {
    if (image.directives.empty())
        return std::ref(*this);
    if (!keepCenter) {
        image.directives.clear();
        return std::ref(*this);
    }
    AssetPath candidate{image.basePath, image.subPath, {}};
    candidate.referrer = image.referrer;
    candidate.render = image.render;
    candidate.script = image.script;
    return commit_centered_directives(*this, imageMetadata, std::move(candidate));
}

Drawable Drawable::make_line(Line2F const& line, float lineWidth, Color const& color,
                             Vec2F const& position) {
    Drawable drawable;
    drawable.part = LinePart{line, lineWidth, {}};
    drawable.color = color;
    drawable.position = position;

    return drawable;
}

Drawable Drawable::make_poly(PolyF poly, Color const& color, Vec2F const& position) {
    Drawable drawable;
    drawable.part = PolyPart{std::move(poly)};
    drawable.color = color;
    drawable.position = position;

    return drawable;
}

static std::expected<Drawable, StarException>
make_image_drawable(ImageMetadataDatabase const& imageMetadata, AssetPath&& image, float pixelSize,
                    bool centered, Vec2F const& position, std::span<Directives const> processing,
                    Color const& color) {
    if (!image.referrer)
        image.referrer = AssetReferenceScope::current();
    AssetRenderScope::capture(image.render);
    if (!image.script)
        image.script = ImageScriptScope::current();
    Mat3F transformation = Mat3F::identity();
    Vec2F originalSize;
    if (centered || !processing.empty()) {
        auto size = imageMetadata.image_size(image);
        if (!size)
            return std::unexpected(std::move(size.error()));
        originalSize = Vec2F(*size);
        if (centered)
            transformation.translate(-originalSize / 2);
    }

    if (pixelSize != 1.0f)
        transformation.scale(pixelSize);

    if (!processing.empty()) {
        for (auto const& directives : processing)
            image.directives += directives;
        auto processedSize = imageMetadata.image_size(image);
        if (!processedSize)
            return std::unexpected(std::move(processedSize.error()));
        transformation *= Mat3F::translation((originalSize - Vec2F(*processedSize)) / 2);
    }

    Drawable drawable;
    drawable.part = Drawable::ImagePart{std::move(image), std::move(transformation)};
    drawable.position = position;
    drawable.color = color;

    return drawable;
}

std::expected<Drawable, StarException>
Drawable::make_image(ImageMetadataDatabase const& imageMetadata, AssetPath image, float pixelSize,
                     bool centered, Vec2F const& position, Color const& color) {
    return make_image_drawable(imageMetadata, std::move(image), pixelSize, centered, position, {},
                               color);
}

std::expected<Drawable, StarException>
Drawable::make_animation_image(ImageMetadataDatabase const& imageMetadata, AssetPath image,
                               float pixelSize, bool centered, Vec2F const& position,
                               DirectivesGroup const& processing, Color const& color) {
    return make_image_drawable(imageMetadata, std::move(image), pixelSize, centered, position,
                               processing.list(), color);
}

void Drawable::translate_all(std::span<Drawable> drawables, Vec2F const& translation) {
    for (auto& drawable : drawables)
        drawable.translate(translation);
}

void Drawable::rotate_all(std::span<Drawable> drawables, float rotation,
                          Vec2F const& rotationCenter) {
    for (auto& drawable : drawables)
        drawable.rotate(rotation, rotationCenter);
}

void Drawable::scale_all(std::span<Drawable> drawables, float scaling, Vec2F const& scaleCenter) {
    scale_all(drawables, Vec2F::filled(scaling), scaleCenter);
}

void Drawable::scale_all(std::span<Drawable> drawables, Vec2F const& scaling,
                         Vec2F const& scaleCenter) {
    for (auto& drawable : drawables)
        drawable.scale(scaling, scaleCenter);
}

void Drawable::transform_all(std::span<Drawable> drawables, Mat3F const& transformation) {
    for (auto& drawable : drawables)
        drawable.transform(transformation);
}

void Drawable::rebase_all(std::span<Drawable> drawables, Vec2F const& newBase) {
    for (auto& drawable : drawables)
        drawable.rebase(newBase);
}

[[nodiscard]] std::expected<RectF, StarException>
Drawable::bound_box_all(ImageMetadataDatabase const& imageMetadata,
                        std::span<Drawable const> drawables, bool cropImages) {
    RectF result = RectF::null();
    for (auto const& drawable : drawables) {
        auto bounds = drawable.bound_box(imageMetadata, cropImages);
        if (!bounds)
            return std::unexpected(std::move(bounds.error()));
        result.combine(*bounds);
    }
    return result;
}

Drawable::Drawable() : color(Color::PALETTE_WHITE), fullbright(false) {}

std::expected<Drawable, StarException> Drawable::create(ImageMetadataDatabase const& imageMetadata,
                                                        Json const& json) {
    Drawable drawable;
    auto line = json.opt("line");
    if (!line)
        return std::unexpected(std::move(line.error()));
    if (*line) {
        auto geometry = json_decode<Line2F>(**line);
        if (!geometry)
            return std::unexpected(std::move(geometry.error()));
        auto width = json.get<float>("width");
        if (!width)
            return std::unexpected(std::move(width.error()));
        LinePart part{*geometry, *width, {}};
        auto endColor = json.opt("endColor");
        if (!endColor)
            return std::unexpected(std::move(endColor.error()));
        if (*endColor) {
            auto value = json_decode<Color>(**endColor);
            if (!value)
                return std::unexpected(std::move(value.error()));
            part.endColor = *value;
        }
        drawable.part = std::move(part);
    } else {
        auto poly = json.opt("poly");
        if (!poly)
            return std::unexpected(std::move(poly.error()));
        if (*poly) {
            auto geometry = json_decode<PolyF>(**poly);
            if (!geometry)
                return std::unexpected(std::move(geometry.error()));
            drawable.part = PolyPart{std::move(*geometry)};
        } else {
            auto image = json.opt("image");
            if (!image)
                return std::unexpected(std::move(image.error()));
            if (*image) {
                auto imageString = (**image).as<String>();
                if (!imageString)
                    return std::unexpected(std::move(imageString.error()));
                AssetPath imagePath(std::move(*imageString));
                imagePath.referrer = AssetReferenceScope::current();
                imagePath.render = AssetRenderScope::current();
                Mat3F transformation = Mat3F::identity();
                auto transformationConfig = json.opt("transformation");
                if (!transformationConfig)
                    return std::unexpected(std::move(transformationConfig.error()));
                if (*transformationConfig) {
                    auto matrix = json_decode<Mat3F>(**transformationConfig);
                    if (!matrix)
                        return std::unexpected(std::move(matrix.error()));
                    transformation = *matrix;
                } else {
                    auto centered = json.get<bool>("centered", true);
                    if (!centered)
                        return std::unexpected(std::move(centered.error()));
                    if (*centered) {
                        auto size = imageMetadata.image_size(imagePath);
                        if (!size)
                            return std::unexpected(std::move(size.error()));
                        transformation.translate(-Vec2F(*size) / 2);
                    }
                    auto rotation = json.opt<float>("rotation");
                    if (!rotation)
                        return std::unexpected(std::move(rotation.error()));
                    if (*rotation)
                        transformation.rotate(**rotation);
                    auto mirrored = json.get<bool>("mirrored", false);
                    if (!mirrored)
                        return std::unexpected(std::move(mirrored.error()));
                    if (*mirrored)
                        transformation.scale(Vec2F(-1, 1));
                    auto scale = json.opt<float>("scale");
                    if (!scale)
                        return std::unexpected(std::move(scale.error()));
                    if (*scale)
                        transformation.scale(**scale);
                }
                drawable.part = ImagePart{std::move(imagePath), std::move(transformation)};
            }
        }
    }
    auto position = json.opt("position");
    if (!position)
        return std::unexpected(std::move(position.error()));
    if (*position) {
        auto value = json_decode<Vec2F>(**position);
        if (!value)
            return std::unexpected(std::move(value.error()));
        drawable.position = *value;
    }
    auto color = json.opt("color");
    if (!color)
        return std::unexpected(std::move(color.error()));
    if (*color) {
        auto value = json_decode<Color>(**color);
        if (!value)
            return std::unexpected(std::move(value.error()));
        drawable.color = *value;
    }
    auto fullbright = json.get<bool>("fullbright", false);
    if (!fullbright)
        return std::unexpected(std::move(fullbright.error()));
    drawable.fullbright = *fullbright;
    return drawable;
}

std::expected<Json, StarException> Drawable::to_json() const {
    JsonObject json;
    if (std::holds_alternative<LinePart>(part)) {
        auto const& line = std::get<LinePart>(part);
        json.set("line", json_from_line2f(line.line));
        json.set("width", line.width);
        if (line.endColor)
            json.set("endColor", json_from_color(*line.endColor));
    } else if (std::holds_alternative<PolyPart>(part)) {
        json.set("poly", json_from_polyf(std::get<PolyPart>(part).poly));
    } else if (std::holds_alternative<ImagePart>(part)) {
        auto const& image = std::get<ImagePart>(part);
        json.set("image", AssetPath::join(image.image));
        json.set("transformation", json_from_mat3f(image.transformation));
    }
    json.set("position", json_from_vec2f(position));
    json.set("color", json_from_color(color));
    json.set("fullbright", fullbright);
    return json;
}

void Drawable::translate(Vec2F const& translation) {
    position += translation;
}

void Drawable::rotate(float rotation, Vec2F const& rotationCenter) {
    if (std::holds_alternative<LinePart>(part))
        std::get<LinePart>(part).line.rotate(rotation);
    else if (std::holds_alternative<PolyPart>(part))
        std::get<PolyPart>(part).poly.rotate(rotation);
    else if (std::holds_alternative<ImagePart>(part))
        std::get<ImagePart>(part).transformation.rotate(rotation);

    position = (position - rotationCenter).rotate(rotation) + rotationCenter;
}

void Drawable::scale(float scaling, Vec2F const& scaleCenter) {
    scale(Vec2F::filled(scaling), scaleCenter);
}

void Drawable::scale(Vec2F const& scaling, Vec2F const& scaleCenter) {
    if (std::holds_alternative<LinePart>(part))
        std::get<LinePart>(part).line.scale(scaling);
    else if (std::holds_alternative<PolyPart>(part))
        std::get<PolyPart>(part).poly.scale(scaling);
    else if (std::holds_alternative<ImagePart>(part))
        std::get<ImagePart>(part).transformation.scale(scaling);

    position = (position - scaleCenter).piecewise_multiply(scaling) + scaleCenter;
}

void Drawable::transform(Mat3F const& transformation) {
    Vec2F localTranslation = transformation.transform_point(Vec2F());
    Mat3F localTransform = Mat3F::translation(-localTranslation) * transformation;

    if (std::holds_alternative<LinePart>(part))
        std::get<LinePart>(part).line.transform(localTransform);
    else if (std::holds_alternative<PolyPart>(part))
        std::get<PolyPart>(part).poly.transform(localTransform);
    else if (std::holds_alternative<ImagePart>(part)) {
        auto& image = std::get<ImagePart>(part);
        image.transformation = localTransform * image.transformation;
    }

    position = transformation.transform_point(position);
}

void Drawable::rebase(Vec2F const& newBase) {
    if (std::holds_alternative<LinePart>(part))
        std::get<LinePart>(part).line.translate(position - newBase);
    else if (std::holds_alternative<PolyPart>(part))
        std::get<PolyPart>(part).poly.translate(position - newBase);
    else if (std::holds_alternative<ImagePart>(part))
        std::get<ImagePart>(part).transformation.translate(position - newBase);

    position = newBase;
}

std::expected<RectF, StarException>
Drawable::local_bound_box(ImageMetadataDatabase const& imageMetadata, bool cropImages) const {
    if (is_line()) {
        auto const& line = line_part().line;
        return RectF::bound_box_of(line.min(), line.max());
    }
    if (is_poly())
        return poly_part().poly.bounding_box();
    if (!is_image())
        return RectF::null();

    auto const& image = image_part();
    RectF region;
    if (cropImages) {
        auto occupied = imageMetadata.non_empty_region(image.image);
        if (!occupied)
            return std::unexpected(std::move(occupied.error()));
        if (occupied->is_null())
            return RectF::null();
        region = RectF(*occupied);
    } else {
        auto size = imageMetadata.image_size(image.image);
        if (!size)
            return std::unexpected(std::move(size.error()));
        region = RectF({}, Vec2F(*size));
    }

    return image.transformed_bounds(region);
}

RectF Drawable::ImagePart::transformed_bounds(RectF const& region) const {
    auto const& transform = transformation;
    RectF bounds(transform.transform_point(region.min()), transform.transform_point(region.max()));
    bounds.make_positive();
    // Opposite corners suffice for translations and signed axis-aligned scales.
    if (transform[0][1] != 0 || transform[1][0] != 0) {
        bounds.combine(transform.transform_point(Vec2F(region.x_max(), region.y_min())));
        bounds.combine(transform.transform_point(Vec2F(region.x_min(), region.y_max())));
    }
    return bounds;
}

std::expected<RectF, StarException> Drawable::bound_box(ImageMetadataDatabase const& imageMetadata,
                                                        bool cropImages) const {
    auto bounds = local_bound_box(imageMetadata, cropImages);
    if (bounds && !bounds->is_null())
        bounds->translate(position);
    return bounds;
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, Drawable::LinePart& line) {
    return ds >> line.line >> line.width;
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, Drawable::LinePart const& line) {
    return ds << line.line << line.width;
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, Drawable::PolyPart& poly) {
    return ds >> poly.poly;
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, Drawable::PolyPart const& poly) {
    return ds << poly.poly;
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, Drawable::ImagePart& image) {
    return ds >> image.image >> image.transformation;
}

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, Drawable::ImagePart const& image) {
    return ds << image.image << image.transformation;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            Drawable& drawable) {
    return ds >> drawable.part >> drawable.position >> drawable.color >> drawable.fullbright;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, Drawable const& drawable) {
    return ds << drawable.part << drawable.position << drawable.color << drawable.fullbright;
}

}  // namespace Star
