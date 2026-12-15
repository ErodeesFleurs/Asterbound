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
import star.button_group;
import star.button_widget;
import star.image_widget;

namespace Star {

// This class only does left right right now.  If you need advanced
// multiorientation physics please
// implement it in.
class SliderBarWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<SliderBarWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<SliderBarWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<SliderBarWidget>, StarException>
    create(GuiContext& context, String const& grid, bool showSpinner = true);

    [[nodiscard]] std::expected<void, StarException>
    set_jog_images(String const& baseImage, String const& hoverImage = "",
                   String const& pressedImage = "", String const& disabledImage = "");

    [[nodiscard]] std::expected<void, StarException> set_range(int low, int high, int delta);
    [[nodiscard]] std::expected<void, StarException> set_range(Vec2I const& range, int delta);
    [[nodiscard]] std::expected<void, StarException> set_val(int val,
                                                             bool callbackIfChanged = true);
    int val() const;

    void set_enabled(bool enabled);

    void set_callback(WidgetCallbackFunc callback);

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;
private:
    explicit SliderBarWidget(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> initialize_(String const& grid,
                                                                 bool showSpinner);
    [[nodiscard]] std::expected<void, StarException> left_callback_();
    [[nodiscard]] std::expected<void, StarException> right_callback_();

    std::shared_ptr<ButtonWidget> leftButton_;
    std::shared_ptr<ButtonWidget> rightButton_;
    std::shared_ptr<ImageWidget> grid_;
    std::shared_ptr<ButtonWidget> jog_;
    int low_;
    int high_;
    int delta_;
    int sliderValue_;

    bool updateJog_;

    Vec2I savedJogPos_;
    float jogDragPos_{};
    bool jogDragActive_;

    bool enabled_;

    WidgetCallbackFunc callback_;
};
}  // namespace Star

export module star.slider_bar;

export namespace Star {
using ::Star::SliderBarWidget;
}
