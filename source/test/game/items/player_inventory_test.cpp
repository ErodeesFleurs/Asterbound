import star.json;
import star.set;
import star.string;
import star.list;
import star.hash;
import star.data_stream;
import star.data_stream_extra;
import star.data_stream_devices;
import star.string_view;
import star.thread;
import star.strong_typedef;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.test_universe;
import star.content_runtime;

#include "gtest/gtest.h"

import star.item_database;
import star.item_bag;
import star.currency_item;
import star.player_inventory;
import star.inventory_types;
import star.armors;
import star.net_element_top;
import star.net_compatibility;
import star.map;
import star.byte_array;
import star.format;
import star.game_test;
import star.algorithm;
import star.file;
import star.random;
import star.statistics;
import star.entity;
import star.player;
import star.player_factory;
import star.client_context;
import star.game_types;
import star.uuid;
import star.vector;
import star.world_server;
import star.world;
import star.lua;
import star.lua_root;
import star.player_lua_bindings;
import star.test_item;

using namespace Star;
using namespace Star::item_test;

const GameTestRegistration BAG_STACK_QUERIES_AND_TRANSFERS_PRESERVE_BEHAVIOR(
    "ItemTest", "BagStackQueriesAndTransfersPreserveBehavior", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto targetResult =
            inventory_test_item(**database, "perfectlygenericitem", 4, JsonObject{{"maxStack", 5}});
        auto blockerResult =
            inventory_test_item(**database, "perfectlygenericitem", 5,
                                JsonObject{{"maxStack", 5}, {"testParameter", "different"}});
        auto sourceResult =
            inventory_test_item(**database, "perfectlygenericitem", 3, JsonObject{{"maxStack", 5}});
        ASSERT_TRUE(targetResult);
        ASSERT_TRUE(blockerResult);
        ASSERT_TRUE(sourceResult);
        auto target = std::move(*targetResult);
        auto blocker = std::move(*blockerResult);
        auto source = std::move(*sourceResult);
        ASSERT_TRUE(target);
        ASSERT_TRUE(blocker);
        ASSERT_TRUE(source);
        ItemBag bag(fixture.root(), 2);
        ASSERT_TRUE(bag.set_item(0, target));
        ASSERT_TRUE(bag.set_item(1, blocker));

        EXPECT_EQ(bag.items_can_fit(std::nullopt), 0u);
        EXPECT_EQ(bag.items_can_stack(std::nullopt), 0u);
        auto nullFit = bag.items_fit_where(std::nullopt);
        EXPECT_EQ(nullFit.leftover, 0u);
        EXPECT_TRUE(nullFit.slots.empty());
        auto fit = bag.items_fit_where(std::cref(*source));
        EXPECT_EQ(fit.leftover, 2u);
        EXPECT_EQ(fit.slots, List<std::size_t>({0}));
        EXPECT_EQ(bag.items_can_fit(std::cref(*source)), 1u);
        EXPECT_EQ(bag.items_can_stack(std::cref(*source)), 1u);
        auto limitedFit = bag.items_fit_where(std::cref(*source), 2);
        EXPECT_EQ(limitedFit.leftover, 1u);
        EXPECT_EQ(limitedFit.slots, List<std::size_t>({0}));
        auto zeroFit = bag.items_fit_where(std::cref(*source), 0);
        EXPECT_EQ(zeroFit.leftover, 0u);
        EXPECT_TRUE(zeroFit.slots.empty());
        EXPECT_EQ(target->count(), 4u);
        EXPECT_EQ(source->count(), 3u);
        EXPECT_EQ(blocker->count(), 5u);

        auto stacked = bag.stack_items(source);
        ASSERT_TRUE(stacked);
        EXPECT_EQ(*stacked, source);
        EXPECT_EQ(source->count(), 2u);
        EXPECT_EQ(target->count(), 5u);
        auto put = bag.put_items(0, source);
        ASSERT_TRUE(put);
        EXPECT_EQ(*put, source);
        EXPECT_EQ(source->count(), 2u);
        auto swapped = bag.swap_items(0, source);
        ASSERT_TRUE(swapped);
        EXPECT_EQ(*swapped, target);
        auto current = std::as_const(bag).at(0);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current, source);
        auto removed = bag.swap_items(0, {});
        ASSERT_TRUE(removed);
        EXPECT_EQ(*removed, source);
        auto added = bag.add_items(target);
        ASSERT_TRUE(added);
        EXPECT_FALSE(*added);
        current = std::as_const(bag).at(0);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current, target);

        // An externally exhausted stack is an empty slot, without query-time release.
        ASSERT_TRUE(blocker->consume(5));
        fit = bag.items_fit_where(std::cref(*source));
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({1}));
        EXPECT_EQ(bag.items_can_fit(std::cref(*source)), 2u);
        // A retained empty stack contributes capacity to the existing stacking query.
        EXPECT_EQ(bag.items_can_stack(std::cref(*source)), 2u);
        blocker->set_count(1);
        current = std::as_const(bag).at(1);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current, blocker);
        blocker->set_count(0);
        added = bag.add_items(source);
        ASSERT_TRUE(added);
        EXPECT_FALSE(*added);
        current = std::as_const(bag).at(1);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current, source);
        source->set_count(0);
        EXPECT_EQ(bag.items_can_fit(std::cref(*source)), 0u);
        EXPECT_EQ(bag.items_can_stack(std::cref(*source)), 0u);
        auto emptyFit = bag.items_fit_where(std::cref(*source));
        EXPECT_EQ(emptyFit.leftover, 0u);
        EXPECT_TRUE(emptyFit.slots.empty());
    });

const GameTestRegistration
    BAG_WIRE_SNAPSHOT("ItemTest", "BagWireSnapshotCommitsOnlyCompletePrefix",
                      [](GameTest& fixture) {
                          auto database = fixture.root().content().get<ItemDatabase>();
                          ASSERT_TRUE(database);
                          auto item = inventory_test_item(**database, "perfectlygenericitem", 3);
                          ASSERT_TRUE(item && *item);
                          ItemBag source(fixture.root(), 512);
                          ASSERT_TRUE(source.set_item(1, *item));
                          DataStreamBuffer wire;
                          ASSERT_TRUE(source.write(wire));
                          ItemBag destination(fixture.root(), 1);
                          ASSERT_TRUE(destination.set_item(0, *item));
                          for (std::size_t n = 0; n < wire.span().size(); ++n) {
                              DataStreamReader reader(wire.span().first(n));
                              EXPECT_FALSE(destination.read(reader));
                              ASSERT_EQ(destination.size(), 1u);
                              EXPECT_EQ(std::as_const(destination).at(0), *item);
                          }
                          DataStreamBuffer invalid;
                          ASSERT_TRUE(invalid.write_vlq_u(1));
                          ASSERT_TRUE(invalid.write_vlq_u(2));
                          DataStreamReader bad(invalid.span());
                          EXPECT_FALSE(destination.read(bad));
                          EXPECT_EQ(std::as_const(destination).at(0), *item);
                          DataStreamReader complete(wire.span());
                          ASSERT_TRUE(destination.read(complete));
                          EXPECT_EQ(destination.size(), 512u);
                          auto original = source.to_json();
                          ASSERT_TRUE(original);
                          EXPECT_EQ(destination.to_json(), *original);
                      });

const GameTestRegistration CONST_BAG_OBSERVES_EMPTY_STACKS_WITHOUT_RELEASING_THEM(
    "ItemTest", "ConstBagObservesEmptyStacksWithoutReleasingThem", [](GameTest& fixture) {
        auto itemDatabase = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(itemDatabase);
        auto makeEmptyBag = [&]() -> std::expected<ItemBag, StarException> {
            ItemBag bag(fixture.root(), 2);
            for (std::size_t slot = 0; slot != 2; ++slot) {
                auto item = inventory_test_item(**itemDatabase, "perfectlygenericitem");
                if (!item)
                    return std::unexpected(std::move(item.error()));
                auto set = bag.set_item(slot, std::move(*item));
                if (!set)
                    return std::unexpected(std::move(set.error()));
            }
            return bag;
        };

        auto indexedResult = makeEmptyBag();
        ASSERT_TRUE(indexedResult);
        ItemBag const indexedBag = std::move(*indexedResult);
        auto firstResult = indexedBag.at(0);
        ASSERT_TRUE(firstResult);
        auto first = std::move(*firstResult);
        ASSERT_TRUE(first);
        auto secondResult = indexedBag.at(1);
        ASSERT_TRUE(secondResult);
        auto second = std::move(*secondResult);
        ASSERT_TRUE(second);
        first->set_count(0);
        second->set_count(0);
        auto firstOwners = first.use_count();
        EXPECT_EQ(indexedBag.at(0), nullptr);
        EXPECT_EQ(first.use_count(), firstOwners);
        first->set_count(1);
        EXPECT_EQ(indexedBag.at(0), first);
        first->set_count(0);
        EXPECT_EQ(indexedBag.size(), 2u);
        EXPECT_TRUE(indexedBag.cleanup());
        EXPECT_EQ(indexedBag.at(1), nullptr);
        EXPECT_FALSE(indexedBag.cleanup());

        auto listedResult = makeEmptyBag();
        ASSERT_TRUE(listedResult);
        ItemBag const listedBag = std::move(*listedResult);
        auto emptyResult = listedBag.at(0);
        ASSERT_TRUE(emptyResult);
        auto emptyItem = std::move(*emptyResult);
        ASSERT_TRUE(emptyItem);
        auto liveResult = listedBag.at(1);
        ASSERT_TRUE(liveResult);
        auto liveItem = std::move(*liveResult);
        ASSERT_TRUE(liveItem);
        emptyItem->set_count(0);
        auto const& slots = listedBag.items();
        ASSERT_EQ(slots.size(), 2u);
        EXPECT_FALSE(slots[0]);
        EXPECT_EQ(slots[1], liveItem);
        EXPECT_FALSE(listedBag.cleanup());
    });

