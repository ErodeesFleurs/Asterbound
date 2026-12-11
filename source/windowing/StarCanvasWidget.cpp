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
import star.poly;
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
import star.canvas_widget;

import star.math_common;
import star.algorithm;
import star.format;
namespace Star {

std::expected<std::shared_ptr<CanvasWidget>, StarException>
CanvasWidget::create(GuiContext& context) {
    return std::shared_ptr<CanvasWidget>(new CanvasWidget(context));
}

CanvasWidget::CanvasWidget(GuiContext& context) : Widget(context) {
    ignoreInterfaceScale_ = captureKeyboard_ = captureMouse_ = false;
}

void CanvasWidget::set_capture_mouse_events(bool captureMouse) {
    captureMouse_ = captureMouse;
}

void CanvasWidget::set_capture_keyboard_events(bool captureKeyboard) {
    captureKeyboard_ = captureKeyboard;
}

void CanvasWidget::set_ignore_interface_scale(bool ignoreInterfaceScale) {
    ignoreInterfaceScale_ = ignoreInterfaceScale;
}

bool CanvasWidget::ignore_interface_scale() const {
    return ignoreInterfaceScale_;
}

void CanvasWidget::clear() {
    renderOps_.clear();
    clipHead_.reset();
}

void CanvasWidget::push_clip_rect(RectF const& rect) {
    auto clipped = rect;
    if (clipHead_)
        clipped.limit(std::get<PushClipOp>(renderOps_[*clipHead_]).rect);
    clipped = RectF(clipped.min(), clipped.max().piecewise_max(clipped.min()));
    auto index = renderOps_.size();
    renderOps_.push_back(PushClipOp{.rect = clipped, .parent = clipHead_});
    clipHead_ = index;
}

std::expected<void, StarException> CanvasWidget::pop_clip_rect() {
    if (!clipHead_)
        return std::unexpected(GuiException("Canvas clip stack is empty"));
    auto parent = std::get<PushClipOp>(renderOps_[*clipHead_]).parent;
    std::optional<RectF> restored;
    if (parent)
        restored = std::get<PushClipOp>(renderOps_[*parent]).rect;
    renderOps_.push_back(PopClipOp{restored});
    clipHead_ = parent;
    return {};
}

void CanvasWidget::draw_image(String texName, Vec2F const& position, float scale,
                              Vec4B const& color) {
    renderOps_.push_back(std::make_tuple(std::move(texName), position, scale, color, false));
}

void CanvasWidget::draw_image_centered(String texName, Vec2F const& position, float scale,
                                       Vec4B const& color) {
    renderOps_.push_back(std::make_tuple(std::move(texName), position, scale, color, true));
}

void CanvasWidget::draw_image_rect(String texName, RectF const& texCoords,
                                   RectF const& screenCoords, Vec4B const& color) {
    renderOps_.push_back(std::make_tuple(std::move(texName), texCoords, screenCoords, color));
}

void CanvasWidget::draw_drawable(Drawable drawable, Vec2F const& screenPos, float scale,
                                 Vec2F const& translation, float finalScale) {
    if (translation != Vec2F())
        drawable.translate(translation);
    if (scale != 1)
        drawable.scale(scale);
    if (finalScale != 1)
        drawable.scale(finalScale);
    renderOps_.push_back(std::make_tuple(std::move(drawable), screenPos));
}

void CanvasWidget::draw_drawables(List<Drawable> drawables, Vec2F const& screenPos, float scale,
                                  Vec2F const& translation, float finalScale) {
    for (auto& drawable : drawables)
        draw_drawable(std::move(drawable), screenPos, scale, translation, finalScale);
}

void CanvasWidget::draw_tiled_image(String texName, float textureScale, Vec2D const& offset,
                                    RectF const& screenCoords, Vec4B const& color) {
    renderOps_.push_back(
        std::make_tuple(std::move(texName), textureScale, offset, screenCoords, color));
}

void CanvasWidget::draw_line(Vec2F const& begin, Vec2F const end, Vec4B const& color,
                             float lineWidth) {
    renderOps_.push_back(std::make_tuple(begin, end, color, lineWidth));
}

void CanvasWidget::draw_rect(RectF const& coords, Vec4B const& color) {
    renderOps_.push_back(std::make_tuple(coords, color));
}

void CanvasWidget::draw_poly(PolyF const& poly, Vec4B const& color, float lineWidth) {
    renderOps_.push_back(std::make_tuple(poly, color, lineWidth));
}

void CanvasWidget::draw_triangles(List<std::tuple<Vec2F, Vec2F, Vec2F>> const& triangles,
                                  Vec4B const& color) {
    renderOps_.push_back(std::make_tuple(triangles, color));
}

void CanvasWidget::draw_text(String s, TextPositioning position, unsigned fontSize,
                             Vec4B const& color, FontMode mode, float lineSpacing, String font,
                             String processingDirectives) {
    TextStyle style;
    style.fontSize = fontSize;
    style.color = color;
    style.shadow = font_mode_to_color(mode).to_rgba();
    style.lineSpacing = lineSpacing;
    style.font = std::move(font);
    style.directives = processingDirectives;
    renderOps_.push_back(std::make_tuple(std::move(s), std::move(position), std::move(style)));
}

void CanvasWidget::draw_text(String s, TextPositioning position, TextStyle style) {
    renderOps_.push_back(std::make_tuple(std::move(s), std::move(position), std::move(style)));
}

std::expected<RectF, StarException> CanvasWidget::measure_text(String const& s,
                                                               TextPositioning const& position,
                                                               TextStyle const& style) const {
    auto& context = this->context();
    auto applied =
        context.set_text_style(style, ignoreInterfaceScale_ ? 1 : context.interface_scale());
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    auto result = ignoreInterfaceScale_ ? context.determine_text_size(s, position)
                                        : context.determine_interface_text_size(s, position);
    auto cleared = context.clear_text_style();
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!cleared)
        return std::unexpected(std::move(cleared.error()));
    return *result;
}

