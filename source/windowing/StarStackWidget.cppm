module;
import std;
import star.format;
import star.type_identity;
import star.casting;
import star.string;
import star.gui_context;
import star.widget;

namespace Star {

class StackWidget final : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<StackWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<StackWidget>();
    }

    using Widget::Widget;

    void set_pause_hidden_pages(bool pause) {
        pauseHidden_ = pause;
    }
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    [[nodiscard]] std::expected<void, StarException> show_page(std::size_t page);
    [[nodiscard]] std::expected<void, StarException> show_page(String const& name);

    [[nodiscard]] std::expected<void, StarException>
    add_child(String const& name, std::shared_ptr<Widget> member) override;
    [[nodiscard]] std::expected<void, StarException>
    add_child_at(String const& name, std::shared_ptr<Widget> member, std::size_t at) override;
    bool remove_child(Widget& member) override;
    bool remove_child(String const& name) override;
    bool remove_child_at(std::size_t at) override;
    void remove_all_children() override;
private:
    [[nodiscard]] std::expected<void, StarException> select_page_(std::shared_ptr<Widget> page);
    [[nodiscard]] std::expected<void, StarException> added_(std::shared_ptr<Widget> page,
                                                            bool moved);
    std::shared_ptr<Widget> shownPage_;
    std::size_t fallback_{};
    bool pauseHidden_{};
    bool switching_{};
};

}  // namespace Star

export module star.stack_widget;

export namespace Star {
using ::Star::StackWidget;
}
