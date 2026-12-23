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
    return std::make_shared<CanvasWidget>(ConstructionKey{}, context);
}

CanvasWidget::CanvasWidget(ConstructionKey, GuiContext& context) : Widget(context) {}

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
    runs_.clear();
    geometry_.clear();
    replayedOps_ = 0;
    recordedOps_ = 0;
}

void CanvasWidget::push_clip_rect(RectF const& rect) {
    auto clipped = rect;
    if (clipHead_)
        clipped.limit(std::get<PushClipOp>(renderOps_[*clipHead_]).rect);
    clipped = RectF(clipped.min(), clipped.max().piecewise_max(clipped.min()));
    auto index = renderOps_.size();
    renderOps_.emplace_back(std::in_place_type<PushClipOp>, clipped, clipHead_);
    clipHead_ = index;
}

std::expected<void, StarException> CanvasWidget::pop_clip_rect() {
    if (!clipHead_)
        return std::unexpected(GuiException("Canvas clip stack is empty"));
    auto parent = std::get<PushClipOp>(renderOps_[*clipHead_]).parent;
    std::optional<RectF> restored;
    if (parent)
        restored = std::get<PushClipOp>(renderOps_[*parent]).rect;
    renderOps_.emplace_back(std::in_place_type<PopClipOp>, restored);
    clipHead_ = parent;
    return {};
}

void CanvasWidget::draw_image(String texName, Vec2F const& position, float scale,
                              Vec4B const& color) {
    renderOps_.emplace_back(std::in_place_type<ImageOp>, std::move(texName), position, scale, color,
                            false);
}

void CanvasWidget::draw_image_centered(String texName, Vec2F const& position, float scale,
                                       Vec4B const& color) {
    renderOps_.emplace_back(std::in_place_type<ImageOp>, std::move(texName), position, scale, color,
                            true);
}

void CanvasWidget::draw_image_rect(String texName, RectF const& texCoords,
                                   RectF const& screenCoords, Vec4B const& color) {
    renderOps_.emplace_back(std::in_place_type<ImageRectOp>, std::move(texName), texCoords,
                            screenCoords, color);
}

CanvasWidget::DrawableOp::DrawableOp(Drawable&& source, Vec2F const& position, float scale,
                                     Vec2F const& translation, float finalScale)
    : drawable(std::move(source)),
      screenPos(position) {
    if (translation != Vec2F())
        drawable.translate(translation);
    if (scale != 1)
        drawable.scale(scale);
    if (finalScale != 1)
        drawable.scale(finalScale);
}

void CanvasWidget::draw_drawable(Drawable drawable, Vec2F const& screenPos, float scale,
                                 Vec2F const& translation, float finalScale) {
    renderOps_.emplace_back(std::in_place_type<DrawableOp>, std::move(drawable), screenPos, scale,
                            translation, finalScale);
}

void CanvasWidget::reserve_drawables(std::size_t count) {
    auto needed = renderOps_.size() + count;
    if (auto capacity = renderOps_.capacity(); needed > capacity)
        renderOps_.reserve(std::max(needed, std::min(capacity * 2, renderOps_.max_size())));
}

void CanvasWidget::draw_drawables(List<Drawable> drawables, Vec2F const& screenPos, float scale,
                                  Vec2F const& translation, float finalScale) {
    reserve_drawables(drawables.size());
    for (auto& drawable : drawables)
        renderOps_.emplace_back(std::in_place_type<DrawableOp>, std::move(drawable), screenPos,
                                scale, translation, finalScale);
}

void CanvasWidget::draw_tiled_image(String texName, float textureScale, Vec2D const& offset,
                                    RectF const& screenCoords, Vec4B const& color) {
    renderOps_.emplace_back(std::in_place_type<TiledImageOp>, std::move(texName), textureScale,
                            offset, screenCoords, color);
}

void CanvasWidget::draw_line(Vec2F const& begin, Vec2F const& end, Vec4B const& color,
                             float lineWidth) {
    renderOps_.emplace_back(std::in_place_type<LineOp>, begin, end, color, lineWidth);
}

