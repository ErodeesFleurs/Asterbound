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
import star.button_group;

namespace Star {

class ButtonWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ButtonWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ButtonWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ButtonWidget>, StarException>
    create(GuiContext& context);
    [[nodiscard]] static std::expected<std::shared_ptr<ButtonWidget>, StarException>
    create(GuiContext& context, WidgetCallbackFunc callback, String const& baseImage,
           String const& hoverImage = "", String const& pressedImage = "",
           String const& disabledImage = "");
    ~ButtonWidget() override;

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;
    [[nodiscard]] std::expected<void, StarException> mouse_over() override;
    [[nodiscard]] std::expected<void, StarException> mouse_out() override;
    [[nodiscard]] std::expected<void, StarException> mouse_return_still_down() override;
    [[nodiscard]] std::expected<void, StarException> hide() override;

    // Callback is called when the checked / pressed state is changed.
    void set_callback(WidgetCallbackFunc callback);

    std::shared_ptr<ButtonGroup> button_group() const;
    // Sets the button group for this widget, and adds it to the button group if
    // it is not already added.  Additionally, sets the button as checkable.
    void set_button_group(std::shared_ptr<ButtonGroup> buttonGroup,
                          int id = ButtonGroup::NO_BUTTON);
    // If a button group is set, returns this button's id in the button group.
    int button_group_id();

    bool is_hovered() const;

    bool is_pressed() const;
    [[nodiscard]] std::expected<void, StarException> set_pressed(bool pressed);

    bool is_checkable() const;
    void set_checkable(bool checkable);

    bool is_highlighted() const;
    void set_highlighted(bool highlighted);

    bool is_checked() const;
    void set_checked(bool checked);
    // Either checks a button, or toggles the state, depending on whether the
    // button is part of an exclusive group or not.
    [[nodiscard]] std::expected<void, StarException> check();

    bool sustain_callback_on_down_hold();
    void set_sustain_callback_on_down_hold(bool sustain);

    [[nodiscard]] std::expected<void, StarException> set_images(String const& baseImage,
                                                                String const& hoverImage = "",
                                                                String const& pressedImage = "",
                                                                String const& disabledImage = "");
    [[nodiscard]] std::expected<void, StarException>
    set_checked_images(String const& baseImage, String const& hoverImage = "",
                       String const& pressedImage = "", String const& disabledImage = "");
    void set_overlay_image(String const& overlayImage = "");

    // Used to offset drawing when the button is being pressed / checked
    Vec2I const& pressed_offset() const;
    void set_pressed_offset(Vec2I const& offset);

    virtual String const& get_text() const;
    virtual void set_text(String const& text);
    virtual void set_font_size(int size);
    virtual void set_font_directives(String directives);
    virtual void set_text_offset(Vec2I textOffset);

    void set_text_align(HorizontalAnchor hAnchor);
    void set_font_color(Color color);
    void set_font_color_disabled(Color color);
    void set_font_color_checked(Color color);

    std::shared_ptr<Widget> get_child_at(Vec2I const& pos) override;

    void disable();
    void enable();
    void set_enabled(bool enabled);

    void set_invisible(bool invisible);
protected:
    RectI get_scissor_rect() const override;
    [[nodiscard]] std::expected<void, StarException> render_impl() override;

    [[nodiscard]] std::expected<void, StarException> draw_button_part(String const& image,
                                                                      Vec2F const& position);
    [[nodiscard]] std::expected<void, StarException> update_size();

    WidgetCallbackFunc callback;
    std::weak_ptr<ButtonGroup> buttonGroup;

    bool hovered;
    bool pressed;
    bool checkable;
    bool checked;

    bool disabled;
    bool highlighted;

    String baseImage;
    String hoverImage;
    String pressedImage;
    String disabledImage;

    bool hasCheckedImages;
    String baseImageChecked;
    String hoverImageChecked;
    String pressedImageChecked;
    String disabledImageChecked;

    String overlayImage;

    bool invisible;

    Vec2I pressedOffset;
    Vec2U buttonBoundSize;

    TextStyle textStyle;
    String text;
    Vec2I textOffset;

    StringList clickSounds;
    StringList releaseSounds;
    StringList hoverSounds;
    StringList hoverOffSounds;

    bool sustain;
protected:
    explicit ButtonWidget(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> initialize();
private:
    HorizontalAnchor hTextAnchor_;
    Color fontColor_;
    Color fontColorDisabled_;
    std::optional<Color> fontColorChecked_;
};

ButtonWidget::~ButtonWidget() {
    if (auto group = buttonGroup.lock())
        group->remove_button(*this);
}

}  // namespace Star

export module star.button_widget;

export namespace Star {
using ::Star::ButtonWidget;
}