const GameTestRegistration BAG_PLACEMENT_SKIPS_OVERFILLED_TARGETS(
    "ItemTest", "BagPlacementSkipsOverfilledTargets", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto makeStack = [&](std::uint64_t count) {
            return inventory_test_item(**database, "perfectlygenericitem", count,
                                       JsonObject{{"maxStack", 5}});
        };
        auto overfilled = makeStack(1);
        auto firstTarget = makeStack(3);
        auto secondTarget = makeStack(3);
        auto source = makeStack(3);
        auto remainder = makeStack(1);
        ASSERT_TRUE(overfilled && *overfilled);
        ASSERT_TRUE(firstTarget && *firstTarget);
        ASSERT_TRUE(secondTarget && *secondTarget);
        ASSERT_TRUE(source && *source);
        ASSERT_TRUE(remainder && *remainder);
        ASSERT_EQ((*overfilled)->set_count(12, true), 0u);

        ItemBag bag(fixture.root(), 5);
        ASSERT_TRUE(bag.set_item(0, *overfilled));
        ASSERT_TRUE(bag.set_item(2, *firstTarget));
        ASSERT_TRUE(bag.set_item(4, *secondTarget));
        auto fit = bag.items_fit_where(std::cref(**source));
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({2, 4}));
        fit = bag.items_fit_where(std::cref(**source), 1);
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({2}));
        EXPECT_EQ(bag.items_can_fit(std::cref(**source)), 3u);
        EXPECT_EQ(bag.items_can_stack(std::cref(**source)),
                  3u);  // room is 2 + 2, but only 3 can transfer
        ASSERT_EQ(bag.stack_items(*source), nullptr);
        EXPECT_TRUE((*source)->empty());
        EXPECT_EQ((*firstTarget)->count(), 5u);
        EXPECT_EQ((*secondTarget)->count(), 4u);
        EXPECT_EQ(std::as_const(bag).at(1), nullptr);

        ASSERT_EQ((*secondTarget)->set_count(5), 0u);
        fit = bag.items_fit_where(std::cref(**remainder));
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({1}));
        EXPECT_EQ(bag.items_can_stack(std::cref(**remainder)), 0u);
        ASSERT_EQ(bag.add_items(*remainder), nullptr);
        EXPECT_EQ(std::as_const(bag).at(1), *remainder);
        EXPECT_EQ((*overfilled)->count(), 12u);
    });

const GameTestRegistration BAG_PLACEMENT_DISTINGUISHES_RETAINED_ZERO(
    "ItemTest", "BagPlacementDistinguishesRetainedZero", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        Json const parameters = JsonObject{{"maxStack", 5}};
        auto target = inventory_test_item(**database, "perfectlygenericitem", 4, parameters);
        auto retained = inventory_test_item(**database, "perfectlygenericitem", 1);
        auto source = inventory_test_item(**database, "perfectlygenericitem", 3, parameters);
        auto blocker = inventory_test_item(**database, "perfectlygenericitem", 1);
        ASSERT_TRUE(target && *target);
        ASSERT_TRUE(retained && *retained);
        ASSERT_TRUE(source && *source);
        ASSERT_TRUE(blocker && *blocker);

        ItemBag bag(fixture.root(), 3);
        ASSERT_TRUE(bag.set_item(1, *retained));
        ASSERT_TRUE(bag.set_item(2, *target));
        (*retained)->set_count(0);
        EXPECT_EQ(bag.items_can_stack(std::cref(**source)), 1u);
        EXPECT_EQ(bag.items_fit_where(std::cref(**source)).slots, List<std::size_t>({2, 0}));
        ASSERT_TRUE(bag.set_item(0, *blocker));
        auto fit = bag.items_fit_where(std::cref(**source));
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({2, 1}));
        EXPECT_EQ(bag.items_can_stack(std::cref(**source)), 3u);
        EXPECT_EQ(bag.stack_items(*source), *source);
        EXPECT_EQ((*source)->count(), 2u);
        EXPECT_EQ((*target)->count(), 5u);
        EXPECT_EQ(std::as_const(bag).at(1), nullptr);
        ASSERT_EQ((*retained)->set_count(1), 0u);
        EXPECT_EQ(std::as_const(bag).at(1), *retained);
        (*retained)->set_count(0);
        ASSERT_EQ((*target)->set_count(4), 0u);
        ASSERT_EQ(bag.add_items(*source), nullptr);
        EXPECT_EQ(std::as_const(bag).at(1), *source);
        EXPECT_EQ((*source)->count(), 1u);
        EXPECT_EQ((*target)->count(), 5u);
    });

const GameTestRegistration BAG_CONDENSE_PREFERS_HIGH_TARGETS_AND_LOW_DONORS(
    "ItemTest", "BagCondensePrefersHighTargetsAndLowDonors", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        ItemBag bag(fixture.root(), 8);
        std::array<std::shared_ptr<Item>, 8> slots;
        constexpr std::array COUNTS{1u, 2u, 4u, 0u, 4u, 4u, 1u, 1u};
        for (std::size_t i = 0; i < COUNTS.size(); ++i) {
            if (COUNTS[i] == 0)
                continue;
            auto parameters = i == 1 ? JsonObject{{"maxStack", 5}, {"testParameter", "different"}}
                                     : JsonObject{{"maxStack", 5}};
            auto item = inventory_test_item(**database, "perfectlygenericitem", COUNTS[i],
                                            std::move(parameters));
            ASSERT_TRUE(item && *item);
            slots[i] = std::move(*item);
            ASSERT_TRUE(bag.set_item(i, slots[i]));
        }
        slots[6]->set_count(0);
        ASSERT_EQ(slots[7]->set_count(12, true), 0u);

        ASSERT_TRUE(bag.condense_stacks());
        EXPECT_FALSE(
            bag.cleanup());  // both previously empty and newly depleted stacks were released
        constexpr std::array CONDENSED{0u, 2u, 3u, 0u, 5u, 5u, 0u, 12u};
        for (std::size_t i = 0; i < CONDENSED.size(); ++i) {
            SCOPED_TRACE(i);
            EXPECT_EQ(std::as_const(bag).at(i), CONDENSED[i] ? slots[i] : nullptr);
            if (slots[i])
                EXPECT_EQ(slots[i]->count(), CONDENSED[i]);
        }
    });

namespace {

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
inventory_test_head_armor(Root& root) {
    auto itemDatabase = root.content().get<ItemDatabase>();
    if (!itemDatabase)
        return std::unexpected(std::move(itemDatabase.error()));
    for (auto const& name : (*itemDatabase)->all_items()) {
        auto type = (*itemDatabase)->item_type(name);
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (*type == ItemType::HeadArmor)
            return inventory_test_item(**itemDatabase, name);
    }
    return std::unexpected(ItemException("Inventory tests require a head armor item"));
}

[[nodiscard]] std::expected<BagSlot, StarException>
inventory_test_bag_slot(Root& root, PlayerInventory const& inventory,
                        std::shared_ptr<Item> const& item) {
    // The perfectly generic item is an ObjectItem, not a main-bag generic item.
    // Use the real configured filters rather than forcing it into a fixed bag.
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/player.config:inventory");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto bags = config->get("itemBags");
    if (!bags)
        return std::unexpected(std::move(bags.error()));
    auto object = bags->as<JsonObject>();
    if (!object)
        return std::unexpected(std::move(object.error()));
    for (auto const& name : object->keys()) {
        auto bag = inventory.bag_contents(name);
        if (bag && bag->size() != 0) {
            auto allowed = inventory.item_allowed_in_bag(item, name);
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            if (*allowed)
                return BagSlot(name, 0);
        }
    }
    return std::unexpected(
        ItemException("Inventory tests require a bag accepting the fixture item"));
}

auto pickup_inventory(Root& root, std::size_t aSize, std::size_t bSize) {
    Json config =
        JsonObject{{"customBarGroups", 1},
                   {"customBarIndexes", 2},
                   {"itemBags", JsonObject{{"a", JsonObject{{"size", aSize}, {"priority", 1}}},
                                           {"b", JsonObject{{"size", bSize}, {"priority", 0}}}}}};
    return NetElementTop<PlayerInventory>::create(root, std::move(config), Json(JsonObject{}));
}

}  // namespace

