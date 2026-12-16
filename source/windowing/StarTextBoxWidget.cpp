import std;
import star.format;
import star.json;
import star.json_extra;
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
import star.content_runtime;
import star.configuration;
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
import star.text_box_widget;

import star.math_common;
namespace Star {

TextBoxWidget::TextBoxWidget(ConstructionKey, GuiContext& context, String text, String hint,
                             WidgetCallbackFunc callback)
    : Widget(context),
      text_(std::move(text)),
      hint_(std::move(hint)),
      callback_(std::move(callback)) {}

std::expected<std::shared_ptr<TextBoxWidget>, StarException>
TextBoxWidget::create(GuiContext& context, String text, String hint, WidgetCallbackFunc callback,
                      std::optional<std::reference_wrapper<Batch>> batch) {
    auto widget = std::make_shared<TextBoxWidget>(ConstructionKey{}, context, std::move(text),
                                                  std::move(hint), std::move(callback));
    auto length = widget->text_.size();
    if (!length)
        return std::unexpected(std::move(length.error()));
    if (*length > std::numeric_limits<int>::max())
        return std::unexpected(GuiException("Text box content is too long"));
    widget->selectionAnchor_ = widget->cursorOffset_ = widget->textLength_ =
        static_cast<int>(*length);
    if (batch && batch->get()) {
        auto const& defaults = *batch->get();
        widget->textStyle_ = defaults.style;
        widget->cursorHoriz_ = defaults.horizontal;
        widget->cursorVert_ = defaults.vertical;
        widget->set_max_width(defaults.width);
    } else {
        if (auto initialized = widget->initialize_(); !initialized)
            return std::unexpected(std::move(initialized.error()));
        if (batch)
            batch->get().emplace(widget->textStyle_, widget->maxWidth_, widget->cursorHoriz_,
                                 widget->cursorVert_);
    }
    return widget;
}

std::expected<void, StarException> TextBoxWidget::initialize_() {
    auto assets = context().content().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto widthJson = config->get("textBoxDefaultWidth");
    if (!widthJson)
        return std::unexpected(std::move(widthJson.error()));
    auto width = widthJson->exact_int();
    if (!width || *width < -1 || *width > std::numeric_limits<int>::max() - 6)
        return std::unexpected(GuiException("Invalid text box width"));
    maxWidth_ = *width;
    auto styleJson = config->get("textBoxTextStyle");
    if (!styleJson)
        return std::unexpected(std::move(styleJson.error()));
    auto style = TextStyle::create(*styleJson);
    if (!style)
        return std::unexpected(std::move(style.error()));
    if (!style->fontSize || style->fontSize > std::numeric_limits<int>::max() - 2)
        return std::unexpected(GuiException("Invalid text box font size"));
    textStyle_ = std::move(*style);
    set_size({maxWidth_ + 6, textStyle_.fontSize + 2});
    auto horizontalJson = config->get("textboxCursorHorizontal");
    if (!horizontalJson)
        return std::unexpected(std::move(horizontalJson.error()));
    auto horizontal = json_to_vec2i(*horizontalJson);
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    auto verticalJson = config->get("textboxCursorVertical");
    if (!verticalJson)
        return std::unexpected(std::move(verticalJson.error()));
    auto vertical = json_to_vec2i(*verticalJson);
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    cursorHoriz_ = *horizontal;
    cursorVert_ = *vertical;
    return {};
}

std::expected<std::reference_wrapper<String const>, StarException>
TextBoxWidget::display_text_() const {
    if (display_)
        return std::cref(*display_);
    if (textHidden_) {
        auto masked = String::create('*', textLength_);
        if (!masked)
            return std::unexpected(std::move(masked.error()));
        display_ = std::move(*masked);
    } else {
        auto const& bytes = text_.utf8();
        auto next = bytes.find_first_of("\n\v");
        if (next == std::string::npos)
            return std::cref(text_);
        std::string display;
        display.reserve(bytes.size() + 2);
        std::size_t start = 0;
        do {
            display.append(bytes, start, next - start);
            display.append("↵");
            start = next + 1;
            next = bytes.find_first_of("\n\v", start);
        } while (next != std::string::npos);
        display.append(bytes, start);
        display_.emplace(std::move(display));
    }
    return std::cref(*display_);
}

namespace {

int anchor_width(HorizontalAnchor anchor, int width) {
    return anchor == HorizontalAnchor::RightAnchor  ? width
           : anchor == HorizontalAnchor::HMidAnchor ? width / 2
                                                    : 0;
}

}  // namespace

std::expected<TextBoxWidget::Widths, StarException>
TextBoxWidget::widths_(StringView text, int selectionAnchor) const {
    auto painter = context().text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    auto revision = painter->get().font_revision();
    if (!revision)
        return std::unexpected(std::move(revision.error()));
    auto scale = context().interface_scale();
    auto cursor = cursorOffset_;
    auto anchor = hAnchor_;
    if (measurement_ && measurement_->revision == *revision && measurement_->scale == scale &&
        measurement_->cursor == cursor &&
        (selectionAnchor == cursor || measurement_->anchor == selectionAnchor))
        return measurement_->widths;
    auto measure = [&](StringView part) -> std::expected<int, StarException> {
        if (part.utf8_size() == 0)
            return 0;
        return painter->get().string_width(part);
    };
    auto start = std::min(cursor, selectionAnchor);
    auto prefix = text.substr(0, start);
    if (!prefix)
        return std::unexpected(std::move(prefix.error()));
    auto left = measure(*prefix);
    if (!left)
        return std::unexpected(std::move(left.error()));

    auto end = *prefix;
    int right = *left;
    if (selectionAnchor != cursor) {
        auto rest = StringView(text.utf8().substr(prefix->utf8_size()));
        auto selected = rest.substr(0, std::abs(selectionAnchor - cursor));
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        // Measure from the beginning so commands before the selection still apply.
        end = StringView(text.utf8().substr(0, prefix->utf8_size() + selected->utf8_size()));
        auto width = measure(end);
        if (!width)
            return std::unexpected(std::move(width.error()));
        right = *width;
    }
    int full = 0;
    if (anchor != HorizontalAnchor::LeftAnchor) {
        if (end.utf8_size() == text.utf8_size()) {
            full = right;
        } else {
            auto width = measure(text);
            if (!width)
                return std::unexpected(std::move(width.error()));
            full = *width;
        }
    }
    Widths widths{(cursor == start ? *left : right) - anchor_width(anchor, full),
                  std::min(*left, right), std::abs(right - *left), full};
    measurement_ = Measurement{widths, cursor, selectionAnchor, scale, *revision};
    return widths;
}

float TextBoxWidget::shift_(float cursor) const {
    if (maxWidth_ == -1 || !overfillMode_)
        return 0;
    return hAnchor_ == HorizontalAnchor::RightAnchor ? std::min(0.f, cursor + maxWidth_)
                                                     : std::max(0.f, cursor - maxWidth_);
}

std::expected<void, StarException> TextBoxWidget::render_impl() {
    if (!editorRendering_)
        return {};
    auto display = display_text_();
    if (!display)
        return std::unexpected(std::move(display.error()));
    auto const& text = display->get();
    float cursorOffset = 0;
    Vec2F pos(screen_position());
    if (hAnchor_ == HorizontalAnchor::HMidAnchor)
        pos[0] += size()[0] / 2.0f;
    else if (hAnchor_ == HorizontalAnchor::RightAnchor)
        pos[0] += size()[0];
    auto styled = context().set_text_style(textStyle_);
    if (!styled)
        return std::unexpected(std::move(styled.error()));
    auto draw = [&]() -> std::expected<void, StarException> {
        auto widths = widths_(text, selectionAnchor_);
        if (!widths)
            return std::unexpected(std::move(widths.error()));
        float scale = context().interface_scale();
        cursorOffset = widths->cursor / scale;
        pos[0] -= shift_(cursorOffset);
        float blueRate = isHover_ && !isPressed_ ? 0.2f : 0.0f;
        auto color = Color::rgba(textStyle_.color);
        if (text_.empty())
            color = color.mix(Color::rgb_f(0.3f, 0.3f, 0.3f), 0.8f);
        styled->get().color = color.mix(Color::rgb_f(0, 0, 1), blueRate).to_rgba();
        if (selectionAnchor_ != cursorOffset_) {
            int left = static_cast<int>(widths->selectionStart / scale);
            int width = static_cast<int>(widths->selection / scale);
            int offset = anchor_width(hAnchor_, static_cast<int>(widths->full / scale));
            auto highlighted =
                context().draw_interface_quad(RectF::with_size(pos + Vec2F(left - offset, 0),
                                                               Vec2F(width, textStyle_.fontSize)),
                                              Vec4B(70, 100, 180, 160));
            if (!highlighted)
                return std::unexpected(std::move(highlighted.error()));
        }
        auto result =
            context().render_interface_text(text_.empty() ? hint_ : text,
                                            {pos, hAnchor_, VerticalAnchor::BottomAnchor});
        if (!result)
            return std::unexpected(std::move(result.error()));
        return {};
    };
    auto rendered = draw();
    auto cleared = context().clear_text_style();
    if (!rendered)
        return std::unexpected(std::move(rendered.error()));
    if (!cleared)
        return std::unexpected(std::move(cleared.error()));
    auto focused = has_focus();
    if (!focused)
        return std::unexpected(std::move(focused.error()));
    if (*focused) {
        float cc =
            0.6f +
            0.4f *
                std::sin(static_cast<double>(
                             std::chrono::time_point_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() + std::chrono::microseconds(500))
                                 .time_since_epoch()
                                 .count()) /
                         300.0);
        auto cursorColor = Color::rgb_f(cc, cc, cc).to_rgba();
        float fontSize = textStyle_.fontSize;
        auto vertical =
            context().draw_interface_line(pos + Vec2F(cursorOffset, fontSize * cursorVert_[0]),
                                          pos + Vec2F(cursorOffset, fontSize * cursorVert_[1]),
                                          cursorColor);
        if (!vertical)
            return std::unexpected(std::move(vertical.error()));
        auto horizontal =
            context().draw_interface_line(pos + Vec2F(cursorOffset + fontSize * cursorHoriz_[0],
                                                      fontSize * cursorVert_[0]),
                                          pos + Vec2F(cursorOffset + fontSize * cursorHoriz_[1],
                                                      fontSize * cursorVert_[0]),
                                          cursorColor);
        if (!horizontal)
            return std::unexpected(std::move(horizontal.error()));
    }
    if (drawBorder_)
        return context().draw_interface_poly_lines(PolyF(screen_bound_rect()),
                                                   Color::PALETTE_WHITE.to_rgba());
    return {};
}

