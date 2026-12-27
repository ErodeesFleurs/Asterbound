module;
import std;
import star.string;
import star.list;
import star.map;
import star.format;
import star.json;

import star.bi_map;
import star.strong_typedef;
import star.inventory_types;
import star.multi_array;
import star.data_stream;
import star.item_descriptor;
import star.item_recipe;

import star.net_element;
import star.net_element_basic_fields;
import star.net_element_sync_group;

import star.net_compatibility;
namespace Star {

class Item;
class ItemBag;
class ArmorItem;
class HeadArmor;
class ChestArmor;
class LegsArmor;
class BackArmor;
class Player;
class Root;

struct InventoryExceptionTag {
    static constexpr std::string_view name() {
        return "InventoryException";
    }
};
using InventoryException = StarError<InventoryExceptionTag, StarException>;

// Describes a player's entire inventory, including the main bag, material bag,
// object bag, reagent bag, food bag, weapon and armor slots, swap slot, trash
// slot, essential items, and currencies.
//
// Items in the inventory can be shorcutted in the "Action Bar", and one
// location in the action bar is selected at a time and the primary and
// secondary held items are the items pointed to in that action bar location.
//
// The special slot called the "swap" slot is used specifically for inventory
// management and is attached to the cursor.  When the swap slot is active,
// then whatever is in the slot swap temporarily becomes the only held item.
//
// The essential items are items that are not manageable and not pointable to
// by an ItemSlot, but are part of the action bar shortcut system.  They are
// used for permanent tools that need to be always quickly available.
//
// Currency items that enter the inventory are immediately put in the common currencies
// pool, and are also not manageable items.
class PlayerInventory : public NetElementSyncGroup {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    // Whether the given item is allowed to go in the given slot type
    [[nodiscard]] std::expected<bool, StarException>
    item_allowed_in_bag(std::shared_ptr<Item> const& item, String const& bagType) const;
    static bool item_allowed_as_equipment(std::shared_ptr<Item> const& item,
                                          EquipmentSlot equipmentSlot);

    [[nodiscard]] static std::expected<std::shared_ptr<PlayerInventory>, StarException>
    create(Root& root);
    PlayerInventory(ConstructionKey, Root& root, Json inventoryConfig, Json currenciesConfig);

    // Items may be consumed through shared aliases. Queries observe exhausted
    // stacks as empty without releasing the inventory's ownership.
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    items_at(InventorySlot const& slot) const;

    // Attempts to combine the items with the given slot, and returns the items
    // left over (if any).
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    stack_with(InventorySlot const& slot, std::shared_ptr<Item> const& items);

    // Empty the slot and take what it contains, if any.
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    take_slot(InventorySlot const& slot);

    // Try to exchange items between any two slots, returns true on success.
    [[nodiscard]] std::expected<bool, StarException> exchange_items(InventorySlot const& first,
                                                                    InventorySlot const& second);

    // Forces the given item into the given slot, overriding what was already
    // there.  If the item is not allowed in the given location, does nothing and
    // returns false.
    [[nodiscard]] std::expected<bool, StarException> set_item(InventorySlot const& slot,
                                                              std::shared_ptr<Item> const& item);

    [[nodiscard]] std::expected<bool, StarException> consume_slot(InventorySlot const& slot,
                                                                  std::uint64_t count = 1);

    bool slot_valid(InventorySlot const& slot) const;

    // Adds items to any slot except the trash or swap slots, returns stack left
    // over.
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    add_items(std::shared_ptr<Item> items);

    // Adds items to the first matching item bag, avoiding the equipment, swap,
    // or trash slots
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    add_to_bags(std::shared_ptr<Item> items);

    // Returns number of items in the given set that can fit anywhere in any item
    // slot except the trash slot (the number of items that would be added by a
    // call to add_items).
    [[nodiscard]] std::expected<std::uint64_t, StarException>
    items_can_fit(std::shared_ptr<Item> const& items) const;

