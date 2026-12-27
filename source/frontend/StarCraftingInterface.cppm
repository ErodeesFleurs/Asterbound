module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.data_stream;
import star.bi_map;
import star.game_types;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;

import star.item_descriptor;
import star.item_recipe;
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
class PlayerBlueprints;
class ContentSnapshot;
class ItemDatabase;
class ListWidget;
class TextBoxWidget;
class ButtonWidget;
class LabelWidget;
class AudioInstance;

class CraftingPane : public Pane {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<CraftingPane, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<CraftingPane>();
    }

    CraftingPane(ConstructionKey, GuiContext& guiContext);
    [[nodiscard]] static std::expected<std::shared_ptr<CraftingPane>, StarException>
    create(GuiContext& guiContext, std::shared_ptr<WorldClient> worldClient,
           std::shared_ptr<Player> player, Json const& settings,
           EntityId sourceEntityId = NULL_ENTITY_ID);

    [[nodiscard]] std::expected<void, StarException> displayed() override;
    [[nodiscard]] std::expected<void, StarException> dismissed() override;
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    create_tooltip(Vec2I const& screenPosition) override;

    EntityId source_entity_id() const;
private:
    struct RecipeInventory {
        RecipeStock stock;
        StringMap<std::uint64_t> balances;
        bool admin;
    };

    struct RecipeListing {
        List<ItemRecipe> recipes;
        bool allCraftable;
    };

    using RecipeInventoryView = std::optional<std::reference_wrapper<RecipeInventory const>>;
    using SelectedRecipe = std::optional<std::reference_wrapper<ItemRecipe const>>;

    [[nodiscard]] std::expected<void, StarException>
    initialize_(std::shared_ptr<WorldClient> worldClient, std::shared_ptr<Player> player,
                Json const& settings, EntityId sourceEntityId);
    [[nodiscard]] std::expected<void, StarException> upgrade_table_();
    [[nodiscard]] std::expected<void, StarException>
    unlock_configured_recipes_(StringList const& itemNames);

    [[nodiscard]] std::expected<RecipeInventory, StarException> capture_recipe_inventory_() const;
    [[nodiscard]] std::expected<RecipeListing, StarException>
    determine_recipes_(ContentSnapshot const& content, ItemDatabase const& database,
                       RecipeInventory const& inventory, PlayerBlueprints const& blueprints);

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
    [[nodiscard]] std::expected<void, StarException>
    update_craft_buttons_(RecipeInventory const& inventory, bool selectedAvailable);
    [[nodiscard]] std::expected<void, StarException>
    refresh_recipes_(bool selectionChanged = false);
    void stop_crafting_();
    [[nodiscard]] std::expected<void, StarException> toggle_craft_();
    [[nodiscard]] std::expected<void, StarException> craft_(int count);
    [[nodiscard]] std::expected<void, StarException> count_changed_();
    [[nodiscard]] std::expected<void, StarException>
    count_text_changed_(RecipeInventoryView inventory = {});
    [[nodiscard]] std::expected<int, StarException>
    max_craft_(RecipeInventoryView inventory = {}) const;
    [[nodiscard]] std::expected<SelectedRecipe, StarException> selected_recipe_() const;
    [[nodiscard]] std::expected<void, StarException>
    setup_widget_(std::shared_ptr<Widget> const& widget, ItemRecipe const& recipe,
                  ItemDatabase const& database, PlayerBlueprints const& blueprints, bool available);
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    setup_tooltip_(ItemRecipe const& recipe);

    std::shared_ptr<WorldClient> worldClient_;
    std::shared_ptr<Player> player_;

    bool crafting_ = false;
    GameTimer craftTimer_;
    int batchSize_ = 1;
    std::shared_ptr<AudioInstance> craftingSound_;
    int count_ = 1;
    BiHashMap<ItemRecipe, std::shared_ptr<Widget>> recipeWidgets_;

    std::shared_ptr<ListWidget> guiList_;
    std::shared_ptr<TextBoxWidget> textBox_;
    std::shared_ptr<ButtonWidget> filterHaveMaterials_;
    std::size_t displayedRecipe_;

    StringSet filter_;
    StringList initialRecipeUnlocks_;
    StringList upgradeRecipeUnlocks_;

    int maxSpinCount_;

    int recipeRefreshCooldown_ = 0;
    bool refreshingRecipes_ = false;

    std::uint64_t itemPublication_ = 0;
    HashMap<ItemDescriptor, std::shared_ptr<Item>> itemCache_;

    EntityId sourceEntityId_;
    Json settings_;

    std::optional<ItemRecipe> upgradeRecipe_;
};

}  // namespace Star

export module star.crafting_interface;

export namespace Star {
using ::Star::WorldClient;
using ::Star::ListWidget;
using ::Star::TextBoxWidget;
using ::Star::ButtonWidget;
using ::Star::LabelWidget;
using ::Star::AudioInstance;
using ::Star::CraftingPane;
}  // namespace Star