std::expected<int, StarException> TextBoxWidget::get_cursor_draw_offset() const {
    auto display = display_text_();
    if (!display)
        return std::unexpected(std::move(display.error()));
    return cursor_offset_(display->get());
}

std::expected<int, StarException> TextBoxWidget::cursor_offset_(String const& display) const {
    auto styled = context().set_text_style(textStyle_);
    if (!styled)
        return std::unexpected(std::move(styled.error()));
    auto widths = widths_(display, cursorOffset_);
    auto cleared = context().clear_text_style();
    if (!widths)
        return std::unexpected(std::move(widths.error()));
    if (!cleared)
        return std::unexpected(std::move(cleared.error()));
    return widths->cursor;
}

std::expected<void, StarException> TextBoxWidget::update(float dt) {
    auto updated = Widget::update(dt);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    if (repeatCode_ != SpecialRepeatKeyCodes::None &&
        std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() +
                                                                std::chrono::microseconds(500)) >=
            repeatKeyThreshold_) {
        repeatKeyThreshold_ += std::chrono::milliseconds(50);
        return step_(repeatCode_, 1, repeatSelecting_);
    }
    return {};
}

String const& TextBoxWidget::get_text() const {
    return text_;
}

std::expected<bool, StarException> TextBoxWidget::set_text(String const& text, bool callback,
                                                           bool moveCursor) {
    if (text_ == text)
        return true;
    auto valid = new_text_valid_(text);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    if (!*valid)
        return false;
    auto length = text.size();
    if (!length)
        return std::unexpected(std::move(length.error()));
    if (*length > std::numeric_limits<int>::max())
        return std::unexpected(GuiException("Text box content is too long"));
    commit_(text, static_cast<int>(*length));
    cursorOffset_ = moveCursor ? textLength_ : std::min(cursorOffset_, textLength_);
    selectionAnchor_ = cursorOffset_;
    repeatCode_ = SpecialRepeatKeyCodes::None;
    if (callback) {
        if (auto called = notify_(); !called)
            return std::unexpected(std::move(called.error()));
    }
    return true;
}