const GameTestRegistration INVENTORY_FULL_BAGS_ACCEPT_SWAP_MATERIAL(
    "ItemTest", "PickupAcceptsHeldSwapMaterialWithFullBags", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto factory = root.content().get<PlayerFactory>();
        auto assets = root.assets();
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(factory && assets && database, "load player and inventory resources"))
            return;
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto statistics = Statistics::create(root, *directory);
        auto player = (*factory)->create();
        if (!fixture.check(player && statistics, "create pickup player and statistics"))
            return;
        (*player)->set_statistics(*statistics);
        if (!fixture.check(bool((*player)->finalize_creation()), "finalize pickup player"))
            return;
        auto inventory = (*player)->inventory();
        auto bags =
            (*assets)->json("/player.config:inventory.itemBags").and_then([](Json const& config) {
                return config.iterate_object();
            });
        if (!fixture.check(bool(bags), "read configured player bags"))
            return;

        Json const filters = JsonObject{{"default", JsonObject{}}};
        auto blocker = inventory_test_item(**database, "perfectlygenericitem", 1,
                                           JsonObject{{"inventoryFilters", filters}});
        Json const parameters = JsonObject{{"maxStack", 5}, {"inventoryFilters", filters}};
        auto held = inventory_test_item(**database, "dirtmaterial", 3, parameters);
        auto incoming = inventory_test_item(**database, "dirtmaterial", 4, parameters);
        if (!fixture.check(blocker && *blocker && held && *held && incoming && *incoming,
                           "create pickup stacks"))
            return;
        for (auto const& [name, config] : *bags) {
            auto bag = inventory->bag_contents(name);
            if (!fixture.check(bool(bag), "find configured bag"))
                return;
            for (std::size_t i = 0; i < bag->size(); ++i) {
                if (!fixture.check(inventory->set_item(BagSlot{name, static_cast<std::uint8_t>(i)},
                                                       *blocker) == true,
                                   "fill every bag slot"))
                    return;
            }
        }
        if (!fixture.check(inventory->set_item(SwapSlot(), *held) == true,
                           "hold material in the swap slot"))
            return;
        fixture.check((*player)->items_can_hold(*incoming) == 2u && (*held)->count() == 3 &&
                          (*incoming)->count() == 4,
                      "forecast counts the held room without mutating either stack");
        auto leftover = (*player)->pickup_items(*incoming, true);
        fixture.check(leftover == *incoming && (*incoming)->count() == 2 && (*held)->count() == 5,
                      "real pickup adds exactly the forecast amount to the held stack");
    });

const GameTestRegistration INVENTORY_PICKUP_ALIASED_BAG_MATERIAL(
    "ItemTest", "InventoryPickupCountsAliasedMaterialStacksOnce", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = pickup_inventory(root, 2, 2);
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(inventory && database, "create two bags"))
            return;
        Json const parameters =
            JsonObject{{"maxStack", 5},
                       {"inventoryFilters", JsonObject{{"default", JsonObject{}}}}};
        auto held = inventory_test_item(**database, "dirtmaterial", 4, parameters);
        auto other = inventory_test_item(**database, "dirtmaterial", 3, parameters);
        auto incoming = inventory_test_item(**database, "dirtmaterial", 5, parameters);
        if (!fixture.check(held && *held && other && *other && incoming && *incoming,
                           "create matching material stacks"))
            return;
        auto& view = **inventory;
        BagSlot const primary{"a", 0};
        if (!fixture
                 .check(view.set_item(primary, *held) == true &&
                            view.set_item(BagSlot{"b", 0}, *held) == true &&
                            view.set_item(BagSlot{"a", 1}, *other) == true &&
                            view.set_item(BagSlot{"b", 1}, *other) == true &&
                            view.set_custom_bar_primary_slot(0, primary) &&
                            view.select_action_bar_location(CustomBarIndex{0}),
                        "alias both material targets across full bags and hold the first target"))
            return;
        fixture.check(view.items_can_fit(*incoming) == 3u && (*incoming)->count() == 5 &&
                          (*held)->count() == 4 && (*other)->count() == 3,
                      "count the held stack and the other bag stack once each");
        fixture.check(view.add_items(*incoming) == *incoming && (*incoming)->count() == 2 &&
                          (*held)->count() == 5 && (*other)->count() == 5,
                      "actual transfer agrees with the alias-aware forecast");

        (*held)->set_count(4);
        fixture.check(view.items_can_fit(*held) == 0u && view.add_items(*held) == *held &&
                          (*held)->count() == 4,
                      "the source itself is not an eligible destination");
        (*other)->set_count(3);
        fixture.check(view.items_can_fit(*held) == 2u && view.add_items(*held) == *held &&
                          (*held)->count() == 2 && (*other)->count() == 5,
                      "aliasing the source still permits transfers into other stacks");

        view.set_essential_item(EssentialItem::WireTool, *held);
        if (!fixture.check(bool(view.select_action_bar_location(EssentialItem::WireTool)),
                           "hold an essential item sharing the bag stack"))
            return;
        (*held)->set_count(0);
        (*incoming)->set_count(6, true);
        fixture.check(view.items_can_fit(*incoming) == 5u &&
                          view.add_items(*incoming) == *incoming && (*held)->count() == 5 &&
                          (*incoming)->count() == 1,
                      "a retained vacancy filled through its held alias is no longer vacant");
    });

const GameTestRegistration INVENTORY_BAG_INSERTION_LINKS_ONLY_VACANCIES(
    "ItemTest", "InventoryPickupLinksOnlyNewlyOccupiedSlot", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = pickup_inventory(root, 2, 1);
        auto database = root.content().get<ItemDatabase>();
        auto configuration = root.configuration();
        if (!fixture.check(inventory && database && configuration, "load inventory resources"))
            return;
        String const setting = "inventory.pickupToActionBar";
        auto previous = (*configuration)->get_path(setting);
        if (!fixture.check(previous && (*configuration)->set_path(setting, true),
                           "enable pickup auto-link"))
            return;
        auto restore = make_scope_exit([&] {
            fixture.check(bool((*configuration)->set_path(setting, *previous)),
                          "restore pickup auto-link");
        });
        Json const parameters =
            JsonObject{{"maxStack", 5},
                       {"inventoryFilters",
                        JsonObject{{"default", JsonObject{}},
                                   {"b",
                                    JsonObject{{"categoryWhitelist", "invalid later filter"}}}}}};
        auto target = inventory_test_item(**database, "dirtmaterial", 3, parameters);
        auto first = inventory_test_item(**database, "dirtmaterial", 1, parameters);
        auto next = inventory_test_item(**database, "dirtmaterial", 3, parameters);
        if (!fixture.check(target && *target && first && *first && next && *next,
                           "create pickup material"))
            return;
        auto& view = **inventory;
        BagSlot const vacant{"a", 0};
        BagSlot const occupied{"a", 1};
        if (!fixture.check(view.set_item(occupied, *target) == true,
                           "place stack after the first vacancy"))
            return;
        auto linkedTo = [&](std::optional<InventorySlot> const& slot) {
            auto link = view.custom_bar_primary_slot(0);
            return link && *link == slot;
        };
        fixture.check(view.items_can_fit(*first) == 1u && view.add_to_bags(*first) == nullptr &&
                          (*target)->count() == 4 && linkedTo({}),
                      "stack-only insertion does not auto-link or evaluate a later bag");
        fixture.check(view.items_can_fit(*next) == 3u && view.add_to_bags(*next) == nullptr &&
                          (*target)->count() == 5 && (*next)->count() == 2 &&
                          view.items_at(vacant) == *next && linkedTo(vacant),
                      "stack first, then occupy and auto-link the first vacancy");
        fixture.check(view.items_at(BagSlot{"b", 0}) == nullptr,
                      "placement follows bag map order, not priority");
    });

const GameTestRegistration INVENTORY_FILTER_LIVE_OVERRIDES(
    "ItemTest", "InventoryFiltersUseLiveOverridesAndOrderedValidation", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = pickup_inventory(root, 1, 1);
        auto item = std::make_shared<MutableItem>(root);
        Json config =
            JsonObject{{"itemName", "dirtmaterial"},
                       {"category", "testCategory"},
                       {"rarity", "common"},
                       {"inventoryFilters",
                        JsonObject{{"default", JsonObject{{"typeWhitelist", JsonArray{}}}}}}};
        if (!fixture.check(inventory && item->initialize(std::move(config), "/"),
                           "create a live filter fixture"))
            return;
        auto& view = **inventory;
        auto changeFilter = [&](Json filter) {
            return fixture.check(bool(item->set_instance_value("inventoryFilters",
                                                               JsonObject{
                                                                   {"a", std::move(filter)}})),
                                 "replace the live named filter");
        };
        fixture.check(view.item_allowed_in_bag(item, "a") == false,
                      "fall back to the item's configured default filter");
        if (!changeFilter(JsonObject{{"categoryWhitelist", JsonArray{"testCategory"}}}))
            return;
        fixture.check(view.item_allowed_in_bag(item, "a") == true &&
                          view.item_allowed_in_bag(item, "b") == false,
                      "the live named filter overrides the default only for its bag");
        if (!changeFilter(
                JsonObject{{"typeWhitelist", JsonArray{}}, {"tagWhitelist", "malformed"}}))
            return;
        fixture.check(view.item_allowed_in_bag(item, "a") == false,
                      "earlier denial short-circuits a malformed later rule");
        if (!changeFilter(JsonObject{{"tagWhitelist", JsonArray{"unknown", 5}},
                                     {"categoryWhitelist", JsonArray{}}}))
            return;
        fixture.check(!view.item_allowed_in_bag(item, "a"),
                      "validate tag entries before later categories");
        if (!changeFilter(JsonObject{{"categoryWhitelist", JsonArray{"testCategory", 5}}}))
            return;
        fixture.check(!view.item_allowed_in_bag(item, "a"),
                      "validate category entries after an earlier match within the list");
        if (!changeFilter(JsonObject{{"categoryWhitelist", Json()}}))
            return;
        fixture.check(view.item_allowed_in_bag(item, "a") == true,
                      "a null category rule is absent");
    });

