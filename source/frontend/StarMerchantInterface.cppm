module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.memory;

import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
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
import star.pane;
import star.game_timers;

namespace Star {
class Player;
}

namespace Star {

class WorldClient;
class ItemBag;
class ItemDatabase;
class ItemGridWidget;
class ListWidget;
class TextBoxWidget;
class ButtonWidget;
class LabelWidget;
class TabSetWidget;

class MerchantPane : public Pane {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<MerchantPane, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<MerchantPane>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<MerchantPane>, StarException>
    create(GuiContext& guiContext, std::shared_ptr<WorldClient> worldClient,
           std::shared_ptr<Player> player, Json const& settings,
           EntityId sourceEntityId = NULL_ENTITY_ID);

    [[nodiscard]] std::expected<void, StarException> displayed() override;
    [[nodiscard]] std::expected<void, StarException> dismissed() override;
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    create_tooltip(Vec2I const& screenPosition) override;

    EntityId source_entity_id() const;

    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    add_items(std::shared_ptr<Item> const& items);
protected:
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
private:
    explicit MerchantPane(GuiContext& guiContext);
    [[nodiscard]] std::expected<void, StarException>
    initialize_(std::shared_ptr<WorldClient> worldClient, std::shared_ptr<Player> player,
                Json const& settings, EntityId sourceEntityId);
    [[nodiscard]] std::expected<void, StarException> swap_slot_();

    [[nodiscard]] std::expected<void, StarException> build_item_list_();
    [[nodiscard]] std::expected<void, StarException>
    setup_widget_(std::shared_ptr<Widget> const& widget, Json const& itemConfig,
                  ItemDatabase const& database);
    [[nodiscard]] std::expected<void, StarException> update_selection_();
    [[nodiscard]] std::expected<void, StarException> update_buy_total_();
    [[nodiscard]] std::expected<void, StarException> buy_();

    [[nodiscard]] std::expected<void, StarException> update_sell_total_();
    [[nodiscard]] std::expected<void, StarException> sell_();

    [[nodiscard]] std::expected<int, StarException> max_buy_count_();
    [[nodiscard]] std::expected<void, StarException> count_changed_();
    [[nodiscard]] std::expected<void, StarException> count_text_changed_();

    std::shared_ptr<WorldClient> worldClient_;
    std::shared_ptr<Player> player_;
    EntityId sourceEntityId_;
    Json settings_;

    GameTimer refreshTimer_;

    JsonArray itemList_;
    std::size_t selectedIndex_ = npos;
    std::shared_ptr<Item> selectedItem_;

    float buyFactor_;
    std::uint64_t buyTotal_ = 0;
    float sellFactor_;
    int sellTotal_;

    std::shared_ptr<TabSetWidget> tabSet_;
    std::shared_ptr<ListWidget> itemGuiList_;
    std::shared_ptr<TextBoxWidget> countTextBox_;
    std::shared_ptr<LabelWidget> buyTotalLabel_;
    std::shared_ptr<ButtonWidget> buyButton_;
    std::shared_ptr<LabelWidget> sellTotalLabel_;
    std::shared_ptr<ButtonWidget> sellButton_;

    std::shared_ptr<ItemGridWidget> itemGrid_;
    std::shared_ptr<ItemBag> itemBag_;

    int buyCount_ = 0;
    int maxBuyCount_ = 0;
};

}  // namespace Star

export module star.merchant_interface;

export namespace Star {
using ::Star::WorldClient;
using ::Star::ItemBag;
using ::Star::ItemGridWidget;
using ::Star::ListWidget;
using ::Star::TextBoxWidget;
using ::Star::ButtonWidget;
using ::Star::LabelWidget;
using ::Star::TabSetWidget;
using ::Star::MerchantPane;
}  // namespace Star