void TextBoxWidget::commit_(String text, int length) {
    text_ = std::move(text);
    textLength_ = length;
    measurement_.reset();
    display_.reset();
}

std::expected<void, StarException> TextBoxWidget::notify_() {
    if (!callback_)
        return std::unexpected(GuiException("Text box callback is not configured"));
    auto owner = shared_from_this();
    return callback_(*this);
}

String const& TextBoxWidget::get_hint() const {
    return hint_;
}

void TextBoxWidget::set_hint(String const& hint) {
    hint_ = hint;
}

int TextBoxWidget::get_cursor_position() const {
    return cursorOffset_;
}

std::expected<void, StarException> TextBoxWidget::set_cursor_position(int cursorPosition) {
    return set_selection(cursorPosition, cursorPosition);
}

std::expected<void, StarException> TextBoxWidget::set_selection(int anchor, int cursor) {
    repeatCode_ = SpecialRepeatKeyCodes::None;
    cursorOffset_ = std::clamp(cursor, 0, textLength_);
    selectionAnchor_ = std::clamp(anchor, 0, textLength_);
    return {};
}

void TextBoxWidget::set_editor_rendering(bool enabled) {
    editorRendering_ = enabled;
}

void TextBoxWidget::set_text_style(TextStyle const& style) {
    measurement_.reset();
    textStyle_ = style;
}