Vec2I CanvasWidget::mouse_position() const {
    return mousePosition_;
}

List<CanvasWidget::ClickEvent> CanvasWidget::pull_click_events() {
    return std::exchange(clickEvents_, {});
}

List<CanvasWidget::KeyEvent> CanvasWidget::pull_key_events() {
    return std::exchange(keyEvents_, {});
}

std::expected<bool, StarException> CanvasWidget::send_event(InputEvent const& event) {
    if (!visible)
        return false;

    auto& context = (this->context());
    auto interfaceScale = ignoreInterfaceScale_ ? 1 : context.interface_scale();
    if (std::holds_alternative<MouseButtonDownEvent>(event)) {
        auto const& mouseButtonDown = std::get<MouseButtonDownEvent>(event);
        if (in_member(*context.mouse_position(event, interfaceScale)) && captureMouse_) {
            clickEvents_.push_back(
                {.position = *context.mouse_position(event, interfaceScale) - screen_position(),
                 .button = mouseButtonDown.mouseButton,
                 .buttonDown = true});
            clickEvents_.truncate_back(maximumEventBuffer);
            return true;
        }
    } else if (std::holds_alternative<MouseButtonUpEvent>(event)) {
        auto const& mouseButtonUp = std::get<MouseButtonUpEvent>(event);
        if (captureMouse_) {
            clickEvents_.push_back(
                {.position = *context.mouse_position(event, interfaceScale) - screen_position(),
                 .button = mouseButtonUp.mouseButton,
                 .buttonDown = false});
            clickEvents_.truncate_back(maximumEventBuffer);
            return true;
        }
    } else if (std::holds_alternative<MouseMoveEvent>(event)) {
        mousePosition_ = *context.mouse_position(event, interfaceScale) - screen_position();
        return false;
    } else if (std::holds_alternative<KeyDownEvent>(event)) {
        auto const& keyDown = std::get<KeyDownEvent>(event);
        if (captureKeyboard_) {
            keyEvents_.push_back({.key = keyDown.key, .keyDown = true});
            return true;
        }
    } else if (std::holds_alternative<KeyUpEvent>(event)) {
        auto const& keyUp = std::get<KeyUpEvent>(event);
        if (captureKeyboard_) {
            keyEvents_.push_back({.key = keyUp.key, .keyDown = false});
            keyEvents_.truncate_back(maximumEventBuffer);
            return true;
        }
    }

    return Widget::send_event(event);
}

std::expected<void, StarException> CanvasWidget::cancel_pointer_input() {
    clickEvents_.clear();
    return Widget::cancel_pointer_input();
}

std::expected<KeyboardCaptureMode, StarException> CanvasWidget::keyboard_capture_mode() const {
    return captureKeyboard_ ? KeyboardCaptureMode::KeyEvents : KeyboardCaptureMode::None;
}

