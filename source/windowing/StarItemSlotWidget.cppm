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
import star.widget_parsing;
import star.progress_widget;
import star.animation;

import star.format;
namespace Star {

class Item;

class ItemSlotWidget : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ItemSlotWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ItemSlotWidget>();
    }

    ItemSlotWidget(ConstructionKey, GuiContext& context, std::shared_ptr<Item> const& item,
                   String const& backingImage, Animation&& newItemIndicator,
                   Animation&& highlightAnimation);
    [[nodiscard]] static std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
    create(GuiContext& context, std::shared_ptr<Item> const& item, String const& backingImage);

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    void set_callback(WidgetCallbackFunc callback);
    void set_right_click_callback(WidgetCallbackFunc callback);
    void set_middle_click_callback(WidgetCallbackFunc callback);
    void set_item(std::shared_ptr<Item> const& item);
    std::shared_ptr<Item> item() const;
    void set_progress(float progress);
    void set_backing_image_affinity(bool full, bool empty);
    void set_count_position(TextPositioning textPositioning);
    void set_count_font_mode(FontMode fontMode);

    void show_durability(bool show);
    void show_count(bool show);
    void show_rarity(bool showRarity);
    void show_link_indicator(bool showLinkIndicator);
    void show_secondary_icon(bool show);

    void indicate_new();
    bool indicating_new() const noexcept;

    void set_highlight_enabled(bool highlight);
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    friend class ItemGridWidget;

    // One backing image and one asset snapshot per grid bind, never across reloads.
    class Batch {
    public:
        Batch(GuiContext& context, String const& backingImage)
            : context_(context), backingImage_(backingImage) {}
        [[nodiscard]] std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
        create(std::shared_ptr<Item> const& item);
    private:
        [[nodiscard]] std::expected<void, StarException> load_defaults_(Json const& config);

        GuiContext& context_;
        String const& backingImage_;
        Json newItemAnimation_;
        Json highlightAnimation_;
        TextPositioning countPosition_;
        TextStyle textStyle_;
        RectI itemDraggableArea_;
        Vec2I durabilityOffset_;
        Vec2I size_;
        Json children_;
        std::optional<WidgetParser> parser_;
    };

    std::shared_ptr<Item> item_;

    String backingImage_;
    bool drawBackingImageWhenFull_;
    bool drawBackingImageWhenEmpty_;
    bool showDurability_;
    bool showCount_;
    bool showRarity_;
    bool showLinkIndicator_;
    bool showSecondaryIcon_;

    TextPositioning countPosition_;
    FontMode countFontMode_;

    Vec2I durabilityOffset_;
    RectI itemDraggableArea_;

    TextStyle textStyle_;

    WidgetCallbackFunc callback_;
    WidgetCallbackFunc rightClickCallback_;
    WidgetCallbackFunc middleClickCallback_;
    float progress_;

    std::shared_ptr<ProgressWidget> durabilityBar_;

    bool newItemIndicatorActive_ = false;
    Animation newItemIndicator_;

    bool highlightEnabled_ = false;
    Animation highlightAnimation_;
};

}  // namespace Star

export module star.item_slot_widget;

export namespace Star {
using ::Star::ItemSlotWidget;
using ::Star::Item;
}  // namespace Star