std::expected<Json, StarException> TextBoxWidget::editor_state() const {
    auto text = display_text_();
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto offset = cursor_offset_(text->get());
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    return JsonObject{{"text", text_},
                      {"displayText", text->get()},
                      {"cursor", cursorOffset_},
                      {"anchor", selectionAnchor_},
                      {"selectionStart", std::min(selectionAnchor_, cursorOffset_)},
                      {"selectionEnd", std::max(selectionAnchor_, cursorOffset_)},
                      {"cursorOffset", *offset / context().interface_scale()}};
}

bool TextBoxWidget::get_hidden() const {
    return textHidden_;
}

void TextBoxWidget::set_hidden(bool hidden) {
    if (textHidden_ == hidden)
        return;
    measurement_.reset();
    display_.reset();
    textHidden_ = hidden;
}

String const& TextBoxWidget::get_regex() const {
    return regex_;
}

void TextBoxWidget::set_regex(String const& regex) {
    if (regex_ == regex)
        return;
    pattern_.reset();
    regex_ = regex;
}

void TextBoxWidget::set_color(Color const& color) {
    textStyle_.color = color.to_rgba();
}

void TextBoxWidget::set_directives(String const& directives) {
    textStyle_.directives = directives;
}

void TextBoxWidget::set_font_size(int fontSize) {
    measurement_.reset();
    bool automatic = size().y() == static_cast<int>(textStyle_.fontSize + 2);
    textStyle_.fontSize = std::clamp(fontSize, 1, std::numeric_limits<int>::max() - 2);
    if (automatic)
        set_size({size().x(), static_cast<int>(textStyle_.fontSize) + 2});
}

