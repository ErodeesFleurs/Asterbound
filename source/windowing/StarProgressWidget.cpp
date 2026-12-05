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
                       ImageStretchSet const& progressSet, GuiDirection direction) {
    auto widget = std::shared_ptr<ProgressWidget>(
        new ProgressWidget(context, background, overlay, progressSet, direction));
    if (!background.empty() || !overlay.empty()) {
        auto size = context.texture_size(!background.empty() ? background : overlay);
        if (!size)
            return std::unexpected(std::move(size.error()));
        widget->set_size(Vec2I(*size));
    }
    return widget;
}

ProgressWidget::ProgressWidget(GuiContext& context, String const& background, String const& overlay,
                               ImageStretchSet const& progressSet, GuiDirection direction)
    : Widget(context),
      background(background),
      overlay(overlay),
      bar(progressSet),
      direction(direction) {

    progressLevel = 0;
    maxLevel = 1;

    color = Color::PALETTE_WHITE;
}

std::expected<void, StarException> ProgressWidget::render_impl() {
    float progress = 1;
    if (maxLevel > 0)
        progress = progressLevel / maxLevel;

    auto shift = [&](float begin, float end, RectF templ) {
        RectF result = templ;

        if (direction == GuiDirection::Horizontal) {
            result.min()[0] = lerp(begin, templ.min()[0], templ.max()[0]);
            result.max()[0] = lerp(end, templ.min()[0], templ.max()[0]);
        } else {
            result.min()[1] = lerp(begin, templ.min()[1], templ.max()[1]);
            result.max()[1] = lerp(end, templ.min()[1], templ.max()[1]);
        }

        return result;
    };

    if (!background.empty()) {
        auto result =
            context().draw_interface_quad(background, shift(0, 1, RectF(Vec2F(), Vec2F(size()))),
                                          shift(0, 1, RectF(screen_bound_rect())));
        if (!result)
            return std::unexpected(std::move(result.error()));
    }

    auto result =
        context().draw_image_stretch_set(bar, shift(0, progress, RectF(screen_bound_rect())),
                                         direction, color.to_rgba());
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!overlay.empty())
        return context().draw_interface_quad(overlay, shift(0, 1, RectF({}, Vec2F(size()))),
                                             shift(0, 1, RectF(screen_bound_rect())));
    return {};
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