    bool has_item(ItemDescriptor const& descriptor, bool exactMatch = false) const;
    std::uint64_t has_count_of_item(ItemDescriptor const& descriptor,
                                    bool exactMatch = false) const;

    [[nodiscard]] bool consume_recipe_inputs(ItemRecipe const& recipe, std::uint64_t batches);
    // Consume items based on ItemDescriptor. Can take from any manageable item slot.
    [[nodiscard]] std::expected<bool, StarException> consume_recipe(ItemRecipe const& recipe,
                                                                    std::uint64_t batches);
    bool consume_items(ItemDescriptor const& descriptor, bool exactMatch = false);
    [[nodiscard]] std::expected<ItemDescriptor, StarException>
    take_items(ItemDescriptor const& descriptor, bool takePartial = false, bool exactMatch = false);
    // Return a summary of every item that can be consumed by ItemDescriptor.
    [[nodiscard]] std::expected<RecipeStock, StarException> available_items() const;

    std::shared_ptr<HeadArmor> head_armor() const;
    std::shared_ptr<ChestArmor> chest_armor() const;
    std::shared_ptr<LegsArmor> legs_armor() const;
    std::shared_ptr<BackArmor> back_armor() const;

    std::shared_ptr<HeadArmor> head_cosmetic() const;
    std::shared_ptr<ChestArmor> chest_cosmetic() const;
    std::shared_ptr<LegsArmor> legs_cosmetic() const;
    std::shared_ptr<BackArmor> back_cosmetic() const;

    std::shared_ptr<ArmorItem> equipment(EquipmentSlot slot, bool testMask = false) const;

    std::shared_ptr<ItemBag const> bag_contents(String const& bag) const;

    [[nodiscard]] std::expected<void, StarException> condense_bag_stacks(String const& bag);

    // Sorting a bag will not change the contents of an action bar location.  It
    // will instead potentially change the pointed to slot of an action bar
    // location to point to the new slot that contains the same item.
    [[nodiscard]] std::expected<void, StarException> sort_bag(String const& bag);

    // Either move the contents of the given slot into the swap slot, move the
    // contents of the swap slot into the given inventory slot, or swap the
    // contents of the swap slot and the inventory slot, or combine them,
    // whichever makes the most sense.
    [[nodiscard]] std::expected<void, StarException> shift_swap(InventorySlot const& slot);

    // Puts the swap slot back into the inventory, if there is room.  Returns
    // true if this was successful, and the swap slot is now empty.
    [[nodiscard]] std::expected<bool, StarException> clear_swap();

    std::shared_ptr<Item> swap_slot_item() const;
    [[nodiscard]] std::expected<void, StarException>
    set_swap_slot_item(std::shared_ptr<Item> const& items);

    // Non-manageable essential items that are always available as action bar
    // entries.
    std::shared_ptr<Item> essential_item(EssentialItem essentialItem) const;
    void set_essential_item(EssentialItem essentialItem, std::shared_ptr<Item> item);

    // Non-manageable currencies
    StringMap<std::uint64_t> available_currencies() const;
    std::uint64_t currency(String const& currencyType) const;
    [[nodiscard]] std::expected<void, StarException> add_currency(String const& currencyType,
                                                                  std::uint64_t amount);
    bool consume_currency(String const& currencyType, std::uint64_t amount);