void TextBoxWidget::set_font(String const& font) {
    measurement_.reset();
    textStyle_.font = font;
}

void TextBoxWidget::set_max_width(int maxWidth) {
    maxWidth_ = std::clamp(maxWidth, -1, std::numeric_limits<int>::max() - 6);
    set_size({maxWidth_ + 6, textStyle_.fontSize + 2});
}

void TextBoxWidget::set_overfill_mode(bool overtype) {
    overfillMode_ = overtype;
}

void TextBoxWidget::set_on_blur_callback(WidgetCallbackFunc onBlur) {
    onBlur_ = onBlur ? std::make_shared<WidgetCallbackFunc>(std::move(onBlur)) : nullptr;
}

void TextBoxWidget::set_on_enter_key_callback(WidgetCallbackFunc onEnterKey) {
    onEnterKey_ =
        onEnterKey ? std::make_shared<WidgetCallbackFunc>(std::move(onEnterKey)) : nullptr;
}

void TextBoxWidget::set_on_escape_key_callback(WidgetCallbackFunc onEscapeKey) {
    onEscapeKey_ =
        onEscapeKey ? std::make_shared<WidgetCallbackFunc>(std::move(onEscapeKey)) : nullptr;
}

void TextBoxWidget::set_next_focus(std::optional<String> nextFocus) {
    nextFocus_ = std::move(nextFocus);
}

void TextBoxWidget::set_prev_focus(std::optional<String> prevFocus) {
    prevFocus_ = std::move(prevFocus);
}

void TextBoxWidget::reset_pointer_state_() noexcept {
    isHover_ = false;
    isPressed_ = false;
}

void TextBoxWidget::reset_focus_state_() noexcept {
    Widget::reset_focus_state_();
    repeatCode_ = SpecialRepeatKeyCodes::None;
}

std::expected<void, StarException> TextBoxWidget::cancel_pointer_input() {
    reset_pointer_state_();
    return Widget::cancel_pointer_input();
}

std::expected<void, StarException> TextBoxWidget::mouse_over() {
    auto over = Widget::mouse_over();
    if (!over)
        return std::unexpected(std::move(over.error()));
    isHover_ = true;
    return {};
}

std::expected<void, StarException> TextBoxWidget::mouse_out() {
    reset_pointer_state_();
    return Widget::mouse_out();
}

std::expected<void, StarException> TextBoxWidget::mouse_return_still_down() {
    auto returned = Widget::mouse_return_still_down();
    if (!returned)
        return std::unexpected(std::move(returned.error()));
    isHover_ = true;
    isPressed_ = true;
    return {};
}

std::expected<void, StarException> TextBoxWidget::blur() {
    if (!focused)
        return {};
    if (auto blurred = Widget::blur(); !blurred)
        return blurred;
    if (auto hook = onBlur_) {
        auto owner = shared_from_this();
        return (*hook)(*this);
    }
    return {};
}

std::expected<KeyboardCaptureMode, StarException> TextBoxWidget::keyboard_capture_mode() const {
    if (active()) {
        auto focused = has_focus();
        if (!focused)
            return std::unexpected(std::move(focused.error()));
        if (*focused)
            return KeyboardCaptureMode::TextInput;
    }
    return KeyboardCaptureMode::None;
}

