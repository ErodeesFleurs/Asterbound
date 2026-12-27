module;
import std;
import star.map;
import star.format;
import star.json;
import star.thread;
import star.ordered_map;
import star.lru_cache;
import star.time;
import star.random;
import star.ttl_cache;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.set;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.casting;

import star.item_descriptor;
import star.item_recipe;
import star.drawable;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.resource_graph;

namespace Star {

class Root;
class Player;
class AugmentItem;
class Assets;
struct AssetOrigin;
struct ObjectConfig;
class CodexDatabase;
class Logger;

class Rebuilder;
class LuaRoot;

enum class ItemType {
    Generic,
    LiquidItem,
    MaterialItem,
    ObjectItem,
    CurrencyItem,
    MiningTool,
    Flashlight,
    WireTool,
    BeamMiningTool,
    HarvestingTool,
    TillingTool,
    PaintingBeamTool,
    HeadArmor,
    ChestArmor,
    LegsArmor,
    BackArmor,
    Consumable,
    Blueprint,
    Codex,
    InspectionTool,
    InstrumentItem,
    GrapplingHook,
    ThrownItem,
    UnlockItem,
    ActiveItem,
    AugmentItem
};
inline constexpr auto ITEM_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<ItemType, std::string_view>>({
        {ItemType::Generic, "generic"},
        {ItemType::LiquidItem, "liquid"},
        {ItemType::MaterialItem, "material"},
        {ItemType::ObjectItem, "object"},
        {ItemType::CurrencyItem, "currency"},
        {ItemType::MiningTool, "miningtool"},
        {ItemType::Flashlight, "flashlight"},
        {ItemType::WireTool, "wiretool"},
        {ItemType::BeamMiningTool, "beamminingtool"},
        {ItemType::HarvestingTool, "harvestingtool"},
        {ItemType::TillingTool, "tillingtool"},
        {ItemType::PaintingBeamTool, "paintingbeamtool"},
        {ItemType::HeadArmor, "headarmor"},
        {ItemType::ChestArmor, "chestarmor"},
        {ItemType::LegsArmor, "legsarmor"},
        {ItemType::BackArmor, "backarmor"},
        {ItemType::Consumable, "consumable"},
        {ItemType::Blueprint, "blueprint"},
        {ItemType::Codex, "codex"},
        {ItemType::InspectionTool, "inspectiontool"},
        {ItemType::InstrumentItem, "instrument"},
        {ItemType::ThrownItem, "thrownitem"},
        {ItemType::UnlockItem, "unlockitem"},
        {ItemType::ActiveItem, "activeitem"},
        {ItemType::AugmentItem, "augmentitem"},
    }));

template <typename T>
concept loadable_item = std::derived_from<T, Item> && std::same_as<T, std::remove_cv_t<T>> &&
                        requires(std::shared_ptr<Item> value) {
                            { as<T>(std::move(value)) } -> std::same_as<std::shared_ptr<T>>;
                        };

class ItemDatabase {
    class ConstructionKey {
        friend class ItemDatabase;
        ConstructionKey() = default;
    public:
        ConstructionKey(ConstructionKey const&) = default;
    };
public:
    ItemDatabase(ConstructionKey, std::shared_ptr<Assets const> assets, Root& root);

    // During item loading, the ItemDatabase takes the ItemDescriptor and
    // produces a set of things from it:
    struct ItemConfig {
        // The relative path in assets to the base config
        String directory;

        // The immutable catalog config, or a fresh replacement returned by the builder.
        Json config;

        // The parameters from the ItemDescriptor, also possibly modified during
        // loading. The resulting parameters will be stored as part of the item's
        // new ItemDescriptor.
        Json parameters;
    };

    static std::uint64_t get_count_of_item(RecipeStock const& bag, ItemDescriptor const& item,
                                           bool exactMatch = false);
    static RecipeStock normalize_bag(std::span<std::shared_ptr<Item> const> bag);
    [[nodiscard]] std::expected<bool, StarException>
    craft_recipe(Player& player, ItemRecipe const& recipe, std::uint64_t batches) const;
    static bool can_make_recipe(ItemRecipe const& recipe, RecipeStock const& availableIngredients,
                                StringMap<std::uint64_t> const& availableCurrencies);
    static HashSet<ItemRecipe>
    recipes_from_subset(RecipeStock const& normalizedBag,
                        StringMap<std::uint64_t> const& availableCurrencies,
                        HashSet<ItemRecipe> const& subset, StringSet const& allowedTypes);
    [[nodiscard]]
    static std::expected<String, StarException>
    gui_filter_string(std::shared_ptr<Item> const& item);