void CanvasWidget::draw_rect(RectF const& coords, Vec4B const& color) {
    renderOps_.emplace_back(std::in_place_type<RectOp>, coords, color);
}

void CanvasWidget::draw_poly(PolyF poly, Vec4B const& color, float lineWidth) {
    renderOps_.emplace_back(std::in_place_type<PolyOp>, std::move(poly), color, lineWidth);
}

void CanvasWidget::draw_triangles(TriangleList triangles, Vec4B const& color) {
    renderOps_.emplace_back(std::in_place_type<TrianglesOp>, std::move(triangles), color);
}

void CanvasWidget::draw_text(String s, TextPositioning position, TextStyle style) {
    renderOps_.emplace_back(std::in_place_type<TextOp>, std::move(s), std::move(position),
                            std::move(style));
}

namespace {
std::expected<RectF, StarException> with_canvas_text_style(GuiContext& context,
                                                           TextStyle const& style,
                                                           bool ignoreInterfaceScale,
                                                           auto&& action) {
    auto applied =
        context.set_text_style(style, ignoreInterfaceScale ? 1 : context.interface_scale());
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    auto result = action();
    auto cleared = context.clear_text_style();
    if (result && !cleared)
        return std::unexpected(std::move(cleared.error()));
    return result;
}
}  // namespace

std::expected<RectF, StarException> CanvasWidget::measure_text(String const& s,
                                                               TextPositioning const& position,
                                                               TextStyle const& style) const {
    auto& context = this->context();
    return with_canvas_text_style(context, style, ignoreInterfaceScale_, [&] {
        return ignoreInterfaceScale_ ? context.determine_text_size(s, position)
                                     : context.determine_interface_text_size(s, position);
    });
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

    auto hasRoom = [this](auto& events) {
        // The limit may have shrunk since the last event. Keep the earliest entries.
        events.truncate_back(maximumEventBuffer);
        return events.size() < maximumEventBuffer;
    };
    bool const move = std::holds_alternative<MouseMoveEvent>(event);
    auto const down = std::get_if<MouseButtonDownEvent>(&event);
    auto const up = std::get_if<MouseButtonUpEvent>(&event);
    if (move || (captureMouse_ && (down || up))) {
        // Only presses require a hit in interface coordinates. Releases may be outside.
        float const scale = ignoreInterfaceScale_ && !down ? 1.0f : context().interface_scale();
        auto point = context().mouse_position(event, scale);
        if (!point)
            return false;
        if (down) {
            if (!in_member(*point))
                return Widget::send_event(event);
            if (ignoreInterfaceScale_ && scale != 1.0f) {
                point = context().mouse_position(event, 1.0f);
                if (!point)
                    return false;
            }
        }

        auto const origin = screen_position();
        Vec2I local;
        for (std::size_t axis = 0; axis < 2; ++axis) {
            auto const offset = std::int64_t{(*point)[axis]} - origin[axis];
            if (!std::in_range<int>(offset))
                return false;
            local[axis] = static_cast<int>(offset);
        }
        if (move) {
            mousePosition_ = local;
            return false;
        }
        if (hasRoom(clickEvents_))
            clickEvents_.push_back({.position = local,
                                    .button = down ? down->mouseButton : up->mouseButton,
                                    .buttonDown = down != nullptr});
        return true;
    } else if (captureKeyboard_ && std::holds_alternative<KeyDownEvent>(event)) {
        if (hasRoom(keyEvents_))
            keyEvents_.push_back({.key = std::get<KeyDownEvent>(event).key, .keyDown = true});
        return true;
    } else if (captureKeyboard_ && std::holds_alternative<KeyUpEvent>(event)) {
        if (hasRoom(keyEvents_))
            keyEvents_.push_back({.key = std::get<KeyUpEvent>(event).key, .keyDown = false});
        return true;
    }

    return Widget::send_event(event);
}

std::expected<void, StarException> CanvasWidget::cancel_pointer_input() {
    clickEvents_.clear();
    return Widget::cancel_pointer_input();
}

std::expected<KeyboardCaptureMode, StarException> CanvasWidget::keyboard_capture_mode() const {
    return visible && captureKeyboard_ ? KeyboardCaptureMode::KeyEvents : KeyboardCaptureMode::None;
}