std::expected<std::optional<std::pair<RectI, int>>, StarException>
TextBoxWidget::keyboard_capture_area() const {
    if (active()) {
        auto focused = has_focus();
        if (!focused)
            return std::unexpected(std::move(focused.error()));
        if (*focused) {
            auto offset = get_cursor_draw_offset();
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            float scale = context().interface_scale();
            float origin = hAnchor_ == HorizontalAnchor::HMidAnchor    ? size().x() / 2.f
                           : hAnchor_ == HorizontalAnchor::RightAnchor ? size().x()
                                                                       : 0.f;
            auto cursor = *offset + (origin - shift_(*offset / scale)) * scale;
            return std::make_pair(screen_bound_rect().scaled(scale),
                                  static_cast<int>(std::round(cursor)));
        }
    }
    return std::nullopt;
}

std::expected<bool, StarException> TextBoxWidget::send_event(InputEvent const& event) {
    auto focused = has_focus();
    if (!focused)
        return std::unexpected(std::move(focused.error()));
    if (!*focused)
        return false;
    auto owner = shared_from_this();
    bool release = std::holds_alternative<KeyUpEvent>(event);
    if (release) {
        repeatCode_ = SpecialRepeatKeyCodes::None;
    } else {
        auto handled = inner_send_event_(event);
        if (!handled || !*handled)
            return handled;
    }
    if (auto called = notify_(); !called)
        return std::unexpected(std::move(called.error()));
    return !release;
}

