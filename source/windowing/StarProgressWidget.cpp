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
import star.lexical_cast;
import star.interpolation;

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
import star.progress_widget;

import star.format;
namespace Star {

std::expected<std::shared_ptr<ProgressWidget>, StarException>
ProgressWidget::create(GuiContext& context, String const& background, String const& overlay,
                       ImageStretchSet progressSet, GuiDirection direction) {
    auto widget = std::shared_ptr<ProgressWidget>(
        new ProgressWidget(context, background, overlay, std::move(progressSet), direction));
    if (!background.empty() || !overlay.empty()) {
        auto size =
            context.texture_size(!background.empty() ? widget->background : widget->overlay);
        if (!size)
            return std::unexpected(std::move(size.error()));
        widget->set_size(Vec2I(*size));
    }
    return widget;
}

ProgressWidget::ProgressWidget(GuiContext& context, String const& background, String const& overlay,
                               ImageStretchSet progressSet, GuiDirection direction)
    : Widget(context),
      background(background),
      overlay(overlay),
      bar(std::move(progressSet)),
      direction(direction) {}

std::expected<void, StarException> ProgressWidget::render_impl() {
    RectF const bounds{screen_bound_rect()};
    RectF const uv{{}, Vec2F(size())};
    if (!background.basePath.empty()) {
        if (auto drawn = context().draw_interface_quad(background, uv, bounds); !drawn)
            return drawn;
    }

    auto filled = bounds;
    auto const axis = direction_axis(direction);
    float const progress{maxLevel > 0 ? progressLevel / maxLevel : 1.0f};
    filled.max()[axis] = lerp(progress, bounds.min()[axis], bounds.max()[axis]);
    auto drawn = context().draw_image_stretch_set(bar, filled, direction, color.to_rgba());
    if (!drawn || overlay.basePath.empty())
        return drawn;
    return context().draw_interface_quad(overlay, uv, bounds);
}

void ProgressWidget::set_current_progress_level(float amount) {
    progressLevel = amount;
}

void ProgressWidget::set_max_progress_level(float amount) {
    maxLevel = amount;
}

void ProgressWidget::set_color(Color const& newColor) {
    color = newColor;
}

void ProgressWidget::set_overlay(String const& newOverlay) {
    overlay = newOverlay;
}

}  // namespace Star
