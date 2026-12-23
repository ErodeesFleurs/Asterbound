module;
import std;
import star.format;
import star.memory;
import star.type_identity;
import star.json;
import star.vector;
import star.rect;
import star.input_event;
import star.string;
import star.list;
import star.set;
import star.widget;
import star.gui_reader;
import star.widget_parsing;

namespace Star {

class ListWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ListWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ListWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ListWidget>, StarException>
    create(GuiContext& context, Json const& schema);
    [[nodiscard]] static std::expected<std::shared_ptr<ListWidget>, StarException>
    create(GuiContext& context);

    RectI local_bound_rect() const override;

    // Callback is called when the selection changes
    void set_callback(WidgetCallbackFunc callback);

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> set_schema(Json const& schema);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException> construct_widget();
    using RowDefaults = WidgetParser::RowDefaults;
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    construct_widget(RowDefaults& defaults);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException> add_item();
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException> add_item(std::size_t at);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    add_item(std::shared_ptr<Widget> existingItem);
    // Append distinct, detached rows and lay them out together before returning.
    [[nodiscard]] std::expected<void, StarException>
    add_items(std::span<std::shared_ptr<Widget> const> items);
    [[nodiscard]] std::expected<void, StarException> remove_item(std::size_t at);
    [[nodiscard]] std::expected<void, StarException>
    remove_item(std::shared_ptr<Widget> const& item);
    [[nodiscard]] std::expected<void, StarException> clear();

    // Generic tree edits (including reparenting) maintain state without list callbacks.
    [[nodiscard]] std::expected<void, StarException>
    add_child(String const& name, std::shared_ptr<Widget> member) override;
    [[nodiscard]] std::expected<void, StarException>
    add_child_at(String const& name, std::shared_ptr<Widget> member, std::size_t at) override;
    bool remove_child(Widget& member) override;
    bool remove_child(String const& name) override;
    bool remove_child_at(std::size_t at) override;
    void remove_all_children() override;

    [[nodiscard]] std::size_t selected_item() const noexcept;
    [[nodiscard]] std::size_t item_position(std::shared_ptr<Widget> const& item) const;
    [[nodiscard]] std::shared_ptr<Widget> item_at(std::size_t n) const;
    [[nodiscard]] std::shared_ptr<Widget> selected_widget() const;
    [[nodiscard]] List<std::shared_ptr<Widget>> const& list() const noexcept;
    [[nodiscard]] std::size_t list_size() const noexcept;
    [[nodiscard]] std::expected<void, StarException> set_enabled(std::size_t pos, bool enabled);
    [[nodiscard]] std::expected<void, StarException> set_hovered(std::size_t pos, bool hovered);
    [[nodiscard]] std::expected<void, StarException> set_selected(std::size_t pos);
    [[nodiscard]] std::expected<void, StarException> clear_selected();
    [[nodiscard]] std::expected<void, StarException>
    set_selected_widget(std::shared_ptr<Widget> const& selected);

    void register_member_callback(String const& name, WidgetCallbackFunc const& callback);

    void set_fill_down(bool fillDown);
    [[nodiscard]] std::expected<void, StarException> set_columns(std::uint64_t columns);
private:
    explicit ListWidget(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException>
    draw_children(ChildTraversal& children) override;
    bool uniformRows_{};
    std::size_t lastBegin_{};
    std::size_t lastEnd_{};
    [[nodiscard]] std::expected<void, StarException> set_background_(std::size_t pos,
                                                                     String const& image);
    [[nodiscard]] std::expected<void, StarException> notify_selection_();
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    insert_item_(std::shared_ptr<Widget> item, std::size_t at);
    void remap_items_(std::size_t from, std::size_t to);
    void update_size_and_position_(std::size_t first, std::size_t previousSize);

    Json schema_;
    std::optional<std::reference_wrapper<Json const>> listTemplate_;
    GuiReader reader_;

    Set<std::size_t> disabledItems_;
    Set<std::size_t> hoveredItems_;
    std::size_t selectedItem_{npos};
    std::shared_ptr<WidgetCallbackFunc> callback_;

    String selectedBg_;
    String unselectedBg_;
    String hoverBg_;
    String disabledBg_;
    Vec2I spacing_{};
    Vec2I memberSize_{};
    std::size_t columns_{1};
    bool fillDown_{};
};

}  // namespace Star

export module star.list_widget;

export namespace Star {
using ::Star::ListWidget;
}