std::expected<bool, StarException> TextBoxWidget::inner_send_event_(InputEvent const& event) {
    if (std::holds_alternative<KeyDownEvent>(event)) {
        auto const& keyDown = std::get<KeyDownEvent>(event);
        repeatCode_ = SpecialRepeatKeyCodes::None;
        bool selecting = (keyDown.mods & (KeyMod::LShift | KeyMod::RShift)) != KeyMod::NoMod;
        repeatSelecting_ = selecting;
        if (keyDown.key == Key::Escape) {
            if (auto hook = onEscapeKey_) {
                auto called = (*hook)(*this);
                if (!called)
                    return std::unexpected(std::move(called.error()));
                return true;
            }
            return false;
        }
        if (keyDown.key == Key::Return || keyDown.key == Key::KeypadEnter) {
            if ((keyDown.mods & (KeyMod::LShift | KeyMod::RShift)) != KeyMod::NoMod) {
                auto modified = replace_selection_("\n");
                if (!modified)
                    return std::unexpected(std::move(modified.error()));
                return true;
            }
            if (auto hook = onEnterKey_) {
                auto called = (*hook)(*this);
                if (!called)
                    return std::unexpected(std::move(called.error()));
                return true;
            }
            return false;
        }
        if (keyDown.key == Key::Tab) {
            bool reverse = (keyDown.mods & (KeyMod::LShift | KeyMod::RShift)) != KeyMod::NoMod;
            auto const& target = reverse ? prevFocus_ : nextFocus_;
            if (auto owner = parent(); target && owner) {
                auto widget = owner->get().fetch_child(*target);
                if (!widget)
                    return std::unexpected(std::move(widget.error()));
                if (*widget) {
                    auto focused = (*widget)->focus();
                    if (!focused)
                        return std::unexpected(std::move(focused.error()));
                    return true;
                }
            }
            return false;
        }
        if ((keyDown.mods & (KeyMod::LCtrl | KeyMod::RCtrl)) != KeyMod::NoMod) {
            if (keyDown.key == Key::A) {
                selectionAnchor_ = 0;
                cursorOffset_ = textLength_;
                return true;
            }
            if (keyDown.key == Key::C || keyDown.key == Key::X) {
                // Preserve the engine's whole-field copy/cut when no selection exists.
                bool wholeField = selectionAnchor_ == cursorOffset_;
                auto selected = wholeField
                                    ? std::expected<String, StarException>(text_)
                                    : text_.substr(std::min(selectionAnchor_, cursorOffset_),
                                                   std::abs(cursorOffset_ - selectionAnchor_));
                if (!selected)
                    return std::unexpected(std::move(selected.error()));
                context().set_clipboard(std::move(*selected));
                if (keyDown.key == Key::X) {
                    // Whole-field cut is validated before changing either endpoint.
                    auto modified =
                        wholeField ? edit_text_(0, textLength_, "") : replace_selection_("");
                    if (!modified)
                        return std::unexpected(std::move(modified.error()));
                    if (*modified && wholeField)
                        selectionAnchor_ = cursorOffset_ = 0;
                }
                return true;
            }
            if (keyDown.key == Key::V) {
                auto modified = replace_selection_(context().get_clipboard());
                if (!modified)
                    return std::unexpected(std::move(modified.error()));
                return true;
            }
        }
        auto calculateSteps = [&](bool right) -> std::expected<int, StarException> {
            if ((keyDown.mods & (KeyMod::LCtrl | KeyMod::RCtrl | KeyMod::LAlt | KeyMod::RAlt)) !=
                KeyMod::NoMod) {
                auto boundary = text_.find_next_boundary(cursorOffset_, !right);
                if (!boundary)
                    return std::unexpected(std::move(boundary.error()));
                int steps = right ? static_cast<int>(*boundary) - cursorOffset_
                                  : cursorOffset_ - static_cast<int>(*boundary);
                return std::max(steps, 1);
            }
            return 1;
        };
        if (keyDown.key == Key::Backspace || keyDown.key == Key::Delete ||
            keyDown.key == Key::Left || keyDown.key == Key::Right) {
            bool right = keyDown.key == Key::Delete || keyDown.key == Key::Right;
            repeatKeyThreshold_ =
                std::chrono::round<std::chrono::milliseconds>(std::chrono::steady_clock::now()) +
                std::chrono::milliseconds(300);
            bool deleting = keyDown.key == Key::Backspace || keyDown.key == Key::Delete;
            if (selectionAnchor_ != cursorOffset_) {
                if (deleting) {
                    auto modified = replace_selection_("");
                    if (!modified)
                        return std::unexpected(std::move(modified.error()));
                    if (*modified)
                        repeatCode_ = right ? SpecialRepeatKeyCodes::Delete
                                            : SpecialRepeatKeyCodes::Backspace;
                    return true;
                }
                if (!selecting) {
                    cursorOffset_ = right ? std::max(selectionAnchor_, cursorOffset_)
                                          : std::min(selectionAnchor_, cursorOffset_);
                    selectionAnchor_ = cursorOffset_;
                    repeatCode_ =
                        right ? SpecialRepeatKeyCodes::Right : SpecialRepeatKeyCodes::Left;
                    return true;
                }
            }
            auto steps = calculateSteps(right);
            if (!steps)
                return std::unexpected(std::move(steps.error()));
            using enum SpecialRepeatKeyCodes;
            repeatCode_ = deleting ? (right ? Delete : Backspace) : (right ? Right : Left);
            if (auto applied = step_(repeatCode_, *steps, selecting); !applied)
                return std::unexpected(std::move(applied.error()));
            return true;
        }
        if (keyDown.key == Key::Home) {
            cursorOffset_ = 0;
            if (!selecting)
                selectionAnchor_ = cursorOffset_;
            return true;
        }
        if (keyDown.key == Key::End) {
            cursorOffset_ = textLength_;
            if (!selecting)
                selectionAnchor_ = cursorOffset_;
            return true;
        }
    }
    if (std::holds_alternative<TextInputEvent>(event)) {
        auto const& textInput = std::get<TextInputEvent>(event);
        repeatCode_ = SpecialRepeatKeyCodes::None;
        auto modified = replace_selection_(textInput.text);
        if (!modified)
            return std::unexpected(std::move(modified.error()));
        return true;
    }
    return false;
}

void TextBoxWidget::set_draw_border(bool drawBorder) {
    drawBorder_ = drawBorder;
}

void TextBoxWidget::set_text_align(HorizontalAnchor hAnchor) {
    measurement_.reset();
    hAnchor_ = hAnchor;
}

