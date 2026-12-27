import std;
import star.algorithm;
import star.asset_path;
import star.assets;
import star.casting;
import star.container_object;
import star.content_runtime;
import star.format;
import star.game_types;
import star.item;
import star.item_bag;
import star.item_database;
import star.item_descriptor;
import star.json;
import star.json_codec;
import star.json_extra;
import star.list;
import star.map;
import star.object;
import star.object_database;
import star.rect;
import star.parametric_function;
import star.random;
import star.set;
import star.small_vector;
import star.static_random;
import star.string;
import star.treasure;
import star.vector;
import star.weighted_pool;
import star.world;

namespace Star {
namespace {

// Keep the legacy intermediate float rounding even in fast-math builds.
#pragma float_control(precise, on, push)
std::optional<int> scalar_pool_rounds(double input) {
    auto whole = std::trunc(input);
    constexpr double MIN = std::numeric_limits<int>::min();
    constexpr double MAX = std::numeric_limits<int>::max();
    if (!(whole >= MIN && whole <= MAX))
        return {};
    double rounded = static_cast<float>(input);
    // INT_MAX can round up to the first unrepresentable int.
    return static_cast<int>(rounded > MAX ? whole : rounded);
}
#pragma float_control(pop)

}  // namespace

std::expected<std::shared_ptr<TreasureDatabase>, StarException>
TreasureDatabase::create(Assets const& assets, ContentRuntime& content, RandomService& random) {
    auto database = std::make_shared<TreasureDatabase>(ConstructionKey{}, content, random);
    auto treasurePools = assets.scan_extension("treasurepools");
    if (!treasurePools)
        return std::unexpected(std::move(treasurePools.error()));
    auto treasureChests = assets.scan_extension("treasurechests");
    if (!treasureChests)
        return std::unexpected(std::move(treasureChests.error()));
    if (auto queued = assets.queue_jsons(treasurePools->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    if (auto queued = assets.queue_jsons(treasureChests->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    auto parseEntry = [](Json const& entry, String const& poolName,
                         String const& file) -> std::expected<TreasureEntry, StarException> {
        auto hasPool = entry.contains("pool");
        if (!hasPool)
            return std::unexpected(std::move(hasPool.error()));
        if (*hasPool) {
            auto pool = entry.get<String>("pool");
            if (!pool)
                return std::unexpected(std::move(pool.error()));
            return TreasureEntry(std::move(*pool));
        }
        auto hasItem = entry.contains("item");
        if (!hasItem)
            return std::unexpected(std::move(hasItem.error()));
        if (*hasItem) {
            auto spec = entry.get("item");
            if (!spec)
                return std::unexpected(std::move(spec.error()));
            auto descriptor = ItemDescriptor::create(*spec);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            if (descriptor->is_null())
                return std::unexpected(
                    TreasureException::
                        format("Null item descriptor in treasure pool '{}' from file '{}'",
                               poolName, file));
            return TreasureEntry(std::move(*descriptor));
        }
        auto text = entry.repr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        return std::unexpected(
            TreasureException::
                format("TreasurePool entry '{}' did not specify a valid 'item' or 'pool'", *text));
    };
    for (auto const& assetFile : treasurePools->get()) {
        auto const& file = assetFile.string();
        auto definitions =
            assets.json(file).and_then([](Json const& value) { return value.iterate_object(); });
        if (!definitions)
            return std::unexpected(std::move(definitions.error()));
        for (auto const& pair : *definitions) {
            if (database->treasurePools_.contains(pair.first))
                return std::unexpected(
                    TreasureException::format("Duplicate TreasurePool config '{}' from file '{}'",
                                              pair.first, file));
            auto& treasurePool = database->treasurePools_[pair.first];
            auto entries = pair.second.iterate_array();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                auto size = entry.size();
                if (!size)
                    return std::unexpected(std::move(size.error()));
                if (*size != 2)
                    return std::unexpected(
                        TreasureException("Wrong size for TreasurePool entry, list must be 2"));
                auto startLevel = entry.get<float>(0);
                if (!startLevel)
                    return std::unexpected(std::move(startLevel.error()));
                auto config = entry.get(1);
                if (!config)
                    return std::unexpected(std::move(config.error()));
                ItemPool itemPool;
                auto fill = config->get<JsonArray>("fill", {});
                if (!fill)
                    return std::unexpected(std::move(fill.error()));
                for (auto const& fillEntry : *fill) {
                    auto parsed = parseEntry(fillEntry, pair.first, file);
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    itemPool.fill.push_back(std::move(*parsed));
                }
                auto pool = config->get<JsonArray>("pool", {});
                if (!pool)
                    return std::unexpected(std::move(pool.error()));
                for (auto const& poolEntry : *pool) {
                    auto hasWeight = poolEntry.contains("weight");
                    if (!hasWeight)
                        return std::unexpected(std::move(hasWeight.error()));
                    if (!*hasWeight) {
                        auto text = poolEntry.repr();
                        if (!text)
                            return std::unexpected(std::move(text.error()));
                        return std::unexpected(
                            TreasureException::
                                format("TreasurePool entry '{}' did not specify a weight", *text));
                    }
                    auto weight = poolEntry.get<float>("weight");
                    if (!weight)
                        return std::unexpected(std::move(weight.error()));
                    auto parsed = parseEntry(poolEntry, pair.first, file);
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    if (auto inserted = itemPool.pool.insert(*weight, std::move(*parsed));
                        !inserted)
                        return std::unexpected(std::move(inserted.error()));
                }
                auto poolRounds = config->get("poolRounds", 1);
                if (!poolRounds)
                    return std::unexpected(std::move(poolRounds.error()));
                if (poolRounds->can_convert(Json::Type::Float)) {
                    auto rounds = poolRounds->as<double>();
                    if (!rounds)
                        return std::unexpected(std::move(rounds.error()));
                    auto count = scalar_pool_rounds(*rounds);
                    if (!count)
                        return std::unexpected(
                            TreasureException::
                                format("poolRounds outside int range in '{}' from file '{}'",
                                       pair.first, file));
                    if (auto inserted = itemPool.poolRounds.insert(1.0, *count); !inserted)
                        return std::unexpected(std::move(inserted.error()));
                } else {
                    auto rounds = poolRounds->iterate_array();
                    if (!rounds)
                        return std::unexpected(std::move(rounds.error()));
                    for (auto const& round : *rounds) {
                        auto weight = round.get<double>(0);
                        if (!weight)
                            return std::unexpected(std::move(weight.error()));
                        auto count = round.get<std::int64_t>(1);
                        if (!count)
                            return std::unexpected(std::move(count.error()));
                        if (!std::in_range<int>(*count))
                            return std::unexpected(
                                TreasureException::
                                    format("poolRounds outside int range in '{}' from file '{}'",
                                           pair.first, file));
                        if (auto inserted =
                                itemPool.poolRounds.insert(*weight, static_cast<int>(*count));
                            !inserted)
                            return std::unexpected(std::move(inserted.error()));
                    }
                }
                auto variance =
                    config->get("levelVariance", JsonArray{0, 0}).and_then([](Json const& value) {
                        return value.as<Vec2F>();
                    });
                if (!variance)
                    return std::unexpected(std::move(variance.error()));
                itemPool.levelVariance = *variance;
                auto allowDuplication = config->get<bool>("allowDuplication", true);
                if (!allowDuplication)
                    return std::unexpected(std::move(allowDuplication.error()));
                itemPool.allowDuplication = *allowDuplication;
                treasurePool.insert(*startLevel, std::move(itemPool));
            }
        }
    }
    for (auto const& assetFile : treasureChests->get()) {
        auto const& file = assetFile.string();
        auto definitions =
            assets.json(file).and_then([](Json const& value) { return value.iterate_object(); });
        if (!definitions)
            return std::unexpected(std::move(definitions.error()));
        for (auto const& pair : *definitions) {
            if (database->treasureChestSets_.contains(pair.first))
                return std::unexpected(
                    TreasureException::
                        format("Duplicate TreasureChestSet config '{}' from file '{}'", pair.first,
                               file));
            auto& chestSet = database->treasureChestSets_[pair.first];
            auto entries = pair.second.iterate_array();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                TreasureChest chest;
                auto containers = entry.get("containers").and_then([](Json const& value) {
                    return value.as<StringList>();
                });
                if (!containers)
                    return std::unexpected(std::move(containers.error()));
                chest.containers = std::move(*containers);
                auto pool = entry.get<String>("treasurePool");
                if (!pool)
                    return std::unexpected(std::move(pool.error()));
                chest.treasurePool = std::move(*pool);
                auto minimumLevel = entry.get<float>("minimumLevel", 0);
                if (!minimumLevel)
                    return std::unexpected(std::move(minimumLevel.error()));
                chest.minimumLevel = *minimumLevel;
                if (!database->treasurePools_.contains(chest.treasurePool))
                    return std::unexpected(
                        TreasureException::format("No such TreasurePool '{}' for TreasureChestSet "
                                                  "named '{}' in file '{}'",
                                                  chest.treasurePool, pair.first, file));
                chestSet.push_back(std::move(chest));
            }
        }
    }
    return database;
}

StringList TreasureDatabase::treasure_pools() const {
    return treasurePools_.keys();
}

bool TreasureDatabase::is_treasure_pool(String const& treasurePool) const {
    return treasurePools_.contains(treasurePool);
}

StringList TreasureDatabase::treasure_chest_sets() const {
    return treasureChestSets_.keys();
}

bool TreasureDatabase::is_treasure_chest_set(String const& treasurePool) const {
    return treasureChestSets_.contains(treasurePool);
}

TreasureDatabase::ItemPool::ItemPool() : allowDuplication() {}

TreasureDatabase::TreasureChest::TreasureChest() : minimumLevel() {}

std::expected<List<std::shared_ptr<Item>>, StarException>
TreasureDatabase::create_treasure(String const& treasurePool, float level) const {
    return create_treasure(treasurePool, level, random_.next_u64());
}

std::expected<List<std::shared_ptr<Item>>, StarException>
TreasureDatabase::create_treasure(String const& treasurePool, float level,
                                  std::uint64_t seed) const {
    return create_treasure(treasurePool, level, seed, std::nullopt);
}

std::expected<List<std::shared_ptr<Item>>, StarException> TreasureDatabase::create_treasure(
    String const& treasurePool, float level, std::uint64_t seed,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto binding = content_.pin();
    StringSet activePools;
    List<std::shared_ptr<Item>> treasureItems;
    if (auto generated = create_treasure_(treasurePool, level, seed, activePools, treasureItems,
                                          itemCatalog);
        !generated)
        return std::unexpected(std::move(generated.error()));
    return treasureItems;
}

std::expected<void, StarException> TreasureDatabase::create_treasure_(
    String const& treasurePool, float level, std::uint64_t seed, StringSet& activePools,
    List<std::shared_ptr<Item>>& treasureItems,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto pool = treasurePools_.find_ref(treasurePool);
    if (!pool)
        return std::unexpected(
            TreasureException::format("Unknown treasure pool '{}'", treasurePool));
    if (!activePools.add(treasurePool))
        return std::unexpected(
            TreasureException::
                format("Loop detected in treasure pool generation - set '{}' already contains '{}'",
                       activePools, treasurePool));
    auto leavePool = make_scope_exit([&] { activePools.erase(treasurePool); });
    std::shared_ptr<ItemDatabase const> catalogOwner;
    if (!itemCatalog) {
        auto catalog = content_.get<ItemDatabase>();
        if (!catalog)
            return std::unexpected(std::move(catalog.error()));
        catalogOwner = std::move(*catalog);
        itemCatalog = std::cref(*catalogOwner);
    }
    HashSet<ItemDescriptor> previousDescriptors;
    auto selected = pool->get().get(level);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto const& itemPool = selected->get();
    auto appendPool = [&](String const& name,
                          std::uint64_t childSeed) -> std::expected<void, StarException> {
        // Children append to the same unpublished list. Only after all their
        // builders ran may this parent's policy filter the newly built items.
        auto first = treasureItems.size();
        auto generated =
            create_treasure_(name, level, childSeed, activePools, treasureItems, itemCatalog);
        if (!generated || itemPool.allowDuplication)
            return generated;
        auto next = first;
        for (auto i = first; i != treasureItems.size(); ++i) {
            if (previousDescriptors.add(treasureItems[i]->descriptor().singular())) {
                if (next != i)
                    treasureItems[next] = std::move(treasureItems[i]);
                ++next;
            }
        }
        treasureItems.resize(next);
        return {};
    };

    unsigned int mix = 0;
    auto const fixedLevel = itemPool.levelVariance[0] == itemPool.levelVariance[1];
    for (auto const& fillEntry : itemPool.fill) {
        if (std::holds_alternative<String>(fillEntry)) {
            if (auto added = appendPool(std::get<String>(fillEntry), seed + ++mix); !added)
                return std::unexpected(std::move(added.error()));
        } else {
            ++mix;  // The variance draw owns a seed even for a fixed level.
            float itemLevel = level + itemPool.levelVariance[0];
            if (!fixedLevel)
                itemLevel += static_random_float(seed, mix, "FillLevelVariance") *
                             (itemPool.levelVariance[1] - itemPool.levelVariance[0]);
            auto fillItem = itemCatalog->get().item(std::get<ItemDescriptor>(fillEntry), itemLevel,
                                                    seed + ++mix);
            if (!fillItem)
                return std::unexpected(std::move(fillItem.error()));
            if (itemPool.allowDuplication ||
                previousDescriptors.add((*fillItem)->descriptor().singular()))
                treasureItems.push_back(std::move(*fillItem));
        }
    }

    if (!itemPool.pool.empty()) {
        int poolRounds = itemPool.poolRounds.select(static_random_u64(seed, "TreasurePoolRounds"));

        for (int i = 0; i < poolRounds; ++i) {
            auto index = itemPool.pool.select_index(static_random_u64(seed, i, "TreasureItem"));
            auto const& poolEntry = itemPool.pool.items()[index].second;

            if (std::holds_alternative<String>(poolEntry)) {
                if (auto added = appendPool(std::get<String>(poolEntry),
                                            static_random_u64(seed, i, "TreasureSeedRecursion"));
                    !added)
                    return std::unexpected(std::move(added.error()));
            } else {
                auto const& roundItem = std::get<ItemDescriptor>(poolEntry);
                if (!itemPool.allowDuplication && !previousDescriptors.add(roundItem.singular()))
                    continue;
                float itemLevel = level + itemPool.levelVariance[0];
                if (!fixedLevel)
                    itemLevel +=
                        static_random_float(static_random_u64(seed, i, "TreasureLevelSeedMixer"),
                                            "PoolLevelVariance") *
                        (itemPool.levelVariance[1] - itemPool.levelVariance[0]);
                auto item = itemCatalog->get().item(roundItem, itemLevel, seed + ++mix);
                if (!item)
                    return std::unexpected(std::move(item.error()));
                treasureItems.push_back(std::move(*item));
            }
        }
    }

    return {};
}

std::expected<List<std::shared_ptr<Item>>, StarException>
TreasureDatabase::fill_with_treasure(std::shared_ptr<ItemBag> const& itemBag,
                                     String const& treasurePool, float level) const {
    return fill_with_treasure(itemBag, treasurePool, level, random_.next_u64());
}

std::expected<List<std::shared_ptr<Item>>, StarException>
TreasureDatabase::fill_with_treasure(std::shared_ptr<ItemBag> const& itemBag,
                                     String const& treasurePool, float level,
                                     std::uint64_t seed) const {
    auto treasure = create_treasure(treasurePool, level, seed);
    if (!treasure)
        return treasure;
    List<std::shared_ptr<Item>> overflowItems;
    for (auto& item : *treasure) {
        auto overflow = itemBag->add_items(std::move(item));
        if (!overflow)
            return std::unexpected(std::move(overflow.error()));
        if (*overflow)
            overflowItems.push_back(std::move(*overflow));
    }
    return overflowItems;
}

std::expected<std::shared_ptr<ContainerObject>, StarException>
TreasureDatabase::create_treasure_chest(World& world, String const& treasureChestSet,
                                        Vec2I const& position, Direction direction) const {
    return create_treasure_chest(world, treasureChestSet, position, direction, random_.next_u64());
}

std::expected<std::shared_ptr<ContainerObject>, StarException>
TreasureDatabase::create_treasure_chest(
    World& world, String const& treasureChestSet, Vec2I const& position, Direction direction,
    std::uint64_t seed,
    std::function<std::expected<bool, StarException>(RectI const&)> const& prepareTerrain) const {
    auto binding = content_.pin();
    auto objectDatabase = binding.snapshot().get<ObjectDatabase>();
    if (!objectDatabase)
        return std::unexpected(std::move(objectDatabase.error()));
    auto set = treasureChestSets_.find_ref(treasureChestSet);
    if (!set)
        return std::unexpected(
            StarException::format("Unknown treasure chest set '{}'", treasureChestSet));
    auto level = world.threat_level();
    if (!level)
        return std::unexpected(std::move(level.error()));
    SmallVector<std::reference_wrapper<TreasureChest const>, 8> eligible;
    for (auto const& chest : set->get())
        if (!(*level < chest.minimumLevel))
            eligible.emplace_back(std::cref(chest));
    if (eligible.empty())
        return std::shared_ptr<ContainerObject>();
    auto chest = static_random_value_from(eligible, seed, "TreasureChest");
    if (!chest)
        return std::unexpected(std::move(chest.error()));
    auto containerName = static_random_from(chest->get().containers, seed, "ContainerName");
    if (!containerName)
        return std::unexpected(std::move(containerName.error()));
    auto parameters =
        JsonObject{{"treasurePools", JsonArray{chest->get().treasurePool}}, {"treasureSeed", seed}};
    auto object =
        (*objectDatabase)
            ->create_for_placement(world, containerName->get(), position, direction, parameters,
                                   prepareTerrain);
    if (!object)
        return std::unexpected(std::move(object.error()));
    if (!*object)
        return std::shared_ptr<ContainerObject>();
    return convert<ContainerObject>(*object);
}

}  // namespace Star
