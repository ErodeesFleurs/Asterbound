module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.vector;
import star.casting;
import star.input_event;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.rect;
import star.application_controller;
import star.color;
import star.font;
import star.bi_map;
import star.ref_ptr;
import star.renderer;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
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

namespace Star {

enum class SpecialRepeatKeyCodes : String::Char { None, Delete, Backspace, Left, Right };

class TextBoxWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TextBoxWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<TextBoxWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<TextBoxWidget>, StarException>
    create(GuiContext& context, String const& startingText, String const& hint,
           WidgetCallbackFunc callback);

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    String const& get_text() const;
    [[nodiscard]] std::expected<bool, StarException>
    set_text(String const& text, bool callback = true, bool moveCursor = true);

    String const& get_hint() const;
    void set_hint(String const& hint);

    int const& get_cursor_position() const;
    [[nodiscard]] std::expected<void, StarException> set_cursor_position(int cursorPosition);
    [[nodiscard]] std::expected<void, StarException> set_selection(int anchor, int cursor);
    [[nodiscard]] std::expected<Json, StarException> editor_state() const;
    void set_editor_rendering(bool enabled);
    void set_text_style(TextStyle const& style);

    bool get_hidden() const;
    void set_hidden(bool hidden);

    // Set the regex that the text-box must match.  Defaults to .*
    String get_regex();
    void set_regex(String const& regex);

    void set_color(Color const& color);
    void set_directives(String const& directives);
    void set_font_size(int fontSize);
    void set_max_width(int maxWidth);
    void set_overfill_mode(bool overfillMode);

    void set_on_blur_callback(WidgetCallbackFunc onBlur);
    void set_on_enter_key_callback(WidgetCallbackFunc onEnterKey);
    void set_on_escape_key_callback(WidgetCallbackFunc onEscapeKey);

    void set_next_focus(std::optional<String> nextFocus);
    void set_prev_focus(std::optional<String> prevFocus);

    void set_font(String const& font);

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;

    void set_draw_border(bool drawBorder);
    void set_text_align(HorizontalAnchor hAnchor);
    [[nodiscard]] std::expected<int, StarException> get_cursor_draw_offset() const;

    [[nodiscard]] std::expected<void, StarException> mouse_over() override;
    [[nodiscard]] std::expected<void, StarException> mouse_out() override;
    [[nodiscard]] std::expected<void, StarException> mouse_return_still_down() override;

    [[nodiscard]] std::expected<void, StarException> blur() override;

    [[nodiscard]] std::expected<KeyboardCaptureMode, StarException>
    keyboard_capture_mode() const override;
    [[nodiscard]] std::expected<std::optional<std::pair<RectI, int>>, StarException>
    keyboard_capture_area() const override;
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
    void reset_pointer_state_() noexcept override;
    void reset_focus_state_() noexcept override;
private:
    TextBoxWidget(GuiContext& context, String const& startingText, String const& hint,
                  WidgetCallbackFunc callback);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<std::reference_wrapper<String const>, StarException>
    display_text_(String& storage) const;
    [[nodiscard]] std::expected<int, StarException> cursor_offset_(String const& display) const;
    [[nodiscard]] std::expected<bool, StarException> inner_send_event_(InputEvent const& event);
    [[nodiscard]] std::expected<bool, StarException> mod_text_(String const& text);
    [[nodiscard]] std::expected<bool, StarException>
    edit_text_(std::size_t start, std::size_t count, String const& replacement);
    [[nodiscard]] std::expected<bool, StarException> new_text_valid_(String const& text) const;
    [[nodiscard]] std::expected<bool, StarException> replace_selection_(String const& replacement);

    bool textHidden_;
    String text_;
    String hint_;
    String regex_;
    HorizontalAnchor hAnchor_;
    VerticalAnchor vAnchor_;
    TextStyle textStyle_;
    int maxWidth_;
    int cursorOffset_;
    int selectionAnchor_;
    bool repeatSelecting_;
    bool editorRendering_;
    bool isHover_;
    bool isPressed_;
    SpecialRepeatKeyCodes repeatCode_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        repeatKeyThreshold_;
    WidgetCallbackFunc callback_;
    WidgetCallbackFunc onBlur_;
    WidgetCallbackFunc onEnterKey_;
    WidgetCallbackFunc onEscapeKey_;
    std::optional<String> nextFocus_;
    std::optional<String> prevFocus_;
    bool drawBorder_;
    Vec2I cursorHoriz_;
    Vec2I cursorVert_;
    bool overfillMode_;
};

}  // namespace Star

export module star.text_box_widget;

export namespace Star {
using ::Star::SpecialRepeatKeyCodes;
using ::Star::TextBoxWidget;
}  // namespace Star