std::expected<bool, StarException> TextBoxWidget::edit_text_(std::size_t start, std::size_t count,
                                                             String const& replacement) {
    auto added = replacement.size();
    if (!added)
        return std::unexpected(std::move(added.error()));
    auto kept = textLength_ - count;
    if (*added > std::numeric_limits<int>::max() - kept)
        return std::unexpected(GuiException("Text box content is too long"));
    auto bytes = std::string_view(text_.utf8());
    auto first = start;
    auto removed = count;
    if (bytes.size() != static_cast<std::size_t>(textLength_)) {
        auto prefix = StringView(text_).substr(0, start);
        if (!prefix)
            return std::unexpected(std::move(prefix.error()));
        first = prefix->utf8_size();
        auto part = StringView(bytes.substr(first)).substr(0, count);
        if (!part)
            return std::unexpected(std::move(part.error()));
        removed = part->utf8_size();
    }
    if (bytes.substr(first, removed) == replacement.utf8())
        return true;
    std::string result;
    result.reserve(bytes.size() - removed + replacement.utf8().size());
    result.append(bytes.substr(0, first))
        .append(replacement.utf8())
        .append(bytes.substr(first + removed));
    String candidate(std::move(result));
    auto valid = new_text_valid_(candidate);
    if (!valid || !*valid)
        return valid;
    commit_(std::move(candidate), static_cast<int>(kept + *added));
    return true;
}

std::expected<bool, StarException> TextBoxWidget::replace_selection_(String const& replacement) {
    int start = std::min(selectionAnchor_, cursorOffset_);
    int count = std::abs(cursorOffset_ - selectionAnchor_);
    int kept = textLength_ - count;
    auto accepted = edit_text_(start, count, replacement);
    if (accepted && *accepted)
        selectionAnchor_ = cursorOffset_ = start + (textLength_ - kept);
    return accepted;
}

std::expected<void, StarException> TextBoxWidget::step_(SpecialRepeatKeyCodes code, int steps,
                                                        bool selecting) {
    using enum SpecialRepeatKeyCodes;
    bool right = code == Right || code == Delete;
    steps = std::min(steps, right ? textLength_ - cursorOffset_ : cursorOffset_);
    if (code == Left || code == Right) {
        cursorOffset_ += right ? steps : -steps;
        if (!selecting)
            selectionAnchor_ = cursorOffset_;
        return {};
    }
    // Constrained fields must accept every intermediate deletion.
    bool batch = regex_.utf8() == DEFAULT_REGEX && (maxWidth_ == -1 || overfillMode_);
    while (steps) {
        int count = batch ? steps : 1;
        int start = right ? cursorOffset_ : cursorOffset_ - count;
        auto accepted = edit_text_(start, count, "");
        if (!accepted)
            return std::unexpected(std::move(accepted.error()));
        if (!*accepted)
            break;
        selectionAnchor_ = cursorOffset_ = start;
        steps -= count;
    }
    return {};
}

std::expected<bool, StarException> TextBoxWidget::new_text_valid_(String const& text) const {
    if (regex_.utf8() != DEFAULT_REGEX) {
        if (!pattern_) {
            auto compiled = CompiledRegex::compile(regex_, true);
            if (!compiled)
                return std::unexpected(std::move(compiled.error()));
            pattern_.emplace(std::move(*compiled));
        }
        if (!pattern_->matches(text, true))
            return false;
    }
    if (maxWidth_ != -1 && !overfillMode_) {
        auto styled = context().set_text_style(textStyle_);
        if (!styled)
            return std::unexpected(std::move(styled.error()));
        auto width = context().string_interface_width(text);
        auto cleared = context().clear_text_style();
        if (!width)
            return std::unexpected(std::move(width.error()));
        if (!cleared)
            return std::unexpected(std::move(cleared.error()));
        return *width <= maxWidth_;
    }
    return true;
}

}  // namespace Star