std::expected<void, StarException> CanvasWidget::render_impl() {
    auto offset = Vec2F(screen_position());
    auto renderer = context().renderer();
    if (!renderer)
        return std::unexpected(std::move(renderer.error()));
    auto& target = renderer->get();
    auto priorClip = target.scissor_rect();
    bool changedClip = false;
    auto setClip = [&](std::optional<RectF> const& local) -> std::expected<void, StarException> {
        auto clip = priorClip;
        if (local) {
            auto physical = local->translated(offset);
            if (!ignoreInterfaceScale_)
                physical.scale(context().interface_scale());
            RectI pixels(physical);
            if (priorClip)
                pixels.limit(*priorClip);
            clip = RectI(pixels.min(), pixels.max().piecewise_max(pixels.min()));
        }
        changedClip = true;
        return target.set_scissor_rect(clip);
    };
    std::expected<void, StarException> rendered;
    for (auto const& op : renderOps_) {
        auto result = std::visit(
            [&](auto const& args) -> std::expected<void, StarException> {
                using T = std::remove_cvref_t<decltype(args)>;
                if constexpr (std::is_same_v<T, ImageOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_image, this, offset),
                                      args);
                else if constexpr (std::is_same_v<T, ImageRectOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_image_rect, this,
                                                      offset),
                                      args);
                else if constexpr (std::is_same_v<T, DrawableOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_drawable, this, offset),
                                      args);
                else if constexpr (std::is_same_v<T, TiledImageOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_tiled_image, this,
                                                      offset),
                                      args);
                else if constexpr (std::is_same_v<T, LineOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_line, this, offset),
                                      args);
                else if constexpr (std::is_same_v<T, RectOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_rect, this, offset),
                                      args);
                else if constexpr (std::is_same_v<T, PolyOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_poly, this, offset),
                                      args);
                else if constexpr (std::is_same_v<T, TrianglesOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_triangles, this,
                                                      offset),
                                      args);
                else if constexpr (std::is_same_v<T, TextOp>)
                    return std::apply(std::bind_front(&CanvasWidget::render_text, this, offset),
                                      args);
                else if constexpr (std::is_same_v<T, PushClipOp>)
                    return setClip(args.rect);
                else if constexpr (std::is_same_v<T, PopClipOp>)
                    return setClip(args.rect);
                else
                    return {};
            },
            op);
        if (!result) {
            rendered = std::unexpected(std::move(result.error()));
            break;
        }
    }
    if (changedClip) {
        auto restored = target.set_scissor_rect(priorClip);
        if (!restored) {
            if (!rendered)
                return std::unexpected(rendered.error().with_context(
                    Star::format("Restoring Canvas clipping also failed: {}",
                                 Star::output_exception(restored.error(), true))));
            return std::unexpected(std::move(restored.error()));
        }
    }
    return rendered;
}

std::expected<void, StarException> CanvasWidget::render_image(Vec2F const& renderingOffset,
                                                              String const& texName,
                                                              Vec2F const& position, float scale,
                                                              Vec4B const& color, bool centered) {
    auto& context = this->context();
    auto textureSize = context.texture_size(texName);
    if (!textureSize)
        return std::unexpected(std::move(textureSize.error()));
    auto texSize = Vec2F(*textureSize);
    Vec2F pos = centered ? (position - scale * texSize / 2.0f) : position;

    RectF screenCoords;
    if (ignoreInterfaceScale_)
        screenCoords = RectF::with_size(renderingOffset + pos, texSize * scale);
    else
        screenCoords = RectF::with_size(renderingOffset * context.interface_scale() +
                                            pos * context.interface_scale(),
                                        texSize * scale * context.interface_scale());

    return context.draw_quad(texName, screenCoords, color);
}

std::expected<void, StarException> CanvasWidget::render_image_rect(Vec2F const& renderingOffset,
                                                                   String const& texName,
                                                                   RectF const& texCoords,
                                                                   RectF const& screenCoords,
                                                                   Vec4B const& color) {
    auto& context = this->context();
    if (ignoreInterfaceScale_)
        return context.draw_quad(texName, texCoords, screenCoords.translated(renderingOffset),
                                 color);
    return context.draw_quad(texName, texCoords,
                             screenCoords.scaled(context.interface_scale())
                                 .translated(renderingOffset * context.interface_scale()),
                             color);
}

std::expected<void, StarException> CanvasWidget::render_drawable(Vec2F const& renderingOffset,
                                                                 Drawable drawable,
                                                                 Vec2F const& screenPos) {
    auto& context = this->context();
    if (ignoreInterfaceScale_)
        return context.draw_drawable(std::move(drawable), renderingOffset + screenPos, 1);
    drawable.scale(context.interface_scale());
    return context.draw_drawable(std::move(drawable),
                                 renderingOffset * context.interface_scale() +
                                     screenPos * context.interface_scale(),
                                 1);
}

