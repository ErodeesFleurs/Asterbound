import star.json;
import star.json_extra;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.small_vector;
import star.rpc_promise;
import star.set;
import star.string;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.random;
import star.weighted_pool;
import star.periodic;
import star.periodic_function;
import star.lua;
import star.audio;
import star.map;

import star.drawable;
import star.item;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.lua_components;
import star.lua_animation_component;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.animation;
import star.particle;
import star.mixer;
import star.networked_animator;
import star.entity_rendering_types;
import star.entity_rendering;
import star.object;
import star.container_entity;
import star.item_recipe;
import star.container_object;

import star.object_database;
import star.item_database;
import star.treasure;

import star.item_bag;

import star.static_random;
import star.algorithm;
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
TreasureDatabase::create(Root& root) {
    auto database = std::shared_ptr<TreasureDatabase>(new TreasureDatabase(root));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto treasurePools = (*assets)->scan_extension("treasurepools");
    if (!treasurePools)
        return std::unexpected(std::move(treasurePools.error()));
    auto treasureChests = (*assets)->scan_extension("treasurechests");
    if (!treasureChests)
        return std::unexpected(std::move(treasureChests.error()));
    if (auto queued = (*assets)->queue_jsons(treasurePools->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    if (auto queued = (*assets)->queue_jsons(treasureChests->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    auto parse_entry = [](Json const& entry, String const& poolName, String const& file)
        -> std::expected<TreasureEntry, StarException> {
        auto hasPool = entry.contains("pool");
        if (!hasPool)
            return std::unexpected(std::move(hasPool.error()));
        if (*hasPool) {
            auto pool = entry.get_string("pool");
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
                return std::unexpected(TreasureException::format(
                    "Null item descriptor in treasure pool '{}' from file '{}'", poolName, file));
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
        auto definitions = (*assets)->json(file).and_then(
            [](Json const& value) { return value.iterate_object(); });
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
                auto startLevel = entry.get_float(0);
                if (!startLevel)
                    return std::unexpected(std::move(startLevel.error()));
                auto config = entry.get(1);
                if (!config)
                    return std::unexpected(std::move(config.error()));
                ItemPool itemPool;
                auto fill = config->get_array("fill", {});
                if (!fill)
                    return std::unexpected(std::move(fill.error()));
                for (auto const& fillEntry : *fill) {
                    auto parsed = parse_entry(fillEntry, pair.first, file);
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    itemPool.fill.push_back(std::move(*parsed));
                }
                auto pool = config->get_array("pool", {});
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
                    auto weight = poolEntry.get_float("weight");
                    if (!weight)
                        return std::unexpected(std::move(weight.error()));
                    auto parsed = parse_entry(poolEntry, pair.first, file);
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    auto inserted = itemPool.pool.insert(*weight, std::move(*parsed));
                    if (!inserted)
                        return std::unexpected(std::move(inserted.error()));
                }
                auto poolRounds = config->get("poolRounds", 1);
                if (!poolRounds)
                    return std::unexpected(std::move(poolRounds.error()));
                if (poolRounds->can_convert(Json::Type::Float)) {
                    auto rounds = poolRounds->to_double();
                    if (!rounds)
                        return std::unexpected(std::move(rounds.error()));
                    auto count = scalar_pool_rounds(*rounds);
                    if (!count)
                        return std::unexpected(TreasureException::format(
                            "poolRounds outside int range in '{}' from file '{}'", pair.first, file));
                    auto inserted = itemPool.poolRounds.insert(1.0, *count);
                    if (!inserted)
                        return std::unexpected(std::move(inserted.error()));
                } else {
                    auto rounds = poolRounds->iterate_array();
                    if (!rounds)
                        return std::unexpected(std::move(rounds.error()));
                    for (auto const& round : *rounds) {
                        auto weight = round.get_double(0);
                        if (!weight)
                            return std::unexpected(std::move(weight.error()));
                        auto count = round.get_int(1);
                        if (!count)
                            return std::unexpected(std::move(count.error()));
                        if (!std::in_range<int>(*count))
                            return std::unexpected(TreasureException::format(
                                "poolRounds outside int range in '{}' from file '{}'", pair.first,
                                file));
                        auto inserted = itemPool.poolRounds.insert(*weight, static_cast<int>(*count));
                        if (!inserted)
                            return std::unexpected(std::move(inserted.error()));
                    }
                }
                auto variance =
                    config->get("levelVariance", JsonArray{0, 0}).and_then([](Json const& value) {
                        return json_to_vec2f(value);
                    });
                if (!variance)
                    return std::unexpected(std::move(variance.error()));
                itemPool.levelVariance = *variance;
                auto allowDuplication = config->get_bool("allowDuplication", true);
                if (!allowDuplication)
                    return std::unexpected(std::move(allowDuplication.error()));
                itemPool.allowDuplication = *allowDuplication;
                treasurePool.insert(*startLevel, std::move(itemPool));
            }
        }
    }
    for (auto const& assetFile : treasureChests->get()) {
        auto const& file = assetFile.string();
        auto definitions = (*assets)->json(file).and_then(
            [](Json const& value) { return value.iterate_object(); });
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
                    return json_to_string_list(value);
                });
                if (!containers)
                    return std::unexpected(std::move(containers.error()));
                chest.containers = std::move(*containers);
                auto pool = entry.get_string("treasurePool");
                if (!pool)
                    return std::unexpected(std::move(pool.error()));
                chest.treasurePool = std::move(*pool);
                auto minimumLevel = entry.get_float("minimumLevel", 0);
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
    return create_treasure(treasurePool, level, root_.random().next_u64());
}

std::expected<List<std::shared_ptr<Item>>, StarException>
TreasureDatabase::create_treasure(String const& treasurePool, float level,
                                  std::uint64_t seed) const {
    return create_treasure(treasurePool, level, seed, std::nullopt);
}

std::expected<List<std::shared_ptr<Item>>, StarException> TreasureDatabase::create_treasure(
    String const& treasurePool, float level, std::uint64_t seed,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    StringSet activePools;
    return create_treasure_(treasurePool, level, seed, activePools, itemCatalog);
}

std::expected<List<std::shared_ptr<Item>>, StarException> TreasureDatabase::create_treasure_(
    String const& treasurePool, float level, std::uint64_t seed, StringSet& activePools,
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
        auto catalog = root_.item_database();
        if (!catalog)
            return std::unexpected(std::move(catalog.error()));
        catalogOwner = std::move(*catalog);
        itemCatalog = std::cref(*catalogOwner);
    }
    List<std::shared_ptr<Item>> treasureItems;
    HashSet<ItemDescriptor> previousDescriptors;
    auto selected = pool->get().get(level);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto const& itemPool = selected->get();
    auto append_pool = [&](String const& name, std::uint64_t childSeed)
        -> std::expected<void, StarException> {
        auto contents = create_treasure_(name, level, childSeed, activePools, itemCatalog);
        if (!contents)
            return std::unexpected(std::move(contents.error()));
        if (itemPool.allowDuplication && treasureItems.empty()) {
            treasureItems = std::move(*contents);
        } else {
            for (auto& item : *contents)
                if (itemPool.allowDuplication ||
                    previousDescriptors.add(item->descriptor().singular()))
                    treasureItems.push_back(std::move(item));
        }
        return {};
    };

    unsigned int mix = 0;
    for (auto const& fillEntry : itemPool.fill) {
        if (std::holds_alternative<String>(fillEntry)) {
            if (auto added = append_pool(std::get<String>(fillEntry), seed + ++mix); !added)
                return std::unexpected(std::move(added.error()));
        } else {
            float itemLevel = level + itemPool.levelVariance[0] +
                              static_random_float(seed, ++mix, "FillLevelVariance") *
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
                auto added = append_pool(std::get<String>(poolEntry),
                                         static_random_u64(seed, i, "TreasureSeedRecursion"));
                if (!added)
                    return std::unexpected(std::move(added.error()));
            } else {
                auto const& roundItem = std::get<ItemDescriptor>(poolEntry);
                if (!itemPool.allowDuplication && !previousDescriptors.add(roundItem.singular()))
                    continue;
                float itemLevel =
                    level + itemPool.levelVariance[0] +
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

    return treasureItems;
}

std::expected<List<std::shared_ptr<Item>>, StarException>
TreasureDatabase::fill_with_treasure(std::shared_ptr<ItemBag> const& itemBag,
                                     String const& treasurePool, float level) const {
    return fill_with_treasure(itemBag, treasurePool, level, root_.random().next_u64());
}

std::expected<List<std::shared_ptr<Item>>, StarException>
TreasureDatabase::fill_with_treasure(std::shared_ptr<ItemBag> const& itemBag,
                                     String const& treasurePool, float level,
                                     std::uint64_t seed) const {
    auto treasure = create_treasure(treasurePool, level, seed);
    if (!treasure)
        return std::unexpected(std::move(treasure.error()));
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
    return create_treasure_chest(world, treasureChestSet, position, direction,
                                 root_.random().next_u64());
}

std::expected<std::shared_ptr<ContainerObject>, StarException>
TreasureDatabase::create_treasure_chest(World& world, String const& treasureChestSet,
                                        Vec2I const& position, Direction direction,
                                        std::uint64_t seed) const {
    auto objectDatabase = root_.object_database();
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
            ->create_for_placement(world, containerName->get(), position, direction, parameters);
    if (!object)
        return std::unexpected(std::move(object.error()));
    if (!*object)
        return std::shared_ptr<ContainerObject>();
    return convert<ContainerObject>(*object);
}

}  // namespace Star
