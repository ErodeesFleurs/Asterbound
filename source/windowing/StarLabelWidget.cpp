import std;
import star.format;
import star.math_common;
import star.vector;
import star.rect;
import star.color;
import star.string;
import star.directives;
import star.text;
import star.anchor_types;
import star.text_painter;
import star.gui_context;
import star.widget;
import star.label_widget;

namespace Star {

std::expected<std::shared_ptr<LabelWidget>, StarException>
LabelWidget::create(GuiContext& context, String text, Color const& color, HorizontalAnchor hAnchor,
                    VerticalAnchor vAnchor, std::optional<unsigned> wrapWidth,
                    std::optional<float> lineSpacing) {
    auto style = context.label_style();
    if (!style)
        return std::unexpected(std::move(style.error()));
    style->color = color.to_rgba();
    if (lineSpacing)
        style->lineSpacing = *lineSpacing;
    return create_styled(context, std::move(text), std::move(*style),
                         {Vec2F{}, hAnchor, vAnchor, wrapWidth});
}

std::expected<std::shared_ptr<LabelWidget>, StarException>
LabelWidget::create_styled(GuiContext& context, String text, TextStyle style,
                           TextPositioning positioning) {
    auto label = std::shared_ptr<LabelWidget>(new LabelWidget(context));
    label->text_ = std::move(text);
    label->style_ = std::move(style);
    positioning.pos = {};
    label->positioning_ = positioning;
    if (auto measured = label->refresh_layout(); !measured)
        return std::unexpected(std::move(measured.error()));
    return label;
}

std::expected<void, StarException> LabelWidget::set_text(String const& text) {
    auto result = measure_(text, style_, positioning_);
    if (result && text != text_)
        text_ = text;
    return result;
}

std::expected<void, StarException> LabelWidget::set_text(String&& text) {
    auto result = measure_(text, style_, positioning_);
    if (result)
        text_ = std::move(text);
    return result;
}

std::expected<void, StarException> LabelWidget::set_limited_text(String text, unsigned limit) {
    auto position = positioning_;
    position.charLimit = limit;
    auto result = measure_(text, style_, position);
    if (result) {
        text_ = std::move(text);
        positioning_ = position;
    }
    return result;
}

std::expected<void, StarException> LabelWidget::set_font_size(int size) {
    if (size <= 0)
        return std::unexpected(StarException("Invalid label font size"));
    if (style_.fontSize == static_cast<unsigned>(size))
        return measure_(text_, style_, positioning_);
    auto style = style_;
    style.fontSize = static_cast<unsigned>(size);
    return set_text_style(style);
}

void LabelWidget::set_font_mode(FontMode mode) {
    style_.shadow = font_mode_to_color(mode).to_rgba();
}

void LabelWidget::set_color(Color color) {
    style_.color = color.to_rgba();
}

std::expected<void, StarException> LabelWidget::set_font(String const& font) {
    if (style_.font == font)
        return measure_(text_, style_, positioning_);
    auto style = style_;
    style.font = font;
    return set_text_style(style);
}

std::expected<void, StarException> LabelWidget::set_anchor(HorizontalAnchor horizontal,
                                                           VerticalAnchor vertical) {
    auto position = positioning_;
    position.hAnchor = horizontal;
    position.vAnchor = vertical;
    return set_positioning_(position);
}

std::expected<void, StarException> LabelWidget::set_wrap_width(std::optional<unsigned> width) {
    auto position = positioning_;
    position.wrapWidth = width;
    return set_positioning_(position);
}

std::expected<void, StarException> LabelWidget::set_line_spacing(std::optional<float> spacing) {
    if (style_.lineSpacing == spacing.value_or(DEFAULT_LINE_SPACING))
        return measure_(text_, style_, positioning_);
    auto style = style_;
    style.lineSpacing = spacing.value_or(DEFAULT_LINE_SPACING);
    return set_text_style(style);
}

std::expected<void, StarException> LabelWidget::set_directives(String const& directives) {
    auto result = measure_(text_, style_, positioning_);
    if (result)
        style_.directives = directives;
    return result;
}

std::expected<void, StarException> LabelWidget::set_text_char_limit(std::optional<unsigned> limit) {
    auto position = positioning_;
    position.charLimit = limit;
    return set_positioning_(position);
}

std::expected<void, StarException> LabelWidget::set_positioning_(TextPositioning const& position) {
    auto result = measure_(text_, style_, position);
    if (result)
        positioning_ = position;
    return result;
}

std::expected<void, StarException> LabelWidget::set_text_style(TextStyle const& style) {
    auto result = measure_(text_, style, positioning_);
    if (result)
        style_ = style;
    return result;
}

RectI LabelWidget::local_bound_rect() const {
    return textRegion_;
}

RectI LabelWidget::get_scissor_rect() const {
    return no_scissor();
}

std::expected<void, StarException> LabelWidget::render_impl() {
    if (auto result = refresh_layout(); !result)
        return result;
    auto style = context().set_text_style(style_, scale_);
    if (!style)
        return std::unexpected(std::move(style.error()));
    if (text_.empty())
        return {};
    auto result =
        context().render_interface_text(text_, positioning_.translated(Vec2F(screen_position())));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> LabelWidget::refresh_layout() {
    return measure_(text_, style_, positioning_, true);
}

std::expected<void, StarException> LabelWidget::measure_(String const& text, TextStyle const& style,
                                                         TextPositioning const& position,
                                                         bool refresh) {
    auto& gui = context();
    auto painter = gui.text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    auto revision = painter->get().font_revision();
    if (!revision)
        return std::unexpected(std::move(revision.error()));
    float scale = gui.interface_scale();
    if (scale != scale_ || *revision != fontRevision_ ||
        (!refresh &&
         (text != text_ || style.fontSize != style_.fontSize ||
          style.lineSpacing != style_.lineSpacing || style.font != style_.font ||
          position.hAnchor != positioning_.hAnchor || position.vAnchor != positioning_.vAnchor ||
          position.wrapWidth != positioning_.wrapWidth ||
          position.charLimit != positioning_.charLimit))) {
        if (!is_finite(style.lineSpacing) || style.lineSpacing < 0)
            return std::unexpected(StarException("Invalid label line spacing"));
        auto applied = gui.set_text_style(style, scale);
        if (!applied)
            return std::unexpected(std::move(applied.error()));
        auto region = gui.determine_interface_text_size(text, position);
        if (!region)
            return std::unexpected(std::move(region.error()));
        if (auto bounds = RectI(*region); bounds != textRegion_) {
            textRegion_ = bounds;
            geometry_changed();
        }
        scale_ = scale;
        fontRevision_ = *revision;
        if (refresh && !explicitSize_)
            Widget::set_size(textRegion_.size());
    }
    if (!refresh)
        restore_intrinsic_size();
    return {};
}

}  // namespace Star
