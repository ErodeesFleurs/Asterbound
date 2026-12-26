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
import star.directives;
import star.text;
import star.anchor_types;
import star.widget;
import star.button_group;

namespace Star {

class ButtonWidget : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    struct Sounds {
        StringList click, release, hover, hoverOff;
    };
public:
    struct Images {
        String base, hover, pressed, disabled;
        // Paths are parsed only when sizing or drawing this state.
        ImageScriptSource script{ImageScriptScope::current()};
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
    [[nodiscard]] std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ButtonWidget>();
    }

    ButtonWidget(ConstructionKey, GuiContext& context);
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

    // Called on release after checking, and on each visible held render when sustained.
    void set_callback(WidgetCallbackFunc callback);

    [[nodiscard]] std::shared_ptr<ButtonGroup> button_group() const;
    // Register before leaving the old group so ID exhaustion preserves membership.
    [[nodiscard]] std::expected<void, StarException>
    set_button_group(std::shared_ptr<ButtonGroup> buttonGroup, int id = ButtonGroup::NO_BUTTON);
    [[nodiscard]] int button_group_id() const;

    [[nodiscard]] bool is_hovered() const;

    [[nodiscard]] bool is_pressed() const;
    // Repeated down events for a single press share an ID, even before its first render.
    [[nodiscard]] std::uint32_t press_id() const noexcept;
    [[nodiscard]] std::expected<void, StarException> set_pressed(bool pressed);

    [[nodiscard]] bool is_checkable() const;
    void set_checkable(bool checkable);

    [[nodiscard]] bool is_highlighted() const;
    void set_highlighted(bool highlighted);

    [[nodiscard]] bool is_checked() const;
    // Silent write: does not enforce group exclusivity or notify callbacks.
    void set_checked(bool checked);
    // Either checks a button, or toggles the state, depending on whether the
    // button is part of an exclusive group or not.
    [[nodiscard]] std::expected<void, StarException> check();

    [[nodiscard]] bool sustain_callback_on_down_hold() const;
    void set_sustain_callback_on_down_hold(bool sustain);

    [[nodiscard]] std::expected<void, StarException> set_images(Images normal, Images selected,
                                                                Defaults& defaults);
    [[nodiscard]] std::expected<void, StarException> set_images(String const& baseImage,
                                                                String const& hoverImage = "",
                                                                String const& pressedImage = "",
                                                                String const& disabledImage = "");
    [[nodiscard]] std::expected<void, StarException>
    set_checked_images(String const& baseImage, String const& hoverImage = "",
                       String const& pressedImage = "", String const& disabledImage = "");
    void set_overlay_image(String const& overlayImage = "");

    // Used to offset drawing when the button is being pressed / checked
    [[nodiscard]] Vec2I const& pressed_offset() const;
    void set_pressed_offset(Vec2I const& offset);

    [[nodiscard]] virtual String const& get_text() const;
    virtual void set_text(String const& text);
    virtual void set_font_size(int size);
    virtual void set_font_directives(String directives);
    virtual void set_text_offset(Vec2I textOffset);

    void set_text_align(HorizontalAnchor hAnchor);
    void set_font_color(Color color);
    void set_font_color_disabled(Color color);
    void set_font_color_checked(Color color);

    [[nodiscard]] std::shared_ptr<Widget> get_child_at(Vec2I const& pos) override;

    void disable();
    void enable();
    void set_enabled(bool enabled);

    void set_invisible(bool invisible);
    void set_size(Vec2I const& size) override;
protected:
    [[nodiscard]] std::uint64_t image_revision() const {
        return imageRevision_;
    }
    [[nodiscard]] std::expected<bool, StarException>
    setup_draw_region(RectI const& region) override;
    explicit ButtonWidget(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> initialize();

    RectI get_scissor_rect() const override;
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
    void reset_pointer_state() noexcept override;
private:
    friend class ButtonGroup;
    friend class TabSetWidget;
    friend class SliderBarWidget;

    [[nodiscard]] std::expected<void, StarException> press_from_pointer_();
    [[nodiscard]] std::expected<void, StarException> invoke_callback_();
    struct ImageUpdate;
    [[nodiscard]] std::expected<void, StarException> refresh_images_(bool resize);
    [[nodiscard]] std::expected<void, StarException> update_size_(ImageUpdate normal,
                                                                  ImageUpdate selected,
                                                                  std::optional<String>& suffix,
                                                                  bool resize = true);

    enum class PressState : std::uint8_t { Released, Pressed, Releasing };

    std::shared_ptr<WidgetCallbackFunc const> callback_;
    std::weak_ptr<ButtonGroup> buttonGroup_;
    std::shared_ptr<Sounds const> sounds_;
    int buttonGroupId_ = ButtonGroup::NO_BUTTON;
    std::uint32_t pressId_{};
    PressState pressState_ = PressState::Released;
    bool checked_{};
    bool hovered_{};
    bool checkable_{};
    bool disabled_{};
    bool highlighted_{};
    bool sustain_{};
    bool invisible_{};

    std::uint64_t imageRevision_{};
    Images images_;
    Images checkedImages_;
    String overlayImage_;
    ImageScriptSource overlayScript_;
    Vec2I pressedOffset_{};
    Vec2U buttonBoundSize_{};
    bool imageSized_ = true;
    bool autoDisabled_{};
    bool autoDisabledChecked_{};

    HorizontalAnchor hTextAnchor_ = HorizontalAnchor::HMidAnchor;
    TextStyle textStyle_;
    String text_;
    Vec2I textOffset_{};
    Vec4B fontColor_ = Color::PALETTE_WHITE.to_rgba();
    Vec4B fontColorDisabled_ = Color::PALETTE_GRAY.to_rgba();
    std::optional<Vec4B> fontColorChecked_;
    [[nodiscard]] Vec2I visual_offset_() const;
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
