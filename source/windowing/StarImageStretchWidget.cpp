import std;
import star.format;
import star.rect;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.image_stretch_widget;

namespace Star {

ImageStretchWidget::ImageStretchWidget(GuiContext& context, ImageStretchSet&& images,
                                       GuiDirection direction)
    : Widget(context),
      imageStretchSet_(std::move(images)),
      direction_(direction) {}

std::expected<void, StarException> ImageStretchWidget::render_impl() {
    return context().draw_image_stretch_set(imageStretchSet_, RectF(screen_bound_rect()),
                                            direction_);
}

}  // namespace Star