const GameTestRegistration INVENTORY_CLEAR_SWAP_VALIDATES_RETURN_FILTER(
    "ItemTest", "InventoryClearSwapHonorsRememberedBagFilter", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = pickup_inventory(root, 1, 1);
        auto item = std::make_shared<MutableItem>(root);
        Json const denied = JsonObject{{"a", JsonObject{{"typeWhitelist", JsonArray{}}}},
                                       {"default", JsonObject{}}};
        Json config = JsonObject{{"itemName", "dirtmaterial"},
                                 {"rarity", "common"},
                                 {"inventoryFilters", denied}};
        if (!fixture.check(inventory && item->initialize(std::move(config), "/"),
                           "create the swap fixture"))
            return;
        item->set_count(3);
        auto& view = **inventory;
        BagSlot const rejected{"a", 0};
        BagSlot const accepted{"b", 0};
        if (!fixture.check(view.set_item(SwapSlot(), item) == true &&
                               view.set_custom_bar_primary_slot(0, SwapSlot()) &&
                               view.shift_swap(rejected) && view.items_at(rejected) == nullptr,
                           "remember a rejected swap destination"))
            return;
        Json malformed = JsonObject{{"a", JsonObject{{"typeWhitelist", "invalid"}}}};
        if (!fixture.check(bool(item->set_instance_value("inventoryFilters", malformed)),
                           "malform the remembered bag filter"))
            return;
        fixture.check(!view.clear_swap() && view.swap_slot_item() == item &&
                          view.items_at(accepted) == nullptr,
                      "propagate a malformed remembered filter without inserting anywhere");
        if (!fixture.check(item->set_instance_value("inventoryFilters", denied) &&
                               view.shift_swap(rejected),
                           "remember the rejected slot again after restoring its filter"))
            return;
        if (!fixture.check(view.clear_swap() == true, "clear into the first allowed bag instead"))
            return;
        auto stored = view.items_at(accepted);
        auto link = view.custom_bar_primary_slot(0);
        fixture.check(view.items_at(rejected) == nullptr && stored && *stored &&
                          (*stored)->count() == 3 && !view.swap_slot_item() && link &&
                          *link == InventorySlot(accepted),
                      "rejected slot stays empty and the action-bar link follows the moved stack");
    });

const GameTestRegistration FILTERED_LUA_CONSUMPTION(
    "ItemTest", "FilteredLuaConsumptionTargetsLiveStacks", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto factory = root.content().get<PlayerFactory>();
        if (!fixture.check(bool(factory), "load player factory"))
            return;
        auto player = (*factory)->create();
        if (!fixture.check(bool(player), "create player"))
            return;
        auto inventory = (*player)->inventory();

        auto lua = LuaRoot::create(root);
        if (!fixture.check(bool(lua), "create Lua root"))
            return;
        auto context = (*lua)->create_context(StringList{});
        if (!fixture.check(bool(context), "create Lua context"))
            return;
        auto callbacks = lua_bindings::make_player_callbacks(root, **player);
        if (!fixture.check(bool(callbacks), "create real player callbacks"))
            return;
        if (!fixture.check(bool(context->set_callbacks("player", *callbacks)),
                           "register player callbacks"))
            return;

        // Bag filters resolve the stack's name through the catalog, even for a custom instance.
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(bool(database), "load catalog for bag filters"))
            return;
        auto base = (*database)->item_config("plantfibre", JsonObject{});
        if (!fixture.check(bool(base), "load vanilla crafting material"))
            return;
        auto tagged = base->config.set("itemTags", JsonArray{"asterbound-filtered-consume-tag"});
        if (!fixture.check(bool(tagged), "prepare tagged material variant"))
            return;
        auto stack =
            [&](bool matched, String marker,
                std::uint64_t count) -> std::expected<std::shared_ptr<GenericItem>, StarException> {
            auto item = GenericItem::create(root, matched ? *tagged : base->config, base->directory,
                                            JsonObject{{"selected", matched},
                                                       {"marker", std::move(marker)}});
            if (item && (*item)->set_count(count))
                return std::unexpected(
                    ItemException("Filtered consumption fixture count did not fit"));
            return item;
        };

        for (
            auto const& script : std::array{
                String(R"(return player.consumeItemWithParameter("selected", true, 5) == nil)"),
                String(
                    R"(return player.consumeTaggedItem("asterbound-filtered-consume-tag", 5) == nil)")}) {
            auto unmatched = stack(false, "unmatched", 8);
            auto first = stack(true, "shared", 3);
            auto tail = stack(true, "tail", 4);
            if (!fixture.check(unmatched && first && tail,
                               "create same-name stacks with distinct parameters"))
                return;
            auto unmatchedSlot = inventory_test_bag_slot(root, *inventory, *unmatched);
            if (!fixture.check(bool(unmatchedSlot), unmatchedSlot ? "find a material bag"
                                                                  : unmatchedSlot.error().what()))
                return;
            auto firstSlot = *unmatchedSlot;
            ++firstSlot.index;
            if (!fixture.check(inventory->slot_valid(firstSlot), "bag has a second slot"))
                return;
            if (!fixture.check(inventory->set_item(*unmatchedSlot, *unmatched) == true &&
                                   inventory->set_item(firstSlot, *first) == true &&
                                   inventory->set_item(SwapSlot(), *first) == true &&
                                   inventory->set_item(TrashSlot(), *tail) == true,
                               "install real stacks and a shared swap alias"))
                return;

            auto consumed = context->eval<bool>(script);
            if (!fixture.check(consumed && *consumed, consumed ? std::string_view(script.utf8())
                                                               : consumed.error().what()))
                return;
            fixture.check((*unmatched)->count() == 8,
                          "same-name nonmatching stack was not consumed");
            fixture.check((*first)->count() == 0,
                          "matched stack was consumed exactly once across both aliases");
            fixture.check((*tail)->count() == 2,
                          "only the two remaining items were taken from the last matching stack");
            auto bagAlias = inventory->items_at(firstSlot);
            auto swapAlias = inventory->items_at(SwapSlot());
            fixture.check(bagAlias && !*bagAlias && swapAlias && !*swapAlias,
                          "both exhausted aliases are empty");
        }
    });