std::expected<void, StarException> CanvasWidget::render_impl() {
    if (renderOps_.empty())
        return {};

    struct Replay {
        CanvasWidget& canvas;
        GuiContext& gui;
        Vec2F offset;
        float scale;
        Vec2F scaledOffset{offset * scale};
        std::optional<std::reference_wrapper<Renderer>> clipTarget{};
        std::optional<RectI> priorClip{};
        bool restoreClip{};

        auto operator()(ImageOp const& op) const {
            return canvas.render_image(offset, op.image, op.position, op.scale, op.color,
                                       op.centered, scale);
        }
        auto operator()(ImageRectOp const& op) const {
            return canvas.render_image_rect(offset, op.image, op.texCoords, op.screenCoords,
                                            op.color, scale);
        }
        auto operator()(TiledImageOp const& op) const {
            return canvas.render_tiled_image(offset, op.image, op.textureScale, op.offset,
                                             op.screenCoords, op.color, scale);
        }
        auto operator()(TextOp const& op) const {
            return canvas.render_text(offset, op.text, op.position, op.style);
        }
        auto operator()(RectOp const& op) const {
            return gui.draw_quad(op.coords.scaled(scale).translated(scaledOffset), op.color);
        }
        // Line and drawable strokes use physical pixels; only polygon strokes scale.
        auto operator()(DrawableOp const& op) const {
            return gui.draw_drawable(op.drawable, scaledOffset + op.screenPos * scale, scale,
                                     Vec4B::filled(255), 1.0f);
        }
        auto operator()(LineOp const& op) const {
            return gui.draw_line(scaledOffset + op.begin * scale, scaledOffset + op.end * scale,
                                 op.color, op.width);
        }
        auto operator()(PolyOp const& op) const {
            return gui.draw_poly_lines(op.poly, op.color, op.width, offset, scale);
        }
        auto operator()(TrianglesOp const& op) const {
            return gui.draw_triangles(op.triangles, op.color, offset, scale);
        }

        std::expected<void, StarException> set_clip(std::optional<RectF> const& local) {
            if (!clipTarget) {
                auto target = gui.renderer();
                if (!target)
                    return std::unexpected(std::move(target.error()));
                clipTarget = *target;
                priorClip = clipTarget->get().scissor_rect();
            }
            auto clip = priorClip;
            if (local) {
                RectI pixels(local->translated(offset).scaled(scale));
                if (priorClip)
                    pixels.limit(*priorClip);
                clip = RectI(pixels.min(), pixels.max().piecewise_max(pixels.min()));
            }
            auto result = clipTarget->get().set_scissor_rect(clip);
            // A failed set may have mutated the renderer; retain the original clip for recovery.
            restoreClip = !result || local.has_value();
            return result;
        }
        auto operator()(PushClipOp const& op) {
            return set_clip(op.rect);
        }
        auto operator()(PopClipOp const& op) {
            return set_clip(op.rect);
        }
    };

    auto& gui = context();
    Replay frame{*this, gui, Vec2F(screen_position()),
                 ignoreInterfaceScale_ ? 1.0f : gui.interface_scale()};
    if (frame.offset != replayOffset_ || frame.scale != replayScale_) {
        runs_.clear();
        geometry_.clear();
        replayedOps_ = 0;
        recordedOps_ = 0;
        replayOffset_ = frame.offset;
        replayScale_ = frame.scale;
    }

    // Lua canvases cleared every frame never pay for recording. On a repeated pass, capture
    // only the retained prefix. Append-only updates can extend the final run on later passes.
    constexpr std::size_t MAX_CACHED_PRIMITIVES = 4096;
    auto isGeometry = [](RenderOp const& op) {
        return std::holds_alternative<RectOp>(op) || std::holds_alternative<LineOp>(op) ||
               std::holds_alternative<PolyOp>(op) || std::holds_alternative<TrianglesOp>(op);
    };
    std::expected<void, StarException> rendered;
    auto const recordUntil = replayedOps_;
    std::optional<std::reference_wrapper<List<RenderPrimitive>>> recording;
    if (recordedOps_ < recordUntil && geometry_.size() < MAX_CACHED_PRIMITIVES) {
        if (auto target = gui.renderer())
            recording = std::ref(target->get().immediate_primitives());
    }
    std::size_t run = 0;
    std::size_t i = 0;
    while (i < renderOps_.size()) {
        if (run < runs_.size() && runs_[run].firstOp == i) {
            auto const& cached = runs_[run++];
            rendered = gui.draw_primitives(
                std::span<RenderPrimitive const>(geometry_).subspan(cached.firstPrimitive,
                                                                    cached.endPrimitive -
                                                                        cached.firstPrimitive));
            if (!rendered)
                break;
            i = cached.endOp;
        } else if (recording && i >= recordedOps_ && i < recordUntil &&
                   geometry_.size() < MAX_CACHED_PRIMITIVES && isGeometry(renderOps_[i])) {
            auto const& draws = recording->get();
            auto first = draws.size();
            auto start = i;
            do {
                rendered = std::visit(frame, renderOps_[i]);
                if (!rendered)
                    break;
                ++i;
            } while (i < recordUntil && isGeometry(renderOps_[i]));
            if (!rendered)
                break;
            auto count = draws.size() - first;
            if (count && count <= MAX_CACHED_PRIMITIVES - geometry_.size()) {
                auto base = geometry_.size();
                geometry_.insert(geometry_.end(), draws.begin() + first, draws.end());
                if (!runs_.empty() && runs_.back().endOp == start) {
                    runs_.back().endOp = i;
                    runs_.back().endPrimitive = geometry_.size();
                } else {
                    runs_.push_back({start, i, base, geometry_.size()});
                    ++run;
                }
            }
        } else {
            rendered = std::visit(frame, renderOps_[i]);
            if (!rendered)
                break;
            ++i;
        }
    }
    // A transient failure in an earlier live command must not regress either frontier.
    recordedOps_ = std::max(recordedOps_, std::min(i, recordUntil));
    replayedOps_ = std::max(replayedOps_, i);
    if (frame.restoreClip) {
        auto restored = frame.clipTarget->get().set_scissor_rect(frame.priorClip);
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

namespace {
std::expected<TexturePtr, StarException> canvas_texture(GuiContext& context,
                                                        AssetPath const& name) {
    auto textures = context.asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    return textures->get().load_texture(name);
}

void append_canvas_image(List<RenderPrimitive>& draws, TexturePtr texture, RectF const& uv,
                         RectF const& screen, Vec4B const& color) {
    draws.emplace_back(std::in_place_type<RenderQuad>, std::move(texture), screen.min(), uv.min(),
                       Vec2F(screen.x_max(), screen.y_min()), Vec2F(uv.x_max(), uv.y_min()),
                       screen.max(), uv.max(), Vec2F(screen.x_min(), screen.y_max()),
                       Vec2F(uv.x_min(), uv.y_max()), color);
}
}  // namespace

std::expected<void, StarException> CanvasWidget::render_image(Vec2F const& renderingOffset,
                                                              AssetPath const& texName,
                                                              Vec2F const& position, float scale,
                                                              Vec4B const& color, bool centered,
                                                              float interfaceScale) {
    auto target = context().renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto texture = canvas_texture(context(), texName);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    Vec2F texSize((*texture)->size());
    auto size = texSize * scale;
    auto pos = centered ? position - size / 2.0f : position;
    auto screen = RectF::with_size(renderingOffset * interfaceScale + pos * interfaceScale,
                                   size * interfaceScale);
    append_canvas_image(target->get().immediate_primitives(), std::move(*texture),
                        RectF({}, texSize), screen, color);
    return {};
}

std::expected<void, StarException>
CanvasWidget::render_image_rect(Vec2F const& renderingOffset, AssetPath const& texName,
                                RectF const& texCoords, RectF const& screenCoords,
                                Vec4B const& color, float interfaceScale) {
    auto target = context().renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto texture = canvas_texture(context(), texName);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    auto screen = screenCoords.scaled(interfaceScale).translated(renderingOffset * interfaceScale);
    append_canvas_image(target->get().immediate_primitives(), std::move(*texture), texCoords,
                        screen, color);
    return {};
}

std::expected<void, StarException>
CanvasWidget::render_tiled_image(Vec2F const& renderingOffset, AssetPath const& texName,
                                 float textureScale, Vec2D const& offset, RectF const& screenCoords,
                                 Vec4B const& color, float interfaceScale) {
    auto finite =
        classify_finite(textureScale, interfaceScale, offset[0], offset[1], screenCoords.x_min(),
                        screenCoords.y_min(), screenCoords.x_max(), screenCoords.y_max());
    if (std::ranges::contains(finite, false) || textureScale <= 0 || interfaceScale <= 0)
        return std::unexpected(GuiException("Canvas tiling requires finite coordinates and "
                                            "finite positive scales"));
    if (screenCoords.is_empty())
        return {};

    auto target = context().renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto& renderer = target->get();
    RectD visible({}, Vec2D(renderer.screen_size()));
    if (auto clip = renderer.scissor_rect())
        visible.limit(RectD(*clip));
    visible.scale(1.0 / interfaceScale);
    visible.translate(-Vec2D(renderingOffset));
    visible.limit(RectD(screenCoords));
    if (visible.is_empty())
        return {};

    auto texture = canvas_texture(context(), texName);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    auto scaled = Vec2F((*texture)->size()) * textureScale;
    if (std::ranges::contains(classify_finite(scaled[0], scaled[1]), false) || scaled[0] <= 0 ||
        scaled[1] <= 0)
        return std::unexpected(GuiException("Canvas tile dimensions must be finite and positive"));

    // Reduce the original anchor and offset separately so clipping a distant rectangle or
    // scrolling by many periods does not lose the visible tile phase.
    Vec2D step(scaled);
    Vec2D origin;
    Vec2I first, end;
    constexpr int MAX_VISIBLE_TILES = 1 << 20;
    int remaining = MAX_VISIBLE_TILES;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        double period = step[axis];
        double anchor = std::fmod(screenCoords.min()[axis], period);
        double phase =
            std::fmod(visible.min()[axis] - anchor - std::fmod(offset[axis], period), period);
        origin[axis] = visible.min()[axis] - phase;
        first[axis] = phase < 0 ? -1 : 0;
        double count = std::ceil((visible.max()[axis] - origin[axis]) / period) - first[axis];
        if (count < 1 || count > remaining)
            return std::unexpected(GuiException("Canvas tiled image exceeds visible tile limit"));
        int tiles = static_cast<int>(count);
        end[axis] = first[axis] + tiles;
        remaining /= tiles;
    }

    auto& draws = renderer.immediate_primitives();
    double inverseScale = 1.0 / textureScale;
    for (int x = first[0]; x < end[0]; ++x) {
        double left = origin[0] + x * step[0];
        double right = origin[0] + (x + 1) * step[0];
        for (int y = first[1]; y < end[1]; ++y) {
            double bottom = origin[1] + y * step[1];
            double top = origin[1] + (y + 1) * step[1];
            auto tile = RectD(left, bottom, right, top).limited(visible);
            RectF screen(tile.translated(Vec2D(renderingOffset)).scaled(interfaceScale));
            if (screen.is_empty())
                continue;
            RectF uv(tile.translated({-left, -bottom}).scaled(inverseScale));
            append_canvas_image(draws, *texture, uv, screen, color);
        }
    }
    return {};
}

std::expected<void, StarException> CanvasWidget::render_text(Vec2F const& renderingOffset,
                                                             String const& s,
                                                             TextPositioning const& position,
                                                             TextStyle const& style) {
    auto& context = this->context();
    return with_canvas_text_style(context, style, ignoreInterfaceScale_,
                                  [&] {
                                      auto translatedPosition = position;
                                      translatedPosition.pos += renderingOffset;
                                      return ignoreInterfaceScale_
                                                 ? context.render_text(s, translatedPosition)
                                                 : context
                                                       .render_interface_text(s,
                                                                              translatedPosition);
                                  })
        .transform([](RectF const&) {});
}

}  // namespace Star