    // A custom bar location primary and secondary cannot point to a slot that
    // has no item, and rather than set an empty slot to that location, the slot
    // will simply be cleared.  If a primary slot is set to a two handed item, it
    // will clear the secondary slot.  Any secondary slot that is set must be a
    // one handed item.
    [[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
    custom_bar_primary_slot(std::size_t index) const;
    [[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
    custom_bar_secondary_slot(std::size_t index) const;
    [[nodiscard]] std::expected<void, StarException>
    set_custom_bar_primary_slot(std::size_t index, std::optional<InventorySlot> slot);
    [[nodiscard]] std::expected<void, StarException>
    set_custom_bar_secondary_slot(std::size_t index, std::optional<InventorySlot> slot);

    // Link the cursor's real item and return it to inventory as one operation.
    // A two-handed cursor item always occupies the primary link.
    [[nodiscard]] std::expected<void, StarException> link_custom_bar_swap(std::size_t index,
                                                                          bool primary);
    // Clearing the displayed secondary half of a two-handed item clears primary.
    [[nodiscard]] std::expected<void, StarException> clear_custom_bar_link(std::size_t index,
                                                                           bool primary);

    // Add the given slot to a free place in the custom bar if one is available.
    [[nodiscard]] std::expected<void, StarException> add_to_custom_bar(InventorySlot slot);

    // The custom bar has 'CustomBarGroups' groups that can be switched between.
    // This will not change the selected action bar location, but may change the
    // item if the selected location points to the custom bar and the contents
    // change.
    std::uint8_t custom_bar_group() const;
    [[nodiscard]] std::expected<void, StarException> set_custom_bar_group(std::uint64_t group);
    std::size_t custom_bar_groups() const;
    std::size_t custom_bar_indexes() const;

    // The action bar is the combination of the custom bar and the essential
    // items, and any of these locations can be selected.
    SelectedActionBarLocation selected_action_bar_location() const;
    [[nodiscard]] std::expected<void, StarException>
    select_action_bar_location(SelectedActionBarLocation location);

    // Held items are either the items shortcutted to in the currently selected
    // ActionBar primary / secondary locations, or if the swap slot is non-empty
    // then the swap slot.
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException> primary_held_item() const;
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException> secondary_held_item() const;

    // If the primary / secondary held items are valid manageable slots, returns
    // them.
    [[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
    primary_held_slot() const;
    [[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
    secondary_held_slot() const;

    List<std::shared_ptr<Item>> pull_overflow();
    void set_equipment_visibility(EquipmentSlot slot, bool visible);
    bool equipment_visibility(EquipmentSlot slot) const;

    [[nodiscard]] std::expected<void, StarException> load(Json const& store);
    [[nodiscard]] std::expected<Json, StarException> store() const;

    // Mutable traversal normalizes before and after the callback, even on failure.
    [[nodiscard]] std::expected<void, StarException> for_each_item(
        std::function<std::expected<void, StarException>(InventorySlot const&,
                                                         std::shared_ptr<Item>&)> function);
    [[nodiscard]] std::expected<void, StarException>
    for_each_item(std::function<std::expected<void, StarException>(
                      InventorySlot const&, std::shared_ptr<Item> const&)> function) const;
    // Return every manageable item
    [[nodiscard]] std::expected<List<std::shared_ptr<Item>>, StarException> all_items() const;
    // Return summary of every manageable item name and the count of that item
    [[nodiscard]] std::expected<Map<String, std::uint64_t>, StarException> item_summary() const;

    // Clears away any empty items and sets them as null, and updates action bar
    // slots to maintain the rules for the action bar.  Should be called every
    // tick.
    [[nodiscard]] std::expected<void, StarException> cleanup();

    // Nullable while unbound; the player clears this borrow before destruction.
    void set_player(std::optional<std::reference_wrapper<Player>> player);

    // Empty network state with this inventory's original bag and action-bar schema.
    [[nodiscard]] std::expected<std::reference_wrapper<PlayerInventory const>, StarException>
    blank_inventory() const;

    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                    NetCompatibilityRules rules = {}) const override;
private:
    template <std::derived_from<NetElement>>
    friend class NetElementTop;
    explicit PlayerInventory(Root& root);
    PlayerInventory(Root& root, Json inventoryConfig, Json currenciesConfig)
        : PlayerInventory(ConstructionKey{}, root, std::move(inventoryConfig),
                          std::move(currenciesConfig)) {}
    [[nodiscard]] static std::expected<std::shared_ptr<PlayerInventory>, StarException>
    create_(Root& root, Json inventoryConfig, Json currenciesConfig);
    // NOLINTNEXTLINE(readability-identifier-naming): NetElementTop::create initialization hook.
    [[nodiscard]] std::expected<void, StarException> initialize();

    [[nodiscard]] std::expected<bool, StarException>
    check_inventory_filter_(std::shared_ptr<Item> const& items, String const& filterName) const;

    struct ItemDebitPlan;
    template <std::predicate<std::shared_ptr<Item> const&> Visit>
    void visit_debit_slots_(Visit&& visit) const;
    std::uint64_t count_debit_items_(ItemDescriptor const& descriptor, bool exactMatch,
                                     std::uint64_t limit) const;

    static void normalize_item_(std::shared_ptr<Item>& item);
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    retrieve_(InventorySlot const& slot) const;
    [[nodiscard]] std::expected<std::reference_wrapper<std::shared_ptr<Item>>, StarException>
    retrieve_for_mutation_(InventorySlot const& slot);

    bool action_bar_location_valid_(SelectedActionBarLocation const& location) const;
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<InventorySlot const>>,
                                StarException>
    secondary_held_link_() const;
    void swap_custom_bar_links_(InventorySlot const& a, InventorySlot const& b);
    [[nodiscard]] std::expected<void, StarException> auto_add_to_custom_bar_(InventorySlot slot);

    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    class NetItem : public NetElementData<ItemDescriptor> {
    public:
        std::optional<std::uint64_t> pending_update() const;
        void acknowledge_update(std::uint64_t revision);
        [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
    protected:
        void updated() override;
    private:
        std::uint64_t revision_ = 0;
    };

    // Borrowed for this inventory's lifetime; resource lookups remain reload-aware.
    Root& root_;
    // Preserve the construction schema for the per-inventory empty network state.
    Json inventoryConfig_;
    Json currenciesConfig_;
    mutable std::shared_ptr<PlayerInventory> blankInventory_;

    Map<EquipmentSlot, std::shared_ptr<Item>> equipment_;
    Map<String, std::shared_ptr<ItemBag>> bags_;
    std::shared_ptr<Item> swapSlot_;
    std::optional<InventorySlot> swapReturnSlot_;
    std::shared_ptr<Item> trashSlot_;
    Map<EssentialItem, std::shared_ptr<Item>> essential_;
    StringMap<std::uint64_t> currencies_;
    std::uint8_t customBarGroup_;
    MultiArray<CustomBarLink, 2> customBar_;
    SelectedActionBarLocation selectedActionBar_;

    Map<EquipmentSlot, NetItem> equipmentNetState_;
    Map<String, List<NetItem>> bagsNetState_;
    NetItem swapSlotNetState_;
    NetItem trashSlotNetState_;
    Map<EssentialItem, NetItem> essentialNetState_;
    NetElementData<StringMap<std::uint64_t>> currenciesNetState_;
    NetElementUInt customBarGroupNetState_;
    MultiArray<NetElementData<CustomBarLink>, 2> customBarNetState_;
    NetElementData<SelectedActionBarLocation> selectedActionBarNetState_;

    List<std::shared_ptr<Item>> inventoryLoadOverflow_;
    unsigned equipmentVisibilityMask_;

    std::optional<std::reference_wrapper<Player>> player_;
};

}  // namespace Star

export module star.player_inventory;

export namespace Star {
using ::Star::Item;
using ::Star::ItemBag;
using ::Star::ArmorItem;
using ::Star::HeadArmor;
using ::Star::ChestArmor;
using ::Star::LegsArmor;
using ::Star::BackArmor;
using ::Star::Player;
using ::Star::PlayerInventory;
using ::Star::InventoryExceptionTag;
using ::Star::InventoryException;
}  // namespace Star
