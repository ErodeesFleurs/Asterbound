import std;
import star.format;
import star.vector;
import star.rect;
import star.color;
import star.string;
import star.asset_path;
import star.directives;
import star.math_common;
import star.interpolation;
import star.asset_texture_group;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.progress_widget;

namespace Star {

std::expected<std::shared_ptr<ProgressWidget>, StarException>
ProgressWidget::create(GuiContext& context, String const& background, String const& overlay,
                       ImageStretchSet progressSet, GuiDirection direction) {
    auto widget = std::make_shared<ProgressWidget>(ConstructionKey{}, context, background, overlay,
                                                   std::move(progressSet), direction);
    if (!background.empty() || !overlay.empty()) {
        if (auto sized = widget->refresh_size_(); !sized)
            return std::unexpected(std::move(sized.error()));
    }
    return widget;
}

ProgressWidget::ProgressWidget(ConstructionKey, GuiContext& context, String const& background,
                               String const& overlay, ImageStretchSet&& progressSet,
                               GuiDirection direction)
    : Widget(context),
      background_(background),
      overlay_(overlay),
      bar_(std::move(progressSet)),
      direction_(direction) {}

void ProgressWidget::set_size(Vec2I const& size) {
    imageRevision_.reset();
    Widget::set_size(size);
}

std::expected<void, StarException> ProgressWidget::refresh_size_() {
    auto textures = context().asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto const revision = textures->get().revision();
    if (imageRevision_ == revision)
        return {};
    auto size =
        context().texture_size(ImageStretchSet::has_image(background_) ? background_ : overlay_);
    if (!size)
        return std::unexpected(std::move(size.error()));
    Widget::set_size(Vec2I(*size));
    imageRevision_ = revision;
    return {};
}

std::expected<bool, StarException> ProgressWidget::setup_draw_region(RectI const& region) {
    if (imageRevision_) {
        if (auto sized = refresh_size_(); !sized)
            return std::unexpected(std::move(sized.error()));
    }
    return Widget::setup_draw_region(region);
}

std::expected<void, StarException> ProgressWidget::render_impl() {
    auto const [validMax, validLevel] = classify_finite(maxLevel_, progressLevel_);
    if (!validMax || !validLevel)
        return std::unexpected(GuiContextException("Non-finite progress value"));
    auto& gui = context();
    RectF const bounds{screen_bound_rect()};
    auto layer = [&](AssetPath const& path) {
        return gui.draw_interface_quad(path, RectF({}, Vec2F(size())), bounds);
    };
    if (ImageStretchSet::has_image(background_)) {
        if (auto drawn = layer(background_); !drawn)
            return drawn;
    }
    auto filled = bounds;
    auto const axis = direction_axis(direction_);
    float const progress = maxLevel_ > 0 ? progressLevel_ / maxLevel_ : 1.0f;
    if (!is_finite(progress))
        return std::unexpected(GuiContextException("Progress ratio out of range"));
    filled.max()[axis] = lerp(progress, bounds.min()[axis], bounds.max()[axis]);
    auto drawn = gui.draw_image_stretch_set(bar_, filled, direction_, color_);
    if (!drawn || !ImageStretchSet::has_image(overlay_))
        return drawn;
    return layer(overlay_);
}

void ProgressWidget::set_current_progress_level(float const& amount) {
    progressLevel_ = amount;
}

void ProgressWidget::set_max_progress_level(float const& amount) {
    maxLevel_ = amount;
}

void ProgressWidget::set_color(Color const& color) {
    color_ = color.to_rgba();
}

void ProgressWidget::set_overlay(String const& overlay) {
    if (overlay_.basePath == overlay && !overlay_.subPath && overlay_.directives.empty()) {
        overlay_.script = ImageScriptScope::current();
        return;
    }
    // A flashing replacement is decoration, not a new layout source.
    if (!ImageStretchSet::has_image(background_))
        imageRevision_.reset();
    overlay_ = overlay;
}

}  // namespace Star
