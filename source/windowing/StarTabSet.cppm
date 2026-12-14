module;
import std;
import star.format;
import star.type_identity;
import star.vector;
import star.rect;
import star.string;
import star.widget;
import star.button_widget;

namespace Star {

class FlowLayout;
class StackWidget;

struct TabSetConfig {
    String tabButtonBaseImage;
    String tabButtonHoverImage;
    String tabButtonPressedImage;
    String tabButtonBaseImageSelected;
    String tabButtonHoverImageSelected;
    String tabButtonPressedImageSelected;
    Vec2I tabButtonPressedOffset;
    Vec2I tabButtonTextOffset;
    Vec2I tabButtonSpacing;
};

class TabSetWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TabSetWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<TabSetWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<TabSetWidget>, StarException>
    create(GuiContext& context, TabSetConfig const& tabSetConfig);

    void set_size(Vec2I const& size) override;
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    [[nodiscard]] std::expected<void, StarException>
    add_tab(String const& widgetName, std::shared_ptr<Widget> widget, String const& title,
            ButtonWidget::Defaults& defaults);

    std::size_t tab_count() const;
    [[nodiscard]] std::expected<void, StarException> tab_select(std::size_t page);
    std::size_t selected_tab() const;

    // Callback is called when the tab changes
    void set_callback(WidgetCallbackFunc callback);
private:
    explicit TabSetWidget(GuiContext& context, TabSetConfig const& config);
    [[nodiscard]] std::expected<bool, StarException> setup_draw_region(RectI const& region) override;
    [[nodiscard]] std::expected<void, StarException> refresh_buttons_();
    [[nodiscard]] std::expected<void, StarException> fit_rows_();
    void set_bar_height_(int height);

    Vec2I requestedSize_{};
    std::uint64_t imageRevision_{};
    bool layoutPending_{};
    TabSetConfig tabSetConfig_;
    std::shared_ptr<FlowLayout> tabBar_;
    std::shared_ptr<StackWidget> stack_;
    WidgetCallbackFunc callback_;
    std::optional<std::size_t> lastSelected_;
};

}  // namespace Star

export module star.tab_set;

export namespace Star {
using ::Star::TabSetConfig;
using ::Star::TabSetWidget;
using ::Star::FlowLayout;
using ::Star::StackWidget;
}  // namespace Star
