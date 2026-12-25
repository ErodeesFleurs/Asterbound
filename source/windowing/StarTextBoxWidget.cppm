module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.vector;
import star.casting;
import star.input_event;
import star.rect;
import star.color;
import star.font;
import star.string_view;
import star.directives;
import star.string;
import star.text;
import star.anchor_types;
import star.text_painter;
import star.gui_types;
import star.gui_context;
import star.widget;

namespace Star {

class TextBoxWidget final : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    enum class SpecialRepeatKeyCodes { None, Delete, Backspace, Left, Right };
public:
    TextBoxWidget(ConstructionKey, GuiContext& context, String text, String hint,
                  WidgetCallbackFunc callback);
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TextBoxWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<TextBoxWidget>();
    }

    struct Defaults {
        TextStyle style;
        int width;
        Vec2I horizontal, vertical;
    };
    using Batch = std::optional<Defaults>;
    [[nodiscard]] static std::expected<std::shared_ptr<TextBoxWidget>, StarException>
    create(GuiContext& context, String startingText, String hint, WidgetCallbackFunc callback,
           std::optional<std::reference_wrapper<Batch>> batch = {});

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    String const& get_text() const;
    [[nodiscard]] std::expected<bool, StarException>
    set_text(String const& text, bool callback = true, bool moveCursor = true);

    String const& get_hint() const;
    void set_hint(String const& hint);

    int get_cursor_position() const;
    [[nodiscard]] std::expected<void, StarException> set_cursor_position(int cursorPosition);
    [[nodiscard]] std::expected<void, StarException> set_selection(int anchor, int cursor);
    [[nodiscard]] std::expected<Json, StarException> editor_state() const;
    void set_editor_rendering(bool enabled);
    static constexpr int MAX_FONT_SIZE = std::numeric_limits<int>::max() - 2;
    [[nodiscard]] std::expected<void, StarException> set_text_style(TextStyle const& style);

    bool get_hidden() const;
    void set_hidden(bool hidden);

    String const& get_regex() const;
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
    void reset_pointer_state() noexcept override;
    void reset_focus_state() noexcept override;
private:
    struct Widths {
        int cursor, selectionStart, selection, full;
    };
    struct Measurement {
        Widths widths;
        int cursor, anchor;
        float scale;
        std::uint64_t revision;
    };
    mutable std::optional<Measurement> measurement_;
    mutable std::optional<String> display_;
    mutable std::optional<CompiledRegex> pattern_;
    int textLength_{};
    [[nodiscard]] std::expected<Widths, StarException> widths_(StringView text, int anchor) const;
    [[nodiscard]] float shift_(float cursor) const;
    [[nodiscard]] std::expected<void, StarException> notify_();
    [[nodiscard]] std::expected<void, StarException> step_(SpecialRepeatKeyCodes code, int steps,
                                                           bool selecting);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<std::reference_wrapper<String const>, StarException>
    display_text_() const;
    [[nodiscard]] std::expected<int, StarException> cursor_offset_(String const& display) const;
    [[nodiscard]] std::expected<bool, StarException> inner_send_event_(InputEvent const& event);
    void commit_(String text, int length);
    [[nodiscard]] std::expected<bool, StarException>
    edit_text_(std::size_t start, std::size_t count, String const& replacement);
    [[nodiscard]] std::expected<bool, StarException> new_text_valid_(String const& text) const;
    [[nodiscard]] std::expected<bool, StarException> replace_selection_(String const& replacement);

    bool textHidden_{};
    String text_;
    String hint_;
    static constexpr std::string_view DEFAULT_REGEX = "[\\s\\S]*";
    String regex_{DEFAULT_REGEX};
    HorizontalAnchor hAnchor_{HorizontalAnchor::LeftAnchor};
    TextStyle textStyle_;
    int maxWidth_{};
    int cursorOffset_{};
    int selectionAnchor_{};
    bool repeatSelecting_{};
    bool editorRendering_{true};
    bool isHover_{};
    bool isPressed_{};
    SpecialRepeatKeyCodes repeatCode_{};
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        repeatKeyThreshold_;
    WidgetCallbackFunc callback_;
    using Hook = std::shared_ptr<WidgetCallbackFunc const>;
    Hook onBlur_, onEnterKey_, onEscapeKey_;
    std::optional<String> nextFocus_;
    std::optional<String> prevFocus_;
    bool drawBorder_{};
    Vec2I cursorHoriz_{};
    Vec2I cursorVert_{};
    bool overfillMode_{true};
};

}  // namespace Star

export module star.text_box_widget;

export namespace Star {
using ::Star::TextBoxWidget;
}  // namespace Star