const GameTestRegistration
    CRAFTING_BATCH_ACCOUNTING("ItemTest", "CraftingBatchAccounting", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto statistics = Statistics::create(root, *directory);
        ASSERT_TRUE(statistics);
        auto db = root.content().get<ItemDatabase>();
        ASSERT_TRUE(db);
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto made = (*factory)->create();
        ASSERT_TRUE(made);
        auto& player = **made;
        player.set_statistics(*statistics);
        ASSERT_TRUE(player.finalize_creation());
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto uuid = player.uuid();
        ASSERT_TRUE(uuid);
        auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        player.set_client_context(*context);
        Entity& entity = player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
        auto uninit = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        ASSERT_FALSE(player.is_admin());
        auto& inventory = *player.inventory();
        auto plain = inventory_test_item(**db, "perfectlygenericitem", 4);
        auto marked =
            inventory_test_item(**db, "perfectlygenericitem", 7, JsonObject{{"grade", 1}});
        auto result = ItemDescriptor::create("perfectlygenericitem", 3,
                                             JsonObject{{"product", true}, {"maxStack", 2}});
        ASSERT_TRUE(plain && marked && result);
        auto product = (*db)->item(result->singular());
        ASSERT_TRUE(product && *product);
        auto productId = (*product)->descriptor();
        auto slot = inventory_test_bag_slot(root, inventory, *marked);
        ASSERT_TRUE(slot);
        ASSERT_EQ(inventory.set_item(*slot, *marked), true);
        ASSERT_EQ(inventory.set_item(SwapSlot{}, *plain), true);
        auto plainId = (*plain)->descriptor().singular();
        auto markedId = (*marked)->descriptor().singular();
        auto zero = inventory.take_items(markedId.with_count(0), false, true);
        ASSERT_TRUE(zero);
        EXPECT_EQ(zero->count(), 0u);
        EXPECT_EQ(inventory.has_count_of_item(markedId.with_count(3), true), 7u);
        ItemRecipe recipe{};
        recipe.output = *result;
        recipe.inputs = {plainId, plainId};
        recipe.matchInputParameters = true;
        recipe.currencyInputs["money"] = 2;
        auto startingMoney = inventory.currency("money");
        ASSERT_TRUE(inventory.consume_currency("money", startingMoney));
        ASSERT_TRUE(inventory.add_currency("money", 6));
        auto stock = inventory.available_items();
        ASSERT_TRUE(stock);
        auto limit = [&] {
            return ItemDatabase::max_craftable_in_bag(*stock, inventory.available_currencies(),
                                                      recipe);
        };
        auto emptyParameters = ItemDescriptor::create(plainId.name());
        ASSERT_TRUE(emptyParameters);
        EXPECT_EQ(ItemDatabase::get_count_of_item(*stock, *emptyParameters, true), 0u);
        EXPECT_EQ(ItemDatabase::get_count_of_item(*stock, *emptyParameters, false), 11u);
        EXPECT_EQ(limit(), 2u);
        auto exactRecipe = recipe;
        recipe.matchInputParameters = false;
        EXPECT_NE(exactRecipe, recipe);
        recipe.inputs[1] = markedId;
        EXPECT_EQ(limit(), 3u);
        recipe.matchInputParameters = true;
        recipe.inputs[1] = plainId;
        auto upgrade = recipe;
        upgrade.output = {};
        EXPECT_FALSE(ItemDatabase::can_make_recipe(upgrade, *stock, inventory.available_currencies()));
        EXPECT_EQ(inventory.consume_recipe(upgrade, 1), false);
        EXPECT_EQ(ItemDatabase::max_affordable_batches(*stock, inventory.available_currencies(),
                                                       upgrade),
                  2u);
        EXPECT_FALSE(inventory.consume_recipe_inputs(upgrade, 0));
        EXPECT_FALSE(inventory.consume_recipe_inputs(upgrade, 3));
        EXPECT_EQ(inventory.currency("money"), 6u);
        EXPECT_EQ(inventory.has_count_of_item(plainId, true), 4u);
        auto invalidOutput = recipe;
        invalidOutput.output = recipe.output.with_count(0);
        fixture.check((*db)->craft_recipe(player, invalidOutput, 1) == false,
                      "zero output rejected");
        fixture.check(inventory.currency("money") == 6 &&
                          inventory.has_count_of_item(plainId, true) == 4,
                      "zero output leaves money and ingredients untouched");
        EXPECT_EQ((*db)->craft_recipe(player, recipe, 3), false);
        EXPECT_EQ(inventory.currency("money"), 6u);
        EXPECT_EQ(inventory.has_count_of_item(plainId, true), 4u);
        EXPECT_EQ(inventory.has_count_of_item(productId, true), 0u);
        recipe.currencyInputs["money"] = 4;
        EXPECT_EQ((*db)->craft_recipe(player, recipe, 2), false);
        EXPECT_EQ(inventory.has_count_of_item(plainId, true), 4u);
        recipe.currencyInputs["money"] = 2;
        auto crafted = (*db)->craft_recipe(player, recipe, 2);
        ASSERT_TRUE(crafted) << crafted.error().what();
        ASSERT_TRUE(*crafted);
        EXPECT_EQ(inventory.has_count_of_item(plainId, true), 0u);
        EXPECT_EQ(inventory.has_count_of_item(markedId, true), 7u);
        EXPECT_EQ(inventory.currency("money"), 2u);
        EXPECT_EQ(inventory.has_count_of_item(productId, true), 6u);

        recipe.matchInputParameters = false;
        recipe.inputs = {plainId, markedId};
        ASSERT_EQ((*db)->craft_recipe(player, recipe, 1), true);
        EXPECT_EQ(inventory.has_count_of_item(markedId, true), 5u);
        EXPECT_EQ(inventory.currency("money"), 0u);
        EXPECT_EQ(inventory.has_count_of_item(productId, true), 9u);

        upgrade.inputs = {markedId.with_count(3), markedId.with_count(2)};
        upgrade.currencyInputs.clear();
        ASSERT_TRUE(inventory.consume_recipe_inputs(upgrade, 1));
        EXPECT_EQ(inventory.has_count_of_item(markedId, true), 0u);
        EXPECT_FALSE(inventory.consume_recipe_inputs(upgrade, 1));
        EXPECT_EQ(inventory.has_count_of_item(productId, true), 9u);

        constexpr auto MAXIMUM = std::numeric_limits<std::uint64_t>::max();
        recipe.matchInputParameters = true;
        recipe.currencyInputs.clear();
        stock->byParameters[plainId] = MAXIMUM;
        recipe.inputs = {plainId.with_count(MAXIMUM), plainId};
        EXPECT_EQ(limit(), 0u);
        EXPECT_FALSE(
            ItemDatabase::can_make_recipe(recipe, *stock, inventory.available_currencies()));
        recipe.inputs.clear();
        recipe.currencyInputs.clear();
        EXPECT_EQ(limit(), MAXIMUM / 3);
        EXPECT_EQ((*db)->craft_recipe(player, recipe, MAXIMUM), false);
    });

const GameTestRegistration CONST_INVENTORY_OBSERVES_EXTERNALLY_CONSUMED_ITEMS_WITHOUT_MUTATION(
    "ItemTest", "ConstInventoryObservesExternallyConsumedItemsWithoutMutation",
    [](GameTest& fixture) {
        auto itemDatabase = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(itemDatabase);
        auto createdInventory = PlayerInventory::create(fixture.root());
        ASSERT_TRUE(createdInventory);
        auto& inventory = **createdInventory;
        auto const& view = std::as_const(inventory);
        auto bagItemResult = inventory_test_item(**itemDatabase, "perfectlygenericitem");
        ASSERT_TRUE(bagItemResult);
        auto bagItem = std::move(*bagItemResult);
        auto slotResult = inventory_test_bag_slot(fixture.root(), view, bagItem);
        ASSERT_TRUE(slotResult);
        auto bagSlot = *slotResult;
        auto head = inventory_test_head_armor(fixture.root());
        ASSERT_TRUE(head);
        auto swap = inventory_test_item(**itemDatabase, "perfectlygenericitem");
        ASSERT_TRUE(swap);
        auto trash = inventory_test_item(**itemDatabase, "perfectlygenericitem");
        ASSERT_TRUE(trash);
        List<std::pair<InventorySlot, std::shared_ptr<Item>>> items{{EquipmentSlot::Head,
                                                                     std::move(*head)},
                                                                    {bagSlot, bagItem},
                                                                    {SwapSlot(), std::move(*swap)},
                                                                    {TrashSlot(),
                                                                     std::move(*trash)}};
        for (auto const& entry : items)
            ASSERT_EQ(inventory.set_item(entry.first, entry.second), true);
        ASSERT_TRUE(inventory.set_custom_bar_primary_slot(0, InventorySlot(bagSlot)));
        ASSERT_TRUE(inventory.select_action_bar_location(CustomBarIndex(0)));

        std::vector<InventorySlot> visitedSlots;
        ASSERT_TRUE(view.for_each_item(
            [&](InventorySlot const& position,
                std::shared_ptr<Item> const&) -> std::expected<void, StarException> {
                visitedSlots.push_back(position);
                return {};
            }));
        ASSERT_EQ(visitedSlots.size(), items.size());
        for (std::size_t i = 0; i < items.size(); ++i)
            EXPECT_EQ(visitedSlots[i], items[i].first);
        EXPECT_EQ(view.primary_held_item(), items[2].second);
        EXPECT_EQ(view.secondary_held_item(), nullptr);

        List<long> owners;
        for (auto const& entry : items) {
            ASSERT_TRUE(entry.second->consume(1));
            owners.push_back(entry.second.use_count());
            EXPECT_EQ(view.items_at(entry.first), nullptr);
        }

        EXPECT_FALSE(view.head_armor());
        EXPECT_FALSE(view.equipment(EquipmentSlot::Head));
        auto bag = view.bag_contents(bagSlot.bagName);
        ASSERT_TRUE(bag);
        EXPECT_EQ(bag->at(bagSlot.index), nullptr);
        EXPECT_FALSE(view.swap_slot_item());
        EXPECT_EQ(view.primary_held_item(), nullptr);
        EXPECT_EQ(view.secondary_held_item(), nullptr);
        auto primaryHeldSlot = view.primary_held_slot();
        ASSERT_TRUE(primaryHeldSlot);
        EXPECT_EQ(*primaryHeldSlot, std::optional<InventorySlot>(InventorySlot(bagSlot)));
        auto all = view.all_items();
        ASSERT_TRUE(all);
        EXPECT_TRUE(all->empty());
        auto summary = view.item_summary();
        ASSERT_TRUE(summary);
        EXPECT_TRUE(summary->empty());
        auto available = view.available_items();
        ASSERT_TRUE(available);
        EXPECT_TRUE(available->byName.empty());
        EXPECT_TRUE(available->byParameters.empty());
        std::size_t visited = 0;
        ASSERT_TRUE(view.for_each_item([&](InventorySlot const&, std::shared_ptr<Item> const&)
                                           -> std::expected<void, StarException> {
            ++visited;
            return {};
        }));
        EXPECT_EQ(visited, 0u);

        // Restoring a shared alias makes the same slots visible again: no getter
        // released the inventory's ownership of the exhausted items.
        for (std::size_t i = 0; i < items.size(); ++i) {
            auto const& entry = items[i];
            EXPECT_EQ(entry.second.use_count(), owners[i]);
            entry.second->set_count(1);
            EXPECT_EQ(view.items_at(entry.first), entry.second);
        }
        {
            auto restoredItems = view.all_items();
            ASSERT_TRUE(restoredItems);
            EXPECT_EQ(restoredItems->size(), items.size());
        }

        for (auto const& entry : items)
            ASSERT_TRUE(entry.second->consume(1));
        ASSERT_TRUE(inventory.cleanup());
        for (std::size_t i = 0; i < items.size(); ++i)
            EXPECT_EQ(items[i].second.use_count(), owners[i] - 1);
        auto customBarPrimarySlot = view.custom_bar_primary_slot(0);
        ASSERT_TRUE(customBarPrimarySlot);
        EXPECT_FALSE(*customBarPrimarySlot);
    });

