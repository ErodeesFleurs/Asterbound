module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.id_map;
import star.game_types;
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
import star.set;
import star.audio;
import star.map;
import star.strong_typedef;
import star.rpc_promise;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.container_entity;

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
import star.inventory_types;
import star.item_descriptor;
import star.container_interactor;
import star.game_timers;
import star.tech_database;

namespace Star {

class MainInterface;
class UniverseClient;
class Player;
class Item;
class ItemSlotWidget;
class ItemGridWidget;
class ImageWidget;
class Companion;
class Widget;

class InventoryPane : public Pane {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<InventoryPane, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<InventoryPane>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<InventoryPane>, StarException>
    create(GuiContext& guiContext, MainInterface& parent, std::shared_ptr<Player> player,
           std::shared_ptr<ContainerInteractor> containerInteractor);

    // Terminally sever the interface borrow when its owner is destroyed.
    void detachInterface() noexcept {
        m_parent.reset();
    }

    [[nodiscard]] std::expected<void, StarException> displayed() override;
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    createTooltip(Vec2I const& screenPosition) override;
    [[nodiscard]] std::expected<bool, StarException> sendEvent(InputEvent const& event) override;

    [[nodiscard]] std::expected<bool, StarException> giveContainerResult(ContainerResult result);

    // update only item grids, to see if they have had their slots changed
    // this is a little hacky and should probably be checked in the player inventory instead
    [[nodiscard]] std::expected<void, StarException> updateItems();
    bool containsNewItems() const;
    [[nodiscard]] std::expected<void, StarException> clearChangedSlots();
protected:
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    [[nodiscard]] std::expected<void, StarException> selectTab(String const& selected);
private:
    InventoryPane(GuiContext& guiContext, MainInterface& parent);
    [[nodiscard]] std::expected<void, StarException>
    initialize(std::shared_ptr<Player> player,
               std::shared_ptr<ContainerInteractor> containerInteractor);

    struct TechIconBinding {
        String widget_name;
        std::weak_ptr<ImageWidget> widget;
        std::optional<String> displayed_path;
    };

    std::shared_ptr<ImageWidget> tech_icon_widget(TechIconBinding& binding);
    std::optional<std::reference_wrapper<TechConfig const>>
    equipped_tech_config(TechDatabase const& catalog, TechType type) const;
    [[nodiscard]] std::expected<void, StarException> update_tech_icons();
    [[nodiscard]] std::expected<void, StarException> update_pet_panel();

    std::optional<std::reference_wrapper<MainInterface>> m_parent;
    std::shared_ptr<Player> m_player;
    std::shared_ptr<ContainerInteractor> m_containerInteractor;

    bool m_alwaysDisplayCosmetics;
    bool m_displayingCosmetics;
    bool m_expectingSwap;
    InventorySlot m_containerSource;

    GameTimer m_trash_burn;
    std::shared_ptr<ItemSlotWidget> m_trashSlot;

    Map<String, std::shared_ptr<ItemGridWidget>> m_itemGrids;
    Map<String, String> m_tabButtonData;

    Map<String, std::shared_ptr<Widget>> m_newItemMarkers;
    String m_selectedTab;

    StringList m_pickUpSounds;
    StringList m_putDownSounds;
    StringList m_someUpSounds;
    StringList m_someDownSounds;
    std::optional<ItemDescriptor> m_currentSwapSlotItem;

    List<std::shared_ptr<ImageWidget>> m_disabledTechOverlays;
    std::array<TechIconBinding, tech_type_names.size()> m_tech_icons;
    std::weak_ptr<TechDatabase const> m_tech_icon_catalog;

    std::weak_ptr<ImageWidget> m_pet_portrait_widget;
    std::weak_ptr<Companion const> m_pet_portrait_companion;
};

}  // namespace Star

export module star.inventory;

export namespace Star {
using ::Star::MainInterface;
using ::Star::UniverseClient;
using ::Star::Player;
using ::Star::Item;
using ::Star::ItemSlotWidget;
using ::Star::ItemGridWidget;
using ::Star::ImageWidget;
using ::Star::Widget;
using ::Star::InventoryPane;
}  // namespace Star
