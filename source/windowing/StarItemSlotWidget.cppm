module;
import std;
import star.type_identity;
import star.json;

import star.vector;
import star.input_event;
import star.rect;
import star.string;
import star.asset_path;
import star.text;
import star.text_painter;
import star.gui_types;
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
                   std::shared_ptr<AssetPath const> backingImage, Animation&& newItemIndicator,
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
    [[nodiscard]] std::shared_ptr<Item> const& item_ref() const& noexcept {
        return item_;
    }
    std::shared_ptr<Item> const& item_ref() const&& = delete;
    void set_progress(float progress);
    void set_backing_image_affinity(bool full, bool empty);
    void set_count_position(TextPositioning textPositioning);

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
    friend class WidgetParser;

    // One backing image and one asset snapshot per grid bind, never across reloads.
    class Batch {
    public:
        Batch(GuiContext& context, String const& backingImage)
            : context_(context),
              backingImage_(backingImage) {}
        [[nodiscard]] std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
        create(std::shared_ptr<Item> const& item);
    private:
        [[nodiscard]] std::expected<void, StarException> load_defaults_(Json const& config);

        GuiContext& context_;
        String const& backingImage_;
        std::shared_ptr<AssetPath const> backingPath_;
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

    [[nodiscard]] std::expected<bool, StarException> skip_empty_(RectI const& region);
    [[nodiscard]] std::expected<void, StarException> update_durability_();
    [[nodiscard]] std::expected<void, StarException> draw_count_(Vec2F position);

    std::shared_ptr<AssetPath const> backingImage_;
    bool drawBackingImageWhenFull_{};
    bool drawBackingImageWhenEmpty_{true};
    bool showDurability_{};
    bool showCount_{true};
    bool showRarity_{true};
    bool showLinkIndicator_{};
    bool showSecondaryIcon_{};
    std::uint8_t cooldownFrame_{18};

    TextPositioning countPosition_;

    Vec2I durabilityOffset_;
    RectI itemDraggableArea_;

    TextStyle textStyle_;

    WidgetCallbackFunc callback_;
    WidgetCallbackFunc rightClickCallback_;
    WidgetCallbackFunc middleClickCallback_;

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
