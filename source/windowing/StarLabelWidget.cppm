module;
import std;
import star.type_identity;
import star.json;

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
           HorizontalAnchor const& hAnchor = HorizontalAnchor::LeftAnchor,
           VerticalAnchor const& vAnchor = VerticalAnchor::BottomAnchor,
           std::optional<unsigned> wrapWidth = {}, std::optional<float> lineSpacing = {});

    String const& text() const;
    std::optional<unsigned> get_text_char_limit() const;
    [[nodiscard]] std::expected<void, StarException> set_text(String newText);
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

    RectI relative_bound_rect() const override;
protected:
    RectI get_scissor_rect() const override;
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    LabelWidget(GuiContext& context, HorizontalAnchor hAnchor, VerticalAnchor vAnchor,
                std::optional<unsigned> wrapWidth);
    [[nodiscard]] std::expected<void, StarException> update_text_region_();

    String text_;
    TextStyle style_;
    HorizontalAnchor hAnchor_;
    VerticalAnchor vAnchor_;
    std::optional<unsigned> wrapWidth_;
    std::optional<float> lineSpacing_;
    std::optional<unsigned> textCharLimit_;
    RectI textRegion_;
};

}  // namespace Star

export module star.label_widget;

export namespace Star {
using ::Star::LabelWidget;
}
