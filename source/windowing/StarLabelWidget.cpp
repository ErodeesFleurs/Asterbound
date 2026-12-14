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
import star.label_widget;

import star.format;
namespace Star {

LabelWidget::LabelWidget(GuiContext& context, HorizontalAnchor hAnchor, VerticalAnchor vAnchor,
                         std::optional<unsigned> wrapWidth)
    : Widget(context),
      hAnchor_(hAnchor),
      vAnchor_(vAnchor),
      wrapWidth_(wrapWidth) {}

std::expected<std::shared_ptr<LabelWidget>, StarException>
LabelWidget::create(GuiContext& context, String text, Color const& color,
                    HorizontalAnchor const& hAnchor, VerticalAnchor const& vAnchor,
                    std::optional<unsigned> wrapWidth, std::optional<float> lineSpacing) {
    auto widget =
        std::shared_ptr<LabelWidget>(new LabelWidget(context, hAnchor, vAnchor, wrapWidth));
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json("/interface.config:labelTextStyle");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto style = TextStyle::create(*json);
    if (!style)
        return std::unexpected(std::move(style.error()));
    widget->style_ = std::move(*style);
    widget->style_.color = color.to_rgba();
    if (lineSpacing)
        widget->style_.lineSpacing = *lineSpacing;
    auto result = widget->set_text(std::move(text));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return widget;
}

String const& LabelWidget::text() const {
    return text_;
}

std::optional<unsigned> LabelWidget::get_text_char_limit() const {
    return textCharLimit_;
}

std::expected<void, StarException> LabelWidget::set_text(String newText) {
    text_ = std::move(newText);
    return update_text_region_();
}

std::expected<void, StarException> LabelWidget::set_limited_text(String newText,
                                                                unsigned charLimit) {
    text_ = std::move(newText);
    textCharLimit_ = charLimit;
    return update_text_region_();
}

std::expected<void, StarException> LabelWidget::set_font_size(int fontSize) {
    style_.fontSize = fontSize;
    return update_text_region_();
}

void LabelWidget::set_font_mode(FontMode fontMode) {
    style_.shadow = font_mode_to_color(fontMode).to_rgba();
}

void LabelWidget::set_color(Color newColor) {
    style_.color = newColor.to_rgba();
}

std::expected<void, StarException> LabelWidget::set_font(String const& font) {
    style_.font = font;
    return update_text_region_();
}

std::expected<void, StarException> LabelWidget::set_anchor(HorizontalAnchor hAnchor,
                                                           VerticalAnchor vAnchor) {
    hAnchor_ = hAnchor;
    vAnchor_ = vAnchor;
    return update_text_region_();
}

std::expected<void, StarException> LabelWidget::set_wrap_width(std::optional<unsigned> wrapWidth) {
    wrapWidth_ = wrapWidth;
    return update_text_region_();
}

std::expected<void, StarException> LabelWidget::set_line_spacing(std::optional<float> lineSpacing) {
    style_.lineSpacing = lineSpacing.value_or(DEFAULT_LINE_SPACING);
    return update_text_region_();
}

std::expected<void, StarException> LabelWidget::set_directives(String const& directives) {
    style_.directives = directives;
    return update_text_region_();
}

std::expected<void, StarException>
LabelWidget::set_text_char_limit(std::optional<unsigned> charLimit) {
    textCharLimit_ = charLimit;
    return update_text_region_();
}

std::expected<void, StarException> LabelWidget::set_text_style(TextStyle const& textStyle) {
    style_ = textStyle;
    return update_text_region_();
}

RectI LabelWidget::relative_bound_rect() const {
    return RectI(textRegion_).translated(relative_position());
}

RectI LabelWidget::get_scissor_rect() const {
    return no_scissor();
}

std::expected<void, StarException> LabelWidget::render_impl() {
    auto style = context().set_text_style(style_);
    if (!style)
        return std::unexpected(std::move(style.error()));
    auto result = context().render_interface_text(text_, {Vec2F(screen_position()), hAnchor_,
                                                          vAnchor_, wrapWidth_, textCharLimit_});
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> LabelWidget::update_text_region_() {
    auto style = context().set_text_style(style_);
    if (!style)
        return std::unexpected(std::move(style.error()));
    auto region = context().determine_interface_text_size(text_, {Vec2F(), hAnchor_, vAnchor_,
                                                                  wrapWidth_, textCharLimit_});
    if (!region)
        return std::unexpected(std::move(region.error()));
    textRegion_ = RectI(*region);
    set_size(textRegion_.size());
    return {};
}

}  // namespace Star
