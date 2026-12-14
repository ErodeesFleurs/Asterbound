module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.vector;
import star.input_event;
import star.rect;
import star.color;
import star.string;
import star.text;
import star.anchor_types;
import star.widget;
import star.button_group;

namespace Star {

class ButtonWidget : public Widget {
    struct Sounds {
        StringList click, release, hover, hoverOff;
    };
public:
    struct Images {
        String base, hover, pressed, disabled;
    };

    // One construction batch, never shared across readers or asset reloads.
    class Defaults {
        friend class ButtonWidget;
        Vec2I pressedOffset_;
        TextStyle textStyle_;
        std::shared_ptr<Sounds const> sounds_;
        std::optional<String> disabledSuffix_;

        [[nodiscard]] std::expected<void, StarException> load_(GuiContext& context);
    };

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ButtonWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ButtonWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ButtonWidget>, StarException>
    create(GuiContext& context);
    [[nodiscard]] static std::expected<std::shared_ptr<ButtonWidget>, StarException>
    create(GuiContext& context, Defaults& defaults);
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

    [[nodiscard]] std::shared_ptr<ButtonGroup> button_group() const;
    // Register before leaving the old group so ID exhaustion preserves membership.
    [[nodiscard]] std::expected<void, StarException>
    set_button_group(std::shared_ptr<ButtonGroup> buttonGroup, int id = ButtonGroup::NO_BUTTON);
    [[nodiscard]] int button_group_id() const;

    bool is_hovered() const;

    bool is_pressed() const;
    [[nodiscard]] std::expected<void, StarException> set_pressed(bool pressed);

    bool is_checkable() const;
    void set_checkable(bool checkable);

    bool is_highlighted() const;
    void set_highlighted(bool highlighted);

    [[nodiscard]] bool is_checked() const;
    // Silent write: does not enforce group exclusivity or notify callbacks.
    void set_checked(bool checked);
    // Either checks a button, or toggles the state, depending on whether the
    // button is part of an exclusive group or not.
    [[nodiscard]] std::expected<void, StarException> check();

    bool sustain_callback_on_down_hold();
    void set_sustain_callback_on_down_hold(bool sustain);

    [[nodiscard]] std::expected<void, StarException>
    set_images(Images normal, Images selected, Defaults& defaults);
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

private:
    friend class ButtonGroup;

    [[nodiscard]] std::expected<void, StarException> invoke_callback_();
    [[nodiscard]] std::expected<void, StarException> initialize_(Defaults& defaults);
    [[nodiscard]] std::expected<void, StarException>
    update_size_(Images const& normal, Images const& selected);

    enum class PressState { Released, Pressed, Releasing };

    std::shared_ptr<WidgetCallbackFunc const> callback_;
    std::weak_ptr<ButtonGroup> buttonGroup_;
    int buttonGroupId_ = ButtonGroup::NO_BUTTON;
    PressState pressState_ = PressState::Released;
    bool checked;
protected:
    bool hovered;
    bool checkable;

    bool disabled;
    bool highlighted;

    Images images_;
    Images checkedImages_;
    bool hasCheckedImages;

    String overlayImage;

    bool invisible;

    Vec2I pressedOffset;
    Vec2U buttonBoundSize;

    TextStyle textStyle;
    String text;
    Vec2I textOffset;

    std::shared_ptr<Sounds const> sounds_;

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
    if (auto group = buttonGroup_.lock())
        group->unregister_button_(*this);
}

}  // namespace Star

export module star.button_widget;

export namespace Star {
using ::Star::ButtonWidget;
}