std::expected<void, StarException>
CanvasWidget::render_tiled_image(Vec2F const& renderingOffset, String const& texName,
                                 float textureScale, Vec2D const& offset, RectF const& screenCoords,
                                 Vec4B const& color) {
    auto& context = this->context();
    auto textureSize = context.texture_size(texName);
    if (!textureSize)
        return std::unexpected(std::move(textureSize.error()));
    Vec2F texSize(*textureSize);
    Vec2F texScaledSize = texSize * textureScale;
    Vec2I textureCount =
        Vec2I::ceil(screenCoords.size().piecewise_divide(texScaledSize)) + Vec2I(2, 2);
    Vec2F screenLowerLeft =
        screenCoords.min() -
        Vec2F(positive_mod<double>(texScaledSize[0] - offset[0], texScaledSize[0]),
              positive_mod<double>(texScaledSize[1] - offset[1], texScaledSize[1]));

    for (int x = 0; x < textureCount[0]; ++x) {
        for (int y = 0; y < textureCount[1]; ++y) {
            Vec2F screenPos = screenLowerLeft + texScaledSize.piecewise_multiply(
                                                    {static_cast<float>(x), static_cast<float>(y)});
            RectF screenRect = RectF::with_size(screenPos, texScaledSize);

            RectF limitedScreenRect;
            limitedScreenRect.set_x_min(std::max(screenRect.x_min(), screenCoords.x_min()));
            limitedScreenRect.set_y_min(std::max(screenRect.y_min(), screenCoords.y_min()));
            limitedScreenRect.set_x_max(std::min(screenRect.x_max(), screenCoords.x_max()));
            limitedScreenRect.set_y_max(std::min(screenRect.y_max(), screenCoords.y_max()));

            RectF limitedTexRect =
                limitedScreenRect.translated(-screenPos).scaled(1 / textureScale);

            if (limitedScreenRect.is_empty())
                continue;

            auto result =
                ignoreInterfaceScale_
                    ? context.draw_quad(texName, limitedTexRect,
                                        limitedScreenRect.translated(renderingOffset), color)
                    : context.draw_quad(texName, limitedTexRect,
                                        limitedScreenRect.translated(renderingOffset)
                                            .scaled(context.interface_scale()),
                                        color);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<void, StarException> CanvasWidget::render_line(Vec2F const& renderingOffset,
                                                             Vec2F const& begin, Vec2F const end,
                                                             Vec4B const& color, float lineWidth) {
    auto& context = this->context();
    if (ignoreInterfaceScale_)
        return context.draw_line(renderingOffset + begin, renderingOffset + end, color, lineWidth);
    else {
        return context.draw_line(renderingOffset * context.interface_scale() +
                                     begin * context.interface_scale(),
                                 renderingOffset * context.interface_scale() +
                                     end * context.interface_scale(),
                                 color, lineWidth);
    }
}

std::expected<void, StarException>
CanvasWidget::render_rect(Vec2F const& renderingOffset, RectF const& coords, Vec4B const& color) {
    auto& context = this->context();
    if (ignoreInterfaceScale_)
        return context.draw_quad(coords.translated(renderingOffset), color);
    return context.draw_quad(coords.scaled(context.interface_scale())
                                 .translated(renderingOffset * context.interface_scale()),
                             color);
}

std::expected<void, StarException> CanvasWidget::render_poly(Vec2F const& renderingOffset,
                                                             PolyF poly, Vec4B const& color,
                                                             float lineWidth) {
    auto& context = this->context();
    poly.translate(renderingOffset);
    if (ignoreInterfaceScale_)
        return context.draw_poly_lines(poly, color, lineWidth);
    return context.draw_interface_poly_lines(poly, color, lineWidth);
}

std::expected<void, StarException>
CanvasWidget::render_triangles(Vec2F const& renderingOffset,
                               List<std::tuple<Vec2F, Vec2F, Vec2F>> const& triangles,
                               Vec4B const& color) {
    auto& context = (this->context());
    auto translated =
        triangles.transformed([&renderingOffset](std::tuple<Vec2F, Vec2F, Vec2F> const& poly) {
            return std::tuple<Vec2F, Vec2F, Vec2F>(std::get<0>(poly) + renderingOffset,
                                                   std::get<1>(poly) + renderingOffset,
                                                   std::get<2>(poly) + renderingOffset);
        });
    if (ignoreInterfaceScale_)
        return context.draw_triangles(translated, color);
    return context.draw_interface_triangles(translated, color);
}

std::expected<void, StarException> CanvasWidget::render_text(Vec2F const& renderingOffset,
                                                             String const& s,
                                                             TextPositioning const& position,
                                                             TextStyle const& style) {
    auto& context = this->context();
    auto applied =
        context.set_text_style(style, ignoreInterfaceScale_ ? 1 : context.interface_scale());
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    TextPositioning translatedPosition = position;
    translatedPosition.pos += renderingOffset;
    auto result = ignoreInterfaceScale_ ? context.render_text(s, translatedPosition)
                                        : context.render_interface_text(s, translatedPosition);
    auto cleared = context.clear_text_style();
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!cleared)
        return std::unexpected(std::move(cleared.error()));
    return {};
}

}  // namespace Star