    [[nodiscard]]
    static std::expected<std::shared_ptr<ItemDatabase>, StarException>
    create(ResourceInputs<ItemDatabase> const& inputs, Root& root);

    void cleanup();

    // Reuse an exact match, adjusting its count if necessary. A non-castable
    // replacement clears the slot. On construction failure the old slot survives.
    template <loadable_item ItemT>
    [[nodiscard]]
    std::expected<bool, StarException> load_item(ItemDescriptor const& descriptor,
                                                 std::shared_ptr<ItemT>& slot) const;

    template <loadable_item ItemT>
    [[nodiscard]]
    std::expected<bool, StarException> disk_load(Json const& store,
                                                 std::shared_ptr<ItemT>& slot) const;

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> disk_load(Json const& store) const;
    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> from_json(Json const& spec) const;

    [[nodiscard]]
    std::expected<Json, StarException> disk_store(std::shared_ptr<Item const> const& item) const;

    Json to_json(std::shared_ptr<Item const> const& item) const;

    bool has_item(String const& itemName) const;
    [[nodiscard]]
    std::expected<ItemType, StarException> item_type(String const& itemName) const;
    // Friendly name here can be different than the final friendly name, as it
    // can be modified by custom config or builder scripts.
    [[nodiscard]]
    std::expected<String, StarException> item_friendly_name(String const& itemName) const;
    [[nodiscard]]
    std::expected<StringSet, StarException> item_tags(String const& itemName) const;

    // Generate an item config for the given item name, parameters, level and seed.
    // Level and seed are used by generation in some item types, and may be stored as part
    // of the unique item data or may be ignored.
    [[nodiscard]]
    std::expected<ItemConfig, StarException>
    item_config(String const& itemName, Json parameters, std::optional<float> level = {},
                std::optional<std::uint64_t> seed = {}) const;

    // Returns the path to the item's json file in the assets.
    [[nodiscard]]
    std::expected<std::optional<String>, StarException> item_file(String const& itemName) const;

    // Generates the config for the given item descriptor and then loads the item
    // from the appropriate factory.  If there is a problem instantiating the
    // item, will return a default item instead.  If item is passed a null
    // ItemDescriptor, it will return a null pointer.
    // The returned item pointer will be shared. Either call ->clone() or use item() instead for a copy.
    // Unseeded requests whose results contain a seed are not cached.
    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException>
    item_shared(ItemDescriptor descriptor, std::optional<float> level = {},
                std::optional<std::uint64_t> seed = {}) const;
    // Like item_shared, but constructs a fresh item instead of using the cache.
    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException>
    item(ItemDescriptor descriptor, std::optional<float> level = {},
         std::optional<std::uint64_t> seed = {}, bool ignoreInvalid = false) const;

    HashSet<ItemRecipe> recipes_for_output_item(String const& itemName) const;

    HashSet<ItemRecipe>
    recipes_from_bag_contents(RecipeStock const& bag,
                              StringMap<std::uint64_t> const& availableCurrencies,
                              StringSet const& allowedTypes) const;

    // Station upgrades pay only the inputs; they do not produce an item.
    static std::uint64_t max_affordable_batches(RecipeStock const& stock,
                                                StringMap<std::uint64_t> const& currencies,
                                                ItemRecipe const& recipe);
    static std::uint64_t max_craftable_in_bag(RecipeStock const& bag,
                                              StringMap<std::uint64_t> const& availableCurrencies,
                                              ItemRecipe const& recipe);

    ItemRecipe
    get_precise_recipe_for_materials(String const& group,
                                     std::span<std::shared_ptr<Item> const> bag,
                                     StringMap<std::uint64_t> const& availableCurrencies) const;

    [[nodiscard]]
    std::expected<ItemRecipe, StarException> parse_recipe(Json const& config) const;

    HashSet<ItemRecipe> const& all_recipes() const;
    HashSet<ItemRecipe> all_recipes(StringSet const& types) const;

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException>
    apply_augment(std::shared_ptr<Item> const& item, AugmentItem& augment) const;
    [[nodiscard]]
    std::expected<bool, StarException> age_item(std::shared_ptr<Item>& item, double aging) const;

