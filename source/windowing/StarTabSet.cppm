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
    ButtonWidget::Images normal, selected;
    std::optional<Vec2I> pressedOffset;
    Vec2I textOffset{}, spacing{};
};

class TabSetWidget final : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TabSetWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<TabSetWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<TabSetWidget>, StarException>
    create(GuiContext& context, TabSetConfig config);
    TabSetWidget(ConstructionKey, GuiContext& context, TabSetConfig config);

    void set_size(Vec2I const& size) override;
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    [[nodiscard]] std::expected<void, StarException> add_tab(String const& widgetName,
                                                             std::shared_ptr<Widget> widget,
                                                             String const& title,
                                                             ButtonWidget::Defaults& defaults);

    std::size_t tab_count() const;
    [[nodiscard]] std::expected<void, StarException> tab_select(std::size_t page);
    std::size_t selected_tab() const;

    // Callback is called when the tab changes
    void set_callback(WidgetCallbackFunc callback);
private:
    struct Entry {
        std::weak_ptr<ButtonWidget> button;
        std::weak_ptr<Widget> page;
    };
    [[nodiscard]] bool paired_(std::size_t page) const;
    [[nodiscard]] std::expected<void, StarException> layout_();
    [[nodiscard]] std::expected<bool, StarException>
    setup_draw_region(RectI const& region) override;
    [[nodiscard]] std::expected<void, StarException> refresh_buttons_();
    void fit_rows_();

    Vec2I requestedSize_{};
    std::uint64_t imageRevision_{};
    struct TabBar;
    std::vector<Entry> entries_;
    TabSetConfig tabSetConfig_;
    std::shared_ptr<TabBar> tabBar_;
    std::shared_ptr<StackWidget> stack_;
    std::shared_ptr<WidgetCallbackFunc const> callback_;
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
