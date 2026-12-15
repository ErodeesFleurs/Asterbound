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
    void detach_interface() noexcept {
        parent_.reset();
    }

    [[nodiscard]] std::expected<void, StarException> displayed() override;
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    create_tooltip(Vec2I const& screenPosition) override;
    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;

    [[nodiscard]] std::expected<bool, StarException> give_container_result(ContainerResult result);

    // update only item grids, to see if they have had their slots changed
    // this is a little hacky and should probably be checked in the player inventory instead
    [[nodiscard]] std::expected<void, StarException> update_items();
    bool contains_new_items() const;
    [[nodiscard]] std::expected<void, StarException> clear_changed_slots();
protected:
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    [[nodiscard]] std::expected<void, StarException> select_tab(String const& selected);
private:
    InventoryPane(GuiContext& guiContext, MainInterface& parent);
    [[nodiscard]] std::expected<void, StarException>
    initialize_(std::shared_ptr<Player> player,
                std::shared_ptr<ContainerInteractor> containerInteractor);

    [[nodiscard]] std::expected<void, StarException> apply_tab_(String const& selected);

    struct TechIconBinding {
        String widgetName;
        std::weak_ptr<ImageWidget> widget;
        std::optional<String> displayedPath;
    };

    std::shared_ptr<ImageWidget> tech_icon_widget_(TechIconBinding& binding);
    std::optional<std::reference_wrapper<TechConfig const>>
    equipped_tech_config_(TechDatabase const& catalog, TechType type) const;
    [[nodiscard]] std::expected<void, StarException> update_tech_icons_();

    struct StatText {
        enum class Style { Decimal, Percentage, Protection };

        Style style{Style::Decimal};
        std::uint32_t bits{};
        String text{};

        String const& format(float value);
    };

    struct CurrencyText {
        std::uint64_t amount{};
        String text;

        String const& format(std::uint64_t value);
    };

    [[nodiscard]] std::expected<void, StarException> update_stats_();
    [[nodiscard]] std::expected<void, StarException> update_pet_panel_();

    std::optional<std::reference_wrapper<MainInterface>> parent_;
    std::shared_ptr<Player> player_;
    std::shared_ptr<ContainerInteractor> containerInteractor_;

    bool alwaysDisplayCosmetics_;
    bool displayingCosmetics_;
    bool expectingSwap_;
    InventorySlot containerSource_;

    GameTimer trashBurn_;
    std::shared_ptr<ItemSlotWidget> trashSlot_;

    Map<String, std::shared_ptr<ItemGridWidget>> itemGrids_;
    Map<String, String> tabButtonData_;

    Map<String, std::shared_ptr<Widget>> newItemMarkers_;
    String selectedTab_;
    bool syncingTabButton_{false};

    StringList pickUpSounds_;
    StringList putDownSounds_;
    StringList someUpSounds_;
    StringList someDownSounds_;
    std::optional<ItemDescriptor> currentSwapSlotItem_;

    List<std::shared_ptr<ImageWidget>> disabledTechOverlays_;
    std::array<TechIconBinding, TECH_TYPE_NAMES.size()> techIcons_;
    std::weak_ptr<TechDatabase const> techIconCatalog_;

    StatText healthText_;
    StatText energyText_;
    StatText weaponText_{StatText::Style::Percentage};
    StatText defenseText_{StatText::Style::Protection};
    CurrencyText moneyText_;
    CurrencyText essenceText_;

    StatText petAttackText_;
    StatText petDefenseText_;
    std::weak_ptr<ImageWidget> petPortraitWidget_;
    std::weak_ptr<Companion const> petPortraitCompanion_;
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