const GameTestRegistration INVENTORY_MUTATION_NORMALIZES_EMPTY_SLOTS(
    "ItemTest", "InventoryMutationNormalizesEmptySlots", [](GameTest& fixture) {
        auto itemDatabase = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(itemDatabase);
        auto createdInventory = PlayerInventory::create(fixture.root());
        ASSERT_TRUE(createdInventory);
        auto& inventory = **createdInventory;
        auto makeItems = [&](std::uint64_t count) {
            return inventory_test_item(**itemDatabase, "perfectlygenericitem", count);
        };

        auto itemResult = makeItems(2);
        ASSERT_TRUE(itemResult);
        auto items = std::move(*itemResult);
        auto slotResult = inventory_test_bag_slot(fixture.root(), inventory, items);
        ASSERT_TRUE(slotResult);
        auto bagSlot = *slotResult;
        ASSERT_EQ(inventory.set_item(bagSlot, items), true);
        EXPECT_EQ(inventory.consume_slot(bagSlot, 2), true);
        EXPECT_EQ(inventory.items_at(bagSlot), nullptr);
        EXPECT_EQ(items.use_count(), 1);
        EXPECT_EQ(inventory.consume_slot(bagSlot), false);
        EXPECT_EQ(inventory.consume_slot(bagSlot, 0), true);

        auto consumedResult = makeItems(1);
        ASSERT_TRUE(consumedResult);
        auto externallyConsumed = std::move(*consumedResult);
        ASSERT_EQ(inventory.set_item(bagSlot, externallyConsumed), true);
        ASSERT_TRUE(externallyConsumed->consume(1));
        {
            auto addition = makeItems(3);
            ASSERT_TRUE(addition);
            EXPECT_EQ(inventory.stack_with(bagSlot, std::move(*addition)), nullptr);
            auto current = inventory.items_at(bagSlot);
            ASSERT_TRUE(current);
            ASSERT_TRUE(*current);
            EXPECT_EQ((*current)->count(), 3u);
        }
        EXPECT_EQ(externallyConsumed.use_count(), 1);
        {
            auto addition = makeItems(2);
            ASSERT_TRUE(addition);
            EXPECT_EQ(inventory.stack_with(bagSlot, std::move(*addition)), nullptr);
            auto current = inventory.items_at(bagSlot);
            ASSERT_TRUE(current);
            ASSERT_TRUE(*current);
            EXPECT_EQ((*current)->count(), 5u);
        }
        auto fiveItems = ItemDescriptor::create("perfectlygenericitem", 5);
        ASSERT_TRUE(fiveItems);
        EXPECT_TRUE(inventory.consume_items(*fiveItems));
        EXPECT_EQ(inventory.items_at(bagSlot), nullptr);

        auto armorResult = inventory_test_head_armor(fixture.root());
        ASSERT_TRUE(armorResult);
        auto armor = std::move(*armorResult);
        ASSERT_TRUE(armor);
        auto armorDescriptor = armor->descriptor();
        ASSERT_EQ(inventory.set_item(EquipmentSlot::Head, armor), true);
        EXPECT_EQ(inventory.exchange_items(EquipmentSlot::Head, TrashSlot()), true);
        EXPECT_EQ(inventory.items_at(EquipmentSlot::Head), nullptr);
        EXPECT_EQ(inventory.items_at(TrashSlot()), armor);
        EXPECT_EQ(inventory.exchange_items(EquipmentSlot::Head, TrashSlot()), true);
        EXPECT_EQ(inventory.items_at(EquipmentSlot::Head), armor);
        {
            auto trash = makeItems(1);
            ASSERT_TRUE(trash);
            ASSERT_EQ(inventory.set_item(TrashSlot(), std::move(*trash)), true);
        }
        EXPECT_EQ(inventory.exchange_items(EquipmentSlot::Head, TrashSlot()), false);
        EXPECT_EQ(inventory.items_at(EquipmentSlot::Head), armor);

        {
            auto swap = makeItems(1);
            ASSERT_TRUE(swap);
            ASSERT_EQ(inventory.set_item(SwapSlot(), std::move(*swap)), true);
        }
        ASSERT_EQ(inventory.consume_slot(SwapSlot()), true);
        EXPECT_FALSE(inventory.swap_slot_item());
        ASSERT_TRUE(inventory.shift_swap(EquipmentSlot::Head));
        EXPECT_EQ(inventory.swap_slot_item(), armor);
        EXPECT_FALSE(inventory.head_armor());
        EXPECT_EQ(inventory.clear_swap(), true);
        auto equippedResult = inventory.items_at(EquipmentSlot::Head);
        ASSERT_TRUE(equippedResult);
        auto equippedArmor = std::move(*equippedResult);
        ASSERT_TRUE(equippedArmor);
        EXPECT_EQ(equippedArmor->descriptor(), armorDescriptor);
        EXPECT_TRUE(armor->empty());

        ASSERT_TRUE(inventory.consume_items(armorDescriptor));
        EXPECT_FALSE(inventory.head_armor());
        EXPECT_TRUE(equippedArmor->empty());
        EXPECT_EQ(equippedArmor.use_count(), 1);
        EXPECT_EQ(armor.use_count(), 1);
        auto oneItem = ItemDescriptor::create("perfectlygenericitem", 1);
        ASSERT_TRUE(oneItem);
        ASSERT_TRUE(inventory.consume_items(*oneItem));
        EXPECT_EQ(inventory.items_at(TrashSlot()), nullptr);
        auto takenResult = makeItems(1);
        ASSERT_TRUE(takenResult);
        auto takenEmpty = std::move(*takenResult);
        ASSERT_EQ(inventory.set_item(TrashSlot(), takenEmpty), true);
        ASSERT_TRUE(takenEmpty->consume(1));
        EXPECT_EQ(inventory.take_slot(TrashSlot()), nullptr);
        EXPECT_EQ(takenEmpty.use_count(), 1);

        auto emptyResult = makeItems(1);
        ASSERT_TRUE(emptyResult);
        auto empty = std::move(*emptyResult);
        ASSERT_TRUE(empty->consume(1));
        EXPECT_EQ(inventory.set_item(EquipmentSlot::Head, empty), true);
        EXPECT_EQ(inventory.set_item(bagSlot, empty), true);
        EXPECT_EQ(inventory.set_item(TrashSlot(), empty), true);
        ASSERT_TRUE(inventory.set_swap_slot_item(empty));
        EXPECT_EQ(empty.use_count(), 1);
        auto all = inventory.all_items();
        ASSERT_TRUE(all);
        EXPECT_TRUE(all->empty());
        EXPECT_EQ(inventory.exchange_items(EquipmentSlot::Head, TrashSlot()), true);

        auto failItem = makeItems(1);
        ASSERT_TRUE(failItem);
        ASSERT_EQ(inventory.set_item(bagSlot, *failItem), true);
        auto failed = inventory.for_each_item(
            [&](InventorySlot const& position,
                std::shared_ptr<Item>& current) -> std::expected<void, StarException> {
                EXPECT_EQ(position, InventorySlot(bagSlot));
                EXPECT_TRUE(current->consume(1));
                return std::unexpected(ItemException("stop traversal"));
            });
        EXPECT_FALSE(failed);
        EXPECT_EQ(failItem->use_count(), 1);
        (*failItem)->set_count(1);
        EXPECT_EQ(inventory.items_at(bagSlot), nullptr);

        auto missingRead = std::as_const(inventory).items_at(BagSlot("missingInventoryTestBag", 0));
        ASSERT_FALSE(missingRead);
        EXPECT_TRUE(missingRead.error().is<ItemException>());
        auto missingTake = inventory.take_slot(BagSlot("missingInventoryTestBag", 0));
        ASSERT_FALSE(missingTake);
        EXPECT_TRUE(missingTake.error().is<ItemException>());
        auto bag = inventory.bag_contents(bagSlot.bagName);
        ASSERT_TRUE(bag);
        auto bagSize = bag->size();
        ASSERT_LE(bagSize, std::numeric_limits<std::uint8_t>::max());
        BagSlot pastEnd(bagSlot.bagName, static_cast<std::uint8_t>(bagSize));
        auto pastEndRead = std::as_const(inventory).items_at(pastEnd);
        ASSERT_FALSE(pastEndRead);
        EXPECT_TRUE(pastEndRead.error().is<OutOfRangeException>());
        auto pastEndTake = inventory.take_slot(pastEnd);
        ASSERT_FALSE(pastEndTake);
        EXPECT_TRUE(pastEndTake.error().is<OutOfRangeException>());
    });

namespace {

auto layout_inventory(Root& root, Json groups, Json indexes, String bagName, Json bagSize) {
    Json config =
        JsonObject{{"customBarGroups", std::move(groups)},
                   {"customBarIndexes", std::move(indexes)},
                   {"itemBags",
                    JsonObject{{std::move(bagName), JsonObject{{"size", std::move(bagSize)}}}}}};
    return NetElementTop<PlayerInventory>::create(root, std::move(config), Json(JsonObject{}));
}

}  // namespace

