import std;
import star.json;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.image_widget;

import star.format;
namespace Star {

std::expected<std::shared_ptr<ImageWidget>, StarException>
ImageWidget::create(GuiContext& context, String const& image) {
    auto widget = std::shared_ptr<ImageWidget>(new ImageWidget(context));
    auto result = widget->set_image(image);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return widget;
}

ImageWidget::ImageWidget(GuiContext& context) : Widget(context) {
    centered_ = false;
    trim_ = false;
    scale_ = 1;
    rotation_ = 0;
    maxSize_ = Vec2I{4096, 4096};
    minSize_ = Vec2I{0, 0};
    offset_ = Vec2I{0, 0};
}

std::expected<void, StarException> ImageWidget::render_impl() {
    auto screenPos = screen_position();
    for (auto const& drawable : drawables_) {
        auto result =
            context().draw_drawable(drawable,
                                    Vec2F(screenPos) * context().interface_scale() + Vec2F(offset_),
                                    context().interface_scale(), Vec4B::filled(255));
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

bool ImageWidget::interactive() const {
    return false;
}

std::expected<void, StarException> ImageWidget::set_image(String const& image) {
    if (image.empty())
        return set_drawables({});
    auto metadata = context().root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto drawable = Drawable::make_image(**metadata, image, 1.0f, false, Vec2F());
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    return set_drawables({std::move(*drawable)});
}

std::expected<void, StarException> ImageWidget::set_scale(float scale) {
    scale_ = scale;
    return transform_drawables_();
}

std::expected<void, StarException> ImageWidget::set_rotation(float rotation) {
    rotation_ = rotation;
    return transform_drawables_();
}

std::expected<String, StarException> ImageWidget::image() const {
    if (!drawables_.empty() && !drawables_[0].is_image())
        return std::unexpected(GuiException("Image widget drawable is not an image"));
    if (drawables_.empty())
        return "";
    else
        return AssetPath::join(drawables_[0].image_part().image);
}

std::expected<void, StarException> ImageWidget::set_drawables(List<Drawable> drawables) {
    baseDrawables_ = std::move(drawables);
    return transform_drawables_();
}

Vec2I ImageWidget::offset() {
    return offset_;
}

void ImageWidget::set_offset(Vec2I const& offset) {
    offset_ = offset;
}

bool ImageWidget::centered() {
    return centered_;
}

std::expected<void, StarException> ImageWidget::set_centered(bool centered) {
    centered_ = centered;
    return transform_drawables_();
}

bool ImageWidget::trim() {
    return trim_;
}

std::expected<void, StarException> ImageWidget::set_trim(bool trim) {
    trim_ = trim;
    return transform_drawables_();
}

std::expected<void, StarException> ImageWidget::set_max_size(Vec2I const& size) {
    maxSize_ = size;
    return transform_drawables_();
}

std::expected<void, StarException> ImageWidget::set_min_size(Vec2I const& size) {
    minSize_ = size;
    return transform_drawables_();
}

RectI ImageWidget::screen_bound_rect() const {
    RectI base = RectI::with_size(screen_position(), size());
    if (centered_) {
        base.translate(-Vec2I::floor(size() / 2));
    }

    return base;
}

std::expected<void, StarException> ImageWidget::transform_drawables_() {
    drawables_ = baseDrawables_;

    if (rotation_ != 0)
        Drawable::rotate_all(drawables_, rotation_);

    auto metadata = context().root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto bounds = Drawable::bound_box_all(**metadata, drawables_, trim_);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    if (centered_ && !bounds->is_null())
        Drawable::translate_all(drawables_, -bounds->center());
    auto size = bounds->is_null() ? Vec2F() : bounds->size().piecewise_max({0, 0});
    if (size[0] && size[1]) {
        if ((size[0] > maxSize_[0]) || (size[1] > maxSize_[1])) {
            scale_ = std::min(maxSize_[0] / size[0], maxSize_[1] / size[1]);
        } else if ((size[0] < minSize_[0]) || (size[1] < minSize_[1])) {
            scale_ = std::min(minSize_[0] / size[0], minSize_[1] / size[1]);
        }
    }

    Drawable::scale_all(drawables_, scale_);

    set_size(Vec2I((size * scale_).ceil()));
    return {};
}

}  // namespace Star
