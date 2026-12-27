module;
import std;
import star.string;
import star.list;
import star.format;
import star.json;

import star.parametric_function;
import star.random;
import star.weighted_pool;
import star.data_stream;
import star.bi_map;
import star.item_descriptor;
import star.vector;
import star.rect;
import star.game_types;

namespace Star {
class Assets;
class ContentRuntime;

class World;
class Item;
class ItemBag;
class ItemDatabase;
class ContainerObject;

struct TreasureExceptionTag {
    static constexpr std::string_view name() {
        return "TreasureException";
    }
};
using TreasureException = StarError<TreasureExceptionTag, StarException>;

class TreasureDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    TreasureDatabase(ConstructionKey, ContentRuntime& content, RandomService& random)
        : content_(content),
          random_(random) {}
    [[nodiscard]] static std::expected<std::shared_ptr<TreasureDatabase>, StarException>
    create(Assets const& assets, ContentRuntime& content, RandomService& random);

    StringList treasure_pools() const;
    bool is_treasure_pool(String const& treasurePool) const;

    StringList treasure_chest_sets() const;
    bool is_treasure_chest_set(String const& treasurePool) const;

    [[nodiscard]]
    std::expected<List<std::shared_ptr<Item>>, StarException>
    create_treasure(String const& treasurePool, float level) const;
    [[nodiscard]]
    std::expected<List<std::shared_ptr<Item>>, StarException>
    create_treasure(String const& treasurePool, float level, std::uint64_t seed) const;
    [[nodiscard]]
    std::expected<List<std::shared_ptr<Item>>, StarException>
    create_treasure(String const& treasurePool, float level, std::uint64_t seed,
                    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const;

    // Adds created treasure to the given ItemBags, does not clear the ItemBag
    // first.  Returns overflow items.
    [[nodiscard]]
    std::expected<List<std::shared_ptr<Item>>, StarException>
    fill_with_treasure(std::shared_ptr<ItemBag> const& itemBag, String const& treasurePool,
                       float level) const;
    [[nodiscard]]
    std::expected<List<std::shared_ptr<Item>>, StarException>
    fill_with_treasure(std::shared_ptr<ItemBag> const& itemBag, String const& treasurePool,
                       float level, std::uint64_t seed) const;

    // If the given container does not fit at this position, or if the treasure
    // box set does not have an entry with a minimum level less than the given
    // world threat level, this method will return null.
    [[nodiscard]]
    std::expected<std::shared_ptr<ContainerObject>, StarException>
    create_treasure_chest(World& world, String const& treasureChestSet, Vec2I const& position,
                          Direction direction) const;
    [[nodiscard]]
    std::expected<std::shared_ptr<ContainerObject>, StarException>
    create_treasure_chest(World& world, String const& treasureChestSet, Vec2I const& position,
                          Direction direction, std::uint64_t seed,
                          std::function<std::expected<bool, StarException>(RectI const&)> const&
                              prepareTerrain = {}) const;
private:
    [[nodiscard]]
    std::expected<void, StarException>
    create_treasure_(String const& treasurePool, float level, std::uint64_t seed,
                     StringSet& activePools, List<std::shared_ptr<Item>>& treasureItems,
                     std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const;

    using TreasureEntry = std::variant<String, ItemDescriptor>;

    struct ItemPool {
        ItemPool();

        // If non-empty, the treasure set is pre-filled with this before selecting
        // from the pool.
        List<TreasureEntry> fill;

        // Weighted pool of items to select from.
        WeightedPool<TreasureEntry> pool;

        // Weighted pool for the number of pool rounds.
        WeightedPool<int> poolRounds;

        // Any item levels that are applied will have a random value
        // from this range added to their level.
        Vec2F levelVariance;

        // Direct rolls deduplicate configured descriptors before building. Fill and
        // child results deduplicate built descriptors here, independently of child policy.
        bool allowDuplication;
    };
    using TreasurePool = ParametricTable<float, ItemPool>;

    struct TreasureChest {
        TreasureChest();

        StringList containers;
        String treasurePool;
        float minimumLevel;
    };
    using TreasureChestSet = List<TreasureChest>;

    ContentRuntime& content_;
    RandomService& random_;
    StringMap<TreasurePool> treasurePools_;
    StringMap<TreasureChestSet> treasureChestSets_;
};

}  // namespace Star

export module star.treasure;

export namespace Star {
using ::Star::TreasureExceptionTag;
using ::Star::TreasureException;
using ::Star::World;
using ::Star::Item;
using ::Star::ItemBag;
using ::Star::ContainerObject;
using ::Star::TreasureDatabase;
}  // namespace Star
