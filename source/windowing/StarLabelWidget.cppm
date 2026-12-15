module;
import std;
import star.type_identity;
import star.vector;
import star.rect;
import star.color;
import star.string;
import star.text;
import star.anchor_types;
import star.text_painter;
import star.gui_types;
import star.gui_context;
import star.widget;

import star.format;
namespace Star {

class LabelWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LabelWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<LabelWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<LabelWidget>, StarException>
    create(GuiContext& context, String text = {}, Color const& color = Color::PALETTE_WHITE,
           HorizontalAnchor hAnchor = HorizontalAnchor::LeftAnchor,
           VerticalAnchor vAnchor = VerticalAnchor::BottomAnchor,
           std::optional<unsigned> wrapWidth = {}, std::optional<float> lineSpacing = {});

    [[nodiscard]] static std::expected<std::shared_ptr<LabelWidget>, StarException>
    create_styled(GuiContext& context, String text, TextStyle style, TextPositioning positioning);

    [[nodiscard]] String const& text() const noexcept {
        return text_;
    }
    [[nodiscard]] std::optional<unsigned> get_text_char_limit() const noexcept {
        return positioning_.charLimit;
    }
    [[nodiscard]] std::expected<void, StarException> refresh_layout();
    [[nodiscard]] std::expected<void, StarException> set_text(String const& text);
    [[nodiscard]] std::expected<void, StarException> set_text(String&& text);
    [[nodiscard]] std::expected<void, StarException> set_limited_text(String newText,
                                                                      unsigned charLimit);
    [[nodiscard]] std::expected<void, StarException> set_font_size(int fontSize);
    void set_font_mode(FontMode fontMode);
    void set_color(Color newColor);
    [[nodiscard]] std::expected<void, StarException> set_anchor(HorizontalAnchor hAnchor,
                                                                VerticalAnchor vAnchor);
    [[nodiscard]] std::expected<void, StarException>
    set_wrap_width(std::optional<unsigned> wrapWidth);
    [[nodiscard]] std::expected<void, StarException>
    set_line_spacing(std::optional<float> lineSpacing);
    [[nodiscard]] std::expected<void, StarException> set_directives(String const& directives);
    [[nodiscard]] std::expected<void, StarException>
    set_text_char_limit(std::optional<unsigned> charLimit);
    [[nodiscard]] std::expected<void, StarException> set_text_style(TextStyle const& style);
    [[nodiscard]] std::expected<void, StarException> set_font(String const& font);

    void set_size(Vec2I const& size) override {
        explicitSize_ = true;
        Widget::set_size(size);
    }
    void restore_intrinsic_size() {
        explicitSize_ = false;
        Widget::set_size(textRegion_.size());
    }
    RectI relative_bound_rect() const override;
protected:
    RectI get_scissor_rect() const override;
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    explicit LabelWidget(GuiContext& context) : Widget(context) {}
    [[nodiscard]] std::expected<void, StarException> measure_(String const& text,
                                                              TextStyle const& style,
                                                              TextPositioning const& position,
                                                              bool refresh = false);

    [[nodiscard]] std::expected<void, StarException>
    set_positioning_(TextPositioning const& position);

    bool explicitSize_{};
    String text_;
    TextStyle style_;
    TextPositioning positioning_;
    RectI textRegion_;
    std::uint64_t fontRevision_{};
    float scale_{};
};

}  // namespace Star

export module star.label_widget;

export namespace Star {
using ::Star::LabelWidget;
}