const GameTestRegistration INVENTORY_CURRENCY_LIMITS(
    "ItemTest", "InventoryCurrencyEntryPointsRespectLimits", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto made = layout_inventory(root, 1, 1, "bag", 1);
        auto assets = root.assets();
        if (!fixture.check(made && assets, "create wallet fixture"))
            return;
        auto config = (*assets)->json("/currencies.config:money");
        if (!fixture.check(bool(config), "read configured currency limit"))
            return;
        constexpr auto MAXIMUM = std::numeric_limits<std::uint64_t>::max();
        auto limit = config->get<std::uint64_t>("playerMax", MAXIMUM);
        auto coin = CurrencyItem::create(root,
                                         JsonObject{{"itemName", "walletprobe"},
                                                    {"rarity", "common"},
                                                    {"currency", "money"},
                                                    {"value", 2}},
                                         "/");
        if (!fixture.check(limit && *limit > 0 && coin, "create real currency stack"))
            return;
        (*coin)->set_count(MAXIMUM / 2 + 1, true);  // An unchecked product is exactly zero.
        auto& inventory = **made;
        auto set = inventory.set_item(BagSlot{"bag", 0}, *coin);
        if (!fixture.check(set && *set && inventory.currency("money") == *limit,
                           "direct slot grant saturates"))
            return;
        inventory.consume_currency("money", *limit);
        auto added = inventory.add_items(*coin);
        if (!fixture.check(added && !*added && inventory.currency("money") == *limit,
                           "pickup uses same limit"))
            return;
        inventory.consume_currency("money", *limit);
        auto cursor = inventory.set_swap_slot_item(*coin);
        if (!fixture.check(cursor && !inventory.swap_slot_item() &&
                               inventory.currency("money") == *limit,
                           "cursor grant uses same limit and leaves no coin"))
            return;
        fixture.check(!inventory.add_currency("missing_wallet_probe", 1) &&
                          !inventory.consume_currency("missing_wallet_probe", 1) &&
                          inventory.consume_currency("missing_wallet_probe", 0) &&
                          !inventory.available_currencies().contains("missing_wallet_probe"),
                      "unknown wallet was not published");
    });

const GameTestRegistration INVENTORY_SORT_LINKS(
    "ItemTest", "InventorySortKeepsLiveLinksAndClearsVacancies", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto made = layout_inventory(root, 1, 2, "bag", 3);
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(made && database, "create sort fixture"))
            return;
        Json parameters = JsonObject{{"inventoryFilters", JsonObject{{"default", JsonObject{}}}}};
        auto gone = inventory_test_item(**database, "perfectlygenericitem", 1, parameters);
        auto live = inventory_test_item(**database, "perfectlygenericitem", 3, parameters);
        if (!fixture.check(gone && live, "create sortable stacks"))
            return;
        auto& inventory = **made;
        BagSlot first{"bag", 0}, last{"bag", 2};
        if (!fixture.check(inventory.set_item(first, *gone) == true &&
                               inventory.set_item(last, *live) == true &&
                               inventory.set_custom_bar_primary_slot(0, first) &&
                               inventory.set_custom_bar_primary_slot(1, last),
                           "install independently linked stacks"))
            return;
        (*gone)->set_count(0);
        if (!fixture.check(bool(inventory.sort_bag("bag")), "sort with an exhausted retained slot"))
            return;
        auto cleared = inventory.custom_bar_primary_slot(0);
        auto moved = inventory.custom_bar_primary_slot(1);
        fixture.check(cleared && !*cleared && moved && *moved == InventorySlot(first) &&
                          inventory.items_at(first) == *live,
                      "empty link stays empty, live link follows its original item");
    });

const GameTestRegistration
    INVENTORY_LAYOUT("ItemTest", "InventoryLayoutCountsAndLostSaveLinks", [](GameTest& fixture) {
        auto& root = fixture.root();
        for (std::string_view name : {"equipment", "swap", "trash"})
            EXPECT_FALSE(layout_inventory(root, 1, 1, String(name), 1));
        for (Json invalid : {Json(-1), Json(257), Json(0.5), Json("1")}) {
            EXPECT_FALSE(layout_inventory(root, invalid, 1, "bag", 1));
            EXPECT_FALSE(layout_inventory(root, 1, invalid, "bag", 1));
            EXPECT_FALSE(layout_inventory(root, 1, 1, "bag", invalid));
        }
        EXPECT_FALSE(layout_inventory(root, 0, 1, "bag", 1));
        EXPECT_FALSE(layout_inventory(root, 1, 0, "bag", 1));
        auto manyGroups = layout_inventory(root, 256, 1, "bag", 0);
        ASSERT_TRUE(manyGroups);
        EXPECT_EQ((*manyGroups)->custom_bar_groups(), 256u);
        EXPECT_TRUE((*manyGroups)->set_custom_bar_group(255));
        EXPECT_FALSE((*manyGroups)->set_custom_bar_group(256));
        EXPECT_EQ((*manyGroups)->custom_bar_group(), 255u);

        auto original = layout_inventory(root, 2, 256, "bag", 256);
        ASSERT_TRUE(original);
        auto& inventory = **original;
        EXPECT_EQ(inventory.custom_bar_indexes(), 256u);
        ASSERT_TRUE(inventory.set_custom_bar_group(1));
        ASSERT_TRUE(inventory.select_action_bar_location(CustomBarIndex{255}));
        EXPECT_FALSE(inventory.set_custom_bar_primary_slot(256, {}));
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto item = inventory_test_item(**database, "perfectlygenericitem", 3,
                                        JsonObject{{"inventoryFilters",
                                                    JsonObject{{"default", JsonObject{}}}}});
        ASSERT_TRUE(item);
        auto blocker = inventory_test_item(**database, "perfectlygenericitem", 1,
                                           JsonObject{{"inventoryFilters",
                                                       JsonObject{{"default", JsonObject{}}}},
                                                      {"marker", "keep"}});
        ASSERT_TRUE(blocker);
        ASSERT_EQ(inventory.set_item(BagSlot{"bag", 0}, *blocker), true);
        ASSERT_EQ(inventory.set_item(BagSlot{"bag", 255}, *item), true);
        ASSERT_TRUE(inventory.set_custom_bar_primary_slot(255, BagSlot{"bag", 255}));
        ASSERT_EQ(inventory.primary_held_item(), *item);
        ASSERT_TRUE(inventory.set_custom_bar_group(0));
        ASSERT_TRUE(inventory.set_custom_bar_primary_slot(0, BagSlot{"bag", 255}));
        ASSERT_TRUE(inventory.set_custom_bar_group(1));
        inventory.set_essential_item(EssentialItem::WireTool, *item);
        auto save = inventory.store();
        ASSERT_TRUE(save);
        EXPECT_EQ(save->get<std::uint64_t>("customBarGroup"), 1u);
        EXPECT_EQ(save->get<std::uint64_t>("selectedActionBar"), 255u);
        EXPECT_EQ(save->contains("wireTool"), true);
        EXPECT_EQ(save->contains("wiretool"), false);

        auto smaller = layout_inventory(root, 1, 1, "bag", 1);
        ASSERT_TRUE(smaller);
        auto& recovered = **smaller;
        ASSERT_TRUE(recovered.load(*save));
        EXPECT_EQ(recovered.custom_bar_group(), 0u);
        EXPECT_EQ(recovered.selected_action_bar_location(), SelectedActionBarLocation{});
        auto cleared = recovered.custom_bar_primary_slot(0);
        ASSERT_TRUE(cleared);
        EXPECT_FALSE(*cleared);
        auto retained = recovered.items_at(BagSlot{"bag", 0});
        ASSERT_TRUE(retained && *retained);
        EXPECT_EQ((*retained)->descriptor(), (*blocker)->descriptor());
        auto overflow = recovered.pull_overflow();
        ASSERT_EQ(overflow.size(), 1u);
        EXPECT_EQ(overflow.front()->count(), 3u);
        ASSERT_TRUE(recovered.select_action_bar_location(EssentialItem::WireTool));
        auto held = recovered.primary_held_item();
        ASSERT_TRUE(held && *held);
        EXPECT_EQ((*held)->descriptor(), (*item)->descriptor());
        EXPECT_EQ(recovered.secondary_held_item(), nullptr);
        EXPECT_FALSE(recovered.select_action_bar_location(CustomBarIndex{1}));
        EXPECT_EQ(recovered.selected_action_bar_location(),
                  SelectedActionBarLocation(EssentialItem::WireTool));

        for (Json invalid : {Json(-1), Json(256), Json(0.25)}) {
            for (std::string_view key : {"customBarGroup", "selectedActionBar"}) {
                auto broken = save->set(String(key), invalid);
                ASSERT_TRUE(broken);
                EXPECT_FALSE(recovered.load(*broken));
            }
            auto broken =
                save->set("customBar", JsonArray{JsonArray{JsonArray{
                                           JsonObject{{"type", "bag"}, {"location", invalid}}}}});
            ASSERT_TRUE(broken);
            EXPECT_FALSE(recovered.load(*broken));
        }
    });

