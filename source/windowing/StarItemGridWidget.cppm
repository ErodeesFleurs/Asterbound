module;
import std;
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
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.item_descriptor;

import star.format;
namespace Star {

class ItemBag;

class ItemGridWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ItemGridWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ItemGridWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ItemGridWidget>, StarException>
    create(GuiContext& context, std::shared_ptr<ItemBag const> bag, Vec2I const& dimensions,
           Vec2I const& spacing, String const& backingImage, unsigned bagOffset);
    [[nodiscard]] static std::expected<std::shared_ptr<ItemGridWidget>, StarException>
    create(GuiContext& context, std::shared_ptr<ItemBag const> bag, Vec2I const& dimensions,
           Vec2I const& rowSpacing, Vec2I const& columnSpacing, String const& backingImage,
           unsigned bagOffset);

    std::shared_ptr<ItemBag const> bag() const;

    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    item_at(Vec2I const& position) const;
    // Item indices (including selected_index) address the underlying bag.
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    item_at(std::size_t index) const;
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException> selected_item() const;

    [[nodiscard]] std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
    item_widget_at(Vec2I const& position) const;
    // Widget and position indices are local to the visible grid.
    std::shared_ptr<ItemSlotWidget> item_widget_at(std::size_t index) const;

    // Returns the dimensions of the item grid
    Vec2I dimensions() const;

    // Returns the number of item slots in the grid (dimensions.x() * dimensions.y())
    std::size_t item_slots() const;

    // Returns the size of the underlying bag.
    std::size_t bag_size() const;

    // Number of grid slots backed by the bag starting at its configured offset.
    std::size_t effective_size() const;

    std::size_t bag_location_at(Vec2I const& position) const;
    [[nodiscard]] std::expected<Vec2I, StarException> position_of_slot(std::size_t slotNumber);

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    void set_callback(WidgetCallbackFunc callback);
    void set_right_click_callback(WidgetCallbackFunc callback);
    void set_middle_click_callback(WidgetCallbackFunc callback);
    [[nodiscard]] std::expected<void, StarException>
    set_item_bag(std::shared_ptr<ItemBag const> bag);
    [[nodiscard]] std::expected<void, StarException> set_progress(float progress);

    std::size_t selected_index() const;

    [[nodiscard]] std::expected<void, StarException> update_all_item_slots();

    // Item states, keeping track of new items
    [[nodiscard]] std::expected<void, StarException> update_item_state();
    void clear_changed_slots();
    bool slots_changed();
    void indicate_changed_slots();

    void set_highlight_empty(bool highlight);

    [[nodiscard]] std::expected<void, StarException> set_backing_image_affinity(bool full,
                                                                                bool empty);
    [[nodiscard]] std::expected<void, StarException> show_durability(bool show);

    RectI get_scissor_rect() const override;
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
    HashSet<ItemDescriptor> unique_item_state();
private:
    [[nodiscard]] std::expected<void, StarException> refresh_slots_(bool trackChanges);
    ItemGridWidget(GuiContext& context, Vec2I const& dimensions, Vec2I const& rowSpacing,
                   Vec2I const& columnSpacing, String const& backingImage, unsigned bagOffset);
    Vec2I scissorExtra_;
    Vec2I loc_of_item_slot_(unsigned slot) const;

    std::shared_ptr<ItemBag const> bag_;
    List<std::shared_ptr<ItemSlotWidget>> slots_;
    unsigned bagOffset_;
    Vec2I dimensions_;
    Vec2I rowSpacing_;
    Vec2I columnSpacing_;

    List<String> itemNames_;
    Set<std::size_t> changedSlots_;

    RectI itemDraggableArea_;

    String backingImage_;
    bool drawBackingImageWhenFull_;
    bool drawBackingImageWhenEmpty_;
    bool showDurability_;

    float progress_;

    bool highlightEmpty_;

    std::size_t selectedIndex_{};
    WidgetCallbackFunc callback_;
    WidgetCallbackFunc rightClickCallback_;
    WidgetCallbackFunc middleClickCallback_;
};

}  // namespace Star

export module star.item_grid_widget;

export namespace Star {
using ::Star::ItemGridWidget;
using ::Star::ItemBag;
}  // namespace Star