    List<String> all_items() const;
private:
    struct ItemData {
        ItemType type;
        String friendlyName;
        StringSet itemTags;
        StringList agingScripts;
        Json config;
        String directory;
        String sourcePath;
        std::shared_ptr<AssetOrigin const> origin;
        bool assetConfig = false;
    };

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException>
    create_item_(ItemType type, ItemConfig const& config) const;
    [[nodiscard]]
    std::expected<ItemDescriptor, StarException> load_descriptor_(Json const& store) const;
    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException>
    try_create_item_(ItemDescriptor const& descriptor, std::optional<float> level = {},
                     std::optional<std::uint64_t> seed = {}, bool ignoreInvalid = false) const;

    [[nodiscard]]
    std::expected<std::shared_ptr<ItemData const>, StarException>
    item_data_(String const& name) const;
    [[nodiscard]]
    std::expected<ItemConfig, StarException>
    build_item_config_(ItemData const& data, Json parameters, std::optional<float> level,
                       std::optional<std::uint64_t> seed) const;

    using RecipeDefaultDuration = std::optional<std::expected<float, StarException>>;
    [[nodiscard]]
    std::expected<ItemRecipe, StarException>
    parse_recipe_(Json const& config, RecipeDefaultDuration& defaultDuration) const;

    using ItemPaths = std::ranges::subrange<CaseInsensitiveStringSet::const_iterator>;

    [[nodiscard]]
    std::expected<void, StarException> add_item_set_(Assets const& assets, ItemType type,
                                                     ItemPaths const& files);
    [[nodiscard]]
    std::expected<void, StarException> add_object_drop_item_(Assets const& assets, Logger& logger,
                                                             ObjectConfig const& object);

    [[nodiscard]]
    std::expected<void, StarException> scan_items_(Assets const& assets);
    [[nodiscard]]
    std::expected<void, StarException> add_object_items_(ResourceInputs<ItemDatabase> const& inputs,
                                                         Logger& logger);
    [[nodiscard]]
    std::expected<void, StarException> scan_recipes_(Assets const& assets, Logger& logger);
    [[nodiscard]]
    std::expected<void, StarException> add_blueprints_(Assets const& assets, Logger& logger);
    [[nodiscard]]
    std::expected<void, StarException> add_codexes_(Assets const& assets,
                                                    CodexDatabase const& database, Logger& logger);
    std::shared_ptr<Assets const> assets_;
    Root& root_;

    // Retain an immutable entry across reentrant Lua without borrowing flat-map storage.
    StringMap<std::shared_ptr<ItemData const>> items_;
    HashSet<ItemRecipe> recipes_;

    mutable std::recursive_mutex luaMutex_;
    std::shared_ptr<LuaRoot> luaRoot_;
    std::shared_ptr<Rebuilder> rebuilder_;

    using ItemCacheEntry =
        std::tuple<ItemDescriptor, std::optional<float>, std::optional<std::uint64_t>>;

    mutable std::mutex cacheMutex_;
    mutable HashTtlCache<ItemCacheEntry, std::shared_ptr<Item>> itemCache_;
};

template <loadable_item ItemT>
[[nodiscard]]
std::expected<bool, StarException> ItemDatabase::load_item(ItemDescriptor const& descriptor,
                                                           std::shared_ptr<ItemT>& slot) const {
    if (descriptor.is_null())
        return static_cast<bool>(std::exchange(slot, {}));
    if (slot && slot->matches(descriptor, true)) {
        auto previous = slot->count();
        if (previous == descriptor.count())
            return false;
        slot->set_count(descriptor.count());
        return previous != slot->count();
    }
    auto loaded = item(descriptor);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto replacement = as<ItemT>(std::move(*loaded));
    bool changed = slot != replacement;
    slot = std::move(replacement);
    return changed;
}

template <loadable_item ItemT>
[[nodiscard]]
std::expected<bool, StarException> ItemDatabase::disk_load(Json const& store,
                                                           std::shared_ptr<ItemT>& slot) const {
    if (store.is_null())
        return static_cast<bool>(std::exchange(slot, {}));
    auto descriptor = load_descriptor_(store);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    return load_item(*descriptor, slot);
}

}  // namespace Star

export module star.item_database;

export namespace Star {
using ::Star::ItemType;
using ::Star::ITEM_TYPE_NAMES;
using ::Star::AugmentItem;
using ::Star::ItemDatabase;
using ::Star::Rebuilder;
}  // namespace Star