const GameTestRegistration INVENTORY_NET_LAYOUT(
    "ItemTest", "InventoryNetworkLayoutAndLegacyOrdinals", [](GameTest& fixture) {
        // No bag elements, one custom link. Version 9 inserts twelve equipment elements
        // ahead of swap/trash/currencies/group. Field numbers in deltas are one-based.
        for (std::uint32_t version : {8u, 9u}) {
            NetCompatibilityRules rules(version);
            auto created = layout_inventory(fixture.root(), 1, 1, "bag", 0);
            ASSERT_TRUE(created);
            auto& inventory = **created;
            auto baseline = inventory.write_net_state(0, rules);
            ASSERT_TRUE(baseline);
            auto head = inventory_test_head_armor(fixture.root());
            ASSERT_TRUE(head);
            ASSERT_EQ(inventory.set_item(EquipmentSlot::HeadCosmetic, *head), true);
            ASSERT_EQ(inventory.set_item(EquipmentSlot::Cosmetic12, *head), true);
            auto delta = inventory.write_net_state(baseline->second, rules);
            ASSERT_TRUE(delta);
            DataStreamBuffer wire(std::move(delta->first));
            wire.set_stream_compatibility_version(rules);
            ASSERT_EQ(wire.read<bool>(), false);
            ASSERT_EQ(wire.read_vlq_u(), 5u);
            EXPECT_EQ(wire.read<ItemDescriptor>(), (*head)->descriptor());
            if (version >= 9) {
                ASSERT_EQ(wire.read_vlq_u(), 20u);
                EXPECT_EQ(wire.read<ItemDescriptor>(), (*head)->descriptor());
            }
            EXPECT_EQ(wire.read_vlq_u(), 0u);

            std::uint64_t groupField = version >= 9 ? 24 : 12;
            // Each invalid packet is followed by a valid full snapshot to restore the
            // wire fields. Rejected values must never be published or alias index 0.
            for (unsigned invalid = 0; invalid < 5; ++invalid) {
                DataStreamBuffer packet;
                ASSERT_TRUE(packet.write(false));
                if (invalid < 2) {
                    ASSERT_TRUE(packet.write_vlq_u(groupField));
                    ASSERT_TRUE(packet.write_vlq_u(invalid == 0 ? 1 : 256));
                } else if (invalid == 2) {
                    ASSERT_TRUE(packet.write_vlq_u(groupField + 1));
                    ASSERT_TRUE(packet.write(CustomBarLink{BagSlot{"bag", 0}, {}}));
                } else {
                    ASSERT_TRUE(packet.write_vlq_u(groupField + 2));
                    auto selected =
                        invalid == 3 ? SelectedActionBarLocation(CustomBarIndex{1})
                                     : SelectedActionBarLocation(static_cast<EssentialItem>(255));
                    ASSERT_TRUE(packet.write(selected));
                }
                ASSERT_TRUE(packet.write_vlq_u(0));
                auto rejected = inventory.read_net_state(packet.take_data(), 0.0f, rules);
                EXPECT_FALSE(rejected);
                EXPECT_EQ(inventory.custom_bar_group(), 0u);
                EXPECT_EQ(inventory.selected_action_bar_location(), SelectedActionBarLocation{});
                auto link = inventory.custom_bar_primary_slot(0);
                ASSERT_TRUE(link);
                EXPECT_FALSE(*link);
                ASSERT_TRUE(inventory.read_net_state(baseline->first, 0.0f, rules));
            }
        }
    });

const GameTestRegistration INVENTORY_DELTA_VISIBILITY(
    "ItemTest", "CachedReplicaInventoryDeltaRespectsRecipient", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto player = create_test_player(root);
        ASSERT_TRUE(player) << player.error().what();
        Entity& entity = **player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Slave));
        auto uninit = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);

        for (bool adminFirst : {false, true}) {
            auto source = NetElementTop<PlayerInventory>::create(root);
            ASSERT_TRUE(source);
            (*source)->set_player(std::ref(**player));
            NetCompatibilityRules privileged(OPEN_PROTOCOL_VERSION, true);
            auto initial = (*source)->write_net_state(0, privileged);
            ASSERT_TRUE(initial);
            auto item = inventory_test_item(**database, "perfectlygenericitem", 2);
            ASSERT_TRUE(item);
            ASSERT_EQ((*source)->set_item(SwapSlot(), std::move(*item)), true);

            // One entity and one starting cursor: only recipient policy may differ.
            HashMap<NetCompatibilityRules, ByteArray> deltas;
            for (bool admin : {adminFirst, !adminFirst}) {
                NetCompatibilityRules rules(OPEN_PROTOCOL_VERSION, admin);
                if (!deltas.contains(rules)) {
                    auto delta = (*source)->write_net_state(initial->second, rules);
                    ASSERT_TRUE(delta);
                    deltas[rules] = std::move(delta->first);
                }
                auto observer = NetElementTop<PlayerInventory>::create(root);
                ASSERT_TRUE(observer);
                ASSERT_TRUE((*observer)->read_net_state(initial->first, 0.0f, rules));
                ASSERT_TRUE((*observer)->read_net_state(deltas[rules], 0.0f, rules));
                auto received = (*observer)->swap_slot_item();
                EXPECT_EQ(received ? received->count() : 0u, admin ? 2u : 0u);
            }
        }
    });

const GameTestRegistration INVENTORY_MUTABLE_TRAVERSAL_AND_NETWORK_NORMALIZE_CONSUMPTION(
    "ItemTest", "InventoryMutableTraversalAndNetworkNormalizeConsumption", [](GameTest& fixture) {
        auto itemDatabase = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(itemDatabase);
        auto masterResult = NetElementTop<PlayerInventory>::create(fixture.root());
        ASSERT_TRUE(masterResult);
        auto& master = **masterResult;
        auto slaveResult = NetElementTop<PlayerInventory>::create(fixture.root());
        ASSERT_TRUE(slaveResult);
        auto& slave = **slaveResult;
        auto itemResult = inventory_test_item(**itemDatabase, "perfectlygenericitem", 2);
        ASSERT_TRUE(itemResult);
        auto item = std::move(*itemResult);
        auto slotResult = inventory_test_bag_slot(fixture.root(), master, item);
        ASSERT_TRUE(slotResult);
        auto bagSlot = *slotResult;
        ASSERT_EQ(master.set_item(bagSlot, item), true);
        {
            auto trash = inventory_test_item(**itemDatabase, "perfectlygenericitem");
            ASSERT_TRUE(trash);
            ASSERT_EQ(master.set_item(TrashSlot(), std::move(*trash)), true);
        }
        ASSERT_TRUE(master.set_custom_bar_primary_slot(0, InventorySlot(bagSlot)));

        auto initial = master.write_net_state();
        ASSERT_TRUE(initial);
        ASSERT_TRUE(slave.read_net_state(initial->first));
        {
            auto current = slave.items_at(bagSlot);
            ASSERT_TRUE(current);
            ASSERT_TRUE(*current);
            EXPECT_EQ((*current)->count(), 2u);
            auto trash = slave.items_at(TrashSlot());
            ASSERT_TRUE(trash);
            EXPECT_TRUE(*trash);
        }

        std::size_t visited = 0;
        ASSERT_TRUE(master.for_each_item([&](InventorySlot const&, std::shared_ptr<Item>& current)
                                             -> std::expected<void, StarException> {
            ++visited;
            EXPECT_TRUE(current->consume(current->count()));
            return {};
        }));
        EXPECT_EQ(visited, 2u);
        EXPECT_EQ(item.use_count(), 1);
        auto masterItems = master.all_items();
        ASSERT_TRUE(masterItems);
        EXPECT_TRUE(masterItems->empty());
        auto delta = master.write_net_state(initial->second);
        ASSERT_TRUE(delta);
        ASSERT_TRUE(slave.read_net_state(delta->first));
        auto slaveItems = slave.all_items();
        ASSERT_TRUE(slaveItems);
        EXPECT_TRUE(slaveItems->empty());
        auto slaveCustomBarPrimarySlot = slave.custom_bar_primary_slot(0);
        ASSERT_TRUE(slaveCustomBarPrimarySlot);
        EXPECT_FALSE(*slaveCustomBarPrimarySlot);

        {
            auto swap = inventory_test_item(**itemDatabase, "perfectlygenericitem");
            ASSERT_TRUE(swap);
            ASSERT_EQ(master.set_item(SwapSlot(), std::move(*swap)), true);
        }
        auto liveSwap = master.write_net_state(delta->second);
        ASSERT_TRUE(liveSwap);
        ASSERT_TRUE(slave.read_net_state(liveSwap->first));
        EXPECT_TRUE(slave.swap_slot_item());
        auto swapAlias = master.swap_slot_item();
        ASSERT_TRUE(swapAlias);
        ASSERT_TRUE(swapAlias->consume(1));
        auto emptySwap = master.write_net_state(liveSwap->second);
        ASSERT_TRUE(emptySwap);
        ASSERT_TRUE(slave.read_net_state(emptySwap->first));
        EXPECT_FALSE(slave.swap_slot_item());
        EXPECT_EQ(swapAlias.use_count(), 1);

        auto restoredResult = PlayerInventory::create(fixture.root());
        ASSERT_TRUE(restoredResult);
        auto& restored = **restoredResult;
        auto stored = master.store();
        ASSERT_TRUE(stored);
        ASSERT_TRUE(restored.load(*stored));
        auto restoredItems = restored.all_items();
        ASSERT_TRUE(restoredItems);
        EXPECT_TRUE(restoredItems->empty());
    });
