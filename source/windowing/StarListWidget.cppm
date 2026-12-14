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
import star.widget_parsing;
import star.gui_reader;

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

    RectI relative_bound_rect() const override;

    // Callback is called when the selection changes
    void set_callback(WidgetCallbackFunc callback);

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> set_schema(Json const& schema);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException> construct_widget();
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException> add_item();
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException> add_item(std::size_t at);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    add_item(std::shared_ptr<Widget> existingItem);
    [[nodiscard]] std::expected<void, StarException> remove_item(std::size_t at);
    [[nodiscard]] std::expected<void, StarException> remove_item(std::shared_ptr<Widget> item);
    [[nodiscard]] std::expected<void, StarException> clear();
    std::size_t selected_item() const;
    std::size_t item_position(std::shared_ptr<Widget> item) const;
    std::shared_ptr<Widget> item_at(std::size_t n) const;
    std::shared_ptr<Widget> selected_widget() const;
    List<std::shared_ptr<Widget>> const& list() const;
    std::size_t list_size() const;
    [[nodiscard]] std::expected<void, StarException> set_enabled(std::size_t pos, bool enabled);
    [[nodiscard]] std::expected<void, StarException> set_hovered(std::size_t pos, bool hovered);
    [[nodiscard]] std::expected<void, StarException> set_selected(std::size_t pos);
    [[nodiscard]] std::expected<void, StarException> clear_selected();
    [[nodiscard]] std::expected<void, StarException>
    set_selected_widget(std::shared_ptr<Widget> selected);

    void register_member_callback(String const& name, WidgetCallbackFunc const& callback);

    void set_fill_down(bool fillDown);
    [[nodiscard]] std::expected<void, StarException> set_columns(std::uint64_t columns);
private:
    explicit ListWidget(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> set_background_(std::size_t pos,
                                                                     String const& image);
    void update_size_and_position_();

    Json schema_;
    std::optional<std::reference_wrapper<Json const>> listTemplate_;
    GuiReader reader_;

    Set<std::size_t> disabledItems_;
    std::size_t selectedItem_;
    WidgetCallbackFunc callback_;

    String selectedBg_;
    String unselectedBg_;
    String hoverBg_;
    String disabledBg_;
    Vec2I spacing_;

    bool fillDown_;
    std::uint64_t columns_;
};

}  // namespace Star

export module star.list_widget;

export namespace Star {
using ::Star::ListWidget;
}
