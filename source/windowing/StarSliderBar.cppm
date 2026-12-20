module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.vector;
import star.casting;
import star.input_event;
import star.string;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.image_widget;

namespace Star {

struct SpinnerButtons {
    std::shared_ptr<ButtonWidget> down, up;

    static std::expected<SpinnerButtons, StarException>
    attach(Widget& container, ButtonWidget::Defaults& defaults, int offset,
           ButtonWidget::Images left, ButtonWidget::Images right, WidgetCallbackFunc backward,
           WidgetCallbackFunc forward);
};

class SliderBarWidget final : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<SliderBarWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<SliderBarWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<SliderBarWidget>, StarException>
    create(GuiContext& context, String const& grid, bool showSpinner,
           ButtonWidget::Defaults& defaults, std::optional<ButtonWidget::Images> images);
    SliderBarWidget(ConstructionKey, GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> hide() override;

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
    friend class PaneManager;
    void reset_focus_state_() noexcept override;
    void cancel_drag_();
    struct Drag {
        std::int64_t grab;
        std::int64_t target;
        bool released{};
    };
    SpinnerButtons arrows_;
    std::shared_ptr<ImageWidget> grid_;
    std::shared_ptr<ButtonWidget> jog_;
    int low_{};
    int high_{1};
    int delta_{1};
    int sliderValue_{};
    bool enabled_{true};
    bool dirty_{true};
    int origin_{}, width_{}, jogWidth_{};
    std::optional<Drag> drag_;
    std::shared_ptr<WidgetCallbackFunc> callback_;
};
}  // namespace Star

export module star.slider_bar;

export namespace Star {
using ::Star::SliderBarWidget;
using ::Star::SpinnerButtons;
}  // namespace Star
